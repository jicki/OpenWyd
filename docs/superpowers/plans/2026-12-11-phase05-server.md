# Phase 05: Server Modernization (PostgreSQL + Go) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 在路线 A（保留并演进 OpenWyd C++ 客户端/服务端）前提下，率先将 `DBSrv` 纯文件持久化迁移至版本化 PostgreSQL，并构建兼容 7.69 线协议（`:7514`）的 Go `dbsrv-go` 替换体、WYD M 扩展状态接口及可渐进接管的模块化 Go 服务骨架，为后续 Phase 04（玩法原地扩展）彻底解除 `8,792 B` 纯文件与 `MAX_CLASS=4` 落盘锁死。

**Architecture:** 采用 **Strangler Fig（绞杀者模式）**，严格遵守“先存储、后服务”顺序：在独立目录 `server-go/`（Go 1.22 + `pgx/v5`）内先实现 100% 字节兼容 7.69 `CPSock` 加解密与 `STRUCT_ACCOUNTFILE`（8,792 B）编解码，再以 `dbsrv-go` 无缝接管 C++ `tmsrv` 的 TCP `:7514` 通道并把账号/角色/装备/公会/排行落入 PostgreSQL 16；同时提供内部 JSON/HTTP 侧车接口（`:7515`）承载 Phase 04 的技能预设、装备强化转移与赛季进度，随后按域（认证/网关/世界/经济/公会）建立可契约回放的 Go 模块骨架与 `/metrics` 指标出口。

**Tech Stack:** Go 1.22.2（本机已验证 `/usr/bin/go`）、`github.com/jackc/pgx/v5`、PostgreSQL 16（Docker）、`golang.org/x/crypto/argon2`、`prometheus/client_golang`、现有 OpenWyd C++ `tmsrv` + `wsproxy` + Playwright 联调栈。

**Spec:**
- `docs/superpowers/specs/2026-12-11-openwyd-wydm-roadmap-spec.md`
- `docs/research/03-protocol-and-storage-spec.md`
- `docs/research/03-wydm-compatibility-and-decision.md`（路线 A 签字生效，顺序 `Phase 05 → 04 → 06 → 07`）
- 参考：`~/workspace/wyd-research/w2pp-OpenWYD`（`187d219`，不直接合入代码）

---

## Global Constraints

- Go 工具链版本固定兼容本机 `go 1.22`（`server-go/go.mod` 声明 `go 1.22`，不得使用 Go 1.23+ 独有语法）。
- 所有 7.69 线协议封包严格对齐 `Servidor/Source/Compat/layout_asserts.cpp`：`HEADER = 12 B`、`STRUCT_ITEM = 8 B`、`STRUCT_SCORE = 48 B`、`STRUCT_MOB = 1,040 B`、`STRUCT_MOBExtra = 552 B`、`STRUCT_ACCOUNTINFO = 216 B`、`STRUCT_ACCOUNTFILE = 8,792 B`、`INITCODE = 0x1F11F311`、`MAX_MESSAGE_SIZE = 8192`。
- `CPSock` 加密查表 `pKeyWord[512]` 必须与 `Servidor/Source/Code/CPSock.cpp:38-55` 逐字节一致；字符名称编解码兼容 `WINDOWS-1252` 与空终止截断语义。
- 不破坏现有 `compose.yaml` 默认 C++ `dbsrv`/`tmsrv` 启动路径；PostgreSQL + `dbsrv-go` 通过叠加编排文件 `compose.postgres.yaml` 切换启用。
- `dbsrv-go` 必须支持 `OPENWYD_PUBLIC_DEMO=1` 匿名游客模式、登录互斥锁（`AccountLock` 防双登）及 ACID 事务性物品转移。

## Review Focus

