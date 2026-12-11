# Phase 07: Production Deployment, Kubernetes & Observability Implementation Plan [DEFERRED / REMOVED FROM ACTIVE SCOPE]

> **Status (2026-12-11):** 根据项目负责人决策，**暂时不做 Phase 07**（已从当前演进范围中移除 Kubernetes / Helm / VictoriaMetrics / Grafana / 多架构 CI 发布）。当前项目统一仅支持 **Docker 与 `docker compose`**（`compose.yaml` + `compose.postgres.yaml` + `compose.override.yaml`），全栈服务（`postgres`、`dbsrv-go`、`tmsrv`、`wsproxy`、`web`）已通过 Docker Compose 启动并完成端到端校验。本文档仅作归档参考。

> **For agentic workers:** DO NOT EXECUTE unless explicitly re-enabled by the project owner.

**Goal:** 为 OpenWyd + WYD M（含 Phase 05 PostgreSQL/`dbsrv-go`/`gateway-go`、Phase 04 C++ `tmsrv` 与 Phase 06 Web/跨端客户端）建立完整的多架构容器构建（`amd64`/`arm64`）、Kubernetes 生产 Helm 编排、数据库备份恢复演练、VictoriaMetrics + Grafana 可观测性体系及多机器人并发压测上线验收门禁。

**Architecture:** 复用仓库既有 `docker-bake.hcl` 与 `docker/*.Dockerfile` 扩展全服务多架构镜像发布；在 `deploy/helm/openwyd/` 提供声明式 Kubernetes Chart（含 NetworkPolicy 隔离数据库与 DB 端口、PDB 与 HPA）；在 `deploy/observability/` 与 `compose.observability.yaml` 部署 VictoriaMetrics + vmagent + vmalert + 自动置备 Grafana 看板，采集服务端 Golden Signals、游戏 Tick/在线/掉线指标及受控基数的前端 WebGL 遥测；最后通过 Go 7.69 协议机器人压测器 `server-go/cmd/loadgen` 完成容量基线与 SLO 验收。

**Tech Stack:** Docker Buildx Bake（`linux/amd64`, `linux/arm64`）、GitHub Actions、Kubernetes + Helm 3（本机已验证 `/usr/local/bin/kubectl`, `/usr/local/bin/helm`）、PostgreSQL 16（`pg_dump`/`pg_restore`）、VictoriaMetrics + vmagent + vmalert + Grafana、Go 1.22（`/metrics` 与 `loadgen`）、Python 3（清单与配置静态校验测试）。

**Spec:**
- `docs/superpowers/specs/2026-12-11-openwyd-wydm-roadmap-spec.md`
- `docs/linux-docker.md`、`docker-bake.hcl`、`compose.yaml`
- `docs/superpowers/plans/2026-12-11-phase05-server.md`（`dbsrv-go`、PostgreSQL 16、`gateway-go` 与 `/metrics` 基础）
- `docs/superpowers/plans/2026-12-11-phase06-client.md`（Web/桌面/移动客户端静态与分片资产产物）

---

## Global Constraints

- 所有生产容器镜像必须支持 `linux/amd64` 与 `linux/arm64` 双架构且以非 root 用户运行（沿用 `docker/server.Dockerfile` 的 `openwyd` UID `10001` 规范）。
- 禁止在仓库内任何 Helm `values-prod.yaml`、Compose 或 CI 文件中提交明文生产口令或私钥；生产密钥必须通过 `existingSecret` / ExternalSecret 注入。
- Kubernetes NetworkPolicy 必须默认禁止外部直接访问 PostgreSQL（`:5432`）、`dbsrv-go`（`:7514`, `:7515`）与 `tmsrv`（`:8281`），仅放行 `web`（`:80` / Ingress HTTPS）与 `gateway-go`/`wsproxy` 的受控内部链路。
- 客户端遥测上报接口必须限制标签枚举值（禁止将任意玩家名、IP 或原始 UA 字符串写入 Prometheus/VictoriaMetrics Label，防止高基数打爆时序库）。
- 上线验收必须基于真实压测输出（`p99` 延迟、错误率、Tick 耗时、内存/GC 与恢复演练日志），禁止估算填数。

