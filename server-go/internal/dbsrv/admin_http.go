package dbsrv

import (
	"crypto/subtle"
	"encoding/json"
	"errors"
	"io"
	"math"
	"net/http"
	"strconv"
	"strings"
	"time"

	"openwyd/server-go/internal/store"
)

const (
	defaultAdminAuditLimit = 50
	maxAdminAuditLimit     = 200
	minSeasonMaxTier       = 1
	maxSeasonMaxTier       = 60
)

// AdminOption configures /v1/admin/* internal GM ops & audit HTTP endpoints.
type AdminOption func(*adminConfig)

type adminConfig struct {
	token              string
	onlineSessionCount func() int
	onSeasonUpdated    func()
}

// WithAdminToken sets the required Bearer token for /v1/admin/* endpoints.
// When empty or unset, all /v1/admin/* endpoints return 403 Forbidden.
func WithAdminToken(token string) AdminOption {
	return func(c *adminConfig) {
		c.token = strings.TrimSpace(token)
	}
}

// WithOnlineSessionCounter overrides how /v1/admin/summary reads the active online session count.
func WithOnlineSessionCounter(fn func() int) AdminOption {
	return func(c *adminConfig) {
		c.onlineSessionCount = fn
	}
}

// WithOnSeasonUpdated registers a callback invoked after PUT /v1/admin/seasons/active
// persists a new active season configuration.
func WithOnSeasonUpdated(fn func()) AdminOption {
	return func(c *adminConfig) {
		c.onSeasonUpdated = fn
	}
}

type adminBanRequest struct {
	Reason string `json:"reason,omitempty"`
	Actor  string `json:"actor,omitempty"`
}

type adminSeasonActiveRequest struct {
	SeasonID      int32          `json:"season_id"`
	Name          string         `json:"name"`
	StartsAt      string         `json:"starts_at,omitempty"`
	EndsAt        string         `json:"ends_at,omitempty"`
	PointsPerTier *int           `json:"points_per_tier,omitempty"`
	MaxTier       *int           `json:"max_tier,omitempty"`
	Config        map[string]any `json:"config_json,omitempty"`
	Actor         string         `json:"actor,omitempty"`
	Reason        string         `json:"reason,omitempty"`
}

type adminSummaryResponse struct {
	OnlineSessions  int                  `json:"online_sessions"`
	TotalAccounts   int64                `json:"total_accounts"`
	TotalCharacters int64                `json:"total_characters"`
	ActiveSeason    *seasonConfigPayload `json:"active_season"`
	DBHealth        string               `json:"db_health"`
}

type itemAuditLogPayload struct {
	ID             int64          `json:"id"`
	EventID        string         `json:"event_id"`
	IdempotencyKey string         `json:"idempotency_key"`
	ActorID        int64          `json:"actor_id"`
	Action         string         `json:"action"`
	FromOwnerType  string         `json:"from_owner_type,omitempty"`
	FromOwnerID    int64          `json:"from_owner_id,omitempty"`
	FromSlot       int16          `json:"from_slot"`
	ToOwnerType    string         `json:"to_owner_type,omitempty"`
	ToOwnerID      int64          `json:"to_owner_id,omitempty"`
	ToSlot         int16          `json:"to_slot"`
	ItemSnapshot   map[string]any `json:"item_snapshot"`
	CreatedAt      string         `json:"created_at"`
}

type adminAuditLogPayload struct {
	ID        int64          `json:"id"`
	Actor     string         `json:"actor"`
	Action    string         `json:"action"`
	Target    string         `json:"target"`
	Reason    string         `json:"reason,omitempty"`
	Details   map[string]any `json:"details"`
	CreatedAt string         `json:"created_at"`
}

