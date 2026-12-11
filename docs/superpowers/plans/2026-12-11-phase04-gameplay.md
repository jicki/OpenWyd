# Phase 04: WYD M Gameplay Systems Completion (Route A) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 在路线 A（OpenWyd C++ 服务端/客户端原地演进）与 Phase 05（PostgreSQL + `dbsrv-go` 侧车存储）基础上，按 WYD M 官方游戏系统手册通过 TDD 补齐第五职业 Warrior、超越技能、技能预设、装备强化新规与属性转移、Nightmare/Kefra/Royal Arena/王国战/攻城战及赛季服与 Season Pass 玩法。

**Architecture:** 在 `Servidor/Source/Code/WydM/` 中建立高内聚、无 Win32 耦合的 C++17 玩法规则模块，由 CMake/CTest 测试目标 `openwyd_gameplay_tests`（ASan + UBSan）直接做确定性 TDD 验证；再以最小侵入钩子接入 `TMSrv/` 现有消息处理器（`_MSG_CreateCharacter.cpp`、`_MSG_Attack.cpp`、`_MSG_SetShortSkill.cpp`、`_MSG_Use_Item.cpp`、`WarOf*.cpp`、`KefraDrop.cpp`）和 `Projects/TMProject/` 客户端。所有突破 7.69 原始布局的新协议统一使用 `FLAG_NEW (0x4000)` 命名空间（`0x4101..0x4106`），所有突破 `8,792 B` 存档的新状态经 Phase 05 `dbsrv-go` `:7515` 侧车接口落入 PostgreSQL。

**Tech Stack:** C++17 / CMake / Ninja / CTest / GCC 13 ASan+UBSan、Phase 05 PostgreSQL + `dbsrv-go` 侧车 API、OpenWyd `Projects/TMProject/`（WASM/WebGL2）客户端。

**Spec:**
- `docs/superpowers/specs/2026-12-11-openwyd-wydm-roadmap-spec.md`
- `docs/research/03-wydm-compatibility-and-decision.md`（路线 A 已签字，顺序 `Phase 05 → 04 → 06 → 07`）
- `docs/superpowers/plans/2026-12-11-phase05-server.md`（前置提供的 PostgreSQL 表 `characters`, `character_items`, `character_skill_presets`, `season_progress`, `item_audit_logs` 及侧车接口）

---

## Global Constraints

- 保留 `-finput-charset=UTF-8 -fexec-charset=WINDOWS-1252 -fsigned-char` 与 `Servidor/Source/Compat/layout_asserts.cpp` 全部 `static_assert`；任何对 `MAX_CLASS` 的扩容必须通过编译选项 `OPENWYD_WYDM_RULES` 隔离或确保原始 7.69 结构体字节长度不变（`STRUCT_ITEM = 8 B`、`STRUCT_MOB = 1,040 B`、`STRUCT_ACCOUNTFILE = 8,792 B`）。
- 新玩法规则先在 `Servidor/Source/Code/WydM/` 写成纯函数/可注入 RNG 与仓储接口的 C++17 单元，再接入 `TMSrv` 处理器；禁止把新业务直接堆砌进 7,500 行的 `Basedef.cpp` 或 3,600 行的 `MobKilled.cpp`。
- 所有客户端侧改动必须通过 Emscripten 编译并保持 `glErrorTotal = 0`；不得破坏经典四职业（TK/FM/BM/HT）的原有建角、登录与战斗行为。
- 涉及经济/装备/领奖的每个接口必须具备确定性单测、事务回滚保护与幂等防重放校验。

## Review Focus

