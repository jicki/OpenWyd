package contract_test

import (
	"bytes"
	"context"
	"encoding/binary"
	"errors"
	"io"
	"net"
	"net/http"
	"net/http/httptest"
	"strings"
	"sync"
	"testing"
	"time"

	"openwyd/server-go/internal/domains/auth"
	"openwyd/server-go/internal/domains/economy"
	"openwyd/server-go/internal/domains/guild"
	"openwyd/server-go/internal/domains/world"
	"openwyd/server-go/internal/gateway"
	"openwyd/server-go/internal/protocol"
	"openwyd/server-go/internal/savefmt"
	"openwyd/server-go/internal/store"
)

const (
	// 7.69 gameplay opcodes verified against Servidor/Source/Code/Basedef.h.
	opAction      uint16 = 0x036C // _MSG_Action      = 108 | FLAG_GAME2CLIENT | FLAG_CLIENT2GAME
	opUpdateEquip uint16 = 0x036B // _MSG_UpdateEquip = 107 | FLAG_GAME2CLIENT | FLAG_CLIENT2GAME

	actionPacketSize      = 52 // 12 (HEADER) + 4 (Pos) + 4 (Effect) + 4 (Speed) + 24 (Route) + 4 (Target)
	updateEquipPacketSize = 66 // 12 (HEADER) + 36 (Equip[18]) + 18 (AnctCode[18])
)

func buildGoldenActionPacket(clientID uint16, posX, posY, targetX, targetY int16, speed int32) []byte {
	buf := make([]byte, actionPacketSize)
	_ = protocol.EncodeHeader(buf, protocol.Header{
		Size:       actionPacketSize,
		Type:       opAction,
		ID:         clientID,
		ClientTick: 42001,
	})
	binary.LittleEndian.PutUint16(buf[12:14], uint16(posX))
	binary.LittleEndian.PutUint16(buf[14:16], uint16(posY))
	binary.LittleEndian.PutUint32(buf[16:20], 0) // Effect: walking
	binary.LittleEndian.PutUint32(buf[20:24], uint32(speed))
	copy(buf[24:48], "5556")
	binary.LittleEndian.PutUint16(buf[48:50], uint16(targetX))
	binary.LittleEndian.PutUint16(buf[50:52], uint16(targetY))
	return buf
}

func buildGoldenUpdateEquipPacket(clientID uint16, weaponID uint16, anct byte) []byte {
	buf := make([]byte, updateEquipPacketSize)
	_ = protocol.EncodeHeader(buf, protocol.Header{
		Size:       updateEquipPacketSize,
		Type:       opUpdateEquip,
		ID:         clientID,
		ClientTick: 42002,
	})
	// Slot 6 = weapon in WYD 7.69 Equip[18]
	binary.LittleEndian.PutUint16(buf[12+6*2:12+7*2], weaponID)
	buf[12+36+6] = anct
	return buf
}

