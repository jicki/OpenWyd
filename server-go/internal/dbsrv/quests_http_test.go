package dbsrv_test

import (
	"bytes"
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"testing"

	"openwyd/server-go/internal/dbsrv"
	"openwyd/server-go/internal/store"
)

func TestSidecarQuestProgressionIdempotencyAndWarpGuard(t *testing.T) {
	ms := newMemStore()
	handler := dbsrv.NewSidecarHandler(nil, ms)
	const charID = "42"

	// 1. Initial GET returns Q01 in_progress
	rec := httptest.NewRecorder()
	req := httptest.NewRequest(http.MethodGet, "/internal/wydm/quest/"+charID, nil)
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET initial quest status=%d body=%s", rec.Code, rec.Body.String())
	}
	var stateResp struct {
		CharacterID    int64                `json:"character_id"`
		CompletedCount int                  `json:"completed_count"`
		ActiveQuest    *store.QuestStateView `json:"active_quest"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &stateResp); err != nil {
		t.Fatalf("decode GET quest: %v", err)
	}
	if stateResp.ActiveQuest == nil || stateResp.ActiveQuest.QuestID != 1 || stateResp.ActiveQuest.Status != store.QuestStatusInProgress {
		t.Fatalf("unexpected initial active quest: %+v", stateResp.ActiveQuest)
	}

	// 2. Claiming an in_progress quest must return 400
	claimBody := []byte(`{"quest_id":1}`)
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, httptest.NewRequest(http.MethodPost, "/internal/wydm/quest/"+charID+"/claim", bytes.NewReader(claimBody)))
	if rec.Code != http.StatusBadRequest {
		t.Fatalf("expected 400 claiming in_progress quest, got %d body=%s", rec.Code, rec.Body.String())
	}

	// 3. Warping on non-warpable Q01 must return 403
	warpBody := []byte(`{"quest_id":1}`)
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, httptest.NewRequest(http.MethodPost, "/internal/wydm/quest/"+charID+"/warp", bytes.NewReader(warpBody)))
	if rec.Code != http.StatusForbidden {
		t.Fatalf("expected 403 warping on Q01, got %d body=%s", rec.Code, rec.Body.String())
	}

	// 4. Non-matching event (mob_kill) must NOT advance Q01 (talk_npc)
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, httptest.NewRequest(http.MethodPost, "/internal/wydm/quest/"+charID+"/event", bytes.NewReader([]byte(`{"event_type":"mob_kill","delta":1}`))))
	if rec.Code != http.StatusOK {
		t.Fatalf("POST non-matching event status=%d body=%s", rec.Code, rec.Body.String())
	}
	var evResp struct {
		Advanced    bool                  `json:"advanced"`
		ActiveQuest *store.QuestStateView `json:"active_quest"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &evResp); err != nil {
		t.Fatalf("decode event resp: %v", err)
	}
	if evResp.Advanced || evResp.ActiveQuest.ProgressCount != 0 {
		t.Fatalf("non-matching event should not advance Q01: %+v", evResp)
	}

	// 5. Matching npc_interact completes Q01
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, httptest.NewRequest(http.MethodPost, "/internal/wydm/quest/"+charID+"/event", bytes.NewReader([]byte(`{"event_type":"npc_interact","delta":1}`))))
	if rec.Code != http.StatusOK {
		t.Fatalf("POST npc_interact status=%d body=%s", rec.Code, rec.Body.String())
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &evResp); err != nil {
		t.Fatalf("decode npc_interact resp: %v", err)
	}
	if !evResp.Advanced || evResp.ActiveQuest.Status != store.QuestStatusCompleted {
		t.Fatalf("expected Q01 completed, got %+v", evResp.ActiveQuest)
	}

	// 6. Claim Q01 succeeds atomically and unlocks Q02
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, httptest.NewRequest(http.MethodPost, "/internal/wydm/quest/"+charID+"/claim", bytes.NewReader(claimBody)))
	if rec.Code != http.StatusOK {
		t.Fatalf("POST claim Q01 status=%d body=%s", rec.Code, rec.Body.String())
	}
	var claimResp struct {
		AlreadyClaimed bool                  `json:"already_claimed"`
		RewardExp      uint32                `json:"reward_exp"`
		RewardGold     uint32                `json:"reward_gold"`
		NextQuest      *store.QuestStateView `json:"next_quest"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &claimResp); err != nil {
		t.Fatalf("decode claim resp: %v", err)
	}
	if claimResp.AlreadyClaimed || claimResp.RewardExp == 0 || claimResp.RewardGold == 0 {
		t.Fatalf("expected non-zero rewards on first claim, got %+v", claimResp)
	}
	if claimResp.NextQuest == nil || claimResp.NextQuest.QuestID != 2 {
		t.Fatalf("expected NextQuest Q02, got %+v", claimResp.NextQuest)
	}

	// 7. Duplicate claim on Q01 MUST return 409 Conflict with already_claimed: true and zero rewards
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, httptest.NewRequest(http.MethodPost, "/internal/wydm/quest/"+charID+"/claim", bytes.NewReader(claimBody)))
	if rec.Code != http.StatusConflict {
		t.Fatalf("expected 409 Conflict on duplicate claim, got %d body=%s", rec.Code, rec.Body.String())
	}
	var dupResp struct {
		AlreadyClaimed bool   `json:"already_claimed"`
		RewardExp      uint32 `json:"reward_exp"`
		RewardGold     uint32 `json:"reward_gold"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &dupResp); err != nil {
		t.Fatalf("decode duplicate claim resp: %v", err)
	}
	if !dupResp.AlreadyClaimed || dupResp.RewardExp != 0 || dupResp.RewardGold != 0 {
		t.Fatalf("duplicate claim must return already_claimed=true and 0 rewards, got %+v", dupResp)
	}

	// 8. Progress Q02 (5 mob_kill) -> claim -> Q03 unlocked
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, httptest.NewRequest(http.MethodPost, "/internal/wydm/quest/"+charID+"/event", bytes.NewReader([]byte(`{"event_type":"mob_kill","delta":5}`))))
	if rec.Code != http.StatusOK {
		t.Fatalf("POST Q02 mob_kill status=%d", rec.Code)
	}
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, httptest.NewRequest(http.MethodPost, "/internal/wydm/quest/"+charID+"/claim", bytes.NewReader([]byte(`{"quest_id":2}`))))
	if rec.Code != http.StatusOK {
		t.Fatalf("POST claim Q02 status=%d body=%s", rec.Code, rec.Body.String())
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &claimResp); err != nil {
		t.Fatalf("decode claim Q02: %v", err)
	}
	if claimResp.NextQuest == nil || claimResp.NextQuest.QuestID != 3 {
		t.Fatalf("expected Q03 unlocked after claiming Q02, got %+v", claimResp.NextQuest)
	}

	// 9. Warping on a locked future quest (Q06 while Q03 is active) must return 403
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, httptest.NewRequest(http.MethodPost, "/internal/wydm/quest/"+charID+"/warp", bytes.NewReader([]byte(`{"quest_id":6}`))))
	if rec.Code != http.StatusForbidden {
		t.Fatalf("expected 403 warping on locked quest Q06, got %d body=%s", rec.Code, rec.Body.String())
	}
}

