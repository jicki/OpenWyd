# 阶段 03：WYD M 兼容性差异矩阵与架构决策闸门（Go / No-Go）

**决策依据：**
- `docs/research/01-baseline-verification.md`（阶段 01 实测基线与缺口）
- `docs/research/02-asset-format-baseline.md`（阶段 02 7.69 资产规格与对比工具）
- `docs/research/03-protocol-and-storage-spec.md`（阶段 03 协议与 `DBSrv` 纯文件持久化剖析）
- `docs/superpowers/specs/2026-12-11-openwyd-wydm-roadmap-spec.md`（7 阶段总规约）
- WYD M 官方游戏系统手册（Global `1.0.420` / `kr.co.wydm.wydw`）

**决策日期：** 2026-12-11（分支 `feat/wydm-research-roadmap`）

---

## 1. WYD M vs OpenWyd 7.69 逐系统差异矩阵

> 影响面标注说明：`数据结构`（C++ 结构体/持久化/配置表）、`网络协议`（`MSG_*` 封包/版本号）、`服务端逻辑`（`TMSrv`/`DBSrv` 业务规则）、`客户端渲染与UI`（模型/动画/特效/界面/操作）。

| 系统域 | 子能力 | OpenWyd 7.69 实测基线 | WYD M 官方目标能力 | 影响面 | 改造难度与硬约束 |
| --- | --- | --- | --- | --- | --- |
| **职业体系** | 基础 4 职业（TK / FM / BM / HT） | 已支持，`MAX_CLASS = 4`、`./BaseMob/{TK,FM,BM,HT}` | 完整支持 | `服务端逻辑` / `客户端渲染与UI` | **低**（7.69 已具备） |
| **职业体系** | **第五职业 Warrior** | **缺失**；`MAX_CLASS = 4` 硬编码于 `Basedef.h`、`DBSrv/Server.cpp`、`g_MobBase[4]` 及客户端选角/建角逻辑 | 原生支持独立职业线、装备与动作 | `数据结构` `网络协议` `服务端逻辑` `客户端渲染与UI` | **极高（破坏性）**：直接突破 `MAX_CLASS=4`，波及 `ItemList.bin`（`EF_CLASS` 位图）、`BaseMob`、选角/建角封包、骨骼动画集与 UI |
| **职业体系** | 进阶体系（Mortal / Arch / Celestial / SubClass） | 已存在基础框架（`MAX_CLASSMASTER = 4`、`STRUCT_MOBExtra` 552B、`STRUCT_SUBCLASS[2]`） | 支持并重整养成节奏 | `数据结构` `服务端逻辑` | **中**：7.69 已有基础字段，需按 WYD M 数值曲线校准 |
| **技能体系** | 基础技能 & Sephira 技能 | 已支持（`SkillData.bin` 248 条 × 104B、`Learned[2]` 64-bit 位图） | 完整支持 | `数据结构` `服务端逻辑` | **中**：需核对技能公式与 7.69 差异 |
| **技能体系** | **超越技能（Transcendence Skills）** | **缺失** | 高阶核心技能层，独立解锁/冷却/特效 | `数据结构` `网络协议` `服务端逻辑` `客户端渲染与UI` | **高**：`Learned[2]` 64 位与 248 条 `SkillData` 容量逼近上限，需扩容技能表、攻击封包与特效资产 |
| **技能体系** | **技能预设（Skill Presets）** | **缺失**（仅单套 `SkillBar[4]` + `ShortSkill[16]`） | 多套快捷技能配置一键切换（适配移动/多场景） | `数据结构` `网络协议` `服务端逻辑` `客户端渲染与UI` | **中-高**：`STRUCT_ACCOUNTFILE`（8,792B）无扩展槽，需新协议与新持久化表 `character_skill_presets` |
| **装备与养成** | 18 装备槽位 | 已支持（`MAX_EQUIP = 18`，较 7640 扩容 2 槽） | 支持现代装备体系 | `数据结构` `网络协议` | **低-中**：7.69 已领先 7640 具备 18 槽 |
| **装备与养成** | **强化规则调整 & 装备属性转移** | 仅传统精炼（`EF_SANC` / 祝福粉 / 祝石），无属性继承/转移协议与 UI | 现代手游化强化保护/保底、**装备属性转移（Transfer）** | `数据结构` `网络协议` `服务端逻辑` `客户端渲染与UI` | **高**：`STRUCT_ITEM` 仅 **8 字节**（`sIndex` + 3 组 `cEffect/cValue`），难以承载保底计数、绑定态、词条转移历史，且纯文件存储无法提供原子事务 |
| **装备与养成** | 坐骑与骑乘战斗 | 已支持基础坐骑（`MountData.bin` 54 行、`Equip[14]`） | 完整坐骑养成与骑乘战斗 | `服务端逻辑` `客户端渲染与UI` | **中**：需补全骑乘战斗状态机与自动化验收 |
| **PVE / 副本** | Nightmare / Kefra / Royal Arena | 7.69 `TMSrv` 已有 `nightmare_arcan` 等基础定时事件与部分副本脚本 | 重构后的日常/组队/排期副本与 Royal Arena | `服务端逻辑` `客户端渲染与UI` | **中-高**：`w2pp-OpenWYD` 已验证独立表 `kefra_state`/`nightmare_entries`，7.69 需补齐匹配/UI/结算 |
| **PVP / 社交** | 公会战 / 双王国战争 / 攻城战 | 7.69 具备基础 `GuildInfo`、`g_pGuildWar`/`g_pGuildAlly`、`War` 协议 | 完整公会战、双王国战争、攻城战与战绩排行 | `数据结构` `服务端逻辑` `客户端渲染与UI` | **高**：当前 `Common/GuildInfo` 为 3.9 MB 整文件覆写，高并发城战缺乏事务与跨服结算能力 |
| **运营与长线** | **赛季服务器 & Season Pass** | **完全缺失**（无赛季隔离、通行证任务/里程碑/领奖协议与 UI） | 核心商业化与留存循环 | `数据结构` `网络协议` `服务端逻辑` `客户端渲染与UI` | **高**：需要独立账号跨服通行证表、任务事件总线、赛季重置与合规审计日志 |