1. **半包/粘包与畸形帧长度攻击**：TCP 流中 `Size < 12`、`Size > 8192`、分片抵达或 `CheckSum` 错配若未严格拒绝会导致越界读或解包漂移 — 由 Task 1 的边界与错校验测试钉死。
2. **8,792 B 存档二进制填充字节与 Windows-1252 编码丢失**：`STRUCT_ACCOUNTFILE` 中含 `dummy[212]`、结构体对齐补齐字节及葡语/拉丁字符（`WINDOWS-1252`），导入导出若走 UTF-8 截断会导致字节不一致 — 由 Task 2 & Task 4 的真实样本字节级往返测试钉死。
3. **双登并发与物品跨账号交易撕裂**：两台客户端同时登录同一账号或交易中途崩溃若缺行级锁/事务会导致装备复制 — 由 Task 3 的 PostgreSQL 并发事务测试与幂等键唯一约束测试钉死。
4. **遗留明文口令与 Argon2id 平滑升级冲突**：从 `CFileDB` 导入的历史测试账号（如 `ADMIN`/`admin`）原为明文口令，而新账号应使用 Argon2id 哈希 — 由 Task 3 & Task 4 的兼容校验与首次登录自动升级哈希测试钉死。
5. **C++ `tmsrv` 与 `dbsrv-go` 协议字段对齐偏移**：`MSG_DBCNFAccountLogin`（1,992 B）、`MSG_DBSaveMob`（2,936 B）、`MSG_SavingQuit`（2,960 B）若有任何 1 字节错位会导致 C++ `tmsrv` 解析乱码或 ASan 越界 — 由 Task 5 的 C++ 实编译黄金字节对比与实时 Docker 联调冒烟钉死。

---

## File Structure

- `server-go/go.mod` / `server-go/go.sum` — Go 1.22 模块定义
- `server-go/internal/protocol/codec.go` — `INITCODE`、12B `HEADER`、`pKeyWord[512]` 帧编解码器与 TCP 流分帧器
- `server-go/internal/protocol/packets.go` — 7.69 核心 DB/Game 封包常量与定长编解码（`AccountLogin`、`DBCNFAccountLogin`、`DBSaveMob`、`SavingQuit`、`GuildInfo` 等）
- `server-go/internal/savefmt/accountfile.go` — `STRUCT_ACCOUNTFILE`（8,792 B）与 `Common/GuildInfo`（3,932,160 B）二进制解析与还原
- `server-go/migrations/0001_core_accounts_chars.up.sql`（及 `.down.sql`）— 账号、角色、物品、Buff 表
- `server-go/migrations/0002_guilds_rankings_audit.up.sql`（及 `.down.sql`）— 公会、同盟/宣战、排行、物品审计日志表
- `server-go/migrations/0003_wydm_extensions.up.sql`（及 `.down.sql`）— 技能预设、强化保底/属性转移记录、赛季进度/Season Pass 表
- `server-go/internal/store/postgres.go`、`accounts.go`、`characters.go`、`items.go`、`guilds.go`、`wydm_ext.go` — PostgreSQL 仓储与 ACID 事务实现
- `server-go/cmd/cfiledb-migrate/main.go` — `CFileDB` ↔ PostgreSQL 双向导入/导出与 SHA-256 校验 CLI
- `server-go/cmd/dbsrv-go/main.go` + `server-go/internal/dbsrv/handler.go` + `sidecar_http.go` — 兼容 `:7514` 的 Go DBServer 与 `:7515` 扩展状态侧车 API + `/metrics`
- `server-go/internal/domains/{auth,world,economy,guild}/` + `server-go/cmd/gateway-go/main.go` — 模块化 Go 网关与域服务骨架及协议回放契约测试
- `docker/dbsrv-go.Dockerfile` + `compose.postgres.yaml` — PostgreSQL 16 + `dbsrv-go` 叠加编排

---

### Task 1: Go 模块骨架与 7.69 `CPSock` 线协议编解码器

**Files:**
- Create: `server-go/go.mod`, `server-go/internal/protocol/codec.go`, `server-go/internal/protocol/packets.go`
- Test: `server-go/internal/protocol/codec_test.go`, `server-go/internal/protocol/packets_test.go`

