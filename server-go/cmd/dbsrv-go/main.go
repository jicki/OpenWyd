package main

import (
	"context"
	"errors"
	"log"
	"net"
	"net/http"
	"os"
	"os/signal"
	"strconv"
	"strings"
	"syscall"
	"time"

	"openwyd/server-go/internal/dbsrv"
	"openwyd/server-go/internal/liveops"
	"openwyd/server-go/internal/migrate"
	"openwyd/server-go/internal/store"
	"openwyd/server-go/migrations"
)

func main() {
	logger := log.New(os.Stdout, "", log.LstdFlags)

	dsn := strings.TrimSpace(os.Getenv("OPENWYD_PG_DSN"))
	if dsn == "" {
		logger.Fatal("[dbsrv-go] OPENWYD_PG_DSN is required")
	}

	env := strings.TrimSpace(os.Getenv("OPENWYD_ENV"))
	tcpAddr := envOrDefault("OPENWYD_DB_LISTEN", "0.0.0.0:7514")
	httpAddr := envOrDefault("OPENWYD_SIDECAR_LISTEN", "0.0.0.0:7515")
	serverGroup := envInt("OPENWYD_SERVER_GROUP", 0)
	sapphire := envInt("OPENWYD_SAPPHIRE", 4)
	publicDemo := envBool("OPENWYD_PUBLIC_DEMO", false)
	seedDbsrvDir := strings.TrimSpace(os.Getenv("OPENWYD_SEED_DBSRV_DIR"))
	seedCommonDir := strings.TrimSpace(os.Getenv("OPENWYD_SEED_COMMON_DIR"))
	adminToken := strings.TrimSpace(os.Getenv("OPENWYD_ADMIN_TOKEN"))

	if err := validateProductionConfig(env, publicDemo, dsn); err != nil {
		logger.Fatalf("[dbsrv-go] unsafe production configuration: %v", err)
	}

	ctx, stop := signal.NotifyContext(context.Background(), syscall.SIGINT, syscall.SIGTERM)
	defer stop()

	repo, err := connectWithRetry(ctx, dsn, 30, 1*time.Second, logger)
	if err != nil {
		logger.Fatalf("[dbsrv-go] connect postgres: %v", err)
	}
	defer repo.Close()

	if err := migrations.ApplyUp(ctx, repo.Pool()); err != nil {
		logger.Fatalf("[dbsrv-go] apply migrations: %v", err)
	}
	logger.Printf("[dbsrv-go] PostgreSQL migrations applied")

	// Clear stale login locks left behind by a previous crash or restart.
	if _, err := repo.Pool().Exec(ctx, `UPDATE accounts SET locked_by_server_id = NULL, locked_at = NULL WHERE locked_by_server_id IS NOT NULL`); err != nil {
		logger.Printf("[dbsrv-go] warn: clear stale login locks: %v", err)
	}

	// Idempotently seed initial CFileDB accounts & guilds (conflict=skip preserves live PG data).
	if seedDbsrvDir != "" || seedCommonDir != "" {
		report, err := migrate.ImportFromDir(ctx, repo, seedDbsrvDir, seedCommonDir, migrate.WithConflictPolicy(migrate.ConflictSkip))
		if err != nil {
			logger.Printf("[dbsrv-go] warn: seed import (%q, %q): %v", seedDbsrvDir, seedCommonDir, err)
		} else {
			logger.Printf("[dbsrv-go] seed import complete: imported=%d skipped=%d guild_status=%s",
				report.AccountsImported, report.AccountsSkipped, report.GuildInfo.Status)
		}
	}

	srv := dbsrv.NewServer(repo, dbsrv.Config{
		ServerGroup: int32(serverGroup),
		Sapphire:    int32(sapphire),
		PublicDemo:  publicDemo,
		Logger:      logger,
		HealthCheck: func(hctx context.Context) error {
			return repo.Pool().Ping(hctx)
		},
	})
	if err := srv.PreloadGuilds(ctx); err != nil {
		logger.Printf("[dbsrv-go] warn: preload guilds: %v", err)
	}

	tcpLn, err := net.Listen("tcp", tcpAddr)
	if err != nil {
		logger.Fatalf("[dbsrv-go] listen TCP %s: %v", tcpAddr, err)
	}
	logger.Printf("[dbsrv-go] listening TCP 7.69 DBServer on %s (public_demo=%v)", tcpAddr, publicDemo)

	liveOpsCC, err := liveops.NewConfigCenter(repo)
	if err != nil {
		logger.Fatalf("[dbsrv-go] init liveops config center: %v", err)
	}
	if err := liveOpsCC.LoadFromStore(ctx); err != nil {
		logger.Printf("[dbsrv-go] warn: load liveops config center (using embedded defaults): %v", err)
	}
	liveOpsSvc := liveops.NewService(repo, liveOpsCC)

	var sidecarCfg dbsrv.SidecarConfig
	sidecarCfg.LiveOpsConfigCenter = liveOpsCC
	sidecarCfg.LiveOpsService = liveOpsSvc
	sidecarCfg.LiveOpsHTTPConfig = liveops.HTTPConfig{
		AdminToken:   adminToken,
		ConfigCenter: liveOpsCC,
	}
	if adminToken != "" {
		sidecarCfg.AdminOptions = append(sidecarCfg.AdminOptions, dbsrv.WithAdminToken(adminToken))
	}

	httpSrv := &http.Server{
		Addr:              httpAddr,
		Handler:           dbsrv.NewSidecarHandlerWithConfig(srv, repo, sidecarCfg),
		ReadHeaderTimeout: 5 * time.Second,
	}

	errCh := make(chan error, 2)
	go func() {
		if err := srv.Serve(tcpLn); err != nil {
			errCh <- err
		}
	}()
	go func() {
		logger.Printf("[dbsrv-go] listening HTTP sidecar on %s", httpAddr)
		if err := httpSrv.ListenAndServe(); err != nil && !errors.Is(err, http.ErrServerClosed) {
			errCh <- err
		}
	}()

	select {
	case <-ctx.Done():
		logger.Printf("[dbsrv-go] shutting down...")
	case err := <-errCh:
		logger.Printf("[dbsrv-go] server error: %v", err)
	}

	shutdownCtx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
	defer cancel()
	_ = httpSrv.Shutdown(shutdownCtx)
	_ = srv.Close()
}

func connectWithRetry(ctx context.Context, dsn string, attempts int, delay time.Duration, logger *log.Logger) (*store.Repository, error) {
	var lastErr error
	for i := 1; i <= attempts; i++ {
		repo, err := store.Connect(ctx, dsn)
		if err == nil {
			return repo, nil
		}
		lastErr = err
		logger.Printf("[dbsrv-go] waiting for postgres (%d/%d): %v", i, attempts, err)
		select {
		case <-ctx.Done():
			return nil, ctx.Err()
		case <-time.After(delay):
		}
	}
	return nil, lastErr
}

func envOrDefault(key, def string) string {
	if v := strings.TrimSpace(os.Getenv(key)); v != "" {
		return v
	}
	return def
}

func validateProductionConfig(env string, publicDemo bool, pgDSN string) error {
	return dbsrv.ValidateProductionConfig(env, publicDemo, pgDSN)
}

func envBool(key string, def bool) bool {
	v := strings.ToLower(strings.TrimSpace(os.Getenv(key)))
	if v == "" {
		return def
	}
	switch v {
	case "1", "true", "yes", "on":
		return true
	case "0", "false", "no", "off":
		return false
	default:
		n, err := strconv.Atoi(v)
		if err != nil {
			return def
		}
		return n != 0
	}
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
