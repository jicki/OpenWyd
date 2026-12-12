"""Tests for Docker Compose lifecycle operations script, production compose hardening, and runbook."""

from __future__ import annotations

import os
import re
import shutil
import stat
import subprocess
import tempfile
import textwrap
import unittest
from pathlib import Path

import yaml

REPO_ROOT = Path(__file__).resolve().parents[2]
OPS_SCRIPT = REPO_ROOT / "deploy" / "scripts" / "compose_ops.sh"
DOC_RUNBOOK = REPO_ROOT / "docs" / "linux-docker.md"
COMPOSE_FILES = (
    REPO_ROOT / "compose.yaml",
    REPO_ROOT / "compose.postgres.yaml",
    REPO_ROOT / "compose.prod.yaml",
)
STRONG_TEST_PASSWORD = "ProdOpsTest_Strong!Password99"


def parse_duration_seconds(value: object) -> float | None:
    """Parse Docker Compose duration values like '30s', '1m', or numeric seconds."""
    if isinstance(value, (int, float)):
        return float(value)
    if not isinstance(value, str):
        return None
    text = value.strip()
    if not text:
        return None
    if text.isdigit():
        return float(text)
    total = 0.0
    pos = 0
    for match in re.finditer(r"(\d+(?:\.\d+)?)(ns|us|µs|ms|s|m|h)", text):
        if match.start() != pos:
            return None
        amount = float(match.group(1))
        unit = match.group(2)
        scale = {
            "ns": 1e-9,
            "us": 1e-6,
            "µs": 1e-6,
            "ms": 1e-3,
            "s": 1.0,
            "m": 60.0,
            "h": 3600.0,
        }[unit]
        total += amount * scale
        pos = match.end()
    return total if pos == len(text) else None


def run_ops(args: list[str], extra_env: dict[str, str] | None = None) -> subprocess.CompletedProcess[str]:
    env = os.environ.copy()
    if extra_env:
        env.update(extra_env)
    return subprocess.run(
        ["bash", str(OPS_SCRIPT), *args],
        cwd=REPO_ROOT,
        env=env,
        capture_output=True,
        text=True,
        check=False,
    )