**Interfaces:**
- Consumes: `Servidor/Source/Code/CPSock.{h,cpp}`（`INITCODE = 0x1F11F311`, `pKeyWord[512]`）、`Servidor/Source/Code/Basedef.h` 结构体字节长。
- Produces:
  - `protocol.Header`（12 B），`protocol.EncodeFrame(raw []byte, keyIdx byte) ([]byte, error)`，`protocol.DecodeFrame(frame []byte) (raw []byte, err error)`
  - `protocol.StreamReader.ReadPacket(r io.Reader) ([]byte, error)`（含首包 4B `INITCODE` 校验与粘包/半包处理）
  - `protocol.DecodeAccountLogin(raw []byte) (AccountLoginPacket, error)` 等核心 7.69 DB/Login 结构体编解码函数。

- [ ] **Step 1: 初始化 `server-go/go.mod`（`module openwyd/server-go`，`go 1.22`）并编写失败测试 `server-go/internal/protocol/codec_test.go`**

```go
func TestEncodeDecodeRoundTripMatchesCppKeyWord(t *testing.T) { ... }
func TestDecodeRejectsChecksumMismatch(t *testing.T) { ... }
func TestStreamReaderHandlesFragmentedAndCoalescedFrames(t *testing.T) { ... }
func TestStreamReaderRejectsInvalidInitCodeAndOversizeFrame(t *testing.T) { ... }
```
在测试中嵌入由 C++ `CPSock::AddMessage` 实测生成的至少 1 组固定 `iKeyWord=0x2A` 黄金密文字节流断言，证明 Go 与 C++ 逐字节一致。

- [ ] **Step 2: 运行测试确认失败**

Run:
```bash
cd server-go && go test ./internal/protocol/... -v
```
Expected: FAIL（`undefined: EncodeFrame` 等编译失败）。

- [ ] **Step 3: 实现 `codec.go` 与 `packets.go`**

在 `codec.go` 中逐字节移植 `Servidor/Source/Code/CPSock.cpp:38-55` 的 512 字节 `pKeyWord`，按 `mod = i & 3`（`+<<1`, `->>3`, `+<<2`, `->>5`）实现加解密与 `Sum2 - Sum1` 校验；强制拒绝 `Size < 12`、`Size > 8192` 与非法 `INITCODE`。在 `packets.go` 中定义 `OpAccountLogin (0x020D)`、`OpDBAccountLogin (0x0803)`、`OpDBCNFAccountLogin (0x0416)`、`OpDBCreateCharacter (0x0802)`、`OpDBCharacterLogin (0x0804)`、`OpDBSaveMob (0x0807)`、`OpSavingQuit (0x0806)`、`OpGuildInfo (0x0E13)` 及其定长序列化校验。

- [ ] **Step 4: 运行单元测试确认通过**

Run:
```bash
cd server-go && go test -race ./internal/protocol/... -v
```
Expected: 全部测试 `PASS`（0 data race）。

- [ ] **Step 5: 提交**

```bash
git add server-go/go.mod server-go/internal/protocol/
git commit -m "feat(server-go): add 7.69 CPSock wire codec and core packet definitions"
```

---

### Task 2: `CFileDB`（`STRUCT_ACCOUNTFILE` 8,792 B + `GuildInfo`）二进制编解码器

**Files:**
- Create: `server-go/internal/savefmt/accountfile.go`, `server-go/internal/savefmt/guildinfo.go`
- Test: `server-go/internal/savefmt/savefmt_test.go`

**Interfaces:**
- Consumes: `Servidor/Source/Code/Basedef.h`（`STRUCT_ACCOUNTFILE`, `STRUCT_MOB`, `STRUCT_MOBExtra`, `STRUCT_GUILDINFO`）、`Servidor/Data/DBSrv/account/` 与 `Servidor/Data/Common/GuildInfo` 真实样本。
- Produces:
  - `savefmt.AccountFileSize = 8792`、`savefmt.ParseAccountFile(raw []byte) (*AccountFile, error)`、`(*AccountFile).MarshalBinary() ([]byte, error)`（保留未解析扩展/对齐原始片段 `RawTail`/`Dummy` 以确保字节级无损往返）
  - `savefmt.GuildInfoRecordSize = 60`、`savefmt.ParseGuildInfoTable(raw []byte) ([]GuildInfoEntry, error)`、`savefmt.MarshalGuildInfoTable(entries []GuildInfoEntry) ([]byte, error)`。

