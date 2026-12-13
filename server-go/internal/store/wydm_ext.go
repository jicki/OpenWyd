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
	SeasonID  int32          `json:"season_id"`
	Name      string         `json:"name"`
	StartsAt  time.Time      `json:"starts_at"`
	EndsAt    time.Time      `json:"ends_at"`
	Active    bool           `json:"active"`
	Config    map[string]any `json:"config_json"`
	UpdatedAt time.Time      `json:"updated_at"`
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

// IsValidSeasonID reports whether seasonID is a safe season identifier
// matching ^[A-Za-z0-9][A-Za-z0-9_-]{0,63}$ (rejecting path traversal, SQL
// meta-characters, whitespace, and control bytes).
func IsValidSeasonID(seasonID string) bool {
	if len(seasonID) == 0 || len(seasonID) > 64 {
		return false
	}
	for i := 0; i < len(seasonID); i++ {
		c := seasonID[i]
		isAlphaNum := (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
		if i == 0 {
			if !isAlphaNum {
				return false
			}
			continue
		}
		if !isAlphaNum && c != '-' && c != '_' {
			return false
		}
	}
	return true
}

// UpsertSeasonProgress inserts or updates an account's WYD M seasonal progress.
func (r *Repository) UpsertSeasonProgress(ctx context.Context, prog SeasonProgress) error {
	seasonID := strings.TrimSpace(prog.SeasonID)
	if !IsValidSeasonID(seasonID) || prog.AccountID <= 0 {
		return fmt.Errorf("%w: valid season_id and positive account_id are required", ErrInvalidArgument)
	}
	if prog.Points < 0 || prog.Tier < 0 {
		return fmt.Errorf("%w: points and tier must be non-negative", ErrInvalidArgument)
	}
	if prog.CharacterID != nil && *prog.CharacterID <= 0 {
		return fmt.Errorf("%w: character_id must be positive when provided", ErrInvalidArgument)
	}
	prog.SeasonID = seasonID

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
		if fkErr := classifySeasonProgressFKError(err, prog.AccountID, prog.CharacterID); fkErr != nil {
			return fkErr
		}
		return fmt.Errorf("store: upsert season progress (%s, %d): %w", prog.SeasonID, prog.AccountID, err)
	}
	return nil
}

func classifySeasonProgressFKError(err error, accountID int64, characterID *int64) error {
	constraint, ok := foreignKeyConstraintName(err)
	if !ok {
		return nil
	}
	switch constraint {
	case "season_progress_account_id_fkey":
		return fmt.Errorf("%w: account %d", ErrNotFound, accountID)
	case "season_progress_character_id_fkey":
		if characterID != nil {
			return fmt.Errorf("%w: character %d", ErrNotFound, *characterID)
		}
		return fmt.Errorf("%w: character", ErrNotFound)
	default:
		if characterID != nil {
			return fmt.Errorf("%w: account %d or character %d (constraint %s)", ErrNotFound, accountID, *characterID, constraint)
		}
		return fmt.Errorf("%w: account %d (constraint %s)", ErrNotFound, accountID, constraint)
	}
}

