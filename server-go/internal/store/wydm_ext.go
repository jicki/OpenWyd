package store

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"strings"
	"time"

	"github.com/jackc/pgx/v5"
)

// SkillPreset represents one WYD M skill hotbar preset for a character.
type SkillPreset struct {
	ID          int64
	CharacterID int64
	PresetIndex int16
	Name        string
	HotbarSlots []int32
	IsActive    bool
	CreatedAt   time.Time
	UpdatedAt   time.Time
}

// EnhanceTransferRecord represents a WYD M equipment enhancement pity /
// attribute transfer audit record.
type EnhanceTransferRecord struct {
	ID                 int64
	IdempotencyKey     string
	CharacterID        int64
	SourceItemID       *int64
	TargetItemID       *int64
	SourceEnhanceLevel int16
	TargetEnhanceLevel int16
	PityCounter        int32
	TransferredAttrs   map[string]any
	Status             string
	CreatedAt          time.Time
}

// SeasonProgress represents a WYD M Season Pass / seasonal server progress record.
type SeasonProgress struct {
	ID             int64
	SeasonID       string
	AccountID      int64
	CharacterID    *int64
	Points         int64
	Tier           int32
	ClaimedRewards []string
	ExtraData      map[string]any
	MissionCaps    map[string]any
	CreatedAt      time.Time
	UpdatedAt      time.Time
}

// ResolvedSession aggregates real PostgreSQL account/character primary keys
// and persisted WYD M state used to hydrate a TMSrv player session on login.
type ResolvedSession struct {
	AccountID      int64
	CharacterID    int64
	Presets        []SkillPreset
	PityCounter    int32
	SeasonProgress *SeasonProgress
}

// KefraState represents the persistent singleton Kefra world boss & buff state.
type KefraState struct {
	IsDead           bool
	KilledAtEpoch    int64
	ResetAtEpoch     int64
	BuffExpiresEpoch int64
	KillerGuildID    int32
	BuffActive       bool
	UpdatedAt        time.Time
}

// RoyalArenaResult represents a persisted Royal Arena match settlement record.
type RoyalArenaResult struct {
	ID                int64
	MatchID           string
	WinnerCharacterID int64
	ParticipantCount  int32
	DurationSec       int32
	Rewards           map[string]any
	CompletedAt       time.Time
}

// SeasonConfig represents a configured seasonal cycle in season_configs.
type SeasonConfig struct {
	SeasonID  int32
	Name      string
	StartsAt  time.Time
	EndsAt    time.Time
	Active    bool
	Config    map[string]any
	UpdatedAt time.Time
}

// UpsertSkillPreset inserts or updates a character's skill preset at preset.PresetIndex.
// When preset.IsActive is true, all other presets for charID are atomically marked inactive.
func (r *Repository) UpsertSkillPreset(ctx context.Context, charID int64, preset SkillPreset) error {
	if charID <= 0 {
		return fmt.Errorf("%w: invalid character_id %d", ErrInvalidArgument, charID)
	}
	if preset.PresetIndex < 0 || preset.PresetIndex >= 16 {
		return fmt.Errorf("%w: preset_index %d out of range [0, 15]", ErrInvalidArgument, preset.PresetIndex)
	}

	slots := preset.HotbarSlots
	if slots == nil {
		slots = []int32{}
	}
	slotsJSON, err := json.Marshal(slots)
	if err != nil {
		return fmt.Errorf("store: marshal hotbar_slots: %w", err)
	}

	return r.withTx(ctx, func(tx pgx.Tx) error {
		if preset.IsActive {
			if _, err := tx.Exec(ctx, `
				UPDATE character_skill_presets
				SET is_active = FALSE, updated_at = NOW()
				WHERE character_id = $1 AND preset_index <> $2 AND is_active = TRUE
			`, charID, preset.PresetIndex); err != nil {
				return fmt.Errorf("store: deactivate other skill presets: %w", err)
			}
		}

		if _, err := tx.Exec(ctx, `
			INSERT INTO character_skill_presets (
				character_id, preset_index, name, hotbar_slots, is_active
			) VALUES ($1, $2, $3, $4, $5)
			ON CONFLICT (character_id, preset_index) DO UPDATE SET
				name         = EXCLUDED.name,
				hotbar_slots = EXCLUDED.hotbar_slots,
				is_active    = EXCLUDED.is_active,
				updated_at   = NOW()
		`, charID, preset.PresetIndex, preset.Name, slotsJSON, preset.IsActive); err != nil {
			return fmt.Errorf("store: upsert skill preset (%d, %d): %w", charID, preset.PresetIndex, err)
		}
		return nil
	})
}

