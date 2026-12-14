# R2（L3）：Live-Ops Go 服务拆分与热更运营体系设计文档

- **日期**：2026-12-13
- **适用仓库**：`OpenWyd`（分支 `main`）
- **上位蓝图**：`docs/superpowers/specs/2026-12-13-wydm-mobile-ui-progression-and-longterm-design.md`（Part II — 重构 R2 / 长期阶段 L3）
- **状态**：已完成并验收（Completed & Verified on `:9090`，`00dbd0d..149477a`，详见 `docs/research/12-launch-readiness-report.md` §12）
- **已确认架构路线**：**方案 A — 独立 `internal/liveops` 领域模块 + 挂载于 `dbsrv-go` Sidecar（`:7515`）**

---

## 1. 背景与核心目标（Intent & Why）

Part I（Phase M0–M4，含 `R1`）已在 `:9090` 稳定跑通全端默认 WYD M 手游界面、360° 触控/键鼠操作与 Go 侧主线任务（`0x4109`）。目前 `dbsrv-go`（`:7515`）虽已具备基础的 `/v1/admin/*`（封禁、审计、切换活跃赛季）与 `/internal/wydm/quest/*`，但日常商业化运营所需的**邮件与补偿发放、全服公告与活动日历、任务/活动/赛季配置热更、排行榜与公会/攻城结算**仍缺少闭环，且 `quests.json` 仍绑定在二进制内嵌静态加载，修改活动或公告仍需要重新编译或重启服务。

R2 的核心目的是在**不增加 `TMSrv` C++ 运营复杂度、不新增运维容器负担**的前提下，把所有运营与社交结算职责彻底收口到 Go 独立领域模块 `server-go/internal/liveops/`，使 `TMSrv` 严格保持为“实时战斗、移动碰撞、道具/数值原子落袋”的轻量战斗引擎。

### 1.1 目标（Goals）
1. **零重启配置热更**：通过 PostgreSQL + 内存原子快照（`atomic.Pointer`）热更主线任务表（`quests`）、运营活动日历（倍率/排期活动）、全服公告与活跃赛季配置；`TMSrv` 后台轮询增量拉取，**0 次重编、0 次重启**即可生效（含在线 `SeasonConfig` 热切）。
2. **服务端权威邮件与补偿系统**：支持单角色（`character`）、单账号（`account`，每账号限领 1 次）、全服广播（`global`，按角色幂等领取）三类邮件与附件（经验、金币、最多 1 项道具）；全服补偿 O(1) 写入模板表，默认按 `eligible_created_before` 防新建小号刷补偿，附件领奖前预检背包空位防满包吞邮件，经 `TMSrv` 原子入包。
3. **排行榜与公会/攻城/竞技场幂等结算**：在 Go 侧实现幂等结算引擎，支持 `guild_siege`（GM 传入胜方公会，向全公会成员发奖）、`royal_arena_season` 与 `level_ranking` 周期结算，更新榜单与结算记录并按确定性幂等键自动投递奖励邮件，全程记录 `admin_audit_logs`。
4. **前端手游端到端闭环**：在 `webclient/wydm-mobile/` 接入顶部公告跑马灯与“邮件/活动/排行”抽屉视图（严格遵守 `R1` `IGameBridge v1` 隔离），并在 `:9090` 完成实机 Playwright 验收。
5. **为 R3 多服独立部署保留零重写接缝**：`internal/liveops` 不依赖 `dbsrv` 7.69 TCP 会话内部状态，仅依赖独立 `Store` 接口与通用 Bearer 鉴权中间件，未来多服拆分为独立 `cmd/liveops-go` 容器时无需重写业务逻辑。

### 1.2 非目标（Non-Goals）
- 本期不新增第 6 个 Docker 容器（`liveops-go` 独立进程部署留待 R3 多服化阶段）。
- 本期不修改 `server_id = 0` 多服分区模型与全量经济账本（属于 R3 范围，但 R2 新建表结构全部预留 `server_id` 字段默认 `0` 以平滑衔接 R3）。
- 本期不引入第三方商业付费网关或充值回调。
- 本期不改造 C++ `TMSrv` 既有战斗/寻路/攻城实时战场与 Boss 刷新调度逻辑，也不在 R2 实现 `login_bonus` 登录自动发奖状态机（`login_bonus` / `boss_rush` / `siege_cup` 在 R2 作为活动日历与运营排期展示项，配合 GM 邮件与跑马灯联动）。

