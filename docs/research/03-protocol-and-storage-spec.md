# 阶段 03：OpenWyd 7.69 网络协议与服务端存储规格基准

**验证基线：** `Servidor/Source/Code/Basedef.h`、`Servidor/Source/Code/CPSock.{h,cpp}`、`Projects/TMProject/CPSock.cpp`、`Servidor/Source/Compat/layout_asserts.cpp`
**对照参考：** `~/workspace/wyd-research/w2pp-OpenWYD`（`187d219`，7640 C++ 源码 + Go 1.26 现代化重写）
**验证日期：** 2026-12-11
**关联计划：** `docs/superpowers/plans/2026-12-11-openwyd-wydm-roadmap.md`

---

## 1. 传输层、帧头与加解密机制

### 1.1 网络拓扑与传输透传
- 运行拓扑：`Browser WASM -> nginx (/ws) -> wsproxy (8282) -> tmsrv (8281) -> dbsrv (7514)`。
- `wsproxy`（`webclient/server/wyd_tcp_proxy.py`）为纯字节透明代理，不解析游戏包体；其 `TransportTrace` 按设计仅记录方向、字节长度与 SHA-256（不落盘明文载荷）。动态字节级核对需结合 `tmsrv` 编译宏 `-D_PACKET_DEBUG=1`（`BASE_CheckPacket`）或本地环回抓包。
- 实测握手验证（Task 3 `playwright_live_login_smoke.mjs`）：客户端经 `/ws?host=tmsrv&port=8281` 发送 240 B（含 4B `INITCODE` + `MSG_AccountLogin` 116B 等，最后发包 Opcode = `525` = `0x020D`），接收 2,272 B 并进入选角界面。

### 1.2 连接握手魔数与 12 字节通用包头（`HEADER` / `MSG_STANDARD`）
- **首包握手魔数**：`INITCODE = 0x1F11F311`（4B Little-Endian，`CPSock.h:22`）。客户端建连后必须先发送 4 字节 `INITCODE`，服务端在 `CPSock::ReadMessage` 校验不符则断链。
- **单包上限**：`MAX_MESSAGE_SIZE = 8192` B；收发缓冲区各 `128 KB`（`CPSock.h:17-20`）。
- **12 字节帧头**（`layout_asserts.cpp:8-9` 强制锁定 `sizeof(HEADER) == 12`）：

| 偏移 | 类型 | 字段 | 说明 |
| ---: | --- | --- | --- |
| `0..1` | `short` (2B) | `Size` | 整包字节长度（含 12B 包头，范围 `[12, 8192]`） |
| `2` | `char` (1B) | `KeyWord` | 随机密钥索引 `iKeyWord = rand() % 256`（明文发送） |
| `3` | `char` (1B) | `CheckSum` | 校验和 `Sum2 - Sum1`（明文发送） |
| `4..5` | `short` (2B) | `Type` | 协议号（低 8 位为编号，高字节为路由标志位 `FLAG_*`） |
| `6..7` | `short` (2B) | `ID` | 连接/实体索引（`ClientID` / `MobID`） |
| `8..11` | `unsigned int` (4B) | `ClientTick` | 发送端时间戳 `CurrentTime` |

- **路由标志位（`Basedef.h:1372-1381`）**：
  - `FLAG_GAME2CLIENT = 0x0100`、`FLAG_CLIENT2GAME = 0x0200`
  - `FLAG_DB2GAME = 0x0400`、`FLAG_GAME2DB = 0x0800`
  - `FLAG_DB2NP = 0x1000`、`FLAG_NP2DB = 0x2000`、`FLAG_NEW = 0x4000`

### 1.3 流式混淆加解密与校验算法（`CPSock.cpp:38-55, 448-490, 559-610`）
- **共享查表**：`unsigned char pKeyWord[512]`（已交叉核对：`Projects/TMProject/CPSock.cpp:435`、`Servidor/Source/Code/CPSock.cpp:39`、`w2pp-OpenWYD/Source/Code/CPSock.cpp:30` **三端逐字节完全一致**）。
- **加密范围**：仅对偏移 `i = 4 .. Size - 1` 加密（前 4 字节 `Size/KeyWord/CheckSum` 明文）；初始偏移 `pos = pKeyWord[iKeyWord * 2]`，每字节递增 `pos++`：
  - `Trans = pKeyWord[(pos % 256) * 2 + 1]`
  - `mod = i & 3`：
    - `mod == 0`：`enc[i] = raw[i] + (Trans << 1)`
    - `mod == 1`：`enc[i] = raw[i] - (Trans >> 3)`
    - `mod == 2`：`enc[i] = raw[i] + (Trans << 2)`
    - `mod == 3`：`enc[i] = raw[i] - (Trans >> 5)`
  - `CheckSum = (sum(enc[4..]) - sum(raw[4..])) & 0xFF`。
