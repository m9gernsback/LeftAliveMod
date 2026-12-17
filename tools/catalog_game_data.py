#!/usr/bin/env python3
"""
Batch game-data cataloger for LEFT ALIVE (M0 deliverable).

Scans GxArchivedFile000.dat ~ GxArchivedFile004.dat and generates:
  1. data/game_catalog.json   - Machine-readable metadata (IDs, hashes, stats, preload rows)
  2. docs/DATA_CATALOG.md     - Human-readable Markdown reference for Wanzer Mod development

Usage:
    python tools/catalog_game_data.py \
        --master-dir "E:\\SteamLibrary\\steamapps\\common\\LEFT ALIVE\\game\\resource\\masterWin64"
"""

import argparse
import json
import os
import struct
import sys
from collections import Counter
from typing import Any, Dict, List, Optional, Tuple

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.dirname(SCRIPT_DIR)
sys.path.insert(0, SCRIPT_DIR)

import dt2_tool  # noqa: E402
import gdat_tool  # noqa: E402

DEFAULT_MASTER_DIR = r"E:\SteamLibrary\steamapps\common\LEFT ALIVE\game\resource\masterWin64"
ARCHIVE_ORDER = [
    "GxArchivedFile000.dat",
    "GxArchivedFile001.dat",
    "GxArchivedFile002.dat",
    "GxArchivedFile003.dat",
    "GxArchivedFile004.dat",
]

# Known slot category labels from equipParam col[4] / col[1]
EQUIP_SLOT_HINTS = {
    500: "Arm (Gun)",
    501: "Shoulder (Missile/Rocket)",
    502: "Shoulder (Heavy/Rail/Gatling/GL)",
    503: "Shield (Arm/Shoulder)",
    504: "Arm (Melee)",
    600: "Deprecated Enemy",
}

PROTAGONIST_NAMES = {
    "loading_chr001": "Leonid (chr001)",
    "loading_chr002": "Mikhail (chr002)",
    "loading_chr003": "Olga (chr003)",
}


class ArchiveIndex:
    """Merged virtual filesystem view over GxArchivedFile000~004.dat (004 overrides 003 > ... > 000)."""

    def __init__(self, master_dir: str) -> None:
        self.master_dir = master_dir
        self.entries: Dict[Tuple[int, int], Tuple[str, int, int]] = {}
        for name in ARCHIVE_ORDER:
            path = os.path.join(master_dir, name)
            if not os.path.isfile(path):
                continue
            _cnt, it = gdat_tool.iter_gdat_entries(path)
            for _idx, h1, h2, off, sz in it:
                self.entries[(h1, h2)] = (name, off, sz)

    def read(self, h1: int, h2: int) -> Optional[Tuple[str, bytes]]:
        hit = self.entries.get((h1, h2))
        if not hit:
            return None
        name, off, sz = hit
        with open(os.path.join(self.master_dir, name), "rb") as f:
            f.seek(off)
            return name, f.read(sz)

    def read_dt2(self, asset_path: str) -> Optional[Tuple[str, int, Dict[str, Any]]]:
        h1 = gdat_tool.gdat_hash(asset_path)
        res = self.read(h1, dt2_tool.DT2_H2)
        if not res:
            return None
        archive_name, raw = res
        return archive_name, h1, dt2_tool.decode_dt2_blob(raw, typed=False)


