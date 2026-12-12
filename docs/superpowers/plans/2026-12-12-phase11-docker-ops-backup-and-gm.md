# Phase 11: Docker Compose Production Ops, PostgreSQL Backup Drill & Internal GM Console Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 在纯 Docker 与 `docker compose` 架构下（不引入 Kubernetes/Helm/Prometheus/Grafana），补齐正式开服必需的 PostgreSQL 自动化备份/恢复演练、内网鉴权 GM 运维与经济审计台、以及一键开服/升级/回滚脚本与文档。

**Architecture:** 复用 `compose.yaml` + `compose.postgres.yaml` + `compose.prod.yaml` 编排；新增 `deploy/scripts/pg_backup_restore.sh` 实现 `pg_dump` 压缩校验与异库恢复演练；在 `dbsrv-go` `:7515` 内网端口新增受 Bearer Token 保护的 `/v1/admin/*` GM 运维接口与轻量只读/操作 HTML 管理页（仅限内网/SSH 隧道访问）；提供一键部署与健康巡检脚本 `deploy/scripts/compose_ops.sh` 与完整开服运维手册。

**Tech Stack:** Docker & `docker compose`、PostgreSQL 16（`pg_dump` / `pg_restore`）、Go 1.22（`dbsrv-go` admin API）、Bash / Python 3（自动化演练测试）。

**Spec:**
- `docs/superpowers/plans/2026-12-12-wydm-launch-roadmap.md`
- `docs/linux-docker.md`

---

## Global Constraints

- 严格限定为 **Docker + `docker compose`** 方案，不引入 K8s/Helm/VictoriaMetrics/Grafana。
- 所有 `/v1/admin/*` 接口必须强校验 `OPENWYD_ADMIN_TOKEN`（常量时间比较 `subtle.ConstantTimeCompare`），未配置 Token 时默认关闭管理接口并返回 `403`。
- 备份脚本必须 `set -euo pipefail`，支持 SHA-256 校验与异库恢复演练，绝不允许 0 字节损坏归档静默通过。

## Review Focus

1. **GM 接口未鉴权暴露导致全服被删档或刷装**：若未校验 `OPENWYD_ADMIN_TOKEN` 或被 Nginx 意外反代到公网，后果致命 — 由 Task 2 的鉴权拒绝测试与 Nginx 配置校验钉死。
2. **损坏或空备份归档静默成功**：`pg_dump` 管道失败被忽略会导致事故时无档可恢 — 由 Task 1 的篡改归档必败演练测试钉死。
3. **平滑重启/升级时在线玩家未落盘导致回档**：重启脚本若直接 `docker compose down` 强杀 `tmsrv` 而不先触发优雅保存退出，会丢失最后几分钟数据 — 由 Task 3 的优雅停机与重启保数据测试钉死。
4. **日志无限膨胀打满宿主机磁盘**：Docker 容器若未配置 `json-file` `max-size`/`max-file`，长期运行会耗尽磁盘 — 由 Task 3 的 Compose 静态校验测试钉死。
5. **GM 封号/发奖无操作审计记录**：任何 GM 写操作必须写入 PostgreSQL `item_audit_logs` / `admin_audit_logs` 留痕 — 由 Task 2 的审计落库单测钉死。

---

## File Structure

- `deploy/scripts/pg_backup_restore.sh` + `tools/deploy/test_pg_backup_restore.py` — PG 定时备份、SHA-256 校验与异库恢复自动化演练
- `compose.backup.yaml` — 可选定时备份 Sidecar 服务（纯 Docker Compose）
- `server-go/internal/dbsrv/admin_http.go` + `admin_http_test.go` — Bearer Token 鉴权的 GM 运维 API（账号查询/封禁/解封、赛季配置切换、`item_audit_logs` 查询、服务健康摘要）
- `deploy/scripts/compose_ops.sh` + `docs/linux-docker.md` — 一键启动、优雅重启、健康巡检、版本回滚脚本与正式开服手册

---

### Task 1: PostgreSQL 自动化备份、完整性校验与异库恢复演练

**Files:**
- Create: `deploy/scripts/pg_backup_restore.sh`, `compose.backup.yaml`, `tools/deploy/test_pg_backup_restore.py`

**Interfaces:**
- Produces:
  - `deploy/scripts/pg_backup_restore.sh backup --out-dir <dir>`（产出 `.dump` + `.sha256`，保留最近 N 份）
  - `deploy/scripts/pg_backup_restore.sh verify --archive <file>`（校验 SHA-256 并拉起临时验证库执行 `pg_restore` 与关键表行数核对）
  - `deploy/scripts/pg_backup_restore.sh restore --archive <file> --confirm`（生产恢复）。

- [x] **Step 1: 编写失败测试 `tools/deploy/test_pg_backup_restore.py`**

覆盖：对运行中的 `openwyd-postgres-1` 执行真实 `backup` → `verify`（恢复至临时库并校验 `accounts`/`characters`/`season_progress` 表存在）→ 篡改归档 1 字节后再次 `verify` 必须返回非零退出码。

- [x] **Step 2: 运行测试确认失败**