- **安全评估**：该算法为历史固定表对称混淆（无前向保密、无抗重放、密钥空间仅 256 种），仅用于保持 7.69 原生客户端兼容；面向公网 Web/移动端必须由 TLS/WSS（或阶段 05 新网关加密通道）保护。

---

## 2. 7.69 核心协议封包清单与 C++ 字节长度表

> 以下全部 `Opcode` 与 `sizeof(...)` 均在当前分支经 GCC 13（`-std=c++17 -fsigned-char -fexec-charset=WINDOWS-1252`）针对 `Servidor/Source/Code/Basedef.h` 实编译测算，非估算值。全库 `Basedef.h` 共定义 **200 个 `_MSG_*` 协议常量** 与 **109 个 `struct MSG_*` 封包结构体**。

### 2.1 认证与安全链路
| 协议名 | Opcode (Hex / Dec) | 方向 | 结构体与实测字节长 | 关键说明 |
| --- | --- | --- | --- | --- |
| `_MSG_AccountLogin` | `0x020D` (525) | C → TM | `MSG_AccountLogin` (**116 B**) | 含账密、`ClientVersion`（客户端发 `1758`，服务端 `APP_VERSION=1059`，当前 `TMSrv/_MSG_AccountLogin.cpp:25` 已注释版本比对）、`AdapterName[4]`；另定义扩展结构 `MSG_AccountLogin_HWID` |
| `_MSG_DBAccountLogin` | `0x0803` (2051) | TM → DB | `MSG_AccountLogin` (**116 B**) | `TMSrv` 转发登录校验至 `DBSrv` |
| `_MSG_CNFAccountLogin` | `0x010A` (266) | TM → C | `MSG_DBCNFAccountLogin` (**1,992 B**) | 返回 `STRUCT_SELCHAR`（4 角色槽外观/等级/装备）、仓库 120 格、金币与账号信息 |
| `_MSG_AccountSecure` | `0x0FDE` (4062) | 双向 | `MSG_AccountSecure` (**32 B**) | 6 位数字二级密码（`NumericToken[6]`）校验与修改 |

### 2.2 角色生命周期与持久化链路
| 协议名 | Opcode (Hex / Dec) | 方向 | 结构体与实测字节长 | 关键说明 |
| --- | --- | --- | --- | --- |
| `_MSG_CreateCharacter` | `0x020F` (527) | C → TM | `MSG_CreateCharacter` (**48 B**) | `Slot`、`MobName[16]`、`MobClass`（`0..3`，受 `MAX_CLASS=4` 限制）、`isDivina`/计时器 |
| `_MSG_CNFNewCharacter` | `0x0110` (272) | TM → C | `MSG_CNFNewCharacter` (**920 B**) | 返回刷新后的 `STRUCT_SELCHAR` |
| `_MSG_DeleteCharacter` | `0x0211` (529) | C → TM | `MSG_DeleteCharacter` (**44 B**) | `Slot`、`MobName[16]`、`Password[12]` |
| `_MSG_CharacterLogin` | `0x0213` (531) | C → TM | `MSG_CharacterLogin` (**20 B**) | `Slot`、`Force` |
| `_MSG_CNFCharacterLogin` | `0x0114` (276) | TM → C | `MSG_CNFCharacterLogin` (**1,728 B**) | 含出生坐标 `PosX/Y`、完整 `STRUCT_MOB`（**1,040 B**）、`ShortSkill[16]`、`STRUCT_EXT1`（32 Buff）与 `STRUCT_EXT2`（双副职 `SubClass[2]` 等） |
| `_MSG_CharacterLogout` | `0x0215` (533) | C → TM | `MSG_STANDARD` (**12 B**) | 退回选角界面 |
| `_MSG_DBSaveMob` | `0x0807` (2055) | TM → DB | `MSG_DBSaveMob` (**2,936 B**) | 定时/关键事件将 `STRUCT_MOB` + `Cargo` + `Affect` + `STRUCT_MOBExtra`（552 B）同步落盘 |
| `_MSG_SavingQuit` | `0x0806` (2054) | TM → DB | `MSG_SavingQuit` (**2,960 B**) | 下线最终存档并释放 `DBSrv` 登录锁 |

