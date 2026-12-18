#!/usr/bin/env python3
"""
M2 Wanzer Free Battle Mode GDAT patch builder for LEFT ALIVE.

Builds a non-invasive override archive (`mods/GxArchivedFile004.mod.dat`) from
the official `GxArchivedFile004.dat` + `GxArchivedFile003.dat` archives:
  1. Overrides `playerWapPlacementData%03d` for all supported Wanzer chapters
     using a deterministic fixed-size BILZ flag=0 (uncompressed) dt2 encoding
     so the C++ runtime plugin can hot-swap Wanzer chassis & 4 weapon slots
     in-place without rebuilding the GDAT index or restarting the game.
  2. Merges full Wanzer weapon/AI preload rows into `missionUnit%03d` and
     `wap001`/`wap002`/`wap003` audio rows into `missionSound%03d` so any
     chassis + weapon combo renders and sounds properly on every chapter.
  3. Compiles and injects M2 initialization Lua scripts (`MISSION_%03d_0000`)
     as byte-exact LuaJIT 2.0 bytecode (.luac) + source (.lua) that:
       - Disable story auto-save (`l_setAutoSaveEnable(false)`)
       - Unlock all 4 weapon slots & boarding/leaving
       - Optionally auto-board the selected Wanzer (`l_rideWap`)
       - Spawn immediate combat squads (e.g. Ch010 plaza infantry + tanks + enemy WAP)

Usage:
    python tools/build_m2_patch.py \
        --wanzer playerWAP \
        --r-arm 5010 --l-arm 5300 --r-shd 5200 --l-shd 5100 \
        --output "E:/SteamLibrary/steamapps/common/LEFT ALIVE/game/bin/win/mods/GxArchivedFile004.mod.dat"
"""

import argparse
import json
import os
import struct
import sys
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

REPO_ROOT = Path(__file__).resolve().parent.parent
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from tools.dt2_tool import (
    DT2_H2,
    compress_dt2_blob,
    decode_dt2_blob,
    decompress_dt2_blob,
    encode_dt2_blob,
    encode_dt2_body,
)
from tools.gdat_tool import gdat_hash, iter_gdat_entries, patch_gdat_archive
from tools.luajit_tool import LUA_H2, LUAC_H2, compile_lua_source

DEFAULT_GAME_RES = Path(r"E:\SteamLibrary\steamapps\common\LEFT ALIVE\game\resource\masterWin64")
DEFAULT_MOD_OUT = Path(
    r"E:\SteamLibrary\steamapps\common\LEFT ALIVE\game\bin\win\mods\GxArchivedFile004.mod.dat"
)
DEFAULT_CATALOG_PATH = REPO_ROOT / "data" / "game_catalog.json"

VALID_WANZER_PRESETS = (
    "playerWAP",         # Volk (wap001)
    "playerOldWAP",      # Zenith HW2 (wap002)
    "playerWAP_G",       # Zhelanie P3 Garmoniya Green (wap003)
    "playerWAP_B",       # Zhelanie P3 Variant B (wap003)
    "playerWAP_W",       # Zhelanie P3 White (wap003)
    "playerWAP_Broken",  # Zhelanie P3 Battle-Damaged (wap003_broken)
)

# Combined 4-byte-aligned byte budget for col[1] (pad tag) + col[2] (preset_id)
# in row[1] of playerWapPlacementData%03d. Keeping this constant guarantees
# identical dt2 byte length across all chassis and weapon swaps!
FIXED_PRESET_AND_PAD_BYTES = 48
PAD_PREFIX = "LAMOD:"

# All 16 story chapters (11 native Wanzer chapters + 5 pure pedestrian chapters enabled in M3).
# mission_script_id is verified from each chapter's official scriptDataList%03d / PROGRESS_%03d_0000.
# mod_wap_id uses an unused ID (9 for Ch010..120/140/141, 2 for Ch130) + groupID=900
# spawned via l_addPlayerWapGroup(900) so Continue save files can NEVER overwrite
# our custom 4-slot weapon loadout with stale saved weapon state from id=0!
# For pure pedestrian chapters (base_wap_id=None), spawn_point_id=1 uses the verified
# outdoor player start point (POINT_DATA_TYPE_PLAYER_SPAWN_POINT) in chapterXXX_level.
MOD_WAP_GROUP_ID = 900
MOD_WAP_RESUPPLY_GROUPS = (900, 901, 902)
WAVE_GROUP_IDS = (9101, 9102, 9103, 9104, 9105)
DEFAULT_AMMO_MULTIPLIER = 5
MISSION_PARAM_ROW10_SIG = "LAMOD_MP_ROW10:"

# Standard player Wanzer ammo-bearing weapons boosted by DEFAULT_AMMO_MULTIPLIER in equipParam col[14]
# (excludes enemy-only weapons and 999/9999 arcade debug weapons).
PLAYER_WAP_AMMO_BOOST_IDS = {
    5010,  # Machine Gun (600 -> 1800)
    5020,  # Shotgun (30 -> 90)
    5030,  # Rifle (180 -> 540)
    5032,  # Heavy-Ammo Rifle (800 -> 2400)
    5100,  # Missile Pod L (30 -> 90)
    5101,  # Missile Pod R (30 -> 90)
    5104,  # Broken Zhelanie Missile L (30 -> 90)
    5200,  # Railgun (8 -> 24)
    5210,  # Gatling L (250 -> 750)
    5211,  # Gatling R (250 -> 750)
    5220,  # Rocket Pod L (54 -> 162)
    5221,  # Rocket Pod R (54 -> 162)
    5230,  # Grenade Launcher L (24 -> 72)
    5231,  # Grenade Launcher R (24 -> 72)
    5240,  # EMP Grenade L (5 -> 15)
    5241,  # EMP Grenade R (5 -> 15)
    5410,  # Pile Bunker (6 -> 18)
    5500,  # Heavy Rifle 2H (12 -> 36)
    5510,  # Bazooka 2H (15 -> 45)
}

# Verified 28-column enemyPlacementData templates extracted from official Ch010/Ch130/Ch141 tables.
# Format: (category_col4, preset_col5, ai_param_col6, weapons_col12_15, cost_col26, is_boss)
ENEMY_WAVE_TEMPLATES: Dict[str, Tuple[int, str, int, Tuple[int, int, int, int], int, bool]] = {
    "ene_normal": (0, "ene_normal", 19,   (5300,   255,    255,    255),    200, False),
    "ene_elite":  (0, "ene_elite",  11,   (5320,   255,    21000,  255),    200, False),
    "drone001":   (1, "drone001",   22,   (999000, 999100, 255,    255),    100, False),
    "tank01":     (4, "tank01",     100,  (980000, 980100, 980200, 255),    400, False),
    "enemyWAP_G": (2, "enemyWAP_G", 222,  (501100, 530000, 255,    510200), 500, False),
    "enemyWAP_B": (2, "enemyWAP_B", 222,  (502100, 530000, 522300, 523200), 500, False),
    "enemyWAP":   (2, "enemyWAP",   222,  (502100, 530000, 522300, 522200), 500, False),
    "bossWAP_R":  (2, "bossWAP_R",  5000, (700000, 255,    700100, 255),    500, True),
    "bossWAP_B":  (2, "bossWAP_B",  5010, (700000, 255,    700100, 255),    900, True),
}

# Curated front-line outdoor spawn points (spawn_point_id, col21_patrol_id) for flagship maps.
CURATED_WAVE_POINTS: Dict[int, Dict[str, List[Tuple[int, int]]]] = {
    10: {
        "inf":  [(1000, 100), (1001, 101), (1002, 102), (1003, 103), (1004, 100), (1005, 101)],
        "mech": [(300, 1), (1011, 21), (1012, 22), (306, 3), (302, 11), (1013, 23)],
    },
    130: {
        # Starting avenue streamed-in spawn points (verified active at mission start, unlike far-zone 500..505)
        "inf":  [(1, 1), (2, 1), (3, 1), (101, 100), (111, 110), (112, 111)],
        "mech": [(12001, 101), (12002, 211), (12003, 212), (101, 100), (111, 110), (112, 111)],
    },
    141: {
        "inf":  [(10000, 10000), (10001, 10000), (10002, 10000), (10003, 10000), (10004, 10000)],
        "mech": [(400, 101), (10000, 10000), (10002, 10000), (10006, 10000)],
    },
}

# Fixed-capacity byte layout for missionParamData Row 1 (col[0] == 10, total 256 bytes).
# Must stay 100% synchronized with kMissionParamRow1Slots in src/plugin/core/gdat_patcher.cpp.
MISSION_PARAM_ROW1_LAYOUT: List[Tuple[int, int, str]] = [
    (0,   4,  "i16"),      # col[0]:  Mission ID (always 10 for New Game entry)
    (4,   20, "str"),      # col[1]:  Unique signature "LAMOD_MP_ROW10:"
    (24,  4,  "i16"),      # col[2]:  Target chapter data/event ID (10..141)
    (28,  4,  "i16"),      # col[3]:  Target chapter data/event ID (10..141)
    (32,  4,  "i16"),      # col[4]:  Navigation map ID (10,20,30,40,50,60)
    (36,  4,  "i16"),      # col[5]:  Minimap UI ID (10,20,30,40,50,60)
    (40,  48, "str"),      # col[6]:  Loading screen missionStart key
    (88,  4,  "i16"),      # col[7]:  200
    (92,  4,  "opt_i16"),  # col[8]:  Next chapter ID (or None)
    (96,  4,  "opt_u8"),   # col[9]:  Flag (1 or None)
    (100, 4,  "u8"),       # col[10]: 1
    (104, 24, "opt_str"),  # col[11]: AI path point filename (or None)
    (128, 4,  "u8"),       # col[12]: 1
    (132, 4,  "opt_u8"),   # col[13]: Flag (2 or None)
    (136, 12, "str"),      # col[14]: Protagonist model ("chr001"/"chr002"/"chr003")
    (148, 4,  "u8"),       # col[15]: Protagonist variant flag (0 or 1)
    (152, 28, "opt_str"),  # col[16]: Alert map global flag (or None)
    (180, 16, "opt_str"),  # col[17]: NPC extraction graph name (or None)
    (196, 28, "str"),      # col[18]: Weather ambient sound bank
    (224, 24, "str"),      # col[19]: Outdoor reverb preset
    (248, 4,  "u8"),       # col[20]: 1
    (252, 4,  "u8"),       # col[21]: 0 (never hold loading screen waiting for opening RTD)
]
MISSION_PARAM_ROW1_BYTES = 256

