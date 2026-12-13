package store

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"math"
	"strings"
	"time"

	"github.com/jackc/pgx/v5"
)

var (
	// ErrMailAlreadyClaimed is returned when a mail attachment was already claimed by the character or account.
	ErrMailAlreadyClaimed = errors.New("store: mail already claimed")
	// ErrInventoryFull is returned when claiming an item-bearing mail without sufficient free carry slots.
	ErrInventoryFull = errors.New("store: inventory full")
	// ErrMailIneligible is returned when a character does not meet a mail's scope, time window, or creation cutoff.
	ErrMailIneligible = errors.New("store: mail ineligible")
	// ErrSettlementAlreadyExists is returned when a settlement_key was already settled.
	ErrSettlementAlreadyExists = errors.New("store: settlement already exists")
)

const (
	maxMailRewardExp     uint32 = 2_000_000_000
	maxMailRewardGold    uint32 = 2_000_000_000
	maxMailRewardItemID  uint16 = math.MaxInt16
	maxMailRewardItemQty uint16 = 999
)

// LiveOpsConfigRecord represents a versioned hot-reload configuration entry in liveops_configs.
type LiveOpsConfigRecord struct {
	ConfigKey   string    `json:"config_key"`
	Version     int64     `json:"version"`
	PayloadJSON []byte    `json:"payload_json"`
	UpdatedBy   string    `json:"updated_by"`
	UpdatedAt   time.Time `json:"updated_at"`
}

// LiveOpsAnnouncement represents a row in liveops_announcements.
type LiveOpsAnnouncement struct {
	ID        int64     `json:"id"`
	ServerID  int       `json:"server_id"`
	Title     string    `json:"title"`
	Body      string    `json:"body"`
	Category  string    `json:"category"`
	Priority  int32     `json:"priority"`
	StartsAt  time.Time `json:"starts_at"`
	EndsAt    time.Time `json:"ends_at"`
	Active    bool      `json:"active"`
	CreatedBy string    `json:"created_by"`
	UpdatedAt time.Time `json:"updated_at"`
}

// LiveOpsEvent represents a scheduled live-ops event or multiplier campaign in liveops_events.
type LiveOpsEvent struct {
	ID          int64          `json:"id"`
	ServerID    int            `json:"server_id"`
	EventKey    string         `json:"event_key"`
	Title       string         `json:"title"`
	Description string         `json:"description"`
	EventType   string         `json:"event_type"`
	StartsAt    time.Time      `json:"starts_at"`
	EndsAt      time.Time      `json:"ends_at"`
	Active      bool           `json:"active"`
	Config      map[string]any `json:"config_json"`
	UpdatedAt   time.Time      `json:"updated_at"`
}

// MailAttachment holds the fixed single-item attachment layout aligned with 0x410A.
type MailAttachment struct {
	Exp     uint32 `json:"exp"`
	Gold    uint32 `json:"gold"`
	ItemID  uint16 `json:"item_id"`
	ItemQty uint16 `json:"item_qty"`
}

// HasAttachment reports whether any reward (exp, gold, or item) is attached.
func (a MailAttachment) HasAttachment() bool {
	return a.Exp > 0 || a.Gold > 0 || a.HasItem()
}

// HasItem reports whether an item stack is attached.
func (a MailAttachment) HasItem() bool {
	return a.ItemID > 0 && a.ItemQty > 0
}

// LiveOpsMail represents a row in liveops_mails.
type LiveOpsMail struct {
	ID                    int64          `json:"id"`
	IdempotencyKey        string         `json:"idempotency_key"`
	ServerID              int            `json:"server_id"`
	Scope                 string         `json:"scope"`
	TargetCharacterID     *int64         `json:"target_character_id,omitempty"`
	TargetAccountID       *int64         `json:"target_account_id,omitempty"`
	SenderName            string         `json:"sender_name"`
	Title                 string         `json:"title"`
	Body                  string         `json:"body"`
	Attachment            MailAttachment `json:"attachment"`
	StartsAt              time.Time      `json:"starts_at"`
	ExpiresAt             time.Time      `json:"expires_at"`
	EligibleCreatedBefore *time.Time     `json:"eligible_created_before,omitempty"`
	CreatedBy             string         `json:"created_by"`
	CreatedAt             time.Time      `json:"created_at"`
}

// MailView is the character-facing mailbox projection merging liveops_mails with receipt state.
type MailView struct {
	MailID        int64          `json:"mail_id"`
	Scope         string         `json:"scope"`
	SenderName    string         `json:"sender_name"`
	Title         string         `json:"title"`
	Body          string         `json:"body"`
	Attachment    MailAttachment `json:"attachment"`
	HasAttachment bool           `json:"has_attachment"`
	Read          bool           `json:"read"`
	Claimed       bool           `json:"claimed"`
	StartsAt      time.Time      `json:"starts_at"`
	ExpiresAt     time.Time      `json:"expires_at"`
	CreatedAt     time.Time      `json:"created_at"`
}

// MailClaimResult is returned when a character claims a mail attachment.
type MailClaimResult struct {
	MailID         int64          `json:"mail_id"`
	AlreadyClaimed bool           `json:"already_claimed"`
	Attachment     MailAttachment `json:"attachment"`
	ClaimedAt      time.Time      `json:"claimed_at"`
}

// LiveOpsSettlement represents an idempotent settlement record in liveops_settlements.
type LiveOpsSettlement struct {
	ID             int64          `json:"id"`
	SettlementKey  string         `json:"settlement_key"`
	SettlementType string         `json:"settlement_type"`
	ServerID       int            `json:"server_id"`
	SeasonID       int32          `json:"season_id"`
	Status         string         `json:"status"`
	Summary        map[string]any `json:"summary_json"`
	RewardMailIDs  []int64        `json:"reward_mail_ids"`
	SettledBy      string         `json:"settled_by"`
	SettledAt      time.Time      `json:"settled_at"`
}

// ArenaWinStanding represents an aggregated Royal Arena winner row for a season window.
type ArenaWinStanding struct {
	CharacterID   int64     `json:"character_id"`
	CharacterName string    `json:"character_name"`
	ClassID       int16     `json:"class_id"`
	Level         int16     `json:"level"`
	Wins          int64     `json:"wins"`
	LastWinAt     time.Time `json:"last_win_at"`
}

// GuildStanding represents a guild leaderboard row.
type GuildStanding struct {
	GuildID      uint16 `json:"guild_id"`
	Name         string `json:"name"`
	Fame         int32  `json:"fame"`
	Level        int32  `json:"level"`
	MemberCount  int32  `json:"member_count"`
	LeaderCharID *int64 `json:"leader_char_id,omitempty"`
}

// ValidateMailAttachment verifies single-item mail attachment bounds.
func ValidateMailAttachment(att MailAttachment) error {
	if att.Exp > maxMailRewardExp {
		return fmt.Errorf("%w: exp %d exceeds max %d", ErrInvalidArgument, att.Exp, maxMailRewardExp)
	}
	if att.Gold > maxMailRewardGold {
		return fmt.Errorf("%w: gold %d exceeds max %d", ErrInvalidArgument, att.Gold, maxMailRewardGold)
	}
	if att.ItemID > maxMailRewardItemID {
		return fmt.Errorf("%w: item_id %d exceeds max %d", ErrInvalidArgument, att.ItemID, maxMailRewardItemID)
	}
	if att.ItemQty > maxMailRewardItemQty {
		return fmt.Errorf("%w: item_qty %d exceeds max %d", ErrInvalidArgument, att.ItemQty, maxMailRewardItemQty)
	}
	if (att.ItemID == 0) != (att.ItemQty == 0) {
		return fmt.Errorf("%w: item_id and item_qty must both be zero or both be positive", ErrInvalidArgument)
	}
	return nil
}

