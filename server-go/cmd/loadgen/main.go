package main

import (
	"bytes"
	"context"
	"encoding/binary"
	"encoding/json"
	"errors"
	"flag"
	"fmt"
	"io"
	"math"
	"net"
	"net/url"
	"os"
	"os/signal"
	"path/filepath"
	"sort"
	"strings"
	"sync"
	"sync/atomic"
	"syscall"
	"time"

	"openwyd/server-go/internal/gateway"
	"openwyd/server-go/internal/protocol"
)

// Client <-> GameServer 7.69 and WYD M opcodes verified against Servidor/Source/Code/Basedef.h
// and Servidor/Source/Compat/layout_asserts.cpp.
const (
	opMessagePanel       uint16 = 0x0101 // 1   | FLAG_GAME2CLIENT
	opCNFAccountLogin    uint16 = 0x010A // 10  | FLAG_GAME2CLIENT
	opCreateCharacter    uint16 = 0x020F // 15  | FLAG_CLIENT2GAME
	opCNFNewCharacter    uint16 = 0x0110 // 16  | FLAG_GAME2CLIENT
	opCharacterLogin     uint16 = 0x0213 // 19  | FLAG_CLIENT2GAME
	opCNFCharacterLogin  uint16 = 0x0114 // 20  | FLAG_GAME2CLIENT
	opCharacterLoginFail uint16 = 0x0119 // 25  | FLAG_GAME2CLIENT
	opNewCharacterFail   uint16 = 0x011A // 26  | FLAG_GAME2CLIENT
	opAlreadyPlaying     uint16 = 0x011C // 28  | FLAG_GAME2CLIENT
	opStillPlaying       uint16 = 0x011D // 29  | FLAG_GAME2CLIENT
	opAction             uint16 = 0x036C // 108 | FLAG_GAME2CLIENT | FLAG_CLIENT2GAME

	opSkillPresetSync uint16 = 0x4101 // WYD M Skill Preset Save/Switch
	opSeasonProgress  uint16 = 0x4105 // WYD M Season Pass Progress Query
	opRoyalArenaQueue uint16 = 0x4107 // WYD M Royal Arena Queue / Status
	opAutoHuntConfig  uint16 = 0x4108 // WYD M Auto-Hunt Config

	actionPacketSize    = 52
	skillPresetSyncSize = 72
	seasonProgressSize  = 40
	royalArenaQueueSize = 32
	autoHuntConfigSize  = 24

	maxAccountPrefixLen        = 11 // %s%04d must fit in 15 chars + NUL (AccountNameLength = 16)
	clientVersion769    int32  = 1059
	skipCheckTick       uint32 = 0x0E0A1ACA
)

// Config controls multi-bot load generation and SLO gate thresholds.
type Config struct {
	Target        string
	Bots          int
	Duration      time.Duration
	RampUp        time.Duration
	Interval      time.Duration
	Timeout       time.Duration
	MaxP99Ms      float64
	MaxErrorRate  float64
	AccountPrefix string
	Password      string
	NumericToken  string
	ReportOut     string
}

// LatencyStats holds percentile and summary round-trip latencies in milliseconds.
type LatencyStats struct {
	Count int     `json:"count"`
	Min   float64 `json:"min"`
	Mean  float64 `json:"mean"`
	P50   float64 `json:"p50"`
	P95   float64 `json:"p95"`
	P99   float64 `json:"p99"`
	Max   float64 `json:"max"`
}

// StageSuccessRates captures per-stage success ratios in [0.0, 1.0].
type StageSuccessRates struct {
	Connect      float64 `json:"connect"`
	Login        float64 `json:"login"`
	CharCreate   float64 `json:"char_create"`
	Move         float64 `json:"move"`
	PresetSwitch float64 `json:"preset_switch"`
}

// SLOResult captures the SLO gate decision and any violated constraints.
type SLOResult struct {
	Passed       bool     `json:"passed"`
	MaxP99Ms     float64  `json:"max_p99_ms"`
	MaxErrorRate float64  `json:"max_error_rate"`
	Violations   []string `json:"violations,omitempty"`
}

// Report is the structured JSON load test summary emitted on completion.
type Report struct {
	Target                  string            `json:"target"`
	BotsRequested           int               `json:"bots_requested"`
	DurationSec             float64           `json:"duration_sec"`
	ElapsedSec              float64           `json:"elapsed_sec"`
	BotsConnected           int               `json:"bots_connected"`
	BotsLoggedIn            int               `json:"bots_logged_in"`
	BotsTokenUnlocked       int               `json:"bots_token_unlocked"`
	CharCreateAttempted     int               `json:"char_create_attempted"`
	CharsCreated            int               `json:"chars_created"`
	WarriorBotsCreated      int               `json:"warrior_bots_created"`
	BotsEnteredWorld        int               `json:"bots_entered_world"`
	BotsDisconnectedEarly   int               `json:"bots_disconnected_early"`
	MovesAttempted          int64             `json:"moves_attempted"`
	MovesSucceeded          int64             `json:"moves_succeeded"`
	PresetSwitchesAttempted int64             `json:"preset_switches_attempted"`
	PresetSwitchesSucceeded int64             `json:"preset_switches_succeeded"`
	StageSuccessRates       StageSuccessRates `json:"stage_success_rates"`
	TotalRequests           int64             `json:"total_requests"`
	SuccessRequests         int64             `json:"success_requests"`
	ErrorCount              int64             `json:"error_count"`
	ErrorRate               float64           `json:"error_rate"`
	ThroughputRPS           float64           `json:"throughput_rps"`
	LatencyMs               LatencyStats      `json:"latency_ms"`
	OpcodeCounts            map[string]int64  `json:"opcode_counts"`
	SLOGate                 SLOResult         `json:"slo_gate"`
	SampleErrors            []string          `json:"sample_errors,omitempty"`

	// Unexported exact p99 for unrounded SLO comparison.
	rawP99Ms float64
}

