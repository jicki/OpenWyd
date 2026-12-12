-- 0004_world_events_and_season_config.down.sql

ALTER TABLE season_progress
    DROP COLUMN IF EXISTS mission_caps;

DROP TABLE IF EXISTS season_configs;
DROP TABLE IF EXISTS royal_arena_results;
DROP TABLE IF EXISTS kefra_state;
