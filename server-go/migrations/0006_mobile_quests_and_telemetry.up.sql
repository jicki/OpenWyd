-- 0006_mobile_quests_and_telemetry.up.sql
-- Go-owned WYD M mobile main quest progression (Q01..Q10) and server-authoritative funnel telemetry.

CREATE TABLE character_quest_progress (
    character_id   BIGINT      NOT NULL REFERENCES characters(id) ON DELETE CASCADE,
    quest_id       INTEGER     NOT NULL,
    status         TEXT        NOT NULL DEFAULT 'in_progress'
                               CHECK (status IN ('in_progress', 'completed', 'claimed')),
    progress_count INTEGER     NOT NULL DEFAULT 0 CHECK (progress_count >= 0),
    updated_at     TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    claimed_at     TIMESTAMPTZ,
    PRIMARY KEY (character_id, quest_id)
);

CREATE INDEX ix_character_quest_progress_status
    ON character_quest_progress (character_id, status);

CREATE TABLE client_funnel_events (
    id           BIGSERIAL   PRIMARY KEY,
    account_id   BIGINT      REFERENCES accounts(id) ON DELETE SET NULL,
    character_id BIGINT      REFERENCES characters(id) ON DELETE SET NULL,
    event_name   TEXT        NOT NULL,
    payload_json JSONB       NOT NULL DEFAULT '{}'::jsonb,
    created_at   TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE INDEX ix_client_funnel_events_event_created
    ON client_funnel_events (event_name, created_at DESC);

CREATE INDEX ix_client_funnel_events_account_created
    ON client_funnel_events (account_id, created_at DESC)
    WHERE account_id IS NOT NULL;
