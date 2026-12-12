package gateway

import (
	"bytes"
	"context"
	"io"
	"net"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
	"time"
)

func startEchoTCPServer(t *testing.T) (string, func()) {
	t.Helper()
	ln, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatalf("listen tcp: %v", err)
	}
	go func() {
		for {
			c, err := ln.Accept()
			if err != nil {
				return
			}
			go func(conn net.Conn) {
				defer conn.Close()
				_, _ = io.Copy(conn, conn)
			}(c)
		}
	}()
	return ln.Addr().String(), func() { _ = ln.Close() }
}

func TestOriginValidation(t *testing.T) {
	echoAddr, stopEcho := startEchoTCPServer(t)
	defer stopEcho()

	t.Run("explicit allowed origins", func(t *testing.T) {
		gw := New(Config{
			DefaultTarget:  echoAddr,
			AllowedOrigins: []string{"https://Play.OpenWYD.com", "https://staging.openwyd.com:8443"},
			PingInterval:   -1,
			IdleTimeout:    -1,
		})
		srv := httptest.NewServer(gw.Handler())
		defer srv.Close()

		wsURL := "ws" + strings.TrimPrefix(srv.URL, "http") + "/ws"

		// Allowed explicit origin (case-insensitive + default port normalization)
		for _, origin := range []string{
			"https://play.openwyd.com",
			"HTTPS://PLAY.OPENWYD.COM:443",
			"https://staging.openwyd.com:8443",
		} {
			hdr := http.Header{"Origin": {origin}}
			ws, err := DialWebSocketWithHeaders(context.Background(), wsURL, hdr)
			if err != nil {
				t.Fatalf("expected Origin %q to be allowed, got error: %v", origin, err)
			}
			_ = ws.Close()
		}

		// Missing Origin (non-browser native/loadgen client) is allowed
		ws, err := DialWebSocket(context.Background(), wsURL)
		if err != nil {
			t.Fatalf("expected missing Origin to be allowed, got error: %v", err)
		}
		_ = ws.Close()

		// Forged / mismatched origins must return 403 Forbidden
		for _, badOrigin := range []string{
			"https://evil.example",
			"http://play.openwyd.com",
			"https://staging.openwyd.com:9443",
			"null",
		} {
			req, err := http.NewRequest(http.MethodGet, srv.URL+"/ws", nil)
			if err != nil {
				t.Fatalf("NewRequest: %v", err)
			}
			req.Header.Set("Origin", badOrigin)
			req.Header.Set("Upgrade", "websocket")
			req.Header.Set("Connection", "Upgrade")
			req.Header.Set("Sec-WebSocket-Key", "dGhlIHNhbXBsZSBub25jZQ==")
			req.Header.Set("Sec-WebSocket-Version", "13")

			resp, err := http.DefaultClient.Do(req)
			if err != nil {
				t.Fatalf("Do(%q): %v", badOrigin, err)
			}
			_ = resp.Body.Close()
			if resp.StatusCode != http.StatusForbidden {
				t.Fatalf("Origin %q: status = %d, want %d", badOrigin, resp.StatusCode, http.StatusForbidden)
			}
		}
	})

	t.Run("same-origin fallback when AllowedOrigins is empty", func(t *testing.T) {
		gw := New(Config{
			DefaultTarget: echoAddr,
			PingInterval:  -1,
			IdleTimeout:   -1,
		})
		srv := httptest.NewServer(gw.Handler())
		defer srv.Close()

		wsURL := "ws" + strings.TrimPrefix(srv.URL, "http") + "/ws"

		// Same-origin succeeds
		ws, err := DialWebSocketWithHeaders(context.Background(), wsURL, http.Header{
			"Origin": {srv.URL},
		})
		if err != nil {
			t.Fatalf("expected same-origin %q to succeed, got: %v", srv.URL, err)
		}
		_ = ws.Close()

		// Missing Origin succeeds
		ws, err = DialWebSocket(context.Background(), wsURL)
		if err != nil {
			t.Fatalf("expected missing Origin to succeed, got: %v", err)
		}
		_ = ws.Close()

		// Cross-origin returns 403 Forbidden
		req, _ := http.NewRequest(http.MethodGet, srv.URL+"/ws", nil)
		req.Header.Set("Origin", "https://attacker.invalid")
		req.Header.Set("Upgrade", "websocket")
		req.Header.Set("Connection", "Upgrade")
		req.Header.Set("Sec-WebSocket-Key", "dGhlIHNhbXBsZSBub25jZQ==")
		req.Header.Set("Sec-WebSocket-Version", "13")
		resp, err := http.DefaultClient.Do(req)
		if err != nil {
			t.Fatalf("Do: %v", err)
		}
		_ = resp.Body.Close()
		if resp.StatusCode != http.StatusForbidden {
			t.Fatalf("cross-origin status = %d, want %d", resp.StatusCode, http.StatusForbidden)
		}
	})
}