SUPPORTED_M3_CHAPTERS: Dict[int, Dict[str, Any]] = {
    10:  {"base_wap_id": 0,    "mod_wap_id": 9, "spawn_point_id": None, "mission_script_id": 500,    "extra_enemy_groups": [10, 20, 70], "play_wap_bgm": True, "native_wap": True},
    20:  {"base_wap_id": None, "mod_wap_id": 9, "spawn_point_id": 1,    "mission_script_id": 500,    "extra_enemy_groups": [],           "play_wap_bgm": True, "native_wap": False},
    21:  {"base_wap_id": None, "mod_wap_id": 9, "spawn_point_id": 1,    "mission_script_id": 500,    "extra_enemy_groups": [],           "play_wap_bgm": True, "native_wap": False},
    30:  {"base_wap_id": 0,    "mod_wap_id": 9, "spawn_point_id": None, "mission_script_id": 100001, "extra_enemy_groups": [20, 200],    "play_wap_bgm": True, "native_wap": True},
    40:  {"base_wap_id": None, "mod_wap_id": 9, "spawn_point_id": 1,    "mission_script_id": 100001, "extra_enemy_groups": [],           "play_wap_bgm": True, "native_wap": False},
    50:  {"base_wap_id": None, "mod_wap_id": 9, "spawn_point_id": 1,    "mission_script_id": 100001, "extra_enemy_groups": [],           "play_wap_bgm": True, "native_wap": False},
    60:  {"base_wap_id": 0,    "mod_wap_id": 9, "spawn_point_id": None, "mission_script_id": 500,    "extra_enemy_groups": [100],        "play_wap_bgm": True, "native_wap": True},
    70:  {"base_wap_id": 0,    "mod_wap_id": 9, "spawn_point_id": None, "mission_script_id": 500,    "extra_enemy_groups": [],           "play_wap_bgm": True, "native_wap": True},
    80:  {"base_wap_id": 0,    "mod_wap_id": 9, "spawn_point_id": None, "mission_script_id": 100001, "extra_enemy_groups": [],           "play_wap_bgm": True, "native_wap": True},
    90:  {"base_wap_id": 0,    "mod_wap_id": 9, "spawn_point_id": None, "mission_script_id": 100001, "extra_enemy_groups": [1, 10, 121], "play_wap_bgm": True, "native_wap": True},
    100: {"base_wap_id": 2,    "mod_wap_id": 9, "spawn_point_id": None, "mission_script_id": 100001, "extra_enemy_groups": [],           "play_wap_bgm": True, "native_wap": True},
    110: {"base_wap_id": 0,    "mod_wap_id": 9, "spawn_point_id": None, "mission_script_id": 500,    "extra_enemy_groups": [100, 200],   "play_wap_bgm": True, "native_wap": True},
    120: {"base_wap_id": 0,    "mod_wap_id": 9, "spawn_point_id": None, "mission_script_id": 100001, "extra_enemy_groups": [],           "play_wap_bgm": True, "native_wap": True},
    130: {"base_wap_id": 0,    "mod_wap_id": 2, "spawn_point_id": None, "mission_script_id": 500,    "extra_enemy_groups": [],           "play_wap_bgm": True, "native_wap": True},
    140: {"base_wap_id": 0,    "mod_wap_id": 9, "spawn_point_id": None, "mission_script_id": 100001, "extra_enemy_groups": [],           "play_wap_bgm": True, "native_wap": True},
    141: {"base_wap_id": None, "mod_wap_id": 9, "spawn_point_id": 1,    "mission_script_id": 100001, "extra_enemy_groups": [10, 20],     "play_wap_bgm": True, "native_wap": False},
}

# Backwards-compatible alias used by existing M2 tests/tools
SUPPORTED_M2_CHAPTERS = SUPPORTED_M3_CHAPTERS


def aligned_utf8_len(text: str) -> int:
    raw_len = len(text.encode("utf-8")) + 1
    return (raw_len + 3) & ~3


def make_fixed_pad_string(preset_id: str) -> str:
    """
    Create a col[1] comment string such that:
        aligned_utf8_len(col[1]) + aligned_utf8_len(preset_id) == FIXED_PRESET_AND_PAD_BYTES
    """
    preset_bytes = aligned_utf8_len(preset_id)
    target_pad_bytes = FIXED_PRESET_AND_PAD_BYTES - preset_bytes
    if target_pad_bytes < aligned_utf8_len(PAD_PREFIX):
        raise ValueError(
            f"Preset '{preset_id}' ({preset_bytes}B aligned) exceeds fixed slot budget "
            f"({FIXED_PRESET_AND_PAD_BYTES}B)"
        )
    # Exact string length whose null-terminated 4-byte aligned size equals target_pad_bytes:
    # len(s) + 1 == target_pad_bytes  ->  len(s) == target_pad_bytes - 1
    spaces_needed = (target_pad_bytes - 1) - len(PAD_PREFIX)
    pad_str = PAD_PREFIX + (" " * spaces_needed)
    assert aligned_utf8_len(pad_str) + preset_bytes == FIXED_PRESET_AND_PAD_BYTES
    return pad_str


def get_resupply_slots(mod_wap_id: int) -> List[Tuple[int, int]]:
    """
    Return 3 safe player Wanzer slots strictly within engine ID range `0..9`
    (max 10 rows total) so F9 can drop fresh full-HP/full-ammo reserve Wanzers
    WITHOUT ever calling the crashing `l_leaveWap()` / `l_killPlayerWap()` APIs:
      - Standard chapters (`mod_wap_id == 9`, vanilla IDs <= 4): (9,900), (8,901), (7,902)
      - Ch130 (`mod_wap_id == 2`, reusing disabled spawn-pt-2 rows 0 & 1): (2,900), (0,901), (1,902)
    """
    if int(mod_wap_id) == 2:
        return [(2, 900), (0, 901), (1, 902)]
    if int(mod_wap_id) < 2:
        return [(int(mod_wap_id), 900)]
    return [(int(mod_wap_id), 900), (int(mod_wap_id) - 1, 901), (int(mod_wap_id) - 2, 902)]


def patch_player_wap_dt2(
    original_raw: bytes,
    preset_id: str,
    weapon_r_arm: int,
    weapon_l_arm: int,
    weapon_r_shd: int,
    weapon_l_shd: int,
    base_wap_id: Optional[int] = 0,
    mod_wap_id: int = 9,
    spawn_point_id: Optional[int] = None,
) -> bytes:
    """
    Inject 4 rotating Mod Wanzer rows (groups 900..903) into `playerWapPlacementData%03d`:
      - Slot 0: (mod_wap_id, groupID=900) — initial sortie Wanzer
      - Slots 1..3: (10..12, groupID=901..903) — fresh full-HP/full-ammo resupply Wanzers
      - For native Wanzer chapters: clones primary player Wanzer spawn point (col[4])
        and moves the original row to inactive groupID=9999 so they do not overlap.
      - For pure pedestrian chapters: synthesizes complete 13-column rows anchored at
        the verified outdoor player start point (`spawn_point_id`, default 1).

    Uses BILZ flag=0 (uncompressed) and identical 48-byte `LAMOD:` fixed-size encoding
    on all 4 slots so the output blob size is 100% invariant across all preset/weapon swaps
    and C++ hot-swap updates all 4 resupply slots simultaneously.
    """
    if preset_id not in VALID_WANZER_PRESETS:
        raise ValueError(f"Unknown Wanzer preset '{preset_id}'. Valid: {VALID_WANZER_PRESETS}")
    for slot_name, wid in [
        ("r_arm", weapon_r_arm),
        ("l_arm", weapon_l_arm),
        ("r_shd", weapon_r_shd),
        ("l_shd", weapon_l_shd),
    ]:
        if not (0 <= wid <= 32767):
            raise ValueError(f"Weapon ID for {slot_name} out of int16 range: {wid}")

    dec = decode_dt2_blob(original_raw, typed=True)
    rows = dec["rows"]
    if len(rows) < 1:
        rows = [[]]

    has_native_rows = (base_wap_id is not None) and (len(rows) >= 2)
    if has_native_rows:
        base_idx = 1
        for idx in range(1, len(rows)):
            row = rows[idx]
            if row and row[0]["v"] == base_wap_id:
                base_idx = idx
                break

        base_row = [dict(c) for c in rows[base_idx]]
        while len(base_row) < 13:
            base_row.append({"t": 8, "v": None})

        template_row = [dict(c) for c in base_row]
        base_spawn_pt = base_row[4]["v"] if len(base_row) > 4 else None
        # Move original base_row AND any other active group=0 row sharing the same spawn point
        # (e.g. Ch130 id=1 at spawn_point=2) to inactive groupID=9999 so two Wanzers never overlap.
        base_row[3] = {"t": 6, "v": 9999}
        rows[base_idx] = base_row
        for idx in range(1, len(rows)):
            if idx == base_idx:
                continue
            r = rows[idx]
            if r and len(r) > 4 and r[3].get("v") == 0 and r[4].get("v") == base_spawn_pt:
                r[3] = {"t": 6, "v": 9999}
    else:
        # Pure pedestrian chapter (Ch020, Ch021, Ch040, Ch050, Ch141): synthesize full 13-col template
        pt_id = int(spawn_point_id) if spawn_point_id is not None else 1
        template_row = [
            {"t": 5, "v": int(mod_wap_id)},
            {"t": 0, "v": make_fixed_pad_string(preset_id)},
            {"t": 0, "v": preset_id},
            {"t": 6, "v": int(MOD_WAP_GROUP_ID)},
            {"t": 6, "v": pt_id} if pt_id > 255 else {"t": 5, "v": pt_id},
            {"t": 5, "v": 0},
            {"t": 5, "v": 1},
            {"t": 6, "v": 751},
            {"t": 6, "v": int(weapon_r_arm)},
            {"t": 6, "v": int(weapon_l_arm)},
            {"t": 6, "v": int(weapon_r_shd)},
            {"t": 6, "v": int(weapon_l_shd)},
            {"t": 5, "v": 1},
        ]

    # Populate all 4 rotating resupply slots with deterministic fixed-size encoding
    pad_str = make_fixed_pad_string(preset_id)
    for slot_wap_id, slot_group_id in get_resupply_slots(mod_wap_id):
        mod_row = [dict(c) for c in template_row]
        mod_row[0] = {"t": 5, "v": int(slot_wap_id)}
        mod_row[1] = {"t": 0, "v": pad_str}
        mod_row[2] = {"t": 0, "v": preset_id}
        mod_row[3] = {"t": 6, "v": int(slot_group_id)}
        if spawn_point_id is not None:
            pt_id = int(spawn_point_id)
            mod_row[4] = {"t": 6, "v": pt_id} if pt_id > 255 else {"t": 5, "v": pt_id}
        mod_row[6] = {"t": 5, "v": 1}  # immediately rideable
        mod_row[8] = {"t": 6, "v": int(weapon_r_arm)}
        mod_row[9] = {"t": 6, "v": int(weapon_l_arm)}
        mod_row[10] = {"t": 6, "v": int(weapon_r_shd)}
        mod_row[11] = {"t": 6, "v": int(weapon_l_shd)}
        mod_row[12] = {"t": 5, "v": 1}

        replaced = False
        for idx in range(1, len(rows)):
            if rows[idx] and rows[idx][0]["v"] == slot_wap_id:
                rows[idx] = mod_row
                replaced = True
                break
        if not replaced:
            rows.append(mod_row)

    # CRITICAL: OROCHI 4 ResCsvParam tables perform binary search on col[0] (primary key ID).
    # Keep data rows strictly sorted in ascending order of col[0] across all 16 chapters!
    data_rows = rows[1:]
    data_rows.sort(key=lambda r: int(r[0]["v"]) if (r and isinstance(r[0].get("v"), int)) else 0)
    rows = [rows[0]] + data_rows

    dec["rows"] = rows
    dec["num_rows"] = len(rows)
    if dec.get("max_cols", 0) < len(template_row):
        dec["max_cols"] = len(template_row)
    return encode_dt2_blob(dec, force_flag=0)


