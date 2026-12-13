# R2 (L3) Live-Ops Go Service Split Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Move live-ops configuration hot-reload (quests, announcements, events, active season), authoritative mail & compensation delivery (`0x410A`), rankings, and idempotent guild/arena/level settlements into a standalone `server-go/internal/liveops/` Go domain module mounted on `dbsrv-go` (`:7515`), with lightweight `TMSrv` runtime polling/atomic reward delivery and `wydm-mobile` marquee + Live-Ops drawer support—requiring zero `TMSrv` recompiles or restarts for operational updates.

**Architecture:** Keep the 5-container Docker Compose topology (`postgres`, `dbsrv`, `tmsrv`, `wsproxy`, `web` on `0.0.0.0:9090`) while isolating all live-ops business logic in `server-go/internal/liveops/` behind a minimal `liveops.Store` interface so it can later be hosted as a standalone `cmd/liveops-go` container in R3 without rewriting business logic. PostgreSQL migration `0007` adds 6 tables (`liveops_configs`, `liveops_announcements`, `liveops_events`, `liveops_mails`, `liveops_mail_receipts`, `liveops_settlements`, all with `server_id DEFAULT 0`); `TMSrv` polls `/internal/wydm/liveops/runtime-config` every 15 s and handles `_MSG_MailAction` (`0x410A`, 180 B) with pre-claim carry-slot verification; `wydm-mobile` consumes `/api/liveops/*` (read-only) and `IGameBridge v1` mail actions.

**Tech Stack:** Go 1.23+ (`pgx/v5`, `net/http`, `sync/atomic`), PostgreSQL 16 (migration `0007`), C++17 (`TMSrv`, `TMProject`/Emscripten WASM), Nginx (`docker/nginx.conf`, `docker/nginx.prod.conf`), Vanilla ES Modules + CSS (`webclient/wydm-mobile/`), Docker Compose (`openwyd-wydm-9090`, `--pull never`), Go `-race`, C++ ASan+UBSan, Node `node:test`, Python `unittest`, Playwright Chromium.

**Spec:** `docs/superpowers/specs/2026-12-13-r2-liveops-go-service-split-design.md`

## Global Constraints

- Docker / `docker compose` 5-container topology only (`openwyd-wydm-9090` on `0.0.0.0:9090`, `--pull never`); no Kubernetes and no 6th container in R2.
- Security boundary: Nginx (`docker/nginx.conf` and `docker/nginx.prod.conf`) must return `403` on `/v1/admin`, `/api/admin`, `/api/v1/admin`, and `/internal`; `/api/liveops/` proxies only `GET`/`HEAD` to `dbsrv:7515/v1/liveops/public/` with per-IP rate limiting; all GM writes under `/v1/admin/liveops/*` require `OPENWYD_ADMIN_TOKEN` Bearer auth (`403` when unset) and write `admin_audit_logs`.
- Wire protocol compatibility: extend sequentially after `0x4109` with fixed-size `_MSG_MailAction = 0x410A` (`sizeof(MSG_MailAction) == 180`, naturally aligned, single item attachment `{exp, gold, item_id, item_qty}`); never alter 7.69 base packet layouts.
- Default locale is Simplified Chinese (`zh-CN`) with full UTF-8 support; preserve `R1` `IGameBridge v1` isolation (zero `window.Module` or `_wyd_*` references outside `webclient/wydm-mobile/bridge/`) and `?ui=classic` fallback.
- Verification gate: Go `go test -race -count=1 ./...`, C++ ASan+UBSan `openwyd_gameplay_tests`, Node `node:test`, Python WASM tool `unittest`, and live `:9090` Playwright E2E (`glErrorTotal === 0`, `consoleErrors === []`) with zero `TMSrv` restarts during live-ops hot-reload.

## Review Focus

1. **Account-scope mail race & post-issuance alt farming:** Two characters on the same account concurrently claiming an `account`-scoped mail must allow at most one claim (enforced by `ux_liveops_mail_receipts_account_claim`), and characters created after `eligible_created_before` must neither see nor claim historical compensation mails unless `allow_new_characters: true` was set (pinned in Tasks 1 & 2).
2. **Full-inventory mail claim atomicity:** Claiming a mail with an item attachment (`item_id > 0 && item_qty > 0`) when `free_carry_slots < 1` must return `422` (`ErrInventoryFull`) / `0x410A status=4 (InventoryFull)` without setting `claimed_at`, so the player can clear a bag slot and claim successfully on retry (pinned in Tasks 1, 2 & 4).
3. **Malformed hot-reload config & overlapping event multipliers:** Submitting invalid `quests` JSON to `PUT /v1/admin/liveops/configs/quests` must return `400` without mutating the live `atomic.Pointer[store.QuestCatalog]`, and multiple overlapping `double_exp` / `double_drop` events must aggregate via `max` (never product/sum) clamped to `[1.0, 5.0]` (pinned in Task 2).
4. **Idempotent settlements & `guild_relations` constraint safety:** Re-submitting the same `settlement_key` for `guild_siege`, `royal_arena_season`, or `level_ranking` must return `409 Conflict` with zero duplicate reward mails, and `guild_siege` without a distinct `previous_owner_guild_id` must succeed without violating `0002`'s `guild_relations` foreign-key or non-self constraint (pinned in Task 2).
5. **Public/internal route isolation & Sidecar outage resilience:** Public Nginx requests to `/internal/*` or `/v1/admin/liveops/*` must return `403`, non-GET/HEAD requests to `/api/liveops/*` must return `405`/`403`, and `TMSrv` must retain its last valid runtime config (default `1.0x` multipliers) without blocking combat if `dbsrv:7515` is momentarily unreachable (pinned in Tasks 3 & 4).