// CheckEnvGuard refuses execution when OPENWYD_ENV is set to production.
func CheckEnvGuard(env string) error {
	if strings.EqualFold(strings.TrimSpace(env), "production") {
		return errors.New("loadgen refused: OPENWYD_ENV=production is forbidden for load testing")
	}
	return nil
}

// ComputeLatencyStats computes nearest-rank min/mean/p50/p95/p99/max over millisecond samples.
func ComputeLatencyStats(samples []float64) LatencyStats {
	st, _ := computeLatencyStatsExact(samples)
	return st
}

func computeLatencyStatsExact(samples []float64) (LatencyStats, float64) {
	n := len(samples)
	if n == 0 {
		return LatencyStats{}, 0
	}
	sorted := make([]float64, n)
	copy(sorted, samples)
	sort.Float64s(sorted)

	var sum float64
	for _, v := range sorted {
		sum += v
	}

	rawPct := func(p float64) float64 {
		idx := int(math.Ceil(p*float64(n))) - 1
		if idx < 0 {
			idx = 0
		}
		if idx >= n {
			idx = n - 1
		}
		return sorted[idx]
	}

	rawP99 := rawPct(0.99)
	return LatencyStats{
		Count: n,
		Min:   round3(sorted[0]),
		Mean:  round3(sum / float64(n)),
		P50:   round3(rawPct(0.50)),
		P95:   round3(rawPct(0.95)),
		P99:   round3(rawP99),
		Max:   round3(sorted[n-1]),
	}, rawP99
}

func round3(v float64) float64 {
	return math.Round(v*1000) / 1000
}

func round6(v float64) float64 {
	return math.Round(v*1e6) / 1e6
}

// EvaluateSLO checks all hard SLO gates and returns an error if any gate fails.
func EvaluateSLO(rep Report, maxP99Ms, maxErrorRate float64) error {
	violations := sloViolations(rep, maxP99Ms, maxErrorRate)
	if len(violations) == 0 {
		return nil
	}
	return fmt.Errorf("SLO gate failed: %s", strings.Join(violations, "; "))
}

func sloViolations(rep Report, maxP99Ms, maxErrorRate float64) []string {
	var v []string
	if rep.BotsEnteredWorld == 0 {
		v = append(v, "bots_entered_world == 0")
	}
	if rep.TotalRequests == 0 {
		v = append(v, "total_requests == 0")
	}

	errRate := rep.ErrorRate
	if rep.TotalRequests > 0 {
		errRate = float64(rep.ErrorCount) / float64(rep.TotalRequests)
	}
	if errRate > maxErrorRate {
		v = append(v, fmt.Sprintf("error_rate %.6f > max %.6f", errRate, maxErrorRate))
	}

	if rep.BotsRequested > 0 {
		failedEnter := rep.BotsRequested - rep.BotsEnteredWorld
		if failedEnter < 0 {
			failedEnter = 0
		}
		lifecycleFailRate := float64(failedEnter) / float64(rep.BotsRequested)
		if lifecycleFailRate > maxErrorRate {
			v = append(v, fmt.Sprintf("bot_lifecycle_failure_rate %.6f > max %.6f (%d/%d failed)",
				lifecycleFailRate, maxErrorRate, failedEnter, rep.BotsRequested))
		}
		disconnectRate := float64(rep.BotsDisconnectedEarly) / float64(rep.BotsRequested)
		if disconnectRate > maxErrorRate {
			v = append(v, fmt.Sprintf("bot_early_disconnect_rate %.6f > max %.6f (%d/%d disconnected)",
				disconnectRate, maxErrorRate, rep.BotsDisconnectedEarly, rep.BotsRequested))
		}
	}

	p99 := rep.LatencyMs.P99
	if rep.rawP99Ms > 0 {
		p99 = rep.rawP99Ms
	}
	if p99 > maxP99Ms {
		v = append(v, fmt.Sprintf("p99_ms %.3f > max %.3f", p99, maxP99Ms))
	}
	return v
}

// botConn bridges either WebSocket binary frames (ws://) or raw TCP (tcp://)
// into a continuous byte stream compatible with protocol.StreamReader.
type botConn struct {
	ws         *gateway.WSConn
	tcp        net.Conn
	readBuf    bytes.Buffer
	sr         *protocol.StreamReader
	keyIdx     byte
	tickSeq    uint32
	serverTick uint32
	closed     atomic.Bool
}

func dialTarget(ctx context.Context, target string, timeout time.Duration) (*botConn, error) {
	u, err := url.Parse(target)
	if err != nil {
		return nil, fmt.Errorf("parse target %q: %w", target, err)
	}
	dialCtx, cancel := context.WithTimeout(ctx, timeout)
	defer cancel()

	switch strings.ToLower(u.Scheme) {
	case "ws":
		wsConn, err := gateway.DialWebSocket(dialCtx, target)
		if err != nil {
			return nil, err
		}
		return &botConn{
			ws:      wsConn,
			sr:      protocol.NewInitializedStreamReader(),
			keyIdx:  1,
			tickSeq: 1000,
		}, nil
	case "tcp":
		var d net.Dialer
		conn, err := d.DialContext(dialCtx, "tcp", u.Host)
		if err != nil {
			return nil, err
		}
		return &botConn{
			tcp:     conn,
			sr:      protocol.NewInitializedStreamReader(),
			keyIdx:  1,
			tickSeq: 1000,
		}, nil
	default:
		return nil, fmt.Errorf("unsupported target scheme %q (want ws:// or tcp://)", u.Scheme)
	}
}