### 1.3 反目标（Anti-Goals — 即使“能跑”也判定为失败的情况）
- **继续向 C++ `TMSrv` 堆砌活动/邮件表结构或硬编码活动开关**，导致每次运营改动都要重编重启 `TMSrv`。
- **公网暴露写接口或内部 GM 路由**：`/v1/admin/*`、`/internal/*` 任何路径在 Nginx 公网入口可访问，或邮件领奖绕过 `TMSrv` 直接由未鉴权 HTTP 触发。
- **非幂等发奖/结算或满包吞邮件**：重复提交同 `idempotency_key` 邮件、同一账号多角色重复领取 `account` 邮件、新建小号刷历史补偿、背包满时把邮件标记已领导致道具丢失、或重复触发同一场攻城/赛季结算产生双倍奖励。
- **破坏既有 `R1` 隔离或经典模式**：`wydm-mobile` 抽屉直接访问 `window.Module` / `_wyd_*`，或 `?ui=classic` 与既有 41 个 Node 单测、46 个 Python 单测、71 个 C++ 单测回归失败。

---

## 2. 硬性约束（Constraints）

1. **部署拓扑**：严格保持 Docker / `docker compose` 5 容器拓扑（`postgres`、`dbsrv`、`tmsrv`、`wsproxy`、`web`，`openwyd-wydm-9090` 监听 `0.0.0.0:9090`，构建使用 `--pull never`），不引入 Kubernetes。
2. **安全边界**：
   - Nginx（`docker/nginx.conf` 与 `docker/nginx.prod.conf`）继续对 `/v1/admin`、`/api/admin`、`/api/v1/admin`、`/internal` 返回 `403`。
   - 新增公开只读代理 `/api/liveops/` 仅转发至 `dbsrv:7515/v1/liveops/public/`，且仅允许 `GET`/`HEAD` 方法（含 IP 令牌桶限流）。
   - 所有 GM 写操作统一挂在 `/v1/admin/liveops/*` 并复用 `OPENWYD_ADMIN_TOKEN` Bearer 鉴权（未配置 Token 时默认返回 `403`）。
3. **协议兼容**：延续 `0x4101..0x4109` 编号段，新增定长扩展协议 `_MSG_MailAction = 0x410A`，不破坏 7.69 原有封包布局。
4. **语言**：默认简体中文（`zh-CN`），所有公告、活动、邮件与排行榜文案支持 UTF-8 中文。
5. **验收门禁**：C++ ASan+UBSan `openwyd_gameplay_tests`、Go `go test -race -count=1 ./...`、Node 单元测试、Python 工具单测、以及 `:9090` 实机 Playwright 验收（`glErrorTotal === 0`、`consoleErrors === []`）全部通过。

---

## 3. 架构路线对比与选定结论（Approaches）

| 路线 | 方案概要 | 核心权衡 | 结论 |
| --- | --- | --- | --- |
| **方案 A（已选定）** | **独立 `server-go/internal/liveops/` 领域模块 + 挂载于 `dbsrv-go` Sidecar（`:7515`）** | 保持 5 容器轻量拓扑，直接复用 PostgreSQL 连接池、`SidecarClient`（`dbsrv:7515`）与 `/v1/admin/*` 审计鉴权；代码边界与 `dbsrv` TCP 解耦，R3 多服时可直接套壳为 `cmd/liveops-go`。代价是与 `dbsrv` 共进程（热更无需重启）。 | **已选定** |
| 方案 B | 新增第 6 个独立容器 `liveops-go`（`:7516`） | 物理进程隔离、独立启停，但单服阶段增加镜像构建、`TMSrv` 双 Sidecar 地址维护与健康检查复杂度，属于过早拆分。 | 留待 R3 多服化 |

---

## 4. 详细架构与模块设计

### 4.1 职责边界（`TMSrv` vs `internal/liveops`）