---

### Task 1: PostgreSQL Migration `0007` & Live-Ops Store Repository

**Files:**
- Create: `server-go/migrations/0007_liveops_mail_events_and_settlement.up.sql`
- Create: `server-go/migrations/0007_liveops_mail_events_and_settlement.down.sql`
- Modify: `server-go/migrations/embed_test.go:13-53`
- Create: `server-go/internal/store/liveops.go`
- Create: `server-go/internal/store/liveops_test.go`

**Interfaces:**
- Consumes: `server-go/internal/store/postgres.go` (`Repository`, `withTx`, `ErrNotFound`, `ErrAlreadyExists`, `ErrInvalidArgument`), `server-go/migrations/0001..0006`.
- Produces:
  - Migration `0007` tables: `liveops_configs`, `liveops_announcements`, `liveops_events`, `liveops_mails`, `liveops_mail_receipts` (with `ux_liveops_mail_receipts_account_claim`), `liveops_settlements`.
  - Sentinel errors in `store`: `ErrMailAlreadyClaimed`, `ErrInventoryFull`, `ErrMailIneligible`, `ErrSettlementAlreadyExists`.
  - Structs in `store`: `LiveOpsConfigRecord`, `LiveOpsAnnouncement`, `LiveOpsEvent`, `MailAttachment` (`Exp uint32`, `Gold uint32`, `ItemID uint16`, `ItemQty uint16`), `LiveOpsMail`, `MailView`, `MailClaimResult`, `LiveOpsSettlement`, `ArenaWinStanding`, `GuildStanding`.
  - `*store.Repository` methods: `GetLiveOpsConfig`, `UpsertLiveOpsConfig`, `CreateAnnouncement`, `UpdateAnnouncement`, `DeleteAnnouncement`, `ListAnnouncements`, `ListActiveAnnouncements`, `CreateLiveOpsEvent`, `UpdateLiveOpsEvent`, `DeleteLiveOpsEvent`, `ListLiveOpsEvents`, `ListActiveLiveOpsEvents`, `CreateLiveOpsMail`, `ListCharacterMails`, `MarkMailRead`, `ClaimCharacterMail`, `DeleteCharacterMail`, `GetSettlementByKey`, `ListSettlements`, `RecordSettlement`, `ListGuildMemberCharacterIDs`, `ListTopCharactersByLevel`, `ListArenaWinStandings`, `ListGuildStandings`, `ReplaceRankingsCategory`, `InsertAdminAuditLog`.

- [x] **Step 1: Update `server-go/migrations/embed_test.go` and write failing store tests in `server-go/internal/store/liveops_test.go`**

In `server-go/migrations/embed_test.go`, update expected embedded migration count from `6` to `7` and assert `list[6]` contains all 6 table names plus `ux_liveops_mail_receipts_account_claim` in `upSQL` and drops all 6 tables in `downSQL`.

