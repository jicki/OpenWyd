#!/usr/bin/env python3
"""Validate and generate synchronized WYD M Warrior ItemList & SkillData tables.

Maintains strict binary width parity across OpenWyd 7.69 + WYD M:
- Server STRUCT_ITEMLIST (`Servidor/Data/{Common,DBSrv}/ItemList.bin`): 140 bytes x 6500 + 4-byte trailer
- Client STRUCT_ITEMLIST (`v769ClientRelease/ItemList.bin`):            164 bytes x 6500 + 4-byte trailer
- Client STRUCT_SPELL    (`v769ClientRelease/SkillData.bin`):           104 bytes x 248  + 4-byte trailer

Zero-overwrite guarantee:
- Warrior items (`EF_CLASS = 0x10 = 16`) live in verified unused IDs (`45` for Warrior face,
  `6100..6104` starter, `6110..6114` mid-tier, `6120..6124` endgame).
- Transcendence skill books (`6130..6134`) live in verified unused IDs above Warrior gear
  with per-class `EF_CLASS` bitmasks (`0x01..0x10`) and `EF_VOLATILE = 32`.
- Warrior 24 base skills live in verified unused SkillData slots `120..143` (`120 % 24 == 0`),
  preserving 100% of 7.69 Sephira skills in slots `96..102` and Celestial skills in `200..247`.
"""

from __future__ import annotations

import argparse
import re
import struct
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Iterable

MAX_ITEMLIST = 6500
MAX_SKILLINDEX = 248

SERVER_ITEM_RECORD_SIZE = 140
CLIENT_ITEM_RECORD_SIZE = 164
CLIENT_SKILL_RECORD_SIZE = 104

SERVER_ITEM_BIN_SIZE = MAX_ITEMLIST * SERVER_ITEM_RECORD_SIZE + 4
CLIENT_ITEM_BIN_SIZE = MAX_ITEMLIST * CLIENT_ITEM_RECORD_SIZE + 4
CLIENT_SKILL_BIN_SIZE = MAX_SKILLINDEX * CLIENT_SKILL_RECORD_SIZE + 4

EF_CLASS_ID = 18
EF_CLASS_TK = 0x01       # 1
EF_CLASS_FM = 0x02       # 2
EF_CLASS_BM = 0x04       # 4
EF_CLASS_HT = 0x08       # 8
EF_CLASS_WARRIOR = 0x10  # 16

WARRIOR_BASE_SKILL_START = 120
WARRIOR_BASE_SKILL_COUNT = 24
WARRIOR_BASE_SKILL_END = WARRIOR_BASE_SKILL_START + WARRIOR_BASE_SKILL_COUNT - 1
WARRIOR_SKILL_ITEM_START = 5460
WARRIOR_SKILL_ITEM_COUNT = 24
RESERVED_SEPHIRA_SLOTS = range(96, 103)

SERVER_ITEM_FMT = "<64s8h24hi4h"
CLIENT_ITEM_FMT = "<64s8h24hihhi2hi4h4H"
CLIENT_SKILL_FMT = "<12i8s8s10i"

assert struct.calcsize(SERVER_ITEM_FMT) == SERVER_ITEM_RECORD_SIZE
assert struct.calcsize(CLIENT_ITEM_FMT) == CLIENT_ITEM_RECORD_SIZE
assert struct.calcsize(CLIENT_SKILL_FMT) == CLIENT_SKILL_RECORD_SIZE

# Effect IDs matching Servidor/Data/Common/ItemEffect.h
EFFECT_NAME_TO_ID: dict[str, int] = {
    "EF_LEVEL": 1,
    "EF_DAMAGE": 2,
    "EF_AC": 3,
    "EF_HP": 4,
    "EF_MP": 5,
    "EF_EXP": 6,
    "EF_STR": 7,
    "EF_INT": 8,
    "EF_DEX": 9,
    "EF_CON": 10,
    "EF_POS": 17,
    "EF_CLASS": 18,
    "EF_WTYPE": 21,
    "EF_REQ_STR": 22,
    "EF_REQ_INT": 23,
    "EF_REQ_DEX": 24,
    "EF_REQ_CON": 25,
    "EF_ATTSPEED": 26,
    "EF_RANGE": 27,
    "EF_RUNSPEED": 29,
    "EF_GRID": 33,
    "EF_VOLATILE": 38,
    "EF_PARRY": 40,
    "EF_HITRATE": 41,
    "EF_CRITICAL": 42,
    "EF_SANC": 43,
    "EF_SAVEMANA": 44,
    "EF_HPADD": 45,
    "EF_MPADD": 46,
    "EF_REGENHP": 47,
    "EF_REGENMP": 48,
    "EF_ACADD": 53,
    "EF_RESISTALL": 54,
    "EF_ITEMLEVEL": 87,
    "EF_MOBTYPE": 112,
    "EF_ITEMTYPE": 113,
    "EF_NOSANC": 126,
    "EF_NOTRADE": 127,
}


@dataclass(frozen=True)
class WarriorItemSpec:
    item_id: int
    name: str
    mesh: int
    texture: int
    req_lvl: int
    req_str: int
    req_int: int
    req_dex: int
    req_con: int
    unique: int
    price: int
    n_pos: int
    extra: int
    grade: int
    effects: tuple[tuple[str, int], ...]


@dataclass(frozen=True)
class WarriorSkillSpec:
    skill_id: int
    name: str
    skill_point: int
    target_type: int
    mana_spent: int
    delay: int
    range: int
    instance_type: int
    instance_value: int
    tick_type: int
    tick_value: int
    affect_type: int
    affect_value: int
    affect_time: int
    act1: tuple[int, int, int, int, int, int, int, int]
    act2: tuple[int, int, int, int, int, int, int, int]
    instance_attribute: int
    tick_attribute: int
    aggressive: int
    max_target: int
    b_party: int
    affect_resist: int
    passive: int
    force_damage: int


