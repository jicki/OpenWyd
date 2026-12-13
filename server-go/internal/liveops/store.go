package liveops

import (
	"context"
	"time"

	"openwyd/server-go/internal/store"
)

// Store defines the minimal persistence contract required by ConfigCenter and Service.
// It is satisfied by *store.Repository (verified at compile time below).
type Store interface {
	GetLiveOpsConfig(ctx context.Context, configKey string) (*store.LiveOpsConfigRecord, error)
	UpsertLiveOpsConfig(ctx context.Context, configKey string, payloadJSON []byte, updatedBy string) (*store.LiveOpsConfigRecord, error)

	CreateAnnouncement(ctx context.Context, ann store.LiveOpsAnnouncement) (*store.LiveOpsAnnouncement, error)
	UpdateAnnouncement(ctx context.Context, ann store.LiveOpsAnnouncement) (*store.LiveOpsAnnouncement, error)
	DeleteAnnouncement(ctx context.Context, id int64) error
	ListAnnouncements(ctx context.Context, includeInactive bool, limit int) ([]store.LiveOpsAnnouncement, error)
	ListActiveAnnouncements(ctx context.Context, now time.Time, serverID int) ([]store.LiveOpsAnnouncement, error)

	CreateLiveOpsEvent(ctx context.Context, ev store.LiveOpsEvent) (*store.LiveOpsEvent, error)
	UpdateLiveOpsEvent(ctx context.Context, ev store.LiveOpsEvent) (*store.LiveOpsEvent, error)
	DeleteLiveOpsEvent(ctx context.Context, id int64) error
	ListLiveOpsEvents(ctx context.Context, includeInactive bool, limit int) ([]store.LiveOpsEvent, error)
	ListActiveLiveOpsEvents(ctx context.Context, now time.Time, serverID int) ([]store.LiveOpsEvent, error)

	CreateLiveOpsMail(ctx context.Context, mail store.LiveOpsMail) (*store.LiveOpsMail, error)
	ListCharacterMails(ctx context.Context, charID int64, now time.Time, limit int) ([]store.MailView, int, error)
	MarkMailRead(ctx context.Context, charID, mailID int64) error
	ClaimCharacterMail(ctx context.Context, charID, mailID int64, freeCarrySlots int) (*store.MailClaimResult, error)
	DeleteCharacterMail(ctx context.Context, charID, mailID int64) error

	GetSettlementByKey(ctx context.Context, settlementKey string) (*store.LiveOpsSettlement, error)
	ListSettlements(ctx context.Context, limit int) ([]store.LiveOpsSettlement, error)
	RecordSettlement(ctx context.Context, rec store.LiveOpsSettlement) (*store.LiveOpsSettlement, error)

	ListGuildMemberCharacterIDs(ctx context.Context, guildID uint16) ([]int64, *int64, error)
	ListTopCharactersByLevel(ctx context.Context, serverID int, limit int) ([]store.RankingEntry, error)
	ListArenaWinStandings(ctx context.Context, startsAt, endsAt time.Time, limit int) ([]store.ArenaWinStanding, error)
	ListGuildStandings(ctx context.Context, limit int) ([]store.GuildStanding, error)
	ReplaceRankingsCategory(ctx context.Context, category string, serverID int, entries []store.RankingEntry) error
	ListRankings(ctx context.Context, category string, serverID int, limit int) ([]store.RankingEntry, error)
	UpsertGuildRelation(ctx context.Context, guildID, targetGuildID uint16, relationType string, metadata map[string]any) error

	GetActiveSeasonConfig(ctx context.Context) (*store.SeasonConfig, error)
	InsertAdminAuditLog(ctx context.Context, entry store.AdminAuditLog) error
}

var _ Store = (*store.Repository)(nil)