| 能力域 | 归属方 | 职责边界 |
| --- | --- | --- |
| 活动日历、全服公告、赛季与任务配置热更 | Go `internal/liveops` | 配置校验、PG 持久化、内存原子热切、版本化只读分发、GM 审计 |
| 邮件投递、已读/删除状态、资格校验与附件幂等核销 | Go `internal/liveops` | `liveops_mails` + `liveops_mail_receipts` 事务核销（含账号级防重、建角时间校验、空位预检）、返回待发放奖励 |
| 排行榜查询与公会/攻城/竞技场周期结算 | Go `internal/liveops` | 基于 PG 数据计算名次与归属、写入 `liveops_settlements` / `rankings`、按确定性幂等键自动发奖邮件 |
| 实时倍率应用、赛季热切、公告广播、邮件附件入包 | C++ `TMSrv` | 每 15 秒拉取 `runtime-config` 更新倍率/活跃赛季/跑马灯；收到 `0x410A` 领奖时先数背包空位再调用 Sidecar，确认成功后原子发放经验/金币/物品 |
| 跑马灯、活动/邮件/排行抽屉 | Web `wydm-mobile` | 通过 `/api/liveops/public/*` 拉取只读公告/活动/榜单；通过 `IGameBridge v1`（`0x410A`）收发邮件与领奖 |

### 4.2 PostgreSQL 迁移 `0007_liveops_mail_events_and_settlement`

新增迁移文件 `server-go/migrations/0007_liveops_mail_events_and_settlement.{up,down}.sql`（全部预留 `server_id INTEGER NOT NULL DEFAULT 0` 对齐 R3，不破坏 `0001..0006` 既有约束）：

1. **`liveops_configs`**：动态配置热更表
   - `config_key TEXT PRIMARY KEY`（如 `'quests'`、`'runtime_meta'`）
   - `version BIGINT NOT NULL DEFAULT 1`
   - `payload_json JSONB NOT NULL`
   - `updated_by TEXT NOT NULL DEFAULT 'system'`
   - `updated_at TIMESTAMPTZ NOT NULL DEFAULT NOW()`
2. **`liveops_announcements`**：全服公告与跑马灯表
   - `id BIGSERIAL PRIMARY KEY`, `server_id INTEGER NOT NULL DEFAULT 0`
   - `title TEXT NOT NULL`, `body TEXT NOT NULL`, `category TEXT NOT NULL CHECK (category IN ('marquee','banner','maintenance'))`
   - `priority INTEGER NOT NULL DEFAULT 0`, `starts_at TIMESTAMPTZ NOT NULL`, `ends_at TIMESTAMPTZ NOT NULL`, `active BOOLEAN NOT NULL DEFAULT TRUE`
   - `created_by TEXT NOT NULL DEFAULT 'admin'`, `updated_at TIMESTAMPTZ NOT NULL DEFAULT NOW()`
3. **`liveops_events`**：运营活动日历与倍率配置表
   - `id BIGSERIAL PRIMARY KEY`, `server_id INTEGER NOT NULL DEFAULT 0`, `event_key TEXT NOT NULL UNIQUE`
   - `title TEXT NOT NULL`, `description TEXT NOT NULL DEFAULT ''`, `event_type TEXT NOT NULL CHECK (event_type IN ('double_exp','double_drop','login_bonus','boss_rush','siege_cup'))`
   - `starts_at TIMESTAMPTZ NOT NULL`, `ends_at TIMESTAMPTZ NOT NULL`, `active BOOLEAN NOT NULL DEFAULT TRUE`
   - `config_json JSONB NOT NULL DEFAULT '{}'::jsonb`（`double_exp` / `double_drop` 携带 `exp_multiplier` / `drop_multiplier`；其余 3 类为活动日历与运营排期展示项）
   - `updated_at TIMESTAMPTZ NOT NULL DEFAULT NOW()`
