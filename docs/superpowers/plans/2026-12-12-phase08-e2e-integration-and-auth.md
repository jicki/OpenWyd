# Phase 08: End-to-End Session Hydration, Real Auth, WSS Gateway & Client Wire Stack Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 打通 `TMSrv ↔ dbsrv-go ↔ PostgreSQL` 真实持久化会话绑定与回载，补齐真实账号注册/改密鉴权，将 `gateway-go` 与 Nginx HTTPS/WSS 接入 Docker Compose，并在 `Projects/TMProject/` 客户端实现 `0x4101..0x4106` 协议收发闭环。

**Architecture:** 在 `dbsrv-go` `:7515` 扩展会话解析接口（`GET /v1/sessions/resolve`）与独立用户认证接口（注册/改密/二级密码），在 `TMSrv/DataServerPackageHandler.cpp` 角色登录时通过异步任务绑定真实 `account_id`/`character_id` 并回载预设/保底/赛季状态（附带单调 `sessionGeneration` 防串槽）；新增 `compose.prod.yaml` 接入 `gateway-go` 替换裸 `wsproxy` 并启用 Nginx TLS/WSS；在 `Projects/TMProject/` 新增 `WydMProtocol.{h,cpp}` 对接 `0x4101..0x4106` 并与 `webclient/mobile-ui/` 实时联动。

**Tech Stack:** C++17 / CMake / CTest（ASan+UBSan）、Go 1.22（`dbsrv-go`, `gateway-go`, Argon2id）、PostgreSQL 16、Emscripten 6.0、Docker & `docker compose`、Nginx TLS/WSS、Playwright。

**Spec:**
- `docs/superpowers/plans/2026-12-12-wydm-launch-roadmap.md`
- `docs/superpowers/plans/2026-12-11-phase05-server.md`
- `docs/superpowers/plans/2026-12-11-phase04-gameplay.md`

---

## Global Constraints

- 保持 `Servidor/Source/Compat/layout_asserts.cpp` 全部 9 项 `static_assert` 零变更；`0x4101..0x4106` 封包体在服务端 `Basedef.h` 与客户端 `WydMProtocol.h` 字节布局严格 1:1 对齐（以 `static_assert(sizeof(...))` 双端锁定）。
- 异步侧车回载严禁阻塞 `TMSrv` 主循环，且回写内存前必须校验 `sessionGeneration` 与 `pUser[conn].Mode == USER_PLAY`。
- `compose.prod.yaml` 必须默认关闭 `OPENWYD_PUBLIC_DEMO=0`，禁止硬编码数据库/管理员密码，并仅对外暴露 `80`/`443`。
- 客户端修改必须通过 Emscripten 严格链接（`undefined_total = 0`）且所有 Playwright 冒烟 `glErrorTotal == 0`。

## Review Focus

1. **异步回载竞态导致旧会话覆盖新会话**：玩家 A 退登后玩家 B 立即复用同一 `conn`，慢返回的 HTTP 响应若不核对 `sessionGeneration`，会把 A 的预设/保底写入 B — 由 Task 1 的世代号过期拒绝单测钉死。
2. **注册/改密接口暴力破解与账号枚举**：未限流或返回差异化错误会导致撞库或枚举用户名 — 由 Task 2 的速率限制与 Argon2id 校验单测钉死。
3. **生产配置意外开启 Demo 自动建号或弱密码**：`dbsrv-go` 在生产模式下若接受默认弱口令或自动建号会导致严重安全事故 — 由 Task 2 与 Task 3 的配置安全测试钉死。
4. **客户端与服务端 `0x4101..0x4106` 结构体对齐不一致**：WASM（32 位指针/ILP32）与 Linux 服务端（LP64）若含 `long` 或隐式填充会导致封包错位 — 由 Task 4 的双端显式定长类型 + `static_assert(sizeof(...))` 钉死。
5. **WSS 反向代理断开或 Origin 伪造**：`gateway-go` 若未配置心跳/空闲超时与 Origin 校验会泄漏连接 — 由 Task 3 的网关集成测试钉死。

---

## File Structure