func TestGatewayProxiesAndMeters769LoginSequence(t *testing.T) {
	// Build golden 7.69 client -> server sequence:
	//   INITCODE + _MSG_AccountLogin + _MSG_Action + _MSG_UpdateEquip + _MSG_DBSaveMob
	var initBuf [4]byte
	binary.LittleEndian.PutUint32(initBuf[:], protocol.InitCode)

	loginPlain, err := protocol.EncodeAccountLogin(protocol.AccountLoginPacket{
		Header: protocol.Header{
			Type:       protocol.OpAccountLogin,
			ID:         1,
			ClientTick: 1001,
		},
		AccountName:     "HERO769",
		AccountPassword: "secret123",
		ClientVersion:   769,
	})
	if err != nil {
		t.Fatalf("EncodeAccountLogin: %v", err)
	}
	loginWire, err := protocol.EncodeFrame(loginPlain, 0x11)
	if err != nil {
		t.Fatalf("EncodeFrame(login): %v", err)
	}

	actionPlain := buildGoldenActionPacket(1, 2100, 2100, 2104, 2102, 3)
	actionWire, err := protocol.EncodeFrame(actionPlain, 0x22)
	if err != nil {
		t.Fatalf("EncodeFrame(action): %v", err)
	}

	equipPlain := buildGoldenUpdateEquipPacket(1, 912, 0x43)
	equipWire, err := protocol.EncodeFrame(equipPlain, 0x33)
	if err != nil {
		t.Fatalf("EncodeFrame(equip): %v", err)
	}

	savePlain, err := protocol.EncodeDBSaveMob(protocol.DBSaveMobPacket{
		Header: protocol.Header{
			Type:       protocol.OpDBSaveMob,
			ID:         1,
			ClientTick: 1004,
		},
		Slot:        0,
		AccountName: "HERO769",
		Coin:        50000,
		Mob: protocol.Mob{
			MobName: "Knight769",
			SPX:     2104,
			SPY:     2102,
			Coin:    12345,
		},
	})
	if err != nil {
		t.Fatalf("EncodeDBSaveMob: %v", err)
	}
	saveWire, err := protocol.EncodeFrame(savePlain, 0x44)
	if err != nil {
		t.Fatalf("EncodeFrame(save): %v", err)
	}

	expectedC2S := make([]byte, 0, 4+len(loginWire)+len(actionWire)+len(equipWire)+len(saveWire))
	expectedC2S = append(expectedC2S, initBuf[:]...)
	expectedC2S = append(expectedC2S, loginWire...)
	expectedC2S = append(expectedC2S, actionWire...)
	expectedC2S = append(expectedC2S, equipWire...)
	expectedC2S = append(expectedC2S, saveWire...)

	// Build golden 7.69 server -> client response sequence:
	//   _MSG_DBCNFAccountLogin + _MSG_Action + _MSG_UpdateEquip
	cnfPlain, err := protocol.EncodeDBCNFAccountLogin(protocol.DBCNFAccountLoginPacket{
		Header: protocol.Header{
			Type:       protocol.OpDBCNFAccountLogin,
			ID:         1,
			ClientTick: 2001,
		},
		AccountName: "HERO769",
		Coin:        50000,
	})
	if err != nil {
		t.Fatalf("EncodeDBCNFAccountLogin: %v", err)
	}
	cnfWire, err := protocol.EncodeFrame(cnfPlain, 0x55)
	if err != nil {
		t.Fatalf("EncodeFrame(cnf): %v", err)
	}
	srvActionWire, err := protocol.EncodeFrame(buildGoldenActionPacket(1, 2104, 2102, 2104, 2102, 3), 0x66)
	if err != nil {
		t.Fatalf("EncodeFrame(srvAction): %v", err)
	}
	srvEquipWire, err := protocol.EncodeFrame(buildGoldenUpdateEquipPacket(1, 912, 0x43), 0x77)
	if err != nil {
		t.Fatalf("EncodeFrame(srvEquip): %v", err)
	}

	expectedS2C := make([]byte, 0, len(cnfWire)+len(srvActionWire)+len(srvEquipWire))
	expectedS2C = append(expectedS2C, cnfWire...)
	expectedS2C = append(expectedS2C, srvActionWire...)
	expectedS2C = append(expectedS2C, srvEquipWire...)

	// Start in-process mock 7.69 TCP server.
	tcpLn, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatalf("net.Listen: %v", err)
	}
	defer tcpLn.Close()

	receivedC2SCh := make(chan []byte, 1)
	mockErrCh := make(chan error, 1)
	closeMockCh := make(chan struct{})

	go func() {
		conn, err := tcpLn.Accept()
		if err != nil {
			mockErrCh <- err
			return
		}
		defer conn.Close()

		got := make([]byte, len(expectedC2S))
		if _, err := io.ReadFull(conn, got); err != nil {
			mockErrCh <- err
			return
		}
		receivedC2SCh <- got

		if _, err := conn.Write(expectedS2C); err != nil {
			mockErrCh <- err
			return
		}
		<-closeMockCh
	}()

	// Instantiate gateway with concurrency limit and opcode routing hook.
	gw := gateway.New(gateway.Config{
		DefaultTarget:       tcpLn.Addr().String(),
		MaxConnections:      1,
		MaxConnectionsPerIP: 1,
		RateLimitPerSec:     100,
		RateLimitBurst:      10,
	})

	var (
		hookMu      sync.Mutex
		hookedOps   []uint16
		hookedRoute []gateway.DomainRoute
	)
	for _, op := range []uint16{protocol.OpAccountLogin, opAction, opUpdateEquip, protocol.OpDBSaveMob} {
		gw.RegisterHook(op, func(_ context.Context, meta gateway.PacketMeta, _ []byte) {
			hookMu.Lock()
			hookedOps = append(hookedOps, meta.Opcode)
			hookedRoute = append(hookedRoute, meta.Route)
			hookMu.Unlock()
		})
	}

	httpSrv := httptest.NewServer(gw.Handler())
	defer httpSrv.Close()

	// Verify /healthz.
	healthResp, err := http.Get(httpSrv.URL + "/healthz")
	if err != nil {
		t.Fatalf("GET /healthz: %v", err)
	}
	healthResp.Body.Close()
	if healthResp.StatusCode != http.StatusOK {
		t.Fatalf("/healthz status = %d, want 200", healthResp.StatusCode)
	}

	ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
	defer cancel()

	wsURL := "ws" + strings.TrimPrefix(httpSrv.URL, "http") + "/ws"
	wsConn, err := gateway.DialWebSocket(ctx, wsURL)
	if err != nil {
		t.Fatalf("DialWebSocket: %v", err)
	}

	// Verify concurrency limit rejects a 2nd simultaneous connection.
	if secondConn, err := gateway.DialWebSocket(ctx, wsURL); err == nil {
		_ = secondConn.Close()
		t.Fatalf("expected 2nd concurrent WS connection to be rejected by MaxConnections=1")
	}

	// Send INITCODE + login coalesced in one WS binary frame, then remaining golden packets.
	firstChunk := append(append([]byte(nil), initBuf[:]...), loginWire...)
	for _, chunk := range [][]byte{firstChunk, actionWire, equipWire, saveWire} {
		if err := wsConn.WriteBinary(chunk); err != nil {
			t.Fatalf("WriteBinary: %v", err)
		}
	}

	// Verify mock TCP server received exact raw bytes.
	select {
	case err := <-mockErrCh:
		t.Fatalf("mock TCP server error: %v", err)
	case gotC2S := <-receivedC2SCh:
		if !bytes.Equal(gotC2S, expectedC2S) {
			t.Fatalf("c2s wire bytes mismatch: got %d bytes, want %d bytes", len(gotC2S), len(expectedC2S))
		}
	case <-ctx.Done():
		t.Fatalf("timed out waiting for mock TCP server to receive golden c2s sequence")
	}

	// Read server -> client frames over WebSocket until all expected bytes arrive.
	var gotS2C []byte
	for len(gotS2C) < len(expectedS2C) {
		frame, err := wsConn.ReadBinary()
		if err != nil {
			t.Fatalf("ReadBinary s2c: %v", err)
		}
		gotS2C = append(gotS2C, frame...)
	}
	if !bytes.Equal(gotS2C, expectedS2C) {
		t.Fatalf("s2c wire bytes mismatch: got %d bytes, want %d bytes", len(gotS2C), len(expectedS2C))
	}

	// Verify decrypted s2c packets remain intact.
	sr := protocol.NewInitializedStreamReader()
	s2cReader := bytes.NewReader(gotS2C)
	for _, wantOp := range []uint16{protocol.OpDBCNFAccountLogin, opAction, opUpdateEquip} {
		plain, err := sr.ReadPacket(s2cReader)
		if err != nil {
			t.Fatalf("ReadPacket s2c (0x%04x): %v", wantOp, err)
		}
		hdr, err := protocol.DecodeHeader(plain)
		if err != nil {
			t.Fatalf("DecodeHeader s2c: %v", err)
		}
		if hdr.Type != wantOp {
			t.Fatalf("s2c opcode = 0x%04x, want 0x%04x", hdr.Type, wantOp)
		}
	}

	// Check /metrics while connection is still active.
	metricsBody := fetchMetrics(t, httpSrv.URL+"/metrics")
	for _, wantSubstr := range []string{
		"openwyd_gateway_connections_active 1",
		`openwyd_gateway_packets_total{direction="c2s",opcode="0x020d"} 1`,
		`openwyd_gateway_packets_total{direction="c2s",opcode="0x036c"} 1`,
		`openwyd_gateway_packets_total{direction="c2s",opcode="0x036b"} 1`,
		`openwyd_gateway_packets_total{direction="c2s",opcode="0x0807"} 1`,
		`openwyd_gateway_packets_total{direction="s2c",opcode="0x0416"} 1`,
		`openwyd_gateway_packets_total{direction="s2c",opcode="0x036c"} 1`,
		`openwyd_gateway_packets_total{direction="s2c",opcode="0x036b"} 1`,
		"openwyd_gateway_packet_latency_seconds_count",
	} {
		if !strings.Contains(metricsBody, wantSubstr) {
			t.Errorf("/metrics missing expected line %q\nfull metrics:\n%s", wantSubstr, metricsBody)
		}
	}

	// Verify opcode routing hooks fired for all 4 c2s opcodes.
	hookMu.Lock()
	gotHookCount := len(hookedOps)
	hookMu.Unlock()
	if gotHookCount < 4 {
		t.Fatalf("expected at least 4 opcode hook invocations, got %d", gotHookCount)
	}

	// Close WS and mock TCP, verify active connections gauge drops back to 0.
	close(closeMockCh)
	_ = wsConn.Close()

	deadline := time.Now().Add(2 * time.Second)
	for time.Now().Before(deadline) {
		if strings.Contains(fetchMetrics(t, httpSrv.URL+"/metrics"), "openwyd_gateway_connections_active 0") {
			return
		}
		time.Sleep(20 * time.Millisecond)
	}
	t.Fatalf("expected openwyd_gateway_connections_active to return to 0 after close")
}

