# OpenWyd Linux & Docker 正式开服与运维手册 (Production Docker Compose Runbook)

本文档提供 OpenWyd 在 Linux + Docker Compose 下的**生产开服运维手册（中文 / English）**，并保留本地开发、多平台构建与 Sanitizer 调试参考。

---

## 1. 生产架构概览 (Production Architecture)

```text
Browser / WASM
   │  HTTPS :443 / WSS :443 (/ws) / Auth API (/api/auth/*)
   ▼
web (Nginx TLS 1.2/1.3, 唯一对外暴露 80/443)
   ├── /ws         ──▶ gateway (Go gateway-go :8282, non-root UID 10001) ──▶ tmsrv (:8281)
   ├── /api/auth/* ──▶ dbsrv   (Go dbsrv-go   :7515)                     ──▶ postgres (:5432)
   └── /v1/admin*  ──▶ 403 Forbidden (仅限内网 / SSH 隧道直连 dbsrv:7515)
                                                              ▲
                                                pg-backup (可选自动备份 sidecar)
```

生产安全与运维基线（由 `compose.prod.yaml` 强制保障）：
- **端口收敛**：仅 `web` 发布宿主机 `80` / `443` 端口；`postgres`、`dbsrv`、`tmsrv`、`gateway` 全部仅在内网通信（`ports: !reset []`）。
- **无弱默认密码**：`compose.prod.yaml` 强制校验 `OPENWYD_PG_PASSWORD`，禁止 `openwyd_dev` 与公共演示自动建号（`OPENWYD_ENV=production`、`OPENWYD_PUBLIC_DEMO=0`）。
- **日志轮转与资源限额**：全部 5 个活跃服务均启用 `json-file` 日志轮转（`max-size: 10m`、`max-file: 5`）及 `deploy.resources.limits`（CPU / 内存上限）。
- **优雅停机保护**：`tmsrv`、`dbsrv`、`postgres` 均配置 `stop_grace_period: 30s`，确保收到 `SIGTERM` 时有充足时间将在线玩家内存存档刷写落库。

---

## 2. 生产开服前准备 (Pre-Launch Setup)

### 2.1 准备 `.env` 环境变量文件

从模板复制并填充强密钥，**切勿提交真实 `.env` 到 Git 仓库**：

```bash
cp .env.example .env
chmod 600 .env
```

生成高强度随机密钥（推荐 32 字节以上）：

```bash
# PostgreSQL 强密码（必填）
openssl rand -base64 32

# 内网 GM / Admin API Bearer Token（按需启用；留空则 /v1/admin/* 全部返回 403）
openssl rand -hex 32
```

编辑 `.env`，确认关键变量：

```dotenv
OPENWYD_ENV=production
OPENWYD_PUBLIC_DEMO=0

OPENWYD_PG_DB=openwyd
OPENWYD_PG_USER=openwyd
OPENWYD_PG_PASSWORD=<替换为高强度随机密码>

# TLS 证书目录（必须包含 fullchain.pem 和 privkey.pem）
OPENWYD_TLS_CERT_DIR=/etc/letsencrypt/live/game.example.com

# 公网入口端口（仅 web 暴露）
OPENWYD_HTTP_PORT=80
OPENWYD_HTTPS_PORT=443

# 允许连接 /ws 的浏览器 Origin 白名单（逗号分隔；留空为严格同源校验）
OPENWYD_GATEWAY_ALLOWED_ORIGINS=https://game.example.com
OPENWYD_GATEWAY_PING_INTERVAL=30s
OPENWYD_GATEWAY_IDLE_TIMEOUT=90s
OPENWYD_GATEWAY_MAX_CONNECTIONS=1000
OPENWYD_GATEWAY_MAX_CONNECTIONS_PER_IP=20
OPENWYD_GATEWAY_RATE_LIMIT_PER_SEC=10
OPENWYD_GATEWAY_RATE_LIMIT_BURST=20

# 内网 GM API Token（通过 SSH 隧道调用 dbsrv:7515/v1/admin/* 时使用）
OPENWYD_ADMIN_TOKEN=<替换为随机 hex token，不启用则留空>
```

