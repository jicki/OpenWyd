# Phase 06: Cross-Platform Client (WASM Parity, Desktop Host & Mobile UI) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 在路线 A（保留并演进 OpenWyd C++/WASM/WebGL2 渲染管线）前提下，将 17,237 行单文件兼容层按子系统解耦重构，补齐键盘/IME、WebAudio 与桌面端宿主分发，并交付原创移动端触屏 HUD/技能预设轮盘、分级资产加载预算及 Android/iOS/Windows/macOS 多端构建流水线。

**Architecture:** 客户端渲染核心继续忠实于 `Projects/TMProject/` 原版 C++ 管线与 WebGL2 桥接（严格保持 `glErrorTotal == 0`），通过三层扩展实现跨平台化：（1）将 `webclient/client-wasm/compat/src/win32_emscripten_stubs.cpp` 按职责拆分为 5 个独立编译单元并补齐输入/音频对等；（2）在 WASM Canvas 上层叠加原创、零外部重型框架的 `webclient/mobile-ui/` 触屏操控与 HUD 层，直连 Phase 04 的技能预设与第五职业交互；（3）在不破坏原全量包保真模式的前提下增加可选分级流式资产模式（`?assetMode=tiered`），并通过 `desktop/`（Electron）与 `mobile/`（Capacitor）打包覆盖 Windows / macOS / Linux / Android / iOS。

**Tech Stack:** C++ / Emscripten SDK（本地 `emsdk_bootstrap.sh` 或 Docker `web.Dockerfile`）、WebGL2 / WebAudio / Pointer Events、Node.js v24（内置 `node:test`）、Playwright（多视口与触屏回归）、Python 3（资产分级与构建脚本）、Electron（桌面宿主）、Capacitor（Android/iOS 壳）。

**Spec:**
- `docs/superpowers/specs/2026-12-11-openwyd-wydm-roadmap-spec.md`
- `docs/research/01-baseline-verification.md`（首屏 191.5 MB Brotli、Playwright `glErrorTotal=0` 基线）
- `docs/research/02-asset-format-baseline.md`（8,547 文件资产分类与格式规格）
- `docs/superpowers/plans/2026-12-11-phase04-gameplay.md`（第五职业、技能预设 `0x4101`、超越技能 `0x4102` 交互契约）

---

## Global Constraints

- 所有渲染与兼容层改动必须保持 **`glErrorTotal == 0`**，禁止用手工近似替换官方 3D 场景、资产坐标或原始渲染顺序；视觉改动必须输出 Playwright 截图人工复核。
- 原创移动端 UI（HUD、摇杆、技能轮盘、折叠菜单、图标）必须 100% 原创实现，不得直接拷贝或二次分发商业手游界面素材。
- 默认 Web 桌面保真路径（全量资源包 + Optimized/Legacy 双模式）必须保持向后兼容；移动端分级加载通过显式查询参数 `?assetMode=tiered` 启用。
- 桌面端宿主必须开启 `contextIsolation: true`、`nodeIntegration: false`、`sandbox: true`，仅通过白名单 `preload` API 暴露本地缓存与窗口桥接。
- 所有客户端增量构建必须能同时在本地（`emsdk`）与 Docker（`docker/web.Dockerfile`）两种路径通过。

## Review Focus