func (c *botConn) Read(p []byte) (int, error) {
	if c.tcp != nil {
		return c.tcp.Read(p)
	}
	for c.readBuf.Len() == 0 {
		frame, err := c.ws.ReadBinary()
		if err != nil {
			return 0, err
		}
		if len(frame) > 0 {
			c.readBuf.Write(frame)
		}
	}
	return c.readBuf.Read(p)
}

func (c *botConn) writeRaw(payload []byte) error {
	if c.tcp != nil {
		_, err := c.tcp.Write(payload)
		return err
	}
	return c.ws.WriteBinary(payload)
}

func (c *botConn) SetReadDeadline(t time.Time) error {
	if c.tcp != nil {
		return c.tcp.SetReadDeadline(t)
	}
	return c.ws.SetReadDeadline(t)
}

func (c *botConn) SetWriteDeadline(t time.Time) error {
	if c.tcp != nil {
		return c.tcp.SetWriteDeadline(t)
	}
	return c.ws.SetWriteDeadline(t)
}

// CloseImmediate tears down the underlying socket without sending a WS Close frame,
// ensuring forced context cancellation never blocks on a congested write buffer.
func (c *botConn) CloseImmediate() error {
	if !c.closed.CompareAndSwap(false, true) {
		return nil
	}
	if c.tcp != nil {
		return c.tcp.Close()
	}
	if c.ws != nil {
		return c.ws.Close()
	}
	return nil
}

// Close performs a bounded graceful close (max 100ms write deadline for WS Close frame).
func (c *botConn) Close() error {
	if !c.closed.CompareAndSwap(false, true) {
		return nil
	}
	if c.tcp != nil {
		return c.tcp.Close()
	}
	if c.ws != nil {
		_ = c.ws.SetWriteDeadline(time.Now().Add(100 * time.Millisecond))
		_ = c.ws.WriteClose()
		return c.ws.Close()
	}
	return nil
}

func (c *botConn) nextKey() byte {
	k := c.keyIdx
	c.keyIdx++
	return k
}

func (c *botConn) nextTick() uint32 {
	c.tickSeq += 17
	if c.tickSeq == skipCheckTick {
		c.tickSeq++
	}
	return c.tickSeq
}

func (c *botConn) observeServerTick(tick uint32) {
	if tick != 0 && tick != skipCheckTick {
		c.serverTick = tick
	}
}

func (c *botConn) sendInitAndPacket(plain []byte, timeout time.Duration) error {
	frame, err := protocol.EncodeFrame(plain, c.nextKey())
	if err != nil {
		return err
	}
	buf := make([]byte, 4+len(frame))
	binary.LittleEndian.PutUint32(buf[0:4], protocol.InitCode)
	copy(buf[4:], frame)
	if err := c.SetWriteDeadline(time.Now().Add(timeout)); err != nil {
		return err
	}
	return c.writeRaw(buf)
}

func (c *botConn) sendPacket(plain []byte, timeout time.Duration) error {
	frame, err := protocol.EncodeFrame(plain, c.nextKey())
	if err != nil {
		return err
	}
	if err := c.SetWriteDeadline(time.Now().Add(timeout)); err != nil {
		return err
	}
	return c.writeRaw(frame)
}

func (c *botConn) readPacket(timeout time.Duration) ([]byte, protocol.Header, error) {
	if err := c.SetReadDeadline(time.Now().Add(timeout)); err != nil {
		return nil, protocol.Header{}, err
	}
	raw, err := c.sr.ReadPacket(c)
	if err != nil {
		return nil, protocol.Header{}, err
	}
	hdr, err := protocol.DecodeHeader(raw)
	if err != nil {
		return nil, protocol.Header{}, err
	}
	c.observeServerTick(hdr.ClientTick)
	return raw, hdr, nil
}

func encodeAccountSecure(clientID uint16, tick uint32, token string, changeNumeric int32) []byte {
	buf := make([]byte, protocol.AccountSecurePacketSize)
	_ = protocol.EncodeHeader(buf, protocol.Header{
		Size:       protocol.AccountSecurePacketSize,
		Type:       protocol.OpAccountSecure,
		ID:         clientID,
		ClientTick: tick,
	})
	protocol.EncodeWin1252CString(buf[12:18], token)
	binary.LittleEndian.PutUint32(buf[28:32], uint32(changeNumeric))
	return buf
}

func encodeCreateCharacter(clientID uint16, tick uint32, slot int32, name string, mobClass int32) []byte {
	buf := make([]byte, protocol.CreateCharacterPacketSize)
	_ = protocol.EncodeHeader(buf, protocol.Header{
		Size:       protocol.CreateCharacterPacketSize,
		Type:       opCreateCharacter,
		ID:         clientID,
		ClientTick: tick,
	})
	binary.LittleEndian.PutUint32(buf[12:16], uint32(slot))
	protocol.EncodeWin1252CString(buf[16:32], name)
	binary.LittleEndian.PutUint32(buf[32:36], uint32(mobClass))
	return buf
}

func encodeCharacterLogin(clientID uint16, tick uint32, slot int32) []byte {
	buf := make([]byte, protocol.CharacterLoginPacketSize)
	_ = protocol.EncodeHeader(buf, protocol.Header{
		Size:       protocol.CharacterLoginPacketSize,
		Type:       opCharacterLogin,
		ID:         clientID,
		ClientTick: tick,
	})
	binary.LittleEndian.PutUint32(buf[12:16], uint32(slot))
	return buf
}