// ListSkillPresets returns all saved skill presets for charID ordered by preset_index.
func (r *Repository) ListSkillPresets(ctx context.Context, charID int64) ([]SkillPreset, error) {
	rows, err := r.pool.Query(ctx, `
		SELECT id, character_id, preset_index, name, hotbar_slots, is_active, created_at, updated_at
		FROM character_skill_presets
		WHERE character_id = $1
		ORDER BY preset_index ASC
	`, charID)
	if err != nil {
		return nil, fmt.Errorf("store: list skill presets for char %d: %w", charID, err)
	}
	defer rows.Close()

	var presets []SkillPreset
	for rows.Next() {
		var p SkillPreset
		var slotsRaw []byte
		if err := rows.Scan(
			&p.ID, &p.CharacterID, &p.PresetIndex, &p.Name,
			&slotsRaw, &p.IsActive, &p.CreatedAt, &p.UpdatedAt,
		); err != nil {
			return nil, fmt.Errorf("store: scan skill preset: %w", err)
		}
		if len(slotsRaw) > 0 {
			if err := json.Unmarshal(slotsRaw, &p.HotbarSlots); err != nil {
				return nil, fmt.Errorf("store: unmarshal hotbar_slots: %w", err)
			}
		}
		presets = append(presets, p)
	}
	if err := rows.Err(); err != nil {
		return nil, fmt.Errorf("store: iterate skill presets: %w", err)
	}
	return presets, nil
}

// RecordEnhanceTransfer records an idempotent WYD M enhancement pity/attribute
// transfer event and writes a corresponding entry to item_audit_logs in the
// same ACID transaction.
func (r *Repository) RecordEnhanceTransfer(ctx context.Context, rec EnhanceTransferRecord) error {
	if strings.TrimSpace(rec.IdempotencyKey) == "" {
		return fmt.Errorf("%w: idempotency_key is required", ErrInvalidArgument)
	}
	if rec.CharacterID <= 0 {
		return fmt.Errorf("%w: invalid character_id %d", ErrInvalidArgument, rec.CharacterID)
	}
	status := strings.TrimSpace(rec.Status)
	if status == "" {
		status = "completed"
	}

	attrsJSON := []byte("{}")
	if len(rec.TransferredAttrs) > 0 {
		var err error
		attrsJSON, err = json.Marshal(rec.TransferredAttrs)
		if err != nil {
			return fmt.Errorf("store: marshal transferred_attrs: %w", err)
		}
	}

	eventID, err := newUUIDv4()
	if err != nil {
		return err
	}

	return r.withTx(ctx, func(tx pgx.Tx) error {
		var recID int64
		err := tx.QueryRow(ctx, `
			INSERT INTO enhance_transfer_records (
				idempotency_key, character_id, source_item_id, target_item_id,
				source_enhance_level, target_enhance_level, pity_counter,
				transferred_attrs, status
			) VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9)
			ON CONFLICT (idempotency_key) DO NOTHING
			RETURNING id
		`,
			rec.IdempotencyKey, rec.CharacterID, rec.SourceItemID, rec.TargetItemID,
			rec.SourceEnhanceLevel, rec.TargetEnhanceLevel, rec.PityCounter,
			attrsJSON, status,
		).Scan(&recID)
		if errors.Is(err, pgx.ErrNoRows) {
			return ErrDuplicateIdempotencyKey
		}
		if err != nil {
			return fmt.Errorf("store: insert enhance transfer record: %w", err)
		}

		auditSnapshot, err := json.Marshal(map[string]any{
			"enhance_transfer_id":  recID,
			"character_id":         rec.CharacterID,
			"source_item_id":       rec.SourceItemID,
			"target_item_id":       rec.TargetItemID,
			"source_enhance_level": rec.SourceEnhanceLevel,
			"target_enhance_level": rec.TargetEnhanceLevel,
			"pity_counter":         rec.PityCounter,
			"transferred_attrs":    rec.TransferredAttrs,
			"status":               status,
		})
		if err != nil {
			return fmt.Errorf("store: marshal enhance transfer audit snapshot: %w", err)
		}

		if _, err := tx.Exec(ctx, `
			INSERT INTO item_audit_logs (
				event_id, idempotency_key, actor_id, action, item_snapshot
			) VALUES ($1, $2, $3, 'enhance_transfer', $4)
		`, eventID, "enhance:"+rec.IdempotencyKey, rec.CharacterID, auditSnapshot); err != nil {
			if isUniqueViolation(err) {
				return ErrDuplicateIdempotencyKey
			}
			return fmt.Errorf("store: insert enhance transfer audit log: %w", err)
		}

		return nil
	})
}

