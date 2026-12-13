package dbsrv_test

import (
	"bytes"
	"context"
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"strconv"
	"strings"
	"testing"

	"openwyd/server-go/internal/dbsrv"
	"openwyd/server-go/internal/liveops"
)

func TestSidecarHTTPPersistsSkillPresetsAndMetrics(t *testing.T) {
	st := newMemStore()
	srv := dbsrv.NewServer(st, dbsrv.Config{})
	handler := dbsrv.NewSidecarHandler(srv, st)

	// 1. /healthz
	req := httptest.NewRequest(http.MethodGet, "/healthz", nil)
	rec := httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET /healthz status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}

	// 2. PUT /v1/characters/1/skill-presets
	putBody := `{"preset_index":0,"name":"PvE Burst","hotbar_slots":[1,2,3,4,5],"is_active":true}`
	req = httptest.NewRequest(http.MethodPut, "/v1/characters/1/skill-presets", strings.NewReader(putBody))
	req.Header.Set("Content-Type", "application/json")
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("PUT skill-presets status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}

	// 3. GET /v1/characters/1/skill-presets
	req = httptest.NewRequest(http.MethodGet, "/v1/characters/1/skill-presets", nil)
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET skill-presets status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
	var presetsResp struct {
		CharacterID int64 `json:"character_id"`
		Presets     []struct {
			PresetIndex int16   `json:"preset_index"`
			Name        string  `json:"name"`
			HotbarSlots []int32 `json:"hotbar_slots"`
			IsActive    bool    `json:"is_active"`
		} `json:"presets"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &presetsResp); err != nil {
		t.Fatalf("unmarshal presets response: %v", err)
	}
	if presetsResp.CharacterID != 1 || len(presetsResp.Presets) != 1 {
		t.Fatalf("unexpected presets response: %+v", presetsResp)
	}
	if presetsResp.Presets[0].Name != "PvE Burst" || !presetsResp.Presets[0].IsActive || len(presetsResp.Presets[0].HotbarSlots) != 5 {
		t.Fatalf("unexpected preset item: %+v", presetsResp.Presets[0])
	}

	// 4. POST /v1/items/enhance-transfer (idempotent)
	enhBody := []byte(`{"idempotency_key":"enh-001","character_id":1,"source_enhance_level":11,"target_enhance_level":12,"pity_counter":3,"transferred_attrs":{"damage":42},"status":"completed"}`)
	req = httptest.NewRequest(http.MethodPost, "/v1/items/enhance-transfer", bytes.NewReader(enhBody))
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusCreated {
		t.Fatalf("POST enhance-transfer status=%d want 201 body=%s", rec.Code, rec.Body.String())
	}
	req = httptest.NewRequest(http.MethodPost, "/v1/items/enhance-transfer", bytes.NewReader(enhBody))
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusConflict {
		t.Fatalf("duplicate POST enhance-transfer status=%d want 409 body=%s", rec.Code, rec.Body.String())
	}

	// 5. PUT & GET /v1/seasons/S1/progress
	seasonBody := `{"account_id":10,"points":1500,"tier":5,"claimed_rewards":["tier_1","tier_5"],"extra_data":{"pass":"premium"}}`
	req = httptest.NewRequest(http.MethodPut, "/v1/seasons/S1/progress", strings.NewReader(seasonBody))
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("PUT season progress status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
	req = httptest.NewRequest(http.MethodGet, "/v1/seasons/S1/progress?account_id=10", nil)
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET season progress status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
	if !strings.Contains(rec.Body.String(), `"points":1500`) || !strings.Contains(rec.Body.String(), `"tier":5`) {
		t.Fatalf("unexpected season progress body: %s", rec.Body.String())
	}

	// 6. GET /metrics must expose openwyd_dbsrv_packets_total
	srv.RecordPacketMetric("0x0803", "ok", 0.001)
	req = httptest.NewRequest(http.MethodGet, "/metrics", nil)
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET /metrics status=%d want 200", rec.Code)
	}
	if !strings.Contains(rec.Body.String(), "openwyd_dbsrv_packets_total") {
		t.Fatalf("expected openwyd_dbsrv_packets_total in /metrics output, got:\n%s", rec.Body.String())
	}
}

func TestSidecarHTTPBodySizeLimit413(t *testing.T) {
	st := newMemStore()
	srv := dbsrv.NewServer(st, dbsrv.Config{})
	handler := dbsrv.NewSidecarHandler(srv, st)

	oversized := `{"name":"` + strings.Repeat("a", (1<<20)+1024) + `"}`
	cases := []struct {
		method string
		path   string
	}{
		{http.MethodPut, "/v1/characters/1/skill-presets"},
		{http.MethodPost, "/v1/items/enhance-transfer"},
		{http.MethodPut, "/v1/seasons/S1/progress"},
		{http.MethodPut, "/v1/world/kefra"},
		{http.MethodPost, "/v1/world/royal-arena/results"},
	}
	for _, tc := range cases {
		req := httptest.NewRequest(tc.method, tc.path, strings.NewReader(oversized))
		req.Header.Set("Content-Type", "application/json")
		rec := httptest.NewRecorder()
		handler.ServeHTTP(rec, req)
		if rec.Code != http.StatusRequestEntityTooLarge {
			t.Fatalf("%s %s oversized body status=%d want 413 body=%s", tc.method, tc.path, rec.Code, rec.Body.String())
		}
	}
}

func TestSidecarHTTPGetEnhanceTransferSerializationAndLimitCap(t *testing.T) {
	st := newMemStore()
	srv := dbsrv.NewServer(st, dbsrv.Config{})
	handler := dbsrv.NewSidecarHandler(srv, st)

	// Empty result must serialize as [] (not null).
	req := httptest.NewRequest(http.MethodGet, "/v1/items/enhance-transfer?character_id=999", nil)
	rec := httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET empty enhance-transfer status=%d want 200", rec.Code)
	}
	if strings.Contains(rec.Body.String(), `"records":null`) || !strings.Contains(rec.Body.String(), `"records":[]`) {
		t.Fatalf("expected empty records as [], got body=%s", rec.Body.String())
	}

	// Seed 505 records for character 42 and verify snake_case keys and limit cap <= 500.
	for i := 0; i < 505; i++ {
		body := []byte(`{"idempotency_key":"k-` + string(rune('0'+i/100)) + string(rune('0'+(i/10)%10)) + string(rune('0'+i%10)) + `","character_id":42,"source_enhance_level":10,"target_enhance_level":11,"pity_counter":2,"transferred_attrs":{"dmg":7},"status":"completed"}`)
		preq := httptest.NewRequest(http.MethodPost, "/v1/items/enhance-transfer", bytes.NewReader(body))
		prec := httptest.NewRecorder()
		handler.ServeHTTP(prec, preq)
		if prec.Code != http.StatusCreated {
			t.Fatalf("POST seed %d status=%d body=%s", i, prec.Code, prec.Body.String())
		}
	}

	req = httptest.NewRequest(http.MethodGet, "/v1/items/enhance-transfer?character_id=42&limit=9999", nil)
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET enhance-transfer status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
	var resp struct {
		CharacterID int64            `json:"character_id"`
		Records     []map[string]any `json:"records"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &resp); err != nil {
		t.Fatalf("unmarshal GET enhance-transfer: %v", err)
	}
	if len(resp.Records) != 500 {
		t.Fatalf("expected limit capped to 500 records, got %d", len(resp.Records))
	}
	first := resp.Records[0]
	for _, wantKey := range []string{"idempotency_key", "character_id", "source_enhance_level", "target_enhance_level", "pity_counter", "status"} {
		if _, ok := first[wantKey]; !ok {
			t.Fatalf("expected snake_case key %q in enhance-transfer record, got %v", wantKey, first)
		}
	}
	for _, badKey := range []string{"IdempotencyKey", "CharacterID", "SourceEnhanceLevel"} {
		if _, ok := first[badKey]; ok {
			t.Fatalf("unexpected PascalCase key %q in enhance-transfer record, got %v", badKey, first)
		}
	}
}

