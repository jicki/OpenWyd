package guild

import (
	"context"
	"errors"
	"fmt"

	"openwyd/server-go/internal/protocol"
	"openwyd/server-go/internal/savefmt"
	"openwyd/server-go/internal/store"
)

var (
	// ErrInvalidRequest indicates missing or invalid guild domain parameters.
	ErrInvalidRequest = errors.New("guild: invalid request")
	// ErrInvalidDiplomacy indicates an invalid ally/war/siege_owner relation request.
	ErrInvalidDiplomacy = errors.New("guild: invalid diplomacy relation")
)

// Store is the persistence contract required by the guild & ranking domain.
// *store.Repository satisfies this interface.
type Store interface {
	UpsertGuild(ctx context.Context, entry savefmt.GuildInfoEntry, name string) error
	GetGuild(ctx context.Context, guildID uint16) (*savefmt.GuildInfoEntry, error)
	LoadGuildTable(ctx context.Context) ([]savefmt.GuildInfoEntry, error)
	UpsertGuildRelation(ctx context.Context, guildID, targetGuildID uint16, relationType string, metadata map[string]any) error
	ListGuildRelations(ctx context.Context, guildID uint16) ([]store.GuildRelation, error)
	UpsertRanking(ctx context.Context, entry store.RankingEntry) error
	ListRankings(ctx context.Context, category string, serverID int, limit int) ([]store.RankingEntry, error)
}

var _ Store = (*store.Repository)(nil)

// GuildDiplomacyCommand represents a guild ally, war, or siege_owner update.
type GuildDiplomacyCommand struct {
	GuildID       uint16
	TargetGuildID uint16
	RelationType  string // "ally", "war", or "siege_owner"
	Metadata      map[string]any
}

// GuildSummary aggregates a guild's binary-compatible info and diplomatic relations.
type GuildSummary struct {
	Entry     savefmt.GuildInfoEntry
	Relations []store.GuildRelation
}

// Service defines the modular guild & ranking domain boundary.
type Service interface {
	GetGuildSummary(ctx context.Context, guildID uint16) (*GuildSummary, error)
	SyncGuildInfoPacket(ctx context.Context, pkt protocol.GuildInfoPacket, name string) error
	SetDiplomacy(ctx context.Context, cmd GuildDiplomacyCommand) error
	RecordRanking(ctx context.Context, entry store.RankingEntry) error
	ListRankings(ctx context.Context, category string, serverID int, limit int) ([]store.RankingEntry, error)
}

// DefaultService implements Service on top of Store.
type DefaultService struct {
	store Store
}

var _ Service = (*DefaultService)(nil)

// NewService constructs a DefaultService backed by st.
func NewService(st Store) *DefaultService {
	return &DefaultService{store: st}
}

// GetGuildSummary loads a guild entry and all of its diplomatic relations.
func (s *DefaultService) GetGuildSummary(ctx context.Context, guildID uint16) (*GuildSummary, error) {
	if s == nil || s.store == nil {
		return nil, fmt.Errorf("%w: guild store is nil", ErrInvalidRequest)
	}
	if guildID == 0 {
		return nil, fmt.Errorf("%w: guild_id must be > 0", ErrInvalidRequest)
	}
	entry, err := s.store.GetGuild(ctx, guildID)
	if err != nil {
		return nil, err
	}
	rels, err := s.store.ListGuildRelations(ctx, guildID)
	if err != nil {
		return nil, err
	}
	return &GuildSummary{
		Entry:     *entry,
		Relations: rels,
	}, nil
}

// SyncGuildInfoPacket persists a 7.69 _MSG_GuildInfo (0x0E13) packet into Store.
func (s *DefaultService) SyncGuildInfoPacket(ctx context.Context, pkt protocol.GuildInfoPacket, name string) error {
	if s == nil || s.store == nil {
		return fmt.Errorf("%w: guild store is nil", ErrInvalidRequest)
	}
	if pkt.Guild <= 0 || pkt.Guild > 0xFFFF {
		return fmt.Errorf("%w: guild id %d out of range", ErrInvalidRequest, pkt.Guild)
	}
	entry := savefmt.GuildInfoEntry{
		GuildID:       uint16(pkt.Guild),
		Fame:          pkt.GuildInfo.Fame,
		SubLeaderName: pkt.GuildInfo.SubLeaderName,
		Clan:          pkt.GuildInfo.Clan,
		Citizen:       pkt.GuildInfo.Citizen,
		Sub1:          pkt.GuildInfo.Sub1,
		Sub2:          pkt.GuildInfo.Sub2,
		Sub3:          pkt.GuildInfo.Sub3,
		Nivel:         pkt.GuildInfo.Nivel,
	}
	return s.store.UpsertGuild(ctx, entry, name)
}

// SetDiplomacy validates and persists a guild ally/war/siege_owner relation.
func (s *DefaultService) SetDiplomacy(ctx context.Context, cmd GuildDiplomacyCommand) error {
	if s == nil || s.store == nil {
		return fmt.Errorf("%w: guild store is nil", ErrInvalidRequest)
	}
	if cmd.GuildID == 0 || cmd.TargetGuildID == 0 || cmd.GuildID == cmd.TargetGuildID {
		return fmt.Errorf("%w: guild_id=%d target_guild_id=%d", ErrInvalidDiplomacy, cmd.GuildID, cmd.TargetGuildID)
	}
	switch cmd.RelationType {
	case "ally", "war", "siege_owner":
	default:
		return fmt.Errorf("%w: unsupported relation_type %q", ErrInvalidDiplomacy, cmd.RelationType)
	}
	return s.store.UpsertGuildRelation(ctx, cmd.GuildID, cmd.TargetGuildID, cmd.RelationType, cmd.Metadata)
}

// RecordRanking upserts a leaderboard entry.
func (s *DefaultService) RecordRanking(ctx context.Context, entry store.RankingEntry) error {
	if s == nil || s.store == nil {
		return fmt.Errorf("%w: guild store is nil", ErrInvalidRequest)
	}
	return s.store.UpsertRanking(ctx, entry)
}

// ListRankings retrieves top-N leaderboard entries for category and serverID.
func (s *DefaultService) ListRankings(ctx context.Context, category string, serverID int, limit int) ([]store.RankingEntry, error) {
	if s == nil || s.store == nil {
		return nil, fmt.Errorf("%w: guild store is nil", ErrInvalidRequest)
	}
	return s.store.ListRankings(ctx, category, serverID, limit)
}