// NormalizeMultiplier clamps an operational multiplier to [1.0, 5.0].
func NormalizeMultiplier(v float64) float64 {
	if math.IsNaN(v) || math.IsInf(v, 0) || v < 1.0 {
		return 1.0
	}
	if v > 5.0 {
		return 5.0
	}
	return v
}

// DefaultEligibleCutoff returns &startsAt for global/account mails when allowNew is false,
// preventing newly created alt characters from farming historical compensation mails.
func DefaultEligibleCutoff(scope string, startsAt time.Time, allowNew bool) *time.Time {
	if allowNew {
		return nil
	}
	switch strings.TrimSpace(scope) {
	case "global", "account":
		t := startsAt.UTC()
		return &t
	default:
		return nil
	}
}

// UnmarshalJSONB decodes a PostgreSQL JSONB column value into dst, treating empty
// or literal "null" payloads as a no-op and returning a wrapped error on decode failure.
func UnmarshalJSONB(raw []byte, dst any, field string) error {
	trimmed := bytes.TrimSpace(raw)
	if len(trimmed) == 0 || bytes.Equal(trimmed, []byte("null")) {
		return nil
	}
	if _, isMapPtr := dst.(*map[string]any); isMapPtr && bytes.Equal(trimmed, []byte("{}")) {
		return nil
	}
	if err := json.Unmarshal(trimmed, dst); err != nil {
		return fmt.Errorf("store: unmarshal %s: %w", field, err)
	}
	return nil
}

func isValidAnnouncementCategory(cat string) bool {
	switch cat {
	case "marquee", "banner", "maintenance":
		return true
	default:
		return false
	}
}

func isValidLiveOpsEventType(t string) bool {
	switch t {
	case "double_exp", "double_drop", "login_bonus", "boss_rush", "siege_cup":
		return true
	default:
		return false
	}
}

func isValidMailScope(scope string) bool {
	switch scope {
	case "character", "account", "global":
		return true
	default:
		return false
	}
}

func isValidSettlementType(st string) bool {
	switch st {
	case "guild_siege", "royal_arena_season", "level_ranking":
		return true
	default:
		return false
	}
}

// GetLiveOpsConfig fetches a hot-reload configuration entry by config_key.
func (r *Repository) GetLiveOpsConfig(ctx context.Context, configKey string) (*LiveOpsConfigRecord, error) {
	if r == nil || r.pool == nil {
		return nil, fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}
	configKey = strings.TrimSpace(configKey)
	if configKey == "" {
		return nil, fmt.Errorf("%w: config_key is required", ErrInvalidArgument)
	}
	var rec LiveOpsConfigRecord
	err := r.pool.QueryRow(ctx, `
		SELECT config_key, version, payload_json, updated_by, updated_at
		FROM liveops_configs
		WHERE config_key = $1
	`, configKey).Scan(&rec.ConfigKey, &rec.Version, &rec.PayloadJSON, &rec.UpdatedBy, &rec.UpdatedAt)
	if errors.Is(err, pgx.ErrNoRows) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("store: get liveops config %q: %w", configKey, err)
	}
	return &rec, nil
}

// UpsertLiveOpsConfig inserts or atomically increments the version of a liveops_configs row.
func (r *Repository) UpsertLiveOpsConfig(ctx context.Context, configKey string, payloadJSON []byte, updatedBy string) (*LiveOpsConfigRecord, error) {
	if r == nil || r.pool == nil {
		return nil, fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}
	configKey = strings.TrimSpace(configKey)
	if configKey == "" {
		return nil, fmt.Errorf("%w: config_key is required", ErrInvalidArgument)
	}
	if len(payloadJSON) == 0 || !json.Valid(payloadJSON) {
		return nil, fmt.Errorf("%w: payload_json must be valid JSON", ErrInvalidArgument)
	}
	updatedBy = strings.TrimSpace(updatedBy)
	if updatedBy == "" {
		updatedBy = "system"
	}

	var rec LiveOpsConfigRecord
	err := r.pool.QueryRow(ctx, `
		INSERT INTO liveops_configs (config_key, version, payload_json, updated_by, updated_at)
		VALUES ($1, 1, $2::jsonb, $3, NOW())
		ON CONFLICT (config_key) DO UPDATE SET
			version      = liveops_configs.version + 1,
			payload_json = EXCLUDED.payload_json,
			updated_by   = EXCLUDED.updated_by,
			updated_at   = NOW()
		RETURNING config_key, version, payload_json, updated_by, updated_at
	`, configKey, payloadJSON, updatedBy).Scan(&rec.ConfigKey, &rec.Version, &rec.PayloadJSON, &rec.UpdatedBy, &rec.UpdatedAt)
	if err != nil {
		return nil, fmt.Errorf("store: upsert liveops config %q: %w", configKey, err)
	}
	return &rec, nil
}

// CreateAnnouncement inserts a new announcement into liveops_announcements.
func (r *Repository) CreateAnnouncement(ctx context.Context, ann LiveOpsAnnouncement) (*LiveOpsAnnouncement, error) {
	if r == nil || r.pool == nil {
		return nil, fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}
	ann.Title = strings.TrimSpace(ann.Title)
	ann.Body = strings.TrimSpace(ann.Body)
	ann.Category = strings.TrimSpace(ann.Category)
	if ann.Title == "" || ann.Body == "" {
		return nil, fmt.Errorf("%w: announcement title and body are required", ErrInvalidArgument)
	}
	if !isValidAnnouncementCategory(ann.Category) {
		return nil, fmt.Errorf("%w: invalid announcement category %q", ErrInvalidArgument, ann.Category)
	}
	if ann.StartsAt.IsZero() {
		ann.StartsAt = time.Now().UTC()
	}
	if ann.EndsAt.IsZero() {
		ann.EndsAt = ann.StartsAt.Add(24 * time.Hour)
	}
	if !ann.EndsAt.After(ann.StartsAt) {
		return nil, fmt.Errorf("%w: ends_at must be after starts_at", ErrInvalidArgument)
	}
	ann.CreatedBy = strings.TrimSpace(ann.CreatedBy)
	if ann.CreatedBy == "" {
		ann.CreatedBy = "admin"
	}

	var out LiveOpsAnnouncement
	err := r.pool.QueryRow(ctx, `
		INSERT INTO liveops_announcements (
			server_id, title, body, category, priority, starts_at, ends_at, active, created_by, updated_at
		) VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9, NOW())
		RETURNING id, server_id, title, body, category, priority, starts_at, ends_at, active, created_by, updated_at
	`, ann.ServerID, ann.Title, ann.Body, ann.Category, ann.Priority, ann.StartsAt.UTC(), ann.EndsAt.UTC(), ann.Active, ann.CreatedBy).Scan(
		&out.ID, &out.ServerID, &out.Title, &out.Body, &out.Category, &out.Priority,
		&out.StartsAt, &out.EndsAt, &out.Active, &out.CreatedBy, &out.UpdatedAt,
	)
	if err != nil {
		return nil, fmt.Errorf("store: create announcement: %w", err)
	}
	return &out, nil
}