// ListEnhanceTransfers returns recent enhancement transfer records for charID.
func (r *Repository) ListEnhanceTransfers(ctx context.Context, charID int64, limit int) ([]EnhanceTransferRecord, error) {
	if limit <= 0 {
		limit = 50
	}
	rows, err := r.pool.Query(ctx, `
		SELECT id, idempotency_key, character_id, source_item_id, target_item_id,
		       source_enhance_level, target_enhance_level, pity_counter,
		       transferred_attrs, status, created_at
		FROM enhance_transfer_records
		WHERE character_id = $1
		ORDER BY created_at DESC, id DESC
		LIMIT $2
	`, charID, limit)
	if err != nil {
		return nil, fmt.Errorf("store: list enhance transfers for char %d: %w", charID, err)
	}
	defer rows.Close()

	var result []EnhanceTransferRecord
	for rows.Next() {
		var rec EnhanceTransferRecord
		var attrsRaw []byte
		if err := rows.Scan(
			&rec.ID, &rec.IdempotencyKey, &rec.CharacterID, &rec.SourceItemID, &rec.TargetItemID,
			&rec.SourceEnhanceLevel, &rec.TargetEnhanceLevel, &rec.PityCounter,
			&attrsRaw, &rec.Status, &rec.CreatedAt,
		); err != nil {
			return nil, fmt.Errorf("store: scan enhance transfer: %w", err)
		}
		if len(attrsRaw) > 0 && string(attrsRaw) != "{}" {
			_ = json.Unmarshal(attrsRaw, &rec.TransferredAttrs)
		}
		result = append(result, rec)
	}
	if err := rows.Err(); err != nil {
		return nil, fmt.Errorf("store: iterate enhance transfers: %w", err)
	}
	return result, nil
}

// UpsertSeasonProgress inserts or updates an account's WYD M seasonal progress.
func (r *Repository) UpsertSeasonProgress(ctx context.Context, prog SeasonProgress) error {
	if strings.TrimSpace(prog.SeasonID) == "" || prog.AccountID <= 0 {
		return fmt.Errorf("%w: season_id and account_id are required", ErrInvalidArgument)
	}

	rewards := prog.ClaimedRewards
	if rewards == nil {
		rewards = []string{}
	}
	rewardsJSON, err := json.Marshal(rewards)
	if err != nil {
		return fmt.Errorf("store: marshal claimed_rewards: %w", err)
	}
	extraJSON := []byte("{}")
	if len(prog.ExtraData) > 0 {
		extraJSON, err = json.Marshal(prog.ExtraData)
		if err != nil {
			return fmt.Errorf("store: marshal extra_data: %w", err)
		}
	}
	missionCapsJSON := []byte("{}")
	if len(prog.MissionCaps) > 0 {
		missionCapsJSON, err = json.Marshal(prog.MissionCaps)
		if err != nil {
			return fmt.Errorf("store: marshal mission_caps: %w", err)
		}
	}

	_, err = r.pool.Exec(ctx, `
		INSERT INTO season_progress (
			season_id, account_id, character_id, points, tier, claimed_rewards, extra_data, mission_caps
		) VALUES ($1, $2, $3, $4, $5, $6, $7, $8)
		ON CONFLICT (season_id, account_id) DO UPDATE SET
			character_id    = EXCLUDED.character_id,
			points          = EXCLUDED.points,
			tier            = EXCLUDED.tier,
			claimed_rewards = EXCLUDED.claimed_rewards,
			extra_data      = EXCLUDED.extra_data,
			mission_caps    = EXCLUDED.mission_caps,
			updated_at      = NOW()
	`, prog.SeasonID, prog.AccountID, prog.CharacterID, prog.Points, prog.Tier, rewardsJSON, extraJSON, missionCapsJSON)
	if err != nil {
		return fmt.Errorf("store: upsert season progress (%s, %d): %w", prog.SeasonID, prog.AccountID, err)
	}
	return nil
}

