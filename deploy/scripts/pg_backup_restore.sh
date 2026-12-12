#!/usr/bin/env bash
set -euo pipefail

# OpenWYD PostgreSQL backup, SHA-256 integrity verification, and restore drill tool.
# Supports two execution modes:
#   - container: executes pg_dump/pg_restore/psql inside a running Docker container via `docker exec`
#   - direct:    executes local pg_dump/pg_restore/psql directly (auto-selected when PGHOST is set)

DEFAULT_CONTAINER="${OPENWYD_PG_CONTAINER:-openwyd-postgres-1}"
DEFAULT_DB="${OPENWYD_PG_DB:-openwyd}"
DEFAULT_USER="${OPENWYD_PG_USER:-openwyd}"
DEFAULT_RETAIN="${OPENWYD_BACKUP_RETAIN:-14}"
DEFAULT_INTERVAL="${OPENWYD_BACKUP_INTERVAL_SEC:-86400}"

SCRIPT_SELF="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/$(basename "${BASH_SOURCE[0]}")"

REQUIRED_TABLES=(
  "accounts"
  "characters"
  "season_progress"
  "kefra_state"
  "royal_arena_results"
  "season_configs"
)

MODE="auto"
CONTAINER="$DEFAULT_CONTAINER"
DB_NAME="$DEFAULT_DB"
DB_USER="$DEFAULT_USER"

TMP_FILES=()
CLEANUP_VERIFY_DB=""
LOOP_STOP=0
LOOP_SLEEP_PID=""

log_info() {
  printf '[pg_backup_restore] %s\n' "$*"
}

log_err() {
  printf '[pg_backup_restore] ERROR: %s\n' "$*" >&2
}

die() {
  log_err "$@"
  exit 1
}

usage() {
  cat <<'EOF'
Usage:
  pg_backup_restore.sh backup  --out-dir <dir> [--retain <N>] [--container <name>] [--db <name>] [--user <user>] [--mode auto|container|direct]
  pg_backup_restore.sh verify  --archive <file> [--container <name>] [--user <user>] [--mode auto|container|direct]
  pg_backup_restore.sh restore --archive <file> --confirm [--container <name>] [--db <name>] [--user <user>] [--mode auto|container|direct]
  pg_backup_restore.sh loop    --out-dir <dir> [--interval <sec>] [--retain <N>] [--verify|--no-verify] [--once] [--container <name>] [--db <name>] [--user <user>] [--mode auto|container|direct]
EOF
}

resolve_mode() {
  if [[ "$MODE" == "auto" ]]; then
    if [[ -n "${PGHOST:-}" ]]; then
      MODE="direct"
    else
      MODE="container"
    fi
  fi
  case "$MODE" in
    container|direct) ;;
    *) die "Unsupported --mode '${MODE}' (expected auto, container, or direct)" ;;
  esac
}

validate_ident() {
  local label="$1"
  local value="$2"
  if [[ ! "$value" =~ ^[a-zA-Z_][a-zA-Z0-9_]*$ ]]; then
    die "Invalid ${label} identifier: '${value}'"
  fi
}

validate_positive_int() {
  local label="$1"
  local value="$2"
  if [[ ! "$value" =~ ^[1-9][0-9]*$ ]]; then
    die "Invalid ${label} value '${value}' (expected positive integer)"
  fi
}

run_psql() {
  local target_db="$1"
  shift
  if [[ "$MODE" == "direct" ]]; then
    psql -U "$DB_USER" -d "$target_db" -v ON_ERROR_STOP=1 "$@"
  else
    docker exec -i "$CONTAINER" psql -U "$DB_USER" -d "$target_db" -v ON_ERROR_STOP=1 "$@"
  fi
}

run_pg_dump_to_file() {
  local dest_file="$1"
  if [[ "$MODE" == "direct" ]]; then
    pg_dump -U "$DB_USER" -d "$DB_NAME" -Fc > "$dest_file"
  else
    docker exec "$CONTAINER" pg_dump -U "$DB_USER" -d "$DB_NAME" -Fc > "$dest_file"
  fi
}

