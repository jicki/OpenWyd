#!/usr/bin/env python3
"""Audit hardcoded 4-class / MAX_CLASS coupling sites across OpenWyd."""

from __future__ import annotations

import argparse
import json
import re
from pathlib import Path
from typing import Any

SCAN_ROOTS = (
    "Servidor/Source/Code",
    "Servidor/Data/DBSrv/Config",
    "Projects/TMProject",
    "server-go/internal",
)

SCAN_EXTENSIONS = {".h", ".hpp", ".c", ".cpp", ".json", ".go"}

PATTERNS: list[tuple[str, re.Pattern[str]]] = [
    ("max_class_macro", re.compile(r"\bMAX_CLASS\b")),
    ("increment_hp_mp", re.compile(r"\bg_pIncrement(Hp|Mp)\b")),
    ("base_sidchm", re.compile(r"\bBaseSIDCHM\b")),
    ("base_mob_tables", re.compile(r"\b(g_MobBase|g_pBaseSet|ReadbaseMob|BaseMob)\b")),
    ("demo_loadouts", re.compile(r"\bkOpenWydDemoLoadouts\b")),
    ("class_bound_four", re.compile(r"\b(cls|Class|MobClass|class_id)\s*(>=|>|==|<|<=)\s*4\b")),
    ("class_switch_or_if", re.compile(r"\b(cls|Class|MobClass)\s*==\s*[0-3]\b")),
    ("client_class_mask", re.compile(r"\bm_nClass\s*(!=|==)\s*(1|2|4|8|16)\b")),
]


def scan_repository(repo_root: Path) -> dict[str, Any]:
    sites: list[dict[str, Any]] = []
    category_counts: dict[str, int] = {name: 0 for name, _ in PATTERNS}
    file_counts: dict[str, int] = {}

    for rel_root in SCAN_ROOTS:
        base_dir = repo_root / rel_root
        if not base_dir.exists():
            continue
        for file_path in sorted(base_dir.rglob("*")):
            if not file_path.is_file() or file_path.suffix.lower() not in SCAN_EXTENSIONS:
                continue
            rel_path = file_path.relative_to(repo_root).as_posix()
            try:
                text = file_path.read_text(encoding="utf-8", errors="replace")
            except OSError:
                continue
            for lineno, line in enumerate(text.splitlines(), start=1):
                matched_categories = [
                    cat for cat, rx in PATTERNS if rx.search(line)
                ]
                if not matched_categories:
                    continue
                for cat in matched_categories:
                    category_counts[cat] += 1
                file_counts[rel_path] = file_counts.get(rel_path, 0) + 1
                sites.append(
                    {
                        "file": rel_path,
                        "line": lineno,
                        "categories": matched_categories,
                        "snippet": line.strip(),
                    }
                )

    return {
        "repo_root": str(repo_root),
        "total_sites": len(sites),
        "total_files": len(file_counts),
        "category_counts": category_counts,
        "file_counts": file_counts,
        "sites": sites,
    }


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Audit MAX_CLASS and 4-class hardcoding sites across OpenWyd."
    )
    parser.add_argument(
        "--repo-root",
        type=Path,
        default=Path(__file__).resolve().parents[2],
        help="Repository root directory.",
    )
    parser.add_argument(
        "--output-json",
        type=Path,
        required=True,
        help="Path to write JSON audit report.",
    )
    args = parser.parse_args()

    report = scan_repository(args.repo_root.resolve())
    args.output_json.parent.mkdir(parents=True, exist_ok=True)
    args.output_json.write_text(
        json.dumps(report, indent=2, ensure_ascii=False) + "\n",
        encoding="utf-8",
    )
    print(
        f"Audited {report['total_sites']} coupling sites across "
        f"{report['total_files']} files -> {args.output_json}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