## Review Focus

1. **高基数 Label 导致 VictoriaMetrics 内存爆炸**：若前端 WebGL 遥测接口直接透传用户提交的 `userAgent`/`accountName`/`errorMessage` 作为指标标签，一次爬虫或异常风暴即可耗尽时序库内存 — 由 Task 4 的白名单枚举与高基数拒绝单元测试钉死。
2. **Kubernetes 内部敏感端口暴露**：若 Helm Chart 未给 PostgreSQL/`:5432`、`dbsrv-go`/`:7514`/`:7515` 配置 NetworkPolicy 或误将 Service 设为 `NodePort`/`LoadBalancer`，会导致内部明文/侧车接口暴露公网 — 由 Task 2 的 `helm template` 安全契约自动化测试钉死。
3. **备份文件损坏或静默空备份**：`pg_dump` 管道出错被忽略导致产出 0 字节/损坏归档，直到真正事故恢复时才发现不可用 — 由 Task 3 的真机备份→校验→新库恢复→篡改归档必败演练测试钉死。
4. **告警规则引用不存在或拼写错误的指标名**：`vmalert` YAML 中的指标名若与服务端实际 `/metrics` 暴露名称漂移，告警将永久静默 — 由 Task 5 的交叉一致校验测试（`alerts.yml` & `dashboards/*.json` ⊆ `metrics-spec.md`）钉死。
5. **压测工具假通过（仅连 TCP 不发协议包或忽略断连）**：压测器若只测握手不测真实加密帧往返与 SLO 阈值断言，无法暴露真实吞吐瓶颈 — 由 Task 6 的协议往返 + SLO 越限必返非零退出码测试钉死。

---

## File Structure

- `docker-bake.hcl` — 扩展纳入 `dbsrv-go` 与 `gateway-go` 多架构目标
- `.github/workflows/ci-release.yml` — 多语言测试、镜像扫描（Trivy）与多架构 Buildx 发布流水线
- `deploy/helm/openwyd/Chart.yaml`, `values.yaml`, `values-prod.yaml`, `templates/*.yaml` — 生产级 Helm Chart（StatefulSet/Deployment/Ingress/HPA/PDB/NetworkPolicy/ServiceMonitor）
- `deploy/scripts/pg_backup_restore_drill.sh` — 自动化 PostgreSQL 备份、校验与异库恢复演练脚本
- `docs/observability/metrics-spec.md` — 统一指标与标签基数规范（单一事实源）
- `server-go/internal/metrics/registry.go`, `client_beacon.go` — 统一指标注册表与受控基数前端遥测接收器
- `deploy/observability/vmagent.yml`, `alerts/openwyd-alerts.yml`, `grafana/provisioning/**`, `grafana/dashboards/openwyd-server-overview.json`, `openwyd-client-webgl.json` — VictoriaMetrics + Grafana 完整配置
- `compose.observability.yaml` — 本地一键拉起可观测性栈的 Compose 叠加文件
- `server-go/cmd/loadgen/main.go` + `loadgen_test.go` — 7.69 协议多机器人并发压测器
- `tools/deploy/test_bake_and_ci.py`, `test_helm_manifests.py`, `test_backup_restore_drill.py`, `test_observability_config.py` — 基础设施即代码 TDD 测试套件
- `docs/research/07-capacity-and-launch-report.md` — 压测容量评估与上线验收报告

---

### Task 1: 多架构 `docker-bake.hcl` 与 CI/CD 安全发布流水线

**Files:**
- Modify: `docker-bake.hcl`
- Create: `.github/workflows/ci-release.yml`, `docker/gateway-go.Dockerfile`
- Test: `tools/deploy/test_bake_and_ci.py`