// RegisterAdminRoutes mounts token-protected internal GM operations and audit routes
// under /v1/admin/* onto mux.
func RegisterAdminRoutes(mux *http.ServeMux, srv *Server, st Store, opts ...AdminOption) {
	var cfg adminConfig
	for _, opt := range opts {
		if opt != nil {
			opt(&cfg)
		}
	}

	requireAuth := func(next http.HandlerFunc) http.HandlerFunc {
		return func(w http.ResponseWriter, r *http.Request) {
			if cfg.token == "" {
				writeJSONError(w, http.StatusForbidden, "admin API is disabled")
				return
			}
			const bearerPrefix = "Bearer "
			authHdr := r.Header.Get("Authorization")
			if !strings.HasPrefix(authHdr, bearerPrefix) {
				w.Header().Set("WWW-Authenticate", `Bearer realm="openwyd-admin"`)
				writeJSONError(w, http.StatusUnauthorized, "unauthorized")
				return
			}
			provided := authHdr[len(bearerPrefix):]
			if len(provided) == 0 || subtle.ConstantTimeCompare([]byte(provided), []byte(cfg.token)) != 1 {
				w.Header().Set("WWW-Authenticate", `Bearer realm="openwyd-admin"`)
				writeJSONError(w, http.StatusUnauthorized, "unauthorized")
				return
			}
			next(w, r)
		}
	}

	// Catch-all guard so any unknown /v1/admin/* path still enforces 403/401 first.
	mux.HandleFunc("/v1/admin/", requireAuth(func(w http.ResponseWriter, _ *http.Request) {
		writeJSONError(w, http.StatusNotFound, "not found")
	}))

	mux.HandleFunc("GET /v1/admin/summary", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		onlineSessions := 0
		if cfg.onlineSessionCount != nil {
			onlineSessions = cfg.onlineSessionCount()
		} else if srv != nil {
			onlineSessions = srv.ActiveSessionCount()
		}

		if srv != nil && srv.cfg.HealthCheck != nil {
			if err := srv.cfg.HealthCheck(r.Context()); err != nil {
				writeJSON(w, http.StatusOK, adminSummaryResponse{
					OnlineSessions: onlineSessions,
					DBHealth:       "unhealthy",
				})
				return
			}
		}

		counts, err := st.GetAdminSummaryCounts(r.Context())
		if err != nil {
			writeJSON(w, http.StatusOK, adminSummaryResponse{
				OnlineSessions: onlineSessions,
				DBHealth:       "unhealthy",
			})
			return
		}

		activeSeason := defaultActiveSeasonPayload()
		seasonCfg, err := st.GetActiveSeasonConfig(r.Context())
		if err != nil && !errors.Is(err, store.ErrNotFound) {
			writeJSON(w, http.StatusOK, adminSummaryResponse{
				OnlineSessions: onlineSessions,
				DBHealth:       "unhealthy",
			})
			return
		}
		if err == nil && seasonCfg != nil {
			cfgMap := seasonCfg.Config
			if cfgMap == nil {
				cfgMap = map[string]any{}
			}
			activeSeason = seasonConfigPayload{
				SeasonID: seasonCfg.SeasonID,
				Name:     seasonCfg.Name,
				StartsAt: seasonCfg.StartsAt.UTC().Format(time.RFC3339),
				EndsAt:   seasonCfg.EndsAt.UTC().Format(time.RFC3339),
				Active:   seasonCfg.Active,
				Config:   cfgMap,
			}
		}

		writeJSON(w, http.StatusOK, adminSummaryResponse{
			OnlineSessions:  onlineSessions,
			TotalAccounts:   counts.TotalAccounts,
			TotalCharacters: counts.TotalCharacters,
			ActiveSeason:    &activeSeason,
			DBHealth:        "ok",
		})
	}))

	handleAccountBlock := func(blocked bool) http.HandlerFunc {
		return requireAuth(func(w http.ResponseWriter, r *http.Request) {
			name := strings.TrimSpace(r.PathValue("name"))
			if name == "" {
				writeJSONError(w, http.StatusBadRequest, "account name is required")
				return
			}
			var req adminBanRequest
			if !decodeOptionalJSONBody(w, r, &req) {
				return
			}
			actor := strings.TrimSpace(req.Actor)
			if actor == "" {
				actor = "admin"
			}
			reason := strings.TrimSpace(req.Reason)

			rec, err := st.SetAccountBlocked(r.Context(), name, blocked, reason, actor)
			if err != nil {
				writeStoreError(w, err)
				return
			}
			kickedOnline := false
			if blocked && srv != nil {
				kickedOnline = srv.KickOnlineAccount(rec.Username, 1)
			}
			resp := map[string]any{
				"status":     "ok",
				"account_id": rec.ID,
				"username":   rec.Username,
				"banned":     rec.IsBlocked,
				"is_blocked": rec.IsBlocked,
				"reason":     reason,
				"actor":      actor,
			}
			if blocked {
				resp["kicked_online"] = kickedOnline
			}
			writeJSON(w, http.StatusOK, resp)
		})
	}

	mux.HandleFunc("POST /v1/admin/accounts/{name}/ban", handleAccountBlock(true))
	mux.HandleFunc("POST /v1/admin/accounts/{name}/unban", handleAccountBlock(false))

	mux.HandleFunc("GET /v1/admin/audit/items", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		var charID int64
		if rawCharID := strings.TrimSpace(r.URL.Query().Get("character_id")); rawCharID != "" {
			parsed, err := strconv.ParseInt(rawCharID, 10, 64)
			if err != nil || parsed <= 0 {
				writeJSONError(w, http.StatusBadRequest, "character_id must be a positive integer")
				return
			}
			charID = parsed
		}

		limit, ok := parseAdminAuditLimit(w, r)
		if !ok {
			return
		}

		logs, err := st.ListItemAuditLogs(r.Context(), charID, limit)
		if err != nil {
			writeStoreError(w, err)
			return
		}

		items := make([]itemAuditLogPayload, 0, len(logs))
		for _, l := range logs {
			snap := l.ItemSnapshot
			if snap == nil {
				snap = map[string]any{}
			}
			createdAt := ""
			if !l.CreatedAt.IsZero() {
				createdAt = l.CreatedAt.UTC().Format(time.RFC3339)
			}
			items = append(items, itemAuditLogPayload{
				ID:             l.ID,
				EventID:        l.EventID,
				IdempotencyKey: l.IdempotencyKey,
				ActorID:        l.ActorID,
				Action:         l.Action,
				FromOwnerType:  l.FromOwnerType,
				FromOwnerID:    l.FromOwnerID,
				FromSlot:       l.FromSlot,
				ToOwnerType:    l.ToOwnerType,
				ToOwnerID:      l.ToOwnerID,
				ToSlot:         l.ToSlot,
				ItemSnapshot:   snap,
				CreatedAt:      createdAt,
			})
		}

		resp := map[string]any{
			"limit": limit,
			"items": items,
		}
		if charID > 0 {
			resp["character_id"] = charID
		}
		writeJSON(w, http.StatusOK, resp)
	}))

	mux.HandleFunc("GET /v1/admin/audit/admin", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		limit, ok := parseAdminAuditLimit(w, r)
		if !ok {
			return
		}

		logs, err := st.ListAdminAuditLogs(r.Context(), limit)
		if err != nil {
			writeStoreError(w, err)
			return
		}

		items := make([]adminAuditLogPayload, 0, len(logs))
		for _, l := range logs {
			details := l.Details
			if details == nil {
				details = map[string]any{}
			}
			createdAt := ""
			if !l.CreatedAt.IsZero() {
				createdAt = l.CreatedAt.UTC().Format(time.RFC3339)
			}
			items = append(items, adminAuditLogPayload{
				ID:        l.ID,
				Actor:     l.Actor,
				Action:    l.Action,
				Target:    l.Target,
				Reason:    l.Reason,
				Details:   details,
				CreatedAt: createdAt,
			})
		}
		writeJSON(w, http.StatusOK, map[string]any{
			"limit": limit,
			"logs":  items,
		})
	}))

	mux.HandleFunc("PUT /v1/admin/seasons/active", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		var req adminSeasonActiveRequest
		if !decodeStrictJSONBody(w, r, &req) {
			return
		}
		if req.SeasonID <= 0 {
			writeJSONError(w, http.StatusBadRequest, "season_id must be > 0")
			return
		}
		name := strings.TrimSpace(req.Name)
		if name == "" {
			writeJSONError(w, http.StatusBadRequest, "name is required")
			return
		}

		cfgMap := make(map[string]any, len(req.Config)+2)
		for k, v := range req.Config {
			cfgMap[k] = v
		}

		var pointsPerTier int
		var hasPoints bool
		if req.PointsPerTier != nil {
			pointsPerTier = *req.PointsPerTier
			hasPoints = true
		} else if v, ok := cfgMap["points_per_tier"]; ok {
			pointsPerTier, hasPoints = extractJSONInt(v)
		}
		if !hasPoints || pointsPerTier <= 0 {
			writeJSONError(w, http.StatusBadRequest, "points_per_tier must be > 0")
			return
		}

		var maxTier int
		var hasMaxTier bool
		if req.MaxTier != nil {
			maxTier = *req.MaxTier
			hasMaxTier = true
		} else if v, ok := cfgMap["max_tier"]; ok {
			maxTier, hasMaxTier = extractJSONInt(v)
		}
		if !hasMaxTier || maxTier < minSeasonMaxTier || maxTier > maxSeasonMaxTier {
			writeJSONError(w, http.StatusBadRequest, "max_tier must be in [1, 60]")
			return
		}

		cfgMap["points_per_tier"] = pointsPerTier
		cfgMap["max_tier"] = maxTier

		var startsAt, endsAt time.Time
		var err error
		if rawStart := strings.TrimSpace(req.StartsAt); rawStart != "" {
			startsAt, err = time.Parse(time.RFC3339, rawStart)
			if err != nil {
				writeJSONError(w, http.StatusBadRequest, "starts_at must be RFC3339 timestamp")
				return
			}
		} else {
			startsAt = time.Now().UTC()
		}
		if rawEnd := strings.TrimSpace(req.EndsAt); rawEnd != "" {
			endsAt, err = time.Parse(time.RFC3339, rawEnd)
			if err != nil {
				writeJSONError(w, http.StatusBadRequest, "ends_at must be RFC3339 timestamp")
				return
			}
		} else {
			endsAt = startsAt.Add(90 * 24 * time.Hour)
		}
		if !endsAt.After(startsAt) {
			writeJSONError(w, http.StatusBadRequest, "ends_at must be after starts_at")
			return
		}

		actor := strings.TrimSpace(req.Actor)
		if actor == "" {
			actor = "admin"
		}
		reason := strings.TrimSpace(req.Reason)

		saved, err := st.SetActiveSeasonConfig(r.Context(), store.SeasonConfig{
			SeasonID: req.SeasonID,
			Name:     name,
			StartsAt: startsAt,
			EndsAt:   endsAt,
			Active:   true,
			Config:   cfgMap,
		}, actor, reason)
		if err != nil {
			writeStoreError(w, err)
			return
		}
		if cfg.onSeasonUpdated != nil {
			cfg.onSeasonUpdated()
		}

		savedCfg := saved.Config
		if savedCfg == nil {
			savedCfg = map[string]any{}
		}
		writeJSON(w, http.StatusOK, map[string]any{
			"status":      "ok",
			"season_id":   saved.SeasonID,
			"name":        saved.Name,
			"starts_at":   saved.StartsAt.UTC().Format(time.RFC3339),
			"ends_at":     saved.EndsAt.UTC().Format(time.RFC3339),
			"active":      saved.Active,
			"config_json": savedCfg,
		})
	}))
}