def extract_wap_weapons(idx: ArchiveIndex) -> List[Dict[str, Any]]:
    res = idx.read_dt2("asset/csv/equipParam")
    assert res is not None, "equipParam not found"
    _arc, _h1, eq = res

    # Also cross-reference voice/weapon-type table 0xb07ebba2
    voice_types: Dict[int, str] = {}
    v_res = idx.read(0xB07EBBA2, dt2_tool.DT2_H2)
    if v_res:
        v_dt2 = dt2_tool.decode_dt2_blob(v_res[1], typed=False)
        for row in v_dt2["rows"][1:]:
            if len(row) >= 5 and isinstance(row[3], int):
                voice_types[row[3]] = str(row[4])

    weapons: List[Dict[str, Any]] = []
    for row in eq["rows"][1:]:
        if len(row) < 18 or not isinstance(row[0], int):
            continue
        wid = row[0]
        if not (5000 <= wid < 7000):
            continue
        name = str(row[2] or "")
        slot_code = row[4]
        is_enemy = "【敵】" in name or "敵ヴァンツァー" in name
        is_debug = "【デバッグ" in name or "【テスト" in name or "【旧" in name or "【廃止" in name
        weapons.append(
            {
                "id": wid,
                "sub_category": row[1],
                "name_jp": name,
                "model_or_icon_id": row[3],
                "slot_code": slot_code,
                "slot_hint": EQUIP_SLOT_HINTS.get(slot_code, f"slot_{slot_code}"),
                "bullet_id": row[5],
                "dmg_body": row[8],
                "dmg_armor": row[9],
                "shield_hp": row[12],
                "ammo": row[14],
                "range": row[15],
                "fire_interval": round(float(row[16]), 4) if isinstance(row[16], (int, float)) else None,
                "voice_tag": voice_types.get(wid),
                "is_enemy": is_enemy,
                "is_debug_or_deprecated": is_debug,
            }
        )
    return weapons


def extract_wap_status(idx: ArchiveIndex) -> List[Dict[str, Any]]:
    res = idx.read_dt2("asset/csv/wap/wapStatus")
    assert res is not None, "wapStatus not found"
    _arc, _h1, tbl = res
    out = []
    for row in tbl["rows"][1:]:
        if len(row) < 14:
            continue
        out.append(
            {
                "status_id": row[1],
                "body_hp": row[2],
                "col3": row[3],
                "col4": row[4],
                "legs_hp": row[5],
                "arm_l_hp": row[6],
                "arm_r_hp": row[7],
                "extra_cols": row[8:],
            }
        )
    return out