4. **`liveops_mails`**：邮件主表（支持单角色 / 单账号 / 全服模板 O(1) 写入）
   - `id BIGSERIAL PRIMARY KEY`, `idempotency_key TEXT NOT NULL UNIQUE`, `server_id INTEGER NOT NULL DEFAULT 0`
   - `scope TEXT NOT NULL CHECK (scope IN ('character','account','global'))`
   - `target_character_id BIGINT REFERENCES characters(id) ON DELETE CASCADE`
   - `target_account_id BIGINT REFERENCES accounts(id) ON DELETE CASCADE`
   - `sender_name TEXT NOT NULL DEFAULT '系统管理员'`, `title TEXT NOT NULL`, `body TEXT NOT NULL`
   - `attachments_json JSONB NOT NULL DEFAULT '{}'::jsonb`（固定单道具模型：`{exp, gold, item_id, item_qty}`，与 `0x410A` 一一对应）
   - `starts_at TIMESTAMPTZ NOT NULL DEFAULT NOW()`, `expires_at TIMESTAMPTZ NOT NULL DEFAULT NOW() + INTERVAL '30 days'`
   - `eligible_created_before TIMESTAMPTZ`（`global` / `account` 邮件默认等于 `starts_at`，禁止发奖后新建小号刷补偿；仅当 GM 显式传 `allow_new_characters: true` 时置 `NULL`）
   - `created_by TEXT NOT NULL DEFAULT 'admin'`, `created_at TIMESTAMPTZ NOT NULL DEFAULT NOW()`
5. **`liveops_mail_receipts`**：幂等阅读 / 领取 / 删除回执表
   - `mail_id BIGINT NOT NULL REFERENCES liveops_mails(id) ON DELETE CASCADE`
   - `character_id BIGINT NOT NULL REFERENCES characters(id) ON DELETE CASCADE`
   - `account_id BIGINT NOT NULL REFERENCES accounts(id) ON DELETE CASCADE`
   - `mail_scope TEXT NOT NULL CHECK (mail_scope IN ('character','account','global'))`
   - `read_at TIMESTAMPTZ`, `claimed_at TIMESTAMPTZ`, `deleted_at TIMESTAMPTZ`
   - `PRIMARY KEY (mail_id, character_id)`
   - **账号级防重唯一索引**：`CREATE UNIQUE INDEX ux_liveops_mail_receipts_account_claim ON liveops_mail_receipts (mail_id, account_id) WHERE mail_scope = 'account' AND claimed_at IS NOT NULL;`（从数据库层保证同一账号 4 个角色并发领奖也只能成功 1 次）
6. **`liveops_settlements`**：公会攻城 / 竞技场 / 排行榜周期结算幂等记录表
   - `id BIGSERIAL PRIMARY KEY`, `settlement_key TEXT NOT NULL UNIQUE`
   - `settlement_type TEXT NOT NULL CHECK (settlement_type IN ('guild_siege','royal_arena_season','level_ranking'))`
   - `server_id INTEGER NOT NULL DEFAULT 0`, `season_id INTEGER NOT NULL DEFAULT 1`
   - `status TEXT NOT NULL DEFAULT 'completed'`
   - `summary_json JSONB NOT NULL DEFAULT '{}'::jsonb`
   - `reward_mail_ids JSONB NOT NULL DEFAULT '[]'::jsonb`
   - `settled_by TEXT NOT NULL DEFAULT 'admin'`, `settled_at TIMESTAMPTZ NOT NULL DEFAULT NOW()`

### 4.3 Go 模块结构（`server-go/internal/liveops/`）

