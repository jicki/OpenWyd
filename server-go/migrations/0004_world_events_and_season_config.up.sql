-- 0004_world_events_and_season_config.up.sql
-- Persistent world event state (Kefra boss / global buff), Royal Arena match history,
-- and dynamic season configuration table for Phase 09 / Phase 11 GM API.

CREATE TABLE kefra_state (
    id                INTEGER     PRIMARY KEY CHECK (id = 1),
    is_dead           BOOLEAN     NOT NULL DEFAULT FALSE,
    killed_at_epoch   BIGINT      NOT NULL DEFAULT 0,
    reset_at_epoch    BIGINT      NOT NULL DEFAULT 0,
    buff_expires_epoch BIGINT     NOT NULL DEFAULT 0,
    killer_guild_id   INTEGER     NOT NULL DEFAULT 0,
    buff_active       BOOLEAN     NOT NULL DEFAULT FALSE,
    updated_at        TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

INSERT INTO kefra_state (id) VALUES (1) ON CONFLICT (id) DO NOTHING;

CREATE TABLE royal_arena_results (
    id                  BIGSERIAL   PRIMARY KEY,
    match_id            TEXT        NOT NULL,
    winner_character_id BIGINT      NOT NULL DEFAULT 0,
    participant_count   INTEGER     NOT NULL DEFAULT 0,
    duration_sec        INTEGER     NOT NULL DEFAULT 0,
    rewards_json        JSONB       NOT NULL DEFAULT '{}'::jsonb,
    completed_at        TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    CONSTRAINT uq_royal_arena_results_match_id UNIQUE (match_id)
);

CREATE INDEX ix_royal_arena_results_completed
    ON royal_arena_results (completed_at DESC, id DESC);

CREATE TABLE season_configs (
    season_id    INTEGER     PRIMARY KEY,
    name         TEXT        NOT NULL DEFAULT '',
    starts_at    TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    ends_at      TIMESTAMPTZ NOT NULL DEFAULT NOW() + INTERVAL '90 days',
    active       BOOLEAN     NOT NULL DEFAULT FALSE,
    config_json  JSONB       NOT NULL DEFAULT '{}'::jsonb,
    updated_at   TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE INDEX ix_season_configs_active
    ON season_configs (active, season_id DESC);

ALTER TABLE season_progress
    ADD COLUMN IF NOT EXISTS mission_caps JSONB NOT NULL DEFAULT '{}'::jsonb;