- [ ] **Step 1: 编写失败测试 `server-go/internal/savefmt/savefmt_test.go`**

```go
func TestParseAndMarshalRealAdminAccountFileByteExact(t *testing.T) {
    // 读取仓库内真实账号文件（Servidor/Data/DBSrv/account/A/admin），
    // ParseAccountFile 后再 MarshalBinary，bytes.Equal(orig, roundtrip) 必须为 true，
    // 且校验 AccountName（大小写不敏感匹配 "ADMIN"）、Equip 长度 == 18、Carry 长度 == 64。
}
func TestParseAccountFileRejectsTruncatedInput(t *testing.T) { ... }
func TestParseAccountFilePreservesWindows1252Characters(t *testing.T) { ... }
func TestParseAndMarshalRealGuildInfoTableByteExact(t *testing.T) { ... }
```

- [ ] **Step 2: 运行测试确认失败**

Run:
```bash
cd server-go && go test ./internal/savefmt/... -v
```
Expected: FAIL（包/函数未定义）。

- [ ] **Step 3: 实现 `accountfile.go` 与 `guildinfo.go`**

按 `layout_asserts.cpp` 与 Task 8 实测偏移（`Info` 216B、`Char[4]` 4×1040B、`Cargo[120]` 960B、`Coin` 4B、`ShortSkill[4][16]` 64B、`affect[4][32]`、`mobExtra[4]` 4×552B、账号尾区）精确解析，并完整保留原始二进制切片与 Windows-1252 字节；拒绝长度 `< 8792` 的截断输入。

- [ ] **Step 4: 运行测试确认通过**

Run:
```bash
cd server-go && go test -race ./internal/savefmt/... -v
```
Expected: 全部测试 `PASS`，真实 `ADMIN` 账号与 `Common/GuildInfo` 往返字节 100% 一致。

- [ ] **Step 5: 提交**

```bash
git add server-go/internal/savefmt/
git commit -m "feat(server-go): add byte-exact 8792B CFileDB account and GuildInfo codec"
```

---

### Task 3: 版本化 PostgreSQL Schema 迁移与 ACID 仓储层

**Files:**
- Create: `server-go/migrations/0001_core_accounts_chars.up.sql`, `0001_core_accounts_chars.down.sql`, `0002_guilds_rankings_audit.up.sql`, `0002_guilds_rankings_audit.down.sql`, `0003_wydm_extensions.up.sql`, `0003_wydm_extensions.down.sql`, `server-go/migrations/embed.go`
- Create: `server-go/internal/store/postgres.go`, `accounts.go`, `characters.go`, `items.go`, `guilds.go`, `wydm_ext.go`
- Test: `server-go/internal/store/store_integration_test.go`

**Interfaces:**
- Consumes: Task 2 `savefmt.AccountFile` / `GuildInfoEntry`、`docs/research/03-protocol-and-storage-spec.md` §4.4 8 表映射草案。
- Produces:
  - `migrations.ApplyUp(ctx, pool)` / `migrations.ApplyDown(ctx, pool)`
  - `store.Repository`：
    - `AcquireLoginLock(ctx, username string, serverID int) (bool, error)` / `ReleaseLoginLock(ctx, username string) error`
    - `VerifyAndUpgradePassword(ctx, username, plain string) (bool, error)`（支持历史明文首次登录透明升级为 Argon2id）
    - `SaveAccountSnapshot(ctx, acc *savefmt.AccountFile) error` / `LoadAccountSnapshot(ctx, username string) (*savefmt.AccountFile, error)`
    - `TransferItemAtomic(ctx, req ItemTransferRequest) error`（含 `idempotency_key` 防重放与行锁防复制）
    - `UpsertSkillPreset(ctx, charID int64, preset SkillPreset) error`、`RecordEnhanceTransfer(ctx, ...) error`、`UpsertSeasonProgress(ctx, ...) error`（供 Phase 04 直接消费）。

