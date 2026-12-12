#!/usr/bin/env python3
"""TDD unit tests for 3-tier WASM streaming asset bundling and validation."""

from __future__ import annotations

import json
import os
import sys
import tempfile
import textwrap
import unittest
from pathlib import Path
from unittest import mock

TOOLS_DIR = Path(__file__).resolve().parent
REPO_ROOT = TOOLS_DIR.parents[2]
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import build_wasm_asset_bundle as bundle_tool
import prepare_pages_site
import split_asset_tiers as tier_split


FAKE_FILE_PACKAGER_BODY = textwrap.dedent(
    '''\
    #!/usr/bin/env python3
    """Minimal fake Emscripten 6 file_packager.py for unit tests."""
    import hashlib
    import json
    import shlex
    import sys
    from pathlib import Path

    argv = sys.argv[1:]
    if len(argv) == 1 and argv[0].startswith("@"):
        argv = shlex.split(Path(argv[0][1:]).read_text(encoding="utf-8"))

    data_name = argv[0]
    loader_name = None
    preloads = []
    i = 1
    while i < len(argv):
        tok = argv[i]
        if tok == "--preload":
            i += 1
            while i < len(argv) and not argv[i].startswith("--"):
                preloads.append(argv[i])
                i += 1
            continue
        if tok.startswith("--js-output="):
            loader_name = tok.split("=", 1)[1]
        i += 1

    payload = bytearray()
    files_meta = []
    for entry in preloads:
        src, _, dst = entry.partition("@")
        src_path = Path(src.replace("@@", "@"))
        blob = src_path.read_bytes()
        start = len(payload)
        payload.extend(blob)
        end = len(payload)
        files_meta.append({"filename": dst, "start": start, "end": end})

    Path(data_name).write_bytes(bytes(payload))
    pkg_uuid = "sha256-" + hashlib.sha256(bytes(payload)).hexdigest()
    meta_json = json.dumps({
        "files": files_meta,
        "remote_package_size": len(payload),
        "package_uuid": pkg_uuid,
    })

    loader_js = f"""
      var Module = typeof Module != 'undefined' ? Module : {{}};
      if (!Module['expectedDataFileDownloads']) Module['expectedDataFileDownloads'] = 0;
      Module['expectedDataFileDownloads']++;
      (() => {{
        async function loadPackage(metadata) {{
          var PACKAGE_PATH = '';
          var PACKAGE_NAME = '{data_name}';
          var REMOTE_PACKAGE_BASE = '{data_name}';
          var REMOTE_PACKAGE_NAME = Module['locateFile'] ? Module['locateFile'](REMOTE_PACKAGE_BASE, '') : REMOTE_PACKAGE_BASE;
          var REMOTE_PACKAGE_SIZE = metadata['remote_package_size'];
          var PACKAGE_UUID = metadata['package_uuid'];
          var PACKAGE_STORE_NAME = 'PACKAGES';
          var METADATA_STORE_NAME = 'METADATA';
          var IDB_RO = 'readonly';
          var IDB_RW = 'readwrite';
          var CHUNK_SIZE = 64 * 1024 * 1024;

          async function fetchRemotePackage(packageName, packageSize) {{
            if (!Module['dataFileDownloads']) Module['dataFileDownloads'] = {{}};
            var response = await fetch(packageName);
            const chunks = [];
            const headers = response.headers;
            const total = Number(headers.get('Content-Length') || packageSize);
            let loaded = 0;

            Module['setStatus'] && Module['setStatus']('Downloading data...');
            const reader = response.body.getReader();

            while (1) {{
              var {{done, value}} = await reader.read();
              if (done) break;
              chunks.push(value);
              loaded += value.length;
              Module['dataFileDownloads'][packageName] = {{loaded, total}};

              let totalLoaded = 0;
              let totalSize = 0;

              for (const download of Object.values(Module['dataFileDownloads'])) {{
                totalLoaded += download.loaded;
                totalSize += download.total;
              }}

              Module['setStatus'] && Module['setStatus'](`Downloading data... (${{totalLoaded}}/${{totalSize}})`);
            }}

            const packageData = new Uint8Array(chunks.map((c) => c.length).reduce((a, b) => a + b, 0));
            let offset = 0;
            for (const chunk of chunks) {{
              packageData.set(chunk, offset);
              offset += chunk.length;
            }}
            return packageData.buffer;
          }}

        async function runWithFS(Module) {{
          function assert(check, msg) {{
            if (!check) throw new Error(msg);
          }}
          for (var file of metadata['files']) {{
            var name = file['filename'];
            Module['addRunDependency'](`fp ${{name}}`);
          }}
            async function cacheRemotePackage(db, packageName, packageData, packageMeta) {{
              return packageData;
            }}

            async function fetchCachedPackage(db, packageName, metadata) {{
              return new ArrayBuffer(0);
            }}

          async function processPackageData(arrayBuffer) {{
            assert(arrayBuffer, 'Loading data file failed.');
            var byteArray = new Uint8Array(arrayBuffer);
              for (var file of metadata['files']) {{
                var name = file['filename'];
                var data = byteArray.subarray(file['start'], file['end']);
            Module['FS_createDataFile'](name, null, data, true, true, true);
            Module['removeRunDependency'](`fp ${{name}}`);
              }}
              Module['removeRunDependency']('datafile_{data_name}');
          }}
          Module['addRunDependency']('datafile_{data_name}');

          if (!Module['preloadResults']) Module['preloadResults'] = {{}};

            async function preloadFallback(error) {{
              processPackageData(await fetchRemotePackage(REMOTE_PACKAGE_NAME, REMOTE_PACKAGE_SIZE));
            }}

            try {{
              var packageData = await fetchRemotePackage(REMOTE_PACKAGE_NAME, REMOTE_PACKAGE_SIZE);
              processPackageData(packageData);
            }} catch(e) {{
              await preloadFallback(e);
            }}

            Module['setStatus'] && Module['setStatus']('Downloading...');
        }}
        if (Module['calledRun']) {{
          runWithFS(Module);
        }} else {{
          if (!Module['preRun']) Module['preRun'] = [];
          Module['preRun'].push(runWithFS);
        }}
        }}
        loadPackage({meta_json});
      }})();
    """
    Path(loader_name).write_text(loader_js, encoding="utf-8")
    '''
)