1. **数组越界导致 ASan 崩溃（`MAX_CLASS` 从 4 扩到 5）**：`Servidor/Source/Code/Basedef.cpp:72-73` 的 `g_pIncrementHp[4]` / `g_pIncrementMp[4]`、`DBSrv/Server.cpp:77` 的 `g_pBaseSet[MAX_CLASS]` 及散落硬编码 `< 4` 若漏改一处，Warrior（`class_id = 4`）升级或穿装会立即触发越界写 — 由 Task 1 的全库审计脚本 + Task 2 的 ASan Warrior 生命周期测试钉死。
2. **技能预设切槽绕过冷却或装配未学技能**：客户端伪造 `_MSG_SkillPresetSync` 写入未学习技能 ID 或通过反复切预设重置冷却 — 由 Task 3 的权限与冷却守恒单测钉死。
3. **装备属性转移出现装备复制或半成功吞装**：源装备已剥离但目标装备写入失败，或同一请求并发重放两次 — 由 Task 4 的原子事务与 `idempotency_key` 负向测试钉死。
4. **攻城战/王国战与公会同盟状态冲突**：城战切换城主时未同步刷新 `ChargedGuildList` 与宣战/同盟标记导致友军误伤或双领主 — 由 Task 5 的状态机边界单测钉死。
5. **Season Pass 跨赛季脏数据与重复领奖**：玩家重复发送 `_MSG_SeasonClaim` 领取同一里程碑，或赛季切换后旧赛季经验混入新赛季 — 由 Task 6 的幂等领奖与赛季隔离单测钉死。

---

## File Structure

- `Servidor/CMakeLists.txt` — 新增 `OPENWYD_BUILD_TESTS` 选项、CTest 集成、`openwyd_wydm_rules` 静态库与 `openwyd_gameplay_tests` 测试可执行文件
- `Servidor/Tests/test_runner.h` + `Servidor/Tests/main_test.cpp` — 轻量零依赖 C++17 TDD 测试框架入口
- `Servidor/Source/Code/WydM/ClassSystem.h/.cpp` — 5 职业枚举（`CLASS_TK=0..CLASS_WR=4`）、`EF_CLASS` 位图（`WR = 0x10`）、HP/MP 成长与 Warrior 伤害公式
- `Servidor/Source/Code/WydM/TranscendenceSkills.h/.cpp` — 超越技能目录、解锁门槛、冷却与倍率计算
- `Servidor/Source/Code/WydM/SkillPresets.h/.cpp` — 3 套技能预设校验、切换与序列化（映射 `0x4101`）
- `Servidor/Source/Code/WydM/EquipmentEnhance.h/.cpp` — WYD M 强化概率、保护卷轴与保底计数器（映射 `0x4103`）
- `Servidor/Source/Code/WydM/AttributeTransfer.h/.cpp` — 装备属性转移前置校验与原子事务状态机（映射 `0x4104`）
- `Servidor/Source/Code/WydM/DungeonAndWarRules.h/.cpp` — Nightmare / Kefra / Royal Arena / 公会战 / 双王国战 / 攻城战规则引擎
- `Servidor/Source/Code/WydM/SeasonPass.h/.cpp` — 赛季隔离、活跃任务加分与通行证幂等领奖（映射 `0x4105` / `0x4106`）
- `Servidor/Source/Code/WydM/SidecarClient.h/.cpp` — 调用 Phase 05 `dbsrv-go` `:7515` 持久化扩展状态的轻量 HTTP 客户端
- `tools/research/audit_max_class_sites.py` — 自动盘点 `Servidor/` 与 `Projects/TMProject/` 全部 `MAX_CLASS`/4 职业硬编码点的守卫脚本

---

### Task 1: 建立 CMake/CTest C++ 玩法 TDD 基座与 `MAX_CLASS` 全库盘点

**Files:**
- Modify: `Servidor/CMakeLists.txt`
- Create: `Servidor/Tests/test_runner.h`, `Servidor/Tests/main_test.cpp`, `tools/research/audit_max_class_sites.py`
- Test: `Servidor/Tests/test_layout_and_config.cpp`

**Interfaces:**
- Consumes: `Servidor/CMakeLists.txt`、`Servidor/Source/Compat/layout_asserts.cpp`、`Servidor/Source/Code/Basedef.h`。
- Produces:
  - CMake 目标 `openwyd_wydm_rules`（静态库，链接到 `tmsrv` 与 `openwyd_gameplay_tests`）
  - CTest 套件 `openwyd_gameplay_tests`（支持 `ctest --test-dir build/linux-asan --output-on-failure` 在 ASan/UBSan 下运行）
  - `tools/research/audit_max_class_sites.py`（输出全库 4 职业硬编码清单 JSON，防止 Task 2 漏改）。