- [ ] **Step 1: 编写失败集成测试 `server-go/internal/store/store_integration_test.go`**

覆盖 5 个核心断言（通过环境变量 `OPENWYD_TEST_PG_DSN` 驱动，未设置时明确 `t.Skip` 并在本地启动临时 `postgres:16` 容器跑通）：
1. `TestMigrationsUpDownIdempotent`（`Up → Down → Up` 幂等）
2. `TestConcurrentLoginLockPreventsDoubleLogin`（双 goroutine 抢占同一账号锁，仅 1 成功）
3. `TestLegacyPlaintextPasswordUpgradesToArgon2idOnLogin`
4. `TestTransferItemAtomicAndIdempotencyKey`（并发双花/重复 `idempotency_key` 仅成功一次且源/目标槽位守恒）
5. `TestCharacterClassIDAllowsFifthClassWarriorAndSkillPresets`（验证 `class_id = 4`（Warrior）与多套 `character_skill_presets` 正常落库读回）。

- [ ] **Step 2: 运行测试确认失败**

Run:
```bash
cd server-go && go test ./internal/store/... -v
```
Expected: FAIL（包/表结构尚未实现）。

- [ ] **Step 3: 编写 SQL 迁移脚本与 `internal/store/` 仓储实现**

确保全部 8 组表（`accounts`, `characters`, `character_items`, `character_affects`, `character_skill_presets`, `guilds`, `guild_relations`, `rankings`, `season_progress`, `item_audit_logs`）含主键、唯一约束（大小写不敏感 `LOWER(username)` / `LOWER(name)`）、索引与事务封装；账号表保留 `raw_compat_blob BYTEA` 用于 7.69 未拆分尾字段零损回放。

- [ ] **Step 4: 启动本地 PostgreSQL 16 测试实例并运行全量集成测试**

Run:
```bash
docker run --rm -d --name openwyd-pg-test -e POSTGRES_PASSWORD=test -e POSTGRES_DB=openwyd -p 55432:5432 postgres:16-alpine
sleep 3
cd server-go && OPENWYD_TEST_PG_DSN="postgres://postgres:test@127.0.0.1:55432/openwyd?sslmode=disable" go test -race ./internal/store/... -v
docker stop openwyd-pg-test
```
Expected: 全部 5 项集成测试 `PASS`（0 race）。

- [ ] **Step 5: 提交**

```bash
git add server-go/migrations/ server-go/internal/store/ server-go/go.mod server-go/go.sum
git commit -m "feat(server-go): add versioned PostgreSQL migrations and ACID repository layer"
```

---

### Task 4: `CFileDB` ↔ PostgreSQL 双向导入导出与字节校验工具

**Files:**
- Create: `server-go/cmd/cfiledb-migrate/main.go`, `server-go/internal/migrate/cfiledb_sync.go`
- Test: `server-go/internal/migrate/cfiledb_sync_test.go`

**Interfaces:**
- Consumes: Task 2 `savefmt`、Task 3 `store.Repository`。
- Produces:
  - `migrate.ImportFromDir(ctx, repo, dbsrvRunDir, commonDir string) (ImportReport, error)`
  - `migrate.ExportToDir(ctx, repo, outDbsrvDir, outCommonDir string) (ExportReport, error)`
  - CLI：`cfiledb-migrate --mode import|export|verify --dsn ... --dbsrv-dir ... --common-dir ...`。

- [ ] **Step 1: 编写失败测试 `server-go/internal/migrate/cfiledb_sync_test.go`**

```go
func TestImportExportRoundTripMatchesOriginalSha256(t *testing.T) {
    // 导入 Servidor/Data/DBSrv + Servidor/Data/Common 到 PG，再导出至临时目录，
    // 校验所有账号文件 8,792 B 与 GuildInfo 3,932,160 B 的 SHA-256 与源文件完全一致，
    // 且忽略/报错过滤 Windows 保留名 COM1/LPT1。
}
```

