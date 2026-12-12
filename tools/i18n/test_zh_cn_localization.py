#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Comprehensive unit tests for OpenWyd Simplified Chinese (zh-CN) localization."""

from __future__ import annotations

import json
import re
import struct
import sys
import unittest
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
REPO_ROOT = SCRIPT_DIR.parent.parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import build_zh_cn_localization as builder
from zh_cn_items import translate_item_name
from zh_cn_strdef import LANGUAGE_ZH, STRDEF_ZH
from zh_cn_uistring import EFFECT_STRING_ZH, EFFECT_SUBSTRING_ZH, UISTRING_ZH

PRINTF_SPEC_RE = re.compile(
    r"%(?:[-+0#]*)?(?:\d+|\*)?(?:\.(?:\d+|\*))?(?:I64|ll|hh|l|h|z)?[diuoxXfFeEgGaAcspn%]"
)
ALLOWED_LATIN_ITEM_TOKENS = {
    "Lv", "WYD", "PvP", "HP", "MP", "EXP", "II", "III", "IV", "VI", "VII", "VIII", "IX", "WP", "GM", "NPC"
}


class TestZhCnLocalization(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.artifacts = builder.generate_all_artifacts(REPO_ROOT)

    def test_base_get_sum_matches_c_signed_char_reference(self) -> None:
        # Verified against g++ Projects/TMProject/Basedef.cpp::BASE_GetSum
        buf = bytes((i * 73 + 19) & 0xFF for i in range(1024))
        self.assertEqual(builder.base_get_sum(buf), -4318)
        # Verify negative signed char division truncation toward zero
        self.assertEqual(builder.c_div_toward_zero(-1, 2), 0)
        self.assertEqual(builder.c_div_toward_zero(-5, 2), -2)
        self.assertEqual(builder.c_div_toward_zero(-6, 7), 0)
        self.assertEqual(builder.c_div_toward_zero(-7, 7), -1)
        self.assertEqual(builder.c_div_toward_zero(-2, 3), 0)

    def test_strdef_bin_format_roundtrip_and_printf_parity(self) -> None:
        path = REPO_ROOT / "v769ClientRelease" / "UI" / "strdef.bin"
        data = self.artifacts[path]
        self.assertEqual(len(data), 256_004)

        decoded = builder.decode_strdef_bin(data)
        self.assertEqual(decoded, STRDEF_ZH)

        # Verify against pristine upstream Lang/PT/strdef.bin
        pt_raw = (REPO_ROOT / "v769ClientRelease" / "Lang" / "PT" / "strdef.bin").read_bytes()
        for i in range(2000):
            slot = pt_raw[i * 128 : (i + 1) * 128].split(b"\x00", 1)[0]
            if not slot:
                continue
            pt_text = slot.decode("cp1252", errors="replace")
            self.assertIn(i, decoded, f"strdef[{i}] missing translation for {pt_text!r}")
            zh_text = decoded[i]
            self.assertLessEqual(len(zh_text.encode("utf-8")), 126)
            self.assertNotIn("\ufffd", zh_text)
            # Strip literal "% " (like "50% de" or "0% devido") before printf comparison
            pt_clean = re.sub(r"(\d)% ", r"\1pct ", pt_text)
            self.assertEqual(
                PRINTF_SPEC_RE.findall(pt_clean.replace("% d", "%d")),
                PRINTF_SPEC_RE.findall(zh_text),
                f"strdef[{i}] printf specifier mismatch: PT={pt_text!r} vs ZH={zh_text!r}",
            )

    def test_itemname_bin_roundtrip_and_full_coverage(self) -> None:
        root_bin = self.artifacts[REPO_ROOT / "v769ClientRelease" / "Itemname.bin"]
        ui_bin = self.artifacts[REPO_ROOT / "v769ClientRelease" / "UI" / "Itemname.bin"]
        self.assertEqual(root_bin, ui_bin)
        self.assertEqual(len(root_bin) % 68, 0)

        decoded = builder.decode_itemname_bin(root_bin)
        self.assertGreaterEqual(len(decoded), 3300)

        # Verify Warrior equipment (6100..6124 active IDs), Warrior skills (5460..5483), Transcendence books (6130..6134)
        for skill_id in range(5460, 5484):
            self.assertIn(skill_id, decoded, f"Missing Warrior skill {skill_id}")
        for equip_id in [6100, 6101, 6102, 6103, 6104, 6110, 6111, 6112, 6113, 6114, 6120, 6121, 6122, 6123, 6124]:
            self.assertIn(equip_id, decoded, f"Missing Warrior equip {equip_id}")
        for book_id in range(6130, 6135):
            self.assertIn(book_id, decoded, f"Missing Transcendence book {book_id}")

        self.assertEqual(decoded[45], "战士")
        self.assertEqual(decoded[6100], "战士精铁巨剑")
        self.assertEqual(decoded[6134], "战士超越技能书")

        # Verify all names <= 61 UTF-8 bytes, valid UTF-8, and zero untranslated Latin words
        for idx, name in decoded.items():
            self.assertLessEqual(len(name.encode("utf-8")), 61, f"Item[{idx}] too long: {name!r}")
            self.assertNotIn("\ufffd", name)
            bad = [w for w in re.findall(r"[A-Za-zÀ-ÿ]{2,}", name) if w not in ALLOWED_LATIN_ITEM_TOKENS]
            self.assertEqual(bad, [], f"Item[{idx}] has untranslated Latin token(s) {bad}: {name!r}")

    def test_uistring_zero_spaces_and_length_contract(self) -> None:
        raw = self.artifacts[REPO_ROOT / "v769ClientRelease" / "UI" / "UIString.txt"]
        text = raw.decode("utf-8")
        self.assertNotIn("\ufffd", text)
        parsed: dict[int, str] = {}
        for line in text.splitlines():
            self.assertTrue(line.strip())
            idx_s, val = line.split("\t", 1)
            idx = int(idx_s)
            self.assertTrue(0 <= idx < 500)
            self.assertFalse(any(ch.isspace() for ch in val), f"UIString[{idx}] has space: {val!r}")
            self.assertLess(len(val.encode("utf-8")), 63, f"UIString[{idx}] >= 63 bytes: {val!r}")
            parsed[idx] = val
        self.assertEqual(parsed[1], "连接")
        self.assertEqual(parsed[11], "创建")
        self.assertEqual(parsed[28], "力量")
        self.assertEqual(parsed[124], "普通")
        self.assertEqual(parsed[127], "公会")
        self.assertEqual(parsed[228], "等级")

    def test_effect_strings_and_sn_bin_and_minimap(self) -> None:
        eff = self.artifacts[REPO_ROOT / "v769ClientRelease" / "UI" / "EffectString.txt"].decode("utf-8").splitlines()
        self.assertEqual(len(eff), 51)
        for line in eff:
            self.assertFalse(any(ch.isspace() for ch in line))
            self.assertLessEqual(len(line.encode("utf-8")), 23)

        sub = self.artifacts[REPO_ROOT / "v769ClientRelease" / "UI" / "EffectSubString.txt"].decode("utf-8").splitlines()
        self.assertEqual(len(sub), 8)
        for line in sub:
            self.assertFalse(any(ch.isspace() for ch in line))
            self.assertLessEqual(len(line.encode("utf-8")), 23)

        sn = self.artifacts[REPO_ROOT / "v769ClientRelease" / "sn.bin"]
        self.assertEqual(len(sn), 143)
        counts = struct.unpack_from("<11i", sn, 99)
        self.assertEqual(counts[:2], (2, 3))
        self.assertEqual(sn[9:18].split(b"\x00", 1)[0].decode("utf-8"), "一区")
        self.assertEqual(sn[18:27].split(b"\x00", 1)[0].decode("utf-8"), "新手")

        mm = self.artifacts[REPO_ROOT / "v769ClientRelease" / "minimap.dat"]
        self.assertEqual(mm, self.artifacts[REPO_ROOT / "v769ClientRelease" / "UI" / "minimap.dat"])
        mm_lines = mm.decode("utf-8").splitlines()
        self.assertEqual(len(mm_lines), 124)
        for line in mm_lines:
            parts = line.split("\t")
            self.assertEqual(len(parts), 6)
            self.assertFalse(any(ch.isspace() for ch in parts[5]))
            self.assertLessEqual(len(parts[5].encode("utf-8")), 31)

    def test_quest_and_msg_text_line_contracts(self) -> None:
        hell = self.artifacts[REPO_ROOT / "v769ClientRelease" / "UI" / "hellStoredesc.txt"].decode("utf-8").splitlines()
        self.assertEqual(len(hell), 100)
        potal = self.artifacts[REPO_ROOT / "v769ClientRelease" / "UI" / "PotalPos.txt"].decode("utf-8").splitlines()
        self.assertEqual(len(potal), 60)
        qmsg = self.artifacts[REPO_ROOT / "v769ClientRelease" / "UI" / "QuestMessage.txt"].decode("utf-8").splitlines()
        self.assertEqual(len(qmsg), 36)
        for line in qmsg:
            self.assertEqual(line[10], " ", f"QuestMessage line must have space at index 10: {line!r}")

        for fn in ["chardesctrans.txt", "chardescfoema.txt", "chardescbeast.txt", "chardeschunter.txt", "chardescwarrior.txt"]:
            lines = self.artifacts[REPO_ROOT / "v769ClientRelease" / "UI" / fn].decode("utf-8").splitlines()
            self.assertGreaterEqual(len(lines), 6)
            for l in lines:
                self.assertEqual(l[6], " ", f"{fn} line missing 'RRGGBB ' prefix: {l!r}")

    def test_server_language_txt_and_seasons_json(self) -> None:
        raw = self.artifacts[REPO_ROOT / "Servidor" / "Data" / "TMSrv" / "Language.txt"]
        text = raw.decode("utf-8")
        self.assertNotIn("\ufffd", text)
        self.assertNotIn("\r", text)
        lines = text.splitlines()
        self.assertEqual(len(lines), 532)
        for line in lines:
            head, msg = line.split("\t", 1)
            idx_s, key = head.split()
            idx = int(idx_s)
            self.assertTrue(key.startswith("_"))
            self.assertTrue(1 <= len(msg.encode("utf-8")) <= 126, f"Language[{idx}] length invalid")
            self.assertEqual(msg, LANGUAGE_ZH[idx])

        seasons_raw = self.artifacts[REPO_ROOT / "Servidor" / "Data" / "TMSrv" / "Config" / "wydm_seasons.json"]
        seasons = json.loads(seasons_raw.decode("utf-8"))
        self.assertEqual(seasons["name"], "第1赛季：觉醒")
        self.assertEqual(seasons["seasonId"], 1)

    def test_all_generated_files_applied_and_valid_utf8(self) -> None:
        # Check --check returns 0 once applied on disk
        rc = builder.main(["--check"])
        self.assertEqual(rc, 0, "Run `python3 tools/i18n/build_zh_cn_localization.py --apply` to sync disk artifacts")


if __name__ == "__main__":
    unittest.main()
