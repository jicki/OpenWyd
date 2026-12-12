#!/usr/bin/env python3
"""Unit tests for the original 5th-class Warrior 3D asset generator and Tier 0 packaging."""

from __future__ import annotations

import hashlib
import json
import math
import struct
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS_DIR = Path(__file__).resolve().parent
REPO_ROOT = TOOLS_DIR.parents[2]
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

from build_warrior_assets import (  # noqa: E402
    MAX_HUMANOID_ANIMATED_BONE_ID,
    MAX_SKIN_PALETTE_SIZE,
    WARRIOR_ASSET_MANIFEST_NAME,
    build_warrior_assets,
)
from split_asset_tiers import classify_wasm_path  # noqa: E402


def _parse_msh(raw: bytes) -> dict[str, object]:
    if len(raw) < 32:
        raise AssertionError(f".msh too short: {len(raw)}")
    parent_id, mesh_id, fvf, v_size, face_inf, pal_cnt, v_cnt, i_cnt = struct.unpack_from(
        "<8I", raw, 0
    )
    offset = 32
    mats_bytes = pal_cnt * 64
    names_bytes = pal_cnt * 4
    verts_bytes = v_cnt * v_size
    idx_bytes = i_cnt * 2
    expected_len = 32 + mats_bytes + names_bytes + verts_bytes + idx_bytes
    if len(raw) != expected_len:
        raise AssertionError(
            f".msh byte length mismatch: actual={len(raw)} expected={expected_len}"
        )

    bone_matrices = [
        struct.unpack_from("<16f", raw, offset + i * 64) for i in range(pal_cnt)
    ]
    offset += mats_bytes
    bone_names = list(struct.unpack_from(f"<{pal_cnt}I", raw, offset)) if pal_cnt else []
    offset += names_bytes

    vertices = []
    for vi in range(v_cnt):
        vo = offset + vi * v_size
        px, py, pz = struct.unpack_from("<3f", raw, vo)
        if face_inf == 2:
            w0 = struct.unpack_from("<f", raw, vo + 12)[0]
            b0, b1, b2, b3 = struct.unpack_from("<4B", raw, vo + 16)
            nx, ny, nz = struct.unpack_from("<3f", raw, vo + 20)
            u, v = struct.unpack_from("<2f", raw, vo + 32)
            vertices.append(
                {
                    "pos": (px, py, pz),
                    "weights": (w0, 1.0 - w0),
                    "indices": (b0, b1, b2, b3),
                    "normal": (nx, ny, nz),
                    "uv": (u, v),
                }
            )
        else:
            raise AssertionError(f"unexpected face_influence={face_inf}")
    offset += verts_bytes
    indices = list(struct.unpack_from(f"<{i_cnt}H", raw, offset))
    return {
        "parent_id": parent_id,
        "mesh_id": mesh_id,
        "fvf": fvf,
        "v_size": v_size,
        "face_influence": face_inf,
        "palette_count": pal_cnt,
        "vertex_count": v_cnt,
        "index_count": i_cnt,
        "bone_matrices": bone_matrices,
        "bone_names": bone_names,
        "vertices": vertices,
        "indices": indices,
    }


def _parse_msa(raw: bytes) -> dict[str, object]:
    if len(raw) < 12:
        raise AssertionError(f".msa too short: {len(raw)}")
    fvf, stride, att_count = struct.unpack_from("<3I", raw, 0)
    offset = 12
    att_ranges = [
        struct.unpack_from("<5I", raw, offset + i * 20) for i in range(att_count)
    ]
    offset += att_count * 20
    tex_refs = [
        raw[offset + i * 11 : offset + (i + 1) * 11].split(b"\x00", 1)[0].decode("ascii")
        for i in range(att_count)
    ]
    offset += att_count * 11
    ib_size = struct.unpack_from("<I", raw, offset)[0]
    offset += 4
    indices = list(struct.unpack_from(f"<{ib_size // 2}H", raw, offset))
    offset += ib_size
    vb_size = struct.unpack_from("<I", raw, offset)[0]
    offset += 4
    if offset + vb_size != len(raw):
        raise AssertionError(
            f".msa byte length mismatch: actual={len(raw)} expected={offset + vb_size}"
        )
    v_cnt = vb_size // stride
    vertices = []
    for vi in range(v_cnt):
        vo = offset + vi * stride
        px, py, pz, nx, ny, nz, u, v = struct.unpack_from("<8f", raw, vo)
        vertices.append(((px, py, pz), (nx, ny, nz), (u, v)))
    return {
        "fvf": fvf,
        "stride": stride,
        "att_count": att_count,
        "att_ranges": att_ranges,
        "tex_refs": tex_refs,
        "indices": indices,
        "vertices": vertices,
    }