### 2.2 准备与挂载 TLS 证书 (TLS Certificate Mounting)

`compose.prod.yaml` 将宿主机的 `${OPENWYD_TLS_CERT_DIR}` 只读挂载至 `web` 容器的 `/etc/nginx/certs:ro`，`docker/nginx.prod.conf` 读取以下两个文件：
- `${OPENWYD_TLS_CERT_DIR}/fullchain.pem`
- `${OPENWYD_TLS_CERT_DIR}/privkey.pem`

**生产环境（Let's Encrypt / Certbot 示例）：**

```bash
sudo certbot certonly --standalone -d game.example.com
# 确保宿主机证书目录可读（如使用符号链接，建议复制到专用目录或同步挂载 archive）
sudo mkdir -p /opt/openwyd/certs
sudo cp -L /etc/letsencrypt/live/game.example.com/fullchain.pem /opt/openwyd/certs/fullchain.pem
sudo cp -L /etc/letsencrypt/live/game.example.com/privkey.pem   /opt/openwyd/certs/privkey.pem
sudo chmod 644 /opt/openwyd/certs/fullchain.pem
sudo chmod 600 /opt/openwyd/certs/privkey.pem
```

在 `.env` 中设置 `OPENWYD_TLS_CERT_DIR=/opt/openwyd/certs`。续签证书后无缝重载 Nginx：

```bash
docker compose -f compose.yaml -f compose.postgres.yaml -f compose.prod.yaml exec web nginx -s reload
```

**预发/内网演练自签证书（仅用于测试）：**

```bash
mkdir -p ./docker/certs
openssl req -x509 -nodes -newkey rsa:2048 -days 30 \
  -subj "/CN=localhost" \
  -keyout ./docker/certs/privkey.pem \
  -out ./docker/certs/fullchain.pem
```

---

## 3. 首次启动与验证 (First Startup & Health Check)

### 3.1 直接使用 Docker Compose 启动

先校验合成后的生产配置（确认无缺漏变量、无语法错误）：

```bash
docker compose -f compose.yaml -f compose.postgres.yaml -f compose.prod.yaml config >/dev/null
```

首次构建并后台启动（含自动备份 sidecar 时追加 `-f compose.backup.yaml`）：

```bash
docker compose -f compose.yaml -f compose.postgres.yaml -f compose.prod.yaml up -d --build
# 如同时启用自动定时备份 sidecar：
docker compose -f compose.yaml -f compose.postgres.yaml -f compose.prod.yaml -f compose.backup.yaml up -d --build
```

### 3.2 使用一键运维脚本 `deploy/scripts/compose_ops.sh`

```bash
# 生产一键构建并开服（自动等待并执行全链路健康巡检）
deploy/scripts/compose_ops.sh --mode prod --with-backup up --build

# 查看容器状态
deploy/scripts/compose_ops.sh status

# 一键健康巡检（逐服务检查容器状态、Docker healthcheck、web/dbsrv/gateway /healthz 与 pg_isready）
deploy/scripts/compose_ops.sh health
```

`compose_ops.sh` 支持的全部子命令与常用参数：

| 子命令 / Subcommand | 说明 / Description |
| --- | --- |
| `up [--build] [--no-wait]` | 启动整套服务并在就绪后执行 `health` 巡检 |
| `status` | 输出指定 `--project` 下所有容器的运行状态与端口 |
| `health` | 校验 `postgres`、`dbsrv`、`tmsrv`、`gateway`/`wsproxy`、`web` 全部健康；全部通过返回 `0`，任一异常返回非 `0` |
| `graceful-restart [--skip-backup] [--backup-dir <dir>] [--stop-timeout 30]` | 先执行校验通过的 PG 快照备份，再按 `SIGTERM` + 30s 超时优雅停服并按依赖顺序拉起与健康校验 |
| `backup [--out-dir <dir>] [--retain 14] [--no-verify]` | 委托 `deploy/scripts/pg_backup_restore.sh` 执行 `backup` + 临时异库 `verify` 校验 |
| `down [--volumes] [--stop-timeout 30]` | 先优雅停止 `tmsrv` / `dbsrv` 落盘，再执行 `docker compose down`（默认保留数据卷） |

