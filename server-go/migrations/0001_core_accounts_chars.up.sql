-- 0001_core_accounts_chars.up.sql
-- Core OpenWyd 7.69 + WYD M account, character, item, and affect tables.

CREATE TABLE accounts (
    id                  BIGSERIAL PRIMARY KEY,
    username            TEXT        NOT NULL,
    password_hash       TEXT        NOT NULL DEFAULT '',
    password_is_legacy  BOOLEAN     NOT NULL DEFAULT FALSE,
    numeric_token_hash  TEXT        NOT NULL DEFAULT '',
    real_name           TEXT        NOT NULL DEFAULT '',
    ssn1                INTEGER     NOT NULL DEFAULT 0,
    ssn2                INTEGER     NOT NULL DEFAULT 0,
    email               TEXT        NOT NULL DEFAULT '',
    telephone           TEXT        NOT NULL DEFAULT '',
    address             TEXT        NOT NULL DEFAULT '',
    year                INTEGER     NOT NULL DEFAULT 0,
    year_day            INTEGER     NOT NULL DEFAULT 0,
    storage_coin        BIGINT      NOT NULL DEFAULT 0,
    donate_balance      INTEGER     NOT NULL DEFAULT 0,
    is_blocked          BOOLEAN     NOT NULL DEFAULT FALSE,
    received_item       BOOLEAN     NOT NULL DEFAULT FALSE,
    locked_by_server_id INTEGER,
    locked_at           TIMESTAMPTZ,
    raw_compat_blob     BYTEA,
    created_at          TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    updated_at          TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    CONSTRAINT chk_accounts_username_nonempty CHECK (length(btrim(username)) > 0)
);

CREATE UNIQUE INDEX ux_accounts_username_lower
    ON accounts (LOWER(username));

CREATE INDEX ix_accounts_locked_by_server
    ON accounts (locked_by_server_id)
    WHERE locked_by_server_id IS NOT NULL;

CREATE TABLE characters (
    id              BIGSERIAL PRIMARY KEY,
    account_id      BIGINT      NOT NULL REFERENCES accounts(id) ON DELETE CASCADE,
    server_id       INTEGER     NOT NULL DEFAULT 0,
    slot            SMALLINT    NOT NULL CHECK (slot >= 0 AND slot < 16),
    name            TEXT        NOT NULL,
    class_id        SMALLINT    NOT NULL CHECK (class_id >= 0 AND class_id <= 4),
    class_master    SMALLINT    NOT NULL DEFAULT 0,
    clan            SMALLINT    NOT NULL DEFAULT 0,
    merchant        SMALLINT    NOT NULL DEFAULT 0,
    guild_id        INTEGER     NOT NULL DEFAULT 0,
    guild_level     SMALLINT    NOT NULL DEFAULT 0,
    level           SMALLINT    NOT NULL DEFAULT 0,
    exp             BIGINT      NOT NULL DEFAULT 0,
    coin            BIGINT      NOT NULL DEFAULT 0,
    pos_x           INTEGER     NOT NULL DEFAULT 0,
    pos_y           INTEGER     NOT NULL DEFAULT 0,
    base_score      JSONB       NOT NULL DEFAULT '{}'::jsonb,
    current_score   JSONB       NOT NULL DEFAULT '{}'::jsonb,
    learned_skills  BIGINT      NOT NULL DEFAULT 0,
    short_skills    BYTEA       NOT NULL DEFAULT '\x'::bytea,
    mob_extra       BYTEA       NOT NULL DEFAULT '\x'::bytea,
    mob_extra_json  JSONB       NOT NULL DEFAULT '{}'::jsonb,
    current_kill    INTEGER     NOT NULL DEFAULT 0,
    total_kill      INTEGER     NOT NULL DEFAULT 0,
    deleted_at      TIMESTAMPTZ,
    created_at      TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    updated_at      TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    CONSTRAINT chk_characters_name_nonempty CHECK (length(btrim(name)) > 0)
);

CREATE UNIQUE INDEX ux_characters_name_lower
    ON characters (LOWER(name))
    WHERE deleted_at IS NULL;

CREATE UNIQUE INDEX ux_characters_account_slot
    ON characters (account_id, slot)
    WHERE deleted_at IS NULL;

CREATE INDEX ix_characters_account_id
    ON characters (account_id);

CREATE INDEX ix_characters_guild_id
    ON characters (guild_id)
    WHERE guild_id > 0 AND deleted_at IS NULL;

CREATE TABLE character_items (
    id            BIGSERIAL PRIMARY KEY,
    owner_type    TEXT        NOT NULL CHECK (owner_type IN ('equip', 'carry', 'cargo', 'mail')),
    owner_id      BIGINT      NOT NULL,
    slot          SMALLINT    NOT NULL CHECK (slot >= 0),
    item_index    SMALLINT    NOT NULL,
    ef1           SMALLINT    NOT NULL DEFAULT 0,
    efv1          SMALLINT    NOT NULL DEFAULT 0,
    ef2           SMALLINT    NOT NULL DEFAULT 0,
    efv2          SMALLINT    NOT NULL DEFAULT 0,
    ef3           SMALLINT    NOT NULL DEFAULT 0,
    efv3          SMALLINT    NOT NULL DEFAULT 0,
    enhance_level SMALLINT    NOT NULL DEFAULT 0,
    expires_at    TIMESTAMPTZ,
    extra_attrs   JSONB       NOT NULL DEFAULT '{}'::jsonb,
    created_at    TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    updated_at    TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    CONSTRAINT uq_character_items_owner_slot UNIQUE (owner_type, owner_id, slot)
);

CREATE INDEX ix_character_items_owner
    ON character_items (owner_type, owner_id);

CREATE INDEX ix_character_items_index
    ON character_items (item_index);

CREATE TABLE character_affects (
    id           BIGSERIAL PRIMARY KEY,
    character_id BIGINT      NOT NULL REFERENCES characters(id) ON DELETE CASCADE,
    slot         SMALLINT    NOT NULL CHECK (slot >= 0),
    affect_type  SMALLINT    NOT NULL DEFAULT 0,
    value        SMALLINT    NOT NULL DEFAULT 0,
    level        INTEGER     NOT NULL DEFAULT 0,
    remaining_ms BIGINT      NOT NULL DEFAULT 0,
    updated_at   TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    CONSTRAINT uq_character_affects_char_slot UNIQUE (character_id, slot)
);

CREATE INDEX ix_character_affects_char
    ON character_affects (character_id);