WARRIOR_EQUIP_ITEMS: tuple[WarriorItemSpec, ...] = (
    # Reserved Warrior Character Face (matches TMHuman.cpp sIndex==45 & TMSelectCharScene.cpp)
    WarriorItemSpec(
        item_id=45,
        name="Warrior",
        mesh=40,
        texture=0,
        req_lvl=0,
        req_str=0,
        req_int=0,
        req_dex=0,
        req_con=0,
        unique=0,
        price=0,
        n_pos=1,
        extra=0,
        grade=0,
        effects=(
            ("EF_CLASS", EF_CLASS_WARRIOR),
            ("EF_RANGE", 1),
            ("EF_REGENHP", 3),
            ("EF_REGENMP", 2),
            ("EF_CRITICAL", 12),
        ),
    ),
    # Starter Warrior Set (Mortal Level 1+, IDs 6100..6104)
    WarriorItemSpec(
        item_id=6100,
        name="Warrior_Iron_Greatsword",
        mesh=864,
        texture=0,
        req_lvl=1,
        req_str=10,
        req_int=0,
        req_dex=6,
        req_con=0,
        unique=48,
        price=1200,
        n_pos=64,
        extra=0,
        grade=0,
        effects=(
            ("EF_CLASS", EF_CLASS_WARRIOR),
            ("EF_GRID", 0),
            ("EF_DAMAGE", 35),
            ("EF_RANGE", 2),
            ("EF_WTYPE", 3),
            ("EF_ITEMLEVEL", 1),
        ),
    ),
    WarriorItemSpec(
        item_id=6101,
        name="Warrior_Vanguard_Helm",
        mesh=1,
        texture=0,
        req_lvl=1,
        req_str=10,
        req_int=0,
        req_dex=0,
        req_con=6,
        unique=1,
        price=800,
        n_pos=2,
        extra=0,
        grade=1,
        effects=(
            ("EF_CLASS", EF_CLASS_WARRIOR),
            ("EF_GRID", 0),
            ("EF_AC", 12),
            ("EF_HPADD", 2),
            ("EF_ITEMLEVEL", 1),
        ),
    ),
    WarriorItemSpec(
        item_id=6102,
        name="Warrior_Vanguard_Armor",
        mesh=1,
        texture=0,
        req_lvl=1,
        req_str=10,
        req_int=0,
        req_dex=0,
        req_con=8,
        unique=1,
        price=1500,
        n_pos=4,
        extra=0,
        grade=1,
        effects=(
            ("EF_CLASS", EF_CLASS_WARRIOR),
            ("EF_GRID", 0),
            ("EF_AC", 22),
            ("EF_HPADD", 3),
            ("EF_ITEMLEVEL", 1),
        ),
    ),
    WarriorItemSpec(
        item_id=6103,
        name="Warrior_Vanguard_Pants",
        mesh=1,
        texture=0,
        req_lvl=1,
        req_str=10,
        req_int=0,
        req_dex=0,
        req_con=6,
        unique=1,
        price=1100,
        n_pos=8,
        extra=0,
        grade=1,
        effects=(
            ("EF_CLASS", EF_CLASS_WARRIOR),
            ("EF_GRID", 0),
            ("EF_AC", 18),
            ("EF_HPADD", 2),
            ("EF_ITEMLEVEL", 1),
        ),
    ),
    WarriorItemSpec(
        item_id=6104,
        name="Warrior_Vanguard_Boots",
        mesh=1,
        texture=0,
        req_lvl=1,
        req_str=10,
        req_int=0,
        req_dex=0,
        req_con=6,
        unique=1,
        price=950,
        n_pos=32,
        extra=0,
        grade=1,
        effects=(
            ("EF_CLASS", EF_CLASS_WARRIOR),
            ("EF_GRID", 0),
            ("EF_AC", 14),
            ("EF_RUNSPEED", 1),
            ("EF_ITEMLEVEL", 1),
        ),
    ),
    # Mid-Tier Warrior Set (Mortal Level 140+, IDs 6110..6114)
    WarriorItemSpec(
        item_id=6110,
        name="Warrior_Crimson_Claymore",
        mesh=897,
        texture=0,
        req_lvl=140,
        req_str=420,
        req_int=0,
        req_dex=120,
        req_con=0,
        unique=48,
        price=135000,
        n_pos=64,
        extra=0,
        grade=0,
        effects=(
            ("EF_CLASS", EF_CLASS_WARRIOR),
            ("EF_GRID", 0),
            ("EF_DAMAGE", 310),
            ("EF_RANGE", 2),
            ("EF_WTYPE", 3),
            ("EF_STR", 40),
            ("EF_CRITICAL", 15),
            ("EF_ITEMLEVEL", 4),
        ),
    ),
    WarriorItemSpec(
        item_id=6111,
        name="Warrior_Berserker_Helm",
        mesh=9,
        texture=0,
        req_lvl=140,
        req_str=300,
        req_int=0,
        req_dex=0,
        req_con=120,
        unique=5,
        price=78000,
        n_pos=2,
        extra=0,
        grade=1,
        effects=(
            ("EF_CLASS", EF_CLASS_WARRIOR),
            ("EF_GRID", 0),
            ("EF_AC", 140),
            ("EF_HPADD", 8),
            ("EF_CRITICAL", 15),
            ("EF_ITEMLEVEL", 4),
        ),
    ),
    WarriorItemSpec(
        item_id=6112,
        name="Warrior_Berserker_Armor",
        mesh=9,
        texture=0,
        req_lvl=140,
        req_str=320,
        req_int=0,
        req_dex=0,
        req_con=140,
        unique=5,
        price=112000,
        n_pos=4,
        extra=0,
        grade=1,
        effects=(
            ("EF_CLASS", EF_CLASS_WARRIOR),
            ("EF_GRID", 0),
            ("EF_AC", 210),
            ("EF_HPADD", 10),
            ("EF_ACADD", 8),
            ("EF_ITEMLEVEL", 4),
        ),
    ),
    WarriorItemSpec(
        item_id=6113,
        name="Warrior_Berserker_Pants",
        mesh=9,
        texture=0,
        req_lvl=140,
        req_str=310,
        req_int=0,
        req_dex=0,
        req_con=130,
        unique=5,
        price=96000,
        n_pos=8,
        extra=0,
        grade=1,
        effects=(
            ("EF_CLASS", EF_CLASS_WARRIOR),
            ("EF_GRID", 0),
            ("EF_AC", 185),
            ("EF_HPADD", 8),
            ("EF_ACADD", 6),
            ("EF_ITEMLEVEL", 4),
        ),
    ),
    WarriorItemSpec(
        item_id=6114,
        name="Warrior_Berserker_Gloves",
        mesh=9,
        texture=0,
        req_lvl=140,
        req_str=300,
        req_int=0,
        req_dex=0,
        req_con=120,
        unique=5,
        price=84000,
        n_pos=16,
        extra=0,
        grade=1,
        effects=(
            ("EF_CLASS", EF_CLASS_WARRIOR),
            ("EF_GRID", 0),
            ("EF_AC", 145),
            ("EF_DAMAGE", 35),
            ("EF_CRITICAL", 15),
            ("EF_ITEMLEVEL", 4),
        ),
    ),
    # Endgame Warrior Set (Arch / Celestial, EF_MOBTYPE=3, IDs 6120..6124)
    WarriorItemSpec(
        item_id=6120,
        name="Warrior_Titan_Warblade",
        mesh=2894,
        texture=0,
        req_lvl=280,
        req_str=600,
        req_int=0,
        req_dex=200,
        req_con=0,
        unique=48,
        price=290000,
        n_pos=64,
        extra=0,
        grade=5,
        effects=(
            ("EF_CLASS", EF_CLASS_WARRIOR),
            ("EF_GRID", 0),
            ("EF_DAMAGE", 790),
            ("EF_RANGE", 2),
            ("EF_WTYPE", 3),
            ("EF_STR", 85),
            ("EF_CRITICAL", 45),
            ("EF_MOBTYPE", 1),
            ("EF_ITEMLEVEL", 6),
        ),
    ),
    WarriorItemSpec(
        item_id=6121,
        name="Warrior_Titan_Gloves",
        mesh=45,
        texture=0,
        req_lvl=260,
        req_str=0,
        req_int=0,
        req_dex=0,
        req_con=0,
        unique=9,
        price=180000,
        n_pos=16,
        extra=0,
        grade=1,
        effects=(
            ("EF_CLASS", EF_CLASS_WARRIOR),
            ("EF_GRID", 0),
            ("EF_AC", 290),
            ("EF_ACADD", 15),
            ("EF_CRITICAL", 35),
            ("EF_MOBTYPE", 1),
            ("EF_ITEMLEVEL", 6),
        ),
    ),
    WarriorItemSpec(
        item_id=6122,
        name="Warrior_Titan_Armor",
        mesh=45,
        texture=0,
        req_lvl=260,
        req_str=0,
        req_int=0,
        req_dex=0,
        req_con=0,
        unique=9,
        price=195000,
        n_pos=4,
        extra=0,
        grade=1,
        effects=(
            ("EF_CLASS", EF_CLASS_WARRIOR),
            ("EF_GRID", 0),
            ("EF_AC", 410),
            ("EF_HPADD", 20),
            ("EF_ACADD", 18),
            ("EF_CRITICAL", 40),
            ("EF_MOBTYPE", 1),
            ("EF_ITEMLEVEL", 6),
        ),
    ),
    WarriorItemSpec(
        item_id=6123,
        name="Warrior_Titan_Pants",
        mesh=45,
        texture=0,
        req_lvl=260,
        req_str=0,
        req_int=0,
        req_dex=0,
        req_con=0,
        unique=9,
        price=185000,
        n_pos=8,
        extra=0,
        grade=1,
        effects=(
            ("EF_CLASS", EF_CLASS_WARRIOR),
            ("EF_GRID", 0),
            ("EF_AC", 355),
            ("EF_HPADD", 18),
            ("EF_ACADD", 15),
            ("EF_CRITICAL", 35),
            ("EF_MOBTYPE", 1),
            ("EF_ITEMLEVEL", 6),
        ),
    ),
    WarriorItemSpec(
        item_id=6124,
        name="Warrior_Titan_Boots",
        mesh=45,
        texture=0,
        req_lvl=260,
        req_str=0,
        req_int=0,
        req_dex=0,
        req_con=0,
        unique=9,
        price=178000,
        n_pos=32,
        extra=0,
        grade=1,
        effects=(
            ("EF_CLASS", EF_CLASS_WARRIOR),
            ("EF_GRID", 0),
            ("EF_AC", 285),
            ("EF_RUNSPEED", 2),
            ("EF_DAMAGE", 40),
            ("EF_MOBTYPE", 1),
            ("EF_ITEMLEVEL", 6),
        ),
    ),
)

