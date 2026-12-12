# Phase 09: WYD M Complete Gameplay Content, Data Tables & Live Loop Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 将 Phase 04 规则引擎补全为玩家可完整游玩的 WYD M 游戏内容：第五职业 Warrior 完整技能/装备表与建角 UI、超越技能学习与实战效果、外置强化/转移配置表、Nightmare/Kefra/Royal Arena 实机全链路、Season Pass 任务总线与道具奖励、以及受控 Auto-Hunt 与坐骑养成闭环。

**Architecture:** 所有新职业技能、装备、强化曲线与赛季奖励均采用数据驱动配置表（CSV/JSON + 二进制校验工具），避免硬编码进遗留 C++；核心逻辑先在 `Servidor/Source/Code/WydM/` 以纯 C++17 TDD 落地，再通过最小侵入钩子接入 `TMSrv` NPC/计时器/战斗处理器与 PostgreSQL 持久化表（新增迁移 `0004_world_events_and_season_config.up.sql` 承载 `kefra_state`、`royal_arena_matches` 与 `season_configs`）。

**Tech Stack:** C++17 / CMake / CTest（ASan+UBSan）、Go 1.22 + PostgreSQL 16（版本化 SQL 迁移）、Python 3（`ItemList`/`SkillData` 校验与转换脚本）、Emscripten 6.0 / Playwright。

**Spec:**
- `docs/superpowers/plans/2026-12-12-wydm-launch-roadmap.md`
- `docs/superpowers/plans/2026-12-11-phase04-gameplay.md`
- `docs/research/02-asset-format-baseline.md`（`ItemList.bin` 客户端 164B vs 服务端 140B、`SkillData.bin` 104B 规格）

---

## Global Constraints

- 任何对 `ItemList.csv/bin` 或 `SkillData.csv/bin` 的扩充必须保持客户端 164B / 服务端 140B / 技能 104B 字节对齐且不覆盖 7.69 既有有效 ID（`MAX_ITEMLIST = 6500`、`MAX_SKILLINDEX = 248` 安全区间内分配）。
- 涉及道具发放（Season Pass、Royal Arena 结算、强化转移）必须执行背包空位校验、溢出保护与失败回滚。
- Auto-Hunt 必须在服务端校验攻击间隔、蓝红药冷却与技能合法性，严禁客户端任意改速率刷怪。

## Review Focus

1. **`ItemList.bin` 服务端/客户端结构长度不一致引发数据错位**：客户端 164B 与服务端 140B 若仅改一边，Warrior 新装备穿戴属性与模型索引会错乱 — 由 Task 1 的双端同步生成与字节校验单测钉死。
2. **Season Pass 满包领奖吞奖励或重复刷道具**：玩家背包满时点击领取里程碑道具若先置位图后放道具失败，奖励会永久丢失 — 由 Task 5 的满包原子回滚单测钉死。
3. **Kefra 重启丢状态导致全服反复刷 Boss / 丢 Buff**：`tmsrv` 重启后若不从 PG `kefra_state` 恢复击杀时间戳与重置周期，Boss 会立刻重生 — 由 Task 4 的 PG 重启恢复单测钉死。
4. **Royal Arena 掉线玩家卡死匹配队列或结算死锁**：匹配中/开战后断线玩家若未自动移除/判负，会导致本场永不结算 — 由 Task 4 的掉线边界单测钉死。
5. **Auto-Hunt 绕过冷却或死亡后继续挂机打怪**：死亡、眩晕或安全区状态下的自动攻击请求必须被服务端拦截 — 由 Task 6 的状态机安全单测钉死。

---

## File Structure

