package dbsrv

import (
	"encoding/json"
	"errors"
	"net/http"
	"strconv"
	"strings"
	"time"

	"github.com/prometheus/client_golang/prometheus/promhttp"

	"openwyd/server-go/internal/liveops"
	"openwyd/server-go/internal/store"
)

const (
	maxSidecarBodyBytes     int64 = 1 << 20 // 1 MiB
	maxEnhanceTransferLimit       = 500
)

// SidecarConfig configures the HTTP :7515 internal sidecar API mux.
type SidecarConfig struct {
	AuthOptions         []AuthOption
	AdminOptions        []AdminOption
	QuestCatalog        *store.QuestCatalog
	LiveOpsService      *liveops.Service
	LiveOpsConfigCenter *liveops.ConfigCenter
	LiveOpsHTTPConfig   liveops.HTTPConfig
}

// NewSidecarHandler builds the HTTP :7515 internal sidecar API mux exposing
// /healthz, /metrics, /v1/auth/*, /v1/admin/* (disabled by default), and Phase 04 WYD M extension endpoints.
func NewSidecarHandler(srv *Server, st Store) http.Handler {
	return NewSidecarHandlerWithConfig(srv, st, SidecarConfig{})
}

// NewSidecarHandlerWithAuthOptions builds the HTTP :7515 internal sidecar API mux
// with customizable auth endpoint options (such as rate-limiting parameters).
func NewSidecarHandlerWithAuthOptions(srv *Server, st Store, authOpts ...AuthOption) http.Handler {
	return NewSidecarHandlerWithConfig(srv, st, SidecarConfig{AuthOptions: authOpts})
}

