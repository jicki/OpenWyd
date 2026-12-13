package dbsrv_test

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"net"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
	"time"

	"openwyd/server-go/internal/dbsrv"
	"openwyd/server-go/internal/protocol"
	"openwyd/server-go/internal/store"
)

const testAdminToken = "super-secret-gm-token-2026"

func newAdminTestHandler(srv *dbsrv.Server, st dbsrv.Store, token string, extraAdminOpts ...dbsrv.AdminOption) http.Handler {
	opts := make([]dbsrv.AdminOption, 0, len(extraAdminOpts)+1)
	if token != "" {
		opts = append(opts, dbsrv.WithAdminToken(token))
	}
	opts = append(opts, extraAdminOpts...)
	return dbsrv.NewSidecarHandlerWithConfig(srv, st, dbsrv.SidecarConfig{
		AdminOptions: opts,
	})
}

func TestAdminHTTPDisabledWhenTokenUnset403(t *testing.T) {
	st := newMemStore()
	st.seedAccount("HERO01", "secret12")
	srv := dbsrv.NewServer(st, dbsrv.Config{})
	handler := dbsrv.NewSidecarHandler(srv, st)

	endpoints := []struct {
		method string
		path   string
		body   string
	}{
		{http.MethodGet, "/v1/admin/summary", ""},
		{http.MethodPost, "/v1/admin/accounts/HERO01/ban", `{"reason":"test"}`},
		{http.MethodPost, "/v1/admin/accounts/HERO01/unban", `{}`},
		{http.MethodGet, "/v1/admin/audit/items?character_id=1&limit=10", ""},
		{http.MethodGet, "/v1/admin/audit/admin?limit=10", ""},
		{http.MethodPut, "/v1/admin/seasons/active", `{"season_id":2,"name":"S2","points_per_tier":100,"max_tier":60}`},
		{http.MethodGet, "/v1/admin/unknown-route", ""},
	}

	for _, ep := range endpoints {
		for _, authHeader := range []string{"", "Bearer " + testAdminToken} {
			req := httptest.NewRequest(ep.method, ep.path, strings.NewReader(ep.body))
			if authHeader != "" {
				req.Header.Set("Authorization", authHeader)
			}
			rec := httptest.NewRecorder()
			handler.ServeHTTP(rec, req)
			if rec.Code != http.StatusForbidden {
				t.Fatalf("%s %s (auth=%q): status=%d want 403 body=%s",
					ep.method, ep.path, authHeader, rec.Code, rec.Body.String())
			}
		}
	}
}

func TestAdminHTTPAuthRejectsMissingMalformedAndWrongToken401(t *testing.T) {
	st := newMemStore()
	srv := dbsrv.NewServer(st, dbsrv.Config{})
	handler := newAdminTestHandler(srv, st, testAdminToken)

	badHeaders := []string{
		"",
		"Basic dXNlcjpwYXNz",
		"Bearer",
		"Bearer ",
		"bearer " + testAdminToken,
		"Token " + testAdminToken,
		"Bearer wrong-token",
		"Bearer " + testAdminToken + "x",
		"Bearer " + testAdminToken[:len(testAdminToken)-1],
	}

	for _, hdr := range badHeaders {
		req := httptest.NewRequest(http.MethodGet, "/v1/admin/summary", nil)
		if hdr != "" {
			req.Header.Set("Authorization", hdr)
		}
		rec := httptest.NewRecorder()
		handler.ServeHTTP(rec, req)
		if rec.Code != http.StatusUnauthorized {
			t.Fatalf("GET /v1/admin/summary auth=%q status=%d want 401 body=%s", hdr, rec.Code, rec.Body.String())
		}
		if rec.Header().Get("WWW-Authenticate") == "" {
			t.Fatalf("GET /v1/admin/summary auth=%q missing WWW-Authenticate header", hdr)
		}
	}

	// Valid bearer token succeeds.
	req := httptest.NewRequest(http.MethodGet, "/v1/admin/summary", nil)
	req.Header.Set("Authorization", "Bearer "+testAdminToken)
	rec := httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET /v1/admin/summary valid token status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
}