- [x] **Step 1: 编写失败测试 `Servidor/Tests/test_layout_and_config.cpp`**

验证 `sizeof(STRUCT_ITEM) == 8`、`sizeof(STRUCT_MOB) == 1040`、`sizeof(STRUCT_ACCOUNTFILE) == 8792`，并断言 `wydm::kProtocolExtensionFlag == 0x4000` 与 `wydm::kMaxSupportedClasses == 5`。

- [x] **Step 2: 运行构建与 CTest 确认失败**

Run:
```bash
cmake -S . -B build/linux-asan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DOPENWYD_BUILD_SERVERS=ON -DOPENWYD_SANITIZE=ON -DOPENWYD_BUILD_TESTS=ON
cmake --build build/linux-asan --target openwyd_gameplay_tests
```
Expected: FAIL（目标 `openwyd_gameplay_tests` 与 `wydm` 命名空间尚未定义）。

- [x] **Step 3: 配置 `Servidor/CMakeLists.txt`、`test_runner.h`、`main_test.cpp` 与 `audit_max_class_sites.py`**

接入 `enable_testing()` 与 `add_test(NAME openwyd_gameplay_tests COMMAND openwyd_gameplay_tests)`，并用 `audit_max_class_sites.py` 扫描记录 `Servidor/` 与 `Projects/TMProject/` 全部 `MAX_CLASS`、`g_pIncrementHp/Mp`、`g_MobBase`、`BaseMob` 引用位置。

- [x] **Step 4: 运行 CTest 与全服务端编译确认通过**

Run:
```bash
cmake --build build/linux-asan --parallel && ctest --test-dir build/linux-asan --output-on-failure
python3 tools/research/audit_max_class_sites.py --output-json /tmp/max-class-audit.json
```
Expected: `openwyd_gameplay_tests` 100% PASS，`tmsrv`/`dbsrv` 编译通过，`/tmp/max-class-audit.json` 输出完整耦合点清单。

- [x] **Step 5: 提交**

```bash
git add Servidor/CMakeLists.txt Servidor/Tests/ tools/research/audit_max_class_sites.py
git commit -m "build(server): add CTest gameplay test harness and MAX_CLASS audit script"
```

---

### Task 2: 第五职业 Warrior（职业枚举、成长公式、`EF_CLASS` 位图与建角接入）

**Files:**
- Create: `Servidor/Source/Code/WydM/ClassSystem.h`, `Servidor/Source/Code/WydM/ClassSystem.cpp`
- Modify: `Servidor/Data/DBSrv/Config/baseMob.json`（同步补充 Warrior 初始职业模板定义；`DBSrv/Server.cpp` 优先读取 `baseMob.json` 的 `WR` 条目，缺失时尝试 `./BaseMob/WR` 再回退 `BuildWarriorFallbackBaseMob(TK)`）, `Servidor/Source/Code/Basedef.h`, `Servidor/Source/Code/Basedef.cpp`, `Servidor/Source/Code/ConfigIni.cpp`, `Servidor/Source/Code/DBSrv/Server.cpp`, `Servidor/Source/Code/DBSrv/CFileDB.cpp`, `Servidor/Source/Code/TMSrv/Server.cpp`, `Servidor/Source/Code/TMSrv/_MSG_CreateCharacter.cpp`, `server-go/internal/dbsrv/handler.go`, `server-go/internal/dbsrv/handler_test.go`, `Projects/TMProject/TMSelectCharScene.cpp`, `Projects/TMProject/TMHuman.cpp`
- Test: `Servidor/Tests/test_warrior_class.cpp`

