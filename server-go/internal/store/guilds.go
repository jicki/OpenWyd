package store

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"strings"
	"time"

	"github.com/jackc/pgx/v5"

	"openwyd/server-go/internal/savefmt"
)

// GuildRelation represents a diplomatic or siege relationship between two guilds.
type GuildRelation struct {
	ID            int64
	GuildID       uint16
	TargetGuildID uint16
	RelationType  string // "ally", "war", or "siege_owner"
	Metadata      map[string]any
	UpdatedAt     time.Time
}

// RankingEntry represents a single leaderboard row in the rankings table.
type RankingEntry struct {
	ID            int64
	Category      string
	ServerID      int
	CharacterID   *int64
	CharacterName string
	ClassID       int16
	Level         int16
	Score         int64
	RankPosition  int32
	UpdatedAt     time.Time
}

func isZeroBytes(b []byte) bool {
	for _, c := range b {
		if c != 0 {
			return false
		}
	}
	return true
}

// UpsertGuild persists a single savefmt.GuildInfoEntry along with its 60-byte
// raw_compat_blob for lossless CFileDB Common/GuildInfo reconstruction.
func (r *Repository) UpsertGuild(ctx context.Context, entry savefmt.GuildInfoEntry, name string) error {
	raw, err := entry.MarshalBinary()
	if err != nil {
		return fmt.Errorf("store: marshal guild %d: %w", entry.GuildID, err)
	}
	_, err = r.pool.Exec(ctx, `
		INSERT INTO guilds (
			guild_id, name, clan, citizen, fame, level,
			sub_leader_1, sub_leader_2, sub_leader_3,
			sub1, sub2, sub3, raw_pad, raw_compat_blob
		) VALUES (
			$1, $2, $3, $4, $5, $6,
			$7, $8, $9,
			$10, $11, $12, $13, $14
		)
		ON CONFLICT (guild_id) DO UPDATE SET
			name            = CASE WHEN EXCLUDED.name <> '' THEN EXCLUDED.name ELSE guilds.name END,
			clan            = EXCLUDED.clan,
			citizen         = EXCLUDED.citizen,
			fame            = EXCLUDED.fame,
			level           = EXCLUDED.level,
			sub_leader_1    = EXCLUDED.sub_leader_1,
			sub_leader_2    = EXCLUDED.sub_leader_2,
			sub_leader_3    = EXCLUDED.sub_leader_3,
			sub1            = EXCLUDED.sub1,
			sub2            = EXCLUDED.sub2,
			sub3            = EXCLUDED.sub3,
			raw_pad         = EXCLUDED.raw_pad,
			raw_compat_blob = EXCLUDED.raw_compat_blob,
			updated_at      = NOW()
	`,
		int32(entry.GuildID), name, int16(entry.Clan), int16(entry.Citizen), int32(entry.Fame), entry.Nivel,
		entry.SubLeaderName[0], entry.SubLeaderName[1], entry.SubLeaderName[2],
		int16(entry.Sub1), int16(entry.Sub2), int16(entry.Sub3), int16(entry.Pad), raw,
	)
	if err != nil {
		if isUniqueViolation(err) {
			return fmt.Errorf("%w: guild name %q", ErrAlreadyExists, name)
		}
		return fmt.Errorf("store: upsert guild %d: %w", entry.GuildID, err)
	}
	return nil
}

// GetGuild loads a single GuildInfoEntry by guildID.
func (r *Repository) GetGuild(ctx context.Context, guildID uint16) (*savefmt.GuildInfoEntry, error) {
	var (
		clan, citizen, sub1, sub2, sub3, rawPad int16
		fame, level                             int32
		subL1, subL2, subL3                     string
		rawBlob                                 []byte
	)
	err := r.pool.QueryRow(ctx, `
		SELECT clan, citizen, fame, level,
		       sub_leader_1, sub_leader_2, sub_leader_3,
		       sub1, sub2, sub3, raw_pad, raw_compat_blob
		FROM guilds
		WHERE guild_id = $1
	`, int32(guildID)).Scan(
		&clan, &citizen, &fame, &level,
		&subL1, &subL2, &subL3,
		&sub1, &sub2, &sub3, &rawPad, &rawBlob,
	)
	if errors.Is(err, pgx.ErrNoRows) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("store: get guild %d: %w", guildID, err)
	}
	if len(rawBlob) == savefmt.GuildInfoRecordSize {
		entry, err := savefmt.ParseGuildInfoRecord(rawBlob, guildID)
		if err != nil {
			return nil, fmt.Errorf("store: parse guild %d blob: %w", guildID, err)
		}
		return &entry, nil
	}
	entry := savefmt.GuildInfoEntry{
		GuildID:       guildID,
		Fame:          int16(fame),
		SubLeaderName: [3]string{subL1, subL2, subL3},
		Clan:          int8(clan),
		Citizen:       int8(citizen),
		Sub1:          int8(sub1),
		Sub2:          int8(sub2),
		Sub3:          int8(sub3),
		Pad:           byte(rawPad),
		Nivel:         level,
	}
	return &entry, nil
}