run_pg_restore() {
  local target_db="$1"
  local archive_file="$2"
  shift 2
  if [[ "$MODE" == "direct" ]]; then
    pg_restore --no-owner --no-acl --exit-on-error "$@" -U "$DB_USER" -d "$target_db" "$archive_file"
  else
    docker exec -i "$CONTAINER" pg_restore --no-owner --no-acl --exit-on-error "$@" -U "$DB_USER" -d "$target_db" < "$archive_file"
  fi
}

cleanup_on_exit() {
  local exit_code=$?
  local f
  for f in "${TMP_FILES[@]+"${TMP_FILES[@]}"}"; do
    if [[ -n "$f" && -e "$f" ]]; then
      rm -f -- "$f" || true
    fi
  done

  if [[ -n "$CLEANUP_VERIFY_DB" ]]; then
    local drop_db="$CLEANUP_VERIFY_DB"
    CLEANUP_VERIFY_DB=""
    log_info "Dropping temporary verification database '${drop_db}'"
    run_psql "postgres" -c "DROP DATABASE IF EXISTS \"${drop_db}\" WITH (FORCE);" >/dev/null 2>&1 || \
      log_err "Failed to drop temporary verification database '${drop_db}'"
  fi

  exit "$exit_code"
}

trap cleanup_on_exit EXIT

verify_sha256_sidecar() {
  local archive="$1"
  local sha_file="${archive}.sha256"

  if [[ ! -f "$archive" ]]; then
    die "Archive file does not exist: ${archive}"
  fi
  if [[ ! -s "$archive" ]]; then
    die "Archive file is empty (0 bytes): ${archive}"
  fi
  if [[ ! -f "$sha_file" ]]; then
    die "Missing required SHA-256 checksum file: ${sha_file}"
  fi
  if [[ ! -s "$sha_file" ]]; then
    die "SHA-256 checksum file is empty: ${sha_file}"
  fi

  local archive_dir archive_base sha_base listed_file line_count
  archive_dir="$(cd "$(dirname "$archive")" && pwd)"
  archive_base="$(basename "$archive")"
  sha_base="$(basename "$sha_file")"

  line_count="$(wc -l < "$sha_file" | tr -d '[:space:]')"
  if [[ "$line_count" -ne 1 ]]; then
    die "SHA-256 file must contain exactly 1 entry, found ${line_count}: ${sha_file}"
  fi

  listed_file="$(awk '{print $2}' "$sha_file")"
  if [[ "$listed_file" != "$archive_base" ]]; then
    die "SHA-256 target mismatch: expected '${archive_base}', found '${listed_file}'"
  fi

  if ! (cd "$archive_dir" && sha256sum -c "$sha_base" >/dev/null); then
    die "SHA-256 checksum verification FAILED for ${archive}"
  fi

  log_info "SHA-256 verified OK: ${archive}"
}