**Interfaces:**
- Consumes: Task 1 `openwyd_wydm_rules` 与 `max-class-audit.json` 清单。
- Produces:
  - `enum class wydm::CharacterClass : uint8_t { TK = 0, FM = 1, BM = 2, HT = 3, WR = 4 }`
  - `wydm::IsValidClass(int cls) -> bool`、`wydm::ClassEquipMask(int cls) -> uint32_t`（`1u << cls`，Warrior = `0x10`）
  - `wydm::CanClassEquip(int cls, uint32_t efClassMask) -> bool`（`efClassMask == 0` 默认通用，`efClassMask & (1u << cls)` 为真可穿戴）
  - `wydm::HpIncrementPerLevel(int cls) -> int`（`{3, 1, 1, 2, 4}`）、`wydm::MpIncrementPerLevel(int cls) -> int`（`{1, 3, 2, 1, 1}`）
  - `wydm::ComputeWarriorMeleeDamage(const WarriorDamageInput&) -> int`。

- [x] **Step 1: 编写失败测试 `Servidor/Tests/test_warrior_class.cpp`**

断言：
- `IsValidClass(4) == true`，`IsValidClass(-1) == false`，`IsValidClass(5) == false`；
- `HpIncrementPerLevel(4) == 4`、`MpIncrementPerLevel(4) == 1`，且 `0..3` 与原 `Basedef.cpp:72-73`（`{3,1,1,2}` / `{1,3,2,1}`）完全一致；
- `CanClassEquip(4, 0x10) == true`、`CanClassEquip(4, 0x01) == false`（TK 专属不可穿）、`CanClassEquip(4, 0) == true`（通用装可穿）；
- Warrior 物理伤害公式随 Str/WeaponDamage/Mastery 单调递增且无溢出。

- [x] **Step 2: 运行 CTest 确认失败**

Run:
```bash
cmake --build build/linux-asan --target openwyd_gameplay_tests && ctest --test-dir build/linux-asan --output-on-failure
```
Expected: FAIL（`ClassSystem.h` 未实现）。

- [x] **Step 3: 实现 `ClassSystem.{h,cpp}` 并按审计清单最小化接入 `Basedef` / `DBSrv` / `TMSrv` / `TMProject`**

- 扩展 `g_pIncrementHp`/`g_pIncrementMp`、`BaseSIDCHM` 与 `g_MobBase`/`g_pBaseSet` 容量至 `MAX_CLASS = 5`（不改变 `STRUCT_MOB` 1,040 B 大小，因为 `STRUCT_MOB.Class` 本身为 `char`），同步修复 `DBSrv/CFileDB.cpp:1398` 与 `TMSrv/Server.cpp:8779` 误用 `MAX_CLASS` 替代 `MOB_PER_ACCOUNT` 的越界风险；
- `DBSrv/Server.cpp`、`ConfigIni.cpp`、`CFileDB.cpp` 与 `server-go/internal/dbsrv/handler.go` 同步支持 `WR (class_id = 4)`，缺失 `WR` 模板时安全回退 `BuildWarriorFallbackBaseMob(TK)`；
- `_MSG_CreateCharacter.cpp` 校验 `wydm::IsValidClass(m->MobClass)`；客户端 `TMSelectCharScene.cpp` / `TMHuman.cpp` 注册第 5 职业标签与安全占位骨骼映射（映射至 TK `m_nClass = 1`，避免与 NPC 网格 `16` 冲突，并标注专属资产缺口）。

- [x] **Step 4: 在 ASan/UBSan 下运行全量 CTest 与服务端构建**

Run:
```bash
cmake --build build/linux-asan --parallel && ctest --test-dir build/linux-asan --output-on-failure
```
Expected: 全部测试 `PASS`，`layout_asserts.cpp` 全部通过，0 ASan/UBSan 错误。

- [x] **Step 5: 提交**

```bash
git add Servidor/Source/Code/WydM/ClassSystem.* Servidor/Tests/test_warrior_class.cpp Servidor/Source/Code/Basedef.* Servidor/Source/Code/DBSrv/Server.cpp Servidor/Source/Code/TMSrv/_MSG_CreateCharacter.cpp Projects/TMProject/TMSelectCharScene.cpp Projects/TMProject/TMHuman.cpp
git commit -m "feat(gameplay): add fifth class Warrior rules, EF_CLASS mask, and server/client hooks"
```

