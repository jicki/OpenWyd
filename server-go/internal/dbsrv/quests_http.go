package dbsrv

import (
	"errors"
	"net/http"
	"strconv"
	"strings"

	"openwyd/server-go/internal/store"
)

type questEventRequest struct {
	EventType string `json:"event_type"`
	Delta     int32  `json:"delta"`
	Value     int32  `json:"value"`
}

type questActionRequest struct {
	QuestID int32 `json:"quest_id"`
}

// RegisterQuestRoutes mounts the internal Sidecar HTTP routes consumed by TMSrv
// using a static quest catalog snapshot:
//   - GET  /internal/wydm/quest/{characterId}
//   - POST /internal/wydm/quest/{characterId}/event
//   - POST /internal/wydm/quest/{characterId}/claim
//   - POST /internal/wydm/quest/{characterId}/warp
func RegisterQuestRoutes(mux *http.ServeMux, st Store, catalog *store.QuestCatalog) {
	RegisterQuestRoutesWithProvider(mux, st, func() *store.QuestCatalog {
		return catalog
	})
}

// RegisterQuestRoutesWithProvider mounts the internal Sidecar HTTP quest routes
// and resolves the active quest catalog dynamically via provider on each request
// (falling back to the embedded default quests.json when provider is nil or returns nil).
func RegisterQuestRoutesWithProvider(mux *http.ServeMux, st Store, provider func() *store.QuestCatalog) {
	fallbackCatalog, err := store.LoadDefaultQuestCatalog()
	if err != nil {
		panic("failed to load embedded quests.json: " + err.Error())
	}
	getCatalog := func() *store.QuestCatalog {
		if provider != nil {
			if cat := provider(); cat != nil {
				return cat
			}
		}
		return fallbackCatalog
	}

	parseCharID := func(w http.ResponseWriter, r *http.Request) (int64, bool) {
		charID, err := strconv.ParseInt(r.PathValue("characterId"), 10, 64)
		if err != nil || charID <= 0 {
			writeJSONError(w, http.StatusBadRequest, "invalid characterId")
			return 0, false
		}
		return charID, true
	}

	mux.HandleFunc("GET /internal/wydm/quest/{characterId}", func(w http.ResponseWriter, r *http.Request) {
		charID, ok := parseCharID(w, r)
		if !ok {
			return
		}
		active, completedCount, err := st.GetActiveQuestState(r.Context(), getCatalog(), charID)
		if err != nil {
			writeStoreError(w, err)
			return
		}
		writeJSON(w, http.StatusOK, map[string]any{
			"character_id":    charID,
			"active_quest":    active,
			"completed_count": completedCount,
		})
	})

	mux.HandleFunc("POST /internal/wydm/quest/{characterId}/event", func(w http.ResponseWriter, r *http.Request) {
		charID, ok := parseCharID(w, r)
		if !ok {
			return
		}
		var req questEventRequest
		if !decodeJSONBody(w, r, &req) {
			return
		}
		if strings.TrimSpace(req.EventType) == "" {
			writeJSONError(w, http.StatusBadRequest, "event_type is required")
			return
		}
		active, completedCount, advanced, err := st.ApplyQuestEvent(
			r.Context(),
			getCatalog(),
			charID,
			req.EventType,
			req.Delta,
			req.Value,
		)
		if err != nil {
			writeStoreError(w, err)
			return
		}
		writeJSON(w, http.StatusOK, map[string]any{
			"character_id":    charID,
			"advanced":        advanced,
			"active_quest":    active,
			"completed_count": completedCount,
		})
	})

	mux.HandleFunc("POST /internal/wydm/quest/{characterId}/claim", func(w http.ResponseWriter, r *http.Request) {
		charID, ok := parseCharID(w, r)
		if !ok {
			return
		}
		var req questActionRequest
		if !decodeJSONBody(w, r, &req) {
			return
		}
		if req.QuestID <= 0 {
			writeJSONError(w, http.StatusBadRequest, "quest_id must be > 0")
			return
		}
		res, err := st.ClaimQuestReward(r.Context(), getCatalog(), charID, req.QuestID)
		if err != nil {
			switch {
			case errors.Is(err, store.ErrQuestAlreadyClaimed):
				writeJSON(w, http.StatusConflict, map[string]any{
					"error":           "quest already claimed",
					"already_claimed": true,
					"quest_id":        req.QuestID,
					"reward_exp":      0,
					"reward_gold":     0,
					"reward_item_id":  0,
					"reward_item_qty": 0,
				})
			case errors.Is(err, store.ErrQuestNotCompleted), errors.Is(err, store.ErrQuestNotActive):
				writeJSONError(w, http.StatusBadRequest, err.Error())
			default:
				writeStoreError(w, err)
			}
			return
		}
		writeJSON(w, http.StatusOK, map[string]any{
			"status":          "claimed",
			"already_claimed": false,
			"quest_id":        res.QuestID,
			"reward_exp":      res.RewardExp,
			"reward_gold":     res.RewardGold,
			"reward_item_id":  res.RewardItemID,
			"reward_item_qty": res.RewardItemQty,
			"next_quest":      res.NextQuest,
		})
	})

	mux.HandleFunc("POST /internal/wydm/quest/{characterId}/warp", func(w http.ResponseWriter, r *http.Request) {
		charID, ok := parseCharID(w, r)
		if !ok {
			return
		}
		var req questActionRequest
		if !decodeJSONBody(w, r, &req) {
			return
		}
		if req.QuestID <= 0 {
			writeJSONError(w, http.StatusBadRequest, "quest_id must be > 0")
			return
		}
		tx, ty, err := st.ValidateQuestWarp(r.Context(), getCatalog(), charID, req.QuestID)
		if err != nil {
			if errors.Is(err, store.ErrQuestWarpForbidden) {
				writeJSONError(w, http.StatusForbidden, "quest warp forbidden")
				return
			}
			writeStoreError(w, err)
			return
		}
		writeJSON(w, http.StatusOK, map[string]any{
			"status":   "ok",
			"quest_id": req.QuestID,
			"target_x": tx,
			"target_y": ty,
		})
	})
}
