-- 0003_wydm_extensions.up.sql
-- WYD M gameplay extensions: multi-slot skill presets, enhancement pity/transfer records, and season pass progress.

CREATE TABLE character_skill_presets (
    id           BIGSERIAL   PRIMARY KEY,
    character_id BIGINT      NOT NULL REFERENCES characters(id) ON DELETE CASCADE,
    preset_index SMALLINT    NOT NULL CHECK (preset_index >= 0 AND preset_index < 16),
    name         TEXT        NOT NULL DEFAULT '',
    hotbar_slots JSONB       NOT NULL DEFAULT '[]'::jsonb,
    is_active    BOOLEAN     NOT NULL DEFAULT FALSE,
    created_at   TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    updated_at   TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    CONSTRAINT uq_character_skill_presets_char_idx UNIQUE (character_id, preset_index)
);

CREATE INDEX ix_character_skill_presets_char
    ON character_skill_presets (character_id);

CREATE TABLE enhance_transfer_records (
    id                   BIGSERIAL   PRIMARY KEY,
    idempotency_key      TEXT        NOT NULL,
    character_id         BIGINT      NOT NULL REFERENCES characters(id) ON DELETE CASCADE,
    source_item_id       BIGINT,
    target_item_id       BIGINT,
    source_enhance_level SMALLINT    NOT NULL DEFAULT 0,
    target_enhance_level SMALLINT    NOT NULL DEFAULT 0,
    pity_counter         INTEGER     NOT NULL DEFAULT 0,
    transferred_attrs    JSONB       NOT NULL DEFAULT '{}'::jsonb,
    status               TEXT        NOT NULL DEFAULT 'completed',
    created_at           TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    CONSTRAINT uq_enhance_transfer_idempotency UNIQUE (idempotency_key)
);

CREATE INDEX ix_enhance_transfer_char
    ON enhance_transfer_records (character_id, created_at DESC);

CREATE TABLE season_progress (
    id              BIGSERIAL   PRIMARY KEY,
    season_id       TEXT        NOT NULL,
    account_id      BIGINT      NOT NULL REFERENCES accounts(id) ON DELETE CASCADE,
    character_id    BIGINT      REFERENCES characters(id) ON DELETE SET NULL,
    points          BIGINT      NOT NULL DEFAULT 0,
    tier            INTEGER     NOT NULL DEFAULT 0,
    claimed_rewards JSONB       NOT NULL DEFAULT '[]'::jsonb,
    extra_data      JSONB       NOT NULL DEFAULT '{}'::jsonb,
    created_at      TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    updated_at      TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    CONSTRAINT uq_season_progress_season_account UNIQUE (season_id, account_id)
);

CREATE INDEX ix_season_progress_leaderboard
    ON season_progress (season_id, points DESC);