func encodeAction(clientID uint16, tick uint32, posX, posY, targetX, targetY int16, route string) []byte {
	buf := make([]byte, actionPacketSize)
	_ = protocol.EncodeHeader(buf, protocol.Header{
		Size:       actionPacketSize,
		Type:       opAction,
		ID:         clientID,
		ClientTick: tick,
	})
	binary.LittleEndian.PutUint16(buf[12:14], uint16(posX))
	binary.LittleEndian.PutUint16(buf[14:16], uint16(posY))
	binary.LittleEndian.PutUint32(buf[16:20], 0) // Effect: 0 = walking
	binary.LittleEndian.PutUint32(buf[20:24], 1) // Speed: 1 (always <= AttackRun & 0xF)
	protocol.EncodeWin1252CStringNULSafe(buf[24:48], route)
	binary.LittleEndian.PutUint16(buf[48:50], uint16(targetX))
	binary.LittleEndian.PutUint16(buf[50:52], uint16(targetY))
	return buf
}

func encodeSkillPresetSync(clientID uint16, tick uint32, action byte, presetIdx byte, name string) []byte {
	buf := make([]byte, skillPresetSyncSize)
	_ = protocol.EncodeHeader(buf, protocol.Header{
		Size:       skillPresetSyncSize,
		Type:       opSkillPresetSync,
		ID:         clientID,
		ClientTick: tick,
	})
	buf[12] = action
	buf[13] = presetIdx
	// All 16 hotbar slots set to -1 (kEmptySkillSlot) so fresh level-1 characters pass LearnedSkillSet validation.
	for i := 0; i < 16; i++ {
		binary.LittleEndian.PutUint16(buf[14+i*2:16+i*2], 0xFFFF)
	}
	protocol.EncodeWin1252CStringNULSafe(buf[46:70], name)
	return buf
}

func encodeSeasonProgress(clientID uint16, tick uint32) []byte {
	buf := make([]byte, seasonProgressSize)
	_ = protocol.EncodeHeader(buf, protocol.Header{
		Size:       seasonProgressSize,
		Type:       opSeasonProgress,
		ID:         clientID,
		ClientTick: tick,
	})
	return buf
}

func encodeRoyalArenaQuery(clientID uint16, tick uint32) []byte {
	buf := make([]byte, royalArenaQueueSize)
	_ = protocol.EncodeHeader(buf, protocol.Header{
		Size:       royalArenaQueueSize,
		Type:       opRoyalArenaQueue,
		ID:         clientID,
		ClientTick: tick,
	})
	buf[12] = 2 // Action = Query
	return buf
}

func encodeAutoHuntConfig(clientID uint16, tick uint32) []byte {
	buf := make([]byte, autoHuntConfigSize)
	_ = protocol.EncodeHeader(buf, protocol.Header{
		Size:       autoHuntConfigSize,
		Type:       opAutoHuntConfig,
		ID:         clientID,
		ClientTick: tick,
	})
	buf[12] = 0 // Enabled = Off (safe for load soak)
	buf[13] = 50
	buf[14] = 50
	buf[15] = 6
	binary.LittleEndian.PutUint16(buf[16:18], 1000)
	binary.LittleEndian.PutUint16(buf[18:20], 1500)
	buf[20] = 0
	return buf
}

func validateSteadyResponse(opcode uint16, raw []byte) error {
	switch opcode {
	case opSeasonProgress:
		if len(raw) < seasonProgressSize {
			return fmt.Errorf("short 0x4105 reply: got %d, want >= %d", len(raw), seasonProgressSize)
		}
	case opRoyalArenaQueue:
		if len(raw) < royalArenaQueueSize {
			return fmt.Errorf("short 0x4107 reply: got %d, want >= %d", len(raw), royalArenaQueueSize)
		}
		if rc := raw[15]; rc != 0 {
			return fmt.Errorf("0x4107 rejected: result_code=%d", rc)
		}
	case opAutoHuntConfig:
		if len(raw) < autoHuntConfigSize {
			return fmt.Errorf("short 0x4108 reply: got %d, want >= %d", len(raw), autoHuntConfigSize)
		}
		if rc := raw[21]; rc > 1 {
			return fmt.Errorf("0x4108 rejected: result_code=%d", rc)
		}
	case opAction:
		if len(raw) < actionPacketSize {
			return fmt.Errorf("short 0x036c reply: got %d, want >= %d", len(raw), actionPacketSize)
		}
	}
	return nil
}

func makeCharName(prefix string, botIdx int, mobClass int32) string {
	var clean strings.Builder
	for _, r := range strings.ToUpper(prefix) {
		if (r >= 'A' && r <= 'Z') || (r >= '0' && r <= '9') {
			clean.WriteRune(r)
			if clean.Len() >= 3 {
				break
			}
		}
	}
	tag := clean.String()
	if tag == "" {
		tag = "LGB"
	}
	return fmt.Sprintf("%s%04dC%d", tag, botIdx, mobClass)
}

type metricsCollector struct {
	connected         atomic.Int64
	loggedIn          atomic.Int64
	tokenUnlocked     atomic.Int64
	charCreateAttempt atomic.Int64
	charsCreated      atomic.Int64
	warriorsCreate    atomic.Int64
	enteredWorld      atomic.Int64
	disconnectedEarly atomic.Int64
	movesAttempted    atomic.Int64
	movesSucceeded    atomic.Int64
	presetsAttempted  atomic.Int64
	presetsSucceeded  atomic.Int64
	totalRequests     atomic.Int64
	successReqs       atomic.Int64
	errorCount        atomic.Int64

	mu           sync.Mutex
	latenciesMs  []float64
	opcodeCounts map[string]int64
	sampleErrors []string
}

func newMetricsCollector() *metricsCollector {
	return &metricsCollector{
		opcodeCounts: make(map[string]int64),
	}
}

func (m *metricsCollector) recordSuccess(opcode string, latency time.Duration) {
	m.totalRequests.Add(1)
	m.successReqs.Add(1)
	ms := float64(latency.Microseconds()) / 1000.0
	m.mu.Lock()
	m.latenciesMs = append(m.latenciesMs, ms)
	m.opcodeCounts[opcode]++
	m.mu.Unlock()
}

