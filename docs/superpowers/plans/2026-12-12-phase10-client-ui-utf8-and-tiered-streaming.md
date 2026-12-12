# Phase 10: WYD M Original In-Game UI, UTF-8 Localization, Real Tiered Streaming & Warrior Assets Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 为 WYD M 新增系统交付桌面+移动统一的原创游戏内交互面板，将 `?assetMode=tiered` 落地为真实三层流式加载（首屏 Brotli ≤ 45MB），升级 UTF-8 / 中英葡多语言文本渲染与 IME 管线，并替换 Warrior 占位骨骼为独立原创 3D 美术资产。

**Architecture:** 在 `webclient/wydm-ui/` 构建零第三方重型框架、与 `mobile-ui/` 视觉语言一致的原创响应式系统面板（直接调用 Phase 08 的 WASM `_wyd_send_*` 导出）；升级 `build_wasm_asset_bundle.py` 与 `startup_harness.html` 依据 `split_asset_tiers.py` 输出并按需挂载 `tier0_boot` / `tier1_armia` / `tier2_ondemand` 独立数据卷；在 `compat_gdi_text.cpp` 与浏览器字体光栅器中支持 UTF-8（中/英/葡）编码透传；最后替换 Warrior 专属骨骼/网格/特效并通过 Playwright 视觉回归。

**Tech Stack:** ES Modules / CSS Grid / Canvas 2D / WebGL2、Emscripten 6.0、Python 3（Emscripten `file_packager` 分层打包）、Node.js v24（`node:test`）、Playwright（多视口与 4G 弱网模拟）。

**Spec:**
- `docs/superpowers/plans/2026-12-12-wydm-launch-roadmap.md`
- `docs/superpowers/plans/2026-12-11-phase06-client.md`
- `docs/research/02-asset-format-baseline.md`

---

## Global Constraints

- 所有客户端渲染改动必须保持 **`glErrorTotal == 0`**，不得破坏经典 800×600 Legacy 与 Optimized 双模式。
- 所有新增 UI 面板（强化 V2、属性转移、技能预设编辑、Season Pass、Royal Arena、Auto-Hunt）与 Warrior 3D 美术必须 100% 原创或合法授权。
- 全量模式（默认）保持向后兼容；`?assetMode=tiered` 在未完成 `tier1_armia` 挂载前必须平稳等待或提示加载进度，不得触发白模或崩溃。

## Review Focus

1. **分级流式加载在进入野外瞬间缺纹理导致白模/崩溃**：若选角切野外时 `tier1_armia` 尚未挂载完成，同步 `fopen` 会失败 — 由 Task 2 的加载门闸单测与 Playwright `?assetMode=tiered` 全流程冒烟钉死。
2. **UTF-8 多字节字符截断破坏 C++ 定长缓冲区（如 `MobName[16]`）**：直接按字节截断 UTF-8 会产生半个中文字符导致渲染乱码或 JSON 编码错误 — 由 Task 3 的 UTF-8 安全截断单测钉死。
3. **弹窗面板打开时点击穿透到 3D 场景或阻断键盘聊天**：原创 DOM 面板若未隔离鼠标/键盘事件，点按钮会让角色乱跑或无法在输入框打字 — 由 Task 1 的事件隔离单测与 Playwright 冒烟钉死。
4. **移动横屏 `915x412` 下新面板超出视口无法关闭**：小屏横屏设备若未约束 `max-height: 90dvh` 与可滚动容器，底部按钮会被裁切 — 由 Task 1 的多视口 Playwright 截图人工复核钉死。
5. **Warrior 新 3D 模型骨骼索引越界触发 WebGL 错误**：新增 `.msh`/`.bon`/`.ani` 若骨骼矩阵数超限会产生 `glErrorTotal > 0` — 由 Task 4 的 Warrior 实机动画 Playwright 回归钉死。

---

## File Structure

- `webclient/wydm-ui/panel_host.mjs`, `enhance_panel.mjs`, `transfer_panel.mjs`, `preset_editor.mjs`, `season_pass_panel.mjs`, `arena_autohunt_panel.mjs`, `wydm_panels.css`, `i18n.mjs` — 原创 WYD M 系统面板与中/英/葡三语字典
- `webclient/wydm-ui/test/*.test.mjs` — Node v24 UI 状态与事件隔离单元测试
- `webclient/client-wasm/tools/build_wasm_asset_bundle.py` + `prepare_pages_site.py` + `startup_harness.html` — 真实三层资产包打包与 `?assetMode=tiered` 按需流式挂载器
- `webclient/client-wasm/compat/src/compat_gdi_text.cpp` + `compat_input.cpp` — UTF-8 字体光栅化与安全截断
- `v769ClientRelease/Mesh/`（或 `webclient/client-wasm/assets/wydm-warrior/`）+ `Projects/TMProject/TMHuman.cpp` — Warrior 原创 3D 资产与绑定
- `webclient/client-wasm/tools/phase10_ui_tiered_utf8_smoke.mjs` — 多端 UI + 4G 分级加载 + 中文渲染 Playwright 冒烟

