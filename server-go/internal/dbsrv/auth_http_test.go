package dbsrv_test

import (
	"context"
	"encoding/binary"
	"encoding/json"
	"net"
	"net/http"
	"net/http/httptest"
	"strings"
	"sync"
	"sync/atomic"
	"testing"
	"time"

	"openwyd/server-go/internal/dbsrv"
	"openwyd/server-go/internal/protocol"
	"openwyd/server-go/internal/store"
)

func TestAuthHTTPRegisterSuccessAndDuplicate409(t *testing.T) {
	st := newMemStore()
	srv := dbsrv.NewServer(st, dbsrv.Config{})
	handler := dbsrv.NewSidecarHandler(srv, st)

	// 1. Register a valid account (11-byte password compatible with 7.69 TCP login)
	// with optional 6-digit numeric password -> 201 Created.
	body := `{"username":"Hero_01","password":"StrongP@123","numeric_password":"123456"}`
	req := httptest.NewRequest(http.MethodPost, "/v1/auth/register", strings.NewReader(body))
	req.RemoteAddr = "203.0.113.10:50001"
	req.Header.Set("Content-Type", "application/json")
	rec := httptest.NewRecorder()
	handler.ServeHTTP(rec, req)

	if rec.Code != http.StatusCreated {
		t.Fatalf("POST /v1/auth/register status=%d want 201 body=%s", rec.Code, rec.Body.String())
	}

	var resp struct {
		Status    string `json:"status"`
		AccountID int64  `json:"account_id"`
		Username  string `json:"username"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &resp); err != nil {
		t.Fatalf("unmarshal register response: %v", err)
	}
	if resp.Status != "created" || resp.AccountID <= 0 || resp.Username != "Hero_01" {
		t.Fatalf("unexpected register response: %+v", resp)
	}
	if strings.Contains(rec.Body.String(), "StrongP@123") || strings.Contains(rec.Body.String(), "$argon2id$") {
		t.Fatalf("register response must not leak password or hash: %s", rec.Body.String())
	}

	// Verify stored account uses Argon2id hash for password and numeric password.
	acc, err := st.GetAccountByUsername(context.Background(), "Hero_01")
	if err != nil {
		t.Fatalf("GetAccountByUsername: %v", err)
	}
	if !store.IsArgon2idHash(acc.PasswordHash) {
		t.Fatalf("expected Argon2id password_hash, got %q", acc.PasswordHash)
	}
	if acc.PasswordIsLegacy {
		t.Fatalf("expected password_is_legacy=false for newly registered account")
	}
	if !store.IsArgon2idHash(acc.NumericTokenHash) {
		t.Fatalf("expected Argon2id numeric_token_hash, got %q", acc.NumericTokenHash)
	}
	ok, err := store.VerifyPasswordArgon2id(acc.NumericTokenHash, "123456")
	if err != nil || !ok {
		t.Fatalf("VerifyPasswordArgon2id(numeric) = (%v, %v), want (true, nil)", ok, err)
	}

	// Verify account can authenticate with registered password and rejects wrong password.
	ok, err = st.VerifyAndUpgradePassword(context.Background(), "HERO_01", "StrongP@123")
	if err != nil || !ok {
		t.Fatalf("VerifyAndUpgradePassword(correct) = (%v, %v), want (true, nil)", ok, err)
	}
	ok, err = st.VerifyAndUpgradePassword(context.Background(), "HERO_01", "WrongP@9999")
	if err != nil || ok {
		t.Fatalf("VerifyAndUpgradePassword(wrong) = (%v, %v), want (false, nil)", ok, err)
	}

	// 2. Duplicate registration (case-insensitive) -> 409 Conflict.
	dupBody := `{"username":"hero_01","password":"OtherP@1234"}`
	req = httptest.NewRequest(http.MethodPost, "/v1/auth/register", strings.NewReader(dupBody))
	req.RemoteAddr = "203.0.113.11:50002"
	req.Header.Set("Content-Type", "application/json")
	rec = httptest.NewRecorder()
	handler.ServeHTTP(rec, req)

	if rec.Code != http.StatusConflict {
		t.Fatalf("duplicate POST /v1/auth/register status=%d want 409 body=%s", rec.Code, rec.Body.String())
	}
}

func TestAuthHTTPRegisterValidation400(t *testing.T) {
	st := newMemStore()
	srv := dbsrv.NewServer(st, dbsrv.Config{})
	handler := dbsrv.NewSidecarHandlerWithAuthOptions(srv, st, dbsrv.WithAuthRateLimit(100, 100))

	cases := []struct {
		name string
		body string
	}{
		{name: "empty username", body: `{"username":"","password":"StrongP@123"}`},
		{name: "short username 3 chars", body: `{"username":"abc","password":"StrongP@123"}`},
		{name: "long username 13 chars", body: `{"username":"abcdefghijklm","password":"StrongP@123"}`},
		{name: "username with dash", body: `{"username":"hero-01","password":"StrongP@123"}`},
		{name: "username with space", body: `{"username":"hero 01","password":"StrongP@123"}`},
		{name: "reserved windows name", body: `{"username":"COM1","password":"StrongP@123"}`},
		{name: "short password 7 chars", body: `{"username":"ValidUser","password":"1234567"}`},
		{name: "whitespace password", body: `{"username":"ValidUser","password":"        "}`},
		{name: "too long password 12 chars (exceeds 7.69 wire limit)", body: `{"username":"ValidUser","password":"TwelveChars1"}`},
		{name: "multibyte UTF-8 password under 8 runes", body: `{"username":"ValidUser","password":"密码1234"}`},
		{name: "invalid numeric_password too short", body: `{"username":"ValidUser","password":"StrongP@123","numeric_password":"123"}`},
		{name: "invalid numeric_password non-digits", body: `{"username":"ValidUser","password":"StrongP@123","numeric_password":"12ab56"}`},
		{name: "malformed json", body: `{"username":`},
	}

	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			req := httptest.NewRequest(http.MethodPost, "/v1/auth/register", strings.NewReader(tc.body))
			req.RemoteAddr = "203.0.113.20:51000"
			req.Header.Set("Content-Type", "application/json")
			rec := httptest.NewRecorder()
			handler.ServeHTTP(rec, req)
			if rec.Code != http.StatusBadRequest {
				t.Fatalf("%s: status=%d want 400 body=%s", tc.name, rec.Code, rec.Body.String())
			}
		})
	}
}

func TestAuthHTTPChangePasswordFlowAndUniform401(t *testing.T) {
	st := newMemStore()
	srv := dbsrv.NewServer(st, dbsrv.Config{})
	handler := dbsrv.NewSidecarHandlerWithAuthOptions(srv, st, dbsrv.WithAuthRateLimit(100, 100))

	// Register initial account.
	regReq := httptest.NewRequest(http.MethodPost, "/v1/auth/register", strings.NewReader(`{"username":"Knight_99","password":"OldPass@123","numeric_password":"1111"}`))
	regReq.RemoteAddr = "203.0.113.30:52000"
	regRec := httptest.NewRecorder()
	handler.ServeHTTP(regRec, regReq)
	if regRec.Code != http.StatusCreated {
		t.Fatalf("register status=%d want 201 body=%s", regRec.Code, regRec.Body.String())
	}

	// Wrong old password -> 401 Unauthorized.
	wrongOldReq := httptest.NewRequest(http.MethodPost, "/v1/auth/change-password", strings.NewReader(`{"username":"Knight_99","old_password":"WrongOld@1","new_password":"NewPass@456"}`))
	wrongOldReq.RemoteAddr = "203.0.113.30:52001"
	wrongOldRec := httptest.NewRecorder()
	handler.ServeHTTP(wrongOldRec, wrongOldReq)
	if wrongOldRec.Code != http.StatusUnauthorized {
		t.Fatalf("wrong old password status=%d want 401 body=%s", wrongOldRec.Code, wrongOldRec.Body.String())
	}

	// Non-existent account -> identical 401 status and error body (no account enumeration).
	missingReq := httptest.NewRequest(http.MethodPost, "/v1/auth/change-password", strings.NewReader(`{"username":"Ghost_00","old_password":"OldPass@123","new_password":"NewPass@456"}`))
	missingReq.RemoteAddr = "203.0.113.30:52002"
	missingRec := httptest.NewRecorder()
	handler.ServeHTTP(missingRec, missingReq)
	if missingRec.Code != http.StatusUnauthorized {
		t.Fatalf("missing account status=%d want 401 body=%s", missingRec.Code, missingRec.Body.String())
	}
	if strings.TrimSpace(wrongOldRec.Body.String()) != strings.TrimSpace(missingRec.Body.String()) {
		t.Fatalf("401 responses differ (account enumeration leak): wrongOld=%q missing=%q", wrongOldRec.Body.String(), missingRec.Body.String())
	}

	// Weak new password (< 8) and overlong new password (12 chars) -> 400 Bad Request.
	for _, badNew := range []string{"short", "TwelveChars1"} {
		weakReq := httptest.NewRequest(http.MethodPost, "/v1/auth/change-password", strings.NewReader(`{"username":"Knight_99","old_password":"OldPass@123","new_password":"`+badNew+`"}`))
		weakReq.RemoteAddr = "203.0.113.30:52003"
		weakRec := httptest.NewRecorder()
		handler.ServeHTTP(weakRec, weakReq)
		if weakRec.Code != http.StatusBadRequest {
			t.Fatalf("bad new password %q status=%d want 400 body=%s", badNew, weakRec.Code, weakRec.Body.String())
		}
	}

	// Valid password + numeric password change -> 200 OK.
	changeReq := httptest.NewRequest(http.MethodPost, "/v1/auth/change-password", strings.NewReader(`{"username":"Knight_99","old_password":"OldPass@123","new_password":"NewPass@456","numeric_password":"654321"}`))
	changeReq.RemoteAddr = "203.0.113.30:52004"
	changeRec := httptest.NewRecorder()
	handler.ServeHTTP(changeRec, changeReq)
	if changeRec.Code != http.StatusOK {
		t.Fatalf("change-password status=%d want 200 body=%s", changeRec.Code, changeRec.Body.String())
	}

	// Old password must fail; new password must succeed.
	ok, err := st.VerifyAndUpgradePassword(context.Background(), "Knight_99", "OldPass@123")
	if err != nil || ok {
		t.Fatalf("old password must fail after change, got (%v, %v)", ok, err)
	}
	ok, err = st.VerifyAndUpgradePassword(context.Background(), "Knight_99", "NewPass@456")
	if err != nil || !ok {
		t.Fatalf("new password must succeed after change, got (%v, %v)", ok, err)
	}

	acc, err := st.GetAccountByUsername(context.Background(), "Knight_99")
	if err != nil {
		t.Fatalf("GetAccountByUsername: %v", err)
	}
	ok, err = store.VerifyPasswordArgon2id(acc.NumericTokenHash, "654321")
	if err != nil || !ok {
		t.Fatalf("updated numeric_password verification = (%v, %v), want (true, nil)", ok, err)
	}
}

func TestAuthHTTPStaleGameplaySaveDoesNotRevertNumericPassword(t *testing.T) {
	st := newMemStore()
	srv := dbsrv.NewServer(st, dbsrv.Config{})
	handler := dbsrv.NewSidecarHandlerWithAuthOptions(srv, st, dbsrv.WithAuthRateLimit(100, 100))

	// 1. Register account with initial numeric_password "111111".
	regReq := httptest.NewRequest(http.MethodPost, "/v1/auth/register", strings.NewReader(`{"username":"StaleUser1","password":"InitPass@1","numeric_password":"111111"}`))
	regReq.RemoteAddr = "203.0.113.40:53000"
	regRec := httptest.NewRecorder()
	handler.ServeHTTP(regRec, regReq)
	if regRec.Code != http.StatusCreated {
		t.Fatalf("register status=%d want 201 body=%s", regRec.Code, regRec.Body.String())
	}

	// 2. Simulate an active in-memory game session loading a snapshot BEFORE an HTTP password change.
	staleSnap, err := st.LoadAccountSnapshot(context.Background(), "StaleUser1")
	if err != nil {
		t.Fatalf("LoadAccountSnapshot: %v", err)
	}

	// 3. User updates password + numeric_password to "999999" via HTTP while game session still holds staleSnap.
	chgReq := httptest.NewRequest(http.MethodPost, "/v1/auth/change-password", strings.NewReader(`{"username":"StaleUser1","old_password":"InitPass@1","new_password":"NextPass@2","numeric_password":"999999"}`))
	chgReq.RemoteAddr = "203.0.113.40:53001"
	chgRec := httptest.NewRecorder()
	handler.ServeHTTP(chgRec, chgReq)
	if chgRec.Code != http.StatusOK {
		t.Fatalf("change-password status=%d want 200 body=%s", chgRec.Code, chgRec.Body.String())
	}

	// 4. Stale gameplay session flushes SaveAccountSnapshot (e.g. SaveMob / SavingQuit).
	staleSnap.Coin = 12345
	if err := st.SaveAccountSnapshot(context.Background(), staleSnap); err != nil {
		t.Fatalf("SaveAccountSnapshot(stale): %v", err)
	}

	// 5. Verify the HTTP-updated numeric_password "999999" was NOT reverted to "111111".
	acc, err := st.GetAccountByUsername(context.Background(), "StaleUser1")
	if err != nil {
		t.Fatalf("GetAccountByUsername: %v", err)
	}
	if !store.IsArgon2idHash(acc.NumericTokenHash) {
		t.Fatalf("expected Argon2id numeric_token_hash after stale save, got %q", acc.NumericTokenHash)
	}
	if ok, err := store.VerifyPasswordArgon2id(acc.NumericTokenHash, "999999"); err != nil || !ok {
		t.Fatalf("expected HTTP-updated numeric password 999999 to remain valid after stale save, got (%v, %v)", ok, err)
	}
	if ok, err := store.VerifyPasswordArgon2id(acc.NumericTokenHash, "111111"); err != nil || ok {
		t.Fatalf("expected old numeric password 111111 to remain invalid after stale save, got (%v, %v)", ok, err)
	}
}

func TestAuthHTTPRateLimit429AndProxySafety(t *testing.T) {
	st := newMemStore()
	srv := dbsrv.NewServer(st, dbsrv.Config{})
	handler := dbsrv.NewSidecarHandlerWithAuthOptions(
		srv,
		st,
		dbsrv.WithAuthRateLimit(0.01, 2), // burst of 2, very slow refill for deterministic test
		dbsrv.WithAuthMaxTrackedIPs(3),
	)

	// 2 requests from same IP succeed (consume burst), 3rd returns 429.
	for i := 0; i < 2; i++ {
		body := `{"username":"RateUser` + string(rune('A'+i)) + `","password":"StrongP@123"}`
		req := httptest.NewRequest(http.MethodPost, "/v1/auth/register", strings.NewReader(body))
		req.RemoteAddr = "198.51.100.5:40000"
		rec := httptest.NewRecorder()
		handler.ServeHTTP(rec, req)
		if rec.Code != http.StatusCreated {
			t.Fatalf("request %d status=%d want 201 body=%s", i, rec.Code, rec.Body.String())
		}
	}

	// 3rd request from same public IP trying to spoof X-Forwarded-For must STILL be rate-limited!
	spoofReq := httptest.NewRequest(http.MethodPost, "/v1/auth/register", strings.NewReader(`{"username":"RateUserC","password":"StrongP@123"}`))
	spoofReq.RemoteAddr = "198.51.100.5:40001"
	spoofReq.Header.Set("X-Forwarded-For", "198.51.100.99")
	spoofRec := httptest.NewRecorder()
	handler.ServeHTTP(spoofRec, spoofReq)
	if spoofRec.Code != http.StatusTooManyRequests {
		t.Fatalf("expected 429 on 3rd request (spoofed XFF ignored), got %d body=%s", spoofRec.Code, spoofRec.Body.String())
	}
	if spoofRec.Header().Get("Retry-After") == "" {
		t.Fatalf("expected Retry-After header on 429 response")
	}

	// Behind a trusted loopback/private proxy, walking X-Forwarded-For right-to-left skips
	// internal proxy hops (10.0.0.1) and uses the rightmost untrusted client IP (203.0.113.77).
	// Rotating a spoofed leftmost IP MUST NOT bypass the rate limit!
	spoofedLeftIPs := []string{"198.51.100.201", "198.51.100.202", "198.51.100.203"}
	for i, spoofed := range spoofedLeftIPs {
		req := httptest.NewRequest(http.MethodPost, "/v1/auth/register", strings.NewReader(`{"username":"ProxyUser`+string(rune('1'+i))+`","password":"StrongP@123"}`))
		req.RemoteAddr = "127.0.0.1:41000"
		req.Header.Set("X-Forwarded-For", spoofed+", 203.0.113.77, 10.0.0.1")
		rec := httptest.NewRecorder()
		handler.ServeHTTP(rec, req)
		if i < 2 {
			if rec.Code != http.StatusCreated {
				t.Fatalf("trusted proxy request %d status=%d want 201 body=%s", i, rec.Code, rec.Body.String())
			}
		} else {
			if rec.Code != http.StatusTooManyRequests {
				t.Fatalf("trusted proxy request %d with rotated spoofed leftmost XFF status=%d want 429 body=%s", i, rec.Code, rec.Body.String())
			}
		}
	}

	// Bounded map capacity test: sending from more distinct IPs than maxTrackedIPs still works cleanly.
	for i := 0; i < 6; i++ {
		req := httptest.NewRequest(http.MethodPost, "/v1/auth/change-password", strings.NewReader(`{"username":"Ghost_01","old_password":"OldPass@123","new_password":"NewPass@456"}`))
		req.RemoteAddr = "198.51.100." + string(rune('2'+i)) + ":42000"
		rec := httptest.NewRecorder()
		handler.ServeHTTP(rec, req)
		if rec.Code != http.StatusUnauthorized {
			t.Fatalf("distinct IP %d status=%d want 401 body=%s", i, rec.Code, rec.Body.String())
		}
	}
}

func TestAuthHTTPBodySizeLimit413(t *testing.T) {
	st := newMemStore()
	srv := dbsrv.NewServer(st, dbsrv.Config{})
	handler := dbsrv.NewSidecarHandlerWithAuthOptions(srv, st, dbsrv.WithAuthRateLimit(100, 100))

	oversized := `{"username":"Hero_01","password":"` + strings.Repeat("x", 20<<10) + `"}`
	for _, path := range []string{"/v1/auth/register", "/v1/auth/change-password"} {
		req := httptest.NewRequest(http.MethodPost, path, strings.NewReader(oversized))
		req.RemoteAddr = "203.0.113.50:55000"
		rec := httptest.NewRecorder()
		handler.ServeHTTP(rec, req)
		if rec.Code != http.StatusRequestEntityTooLarge {
			t.Fatalf("POST %s oversized status=%d want 413 body=%s", path, rec.Code, rec.Body.String())
		}
	}
}

func TestAuthHTTPRegisterConcurrentDuplicateRace(t *testing.T) {
	st := newMemStore()
	srv := dbsrv.NewServer(st, dbsrv.Config{})
	handler := dbsrv.NewSidecarHandlerWithAuthOptions(srv, st, dbsrv.WithAuthRateLimit(1000, 1000))

	const workers = 6
	var createdCount atomic.Int32
	var conflictCount atomic.Int32
	var wg sync.WaitGroup
	wg.Add(workers)
	for i := 0; i < workers; i++ {
		go func(idx int) {
			defer wg.Done()
			req := httptest.NewRequest(http.MethodPost, "/v1/auth/register", strings.NewReader(`{"username":"RaceUser01","password":"StrongP@123"}`))
			req.RemoteAddr = "203.0.113." + string(rune('1'+idx)) + ":60000"
			rec := httptest.NewRecorder()
			handler.ServeHTTP(rec, req)
			switch rec.Code {
			case http.StatusCreated:
				createdCount.Add(1)
			case http.StatusConflict:
				conflictCount.Add(1)
			default:
				t.Errorf("worker %d unexpected status=%d body=%s", idx, rec.Code, rec.Body.String())
			}
		}(i)
	}
	wg.Wait()

	if createdCount.Load() != 1 || conflictCount.Load() != workers-1 {
		t.Fatalf("concurrent register counts: created=%d conflict=%d want 1 and %d", createdCount.Load(), conflictCount.Load(), workers-1)
	}
}

func TestAuthHTTPRegisteredAccountLogsInOverCPSockWithNumericPasswordAndInGameChange(t *testing.T) {
	st := newMemStore()
	addr, srv := startTestDBServer(t, st, dbsrv.Config{PublicDemo: false})
	handler := dbsrv.NewSidecarHandlerWithAuthOptions(srv, st, dbsrv.WithAuthRateLimit(100, 100))

	// 1. Register via HTTP with 10-char password and 6-digit numeric password.
	regReq := httptest.NewRequest(http.MethodPost, "/v1/auth/register", strings.NewReader(`{"username":"RealUser01","password":"InitPass12","numeric_password":"424242"}`))
	regReq.RemoteAddr = "203.0.113.80:50000"
	regRec := httptest.NewRecorder()
	handler.ServeHTTP(regRec, regReq)
	if regRec.Code != http.StatusCreated {
		t.Fatalf("register status=%d want 201 body=%s", regRec.Code, regRec.Body.String())
	}

	// 2. Connect over TCP CPSock and log in with registered password.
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

	const clientID uint16 = 11
	loginRaw, err := protocol.EncodeAccountLogin(protocol.AccountLoginPacket{
		Header:          protocol.Header{Type: protocol.OpDBAccountLogin, ID: clientID},
		AccountName:     "RealUser01",
		AccountPassword: "InitPass12",
	})
	if err != nil {
		t.Fatalf("EncodeAccountLogin: %v", err)
	}
	sendCPSockPacket(t, conn, loginRaw, 0x10)
	_ = readPacketOfType(t, conn, sr, protocol.OpDBCNFAccountLogin)

	// 3. Wrong numeric password -> OpAccountSecureFail.
	badSecRaw := encodeTestAccountSecure(clientID, "000000", 0)
	sendCPSockPacket(t, conn, badSecRaw, 0x11)
	_ = readPacketOfType(t, conn, sr, protocol.OpAccountSecureFail)

	// 4. Correct numeric password -> OpAccountSecure (verifies against Argon2id numeric_token_hash).
	goodSecRaw := encodeTestAccountSecure(clientID, "424242", 0)
	sendCPSockPacket(t, conn, goodSecRaw, 0x12)
	_ = readPacketOfType(t, conn, sr, protocol.OpAccountSecure)

	// 5. In-game OpAccountSecure change (ChangeNumeric=1) to "787878" must store Argon2id hash (never downgrade/wipe).
	changeSecRaw := encodeTestAccountSecure(clientID, "787878", 1)
	sendCPSockPacket(t, conn, changeSecRaw, 0x13)
	_ = readPacketOfType(t, conn, sr, protocol.OpAccountSecure)

	// Verify stored numeric_token_hash is Argon2id for "787878".
	accRec, err := st.GetAccountByUsername(context.Background(), "RealUser01")
	if err != nil {
		t.Fatalf("GetAccountByUsername after in-game numeric change: %v", err)
	}
	if !store.IsArgon2idHash(accRec.NumericTokenHash) {
		t.Fatalf("expected Argon2id numeric_token_hash after in-game change, got %q", accRec.NumericTokenHash)
	}
	if ok, err := store.VerifyPasswordArgon2id(accRec.NumericTokenHash, "787878"); err != nil || !ok {
		t.Fatalf("expected updated Argon2id numeric_token_hash to verify 787878, got (%v, %v)", ok, err)
	}

	// 6. Create & enter a character (which also triggers SaveAccountSnapshot), then SavingQuit,
	// re-login, and verify the new numeric password is required (not downgraded or wiped).
	createCharRaw, err := protocol.EncodeDBCreateCharacter(protocol.DBCreateCharacterPacket{
		Header:   protocol.Header{Type: protocol.OpDBCreateCharacter, ID: clientID},
		Slot:     0,
		MobName:  "HeroSec01",
		MobClass: 0,
	})
	if err != nil {
		t.Fatalf("EncodeDBCreateCharacter: %v", err)
	}
	sendCPSockPacket(t, conn, createCharRaw, 0x14)
	_ = readPacketOfType(t, conn, sr, protocol.OpDBCNFNewCharacter)

	charLoginRaw, err := protocol.EncodeDBCharacterLogin(protocol.DBCharacterLoginPacket{
		Header: protocol.Header{Type: protocol.OpDBCharacterLogin, ID: clientID},
		Slot:   0,
	})
	if err != nil {
		t.Fatalf("EncodeDBCharacterLogin: %v", err)
	}
	sendCPSockPacket(t, conn, charLoginRaw, 0x15)
	cnfCharRaw := readPacketOfType(t, conn, sr, protocol.OpDBCNFCharacterLogin)
	cnfChar, err := protocol.DecodeDBCNFCharacterLogin(cnfCharRaw)
	if err != nil {
		t.Fatalf("DecodeDBCNFCharacterLogin: %v", err)
	}

	quitRaw, err := protocol.EncodeSavingQuit(protocol.SavingQuitPacket{
		Header:      protocol.Header{Type: protocol.OpSavingQuit, ID: clientID},
		Slot:        0,
		Mob:         cnfChar.Mob,
		Coin:        500,
		AccountName: "RealUser01",
	})
	if err != nil {
		t.Fatalf("EncodeSavingQuit: %v", err)
	}
	sendCPSockPacket(t, conn, quitRaw, 0x16)
	_ = readPacketOfType(t, conn, sr, protocol.OpDBCNFAccountLogOut)

	// Re-login after SavingQuit and verify old numeric ("424242") fails while new numeric ("787878") succeeds.
	reloginRaw, _ := protocol.EncodeAccountLogin(protocol.AccountLoginPacket{
		Header:          protocol.Header{Type: protocol.OpDBAccountLogin, ID: clientID + 1},
		AccountName:     "RealUser01",
		AccountPassword: "InitPass12",
	})
	sendCPSockPacket(t, conn, reloginRaw, 0x17)
	_ = readPacketOfType(t, conn, sr, protocol.OpDBCNFAccountLogin)

	// Must NOT be able to create character in slot 1 before entering new numeric password (proving numeric password wasn't wiped).
	createBlockedRaw, _ := protocol.EncodeDBCreateCharacter(protocol.DBCreateCharacterPacket{
		Header:   protocol.Header{Type: protocol.OpDBCreateCharacter, ID: clientID + 1},
		Slot:     1,
		MobName:  "BlockedChar",
		MobClass: 0,
	})
	sendCPSockPacket(t, conn, createBlockedRaw, 0x18)
	_ = readPacketOfType(t, conn, sr, protocol.OpDBNewCharacterFail)

	sendCPSockPacket(t, conn, encodeTestAccountSecure(clientID+1, "424242", 0), 0x19)
	_ = readPacketOfType(t, conn, sr, protocol.OpAccountSecureFail)

	sendCPSockPacket(t, conn, encodeTestAccountSecure(clientID+1, "787878", 0), 0x1A)
	_ = readPacketOfType(t, conn, sr, protocol.OpAccountSecure)

	// Log out cleanly.
	sendCPSockPacket(t, conn, protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBNoNeedSave, ID: clientID + 1}), 0x1B)
	deadline := time.Now().Add(2 * time.Second)
	for st.isLocked("RealUser01") && time.Now().Before(deadline) {
		time.Sleep(10 * time.Millisecond)
	}

	// 7. Change password via HTTP.
	chgReq := httptest.NewRequest(http.MethodPost, "/v1/auth/change-password", strings.NewReader(`{"username":"RealUser01","old_password":"InitPass12","new_password":"NextPass99"}`))
	chgReq.RemoteAddr = "203.0.113.80:50001"
	chgRec := httptest.NewRecorder()
	handler.ServeHTTP(chgRec, chgReq)
	if chgRec.Code != http.StatusOK {
		t.Fatalf("change-password status=%d want 200 body=%s", chgRec.Code, chgRec.Body.String())
	}

	// 8. Old password fails TCP login; new password succeeds.
	oldLoginRaw, _ := protocol.EncodeAccountLogin(protocol.AccountLoginPacket{
		Header:          protocol.Header{Type: protocol.OpDBAccountLogin, ID: clientID + 2},
		AccountName:     "RealUser01",
		AccountPassword: "InitPass12",
	})
	sendCPSockPacket(t, conn, oldLoginRaw, 0x1C)
	_ = readPacketOfType(t, conn, sr, protocol.OpDBAccountLoginFailPass)

	newLoginRaw, _ := protocol.EncodeAccountLogin(protocol.AccountLoginPacket{
		Header:          protocol.Header{Type: protocol.OpDBAccountLogin, ID: clientID + 3},
		AccountName:     "RealUser01",
		AccountPassword: "NextPass99",
	})
	sendCPSockPacket(t, conn, newLoginRaw, 0x1D)
	_ = readPacketOfType(t, conn, sr, protocol.OpDBCNFAccountLogin)
}

func encodeTestAccountSecure(clientID uint16, token string, changeNumeric int32) []byte {
	buf := make([]byte, protocol.AccountSecurePacketSize)
	hdr := protocol.Header{
		Size: uint16(len(buf)),
		Type: protocol.OpAccountSecure,
		ID:   clientID,
	}
	copy(buf[:protocol.HeaderSize], protocol.EncodeStandard(hdr))
	protocol.EncodeWin1252CString(buf[12:18], token)
	binary.LittleEndian.PutUint32(buf[28:32], uint32(changeNumeric))
	return buf
}

func TestAuthHTTPProductionConfigGuard(t *testing.T) {
	cases := []struct {
		name       string
		env        string
		publicDemo bool
		pgDSN      string
		wantErr    bool
	}{
		{
			name:       "development allows demo and dev dsn",
			env:        "development",
			publicDemo: true,
			pgDSN:      "postgres://openwyd:openwyd_dev@postgres:5432/openwyd?sslmode=disable",
			wantErr:    false,
		},
		{
			name:       "empty env allows demo and dev dsn",
			env:        "",
			publicDemo: true,
			pgDSN:      "postgres://openwyd:openwyd_dev@postgres:5432/openwyd?sslmode=disable",
			wantErr:    false,
		},
		{
			name:       "production rejects public demo",
			env:        "production",
			publicDemo: true,
			pgDSN:      "postgres://openwyd:S3cur3Pr0dPass!99@postgres:5432/openwyd?sslmode=require",
			wantErr:    true,
		},
		{
			name:       "PRODUCTION case-insensitive rejects default openwyd_dev password",
			env:        "PRODUCTION",
			publicDemo: false,
			pgDSN:      "postgres://openwyd:openwyd_dev@postgres:5432/openwyd?sslmode=disable",
			wantErr:    true,
		},
		{
			name:       "production rejects empty password in URL DSN",
			env:        "production",
			publicDemo: false,
			pgDSN:      "postgres://openwyd@postgres:5432/openwyd?sslmode=require",
			wantErr:    true,
		},
		{
			name:       "production rejects empty password in key-value DSN",
			env:        "production",
			publicDemo: false,
			pgDSN:      "host=postgres port=5432 user=openwyd dbname=openwyd",
			wantErr:    true,
		},
		{
			name:       "production rejects .env.example placeholder password REPLACE_WITH_STRONG_RANDOM_PASSWORD",
			env:        "production",
			publicDemo: false,
			pgDSN:      "postgres://openwyd:REPLACE_WITH_STRONG_RANDOM_PASSWORD@postgres:5432/openwyd?sslmode=disable",
			wantErr:    true,
		},
		{
			name:       "production rejects replace_with_ prefix placeholder password",
			env:        "production",
			publicDemo: false,
			pgDSN:      "postgres://openwyd:replace_with_anything@postgres:5432/openwyd?sslmode=require",
			wantErr:    true,
		},
		{
			name:       "production rejects changeme placeholder password",
			env:        "production",
			publicDemo: false,
			pgDSN:      "postgres://openwyd:changeme@postgres:5432/openwyd?sslmode=require",
			wantErr:    true,
		},
		{
			name:       "production rejects CHANGEME placeholder password in key-value DSN",
			env:        "production",
			publicDemo: false,
			pgDSN:      "host=postgres port=5432 user=openwyd password=CHANGEME dbname=openwyd",
			wantErr:    true,
		},
		{
			name:       "production accepts strong DSN with public demo disabled",
			env:        "production",
			publicDemo: false,
			pgDSN:      "postgres://openwyd:S3cur3Pr0dPass!99@postgres:5432/openwyd?sslmode=require",
			wantErr:    false,
		},
	}

	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			err := dbsrv.ValidateProductionConfig(tc.env, tc.publicDemo, tc.pgDSN)
			if tc.wantErr && err == nil {
				t.Fatalf("ValidateProductionConfig(%q, %v, %q) = nil, want error", tc.env, tc.publicDemo, tc.pgDSN)
			}
			if !tc.wantErr && err != nil {
				t.Fatalf("ValidateProductionConfig(%q, %v, %q) = %v, want nil", tc.env, tc.publicDemo, tc.pgDSN, err)
			}
		})
	}
}
