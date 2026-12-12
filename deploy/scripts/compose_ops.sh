#!/usr/bin/env bash
set -euo pipefail

# OpenWYD Docker Compose lifecycle, health verification, backup, and graceful restart tool.
# Usage:
#   deploy/scripts/compose_ops.sh [--mode auto|dev|prod] [--project <name>] [--with-backup] <subcommand> [options]
# Subcommands:
#   up | status | health | graceful-restart | backup | down

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
BACKUP_SCRIPT="${REPO_ROOT}/deploy/scripts/pg_backup_restore.sh"

MODE="${OPENWYD_OPS_MODE:-auto}"
PROJECT="${OPENWYD_COMPOSE_PROJECT:-openwyd}"
WITH_BACKUP=0
STOP_TIMEOUT="${OPENWYD_STOP_TIMEOUT:-30}"
COMPOSE_ARGS=()

log_info() {
  printf '[compose_ops] %s\n' "$*"
}

log_err() {
  printf '[compose_ops] ERROR: %s\n' "$*" >&2
}

die() {
  log_err "$@"
  exit 1
}

usage() {
  cat <<'EOF'
Usage:
  compose_ops.sh [--mode auto|dev|prod] [--project <name>] [--with-backup] <subcommand> [options]

Subcommands:
  up [--build] [--no-wait]
      Start the OpenWYD Compose stack and verify service health.
  status
      Show container status for the Compose project.
  health
      Check container state, Docker healthcheck, and /healthz probes for all required services.
      Exits 0 only if all required services are running and healthy.
  graceful-restart [--skip-backup] [--backup-dir <dir>] [--retain <N>] [--stop-timeout <sec>]
      Take a verified PostgreSQL backup snapshot (unless --skip-backup), stop tmsrv and dbsrv
      gracefully with SIGTERM + timeout (default 30s, never SIGKILL/down), bring services back
      up in dependency order, and verify full health recovery.
  backup [--out-dir <dir>] [--retain <N>] [--no-verify]
      Delegate to deploy/scripts/pg_backup_restore.sh backup + verify against the running postgres container.
  down [--volumes] [--stop-timeout <sec>]
      Gracefully stop tmsrv/dbsrv before running docker compose down (volumes preserved unless --volumes).

Global options (may be passed before or after the subcommand):
  --mode auto|dev|prod   Compose overlay mode (default: auto-detect from running containers, fallback dev)
  --project <name>       Docker Compose project name (default: openwyd)
  --with-backup          Include compose.backup.yaml (pg-backup sidecar)
  -h, --help             Show this help text
EOF
}

validate_positive_int() {
  local label="$1"
  local value="$2"
  if [[ ! "$value" =~ ^[1-9][0-9]*$ ]]; then
    die "Invalid ${label} value '${value}' (expected positive integer)"
  fi
}

find_service_container() {
  local svc="$1"
  docker ps -a \
    --filter "label=com.docker.compose.project=${PROJECT}" \
    --filter "label=com.docker.compose.service=${svc}" \
    --format '{{.Names}}' 2>/dev/null | head -n 1 || true
}

inspect_container_state() {
  local cname="$1"
  docker inspect --format '{{.State.Status}}' "$cname" 2>/dev/null || printf 'missing'
}

inspect_container_health() {
  local cname="$1"
  docker inspect --format '{{if .State.Health}}{{.State.Health.Status}}{{else}}none{{end}}' "$cname" 2>/dev/null || printf 'none'
}

resolve_mode() {
  if [[ "$MODE" == "auto" ]]; then
    if [[ -n "$(find_service_container gateway)" ]]; then
      MODE="prod"
    elif [[ -n "$(find_service_container wsproxy)" ]]; then
      MODE="dev"
    else
      MODE="dev"
    fi
  fi

  case "$MODE" in
    dev|prod) ;;
    *) die "Unsupported --mode '${MODE}' (expected auto, dev, or prod)" ;;
  esac
}