func TestAdminHTTPSummaryCountsOnlineSessionsAndDBHealth(t *testing.T) {
	st := newMemStore()
	st.seedAccount("HERO01", "pass01")
	st.seedAccount("HERO02", "pass02")

	ctx := context.Background()
	acc1, err := st.LoadAccountSnapshot(ctx, "HERO01")
	if err != nil {
		t.Fatalf("LoadAccountSnapshot(HERO01): %v", err)
	}
	acc1.Char[0].MobName = "KnightOne"
	acc1.Char[1].MobName = "MageOne"
	if err := st.SaveAccountSnapshot(ctx, acc1); err != nil {
		t.Fatalf("SaveAccountSnapshot(HERO01): %v", err)
	}

	acc2, err := st.LoadAccountSnapshot(ctx, "HERO02")
	if err != nil {
		t.Fatalf("LoadAccountSnapshot(HERO02): %v", err)
	}
	acc2.Char[0].MobName = "BeastTwo"
	if err := st.SaveAccountSnapshot(ctx, acc2); err != nil {
		t.Fatalf("SaveAccountSnapshot(HERO02): %v", err)
	}

	var healthy = true
	addr, srv := startTestDBServer(t, st, dbsrv.Config{
		HealthCheck: func(_ context.Context) error {
			if !healthy {
				return errors.New("db ping timeout")
			}
			return nil
		},
	})
	handler := newAdminTestHandler(srv, st, testAdminToken)

	// Log in HERO01 over CPSock so active session count becomes 1.
	conn, err := net.DialTimeout("tcp", addr, 2*time.Second)
	if err != nil {
		t.Fatalf("net.Dial: %v", err)
	}
	defer conn.Close()
	if err := protocol.WriteInitCode(conn); err != nil {
		t.Fatalf("WriteInitCode: %v", err)
	}
	sr := protocol.NewInitializedStreamReader()
	_ = readPacketOfType(t, conn, sr, protocol.OpDBSetIndex)

	loginRaw, err := protocol.EncodeAccountLogin(protocol.AccountLoginPacket{
		Header:          protocol.Header{Type: protocol.OpDBAccountLogin, ID: 5},
		AccountName:     "HERO01",
		AccountPassword: "pass01",
	})
	if err != nil {
		t.Fatalf("EncodeAccountLogin: %v", err)
	}
	sendCPSockPacket(t, conn, loginRaw, 0x10)
	_ = readPacketOfType(t, conn, sr, protocol.OpDBCNFAccountLogin)

	req := httptest.NewRequest(http.MethodGet, "/v1/admin/summary", nil)
	req.Header.Set("Authorization", "Bearer "+testAdminToken)
	rec := httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET /v1/admin/summary status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}

	var summary struct {
		OnlineSessions  int   `json:"online_sessions"`
		TotalAccounts   int64 `json:"total_accounts"`
		TotalCharacters int64 `json:"total_characters"`
		ActiveSeason    *struct {
			SeasonID int32          `json:"season_id"`
			Name     string         `json:"name"`
			Active   bool           `json:"active"`
			Default  bool           `json:"default"`
			Config   map[string]any `json:"config_json"`
		} `json:"active_season"`
		DBHealth string `json:"db_health"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &summary); err != nil {
		t.Fatalf("unmarshal summary: %v", err)
	}
	if summary.OnlineSessions != 1 {
		t.Fatalf("online_sessions=%d want 1", summary.OnlineSessions)
	}
	if summary.TotalAccounts != 2 {
		t.Fatalf("total_accounts=%d want 2", summary.TotalAccounts)
	}
	if summary.TotalCharacters != 3 {
		t.Fatalf("total_characters=%d want 3", summary.TotalCharacters)
	}
	if summary.ActiveSeason == nil || summary.ActiveSeason.SeasonID != 1 || !summary.ActiveSeason.Active {
		t.Fatalf("unexpected active_season: %+v", summary.ActiveSeason)
	}
	if summary.DBHealth != "ok" {
		t.Fatalf("db_health=%q want ok", summary.DBHealth)
	}

	// Custom online session callback + unhealthy DB healthcheck must return 200 degraded payload
	// with online_sessions preserved and DB fields zeroed/null.
	healthy = false
	customHandler := newAdminTestHandler(srv, st, testAdminToken, dbsrv.WithOnlineSessionCounter(func() int { return 42 }))
	req = httptest.NewRequest(http.MethodGet, "/v1/admin/summary", nil)
	req.Header.Set("Authorization", "Bearer "+testAdminToken)
	rec = httptest.NewRecorder()
	customHandler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET /v1/admin/summary (unhealthy) status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
	summary = struct {
		OnlineSessions  int   `json:"online_sessions"`
		TotalAccounts   int64 `json:"total_accounts"`
		TotalCharacters int64 `json:"total_characters"`
		ActiveSeason    *struct {
			SeasonID int32          `json:"season_id"`
			Name     string         `json:"name"`
			Active   bool           `json:"active"`
			Default  bool           `json:"default"`
			Config   map[string]any `json:"config_json"`
		} `json:"active_season"`
		DBHealth string `json:"db_health"`
	}{}
	if err := json.Unmarshal(rec.Body.Bytes(), &summary); err != nil {
		t.Fatalf("unmarshal unhealthy summary: %v", err)
	}
	if summary.OnlineSessions != 42 || summary.DBHealth != "unhealthy" || summary.TotalAccounts != 0 || summary.TotalCharacters != 0 || summary.ActiveSeason != nil {
		t.Fatalf("expected degraded summary (online=42, unhealthy, zero counts, null active_season), got %+v", summary)
	}
}

type failingAdminSummaryStore struct {
	dbsrv.Store
	countsErr error
	seasonErr error
}

func (f *failingAdminSummaryStore) GetAdminSummaryCounts(ctx context.Context) (store.AdminSummaryCounts, error) {
	if f.countsErr != nil {
		return store.AdminSummaryCounts{}, f.countsErr
	}
	return f.Store.GetAdminSummaryCounts(ctx)
}

func (f *failingAdminSummaryStore) GetActiveSeasonConfig(ctx context.Context) (*store.SeasonConfig, error) {
	if f.seasonErr != nil {
		return nil, f.seasonErr
	}
	return f.Store.GetActiveSeasonConfig(ctx)
}

func TestAdminHTTPSummaryDegradesGracefullyWhenStoreQueriesFail(t *testing.T) {
	base := newMemStore()
	base.seedAccount("HERO01", "pass01")

	cases := []struct {
		name      string
		countsErr error
		seasonErr error
	}{
		{name: "summary counts query error", countsErr: errors.New("connection refused")},
		{name: "active season query error", seasonErr: errors.New("statement timeout")},
	}

	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			st := &failingAdminSummaryStore{
				Store:     base,
				countsErr: tc.countsErr,
				seasonErr: tc.seasonErr,
			}
			srv := dbsrv.NewServer(st, dbsrv.Config{})
			handler := newAdminTestHandler(srv, st, testAdminToken, dbsrv.WithOnlineSessionCounter(func() int { return 7 }))

			req := httptest.NewRequest(http.MethodGet, "/v1/admin/summary", nil)
			req.Header.Set("Authorization", "Bearer "+testAdminToken)
			rec := httptest.NewRecorder()
			handler.ServeHTTP(rec, req)

			if rec.Code != http.StatusOK {
				t.Fatalf("GET /v1/admin/summary status=%d want 200 body=%s", rec.Code, rec.Body.String())
			}
			var resp struct {
				OnlineSessions  int    `json:"online_sessions"`
				TotalAccounts   int64  `json:"total_accounts"`
				TotalCharacters int64  `json:"total_characters"`
				ActiveSeason    any    `json:"active_season"`
				DBHealth        string `json:"db_health"`
			}
			if err := json.Unmarshal(rec.Body.Bytes(), &resp); err != nil {
				t.Fatalf("unmarshal degraded summary: %v", err)
			}
			if resp.DBHealth != "unhealthy" || resp.OnlineSessions != 7 || resp.TotalAccounts != 0 || resp.TotalCharacters != 0 || resp.ActiveSeason != nil {
				t.Fatalf("unexpected degraded summary payload: %+v (body=%s)", resp, rec.Body.String())
			}
		})
	}
}

func TestAdminHTTPBanUnbanBlocksTCPLoginAndWritesAuditLog(t *testing.T) {
	st := newMemStore()
	st.seedAccount("BANTEST1", "pass1234")

	addr, srv := startTestDBServer(t, st, dbsrv.Config{})
	handler := newAdminTestHandler(srv, st, testAdminToken)

	// 1. Unknown account returns 404.
	req := httptest.NewRequest(http.MethodPost, "/v1/admin/accounts/NO_SUCH_ACC/ban", strings.NewReader(`{"reason":"test"}`))
	req.Header.Set("Authorization", "Bearer "+testAdminToken)
	rec := httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusNotFound {
		t.Fatalf("ban unknown account status=%d want 404 body=%s", rec.Code, rec.Body.String())
	}

	// 2. Ban BANTEST1 via GM API.
	req = httptest.NewRequest(http.MethodPost, "/v1/admin/accounts/bantest1/ban", strings.NewReader(`{"reason":"speedhack","actor":"gm_alice"}`))
	req.Header.Set("Authorization", "Bearer "+testAdminToken)
	req.Header.Set("Content-Type", "application/json")
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("POST ban status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
	var banResp struct {
		Status       string `json:"status"`
		Username     string `json:"username"`
		Banned       bool   `json:"banned"`
		IsBlocked    bool   `json:"is_blocked"`
		KickedOnline bool   `json:"kicked_online"`
		Reason       string `json:"reason"`
		Actor        string `json:"actor"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &banResp); err != nil {
		t.Fatalf("unmarshal ban response: %v", err)
	}
	if !banResp.Banned || !banResp.IsBlocked || banResp.KickedOnline || banResp.Reason != "speedhack" || banResp.Actor != "gm_alice" {
		t.Fatalf("unexpected ban response: %+v", banResp)
	}

	// 3. Stale gameplay SaveAccountSnapshot with IsBlocked=false must NOT revert an admin ban.
	staleSnap, err := st.LoadAccountSnapshot(context.Background(), "BANTEST1")
	if err != nil {
		t.Fatalf("LoadAccountSnapshot: %v", err)
	}
	staleSnap.IsBlocked = false
	if err := st.SaveAccountSnapshot(context.Background(), staleSnap); err != nil {
		t.Fatalf("SaveAccountSnapshot(stale): %v", err)
	}

	// 4. Connect over CPSock TCP and verify login is blocked with OpDBAccountLoginFailBlock.
	conn, err := net.DialTimeout("tcp", addr, 2*time.Second)
	if err != nil {
		t.Fatalf("net.Dial: %v", err)
	}
	defer conn.Close()
	if err := protocol.WriteInitCode(conn); err != nil {
		t.Fatalf("WriteInitCode: %v", err)
	}
	sr := protocol.NewInitializedStreamReader()
	_ = readPacketOfType(t, conn, sr, protocol.OpDBSetIndex)

	loginRaw, err := protocol.EncodeAccountLogin(protocol.AccountLoginPacket{
		Header:          protocol.Header{Type: protocol.OpDBAccountLogin, ID: 21},
		AccountName:     "BANTEST1",
		AccountPassword: "pass1234",
	})
	if err != nil {
		t.Fatalf("EncodeAccountLogin: %v", err)
	}
	sendCPSockPacket(t, conn, loginRaw, 0x20)
	_ = readPacketOfType(t, conn, sr, protocol.OpDBAccountLoginFailBlock)

	// 4. Unban BANTEST1 (with empty body, defaulting actor to "admin").
	req = httptest.NewRequest(http.MethodPost, "/v1/admin/accounts/BANTEST1/unban", nil)
	req.Header.Set("Authorization", "Bearer "+testAdminToken)
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("POST unban status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &banResp); err != nil {
		t.Fatalf("unmarshal unban response: %v", err)
	}
	if banResp.Banned || banResp.IsBlocked || banResp.Actor != "admin" {
		t.Fatalf("unexpected unban response: %+v", banResp)
	}

	// 5. Login succeeds after unban.
	loginRaw2, _ := protocol.EncodeAccountLogin(protocol.AccountLoginPacket{
		Header:          protocol.Header{Type: protocol.OpDBAccountLogin, ID: 22},
		AccountName:     "BANTEST1",
		AccountPassword: "pass1234",
	})
	sendCPSockPacket(t, conn, loginRaw2, 0x21)
	_ = readPacketOfType(t, conn, sr, protocol.OpDBCNFAccountLogin)

	// 6. Verify admin audit log recorded both ban and unban actions.
	req = httptest.NewRequest(http.MethodGet, "/v1/admin/audit/admin?limit=10", nil)
	req.Header.Set("Authorization", "Bearer "+testAdminToken)
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET /v1/admin/audit/admin status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
	var auditResp struct {
		Logs []struct {
			Actor  string         `json:"actor"`
			Action string         `json:"action"`
			Target string         `json:"target"`
			Reason string         `json:"reason"`
			Details map[string]any `json:"details"`
		} `json:"logs"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &auditResp); err != nil {
		t.Fatalf("unmarshal admin audit response: %v", err)
	}
	if len(auditResp.Logs) != 2 {
		t.Fatalf("expected 2 admin audit logs, got %d: %+v", len(auditResp.Logs), auditResp.Logs)
	}
	// Ordered newest first: unban then ban.
	if auditResp.Logs[0].Action != "account_unban" || auditResp.Logs[0].Actor != "admin" || auditResp.Logs[0].Target != "BANTEST1" {
		t.Fatalf("unexpected newest admin audit log: %+v", auditResp.Logs[0])
	}
	if auditResp.Logs[1].Action != "account_ban" || auditResp.Logs[1].Actor != "gm_alice" || auditResp.Logs[1].Reason != "speedhack" {
		t.Fatalf("unexpected ban admin audit log: %+v", auditResp.Logs[1])
	}
}

func TestAdminHTTPBanOnlineAccountSendsDBSavingQuit(t *testing.T) {
	st := newMemStore()
	st.seedAccount("ONLINEBAN1", "pass1234")
	st.seedAccount("OFFLINEBAN1", "pass5678")

	addr, srv := startTestDBServer(t, st, dbsrv.Config{})
	handler := newAdminTestHandler(srv, st, testAdminToken)

	// 1. Connect simulated TMSrv over real TCP CPSock and log in ONLINEBAN1 as client slot 17.
	conn, err := net.DialTimeout("tcp", addr, 2*time.Second)
	if err != nil {
		t.Fatalf("net.Dial: %v", err)
	}
	defer conn.Close()
	if err := protocol.WriteInitCode(conn); err != nil {
		t.Fatalf("WriteInitCode: %v", err)
	}
	sr := protocol.NewInitializedStreamReader()
	_ = readPacketOfType(t, conn, sr, protocol.OpDBSetIndex)

	const activeClientID uint16 = 17
	loginRaw, err := protocol.EncodeAccountLogin(protocol.AccountLoginPacket{
		Header:          protocol.Header{Type: protocol.OpDBAccountLogin, ID: activeClientID},
		AccountName:     "ONLINEBAN1",
		AccountPassword: "pass1234",
	})
	if err != nil {
		t.Fatalf("EncodeAccountLogin: %v", err)
	}
	sendCPSockPacket(t, conn, loginRaw, 0x30)
	_ = readPacketOfType(t, conn, sr, protocol.OpDBCNFAccountLogin)

	// 2. Ban the actively logged-in account (case-insensitive username in path).
	req := httptest.NewRequest(http.MethodPost, "/v1/admin/accounts/onlineban1/ban", strings.NewReader(`{"reason":"botting","actor":"gm_evict"}`))
	req.Header.Set("Authorization", "Bearer "+testAdminToken)
	req.Header.Set("Content-Type", "application/json")
	rec := httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("POST ban online account status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}

	var banResp struct {
		Status       string `json:"status"`
		Username     string `json:"username"`
		Banned       bool   `json:"banned"`
		IsBlocked    bool   `json:"is_blocked"`
		KickedOnline *bool  `json:"kicked_online"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &banResp); err != nil {
		t.Fatalf("unmarshal online ban response: %v", err)
	}
	if !banResp.Banned || !banResp.IsBlocked || banResp.KickedOnline == nil || !*banResp.KickedOnline {
		t.Fatalf("expected banned=true, is_blocked=true, kicked_online=true; got %s", rec.Body.String())
	}

	// 3. Active TMSrv socket must immediately receive OpDBSavingQuit with clientID=17, AccountName="ONLINEBAN1", Mode=1 (_NN_Disabled_Account).
	quitRaw := readPacketOfType(t, conn, sr, protocol.OpDBSavingQuit)
	quitPkt, err := protocol.DecodeDBSavingQuit(quitRaw)
	if err != nil {
		t.Fatalf("DecodeDBSavingQuit: %v", err)
	}
	if quitPkt.Header.ID != activeClientID || quitPkt.AccountName != "ONLINEBAN1" || quitPkt.Mode != 1 {
		t.Fatalf("unexpected OpDBSavingQuit payload: %+v (want ID=%d AccountName=ONLINEBAN1 Mode=1)", quitPkt, activeClientID)
	}

	// 4. Simulate TMSrv completing eviction via OpDBNoNeedSave, then verify subsequent login is blocked.
	sendCPSockPacket(t, conn, protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBNoNeedSave, ID: activeClientID}), 0x31)
	deadline := time.Now().Add(2 * time.Second)
	for time.Now().Before(deadline) && srv.ActiveSessionCount() != 0 {
		time.Sleep(5 * time.Millisecond)
	}
	if srv.ActiveSessionCount() != 0 {
		t.Fatalf("expected active session count 0 after eviction cleanup, got %d", srv.ActiveSessionCount())
	}

	reloginRaw, _ := protocol.EncodeAccountLogin(protocol.AccountLoginPacket{
		Header:          protocol.Header{Type: protocol.OpDBAccountLogin, ID: 18},
		AccountName:     "ONLINEBAN1",
		AccountPassword: "pass1234",
	})
	sendCPSockPacket(t, conn, reloginRaw, 0x32)
	_ = readPacketOfType(t, conn, sr, protocol.OpDBAccountLoginFailBlock)

	// 5. Ban an offline account: must return kicked_online: false and still block future logins.
	req = httptest.NewRequest(http.MethodPost, "/v1/admin/accounts/OFFLINEBAN1/ban", strings.NewReader(`{"reason":"chargeback","actor":"gm_evict"}`))
	req.Header.Set("Authorization", "Bearer "+testAdminToken)
	req.Header.Set("Content-Type", "application/json")
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("POST ban offline account status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}

	var offlineResp struct {
		Banned       bool  `json:"banned"`
		IsBlocked    bool  `json:"is_blocked"`
		KickedOnline *bool `json:"kicked_online"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &offlineResp); err != nil {
		t.Fatalf("unmarshal offline ban response: %v", err)
	}
	if !offlineResp.Banned || !offlineResp.IsBlocked || offlineResp.KickedOnline == nil || *offlineResp.KickedOnline {
		t.Fatalf("expected banned=true, is_blocked=true, kicked_online=false; got %s", rec.Body.String())
	}

	offlineLoginRaw, _ := protocol.EncodeAccountLogin(protocol.AccountLoginPacket{
		Header:          protocol.Header{Type: protocol.OpDBAccountLogin, ID: 19},
		AccountName:     "OFFLINEBAN1",
		AccountPassword: "pass5678",
	})
	sendCPSockPacket(t, conn, offlineLoginRaw, 0x33)
	_ = readPacketOfType(t, conn, sr, protocol.OpDBAccountLoginFailBlock)
}

func TestAdminHTTPAuditItemsFilterAndLimitBounds(t *testing.T) {
	st := newMemStore()
	srv := dbsrv.NewServer(st, dbsrv.Config{})
	handler := newAdminTestHandler(srv, st, testAdminToken)

	// 1. Empty result serializes as [] (never null).
	req := httptest.NewRequest(http.MethodGet, "/v1/admin/audit/items?character_id=999", nil)
	req.Header.Set("Authorization", "Bearer "+testAdminToken)
	rec := httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET empty audit items status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
	if !strings.Contains(rec.Body.String(), `"items":[]`) {
		t.Fatalf("expected empty items array [], got %s", rec.Body.String())
	}

	// 2. Invalid query params -> 400 Bad Request.
	for _, badURL := range []string{
		"/v1/admin/audit/items?character_id=abc",
		"/v1/admin/audit/items?character_id=0",
		"/v1/admin/audit/items?character_id=-1",
		"/v1/admin/audit/items?limit=abc",
		"/v1/admin/audit/items?limit=0",
		"/v1/admin/audit/items?limit=-5",
	} {
		req = httptest.NewRequest(http.MethodGet, badURL, nil)
		req.Header.Set("Authorization", "Bearer "+testAdminToken)
		rec = httptest.NewRecorder()
		handler.ServeHTTP(rec, req)
		if rec.Code != http.StatusBadRequest {
			t.Fatalf("GET %s status=%d want 400 body=%s", badURL, rec.Code, rec.Body.String())
		}
	}

	// 3. Record enhance-transfer events for character 101 and 202 (each writes item_audit_logs).
	for _, payload := range []string{
		`{"idempotency_key":"audit-c101-1","character_id":101,"source_enhance_level":10,"target_enhance_level":11,"pity_counter":1,"status":"completed"}`,
		`{"idempotency_key":"audit-c202-1","character_id":202,"source_enhance_level":9,"target_enhance_level":10,"pity_counter":2,"status":"completed"}`,
		`{"idempotency_key":"audit-c101-2","character_id":101,"source_enhance_level":11,"target_enhance_level":12,"pity_counter":0,"status":"completed"}`,
	} {
		preq := httptest.NewRequest(http.MethodPost, "/v1/items/enhance-transfer", bytes.NewBufferString(payload))
		prec := httptest.NewRecorder()
		handler.ServeHTTP(prec, preq)
		if prec.Code != http.StatusCreated {
			t.Fatalf("POST enhance-transfer status=%d want 201 body=%s", prec.Code, prec.Body.String())
		}
	}

	// 4. Filter by character_id=101.
	req = httptest.NewRequest(http.MethodGet, "/v1/admin/audit/items?character_id=101&limit=10", nil)
	req.Header.Set("Authorization", "Bearer "+testAdminToken)
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET audit items char 101 status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
	var resp struct {
		CharacterID int64 `json:"character_id"`
		Limit       int   `json:"limit"`
		Items       []struct {
			EventID        string         `json:"event_id"`
			IdempotencyKey string         `json:"idempotency_key"`
			ActorID        int64          `json:"actor_id"`
			Action         string         `json:"action"`
			ItemSnapshot   map[string]any `json:"item_snapshot"`
		} `json:"items"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &resp); err != nil {
		t.Fatalf("unmarshal audit items: %v", err)
	}
	if resp.CharacterID != 101 || resp.Limit != 10 || len(resp.Items) != 2 {
		t.Fatalf("unexpected char 101 audit items response: %+v", resp)
	}
	for _, it := range resp.Items {
		if it.ActorID != 101 || it.Action != "enhance_transfer" || it.EventID == "" {
			t.Fatalf("unexpected item audit entry: %+v", it)
		}
	}

	// 5. Limit above 200 is capped at 200 and omitting character_id returns all entries.
	req = httptest.NewRequest(http.MethodGet, "/v1/admin/audit/items?limit=999", nil)
	req.Header.Set("Authorization", "Bearer "+testAdminToken)
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET audit items capped limit status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &resp); err != nil {
		t.Fatalf("unmarshal capped audit items: %v", err)
	}
	if resp.Limit != 200 || len(resp.Items) != 3 {
		t.Fatalf("expected limit=200 and 3 total items, got limit=%d len=%d", resp.Limit, len(resp.Items))
	}
}

