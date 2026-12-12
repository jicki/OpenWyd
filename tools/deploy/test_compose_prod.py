"""Contract tests for production Docker Compose, gateway-go Dockerfile, and Nginx HTTPS/WSS config."""

from __future__ import annotations

import os
import re
import subprocess
import unittest
from pathlib import Path

import yaml

REPO_ROOT = Path(__file__).resolve().parents[2]
COMPOSE_FILES = (
    REPO_ROOT / "compose.yaml",
    REPO_ROOT / "compose.postgres.yaml",
    REPO_ROOT / "compose.prod.yaml",
)
GATEWAY_DOCKERFILE = REPO_ROOT / "docker" / "gateway-go.Dockerfile"
NGINX_PROD_CONF = REPO_ROOT / "docker" / "nginx.prod.conf"
ENV_EXAMPLE = REPO_ROOT / ".env.example"
STRONG_TEST_PASSWORD = "ProdTest_Strong!Password99"


def run_compose_config(
    extra_env: dict[str, str] | None = None,
    strip_pg_password: bool = False,
    extra_args: list[str] | None = None,
) -> subprocess.CompletedProcess[str]:
    env = os.environ.copy()
    if strip_pg_password:
        env.pop("OPENWYD_PG_PASSWORD", None)
    else:
        env["OPENWYD_PG_PASSWORD"] = STRONG_TEST_PASSWORD
    if extra_env:
        env.update(extra_env)

    cmd = ["docker", "compose"]
    for path in COMPOSE_FILES:
        cmd.extend(["-f", str(path)])
    if extra_args:
        cmd.extend(extra_args)
    cmd.append("config")

    return subprocess.run(
        cmd,
        cwd=REPO_ROOT,
        env=env,
        capture_output=True,
        text=True,
        check=False,
    )