1. **拆分 `win32_emscripten_stubs.cpp` 引入静态全局变量重复定义或链接符号缺失**：原单文件内大量 `static` 状态在 D3D9/Sprite/Text/Input 间共享，拆文件时若未通过 `compat_internal.h` 统一归属会导致链接重复符号或状态分裂 — 由 Task 1 的增量编译契约测试 + 全量 WASM 链接 + `optimized_view_smoke.mjs` 钉死。
2. **浏览器 Autoplay 策略导致 WebAudio 初始化抛异常阻塞游戏循环**：无用户手势前调用 `AudioContext.resume()` 或播放 BGM/WAV 若未捕获异常会污染 `consoleErrors` — 由 Task 2 的无头浏览器零 `consoleErrors` 音频状态机测试钉死。
3. **多点触控摇杆与 3D 场景点击拾取事件冲突**：左手拖动虚拟摇杆同时右手点技能轮盘时，若未隔离 `pointerId` 与 `preventDefault()`，会误触发原版 `TMFieldScene` 鼠标寻路并卡死角色 — 由 Task 4 的多指针单测与 Playwright 触屏视口回归钉死。
4. **移动端分级加载缺失依赖文件导致场景白模/崩溃**：将 504 MB 包拆为 Tier 0/1/2 时，若遗漏 `AniSound4.txt`、`Mesh/BoneAni4.txt`、`Mesh/ValidIndex.bin` 或 `object.bin` 会导致启动崩溃或人物无动作 — 由 Task 5 的依赖闭环校验单测与分级启动冒烟钉死。
5. **弱网/切后台导致 WebSocket 静默断连与状态死锁**：移动端锁屏或切网络后 WS 断开若无指数退避重连与 UI 提示，玩家会停留在僵死画面 — 由 Task 6 的断网重连自动化测试钉死。

---

## File Structure

- `webclient/client-wasm/compat/src/compat_internal.h` — 兼容层跨子系统内部共享状态声明
- `webclient/client-wasm/compat/src/compat_d3d9_webgl2.cpp` — Direct3D 9 / D3DX / WebGL2 渲染桥接
- `webclient/client-wasm/compat/src/compat_input.cpp` — DirectInput8 / Win32 键盘鼠标与 IME 队列
- `webclient/client-wasm/compat/src/compat_audio.cpp` — DirectSound8 → WebAudio 桥接
- `webclient/client-wasm/compat/src/compat_network.cpp` — Winsock2 → WebSocket 桥接
- `webclient/client-wasm/compat/src/compat_gdi_text.cpp` — GDI 字体 / `TextOutA` / Tahoma 光栅化
- `webclient/client-wasm/tools/build_tmproject_wasm_objects.py` — 编译清单纳入拆分后的兼容层 `.cpp`
- `desktop/package.json`, `desktop/main.mjs`, `desktop/preload.mjs`, `desktop/cache_bridge.mjs`, `desktop/test/bridge.test.mjs` — Electron 跨平台桌面宿主
- `webclient/mobile-ui/index.mjs`, `joystick.mjs`, `skill_wheel.mjs`, `hud_layout.css`, `wasm_input_bridge.mjs` — 原创移动端触屏 UI 与交互桥接
- `webclient/mobile-ui/test/*.test.mjs` — Node 内置 `node:test` 触屏操控与状态单元测试
- `webclient/client-wasm/tools/split_asset_tiers.py` + `test_split_asset_tiers.py` — 资产分级打包与依赖闭环验证器
- `mobile/capacitor.config.json` + `mobile/scripts/sync_web_assets.mjs` — Android / iOS Capacitor 工程配置
- `webclient/client-wasm/tools/mobile_and_desktop_e2e_smoke.mjs` — 多端端到端与断线重连 Playwright 验收脚本

---

### Task 1: 按子系统拆分 `win32_emscripten_stubs.cpp`（零回归重构）

**Files:**
- Create: `webclient/client-wasm/compat/src/compat_internal.h`, `compat_audio.cpp`, `compat_input.cpp`, `compat_network.cpp`, `compat_gdi_text.cpp`, `compat_d3d9_webgl2.cpp`
- Modify: `webclient/client-wasm/compat/src/win32_emscripten_stubs.cpp`（瘦身为薄入口或移除并更新构建列表）, `webclient/client-wasm/tools/build_tmproject_wasm_objects.py`
- Test: `webclient/client-wasm/tools/test_wasm_incremental_build.py`, `webclient/client-wasm/tools/test_wasm_socket_bridge.py`

**Interfaces:**
- Consumes: 现有 `win32_emscripten_stubs.cpp`（17,237 行）与 `wyd_client_entry.cpp` 全部 `extern "C"` 导出符号。
- Produces: 5 个职责单一、单个不超过 6,000 行（D3D9 桥接可进一步按 shader/ffp 分文件）的兼容层编译单元，外部导出符号表 100% 等价。

- [x] **Step 1: 在 `test_wasm_incremental_build.py` 中新增失败测试断言拆分后的 5 个子系统源文件均纳入增量构建清单且单文件不重复导出符号**