func defaultActiveSeasonPayload() seasonConfigPayload {
	return seasonConfigPayload{
		SeasonID: 1,
		Name:     "Season 1",
		Active:   true,
		Default:  true,
		Config: map[string]any{
			"max_tier":        60,
			"points_per_tier": 100,
		},
	}
}

func parseAdminAuditLimit(w http.ResponseWriter, r *http.Request) (int, bool) {
	limit := defaultAdminAuditLimit
	if rawLim := strings.TrimSpace(r.URL.Query().Get("limit")); rawLim != "" {
		parsed, err := strconv.Atoi(rawLim)
		if err != nil || parsed <= 0 {
			writeJSONError(w, http.StatusBadRequest, "limit must be a positive integer")
			return 0, false
		}
		limit = parsed
	}
	if limit > maxAdminAuditLimit {
		limit = maxAdminAuditLimit
	}
	return limit, true
}

func decodeOptionalJSONBody(w http.ResponseWriter, r *http.Request, dst any) bool {
	if r.Body == nil {
		return true
	}
	r.Body = http.MaxBytesReader(w, r.Body, maxSidecarBodyBytes)
	dec := json.NewDecoder(r.Body)
	if err := dec.Decode(dst); err != nil {
		if errors.Is(err, io.EOF) {
			return true
		}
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

func decodeStrictJSONBody(w http.ResponseWriter, r *http.Request, dst any) bool {
	if r.Body == nil {
		writeJSONError(w, http.StatusBadRequest, "invalid JSON payload")
		return false
	}
	r.Body = http.MaxBytesReader(w, r.Body, maxSidecarBodyBytes)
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

func extractJSONInt(v any) (int, bool) {
	switch n := v.(type) {
	case int:
		return n, true
	case int32:
		return int(n), true
	case int64:
		return int(n), true
	case float64:
		if math.IsNaN(n) || math.IsInf(n, 0) || math.Trunc(n) != n {
			return 0, false
		}
		return int(n), true
	default:
		return 0, false
	}
}
