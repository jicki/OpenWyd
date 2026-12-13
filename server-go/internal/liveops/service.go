package liveops

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"strings"
	"sync"
	"time"

	"openwyd/server-go/internal/store"
)

const (
	defaultMailListLimit = 50
	defaultRankingLimit  = 50
	maxRankingLimit      = 200
	defaultMailSender    = "系统管理员"
)

// RuntimeConfig is the compact operational snapshot polled by TMSrv and internal services.
type RuntimeConfig struct {
	ConfigVersion        int64                       `json:"config_version"`
	ActiveSeason         *store.SeasonConfig         `json:"active_season,omitempty"`
	ExpMultiplier        float64                     `json:"exp_multiplier"`
	DropMultiplier       float64                     `json:"drop_multiplier"`
	MarqueeAnnouncements []store.LiveOpsAnnouncement `json:"marquee_announcements"`
}

// PublicFeed aggregates active announcements, live-ops events, and active season metadata for web/client portals.
type PublicFeed struct {
	ConfigVersion int64                       `json:"config_version"`
	ActiveSeason  *store.SeasonConfig         `json:"active_season,omitempty"`
	Announcements []store.LiveOpsAnnouncement `json:"announcements"`
	Events        []store.LiveOpsEvent        `json:"events"`
}

// RankingRow is the unified public leaderboard row returned across level, arena, and guild categories.
type RankingRow struct {
	Rank        int32  `json:"rank"`
	Category    string `json:"category"`
	CharacterID *int64 `json:"character_id,omitempty"`
	GuildID     uint16 `json:"guild_id,omitempty"`
	Name        string `json:"name"`
	ClassID     int16  `json:"class_id,omitempty"`
	Level       int32  `json:"level"`
	Score       int64  `json:"score"`
	MemberCount int32  `json:"member_count,omitempty"`
}

// SendMailRequest carries GM mail delivery parameters.
type SendMailRequest struct {
	IdempotencyKey     string               `json:"idempotency_key"`
	ServerID           int                  `json:"server_id"`
	Scope              string               `json:"scope"`
	TargetCharacterID  *int64               `json:"target_character_id,omitempty"`
	TargetAccountID    *int64               `json:"target_account_id,omitempty"`
	SenderName         string               `json:"sender_name,omitempty"`
	Title              string               `json:"title"`
	Body               string               `json:"body"`
	Attachments        store.MailAttachment `json:"attachments"`
	StartsAt           time.Time            `json:"starts_at,omitempty"`
	ExpiresAt          time.Time            `json:"expires_at,omitempty"`
	AllowNewCharacters bool                 `json:"allow_new_characters,omitempty"`
}

// SettlementRewardTier defines a rank-range reward tier for arena and level ranking settlements.
type SettlementRewardTier struct {
	MinRank    int32                `json:"min_rank"`
	MaxRank    int32                `json:"max_rank"`
	Title      string               `json:"title,omitempty"`
	Body       string               `json:"body,omitempty"`
	Attachment store.MailAttachment `json:"attachment"`
}

// GuildSiegeSettlementRequest carries parameters for idempotent guild siege reward settlement.
type GuildSiegeSettlementRequest struct {
	SettlementKey        string                `json:"settlement_key"`
	ServerID             int                   `json:"server_id"`
	SeasonID             int32                 `json:"season_id"`
	WinnerGuildID        uint16                `json:"winner_guild_id"`
	PreviousOwnerGuildID uint16                `json:"previous_owner_guild_id,omitempty"`
	MemberReward         *store.MailAttachment `json:"member_reward,omitempty"`
	LeaderBonus          *store.MailAttachment `json:"leader_bonus,omitempty"`
	MailTitle            string                `json:"mail_title,omitempty"`
	MailBody             string                `json:"mail_body,omitempty"`
}

// ArenaSettlementRequest carries parameters for idempotent Royal Arena season settlement.
type ArenaSettlementRequest struct {
	SettlementKey string                 `json:"settlement_key"`
	ServerID      int                    `json:"server_id"`
	SeasonID      int32                  `json:"season_id"`
	StartsAt      time.Time              `json:"starts_at"`
	EndsAt        time.Time              `json:"ends_at"`
	TopLimit      int                    `json:"top_limit,omitempty"`
	Tiers         []SettlementRewardTier `json:"tiers,omitempty"`
}

// LevelRankingSettlementRequest carries parameters for idempotent level leaderboard settlement.
type LevelRankingSettlementRequest struct {
	SettlementKey string                 `json:"settlement_key"`
	ServerID      int                    `json:"server_id"`
	SeasonID      int32                  `json:"season_id"`
	TopLimit      int                    `json:"top_limit,omitempty"`
	Tiers         []SettlementRewardTier `json:"tiers,omitempty"`
}

// Service orchestrates live-ops runtime config, public feeds/rankings, mail, announcements, events, and settlements.
type Service struct {
	store    Store
	cc       *ConfigCenter
	now      func() time.Time
	settleMu sync.Mutex
}

// NewService constructs a live-ops domain Service backed by st and cc.
func NewService(st Store, cc *ConfigCenter) *Service {
	return &Service{
		store: st,
		cc:    cc,
		now:   func() time.Time { return time.Now().UTC() },
	}
}