// GetSeasonProgress fetches an account's progress for seasonID.
func (r *Repository) GetSeasonProgress(ctx context.Context, seasonID string, accountID int64) (*SeasonProgress, error) {
	if strings.TrimSpace(seasonID) == "" || accountID <= 0 {
		return nil, fmt.Errorf("%w: season_id and account_id are required", ErrInvalidArgument)
	}
	var (
		prog           SeasonProgress
		rewardsRaw     []byte
		extraRaw       []byte
		missionCapsRaw []byte
	)
	err := r.pool.QueryRow(ctx, `
		SELECT id, season_id, account_id, character_id, points, tier,
		       claimed_rewards, extra_data, mission_caps, created_at, updated_at
		FROM season_progress
		WHERE season_id = $1 AND account_id = $2
	`, seasonID, accountID).Scan(
		&prog.ID, &prog.SeasonID, &prog.AccountID, &prog.CharacterID,
		&prog.Points, &prog.Tier, &rewardsRaw, &extraRaw, &missionCapsRaw, &prog.CreatedAt, &prog.UpdatedAt,
	)
	if errors.Is(err, pgx.ErrNoRows) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("store: get season progress (%s, %d): %w", seasonID, accountID, err)
	}
	if len(rewardsRaw) > 0 {
		_ = json.Unmarshal(rewardsRaw, &prog.ClaimedRewards)
	}
	if len(extraRaw) > 0 && string(extraRaw) != "{}" {
		_ = json.Unmarshal(extraRaw, &prog.ExtraData)
	}
	if len(missionCapsRaw) > 0 && string(missionCapsRaw) != "{}" {
		_ = json.Unmarshal(missionCapsRaw, &prog.MissionCaps)
	}
	return &prog, nil
}

// ResolveSession resolves an account username + character slot (0..3) into real
// PostgreSQL primary keys and loads the character's skill presets, latest
// enhancement pity counter, and account seasonal progress in one read-only tx.
func (r *Repository) ResolveSession(ctx context.Context, username string, slot int16, seasonID string) (*ResolvedSession, error) {
	username = strings.TrimSpace(username)
	if username == "" {
		return nil, fmt.Errorf("%w: account username is required", ErrInvalidArgument)
	}
	if slot < 0 || slot >= 4 {
		return nil, fmt.Errorf("%w: slot %d out of range [0, 3]", ErrInvalidArgument, slot)
	}
	seasonID = strings.TrimSpace(seasonID)

	var out ResolvedSession
	err := r.withReadOnlyTx(ctx, func(tx pgx.Tx) error {
		if err := tx.QueryRow(ctx, `
			SELECT a.id, c.id
			FROM accounts a
			JOIN characters c ON c.account_id = a.id
			WHERE LOWER(a.username) = LOWER($1)
			  AND c.slot = $2
			  AND c.deleted_at IS NULL
		`, username, slot).Scan(&out.AccountID, &out.CharacterID); err != nil {
			if errors.Is(err, pgx.ErrNoRows) {
				return ErrNotFound
			}
			return fmt.Errorf("store: resolve session (%q, slot=%d): %w", username, slot, err)
		}

		rows, err := tx.Query(ctx, `
			SELECT id, character_id, preset_index, name, hotbar_slots, is_active, created_at, updated_at
			FROM character_skill_presets
			WHERE character_id = $1
			ORDER BY preset_index ASC
		`, out.CharacterID)
		if err != nil {
			return fmt.Errorf("store: resolve skill presets for char %d: %w", out.CharacterID, err)
		}
		defer rows.Close()

		for rows.Next() {
			var p SkillPreset
			var slotsRaw []byte
			if err := rows.Scan(
				&p.ID, &p.CharacterID, &p.PresetIndex, &p.Name,
				&slotsRaw, &p.IsActive, &p.CreatedAt, &p.UpdatedAt,
			); err != nil {
				rows.Close()
				return fmt.Errorf("store: scan resolved skill preset: %w", err)
			}
			if len(slotsRaw) > 0 {
				if err := json.Unmarshal(slotsRaw, &p.HotbarSlots); err != nil {
					rows.Close()
					return fmt.Errorf("store: unmarshal resolved hotbar_slots: %w", err)
				}
			}
			out.Presets = append(out.Presets, p)
		}
		rows.Close()
		if err := rows.Err(); err != nil {
			return fmt.Errorf("store: iterate resolved skill presets: %w", err)
		}

		var pity int32
		err = tx.QueryRow(ctx, `
			SELECT pity_counter
			FROM enhance_transfer_records
			WHERE character_id = $1
			  AND status LIKE 'enhance_%'
			ORDER BY created_at DESC, id DESC
			LIMIT 1
		`, out.CharacterID).Scan(&pity)
		if err != nil && !errors.Is(err, pgx.ErrNoRows) {
			return fmt.Errorf("store: resolve pity counter for char %d: %w", out.CharacterID, err)
		}
		if err == nil {
			out.PityCounter = pity
		}

		if seasonID != "" {
			var (
				prog           SeasonProgress
				rewardsRaw     []byte
				extraRaw       []byte
				missionCapsRaw []byte
			)
			err = tx.QueryRow(ctx, `
				SELECT id, season_id, account_id, character_id, points, tier,
				       claimed_rewards, extra_data, mission_caps, created_at, updated_at
				FROM season_progress
				WHERE season_id = $1 AND account_id = $2
			`, seasonID, out.AccountID).Scan(
				&prog.ID, &prog.SeasonID, &prog.AccountID, &prog.CharacterID,
				&prog.Points, &prog.Tier, &rewardsRaw, &extraRaw, &missionCapsRaw, &prog.CreatedAt, &prog.UpdatedAt,
			)
			if err != nil && !errors.Is(err, pgx.ErrNoRows) {
				return fmt.Errorf("store: resolve season progress (%s, %d): %w", seasonID, out.AccountID, err)
			}
			if err == nil {
				if len(rewardsRaw) > 0 {
					_ = json.Unmarshal(rewardsRaw, &prog.ClaimedRewards)
				}
				if len(extraRaw) > 0 && string(extraRaw) != "{}" {
					_ = json.Unmarshal(extraRaw, &prog.ExtraData)
				}
				if len(missionCapsRaw) > 0 && string(missionCapsRaw) != "{}" {
					_ = json.Unmarshal(missionCapsRaw, &prog.MissionCaps)
				}
				out.SeasonProgress = &prog
			}
		}

		return nil
	})
	if err != nil {
		return nil, err
	}
	return &out, nil
}