func fetchMetrics(t *testing.T, url string) string {
	t.Helper()
	resp, err := http.Get(url)
	if err != nil {
		t.Fatalf("GET %s: %v", url, err)
	}
	defer resp.Body.Close()
	if resp.StatusCode != http.StatusOK {
		t.Fatalf("GET %s status = %d, want 200", url, resp.StatusCode)
	}
	body, err := io.ReadAll(resp.Body)
	if err != nil {
		t.Fatalf("read %s: %v", url, err)
	}
	return string(body)
}

// Compile-time checks: *store.Repository must satisfy all 4 domain Store contracts,
// and each DefaultService must satisfy its domain Service interface.
var (
	_ auth.Store      = (*store.Repository)(nil)
	_ world.Store     = (*store.Repository)(nil)
	_ economy.Store   = (*store.Repository)(nil)
	_ guild.Store     = (*store.Repository)(nil)
	_ auth.Service    = (*auth.DefaultService)(nil)
	_ world.Service   = (*world.DefaultService)(nil)
	_ economy.Service = (*economy.DefaultService)(nil)
	_ guild.Service   = (*guild.DefaultService)(nil)
)

func TestDomainInterfacesSatisfyAuthWorldEconomyGuildContracts(t *testing.T) {
	ctx := context.Background()

	t.Run("auth", func(t *testing.T) {
		fake := newFakeAuthStore()
		svc := auth.NewService(fake)

		loginPkt := protocol.AccountLoginPacket{
			Header:          protocol.Header{Type: protocol.OpAccountLogin, ID: 7},
			AccountName:     "HERO769",
			AccountPassword: "secret123",
			ClientVersion:   769,
		}
		res, err := svc.AuthenticatePacket(ctx, loginPkt, 1)
		if err != nil {
			t.Fatalf("AuthenticatePacket: %v", err)
		}
		if !res.Locked || res.Username != "HERO769" || res.Snapshot == nil {
			t.Fatalf("unexpected login result: %+v", res)
		}

		// Second login while locked must fail with ErrAlreadyLoggedIn.
		if _, err := svc.AuthenticatePacket(ctx, loginPkt, 2); !errors.Is(err, auth.ErrAlreadyLoggedIn) {
			t.Fatalf("duplicate login err = %v, want auth.ErrAlreadyLoggedIn", err)
		}

		// Wrong password must fail with ErrInvalidCredentials.
		if _, err := svc.Authenticate(ctx, auth.LoginRequest{
			Username: "HERO769",
			Password: "wrong",
			ServerID: 1,
		}); !errors.Is(err, auth.ErrInvalidCredentials) {
			t.Fatalf("wrong password err = %v, want auth.ErrInvalidCredentials", err)
		}

		// Logout saves snapshot and releases lock.
		res.Snapshot.Coin = 99999
		if err := svc.Logout(ctx, auth.SessionLogoutRequest{
			Username: "HERO769",
			Snapshot: res.Snapshot,
		}); err != nil {
			t.Fatalf("Logout: %v", err)
		}
		if fake.locked {
			t.Fatalf("expected login lock to be released after Logout")
		}
		if fake.snapshot.Coin != 99999 {
			t.Fatalf("expected saved coin 99999, got %d", fake.snapshot.Coin)
		}
	})

	t.Run("world", func(t *testing.T) {
		fake := newFakeWorldStore()
		svc := world.NewService(fake)

		if err := svc.SaveSkillPreset(ctx, 101, store.SkillPreset{
			CharacterID: 101,
			PresetIndex: 0,
			Name:        "PvE",
			HotbarSlots: []int32{1, 2, 3, 4},
			IsActive:    true,
		}); err != nil {
			t.Fatalf("SaveSkillPreset: %v", err)
		}

		state, err := svc.LoadCharacterState(ctx, 101)
		if err != nil {
			t.Fatalf("LoadCharacterState: %v", err)
		}
		if state.Character.Name != "Knight769" || len(state.SkillPresets) != 1 {
			t.Fatalf("unexpected character state: %+v", state)
		}

		moveRes, err := svc.ValidateMove(ctx, world.MoveCommand{
			CharacterID: 101,
			From:        world.Position{X: 2100, Y: 2100},
			To:          world.Position{X: 2104, Y: 2102},
			Speed:       3,
		})
		if err != nil || !moveRes.Accepted {
			t.Fatalf("ValidateMove valid: res=%+v err=%v", moveRes, err)
		}

		if _, err := svc.ValidateMove(ctx, world.MoveCommand{
			CharacterID: 101,
			From:        world.Position{X: 2100, Y: 2100},
			To:          world.Position{X: 5000, Y: 2102},
			Speed:       3,
		}); !errors.Is(err, world.ErrOutOfBounds) {
			t.Fatalf("ValidateMove out-of-bounds err = %v, want world.ErrOutOfBounds", err)
		}

		if err := svc.UpdateSeasonProgress(ctx, store.SeasonProgress{
			SeasonID:  "S1",
			AccountID: 1,
			Points:    1500,
			Tier:      5,
		}); err != nil {
			t.Fatalf("UpdateSeasonProgress: %v", err)
		}
		prog, err := svc.GetSeasonProgress(ctx, "S1", 1)
		if err != nil || prog.Points != 1500 {
			t.Fatalf("GetSeasonProgress: prog=%+v err=%v", prog, err)
		}
	})

	t.Run("economy", func(t *testing.T) {
		fake := newFakeEconomyStore()
		svc := economy.NewService(fake)

		item := protocol.Item{
			Index: 912,
			Effects: [3]protocol.ItemEffect{
				{Effect: 43, Value: 9},
			},
		}
		if _, err := svc.EquipItem(ctx, economy.EquipSlotUpdate{
			CharacterID:  101,
			Slot:         6,
			Item:         item,
			EnhanceLevel: 9,
		}); err != nil {
			t.Fatalf("EquipItem: %v", err)
		}

		if _, err := svc.EquipItem(ctx, economy.EquipSlotUpdate{
			CharacterID: 101,
			Slot:        protocol.MaxEquip,
			Item:        item,
		}); !errors.Is(err, economy.ErrInvalidSlot) {
			t.Fatalf("EquipItem invalid slot err = %v, want economy.ErrInvalidSlot", err)
		}

		inv, err := svc.GetInventory(ctx, store.OwnerTypeEquip, 101)
		if err != nil || len(inv.Items) != 1 {
			t.Fatalf("GetInventory: inv=%+v err=%v", inv, err)
		}

		if err := svc.TransferItem(ctx, economy.ItemTransferCommand{
			IdempotencyKey: "tx-001",
			ActorID:        101,
			Action:         "unequip",
			FromOwnerType:  store.OwnerTypeEquip,
			FromOwnerID:    101,
			FromSlot:       6,
			ToOwnerType:    store.OwnerTypeCarry,
			ToOwnerID:      101,
			ToSlot:         0,
		}); err != nil {
			t.Fatalf("TransferItem: %v", err)
		}

		if err := svc.RecordEnhanceTransfer(ctx, store.EnhanceTransferRecord{
			IdempotencyKey:     "enh-001",
			CharacterID:        101,
			SourceEnhanceLevel: 9,
			TargetEnhanceLevel: 8,
			PityCounter:        2,
		}); err != nil {
			t.Fatalf("RecordEnhanceTransfer: %v", err)
		}
		hist, err := svc.ListEnhanceTransfers(ctx, 101, 10)
		if err != nil || len(hist) != 1 {
			t.Fatalf("ListEnhanceTransfers: hist=%+v err=%v", hist, err)
		}
	})

	t.Run("guild", func(t *testing.T) {
		fake := newFakeGuildStore()
		svc := guild.NewService(fake)

		if err := svc.SyncGuildInfoPacket(ctx, protocol.GuildInfoPacket{
			Header: protocol.Header{Type: protocol.OpGuildInfo},
			Guild:  77,
			GuildInfo: protocol.GuildInfo{
				Fame:          500,
				SubLeaderName: [3]string{"SubA", "SubB", "SubC"},
				Clan:          7,
				Nivel:         10,
			},
		}, "OrderOf769"); err != nil {
			t.Fatalf("SyncGuildInfoPacket: %v", err)
		}

		if err := svc.SetDiplomacy(ctx, guild.GuildDiplomacyCommand{
			GuildID:       77,
			TargetGuildID: 88,
			RelationType:  "ally",
			Metadata:      map[string]any{"zone": 1},
		}); err != nil {
			t.Fatalf("SetDiplomacy: %v", err)
		}

		if err := svc.SetDiplomacy(ctx, guild.GuildDiplomacyCommand{
			GuildID:       77,
			TargetGuildID: 77,
			RelationType:  "war",
		}); !errors.Is(err, guild.ErrInvalidDiplomacy) {
			t.Fatalf("self diplomacy err = %v, want guild.ErrInvalidDiplomacy", err)
		}

		summary, err := svc.GetGuildSummary(ctx, 77)
		if err != nil || summary.Entry.Fame != 500 || len(summary.Relations) != 1 {
			t.Fatalf("GetGuildSummary: summary=%+v err=%v", summary, err)
		}

		if err := svc.RecordRanking(ctx, store.RankingEntry{
			Category:      "exp",
			ServerID:      0,
			CharacterName: "Knight769",
			Level:         400,
			Score:         987654321,
		}); err != nil {
			t.Fatalf("RecordRanking: %v", err)
		}
		ranks, err := svc.ListRankings(ctx, "exp", 0, 10)
		if err != nil || len(ranks) != 1 {
			t.Fatalf("ListRankings: ranks=%+v err=%v", ranks, err)
		}
	})
}