func TestSidecarResolveSession(t *testing.T) {
	st := newMemStore()
	st.seedAccount("HERO01", "secret")

	// Seed two characters on HERO01: slot 0 with rich WYD M state, slot 1 fresh.
	ctx := context.Background()
	acc, err := st.LoadAccountSnapshot(ctx, "HERO01")
	if err != nil {
		t.Fatalf("LoadAccountSnapshot: %v", err)
	}
	acc.Char[0].MobName = "HeroMain"
	acc.Char[0].Class = 4
	acc.Char[1].MobName = "HeroAlt"
	acc.Char[1].Class = 0
	if err := st.SaveAccountSnapshot(ctx, acc); err != nil {
		t.Fatalf("SaveAccountSnapshot: %v", err)
	}

	srv := dbsrv.NewServer(st, dbsrv.Config{})
	handler := dbsrv.NewSidecarHandler(srv, st)

	// First resolve slot 0 to obtain its real assigned IDs, then persist WYD M state via HTTP endpoints.
	req := httptest.NewRequest(http.MethodGet, "/v1/sessions/resolve?account=HERO01&slot=0&season_id=season-1", nil)
	rec := httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("initial GET /v1/sessions/resolve status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}

	var initial struct {
		AccountID   int64 `json:"account_id"`
		CharacterID int64 `json:"character_id"`
		Presets     []any `json:"presets"`
		PityCounter int32 `json:"pity_counter"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &initial); err != nil {
		t.Fatalf("unmarshal initial resolve response: %v", err)
	}
	if initial.AccountID <= 0 || initial.CharacterID <= 0 {
		t.Fatalf("expected positive account_id and character_id, got %+v", initial)
	}
	if strings.Contains(rec.Body.String(), `"presets":null`) {
		t.Fatalf("expected empty presets as [], got %s", rec.Body.String())
	}

	// Persist two skill presets (preset 1 active), two enhance transfers (latest pity=4), and season progress.
	putPreset0 := `{"preset_index":0,"name":"PvE","hotbar_slots":[10,11,-1],"is_active":true}`
	req = httptest.NewRequest(http.MethodPut, "/v1/characters/"+strconv.FormatInt(initial.CharacterID, 10)+"/skill-presets", strings.NewReader(putPreset0))
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("PUT preset 0 status=%d body=%s", rec.Code, rec.Body.String())
	}

	putPreset1 := `{"preset_index":1,"name":"PvP","hotbar_slots":[304,12,-1],"is_active":true}`
	req = httptest.NewRequest(http.MethodPut, "/v1/characters/"+strconv.FormatInt(initial.CharacterID, 10)+"/skill-presets", strings.NewReader(putPreset1))
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("PUT preset 1 status=%d body=%s", rec.Code, rec.Body.String())
	}

	enh1 := `{"idempotency_key":"resolve-enh-1","character_id":` + strconv.FormatInt(initial.CharacterID, 10) + `,"source_enhance_level":9,"target_enhance_level":9,"pity_counter":2,"status":"enhance_failed"}`
	req = httptest.NewRequest(http.MethodPost, "/v1/items/enhance-transfer", strings.NewReader(enh1))
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusCreated {
		t.Fatalf("POST enh1 status=%d body=%s", rec.Code, rec.Body.String())
	}

	enh2 := `{"idempotency_key":"resolve-enh-2","character_id":` + strconv.FormatInt(initial.CharacterID, 10) + `,"source_enhance_level":9,"target_enhance_level":9,"pity_counter":4,"status":"enhance_failed"}`
	req = httptest.NewRequest(http.MethodPost, "/v1/items/enhance-transfer", strings.NewReader(enh2))
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusCreated {
		t.Fatalf("POST enh2 status=%d body=%s", rec.Code, rec.Body.String())
	}

	// Subsequent attribute-transfer audit row (status="completed", pity_counter=0)
	// must NOT reset the hydrated enhancement pity counter.
	attrTransfer := `{"idempotency_key":"resolve-xfer-1","character_id":` + strconv.FormatInt(initial.CharacterID, 10) + `,"source_enhance_level":11,"target_enhance_level":11,"pity_counter":0,"status":"completed"}`
	req = httptest.NewRequest(http.MethodPost, "/v1/items/enhance-transfer", strings.NewReader(attrTransfer))
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusCreated {
		t.Fatalf("POST attrTransfer status=%d body=%s", rec.Code, rec.Body.String())
	}

	seasonBody := `{"account_id":` + strconv.FormatInt(initial.AccountID, 10) + `,"character_id":` + strconv.FormatInt(initial.CharacterID, 10) + `,"points":550,"tier":5,"claimed_rewards":["free:1","premium:2"],"extra_data":{"premium_unlocked":true},"mission_caps":{"mission_day_key":20799,"daily_mission_points":[200,50,80,25,15],"mission_week_key":2971,"weekly_points_awarded":370}}`
	req = httptest.NewRequest(http.MethodPut, "/v1/seasons/season-1/progress", strings.NewReader(seasonBody))
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("PUT season progress status=%d body=%s", rec.Code, rec.Body.String())
	}

	// Resolve again using lowercase username (case-insensitive) and verify all hydrated fields.
	req = httptest.NewRequest(http.MethodGet, "/v1/sessions/resolve?account=hero01&slot=0&season_id=season-1", nil)
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET /v1/sessions/resolve status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}

	var resolved struct {
		AccountID   int64 `json:"account_id"`
		CharacterID int64 `json:"character_id"`
		Presets     []struct {
			PresetIndex int16   `json:"preset_index"`
			Name        string  `json:"name"`
			HotbarSlots []int32 `json:"hotbar_slots"`
			IsActive    bool    `json:"is_active"`
		} `json:"presets"`
		PityCounter    int32 `json:"pity_counter"`
		SeasonProgress struct {
			SeasonID       string         `json:"season_id"`
			AccountID      int64          `json:"account_id"`
			Points         int64          `json:"points"`
			Tier           int32          `json:"tier"`
			ClaimedRewards []string       `json:"claimed_rewards"`
			ExtraData      map[string]any `json:"extra_data"`
			MissionCaps    map[string]any `json:"mission_caps"`
		} `json:"season_progress"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &resolved); err != nil {
		t.Fatalf("unmarshal resolve response: %v", err)
	}
	if resolved.AccountID != initial.AccountID || resolved.CharacterID != initial.CharacterID {
		t.Fatalf("IDs mismatch: got (%d, %d) want (%d, %d)", resolved.AccountID, resolved.CharacterID, initial.AccountID, initial.CharacterID)
	}
	if len(resolved.Presets) != 2 {
		t.Fatalf("presets len=%d want 2 (%+v)", len(resolved.Presets), resolved.Presets)
	}
	if resolved.Presets[0].PresetIndex != 0 || resolved.Presets[0].IsActive {
		t.Fatalf("unexpected preset[0]: %+v", resolved.Presets[0])
	}
	if resolved.Presets[1].PresetIndex != 1 || !resolved.Presets[1].IsActive || resolved.Presets[1].Name != "PvP" {
		t.Fatalf("unexpected preset[1]: %+v", resolved.Presets[1])
	}
	if resolved.PityCounter != 4 {
		t.Fatalf("pity_counter=%d want 4", resolved.PityCounter)
	}
	if resolved.SeasonProgress.SeasonID != "season-1" || resolved.SeasonProgress.Points != 550 || resolved.SeasonProgress.Tier != 5 {
		t.Fatalf("unexpected season_progress: %+v", resolved.SeasonProgress)
	}
	if len(resolved.SeasonProgress.ClaimedRewards) != 2 || resolved.SeasonProgress.ClaimedRewards[0] != "free:1" || resolved.SeasonProgress.ClaimedRewards[1] != "premium:2" {
		t.Fatalf("unexpected claimed_rewards: %+v", resolved.SeasonProgress.ClaimedRewards)
	}
	if unlocked, _ := resolved.SeasonProgress.ExtraData["premium_unlocked"].(bool); !unlocked {
		t.Fatalf("expected extra_data.premium_unlocked=true, got %+v", resolved.SeasonProgress.ExtraData)
	}
	if dayKey, _ := resolved.SeasonProgress.MissionCaps["mission_day_key"].(float64); int(dayKey) != 20799 {
		t.Fatalf("expected mission_caps.mission_day_key=20799, got %+v", resolved.SeasonProgress.MissionCaps)
	}
	if weekAwarded, _ := resolved.SeasonProgress.MissionCaps["weekly_points_awarded"].(float64); int(weekAwarded) != 370 {
		t.Fatalf("expected mission_caps.weekly_points_awarded=370, got %+v", resolved.SeasonProgress.MissionCaps)
	}
	if dailyArr, ok := resolved.SeasonProgress.MissionCaps["daily_mission_points"].([]any); !ok || len(dailyArr) != 5 || int(dailyArr[0].(float64)) != 200 {
		t.Fatalf("expected mission_caps.daily_mission_points=[200,50,80,25,15], got %+v", resolved.SeasonProgress.MissionCaps)
	}

	// Invalid slots and missing account -> 400 Bad Request.
	for _, badURL := range []string{
		"/v1/sessions/resolve?account=HERO01&slot=-1&season_id=season-1",
		"/v1/sessions/resolve?account=HERO01&slot=4&season_id=season-1",
		"/v1/sessions/resolve?account=HERO01&slot=abc&season_id=season-1",
		"/v1/sessions/resolve?account=HERO01&season_id=season-1",
		"/v1/sessions/resolve?slot=0&season_id=season-1",
	} {
		req = httptest.NewRequest(http.MethodGet, badURL, nil)
		rec = httptest.NewRecorder()
		handler.ServeHTTP(rec, req)
		if rec.Code != http.StatusBadRequest {
			t.Fatalf("GET %s status=%d want 400 body=%s", badURL, rec.Code, rec.Body.String())
		}
	}

	// Unknown account or empty character slot -> 404 Not Found.
	for _, notFoundURL := range []string{
		"/v1/sessions/resolve?account=NO_SUCH_USER&slot=0&season_id=season-1",
		"/v1/sessions/resolve?account=HERO01&slot=2&season_id=season-1",
	} {
		req = httptest.NewRequest(http.MethodGet, notFoundURL, nil)
		rec = httptest.NewRecorder()
		handler.ServeHTTP(rec, req)
		if rec.Code != http.StatusNotFound {
			t.Fatalf("GET %s status=%d want 404 body=%s", notFoundURL, rec.Code, rec.Body.String())
		}
	}
}

func TestSidecarHTTPWorldKefraRoyalArenaAndActiveSeason(t *testing.T) {
	st := newMemStore()
	srv := dbsrv.NewServer(st, dbsrv.Config{})
	handler := dbsrv.NewSidecarHandler(srv, st)

	// 1. GET /v1/world/kefra returns default alive state.
	req := httptest.NewRequest(http.MethodGet, "/v1/world/kefra", nil)
	rec := httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("initial GET /v1/world/kefra status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
	var kefraResp struct {
		IsDead           bool  `json:"is_dead"`
		KilledAtEpoch    int64 `json:"killed_at_epoch"`
		ResetAtEpoch     int64 `json:"reset_at_epoch"`
		BuffExpiresEpoch int64 `json:"buff_expires_epoch"`
		KillerGuildID    int32 `json:"killer_guild_id"`
		BuffActive       bool  `json:"buff_active"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &kefraResp); err != nil {
		t.Fatalf("unmarshal initial kefra response: %v", err)
	}
	if kefraResp.IsDead || kefraResp.KillerGuildID != 0 || kefraResp.BuffActive {
		t.Fatalf("unexpected default kefra state: %+v", kefraResp)
	}

	// 2. PUT /v1/world/kefra persists boss kill state and GET restores it.
	killBody := `{"is_dead":true,"killed_at_epoch":1000,"reset_at_epoch":87400,"buff_expires_epoch":4600,"killer_guild_id":77,"buff_active":true}`
	req = httptest.NewRequest(http.MethodPut, "/v1/world/kefra", strings.NewReader(killBody))
	req.Header.Set("Content-Type", "application/json")
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("PUT /v1/world/kefra status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}

	req = httptest.NewRequest(http.MethodGet, "/v1/world/kefra", nil)
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET /v1/world/kefra after PUT status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &kefraResp); err != nil {
		t.Fatalf("unmarshal killed kefra response: %v", err)
	}
	if !kefraResp.IsDead || kefraResp.KillerGuildID != 77 || kefraResp.KilledAtEpoch != 1000 || kefraResp.ResetAtEpoch != 87400 || kefraResp.BuffExpiresEpoch != 4600 || !kefraResp.BuffActive {
		t.Fatalf("persisted kefra state mismatch: %+v", kefraResp)
	}

	// 3. GET /v1/world/royal-arena/results when empty serializes [] (not null).
	req = httptest.NewRequest(http.MethodGet, "/v1/world/royal-arena/results", nil)
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET empty royal-arena results status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
	if !strings.Contains(rec.Body.String(), `"results":[]`) {
		t.Fatalf("expected empty results as [], got %s", rec.Body.String())
	}

	// 4. POST /v1/world/royal-arena/results is idempotent by match_id (201 then 409).
	arenaBody := []byte(`{"match_id":"ra-match-100","winner_character_id":5001,"participant_count":4,"duration_sec":185,"rewards_json":{"winner_team":0,"team_a_score":70,"team_b_score":20}}`)
	req = httptest.NewRequest(http.MethodPost, "/v1/world/royal-arena/results", bytes.NewReader(arenaBody))
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusCreated {
		t.Fatalf("POST royal-arena results status=%d want 201 body=%s", rec.Code, rec.Body.String())
	}

	req = httptest.NewRequest(http.MethodPost, "/v1/world/royal-arena/results", bytes.NewReader(arenaBody))
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusConflict {
		t.Fatalf("duplicate POST royal-arena results status=%d want 409 body=%s", rec.Code, rec.Body.String())
	}

	req = httptest.NewRequest(http.MethodGet, "/v1/world/royal-arena/results?limit=10", nil)
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET royal-arena results status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
	if !strings.Contains(rec.Body.String(), `"match_id":"ra-match-100"`) || !strings.Contains(rec.Body.String(), `"winner_character_id":5001`) {
		t.Fatalf("unexpected royal-arena results body: %s", rec.Body.String())
	}

	// 5. GET /v1/seasons/active returns sensible default when season_configs is empty.
	req = httptest.NewRequest(http.MethodGet, "/v1/seasons/active", nil)
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET /v1/seasons/active status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
	var seasonCfg struct {
		SeasonID int32          `json:"season_id"`
		Name     string         `json:"name"`
		Active   bool           `json:"active"`
		Config   map[string]any `json:"config_json"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &seasonCfg); err != nil {
		t.Fatalf("unmarshal active season config: %v", err)
	}
	if seasonCfg.SeasonID != 1 || !seasonCfg.Active || seasonCfg.Name == "" {
		t.Fatalf("unexpected default active season config: %+v", seasonCfg)
	}
}

func TestSidecarHTTPRejectsInvalidSeasonIDs(t *testing.T) {
	st := newMemStore()
	st.seedAccount("SECUSR1", "secret")
	srv := dbsrv.NewServer(st, dbsrv.Config{})
	handler := dbsrv.NewSidecarHandler(srv, st)

	invalidEncodedIDs := []string{
		"..%2F..%2Fetc%2Fpasswd",
		"1%3B%20DROP%20TABLE%20accounts%3B--",
		"season%201",
		"-leading-dash",
		"_leading_underscore",
		strings.Repeat("a", 65),
	}

	validBody := `{"account_id":1,"points":100,"tier":1,"claimed_rewards":[]}`
	for _, encID := range invalidEncodedIDs {
		req := httptest.NewRequest(http.MethodPut, "/v1/seasons/"+encID+"/progress", strings.NewReader(validBody))
		req.Header.Set("Content-Type", "application/json")
		rec := httptest.NewRecorder()
		handler.ServeHTTP(rec, req)
		if rec.Code != http.StatusBadRequest {
			t.Fatalf("PUT /v1/seasons/%s/progress status=%d want 400 body=%s", encID, rec.Code, rec.Body.String())
		}

		req = httptest.NewRequest(http.MethodGet, "/v1/seasons/"+encID+"/progress?account_id=1", nil)
		rec = httptest.NewRecorder()
		handler.ServeHTTP(rec, req)
		if rec.Code != http.StatusBadRequest {
			t.Fatalf("GET /v1/seasons/%s/progress status=%d want 400 body=%s", encID, rec.Code, rec.Body.String())
		}

		req = httptest.NewRequest(http.MethodGet, "/v1/sessions/resolve?account=SECUSR1&slot=0&season_id="+encID, nil)
		rec = httptest.NewRecorder()
		handler.ServeHTTP(rec, req)
		if rec.Code != http.StatusBadRequest {
			t.Fatalf("GET /v1/sessions/resolve?season_id=%s status=%d want 400 body=%s", encID, rec.Code, rec.Body.String())
		}
	}

	// 64-character alphanumeric season_id boundary must be accepted.
	maxValidID := strings.Repeat("a", 64)
	req := httptest.NewRequest(http.MethodPut, "/v1/seasons/"+maxValidID+"/progress", strings.NewReader(validBody))
	req.Header.Set("Content-Type", "application/json")
	rec := httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("PUT 64-char valid season_id status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}

	// Negative points/tier and non-positive character_id must all be rejected with 400 Bad Request.
	invalidBodies := []struct {
		name string
		body string
	}{
		{"negative_points", `{"account_id":1,"points":-10,"tier":0,"claimed_rewards":[]}`},
		{"negative_tier", `{"account_id":1,"points":100,"tier":-1,"claimed_rewards":[]}`},
		{"zero_character_id", `{"account_id":1,"character_id":0,"points":100,"tier":1,"claimed_rewards":[]}`},
		{"negative_character_id", `{"account_id":1,"character_id":-5,"points":100,"tier":1,"claimed_rewards":[]}`},
	}
	for _, tc := range invalidBodies {
		req := httptest.NewRequest(http.MethodPut, "/v1/seasons/season-1/progress", strings.NewReader(tc.body))
		req.Header.Set("Content-Type", "application/json")
		rec := httptest.NewRecorder()
		handler.ServeHTTP(rec, req)
		if rec.Code != http.StatusBadRequest {
			t.Fatalf("PUT %s status=%d want 400 body=%s", tc.name, rec.Code, rec.Body.String())
		}
	}
}

func TestSidecarMountsLiveOpsAndWiresSeasonVersionBump(t *testing.T) {
	st := newMemStore()
	srv := dbsrv.NewServer(st, dbsrv.Config{})
	cc, err := liveops.NewConfigCenter(nil)
	if err != nil {
		t.Fatalf("NewConfigCenter: %v", err)
	}
	svc := liveops.NewService(nil, cc)

	handler := dbsrv.NewSidecarHandlerWithConfig(srv, st, dbsrv.SidecarConfig{
		AdminOptions:        []dbsrv.AdminOption{dbsrv.WithAdminToken("sidecar-secret")},
		LiveOpsConfigCenter: cc,
		LiveOpsService:      svc,
		LiveOpsHTTPConfig: liveops.HTTPConfig{
			AdminToken:   "sidecar-secret",
			ConfigCenter: cc,
		},
	})

	initialVer := cc.Version()

	// 1. Admin liveops route mounted alongside /v1/admin/* without mux conflict
	req := httptest.NewRequest(http.MethodGet, "/v1/admin/liveops/configs/quests", nil)
	rec := httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusUnauthorized {
		t.Fatalf("unauthenticated GET /v1/admin/liveops/configs/quests status=%d want 401", rec.Code)
	}

	req = httptest.NewRequest(http.MethodGet, "/v1/admin/liveops/configs/quests", nil)
	req.Header.Set("Authorization", "Bearer sidecar-secret")
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("authenticated GET /v1/admin/liveops/configs/quests status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}

	// 2. PUT /v1/admin/seasons/active triggers WithOnSeasonUpdated -> cc.BumpVersion()
	seasonBody := `{"season_id":2,"name":"Season 2","points_per_tier":1000,"max_tier":30}`
	req = httptest.NewRequest(http.MethodPut, "/v1/admin/seasons/active", strings.NewReader(seasonBody))
	req.Header.Set("Authorization", "Bearer sidecar-secret")
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("PUT /v1/admin/seasons/active status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
	if cc.Version() <= initialVer {
		t.Fatalf("expected ConfigCenter version to bump after season update: before=%d after=%d", initialVer, cc.Version())
	}
}