def merge_preload_dt2(original_raw: bytes, extra_rows: List[List[Any]]) -> Tuple[bytes, int]:
    """
    Append missing [asset_path, type_hash_i32, ext_str] rows to a missionUnit%03d
    or missionSound%03d dt2 table. Returns (new_dt2_bytes, added_count).
    """
    dec = decode_dt2_blob(original_raw, typed=True)
    rows = dec["rows"]
    existing_paths = set()
    for r in rows:
        if r and isinstance(r[0].get("v"), str):
            existing_paths.add(r[0]["v"])

    added = 0
    for item in extra_rows:
        if len(item) < 3 or not isinstance(item[0], str):
            continue
        if item[0] in existing_paths:
            continue
        existing_paths.add(item[0])
        rows.append(
            [
                {"t": 0, "v": str(item[0])},
                {"t": 2, "v": int(item[1])},
                {"t": 0, "v": str(item[2])},
            ]
        )
        added += 1

    dec["rows"] = rows
    dec["num_rows"] = len(rows)
    if dec.get("max_cols", 0) < 3:
        dec["max_cols"] = 3
    return encode_dt2_blob(dec), added


def _typed_int_cell(value: int) -> Dict[str, Any]:
    """Choose the most compact valid signed/unsigned dt2 integer cell for `value`."""
    v = int(value)
    if 0 <= v <= 255:
        return {"t": 5, "v": v}
    if -32768 <= v <= 32767:
        return {"t": 6, "v": v}
    return {"t": 2, "v": v}


def patch_equip_param_dt2(
    original_raw: bytes,
    ammo_multiplier: int = DEFAULT_AMMO_MULTIPLIER,
) -> bytes:
    """
    Patch `asset/csv/equipParam`:
      1. Unlock Railgun (5200) col[54] from 2 -> 1 so all Wanzer frames (Volk,
         Zenith HW2, Zhelanie P3) can equip Railgun on Right Shoulder.
      2. Scale standard player Wanzer weapon ammo capacity (col[14]) by
         `ammo_multiplier` (default 3x, capped at 9999) for sustainable multi-wave combat.
    """
    dec = decode_dt2_blob(original_raw, typed=True)
    mult = max(1, int(ammo_multiplier))
    for idx in range(1, len(dec["rows"])):
        row = dec["rows"][idx]
        if not row:
            continue
        wid = row[0].get("v")
        if wid == 5200 and len(row) > 54:
            row[54] = {"t": 5, "v": 1}
        if mult > 1 and wid in PLAYER_WAP_AMMO_BOOST_IDS and len(row) > 14:
            cur_ammo = row[14].get("v")
            if isinstance(cur_ammo, int) and cur_ammo > 0:
                new_ammo = min(9999, cur_ammo * mult)
                row[14] = _typed_int_cell(new_ammo)
    return encode_dt2_blob(dec)


def select_wave_spawn_points(
    chapter_id: int,
    orig_rows: List[List[Dict[str, Any]]],
) -> Tuple[List[Tuple[int, int]], List[Tuple[int, int]]]:
    """
    Select verified outdoor `(spawn_point_id, col21_patrol_id)` pools for a chapter:
      - `inf_pts`: infantry / drone spawn points
      - `mech_pts`: tank / enemy Wanzer / Boss Svarog spawn points
    Returns `([], [])` if the chapter has no native enemy spawn points (e.g. Ch020).
    """
    if chapter_id in CURATED_WAVE_POINTS:
        cur = CURATED_WAVE_POINTS[chapter_id]
        return list(cur["inf"]), list(cur["mech"])

    inf_g0: List[Tuple[int, int]] = []
    inf_other: List[Tuple[int, int]] = []
    mech_native: List[Tuple[int, int]] = []
    seen_inf = set()
    seen_mech = set()

    for r in orig_rows[1:]:
        if len(r) < 6:
            continue
        gid = r[2].get("v")
        pt = r[3].get("v")
        preset = r[5].get("v")
        patrol = r[21].get("v") if len(r) > 21 else 0
        if not isinstance(pt, int) or pt <= 0 or not isinstance(preset, str):
            continue
        patrol_id = int(patrol) if isinstance(patrol, int) and patrol >= 0 else 0
        pair = (int(pt), patrol_id)

        if preset in ("enemyWAP", "enemyWAP_G", "enemyWAP_B", "bossWAP_R", "bossWAP_B", "tank01"):
            if pt not in seen_mech:
                seen_mech.add(pt)
                mech_native.append(pair)
        elif preset in ("ene_normal", "ene_elite", "ene_leader", "drone", "drone001"):
            if pt not in seen_inf:
                seen_inf.add(pt)
                if gid == 0:
                    inf_g0.append(pair)
                else:
                    inf_other.append(pair)

    inf_pts = (inf_g0 + inf_other)[:12]
    mech_pts = mech_native[:10]
    if not mech_pts and inf_pts:
        mech_pts = inf_pts[:6]
    if not inf_pts and mech_pts:
        inf_pts = mech_pts[:6]
    return inf_pts, mech_pts


def build_chapter_wave_plan(chapter_id: int) -> List[Dict[str, Any]]:
    """
    Build the 5 escalating Wave Skirmish definitions for a chapter:
      Wave 1 (9101): Recon Vanguard   (Infantry + Drone)
      Wave 2 (9102): Armored Column   (Tanks + Elite Squad)
      Wave 3 (9103): Wanzer Squadron  (Enemy Wanzers + Escorts)
      Wave 4 (9104): Heavy Assault    (Elite Wanzers + Tanks + Drone)
      Wave 5 (9105): Boss: Svarog     (bossWAP_R/B + Wanzer Escorts)
    """
    boss_preset = "bossWAP_R" if chapter_id == 130 else "bossWAP_B"
    boss_label = "Red Svarog" if chapter_id == 130 else "Black Svarog"
    if chapter_id == 141:
        # Compact circular Trispire Roof boss arena
        w5_units = [boss_preset, "enemyWAP_G", "ene_elite", "ene_elite"]
    else:
        w5_units = [boss_preset, "enemyWAP_G", "enemyWAP_G"]

    return [
        {
            "wave_num": 1,
            "group_id": WAVE_GROUP_IDS[0],
            "title": "Recon Vanguard",
            "units": ["ene_normal", "ene_normal", "ene_normal", "ene_elite", "drone001"],
            "boss_name": "",
        },
        {
            "wave_num": 2,
            "group_id": WAVE_GROUP_IDS[1],
            "title": "Armored Column",
            "units": ["tank01", "tank01", "ene_elite", "ene_elite", "ene_elite"],
            "boss_name": "",
        },
        {
            "wave_num": 3,
            "group_id": WAVE_GROUP_IDS[2],
            "title": "Wanzer Squadron",
            "units": ["enemyWAP_G", "enemyWAP_B", "ene_elite", "ene_elite"],
            "boss_name": "",
        },
        {
            "wave_num": 4,
            "group_id": WAVE_GROUP_IDS[3],
            "title": "Heavy Assault Force",
            "units": ["enemyWAP", "enemyWAP_B", "tank01", "tank01", "drone001"],
            "boss_name": "",
        },
        {
            "wave_num": 5,
            "group_id": WAVE_GROUP_IDS[4],
            "title": f"Boss: {boss_label}",
            "units": w5_units,
            "boss_name": boss_label,
        },
    ]


def _make_enemy_placement_row(
    enemy_id: int,
    group_id: int,
    spawn_pt: int,
    patrol_pt: int,
    preset_key: str,
    native_by_preset: Dict[str, List[Dict[str, Any]]],
    chapter_tail_template: Optional[List[Dict[str, Any]]] = None,
) -> List[Dict[str, Any]]:
    """
    Build a valid 28-column typed dt2 row for `enemyPlacementData%03d`.
    Prefers cloning an authentic native row of the same preset from the target
    chapter (preserving chapter-specific weapons and col[16..27] schema).
    """
    if preset_key in native_by_preset:
        row = [dict(c) for c in native_by_preset[preset_key]]
        while len(row) < 28:
            row.append({"t": 8, "v": None})
        row[0] = {"t": 2, "v": int(enemy_id)}
        row[2] = {"t": 6, "v": int(group_id)}
        row[3] = _typed_int_cell(spawn_pt)
        row[16] = {"t": 8, "v": None}
        row[21] = _typed_int_cell(patrol_pt)
        row[27] = {"t": 5, "v": 1}
        return row[:28]

    cat, preset, ai_param, weapons, cost, _is_boss = ENEMY_WAVE_TEMPLATES[preset_key]
    if chapter_tail_template and len(chapter_tail_template) >= 28:
        row = [dict(c) for c in chapter_tail_template[:28]]
        row[0] = {"t": 2, "v": int(enemy_id)}
        row[2] = {"t": 6, "v": int(group_id)}
        row[3] = _typed_int_cell(spawn_pt)
        row[4] = {"t": 5, "v": int(cat)}
        row[5] = {"t": 0, "v": preset}
        row[6] = _typed_int_cell(ai_param)
        row[7] = {"t": 5, "v": 0}
        row[8] = {"t": 5, "v": 0}
        row[9] = {"t": 5, "v": 0}
        row[10] = {"t": 5, "v": 0}
        row[11] = {"t": 5, "v": 0}
        row[12] = _typed_int_cell(weapons[0])
        row[13] = _typed_int_cell(weapons[1])
        row[14] = _typed_int_cell(weapons[2])
        row[15] = _typed_int_cell(weapons[3])
        row[16] = {"t": 8, "v": None}
        row[21] = _typed_int_cell(patrol_pt)
        row[26] = _typed_int_cell(cost)
        row[27] = {"t": 5, "v": 1}
        return row

    return [
        {"t": 2, "v": int(enemy_id)},                  # col[0]:  unique enemy_id (int32)
        {"t": 7, "v": None},                           # col[1]:  comment
        {"t": 6, "v": int(group_id)},                  # col[2]:  groupID (9101..9105)
        _typed_int_cell(spawn_pt),                     # col[3]:  spawn point_id
        {"t": 5, "v": int(cat)},                       # col[4]:  unit category (0=inf,1=drone,2=wap,4=tank)
        {"t": 0, "v": preset},                         # col[5]:  enemy preset name
        _typed_int_cell(ai_param),                     # col[6]:  AI parameter / behavior ID
        {"t": 5, "v": 0},                              # col[7]
        {"t": 5, "v": 0},                              # col[8]
        {"t": 5, "v": 0},                              # col[9]
        {"t": 5, "v": 0},                              # col[10]
        {"t": 5, "v": 0},                              # col[11]
        _typed_int_cell(weapons[0]),                   # col[12]: weapon slot 0
        _typed_int_cell(weapons[1]),                   # col[13]: weapon slot 1
        _typed_int_cell(weapons[2]),                   # col[14]: weapon slot 2
        _typed_int_cell(weapons[3]),                   # col[15]: weapon slot 3
        {"t": 8, "v": None},                           # col[16]
        {"t": 5, "v": 0},                              # col[17]
        {"t": 8, "v": None},                           # col[18]
        {"t": 5, "v": 0},                              # col[19]
        {"t": 8, "v": None},                           # col[20]
        _typed_int_cell(patrol_pt),                    # col[21]: patrol / defence point_id
        {"t": 8, "v": None},                           # col[22]
        {"t": 5, "v": 0},                              # col[23]
        {"t": 5, "v": 1},                              # col[24]
        {"t": 5, "v": 0},                              # col[25]
        _typed_int_cell(cost),                         # col[26]: unit weight/cost
        {"t": 5, "v": 1},                              # col[27]: active/combat flag
    ]


