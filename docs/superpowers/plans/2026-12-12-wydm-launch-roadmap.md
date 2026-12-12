# OpenWyd → WYD M 完整内容与正式上线测试实施总计划（Phase 08–12）

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to execute each independent sub-plan (Phase 08 → Phase 12) task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 在已完成基线（`main` @ `a3ecd58`：Phase 01–03 / 05 / 04 / 06 全绿，Phase 07 K8s 已移除）的基础上，分 5 个阶段（Phase 08–12）补齐从“核心规则与框架”到“WYD M 完整可玩内容 + 纯 Docker/`docker compose` 正式上线测试与发布”的全部缺口。

**Architecture:** 坚持路线 A（OpenWyd C++17 `tmsrv` + Go `dbsrv-go`/`gateway-go` + PostgreSQL 16 + WASM/WebGL2 跨端客户端）与 **纯 Docker / `docker compose`** 部署形态；先在 Phase 08 打通端到端持久化会话、真实账号鉴权、HTTPS/WSS 网关与客户端 `0x4101..0x4106` 线协议，再在 Phase 09 补齐全部 WYD M 游戏内容与数值配置表，随后按业务优先级推进 Phase 11（Docker 生产运维/备份/GM 后台，达成 **里程碑 1：封闭测试开服版**）、Phase 10（原创 WYD M 游戏内 UI、UTF-8 国际化、真实三层流式加载与 Warrior 专属 3D 美术）与 Phase 12（多机器人压测、经济安全渗透与多端出包，达成 **里程碑 2：公测/正式运营版**）。

**Tech Stack:** C++17 / CMake / Ninja / CTest（ASan+UBSan）、Go 1.22（`dbsrv-go` / `gateway-go` / `loadgen`，`go test -race`）、PostgreSQL 16、Emscripten 6.0 / WebGL2 / WebAudio、Node.js v24（`node:test` + Playwright）、Python 3、Docker & `docker compose`（Nginx TLS/WSS）、Electron、Capacitor。

**Spec:**
- `docs/superpowers/specs/2026-12-11-openwyd-wydm-roadmap-spec.md`
- `docs/research/03-wydm-compatibility-and-decision.md`（路线 A 已签字，Phase 07 已归档移除）
- 已完成前置计划：`2026-12-11-phase05-server.md`、`2026-12-11-phase04-gameplay.md`、`2026-12-11-phase06-client.md`

---

## Global Constraints

- **二进制与协议约束**：严格保留 `-finput-charset=UTF-8 -fexec-charset=WINDOWS-1252 -fsigned-char` 与 `Servidor/Source/Compat/layout_asserts.cpp` 全部 9 项 `static_assert`（`STRUCT_ITEM = 8 B`、`STRUCT_MOB = 1,040 B`、`STRUCT_ACCOUNTFILE = 8,792 B`）；所有 WYD M 扩展协议统一使用 `FLAG_NEW (0x4000)` 命名空间（`0x4101..0x41FF`）。
- **渲染与合规底线**：所有客户端改动必须通过 Emscripten 严格链接（`undefined_total = 0`）并保持 `glErrorTotal = 0`，视觉改动必须提供 Playwright 实拍截图复核；所有新增 UI/HUD 与 Warrior 独立美术资产须 100% 原创或合法授权。
- **纯 Docker / `docker compose` 部署边界**：不引入 Kubernetes、Helm、VictoriaMetrics 或 Grafana（Phase 07 保持归档状态）；生产配置一律通过 `compose.yaml` + `compose.postgres.yaml` + `compose.prod.yaml` 与 `.env` 注入。
- **生产安全底线**：正式环境必须关闭 `OPENWYD_PUBLIC_DEMO`，禁止明文默认密码（`openwyd_dev`、`admin`），强制 HTTPS/WSS 与内部端口隔离（`:5432`、`:7514`、`:7515`、`:8281` 仅限 Docker 内部网络）。
- **验证底线**：每阶段交付必须通过对应 C++/Go/Node/Python 单测与 Docker Compose 实机端到端回归，禁止未经实测宣称完成。

---