// GetKefraState loads the singleton Kefra boss state (id = 1).
// If no row exists yet, it returns the default alive state without error.
func (r *Repository) GetKefraState(ctx context.Context) (*KefraState, error) {
	var st KefraState
	err := r.pool.QueryRow(ctx, `
		SELECT is_dead, killed_at_epoch, reset_at_epoch, buff_expires_epoch,
		       killer_guild_id, buff_active, updated_at
		FROM kefra_state
		WHERE id = 1
	`).Scan(
		&st.IsDead, &st.KilledAtEpoch, &st.ResetAtEpoch, &st.BuffExpiresEpoch,
		&st.KillerGuildID, &st.BuffActive, &st.UpdatedAt,
	)
	if errors.Is(err, pgx.ErrNoRows) {
		return &KefraState{}, nil
	}
	if err != nil {
		return nil, fmt.Errorf("store: get kefra state: %w", err)
	}
	return &st, nil
}

// UpsertKefraState persists the singleton Kefra boss state (id = 1).
func (r *Repository) UpsertKefraState(ctx context.Context, state KefraState) error {
	if state.KilledAtEpoch < 0 || state.ResetAtEpoch < 0 || state.BuffExpiresEpoch < 0 || state.KillerGuildID < 0 {
		return fmt.Errorf("%w: kefra epochs and killer_guild_id must be non-negative", ErrInvalidArgument)
	}
	_, err := r.pool.Exec(ctx, `
		INSERT INTO kefra_state (
			id, is_dead, killed_at_epoch, reset_at_epoch, buff_expires_epoch,
			killer_guild_id, buff_active, updated_at
		) VALUES (1, $1, $2, $3, $4, $5, $6, NOW())
		ON CONFLICT (id) DO UPDATE SET
			is_dead            = EXCLUDED.is_dead,
			killed_at_epoch    = EXCLUDED.killed_at_epoch,
			reset_at_epoch     = EXCLUDED.reset_at_epoch,
			buff_expires_epoch = EXCLUDED.buff_expires_epoch,
			killer_guild_id    = EXCLUDED.killer_guild_id,
			buff_active        = EXCLUDED.buff_active,
			updated_at         = NOW()
	`, state.IsDead, state.KilledAtEpoch, state.ResetAtEpoch, state.BuffExpiresEpoch,
		state.KillerGuildID, state.BuffActive)
	if err != nil {
		return fmt.Errorf("store: upsert kefra state: %w", err)
	}
	return nil
}