func (m *metricsCollector) recordOpcodeOnly(opcode string) {
	m.mu.Lock()
	m.opcodeCounts[opcode]++
	m.mu.Unlock()
}

func (m *metricsCollector) recordError(err error) {
	m.totalRequests.Add(1)
	m.errorCount.Add(1)
	if err == nil {
		return
	}
	m.mu.Lock()
	if len(m.sampleErrors) < 20 {
		m.sampleErrors = append(m.sampleErrors, err.Error())
	}
	m.mu.Unlock()
}

func (m *metricsCollector) recordSetupError(err error) {
	m.totalRequests.Add(1)
	m.errorCount.Add(1)
	if err == nil {
		return
	}
	m.mu.Lock()
	if len(m.sampleErrors) < 20 {
		m.sampleErrors = append(m.sampleErrors, err.Error())
	}
	m.mu.Unlock()
}

func waitForOpcode(
	ctx context.Context,
	conn *botConn,
	timeout time.Duration,
	want uint16,
	failOps map[uint16]string,
	onSidePacket func(raw []byte, hdr protocol.Header) error,
) ([]byte, protocol.Header, error) {
	deadline := time.Now().Add(timeout)
	var lastNotice string
	for {
		if ctx.Err() != nil {
			return nil, protocol.Header{}, ctx.Err()
		}
		remaining := time.Until(deadline)
		if remaining <= 0 {
			if lastNotice != "" {
				return nil, protocol.Header{}, fmt.Errorf("timeout waiting for opcode 0x%04x (last notice: %s)", want, lastNotice)
			}
			return nil, protocol.Header{}, fmt.Errorf("timeout waiting for opcode 0x%04x", want)
		}
		raw, hdr, err := conn.readPacket(remaining)
		if err != nil {
			if lastNotice != "" && ctx.Err() == nil {
				return nil, protocol.Header{}, fmt.Errorf("%w (last notice: %s)", err, lastNotice)
			}
			return nil, protocol.Header{}, err
		}
		if hdr.Type == want {
			return raw, hdr, nil
		}
		if hdr.Type == opMessagePanel && len(raw) >= 108 {
			if msg := strings.TrimSpace(protocol.DecodeWin1252CString(raw[12:108])); msg != "" {
				lastNotice = msg
			}
		}
		if label, isFail := failOps[hdr.Type]; isFail {
			return raw, hdr, fmt.Errorf("%s (0x%04x)", label, hdr.Type)
		}
		if onSidePacket != nil {
			if err := onSidePacket(raw, hdr); err != nil {
				return raw, hdr, err
			}
		}
		// Ignore unrelated broadcasts/welcome notices/world sync packets while waiting for want.
	}
}