func (s *Service) currentTime() time.Time {
	if s != nil && s.now != nil {
		return s.now().UTC()
	}
	return time.Now().UTC()
}

func (s *Service) configVersion() int64 {
	if s != nil && s.cc != nil {
		return s.cc.Version()
	}
	return 0
}

func (s *Service) bumpVersion() {
	if s != nil && s.cc != nil {
		s.cc.BumpVersion()
	}
}

func normalizeActor(actor string) string {
	actor = strings.TrimSpace(actor)
	if actor == "" {
		return "admin"
	}
	return actor
}

func extractFloat64(m map[string]any, key string) (float64, bool) {
	if len(m) == 0 {
		return 0, false
	}
	raw, ok := m[key]
	if !ok || raw == nil {
		return 0, false
	}
	switch v := raw.(type) {
	case float64:
		return v, true
	case float32:
		return float64(v), true
	case int:
		return float64(v), true
	case int32:
		return float64(v), true
	case int64:
		return float64(v), true
	case json.Number:
		f, err := v.Float64()
		if err != nil {
			return 0, false
		}
		return f, true
	default:
		return 0, false
	}
}

// GetRuntimeConfig computes the active live-ops runtime snapshot (multipliers take max across overlapping
// active events and clamp to [1.0, 5.0]).
func (s *Service) GetRuntimeConfig(ctx context.Context) (*RuntimeConfig, error) {
	if s == nil || s.store == nil {
		return nil, fmt.Errorf("%w: liveops store is nil", store.ErrInvalidArgument)
	}
	now := s.currentTime()

	season, err := s.store.GetActiveSeasonConfig(ctx)
	if err != nil && !errors.Is(err, store.ErrNotFound) {
		return nil, err
	}
	if errors.Is(err, store.ErrNotFound) {
		season = nil
	}

	events, err := s.store.ListActiveLiveOpsEvents(ctx, now, 0)
	if err != nil {
		return nil, err
	}
	expMult := 1.0
	dropMult := 1.0
	for _, ev := range events {
		if v, ok := extractFloat64(ev.Config, "exp_multiplier"); ok {
			if v > expMult {
				expMult = v
			}
		} else if ev.EventType == "double_exp" && 2.0 > expMult {
			expMult = 2.0
		}
		if v, ok := extractFloat64(ev.Config, "drop_multiplier"); ok {
			if v > dropMult {
				dropMult = v
			}
		} else if ev.EventType == "double_drop" && 2.0 > dropMult {
			dropMult = 2.0
		}
	}
	expMult = store.NormalizeMultiplier(expMult)
	dropMult = store.NormalizeMultiplier(dropMult)

	anns, err := s.store.ListActiveAnnouncements(ctx, now, 0)
	if err != nil {
		return nil, err
	}
	marquees := make([]store.LiveOpsAnnouncement, 0)
	for _, a := range anns {
		if a.Category == "marquee" {
			marquees = append(marquees, a)
		}
	}

	return &RuntimeConfig{
		ConfigVersion:        s.configVersion(),
		ActiveSeason:         season,
		ExpMultiplier:        expMult,
		DropMultiplier:       dropMult,
		MarqueeAnnouncements: marquees,
	}, nil
}

// GetPublicFeed returns active announcements, active events, and active season metadata.
func (s *Service) GetPublicFeed(ctx context.Context) (*PublicFeed, error) {
	if s == nil || s.store == nil {
		return nil, fmt.Errorf("%w: liveops store is nil", store.ErrInvalidArgument)
	}
	now := s.currentTime()

	season, err := s.store.GetActiveSeasonConfig(ctx)
	if err != nil && !errors.Is(err, store.ErrNotFound) {
		return nil, err
	}
	if errors.Is(err, store.ErrNotFound) {
		season = nil
	}

	anns, err := s.store.ListActiveAnnouncements(ctx, now, 0)
	if err != nil {
		return nil, err
	}
	if anns == nil {
		anns = []store.LiveOpsAnnouncement{}
	}

	events, err := s.store.ListActiveLiveOpsEvents(ctx, now, 0)
	if err != nil {
		return nil, err
	}
	if events == nil {
		events = []store.LiveOpsEvent{}
	}

	return &PublicFeed{
		ConfigVersion: s.configVersion(),
		ActiveSeason:  season,
		Announcements: anns,
		Events:        events,
	}, nil
}

