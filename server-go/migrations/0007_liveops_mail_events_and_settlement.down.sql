-- 0007_liveops_mail_events_and_settlement.down.sql

DROP INDEX IF EXISTS ix_liveops_settlements_type_settled;
DROP TABLE IF EXISTS liveops_settlements;

DROP INDEX IF EXISTS ix_liveops_mail_receipts_char;
DROP INDEX IF EXISTS ux_liveops_mail_receipts_account_claim;
DROP TABLE IF EXISTS liveops_mail_receipts;

DROP INDEX IF EXISTS ix_liveops_mails_target_account;
DROP INDEX IF EXISTS ix_liveops_mails_target_char;
DROP INDEX IF EXISTS ix_liveops_mails_scope_window;
DROP TABLE IF EXISTS liveops_mails;

DROP INDEX IF EXISTS ix_liveops_events_active_window;
DROP TABLE IF EXISTS liveops_events;

DROP INDEX IF EXISTS ix_liveops_announcements_active_window;
DROP TABLE IF EXISTS liveops_announcements;

DROP TABLE IF EXISTS liveops_configs;