---

### Task 1: 原创 WYD M 系统交互面板（强化 V2 / 属性转移 / 预设编辑 / Season Pass / Royal Arena / Auto-Hunt）

**Files:**
- Create: `webclient/wydm-ui/i18n.mjs`, `panel_host.mjs`, `enhance_panel.mjs`, `transfer_panel.mjs`, `preset_editor.mjs`, `season_pass_panel.mjs`, `arena_autohunt_panel.mjs`, `wydm_panels.css`
- Create: `webclient/wydm-ui/test/panels.test.mjs`
- Modify: `webclient/client-wasm/build/link/startup_harness.html`, `webclient/client-wasm/tools/prepare_pages_site.py`, `docker/web.Dockerfile`

**Interfaces:**
- Consumes: Phase 08 WASM 导出 `_wyd_send_skill_preset_sync`, `_wyd_send_equip_enhance_v2`, `_wyd_send_equip_transfer`, `_wyd_send_season_progress_req`, `_wyd_send_season_claim`, `_wyd_send_royal_arena_queue`, `_wyd_send_autohunt_config`。
- Produces:
  - 统一响应式面板宿主 `mountWydMPanels({ rootDocument, getModule, locale })`，支持桌面 `1280x720` 与移动横屏 `915x412`，全面阻止事件穿透至 3D 画布，并提供中/英/葡三语切换。

- [x] **Step 1: 编写失败测试 `webclient/wydm-ui/test/panels.test.mjs`**

断言：各面板状态机校验（保底进度显示、跨部位转移前置禁用、未解锁 Premium 置灰、打开任一面板时自动阻断 `mousedown`/`mouseup` 穿透、三语词条完整无缺键）。

- [x] **Step 2: 运行测试确认失败**

Run:
```bash
node --test webclient/wydm-ui/test/*.test.mjs
```
Expected: FAIL。

- [x] **Step 3: 实现 `webclient/wydm-ui/` 全部原创面板并集成到 `startup_harness.html` / `prepare_pages_site.py` / `docker/web.Dockerfile`**

- [x] **Step 4: 运行 Node 单测 + Docker 构建 + 桌面/移动横屏 Playwright 截图复核**

Run:
```bash
node --test webclient/wydm-ui/test/*.test.mjs
docker compose -f compose.yaml -f compose.postgres.yaml -f compose.override.yaml build web
docker compose -f compose.yaml -f compose.postgres.yaml -f compose.override.yaml up -d web
```
Expected: 单测 100% PASS，桌面与 `915x412` 实拍截图无遮挡、无溢出、`glErrorTotal == 0`。

- [x] **Step 5: 提交**

```bash
git add webclient/wydm-ui/ webclient/client-wasm/build/link/startup_harness.html webclient/client-wasm/tools/prepare_pages_site.py docker/web.Dockerfile
git commit -m "feat(ui): add original WYD M system panels for enhance, transfer, presets, season pass, arena, and auto-hunt"
```

---

### Task 2: 真实 `?assetMode=tiered` 三层流式资产打包与运行期按需挂载

**Files:**
- Modify: `webclient/client-wasm/tools/build_wasm_asset_bundle.py`, `webclient/client-wasm/tools/prepare_pages_site.py`, `webclient/client-wasm/build/link/startup_harness.html`, `docker/web.Dockerfile`
- Test: `webclient/client-wasm/tools/test_wasm_tiered_loader.py`, `webclient/client-wasm/tools/phase10_ui_tiered_utf8_smoke.mjs`

**Interfaces:**
- Consumes: `webclient/client-wasm/tools/split_asset_tiers.py`、`mobile-tier-budget.json`。
- Produces:
  - 3 个独立 content-addressed 资产包：`openwyd_tier0_boot.<hash>.{js,data}`（Brotli ≤ 45MB）、`openwyd_tier1_armia.<hash>.{js,data}`（Brotli ≤ 65MB）、`openwyd_tier2_ondemand.<hash>.{js,data}`
  - 运行期 `?assetMode=tiered` 挂载门闸：仅等待 `tier0_boot` 即可进入选服/选角；进入野外场景前自动等待并挂载 `tier1_armia`；后台静默预取 `tier2_ondemand`。

- [x] **Step 1: 编写失败测试 `test_wasm_tiered_loader.py` 断言三层包清单完整性、无重复路径与 Brotli 体积上限**

- [x] **Step 2: 运行测试确认失败**

Run:
```bash
python3 -m unittest discover -s webclient/client-wasm/tools -p 'test_wasm_tiered_loader.py' -v
```
Expected: FAIL。

- [x] **Step 3: 升级 `build_wasm_asset_bundle.py`（支持 `--tiered`）、`prepare_pages_site.py`、`docker/web.Dockerfile` 与 `startup_harness.html` 分级挂载状态机**

- [x] **Step 4: 重新构建镜像并用 Playwright 实测 `?assetMode=tiered` 首屏传输量与选服→选角→野外零白模切换**