Run:
```bash
python3 -m unittest discover -s tools/deploy -p 'test_pg_backup_restore.py' -v
```
Expected: FAIL。

- [x] **Step 3: 实现 `deploy/scripts/pg_backup_restore.sh` 与 `compose.backup.yaml`**

- [x] **Step 4: 在真实 `openwyd-postgres-1` 上运行完整备份恢复与篡改必败演练**

Run:
```bash
python3 -m unittest discover -s tools/deploy -p 'test_pg_backup_restore.py' -v
```
Expected: 100% PASS。

- [x] **Step 5: 提交**

```bash
git add deploy/scripts/pg_backup_restore.sh compose.backup.yaml tools/deploy/test_pg_backup_restore.py
git commit -m "feat(ops): add PostgreSQL backup, SHA-256 verification, and restore drill for Docker Compose"
```

---

### Task 2: 内网鉴权 GM 运维与经济审计 API（`dbsrv-go` `:7515/v1/admin/*`）

**Files:**
- Create: `server-go/internal/dbsrv/admin_http.go`, `server-go/internal/dbsrv/admin_http_test.go`
- Modify: `server-go/internal/dbsrv/sidecar_http.go`, `server-go/internal/store/accounts.go`, `server-go/internal/store/wydm_ext.go`, `docker/nginx.prod.conf`（显式拒绝 `/v1/admin` 从公网访问）

**Interfaces:**
- Produces:
  - `GET /v1/admin/summary`（在线会话数、账号/角色总数、当前活跃赛季、DB 健康态）
  - `POST /v1/admin/accounts/{name}/ban` & `/unban`（写入审计日志）
  - `GET /v1/admin/audit/items?character_id=<id>&limit=<n>`（查询 `item_audit_logs`）
  - `PUT /v1/admin/seasons/active`（切换活跃赛季配置）。

- [x] **Step 1: 编写失败测试 `server-go/internal/dbsrv/admin_http_test.go`**

覆盖：未配 Token 返回 `403`、错误 Token 返回 `401`、正确 Token 成功封禁/解封/查审计/切赛季且所有写操作记录审计日志。

- [x] **Step 2: 运行测试确认失败**

Run:
```bash
cd server-go && go test -race ./internal/dbsrv/... -run TestAdminHTTP -v
```
Expected: FAIL。

- [x] **Step 3: 实现 `admin_http.go` 并在 `docker/nginx.prod.conf` 明确屏蔽 `/v1/admin`**

- [x] **Step 4: 运行 Go 全量 `-race` 测试确认通过**

Run:
```bash
cd server-go && go test -race -count=1 ./...
```
Expected: PASS。

- [x] **Step 5: 提交**

```bash
git add server-go/ docker/nginx.prod.conf
git commit -m "feat(admin): add token-protected internal GM ops and item audit API"
```

---

### Task 3: Docker Compose 一键开服、优雅重启脚本与正式开服手册

**Files:**
- Create: `deploy/scripts/compose_ops.sh`, `tools/deploy/test_compose_ops.py`
- Modify: `compose.prod.yaml`（添加 `logging` 轮转与 `deploy.resources.limits`）, `docs/linux-docker.md`

**Interfaces:**
- Produces:
  - `deploy/scripts/compose_ops.sh {up|status|health|graceful-restart|backup}`
  - 完整中文/英文正式开服步骤（`.env` 准备、TLS 证书挂载、首次启动、备份定时任务、故障恢复）。

- [x] **Step 1: 编写失败测试 `tools/deploy/test_compose_ops.py` 校验 `compose.prod.yaml` 日志轮转、资源限额与 `compose_ops.sh health` 输出**

- [x] **Step 2: 运行测试确认失败**

Run:
```bash
python3 -m unittest discover -s tools/deploy -p 'test_compose_ops.py' -v
```
Expected: FAIL。

- [x] **Step 3: 实现 `compose_ops.sh`、补充 `compose.prod.yaml` 运维配置并更新 `docs/linux-docker.md`**

- [x] **Step 4: 运行测试并实测 `compose_ops.sh health` 验证全部 5 个容器健康**

Run:
```bash
python3 -m unittest discover -s tools/deploy -p 'test_*.py' -v
bash deploy/scripts/compose_ops.sh health
```
Expected: 全部 PASS。

- [x] **Step 5: 提交**

```bash
git add deploy/scripts/compose_ops.sh compose.prod.yaml docs/linux-docker.md tools/deploy/test_compose_ops.py
git commit -m "docs(ops): add Docker Compose lifecycle scripts, log rotation, and production runbook"
```

---

## Completion Record (2026-12-12)
- Branch: `feat/wydm-launch-08-12`, commits `8939670..897065b`
- All 3 tasks implemented, independently reviewed, and verified (Python `tools/deploy/test_*.py` 33/33 PASS including live PG backup/verify/tamper drill & stubbed `graceful-restart`, Go `-race` 10/10 packages PASS with `0005_admin_audit_logs`, `bash deploy/scripts/compose_ops.sh health` 5/5 healthy on `-p openwyd`).