---

## 2. 证据完整度与关键技术事实汇总

### 2.1 已由阶段 01~03 实测验证的硬事实
1. **7.69 原生代码基线高度可用，但历史债务深重**：
   - 优点：Linux ASan/UBSan 服务端已编通，Docker 4 容器全栈可跑，WebGL2 WASM 渲染与真实登录链路 `glErrorTotal == 0`。
   - 硬约束：`DBSrv` 为 **100% 纯文件存储**（`STRUCT_ACCOUNTFILE = 8,792 B` 原位覆写、明文密码、启动 O(N) 全盘扫描排行榜、无交易 ACID 事务）；`CPSock` 固定 512B 混淆表无 TLS/抗重放；客户端与服务端 `ItemList.bin` 结构不同（164B vs 140B）；WASM 初始资产包解压 ~504.4 MB（Brotli 传输 ~191.5 MB），难以直接用于移动端/公网拉新。
2. **WYD M 核心新特性与 7.69 固定内存布局存在结构性冲突**：
   - 第 5 职业 Warrior 打破 `MAX_CLASS = 4`；
   - 超越技能、技能预设、装备强化转移、Season Pass 打破 `STRUCT_ITEM (8 B)`、`STRUCT_MOB (1,040 B)`、`STRUCT_ACCOUNTFILE (8,792 B)` 固定字节布局；
   - 一旦改动上述结构体，必须同时改造客户端与服务端，**原 7.69 Windows/WASM 二进制协议兼容性即自然终结**。
3. **现代化参考实现已就绪**：
   - `~/workspace/wyd-research/w2pp-OpenWYD`（`187d219`）已验证 **Go + PostgreSQL（33 个 SQL Migrations）+ gRPC/Protobuf** 承载 WYD 服务端领域模型的工程可行性。

### 2.2 待补证外部输入（明确标记，不编造结论）
- **Task 6 Step 5 合法 WYD M 客户端二进制对比**：因本地尚未提供合法获取的 WYD M 官方 Windows/Android 客户端目录，尚未直接观测 WYD M 磁盘资产是否已彻底切换至 Unity/Unreal 或保留了扩展版 `.wys`/`.wyt`/`.msh`。
- 对比工具 `tools/research/compare_asset_formats.py` 已通过 7/7 TDD 单测与 8,547 文件实树验证；一旦提供 `--target-dir`，可在 **1 分钟内** 补齐最后一块实证拼图并复核以下决策是否需要微调。

---

## 3. 路线 A vs 路线 B 架构决策评估表

