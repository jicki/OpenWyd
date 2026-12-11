package migrations

import (
	"context"
	"embed"
	"errors"
	"fmt"
	"io/fs"
	"sort"
	"strconv"
	"strings"

	"github.com/jackc/pgx/v5/pgxpool"
)

//go:embed *.sql
var sqlFiles embed.FS

// migrationAdvisoryLockKey is a fixed 64-bit PostgreSQL advisory lock key
// serializing concurrent migration runs ("OWYD_MIG" in ASCII).
const migrationAdvisoryLockKey int64 = 0x4F5759445F4D4947

type migrationPair struct {
	version int
	name    string
	upSQL   string
	downSQL string
}

func loadMigrations() ([]migrationPair, error) {
	entries, err := fs.ReadDir(sqlFiles, ".")
	if err != nil {
		return nil, fmt.Errorf("migrations: read embedded dir: %w", err)
	}

	byVersion := make(map[int]*migrationPair)
	for _, e := range entries {
		if e.IsDir() {
			continue
		}
		fname := e.Name()
		var direction string
		var stem string
		switch {
		case strings.HasSuffix(fname, ".up.sql"):
			direction = "up"
			stem = strings.TrimSuffix(fname, ".up.sql")
		case strings.HasSuffix(fname, ".down.sql"):
			direction = "down"
			stem = strings.TrimSuffix(fname, ".down.sql")
		default:
			continue
		}

		idx := strings.IndexByte(stem, '_')
		if idx <= 0 {
			return nil, fmt.Errorf("migrations: invalid filename %q (expected NNNN_name.{up,down}.sql)", fname)
		}
		ver, err := strconv.Atoi(stem[:idx])
		if err != nil || ver <= 0 {
			return nil, fmt.Errorf("migrations: invalid version prefix in %q", fname)
		}

		data, err := sqlFiles.ReadFile(fname)
		if err != nil {
			return nil, fmt.Errorf("migrations: read %q: %w", fname, err)
		}

		pair := byVersion[ver]
		if pair == nil {
			pair = &migrationPair{version: ver, name: stem}
			byVersion[ver] = pair
		}
		if direction == "up" {
			pair.upSQL = string(data)
		} else {
			pair.downSQL = string(data)
		}
	}

	list := make([]migrationPair, 0, len(byVersion))
	for _, pair := range byVersion {
		if strings.TrimSpace(pair.upSQL) == "" || strings.TrimSpace(pair.downSQL) == "" {
			return nil, fmt.Errorf("migrations: version %04d (%s) missing matching up/down SQL", pair.version, pair.name)
		}
		list = append(list, *pair)
	}
	sort.Slice(list, func(i, j int) bool {
		return list[i].version < list[j].version
	})
	return list, nil
}

// ApplyUp applies all pending versioned SQL migrations in ascending order.
// It is safe to call repeatedly (idempotent) and uses a PostgreSQL advisory lock
// to serialize concurrent migration callers.
func ApplyUp(ctx context.Context, pool *pgxpool.Pool) error {
	if pool == nil {
		return errors.New("migrations: nil pgxpool")
	}

	list, err := loadMigrations()
	if err != nil {
		return err
	}

	conn, err := pool.Acquire(ctx)
	if err != nil {
		return fmt.Errorf("migrations: acquire connection: %w", err)
	}
	defer conn.Release()

	if _, err := conn.Exec(ctx, `SELECT pg_advisory_lock($1)`, migrationAdvisoryLockKey); err != nil {
		return fmt.Errorf("migrations: acquire advisory lock: %w", err)
	}
	defer func() {
		_, _ = conn.Exec(context.Background(), `SELECT pg_advisory_unlock($1)`, migrationAdvisoryLockKey)
	}()

	if _, err := conn.Exec(ctx, `
		CREATE TABLE IF NOT EXISTS schema_migrations (
			version    INTEGER     PRIMARY KEY,
			name       TEXT        NOT NULL,
			applied_at TIMESTAMPTZ NOT NULL DEFAULT NOW()
		)
	`); err != nil {
		return fmt.Errorf("migrations: ensure schema_migrations table: %w", err)
	}

	applied := make(map[int]bool)
	rows, err := conn.Query(ctx, `SELECT version FROM schema_migrations`)
	if err != nil {
		return fmt.Errorf("migrations: query applied versions: %w", err)
	}
	for rows.Next() {
		var v int
		if err := rows.Scan(&v); err != nil {
			rows.Close()
			return fmt.Errorf("migrations: scan applied version: %w", err)
		}
		applied[v] = true
	}
	rows.Close()
	if err := rows.Err(); err != nil {
		return fmt.Errorf("migrations: iterate applied versions: %w", err)
	}

	for _, m := range list {
		if applied[m.version] {
			continue
		}
		tx, err := conn.Begin(ctx)
		if err != nil {
			return fmt.Errorf("migrations: begin up %04d: %w", m.version, err)
		}
		if _, err := tx.Exec(ctx, m.upSQL); err != nil {
			_ = tx.Rollback(ctx)
			return fmt.Errorf("migrations: exec up %04d (%s): %w", m.version, m.name, err)
		}
		if _, err := tx.Exec(ctx, `INSERT INTO schema_migrations (version, name) VALUES ($1, $2)`, m.version, m.name); err != nil {
			_ = tx.Rollback(ctx)
			return fmt.Errorf("migrations: record version %04d: %w", m.version, err)
		}
		if err := tx.Commit(ctx); err != nil {
			return fmt.Errorf("migrations: commit up %04d: %w", m.version, err)
		}
	}

	return nil
}