// UpdateAnnouncement updates an existing announcement by ID.
func (r *Repository) UpdateAnnouncement(ctx context.Context, ann LiveOpsAnnouncement) (*LiveOpsAnnouncement, error) {
	if r == nil || r.pool == nil {
		return nil, fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}
	if ann.ID <= 0 {
		return nil, fmt.Errorf("%w: announcement id must be positive", ErrInvalidArgument)
	}
	ann.Title = strings.TrimSpace(ann.Title)
	ann.Body = strings.TrimSpace(ann.Body)
	ann.Category = strings.TrimSpace(ann.Category)
	if ann.Title == "" || ann.Body == "" {
		return nil, fmt.Errorf("%w: announcement title and body are required", ErrInvalidArgument)
	}
	if !isValidAnnouncementCategory(ann.Category) {
		return nil, fmt.Errorf("%w: invalid announcement category %q", ErrInvalidArgument, ann.Category)
	}
	if !ann.EndsAt.After(ann.StartsAt) {
		return nil, fmt.Errorf("%w: ends_at must be after starts_at", ErrInvalidArgument)
	}

	var out LiveOpsAnnouncement
	err := r.pool.QueryRow(ctx, `
		UPDATE liveops_announcements
		SET server_id  = $2,
		    title      = $3,
		    body       = $4,
		    category   = $5,
		    priority   = $6,
		    starts_at  = $7,
		    ends_at    = $8,
		    active     = $9,
		    updated_at = NOW()
		WHERE id = $1
		RETURNING id, server_id, title, body, category, priority, starts_at, ends_at, active, created_by, updated_at
	`, ann.ID, ann.ServerID, ann.Title, ann.Body, ann.Category, ann.Priority, ann.StartsAt.UTC(), ann.EndsAt.UTC(), ann.Active).Scan(
		&out.ID, &out.ServerID, &out.Title, &out.Body, &out.Category, &out.Priority,
		&out.StartsAt, &out.EndsAt, &out.Active, &out.CreatedBy, &out.UpdatedAt,
	)
	if errors.Is(err, pgx.ErrNoRows) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("store: update announcement %d: %w", ann.ID, err)
	}
	return &out, nil
}

// DeleteAnnouncement removes an announcement by ID.
func (r *Repository) DeleteAnnouncement(ctx context.Context, id int64) error {
	if r == nil || r.pool == nil {
		return fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}
	if id <= 0 {
		return fmt.Errorf("%w: announcement id must be positive", ErrInvalidArgument)
	}
	tag, err := r.pool.Exec(ctx, `DELETE FROM liveops_announcements WHERE id = $1`, id)
	if err != nil {
		return fmt.Errorf("store: delete announcement %d: %w", id, err)
	}
	if tag.RowsAffected() == 0 {
		return ErrNotFound
	}
	return nil
}

// ListAnnouncements returns announcements ordered by priority DESC, id DESC.
func (r *Repository) ListAnnouncements(ctx context.Context, includeInactive bool, limit int) ([]LiveOpsAnnouncement, error) {
	if r == nil || r.pool == nil {
		return nil, fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}
	if limit <= 0 {
		limit = 50
	}
	if limit > 200 {
		limit = 200
	}
	query := `
		SELECT id, server_id, title, body, category, priority, starts_at, ends_at, active, created_by, updated_at
		FROM liveops_announcements
		WHERE ($1 OR active = TRUE)
		ORDER BY priority DESC, id DESC
		LIMIT $2
	`
	rows, err := r.pool.Query(ctx, query, includeInactive, limit)
	if err != nil {
		return nil, fmt.Errorf("store: list announcements: %w", err)
	}
	defer rows.Close()

	var out []LiveOpsAnnouncement
	for rows.Next() {
		var a LiveOpsAnnouncement
		if err := rows.Scan(
			&a.ID, &a.ServerID, &a.Title, &a.Body, &a.Category, &a.Priority,
			&a.StartsAt, &a.EndsAt, &a.Active, &a.CreatedBy, &a.UpdatedAt,
		); err != nil {
			return nil, fmt.Errorf("store: scan announcement: %w", err)
		}
		out = append(out, a)
	}
	if err := rows.Err(); err != nil {
		return nil, fmt.Errorf("store: iterate announcements: %w", err)
	}
	return out, nil
}

// ListActiveAnnouncements returns active announcements whose [starts_at, ends_at) window covers now.
func (r *Repository) ListActiveAnnouncements(ctx context.Context, now time.Time, serverID int) ([]LiveOpsAnnouncement, error) {
	if r == nil || r.pool == nil {
		return nil, fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}
	if now.IsZero() {
		now = time.Now().UTC()
	}
	rows, err := r.pool.Query(ctx, `
		SELECT id, server_id, title, body, category, priority, starts_at, ends_at, active, created_by, updated_at
		FROM liveops_announcements
		WHERE server_id = $1
		  AND active = TRUE
		  AND starts_at <= $2
		  AND ends_at > $2
		ORDER BY priority DESC, id DESC
	`, serverID, now.UTC())
	if err != nil {
		return nil, fmt.Errorf("store: list active announcements: %w", err)
	}
	defer rows.Close()

	var out []LiveOpsAnnouncement
	for rows.Next() {
		var a LiveOpsAnnouncement
		if err := rows.Scan(
			&a.ID, &a.ServerID, &a.Title, &a.Body, &a.Category, &a.Priority,
			&a.StartsAt, &a.EndsAt, &a.Active, &a.CreatedBy, &a.UpdatedAt,
		); err != nil {
			return nil, fmt.Errorf("store: scan active announcement: %w", err)
		}
		out = append(out, a)
	}
	if err := rows.Err(); err != nil {
		return nil, fmt.Errorf("store: iterate active announcements: %w", err)
	}
	return out, nil
}

// CreateLiveOpsEvent inserts a new event into liveops_events.
func (r *Repository) CreateLiveOpsEvent(ctx context.Context, ev LiveOpsEvent) (*LiveOpsEvent, error) {
	if r == nil || r.pool == nil {
		return nil, fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}
	ev.EventKey = strings.TrimSpace(ev.EventKey)
	ev.Title = strings.TrimSpace(ev.Title)
	ev.EventType = strings.TrimSpace(ev.EventType)
	if ev.EventKey == "" || ev.Title == "" {
		return nil, fmt.Errorf("%w: event_key and title are required", ErrInvalidArgument)
	}
	if !isValidLiveOpsEventType(ev.EventType) {
		return nil, fmt.Errorf("%w: invalid event_type %q", ErrInvalidArgument, ev.EventType)
	}
	if ev.StartsAt.IsZero() {
		ev.StartsAt = time.Now().UTC()
	}
	if ev.EndsAt.IsZero() {
		ev.EndsAt = ev.StartsAt.Add(24 * time.Hour)
	}
	if !ev.EndsAt.After(ev.StartsAt) {
		return nil, fmt.Errorf("%w: ends_at must be after starts_at", ErrInvalidArgument)
	}
	cfgMap := ev.Config
	if cfgMap == nil {
		cfgMap = map[string]any{}
	}
	cfgJSON, err := json.Marshal(cfgMap)
	if err != nil {
		return nil, fmt.Errorf("store: marshal event config_json: %w", err)
	}

	var (
		out    LiveOpsEvent
		rawCfg []byte
	)
	err = r.pool.QueryRow(ctx, `
		INSERT INTO liveops_events (
			server_id, event_key, title, description, event_type, starts_at, ends_at, active, config_json, updated_at
		) VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9::jsonb, NOW())
		RETURNING id, server_id, event_key, title, description, event_type, starts_at, ends_at, active, config_json, updated_at
	`, ev.ServerID, ev.EventKey, ev.Title, ev.Description, ev.EventType, ev.StartsAt.UTC(), ev.EndsAt.UTC(), ev.Active, cfgJSON).Scan(
		&out.ID, &out.ServerID, &out.EventKey, &out.Title, &out.Description, &out.EventType,
		&out.StartsAt, &out.EndsAt, &out.Active, &rawCfg, &out.UpdatedAt,
	)
	if err != nil {
		if isUniqueViolation(err) {
			return nil, fmt.Errorf("%w: event_key %q", ErrAlreadyExists, ev.EventKey)
		}
		return nil, fmt.Errorf("store: create liveops event %q: %w", ev.EventKey, err)
	}
	if err := UnmarshalJSONB(rawCfg, &out.Config, "event config_json"); err != nil {
		return nil, err
	}
	return &out, nil
}