---

### Task 3: 超越技能（Transcendence Skills）与技能预设（Skill Presets）

**Files:**
- Create: `Servidor/Source/Code/WydM/TranscendenceSkills.h`, `TranscendenceSkills.cpp`, `SkillPresets.h`, `SkillPresets.cpp`, `SidecarClient.h`, `SidecarClient.cpp`
- Modify: `Servidor/Source/Code/Basedef.h`（新增 `_MSG_SkillPresetSync = 0x4101`、`_MSG_TranscendenceCast = 0x4102`）, `Servidor/Source/Code/TMSrv/ProcessClientMessage.h`, `Servidor/Source/Code/TMSrv/PacketHandler.cpp`, `Servidor/Source/Code/TMSrv/_MSG_Attack.cpp`, `Servidor/Source/Code/TMSrv/_MSG_SetShortSkill.cpp`
- Test: `Servidor/Tests/test_skills_and_presets.cpp`

**Interfaces:**
- Consumes: Task 2 `ClassSystem`、Phase 05 `dbsrv-go` `:7515/v1/characters/{id}/skill-presets`。
- Produces:
  - `wydm::CanCastTranscendence(const TranscendenceCastContext&, uint64_t nowMs) -> CastResult`（校验进阶阶段、MP、冷却、职业匹配）
  - `wydm::SkillPresetManager::SavePreset(uint8_t presetIdx, const std::array<int16_t, 16>& slots, const LearnedSkillSet& learned) -> PresetError`
  - `wydm::SkillPresetManager::SwitchPreset(uint8_t presetIdx, std::array<int16_t, 16>& activeHotbar) -> PresetError`（最多 3 套预设 `0..2`，切换不清除进行中的技能冷却）。

- [x] **Step 1: 编写失败测试 `Servidor/Tests/test_skills_and_presets.cpp`**

覆盖：
1. 未满足进阶条件/冷却未结束/MP 不足时拒绝施放超越技能；满足条件返回正确倍率与下次冷却时间戳；
2. 写入未学习技能 ID 或 `presetIdx >= 3` 时 `SavePreset` 返回错误码；
3. 在预设 0 与预设 1 之间切换时，当前激活快捷栏正确替换且冷却表保持不变。

- [x] **Step 2: 运行 CTest 确认失败**

Run:
```bash
cmake --build build/linux-asan --target openwyd_gameplay_tests && ctest --test-dir build/linux-asan --output-on-failure
```
Expected: FAIL。

- [x] **Step 3: 实现 `TranscendenceSkills`、`SkillPresets`、`SidecarClient` 并接入 `TMSrv`**

在 `PacketHandler.cpp` / `_MSG_SetShortSkill.cpp` / `_MSG_Attack.cpp` 路由 `0x4101`/`0x4102` 并经零依赖 POSIX HTTP `SidecarClient` 同步至 Phase 05 `dbsrv-go`（单测中通过 `ISidecarTransport` 注入内存 stub 避免网络依赖）。

- [x] **Step 4: 运行全量 CTest 与构建确认通过**

Run:
```bash
cmake --build build/linux-asan --parallel && ctest --test-dir build/linux-asan --output-on-failure
```
Expected: 全部测试 `PASS`。

- [x] **Step 5: 提交**

```bash
git add Servidor/Source/Code/WydM/ Servidor/Tests/test_skills_and_presets.cpp Servidor/Source/Code/Basedef.h Servidor/Source/Code/TMSrv/_MSG_Attack.cpp Servidor/Source/Code/TMSrv/_MSG_SetShortSkill.cpp
git commit -m "feat(gameplay): implement Transcendence Skills and multi-slot Skill Presets"
```

---

### Task 4: WYD M 装备强化新规（保护/保底）与装备属性转移（Attribute Transfer）