- `tools/data/build_wydm_tables.py` + `tools/data/test_build_wydm_tables.py` — 校验并生成同步的 Warrior `ItemList`（服务端 140B + 客户端 164B）与 `SkillData`（104B）条目
- `Servidor/Data/TMSrv/Config/wydm_enhance.json`、`wydm_seasons.json`、`wydm_royal_arena.json` — 外置数据驱动配置表
- `server-go/migrations/0004_world_events_and_season_config.{up,down}.sql` — 新增 `kefra_state`、`royal_arena_results`、`season_configs`
- `Servidor/Source/Code/WydM/AutoHunt.{h,cpp}`、`SeasonConfig.{h,cpp}`、`EnhanceConfig.{h,cpp}` — 新增纯 C++17 规则与配置加载器
- `Servidor/Source/Code/TMSrv/` — 最小侵入接入 Warrior 技能、超越技能学习 NPC、Nightmare 入场券、Royal Arena 报名/匹配/结算、Kefra PG 同步、Season Pass 任务总线与 Auto-Hunt
- `Projects/TMProject/TMSelectCharScene.cpp` + `ObjectManager.cpp` — 客户端第 5 职业 Warrior 建角入口与技能树显示
- `Servidor/Tests/test_phase09_*.cpp` — 全量 ASan+UBSan 单元测试

---

### Task 1: Warrior 完整数据表（24 基础技能 + `EF_CLASS=0x10` 装备）与客户端第 5 职业建角入口

**Files:**
- Create: `tools/data/build_wydm_tables.py`, `tools/data/test_build_wydm_tables.py`, `Servidor/Tests/test_phase09_warrior_content.cpp`
- Modify: `Servidor/Data/Common/ItemList.csv`, `Servidor/Data/TMSrv/ItemList.csv`, `Projects/TMProject/TMSelectCharScene.cpp`, `Projects/TMProject/ObjectManager.cpp`

**Interfaces:**
- Produces:
  - Warrior 专属装备组（新手/中期/毕业武器与防具，标记 `EF_CLASS=16 (0x10)`，不与 7.69 ID 冲突）
  - Warrior 24 个基础技能定义（`SkillData` 槽位 `96..119`，对应 `cls=4 * 24`）
  - 客户端 `TMSelectCharScene` / `TMWasmCreateCharScene` 第 5 职业建角选择（发送 `MSG_CreateCharacter.MobClass = 4`）。

- [x] **Step 1: 编写失败测试 `tools/data/test_build_wydm_tables.py` 与 `Servidor/Tests/test_phase09_warrior_content.cpp`**

验证生成的服务端/客户端 `ItemList` 字节宽度（140B / 164B）与 `EF_CLASS = 0x10` 位图、`SkillData` `96..119` 零 ID 冲突及 Warrior `BASE_CanEquip` 穿戴测试。

- [x] **Step 2: 运行测试确认失败**

Run:
```bash
python3 -m unittest discover -s tools/data -p 'test_*.py' -v
cmake --build build/linux-asan --target openwyd_gameplay_tests && ctest --test-dir build/linux-asan --output-on-failure
```
Expected: FAIL。

- [x] **Step 3: 实现 `build_wydm_tables.py` 生成 Warrior 装备与技能表，并更新客户端建角场景支持 `MobClass = 4`**

- [x] **Step 4: 运行 Python、C++ ASan 与 Emscripten 客户端编译验证**

Run:
```bash
python3 -m unittest discover -s tools/data -p 'test_*.py' -v
cmake --build build/linux-asan --parallel && ctest --test-dir build/linux-asan --output-on-failure
docker compose -f compose.yaml -f compose.postgres.yaml -f compose.override.yaml build web
```
Expected: 全部 PASS。

- [x] **Step 5: 提交**

```bash
git add tools/data/ Servidor/Data/ Servidor/Tests/test_phase09_warrior_content.cpp Projects/TMProject/
git commit -m "feat(content): add Warrior skill/item tables and 5th class creation entry"
```

---

### Task 2: 超越技能解锁链路（NPC/技能书）与 5 职业差异化实战效果

**Files:**
- Modify: `Servidor/Source/Code/WydM/TranscendenceSkills.{h,cpp}`, `Servidor/Source/Code/TMSrv/_MSG_Use_Item.cpp`, `Servidor/Source/Code/TMSrv/_MSG_Attack.cpp`
- Test: `Servidor/Tests/test_skills_and_presets.cpp`

