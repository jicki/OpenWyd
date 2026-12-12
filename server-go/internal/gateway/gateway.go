package gateway

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"log"
	"net"
	"net/http"
	"net/netip"
	"net/url"
	"strconv"
	"strings"
	"sync"
	"time"

	"github.com/prometheus/client_golang/prometheus"
	"github.com/prometheus/client_golang/prometheus/promhttp"
)

const (
	defaultPingInterval = 30 * time.Second
	defaultIdleTimeout  = 90 * time.Second
	defaultWriteTimeout = 10 * time.Second
)

// Config controls Gateway runtime behavior, rate limits, and upstream TCP target.
type Config struct {
	// DefaultTarget is the upstream TMSrv TCP address (e.g., "tmsrv:8281").
	DefaultTarget string
	// AllowClientTarget allows overriding target via ?host=&port= query parameters.
	AllowClientTarget bool
	// AllowedOrigins lists permitted Origin header values (scheme://host[:port]).
	// When empty, requests carrying an Origin header must match r.Host (same-origin).
	AllowedOrigins []string
	// DialTimeout is the timeout for connecting to the upstream TCP server.
	DialTimeout time.Duration
	// PingInterval controls how often the server sends WebSocket Ping keepalive frames.
	// Defaults to 30s when zero; set negative to disable.
	PingInterval time.Duration
	// IdleTimeout closes WebSocket connections that receive no frames (data or Pong) within this duration.
	// Defaults to 90s when zero; set negative to disable.
	IdleTimeout time.Duration
	// MaxConnections caps total simultaneous WebSocket<->TCP sessions (0 = unlimited).
	MaxConnections int
	// MaxConnectionsPerIP caps simultaneous sessions from a single client IP (0 = unlimited).
	MaxConnectionsPerIP int
	// RateLimitPerSec caps new connections per second per client IP (0 = unlimited).
	RateLimitPerSec float64
	// RateLimitBurst sets the token bucket burst size per client IP.
	RateLimitBurst int
	// Logger receives operational logs (defaults to log.Default()).
	Logger *log.Logger
}

// Gateway bridges RFC 6455 WebSocket binary frames (/ws) to a 7.69 TCP server
// transparently while enforcing connection limits, emitting Prometheus metrics,
// and firing non-destructive opcode routing hooks.
type Gateway struct {
	cfg                Config
	logger             *log.Logger
	limiter            *connLimiter
	allowedOrigins     map[string]struct{}
	hasExplicitOrigins bool

	registry      *prometheus.Registry
	activeConns   prometheus.Gauge
	packetsTotal  *prometheus.CounterVec
	packetLatency *prometheus.HistogramVec

	hooksMu sync.RWMutex
	hooks   map[uint16][]OpcodeHook
}

// New constructs a Gateway with its own isolated Prometheus registry.
func New(cfg Config) *Gateway {
	if cfg.DialTimeout <= 0 {
		cfg.DialTimeout = 5 * time.Second
	}
	if cfg.PingInterval == 0 {
		cfg.PingInterval = defaultPingInterval
	}
	if cfg.IdleTimeout == 0 {
		cfg.IdleTimeout = defaultIdleTimeout
	}
	if cfg.IdleTimeout > 0 && cfg.PingInterval > 0 && cfg.PingInterval >= cfg.IdleTimeout {
		cfg.PingInterval = cfg.IdleTimeout / 2
		if cfg.PingInterval <= 0 {
			cfg.PingInterval = time.Millisecond
		}
	}
	logger := cfg.Logger
	if logger == nil {
		logger = log.Default()
	}

	allowedOrigins := make(map[string]struct{})
	for _, raw := range cfg.AllowedOrigins {
		raw = strings.TrimSpace(raw)
		if raw == "" {
			continue
		}
		u, err := url.Parse(raw)
		if err != nil || u.Scheme == "" || u.Host == "" {
			continue
		}
		scheme, host := normalizeSchemeHost(u.Scheme, u.Host)
		allowedOrigins[scheme+"://"+host] = struct{}{}
	}

	reg := prometheus.NewRegistry()
	activeConns := prometheus.NewGauge(prometheus.GaugeOpts{
		Name: "openwyd_gateway_connections_active",
		Help: "Current number of active WebSocket-to-TCP 7.69 gateway connections.",
	})
	packetsTotal := prometheus.NewCounterVec(
		prometheus.CounterOpts{
			Name: "openwyd_gateway_packets_total",
			Help: "Total number of 7.69 packets proxied by opcode and direction.",
		},
		[]string{"opcode", "direction"},
	)
	packetLatency := prometheus.NewHistogramVec(
		prometheus.HistogramOpts{
			Name:    "openwyd_gateway_packet_latency_seconds",
			Help:    "End-to-end proxy forwarding latency of 7.69 packets in seconds.",
			Buckets: prometheus.DefBuckets,
		},
		[]string{"opcode", "direction"},
	)
	reg.MustRegister(activeConns, packetsTotal, packetLatency)

	return &Gateway{
		cfg:                cfg,
		logger:             logger,
		limiter:            newConnLimiter(cfg.MaxConnections, cfg.MaxConnectionsPerIP, cfg.RateLimitPerSec, cfg.RateLimitBurst),
		allowedOrigins:     allowedOrigins,
		hasExplicitOrigins: len(allowedOrigins) > 0,
		registry:           reg,
		activeConns:        activeConns,
		packetsTotal:       packetsTotal,
		packetLatency:      packetLatency,
		hooks:              make(map[uint16][]OpcodeHook),
	}
}