- `store.go`：定义 `liveops.Store` 最小持久化接口，由 `*store.Repository`（新增 `server-go/internal/store/liveops.go`）实现。
- `config_center.go`：维护 `atomic.Pointer[store.QuestCatalog]` 与单调递增的 `configVersion`；启动时先加载 PG `liveops_configs['quests']`，无记录时回退至内嵌 `server-go/config/quests.json`。`RegisterQuestRoutes` 改为通过 `QuestCatalogProvider` 函数读取当前原子快照。任何热更写操作（更新 `quests`、公告、活动、或 `PUT /v1/admin/seasons/active` 切换活跃赛季）均自动递增 `configVersion`。
- `service.go`：
  - **邮件服务**：
    - `ListMails(characterID)`：按 `scope` 匹配 `character` / `account` / `global`、过滤过期与已删除邮件、校验 `eligible_created_before IS NULL OR characters.created_at <= eligible_created_before`，并对 `scope = 'account'` 聚合回执判定同账号是否已由其他角色领取。
    - `ClaimMail(characterID, mailID, freeCarrySlots)`：在 PG 事务中校验邮件归属、有效期、`eligible_created_before`、以及“若附件含道具（`item_id > 0 && item_qty > 0`）则要求 `freeCarrySlots >= 1`，否则直接返回 `ErrInventoryFull`（HTTP `422`）而不写入 `claimed_at`”；全部通过后原子写入 `claimed_at`（受主键与 `ux_liveops_mail_receipts_account_claim` 双重并发保护），重复领取返回 `ErrMailAlreadyClaimed`（HTTP `409` + `already_claimed: true` + 零奖励）。
  - **倍率聚合**：多个重叠活跃活动分别对 `exp_multiplier` 与 `drop_multiplier` 取**最大值（`max`）**，再钳制到 `[1.0, 5.0]`（避免多活动误叠加产生指数级倍率爆炸）。
  - **幂等结算引擎**：
    - `guild_siege`：GM 在请求体传入 `settlement_key`、`winner_guild_id`、可选 `city`、`previous_owner_guild_id` 与可选 `member_reward` / `leader_bonus`（未传时使用内置默认奖励）。在单事务内检查 `settlement_key` 幂等性，查询 `characters WHERE guild_id = winner_guild_id AND deleted_at IS NULL` 向**全体公会成员**按确定性幂等键 `settle:<settlement_key>:char:<char_id>` 投递奖励邮件（若 `leader_char_id` 存在且配置了 `leader_bonus` 则额外投递会长奖励）；若 `previous_owner_guild_id > 0 && previous_owner_guild_id != winner_guild_id` 则同步更新 `guild_relations(relation_type='siege_owner')`，否则仅在 `liveops_settlements.summary_json` 记录归属而不违反 `0002` 外键与非自环约束。
    - `royal_arena_season`：统计目标赛季 `[starts_at, ends_at]` 内 `royal_arena_results` 中各 `winner_character_id` 胜场数（按胜场降序、末次获胜时间升序），刷新 `rankings(category='arena')` 并向 Top-N 按梯队奖励（请求体可覆盖，默认内置 Top1/Top2-3/Top4-10 梯队）发奖邮件。
    - `level_ranking`：对 `characters WHERE deleted_at IS NULL` 按 `(level DESC, exp DESC, id ASC)` 快照写入 `rankings(category='level')`，并向 Top-N 按梯队奖励发奖邮件（保留既有 `category='exp'` 写入不破坏兼容）。
    - 公开榜单 `GET /v1/liveops/public/rankings?category=level|arena|guild&limit=50`：`level` 优先读 `rankings('level')`（无快照时实时回退查询 `characters`）；`arena` 读 `rankings('arena')`；`guild` 读 `guilds` 按 `(fame DESC, level DESC, guild_id ASC)`。
- `http.go`：提供三组路由挂载方法：
  1. **GM 管理路由**（统一复用 `OPENWYD_ADMIN_TOKEN` Bearer 中间件 + 写入 `admin_audit_logs`）：
     - `POST /v1/admin/liveops/mail`
     - `GET/POST /v1/admin/liveops/announcements`、`PUT/DELETE /v1/admin/liveops/announcements/{id}`
     - `GET/POST /v1/admin/liveops/events`、`PUT/DELETE /v1/admin/liveops/events/{id}`
     - `GET/PUT /v1/admin/liveops/configs/quests`
     - `GET /v1/admin/liveops/settlements`、`POST /v1/admin/liveops/settlements/{type}`
  2. **内部 Sidecar 路由**（仅限 Docker 内网 `TMSrv` 调用，Nginx 拦截 `/internal`）：
     - `GET /internal/wydm/liveops/runtime-config`（返回 `config_version`、活跃 `active_season`、钳制后的 `exp_multiplier` / `drop_multiplier`、最新有效跑马灯公告列表）
     - `GET /internal/wydm/liveops/mail/{characterId}`
     - `POST /internal/wydm/liveops/mail/{characterId}/read`
     - `POST /internal/wydm/liveops/mail/{characterId}/claim`（请求体含 `mail_id` 与 `free_carry_slots`）
     - `POST /internal/wydm/liveops/mail/{characterId}/delete`
  3. **公开只读路由**（经 Nginx `/api/liveops/` 代理至 `/v1/liveops/public/`，仅允许 `GET`/`HEAD`，带每 IP 令牌桶限流）：
     - `GET /v1/liveops/public/feed`（当前有效公告、活动日历、活跃赛季摘要、配置版本）
     - `GET /v1/liveops/public/rankings?category=level|arena|guild&limit=50`

### 4.4 C++ `TMSrv` 轻量接入与 `_MSG_MailAction`（`0x410A`）