- [ ] **Step 2: 运行测试确认失败**

Run:
```bash
cd server-go && go test ./internal/migrate/... -v
```
Expected: FAIL（包未定义）。

- [ ] **Step 3: 实现双向同步核心与 CLI 入口**

支持 `--dry-run`、冲突策略（`--on-conflict skip|overwrite`）、逐账号 SHA-256 校验报告与 Windows 保留名（`COM0..9` / `LPT0..9`）安全防护。

- [ ] **Step 4: 对真实 `Servidor/Data/` 运行集成测试确认通过**

Run:
```bash
docker run --rm -d --name openwyd-pg-test -e POSTGRES_PASSWORD=test -e POSTGRES_DB=openwyd -p 55432:5432 postgres:16-alpine
sleep 3
cd server-go && OPENWYD_TEST_PG_DSN="postgres://postgres:test@127.0.0.1:55432/openwyd?sslmode=disable" go test -race ./internal/migrate/... -v
docker stop openwyd-pg-test
```
Expected: `PASS`，导入再导出 SHA-256 100% 匹配。

- [ ] **Step 5: 提交**

```bash
git add server-go/internal/migrate/ server-go/cmd/cfiledb-migrate/
git commit -m "feat(server-go): add bidirectional CFileDB to PostgreSQL migration tool"
```

---

### Task 5: 兼容 7.69 `:7514` 的 Go `dbsrv-go` 与 Phase 04 扩展状态侧车接口

**Files:**
- Create: `server-go/internal/dbsrv/server.go`, `server-go/internal/dbsrv/handler.go`, `server-go/internal/dbsrv/sidecar_http.go`, `server-go/cmd/dbsrv-go/main.go`
- Create: `docker/dbsrv-go.Dockerfile`, `compose.postgres.yaml`
- Test: `server-go/internal/dbsrv/handler_test.go`, `server-go/internal/dbsrv/sidecar_http_test.go`

**Interfaces:**
- Consumes: Task 1 `protocol`、Task 2 `savefmt`、Task 3 `store.Repository`、现有 C++ `tmsrv`（端口 `:7514`）。
- Produces:
  - TCP `:7514` 7.69 DBServer（完整响应 `_MSG_DBAccountLogin`, `_MSG_DBCreateCharacter`, `_MSG_DBDeleteCharacter`, `_MSG_DBCharacterLogin`, `_MSG_DBSaveMob`, `_MSG_SavingQuit`, `_MSG_DBNoNeedSave`, `_MSG_GuildInfo`, `_MSG_GuildAlly`, `_MSG_War`, `_MSG_UpdateExpRanking`, 支持 `OPENWYD_PUBLIC_DEMO=1` 自动建号）
  - HTTP `:7515` 内部侧车 API（`/healthz`, `/metrics`, `/v1/characters/{id}/skill-presets`, `/v1/items/enhance-transfer`, `/v1/seasons/{id}/progress`，供 Phase 04 C++ `tmsrv` 与管理后台直接持久化扩展状态）。

- [ ] **Step 1: 编写失败测试 `handler_test.go` 与 `sidecar_http_test.go`**

测试：
1. `TestLoginCreateCharSaveQuitFlowOverCPSock`（模拟 `tmsrv` 通过真实 TCP + `INITCODE` + `CPSock` 加密完成登录→建角→选角→存档→退出释放锁全流程）
2. `TestPublicDemoModeAutoCreatesAccount`
3. `TestSidecarHTTPPersistsSkillPresetsAndMetrics`（校验 `/v1/characters/1/skill-presets` PUT/GET 与 `/metrics` 包含 `openwyd_dbsrv_packets_total`）。

- [ ] **Step 2: 运行测试确认失败**

Run:
```bash
cd server-go && go test ./internal/dbsrv/... -v
```
Expected: FAIL（包未定义）。

- [ ] **Step 3: 实现 `dbsrv-go`、`sidecar_http.go`、`docker/dbsrv-go.Dockerfile` 与 `compose.postgres.yaml`**