**Interfaces:**
- Consumes: `docker/{server,wsproxy,web,dbsrv-go}.Dockerfile`、`docker-bake.hcl`。
- Produces: 包含 `server`, `dbsrv-go`, `gateway-go`, `wsproxy`, `web` 5 个 `linux/amd64` + `linux/arm64` 目标的 `docker-bake.hcl` 与自动化 CI/安全扫描/镜像发布工作流。

- [ ] **Step 1: 编写失败测试 `tools/deploy/test_bake_and_ci.py`**

执行 `docker buildx bake --print` 解析 JSON，断言：
1. `target` 包含 `server`、`dbsrv-go`、`gateway-go`、`wsproxy`、`web`；
2. 每个目标的 `platforms` 均包含 `linux/amd64` 与 `linux/arm64`；
3. `.github/workflows/ci-release.yml` 包含 Go/C++/Python/Node 测试作业、Trivy 扫描步骤且无硬编码密钥。

- [ ] **Step 2: 运行测试确认失败**

Run:
```bash
python3 -m unittest discover -s tools/deploy -p 'test_bake_and_ci.py' -v
```
Expected: FAIL（`dbsrv-go`/`gateway-go` 目标与 `ci-release.yml` 尚未创建）。

- [ ] **Step 3: 更新 `docker-bake.hcl`、创建 `docker/gateway-go.Dockerfile`（非 root UID `10001`）与 `.github/workflows/ci-release.yml`**

- [ ] **Step 4: 运行测试确认通过**

Run:
```bash
python3 -m unittest discover -s tools/deploy -p 'test_bake_and_ci.py' -v
```
Expected: 全部测试 `PASS`。

- [ ] **Step 5: 提交**

```bash
git add docker-bake.hcl docker/gateway-go.Dockerfile .github/workflows/ci-release.yml tools/deploy/test_bake_and_ci.py
git commit -m "build(deploy): add multi-arch bake targets and CI release pipeline"
```

---

### Task 2: Kubernetes 生产 Helm Chart 与网络隔离安全契约

**Files:**
- Create: `deploy/helm/openwyd/Chart.yaml`, `values.yaml`, `values-prod.yaml`, `templates/_helpers.tpl`, `templates/postgres-statefulset.yaml`, `templates/dbsrv-deployment.yaml`, `templates/tmsrv-statefulset.yaml`, `templates/gateway-deployment.yaml`, `templates/web-deployment.yaml`, `templates/ingress.yaml`, `templates/networkpolicy.yaml`, `templates/pdb-hpa.yaml`
- Test: `tools/deploy/test_helm_manifests.py`

**Interfaces:**
- Consumes: Task 1 镜像目标与 Phase 05/06 服务端口拓扑（`web:80`, `gateway-go:8282`, `tmsrv:8281`, `dbsrv-go:7514/7515`, `postgres:5432`）。
- Produces: 可通过 `helm lint` 与 `helm template` 渲染的完整 K8s 生产编排清单，默认开启非 root `securityContext`、探针、资源限额、PDB/HPA 与端口最小权限 NetworkPolicy。

- [ ] **Step 1: 编写失败测试 `tools/deploy/test_helm_manifests.py`**

通过 `helm lint deploy/helm/openwyd` 与 `helm template openwyd deploy/helm/openwyd -f deploy/helm/openwyd/values-prod.yaml` 渲染全部 YAML，断言：
1. `helm lint` 退出码 `0`；
2. 每个 Deployment/StatefulSet 均配置 `livenessProbe`、`readinessProbe`、`resources.requests/limits` 与 `runAsNonRoot: true`；
3. `postgres`、`dbsrv-go`、`tmsrv` Service 类型仅为 `ClusterIP`（禁止 `NodePort`/`LoadBalancer`）；
4. 存在 `NetworkPolicy` 严格限制 `:5432` 仅允许 `dbsrv-go` 访问、`:7514`/`:7515` 仅允许 `tmsrv` 访问；
5. `values-prod.yaml` 强制使用 `existingSecret`（不含明文 `password`）。