- `server-go/internal/dbsrv/sidecar_http.go` + `sidecar_http_test.go` — 新增 `GET /v1/sessions/resolve`（返回 `account_id`, `character_id`, `presets`, `pity_counter`, `season_progress`）与 `/v1/auth/register`、`/v1/auth/password`
- `server-go/internal/store/accounts.go` + `wydm_ext.go` — 新增按 `(account_name, slot)` 解析会话快照与最新保底计数查询
- `Servidor/Source/Code/WydM/SessionRegistry.{h,cpp}` + `SidecarClient.{h,cpp}` — 增加 `sessionGeneration`、异步回载 `ResolveSessionAsync` 与回载完成队列 `DrainCompletedHydrations()`
- `Servidor/Source/Code/TMSrv/DataServerPackageHandler.cpp` + `ProcessSecMinTimer.cpp` — 在 `_MSG_DBCNFCharacterLogin`（第 888 行）触发会话绑定与异步回载，主循环安全消费回载结果
- `docker/gateway-go.Dockerfile` + `compose.prod.yaml` + `docker/nginx.prod.conf` + `.env.example` — 生产级 Docker Compose（`gateway-go` + HTTPS/WSS + 非 Demo 强密钥校验）
- `Projects/TMProject/WydMProtocol.{h,cpp}` + `TMFieldScene.cpp` + `NewApp.cpp` + `webclient/client-wasm/compat/src/wyd_client_entry.cpp` — 客户端 `0x4101..0x4106` 封包编解码与 JS/WASM 桥接导出
- `Servidor/Tests/test_session_hydration.cpp`、`webclient/client-wasm/tools/e2e_phase08_protocol_smoke.mjs` — C++ / Go / Playwright 端到端测试

---

### Task 1: `dbsrv-go` 会话解析端点与 `TMSrv` 真实 DB ID 绑定/回载

**Files:**
- Modify: `server-go/internal/store/wydm_ext.go`, `server-go/internal/dbsrv/sidecar_http.go`, `server-go/internal/dbsrv/sidecar_http_test.go`
- Modify: `Servidor/Source/Code/WydM/SessionRegistry.{h,cpp}`, `Servidor/Source/Code/WydM/SidecarClient.{h,cpp}`, `Servidor/Source/Code/TMSrv/DataServerPackageHandler.cpp`, `Servidor/Source/Code/TMSrv/ProcessSecMinTimer.cpp`
- Test: `Servidor/Tests/test_session_hydration.cpp`, `server-go/internal/dbsrv/sidecar_http_test.go`

**Interfaces:**
- Produces:
  - Go Sidecar `GET /v1/sessions/resolve?account=<name>&slot=<0..3>&season_id=<id>` -> `200 { account_id, character_id, presets, pity_counter, season_progress }`
  - C++ `wydm::PlayerSessionRegistry::BeginPendingBind(int conn, std::string accountName, int slot) -> uint64_t generation`
  - C++ `wydm::PlayerSessionRegistry::ApplyHydratedSession(int conn, uint64_t generation, const HydratedSessionData& data) -> bool`（世代号不匹配直接丢弃返回 `false`）。

- [x] **Step 1: 在 `sidecar_http_test.go` 与 `Servidor/Tests/test_session_hydration.cpp` 编写失败测试**

覆盖：
1. Go：`GET /v1/sessions/resolve` 返回真实 `account_id`、`character_id`、已存技能预设、最新 `pity_counter` 与赛季进度；非法 slot 返回 `400`，不存在返回 `404`。
2. C++：正常世代号回载成功绑定 `AccountIdFor(conn)` / `CharacterIdFor(conn)` 并恢复预设与赛季位图；`ClearConn(conn)` 后延迟到达的旧世代回载被拒绝返回 `false` 且不污染新玩家。

- [x] **Step 2: 运行 Go 与 C++ 测试确认失败**

Run:
```bash
cd server-go && go test -race ./internal/dbsrv/... -run TestSidecarResolveSession -v
cmake --build build/linux-asan --target openwyd_gameplay_tests && ctest --test-dir build/linux-asan --output-on-failure
```
Expected: FAIL（路由与回载 API 尚未实现）。

- [x] **Step 3: 实现 `GET /v1/sessions/resolve`、C++ 世代号回载队列并在 `DataServerPackageHandler.cpp:888` 与 `ProcessSecMinTimer.cpp` 接入**

- [x] **Step 4: 运行 Go `-race` 与 C++ ASan+UBSan 全量测试确认通过**

Run:
```bash
cd server-go && go test -race -count=1 ./...
cmake --build build/linux-asan --parallel && ctest --test-dir build/linux-asan --output-on-failure
```
Expected: 100% PASS。

- [x] **Step 5: 提交**

```bash
git add server-go/ Servidor/Source/Code/WydM/ Servidor/Source/Code/TMSrv/DataServerPackageHandler.cpp Servidor/Source/Code/TMSrv/ProcessSecMinTimer.cpp Servidor/Tests/test_session_hydration.cpp
git commit -m "feat(server): hydrate real PostgreSQL session IDs and WYD M state on character login"
```

---

### Task 2: 真实账号注册、改密与二级密码服务（替换 Demo 自动建号）

