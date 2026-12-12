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
	"strconv"
	"strings"
	"sync"
	"time"

	"github.com/prometheus/client_golang/prometheus"
	"github.com/prometheus/client_golang/prometheus/promhttp"
)

// Config controls Gateway runtime behavior, rate limits, and upstream TCP target.
type Config struct {
	// DefaultTarget is the upstream TMSrv TCP address (e.g., "tmsrv:8281").
	DefaultTarget string
	// AllowClientTarget allows overriding target via ?host=&port= query parameters.
	AllowClientTarget bool
	// DialTimeout is the timeout for connecting to the upstream TCP server.
	DialTimeout time.Duration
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
	cfg     Config
	logger  *log.Logger
	limiter *connLimiter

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
	logger := cfg.Logger
	if logger == nil {
		logger = log.Default()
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
		cfg:           cfg,
		logger:        logger,
		limiter:       newConnLimiter(cfg.MaxConnections, cfg.MaxConnectionsPerIP, cfg.RateLimitPerSec, cfg.RateLimitBurst),
		registry:      reg,
		activeConns:   activeConns,
		packetsTotal:  packetsTotal,
		packetLatency: packetLatency,
		hooks:         make(map[uint16][]OpcodeHook),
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

func (g *Gateway) handleWS(w http.ResponseWriter, r *http.Request) {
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

	var wg sync.WaitGroup
	wg.Add(2)

	// WebSocket -> TCP (client -> server, expects leading 4-byte INITCODE)
	go func() {
		defer wg.Done()
		defer cancel()
		defer func() { _ = tcpConn.Close() }()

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
			_ = wsConn.Close()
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