edge_service_for_mode() {
  if [[ "$MODE" == "prod" ]]; then
    printf 'gateway'
  else
    printf 'wsproxy'
  fi
}

build_compose_args() {
  resolve_mode
  COMPOSE_ARGS=(
    --project-directory "$REPO_ROOT"
    -p "$PROJECT"
    -f "${REPO_ROOT}/compose.yaml"
    -f "${REPO_ROOT}/compose.postgres.yaml"
  )

  if [[ "$MODE" == "prod" ]]; then
    COMPOSE_ARGS+=(-f "${REPO_ROOT}/compose.prod.yaml")
  elif [[ -f "${REPO_ROOT}/compose.override.yaml" ]]; then
    COMPOSE_ARGS+=(-f "${REPO_ROOT}/compose.override.yaml")
  fi

  if [[ "$WITH_BACKUP" -eq 1 || -n "$(find_service_container pg-backup)" ]]; then
    if [[ -f "${REPO_ROOT}/compose.backup.yaml" ]]; then
      COMPOSE_ARGS+=(-f "${REPO_ROOT}/compose.backup.yaml")
    fi
  fi
}

wait_container_stopped() {
  local cname="$1"
  local timeout_sec="$2"
  local elapsed=0
  while (( elapsed < timeout_sec )); do
    local st
    st="$(inspect_container_state "$cname")"
    if [[ "$st" != "running" && "$st" != "restarting" ]]; then
      return 0
    fi
    sleep 1
    elapsed=$((elapsed + 1))
  done
  return 1
}

wait_service_healthy() {
  local svc="$1"
  local timeout_sec="$2"
  local elapsed=0
  while (( elapsed < timeout_sec )); do
    local cname state health
    cname="$(find_service_container "$svc")"
    if [[ -n "$cname" ]]; then
      state="$(inspect_container_state "$cname")"
      health="$(inspect_container_health "$cname")"
      if [[ "$state" == "running" && ( "$health" == "healthy" || "$health" == "none" ) ]]; then
        return 0
      fi
    fi
    sleep 2
    elapsed=$((elapsed + 2))
  done
  return 1
}

get_container_env_var() {
  local cname="$1"
  local key="$2"
  docker inspect --format '{{range .Config.Env}}{{println .}}{{end}}' "$cname" 2>/dev/null \
    | awk -v k="$key" '
        !found && index($0, k "=") == 1 {
          val = substr($0, length(k) + 2)
          found = 1
        }
        END {
          if (found) print val
        }
      ' || true
}

