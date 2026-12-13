package liveops

import (
	"crypto/subtle"
	"encoding/json"
	"errors"
	"io"
	"math"
	"net"
	"net/http"
	"net/netip"
	"strconv"
	"strings"
	"sync"
	"time"

	"openwyd/server-go/internal/store"
)

const (
	maxLiveOpsBodyBytes    int64         = 1 << 20 // 1 MiB
	defaultPublicRatePerS  float64       = 2.0     // 120 req/min sustained per IP
	defaultPublicBurst                   = 30
	defaultPublicMaxIPs                  = 10000
	defaultPublicStaleTTL  time.Duration = 10 * time.Minute
	defaultAdminListLimit                = 50
	maxAdminListLimit                    = 200
)

// HTTPConfig configures live-ops HTTP routes mounted via RegisterRoutes.
type HTTPConfig struct {
	AdminToken          string
	ConfigCenter        *ConfigCenter
	PublicRatePerSec    float64
	PublicBurst         int
	PublicMaxTrackedIPs int
	PublicStaleAfter    time.Duration
}

// ConfigCenter returns the ConfigCenter associated with the Service (may be nil).
func (s *Service) ConfigCenter() *ConfigCenter {
	if s == nil {
		return nil
	}
	return s.cc
}

type ipBucket struct {
	tokens   float64
	lastTick time.Time
	lastSeen time.Time
}

type publicRateLimiter struct {
	mu            sync.Mutex
	ratePerSec    float64
	burst         float64
	maxTrackedIPs int
	staleAfter    time.Duration
	buckets       map[string]*ipBucket
	now           func() time.Time
}

func newPublicRateLimiter(ratePerSec float64, burst, maxIPs int, staleAfter time.Duration) *publicRateLimiter {
	return &publicRateLimiter{
		ratePerSec:    ratePerSec,
		burst:         float64(burst),
		maxTrackedIPs: maxIPs,
		staleAfter:    staleAfter,
		buckets:       make(map[string]*ipBucket),
		now:           time.Now,
	}
}

