# OpenWyd 7.69 → WYD M 全阶段研究与演进实施计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 以 `OpenWyd`（WYD 7.69 / 769.2）为工程基线，按 01 BASELINE → 06 CLIENT（路线 A：`Phase 01–03 → Phase 05 → Phase 04 → Phase 06`）系统推进可运行验证、资源与协议对照、架构决策、Go + PostgreSQL 服务端现代化、WYD M 玩法补全与跨平台客户端化；部署形态统一聚焦 **Docker 与 `docker compose`**，**Phase 07（K8s/Helm/VictoriaMetrics/Grafana）已移除/暂缓实施**。

> **当前总进度（2026-12-12）：**
> - Phase 01–03（基线/资产/协议与路线 A 决策闸门）：**DONE**
> - Phase 05（PostgreSQL + `dbsrv-go` + `gateway-go`）：**DONE**
> - Phase 04（WYD M 第五职业/超越技能/技能预设/强化转移/副本城战/Season Pass）：**DONE**
> - Phase 06（WASM 兼容层拆分/键盘 IME/WebAudio/Electron 桌面端/原创移动触屏 UI/分级资产/Capacitor 与全栈校验）：**DONE**
> - Phase 07（K8s/监控部署）：**已移除/暂缓（仅支持 Docker & `docker compose`）**
> - **后续正式上线与 WYD M 完整内容实施总计划（Phase 08–12）**：见 `docs/superpowers/plans/2026-12-12-wydm-launch-roadmap.md`

**Architecture:** 采用“先立活基线、再抽规格、过决策闸门、后分域演进”的两层计划架构：阶段 01~03 在当前 `OpenWyd` 仓库内直接交付可验证的构建、测试、抓取与规格文档；阶段 04~07 覆盖多个独立子系统（玩法逻辑、Go/PostgreSQL 服务端、跨平台客户端、K8s/监控运维），在本总计划中锁定边界、前置依赖、验收标准与独立子计划拆分点，待阶段 03 决策闸门通过后逐子系统展开细粒度实现计划。

**Tech Stack:** C++17 / CMake / ASan+UBSan（Linux `tmsrv`/`dbsrv`）、Emscripten / WebAssembly / WebGL2、Docker / Compose / Nginx / Python（`wsproxy` 与审计脚本）、Node.js / Playwright（视觉与联调测试）；后期引入 Go、PostgreSQL、Kubernetes、VictoriaMetrics、Grafana。

**Spec:** `docs/superpowers/specs/2026-12-11-openwyd-wydm-roadmap-spec.md`

---

## Global Constraints

- Linux 服务端构建必须保留 `-finput-charset=UTF-8 -fexec-charset=WINDOWS-1252 -fsigned-char` 并通过 `Servidor/Source/Compat/layout_asserts.cpp` 全部 `static_assert`（小端架构）。
- OpenWyd 客户端侧任何渲染或兼容层改动必须保持 `glErrorTotal = 0`，且不得以手工近似替换官方场景/UI/逻辑。
- 阶段 01~03 不得破坏 `OpenWyd` 7.69 原生客户端与 `tmsrv`/`dbsrv` 之间的二进制协议兼容性，且不将外部参考仓库（`TMProject2GlobalClient`、`w2pp-OpenWYD`）直接合入当前主分支。
- `MAX_CLASS = 4`、`MAX_EQUIP = 18`、`APP_VERSION = 1059` 为当前 7.69 锁定基线；任何突破该布局的改动必须延后至阶段 03 决策闸门之后并在独立分支进行。
- 所有 WYD M 对比研究仅在合法获取的客户端与本地授权测试环境内进行；新增玩法 UI 与跨平台客户端资产须原创实现，遵循 GPL-3.0+ 与第三方资产权利边界。

## Review Focus

1. **结构体布局与字符集漂移**：修改 `CommonFiles/SharedStructs.h` 或 `Servidor/Source/Code/Basedef.h` 时，若破坏 `WINDOWS-1252` / `signed char` / 对齐约束，会导致网络封包与存档静默错位——由 Task 1 的 `layout_asserts` 与 ASan/UBSan 编译验证兜底。
2. **渲染假阳性（指标正常但画面错误）**：WASM 冒烟测试返回退出码 0 不等于画面正确——由 Task 3 强制校验 `glErrorTotal = 0` 并输出截图留档审查兜底。
3. **Docker 持久卷污染导致复现失败**：`dbsrv-data` / `tmsrv-data` / `common-data` 卷保留旧状态会掩盖建角/登录/持久化回归——由 Task 2 显式验证干净卷冷启动与重启后重登持久化两条路径兜底。
4. **工具链与运行环境缺口**：本机默认未安装 `emcc`（Emscripten SDK）、无 `python` 软链（仅 `python3`）、`webclient/node_modules` 未安装，且受限沙箱无法访问 `/var/run/docker.sock`——由 Task 2（`docker info` 前置校验）与 Task 3（显式使用 `python3`、先检查/安装 `webclient` 依赖、区分 Docker 与本地 emsdk 路径）兜底。
5. **越过实测直接进入重写（Scope Creep）**：在未完成 WYD M 资源/协议对照前就强行扩展 `MAX_CLASS=5` 或写 Go 服务端会导致大面积返工——由 Task 9 的正式 Go/No-Go 决策闸门与阶段 04~07 的子计划前置门禁兜底。

