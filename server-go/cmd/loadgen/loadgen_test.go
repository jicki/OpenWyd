package main

import (
	"context"
	"encoding/binary"
	"io"
	"net"
	"net/http/httptest"
	"strings"
	"sync"
	"sync/atomic"
	"testing"
	"time"

	"openwyd/server-go/internal/gateway"
	"openwyd/server-go/internal/protocol"
)

type mockServerOpts struct {
	replyDelay     time.Duration
	dropAfterN     int64
	rejectFirstN   int64 // reject first N login attempts with OpAlreadyPlaying
	badArenaResult byte  // non-zero ResultCode to inject into 0x4107 replies
}

type mockWYDServer struct {
	ln           net.Listener
	opts         mockServerOpts
	handledReqs  atomic.Int64
	loginCount   atomic.Int64
	warriorCount atomic.Int64
	moveCount    atomic.Int64
	wg           sync.WaitGroup
	closeOnce    sync.Once
}

func startMockWYDServer(t *testing.T, opts mockServerOpts) *mockWYDServer {
	t.Helper()
	ln, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatalf("listen mock server: %v", err)
	}
	s := &mockWYDServer{
		ln:   ln,
		opts: opts,
	}
	s.wg.Add(1)
	go func() {
		defer s.wg.Done()
		var nextClientID atomic.Uint32
		for {
			conn, err := ln.Accept()
			if err != nil {
				return
			}
			cid := uint16(nextClientID.Add(1))
			s.wg.Add(1)
			go func(c net.Conn, clientID uint16) {
				defer s.wg.Done()
				defer c.Close()
				s.handleConn(c, clientID)
			}(conn, cid)
		}
	}()
	t.Cleanup(s.Close)
	return s
}

func (s *mockWYDServer) Addr() string {
	return s.ln.Addr().String()
}

func (s *mockWYDServer) Close() {
	s.closeOnce.Do(func() {
		_ = s.ln.Close()
		s.wg.Wait()
	})
}

func (s *mockWYDServer) sendEncrypted(c net.Conn, plain []byte, keyIdx byte) error {
	frame, err := protocol.EncodeFrame(plain, keyIdx)
	if err != nil {
		return err
	}
	_, err = c.Write(frame)
	return err
}

