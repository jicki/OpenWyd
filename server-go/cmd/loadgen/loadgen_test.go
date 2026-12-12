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

type mockWYDServer struct {
	ln           net.Listener
	replyDelay   time.Duration
	dropAfterN   int64
	handledReqs  atomic.Int64
	warriorCount atomic.Int64
	wg           sync.WaitGroup
	closeOnce    sync.Once
}

func startMockWYDServer(t *testing.T, replyDelay time.Duration, dropAfterN int64) *mockWYDServer {
	t.Helper()
	ln, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatalf("listen mock server: %v", err)
	}
	s := &mockWYDServer{
		ln:         ln,
		replyDelay: replyDelay,
		dropAfterN: dropAfterN,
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
			resp := make([]byte, protocol.DBCNFAccountLoginPacketSize)
			_ = protocol.EncodeHeader(resp, protocol.Header{
				Size: protocol.DBCNFAccountLoginPacketSize,
				Type: opCNFAccountLogin,
				ID:   clientID,
			})
			protocol.EncodeSelChar(resp[32:32+protocol.SelCharSize], selChar)
			protocol.EncodeWin1252CString(resp[1964:1980], pkt.AccountName)
			if err := s.sendEncrypted(c, resp, nextKey()); err != nil {
				return
			}

		case protocol.OpAccountSecure:
			ack := protocol.EncodeStandard(protocol.Header{
				Type: protocol.OpAccountSecure,
				ID:   clientID,
			})
			if err := s.sendEncrypted(c, ack, nextKey()); err != nil {
				return
			}
			// Also emit a server panel notice to mirror dbsrv initial token message.
			notice := make([]byte, protocol.DBClientMessagePacketSize)
			_ = protocol.EncodeHeader(notice, protocol.Header{
				Size: protocol.DBClientMessagePacketSize,
				Type: opMessagePanel,
				ID:   clientID,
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
				Size: protocol.DBCNFSelCharPacketSize,
				Type: opCNFNewCharacter,
				ID:   clientID,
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
				Size: protocol.DBCNFCharacterLoginPacketSize,
				Type: opCNFCharacterLogin,
				ID:   clientID,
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
				Size: protocol.DBClientMessagePacketSize,
				Type: opMessagePanel,
				ID:   clientID,
			})
			protocol.EncodeWin1252CString(noise[12:108], "Welcome to Armia")
			if err := s.sendEncrypted(c, noise, nextKey()); err != nil {
				return
			}

		case opSkillPresetSync:
			// Matches real TMSrv Exec_MSG_SkillPresetSync: fire-and-forget (no direct reply).
			if len(raw) != skillPresetSyncSize {
				return
			}

		case opSeasonProgress, opRoyalArenaQueue, opAutoHuntConfig:
			reqNum := s.handledReqs.Add(1)
			if s.dropAfterN > 0 && reqNum > s.dropAfterN {
				return
			}
			if s.replyDelay > 0 {
				time.Sleep(s.replyDelay)
			}
			reply := make([]byte, len(raw))
			copy(reply, raw)
			binary.LittleEndian.PutUint16(reply[6:8], clientID)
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

	highErr := good
	highErr.ErrorCount = 5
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

func TestLoadGen_MockEncryptedTCPServer(t *testing.T) {
	srv := startMockWYDServer(t, 0, 0)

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
	if rep.TotalRequests == 0 || rep.ErrorCount != 0 {
		t.Fatalf("expected >0 requests and 0 errors, got total=%d errs=%d sample=%v", rep.TotalRequests, rep.ErrorCount, rep.SampleErrors)
	}
	for _, op := range []string{"0x4101", "0x4105", "0x4107", "0x4108"} {
		if rep.OpcodeCounts[op] == 0 {
			t.Fatalf("expected opcode %s count > 0, got counts=%v", op, rep.OpcodeCounts)
		}
	}
	if err := EvaluateSLO(rep, cfg.MaxP99Ms, cfg.MaxErrorRate); err != nil {
		t.Fatalf("EvaluateSLO failed: %v", err)
	}
}

func TestLoadGen_MockEncryptedWSServer(t *testing.T) {
	srv := startMockWYDServer(t, 0, 0)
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
	if rep.TotalRequests == 0 || rep.ErrorCount != 0 {
		t.Fatalf("unexpected WS request stats: total=%d errs=%d sample=%v", rep.TotalRequests, rep.ErrorCount, rep.SampleErrors)
	}
	if err := EvaluateSLO(rep, cfg.MaxP99Ms, cfg.MaxErrorRate); err != nil {
		t.Fatalf("EvaluateSLO(ws) failed: %v", err)
	}
}

func TestLoadGen_HighLatencyFailsSLO(t *testing.T) {
	srv := startMockWYDServer(t, 40*time.Millisecond, 0)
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
	srv := startMockWYDServer(t, 0, 2)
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
