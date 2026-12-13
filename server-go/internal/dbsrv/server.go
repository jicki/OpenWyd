package dbsrv

import (
	"context"
	"errors"
	"fmt"
	"io"
	"log"
	"net"
	"strings"
	"sync"
	"sync/atomic"
	"time"

	"github.com/prometheus/client_golang/prometheus"

	"openwyd/server-go/internal/protocol"
	"openwyd/server-go/internal/savefmt"
	"openwyd/server-go/internal/store"
)

// Store is the persistence contract required by the Go DBServer and sidecar HTTP API.
// *store.Repository satisfies this interface.
type Store interface {
	GetAccountByUsername(ctx context.Context, username string) (*store.AccountRecord, error)
	RegisterAccount(ctx context.Context, username, password, numericPassword string) (int64, error)
	ChangePassword(ctx context.Context, username, oldPassword, newPassword, numericPassword string) error
	UpdateNumericTokenHash(ctx context.Context, username, numericPassword string) (string, error)
	AcquireLoginLock(ctx context.Context, username string, serverID int) (bool, error)
	ReleaseLoginLock(ctx context.Context, username string) error
	VerifyAndUpgradePassword(ctx context.Context, username, plain string) (bool, error)
	SaveAccountSnapshot(ctx context.Context, acc *savefmt.AccountFile) error
	LoadAccountSnapshot(ctx context.Context, username string) (*savefmt.AccountFile, error)
	GetCharacterByName(ctx context.Context, name string) (*store.CharacterRecord, error)
	SoftDeleteCharacter(ctx context.Context, accountID int64, slot int16) error
	UpsertGuild(ctx context.Context, entry savefmt.GuildInfoEntry, name string) error
	LoadGuildTable(ctx context.Context) ([]savefmt.GuildInfoEntry, error)
	UpsertGuildRelation(ctx context.Context, guildID, targetGuildID uint16, relationType string, metadata map[string]any) error
	UpsertRanking(ctx context.Context, entry store.RankingEntry) error

	UpsertSkillPreset(ctx context.Context, charID int64, preset store.SkillPreset) error
	ListSkillPresets(ctx context.Context, charID int64) ([]store.SkillPreset, error)
	RecordEnhanceTransfer(ctx context.Context, rec store.EnhanceTransferRecord) error
	ListEnhanceTransfers(ctx context.Context, charID int64, limit int) ([]store.EnhanceTransferRecord, error)
	UpsertSeasonProgress(ctx context.Context, prog store.SeasonProgress) error
	GetSeasonProgress(ctx context.Context, seasonID string, accountID int64) (*store.SeasonProgress, error)
	ResolveSession(ctx context.Context, username string, slot int16, seasonID string) (*store.ResolvedSession, error)

	GetKefraState(ctx context.Context) (*store.KefraState, error)
	UpsertKefraState(ctx context.Context, state store.KefraState) error
	RecordRoyalArenaResult(ctx context.Context, rec store.RoyalArenaResult) (int64, error)
	ListRoyalArenaResults(ctx context.Context, limit int) ([]store.RoyalArenaResult, error)
	GetActiveSeasonConfig(ctx context.Context) (*store.SeasonConfig, error)

	GetAdminSummaryCounts(ctx context.Context) (store.AdminSummaryCounts, error)
	SetAccountBlocked(ctx context.Context, username string, blocked bool, reason, actor string) (*store.AccountRecord, error)
	ListItemAuditLogs(ctx context.Context, characterID int64, limit int) ([]store.ItemAuditLog, error)
	ListAdminAuditLogs(ctx context.Context, limit int) ([]store.AdminAuditLog, error)
	SetActiveSeasonConfig(ctx context.Context, cfg store.SeasonConfig, actor, reason string) (*store.SeasonConfig, error)

	GetActiveQuestState(ctx context.Context, catalog *store.QuestCatalog, characterID int64) (*store.QuestStateView, int, error)
	ApplyQuestEvent(ctx context.Context, catalog *store.QuestCatalog, characterID int64, eventType string, delta, absoluteValue int32) (*store.QuestStateView, int, bool, error)
	ClaimQuestReward(ctx context.Context, catalog *store.QuestCatalog, characterID int64, questID int32) (*store.QuestClaimResult, error)
	ValidateQuestWarp(ctx context.Context, catalog *store.QuestCatalog, characterID int64, questID int32) (int32, int32, error)
	RecordFunnelEvent(ctx context.Context, ev store.FunnelEvent) error
}