// ApplyDown rolls back all applied migrations in descending version order and
// removes the schema_migrations tracking table. Calling ApplyDown on an empty
// database is a no-op (idempotent).
func ApplyDown(ctx context.Context, pool *pgxpool.Pool) error {
	if pool == nil {
		return errors.New("migrations: nil pgxpool")
	}

	list, err := loadMigrations()
	if err != nil {
		return err
	}
	byVersion := make(map[int]migrationPair, len(list))
	for _, m := range list {
		byVersion[m.version] = m
	}

	conn, err := pool.Acquire(ctx)
	if err != nil {
		return fmt.Errorf("migrations: acquire connection: %w", err)
	}
	defer conn.Release()

	if _, err := conn.Exec(ctx, `SELECT pg_advisory_lock($1)`, migrationAdvisoryLockKey); err != nil {
		return fmt.Errorf("migrations: acquire advisory lock: %w", err)
	}
	defer func() {
		_, _ = conn.Exec(context.Background(), `SELECT pg_advisory_unlock($1)`, migrationAdvisoryLockKey)
	}()

	var regclass *string
	if err := conn.QueryRow(ctx, `SELECT to_regclass('public.schema_migrations')::text`).Scan(&regclass); err != nil {
		return fmt.Errorf("migrations: check schema_migrations: %w", err)
	}
	if regclass == nil {
		return nil
	}

	rows, err := conn.Query(ctx, `SELECT version FROM schema_migrations ORDER BY version DESC`)
	if err != nil {
		return fmt.Errorf("migrations: query applied versions: %w", err)
	}
	var appliedDesc []int
	for rows.Next() {
		var v int
		if err := rows.Scan(&v); err != nil {
			rows.Close()
			return fmt.Errorf("migrations: scan applied version: %w", err)
		}
		appliedDesc = append(appliedDesc, v)
	}
	rows.Close()
	if err := rows.Err(); err != nil {
		return fmt.Errorf("migrations: iterate applied versions: %w", err)
	}

	for _, ver := range appliedDesc {
		m, ok := byVersion[ver]
		if !ok {
			return fmt.Errorf("migrations: no embedded down script for applied version %04d", ver)
		}
		tx, err := conn.Begin(ctx)
		if err != nil {
			return fmt.Errorf("migrations: begin down %04d: %w", m.version, err)
		}
		if _, err := tx.Exec(ctx, m.downSQL); err != nil {
			_ = tx.Rollback(ctx)
			return fmt.Errorf("migrations: exec down %04d (%s): %w", m.version, m.name, err)
		}
		if _, err := tx.Exec(ctx, `DELETE FROM schema_migrations WHERE version = $1`, m.version); err != nil {
			_ = tx.Rollback(ctx)
			return fmt.Errorf("migrations: delete version %04d: %w", m.version, err)
		}
		if err := tx.Commit(ctx); err != nil {
			return fmt.Errorf("migrations: commit down %04d: %w", m.version, err)
		}
	}

	if _, err := conn.Exec(ctx, `DROP TABLE IF EXISTS schema_migrations`); err != nil {
		return fmt.Errorf("migrations: drop schema_migrations: %w", err)
	}

	return nil
}

// AppliedVersions returns the sorted ascending list of applied migration versions.
// Returns an empty slice if schema_migrations does not exist yet.
func AppliedVersions(ctx context.Context, pool *pgxpool.Pool) ([]int, error) {
	if pool == nil {
		return nil, errors.New("migrations: nil pgxpool")
	}
	var regclass *string
	if err := pool.QueryRow(ctx, `SELECT to_regclass('public.schema_migrations')::text`).Scan(&regclass); err != nil {
		return nil, fmt.Errorf("migrations: check schema_migrations: %w", err)
	}
	if regclass == nil {
		return nil, nil
	}
	rows, err := pool.Query(ctx, `SELECT version FROM schema_migrations ORDER BY version ASC`)
	if err != nil {
		return nil, fmt.Errorf("migrations: query applied versions: %w", err)
	}
	defer rows.Close()

	var versions []int
	for rows.Next() {
		var v int
		if err := rows.Scan(&v); err != nil {
			return nil, fmt.Errorf("migrations: scan applied version: %w", err)
		}
		versions = append(versions, v)
	}
	if err := rows.Err(); err != nil {
		return nil, fmt.Errorf("migrations: iterate applied versions: %w", err)
	}
	return versions, nil
}