- [x] **Step 2: 运行构建测试确认失败**

Run:
```bash
python3 -m unittest discover -s webclient/client-wasm/tools -p 'test_wasm_*.py' -v
```
Expected: FAIL（新增的子系统文件尚未创建）。

- [x] **Step 3: 逐子系统迁移代码（先 Audio → Input → Network → GDI/Text → D3D9/WebGL2）并更新 `build_tmproject_wasm_objects.py`**

通过 `compat_internal.h` 集中声明跨模块内部句柄，不改变任何渲染状态机行为。

- [x] **Step 4: 重新编译 WASM 并运行单测与双 Playwright 视觉冒烟确认零回归**

Run:
```bash
python3 -m unittest discover -s webclient/client-wasm/tools -p 'test_wasm_*.py' -v
docker compose build web && docker compose up -d web
PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH=/usr/bin/google-chrome \
  node webclient/client-wasm/tools/optimized_view_smoke.mjs http://127.0.0.1:8080/startup_harness.html
```
Expected: 全部 Python 单测 `PASS`；`optimized_view_smoke.mjs` 退出码 `0`、`glErrors: 0`、`consoleErrors: []`，截图视觉无退化。

- [x] **Step 5: 提交**

```bash
git add webclient/client-wasm/compat/src/ webclient/client-wasm/tools/
git commit -m "refactor(wasm): split win32_emscripten_stubs into modular subsystem units"
```

---

### Task 2: 键盘/IME、WebAudio 桥接与 `openwyd_lab` 场景对等补全

**Files:**
- Modify: `webclient/client-wasm/compat/src/compat_input.cpp`, `webclient/client-wasm/compat/src/compat_audio.cpp`, `webclient/client-wasm/build/link/startup_harness.html`
- Test: `webclient/client-wasm/tools/keyboard_audio_parity_smoke.mjs`

**Interfaces:**
- Consumes: Task 1 拆分后的 `compat_input.cpp` / `compat_audio.cpp`、`Projects/TMProject/EventTranslator.cpp`、`dsutil.cpp`。
- Produces:
  - 完整 DOM `keydown`/`keyup`/`compositionend` → Win32 `WM_KEYDOWN`/`WM_CHAR` + DirectInput8 256 键状态表映射（含快捷键 `1..0`、`Q/W/E/R/T`、`Enter` 聊天与中文/葡语 IME 提交）
  - `DummyDirectSoundBuffer` → WebAudio 解码播放与音量/静音/自动播放解锁桥接（手势前静默排队不抛异常）。

- [x] **Step 1: 编写失败的 Playwright 回归脚本 `webclient/client-wasm/tools/keyboard_audio_parity_smoke.mjs`**

断言：向登录/Field 画布派发键盘事件（如 `WASD`、`1`、`Enter`、IME `compositionend`）后 WASM 侧输入计数器递增；首次点击后音频上下文状态由 `suspended` 转为 `running` 或安全降级且 `consoleErrors == []`、`glErrorTotal == 0`。

- [x] **Step 2: 运行回归脚本确认失败**

Run:
```bash
PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH=/usr/bin/google-chrome \
  node webclient/client-wasm/tools/keyboard_audio_parity_smoke.mjs --url http://127.0.0.1:8080/
```
Expected: FAIL（键盘/IME 队列或 WebAudio 桥接未就绪）。

- [x] **Step 3: 实现 `compat_input.cpp` 键盘/IME 映射与 `compat_audio.cpp` WebAudio 桥接，并补齐 `openwyd_lab` 暴露的剩余视觉/特效缺口**

- [x] **Step 4: 重新构建并运行 `keyboard_audio_parity_smoke.mjs` 与 `tools/openwyd_lab` 测试**

Run:
```bash
docker compose build web && docker compose up -d web
PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH=/usr/bin/google-chrome \
  node webclient/client-wasm/tools/keyboard_audio_parity_smoke.mjs --url http://127.0.0.1:8080/
python3 -m unittest discover -s tools/openwyd_lab/tests -p 'test_*.py' -v
```
Expected: 全部 `PASS`，`glErrorTotal == 0`，`consoleErrors == []`。