var _ Store = (*store.Repository)(nil)

// Config controls DBServer runtime options.
type Config struct {
	ServerGroup int32
	Sapphire    int32
	PublicDemo  bool
	Logger      *log.Logger
	HealthCheck func(ctx context.Context) error
}

type sessionKey struct {
	connID   int
	clientID uint16
}

type activeSession struct {
	connID     int
	clientID   uint16
	account    *savefmt.AccountFile
	slot       int
	securePass int
	mac        [4]uint32
}

type gameConn struct {
	id      int
	conn    net.Conn
	writeMu sync.Mutex
	keySeq  atomic.Uint32
}

func (gc *gameConn) sendRaw(raw []byte) error {
	keyIdx := byte(gc.keySeq.Add(1) & 0xFF)
	frame, err := protocol.EncodeFrame(raw, keyIdx)
	if err != nil {
		return err
	}
	gc.writeMu.Lock()
	defer gc.writeMu.Unlock()
	_, err = gc.conn.Write(frame)
	return err
}

// Server implements the 7.69 CPSock TCP DBServer (:7514) backed by PostgreSQL.
type Server struct {
	store  Store
	cfg    Config
	logger *log.Logger

	metricsRegistry *prometheus.Registry
	packetsTotal    *prometheus.CounterVec
	packetDuration  *prometheus.HistogramVec
	activeConns     prometheus.Gauge
	activeSessions  prometheus.Gauge

	mu           sync.RWMutex
	conns        map[int]*gameConn
	sessions     map[sessionKey]*activeSession
	byAccount    map[string]sessionKey // uppercase account -> sessionKey
	guildWar     map[uint16]uint16
	guildAlly    map[uint16]uint16
	guildInfo    map[uint16]protocol.GuildInfo
	chargedGuild [protocol.MaxServer][protocol.MaxGuildZone]int32
	nextConnID   int
	closed       bool
	listeners    []net.Listener
}

// NewServer constructs a DBServer instance with its own Prometheus registry.
func NewServer(st Store, cfg Config) *Server {
	if cfg.Sapphire <= 0 {
		cfg.Sapphire = 4
	}
	logger := cfg.Logger
	if logger == nil {
		logger = log.Default()
	}

	reg := prometheus.NewRegistry()
	packetsTotal := prometheus.NewCounterVec(
		prometheus.CounterOpts{
			Name: "openwyd_dbsrv_packets_total",
			Help: "Total number of 7.69 DBServer packets processed by opcode and status.",
		},
		[]string{"opcode", "status"},
	)
	packetDuration := prometheus.NewHistogramVec(
		prometheus.HistogramOpts{
			Name:    "openwyd_dbsrv_packet_duration_seconds",
			Help:    "Latency of 7.69 DBServer packet handlers in seconds.",
			Buckets: prometheus.DefBuckets,
		},
		[]string{"opcode"},
	)
	activeConns := prometheus.NewGauge(prometheus.GaugeOpts{
		Name: "openwyd_dbsrv_active_connections",
		Help: "Number of active TMSrv TCP connections to DBServer.",
	})
	activeSessions := prometheus.NewGauge(prometheus.GaugeOpts{
		Name: "openwyd_dbsrv_active_sessions",
		Help: "Number of active logged-in account sessions held by DBServer.",
	})
	reg.MustRegister(packetsTotal, packetDuration, activeConns, activeSessions)

	return &Server{
		store:           st,
		cfg:             cfg,
		logger:          logger,
		metricsRegistry: reg,
		packetsTotal:    packetsTotal,
		packetDuration:  packetDuration,
		activeConns:     activeConns,
		activeSessions:  activeSessions,
		conns:           make(map[int]*gameConn),
		sessions:        make(map[sessionKey]*activeSession),
		byAccount:       make(map[string]sessionKey),
		guildWar:        make(map[uint16]uint16),
		guildAlly:       make(map[uint16]uint16),
		guildInfo:       make(map[uint16]protocol.GuildInfo),
	}
}

// Registry returns the Prometheus registry used by this DBServer.
func (s *Server) Registry() *prometheus.Registry {
	return s.metricsRegistry
}