通用参数：`--mode auto|dev|prod`（默认自动识别运行中的 `gateway` / `wsproxy`）、`--project <name>`（默认 `openwyd`）、`--with-backup`（附加 `compose.backup.yaml`）。

---

## 4. 自动备份与恢复演练 (Automated Backup & Restore Drill)

### 4.1 自动定时备份（推荐：Compose Sidecar `compose.backup.yaml`）

`compose.backup.yaml` 启动轻量的 `pg-backup` 容器，定期通过 `deploy/scripts/pg_backup_restore.sh loop` 执行压缩 `pg_dump -Fc`、生成 `.sha256` 校验文件、按保留份数清理旧档，并自动在临时隔离库中执行 `pg_restore` 核验核心表（`accounts`、`characters`、`season_progress`、`kefra_state`、`royal_arena_results`、`season_configs`）：

```bash
docker compose \
  -f compose.yaml -f compose.postgres.yaml -f compose.prod.yaml -f compose.backup.yaml \
  up -d pg-backup
```

关键环境变量（可在 `.env` 中覆盖）：
- `OPENWYD_BACKUP_INTERVAL_SEC`：备份周期秒数（默认 `86400`，即每日一次）
- `OPENWYD_BACKUP_RETAIN`：保留最近 N 份备份（默认 `14`）
- `OPENWYD_BACKUP_VERIFY`：备份后是否立即执行异库恢复演练校验（默认 `1`）

### 4.2 宿主机手工备份 / Cron 定时任务

若需直接落盘到宿主机目录（方便同步至对象存储 / 异地备份）：

```bash
# 单次备份 + SHA-256 与异库恢复校验
deploy/scripts/compose_ops.sh backup --out-dir /var/backups/openwyd --retain 14

# 或直接调用底层备份工具
deploy/scripts/pg_backup_restore.sh backup --out-dir /var/backups/openwyd --retain 14
deploy/scripts/pg_backup_restore.sh verify --archive /var/backups/openwyd/<archive>.dump
```

宿主机 Crontab 示例（每天凌晨 04:00 备份并校验）：

```cron
0 4 * * * cd /opt/openwyd && /opt/openwyd/deploy/scripts/compose_ops.sh backup --out-dir /var/backups/openwyd --retain 14 >> /var/log/openwyd-backup.log 2>&1
```

### 4.3 灾难恢复演练与生产恢复 (Restore Drill & Recovery)

1. **只读核验备份完整性（零影响线上库）**：
   ```bash
   deploy/scripts/pg_backup_restore.sh verify --archive /var/backups/openwyd/<archive>.dump
   ```
   该命令会先核验 `.sha256` 文件，若文件被篡改哪怕 1 字节即中止；随后创建独立临时库还原并检查 6 张核心表行数，最后自动删除临时库。

2. **正式恢复到目标库（高危操作，必须停止写流量并显式传入 `--confirm`）**：
   ```bash
   # 1) 按顺序优雅停止游戏逻辑服与 DB 代理（先停 tmsrv 刷盘，再停 dbsrv），防止并发写入
   docker compose -f compose.yaml -f compose.postgres.yaml -f compose.prod.yaml stop -t 30 tmsrv
   docker compose -f compose.yaml -f compose.postgres.yaml -f compose.prod.yaml stop -t 30 dbsrv

   # 2) 单事务原子还原（自动校验 SHA-256）
   deploy/scripts/pg_backup_restore.sh restore \
     --archive /var/backups/openwyd/<archive>.dump \
     --confirm

   # 3) 按依赖顺序拉起服务并巡检
   deploy/scripts/compose_ops.sh --mode prod up
   ```

---

## 5. 内网 GM / Admin API 访问方式 (Internal GM API via SSH Tunnel)

`dbsrv-go` 在容器内网端口 `:7515` 提供受 `OPENWYD_ADMIN_TOKEN`（常量时间校验 Bearer Token）保护的 `/v1/admin/*` 运维与审计接口：
- 公网 `web`（`docker/nginx.prod.conf`）对 `/v1/admin`、`/api/admin`、`/api/v1/admin` 全部硬性返回 **`403 Forbidden`**，绝不对外暴露。
- 若 `.env` 中 `OPENWYD_ADMIN_TOKEN` 为空，`/v1/admin/*` 默认保持关闭并返回 `403`。