- [x] **Step 5: 提交**

```bash
git add webclient/client-wasm/compat/src/compat_input.cpp webclient/client-wasm/compat/src/compat_audio.cpp webclient/client-wasm/build/link/startup_harness.html webclient/client-wasm/tools/keyboard_audio_parity_smoke.mjs
git commit -m "feat(wasm): complete keyboard/IME input and WebAudio DirectSound8 bridge"
```

---

### Task 3: 跨平台桌面端宿主封装（Electron — Windows / macOS / Linux）

**Files:**
- Create: `desktop/package.json`, `desktop/main.mjs`, `desktop/preload.mjs`, `desktop/cache_bridge.mjs`
- Test: `desktop/test/bridge.test.mjs`

**Interfaces:**
- Consumes: OpenWyd Web/WASM 构建产物与 Nginx/远端资源地址。
- Produces:
  - 安全沙箱化的 Electron 桌面壳（`contextIsolation: true`, `nodeIntegration: false`, `sandbox: true`）
  - `window.openwydDesktop` 桥接接口：`getCacheStats()`, `readAssetChunk(hash, offset, length)`, `writeAssetChunk(hash, offset, bytes)`, `setBackgroundThrottle(enabled)`（路径穿越防护：仅允许 16~64 位十六进制 `hash` 文件名）。

- [x] **Step 1: 编写失败测试 `desktop/test/bridge.test.mjs`**

使用 Node v24 内置 `node:test` 与 `node:assert/strict` 验证：
1. `cache_bridge.mjs` 分块读写 64KB 数据与校验 SHA-256 一致；
2. 传入非法路径穿越 hash（如 `../../etc/passwd`）直接抛出 `RangeError` 拒绝；
3. `BrowserWindow` 构造配置强制验证 `contextIsolation === true && nodeIntegration === false && sandbox === true`。

- [x] **Step 2: 运行测试确认失败**

Run:
```bash
node --test desktop/test/bridge.test.mjs
```
Expected: FAIL（模块不存在）。

- [x] **Step 3: 实现 `desktop/cache_bridge.mjs`、`preload.mjs`、`main.mjs` 与 `desktop/package.json`（含 `electron-builder` Win/Mac/Linux 目标配置）**

- [x] **Step 4: 运行测试确认通过**

Run:
```bash
node --test desktop/test/bridge.test.mjs
```
Expected: 全部测试 `PASS`。

- [x] **Step 5: 提交**

```bash
git add desktop/
git commit -m "feat(desktop): add sandboxed Electron host with native chunked asset cache bridge"
```

---

### Task 4: 原创移动端触屏 UI、虚拟摇杆与技能预设轮盘（`webclient/mobile-ui/`）

**Files:**
- Create: `webclient/mobile-ui/joystick.mjs`, `webclient/mobile-ui/skill_wheel.mjs`, `webclient/mobile-ui/wasm_input_bridge.mjs`, `webclient/mobile-ui/index.mjs`, `webclient/mobile-ui/hud_layout.css`
- Modify: `webclient/client-wasm/build/link/startup_harness.html`（仅在触屏设备或 `?touch=1` 时按需挂载）, `webclient/client-wasm/tools/prepare_pages_site.py`, `docker/web.Dockerfile`
- Test: `webclient/mobile-ui/test/joystick.test.mjs`, `webclient/mobile-ui/test/skill_wheel.test.mjs`

**Interfaces:**
- Consumes: Task 2 键盘/输入桥接、Phase 04 技能预设（3 套预设 `0..2`）与超越技能按钮事件。
- Produces:
  - `createJoystickController(options)`：按 `pointerId` 隔离多点触控，输出归一化方向向量 `(dx, dy)` 与死区滤波，防止摇杆拖动穿透到 3D 场景点击
  - `createSkillWheelController(options)`：支持 6 个主技能槽 + 1 个超越技能槽 + `Preset 1/2/3` 一键切换，支持目标锁定与药品快捷栏
  - 响应式 CSS（支持 `env(safe-area-inset-left/right/bottom)` 刘海屏避让与横屏布局）。

