"""Integration and contract tests for PostgreSQL backup, SHA-256 verification, and restore drill."""

from __future__ import annotations

import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

import yaml

REPO_ROOT = Path(__file__).resolve().parents[2]
BACKUP_SCRIPT = REPO_ROOT / "deploy" / "scripts" / "pg_backup_restore.sh"
COMPOSE_BASE = REPO_ROOT / "compose.yaml"
COMPOSE_PG = REPO_ROOT / "compose.postgres.yaml"
COMPOSE_PROD = REPO_ROOT / "compose.prod.yaml"
COMPOSE_BACKUP = REPO_ROOT / "compose.backup.yaml"

PG_CONTAINER = os.environ.get("OPENWYD_PG_CONTAINER", "openwyd-postgres-1")
PG_DB = os.environ.get("OPENWYD_PG_DB", "openwyd")
PG_USER = os.environ.get("OPENWYD_PG_USER", "openwyd")

REQUIRED_TABLES = (
    "accounts",
    "characters",
    "season_progress",
    "kefra_state",
    "royal_arena_results",
    "season_configs",
)


def run_script(args: list[str], extra_env: dict[str, str] | None = None) -> subprocess.CompletedProcess[str]:
    env = os.environ.copy()
    # Ensure host-mode tests default cleanly unless explicitly overridden
    env.pop("PGHOST", None)
    if extra_env:
        env.update(extra_env)
    return subprocess.run(
        [str(BACKUP_SCRIPT), *args],
        cwd=REPO_ROOT,
        env=env,
        capture_output=True,
        text=True,
        check=False,
    )


def list_verify_databases() -> list[str]:
    res = subprocess.run(
        [
            "docker",
            "exec",
            PG_CONTAINER,
            "psql",
            "-U",
            PG_USER,
            "-d",
            "postgres",
            "-tAc",
            "SELECT datname FROM pg_database WHERE datname LIKE 'openwyd_verify_%';",
        ],
        capture_output=True,
        text=True,
        check=True,
    )
    return [line.strip() for line in res.stdout.splitlines() if line.strip()]


