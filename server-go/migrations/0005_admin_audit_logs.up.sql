-- 0005_admin_audit_logs.up.sql
-- Dedicated audit trail for internal GM / admin operations (account ban/unban, season switch)
-- and supporting query indexes on item_audit_logs for GM economy auditing.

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

CREATE INDEX IF NOT EXISTS ix_item_audit_logs_created_id
    ON item_audit_logs (created_at DESC, id DESC);

CREATE INDEX IF NOT EXISTS ix_item_audit_logs_from_owner
    ON item_audit_logs (from_owner_type, from_owner_id, created_at DESC);

CREATE INDEX IF NOT EXISTS ix_item_audit_logs_to_owner
    ON item_audit_logs (to_owner_type, to_owner_id, created_at DESC);