**Files:**
- Create: `server-go/internal/dbsrv/auth_http.go`, `server-go/internal/dbsrv/auth_http_test.go`
- Modify: `server-go/internal/dbsrv/sidecar_http.go`, `server-go/cmd/dbsrv-go/main.go`, `server-go/internal/store/accounts.go`

**Interfaces:**
- Consumes: `server-go/internal/store` Argon2id 哈希工具（`HashPasswordArgon2id`、`VerifyPasswordArgon2id`）。
- Produces:
  - `POST /v1/auth/register`（校验账号名 `^[A-Za-z0-9_]{4,12}$`、密码复杂度 `>=8`、Argon2id 落库、IP 令牌桶限流，重名返回 `409`）
  - `POST /v1/auth/change-password`（验证旧密码后原子更新 Argon2id 哈希）
  - 启动安全检查：`OPENWYD_ENV=production` 时若 `OPENWYD_PUBLIC_DEMO=1` 或 `OPENWYD_PG_DSN` 含默认弱口令 `openwyd_dev`，进程拒绝启动并返回非零退出码。

- [x] **Step 1: 编写失败测试 `server-go/internal/dbsrv/auth_http_test.go`**

断言注册成功（201）、重复账号拒绝（409）、非法用户名/弱密码拒绝（400）、修改密码后旧密码失效新密码可登、触发限流返回 `429`、生产模式弱配置校验必败。

- [x] **Step 2: 运行测试确认失败**

Run:
```bash
cd server-go && go test -race ./internal/dbsrv/... -run TestAuthHTTP -v
```
Expected: FAIL。

- [x] **Step 3: 实现 `auth_http.go`、store 创建/改密方法及 `dbsrv-go` 生产启动安全守卫**

- [x] **Step 4: 运行 Go 全量测试确认通过**

Run:
```bash
cd server-go && go test -race -count=1 ./...
```
Expected: PASS。

- [x] **Step 5: 提交**

```bash
git add server-go/
git commit -m "feat(auth): add Argon2id registration, password change API, and production config guard"
```

---

### Task 3: Docker Compose 接入 `gateway-go` 与 Nginx HTTPS/WSS 生产配置

**Files:**
- Create: `docker/gateway-go.Dockerfile`, `docker/nginx.prod.conf`, `compose.prod.yaml`, `.env.example`, `tools/deploy/test_compose_prod.py`
- Modify: `server-go/internal/gateway/inspector.go`（将 `0x4101..0x4106` 归入 `RouteWorld`/`RouteEconomy` 便于审计统计）

**Interfaces:**
- Consumes: `server-go/cmd/gateway-go/main.go`（监听 `:8282`、转发 `tmsrv:8281`、默认 `OPENWYD_GATEWAY_ALLOW_CLIENT_TARGET=false`）。
- Produces:
  - `compose.prod.yaml`：用 `gateway-go` 替换 `wsproxy`，启用 Nginx `443` TLS/WSS 与 `/api/auth/` 反向代理，配置日志轮转与容器内存/CPU 限额，强制 `OPENWYD_PUBLIC_DEMO=0`、`OPENWYD_ENV=production`。

- [x] **Step 1: 编写失败测试 `tools/deploy/test_compose_prod.py`**

通过 `docker compose -f compose.yaml -f compose.postgres.yaml -f compose.prod.yaml config` 验证解析后的配置：
1. `gateway` 服务存在且 `OPENWYD_GATEWAY_ALLOW_CLIENT_TARGET=false`；
2. `dbsrv` 设 `OPENWYD_PUBLIC_DEMO=0` 且无明文默认密码；
3. `postgres`、`dbsrv`、`tmsrv` 不对外映射宿主端口，仅 `web` 暴露 `80`/`443`；
4. `docker/gateway-go.Dockerfile` 以非 root UID `10001` 运行。

- [x] **Step 2: 运行测试确认失败**

Run:
```bash
python3 -m unittest discover -s tools/deploy -p 'test_compose_prod.py' -v
```
Expected: FAIL。

- [x] **Step 3: 实现 `docker/gateway-go.Dockerfile`、`docker/nginx.prod.conf`、`compose.prod.yaml`、`.env.example` 与 `inspector.go` 路由分类**

- [x] **Step 4: 运行配置测试、Go 测试与 Docker 镜像构建验证**

Run:
```bash
python3 -m unittest discover -s tools/deploy -p 'test_compose_prod.py' -v
cd server-go && go test -race -count=1 ./...
docker build -f docker/gateway-go.Dockerfile -t openwyd-gateway-go:local .
```
Expected: 全部 PASS。

- [x] **Step 5: 提交**

