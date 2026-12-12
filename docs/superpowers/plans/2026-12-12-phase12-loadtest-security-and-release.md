# Phase 12: Multi-Bot Load Testing, Economic/Security Penetration & Multi-Platform Release Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 在正式对外开放测试与运营前，交付 7.69 + WYD M 协议多机器人并发压测工具、自动化经济与安全渗透回归套件，并完成 Web / Electron 桌面端 / Android / iOS 多端发布流水线验证与最终上线验收报告。

**Architecture:** 在 `server-go/cmd/loadgen/` 基于 Phase 05 的 `internal/protocol` 编解码器构建真实加密帧并发机器人压测器，直连 Docker Compose 栈执行 100~300 并发长稳压测并强校验 SLO 阈值；在 `tools/security/` 构建自动化经济防复制与权限绕过回归套件；在 `desktop/` 与 `mobile/` 固化多端出包清单与真机 WSS 联调验收清单，最终沉淀实测数据报告 `docs/research/12-launch-readiness-report.md`。

**Tech Stack:** Go 1.22（`loadgen` + `internal/protocol`）、C++17 ASan/UBSan、Node.js v24 + Playwright、Python 3、Docker & `docker compose`、Electron Builder、Capacitor。

**Spec:**
- `docs/superpowers/plans/2026-12-12-wydm-launch-roadmap.md`
- `docs/superpowers/plans/2026-12-12-phase08-e2e-integration-and-auth.md`
- `docs/superpowers/plans/2026-12-12-phase09-wydm-content-completion.md`

---

## Global Constraints

- 压测器必须发送真实 7.69 加密帧并校验服务端响应封包，禁止仅做 TCP 空连接假通过；任意 SLO 越限（错误率 > 0.5%、`p99` > 250ms、任何物品复制/ASan 崩溃）必须返回非零退出码。
- 所有上线验收结论必须附带真实压测 JSON、PostgreSQL 一致性核对 SQL 结果与多端实测截图，禁止估算填数。

## Review Focus

1. **高并发重放攻击导致装备复制或金币翻倍**：10 个并发连接同时发送相同 `idempotency_key` 执行属性转移/强化/领奖 — 由 Task 2 的并发竞争压测钉死。
2. **长稳运行下 `tmsrv` / `dbsrv-go` 内存或 Goroutine 泄漏**：持续压测 30 分钟内频繁登录/建角/切线/掉线，若未正确清理 `PlayerSessionRegistry` 或 socket，内存会线性暴涨 — 由 Task 1 的长稳资源采样断言钉死。
3. **移动端 WebView 下 WSS 证书与安全区/触屏回退**：Android/iOS 真机若出现混合内容拦截或软键盘弹起遮挡输入框将无法登录 — 由 Task 3 的真机清单与 Playwright 模拟验收钉死。
4. **越权伪造封包冲击服务端**：伪造超长包、截断包、非法 `Class=99`、未学习技能 `0x4101`、跨账号 `conn` 伪造 — 由 Task 2 的模糊/负向协议测试钉死。
5. **压测结束后数据库遗留测试脏账号污染生产库**：压测工具必须支持独立测试前缀与一键清理，并严禁指向 `OPENWYD_ENV=production` 的生产库 — 由 Task 1 的安全防护标志钉死。

---

## File Structure

- `server-go/cmd/loadgen/main.go` + `server-go/cmd/loadgen/loadgen_test.go` — 真实 7.69 + WYD M 协议多机器人并发压测器与 SLO 断言器
- `tools/security/test_economy_and_protocol_fuzz.py` — 并发防复制、越权、截断包、未学技能与路径穿越渗透回归套件
- `docs/release/multiplatform-packaging-checklist.md` — Web / Electron（Win/Mac/Linux）/ Capacitor（Android/iOS）构建签名与发布清单
- `docs/research/12-launch-readiness-report.md` — 最终上线压测容量、安全验收与 Go-Live 签字报告

---

### Task 1: 7.69 + WYD M 多机器人并发压测器（`server-go/cmd/loadgen`）

**Files:**
- Create: `server-go/cmd/loadgen/main.go`, `server-go/cmd/loadgen/loadgen_test.go`

**Interfaces:**
- Consumes: `server-go/internal/protocol`（`CPSock` 加密/解密与 7.69 封包编解码）、运行中的 Docker Compose 栈（`gateway-go` / `tmsrv` / `dbsrv-go` / `postgres`）。
- Produces:
  - `loadgen --target ws://127.0.0.1:8080/ws --bots 100 --duration 5m --max-p99-ms 250 --max-error-rate 0.005`（输出 JSON 指标：`p50`/`p95`/`p99`、吞吐、错误率、连接/登录/建角/移动/预设切换成功率；越限退出码非零）。

- [x] **Step 1: 编写失败测试 `server-go/cmd/loadgen/loadgen_test.go`**