### 2.3 场景视野与移动同步链路
| 协议名 | Opcode (Hex / Dec) | 方向 | 结构体与实测字节长 | 关键说明 |
| --- | --- | --- | --- | --- |
| `_MSG_CreateMob` | `0x0364` (868) | TM ↔ C | `MSG_CreateMob` (**236 B**) | 视野广播角色/NPC/怪物：`PosX/Y`、`MobID`、`Equip[18]`、`Affect[32]`、`STRUCT_SCORE`（48 B）、`Equip2[18]`（精炼/发光码）、`Nick[26]` |
| `_MSG_RemoveMob` | `0x0165` (357) | TM → C | `MSG_RemoveMob` (**16 B**) | `RemoveType`（`0` 离视野、`1` 死亡、`2` 登出） |
| `_MSG_Action` / `Action2` / `Action3` | `0x036C` / `0x0366` / `0x0368` | TM ↔ C | `MSG_Action` (**52 B**) | `PosX/Y`、`Effect`（`0` 行走 / `1` 瞬移）、`Speed`、`Route[24]` 寻路步进、`TargetX/Y` |
| `_MSG_Motion` | `0x036A` (874) | TM ↔ C | `MSG_Motion` (**20 B**) | 表情/站坐/交互动作广播 |
| `_MSG_ReqTeleport` | `0x0290` (656) | C → TM | `MSG_STANDARD` (**12 B**) | 传送点请求 |

### 2.4 战斗、技能与属性同步链路
| 协议名 | Opcode (Hex / Dec) | 方向 | 结构体与实测字节长 | 关键说明 |
| --- | --- | --- | --- | --- |
| `_MSG_Attack` | `0x0367` (871) | TM ↔ C | `MSG_Attack` (**168 B**) | 群体技能/多目标攻击：`Pos/Target`、`AttackerID`、`SkillIndex`、`ReqMp`、`STRUCT_DAM Dam[13]` |
| `_MSG_AttackOne` | `0x039D` (925) | TM ↔ C | `MSG_AttackOne` (**68 B**) | 单体普攻/技能（`#pragma pack(push, 1)`，`Dam[1]`） |
| `_MSG_AttackTwo` | `0x039E` (926) | TM ↔ C | `MSG_AttackTwo` (**80 B**) | 双目标攻击（`Dam[2]`） |
| `_MSG_SetHpMp` | `0x0181` (385) | TM → C | `MSG_SetHpMp` (**28 B**) | 血蓝实时刷新（`Hp/Mp/ReqHp/ReqMp`） |
| `_MSG_UpdateScore` | `0x0336` (822) | TM ↔ C | `MSG_UpdateScore` (**147 B**) | 角色全量攻防属性、抗性、暴击与 Buff 状态同步 |

### 2.5 物品、18 装备槽、坐骑、交易与公会/组队链路
| 协议名 | Opcode (Hex / Dec) | 方向 | 结构体与实测字节长 | 关键说明 |
| --- | --- | --- | --- | --- |
| `_MSG_UpdateEquip` | `0x036B` (875) | TM ↔ C | `MSG_UpdateEquip` (**68 B**) | 广播外观变更：`Equip[18]`（36 B）+ `AnctCode[18]`（18 B） |
| `_MSG_UseItem` | `0x0373` (883) | TM ↔ C | `MSG_UseItem` (**36 B**) | 消耗品、强化石、回城卷、坐骑饲料/装备等通用触发入口 |
| `_MSG_TradingItem` | `0x0376` (886) | TM ↔ C | `MSG_SwapItem` (**20 B**) | 背包/装备/仓库之间移动与穿脱物品（含坐骑槽 `Equip[14]` 等） |
| `_MSG_CreateItem` / `_MSG_GetItem` / `_MSG_DropItem` | `0x026E` / `0x0270` / `0x0272` | C/TM | **32 B / 28 B / 32 B** | 地面掉落物生成、拾取、丢弃 |
| `_MSG_Buy` / `_MSG_Sell` / `_MSG_Trade` | `0x0379` / `0x037A` / `0x0383` | TM ↔ C | **24 B / 20 B / 156 B** | NPC 商店买卖与玩家点对点交易 |
| `_MSG_GuildInfo` / `_MSG_GuildAlly` / `_MSG_War` | `0x0E13` / `0x0E12` / `0x0E0E` | 全链路 | **76 B / 20 B / 20 B** | 公会资料（`STRUCT_GUILDINFO`）、同盟与宣战（经 `DBSrv` 跨服广播） |
| `_MSG_CNFAddParty` | `0x037D` (893) | TM ↔ C | `MSG_CNFAddParty` (**40 B**) | 组队成员加入与血量同步 |