func (s *mockWYDServer) handleConn(c net.Conn, clientID uint16) {
	sr := protocol.NewStreamReader()
	keySeq := byte(1)
	nextKey := func() byte {
		keySeq++
		return keySeq
	}
	var serverTick uint32 = 50000
	nextServerTick := func() uint32 {
		serverTick += 200
		return serverTick
	}

	var selChar protocol.SelChar
	for {
		raw, err := sr.ReadPacket(c)
		if err != nil {
			return
		}
		hdr, err := protocol.DecodeHeader(raw)
		if err != nil {
			return
		}

		switch hdr.Type {
		case protocol.OpAccountLogin:
			pkt, err := protocol.DecodeAccountLogin(raw)
			if err != nil {
				return
			}
			attempt := s.loginCount.Add(1)
			if s.opts.rejectFirstN > 0 && attempt <= s.opts.rejectFirstN {
				failPkt := protocol.EncodeStandard(protocol.Header{
					Type:       opAlreadyPlaying,
					ID:         clientID,
					ClientTick: nextServerTick(),
				})
				_ = s.sendEncrypted(c, failPkt, nextKey())
				return
			}
			resp := make([]byte, protocol.DBCNFAccountLoginPacketSize)
			_ = protocol.EncodeHeader(resp, protocol.Header{
				Size:       protocol.DBCNFAccountLoginPacketSize,
				Type:       opCNFAccountLogin,
				ID:         clientID,
				ClientTick: nextServerTick(),
			})
			protocol.EncodeSelChar(resp[32:32+protocol.SelCharSize], selChar)
			protocol.EncodeWin1252CString(resp[1964:1980], pkt.AccountName)
			if err := s.sendEncrypted(c, resp, nextKey()); err != nil {
				return
			}

		case protocol.OpAccountSecure:
			ack := protocol.EncodeStandard(protocol.Header{
				Type:       protocol.OpAccountSecure,
				ID:         clientID,
				ClientTick: nextServerTick(),
			})
			if err := s.sendEncrypted(c, ack, nextKey()); err != nil {
				return
			}
			// Also emit a server panel notice to mirror dbsrv initial token message.
			notice := make([]byte, protocol.DBClientMessagePacketSize)
			_ = protocol.EncodeHeader(notice, protocol.Header{
				Size:       protocol.DBClientMessagePacketSize,
				Type:       opMessagePanel,
				ID:         clientID,
				ClientTick: nextServerTick(),
			})
			protocol.EncodeWin1252CString(notice[12:108], "Senha definida com sucesso.")
			if err := s.sendEncrypted(c, notice, nextKey()); err != nil {
				return
			}

		case opCreateCharacter:
			if len(raw) != protocol.CreateCharacterPacketSize {
				return
			}
			slot := int32(binary.LittleEndian.Uint32(raw[12:16]))
			mobName := protocol.DecodeWin1252CString(raw[16:32])
			mobClass := int32(binary.LittleEndian.Uint32(raw[32:36]))
			if mobClass == 4 {
				s.warriorCount.Add(1)
			}
			if slot >= 0 && slot < protocol.MobPerAccount {
				selChar.MobName[slot] = mobName
				selChar.SPX[slot] = 2100
				selChar.SPY[slot] = 2100
			}
			resp := make([]byte, protocol.DBCNFSelCharPacketSize)
			_ = protocol.EncodeHeader(resp, protocol.Header{
				Size:       protocol.DBCNFSelCharPacketSize,
				Type:       opCNFNewCharacter,
				ID:         clientID,
				ClientTick: nextServerTick(),
			})
			protocol.EncodeSelChar(resp[16:16+protocol.SelCharSize], selChar)
			if err := s.sendEncrypted(c, resp, nextKey()); err != nil {
				return
			}

		case opCharacterLogin:
			if len(raw) != protocol.CharacterLoginPacketSize {
				return
			}
			resp := make([]byte, protocol.DBCNFCharacterLoginPacketSize)
			_ = protocol.EncodeHeader(resp, protocol.Header{
				Size:       protocol.DBCNFCharacterLoginPacketSize,
				Type:       opCNFCharacterLogin,
				ID:         clientID,
				ClientTick: nextServerTick(),
			})
			binary.LittleEndian.PutUint16(resp[12:14], 2100)
			binary.LittleEndian.PutUint16(resp[14:16], 2100)
			binary.LittleEndian.PutUint16(resp[1056:1058], 0)
			binary.LittleEndian.PutUint16(resp[1058:1060], clientID)
			if err := s.sendEncrypted(c, resp, nextKey()); err != nil {
				return
			}
			// Emit an unsolicited world noise packet to ensure loadgen filters correctly.
			noise := make([]byte, protocol.DBClientMessagePacketSize)
			_ = protocol.EncodeHeader(noise, protocol.Header{
				Size:       protocol.DBClientMessagePacketSize,
				Type:       opMessagePanel,
				ID:         clientID,
				ClientTick: nextServerTick(),
			})
			protocol.EncodeWin1252CString(noise[12:108], "Welcome to Armia")
			if err := s.sendEncrypted(c, noise, nextKey()); err != nil {
				return
			}

		case opAction:
			if len(raw) != actionPacketSize {
				return
			}
			s.moveCount.Add(1)
			echo := make([]byte, len(raw))
			copy(echo, raw)
			binary.LittleEndian.PutUint16(echo[6:8], clientID)
			binary.LittleEndian.PutUint32(echo[8:12], nextServerTick())
			if err := s.sendEncrypted(c, echo, nextKey()); err != nil {
				return
			}

		case opSkillPresetSync:
			// Matches real TMSrv Exec_MSG_SkillPresetSync: fire-and-forget (no direct reply).
			if len(raw) != skillPresetSyncSize {
				return
			}

		case opSeasonProgress, opRoyalArenaQueue, opAutoHuntConfig:
			reqNum := s.handledReqs.Add(1)
			if s.opts.dropAfterN > 0 && reqNum > s.opts.dropAfterN {
				return
			}
			if s.opts.replyDelay > 0 {
				time.Sleep(s.opts.replyDelay)
			}
			reply := make([]byte, len(raw))
			copy(reply, raw)
			binary.LittleEndian.PutUint16(reply[6:8], clientID)
			binary.LittleEndian.PutUint32(reply[8:12], nextServerTick())
			if hdr.Type == opRoyalArenaQueue && s.opts.badArenaResult != 0 && len(reply) >= royalArenaQueueSize {
				reply[15] = s.opts.badArenaResult
			}
			if err := s.sendEncrypted(c, reply, nextKey()); err != nil {
				return
			}

		default:
			if err := c.SetReadDeadline(time.Now().Add(time.Second)); err != nil && err != io.EOF {
				return
			}
		}
	}
}