// RecordRoyalArenaResult inserts a Royal Arena match settlement idempotently by match_id.
// Returns ErrDuplicateIdempotencyKey if match_id already exists.
func (r *Repository) RecordRoyalArenaResult(ctx context.Context, rec RoyalArenaResult) (int64, error) {
	matchID := strings.TrimSpace(rec.MatchID)
	if matchID == "" {
		return 0, fmt.Errorf("%w: match_id is required", ErrInvalidArgument)
	}
	if rec.WinnerCharacterID < 0 || rec.ParticipantCount < 0 || rec.DurationSec < 0 {
		return 0, fmt.Errorf("%w: winner_character_id, participant_count, and duration_sec must be non-negative", ErrInvalidArgument)
	}
	rewardsJSON := []byte("{}")
	if len(rec.Rewards) > 0 {
		var err error
		rewardsJSON, err = json.Marshal(rec.Rewards)
		if err != nil {
			return 0, fmt.Errorf("store: marshal royal arena rewards: %w", err)
		}
	}

	var id int64
	err := r.pool.QueryRow(ctx, `
		INSERT INTO royal_arena_results (
			match_id, winner_character_id, participant_count, duration_sec, rewards_json
		) VALUES ($1, $2, $3, $4, $5)
		ON CONFLICT (match_id) DO NOTHING
		RETURNING id
	`, matchID, rec.WinnerCharacterID, rec.ParticipantCount, rec.DurationSec, rewardsJSON).Scan(&id)
	if errors.Is(err, pgx.ErrNoRows) {
		return 0, ErrDuplicateIdempotencyKey
	}
	if err != nil {
		return 0, fmt.Errorf("store: insert royal arena result (%q): %w", matchID, err)
	}
	return id, nil
}

// ListRoyalArenaResults returns the most recent Royal Arena match results.
func (r *Repository) ListRoyalArenaResults(ctx context.Context, limit int) ([]RoyalArenaResult, error) {
	if limit <= 0 {
		limit = 50
	}
	rows, err := r.pool.Query(ctx, `
		SELECT id, match_id, winner_character_id, participant_count, duration_sec,
		       rewards_json, completed_at
		FROM royal_arena_results
		ORDER BY completed_at DESC, id DESC
		LIMIT $1
	`, limit)
	if err != nil {
		return nil, fmt.Errorf("store: list royal arena results: %w", err)
	}
	defer rows.Close()

	var results []RoyalArenaResult
	for rows.Next() {
		var rec RoyalArenaResult
		var rewardsRaw []byte
		if err := rows.Scan(
			&rec.ID, &rec.MatchID, &rec.WinnerCharacterID, &rec.ParticipantCount,
			&rec.DurationSec, &rewardsRaw, &rec.CompletedAt,
		); err != nil {
			return nil, fmt.Errorf("store: scan royal arena result: %w", err)
		}
		if len(rewardsRaw) > 0 && string(rewardsRaw) != "{}" {
			_ = json.Unmarshal(rewardsRaw, &rec.Rewards)
		}
		results = append(results, rec)
	}
	if err := rows.Err(); err != nil {
		return nil, fmt.Errorf("store: iterate royal arena results: %w", err)
	}
	return results, nil
}

// GetActiveSeasonConfig returns the currently active season configuration from season_configs.
func (r *Repository) GetActiveSeasonConfig(ctx context.Context) (*SeasonConfig, error) {
	var (
		cfg    SeasonConfig
		rawCfg []byte
	)
	err := r.pool.QueryRow(ctx, `
		SELECT season_id, name, starts_at, ends_at, active, config_json, updated_at
		FROM season_configs
		WHERE active = TRUE
		ORDER BY season_id DESC
		LIMIT 1
	`).Scan(&cfg.SeasonID, &cfg.Name, &cfg.StartsAt, &cfg.EndsAt, &cfg.Active, &rawCfg, &cfg.UpdatedAt)
	if errors.Is(err, pgx.ErrNoRows) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("store: get active season config: %w", err)
	}
	if len(rawCfg) > 0 && string(rawCfg) != "{}" {
		_ = json.Unmarshal(rawCfg, &cfg.Config)
	}
	return &cfg, nil
}