_ACT_SLASH = (7, 0, 0, 7, 0, 0, 0, 0)
_ACT_HEAVY = (8, 0, 0, 7, 0, 0, 0, 0)
_ACT_SPIN = (10, 0, 0, 10, 0, 0, 0, 0)
_ACT_BUFF = (24, 0, 0, 24, 0, 0, 0, 0)
_ACT_RUSH = (9, 0, 0, 7, 0, 0, 0, 0)

# 24 Warrior Base Skills in unused slots 120..143 (120 % 24 == 0, preserving 7.69 Sephira 96..102)
WARRIOR_SKILLS: tuple[WarriorSkillSpec, ...] = (
    # Line 1: Berserker / Greatsword (120..127)
    WarriorSkillSpec(120, "WR_Savage_Slash", 18, 1, 12, 2, 2, 1, 35, 0, 0, 0, 0, 0, _ACT_SLASH, _ACT_SLASH, 0, 0, 1, 1, 0, 0, 0, 1),
    WarriorSkillSpec(121, "WR_Whirlwind_Cleave", 36, 4, 22, 4, 3, 1, 55, 0, 0, 0, 0, 0, _ACT_SPIN, _ACT_SPIN, 0, 0, 1, 6, 0, 0, 0, 1),
    WarriorSkillSpec(122, "WR_Crushing_Blow", 54, 1, 28, 4, 2, 1, 85, 0, 0, 0, 0, 0, _ACT_HEAVY, _ACT_HEAVY, 0, 0, 1, 1, 0, 0, 0, 1),
    WarriorSkillSpec(123, "WR_Bloodlust_Roar", 66, 0, 45, 10, 0, 0, 0, 0, 0, 14, 12, 60, _ACT_BUFF, _ACT_BUFF, 0, 0, 0, 1, 0, 0, 0, 0),
    WarriorSkillSpec(124, "WR_Execution_Strike", 78, 1, 38, 5, 2, 1, 125, 0, 0, 0, 0, 0, _ACT_HEAVY, _ACT_HEAVY, 0, 0, 1, 1, 0, 0, 0, 1),
    WarriorSkillSpec(125, "WR_Greatsword_Mastery", 72, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, _ACT_BUFF, _ACT_BUFF, 0, 0, 0, 0, 0, 0, 1, 0),
    WarriorSkillSpec(126, "WR_Seismic_Slam", 96, 4, 65, 6, 4, 1, 165, 0, 0, 0, 0, 0, _ACT_SPIN, _ACT_SPIN, 0, 0, 1, 8, 0, 0, 0, 1),
    WarriorSkillSpec(127, "WR_Cataclysm_Slash", 220, 6, 135, 8, 5, 1, 240, 0, 0, 0, 0, 0, _ACT_SPIN, _ACT_HEAVY, 0, 0, 1, 13, 0, 0, 0, 1),
    # Line 2: Vanguard / Defense (128..135)
    WarriorSkillSpec(128, "WR_Shield_Bash", 18, 1, 14, 4, 2, 1, 28, 0, 0, 1, 2, 4, _ACT_SLASH, _ACT_SLASH, 0, 0, 1, 1, 0, 0, 0, 1),
    WarriorSkillSpec(129, "WR_Iron_Guard", 39, 0, 30, 8, 0, 0, 0, 0, 0, 11, 15, 60, _ACT_BUFF, _ACT_BUFF, 0, 0, 0, 1, 0, 0, 0, 0),
    WarriorSkillSpec(130, "WR_Provoke_Shout", 51, 3, 25, 6, 5, 0, 0, 0, 0, 10, 10, 12, _ACT_SPIN, _ACT_SPIN, 0, 0, 1, 10, 0, 0, 0, 0),
    WarriorSkillSpec(131, "WR_Bulwark_Stance", 63, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, _ACT_BUFF, _ACT_BUFF, 0, 0, 0, 0, 0, 0, 1, 0),
    WarriorSkillSpec(132, "WR_Counter_Sweep", 75, 4, 42, 5, 3, 1, 110, 0, 0, 0, 0, 0, _ACT_SLASH, _ACT_SLASH, 0, 0, 1, 6, 0, 0, 0, 1),
    WarriorSkillSpec(133, "WR_Unbreakable_Will", 84, 0, 60, 15, 0, 0, 0, 17, 80, 0, 0, 60, _ACT_BUFF, _ACT_BUFF, 0, 0, 0, 1, 0, 0, 0, 0),
    WarriorSkillSpec(134, "WR_Fortress_Wall", 93, 0, 80, 12, 5, 0, 0, 0, 0, 13, 10, 60, _ACT_BUFF, _ACT_BUFF, 0, 0, 0, 13, 1, 0, 0, 0),
    WarriorSkillSpec(135, "WR_Aegis_Juggernaut", 220, 0, 140, 25, 0, 0, 0, 0, 0, 36, 20, 16, _ACT_BUFF, _ACT_BUFF, 0, 0, 0, 1, 0, 0, 0, 0),
    # Line 3: Warlord / Battle Aura (136..143)
    WarriorSkillSpec(136, "WR_Charge_Leap", 21, 1, 16, 6, 5, 1, 42, 0, 0, 0, 0, 0, _ACT_RUSH, _ACT_RUSH, 0, 0, 1, 1, 0, 0, 0, 1),
    WarriorSkillSpec(137, "WR_Sunder_Armor", 42, 1, 24, 5, 2, 1, 65, 0, 0, 3, 30, 12, _ACT_HEAVY, _ACT_HEAVY, 0, 0, 1, 1, 0, 0, 0, 1),
    WarriorSkillSpec(138, "WR_War_Cry", 57, 0, 55, 10, 5, 0, 0, 0, 0, 9, 60, 60, _ACT_BUFF, _ACT_BUFF, 0, 0, 0, 13, 1, 0, 0, 0),
    WarriorSkillSpec(139, "WR_Rending_Wave", 69, 1, 34, 4, 5, 1, 95, 0, 0, 0, 0, 0, _ACT_RUSH, _ACT_RUSH, 0, 0, 1, 4, 0, 0, 0, 1),
    WarriorSkillSpec(140, "WR_Battle_Frenzy", 78, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, _ACT_BUFF, _ACT_BUFF, 0, 0, 0, 0, 0, 0, 1, 0),
    WarriorSkillSpec(141, "WR_Tempest_Charge", 87, 4, 52, 6, 5, 1, 140, 0, 0, 0, 0, 0, _ACT_RUSH, _ACT_RUSH, 0, 0, 1, 8, 0, 0, 0, 1),
    WarriorSkillSpec(142, "WR_Valkyrie_Banner", 96, 0, 90, 15, 5, 0, 0, 0, 0, 2, 2, 60, _ACT_BUFF, _ACT_BUFF, 0, 0, 0, 13, 1, 0, 0, 0),
    WarriorSkillSpec(143, "WR_Conqueror_Wrath", 225, 6, 150, 9, 6, 1, 260, 0, 0, 0, 0, 0, _ACT_SPIN, _ACT_RUSH, 0, 0, 1, 13, 0, 0, 0, 1),
)