**Interfaces:**
- Produces:
  - `wydm::UnlockTranscendenceSkill(uint32_t& secLearnedSkill, CharacterClass cls, int classMaster, int16_t skillId) -> UnlockError`
  - 5 职业超越技能差异化效果描述（`TranscendenceEffectKind`: 单体爆发 / AoE 范围 / 团队护盾 / 移速攻速增益 / 破甲）。

- [x] **Step 1: 在 `test_skills_and_presets.cpp` 新增失败测试覆盖学习前置校验（职业/阶位/防重复学习）与 AoE/Buff 效果计算**

- [x] **Step 2: 运行 CTest 确认失败**

Run:
```bash
cmake --build build/linux-asan --target openwyd_gameplay_tests && ctest --test-dir build/linux-asan --output-on-failure
```
Expected: FAIL。

- [x] **Step 3: 实现解锁函数与 5 职业实战效果，并接入 `_MSG_Use_Item.cpp`（超越技能书使用）与 `_MSG_Attack.cpp`（AoE/Buff 施放）**

- [x] **Step 4: 运行全量 C++ ASan 构建与测试确认通过**

Run:
```bash
cmake --build build/linux-asan --parallel && ctest --test-dir build/linux-asan --output-on-failure
```
Expected: PASS。

- [x] **Step 5: 提交**

```bash
git add Servidor/Source/Code/WydM/TranscendenceSkills.* Servidor/Source/Code/TMSrv/_MSG_Use_Item.cpp Servidor/Source/Code/TMSrv/_MSG_Attack.cpp Servidor/Tests/test_skills_and_presets.cpp
git commit -m "feat(gameplay): add Transcendence skill book unlock and per-class AoE/Buff combat effects"
```

---

### Task 3: 强化 V2 与属性转移外置 JSON 配置表化

**Files:**
- Create: `Servidor/Data/TMSrv/Config/wydm_enhance.json`, `Servidor/Source/Code/WydM/EnhanceConfig.{h,cpp}`
- Modify: `Servidor/Source/Code/WydM/EquipmentEnhance.{h,cpp}`, `Servidor/Source/Code/WydM/AttributeTransfer.{h,cpp}`, `Servidor/Source/Code/TMSrv/_MSG_Use_Item.cpp`, `Servidor/Source/Code/TMSrv/_MSG_CombineItem.cpp`
- Test: `Servidor/Tests/test_enhance_and_transfer.cpp`

**Interfaces:**
- Produces:
  - `wydm::EnhanceConfig::LoadFromJsonFile(const std::string& path) -> std::optional<EnhanceConfig>`（校验概率 `∈ [0, 1]`、保底 `>= 1`、金币/材料费用 `>= 0`、允许催化剂 ID 列表；缺失或格式非法安全回退默认值）。

- [x] **Step 1: 在 `test_enhance_and_transfer.cpp` 新增配置加载、非法配置回退与自定义费率单测**

- [x] **Step 2: 运行 CTest 确认失败**

Run:
```bash
cmake --build build/linux-asan --target openwyd_gameplay_tests && ctest --test-dir build/linux-asan --output-on-failure
```
Expected: FAIL。

- [x] **Step 3: 实现 `EnhanceConfig` 与 `wydm_enhance.json` 并接入强化/转移处理器**

- [x] **Step 4: 运行全量 CTest 确认通过**

Run:
```bash
cmake --build build/linux-asan --parallel && ctest --test-dir build/linux-asan --output-on-failure
```
Expected: PASS。

- [x] **Step 5: 提交**

```bash
git add Servidor/Data/TMSrv/Config/wydm_enhance.json Servidor/Source/Code/WydM/ Servidor/Source/Code/TMSrv/_MSG_Use_Item.cpp Servidor/Source/Code/TMSrv/_MSG_CombineItem.cpp Servidor/Tests/test_enhance_and_transfer.cpp
git commit -m "feat(economy): externalize WYD M enhance and attribute transfer rules to JSON config"
```

---

### Task 4: Nightmare / Kefra（PG 持久化）/ Royal Arena 实机全链路接入