class TestComposeProdOpsConfig(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        env = os.environ.copy()
        env["OPENWYD_PG_PASSWORD"] = STRONG_TEST_PASSWORD
        cmd = ["docker", "compose"]
        for path in COMPOSE_FILES:
            cmd.extend(["-f", str(path)])
        cmd.append("config")
        cls.result = subprocess.run(
            cmd,
            cwd=REPO_ROOT,
            env=env,
            capture_output=True,
            text=True,
            check=False,
        )
        cls.config: dict | None = yaml.safe_load(cls.result.stdout) if cls.result.returncode == 0 else None

    def _require_config(self) -> dict:
        self.assertEqual(
            self.result.returncode,
            0,
            f"docker compose prod config failed:\nSTDOUT:\n{self.result.stdout}\nSTDERR:\n{self.result.stderr}",
        )
        assert self.config is not None
        return self.config

    def test_all_active_services_have_logging_rotation_and_resource_limits(self) -> None:
        cfg = self._require_config()
        services = cfg["services"]

        for name in ("postgres", "dbsrv", "tmsrv", "gateway", "web"):
            self.assertIn(name, services, f"Missing active prod service: {name}")
            svc = services[name]

            logging_cfg = svc.get("logging", {})
            self.assertEqual(logging_cfg.get("driver"), "json-file", f"{name} must use json-file logging")
            opts = logging_cfg.get("options", {})
            self.assertTrue(opts.get("max-size"), f"{name} must define logging options.max-size")
            self.assertTrue(opts.get("max-file"), f"{name} must define logging options.max-file")

            limits = svc.get("deploy", {}).get("resources", {}).get("limits", {})
            self.assertTrue(limits.get("memory"), f"{name} must define deploy.resources.limits.memory")
            self.assertTrue(limits.get("cpus"), f"{name} must define deploy.resources.limits.cpus")

    def test_stateful_services_define_stop_grace_period_at_least_30s(self) -> None:
        cfg = self._require_config()
        services = cfg["services"]

        for name in ("tmsrv", "dbsrv"):
            svc = services[name]
            raw_grace = svc.get("stop_grace_period")
            seconds = parse_duration_seconds(raw_grace)
            self.assertIsNotNone(
                seconds,
                f"{name} must define stop_grace_period (e.g. 30s), got {raw_grace!r}",
            )
            assert seconds is not None
            self.assertGreaterEqual(
                seconds,
                30.0,
                f"{name} stop_grace_period must be >= 30s so saves flush cleanly, got {raw_grace!r}",
            )


class TestComposeOpsScript(unittest.TestCase):
    def test_script_exists_is_executable_and_passes_bash_syntax_check(self) -> None:
        self.assertTrue(OPS_SCRIPT.is_file(), f"Missing {OPS_SCRIPT}")
        self.assertTrue(os.access(OPS_SCRIPT, os.X_OK), f"{OPS_SCRIPT} must be executable")

        syntax = subprocess.run(
            ["bash", "-n", str(OPS_SCRIPT)],
            cwd=REPO_ROOT,
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(
            syntax.returncode,
            0,
            f"bash -n failed on {OPS_SCRIPT}:\n{syntax.stderr}",
        )

        text = OPS_SCRIPT.read_text(encoding="utf-8")
        self.assertIn("set -euo pipefail", text)
        self.assertIn("pg_backup_restore.sh", text)

    def test_help_lists_supported_subcommands(self) -> None:
        res = run_ops(["--help"])
        self.assertEqual(res.returncode, 0, f"--help failed:\n{res.stdout}\n{res.stderr}")
        combined = f"{res.stdout}\n{res.stderr}"
        for subcmd in ("up", "status", "health", "graceful-restart", "backup", "down"):
            self.assertIn(subcmd, combined, f"--help output missing subcommand {subcmd!r}")

    def test_invalid_subcommand_exits_nonzero(self) -> None:
        res = run_ops(["totally-invalid-subcommand"])
        self.assertNotEqual(
            res.returncode,
            0,
            f"Invalid subcommand must exit non-zero:\nSTDOUT:\n{res.stdout}\nSTDERR:\n{res.stderr}",
        )
        combined = f"{res.stdout}\n{res.stderr}"
        self.assertIn("totally-invalid-subcommand", combined)

    def test_health_fails_on_missing_project(self) -> None:
        res = run_ops(["health", "--project", "openwyd_nonexistent_project_999"])
        self.assertNotEqual(
            res.returncode,
            0,
            f"health on missing project must exit non-zero:\nSTDOUT:\n{res.stdout}\nSTDERR:\n{res.stderr}",
        )
        combined = f"{res.stdout}\n{res.stderr}"
        self.assertIn("missing", combined)
        self.assertIn("FAILED", combined)

    def test_status_runs_against_live_openwyd_stack(self) -> None:
        res = run_ops(["status", "--project", "openwyd"])
        self.assertEqual(
            res.returncode,
            0,
            f"compose_ops.sh status failed (rc={res.returncode}):\nSTDOUT:\n{res.stdout}\nSTDERR:\n{res.stderr}",
        )
        for svc in ("openwyd-postgres-1", "openwyd-dbsrv-1", "openwyd-tmsrv-1", "openwyd-web-1"):
            self.assertIn(svc, res.stdout)

    def test_health_passes_against_live_openwyd_stack(self) -> None:
        res = run_ops(["health", "--project", "openwyd"])
        self.assertEqual(
            res.returncode,
            0,
            f"compose_ops.sh health failed against live openwyd stack (rc={res.returncode}):\n"
            f"STDOUT:\n{res.stdout}\nSTDERR:\n{res.stderr}",
        )
        out = res.stdout
        for svc in ("postgres", "dbsrv", "tmsrv", "wsproxy", "web"):
            self.assertIn(svc, out, f"health summary missing service {svc!r}:\n{out}")
        self.assertIn("/healthz", out, f"health summary should include /healthz probe result:\n{out}")

    def test_graceful_restart_script_uses_sigterm_stop_timeout_and_never_down(self) -> None:
        self.assertTrue(OPS_SCRIPT.is_file(), f"Missing {OPS_SCRIPT}")
        text = OPS_SCRIPT.read_text(encoding="utf-8")
        start = text.index("cmd_graceful_restart()")
        end = text.index("\n}\n", start)
        body = text[start:end]

        self.assertIn("stop", body, "graceful-restart must stop tmsrv gracefully")
        self.assertIn("-t", body, "graceful-restart must pass explicit stop timeout (-t)")
        self.assertIn("tmsrv", body)
        self.assertIn("cmd_backup", body, "graceful-restart must trigger pre-restart backup unless skipped")
        self.assertIn("cmd_health", body, "graceful-restart must verify recovery via health check")
        self.assertNotIn("SIGKILL", body)
        self.assertNotIn("kill -9", body)
        self.assertNotRegex(body, r"\bcompose\b[^\n]*\bdown\b")

    def _make_stub_docker_env(self, *, include_pg_backup: bool = False) -> tuple[Path, Path, dict[str, str]]:
        base_tmp = Path("/tmp/opencode")
        base_tmp.mkdir(parents=True, exist_ok=True)
        tmp_dir = Path(tempfile.mkdtemp(prefix="compose_ops_stub_", dir=base_tmp))
        self.addCleanup(shutil.rmtree, tmp_dir, True)

        state_dir = tmp_dir / "state"
        state_dir.mkdir()
        log_file = tmp_dir / "docker.log"
        log_file.write_text("", encoding="utf-8")

        present_services = ["postgres", "dbsrv", "tmsrv", "gateway", "web"]
        if include_pg_backup:
            present_services.append("pg-backup")
        for svc in present_services:
            (state_dir / f"openwyd-{svc}-1.status").write_text("running", encoding="utf-8")
            health = "none" if svc == "pg-backup" else "healthy"
            (state_dir / f"openwyd-{svc}-1.health").write_text(health, encoding="utf-8")

        stub_docker = tmp_dir / "docker"
        stub_docker.write_text(
            textwrap.dedent(
                f"""\
                #!/usr/bin/env bash
                set -euo pipefail
                LOG_FILE="{log_file}"
                STATE_DIR="{state_dir}"
                printf '%s\\n' "$*" >> "$LOG_FILE"

                sub="${{1:-}}"
                shift || true

                case "$sub" in
                  ps)
                    svc=""
                    while [[ $# -gt 0 ]]; do
                      case "$1" in
                        --filter)
                          case "${{2:-}}" in
                            label=com.docker.compose.service=*)
                              svc="${{2#label=com.docker.compose.service=}}"
                              ;;
                          esac
                          shift 2
                          ;;
                        *)
                          shift
                          ;;
                      esac
                    done
                    if [[ -n "$svc" ]]; then
                      cname="openwyd-${{svc}}-1"
                      if [[ -f "${{STATE_DIR}}/${{cname}}.status" ]]; then
                        printf '%s\\n' "$cname"
                      fi
                    fi
                    ;;
                  inspect)
                    fmt=""
                    target=""
                    while [[ $# -gt 0 ]]; do
                      case "$1" in
                        --format|-f)
                          fmt="$2"
                          shift 2
                          ;;
                        *)
                          target="$1"
                          shift
                          ;;
                      esac
                    done
                    if [[ "$fmt" == *"State.Health"* ]]; then
                      cat "${{STATE_DIR}}/${{target}}.health" 2>/dev/null || printf 'none'
                    else
                      cat "${{STATE_DIR}}/${{target}}.status" 2>/dev/null || printf 'missing'
                    fi
                    ;;
                  exec)
                    exit 0
                    ;;
                  compose)
                    # Strip leading global compose options to find action
                    while [[ $# -gt 0 ]]; do
                      case "$1" in
                        --project-directory|-p|-f)
                          shift 2
                          ;;
                        *)
                          break
                          ;;
                      esac
                    done
                    action="${{1:-}}"
                    shift || true
                    case "$action" in
                      stop)
                        while [[ $# -gt 0 ]]; do
                          case "$1" in
                            -t|--timeout)
                              shift 2
                              ;;
                            *)
                              cname="openwyd-${{1}}-1"
                              if [[ -f "${{STATE_DIR}}/${{cname}}.status" ]]; then
                                printf 'exited' > "${{STATE_DIR}}/${{cname}}.status"
                              fi
                              shift
                              ;;
                          esac
                        done
                        ;;
                      up)
                        while [[ $# -gt 0 ]]; do
                          case "$1" in
                            -d|--no-deps|--build)
                              shift
                              ;;
                            *)
                              cname="openwyd-${{1}}-1"
                              printf 'running' > "${{STATE_DIR}}/${{cname}}.status"
                              if [[ "$1" != "pg-backup" ]]; then
                                printf 'healthy' > "${{STATE_DIR}}/${{cname}}.health"
                              else
                                printf 'none' > "${{STATE_DIR}}/${{cname}}.health"
                              fi
                              shift
                              ;;
                          esac
                        done
                        ;;
                      restart)
                        while [[ $# -gt 0 ]]; do
                          case "$1" in
                            -t|--timeout)
                              shift 2
                              ;;
                            *)
                              cname="openwyd-${{1}}-1"
                              printf 'running' > "${{STATE_DIR}}/${{cname}}.status"
                              shift
                              ;;
                          esac
                        done
                        ;;
                    esac
                    ;;
                  *)
                    exit 0
                    ;;
                esac
                """
            ),
            encoding="utf-8",
        )
        stub_docker.chmod(stub_docker.stat().st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)

        env = {"PATH": f"{tmp_dir}:{os.environ.get('PATH', '')}"}
        return tmp_dir, log_file, env

    def test_graceful_restart_runtime_sequence_with_stub_docker(self) -> None:
        _, log_file, stub_env = self._make_stub_docker_env(include_pg_backup=False)

        res = run_ops(
            [
                "--mode",
                "prod",
                "graceful-restart",
                "--skip-backup",
                "--stop-timeout",
                "30",
            ],
            extra_env=stub_env,
        )
        self.assertEqual(
            res.returncode,
            0,
            f"graceful-restart failed with stub docker (rc={res.returncode}):\n"
            f"STDOUT:\n{res.stdout}\nSTDERR:\n{res.stderr}",
        )

        lines = log_file.read_text(encoding="utf-8").splitlines()

        def find_index(pattern: str) -> int:
            for idx, line in enumerate(lines):
                if re.search(pattern, line):
                    return idx
            self.fail(f"Expected docker invocation matching {pattern!r} not found in log:\n" + "\n".join(lines))

        idx_stop_tmsrv = find_index(r"^compose .* stop -t 30 tmsrv$")
        idx_stop_dbsrv = find_index(r"^compose .* stop -t 30 dbsrv$")
        idx_up_dbsrv = find_index(r"^compose .* up -d --no-deps dbsrv$")
        idx_up_tmsrv = find_index(r"^compose .* up -d --no-deps tmsrv$")
        idx_restart_edge = find_index(r"^compose .* restart -t 15 gateway web$")
        idx_health_probe = find_index(r"^exec openwyd-(dbsrv|gateway|web)-1 wget .*/healthz$")

        self.assertLess(idx_stop_tmsrv, idx_stop_dbsrv, "tmsrv must stop BEFORE dbsrv")
        self.assertLess(idx_stop_dbsrv, idx_up_dbsrv, "dbsrv must stop BEFORE coming back up")
        self.assertLess(idx_up_dbsrv, idx_up_tmsrv, "dbsrv must come up BEFORE tmsrv")
        self.assertLess(idx_up_tmsrv, idx_restart_edge, "tmsrv must come up BEFORE edge/web restart")
        self.assertLess(idx_restart_edge, idx_health_probe, "edge/web restart must happen BEFORE final health probes")

        for line in lines:
            self.assertNotRegex(line, r"^compose .* down\b", f"graceful-restart must never call compose down: {line}")
            self.assertNotRegex(line, r"^(compose .* )?kill\b", f"graceful-restart must never kill containers: {line}")

    def test_health_with_backup_requires_pg_backup_container(self) -> None:
        # When pg-backup is missing: health without --with-backup passes, health --with-backup fails.
        _, _, stub_env_missing = self._make_stub_docker_env(include_pg_backup=False)

        res_without = run_ops(["--mode", "prod", "health"], extra_env=stub_env_missing)
        self.assertEqual(
            res_without.returncode,
            0,
            f"health without --with-backup should pass when pg-backup is absent:\n"
            f"STDOUT:\n{res_without.stdout}\nSTDERR:\n{res_without.stderr}",
        )

        res_with_missing = run_ops(["--mode", "prod", "health", "--with-backup"], extra_env=stub_env_missing)
        self.assertNotEqual(
            res_with_missing.returncode,
            0,
            f"health --with-backup MUST fail when pg-backup is missing:\n"
            f"STDOUT:\n{res_with_missing.stdout}\nSTDERR:\n{res_with_missing.stderr}",
        )
        combined = f"{res_with_missing.stdout}\n{res_with_missing.stderr}"
        self.assertIn("pg-backup", combined)
        self.assertIn("FAIL", combined)

        # When pg-backup is running: health --with-backup passes.
        tmp_present, _, stub_env_present = self._make_stub_docker_env(include_pg_backup=True)
        res_with_present = run_ops(["--mode", "prod", "health", "--with-backup"], extra_env=stub_env_present)
        self.assertEqual(
            res_with_present.returncode,
            0,
            f"health --with-backup should pass when pg-backup is running:\n"
            f"STDOUT:\n{res_with_present.stdout}\nSTDERR:\n{res_with_present.stderr}",
        )
        self.assertIn("pg-backup", res_with_present.stdout)

        # When pg-backup exists but is exited: --with-backup fails, without --with-backup warns & passes.
        (tmp_present / "state" / "openwyd-pg-backup-1.status").write_text("exited", encoding="utf-8")
        res_exited_required = run_ops(["--mode", "prod", "health", "--with-backup"], extra_env=stub_env_present)
        self.assertNotEqual(res_exited_required.returncode, 0)
        self.assertIn("FAIL", res_exited_required.stdout)

        res_exited_optional = run_ops(["--mode", "prod", "health"], extra_env=stub_env_present)
        self.assertEqual(res_exited_optional.returncode, 0)
        self.assertIn("WARN", res_exited_optional.stdout)


class TestProductionRunbookDoc(unittest.TestCase):
    def test_linux_docker_doc_covers_production_runbook_sections(self) -> None:
        self.assertTrue(DOC_RUNBOOK.is_file(), f"Missing {DOC_RUNBOOK}")
        content = DOC_RUNBOOK.read_text(encoding="utf-8")

        required_snippets = (
            ".env.example",
            "fullchain.pem",
            "privkey.pem",
            "compose.prod.yaml",
            "compose.backup.yaml",
            "compose_ops.sh",
            "pg_backup_restore.sh",
            "OPENWYD_ADMIN_TOKEN",
            "/v1/admin/summary",
            "graceful-restart",
        )
        for snippet in required_snippets:
            self.assertIn(
                snippet,
                content,
                f"docs/linux-docker.md missing required runbook content: {snippet!r}",
            )

        self.assertNotIn(
            "stop -t 30 tmsrv dbsrv",
            content,
            "docs/linux-docker.md must stop tmsrv and dbsrv sequentially (tmsrv before dbsrv), never in one command",
        )
        self.assertIn("stop -t 30 tmsrv", content)
        self.assertIn("stop -t 30 dbsrv", content)


if __name__ == "__main__":
    unittest.main()