// GetPublicRankings returns leaderboard rows for category ("level", "arena", or "guild").
func (s *Service) GetPublicRankings(ctx context.Context, category string, limit int) ([]RankingRow, error) {
	if s == nil || s.store == nil {
		return nil, fmt.Errorf("%w: liveops store is nil", store.ErrInvalidArgument)
	}
	cat := strings.ToLower(strings.TrimSpace(category))
	if limit <= 0 {
		limit = defaultRankingLimit
	}
	if limit > maxRankingLimit {
		limit = maxRankingLimit
	}

	switch cat {
	case "level":
		entries, err := s.store.ListRankings(ctx, "level", 0, limit)
		if err != nil {
			return nil, err
		}
		if len(entries) == 0 {
			entries, err = s.store.ListTopCharactersByLevel(ctx, 0, limit)
			if err != nil {
				return nil, err
			}
		}
		return mapRankingEntries("level", entries), nil
	case "arena":
		entries, err := s.store.ListRankings(ctx, "arena", 0, limit)
		if err != nil {
			return nil, err
		}
		return mapRankingEntries("arena", entries), nil
	case "guild":
		guilds, err := s.store.ListGuildStandings(ctx, limit)
		if err != nil {
			return nil, err
		}
		rows := make([]RankingRow, 0, len(guilds))
		for i, g := range guilds {
			rows = append(rows, RankingRow{
				Rank:        int32(i + 1),
				Category:    "guild",
				GuildID:     g.GuildID,
				Name:        g.Name,
				Level:       g.Level,
				Score:       int64(g.Fame),
				MemberCount: g.MemberCount,
			})
		}
		return rows, nil
	default:
		return nil, fmt.Errorf("%w: invalid ranking category %q", store.ErrInvalidArgument, category)
	}
}

func mapRankingEntries(category string, entries []store.RankingEntry) []RankingRow {
	rows := make([]RankingRow, 0, len(entries))
	for i, e := range entries {
		rank := e.RankPosition
		if rank <= 0 {
			rank = int32(i + 1)
		}
		rows = append(rows, RankingRow{
			Rank:        rank,
			Category:    category,
			CharacterID: e.CharacterID,
			Name:        e.CharacterName,
			ClassID:     e.ClassID,
			Level:       int32(e.Level),
			Score:       e.Score,
		})
	}
	return rows
}

// SendMail validates attachments/targets, applies default eligibility cutoffs, creates the mail, and logs an audit entry.
func (s *Service) SendMail(ctx context.Context, req SendMailRequest, actor string) (*store.LiveOpsMail, error) {
	if s == nil || s.store == nil {
		return nil, fmt.Errorf("%w: liveops store is nil", store.ErrInvalidArgument)
	}
	actor = normalizeActor(actor)
	key := strings.TrimSpace(req.IdempotencyKey)
	if key == "" {
		return nil, fmt.Errorf("%w: idempotency_key is required", store.ErrInvalidArgument)
	}
	scope := strings.ToLower(strings.TrimSpace(req.Scope))
	title := strings.TrimSpace(req.Title)
	if title == "" {
		return nil, fmt.Errorf("%w: mail title is required", store.ErrInvalidArgument)
	}
	if err := store.ValidateMailAttachment(req.Attachments); err != nil {
		return nil, err
	}

	var targetCharID *int64
	var targetAccountID *int64
	switch scope {
	case "character":
		if req.TargetCharacterID == nil || *req.TargetCharacterID <= 0 {
			return nil, fmt.Errorf("%w: target_character_id is required for character scope", store.ErrInvalidArgument)
		}
		v := *req.TargetCharacterID
		targetCharID = &v
	case "account":
		if req.TargetAccountID == nil || *req.TargetAccountID <= 0 {
			return nil, fmt.Errorf("%w: target_account_id is required for account scope", store.ErrInvalidArgument)
		}
		v := *req.TargetAccountID
		targetAccountID = &v
	case "global":
	default:
		return nil, fmt.Errorf("%w: invalid mail scope %q", store.ErrInvalidArgument, req.Scope)
	}

	startsAt := req.StartsAt.UTC()
	if req.StartsAt.IsZero() {
		startsAt = s.currentTime()
	}
	expiresAt := req.ExpiresAt.UTC()
	if req.ExpiresAt.IsZero() {
		expiresAt = startsAt.Add(30 * 24 * time.Hour)
	}
	if !expiresAt.After(startsAt) {
		return nil, fmt.Errorf("%w: expires_at must be after starts_at", store.ErrInvalidArgument)
	}

	senderName := strings.TrimSpace(req.SenderName)
	if senderName == "" {
		senderName = defaultMailSender
	}

	eligibleBefore := store.DefaultEligibleCutoff(scope, startsAt, req.AllowNewCharacters)
	mail, err := s.store.CreateLiveOpsMail(ctx, store.LiveOpsMail{
		IdempotencyKey:        key,
		ServerID:              req.ServerID,
		Scope:                 scope,
		TargetCharacterID:     targetCharID,
		TargetAccountID:       targetAccountID,
		SenderName:            senderName,
		Title:                 title,
		Body:                  strings.TrimSpace(req.Body),
		Attachment:            req.Attachments,
		StartsAt:              startsAt,
		ExpiresAt:             expiresAt,
		EligibleCreatedBefore: eligibleBefore,
		CreatedBy:             actor,
	})
	if err != nil {
		return nil, err
	}

	if err := s.store.InsertAdminAuditLog(ctx, store.AdminAuditLog{
		Actor:  actor,
		Action: "liveops_mail_send",
		Target: mail.IdempotencyKey,
		Details: map[string]any{
			"mail_id":              mail.ID,
			"scope":                mail.Scope,
			"server_id":            mail.ServerID,
			"target_character_id":  mail.TargetCharacterID,
			"target_account_id":    mail.TargetAccountID,
			"allow_new_characters": req.AllowNewCharacters,
		},
	}); err != nil {
		return mail, err
	}
	return mail, nil
}