---

## Scope Check & 7-Phase Roadmap Map

| 阶段 | 名称 | 计划状态 | 对应任务 | 独立子计划拆分 |
| --- | --- | --- | --- | --- |
| **01** | **BASELINE — 建立可运行基线** | 立即可执行 | Task 1 ~ Task 4 | 直接在本计划执行 |
| **02** | **ASSETS — 资源格式对照** | 立即可执行（Task 6 依赖 WYD M 客户端到位） | Task 5 ~ Task 6 | 直接在本计划执行 |
| **03** | **COMPATIBILITY — 兼容性分析与决策闸门** | 立即可执行（Task 9 汇总闸门） | Task 7 ~ Task 9 | 直接在本计划执行 |
| **04** | **GAMEPLAY — 游戏系统补全** | 依赖阶段 03 闸门 | Task 10 ~ Task 11 | 拆分为独立子计划 `*-phase04-gameplay.md` |
| **05** | **SERVER — 服务端现代化（PostgreSQL + Go）** | 依赖阶段 03 闸门 | Task 12 ~ Task 13 | 拆分为独立子计划 `*-phase05-server.md` |
| **06** | **CLIENT — 客户端跨平台化** | 依赖阶段 03 闸门 | Task 14 ~ Task 15 | 拆分为独立子计划 `*-phase06-client.md` |
| **07** | **DEPLOYMENT — 生产部署与可观测性** | 依赖阶段 05~06 产制品 | Task 16 ~ Task 17 | 拆分为独立子计划 `*-phase07-deployment.md` |

---

## File Structure

- `docs/superpowers/specs/2026-12-11-openwyd-wydm-roadmap-spec.md` — 总研究规格书（已创建）
- `docs/superpowers/plans/2026-12-11-openwyd-wydm-roadmap.md` — 本总实施计划（七阶段全景 + 阶段 01~03 细粒度任务）
- `docs/research/01-baseline-verification.md` — 阶段 01 实测报告（服务端编译、Docker 全栈、核心玩法验证与缺口清单）
- `docs/research/02-asset-format-baseline.md` — 阶段 02 资产格式规格（7.69 全格式结构与 WYD M 对照矩阵）
- `tools/research/compare_asset_formats.py` — 阶段 02 自动化资产魔数/头部/结构对比脚本（含 `tools/research/test_compare_asset_formats.py`）
- `docs/research/03-protocol-and-storage-spec.md` — 阶段 03 7.69 核心网络协议与 `DBSrv` 存储 Schema 基准
- `docs/research/03-wydm-compatibility-and-decision.md` — 阶段 03 WYD M 差异矩阵与路线 A/B 决策闸门记录
- `docs/superpowers/plans/YYYY-MM-DD-phase04-gameplay.md` — 阶段 04 独立实施子计划（闸门后生成）
- `docs/superpowers/plans/YYYY-MM-DD-phase05-server.md` — 阶段 05 独立实施子计划（闸门后生成）
- `docs/superpowers/plans/YYYY-MM-DD-phase06-client.md` — 阶段 06 独立实施子计划（闸门后生成）
- `docs/superpowers/plans/YYYY-MM-DD-phase07-deployment.md` — 阶段 07 独立实施子计划（闸门后生成）

---

## Phase 01: BASELINE — 建立可运行 7.69 基线

### Task 1: Linux 无头服务端（`tmsrv` / `dbsrv`）本地 ASan/UBSan 编译与校验

**Files:**
- Read: `CMakeLists.txt`, `Servidor/CMakeLists.txt`, `Servidor/Source/Compat/layout_asserts.cpp`
- Output (untracked build dir): `build/linux-asan/Servidor/tmsrv`, `build/linux-asan/Servidor/dbsrv`
- Create: `docs/research/01-baseline-verification.md`

**Interfaces:**
- Consumes: 本机 `cmake`、`g++`/`clang++`、`Servidor/` 源码与 CMake 配置。
- Produces: 可执行的 Linux Debug+ASan/UBSan `tmsrv` 与 `dbsrv` 二进制文件，及 `docs/research/01-baseline-verification.md` 的“服务端构建”章节。

- [ ] **Step 1: 配置带 ASan/UBSan 的 CMake Ninja Debug 构建**

Run:
```bash
cmake -S . -B build/linux-asan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DOPENWYD_BUILD_SERVERS=ON -DOPENWYD_SANITIZE=ON
```
Expected: 命令返回码 `0`，无缺失依赖报错，`Servidor` 子目录配置完成（本机已验证存在 `/usr/local/bin/ninja` 与 GCC 13 `libasan.so`）。

- [ ] **Step 2: 并行编译 `tmsrv` 与 `dbsrv`**

Run:
```bash
cmake --build build/linux-asan --parallel
```
Expected: 返回码 `0`；`layout_asserts.cpp` 全部 `static_assert` 通过；生成 `build/linux-asan/Servidor/tmsrv` 与 `build/linux-asan/Servidor/dbsrv`。

- [ ] **Step 3: 验证二进制存在、符号完整且无未解析动态库**

