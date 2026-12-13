package dbsrv

import (
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"math"
	"net"
	"net/http"
	"net/netip"
	"regexp"
	"strconv"
	"strings"
	"sync"
	"time"
	"unicode/utf8"

	"github.com/jackc/pgx/v5/pgxpool"

	"openwyd/server-go/internal/migrate"
	"openwyd/server-go/internal/protocol"
	"openwyd/server-go/internal/store"
)

const (
	maxAuthBodyBytes     int64         = 16 << 10 // 16 KiB
	minAuthPasswordLen                 = 8
	maxAuthPasswordLen                 = protocol.AccountPassLength - 1 // 11 bytes (7.69 MSG_AccountLogin wire limit)
	defaultAuthRatePerS  float64       = 0.5                            // 30 requests/minute sustained per IP
	defaultAuthBurst                   = 10
	defaultAuthMaxIPs                  = 10000
	defaultAuthStaleTTL  time.Duration = 10 * time.Minute
	uniformAuthFailMsg                 = "invalid username or password"
)

var (
	authUsernameRegex        = regexp.MustCompile(`^[A-Za-z0-9_]{4,12}$`)
	authNumericPasswordRegex = regexp.MustCompile(`^[0-9]{4,6}$`)
	weakProdPasswords        = map[string]struct{}{
		"openwyd_dev": {},
		"admin":       {},
		"password":    {},
		"123456":      {},
		"postgres":    {},
		"changeme":    {},
	}
)

// AuthOption configures /v1/auth/* HTTP endpoints mounted on the sidecar mux.
type AuthOption func(*authConfig)

type authConfig struct {
	ratePerSec    float64
	burst         int
	maxTrackedIPs int
	staleAfter    time.Duration
}

// WithAuthRateLimit configures the per-IP token bucket rate (tokens/sec) and burst size
// enforced on /v1/auth/* endpoints.
func WithAuthRateLimit(ratePerSec float64, burst int) AuthOption {
	return func(c *authConfig) {
		if ratePerSec > 0 {
			c.ratePerSec = ratePerSec
		}
		if burst > 0 {
			c.burst = burst
		}
	}
}

// WithAuthMaxTrackedIPs caps the number of distinct client IP buckets retained in memory.
func WithAuthMaxTrackedIPs(maxIPs int) AuthOption {
	return func(c *authConfig) {
		if maxIPs > 0 {
			c.maxTrackedIPs = maxIPs
		}
	}
}

type authBucket struct {
	tokens   float64
	lastTick time.Time
	lastSeen time.Time
}

type authRateLimiter struct {
	mu            sync.Mutex
	ratePerSec    float64
	burst         float64
	maxTrackedIPs int
	staleAfter    time.Duration
	buckets       map[string]*authBucket
	now           func() time.Time
}

func newAuthRateLimiter(cfg authConfig) *authRateLimiter {
	return &authRateLimiter{
		ratePerSec:    cfg.ratePerSec,
		burst:         float64(cfg.burst),
		maxTrackedIPs: cfg.maxTrackedIPs,
		staleAfter:    cfg.staleAfter,
		buckets:       make(map[string]*authBucket),
		now:           time.Now,
	}
}

// allow consumes one token for ip. When denied, retryAfter indicates the wait duration.
func (l *authRateLimiter) allow(ip string) (bool, time.Duration) {
	if l == nil || l.ratePerSec <= 0 || l.burst <= 0 {
		return true, 0
	}

	l.mu.Lock()
	defer l.mu.Unlock()

	now := l.now()
	b, ok := l.buckets[ip]
	if !ok {
		if l.maxTrackedIPs > 0 && len(l.buckets) >= l.maxTrackedIPs {
			l.evictLocked(now)
		}
		b = &authBucket{
			tokens:   l.burst,
			lastTick: now,
			lastSeen: now,
		}
		l.buckets[ip] = b
	} else {
		elapsed := now.Sub(b.lastTick).Seconds()
		if elapsed > 0 {
			b.tokens += elapsed * l.ratePerSec
			if b.tokens > l.burst {
				b.tokens = l.burst
			}
			b.lastTick = now
		}
		b.lastSeen = now
	}

	if b.tokens < 1.0 {
		needed := 1.0 - b.tokens
		waitSec := needed / l.ratePerSec
		retry := time.Duration(math.Ceil(waitSec)) * time.Second
		if retry < time.Second {
			retry = time.Second
		}
		return false, retry
	}

	b.tokens -= 1.0
	return true, 0
}

func (l *authRateLimiter) evictLocked(now time.Time) {
	for k, v := range l.buckets {
		if now.Sub(v.lastSeen) >= l.staleAfter {
			delete(l.buckets, k)
		}
	}
	if len(l.buckets) < l.maxTrackedIPs {
		return
	}
	// Still at capacity: evict the least-recently-seen entry to keep memory strictly bounded.
	var oldestKey string
	var oldestTime time.Time
	first := true
	for k, v := range l.buckets {
		if first || v.lastSeen.Before(oldestTime) {
			oldestKey = k
			oldestTime = v.lastSeen
			first = false
		}
	}
	if !first {
		delete(l.buckets, oldestKey)
	}
}