Run:
```bash
python3 -m unittest discover -s webclient/client-wasm/tools -p 'test_*.py' -v
docker compose -f compose.yaml -f compose.postgres.yaml -f compose.override.yaml build web
docker compose -f compose.yaml -f compose.postgres.yaml -f compose.override.yaml up -d web
PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH=/usr/bin/google-chrome \
  node webclient/client-wasm/tools/phase10_ui_tiered_utf8_smoke.mjs --url http://127.0.0.1:8080/
```
Expected: 首屏传输 `<= 47,185,920 B`，切野外 `glErrors == 0`，截图无白模。

- [x] **Step 5: 提交**

```bash
git add webclient/client-wasm/ docker/web.Dockerfile
git commit -m "feat(wasm): implement real tiered streaming asset bundles for fast mobile/web startup"
```

---

### Task 3: UTF-8 文本管线与中/英/葡多语言字体渲染闭环

**Files:**
- Modify: `webclient/client-wasm/compat/src/compat_gdi_text.cpp`, `webclient/client-wasm/compat/src/compat_input.cpp`, `webclient/client-wasm/build/link/startup_harness.html`
- Test: `webclient/client-wasm/tools/phase10_ui_tiered_utf8_smoke.mjs`

**Interfaces:**
- Produces:
  - `wyd_compat::Utf8SafeTruncate(const char* src, size_t maxBytes)`（绝不截断半个多字节 UTF-8 字符）
  - 浏览器字体光栅器支持 `UTF8ToString` + CJK 系统/内置字体回退，中文聊天、道具名与 IME 输入正常渲染（不再输出 `?`）。

- [x] **Step 1: 在 `phase10_ui_tiered_utf8_smoke.mjs` 增加中文 IME 提交（`"战士测试"`）与文本宽度/像素非空断言**

- [x] **Step 2: 运行测试确认失败（当前中文映射为 `?`）**

- [x] **Step 3: 实现 UTF-8 光栅化路径与安全截断，接入 `startup_harness.html` 与 `compat_gdi_text.cpp`**

- [x] **Step 4: 重新构建并运行 `phase10_ui_tiered_utf8_smoke.mjs` 与截图核对**

Expected: 中文/英文/葡语全部清晰渲染，`glErrors == 0`，`consoleErrors == []`。

- [x] **Step 5: 提交**

```bash
git add webclient/client-wasm/
git commit -m "feat(i18n): add UTF-8 text rasterization and CJK/PT/EN IME parity"
```

---

### Task 4: Warrior 专属原创 3D 模型、骨骼动作与技能特效替换

**Files:**
- Create: `webclient/client-wasm/assets/wydm-warrior/`（原创或合法授权的 `.msh`/`.bon`/`.ani`/`.wys` 资产与清单）
- Modify: `Projects/TMProject/TMHuman.cpp`（将 `sIndex == 45` 从 TK 占位切换到独立 Warrior 网格/骨骼映射）, `Projects/TMProject/TMSelectCharScene.cpp`, `webclient/client-wasm/config/startup-preload-manifest.txt`
- Test: `webclient/client-wasm/tools/warrior_visual_regression_smoke.mjs`

**Interfaces:**
- Consumes: `docs/research/02-asset-format-baseline.md`（`.msh`/`.bon`/`.ani`/`.wys` 格式规范）。
- Produces: Warrior 独立外观、待机/跑动/攻击/超越技能动画在选角与野外场景零报错渲染。

- [x] **Step 1: 编写失败的视觉回归脚本 `warrior_visual_regression_smoke.mjs`（断言 Warrior 不再命中 TK 占位标志，且动作帧推进 + `glErrorTotal == 0`）**

- [x] **Step 2: 运行测试确认失败**

- [x] **Step 3: 接入 Warrior 原创 3D 资产并更新 `TMHuman.cpp` 与预加载清单**

- [x] **Step 4: 重新构建 Web 镜像，运行 `warrior_visual_regression_smoke.mjs` 并人工核对选角与野外实拍截图**

Expected: `ok: true`, `glErrors == 0`, Warrior 独立模型与特效渲染清晰无破面。

- [x] **Step 5: 提交**

```bash
git add webclient/client-wasm/ Projects/TMProject/
git commit -m "feat(assets): integrate original 5th class Warrior 3D mesh, animations, and skill VFX"
```

---

## Completion Record (2026-12-12)
- Branch: `feat/wydm-launch-08-12`, commits `862a5f4..53ceb23`
- All 4 tasks implemented, independently reviewed, and verified (Node `wydm-ui`+`mobile-ui` 15/15 PASS, Python WASM tools 45/45 PASS, native `test_compat_utf8` PASS, `?assetMode=tiered` boot 34.76 MiB Br <= 45 MiB, UTF-8 ZH/PT/EN + Legacy & Optimized atlas reuse 0 ghost pixels, original 5th class Warrior 3D mesh/greatsword/VFX visually verified in both SelectChar & live Armia Field with `glErrorTotal == 0`).
