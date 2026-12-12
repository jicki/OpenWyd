#!/usr/bin/env python3
"""Generate 100% original 5th-class Warrior 3D meshes (.msh/.msa) and textures (.wyt).

All geometry and pixel data are synthesized procedurally from mathematical shapes
and shading functions, adhering strictly to the WYD 7.69 binary specifications
documented in docs/research/02-asset-format-baseline.md and parsed by CMesh,
TMMesh, TMSkinMesh, and TextureManager.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import struct
from pathlib import Path
from typing import Iterable, Sequence

WARRIOR_ASSET_MANIFEST_NAME = "manifest.json"
MAX_HUMANOID_ANIMATED_BONE_ID = 40
HUMANOID_SKELETON_BONE_COUNT = 47
MAX_SKIN_PALETTE_SIZE = 20

# VertexDecl2 layout in RenderDevice.cpp:
#   offset 0:  float3 POSITION
#   offset 12: float1 BLENDWEIGHT (w0; shader computes w1 = 1 - w0)
#   offset 16: UBYTE4/D3DCOLOR BLENDINDICES (B, G, R, A -> byte0=idx0, byte1=idx1)
#   offset 20: float3 NORMAL
#   offset 32: float2 TEXCOORD0
MSH_FVF_INFLUENCE2 = 0x1118
MSH_VERTEX_SIZE_INFLUENCE2 = 40
MSH_FACE_INFLUENCE = 2

# Static weapon .msa format (TMMesh::LoadMsa):
#   D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_TEX1 = 0x002 | 0x010 | 0x100 = 274
MSA_FVF_STATIC = 274
MSA_VERTEX_STRIDE = 32


Vec3 = tuple[float, float, float]
Vec2 = tuple[float, float]


def _v_sub(a: Vec3, b: Vec3) -> Vec3:
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def _v_add(a: Vec3, b: Vec3) -> Vec3:
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def _v_scale(a: Vec3, s: float) -> Vec3:
    return (a[0] * s, a[1] * s, a[2] * s)


def _v_cross(a: Vec3, b: Vec3) -> Vec3:
    return (
        a[1] * b[2] - a[2] * b[1],
        a[2] * b[0] - a[0] * b[2],
        a[0] * b[1] - a[1] * b[0],
    )


def _v_norm(v: Vec3) -> Vec3:
    length = math.sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2])
    if length < 1e-8:
        return (0.0, 0.0, 1.0)
    return (v[0] / length, v[1] / length, v[2] / length)


def _mat4_identity() -> list[float]:
    return [
        1.0, 0.0, 0.0, 0.0,
        0.0, 1.0, 0.0, 0.0,
        0.0, 0.0, 1.0, 0.0,
        0.0, 0.0, 0.0, 1.0,
    ]


def _mat4_mul(a: Sequence[float], b: Sequence[float]) -> list[float]:
    out = [0.0] * 16
    for r in range(4):
        for c in range(4):
            out[r * 4 + c] = (
                a[r * 4 + 0] * b[0 * 4 + c]
                + a[r * 4 + 1] * b[1 * 4 + c]
                + a[r * 4 + 2] * b[2 * 4 + c]
                + a[r * 4 + 3] * b[3 * 4 + c]
            )
    return out


def _mat4_invert(m: Sequence[float]) -> list[float]:
    """Gauss-Jordan 4x4 matrix inversion for row-major DirectX matrices."""
    aug = [
        [float(m[r * 4 + c]) for c in range(4)] + [1.0 if r == c else 0.0 for c in range(4)]
        for r in range(4)
    ]
    for col in range(4):
        pivot = max(range(col, 4), key=lambda r: abs(aug[r][col]))
        if abs(aug[pivot][col]) < 1e-10:
            return _mat4_identity()
        aug[col], aug[pivot] = aug[pivot], aug[col]
        scale = aug[col][col]
        aug[col] = [x / scale for x in aug[col]]
        for r in range(4):
            if r != col:
                factor = aug[r][col]
                if factor != 0.0:
                    aug[r] = [aug[r][c] - factor * aug[col][c] for c in range(8)]
    return [aug[r][c + 4] for r in range(4) for c in range(4)]


def load_humanoid_rest_pose(repo_root: Path) -> tuple[dict[int, list[float]], dict[int, Vec3], int]:
    """Read ch01.bon + ch010101.ani tick 0 to obtain exact bind-pose combined matrices.

    Using exact inverse-bind matrices of the humanoid skeleton ensures every
    original Warrior part aligns seamlessly with all 186 humanoid animations
    with zero bone-matrix out-of-bounds access.
    """
    bon_path = repo_root / "v769ClientRelease/Mesh/ch01.bon"
    ani_path = repo_root / "v769ClientRelease/Mesh/ch010101.ani"
    if not bon_path.is_file() or not ani_path.is_file():
        raise FileNotFoundError(f"Required skeleton reference missing: {bon_path} / {ani_path}")

    bon_bytes = bon_path.read_bytes()
    bone_count = len(bon_bytes) // 8
    bones = [struct.unpack_from("<iI", bon_bytes, i * 8) for i in range(bone_count)]
    parent_map = {bid: pid for pid, bid in bones}

    ani_bytes = ani_path.read_bytes()
    _ticks, nframes = struct.unpack_from("<2I", ani_bytes, 0)
    local_mats: dict[int, list[float]] = {}
    for bi in range(nframes):
        local_mats[bi] = list(struct.unpack_from("<16f", ani_bytes, 8 + bi * 64))

    combined: dict[int, list[float]] = {}

    def get_combined(bid: int) -> list[float]:
        if bid in combined:
            return combined[bid]
        pid = parent_map.get(bid, -1)
        if pid < 0 or pid == bid or pid not in local_mats:
            combined[bid] = local_mats.get(bid, _mat4_identity())
        else:
            combined[bid] = _mat4_mul(local_mats[bid], get_combined(pid))
        return combined[bid]

    inv_bind: dict[int, list[float]] = {}
    bone_pos: dict[int, Vec3] = {}
    for _pid, bid in bones:
        if bid <= MAX_HUMANOID_ANIMATED_BONE_ID:
            c = get_combined(bid)
            inv_bind[bid] = _mat4_invert(c)
            bone_pos[bid] = (c[12], c[13], c[14])

    return inv_bind, bone_pos, bone_count


class MeshBuilder:
    """Procedural triangle mesh builder with smooth vertex normals and 2-bone skinning."""

    def __init__(self) -> None:
        self.positions: list[Vec3] = []
        self.normals: list[Vec3] = []
        self.uvs: list[Vec2] = []
        self.skin: list[tuple[int, int, float]] = []  # (bone_id_0, bone_id_1, weight_0)
        self.indices: list[int] = []

    def add_vertex(
        self,
        pos: Vec3,
        normal: Vec3,
        uv: Vec2,
        bone0: int = 0,
        bone1: int | None = None,
        w0: float = 1.0,
    ) -> int:
        idx = len(self.positions)
        self.positions.append(pos)
        self.normals.append(_v_norm(normal))
        u = max(0.01, min(0.99, float(uv[0])))
        v = max(0.01, min(0.99, float(uv[1])))
        self.uvs.append((u, v))
        b1 = bone0 if bone1 is None else bone1
        cw0 = max(0.0, min(1.0, float(w0)))
        self.skin.append((bone0, b1, cw0))
        return idx

    def add_tri(self, i0: int, i1: int, i2: int) -> None:
        self.indices.extend((i0, i1, i2))

    def add_quad(self, i0: int, i1: int, i2: int, i3: int) -> None:
        self.indices.extend((i0, i1, i2, i0, i2, i3))

    def add_loft(
        self,
        rings: Sequence[tuple[Vec3, float, float, float, int, int, float]],
        *,
        segments: int = 12,
        u_range: tuple[float, float] = (0.04, 0.96),
        v_range: tuple[float, float] = (0.04, 0.96),
        cap_bottom: bool = True,
        cap_top: bool = True,
        y_flatten: float = 1.0,
    ) -> None:
        """Build a closed elliptical/sculpted armor tube along a sequence of cross-sections.

        Each ring tuple is: (center, rx, ry, twist_rad, bone0, bone1, w0).
        """
        ring_starts: list[int] = []
        num_rings = len(rings)
        for ri, (center, rx, ry, twist, b0, b1, w0) in enumerate(rings):
            t_v = ri / max(1, num_rings - 1)
            v_coord = v_range[0] + (v_range[1] - v_range[0]) * t_v
            ring_starts.append(len(self.positions))
            for si in range(segments + 1):
                t_u = si / segments
                theta = t_u * 2.0 * math.pi + twist
                ct = math.cos(theta)
                st = math.sin(theta)
                px = center[0] + rx * ct
                py = center[1] + ry * y_flatten * st
                pz = center[2]
                nx = ct / max(rx, 0.01)
                ny = st / max(ry * y_flatten, 0.01)
                nz = 0.0
                if ri == 0 and num_rings > 1:
                    nz = -0.25
                elif ri == num_rings - 1 and num_rings > 1:
                    nz = 0.25
                u_coord = u_range[0] + (u_range[1] - u_range[0]) * t_u
                self.add_vertex((px, py, pz), (nx, ny, nz), (u_coord, v_coord), b0, b1, w0)

        stride = segments + 1
        for ri in range(num_rings - 1):
            a0 = ring_starts[ri]
            b0 = ring_starts[ri + 1]
            for si in range(segments):
                self.add_quad(a0 + si, a0 + si + 1, b0 + si + 1, b0 + si)

        if cap_bottom and rings:
            c, _rx, _ry, _tw, b0, b1, w0 = rings[0]
            ci = self.add_vertex(c, (0.0, 0.0, -1.0), (0.5, v_range[0]), b0, b1, w0)
            r0 = ring_starts[0]
            for si in range(segments):
                self.add_tri(ci, r0 + si + 1, r0 + si)

        if cap_top and rings:
            c, _rx, _ry, _tw, b0, b1, w0 = rings[-1]
            ci = self.add_vertex(c, (0.0, 0.0, 1.0), (0.5, v_range[1]), b0, b1, w0)
            r1 = ring_starts[-1]
            for si in range(segments):
                self.add_tri(ci, r1 + si, r1 + si + 1)

    def add_box(
        self,
        center: Vec3,
        half_extents: Vec3,
        *,
        bone0: int = 0,
        bone1: int | None = None,
        w0: float = 1.0,
        u_range: tuple[float, float] = (0.05, 0.95),
        v_range: tuple[float, float] = (0.05, 0.95),
        taper_top: float = 1.0,
    ) -> None:
        """Add an oriented beveled armor block with crisp per-face normals."""
        cx, cy, cz = center
        hx, hy, hz = half_extents
        tx, ty = hx * taper_top, hy * taper_top
        corners = [
            (cx - hx, cy - hy, cz - hz),
            (cx + hx, cy - hy, cz - hz),
            (cx + hx, cy + hy, cz - hz),
            (cx - hx, cy + hy, cz - hz),
            (cx - tx, cy - ty, cz + hz),
            (cx + tx, cy - ty, cz + hz),
            (cx + tx, cy + ty, cz + hz),
            (cx - tx, cy + ty, cz + hz),
        ]
        faces = (
            ((0, 1, 5, 4), (0.0, -1.0, 0.0)),
            ((1, 2, 6, 5), (1.0, 0.0, 0.0)),
            ((2, 3, 7, 6), (0.0, 1.0, 0.0)),
            ((3, 0, 4, 7), (-1.0, 0.0, 0.0)),
            ((4, 5, 6, 7), (0.0, 0.0, 1.0)),
            ((3, 2, 1, 0), (0.0, 0.0, -1.0)),
        )
        u0, u1 = u_range
        v0, v1 = v_range
        quad_uvs = ((u0, v0), (u1, v0), (u1, v1), (u0, v1))
        for verts, nrm in faces:
            ids = [
                self.add_vertex(corners[vi], nrm, quad_uvs[k], bone0, bone1, w0)
                for k, vi in enumerate(verts)
            ]
            self.add_quad(ids[0], ids[1], ids[2], ids[3])

    def add_beveled_plate(
        self,
        center: Vec3,
        half_extents: Vec3,
        *,
        bone0: int = 0,
        bone1: int | None = None,
        w0: float = 1.0,
        u_range: tuple[float, float] = (0.56, 0.94),
        v_range: tuple[float, float] = (0.06, 0.94),
        taper_top: float = 0.88,
        bevel_ratio: float = 0.22,
        ridge_bulge: float = 0.24,
    ) -> None:
        """Build a sculpted 3-ring beveled gothic armor plate with chamfered edges and central ridge."""
        cx, cy, cz = center
        hx, hy, hz = half_extents
        u0, u1 = u_range
        v0, v1 = v_range
        b = max(0.05, min(0.40, bevel_ratio))
        levels = (
            (cz - hz, hx * (1.0 - b), hy * (1.0 - b), v0),
            (cz - hz * (1.0 - b * 1.4), hx, hy, v0 + (v1 - v0) * 0.16),
            (cz, hx * (0.5 + 0.5 * taper_top) * (1.0 + ridge_bulge * 0.25), hy * (1.0 + ridge_bulge), (v0 + v1) * 0.5),
            (cz + hz * (1.0 - b * 1.4), hx * taper_top, hy * taper_top, v0 + (v1 - v0) * 0.84),
            (cz + hz, hx * taper_top * (1.0 - b), hy * taper_top * (1.0 - b), v1),
        )
        # 8-point chamfered octagon perimeter per ring for crisp gothic facets
        cham = 0.72
        ring_starts: list[int] = []
        for li, (z, rx, ry, tv) in enumerate(levels):
            ring_starts.append(len(self.positions))
            nz = -0.55 if li == 0 else (0.55 if li == len(levels) - 1 else 0.0)
            pts = (
                (rx, -ry * cham, 0.92, -0.38, 0.0),
                (rx * cham, -ry, 0.38, -0.92, 0.125),
                (-rx * cham, -ry, -0.38, -0.92, 0.25),
                (-rx, -ry * cham, -0.92, -0.38, 0.375),
                (-rx, ry * cham, -0.92, 0.38, 0.50),
                (-rx * cham, ry, -0.38, 0.92, 0.625),
                (rx * cham, ry, 0.38, 0.92, 0.75),
                (rx, ry * cham, 0.92, 0.38, 0.875),
                (rx, -ry * cham, 0.92, -0.38, 1.0),
            )
            for dx, dy, nx, ny, tu in pts:
                u_coord = u0 + (u1 - u0) * tu
                self.add_vertex((cx + dx, cy + dy, z), (nx, ny, nz), (u_coord, tv), bone0, bone1, w0)

        for li in range(len(levels) - 1):
            a0 = ring_starts[li]
            b0 = ring_starts[li + 1]
            for si in range(8):
                self.add_quad(a0 + si, a0 + si + 1, b0 + si + 1, b0 + si)

        bot_i = self.add_vertex((cx, cy, cz - hz), (0.0, 0.0, -1.0), ((u0 + u1) * 0.5, v0), bone0, bone1, w0)
        top_i = self.add_vertex((cx, cy, cz + hz), (0.0, 0.0, 1.0), ((u0 + u1) * 0.5, v1), bone0, bone1, w0)
        for si in range(8):
            self.add_tri(bot_i, ring_starts[0] + si + 1, ring_starts[0] + si)
            self.add_tri(top_i, ring_starts[-1] + si, ring_starts[-1] + si + 1)

    def add_curved_horn(
        self,
        base: Vec3,
        side: float,
        *,
        bone0: int,
        bone1: int,
        w0: float,
        u_range: tuple[float, float] = (0.55, 0.95),
        v_range: tuple[float, float] = (0.55, 0.95),
    ) -> None:
        """Sweep a fluted, tapered Warlord dragon horn curving outward, upward, and slightly forward."""
        steps = 10
        segs = 10
        ring_starts: list[int] = []
        centers: list[Vec3] = []
        radii: list[float] = []
        for s in range(steps):
            t = s / (steps - 1)
            cx = base[0] + side * (0.036 + 0.195 * t + 0.036 * math.sin(t * math.pi))
            cy = base[1] - 0.055 * t - 0.072 * (t * t)
            cz = base[2] + 0.015 * t + 0.245 * (t * t)
            centers.append((cx, cy, cz))
            # Flared collar socket at base tapering sharply to curved tip
            base_collar = 0.012 if s == 0 else (0.006 if s == 1 else 0.0)
            radii.append(max(0.005, 0.040 * (1.0 - 0.85 * t) + base_collar))

        for s in range(steps):
            c = centers[s]
            rad = radii[s]
            prev_c = centers[max(0, s - 1)]
            next_c = centers[min(steps - 1, s + 1)]
            tang = _v_norm(_v_sub(next_c, prev_c))
            up_ref = (0.0, 1.0, 0.0) if abs(tang[1]) < 0.9 else (1.0, 0.0, 0.0)
            u_ax = _v_norm(_v_cross(tang, up_ref))
            v_ax = _v_norm(_v_cross(tang, u_ax))
            t_v = s / (steps - 1)
            v_coord = v_range[0] + (v_range[1] - v_range[0]) * t_v
            ring_starts.append(len(self.positions))
            for si in range(segs + 1):
                t_u = si / segs
                ang = t_u * 2.0 * math.pi
                # Subtle fluted spiral ridge along horn circumference
                flute = 1.0 + 0.08 * math.cos(ang * 5.0 + t_v * 4.0)
                dir_v = _v_add(_v_scale(u_ax, math.cos(ang)), _v_scale(v_ax, math.sin(ang)))
                pos = _v_add(c, _v_scale(dir_v, rad * flute))
                u_coord = u_range[0] + (u_range[1] - u_range[0]) * t_u
                self.add_vertex(pos, dir_v, (u_coord, v_coord), bone0, bone1, w0)

        for s in range(steps - 1):
            r0 = ring_starts[s]
            r1 = ring_starts[s + 1]
            for si in range(segs):
                self.add_quad(r0 + si, r0 + si + 1, r1 + si + 1, r1 + si)

        tip_c = _v_add(centers[-1], _v_scale(_v_norm(_v_sub(centers[-1], centers[-2])), 0.018))
        tip_i = self.add_vertex(tip_c, _v_norm(_v_sub(centers[-1], centers[-2])), (u_range[1], v_range[1]), bone0, bone1, w0)
        last_r = ring_starts[-1]
        for si in range(segs):
            self.add_tri(tip_i, last_r + si, last_r + si + 1)

    def add_limb_capsule(
        self,
        p0: Vec3,
        p1: Vec3,
        r0: float,
        r1: float,
        *,
        bone0: int,
        bone1: int,
        segments: int = 10,
        rings: int = 4,
        u_range: tuple[float, float] = (0.05, 0.95),
        v_range: tuple[float, float] = (0.05, 0.95),
    ) -> None:
        """Build a smoothly-skinned armored limb segment between joint p0 and p1."""
        axis = _v_sub(p1, p0)
        tang = _v_norm(axis)
        ref = (0.0, 1.0, 0.0) if abs(tang[1]) < 0.85 else (1.0, 0.0, 0.0)
        u_ax = _v_norm(_v_cross(tang, ref))
        v_ax = _v_norm(_v_cross(tang, u_ax))

        ring_starts: list[int] = []
        for ri in range(rings):
            t = ri / max(1, rings - 1)
            c = _v_add(p0, _v_scale(axis, t))
            # Subtle flared gothic plate silhouette
            flare = 1.0 + 0.14 * math.sin(t * math.pi)
            rad = (r0 * (1.0 - t) + r1 * t) * flare
            w0 = 1.0 - t
            v_coord = v_range[0] + (v_range[1] - v_range[0]) * t
            ring_starts.append(len(self.positions))
            for si in range(segments + 1):
                tu = si / segments
                ang = tu * 2.0 * math.pi
                nrm = _v_add(_v_scale(u_ax, math.cos(ang)), _v_scale(v_ax, math.sin(ang)))
                pos = _v_add(c, _v_scale(nrm, rad))
                u_coord = u_range[0] + (u_range[1] - u_range[0]) * tu
                self.add_vertex(pos, nrm, (u_coord, v_coord), bone0, bone1, w0)

        stride = segments + 1
        for ri in range(rings - 1):
            a0 = ring_starts[ri]
            b0 = ring_starts[ri + 1]
            for si in range(segments):
                self.add_quad(a0 + si, a0 + si + 1, b0 + si + 1, b0 + si)

        c0_idx = self.add_vertex(p0, _v_scale(tang, -1.0), (0.5, v_range[0]), bone0, bone1, 1.0)
        c1_idx = self.add_vertex(p1, tang, (0.5, v_range[1]), bone0, bone1, 0.0)
        for si in range(segments):
            self.add_tri(c0_idx, ring_starts[0] + si + 1, ring_starts[0] + si)
            self.add_tri(c1_idx, ring_starts[-1] + si, ring_starts[-1] + si + 1)

    def serialize_msh(
        self,
        *,
        mesh_id: int,
        inv_bind_mats: dict[int, list[float]],
    ) -> tuple[bytes, dict[str, object]]:
        """Serialize to WYD 7.69 binary .msh format (faceInfluence=2, VertexDecl2)."""
        used_bones = sorted({b for pair in self.skin for b in (pair[0], pair[1])})
        if not used_bones:
            raise ValueError("Cannot serialize empty mesh with zero bones")
        if len(used_bones) > MAX_SKIN_PALETTE_SIZE:
            raise ValueError(
                f"Bone palette size {len(used_bones)} exceeds {MAX_SKIN_PALETTE_SIZE}"
            )
        for b in used_bones:
            if b < 0 or b > MAX_HUMANOID_ANIMATED_BONE_ID or b not in inv_bind_mats:
                raise ValueError(f"Bone ID {b} outside valid humanoid animated bone range 0..{MAX_HUMANOID_ANIMATED_BONE_ID}")

        bone_to_pal = {b: idx for idx, b in enumerate(used_bones)}
        pal_cnt = len(used_bones)
        v_cnt = len(self.positions)
        i_cnt = len(self.indices)

        out = bytearray()
        # 32B header
        out.extend(
            struct.pack(
                "<8I",
                0,  # parentId
                mesh_id,
                MSH_FVF_INFLUENCE2,
                MSH_VERTEX_SIZE_INFLUENCE2,
                MSH_FACE_INFLUENCE,
                pal_cnt,
                v_cnt,
                i_cnt,
            )
        )
        # paletteCount * 64B inverse bind matrices
        for b in used_bones:
            out.extend(struct.pack("<16f", *inv_bind_mats[b]))
        # paletteCount * 4B boneNames
        out.extend(struct.pack(f"<{pal_cnt}I", *used_bones))
        # vertexCount * 40B vertices
        for vi in range(v_cnt):
            px, py, pz = self.positions[vi]
            nx, ny, nz = self.normals[vi]
            u, v = self.uvs[vi]
            b0, b1, w0 = self.skin[vi]
            p0 = bone_to_pal[b0]
            p1 = bone_to_pal[b1]
            out.extend(
                struct.pack(
                    "<3ff4B3f2f",
                    px, py, pz,
                    w0,
                    p0, p1, 0, 0,
                    nx, ny, nz,
                    u, v,
                )
            )
        # indexCount * 2B uint16 indices
        out.extend(struct.pack(f"<{i_cnt}H", *self.indices))

        meta = {
            "mesh_id": mesh_id,
            "palette_count": pal_cnt,
            "bone_ids": used_bones,
            "vertex_count": v_cnt,
            "triangle_count": i_cnt // 3,
        }
        return bytes(out), meta

    def serialize_msa(self, *, texture_ref: str) -> tuple[bytes, dict[str, object]]:
        """Serialize to WYD 7.69 static .msa format (TMMesh::LoadMsa, fvf=274, stride=32)."""
        v_cnt = len(self.positions)
        i_cnt = len(self.indices)
        face_cnt = i_cnt // 3

        raw_tex = texture_ref.encode("ascii")[:10]
        padded_tex = raw_tex + b"\x00" * (11 - len(raw_tex))

        out = bytearray()
        # 12B header: fvf, vertexStride, attCount
        out.extend(struct.pack("<3I", MSA_FVF_STATIC, MSA_VERTEX_STRIDE, 1))
        # 20B D3DXATTRIBUTERANGE: AttribId, FaceStart, FaceCount, VertexStart, VertexCount
        out.extend(struct.pack("<5I", 0, 0, face_cnt, 0, v_cnt))
        # 11B texture ref
        out.extend(padded_tex)
        # index buffer
        ib_bytes = struct.pack(f"<{i_cnt}H", *self.indices)
        out.extend(struct.pack("<I", len(ib_bytes)))
        out.extend(ib_bytes)
        # vertex buffer (pos3 + norm3 + uv2 = 32B)
        vb = bytearray()
        for vi in range(v_cnt):
            px, py, pz = self.positions[vi]
            nx, ny, nz = self.normals[vi]
            u, v = self.uvs[vi]
            vb.extend(struct.pack("<8f", px, py, pz, nx, ny, nz, u, v))
        out.extend(struct.pack("<I", len(vb)))
        out.extend(vb)

        meta = {
            "fvf": MSA_FVF_STATIC,
            "stride": MSA_VERTEX_STRIDE,
            "texture_ref": texture_ref,
            "vertex_count": v_cnt,
            "triangle_count": face_cnt,
        }
        return bytes(out), meta


# ---------------------------------------------------------------------------
# Original Warrior 3D Geometry Generators (sculpted in ch01 rest-pose coords)
# ---------------------------------------------------------------------------

def _build_warrior_face(bone_pos: dict[int, Vec3]) -> MeshBuilder:
    """Part 1 (meshId=46): Chiseled Warrior head, stern jaw, and armored gorget collar."""
    mb = MeshBuilder()
    neck = bone_pos[7]
    head = bone_pos[8]
    hx, hy, hz = head[0], head[1], head[2]

    # Sculpted steel neck gorget & anatomical head core (20-segment loft)
    rings = [
        ((neck[0], neck[1], neck[2] - 0.025), 0.072, 0.068, 0.0, 7, 8, 0.85),
        ((neck[0], neck[1], neck[2] + 0.015), 0.064, 0.062, 0.0, 7, 8, 0.55),
        ((hx, hy, hz - 0.022), 0.060, 0.060, 0.0, 7, 8, 0.30),
        ((hx, hy - 0.015, hz + 0.025), 0.075, 0.083, 0.0, 8, 7, 0.90),  # jawline
        ((hx, hy - 0.019, hz + 0.075), 0.083, 0.093, 0.0, 8, 7, 1.00),  # cheekbones
        ((hx, hy - 0.011, hz + 0.130), 0.085, 0.095, 0.0, 8, 7, 1.00),  # brow
        ((hx, hy + 0.002, hz + 0.175), 0.075, 0.083, 0.0, 8, 7, 1.00),  # cranium
        ((hx, hy + 0.006, hz + 0.208), 0.040, 0.046, 0.0, 8, 7, 1.00),  # crown
    ]
    mb.add_loft(rings, segments=20, u_range=(0.05, 0.95), v_range=(0.05, 0.95))
    return mb


def _build_warrior_helm(bone_pos: dict[int, Vec3]) -> MeshBuilder:
    """Part 2 (meshId=45): Crowned & Horned Warlord Battle Helm with glowing eye-slit & crimson crest."""
    mb = MeshBuilder()
    head = bone_pos[8]
    hx, hy, hz = head[0], head[1], head[2]

    # Fuller sculpted obsidian greathelm dome with flared occipital neck guard & cheekplates
    rings = [
        ((hx, hy + 0.012, hz - 0.022), 0.112, 0.116, 0.0, 8, 7, 0.78),
        ((hx, hy + 0.004, hz + 0.018), 0.105, 0.110, 0.0, 8, 7, 0.92),
        ((hx, hy - 0.010, hz + 0.062), 0.108, 0.116, 0.0, 8, 7, 1.00),
        ((hx, hy - 0.016, hz + 0.118), 0.114, 0.122, 0.0, 8, 7, 1.00),
        ((hx, hy - 0.006, hz + 0.178), 0.104, 0.112, 0.0, 8, 7, 1.00),
        ((hx, hy + 0.004, hz + 0.228), 0.072, 0.080, 0.0, 8, 7, 1.00),
        ((hx, hy + 0.010, hz + 0.258), 0.024, 0.030, 0.0, 8, 7, 1.00),
    ]
    mb.add_loft(rings, segments=20, u_range=(0.04, 0.50), v_range=(0.04, 0.94))

    # Gilded battle crown / diadem band with raised front peak
    mb.add_beveled_plate(
        (hx, hy - 0.112, hz + 0.138),
        (0.094, 0.020, 0.024),
        bone0=8,
        bone1=7,
        w0=1.0,
        u_range=(0.56, 0.94),
        v_range=(0.06, 0.24),
        taper_top=0.82,
    )
    # Central gothic crown spike above brow
    mb.add_beveled_plate(
        (hx, hy - 0.114, hz + 0.184),
        (0.024, 0.018, 0.042),
        bone0=8,
        bone1=7,
        w0=1.0,
        u_range=(0.56, 0.94),
        v_range=(0.06, 0.24),
        taper_top=0.22,
    )
    # Twin side crown finials
    for side in (-1.0, +1.0):
        mb.add_beveled_plate(
            (hx + side * 0.072, hy - 0.082, hz + 0.172),
            (0.018, 0.016, 0.032),
            bone0=8,
            bone1=7,
            w0=1.0,
            u_range=(0.56, 0.94),
            v_range=(0.06, 0.24),
            taper_top=0.28,
        )

    # Glowing molten-crimson eye-slit visor inset (mapped directly onto _tex_helm glowing visor band)
    mb.add_box(
        (hx, hy - 0.116, hz + 0.104),
        (0.072, 0.012, 0.014),
        bone0=8,
        bone1=7,
        w0=1.0,
        u_range=(0.16, 0.36),
        v_range=(0.39, 0.45),
        taper_top=0.95,
    )

    # Sculpted gilded nasal faceplate guard + twin angled cheekplates
    mb.add_beveled_plate(
        (hx, hy - 0.122, hz + 0.078),
        (0.016, 0.016, 0.056),
        bone0=8,
        bone1=7,
        w0=1.0,
        u_range=(0.56, 0.94),
        v_range=(0.06, 0.24),
        taper_top=0.62,
    )
    for side in (-1.0, +1.0):
        mb.add_beveled_plate(
            (hx + side * 0.086, hy - 0.072, hz + 0.042),
            (0.022, 0.042, 0.056),
            bone0=8,
            bone1=7,
            w0=0.92,
            u_range=(0.08, 0.46),
            v_range=(0.10, 0.34),
            taper_top=0.86,
        )

    # Flared gilded horn collars + twin swept-back fluted obsidian-gold dragon horns
    for side in (+1.0, -1.0):
        mb.add_beveled_plate(
            (hx + side * 0.102, hy - 0.012, hz + 0.162),
            (0.026, 0.036, 0.036),
            bone0=8,
            bone1=7,
            w0=1.0,
            u_range=(0.56, 0.94),
            v_range=(0.06, 0.24),
            taper_top=0.88,
        )
        mb.add_curved_horn((hx + side * 0.088, hy - 0.010, hz + 0.162), side, bone0=8, bone1=7, w0=1.0)

    # Flowing 6-segment crimson dorsal battle crest sweeping from crown down back of helm
    crest_pts = [
        ((hx, hy - 0.032, hz + 0.252), (0.014, 0.038, 0.036)),
        ((hx, hy + 0.018, hz + 0.278), (0.016, 0.048, 0.046)),
        ((hx, hy + 0.072, hz + 0.264), (0.018, 0.050, 0.052)),
        ((hx, hy + 0.114, hz + 0.214), (0.018, 0.046, 0.054)),
        ((hx, hy + 0.134, hz + 0.146), (0.017, 0.038, 0.054)),
        ((hx, hy + 0.136, hz + 0.076), (0.015, 0.028, 0.046)),
    ]
    for pos, ext in crest_pts:
        mb.add_beveled_plate(
            pos,
            ext,
            bone0=8,
            bone1=7,
            w0=1.0,
            u_range=(0.56, 0.94),
            v_range=(0.30, 0.50),
            taper_top=0.64,
        )
    return mb


def _build_warrior_cuirass(bone_pos: dict[int, Vec3]) -> MeshBuilder:
    """Part 3 (meshId=41): Sculpted Gothic Chestplate, Gold Filigree, Crimson Mantle & Layered Pauldrons."""
    mb = MeshBuilder()
    pelvis = bone_pos[4]
    spine1 = bone_pos[5]
    spine2 = bone_pos[6]
    chest = bone_pos[7]

    # Athletic heroic V-tapered obsidian cuirass (7 articulated rings, 20 segments)
    torso_rings = [
        ((pelvis[0], pelvis[1] + 0.010, pelvis[2] - 0.024), 0.148, 0.114, 0.0, 4, 5, 0.85),
        ((spine1[0], spine1[1] + 0.004, spine1[2] - 0.010), 0.158, 0.122, 0.0, 5, 6, 0.78),
        ((spine1[0], spine1[1] - 0.002, (spine1[2] + spine2[2]) * 0.5), 0.180, 0.134, 0.0, 5, 6, 0.45),
        ((spine2[0], spine2[1] - 0.012, spine2[2]), 0.208, 0.148, 0.0, 6, 7, 0.65),
        ((chest[0], chest[1] - 0.014, chest[2] - 0.018), 0.236, 0.158, 0.0, 7, 6, 0.85),
        ((chest[0], chest[1] - 0.004, chest[2] + 0.026), 0.214, 0.146, 0.0, 7, 6, 0.95),
        ((chest[0], chest[1] + 0.002, chest[2] + 0.066), 0.140, 0.116, 0.0, 7, 6, 1.00),
    ]
    mb.add_loft(torso_rings, segments=20, u_range=(0.04, 0.50), v_range=(0.04, 0.94))

    # Raised beveled pectoral gothic breastplate with gold-filigree trim & crimson heart crest
    mb.add_beveled_plate(
        (chest[0], chest[1] - 0.154, spine2[2] + 0.050),
        (0.136, 0.028, 0.112),
        bone0=6,
        bone1=7,
        w0=0.40,
        u_range=(0.56, 0.94),
        v_range=(0.06, 0.44),
        taper_top=1.14,
        ridge_bulge=0.35,
    )
    # Sculpted twin pectoral armor wings & lower abdominal gothic fauld plates
    for side in (-1.0, +1.0):
        mb.add_beveled_plate(
            (chest[0] + side * 0.095, chest[1] - 0.138, chest[2] - 0.005),
            (0.068, 0.026, 0.056),
            bone0=7,
            bone1=6,
            w0=0.80,
            u_range=(0.06, 0.48),
            v_range=(0.56, 0.92),
            taper_top=0.92,
        )
    mb.add_beveled_plate(
        (spine1[0], spine1[1] - 0.128, spine1[2] + 0.010),
        (0.092, 0.020, 0.052),
        bone0=5,
        bone1=6,
        w0=0.72,
        u_range=(0.06, 0.48),
        v_range=(0.12, 0.46),
        taper_top=1.08,
    )

    # Royal crimson mantle collar & sculpted rear mantle crest sweeping over the upper back
    mb.add_beveled_plate(
        (chest[0], chest[1] + 0.152, spine2[2] + 0.055),
        (0.138, 0.032, 0.132),
        bone0=6,
        bone1=7,
        w0=0.42,
        u_range=(0.56, 0.94),
        v_range=(0.50, 0.92),
        taper_top=1.12,
    )
    # High crimson-gold mantle gorget collar behind neck
    mb.add_beveled_plate(
        (chest[0], chest[1] + 0.095, chest[2] + 0.088),
        (0.132, 0.028, 0.052),
        bone0=7,
        bone1=6,
        w0=0.95,
        u_range=(0.56, 0.94),
        v_range=(0.52, 0.90),
        taper_top=1.18,
    )

    # Layered Beveled 3-Tier Shoulder Pauldrons + Blade Fins + Upper Arm Plates
    for side, clav_b, sh_b, el_b in ((+1.0, 16, 17, 18), (-1.0, 22, 23, 24)):
        sh = bone_pos[sh_b]
        el = bone_pos[el_b]
        # Tier 1: Primary broad gothic pauldron dome (16 segments, 5 rings)
        p_rings = [
            ((sh[0] + side * 0.052, sh[1], sh[2] - 0.074), 0.126, 0.132, 0.0, sh_b, clav_b, 0.85),
            ((sh[0] + side * 0.064, sh[1], sh[2] - 0.015), 0.146, 0.148, 0.0, sh_b, clav_b, 0.82),
            ((sh[0] + side * 0.054, sh[1], sh[2] + 0.045), 0.132, 0.136, 0.0, clav_b, sh_b, 0.55),
            ((sh[0] + side * 0.028, sh[1], sh[2] + 0.092), 0.092, 0.096, 0.0, clav_b, 7, 0.72),
            ((sh[0] + side * 0.006, sh[1], sh[2] + 0.122), 0.036, 0.040, 0.0, clav_b, 7, 0.88),
        ]
        mb.add_loft(p_rings, segments=16, u_range=(0.56, 0.95), v_range=(0.06, 0.46))

        # Tier 2: Overlapping lower-outer beveled pauldron lame skirt
        mb.add_beveled_plate(
            (sh[0] + side * 0.122, sh[1], sh[2] - 0.072),
            (0.054, 0.118, 0.048),
            bone0=sh_b,
            bone1=clav_b,
            w0=0.90,
            u_range=(0.06, 0.48),
            v_range=(0.06, 0.46),
            taper_top=0.86,
        )
        # Tier 3: Raised upper-outer beveled crest ridge + twin gilded dragon-wing spikes
        mb.add_beveled_plate(
            (sh[0] + side * 0.136, sh[1], sh[2] + 0.025),
            (0.044, 0.096, 0.038),
            bone0=sh_b,
            bone1=clav_b,
            w0=0.85,
            u_range=(0.56, 0.94),
            v_range=(0.06, 0.44),
            taper_top=0.78,
        )
        mb.add_beveled_plate(
            (sh[0] + side * 0.154, sh[1], sh[2] + 0.082),
            (0.034, 0.024, 0.082),
            bone0=sh_b,
            bone1=clav_b,
            w0=0.85,
            u_range=(0.56, 0.94),
            v_range=(0.56, 0.92),
            taper_top=0.18,
        )
        mb.add_beveled_plate(
            (sh[0] + side * 0.092, sh[1], sh[2] + 0.118),
            (0.028, 0.022, 0.056),
            bone0=clav_b,
            bone1=sh_b,
            w0=0.78,
            u_range=(0.56, 0.94),
            v_range=(0.56, 0.92),
            taper_top=0.20,
        )

        # Armored upper sleeve connecting shoulder -> elbow
        mb.add_limb_capsule(
            sh,
            el,
            0.076,
            0.062,
            bone0=sh_b,
            bone1=el_b,
            segments=16,
            rings=5,
            u_range=(0.06, 0.48),
            v_range=(0.08, 0.60),
        )

    return mb


def _build_warrior_tassets(bone_pos: dict[int, Vec3]) -> MeshBuilder:
    """Part 4 (meshId=42): Gilded Battle Belt, Layered Beveled Tassets, & Mail Under-Leggings."""
    mb = MeshBuilder()
    hips = bone_pos[3]
    pelvis = bone_pos[4]

    waist_rings = [
        ((pelvis[0], pelvis[1] + 0.010, pelvis[2] - 0.155), 0.186, 0.142, 0.0, 4, 3, 0.60),
        ((hips[0], hips[1] + 0.010, hips[2] - 0.045), 0.172, 0.134, 0.0, 4, 3, 0.85),
        ((pelvis[0], pelvis[1] + 0.008, pelvis[2] + 0.010), 0.168, 0.130, 0.0, 4, 3, 0.92),
        ((pelvis[0], pelvis[1] + 0.008, pelvis[2] + 0.048), 0.158, 0.122, 0.0, 4, 3, 0.98),
    ]
    mb.add_loft(waist_rings, segments=20, u_range=(0.04, 0.50), v_range=(0.05, 0.48))

    # Heavy sculpted gilded belt medallion buckle + twin hip clasps
    mb.add_beveled_plate(
        (pelvis[0], pelvis[1] - 0.140, pelvis[2] - 0.008),
        (0.066, 0.024, 0.048),
        bone0=4,
        bone1=3,
        w0=0.90,
        u_range=(0.56, 0.94),
        v_range=(0.06, 0.34),
        taper_top=0.90,
    )
    # Crimson-gold royal front & rear war tabards
    for y_dir in (-1.0, +1.0):
        mb.add_beveled_plate(
            (pelvis[0], pelvis[1] + y_dir * 0.136, pelvis[2] - 0.230),
            (0.072, 0.018, 0.182),
            bone0=4,
            bone1=3,
            w0=0.80,
            u_range=(0.56, 0.94),
            v_range=(0.40, 0.92),
            taper_top=0.82,
        )

    # Armored thigh cuisses + 2-tier overlapping beveled hip/thigh tassets
    for side, hip_b, knee_b in ((+1.0, 28, 29), (-1.0, 33, 34)):
        hip_p = bone_pos[hip_b]
        knee_p = bone_pos[knee_b]
        mb.add_limb_capsule(
            hip_p,
            knee_p,
            0.096,
            0.076,
            bone0=hip_b,
            bone1=knee_b,
            segments=16,
            rings=5,
            u_range=(0.06, 0.48),
            v_range=(0.45, 0.95),
        )
        mid = _v_scale(_v_add(hip_p, knee_p), 0.5)
        # Upper beveled hip tasset plate
        mb.add_beveled_plate(
            (mid[0] + side * 0.098, mid[1], mid[2] + 0.125),
            (0.028, 0.088, 0.098),
            bone0=hip_b,
            bone1=4,
            w0=0.60,
            u_range=(0.56, 0.94),
            v_range=(0.06, 0.44),
            taper_top=0.84,
        )
        # Lower overlapping beveled thigh tasset plate
        mb.add_beveled_plate(
            (mid[0] + side * 0.092, mid[1], mid[2] + 0.015),
            (0.024, 0.078, 0.096),
            bone0=hip_b,
            bone1=4,
            w0=0.72,
            u_range=(0.56, 0.94),
            v_range=(0.46, 0.92),
            taper_top=0.76,
        )
    return mb


def _build_warrior_gauntlets(bone_pos: dict[int, Vec3]) -> MeshBuilder:
    """Part 5 (meshId=43): Heavy Winged Elbow Couters, Flared Vambraces, & Plated War Gauntlets."""
    mb = MeshBuilder()
    for side, sh_b, el_b, wr_b, hd_b in ((+1.0, 17, 18, 19, 20), (-1.0, 23, 24, 25, 26)):
        el = bone_pos[el_b]
        wr = bone_pos[wr_b]
        hd = bone_pos[hd_b]

        # Heavy sculpted gothic elbow couter with flared outer wing fin
        mb.add_beveled_plate(
            el,
            (0.066, 0.064, 0.058),
            bone0=el_b,
            bone1=sh_b,
            w0=0.75,
            u_range=(0.56, 0.94),
            v_range=(0.06, 0.45),
            taper_top=0.78,
        )
        mb.add_beveled_plate(
            (el[0] + side * 0.058, el[1] + 0.022, el[2] + 0.012),
            (0.028, 0.036, 0.052),
            bone0=el_b,
            bone1=sh_b,
            w0=0.80,
            u_range=(0.56, 0.94),
            v_range=(0.06, 0.45),
            taper_top=0.35,
        )
        # Heavier flared armored vambrace
        mb.add_limb_capsule(
            el,
            wr,
            0.072,
            0.060,
            bone0=el_b,
            bone1=wr_b,
            segments=16,
            rings=5,
            u_range=(0.06, 0.48),
            v_range=(0.06, 0.65),
        )
        # Forearm cuff ridge plate
        mid_arm = _v_scale(_v_add(el, wr), 0.5)
        mb.add_beveled_plate(
            (mid_arm[0] + side * 0.048, mid_arm[1], mid_arm[2]),
            (0.022, 0.046, 0.068),
            bone0=el_b,
            bone1=wr_b,
            w0=0.50,
            u_range=(0.56, 0.94),
            v_range=(0.48, 0.92),
            taper_top=0.82,
        )
        # Heavy plated war gauntlet + beveled knuckle ridge
        mb.add_limb_capsule(
            wr,
            hd,
            0.060,
            0.048,
            bone0=wr_b,
            bone1=hd_b,
            segments=14,
            rings=4,
            u_range=(0.56, 0.94),
            v_range=(0.50, 0.94),
        )
        mb.add_beveled_plate(
            (hd[0] + side * 0.022, hd[1], hd[2] - 0.010),
            (0.036, 0.044, 0.034),
            bone0=hd_b,
            bone1=wr_b,
            w0=0.85,
            u_range=(0.56, 0.94),
            v_range=(0.06, 0.44),
            taper_top=0.88,
        )
    return mb


def _build_warrior_greaves(bone_pos: dict[int, Vec3]) -> MeshBuilder:
    """Part 6 (meshId=44): Winged Gothic Knee Poleyns, Heavy Shin Greaves, & Armored Sabatons."""
    mb = MeshBuilder()
    for side, hip_b, kn_b, an_b, ft_b in ((+1.0, 28, 29, 30, 31), (-1.0, 33, 34, 35, 36)):
        kn = bone_pos[kn_b]
        an = bone_pos[an_b]
        ft = bone_pos[ft_b]

        # Multi-ring sculpted gothic knee poleyn dome + pointed anterior knee crest + side wing
        mb.add_loft(
            [
                ((kn[0], kn[1] - 0.018, kn[2] - 0.064), 0.080, 0.084, 0.0, kn_b, hip_b, 0.85),
                ((kn[0], kn[1] - 0.030, kn[2] + 0.000), 0.094, 0.100, 0.0, kn_b, hip_b, 0.80),
                ((kn[0], kn[1] - 0.016, kn[2] + 0.066), 0.076, 0.078, 0.0, kn_b, hip_b, 0.70),
            ],
            segments=16,
            u_range=(0.56, 0.94),
            v_range=(0.06, 0.44),
        )
        mb.add_beveled_plate(
            (kn[0], kn[1] - 0.092, kn[2] + 0.008),
            (0.034, 0.028, 0.068),
            bone0=kn_b,
            bone1=hip_b,
            w0=0.85,
            u_range=(0.56, 0.94),
            v_range=(0.06, 0.44),
            taper_top=0.42,
        )
        mb.add_beveled_plate(
            (kn[0] + side * 0.084, kn[1] - 0.010, kn[2] + 0.006),
            (0.024, 0.044, 0.056),
            bone0=kn_b,
            bone1=hip_b,
            w0=0.82,
            u_range=(0.56, 0.94),
            v_range=(0.06, 0.44),
            taper_top=0.58,
        )

        # Heavier anatomical shin greave + prominent anterior shin ridge plate
        mb.add_limb_capsule(
            kn,
            an,
            0.084,
            0.066,
            bone0=kn_b,
            bone1=an_b,
            segments=16,
            rings=6,
            u_range=(0.05, 0.48),
            v_range=(0.06, 0.72),
        )
        mid_shin = _v_scale(_v_add(kn, an), 0.5)
        mb.add_beveled_plate(
            (mid_shin[0], mid_shin[1] - 0.076, mid_shin[2]),
            (0.044, 0.024, 0.145),
            bone0=kn_b,
            bone1=an_b,
            w0=0.52,
            u_range=(0.06, 0.48),
            v_range=(0.08, 0.68),
            taper_top=1.08,
        )

        # Heavy articulated armored sabaton (ankle -> toe) + beveled armored toe cap
        toe = (ft[0], ft[1] - 0.064, max(0.026, ft[2] + 0.028))
        heel = (an[0], an[1] + 0.036, max(0.048, an[2] - 0.060))
        mb.add_limb_capsule(
            heel,
            toe,
            0.066,
            0.040,
            bone0=an_b,
            bone1=ft_b,
            segments=14,
            rings=5,
            u_range=(0.56, 0.94),
            v_range=(0.52, 0.95),
        )
        mb.add_beveled_plate(
            (toe[0], toe[1] + 0.028, toe[2] + 0.018),
            (0.046, 0.056, 0.028),
            bone0=ft_b,
            bone1=an_b,
            w0=0.80,
            u_range=(0.56, 0.94),
            v_range=(0.52, 0.95),
            taper_top=0.62,
        )
    return mb


def _build_warrior_greatsword() -> MeshBuilder:
    """Original Sculpted Rune-Etched Warlord Greatsword (.msa) with glowing fuller channel."""
    mb = MeshBuilder()

    # 1. Ornate faceted ruby-set pommel with gilded collar (z = -0.34 .. -0.21)
    mb.add_loft(
        [
            ((0.0, 0.0, -0.34), 0.022, 0.022, 0.0, 0, 0, 1.0),
            ((0.0, 0.0, -0.30), 0.056, 0.048, 0.0, 0, 0, 1.0),
            ((0.0, 0.0, -0.26), 0.064, 0.054, 0.0, 0, 0, 1.0),
            ((0.0, 0.0, -0.22), 0.036, 0.032, 0.0, 0, 0, 1.0),
        ],
        segments=12,
        u_range=(0.60, 0.95),
        v_range=(0.04, 0.25),
    )

    # 2. Ribbed crimson-wrapped two-handed grip with gold ferrule bands (z = -0.22 .. +0.08)
    mb.add_loft(
        [
            ((0.0, 0.0, -0.22), 0.032, 0.028, 0.0, 0, 0, 1.0),
            ((0.0, 0.0, -0.15), 0.035, 0.030, 0.0, 0, 0, 1.0),
            ((0.0, 0.0, -0.07), 0.038, 0.032, 0.0, 0, 0, 1.0),
            ((0.0, 0.0, +0.01), 0.036, 0.031, 0.0, 0, 0, 1.0),
            ((0.0, 0.0, +0.08), 0.042, 0.036, 0.0, 0, 0, 1.0),
        ],
        segments=12,
        u_range=(0.60, 0.95),
        v_range=(0.26, 0.54),
    )

    # 3. Sculpted gilded dragon-wing crossguard + central jewel medallion + ricasso parry hooks
    mb.add_beveled_plate(
        (0.0, 0.0, 0.13),
        (0.125, 0.058, 0.058),
        u_range=(0.56, 0.96),
        v_range=(0.56, 0.86),
        taper_top=0.92,
    )
    # Central glowing ruby crossguard medallion on both faces
    for y_dir in (-1.0, +1.0):
        mb.add_beveled_plate(
            (0.0, y_dir * 0.058, 0.135),
            (0.044, 0.016, 0.044),
            u_range=(0.68, 0.86),
            v_range=(0.06, 0.22),
            taper_top=0.72,
        )
    for side in (-1.0, +1.0):
        # Primary swept dragon-wing quillon
        mb.add_beveled_plate(
            (side * 0.225, 0.0, 0.165),
            (0.145, 0.040, 0.038),
            u_range=(0.56, 0.96),
            v_range=(0.56, 0.94),
            taper_top=0.52,
        )
        # Forward-swept wing fang
        mb.add_beveled_plate(
            (side * 0.335, 0.0, 0.235),
            (0.048, 0.026, 0.064),
            u_range=(0.60, 0.96),
            v_range=(0.64, 0.96),
            taper_top=0.22,
        )
        # Zweihander ricasso parrying lug hooks at z = 0.42
        mb.add_beveled_plate(
            (side * 0.182, 0.0, 0.435),
            (0.052, 0.022, 0.046),
            u_range=(0.56, 0.96),
            v_range=(0.56, 0.94),
            taper_top=0.24,
        )

    # 4. Sculpted 8-facet gothic greatsword blade with razor bevels & recessed glowing rune fuller!
    #    z = 0.18 .. 1.64 (preserves exact 1.64 weapon length)
    blade_profile = [
        # (z, half_width_x, half_thick_y, fuller_half_w, fuller_depth_ratio, v_uv)
        (0.18, 0.142, 0.044, 0.036, 0.72, 0.05),
        (0.32, 0.148, 0.042, 0.038, 0.64, 0.15),
        (0.42, 0.168, 0.040, 0.040, 0.62, 0.23),  # flared ricasso war-wings
        (0.56, 0.132, 0.036, 0.036, 0.60, 0.34),
        (0.76, 0.142, 0.035, 0.036, 0.60, 0.48),
        (0.98, 0.152, 0.034, 0.034, 0.62, 0.64),  # broad heavy cleaver belly
        (1.18, 0.136, 0.030, 0.028, 0.68, 0.77),
        (1.36, 0.106, 0.024, 0.018, 0.80, 0.87),
        (1.52, 0.052, 0.015, 0.008, 0.92, 0.94),
        (1.64, 0.004, 0.004, 0.001, 1.00, 0.98),  # razor point
    ]
    # 8-vertex cross-section per ring (+X razor edge, +X/+Y shoulder, fuller center +Y, -X/+Y shoulder,
    # -X razor edge, -X/-Y shoulder, fuller center -Y, +X/-Y shoulder) + seam repeat
    ring_starts: list[int] = []
    for z, hw, ht, fw, fdr, tv in blade_profile:
        ring_starts.append(len(mb.positions))
        ft = ht * fdr
        pts = (
            ((+hw, 0.0, z), (1.0, 0.0, 0.0), (0.04, tv)),
            ((+fw, +ht, z), (0.28, 0.96, 0.0), (0.18, tv)),
            ((0.0, +ft, z), (0.0, 1.0, 0.0), (0.27, tv)),
            ((-fw, +ht, z), (-0.28, 0.96, 0.0), (0.36, tv)),
            ((-hw, 0.0, z), (-1.0, 0.0, 0.0), (0.50, tv)),
            ((-fw, -ht, z), (-0.28, -0.96, 0.0), (0.36, tv)),
            ((0.0, -ft, z), (0.0, -1.0, 0.0), (0.27, tv)),
            ((+fw, -ht, z), (0.28, -0.96, 0.0), (0.18, tv)),
            ((+hw, 0.0, z), (1.0, 0.0, 0.0), (0.04, tv)),
        )
        for pos, nrm, uv in pts:
            mb.add_vertex(pos, nrm, uv)

    for ri in range(len(blade_profile) - 1):
        r0 = ring_starts[ri]
        r1 = ring_starts[ri + 1]
        for si in range(8):
            mb.add_quad(r0 + si, r0 + si + 1, r1 + si + 1, r1 + si)

    return mb


# ---------------------------------------------------------------------------
# Original Procedural .wyt Texture Generators (WT10 + 32-bit Uncompressed TGA)
# ---------------------------------------------------------------------------

def _clamp_u8(val: float) -> int:
    return max(0, min(255, int(round(val))))


def _encode_wyt(width: int, height: int, pixel_fn) -> bytes:
    """Encode an RGBA pixel generator into WYD .wyt format (WT10 + top-down 32-bit TGA)."""
    # 18-byte uncompressed true-color 32-bit TGA header (imageDesc=0x28: top-left origin, 8-bit alpha)
    tga_header = struct.pack(
        "<BBBHHBHHHHBB",
        0,     # idLength
        0,     # colorMapType
        2,     # imageType = uncompressed true-color
        0, 0, 0,  # colorMap spec
        0, 0,  # xOrigin, yOrigin
        width,
        height,
        32,    # pixelDepth = 32-bit BGRA
        0x28,  # top-to-bottom + 8 alpha bits
    )
    pixels = bytearray(width * height * 4)
    idx = 0
    for y in range(height):
        v = y / max(1, height - 1)
        for x in range(width):
            u = x / max(1, width - 1)
            r, g, b, a = pixel_fn(u, v, x, y)
            pixels[idx + 0] = _clamp_u8(b)
            pixels[idx + 1] = _clamp_u8(g)
            pixels[idx + 2] = _clamp_u8(r)
            pixels[idx + 3] = _clamp_u8(a)
            idx += 4
    return b"WT10" + tga_header + bytes(pixels)


def _metal_grain(u: float, v: float) -> float:
    return (
        math.sin(u * 47.0 + v * 13.0) * 0.45
        + math.cos(v * 61.0 - u * 19.0) * 0.35
        + math.sin((u * 93.0 + v * 71.0)) * 0.20
    )


def _gold_filigree_shade(u: float, v: float, grain: float) -> tuple[float, float, float, float]:
    scroll = 0.5 + 0.5 * math.sin(u * 68.0) * math.cos(v * 52.0)
    hi = 26.0 * scroll + grain * 0.5
    return (212.0 + hi, 162.0 + hi * 0.82, 58.0 + hi * 0.32, 255.0)


def _tex_face(u: float, v: float, _x: int, _y: int) -> tuple[float, float, float, float]:
    # Bottom band (v < 0.24): forged obsidian steel gorget with ornate gold filigree rim
    if v < 0.24:
        g = _metal_grain(u, v) * 9.0
        if abs(v - 0.22) < 0.024 or abs(v - 0.06) < 0.016:
            return _gold_filigree_shade(u, v, g)
        rivet = math.hypot(((u * 14.0) % 1.0) - 0.5, (v - 0.14) * 14.0)
        if rivet < 0.22:
            return (226.0, 180.0, 78.0, 255.0)
        return (48.0 + g, 48.0 + g, 58.0 + g, 255.0)
    # Battle-hardened skin with brow contour, scar/warpaint, and fierce glowing eyes
    shade = 0.84 + 0.16 * math.sin(u * math.pi)
    brow_ao = 0.86 if 0.62 < v < 0.68 else 1.0
    r, g, b = 198.0 * shade * brow_ao, 146.0 * shade * brow_ao, 114.0 * shade * brow_ao
    # Crimson warpaint band across cheekbones
    if 0.45 < v < 0.55 and abs(u - 0.5) < 0.29:
        r, g, b = 178.0, 26.0, 28.0
    # Fierce glowing amber-gold eyes with dark kohl rim
    if 0.56 < v < 0.64 and (0.06 < abs(u - 0.5) < 0.18):
        if 0.58 < v < 0.62 and (0.08 < abs(u - 0.5) < 0.16):
            r, g, b = 255.0, 206.0, 72.0
        else:
            r, g, b = 34.0, 24.0, 26.0
    # Dark hair / iron crown padding at top
    if v > 0.78:
        strand = 8.0 * math.sin(u * 90.0)
        r, g, b = 38.0 + strand, 32.0 + strand, 42.0 + strand
    return (r, g, b, 255.0)


def _tex_helm(u: float, v: float, _x: int, _y: int) -> tuple[float, float, float, float]:
    grain = _metal_grain(u, v) * 6.0
    if u < 0.53:
        # Left half: forged obsidian battle helm with gold filigree trim & glowing ember eye-slit visor
        if abs(v - 0.09) < 0.030 or abs(v - 0.86) < 0.026 or abs(v - 0.54) < 0.016:
            return _gold_filigree_shade(u, v, grain)
        # Intense molten crimson-amber eye-slit glow with soft bloom halo
        if 0.36 < v < 0.48 and 0.12 < u < 0.40:
            dy = abs(v - 0.42) / 0.06
            dx = max(0.0, (abs(u - 0.26) - 0.09) / 0.05)
            glow = max(0.0, 1.0 - math.hypot(dy, dx))
            if glow > 0.05:
                hot = glow * glow
                return (
                    70.0 + 185.0 * glow,
                    28.0 + 195.0 * hot,
                    18.0 + 96.0 * (hot * glow),
                    255.0,
                )
        # Hammered dark obsidian gunmetal with vertical specular sheen & gothic rivets
        rivet_u = ((u * 18.0) % 1.0) - 0.5
        if abs(v - 0.16) < 0.022 and abs(rivet_u) < 0.18:
            return (218.0, 172.0, 68.0, 255.0)
        vert_grad = 22.0 * v + 10.0 * math.sin(u * math.pi * 2.0)
        return (34.0 + vert_grad + grain, 36.0 + vert_grad + grain, 48.0 + vert_grad + grain, 255.0)
    # Right half: antique filigree gold crown/diadem, ribbed crimson plume, & striated obsidian-gold dragon horns
    if v < 0.28:
        return _gold_filigree_shade(u, v, grain)
    if v < 0.54:
        plume = 22.0 * math.sin(v * 48.0 + u * 16.0) + 12.0 * math.cos(u * 40.0)
        return (182.0 + plume, 20.0 + max(0.0, plume * 0.25), 26.0 + max(0.0, plume * 0.2), 255.0)
    t = (v - 0.54) / 0.46
    ridge = 14.0 * math.sin(t * 36.0)
    r = 46.0 + 196.0 * t + ridge * 0.5 + grain * 0.4
    g = 40.0 + 166.0 * t + ridge * 0.4 + grain * 0.4
    b = 44.0 + 104.0 * t + ridge * 0.2
    return (r, g, b, 255.0)


def _tex_armor(u: float, v: float, _x: int, _y: int) -> tuple[float, float, float, float]:
    grain = _metal_grain(u, v) * 6.0
    if u < 0.53:
        # Left half: sculpted gothic obsidian plate cuirass with filigree trim, rivets & articulated lames
        is_gold_trim = (
            abs(v - 0.07) < 0.024
            or abs(v - 0.91) < 0.024
            or abs(v - 0.49) < 0.015
        )
        if is_gold_trim:
            return _gold_filigree_shade(u, v, grain)
        # Gothic vertical filigree rib & pectoral seam highlights
        if abs(u - 0.265) < 0.014 and 0.14 < v < 0.86:
            return _gold_filigree_shade(u, v, grain)
        # Articulated horizontal gothic lames with crisp bevel AO + highlight
        lame_phase = (v * 7.0) % 1.0
        bevel = 18.0 if lame_phase > 0.88 else (-12.0 if lame_phase < 0.10 else 0.0)
        rivet_u = ((u * 20.0) % 1.0) - 0.5
        if 0.14 < lame_phase < 0.24 and abs(rivet_u) < 0.16:
            return (210.0, 164.0, 62.0, 255.0)
        grad = 22.0 * v + 8.0 * math.sin(u * math.pi * 2.0)
        return (34.0 + grad + bevel + grain, 36.0 + grad + bevel + grain, 48.0 + grad + bevel + grain, 255.0)
    # Right half: gold-filigree chest emblem, layered pauldrons, & royal crimson mantle/tabard
    border = (
        u < 0.565
        or u > 0.935
        or v < 0.075
        or v > 0.925
        or abs(v - 0.48) < 0.024
    )
    if border:
        return _gold_filigree_shade(u, v, grain)
    # Ornate dual-chevron gothic filigree crest + diamond core
    chevron1 = abs((v - 0.24) - abs(u - 0.75) * 0.88) < 0.024
    chevron2 = abs((v - 0.34) - abs(u - 0.75) * 0.88) < 0.016
    diamond = abs(u - 0.75) + abs(v - 0.70) < 0.095 and abs(u - 0.75) + abs(v - 0.70) > 0.060
    if chevron1 or chevron2 or diamond:
        return _gold_filigree_shade(u, v, grain)
    # Deep royal crimson mantle weave with subtle satin sheen
    weave = 6.0 * math.sin(u * 120.0) * math.cos(v * 120.0)
    grad = 26.0 * (1.0 - abs(u - 0.75) * 2.0)
    return (148.0 + grad + weave + grain, 18.0 + grad * 0.15, 24.0 + grad * 0.18, 255.0)


def _tex_greaves(u: float, v: float, _x: int, _y: int) -> tuple[float, float, float, float]:
    grain = _metal_grain(u, v) * 6.0
    if u < 0.52:
        # Forged dark steel greaves/vambraces with embossed filigree gold bands & vertical ridge sheen
        if abs(v - 0.09) < 0.026 or abs(v - 0.66) < 0.026 or abs(v - 0.38) < 0.014:
            return _gold_filigree_shade(u, v, grain)
        ridge = 22.0 * max(0.0, 1.0 - abs(u - 0.26) * 7.5)
        grad = 20.0 * v
        return (36.0 + grad + ridge + grain, 38.0 + grad + ridge + grain, 52.0 + grad + ridge + grain, 255.0)
    # Knee poleyn / gauntlet / sabaton with gold sunburst boss & crimson enamel band
    dist = math.hypot((u - 0.74) * 2.2, (v - 0.26) * 2.2)
    if dist < 0.22:
        if dist < 0.10:
            return (242.0, 198.0, 86.0, 255.0)
        return _gold_filigree_shade(u, v, grain)
    if abs(v - 0.50) < 0.032:
        return (164.0, 22.0, 26.0, 255.0)
    if abs(v - 0.54) < 0.014 or abs(v - 0.46) < 0.014:
        return _gold_filigree_shade(u, v, grain)
    grad = 18.0 * (1.0 - v)
    return (44.0 + grad + grain, 42.0 + grad + grain, 54.0 + grad + grain, 255.0)


def _tex_blade(u: float, v: float, _x: int, _y: int) -> tuple[float, float, float, float]:
    grain = _metal_grain(u, v) * 9.0
    if u < 0.54:
        # Sculpted obsidian greatsword blade:
        # razor-honed mirror-silver bevels, Damascus dark steel flats, & glowing runic fuller channel
        edge_dist = min(abs(u - 0.04), abs(u - 0.50))
        core_dist = abs(u - 0.27)
        if edge_dist < 0.058:
            sheen = 18.0 * (1.0 - edge_dist / 0.058) + 8.0 * math.sin(v * 64.0)
            return (214.0 + sheen + grain * 0.5, 222.0 + sheen + grain * 0.5, 238.0 + sheen + grain * 0.5, 255.0)
        if core_dist < 0.068 and 0.08 < v < 0.88:
            # Incandescent crimson-gold rune-etched fuller channel
            rune_band = 0.5 + 0.5 * math.sin(v * 72.0)
            rune_glyph = 0.5 + 0.5 * math.cos(v * 144.0 + core_dist * 45.0)
            center_hot = max(0.0, 1.0 - core_dist / 0.068)
            glow = center_hot * (0.55 + 0.45 * rune_band * rune_glyph)
            if core_dist > 0.052:
                # Burnished gold fuller border inlay
                return _gold_filigree_shade(u, v, grain)
            return (
                255.0,
                76.0 + 174.0 * glow,
                22.0 + 110.0 * (glow * glow),
                255.0,
            )
        # Damascus-forged dark obsidian blade flats
        damascus = 10.0 * math.sin(u * 78.0 + math.sin(v * 26.0) * 3.0)
        return (44.0 + damascus + grain, 44.0 + damascus + grain, 58.0 + damascus + grain, 255.0)
    # Right half: faceted ruby pommel, braided crimson leather grip, & ornate imperial gold crossguard
    if v < 0.26:
        if math.hypot((u - 0.77) * 2.4, (v - 0.14) * 4.0) < 0.22:
            facet = 28.0 * (1.0 - abs(u - 0.77) * 8.0)
            return (232.0 + facet, 32.0 + facet * 0.4, 38.0 + facet * 0.4, 255.0)
        return _gold_filigree_shade(u, v, grain)
    if v < 0.55:
        # Cross-braided crimson leather grip with fine gold wire seams
        braid = math.sin((u * 38.0) + (v * 52.0)) * math.sin((u * 38.0) - (v * 52.0))
        if abs((v * 12.0) % 1.0 - 0.5) > 0.44:
            return _gold_filigree_shade(u, v, grain)
        return (112.0 + 24.0 * braid, 22.0 + 6.0 * braid, 26.0 + 6.0 * braid, 255.0)
    # Burnished imperial gold filigree crossguard
    return _gold_filigree_shade(u, v, grain)


def _tex_slash_vfx(u: float, v: float, _x: int, _y: int) -> tuple[float, float, float, float]:
    """Multi-layer incandescent crimson-gold slash trail & transcendence cleave VFX texture."""
    # U = trail head (1.0) to tail (0.0); V = blade inner (0.0) to outer razor arc (1.0)
    edge_profile = math.sin(v * math.pi)
    outer_razor = math.exp(-((v - 0.78) / 0.11) ** 2)
    mid_flame = pow(max(0.0, edge_profile), 1.35)
    inner_crimson = math.exp(-((v - 0.36) / 0.22) ** 2)

    fade = pow(max(0.0, u), 0.72)
    head_boost = math.exp(-((1.0 - u) / 0.28) ** 2)

    # Turbulent energy streaks & crisp ember flecks trailing behind the swing
    streak = 0.78 + 0.22 * math.sin(u * 34.0 - v * 22.0) * math.cos(v * 38.0 + u * 14.0)
    ember_wave = math.sin(u * 96.0 + v * 64.0) * math.cos(u * 71.0 - v * 89.0)
    ember = 1.0 if (ember_wave > 0.82 and u > 0.18 and 0.15 < v < 0.90) else 0.0

    # Layer 1: deep crimson plasma wake + Layer 2: molten amber core + Layer 3: white-gold razor edge
    r = (230.0 * inner_crimson + 255.0 * mid_flame + 255.0 * outer_razor + 255.0 * ember) * fade * streak
    g = (28.0 * inner_crimson + 112.0 * mid_flame + 230.0 * outer_razor * (0.75 + 0.35 * head_boost) + 210.0 * ember) * fade
    b = (16.0 * inner_crimson + 24.0 * mid_flame + 150.0 * outer_razor * (0.55 + 0.45 * head_boost) + 95.0 * ember) * fade
    alpha = min(1.0, (0.65 * inner_crimson + 0.85 * mid_flame + 0.95 * outer_razor + 0.8 * ember) * fade)
    return (r, g, b, 255.0 * alpha)


def build_warrior_assets(
    *,
    repo_root: Path,
    output_dir: Path,
    texture_size: int = 256,
) -> dict[str, object]:
    """Build all Warrior .msh/.msa/.wyt assets and write manifest.json."""
    repo_root = repo_root.resolve()
    output_dir = output_dir.resolve()
    output_dir.mkdir(parents=True, exist_ok=True)

    inv_bind_mats, bone_pos, bone_count = load_humanoid_rest_pose(repo_root)
    manifest_assets: list[dict[str, object]] = []

    def _write_asset(filename: str, kind: str, payload: bytes, extra: dict[str, object]) -> None:
        dest = output_dir / filename
        dest.write_bytes(payload)
        manifest_assets.append(
            {
                "file": filename,
                "wasm_path": f"/wydm-warrior/{filename}",
                "kind": kind,
                "bytes": len(payload),
                "sha256": hashlib.sha256(payload).hexdigest(),
                **extra,
            }
        )

    # 1. Six skinned Warrior armor/body meshes
    part_specs = (
        ("wr010101.msh", 46, "face", _build_warrior_face),
        ("wr010201.msh", 45, "helm", _build_warrior_helm),
        ("wr010301.msh", 41, "cuirass", _build_warrior_cuirass),
        ("wr010401.msh", 42, "tassets", _build_warrior_tassets),
        ("wr010501.msh", 43, "gauntlets", _build_warrior_gauntlets),
        ("wr010601.msh", 44, "greaves", _build_warrior_greaves),
    )
    for filename, mesh_id, part_name, builder_fn in part_specs:
        mesh_builder = builder_fn(bone_pos)
        payload, meta = mesh_builder.serialize_msh(
            mesh_id=mesh_id,
            inv_bind_mats=inv_bind_mats,
        )
        _write_asset(filename, "skinned_mesh", payload, {"part": part_name, **meta})

    # 2. Original Warrior greatsword static weapon (.msa)
    sword_builder = _build_warrior_greatsword()
    sword_payload, sword_meta = sword_builder.serialize_msa(texture_ref="wr01_blade")
    _write_asset("wr01_greatsword.msa", "weapon_mesh", sword_payload, sword_meta)

    # 3. Six original Warrior .wyt textures
    tex_specs = (
        ("wr01_face.wyt", "face_texture", _tex_face),
        ("wr01_helm.wyt", "helm_texture", _tex_helm),
        ("wr01_armor.wyt", "armor_texture", _tex_armor),
        ("wr01_greaves.wyt", "greaves_texture", _tex_greaves),
        ("wr01_blade.wyt", "weapon_texture", _tex_blade),
        ("wr01_slash_vfx.wyt", "vfx_texture", _tex_slash_vfx),
    )
    for filename, role, pixel_fn in tex_specs:
        payload = _encode_wyt(texture_size, texture_size, pixel_fn)
        _write_asset(
            filename,
            "texture_wyt",
            payload,
            {"role": role, "width": texture_size, "height": texture_size},
        )

    manifest: dict[str, object] = {
        "schema_version": 1,
        "class_name": "Warrior",
        "class_id": 45,
        "uses_tk_placeholder": False,
        "skeleton_bone_count": bone_count,
        "max_animated_bone_id": MAX_HUMANOID_ANIMATED_BONE_ID,
        "license": "100% original procedural OpenWyd assets generated by build_warrior_assets.py",
        "assets": manifest_assets,
    }
    (output_dir / WARRIOR_ASSET_MANIFEST_NAME).write_text(
        json.dumps(manifest, indent=2, sort_keys=True) + "\n",
        encoding="utf-8",
        newline="\n",
    )
    return manifest


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo-root", type=Path, default=Path(__file__).resolve().parents[3])
    parser.add_argument(
        "--output-dir",
        type=Path,
        default=Path("webclient/client-wasm/assets/wydm-warrior"),
    )
    parser.add_argument("--texture-size", type=int, default=256)
    args = parser.parse_args(argv)
    repo_root = args.repo_root.resolve()
    out_dir = (
        args.output_dir if args.output_dir.is_absolute() else repo_root / args.output_dir
    ).resolve()
    manifest = build_warrior_assets(
        repo_root=repo_root,
        output_dir=out_dir,
        texture_size=args.texture_size,
    )
    total_bytes = sum(int(item["bytes"]) for item in manifest["assets"])
    print(
        f"[warrior-assets] generated {len(manifest['assets'])} assets "
        f"({total_bytes} bytes) in {out_dir}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
