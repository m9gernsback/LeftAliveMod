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
MISSION_PARAM_ROW10_SIG = "LAMOD_MP_ROW10:"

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
    Inject a dedicated Mod Wanzer row (id=mod_wap_id, groupID=900) into
    `playerWapPlacementData%03d`:
      - For native Wanzer chapters (base_wap_id is not None and rows >= 2):
        clones the primary player Wanzer row's spawn point (col[4]) and moves
        the original row to inactive groupID=9999 so they do not overlap.
      - For pure pedestrian chapters (empty table with only header row):
        synthesizes a complete 13-column row anchored at the chapter's verified
        outdoor player start point (`spawn_point_id`, default 1).

    Uses BILZ flag=0 (uncompressed) and fixed-size encoding on the mod_wap_id
    row so the output blob size is 100% invariant across all preset/weapon swaps.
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

        mod_row = [dict(c) for c in base_row]
        # Move original base_row to inactive groupID=9999 so it does not spawn overlapping mod_row
        base_row[3] = {"t": 6, "v": 9999}
        rows[base_idx] = base_row
    else:
        # Pure pedestrian chapter (Ch020, Ch021, Ch040, Ch050, Ch141): synthesize full 13-col row
        pt_id = int(spawn_point_id) if spawn_point_id is not None else 1
        mod_row = [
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

    # Populate / overwrite deterministic fixed-size mod_row fields
    mod_row[0] = {"t": 5, "v": int(mod_wap_id)}
    mod_row[1] = {"t": 0, "v": make_fixed_pad_string(preset_id)}
    mod_row[2] = {"t": 0, "v": preset_id}
    mod_row[3] = {"t": 6, "v": int(MOD_WAP_GROUP_ID)}
    if spawn_point_id is not None:
        pt_id = int(spawn_point_id)
        mod_row[4] = {"t": 6, "v": pt_id} if pt_id > 255 else {"t": 5, "v": pt_id}
    mod_row[6] = {"t": 5, "v": 1}  # immediately rideable
    mod_row[8] = {"t": 6, "v": int(weapon_r_arm)}
    mod_row[9] = {"t": 6, "v": int(weapon_l_arm)}
    mod_row[10] = {"t": 6, "v": int(weapon_r_shd)}
    mod_row[11] = {"t": 6, "v": int(weapon_l_shd)}
    mod_row[12] = {"t": 5, "v": 1}

    # Replace existing mod_wap_id row if present, else append
    replaced_mod = False
    for idx in range(1, len(rows)):
        if rows[idx] and rows[idx][0]["v"] == mod_wap_id:
            rows[idx] = mod_row
            replaced_mod = True
            break
    if not replaced_mod:
        rows.append(mod_row)

    dec["rows"] = rows
    dec["num_rows"] = len(rows)
    if dec.get("max_cols", 0) < len(mod_row):
        dec["max_cols"] = len(mod_row)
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


def patch_equip_param_dt2(original_raw: bytes) -> bytes:
    """
    Unlock Railgun (5200) col[54] from 2 -> 1 in `asset/csv/equipParam` so all
    Wanzer frames (Volk, Zenith HW2, Zhelanie P3) can equip Railgun on Right Shoulder.
    Note: col[55] remains None because only single-sided model `railgun001` exists.
    """
    dec = decode_dt2_blob(original_raw, typed=True)
    for idx in range(1, len(dec["rows"])):
        row = dec["rows"][idx]
        if row and row[0].get("v") == 5200 and len(row) > 54:
            row[54] = {"t": 5, "v": 1}
            break
    return encode_dt2_blob(dec)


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


def generate_m2_main_script(
    chapter_id: int,
    wap_id: int,
    auto_board: bool,
    disable_autosave: bool,
    extra_enemy_groups: List[int],
    play_wap_bgm: bool,
) -> str:
    """
    Generate MAIN_%03d_0000 (Event 1000) — the unified M2 Wanzer Free Battle entry
    executed on BOTH New Game (via MISSION_%03d_0000 -> l_eventStart(1000)) AND
    Continue / mid-chapter save loads (where Event 1000 resumes from line 1).
    """
    spawn_lines = []
    for gid in extra_enemy_groups:
        spawn_lines.append(f"    l_addEnemyGroup({int(gid)})")
    spawn_block = "\n".join(spawn_lines) if spawn_lines else "    -- Use native map enemy placement"

    bgm_line = '    l_requestEventBgm("music_wap_battle")' if play_wap_bgm else "    -- Keep map default BGM"

    return f"""--[[============================================================================
  LeftAliveMod M2 - Wanzer Free Battle Main Entry (Chapter {chapter_id:03d})
============================================================================]]
require "common"

local function readRuntimeOverrides(defaultAutoBoard, defaultDisableSave)
    local autoBoard = defaultAutoBoard
    local disableSave = defaultDisableSave
    if io and io.open then
        local ok, f = pcall(io.open, "mods/wanzer_runtime.cfg", "r")
        if ok and f then
            for line in f:lines() do
                local k, v = line:match("^%s*([%w_]+)%s*=%s*(%S+)%s*$")
                if k == "auto_board" then
                    autoBoard = (v == "1" or v == "true")
                elseif k == "disable_autosave" then
                    disableSave = (v == "1" or v == "true")
                end
            end
            f:close()
        end
    end
    return autoBoard, disableSave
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

function main()
    if _G.__LAMOD_M2_STARTED then
        l_eventEnd()
        return
    end
    _G.__LAMOD_M2_STARTED = true

    local autoBoard, disableSave = readRuntimeOverrides({"true" if auto_board else "false"}, {"true" if disable_autosave else "false"})

    -- 1. Protect story saves: disable all automatic save triggers in Wanzer Mode
    if disableSave then
        if l_setAutoSaveEnable then l_setAutoSaveEnable(false) end
        if l_skipEventEndAutoSaveRequest then l_skipEventEndAutoSaveRequest(true) end
        if l_setEventEndAutoSave then l_setEventEndAutoSave(false) end
    end

    -- 2. Dismiss loading/fade screen cleanly (paired with missionParamData col[21] = 0)
    if l_fadeIn then l_fadeIn(0.5) end
    l_sleep(0.4)
    coroutine.yield "Sleep"

    -- 3. Dynamically spawn fresh Mod Wanzer group ({MOD_WAP_GROUP_ID}) so Continue saves
    --    never overwrite our 4-slot loadout with stale saved weapons from id=0
    local wapId = {int(wap_id)}
    if l_addPlayerWapGroup then
        l_addPlayerWapGroup({MOD_WAP_GROUP_ID})
    end
    l_sleep(0.6)
    coroutine.yield "Sleep"

    unlockWanzer(wapId)

    -- 4. Directly board the freshly spawned Mod Wanzer (with retry)
    if autoBoard then
        l_rideWap(wapId)
        l_sleep(0.4)
        coroutine.yield "Sleep"

        if l_isRideWap and not l_isRideWap() then
            unlockWanzer(wapId)
            l_rideWap(wapId)
        end
    end

    -- 5. Spawn combat opposition, trigger mission start banner, and start battle BGM
{spawn_block}
{bgm_line}
    if l_missionStartProduction then l_missionStartProduction() end
    if l_fadeIn then l_fadeIn(0.5) end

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
    """Collect unified Wanzer weapon/AI missionUnit rows and wap001..003 missionSound rows."""
    unit_rows: List[List[Any]] = []
    sound_rows: List[List[Any]] = []

    if catalog_path.is_file():
        with open(catalog_path, "r", encoding="utf-8") as f:
            cat = json.load(f)
        tpl = cat.get("preload_templates", {})
        unit_rows.extend(tpl.get("missionUnit_wap_weapons_and_ai", []))
        for key in ("missionSound_wap001", "missionSound_wap002", "missionSound_wap003"):
            sound_rows.extend(tpl.get(key, []))

    # Also harvest extra weapon actionSequence rows from missionUnit130 (e.g. railgun001, pilebunker001)
    u130_raw = _read_indexed_blob(index, "asset/mission/pack/missionUnit130", DT2_H2)
    if u130_raw:
        dec = decode_dt2_blob(u130_raw)
        for r in dec["rows"]:
            if len(r) >= 3 and isinstance(r[0], str):
                lo = r[0].lower()
                if any(k in lo for k in ("equip/wap", "railgun", "pilebunker", "aiscript/wap")):
                    unit_rows.append(r[:3])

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
    catalog_path: Path = DEFAULT_CATALOG_PATH,
    luajit_exe: Optional[str] = None,
) -> Dict[str, Any]:
    """Build `GxArchivedFile004.mod.dat` with M3 Cross-Map Wanzer Free Battle overrides."""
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

    # 0b. Patch global equipParam (unlock Railgun 5200 col[54] 2 -> 1 for all Wanzer frames on Right Shoulder)
    ep_path = "asset/csv/equipParam"
    ep_raw = _read_indexed_blob(index, ep_path, DT2_H2)
    if ep_raw is not None:
        overrides[(gdat_hash(ep_path), DT2_H2)] = patch_equip_param_dt2(ep_raw)

    for ch in target_chapters:
        if ch not in SUPPORTED_M3_CHAPTERS:
            raise ValueError(
                f"Chapter {ch:03d} is not in SUPPORTED_M3_CHAPTERS "
                f"({sorted(SUPPORTED_M3_CHAPTERS.keys())})"
            )
        meta = SUPPORTED_M3_CHAPTERS[ch]
        ch_str = f"{ch:03d}"

        # 1. Patch playerWapPlacementData%03d (fixed-size uncompressed BILZ flag=0)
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

        # 2. Merge missionUnit%03d with full Wanzer weapon/AI preload rows
        unit_added = 0
        unit_path = f"asset/mission/pack/missionUnit{ch_str}"
        unit_raw = _read_indexed_blob(index, unit_path, DT2_H2)
        if unit_raw is not None:
            patched_unit, unit_added = merge_preload_dt2(unit_raw, unit_extra_rows)
            overrides[(gdat_hash(unit_path), DT2_H2)] = patched_unit

        # 3. Merge missionSound%03d with wap001..003 sound preload rows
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

        # 6. Compile and inject MAIN_%03d_0000 (Event 1000 — runs on BOTH New Game & Continue saves!)
        main_path = f"asset/mission/event/chapter{ch_str}/MAIN_{ch_str}_0000"
        main_src = generate_m2_main_script(
            chapter_id=ch,
            wap_id=meta["mod_wap_id"],
            auto_board=auto_board,
            disable_autosave=disable_autosave,
            extra_enemy_groups=meta["extra_enemy_groups"],
            play_wap_bgm=meta["play_wap_bgm"],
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
        f"disable_autosave={1 if disable_autosave else 0}\n",
        encoding="utf-8",
    )

    manifest = {
        "version": "M3-0.3",
        "start_chapter": start_chapter,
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
    manifest_path = mods_dir / "m3_manifest.json"
    manifest_path.write_text(json.dumps(manifest, ensure_ascii=False, indent=2), encoding="utf-8")
    return manifest


def main() -> int:
    parser = argparse.ArgumentParser(description="Build LeftAliveMod M3 GDAT override archive (all 16 chapters)")
    parser.add_argument("--game-res", type=Path, default=DEFAULT_GAME_RES, help="masterWin64 directory")
    parser.add_argument("--output", type=Path, default=DEFAULT_MOD_OUT, help="Output GxArchivedFile004.mod.dat")
    parser.add_argument("--wanzer", default="playerWAP", choices=VALID_WANZER_PRESETS, help="Player Wanzer preset")
    parser.add_argument("--r-arm", type=int, default=5010, help="Right Arm weapon ID (default: 5010 MG)")
    parser.add_argument("--l-arm", type=int, default=5300, help="Left Arm weapon ID (default: 5300 Shield)")
    parser.add_argument("--r-shd", type=int, default=5200, help="Right Shoulder weapon ID (default: 5200 Railgun)")
    parser.add_argument("--l-shd", type=int, default=5100, help="Left Shoulder weapon ID (default: 5100 Missile L)")
    parser.add_argument("--start-chapter", type=int, default=10, help="Initial New Game target chapter (default: 10)")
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
        luajit_exe=args.luajit,
    )
    stats = manifest["gdat_stats"]
    print(
        f"[OK] Built M3 patch: {args.output} "
        f"(chapters={len(manifest['chapters'])}, start=Ch{args.start_chapter:03d}, "
        f"replaced={stats['replaced']}, added={stats['added']})"
    )
    print(
        f"     Loadout: {args.wanzer} | R-Arm={args.r_arm}, L-Arm={args.l_arm}, "
        f"R-Shd={args.r_shd}, L-Shd={args.l_shd}"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
