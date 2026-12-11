import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from compare_asset_formats import compare_asset_trees


class CompareAssetFormatsTest(unittest.TestCase):
    def test_detects_matching_and_target_only_extensions(self) -> None:
        with tempfile.TemporaryDirectory() as d1, tempfile.TemporaryDirectory() as d2:
            (Path(d1) / "a.wyt").write_bytes(b"WT10" + b"\x00" * 20)
            (Path(d2) / "a.wyt").write_bytes(b"WT10" + b"\x01" * 20)
            (Path(d2) / "b.new").write_bytes(b"NEWFMT01")

            report = compare_asset_trees(Path(d1), Path(d2))

            self.assertIn(".wyt", report["shared_extensions"])
            self.assertIn(".new", report["target_only_extensions"])
            self.assertEqual(report["baseline_only_extensions"], [])
            wyt = report["extension_samples"][".wyt"]
            self.assertTrue(wyt["magic_prefix_match"])
            self.assertEqual(wyt["classification"], "identical_format")
            self.assertAlmostEqual(wyt["avg_size_ratio"], 1.0)
            self.assertEqual(
                report["extension_samples"][".new"]["classification"],
                "new_in_target",
            )

    def test_detects_extended_and_diverged_formats(self) -> None:
        with tempfile.TemporaryDirectory() as d1, tempfile.TemporaryDirectory() as d2:
            # Same 4-byte magic prefix, significantly larger record/payload -> extended_format
            (Path(d1) / "item.bin").write_bytes(b"ZZZZ" + b"\x11" * 100)
            (Path(d2) / "item.bin").write_bytes(b"ZZZZ" + b"\x11" * 260)
            # Completely different magic prefix -> diverged_format
            (Path(d1) / "tex.wys").write_bytes(b"WS10" + b"\x00" * 32)
            (Path(d2) / "tex.wys").write_bytes(b"PK\x03\x04" + b"\x00" * 32)
            # Baseline-only file
            (Path(d1) / "old.vxd").write_bytes(b"LEGACY00")

            report = compare_asset_trees(Path(d1), Path(d2))

            self.assertIn(".vxd", report["baseline_only_extensions"])
            self.assertEqual(
                report["extension_samples"][".bin"]["classification"],
                "extended_format",
            )
            self.assertGreater(
                report["extension_samples"][".bin"]["avg_size_ratio"], 2.0
            )
            self.assertFalse(
                report["extension_samples"][".wys"]["magic_prefix_match"]
            )
            self.assertEqual(
                report["extension_samples"][".wys"]["classification"],
                "diverged_format",
            )

    def test_handles_empty_files_explicitly_without_crashing(self) -> None:
        with tempfile.TemporaryDirectory() as d1, tempfile.TemporaryDirectory() as d2:
            (Path(d1) / "zero.dat").write_bytes(b"")
            (Path(d2) / "zero.dat").write_bytes(b"")

            report = compare_asset_trees(Path(d1), Path(d2))

            self.assertIn("zero.dat", report["baseline_empty_files"])
            self.assertIn("zero.dat", report["target_empty_files"])
            self.assertIn(".dat", report["shared_extensions"])
            self.assertEqual(
                report["extension_samples"][".dat"]["baseline_magic_hex"], ""
            )

    def test_cli_writes_json_report(self) -> None:
        script = Path(__file__).resolve().parent / "compare_asset_formats.py"
        with tempfile.TemporaryDirectory() as d1, tempfile.TemporaryDirectory() as d2, tempfile.TemporaryDirectory() as out:
            (Path(d1) / "sub").mkdir()
            (Path(d2) / "sub").mkdir()
            (Path(d1) / "sub" / "hero.msh").write_bytes(b"\x00\x00\x00\x00" + b"\x24\x00\x00\x00" + b"\x16\x11\x00\x00" * 2)
            (Path(d2) / "sub" / "hero.msh").write_bytes(b"\x00\x00\x00\x00" + b"\x24\x00\x00\x00" + b"\x16\x11\x00\x00" * 2)
            out_json = Path(out) / "report.json"

            proc = subprocess.run(
                [
                    sys.executable,
                    str(script),
                    "--baseline-dir",
                    d1,
                    "--target-dir",
                    d2,
                    "--output-json",
                    str(out_json),
                ],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(proc.returncode, 0, msg=proc.stderr)
            self.assertTrue(out_json.is_file())
            data = json.loads(out_json.read_text(encoding="utf-8"))
            self.assertEqual(data["summary"]["baseline_file_count"], 1)
            self.assertEqual(data["summary"]["target_file_count"], 1)
            self.assertEqual(
                data["extension_samples"][".msh"]["classification"],
                "identical_format",
            )

    def test_incidental_single_prefix_overlap_does_not_mask_diverged_extension(self) -> None:
        with tempfile.TemporaryDirectory() as d1, tempfile.TemporaryDirectory() as d2:
            # Baseline: 4 files with WYD XOR 0x5A + 1 zero-padded table
            for i in range(4):
                (Path(d1) / f"b{i}.bin").write_bytes(b"ZZZZ" + b"\x5a" * 32)
            (Path(d1) / "zero.bin").write_bytes(b"\x00\x00\x00\x00" + b"\x00" * 32)

            # Target: 4 files with Unity/new magic + 1 incidental zero-padded file
            for i in range(4):
                (Path(d2) / f"t{i}.bin").write_bytes(b"Unit" + b"\x01" * 32)
            (Path(d2) / "zero.bin").write_bytes(b"\x00\x00\x00\x00" + b"\x00" * 32)

            report = compare_asset_trees(Path(d1), Path(d2))
            bin_info = report["extension_samples"][".bin"]

            self.assertFalse(bin_info["magic_prefix_match"])
            self.assertEqual(bin_info["classification"], "diverged_format")
            self.assertAlmostEqual(bin_info["magic_prefix_overlap_ratio"], 0.2)

    def test_tracks_shrunk_ratio_same_path_case_insensitive_and_case_collisions(self) -> None:
        with tempfile.TemporaryDirectory() as d1, tempfile.TemporaryDirectory() as d2:
            (Path(d1) / "Mesh").mkdir()
            (Path(d2) / "mesh").mkdir()
            (Path(d1) / "Mesh" / "Hero.msh").write_bytes(b"MSH1" + b"\x00" * 100)
            (Path(d2) / "mesh" / "hero.msh").write_bytes(b"MSH1" + b"\x00" * 40)
            # Case collision inside baseline
            (Path(d1) / "Mesh" / "hero.msh").write_bytes(b"MSH1" + b"\x00" * 100)

            report = compare_asset_trees(Path(d1), Path(d2))

            self.assertEqual(
                report["extension_samples"][".msh"]["classification"],
                "extended_format",
            )
            self.assertEqual(len(report["same_path_samples"]), 1)
            self.assertIn("mesh/hero.msh", report["baseline_case_collisions"])

    def test_cli_returns_clean_error_on_missing_directory(self) -> None:
        script = Path(__file__).resolve().parent / "compare_asset_formats.py"
        with tempfile.TemporaryDirectory() as out:
            out_json = Path(out) / "report.json"
            proc = subprocess.run(
                [
                    sys.executable,
                    str(script),
                    "--baseline-dir",
                    str(Path(out) / "does-not-exist"),
                    "--target-dir",
                    out,
                    "--output-json",
                    str(out_json),
                ],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(proc.returncode, 2)
            self.assertNotIn("Traceback", proc.stderr)
            self.assertIn("Error:", proc.stderr)


if __name__ == "__main__":
    unittest.main()
