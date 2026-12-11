# 阶段 01：OpenWyd 7.69 可运行基线验证报告

**验证分支：** `feat/wydm-research-roadmap`
**验证日期：** 2026-12-11
**关联计划：** `docs/superpowers/plans/2026-12-11-openwyd-wydm-roadmap.md`

---

## 1. Task 1：Linux 无头服务端（`tmsrv` / `dbsrv`）ASan/UBSan 编译验证

### 1.1 编译环境
- **CMake**：`3.20.0`
- **构建器**：`/usr/local/bin/ninja`
- **编译器**：`g++ (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0`
- **构建参数**：`-G Ninja -DCMAKE_BUILD_TYPE=Debug -DOPENWYD_BUILD_SERVERS=ON -DOPENWYD_SANITIZE=ON`
- **关键编译选项**（来自 `Servidor/CMakeLists.txt`）：`-std=c++17 -finput-charset=UTF-8 -fexec-charset=WINDOWS-1252 -fsigned-char -fsanitize=address,undefined -fno-omit-frame-pointer`

### 1.2 实测发现与兼容修复（GCC 13）
- 官方 `docker/server.Dockerfile` 基于 `debian:bookworm`（GCC 12），本机 Ubuntu 24.04 为 **GCC 13.3**。
- GCC 13 对位于数组初始化列表内或 `else` 之前的 MSVC 专属 `#pragma region` / `#pragma endregion` 报错（`error: '#pragma' is not allowed here`、`error: 'else' without a previous 'if'`）。
- **最小修复**：对 `Servidor/Source/Code/` 下 15 个包含 `#pragma region`/`#pragma endregion` 的源文件（共 700 处）包裹 `#ifdef _MSC_VER ... #endif`，不影响 Visual Studio 代码折叠，零运行时/协议/结构体布局变化。

### 1.3 编译与链接结果
- `cmake` 配置退出码：`0`
- `cmake --build build/linux-asan --parallel`：退出码 `0`（`142/142` 目标全部完成，`layout_asserts.cpp` 全部 `static_assert` 通过）
- 产物与依赖检查：
  - `build/linux-asan/Servidor/dbsrv`：**15 MB**
  - `build/linux-asan/Servidor/tmsrv`：**46 MB**
  - `ldd` 未解析动态库数量：`0`
- 常见非阻塞编译警告摘要：
  - `cc1plus: warning: command-line option '-Wno-pointer-to-int-cast' is valid for C/ObjC but not for C++`（CMake 选项通用配置所致）
  - 少量历史代码 `-Wconversion-null` / `-Wpointer-arith`（如 `MessageBox(..., NULL)`、`sIndex == NULL`）
- `/build/` 已被 `.gitignore` 第 388 行忽略，不入库。

---

## 2. Task 2：Docker 全栈启动与端到端联调验收

### 2.1 构建与启动结果
- **Docker 引擎**：`28.1.1`；**Docker Compose**：`v2.35.1`
- 执行命令：`docker compose down -v && OPENWYD_BUILD_JOBS=$(nproc) docker compose up --build -d`
- 退出码：`0`（完整编译包含 `dbsrv`、`tmsrv`、`wsproxy` 及 Emscripten WASM + Brotli 资产打包的 `web` 镜像，总耗时 7m45s）
- 容器健康状态（`docker compose ps`）：
  - `openwyd-dbsrv-1`：`Up (healthy)`（监听 `7514`）
  - `openwyd-tmsrv-1`：`Up (healthy)`（连接 `dbsrv:7514`，监听 `8281`）
  - `openwyd-wsproxy-1`：`Up`（监听 `0.0.0.0:8282` -> `tmsrv:8281`）
  - `openwyd-web-1`：`Up (healthy)`（监听 `0.0.0.0:8080->80/tcp`）
- 健康检查：`curl -fsS http://127.0.0.1:8080/healthz` 返回 `ok`。

### 2.2 日志核对与已知非阻塞告警
- `dbsrv`：成功启动无头窗体 `DB Server`，读取 `0 ranking entries`；存在非阻塞历史日志 `err,daylog item open fail!!`（缺少当天日志目录/文件）。
- `tmsrv`：成功启动 `Game Server` 并触发 `sys,start server`、世界事件（`Invasao de armia`、`nightmare_arcan`、`Sombra Negra`、`Boss Kirei`）；存在 3 个缺失 NPC 配置文件告警（`Cap.Explor.`、`Diretor_Treina.`、`Chefe_Treina.`）及定时清理 `hp zero mob` 日志，不影响登录与主流程。
- `wsproxy`：稳定监听 `('0.0.0.0', 8282)`，零报错。

### 2.3 重启恢复与核心玩法核对状态
| 验收项 | 当前状态 | 说明 / 缺口 |
| --- | --- | --- |
| 容器健康与 `/healthz` | **通过** | 4 个容器均正常启动，`dbsrv`/`tmsrv`/`web` 为 `healthy` |
| `docker compose restart tmsrv dbsrv` 恢复 | **通过** | 优雅停止并重新拉起，`dbsrv` 与 `tmsrv` 卷数据（`dbsrv-data`/`tmsrv-data`/`common-data`）保留且恢复 `healthy` |
| 浏览器启动 → 选服 → 登录（`ADMIN`/`admin`） | **见 Task 3 自动化实测** | 由 Task 3 Playwright 无头浏览器回归脚本实测并截图留证 |
| Field 地图进入 / 移动 / 视角 / 打怪 / 技能 / 装备 / 坐骑 / 传送 | **待人工交互核对** | 无头自动化环境未覆盖完整人工战斗与坐骑/装备交互链路，需后续人工在 `http://localhost:8080` 补充体验记录 |
