#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Deterministic Simplified Chinese (zh-CN) localization builder for OpenWyd.

Usage:
    python3 tools/i18n/build_zh_cn_localization.py --apply
    python3 tools/i18n/build_zh_cn_localization.py --check
"""

from __future__ import annotations

import argparse
import json
import re
import struct
import sys
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
REPO_ROOT = SCRIPT_DIR.parent.parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from zh_cn_items import translate_item_name
from zh_cn_runtime_data import QUEST_STRING_TABLE_ZH
from zh_cn_strdef import LANGUAGE_ZH, STRDEF_ZH
from zh_cn_ui_texts import (
    CHARDESC_FILES_ZH,
    EXACT_ITEMHELP_ZH,
    HELLSTORE_DESC_ZH,
    MINIMAP_TARGET_ZH,
    MIXHELP_RECIPES_ZH,
    POTAL_POS_ZH,
    QUEST_CONTENTS_1_ZH,
    QUEST_CONTENTS_2_ZH,
    QUEST_CONTENTS_3_ZH,
    QUEST_CONTENTS_4_ZH,
    QUEST_SUBJECTS_ZH,
    SIMPLE_MSG_FILES_ZH,
    translate_help_line,
)
from zh_cn_uistring import (
    EFFECT_STRING_ZH,
    EFFECT_SUBSTRING_ZH,
    SERVER_NAMES_ZH,
    UISTRING_ZH,
)

CLIENT_DIR = REPO_ROOT / "v769ClientRelease"
PT_REF_DIR = CLIENT_DIR / "Lang" / "PT"
TMSRV_DATA_DIR = REPO_ROOT / "Servidor" / "Data" / "TMSrv"

STRDEF_SLOTS = 2000
STRDEF_SLOT_BYTES = 128
STRDEF_BODY_BYTES = STRDEF_SLOTS * STRDEF_SLOT_BYTES  # 256,000
STRDEF_TOTAL_BYTES = STRDEF_BODY_BYTES + 4            # 256,004
ITEMNAME_RECORD_BYTES = 68
SN_BIN_BYTES = 143
SN_SERVER_COUNTS = (2, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0)


def c_div_toward_zero(a: int, b: int) -> int:
    """Integer division matching C/C++ truncation toward zero."""
    if (a < 0) ^ (b < 0):
        return -((-a) // b) if a < 0 else -(a // (-b))
    return a // b


def base_get_sum(buf: bytes | bytearray) -> int:
    """Exact Python replica of Projects/TMProject/Basedef.cpp::BASE_GetSum."""
    s = 0
    for i, b in enumerate(buf):
        p = b - 256 if b >= 128 else b  # signed char promotion to int
        mod = i % 7
        if mod == 0:
            s += c_div_toward_zero(p, 2)
        if mod == 1:
            s += p ^ 0xFF
        if mod == 2:
            s += 3 * p
        if mod == 3:
            s += 2 * p
        if mod == 4:
            s -= c_div_toward_zero(p, 7)
        if mod == 5:
            s -= p
        else:
            s += c_div_toward_zero(p, 3)
        # Keep 32-bit signed int wraparound identical to C int
        s = ((s + 0x80000000) & 0xFFFFFFFF) - 0x80000000
    return s


def encode_strdef_bin(entries: dict[int, str]) -> bytes:
    """Encode 2000x128 UTF-8 strings XOR 0x5A + 4-byte BASE_GetSum checksum."""
    plain = bytearray(STRDEF_BODY_BYTES)
    for idx, text in sorted(entries.items()):
        if not (0 <= idx < STRDEF_SLOTS):
            raise ValueError(f"strdef index out of range: {idx}")
        encoded = text.encode("utf-8")
        if len(encoded) > 126:
            raise ValueError(f"strdef[{idx}] exceeds 126 UTF-8 bytes ({len(encoded)}): {text!r}")
        off = idx * STRDEF_SLOT_BYTES
        plain[off : off + len(encoded)] = encoded

    xored = bytes(b ^ 0x5A for b in plain)
    checksum = base_get_sum(xored)
    return xored + struct.pack("<i", checksum)


def decode_strdef_bin(data: bytes) -> dict[int, str]:
    """Decode strdef.bin verifying exact size and BASE_GetSum checksum (mirrors BASE_ReadMessageBin)."""
    if len(data) != STRDEF_TOTAL_BYTES:
        raise ValueError(f"strdef.bin size {len(data)} != {STRDEF_TOTAL_BYTES}")
    body = data[:STRDEF_BODY_BYTES]
    stored_sum = struct.unpack_from("<i", data, STRDEF_BODY_BYTES)[0]
    calc_sum = base_get_sum(body)
    if stored_sum != calc_sum:
        raise ValueError(f"strdef.bin checksum mismatch: stored={stored_sum}, calc={calc_sum}")
    plain = bytes(b ^ 0x5A for b in body)
    out: dict[int, str] = {}
    for i in range(STRDEF_SLOTS):
        slot = plain[i * STRDEF_SLOT_BYTES : (i + 1) * STRDEF_SLOT_BYTES].split(b"\x00", 1)[0]
        if slot:
            out[i] = slot.decode("utf-8")
    return out


def encode_itemname_record(item_id: int, zh_name: str) -> bytes:
    """Encode one 68-byte Itemname.bin record matching ReadItemName()."""
    raw = zh_name.encode("utf-8")
    if len(raw) > 61:
        raise ValueError(f"Itemname[{item_id}] exceeds 61 UTF-8 bytes ({len(raw)}): {zh_name!r}")
    buf = bytearray(64)
    buf[: len(raw)] = raw
    for j in range(62):
        buf[j] = (buf[j] + j) & 0xFF
    buf[62] = 0
    buf[63] = 0
    return struct.pack("<i", item_id) + bytes(buf)


def decode_itemname_bin(data: bytes) -> dict[int, str]:
    """Decode Itemname.bin matching ReadItemName()."""
    if len(data) % ITEMNAME_RECORD_BYTES != 0:
        raise ValueError(f"Itemname.bin size {len(data)} is not a multiple of {ITEMNAME_RECORD_BYTES}")
    out: dict[int, str] = {}
    for i in range(len(data) // ITEMNAME_RECORD_BYTES):
        idx = struct.unpack_from("<i", data, i * ITEMNAME_RECORD_BYTES)[0]
        buf = bytearray(data[i * ITEMNAME_RECORD_BYTES + 4 : (i + 1) * ITEMNAME_RECORD_BYTES])
        for j in range(62):
            buf[j] = (buf[j] - j) & 0xFF
        name = bytes(buf).split(b"\x00", 1)[0].decode("utf-8")
        if idx != -1:
            out[idx] = name
    return out


def load_upstream_items(repo_root: Path) -> dict[int, str]:
    """Load pristine upstream item names from Lang/PT/Itemname.bin + ItemList.csv."""
    items: dict[int, str] = {}
    pt_bin = repo_root / "v769ClientRelease" / "Lang" / "PT" / "Itemname.bin"
    raw_bin = pt_bin.read_bytes()
    for i in range(len(raw_bin) // ITEMNAME_RECORD_BYTES):
        idx = struct.unpack_from("<i", raw_bin, i * ITEMNAME_RECORD_BYTES)[0]
        buf = bytearray(raw_bin[i * ITEMNAME_RECORD_BYTES + 4 : (i + 1) * ITEMNAME_RECORD_BYTES])
        for j in range(62):
            buf[j] = (buf[j] - j) & 0xFF
        name = bytes(buf).split(b"\x00", 1)[0].decode("cp1252", errors="replace")
        if idx >= 0:
            items[idx] = name

    csv_path = repo_root / "Servidor" / "Data" / "TMSrv" / "ItemList.csv"
    with csv_path.open("r", encoding="latin1") as fp:
        for line in fp:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            parts = line.split(",")
            if len(parts) >= 2 and parts[0].isdigit():
                idx = int(parts[0])
                if 0 <= idx < 6500 and idx not in items:
                    items[idx] = parts[1].strip()
    return items


def build_uistring_bytes() -> bytes:
    lines: list[str] = []
    for idx in sorted(UISTRING_ZH):
        val = UISTRING_ZH[idx]
        if any(ch.isspace() for ch in val):
            raise ValueError(f"UIString[{idx}] contains whitespace: {val!r}")
        if len(val.encode("utf-8")) >= 63:
            raise ValueError(f"UIString[{idx}] >= 63 UTF-8 bytes: {val!r}")
        lines.append(f"{idx}\t{val}")
    return ("\n".join(lines) + "\n").encode("utf-8")


def build_effect_string_bytes() -> bytes:
    for i, val in enumerate(EFFECT_STRING_ZH, 1):
        if any(ch.isspace() for ch in val):
            raise ValueError(f"EffectString[{i}] contains whitespace: {val!r}")
        if len(val.encode("utf-8")) > 23:
            raise ValueError(f"EffectString[{i}] > 23 UTF-8 bytes: {val!r}")
    return ("\n".join(EFFECT_STRING_ZH) + "\n").encode("utf-8")


def build_effect_substring_bytes() -> bytes:
    for i, val in enumerate(EFFECT_SUBSTRING_ZH):
        if any(ch.isspace() for ch in val):
            raise ValueError(f"EffectSubString[{i}] contains whitespace: {val!r}")
        if len(val.encode("utf-8")) > 23:
            raise ValueError(f"EffectSubString[{i}] > 23 UTF-8 bytes: {val!r}")
    return ("\n".join(EFFECT_SUBSTRING_ZH) + "\n").encode("utf-8")


def build_sn_bin_bytes() -> bytes:
    buf = bytearray(99)
    for slot, name in SERVER_NAMES_ZH.items():
        if not (0 <= slot < 11):
            raise ValueError(f"sn.bin slot out of range: {slot}")
        raw = name.encode("utf-8")
        if len(raw) > 8:
            raise ValueError(f"sn.bin slot {slot} > 8 UTF-8 bytes: {name!r}")
        off = slot * 9
        buf[off : off + len(raw)] = raw
    counts = struct.pack("<11i", *SN_SERVER_COUNTS)
    result = bytes(buf) + counts
    assert len(result) == SN_BIN_BYTES
    return result


def build_itemname_bin_bytes(repo_root: Path) -> tuple[bytes, dict[int, str]]:
    upstream = load_upstream_items(repo_root)
    translated: dict[int, str] = {}
    records: list[bytes] = []
    for idx in sorted(upstream):
        zh = translate_item_name(idx, upstream[idx])
        translated[idx] = zh
        records.append(encode_itemname_record(idx, zh))
    return b"".join(records), translated


def build_minimap_dat_bytes(repo_root: Path) -> bytes:
    src = (repo_root / "v769ClientRelease" / "Lang" / "PT" / "minimap.dat").read_bytes()
    lines = src.decode("cp1252", errors="replace").splitlines()
    out_lines: list[str] = []
    for line in lines:
        parts = line.split()
        if len(parts) < 6:
            continue
        x, y, col, cx, cy, target = parts[0], parts[1], parts[2], parts[3], parts[4], parts[5]
        zh_target = MINIMAP_TARGET_ZH.get(target, target)
        if any(ch.isspace() for ch in zh_target):
            raise ValueError(f"minimap target contains whitespace: {zh_target!r}")
        if len(zh_target.encode("utf-8")) > 31:
            raise ValueError(f"minimap target > 31 UTF-8 bytes: {zh_target!r}")
        out_lines.append(f"{x}\t{y}\t{col}\t{cx}\t{cy}\t{zh_target}")
    return ("\n".join(out_lines) + "\n").encode("utf-8")


def build_mixhelp_dat_bytes(repo_root: Path) -> bytes:
    src = (repo_root / "v769ClientRelease" / "Lang" / "PT" / "Mixhelp.dat").read_bytes()
    lines = src.decode("cp1252", errors="replace").splitlines()
    out_lines: list[str] = []
    for i in range(0, len(lines), 10):
        header_parts = lines[i].split()
        if len(header_parts) < 3:
            continue
        raw_name, item_idx_s, icon_s = header_parts[0], header_parts[1], header_parts[2]
        item_idx = int(item_idx_s)
        if item_idx in MIXHELP_RECIPES_ZH:
            zh_name, help_lines = MIXHELP_RECIPES_ZH[item_idx]
        elif 10012 <= item_idx <= 10021:
            zh_name, help_lines = MIXHELP_RECIPES_ZH[10002]
        else:
            zh_name = translate_item_name(item_idx, raw_name)
            help_lines = []
            for j in range(1, 10):
                raw_l = lines[i + j] if i + j < len(lines) else "FFFFFFFF "
                prefix = raw_l[:8] if len(raw_l) >= 8 else "FFFFFFFF"
                body = raw_l[9:] if len(raw_l) > 9 else ""
                tr = translate_help_line(body)
                help_lines.append(f"{prefix} {tr}")
        zh_name_nospace = re.sub(r"\s+", "_", zh_name)
        out_lines.append(f"{zh_name_nospace} {item_idx} {icon_s}")
        for hl in help_lines[:9]:
            out_lines.append(hl)
    return ("\n".join(out_lines) + "\n").encode("utf-8")


def build_itemhelp_dat_bytes(repo_root: Path, item_names_zh: dict[int, str]) -> bytes:
    src = (repo_root / "v769ClientRelease" / "Lang" / "PT" / "itemhelp.dat").read_bytes()
    lines = src.decode("cp1252", errors="replace").splitlines()
    blocks: dict[int, list[str]] = {}
    i = 0
    while i + 9 < len(lines):
        head = lines[i].strip()
        if not head.isdigit():
            i += 1
            continue
        idx = int(head)
        if idx in EXACT_ITEMHELP_ZH:
            blocks[idx] = list(EXACT_ITEMHELP_ZH[idx])
        else:
            zh_name = item_names_zh.get(idx, "")
            block_lines: list[str] = []
            for j in range(1, 10):
                raw_l = lines[i + j]
                prefix = raw_l[:8] if len(raw_l) >= 8 and re.fullmatch(r"[0-9A-Fa-f]{8}", raw_l[:8]) else "FFFFFFFF"
                body = raw_l[9:] if len(raw_l) > 9 else ""
                tr = translate_help_line(body, zh_name)
                block_lines.append(f"{prefix} {tr}" if tr else f"{prefix} ")
            # Ensure block isn't completely blank if upstream had text
            if zh_name and all(not l[9:].strip() for l in block_lines):
                block_lines[0] = f"FFFFFFFF {zh_name}"
            blocks[idx] = block_lines
        i += 10

    # Ensure all Warrior & Transcendence exact tooltips are present
    for idx, blines in EXACT_ITEMHELP_ZH.items():
        blocks[idx] = list(blines)

    out_lines: list[str] = []
    for idx in sorted(blocks):
        out_lines.append(str(idx))
        for bl in blocks[idx][:9]:
            out_lines.append(bl)
    return ("\n".join(out_lines) + "\n").encode("utf-8")


def build_quest_string_table_bytes(repo_root: Path) -> bytes:
    src = (repo_root / "v769ClientRelease" / "Lang" / "PT" / "QuestStringTable.txt").read_bytes()
    lines = src.decode("cp1252", errors="replace").splitlines()
    out_lines: list[str] = []
    for line in lines:
        s = line.strip()
        if not s:
            continue
        m = re.match(r"^(\d+)[\t ]+(.*)$", s)
        if not m:
            continue
        qid = int(m.group(1))
        raw_text = m.group(2)
        tr = QUEST_STRING_TABLE_ZH.get(qid) or translate_help_line(raw_text)
        if not tr:
            tr = f"任务提示{qid}"
        tr_clean = re.sub(r"\s+", "_", tr.strip())
        out_lines.append(f"{qid}\t{tr_clean}")
    return ("\n".join(out_lines) + "\n").encode("utf-8")


def build_language_txt_bytes(repo_root: Path) -> bytes:
    lang_path = repo_root / "Servidor" / "Data" / "TMSrv" / "Language.txt"
    raw = lang_path.read_bytes()
    # Decode safely whether currently CP-1252 or already UTF-8 (idempotent!)
    try:
        text = raw.decode("utf-8")
    except UnicodeDecodeError:
        text = raw.decode("cp1252", errors="replace")

    out_lines: list[str] = []
    for line in text.splitlines():
        if not line.strip():
            continue
        if "\t" not in line:
            out_lines.append(line)
            continue
        head, _orig_msg = line.split("\t", 1)
        tokens = head.split()
        idx = int(tokens[0])
        key = tokens[1]
        if idx not in LANGUAGE_ZH:
            raise KeyError(f"Missing zh-CN translation for Language.txt index {idx} ({key})")
        zh = LANGUAGE_ZH[idx]
        if not (1 <= len(zh.encode("utf-8")) <= 126):
            raise ValueError(f"Language.txt[{idx}] byte length out of range 1..126: {zh!r}")
        out_lines.append(f"{idx} {key}\t{zh}")
    return ("\n".join(out_lines) + "\n").encode("utf-8")


def build_wydm_seasons_json_bytes(repo_root: Path) -> bytes:
    seasons_path = repo_root / "Servidor" / "Data" / "TMSrv" / "Config" / "wydm_seasons.json"
    raw = seasons_path.read_text(encoding="utf-8")
    data = json.loads(raw)
    data["name"] = "第1赛季：觉醒"
    # Replace only the "name" value cleanly to keep compact aligned JSON readability
    updated = re.sub(
        r'("name"\s*:\s*)"[^"]*"',
        r'\1"第1赛季：觉醒"',
        raw,
        count=1,
    )
    # Sanity-check parsed JSON matches
    assert json.loads(updated)["name"] == "第1赛季：觉醒"
    return updated.encode("utf-8")


def generate_all_artifacts(repo_root: Path = REPO_ROOT) -> dict[Path, bytes]:
    """Compute exact expected bytes for every localized file in the repository."""
    client = repo_root / "v769ClientRelease"
    ui = client / "UI"

    itemname_bytes, item_names_zh = build_itemname_bin_bytes(repo_root)
    minimap_bytes = build_minimap_dat_bytes(repo_root)
    mixhelp_bytes = build_mixhelp_dat_bytes(repo_root)
    itemhelp_bytes = build_itemhelp_dat_bytes(repo_root, item_names_zh)

    artifacts: dict[Path, bytes] = {
        ui / "UIString.txt": build_uistring_bytes(),
        ui / "strdef.bin": encode_strdef_bin(STRDEF_ZH),
        client / "Itemname.bin": itemname_bytes,
        ui / "Itemname.bin": itemname_bytes,
        client / "sn.bin": build_sn_bin_bytes(),
        ui / "EffectString.txt": build_effect_string_bytes(),
        ui / "EffectSubString.txt": build_effect_substring_bytes(),
        client / "minimap.dat": minimap_bytes,
        ui / "minimap.dat": minimap_bytes,
        ui / "PotalPos.txt": ("\n".join(POTAL_POS_ZH) + "\n").encode("utf-8"),
        ui / "hellStoredesc.txt": ("\n".join(HELLSTORE_DESC_ZH) + "\n").encode("utf-8"),
        ui / "QuestContents.txt": ("\n".join(QUEST_CONTENTS_1_ZH) + "\n").encode("utf-8"),
        ui / "QuestContents2.txt": ("\n".join(QUEST_CONTENTS_2_ZH) + "\n").encode("utf-8"),
        ui / "QuestContents3.txt": ("\n".join(QUEST_CONTENTS_3_ZH) + "\n").encode("utf-8"),
        ui / "QuestContents4.txt": ("\n".join(QUEST_CONTENTS_4_ZH) + "\n").encode("utf-8"),
        ui / "QuestStringTable.txt": build_quest_string_table_bytes(repo_root),
        client / "Mixhelp.dat": mixhelp_bytes,
        ui / "Mixhelp.dat": mixhelp_bytes,
        client / "itemhelp.dat": itemhelp_bytes,
        ui / "itemhelp.dat": itemhelp_bytes,
        repo_root / "Servidor" / "Data" / "TMSrv" / "Language.txt": build_language_txt_bytes(repo_root),
        repo_root / "Servidor" / "Data" / "TMSrv" / "Config" / "wydm_seasons.json": build_wydm_seasons_json_bytes(repo_root),
    }

    for rel, lines in CHARDESC_FILES_ZH.items():
        artifacts[client / rel] = ("\n".join(lines) + "\n").encode("utf-8")
    for rel, lines in SIMPLE_MSG_FILES_ZH.items():
        artifacts[client / rel] = ("\n".join(lines) + "\n").encode("utf-8")
    for rel, lines in QUEST_SUBJECTS_ZH.items():
        artifacts[client / rel] = ("\n".join(lines) + "\n").encode("utf-8")

    return artifacts


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Build/verify zh-CN localization for OpenWyd")
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--apply", action="store_true", help="Write all zh-CN localization files")
    group.add_argument("--check", action="store_true", help="Verify all zh-CN localization files are up to date")
    args = parser.parse_args(argv)

    artifacts = generate_all_artifacts(REPO_ROOT)

    if args.apply:
        for path, data in sorted(artifacts.items()):
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        print(f"Applied zh-CN localization to {len(artifacts)} files.")
        return 0

    mismatches: list[str] = []
    for path, expected in sorted(artifacts.items()):
        rel = path.relative_to(REPO_ROOT)
        if not path.exists():
            mismatches.append(f"MISSING: {rel}")
        elif path.read_bytes() != expected:
            mismatches.append(f"DRIFT:   {rel}")

    if mismatches:
        print("zh-CN localization check FAILED:")
        for m in mismatches:
            print(" ", m)
        return 1

    print(f"zh-CN localization check PASSED ({len(artifacts)} files verified byte-for-byte).")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