// --- Minimal in-memory fake stores for domain contract verification ---

type fakeAuthStore struct {
	acc      *store.AccountRecord
	password string
	locked   bool
	snapshot *savefmt.AccountFile
}

func newFakeAuthStore() *fakeAuthStore {
	return &fakeAuthStore{
		acc: &store.AccountRecord{
			ID:       1,
			Username: "HERO769",
		},
		password: "secret123",
		snapshot: &savefmt.AccountFile{
			Info: protocol.AccountInfo{AccountName: "HERO769"},
			Coin: 50000,
		},
	}
}

func (f *fakeAuthStore) GetAccountByUsername(_ context.Context, username string) (*store.AccountRecord, error) {
	if !strings.EqualFold(username, f.acc.Username) {
		return nil, store.ErrNotFound
	}
	cp := *f.acc
	return &cp, nil
}

func (f *fakeAuthStore) VerifyAndUpgradePassword(_ context.Context, username, plain string) (bool, error) {
	if !strings.EqualFold(username, f.acc.Username) {
		return false, store.ErrNotFound
	}
	return plain == f.password, nil
}

func (f *fakeAuthStore) AcquireLoginLock(_ context.Context, username string, _ int) (bool, error) {
	if !strings.EqualFold(username, f.acc.Username) {
		return false, store.ErrNotFound
	}
	if f.locked {
		return false, nil
	}
	f.locked = true
	return true, nil
}