- [ ] **Step 2: 运行测试确认失败**

Run:
```bash
python3 -m unittest discover -s tools/deploy -p 'test_helm_manifests.py' -v
```
Expected: FAIL（`deploy/helm/openwyd` 不存在）。

- [ ] **Step 3: 编写 `deploy/helm/openwyd/` 完整 Chart 与模板**

- [ ] **Step 4: 运行测试确认通过**

Run:
```bash
python3 -m unittest discover -s tools/deploy -p 'test_helm_manifests.py' -v
```
Expected: 全部测试 `PASS`。

- [ ] **Step 5: 提交**

```bash
git add deploy/helm/openwyd/ tools/deploy/test_helm_manifests.py
git commit -m "feat(deploy): add production Kubernetes Helm chart with strict NetworkPolicy"
```

---

### Task 3: PostgreSQL 备份、校验与异库恢复自动化演练

**Files:**
- Create: `deploy/scripts/pg_backup_restore_drill.sh`
- Test: `tools/deploy/test_backup_restore_drill.py`

**Interfaces:**
- Consumes: Phase 05 PostgreSQL Schema 与 `psql`/`pg_dump`/`pg_restore`（或 Docker `postgres:16-alpine`）。
- Produces:
  - `deploy/scripts/pg_backup_restore_drill.sh --source-dsn ... --restore-dsn ... --backup-dir ...`：执行 `pg_dump -Fc`、生成 `.sha256`、校验归档目录、导入目标库并比对 `accounts`/`characters`/`character_items`/`guilds` 表行数与核心校验和。

- [ ] **Step 1: 编写失败测试 `tools/deploy/test_backup_restore_drill.py`**

测试两条路径：
1. 正常路径：起两台临时 `postgres:16-alpine` 容器，向源库灌入 Phase 05 Schema 与测试账号/角色/装备，运行脚本恢复至空库，断言退出码 `0` 且目标库行数与数据完全一致；
2. 篡改故障路径：故意破坏 `.dump` 字节后调用校验恢复，断言脚本返回非零退出码并报校验失败。

- [ ] **Step 2: 运行测试确认失败**

Run:
```bash
python3 -m unittest discover -s tools/deploy -p 'test_backup_restore_drill.py' -v
```
Expected: FAIL（脚本不存在）。

- [ ] **Step 3: 实现 `deploy/scripts/pg_backup_restore_drill.sh`（开启 `set -euo pipefail`）**

- [ ] **Step 4: 运行真实 Docker PostgreSQL 备份恢复演练测试确认通过**

Run:
```bash
python3 -m unittest discover -s tools/deploy -p 'test_backup_restore_drill.py' -v
```
Expected: 正常恢复与损坏检测均 `PASS`。

- [ ] **Step 5: 提交**

```bash
git add deploy/scripts/pg_backup_restore_drill.sh tools/deploy/test_backup_restore_drill.py
git commit -m "feat(deploy): add verified PostgreSQL backup and restore drill script"
```

---

### Task 4: 统一指标规范（`/metrics`）与受控基数前端 WebGL 遥测

**Files:**
- Create: `docs/observability/metrics-spec.md`, `server-go/internal/metrics/registry.go`, `server-go/internal/metrics/client_beacon.go`
- Modify: `server-go/internal/dbsrv/sidecar_http.go`, `server-go/cmd/gateway-go/main.go`
- Test: `server-go/internal/metrics/metrics_test.go`