// NewSidecarHandlerWithConfig builds the HTTP :7515 internal sidecar API mux
// with customizable auth and admin endpoint options.
func NewSidecarHandlerWithConfig(srv *Server, st Store, cfg SidecarConfig) http.Handler {
	mux := http.NewServeMux()

	mux.HandleFunc("GET /healthz", func(w http.ResponseWriter, r *http.Request) {
		if srv != nil && srv.cfg.HealthCheck != nil {
			if err := srv.cfg.HealthCheck(r.Context()); err != nil {
				writeJSON(w, http.StatusServiceUnavailable, map[string]any{
					"status": "unhealthy",
					"error":  err.Error(),
				})
				return
			}
		}
		writeJSON(w, http.StatusOK, map[string]any{"status": "ok"})
	})

	if srv != nil && srv.Registry() != nil {
		mux.Handle("GET /metrics", promhttp.HandlerFor(srv.Registry(), promhttp.HandlerOpts{}))
	} else {
		mux.Handle("GET /metrics", promhttp.Handler())
	}

	mux.HandleFunc("GET /v1/characters/{id}/skill-presets", func(w http.ResponseWriter, r *http.Request) {
		charID, err := strconv.ParseInt(r.PathValue("id"), 10, 64)
		if err != nil || charID <= 0 {
			writeJSONError(w, http.StatusBadRequest, "invalid character id")
			return
		}
		presets, err := st.ListSkillPresets(r.Context(), charID)
		if err != nil {
			writeStoreError(w, err)
			return
		}
		items := make([]skillPresetPayload, 0, len(presets))
		for _, p := range presets {
			slots := p.HotbarSlots
			if slots == nil {
				slots = []int32{}
			}
			items = append(items, skillPresetPayload{
				ID:          p.ID,
				PresetIndex: p.PresetIndex,
				Name:        p.Name,
				HotbarSlots: slots,
				IsActive:    p.IsActive,
			})
		}
		writeJSON(w, http.StatusOK, map[string]any{
			"character_id": charID,
			"presets":      items,
		})
	})

	mux.HandleFunc("PUT /v1/characters/{id}/skill-presets", func(w http.ResponseWriter, r *http.Request) {
		charID, err := strconv.ParseInt(r.PathValue("id"), 10, 64)
		if err != nil || charID <= 0 {
			writeJSONError(w, http.StatusBadRequest, "invalid character id")
			return
		}
		var req skillPresetPayload
		if !decodeJSONBody(w, r, &req) {
			return
		}
		err = st.UpsertSkillPreset(r.Context(), charID, store.SkillPreset{
			CharacterID: charID,
			PresetIndex: req.PresetIndex,
			Name:        req.Name,
			HotbarSlots: req.HotbarSlots,
			IsActive:    req.IsActive,
		})
		if err != nil {
			writeStoreError(w, err)
			return
		}
		writeJSON(w, http.StatusOK, map[string]any{
			"status":       "ok",
			"character_id": charID,
			"preset_index": req.PresetIndex,
		})
	})

	mux.HandleFunc("POST /v1/items/enhance-transfer", func(w http.ResponseWriter, r *http.Request) {
		var req enhanceTransferPayload
		if !decodeJSONBody(w, r, &req) {
			return
		}
		err := st.RecordEnhanceTransfer(r.Context(), store.EnhanceTransferRecord{
			IdempotencyKey:     req.IdempotencyKey,
			CharacterID:        req.CharacterID,
			SourceItemID:       req.SourceItemID,
			TargetItemID:       req.TargetItemID,
			SourceEnhanceLevel: req.SourceEnhanceLevel,
			TargetEnhanceLevel: req.TargetEnhanceLevel,
			PityCounter:        req.PityCounter,
			TransferredAttrs:   req.TransferredAttrs,
			Status:             req.Status,
		})
		if err != nil {
			writeStoreError(w, err)
			return
		}
		writeJSON(w, http.StatusCreated, map[string]any{
			"status":          "created",
			"idempotency_key": req.IdempotencyKey,
		})
	})

	mux.HandleFunc("GET /v1/items/enhance-transfer", func(w http.ResponseWriter, r *http.Request) {
		charID, err := strconv.ParseInt(r.URL.Query().Get("character_id"), 10, 64)
		if err != nil || charID <= 0 {
			writeJSONError(w, http.StatusBadRequest, "character_id query parameter is required")
			return
		}
		limit := 50
		if rawLim := r.URL.Query().Get("limit"); rawLim != "" {
			if parsed, err := strconv.Atoi(rawLim); err == nil && parsed > 0 {
				limit = parsed
			}
		}
		if limit > maxEnhanceTransferLimit {
			limit = maxEnhanceTransferLimit
		}
		records, err := st.ListEnhanceTransfers(r.Context(), charID, limit)
		if err != nil {
			writeStoreError(w, err)
			return
		}
		items := make([]enhanceTransferPayload, 0, len(records))
		for _, rec := range records {
			items = append(items, enhanceTransferPayload{
				ID:                 rec.ID,
				IdempotencyKey:     rec.IdempotencyKey,
				CharacterID:        rec.CharacterID,
				SourceItemID:       rec.SourceItemID,
				TargetItemID:       rec.TargetItemID,
				SourceEnhanceLevel: rec.SourceEnhanceLevel,
				TargetEnhanceLevel: rec.TargetEnhanceLevel,
				PityCounter:        rec.PityCounter,
				TransferredAttrs:   rec.TransferredAttrs,
				Status:             rec.Status,
			})
		}
		writeJSON(w, http.StatusOK, map[string]any{
			"character_id": charID,
			"records":      items,
		})
	})

	mux.HandleFunc("PUT /v1/seasons/{id}/progress", func(w http.ResponseWriter, r *http.Request) {
		seasonID := strings.TrimSpace(r.PathValue("id"))
		if !store.IsValidSeasonID(seasonID) {
			writeJSONError(w, http.StatusBadRequest, "invalid season id")
			return
		}
		var req seasonProgressPayload
		if !decodeJSONBody(w, r, &req) {
			return
		}
		if req.AccountID <= 0 || req.Points < 0 || req.Tier < 0 {
			writeJSONError(w, http.StatusBadRequest, "account_id must be positive and points/tier must be non-negative")
			return
		}
		if req.CharacterID != nil && *req.CharacterID <= 0 {
			writeJSONError(w, http.StatusBadRequest, "character_id must be positive when provided")
			return
		}
		err := st.UpsertSeasonProgress(r.Context(), store.SeasonProgress{
			SeasonID:       seasonID,
			AccountID:      req.AccountID,
			CharacterID:    req.CharacterID,
			Points:         req.Points,
			Tier:           req.Tier,
			ClaimedRewards: req.ClaimedRewards,
			ExtraData:      req.ExtraData,
			MissionCaps:    req.MissionCaps,
		})
		if err != nil {
			writeStoreError(w, err)
			return
		}
		writeJSON(w, http.StatusOK, map[string]any{
			"status":     "ok",
			"season_id":  seasonID,
			"account_id": req.AccountID,
		})
	})

	mux.HandleFunc("GET /v1/seasons/{id}/progress", func(w http.ResponseWriter, r *http.Request) {
		seasonID := strings.TrimSpace(r.PathValue("id"))
		if !store.IsValidSeasonID(seasonID) {
			writeJSONError(w, http.StatusBadRequest, "invalid season id")
			return
		}
		accountID, err := strconv.ParseInt(r.URL.Query().Get("account_id"), 10, 64)
		if err != nil || accountID <= 0 {
			writeJSONError(w, http.StatusBadRequest, "account_id query parameter is required")
			return
		}
		prog, err := st.GetSeasonProgress(r.Context(), seasonID, accountID)
		if err != nil {
			writeStoreError(w, err)
			return
		}
		rewards := prog.ClaimedRewards
		if rewards == nil {
			rewards = []string{}
		}
		writeJSON(w, http.StatusOK, seasonProgressPayload{
			SeasonID:       prog.SeasonID,
			AccountID:      prog.AccountID,
			CharacterID:    prog.CharacterID,
			Points:         prog.Points,
			Tier:           prog.Tier,
			ClaimedRewards: rewards,
			ExtraData:      prog.ExtraData,
			MissionCaps:    prog.MissionCaps,
		})
	})

	mux.HandleFunc("GET /v1/sessions/resolve", func(w http.ResponseWriter, r *http.Request) {
		account := strings.TrimSpace(r.URL.Query().Get("account"))
		if account == "" {
			writeJSONError(w, http.StatusBadRequest, "account query parameter is required")
			return
		}
		slotRaw := strings.TrimSpace(r.URL.Query().Get("slot"))
		if slotRaw == "" {
			writeJSONError(w, http.StatusBadRequest, "slot query parameter is required")
			return
		}
		slot, err := strconv.Atoi(slotRaw)
		if err != nil || slot < 0 || slot >= 4 {
			writeJSONError(w, http.StatusBadRequest, "slot query parameter must be in [0, 3]")
			return
		}
		seasonID := strings.TrimSpace(r.URL.Query().Get("season_id"))
		if seasonID == "" {
			seasonID = "season-1"
		} else if !store.IsValidSeasonID(seasonID) {
			writeJSONError(w, http.StatusBadRequest, "invalid season_id")
			return
		}

		resolved, err := st.ResolveSession(r.Context(), account, int16(slot), seasonID)
		if err != nil {
			writeStoreError(w, err)
			return
		}

		presets := make([]skillPresetPayload, 0, len(resolved.Presets))
		for _, p := range resolved.Presets {
			slots := p.HotbarSlots
			if slots == nil {
				slots = []int32{}
			}
			presets = append(presets, skillPresetPayload{
				ID:          p.ID,
				PresetIndex: p.PresetIndex,
				Name:        p.Name,
				HotbarSlots: slots,
				IsActive:    p.IsActive,
			})
		}

		seasonPayload := seasonProgressPayload{
			SeasonID:       seasonID,
			AccountID:      resolved.AccountID,
			ClaimedRewards: []string{},
		}
		if resolved.SeasonProgress != nil {
			rewards := resolved.SeasonProgress.ClaimedRewards
			if rewards == nil {
				rewards = []string{}
			}
			seasonPayload = seasonProgressPayload{
				SeasonID:       resolved.SeasonProgress.SeasonID,
				AccountID:      resolved.SeasonProgress.AccountID,
				CharacterID:    resolved.SeasonProgress.CharacterID,
				Points:         resolved.SeasonProgress.Points,
				Tier:           resolved.SeasonProgress.Tier,
				ClaimedRewards: rewards,
				ExtraData:      resolved.SeasonProgress.ExtraData,
				MissionCaps:    resolved.SeasonProgress.MissionCaps,
			}
		}

		writeJSON(w, http.StatusOK, resolveSessionPayload{
			AccountID:      resolved.AccountID,
			CharacterID:    resolved.CharacterID,
			Presets:        presets,
			PityCounter:    resolved.PityCounter,
			SeasonProgress: seasonPayload,
		})
	})

	mux.HandleFunc("GET /v1/seasons/active", func(w http.ResponseWriter, r *http.Request) {
		cfg, err := st.GetActiveSeasonConfig(r.Context())
		if errors.Is(err, store.ErrNotFound) {
			writeJSON(w, http.StatusOK, defaultActiveSeasonPayload())
			return
		}
		if err != nil {
			writeStoreError(w, err)
			return
		}
		cfgMap := cfg.Config
		if cfgMap == nil {
			cfgMap = map[string]any{}
		}
		writeJSON(w, http.StatusOK, seasonConfigPayload{
			SeasonID: cfg.SeasonID,
			Name:     cfg.Name,
			StartsAt: cfg.StartsAt.UTC().Format(time.RFC3339),
			EndsAt:   cfg.EndsAt.UTC().Format(time.RFC3339),
			Active:   cfg.Active,
			Config:   cfgMap,
		})
	})

	mux.HandleFunc("GET /v1/world/kefra", func(w http.ResponseWriter, r *http.Request) {
		ks, err := st.GetKefraState(r.Context())
		if err != nil {
			writeStoreError(w, err)
			return
		}
		writeJSON(w, http.StatusOK, kefraStatePayload{
			IsDead:           ks.IsDead,
			KilledAtEpoch:    ks.KilledAtEpoch,
			ResetAtEpoch:     ks.ResetAtEpoch,
			BuffExpiresEpoch: ks.BuffExpiresEpoch,
			KillerGuildID:    ks.KillerGuildID,
			BuffActive:       ks.BuffActive,
		})
	})

	mux.HandleFunc("PUT /v1/world/kefra", func(w http.ResponseWriter, r *http.Request) {
		var req kefraStatePayload
		if !decodeJSONBody(w, r, &req) {
			return
		}
		err := st.UpsertKefraState(r.Context(), store.KefraState{
			IsDead:           req.IsDead,
			KilledAtEpoch:    req.KilledAtEpoch,
			ResetAtEpoch:     req.ResetAtEpoch,
			BuffExpiresEpoch: req.BuffExpiresEpoch,
			KillerGuildID:    req.KillerGuildID,
			BuffActive:       req.BuffActive,
		})
		if err != nil {
			writeStoreError(w, err)
			return
		}
		writeJSON(w, http.StatusOK, map[string]any{
			"status":             "ok",
			"is_dead":            req.IsDead,
			"killed_at_epoch":    req.KilledAtEpoch,
			"reset_at_epoch":     req.ResetAtEpoch,
			"buff_expires_epoch": req.BuffExpiresEpoch,
			"killer_guild_id":    req.KillerGuildID,
			"buff_active":        req.BuffActive,
		})
	})

	mux.HandleFunc("POST /v1/world/royal-arena/results", func(w http.ResponseWriter, r *http.Request) {
		var req royalArenaResultPayload
		if !decodeJSONBody(w, r, &req) {
			return
		}
		id, err := st.RecordRoyalArenaResult(r.Context(), store.RoyalArenaResult{
			MatchID:           req.MatchID,
			WinnerCharacterID: req.WinnerCharacterID,
			ParticipantCount:  req.ParticipantCount,
			DurationSec:       req.DurationSec,
			Rewards:           req.RewardsJSON,
		})
		if err != nil {
			writeStoreError(w, err)
			return
		}
		writeJSON(w, http.StatusCreated, map[string]any{
			"status":   "created",
			"id":       id,
			"match_id": req.MatchID,
		})
	})

	mux.HandleFunc("GET /v1/world/royal-arena/results", func(w http.ResponseWriter, r *http.Request) {
		limit := 50
		if rawLim := r.URL.Query().Get("limit"); rawLim != "" {
			if parsed, err := strconv.Atoi(rawLim); err == nil && parsed > 0 {
				limit = parsed
			}
		}
		if limit > maxEnhanceTransferLimit {
			limit = maxEnhanceTransferLimit
		}
		records, err := st.ListRoyalArenaResults(r.Context(), limit)
		if err != nil {
			writeStoreError(w, err)
			return
		}
		items := make([]royalArenaResultPayload, 0, len(records))
		for _, rec := range records {
			rewards := rec.Rewards
			if rewards == nil {
				rewards = map[string]any{}
			}
			completedAt := ""
			if !rec.CompletedAt.IsZero() {
				completedAt = rec.CompletedAt.UTC().Format(time.RFC3339)
			}
			items = append(items, royalArenaResultPayload{
				ID:                rec.ID,
				MatchID:           rec.MatchID,
				WinnerCharacterID: rec.WinnerCharacterID,
				ParticipantCount:  rec.ParticipantCount,
				DurationSec:       rec.DurationSec,
				RewardsJSON:       rewards,
				CompletedAt:       completedAt,
			})
		}
		writeJSON(w, http.StatusOK, map[string]any{
			"results": items,
		})
	})

	adminOpts := append([]AdminOption(nil), cfg.AdminOptions...)
	if cfg.LiveOpsConfigCenter != nil {
		cc := cfg.LiveOpsConfigCenter
		adminOpts = append(adminOpts, WithOnSeasonUpdated(func() {
			cc.BumpVersion()
		}))
	}

	RegisterAuthRoutes(mux, st, cfg.AuthOptions...)
	RegisterAdminRoutes(mux, srv, st, adminOpts...)
	if cfg.LiveOpsConfigCenter != nil {
		cc := cfg.LiveOpsConfigCenter
		RegisterQuestRoutesWithProvider(mux, st, cc.QuestCatalog)
	} else {
		RegisterQuestRoutes(mux, st, cfg.QuestCatalog)
	}
	if cfg.LiveOpsService != nil {
		loCfg := cfg.LiveOpsHTTPConfig
		if loCfg.ConfigCenter == nil {
			loCfg.ConfigCenter = cfg.LiveOpsConfigCenter
		}
		liveops.RegisterRoutes(mux, cfg.LiveOpsService, loCfg)
	}

	return mux
}