func TestCheckEnvGuard_RefusesProduction(t *testing.T) {
	for _, env := range []string{"production", "PRODUCTION", "  Production "} {
		if err := CheckEnvGuard(env); err == nil {
			t.Fatalf("CheckEnvGuard(%q) = nil, want non-nil refusal error", env)
		}
	}
	for _, env := range []string{"", "development", "staging", "test"} {
		if err := CheckEnvGuard(env); err != nil {
			t.Fatalf("CheckEnvGuard(%q) = %v, want nil", env, err)
		}
	}
}

func TestRun_RefusesProductionEnvAndLongPrefix(t *testing.T) {
	t.Run("production env", func(t *testing.T) {
		t.Setenv("OPENWYD_ENV", "production")
		_, err := Run(context.Background(), Config{
			Target:   "tcp://127.0.0.1:1",
			Bots:     1,
			Duration: time.Second,
		})
		if err == nil {
			t.Fatal("Run with OPENWYD_ENV=production = nil, want refusal error")
		}
	})

	t.Run("prefix too long", func(t *testing.T) {
		t.Setenv("OPENWYD_ENV", "test")
		_, err := Run(context.Background(), Config{
			Target:        "tcp://127.0.0.1:1",
			Bots:          1,
			Duration:      time.Second,
			AccountPrefix: "toolongprefix123",
		})
		if err == nil {
			t.Fatal("Run with >11-char AccountPrefix = nil, want validation error")
		}
	})
}

func TestComputeLatencyStats(t *testing.T) {
	samples := make([]float64, 100)
	for i := 0; i < 100; i++ {
		samples[i] = float64(i + 1)
	}
	st := ComputeLatencyStats(samples)
	if st.Min != 1 || st.Max != 100 {
		t.Fatalf("unexpected min/max: %+v", st)
	}
	if st.P50 != 50 || st.P95 != 95 || st.P99 != 99 {
		t.Fatalf("unexpected percentiles: %+v", st)
	}
}

func TestEvaluateSLO(t *testing.T) {
	good := Report{
		BotsRequested:    10,
		BotsEnteredWorld: 10,
		TotalRequests:    200,
		SuccessRequests:  200,
		ErrorCount:       0,
		ErrorRate:        0,
		LatencyMs:        LatencyStats{P50: 10, P95: 40, P99: 80, Max: 100},
	}
	if err := EvaluateSLO(good, 250, 0.005); err != nil {
		t.Fatalf("EvaluateSLO(good) = %v, want nil", err)
	}

	highP99 := good
	highP99.LatencyMs.P99 = 310
	if err := EvaluateSLO(highP99, 250, 0.005); err == nil {
		t.Fatal("EvaluateSLO(highP99) = nil, want error")
	}

	unroundedP99 := good
	unroundedP99.LatencyMs.P99 = 250.0
	unroundedP99.rawP99Ms = 250.0004
	if err := EvaluateSLO(unroundedP99, 250, 0.005); err == nil {
		t.Fatal("EvaluateSLO(unroundedP99=250.0004) = nil, want error")
	}

	highErr := good
	highErr.ErrorCount = 5
	highErr.SuccessRequests = 195
	highErr.ErrorRate = 0.025
	if err := EvaluateSLO(highErr, 250, 0.005); err == nil {
		t.Fatal("EvaluateSLO(highErr) = nil, want error")
	}

	zeroReqs := good
	zeroReqs.TotalRequests = 0
	if err := EvaluateSLO(zeroReqs, 250, 0.005); err == nil {
		t.Fatal("EvaluateSLO(zeroReqs) = nil, want error")
	}

	zeroWorld := good
	zeroWorld.BotsEnteredWorld = 0
	if err := EvaluateSLO(zeroWorld, 250, 0.005); err == nil {
		t.Fatal("EvaluateSLO(zeroWorld) = nil, want error")
	}
}