func (f *fakeAuthStore) ReleaseLoginLock(_ context.Context, username string) error {
	if !strings.EqualFold(username, f.acc.Username) {
		return store.ErrNotFound
	}
	f.locked = false
	return nil
}

func (f *fakeAuthStore) LoadAccountSnapshot(_ context.Context, username string) (*savefmt.AccountFile, error) {
	if !strings.EqualFold(username, f.acc.Username) {
		return nil, store.ErrNotFound
	}
	cp := *f.snapshot
	return &cp, nil
}

func (f *fakeAuthStore) SaveAccountSnapshot(_ context.Context, acc *savefmt.AccountFile) error {
	cp := *acc
	f.snapshot = &cp
	return nil
}

type fakeWorldStore struct {
	chars   map[int64]*store.CharacterRecord
	presets map[int64][]store.SkillPreset
	seasons map[string]store.SeasonProgress
}

func newFakeWorldStore() *fakeWorldStore {
	return &fakeWorldStore{
		chars: map[int64]*store.CharacterRecord{
			101: {ID: 101, AccountID: 1, Slot: 0, Name: "Knight769", PosX: 2100, PosY: 2100},
		},
		presets: make(map[int64][]store.SkillPreset),
		seasons: make(map[string]store.SeasonProgress),
	}
}