Run:
```bash
ls -lh build/linux-asan/Servidor/tmsrv build/linux-asan/Servidor/dbsrv && ldd build/linux-asan/Servidor/tmsrv build/linux-asan/Servidor/dbsrv | grep -c "not found" || true
```
Expected: 两个可执行文件均存在且 `not found` 计数为 `0`。

- [ ] **Step 4: 初始化 `docs/research/01-baseline-verification.md` 并记录 Task 1 构建结果**

在 `docs/research/01-baseline-verification.md` 中记录编译环境（编译器版本、CMake 版本、ASan/UBSan 开关）、产物大小与任何编译警告摘要。

- [ ] **Step 5: 提交文档（确保 `build/` 不入库）**

```bash
git status --short
git add docs/research/01-baseline-verification.md
git commit -m "docs(research): record phase 01 linux server asan build baseline"
```

---

### Task 2: Docker 全栈启动与端到端联调验收

**Files:**
- Read: `compose.yaml`, `compose.override.yaml`, `docker/nginx.conf`, `docs/linux-docker.md`
- Modify: `docs/research/01-baseline-verification.md`

**Interfaces:**
- Consumes: Task 1 的基线文档与仓库 Docker 配置。
- Produces: 运行中的 `dbsrv` + `tmsrv` + `wsproxy` + `web`（`http://localhost:8080`）全栈实例，及端到端登录/建角/进场/持久化验收记录。

- [ ] **Step 1: 校验 Docker 守护进程可达，再清理旧卷并以干净状态构建启动全栈**

Run（若在沙箱内无法访问 `/var/run/docker.sock`，需确认宿主 `dockerd` 已启动且以可访问 Docker socket 的权限运行）:
```bash
docker info --format '{{.ServerVersion}}'
docker compose down -v
docker compose up --build -d
```
Expected: `docker info` 返回服务端版本号；`dbsrv`、`tmsrv`、`wsproxy`、`web` 四个容器均成功构建并启动。

- [ ] **Step 2: 验证全部容器健康状态与监听端口**

Run:
```bash
docker compose ps && curl -fsS http://127.0.0.1:8080/healthz
```
Expected: `dbsrv`、`tmsrv`、`web` 状态为 `healthy`，`wsproxy` 为 `running`，`/healthz` 返回 `ok`。

- [ ] **Step 3: 检查 `dbsrv` / `tmsrv` / `wsproxy` 启动日志无致命错误**

Run:
```bash
docker compose logs --tail=80 dbsrv tmsrv wsproxy
```
Expected: `dbsrv` 监听 `7514`，`tmsrv` 成功连接 `dbsrv` 并监听 `8281`，`wsproxy` 监听 `8282` 指向 `tmsrv:8281`。

- [ ] **Step 4: 执行浏览器端到端核心玩法核对（含持久化重启验证）**

访问 `http://localhost:8080`（默认账号 `ADMIN`/`admin` 或匿名 demo 账号），逐项核对并将“通过 / 异常 / 缺失”填入 `docs/research/01-baseline-verification.md`：
1. 启动画面 → 选服 → 选角 / 创建角色
2. 进入 Field 地图、鼠标/键盘移动与视角控制
3. 打怪战斗、技能释放、装备穿脱、坐骑、传送
4. 执行 `docker compose restart tmsrv dbsrv` 后重登，验证角色与背包状态持久化

- [ ] **Step 5: 提交全栈联调与缺口记录**

```bash
git add docs/research/01-baseline-verification.md
git commit -m "docs(research): record phase 01 docker fullstack and gameplay checklist"
```

---

### Task 3: WASM 工具链检查与 Playwright 自动化回归护栏

**Files:**
- Read: `webclient/package.json`, `webclient/tools/emsdk_bootstrap.sh`, `webclient/server/test_wyd_tcp_proxy.py`
- Modify: `docs/research/01-baseline-verification.md`

**Interfaces:**
- Consumes: Task 2 运行中的全栈服务（`http://127.0.0.1:8080`）与 `webclient/` Node/Python 工具链。
- Produces: 可重复运行的单元测试、资源审计与 Playwright 视觉/联调冒烟回归记录（含 `glErrorTotal = 0` 校验）。

- [ ] **Step 1: 运行 `wsproxy` Python 单元测试（显式指定发现目录以解析同目录模块）**

Run:
```bash
python3 -m unittest discover -s webclient/server -p 'test_*.py' -v
```
Expected: 全部测试用例 `OK`（`wyd_tcp_proxy.py` 仅依赖 Python 标准库，无需额外 pip 包）。

- [ ] **Step 2: 运行客户端资产审计脚本（直接调用 `python3`，避开宿主机缺失 `python` 软链）**

Run:
```bash
python3 webclient/client-wasm/tools/audit_client_assets.py
```
Expected: 命令返回码 `0`，成功校验 `v769ClientRelease/` 资产并更新/比对审计结果（若无变更则工作树干净）。

- [ ] **Step 3: 准备 Playwright 依赖、检查 Emscripten 环境并运行在线冒烟测试**