def extract_chapters(idx: ArchiveIndex) -> Tuple[List[Dict[str, Any]], Dict[str, List[List[Any]]]]:
    # English UI/database table 0x973c927e
    en_strings: Dict[str, str] = {}
    en_res = idx.read(0x973C927E, dt2_tool.DT2_H2)
    if en_res:
        en_dt2 = dt2_tool.decode_dt2_blob(en_res[1], typed=False)
        for r in en_dt2["rows"][1:]:
            if len(r) >= 2 and isinstance(r[0], str):
                en_strings[r[0]] = str(r[1])

    # missionStart -> protagonist, title key, location key
    ms_by_key: Dict[str, Dict[str, Any]] = {}
    ms_res = idx.read_dt2("asset/csv/missionStart")
    if ms_res:
        for r in ms_res[2]["rows"][1:]:
            if len(r) >= 8 and isinstance(r[0], str):
                ms_by_key[r[0]] = {
                    "title_key": r[3],
                    "title_en": en_strings.get(r[3], ""),
                    "protagonist": PROTAGONIST_NAMES.get(r[6], str(r[6])),
                    "location_key": r[7],
                    "location_en": en_strings.get(r[7], ""),
                }

    # missionParamData -> full chapter list (16 story + 6 dev/test)
    mp_res = idx.read_dt2("asset/mission/csv/missionParamData")
    assert mp_res is not None, "missionParamData not found"

    chapters: List[Dict[str, Any]] = []
    # Collect union of Wanzer weapon/AI rows (from missionUnit) and audio rows (from missionSound)
    wap_unit_preload: Dict[str, List[Any]] = {}
    wap_sound_preload: Dict[str, Dict[str, List[Any]]] = {
        "wap001": {},
        "wap002": {},
        "wap003": {},
        "wap004": {},
    }

    for row in mp_res[2]["rows"][1:]:
        if len(row) < 7 or not isinstance(row[0], int):
            continue
        ch_id = row[0]
        name_jp = str(row[1] or "")
        ms_key = str(row[6] or "")
        ms_info = ms_by_key.get(ms_key, {})

        paths = {
            "playerWapPlacementData": f"asset/mission/csv/missionData{ch_id:03d}/playerWapPlacementData{ch_id:03d}",
            "enemyPlacementData": f"asset/mission/csv/missionData{ch_id:03d}/enemyPlacementData{ch_id:03d}",
            "defaultPlacementData": f"asset/mission/csv/missionData{ch_id:03d}/defaultPlacementData{ch_id:03d}",
            "missionAsset": f"asset/mission/pack/missionAsset{ch_id:03d}",
            "missionUnit": f"asset/mission/pack/missionUnit{ch_id:03d}",
            "missionSound": f"asset/mission/pack/missionSound{ch_id:03d}",
        }

        hashes: Dict[str, Optional[str]] = {}
        for k, p in paths.items():
            h1 = gdat_tool.gdat_hash(p)
            hashes[k] = f"0x{h1:08x}" if (h1, dt2_tool.DT2_H2) in idx.entries else None

        # Parse playerWapPlacementData
        player_waps: List[Dict[str, Any]] = []
        pw_res = idx.read_dt2(paths["playerWapPlacementData"])
        if pw_res:
            for r in pw_res[2]["rows"][1:]:
                if len(r) >= 12 and isinstance(r[2], str):
                    player_waps.append(
                        {
                            "wap_id": r[0],
                            "preset": r[2],
                            "group_id": r[3],
                            "weapons": [r[8], r[9], r[10], r[11]],
                        }
                    )

        # Parse enemyPlacementData (count enemy classes, esp. enemyWAP / bossWAP / tank / heli)
        enemy_counts: Counter = Counter()
        ep_res = idx.read_dt2(paths["enemyPlacementData"])
        if ep_res:
            for r in ep_res[2]["rows"][1:]:
                if len(r) >= 6 and isinstance(r[5], str):
                    enemy_counts[r[5]] += 1

        # Parse missionUnit%03d -> Wanzer weapon & AI preload rows
        wap_unit_count = 0
        mu_res = idx.read_dt2(paths["missionUnit"])
        if mu_res:
            for r in mu_res[2]["rows"][1:]:
                if len(r) >= 3 and isinstance(r[0], str):
                    ap = r[0]
                    low = ap.lower()
                    if any(
                        tok in low
                        for tok in (
                            "equip/wap",
                            "aiscript/wap",
                            "aiscript/tank",
                            "aiscript/heli",
                            "pilebunker001",
                            "railgun001",
                        )
                    ):
                        wap_unit_count += 1
                        wap_unit_preload[f"{ap}|{r[2]}"] = r[:3]

        # Parse missionSound%03d -> which wap001..004 audio banks are preloaded
        preloaded_wap_sounds = set()
        msnd_res = idx.read_dt2(paths["missionSound"])
        if msnd_res:
            for r in msnd_res[2]["rows"][1:]:
                if len(r) >= 3 and isinstance(r[0], str):
                    ap = r[0]
                    low = ap.lower()
                    for wkey in ("wap001", "wap002", "wap003", "wap004"):
                        if wkey in low:
                            preloaded_wap_sounds.add(wkey)
                            wap_sound_preload[wkey][f"{ap}|{r[2]}"] = r[:3]

        # Check if mapXXX_wap.nav exists
        nav_path = f"asset/navigation/map{ch_id:03d}_wap"
        has_wap_nav = any(
            h1 == gdat_tool.gdat_hash(nav_path) for (h1, _h2) in idx.entries
        )

        chapters.append(
            {
                "chapter_id": ch_id,
                "is_story": ch_id < 700,
                "name_jp": name_jp,
                "title_en": ms_info.get("title_en", ""),
                "location_en": ms_info.get("location_en", ""),
                "protagonist": ms_info.get("protagonist", ""),
                "hashes": hashes,
                "player_waps": player_waps,
                "enemy_summary": dict(enemy_counts.most_common()),
                "wap_unit_preload_count": wap_unit_count,
                "preloaded_wap_sounds": sorted(preloaded_wap_sounds),
                "has_wap_nav": has_wap_nav,
            }
        )

    preload_templates: Dict[str, List[List[Any]]] = {
        "missionUnit_wap_weapons_and_ai": sorted(
            wap_unit_preload.values(), key=lambda row: (str(row[0]), str(row[2]))
        ),
    }
    for wkey, rows_map in wap_sound_preload.items():
        preload_templates[f"missionSound_{wkey}"] = sorted(
            rows_map.values(), key=lambda row: (str(row[0]), str(row[2]))
        )
    return chapters, preload_templates