cmd_status() {
  while [[ $# -gt 0 ]]; do
    case "$1" in
      --mode)
        [[ $# -ge 2 ]] || die "--mode requires a value"
        MODE="$2"
        shift 2
        ;;
      --project)
        [[ $# -ge 2 ]] || die "--project requires a value"
        PROJECT="$2"
        shift 2
        ;;
      --with-backup)
        WITH_BACKUP=1
        shift
        ;;
      -h|--help)
        usage
        exit 0
        ;;
      *)
        die "Unknown status option: $1"
        ;;
    esac
  done

  resolve_mode
  log_info "Status for project='${PROJECT}' mode='${MODE}'"
  local output
  output="$(docker ps -a \
    --filter "label=com.docker.compose.project=${PROJECT}" \
    --format 'table {{.Names}}\t{{.Label "com.docker.compose.service"}}\t{{.Status}}\t{{.Ports}}\t{{.Image}}')"
  printf '%s\n' "$output"
}

cmd_health() {
  while [[ $# -gt 0 ]]; do
    case "$1" in
      --mode)
        [[ $# -ge 2 ]] || die "--mode requires a value"
        MODE="$2"
        shift 2
        ;;
      --project)
        [[ $# -ge 2 ]] || die "--project requires a value"
        PROJECT="$2"
        shift 2
        ;;
      --with-backup)
        WITH_BACKUP=1
        shift
        ;;
      -h|--help)
        usage
        exit 0
        ;;
      *)
        die "Unknown health option: $1"
        ;;
    esac
  done

  resolve_mode
  local edge_svc
  edge_svc="$(edge_service_for_mode)"
  local -a required_services=("postgres" "dbsrv" "tmsrv" "$edge_svc" "web")
  if [[ "$WITH_BACKUP" -eq 1 ]]; then
    required_services+=("pg-backup")
  fi

  printf '%-10s %-24s %-10s %-10s %-18s %s\n' "SERVICE" "CONTAINER" "STATE" "HEALTH" "PROBE" "RESULT"

  local total="${#required_services[@]}"
  local passed=0
  local failed=0
  local svc cname state health probe ok result

  for svc in "${required_services[@]}"; do
    cname="$(find_service_container "$svc")"
    if [[ -z "$cname" ]]; then
      printf '%-10s %-24s %-10s %-10s %-18s %s\n' "$svc" "<missing>" "missing" "none" "container:missing" "FAIL"
      failed=$((failed + 1))
      continue
    fi

    state="$(inspect_container_state "$cname")"
    health="$(inspect_container_health "$cname")"
    ok=1
    probe="n/a"

    if [[ "$state" != "running" ]]; then
      ok=0
      probe="state:${state}"
    else
      if [[ "$health" != "none" && "$health" != "healthy" ]]; then
        ok=0
      fi

      case "$svc" in
        postgres)
          if docker exec "$cname" sh -c 'pg_isready -q -U "${POSTGRES_USER:-openwyd}" -d "${POSTGRES_DB:-openwyd}"' >/dev/null 2>&1; then
            probe="pg_isready:ok"
          else
            probe="pg_isready:fail"
            ok=0
          fi
          ;;
        dbsrv)
          if docker exec "$cname" wget -q -O /dev/null http://127.0.0.1:7515/healthz >/dev/null 2>&1; then
            probe="/healthz:ok"
          else
            probe="/healthz:fail"
            ok=0
          fi
          ;;
        web)
          if docker exec "$cname" wget -q -O /dev/null http://127.0.0.1/healthz >/dev/null 2>&1; then
            probe="/healthz:ok"
          else
            probe="/healthz:fail"
            ok=0
          fi
          ;;
        gateway)
          if docker exec "$cname" wget -q -O /dev/null http://127.0.0.1:8282/healthz >/dev/null 2>&1; then
            probe="/healthz:ok"
          else
            probe="/healthz:fail"
            ok=0
          fi
          ;;
        tmsrv)
          if [[ "$health" == "healthy" ]]; then
            probe="healthcheck:ok"
          else
            probe="healthcheck:${health}"
            ok=0
          fi
          ;;
        wsproxy|pg-backup)
          probe="running:ok"
          ;;
      esac
    fi

    if [[ "$ok" -eq 1 ]]; then
      result="PASS"
      passed=$((passed + 1))
    else
      result="FAIL"
      failed=$((failed + 1))
    fi

    printf '%-10s %-24s %-10s %-10s %-18s %s\n' "$svc" "$cname" "$state" "$health" "$probe" "$result"
  done

  # Report optional pg-backup sidecar when --with-backup was not explicitly requested
  if [[ "$WITH_BACKUP" -eq 0 ]]; then
    local backup_cname
    backup_cname="$(find_service_container pg-backup)"
    if [[ -n "$backup_cname" ]]; then
      state="$(inspect_container_state "$backup_cname")"
      health="$(inspect_container_health "$backup_cname")"
      if [[ "$state" == "running" ]]; then
        printf '%-10s %-24s %-10s %-10s %-18s %s\n' "pg-backup" "$backup_cname" "$state" "$health" "optional:ok" "PASS"
      else
        printf '%-10s %-24s %-10s %-10s %-18s %s\n' "pg-backup" "$backup_cname" "$state" "$health" "optional:${state}" "WARN"
      fi
    fi
  fi

  if [[ "$failed" -eq 0 ]]; then
    log_info "Health check PASSED (${passed}/${total} required services healthy, mode=${MODE}, project=${PROJECT})"
    return 0
  else
    log_err "Health check FAILED (${passed}/${total} required services healthy, ${failed} failed, mode=${MODE}, project=${PROJECT})"
    return 1
  fi
}

