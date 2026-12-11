-- 0002_guilds_rankings_audit.up.sql
-- Guild registry, membership, relations (ally/war/siege), rankings, and item audit logs.

CREATE TABLE guilds (
    guild_id        INTEGER     PRIMARY KEY CHECK (guild_id >= 0 AND guild_id <= 65535),
    name            TEXT        NOT NULL DEFAULT '',
    clan            SMALLINT    NOT NULL DEFAULT 0,
    citizen         SMALLINT    NOT NULL DEFAULT 0,
    fame            INTEGER     NOT NULL DEFAULT 0,
    level           INTEGER     NOT NULL DEFAULT 0,
    leader_char_id  BIGINT      REFERENCES characters(id) ON DELETE SET NULL,
    sub_leader_1    TEXT        NOT NULL DEFAULT '',
    sub_leader_2    TEXT        NOT NULL DEFAULT '',
    sub_leader_3    TEXT        NOT NULL DEFAULT '',
    sub1            SMALLINT    NOT NULL DEFAULT 0,
    sub2            SMALLINT    NOT NULL DEFAULT 0,
    sub3            SMALLINT    NOT NULL DEFAULT 0,
    raw_pad         SMALLINT    NOT NULL DEFAULT 0,
    raw_compat_blob BYTEA,
    created_at      TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    updated_at      TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE UNIQUE INDEX ux_guilds_name_lower
    ON guilds (LOWER(name))
    WHERE name <> '';

CREATE TABLE guild_members (
    guild_id     INTEGER     NOT NULL REFERENCES guilds(guild_id) ON DELETE CASCADE,
    character_id BIGINT      NOT NULL REFERENCES characters(id) ON DELETE CASCADE,
    rank         SMALLINT    NOT NULL DEFAULT 0,
    joined_at    TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    PRIMARY KEY (guild_id, character_id)
);

CREATE UNIQUE INDEX ux_guild_members_character
    ON guild_members (character_id);

CREATE TABLE guild_relations (
    id              BIGSERIAL   PRIMARY KEY,
    guild_id        INTEGER     NOT NULL REFERENCES guilds(guild_id) ON DELETE CASCADE,
    target_guild_id INTEGER     NOT NULL REFERENCES guilds(guild_id) ON DELETE CASCADE,
    relation_type   TEXT        NOT NULL CHECK (relation_type IN ('ally', 'war', 'siege_owner')),
    metadata        JSONB       NOT NULL DEFAULT '{}'::jsonb,
    created_at      TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    updated_at      TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    CONSTRAINT uq_guild_relations_pair_type UNIQUE (guild_id, target_guild_id, relation_type)
);

CREATE INDEX ix_guild_relations_target
    ON guild_relations (target_guild_id);

CREATE TABLE rankings (
    id             BIGSERIAL   PRIMARY KEY,
    category       TEXT        NOT NULL,
    server_id      INTEGER     NOT NULL DEFAULT 0,
    character_id   BIGINT      REFERENCES characters(id) ON DELETE CASCADE,
    character_name TEXT        NOT NULL,
    class_id       SMALLINT    NOT NULL DEFAULT 0,
    level          SMALLINT    NOT NULL DEFAULT 0,
    score          BIGINT      NOT NULL DEFAULT 0,
    rank_position  INTEGER     NOT NULL DEFAULT 0,
    updated_at     TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    CONSTRAINT uq_rankings_cat_srv_char UNIQUE (category, server_id, character_id)
);

CREATE UNIQUE INDEX uq_rankings_cat_srv_name_nochar
    ON rankings (category, server_id, LOWER(character_name))
    WHERE character_id IS NULL;

CREATE INDEX ix_rankings_board
    ON rankings (category, server_id, score DESC, level DESC);

CREATE TABLE item_audit_logs (
    id              BIGSERIAL   PRIMARY KEY,
    event_id        TEXT        NOT NULL,
    idempotency_key TEXT        NOT NULL,
    actor_id        BIGINT      NOT NULL DEFAULT 0,
    action          TEXT        NOT NULL,
    from_owner_type TEXT        NOT NULL DEFAULT '',
    from_owner_id   BIGINT      NOT NULL DEFAULT 0,
    from_slot       SMALLINT    NOT NULL DEFAULT -1,
    to_owner_type   TEXT        NOT NULL DEFAULT '',
    to_owner_id     BIGINT      NOT NULL DEFAULT 0,
    to_slot         SMALLINT    NOT NULL DEFAULT -1,
    item_snapshot   JSONB       NOT NULL DEFAULT '{}'::jsonb,
    created_at      TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    CONSTRAINT uq_item_audit_logs_event_id UNIQUE (event_id),
    CONSTRAINT uq_item_audit_logs_idempotency_key UNIQUE (idempotency_key)
);

CREATE INDEX ix_item_audit_logs_actor
    ON item_audit_logs (actor_id, created_at DESC);