def render_markdown(catalog: Dict[str, Any]) -> str:
    lines: List[str] = []
    lines.append("# 《LEFT ALIVE》游戏数据目录（M0 离线提取）")
    lines.append("")
    lines.append("> 本文档由 `tools/catalog_game_data.py` 从本地游戏归档自动生成，仅包含 Mod 开发所需的 ID、哈希、参数表与资源清单元数据（不含任何受版权保护的游戏资产文件）。")
    lines.append("")

    # 1. Core hashes
    lines.append("## 1. 核心数据表哈希（`gdat_hash` 算法：`seed=37, mul=37`）")
    lines.append("")
    lines.append("| 资产路径（不含扩展名） | `h1` 哈希 | 类型 | 所在最新归档 |")
    lines.append("| :--- | :--- | :--- | :--- |")
    for item in catalog["core_tables"]:
        lines.append(f"| `{item['path']}` | `{item['h1']}` | `{item['ext']}` | `{item['archive']}` |")
    lines.append("")

    # 2. Wanzers
    lines.append("## 2. Wanzer 机体预设与基础属性（`asset/csv/wap/wapStatus`）")
    lines.append("")
    lines.append("### 2.1 已确认的 `playerWapPlacementData` 玩家机体预设")
    lines.append("")
    lines.append("| 预设名 (`col[2]`) | 对应机体型号 | 内部实体 | 说明 |")
    lines.append("| :--- | :--- | :--- | :--- |")
    lines.append("| `playerWAP` | **Volk**（新型实验机） | `wap001` | 高机动主力机，自带全套玩家上下机与武装绑定 |")
    lines.append("| `playerOldWAP` | **Zenith HW2**（旧型泛用机） | `wap002` | 经典均衡型机体，强化滑步冲刺 |")
    lines.append("| `playerWAP_G` | **Zhelanie P3**（加尔莫尼亚标准型） | `wap003` | 重装甲低姿机体 |")
    lines.append("| `playerWAP_B` | **Zhelanie P3 变体** | `wap003` | 变体/特殊涂装配置 |")
    lines.append("| `playerWAP_Broken` | **Zhelanie P3 战损版** | `wap003_broken` | 序章/破损状态变体 |")
    lines.append("| *（Boss 机）* | **Svarog** | `wap004` | 原生为敌方 Boss，具备完整模型/动画/音效，M4 纳入 Boss 战，玩家化列为远期目标 |")
    lines.append("")

    lines.append("### 2.2 `wapStatus`（`0xeeb8fd4a`）原始耐久行")
    lines.append("")
    lines.append("| `status_id` | 机身耐久 (`body_hp`) | 腿部耐久 (`legs_hp`) | 左臂耐久 (`arm_l_hp`) | 右臂耐久 (`arm_r_hp`) |")
    lines.append("| :---: | :---: | :---: | :---: | :---: |")
    for st in catalog["wap_status"]:
        lines.append(
            f"| `{st['status_id']}` | {st['body_hp']} | {st['legs_hp']} | {st['arm_l_hp']} | {st['arm_r_hp']} |"
        )
    lines.append("")

    # 3. Weapons
    lines.append("## 3. Wanzer 武器全表（`asset/csv/equipParam` `0x365acc30`，5000~6999 系列）")
    lines.append("")
    lines.append("### 3.1 玩家可用标准与试作机甲武器")
    lines.append("")
    lines.append("| 武器 ID | 名称（日文原名） | 槽位类型 | 伤害（躯干 / 装甲） | 备弹 | 射程 | 射速间隔(s) | 盾牌耐久 |")
    lines.append("| :---: | :--- | :--- | :---: | :---: | :---: | :---: | :---: |")
    for w in catalog["wap_weapons"]:
        if w["is_enemy"] or w["is_debug_or_deprecated"]:
            continue
        lines.append(
            f"| `{w['id']}` | {w['name_jp']} | {w['slot_hint']} | {w['dmg_body']} / {w['dmg_armor']} | {w['ammo']} | {w['range']} | {w['fire_interval']} | {w['shield_hp'] or '-'} |"
        )
    lines.append("")

    lines.append("### 3.2 调试 / 高备弹 / 敌方专用武器（供街机模式与波次敌军配置参考）")
    lines.append("")
    lines.append("| 武器 ID | 名称（日文原名） | 分类 | 伤害 | 备弹 |")
    lines.append("| :---: | :--- | :--- | :---: | :---: |")
    for w in catalog["wap_weapons"]:
        if not (w["is_enemy"] or w["is_debug_or_deprecated"]):
            continue
        tag = "敌方专用" if w["is_enemy"] else "调试/废弃"
        lines.append(f"| `{w['id']}` | {w['name_jp']} | {tag} | {w['dmg_body']} | {w['ammo']} |")
    lines.append("")

    # 4. Chapters / Maps
    lines.append("## 4. 全关卡地图复用矩阵（16 个主线章节 + 6 个开发测试图）")
    lines.append("")
    lines.append("| 章节 ID | 名称 / 英文地点 | 主角 | 原生玩家机甲 (`playerWap`) | `missionUnit` 机甲武器/AI 数 | `missionSound` 已预加载机甲音效 | 原生敌方载具/机甲统计 | `playerWap` / `missionUnit` 哈希 |")
    lines.append("| :---: | :--- | :--- | :--- | :---: | :--- | :--- | :--- |")
    for ch in catalog["chapters"]:
        loc = f"{ch['name_jp']}" + (f" — {ch['location_en']}" if ch["location_en"] else "")
        pw_str = ", ".join(f"{w['preset']}(id={w['wap_id']})" for w in ch["player_waps"]) or "无"
        snd_str = ", ".join(ch["preloaded_wap_sounds"]) or "无"
        heavy_enemies = {
            k: v
            for k, v in ch["enemy_summary"].items()
            if any(t in k.lower() for t in ("wap", "tank", "heli", "boss"))
        }
        en_str = ", ".join(f"{k}×{v}" for k, v in heavy_enemies.items()) or "纯步兵/无人机"
        h_pw = ch["hashes"]["playerWapPlacementData"] or "-"
        h_mu = ch["hashes"]["missionUnit"] or "-"
        lines.append(
            f"| `{ch['chapter_id']:03d}` | {loc} | {ch['protagonist'] or '-'} | {pw_str} | {ch['wap_unit_preload_count']} | `{snd_str}` | {en_str} | `{h_pw}` / `{h_mu}` |"
        )
    lines.append("")

    # 5. Preload template summary
    lines.append("## 5. 跨地图机甲预加载模板统计（已写入 `data/game_catalog.json`）")
    lines.append("")
    lines.append("从各章节 `missionUnit%03d` 与 `missionSound%03d` 中自动汇总出全机甲武器/AI 及 `wap001`~`wap004` 音效预加载行（格式 `[asset_path, h2_int32, ext]`），M3 阶段可直接合并至任意步行章节：")
    lines.append("")
    for key, rows in catalog["wap_preload_templates"].items():
        lines.append(f"- **`{key}`**：共 `{len(rows)}` 条预加载资产行")
    lines.append("")

    return "\n".join(lines)


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate LEFT ALIVE M0 game data catalog")
    parser.add_argument("--master-dir", default=DEFAULT_MASTER_DIR, help="Path to game/resource/masterWin64")
    parser.add_argument("--json-out", default=os.path.join(REPO_ROOT, "data", "game_catalog.json"))
    parser.add_argument("--md-out", default=os.path.join(REPO_ROOT, "docs", "DATA_CATALOG.md"))
    args = parser.parse_args()

    idx = ArchiveIndex(args.master_dir)

    core_paths = [
        ("asset/csv/equipParam", "dt2"),
        ("asset/csv/equipCommonParam", "dt2"),
        ("asset/csv/equipLockOnParam", "dt2"),
        ("asset/csv/armorParam", "dt2"),
        ("asset/csv/bulletParam", "dt2"),
        ("asset/csv/difficultyParam", "dt2"),
        ("asset/csv/missionStart", "dt2"),
        ("asset/csv/wap/wapStatus", "dt2"),
        ("asset/csv/wap/wapSystemParam", "dt2"),
        ("asset/csv/wap/wapActionParam", "dt2"),
        ("asset/csv/wap/wapActionCancel", "dt2"),
        ("asset/csv/wap/wapCameraParam", "dt2"),
        ("asset/csv/wap/wapDamageFilterTable", "dt2"),
        ("asset/csv/weaponWapAim", "dt2"),
        ("asset/csv/weaponWapPartsFlag", "dt2"),
        ("asset/mission/csv/missionCommonData", "dt2"),
        ("asset/mission/csv/missionParamData", "dt2"),
        ("asset/mission/event/common/common", "lua"),
        ("asset/mission/event/common/common", "luac"),
    ]
    core_tables = []
    for p, ext in core_paths:
        h1 = gdat_tool.gdat_hash(p)
        h2 = gdat_tool.EXT_TO_H2[ext]
        hit = idx.entries.get((h1, h2))
        core_tables.append(
            {
                "path": p,
                "ext": ext,
                "h1": f"0x{h1:08x}",
                "h2": f"0x{h2:08x}",
                "archive": hit[0] if hit else None,
            }
        )

    weapons = extract_wap_weapons(idx)
    wap_status = extract_wap_status(idx)
    chapters, preload_templates = extract_chapters(idx)

    catalog = {
        "gdat_hash_algorithm": {
            "seed": 37,
            "multiplier": 37,
            "mask": "0xFFFFFFFF",
            "case_sensitive": True,
            "separator": "/",
        },
        "core_tables": core_tables,
        "wap_status": wap_status,
        "wap_weapons": weapons,
        "chapters": chapters,
        "wap_preload_templates": preload_templates,
    }

    os.makedirs(os.path.dirname(os.path.abspath(args.json_out)), exist_ok=True)
    with open(args.json_out, "w", encoding="utf-8") as jf:
        json.dump(catalog, jf, ensure_ascii=False, indent=2)

    md = render_markdown(catalog)
    os.makedirs(os.path.dirname(os.path.abspath(args.md_out)), exist_ok=True)
    with open(args.md_out, "w", encoding="utf-8") as mf:
        mf.write(md)

    print(
        f"Catalog generated: {len(weapons)} Wanzer weapons, "
        f"{len(chapters)} chapters ({sum(1 for c in chapters if c['is_story'])} story + "
        f"{sum(1 for c in chapters if not c['is_story'])} dev/test)"
    )
    print(f"  JSON -> {args.json_out}")
    print(f"  MD   -> {args.md_out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