// ActiveSessionCount returns the number of currently active logged-in account sessions.
func (s *Server) ActiveSessionCount() int {
	if s == nil {
		return 0
	}
	s.mu.RLock()
	defer s.mu.RUnlock()
	return len(s.sessions)
}

// KickOnlineAccount immediately sends OpDBSavingQuit (7.69 MSG_DBSavingQuit)
// to the TMSrv connection holding the active session for accountName.
// mode=0 reports duplicate login; mode=1 reports disabled/banned account (_NN_Disabled_Account).
// Returns true if an active session existed and the eviction packet was delivered to its TMSrv socket.
func (s *Server) KickOnlineAccount(accountName string, mode int32) bool {
	if s == nil {
		return false
	}
	upper := strings.ToUpper(strings.TrimSpace(accountName))
	if upper == "" {
		return false
	}

	s.mu.RLock()
	key, ok := s.byAccount[upper]
	if !ok {
		s.mu.RUnlock()
		return false
	}
	gc := s.conns[key.connID]
	s.mu.RUnlock()

	if gc == nil {
		return false
	}

	raw := protocol.EncodeDBSavingQuit(protocol.DBSavingQuitPacket{
		Header:      protocol.Header{Type: protocol.OpDBSavingQuit, ID: key.clientID},
		AccountName: upper,
		Mode:        mode,
	})
	if err := gc.sendRaw(raw); err != nil {
		s.logger.Printf("[dbsrv] kick online account %q conn=%d client=%d: %v", upper, key.connID, key.clientID, err)
		return false
	}
	return true
}

// RecordPacketMetric records a packet count and duration sample for Prometheus.
func (s *Server) RecordPacketMetric(opcode, status string, durationSeconds float64) {
	s.packetsTotal.WithLabelValues(opcode, status).Inc()
	s.packetDuration.WithLabelValues(opcode).Observe(durationSeconds)
}

// PreloadGuilds loads persisted GuildInfo entries from the store into memory.
func (s *Server) PreloadGuilds(ctx context.Context) error {
	entries, err := s.store.LoadGuildTable(ctx)
	if err != nil {
		return err
	}
	s.mu.Lock()
	defer s.mu.Unlock()
	for _, e := range entries {
		if e.Citizen != 0 || e.Fame != 0 || e.Clan != 0 || e.Nivel != 0 {
			s.guildInfo[e.GuildID] = protocol.GuildInfo{
				Fame:          e.Fame,
				SubLeaderName: e.SubLeaderName,
				Clan:          e.Clan,
				Citizen:       e.Citizen,
				Sub1:          e.Sub1,
				Sub2:          e.Sub2,
				Sub3:          e.Sub3,
				Nivel:         e.Nivel,
			}
		}
	}
	return nil
}

// Serve accepts incoming TMSrv CPSock connections on ln until Close is called.
func (s *Server) Serve(ln net.Listener) error {
	s.mu.Lock()
	if s.closed {
		s.mu.Unlock()
		return net.ErrClosed
	}
	s.listeners = append(s.listeners, ln)
	s.mu.Unlock()

	for {
		conn, err := ln.Accept()
		if err != nil {
			s.mu.RLock()
			closed := s.closed
			s.mu.RUnlock()
			if closed || errors.Is(err, net.ErrClosed) {
				return nil
			}
			s.logger.Printf("[dbsrv] accept error: %v", err)
			continue
		}
		go s.handleConn(conn)
	}
}

// Close shuts down listeners and closes active TMSrv connections.
func (s *Server) Close() error {
	s.mu.Lock()
	if s.closed {
		s.mu.Unlock()
		return nil
	}
	s.closed = true
	listeners := append([]net.Listener(nil), s.listeners...)
	conns := make([]*gameConn, 0, len(s.conns))
	for _, gc := range s.conns {
		conns = append(conns, gc)
	}
	s.mu.Unlock()

	var firstErr error
	for _, ln := range listeners {
		if err := ln.Close(); err != nil && !errors.Is(err, net.ErrClosed) && firstErr == nil {
			firstErr = err
		}
	}
	for _, gc := range conns {
		_ = gc.conn.Close()
	}
	return firstErr
}

