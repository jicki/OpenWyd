package liveops_test

import (
	"bytes"
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
	"time"

	"openwyd/server-go/internal/liveops"
	"openwyd/server-go/internal/store"
)

func newTestHTTPMux(t *testing.T, cfg liveops.HTTPConfig) (*http.ServeMux, *fakeLiveOpsStore, *liveops.ConfigCenter, *liveops.Service) {
	t.Helper()
	st := newFakeStore()
	cc, err := liveops.NewConfigCenter(st)
	if err != nil {
		t.Fatalf("NewConfigCenter: %v", err)
	}
	svc := liveops.NewService(st, cc)
	if cfg.ConfigCenter == nil {
		cfg.ConfigCenter = cc
	}
	mux := http.NewServeMux()
	liveops.RegisterRoutes(mux, svc, cfg)
	return mux, st, cc, svc
}

func TestAdminLiveOpsAuthGuards(t *testing.T) {
	t.Run("empty admin token returns 403", func(t *testing.T) {
		mux, _, _, _ := newTestHTTPMux(t, liveops.HTTPConfig{AdminToken: ""})

		req := httptest.NewRequest(http.MethodGet, "/v1/admin/liveops/announcements", nil)
		rec := httptest.NewRecorder()
		mux.ServeHTTP(rec, req)
		if rec.Code != http.StatusForbidden {
			t.Fatalf("status = %d, want 403 body=%s", rec.Code, rec.Body.String())
		}
	})

	t.Run("missing or invalid bearer token returns 401", func(t *testing.T) {
		mux, _, _, _ := newTestHTTPMux(t, liveops.HTTPConfig{AdminToken: "secret-token-123"})

		for _, hdr := range []string{"", "Basic abc", "Bearer wrong-token"} {
			req := httptest.NewRequest(http.MethodGet, "/v1/admin/liveops/announcements", nil)
			if hdr != "" {
				req.Header.Set("Authorization", hdr)
			}
			rec := httptest.NewRecorder()
			mux.ServeHTTP(rec, req)
			if rec.Code != http.StatusUnauthorized {
				t.Fatalf("Authorization=%q status=%d, want 401 body=%s", hdr, rec.Code, rec.Body.String())
			}
		}
	})

	t.Run("valid bearer token succeeds and records actor", func(t *testing.T) {
		mux, st, _, _ := newTestHTTPMux(t, liveops.HTTPConfig{AdminToken: "secret-token-123"})

		body := `{"server_id":0,"title":"Maintenance Notice","body":"Restart at 04:00","category":"marquee","priority":10,"active":true}`
		req := httptest.NewRequest(http.MethodPost, "/v1/admin/liveops/announcements", strings.NewReader(body))
		req.Header.Set("Authorization", "Bearer secret-token-123")
		req.Header.Set("X-Admin-Actor", "gm_alice")
		rec := httptest.NewRecorder()
		mux.ServeHTTP(rec, req)
		if rec.Code != http.StatusCreated {
			t.Fatalf("POST announcement status=%d, want 201 body=%s", rec.Code, rec.Body.String())
		}
		if len(st.auditLogs) == 0 || st.auditLogs[len(st.auditLogs)-1].Actor != "gm_alice" {
			t.Fatalf("expected audit log actor gm_alice, got %+v", st.auditLogs)
		}

		// GET announcements
		req = httptest.NewRequest(http.MethodGet, "/v1/admin/liveops/announcements", nil)
		req.Header.Set("Authorization", "Bearer secret-token-123")
		rec = httptest.NewRecorder()
		mux.ServeHTTP(rec, req)
		if rec.Code != http.StatusOK {
			t.Fatalf("GET announcements status=%d, want 200 body=%s", rec.Code, rec.Body.String())
		}
		if !strings.Contains(rec.Body.String(), "Maintenance Notice") {
			t.Fatalf("expected announcement in response, got %s", rec.Body.String())
		}
	})
}