def _parse_wyt(raw: bytes) -> dict[str, object]:
    if raw[:4] != b"WT10":
        raise AssertionError(f".wyt missing WT10 magic: {raw[:4]!r}")
    tga = raw[4:]
    if len(tga) < 18:
        raise AssertionError(".wyt TGA header too short")
    id_len, cmap_type, img_type = struct.unpack_from("<BBB", tga, 0)
    width, height, bpp, desc = struct.unpack_from("<HHBB", tga, 12)
    if img_type != 2 or bpp != 32:
        raise AssertionError(f"unexpected TGA imageType={img_type} bpp={bpp}")
    pixel_bytes = tga[18 + id_len :]
    expected_pixels = width * height * 4
    if len(pixel_bytes) < expected_pixels:
        raise AssertionError(
            f".wyt pixel payload truncated: {len(pixel_bytes)} < {expected_pixels}"
        )
    return {
        "width": width,
        "height": height,
        "bpp": bpp,
        "desc": desc,
        "pixels": pixel_bytes[:expected_pixels],
    }


class TestBuildWarriorAssets(unittest.TestCase):
    def test_generates_valid_original_warrior_meshes_weapon_textures_and_manifest(self) -> None:
        with tempfile.TemporaryDirectory(prefix="openwyd-warrior-test-") as tmp:
            out_dir = Path(tmp) / "wydm-warrior"
            manifest = build_warrior_assets(repo_root=REPO_ROOT, output_dir=out_dir)

            manifest_path = out_dir / WARRIOR_ASSET_MANIFEST_NAME
            self.assertTrue(manifest_path.is_file())
            loaded_manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
            self.assertEqual(loaded_manifest["schema_version"], 1)
            self.assertEqual(loaded_manifest["class_id"], 45)
            self.assertEqual(loaded_manifest["skeleton_bone_count"], 47)
            self.assertFalse(loaded_manifest["uses_tk_placeholder"])

            expected_msh = {
                "wr010101.msh": 46,
                "wr010201.msh": 45,
                "wr010301.msh": 41,
                "wr010401.msh": 42,
                "wr010501.msh": 43,
                "wr010601.msh": 44,
            }
            for filename, expected_mesh_id in expected_msh.items():
                path = out_dir / filename
                self.assertTrue(path.is_file(), f"missing {filename}")
                parsed = _parse_msh(path.read_bytes())
                self.assertEqual(parsed["mesh_id"], expected_mesh_id)
                self.assertEqual(parsed["fvf"], 0x1118)
                self.assertEqual(parsed["v_size"], 40)
                self.assertEqual(parsed["face_influence"], 2)
                pal_cnt = int(parsed["palette_count"])
                self.assertGreater(pal_cnt, 0)
                self.assertLessEqual(pal_cnt, 10)
                self.assertLessEqual(pal_cnt, MAX_SKIN_PALETTE_SIZE)
                for bone_id in parsed["bone_names"]:
                    self.assertGreaterEqual(bone_id, 0)
                    self.assertLessEqual(bone_id, 36)
                    self.assertLessEqual(bone_id, MAX_HUMANOID_ANIMATED_BONE_ID)
                self.assertGreater(int(parsed["vertex_count"]), 100)
                self.assertEqual(int(parsed["index_count"]) % 3, 0)
                for idx in parsed["indices"]:
                    self.assertLess(idx, int(parsed["vertex_count"]))
                for vert in parsed["vertices"]:
                    w0, w1 = vert["weights"]
                    self.assertGreaterEqual(w0, 0.0)
                    self.assertLessEqual(w0, 1.0)
                    self.assertAlmostEqual(w0 + w1, 1.0, places=5)
                    b0, b1, _, _ = vert["indices"]
                    self.assertLess(b0, pal_cnt)
                    self.assertLess(b1, pal_cnt)
                    nx, ny, nz = vert["normal"]
                    nlen = math.sqrt(nx * nx + ny * ny + nz * nz)
                    self.assertAlmostEqual(nlen, 1.0, places=3)
                    u, v = vert["uv"]
                    self.assertTrue(0.0 <= u <= 1.0 and 0.0 <= v <= 1.0)
                for mat in parsed["bone_matrices"]:
                    for val in mat:
                        self.assertTrue(math.isfinite(val))

            # Validate greatsword .msa
            sword_path = out_dir / "wr01_greatsword.msa"
            self.assertTrue(sword_path.is_file())
            sword = _parse_msa(sword_path.read_bytes())
            self.assertEqual(sword["fvf"], 274)
            self.assertEqual(sword["stride"], 32)
            self.assertEqual(sword["att_count"], 1)
            self.assertEqual(sword["tex_refs"], ["wr01_blade"])
            self.assertGreater(len(sword["vertices"]), 260)
            self.assertEqual(len(sword["indices"]) % 3, 0)
            for idx in sword["indices"]:
                self.assertLess(idx, len(sword["vertices"]))

            # Verify high-detail armor geometry upgrade across cuirass/helm/gauntlets/greaves
            total_armor_tris = sum(
                int(entry["triangle_count"])
                for entry in manifest["assets"]
                if entry["kind"] == "skinned_mesh"
            )
            self.assertGreaterEqual(total_armor_tris, 3800)

            # Validate all 6 .wyt textures
            expected_wyt = (
                "wr01_face.wyt",
                "wr01_helm.wyt",
                "wr01_armor.wyt",
                "wr01_greaves.wyt",
                "wr01_blade.wyt",
                "wr01_slash_vfx.wyt",
            )
            for tex_name in expected_wyt:
                tex_path = out_dir / tex_name
                self.assertTrue(tex_path.is_file(), f"missing {tex_name}")
                tex = _parse_wyt(tex_path.read_bytes())
                self.assertGreaterEqual(int(tex["width"]), 256)
                self.assertGreaterEqual(int(tex["height"]), 256)
                pixels = bytes(tex["pixels"])
                # Must not be flat white or flat black
                unique_rgb = {
                    (pixels[i], pixels[i + 1], pixels[i + 2])
                    for i in range(0, len(pixels), 64)
                }
                self.assertGreater(len(unique_rgb), 12, f"texture too flat: {tex_name}")

            # Verify manifest SHA-256 digests match files on disk
            for entry in manifest["assets"]:
                asset_path = out_dir / entry["file"]
                self.assertTrue(asset_path.is_file())
                actual_sha = hashlib.sha256(asset_path.read_bytes()).hexdigest()
                self.assertEqual(actual_sha, entry["sha256"])

    def test_warrior_assets_are_classified_into_tier0_boot(self) -> None:
        for path in (
            "/wydm-warrior/wr010101.msh",
            "/wydm-warrior/wr010301.msh",
            "/wydm-warrior/wr01_greatsword.msa",
            "/wydm-warrior/wr01_armor.wyt",
            "/wydm-warrior/wr01_slash_vfx.wyt",
            "/wydm-warrior/manifest.json",
        ):
            self.assertEqual(classify_wasm_path(path), "tier0_boot", path)


if __name__ == "__main__":
    unittest.main()