Run:
```bash
command -v emcc || echo "emcc not installed locally; run bash webclient/tools/emsdk_bootstrap.sh when local WASM rebuild is needed"
[ -d webclient/node_modules/playwright ] || npm --prefix webclient ci
node webclient/client-wasm/tools/playwright_live_login_smoke.mjs --url http://127.0.0.1:8080/ --account ADMIN --password admin --screenshot webclient/client-wasm/build/reports/live-login-smoke.png
node webclient/client-wasm/tools/optimized_view_smoke.mjs http://127.0.0.1:8080/startup_harness.html
```
Expected: 两条 Playwright 冒烟脚本均退出码 `0`、报告中 `glErrorTotal == 0`，并人工目视复核生成的截图。

- [ ] **Step 4: 将自动化验证命令与基线指标写入 `docs/research/01-baseline-verification.md` 并提交**

```bash
git add docs/research/01-baseline-verification.md
git commit -m "docs(research): record phase 01 automated tests and smoke metrics"
```

---

### Task 4: 拉取外部参考仓库（隔离目录）并汇总阶段 01 缺口清单

**Files:**
- External (outside OpenWyd repo): `~/workspace/wyd-research/TMProject2GlobalClient`, `~/workspace/wyd-research/w2pp-OpenWYD`
- Modify: `docs/research/01-baseline-verification.md`

**Interfaces:**
- Consumes: Task 1~3 的全部基线验证结果。
- Produces: 独立目录中的两个参考仓库（锁定 commit hash）与完整封版的阶段 01《OpenWyd 7.69 实测基线与缺口清单》。

- [ ] **Step 1: 在独立研究目录拉取两个辅助参考仓库（严禁放在 OpenWyd 仓库内）**

Run:
```bash
mkdir -p ~/workspace/wyd-research
[ -d ~/workspace/wyd-research/TMProject2GlobalClient ] || git clone https://github.com/xiaoseqq/TMProject2GlobalClient.git ~/workspace/wyd-research/TMProject2GlobalClient
[ -d ~/workspace/wyd-research/w2pp-OpenWYD ] || git clone https://github.com/Jean1dev/w2pp-OpenWYD.git ~/workspace/wyd-research/w2pp-OpenWYD
git -C ~/workspace/wyd-research/TMProject2GlobalClient rev-parse --short HEAD
git -C ~/workspace/wyd-research/w2pp-OpenWYD rev-parse --short HEAD
```
Expected: 两个参考仓库拉取成功并输出各自锁定提交哈希。

- [ ] **Step 2: 汇总阶段 01 验收结论与缺口清单并提交**

在 `docs/research/01-baseline-verification.md` 末尾补齐：参考仓库锁定 commit、当前 OpenWyd 已打通与未打通的玩法/渲染项列表、阶段 01 验收签字。

```bash
git add docs/research/01-baseline-verification.md
git commit -m "docs(research): finalize phase 01 baseline and reference repo pins"
```

---

## Phase 02: ASSETS — 7.69 与 WYD M 资源格式对照

### Task 5: 固化 7.69 客户端资产与配置表格式基准

**Files:**
- Read: `docs/asset-inventory.md`, `docs/wasm-asset-checklist.md`, `webclient/app/src/wydMeshParser.js`, `webclient/app/src/wydBonParser.js`, `webclient/app/src/wydMsaParser.js`, `webclient/app/src/wydAniParser.js`, `webclient/app/src/wydTextureDecoder.js`, `ItemListConverter/ItemEffect.h`, `Projects/TMProject/Basedef.h`
- Create: `docs/research/02-asset-format-baseline.md`

**Interfaces:**
- Consumes: `v769ClientRelease/` 资产树、现有 JS/C++ 解析器与 `ItemListConverter/`。
- Produces: `docs/research/02-asset-format-baseline.md`，精确定义 7.69 各类资产的文件扩展名、魔数/头部字节、结构体大小与字段编码。

- [ ] **Step 1: 统计 `v769ClientRelease/` 全量资产类型与体积分布**

Run:
```bash
python3 -c "import os, collections; c=collections.Counter(); s=collections.Counter()
for r,_,fs in os.walk('v769ClientRelease'):
  for f in fs:
    ext=os.path.splitext(f)[1].lower() or '<none>'
    p=os.path.join(r,f)
    c[ext]+=1; s[ext]+=os.path.getsize(p)
for ext,cnt in c.most_common(25): print(f'{ext:10s} {cnt:6d} files  {s[ext]/1048576:8.2f} MB')"
```
Expected: 输出 Top 25 扩展名数量与 MB 体积分布表。

- [ ] **Step 2: 提取并记录 5 大类核心资产的二进制格式规格**

编写 `docs/research/02-asset-format-baseline.md`，逐类记录（含精确源码出处与字节偏移）：
1. **3D 网格与骨骼动画**：`.msh`、`.bon`、`.msa`、`.ani`、`skeltonmt.msa`
2. **纹理与特效**：`.wyt`、`.wys`、`Effect/`、`shader/`
3. **地图与环境**：`HeightMap.dat`、`AttributeMap.dat`、`minimap.dat`、`Env/`、`object.bin`
4. **核心数值表**：`ItemList.bin`（含 `ItemList.csv` 映射）、`SkillData.bin`、`MountData.bin`、`extraitem.bin`、`MissionItens.bin`、`Mixlist.bin`
5. **界面与本地化**：`UI/`、`NUI/`、`Lang.txt`、`serverlist.bin`

- [ ] **Step 3: 核对 `ItemListConverter` 二进制/CSV 映射一致性**

