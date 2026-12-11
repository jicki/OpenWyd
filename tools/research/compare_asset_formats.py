#!/usr/bin/env python3
"""Read-only asset tree format comparator for OpenWyd 7.69 vs target clients (e.g. WYD M)."""

from __future__ import annotations

import argparse
import json
import os
import sys
from collections import Counter, defaultdict
from pathlib import Path
from typing import Any

MAGIC_HEADER_BYTES = 16
MAGIC_PREFIX_BYTES = 4
MAGIC_OVERLAP_THRESHOLD = 0.5
SIZE_EXTENDED_THRESHOLD = 1.25
SIZE_SHRUNK_THRESHOLD = 0.80


def _extension_of(path: Path) -> str:
    ext = path.suffix.lower()
    return ext if ext else "<none>"


def _scan_tree(root: Path) -> dict[str, Any]:
    if not root.is_dir():
        raise FileNotFoundError(f"Asset directory does not exist: {root}")

    ext_counts: Counter[str] = Counter()
    ext_bytes: Counter[str] = Counter()
    ext_magics: dict[str, Counter[str]] = defaultdict(Counter)
    ext_prefixes: dict[str, Counter[str]] = defaultdict(Counter)
    ext_sample_files: dict[str, list[str]] = defaultdict(list)
    by_rel_lower: dict[str, tuple[str, int, str]] = {}
    case_collisions: set[str] = set()
    empty_files: list[str] = []
    total_files = 0
    total_bytes = 0

    for dirpath, dirnames, filenames in os.walk(root):
        dirnames.sort()
        filenames.sort()
        for filename in filenames:
            full_path = Path(dirpath) / filename
            if not full_path.is_file():
                continue
            rel = full_path.relative_to(root).as_posix()
            size = full_path.stat().st_size
            ext = _extension_of(full_path)

            total_files += 1
            total_bytes += size
            ext_counts[ext] += 1
            ext_bytes[ext] += size
            if len(ext_sample_files[ext]) < 5:
                ext_sample_files[ext].append(rel)

            if size == 0:
                empty_files.append(rel)
                magic_hex = ""
                prefix_hex = ""
            else:
                with full_path.open("rb") as handle:
                    header = handle.read(MAGIC_HEADER_BYTES)
                magic_hex = header.hex()
                prefix_hex = header[:MAGIC_PREFIX_BYTES].hex()
                ext_magics[ext][magic_hex] += 1
                ext_prefixes[ext][prefix_hex] += 1

            lower_key = rel.lower()
            if lower_key in by_rel_lower:
                case_collisions.add(lower_key)
            by_rel_lower[lower_key] = (rel, size, magic_hex)

    return {
        "total_files": total_files,
        "total_bytes": total_bytes,
        "ext_counts": ext_counts,
        "ext_bytes": ext_bytes,
        "ext_magics": ext_magics,
        "ext_prefixes": ext_prefixes,
        "ext_sample_files": ext_sample_files,
        "by_rel_lower": by_rel_lower,
        "case_collisions": sorted(case_collisions),
        "empty_files": sorted(empty_files),
    }


def _top_key(counter: Counter[str]) -> str:
    if not counter:
        return ""
    return counter.most_common(1)[0][0]


def _classify_shared_extension(
    magic_prefix_match: bool,
    avg_size_ratio: float | None,
    has_non_empty: bool,
) -> str:
    if not has_non_empty:
        return "identical_format"
    if not magic_prefix_match:
        return "diverged_format"
    if avg_size_ratio is not None and (
        avg_size_ratio >= SIZE_EXTENDED_THRESHOLD
        or avg_size_ratio <= SIZE_SHRUNK_THRESHOLD
    ):
        return "extended_format"
    return "identical_format"