### 5.1 通过 SSH 隧道安全访问（推荐）

从运维人员本机建立 SSH 隧道进入生产宿主机，并通过容器内网 IP（或宿主机 `docker exec`）访问 `dbsrv:7515`：

```bash
# 方式 A：先在生产宿主机查询 dbsrv 在 Docker 网络中的内网 IP
DBSRV_IP="$(docker inspect -f '{{range .NetworkSettings.Networks}}{{.IPAddress}}{{end}}' openwyd-dbsrv-1)"
echo "$DBSRV_IP"

# 在本机建立 SSH 本地端口转发（仅绑定本机 127.0.0.1:17515，不对外开放）
ssh -N -L 127.0.0.1:17515:${DBSRV_IP}:7515 ops@prod-server.example.com
```

在另一个终端中携带 `OPENWYD_ADMIN_TOKEN` 调用接口：

```bash
export OPENWYD_ADMIN_TOKEN="<与生产 .env 一致的强 Token>"

# 1) 查看在线会话、账号/角色总数、当前活跃赛季与 DB 健康态
curl -sS -H "Authorization: Bearer ${OPENWYD_ADMIN_TOKEN}" \
  http://127.0.0.1:17515/v1/admin/summary | jq .

# 2) 封禁 / 解封账号（自动写入 admin 审计日志）
curl -sS -X POST \
  -H "Authorization: Bearer ${OPENWYD_ADMIN_TOKEN}" \
  -H "Content-Type: application/json" \
  -d '{"reason":"macro_abuse","actor":"gm_ops"}' \
  http://127.0.0.1:17515/v1/admin/accounts/PLAYER01/ban | jq .

curl -sS -X POST \
  -H "Authorization: Bearer ${OPENWYD_ADMIN_TOKEN}" \
  -H "Content-Type: application/json" \
  -d '{"reason":"appeal_approved","actor":"gm_ops"}' \
  http://127.0.0.1:17515/v1/admin/accounts/PLAYER01/unban | jq .

# 3) 查询经济 / 道具审计日志（item_audit_logs）与 GM 操作审计日志
curl -sS -H "Authorization: Bearer ${OPENWYD_ADMIN_TOKEN}" \
  "http://127.0.0.1:17515/v1/admin/audit/items?character_id=1&limit=50" | jq .

curl -sS -H "Authorization: Bearer ${OPENWYD_ADMIN_TOKEN}" \
  "http://127.0.0.1:17515/v1/admin/audit/admin?limit=50" | jq .

# 4) 切换活跃赛季配置
curl -sS -X PUT \
  -H "Authorization: Bearer ${OPENWYD_ADMIN_TOKEN}" \
  -H "Content-Type: application/json" \
  -d '{"season_id":2,"name":"Season 2","points_per_tier":100,"max_tier":60}' \
  http://127.0.0.1:17515/v1/admin/seasons/active | jq .
```

> **提示**：也可以在不建端口转发的情况下直接在宿主机通过 `docker exec openwyd-dbsrv-1 wget ...` 快速探活 `http://127.0.0.1:7515/healthz`。

---

## 6. 优雅重启与故障回滚流程 (Graceful Restart & Rollback)

### 6.1 常规优雅重启（严禁直接 `docker kill` 或 `docker compose down`）

直接强杀 `tmsrv` 可能导致内存中尚未落盘的角色数据丢失。日常维护/配置刷新请始终使用：

```bash
deploy/scripts/compose_ops.sh --mode prod graceful-restart
```

脚本按严格顺序执行 5 步安全流程：
1. **重启前自动快照备份**：调用 `pg_backup_restore.sh backup` + `verify`，确认存在可恢复的 PostgreSQL 备份（应急时可用 `--skip-backup` 跳过）。
2. **优雅停止 `tmsrv`**：发送 `SIGTERM` 并等待最多 30 秒（`stop -t 30 tmsrv`），让在线会话数据完整刷写到 `dbsrv-go`。
3. **优雅重启 `dbsrv`**：等待 `dbsrv` 完整停止后重启并校验 `service_healthy`。
4. **顺序拉起 `tmsrv` 并平滑重启边缘层**：确认 `tmsrv` 健康后重启 `gateway` 与 `web`。
5. **自动健康巡检**：执行 `compose_ops.sh health`，所有 5 个核心服务均 `PASS` 后才返回 `0`。