Run:
```bash
ls -la ItemListConverter/ && head -n 5 ItemListConverter/ItemList.csv ItemListConverter/MountData.csv
```
Expected: 确认 `ItemList.bin` / `MountData.bin` 的结构与 `v769ClientRelease/` 对应表一致，并将结构尺寸记录进 `docs/research/02-asset-format-baseline.md`。

- [ ] **Step 4: 提交 7.69 资产格式基线文档**

```bash
git add docs/research/02-asset-format-baseline.md
git commit -m "docs(research): document 7.69 client asset and table format baseline"
```

---

### Task 6: 编写自动化资产格式对比工具并完成 WYD M 资产对照

**Files:**
- Create: `tools/research/compare_asset_formats.py`
- Test: `tools/research/test_compare_asset_formats.py`
- Modify: `docs/research/02-asset-format-baseline.md`

**Interfaces:**
- Consumes: Task 5 的 7.69 资产格式规格，以及合法获取的 WYD M 官方客户端目录（优先 Windows 版，通过命令行参数 `--target-dir` 传入，不入库）。
- Produces:
  - `compare_asset_trees(baseline_dir: Path, target_dir: Path) -> dict`（输出扩展名集合交并差、同名/同类文件头部 16 字节魔数指纹、尺寸比例及判定分类：`identical_format` / `extended_format` / `diverged_format` / `new_in_target`）
  - `docs/research/02-asset-format-baseline.md` 中的《WYD M vs 7.69 资产格式对照报告》。

- [ ] **Step 1: 编写失败的单元测试 `tools/research/test_compare_asset_formats.py`**

```python
import tempfile, unittest
from pathlib import Path
from compare_asset_formats import compare_asset_trees

class CompareAssetFormatsTest(unittest.TestCase):
    def test_detects_matching_and_diverged_headers(self):
        with tempfile.TemporaryDirectory() as d1, tempfile.TemporaryDirectory() as d2:
            (Path(d1) / "a.wyt").write_bytes(b"WYDTEX01" + b"\x00" * 16)
            (Path(d2) / "a.wyt").write_bytes(b"WYDTEX01" + b"\x01" * 16)
            (Path(d2) / "b.new").write_bytes(b"NEWFMT01")
            report = compare_asset_trees(Path(d1), Path(d2))
            self.assertIn(".wyt", report["shared_extensions"])
            self.assertIn(".new", report["target_only_extensions"])
            self.assertTrue(report["extension_samples"][".wyt"]["magic_prefix_match"])
```

- [ ] **Step 2: 运行测试确认失败**

Run:
```bash
python3 -m unittest discover -s tools/research -p 'test_*.py' -v
```
Expected: FAIL（`ModuleNotFoundError: No module named 'compare_asset_formats'`）。

- [ ] **Step 3: 实现 `tools/research/compare_asset_formats.py`**

实现 `compare_asset_trees(baseline_dir: Path, target_dir: Path) -> dict` 与 CLI 入口（支持 `--baseline-dir`、`--target-dir`、`--output-json`），确保只读扫描、跳过空文件时显式标记而不崩溃。

- [ ] **Step 4: 运行测试确认通过**

Run:
```bash
python3 -m unittest discover -s tools/research -p 'test_*.py' -v
```
Expected: PASS。

- [ ] **Step 5: 在本地对合法获取的 WYD M 客户端执行对比并写入报告**

Run（待 WYD M 官方 Windows/Android 客户端目录就绪后执行）:
```bash
python3 tools/research/compare_asset_formats.py \
  --baseline-dir v769ClientRelease \
  --target-dir /path/to/legal-wydm-client \
  --output-json /tmp/wydm-vs-769-assets.json
```
将结论（地图、模型、动画、纹理、物品/技能/坐骑表继承程度）整理写入 `docs/research/02-asset-format-baseline.md`。

- [ ] **Step 6: 提交工具、测试与报告**

```bash
git add tools/research/compare_asset_formats.py tools/research/test_compare_asset_formats.py docs/research/02-asset-format-baseline.md
git commit -m "feat(research): add asset format comparison tool and wydm audit"
```

---

## Phase 03: COMPATIBILITY — 协议、存储与兼容性分析（含架构决策闸门）

### Task 7: 梳理 7.69 核心网络协议规格（源码静态提取 + `wsproxy` 实测校验）

**Files:**
- Read: `CommonFiles/SharedStructs.h`, `Servidor/Source/Code/Basedef.h`, `Servidor/Source/Code/CPSock.cpp`, `Servidor/Source/Code/TMSrv/`, `Projects/TMProject/CPSock.cpp`, `Decompilation/TMFieldSceneOnPacketEvent.txt`, `webclient/server/wyd_tcp_proxy.py`
- Create: `docs/research/03-protocol-and-storage-spec.md`

**Interfaces:**
- Consumes: Task 2 可运行的 7.69 联调环境、`Basedef.h` 结构体与 `CPSock` 加解密实现。
- Produces: `docs/research/03-protocol-and-storage-spec.md` 的《7.69 核心网络协议基准》（包头结构、加解密/校验机制、登录/选角/建角/移动/攻击/技能/物品/坐骑/传送/公会核心 Packet ID 与 C++ 结构体字节长度表）。