// ListMails returns non-expired eligible mails for charID and the unread count.
func (s *Service) ListMails(ctx context.Context, charID int64) ([]store.MailView, int, error) {
	if s == nil || s.store == nil {
		return nil, 0, fmt.Errorf("%w: liveops store is nil", store.ErrInvalidArgument)
	}
	mails, unread, err := s.store.ListCharacterMails(ctx, charID, s.currentTime(), defaultMailListLimit)
	if err != nil {
		return nil, 0, err
	}
	if mails == nil {
		mails = []store.MailView{}
	}
	return mails, unread, nil
}

// MarkMailRead marks a mail as read for charID.
func (s *Service) MarkMailRead(ctx context.Context, charID, mailID int64) error {
	if s == nil || s.store == nil {
		return fmt.Errorf("%w: liveops store is nil", store.ErrInvalidArgument)
	}
	return s.store.MarkMailRead(ctx, charID, mailID)
}

// ClaimMail claims a mail attachment for charID after verifying carry slot capacity.
func (s *Service) ClaimMail(ctx context.Context, charID, mailID int64, freeCarrySlots int) (*store.MailClaimResult, error) {
	if s == nil || s.store == nil {
		return nil, fmt.Errorf("%w: liveops store is nil", store.ErrInvalidArgument)
	}
	return s.store.ClaimCharacterMail(ctx, charID, mailID, freeCarrySlots)
}

// DeleteMail soft-deletes a mail for charID.
func (s *Service) DeleteMail(ctx context.Context, charID, mailID int64) error {
	if s == nil || s.store == nil {
		return fmt.Errorf("%w: liveops store is nil", store.ErrInvalidArgument)
	}
	return s.store.DeleteCharacterMail(ctx, charID, mailID)
}

// CreateAnnouncement creates an announcement, bumps ConfigCenter version, and writes an audit log.
func (s *Service) CreateAnnouncement(ctx context.Context, ann store.LiveOpsAnnouncement, actor string) (*store.LiveOpsAnnouncement, error) {
	if s == nil || s.store == nil {
		return nil, fmt.Errorf("%w: liveops store is nil", store.ErrInvalidArgument)
	}
	actor = normalizeActor(actor)
	ann.CreatedBy = actor
	created, err := s.store.CreateAnnouncement(ctx, ann)
	if err != nil {
		return nil, err
	}
	s.bumpVersion()
	if err := s.store.InsertAdminAuditLog(ctx, store.AdminAuditLog{
		Actor:  actor,
		Action: "liveops_announcement_create",
		Target: fmt.Sprintf("%d", created.ID),
		Details: map[string]any{
			"title":    created.Title,
			"category": created.Category,
			"active":   created.Active,
		},
	}); err != nil {
		return created, err
	}
	return created, nil
}

// UpdateAnnouncement updates an announcement, bumps ConfigCenter version, and writes an audit log.
func (s *Service) UpdateAnnouncement(ctx context.Context, ann store.LiveOpsAnnouncement, actor string) (*store.LiveOpsAnnouncement, error) {
	if s == nil || s.store == nil {
		return nil, fmt.Errorf("%w: liveops store is nil", store.ErrInvalidArgument)
	}
	actor = normalizeActor(actor)
	updated, err := s.store.UpdateAnnouncement(ctx, ann)
	if err != nil {
		return nil, err
	}
	s.bumpVersion()
	if err := s.store.InsertAdminAuditLog(ctx, store.AdminAuditLog{
		Actor:  actor,
		Action: "liveops_announcement_update",
		Target: fmt.Sprintf("%d", updated.ID),
		Details: map[string]any{
			"title":    updated.Title,
			"category": updated.Category,
			"active":   updated.Active,
		},
	}); err != nil {
		return updated, err
	}
	return updated, nil
}

// DeleteAnnouncement deletes an announcement, bumps ConfigCenter version, and writes an audit log.
func (s *Service) DeleteAnnouncement(ctx context.Context, id int64, actor string) error {
	if s == nil || s.store == nil {
		return fmt.Errorf("%w: liveops store is nil", store.ErrInvalidArgument)
	}
	actor = normalizeActor(actor)
	if err := s.store.DeleteAnnouncement(ctx, id); err != nil {
		return err
	}
	s.bumpVersion()
	return s.store.InsertAdminAuditLog(ctx, store.AdminAuditLog{
		Actor:  actor,
		Action: "liveops_announcement_delete",
		Target: fmt.Sprintf("%d", id),
		Details: map[string]any{
			"announcement_id": id,
		},
	})
}

// ListAnnouncements returns announcements ordered by priority and recency.
func (s *Service) ListAnnouncements(ctx context.Context, includeInactive bool, limit int) ([]store.LiveOpsAnnouncement, error) {
	if s == nil || s.store == nil {
		return nil, fmt.Errorf("%w: liveops store is nil", store.ErrInvalidArgument)
	}
	anns, err := s.store.ListAnnouncements(ctx, includeInactive, limit)
	if err != nil {
		return nil, err
	}
	if anns == nil {
		anns = []store.LiveOpsAnnouncement{}
	}
	return anns, nil
}