- [x] **Step 1: 编写失败测试 `joystick.test.mjs` 与 `skill_wheel.test.mjs`**

断言：
1. 死区（`< 0.15`）内摇杆输出 `(0, 0)`；超出半径钳位至单位圆 `hypot(dx, dy) <= 1.0`；第二根手指 `pointerId=2` 不干扰摇杆 `pointerId=1`；
2. 技能轮盘切换 `Preset 0 → 1 → 2` 正确触发 `onPresetSwitch(idx)` 回调并更新展示技能槽，冷却中按钮拒绝重复派发释放指令。

- [x] **Step 2: 运行测试确认失败**

Run:
```bash
node --test webclient/mobile-ui/test/*.test.mjs
```
Expected: FAIL（模块不存在）。

- [x] **Step 3: 实现原创触屏 HUD 模块并在 `startup_harness.html` 中按 `?touch=1` / 触屏能力条件挂载**

- [x] **Step 4: 运行 Node 单元测试 + Playwright 移动横屏视口（`915x412`）触屏视觉冒烟**

Run:
```bash
node --test webclient/mobile-ui/test/*.test.mjs
```
Expected: 全部测试 `PASS`。

- [x] **Step 5: 提交**

```bash
git add webclient/mobile-ui/ webclient/client-wasm/build/link/startup_harness.html
git commit -m "feat(client): add original mobile touch HUD, multi-touch joystick, and skill preset wheel"
```

---

### Task 5: 移动端分级资产预算与按需流式加载（`?assetMode=tiered`）

**Files:**
- Create: `webclient/client-wasm/tools/split_asset_tiers.py`, `webclient/client-wasm/config/mobile-tier-budget.json`
- Test: `webclient/client-wasm/tools/test_split_asset_tiers.py`

**Interfaces:**
- Consumes: `webclient/client-wasm/config/startup-preload-manifest.txt`、`v769ClientRelease/`、`docs/research/02-asset-format-baseline.md`。
- Produces:
  - `split_manifest_into_tiers(entries, budget_config) -> dict`：把全量清单切分为 `tier0_boot`（启动/UI/选服/选角/必需表 `AniSound4.txt`, `BoneAni4.txt`, `ValidIndex.bin`, `ItemList.bin`, `SkillData.bin`, `MountData.bin`, `object.bin`，Brotli 预算 `<= 45 MB`）、`tier1_armia`（新手主城地图与核心角色，预算 `<= 65 MB`）和 `tier2_ondemand`（其余区域/副本/音乐按区懒加载），并强校验任何必需核心表不得被误分到 `tier2`。

- [x] **Step 1: 编写失败测试 `webclient/client-wasm/tools/test_split_asset_tiers.py`**

断言：
1. 所有必需启动文件（`AniSound4.txt`、`object.bin`、`ItemList.bin`、`SkillData.bin`、`UI/SelServerScene2.bin`）必落入 `tier0_boot`；
2. 三个层级文件集合两两不相交且并集严格等于原清单（0 漏包、0 重复）；
3. 任一层级超出 `mobile-tier-budget.json` 上限时返回显式 `budget_exceeded` 告警。

- [x] **Step 2: 运行测试确认失败**

Run:
```bash
python3 -m unittest discover -s webclient/client-wasm/tools -p 'test_split_asset_tiers.py' -v
```
Expected: FAIL（模块不存在）。

- [x] **Step 3: 实现 `split_asset_tiers.py` 与 `mobile-tier-budget.json`**

- [x] **Step 4: 运行单元测试并在真实 `startup-preload-manifest.txt` 上试跑预算校验**

Run:
```bash
python3 -m unittest discover -s webclient/client-wasm/tools -p 'test_split_asset_tiers.py' -v
python3 webclient/client-wasm/tools/split_asset_tiers.py --manifest webclient/client-wasm/config/startup-preload-manifest.txt --budget webclient/client-wasm/config/mobile-tier-budget.json --dry-run
```
Expected: 全部单测 `PASS`，`dry-run` 输出三层文件数、字节数与预算通过状态。

- [x] **Step 5: 提交**