def compare_asset_trees(baseline_dir: Path, target_dir: Path) -> dict[str, Any]:
    """Compare two asset directory trees read-only and classify per-extension format compatibility."""
    base = _scan_tree(Path(baseline_dir))
    targ = _scan_tree(Path(target_dir))

    base_exts = set(base["ext_counts"].keys())
    targ_exts = set(targ["ext_counts"].keys())
    shared_exts = sorted(base_exts & targ_exts)
    baseline_only = sorted(base_exts - targ_exts)
    target_only = sorted(targ_exts - base_exts)

    extension_samples: dict[str, dict[str, Any]] = {}

    for ext in shared_exts:
        b_cnt = base["ext_counts"][ext]
        t_cnt = targ["ext_counts"][ext]
        b_avg = base["ext_bytes"][ext] / b_cnt if b_cnt else 0.0
        t_avg = targ["ext_bytes"][ext] / t_cnt if t_cnt else 0.0
        avg_ratio = round(t_avg / b_avg, 4) if b_avg > 0 else None

        b_prefix_counts = base["ext_prefixes"][ext]
        t_prefix_counts = targ["ext_prefixes"][ext]
        b_prefixes = set(b_prefix_counts.keys())
        t_total_non_empty = sum(t_prefix_counts.values())
        has_non_empty = bool(b_prefixes or t_total_non_empty)

        if not has_non_empty:
            overlap_ratio = 1.0
            magic_prefix_match = True
        elif t_total_non_empty == 0 or not b_prefixes:
            overlap_ratio = 0.0
            magic_prefix_match = False
        else:
            matched_target_files = sum(
                cnt for pref, cnt in t_prefix_counts.items() if pref in b_prefixes
            )
            overlap_ratio = round(matched_target_files / t_total_non_empty, 4)
            dominant_match = _top_key(b_prefix_counts) == _top_key(t_prefix_counts)
            magic_prefix_match = dominant_match or (
                overlap_ratio >= MAGIC_OVERLAP_THRESHOLD
            )

        classification = _classify_shared_extension(
            magic_prefix_match=magic_prefix_match,
            avg_size_ratio=avg_ratio,
            has_non_empty=has_non_empty,
        )

        extension_samples[ext] = {
            "classification": classification,
            "baseline_count": b_cnt,
            "target_count": t_cnt,
            "baseline_bytes": base["ext_bytes"][ext],
            "target_bytes": targ["ext_bytes"][ext],
            "avg_size_ratio": avg_ratio,
            "magic_prefix_match": magic_prefix_match,
            "magic_prefix_overlap_ratio": overlap_ratio,
            "baseline_magic_hex": _top_key(base["ext_magics"][ext]),
            "target_magic_hex": _top_key(targ["ext_magics"][ext]),
            "baseline_samples": base["ext_sample_files"][ext],
            "target_samples": targ["ext_sample_files"][ext],
        }

    for ext in target_only:
        extension_samples[ext] = {
            "classification": "new_in_target",
            "baseline_count": 0,
            "target_count": targ["ext_counts"][ext],
            "baseline_bytes": 0,
            "target_bytes": targ["ext_bytes"][ext],
            "avg_size_ratio": None,
            "magic_prefix_match": False,
            "baseline_magic_hex": "",
            "target_magic_hex": _top_key(targ["ext_magics"][ext]),
            "baseline_samples": [],
            "target_samples": targ["ext_sample_files"][ext],
        }

    shared_rel_paths = sorted(
        set(base["by_rel_lower"].keys()) & set(targ["by_rel_lower"].keys())
    )
    same_path_samples = []
    for key in shared_rel_paths[:50]:
        b_rel, b_size, b_magic = base["by_rel_lower"][key]
        t_rel, t_size, t_magic = targ["by_rel_lower"][key]
        same_path_samples.append(
            {
                "baseline_path": b_rel,
                "target_path": t_rel,
                "baseline_size": b_size,
                "target_size": t_size,
                "size_ratio": round(t_size / b_size, 4) if b_size > 0 else None,
                "magic_prefix_match": (
                    b_magic[: MAGIC_PREFIX_BYTES * 2]
                    == t_magic[: MAGIC_PREFIX_BYTES * 2]
                ),
                "baseline_magic_hex": b_magic,
                "target_magic_hex": t_magic,
            }
        )

    return {
        "summary": {
            "baseline_dir": str(baseline_dir),
            "target_dir": str(target_dir),
            "baseline_file_count": base["total_files"],
            "target_file_count": targ["total_files"],
            "baseline_total_bytes": base["total_bytes"],
            "target_total_bytes": targ["total_bytes"],
            "shared_extension_count": len(shared_exts),
            "baseline_only_extension_count": len(baseline_only),
            "target_only_extension_count": len(target_only),
            "shared_relative_path_count": len(shared_rel_paths),
        },
        "shared_extensions": shared_exts,
        "baseline_only_extensions": baseline_only,
        "target_only_extensions": target_only,
        "baseline_empty_files": base["empty_files"],
        "target_empty_files": targ["empty_files"],
        "baseline_case_collisions": base["case_collisions"],
        "target_case_collisions": targ["case_collisions"],
        "extension_samples": extension_samples,
        "same_path_samples": same_path_samples,
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Compare OpenWyd 7.69 baseline assets against a target client directory."
    )
    parser.add_argument(
        "--baseline-dir",
        type=Path,
        required=True,
        help="Path to 7.69 baseline asset directory (e.g. v769ClientRelease).",
    )
    parser.add_argument(
        "--target-dir",
        type=Path,
        required=True,
        help="Path to legal target client asset directory (e.g. WYD M client).",
    )
    parser.add_argument(
        "--output-json",
        type=Path,
        required=True,
        help="Path where the JSON comparison report will be written.",
    )
    args = parser.parse_args(argv)

    try:
        report = compare_asset_trees(args.baseline_dir, args.target_dir)
        args.output_json.parent.mkdir(parents=True, exist_ok=True)
        args.output_json.write_text(
            json.dumps(report, indent=2, ensure_ascii=False) + "\n",
            encoding="utf-8",
        )
    except OSError as exc:
        print(f"Error: {exc}", file=sys.stderr)
        return 2
    print(
        f"[compare_asset_formats] baseline={report['summary']['baseline_file_count']} "
        f"target={report['summary']['target_file_count']} "
        f"shared_ext={report['summary']['shared_extension_count']} "
        f"target_only_ext={report['summary']['target_only_extension_count']} "
        f"output={args.output_json}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