// UpdateLiveOpsEvent updates an existing liveops_events row by ID.
func (r *Repository) UpdateLiveOpsEvent(ctx context.Context, ev LiveOpsEvent) (*LiveOpsEvent, error) {
	if r == nil || r.pool == nil {
		return nil, fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}
	if ev.ID <= 0 {
		return nil, fmt.Errorf("%w: event id must be positive", ErrInvalidArgument)
	}
	ev.EventKey = strings.TrimSpace(ev.EventKey)
	ev.Title = strings.TrimSpace(ev.Title)
	ev.EventType = strings.TrimSpace(ev.EventType)
	if ev.EventKey == "" || ev.Title == "" {
		return nil, fmt.Errorf("%w: event_key and title are required", ErrInvalidArgument)
	}
	if !isValidLiveOpsEventType(ev.EventType) {
		return nil, fmt.Errorf("%w: invalid event_type %q", ErrInvalidArgument, ev.EventType)
	}
	if !ev.EndsAt.After(ev.StartsAt) {
		return nil, fmt.Errorf("%w: ends_at must be after starts_at", ErrInvalidArgument)
	}
	cfgMap := ev.Config
	if cfgMap == nil {
		cfgMap = map[string]any{}
	}
	cfgJSON, err := json.Marshal(cfgMap)
	if err != nil {
		return nil, fmt.Errorf("store: marshal event config_json: %w", err)
	}

	var (
		out    LiveOpsEvent
		rawCfg []byte
	)
	err = r.pool.QueryRow(ctx, `
		UPDATE liveops_events
		SET server_id   = $2,
		    event_key   = $3,
		    title       = $4,
		    description = $5,
		    event_type  = $6,
		    starts_at   = $7,
		    ends_at     = $8,
		    active      = $9,
		    config_json = $10::jsonb,
		    updated_at  = NOW()
		WHERE id = $1
		RETURNING id, server_id, event_key, title, description, event_type, starts_at, ends_at, active, config_json, updated_at
	`, ev.ID, ev.ServerID, ev.EventKey, ev.Title, ev.Description, ev.EventType, ev.StartsAt.UTC(), ev.EndsAt.UTC(), ev.Active, cfgJSON).Scan(
		&out.ID, &out.ServerID, &out.EventKey, &out.Title, &out.Description, &out.EventType,
		&out.StartsAt, &out.EndsAt, &out.Active, &rawCfg, &out.UpdatedAt,
	)
	if errors.Is(err, pgx.ErrNoRows) {
		return nil, ErrNotFound
	}
	if err != nil {
		if isUniqueViolation(err) {
			return nil, fmt.Errorf("%w: event_key %q", ErrAlreadyExists, ev.EventKey)
		}
		return nil, fmt.Errorf("store: update liveops event %d: %w", ev.ID, err)
	}
	if err := UnmarshalJSONB(rawCfg, &out.Config, "event config_json"); err != nil {
		return nil, err
	}
	return &out, nil
}

// DeleteLiveOpsEvent removes a liveops_events row by ID.
func (r *Repository) DeleteLiveOpsEvent(ctx context.Context, id int64) error {
	if r == nil || r.pool == nil {
		return fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}
	if id <= 0 {
		return fmt.Errorf("%w: event id must be positive", ErrInvalidArgument)
	}
	tag, err := r.pool.Exec(ctx, `DELETE FROM liveops_events WHERE id = $1`, id)
	if err != nil {
		return fmt.Errorf("store: delete liveops event %d: %w", id, err)
	}
	if tag.RowsAffected() == 0 {
		return ErrNotFound
	}
	return nil
}

// ListLiveOpsEvents returns live-ops events ordered newest first.
func (r *Repository) ListLiveOpsEvents(ctx context.Context, includeInactive bool, limit int) ([]LiveOpsEvent, error) {
	if r == nil || r.pool == nil {
		return nil, fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}
	if limit <= 0 {
		limit = 50
	}
	if limit > 200 {
		limit = 200
	}
	rows, err := r.pool.Query(ctx, `
		SELECT id, server_id, event_key, title, description, event_type, starts_at, ends_at, active, config_json, updated_at
		FROM liveops_events
		WHERE ($1 OR active = TRUE)
		ORDER BY starts_at DESC, id DESC
		LIMIT $2
	`, includeInactive, limit)
	if err != nil {
		return nil, fmt.Errorf("store: list liveops events: %w", err)
	}
	defer rows.Close()

	var out []LiveOpsEvent
	for rows.Next() {
		var (
			ev     LiveOpsEvent
			rawCfg []byte
		)
		if err := rows.Scan(
			&ev.ID, &ev.ServerID, &ev.EventKey, &ev.Title, &ev.Description, &ev.EventType,
			&ev.StartsAt, &ev.EndsAt, &ev.Active, &rawCfg, &ev.UpdatedAt,
		); err != nil {
			return nil, fmt.Errorf("store: scan liveops event: %w", err)
		}
		if err := UnmarshalJSONB(rawCfg, &ev.Config, "event config_json"); err != nil {
			return nil, err
		}
		out = append(out, ev)
	}
	if err := rows.Err(); err != nil {
		return nil, fmt.Errorf("store: iterate liveops events: %w", err)
	}
	return out, nil
}

// ListActiveLiveOpsEvents returns active events covering now for serverID.
func (r *Repository) ListActiveLiveOpsEvents(ctx context.Context, now time.Time, serverID int) ([]LiveOpsEvent, error) {
	if r == nil || r.pool == nil {
		return nil, fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}
	if now.IsZero() {
		now = time.Now().UTC()
	}
	rows, err := r.pool.Query(ctx, `
		SELECT id, server_id, event_key, title, description, event_type, starts_at, ends_at, active, config_json, updated_at
		FROM liveops_events
		WHERE server_id = $1
		  AND active = TRUE
		  AND starts_at <= $2
		  AND ends_at > $2
		ORDER BY starts_at ASC, id ASC
	`, serverID, now.UTC())
	if err != nil {
		return nil, fmt.Errorf("store: list active liveops events: %w", err)
	}
	defer rows.Close()

	var out []LiveOpsEvent
	for rows.Next() {
		var (
			ev     LiveOpsEvent
			rawCfg []byte
		)
		if err := rows.Scan(
			&ev.ID, &ev.ServerID, &ev.EventKey, &ev.Title, &ev.Description, &ev.EventType,
			&ev.StartsAt, &ev.EndsAt, &ev.Active, &rawCfg, &ev.UpdatedAt,
		); err != nil {
			return nil, fmt.Errorf("store: scan active liveops event: %w", err)
		}
		if err := UnmarshalJSONB(rawCfg, &ev.Config, "event config_json"); err != nil {
			return nil, err
		}
		out = append(out, ev)
	}
	if err := rows.Err(); err != nil {
		return nil, fmt.Errorf("store: iterate active liveops events: %w", err)
	}
	return out, nil
}