func TestAdminQuestConfigHotReloadBumpsRuntimeVersion(t *testing.T) {
	mux, _, _, _ := newTestHTTPMux(t, liveops.HTTPConfig{AdminToken: "gm-token"})

	// 1. Initial runtime-config version
	req := httptest.NewRequest(http.MethodGet, "/internal/wydm/liveops/runtime-config", nil)
	rec := httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET runtime-config status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
	var initialCfg liveops.RuntimeConfig
	if err := json.Unmarshal(rec.Body.Bytes(), &initialCfg); err != nil {
		t.Fatalf("unmarshal runtime-config: %v", err)
	}

	// 2. GET current quest config
	req = httptest.NewRequest(http.MethodGet, "/v1/admin/liveops/configs/quests", nil)
	req.Header.Set("Authorization", "Bearer gm-token")
	rec = httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET quests config status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}

	// 3. PUT invalid quest JSON -> 400
	req = httptest.NewRequest(http.MethodPut, "/v1/admin/liveops/configs/quests", strings.NewReader(`{"quests":[]}`))
	req.Header.Set("Authorization", "Bearer gm-token")
	rec = httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	if rec.Code != http.StatusBadRequest {
		t.Fatalf("PUT invalid quests status=%d want 400 body=%s", rec.Code, rec.Body.String())
	}

	// 4. PUT valid quest catalog -> 200 and bumps config_version
	validQuests := `{"quests":[{"id":1,"titleZh":"热更新测试任务","objectiveType":"kill_mob","targetCount":3,"targetX":2100,"targetY":2100,"warpAllowed":true,"rewardExp":500,"rewardGold":1000,"nextQuestId":0}]}`
	req = httptest.NewRequest(http.MethodPut, "/v1/admin/liveops/configs/quests", strings.NewReader(validQuests))
	req.Header.Set("Authorization", "Bearer gm-token")
	rec = httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("PUT valid quests status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
	var putResp struct {
		Version    int64 `json:"version"`
		QuestCount int   `json:"quest_count"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &putResp); err != nil {
		t.Fatalf("unmarshal PUT quests resp: %v", err)
	}
	if putResp.Version <= initialCfg.ConfigVersion || putResp.QuestCount != 1 {
		t.Fatalf("unexpected PUT quests resp: %+v (initial version=%d)", putResp, initialCfg.ConfigVersion)
	}

	// 5. GET runtime-config reflects bumped config_version
	req = httptest.NewRequest(http.MethodGet, "/internal/wydm/liveops/runtime-config", nil)
	rec = httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET runtime-config after update status=%d want 200", rec.Code)
	}
	var updatedCfg liveops.RuntimeConfig
	if err := json.Unmarshal(rec.Body.Bytes(), &updatedCfg); err != nil {
		t.Fatalf("unmarshal updated runtime-config: %v", err)
	}
	if updatedCfg.ConfigVersion != putResp.Version {
		t.Fatalf("runtime-config version=%d want %d", updatedCfg.ConfigVersion, putResp.Version)
	}
}

func TestInternalMailLifecycleAndClaimStatusCodes(t *testing.T) {
	mux, st, _, _ := newTestHTTPMux(t, liveops.HTTPConfig{AdminToken: "gm-token"})
	st.characters[1001] = fakeCharacter{
		id:        1001,
		accountID: 501,
		serverID:  0,
		name:      "HeroOne",
		level:     100,
		createdAt: time.Now().UTC().Add(-24 * time.Hour),
	}

	// 1. Admin sends character mail with item attachment
	sendBody := `{"idempotency_key":"mail-http-1","server_id":0,"scope":"character","target_character_id":1001,"title":"Gift","body":"Enjoy!","attachments":{"exp":1000,"gold":5000,"item_id":413,"item_qty":2}}`
	req := httptest.NewRequest(http.MethodPost, "/v1/admin/liveops/mail", strings.NewReader(sendBody))
	req.Header.Set("Authorization", "Bearer gm-token")
	rec := httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	if rec.Code != http.StatusCreated {
		t.Fatalf("POST admin mail status=%d want 201 body=%s", rec.Code, rec.Body.String())
	}
	var createdMail store.LiveOpsMail
	if err := json.Unmarshal(rec.Body.Bytes(), &createdMail); err != nil {
		t.Fatalf("unmarshal created mail: %v", err)
	}

	// 2. GET /internal/wydm/liveops/mail/1001
	req = httptest.NewRequest(http.MethodGet, "/internal/wydm/liveops/mail/1001", nil)
	rec = httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET mail list status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
	var listResp struct {
		CharacterID int64 `json:"character_id"`
		UnreadCount int   `json:"unread_count"`
		Mails       []struct {
			MailID        int64  `json:"mail_id"`
			Title         string `json:"title"`
			HasAttachment bool   `json:"has_attachment"`
			RewardExp     uint32 `json:"reward_exp"`
			RewardGold    uint32 `json:"reward_gold"`
			RewardItemID  uint16 `json:"reward_item_id"`
			RewardItemQty uint16 `json:"reward_item_qty"`
		} `json:"mails"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &listResp); err != nil {
		t.Fatalf("unmarshal mail list: %v", err)
	}
	if listResp.CharacterID != 1001 || listResp.UnreadCount != 1 || len(listResp.Mails) != 1 {
		t.Fatalf("unexpected mail list: %+v", listResp)
	}
	if listResp.Mails[0].RewardItemID != 413 || listResp.Mails[0].RewardItemQty != 2 {
		t.Fatalf("unexpected mail rewards: %+v", listResp.Mails[0])
	}

	// 3. POST claim with free_carry_slots=0 -> 422 INVENTORY_FULL
	claimFull, _ := json.Marshal(map[string]any{"mail_id": createdMail.ID, "free_carry_slots": 0})
	req = httptest.NewRequest(http.MethodPost, "/internal/wydm/liveops/mail/1001/claim", bytes.NewReader(claimFull))
	rec = httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	if rec.Code != http.StatusUnprocessableEntity {
		t.Fatalf("claim with 0 slots status=%d want 422 body=%s", rec.Code, rec.Body.String())
	}
	if !strings.Contains(rec.Body.String(), `"INVENTORY_FULL"`) {
		t.Fatalf("expected INVENTORY_FULL in body=%s", rec.Body.String())
	}

	// 4. POST claim with free_carry_slots=2 -> 200 OK
	claimOK, _ := json.Marshal(map[string]any{"mail_id": createdMail.ID, "free_carry_slots": 2})
	req = httptest.NewRequest(http.MethodPost, "/internal/wydm/liveops/mail/1001/claim", bytes.NewReader(claimOK))
	rec = httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("first claim status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
	var claimResp struct {
		OK             bool   `json:"ok"`
		MailID         int64  `json:"mail_id"`
		CharacterID    int64  `json:"character_id"`
		AlreadyClaimed bool   `json:"already_claimed"`
		RewardExp      uint32 `json:"reward_exp"`
		RewardGold     uint32 `json:"reward_gold"`
		RewardItemID   uint16 `json:"reward_item_id"`
		RewardItemQty  uint16 `json:"reward_item_qty"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &claimResp); err != nil {
		t.Fatalf("unmarshal claim resp: %v", err)
	}
	if !claimResp.OK || claimResp.AlreadyClaimed || claimResp.RewardExp != 1000 || claimResp.RewardGold != 5000 || claimResp.RewardItemID != 413 || claimResp.RewardItemQty != 2 {
		t.Fatalf("unexpected first claim resp: %+v", claimResp)
	}

	// 5. Replay claim -> 409 ALREADY_CLAIMED with zero rewards
	req = httptest.NewRequest(http.MethodPost, "/internal/wydm/liveops/mail/1001/claim", bytes.NewReader(claimOK))
	rec = httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	if rec.Code != http.StatusConflict {
		t.Fatalf("replay claim status=%d want 409 body=%s", rec.Code, rec.Body.String())
	}
	var replayResp struct {
		OK             bool   `json:"ok"`
		AlreadyClaimed bool   `json:"already_claimed"`
		ErrorCode      string `json:"error_code"`
		RewardExp      uint32 `json:"reward_exp"`
		RewardGold     uint32 `json:"reward_gold"`
		RewardItemID   uint16 `json:"reward_item_id"`
		RewardItemQty  uint16 `json:"reward_item_qty"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &replayResp); err != nil {
		t.Fatalf("unmarshal replay resp: %v", err)
	}
	if replayResp.OK || !replayResp.AlreadyClaimed || replayResp.ErrorCode != "ALREADY_CLAIMED" ||
		replayResp.RewardExp != 0 || replayResp.RewardGold != 0 || replayResp.RewardItemID != 0 || replayResp.RewardItemQty != 0 {
		t.Fatalf("unexpected replay claim resp: %+v", replayResp)
	}

	// 6. POST read & delete
	mailIDBody, _ := json.Marshal(map[string]any{"mail_id": createdMail.ID})
	req = httptest.NewRequest(http.MethodPost, "/internal/wydm/liveops/mail/1001/read", bytes.NewReader(mailIDBody))
	rec = httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("POST read status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
	req = httptest.NewRequest(http.MethodPost, "/internal/wydm/liveops/mail/1001/delete", bytes.NewReader(mailIDBody))
	rec = httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("POST delete status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
}

func TestPublicLiveOpsEndpointsAndRateLimit(t *testing.T) {
	mux, st, _, _ := newTestHTTPMux(t, liveops.HTTPConfig{
		AdminToken:       "gm-token",
		PublicRatePerSec: 0.001,
		PublicBurst:      2,
	})
	st.characters[2001] = fakeCharacter{
		id:        2001,
		accountID: 701,
		serverID:  0,
		name:      "TopMage",
		level:     355,
		exp:       999999,
	}

	// Request 1: feed -> 200
	req := httptest.NewRequest(http.MethodGet, "/v1/liveops/public/feed", nil)
	req.RemoteAddr = "198.51.100.20:12345"
	rec := httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET public feed status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}

	// Request 2: rankings -> 200
	req = httptest.NewRequest(http.MethodGet, "/v1/liveops/public/rankings?category=level", nil)
	req.RemoteAddr = "198.51.100.20:12345"
	rec = httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET public rankings status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
	if !strings.Contains(rec.Body.String(), "TopMage") {
		t.Fatalf("expected TopMage in rankings body=%s", rec.Body.String())
	}

	// Request 3 from same IP exceeds burst=2 -> 429
	req = httptest.NewRequest(http.MethodGet, "/v1/liveops/public/feed", nil)
	req.RemoteAddr = "198.51.100.20:12345"
	rec = httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	if rec.Code != http.StatusTooManyRequests {
		t.Fatalf("3rd request status=%d want 429 body=%s", rec.Code, rec.Body.String())
	}
	if rec.Header().Get("Retry-After") == "" {
		t.Fatalf("expected Retry-After header on 429")
	}

	// Different IP still succeeds
	req = httptest.NewRequest(http.MethodGet, "/v1/liveops/public/feed", nil)
	req.RemoteAddr = "198.51.100.21:12345"
	rec = httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("different IP status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
}

func TestAdminSettlementHTTPIdempotency(t *testing.T) {
	mux, st, _, _ := newTestHTTPMux(t, liveops.HTTPConfig{AdminToken: "gm-token"})
	st.characters[3001] = fakeCharacter{
		id:        3001,
		accountID: 801,
		serverID:  0,
		name:      "SiegeHero",
		level:     200,
		guildID:   7,
	}

	body := `{"settlement_key":"siege-http-1","server_id":0,"season_id":1,"winner_guild_id":7}`
	req := httptest.NewRequest(http.MethodPost, "/v1/admin/liveops/settlements/guild_siege", strings.NewReader(body))
	req.Header.Set("Authorization", "Bearer gm-token")
	rec := httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	if rec.Code != http.StatusCreated {
		t.Fatalf("first settlement status=%d want 201 body=%s", rec.Code, rec.Body.String())
	}

	// Duplicate settlement -> 409
	req = httptest.NewRequest(http.MethodPost, "/v1/admin/liveops/settlements/guild_siege", strings.NewReader(body))
	req.Header.Set("Authorization", "Bearer gm-token")
	rec = httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	if rec.Code != http.StatusConflict {
		t.Fatalf("duplicate settlement status=%d want 409 body=%s", rec.Code, rec.Body.String())
	}

	// Unknown settlement type -> 400
	req = httptest.NewRequest(http.MethodPost, "/v1/admin/liveops/settlements/unknown_type", strings.NewReader(body))
	req.Header.Set("Authorization", "Bearer gm-token")
	rec = httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	if rec.Code != http.StatusBadRequest {
		t.Fatalf("unknown settlement type status=%d want 400 body=%s", rec.Code, rec.Body.String())
	}

	// GET settlements lists the record
	req = httptest.NewRequest(http.MethodGet, "/v1/admin/liveops/settlements", nil)
	req.Header.Set("Authorization", "Bearer gm-token")
	rec = httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK || !strings.Contains(rec.Body.String(), "siege-http-1") {
		t.Fatalf("GET settlements status=%d body=%s", rec.Code, rec.Body.String())
	}
}

func TestAdminAnnouncementsEventsCRUDAndNotFoundMailClaim(t *testing.T) {
	mux, _, _, _ := newTestHTTPMux(t, liveops.HTTPConfig{AdminToken: "gm-token"})

	// Create, update, delete event
	evBody := `{"server_id":0,"event_key":"weekend_exp","title":"2x EXP","description":"Weekend boost","event_type":"double_exp","active":true,"config_json":{"exp_multiplier":2.0}}`
	req := httptest.NewRequest(http.MethodPost, "/v1/admin/liveops/events", strings.NewReader(evBody))
	req.Header.Set("Authorization", "Bearer gm-token")
	rec := httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	if rec.Code != http.StatusCreated {
		t.Fatalf("POST event status=%d want 201 body=%s", rec.Code, rec.Body.String())
	}
	var createdEv store.LiveOpsEvent
	if err := json.Unmarshal(rec.Body.Bytes(), &createdEv); err != nil {
		t.Fatalf("unmarshal event: %v", err)
	}

	updBody := `{"server_id":0,"event_key":"weekend_exp","title":"3x EXP","description":"Updated","event_type":"double_exp","active":true,"config_json":{"exp_multiplier":3.0}}`
	req = httptest.NewRequest(http.MethodPut, "/v1/admin/liveops/events/1", strings.NewReader(updBody))
	req.Header.Set("Authorization", "Bearer gm-token")
	rec = httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK || !strings.Contains(rec.Body.String(), "3x EXP") {
		t.Fatalf("PUT event status=%d body=%s", rec.Code, rec.Body.String())
	}

	req = httptest.NewRequest(http.MethodDelete, "/v1/admin/liveops/events/1", nil)
	req.Header.Set("Authorization", "Bearer gm-token")
	rec = httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("DELETE event status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}

	// Claim nonexistent mail -> 404 NOT_FOUND
	req = httptest.NewRequest(http.MethodPost, "/internal/wydm/liveops/mail/9999/claim", strings.NewReader(`{"mail_id":999,"free_carry_slots":4}`))
	rec = httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	if rec.Code != http.StatusNotFound || !strings.Contains(rec.Body.String(), `"NOT_FOUND"`) {
		t.Fatalf("claim missing mail status=%d want 404 body=%s", rec.Code, rec.Body.String())
	}

	// Invalid public rankings category -> 400
	req = httptest.NewRequest(http.MethodGet, "/v1/liveops/public/rankings?category=invalid", nil)
	req.RemoteAddr = "198.51.100.30:12345"
	rec = httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	if rec.Code != http.StatusBadRequest {
		t.Fatalf("invalid rankings category status=%d want 400 body=%s", rec.Code, rec.Body.String())
	}
}

func TestActiveSeasonSnakeCaseJSONInRuntimeAndFeed(t *testing.T) {
	mux, st, _, _ := newTestHTTPMux(t, liveops.HTTPConfig{AdminToken: "gm-token"})
	st.activeSeason = &store.SeasonConfig{
		SeasonID: 2,
		Name:     "S2 炽焰重燃",
		Active:   true,
		Config:   map[string]any{"points_per_tier": 1200, "max_tier": 30},
	}

	for _, path := range []string{"/internal/wydm/liveops/runtime-config", "/v1/liveops/public/feed"} {
		req := httptest.NewRequest(http.MethodGet, path, nil)
		req.RemoteAddr = "198.51.100.31:12345"
		rec := httptest.NewRecorder()
		mux.ServeHTTP(rec, req)
		if rec.Code != http.StatusOK {
			t.Fatalf("GET %s status=%d want 200 body=%s", path, rec.Code, rec.Body.String())
		}
		var raw map[string]any
		if err := json.Unmarshal(rec.Body.Bytes(), &raw); err != nil {
			t.Fatalf("unmarshal %s: %v", path, err)
		}
		season, ok := raw["active_season"].(map[string]any)
		if !ok {
			t.Fatalf("GET %s missing active_season object: %s", path, rec.Body.String())
		}
		if season["season_id"] != float64(2) || season["name"] != "S2 炽焰重燃" {
			t.Fatalf("GET %s expected snake_case season_id/name, got %+v", path, season)
		}
		cfgMap, ok := season["config_json"].(map[string]any)
		if !ok || cfgMap["points_per_tier"] != float64(1200) || cfgMap["max_tier"] != float64(30) {
			t.Fatalf("GET %s expected snake_case config_json, got %+v", path, season)
		}
	}
}

