package main

import (
	"context"
	"errors"
	"log"
	"net/http"
	"os"
	"os/signal"
	"strconv"
	"strings"
	"syscall"
	"time"

	"openwyd/server-go/internal/gateway"
)

func main() {
	logger := log.New(os.Stdout, "", log.LstdFlags)

	listenAddr := envOrDefault("OPENWYD_GATEWAY_LISTEN", "0.0.0.0:8282")
	targetAddr := envOrDefault("OPENWYD_GATEWAY_TARGET", "tmsrv:8281")
	allowClientTarget := envBool("OPENWYD_GATEWAY_ALLOW_CLIENT_TARGET", false)
	maxConns := envInt("OPENWYD_GATEWAY_MAX_CONNECTIONS", 1000)
	maxPerIP := envInt("OPENWYD_GATEWAY_MAX_CONNECTIONS_PER_IP", 20)
	ratePerSec := envFloat("OPENWYD_GATEWAY_RATE_LIMIT_PER_SEC", 10)
	burst := envInt("OPENWYD_GATEWAY_RATE_LIMIT_BURST", 20)

	gw := gateway.New(gateway.Config{
		DefaultTarget:       targetAddr,
		AllowClientTarget:   allowClientTarget,
		DialTimeout:         5 * time.Second,
		MaxConnections:      maxConns,
		MaxConnectionsPerIP: maxPerIP,
		RateLimitPerSec:     ratePerSec,
		RateLimitBurst:      burst,
		Logger:              logger,
	})

	srv := &http.Server{
		Addr:              listenAddr,
		Handler:           gw.Handler(),
		ReadHeaderTimeout: 5 * time.Second,
	}

	ctx, stop := signal.NotifyContext(context.Background(), syscall.SIGINT, syscall.SIGTERM)
	defer stop()

	errCh := make(chan error, 1)
	go func() {
		logger.Printf("[gateway-go] listening on %s -> target=%s (allow_client_target=%v, max_conns=%d)",
			listenAddr, targetAddr, allowClientTarget, maxConns)
		if err := srv.ListenAndServe(); err != nil && !errors.Is(err, http.ErrServerClosed) {
			errCh <- err
		}
	}()

	select {
	case <-ctx.Done():
		logger.Printf("[gateway-go] shutting down...")
	case err := <-errCh:
		logger.Printf("[gateway-go] server error: %v", err)
	}

	shutdownCtx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
	defer cancel()
	_ = srv.Shutdown(shutdownCtx)
}

func envOrDefault(key, def string) string {
	if v := strings.TrimSpace(os.Getenv(key)); v != "" {
		return v
	}
	return def
}

func envInt(key string, def int) int {
	v := strings.TrimSpace(os.Getenv(key))
	if v == "" {
		return def
	}
	n, err := strconv.Atoi(v)
	if err != nil {
		return def
	}
	return n
}

func envFloat(key string, def float64) float64 {
	v := strings.TrimSpace(os.Getenv(key))
	if v == "" {
		return def
	}
	f, err := strconv.ParseFloat(v, 64)
	if err != nil {
		return def
	}
	return f
}

func envBool(key string, def bool) bool {
	v := strings.TrimSpace(strings.ToLower(os.Getenv(key)))
	switch v {
	case "1", "true", "yes", "on":
		return true
	case "0", "false", "no", "off":
		return false
	default:
		return def
	}
}
