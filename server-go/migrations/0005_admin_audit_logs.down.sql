-- 0005_admin_audit_logs.down.sql

DROP INDEX IF EXISTS ix_item_audit_logs_to_owner;
DROP INDEX IF EXISTS ix_item_audit_logs_from_owner;
DROP INDEX IF EXISTS ix_item_audit_logs_created_id;
DROP TABLE IF EXISTS admin_audit_logs;
