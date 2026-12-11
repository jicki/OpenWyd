#!/usr/bin/env python3
"""Split the full OpenWyd WASM preload manifest into mobile tiered asset bundles."""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import Any

TOOLS_DIR = Path(__file__).resolve().parent
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

from preload_manifest import read_preload_entries

REQUIRED_TIER0_PATHS = {
    "/anisound4.txt",
    "/mesh/boneani4.txt",
    "/mesh/validindex.bin",
    "/itemlist.bin",
    "/skilldata.bin",
    "/mountdata.bin",
    "/object.bin",
    "/serverlist.bin",
    "/ui/selserverscene2.bin",
    "/env/envtexturelist3.bin",
    "/effect/effecttexturelist.bin",
    "/env/attributemap.dat",
    "/sound/soundlist.txt",
}

TIER0_ROOT_EXACT = {
    "/skeltonmt.msa",
    "/tahoma.ttf",
    "/fontnanum.ttf",
    "/nanumbarungothic.ttf",
    "/attributemap.dat",
    "/heightmap.dat",
    "/minimap.dat",
}


def normalize_wasm_path(wasm_path: str) -> str:
    norm = wasm_path.replace("\\", "/").strip()
    if not norm.startswith("/"):
        norm = "/" + norm
    return norm


def classify_wasm_path(wasm_path: str) -> str:
    low = normalize_wasm_path(wasm_path).lower()

    # Tier 0: mandatory boot tables, texture catalogs, root config/shaders/fonts, UI/NUI/Lang, and select-char env.
    if low in REQUIRED_TIER0_PATHS or low in TIER0_ROOT_EXACT:
        return "tier0_boot"
    if low.count("/") == 1:
        return "tier0_boot"
    if (
        low.startswith("/ui/")
        or low.startswith("/nui/")
        or low.startswith("/lang/")
        or low.startswith("/shader/")
    ):
        return "tier0_boot"
    if low.startswith("/env/character.") or low.startswith("/env/sel"):
        return "tier0_boot"
    if low.startswith("/mesh/") and (
        low.endswith(".txt")
        or low.endswith(".bin")
        or low.endswith("kk01bon")
        or (low.endswith(".bon") and (low.startswith("/mesh/ch") or low.startswith("/mesh/kk")))
    ):
        return "tier0_boot"

    # Tier 1: Armia/Field terrain maps & tile textures, core player character meshes, and combat effect textures.
    if (
        low.startswith("/env/field")
        or low.startswith("/env/armia")
        or low.startswith("/env/tile")
        or low.startswith("/env/mtile")
        or low.endswith(".trn")
        or low.endswith(".map")
    ):
        return "tier1_armia"
    if (
        low.startswith("/mesh/ch01")
        or low.startswith("/mesh/hs01")
        or low.startswith("/mesh/wp01")
    ):
        return "tier1_armia"
    if low.startswith("/effect/"):
        return "tier1_armia"

    # Tier 2: On-demand zones, remaining meshes/textures, offline HD packs, and non-boot sounds.
    return "tier2_ondemand"


def split_manifest_into_tiers(
    entries: list[dict[str, Any]],
    budget_config: dict[str, Any],
) -> dict[str, Any]:
    ratio = float(budget_config.get("brotli_ratio_estimate", 0.38))
    tier_budgets = budget_config.get("tiers", {})

    buckets: dict[str, list[dict[str, Any]]] = {
        "tier0_boot": [],
        "tier1_armia": [],
        "tier2_ondemand": [],
    }
    seen_paths: set[str] = set()

    for entry in entries:
        wpath = normalize_wasm_path(str(entry["wasm_path"]))
        key = wpath.lower()
        if key in seen_paths:
            continue
        seen_paths.add(key)
        tier_name = classify_wasm_path(wpath)
        buckets[tier_name].append(entry)

    # Strict guard: EVERY required boot asset must be present in tier0_boot (catches both misclassification & missing files).
    tier0_low = {normalize_wasm_path(str(e["wasm_path"])).lower() for e in buckets["tier0_boot"]}
    missing_required = [
        req for req in sorted(REQUIRED_TIER0_PATHS)
        if req not in tier0_low
    ]

    tier_summaries: dict[str, Any] = {}
    budget_exceeded: list[str] = []
    for tier_name, tier_entries in buckets.items():
        raw_bytes = sum(int(e.get("raw_bytes", 0)) for e in tier_entries)
        est_brotli = int(round(raw_bytes * ratio))
        max_brotli = int(
            tier_budgets.get(tier_name, {}).get("max_brotli_bytes", 0)
        )
        over_budget = max_brotli > 0 and est_brotli > max_brotli
        if over_budget:
            budget_exceeded.append(tier_name)
        tier_summaries[tier_name] = {
            "file_count": len(tier_entries),
            "raw_bytes": raw_bytes,
            "estimated_brotli_bytes": est_brotli,
            "max_brotli_bytes": max_brotli,
            "budget_ok": not over_budget,
            "entries": tier_entries,
        }

    return {
        "ok": (len(budget_exceeded) == 0 and len(missing_required) == 0),
        "total_files": len(seen_paths),
        "brotli_ratio_estimate": ratio,
        "budget_exceeded": budget_exceeded,
        "missing_required_in_tier0": missing_required,
        "tiers": tier_summaries,
    }


def load_entries_from_manifest(repo_root: Path, manifest_path: Path) -> list[dict[str, Any]]:
    raw_entries = read_preload_entries(repo_root, manifest_path)
    out: list[dict[str, Any]] = []
    for item in raw_entries:
        src_rel, wasm_path = item.split("@", 1)
        src_file = repo_root / src_rel
        size = src_file.stat().st_size if src_file.is_file() else 0
        out.append(
            {
                "source_path": src_rel,
                "wasm_path": wasm_path,
                "raw_bytes": size,
            }
        )
    return out


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--repo-root",
        type=Path,
        default=Path(__file__).resolve().parents[3],
    )
    parser.add_argument(
        "--manifest",
        type=Path,
        default=Path("webclient/client-wasm/config/startup-preload-manifest.txt"),
    )
    parser.add_argument(
        "--budget",
        type=Path,
        default=Path("webclient/client-wasm/config/mobile-tier-budget.json"),
    )
    parser.add_argument("--dry-run", action="store_true")
    parser.add_argument("--output-json", type=Path, default=None)
    args = parser.parse_args()

    repo_root = args.repo_root.resolve()
    manifest_path = (
        args.manifest if args.manifest.is_absolute() else repo_root / args.manifest
    )
    budget_path = (
        args.budget if args.budget.is_absolute() else repo_root / args.budget
    )

    budget_cfg = json.loads(budget_path.read_text(encoding="utf-8"))
    entries = load_entries_from_manifest(repo_root, manifest_path)
    report = split_manifest_into_tiers(entries, budget_cfg)

    compact = {
        "ok": report["ok"],
        "total_files": report["total_files"],
        "budget_exceeded": report["budget_exceeded"],
        "missing_required_in_tier0": report["missing_required_in_tier0"],
        "tiers": {
            name: {k: v for k, v in data.items() if k != "entries"}
            for name, data in report["tiers"].items()
        },
    }
    print(json.dumps(compact, indent=2))
    if args.output_json:
        args.output_json.parent.mkdir(parents=True, exist_ok=True)
        args.output_json.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    return 0 if report["ok"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