**Files:**
- Create: `server-go/migrations/0004_world_events_and_season_config.up.sql`, `server-go/migrations/0004_world_events_and_season_config.down.sql`
- Modify: `server-go/internal/store/wydm_ext.go`, `server-go/internal/dbsrv/sidecar_http.go`, `Servidor/Source/Code/WydM/DungeonAndWarRules.{h,cpp}`, `Servidor/Source/Code/WydM/SidecarClient.{h,cpp}`, `Servidor/Source/Code/TMSrv/_MSG_Use_Item.cpp`, `Servidor/Source/Code/TMSrv/KefraDrop.cpp`, `Servidor/Source/Code/TMSrv/ProcessSecMinTimer.cpp`, `Servidor/Source/Code/TMSrv/PacketHandler.cpp`
- Test: `Servidor/Tests/test_dungeons_and_wars.cpp`, `server-go/internal/dbsrv/sidecar_http_test.go`

**Interfaces:**
- Produces:
  - PG 表 `kefra_state`、`royal_arena_results`、`season_configs` 及 `:7515/v1/world/kefra`、`:7515/v1/world/royal-arena/results` 接口
  - 协议 `_MSG_RoyalArenaQueue = 0x4107`（报名/退队/结算推送）
  - `RoyalArenaMatch::RemoveDisconnected(int playerId)`（断线移除防卡局）
  - `_MSG_Use_Item.cpp` 入场券真实驱动 `DefaultNightmareSession(tier).Start/TryEnter`。

- [x] **Step 1: 在 `test_dungeons_and_wars.cpp` 与 `sidecar_http_test.go` 编写失败测试（Kefra PG 存取、Royal Arena 断线结算与 `0x4107`、Nightmare 完整波次周期）**

- [x] **Step 2: 运行 C++ 与 Go 测试确认失败**

Run:
```bash
cmake --build build/linux-asan --target openwyd_gameplay_tests && ctest --test-dir build/linux-asan --output-on-failure
cd server-go && go test -race ./internal/dbsrv/... -v
```
Expected: FAIL。

- [x] **Step 3: 实现 0004 SQL 迁移、Go 侧车端点与 `TMSrv` 实机钩子**

- [x] **Step 4: 运行全量 C++ ASan 与 Go `-race` 测试确认通过**

Run:
```bash
cmake --build build/linux-asan --parallel && ctest --test-dir build/linux-asan --output-on-failure
cd server-go && go test -race -count=1 ./...
```
Expected: PASS。

- [x] **Step 5: 提交**

```bash
git add server-go/ Servidor/Source/Code/WydM/ Servidor/Source/Code/TMSrv/ Servidor/Tests/test_dungeons_and_wars.cpp
git commit -m "feat(pve-pvp): wire Nightmare entry, Kefra PG persistence, and Royal Arena matchmaking live"
```

---

### Task 5: Season Pass 任务事件总线、道具发奖（含满包回滚）与动态赛季配置

**Files:**
- Create: `Servidor/Data/TMSrv/Config/wydm_seasons.json`, `Servidor/Source/Code/WydM/SeasonConfig.{h,cpp}`
- Modify: `Servidor/Source/Code/WydM/SeasonPass.{h,cpp}`, `Servidor/Source/Code/TMSrv/Server.cpp`, `Servidor/Source/Code/TMSrv/MobKilled.cpp`, `Servidor/Source/Code/TMSrv/WarOfKingdom.cpp`
- Test: `Servidor/Tests/test_season_pass.cpp`

**Interfaces:**
- Produces:
  - `wydm::SeasonConfig`：从 `wydm_seasons.json` / `:7515/v1/seasons/active` 读取当前活跃 `seasonId`、每日/每周任务积分上限、每档免费/付费奖励（`gold`, `itemIndex`, `itemCount`）
  - 满包原子校验：道具奖励放包失败时自动回滚已领位图并返回 `ClaimError::ErrInventoryFull`。

- [x] **Step 1: 在 `test_season_pass.cpp` 编写失败测试（每日任务上限、道具奖励发包、满包回滚位图、动态赛季切换）**

- [x] **Step 2: 运行 CTest 确认失败**