// CreateLiveOpsMail inserts a character, account, or global mail idempotently by idempotency_key.
func (r *Repository) CreateLiveOpsMail(ctx context.Context, mail LiveOpsMail) (*LiveOpsMail, error) {
	if r == nil || r.pool == nil {
		return nil, fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}
	mail.IdempotencyKey = strings.TrimSpace(mail.IdempotencyKey)
	mail.Scope = strings.TrimSpace(mail.Scope)
	mail.Title = strings.TrimSpace(mail.Title)
	mail.Body = strings.TrimSpace(mail.Body)
	if mail.IdempotencyKey == "" {
		return nil, fmt.Errorf("%w: idempotency_key is required", ErrInvalidArgument)
	}
	if !isValidMailScope(mail.Scope) {
		return nil, fmt.Errorf("%w: invalid mail scope %q", ErrInvalidArgument, mail.Scope)
	}
	if mail.Title == "" {
		return nil, fmt.Errorf("%w: mail title is required", ErrInvalidArgument)
	}
	if err := ValidateMailAttachment(mail.Attachment); err != nil {
		return nil, err
	}
	switch mail.Scope {
	case "character":
		if mail.TargetCharacterID == nil || *mail.TargetCharacterID <= 0 {
			return nil, fmt.Errorf("%w: target_character_id is required for character scope", ErrInvalidArgument)
		}
	case "account":
		if mail.TargetAccountID == nil || *mail.TargetAccountID <= 0 {
			return nil, fmt.Errorf("%w: target_account_id is required for account scope", ErrInvalidArgument)
		}
	}
	mail.SenderName = strings.TrimSpace(mail.SenderName)
	if mail.SenderName == "" {
		mail.SenderName = "系统管理员"
	}
	mail.CreatedBy = strings.TrimSpace(mail.CreatedBy)
	if mail.CreatedBy == "" {
		mail.CreatedBy = "admin"
	}
	if mail.StartsAt.IsZero() {
		mail.StartsAt = time.Now().UTC()
	}
	if mail.ExpiresAt.IsZero() {
		mail.ExpiresAt = mail.StartsAt.Add(30 * 24 * time.Hour)
	}
	if !mail.ExpiresAt.After(mail.StartsAt) {
		return nil, fmt.Errorf("%w: expires_at must be after starts_at", ErrInvalidArgument)
	}

	attJSON, err := json.Marshal(mail.Attachment)
	if err != nil {
		return nil, fmt.Errorf("store: marshal mail attachment: %w", err)
	}

	var (
		out    LiveOpsMail
		rawAtt []byte
	)
	err = r.pool.QueryRow(ctx, `
		INSERT INTO liveops_mails (
			idempotency_key, server_id, scope, target_character_id, target_account_id,
			sender_name, title, body, attachments_json, starts_at, expires_at,
			eligible_created_before, created_by
		) VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9::jsonb, $10, $11, $12, $13)
		RETURNING id, idempotency_key, server_id, scope, target_character_id, target_account_id,
		          sender_name, title, body, attachments_json, starts_at, expires_at,
		          eligible_created_before, created_by, created_at
	`,
		mail.IdempotencyKey, mail.ServerID, mail.Scope, mail.TargetCharacterID, mail.TargetAccountID,
		mail.SenderName, mail.Title, mail.Body, attJSON, mail.StartsAt.UTC(), mail.ExpiresAt.UTC(),
		mail.EligibleCreatedBefore, mail.CreatedBy,
	).Scan(
		&out.ID, &out.IdempotencyKey, &out.ServerID, &out.Scope, &out.TargetCharacterID, &out.TargetAccountID,
		&out.SenderName, &out.Title, &out.Body, &rawAtt, &out.StartsAt, &out.ExpiresAt,
		&out.EligibleCreatedBefore, &out.CreatedBy, &out.CreatedAt,
	)
	if err != nil {
		if isUniqueViolation(err) {
			return nil, ErrDuplicateIdempotencyKey
		}
		if _, ok := foreignKeyConstraintName(err); ok {
			return nil, fmt.Errorf("%w: mail target not found", ErrNotFound)
		}
		return nil, fmt.Errorf("store: create liveops mail %q: %w", mail.IdempotencyKey, err)
	}
	if err := UnmarshalJSONB(rawAtt, &out.Attachment, "mail attachments_json"); err != nil {
		return nil, err
	}
	return &out, nil
}

// ListCharacterMails returns non-expired, non-deleted, eligible mails for charID along with the unread count.
// For scope='account' mails, Claimed reflects whether any character on the same account has claimed it.
func (r *Repository) ListCharacterMails(ctx context.Context, charID int64, now time.Time, limit int) ([]MailView, int, error) {
	if r == nil || r.pool == nil {
		return nil, 0, fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}
	if charID <= 0 {
		return nil, 0, fmt.Errorf("%w: invalid character_id %d", ErrInvalidArgument, charID)
	}
	if now.IsZero() {
		now = time.Now().UTC()
	}
	now = now.UTC()
	if limit <= 0 {
		limit = 20
	}
	if limit > 100 {
		limit = 100
	}

	var (
		accountID     int64
		charServerID  int
		charCreatedAt time.Time
	)
	err := r.pool.QueryRow(ctx, `
		SELECT account_id, server_id, created_at
		FROM characters
		WHERE id = $1 AND deleted_at IS NULL
	`, charID).Scan(&accountID, &charServerID, &charCreatedAt)
	if errors.Is(err, pgx.ErrNoRows) {
		return nil, 0, ErrNotFound
	}
	if err != nil {
		return nil, 0, fmt.Errorf("store: load character %d for mails: %w", charID, err)
	}

	rows, err := r.pool.Query(ctx, `
		SELECT m.id, m.scope, m.sender_name, m.title, m.body, m.attachments_json,
		       m.starts_at, m.expires_at, m.created_at,
		       (r.read_at IS NOT NULL) AS is_read,
		       (r.claimed_at IS NOT NULL OR (
		           m.scope = 'account' AND EXISTS (
		               SELECT 1
		               FROM liveops_mail_receipts ar
		               WHERE ar.mail_id = m.id
		                 AND ar.account_id = $2
		                 AND ar.mail_scope = 'account'
		                 AND ar.claimed_at IS NOT NULL
		           )
		       )) AS is_claimed
		FROM liveops_mails m
		LEFT JOIN liveops_mail_receipts r
		  ON r.mail_id = m.id AND r.character_id = $1
		WHERE m.server_id = $3
		  AND m.starts_at <= $4
		  AND m.expires_at > $4
		  AND (m.eligible_created_before IS NULL OR $5 <= m.eligible_created_before)
		  AND (
		      (m.scope = 'character' AND m.target_character_id = $1)
		      OR (m.scope = 'account' AND m.target_account_id = $2)
		      OR (m.scope = 'global')
		  )
		  AND r.deleted_at IS NULL
		ORDER BY m.created_at DESC, m.id DESC
		LIMIT $6
	`, charID, accountID, charServerID, now, charCreatedAt, limit)
	if err != nil {
		return nil, 0, fmt.Errorf("store: list mails for char %d: %w", charID, err)
	}
	defer rows.Close()

	var (
		mails       []MailView
		unreadCount int
	)
	for rows.Next() {
		var (
			m      MailView
			rawAtt []byte
		)
		if err := rows.Scan(
			&m.MailID, &m.Scope, &m.SenderName, &m.Title, &m.Body, &rawAtt,
			&m.StartsAt, &m.ExpiresAt, &m.CreatedAt, &m.Read, &m.Claimed,
		); err != nil {
			return nil, 0, fmt.Errorf("store: scan character mail: %w", err)
		}
		if err := UnmarshalJSONB(rawAtt, &m.Attachment, "mail attachments_json"); err != nil {
			return nil, 0, err
		}
		m.HasAttachment = m.Attachment.HasAttachment()
		if !m.Read {
			unreadCount++
		}
		mails = append(mails, m)
	}
	if err := rows.Err(); err != nil {
		return nil, 0, fmt.Errorf("store: iterate character mails: %w", err)
	}
	return mails, unreadCount, nil
}

type loadedMailMeta struct {
	scope                 string
	serverID              int
	targetCharID          *int64
	targetAccountID       *int64
	attachment            MailAttachment
	startsAt              time.Time
	expiresAt             time.Time
	eligibleCreatedBefore *time.Time
}