func (l *publicRateLimiter) allow(ip string) (bool, time.Duration) {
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
		b = &ipBucket{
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

func (l *publicRateLimiter) evictLocked(now time.Time) {
	for k, v := range l.buckets {
		if now.Sub(v.lastSeen) >= l.staleAfter {
			delete(l.buckets, k)
		}
	}
	if len(l.buckets) < l.maxTrackedIPs {
		return
	}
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

type internalMailItem struct {
	MailID        int64  `json:"mail_id"`
	Scope         string `json:"scope"`
	SenderName    string `json:"sender_name"`
	Title         string `json:"title"`
	Body          string `json:"body"`
	Read          bool   `json:"read"`
	Claimed       bool   `json:"claimed"`
	HasAttachment bool   `json:"has_attachment"`
	RewardExp     uint32 `json:"reward_exp"`
	RewardGold    uint32 `json:"reward_gold"`
	RewardItemID  uint16 `json:"reward_item_id"`
	RewardItemQty uint16 `json:"reward_item_qty"`
	StartsAt      string `json:"starts_at"`
	ExpiresAt     string `json:"expires_at"`
}

type internalMailActionRequest struct {
	MailID int64 `json:"mail_id"`
}

type internalMailClaimRequest struct {
	MailID         int64 `json:"mail_id"`
	FreeCarrySlots int   `json:"free_carry_slots"`
}

type internalMailClaimResponse struct {
	OK             bool   `json:"ok"`
	MailID         int64  `json:"mail_id,omitempty"`
	CharacterID    int64  `json:"character_id,omitempty"`
	AlreadyClaimed bool   `json:"already_claimed"`
	ErrorCode      string `json:"error_code,omitempty"`
	RewardExp      uint32 `json:"reward_exp"`
	RewardGold     uint32 `json:"reward_gold"`
	RewardItemID   uint16 `json:"reward_item_id"`
	RewardItemQty  uint16 `json:"reward_item_qty"`
}

// RegisterRoutes mounts GM admin live-ops routes, internal TMSrv/sidecar routes,
// and rate-limited public read-only routes onto mux.
func RegisterRoutes(mux *http.ServeMux, svc *Service, cfg HTTPConfig) {
	adminToken := strings.TrimSpace(cfg.AdminToken)
	cc := cfg.ConfigCenter
	if cc == nil && svc != nil {
		cc = svc.ConfigCenter()
	}

	ratePerSec := cfg.PublicRatePerSec
	if ratePerSec <= 0 {
		ratePerSec = defaultPublicRatePerS
	}
	burst := cfg.PublicBurst
	if burst <= 0 {
		burst = defaultPublicBurst
	}
	maxIPs := cfg.PublicMaxTrackedIPs
	if maxIPs <= 0 {
		maxIPs = defaultPublicMaxIPs
	}
	staleAfter := cfg.PublicStaleAfter
	if staleAfter <= 0 {
		staleAfter = defaultPublicStaleTTL
	}
	limiter := newPublicRateLimiter(ratePerSec, burst, maxIPs, staleAfter)

	requireAdmin := func(next http.HandlerFunc) http.HandlerFunc {
		return func(w http.ResponseWriter, r *http.Request) {
			if adminToken == "" {
				writeJSONError(w, http.StatusForbidden, "admin API is disabled")
				return
			}
			const bearerPrefix = "Bearer "
			authHdr := r.Header.Get("Authorization")
			if !strings.HasPrefix(authHdr, bearerPrefix) {
				w.Header().Set("WWW-Authenticate", `Bearer realm="openwyd-liveops-admin"`)
				writeJSONError(w, http.StatusUnauthorized, "unauthorized")
				return
			}
			provided := authHdr[len(bearerPrefix):]
			if len(provided) == 0 || subtle.ConstantTimeCompare([]byte(provided), []byte(adminToken)) != 1 {
				w.Header().Set("WWW-Authenticate", `Bearer realm="openwyd-liveops-admin"`)
				writeJSONError(w, http.StatusUnauthorized, "unauthorized")
				return
			}
			next(w, r)
		}
	}

	withPublicLimit := func(next http.HandlerFunc) http.HandlerFunc {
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

	// Catch-all guard for unknown /v1/admin/liveops/* paths.
	mux.HandleFunc("/v1/admin/liveops/", requireAdmin(func(w http.ResponseWriter, _ *http.Request) {
		writeJSONError(w, http.StatusNotFound, "not found")
	}))

	// --- GM Admin Live-Ops Routes ---

	mux.HandleFunc("POST /v1/admin/liveops/mail", requireAdmin(func(w http.ResponseWriter, r *http.Request) {
		var req SendMailRequest
		if !decodeJSONBody(w, r, &req) {
			return
		}
		mail, err := svc.SendMail(r.Context(), req, extractAdminActor(r))
		if err != nil {
			writeLiveOpsError(w, err)
			return
		}
		writeJSON(w, http.StatusCreated, mail)
	}))

	mux.HandleFunc("GET /v1/admin/liveops/announcements", requireAdmin(func(w http.ResponseWriter, r *http.Request) {
		includeInactive := parseBoolQuery(r.URL.Query().Get("include_inactive"), true)
		limit := parseLimitQuery(r.URL.Query().Get("limit"), defaultAdminListLimit, maxAdminListLimit)
		anns, err := svc.ListAnnouncements(r.Context(), includeInactive, limit)
		if err != nil {
			writeLiveOpsError(w, err)
			return
		}
		writeJSON(w, http.StatusOK, map[string]any{"announcements": anns})
	}))

	mux.HandleFunc("POST /v1/admin/liveops/announcements", requireAdmin(func(w http.ResponseWriter, r *http.Request) {
		var req store.LiveOpsAnnouncement
		if !decodeJSONBody(w, r, &req) {
			return
		}
		created, err := svc.CreateAnnouncement(r.Context(), req, extractAdminActor(r))
		if err != nil {
			writeLiveOpsError(w, err)
			return
		}
		writeJSON(w, http.StatusCreated, created)
	}))

	mux.HandleFunc("PUT /v1/admin/liveops/announcements/{id}", requireAdmin(func(w http.ResponseWriter, r *http.Request) {
		id, ok := parsePositiveInt64Path(w, r, "id")
		if !ok {
			return
		}
		var req store.LiveOpsAnnouncement
		if !decodeJSONBody(w, r, &req) {
			return
		}
		req.ID = id
		updated, err := svc.UpdateAnnouncement(r.Context(), req, extractAdminActor(r))
		if err != nil {
			writeLiveOpsError(w, err)
			return
		}
		writeJSON(w, http.StatusOK, updated)
	}))

	mux.HandleFunc("DELETE /v1/admin/liveops/announcements/{id}", requireAdmin(func(w http.ResponseWriter, r *http.Request) {
		id, ok := parsePositiveInt64Path(w, r, "id")
		if !ok {
			return
		}
		if err := svc.DeleteAnnouncement(r.Context(), id, extractAdminActor(r)); err != nil {
			writeLiveOpsError(w, err)
			return
		}
		writeJSON(w, http.StatusOK, map[string]any{"status": "deleted", "id": id})
	}))

	mux.HandleFunc("GET /v1/admin/liveops/events", requireAdmin(func(w http.ResponseWriter, r *http.Request) {
		includeInactive := parseBoolQuery(r.URL.Query().Get("include_inactive"), true)
		limit := parseLimitQuery(r.URL.Query().Get("limit"), defaultAdminListLimit, maxAdminListLimit)
		events, err := svc.ListEvents(r.Context(), includeInactive, limit)
		if err != nil {
			writeLiveOpsError(w, err)
			return
		}
		writeJSON(w, http.StatusOK, map[string]any{"events": events})
	}))

	mux.HandleFunc("POST /v1/admin/liveops/events", requireAdmin(func(w http.ResponseWriter, r *http.Request) {
		var req store.LiveOpsEvent
		if !decodeJSONBody(w, r, &req) {
			return
		}
		created, err := svc.CreateEvent(r.Context(), req, extractAdminActor(r))
		if err != nil {
			writeLiveOpsError(w, err)
			return
		}
		writeJSON(w, http.StatusCreated, created)
	}))

	mux.HandleFunc("PUT /v1/admin/liveops/events/{id}", requireAdmin(func(w http.ResponseWriter, r *http.Request) {
		id, ok := parsePositiveInt64Path(w, r, "id")
		if !ok {
			return
		}
		var req store.LiveOpsEvent
		if !decodeJSONBody(w, r, &req) {
			return
		}
		req.ID = id
		updated, err := svc.UpdateEvent(r.Context(), req, extractAdminActor(r))
		if err != nil {
			writeLiveOpsError(w, err)
			return
		}
		writeJSON(w, http.StatusOK, updated)
	}))

	mux.HandleFunc("DELETE /v1/admin/liveops/events/{id}", requireAdmin(func(w http.ResponseWriter, r *http.Request) {
		id, ok := parsePositiveInt64Path(w, r, "id")
		if !ok {
			return
		}
		if err := svc.DeleteEvent(r.Context(), id, extractAdminActor(r)); err != nil {
			writeLiveOpsError(w, err)
			return
		}
		writeJSON(w, http.StatusOK, map[string]any{"status": "deleted", "id": id})
	}))

	mux.HandleFunc("GET /v1/admin/liveops/configs/quests", requireAdmin(func(w http.ResponseWriter, _ *http.Request) {
		if cc == nil {
			writeJSONError(w, http.StatusServiceUnavailable, "config center unavailable")
			return
		}
		cat := cc.QuestCatalog()
		var quests []store.QuestDefinition
		if cat != nil && cat.Quests != nil {
			quests = cat.Quests
		} else {
			quests = []store.QuestDefinition{}
		}
		writeJSON(w, http.StatusOK, map[string]any{
			"version": cc.Version(),
			"quests":  quests,
		})
	}))

	mux.HandleFunc("PUT /v1/admin/liveops/configs/quests", requireAdmin(func(w http.ResponseWriter, r *http.Request) {
		if cc == nil {
			writeJSONError(w, http.StatusServiceUnavailable, "config center unavailable")
			return
		}
		r.Body = http.MaxBytesReader(w, r.Body, maxLiveOpsBodyBytes)
		raw, err := io.ReadAll(r.Body)
		if err != nil {
			var maxBytesErr *http.MaxBytesError
			if errors.As(err, &maxBytesErr) {
				writeJSONError(w, http.StatusRequestEntityTooLarge, "request body too large")
				return
			}
			writeJSONError(w, http.StatusBadRequest, "failed to read request body")
			return
		}
		cat, ver, err := cc.UpdateQuestCatalog(r.Context(), raw, extractAdminActor(r))
		if err != nil {
			writeLiveOpsError(w, err)
			return
		}
		writeJSON(w, http.StatusOK, map[string]any{
			"version":     ver,
			"quest_count": len(cat.Quests),
		})
	}))

	mux.HandleFunc("GET /v1/admin/liveops/settlements", requireAdmin(func(w http.ResponseWriter, r *http.Request) {
		limit := parseLimitQuery(r.URL.Query().Get("limit"), defaultAdminListLimit, maxAdminListLimit)
		records, err := svc.ListSettlements(r.Context(), limit)
		if err != nil {
			writeLiveOpsError(w, err)
			return
		}
		writeJSON(w, http.StatusOK, map[string]any{"settlements": records})
	}))

	mux.HandleFunc("POST /v1/admin/liveops/settlements/{type}", requireAdmin(func(w http.ResponseWriter, r *http.Request) {
		settlementType := strings.ToLower(strings.TrimSpace(r.PathValue("type")))
		actor := extractAdminActor(r)
		var (
			rec *store.LiveOpsSettlement
			err error
		)
		switch settlementType {
		case "guild_siege":
			var req GuildSiegeSettlementRequest
			if !decodeJSONBody(w, r, &req) {
				return
			}
			rec, err = svc.SettleGuildSiege(r.Context(), req, actor)
		case "royal_arena_season":
			var req ArenaSettlementRequest
			if !decodeJSONBody(w, r, &req) {
				return
			}
			rec, err = svc.SettleRoyalArenaSeason(r.Context(), req, actor)
		case "level_ranking":
			var req LevelRankingSettlementRequest
			if !decodeJSONBody(w, r, &req) {
				return
			}
			rec, err = svc.SettleLevelRanking(r.Context(), req, actor)
		default:
			writeJSONError(w, http.StatusBadRequest, "unknown settlement type")
			return
		}
		if err != nil {
			writeLiveOpsError(w, err)
			return
		}
		writeJSON(w, http.StatusCreated, rec)
	}))

	// --- Internal Sidecar Routes (TMSrv / internal network only; blocked at Nginx) ---

	mux.HandleFunc("GET /internal/wydm/liveops/runtime-config", func(w http.ResponseWriter, r *http.Request) {
		runtimeCfg, err := svc.GetRuntimeConfig(r.Context())
		if err != nil {
			writeLiveOpsError(w, err)
			return
		}
		writeJSON(w, http.StatusOK, runtimeCfg)
	})

	mux.HandleFunc("GET /internal/wydm/liveops/mail/{characterId}", func(w http.ResponseWriter, r *http.Request) {
		charID, ok := parsePositiveInt64Path(w, r, "characterId")
		if !ok {
			return
		}
		mails, unreadCount, err := svc.ListMails(r.Context(), charID)
		if err != nil {
			writeLiveOpsError(w, err)
			return
		}
		items := make([]internalMailItem, 0, len(mails))
		for _, m := range mails {
			startsAt := ""
			if !m.StartsAt.IsZero() {
				startsAt = m.StartsAt.UTC().Format(time.RFC3339)
			}
			expiresAt := ""
			if !m.ExpiresAt.IsZero() {
				expiresAt = m.ExpiresAt.UTC().Format(time.RFC3339)
			}
			items = append(items, internalMailItem{
				MailID:        m.MailID,
				Scope:         m.Scope,
				SenderName:    m.SenderName,
				Title:         m.Title,
				Body:          m.Body,
				Read:          m.Read,
				Claimed:       m.Claimed,
				HasAttachment: m.HasAttachment,
				RewardExp:     m.Attachment.Exp,
				RewardGold:    m.Attachment.Gold,
				RewardItemID:  m.Attachment.ItemID,
				RewardItemQty: m.Attachment.ItemQty,
				StartsAt:      startsAt,
				ExpiresAt:     expiresAt,
			})
		}
		writeJSON(w, http.StatusOK, map[string]any{
			"character_id": charID,
			"unread_count": unreadCount,
			"mails":        items,
		})
	})

	mux.HandleFunc("POST /internal/wydm/liveops/mail/{characterId}/read", func(w http.ResponseWriter, r *http.Request) {
		charID, ok := parsePositiveInt64Path(w, r, "characterId")
		if !ok {
			return
		}
		var req internalMailActionRequest
		if !decodeJSONBody(w, r, &req) {
			return
		}
		if req.MailID <= 0 {
			writeJSONError(w, http.StatusBadRequest, "mail_id must be > 0")
			return
		}
		if err := svc.MarkMailRead(r.Context(), charID, req.MailID); err != nil {
			writeLiveOpsError(w, err)
			return
		}
		writeJSON(w, http.StatusOK, map[string]any{
			"ok":           true,
			"mail_id":      req.MailID,
			"character_id": charID,
		})
	})

	mux.HandleFunc("POST /internal/wydm/liveops/mail/{characterId}/claim", func(w http.ResponseWriter, r *http.Request) {
		charID, ok := parsePositiveInt64Path(w, r, "characterId")
		if !ok {
			return
		}
		var req internalMailClaimRequest
		if !decodeJSONBody(w, r, &req) {
			return
		}
		if req.MailID <= 0 {
			writeJSONError(w, http.StatusBadRequest, "mail_id must be > 0")
			return
		}
		if req.FreeCarrySlots < 0 {
			writeJSONError(w, http.StatusBadRequest, "free_carry_slots must be >= 0")
			return
		}
		res, err := svc.ClaimMail(r.Context(), charID, req.MailID, req.FreeCarrySlots)
		if err != nil {
			switch {
			case errors.Is(err, store.ErrMailAlreadyClaimed):
				writeJSON(w, http.StatusConflict, internalMailClaimResponse{
					OK:             false,
					AlreadyClaimed: true,
					ErrorCode:      "ALREADY_CLAIMED",
				})
			case errors.Is(err, store.ErrInventoryFull):
				writeJSON(w, http.StatusUnprocessableEntity, internalMailClaimResponse{
					OK:             false,
					AlreadyClaimed: false,
					ErrorCode:      "INVENTORY_FULL",
				})
			case errors.Is(err, store.ErrNotFound), errors.Is(err, store.ErrMailIneligible):
				writeJSON(w, http.StatusNotFound, map[string]any{
					"ok":         false,
					"error_code": "NOT_FOUND",
				})
			default:
				writeLiveOpsError(w, err)
			}
			return
		}
		writeJSON(w, http.StatusOK, internalMailClaimResponse{
			OK:             true,
			MailID:         res.MailID,
			CharacterID:    charID,
			AlreadyClaimed: res.AlreadyClaimed,
			RewardExp:      res.Attachment.Exp,
			RewardGold:     res.Attachment.Gold,
			RewardItemID:   res.Attachment.ItemID,
			RewardItemQty:  res.Attachment.ItemQty,
		})
	})

	mux.HandleFunc("POST /internal/wydm/liveops/mail/{characterId}/delete", func(w http.ResponseWriter, r *http.Request) {
		charID, ok := parsePositiveInt64Path(w, r, "characterId")
		if !ok {
			return
		}
		var req internalMailActionRequest
		if !decodeJSONBody(w, r, &req) {
			return
		}
		if req.MailID <= 0 {
			writeJSONError(w, http.StatusBadRequest, "mail_id must be > 0")
			return
		}
		if err := svc.DeleteMail(r.Context(), charID, req.MailID); err != nil {
			writeLiveOpsError(w, err)
			return
		}
		writeJSON(w, http.StatusOK, map[string]any{
			"ok":           true,
			"mail_id":      req.MailID,
			"character_id": charID,
		})
	})

	// --- Public Read-Only Routes (proxied by Nginx /api/liveops/ -> /v1/liveops/public/) ---

	mux.HandleFunc("GET /v1/liveops/public/feed", withPublicLimit(func(w http.ResponseWriter, r *http.Request) {
		feed, err := svc.GetPublicFeed(r.Context())
		if err != nil {
			writeLiveOpsError(w, err)
			return
		}
		writeJSON(w, http.StatusOK, feed)
	}))

	mux.HandleFunc("GET /v1/liveops/public/rankings", withPublicLimit(func(w http.ResponseWriter, r *http.Request) {
		category := strings.ToLower(strings.TrimSpace(r.URL.Query().Get("category")))
		if category == "" {
			category = "level"
		}
		limit := parseLimitQuery(r.URL.Query().Get("limit"), defaultRankingLimit, maxRankingLimit)
		rows, err := svc.GetPublicRankings(r.Context(), category, limit)
		if err != nil {
			writeLiveOpsError(w, err)
			return
		}
		writeJSON(w, http.StatusOK, map[string]any{
			"category": category,
			"rankings": rows,
		})
	}))
}

func extractAdminActor(r *http.Request) string {
	actor := strings.TrimSpace(r.Header.Get("X-Admin-Actor"))
	if actor == "" {
		return "admin"
	}
	return actor
}

func parsePositiveInt64Path(w http.ResponseWriter, r *http.Request, param string) (int64, bool) {
	id, err := strconv.ParseInt(r.PathValue(param), 10, 64)
	if err != nil || id <= 0 {
		writeJSONError(w, http.StatusBadRequest, "invalid "+param)
		return 0, false
	}
	return id, true
}

func parseLimitQuery(raw string, def, max int) int {
	raw = strings.TrimSpace(raw)
	if raw == "" {
		return def
	}
	n, err := strconv.Atoi(raw)
	if err != nil || n <= 0 {
		return def
	}
	if n > max {
		return max
	}
	return n
}

func parseBoolQuery(raw string, def bool) bool {
	switch strings.ToLower(strings.TrimSpace(raw)) {
	case "1", "true", "yes", "on":
		return true
	case "0", "false", "no", "off":
		return false
	default:
		return def
	}
}

func decodeJSONBody(w http.ResponseWriter, r *http.Request, dst any) bool {
	r.Body = http.MaxBytesReader(w, r.Body, maxLiveOpsBodyBytes)
	if err := json.NewDecoder(r.Body).Decode(dst); err != nil {
		var maxBytesErr *http.MaxBytesError
		if errors.As(err, &maxBytesErr) {
			writeJSONError(w, http.StatusRequestEntityTooLarge, "request body too large")
			return false
		}
		writeJSONError(w, http.StatusBadRequest, "invalid JSON payload")
		return false
	}
	return true
}

func writeJSON(w http.ResponseWriter, code int, v any) {
	w.Header().Set("Content-Type", "application/json")
	w.WriteHeader(code)
	_ = json.NewEncoder(w).Encode(v)
}

func writeJSONError(w http.ResponseWriter, code int, msg string) {
	writeJSON(w, code, map[string]string{"error": msg})
}

func writeLiveOpsError(w http.ResponseWriter, err error) {
	switch {
	case errors.Is(err, store.ErrNotFound), errors.Is(err, store.ErrMailIneligible):
		writeJSONError(w, http.StatusNotFound, err.Error())
	case errors.Is(err, store.ErrSettlementAlreadyExists),
		errors.Is(err, store.ErrMailAlreadyClaimed),
		errors.Is(err, store.ErrDuplicateIdempotencyKey),
		errors.Is(err, store.ErrAlreadyExists):
		writeJSONError(w, http.StatusConflict, err.Error())
	case errors.Is(err, store.ErrInventoryFull):
		writeJSONError(w, http.StatusUnprocessableEntity, err.Error())
	case errors.Is(err, store.ErrInvalidArgument):
		writeJSONError(w, http.StatusBadRequest, err.Error())
	default:
		writeJSONError(w, http.StatusInternalServerError, err.Error())
	}
}