// CreateEvent creates a live-ops event, bumps ConfigCenter version, and writes an audit log.
func (s *Service) CreateEvent(ctx context.Context, ev store.LiveOpsEvent, actor string) (*store.LiveOpsEvent, error) {
	if s == nil || s.store == nil {
		return nil, fmt.Errorf("%w: liveops store is nil", store.ErrInvalidArgument)
	}
	actor = normalizeActor(actor)
	created, err := s.store.CreateLiveOpsEvent(ctx, ev)
	if err != nil {
		return nil, err
	}
	s.bumpVersion()
	if err := s.store.InsertAdminAuditLog(ctx, store.AdminAuditLog{
		Actor:  actor,
		Action: "liveops_event_create",
		Target: created.EventKey,
		Details: map[string]any{
			"event_id":   created.ID,
			"event_type": created.EventType,
			"active":     created.Active,
		},
	}); err != nil {
		return created, err
	}
	return created, nil
}

// UpdateEvent updates a live-ops event, bumps ConfigCenter version, and writes an audit log.
func (s *Service) UpdateEvent(ctx context.Context, ev store.LiveOpsEvent, actor string) (*store.LiveOpsEvent, error) {
	if s == nil || s.store == nil {
		return nil, fmt.Errorf("%w: liveops store is nil", store.ErrInvalidArgument)
	}
	actor = normalizeActor(actor)
	updated, err := s.store.UpdateLiveOpsEvent(ctx, ev)
	if err != nil {
		return nil, err
	}
	s.bumpVersion()
	if err := s.store.InsertAdminAuditLog(ctx, store.AdminAuditLog{
		Actor:  actor,
		Action: "liveops_event_update",
		Target: updated.EventKey,
		Details: map[string]any{
			"event_id":   updated.ID,
			"event_type": updated.EventType,
			"active":     updated.Active,
		},
	}); err != nil {
		return updated, err
	}
	return updated, nil
}

// DeleteEvent deletes a live-ops event, bumps ConfigCenter version, and writes an audit log.
func (s *Service) DeleteEvent(ctx context.Context, id int64, actor string) error {
	if s == nil || s.store == nil {
		return fmt.Errorf("%w: liveops store is nil", store.ErrInvalidArgument)
	}
	actor = normalizeActor(actor)
	if err := s.store.DeleteLiveOpsEvent(ctx, id); err != nil {
		return err
	}
	s.bumpVersion()
	return s.store.InsertAdminAuditLog(ctx, store.AdminAuditLog{
		Actor:  actor,
		Action: "liveops_event_delete",
		Target: fmt.Sprintf("%d", id),
		Details: map[string]any{
			"event_id": id,
		},
	})
}

// ListEvents returns live-ops events ordered newest first.
func (s *Service) ListEvents(ctx context.Context, includeInactive bool, limit int) ([]store.LiveOpsEvent, error) {
	if s == nil || s.store == nil {
		return nil, fmt.Errorf("%w: liveops store is nil", store.ErrInvalidArgument)
	}
	events, err := s.store.ListLiveOpsEvents(ctx, includeInactive, limit)
	if err != nil {
		return nil, err
	}
	if events == nil {
		events = []store.LiveOpsEvent{}
	}
	return events, nil
}

func defaultSiegeMemberReward() store.MailAttachment {
	return store.MailAttachment{Exp: 50000, Gold: 100000}
}

func defaultSiegeLeaderBonus() store.MailAttachment {
	return store.MailAttachment{Exp: 100000, Gold: 300000}
}

func defaultArenaRewardTiers() []SettlementRewardTier {
	return []SettlementRewardTier{
		{
			MinRank:    1,
			MaxRank:    1,
			Title:      "皇家竞技场冠军奖励",
			Body:       "恭喜获得本赛季皇家竞技场第 1 名！",
			Attachment: store.MailAttachment{Exp: 200000, Gold: 500000},
		},
		{
			MinRank:    2,
			MaxRank:    3,
			Title:      "皇家竞技场前列奖励",
			Body:       "恭喜进入本赛季皇家竞技场前 3 名！",
			Attachment: store.MailAttachment{Exp: 120000, Gold: 300000},
		},
		{
			MinRank:    4,
			MaxRank:    10,
			Title:      "皇家竞技场前十奖励",
			Body:       "恭喜进入本赛季皇家竞技场前 10 名！",
			Attachment: store.MailAttachment{Exp: 60000, Gold: 150000},
		},
	}
}

func defaultLevelRewardTiers() []SettlementRewardTier {
	return []SettlementRewardTier{
		{
			MinRank:    1,
			MaxRank:    1,
			Title:      "等级排行榜冠军奖励",
			Body:       "恭喜登上等级排行榜第 1 名！",
			Attachment: store.MailAttachment{Exp: 200000, Gold: 500000},
		},
		{
			MinRank:    2,
			MaxRank:    3,
			Title:      "等级排行榜前列奖励",
			Body:       "恭喜进入等级排行榜前 3 名！",
			Attachment: store.MailAttachment{Exp: 120000, Gold: 300000},
		},
		{
			MinRank:    4,
			MaxRank:    10,
			Title:      "等级排行榜前十奖励",
			Body:       "恭喜进入等级排行榜前 10 名！",
			Attachment: store.MailAttachment{Exp: 60000, Gold: 150000},
		},
	}
}

