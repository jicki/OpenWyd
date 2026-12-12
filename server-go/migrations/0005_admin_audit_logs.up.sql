-- 0005_admin_audit_logs.up.sql
-- Dedicated audit trail for internal GM / admin operations (account ban/unban, season switch).

CREATE TABLE admin_audit_logs (
    id         BIGSERIAL   PRIMARY KEY,
    actor      TEXT        NOT NULL DEFAULT 'admin',
    action     TEXT        NOT NULL,
    target     TEXT        NOT NULL DEFAULT '',
    reason     TEXT        NOT NULL DEFAULT '',
    details    JSONB       NOT NULL DEFAULT '{}'::jsonb,
    created_at TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE INDEX ix_admin_audit_logs_created
    ON admin_audit_logs (created_at DESC, id DESC);

CREATE INDEX ix_admin_audit_logs_action_target
    ON admin_audit_logs (action, target, created_at DESC);