```bash
git add webclient/client-wasm/tools/split_asset_tiers.py webclient/client-wasm/tools/test_split_asset_tiers.py webclient/client-wasm/config/mobile-tier-budget.json
git commit -m "feat(client): add tiered mobile asset manifest splitter and budget verifier"
```

---

### Task 6: Android / iOS Capacitor 包装与多端端到端验收（含断线重连）

**Files:**
- Create: `mobile/package.json`, `mobile/capacitor.config.json`, `mobile/scripts/sync_web_assets.mjs`, `webclient/client-wasm/tools/mobile_and_desktop_e2e_smoke.mjs`
- Modify: `webclient/client-wasm/compat/src/compat_network.cpp`（增加 WebSocket 指数退避重连状态通知回调）
- Test: `webclient/client-wasm/tools/mobile_and_desktop_e2e_smoke.mjs`

**Interfaces:**
- Consumes: Task 1~5 全部客户端组件与运行中的 OpenWyd 全栈。
- Produces:
  - Capacitor Android/iOS 同步工程配置（`appId: "org.openwyd.client"`，横屏锁定，WebGL2 硬件加速开启）
  - 多端端到端 Playwright 冒烟脚本（验证桌面 `1280x720` 与移动横屏 `915x412?touch=1` 登录、触屏 HUD 渲染、技能预设切换、`wsproxy` 临时断开后的断线提示与自动恢复，全程 `glErrorTotal == 0`）。

- [x] **Step 1: 编写 `mobile/capacitor.config.json`、`sync_web_assets.mjs` 与失败的 E2E 冒烟脚本 `mobile_and_desktop_e2e_smoke.mjs`**

- [x] **Step 2: 运行 E2E 脚本确认在未接入断线重连提示前失败**

Run:
```bash
PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH=/usr/bin/google-chrome \
  node webclient/client-wasm/tools/mobile_and_desktop_e2e_smoke.mjs --url http://127.0.0.1:8080/
```
Expected: FAIL（重连状态回调尚未实现）。

- [x] **Step 3: 实现 `compat_network.cpp` 指数退避重连通知与前端状态横幅**

- [x] **Step 4: 重新构建并运行全套客户端单测与多端 E2E 冒烟**

Run:
```bash
node --test desktop/test/bridge.test.mjs webclient/mobile-ui/test/*.test.mjs
python3 -m unittest discover -s webclient/client-wasm/tools -p 'test_*.py' -v
docker compose build web && docker compose up -d web
PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH=/usr/bin/google-chrome \
  node webclient/client-wasm/tools/mobile_and_desktop_e2e_smoke.mjs --url http://127.0.0.1:8080/
```
Expected: 全部单测与多端 E2E `PASS`，`glErrorTotal == 0`，桌面与移动横屏截图视觉复核通过。

- [x] **Step 5: 提交**

```bash
git add mobile/ webclient/client-wasm/compat/src/compat_network.cpp webclient/client-wasm/tools/mobile_and_desktop_e2e_smoke.mjs
git commit -m "feat(client): add Capacitor mobile packaging, WS reconnect handling, and multi-platform E2E smoke"
```

---

## Execution & Verification Record (2026-12-11, Branch `feat/phase06-client`)

