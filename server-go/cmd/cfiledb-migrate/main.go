package main

import (
	"context"
	"encoding/json"
	"errors"
	"flag"
	"fmt"
	"io"
	"os"
	"os/signal"
	"strings"
	"syscall"

	"openwyd/server-go/internal/migrate"
	"openwyd/server-go/internal/store"
	"openwyd/server-go/migrations"
)

var errVerifyMismatch = errors.New("verification mismatch detected")

func main() {
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()

	if err := run(ctx, os.Args[1:], os.Stdout, os.Stderr); err != nil {
		if !errors.Is(err, errVerifyMismatch) {
			fmt.Fprintf(os.Stderr, "error: %v\n", err)
		}
		os.Exit(1)
	}
}

func run(ctx context.Context, args []string, stdout, stderr io.Writer) error {
	fs := flag.NewFlagSet("cfiledb-migrate", flag.ContinueOnError)
	fs.SetOutput(stderr)

	var (
		mode            string
		dsn             string
		dbsrvDir        string
		commonDir       string
		dryRun          bool
		onConflictRaw   string
		applyMigrations bool
		jsonOutput      bool
	)

	fs.StringVar(&mode, "mode", "", "operation mode: import|export|verify (required)")
	fs.StringVar(&dsn, "dsn", os.Getenv("OPENWYD_PG_DSN"), "PostgreSQL DSN (or set OPENWYD_PG_DSN)")
	fs.StringVar(&dbsrvDir, "dbsrv-dir", "", "path to CFileDB DBSrv run directory (contains account/ and char/)")
	fs.StringVar(&commonDir, "common-dir", "", "path to Common directory (contains GuildInfo)")
	fs.BoolVar(&dryRun, "dry-run", false, "simulate import/export without modifying PostgreSQL or disk")
	fs.StringVar(&onConflictRaw, "on-conflict", string(migrate.ConflictOverwrite), "conflict policy: skip|overwrite")
	fs.BoolVar(&applyMigrations, "apply-migrations", true, "apply embedded SQL migrations automatically before non-dry-run import")
	fs.BoolVar(&jsonOutput, "json", false, "emit machine-readable JSON report")

	if err := fs.Parse(args); err != nil {
		return err
	}

	mode = strings.ToLower(strings.TrimSpace(mode))
	switch mode {
	case "import", "export", "verify":
	default:
		return fmt.Errorf("invalid --mode %q: must be import, export, or verify", mode)
	}

	dsn = strings.TrimSpace(dsn)
	if dsn == "" {
		return errors.New("--dsn is required (or set OPENWYD_PG_DSN)")
	}
	if strings.TrimSpace(dbsrvDir) == "" && strings.TrimSpace(commonDir) == "" {
		return errors.New("at least one of --dbsrv-dir or --common-dir must be provided")
	}

	conflictPolicy, err := migrate.ParseConflictPolicy(onConflictRaw)
	if err != nil {
		return err
	}

	repo, err := store.Connect(ctx, dsn)
	if err != nil {
		return fmt.Errorf("connect PostgreSQL: %w", err)
	}
	defer repo.Close()

	opts := []migrate.Option{
		migrate.WithDryRun(dryRun),
		migrate.WithConflictPolicy(conflictPolicy),
	}

	switch mode {
	case "import":
		if applyMigrations && !dryRun {
			if err := migrations.ApplyUp(ctx, repo.Pool()); err != nil {
				return fmt.Errorf("apply migrations: %w", err)
			}
		}
		report, err := migrate.ImportFromDir(ctx, repo, dbsrvDir, commonDir, opts...)
		if err != nil {
			return err
		}
		return emitImportReport(stdout, report, jsonOutput)

	case "export":
		report, err := migrate.ExportToDir(ctx, repo, dbsrvDir, commonDir, opts...)
		if err != nil {
			return err
		}
		return emitExportReport(stdout, report, jsonOutput)

	case "verify":
		report, err := migrate.VerifyDir(ctx, repo, dbsrvDir, commonDir, opts...)
		if err != nil {
			return err
		}
		if err := emitVerifyReport(stdout, report, jsonOutput); err != nil {
			return err
		}
		if !report.Matched {
			return errVerifyMismatch
		}
		return nil
	}

	return nil
}

func emitJSON(w io.Writer, v any) error {
	enc := json.NewEncoder(w)
	enc.SetIndent("", "  ")
	return enc.Encode(v)
}