### 6.2 版本发布失败回滚 (Rollback Procedure)

当新版本发布后出现异常（健康检查失败、协议回归或严重 Bug）：

```bash
# 1) 保留故障现场日志用于事后排查
docker compose -f compose.yaml -f compose.postgres.yaml -f compose.prod.yaml logs --tail=500 > /tmp/openwyd-rollback-logs.txt

# 2) 切换回上一个已知稳定版本标签/提交
git checkout <previous-known-good-tag-or-sha>

# 3) 先按顺序优雅停止当前游戏服（先停 tmsrv 刷盘，再停 dbsrv），再重新构建拉起旧版本
docker compose -f compose.yaml -f compose.postgres.yaml -f compose.prod.yaml stop -t 30 tmsrv
docker compose -f compose.yaml -f compose.postgres.yaml -f compose.prod.yaml stop -t 30 dbsrv
deploy/scripts/compose_ops.sh --mode prod up --build

# 4) 若新版本包含不可兼容的数据变更，使用发布前备份执行原子回滚：
#    a) docker compose -f compose.yaml -f compose.postgres.yaml -f compose.prod.yaml stop -t 30 tmsrv
#       docker compose -f compose.yaml -f compose.postgres.yaml -f compose.prod.yaml stop -t 30 dbsrv
#    b) deploy/scripts/pg_backup_restore.sh restore --archive /var/backups/openwyd/<pre-release>.dump --confirm
#    c) deploy/scripts/compose_ops.sh --mode prod up

# 5) 最终确认全链路健康
deploy/scripts/compose_ops.sh --mode prod health
```

---

## 7. 本地开发、多平台构建与 Sanitizers (Local Dev & Reference)

### 7.1 本地开发栈 (`dev` 模式)

本地开发使用 `compose.yaml` + `compose.postgres.yaml` + `compose.override.yaml`（默认将 `web` 暴露在 `http://localhost:8080`，代理层为 `wsproxy`）：

```bash
# 使用一键脚本启动开发栈（PostgreSQL 后端）
deploy/scripts/compose_ops.sh --mode dev up --build
deploy/scripts/compose_ops.sh health

# 更换本地端口
OPENWYD_WEB_PORT=8088 deploy/scripts/compose_ops.sh --mode dev up
```

如需运行仅基于本地文件的原始最小化 Compose 栈（不启用 PostgreSQL）：

```bash
docker compose up --build -d
docker compose logs -f dbsrv tmsrv wsproxy
```

重置全部本地数据卷（**危险：会清空所有本地账号/角色数据**）：

```bash
deploy/scripts/compose_ops.sh --mode dev down --volumes
deploy/scripts/compose_ops.sh --mode dev up --build
```

常用底层服务端环境变量：
- `OPENWYD_BIND_ADDRESS`（默认 `0.0.0.0`）
- `OPENWYD_DB_HOST`（默认 `dbsrv`）
- `OPENWYD_DB_PORT`（默认 `7514`）
- `OPENWYD_SERVER_GROUP`（默认 `0`）
- `OPENWYD_SERVER_INDEX`（默认 `0`）

### 7.2 多平台构建 (Multi-arch Builds)

Compose 默认按当前架构编译。如需构建 `amd64` / `arm64` 联合 manifest 并推送至镜像仓库：

```bash
docker buildx create --use --name openwyd-builder
docker buildx bake --push

# 自定义仓库与镜像标签
REGISTRY=ghcr.io/usuario TAG=release docker buildx bake --push
```

### 7.3 Sanitizers (Linux amd64 原生诊断)

```bash
cmake -S . -B build/linux-asan -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  -DOPENWYD_SANITIZE=ON
cmake --build build/linux-asan --parallel
```

关键网络包与持久化结构布局均在编译期通过 `static_assert` 校验，且构建系统会显式拒绝 big-endian 目标架构。
