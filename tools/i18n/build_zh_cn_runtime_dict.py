#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Generate deterministic v769ClientRelease/UI/zh_cn_runtime.tsv for the
client-side runtime localization engine (Projects/TMProject/WydMZhLocalizer.{h,cpp}).

Scans:
- ALL 676 binary NPC/Monster templates in Servidor/Data/TMSrv/npc/*
- Servidor/Data/TMSrv/NPCGener.txt (Leader, Follower, Segment*Action)
- Servidor/Data/TMSrv/NpcJson/base_npc.json (schema sanity check)
- Servidor/Data/Common/Settings/titleLevel.json (player titles)
- Servidor/Source/Code/TMSrv/GetFunc.cpp (sm->Nick NPC subtitles & MobName comparisons)
- v769ClientRelease/Lang/PT/QuestStringTable.txt (NPC quest dialogues)
- Hardcoded PT/EN server dialogues & notices across Servidor/Source/Code/TMSrv/*.cpp

Emits UTF-8 TSV lines:
    KIND<TAB>KEY<TAB>ZH_VALUE
where KIND is one of: NAME, SUB, MSG, FMT.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
REPO_ROOT = SCRIPT_DIR.parent.parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from zh_cn_runtime_data import (
    BASE_ENTITY_NAMES_ZH,
    EXACT_MESSAGES_ZH,
    FMT_TEMPLATES_ZH,
    QUEST_STRING_TABLE_ZH,
    SUBTITLES_ZH,
)


def decode_legacy_bytes(raw: bytes) -> str:
    try:
        return raw.decode("utf-8")
    except UnicodeDecodeError:
        return raw.decode("cp1252", errors="replace")


def normalize_entity_key(raw_name: str) -> str:
    """Normalize an NPC/Monster template name to look up in BASE_ENTITY_NAMES_ZH."""
    s = raw_name.strip()
    s = s.rstrip("_@ ")
    s = s.replace("_", " ")
    s = re.sub(r"\s+", " ", s).strip()
    return s


def lookup_entity_zh(raw_name: str) -> str | None:
    if raw_name in BASE_ENTITY_NAMES_ZH:
        return BASE_ENTITY_NAMES_ZH[raw_name]
    norm = normalize_entity_key(raw_name)
    if norm in BASE_ENTITY_NAMES_ZH:
        return BASE_ENTITY_NAMES_ZH[norm]
    low = norm.lower()
    for k, v in BASE_ENTITY_NAMES_ZH.items():
        if k.lower() == low:
            return v
    return None


def scan_npc_binaries(repo_root: Path) -> list[tuple[str, str]]:
    """Return sorted (filename, raw_mob_name) for every binary file in Servidor/Data/TMSrv/npc/."""
    npc_dir = repo_root / "Servidor" / "Data" / "TMSrv" / "npc"
    out: list[tuple[str, str]] = []
    for entry in sorted(npc_dir.iterdir()):
        if not entry.is_file():
            continue
        if entry.suffix.lower() in {".rar", ".zip", ".7z", ".bak", ".txt", ".json"}:
            continue
        raw = entry.read_bytes()[:16]
        nul = raw.find(b"\x00")
        if nul != -1:
            raw = raw[:nul]
        mob_name = decode_legacy_bytes(raw).strip()
        out.append((entry.name, mob_name))
    return out


def scan_npc_gener(repo_root: Path) -> tuple[set[str], set[str]]:
    """Return (entity_names, segment_actions) from Servidor/Data/TMSrv/NPCGener.txt."""
    path = repo_root / "Servidor" / "Data" / "TMSrv" / "NPCGener.txt"
    text = decode_legacy_bytes(path.read_bytes())
    names: set[str] = set()
    actions: set[str] = set()
    for line in text.splitlines():
        s = line.strip()
        if s.startswith("Leader:") or s.startswith("Follower:"):
            v = s.split(":", 1)[1].strip()
            if v and v != "0":
                names.add(v)
        elif "Action:" in s and not s.startswith("//"):
            v = s.split("Action:", 1)[1].strip()
            if v and v != "0":
                actions.add(v)
    return names, actions


def scan_getfunc_npcs_and_subtitles(repo_root: Path) -> tuple[set[str], set[str]]:
    """Extract MobName comparisons and sm->Nick subtitles from GetFunc.cpp."""
    path = repo_root / "Servidor" / "Source" / "Code" / "TMSrv" / "GetFunc.cpp"
    text = decode_legacy_bytes(path.read_bytes())
    npcs: set[str] = set()
    subs: set[str] = set()
    for m in re.finditer(r'strcmp\s*\(\s*\(char\*\)\s*sm->MobName\s*,\s*"([^"]+)"\s*\)', text):
        npcs.add(m.group(1))
    for m in re.finditer(r'sprintf\s*\(\s*sm->Nick\s*,\s*"([^"]+)"\s*\)', text):
        subs.add(m.group(1))
    return npcs, subs


def scan_title_level_json(repo_root: Path) -> list[str]:
    path = repo_root / "Servidor" / "Data" / "Common" / "Settings" / "titleLevel.json"
    data = json.loads(path.read_text(encoding="utf-8"))
    conquista = data.get("CONQUISTA", {})
    return sorted(conquista.keys())


def build_runtime_tsv(repo_root: Path) -> tuple[str, dict[str, int]]:
    # Sanity-check base_npc.json exists and mentions MobName
    base_npc_path = repo_root / "Servidor" / "Data" / "TMSrv" / "NpcJson" / "base_npc.json"
    if not base_npc_path.is_file() or '"MobName"' not in base_npc_path.read_text(encoding="utf-8", errors="replace"):
        raise RuntimeError(f"Expected valid MobName schema in {base_npc_path}")

    # 1. Collect ALL entity names from npc/*, NPCGener.txt, GetFunc.cpp, and BASE_ENTITY_NAMES_ZH
    name_entries: dict[str, str] = {}
    missing_names: list[str] = []

    raw_entity_keys: set[str] = set(BASE_ENTITY_NAMES_ZH.keys())
    npc_bins = scan_npc_binaries(repo_root)
    for fname, mob_name in npc_bins:
        if mob_name:
            raw_entity_keys.add(mob_name)
        raw_entity_keys.add(fname)

    gener_names, gener_actions = scan_npc_gener(repo_root)
    raw_entity_keys.update(gener_names)

    getfunc_npcs, getfunc_subs = scan_getfunc_npcs_and_subtitles(repo_root)
    raw_entity_keys.update(getfunc_npcs)

    for raw_key in sorted(raw_entity_keys):
        zh = lookup_entity_zh(raw_key)
        if not zh:
            missing_names.append(raw_key)
            continue
        # Store exact key, space-normalized variant, and underscore-normalized variant
        clean_key = raw_key.replace("\t", " ").replace("\r", "").replace("\n", "").strip()
        if clean_key:
            name_entries[clean_key] = zh
        norm_key = normalize_entity_key(clean_key)
        if norm_key and norm_key not in name_entries:
            name_entries[norm_key] = zh

    if missing_names:
        raise ValueError(f"Untranslated NPC/Monster names ({len(missing_names)}): {missing_names[:20]}")

    # 2. Subtitles & player titles
    sub_entries: dict[str, str] = {}
    missing_subs: list[str] = []

    for sub in sorted(getfunc_subs):
        if sub not in SUBTITLES_ZH:
            missing_subs.append(sub)

    titles = scan_title_level_json(repo_root)
    for title in titles:
        if title not in SUBTITLES_ZH:
            missing_subs.append(title)

    if missing_subs:
        raise ValueError(f"Untranslated subtitles/titles: {missing_subs}")

    for k, v in sorted(SUBTITLES_ZH.items()):
        sub_entries[k] = v
        if k.startswith("_"):
            sub_entries[k[1:]] = v
        else:
            # Also map [TITLE] bracketed form used by /tab or title system
            if k.isupper() and len(k) >= 3:
                sub_entries[f"[{k}]"] = f"[{v}]"

    # 3. Exact messages (EXACT_MESSAGES_ZH + NPCGener actions + QuestStringTable PT originals)
    msg_entries: dict[str, str] = {}
    for k, v in EXACT_MESSAGES_ZH.items():
        clean_k = k.replace("\t", " ").replace("\r", "").replace("\n", "").strip()
        if clean_k:
            msg_entries[clean_k] = v

    for act in sorted(gener_actions):
        if act not in msg_entries and act.replace("_", " ") not in msg_entries:
            raise ValueError(f"Untranslated NPCGener action: {act!r}")

    # Also add QuestStringTable PT lines (with spaces and underscores) so any server SendSay
    # sending those legacy strings directly translates to crisp Chinese!
    pt_qst_path = repo_root / "v769ClientRelease" / "Lang" / "PT" / "QuestStringTable.txt"
    if pt_qst_path.is_file():
        qst_text = decode_legacy_bytes(pt_qst_path.read_bytes())
        for line in qst_text.splitlines():
            s = line.strip()
            if not s:
                continue
            m = re.match(r"^(\d+)[\t ]+(.*)$", s)
            if not m:
                continue
            qid = int(m.group(1))
            pt_raw = m.group(2).strip()
            zh_val = QUEST_STRING_TABLE_ZH.get(qid)
            if not zh_val or not pt_raw:
                continue
            pt_spaced = pt_raw.replace("_", " ").strip()
            if pt_spaced and pt_spaced not in msg_entries:
                msg_entries[pt_spaced] = zh_val
            if pt_raw != pt_spaced and pt_raw not in msg_entries:
                msg_entries[pt_raw] = zh_val

    # 4. Parameterized FMT templates
    fmt_entries: list[tuple[str, str]] = []
    seen_fmt: set[str] = set()
    for pat, zh in FMT_TEMPLATES_ZH:
        clean_pat = pat.replace("\t", " ").replace("\r", "").replace("\n", "").strip()
        clean_zh = zh.replace("\t", " ").replace("\r", "").replace("\n", "").strip()
        if clean_pat in seen_fmt:
            continue
        seen_fmt.add(clean_pat)
        fmt_entries.append((clean_pat, clean_zh))

    # Emit deterministic UTF-8 TSV
    lines: list[str] = [
        "# OpenWyd Simplified Chinese (zh-CN) Runtime Localization Dictionary",
        "# Generated by tools/i18n/build_zh_cn_runtime_dict.py - DO NOT EDIT BY HAND",
        "# Format: KIND<TAB>KEY<TAB>ZH_VALUE (KIND in NAME, SUB, MSG, FMT)",
    ]
    for k in sorted(name_entries.keys()):
        lines.append(f"NAME\t{k}\t{name_entries[k]}")
    for k in sorted(sub_entries.keys()):
        lines.append(f"SUB\t{k}\t{sub_entries[k]}")
    for k in sorted(msg_entries.keys()):
        lines.append(f"MSG\t{k}\t{msg_entries[k]}")
    for pat, zh in fmt_entries:
        lines.append(f"FMT\t{pat}\t{zh}")

    stats = {
        "npc_binary_files": len(npc_bins),
        "name_entries": len(name_entries),
        "sub_entries": len(sub_entries),
        "msg_entries": len(msg_entries),
        "fmt_entries": len(fmt_entries),
    }
    return "\n".join(lines) + "\n", stats


def main() -> int:
    parser = argparse.ArgumentParser(description="Build v769ClientRelease/UI/zh_cn_runtime.tsv")
    parser.add_argument("--check", action="store_true", help="Fail if output file differs from generated content")
    args = parser.parse_args()

    out_path = REPO_ROOT / "v769ClientRelease" / "UI" / "zh_cn_runtime.tsv"
    content, stats = build_runtime_tsv(REPO_ROOT)
    data = content.encode("utf-8")

    if args.check:
        if not out_path.is_file() or out_path.read_bytes() != data:
            print(f"[zh_cn_runtime] DRIFT detected in {out_path}", file=sys.stderr)
            return 1
        print(f"[zh_cn_runtime] OK: {stats}")
        return 0

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(data)
    print(f"[zh_cn_runtime] Wrote {out_path} ({len(data)} bytes): {stats}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
