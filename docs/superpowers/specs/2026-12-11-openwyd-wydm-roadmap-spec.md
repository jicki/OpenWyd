# OpenWyd 7.69 → WYD M 研究与演进总规格书（Spec）

**日期：** 2026-12-11
**基线仓库：** `alanpetry/OpenWyd`（WYD 7.69 / 769.2 系列）
**目标参照：** 官方 WYD M（iOS `1.0.420` / Android `kr.co.wydm.wydw` / 官方 Windows 客户端及官方英文系统手册）

---

## 1. 背景与定位

本项目以 **WYD 7.69 / 769.2（OpenWyd）** 作为工程研究基线，分阶段完成可运行验证、资产与协议对照、玩法系统演进、服务端现代化、客户端跨平台化及生产部署体系建设。

**重要前提：**
- 选择 7.69 是基于源码完整度、跨平台能力（WASM/WebGL2 + Linux 服务端）与工程价值的理性选型，**不预设** WYD M 直接源自 7.69 或与其网络协议二进制兼容。
- 阶段 01~03 的核心产出是**用实测证据验证继承程度与差异边界**，而非过早修改核心玩法或盲目重写 Go/移动端。

---

## 2. 现有基线核对（OpenWyd 实测）

- **客户端源码**：`Projects/TMProject/`（253 个 C++ 文件，已包含 `v769.2` 适配、18 装备槽、`MountData`、`Mission`、`Lang.txt`）。
- **WASM / WebGL2 兼容层**：`webclient/client-wasm/compat/`（核心 `win32_emscripten_stubs.cpp` 约 17,237 行），支持 **Optimized**（WebGL2 全视口、60Hz 固定逻辑模拟 + 高刷呈现、Tahoma 字体光栅化、HD 纹理管线）与 **Legacy**（800×600 保真对比）双模式。
- **Linux 无头服务端**：`Servidor/`（CMake C++17 构建 `tmsrv` 与 `dbsrv`，含 `layout_asserts.cpp` 静态布局断言，支持 ASan/UBSan）。
  - 当前关键常量（`Servidor/Source/Code/Basedef.h`）：`APP_VERSION = 1059`、`MAX_EQUIP = 18`、`MAX_CLASS = 4`、`MAX_CLASSMASTER = 4`。
  - 当前持久化：`DBSrv` 实际为 **100% 纯文件存储**（`CFileDB.cpp` / `CReadFiles.cpp` / `CRanking.cpp`）；仓库中的 `Sqlite_Connect.cpp` 全部为返回 `0` 的空桩函数，Linux 兼容头 `Servidor/Source/Compat/sqlite3.h` 仅为 `#pragma once`。
- **全栈容器编排**：`compose.yaml` + `compose.override.yaml`（`dbsrv:7514` ← `tmsrv:8281` ← `wsproxy:8282` ← `web:8080`，默认账号 `ADMIN`/`admin`）。
- **辅助参考仓库（独立目录存放，不与主仓库混并）**：
  - `xiaoseqq/TMProject2GlobalClient`（769.2 客户端参考）
  - `Jean1dev/w2pp-OpenWYD`（7640 协议 / 7662 Build Go 服务端参考）

---

## 3. 目标与非目标

### 目标（Goals）
1. **01 BASELINE**：本机可重复编译并运行 Linux 服务端 + Docker 全栈 + 自动化回归验证，形成《实测缺口清单》。
2. **02 ASSETS**：沉淀 7.69 资产与配置表格式规格，并与合法获取的 WYD M 官方客户端（优先 Windows 版）完成格式差异对比。
3. **03 COMPATIBILITY**：梳理 7.69 协议包与持久化 Schema，对照 WYD M 官方手册与客户端完成兼容性分析与架构决策闸门（Go/No-Go）。
4. **04 GAMEPLAY**：按 WYD M 官方系统手册规划并实现第五职业（Warrior）、超越技能、装备强化/属性转移、技能预设、副本（Nightmare/Kefra/Royal Arena）、王国战/攻城战及赛季系统。
5. **05 SERVER**：渐进实现存储层 PostgreSQL 化与 Go 模块化游戏服务。
6. **06 CLIENT**：实现跨平台桌面端与原创移动端 UI / 触屏操控（Android、iOS、Windows、macOS）。
7. **07 DEPLOYMENT**：建立 Docker 多架构、Kubernetes、VictoriaMetrics 与 Grafana 生产部署与可观测性体系。

### 非目标（Non-Goals）
- 第一阶段不直接进行 Go 服务端重写或 Unity/移动端客户端重写。
- 不在缺乏官方参考验证的情况下用手工近似替代 OpenWyd 原版渲染路径、UI 布局或游戏逻辑。
- 不直接把多版本第三方仓库代码粗暴合并进主分支。

---

## 4. 全局约束与合规要求

1. **构建与二进制布局约束**：Linux 服务端编译依赖 `-finput-charset=UTF-8 -fexec-charset=WINDOWS-1252 -fsigned-char`，且必须通过 `layout_asserts.cpp` 全部 `static_assert`，拒绝大端目标。
2. **渲染质量底线**：所有 OpenWyd 客户端改动必须保持 `glErrorTotal = 0`，且视觉改动必须配合截图核对，不可只依赖指标。
3. **协议与源码边界**：在阶段 03 架构决策前，不破坏 7.69 客户端与服务端之间的原生协议兼容性。
4. **合规与版权边界**：OpenWyd 自研修改遵循 GPL-3.0+，商业客户端素材与第三方历史代码版权归原权利人所有；所有 WYD M 客户端对照必须基于合法获取的客户端与本地授权测试环境，移动端 UI 与新增系统需原创实现。

---

## 5. 架构决策闸门（阶段 03 末）

在完成 01~03 阶段实测后，基于真实数据二选一进入 04~07：
- **路线 A（渐进演进 OpenWyd）**：继续以 OpenWyd 为主干，补齐客户端剩余对等项后，按 `DBSrv→PostgreSQL` → `TMSrv→Go` → `玩法与多端扩展` 顺序平滑替换。
- **路线 B（以 7.69 为规格参考新建现代核心）**：若 WYD M 在引擎/协议/移动端交互上与 7.69 差异过大，冻结 OpenWyd 作为行为参考库，基于阶段 02~03 规格文档独立构建 Go 服务端与跨平台客户端。