// GetSeasonProgress fetches an account's progress for seasonID.
func (r *Repository) GetSeasonProgress(ctx context.Context, seasonID string, accountID int64) (*SeasonProgress, error) {
	seasonID = strings.TrimSpace(seasonID)
	if !IsValidSeasonID(seasonID) || accountID <= 0 {
		return nil, fmt.Errorf("%w: valid season_id and positive account_id are required", ErrInvalidArgument)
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
	if seasonID != "" && !IsValidSeasonID(seasonID) {
		return nil, fmt.Errorf("%w: invalid season_id", ErrInvalidArgument)
	}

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

// ItemAuditLog represents one row from item_audit_logs for GM economy auditing.
type ItemAuditLog struct {
	ID             int64
	EventID        string
	IdempotencyKey string
	ActorID        int64
	Action         string
	FromOwnerType  string
	FromOwnerID    int64
	FromSlot       int16
	ToOwnerType    string
	ToOwnerID      int64
	ToSlot         int16
	ItemSnapshot   map[string]any
	CreatedAt      time.Time
}

// AdminAuditLog represents one row from admin_audit_logs recording GM actions.
type AdminAuditLog struct {
	ID        int64
	Actor     string
	Action    string
	Target    string
	Reason    string
	Details   map[string]any
	CreatedAt time.Time
}

// ListItemAuditLogs queries recent item_audit_logs rows, optionally filtered by characterID (> 0).
func (r *Repository) ListItemAuditLogs(ctx context.Context, characterID int64, limit int) ([]ItemAuditLog, error) {
	if r == nil || r.pool == nil {
		return nil, fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}
	if characterID < 0 {
		return nil, fmt.Errorf("%w: character_id must be non-negative", ErrInvalidArgument)
	}
	if limit <= 0 {
		limit = 50
	}
	if limit > 200 {
		limit = 200
	}

	var (
		rows pgx.Rows
		err  error
	)
	if characterID > 0 {
		rows, err = r.pool.Query(ctx, `
			SELECT id, event_id, idempotency_key, actor_id, action,
			       from_owner_type, from_owner_id, from_slot,
			       to_owner_type, to_owner_id, to_slot,
			       item_snapshot, created_at
			FROM item_audit_logs
			WHERE actor_id = $1
			   OR (from_owner_type IN ('equip', 'carry') AND from_owner_id = $1)
			   OR (to_owner_type IN ('equip', 'carry') AND to_owner_id = $1)
			ORDER BY created_at DESC, id DESC
			LIMIT $2
		`, characterID, limit)
	} else {
		rows, err = r.pool.Query(ctx, `
			SELECT id, event_id, idempotency_key, actor_id, action,
			       from_owner_type, from_owner_id, from_slot,
			       to_owner_type, to_owner_id, to_slot,
			       item_snapshot, created_at
			FROM item_audit_logs
			ORDER BY created_at DESC, id DESC
			LIMIT $1
		`, limit)
	}
	if err != nil {
		return nil, fmt.Errorf("store: list item audit logs: %w", err)
	}
	defer rows.Close()

	var logs []ItemAuditLog
	for rows.Next() {
		var (
			entry       ItemAuditLog
			snapshotRaw []byte
		)
		if err := rows.Scan(
			&entry.ID, &entry.EventID, &entry.IdempotencyKey, &entry.ActorID, &entry.Action,
			&entry.FromOwnerType, &entry.FromOwnerID, &entry.FromSlot,
			&entry.ToOwnerType, &entry.ToOwnerID, &entry.ToSlot,
			&snapshotRaw, &entry.CreatedAt,
		); err != nil {
			return nil, fmt.Errorf("store: scan item audit log: %w", err)
		}
		if len(snapshotRaw) > 0 && string(snapshotRaw) != "{}" {
			_ = json.Unmarshal(snapshotRaw, &entry.ItemSnapshot)
		}
		logs = append(logs, entry)
	}
	if err := rows.Err(); err != nil {
		return nil, fmt.Errorf("store: iterate item audit logs: %w", err)
	}
	return logs, nil
}

// ListAdminAuditLogs returns recent GM administrative audit log entries ordered newest first.
func (r *Repository) ListAdminAuditLogs(ctx context.Context, limit int) ([]AdminAuditLog, error) {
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
		SELECT id, actor, action, target, reason, details, created_at
		FROM admin_audit_logs
		ORDER BY created_at DESC, id DESC
		LIMIT $1
	`, limit)
	if err != nil {
		return nil, fmt.Errorf("store: list admin audit logs: %w", err)
	}
	defer rows.Close()

	var logs []AdminAuditLog
	for rows.Next() {
		var (
			entry      AdminAuditLog
			detailsRaw []byte
		)
		if err := rows.Scan(
			&entry.ID, &entry.Actor, &entry.Action, &entry.Target, &entry.Reason,
			&detailsRaw, &entry.CreatedAt,
		); err != nil {
			return nil, fmt.Errorf("store: scan admin audit log: %w", err)
		}
		if len(detailsRaw) > 0 && string(detailsRaw) != "{}" {
			_ = json.Unmarshal(detailsRaw, &entry.Details)
		}
		logs = append(logs, entry)
	}
	if err := rows.Err(); err != nil {
		return nil, fmt.Errorf("store: iterate admin audit logs: %w", err)
	}
	return logs, nil
}

// SetActiveSeasonConfig atomically deactivates previous active seasons, upserts and
// activates cfg in season_configs, and writes an admin_audit_logs entry in the same tx.
func (r *Repository) SetActiveSeasonConfig(ctx context.Context, cfg SeasonConfig, actor, reason string) (*SeasonConfig, error) {
	if cfg.SeasonID <= 0 {
		return nil, fmt.Errorf("%w: season_id must be positive", ErrInvalidArgument)
	}
	name := strings.TrimSpace(cfg.Name)
	if name == "" {
		return nil, fmt.Errorf("%w: season name is required", ErrInvalidArgument)
	}
	actor = strings.TrimSpace(actor)
	if actor == "" {
		actor = "admin"
	}
	reason = strings.TrimSpace(reason)

	startsAt := cfg.StartsAt.UTC()
	if startsAt.IsZero() {
		startsAt = time.Now().UTC()
	}
	endsAt := cfg.EndsAt.UTC()
	if endsAt.IsZero() {
		endsAt = startsAt.Add(90 * 24 * time.Hour)
	}
	if !endsAt.After(startsAt) {
		return nil, fmt.Errorf("%w: ends_at must be after starts_at", ErrInvalidArgument)
	}

	cfgMap := cfg.Config
	if cfgMap == nil {
		cfgMap = map[string]any{}
	}
	cfgJSON, err := json.Marshal(cfgMap)
	if err != nil {
		return nil, fmt.Errorf("store: marshal season config_json: %w", err)
	}

	out := SeasonConfig{
		SeasonID: cfg.SeasonID,
		Name:     name,
		StartsAt: startsAt,
		EndsAt:   endsAt,
		Active:   true,
		Config:   cfgMap,
	}

	// Fixed transaction-scoped advisory lock key ("OWYD_SEA" in ASCII) serializing
	// concurrent active-season switches so only one row can remain active=TRUE.
	const seasonSwitchAdvisoryLockKey int64 = 0x4F5759445F534541

	err = r.withTx(ctx, func(tx pgx.Tx) error {
		if _, err := tx.Exec(ctx, `SELECT pg_advisory_xact_lock($1)`, seasonSwitchAdvisoryLockKey); err != nil {
			return fmt.Errorf("store: acquire season switch lock: %w", err)
		}

		if _, err := tx.Exec(ctx, `
			UPDATE season_configs
			SET active = FALSE, updated_at = NOW()
			WHERE active = TRUE AND season_id <> $1
		`, cfg.SeasonID); err != nil {
			return fmt.Errorf("store: deactivate previous seasons: %w", err)
		}

		if err := tx.QueryRow(ctx, `
			INSERT INTO season_configs (
				season_id, name, starts_at, ends_at, active, config_json, updated_at
			) VALUES ($1, $2, $3, $4, TRUE, $5, NOW())
			ON CONFLICT (season_id) DO UPDATE SET
				name        = EXCLUDED.name,
				starts_at   = EXCLUDED.starts_at,
				ends_at     = EXCLUDED.ends_at,
				active      = TRUE,
				config_json = EXCLUDED.config_json,
				updated_at  = NOW()
			RETURNING starts_at, ends_at, updated_at
		`, cfg.SeasonID, name, startsAt, endsAt, cfgJSON).Scan(&out.StartsAt, &out.EndsAt, &out.UpdatedAt); err != nil {
			return fmt.Errorf("store: upsert active season %d: %w", cfg.SeasonID, err)
		}

		detailsJSON, err := json.Marshal(map[string]any{
			"season_id":   out.SeasonID,
			"name":        out.Name,
			"starts_at":   out.StartsAt.UTC().Format(time.RFC3339),
			"ends_at":     out.EndsAt.UTC().Format(time.RFC3339),
			"config_json": cfgMap,
		})
		if err != nil {
			return fmt.Errorf("store: marshal season audit details: %w", err)
		}

		if _, err := tx.Exec(ctx, `
			INSERT INTO admin_audit_logs (actor, action, target, reason, details)
			VALUES ($1, 'season_activate', $2, $3, $4)
		`, actor, fmt.Sprintf("%d", out.SeasonID), reason, detailsJSON); err != nil {
			return fmt.Errorf("store: insert season admin audit log: %w", err)
		}
		return nil
	})
	if err != nil {
		return nil, err
	}
	return &out, nil
}