在 `compose.postgres.yaml` 中添加 `postgres`（PostgreSQL 16 + `pg_isready` healthcheck）并将 `dbsrv` 服务替换为 `dbsrv-go`（启动前自动执行迁移与初始 `ADMIN` 种子导入），保持 `tmsrv`、`wsproxy`、`web` 零修改直接连入。

- [ ] **Step 4: 运行 Go 单测 + Docker 叠加编排全栈 Playwright 登录回归**

Run:
```bash
cd server-go && go test -race ./internal/dbsrv/... -v
cd ..
docker compose -f compose.yaml -f compose.override.yaml -f compose.postgres.yaml up --build -d
docker compose -f compose.yaml -f compose.override.yaml -f compose.postgres.yaml ps
PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH=/usr/bin/google-chrome \
  node webclient/client-wasm/tools/playwright_live_login_smoke.mjs \
  --url http://127.0.0.1:8080/ --account ADMIN --password admin \
  --screenshot webclient/client-wasm/build/reports/live-login-pg-smoke.png
```
Expected: Go 测试 `PASS`；容器全 `healthy`；Playwright 冒烟退出码 `0`、`ok: true`、`glErrorTotal: 0`，且重启 `dbsrv-go` 后 PostgreSQL 数据持久保留。

- [ ] **Step 5: 提交**

```bash
git add server-go/internal/dbsrv/ server-go/cmd/dbsrv-go/ docker/dbsrv-go.Dockerfile compose.postgres.yaml
git commit -m "feat(server-go): add PostgreSQL-backed dbsrv-go drop-in replacement and sidecar API"
```

---

### Task 6: 模块化 Go 网关骨架、分域服务接口与 7.69 协议回放契约套件

**Files:**
- Create: `server-go/internal/domains/auth/service.go`, `server-go/internal/domains/world/service.go`, `server-go/internal/domains/economy/service.go`, `server-go/internal/domains/guild/service.go`
- Create: `server-go/cmd/gateway-go/main.go`（可选替代 `wsproxy`，支持 WSS/TCP 桥接、连接限流、协议指标与按 Opcode 分流路由）
- Test: `server-go/internal/contract/replay_test.go`

**Interfaces:**
- Consumes: Task 1 `protocol`、Task 3 `store.Repository`、Task 5 `dbsrv-go`。
- Produces:
  - 4 个清晰领域边界包（`auth`、`world`、`economy`、`guild`），为后续按域平滑承接 `tmsrv` 逻辑与 Phase 07 `/metrics` 指标埋点提供统一底座
  - 协议回放契约测试 `go test ./internal/contract/...`（验证 7.69 登录、移动、装备更新、存档全套黄金包序列）。

- [ ] **Step 1: 编写失败的契约回放测试 `server-go/internal/contract/replay_test.go`**

```go
func TestGatewayProxiesAndMeters769LoginSequence(t *testing.T) { ... }
func TestDomainInterfacesSatisfyAuthWorldEconomyGuildContracts(t *testing.T) { ... }
```

- [ ] **Step 2: 运行测试确认失败**

Run:
```bash
cd server-go && go test ./internal/contract/... ./internal/domains/... -v
```
Expected: FAIL（包未定义）。

- [ ] **Step 3: 实现 `gateway-go` 与 4 个领域接口包（含 Prometheus 指标注册）**

`gateway-go` 暴露 WebSocket `/ws` → TCP `tmsrv:8281` 转发与 `/metrics`（记录 `openwyd_gateway_connections_active`、`openwyd_gateway_packets_total{opcode,direction}`、`openwyd_gateway_packet_latency_seconds`），不破坏原 7.69 字节流。

- [ ] **Step 4: 运行整个 `server-go` 全量测试套件**

Run:
```bash
cd server-go && go test -race ./... -v
```
Expected: 全部包 `PASS`（0 failure, 0 data race）。

- [ ] **Step 5: 提交**

```bash
git add server-go/internal/domains/ server-go/internal/contract/ server-go/cmd/gateway-go/
git commit -m "feat(server-go): add modular domain boundaries, metered gateway-go, and 7.69 contract replay tests"
```