func upsertGuildTx(ctx context.Context, tx pgx.Tx, e savefmt.GuildInfoEntry, raw []byte) error {
	if _, err := tx.Exec(ctx, `
		INSERT INTO guilds (
			guild_id, name, clan, citizen, fame, level,
			sub_leader_1, sub_leader_2, sub_leader_3,
			sub1, sub2, sub3, raw_pad, raw_compat_blob
		) VALUES (
			$1, '', $2, $3, $4, $5,
			$6, $7, $8,
			$9, $10, $11, $12, $13
		)
		ON CONFLICT (guild_id) DO UPDATE SET
			clan            = EXCLUDED.clan,
			citizen         = EXCLUDED.citizen,
			fame            = EXCLUDED.fame,
			level           = EXCLUDED.level,
			sub_leader_1    = EXCLUDED.sub_leader_1,
			sub_leader_2    = EXCLUDED.sub_leader_2,
			sub_leader_3    = EXCLUDED.sub_leader_3,
			sub1            = EXCLUDED.sub1,
			sub2            = EXCLUDED.sub2,
			sub3            = EXCLUDED.sub3,
			raw_pad         = EXCLUDED.raw_pad,
			raw_compat_blob = EXCLUDED.raw_compat_blob,
			updated_at      = NOW()
	`,
		int32(e.GuildID), int16(e.Clan), int16(e.Citizen), int32(e.Fame), e.Nivel,
		e.SubLeaderName[0], e.SubLeaderName[1], e.SubLeaderName[2],
		int16(e.Sub1), int16(e.Sub2), int16(e.Sub3), int16(e.Pad), raw,
	); err != nil {
		return fmt.Errorf("store: save guild %d: %w", e.GuildID, err)
	}
	return nil
}

// SaveGuildTable persists all non-zero entries of a Common/GuildInfo table in a
// single ACID transaction so LoadGuildTable can reconstruct the exact 65,536-slot
// binary file (3,932,160 bytes) losslessly.
func (r *Repository) SaveGuildTable(ctx context.Context, entries []savefmt.GuildInfoEntry) error {
	if len(entries) > savefmt.GuildInfoTableCount {
		return fmt.Errorf("%w: guild table has %d entries (max %d)", ErrInvalidArgument, len(entries), savefmt.GuildInfoTableCount)
	}

	return r.withTx(ctx, func(tx pgx.Tx) error {
		for _, e := range entries {
			raw, err := e.MarshalBinary()
			if err != nil {
				return fmt.Errorf("store: marshal guild %d: %w", e.GuildID, err)
			}
			if isZeroBytes(raw) {
				continue
			}
			if err := upsertGuildTx(ctx, tx, e, raw); err != nil {
				return err
			}
		}
		return nil
	})
}

// ReplaceGuildTable atomically replaces the guilds table contents to match the
// provided Common/GuildInfo table: non-zero entries are upserted (preserving
// relational metadata on surviving guilds) and any previously stored guild_id
// not present among the incoming non-zero entries is deleted in the same
// transaction.
func (r *Repository) ReplaceGuildTable(ctx context.Context, entries []savefmt.GuildInfoEntry) error {
	if len(entries) > savefmt.GuildInfoTableCount {
		return fmt.Errorf("%w: guild table has %d entries (max %d)", ErrInvalidArgument, len(entries), savefmt.GuildInfoTableCount)
	}

	return r.withTx(ctx, func(tx pgx.Tx) error {
		keepIDs := make([]int32, 0)
		for _, e := range entries {
			raw, err := e.MarshalBinary()
			if err != nil {
				return fmt.Errorf("store: marshal guild %d: %w", e.GuildID, err)
			}
			if isZeroBytes(raw) {
				continue
			}
			if err := upsertGuildTx(ctx, tx, e, raw); err != nil {
				return err
			}
			keepIDs = append(keepIDs, int32(e.GuildID))
		}
		if len(keepIDs) == 0 {
			if _, err := tx.Exec(ctx, `DELETE FROM guilds`); err != nil {
				return fmt.Errorf("store: clear stale guilds: %w", err)
			}
			return nil
		}
		if _, err := tx.Exec(ctx, `DELETE FROM guilds WHERE NOT (guild_id = ANY($1::int[]))`, keepIDs); err != nil {
			return fmt.Errorf("store: prune stale guilds: %w", err)
		}
		return nil
	})
}