func verifyMailEligibilityTx(ctx context.Context, tx pgx.Tx, charID, mailID int64, now time.Time) (int64, loadedMailMeta, error) {
	var (
		accountID     int64
		charServerID  int
		charCreatedAt time.Time
	)
	err := tx.QueryRow(ctx, `
		SELECT account_id, server_id, created_at
		FROM characters
		WHERE id = $1 AND deleted_at IS NULL
		FOR SHARE
	`, charID).Scan(&accountID, &charServerID, &charCreatedAt)
	if errors.Is(err, pgx.ErrNoRows) {
		return 0, loadedMailMeta{}, ErrNotFound
	}
	if err != nil {
		return 0, loadedMailMeta{}, fmt.Errorf("store: lock character %d: %w", charID, err)
	}

	var (
		meta   loadedMailMeta
		rawAtt []byte
	)
	err = tx.QueryRow(ctx, `
		SELECT scope, server_id, target_character_id, target_account_id,
		       attachments_json, starts_at, expires_at, eligible_created_before
		FROM liveops_mails
		WHERE id = $1
	`, mailID).Scan(
		&meta.scope, &meta.serverID, &meta.targetCharID, &meta.targetAccountID,
		&rawAtt, &meta.startsAt, &meta.expiresAt, &meta.eligibleCreatedBefore,
	)
	if errors.Is(err, pgx.ErrNoRows) {
		return 0, loadedMailMeta{}, ErrNotFound
	}
	if err != nil {
		return 0, loadedMailMeta{}, fmt.Errorf("store: load mail %d: %w", mailID, err)
	}
	if err := UnmarshalJSONB(rawAtt, &meta.attachment, "mail attachments_json"); err != nil {
		return 0, loadedMailMeta{}, err
	}

	if meta.serverID != charServerID {
		return 0, loadedMailMeta{}, ErrMailIneligible
	}
	switch meta.scope {
	case "character":
		if meta.targetCharID == nil || *meta.targetCharID != charID {
			return 0, loadedMailMeta{}, ErrMailIneligible
		}
	case "account":
		if meta.targetAccountID == nil || *meta.targetAccountID != accountID {
			return 0, loadedMailMeta{}, ErrMailIneligible
		}
	case "global":
	default:
		return 0, loadedMailMeta{}, ErrMailIneligible
	}
	if now.Before(meta.startsAt) || !now.Before(meta.expiresAt) {
		return 0, loadedMailMeta{}, ErrMailIneligible
	}
	if meta.eligibleCreatedBefore != nil && charCreatedAt.After(*meta.eligibleCreatedBefore) {
		return 0, loadedMailMeta{}, ErrMailIneligible
	}
	return accountID, meta, nil
}

// MarkMailRead marks a mail as read for charID.
func (r *Repository) MarkMailRead(ctx context.Context, charID, mailID int64) error {
	if charID <= 0 || mailID <= 0 {
		return fmt.Errorf("%w: character_id and mail_id must be positive", ErrInvalidArgument)
	}
	now := time.Now().UTC()
	return r.withTx(ctx, func(tx pgx.Tx) error {
		accountID, meta, err := verifyMailEligibilityTx(ctx, tx, charID, mailID, now)
		if err != nil {
			return err
		}
		if _, err := tx.Exec(ctx, `
			INSERT INTO liveops_mail_receipts (mail_id, character_id, account_id, mail_scope, read_at)
			VALUES ($1, $2, $3, $4, $5)
			ON CONFLICT (mail_id, character_id) DO UPDATE SET
				read_at = COALESCE(liveops_mail_receipts.read_at, EXCLUDED.read_at)
		`, mailID, charID, accountID, meta.scope, now); err != nil {
			return fmt.Errorf("store: mark mail %d read for char %d: %w", mailID, charID, err)
		}
		return nil
	})
}

// ClaimCharacterMail atomically verifies eligibility, checks freeCarrySlots BEFORE mutating claimed_at,
// and records an idempotent receipt guarded by PRIMARY KEY (mail_id, character_id) and
// ux_liveops_mail_receipts_account_claim.
func (r *Repository) ClaimCharacterMail(ctx context.Context, charID, mailID int64, freeCarrySlots int) (*MailClaimResult, error) {
	if charID <= 0 || mailID <= 0 {
		return nil, fmt.Errorf("%w: character_id and mail_id must be positive", ErrInvalidArgument)
	}
	if freeCarrySlots < 0 {
		return nil, fmt.Errorf("%w: free_carry_slots must be non-negative", ErrInvalidArgument)
	}
	now := time.Now().UTC()
	var result MailClaimResult
	err := r.withTx(ctx, func(tx pgx.Tx) error {
		accountID, meta, err := verifyMailEligibilityTx(ctx, tx, charID, mailID, now)
		if err != nil {
			return err
		}

		var (
			existingClaimed *time.Time
			existingDeleted *time.Time
		)
		err = tx.QueryRow(ctx, `
			SELECT claimed_at, deleted_at
			FROM liveops_mail_receipts
			WHERE mail_id = $1 AND character_id = $2
			FOR UPDATE
		`, mailID, charID).Scan(&existingClaimed, &existingDeleted)
		if err != nil && !errors.Is(err, pgx.ErrNoRows) {
			return fmt.Errorf("store: check mail receipt (%d, %d): %w", mailID, charID, err)
		}
		if err == nil {
			if existingDeleted != nil {
				return ErrNotFound
			}
			if existingClaimed != nil {
				return ErrMailAlreadyClaimed
			}
		}

		if meta.scope == "account" {
			var accountClaimed bool
			if err := tx.QueryRow(ctx, `
				SELECT EXISTS (
					SELECT 1
					FROM liveops_mail_receipts
					WHERE mail_id = $1
					  AND account_id = $2
					  AND mail_scope = 'account'
					  AND claimed_at IS NOT NULL
				)
			`, mailID, accountID).Scan(&accountClaimed); err != nil {
				return fmt.Errorf("store: check account claim (%d, %d): %w", mailID, accountID, err)
			}
			if accountClaimed {
				return ErrMailAlreadyClaimed
			}
		}

		// Pre-check carry slots BEFORE inserting or updating claimed_at so a full
		// inventory never consumes the mail attachment.
		if meta.attachment.ItemID > 0 && meta.attachment.ItemQty > 0 && freeCarrySlots < 1 {
			return ErrInventoryFull
		}

		tag, err := tx.Exec(ctx, `
			INSERT INTO liveops_mail_receipts (mail_id, character_id, account_id, mail_scope, read_at, claimed_at)
			VALUES ($1, $2, $3, $4, $5, $5)
			ON CONFLICT (mail_id, character_id) DO UPDATE SET
				read_at    = COALESCE(liveops_mail_receipts.read_at, EXCLUDED.read_at),
				claimed_at = EXCLUDED.claimed_at
			WHERE liveops_mail_receipts.claimed_at IS NULL
			  AND liveops_mail_receipts.deleted_at IS NULL
		`, mailID, charID, accountID, meta.scope, now)
		if err != nil {
			if isUniqueViolation(err) {
				return ErrMailAlreadyClaimed
			}
			return fmt.Errorf("store: claim mail (%d, %d): %w", mailID, charID, err)
		}
		if tag.RowsAffected() == 0 {
			return ErrMailAlreadyClaimed
		}

		result = MailClaimResult{
			MailID:         mailID,
			AlreadyClaimed: false,
			Attachment:     meta.attachment,
			ClaimedAt:      now,
		}
		return nil
	})
	if err != nil {
		return nil, err
	}
	return &result, nil
}

// DeleteCharacterMail soft-deletes a mail for charID in liveops_mail_receipts.
func (r *Repository) DeleteCharacterMail(ctx context.Context, charID, mailID int64) error {
	if charID <= 0 || mailID <= 0 {
		return fmt.Errorf("%w: character_id and mail_id must be positive", ErrInvalidArgument)
	}
	now := time.Now().UTC()
	return r.withTx(ctx, func(tx pgx.Tx) error {
		accountID, meta, err := verifyMailEligibilityTx(ctx, tx, charID, mailID, now)
		if err != nil {
			return err
		}
		if _, err := tx.Exec(ctx, `
			INSERT INTO liveops_mail_receipts (mail_id, character_id, account_id, mail_scope, read_at, deleted_at)
			VALUES ($1, $2, $3, $4, $5, $5)
			ON CONFLICT (mail_id, character_id) DO UPDATE SET
				read_at    = COALESCE(liveops_mail_receipts.read_at, EXCLUDED.read_at),
				deleted_at = COALESCE(liveops_mail_receipts.deleted_at, EXCLUDED.deleted_at)
		`, mailID, charID, accountID, meta.scope, now); err != nil {
			return fmt.Errorf("store: delete mail %d for char %d: %w", mailID, charID, err)
		}
		return nil
	})
}