func TestAdminHTTPPutActiveSeasonValidationAtomicSwitchAndAudit(t *testing.T) {
	st := newMemStore()
	srv := dbsrv.NewServer(st, dbsrv.Config{})
	handler := newAdminTestHandler(srv, st, testAdminToken)

	// 1. Validation failures -> 400 Bad Request.
	badPayloads := []string{
		`{`,
		`{"season_id":0,"name":"S0","points_per_tier":100,"max_tier":60}`,
		`{"season_id":-1,"name":"S-1","points_per_tier":100,"max_tier":60}`,
		`{"season_id":2,"name":"   ","points_per_tier":100,"max_tier":60}`,
		`{"season_id":2,"name":"S2","points_per_tier":0,"max_tier":60}`,
		`{"season_id":2,"name":"S2","points_per_tier":100,"max_tier":0}`,
		`{"season_id":2,"name":"S2","points_per_tier":100,"max_tier":61}`,
		`{"season_id":2,"name":"S2","points_per_tier":100,"max_tier":50,"starts_at":"2026-12-20T00:00:00Z","ends_at":"2026-12-10T00:00:00Z"}`,
	}
	for _, body := range badPayloads {
		req := httptest.NewRequest(http.MethodPut, "/v1/admin/seasons/active", strings.NewReader(body))
		req.Header.Set("Authorization", "Bearer "+testAdminToken)
		rec := httptest.NewRecorder()
		handler.ServeHTTP(rec, req)
		if rec.Code != http.StatusBadRequest {
			t.Fatalf("PUT invalid season %s: status=%d want 400 body=%s", body, rec.Code, rec.Body.String())
		}
	}

	// 2. Activate Season 2 with top-level points_per_tier / max_tier.
	s2Body := `{"season_id":2,"name":"Season 2: Eclipse","points_per_tier":150,"max_tier":50,"actor":"gm_bob","reason":"launch s2"}`
	req := httptest.NewRequest(http.MethodPut, "/v1/admin/seasons/active", strings.NewReader(s2Body))
	req.Header.Set("Authorization", "Bearer "+testAdminToken)
	rec := httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("PUT season 2 status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}

	// Verify GET /v1/seasons/active reflects Season 2.
	req = httptest.NewRequest(http.MethodGet, "/v1/seasons/active", nil)
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET /v1/seasons/active status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
	var activeCfg struct {
		SeasonID int32          `json:"season_id"`
		Name     string         `json:"name"`
		Active   bool           `json:"active"`
		Config   map[string]any `json:"config_json"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &activeCfg); err != nil {
		t.Fatalf("unmarshal active season: %v", err)
	}
	if activeCfg.SeasonID != 2 || activeCfg.Name != "Season 2: Eclipse" || !activeCfg.Active {
		t.Fatalf("unexpected active season after S2 switch: %+v", activeCfg)
	}
	if int(activeCfg.Config["points_per_tier"].(float64)) != 150 || int(activeCfg.Config["max_tier"].(float64)) != 50 {
		t.Fatalf("unexpected S2 config_json: %+v", activeCfg.Config)
	}

	// 3. Switch to Season 3 using config_json object and confirm Season 2 is deactivated.
	s3Body := `{"season_id":3,"name":"Season 3: Dawn","config_json":{"points_per_tier":200,"max_tier":60},"actor":"gm_carol"}`
	req = httptest.NewRequest(http.MethodPut, "/v1/admin/seasons/active", strings.NewReader(s3Body))
	req.Header.Set("Authorization", "Bearer "+testAdminToken)
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("PUT season 3 status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}

	req = httptest.NewRequest(http.MethodGet, "/v1/seasons/active", nil)
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if err := json.Unmarshal(rec.Body.Bytes(), &activeCfg); err != nil {
		t.Fatalf("unmarshal S3 active season: %v", err)
	}
	if activeCfg.SeasonID != 3 || activeCfg.Name != "Season 3: Dawn" {
		t.Fatalf("expected active season 3, got %+v", activeCfg)
	}

	// Verify both season switches were recorded in admin_audit_logs.
	req = httptest.NewRequest(http.MethodGet, "/v1/admin/audit/admin?limit=10", nil)
	req.Header.Set("Authorization", "Bearer "+testAdminToken)
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET /v1/admin/audit/admin status=%d want 200 body=%s", rec.Code, rec.Body.String())
	}
	var auditResp struct {
		Logs []struct {
			Actor  string `json:"actor"`
			Action string `json:"action"`
			Target string `json:"target"`
			Reason string `json:"reason"`
		} `json:"logs"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &auditResp); err != nil {
		t.Fatalf("unmarshal admin audit logs: %v", err)
	}
	if len(auditResp.Logs) != 2 {
		t.Fatalf("expected 2 season_activate audit entries, got %d: %+v", len(auditResp.Logs), auditResp.Logs)
	}
	if auditResp.Logs[0].Action != "season_activate" || auditResp.Logs[0].Target != "3" || auditResp.Logs[0].Actor != "gm_carol" {
		t.Fatalf("unexpected newest season audit log: %+v", auditResp.Logs[0])
	}
	if auditResp.Logs[1].Action != "season_activate" || auditResp.Logs[1].Target != "2" || auditResp.Logs[1].Actor != "gm_bob" || auditResp.Logs[1].Reason != "launch s2" {
		t.Fatalf("unexpected S2 season audit log: %+v", auditResp.Logs[1])
	}
}

func TestAdminHTTPWithOnSeasonUpdatedCallback(t *testing.T) {
	st := newMemStore()
	srv := dbsrv.NewServer(st, dbsrv.Config{})
	called := 0
	handler := newAdminTestHandler(srv, st, testAdminToken, dbsrv.WithOnSeasonUpdated(func() {
		called++
	}))

	// Invalid payload must NOT invoke callback.
	req := httptest.NewRequest(http.MethodPut, "/v1/admin/seasons/active", strings.NewReader(`{"season_id":0,"name":"Bad"}`))
	req.Header.Set("Authorization", "Bearer "+testAdminToken)
	rec := httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusBadRequest {
		t.Fatalf("expected 400 on invalid season, got %d", rec.Code)
	}
	if called != 0 {
		t.Fatalf("expected callback not called on 400, got %d", called)
	}

	// Valid season switch invokes callback once.
	req = httptest.NewRequest(http.MethodPut, "/v1/admin/seasons/active", strings.NewReader(`{"season_id":4,"name":"Season 4","points_per_tier":120,"max_tier":50}`))
	req.Header.Set("Authorization", "Bearer "+testAdminToken)
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("PUT valid season status=%d body=%s", rec.Code, rec.Body.String())
	}
	if called != 1 {
		t.Fatalf("expected onSeasonUpdated called once, got %d", called)
	}
}