**Files:**
- Create: `Servidor/Source/Code/WydM/EquipmentEnhance.h`, `EquipmentEnhance.cpp`, `AttributeTransfer.h`, `AttributeTransfer.cpp`
- Modify: `Servidor/Source/Code/Basedef.h`（新增 `_MSG_EquipEnhanceV2 = 0x4103`、`_MSG_EquipTransfer = 0x4104`）, `Servidor/Source/Code/TMSrv/ProcessClientMessage.h`, `Servidor/Source/Code/TMSrv/PacketHandler.cpp`, `Servidor/Source/Code/TMSrv/_MSG_Use_Item.cpp`, `Servidor/Source/Code/TMSrv/_MSG_CombineItem.cpp`
- Test: `Servidor/Tests/test_enhance_and_transfer.cpp`

**Interfaces:**
- Consumes: `STRUCT_ITEM`（8 B）、Task 3 `SidecarClient`、Phase 05 `dbsrv-go` `:7515/v1/items/enhance-transfer`。
- Produces:
  - `wydm::EvaluateEnhance(const EnhanceRequest&, double roll01) -> EnhanceOutcome`（确定性输入 `roll01 ∈ [0,1)`：支持安全阶、保护道具防降级/防碎、保底计数 `pityCount >= pityMax` 必成并归零）
  - `wydm::ExecuteAttributeTransfer(TransferLedger& ledger, const TransferRequest&) -> TransferResult`（校验同部位 `EF_POS`、目标品阶 `>=` 源品阶、扣费与源道具剥离原子提交；重复 `idempotencyKey` 直接返回幂等拒绝；任一步骤失败完全回滚）。

- [x] **Step 1: 编写失败测试 `Servidor/Tests/test_enhance_and_transfer.cpp`**

覆盖：
1. 固定 `roll01` 下成功/失败/保护道具免降级/保底触发必成并重置 `pityCount`；
2. 跨部位（如武器→头盔）转移被拒绝；
3. 金币或转移材料不足时源/目标装备均保持原样（零状态泄漏）；
4. 相同 `idempotencyKey` 连续调用两次，第二次拒绝且源装备不被二次消耗、目标装备不重复生成。

- [x] **Step 2: 运行 CTest 确认失败**

Run:
```bash
cmake --build build/linux-asan --target openwyd_gameplay_tests && ctest --test-dir build/linux-asan --output-on-failure
```
Expected: FAIL。

- [x] **Step 3: 实现 `EquipmentEnhance` 与 `AttributeTransfer` 并接入 `TMSrv`**

保持 7.69 原有 `_MSG_CombineItem*` 精炼 NPC 逻辑兼容，新规则通过 `0x4103` / `0x4104` 经 `PacketHandler.cpp` 走原子交易并向 `dbsrv-go` 写入 `item_audit_logs`。

- [x] **Step 4: 运行全量 CTest 与构建确认通过**

Run:
```bash
cmake --build build/linux-asan --parallel && ctest --test-dir build/linux-asan --output-on-failure
```
Expected: 全部测试 `PASS`。

- [x] **Step 5: 提交**

```bash
git add Servidor/Source/Code/WydM/EquipmentEnhance.* Servidor/Source/Code/WydM/AttributeTransfer.* Servidor/Tests/test_enhance_and_transfer.cpp Servidor/Source/Code/Basedef.h Servidor/Source/Code/TMSrv/_MSG_Use_Item.cpp Servidor/Source/Code/TMSrv/_MSG_CombineItem.cpp
git commit -m "feat(gameplay): add WYD M equipment enhancement pity/protection and atomic attribute transfer"
```

---

### Task 5: 副本与大规模 PVP 规则校准（Nightmare / Kefra / Royal Arena / 公会战 / 双王国战 / 攻城战）

**Files:**
- Create: `Servidor/Source/Code/WydM/DungeonAndWarRules.h`, `Servidor/Source/Code/WydM/DungeonAndWarRules.cpp`
- Modify: `Servidor/Source/Code/TMSrv/KefraDrop.cpp`, `Servidor/Source/Code/TMSrv/WarOfCity.cpp`, `Servidor/Source/Code/TMSrv/WarOfKingdom.cpp`, `Servidor/Source/Code/TMSrv/WarOfNoatum.cpp`, `Servidor/Source/Code/TMSrv/WarOfTower.cpp`, `Servidor/Source/Code/TMSrv/ProcessSecMinTimer.cpp`
- Test: `Servidor/Tests/test_dungeons_and_wars.cpp`