func validateRewardTiers(tiers []SettlementRewardTier) error {
	for i, tier := range tiers {
		if tier.MinRank <= 0 || tier.MaxRank < tier.MinRank {
			return fmt.Errorf("%w: tier[%d] invalid rank range [%d, %d]", store.ErrInvalidArgument, i, tier.MinRank, tier.MaxRank)
		}
		if err := store.ValidateMailAttachment(tier.Attachment); err != nil {
			return err
		}
	}
	return nil
}

func matchRewardTier(rank int32, tiers []SettlementRewardTier) (SettlementRewardTier, bool) {
	for _, tier := range tiers {
		if rank >= tier.MinRank && rank <= tier.MaxRank {
			return tier, true
		}
	}
	return SettlementRewardTier{}, false
}

func (s *Service) checkSettlementNotExists(ctx context.Context, key string) error {
	_, err := s.store.GetSettlementByKey(ctx, key)
	if err == nil {
		return store.ErrSettlementAlreadyExists
	}
	if errors.Is(err, store.ErrNotFound) {
		return nil
	}
	return err
}

func (s *Service) sendSettlementMail(ctx context.Context, idempotencyKey string, serverID int, charID int64, title, body string, att store.MailAttachment, actor string) (int64, bool, error) {
	now := s.currentTime()
	cid := charID
	mail, err := s.store.CreateLiveOpsMail(ctx, store.LiveOpsMail{
		IdempotencyKey:    idempotencyKey,
		ServerID:          serverID,
		Scope:             "character",
		TargetCharacterID: &cid,
		SenderName:        defaultMailSender,
		Title:             title,
		Body:              body,
		Attachment:        att,
		StartsAt:          now,
		ExpiresAt:         now.Add(30 * 24 * time.Hour),
		CreatedBy:         actor,
	})
	if err != nil {
		if errors.Is(err, store.ErrDuplicateIdempotencyKey) {
			return 0, false, nil
		}
		return 0, false, err
	}
	return mail.ID, true, nil
}

// SettleGuildSiege idempotently delivers siege reward mails to winning guild members (and leader bonus),
// conditionally updates guild_relations('siege_owner'), records liveops_settlements, and writes an audit log.
func (s *Service) SettleGuildSiege(ctx context.Context, req GuildSiegeSettlementRequest, actor string) (*store.LiveOpsSettlement, error) {
	if s == nil || s.store == nil {
		return nil, fmt.Errorf("%w: liveops store is nil", store.ErrInvalidArgument)
	}
	actor = normalizeActor(actor)
	key := strings.TrimSpace(req.SettlementKey)
	if key == "" {
		return nil, fmt.Errorf("%w: settlement_key is required", store.ErrInvalidArgument)
	}
	if req.WinnerGuildID == 0 {
		return nil, fmt.Errorf("%w: winner_guild_id must be positive", store.ErrInvalidArgument)
	}

	memberReward := defaultSiegeMemberReward()
	if req.MemberReward != nil {
		memberReward = *req.MemberReward
	}
	if err := store.ValidateMailAttachment(memberReward); err != nil {
		return nil, err
	}

	leaderBonus := defaultSiegeLeaderBonus()
	if req.LeaderBonus != nil {
		leaderBonus = *req.LeaderBonus
	}
	if err := store.ValidateMailAttachment(leaderBonus); err != nil {
		return nil, err
	}

	s.settleMu.Lock()
	defer s.settleMu.Unlock()

	if err := s.checkSettlementNotExists(ctx, key); err != nil {
		return nil, err
	}

	memberIDs, leaderCharID, err := s.store.ListGuildMemberCharacterIDs(ctx, req.WinnerGuildID)
	if err != nil {
		return nil, err
	}

	relationUpdated := false
	if req.PreviousOwnerGuildID > 0 && req.PreviousOwnerGuildID != req.WinnerGuildID {
		if err := s.store.UpsertGuildRelation(ctx, req.WinnerGuildID, req.PreviousOwnerGuildID, "siege_owner", map[string]any{
			"settlement_key": key,
			"season_id":      req.SeasonID,
			"settled_by":     actor,
		}); err != nil {
			return nil, err
		}
		relationUpdated = true
	}

	mailTitle := strings.TrimSpace(req.MailTitle)
	if mailTitle == "" {
		mailTitle = "攻城战胜利奖励"
	}
	mailBody := strings.TrimSpace(req.MailBody)
	if mailBody == "" {
		mailBody = fmt.Sprintf("恭喜公会 #%d 赢得攻城战胜利！", req.WinnerGuildID)
	}

	rewardMailIDs := make([]int64, 0, len(memberIDs)+1)
	for _, charID := range memberIDs {
		mailKey := fmt.Sprintf("settle:%s:char:%d", key, charID)
		mailID, created, err := s.sendSettlementMail(ctx, mailKey, req.ServerID, charID, mailTitle, mailBody, memberReward, actor)
		if err != nil {
			return nil, err
		}
		if created {
			rewardMailIDs = append(rewardMailIDs, mailID)
		}
	}

	if leaderCharID != nil && *leaderCharID > 0 && leaderBonus.HasAttachment() {
		leaderKey := fmt.Sprintf("settle:%s:leader:%d", key, *leaderCharID)
		mailID, created, err := s.sendSettlementMail(
			ctx,
			leaderKey,
			req.ServerID,
			*leaderCharID,
			mailTitle+"（会长额外奖励）",
			mailBody,
			leaderBonus,
			actor,
		)
		if err != nil {
			return nil, err
		}
		if created {
			rewardMailIDs = append(rewardMailIDs, mailID)
		}
	}

	seasonID := req.SeasonID
	if seasonID <= 0 {
		seasonID = 1
	}
	summary := map[string]any{
		"winner_guild_id":         req.WinnerGuildID,
		"previous_owner_guild_id": req.PreviousOwnerGuildID,
		"member_count":            len(memberIDs),
		"leader_char_id":          leaderCharID,
		"relation_updated":        relationUpdated,
		"reward_mail_count":       len(rewardMailIDs),
	}
	rec, err := s.store.RecordSettlement(ctx, store.LiveOpsSettlement{
		SettlementKey:  key,
		SettlementType: "guild_siege",
		ServerID:       req.ServerID,
		SeasonID:       seasonID,
		Status:         "completed",
		Summary:        summary,
		RewardMailIDs:  rewardMailIDs,
		SettledBy:      actor,
	})
	if err != nil {
		return nil, err
	}

	if err := s.store.InsertAdminAuditLog(ctx, store.AdminAuditLog{
		Actor:   actor,
		Action:  "liveops_settle_guild_siege",
		Target:  key,
		Details: summary,
	}); err != nil {
		return rec, err
	}
	return rec, nil
}