func TestEvaluateSLO_PartialBotFailureNotDiluted(t *testing.T) {
	// 50/100 bots fail to enter world while 50 survivors generate 100,000 successful requests.
	// Request error_rate is 50 / 100050 = 0.0005 (< 0.005), but bot lifecycle failure rate is 0.50!
	rep := Report{
		BotsRequested:    100,
		BotsEnteredWorld: 50,
		TotalRequests:    100050,
		SuccessRequests:  100000,
		ErrorCount:       50,
		ErrorRate:        0.0005,
		LatencyMs:        LatencyStats{P50: 2, P95: 5, P99: 10, Max: 20},
	}
	err := EvaluateSLO(rep, 250, 0.005)
	if err == nil {
		t.Fatal("EvaluateSLO passed despite 50/100 bot lifecycle failures; dilution loophole still open")
	}
	if !strings.Contains(err.Error(), "bot_lifecycle_failure_rate") {
		t.Fatalf("expected bot_lifecycle_failure_rate violation, got: %v", err)
	}
}

func TestEvaluateSLO_EarlyDisconnectNotDiluted(t *testing.T) {
	// All 100 bots enter world, 10 disconnect early, 90 survivors generate 100,000 requests.
	rep := Report{
		BotsRequested:         100,
		BotsEnteredWorld:      100,
		BotsDisconnectedEarly: 10,
		TotalRequests:         100010,
		SuccessRequests:       100000,
		ErrorCount:            10,
		ErrorRate:             0.0001,
		LatencyMs:             LatencyStats{P50: 2, P95: 5, P99: 10, Max: 20},
	}
	err := EvaluateSLO(rep, 250, 0.005)
	if err == nil {
		t.Fatal("EvaluateSLO passed despite 10/100 early bot disconnects")
	}
	if !strings.Contains(err.Error(), "bot_early_disconnect_rate") {
		t.Fatalf("expected bot_early_disconnect_rate violation, got: %v", err)
	}
}

func TestLoadGen_MockEncryptedTCPServer(t *testing.T) {
	srv := startMockWYDServer(t, mockServerOpts{})

	cfg := Config{
		Target:        "tcp://" + srv.Addr(),
		Bots:          5,
		Duration:      600 * time.Millisecond,
		RampUp:        50 * time.Millisecond,
		Interval:      25 * time.Millisecond,
		Timeout:       3 * time.Second,
		MaxP99Ms:      250,
		MaxErrorRate:  0.005,
		AccountPrefix: "demolgb",
		Password:      "loadtest1",
		NumericToken:  "123456",
	}

	rep, err := Run(context.Background(), cfg)
	if err != nil {
		t.Fatalf("Run(tcp) error: %v (report=%+v)", err, rep)
	}
	if rep.BotsConnected != 5 || rep.BotsLoggedIn != 5 || rep.BotsTokenUnlocked != 5 || rep.BotsEnteredWorld != 5 {
		t.Fatalf("expected all 5 bots to enter world, got %+v", rep)
	}
	if rep.CharsCreated != 5 || rep.WarriorBotsCreated != 1 {
		t.Fatalf("expected 5 chars created (1 warrior), got chars=%d warrior=%d", rep.CharsCreated, rep.WarriorBotsCreated)
	}
	if srv.warriorCount.Load() != 1 {
		t.Fatalf("mock server observed %d warrior creates, want 1", srv.warriorCount.Load())
	}
	if srv.moveCount.Load() == 0 || rep.MovesSucceeded == 0 {
		t.Fatalf("expected movement workload > 0, got mockMoves=%d repMoves=%d", srv.moveCount.Load(), rep.MovesSucceeded)
	}
	if rep.TotalRequests != rep.SuccessRequests+rep.ErrorCount {
		t.Fatalf("inconsistent totals: total=%d != success=%d + err=%d", rep.TotalRequests, rep.SuccessRequests, rep.ErrorCount)
	}
	if rep.TotalRequests == 0 || rep.ErrorCount != 0 || rep.BotsDisconnectedEarly != 0 {
		t.Fatalf("expected >0 requests and 0 errors, got total=%d errs=%d disc=%d sample=%v",
			rep.TotalRequests, rep.ErrorCount, rep.BotsDisconnectedEarly, rep.SampleErrors)
	}
	for _, op := range []string{"0x036C", "0x4101", "0x4105", "0x4107", "0x4108"} {
		if rep.OpcodeCounts[op] == 0 {
			t.Fatalf("expected opcode %s count > 0, got counts=%v", op, rep.OpcodeCounts)
		}
	}
	rates := rep.StageSuccessRates
	if rates.Connect != 1 || rates.Login != 1 || rates.CharCreate != 1 || rates.Move != 1 || rates.PresetSwitch != 1 {
		t.Fatalf("expected all stage_success_rates == 1.0, got %+v", rates)
	}
	if err := EvaluateSLO(rep, cfg.MaxP99Ms, cfg.MaxErrorRate); err != nil {
		t.Fatalf("EvaluateSLO failed: %v", err)
	}
}