**Interfaces:**
- Consumes: 现有 `WarOf*.cpp` / `KefraDrop.cpp` 事件钩子、Phase 05 PostgreSQL 公会/副本状态表。
- Produces:
  - `wydm::NightmareSession`（入场券校验、分波刷怪、限时清理与退出回传）
  - `wydm::KefraStateMachine`（Boss 击杀状态、全服 Buff 解锁与周期重置）
  - `wydm::RoyalArenaMatch`（匹配分组、击杀/存活积分与结算）
  - `wydm::KingdomAndSiegeController`（双王国战积分、攻城战城主切换并校验同盟/宣战一致性，杜绝双城主或友军状态残留）。

- [x] **Step 1: 编写失败测试 `Servidor/Tests/test_dungeons_and_wars.cpp`**

覆盖 Nightmare 入场与超时清场、Kefra 击杀解锁与重启恢复、Royal Arena 结算、双王国战计分、攻城战城主交接时同盟/宣战冲突清理。

- [x] **Step 2: 运行 CTest 确认失败**

Run:
```bash
cmake --build build/linux-asan --target openwyd_gameplay_tests && ctest --test-dir build/linux-asan --output-on-failure
```
Expected: FAIL。

- [x] **Step 3: 实现 `DungeonAndWarRules.{h,cpp}` 并对接 `TMSrv` 定时与事件处理器**

- [x] **Step 4: 运行全量 CTest 与构建确认通过**

Run:
```bash
cmake --build build/linux-asan --parallel && ctest --test-dir build/linux-asan --output-on-failure
```
Expected: 全部测试 `PASS`。

- [x] **Step 5: 提交**

```bash
git add Servidor/Source/Code/WydM/DungeonAndWarRules.* Servidor/Tests/test_dungeons_and_wars.cpp Servidor/Source/Code/TMSrv/KefraDrop.cpp Servidor/Source/Code/TMSrv/WarOf*.cpp Servidor/Source/Code/TMSrv/ProcessSecMinTimer.cpp
git commit -m "feat(gameplay): align Nightmare, Kefra, Royal Arena, Kingdom War, and Siege state machines"
```

---

### Task 6: 赛季服务器（Season Server）与 Season Pass 系统及全量回归

**Files:**
- Create: `Servidor/Source/Code/WydM/SeasonPass.h`, `Servidor/Source/Code/WydM/SeasonPass.cpp`
- Modify: `Servidor/Source/Code/Basedef.h`（新增 `_MSG_SeasonProgress = 0x4105`、`_MSG_SeasonClaim = 0x4106`）, `Servidor/Source/Code/TMSrv/ProcessClientMessage.h`, `Servidor/Source/Code/TMSrv/PacketHandler.cpp`, `Servidor/Source/Code/TMSrv/MobKilled.cpp`, `Servidor/Source/Code/TMSrv/Server.cpp`
- Test: `Servidor/Tests/test_season_pass.cpp`

**Interfaces:**
- Consumes: Task 3 `SidecarClient`、Phase 05 `dbsrv-go` `:7515/v1/seasons/{id}/progress`。
- Produces:
  - `wydm::SeasonPassEngine::ApplyEvent(SeasonAccountState&, const SeasonEvent&) -> SeasonDelta`
  - `wydm::SeasonPassEngine::ClaimMilestone(SeasonAccountState&, uint32_t seasonId, uint16_t tier, bool premiumTrack) -> ClaimResult`（严格校验 `seasonId` 隔离、等级门槛、Premium 解锁状态与位图幂等防双领）。

- [x] **Step 1: 编写失败测试 `Servidor/Tests/test_season_pass.cpp`**