_WARRIOR_SKILL_TIER_REQ_LVL = (0, 10, 28, 48, 68, 95, 135, 219)
_WARRIOR_SKILL_TIER_REQ_MASTERY = (0, 0, 20, 45, 75, 110, 150, 200)


def _build_warrior_skill_items() -> tuple[WarriorItemSpec, ...]:
    items: list[WarriorItemSpec] = []
    for bit, skill in enumerate(WARRIOR_SKILLS):
        line = bit // 8
        tier = bit % 8
        req_lvl = _WARRIOR_SKILL_TIER_REQ_LVL[tier]
        req_mastery = _WARRIOR_SKILL_TIER_REQ_MASTERY[tier]
        req_int = req_mastery if line == 0 else 0
        req_dex = req_mastery if line == 1 else 0
        req_con = req_mastery if line == 2 else 0
        items.append(
            WarriorItemSpec(
                item_id=WARRIOR_SKILL_ITEM_START + bit,
                name=skill.name,
                mesh=-1,
                texture=skill.skill_id,
                req_lvl=req_lvl,
                req_str=0,
                req_int=req_int,
                req_dex=req_dex,
                req_con=req_con,
                unique=0,
                price=0,
                n_pos=0,
                extra=0,
                grade=0,
                effects=(("EF_CLASS", EF_CLASS_WARRIOR),),
            )
        )
    return tuple(items)


WARRIOR_SKILL_ITEMS: tuple[WarriorItemSpec, ...] = _build_warrior_skill_items()
WARRIOR_ITEMS: tuple[WarriorItemSpec, ...] = WARRIOR_EQUIP_ITEMS + WARRIOR_SKILL_ITEMS

# Transcendence Skill Books (IDs 6130..6134 -> skills 300..304 in WydM/TranscendenceSkills.h).
# Styled after 7.69 class skill books (5500..5547: mesh 997/998/1010/1022/1034, EF_GRID=0, EF_VOLATILE=32).
TRANSCENDENCE_BOOK_ITEMS: tuple[WarriorItemSpec, ...] = (
    WarriorItemSpec(
        item_id=6130,
        name="Book_TK_Transcendence",
        mesh=998,
        texture=0,
        req_lvl=0,
        req_str=0,
        req_int=0,
        req_dex=0,
        req_con=0,
        unique=0,
        price=50000,
        n_pos=0,
        extra=0,
        grade=0,
        effects=(
            ("EF_GRID", 0),
            ("EF_CLASS", EF_CLASS_TK),
            ("EF_VOLATILE", 32),
        ),
    ),
    WarriorItemSpec(
        item_id=6131,
        name="Book_FM_Transcendence",
        mesh=1010,
        texture=0,
        req_lvl=0,
        req_str=0,
        req_int=0,
        req_dex=0,
        req_con=0,
        unique=0,
        price=50000,
        n_pos=0,
        extra=0,
        grade=0,
        effects=(
            ("EF_GRID", 0),
            ("EF_CLASS", EF_CLASS_FM),
            ("EF_VOLATILE", 32),
        ),
    ),
    WarriorItemSpec(
        item_id=6132,
        name="Book_BM_Transcendence",
        mesh=1022,
        texture=0,
        req_lvl=0,
        req_str=0,
        req_int=0,
        req_dex=0,
        req_con=0,
        unique=0,
        price=50000,
        n_pos=0,
        extra=0,
        grade=0,
        effects=(
            ("EF_GRID", 0),
            ("EF_CLASS", EF_CLASS_BM),
            ("EF_VOLATILE", 32),
        ),
    ),
    WarriorItemSpec(
        item_id=6133,
        name="Book_HT_Transcendence",
        mesh=1034,
        texture=0,
        req_lvl=0,
        req_str=0,
        req_int=0,
        req_dex=0,
        req_con=0,
        unique=0,
        price=50000,
        n_pos=0,
        extra=0,
        grade=0,
        effects=(
            ("EF_GRID", 0),
            ("EF_CLASS", EF_CLASS_HT),
            ("EF_VOLATILE", 32),
        ),
    ),
    WarriorItemSpec(
        item_id=6134,
        name="Book_WR_Transcendence",
        mesh=997,
        texture=0,
        req_lvl=0,
        req_str=0,
        req_int=0,
        req_dex=0,
        req_con=0,
        unique=0,
        price=50000,
        n_pos=0,
        extra=0,
        grade=0,
        effects=(
            ("EF_GRID", 0),
            ("EF_CLASS", EF_CLASS_WARRIOR),
            ("EF_VOLATILE", 32),
        ),
    ),
)

