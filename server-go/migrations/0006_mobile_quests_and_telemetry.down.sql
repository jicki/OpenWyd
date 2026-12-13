-- 0006_mobile_quests_and_telemetry.down.sql

DROP INDEX IF EXISTS ix_client_funnel_events_account_created;
DROP INDEX IF EXISTS ix_client_funnel_events_event_created;
DROP TABLE IF EXISTS client_funnel_events;

DROP INDEX IF EXISTS ix_character_quest_progress_status;
DROP TABLE IF EXISTS character_quest_progress;