def patch_enemy_placement_dt2(
    original_raw: bytes,
    chapter_id: int,
) -> Tuple[bytes, List[Dict[str, Any]]]:
    """
    Append 5 escalating M4 Wave Skirmish enemy groups (groupIDs 9101..9105)
    into `enemyPlacementData%03d` while preserving all vanilla enemy rows.

    Automatically maps infantry/drone presets to ones natively preloaded in the
    chapter (e.g. `ene_elite` on Ch130, `ene_normal` on Ch010/Ch141) so no
    missing character/ragdoll/weapon preload can ever crash the engine.
    """
    dec = decode_dt2_blob(original_raw, typed=True)
    rows = dec["rows"]
    if len(rows) < 1:
        rows = [[]]

    inf_pts, mech_pts = select_wave_spawn_points(chapter_id, rows)
    if not inf_pts and not mech_pts:
        return original_raw, []

    # Remove any previously injected wave rows (idempotency) & harvest native row templates
    wave_gid_set = set(WAVE_GROUP_IDS)
    kept_rows = [rows[0]]
    native_by_preset: Dict[str, List[Dict[str, Any]]] = {}
    chapter_tail_template: Optional[List[Dict[str, Any]]] = None

    for r in rows[1:]:
        gid = r[2].get("v") if len(r) > 2 else None
        if gid in wave_gid_set:
            continue
        kept_rows.append(r)
        if len(r) >= 28:
            pr = r[5].get("v")
            if isinstance(pr, str) and pr not in native_by_preset:
                native_by_preset[pr] = r
            if chapter_tail_template is None:
                chapter_tail_template = r

    # Resolve safe infantry/drone aliases to presets already preloaded in this chapter
    def resolve_preset(preset_key: str) -> str:
        if preset_key == "ene_normal" and "ene_normal" not in native_by_preset and "ene_elite" in native_by_preset:
            return "ene_elite"
        if preset_key == "ene_elite" and "ene_elite" not in native_by_preset and "ene_normal" in native_by_preset:
            return "ene_normal"
        if preset_key == "drone001" and "drone001" not in native_by_preset and "drone" in native_by_preset:
            return "drone"
        return preset_key

    wave_plan = build_chapter_wave_plan(chapter_id)
    wave_defs: List[Dict[str, Any]] = []

    for w in wave_plan:
        w_num = w["wave_num"]
        gid = w["group_id"]
        enemy_ids: List[int] = []
        boss_id = 0
        inf_cursor = 0
        mech_cursor = 0

        for idx_u, raw_preset_key in enumerate(w["units"]):
            preset_key = resolve_preset(raw_preset_key)
            eid = 70000 + w_num * 100 + (idx_u + 1)
            is_heavy = preset_key in ("tank01", "enemyWAP", "enemyWAP_G", "enemyWAP_B", "bossWAP_R", "bossWAP_B")
            if is_heavy:
                spawn_pt, patrol_pt = mech_pts[mech_cursor % len(mech_pts)]
                mech_cursor += 1
            else:
                spawn_pt, patrol_pt = inf_pts[inf_cursor % len(inf_pts)]
                inf_cursor += 1

            kept_rows.append(
                _make_enemy_placement_row(
                    eid,
                    gid,
                    spawn_pt,
                    patrol_pt,
                    preset_key,
                    native_by_preset=native_by_preset,
                    chapter_tail_template=chapter_tail_template,
                )
            )
            enemy_ids.append(eid)
            if raw_preset_key in ENEMY_WAVE_TEMPLATES and ENEMY_WAVE_TEMPLATES[raw_preset_key][5]:
                boss_id = eid

        wave_defs.append(
            {
                "wave_num": w_num,
                "group_id": gid,
                "title": w["title"],
                "enemy_ids": enemy_ids,
                "boss_id": boss_id,
                "boss_name": w["boss_name"],
            }
        )

    # CRITICAL: OROCHI 4 ResCsvParam tables perform binary search on col[0] (enemy_id).
    # All 16 vanilla enemyPlacementData tables are strictly ascending by col[0]; appending
    # wave IDs (70101..70503) after vanilla tail rows (1000000/1000001) broke binary search!
    data_rows = kept_rows[1:]
    data_rows.sort(key=lambda r: int(r[0]["v"]) if (r and isinstance(r[0].get("v"), int)) else 0)
    kept_rows = [kept_rows[0]] + data_rows

    dec["rows"] = kept_rows
    dec["num_rows"] = len(kept_rows)
    if dec.get("max_cols", 0) < 28:
        dec["max_cols"] = 28
    return encode_dt2_blob(dec), wave_defs


def _encode_fixed_mission_param_row1(target_row_vals: List[Any]) -> Tuple[bytes, bytes]:
    """
    Encode missionParamData Row 1 (col[0] == 10, New Game entry) into a fixed
    256-byte data payload + 44-byte meta tag array (22 uint16 tags) matching
    MISSION_PARAM_ROW1_LAYOUT.

    Preserves col[0] = 10 and col[1] = "LAMOD_MP_ROW10:" while mirroring
    col[2..20] from `target_row_vals` and forcing col[21] = 0 (no RTD hold).
    """
    vals = list(target_row_vals)
    while len(vals) < 22:
        vals.append(None)
    vals[0] = 10
    vals[1] = MISSION_PARAM_ROW10_SIG
    vals[21] = 0

    row_payload = bytearray(MISSION_PARAM_ROW1_BYTES)
    meta_tags = bytearray()

    for c_idx, (off, cap, kind) in enumerate(MISSION_PARAM_ROW1_LAYOUT):
        v = vals[c_idx]
        if v is None:
            if not kind.startswith("opt_"):
                raise ValueError(f"missionParamData Row 1 col[{c_idx}] ({kind}) cannot be None")
            meta_tags.extend(struct.pack("<H", 0x8000))
            continue

        if kind in ("i16", "opt_i16"):
            struct.pack_into("<h", row_payload, off, int(v))
            dtype = 6
        elif kind in ("u8", "opt_u8"):
            struct.pack_into("<B", row_payload, off, int(v))
            dtype = 5
        elif kind in ("str", "opt_str"):
            raw_s = str(v).encode("utf-8") + b"\x00"
            if len(raw_s) > cap:
                raise ValueError(
                    f"missionParamData Row 1 col[{c_idx}] string '{v}' ({len(raw_s)}B) exceeds {cap}B slot"
                )
            row_payload[off : off + len(raw_s)] = raw_s
            dtype = 0
        else:
            raise ValueError(f"Unsupported slot kind: {kind}")

        tag = ((dtype & 0xF) << 12) | (off & 0xFFF)
        meta_tags.extend(struct.pack("<H", tag))

    return bytes(meta_tags), bytes(row_payload)


def patch_mission_param_dt2(
    original_raw: bytes,
    target_chapters: List[int],
    start_chapter: int = 10,
) -> bytes:
    """
    Patch `asset/mission/csv/missionParamData` as an uncompressed fixed-size
    BILZ flag=0 dt2 blob:
      1. Sets col[21] = 0 for all target M3 chapters so skipping opening RTD
         cutscenes dismisses the 2D loading screen immediately.
      2. Encodes Row 1 (col[0] == 10, the Title Menu `New Game` entry) using the
         fixed 256-byte MISSION_PARAM_ROW1_LAYOUT mirroring `start_chapter`,
         allowing the C++ runtime plugin to hot-swap the `New Game` target map
         to ANY of the 16 story chapters in-place with 100% invariant byte size.
    """
    hdr, _orig_body, _flag = decompress_dt2_blob(original_raw)
    dec = decode_dt2_blob(original_raw, typed=True)
    rows = dec["rows"]
    target_set = set(target_chapters)

    # Locate the native template row for start_chapter and clear col[21] for all target chapters
    start_vals: Optional[List[Any]] = None
    for idx in range(1, len(rows)):
        row = rows[idx]
        if not row:
            continue
        ch_id = row[0].get("v")
        if ch_id in target_set and len(row) > 21:
            row[21] = {"t": 5, "v": 0}
        if ch_id == start_chapter:
            start_vals = [c.get("v") for c in row]

    if start_vals is None:
        raise ValueError(f"start_chapter {start_chapter} not found in missionParamData")

    # Serialize full dt2 body using custom fixed 256-byte slot encoding for Row 1 (col[0] == 10)
    num_rows = len(rows)
    max_cols = max(int(dec.get("max_cols", 22)), 22)
    meta_start = 8 + num_rows * 8

    # Ensure Row 1 always has 22 columns
    total_cells = sum(22 if r_idx == 1 else len(r) for r_idx, r in enumerate(rows))
    data_start = meta_start + total_cells * 2

    row_descs = bytearray()
    meta_buf = bytearray()
    data_buf = bytearray()

    for r_idx, row in enumerate(rows):
        cur_meta_off = meta_start + len(meta_buf)
        cur_data_off = data_start + len(data_buf)

        if r_idx == 1:
            col_cnt = 22
            r1_meta, r1_payload = _encode_fixed_mission_param_row1(start_vals)
            meta_buf.extend(r1_meta)
            data_buf.extend(r1_payload)
        else:
            col_cnt = len(row)
            row_payload = bytearray()
            for cell in row:
                dtype = int(cell["t"])
                val = cell.get("v")
                if dtype in (7, 8):
                    rel = 0
                else:
                    rel = len(row_payload)
                    if dtype == 0:
                        raw_s = str(val).encode("utf-8") + b"\x00"
                        aligned_len = (len(raw_s) + 3) & ~3
                        row_payload.extend(raw_s)
                        if aligned_len > len(raw_s):
                            row_payload.extend(b"\x00" * (aligned_len - len(raw_s)))
                    elif dtype == 1:
                        row_payload.extend(struct.pack("<q", int(val)))
                    elif dtype == 2:
                        row_payload.extend(struct.pack("<i", int(val)))
                    elif dtype == 3:
                        u32 = int(val, 16) if isinstance(val, str) else int(val)
                        row_payload.extend(struct.pack("<I", u32 & 0xFFFFFFFF))
                    elif dtype == 4:
                        row_payload.extend(struct.pack("<f", float(val)))
                    elif dtype == 5:
                        row_payload.extend(struct.pack("<B", int(val)))
                    elif dtype == 6:
                        row_payload.extend(struct.pack("<h", int(val)))
                    else:
                        raise ValueError(f"Unsupported dt2 dtype {dtype}")
                tag = ((dtype & 0xF) << 12) | (rel & 0xFFF)
                meta_buf.extend(struct.pack("<H", tag))
            data_buf.extend(row_payload)

        row_descs.extend(
            struct.pack(
                "<IBBBB",
                cur_data_off,
                col_cnt,
                cur_meta_off & 0xFF,
                (cur_meta_off >> 8) & 0xFF,
                (cur_meta_off >> 16) & 0xFF,
            )
        )

    body = struct.pack("<II", max_cols, num_rows) + bytes(row_descs) + bytes(meta_buf) + bytes(data_buf)
    return compress_dt2_blob(body, header=hdr, flag=0)