func (s *Server) handleConn(conn net.Conn) {
	defer conn.Close()

	s.mu.Lock()
	connID := s.nextConnID
	s.nextConnID++
	gc := &gameConn{id: connID, conn: conn}
	s.conns[connID] = gc
	s.activeConns.Set(float64(len(s.conns)))
	s.mu.Unlock()

	defer s.cleanupConn(connID)

	// Mirror C++ DBSrv Server.cpp:1318-1331: send _MSG_DBSetIndex and initial guild state.
	setIdx := protocol.EncodeStandardParm3(
		protocol.Header{Type: protocol.OpDBSetIndex, ID: 0},
		s.cfg.ServerGroup,
		s.cfg.Sapphire,
		int32(connID%protocol.MaxServer),
	)
	if err := gc.sendRaw(setIdx); err != nil {
		s.logger.Printf("[dbsrv] conn=%d send initial DBSetIndex: %v", connID, err)
		return
	}
	s.sendInitialGuildState(gc)

	sr := protocol.NewStreamReader()
	for {
		raw, err := sr.ReadPacket(conn)
		if err != nil {
			if !errors.Is(err, io.EOF) && !errors.Is(err, net.ErrClosed) {
				s.logger.Printf("[dbsrv] conn=%d read packet error: %v", connID, err)
			}
			return
		}
		ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
		s.dispatchPacket(ctx, gc, raw)
		cancel()
	}
}

func (s *Server) sendInitialGuildState(gc *gameConn) {
	s.mu.RLock()
	guilds := make(map[uint16]protocol.GuildInfo, len(s.guildInfo))
	for id, g := range s.guildInfo {
		if g.Citizen != 0 {
			guilds[id] = g
		}
	}
	wars := make(map[uint16]uint16, len(s.guildWar))
	for g, target := range s.guildWar {
		if target != 0 {
			wars[g] = target
		}
	}
	allies := make(map[uint16]uint16, len(s.guildAlly))
	for g, target := range s.guildAlly {
		if target != 0 {
			allies[g] = target
		}
	}
	s.mu.RUnlock()

	for id, g := range guilds {
		raw, err := protocol.EncodeGuildInfo(protocol.GuildInfoPacket{
			Header:    protocol.Header{Type: protocol.OpGuildInfo, ID: 0},
			Guild:     int32(id),
			GuildInfo: g,
		})
		if err == nil {
			_ = gc.sendRaw(raw)
		}
	}
	for g, target := range wars {
		_ = gc.sendRaw(protocol.EncodeStandardParm2(
			protocol.Header{Type: protocol.OpWar, ID: 0},
			int32(g),
			int32(target),
		))
	}
	for g, target := range allies {
		_ = gc.sendRaw(protocol.EncodeStandardParm2(
			protocol.Header{Type: protocol.OpGuildAlly, ID: 0},
			int32(g),
			int32(target),
		))
	}
}

func (s *Server) cleanupConn(connID int) {
	var accountsToUnlock []string
	s.mu.Lock()
	delete(s.conns, connID)
	for key, sess := range s.sessions {
		if key.connID == connID {
			upper := sess.account.Info.AccountName
			delete(s.sessions, key)
			if cur, ok := s.byAccount[upper]; ok && cur == key {
				delete(s.byAccount, upper)
				accountsToUnlock = append(accountsToUnlock, upper)
			}
		}
	}
	s.activeConns.Set(float64(len(s.conns)))
	s.activeSessions.Set(float64(len(s.sessions)))
	s.mu.Unlock()

	for _, acc := range accountsToUnlock {
		ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
		if err := s.store.ReleaseLoginLock(ctx, acc); err != nil && !errors.Is(err, store.ErrNotFound) {
			s.logger.Printf("[dbsrv] cleanup release lock %q: %v", acc, err)
		}
		cancel()
	}
}

func (s *Server) broadcastRaw(raw []byte) {
	s.mu.RLock()
	conns := make([]*gameConn, 0, len(s.conns))
	for _, gc := range s.conns {
		conns = append(conns, gc)
	}
	s.mu.RUnlock()

	for _, gc := range conns {
		if err := gc.sendRaw(raw); err != nil {
			s.logger.Printf("[dbsrv] broadcast to conn=%d error: %v", gc.id, err)
		}
	}
}

func formatOpcode(op uint16) string {
	return fmt.Sprintf("0x%04x", op)
}