- [ ] **Step 1: 从 `Basedef.h` 与 `TMSrv` 提取核心 `MSG_*` 封包清单与大小**

Run:
```bash
grep -rnE "struct\s+MSG_|#define\s+_MSG_" Servidor/Source/Code/Basedef.h CommonFiles/SharedStructs.h | head -n 120
```
Expected: 获取全量核心协议消息结构体与宏编号清单。

- [ ] **Step 2: 对照 `Projects/TMProject/` 与 `TMSrv` 核实核心链路收发顺序（注：`wsproxy` 的 `TransportTrace` 按设计仅记录长度与 sha256，不记录明文 payload，动态核对字节内容需结合 `tmsrv` 的 `_PACKET_DEBUG=1` 日志或本地环回抓包）**

按业务流整理写入 `docs/research/03-protocol-and-storage-spec.md`：
1. 握手与认证（`APP_VERSION = 1059`、加密密钥协商、账号登录）
2. 角色管理（角色列表、建角、删角、进入世界）
3. 场景同步（视野生成 `CreateMob`、移动、传送、动作广播）
4. 战斗与技能（普攻、单体/群体技能、Buff/Debuff、死亡与复活）
5. 物品与养成（背包/18 装备槽操作、强化、坐骑、商店/交易、公会/组队）

- [ ] **Step 3: 对照 `w2pp-OpenWYD`（7640/7662）标注协议演进差异**

比对 `~/workspace/wyd-research/w2pp-OpenWYD` 中同功能封包结构，记录 7640→769 差异，为阶段 05 Go 服务端提供直接参考。

- [ ] **Step 4: 提交协议基准章节**

```bash
git add docs/research/03-protocol-and-storage-spec.md
git commit -m "docs(research): document 7.69 core network protocol baseline"
```

---

### Task 8: 梳理 `DBSrv` 持久化模型与状态边界

**Files:**
- Read: `Servidor/Source/Code/DBSrv/CFileDB.cpp`, `Servidor/Source/Code/DBSrv/CFileDB.h`, `Servidor/Source/Code/DBSrv/CReadFiles.cpp`, `Servidor/Source/Code/DBSrv/CRanking.cpp`, `Servidor/Source/Compat/layout_asserts.cpp`（注：`Sqlite_Connect.cpp` 已核实为全空桩，`DBSrv` 实际为 100% 文件存储）
- Modify: `docs/research/03-protocol-and-storage-spec.md`

**Interfaces:**
- Consumes: `DBSrv` 全部源码及 `layout_asserts.cpp` 的持久结构体断言。
- Produces: `docs/research/03-protocol-and-storage-spec.md` 的《DBSrv 纯文件持久化与 PostgreSQL 映射草案》（文件目录、结构体字段、并发/写盘时机、初步关系型表设计）。

- [ ] **Step 1: 盘点 `DBSrv` 所有落盘文件与 `STRUCT_ACCOUNTFILE` 等核心结构**

Run:
```bash
grep -rnE "fopen|fwrite|fread|STRUCT_ACCOUNT|STRUCT_MOB" Servidor/Source/Code/DBSrv/ | head -n 120
```
Expected: 列出全部二进制与文本文件读写路径。

- [ ] **Step 2: 绘制实体关系与状态流转（`TMSrv ↔ DBSrv ↔ 磁盘文件`）**

在 `docs/research/03-protocol-and-storage-spec.md` 中补充：账号、角色（含 `MAX_CLASS=4` / `MAX_EQUIP=18` 约束点）、仓库、公会、排行榜的落盘边界与向 PostgreSQL 迁移的表结构映射表。

- [ ] **Step 3: 提交持久化模型文档**

```bash
git add docs/research/03-protocol-and-storage-spec.md
git commit -m "docs(research): document dbsrv persistence model and postgres mapping"
```

---

### Task 9: WYD M 功能/兼容性差异矩阵与架构决策闸门（Go / No-Go）

**Files:**
- Read: `docs/research/01-baseline-verification.md`, `docs/research/02-asset-format-baseline.md`, `docs/research/03-protocol-and-storage-spec.md`, `docs/superpowers/specs/2026-12-11-openwyd-wydm-roadmap-spec.md`
- Create: `docs/research/03-wydm-compatibility-and-decision.md`

**Interfaces:**
- Consumes: 阶段 01~03 全部实测报告与 WYD M 官方游戏系统手册。
- Produces: 《WYD M 兼容性差异矩阵与架构决策记录》，正式敲定 **路线 A（渐进演进 OpenWyd）** 或 **路线 B（以 7.69 为规格参考新建现代核心）**，解锁阶段 04~07 子计划。

- [ ] **Step 1: 建立 WYD M vs 7.69 逐系统差异矩阵**

在 `docs/research/03-wydm-compatibility-and-decision.md` 中逐项标注影响面（`数据结构` / `网络协议` / `服务端逻辑` / `客户端渲染与UI`）：
- 职业体系：TK / FM / BM / HT + **第五职业 Warrior**（突破 `MAX_CLASS=4`）
- 技能体系：基础技能、Sephira 技能、**超越技能（Transcendence Skills）**、**技能预设**
- 装备与养成：18 槽位、**强化规则调整**、**装备属性转移**、坐骑及骑乘战斗
- PVE / PVP 与运营：Nightmare、Kefra、Royal Arena、公会战、双王国战争、攻城战、**赛季服务器**、**Season Pass**