def generate_m2_progress_script(
    chapter_id: int,
    mission_script_id: int,
    disable_autosave: bool,
) -> str:
    """
    Generate PROGRESS_%03d_0000:
      - Frame 1: disable autosave and start MISSION_%03d_0000 on New Game (progress == 0).
      - Frame 20: fallback trigger `l_eventStart(1000)` (MAIN_%03d_0000) if Continue
        restored a save state where neither MISSION nor Event 1000 was active yet.
    """
    return f"""--[[============================================================================
  LeftAliveMod M2 - Progress Bootstrap (Chapter {chapter_id:03d})
============================================================================]]
local m2Tick = 0
local m2Done = false
local m2DisableSave = {"true" if disable_autosave else "false"}

function main()
    if m2Done then
        return
    end
    m2Tick = m2Tick + 1

    if m2Tick == 1 then
        if m2DisableSave then
            if l_setAutoSaveEnable then l_setAutoSaveEnable(false) end
            if l_skipEventEndAutoSaveRequest then l_skipEventEndAutoSaveRequest(true) end
            if l_setEventEndAutoSave then l_setEventEndAutoSave(false) end
        end
        local progress = l_getProgress and l_getProgress() or 0
        if progress == 0 then
            l_scriptStart({int(mission_script_id)})
        end
    elseif m2Tick == 20 then
        if not _G.__LAMOD_M2_STARTED and l_eventStart then
            l_eventStart(1000)
        end
        m2Done = true
    end
end
"""


def generate_m2_mission_script(
    chapter_id: int,
    disable_autosave: bool,
) -> str:
    """
    Generate MISSION_%03d_0000: disable story autosave, skip opening RTD cutscene,
    and immediately hand off to Event 1000 (MAIN_%03d_0000).
    """
    return f"""--[[============================================================================
  LeftAliveMod M2 - Mission Init Handoff (Chapter {chapter_id:03d})
============================================================================]]
function main()
    if {"true" if disable_autosave else "false"} then
        if l_setAutoSaveEnable then l_setAutoSaveEnable(false) end
        if l_skipEventEndAutoSaveRequest then l_skipEventEndAutoSaveRequest(true) end
        if l_setEventEndAutoSave then l_setEventEndAutoSave(false) end
    end
    l_eventStart(1000)
    l_eventEnd()
end
"""


def _format_lua_wave_table(wave_defs: List[Dict[str, Any]]) -> str:
    """Serialize chapter wave definitions into a compact Lua table literal."""
    if not wave_defs:
        return "{}"
    lines = ["{"]
    for w in wave_defs:
        ids_str = ", ".join(str(int(eid)) for eid in w["enemy_ids"])
        title_esc = str(w["title"]).replace("\\", "\\\\").replace('"', '\\"')
        boss_name_esc = str(w.get("boss_name", "")).replace("\\", "\\\\").replace('"', '\\"')
        lines.append(
            f'    {{ wave_num = {int(w["wave_num"])}, group_id = {int(w["group_id"])}, '
            f'title = "{title_esc}", boss_id = {int(w.get("boss_id", 0))}, '
            f'boss_name = "{boss_name_esc}", ids = {{ {ids_str} }} }},'
        )
    lines.append("}")
    return "\n".join(lines)


def _format_lua_slot_table(slots: List[Tuple[int, int]]) -> str:
    parts = [f"{{ id = {int(wid)}, group = {int(gid)} }}" for wid, gid in slots]
    return "{ " + ", ".join(parts) + " }"