Run:
```bash
cmake --build build/linux-asan --target openwyd_gameplay_tests && ctest --test-dir build/linux-asan --output-on-failure
```
Expected: FAIL。

- [x] **Step 3: 实现 `SeasonConfig`、任务上限与满包回滚发奖，并接入 `TMSrv`**

- [x] **Step 4: 运行全量 CTest 确认通过**

Run:
```bash
cmake --build build/linux-asan --parallel && ctest --test-dir build/linux-asan --output-on-failure
```
Expected: PASS。

- [x] **Step 5: 提交**

```bash
git add Servidor/Data/TMSrv/Config/wydm_seasons.json Servidor/Source/Code/WydM/ Servidor/Source/Code/TMSrv/ Servidor/Tests/test_season_pass.cpp
git commit -m "feat(season): add data-driven season config, mission caps, and inventory-safe item rewards"
```

---

### Task 6: 服务端受控 Auto-Hunt（挂机/自动补给）与坐骑养成战斗闭环

**Files:**
- Create: `Servidor/Source/Code/WydM/AutoHunt.h`, `Servidor/Source/Code/WydM/AutoHunt.cpp`, `Servidor/Tests/test_phase09_autohunt_and_mount.cpp`
- Modify: `Servidor/Source/Code/Basedef.h`（新增 `_MSG_AutoHuntConfig = 0x4108`）, `Servidor/Source/Code/TMSrv/PacketHandler.cpp`, `Servidor/Source/Code/TMSrv/ProcessSecMinTimer.cpp`

**Interfaces:**
- Produces:
  - `wydm::AutoHuntController`：校验安全区/死亡/眩晕禁用、攻击节拍下限（`minIntervalMs >= 600`）、HP/MP 百分比阈值自动喝药与寻敌半径上限（`maxRadius <= 12`）。

- [x] **Step 1: 编写失败测试 `Servidor/Tests/test_phase09_autohunt_and_mount.cpp`**

覆盖：死亡/安全区拒绝挂机、频率低于 600ms 拒绝加速、HP 低于阈值触发一次喝药并进入药水冷却、坐骑饱食度/生命值边界保护。

- [x] **Step 2: 运行 CTest 确认失败**

Run:
```bash
cmake --build build/linux-asan --target openwyd_gameplay_tests && ctest --test-dir build/linux-asan --output-on-failure
```
Expected: FAIL。

- [x] **Step 3: 实现 `AutoHunt.{h,cpp}` 并接入 `0x4108` 与 `ProcessSecMinTimer.cpp` 定时步进**

- [x] **Step 4: 运行全量 C++ ASan 构建、CTest 与 Docker Compose 联调确认通过**

Run:
```bash
cmake --build build/linux-asan --parallel && ctest --test-dir build/linux-asan --output-on-failure
docker compose -f compose.yaml -f compose.postgres.yaml -f compose.override.yaml build tmsrv dbsrv
docker compose -f compose.yaml -f compose.postgres.yaml -f compose.override.yaml up -d
```
Expected: 全部 PASS，所有容器 `healthy`。

- [x] **Step 5: 提交**

```bash
git add Servidor/Source/Code/WydM/AutoHunt.* Servidor/Source/Code/Basedef.h Servidor/Source/Code/TMSrv/ Servidor/Tests/test_phase09_autohunt_and_mount.cpp
git commit -m "feat(gameplay): add server-authoritative Auto-Hunt controller and mount combat regression"
```

---

## Completion Record (2026-12-12)
- Branch: `feat/wydm-launch-08-12`, commits `680d914..68e5529`
- All 6 tasks implemented, independently reviewed, and verified (C++ ASan+UBSan `openwyd_gameplay_tests` 63/63 PASS, Go `-race` 10/10 packages PASS, Python `tools/data` 6/6 PASS, Emscripten WASM strict link `undefined_total=0` with `_wyd_createchar_*` / `_wyd_send_royal_arena_queue` / `_wyd_send_autohunt_config`, Docker Compose `-p openwyd` with migration `0004` live and healthy).