func runBot(ctx context.Context, cfg Config, botIdx int, m *metricsCollector) {
	if cfg.RampUp > 0 && cfg.Bots > 1 {
		delay := time.Duration(int64(cfg.RampUp) * int64(botIdx) / int64(cfg.Bots))
		if delay > 0 {
			t := time.NewTimer(delay)
			select {
			case <-ctx.Done():
				t.Stop()
				return
			case <-t.C:
			}
		}
	}

	conn, err := dialTarget(ctx, cfg.Target, cfg.Timeout)
	if err != nil {
		if ctx.Err() == nil {
			m.recordSetupError(fmt.Errorf("bot %d dial: %w", botIdx, err))
		}
		return
	}
	defer conn.Close()

	stopCloser := context.AfterFunc(ctx, func() {
		_ = conn.CloseImmediate()
	})
	defer stopCloser()

	m.connected.Add(1)

	accountName := fmt.Sprintf("%s%04d", cfg.AccountPrefix, botIdx)
	loginRaw, err := protocol.EncodeAccountLogin(protocol.AccountLoginPacket{
		Header: protocol.Header{
			Type:       protocol.OpAccountLogin,
			ClientTick: conn.nextTick(),
		},
		AccountPassword: cfg.Password,
		AccountName:     accountName,
		ClientVersion:   clientVersion769,
		AdapterName:     [4]int32{0x4C47, int32(botIdx + 1), 0x769, 0x01},
	})
	if err != nil {
		m.recordSetupError(fmt.Errorf("bot %d encode login: %w", botIdx, err))
		return
	}
	if err := conn.sendInitAndPacket(loginRaw, cfg.Timeout); err != nil {
		if ctx.Err() == nil {
			m.recordSetupError(fmt.Errorf("bot %d send login: %w", botIdx, err))
		}
		return
	}

	loginResp, _, err := waitForOpcode(ctx, conn, cfg.Timeout, opCNFAccountLogin, map[uint16]string{
		opAlreadyPlaying: "account already playing",
		opStillPlaying:   "account still playing",
	}, nil)
	if err != nil {
		if ctx.Err() == nil {
			m.recordSetupError(fmt.Errorf("bot %d login(%s): %w", botIdx, accountName, err))
		}
		return
	}
	if len(loginResp) < 32+protocol.SelCharSize {
		m.recordSetupError(fmt.Errorf("bot %d short 0x010a response (%d bytes)", botIdx, len(loginResp)))
		return
	}
	selChar := protocol.DecodeSelChar(loginResp[32 : 32+protocol.SelCharSize])
	m.loggedIn.Add(1)

	// Numeric token unlock (0x0FDE). Retry once if OpAccountSecureFail arrives
	// (existing public-demo accounts start with securePass=1 and toggle on first attempt).
	unlocked := false
	for attempt := 0; attempt < 2; attempt++ {
		secPkt := encodeAccountSecure(0, conn.nextTick(), cfg.NumericToken, 0)
		if err := conn.sendPacket(secPkt, cfg.Timeout); err != nil {
			if ctx.Err() == nil {
				m.recordSetupError(fmt.Errorf("bot %d send 0xFDE: %w", botIdx, err))
			}
			return
		}
		_, hdr, err := waitForOpcode(ctx, conn, cfg.Timeout, protocol.OpAccountSecure, map[uint16]string{
			protocol.OpAccountSecureFail: "numeric token rejected",
		}, nil)
		if err == nil {
			unlocked = true
			break
		}
		if ctx.Err() != nil {
			return
		}
		if hdr.Type == protocol.OpAccountSecureFail && attempt == 0 {
			continue
		}
		m.recordSetupError(fmt.Errorf("bot %d unlock token: %w", botIdx, err))
		return
	}
	if !unlocked {
		return
	}
	m.tokenUnlocked.Add(1)

	// Create character in slot 0 if empty, rotating classes 0..4 (including Warrior = 4).
	if strings.TrimSpace(selChar.MobName[0]) == "" {
		m.charCreateAttempt.Add(1)
		mobClass := int32(botIdx % 5)
		charName := makeCharName(cfg.AccountPrefix, botIdx, mobClass)
		createPkt := encodeCreateCharacter(0, conn.nextTick(), 0, charName, mobClass)
		if err := conn.sendPacket(createPkt, cfg.Timeout); err != nil {
			if ctx.Err() == nil {
				m.recordSetupError(fmt.Errorf("bot %d send create char: %w", botIdx, err))
			}
			return
		}
		_, _, err := waitForOpcode(ctx, conn, cfg.Timeout, opCNFNewCharacter, map[uint16]string{
			opNewCharacterFail: "create character failed",
		}, nil)
		if err != nil {
			if ctx.Err() == nil {
				m.recordSetupError(fmt.Errorf("bot %d create char(%s, class=%d): %w", botIdx, charName, mobClass, err))
			}
			return
		}
		m.charsCreated.Add(1)
		if mobClass == 4 {
			m.warriorsCreate.Add(1)
		}
	}

	// Enter world (slot 0).
	charLoginPkt := encodeCharacterLogin(0, conn.nextTick(), 0)
	if err := conn.sendPacket(charLoginPkt, cfg.Timeout); err != nil {
		if ctx.Err() == nil {
			m.recordSetupError(fmt.Errorf("bot %d send char login: %w", botIdx, err))
		}
		return
	}
	worldResp, _, err := waitForOpcode(ctx, conn, cfg.Timeout, opCNFCharacterLogin, map[uint16]string{
		opCharacterLoginFail: "character login failed",
	}, nil)
	if err != nil {
		if ctx.Err() == nil {
			m.recordSetupError(fmt.Errorf("bot %d enter world: %w", botIdx, err))
		}
		return
	}
	if len(worldResp) < 1060 {
		m.recordSetupError(fmt.Errorf("bot %d short 0x0114 response (%d bytes)", botIdx, len(worldResp)))
		return
	}
	spawnX := int16(binary.LittleEndian.Uint16(worldResp[12:14]))
	spawnY := int16(binary.LittleEndian.Uint16(worldResp[14:16]))
	if spawnX <= 1 || spawnX >= 4094 {
		spawnX = 2100
	}
	if spawnY <= 1 || spawnY >= 4094 {
		spawnY = 2100
	}
	curX, curY := spawnX, spawnY
	clientID := binary.LittleEndian.Uint16(worldResp[1058:1060])
	m.enteredWorld.Add(1)

	// Slight per-bot phase stagger so steady-state ticks don't synchronize into bursts.
	if cfg.Interval > 0 && cfg.Bots > 1 {
		jitter := time.Duration(botIdx%20) * (cfg.Interval / 20)
		if jitter > 0 {
			t := time.NewTimer(jitter)
			select {
			case <-ctx.Done():
				t.Stop()
				return
			case <-t.C:
			}
		}
	}

	var (
		lastMoveTick uint32
		moveDirRight = true
	)

	// Steady-state encrypted 7.69 movement + WYD M round-trip loop.
	for iter := 0; ctx.Err() == nil; iter++ {
		var (
			opLabel        string
			wantOp         uint16
			sendFn         func() error
			onSide         func(raw []byte, hdr protocol.Header) error
			isMoveStep     bool
			isPresetStep   bool
			plannedTargetX int16
			plannedTargetY int16
		)

		switch iter % 5 {
		case 0:
			opLabel = "0x4105"
			wantOp = opSeasonProgress
			sendFn = func() error {
				return conn.sendPacket(encodeSeasonProgress(clientID, conn.nextTick()), cfg.Timeout)
			}
		case 1:
			// Exec_MSG_SkillPresetSync is fire-and-forget on TMSrv (no direct reply),
			// so pipeline 0x4101 immediately followed by 0x4105 barrier to measure real
			// server processing round-trip without timing out.
			opLabel = "0x4101"
			wantOp = opSeasonProgress
			isPresetStep = true
			action := byte((iter / 5) % 2)
			presetIdx := byte((iter / 5) % 3)
			sendFn = func() error {
				if err := conn.sendPacket(encodeSkillPresetSync(clientID, conn.nextTick(), action, presetIdx, "LoadPreset"), cfg.Timeout); err != nil {
					return err
				}
				return conn.sendPacket(encodeSeasonProgress(clientID, conn.nextTick()), cfg.Timeout)
			}
		case 2:
			// Short 1-tile walkable step oscillating between spawnX and spawnX+1.
			// Synchronize ClientTick with server CurrentTime so TMSrv _MSG_Action anti-cheat accepts every step.
			opLabel = "0x036C"
			wantOp = opSeasonProgress
			isMoveStep = true
			route := "6" // +X step
			plannedTargetX = spawnX + 1
			if !moveDirRight {
				route = "4" // -X step back to spawn
				plannedTargetX = spawnX
			}
			plannedTargetY = spawnY
			moveTick := conn.serverTick
			if moveTick == 0 {
				moveTick = conn.nextTick()
			}
			if lastMoveTick != 0 && moveTick < lastMoveTick+1000 {
				moveTick = lastMoveTick + 1000
			}
			if moveTick == skipCheckTick {
				moveTick++
			}
			lastMoveTick = moveTick

			fromX, fromY := curX, curY
			toX, toY := plannedTargetX, plannedTargetY
			onSide = func(raw []byte, hdr protocol.Header) error {
				if hdr.Type == opAction && hdr.ID == clientID {
					if err := validateSteadyResponse(opAction, raw); err != nil {
						return err
					}
					curX = int16(binary.LittleEndian.Uint16(raw[48:50]))
					curY = int16(binary.LittleEndian.Uint16(raw[50:52]))
				}
				return nil
			}
			sendFn = func() error {
				if err := conn.sendPacket(encodeAction(clientID, moveTick, fromX, fromY, toX, toY, route), cfg.Timeout); err != nil {
					return err
				}
				return conn.sendPacket(encodeSeasonProgress(clientID, conn.nextTick()), cfg.Timeout)
			}
		case 3:
			opLabel = "0x4107"
			wantOp = opRoyalArenaQueue
			sendFn = func() error {
				return conn.sendPacket(encodeRoyalArenaQuery(clientID, conn.nextTick()), cfg.Timeout)
			}
		case 4:
			opLabel = "0x4108"
			wantOp = opAutoHuntConfig
			sendFn = func() error {
				return conn.sendPacket(encodeAutoHuntConfig(clientID, conn.nextTick()), cfg.Timeout)
			}
		}

		if isMoveStep {
			m.movesAttempted.Add(1)
		}
		if isPresetStep {
			m.presetsAttempted.Add(1)
		}

		start := time.Now()
		if err := sendFn(); err != nil {
			if ctx.Err() != nil {
				return
			}
			m.disconnectedEarly.Add(1)
			m.recordError(fmt.Errorf("bot %d send %s: %w", botIdx, opLabel, err))
			return
		}
		respRaw, _, err := waitForOpcode(ctx, conn, cfg.Timeout, wantOp, nil, onSide)
		if err != nil {
			if ctx.Err() != nil {
				return
			}
			m.disconnectedEarly.Add(1)
			m.recordError(fmt.Errorf("bot %d recv %s: %w", botIdx, opLabel, err))
			return
		}
		if err := validateSteadyResponse(wantOp, respRaw); err != nil {
			m.disconnectedEarly.Add(1)
			m.recordError(fmt.Errorf("bot %d validate %s: %w", botIdx, opLabel, err))
			return
		}
		elapsed := time.Since(start)
		m.recordSuccess(opLabel, elapsed)
		if isPresetStep {
			m.presetsSucceeded.Add(1)
			m.recordOpcodeOnly("0x4105")
		}
		if isMoveStep {
			m.movesSucceeded.Add(1)
			m.recordOpcodeOnly("0x4105")
			curX, curY = plannedTargetX, plannedTargetY
			moveDirRight = !moveDirRight
		}

		if cfg.Interval > 0 {
			t := time.NewTimer(cfg.Interval)
			select {
			case <-ctx.Done():
				t.Stop()
				return
			case <-t.C:
			}
		}
	}
}