```bash
git add docker/gateway-go.Dockerfile docker/nginx.prod.conf compose.prod.yaml .env.example server-go/internal/gateway/ tools/deploy/test_compose_prod.py
git commit -m "feat(deploy): wire gateway-go and Nginx HTTPS/WSS into production Docker Compose"
```

---

### Task 4: 客户端 `Projects/TMProject/` 实现 `0x4101..0x4106` 协议栈与全链路实机冒烟

**Files:**
- Create: `Projects/TMProject/WydMProtocol.h`, `Projects/TMProject/WydMProtocol.cpp`, `webclient/client-wasm/tools/e2e_phase08_protocol_smoke.mjs`
- Modify: `Projects/TMProject/TMProject.vcxproj`, `Projects/TMProject/TMFieldScene.cpp`, `webclient/client-wasm/compat/src/wyd_client_entry.cpp`, `webclient/client-wasm/tools/link_tmproject_wasm_startup.py`, `webclient/mobile-ui/wasm_input_bridge.mjs`

**Interfaces:**
- Consumes: `Servidor/Source/Code/Basedef.h` 中的 `MSG_SkillPresetSync (0x4101)`、`MSG_TranscendenceCast (0x4102)`、`MSG_EquipEnhanceV2 (0x4103)`、`MSG_EquipTransfer (0x4104)`、`MSG_SeasonProgress (0x4105)`、`MSG_SeasonClaim (0x4106)`。
- Produces:
  - 客户端 `static_assert` 字节长度完全一致的 `WydMProtocol.h`（全部使用 `int16_t`/`uint16_t`/`uint32_t`/`uint64_t` 定长字段，严禁 `long`）
  - WASM 导出函数：`_wyd_send_skill_preset_sync`、`_wyd_send_transcendence_cast`、`_wyd_send_equip_enhance_v2`、`_wyd_send_equip_transfer`、`_wyd_send_season_progress_req`、`_wyd_send_season_claim`、`_wyd_get_season_progress_json`
  - `webclient/mobile-ui/wasm_input_bridge.mjs` 切换预设时调用 `_wyd_send_skill_preset_sync(1, presetIdx, ...)` 发真包。

- [x] **Step 1: 编写失败的端到端 Playwright 冒烟脚本 `webclient/client-wasm/tools/e2e_phase08_protocol_smoke.mjs`**

断言：真机登录进入角色后，客户端调用 `_wyd_send_season_progress_req()` 收到服务端 `0x4105` 回包，发送 `0x4101` 预设切换后 `dbsrv-go` `:7515` PostgreSQL 表中出现真实持久化记录，重启 `tmsrv` 后重登仍可读回，全程 `glErrorTotal == 0`。

- [x] **Step 2: 运行测试确认失败**

Run:
```bash
PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH=/usr/bin/google-chrome \
  node webclient/client-wasm/tools/e2e_phase08_protocol_smoke.mjs --url http://127.0.0.1:8080/
```
Expected: FAIL（WASM 导出与协议收发未实现）。

- [x] **Step 3: 实现 `WydMProtocol.{h,cpp}`、接入 `TMFieldScene::OnPacketEvent`、`wyd_client_entry.cpp` 与 `wasm_input_bridge.mjs`**

- [x] **Step 4: 重新构建 Docker 全栈并运行端到端冒烟与全量单测**

Run:
```bash
docker compose -f compose.yaml -f compose.postgres.yaml -f compose.override.yaml build dbsrv tmsrv web
docker compose -f compose.yaml -f compose.postgres.yaml -f compose.override.yaml up -d
PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH=/usr/bin/google-chrome \
  node webclient/client-wasm/tools/e2e_phase08_protocol_smoke.mjs --url http://127.0.0.1:8080/
```
Expected: `ok: true`，PostgreSQL 实存验证通过，`glErrorTotal == 0`，`consoleErrors == []`。

- [x] **Step 5: 提交**

```bash
git add Projects/TMProject/ webclient/client-wasm/ webclient/mobile-ui/
git commit -m "feat(client): wire 0x4101-0x4106 WYD M wire protocol stack and end-to-end DB persistence smoke"
```

---

## Completion Record (2026-12-12)
- Branch: `feat/wydm-launch-08-12`, commits `dcbf283..49963bb`
- All 4 tasks implemented, independently reviewed, and verified (C++ ASan+UBSan 32/32, Go `-race` 9/9 packages, Python `test_compose_prod.py` 9/9, Node `mobile-ui` 5/5, Docker `openwyd-gateway-go:local` + `nginx -t`, live Playwright E2E `e2e_phase08_protocol_smoke.mjs` `ok: true`, `glErrorTotal == 0`).