func emitImportReport(w io.Writer, r migrate.ImportReport, asJSON bool) error {
	if asJSON {
		return emitJSON(w, r)
	}
	fmt.Fprintf(w, "Mode: import (dry_run=%v, on_conflict=%s)\n", r.DryRun, r.OnConflict)
	fmt.Fprintf(w, "Accounts: imported=%d overwritten=%d skipped=%d filtered=%d\n",
		r.AccountsImported, r.AccountsOverwritten, r.AccountsSkipped, len(r.Filtered))
	for _, a := range r.Accounts {
		fmt.Fprintf(w, "  [%-11s] %-16s %s (%d B) sha256=%s\n",
			a.Status, a.AccountName, a.RelativePath, a.Bytes, a.SHA256)
	}
	if r.GuildInfo.Status != "not-configured" {
		fmt.Fprintf(w, "GuildInfo: status=%s found=%v bytes=%d non_zero=%d sha256=%s\n",
			r.GuildInfo.Status, r.GuildInfo.Found, r.GuildInfo.Bytes, r.GuildInfo.NonZeroEntries, r.GuildInfo.SHA256)
	}
	for _, f := range r.Filtered {
		fmt.Fprintf(w, "  [filtered   ] %s (%s): %s\n", f.Path, f.Name, f.Reason)
	}
	return nil
}

func emitExportReport(w io.Writer, r migrate.ExportReport, asJSON bool) error {
	if asJSON {
		return emitJSON(w, r)
	}
	fmt.Fprintf(w, "Mode: export (dry_run=%v, on_conflict=%s)\n", r.DryRun, r.OnConflict)
	fmt.Fprintf(w, "Accounts: exported=%d overwritten=%d skipped=%d char_files=%d filtered=%d\n",
		r.AccountsExported, r.AccountsOverwritten, r.AccountsSkipped, r.CharFilesWritten, len(r.Filtered))
	for _, a := range r.Accounts {
		fmt.Fprintf(w, "  [%-11s] %-16s %s (%d B) sha256=%s\n",
			a.Status, a.AccountName, a.RelativePath, a.Bytes, a.SHA256)
	}
	if r.GuildInfo.Status != "not-configured" {
		fmt.Fprintf(w, "GuildInfo: status=%s bytes=%d non_zero=%d sha256=%s\n",
			r.GuildInfo.Status, r.GuildInfo.Bytes, r.GuildInfo.NonZeroEntries, r.GuildInfo.SHA256)
	}
	for _, f := range r.Filtered {
		fmt.Fprintf(w, "  [filtered   ] %s (%s): %s\n", f.Path, f.Name, f.Reason)
	}
	return nil
}

func emitVerifyReport(w io.Writer, r migrate.VerifyReport, asJSON bool) error {
	if asJSON {
		return emitJSON(w, r)
	}
	overall := "PASS"
	if !r.Matched {
		overall = "FAIL"
	}
	fmt.Fprintf(w, "Mode: verify (%s)\n", overall)
	fmt.Fprintf(w, "Accounts: checked=%d matched=%d failed=%d extra_in_db=%d filtered=%d\n",
		r.AccountsChecked, r.AccountsMatched, r.AccountsFailed, len(r.ExtraInDatabase), len(r.Filtered))
	for _, a := range r.Accounts {
		status := "MATCH"
		if !a.Matched {
			status = "MISMATCH"
		}
		fmt.Fprintf(w, "  [%-8s] %-16s %s src_sha256=%s db_sha256=%s",
			status, a.AccountName, a.RelativePath, a.SourceSHA256, a.DatabaseSHA256)
		if a.Error != "" {
			fmt.Fprintf(w, " err=%q", a.Error)
		}
		fmt.Fprintln(w)
	}
	if r.GuildInfo.Checked || r.GuildInfo.Error != "" {
		gStatus := "MATCH"
		if !r.GuildInfo.Matched {
			gStatus = "MISMATCH"
		}
		fmt.Fprintf(w, "GuildInfo: [%s] src_bytes=%d db_bytes=%d src_sha256=%s db_sha256=%s",
			gStatus, r.GuildInfo.SourceBytes, r.GuildInfo.DatabaseBytes, r.GuildInfo.SourceSHA256, r.GuildInfo.DatabaseSHA256)
		if r.GuildInfo.Error != "" {
			fmt.Fprintf(w, " err=%q", r.GuildInfo.Error)
		}
		fmt.Fprintln(w)
	}
	for _, extra := range r.ExtraInDatabase {
		fmt.Fprintf(w, "  [extra-db] %s\n", extra)
	}
	for _, f := range r.Filtered {
		fmt.Fprintf(w, "  [filtered] %s (%s): %s\n", f.Path, f.Name, f.Reason)
	}
	return nil
}