- **状态：** Phase 06 全部 6 个 Task、全分支独立审查修复（3 Critical + 8 Important）与 Docker / `docker-compose` 全栈服务实机校验已完成，所有 30 个计划步骤均已勾选 `[x]`。
- **关键实测与审查修复项：**
  1. `Projects/TMProject/CPSock.cpp` 与 `startup_harness.html`：将真实 Emscripten WebSocket `WydWasmOnOpen`/`WydWasmOnError`/`WydWasmOnClose` 接入 `wyd_network_notify_connected()`/`wyd_network_notify_disconnect()`，并在前端按指数退避 `backoffMs` 调度真实重连/恢复定时器。
  2. `desktop/preload.cjs`、`desktop/main.mjs`、`desktop/cache_bridge.mjs`：沙箱化 Electron 预加载改为 CommonJS `preload.cjs`，补齐 IPC 来源 origin/URL 协议白名单校验、`will-navigate`/`setWindowOpenHandler` 防护、原子 `O_CREAT|O_RDWR`（无 `O_TRUNC` 竞态）及单文件偏移上限防护。
  3. `webclient/client-wasm/tools/split_asset_tiers.py`：纳入全部 13 个必需启动目录/配置表（含 `Env/EnvTextureList3.bin`、`Effect/EffectTextureList.bin`、`Env/AttributeMap.dat`、`Sound/soundlist.txt`）及新手地形瓦片/特效纹理（`Env/tile*`、`Env/MTile*`、`Effect/*`），缺失任意必需表即显式返回 `ok: false`。
  4. `webclient/client-wasm/compat/src/compat_audio.cpp` 与 `compat_input.cpp`：为 WebAudio 上传/播放/音量全面补齐 `try/catch`、所有通道尊重 `state.muted`、清理切换 BGM 时的旧手势监听器；移除 IME 冗余假按键事件。
  5. `webclient/mobile-ui/{index.mjs,wasm_input_bridge.mjs,hud_layout.css}` 与 `startup_harness.html`：拦截移动 HUD 区域鼠标事件防止穿透至 3D 场景（`hudMouseLeak: 0`）、自动刷新冷却态、失焦释放 WASD 按键、修复右上角 `HP/MP/LOCK` 与 `Exibição ⚙` 重叠并提供 `unmount()`。
  6. `webclient/client-wasm/tools/link_tmproject_wasm_startup.py`：将 `compat_internal.h` 及 5 个拆分后的兼容层 `.cpp`/`.o` 纳入严格链接新鲜度契约哈希。
  7. `docker/server.Dockerfile`、`Servidor/CMakeLists.txt`、`docker/nginx.conf`（补齐 `mjs`/`png`/`svg`/`mp3` MIME）、`compose.postgres.yaml`（`tmsrv` 注入 `OPENWYD_SIDECAR_HOST=dbsrv:7515`）及 `mobile/scripts/sync_web_assets.mjs`（校验 `index.html` 拒绝裸 `build/link`）。
- **最终实测验证证据：**
  - Node 单元测试：`node --test desktop/test/bridge.test.mjs webclient/mobile-ui/test/*.test.mjs mobile/test/*.test.mjs` -> **8/8 PASS**。
  - Python 工具链与资产分级单测：`python3 -m unittest discover -s webclient/client-wasm/tools -p 'test_*.py' -v` -> **38/38 PASS**；`tools/openwyd_lab/tests` -> **2/2 PASS**。
  - 真实 8,516 文件资产分级预算：`split_asset_tiers.py --dry-run` -> `ok: true`（`tier0_boot` 587 文件 / 43.36 MiB ≤ 45 MiB，`tier1_armia` 2,856 文件 / 53.63 MiB ≤ 65 MiB，`tier2_ondemand` 5,073 文件 / 94.66 MiB，0 漏包 / 0 重复 / 13 项必需启动表全校验通过）。
  - Docker Compose 全栈运行：`postgres`、`dbsrv`（`dbsrv-go` `:7514/:7515` `{"status":"ok"}`）、`tmsrv`、`wsproxy`、`web` 全部 `healthy`/运行中。
  - Playwright 全量端到端与视觉验证：
    - `optimized_view_smoke.mjs`：`ok: true`, `webgl2: 1`, `glErrors: 0`, `consoleErrors: []`。
    - `keyboard_audio_parity_smoke.mjs`：`ok: true`, `keyDelta: 24`, `imeDelta: 1`, `audioState: 1`, `glErrors: 0`, `consoleErrors: []`。
    - `mobile_and_desktop_e2e_smoke.mjs`：`ok: true`（桌面 `1280x720` 无移动端 HUD 串入；移动横屏 `915x412?touch=1` 预设 `P1→P2→P3` 切换正常、`hudMouseLeak: 0`、断线指数退避 `500ms→1000ms` 与重连横幅显示/恢复正常，`glErrors: 0`, `consoleErrors: []`，实拍截图视觉复核零重叠）。
    - `playwright_live_login_smoke.mjs`（`ADMIN`/`admin` 真机登录）：`ok: true`, `gameState: 7 → 5`, `bytesSent: 120`, `bytesReceived: 2132`, `glErrorTotal: 0`, `consoleErrors: []`。
