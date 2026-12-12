#!/usr/bin/env python3
"""Unit tests for tools/data/build_wydm_tables.py (Phase 09 Task 1)."""

from __future__ import annotations

import shutil
import struct
import tempfile
import unittest
from pathlib import Path

from tools.data import build_wydm_tables as bwt

REPO_ROOT = Path(__file__).resolve().parents[2]


def _write_synthetic_repo(root: Path) -> None:
    """Create a minimal valid 7.69-shaped data tree for isolated tests."""
    (root / "Servidor/Data/Common").mkdir(parents=True, exist_ok=True)
    (root / "Servidor/Data/TMSrv").mkdir(parents=True, exist_ok=True)
    (root / "Servidor/Data/DBSrv").mkdir(parents=True, exist_ok=True)
    (root / "v769ClientRelease").mkdir(parents=True, exist_ok=True)

    # Copy ItemEffect.h so effect name parsing uses real 7.69 constants
    shutil.copy2(
        REPO_ROOT / "Servidor/Data/Common/ItemEffect.h",
        root / "Servidor/Data/Common/ItemEffect.h",
    )

    # Minimal ItemList.csv with two existing 7.69 items (ID 1 and ID 861)
    base_item_csv = (
        "1,TransKnight,0.0,0.0.0.0.0,0,0,1,0,0,EF_CLASS,1,EF_RANGE,1\n"
        "861,Adaga,863.0,0.0.0.0.0,45,200,192,2691,0,EF_CLASS,255,EF_GRID,0,EF_DAMAGE,2\n"
    )
    (root / "Servidor/Data/Common/ItemList.csv").write_text(base_item_csv, encoding="latin1")
    (root / "Servidor/Data/TMSrv/ItemList.csv").write_text(base_item_csv, encoding="latin1")

    # Server ItemList.bin: 6500 * 140 + 4 bytes (XOR 0x5A)
    srv_items = bytearray(bwt.MAX_ITEMLIST * bwt.SERVER_ITEM_RECORD_SIZE + 4)
    srv_items[140:280] = struct.pack(
        "<64s8h24hi4h",
        b"TransKnight",
        0, 0, 0, 0, 0, 0, 0, 0,
        18, 1, 27, 1, *([0] * 20),
        0, 0, 1, 0, 0,
    )
    srv_enc = bwt.xor5a(bytes(srv_items[:-4])) + b"\x00\x00\x00\x00"
    (root / "Servidor/Data/Common/ItemList.bin").write_bytes(srv_enc)
    (root / "Servidor/Data/DBSrv/ItemList.bin").write_bytes(srv_enc)

    # Client ItemList.bin: 6500 * 164 + 4 bytes (XOR 0x5A)
    cli_items = bytearray(bwt.MAX_ITEMLIST * bwt.CLIENT_ITEM_RECORD_SIZE + 4)
    cli_items[164:328] = struct.pack(
        "<64s8h24hihhi2hi4h4H",
        b"Transknight",
        0, 0, 0, 0, 0, 0, 0, 0,
        18, 1, 27, 1, *([255, 0] * 10),
        0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0,
    )
    cli_enc = bwt.xor5a(bytes(cli_items[:-4])) + b"\x00\x00\x00\x00"
    (root / "v769ClientRelease/ItemList.bin").write_bytes(cli_enc)

    # SkillData.csv with existing 7.69 slots 0, 96..102 (Sephira), and empty 103..150
    skill_lines = [
        "0,24,3,15,3,5,4,5,0,0,0,0,0,10.0.0.10.0.0.0.0,10.0.0.10.0.0.0.0,4,0,1,13,0,3,0,1,Giro_da_Furia",
        "96,75,0,60,3,4,0,0,0,0,39,5,15,23.0.0.24.0.0.0.0,20.0.0.8.0.0.0.0,0,0,0,13,1,0,0,0,Poder_Superior",
        "97,0,4,0,4,13,2,2000,0,0,0,0,0,24.0.0.24.0.0.0.0,24.0.0.24.0.0.0.0,1,0,1,13,0,1,0,0,Canhao_Guardiao",
        "98,36,6,42,6,8,0,0,0,0,0,0,1,9.0.0.16.0.0.0.0,6.0.0.7.0.0.0.0,0,0,1,1,0,0,0,0,Muro_de_Espinhos",
        "99,35,0,0,0,0,0,0,0,0,0,0,0,24.0.0.24.0.0.0.0,24.0.0.24.0.0.0.0,0,0,0,1,0,0,0,0,Ressureicao",
        "100,40,0,0,0,0,0,0,0,0,20,0,0,2.0.0.2.0.0.0.0,2.0.0.2.0.0.0.0,0,0,0,0,0,0,1,0,Concentracao",
        "101,39,0,0,0,0,0,0,0,0,0,0,0,24.0.0.24.0.0.0.0,24.0.0.24.0.0.0.0,0,0,0,0,0,0,1,0,Forca_Espectral",
        "102,0,0,75,1200,1,0,0,0,0,29,5,60,24.0.0.24.0.0.0.0,24.0.0.24.0.0.0.0,0,0,0,1,0,0,0,0,Limite_da_Alma",
        "103,0,0,0,0,0,0,0,0,0,0,0,0,0.0.0.0.0.0.0.0,0.0.0.0.0.0.0.0,0,0,0,0,0,0,0,0,(null)",
    ]
    for slot in range(104, 151):
        skill_lines.append(
            f"{slot},0,0,0,0,0,0,0,0,0,0,0,0,0.0.0.0.0.0.0.0,0.0.0.0.0.0.0.0,0,0,0,0,0,0,0,0,Nova skill"
        )
    skill_csv = "\n".join(skill_lines) + "\n"
    (root / "Servidor/Data/Common/skilldata.csv").write_text(skill_csv, encoding="latin1")
    (root / "Servidor/Data/TMSrv/skilldata.csv").write_text(skill_csv, encoding="latin1")

    # Client SkillData.bin: 248 * 104 + 4 bytes (XOR 0x5A)
    cli_skills = bytearray(bwt.MAX_SKILLINDEX * bwt.CLIENT_SKILL_RECORD_SIZE + 4)
    # Populate Sephira 96..102 with non-zero SkillPoint/Mana/SkillIndex
    for idx in range(96, 103):
        rec = struct.pack(
            "<12i8s8s10i",
            40, 0, 50, 3, 4, 0, 0, 0, 0, 0, 0, 0,
            bytes([24, 0, 0, 24, 0, 0, 0, 0]),
            bytes([24, 0, 0, 24, 0, 0, 0, 0]),
            0, 0, 0, 1, 0, 0, 0, 0,
            idx + 1, 0,
        )
        cli_skills[idx * 104 : (idx + 1) * 104] = rec
    cli_skill_enc = bwt.xor5a(bytes(cli_skills[:-4])) + b"\x00\x00\x00\x00"
    (root / "v769ClientRelease/SkillData.bin").write_bytes(cli_skill_enc)


