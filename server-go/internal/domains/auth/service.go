package auth

import (
	"context"
	"errors"
	"fmt"
	"strings"

	"openwyd/server-go/internal/protocol"
	"openwyd/server-go/internal/savefmt"
	"openwyd/server-go/internal/store"
)

var (
	// ErrInvalidRequest indicates missing or malformed auth parameters.
	ErrInvalidRequest = errors.New("auth: invalid request")
	// ErrInvalidCredentials indicates an unknown account or mismatched password.
	ErrInvalidCredentials = errors.New("auth: invalid credentials")
	// ErrAccountBlocked indicates the account is blocked from logging in.
	ErrAccountBlocked = errors.New("auth: account is blocked")
	// ErrAlreadyLoggedIn indicates another server already holds the single-session login lock.
	ErrAlreadyLoggedIn = errors.New("auth: account already logged in")
)

// Store is the persistence contract required by the auth domain.
// *store.Repository satisfies this interface.
type Store interface {
	GetAccountByUsername(ctx context.Context, username string) (*store.AccountRecord, error)
	VerifyAndUpgradePassword(ctx context.Context, username, plain string) (bool, error)
	AcquireLoginLock(ctx context.Context, username string, serverID int) (bool, error)
	ReleaseLoginLock(ctx context.Context, username string) error
	LoadAccountSnapshot(ctx context.Context, username string) (*savefmt.AccountFile, error)
	SaveAccountSnapshot(ctx context.Context, acc *savefmt.AccountFile) error
}

var _ Store = (*store.Repository)(nil)

// LoginRequest carries credentials and client session metadata for authentication.
type LoginRequest struct {
	Username      string
	Password      string
	ServerID      int
	ClientVersion int32
	AdapterName   [4]int32
}

// LoginResult is returned on successful authentication and login lock acquisition.
type LoginResult struct {
	AccountID int64
	Username  string
	ServerID  int
	Locked    bool
	IsBlocked bool
	Snapshot  *savefmt.AccountFile
}

// SessionLogoutRequest describes an account logout with an optional final snapshot save.
type SessionLogoutRequest struct {
	Username string
	Snapshot *savefmt.AccountFile
}

// Service defines the modular auth domain boundary.
type Service interface {
	Authenticate(ctx context.Context, req LoginRequest) (*LoginResult, error)
	AuthenticatePacket(ctx context.Context, pkt protocol.AccountLoginPacket, serverID int) (*LoginResult, error)
	Logout(ctx context.Context, req SessionLogoutRequest) error
	GetAccount(ctx context.Context, username string) (*store.AccountRecord, error)
}

// DefaultService implements Service on top of Store.
type DefaultService struct {
	store Store
}

var _ Service = (*DefaultService)(nil)

// NewService constructs a DefaultService backed by st.
func NewService(st Store) *DefaultService {
	return &DefaultService{store: st}
}

// Authenticate verifies credentials, checks block status, acquires the single-session
// login lock, and loads the account snapshot.
func (s *DefaultService) Authenticate(ctx context.Context, req LoginRequest) (*LoginResult, error) {
	if s == nil || s.store == nil {
		return nil, fmt.Errorf("%w: auth store is nil", ErrInvalidRequest)
	}
	username := strings.TrimSpace(req.Username)
	if username == "" || req.Password == "" {
		return nil, fmt.Errorf("%w: username and password are required", ErrInvalidRequest)
	}

	acc, err := s.store.GetAccountByUsername(ctx, username)
	if err != nil {
		if errors.Is(err, store.ErrNotFound) {
			return nil, ErrInvalidCredentials
		}
		return nil, fmt.Errorf("auth: lookup account %q: %w", username, err)
	}
	if acc.IsBlocked {
		return nil, ErrAccountBlocked
	}

	ok, err := s.store.VerifyAndUpgradePassword(ctx, username, req.Password)
	if err != nil {
		return nil, fmt.Errorf("auth: verify password for %q: %w", username, err)
	}
	if !ok {
		return nil, ErrInvalidCredentials
	}

	locked, err := s.store.AcquireLoginLock(ctx, username, req.ServerID)
	if err != nil {
		return nil, fmt.Errorf("auth: acquire login lock for %q: %w", username, err)
	}
	if !locked {
		return nil, ErrAlreadyLoggedIn
	}

	snap, err := s.store.LoadAccountSnapshot(ctx, username)
	if err != nil {
		_ = s.store.ReleaseLoginLock(ctx, username)
		return nil, fmt.Errorf("auth: load account snapshot for %q: %w", username, err)
	}

	return &LoginResult{
		AccountID: acc.ID,
		Username:  acc.Username,
		ServerID:  req.ServerID,
		Locked:    true,
		IsBlocked: acc.IsBlocked,
		Snapshot:  snap,
	}, nil
}

// AuthenticatePacket adapts a 7.69 AccountLoginPacket into Authenticate.
func (s *DefaultService) AuthenticatePacket(ctx context.Context, pkt protocol.AccountLoginPacket, serverID int) (*LoginResult, error) {
	return s.Authenticate(ctx, LoginRequest{
		Username:      pkt.AccountName,
		Password:      pkt.AccountPassword,
		ServerID:      serverID,
		ClientVersion: pkt.ClientVersion,
		AdapterName:   pkt.AdapterName,
	})
}

// Logout persists an optional final account snapshot and releases the login lock.
func (s *DefaultService) Logout(ctx context.Context, req SessionLogoutRequest) error {
	if s == nil || s.store == nil {
		return fmt.Errorf("%w: auth store is nil", ErrInvalidRequest)
	}
	username := strings.TrimSpace(req.Username)
	if username == "" {
		return fmt.Errorf("%w: username is required", ErrInvalidRequest)
	}
	if req.Snapshot != nil {
		if err := s.store.SaveAccountSnapshot(ctx, req.Snapshot); err != nil {
			return fmt.Errorf("auth: save snapshot on logout for %q: %w", username, err)
		}
	}
	if err := s.store.ReleaseLoginLock(ctx, username); err != nil {
		return fmt.Errorf("auth: release login lock for %q: %w", username, err)
	}
	return nil
}

// GetAccount fetches normalized account metadata by username.
func (s *DefaultService) GetAccount(ctx context.Context, username string) (*store.AccountRecord, error) {
	if s == nil || s.store == nil {
		return nil, fmt.Errorf("%w: auth store is nil", ErrInvalidRequest)
	}
	return s.store.GetAccountByUsername(ctx, username)
}
