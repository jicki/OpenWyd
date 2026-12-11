package store

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"strings"
	"time"

	"github.com/jackc/pgx/v5"

	"openwyd/server-go/internal/protocol"
)

// CharacterRecord represents a normalized character row in PostgreSQL.
// ClassID supports 0..4 (TK=0, FM=1, BM=2, HT=3, Warrior=4).
type CharacterRecord struct {
	ID           int64
	AccountID    int64
	ServerID     int
	Slot         int16
	Name         string
	ClassID      int16
	ClassMaster  int16
	Clan         int16
	Merchant     int16
	GuildID      int32
	GuildLevel   int16
	Level        int16
	Exp          int64
	Coin         int64
	PosX         int32
	PosY         int32
	BaseScore    protocol.Score
	CurrentScore protocol.Score
	Learned      [2]uint32
	ShortSkills  [protocol.ShortSkillLength]byte
	MobExtra     []byte
	CurrentKill  int32
	TotalKill    int32
	DeletedAt    *time.Time
	CreatedAt    time.Time
	UpdatedAt    time.Time
}

// CreateCharacter inserts a new character row (allowing ClassID 0..4 including
// the 5th class Warrior) and enforces case-insensitive global name uniqueness
// and per-account slot uniqueness.
func (r *Repository) CreateCharacter(ctx context.Context, rec *CharacterRecord) (int64, error) {
	if rec == nil {
		return 0, fmt.Errorf("%w: nil character", ErrInvalidArgument)
	}
	if strings.TrimSpace(rec.Name) == "" {
		return 0, fmt.Errorf("%w: empty character name", ErrInvalidArgument)
	}
	if rec.ClassID < 0 || rec.ClassID > 4 {
		return 0, fmt.Errorf("%w: class_id %d out of range [0, 4]", ErrInvalidArgument, rec.ClassID)
	}
	if rec.Slot < 0 || rec.Slot >= 16 {
		return 0, fmt.Errorf("%w: slot %d out of range [0, 15]", ErrInvalidArgument, rec.Slot)
	}

	baseScoreJSON, err := json.Marshal(rec.BaseScore)
	if err != nil {
		return 0, fmt.Errorf("store: marshal base_score: %w", err)
	}
	currScoreJSON, err := json.Marshal(rec.CurrentScore)
	if err != nil {
		return 0, fmt.Errorf("store: marshal current_score: %w", err)
	}
	learned := int64((uint64(rec.Learned[1]) << 32) | uint64(rec.Learned[0]))
	mobExtra := rec.MobExtra
	if mobExtra == nil {
		mobExtra = []byte{}
	}

	var id int64
	err = r.pool.QueryRow(ctx, `
		INSERT INTO characters (
			account_id, server_id, slot, name, class_id, class_master, clan, merchant,
			guild_id, guild_level, level, exp, coin, pos_x, pos_y,
			base_score, current_score, learned_skills, short_skills, mob_extra,
			current_kill, total_kill
		) VALUES (
			$1, $2, $3, $4, $5, $6, $7, $8,
			$9, $10, $11, $12, $13, $14, $15,
			$16, $17, $18, $19, $20,
			$21, $22
		)
		RETURNING id
	`,
		rec.AccountID, rec.ServerID, rec.Slot, rec.Name, rec.ClassID, rec.ClassMaster, rec.Clan, rec.Merchant,
		rec.GuildID, rec.GuildLevel, rec.Level, rec.Exp, rec.Coin, rec.PosX, rec.PosY,
		baseScoreJSON, currScoreJSON, learned, rec.ShortSkills[:], mobExtra,
		rec.CurrentKill, rec.TotalKill,
	).Scan(&id)
	if err != nil {
		if isUniqueViolation(err) {
			return 0, fmt.Errorf("%w: character %q / slot %d", ErrAlreadyExists, rec.Name, rec.Slot)
		}
		return 0, fmt.Errorf("store: create character %q: %w", rec.Name, err)
	}
	rec.ID = id
	return id, nil
}

