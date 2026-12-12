package store

import (
	"context"
	"crypto/rand"
	"errors"
	"fmt"

	"github.com/jackc/pgx/v5"
	"github.com/jackc/pgx/v5/pgconn"
	"github.com/jackc/pgx/v5/pgxpool"
)

var (
	// ErrNotFound is returned when a requested record does not exist.
	ErrNotFound = errors.New("store: not found")
	// ErrAlreadyExists is returned when a unique constraint is violated.
	ErrAlreadyExists = errors.New("store: already exists")
	// ErrAccountExists is an alias for ErrAlreadyExists used when registering a duplicate username.
	ErrAccountExists = ErrAlreadyExists
	// ErrInvalidCredentials is returned when account credentials fail verification.
	ErrInvalidCredentials = errors.New("store: invalid credentials")
	// ErrDuplicateIdempotencyKey is returned when an operation with the same idempotency_key was already processed.
	ErrDuplicateIdempotencyKey = errors.New("store: duplicate idempotency key")
	// ErrSourceSlotEmpty is returned when TransferItemAtomic finds no item in the source slot.
	ErrSourceSlotEmpty = errors.New("store: source slot empty")
	// ErrTargetSlotOccupied is returned when TransferItemAtomic finds an existing item in the target slot.
	ErrTargetSlotOccupied = errors.New("store: target slot occupied")
	// ErrInvalidArgument is returned when caller input fails validation.
	ErrInvalidArgument = errors.New("store: invalid argument")
	// ErrAccountLocked is returned when an account is currently locked by another server.
	ErrAccountLocked = errors.New("store: account locked")
)

const (
	pgUniqueViolationCode     = "23505"
	pgForeignKeyViolationCode = "23503"
)

// Repository provides ACID PostgreSQL persistence for OpenWyd accounts,
// characters, items, guilds, rankings, audit logs, and WYD M extensions.
type Repository struct {
	pool *pgxpool.Pool
}

// New wraps an existing pgxpool.Pool in a Repository.
func New(pool *pgxpool.Pool) *Repository {
	return &Repository{pool: pool}
}

// Connect opens a pgxpool connection pool for dsn, pings PostgreSQL, and
// returns a ready Repository.
func Connect(ctx context.Context, dsn string) (*Repository, error) {
	if dsn == "" {
		return nil, fmt.Errorf("%w: empty PostgreSQL DSN", ErrInvalidArgument)
	}
	cfg, err := pgxpool.ParseConfig(dsn)
	if err != nil {
		return nil, fmt.Errorf("store: parse pgxpool config: %w", err)
	}
	pool, err := pgxpool.NewWithConfig(ctx, cfg)
	if err != nil {
		return nil, fmt.Errorf("store: create pgxpool: %w", err)
	}
	if err := pool.Ping(ctx); err != nil {
		pool.Close()
		return nil, fmt.Errorf("store: ping postgres: %w", err)
	}
	return &Repository{pool: pool}, nil
}

// Close closes the underlying pgxpool.
func (r *Repository) Close() {
	if r != nil && r.pool != nil {
		r.pool.Close()
	}
}

// Pool exposes the underlying pgxpool.Pool for migrations and diagnostics.
func (r *Repository) Pool() *pgxpool.Pool {
	if r == nil {
		return nil
	}
	return r.pool
}

type rowQuerier interface {
	Query(ctx context.Context, sql string, args ...any) (pgx.Rows, error)
}

func (r *Repository) withTx(ctx context.Context, fn func(tx pgx.Tx) error) error {
	return r.withTxOptions(ctx, pgx.TxOptions{IsoLevel: pgx.ReadCommitted}, fn)
}

func (r *Repository) withReadOnlyTx(ctx context.Context, fn func(tx pgx.Tx) error) error {
	return r.withTxOptions(ctx, pgx.TxOptions{
		IsoLevel:   pgx.RepeatableRead,
		AccessMode: pgx.ReadOnly,
	}, fn)
}

func (r *Repository) withTxOptions(ctx context.Context, opts pgx.TxOptions, fn func(tx pgx.Tx) error) error {
	if r == nil || r.pool == nil {
		return fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}
	tx, err := r.pool.BeginTx(ctx, opts)
	if err != nil {
		return fmt.Errorf("store: begin tx: %w", err)
	}
	defer func() {
		_ = tx.Rollback(ctx)
	}()

	if err := fn(tx); err != nil {
		return err
	}
	if err := tx.Commit(ctx); err != nil {
		return fmt.Errorf("store: commit tx: %w", err)
	}
	return nil
}

func isUniqueViolation(err error) bool {
	var pgErr *pgconn.PgError
	return errors.As(err, &pgErr) && pgErr.Code == pgUniqueViolationCode
}

func foreignKeyConstraintName(err error) (string, bool) {
	var pgErr *pgconn.PgError
	if errors.As(err, &pgErr) && pgErr.Code == pgForeignKeyViolationCode {
		return pgErr.ConstraintName, true
	}
	return "", false
}

func newUUIDv4() (string, error) {
	var b [16]byte
	if _, err := rand.Read(b[:]); err != nil {
		return "", fmt.Errorf("store: generate uuid: %w", err)
	}
	b[6] = (b[6] & 0x0f) | 0x40
	b[8] = (b[8] & 0x3f) | 0x80
	return fmt.Sprintf("%08x-%04x-%04x-%04x-%012x",
		b[0:4], b[4:6], b[6:8], b[8:10], b[10:16]), nil
}