func safeRatio(num, den int64) float64 {
	if den <= 0 {
		return 0
	}
	return round6(float64(num) / float64(den))
}

// Run executes the multi-bot load test against cfg.Target and returns the structured report.
func Run(ctx context.Context, cfg Config) (Report, error) {
	if err := CheckEnvGuard(os.Getenv("OPENWYD_ENV")); err != nil {
		return Report{}, err
	}
	if cfg.Bots <= 0 {
		return Report{}, errors.New("bots must be > 0")
	}
	if cfg.Duration <= 0 {
		return Report{}, errors.New("duration must be > 0")
	}
	if cfg.Timeout <= 0 {
		cfg.Timeout = 10 * time.Second
	}
	if cfg.AccountPrefix == "" {
		cfg.AccountPrefix = "demolgb"
	}
	if len(cfg.AccountPrefix) > maxAccountPrefixLen {
		return Report{}, fmt.Errorf("account-prefix %q exceeds max length %d (must leave room for 4-digit bot id + NUL in 16-byte account name)",
			cfg.AccountPrefix, maxAccountPrefixLen)
	}
	if cfg.Password == "" {
		cfg.Password = "loadtest1"
	}
	if cfg.NumericToken == "" {
		cfg.NumericToken = "123456"
	}
	if cfg.RampUp > cfg.Duration/2 {
		cfg.RampUp = cfg.Duration / 4
	}

	runCtx, cancel := context.WithTimeout(ctx, cfg.Duration)
	defer cancel()

	collector := newMetricsCollector()
	startTime := time.Now()

	var wg sync.WaitGroup
	wg.Add(cfg.Bots)
	for i := 0; i < cfg.Bots; i++ {
		go func(idx int) {
			defer wg.Done()
			runBot(runCtx, cfg, idx, collector)
		}(i)
	}
	wg.Wait()

	elapsed := time.Since(startTime)
	elapsedSec := elapsed.Seconds()
	if elapsedSec <= 0 {
		elapsedSec = 0.001
	}

	collector.mu.Lock()
	latCopy := append([]float64(nil), collector.latenciesMs...)
	opCounts := make(map[string]int64, len(collector.opcodeCounts))
	for k, v := range collector.opcodeCounts {
		opCounts[k] = v
	}
	sampleErrs := append([]string(nil), collector.sampleErrors...)
	collector.mu.Unlock()

	connected := collector.connected.Load()
	loggedIn := collector.loggedIn.Load()
	charAttempted := collector.charCreateAttempt.Load()
	charsCreated := collector.charsCreated.Load()
	enteredWorld := collector.enteredWorld.Load()
	disconnectedEarly := collector.disconnectedEarly.Load()
	movesAttempted := collector.movesAttempted.Load()
	movesSucceeded := collector.movesSucceeded.Load()
	presetsAttempted := collector.presetsAttempted.Load()
	presetsSucceeded := collector.presetsSucceeded.Load()
	totalReqs := collector.totalRequests.Load()
	successReqs := collector.successReqs.Load()
	errCount := collector.errorCount.Load()

	var errRate float64
	if totalReqs > 0 {
		errRate = float64(errCount) / float64(totalReqs)
	}

	charCreateRate := safeRatio(charsCreated, charAttempted)
	if charAttempted == 0 && enteredWorld > 0 {
		// All bots reused pre-existing slot-0 characters with zero creation failures.
		charCreateRate = 1.0
	}

	latStats, rawP99 := computeLatencyStatsExact(latCopy)

	rep := Report{
		Target:                  cfg.Target,
		BotsRequested:           cfg.Bots,
		DurationSec:             round3(cfg.Duration.Seconds()),
		ElapsedSec:              round3(elapsedSec),
		BotsConnected:           int(connected),
		BotsLoggedIn:            int(loggedIn),
		BotsTokenUnlocked:       int(collector.tokenUnlocked.Load()),
		CharCreateAttempted:     int(charAttempted),
		CharsCreated:            int(charsCreated),
		WarriorBotsCreated:      int(collector.warriorsCreate.Load()),
		BotsEnteredWorld:        int(enteredWorld),
		BotsDisconnectedEarly:   int(disconnectedEarly),
		MovesAttempted:          movesAttempted,
		MovesSucceeded:          movesSucceeded,
		PresetSwitchesAttempted: presetsAttempted,
		PresetSwitchesSucceeded: presetsSucceeded,
		StageSuccessRates: StageSuccessRates{
			Connect:      safeRatio(connected, int64(cfg.Bots)),
			Login:        safeRatio(loggedIn, connected),
			CharCreate:   charCreateRate,
			Move:         safeRatio(movesSucceeded, movesAttempted),
			PresetSwitch: safeRatio(presetsSucceeded, presetsAttempted),
		},
		TotalRequests:   totalReqs,
		SuccessRequests: successReqs,
		ErrorCount:      errCount,
		ErrorRate:       round6(errRate),
		ThroughputRPS:   round3(float64(successReqs) / elapsedSec),
		LatencyMs:       latStats,
		OpcodeCounts:    opCounts,
		SampleErrors:    sampleErrs,
		rawP99Ms:        rawP99,
	}

	violations := sloViolations(rep, cfg.MaxP99Ms, cfg.MaxErrorRate)
	rep.SLOGate = SLOResult{
		Passed:       len(violations) == 0,
		MaxP99Ms:     cfg.MaxP99Ms,
		MaxErrorRate: cfg.MaxErrorRate,
		Violations:   violations,
	}
	return rep, nil
}

