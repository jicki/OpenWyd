# WYD M Mobile UI, Progression & Long-Term Refactoring Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Deliver Approach A—an all-platform default WYD M mobile UI, real 360° touch+keyboard/mouse controls, and Go-owned server-authoritative main quest progression on top of the existing C++/WASM WebGL2 3D renderer—while closing live M0 defects and chartering the 5 subsequent long-term refactoring milestones (`R2–R6` / `L1–L5`).

**Architecture:** Keep C++/WASM WebGL2 3D world rendering, hide legacy 7.69 2D `SControl` chrome by default (`_wyd_set_ui_chrome_mode(1)`, preserving `?ui=classic` fallback), and decouple all new UI in `webclient/wydm-mobile/` behind a versioned `IGameBridge v1` JSON-snapshot + command-bus contract (`R1`). Own main quest definitions (`server-go/config/quests.json`) and idempotent progression/rewards in `dbsrv-go` (pre-aligned with `R2`), bridged to `TMSrv` via Sidecar HTTP and `_MSG_QuestProgress` (`0x4109`).

**Tech Stack:** C++17 (`TMSrv`, `TMProject` / Emscripten WASM WebGL2), Go 1.23+ (`dbsrv-go`, `gateway-go`, `pgx`), PostgreSQL 16 (migrations `0006`), vanilla ES Modules + CSS (`webclient/wydm-mobile/`), Docker Compose (`openwyd-wydm-9090`, `--pull never`), Node `node:test`, Python `unittest`, Playwright Chromium.

**Spec:** `docs/superpowers/specs/2026-12-13-wydm-mobile-ui-progression-and-longterm-design.md`

> **当前总进度（Updated 2026-12-14 — `main`）：**
> - **Part I（Phase M0–M4，含 `R1`）**：**DONE**（`4078d41..642fd3a`，见 `docs/research/12-launch-readiness-report.md` §11）
> - **Part II — `R2`（`L3`：Live-Ops Go 服务拆分与零重启热更）**：**DONE**（`00dbd0d..149477a`，详见 `docs/superpowers/plans/2026-12-13-r2-liveops-go-service-split-plan.md` 与 `docs/research/12-launch-readiness-report.md` §12）
> - **剩余未完成计划**：`R3`（`L1/L4`）、`R4`（`L2`）、`R5`（`L4`）、`R6`（`L5`）、商业化与运营活动深化（R2 非目标项）、R2 遗留 5 项 Minor 技术债、以及正式上线外部环境前置项（详见下文 **Part II & Part III**）。

## Global Constraints

- Docker and `docker compose` only (`openwyd-wydm-9090` on `0.0.0.0:9090`, `Makefile` targets with `--pull never`); no Kubernetes.
- Simplified Chinese (`zh-CN`) is the default locale across all clients and inputs, with `zh/en/pt` switching and full Chinese IME composition support.
- Preserve fixed-size 7.69 binary packet layouts (e.g., `MSG_CNFCharacterLogin` = 1,728 bytes); extend WYD M opcodes sequentially after `0x4108` (`_MSG_QuestProgress = 0x4109`).
- Preserve `?ui=classic` and an in-game settings toggle to restore 7.69 PC UI + existing `wydm-ui/` dock during `M2–M4`.
- No third-party or ripped commercial UI textures; all WYD M mobile UI uses original dark-gold vector styling.
- Verification gate before completion: C++ ASan+UBSan `openwyd_gameplay_tests`, Go `go test -race ./...`, Node unit tests, Python WASM tool tests, and Playwright Chromium (`/usr/bin/google-chrome`) across `1280×720`, `800×600`, and `915×412` with `glErrorTotal === 0` and `consoleErrors === []`.

## Review Focus

1. **Legacy DB rows with `class_master = 0` or zeroed `MobExtra` bytes:** Existing characters saved before M0 must fall back cleanly to `MORTAL (2)` on login without inflating `MaxHp`/`MaxMp` or breaking Mortal quests (pinned in Task 1).
2. **IME composition & pointer click-through:** Typing Chinese via IME (`compositionstart`/`isComposing`) in login, character creation, or chat must never trigger WASD/Tab/1–6 combat hotkeys or submit prematurely, and tapping HUD/drawer controls must never bleed clicks onto the 3D canvas (pinned in Tasks 4 & 5).
3. **Quest reward replay & unauthorized warp:** Duplicate `0x4109 ClaimReward` packets, claiming an incomplete quest, or requesting `QuestWarp` on a locked/non-warpable quest must be rejected idempotently by `dbsrv-go` with zero double-grants (pinned in Task 6).
4. **Argon2id-locked vs. unlocked accounts on login:** Accounts with a stored Argon2id `numeric_token_hash` must prompt the WYD M 6-digit PIN modal in SelectChar without weakening auth, while new/demo/empty-hash accounts bypass the PIN prompt (pinned in Task 5).
5. **Malformed WASM JSON snapshots & classic-mode toggling:** Missing WASM exports, invalid JSON strings, or live `?ui=classic` / settings toggling must degrade gracefully without throwing uncaught exceptions or leaving dual UIs overlapping (pinned in Tasks 3 & 8).

---

## Part I — Immediate Implementation Plan (Phases M0–M4, including R1)

### Task 1: Phase M0 — Underlying Bug Closure (`ClassMaster` Round-Trip, Warrior Skill Shop & Portrait Fix) — **[DONE `4078d41`]**

**Files:**
- Modify: `server-go/internal/protocol/db_packets.go` (encode/decode 8-byte `'W','Y','D','E'` tail block inside `Ext2[352:360]`)
- Modify: `server-go/internal/protocol/db_packets_test.go`
- Modify: `server-go/internal/dbsrv/handler.go:389-430` (populate `'W','Y','D','E'` block from `MobExtra[slot]` with `MORTAL = 2` fallback)
- Modify: `server-go/internal/store/accounts.go:690-730` (persist `class_master` column in `SaveAccountSnapshot`)
- Modify: `Servidor/Source/Code/TMSrv/DataServerPackageHandler.cpp:802-854` (parse `'W','Y','D','E'` from `m->Ext2.Dummy[118..125]` into `pMob[conn].Extra.ClassMaster/Citizen/MortalFace`, clamping invalid `0` to `MORTAL (2)`)
- Modify: `Projects/TMProject/TMFieldScene.cpp:13465-13471` (fix Warrior `m_pGridCharFace` `69636` blank portrait in classic HUD)
- Already modified in working tree (verify & include in M0 commit): `Projects/TMProject/RenderDevice.cpp`, `Projects/TMProject/SGrid.cpp`, `Projects/TMProject/TMFieldScene.cpp`, `Servidor/Source/Code/TMSrv/SendFunc.cpp`, `Servidor/Source/Code/WydM/ClassSystem.{h,cpp}`, `Servidor/Tests/test_phase09_warrior_content.cpp`, `webclient/wydm-ui/wydm_panels.css`

