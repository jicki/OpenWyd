"""Tests for Docker Compose lifecycle operations script, production compose hardening, and runbook."""

from __future__ import annotations

import os
import re
import subprocess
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


if __name__ == "__main__":
    unittest.main()