覆盖：本地 mock 服务端验证真实加密帧往返统计；模拟高延迟/高错误率场景时 SLO 评估器必返非零错误。

- [x] **Step 2: 运行测试确认失败**

Run:
```bash
cd server-go && go test -race ./cmd/loadgen/... -v
```
Expected: FAIL。

- [x] **Step 3: 实现 `server-go/cmd/loadgen/main.go`**

- [x] **Step 4: 运行 Go 单测并对运行中的 Docker Compose 栈执行 100 并发机器人压测**

Run:
```bash
cd server-go && go test -race ./cmd/loadgen/... -v
cd server-go && go run ./cmd/loadgen --bots 100 --duration 3m --max-p99-ms 250 --max-error-rate 0.005
```
Expected: 单测与实机压测全部 PASS，`tmsrv`/`dbsrv-go` 0 崩溃、内存稳定。

- [x] **Step 5: 提交**

```bash
git add server-go/cmd/loadgen/
git commit -m "feat(loadtest): add 7.69 and WYD M protocol multi-bot load generator with SLO gates"
```

---

### Task 2: 经济防复制与协议安全渗透自动化回归套件

**Files:**
- Create: `tools/security/test_economy_and_protocol_fuzz.py`

**Interfaces:**
- Produces: 自动化验证套件，逐项攻击并断言系统拒绝：
  1. 10 并发相同 `idempotency_key` 调用 `:7515/v1/items/enhance-transfer`（严格仅 1 次 `201`，其余 9 次 `409`）；
  2. 重复领取同一 `(season_id, tier, track)`；
  3. 伪造 `MobClass=99`、未学技能 `0x4101`、非法 `seasonId` 路径注入、Electron `cache_bridge` 路径穿越；
  4. 无 Token / 错 Token 访问 `/v1/admin/*` 与公网 Nginx 访问 `/v1/admin/*` 均被拦截。

- [x] **Step 1: 编写渗透回归套件 `tools/security/test_economy_and_protocol_fuzz.py`**

- [x] **Step 2: 针对实机运行中的 Docker Compose 服务执行并修复任何暴露缺陷**

Run:
```bash
python3 -m unittest discover -s tools/security -p 'test_*.py' -v
```
Expected: 100% PASS，PostgreSQL 事后核对无重复道具/负金币/脏赛季记录。

- [x] **Step 3: 提交**

```bash
git add tools/security/test_economy_and_protocol_fuzz.py
git commit -m "test(security): add concurrent idempotency, protocol fuzz, and auth boundary regression suite"
```

---

### Task 3: 多端出包验证与最终上线验收报告（Go-Live Sign-Off）

**Files:**
- Create: `docs/release/multiplatform-packaging-checklist.md`, `docs/research/12-launch-readiness-report.md`

**Interfaces:**
- Produces:
  - Web（Docker Nginx HTTPS/WSS）、Desktop（Electron `dist:win`/`dist:mac`/`dist:linux`）、Mobile（Capacitor `cap:sync` + Android/iOS 签名构建）标准化发布清单；
  - 汇总实测数据的《WYD M 正式上线验收报告》（C++/Go/Node/Python 全量单测数、4 套 Playwright 实机冒烟、100~300 并发压测 `p50/p95/p99`、备份恢复耗时与安全回归结果）。

- [x] **Step 1: 执行全仓库全量测试与实机全栈冒烟，采集最新实测数据**

Run:
```bash
ctest --test-dir build/linux-asan --output-on-failure
cd server-go && go test -race -count=1 ./...
node --test desktop/test/bridge.test.mjs webclient/mobile-ui/test/*.test.mjs webclient/wydm-ui/test/*.test.mjs mobile/test/*.test.mjs
python3 -m unittest discover -s webclient/client-wasm/tools -p 'test_*.py'
python3 -m unittest discover -s tools/deploy -p 'test_*.py'
python3 -m unittest discover -s tools/security -p 'test_*.py'
```
Expected: 全部 100% PASS。

- [x] **Step 2: 编写 `docs/release/multiplatform-packaging-checklist.md` 与 `docs/research/12-launch-readiness-report.md`**

- [x] **Step 3: 提交**

```bash
git add docs/release/multiplatform-packaging-checklist.md docs/research/12-launch-readiness-report.md
git commit -m "docs(release): add multi-platform packaging checklist and launch readiness report"
```

---

## Completion Record (2026-12-13)
- Branch: `feat/wydm-launch-08-12`, commits `9c311d5..3406dd7`
- All 3 tasks implemented, independently reviewed, and verified (318/318 automated tests PASS, 6/6 live Playwright E2E/visual smokes PASS with `glErrorTotal == 0`, live 100-bot movement+WYD M load test `p99 = 4.786 ms` / 0 errors / 0 restarts, live 6/6 security penetration & 8/8 PostgreSQL integrity checks PASS, `docs/release/multiplatform-packaging-checklist.md` & `docs/research/12-launch-readiness-report.md` committed).