// LoadGuildTable reconstructs the full 65,536-entry Common/GuildInfo table.
func (r *Repository) LoadGuildTable(ctx context.Context) ([]savefmt.GuildInfoEntry, error) {
	entries := make([]savefmt.GuildInfoEntry, savefmt.GuildInfoTableCount)
	for i := range entries {
		entries[i].GuildID = uint16(i)
	}

	rows, err := r.pool.Query(ctx, `
		SELECT guild_id, clan, citizen, fame, level,
		       sub_leader_1, sub_leader_2, sub_leader_3,
		       sub1, sub2, sub3, raw_pad, raw_compat_blob
		FROM guilds
		ORDER BY guild_id ASC
	`)
	if err != nil {
		return nil, fmt.Errorf("store: query guilds table: %w", err)
	}
	defer rows.Close()

	for rows.Next() {
		var (
			gid                                     int32
			clan, citizen, sub1, sub2, sub3, rawPad int16
			fame, level                             int32
			subL1, subL2, subL3                     string
			rawBlob                                 []byte
		)
		if err := rows.Scan(
			&gid, &clan, &citizen, &fame, &level,
			&subL1, &subL2, &subL3,
			&sub1, &sub2, &sub3, &rawPad, &rawBlob,
		); err != nil {
			return nil, fmt.Errorf("store: scan guild row: %w", err)
		}
		if gid < 0 || gid >= savefmt.GuildInfoTableCount {
			continue
		}
		if len(rawBlob) == savefmt.GuildInfoRecordSize {
			parsed, err := savefmt.ParseGuildInfoRecord(rawBlob, uint16(gid))
			if err != nil {
				return nil, fmt.Errorf("store: parse guild %d blob: %w", gid, err)
			}
			entries[gid] = parsed
		} else {
			entries[gid] = savefmt.GuildInfoEntry{
				GuildID:       uint16(gid),
				Fame:          int16(fame),
				SubLeaderName: [3]string{subL1, subL2, subL3},
				Clan:          int8(clan),
				Citizen:       int8(citizen),
				Sub1:          int8(sub1),
				Sub2:          int8(sub2),
				Sub3:          int8(sub3),
				Pad:           byte(rawPad),
				Nivel:         level,
			}
		}
	}
	if err := rows.Err(); err != nil {
		return nil, fmt.Errorf("store: iterate guilds: %w", err)
	}
	return entries, nil
}

// UpsertGuildRelation creates or updates a guild ally/war/siege_owner relation.
func (r *Repository) UpsertGuildRelation(ctx context.Context, guildID, targetGuildID uint16, relationType string, metadata map[string]any) error {
	switch relationType {
	case "ally", "war", "siege_owner":
	default:
		return fmt.Errorf("%w: invalid relation_type %q", ErrInvalidArgument, relationType)
	}
	metaJSON := []byte("{}")
	if len(metadata) > 0 {
		var err error
		metaJSON, err = json.Marshal(metadata)
		if err != nil {
			return fmt.Errorf("store: marshal guild relation metadata: %w", err)
		}
	}
	_, err := r.pool.Exec(ctx, `
		INSERT INTO guild_relations (guild_id, target_guild_id, relation_type, metadata)
		VALUES ($1, $2, $3, $4)
		ON CONFLICT (guild_id, target_guild_id, relation_type) DO UPDATE SET
			metadata   = EXCLUDED.metadata,
			updated_at = NOW()
	`, int32(guildID), int32(targetGuildID), relationType, metaJSON)
	if err != nil {
		return fmt.Errorf("store: upsert guild relation (%d -> %d, %s): %w", guildID, targetGuildID, relationType, err)
	}
	return nil
}