WYDM_ITEMS: tuple[WarriorItemSpec, ...] = WARRIOR_ITEMS + TRANSCENDENCE_BOOK_ITEMS

WARRIOR_ITEMS_BY_ID: dict[int, WarriorItemSpec] = {it.item_id: it for it in WARRIOR_ITEMS}
WYDM_ITEMS_BY_ID: dict[int, WarriorItemSpec] = {it.item_id: it for it in WYDM_ITEMS}
WARRIOR_SKILLS_BY_ID: dict[int, WarriorSkillSpec] = {sk.skill_id: sk for sk in WARRIOR_SKILLS}


def xor5a(data: bytes) -> bytes:
    return bytes(b ^ 0x5A for b in data)


def _encode_name(name: str) -> bytes:
    raw = name.encode("latin1")
    if len(raw) >= 64:
        raise ValueError(f"Item name too long (>=64 bytes): {name}")
    return raw + b"\x00" * (64 - len(raw))


def _resolve_effects(effects: Iterable[tuple[str, int]], *, empty_code: int) -> list[int]:
    eff_list = list(effects)
    if len(eff_list) > 12:
        raise ValueError(f"Item has {len(eff_list)} effects; max is 12")
    flat: list[int] = []
    for name, val in eff_list:
        if name not in EFFECT_NAME_TO_ID:
            raise ValueError(f"Unknown effect name: {name}")
        flat.extend((EFFECT_NAME_TO_ID[name], int(val)))
    while len(flat) < 24:
        flat.extend((empty_code, 0))
    return flat


def pack_server_item_record(spec: WarriorItemSpec) -> bytes:
    eff_flat = _resolve_effects(spec.effects, empty_code=0)
    rec = struct.pack(
        SERVER_ITEM_FMT,
        _encode_name(spec.name),
        spec.mesh,
        spec.texture,
        0,  # IndexVisualEffect
        spec.req_lvl,
        spec.req_str,
        spec.req_int,
        spec.req_dex,
        spec.req_con,
        *eff_flat,
        spec.price,
        spec.unique,
        spec.n_pos,
        spec.extra,
        spec.grade,
    )
    assert len(rec) == SERVER_ITEM_RECORD_SIZE
    return rec


def unpack_server_item_record(raw: bytes) -> dict[str, object]:
    if len(raw) != SERVER_ITEM_RECORD_SIZE:
        raise ValueError(f"Expected {SERVER_ITEM_RECORD_SIZE} bytes, got {len(raw)}")
    fields = struct.unpack(SERVER_ITEM_FMT, raw)
    effects = [(fields[9 + 2 * i], fields[10 + 2 * i]) for i in range(12) if fields[9 + 2 * i] != 0]
    ef_class = next((v for k, v in effects if k == EF_CLASS_ID), 0)
    return {
        "name": fields[0].split(b"\x00", 1)[0].decode("latin1"),
        "mesh": fields[1],
        "texture": fields[2],
        "req_lvl": fields[4],
        "req_str": fields[5],
        "req_int": fields[6],
        "req_dex": fields[7],
        "req_con": fields[8],
        "effects": effects,
        "ef_class": ef_class,
        "price": fields[33],
        "unique": fields[34],
        "n_pos": fields[35],
        "extra": fields[36],
        "grade": fields[37],
    }


def pack_client_item_record(spec: WarriorItemSpec) -> bytes:
    # Client ItemList.bin omits EF_GRID(33) when 0 and pads unused slots with 255
    cli_effects = [(k, v) for k, v in spec.effects if not (k == "EF_GRID" and v == 0)]
    eff_flat = _resolve_effects(cli_effects, empty_code=255)
    rec = struct.pack(
        CLIENT_ITEM_FMT,
        _encode_name(spec.name),
        spec.mesh,
        spec.texture,
        0,  # nIndexVisualEffect
        spec.req_lvl,
        spec.req_str,
        spec.req_int,
        spec.req_dex,
        spec.req_con,
        *eff_flat,
        spec.price,
        spec.unique,
        0,  # UNK_1
        spec.n_pos,
        spec.extra,
        spec.grade,
        0,  # UNK_2
        0,  # mType
        0,  # mData
        0,  # UNK_3
        0,  # UNK_4
        0, 0, 0, 0,  # UnkNewValues[4]
    )
    assert len(rec) == CLIENT_ITEM_RECORD_SIZE
    return rec


def unpack_client_item_record(raw: bytes) -> dict[str, object]:
    if len(raw) != CLIENT_ITEM_RECORD_SIZE:
        raise ValueError(f"Expected {CLIENT_ITEM_RECORD_SIZE} bytes, got {len(raw)}")
    fields = struct.unpack(CLIENT_ITEM_FMT, raw)
    effects = [
        (fields[9 + 2 * i], fields[10 + 2 * i])
        for i in range(12)
        if fields[9 + 2 * i] not in (0, 255)
    ]
    ef_class = next((v for k, v in effects if k == EF_CLASS_ID), 0)
    return {
        "name": fields[0].split(b"\x00", 1)[0].decode("latin1"),
        "mesh": fields[1],
        "texture": fields[2],
        "req_lvl": fields[4],
        "req_str": fields[5],
        "req_int": fields[6],
        "req_dex": fields[7],
        "req_con": fields[8],
        "effects": effects,
        "ef_class": ef_class,
        "price": fields[33],
        "unique": fields[34],
        "n_pos": fields[36],
        "extra": fields[37],
        "grade": fields[38],
    }