1. **运行时配置热拉取（零重启）**：
   - 在 `SidecarClient` 新增 `FetchRuntimeConfig()`，由 `TMSrv` 后台定时器每 15 秒异步拉取 `/internal/wydm/liveops/runtime-config`。
   - 版本号变化时原子更新内存中的：
     - `g_LiveOpsExpMultiplier`（float，默认 `1.0`，范围 `[1.0, 5.0]`）：在 `MobKilled.cpp` 现有 `DOUBLEMODE` 结算后的击杀经验上直接乘算（保留既有 `DOUBLEMODE` 不破坏旧 GM 命令）；
     - `g_LiveOpsDropMultiplier`（float，默认 `1.0`，范围 `[1.0, 5.0]`）：在 `MobKilled.cpp` 最终 `droprate` 阈值上缩放（`> 1.0` 时 `effectiveRate = max(1, int(droprate / g_LiveOpsDropMultiplier))`）；
     - **活跃 `SeasonConfig` 热切**：原子更新全局活跃赛季配置（`season_id`、`points_per_tier`、`max_tier`）；新登录/重连角色立即按新赛季加载，在线玩家下次触发赛季积分或领奖时检测到会话 `season_id != active_season_id` 则重置内存赛季进度为新赛季并继续运行，无需重启 `TMSrv`；
     - **跑马灯公告**：检测新增高优跑马灯公告 ID 并向在线连接广播系统消息。
   - 失败降级：若 Sidecar 短暂不可达，保持上一次已验证配置（默认倍率 `1.0`），绝不阻塞战斗主循环。
2. **邮件协议 `_MSG_MailAction`（`0x410A`）**：
   - 固定布局 `MSG_MailAction`：`Header` + `uint8_t action`（`0=ListSync`, `1=MarkRead`, `2=ClaimAttachment`, `3=Delete`）+ `uint8_t status`（`0=OK`, `1=AlreadyClaimed`, `2=NotFound`, `3=Error`, `4=InventoryFull`）+ `uint16_t unreadCount` + `uint32_t mailId` + `uint32_t rewardExp` + `uint32_t rewardGold` + `uint16_t rewardItemId` + `uint16_t rewardItemQty` + `uint8_t flags`（bit0=read, bit1=claimed, bit2=hasAttachment）+ `uint8_t index` + `uint8_t total` + `uint8_t reserved` + `char titleUtf8[48]` + `char bodyUtf8[96]`。
   - `TMSrv` 收到 `ClaimAttachment` 后先统计 `pMob[conn].MOB.Carry` 空槽数量 `freeCarrySlots`，传入 `/internal/wydm/liveops/mail/{characterId}/claim`：
     - `200 OK`：原子发放 `rewardExp`、`rewardGold`、`rewardItemId/Qty` 至 `pMob[conn]`，回推 `0x410A (status=0)` 与最新属性/背包；
     - `409 Conflict`：零发放，回推 `0x410A (status=1)`；
     - `422 Unprocessable Entity`（`INVENTORY_FULL`）：零发放且邮件保持未领，回推 `0x410A (status=4)`。
   - `gateway-go` 同步在 `inspector.go` 登记 `0x410A` 路由指标。

### 4.5 客户端 `IGameBridge v1` 扩展与 `wydm-mobile` 闭环

- WASM 新增 2 个导出（继续严格收敛于 `webclient/wydm-mobile/bridge/`，严守 `R1`）：
  - `_wyd_bridge_get_mail_json()` -> `{ unreadCount, lastStatus, mails: [{ mailId, title, body, read, claimed, hasAttachment, rewardExp, rewardGold, rewardItemId, rewardItemQty }] }`
  - `_wyd_mobile_mail_action(int action, int mailId)` -> 发送 `0x410A`
- `webclient/wydm-mobile/` 新增：
  - `field_hud.mjs` 顶部公告跑马灯条（轮询 `/api/liveops/public/feed`，无有效公告时自动隐藏，不遮挡血条/小地图）。
  - `drawers/liveops_drawer.mjs`（挂载至 `drawer_host.mjs`，分 3 个页签：**邮件箱**（列表/未读红点/一键领奖/满包提示，走 `bridge.sendMailAction`）、**活动日历**（走 `/api/liveops/public/feed`）、**排行榜**（等级/竞技场/公会，走 `/api/liveops/public/rankings`））。