class TestPgBackupRestore(unittest.TestCase):
    def setUp(self) -> None:
        base_tmp = Path("/tmp/opencode")
        base_tmp.mkdir(parents=True, exist_ok=True)
        self.tmp_dir = Path(tempfile.mkdtemp(prefix="pg_backup_test_", dir=base_tmp))

    def tearDown(self) -> None:
        shutil.rmtree(self.tmp_dir, ignore_errors=True)

    def _create_backup(self, out_dir: Path | None = None, retain: int = 14) -> Path:
        target_dir = out_dir or self.tmp_dir
        res = run_script(
            [
                "backup",
                "--out-dir",
                str(target_dir),
                "--retain",
                str(retain),
                "--container",
                PG_CONTAINER,
                "--db",
                PG_DB,
                "--user",
                PG_USER,
            ]
        )
        self.assertEqual(
            res.returncode,
            0,
            f"backup failed (rc={res.returncode}):\nSTDOUT:\n{res.stdout}\nSTDERR:\n{res.stderr}",
        )
        dumps = sorted(target_dir.glob("*.dump"), key=lambda p: p.stat().st_mtime_ns)
        self.assertTrue(dumps, f"No .dump archive created in {target_dir}")
        latest = dumps[-1]
        self.assertGreater(latest.stat().st_size, 0, "Backup .dump archive must be non-empty")
        sha_file = Path(f"{latest}.sha256")
        self.assertTrue(sha_file.is_file(), f"Missing SHA-256 sidecar {sha_file}")
        self.assertGreater(sha_file.stat().st_size, 0, "SHA-256 sidecar must be non-empty")
        return latest

    def test_script_exists_and_is_executable(self) -> None:
        self.assertTrue(BACKUP_SCRIPT.is_file(), f"Missing {BACKUP_SCRIPT}")
        self.assertTrue(os.access(BACKUP_SCRIPT, os.X_OK), f"{BACKUP_SCRIPT} must be executable")

    def test_backup_produces_dump_sha256_and_enforces_retention(self) -> None:
        for _ in range(3):
            self._create_backup(retain=2)

        dumps = sorted(self.tmp_dir.glob("*.dump"))
        shas = sorted(self.tmp_dir.glob("*.dump.sha256"))
        self.assertEqual(len(dumps), 2, f"Expected 2 retained dumps, found {dumps}")
        self.assertEqual(len(shas), 2, f"Expected 2 retained sha256 files, found {shas}")
        for dump in dumps:
            self.assertTrue(Path(f"{dump}.sha256").is_file())

    def test_verify_restores_into_temp_db_checks_required_tables_and_drops_temp_db(self) -> None:
        dump = self._create_backup()
        before_dbs = set(list_verify_databases())

        res = run_script(
            [
                "verify",
                "--archive",
                str(dump),
                "--container",
                PG_CONTAINER,
                "--user",
                PG_USER,
            ]
        )
        self.assertEqual(
            res.returncode,
            0,
            f"verify failed (rc={res.returncode}):\nSTDOUT:\n{res.stdout}\nSTDERR:\n{res.stderr}",
        )

        combined_output = f"{res.stdout}\n{res.stderr}"
        for table in REQUIRED_TABLES:
            self.assertIn(
                table,
                combined_output,
                f"verify output must report table {table!r}:\n{combined_output}",
            )

        after_dbs = set(list_verify_databases())
        self.assertEqual(
            after_dbs - before_dbs,
            set(),
            f"verify leaked temporary verification database(s): {after_dbs - before_dbs}",
        )

    def test_verify_rejects_tampered_archive_by_one_byte(self) -> None:
        dump = self._create_backup()
        before_dbs = set(list_verify_databases())

        raw = bytearray(dump.read_bytes())
        self.assertGreater(len(raw), 16)
        raw[len(raw) // 2] ^= 0x01
        dump.write_bytes(bytes(raw))

        res = run_script(
            [
                "verify",
                "--archive",
                str(dump),
                "--container",
                PG_CONTAINER,
                "--user",
                PG_USER,
            ]
        )
        self.assertNotEqual(
            res.returncode,
            0,
            f"verify MUST fail on 1-byte tampered archive!\nSTDOUT:\n{res.stdout}\nSTDERR:\n{res.stderr}",
        )

        after_dbs = set(list_verify_databases())
        self.assertEqual(after_dbs - before_dbs, set())

    def test_verify_rejects_missing_sha256_sidecar(self) -> None:
        dump = self._create_backup()
        Path(f"{dump}.sha256").unlink()

        res = run_script(
            [
                "verify",
                "--archive",
                str(dump),
                "--container",
                PG_CONTAINER,
                "--user",
                PG_USER,
            ]
        )
        self.assertNotEqual(
            res.returncode,
            0,
            f"verify MUST fail when .sha256 sidecar is missing!\nSTDOUT:\n{res.stdout}\nSTDERR:\n{res.stderr}",
        )

    def test_restore_requires_confirm_and_restores_into_isolated_db(self) -> None:
        dump = self._create_backup()
        isolated_db = f"openwyd_restore_test_{os.getpid()}"

        # Without --confirm, restore must refuse immediately
        no_confirm = run_script(
            [
                "restore",
                "--archive",
                str(dump),
                "--container",
                PG_CONTAINER,
                "--db",
                isolated_db,
                "--user",
                PG_USER,
            ]
        )
        self.assertNotEqual(
            no_confirm.returncode,
            0,
            f"restore without --confirm must fail!\nSTDOUT:\n{no_confirm.stdout}\nSTDERR:\n{no_confirm.stderr}",
        )

        try:
            # With --confirm, restore succeeds into isolated test DB
            with_confirm = run_script(
                [
                    "restore",
                    "--archive",
                    str(dump),
                    "--confirm",
                    "--container",
                    PG_CONTAINER,
                    "--db",
                    isolated_db,
                    "--user",
                    PG_USER,
                ]
            )
            self.assertEqual(
                with_confirm.returncode,
                0,
                f"restore --confirm failed:\nSTDOUT:\n{with_confirm.stdout}\nSTDERR:\n{with_confirm.stderr}",
            )

            # Confirm required tables exist in restored isolated DB
            tbl_check = subprocess.run(
                [
                    "docker",
                    "exec",
                    PG_CONTAINER,
                    "psql",
                    "-U",
                    PG_USER,
                    "-d",
                    isolated_db,
                    "-tAc",
                    "SELECT tablename FROM pg_tables WHERE schemaname = 'public';",
                ],
                capture_output=True,
                text=True,
                check=True,
            )
            tables = {line.strip() for line in tbl_check.stdout.splitlines() if line.strip()}
            for table in REQUIRED_TABLES:
                self.assertIn(table, tables, f"Restored DB missing table {table!r}")

            # Re-restoring into an already populated DB must also succeed cleanly (--clean --if-exists)
            second_restore = run_script(
                [
                    "restore",
                    "--archive",
                    str(dump),
                    "--confirm",
                    "--container",
                    PG_CONTAINER,
                    "--db",
                    isolated_db,
                    "--user",
                    PG_USER,
                ]
            )
            self.assertEqual(
                second_restore.returncode,
                0,
                f"re-restore into existing DB failed:\nSTDOUT:\n{second_restore.stdout}\nSTDERR:\n{second_restore.stderr}",
            )

            # Tampered archive must be rejected even with --confirm
            raw = bytearray(dump.read_bytes())
            raw[-1] ^= 0x01
            dump.write_bytes(bytes(raw))
            tampered_restore = run_script(
                [
                    "restore",
                    "--archive",
                    str(dump),
                    "--confirm",
                    "--container",
                    PG_CONTAINER,
                    "--db",
                    isolated_db,
                    "--user",
                    PG_USER,
                ]
            )
            self.assertNotEqual(
                tampered_restore.returncode,
                0,
                "restore --confirm MUST reject tampered archive",
            )
        finally:
            subprocess.run(
                [
                    "docker",
                    "exec",
                    PG_CONTAINER,
                    "psql",
                    "-U",
                    PG_USER,
                    "-d",
                    "postgres",
                    "-c",
                    f'DROP DATABASE IF EXISTS "{isolated_db}" WITH (FORCE);',
                ],
                capture_output=True,
                text=True,
                check=False,
            )


class TestComposeBackupOverlay(unittest.TestCase):
    def test_compose_backup_parses_with_base_and_postgres(self) -> None:
        self.assertTrue(COMPOSE_BACKUP.is_file(), f"Missing {COMPOSE_BACKUP}")

        res = subprocess.run(
            [
                "docker",
                "compose",
                "-f",
                str(COMPOSE_BASE),
                "-f",
                str(COMPOSE_PG),
                "-f",
                str(COMPOSE_BACKUP),
                "config",
            ],
            cwd=REPO_ROOT,
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(
            res.returncode,
            0,
            f"docker compose config failed:\nSTDOUT:\n{res.stdout}\nSTDERR:\n{res.stderr}",
        )

        cfg = yaml.safe_load(res.stdout)
        services = cfg.get("services", {})
        self.assertIn("pg-backup", services)
        svc = services["pg-backup"]
        self.assertEqual(svc.get("image"), "postgres:16-alpine")
        self.assertEqual(
            svc.get("depends_on", {}).get("postgres", {}).get("condition"),
            "service_healthy",
        )

        env = svc.get("environment", {})
        self.assertEqual(env.get("PGHOST"), "postgres")
        self.assertIn("OPENWYD_BACKUP_INTERVAL_SEC", env)
        self.assertIn("OPENWYD_BACKUP_RETAIN", env)
        self.assertIn("PGPASSWORD", env)

        volumes = svc.get("volumes") or []
        script_mounted = any(
            isinstance(v, dict)
            and str(v.get("source", "")).endswith("deploy/scripts/pg_backup_restore.sh")
            and v.get("read_only")
            for v in volumes
        )
        self.assertTrue(script_mounted, f"pg-backup must mount pg_backup_restore.sh read-only: {volumes!r}")

        logging_cfg = svc.get("logging", {})
        self.assertEqual(logging_cfg.get("driver"), "json-file")
        self.assertEqual(logging_cfg.get("options", {}).get("max-size"), "10m")
        self.assertEqual(str(logging_cfg.get("options", {}).get("max-file")), "5")

        limits = svc.get("deploy", {}).get("resources", {}).get("limits", {})
        self.assertTrue(limits.get("memory"))
        self.assertTrue(limits.get("cpus"))

    def test_compose_backup_parses_with_prod_overlay(self) -> None:
        env = os.environ.copy()
        env["OPENWYD_PG_PASSWORD"] = "ProdBackup_Strong!Pass99"

        res = subprocess.run(
            [
                "docker",
                "compose",
                "-f",
                str(COMPOSE_BASE),
                "-f",
                str(COMPOSE_PG),
                "-f",
                str(COMPOSE_PROD),
                "-f",
                str(COMPOSE_BACKUP),
                "config",
            ],
            cwd=REPO_ROOT,
            env=env,
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(
            res.returncode,
            0,
            f"docker compose prod+backup config failed:\nSTDOUT:\n{res.stdout}\nSTDERR:\n{res.stderr}",
        )


if __name__ == "__main__":
    unittest.main()