| 评估维度 | 路线 A：在 OpenWyd 7.69 上渐进改造 | 路线 B：以 7.69 为规格参考新建现代核心（Go/PG 服务端 + 现代跨端客户端） |
| --- | --- | --- |
| **适用前提** | 仅当合法 WYD M 客户端实测证实仍高度复用 7.69 原生资源格式且允许继续背负 C++ DX9/WASM + 8,792B 结构体包袱 | WYD M 需完整承载第 5 职业、超越技能、技能预设、装备转移、赛季服/Season Pass，且面向 Web + 移动端长期演进 |
| **近期可见产出（1~3 个月）** | **快**：可直接基于现有 Docker/WASM 栈做局部玩法调优与 7.69 体验演示 | **中**：首月聚焦核心框架、协议网关与 PostgreSQL Schema，短期视觉演示仍由 OpenWyd 7.69 承担 |
| **中长期工期（6~18 个月）** | **极高且不可控**：修改 `MAX_CLASS=4` / `STRUCT_ITEM=8B` / `STRUCT_ACCOUNTFILE=8792B` 会引发 C++ 客户端（17,237 行 D3D9 兼容层 + 114 个 `.cpp`）与 C++ 服务端雪崩式内存越界与回归 | **可控且线性**：Go/PostgreSQL 清晰分层、单元测试/迁移自动化，新增 Warrior/技能预设/赛季服均为标准表+Protobuf 扩展 |
| **7.69 资产与逻辑复用度** | 直接复用全部 7.69 C++ 运行时与资产（但首屏 191MB Brotli 难以瘦身至移动端标准） | 复用 **7.69 玩法公式、地图数据（`HeightMap`/`AttributeMap`）、数值表（`ItemList.csv`/`MountData.csv`/`SkillData.csv`）及资产解码规格（`.msh`/`.msa`/`.bon`/`.ani`/`.wys`/`.wyt` -> 现代 glTF/KTX2 管线）** |
| **安全与并发可靠性** | **差**：纯文件存储存在交易复制/崩溃撕裂风险；无原生移动端触控 UI 架构 | **优**：ACID 事务、Argon2id 认证、WSS/TLS + Protobuf、水平扩展网关、按需流式分片加载 |
| **对阶段 04~07 的具体影响** | 阶段 04 强耦合 C++ 遗留代码；阶段 05 仍需推倒重写 `DBSrv`；阶段 06 难以适配 iOS/Android 触控与包体限制 | **阶段 04**：以 7.69 实测环境为“行为黄金标准”冻结玩法规格；**阶段 05**：直接落地 Go + PostgreSQL + Redis + Protobuf 新服务端（保留 7.69 Codec 适配器支持双端验证）；**阶段 06**：基于导出管线（glTF/KTX2）构建现代跨端客户端（Web/移动端）或渐进替换 WASM 客户端；**阶段 07**：标准 K8s/Docker 灰度发布与压测 |

---

## 4. 阶段 03 架构决策推荐与闸门签字

### 4.1 推荐结论：**选定路线 B 为主干演进架构，同时保留路线 A（OpenWyd 7.69）作为只读活体规格与双端校验基线**

**核心理由：**
1. 即使在尚未拆解 WYD M 客户端二进制的前提下，仅依据官方公开玩法差异（**第 5 职业 Warrior、超越技能、技能预设、装备属性转移、赛季服/Season Pass**）与阶段 01~03 源码实证（`MAX_CLASS=4`、`STRUCT_ITEM=8B`、`STRUCT_ACCOUNTFILE=8792B` 纯文件覆写、`191.5 MB` WASM 传输体积），即可判定：**在 7.69 C++ 裸结构体与纯文件架构上硬改 WYD M 完整玩法的维护成本远高于新建现代核心**。
2. 保留当前已验证跑通的 **OpenWyd 7.69 全栈**（`docker compose up` + Playwright 自动化冒烟）作为“行为参照系 + 资产导出源”，可在阶段 05 先实现 **7.69 协议兼容层（Codec Adapter）**，让现有 OpenWyd 7.69 Web 客户端直接连入新 Go + PostgreSQL 服务端完成端到端验收，实现**平滑过渡、零断档**。
3. **条件性复核触发器**：若后续获得合法 WYD M 官方客户端并通过 `tools/research/compare_asset_formats.py` 发现其仍直接沿用 7.69 原生 `.msh`/`.wys` 资产格式，则阶段 06 资产导入管线可直接复用 7.69 解码器而无需重写，进一步缩短路线 B 工期；若证实其为全新 Unity/Unreal 资产，则更加印证路线 B 的必要性。

### 4.2 解锁后续子计划（Gate Sign-Off）
| 闸门检查项 | 状态 | 备注 |
| --- | --- | --- |
| 阶段 01 可运行基线与自动化冒烟护栏 | **通过** | Linux ASan、Docker 全栈、`wsproxy` 4/4、双 Playwright 冒烟 `glErrorTotal=0` |
| 阶段 02 7.69 资产格式规格与自动化对比工具 | **通过（待外部客户端输入补跑 Step 5）** | 5 大类字节级规格完成；`compare_asset_formats.py` 7/7 单测通过 |
| 阶段 03 7.69 核心协议规范与 `DBSrv` 持久化剖析 | **通过** | 39 个结构体/37 个 Opcode 编译实测 + PostgreSQL 映射草案完成 |
| 推荐架构路线 | 路线 B（原评估推荐） | 已由项目负责人评审 |
| **最终签字采纳路线** | **路线 A（直接在现有 OpenWyd C++ 服务端/客户端上原地修改扩展 WYD M 玩法，配合 Phase 05 PostgreSQL/Go 渐进现代化）** | **已签字生效（2026-12-11）** |
| **确定实施顺序** | **`Phase 05 (Server/PG+Go) → Phase 04 (Gameplay) → Phase 06 (Client)`（Phase 07 已移除/暂缓，仅支持 Docker 与 `docker compose`）** | 全部活跃阶段（01–06）已完成并通过全栈自动化与实机浏览器验收 |
| **子计划文档** | `2026-12-11-phase05-server.md`（DONE）、`2026-12-11-phase04-gameplay.md`（DONE）、`2026-12-11-phase06-client.md`（DONE）；`2026-12-11-phase07-deployment.md`（已移除/归档） | 统一以 `docker compose -f compose.yaml -f compose.postgres.yaml -f compose.override.yaml up -d` 启动运行 |
