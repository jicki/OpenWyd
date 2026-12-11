package dbsrv_test

import (
	"bytes"
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"

	"openwyd/server-go/internal/dbsrv"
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