- [ ] **Step 2: 评估引擎与协议继承度并形成路线 A vs 路线 B 决策表**

明确列出两条路线的工期、风险、复用度、对阶段 04~07 的具体影响，并给出推荐结论供项目负责人签字确认。

- [ ] **Step 3: 提交决策文档并完成阶段 03 闸门评审**

```bash
git add docs/research/03-wydm-compatibility-and-decision.md
git commit -m "docs(research): add wydm compatibility matrix and phase 03 architecture gate"
```

---

## Phase 04: GAMEPLAY — 游戏系统补全（闸门后拆分独立子计划）

> **Scope Gate:** 本阶段跨越职业/技能/装备/副本/赛季多个核心玩法域，**前置依赖 Task 9 决策闸门通过**。实施前须针对以下两项各生成完整 TDD 子计划 `docs/superpowers/plans/YYYY-MM-DD-phase04-gameplay.md`。

### Task 10: 职业与技能体系扩展子计划（第五职业 Warrior + 超越技能 + 技能预设）

**Files:**
- Plan to create (post-gate): `docs/superpowers/plans/YYYY-MM-DD-phase04-gameplay.md`
- Core impact scope (if Route A): `CommonFiles/SharedStructs.h`, `Servidor/Source/Code/Basedef.h`, `Servidor/Source/Compat/layout_asserts.cpp`, `Servidor/Source/Code/TMSrv/`, `Projects/TMProject/`

**Interfaces:**
- Consumes: Task 7 协议规格、Task 8 存储模型、Task 9 差异矩阵。
- Produces: 解除 `MAX_CLASS=4` 硬编码的兼容方案、Warrior 职业枚举/属性/装备限制/伤害公式、超越技能与技能预设的数据模型和自动化单元测试用例。

- [ ] **Step 1: 盘点全仓库 `MAX_CLASS` / `4` 槽硬编码点并制定向后兼容的协议版本升级策略**
- [ ] **Step 2: 基于 WYD M 官方手册编写 Warrior 职业、超越技能与技能预设的数值/行为规格**
- [ ] **Step 3: 生成并评审 `phase04-gameplay` 子计划，按 TDD 实现并验证全职业建角/成长/战斗回归**

---

### Task 11: 装备、副本与赛季玩法补全子计划

**Files:**
- Plan to update (post-gate): `docs/superpowers/plans/YYYY-MM-DD-phase04-gameplay.md`

**Interfaces:**
- Consumes: Task 10 扩展后的职业与角色数据模型。
- Produces: 装备强化新规、装备属性转移、Nightmare / Kefra / Royal Arena、公会战 / 双王国战 / 攻城战、赛季服与 Season Pass 的可测试服务端规则与配置表。

- [ ] **Step 1: 逐系统对齐 WYD M 官方手册，区分“7.69 已有需调优”与“全新独立实现”模块**
- [ ] **Step 2: 为装备强化与属性转移编写确定性数值单元测试与防刷/事务一致性测试**
- [ ] **Step 3: 为副本、王国/攻城战、赛季与 Season Pass 拆分迭代里程碑并逐项交付验收**

---

## Phase 05: SERVER — 服务端现代化（PostgreSQL + Go）

> **Scope Gate:** 前置依赖 Task 8（存储边界）与 Task 9（架构决策）。实施前生成独立子计划 `docs/superpowers/plans/YYYY-MM-DD-phase05-server.md`，严格按“先存储、后服务”顺序渐进替换，避免大爆炸重写。

### Task 12: DBSrv 持久化迁移至 PostgreSQL

**Files:**
- Plan to create (post-gate): `docs/superpowers/plans/YYYY-MM-DD-phase05-server.md`
- Reference: `Servidor/Source/Code/DBSrv/CFileDB.cpp`, `Servidor/Source/Code/DBSrv/CReadFiles.cpp`, `Servidor/Source/Code/DBSrv/CRanking.cpp`

**Interfaces:**
- Consumes: Task 8 的 PostgreSQL 映射草案与 7.69 测试数据集。
- Produces: PostgreSQL DDL 迁移脚本、历史 `CFileDB` 二进制存档导入/回读校验工具、支持事务与连接池的 DBSrv 持久化实现。

- [ ] **Step 1: 设计版本化 PostgreSQL Schema（账号、角色、装备/背包、仓库、公会、排行、赛季）**
- [ ] **Step 2: 编写 `CFileDB` 二进制存档 ↔ PostgreSQL 双向导入导出与字节级一致性验证测试**
- [ ] **Step 3: 切换 `dbsrv` 持久化后端并运行全栈登录/建角/交易/重启压力回归**

---

### Task 13: Go 模块化服务端分域重构

**Files:**
- Plan to update (post-gate): `docs/superpowers/plans/YYYY-MM-DD-phase05-server.md`
- Reference: `~/workspace/wyd-research/w2pp-OpenWYD`, `docs/research/03-protocol-and-storage-spec.md`

**Interfaces:**
- Consumes: Task 7 协议规格、Task 12 PostgreSQL 数据库。
- Produces: 按领域拆分的 Go 服务模块（网关/会话、认证、世界/视野同步、战斗/技能、物品/经济、公会/副本），以及基于 7.69 协议回放的自动化契约测试套件。