def pack_client_skill_record(spec: WarriorSkillSpec) -> bytes:
    rec = struct.pack(
        CLIENT_SKILL_FMT,
        spec.skill_point,
        spec.target_type,
        spec.mana_spent,
        spec.delay,
        spec.range,
        spec.instance_type,
        spec.instance_value,
        spec.tick_type,
        spec.tick_value,
        spec.affect_type,
        spec.affect_value,
        spec.affect_time,
        bytes(spec.act1),
        bytes(spec.act2),
        spec.instance_attribute,
        spec.tick_attribute,
        spec.aggressive,
        spec.max_target,
        spec.b_party,
        spec.affect_resist,
        spec.passive,
        spec.force_damage,
        spec.skill_id + 1,  # Client stores 1-based SkillIndex
        0,  # Reserved
    )
    assert len(rec) == CLIENT_SKILL_RECORD_SIZE
    return rec


def unpack_client_skill_record(raw: bytes) -> dict[str, object]:
    if len(raw) != CLIENT_SKILL_RECORD_SIZE:
        raise ValueError(f"Expected {CLIENT_SKILL_RECORD_SIZE} bytes, got {len(raw)}")
    fields = struct.unpack(CLIENT_SKILL_FMT, raw)
    return {
        "skill_point": fields[0],
        "target_type": fields[1],
        "mana_spent": fields[2],
        "delay": fields[3],
        "range": fields[4],
        "instance_type": fields[5],
        "instance_value": fields[6],
        "tick_type": fields[7],
        "tick_value": fields[8],
        "affect_type": fields[9],
        "affect_value": fields[10],
        "affect_time": fields[11],
        "act1": tuple(fields[12]),
        "act2": tuple(fields[13]),
        "instance_attribute": fields[14],
        "tick_attribute": fields[15],
        "aggressive": fields[16],
        "max_target": fields[17],
        "b_party": fields[18],
        "affect_resist": fields[19],
        "passive": fields[20],
        "force_damage": fields[21],
        "skill_index": fields[22],
        "reserved": fields[23],
    }


def format_item_csv_row(spec: WarriorItemSpec) -> str:
    eff_parts: list[str] = []
    for k, v in spec.effects:
        eff_parts.extend((k, str(v)))
    req_str = f"{spec.req_lvl}.{spec.req_str}.{spec.req_int}.{spec.req_dex}.{spec.req_con}"
    cols = [
        str(spec.item_id),
        spec.name,
        f"{spec.mesh}.{spec.texture}",
        req_str,
        str(spec.unique),
        str(spec.price),
        str(spec.n_pos),
        str(spec.extra),
        str(spec.grade),
        *eff_parts,
    ]
    return ",".join(cols)


def format_skill_csv_row(spec: WarriorSkillSpec) -> str:
    act1_s = ".".join(str(x) for x in spec.act1)
    act2_s = ".".join(str(x) for x in spec.act2)
    cols = [
        str(spec.skill_id),
        str(spec.skill_point),
        str(spec.target_type),
        str(spec.mana_spent),
        str(spec.delay),
        str(spec.range),
        str(spec.instance_type),
        str(spec.instance_value),
        str(spec.tick_type),
        str(spec.tick_value),
        str(spec.affect_type),
        str(spec.affect_value),
        str(spec.affect_time),
        act1_s,
        act2_s,
        str(spec.instance_attribute),
        str(spec.tick_attribute),
        str(spec.aggressive),
        str(spec.max_target),
        str(spec.b_party),
        str(spec.affect_resist),
        str(spec.passive),
        str(spec.force_damage),
        spec.name,
    ]
    return ",".join(cols)


def _is_empty_skill_csv_row(line: str) -> bool:
    parts = line.strip().split(",")
    if len(parts) < 23:
        return True
    name = parts[23].strip() if len(parts) > 23 else ""
    numeric_zero = all(p.strip() in ("", "0") for p in parts[1:13]) and all(
        p.strip() in ("", "0") for p in parts[15:23]
    )
    return numeric_zero and name in ("", "(null)", "Nova skill")


def _parse_item_csv_entries(path: Path) -> tuple[list[tuple[int | None, str]], dict[int, str]]:
    lines = path.read_text(encoding="latin1").splitlines()
    ordered: list[tuple[int | None, str]] = []
    by_id: dict[int, str] = {}
    for line in lines:
        stripped = line.strip()
        if not stripped or stripped.startswith("#") or stripped.startswith("//"):
            ordered.append((None, line))
            continue
        first = stripped.split(",", 1)[0].strip()
        if re.fullmatch(r"\d+", first):
            idx = int(first)
            ordered.append((idx, line))
            by_id[idx] = line
        else:
            ordered.append((None, line))
    return ordered, by_id


def _validate_item_csv_no_conflict(path: Path) -> None:
    _, by_id = _parse_item_csv_entries(path)
    for item_id, spec in WYDM_ITEMS_BY_ID.items():
        if item_id in by_id:
            parts = by_id[item_id].split(",")
            existing_name = parts[1].strip() if len(parts) > 1 else ""
            if existing_name != spec.name:
                raise ValueError(
                    f"ItemList conflict in {path} at ID {item_id}: "
                    f"existing={existing_name!r}, expected={spec.name!r}"
                )


def _validate_item_bin_no_conflict(path: Path, record_size: int, expected_size: int, is_client: bool) -> None:
    raw = path.read_bytes()
    if len(raw) != expected_size:
        raise ValueError(f"Unexpected binary size for {path}: {len(raw)} != {expected_size}")
    dec = xor5a(raw[:-4])
    unpack = unpack_client_item_record if is_client else unpack_server_item_record
    for item_id, spec in WYDM_ITEMS_BY_ID.items():
        rec = dec[item_id * record_size : (item_id + 1) * record_size]
        if any(b != 0 for b in rec):
            existing = unpack(rec)
            if existing["name"] and existing["name"] != spec.name:
                raise ValueError(
                    f"Binary ItemList conflict in {path} at ID {item_id}: "
                    f"existing={existing['name']!r}, expected={spec.name!r}"
                )


def _validate_skill_csv_no_conflict(path: Path) -> None:
    lines = path.read_text(encoding="latin1").splitlines()
    for line in lines:
        parts = line.strip().split(",")
        if not parts or not re.fullmatch(r"\d+", parts[0].strip()):
            continue
        idx = int(parts[0].strip())
        if idx in WARRIOR_SKILLS_BY_ID:
            spec = WARRIOR_SKILLS_BY_ID[idx]
            if not _is_empty_skill_csv_row(line):
                existing_name = parts[23].strip() if len(parts) > 23 else ""
                if existing_name != spec.name:
                    raise ValueError(
                        f"SkillData conflict in {path} at slot {idx}: "
                        f"existing={existing_name!r}, expected={spec.name!r}"
                    )