> **当前总进度（2026-12-13 — `feat/wydm-launch-08-12`）：**
> - **Phase 08（全链路会话回载 + 真实鉴权 + `gateway-go`/WSS + 客户端 `0x4101..0x4106`）**：**DONE**（`dcbf283..680d914`）
> - **Phase 09（Warrior 完整职业线 + 超越技能解锁实战 + 外置强化配置 + Nightmare/Kefra PG/Royal Arena + Season Pass 任务道具发奖 + Auto-Hunt）**：**DONE**（`680d914..8939670`）
> - **Phase 11（Docker Compose 生产运维 + PG 自动备份/演练 + 内网 Bearer Token GM/审计台）**：**DONE**（`8939670..862a5f4`） — **里程碑 1（封测开服版）达成**
> - **Phase 10（原创 WYD M 面板 + 真实 `?assetMode=tiered` 三层流式加载 + UTF-8 CJK/PT/EN + Warrior 原创 3D 美术与特效）**：**DONE**（`862a5f4..9c311d5`）
> - **Phase 12（100 并发加密帧压测 `loadgen` + 实机安全渗透回归 + 多端出包清单 + 上线验收报告）**：**DONE**（`9c311d5..3406dd7`） — **里程碑 2（正式运营版）达成**
> - **全量验收报告**：见 `docs/research/12-launch-readiness-report.md` 与 `docs/release/multiplatform-packaging-checklist.md`

## 一、现状 vs WYD M 完整形态核心缺口总览（基线 `main` @ `a3ecd58`）

| 序号 | 缺口类别 | 当前真实状态 | 归属阶段 |
| --- | --- | --- | --- |
| G1 | **持久化会话未绑定** | `TMSrv` 登录未调用 `PlayerSessionRegistry::BindSession`，运行期 DB ID 为 `0`，扩展状态未真正落 PG | **Phase 08** |
| G2 | **客户端未接 `0x4101..0x4106`** | `Projects/TMProject/` 仅保留 7.69 封包，无 Phase 04 扩展封包收发 | **Phase 08** |
| G3 | **公网鉴权与 TLS 缺失** | `compose` 仍走明文 `nginx→wsproxy→tmsrv` + `OPENWYD_PUBLIC_DEMO=1`，`gateway-go` 未接入 | **Phase 08** |
| G4 | **Warrior 内容与数据表不全** | 缺 Warrior 专属技能表/装备表与客户端第 5 职业建角槽 | **Phase 09** |
| G5 | **超越技能/副本/赛季未完全实机化** | 超越技能缺学习/AoE/Buff，Royal Arena/Nightmare 入场未接 `TMSrv`，Kefra 未落 PG，Season Pass 缺任务与道具奖励 | **Phase 09** |
| G6 | **手游核心便利系统缺失** | 缺服务端受控 Auto-Hunt（挂机/自动喝药）与坐骑养成完整校验 | **Phase 09** |
| G7 | **新系统游戏内 UI 缺失** | 缺强化 V2、属性转移、预设编辑、Season Pass、Royal Arena、Auto-Hunt 原创界面 | **Phase 10** |
| G8 | **200MB 单包首屏过重** | `split_asset_tiers.py` 仅做预算校验，运行时仍下载 528MB（~200MB Br）全量包 | **Phase 10** |
| G9 | **UTF-8 / 中文渲染缺失** | `TMFont2` 与 `startup_harness.html` 仅支持 CP-1252，中文 IME 进游戏变 `?` | **Phase 10** |
| G10 | **Warrior 专属 3D 美术缺失** | 当前共用 TK 骨骼与占位脸型 `45` | **Phase 10** |
| G11 | **Docker 备份与 GM 后台缺失** | 缺 PG 定时备份恢复演练、GM 封号/发奖/赛季切换与装备审计查询 | **Phase 11** |
| G12 | **并发压测与多端签名出包未跑** | 缺 100~300 并发机器人长稳压测与 Win/Mac/Android/iOS 目标平台出包验证 | **Phase 12** |

---

## 二、分阶段独立子计划索引与里程碑