func TestLoadGen_MockEncryptedWSServer(t *testing.T) {
	srv := startMockWYDServer(t, mockServerOpts{})
	gw := gateway.New(gateway.Config{
		DefaultTarget: srv.Addr(),
		PingInterval:  -1,
		IdleTimeout:   10 * time.Second,
	})
	httpSrv := httptest.NewServer(gw.Handler())
	defer httpSrv.Close()

	wsTarget := "ws://" + strings.TrimPrefix(httpSrv.URL, "http://") + "/ws"
	cfg := Config{
		Target:        wsTarget,
		Bots:          5,
		Duration:      600 * time.Millisecond,
		RampUp:        50 * time.Millisecond,
		Interval:      25 * time.Millisecond,
		Timeout:       3 * time.Second,
		MaxP99Ms:      250,
		MaxErrorRate:  0.005,
		AccountPrefix: "demolgb",
		Password:      "loadtest1",
		NumericToken:  "123456",
	}

	rep, err := Run(context.Background(), cfg)
	if err != nil {
		t.Fatalf("Run(ws) error: %v (report=%+v)", err, rep)
	}
	if rep.BotsEnteredWorld != 5 || rep.WarriorBotsCreated != 1 {
		t.Fatalf("unexpected WS bot counts: %+v", rep)
	}
	if rep.OpcodeCounts["0x036C"] == 0 || rep.StageSuccessRates.Move != 1 {
		t.Fatalf("expected WS movement success, got opcode=%d rates=%+v", rep.OpcodeCounts["0x036C"], rep.StageSuccessRates)
	}
	if rep.TotalRequests == 0 || rep.ErrorCount != 0 {
		t.Fatalf("unexpected WS request stats: total=%d errs=%d sample=%v", rep.TotalRequests, rep.ErrorCount, rep.SampleErrors)
	}
	if err := EvaluateSLO(rep, cfg.MaxP99Ms, cfg.MaxErrorRate); err != nil {
		t.Fatalf("EvaluateSLO(ws) failed: %v", err)
	}
}