def _create_synthetic_repo(root: Path, *, oversize_tier0: bool = False) -> tuple[Path, Path, Path]:
    """Build a synthetic repo with required Tier 0, Tier 1, and Tier 2 files."""
    files: list[tuple[str, str, bytes]] = [
        ("assets/AniSound4.txt", "/AniSound4.txt", b"sound-table\n" * 16),
        ("assets/Mesh/BoneAni4.txt", "/Mesh/BoneAni4.txt", b"bone-table\n" * 16),
        ("assets/Mesh/ValidIndex.bin", "/Mesh/ValidIndex.bin", b"\x01\x02\x03\x04" * 64),
        ("assets/ItemList.bin", "/ItemList.bin", b"ITEM" * 128),
        ("assets/SkillData.bin", "/SkillData.bin", b"SKIL" * 64),
        ("assets/MountData.bin", "/MountData.bin", b"MNT!" * 64),
        ("assets/object.bin", "/object.bin", b"OBJ!" * 128),
        ("assets/serverlist.bin", "/serverlist.bin", b"SRV!" * 64),
        ("assets/UI/SelServerScene2.bin", "/UI/SelServerScene2.bin", b"UI!!" * 128),
        ("assets/Env/EnvTextureList3.bin", "/Env/EnvTextureList3.bin", b"ENVT" * 64),
        ("assets/Effect/EffectTextureList.bin", "/Effect/EffectTextureList.bin", b"EFFL" * 64),
        ("assets/Env/AttributeMap.dat", "/Env/AttributeMap.dat", b"ATTR" * 128),
        ("assets/Sound/soundlist.txt", "/Sound/soundlist.txt", b"sfx\n" * 32),
        # Tier 1 Armia files
        ("assets/Env/Field1616.trn", "/Env/Field1616.trn", b"TRN!" * 256),
        ("assets/Env/tile01010.wys", "/Env/tile01010.wys", b"TILE" * 256),
        ("assets/Effect/Fire01.wys", "/Effect/Fire01.wys", b"FIRE" * 256),
        ("assets/Mesh/ahs001.msa", "/Mesh/ahs001.msa", b"AHS!" * 256),
        # Tier 2 On-demand files
        ("assets/Sound/ambient/human.wav", "/Sound/ambient/human.wav", b"WAVE" * 512),
        ("assets/Mesh/mt010101.msh", "/Mesh/mt010101.msh", b"MNT2" * 512),
        ("assets/OptimizedHD/Env/tile01080.wys.owhd", "/OptimizedHD/Env/tile01080.wys.owhd", b"OWHD" * 512),
    ]
    if oversize_tier0:
        # High-entropy incompressible payload that will exceed a small Brotli budget.
        files.append(("assets/UI/huge_random.wyt", "/UI/huge_random.wyt", os.urandom(64 * 1024)))

    manifest_lines: list[str] = []
    for rel, wasm_path, blob in files:
        dest = root / rel
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(blob)
        manifest_lines.append(f"{rel}@{wasm_path}")

    manifest_path = root / "webclient/client-wasm/config/startup-preload-manifest.txt"
    manifest_path.parent.mkdir(parents=True, exist_ok=True)
    manifest_path.write_text("\n".join(manifest_lines) + "\n", encoding="utf-8")

    budget_path = root / "webclient/client-wasm/config/mobile-tier-budget.json"
    budget = {
        "schema_version": 1,
        "brotli_ratio_estimate": 0.38,
        "tiers": {
            "tier0_boot": {"max_brotli_bytes": 16 * 1024 if oversize_tier0 else 47185920},
            "tier1_armia": {"max_brotli_bytes": 68157440},
            "tier2_ondemand": {"max_brotli_bytes": 419430400},
        },
    }
    budget_path.write_text(json.dumps(budget, indent=2) + "\n", encoding="utf-8")

    packager = root / "fake_file_packager.py"
    packager.write_text(FAKE_FILE_PACKAGER_BODY, encoding="utf-8")
    return manifest_path, budget_path, packager