// SettleRoyalArenaSeason snapshots arena rankings, delivers deterministic tiered reward mails,
// records liveops_settlements, and writes an audit log.
func (s *Service) SettleRoyalArenaSeason(ctx context.Context, req ArenaSettlementRequest, actor string) (*store.LiveOpsSettlement, error) {
	if s == nil || s.store == nil {
		return nil, fmt.Errorf("%w: liveops store is nil", store.ErrInvalidArgument)
	}
	actor = normalizeActor(actor)
	key := strings.TrimSpace(req.SettlementKey)
	if key == "" {
		return nil, fmt.Errorf("%w: settlement_key is required", store.ErrInvalidArgument)
	}

	tiers := req.Tiers
	if len(tiers) == 0 {
		tiers = defaultArenaRewardTiers()
	}
	if err := validateRewardTiers(tiers); err != nil {
		return nil, err
	}

	topLimit := req.TopLimit
	if topLimit <= 0 {
		topLimit = defaultRankingLimit
	}
	if topLimit > maxRankingLimit {
		topLimit = maxRankingLimit
	}
	endsAt := req.EndsAt.UTC()
	if req.EndsAt.IsZero() {
		endsAt = s.currentTime()
	}
	startsAt := req.StartsAt.UTC()
	if req.StartsAt.IsZero() {
		startsAt = endsAt.Add(-30 * 24 * time.Hour)
	}
	if !endsAt.After(startsAt) {
		return nil, fmt.Errorf("%w: ends_at must be after starts_at", store.ErrInvalidArgument)
	}

	s.settleMu.Lock()
	defer s.settleMu.Unlock()

	if err := s.checkSettlementNotExists(ctx, key); err != nil {
		return nil, err
	}

	standings, err := s.store.ListArenaWinStandings(ctx, startsAt, endsAt, topLimit)
	if err != nil {
		return nil, err
	}

	rankingEntries := make([]store.RankingEntry, 0, len(standings))
	for i, st := range standings {
		cid := st.CharacterID
		rankingEntries = append(rankingEntries, store.RankingEntry{
			Category:      "arena",
			ServerID:      req.ServerID,
			CharacterID:   &cid,
			CharacterName: st.CharacterName,
			ClassID:       st.ClassID,
			Level:         st.Level,
			Score:         st.Wins,
			RankPosition:  int32(i + 1),
		})
	}
	if err := s.store.ReplaceRankingsCategory(ctx, "arena", req.ServerID, rankingEntries); err != nil {
		return nil, err
	}

	rewardMailIDs := make([]int64, 0, len(standings))
	for i, st := range standings {
		rank := int32(i + 1)
		tier, ok := matchRewardTier(rank, tiers)
		if !ok || !tier.Attachment.HasAttachment() {
			continue
		}
		title := strings.TrimSpace(tier.Title)
		if title == "" {
			title = fmt.Sprintf("皇家竞技场第 %d 名奖励", rank)
		}
		body := strings.TrimSpace(tier.Body)
		if body == "" {
			body = fmt.Sprintf("恭喜在皇家竞技场赛季结算中获得第 %d 名（胜场 %d）！", rank, st.Wins)
		}
		mailKey := fmt.Sprintf("settle:%s:char:%d", key, st.CharacterID)
		mailID, created, err := s.sendSettlementMail(ctx, mailKey, req.ServerID, st.CharacterID, title, body, tier.Attachment, actor)
		if err != nil {
			return nil, err
		}
		if created {
			rewardMailIDs = append(rewardMailIDs, mailID)
		}
	}

	seasonID := req.SeasonID
	if seasonID <= 0 {
		seasonID = 1
	}
	summary := map[string]any{
		"starts_at":         startsAt.Format(time.RFC3339),
		"ends_at":           endsAt.Format(time.RFC3339),
		"ranked_count":      len(rankingEntries),
		"reward_mail_count": len(rewardMailIDs),
	}
	rec, err := s.store.RecordSettlement(ctx, store.LiveOpsSettlement{
		SettlementKey:  key,
		SettlementType: "royal_arena_season",
		ServerID:       req.ServerID,
		SeasonID:       seasonID,
		Status:         "completed",
		Summary:        summary,
		RewardMailIDs:  rewardMailIDs,
		SettledBy:      actor,
	})
	if err != nil {
		return nil, err
	}

	if err := s.store.InsertAdminAuditLog(ctx, store.AdminAuditLog{
		Actor:   actor,
		Action:  "liveops_settle_royal_arena",
		Target:  key,
		Details: summary,
	}); err != nil {
		return rec, err
	}
	return rec, nil
}