// GetSettlementByKey fetches a settlement record by its unique settlement_key.
func (r *Repository) GetSettlementByKey(ctx context.Context, settlementKey string) (*LiveOpsSettlement, error) {
	if r == nil || r.pool == nil {
		return nil, fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}
	settlementKey = strings.TrimSpace(settlementKey)
	if settlementKey == "" {
		return nil, fmt.Errorf("%w: settlement_key is required", ErrInvalidArgument)
	}
	var (
		rec        LiveOpsSettlement
		summaryRaw []byte
		mailIDsRaw []byte
	)
	err := r.pool.QueryRow(ctx, `
		SELECT id, settlement_key, settlement_type, server_id, season_id,
		       status, summary_json, reward_mail_ids, settled_by, settled_at
		FROM liveops_settlements
		WHERE settlement_key = $1
	`, settlementKey).Scan(
		&rec.ID, &rec.SettlementKey, &rec.SettlementType, &rec.ServerID, &rec.SeasonID,
		&rec.Status, &summaryRaw, &mailIDsRaw, &rec.SettledBy, &rec.SettledAt,
	)
	if errors.Is(err, pgx.ErrNoRows) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("store: get settlement %q: %w", settlementKey, err)
	}
	if err := UnmarshalJSONB(summaryRaw, &rec.Summary, "settlement summary_json"); err != nil {
		return nil, err
	}
	if err := UnmarshalJSONB(mailIDsRaw, &rec.RewardMailIDs, "settlement reward_mail_ids"); err != nil {
		return nil, err
	}
	return &rec, nil
}

// ListSettlements returns recent settlement records ordered newest first.
func (r *Repository) ListSettlements(ctx context.Context, limit int) ([]LiveOpsSettlement, error) {
	if r == nil || r.pool == nil {
		return nil, fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}
	if limit <= 0 {
		limit = 50
	}
	if limit > 200 {
		limit = 200
	}
	rows, err := r.pool.Query(ctx, `
		SELECT id, settlement_key, settlement_type, server_id, season_id,
		       status, summary_json, reward_mail_ids, settled_by, settled_at
		FROM liveops_settlements
		ORDER BY settled_at DESC, id DESC
		LIMIT $1
	`, limit)
	if err != nil {
		return nil, fmt.Errorf("store: list settlements: %w", err)
	}
	defer rows.Close()

	var out []LiveOpsSettlement
	for rows.Next() {
		var (
			rec        LiveOpsSettlement
			summaryRaw []byte
			mailIDsRaw []byte
		)
		if err := rows.Scan(
			&rec.ID, &rec.SettlementKey, &rec.SettlementType, &rec.ServerID, &rec.SeasonID,
			&rec.Status, &summaryRaw, &mailIDsRaw, &rec.SettledBy, &rec.SettledAt,
		); err != nil {
			return nil, fmt.Errorf("store: scan settlement: %w", err)
		}
		if err := UnmarshalJSONB(summaryRaw, &rec.Summary, "settlement summary_json"); err != nil {
			return nil, err
		}
		if err := UnmarshalJSONB(mailIDsRaw, &rec.RewardMailIDs, "settlement reward_mail_ids"); err != nil {
			return nil, err
		}
		out = append(out, rec)
	}
	if err := rows.Err(); err != nil {
		return nil, fmt.Errorf("store: iterate settlements: %w", err)
	}
	return out, nil
}

// RecordSettlement inserts an idempotent settlement record; duplicate settlement_key returns ErrSettlementAlreadyExists.
func (r *Repository) RecordSettlement(ctx context.Context, rec LiveOpsSettlement) (*LiveOpsSettlement, error) {
	if r == nil || r.pool == nil {
		return nil, fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}
	rec.SettlementKey = strings.TrimSpace(rec.SettlementKey)
	rec.SettlementType = strings.TrimSpace(rec.SettlementType)
	if rec.SettlementKey == "" {
		return nil, fmt.Errorf("%w: settlement_key is required", ErrInvalidArgument)
	}
	if !isValidSettlementType(rec.SettlementType) {
		return nil, fmt.Errorf("%w: invalid settlement_type %q", ErrInvalidArgument, rec.SettlementType)
	}
	rec.Status = strings.TrimSpace(rec.Status)
	if rec.Status == "" {
		rec.Status = "completed"
	}
	rec.SettledBy = strings.TrimSpace(rec.SettledBy)
	if rec.SettledBy == "" {
		rec.SettledBy = "admin"
	}
	if rec.SeasonID <= 0 {
		rec.SeasonID = 1
	}
	summary := rec.Summary
	if summary == nil {
		summary = map[string]any{}
	}
	summaryJSON, err := json.Marshal(summary)
	if err != nil {
		return nil, fmt.Errorf("store: marshal settlement summary_json: %w", err)
	}
	mailIDs := rec.RewardMailIDs
	if mailIDs == nil {
		mailIDs = []int64{}
	}
	mailIDsJSON, err := json.Marshal(mailIDs)
	if err != nil {
		return nil, fmt.Errorf("store: marshal settlement reward_mail_ids: %w", err)
	}

	var (
		out        LiveOpsSettlement
		summaryRaw []byte
		mailIDsRaw []byte
	)
	err = r.pool.QueryRow(ctx, `
		INSERT INTO liveops_settlements (
			settlement_key, settlement_type, server_id, season_id,
			status, summary_json, reward_mail_ids, settled_by, settled_at
		) VALUES ($1, $2, $3, $4, $5, $6::jsonb, $7::jsonb, $8, NOW())
		RETURNING id, settlement_key, settlement_type, server_id, season_id,
		          status, summary_json, reward_mail_ids, settled_by, settled_at
	`, rec.SettlementKey, rec.SettlementType, rec.ServerID, rec.SeasonID, rec.Status, summaryJSON, mailIDsJSON, rec.SettledBy).Scan(
		&out.ID, &out.SettlementKey, &out.SettlementType, &out.ServerID, &out.SeasonID,
		&out.Status, &summaryRaw, &mailIDsRaw, &out.SettledBy, &out.SettledAt,
	)
	if err != nil {
		if isUniqueViolation(err) {
			return nil, ErrSettlementAlreadyExists
		}
		return nil, fmt.Errorf("store: record settlement %q: %w", rec.SettlementKey, err)
	}
	if err := UnmarshalJSONB(summaryRaw, &out.Summary, "settlement summary_json"); err != nil {
		return nil, err
	}
	if err := UnmarshalJSONB(mailIDsRaw, &out.RewardMailIDs, "settlement reward_mail_ids"); err != nil {
		return nil, err
	}
	return &out, nil
}

// ListGuildMemberCharacterIDs returns all non-deleted character IDs belonging to guildID
// along with the optional leader_char_id from the guilds table.
func (r *Repository) ListGuildMemberCharacterIDs(ctx context.Context, guildID uint16) ([]int64, *int64, error) {
	if r == nil || r.pool == nil {
		return nil, nil, fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}
	if guildID == 0 {
		return nil, nil, fmt.Errorf("%w: guild_id must be positive", ErrInvalidArgument)
	}

	rows, err := r.pool.Query(ctx, `
		SELECT id
		FROM characters
		WHERE guild_id = $1 AND deleted_at IS NULL
		ORDER BY id ASC
	`, int32(guildID))
	if err != nil {
		return nil, nil, fmt.Errorf("store: list guild %d member character IDs: %w", guildID, err)
	}
	defer rows.Close()

	var memberIDs []int64
	for rows.Next() {
		var id int64
		if err := rows.Scan(&id); err != nil {
			return nil, nil, fmt.Errorf("store: scan guild member character id: %w", err)
		}
		memberIDs = append(memberIDs, id)
	}
	if err := rows.Err(); err != nil {
		return nil, nil, fmt.Errorf("store: iterate guild member character IDs: %w", err)
	}

	var leaderCharID *int64
	err = r.pool.QueryRow(ctx, `
		SELECT leader_char_id
		FROM guilds
		WHERE guild_id = $1
	`, int32(guildID)).Scan(&leaderCharID)
	if err != nil && !errors.Is(err, pgx.ErrNoRows) {
		return nil, nil, fmt.Errorf("store: lookup guild %d leader: %w", guildID, err)
	}

	return memberIDs, leaderCharID, nil
}