type resolveSessionPayload struct {
	AccountID      int64                 `json:"account_id"`
	CharacterID    int64                 `json:"character_id"`
	Presets        []skillPresetPayload  `json:"presets"`
	PityCounter    int32                 `json:"pity_counter"`
	SeasonProgress seasonProgressPayload `json:"season_progress"`
}

type skillPresetPayload struct {
	ID          int64   `json:"id,omitempty"`
	PresetIndex int16   `json:"preset_index"`
	Name        string  `json:"name"`
	HotbarSlots []int32 `json:"hotbar_slots"`
	IsActive    bool    `json:"is_active"`
}

type enhanceTransferPayload struct {
	ID                 int64          `json:"id,omitempty"`
	IdempotencyKey     string         `json:"idempotency_key"`
	CharacterID        int64          `json:"character_id"`
	SourceItemID       *int64         `json:"source_item_id,omitempty"`
	TargetItemID       *int64         `json:"target_item_id,omitempty"`
	SourceEnhanceLevel int16          `json:"source_enhance_level"`
	TargetEnhanceLevel int16          `json:"target_enhance_level"`
	PityCounter        int32          `json:"pity_counter"`
	TransferredAttrs   map[string]any `json:"transferred_attrs,omitempty"`
	Status             string         `json:"status,omitempty"`
}