**Interfaces:**
- Consumes: `MSG_CNFCharacterLogin` (1,728 bytes, `Ext2.Dummy[126]` at offset `1368 + 234 = 1602`), `BASE_GetHpMp`, `ClassMaster` constants (`ARCH=1`, `MORTAL=2`, `CELESTIAL=3`, `CELESTIALCS=4`, `SCELESTIAL=5`).
- Produces: Backwards-compatible `Ext2.Dummy[118..125]` magic trailer `[ 'W', 'Y', 'D', 'E', classMaster, citizen, mortalFace, 0 ]` keeping packet size strictly `1728` bytes; `characters.class_master` kept in sync with `mob_extra[0:2]`.

- [x] **Step 1: Write failing Go protocol & handler tests**

In `server-go/internal/protocol/db_packets_test.go`, add `TestDBCNFCharacterLoginWydeTrailer` asserting:
- Encoding `DBCNFCharacterLoginPacket` with `SetExt2WydeExtra(classMaster=2, citizen=1, mortalFace=45)` keeps `len(raw) == 1728` and round-trips `(2, 1, 45, true)`.
- Decoding a legacy zeroed `Ext2` returns `(0, 0, 0, false)`.

In `server-go/internal/dbsrv/handler_test.go`, add `TestHandleDBCharacterLoginDefaultsZeroClassMasterToMortal` verifying that a character with zeroed `MobExtra` emits `ClassMaster == 2` (`MORTAL`) in the `'W','Y','D','E'` trailer (Review Focus #1).

- [x] **Step 2: Run Go tests to verify failure**

Run: `cd server-go && go test -race ./internal/protocol ./internal/dbsrv -run 'Wyde|DefaultsZeroClassMaster'`
Expected: FAIL with undefined helper `SetExt2WydeExtra`.

- [x] **Step 3: Implement Go trailer encode/decode, `dbsrv` fallback, and `store/accounts.go` `class_master` persistence**

- Add `SetExt2WydeExtra` / `ParseExt2WydeExtra` on `DBCNFCharacterLoginPacket` in `server-go/internal/protocol/db_packets.go`.
- Update `handleDBCharacterLogin` in `server-go/internal/dbsrv/handler.go` to read `ClassMaster` (`uint16` LE at `MobExtra[slot][0:2]`, falling back to `2` if `< 1 || > 5`), `Citizen`, and `MortalFace`, and write the trailer.
- Update `SaveAccountSnapshot` in `server-go/internal/store/accounts.go` to include `class_master` in the `INSERT ... ON CONFLICT DO UPDATE` column list.

- [x] **Step 4: Write failing C++ test & implement `TMSrv` trailer restore + Warrior portrait fix**

- In `Servidor/Tests/test_phase09_warrior_content.cpp`, add `TEST_CASE(ClassMasterFallbackPreventsLv0HpMpInflation)` verifying that parsing a zeroed/missing trailer clamps `ClassMaster` to `MORTAL (2)` so Lv0 Warrior `MaxHp` is `~95` (not `1775`) and Lv0 TK `MaxHp` is `~80` (not `1340`), while valid `ARCH (1)` / `CELESTIAL (3)` trailers are preserved (Review Focus #1).
- Update `Servidor/Source/Code/TMSrv/DataServerPackageHandler.cpp` around line 813 to parse `m->Ext2.Dummy[118..125]` and clamp `pMob[conn].Extra.ClassMaster` to `MORTAL` when out of `1..5`.
- Inspect why `m_pGridCharFace` (`69636`, `nTextureSetIndex = 541`) rendered blank for Warrior in `Projects/TMProject/TMFieldScene.cpp:13465-13471` (check `pMobData->Class == 4`, `m_pGridCharFace->IsVisible()`, and `UITextureSetList` index bounds for set `541`), and fix it so Warrior renders a valid portrait without clipping or blank alpha.

- [x] **Step 5: Run Go `-race` and C++ ASan+UBSan tests**

Run:
```bash
cd server-go && go test -race ./...
cmake -S Servidor -B Servidor/build-asan -DOPENWYD_SANITIZE=ON -DOPENWYD_BUILD_TESTS=ON && cmake --build Servidor/build-asan --target openwyd_gameplay_tests -j && ./Servidor/build-asan/openwyd_gameplay_tests
```
Expected: All Go tests PASS (`-race`) and all C++ `openwyd_gameplay_tests` PASS with 0 ASan/UBSan findings.

- [x] **Step 6: Commit Phase M0 closure**

```bash
git add Projects/TMProject/RenderDevice.cpp Projects/TMProject/SGrid.cpp Projects/TMProject/TMFieldScene.cpp \
  Servidor/Source/Code/TMSrv/DataServerPackageHandler.cpp Servidor/Source/Code/TMSrv/SendFunc.cpp \
  Servidor/Source/Code/WydM/ClassSystem.h Servidor/Source/Code/WydM/ClassSystem.cpp \
  Servidor/Tests/test_phase09_warrior_content.cpp webclient/wydm-ui/wydm_panels.css \
  server-go/internal/protocol/db_packets.go server-go/internal/protocol/db_packets_test.go \
  server-go/internal/dbsrv/handler.go server-go/internal/dbsrv/handler_test.go \
  server-go/internal/store/accounts.go
git commit -m "fix(m0): restore ClassMaster round-trip, Warrior skill shop, and HUD portrait"
```

---

### Task 2: Phase M1 (Part A) — C++/WASM Chrome Toggle, JSON State Snapshots & Real Mobile Action Exports — **[DONE `26eef7f`]**

**Files:**
- Modify: `Projects/TMProject/TMScene.h` (expose chrome-mode helper on `TMScene`)
- Modify: `Projects/TMProject/TMSelectServerScene.cpp`, `Projects/TMProject/TMSelectCharScene.cpp`, `Projects/TMProject/TMFieldScene.h`, `Projects/TMProject/TMFieldScene.cpp`
- Modify: `webclient/client-wasm/compat/src/wyd_client_entry.cpp`
- Modify: `webclient/client-wasm/tools/link_tmproject_wasm_startup.py` (register new `_wyd_*` symbols in `EXPORTED_FUNCTIONS`)
- Test: `webclient/client-wasm/tools/test_wasm_tools.py` (or existing Python tool test file)

**Interfaces:**
- Consumes: `TMScene::m_pControlContainer->m_bInvisibleUI`, `TMFieldScene::UseHPotion()`, `UseMPotion()`, `BASE_GetRoute`, `MSG_Action`, `0x4101..0x4108` senders, `g_pObjectManager`.
- Produces: 24 C ABI WASM exports (prefixed `_wyd_` in JS):
  - `_wyd_set_ui_chrome_mode(int mode)` (`1` = WYD M mobile hides 2D `SControl` chrome while keeping 3D world/nametags/damage floats/VFX; `0` = classic 7.69 UI) and `_wyd_get_ui_chrome_mode()`.
  - `_wyd_set_power_save_fps(int fps)` (`0` = default 60 FPS, `15` = 15 FPS power-save throttle).
  - `_wyd_bridge_get_state_json()` -> `const char*` (scene, connection, servers, char slots, player HP/MP/EXP/Lv/class/classMaster/pos/zone/gold/statPoints/skillPoints/buffs/autoHunt/autoMove/needsPinUnlock).
  - `_wyd_bridge_get_combat_json()` -> `const char*` (lockedTarget, nearbyEntities[<=24], activePreset, skillSlots[6], transcendence, hpPotionCount, mpPotionCount).
  - `_wyd_bridge_get_inventory_json()` -> `const char*` (equip[18], carry[60]).
  - `_wyd_bridge_get_skills_json()` -> `const char*` (classId, skillPoints, learnedMaskLo, learnedMaskHi, masteries[3], skills[]).
  - `_wyd_bridge_get_npc_dialog_json()` -> `const char*` (open, npcId, npcName, dialogText, shopType, items[]).
  - `_wyd_bridge_get_chat_json(unsigned int sinceSeq)` -> `const char*` (lastSeq, messages[]).
  - `_wyd_mobile_set_move_vector(float dx, float dy)` (camera-relative 360° ground movement via `MSG_Action`; `(0,0)` stops).
  - `_wyd_mobile_move_to(int x, int y)` and `_wyd_mobile_stop_auto_move()` (segmented `BASE_GetRoute` every 8–10 steps with 3-second stuck detection and ±45° micro-detour).
  - `_wyd_mobile_lock_target(int entityIdOrNearest, int cycleNext)`.
  - `_wyd_mobile_basic_attack()`, `_wyd_mobile_cast_skill(int slotIndex)`, `_wyd_mobile_cast_transcendence()`.
  - `_wyd_mobile_use_potion(int kind)` (`0=HP`, `1=MP`).
  - `_wyd_mobile_interact_npc(int npcId)`, `_wyd_mobile_shop_buy(int shopSlot)`, `_wyd_mobile_shop_close()`.
  - `_wyd_mobile_inventory_action(int action, int slot, int targetSlot)` (`0=equip/use`, `1=unequip`, `2=sell`, `3=drop`).
  - `_wyd_mobile_send_chat(int channel, const char* utf8Text)`.
  - `_wyd_mobile_login(const char* account, const char* password, int serverGroup, int serverIndex)`.
  - `_wyd_mobile_select_char(int slot)`, `_wyd_mobile_create_char(int slot, const char* utf8Name, int classId)`, `_wyd_mobile_submit_pin(const char* pin6)`.

- [x] **Step 1: Add Python link-tool export validation test**

Add `test_igamebridge_v1_exports_registered` in `webclient/client-wasm/tools/` asserting that `link_tmproject_wasm_startup.py` exports all 24 new `_wyd_set_ui_chrome_mode`, `_wyd_bridge_get_*_json`, and `_wyd_mobile_*` symbols.

- [x] **Step 2: Run Python tool tests to verify failure**

Run: `python3 -m unittest discover -s webclient/client-wasm/tools -p 'test_*.py' -v`
Expected: FAIL because the new `_wyd_*` symbols are not yet in `EXPORTED_FUNCTIONS`.

- [x] **Step 3: Implement `_wyd_set_ui_chrome_mode` across scenes and real mobile movement/combat in `TMFieldScene`**

- Maintain `g_wyd_ui_chrome_mode` (synced on every scene switch in `TMSelectServerScene`, `TMSelectCharScene`, `TMFieldScene`). When `mode == 1`, set `m_pControlContainer->m_bInvisibleUI = 1` for 2D chrome while preserving 3D world rendering, overhead nameplates, damage floats, and selection rings; when `mode == 0`, restore `m_bInvisibleUI = 0`.
- In `TMFieldScene.{h,cpp}`: implement `SetMobileMoveVector(float dx, float dy)` (camera-yaw-relative 360° ground step dispatching `MSG_Action`), `StartMobileAutoMove(int x, int y)` / `StopMobileAutoMove()` (re-segmenting `BASE_GetRoute` every 8–10 steps with 3,000 ms stuck detector + ±45° micro-detour), `MobileLockTarget`, `MobileBasicAttack`, `MobileCastSkill`, `MobileInteractNpc`, `MobileShopBuy`, `MobileInventoryAction`, and `MobileSendChat`.

- [x] **Step 4: Implement JSON snapshot builders & C ABI exports in `wyd_client_entry.cpp` and register in `link_tmproject_wasm_startup.py`**

Serialize snapshots into static buffers with UTF-8 JSON escaping (< 1 ms per call, zero heap leaks) and register all 24 exports in `link_tmproject_wasm_startup.py`.

- [x] **Step 5: Run Python tool tests**

Run: `python3 -m unittest discover -s webclient/client-wasm/tools -p 'test_*.py' -v`
Expected: All Python WASM tool tests PASS.

- [x] **Step 6: Commit Task 2**

```bash
git add Projects/TMProject/ webclient/client-wasm/compat/src/wyd_client_entry.cpp webclient/client-wasm/tools/
git commit -m "feat(m1): add IGameBridge v1 WASM snapshots, chrome toggle, and real mobile actions"
```

---

### Task 3: Phase M1 (Part B / R1) — Decoupled `IGameBridge v1` JS Contract, WASM Adapter & Mock Bridge — **[DONE `68de5a4`]**

**Files:**
- Create: `webclient/wydm-mobile/bridge/game_bridge.mjs`
- Create: `webclient/wydm-mobile/bridge/wasm_bridge_adapter.mjs`
- Create: `webclient/wydm-mobile/bridge/mock_bridge.mjs`
- Create: `webclient/wydm-mobile/test/bridge.test.mjs`

**Interfaces:**
- Consumes: Task 2 WASM `_wyd_bridge_get_*_json`, `_wyd_mobile_*`, `_wyd_set_ui_chrome_mode`, `_wyd_set_power_save_fps`, and existing `_wyd_send_*` exports.
- Produces:
  - `BRIDGE_VERSION = '1.0.0'`
  - `createWasmGameBridge({ getModule, pollHz = 12 })` returning `{ version, subscribe(fn), getSnapshot(), setUiChromeMode(mode), setPowerSaveFps(fps), setMoveVector(dx, dy), moveTo(x, y), stopAutoMove(), lockTarget(id, cycleNext), basicAttack(), castSkill(slot), castTranscendence(), usePotion(kind), interactNpc(npcId), shopBuy(slot), shopClose(), inventoryAction(action, slot, targetSlot), sendChat(channel, text), login(creds), selectChar(slot), createChar(slot, name, classId), submitPin(pin6), sendQuestAction(action, questId, param), dispose() }`.
  - `createMockGameBridge(initialState)` implementing the exact same contract for isolated UI unit tests.

- [x] **Step 1: Write failing Node unit tests in `webclient/wydm-mobile/test/bridge.test.mjs`**

Cover:
- 12 Hz snapshot polling delivers normalized `state`, `combat`, `inventory`, `skills`, `npcDialog`, `chat`, and `quests` objects to subscribers.
- Graceful degradation when `getModule()` is `null`, exports are missing, or `_wyd_bridge_get_state_json` returns malformed JSON (Review Focus #5): returns safe default snapshot with `ready: false` and throws zero exceptions.
- Action dispatch marshals UTF-8 strings (`_malloc`/`stringToUTF8`/`_free`) and forwards exact arguments.
- `dispose()` clears timers cleanly.

- [x] **Step 2: Run Node test to verify failure**

Run: `node --test webclient/wydm-mobile/test/bridge.test.mjs`
Expected: FAIL with module not found.

- [x] **Step 3: Implement `game_bridge.mjs`, `wasm_bridge_adapter.mjs`, and `mock_bridge.mjs`**

Enforce the `R1` boundary: no file outside `webclient/wydm-mobile/bridge/` may reference `window.Module` or `_wyd_*` directly.

- [x] **Step 4: Run Node test to verify pass**

Run: `node --test webclient/wydm-mobile/test/bridge.test.mjs`
Expected: PASS.

- [x] **Step 5: Commit Task 3**

```bash
git add webclient/wydm-mobile/bridge/ webclient/wydm-mobile/test/bridge.test.mjs
git commit -m "feat(r1): implement versioned IGameBridge v1 contract, WASM adapter, and mock bridge"
```

---

### Task 4: Phase M2 (Part A) — Real 360° Joystick, Unified Keyboard/Mouse Mapper, Field HUD & Power-Save Overlay — **[DONE `287bb33`]**

**Files:**
- Create: `webclient/wydm-mobile/input/joystick_360.mjs`
- Create: `webclient/wydm-mobile/input/keyboard_mouse_mapper.mjs`
- Create: `webclient/wydm-mobile/scenes/field_hud.mjs`
- Create: `webclient/wydm-mobile/scenes/power_save_overlay.mjs`
- Create: `webclient/wydm-mobile/styles/wydm_mobile.css`
- Create: `webclient/wydm-mobile/test/input_and_hud.test.mjs`

**Interfaces:**
- Consumes: `IGameBridge v1` from Task 3.
- Produces:
  - `createJoystick360({ container, onVector })` emitting normalized `(dx, dy)` in `[-1, 1]` with `0.12` deadzone, multi-touch pointer ID tracking, and `(0, 0)` on `pointerup`/`pointercancel`.
  - `createKeyboardMouseMapper({ targetWindow, bridge })` mapping `WASD`/Arrows → `setMoveVector`, `Space` → `basicAttack`, `1..6` → `castSkill(0..5)`, `R`/`T` → `castTranscendence`, `Tab` → `lockTarget(0, 1)`, `Q`/`E` → `usePotion(0/1)`, `F` → `interactNpc(0)` — suppressed whenever an `<input>`/`<textarea>` is focused or `event.isComposing === true`.
  - `createFieldHud({ rootDocument, bridge, onOpenDrawer, onTogglePowerSave })` rendering top-left player card (portrait/Lv/CP/HP/MP/EXP/Buffs), left main-quest tracker card, bottom-left 360° joystick, bottom-center HP/MP quick potions + 2-line mini chat bar, bottom-right skill wheel (Preset 1|2|3, Auto, Lock, S1–S6, Transcendence, Basic Attack), and top-right minimap/coords/channel/menu button.
  - `createPowerSaveOverlay({ rootDocument, bridge })` throttling FPS to 15 via `bridge.setPowerSaveFps(15)`, displaying elapsed time, XP/gold delta, HP/MP bars, and slide-to-unlock.

- [x] **Step 1: Write failing tests in `webclient/wydm-mobile/test/input_and_hud.test.mjs`**

Assert:
- `createJoystick360` emits diagonal normalized vector `(~0.707, ~-0.707)` and resets to `(0, 0)` on release.
- `createKeyboardMouseMapper` dispatches `setMoveVector(1, 0)` on `KeyD` and `lockTarget(0, 1)` on `Tab`, and suppresses all hotkeys when an `<input>` is focused or `event.isComposing === true` (Review Focus #2).
- Pointer events on HUD controls call `stopPropagation()` so clicks never bleed to the 3D canvas (Review Focus #2).
- `createPowerSaveOverlay` calls `setPowerSaveFps(15)` on enter and `setPowerSaveFps(0)` on unlock.

- [x] **Step 2: Run Node test to verify failure**

Run: `node --test webclient/wydm-mobile/test/input_and_hud.test.mjs`
Expected: FAIL with module not found.

- [x] **Step 3: Implement joystick, keyboard/mouse mapper, field HUD, power-save overlay, and responsive dark-gold CSS**

Ensure `wydm_mobile.css` fits `1280×720`, `800×600`, and `915×412` with `env(safe-area-inset-*)` and zero overlaps.

- [x] **Step 4: Run Node tests to verify pass**

Run: `node --test webclient/wydm-mobile/test/*.test.mjs`
Expected: PASS.

- [x] **Step 5: Commit Task 4**

```bash
git add webclient/wydm-mobile/input/ webclient/wydm-mobile/scenes/field_hud.mjs webclient/wydm-mobile/scenes/power_save_overlay.mjs webclient/wydm-mobile/styles/wydm_mobile.css webclient/wydm-mobile/test/input_and_hud.test.mjs
git commit -m "feat(m2): add 360 joystick, unified key/mouse mapper, field HUD, and power-save overlay"
```

---

### Task 5: Phase M2 (Part B) — Mobile Login/Server-Select, 3D SelectChar/CreateChar (Tiered PIN Modal) & Default Mount — **[DONE `42eadb3`]**

**Files:**
- Create: `webclient/wydm-mobile/scenes/login_scene.mjs`
- Create: `webclient/wydm-mobile/scenes/select_char_scene.mjs`
- Create: `webclient/wydm-mobile/index.mjs`
- Create: `webclient/wydm-mobile/test/scenes.test.mjs`
- Modify: `webclient/client-wasm/build/link/startup_harness.html` (default `?ui=mobile` mounting `wydm-mobile/index.mjs`, `?ui=classic` fallback keeping `wydm-ui/` + `mobile-ui/`, `?debug=1` for harness controls)
- Modify: `webclient/client-wasm/tools/prepare_pages_site.py` (copy `wydm-mobile` into site output)
- Modify: `docker/web.Dockerfile` (`COPY webclient/wydm-mobile /src/webclient/wydm-mobile`)

**Interfaces:**
- Consumes: `IGameBridge v1` (Task 3), `createFieldHud`, `createPowerSaveOverlay` (Task 4), `validateRegisterInput` from `webclient/wydm-ui/auth_panel.mjs`.
- Produces:
  - `resolveUiMode(win)` returning `'classic'` only when `?ui=classic` or persisted `localStorage['openwyd.uiMode'] === 'classic'`, otherwise `'mobile'` (default on all devices).
  - `mountWydMMobileApp({ rootDocument, targetWindow, bridge })` coordinating Login → SelectChar/CreateChar (5 classes: TK/FM/BM/HT/WR with Chinese IME + random name generator + WYD M 6-digit PIN modal when `state.needsPinUnlock === true`) → Field HUD.

- [x] **Step 1: Write failing tests in `webclient/wydm-mobile/test/scenes.test.mjs`**

Assert:
- `resolveUiMode` defaults to `'mobile'` on desktop and mobile user agents, and returns `'classic'` for `?ui=classic`.
- SelectChar renders 4 character slots; when `state.needsPinUnlock === true` (Argon2id-locked account), shows the WYD M 6-digit PIN modal and submits `bridge.submitPin(pin6)`; when `needsPinUnlock === false` (new/demo/empty-hash account), enters directly with no PIN modal (Review Focus #4).
- CreateChar supports all 5 classes (`0..4`, including Warrior `战神 WR`), ignores `Enter` while `isComposing === true` (Review Focus #2), and calls `bridge.createChar(slot, name, classId)`.

- [x] **Step 2: Run Node test to verify failure**

Run: `node --test webclient/wydm-mobile/test/scenes.test.mjs`
Expected: FAIL with module not found.

- [x] **Step 3: Implement `login_scene.mjs`, `select_char_scene.mjs`, `index.mjs` and wire `startup_harness.html`, `prepare_pages_site.py`, and `docker/web.Dockerfile`**

Keep `?ui=classic` mounting existing `wydm-ui/panel_host.mjs` and `mobile-ui/index.mjs` intact so existing `panels.test.mjs` and classic E2E tests stay green.

- [x] **Step 4: Run all Node & Python tests**

Run:
```bash
node --test desktop/test/bridge.test.mjs webclient/mobile-ui/test/*.test.mjs webclient/wydm-ui/test/*.test.mjs webclient/wydm-mobile/test/*.test.mjs mobile/test/*.test.mjs
python3 -m unittest discover -s webclient/client-wasm/tools -p 'test_*.py' -v
```
Expected: All Node and Python tests PASS.

- [x] **Step 5: Commit Task 5**

```bash
git add webclient/wydm-mobile/ webclient/client-wasm/build/link/startup_harness.html webclient/client-wasm/tools/prepare_pages_site.py docker/web.Dockerfile
git commit -m "feat(m2): add WYD M mobile login, 5-class select/create scenes, and default mobile mount"
```

---

### Task 6: Phase M3 (Part A) — Go-Owned Quest Config (`quests.json`), Migration `0006`, Store & Sidecar HTTP API — **[DONE `70cb6c4`]**

**Files:**
- Create: `server-go/migrations/0006_mobile_quests_and_telemetry.up.sql`
- Create: `server-go/migrations/0006_mobile_quests_and_telemetry.down.sql`
- Create: `server-go/config/quests.json` (10-step Armia-to-midgame main quest chain `Q01`–`Q10`)
- Create: `server-go/internal/store/quests.go`
- Create: `server-go/internal/store/quests_test.go`
- Create: `server-go/internal/dbsrv/quests_http.go`
- Create: `server-go/internal/dbsrv/quests_http_test.go`
- Modify: `server-go/internal/dbsrv/sidecar_http.go` (mount `/internal/wydm/quest/*` routes)
- Modify: `server-go/internal/dbsrv/handler.go` (record server-authoritative funnel events in `client_funnel_events`)

**Interfaces:**
- Consumes: PostgreSQL `characters(id)` FK, `dbsrv` Sidecar HTTP router.
- Produces:
  - Migration `0006` creating `character_quest_progress(character_id, quest_id, status, progress_count, updated_at, claimed_at)` and `client_funnel_events(id, account_id, character_id, event_name, payload_json, created_at)`.
  - `QuestCatalog` loaded & validated from `server-go/config/quests.json` (`Q01..Q10` with `id`, `titleZh`, `objectiveType` [`talk_npc`|`kill_mob`|`learn_skill`|`enhance_item`|`enable_autohunt`|`reach_level`|`transfer_item`|`enter_activity`], `targetCount`, `targetX`, `targetY`, `warpAllowed`, `rewardExp`, `rewardGold`, `rewardItemId`, `rewardItemQty`, `nextQuestId`).
  - Sidecar HTTP endpoints:
    - `GET /internal/wydm/quest/{characterId}` -> active quest state + catalog metadata.
    - `POST /internal/wydm/quest/{characterId}/event` -> advances active quest on real `TMSrv` events (`npc_interact`, `mob_kill`, `skill_learn`, `item_enhance`, `autohunt_enable`, `level_up`, `item_transfer`).
    - `POST /internal/wydm/quest/{characterId}/claim` -> idempotently transitions `completed -> claimed` in a DB transaction, records `quest_claimed`, and returns atomic reward payload (`exp`, `gold`, `itemId`, `itemQty`, `nextQuest`).
    - `POST /internal/wydm/quest/{characterId}/warp` -> validates `warpAllowed` and active quest eligibility, returning target `(x, y)`.

- [x] **Step 1: Write failing Go unit & HTTP tests in `quests_test.go` and `quests_http_test.go`**

Cover:
- `LoadQuestCatalog` parses all 10 quests `Q01..Q10` and rejects malformed/duplicate IDs.
- Full progression `Q01 -> Q02 -> Q03` advances only on matching event types.
- Idempotency & anti-cheat (Review Focus #3): duplicate `POST /claim` returns `409 Conflict` with `already_claimed: true` and zero rewards; claiming an `in_progress` quest returns `400`; `POST /warp` on a non-warpable or locked quest returns `403`.

- [x] **Step 2: Run Go tests to verify failure**

Run: `cd server-go && go test -race ./internal/store ./internal/dbsrv -run 'Quest'`
Expected: FAIL with undefined types/handlers.

- [x] **Step 3: Create Migration `0006`, `quests.json`, `store/quests.go`, and `dbsrv/quests_http.go`**

Mount the four `/internal/wydm/quest/*` endpoints in `sidecar_http.go` and emit server-authoritative `client_funnel_events` on registration, login, char creation, enter-world, and quest claims (no unauthenticated public HTTP write endpoint).

- [x] **Step 4: Run Go `-race` test suite**

Run: `cd server-go && go test -race ./...`
Expected: PASS.

- [x] **Step 5: Commit Task 6**

```bash
git add server-go/migrations/0006_mobile_quests_and_telemetry.*.sql server-go/config/quests.json server-go/internal/store/quests*.go server-go/internal/dbsrv/quests_http*.go server-go/internal/dbsrv/sidecar_http.go server-go/internal/dbsrv/handler.go
git commit -m "feat(m3): add Go-owned quest catalog, migration 0006, and idempotent sidecar quest API"
```

---

### Task 7: Phase M3 (Part B) — `_MSG_QuestProgress` (`0x4109`) C++ Protocol, `TMSrv` Hooks & Auto-Quest Client Loop — **[DONE `ff0252b`]**

**Files:**
- Modify: `Servidor/Source/Code/Basedef.h` (define `_MSG_QuestProgress = 0x4109` and `MSG_QuestProgress` struct)
- Modify: `Servidor/Source/Code/WydM/SidecarClient.h`, `Servidor/Source/Code/WydM/SidecarClient.cpp`
- Modify: `Servidor/Source/Code/TMSrv/PacketHandler.cpp`, `Servidor/Source/Code/TMSrv/ProcessClientMessage.h`, `Servidor/Source/Code/TMSrv/Server.cpp`
- Modify: `Projects/TMProject/TMFieldScene.cpp`, `webclient/client-wasm/compat/src/wyd_client_entry.cpp`, `webclient/client-wasm/tools/link_tmproject_wasm_startup.py`
- Modify: `webclient/wydm-mobile/bridge/wasm_bridge_adapter.mjs`, `webclient/wydm-mobile/scenes/field_hud.mjs`
- Create: `Servidor/Tests/test_phase13_mobile_quests.cpp`

**Interfaces:**
- Consumes: Task 6 Sidecar `/internal/wydm/quest/*` endpoints, `IGameBridge v1` (`moveTo`, `interactNpc`, `sendQuestAction`), `0x4108` Auto-Hunt.
- Produces:
  - Fixed-layout `MSG_QuestProgress` (`0x4109`): `Header`, `uint8_t action` (`0=Sync`, `1=Accept`, `2=InteractNpc`, `3=ClaimReward`, `4=QuestWarp`), `uint8_t status` (`0=InProgress`, `1=Completed`, `2=Claimed`, `3=Error`), `uint16_t questId`, `uint16_t progress`, `uint16_t targetCount`, `uint16_t targetX`, `uint16_t targetY`, `uint8_t objectiveType`, `uint8_t warpAllowed`, `uint32_t rewardExp`, `uint32_t rewardGold`, `char titleUtf8[64]`.
  - WASM exports `_wyd_bridge_get_quests_json()` and `_wyd_mobile_quest_action(int action, int questId, int param)`.
  - Client auto-quest orchestrator in `field_hud.mjs`: clicking the quest tracker card executes `moveTo` + `interactNpc` (talk/shop), `moveTo` + `0x4108` Auto-Hunt (kill), `QuestWarp` (distant/cross-map `Q06–Q10`), or `ClaimReward` (when `status === 1`).

- [x] **Step 1: Write failing C++ tests in `Servidor/Tests/test_phase13_mobile_quests.cpp`**

Verify `MSG_QuestProgress` struct size/layout stability, `SidecarClient` quest event/claim/warp JSON round-trip using a fake `ISidecarTransport`, and zero reward application when Sidecar returns `409 Conflict`.

- [x] **Step 2: Run C++ ASan+UBSan tests to verify failure**

Run: `cmake --build Servidor/build-asan --target openwyd_gameplay_tests -j && ./Servidor/build-asan/openwyd_gameplay_tests`
Expected: FAIL with missing `_MSG_QuestProgress` / `SidecarClient` quest methods.

- [x] **Step 3: Implement `0x4109` in `Basedef.h`, `SidecarClient`, `TMSrv`, client packet handler, and `field_hud.mjs` auto-quest loop**

- Hook `TMSrv` real events (mob kill, NPC click, skill learn, enhance V2, AutoHunt enable, level-up, transfer) to report via `SidecarClient` and push updated `0x4109 Sync` to the client.
- On `ClaimReward`, apply returned `rewardExp`, `rewardGold`, and `rewardItemId/Qty` atomically to `pMob[conn]` and push updated score + next quest `0x4109`.
- On `QuestWarp`, teleport player via `DoTeleport(conn, targetX, targetY)` only after Sidecar authorizes coordinates.

- [x] **Step 4: Run C++ ASan+UBSan and Node tests**

Run:
```bash
cmake --build Servidor/build-asan --target openwyd_gameplay_tests -j && ./Servidor/build-asan/openwyd_gameplay_tests
node --test webclient/wydm-mobile/test/*.test.mjs
```
Expected: All C++ and Node tests PASS.

- [x] **Step 5: Commit Task 7**

```bash
git add Servidor/ Projects/TMProject/TMFieldScene.cpp webclient/client-wasm/ webclient/wydm-mobile/
git commit -m "feat(m3): wire 0x4109 quest protocol, TMSrv hooks, and auto-quest client loop"
```

---

### Task 8: Phase M4 — Unified Mobile Drawers, Settings Toggle, Live `:9090` Deploy & Playwright Viewport Verification — **[DONE `642fd3a`]**

**Files:**
- Create: `webclient/wydm-mobile/drawers/drawer_host.mjs`
- Create: `webclient/wydm-mobile/drawers/character_drawer.mjs`
- Create: `webclient/wydm-mobile/drawers/inventory_drawer.mjs`
- Create: `webclient/wydm-mobile/drawers/skills_drawer.mjs`
- Create: `webclient/wydm-mobile/drawers/npc_shop_drawer.mjs`
- Create: `webclient/wydm-mobile/drawers/settings_drawer.mjs`
- Create: `webclient/wydm-mobile/test/drawers.test.mjs`
- Create: `webclient/client-wasm/tools/wydm_mobile_e2e_smoke.mjs`
- Modify: `webclient/wydm-mobile/index.mjs` (wire drawer host + wrap existing `wydm-ui/` Enhance/Transfer/SeasonPass/ArenaAutoHunt/Auth logic inside unified dark-gold drawers)
- Modify: `docs/research/12-launch-readiness-report.md` (append §11 Official WYD M Gameplay Parity Matrix & live verification results)

**Interfaces:**
- Consumes: `IGameBridge v1` (Task 3), `webclient/wydm-ui/{enhance_panel,transfer_panel,preset_editor,season_pass_panel,arena_autohunt_panel,auth_panel}.mjs`.
- Produces: Unified mobile drawer shell (`角色/装备`, `背包`, `技能/预设`, `商店/对话`, `强化/转移`, `通行证/竞技场/挂机`, `系统设置` with Quality/DPR/Audio/Auto-Potion/Locale/Power-Save/Classic-UI toggle) + automated Playwright smoke `wydm_mobile_e2e_smoke.mjs`.

- [x] **Step 1: Write failing Node tests in `webclient/wydm-mobile/test/drawers.test.mjs`**

Assert:
- Opening any drawer closes the previous drawer (single active drawer) and isolates pointer/keyboard events from the canvas.
- Warrior skills drawer displays all 3 Chinese masteries (`狂战士 / 先锋卫 / 战神统帅`) and binds skills to presets 1–3.
- NPC shop drawer renders Warrior skill items `5460..5483` and triggers `bridge.shopBuy(slot)`.
- Settings drawer toggles `bridge.setUiChromeMode(0)` / `(1)` and persists `openwyd.uiMode` cleanly without leaving dual UIs active (Review Focus #5).

- [x] **Step 2: Run Node test to verify failure**

Run: `node --test webclient/wydm-mobile/test/drawers.test.mjs`
Expected: FAIL with module not found.

- [x] **Step 3: Implement all 6 drawer modules and integrate into `webclient/wydm-mobile/index.mjs`**

Reuse business logic/validators from `webclient/wydm-ui/` rather than duplicating enhance pity, transfer pairing, or season-pass tier math.

- [x] **Step 4: Build & deploy isolated `:9090` stack and run full verification gate**

Run:
```bash
node --test desktop/test/bridge.test.mjs webclient/mobile-ui/test/*.test.mjs webclient/wydm-ui/test/*.test.mjs webclient/wydm-mobile/test/*.test.mjs mobile/test/*.test.mjs
python3 -m unittest discover -s webclient/client-wasm/tools -p 'test_*.py' -v
cd server-go && go test -race ./...
cmake --build Servidor/build-asan --target openwyd_gameplay_tests -j && ./Servidor/build-asan/openwyd_gameplay_tests
make up
PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH=/usr/bin/google-chrome node webclient/client-wasm/tools/wydm_mobile_e2e_smoke.mjs --url http://10.24.96.74:9090/
```
Verify across `1280×720`, `800×600`, and `915×412`:
- Default URL loads WYD M mobile Login → SelectChar (5 classes, Warrior 3D greatsword) → Armia Field HUD (no legacy 7.69 chrome overlap).
- Lv0 Warrior & TK HP/MP are accurate (`MaxHp < 200`, no `1775`/`1340` inflation).
- 360° joystick & WASD move character position `(x, y)` on server; `Q01` quest card auto-navigates, interacts, and claims reward via `0x4109`.
- `?ui=classic` restores classic 7.69 UI + `wydm-ui/` dock cleanly.
- `glErrorTotal === 0` and `consoleErrors === []` with actual screenshots inspected.

- [x] **Step 5: Update `docs/research/12-launch-readiness-report.md` (§11 WYD M Parity Matrix) and commit Task 8**

```bash
git add webclient/wydm-mobile/ webclient/client-wasm/tools/wydm_mobile_e2e_smoke.mjs docs/research/12-launch-readiness-report.md
git commit -m "feat(m4): unify WYD M mobile drawers, verify live :9090 viewports, and update readiness report"
```

---

## Part II — Long-Term Operational Roadmap & Mandatory Refactoring Charter (`R2–R6` / `L1–L5`)

Each milestone below requires its own dedicated implementation plan once its entry gate is met. `R1` is completed in Part I (Tasks 2–3, `26eef7f..68de5a4`), and `R2` (`L3`) is completed in `docs/superpowers/plans/2026-12-13-r2-liveops-go-service-split-plan.md` (`00dbd0d..149477a`).

| Refactor | Long-Term Phase | Status | Entry Gate | Mandatory Architectural Boundary | Exit Gate (KPI / Verification) |
| --- | --- | --- | --- | --- | --- |
| **R2** | **L3** (Live-Ops Go Service Split) | **DONE** (`00dbd0d..149477a`) | Part I (`M0–M4`) live & stable on `:9090` | Move events, mail, global announcements, season config hot-reload, rankings, guild/siege settlement, and GM ops out of C++ `TMSrv` into `server-go/internal/liveops/` (mounted on `dbsrv-go` `:7515`); `TMSrv` remains strictly real-time combat, movement, and atomic inventory/stat mutation. | **Verified (`12-launch-readiness-report.md` §12):** Zero-restart `:9090` drill passed (0 restarts across all 5 containers); C++ 76/76 ASan+UBSan, Go 12/12 `-race`, Node 44/44 (`R1_ISOLATION_CLEAN`), Python 48/48, Playwright E2E all PASS (`glErrorTotal = 0`). |
| **R3** | **L1 / L4** (Multi-Server & Season PG Model + Economy Ledger + `cmd/liveops-go`) | **PENDING** | Before opening Server #2 or first timed Season Server | Parameterize `server_id` and `season_id` end-to-end (eliminating `server_id = 0` hardcode in `server-go/internal/store/accounts.go:698`); add append-only `economy_ledger`; build idempotent, rollback-safe season-merge CLI (name-collision suffix + rename card + mail consolidation); add daily Auto-Hunt drop/gold caps and multi-box decay; physically split `internal/liveops/` into standalone 6th container `cmd/liveops-go` (`:7516`) with dual Sidecar healthchecks; complete client pre-login funnel telemetry & observability dashboards. | Automated 2-server create → season settle → merge verification passes with 0 item/gold conservation drift; P99 latency ≤ 150 ms; full funnel + anomaly audit dashboards live. |
| **R4** | **L2** (Modern Asset Pipeline & Mobile Perf Governance) | **PENDING** | Before public mobile UA campaigns | Offline `.wyt` → KTX2/WebP transcoding + map-chunk on-demand streaming; Service Worker + IndexedDB versioned asset cache; configurable quality presets (Low/Med/High, DPR cap, distant-player/VFX culling) on top of M2's 15-FPS power-save mode. | `tier0_boot` ≤ 10 MiB Brotli (down from 34.97 MiB); warm start < 2 s; 2-hour mobile Auto-Hunt soak with 0 OOM and stable frame pacing. |
| **R5** | **L4** (Prod/Debug Shell Split & 3-Platform CDN Hot-Update) | **PENDING** | Before public Web/Electron/Capacitor store release | Split `startup_harness.html` into clean production `index.html` and developer `debug_harness.html`; retire legacy `webclient/mobile-ui/`; introduce SHA-256 versioned CDN hot-update manifest + rollback shared by Web, Electron, and Capacitor; add weak-network exponential-backoff reconnect state machine. | Single UI release propagates to Web/Electron/Capacitor with verified SHA-256 rollback; simulated offline/online reconnect resumes session & Auto-Hunt cleanly. |
| **R6** | **L5** (Native WebGL2/WebGPU Renderer Swap) | **PENDING** (Optional / Scale) | `R1` (`IGameBridge`) + `R4` (KTX2/WebP pipeline) frozen | Implement native WebGL2/WebGPU terrain, skeletal animation, VFX, and protocol client in `webclient/app/` behind `IGameBridge`; switchable via feature flag / URL parameter with **zero rewrites** in `webclient/wydm-mobile/`. | Client RAM < 250 MB; 60 FPS on mid-tier mobile; 100% of `wydm-mobile` unit & Playwright E2E tests pass identically on both WASM and native renderers. |

---

## Part III — Remaining Unfinished Plans & Backlog Checklist (2026-12-14)

Consolidated tracking list of all remaining unfinished work after completing Phases 01–12, Part I (`M0–M4` / `R1`), and `R2` (`L3`).

### A. Mandatory Long-Term Refactoring Milestones (`R3–R6` / `L1, L2, L4, L5`)

- [ ] **R3 (`L1 / L4`) — Multi-Server & Season PG Model, Economy Ledger & `cmd/liveops-go` Split**
  - [ ] Parameterize `server_id` and `season_id` end-to-end across `gateway-go`, `dbsrv-go`, `TMSrv`, and PostgreSQL (remove `server_id = 0` hardcode in `server-go/internal/store/accounts.go:698` and leverage R2's reserved `server_id` columns in `0007`).
  - [ ] Add immutable append-only `economy_ledger` table covering enhance, transfer, trade, NPC shop, quest/pass/mail claims, and aggregated Auto-Hunt drops, with automated conservation checks.
  - [ ] Build idempotent, rollback-safe season-merge CLI (`server-go/cmd/season-merge` or subcommand) handling character/guild name collisions (server suffix + rename card grant) and cross-server mail consolidation.
  - [ ] Add daily Auto-Hunt drop/gold caps and same-IP/device multi-box yield decay in `TMSrv` and `gateway-go`.
  - [ ] Extract `server-go/internal/liveops/` from `dbsrv-go` (`:7515`) into standalone 6th Docker container `cmd/liveops-go` (`:7516`) with dual Sidecar routing and healthchecks when moving to multi-server topology.
  - [ ] Complete end-to-end client funnel telemetry (rate-limited pre-login load-time beacons complementing `0006` `client_funnel_events`) and operational monitoring dashboards (P99 ≤ 150 ms).
- [ ] **R4 (`L2`) — Modern Asset Pipeline & Mobile Performance Governance**
  - [ ] Build offline `.wyt` → KTX2/WebP transcoding pipeline and on-demand map-chunk streaming (`tier0_boot` ≤ 10 MiB Brotli, down from 34.97 MiB).
  - [ ] Implement Service Worker + IndexedDB versioned asset cache manifest (warm start < 2 s).
  - [ ] Wire configurable quality presets (Low/Med/High, DPR cap, distant-player/VFX culling) in `RenderDevice` / WASM main loop and verify 2-hour mobile Auto-Hunt soak with 0 OOM.
- [ ] **R5 (`L4`) — Prod/Debug Shell Split & 3-Platform CDN Hot-Update**
  - [ ] Split `webclient/client-wasm/build/link/startup_harness.html` into clean production `index.html` and developer `debug_harness.html`, and retire legacy `webclient/mobile-ui/`.
  - [ ] Build SHA-256 versioned CDN hot-update manifest + rollback mechanism shared across Web, Electron (`desktop/`), and Capacitor (`mobile/`).
  - [ ] Implement weak-network exponential-backoff reconnect state machine restoring session & Auto-Hunt cleanly across scenes.
- [ ] **R6 (`L5`, Long-Term Optional) — Native WebGL2/WebGPU Renderer Swap**
  - [ ] Implement native WebGL2/WebGPU terrain, skeletal animation, VFX, and protocol client in `webclient/app/` strictly behind frozen `IGameBridge` (0 rewrites in `webclient/wydm-mobile/`, client RAM < 250 MB, 60 FPS mid-tier mobile).

### B. Live-Ops Automation & Commercialization (Deferred R2 Non-Goals)

- [ ] **Event State Machines:** Upgrade `login_bonus` (automated daily/cumulative login check-in state machine) and `boss_rush` / `siege_cup` (automated gameplay scheduling) beyond R2's calendar/display entries.
- [ ] **Automated Battlefield Settlement Reporting:** Wire C++ `TMSrv` live guild siege / world boss completion callbacks to automatically report settlement results into `liveops` (currently GM-triggered via `POST /v1/admin/liveops/settlements/guild_siege`).
- [ ] **Payment Gateway & Recharge Callbacks:** Integrate third-party commercial payment provider webhooks, idempotent order ledger, and mail-backed currency/bundle delivery.

### C. R2 Deferred Minor Technical Debt (Target: Clear Before or in R3 Task 1)

- [ ] **Mailbox Full Unread Count (`server-go/internal/store/liveops.go:885,911-913`):** Compute `unreadCount` over all eligible non-deleted mails rather than only the `LIMIT`-bounded page returned by `ListCharacterMails`.
- [ ] **Mail Scope Target Hygiene (`server-go/internal/store/liveops.go:750-759`):** Validate/reject or clear mismatched `TargetCharacterID` / `TargetAccountID` fields in `CreateLiveOpsMail` for non-matching scopes.
- [ ] **Per-Event Multiplier Sanitization (`server-go/internal/liveops/service.go:203-222`):** Normalize/clamp each active event's multiplier before applying `max` in `GetRuntimeConfig` so a non-finite (`+Inf`/`NaN`) payload cannot reset the aggregated multiplier to `1.0`.
- [ ] **PostgreSQL Concurrent Account Claim & Cutoff Tests (`server-go/internal/store/liveops_test.go:108-187`):** Upgrade `TestLiveOpsMailClaimInventoryFullAndAccountScopePG` to spawn concurrent goroutines racing on `ux_liveops_mail_receipts_account_claim`, and add a PG-level assertion that post-cutoff alts are excluded by `eligible_created_before`.
- [ ] **Live-Ops Unit/Race Coverage Gaps (`server-go/internal/liveops/service_test.go:620-842`):** Add direct unit tests for `ConfigCenter.LoadFromStore`, `ListMails` hiding post-cutoff mails for newly created alts, and concurrent `ClaimMail` goroutines under `go test -race`.

### D. External Production Launch Prerequisites (Non-Code, See `docs/research/12-launch-readiness-report.md` §8)

- [ ] Provision production domain & CA TLS certificates (`fullchain.pem`, `privkey.pem` via `OPENWYD_TLS_CERT_DIR`).
- [ ] Populate production `.env` secrets (`OPENWYD_PG_PASSWORD`, `OPENWYD_ADMIN_TOKEN`, `OPENWYD_GATEWAY_ALLOWED_ORIGINS`).
- [ ] Run signed desktop builds (`dist:win` / `dist:mac` / `dist:linux`) with Windows Authenticode & macOS Developer ID / Notarization credentials.
- [ ] Run signed mobile builds (Android Play Store AAB via release keystore; iOS IPA via Xcode + Apple Distribution + `WKAppBoundDomains`).
- [ ] *(Optional before large public realm launch)* Run 300-bot 30-minute extended soak (`go run ./cmd/loadgen --bots 300 --duration 30m`) on target staging/production hardware.
