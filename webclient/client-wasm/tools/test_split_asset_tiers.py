#!/usr/bin/env python3
"""TDD tests for mobile tiered asset manifest splitting and budget verification."""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
if str(TOOLS) not in sys.path:
    sys.path.insert(0, str(TOOLS))

import split_asset_tiers as tiers


class SplitAssetTiersTests(unittest.TestCase):
    def test_required_boot_files_land_in_tier0_and_tiers_are_disjoint_partition(self) -> None:
        sample_entries = [
            {"wasm_path": "/AniSound4.txt", "raw_bytes": 4096},
            {"wasm_path": "/Mesh/BoneAni4.txt", "raw_bytes": 8192},
            {"wasm_path": "/Mesh/ValidIndex.bin", "raw_bytes": 4096},
            {"wasm_path": "/ItemList.bin", "raw_bytes": 910_000},
            {"wasm_path": "/SkillData.bin", "raw_bytes": 26_000},
            {"wasm_path": "/MountData.bin", "raw_bytes": 12_000},
            {"wasm_path": "/object.bin", "raw_bytes": 150_000},
            {"wasm_path": "/UI/SelServerScene2.bin", "raw_bytes": 48_000},
            {"wasm_path": "/Env/Field01.trn", "raw_bytes": 512_000},
            {"wasm_path": "/Env/Armia01.wys", "raw_bytes": 256_000},
            {"wasm_path": "/Mesh/ch010101.msh", "raw_bytes": 180_000},
            {"wasm_path": "/Sound/fx_sword.wav", "raw_bytes": 320_000},
            {"wasm_path": "/Env/KefraDungeon99.wys", "raw_bytes": 1_200_000},
        ]
        budget = {
            "brotli_ratio_estimate": 0.38,
            "tiers": {
                "tier0_boot": {"max_brotli_bytes": 45 * 1024 * 1024},
                "tier1_armia": {"max_brotli_bytes": 65 * 1024 * 1024},
                "tier2_ondemand": {"max_brotli_bytes": 400 * 1024 * 1024},
            },
        }

        result = tiers.split_manifest_into_tiers(sample_entries, budget)
        t0 = {e["wasm_path"] for e in result["tiers"]["tier0_boot"]["entries"]}
        t1 = {e["wasm_path"] for e in result["tiers"]["tier1_armia"]["entries"]}
        t2 = {e["wasm_path"] for e in result["tiers"]["tier2_ondemand"]["entries"]}

        for required in (
            "/AniSound4.txt",
            "/Mesh/BoneAni4.txt",
            "/Mesh/ValidIndex.bin",
            "/ItemList.bin",
            "/SkillData.bin",
            "/MountData.bin",
            "/object.bin",
            "/UI/SelServerScene2.bin",
        ):
            self.assertIn(required, t0, f"required boot asset missing from tier0: {required}")

        # Strictly disjoint partition covering 100% of input entries.
        self.assertTrue(t0.isdisjoint(t1))
        self.assertTrue(t0.isdisjoint(t2))
        self.assertTrue(t1.isdisjoint(t2))
        self.assertEqual(t0 | t1 | t2, {e["wasm_path"] for e in sample_entries})
        self.assertEqual(result["budget_exceeded"], [])
        self.assertTrue(result["ok"])

    def test_budget_exceeded_flag_triggers_when_tier_exceeds_limit(self) -> None:
        sample_entries = [
            {"wasm_path": "/AniSound4.txt", "raw_bytes": 4096},
            {"wasm_path": "/object.bin", "raw_bytes": 100 * 1024 * 1024},
            {"wasm_path": "/ItemList.bin", "raw_bytes": 4096},
            {"wasm_path": "/SkillData.bin", "raw_bytes": 4096},
            {"wasm_path": "/UI/SelServerScene2.bin", "raw_bytes": 4096},
        ]
        tight_budget = {
            "brotli_ratio_estimate": 0.5,
            "tiers": {
                "tier0_boot": {"max_brotli_bytes": 10 * 1024 * 1024},
                "tier1_armia": {"max_brotli_bytes": 65 * 1024 * 1024},
                "tier2_ondemand": {"max_brotli_bytes": 400 * 1024 * 1024},
            },
        }
        result = tiers.split_manifest_into_tiers(sample_entries, tight_budget)
        self.assertIn("tier0_boot", result["budget_exceeded"])
        self.assertFalse(result["ok"])


if __name__ == "__main__":
    unittest.main(verbosity=2)