type seasonProgressPayload struct {
	SeasonID       string         `json:"season_id,omitempty"`
	AccountID      int64          `json:"account_id"`
	CharacterID    *int64         `json:"character_id,omitempty"`
	Points         int64          `json:"points"`
	Tier           int32          `json:"tier"`
	ClaimedRewards []string       `json:"claimed_rewards"`
	ExtraData      map[string]any `json:"extra_data,omitempty"`
	MissionCaps    map[string]any `json:"mission_caps,omitempty"`
}

type kefraStatePayload struct {
	IsDead           bool  `json:"is_dead"`
	KilledAtEpoch    int64 `json:"killed_at_epoch"`
	ResetAtEpoch     int64 `json:"reset_at_epoch"`
	BuffExpiresEpoch int64 `json:"buff_expires_epoch"`
	KillerGuildID    int32 `json:"killer_guild_id"`
	BuffActive       bool  `json:"buff_active"`
}

type royalArenaResultPayload struct {
	ID                int64          `json:"id,omitempty"`
	MatchID           string         `json:"match_id"`
	WinnerCharacterID int64          `json:"winner_character_id"`
	ParticipantCount  int32          `json:"participant_count"`
	DurationSec       int32          `json:"duration_sec"`
	RewardsJSON       map[string]any `json:"rewards_json,omitempty"`
	CompletedAt       string         `json:"completed_at,omitempty"`
}

type seasonConfigPayload struct {
	SeasonID int32          `json:"season_id"`
	Name     string         `json:"name"`
	StartsAt string         `json:"starts_at,omitempty"`
	EndsAt   string         `json:"ends_at,omitempty"`
	Active   bool           `json:"active"`
	Default  bool           `json:"default,omitempty"`
	Config   map[string]any `json:"config_json"`
}

func decodeJSONBody(w http.ResponseWriter, r *http.Request, dst any) bool {
	r.Body = http.MaxBytesReader(w, r.Body, maxSidecarBodyBytes)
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

func writeStoreError(w http.ResponseWriter, err error) {
	switch {
	case errors.Is(err, store.ErrNotFound):
		writeJSONError(w, http.StatusNotFound, err.Error())
	case errors.Is(err, store.ErrDuplicateIdempotencyKey), errors.Is(err, store.ErrAlreadyExists):
		writeJSONError(w, http.StatusConflict, err.Error())
	case errors.Is(err, store.ErrInvalidArgument):
		writeJSONError(w, http.StatusBadRequest, err.Error())
	default:
		writeJSONError(w, http.StatusInternalServerError, err.Error())
	}
}