**Interfaces:**
- Consumes: Phase 05 `dbsrv-go` 与 `gateway-go`。
- Produces:
  - 单一事实源 `docs/observability/metrics-spec.md` 定义全部正式指标名：
    - `openwyd_online_players`
    - `openwyd_tick_duration_seconds`
    - `openwyd_gateway_packets_total`
    - `openwyd_gateway_packet_latency_seconds`
    - `openwyd_db_query_duration_seconds`
    - `openwyd_disconnects_total`
    - `openwyd_client_gl_errors_total`
    - `openwyd_client_fps_bucket`（Histogram `openwyd_client_fps`）
  - `metrics.ClientBeaconHandler`（`POST /v1/telemetry/client`）：仅接受白名单枚举标签 `platform ∈ {web,desktop,android,ios}`、`display_mode ∈ {optimized,legacy}`、`scene ∈ {select_server,select_char,field,unknown}`，非法枚举自动归入 `unknown`，并对单 IP 限流。

- [ ] **Step 1: 编写失败测试 `server-go/internal/metrics/metrics_test.go`**

断言：
1. `/metrics` 暴露文本包含 `metrics-spec.md` 规定的全部 8 项核心指标；
2. 向 `ClientBeaconHandler` 发送 500 个随机恶意 `platform`/`scene` 字符串，指标序列基数严格 `<= 4 * 2 * 4 = 32`（杜绝基数爆炸）；
3. 超大 JSON 体（`> 4 KB`）返回 HTTP `413` 拒绝。

- [ ] **Step 2: 运行测试确认失败**

Run:
```bash
cd server-go && go test ./internal/metrics/... -v
```
Expected: FAIL（包未定义）。

- [ ] **Step 3: 编写 `metrics-spec.md` 并实现 `registry.go`、`client_beacon.go` 及服务挂载**

- [ ] **Step 4: 运行 Go 单测确认通过**

Run:
```bash
cd server-go && go test -race ./internal/metrics/... -v
```
Expected: 全部测试 `PASS`。

- [ ] **Step 5: 提交**

```bash
git add docs/observability/metrics-spec.md server-go/internal/metrics/ server-go/internal/dbsrv/sidecar_http.go server-go/cmd/gateway-go/main.go
git commit -m "feat(observability): define unified metrics spec and cardinality-bounded client telemetry"
```

---

### Task 5: VictoriaMetrics + vmalert + Grafana 看板与告警编排

**Files:**
- Create: `compose.observability.yaml`, `deploy/observability/vmagent.yml`, `deploy/observability/alerts/openwyd-alerts.yml`, `deploy/observability/grafana/provisioning/datasources/victoriametrics.yml`, `deploy/observability/grafana/provisioning/dashboards/dashboards.yml`, `deploy/observability/grafana/dashboards/openwyd-server-overview.json`, `deploy/observability/grafana/dashboards/openwyd-client-webgl.json`
- Test: `tools/deploy/test_observability_config.py`

**Interfaces:**
- Consumes: Task 4 `docs/observability/metrics-spec.md` 与服务 `/metrics` 端点。
- Produces: 一键可起的 VictoriaMetrics + vmagent + vmalert + Grafana（端口 `:3000`）可观测性编排，预置服务端总览看板、客户端 WebGL 看板与 5 条关键告警规则（`HighTickLatency`, `HighDisconnectRate`, `PostgresDown`, `DbsrvDown`, `ClientGlErrorsDetected`）。

- [ ] **Step 1: 编写失败测试 `tools/deploy/test_observability_config.py`**

断言：
1. `docker compose -f compose.observability.yaml config` 返回码 `0`；
2. 两份 Grafana JSON 看板格式有效，且所有 `expr` 中引用的 `openwyd_*` 指标名均在 `docs/observability/metrics-spec.md` 中声明；
3. `openwyd-alerts.yml` 包含全部 5 条必填告警且所有 `openwyd_*` 指标名与 `metrics-spec.md` 一致。

- [ ] **Step 2: 运行测试确认失败**