func scanCharacterRow(row pgx.Row) (*CharacterRecord, error) {
	var (
		rec           CharacterRecord
		baseScoreRaw  []byte
		currScoreRaw  []byte
		learned       int64
		shortSkillRaw []byte
	)
	err := row.Scan(
		&rec.ID, &rec.AccountID, &rec.ServerID, &rec.Slot, &rec.Name,
		&rec.ClassID, &rec.ClassMaster, &rec.Clan, &rec.Merchant,
		&rec.GuildID, &rec.GuildLevel, &rec.Level, &rec.Exp, &rec.Coin, &rec.PosX, &rec.PosY,
		&baseScoreRaw, &currScoreRaw, &learned, &shortSkillRaw, &rec.MobExtra,
		&rec.CurrentKill, &rec.TotalKill, &rec.DeletedAt, &rec.CreatedAt, &rec.UpdatedAt,
	)
	if errors.Is(err, pgx.ErrNoRows) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, err
	}
	if len(baseScoreRaw) > 0 {
		_ = json.Unmarshal(baseScoreRaw, &rec.BaseScore)
	}
	if len(currScoreRaw) > 0 {
		_ = json.Unmarshal(currScoreRaw, &rec.CurrentScore)
	}
	u := uint64(learned)
	rec.Learned[0] = uint32(u & 0xFFFFFFFF)
	rec.Learned[1] = uint32(u >> 32)
	copy(rec.ShortSkills[:], shortSkillRaw)
	return &rec, nil
}

const characterSelectColumns = `
	id, account_id, server_id, slot, name,
	class_id, class_master, clan, merchant,
	guild_id, guild_level, level, exp, coin, pos_x, pos_y,
	base_score, current_score, learned_skills, short_skills, mob_extra,
	current_kill, total_kill, deleted_at, created_at, updated_at
`

// GetCharacterByID fetches an active character by primary key.
func (r *Repository) GetCharacterByID(ctx context.Context, charID int64) (*CharacterRecord, error) {
	rec, err := scanCharacterRow(r.pool.QueryRow(ctx, `
		SELECT `+characterSelectColumns+`
		FROM characters
		WHERE id = $1 AND deleted_at IS NULL
	`, charID))
	if err != nil {
		if errors.Is(err, ErrNotFound) {
			return nil, ErrNotFound
		}
		return nil, fmt.Errorf("store: get character %d: %w", charID, err)
	}
	return rec, nil
}

// GetCharacterByName fetches an active character case-insensitively by name.
func (r *Repository) GetCharacterByName(ctx context.Context, name string) (*CharacterRecord, error) {
	if strings.TrimSpace(name) == "" {
		return nil, fmt.Errorf("%w: empty character name", ErrInvalidArgument)
	}
	rec, err := scanCharacterRow(r.pool.QueryRow(ctx, `
		SELECT `+characterSelectColumns+`
		FROM characters
		WHERE LOWER(name) = LOWER($1) AND deleted_at IS NULL
	`, name))
	if err != nil {
		if errors.Is(err, ErrNotFound) {
			return nil, ErrNotFound
		}
		return nil, fmt.Errorf("store: get character %q: %w", name, err)
	}
	return rec, nil
}

// ListCharactersByAccount returns all active characters owned by accountID ordered by slot.
func (r *Repository) ListCharactersByAccount(ctx context.Context, accountID int64) ([]CharacterRecord, error) {
	return listCharactersByAccount(ctx, r.pool, accountID)
}

func listCharactersByAccount(ctx context.Context, q rowQuerier, accountID int64) ([]CharacterRecord, error) {
	rows, err := q.Query(ctx, `
		SELECT `+characterSelectColumns+`
		FROM characters
		WHERE account_id = $1 AND deleted_at IS NULL
		ORDER BY slot ASC
	`, accountID)
	if err != nil {
		return nil, fmt.Errorf("store: list characters for account %d: %w", accountID, err)
	}
	defer rows.Close()

	var result []CharacterRecord
	for rows.Next() {
		rec, err := scanCharacterRow(rows)
		if err != nil {
			return nil, fmt.Errorf("store: scan character row: %w", err)
		}
		result = append(result, *rec)
	}
	if err := rows.Err(); err != nil {
		return nil, fmt.Errorf("store: iterate characters: %w", err)
	}
	return result, nil
}

// SoftDeleteCharacter marks the active character at (accountID, slot) as deleted.
func (r *Repository) SoftDeleteCharacter(ctx context.Context, accountID int64, slot int16) error {
	tag, err := r.pool.Exec(ctx, `
		UPDATE characters
		SET deleted_at = NOW(), updated_at = NOW()
		WHERE account_id = $1 AND slot = $2 AND deleted_at IS NULL
	`, accountID, slot)
	if err != nil {
		return fmt.Errorf("store: soft-delete character (%d, %d): %w", accountID, slot, err)
	}
	if tag.RowsAffected() == 0 {
		return ErrNotFound
	}
	return nil
}