| 阶段 | 独立 TDD 子计划文件 | 覆盖缺口 | 所属里程碑 | 核心交付 |
| --- | --- | --- | --- | --- |
| **Phase 08** | `docs/superpowers/plans/2026-12-12-phase08-e2e-integration-and-auth.md` | G1, G2, G3 | **里程碑 1（封测开服）** | 会话真落库回载、注册/改密鉴权、`gateway-go` + HTTPS/WSS、客户端 `0x4101..0x4106` 线协议 |
| **Phase 09** | `docs/superpowers/plans/2026-12-12-phase09-wydm-content-completion.md` | G4, G5, G6 | **里程碑 1（封测开服）** | Warrior 完整职业线、超越技能解锁与实战、可配置强化转移、Royal Arena/Nightmare/Kefra 实机化、Season Pass 任务与道具发奖、Auto-Hunt |
| **Phase 11** | `docs/superpowers/plans/2026-12-12-phase11-docker-ops-backup-and-gm.md` | G11 | **里程碑 1（封测开服）** | `compose.prod.yaml`、PG 自动备份/恢复演练脚本、内网 GM 与经济审计台、正式开服手册 |
| **Phase 10** | `docs/superpowers/plans/2026-12-12-phase10-client-ui-utf8-and-tiered-streaming.md` | G7, G8, G9, G10 | **里程碑 2（正式公测/GA）** | 原创 WYD M 桌面+移动面板、真实 `?assetMode=tiered` 流式三层包、UTF-8 中/英/葡渲染、Warrior 专属 3D 资产 |
| **Phase 12** | `docs/superpowers/plans/2026-12-12-phase12-loadtest-security-and-release.md` | G12 | **里程碑 2（正式公测/GA）** | `loadgen` 并发压测（100~300 机器人 30 分钟）、经济与安全渗透回归、Web/Electron/Android/iOS 多端出包 |

### 推荐实施顺序

```
Phase 08（全链路打通 + 安全网关）
   └──► Phase 09（WYD M 完整玩法内容）
           ├──► Phase 11（Docker 生产备份与 GM 台） ──► 【里程碑 1：可开放封闭测试（Beta）】
           └──► Phase 10（原创 UI + UTF-8 + 真分级加载 + Warrior 美术）
                   └──► Phase 12（并发压测 + 安全渗透 + 多端发布） ──► 【里程碑 2：可正式运营（GA）】
```

---

## Review Focus（总纲级五大高危失效模式）

1. **会话回载竞态导致扩展状态写错账号**：玩家快速切角或断线重连时，异步侧车回载若未校验会话世代号（`sessionGeneration`），可能把角色 A 的预设/保底写入角色 B — 由 Phase 08 Task 1 的世代号校验单测钉死。
2. **明文/弱口令与 Demo 自动建号泄漏至生产环境**：`compose.prod.yaml` 若默认继承 `OPENWYD_PUBLIC_DEMO=1` 或 `openwyd_dev`，公网开服即被刷号拖库 — 由 Phase 08 Task 2 与 Phase 11 Task 1 的启动强校验钉死。
3. **数值表改动破坏 7.69 二进制结构或引发道具复制**：扩充 `ItemList`/`SkillData` 或新增 Season Pass 道具发放若未校验 `MAX_ITEMLIST`、满包回滚与幂等键，会导致服务端崩溃或无限刷装 — 由 Phase 09 的 ASan 回归与原子事务单测钉死。
4. **真分级加载缺失依赖导致选角/野外白模或崩溃**：运行时仅挂载 `tier0_boot` 或异步切换 `tier1_armia` 时，任何同步 `fopen` 读取尚未就绪文件都会导致画面异常 — 由 Phase 10 Task 2 的真实分级启动 Playwright 冒烟（`glErrorTotal == 0`）钉死。
5. **高并发下 `tmsrv` 单线程阻塞或 `dbsrv-go` 连接池耗尽**：300 并发下若侧车 HTTP/DB 事务未限流或存在锁竞争，将引发全服卡顿或掉线风暴 — 由 Phase 12 Task 1 的 `loadgen` 真实压测门禁钉死。