Run:
```bash
python3 -m unittest discover -s tools/deploy -p 'test_observability_config.py' -v
```
Expected: FAIL（配置文件不存在）。

- [ ] **Step 3: 编写 VictoriaMetrics / vmagent / vmalert / Grafana 配置文件与 `compose.observability.yaml`**

- [ ] **Step 4: 运行配置校验测试并实启可观测性栈健康验证**

Run:
```bash
python3 -m unittest discover -s tools/deploy -p 'test_observability_config.py' -v
docker compose -f compose.observability.yaml up -d
sleep 5
curl -fsS http://127.0.0.1:8428/health
curl -fsS http://127.0.0.1:3000/api/health
docker compose -f compose.observability.yaml down
```
Expected: 单测 `PASS`，VictoriaMetrics `:8428/health` 与 Grafana `:3000/api/health` 均返回健康状态。

- [ ] **Step 5: 提交**

```bash
git add compose.observability.yaml deploy/observability/ tools/deploy/test_observability_config.py
git commit -m "feat(observability): add VictoriaMetrics, vmalert rules, and provisioned Grafana dashboards"
```

---

### Task 6: 多机器人 7.69 协议并发压测器与上线容量验收报告

**Files:**
- Create: `server-go/cmd/loadgen/main.go`, `server-go/cmd/loadgen/runner.go`, `docs/research/07-capacity-and-launch-report.md`
- Test: `server-go/cmd/loadgen/loadgen_test.go`

**Interfaces:**
- Consumes: Phase 05 `internal/protocol`（`INITCODE` + `CPSock` 加密）、运行中的全栈服务（含 PostgreSQL + Observability）。
- Produces:
  - `loadgen --target 127.0.0.1:8281 --bots 100 --duration 60s --ramp 10s --max-p99-ms 150 --max-error-rate 0.01 --report-json /tmp/loadgen-report.json`
  - 若 `p99 > max-p99-ms` 或 `errorRate > max-error-rate` 强制返回非零退出码（可作为 CI/上线硬门禁）
  - `docs/research/07-capacity-and-launch-report.md`（真实压测曲线、瓶颈记录、资源配额建议与最终上线签字表）。

- [ ] **Step 1: 编写失败测试 `server-go/cmd/loadgen/loadgen_test.go`**

起一个进程内模拟 7.69 TCP 服务器，验证：
1. 10 并发机器人完成 `INITCODE` → `_MSG_AccountLogin` → `_MSG_Action` 往返且满足 SLO 时返回码 `0`；
2. 模拟服务器人为注入 200ms 延迟突破 `--max-p99-ms 50` 时，`loadgen` 返回非零退出码并输出超标指标 JSON。

- [ ] **Step 2: 运行测试确认失败**

Run:
```bash
cd server-go && go test ./cmd/loadgen/... -v
```
Expected: FAIL（包未实现）。

- [ ] **Step 3: 实现 `server-go/cmd/loadgen/{runner,main}.go`**

- [ ] **Step 4: 运行单元测试 + 对本地完整容器栈（含 PostgreSQL 与可观测性栈）执行实测压测，记录真实指标至 `docs/research/07-capacity-and-launch-report.md`**

Run:
```bash
cd server-go && go test -race ./cmd/loadgen/... -v
go run ./cmd/loadgen --target 127.0.0.1:8281 --bots 50 --duration 30s --ramp 5s --max-p99-ms 150 --max-error-rate 0.01 --report-json /tmp/loadgen-report.json
```
Expected: 单测与实测均返回码 `0`（或如实记录发现的容量瓶颈与调优结论），报告内所有数字来源于真实 `/tmp/loadgen-report.json` 与 VictoriaMetrics 实测值。

- [ ] **Step 5: 提交**

```bash
git add server-go/cmd/loadgen/ docs/research/07-capacity-and-launch-report.md
git commit -m "feat(deploy): add 7.69 multi-bot load generator and capacity acceptance report"
```