def _validate_skill_bin_no_conflict(path: Path) -> None:
    raw = path.read_bytes()
    if len(raw) != CLIENT_SKILL_BIN_SIZE:
        raise ValueError(f"Unexpected binary size for {path}: {len(raw)} != {CLIENT_SKILL_BIN_SIZE}")
    dec = xor5a(raw[:-4])
    for sid in RESERVED_SEPHIRA_SLOTS:
        rec = dec[sid * CLIENT_SKILL_RECORD_SIZE : (sid + 1) * CLIENT_SKILL_RECORD_SIZE]
        if not any(b != 0 for b in rec):
            raise ValueError(f"Reserved 7.69 Sephira slot {sid} is unexpectedly empty in {path}")
    for sid, spec in WARRIOR_SKILLS_BY_ID.items():
        rec = dec[sid * CLIENT_SKILL_RECORD_SIZE : (sid + 1) * CLIENT_SKILL_RECORD_SIZE]
        if any(b != 0 for b in rec):
            expected_rec = pack_client_skill_record(spec)
            if rec != expected_rec:
                raise ValueError(
                    f"Binary SkillData conflict in {path} at slot {sid}: existing record differs from {spec.name}"
                )


def validate_no_conflicts(repo_root: Path) -> None:
    _validate_item_csv_no_conflict(repo_root / "Servidor/Data/Common/ItemList.csv")
    _validate_item_csv_no_conflict(repo_root / "Servidor/Data/TMSrv/ItemList.csv")
    _validate_item_bin_no_conflict(
        repo_root / "Servidor/Data/Common/ItemList.bin",
        SERVER_ITEM_RECORD_SIZE,
        SERVER_ITEM_BIN_SIZE,
        is_client=False,
    )
    _validate_item_bin_no_conflict(
        repo_root / "Servidor/Data/DBSrv/ItemList.bin",
        SERVER_ITEM_RECORD_SIZE,
        SERVER_ITEM_BIN_SIZE,
        is_client=False,
    )
    _validate_item_bin_no_conflict(
        repo_root / "v769ClientRelease/ItemList.bin",
        CLIENT_ITEM_RECORD_SIZE,
        CLIENT_ITEM_BIN_SIZE,
        is_client=True,
    )
    _validate_skill_csv_no_conflict(repo_root / "Servidor/Data/Common/skilldata.csv")
    _validate_skill_csv_no_conflict(repo_root / "Servidor/Data/TMSrv/skilldata.csv")
    _validate_skill_bin_no_conflict(repo_root / "v769ClientRelease/SkillData.bin")


def _upsert_item_csv(path: Path) -> None:
    ordered, existing = _parse_item_csv_entries(path)
    out_lines: list[str] = []
    inserted: set[int] = set()

    # Keep comments/header at top, replace existing WYD M IDs in place, insert missing sorted
    pending_ids = sorted(WYDM_ITEMS_BY_ID.keys())
    for idx, line in ordered:
        if idx is not None:
            while pending_ids and pending_ids[0] < idx:
                pid = pending_ids.pop(0)
                if pid not in existing:
                    out_lines.append(format_item_csv_row(WYDM_ITEMS_BY_ID[pid]))
                    inserted.add(pid)
            if idx in WYDM_ITEMS_BY_ID:
                out_lines.append(format_item_csv_row(WYDM_ITEMS_BY_ID[idx]))
                inserted.add(idx)
                if pending_ids and pending_ids[0] == idx:
                    pending_ids.pop(0)
                continue
        out_lines.append(line)

    for pid in pending_ids:
        if pid not in inserted:
            out_lines.append(format_item_csv_row(WYDM_ITEMS_BY_ID[pid]))

    path.write_text("\n".join(out_lines) + "\n", encoding="latin1")


def _upsert_item_bin(path: Path, record_size: int, expected_size: int, is_client: bool) -> None:
    raw = path.read_bytes()
    if len(raw) != expected_size:
        raise ValueError(f"Unexpected binary size for {path}: {len(raw)} != {expected_size}")
    dec = bytearray(xor5a(raw[:-4]))
    trailer = raw[-4:]
    packer = pack_client_item_record if is_client else pack_server_item_record
    for item_id, spec in WYDM_ITEMS_BY_ID.items():
        rec = packer(spec)
        dec[item_id * record_size : (item_id + 1) * record_size] = rec
    path.write_bytes(xor5a(bytes(dec)) + trailer)


def _upsert_skill_csv(path: Path) -> None:
    lines = path.read_text(encoding="latin1").splitlines()
    out_lines: list[str] = []
    seen: set[int] = set()
    for line in lines:
        parts = line.strip().split(",")
        if parts and re.fullmatch(r"\d+", parts[0].strip()):
            idx = int(parts[0].strip())
            if idx in WARRIOR_SKILLS_BY_ID:
                out_lines.append(format_skill_csv_row(WARRIOR_SKILLS_BY_ID[idx]))
                seen.add(idx)
                continue
        out_lines.append(line)
    for sid in sorted(WARRIOR_SKILLS_BY_ID.keys()):
        if sid not in seen:
            out_lines.append(format_skill_csv_row(WARRIOR_SKILLS_BY_ID[sid]))
    path.write_text("\n".join(out_lines) + "\n", encoding="latin1")


def _upsert_skill_bin(path: Path) -> None:
    raw = path.read_bytes()
    if len(raw) != CLIENT_SKILL_BIN_SIZE:
        raise ValueError(f"Unexpected binary size for {path}: {len(raw)} != {CLIENT_SKILL_BIN_SIZE}")
    dec = bytearray(xor5a(raw[:-4]))
    trailer = raw[-4:]
    for sid, spec in WARRIOR_SKILLS_BY_ID.items():
        rec = pack_client_skill_record(spec)
        dec[sid * CLIENT_SKILL_RECORD_SIZE : (sid + 1) * CLIENT_SKILL_RECORD_SIZE] = rec
    path.write_bytes(xor5a(bytes(dec)) + trailer)


def apply_tables(repo_root: Path) -> dict[str, int]:
    """Validate zero conflicts and idempotently apply Warrior ItemList & SkillData rows."""
    validate_no_conflicts(repo_root)

    _upsert_item_csv(repo_root / "Servidor/Data/Common/ItemList.csv")
    _upsert_item_csv(repo_root / "Servidor/Data/TMSrv/ItemList.csv")
    _upsert_item_bin(
        repo_root / "Servidor/Data/Common/ItemList.bin",
        SERVER_ITEM_RECORD_SIZE,
        SERVER_ITEM_BIN_SIZE,
        is_client=False,
    )
    _upsert_item_bin(
        repo_root / "Servidor/Data/DBSrv/ItemList.bin",
        SERVER_ITEM_RECORD_SIZE,
        SERVER_ITEM_BIN_SIZE,
        is_client=False,
    )
    _upsert_item_bin(
        repo_root / "v769ClientRelease/ItemList.bin",
        CLIENT_ITEM_RECORD_SIZE,
        CLIENT_ITEM_BIN_SIZE,
        is_client=True,
    )

    _upsert_skill_csv(repo_root / "Servidor/Data/Common/skilldata.csv")
    _upsert_skill_csv(repo_root / "Servidor/Data/TMSrv/skilldata.csv")
    _upsert_skill_bin(repo_root / "v769ClientRelease/SkillData.bin")

    return {
        "warrior_items": len(WARRIOR_ITEMS),
        "transcendence_books": len(TRANSCENDENCE_BOOK_ITEMS),
        "total_items": len(WYDM_ITEMS),
        "warrior_skills": len(WARRIOR_SKILLS),
    }