func TestLoadGen_PartialBotFailureFailsSLO(t *testing.T) {
	srv := startMockWYDServer(t, mockServerOpts{rejectFirstN: 1})
	cfg := Config{
		Target:        "tcp://" + srv.Addr(),
		Bots:          4,
		Duration:      700 * time.Millisecond,
		RampUp:        0,
		Interval:      2 * time.Millisecond,
		Timeout:       3 * time.Second,
		MaxP99Ms:      250,
		MaxErrorRate:  0.005,
		AccountPrefix: "demolgb",
		Password:      "loadtest1",
		NumericToken:  "123456",
	}

	rep, err := Run(context.Background(), cfg)
	if err != nil {
		t.Fatalf("Run returned unexpected setup error: %v", err)
	}
	if rep.BotsEnteredWorld != 3 || rep.StageSuccessRates.Login != 0.75 {
		t.Fatalf("expected 3/4 bots in world (login rate 0.75), got entered=%d rates=%+v",
			rep.BotsEnteredWorld, rep.StageSuccessRates)
	}
	if rep.TotalRequests != rep.SuccessRequests+rep.ErrorCount {
		t.Fatalf("inconsistent totals: total=%d != success=%d + err=%d", rep.TotalRequests, rep.SuccessRequests, rep.ErrorCount)
	}
	if err := EvaluateSLO(rep, cfg.MaxP99Ms, cfg.MaxErrorRate); err == nil {
		t.Fatalf("expected EvaluateSLO to fail on 1/4 bot login failure even with %d surviving requests", rep.SuccessRequests)
	}
}

func TestLoadGen_BadResultCodeFailsValidation(t *testing.T) {
	srv := startMockWYDServer(t, mockServerOpts{badArenaResult: 4})
	cfg := Config{
		Target:        "tcp://" + srv.Addr(),
		Bots:          2,
		Duration:      400 * time.Millisecond,
		RampUp:        0,
		Interval:      10 * time.Millisecond,
		Timeout:       2 * time.Second,
		MaxP99Ms:      250,
		MaxErrorRate:  0.005,
		AccountPrefix: "demolgb",
		Password:      "loadtest1",
		NumericToken:  "123456",
	}

	rep, err := Run(context.Background(), cfg)
	if err != nil {
		t.Fatalf("Run returned unexpected setup error: %v", err)
	}
	if rep.ErrorCount == 0 || rep.BotsDisconnectedEarly == 0 {
		t.Fatalf("expected 0x4107 ResultCode=4 to trigger validation error, got report=%+v", rep)
	}
	if err := EvaluateSLO(rep, cfg.MaxP99Ms, cfg.MaxErrorRate); err == nil {
		t.Fatalf("expected EvaluateSLO to fail on bad 0x4107 ResultCode, got report=%+v", rep)
	}
}

func TestLoadGen_HighLatencyFailsSLO(t *testing.T) {
	srv := startMockWYDServer(t, mockServerOpts{replyDelay: 40 * time.Millisecond})
	cfg := Config{
		Target:        "tcp://" + srv.Addr(),
		Bots:          2,
		Duration:      350 * time.Millisecond,
		RampUp:        0,
		Interval:      10 * time.Millisecond,
		Timeout:       3 * time.Second,
		MaxP99Ms:      10,
		MaxErrorRate:  0.005,
		AccountPrefix: "demolgb",
		Password:      "loadtest1",
		NumericToken:  "123456",
	}

	rep, err := Run(context.Background(), cfg)
	if err != nil {
		t.Fatalf("Run returned unexpected setup error: %v", err)
	}
	if err := EvaluateSLO(rep, cfg.MaxP99Ms, cfg.MaxErrorRate); err == nil {
		t.Fatalf("expected EvaluateSLO to fail for p99=%.2fms > %.2fms", rep.LatencyMs.P99, cfg.MaxP99Ms)
	}
}

func TestLoadGen_HighErrorRateFailsSLO(t *testing.T) {
	srv := startMockWYDServer(t, mockServerOpts{dropAfterN: 2})
	cfg := Config{
		Target:        "tcp://" + srv.Addr(),
		Bots:          2,
		Duration:      300 * time.Millisecond,
		RampUp:        0,
		Interval:      10 * time.Millisecond,
		Timeout:       1 * time.Second,
		MaxP99Ms:      250,
		MaxErrorRate:  0.005,
		AccountPrefix: "demolgb",
		Password:      "loadtest1",
		NumericToken:  "123456",
	}

	rep, err := Run(context.Background(), cfg)
	if err != nil {
		t.Fatalf("Run returned unexpected setup error: %v", err)
	}
	if err := EvaluateSLO(rep, cfg.MaxP99Ms, cfg.MaxErrorRate); err == nil {
		t.Fatalf("expected EvaluateSLO to fail when mock server drops connections, got report=%+v", rep)
	}
}