// Registry returns the Gateway's Prometheus registry.
func (g *Gateway) Registry() *prometheus.Registry {
	return g.registry
}

// RegisterHook attaches a non-destructive observer for a specific 7.69 opcode.
func (g *Gateway) RegisterHook(opcode uint16, hook OpcodeHook) {
	if hook == nil {
		return
	}
	g.hooksMu.Lock()
	defer g.hooksMu.Unlock()
	g.hooks[opcode] = append(g.hooks[opcode], hook)
}

// Handler returns the HTTP handler serving /ws, /healthz, and /metrics.
func (g *Gateway) Handler() http.Handler {
	mux := http.NewServeMux()
	mux.HandleFunc("GET /healthz", g.handleHealthz)
	mux.Handle("GET /metrics", promhttp.HandlerFor(g.registry, promhttp.HandlerOpts{}))
	mux.HandleFunc("GET /ws", g.handleWS)
	return mux
}

func (g *Gateway) handleHealthz(w http.ResponseWriter, _ *http.Request) {
	w.Header().Set("Content-Type", "application/json")
	w.WriteHeader(http.StatusOK)
	_ = json.NewEncoder(w).Encode(map[string]any{
		"status": "ok",
		"target": g.cfg.DefaultTarget,
	})
}

func (g *Gateway) resolveTarget(r *http.Request) (string, error) {
	target := strings.TrimSpace(g.cfg.DefaultTarget)
	defaultHost, defaultPort, _ := net.SplitHostPort(target)
	if g.cfg.AllowClientTarget {
		q := r.URL.Query()
		host := strings.TrimSpace(q.Get("host"))
		port := strings.TrimSpace(q.Get("port"))
		if host == "" {
			host = defaultHost
		}
		if port == "" {
			port = defaultPort
		}
		if host != "" && port != "" {
			pNum, err := strconv.Atoi(port)
			if err != nil || pNum <= 0 || pNum > 65535 {
				return "", fmt.Errorf("invalid target port %q", port)
			}
			target = net.JoinHostPort(host, strconv.Itoa(pNum))
		}
	}
	if target == "" {
		return "", errors.New("missing target address")
	}
	return target, nil
}

func clientIP(r *http.Request) string {
	remoteHost := strings.TrimSpace(r.RemoteAddr)
	if host, _, err := net.SplitHostPort(remoteHost); err == nil && host != "" {
		remoteHost = host
	}
	remoteAddr, err := netip.ParseAddr(remoteHost)
	if err == nil && isTrustedProxyAddr(remoteAddr) {
		if xff := strings.TrimSpace(r.Header.Get("X-Forwarded-For")); xff != "" {
			parts := strings.Split(xff, ",")
			for i := len(parts) - 1; i >= 0; i-- {
				candidate := strings.TrimSpace(parts[i])
				addr, parseErr := netip.ParseAddr(candidate)
				if parseErr != nil {
					break
				}
				unmapped := addr.Unmap()
				if isTrustedProxyAddr(unmapped) {
					continue
				}
				return unmapped.String()
			}
		}
		if xri := strings.TrimSpace(r.Header.Get("X-Real-IP")); xri != "" {
			if addr, parseErr := netip.ParseAddr(xri); parseErr == nil {
				return addr.Unmap().String()
			}
		}
	}
	if err == nil {
		return remoteAddr.Unmap().String()
	}
	return remoteHost
}

func isTrustedProxyAddr(addr netip.Addr) bool {
	unmapped := addr.Unmap()
	return unmapped.IsLoopback() || unmapped.IsPrivate()
}

func normalizeSchemeHost(scheme, host string) (string, string) {
	s := strings.ToLower(strings.TrimSpace(scheme))
	h := strings.ToLower(strings.TrimSpace(host))
	if hn, port, err := net.SplitHostPort(h); err == nil {
		if (s == "http" && port == "80") || (s == "https" && port == "443") {
			if strings.Contains(hn, ":") {
				h = "[" + hn + "]"
			} else {
				h = hn
			}
		}
	}
	return s, h
}