// extractClientIP safely extracts the caller's IP address. X-Forwarded-For is honored only
// when RemoteAddr belongs to a loopback or private (RFC1918/ULA) trusted reverse proxy.
// When honored, X-Forwarded-For is walked from right to left, skipping trusted proxy hops,
// and returning the rightmost untrusted IP so spoofed leftmost entries cannot bypass limits.
func extractClientIP(r *http.Request) string {
	remoteHost := strings.TrimSpace(r.RemoteAddr)
	if host, _, err := net.SplitHostPort(remoteHost); err == nil {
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
	if remoteHost == "" {
		return "unknown"
	}
	return remoteHost
}

func isTrustedProxyAddr(addr netip.Addr) bool {
	unmapped := addr.Unmap()
	return unmapped.IsLoopback() || unmapped.IsPrivate()
}

type registerRequest struct {
	Username        string `json:"username"`
	Password        string `json:"password"`
	NumericPassword string `json:"numeric_password,omitempty"`
}

type changePasswordRequest struct {
	Username        string `json:"username"`
	OldPassword     string `json:"old_password"`
	NewPassword     string `json:"new_password"`
	NumericPassword string `json:"numeric_password,omitempty"`
}

// RegisterAuthRoutes mounts POST /v1/auth/register and POST /v1/auth/change-password
// onto mux with per-IP token-bucket rate limiting.
func RegisterAuthRoutes(mux *http.ServeMux, st Store, opts ...AuthOption) {
	cfg := authConfig{
		ratePerSec:    defaultAuthRatePerS,
		burst:         defaultAuthBurst,
		maxTrackedIPs: defaultAuthMaxIPs,
		staleAfter:    defaultAuthStaleTTL,
	}
	for _, opt := range opts {
		if opt != nil {
			opt(&cfg)
		}
	}
	limiter := newAuthRateLimiter(cfg)

	withLimit := func(next http.HandlerFunc) http.HandlerFunc {
		return func(w http.ResponseWriter, r *http.Request) {
			clientIP := extractClientIP(r)
			if allowed, retryAfter := limiter.allow(clientIP); !allowed {
				w.Header().Set("Retry-After", strconv.Itoa(int(math.Ceil(retryAfter.Seconds()))))
				writeJSONError(w, http.StatusTooManyRequests, "rate limit exceeded")
				return
			}
			next(w, r)
		}
	}

	mux.HandleFunc("POST /v1/auth/register", withLimit(func(w http.ResponseWriter, r *http.Request) {
		var req registerRequest
		if !decodeAuthJSONBody(w, r, &req) {
			return
		}
		username := strings.TrimSpace(req.Username)
		if err := validateAuthUsername(username); err != nil {
			writeJSONError(w, http.StatusBadRequest, err.Error())
			return
		}
		if err := validateAuthPassword(req.Password); err != nil {
			writeJSONError(w, http.StatusBadRequest, err.Error())
			return
		}
		if req.NumericPassword != "" {
			if err := validateNumericPassword(req.NumericPassword); err != nil {
				writeJSONError(w, http.StatusBadRequest, err.Error())
				return
			}
		}

		accountID, err := st.RegisterAccount(r.Context(), username, req.Password, req.NumericPassword)
		if err != nil {
			switch {
			case errors.Is(err, store.ErrAccountExists), errors.Is(err, store.ErrAlreadyExists):
				writeJSONError(w, http.StatusConflict, "username already exists")
			case errors.Is(err, store.ErrInvalidArgument):
				writeJSONError(w, http.StatusBadRequest, err.Error())
			default:
				writeJSONError(w, http.StatusInternalServerError, "failed to register account")
			}
			return
		}

		accIDCopy := accountID
		_ = st.RecordFunnelEvent(r.Context(), store.FunnelEvent{
			AccountID: &accIDCopy,
			EventName: "account_registered",
			Payload:   map[string]any{"username": username},
		})

		writeJSON(w, http.StatusCreated, map[string]any{
			"status":     "created",
			"account_id": accountID,
			"username":   username,
		})
	}))

	mux.HandleFunc("POST /v1/auth/change-password", withLimit(func(w http.ResponseWriter, r *http.Request) {
		var req changePasswordRequest
		if !decodeAuthJSONBody(w, r, &req) {
			return
		}
		username := strings.TrimSpace(req.Username)
		if err := validateAuthUsername(username); err != nil {
			writeJSONError(w, http.StatusBadRequest, err.Error())
			return
		}
		if req.OldPassword == "" || len(req.OldPassword) > maxAuthPasswordLen || strings.ContainsRune(req.OldPassword, 0) {
			writeJSONError(w, http.StatusBadRequest, "invalid old_password")
			return
		}
		if err := validateAuthPassword(req.NewPassword); err != nil {
			writeJSONError(w, http.StatusBadRequest, err.Error())
			return
		}
		if req.NumericPassword != "" {
			if err := validateNumericPassword(req.NumericPassword); err != nil {
				writeJSONError(w, http.StatusBadRequest, err.Error())
				return
			}
		}

		err := st.ChangePassword(r.Context(), username, req.OldPassword, req.NewPassword, req.NumericPassword)
		if err != nil {
			switch {
			case errors.Is(err, store.ErrInvalidCredentials), errors.Is(err, store.ErrNotFound):
				writeJSONError(w, http.StatusUnauthorized, uniformAuthFailMsg)
			case errors.Is(err, store.ErrInvalidArgument):
				writeJSONError(w, http.StatusBadRequest, err.Error())
			default:
				writeJSONError(w, http.StatusInternalServerError, "failed to change password")
			}
			return
		}

		writeJSON(w, http.StatusOK, map[string]any{
			"status":   "ok",
			"username": username,
		})
	}))
}

func decodeAuthJSONBody(w http.ResponseWriter, r *http.Request, dst any) bool {
	r.Body = http.MaxBytesReader(w, r.Body, maxAuthBodyBytes)
	dec := json.NewDecoder(r.Body)
	if err := dec.Decode(dst); err != nil {
		var maxBytesErr *http.MaxBytesError
		if errors.As(err, &maxBytesErr) {
			writeJSONError(w, http.StatusRequestEntityTooLarge, "request body too large")
			return false
		}
		writeJSONError(w, http.StatusBadRequest, "invalid JSON payload")
		return false
	}
	if err := dec.Decode(&struct{}{}); err != io.EOF {
		writeJSONError(w, http.StatusBadRequest, "invalid JSON payload")
		return false
	}
	return true
}

func validateAuthUsername(username string) error {
	if !authUsernameRegex.MatchString(username) {
		return errors.New("username must be 4-12 characters matching ^[A-Za-z0-9_]{4,12}$")
	}
	if migrate.IsReservedWindowsName(strings.ToUpper(username)) {
		return errors.New("username is reserved")
	}
	return nil
}

func validateAuthPassword(password string) error {
	if len(password) < minAuthPasswordLen || len(password) > maxAuthPasswordLen || utf8.RuneCountInString(password) < minAuthPasswordLen {
		return fmt.Errorf("password must be between %d and %d bytes (at least %d characters)", minAuthPasswordLen, maxAuthPasswordLen, minAuthPasswordLen)
	}
	if strings.TrimSpace(password) == "" {
		return errors.New("password must not be whitespace only")
	}
	if strings.ContainsRune(password, 0) {
		return errors.New("password contains invalid NUL character")
	}
	return nil
}

func validateNumericPassword(numeric string) error {
	if !authNumericPasswordRegex.MatchString(numeric) {
		return errors.New("numeric_password must be 4-6 digits")
	}
	return nil
}

// ValidateProductionConfig rejects unsafe settings when OPENWYD_ENV is production:
//   - OPENWYD_PUBLIC_DEMO enabled
//   - missing, unparseable, or weak/default/placeholder PostgreSQL credentials (empty password, openwyd_dev, changeme, replace_with_*)
func ValidateProductionConfig(env string, publicDemo bool, pgDSN string) error {
	normalizedEnv := strings.ToLower(strings.TrimSpace(env))
	if normalizedEnv != "production" && normalizedEnv != "prod" {
		return nil
	}

	if publicDemo {
		return errors.New("OPENWYD_PUBLIC_DEMO must be disabled (0) when OPENWYD_ENV=production")
	}

	trimmedDSN := strings.TrimSpace(pgDSN)
	if trimmedDSN == "" {
		return errors.New("OPENWYD_PG_DSN is required when OPENWYD_ENV=production")
	}
	if strings.Contains(strings.ToLower(trimmedDSN), "openwyd_dev") {
		return errors.New("OPENWYD_PG_DSN must not contain default weak credential 'openwyd_dev' in production")
	}

	cfg, err := pgxpool.ParseConfig(trimmedDSN)
	if err != nil {
		return fmt.Errorf("invalid OPENWYD_PG_DSN in production: %w", err)
	}
	pw := strings.TrimSpace(cfg.ConnConfig.Password)
	if pw == "" {
		return errors.New("OPENWYD_PG_DSN must specify a non-empty password in production")
	}
	lowerPW := strings.ToLower(pw)
	if _, weak := weakProdPasswords[lowerPW]; weak || strings.HasPrefix(lowerPW, "replace_with_") {
		return fmt.Errorf("OPENWYD_PG_DSN uses a forbidden weak/default/placeholder password in production")
	}
	return nil
}