// ListGuildRelations returns all diplomatic/war relations initiated by guildID.
func (r *Repository) ListGuildRelations(ctx context.Context, guildID uint16) ([]GuildRelation, error) {
	rows, err := r.pool.Query(ctx, `
		SELECT id, guild_id, target_guild_id, relation_type, metadata, updated_at
		FROM guild_relations
		WHERE guild_id = $1
		ORDER BY id ASC
	`, int32(guildID))
	if err != nil {
		return nil, fmt.Errorf("store: list guild relations for %d: %w", guildID, err)
	}
	defer rows.Close()

	var result []GuildRelation
	for rows.Next() {
		var (
			rel       GuildRelation
			gid, tgid int32
			metaRaw   []byte
		)
		if err := rows.Scan(&rel.ID, &gid, &tgid, &rel.RelationType, &metaRaw, &rel.UpdatedAt); err != nil {
			return nil, fmt.Errorf("store: scan guild relation: %w", err)
		}
		rel.GuildID = uint16(gid)
		rel.TargetGuildID = uint16(tgid)
		if len(metaRaw) > 0 && string(metaRaw) != "{}" {
			_ = json.Unmarshal(metaRaw, &rel.Metadata)
		}
		result = append(result, rel)
	}
	if err := rows.Err(); err != nil {
		return nil, fmt.Errorf("store: iterate guild relations: %w", err)
	}
	return result, nil
}

// UpsertRanking inserts or updates a character leaderboard entry.
func (r *Repository) UpsertRanking(ctx context.Context, entry RankingEntry) error {
	if strings.TrimSpace(entry.Category) == "" || strings.TrimSpace(entry.CharacterName) == "" {
		return fmt.Errorf("%w: ranking category and character_name are required", ErrInvalidArgument)
	}
	var query string
	if entry.CharacterID != nil {
		query = `
			INSERT INTO rankings (
				category, server_id, character_id, character_name,
				class_id, level, score, rank_position
			) VALUES ($1, $2, $3, $4, $5, $6, $7, $8)
			ON CONFLICT (category, server_id, character_id) DO UPDATE SET
				character_name = EXCLUDED.character_name,
				class_id       = EXCLUDED.class_id,
				level          = EXCLUDED.level,
				score          = EXCLUDED.score,
				rank_position  = EXCLUDED.rank_position,
				updated_at     = NOW()
		`
	} else {
		query = `
			INSERT INTO rankings (
				category, server_id, character_id, character_name,
				class_id, level, score, rank_position
			) VALUES ($1, $2, $3, $4, $5, $6, $7, $8)
			ON CONFLICT (category, server_id, LOWER(character_name)) WHERE character_id IS NULL DO UPDATE SET
				character_name = EXCLUDED.character_name,
				class_id       = EXCLUDED.class_id,
				level          = EXCLUDED.level,
				score          = EXCLUDED.score,
				rank_position  = EXCLUDED.rank_position,
				updated_at     = NOW()
		`
	}
	_, err := r.pool.Exec(ctx, query,
		entry.Category, entry.ServerID, entry.CharacterID, entry.CharacterName,
		entry.ClassID, entry.Level, entry.Score, entry.RankPosition,
	)
	if err != nil {
		return fmt.Errorf("store: upsert ranking (%s, %q): %w", entry.Category, entry.CharacterName, err)
	}
	return nil
}

// ListRankings returns the top-N leaderboard entries ordered by score DESC, level DESC.
func (r *Repository) ListRankings(ctx context.Context, category string, serverID int, limit int) ([]RankingEntry, error) {
	if limit <= 0 {
		limit = 100
	}
	rows, err := r.pool.Query(ctx, `
		SELECT id, category, server_id, character_id, character_name,
		       class_id, level, score, rank_position, updated_at
		FROM rankings
		WHERE category = $1 AND server_id = $2
		ORDER BY score DESC, level DESC, id ASC
		LIMIT $3
	`, category, serverID, limit)
	if err != nil {
		return nil, fmt.Errorf("store: list rankings (%s, %d): %w", category, serverID, err)
	}
	defer rows.Close()

	var result []RankingEntry
	for rows.Next() {
		var e RankingEntry
		if err := rows.Scan(
			&e.ID, &e.Category, &e.ServerID, &e.CharacterID, &e.CharacterName,
			&e.ClassID, &e.Level, &e.Score, &e.RankPosition, &e.UpdatedAt,
		); err != nil {
			return nil, fmt.Errorf("store: scan ranking: %w", err)
		}
		result = append(result, e)
	}
	if err := rows.Err(); err != nil {
		return nil, fmt.Errorf("store: iterate rankings: %w", err)
	}
	return result, nil
}