func (f *fakeWorldStore) GetCharacterByID(_ context.Context, charID int64) (*store.CharacterRecord, error) {
	c, ok := f.chars[charID]
	if !ok {
		return nil, store.ErrNotFound
	}
	cp := *c
	return &cp, nil
}

func (f *fakeWorldStore) GetCharacterByName(_ context.Context, name string) (*store.CharacterRecord, error) {
	for _, c := range f.chars {
		if strings.EqualFold(c.Name, name) {
			cp := *c
			return &cp, nil
		}
	}
	return nil, store.ErrNotFound
}

func (f *fakeWorldStore) ListCharactersByAccount(_ context.Context, accountID int64) ([]store.CharacterRecord, error) {
	var out []store.CharacterRecord
	for _, c := range f.chars {
		if c.AccountID == accountID {
			out = append(out, *c)
		}
	}
	return out, nil
}

func (f *fakeWorldStore) UpsertSkillPreset(_ context.Context, charID int64, preset store.SkillPreset) error {
	f.presets[charID] = append(f.presets[charID], preset)
	return nil
}

func (f *fakeWorldStore) ListSkillPresets(_ context.Context, charID int64) ([]store.SkillPreset, error) {
	return append([]store.SkillPreset(nil), f.presets[charID]...), nil
}