覆盖：
1. 击杀/任务事件累计赛季经验并跨档升级；
2. 未购买 Premium 轨道领取付费奖励返回 `ErrPremiumRequired`；
3. 同一 `(seasonId, tier, track)` 重复领取返回 `ErrAlreadyClaimed`；
4. 赛季切换至 `seasonId + 1` 后旧赛季积分与领取位图严格隔离不污染新赛季。

- [x] **Step 2: 运行 CTest 确认失败**

Run:
```bash
cmake --build build/linux-asan --target openwyd_gameplay_tests && ctest --test-dir build/linux-asan --output-on-failure
```
Expected: FAIL。

- [x] **Step 3: 实现 `SeasonPass.{h,cpp}` 并接入 `TMSrv` 事件回调与侧车落盘**

- [x] **Step 4: 运行全量 CTest（ASan+UBSan）与 Go 侧车联调验证**

Run:
```bash
cmake --build build/linux-asan --parallel && ctest --test-dir build/linux-asan --output-on-failure
cd server-go && go test -race ./... -v
```
Expected: C++ `openwyd_gameplay_tests` 全部 `PASS`（0 ASan/UBSan 告警），`server-go` 全部 `PASS`。

- [x] **Step 5: 提交**

```bash
git add Servidor/Source/Code/WydM/SeasonPass.* Servidor/Tests/test_season_pass.cpp Servidor/Source/Code/Basedef.h Servidor/Source/Code/TMSrv/MobKilled.cpp Servidor/Source/Code/TMSrv/Server.cpp
git commit -m "feat(gameplay): implement Season Server isolation and idempotent Season Pass system"
```

---

## Execution & Verification Record (2026-12-11, Branch `feat/phase04-gameplay`)

- **状态：** Phase 04 全部 6 个 Task 与整分支代码审查修复（8 Critical + 7 Important）已完成，计划全部步骤均已勾选 `[x]` 并通过全量验证。
- **核心补充文件（对照初版计划回写）：**
  - `CMakeLists.txt`（顶层 `enable_testing()` 使 `ctest --test-dir build/linux-asan` 可直接发现子目录套件）
  - `Servidor/Source/Code/WydM/WydMConfig.{h,cpp}`、`Servidor/Source/Code/WydM/SessionRegistry.{h,cpp}`（会话状态隔离与持久化 ID 绑定，消除断线重连跨账号串槽）
  - `Servidor/Source/Code/ConfigIni.cpp`、`Servidor/Source/Code/DBSrv/CFileDB.cpp`、`Servidor/Source/Code/DBSrv/CReadFiles.cpp`、`Servidor/Source/Code/TMSrv/Server.{h,cpp}`、`Servidor/Source/Code/TMSrv/_MSG_CharacterLogout.cpp`、`Servidor/Source/Code/TMSrv/ProcessClientMessage.h`、`Servidor/Source/Code/TMSrv/PacketHandler.cpp`、`server-go/internal/dbsrv/handler.go`（补齐 `MAX_CLASS=5`、`LevelItem[MAX_CLASS]`、排行榜 `ClassCodeName`、`dbsrv-go` Warrior 建角与 `0x4101..0x4106` 路由）
  - `Servidor/Tests/test_review_fixes.cpp`（审查发现的 8 Critical + 7 Important 回归单测）
- **最终实测验证结果：**
  - C++ ASan+UBSan 构建与测试：`cmake --build build/linux-asan --parallel`（`tmsrv` / `dbsrv` / `openwyd_wydm_rules` / `openwyd_gameplay_tests` 全绿）+ `ctest --test-dir build/linux-asan --output-on-failure` -> **27/27 PASS**（0 ASan/UBSan 错误）。
  - Go 侧车与 `dbsrv-go`：`cd server-go && go test -race -count=1 ./...` -> **6/6 测试包 PASS**（含 Warrior `MobClass=4` CPSock 建角与非法职业 `5` 拒绝测试）。
  - Emscripten / WASM 客户端：`docker build --target wasm-build -f docker/web.Dockerfile .` -> **114/114 `TMProject` 对象编译链接通过**（`failed=0, undefined_total=0`）。