- [ ] **Step 1: 建立 Go 工程骨架与 7.69/演进版二进制协议编解码层（附黄金字节流单测）**
- [ ] **Step 2: 按“认证与网关 → 世界移动同步 → 物品与经济 → 战斗与副本”四批渐进迁移并对接既有客户端联调**
- [ ] **Step 3: 通过契约测试与并发在线压测后，将 C++ `tmsrv`/`dbsrv` 降级为参考基线**

---

## Phase 06: CLIENT — 客户端跨平台化

> **Scope Gate:** 前置依赖 Task 9 决策与阶段 04 玩法模型。实施前生成独立子计划 `docs/superpowers/plans/YYYY-MM-DD-phase06-client.md`。

### Task 14: 桌面端与 OpenWyd 渲染/交互完整对等

**Files:**
- Plan to create (post-gate): `docs/superpowers/plans/YYYY-MM-DD-phase06-client.md`
- Reference: `webclient/client-wasm/compat/src/win32_emscripten_stubs.cpp`, `tools/openwyd_compare/`, `tools/openwyd_lab/`

**Interfaces:**
- Consumes: 阶段 01 缺口清单与 `openwyd_compare` / `openwyd_lab` 验证体系。
- Produces: 补全键盘、音频、特效与全游戏状态对等的 Web/WASM 客户端，及基于 Electron（或同类宿主）的 Windows/macOS/Linux 桌面端打包分发方案。

- [ ] **Step 1: 针对 `win32_emscripten_stubs.cpp` 制定按子系统拆分计划（D3D9/WebGL2、输入、音频、网络、GDI/文字），降低单文件维护风险**
- [ ] **Step 2: 补全键盘、音频、剩余特效与 UI 对等项，所有场景保持 `glErrorTotal = 0` 并通过 `openwyd_lab` 回归**
- [ ] **Step 3: 封装桌面端宿主（保留 WASM 渲染与 Web 资源分发，补充原生桥接能力）**

---

### Task 15: 原创移动端 UI、触屏操控与多端适配（Android / iOS / Windows / macOS）

**Files:**
- Plan to update (post-gate): `docs/superpowers/plans/YYYY-MM-DD-phase06-client.md`

**Interfaces:**
- Consumes: 阶段 04 玩法系统接口（含技能预设、第五职业等）与阶段 05 服务端协议。
- Produces: 原创移动端 HUD/摇杆/技能轮盘/自动交互适配、响应式分辨率布局与 Android/iOS/Windows/macOS 打包构建流水线。

- [ ] **Step 1: 设计原创移动端 UI 与触屏操控交互原型（虚拟摇杆、技能预设切换、目标锁定、菜单折叠）**
- [ ] **Step 2: 完成移动端图形性能预算（包体按需加载/纹理压缩/帧率控制）与多端构建验证**
- [ ] **Step 3: 在真机与桌面端完成端到端登录、战斗、UI 与断线重连验收**

---

## Phase 07: DEPLOYMENT — 生产部署与可观测性体系

> **Scope Gate:** 前置依赖阶段 05 服务端与阶段 06 客户端产制品。实施前生成独立子计划 `docs/superpowers/plans/YYYY-MM-DD-phase07-deployment.md`。

### Task 16: Docker 多架构（amd64/arm64）与 Kubernetes 生产编排

**Files:**
- Plan to create (post-gate): `docs/superpowers/plans/YYYY-MM-DD-phase07-deployment.md`
- Reference: `docker/`, `docker-bake.hcl`, `compose.yaml`

**Interfaces:**
- Consumes: 阶段 05 Go 服务端与 PostgreSQL 迁移脚本、阶段 06 静态资源与客户端构建产物。
- Produces: CI/CD 多架构镜像构建流水线（`amd64`/`arm64`）、Kubernetes Helm/Kustomize 部署清单（含健康检查、滚动升级、配置与密钥管理、数据库备份恢复演练）。

- [ ] **Step 1: 完善 `docker-bake.hcl` 与 CI 流水线，实现 `amd64`/`arm64` 镜像自动构建、安全扫描与版本发布**
- [ ] **Step 2: 编写 Kubernetes 部署清单（网关/游戏服/PostgreSQL/静态资源 CDN）并完成故障演练与备份恢复验证**

---

### Task 17: VictoriaMetrics + Grafana 可观测性与压测验收

**Files:**
- Plan to update (post-gate): `docs/superpowers/plans/YYYY-MM-DD-phase07-deployment.md`

**Interfaces:**
- Consumes: Task 16 的 Kubernetes 部署与服务端指标暴露端点（`/metrics`）。
- Produces: VictoriaMetrics 采集配置、Grafana 核心看板（在线人数、Tick 耗时、封包延迟、DB 查询耗时、内存/GC、WebGL/前端错误率）与告警规则，及上线前压测验收报告。

- [ ] **Step 1: 定义游戏服与客户端统一指标规范（Golden Signals + 游戏 Tick/在线/掉线率业务指标）**
- [ ] **Step 2: 部署 VictoriaMetrics + Grafana 仪表盘与关键阈值告警规则**
- [ ] **Step 3: 执行模拟多机器人并发登录/移动/战斗压测，输出容量评估与上线验收报告**