func (f *fakeWorldStore) UpsertSeasonProgress(_ context.Context, prog store.SeasonProgress) error {
	f.seasons[prog.SeasonID] = prog
	return nil
}

func (f *fakeWorldStore) GetSeasonProgress(_ context.Context, seasonID string, _ int64) (*store.SeasonProgress, error) {
	p, ok := f.seasons[seasonID]
	if !ok {
		return nil, store.ErrNotFound
	}
	return &p, nil
}

type fakeEconomyStore struct {
	items    []store.ItemRecord
	enhances []store.EnhanceTransferRecord
	seenKeys map[string]bool
}

func newFakeEconomyStore() *fakeEconomyStore {
	return &fakeEconomyStore{seenKeys: make(map[string]bool)}
}

func (f *fakeEconomyStore) GetItem(_ context.Context, ownerType string, ownerID int64, slot int16) (*store.ItemRecord, error) {
	for _, it := range f.items {
		if it.OwnerType == ownerType && it.OwnerID == ownerID && it.Slot == slot {
			cp := it
			return &cp, nil
		}
	}
	return nil, store.ErrNotFound
}

func (f *fakeEconomyStore) PutItem(_ context.Context, item store.ItemRecord) (int64, error) {
	item.ID = int64(len(f.items) + 1)
	f.items = append(f.items, item)
	return item.ID, nil
}