class TestComposeProdConfig(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.result = run_compose_config()
        cls.config: dict | None = None
        if cls.result.returncode == 0:
            cls.config = yaml.safe_load(cls.result.stdout)

    def _require_config(self) -> dict:
        self.assertEqual(
            self.result.returncode,
            0,
            f"docker compose config failed:\nSTDOUT:\n{self.result.stdout}\nSTDERR:\n{self.result.stderr}",
        )
        assert self.config is not None
        return self.config

    def test_missing_pg_password_is_rejected(self) -> None:
        res = run_compose_config(strip_pg_password=True)
        self.assertNotEqual(
            res.returncode,
            0,
            "compose.prod.yaml must require OPENWYD_PG_PASSWORD without a weak default",
        )
        self.assertIn("OPENWYD_PG_PASSWORD", res.stderr)

    def test_gateway_service_wired_and_hardened(self) -> None:
        cfg = self._require_config()
        services = cfg["services"]

        self.assertIn("gateway", services)
        self.assertNotIn(
            "wsproxy",
            services,
            "wsproxy must be disabled by default in production (e.g. via profiles)",
        )

        gateway = services["gateway"]
        env = gateway.get("environment", {})
        self.assertEqual(env.get("OPENWYD_GATEWAY_LISTEN"), "0.0.0.0:8282")
        self.assertEqual(env.get("OPENWYD_GATEWAY_TARGET"), "tmsrv:8281")
        self.assertEqual(str(env.get("OPENWYD_GATEWAY_ALLOW_CLIENT_TARGET")).lower(), "false")
        self.assertIn("OPENWYD_GATEWAY_ALLOWED_ORIGINS", env)
        self.assertEqual(env.get("OPENWYD_GATEWAY_PING_INTERVAL"), "30s")
        self.assertEqual(env.get("OPENWYD_GATEWAY_IDLE_TIMEOUT"), "90s")
        self.assertIn("healthcheck", gateway)
        self.assertEqual(gateway.get("depends_on", {}).get("tmsrv", {}).get("condition"), "service_healthy")

    def test_dbsrv_production_env_and_no_weak_default_password(self) -> None:
        cfg = self._require_config()
        services = cfg["services"]

        dbsrv = services["dbsrv"]
        env = dbsrv.get("environment", {})
        self.assertEqual(str(env.get("OPENWYD_PUBLIC_DEMO")), "0")
        self.assertEqual(env.get("OPENWYD_ENV"), "production")
        self.assertIn("OPENWYD_ADMIN_TOKEN", env)
        self.assertEqual(env.get("OPENWYD_ADMIN_TOKEN") or "", "")

        pg_dsn = str(env.get("OPENWYD_PG_DSN", ""))
        self.assertIn(STRONG_TEST_PASSWORD, pg_dsn)
        self.assertNotIn("openwyd_dev", pg_dsn)

        pg_env = services["postgres"].get("environment", {})
        self.assertEqual(pg_env.get("POSTGRES_PASSWORD"), STRONG_TEST_PASSWORD)
        self.assertNotIn("openwyd_dev", (REPO_ROOT / "compose.prod.yaml").read_text(encoding="utf-8"))

    def test_only_web_exposes_host_ports_80_and_443(self) -> None:
        cfg = self._require_config()
        services = cfg["services"]

        for internal_service in ("postgres", "dbsrv", "tmsrv", "gateway"):
            self.assertIn(internal_service, services)
            ports = services[internal_service].get("ports") or []
            self.assertEqual(
                ports,
                [],
                f"{internal_service} must not expose host ports in production, got {ports!r}",
            )

        web = services["web"]
        web_ports = web.get("ports") or []
        published_targets = {
            (str(p.get("published")), int(p.get("target")))
            for p in web_ports
            if isinstance(p, dict)
        }
        self.assertEqual(published_targets, {("80", 80), ("443", 443)})

        # Also verify wsproxy has no host ports even when legacy profile is enabled
        legacy_res = run_compose_config(extra_args=["--profile", "legacy-wsproxy"])
        self.assertEqual(legacy_res.returncode, 0, legacy_res.stderr)
        legacy_cfg = yaml.safe_load(legacy_res.stdout)
        self.assertEqual(legacy_cfg["services"]["wsproxy"].get("ports") or [], [])

    def test_web_depends_on_gateway_and_mounts_prod_nginx_and_certs(self) -> None:
        cfg = self._require_config()
        web = cfg["services"]["web"]

        depends_on = web.get("depends_on", {})
        self.assertIn("gateway", depends_on)
        self.assertNotIn("wsproxy", depends_on)

        volumes = web.get("volumes") or []
        targets = {v.get("target"): v for v in volumes if isinstance(v, dict)}
        self.assertIn("/etc/nginx/conf.d/default.conf", targets)
        self.assertTrue(
            str(targets["/etc/nginx/conf.d/default.conf"].get("source", "")).endswith("docker/nginx.prod.conf")
        )
        self.assertTrue(targets["/etc/nginx/conf.d/default.conf"].get("read_only"))

        self.assertIn("/etc/nginx/certs", targets)
        self.assertTrue(targets["/etc/nginx/certs"].get("read_only"))

    def test_logging_and_resource_limits_configured(self) -> None:
        cfg = self._require_config()
        services = cfg["services"]

        for name in ("postgres", "dbsrv", "tmsrv", "gateway", "web"):
            svc = services[name]
            logging_cfg = svc.get("logging", {})
            self.assertEqual(logging_cfg.get("driver"), "json-file", f"{name} missing json-file logging")
            opts = logging_cfg.get("options", {})
            self.assertEqual(opts.get("max-size"), "10m", f"{name} missing logging max-size=10m")
            self.assertEqual(str(opts.get("max-file")), "5", f"{name} missing logging max-file=5")

            limits = svc.get("deploy", {}).get("resources", {}).get("limits", {})
            self.assertTrue(limits.get("memory"), f"{name} missing deploy.resources.limits.memory")
            self.assertTrue(limits.get("cpus"), f"{name} missing deploy.resources.limits.cpus")

    def test_gateway_dockerfile_runs_as_non_root_uid_10001(self) -> None:
        self.assertTrue(GATEWAY_DOCKERFILE.is_file(), f"Missing {GATEWAY_DOCKERFILE}")
        content = GATEWAY_DOCKERFILE.read_text(encoding="utf-8")

        self.assertRegex(content, r"--uid\s+10001\b")
        user_lines = [
            line.strip()
            for line in content.splitlines()
            if line.strip().startswith("USER ")
        ]
        self.assertTrue(user_lines, "Dockerfile must specify a non-root USER instruction")
        final_user = user_lines[-1]
        self.assertNotIn("root", final_user.lower())
        self.assertRegex(
            final_user,
            r"^USER\s+(10001(:10001)?|openwyd)$",
            f"Final USER must run as UID 10001 / openwyd, got: {final_user!r}",
        )
        self.assertIn("./cmd/gateway-go", content)

    def test_nginx_prod_conf_tls_wss_auth_and_admin_block(self) -> None:
        self.assertTrue(NGINX_PROD_CONF.is_file(), f"Missing {NGINX_PROD_CONF}")
        content = NGINX_PROD_CONF.read_text(encoding="utf-8")

        # HTTP -> HTTPS redirect with /healthz exemption
        self.assertRegex(content, r"listen\s+80\b")
        self.assertIn("return 301 https://$host$request_uri;", content)
        self.assertIn("location = /healthz", content)

        # TLSv1.2 / TLSv1.3 on 443
        self.assertRegex(content, r"listen\s+443\s+ssl\b")
        self.assertRegex(content, r"ssl_protocols\s+TLSv1\.2\s+TLSv1\.3;")
        self.assertIn("/etc/nginx/certs/fullchain.pem", content)
        self.assertIn("/etc/nginx/certs/privkey.pem", content)

        # = /ws -> gateway:8282 (not wsproxy) with WebSocket headers and client IP forwarding
        self.assertIn("location = /ws {", content)
        self.assertIn("proxy_pass http://gateway:8282;", content)
        self.assertNotIn("wsproxy", content)
        self.assertIn("proxy_set_header Upgrade $http_upgrade;", content)
        self.assertIn("proxy_set_header X-Forwarded-For $proxy_add_x_forwarded_for;", content)
        self.assertIn("proxy_set_header X-Real-IP $remote_addr;", content)

        # /api/auth/ -> dbsrv:7515/v1/auth/
        self.assertIn("location /api/auth/", content)
        self.assertIn("proxy_pass http://dbsrv:7515/v1/auth/;", content)

        # Explicit /v1/admin, /api/admin, and /api/v1/admin blocks returning 403
        for admin_prefix in (r"\/v1\/admin", r"\/api\/admin", r"\/api\/v1\/admin"):
            self.assertRegex(
                content,
                rf"location\s+[^\{{]*{admin_prefix}[^\{{]*\{{[^}}]*return\s+403;",
                f"nginx.prod.conf must explicitly block {admin_prefix} with 403",
            )

        # Every location declaring Cache-Control must repeat security headers so Nginx does not drop them
        location_blocks = re.findall(
            r"(^\s*location\s+[^\n]+\{\n.*?\n\s*\})",
            content,
            flags=re.MULTILINE | re.DOTALL,
        )
        cache_blocks = [blk for blk in location_blocks if "add_header Cache-Control" in blk]
        self.assertEqual(len(cache_blocks), 7, "expected 7 HTML/asset Cache-Control locations")
        required_security_headers = (
            "Strict-Transport-Security",
            "X-Content-Type-Options",
            "X-Frame-Options",
            "Referrer-Policy",
        )
        for blk in cache_blocks:
            for hdr in required_security_headers:
                self.assertIn(
                    hdr,
                    blk,
                    f"Nginx location with add_header Cache-Control must repeat {hdr}:\n{blk}",
                )

        # /tiered_asset_manifest.json must be served with no-cache and all 4 security headers
        tiered_manifest_blocks = [
            blk
            for blk in location_blocks
            if re.match(r"^\s*location\s+=\s+/tiered_asset_manifest\.json\s*\{", blk)
        ]
        self.assertEqual(
            len(tiered_manifest_blocks),
            1,
            "nginx.prod.conf must declare location = /tiered_asset_manifest.json",
        )
        tiered_block = tiered_manifest_blocks[0]
        self.assertIn('add_header Cache-Control "no-cache" always;', tiered_block)
        self.assertIn("try_files $uri =404;", tiered_block)
        for hdr in required_security_headers:
            self.assertIn(
                hdr,
                tiered_block,
                f"location = /tiered_asset_manifest.json must repeat {hdr}:\n{tiered_block}",
            )

    def test_env_example_documents_production_vars_without_weak_default(self) -> None:
        self.assertTrue(ENV_EXAMPLE.is_file(), f"Missing {ENV_EXAMPLE}")
        content = ENV_EXAMPLE.read_text(encoding="utf-8")

        self.assertIn("OPENWYD_PG_PASSWORD=", content)
        self.assertIn("OPENWYD_ENV=production", content)
        self.assertIn("OPENWYD_PUBLIC_DEMO=0", content)
        self.assertIn("OPENWYD_TLS_CERT_DIR=", content)
        self.assertIn("OPENWYD_GATEWAY_ALLOWED_ORIGINS=", content)
        self.assertIn("OPENWYD_GATEWAY_PING_INTERVAL=", content)
        self.assertIn("OPENWYD_GATEWAY_IDLE_TIMEOUT=", content)
        self.assertIn("OPENWYD_ADMIN_TOKEN=", content)
        self.assertNotIn("openwyd_dev", content)


if __name__ == "__main__":
    unittest.main()