---

## 5. 设计决策归属说明

### 用户已确认的核心决策
1. **架构路线（方案 A）**：独立 `server-go/internal/liveops/` 领域模块并挂载于 `dbsrv-go`（`:7515`），维持 5 容器拓扑并为 R3 独立部署保留接口接缝。
2. **攻城战结算口径**：不改造 C++ 攻城战场逻辑；由 GM 调用 `POST /v1/admin/liveops/settlements/guild_siege` 传入 `winner_guild_id`，向 `characters.guild_id = winner_guild_id` 的全体公会成员发放奖励邮件。
3. **非倍率类活动边界**：`double_exp` / `double_drop` 驱动 `TMSrv` 实时倍率；`login_bonus` / `boss_rush` / `siege_cup` 作为 R2 活动日历与运营排期展示项。
4. **账号级/全服邮件防刷**：`scope = 'account'` 每账号限领 1 次（DB 局部唯一索引保障）；`global` / `account` 补偿邮件默认带 `eligible_created_before = starts_at` 防止建小号刷补偿（支持 GM 显式传 `allow_new_characters: true` 开放新人欢迎邮件）。
5. **活跃赛季热切**：`PUT /v1/admin/seasons/active` 递增热更版本号，`TMSrv` 每 15 秒轮询时热更新内存 `SeasonConfig`，在线玩家在下次赛季积分/领奖时自动切换到新赛季。

### 设计者补充的工程定案（供审阅核对）
- **单道具邮件模型 + 满包预检**：每封邮件最多附带 1 项道具（`{exp, gold, item_id, item_qty}`），与 `0x410A` 定长结构严格对齐；`TMSrv` 领奖前统计背包空槽传给 Sidecar，空位不足时返回 `422` / `status=4 (InventoryFull)` 且不标记 `claimed_at`，彻底避免满包吞邮件。
- **`guild_relations` 兼容保护**：攻城结算仅在存在有效 `previous_owner_guild_id != winner_guild_id` 时写入 `guild_relations('siege_owner')`，归属权威记录留在 `liveops_settlements.summary_json`，不修改 `0002` 外键约束。
- **多活动倍率叠加策略**：重叠活跃活动取 `max` 后钳制到 `[1.0, 5.0]`；在 `TMSrv` 中 `g_LiveOpsExpMultiplier` 乘算在现有 `DOUBLEMODE` 之后、`g_LiveOpsDropMultiplier` 直接缩放最终 `droprate` 阈值。
- **排行榜与默认奖励梯队**：`level_ranking` 快照 `characters(level DESC, exp DESC)`、`royal_arena_season` 聚合赛季窗口内 `royal_arena_results` 胜场，支持 GM 请求体覆盖梯队奖励或回退内置默认奖励。

### 留给实施计划（Builder）裁决的工程细节
- `MSG_MailAction`（`0x410A`）精确字节对齐与 `static_assert` 校验测试。
- `/api/liveops/public/*` 每 IP 令牌桶具体限流阈值（允许高频只读轮询且防刷）。
- 邮件单次同步上限（建议最近 20 封有效邮件）与移动端抽屉暗金样式细节。

---

## 6. 退出门禁（Exit Gate）

1. **零重启热更验证**：在 `:9090` 运行态下，通过 `/v1/admin/liveops/configs/quests`、`/announcements`、`/events`、`/mail`、`/settlements/guild_siege` 以及 `/v1/admin/seasons/active` 写入并热更数据，验证 **0 次 `TMSrv` 重编或重启** 即可生效；重复领奖、同账号多角色领 `account` 邮件、以及重复结算 100% 幂等返回 `409` 且零双倍发放；满包领奖返回 `InventoryFull` 且邮件保留可再领。
2. **安全边界验证**：公网 `:9090` 访问 `/v1/admin/liveops/*` 与 `/internal/*` 返回 `403`；`/api/liveops/feed` `POST` 返回 `405`/`403`。
3. **全套自动化测试通过**：Go `go test -race -count=1 ./...`、C++ ASan+UBSan `openwyd_gameplay_tests`、Node 测试、Python WASM 工具测试、以及 `:9090` Playwright 实机验证（含邮件领取、公告跑马灯与活动/排行榜抽屉截图核验，`glErrorTotal === 0`、`consoleErrors === []`）。
