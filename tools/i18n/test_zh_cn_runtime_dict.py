#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Unit tests for the zh-CN runtime localization dictionary generator & output."""

from __future__ import annotations

import re
import sys
import unittest
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
REPO_ROOT = SCRIPT_DIR.parent.parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import build_zh_cn_runtime_dict as builder
from zh_cn_runtime_data import QUEST_STRING_TABLE_ZH

PLACEHOLDER_RE = re.compile(r"\{(\d+)\}")
CJK_RE = re.compile(r"[\u4e00-\u9fff]")


class TestZhCnRuntimeDict(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.tsv_text, cls.stats = builder.build_runtime_tsv(REPO_ROOT)
        cls.tables: dict[str, dict[str, str]] = {"NAME": {}, "SUB": {}, "MSG": {}, "FMT": {}}
        for line in cls.tsv_text.splitlines():
            if not line or line.startswith("#"):
                continue
            parts = line.split("\t")
            assert len(parts) == 3, f"Malformed TSV line: {line!r}"
            kind, key, val = parts
            cls.tables[kind][key] = val

    def test_all_npc_binaries_covered_with_cjk(self) -> None:
        bins = builder.scan_npc_binaries(REPO_ROOT)
        self.assertGreaterEqual(len(bins), 675)
        for fname, mob_name in bins:
            for candidate in (fname, mob_name):
                if not candidate:
                    continue
                zh = self.tables["NAME"].get(candidate) or builder.lookup_entity_zh(candidate)
                self.assertIsNotNone(zh, f"Missing NAME translation for {candidate!r} (file={fname})")
                assert zh is not None
                self.assertTrue(CJK_RE.search(zh), f"Translation for {candidate!r} lacks CJK: {zh!r}")
                self.assertNotIn("\ufffd", zh)

    def test_all_npc_gener_entities_and_actions_covered(self) -> None:
        names, actions = builder.scan_npc_gener(REPO_ROOT)
        self.assertGreater(len(names), 500)
        for name in names:
            zh = self.tables["NAME"].get(name) or builder.lookup_entity_zh(name)
            self.assertIsNotNone(zh, f"Missing NPCGener entity translation: {name!r}")
        for act in actions:
            zh = self.tables["MSG"].get(act) or self.tables["MSG"].get(act.replace("_", " "))
            self.assertIsNotNone(zh, f"Missing NPCGener action translation: {act!r}")
            assert zh is not None
            self.assertTrue(CJK_RE.search(zh), f"NPCGener action lacks CJK: {zh!r}")

    def test_all_getfunc_npcs_subtitles_and_titles_covered(self) -> None:
        npcs, subs = builder.scan_getfunc_npcs_and_subtitles(REPO_ROOT)
        self.assertGreaterEqual(len(npcs), 20)
        self.assertGreaterEqual(len(subs), 18)
        for npc in npcs:
            self.assertIn(npc, self.tables["NAME"], f"Missing GetFunc NPC: {npc!r}")
        for sub in subs:
            self.assertIn(sub, self.tables["SUB"], f"Missing GetFunc subtitle: {sub!r}")
            self.assertTrue(CJK_RE.search(self.tables["SUB"][sub]))

        titles = builder.scan_title_level_json(REPO_ROOT)
        self.assertGreaterEqual(len(titles), 10)
        for title in titles:
            self.assertIn(title, self.tables["SUB"], f"Missing titleLevel.json title: {title!r}")
            self.assertTrue(CJK_RE.search(self.tables["SUB"][title]))

    def test_fmt_placeholder_parity_and_valid_utf8(self) -> None:
        self.assertGreaterEqual(len(self.tables["FMT"]), 70)
        for pat, zh in self.tables["FMT"].items():
            pat_ids = set(PLACEHOLDER_RE.findall(pat))
            zh_ids = set(PLACEHOLDER_RE.findall(zh))
            self.assertTrue(
                zh_ids.issubset(pat_ids),
                f"FMT placeholder mismatch: pat={pat!r} ({pat_ids}) vs zh={zh!r} ({zh_ids})",
            )
            self.assertTrue(CJK_RE.search(zh), f"FMT translation lacks CJK: {zh!r}")
            self.assertNotIn("\ufffd", zh)

    def test_all_quest_string_table_entries_natural_zh(self) -> None:
        pt_qst = (REPO_ROOT / "v769ClientRelease" / "Lang" / "PT" / "QuestStringTable.txt").read_text(
            encoding="cp1252", errors="replace"
        )
        for line in pt_qst.splitlines():
            m = re.match(r"^(\d+)[\t ]+(.*)$", line.strip())
            if not m:
                continue
            qid = int(m.group(1))
            self.assertIn(qid, QUEST_STRING_TABLE_ZH, f"Missing QuestStringTable entry {qid}")
            zh = QUEST_STRING_TABLE_ZH[qid]
            self.assertTrue(CJK_RE.search(zh), f"QuestStringTable[{qid}] lacks CJK: {zh!r}")
            self.assertNotIn("任务提示", zh)

    def test_on_disk_tsv_matches_generator_and_preload_manifest(self) -> None:
        tsv_path = REPO_ROOT / "v769ClientRelease" / "UI" / "zh_cn_runtime.tsv"
        self.assertTrue(tsv_path.is_file(), "v769ClientRelease/UI/zh_cn_runtime.tsv must exist")
        self.assertEqual(tsv_path.read_text(encoding="utf-8"), self.tsv_text)

        manifest = (
            REPO_ROOT / "webclient" / "client-wasm" / "config" / "startup-preload-manifest.txt"
        ).read_text(encoding="utf-8")
        self.assertIn("v769ClientRelease/UI/zh_cn_runtime.tsv@/UI/zh_cn_runtime.tsv", manifest)


if __name__ == "__main__":
    unittest.main()