In `server-go/internal/store/liveops_test.go`, add unit tests validating:
- `ValidateMailAttachment` rejects negative/overflow values and accepts `{Exp, Gold, ItemID, ItemQty}`.
- `NormalizeMultiplier(v float64) float64` clamps `< 1.0` to `1.0` and `> 5.0` to `5.0`.
- `DefaultEligibleCutoff(scope string, startsAt time.Time, allowNew bool) *time.Time` returns `&startsAt` for `global`/`account` when `allowNew == false`, and `nil` when `scope == "character"` or `allowNew == true` (Review Focus #1).
- Integration test helper (guarded by `OPENWYD_TEST_PG_DSN` like `store_integration_test.go`) covering `ClaimCharacterMail` with `freeCarrySlots == 0` -> `ErrInventoryFull` (Review Focus #2) and second character on same account claiming `account`-scoped mail -> `ErrMailAlreadyClaimed` (Review Focus #1).

- [x] **Step 2: Run Go tests to verify failure**

Run: `cd server-go && go test -race ./migrations ./internal/store -run '0004|LiveOps|Mail|Multiplier'`
Expected: FAIL (migration count mismatch + undefined `store` liveops symbols).

- [x] **Step 3: Create Migration `0007` up/down SQL and implement `server-go/internal/store/liveops.go`**

- Write `0007_liveops_mail_events_and_settlement.up.sql` with the exact 6 tables, `server_id INTEGER NOT NULL DEFAULT 0`, `eligible_created_before TIMESTAMPTZ`, and partial unique index `ux_liveops_mail_receipts_account_claim ON liveops_mail_receipts (mail_id, account_id) WHERE mail_scope = 'account' AND claimed_at IS NOT NULL`.
- Write `0007_liveops_mail_events_and_settlement.down.sql` dropping all 6 tables in reverse dependency order.
- Implement `server-go/internal/store/liveops.go`: in `ClaimCharacterMail(ctx, charID, mailID, freeCarrySlots)`, run inside `r.withTx`, lock/verify character (`account_id`, `created_at`), verify mail scope/target/expiry/`eligible_created_before`, check `if att.ItemID > 0 && att.ItemQty > 0 && freeCarrySlots < 1 { return nil, ErrInventoryFull }` BEFORE inserting/updating `liveops_mail_receipts.claimed_at`, and map unique-violation on `ux_liveops_mail_receipts_account_claim` or existing `claimed_at IS NOT NULL` to `ErrMailAlreadyClaimed`.

- [x] **Step 4: Run Go tests to verify pass**

Run: `cd server-go && go test -race -count=1 ./migrations ./internal/store`
Expected: PASS.

- [x] **Step 5: Commit Task 1**

```bash
git add server-go/migrations/0007_liveops_mail_events_and_settlement.*.sql server-go/migrations/embed_test.go server-go/internal/store/liveops.go server-go/internal/store/liveops_test.go
git commit -m "feat(r2): add migration 0007 and PostgreSQL liveops repository"
```

---

### Task 2: `internal/liveops` Domain Module (`ConfigCenter`, `Service`) & Quest/Season Hot-Reload

**Files:**
- Create: `server-go/internal/liveops/store.go`
- Create: `server-go/internal/liveops/config_center.go`
- Create: `server-go/internal/liveops/service.go`
- Create: `server-go/internal/liveops/service_test.go`
- Modify: `server-go/internal/dbsrv/quests_http.go:22-145`
- Modify: `server-go/internal/dbsrv/admin_http.go:24-45,338-445`

**Interfaces:**
- Consumes: Task 1 `*store.Repository` liveops methods, `store.ParseQuestCatalog`, `store.LoadDefaultQuestCatalog`, `store.SeasonConfig`.
- Produces:
  - `liveops.Store` interface (minimal persistence contract satisfied by `*store.Repository` with compile-time `var _ Store = (*store.Repository)(nil)`).
  - `liveops.ConfigCenter` with `NewConfigCenter(st Store) (*ConfigCenter, error)`, `LoadFromStore(ctx) error`, `QuestCatalog() *store.QuestCatalog`, `Version() int64`, `BumpVersion() int64`, `UpdateQuestCatalog(ctx, rawJSON []byte, actor string) (*store.QuestCatalog, int64, error)`.
  - `liveops.Service` with `NewService(st Store, cc *ConfigCenter) *Service` and methods:
    - `GetRuntimeConfig(ctx) (*RuntimeConfig, error)` (returns `ConfigVersion`, `ActiveSeason`, `ExpMultiplier`, `DropMultiplier`, `MarqueeAnnouncements`).
    - `GetPublicFeed(ctx) (*PublicFeed, error)` and `GetPublicRankings(ctx, category string, limit int) ([]RankingRow, error)`.
    - `SendMail(ctx, req SendMailRequest, actor string) (*store.LiveOpsMail, error)`, `ListMails(ctx, charID int64) ([]store.MailView, int, error)`, `MarkMailRead(ctx, charID, mailID int64) error`, `ClaimMail(ctx, charID, mailID int64, freeCarrySlots int) (*store.MailClaimResult, error)`, `DeleteMail(ctx, charID, mailID int64) error`.
    - `CreateAnnouncement`/`UpdateAnnouncement`/`DeleteAnnouncement`/`ListAnnouncements` and `CreateEvent`/`UpdateEvent`/`DeleteEvent`/`ListEvents` (each mutating call bumps `ConfigCenter` version and writes `admin_audit_logs`).
    - `SettleGuildSiege(ctx, req GuildSiegeSettlementRequest, actor string) (*store.LiveOpsSettlement, error)`, `SettleRoyalArenaSeason(ctx, req ArenaSettlementRequest, actor string) (*store.LiveOpsSettlement, error)`, `SettleLevelRanking(ctx, req LevelRankingSettlementRequest, actor string) (*store.LiveOpsSettlement, error)`, `ListSettlements(ctx, limit int) ([]store.LiveOpsSettlement, error)`.
  - `dbsrv.RegisterQuestRoutesWithProvider(mux, st, provider func() *store.QuestCatalog)` and `dbsrv.WithOnSeasonUpdated(fn func()) AdminOption`.

- [x] **Step 1: Write failing Go unit tests in `server-go/internal/liveops/service_test.go`**

Using an in-memory fake implementing `liveops.Store`, cover:
- `TestConfigCenterQuestHotReloadAndMalformedRejection`: valid `quests` JSON updates `QuestCatalog()` atomically and increments `Version()`; malformed JSON returns `store.ErrInvalidArgument` while keeping prior catalog and version unchanged (Review Focus #3).
- `TestRuntimeConfigMultiplierMaxAndClamp`: two overlapping active events (`exp_multiplier: 2.0` and `exp_multiplier: 3.5`, plus `drop_multiplier: 9.0`) yield `ExpMultiplier == 3.5` (max, not 7.0) and `DropMultiplier == 5.0` (clamped) (Review Focus #3).
- `TestMailAccountScopeSingleClaimAndCutoff`: `scope="account"` mail allows char A to claim once and rejects char B on the same account with `store.ErrMailAlreadyClaimed`; character created after `starts_at` is rejected unless `AllowNewCharacters: true` (Review Focus #1).
- `TestMailClaimInventoryFullPreservesUnclaimed`: `ClaimMail(..., freeCarrySlots=0)` on item-bearing mail returns `store.ErrInventoryFull` and leaves mail claimable on retry with `freeCarrySlots=1` (Review Focus #2).
- `TestSettlementsIdempotentAndGuildRelationGuard`: `SettleGuildSiege` delivers mail to all guild members with deterministic key `settle:<key>:char:<id>`, skips `UpsertGuildRelation` when `PreviousOwnerGuildID == 0` or `== WinnerGuildID`, updates `guild_relations('siege_owner')` when distinct, and returns `store.ErrSettlementAlreadyExists` on duplicate `settlement_key`; `SettleRoyalArenaSeason` and `SettleLevelRanking` snapshot `rankings` and emit tiered reward mails idempotently (Review Focus #4).

- [x] **Step 2: Run Go tests to verify failure**

Run: `cd server-go && go test -race ./internal/liveops/...`
Expected: FAIL (package/types not yet defined).

- [x] **Step 3: Implement `server-go/internal/liveops/{store,config_center,service}.go` and wire providers in `quests_http.go` & `admin_http.go`**

- Implement `ConfigCenter` using `atomic.Pointer[store.QuestCatalog]` and `atomic.Int64` version counter.
- Implement `Service` with deterministic reward-mail idempotency keys (`settle:<settlement_key>:char:<char_id>` and `settle:<settlement_key>:leader:<char_id>`), built-in default reward tiers (Top 1 / Top 2–3 / Top 4–10) overridable via request payload, and audit logging on every GM write.
- Update `quests_http.go` to add `RegisterQuestRoutesWithProvider` (keeping `RegisterQuestRoutes` as a wrapper so existing tests remain green) and `admin_http.go` to invoke `cfg.onSeasonUpdated()` after `SetActiveSeasonConfig` succeeds.

- [x] **Step 4: Run Go `-race` tests**

Run: `cd server-go && go test -race -count=1 ./internal/liveops/... ./internal/dbsrv/...`
Expected: PASS.

- [x] **Step 5: Commit Task 2**

```bash
git add server-go/internal/liveops/ server-go/internal/dbsrv/quests_http.go server-go/internal/dbsrv/admin_http.go
git commit -m "feat(r2): add liveops domain module, quest/season hot-reload, and idempotent settlements"
```

---

### Task 3: Live-Ops HTTP API, `dbsrv-go` Mounting, `gateway-go` `0x410A` & Nginx Security Rules

**Files:**
- Create: `server-go/internal/liveops/http.go`
- Create: `server-go/internal/liveops/http_test.go`
- Modify: `server-go/internal/dbsrv/server.go:24-69`
- Modify: `server-go/internal/dbsrv/sidecar_http.go:21-47,468-473`
- Modify: `server-go/cmd/dbsrv-go/main.go:85-105`
- Modify: `server-go/internal/gateway/inspector.go:63-80`
- Modify: `server-go/internal/gateway/inspector_test.go`
- Modify: `docker/nginx.conf:26-63`
- Modify: `docker/nginx.prod.conf:63-104`

**Interfaces:**
- Consumes: Task 2 `*liveops.Service`, `*liveops.ConfigCenter`, `dbsrv.WithOnSeasonUpdated`, `dbsrv.RegisterQuestRoutesWithProvider`.
- Produces:
  - `liveops.RegisterRoutes(mux *http.ServeMux, svc *Service, cfg HTTPConfig)` mounting:
    - GM routes (Bearer token protected, `403` when token empty, `401` on mismatch): `POST /v1/admin/liveops/mail`, `GET/POST /v1/admin/liveops/announcements`, `PUT/DELETE /v1/admin/liveops/announcements/{id}`, `GET/POST /v1/admin/liveops/events`, `PUT/DELETE /v1/admin/liveops/events/{id}`, `GET/PUT /v1/admin/liveops/configs/quests`, `GET /v1/admin/liveops/settlements`, `POST /v1/admin/liveops/settlements/{type}`.
    - Internal Sidecar routes: `GET /internal/wydm/liveops/runtime-config`, `GET /internal/wydm/liveops/mail/{characterId}`, `POST /internal/wydm/liveops/mail/{characterId}/read`, `POST /internal/wydm/liveops/mail/{characterId}/claim`, `POST /internal/wydm/liveops/mail/{characterId}/delete`.
    - Public read-only routes (per-IP token bucket rate-limited): `GET /v1/liveops/public/feed`, `GET /v1/liveops/public/rankings`.
  - `gateway.ClassifyOpcode(0x410A) == RouteWorld`.
  - Nginx blocks `/internal` (`403`) and proxies `/api/liveops/` (`GET`/`HEAD` only; others `405`/`403`) -> `http://dbsrv:7515/v1/liveops/public/`.

- [x] **Step 1: Write failing HTTP & gateway tests in `server-go/internal/liveops/http_test.go` and `server-go/internal/gateway/inspector_test.go`**

Cover:
- `/v1/admin/liveops/*` returns `403` when `AdminToken == ""`, `401` on invalid Bearer token, and `200`/`201` on valid token (Review Focus #5).
- `PUT /v1/admin/liveops/configs/quests` hot-updates quests and bumps `config_version` returned by `GET /internal/wydm/liveops/runtime-config`.
- `POST /internal/wydm/liveops/mail/{id}/claim` returns `200` on first claim, `409` (`already_claimed: true`, zero rewards) on replay, and `422` (`error_code: "INVENTORY_FULL"`) when `free_carry_slots == 0` for an item attachment.
- `GET /v1/liveops/public/feed` and `GET /v1/liveops/public/rankings?category=level` succeed and enforce per-IP rate limiting (`429` when burst exhausted) (Review Focus #5).
- `ClassifyOpcode(0x410A) == RouteWorld`.

- [x] **Step 2: Run Go tests to verify failure**

Run: `cd server-go && go test -race ./internal/liveops ./internal/gateway -run 'HTTP|Admin|Mail|0x410A|Classify'`
Expected: FAIL (undefined `RegisterRoutes` and `0x410A` classified as `passthrough`).

- [x] **Step 3: Implement `server-go/internal/liveops/http.go`, wire `sidecar_http.go` + `cmd/dbsrv-go/main.go`, update `inspector.go` and Nginx configs**

- Wire `liveops.ConfigCenter` in `cmd/dbsrv-go/main.go` (loading from PG with embedded fallback), pass `LiveOpsService` + `QuestCatalogProvider` + `WithOnSeasonUpdated(cc.BumpVersion)` into `SidecarConfig`.
- In `docker/nginx.conf` and `docker/nginx.prod.conf`, add `location ^~ /internal { return 403; }` and `location /api/liveops/ { limit_except GET HEAD { deny all; } proxy_pass http://dbsrv:7515/v1/liveops/public/; ... }` (returning `403`/`405` on non-read methods).

- [x] **Step 4: Run full Go `-race` suite**

Run: `cd server-go && go test -race -count=1 ./...`
Expected: All packages PASS.

- [x] **Step 5: Commit Task 3**

```bash
git add server-go/internal/liveops/http*.go server-go/internal/dbsrv/ server-go/cmd/dbsrv-go/main.go server-go/internal/gateway/ docker/nginx.conf docker/nginx.prod.conf
git commit -m "feat(r2): mount liveops HTTP routes, 0x410A gateway metrics, and Nginx /api/liveops proxy"
```

---

### Task 4: C++ `_MSG_MailAction` (`0x410A`), `SidecarClient` Live-Ops APIs & `TMSrv` Hot-Reload + Mail Hooks

**Files:**
- Modify: `Servidor/Source/Code/Basedef.h:2893-2915` (add `_MSG_MailAction = 0x410A` and `MSG_MailAction`, 180 B)
- Modify: `Servidor/Source/Code/WydM/WydMConfig.h:10-20` (add `kOpMailAction = 0x410A`)
- Create: `Servidor/Source/Code/WydM/LiveOpsRuntime.h`
- Create: `Servidor/Source/Code/WydM/LiveOpsRuntime.cpp`
- Modify: `Servidor/Source/Code/WydM/SidecarClient.h`
- Modify: `Servidor/Source/Code/WydM/SidecarClient.cpp`
- Modify: `Servidor/Source/Code/TMSrv/ProcessSecMinTimer.cpp` (15 s async `FetchLiveOpsRuntimeConfig` poll, `ActiveSeasonConfig` hot-swap, marquee broadcast)
- Modify: `Servidor/Source/Code/TMSrv/MobKilled.cpp` (apply `LiveOpsRuntime` EXP & Drop multipliers)
- Modify: `Servidor/Source/Code/TMSrv/PacketHandler.cpp`, `ProcessClientMessage.h`, `Server.cpp` (handle `_MSG_MailAction` + season-id change reset on online season packets)
- Create: `Servidor/Tests/test_phase14_liveops_mail_and_runtime.cpp`

**Interfaces:**
- Consumes: Task 3 Sidecar endpoints `/internal/wydm/liveops/runtime-config` and `/internal/wydm/liveops/mail/{characterId}[/read|/claim|/delete]`, `wydm::SetActiveSeasonConfig`.
- Produces:
  - Fixed-layout `MSG_MailAction` (`0x410A`, `static_assert(sizeof(MSG_MailAction) == 180)`): `Action` (`0=ListSync`, `1=MarkRead`, `2=ClaimAttachment`, `3=Delete`), `Status` (`0=OK`, `1=AlreadyClaimed`, `2=NotFound`, `3=Error`, `4=InventoryFull`), `UnreadCount`, `MailId`, `RewardExp`, `RewardGold`, `RewardItemId`, `RewardItemQty`, `Flags` (`bit0=read`, `bit1=claimed`, `bit2=hasAttachment`), `Index`, `Total`, `Reserved`, `TitleUtf8[48]`, `BodyUtf8[96]`.
  - `wydm::LiveOpsRuntime`: thread-safe atomic accessors `ExpMultiplier()`, `DropMultiplier()`, `ConfigVersion()`, `ApplyRuntimeConfig(const LiveOpsRuntimePayload&)`, `ScaleExp(int64_t baseExp)`, `ScaleDropRate(int baseDropRate)`, and `ApplySeasonHotSwapIfChanged(uint32_t& sessionSeasonId, ...)`.
  - `SidecarClient` methods: `FetchLiveOpsRuntimeConfig()`, `ListMails(int64_t charId)`, `MarkMailRead(int64_t charId, uint32_t mailId)`, `ClaimMail(int64_t charId, uint32_t mailId, int freeCarrySlots)`, `DeleteMail(int64_t charId, uint32_t mailId)`.

- [x] **Step 1: Write failing C++ ASan+UBSan tests in `Servidor/Tests/test_phase14_liveops_mail_and_runtime.cpp`**

Cover:
- `static_assert(sizeof(MSG_MailAction) == 180)` and exact field offsets.
- `SidecarClient::FetchLiveOpsRuntimeConfig` parses `config_version`, `exp_multiplier`, `drop_multiplier`, `active_season`, and `marquee_announcements`; network failure preserves prior `LiveOpsRuntime` values (default `1.0f`) (Review Focus #5).
- `LiveOpsRuntime::ScaleExp` multiplies after `DOUBLEMODE` and clamps multipliers to `[1.0f, 5.0f]`; `ScaleDropRate` scales `droprate` (`max(1, int(droprate / mult))`) cleanly.
- `SidecarClient::ClaimMail` sends `free_carry_slots`, returns `status=0` with rewards on `200`, `duplicateConflict=true` with zero rewards on `409`, and `inventoryFull=true` with zero rewards on `422` (Review Focus #2).
- Hot-swapping `ActiveSeasonConfig` updates `ActiveSeasonConfig().seasonId` and resets an online player's `SeasonPass` session state on next season action when `sessionSeasonId != activeSeasonId`.

- [x] **Step 2: Configure & build C++ ASan+UBSan tests to verify failure**

Run: `cmake -S Servidor -B build-asan -DOPENWYD_SANITIZE=ON -DOPENWYD_BUILD_TESTS=ON && cmake --build build-asan --target openwyd_gameplay_tests -j`
Expected: FAIL (missing `MSG_MailAction`, `LiveOpsRuntime.h`, and `SidecarClient` mail/runtime methods).

- [x] **Step 3: Implement `MSG_MailAction`, `LiveOpsRuntime`, `SidecarClient` extensions, and `TMSrv` hooks**

- Add `MSG_MailAction` (`0x410A`) in `Basedef.h` and `kOpMailAction` in `WydMConfig.h`.
- Implement `LiveOpsRuntime.{h,cpp}` with `std::atomic` fields + mutex-guarded announcement deduplication and `SeasonConfig` hot-swap.
- Extend `SidecarClient.{h,cpp}` with the 5 liveops HTTP methods.
- In `ProcessSecMinTimer.cpp`, trigger non-blocking `FetchLiveOpsRuntimeConfig()` every 15 s (via background worker / atomic in-flight guard so combat tick never blocks), hot-swap `ActiveSeasonConfig` on change, and broadcast new marquee announcements via `SendNotice`.
- In `MobKilled.cpp`, apply `LiveOpsRuntime::Default().ScaleExp(...)` after `DOUBLEMODE` and `ScaleDropRate(droprate)` before the `rand() % droprate` roll.
- In `PacketHandler.cpp` / `Server.cpp`, handle `_MSG_MailAction`: count empty `Carry` slots before `ClaimMail`, apply `rewardExp`/`rewardGold`/`PutItem` atomically only on `200 OK`, and return `Status=1` on `409` or `Status=4` on `422`; on `_MSG_SeasonProgress` / `_MSG_SeasonClaim`, reset in-memory session season state if `session.seasonId != ActiveSeasonConfig().seasonId`.

- [x] **Step 4: Build & run C++ ASan+UBSan tests (and verify `tmsrv` compiles cleanly)**

Run: `cmake --build build-asan --target openwyd_gameplay_tests tmsrv -j && ./build-asan/openwyd_gameplay_tests`
Expected: All C++ tests PASS with 0 ASan/UBSan findings and `tmsrv` links cleanly.

- [x] **Step 5: Commit Task 4**

```bash
git add Servidor/Source/Code/Basedef.h Servidor/Source/Code/WydM/ Servidor/Source/Code/TMSrv/ Servidor/Tests/test_phase14_liveops_mail_and_runtime.cpp
git commit -m "feat(r2): add 0x410A mail protocol, TMSrv liveops runtime hot-reload, and multiplier hooks"
```

---

### Task 5: Client WASM Mail Bridge (`0x410A`), `IGameBridge v1` & `wydm-mobile` Marquee + Live-Ops Drawer

**Files:**
- Modify: `Projects/TMProject/WydMProtocol.h`, `Projects/TMProject/WydMProtocol.cpp` (add `MSG_MailAction` `0x410A` struct & sender)
- Modify: `Projects/TMProject/TMFieldScene.h`, `Projects/TMProject/TMFieldScene.cpp` (cache synced mail list + handle S2C `0x410A` + `MobileMailAction`)
- Modify: `webclient/client-wasm/compat/src/wyd_client_entry.cpp` (add `_wyd_bridge_get_mail_json`, `_wyd_mobile_mail_action`)
- Modify: `webclient/client-wasm/tools/link_tmproject_wasm_startup.py` (export the 2 new symbols)
- Modify: `webclient/client-wasm/tools/test_link_tmproject_wasm_startup.py` (or existing export test file in `webclient/client-wasm/tools/`)
- Modify: `webclient/wydm-mobile/bridge/game_bridge.mjs`, `wasm_bridge_adapter.mjs`, `mock_bridge.mjs`, `test/bridge.test.mjs`
- Create: `webclient/wydm-mobile/drawers/liveops_drawer.mjs`
- Modify: `webclient/wydm-mobile/drawers/drawer_host.mjs`, `webclient/wydm-mobile/scenes/field_hud.mjs`, `webclient/wydm-mobile/styles/wydm_mobile.css`
- Modify: `webclient/wydm-mobile/test/drawers.test.mjs`, `webclient/wydm-mobile/test/input_and_hud.test.mjs`

**Interfaces:**
- Consumes: Task 3 `/api/liveops/feed` & `/api/liveops/rankings`, Task 4 `0x410A` wire layout.
- Produces:
  - WASM exports `_wyd_bridge_get_mail_json()` and `_wyd_mobile_mail_action(int action, int mailId)`.
  - `IGameBridge v1` snapshot field `mail: { unreadCount, lastStatus, mails: [...] }` and action `bridge.sendMailAction(action, mailId)` (`0=list`, `1=read`, `2=claim`, `3=delete`).
  - `createLiveOpsDrawer({ rootDocument, bridge, fetchImpl })` with 3 tabs (`邮件箱`, `活动日历`, `排行榜`) mounted in `drawer_host.mjs` under drawer id `"mail"` / `"liveops"`.
  - `field_hud.mjs` top marquee bar (`.wydm-marquee-bar`, hidden when no active announcements) and unread mail badge.

- [x] **Step 1: Write failing Python export test and Node bridge/drawer/HUD tests**

- In `webclient/client-wasm/tools/`, assert `_wyd_bridge_get_mail_json` and `_wyd_mobile_mail_action` are present in `EXPORTED_FUNCTIONS`.
- In `webclient/wydm-mobile/test/bridge.test.mjs`, test `normalizeSnapshot` + `createWasmGameBridge` polling `_wyd_bridge_get_mail_json` and calling `_wyd_mobile_mail_action(2, 42)`.
- In `webclient/wydm-mobile/test/drawers.test.mjs`, test `createLiveOpsDrawer` renders mail list, shows `背包空间不足` notice when `mail.lastStatus === 4`, dispatches `bridge.sendMailAction(2, mailId)` on claim click, renders `/api/liveops/feed` events, and switches `/api/liveops/rankings?category=level|arena|guild`.
- In `webclient/wydm-mobile/test/input_and_hud.test.mjs`, test `field_hud.mjs` hides `.wydm-marquee-bar` when feed has no marquee announcements and displays it when present.

- [x] **Step 2: Run Node & Python tests to verify failure**

Run: `node --test webclient/wydm-mobile/test/*.test.mjs && python3 -m unittest discover -s webclient/client-wasm/tools -p 'test_*.py'`
Expected: FAIL (missing exports, `sendMailAction`, and `liveops_drawer.mjs`).

- [x] **Step 3: Implement WASM `0x410A` bridge, `IGameBridge` mail extension, `liveops_drawer.mjs`, and HUD marquee**

- Implement `0x410A` client receive/send in `WydMProtocol.{h,cpp}`, `TMFieldScene.{h,cpp}`, and `wyd_client_entry.cpp`; register the 2 exports in `link_tmproject_wasm_startup.py`.
- Extend `game_bridge.mjs` / `wasm_bridge_adapter.mjs` / `mock_bridge.mjs` with `mail` snapshot normalization and `sendMailAction`.
- Implement `liveops_drawer.mjs` (reusing `stopEventBleed` and dark-gold styling, strictly zero `window.Module`/`_wyd_` references to preserve `R1`), mount it in `drawer_host.mjs`, and add the non-overlapping `.wydm-marquee-bar` + mail button/unread badge in `field_hud.mjs` and `wydm_mobile.css`.

- [x] **Step 4: Run Node, Python & `R1` isolation checks**

Run:
```bash
node --test webclient/wydm-mobile/test/*.test.mjs webclient/wydm-ui/test/*.test.mjs webclient/mobile-ui/test/*.test.mjs
python3 -m unittest discover -s webclient/client-wasm/tools -p 'test_*.py'
grep -rnE "window\.Module|_wyd_" webclient/wydm-mobile/index.mjs webclient/wydm-mobile/input webclient/wydm-mobile/scenes webclient/wydm-mobile/drawers || echo "R1_ISOLATION_CLEAN"
```
Expected: All Node & Python tests PASS and output `R1_ISOLATION_CLEAN`.

- [x] **Step 5: Commit Task 5**

```bash
git add Projects/TMProject/ webclient/client-wasm/ webclient/wydm-mobile/
git commit -m "feat(r2): add client 0x410A mail bridge, marquee HUD, and liveops mail/events/rankings drawer"
```

---

### Task 6: Live `:9090` Zero-Restart Verification, Playwright E2E & Readiness Report

**Files:**
- Modify: `webclient/client-wasm/tools/wydm_mobile_e2e_smoke.mjs` (add liveops public/security checks, marquee check, and Live-Ops drawer Mail/Events/Rankings verification)
- Modify: `docs/research/12-launch-readiness-report.md` (append §12 R2 Live-Ops Go Service Split & Zero-Restart Verification)

**Interfaces:**
- Consumes: Tasks 1–5 deployed on `openwyd-wydm-9090` (`0.0.0.0:9090`).
- Produces: Verified zero-restart live-ops operational proof, inspected Playwright screenshots across `1280×720`, `800×600`, `915×412`, and `?ui=classic`, and §12 report sign-off.

- [ ] **Step 1: Extend `wydm_mobile_e2e_smoke.mjs` with R2 Live-Ops E2E assertions**

Add assertions verifying:
- Public security: `GET /v1/admin/liveops/announcements` -> `403`, `GET /internal/wydm/liveops/runtime-config` -> `403`, `POST /api/liveops/feed` -> `403`/`405` (Review Focus #5).
- Public read APIs: `GET /api/liveops/feed` and `GET /api/liveops/rankings?category=level` return `200` JSON.
- In-game `1280×720`: marquee displays active announcement, opening Live-Ops drawer shows Mail / Events / Rankings tabs, claiming an attachment mail succeeds once (`0x410A`) and blocks duplicate claim, with screenshots saved to `/tmp/opencode/wydm_mobile_e2e/`.

- [ ] **Step 2: Rebuild & deploy `openwyd-wydm-9090` (`--pull never`) and execute zero-restart live-ops drill**

Run:
```bash
/bin/docker compose -p openwyd-wydm-9090 -f compose.yaml -f compose.postgres.yaml -f compose.local9090.yaml up -d --build --wait --pull never
```
Record `tmsrv` container PID/StartTime, then via `docker exec` against `dbsrv:7515` (with `OPENWYD_ADMIN_TOKEN`), execute live:
- Create marquee announcement, `double_exp` event (`2.0x`), global welcome mail (`allow_new_characters: true`), hot-update `quests` config, switch active season via `PUT /v1/admin/seasons/active`, and run `level_ranking` settlement twice (verifying 1st = `201`, 2nd = `409`).
- Verify `GET /internal/wydm/liveops/runtime-config` reflects bumped `config_version` and `exp_multiplier: 2`, and `tmsrv` PID/StartTime is unchanged (0 restarts).

- [ ] **Step 3: Run Playwright E2E and inspect all screenshots**

Run:
```bash
PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH=/usr/bin/google-chrome node webclient/client-wasm/tools/wydm_mobile_e2e_smoke.mjs --url http://127.0.0.1:9090/
```
Inspect generated screenshots in `/tmp/opencode/wydm_mobile_e2e/` confirming marquee non-overlap, Live-Ops drawer rendering, `glErrorTotal === 0`, and `consoleErrors === []`.

- [ ] **Step 4: Run full automated verification gate**

Run:
```bash
node --test webclient/wydm-mobile/test/*.test.mjs webclient/wydm-ui/test/*.test.mjs webclient/mobile-ui/test/*.test.mjs
python3 -m unittest discover -s webclient/client-wasm/tools -p 'test_*.py'
(cd server-go && go test -race -count=1 ./...)
cmake --build build-asan --target openwyd_gameplay_tests -j && ./build-asan/openwyd_gameplay_tests
```
Expected: 100% PASS across all 4 suites.

- [ ] **Step 5: Update `docs/research/12-launch-readiness-report.md` (§12), clean temporary build dir, and commit Task 6**

```bash
git add webclient/client-wasm/tools/wydm_mobile_e2e_smoke.mjs docs/research/12-launch-readiness-report.md
git commit -m "feat(r2): verify zero-restart liveops on :9090 and update launch readiness report"
```
