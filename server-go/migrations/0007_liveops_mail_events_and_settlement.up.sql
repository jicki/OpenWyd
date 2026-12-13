-- 0007_liveops_mail_events_and_settlement.up.sql
-- R2 (L3) Live-Ops tables: dynamic config hot-reload, announcements, events,
-- authoritative mail & idempotent receipts, and periodic/event settlements.
-- All operational tables reserve server_id INTEGER NOT NULL DEFAULT 0 for R3 multi-server readiness.

CREATE TABLE liveops_configs (
    config_key   TEXT        PRIMARY KEY,
    version      BIGINT      NOT NULL DEFAULT 1 CHECK (version >= 1),
    payload_json JSONB       NOT NULL,
    updated_by   TEXT        NOT NULL DEFAULT 'system',
    updated_at   TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE TABLE liveops_announcements (
    id         BIGSERIAL   PRIMARY KEY,
    server_id  INTEGER     NOT NULL DEFAULT 0,
    title      TEXT        NOT NULL,
    body       TEXT        NOT NULL,
    category   TEXT        NOT NULL CHECK (category IN ('marquee', 'banner', 'maintenance')),
    priority   INTEGER     NOT NULL DEFAULT 0,
    starts_at  TIMESTAMPTZ NOT NULL,
    ends_at    TIMESTAMPTZ NOT NULL,
    active     BOOLEAN     NOT NULL DEFAULT TRUE,
    created_by TEXT        NOT NULL DEFAULT 'admin',
    updated_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    CONSTRAINT chk_liveops_announcements_window CHECK (ends_at > starts_at)
);

CREATE INDEX ix_liveops_announcements_active_window
    ON liveops_announcements (server_id, active, starts_at, ends_at, priority DESC, id DESC);

CREATE TABLE liveops_events (
    id          BIGSERIAL   PRIMARY KEY,
    server_id   INTEGER     NOT NULL DEFAULT 0,
    event_key   TEXT        NOT NULL UNIQUE,
    title       TEXT        NOT NULL,
    description TEXT        NOT NULL DEFAULT '',
    event_type  TEXT        NOT NULL CHECK (event_type IN ('double_exp', 'double_drop', 'login_bonus', 'boss_rush', 'siege_cup')),
    starts_at   TIMESTAMPTZ NOT NULL,
    ends_at     TIMESTAMPTZ NOT NULL,
    active      BOOLEAN     NOT NULL DEFAULT TRUE,
    config_json JSONB       NOT NULL DEFAULT '{}'::jsonb,
    updated_at  TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    CONSTRAINT chk_liveops_events_window CHECK (ends_at > starts_at)
);

CREATE INDEX ix_liveops_events_active_window
    ON liveops_events (server_id, active, starts_at, ends_at, id DESC);

CREATE TABLE liveops_mails (
    id                      BIGSERIAL   PRIMARY KEY,
    idempotency_key         TEXT        NOT NULL UNIQUE,
    server_id               INTEGER     NOT NULL DEFAULT 0,
    scope                   TEXT        NOT NULL CHECK (scope IN ('character', 'account', 'global')),
    target_character_id     BIGINT      REFERENCES characters(id) ON DELETE CASCADE,
    target_account_id       BIGINT      REFERENCES accounts(id) ON DELETE CASCADE,
    sender_name             TEXT        NOT NULL DEFAULT '系统管理员',
    title                   TEXT        NOT NULL,
    body                    TEXT        NOT NULL,
    attachments_json        JSONB       NOT NULL DEFAULT '{}'::jsonb,
    starts_at               TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    expires_at              TIMESTAMPTZ NOT NULL DEFAULT NOW() + INTERVAL '30 days',
    eligible_created_before TIMESTAMPTZ,
    created_by              TEXT        NOT NULL DEFAULT 'admin',
    created_at              TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    CONSTRAINT chk_liveops_mails_window CHECK (expires_at > starts_at)
);

CREATE INDEX ix_liveops_mails_scope_window
    ON liveops_mails (scope, server_id, starts_at, expires_at);

CREATE INDEX ix_liveops_mails_target_char
    ON liveops_mails (target_character_id, expires_at DESC)
    WHERE target_character_id IS NOT NULL;

CREATE INDEX ix_liveops_mails_target_account
    ON liveops_mails (target_account_id, expires_at DESC)
    WHERE target_account_id IS NOT NULL;

CREATE TABLE liveops_mail_receipts (
    mail_id      BIGINT      NOT NULL REFERENCES liveops_mails(id) ON DELETE CASCADE,
    character_id BIGINT      NOT NULL REFERENCES characters(id) ON DELETE CASCADE,
    account_id   BIGINT      NOT NULL REFERENCES accounts(id) ON DELETE CASCADE,
    mail_scope   TEXT        NOT NULL CHECK (mail_scope IN ('character', 'account', 'global')),
    read_at      TIMESTAMPTZ,
    claimed_at   TIMESTAMPTZ,
    deleted_at   TIMESTAMPTZ,
    PRIMARY KEY (mail_id, character_id)
);

CREATE UNIQUE INDEX ux_liveops_mail_receipts_account_claim
    ON liveops_mail_receipts (mail_id, account_id)
    WHERE mail_scope = 'account' AND claimed_at IS NOT NULL;

CREATE INDEX ix_liveops_mail_receipts_char
    ON liveops_mail_receipts (character_id, mail_id);

CREATE TABLE liveops_settlements (
    id              BIGSERIAL   PRIMARY KEY,
    settlement_key  TEXT        NOT NULL UNIQUE,
    settlement_type TEXT        NOT NULL CHECK (settlement_type IN ('guild_siege', 'royal_arena_season', 'level_ranking')),
    server_id       INTEGER     NOT NULL DEFAULT 0,
    season_id       INTEGER     NOT NULL DEFAULT 1,
    status          TEXT        NOT NULL DEFAULT 'completed',
    summary_json    JSONB       NOT NULL DEFAULT '{}'::jsonb,
    reward_mail_ids JSONB       NOT NULL DEFAULT '[]'::jsonb,
    settled_by      TEXT        NOT NULL DEFAULT 'admin',
    settled_at      TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE INDEX ix_liveops_settlements_type_settled
    ON liveops_settlements (settlement_type, settled_at DESC, id DESC);