func TestRegisterQuestRoutesWithProviderHotReload(t *testing.T) {
	ms := newMemStore()
	cat1, err := store.LoadQuestCatalog([]byte(`{
		"quests": [
			{"id": 501, "titleZh": "初始任务", "objectiveType": "talk_npc", "targetCount": 1, "nextQuestId": 0}
		]
	}`))
	if err != nil {
		t.Fatalf("LoadQuestCatalog cat1: %v", err)
	}
	cat2, err := store.LoadQuestCatalog([]byte(`{
		"quests": [
			{"id": 502, "titleZh": "热更新任务", "objectiveType": "kill_mob", "targetCount": 3, "nextQuestId": 0}
		]
	}`))
	if err != nil {
		t.Fatalf("LoadQuestCatalog cat2: %v", err)
	}

	activeCat := cat1
	mux := http.NewServeMux()
	dbsrv.RegisterQuestRoutesWithProvider(mux, ms, func() *store.QuestCatalog {
		return activeCat
	})

	rec := httptest.NewRecorder()
	mux.ServeHTTP(rec, httptest.NewRequest(http.MethodGet, "/internal/wydm/quest/9001", nil))
	if rec.Code != http.StatusOK {
		t.Fatalf("GET char 9001 status=%d body=%s", rec.Code, rec.Body.String())
	}
	var resp struct {
		ActiveQuest *store.QuestStateView `json:"active_quest"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &resp); err != nil {
		t.Fatalf("decode resp 1: %v", err)
	}
	if resp.ActiveQuest == nil || resp.ActiveQuest.QuestID != 501 {
		t.Fatalf("expected quest 501 before swap, got %+v", resp.ActiveQuest)
	}

	// Swap catalog atomically; new character sees quest 502 without remounting routes.
	activeCat = cat2
	rec = httptest.NewRecorder()
	mux.ServeHTTP(rec, httptest.NewRequest(http.MethodGet, "/internal/wydm/quest/9002", nil))
	if rec.Code != http.StatusOK {
		t.Fatalf("GET char 9002 status=%d body=%s", rec.Code, rec.Body.String())
	}
	resp.ActiveQuest = nil
	if err := json.Unmarshal(rec.Body.Bytes(), &resp); err != nil {
		t.Fatalf("decode resp 2: %v", err)
	}
	if resp.ActiveQuest == nil || resp.ActiveQuest.QuestID != 502 || resp.ActiveQuest.TitleZh != "热更新任务" {
		t.Fatalf("expected quest 502 after swap, got %+v", resp.ActiveQuest)
	}
}