def generate_m2_main_script(
    chapter_id: int,
    wap_id: int,
    auto_board: bool,
    disable_autosave: bool,
    extra_enemy_groups: List[int],
    play_wap_bgm: bool,
    wave_defs: Optional[List[Dict[str, Any]]] = None,
    resupply_slots: Optional[List[Tuple[int, int]]] = None,
    default_wave_mode: bool = True,
) -> str:
    """
    Generate MAIN_%03d_0000 (Event 1000) — the unified M4 Wanzer Wave Skirmish &
    Free Battle controller executed on BOTH New Game and Continue saves.
    """
    slots = resupply_slots if resupply_slots else get_resupply_slots(wap_id)
    waves = wave_defs if wave_defs is not None else []
    extra_groups_lua = "{ " + ", ".join(str(int(g)) for g in extra_enemy_groups) + " }"
    slots_lua = _format_lua_slot_table(slots)
    waves_lua = _format_lua_wave_table(waves)
    has_waves_lua = "true" if len(waves) > 0 else "false"
    default_mode_str = "wave" if (default_wave_mode and len(waves) > 0) else "free"
    play_bgm_lua = "true" if play_wap_bgm else "false"

    return f"""--[[============================================================================
  LeftAliveMod M4 - Wanzer Wave Skirmish Controller (Chapter {chapter_id:03d})
============================================================================]]
require "common"

local CHAPTER_ID = {int(chapter_id)}
local HAS_WAVES = {has_waves_lua}
local PLAY_WAP_BGM = {play_bgm_lua}
local EXTRA_FREE_GROUPS = {extra_groups_lua}
local RESUPPLY_SLOTS = {slots_lua}
local WAVES = {waves_lua}

local cfg = {{
    auto_board = {"true" if auto_board else "false"},
    disable_autosave = {"true" if disable_autosave else "false"},
    game_mode = "{default_mode_str}",
    endless_mode = true,
    auto_resupply = true,
    clear_vanilla = true,
}}

local st = {{
    sid = 0,
    seq = 0,
    state = "INIT",
    wave = 0,
    max_wave = #WAVES,
    cycle = 1,
    wave_title = "Standby",
    alive = 0,
    total = 0,
    kills = 0,
    base_kills = 0,
    elapsed = 0,
    start_time = 0,
    countdown = 0,
    boss_name = "",
    boss_hp = -1,
    resupply_count = 0,
    slot_idx = 1,
    cur_wap_id = RESUPPLY_SLOTS[1].id,
    ammo_low = 0,
    last_cmd_seq = 0,
    io_ok = 0,
    grp_num = -1,
    spawned_slots = {{ [1] = true }},
}}

local function safeCall(fn, a, b, c)
    if pcall then
        return pcall(fn, a, b, c)
    end
    return true, fn(a, b, c)
end

local function intFloor(x)
    if math and math.floor then
        return math.floor(x)
    end
    return x - (x % 1)
end

local function intCeil(x)
    if math and math.ceil then
        return math.ceil(x)
    end
    local f = x - (x % 1)
    if x > f then return f + 1 end
    return f
end

local function waitSec(sec)
    l_sleep(sec)
    coroutine.yield "Sleep"
end

local function nowSec()
    if os and os.time then
        local ok, t = safeCall(os.time)
        if ok and type(t) == "number" then
            return t
        end
    end
    return 0
end

local function parseKvLine(line)
    if not line then return nil, nil end
    if string and string.match then
        return string.match(line, "^%s*([%w_]+)%s*=%s*(%S+)%s*$")
    end
    return nil, nil
end

local function readRuntimeConfig()
    if not (io and io.open) then
        return
    end
    local ok, f = safeCall(io.open, "mods/wanzer_runtime.cfg", "r")
    if not (ok and f) then
        return
    end
    for line in f:lines() do
        local k, v = parseKvLine(line)
        if k == "auto_board" then
            cfg.auto_board = (v == "1" or v == "true")
        elseif k == "disable_autosave" then
            cfg.disable_autosave = (v == "1" or v == "true")
        elseif k == "game_mode" then
            if v == "free" or v == "wave" then
                cfg.game_mode = v
            end
        elseif k == "endless_mode" then
            cfg.endless_mode = (v == "1" or v == "true")
        elseif k == "auto_resupply" then
            cfg.auto_resupply = (v == "1" or v == "true")
        elseif k == "clear_vanilla" then
            cfg.clear_vanilla = (v == "1" or v == "true")
        end
    end
    f:close()
    if not HAS_WAVES then
        cfg.game_mode = "free"
    end
end

local function readLatestCommand(consumeOnly)
    if not (io and io.open) then
        return nil
    end
    local ok, f = safeCall(io.open, "mods/wave_cmd.txt", "r")
    if not (ok and f) then
        return nil
    end
    local cseq = 0
    local cname = nil
    for line in f:lines() do
        local k, v = parseKvLine(line)
        if k == "cmd_seq" then
            cseq = (tonumber and tonumber(v)) or 0
        elseif k == "cmd" then
            cname = v
        end
    end
    f:close()
    if cseq > st.last_cmd_seq then
        st.last_cmd_seq = cseq
        if not consumeOnly then
            return cname
        end
    end
    return nil
end

local function writeHudState()
    st.seq = st.seq + 1
    st.ammo_low = 0
    if st.start_time > 0 then
        local t = nowSec()
        if t >= st.start_time then
            st.elapsed = t - st.start_time
        end
    end
    local hasW = HAS_WAVES and 1 or 0
    local compact =
        "LAMOD_WSTATE_V1|sid=" .. st.sid ..
        "|seq=" .. st.seq ..
        "|chapter=" .. CHAPTER_ID ..
        "|mode=" .. cfg.game_mode ..
        "|state=" .. st.state ..
        "|wave=" .. st.wave ..
        "|max_wave=" .. st.max_wave ..
        "|cycle=" .. st.cycle ..
        "|wave_title=" .. st.wave_title ..
        "|alive=" .. st.alive ..
        "|total=" .. st.total ..
        "|kills=" .. st.kills ..
        "|elapsed=" .. st.elapsed ..
        "|countdown=" .. st.countdown ..
        "|boss_name=" .. st.boss_name ..
        "|boss_hp=" .. st.boss_hp ..
        "|resupply_count=" .. st.resupply_count ..
        "|wap_id=" .. st.cur_wap_id ..
        "|has_waves=" .. hasW ..
        "|grp=" .. st.grp_num ..
        "|io=" .. st.io_ok .. "|END#"
    _G.__LAMOD_WAVE_LIVE = compact

    if l_debugDrawString then
        l_debugDrawString("LAMOD_HUD|" .. compact)
    end

    if io and io.open then
        local payload =
            "sid=" .. st.sid ..
            "\\nseq=" .. st.seq ..
            "\\nchapter=" .. CHAPTER_ID ..
            "\\nmode=" .. cfg.game_mode ..
            "\\nstate=" .. st.state ..
            "\\nwave=" .. st.wave ..
            "\\nmax_wave=" .. st.max_wave ..
            "\\ncycle=" .. st.cycle ..
            "\\nwave_title=" .. st.wave_title ..
            "\\nalive=" .. st.alive ..
            "\\ntotal=" .. st.total ..
            "\\nkills=" .. st.kills ..
            "\\nelapsed=" .. st.elapsed ..
            "\\ncountdown=" .. st.countdown ..
            "\\nboss_name=" .. st.boss_name ..
            "\\nboss_hp=" .. st.boss_hp ..
            "\\nresupply_count=" .. st.resupply_count ..
            "\\nwap_id=" .. st.cur_wap_id ..
            "\\nammo_low=" .. st.ammo_low ..
            "\\nhas_waves=" .. hasW .. "\\n"
        local ok, f = safeCall(io.open, "mods/wave_state.txt", "w")
        if ok and f then
            f:write(payload)
            f:close()
            st.io_ok = 1
        end
    end
end

local function unlockWanzer(wapId)
    l_setDefectWapEquip(wapId, common.EQUIP_WAP_SLOT_RIGHT_ARM, false)
    l_setDefectWapEquip(wapId, common.EQUIP_WAP_SLOT_LEFT_ARM, false)
    l_setDefectWapEquip(wapId, common.EQUIP_WAP_SLOT_RIGHT_SHOULDER, false)
    l_setDefectWapEquip(wapId, common.EQUIP_WAP_SLOT_LEFT_SHOULDER, false)
    l_setEnableRideWap(wapId, true)
    l_setEnableLeavWap(wapId, true)
    l_setEnableRideWapLookAll(true)
end

local function spawnAndBoardSlot(slotIdx, shouldBoard)
    local slot = RESUPPLY_SLOTS[slotIdx]
    st.slot_idx = slotIdx
    st.cur_wap_id = slot.id
    if l_addPlayerWapGroup then
        l_addPlayerWapGroup(slot.group)
    end
    waitSec(0.55)
    unlockWanzer(slot.id)
    if shouldBoard then
        l_rideWap(slot.id)
        waitSec(0.35)
        if l_isRideWap and not l_isRideWap() then
            unlockWanzer(slot.id)
            l_rideWap(slot.id)
        end
    end
end

local function resupplyWanzer(autoOnly)
    -- Deploy a fresh full-HP/5x-ammo reserve Wanzer from slots 901..902 (IDs <= 9)
    -- without ejecting or destroying the active player Wanzer during live gameplay.
    local riding = (l_isRideWap and l_isRideWap() == true)
    if autoOnly and riding then
        return
    end

    local nextIdx = nil
    for i = 2, #RESUPPLY_SLOTS do
        if not st.spawned_slots[i] then
            nextIdx = i
            break
        end
    end
    if not nextIdx then
        -- All reserve slots already deployed: unlock all deployed Wanzers so player can board any
        for i = 1, #RESUPPLY_SLOTS do
            unlockWanzer(RESUPPLY_SLOTS[i].id)
        end
        if not riding then
            l_rideWap(st.cur_wap_id)
        end
        return
    end

    local prevState = st.state
    st.state = "RESUPPLY"
    writeHudState()

    st.spawned_slots[nextIdx] = true
    spawnAndBoardSlot(nextIdx, not riding)
    st.resupply_count = st.resupply_count + 1
    st.state = prevState
    writeHudState()
end

local function safeKillEnemyGroup(gid)
    if not l_killEnemyGroup then
        return
    end
    if l_isEnemyGroupExistenceCheck then
        if l_isEnemyGroupExistenceCheck(gid) == true then
            l_killEnemyGroup(gid)
        end
    end
end

local function clearAllWaveEnemies()
    for i = 1, #WAVES do
        safeKillEnemyGroup(WAVES[i].group_id)
    end
end

local function engageWaveIds(ids)
    if not l_requestAiEngage then
        return
    end
    for i = 1, #ids do
        l_requestAiEngage(ids[i])
    end
end

local function normalizeHpPercent(rate)
    if type(rate) ~= "number" or rate <= 0.0 then
        return 0
    end
    local pct
    if rate <= 1.001 then
        pct = intFloor(rate * 100.0 + 0.5)
    else
        pct = intFloor(rate + 0.5)
    end
    if pct < 0 then pct = 0 end
    if pct > 100 then pct = 100 end
    return pct
end

local function inspectWaveAlive(w)
    local alive = 0
    local bossHp = -1
    for i = 1, #w.ids do
        local eid = w.ids[i]
        local isBoss = (w.boss_id > 0 and eid == w.boss_id)
        local dead = false
        if isBoss and l_isWapBossDestroy and l_isWapBossDestroy(eid) == true then
            dead = true
        elseif l_getEnemyLifeRate then
            -- Match official common.lua isDeadGroupEnemy(): lifeRate <= 0.0 means dead
            local rate = l_getEnemyLifeRate(eid)
            if type(rate) ~= "number" or rate <= 0.0 then
                dead = true
            elseif isBoss then
                bossHp = normalizeHpPercent(rate)
            end
        elseif l_isEnemyDie and l_isEnemyDie(eid) == true then
            dead = true
        end
        if not dead then
            alive = alive + 1
            if isBoss and bossHp < 0 then
                bossHp = 100
            end
        elseif isBoss then
            bossHp = 0
        end
    end
    return alive, bossHp
end

local function spawnWave(waveIdx)
    local w = WAVES[waveIdx]
    st.wave = waveIdx
    st.wave_title = w.title
    st.total = #w.ids
    st.alive = #w.ids
    st.grp_num = -1
    st.boss_name = w.boss_name or ""
    st.boss_hp = (w.boss_id > 0) and 100 or -1
    st.countdown = 0
    st.state = "SPAWNING"
    writeHudState()

    -- Only kill group if it already exists (e.g. Endless Cycle 2+); never kill an unspawned group!
    if l_isEnemyGroupExistenceCheck and l_isEnemyGroupExistenceCheck(w.group_id) == true then
        if l_killEnemyGroup then
            l_killEnemyGroup(w.group_id)
            waitSec(0.25)
        end
    end

    if l_addEnemyGroup then
        st.state = "ADD_GRP"
        writeHudState()
        l_addEnemyGroup(w.group_id, false)
    end

    local createTicks = 0
    while l_isEnemyGroupCreating and l_isEnemyGroupCreating(w.group_id) == true and createTicks < 50 do
        waitSec(0.1)
        createTicks = createTicks + 1
    end
    -- Wait up to 2.0s for engine to register spawned enemies in group before entering FIGHT
    local settleTicks = 0
    while settleTicks < 20 do
        local gnum = l_getGroupEnemyNum and l_getGroupEnemyNum(w.group_id) or -1
        st.grp_num = gnum
        if gnum > 0 or not l_getGroupEnemyNum then
            break
        end
        waitSec(0.1)
        settleTicks = settleTicks + 1
    end
    waitSec(0.25)

    st.state = "ENGAGE"
    writeHudState()
    engageWaveIds(w.ids)
    if PLAY_WAP_BGM and l_requestEventBgm then
        l_requestEventBgm("music_wap_battle")
    end

    st.state = "FIGHT"
    writeHudState()
end

local function runCountdown(stateLabel, titleLabel, seconds)
    st.state = stateLabel
    st.wave_title = titleLabel
    st.boss_name = ""
    st.boss_hp = -1
    local ticks = intFloor(seconds * 4)
    for t = ticks, 1, -1 do
        st.countdown = intCeil(t / 4)
        writeHudState()
        waitSec(0.25)
        local cmd = readLatestCommand(false)
        if cmd == "RESUPPLY" then
            resupplyWanzer()
        elseif cmd == "NEXT_WAVE" or cmd == "START_WAVE" then
            st.countdown = 0
            return "NEXT"
        elseif cmd == "RESTART" then
            st.countdown = 0
            return "RESTART"
        elseif cmd == "SPAWN_BOSS" then
            st.countdown = 0
            return "BOSS"
        elseif cmd == "CLEAR_ENEMIES" then
            clearAllWaveEnemies()
        elseif cmd == "RELOAD_CFG" then
            readRuntimeConfig()
        end
    end
    st.countdown = 0
    return nil
end

local function runWaveSkirmishLoop()
    local waveIdx = 1
    local jumpTarget = nil
    st.cycle = 1
    st.kills = 0
    st.base_kills = 0
    st.start_time = nowSec()
    st.elapsed = 0

    local preAction = runCountdown("PREPARE", "Get Ready - Wave 1 Inbound", 3)
    if preAction == "BOSS" then
        waveIdx = #WAVES
    end

    while true do
        if jumpTarget == "RESTART" then
            clearAllWaveEnemies()
            resupplyWanzer()
            waveIdx = 1
            st.cycle = 1
            st.kills = 0
            st.base_kills = 0
            st.start_time = nowSec()
            st.elapsed = 0
            jumpTarget = nil
            runCountdown("PREPARE", "Restarting - Wave 1 Inbound", 3)
        elseif jumpTarget == "BOSS" then
            clearAllWaveEnemies()
            waveIdx = #WAVES
            jumpTarget = nil
        end

        spawnWave(waveIdx)
        local w = WAVES[waveIdx]
        local fightTicks = 0
        local zeroGroupTicks = 0
        local waveDone = false
        local forceNext = false

        while not waveDone do
            waitSec(0.25)
            fightTicks = fightTicks + 1

            local alive, bossHp = inspectWaveAlive(w)
            local grpNum = l_getGroupEnemyNum and l_getGroupEnemyNum(w.group_id) or -1
            st.grp_num = grpNum

            -- If engine still reports living units in the wave group while per-ID check reads 0,
            -- trust grpNum so a wave can never falsely clear while hostiles are still alive!
            if alive <= 0 and grpNum > 0 then
                alive = grpNum
            end

            -- Anti-stuck safeguard: if engine reports 0 living units in group for 1.5s after spawn grace
            if fightTicks >= 10 and grpNum == 0 then
                zeroGroupTicks = zeroGroupTicks + 1
                if zeroGroupTicks >= 6 then
                    alive = 0
                    if w.boss_id > 0 then bossHp = 0 end
                end
            else
                zeroGroupTicks = 0
            end

            st.alive = alive
            st.boss_hp = bossHp
            local curWaveKills = st.total - alive
            if curWaveKills < 0 then curWaveKills = 0 end
            if st.base_kills + curWaveKills > st.kills then
                st.kills = st.base_kills + curWaveKills
            end

            -- Periodically re-issue engage orders every 8s so enemies push aggressively
            if fightTicks % 32 == 0 and alive > 0 then
                engageWaveIds(w.ids)
            end

            writeHudState()

            local cmd = readLatestCommand(false)
            if cmd == "RESUPPLY" then
                resupplyWanzer()
            elseif cmd == "NEXT_WAVE" then
                safeKillEnemyGroup(w.group_id)
                st.alive = 0
                forceNext = true
                waveDone = true
            elseif cmd == "RESTART" then
                jumpTarget = "RESTART"
                waveDone = true
            elseif cmd == "SPAWN_BOSS" then
                jumpTarget = "BOSS"
                waveDone = true
            elseif cmd == "CLEAR_ENEMIES" then
                clearAllWaveEnemies()
                st.alive = 0
                waveDone = true
            elseif cmd == "RELOAD_CFG" then
                readRuntimeConfig()
            end

            if alive <= 0 and fightTicks >= 4 then
                waveDone = true
            end
        end

        if jumpTarget ~= nil then
            -- Handled at top of loop
        else
            st.base_kills = st.kills
            if waveIdx < #WAVES then
                local clearedTitle = "Wave " .. waveIdx .. " Cleared! Next: " .. WAVES[waveIdx + 1].title
                if cfg.auto_resupply and not forceNext then
                    resupplyWanzer(true)
                end
                local interAction = runCountdown("INTERMISSION", clearedTitle, 5)
                if interAction == "RESTART" then
                    jumpTarget = "RESTART"
                elseif interAction == "BOSS" then
                    jumpTarget = "BOSS"
                else
                    waveIdx = waveIdx + 1
                end
            else
                -- Final Wave (Boss Svarog) cleared!
                readRuntimeConfig()
                if cfg.endless_mode then
                    st.cycle = st.cycle + 1
                    if cfg.auto_resupply and not forceNext then
                        resupplyWanzer(true)
                    end
                    local nextCycleTitle = "BOSS DEFEATED! Endless Cycle " .. st.cycle
                    local endAction = runCountdown("INTERMISSION", nextCycleTitle, 6)
                    if endAction == "RESTART" then
                        jumpTarget = "RESTART"
                    elseif endAction == "BOSS" then
                        jumpTarget = "BOSS"
                    else
                        waveIdx = 1
                    end
                else
                    st.state = "VICTORY"
                    st.wave_title = "ALL WAVES CLEARED! Press F11 to Replay"
                    st.alive = 0
                    st.boss_hp = 0
                    writeHudState()
                    while true do
                        waitSec(0.25)
                        writeHudState()
                        local cmd = readLatestCommand(false)
                        if cmd == "RESUPPLY" then
                            resupplyWanzer()
                        elseif cmd == "RESTART" or cmd == "START_WAVE" then
                            jumpTarget = "RESTART"
                            break
                        elseif cmd == "NEXT_WAVE" then
                            st.cycle = st.cycle + 1
                            waveIdx = 1
                            break
                        elseif cmd == "SPAWN_BOSS" then
                            jumpTarget = "BOSS"
                            break
                        elseif cmd == "RELOAD_CFG" then
                            readRuntimeConfig()
                        end
                    end
                end
            end
        end
    end
end

local function runFreeRoamLoop()
    for i = 1, #EXTRA_FREE_GROUPS do
        if l_addEnemyGroup then
            l_addEnemyGroup(EXTRA_FREE_GROUPS[i])
        end
    end
    st.state = "FREE_ROAM"
    st.wave = 0
    st.wave_title = HAS_WAVES and "Free Roam (Press F10 to Start Waves)" or "Free Roam Sandbox"
    st.start_time = nowSec()
    writeHudState()

    while true do
        waitSec(0.25)
        writeHudState()
        local cmd = readLatestCommand(false)
        if cmd == "RESUPPLY" then
            resupplyWanzer()
        elseif (cmd == "START_WAVE" or cmd == "NEXT_WAVE" or cmd == "RESTART") and HAS_WAVES then
            cfg.game_mode = "wave"
            runWaveSkirmishLoop()
            return
        elseif cmd == "SPAWN_BOSS" and HAS_WAVES then
            cfg.game_mode = "wave"
            st.start_time = nowSec()
            spawnWave(#WAVES)
            runWaveSkirmishLoop()
            return
        elseif cmd == "CLEAR_ENEMIES" then
            clearAllWaveEnemies()
        elseif cmd == "RELOAD_CFG" then
            readRuntimeConfig()
        end
    end
end

function main()
    if _G.__LAMOD_M2_STARTED then
        l_eventEnd()
        return
    end
    _G.__LAMOD_M2_STARTED = true

    readRuntimeConfig()
    readLatestCommand(true)  -- Consume any stale command from a previous session

    st.sid = nowSec()
    st.state = "BOOT"
    st.wave_title = "Initializing Wanzer..."
    writeHudState()

    -- 1. Protect story saves: disable all automatic save triggers in Wanzer Mode
    if cfg.disable_autosave then
        if l_setAutoSaveEnable then l_setAutoSaveEnable(false) end
        if l_skipEventEndAutoSaveRequest then l_skipEventEndAutoSaveRequest(true) end
        if l_setEventEndAutoSave then l_setEventEndAutoSave(false) end
    end

    -- 2. Dismiss loading/fade screen cleanly (paired with missionParamData col[21] = 0)
    if l_fadeIn then l_fadeIn(0.5) end
    waitSec(0.4)

    -- 3. Spawn & board fresh Mod Wanzer Slot 1 (group 900)
    st.state = "SPAWN_WAP"
    writeHudState()
    spawnAndBoardSlot(1, cfg.auto_board)

    -- 4. Start BGM and mission start production
    if PLAY_WAP_BGM and l_requestEventBgm then
        l_requestEventBgm("music_wap_battle")
    end
    if l_missionStartProduction then l_missionStartProduction() end
    if l_fadeIn then l_fadeIn(0.5) end

    -- 5. Enter Wave Skirmish Mode (default) or Free Roam Sandbox
    if cfg.game_mode == "wave" and HAS_WAVES then
        runWaveSkirmishLoop()
    else
        runFreeRoamLoop()
    end

    l_eventEnd()
end
"""