---

## 3. 与 `w2pp-OpenWYD`（7640）协议与架构演进对照

| 维度 | `w2pp-OpenWYD`（7640 基线） | `OpenWyd`（7.69.2 基线） | 对阶段 05（现代化服务端）的影响 |
| --- | --- | --- | --- |
| 传输加解密 | `INITCODE=0x1F11F311` + 相同 512B `pKeyWord` | **完全一致** | 可直接复用同一编解码模块（Codec） |
| 版本号常量 | `APP_VERSION = 7640` | 服务端 `APP_VERSION = 1059`、客户端发 `1758`（服务端暂时放行） | 阶段 05 网关需支持可配置版本号白名单与协议协商 |
| 装备槽位 `MAX_EQUIP` | **16** | **18**（新增 2 个扩展槽） | 直接改变 `STRUCT_MOB`、`MSG_CreateMob`、`MSG_UpdateEquip`、`MSG_CNFCharacterLogin`、`STRUCT_ACCOUNTFILE` 布局，**7640 与 769 协议不可直接互通** |
| 技能位图 `LearnedSkill` | 单 `long`（32 bit） | `unsigned int Learned[2]`（64 bit） | 7.69 支持扩展技能与 Soul 标志（`Learned[0] & 0x40000000`） |
| 职业上限 `MAX_CLASS` | **4**（TK/FM/BM/HT） | **4**（TK/FM/BM/HT） | **与 WYD M 5 职业（新增 Warrior）存在底层结构冲突**，无法在不破坏 7.69 二进制兼容的前提下原位扩容 |
| 现代化服务端参考实现 | 已包含 Go 1.26 + `pgx/v5`（PostgreSQL）+ gRPC/Protobuf + **33 个 SQL Migration**（`internal/migrations/` 含 `guild_system`、`kefra_state`、`nightmare_entries`、`save_celestial`） | 当前仍为 C++17 Linux 无头 `tmsrv`/`dbsrv` + 纯文件持久化 | `w2pp-OpenWYD` 的 Go + PostgreSQL 分层与迁移设计可直接作为阶段 05 架构蓝本，但需适配 7.69（18 槽位）与 WYD M 扩展模型 |

---

## 4. `DBSrv` 纯文件持久化模型与状态边界（Task 8）

> **重要实测纠正**：经源码核查，`Servidor/Source/Code/DBSrv/Sqlite_Connect.cpp` 内所有函数（`openDB`、`insertData` 等）均为空实现并返回 `0`，`Servidor/Source/Compat/sqlite3.h` 仅含 `#pragma once`。当前 `DBSrv` 为 **100% 纯文件系统持久化**，未启用任何嵌入式或外部关系型数据库。

