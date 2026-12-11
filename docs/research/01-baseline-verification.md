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
| 浏览器启动 → 选服 → 登录（`ADMIN`/`admin`） | **通过（见 §3.3）** | 由 Task 3 Playwright 无头浏览器回归脚本实测完成，真实握手 `wsproxy -> tmsrv -> dbsrv` 并进入选角界面 |
| Field 地图进入 / 移动 / 视角 / 打怪 / 技能 / 装备 / 坐骑 / 传送 | **Field 渲染已验证 / 深度玩法待人工核对** | `optimized_view_smoke.mjs` 已实测 `TMFieldScene` 3D 场景渲染与状态切换零 GL 错；战斗/坐骑/装备交互仍需人工在 `http://localhost:8080` 补充体验 |

---

## 3. Task 3：WASM 工具链检查与 Playwright 自动化回归护栏

### 3.1 Python `wsproxy` 单元测试
- 命令：`python3 -m unittest discover -s webclient/server -p 'test_*.py' -v`
- 结果：**4/4 通过**（耗时 `0.002s`）：
  - `test_client_target_parsing_is_explicitly_disableable` — ok
  - `test_masked_websocket_binary_payload_reaches_tcp_byte_exact` — ok
  - `test_tcp_payload_reaches_websocket_byte_exact` — ok
  - `test_trace_records_hash_and_size_without_payload` — ok

### 3.2 客户端资产审计（`audit_client_assets.py`）
- 命令：`python3 webclient/client-wasm/tools/audit_client_assets.py`（退出码 `0`）
- 实测统计：`files=8560`，`bytes=610,364,778`
- 状态分布：`OK=8432`，`WARNING=97`，`EXCLUDED=29`，`ERROR=2`
- 引用核对：`references=12840`，`missing=311`，`legacy_missing=343`，`optional_missing=6`
- 说明：脚本默认重写仓库内 `docs/wasm-asset-audit.json` 与 `docs/wasm-asset-checklist.md`；为保持基线分支干净，本轮校验后已恢复这两个自动生成文件，不混入研究提交。

### 3.3 Emscripten 与 Playwright 在线冒烟回归
- **本地 Emscripten**：宿主机未安装 `emcc`（仅通过 Docker `web` 镜像完成 WASM 编译；需本地增量编译 WASM 时执行 `bash webclient/tools/emsdk_bootstrap.sh`）。
- **Playwright 环境**：`npm --prefix webclient ci` 安装完成；通过 `PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH=/usr/bin/google-chrome` 复用宿主机 Chrome，零额外浏览器下载。
- **实时登录冒烟（`playwright_live_login_smoke.mjs`）**：
  - 命令：`PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH=/usr/bin/google-chrome node webclient/client-wasm/tools/playwright_live_login_smoke.mjs --url http://127.0.0.1:8080/ --account ADMIN --password admin --screenshot webclient/client-wasm/build/reports/live-login-smoke.png`
  - 结果：退出码 `0`，`ok: true`，`loginReturn: 1`，`consoleErrors: []`，`glErrorTotal: 0`（登录前后均为 `0`）。
  - 真实协议交互：经 `ws://127.0.0.1:8080/ws?host=tmsrv&port=8281` 发送 `240` 字节（`lastSentOpcode: 525` = `_MSG_AccountLogin`）、接收 `2272` 字节，状态由 `gameState: 7 (TMSelectServerScene)` 切换至 `gameState: 5 (TMSelectCharScene)`。
  - 视觉复核（`live-login-smoke.png`，800×600）：教堂大厅光照、柱体纹理、紫色传送火光与 `Criar`/`Voltar` UI 渲染完整清晰，无黑屏或错位。
- **优化视图与多场景切换冒烟（`optimized_view_smoke.mjs`）**：
  - 命令：`PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH=/usr/bin/google-chrome node webclient/client-wasm/tools/optimized_view_smoke.mjs http://127.0.0.1:8080/startup_harness.html`
  - 结果：退出码 `0`，`ok: true`，`webgl2: 1`，`optimized: 1`（1280×720），`consoleErrors: []`，连续 10 次场景状态切换（`0 <-> 5 <-> 7`：Field / SelectChar / SelectServer）均 `glErrors: 0`。
  - 资产包指标：`packageBytes = 528,928,566`（~504.4 MB），Brotli 传输 `transferBytes = 200,793,615`（~191.5 MB）；存在 3 个已知非阻塞资源缺失样本（`mesh//abox01.msa`、`mesh//abox02.msa`、`mesh/hs010301.msh`）。
  - 视觉复核（`optimized-view-smoke.png`，1280×720）：Armia 主城 3D 角色（`OpenWYD` Lv 1，HP 320/320，MP 140/140）、地面地砖、祭坛火焰、远景雾效与底部快捷栏/聊天框渲染正常。