def _build_archive_index(game_res_dir: Path) -> Dict[Tuple[int, int], Tuple[Path, int, int]]:
    """Index GxArchivedFile000..004.dat (higher archive number takes priority)."""
    index: Dict[Tuple[int, int], Tuple[Path, int, int]] = {}
    for i in range(5):
        arc = game_res_dir / f"GxArchivedFile00{i}.dat"
        if not arc.is_file():
            continue
        _cnt, entries = iter_gdat_entries(str(arc))
        for _idx, h1, h2, off, sz in entries:
            index[(h1, h2)] = (arc, off, sz)
    return index


def _read_indexed_blob(
    index: Dict[Tuple[int, int], Tuple[Path, int, int]],
    path_no_ext: str,
    h2: int,
) -> Optional[bytes]:
    key = (gdat_hash(path_no_ext), h2)
    if key not in index:
        return None
    arc, off, sz = index[key]
    with open(arc, "rb") as f:
        f.seek(off)
        return f.read(sz)


def _load_preload_rows(
    catalog_path: Path,
    index: Dict[Tuple[int, int], Tuple[Path, int, int]],
) -> Tuple[List[List[Any]], List[List[Any]]]:
    """
    Collect unified M4 missionUnit & missionSound preload rows:
      - All player Wanzer weapons/AI (including gatling001_l) & wap001..003 sounds
      - All M4 Wave Skirmish enemy units & AI (ene_normal, ene_elite, tank01,
        drone001, enemyWAP*, bossWAP_R, bossWAP_B) & vehicle/Svarog sounds
    """
    unit_rows: List[List[Any]] = []
    sound_rows: List[List[Any]] = []

    if catalog_path.is_file():
        with open(catalog_path, "r", encoding="utf-8") as f:
            cat = json.load(f)
        tpl = cat.get("preload_templates", {})
        unit_rows.extend(tpl.get("missionUnit_wap_weapons_and_ai", []))
        for key in ("missionSound_wap001", "missionSound_wap002", "missionSound_wap003"):
            sound_rows.extend(tpl.get(key, []))

    # Harvest Wanzer weapon assets & lightweight enemy AI Lua scripts only.
    # (Do NOT inject incomplete human character/boss skeleton/motion packs across chapters.)
    unit_keywords = (
        "equip/wap",
        "railgun",
        "pilebunker",
        "aiscript/wap",
        "aiscript/tank_lib",
        "aiscript/drone",
        "aiscript/squaddrone",
        "aiscript/heli",
        "aiscript/human_lib",
        "aiscript/squadcommon",
    )
    for src_ch in (10, 130, 141):
        u_raw = _read_indexed_blob(index, f"asset/mission/pack/missionUnit{src_ch:03d}", DT2_H2)
        if not u_raw:
            continue
        dec = decode_dt2_blob(u_raw)
        for r in dec["rows"]:
            if len(r) >= 3 and isinstance(r[0], str):
                lo = r[0].lower()
                if any(k in lo for k in unit_keywords):
                    unit_rows.append(r[:3])

    # Harvest enemy Wanzer, Boss Svarog (wap004), tank, and drone sound banks
    sound_keywords = (
        "wap002_anim_enemy",
        "wap003_anim_enemy",
        "wap004_anim",
        "vehicle_tank",
        "vehicle_drone",
        "ui_drone_alarm",
        "rico_hit_drone",
    )
    for src_ch in (10, 130, 141):
        s_raw = _read_indexed_blob(index, f"asset/mission/pack/missionSound{src_ch:03d}", DT2_H2)
        if not s_raw:
            continue
        dec = decode_dt2_blob(s_raw)
        for r in dec["rows"]:
            if len(r) >= 3 and isinstance(r[0], str):
                lo = r[0].lower()
                if any(k in lo for k in sound_keywords):
                    sound_rows.append(r[:3])

    # Ensure Left Shoulder Gatling (5210, gatling001_l) is always preloaded (absent from vanilla missionUnits)
    unit_rows.extend(
        [
            ["asset/model/equip/wap/gatling001_l/gatling001_l_l0_header", -94256681, "mdl"],
            ["asset/collision/equip/wap/gatling001_l", -2120655819, "coj"],
        ]
    )

    return unit_rows, sound_rows