### 4.1 落盘文件目录与二进制布局盘点
| 存储实体 | 磁盘路径（相对 `DBSrv` 工作目录） | 格式与字节大小 | 源码位置 | 关键限制 |
| --- | --- | --- | --- | --- |
| 账号主档（含 4 角色+仓库+副职+Buff） | `./account/<FirstKey>/<UPPER_ACC>` | 定长二进制 `STRUCT_ACCOUNTFILE` = **8,792 B**（`layout_asserts.cpp:13` 强制断言） | `CFileDB.cpp:2932, 3060` | 直接 `_write`/`_read` 裸内存结构体；**明文口令**存储于 `Info.AccountPass`；无原子 rename（原位覆盖写存在崩溃撕裂风险） |
| 角色名反查索引 | `./char/<FirstKey>/<UPPER_CHAR>` | 定长 `ACCOUNTNAME_LENGTH`（16 B）文本，内容为所属账号名 | `CFileDB.cpp:2770, 2845` | 依赖文件名唯一性实现全局重名校验；过滤 Windows 保留名 `COM0..9` / `LPT0..9` |
| 角色胶囊存档 | `./capsule/<Index>` | 原始二进制角色切片（`STRUCT_MOB` + `STRUCT_MOBExtra`） | `CFileDB.cpp:2158-2448` | 仅靠自增整型文件名管理，无事务回滚 |
| 初始职业模板 | `./BaseMob/{TK,FM,BM,HT}` | 4 个独立二进制 `STRUCT_MOB` 模板 | `DBSrv/Server.cpp:492-554` | **硬编码 4 职业（`MAX_CLASS=4`）**，新增第 5 职业 Warrior 需同时改动模板读取、建角逻辑与所有结构体 |
| 全局公会表 | `../../Common/GuildInfo` | 定长数组 `STRUCT_GUILDINFO[65536]` = **3,932,160 B**（60 B × 65,536） | `CReadFiles.cpp:32`、`CFileDB.cpp:748` | 每次公会变更触发整表重写 |
| 排行榜快照 | `../../Common/Ranking.txt` | 文本快照 | `CRanking.cpp:86-114`、`CReadFiles.cpp:41` | `DBSrv` 启动时**全量递归扫描 `./account/*`** 构建内存榜单，账号规模扩大后启动时间线性恶化 |
| 文件投递队列（Web/运营互通） | `../../Common/{ImportItem,ImportUser,ImportDonate,update}/*` | 文本批处理文件 | `CReadFiles.cpp:25-39` | 轮询目录消费并移动失败文件，无幂等键与分布式锁 |
| 审计与统计日志 | `./Log/DB_*.txt`、`./DayLog/{EXP,ITEM}_DB_*.txt`、`../../Common/data%02d.csv` | 文本 / CSV | `DBSrv/Server.cpp:2209-2401`、`CReadFiles.cpp:23` | 仍残留 Windows 硬编码导出路径（`S:/export/account%d/%s`、`C:/xampp/htdocs/serv%02d.htm`） |

### 4.2 `STRUCT_ACCOUNTFILE`（8,792 B）内存边界与核心结构体尺寸
- `STRUCT_ACCOUNTINFO Info`：**216 B**（账号名、密码、实名/邮箱/手机、6 位二级密码 `NumericToken[6]`、`Year`/`YearDay`）
- `STRUCT_MOB Char[4]`：**4 × 1,040 B = 4,160 B**（每角色固定 `Equip[18]`（`MAX_EQUIP=18`）、`Carry[64]`、`Learned[2]`、`BaseScore/CurrentScore`（各 48 B）、`SkillBar[4]`、`dummy[212]`）
- `STRUCT_ITEM Cargo[120]`：**120 × 8 B = 960 B** + 仓库金币 `int Coin`（4 B）
- `ShortSkill[4][16]`（64 B）+ `affect[4][32]`（Buff 数组）+ `mobExtra[4]`（**4 × 552 B = 2,208 B**，存 Arch/Celestial/SubClass 进阶、Soul、任务进度）
- 账号扩展区：`Donate`、`PartyPassword[6]`、`VemProEternal`、`TempKey[52]`、`ReceivedItem`、`QuestDiaria`、`BlockPass`、`IsBlocked`。

### 4.3 `TMSrv ↔ DBSrv ↔ 磁盘` 状态流转与写盘触发时机
```text
[Client] ──TCP/WS──▶ [TMSrv (权威实时内存态)] ──TCP:7514──▶ [DBSrv (会话锁 + 内存数组 pAccountList[MAX_DBACCOUNT])] ──_open/_write──▶ [./account/* & ./char/* & Common/GuildInfo]
```
- **权威边界**：玩家在线期间，位置/血蓝/战斗/背包变更均在 `TMSrv` 内存态执行；`DBSrv` 负责“全局单点登录锁（`pAccountList[Idx].Login`）”与持久化落盘。
- **`DBWriteAccount` 实测写盘触发点（`CFileDB.cpp` 共 14 处调用）**：
  1. 账号新建/密码更新/二级密码变更（`_MSG_DBNewAccount`、`_MSG_AccountSecure`）
  2. 登录初始化/首次登录修复（`_MSG_DBAccountLogin`）
  3. 角色创建/删除/转生 Arch（`_MSG_DBCreateCharacter`、`_MSG_DBDeleteCharacter`、`_MSG_DBCreateArchCharacter`）
  4. 周期与关键事件存档（`_MSG_DBSaveMob`，2,936 B）及下线最终存档（`_MSG_SavingQuit`，2,960 B）
  5. 角色装入/取出胶囊（`_MSG_DBPutInCapsule`、`_MSG_DBOutCapsule`）。