cmd_backup() {
  local out_dir=""
  local retain="$DEFAULT_RETAIN"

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
      --container)
        [[ $# -ge 2 ]] || die "--container requires a value"
        CONTAINER="$2"
        shift 2
        ;;
      --db)
        [[ $# -ge 2 ]] || die "--db requires a value"
        DB_NAME="$2"
        shift 2
        ;;
      --user)
        [[ $# -ge 2 ]] || die "--user requires a value"
        DB_USER="$2"
        shift 2
        ;;
      --mode)
        [[ $# -ge 2 ]] || die "--mode requires a value"
        MODE="$2"
        shift 2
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

  [[ -n "$out_dir" ]] || die "backup requires --out-dir <dir>"
  validate_positive_int "--retain" "$retain"
  validate_ident "database" "$DB_NAME"
  validate_ident "user" "$DB_USER"
  resolve_mode

  mkdir -p "$out_dir"
  out_dir="$(cd "$out_dir" && pwd)"

  local ts archive_base final_dump final_sha tmp_dump tmp_sha
  ts="$(date -u +%Y%m%dT%H%M%SZ)"
  archive_base="$(printf '%s_%s_%06d.dump' "$DB_NAME" "$ts" "$$")"
  final_dump="${out_dir}/${archive_base}"
  final_sha="${final_dump}.sha256"
  tmp_dump="${out_dir}/.${archive_base}.tmp.$$"
  tmp_sha="${out_dir}/.${archive_base}.sha256.tmp.$$"

  TMP_FILES+=("$tmp_dump" "$tmp_sha")

  log_info "Starting PostgreSQL backup (mode=${MODE}, db=${DB_NAME}, user=${DB_USER})"
  run_pg_dump_to_file "$tmp_dump"

  local size_bytes
  size_bytes="$(wc -c < "$tmp_dump" | tr -d '[:space:]')"
  if [[ ! -s "$tmp_dump" || "$size_bytes" -le 0 ]]; then
    die "pg_dump produced an empty (0-byte) archive; aborting"
  fi

  mv -f -- "$tmp_dump" "$final_dump"
  (cd "$out_dir" && sha256sum "$archive_base") > "$tmp_sha"
  if [[ ! -s "$tmp_sha" ]]; then
    die "Failed to generate non-empty SHA-256 checksum for ${final_dump}"
  fi
  mv -f -- "$tmp_sha" "$final_sha"

  # Double-check final artifacts exist and are non-empty
  [[ -s "$final_dump" ]] || die "Final dump missing or empty: ${final_dump}"
  [[ -s "$final_sha" ]] || die "Final SHA-256 missing or empty: ${final_sha}"

  # Prune old archives beyond --retain N (newest first by mtime, ties broken by name descending)
  local -a existing_dumps=()
  mapfile -t existing_dumps < <(
    cd "$out_dir" &&
      shopt -s nullglob &&
      files=(*.dump) &&
      if (( ${#files[@]} > 0 )); then
        stat -c '%Y %n' -- "${files[@]}" | sort -k1,1nr -k2,2r | cut -d' ' -f2-
      fi
  )

  local total="${#existing_dumps[@]}"
  local pruned=0
  if (( total > retain )); then
    local idx old_dump
    for (( idx = retain; idx < total; idx++ )); do
      old_dump="${out_dir}/${existing_dumps[$idx]}"
      rm -f -- "$old_dump" "${old_dump}.sha256"
      pruned=$((pruned + 1))
    done
  fi

  log_info "Backup completed: ARCHIVE=${final_dump} SHA256=${final_sha} SIZE_BYTES=${size_bytes} RETAIN=${retain} PRUNED=${pruned}"
}

cmd_verify() {
  local archive=""

  while [[ $# -gt 0 ]]; do
    case "$1" in
      --archive)
        [[ $# -ge 2 ]] || die "--archive requires a value"
        archive="$2"
        shift 2
        ;;
      --container)
        [[ $# -ge 2 ]] || die "--container requires a value"
        CONTAINER="$2"
        shift 2
        ;;
      --user)
        [[ $# -ge 2 ]] || die "--user requires a value"
        DB_USER="$2"
        shift 2
        ;;
      --mode)
        [[ $# -ge 2 ]] || die "--mode requires a value"
        MODE="$2"
        shift 2
        ;;
      -h|--help)
        usage
        exit 0
        ;;
      *)
        die "Unknown verify option: $1"
        ;;
    esac
  done

  [[ -n "$archive" ]] || die "verify requires --archive <file>"
  validate_ident "user" "$DB_USER"
  resolve_mode

  # 1. Verify SHA-256 integrity BEFORE touching PostgreSQL
  verify_sha256_sidecar "$archive"

  # 2. Create isolated temporary verification database with EXIT trap cleanup
  local temp_db
  temp_db="openwyd_verify_$$_$(date -u +%s)"
  validate_ident "verify database" "$temp_db"

  CLEANUP_VERIFY_DB="$temp_db"
  log_info "Creating isolated verification database '${temp_db}' (mode=${MODE})"
  run_psql "postgres" -c "CREATE DATABASE \"${temp_db}\";" >/dev/null

  # 3. Restore archive into temporary verification database
  log_info "Restoring archive into '${temp_db}'"
  run_pg_restore "$temp_db" "$archive"

  # 4. Validate required tables exist and report row counts
  local table regclass row_count
  for table in "${REQUIRED_TABLES[@]}"; do
    regclass="$(run_psql "$temp_db" -tAc "SELECT COALESCE(to_regclass('public.${table}')::text, '');" | tr -d '[:space:]')"
    if [[ -z "$regclass" ]]; then
      die "Verification failed: required table 'public.${table}' is missing in restored database '${temp_db}'"
    fi
    row_count="$(run_psql "$temp_db" -tAc "SELECT COUNT(*) FROM public.\"${table}\";" | tr -d '[:space:]')"
    log_info "VERIFY_TABLE table=${table} rows=${row_count}"
  done

  # 5. Drop temporary verification database explicitly (EXIT trap remains as safety net)
  log_info "Dropping temporary verification database '${temp_db}'"
  run_psql "postgres" -c "DROP DATABASE IF EXISTS \"${temp_db}\" WITH (FORCE);" >/dev/null
  CLEANUP_VERIFY_DB=""

  log_info "Verification succeeded for ${archive}"
}

cmd_restore() {
  local archive=""
  local confirmed=0

  while [[ $# -gt 0 ]]; do
    case "$1" in
      --archive)
        [[ $# -ge 2 ]] || die "--archive requires a value"
        archive="$2"
        shift 2
        ;;
      --confirm)
        confirmed=1
        shift
        ;;
      --container)
        [[ $# -ge 2 ]] || die "--container requires a value"
        CONTAINER="$2"
        shift 2
        ;;
      --db)
        [[ $# -ge 2 ]] || die "--db requires a value"
        DB_NAME="$2"
        shift 2
        ;;
      --user)
        [[ $# -ge 2 ]] || die "--user requires a value"
        DB_USER="$2"
        shift 2
        ;;
      --mode)
        [[ $# -ge 2 ]] || die "--mode requires a value"
        MODE="$2"
        shift 2
        ;;
      -h|--help)
        usage
        exit 0
        ;;
      *)
        die "Unknown restore option: $1"
        ;;
    esac
  done

  if [[ "$confirmed" -ne 1 ]]; then
    die "Refusing to restore without explicit --confirm flag"
  fi
  [[ -n "$archive" ]] || die "restore requires --archive <file>"
  validate_ident "database" "$DB_NAME"
  validate_ident "user" "$DB_USER"
  resolve_mode

  # Verify SHA-256 before modifying target database
  verify_sha256_sidecar "$archive"

  local db_exists
  db_exists="$(run_psql "postgres" -tAc "SELECT 1 FROM pg_database WHERE datname = '${DB_NAME}';" | tr -d '[:space:]')"
  if [[ "$db_exists" != "1" ]]; then
    log_info "Target database '${DB_NAME}' does not exist; creating it"
    run_psql "postgres" -c "CREATE DATABASE \"${DB_NAME}\";" >/dev/null
    log_info "Restoring '${archive}' into '${DB_NAME}' atomically (mode=${MODE})"
    run_pg_restore "$DB_NAME" "$archive" --single-transaction
  else
    log_info "Restoring '${archive}' cleanly and atomically into existing database '${DB_NAME}' (mode=${MODE})"
    run_pg_restore "$DB_NAME" "$archive" --clean --if-exists --single-transaction
  fi

  log_info "Restore completed cleanly into database '${DB_NAME}'"
}

parse_bool_flag() {
  local raw="${1,,}"
  case "$raw" in
    1|true|yes|on) printf '1' ;;
    0|false|no|off) printf '0' ;;
    *) die "Invalid boolean value '${1}' (expected 1/0/true/false)" ;;
  esac
}

cmd_loop() {
  local out_dir=""
  local retain="$DEFAULT_RETAIN"
  local interval="$DEFAULT_INTERVAL"
  local verify_enabled
  verify_enabled="$(parse_bool_flag "${OPENWYD_BACKUP_VERIFY:-1}")"
  local once=0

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
      --interval)
        [[ $# -ge 2 ]] || die "--interval requires a value"
        interval="$2"
        shift 2
        ;;
      --verify)
        verify_enabled=1
        shift
        ;;
      --no-verify)
        verify_enabled=0
        shift
        ;;
      --once)
        once=1
        shift
        ;;
      --container)
        [[ $# -ge 2 ]] || die "--container requires a value"
        CONTAINER="$2"
        shift 2
        ;;
      --db)
        [[ $# -ge 2 ]] || die "--db requires a value"
        DB_NAME="$2"
        shift 2
        ;;
      --user)
        [[ $# -ge 2 ]] || die "--user requires a value"
        DB_USER="$2"
        shift 2
        ;;
      --mode)
        [[ $# -ge 2 ]] || die "--mode requires a value"
        MODE="$2"
        shift 2
        ;;
      -h|--help)
        usage
        exit 0
        ;;
      *)
        die "Unknown loop option: $1"
        ;;
    esac
  done

  [[ -n "$out_dir" ]] || die "loop requires --out-dir <dir>"
  validate_positive_int "--retain" "$retain"
  validate_positive_int "--interval" "$interval"
  validate_ident "database" "$DB_NAME"
  validate_ident "user" "$DB_USER"
  resolve_mode

  LOOP_STOP=0
  LOOP_SLEEP_PID=""
  trap 'LOOP_STOP=1; if [[ -n "$LOOP_SLEEP_PID" ]]; then kill -9 "$LOOP_SLEEP_PID" 2>/dev/null || true; fi' TERM INT

  while [[ "$LOOP_STOP" -eq 0 ]]; do
    local backup_out archive_path
    backup_out="$("$SCRIPT_SELF" backup \
      --mode "$MODE" \
      --out-dir "$out_dir" \
      --retain "$retain" \
      --container "$CONTAINER" \
      --db "$DB_NAME" \
      --user "$DB_USER")"
    printf '%s\n' "$backup_out"

    if [[ "$verify_enabled" -eq 1 ]]; then
      archive_path="$(printf '%s\n' "$backup_out" | sed -n 's/.*Backup completed: ARCHIVE=\(.*\) SHA256=.*/\1/p' | tail -n 1)"
      if [[ -z "$archive_path" || ! -f "$archive_path" ]]; then
        die "Verification enabled, but failed to extract valid ARCHIVE path from backup output"
      fi
      "$SCRIPT_SELF" verify \
        --mode "$MODE" \
        --archive "$archive_path" \
        --container "$CONTAINER" \
        --user "$DB_USER"
    fi

    if [[ "$once" -eq 1 || "$LOOP_STOP" -ne 0 ]]; then
      break
    fi

    sleep "$interval" </dev/null >/dev/null 2>&1 &
    LOOP_SLEEP_PID=$!
    if [[ "$LOOP_STOP" -ne 0 ]]; then
      kill -9 "$LOOP_SLEEP_PID" 2>/dev/null || true
    fi
    wait "$LOOP_SLEEP_PID" 2>/dev/null || true
    LOOP_SLEEP_PID=""
  done
}

main() {
  if [[ $# -lt 1 ]]; then
    usage >&2
    exit 1
  fi

  local subcommand="$1"
  shift
  case "$subcommand" in
    backup)  cmd_backup "$@" ;;
    verify)  cmd_verify "$@" ;;
    restore) cmd_restore "$@" ;;
    loop)    cmd_loop "$@" ;;
    -h|--help) usage ;;
    *)
      log_err "Unknown subcommand: ${subcommand}"
      usage >&2
      exit 1
      ;;
  esac
}

main "$@"