func (g *Gateway) isOriginAllowed(r *http.Request) bool {
	origin := strings.TrimSpace(r.Header.Get("Origin"))
	if origin == "" {
		// Non-browser native/loadgen clients do not send an Origin header.
		return true
	}
	u, err := url.Parse(origin)
	if err != nil || u.Scheme == "" || u.Host == "" {
		return false
	}
	scheme, host := normalizeSchemeHost(u.Scheme, u.Host)
	if g.hasExplicitOrigins {
		_, ok := g.allowedOrigins[scheme+"://"+host]
		return ok
	}
	if scheme != "http" && scheme != "https" {
		return false
	}
	reqHost := strings.TrimSpace(r.Host)
	if reqHost == "" {
		return false
	}
	_, normReqHost := normalizeSchemeHost(scheme, reqHost)
	return host == normReqHost
}

func (g *Gateway) handleWS(w http.ResponseWriter, r *http.Request) {
	if !g.isOriginAllowed(r) {
		http.Error(w, "forbidden origin", http.StatusForbidden)
		return
	}

	ip := clientIP(r)
	if err := g.limiter.acquire(ip); err != nil {
		if errors.Is(err, ErrMaxConnectionsReached) {
			http.Error(w, err.Error(), http.StatusServiceUnavailable)
			return
		}
		http.Error(w, err.Error(), http.StatusTooManyRequests)
		return
	}
	defer g.limiter.release(ip)

	target, err := g.resolveTarget(r)
	if err != nil {
		http.Error(w, err.Error(), http.StatusBadRequest)
		return
	}

	dialer := net.Dialer{Timeout: g.cfg.DialTimeout}
	tcpConn, err := dialer.DialContext(r.Context(), "tcp", target)
	if err != nil {
		http.Error(w, fmt.Sprintf("upstream dial failed: %v", err), http.StatusBadGateway)
		return
	}
	defer tcpConn.Close()

	wsConn, err := upgradeWebSocket(w, r)
	if err != nil {
		return
	}
	defer wsConn.Close()

	g.activeConns.Inc()
	defer g.activeConns.Dec()

	g.bridge(r.Context(), wsConn, tcpConn)
}

func (g *Gateway) bridge(ctx context.Context, wsConn *WSConn, tcpConn net.Conn) {
	bridgeCtx, cancel := context.WithCancel(ctx)
	defer cancel()

	writeTimeout := defaultWriteTimeout
	if g.cfg.IdleTimeout > 0 && g.cfg.IdleTimeout < writeTimeout {
		writeTimeout = g.cfg.IdleTimeout
	}
	wsConn.setTimeouts(g.cfg.IdleTimeout, writeTimeout)

	stopAfter := context.AfterFunc(bridgeCtx, func() {
		_ = wsConn.Close()
		_ = tcpConn.Close()
	})
	defer stopAfter()

	var wg sync.WaitGroup
	wg.Add(2)

	// WebSocket -> TCP (client -> server, expects leading 4-byte INITCODE)
	go func() {
		defer wg.Done()
		defer cancel()

		insp := newStreamInspector(DirectionC2S, true)
		for {
			payload, err := wsConn.ReadBinary()
			if err != nil {
				return
			}
			if len(payload) == 0 {
				continue
			}
			start := time.Now()
			if _, err := tcpConn.Write(payload); err != nil {
				return
			}
			lat := time.Since(start).Seconds()
			g.recordInspected(bridgeCtx, insp.Feed(payload), lat)
		}
	}()

	// TCP -> WebSocket (server -> client, no INITCODE prefix)
	go func() {
		defer wg.Done()
		defer cancel()
		defer func() {
			_ = wsConn.WriteClose()
		}()

		insp := newStreamInspector(DirectionS2C, false)
		buf := make([]byte, 8192)
		for {
			n, err := tcpConn.Read(buf)
			if n > 0 {
				chunk := buf[:n]
				start := time.Now()
				if werr := wsConn.WriteBinary(chunk); werr != nil {
					return
				}
				lat := time.Since(start).Seconds()
				g.recordInspected(bridgeCtx, insp.Feed(chunk), lat)
			}
			if err != nil {
				if !errors.Is(err, io.EOF) {
					_ = err
				}
				return
			}
		}
	}()

	if g.cfg.PingInterval > 0 {
		wg.Add(1)
		go func() {
			defer wg.Done()
			ticker := time.NewTicker(g.cfg.PingInterval)
			defer ticker.Stop()
			for {
				select {
				case <-bridgeCtx.Done():
					return
				case <-ticker.C:
					if err := wsConn.WritePing(nil); err != nil {
						cancel()
						return
					}
				}
			}
		}()
	}

	wg.Wait()
}

func (g *Gateway) recordInspected(ctx context.Context, pkts []inspectedPacket, latencySec float64) {
	for _, p := range pkts {
		opLabel := p.meta.OpcodeLabel()
		dirLabel := string(p.meta.Direction)
		g.packetsTotal.WithLabelValues(opLabel, dirLabel).Inc()
		g.packetLatency.WithLabelValues(opLabel, dirLabel).Observe(latencySec)

		g.hooksMu.RLock()
		hooks := append([]OpcodeHook(nil), g.hooks[p.meta.Opcode]...)
		g.hooksMu.RUnlock()

		for _, h := range hooks {
			h(ctx, p.meta, p.plaintext)
		}
	}
}