def check_tables(repo_root: Path) -> tuple[bool, list[str]]:
    """Verify all CSV & BIN tables contain exact synchronized WYD M items and skills."""
    errors: list[str] = []

    # 1. Check ItemList CSVs
    for rel in ("Servidor/Data/Common/ItemList.csv", "Servidor/Data/TMSrv/ItemList.csv"):
        p = repo_root / rel
        if not p.is_file():
            errors.append(f"Missing {rel}")
            continue
        _, by_id = _parse_item_csv_entries(p)
        for item_id, spec in WYDM_ITEMS_BY_ID.items():
            expected_row = format_item_csv_row(spec)
            if item_id not in by_id:
                errors.append(f"{rel}: missing WYD M item ID {item_id} ({spec.name})")
            elif by_id[item_id].strip() != expected_row:
                errors.append(f"{rel}: mismatch at ID {item_id}")

    # 2. Check ItemList BINs (140B server / 164B client)
    bin_specs = (
        ("Servidor/Data/Common/ItemList.bin", SERVER_ITEM_RECORD_SIZE, SERVER_ITEM_BIN_SIZE, False),
        ("Servidor/Data/DBSrv/ItemList.bin", SERVER_ITEM_RECORD_SIZE, SERVER_ITEM_BIN_SIZE, False),
        ("v769ClientRelease/ItemList.bin", CLIENT_ITEM_RECORD_SIZE, CLIENT_ITEM_BIN_SIZE, True),
    )
    for rel, rec_sz, exp_sz, is_client in bin_specs:
        p = repo_root / rel
        if not p.is_file():
            errors.append(f"Missing {rel}")
            continue
        raw = p.read_bytes()
        if len(raw) != exp_sz:
            errors.append(f"{rel}: size {len(raw)} != expected {exp_sz}")
            continue
        dec = xor5a(raw[:-4])
        packer = pack_client_item_record if is_client else pack_server_item_record
        for item_id, spec in WYDM_ITEMS_BY_ID.items():
            actual = dec[item_id * rec_sz : (item_id + 1) * rec_sz]
            if actual != packer(spec):
                errors.append(f"{rel}: binary record mismatch at ID {item_id} ({spec.name})")

    # 3. Check SkillData CSVs + Sephira 96..102 preservation
    for rel in ("Servidor/Data/Common/skilldata.csv", "Servidor/Data/TMSrv/skilldata.csv"):
        p = repo_root / rel
        if not p.is_file():
            errors.append(f"Missing {rel}")
            continue
        by_id: dict[int, str] = {}
        for line in p.read_text(encoding="latin1").splitlines():
            parts = line.strip().split(",")
            if parts and re.fullmatch(r"\d+", parts[0].strip()):
                by_id[int(parts[0].strip())] = line.strip()
        for sid in RESERVED_SEPHIRA_SLOTS:
            if sid not in by_id or _is_empty_skill_csv_row(by_id[sid]):
                errors.append(f"{rel}: reserved 7.69 Sephira slot {sid} missing/empty")
            elif ",WR_" in by_id[sid]:
                errors.append(f"{rel}: reserved 7.69 Sephira slot {sid} overwritten by Warrior skill")
        for sid, spec in WARRIOR_SKILLS_BY_ID.items():
            expected_row = format_skill_csv_row(spec)
            if sid not in by_id:
                errors.append(f"{rel}: missing Warrior skill slot {sid} ({spec.name})")
            elif by_id[sid] != expected_row:
                errors.append(f"{rel}: mismatch at Warrior skill slot {sid}")

    # 4. Check Client SkillData.bin (104B x 248 + 4B)
    skill_bin = repo_root / "v769ClientRelease/SkillData.bin"
    if not skill_bin.is_file():
        errors.append("Missing v769ClientRelease/SkillData.bin")
    else:
        raw = skill_bin.read_bytes()
        if len(raw) != CLIENT_SKILL_BIN_SIZE:
            errors.append(
                f"v769ClientRelease/SkillData.bin: size {len(raw)} != expected {CLIENT_SKILL_BIN_SIZE}"
            )
        else:
            dec = xor5a(raw[:-4])
            for sid in RESERVED_SEPHIRA_SLOTS:
                rec = dec[sid * CLIENT_SKILL_RECORD_SIZE : (sid + 1) * CLIENT_SKILL_RECORD_SIZE]
                if not any(b != 0 for b in rec):
                    errors.append(f"v769ClientRelease/SkillData.bin: Sephira slot {sid} is empty")
            for sid, spec in WARRIOR_SKILLS_BY_ID.items():
                actual = dec[sid * CLIENT_SKILL_RECORD_SIZE : (sid + 1) * CLIENT_SKILL_RECORD_SIZE]
                if actual != pack_client_skill_record(spec):
                    errors.append(
                        f"v769ClientRelease/SkillData.bin: binary record mismatch at slot {sid} ({spec.name})"
                    )

    return (len(errors) == 0), errors


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Build and validate synchronized WYD M Warrior ItemList & SkillData tables."
    )
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--check", action="store_true", help="Verify tables without modifying files.")
    mode.add_argument("--apply", action="store_true", help="Validate zero conflicts and apply Warrior rows.")
    parser.add_argument(
        "--repo-root",
        type=Path,
        default=Path(__file__).resolve().parents[2],
        help="Repository root directory.",
    )
    args = parser.parse_args(argv)

    if args.apply:
        try:
            summary = apply_tables(args.repo_root)
        except ValueError as exc:
            print(f"[build_wydm_tables] ERROR: {exc}", file=sys.stderr)
            return 1
        print(
            f"[build_wydm_tables] applied warrior_items={summary['warrior_items']} "
            f"transcendence_books={summary['transcendence_books']} "
            f"warrior_skills={summary['warrior_skills']}"
        )

    ok, errors = check_tables(args.repo_root)
    if not ok:
        for err in errors:
            print(f"[build_wydm_tables] CHECK FAIL: {err}", file=sys.stderr)
        return 1
    print(
        f"[build_wydm_tables] CHECK OK: items={len(WYDM_ITEMS)} "
        f"(warrior={len(WARRIOR_ITEMS)} EF_CLASS=0x10, transcendence_books={len(TRANSCENDENCE_BOOK_ITEMS)} 6130..6134; 140B srv / 164B cli), "
        f"skills={len(WARRIOR_SKILLS)} (104B cli, slots {WARRIOR_BASE_SKILL_START}..{WARRIOR_BASE_SKILL_END}, "
        f"Sephira 96..102 intact)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