- **核心并发/可靠性缺陷**：
  - 单文件整块覆写（非 WAL/非事务），双进程或多服并发写同一账号或主机掉电易损坏 8,792 B 文件；
  - 物品流转（交易/掉落/邮箱）跨两份独立账号文件，无 ACID 事务，异常宕机存在**复制/吞装备风险**；
  - 无法按条件检索（如查全服某件装备、跨服排行榜、赛季服数据隔离）。

### 4.4 向 PostgreSQL 迁移的初步表结构映射草案（阶段 05 输入）

> 结合 `OpenWyd` 7.69 实体与 `w2pp-OpenWYD`（`internal/migrations/0001..0033`）经验，并预留 WYD M 扩展字段（第 5 职业、技能预设、赛季服）：

| PostgreSQL 核心表 | 来源 7.69 结构体/文件 | 关键列设计要点 | 演进增益（对比纯文件） |
| --- | --- | --- | --- |
| `accounts` | `STRUCT_ACCOUNTINFO` + `STRUCT_ACCOUNTFILE` 账号区 | `id (BIGSERIAL PK)`, `username (CITEXT UNIQUE)`, `password_hash (Argon2id/bcrypt)`, `numeric_token_hash`, `donate_balance`, `storage_coin`, `is_blocked`, `created_at`, `updated_at` | 彻底消除明文口令与文件名大小写/保留名限制 |
| `characters` | `STRUCT_MOB` + `STRUCT_MOBExtra` + `./char/*` | `id (BIGSERIAL PK)`, `account_id (FK)`, `server_id`, `slot (SMALLINT)`, `name (CITEXT UNIQUE)`, `class_id (SMALLINT, 解除 MAX_CLASS=4)`, `class_master`, `level`, `exp (BIGINT)`, `coin (BIGINT)`, `pos_x/y`, `base_score (JSONB/列)`, `current_score`, `learned_skills (BIGINT/JSONB)`, `mob_extra (JSONB)`, `deleted_at` | 支持第 5 职业 Warrior、灵活扩展槽位与软删除 |
| `character_items` | `STRUCT_MOB.Equip[18]` + `Carry[64]` + `Cargo[120]` | `id (BIGSERIAL PK)`, `owner_type (equip/carry/cargo/mail)`, `owner_id`, `slot`, `item_index`, `ef1/efv1..ef3/efv3`, `enhance_level`, `expires_at`, `extra_attrs (JSONB)` | 独立物品行 + 事务转移彻底消除交易复制/吞物风险；支持 WYD M 装备继承/强化扩展属性 |
| `character_affects` | `STRUCT_ACCOUNTFILE.affect[4][32]` | `character_id (FK)`, `slot`, `affect_type`, `value`, `level`, `remaining_ms` | 可突破 32 个 Buff 上限，支持精准持久化 |
| `character_skill_presets` | `ShortSkill[4][16]`（扩展） | `character_id (FK)`, `preset_index`, `name`, `hotbar_slots (JSONB)`, `is_active` | 直接支撑 WYD M **技能预设（Skill Presets）**与超越技能 |
| `guilds` & `guild_members` & `guild_relations` | `Common/GuildInfo` + `g_pGuildWar`/`g_pGuildAlly` | `guild_id`, `name`, `clan`, `fame`, `level`, `leader_char_id`, 关系表（同盟/宣战/攻城战归属） | 消除 3.9 MB 整表覆写，原生支持公会战/王国战/攻城战审计 |
| `rankings` & `season_progress` | `Common/Ranking.txt`（新增赛季域） | 定时/触发器维护的榜单索引表 + 赛季服/Season Pass 进度表 | 启动零扫盘（取代 O(N) `./account/*` 遍历），原生支持 WYD M 赛季服 |
| `item_audit_logs` | `DayLog/ITEM_DB_*.txt` + `ImportItem` | `event_id (UUID)`, `actor_id`, `action`, `item_snapshot (JSONB)`, `idempotency_key (UNIQUE)` | 实现运营发放幂等与经济防刷全链路审计 |