// SettleLevelRanking snapshots level rankings, delivers deterministic tiered reward mails,
// records liveops_settlements, and writes an audit log.
func (s *Service) SettleLevelRanking(ctx context.Context, req LevelRankingSettlementRequest, actor string) (*store.LiveOpsSettlement, error) {
	if s == nil || s.store == nil {
		return nil, fmt.Errorf("%w: liveops store is nil", store.ErrInvalidArgument)
	}
	actor = normalizeActor(actor)
	key := strings.TrimSpace(req.SettlementKey)
	if key == "" {
		return nil, fmt.Errorf("%w: settlement_key is required", store.ErrInvalidArgument)
	}

	tiers := req.Tiers
	if len(tiers) == 0 {
		tiers = defaultLevelRewardTiers()
	}
	if err := validateRewardTiers(tiers); err != nil {
		return nil, err
	}

	topLimit := req.TopLimit
	if topLimit <= 0 {
		topLimit = defaultRankingLimit
	}
	if topLimit > maxRankingLimit {
		topLimit = maxRankingLimit
	}

	s.settleMu.Lock()
	defer s.settleMu.Unlock()

	if err := s.checkSettlementNotExists(ctx, key); err != nil {
		return nil, err
	}

	entries, err := s.store.ListTopCharactersByLevel(ctx, req.ServerID, topLimit)
	if err != nil {
		return nil, err
	}
	if err := s.store.ReplaceRankingsCategory(ctx, "level", req.ServerID, entries); err != nil {
		return nil, err
	}

	rewardMailIDs := make([]int64, 0, len(entries))
	for i, e := range entries {
		if e.CharacterID == nil || *e.CharacterID <= 0 {
			continue
		}
		rank := e.RankPosition
		if rank <= 0 {
			rank = int32(i + 1)
		}
		tier, ok := matchRewardTier(rank, tiers)
		if !ok || !tier.Attachment.HasAttachment() {
			continue
		}
		title := strings.TrimSpace(tier.Title)
		if title == "" {
			title = fmt.Sprintf("等级排行榜第 %d 名奖励", rank)
		}
		body := strings.TrimSpace(tier.Body)
		if body == "" {
			body = fmt.Sprintf("恭喜在等级排行榜结算中获得第 %d 名（Lv.%d）！", rank, e.Level)
		}
		mailKey := fmt.Sprintf("settle:%s:char:%d", key, *e.CharacterID)
		mailID, created, err := s.sendSettlementMail(ctx, mailKey, req.ServerID, *e.CharacterID, title, body, tier.Attachment, actor)
		if err != nil {
			return nil, err
		}
		if created {
			rewardMailIDs = append(rewardMailIDs, mailID)
		}
	}

	seasonID := req.SeasonID
	if seasonID <= 0 {
		seasonID = 1
	}
	summary := map[string]any{
		"ranked_count":      len(entries),
		"reward_mail_count": len(rewardMailIDs),
	}
	rec, err := s.store.RecordSettlement(ctx, store.LiveOpsSettlement{
		SettlementKey:  key,
		SettlementType: "level_ranking",
		ServerID:       req.ServerID,
		SeasonID:       seasonID,
		Status:         "completed",
		Summary:        summary,
		RewardMailIDs:  rewardMailIDs,
		SettledBy:      actor,
	})
	if err != nil {
		return nil, err
	}

	if err := s.store.InsertAdminAuditLog(ctx, store.AdminAuditLog{
		Actor:   actor,
		Action:  "liveops_settle_level_ranking",
		Target:  key,
		Details: summary,
	}); err != nil {
		return rec, err
	}
	return rec, nil
}

// ListSettlements returns recent settlement records ordered newest first.
func (s *Service) ListSettlements(ctx context.Context, limit int) ([]store.LiveOpsSettlement, error) {
	if s == nil || s.store == nil {
		return nil, fmt.Errorf("%w: liveops store is nil", store.ErrInvalidArgument)
	}
	records, err := s.store.ListSettlements(ctx, limit)
	if err != nil {
		return nil, err
	}
	if records == nil {
		records = []store.LiveOpsSettlement{}
	}
	return records, nil
}