func writeReportFile(path string, data []byte) error {
	if err := os.MkdirAll(filepath.Dir(path), 0o755); err != nil {
		return err
	}
	return os.WriteFile(path, data, 0o644)
}

func main() {
	if err := CheckEnvGuard(os.Getenv("OPENWYD_ENV")); err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(2)
	}

	var cfg Config
	flag.StringVar(&cfg.Target, "target", "ws://127.0.0.1:8080/ws", "WebSocket (ws://) or TCP (tcp://) target endpoint")
	flag.IntVar(&cfg.Bots, "bots", 100, "Number of concurrent bots")
	flag.DurationVar(&cfg.Duration, "duration", 3*time.Minute, "Total soak duration")
	flag.DurationVar(&cfg.RampUp, "ramp-up", 10*time.Second, "Staggered bot connection ramp-up window")
	flag.DurationVar(&cfg.Interval, "interval", 500*time.Millisecond, "Per-bot request interval in world")
	flag.DurationVar(&cfg.Timeout, "timeout", 10*time.Second, "Per-request network read/write timeout")
	flag.Float64Var(&cfg.MaxP99Ms, "max-p99-ms", 250.0, "Maximum allowed p99 latency in milliseconds")
	flag.Float64Var(&cfg.MaxErrorRate, "max-error-rate", 0.005, "Maximum allowed error rate (0.005 = 0.5%)")
	flag.StringVar(&cfg.AccountPrefix, "account-prefix", "demolgb", "Account username prefix (<= 11 chars; default demolgb for public-demo auto-provisioning)")
	flag.StringVar(&cfg.Password, "password", "loadtest1", "Bot account password")
	flag.StringVar(&cfg.NumericToken, "numeric-token", "123456", "6-digit numeric token for 0xFDE unlock")
	flag.StringVar(&cfg.ReportOut, "report-out", "", "Optional file path to write JSON report")
	flag.Parse()

	ctx, stop := signal.NotifyContext(context.Background(), syscall.SIGINT, syscall.SIGTERM)
	defer stop()

	rep, err := Run(ctx, cfg)
	if err != nil {
		fmt.Fprintf(os.Stderr, "loadgen error: %v\n", err)
		os.Exit(1)
	}

	encoded, err := json.MarshalIndent(rep, "", "  ")
	if err != nil {
		fmt.Fprintf(os.Stderr, "marshal report: %v\n", err)
		os.Exit(1)
	}
	encoded = append(encoded, '\n')
	_, _ = io.Writer(os.Stdout).Write(encoded)

	if cfg.ReportOut != "" {
		if err := writeReportFile(cfg.ReportOut, encoded); err != nil {
			fmt.Fprintf(os.Stderr, "write report %s: %v\n", cfg.ReportOut, err)
			os.Exit(1)
		}
	}

	if err := EvaluateSLO(rep, cfg.MaxP99Ms, cfg.MaxErrorRate); err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
}