def build_m2_patch(
    game_res_dir: Path,
    out_path: Path,
    preset_id: str = "playerWAP",
    weapon_r_arm: int = 5010,
    weapon_l_arm: int = 5300,
    weapon_r_shd: int = 5200,
    weapon_l_shd: int = 5100,
    auto_board: bool = True,
    disable_autosave: bool = True,
    chapters: Optional[List[int]] = None,
    start_chapter: int = 10,
    ammo_multiplier: int = DEFAULT_AMMO_MULTIPLIER,
    default_wave_mode: bool = True,
    catalog_path: Path = DEFAULT_CATALOG_PATH,
    luajit_exe: Optional[str] = None,
) -> Dict[str, Any]:
    """Build `GxArchivedFile004.mod.dat` with M4 Wave Skirmish & Cross-Map Wanzer overrides."""
    base_004 = game_res_dir / "GxArchivedFile004.dat"
    if not base_004.is_file():
        raise FileNotFoundError(f"Base archive not found: {base_004}")

    index = _build_archive_index(game_res_dir)
    unit_extra_rows, sound_extra_rows = _load_preload_rows(catalog_path, index)

    target_chapters = chapters if chapters else sorted(SUPPORTED_M3_CHAPTERS.keys())
    if start_chapter not in SUPPORTED_M3_CHAPTERS:
        raise ValueError(f"Unsupported start_chapter: {start_chapter}")

    overrides: Dict[Tuple[int, int], bytes] = {}
    chapter_summary: List[Dict[str, Any]] = []

    # 0. Patch global missionParamData (fixed-size BILZ flag=0, col[21] = 0, Row 1 -> start_chapter)
    mp_path = "asset/mission/csv/missionParamData"
    mp_raw = _read_indexed_blob(index, mp_path, DT2_H2)
    mp_size = 0
    if mp_raw is not None:
        patched_mp = patch_mission_param_dt2(mp_raw, target_chapters, start_chapter=start_chapter)
        mp_size = len(patched_mp)
        overrides[(gdat_hash(mp_path), DT2_H2)] = patched_mp

    # 0b. Patch global equipParam (unlock Railgun 5200 col[54] 2 -> 1 + player Wanzer ammo boost)
    ep_path = "asset/csv/equipParam"
    ep_raw = _read_indexed_blob(index, ep_path, DT2_H2)
    if ep_raw is not None:
        overrides[(gdat_hash(ep_path), DT2_H2)] = patch_equip_param_dt2(
            ep_raw, ammo_multiplier=ammo_multiplier
        )

    for ch in target_chapters:
        if ch not in SUPPORTED_M3_CHAPTERS:
            raise ValueError(
                f"Chapter {ch:03d} is not in SUPPORTED_M3_CHAPTERS "
                f"({sorted(SUPPORTED_M3_CHAPTERS.keys())})"
            )
        meta = SUPPORTED_M3_CHAPTERS[ch]
        ch_str = f"{ch:03d}"

        # 1. Patch playerWapPlacementData%03d (4 rotating fixed-size BILZ flag=0 resupply slots)
        wap_path = f"asset/mission/csv/missionData{ch_str}/playerWapPlacementData{ch_str}"
        wap_raw = _read_indexed_blob(index, wap_path, DT2_H2)
        if wap_raw is None:
            raise FileNotFoundError(f"Missing {wap_path} in game archives")
        patched_wap = patch_player_wap_dt2(
            wap_raw,
            preset_id=preset_id,
            weapon_r_arm=weapon_r_arm,
            weapon_l_arm=weapon_l_arm,
            weapon_r_shd=weapon_r_shd,
            weapon_l_shd=weapon_l_shd,
            base_wap_id=meta["base_wap_id"],
            mod_wap_id=meta["mod_wap_id"],
            spawn_point_id=meta["spawn_point_id"],
        )
        overrides[(gdat_hash(wap_path), DT2_H2)] = patched_wap

        # 1b. Patch enemyPlacementData%03d with 5 escalating M4 Wave Skirmish groups (9101..9105)
        wave_defs: List[Dict[str, Any]] = []
        ep_ch_path = f"asset/mission/csv/missionData{ch_str}/enemyPlacementData{ch_str}"
        ep_ch_raw = _read_indexed_blob(index, ep_ch_path, DT2_H2)
        if ep_ch_raw is not None:
            patched_ep, wave_defs = patch_enemy_placement_dt2(ep_ch_raw, chapter_id=ch)
            if wave_defs:
                overrides[(gdat_hash(ep_ch_path), DT2_H2)] = patched_ep

        # 2. Merge missionUnit%03d with full player Wanzer + Wave Skirmish enemy preload rows
        unit_added = 0
        unit_path = f"asset/mission/pack/missionUnit{ch_str}"
        unit_raw = _read_indexed_blob(index, unit_path, DT2_H2)
        if unit_raw is not None:
            patched_unit, unit_added = merge_preload_dt2(unit_raw, unit_extra_rows)
            overrides[(gdat_hash(unit_path), DT2_H2)] = patched_unit

        # 3. Merge missionSound%03d with wap001..004 + vehicle sound preload rows
        sound_added = 0
        sound_path = f"asset/mission/pack/missionSound{ch_str}"
        sound_raw = _read_indexed_blob(index, sound_path, DT2_H2)
        if sound_raw is not None:
            patched_sound, sound_added = merge_preload_dt2(sound_raw, sound_extra_rows)
            overrides[(gdat_hash(sound_path), DT2_H2)] = patched_sound

        # 4. Compile and inject PROGRESS_%03d_0000
        prog_path = f"asset/mission/event/chapter{ch_str}/PROGRESS_{ch_str}_0000"
        prog_src = generate_m2_progress_script(
            chapter_id=ch,
            mission_script_id=meta["mission_script_id"],
            disable_autosave=disable_autosave,
        )
        prog_luac = compile_lua_source(prog_src, luajit_exe=luajit_exe, strip=True)
        prog_h1 = gdat_hash(prog_path)
        overrides[(prog_h1, LUAC_H2)] = prog_luac
        overrides[(prog_h1, LUA_H2)] = prog_src.encode("utf-8")

        # 5. Compile and inject MISSION_%03d_0000 (hands off to Event 1000 / MAIN_%03d_0000)
        mission_path = f"asset/mission/event/chapter{ch_str}/MISSION_{ch_str}_0000"
        mission_src = generate_m2_mission_script(
            chapter_id=ch,
            disable_autosave=disable_autosave,
        )
        mission_luac = compile_lua_source(mission_src, luajit_exe=luajit_exe, strip=True)
        mission_h1 = gdat_hash(mission_path)
        overrides[(mission_h1, LUAC_H2)] = mission_luac
        overrides[(mission_h1, LUA_H2)] = mission_src.encode("utf-8")

        # 6. Compile and inject MAIN_%03d_0000 (M4 Wave Skirmish Controller)
        main_path = f"asset/mission/event/chapter{ch_str}/MAIN_{ch_str}_0000"
        main_src = generate_m2_main_script(
            chapter_id=ch,
            wap_id=meta["mod_wap_id"],
            auto_board=auto_board,
            disable_autosave=disable_autosave,
            extra_enemy_groups=meta["extra_enemy_groups"],
            play_wap_bgm=meta["play_wap_bgm"],
            wave_defs=wave_defs,
            resupply_slots=get_resupply_slots(meta["mod_wap_id"]),
            default_wave_mode=default_wave_mode,
        )
        main_luac = compile_lua_source(main_src, luajit_exe=luajit_exe, strip=True)
        main_h1 = gdat_hash(main_path)
        overrides[(main_h1, LUAC_H2)] = main_luac
        overrides[(main_h1, LUA_H2)] = main_src.encode("utf-8")

        chapter_summary.append(
            {
                "chapter": ch,
                "base_wap_id": meta["base_wap_id"],
                "mod_wap_id": meta["mod_wap_id"],
                "resupply_slots": len(get_resupply_slots(meta["mod_wap_id"])),
                "wave_count": len(wave_defs),
                "wave_total_enemies": sum(len(w["enemy_ids"]) for w in wave_defs),
                "mission_script_id": meta["mission_script_id"],
                "wap_dt2_h1": f"0x{gdat_hash(wap_path):08x}",
                "wap_dt2_size": len(patched_wap),
                "unit_rows_added": unit_added,
                "sound_rows_added": sound_added,
                "progress_script_h1": f"0x{prog_h1:08x}",
                "mission_script_h1": f"0x{mission_h1:08x}",
                "main_script_h1": f"0x{main_h1:08x}",
                "main_luac_size": len(main_luac),
            }
        )

    replaced, added = patch_gdat_archive(str(base_004), overrides, str(out_path))

    # Write companion runtime config & manifest alongside the mod archive
    mods_dir = out_path.parent
    runtime_cfg = mods_dir / "wanzer_runtime.cfg"
    runtime_cfg.write_text(
        f"auto_board={1 if auto_board else 0}\n"
        f"disable_autosave={1 if disable_autosave else 0}\n"
        f"game_mode={'wave' if default_wave_mode else 'free'}\n"
        f"endless_mode=1\n"
        f"auto_resupply=1\n"
        f"clear_vanilla=1\n",
        encoding="utf-8",
    )

    wave_ready_chapters = sum(1 for c in chapter_summary if c["wave_count"] > 0)
    manifest = {
        "version": "M4-0.4",
        "start_chapter": start_chapter,
        "ammo_multiplier": ammo_multiplier,
        "default_wave_mode": default_wave_mode,
        "wave_ready_chapters": wave_ready_chapters,
        "mission_param_dt2_size": mp_size,
        "loadout": {
            "preset_id": preset_id,
            "weapon_r_arm": weapon_r_arm,
            "weapon_l_arm": weapon_l_arm,
            "weapon_r_shd": weapon_r_shd,
            "weapon_l_shd": weapon_l_shd,
            "auto_board": auto_board,
            "disable_autosave": disable_autosave,
        },
        "gdat_stats": {"replaced": replaced, "added": added, "total_overrides": len(overrides)},
        "chapters": chapter_summary,
    }
    (mods_dir / "m4_manifest.json").write_text(
        json.dumps(manifest, ensure_ascii=False, indent=2), encoding="utf-8"
    )
    return manifest


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Build LeftAliveMod M4 GDAT override archive (Wave Skirmish + all 16 chapters)"
    )
    parser.add_argument("--game-res", type=Path, default=DEFAULT_GAME_RES, help="masterWin64 directory")
    parser.add_argument("--output", type=Path, default=DEFAULT_MOD_OUT, help="Output GxArchivedFile004.mod.dat")
    parser.add_argument("--wanzer", default="playerWAP", choices=VALID_WANZER_PRESETS, help="Player Wanzer preset")
    parser.add_argument("--r-arm", type=int, default=5010, help="Right Arm weapon ID (default: 5010 MG)")
    parser.add_argument("--l-arm", type=int, default=5300, help="Left Arm weapon ID (default: 5300 Shield)")
    parser.add_argument("--r-shd", type=int, default=5200, help="Right Shoulder weapon ID (default: 5200 Railgun)")
    parser.add_argument("--l-shd", type=int, default=5100, help="Left Shoulder weapon ID (default: 5100 Missile L)")
    parser.add_argument("--start-chapter", type=int, default=10, help="Initial New Game target chapter (default: 10)")
    parser.add_argument("--ammo-mult", type=int, default=DEFAULT_AMMO_MULTIPLIER, help="Player Wanzer ammo multiplier (default: 3)")
    parser.add_argument("--free-roam", action="store_true", help="Default to Free Roam instead of Wave Skirmish")
    parser.add_argument("--no-auto-board", action="store_true", help="Do not auto-board Wanzer on start")
    parser.add_argument("--allow-autosave", action="store_true", help="Do not disable story auto-save")
    parser.add_argument(
        "--chapters",
        type=int,
        nargs="+",
        help="Optional subset of chapter IDs (e.g. 10 21 40 130 141). Default: all 16 story chapters",
    )
    parser.add_argument("--luajit", help="Explicit path to luajit.exe")
    args = parser.parse_args()

    manifest = build_m2_patch(
        game_res_dir=args.game_res,
        out_path=args.output,
        preset_id=args.wanzer,
        weapon_r_arm=args.r_arm,
        weapon_l_arm=args.l_arm,
        weapon_r_shd=args.r_shd,
        weapon_l_shd=args.l_shd,
        auto_board=not args.no_auto_board,
        disable_autosave=not args.allow_autosave,
        chapters=args.chapters,
        start_chapter=args.start_chapter,
        ammo_multiplier=args.ammo_mult,
        default_wave_mode=not args.free_roam,
        luajit_exe=args.luajit,
    )
    stats = manifest["gdat_stats"]
    print(
        f"[OK] Built M4 Wave Skirmish patch: {args.output} "
        f"(chapters={len(manifest['chapters'])}, wave_ready={manifest['wave_ready_chapters']}, "
        f"start=Ch{args.start_chapter:03d}, ammo={args.ammo_mult}x, "
        f"replaced={stats['replaced']}, added={stats['added']})"
    )
    print(
        f"     Loadout: {args.wanzer} | R-Arm={args.r_arm}, L-Arm={args.l_arm}, "
        f"R-Shd={args.r_shd}, L-Shd={args.l_shd}"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