class WasmTieredLoaderTests(unittest.TestCase):
    def test_real_preload_manifest_partitions_disjointly_and_covers_all_files(self) -> None:
        manifest_path = REPO_ROOT / "webclient/client-wasm/config/startup-preload-manifest.txt"
        budget_path = REPO_ROOT / "webclient/client-wasm/config/mobile-tier-budget.json"
        budget_cfg = json.loads(budget_path.read_text(encoding="utf-8"))
        raw_entries = bundle_tool.read_preload_entries(REPO_ROOT, manifest_path)

        tiers_map = bundle_tool.partition_entries_for_tiers(
            raw_entries,
            repo_root=REPO_ROOT,
            budget_config=budget_cfg,
        )
        self.assertEqual(
            tuple(tiers_map.keys()),
            ("tier0_boot", "tier1_armia", "tier2_ondemand"),
        )

        tier_path_sets: dict[str, set[str]] = {}
        for tier_name, tier_entries in tiers_map.items():
            self.assertGreater(len(tier_entries), 0, f"{tier_name} must not be empty")
            paths = {
                tier_split.normalize_wasm_path(item.split("@", 1)[1]).lower()
                for item in tier_entries
            }
            self.assertEqual(
                len(paths),
                len(tier_entries),
                f"duplicate wasm_path detected inside {tier_name}",
            )
            tier_path_sets[tier_name] = paths

        # Strictly disjoint across all 3 tiers.
        self.assertTrue(tier_path_sets["tier0_boot"].isdisjoint(tier_path_sets["tier1_armia"]))
        self.assertTrue(tier_path_sets["tier0_boot"].isdisjoint(tier_path_sets["tier2_ondemand"]))
        self.assertTrue(tier_path_sets["tier1_armia"].isdisjoint(tier_path_sets["tier2_ondemand"]))

        # Union of the 3 tiers equals the deduplicated full preload manifest.
        expected_union = {
            tier_split.normalize_wasm_path(item.split("@", 1)[1]).lower()
            for item in raw_entries
        }
        actual_union = (
            tier_path_sets["tier0_boot"]
            | tier_path_sets["tier1_armia"]
            | tier_path_sets["tier2_ondemand"]
        )
        self.assertEqual(actual_union, expected_union)

        # Every mandatory boot file must reside in tier0_boot.
        for required in tier_split.REQUIRED_TIER0_PATHS:
            self.assertIn(required, tier_path_sets["tier0_boot"])

    def test_build_tiered_asset_bundles_emits_three_bundles_manifest_and_brotli_metrics(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            manifest_path, budget_path, packager = _create_synthetic_repo(root)
            link_dir = root / "webclient/client-wasm/build/link"

            with mock.patch.object(bundle_tool, "_gdi_entries", return_value=[]), mock.patch.object(
                bundle_tool, "_file_packager", return_value=packager
            ):
                manifest = bundle_tool.build_tiered_asset_bundles(
                    repo_root=root,
                    manifest_path=manifest_path,
                    budget_path=budget_path,
                    link_dir=link_dir,
                    force=True,
                )

            manifest_file = link_dir / bundle_tool.TIERED_MANIFEST_NAME
            self.assertTrue(manifest_file.is_file())
            disk_manifest = json.loads(manifest_file.read_text(encoding="utf-8"))
            self.assertEqual(disk_manifest["schema_version"], bundle_tool.TIERED_MANIFEST_SCHEMA_VERSION)
            self.assertEqual(disk_manifest["total_files"], manifest["total_files"])

            all_paths: set[str] = set()
            for tier_name in ("tier0_boot", "tier1_armia", "tier2_ondemand"):
                tier_info = disk_manifest["tiers"][tier_name]
                loader_path = link_dir / tier_info["loader"]
                data_path = link_dir / tier_info["data"]
                self.assertTrue(loader_path.is_file(), f"missing {loader_path}")
                self.assertTrue(data_path.is_file(), f"missing {data_path}")
                self.assertTrue((link_dir / f"{tier_info['data']}.br").is_file())
                self.assertTrue((link_dir / f"{tier_info['loader']}.br").is_file())
                self.assertTrue(tier_info["loader"].startswith(f"openwyd_{tier_name}."))
                self.assertTrue(tier_info["data"].startswith(f"openwyd_{tier_name}."))
                self.assertEqual(len(tier_info["sha256"]), 64)
                self.assertGreater(tier_info["file_count"], 0)
                self.assertGreater(tier_info["raw_bytes"], 0)
                self.assertGreater(tier_info["brotli_bytes"], 0)
                self.assertLessEqual(tier_info["brotli_bytes"], tier_info["max_brotli_bytes"])

                loader_source = loader_path.read_text(encoding="utf-8")
                self.assertIn("__onOpenwydTierLoaded", loader_source)
                self.assertIn("__onOpenwydTierError", loader_source)
                self.assertIn(tier_name, loader_source)
                # Confirm __onOpenwydTierError is deterministically wired inside preloadFallback.
                self.assertGreater(
                    loader_source.index("__onOpenwydTierError"),
                    loader_source.index("async function preloadFallback(error)"),
                    f"{tier_name}: __onOpenwydTierError must be inside preloadFallback",
                )
                # Regression guard: __onOpenwydTierLoaded MUST fire AFTER FS_createDataFile inside processPackageData,
                # never inside the earlier pre-download dependency registration loop.
                self.assertGreater(
                    loader_source.index("__onOpenwydTierLoaded"),
                    loader_source.index("FS_createDataFile"),
                    f"{tier_name}: __onOpenwydTierLoaded must appear after FS_createDataFile",
                )
                if tier_name != "tier0_boot":
                    self.assertIn("__onOpenwydTierProgress", loader_source)
                    self.assertNotIn("addRunDependency", loader_source)
                    self.assertNotIn("removeRunDependency", loader_source)

                tier_paths = set(tier_info.get("sample_paths", []))
                self.assertTrue(all_paths.isdisjoint(tier_paths))
                all_paths |= tier_paths

            # Shared asset-content-hashes.json must preserve entries from ALL 3 tiers (no cross-tier clobbering).
            hash_cache_path = root / "webclient/client-wasm/build/cache/asset-content-hashes.json"
            self.assertTrue(hash_cache_path.is_file())
            hash_cache = json.loads(hash_cache_path.read_text(encoding="utf-8"))
            cached_keys = set(hash_cache.get("files", {}).keys())
            self.assertIn("assets/AniSound4.txt", cached_keys)  # tier0_boot
            self.assertIn("assets/Env/Field1616.trn", cached_keys)  # tier1_armia
            self.assertIn("assets/Sound/ambient/human.wav", cached_keys)  # tier2_ondemand
            self.assertEqual(len(cached_keys), manifest["total_files"])

            budget_cfg = json.loads(budget_path.read_text(encoding="utf-8"))
            violations = bundle_tool.validate_tiered_manifest(disk_manifest, budget_cfg)
            self.assertEqual(violations, [])

    def test_validate_tiered_manifest_fails_when_brotli_budget_exceeded(self) -> None:
        budget_cfg = {
            "tiers": {
                "tier0_boot": {"max_brotli_bytes": 47185920},
                "tier1_armia": {"max_brotli_bytes": 68157440},
                "tier2_ondemand": {"max_brotli_bytes": 419430400},
            }
        }
        over_budget_manifest = {
            "schema_version": 1,
            "total_files": 30,
            "tiers": {
                "tier0_boot": {
                    "name": "tier0_boot",
                    "loader": "openwyd_tier0_boot." + ("a" * 64) + ".js",
                    "data": "openwyd_tier0_boot." + ("a" * 64) + ".data",
                    "sha256": "a" * 64,
                    "file_count": 10,
                    "raw_bytes": 120_000_000,
                    "brotli_bytes": 47185921,
                    "max_brotli_bytes": 47185920,
                },
                "tier1_armia": {
                    "name": "tier1_armia",
                    "loader": "openwyd_tier1_armia." + ("b" * 64) + ".js",
                    "data": "openwyd_tier1_armia." + ("b" * 64) + ".data",
                    "sha256": "b" * 64,
                    "file_count": 10,
                    "raw_bytes": 100_000_000,
                    "brotli_bytes": 40_000_000,
                    "max_brotli_bytes": 68157440,
                },
                "tier2_ondemand": {
                    "name": "tier2_ondemand",
                    "loader": "openwyd_tier2_ondemand." + ("c" * 64) + ".js",
                    "data": "openwyd_tier2_ondemand." + ("c" * 64) + ".data",
                    "sha256": "c" * 64,
                    "file_count": 10,
                    "raw_bytes": 100_000_000,
                    "brotli_bytes": 50_000_000,
                    "max_brotli_bytes": 419430400,
                },
            },
        }
        violations = bundle_tool.validate_tiered_manifest(over_budget_manifest, budget_cfg)
        self.assertTrue(
            any("tier0_boot" in msg and "budget" in msg.lower() for msg in violations),
            f"expected tier0_boot budget violation, got {violations}",
        )

    def test_build_tiered_asset_bundles_raises_when_tier_exceeds_brotli_budget(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            manifest_path, budget_path, packager = _create_synthetic_repo(root, oversize_tier0=True)
            link_dir = root / "webclient/client-wasm/build/link"

            with mock.patch.object(bundle_tool, "_gdi_entries", return_value=[]), mock.patch.object(
                bundle_tool, "_file_packager", return_value=packager
            ):
                with self.assertRaises(RuntimeError):
                    bundle_tool.build_tiered_asset_bundles(
                        repo_root=root,
                        manifest_path=manifest_path,
                        budget_path=budget_path,
                        link_dir=link_dir,
                        force=True,
                    )

    def test_prepare_pages_site_collects_tiered_manifest_and_bundles(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            link_dir = root / "webclient/client-wasm/build/link"
            out_dir = root / "webclient/client-wasm/build/site"
            link_dir.mkdir(parents=True)

            # Minimal required monolithic + startup files
            (link_dir / "startup_harness.html").write_text("<html></html>", encoding="utf-8")
            (link_dir / "tmproject_startup.js").write_text("// startup", encoding="utf-8")
            (link_dir / "tmproject_startup.1234567890abcdef.js").write_text("// js", encoding="utf-8")
            (link_dir / "tmproject_startup.1234567890abcdef.wasm").write_bytes(b"\x00asm")
            (link_dir / "tmproject_startup.state.json").write_text(
                json.dumps({
                    "javascript": "tmproject_startup.1234567890abcdef.js",
                    "wasm": "tmproject_startup.1234567890abcdef.wasm",
                }),
                encoding="utf-8",
            )
            (link_dir / "openwyd_assets.js").write_text("// assets", encoding="utf-8")
            (link_dir / "openwyd_assets.aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.js").write_text("// loader", encoding="utf-8")
            (link_dir / "openwyd_assets.aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.data").write_bytes(b"full")
            (link_dir / "openwyd_assets.state.json").write_text(
                json.dumps({
                    "loader": "openwyd_assets.aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.js",
                    "data": "openwyd_assets.aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.data",
                }),
                encoding="utf-8",
            )
            loading_png = root / "loading.png"
            loading_png.write_bytes(b"\x89PNG\r\n\x1a\n")

            tiered_manifest = {
                "schema_version": 1,
                "total_files": 3,
                "tiers": {},
            }
            for idx, tname in enumerate(("tier0_boot", "tier1_armia", "tier2_ondemand")):
                h = f"{idx}" * 64
                loader_name = f"openwyd_{tname}.{h}.js"
                data_name = f"openwyd_{tname}.{h}.data"
                (link_dir / loader_name).write_text(f"// {tname}", encoding="utf-8")
                (link_dir / f"{loader_name}.br").write_bytes(b"br-js")
                (link_dir / data_name).write_bytes(f"data-{tname}".encode("utf-8"))
                (link_dir / f"{data_name}.br").write_bytes(b"br-data")
                tiered_manifest["tiers"][tname] = {
                    "name": tname,
                    "loader": loader_name,
                    "data": data_name,
                    "sha256": h,
                    "file_count": 1,
                    "raw_bytes": 10,
                    "brotli_bytes": 8,
                    "max_brotli_bytes": 1000,
                }
            (link_dir / "tiered_asset_manifest.json").write_text(
                json.dumps(tiered_manifest, indent=2), encoding="utf-8"
            )

            with mock.patch.object(
                sys,
                "argv",
                [
                    "prepare_pages_site.py",
                    "--link-dir",
                    str(link_dir),
                    "--out-dir",
                    str(out_dir),
                    "--loading-art",
                    str(loading_png),
                ],
            ):
                rc = prepare_pages_site.main()
            self.assertEqual(rc, 0)
            self.assertTrue((out_dir / "tiered_asset_manifest.json").is_file())
            for tname, tinfo in tiered_manifest["tiers"].items():
                self.assertTrue((out_dir / tinfo["loader"]).is_file(), f"missing {tname} loader")
                self.assertTrue((out_dir / f"{tinfo['loader']}.br").is_file(), f"missing {tname} loader.br")
                self.assertTrue((out_dir / tinfo["data"]).is_file(), f"missing {tname} data")
                self.assertTrue((out_dir / f"{tinfo['data']}.br").is_file(), f"missing {tname} data.br")


if __name__ == "__main__":
    unittest.main(verbosity=2)