func (f *fakeEconomyStore) ListItemsByOwner(_ context.Context, ownerType string, ownerID int64) ([]store.ItemRecord, error) {
	var out []store.ItemRecord
	for _, it := range f.items {
		if it.OwnerType == ownerType && it.OwnerID == ownerID {
			out = append(out, it)
		}
	}
	return out, nil
}

func (f *fakeEconomyStore) TransferItemAtomic(_ context.Context, req store.ItemTransferRequest) error {
	if f.seenKeys[req.IdempotencyKey] {
		return store.ErrDuplicateIdempotencyKey
	}
	f.seenKeys[req.IdempotencyKey] = true
	for i := range f.items {
		if f.items[i].OwnerType == req.FromOwnerType && f.items[i].OwnerID == req.FromOwnerID && f.items[i].Slot == req.FromSlot {
			f.items[i].OwnerType = req.ToOwnerType
			f.items[i].OwnerID = req.ToOwnerID
			f.items[i].Slot = req.ToSlot
			return nil
		}
	}
	return store.ErrSourceSlotEmpty
}

func (f *fakeEconomyStore) RecordEnhanceTransfer(_ context.Context, rec store.EnhanceTransferRecord) error {
	f.enhances = append(f.enhances, rec)
	return nil
}

func (f *fakeEconomyStore) ListEnhanceTransfers(_ context.Context, charID int64, _ int) ([]store.EnhanceTransferRecord, error) {
	var out []store.EnhanceTransferRecord
	for _, r := range f.enhances {
		if r.CharacterID == charID {
			out = append(out, r)
		}
	}
	return out, nil
}

type fakeGuildStore struct {
	guilds    map[uint16]savefmt.GuildInfoEntry
	relations map[uint16][]store.GuildRelation
	rankings  []store.RankingEntry
}

func newFakeGuildStore() *fakeGuildStore {
	return &fakeGuildStore{
		guilds:    make(map[uint16]savefmt.GuildInfoEntry),
		relations: make(map[uint16][]store.GuildRelation),
	}
}

func (f *fakeGuildStore) UpsertGuild(_ context.Context, entry savefmt.GuildInfoEntry, _ string) error {
	f.guilds[entry.GuildID] = entry
	return nil
}

func (f *fakeGuildStore) GetGuild(_ context.Context, guildID uint16) (*savefmt.GuildInfoEntry, error) {
	g, ok := f.guilds[guildID]
	if !ok {
		return nil, store.ErrNotFound
	}
	return &g, nil
}

func (f *fakeGuildStore) LoadGuildTable(_ context.Context) ([]savefmt.GuildInfoEntry, error) {
	var out []savefmt.GuildInfoEntry
	for _, g := range f.guilds {
		out = append(out, g)
	}
	return out, nil
}

func (f *fakeGuildStore) UpsertGuildRelation(_ context.Context, guildID, targetGuildID uint16, relationType string, metadata map[string]any) error {
	f.relations[guildID] = append(f.relations[guildID], store.GuildRelation{
		GuildID:       guildID,
		TargetGuildID: targetGuildID,
		RelationType:  relationType,
		Metadata:      metadata,
	})
	return nil
}

func (f *fakeGuildStore) ListGuildRelations(_ context.Context, guildID uint16) ([]store.GuildRelation, error) {
	return append([]store.GuildRelation(nil), f.relations[guildID]...), nil
}

func (f *fakeGuildStore) UpsertRanking(_ context.Context, entry store.RankingEntry) error {
	f.rankings = append(f.rankings, entry)
	return nil
}

func (f *fakeGuildStore) ListRankings(_ context.Context, category string, serverID int, _ int) ([]store.RankingEntry, error) {
	var out []store.RankingEntry
	for _, r := range f.rankings {
		if r.Category == category && r.ServerID == serverID {
			out = append(out, r)
		}
	}
	return out, nil
}