class TestBuildWydmTables(unittest.TestCase):
    def test_record_sizes_and_pack_unpack_parity(self) -> None:
        self.assertEqual(bwt.SERVER_ITEM_RECORD_SIZE, 140)
        self.assertEqual(bwt.CLIENT_ITEM_RECORD_SIZE, 164)
        self.assertEqual(bwt.CLIENT_SKILL_RECORD_SIZE, 104)
        self.assertEqual(bwt.MAX_ITEMLIST, 6500)
        self.assertEqual(bwt.MAX_SKILLINDEX, 248)
        self.assertEqual(bwt.EF_CLASS_WARRIOR, 0x10)

        for item in bwt.WARRIOR_ITEMS:
            srv_rec = bwt.pack_server_item_record(item)
            cli_rec = bwt.pack_client_item_record(item)
            self.assertEqual(len(srv_rec), 140)
            self.assertEqual(len(cli_rec), 164)

            srv_unp = bwt.unpack_server_item_record(srv_rec)
            cli_unp = bwt.unpack_client_item_record(cli_rec)
            self.assertEqual(srv_unp["name"], item.name)
            self.assertEqual(cli_unp["name"], item.name)
            self.assertEqual(srv_unp["n_pos"], item.n_pos)
            self.assertEqual(cli_unp["n_pos"], item.n_pos)
            self.assertEqual(srv_unp["ef_class"], 0x10)
            self.assertEqual(cli_unp["ef_class"], 0x10)

        for skill in bwt.WARRIOR_SKILLS:
            rec = bwt.pack_client_skill_record(skill)
            self.assertEqual(len(rec), 104)
            unp = bwt.unpack_client_skill_record(rec)
            self.assertEqual(unp["skill_point"], skill.skill_point)
            self.assertEqual(unp["mana_spent"], skill.mana_spent)
            self.assertEqual(unp["delay"], skill.delay)
            self.assertEqual(unp["range"], skill.range)
            self.assertEqual(unp["skill_index"], skill.skill_id + 1)

    def test_warrior_item_definitions_cover_tiers_and_ef_class(self) -> None:
        ids = [item.item_id for item in bwt.WARRIOR_ITEMS]
        self.assertEqual(len(ids), len(set(ids)), "Duplicate Warrior item IDs")
        self.assertIn(45, ids, "Warrior face ID 45 must be present")
        for item in bwt.WARRIOR_ITEMS:
            self.assertGreater(item.item_id, 0)
            self.assertLess(item.item_id, bwt.MAX_ITEMLIST)
            self.assertLess(len(item.name.encode("latin1")), 64)
            effects = dict(item.effects)
            self.assertEqual(effects.get("EF_CLASS"), 0x10)

        # Must cover starter, mid-tier, and endgame weapons (nPos=64) and armor (nPos in 2,4,8,16,32)
        weapons = [it for it in bwt.WARRIOR_ITEMS if it.n_pos == 64]
        armors = [it for it in bwt.WARRIOR_ITEMS if it.n_pos in (2, 4, 8, 16, 32)]
        self.assertGreaterEqual(len(weapons), 3, "Need starter, mid-tier, and endgame Warrior weapons")
        self.assertGreaterEqual(len(armors), 12, "Need starter, mid-tier, and endgame Warrior armor sets")

        # Must cover all 24 Warrior skill-icon ItemList entries (5460..5483) without Rune/Celestial collisions
        self.assertEqual(len(bwt.WARRIOR_SKILL_ITEMS), 24)
        for bit, sk_item in enumerate(bwt.WARRIOR_SKILL_ITEMS):
            self.assertEqual(sk_item.item_id, bwt.WARRIOR_SKILL_ITEM_START + bit)
            self.assertEqual(sk_item.mesh, -1)
            self.assertEqual(sk_item.texture, bwt.WARRIOR_BASE_SKILL_START + bit)
            self.assertEqual(sk_item.name, bwt.WARRIOR_SKILLS[bit].name)
            self.assertEqual(dict(sk_item.effects).get("EF_CLASS"), 0x10)
            self.assertNotIn(sk_item.item_id, range(5110, 5138))
            self.assertNotIn(sk_item.item_id, range(5400, 5460))

    def test_transcendence_book_definitions_and_pack_unpack_parity(self) -> None:
        expected = [
            (6130, "Book_TK_Transcendence", 0x01),
            (6131, "Book_FM_Transcendence", 0x02),
            (6132, "Book_BM_Transcendence", 0x04),
            (6133, "Book_HT_Transcendence", 0x08),
            (6134, "Book_WR_Transcendence", 0x10),
        ]
        self.assertEqual(len(bwt.TRANSCENDENCE_BOOK_ITEMS), 5)
        warrior_ids = {item.item_id for item in bwt.WARRIOR_ITEMS}
        for spec, (exp_id, exp_name, exp_class) in zip(bwt.TRANSCENDENCE_BOOK_ITEMS, expected):
            self.assertEqual(spec.item_id, exp_id)
            self.assertEqual(spec.name, exp_name)
            self.assertNotIn(spec.item_id, warrior_ids)
            self.assertGreater(spec.mesh, 0)
            self.assertEqual(spec.texture, 0)
            self.assertEqual(spec.n_pos, 0)
            effects = dict(spec.effects)
            self.assertEqual(effects.get("EF_CLASS"), exp_class)
            self.assertEqual(effects.get("EF_VOLATILE"), 32)

            srv_rec = bwt.pack_server_item_record(spec)
            cli_rec = bwt.pack_client_item_record(spec)
            self.assertEqual(len(srv_rec), 140)
            self.assertEqual(len(cli_rec), 164)

            srv_unp = bwt.unpack_server_item_record(srv_rec)
            cli_unp = bwt.unpack_client_item_record(cli_rec)
            self.assertEqual(srv_unp["name"], exp_name)
            self.assertEqual(cli_unp["name"], exp_name)
            self.assertEqual(srv_unp["ef_class"], exp_class)
            self.assertEqual(cli_unp["ef_class"], exp_class)
            self.assertIn((bwt.EFFECT_NAME_TO_ID["EF_VOLATILE"], 32), srv_unp["effects"])
            self.assertIn((bwt.EFFECT_NAME_TO_ID["EF_VOLATILE"], 32), cli_unp["effects"])

    def test_warrior_skills_cover_24_slots_without_sephira_collision(self) -> None:
        self.assertEqual(len(bwt.WARRIOR_SKILLS), 24)
        self.assertEqual(bwt.WARRIOR_BASE_SKILL_START % 24, 0)
        ids = [s.skill_id for s in bwt.WARRIOR_SKILLS]
        expected_ids = list(range(bwt.WARRIOR_BASE_SKILL_START, bwt.WARRIOR_BASE_SKILL_START + 24))
        self.assertEqual(ids, expected_ids)
        # Strictly zero overlap with 7.69 Sephira (96..102) or Celestial (200..247)
        for sid in ids:
            self.assertNotIn(sid, range(96, 103))
            self.assertLess(sid, 200)
            self.assertLess(sid, bwt.MAX_SKILLINDEX)

    def test_apply_and_check_idempotent_on_synthetic_repo(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            _write_synthetic_repo(root)

            ok_before, errors_before = bwt.check_tables(root)
            self.assertFalse(ok_before)
            self.assertGreater(len(errors_before), 0)

            bwt.apply_tables(root)

            ok_after, errors_after = bwt.check_tables(root)
            self.assertTrue(ok_after, f"check_tables failed after apply: {errors_after}")

            # Verify binary file widths strictly preserved
            self.assertEqual(
                (root / "Servidor/Data/Common/ItemList.bin").stat().st_size,
                bwt.MAX_ITEMLIST * 140 + 4,
            )
            self.assertEqual(
                (root / "Servidor/Data/DBSrv/ItemList.bin").stat().st_size,
                bwt.MAX_ITEMLIST * 140 + 4,
            )
            self.assertEqual(
                (root / "v769ClientRelease/ItemList.bin").stat().st_size,
                bwt.MAX_ITEMLIST * 164 + 4,
            )
            self.assertEqual(
                (root / "v769ClientRelease/SkillData.bin").stat().st_size,
                bwt.MAX_SKILLINDEX * 104 + 4,
            )

            # Verify Sephira 96..102 untouched in skilldata.csv
            csv_text = (root / "Servidor/Data/Common/skilldata.csv").read_text(encoding="latin1")
            self.assertIn("96,75,0,60,3,4,", csv_text)
            self.assertIn("102,0,0,75,1200,1,", csv_text)

            # Verify Transcendence Skill Books 6130..6134 synchronized in CSV + 140B server BIN + 164B client BIN
            item_csv_text = (root / "Servidor/Data/Common/ItemList.csv").read_text(encoding="latin1")
            srv_dec = bwt.xor5a((root / "Servidor/Data/Common/ItemList.bin").read_bytes()[:-4])
            cli_dec = bwt.xor5a((root / "v769ClientRelease/ItemList.bin").read_bytes()[:-4])
            for book_id, book_name, ef_class in (
                (6130, "Book_TK_Transcendence", 0x01),
                (6131, "Book_FM_Transcendence", 0x02),
                (6132, "Book_BM_Transcendence", 0x04),
                (6133, "Book_HT_Transcendence", 0x08),
                (6134, "Book_WR_Transcendence", 0x10),
            ):
                self.assertIn(f"{book_id},{book_name},", item_csv_text)
                srv_unp = bwt.unpack_server_item_record(srv_dec[book_id * 140 : (book_id + 1) * 140])
                cli_unp = bwt.unpack_client_item_record(cli_dec[book_id * 164 : (book_id + 1) * 164])
                self.assertEqual(srv_unp["name"], book_name)
                self.assertEqual(cli_unp["name"], book_name)
                self.assertEqual(srv_unp["ef_class"], ef_class)
                self.assertEqual(cli_unp["ef_class"], ef_class)

            # Idempotency check: second apply produces byte-identical files
            tracked = [
                root / "Servidor/Data/Common/ItemList.csv",
                root / "Servidor/Data/TMSrv/ItemList.csv",
                root / "Servidor/Data/Common/ItemList.bin",
                root / "Servidor/Data/DBSrv/ItemList.bin",
                root / "v769ClientRelease/ItemList.bin",
                root / "Servidor/Data/Common/skilldata.csv",
                root / "Servidor/Data/TMSrv/skilldata.csv",
                root / "v769ClientRelease/SkillData.bin",
            ]
            snap1 = {p: p.read_bytes() for p in tracked}
            bwt.apply_tables(root)
            snap2 = {p: p.read_bytes() for p in tracked}
            self.assertEqual(snap1, snap2)

    def test_conflict_detection_rejects_existing_769_overwrite(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            _write_synthetic_repo(root)

            # Inject a conflicting non-Warrior item at ID 6100
            csv_path = root / "Servidor/Data/Common/ItemList.csv"
            csv_path.write_text(
                csv_path.read_text(encoding="latin1")
                + "6100,Legacy_769_Conflict,1.0,0.0.0.0.0,1,100,2,0,1,EF_CLASS,1\n",
                encoding="latin1",
            )
            with self.assertRaises(ValueError):
                bwt.apply_tables(root)

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            _write_synthetic_repo(root)

            # Inject a conflicting legacy item at Transcendence book slot 6130
            csv_path = root / "Servidor/Data/Common/ItemList.csv"
            csv_path.write_text(
                csv_path.read_text(encoding="latin1")
                + "6130,Legacy_769_Book_Conflict,998.0,0.0.0.0.0,0,100,0,0,0,EF_CLASS,1\n",
                encoding="latin1",
            )
            with self.assertRaises(ValueError):
                bwt.apply_tables(root)

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            _write_synthetic_repo(root)

            # Inject a conflicting non-Warrior skill at slot 120
            csv_path = root / "Servidor/Data/Common/skilldata.csv"
            text = csv_path.read_text(encoding="latin1").replace(
                "120,0,0,0,0,0,0,0,0,0,0,0,0,0.0.0.0.0.0.0.0,0.0.0.0.0.0.0.0,0,0,0,0,0,0,0,0,Nova skill",
                "120,50,1,20,3,5,1,50,0,0,0,0,0,7.0.0.7.0.0.0.0,7.0.0.7.0.0.0.0,0,0,1,1,0,0,0,1,Legacy_Skill_Conflict",
            )
            csv_path.write_text(text, encoding="latin1")
            with self.assertRaises(ValueError):
                bwt.apply_tables(root)

    def test_repo_tables_pass_check(self) -> None:
        ok, errors = bwt.check_tables(REPO_ROOT)
        self.assertTrue(ok, f"Repository tables failed --check:\n" + "\n".join(errors))


if __name__ == "__main__":
    unittest.main()