cmd_up() {
  local build_flag=0
  local wait_flag=1

  while [[ $# -gt 0 ]]; do
    case "$1" in
      --build)
        build_flag=1
        shift
        ;;
      --no-wait)
        wait_flag=0
        shift
        ;;
      --mode)
        [[ $# -ge 2 ]] || die "--mode requires a value"
        MODE="$2"
        shift 2
        ;;
      --project)
        [[ $# -ge 2 ]] || die "--project requires a value"
        PROJECT="$2"
        shift 2
        ;;
      --with-backup)
        WITH_BACKUP=1
        shift
        ;;
      -h|--help)
        usage
        exit 0
        ;;
      *)
        die "Unknown up option: $1"
        ;;
    esac
  done

  build_compose_args
  local -a up_args=(up -d)
  if [[ "$build_flag" -eq 1 ]]; then
    up_args+=(--build)
  fi

  log_info "Starting OpenWYD stack (project=${PROJECT}, mode=${MODE})"
  docker compose "${COMPOSE_ARGS[@]}" "${up_args[@]}"

  if [[ "$wait_flag" -eq 1 ]]; then
    local edge_svc
    edge_svc="$(edge_service_for_mode)"
    wait_service_healthy postgres 60 || true
    wait_service_healthy dbsrv 60 || true
    wait_service_healthy tmsrv 90 || true
    wait_service_healthy "$edge_svc" 60 || true
    wait_service_healthy web 60 || true
    if [[ "$WITH_BACKUP" -eq 1 ]]; then
      wait_service_healthy pg-backup 30 || true
    fi
    cmd_health
  fi
}