func TestHeartbeatAndIdleTimeout(t *testing.T) {
	echoAddr, stopEcho := startEchoTCPServer(t)
	defer stopEcho()

	gw := New(Config{
		DefaultTarget:       echoAddr,
		PingInterval:        25 * time.Millisecond,
		IdleTimeout:         80 * time.Millisecond,
		MaxConnections:      1,
		MaxConnectionsPerIP: 1,
	})
	srv := httptest.NewServer(gw.Handler())
	defer srv.Close()

	wsURL := "ws" + strings.TrimPrefix(srv.URL, "http") + "/ws"

	t.Run("responding peer receives pings and stays alive past idle timeout", func(t *testing.T) {
		ws, err := DialWebSocket(context.Background(), wsURL)
		if err != nil {
			t.Fatalf("DialWebSocket: %v", err)
		}
		defer ws.Close()

		// Manually pump frames for ~180ms (> 2x IdleTimeout) and answer Ping frames with Pong.
		deadline := time.Now().Add(180 * time.Millisecond)
		pingsReceived := 0
		for time.Now().Before(deadline) {
			_ = ws.SetReadDeadline(time.Now().Add(100 * time.Millisecond))
			_, op, payload, err := ws.readFrame()
			if err != nil {
				t.Fatalf("expected responding peer to remain connected, got read error after %d pings: %v", pingsReceived, err)
			}
			if op == wsOpPing {
				pingsReceived++
				if err := ws.writeFrame(wsOpPong, payload); err != nil {
					t.Fatalf("writeFrame(Pong): %v", err)
				}
			}
		}
		if pingsReceived < 2 {
			t.Fatalf("expected at least 2 server Ping frames, got %d", pingsReceived)
		}

		// Connection must still forward binary traffic cleanly after surviving past IdleTimeout.
		_ = ws.SetReadDeadline(time.Now().Add(500 * time.Millisecond))
		msg := []byte("keepalive-ok")
		if err := ws.WriteBinary(msg); err != nil {
			t.Fatalf("WriteBinary: %v", err)
		}
		got, err := ws.ReadBinary()
		if err != nil {
			t.Fatalf("ReadBinary: %v", err)
		}
		if !bytes.Equal(got, msg) {
			t.Fatalf("echoed payload = %q, want %q", got, msg)
		}
	})

	// Wait briefly for the previous connection's server goroutines to release the limiter slot.
	waitForActiveConns(t, gw, 0, time.Second)

	t.Run("silent peer is disconnected promptly and releases limiter slot", func(t *testing.T) {
		ws, err := DialWebSocket(context.Background(), wsURL)
		if err != nil {
			t.Fatalf("DialWebSocket: %v", err)
		}
		defer ws.Close()

		waitForActiveConns(t, gw, 1, 500*time.Millisecond)

		// Do not send data or Pong responses; server should disconnect after IdleTimeout (80ms)
		// and release the single MaxConnections slot.
		waitForActiveConns(t, gw, 0, time.Second)

		// A fresh connection must now succeed immediately (proving connLimiter slot is free).
		ws2, err := DialWebSocket(context.Background(), wsURL)
		if err != nil {
			t.Fatalf("expected new connection to succeed after silent peer eviction, got: %v", err)
		}
		_ = ws2.Close()
		waitForActiveConns(t, gw, 0, time.Second)
	})
}

func waitForActiveConns(t *testing.T, gw *Gateway, want int, timeout time.Duration) {
	t.Helper()
	deadline := time.Now().Add(timeout)
	for time.Now().Before(deadline) {
		if gw.limiter.activeCount() == want {
			return
		}
		time.Sleep(10 * time.Millisecond)
	}
	t.Fatalf("timed out waiting for activeCount == %d (current = %d)", want, gw.limiter.activeCount())
}

func TestConnLimiterBoundedBucketsAndStaleEviction(t *testing.T) {
	now := time.Date(2026, 12, 12, 10, 0, 0, 0, time.UTC)
	l := newConnLimiter(100, 10, 10, 10)
	l.maxTrackedIPs = 4
	l.staleAfter = 5 * time.Minute
	l.now = func() time.Time { return now }

	// Hold an active connection on ip-active; it must never be evicted.
	if err := l.acquire("10.0.0.1"); err != nil {
		t.Fatalf("acquire active IP: %v", err)
	}

	// Simulate internet scanner probing 20 distinct inactive IPs.
	for i := 0; i < 20; i++ {
		now = now.Add(1 * time.Second)
		ip := net.IPv4(198, 51, 100, byte(i+1)).String()
		if err := l.acquire(ip); err != nil {
			t.Fatalf("acquire %s: %v", ip, err)
		}
		l.release(ip)
	}

	l.mu.Lock()
	bucketCount := len(l.buckets)
	_, activeStillTracked := l.buckets["10.0.0.1"]
	activePerIP := l.activePerIP["10.0.0.1"]
	l.mu.Unlock()

	if bucketCount > l.maxTrackedIPs {
		t.Fatalf("buckets size = %d, exceeds maxTrackedIPs = %d", bucketCount, l.maxTrackedIPs)
	}
	if !activeStillTracked || activePerIP != 1 {
		t.Fatalf("active IP 10.0.0.1 was evicted (tracked=%v, active=%d)", activeStillTracked, activePerIP)
	}

	// Advance past stale TTL; next acquire should purge stale inactive buckets while retaining active IP.
	now = now.Add(6 * time.Minute)
	if err := l.acquire("203.0.113.50"); err != nil {
		t.Fatalf("acquire after TTL: %v", err)
	}
	l.release("203.0.113.50")

	l.mu.Lock()
	bucketCountAfterTTL := len(l.buckets)
	_, activeAfterTTL := l.buckets["10.0.0.1"]
	l.mu.Unlock()

	if bucketCountAfterTTL != 2 {
		t.Fatalf("expected only active IP + fresh IP after TTL sweep, got %d buckets", bucketCountAfterTTL)
	}
	if !activeAfterTTL {
		t.Fatalf("active IP 10.0.0.1 should still be present after TTL sweep")
	}

	l.release("10.0.0.1")
}