// ListTopCharactersByLevel returns top non-deleted characters ordered by (level DESC, exp DESC, id ASC).
func (r *Repository) ListTopCharactersByLevel(ctx context.Context, serverID int, limit int) ([]RankingEntry, error) {
	if r == nil || r.pool == nil {
		return nil, fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}
	if limit <= 0 {
		limit = 50
	}
	if limit > 200 {
		limit = 200
	}
	rows, err := r.pool.Query(ctx, `
		SELECT id, name, class_id, level, exp, updated_at
		FROM characters
		WHERE server_id = $1 AND deleted_at IS NULL
		ORDER BY level DESC, exp DESC, id ASC
		LIMIT $2
	`, serverID, limit)
	if err != nil {
		return nil, fmt.Errorf("store: list top characters by level: %w", err)
	}
	defer rows.Close()

	var out []RankingEntry
	var rank int32
	for rows.Next() {
		rank++
		var (
			charID int64
			e      RankingEntry
		)
		if err := rows.Scan(&charID, &e.CharacterName, &e.ClassID, &e.Level, &e.Score, &e.UpdatedAt); err != nil {
			return nil, fmt.Errorf("store: scan top character: %w", err)
		}
		idCopy := charID
		e.Category = "level"
		e.ServerID = serverID
		e.CharacterID = &idCopy
		e.RankPosition = rank
		out = append(out, e)
	}
	if err := rows.Err(); err != nil {
		return nil, fmt.Errorf("store: iterate top characters: %w", err)
	}
	return out, nil
}

// ListArenaWinStandings aggregates Royal Arena wins per character inside [startsAt, endsAt].
func (r *Repository) ListArenaWinStandings(ctx context.Context, startsAt, endsAt time.Time, limit int) ([]ArenaWinStanding, error) {
	if r == nil || r.pool == nil {
		return nil, fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}
	if limit <= 0 {
		limit = 50
	}
	if limit > 200 {
		limit = 200
	}
	if endsAt.IsZero() {
		endsAt = time.Now().UTC()
	}
	rows, err := r.pool.Query(ctx, `
		SELECT c.id, c.name, c.class_id, c.level, COUNT(*) AS wins, MAX(r.completed_at) AS last_win_at
		FROM royal_arena_results r
		JOIN characters c ON c.id = r.winner_character_id AND c.deleted_at IS NULL
		WHERE r.winner_character_id > 0
		  AND r.completed_at >= $1
		  AND r.completed_at <= $2
		GROUP BY c.id, c.name, c.class_id, c.level
		ORDER BY wins DESC, last_win_at ASC, c.id ASC
		LIMIT $3
	`, startsAt.UTC(), endsAt.UTC(), limit)
	if err != nil {
		return nil, fmt.Errorf("store: list arena win standings: %w", err)
	}
	defer rows.Close()

	var out []ArenaWinStanding
	for rows.Next() {
		var s ArenaWinStanding
		if err := rows.Scan(&s.CharacterID, &s.CharacterName, &s.ClassID, &s.Level, &s.Wins, &s.LastWinAt); err != nil {
			return nil, fmt.Errorf("store: scan arena win standing: %w", err)
		}
		out = append(out, s)
	}
	if err := rows.Err(); err != nil {
		return nil, fmt.Errorf("store: iterate arena win standings: %w", err)
	}
	return out, nil
}

// ListGuildStandings returns top guilds ordered by (fame DESC, level DESC, guild_id ASC).
func (r *Repository) ListGuildStandings(ctx context.Context, limit int) ([]GuildStanding, error) {
	if r == nil || r.pool == nil {
		return nil, fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}
	if limit <= 0 {
		limit = 50
	}
	if limit > 200 {
		limit = 200
	}
	rows, err := r.pool.Query(ctx, `
		SELECT g.guild_id, g.name, g.fame, g.level, g.leader_char_id,
		       COUNT(c.id)::int AS member_count
		FROM guilds g
		LEFT JOIN characters c ON c.guild_id = g.guild_id AND c.deleted_at IS NULL
		WHERE g.guild_id > 0
		GROUP BY g.guild_id, g.name, g.fame, g.level, g.leader_char_id
		ORDER BY g.fame DESC, g.level DESC, g.guild_id ASC
		LIMIT $1
	`, limit)
	if err != nil {
		return nil, fmt.Errorf("store: list guild standings: %w", err)
	}
	defer rows.Close()

	var out []GuildStanding
	for rows.Next() {
		var (
			gid int32
			s   GuildStanding
		)
		if err := rows.Scan(&gid, &s.Name, &s.Fame, &s.Level, &s.LeaderCharID, &s.MemberCount); err != nil {
			return nil, fmt.Errorf("store: scan guild standing: %w", err)
		}
		s.GuildID = uint16(gid)
		out = append(out, s)
	}
	if err := rows.Err(); err != nil {
		return nil, fmt.Errorf("store: iterate guild standings: %w", err)
	}
	return out, nil
}

// ReplaceRankingsCategory atomically replaces all ranking rows for (category, serverID).
func (r *Repository) ReplaceRankingsCategory(ctx context.Context, category string, serverID int, entries []RankingEntry) error {
	category = strings.TrimSpace(category)
	if category == "" {
		return fmt.Errorf("%w: ranking category is required", ErrInvalidArgument)
	}
	return r.withTx(ctx, func(tx pgx.Tx) error {
		if _, err := tx.Exec(ctx, `
			DELETE FROM rankings
			WHERE category = $1 AND server_id = $2
		`, category, serverID); err != nil {
			return fmt.Errorf("store: clear rankings (%s, %d): %w", category, serverID, err)
		}
		for i, e := range entries {
			name := strings.TrimSpace(e.CharacterName)
			if name == "" {
				return fmt.Errorf("%w: ranking entry[%d] character_name is required", ErrInvalidArgument, i)
			}
			rankPos := e.RankPosition
			if rankPos <= 0 {
				rankPos = int32(i + 1)
			}
			if _, err := tx.Exec(ctx, `
				INSERT INTO rankings (
					category, server_id, character_id, character_name,
					class_id, level, score, rank_position, updated_at
				) VALUES ($1, $2, $3, $4, $5, $6, $7, $8, NOW())
			`, category, serverID, e.CharacterID, name, e.ClassID, e.Level, e.Score, rankPos); err != nil {
				return fmt.Errorf("store: insert ranking (%s, %q): %w", category, name, err)
			}
		}
		return nil
	})
}

// InsertAdminAuditLog writes a GM administrative action row into admin_audit_logs (migration 0005).
func (r *Repository) InsertAdminAuditLog(ctx context.Context, entry AdminAuditLog) error {
	if r == nil || r.pool == nil {
		return fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}
	action := strings.TrimSpace(entry.Action)
	if action == "" {
		return fmt.Errorf("%w: audit action is required", ErrInvalidArgument)
	}
	actor := strings.TrimSpace(entry.Actor)
	if actor == "" {
		actor = "admin"
	}
	details := entry.Details
	if details == nil {
		details = map[string]any{}
	}
	detailsJSON, err := json.Marshal(details)
	if err != nil {
		return fmt.Errorf("store: marshal admin audit details: %w", err)
	}
	if _, err := r.pool.Exec(ctx, `
		INSERT INTO admin_audit_logs (actor, action, target, reason, details)
		VALUES ($1, $2, $3, $4, $5::jsonb)
	`, actor, action, strings.TrimSpace(entry.Target), strings.TrimSpace(entry.Reason), detailsJSON); err != nil {
		return fmt.Errorf("store: insert admin audit log (%s): %w", action, err)
	}
	return nil
}