cmd_backup() {
  local out_dir="${OPENWYD_BACKUP_DIR:-${REPO_ROOT}/backups}"
  local retain="${OPENWYD_BACKUP_RETAIN:-14}"
  local verify_enabled=1

  while [[ $# -gt 0 ]]; do
    case "$1" in
      --out-dir)
        [[ $# -ge 2 ]] || die "--out-dir requires a value"
        out_dir="$2"
        shift 2
        ;;
      --retain)
        [[ $# -ge 2 ]] || die "--retain requires a value"
        retain="$2"
        shift 2
        ;;
      --no-verify)
        verify_enabled=0
        shift
        ;;
      --mode)
        [[ $# -ge 2 ]] || die "--mode requires a value"
        MODE="$2"
        shift 2
        ;;
      --project)
        [[ $# -ge 2 ]] || die "--project requires a value"
        PROJECT="$2"
        shift 2
        ;;
      --with-backup)
        WITH_BACKUP=1
        shift
        ;;
      -h|--help)
        usage
        exit 0
        ;;
      *)
        die "Unknown backup option: $1"
        ;;
    esac
  done

  validate_positive_int "--retain" "$retain"
  [[ -x "$BACKUP_SCRIPT" ]] || die "Backup script missing or not executable: ${BACKUP_SCRIPT}"

  local pg_container
  pg_container="$(find_service_container postgres)"
  [[ -n "$pg_container" ]] || die "No postgres container found for project '${PROJECT}'"
  local pg_state
  pg_state="$(inspect_container_state "$pg_container")"
  [[ "$pg_state" == "running" ]] || die "Postgres container '${pg_container}' is not running (state=${pg_state})"

  local pg_db pg_user
  pg_db="${OPENWYD_PG_DB:-$(get_container_env_var "$pg_container" "POSTGRES_DB")}"
  pg_user="${OPENWYD_PG_USER:-$(get_container_env_var "$pg_container" "POSTGRES_USER")}"
  pg_db="${pg_db:-openwyd}"
  pg_user="${pg_user:-openwyd}"

  log_info "Running PostgreSQL backup via pg_backup_restore.sh (container=${pg_container}, db=${pg_db}, out_dir=${out_dir})"
  local backup_out
  backup_out="$("$BACKUP_SCRIPT" backup \
    --mode container \
    --out-dir "$out_dir" \
    --retain "$retain" \
    --container "$pg_container" \
    --db "$pg_db" \
    --user "$pg_user")"
  printf '%s\n' "$backup_out"

  if [[ "$verify_enabled" -eq 1 ]]; then
    local archive_path
    archive_path="$(printf '%s\n' "$backup_out" | sed -n 's/.*Backup completed: ARCHIVE=\(.*\) SHA256=.*/\1/p' | tail -n 1)"
    if [[ -z "$archive_path" || ! -f "$archive_path" ]]; then
      die "Failed to locate created backup archive from pg_backup_restore.sh output"
    fi
    log_info "Verifying backup snapshot '${archive_path}' via isolated restore drill"
    "$BACKUP_SCRIPT" verify \
      --mode container \
      --archive "$archive_path" \
      --container "$pg_container" \
      --user "$pg_user"
  fi
}

cmd_graceful_restart() {
  local skip_backup=0
  local backup_dir="${OPENWYD_BACKUP_DIR:-${REPO_ROOT}/backups}"
  local retain="${OPENWYD_BACKUP_RETAIN:-14}"
  local stop_timeout="$STOP_TIMEOUT"

  while [[ $# -gt 0 ]]; do
    case "$1" in
      --skip-backup)
        skip_backup=1
        shift
        ;;
      --backup-dir)
        [[ $# -ge 2 ]] || die "--backup-dir requires a value"
        backup_dir="$2"
        shift 2
        ;;
      --retain)
        [[ $# -ge 2 ]] || die "--retain requires a value"
        retain="$2"
        shift 2
        ;;
      --stop-timeout)
        [[ $# -ge 2 ]] || die "--stop-timeout requires a value"
        stop_timeout="$2"
        shift 2
        ;;
      --mode)
        [[ $# -ge 2 ]] || die "--mode requires a value"
        MODE="$2"
        shift 2
        ;;
      --project)
        [[ $# -ge 2 ]] || die "--project requires a value"
        PROJECT="$2"
        shift 2
        ;;
      --with-backup)
        WITH_BACKUP=1
        shift
        ;;
      -h|--help)
        usage
        exit 0
        ;;
      *)
        die "Unknown graceful-restart option: $1"
        ;;
    esac
  done

  validate_positive_int "--stop-timeout" "$stop_timeout"
  validate_positive_int "--retain" "$retain"
  build_compose_args

  local edge_svc
  edge_svc="$(edge_service_for_mode)"

  if [[ "$skip_backup" -eq 0 ]]; then
    log_info "Step 1/5: Taking pre-restart PostgreSQL backup snapshot"
    cmd_backup --out-dir "$backup_dir" --retain "$retain"
  else
    log_info "Step 1/5: Skipping pre-restart backup (--skip-backup specified)"
  fi

  local tmsrv_cname dbsrv_cname
  tmsrv_cname="$(find_service_container tmsrv)"
  dbsrv_cname="$(find_service_container dbsrv)"

  log_info "Step 2/5: Gracefully stopping tmsrv with SIGTERM (timeout=${stop_timeout}s) so in-memory saves flush to dbsrv"
  docker compose "${COMPOSE_ARGS[@]}" stop -t "$stop_timeout" tmsrv
  if [[ -n "$tmsrv_cname" ]]; then
    wait_container_stopped "$tmsrv_cname" "$((stop_timeout + 10))" \
      || die "Timed out waiting for tmsrv (${tmsrv_cname}) to stop cleanly"
  fi

  log_info "Step 3/5: Gracefully stopping and restarting dbsrv (timeout=${stop_timeout}s)"
  docker compose "${COMPOSE_ARGS[@]}" stop -t "$stop_timeout" dbsrv
  if [[ -n "$dbsrv_cname" ]]; then
    wait_container_stopped "$dbsrv_cname" "$((stop_timeout + 10))" \
      || die "Timed out waiting for dbsrv (${dbsrv_cname}) to stop cleanly"
  fi

  docker compose "${COMPOSE_ARGS[@]}" up -d --no-deps dbsrv
  wait_service_healthy dbsrv 60 || die "dbsrv failed to become healthy after restart"

  log_info "Step 4/5: Starting tmsrv and restarting edge services (${edge_svc}, web)"
  docker compose "${COMPOSE_ARGS[@]}" up -d --no-deps tmsrv
  wait_service_healthy tmsrv 90 || die "tmsrv failed to become healthy after restart"

  docker compose "${COMPOSE_ARGS[@]}" restart -t 15 "$edge_svc" web
  wait_service_healthy "$edge_svc" 60 || die "${edge_svc} failed to become healthy after restart"
  wait_service_healthy web 60 || die "web failed to become healthy after restart"

  log_info "Step 5/5: Running post-restart health verification"
  cmd_health
}

cmd_down() {
  local remove_volumes=0
  local stop_timeout="$STOP_TIMEOUT"

  while [[ $# -gt 0 ]]; do
    case "$1" in
      --volumes|-v)
        remove_volumes=1
        shift
        ;;
      --stop-timeout)
        [[ $# -ge 2 ]] || die "--stop-timeout requires a value"
        stop_timeout="$2"
        shift 2
        ;;
      --mode)
        [[ $# -ge 2 ]] || die "--mode requires a value"
        MODE="$2"
        shift 2
        ;;
      --project)
        [[ $# -ge 2 ]] || die "--project requires a value"
        PROJECT="$2"
        shift 2
        ;;
      --with-backup)
        WITH_BACKUP=1
        shift
        ;;
      -h|--help)
        usage
        exit 0
        ;;
      *)
        die "Unknown down option: $1"
        ;;
    esac
  done

  validate_positive_int "--stop-timeout" "$stop_timeout"
  build_compose_args

  # Flush tmsrv and dbsrv cleanly before tearing down containers.
  if [[ -n "$(find_service_container tmsrv)" ]]; then
    log_info "Gracefully stopping tmsrv (timeout=${stop_timeout}s) before down"
    docker compose "${COMPOSE_ARGS[@]}" stop -t "$stop_timeout" tmsrv || true
  fi
  if [[ -n "$(find_service_container dbsrv)" ]]; then
    log_info "Gracefully stopping dbsrv (timeout=${stop_timeout}s) before down"
    docker compose "${COMPOSE_ARGS[@]}" stop -t "$stop_timeout" dbsrv || true
  fi

  local -a down_args=(down)
  if [[ "$remove_volumes" -eq 1 ]]; then
    log_info "Removing persistent volumes (--volumes requested)"
    down_args+=(-v)
  fi

  docker compose "${COMPOSE_ARGS[@]}" "${down_args[@]}"
}

main() {
  # Parse global options appearing before the subcommand.
  while [[ $# -gt 0 ]]; do
    case "$1" in
      --mode)
        [[ $# -ge 2 ]] || die "--mode requires a value"
        MODE="$2"
        shift 2
        ;;
      --project)
        [[ $# -ge 2 ]] || die "--project requires a value"
        PROJECT="$2"
        shift 2
        ;;
      --with-backup)
        WITH_BACKUP=1
        shift
        ;;
      -h|--help)
        usage
        exit 0
        ;;
      --)
        shift
        break
        ;;
      -*)
        die "Unknown global option: $1"
        ;;
      *)
        break
        ;;
    esac
  done

  if [[ $# -lt 1 ]]; then
    usage >&2
    exit 1
  fi

  local subcommand="$1"
  shift

  case "$subcommand" in
    up)               cmd_up "$@" ;;
    status)           cmd_status "$@" ;;
    health)           cmd_health "$@" ;;
    graceful-restart) cmd_graceful_restart "$@" ;;
    backup)           cmd_backup "$@" ;;
    down)             cmd_down "$@" ;;
    -h|--help)        usage ;;
    *)
      log_err "Unknown subcommand: ${subcommand}"
      usage >&2
      exit 1
      ;;
  esac
}

main "$@"
