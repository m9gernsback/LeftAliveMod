"""Unit and integration tests for M2 patch builder, fixed-size dt2 invariant, and LuaJIT 2.0 compilation."""

import os
import tempfile
import unittest
from pathlib import Path

from tools.build_m2_patch import (
    DEFAULT_GAME_RES,
    MISSION_PARAM_ROW10_SIG,
    MOD_WAP_RESUPPLY_GROUPS,
    SUPPORTED_M2_CHAPTERS,
    SUPPORTED_M3_CHAPTERS,
    VALID_WANZER_PRESETS,
    WAVE_GROUP_IDS,
    build_m2_patch,
    generate_m2_main_script,
    generate_m2_mission_script,
    get_resupply_slots,
    patch_enemy_placement_dt2,
    patch_mission_param_dt2,
    patch_player_wap_dt2,
)
from tools.dt2_tool import DT2_H2, decode_dt2_blob, decompress_dt2_blob
from tools.gdat_tool import gdat_hash, iter_gdat_entries
from tools.luajit_tool import LUAC_H2, compile_lua_source


class TestM2PatchBuilder(unittest.TestCase):
    def test_luajit_compile_generated_script(self):
        src = generate_m2_main_script(
            chapter_id=10,
            wap_id=0,
            auto_board=True,
            disable_autosave=True,
            extra_enemy_groups=[10, 20, 70],
            play_wap_bgm=True,
        )
        bc = compile_lua_source(src)
        self.assertTrue(bc.startswith(b"\x1bLJ\x01\x02"))
        self.assertGreater(len(bc), 100)
        # Never emit crashing live-gameplay l_leaveWap() / l_killPlayerWap() calls
        self.assertNotIn("l_leaveWap(", src)
        self.assertNotIn("l_killPlayerWap(", src)

    @unittest.skipUnless(
        (DEFAULT_GAME_RES / "GxArchivedFile003.dat").is_file()
        and (DEFAULT_GAME_RES / "GxArchivedFile004.dat").is_file(),
        "Local LEFT ALIVE game archives not present",
    )
    def test_fixed_size_player_wap_invariant_across_all_presets_and_weapons(self):
        # Load real Ch010 and Ch130 playerWapPlacementData blobs
        arc3 = DEFAULT_GAME_RES / "GxArchivedFile003.dat"
        entries_map = {}
        _, entries = iter_gdat_entries(str(arc3))
        for _, h1, h2, off, sz in entries:
            if h2 == DT2_H2:
                entries_map[h1] = (off, sz)

        for ch, base_id, mod_id, spawn_pt in [
            (10, 0, 9, None),
            (20, None, 9, 1),
            (21, None, 9, 1),
            (30, 0, 9, None),
            (40, None, 9, 1),
            (50, None, 9, 1),
            (100, 2, 9, None),
            (130, 0, 2, None),
            (141, None, 9, 1),
        ]:
            path = f"asset/mission/csv/missionData{ch:03d}/playerWapPlacementData{ch:03d}"
            off, sz = entries_map[gdat_hash(path)]
            with open(arc3, "rb") as f:
                f.seek(off)
                raw = f.read(sz)

            sizes = set()
            weapon_combos = [
                (5010, 5300, 5200, 5100),
                (5500, 255, 5211, 5210),
                (5410, 5410, 255, 255),
                (5000, 5029, 5241, 5310),
            ]
            for preset in VALID_WANZER_PRESETS:
                for r_arm, l_arm, r_shd, l_shd in weapon_combos:
                    patched = patch_player_wap_dt2(
                        raw,
                        preset,
                        r_arm,
                        l_arm,
                        r_shd,
                        l_shd,
                        base_wap_id=base_id,
                        mod_wap_id=mod_id,
                        spawn_point_id=spawn_pt,
                    )
                    sizes.add(len(patched))
                    # Verify uncompressed BILZ flag=0 with exact size (zero trailing bytes)
                    hdr, body, flag = decompress_dt2_blob(patched)
                    self.assertEqual(flag, 0)
                    self.assertEqual(len(patched), len(hdr) + 16 + len(body))

                    dec = decode_dt2_blob(patched)
                    # Find dedicated mod_wap_id row
                    target_row = next(r for r in dec["rows"][1:] if r[0] == mod_id)
                    self.assertEqual(target_row[2], preset)
                    self.assertEqual(target_row[3], 900)
                    if spawn_pt is not None:
                        self.assertEqual(target_row[4], spawn_pt)
                    self.assertEqual(target_row[6], 1)
                    self.assertEqual(target_row[8:12], [r_arm, l_arm, r_shd, l_shd])

            self.assertEqual(
                len(sizes),
                1,
                f"Ch{ch:03d} patched dt2 size varied across presets/weapons: {sizes}",
            )

    @unittest.skipUnless(
        (DEFAULT_GAME_RES / "GxArchivedFile003.dat").is_file(),
        "Local LEFT ALIVE game archives not present",
    )
    def test_fixed_size_mission_param_row10_mirroring_all_16_chapters(self):
        arc3 = DEFAULT_GAME_RES / "GxArchivedFile003.dat"
        mp_h1 = gdat_hash("asset/mission/csv/missionParamData")
        _, entries = iter_gdat_entries(str(arc3))
        off, sz = next((o, s) for _, h1, h2, o, s in entries if h1 == mp_h1 and h2 == DT2_H2)
        with open(arc3, "rb") as f:
            f.seek(off)
            raw_mp = f.read(sz)

        orig_rows = decode_dt2_blob(raw_mp)["rows"]
        orig_by_ch = {r[0]: r for r in orig_rows[1:] if r}
        sizes = set()

        all_chs = sorted(SUPPORTED_M3_CHAPTERS.keys())
        self.assertEqual(len(all_chs), 16)
        for target_ch in all_chs:
            patched = patch_mission_param_dt2(raw_mp, all_chs, start_chapter=target_ch)
            sizes.add(len(patched))
            hdr, body, flag = decompress_dt2_blob(patched)
            self.assertEqual(flag, 0)
            self.assertEqual(len(patched), len(hdr) + 16 + len(body))

            dec = decode_dt2_blob(patched)
            self.assertEqual(dec["num_rows"], len(orig_rows))
            r1 = dec["rows"][1]
            expected = orig_by_ch[target_ch]
            self.assertEqual(r1[0], 10)
            self.assertEqual(r1[1], MISSION_PARAM_ROW10_SIG)
            self.assertEqual(r1[2], target_ch)
            self.assertEqual(r1[3], target_ch)
            self.assertEqual(r1[4], expected[4])
            self.assertEqual(r1[5], expected[5])
            self.assertEqual(r1[6], expected[6])
            self.assertEqual(r1[11], expected[11])
            self.assertEqual(r1[14], expected[14])
            self.assertEqual(r1[18], expected[18])
            self.assertEqual(r1[19], expected[19])
            self.assertEqual(r1[21], 0)

        self.assertEqual(len(sizes), 1, f"missionParamData size varied across chapters: {sizes}")

    @unittest.skipUnless(
        (DEFAULT_GAME_RES / "GxArchivedFile004.dat").is_file(),
        "Local LEFT ALIVE game archives not present",
    )
    def test_full_m2_patch_build_and_archive_verification(self):
        with tempfile.TemporaryDirectory() as td:
            out_dat = Path(td) / "GxArchivedFile004.mod.dat"
            manifest = build_m2_patch(
                game_res_dir=DEFAULT_GAME_RES,
                out_path=out_dat,
                preset_id="playerOldWAP",
                weapon_r_arm=5030,
                weapon_l_arm=5410,
                weapon_r_shd=5200,
                weapon_l_shd=5100,
                auto_board=True,
                disable_autosave=True,
            )
            self.assertTrue(out_dat.is_file())
            self.assertEqual(len(manifest["chapters"]), len(SUPPORTED_M2_CHAPTERS))

            # Verify output GDAT contains all 11 playerWap dt2 + MISSION luac entries
            count, entries = iter_gdat_entries(str(out_dat))
            self.assertGreater(count, 1852)
            idx = {(h1, h2): (off, sz) for _, h1, h2, off, sz in entries}
            # Verify equipParam unlocks Railgun (5200) col[54] -> 1 & scales ammo 3x
            ep_h1 = gdat_hash("asset/csv/equipParam")
            self.assertIn((ep_h1, DT2_H2), idx)
            off, sz = idx[(ep_h1, DT2_H2)]
            with open(out_dat, "rb") as f:
                f.seek(off)
                ep_dec = decode_dt2_blob(f.read(sz))
                rg_row = next(r for r in ep_dec["rows"][1:] if r and r[0] == 5200)
                self.assertEqual(rg_row[54], 1)
                self.assertEqual(rg_row[14], 40)  # 8 * 5
                mg_row = next(r for r in ep_dec["rows"][1:] if r and r[0] == 5010)
                self.assertEqual(mg_row[14], 3000)  # 600 * 5

            # Verify missionUnit010 includes gatling001_l and Boss Svarog AI preloads
            u010_h1 = gdat_hash("asset/mission/pack/missionUnit010")
            self.assertIn((u010_h1, DT2_H2), idx)
            off, sz = idx[(u010_h1, DT2_H2)]
            with open(out_dat, "rb") as f:
                f.seek(off)
                u010_paths = {r[0] for r in decode_dt2_blob(f.read(sz))["rows"] if r and isinstance(r[0], str)}
                self.assertIn("asset/model/equip/wap/gatling001_l/gatling001_l_l0_header", u010_paths)
                self.assertIn("asset/aiscript/wap_boss2", u010_paths)
                self.assertIn("asset/aiscript/tank_lib", u010_paths)

            # Verify missionSound010 includes Boss Svarog (wap004) sounds
            s010_h1 = gdat_hash("asset/mission/pack/missionSound010")
            self.assertIn((s010_h1, DT2_H2), idx)
            off, sz = idx[(s010_h1, DT2_H2)]
            with open(out_dat, "rb") as f:
                f.seek(off)
                s010_paths = {r[0] for r in decode_dt2_blob(f.read(sz))["rows"] if r and isinstance(r[0], str)}
                self.assertIn("asset/sound/wap004_anim/wap004_anim_footsteps", s010_paths)

            # Verify 15/16 chapters (all except empty Ch020) have 5 M4 Wave Skirmish groups
            self.assertEqual(manifest["wave_ready_chapters"], 15)

            # Verify missionParamData col[21] == 0 for all M2 chapters
            mp_h1 = gdat_hash("asset/mission/csv/missionParamData")
            self.assertIn((mp_h1, DT2_H2), idx)
            off, sz = idx[(mp_h1, DT2_H2)]
            with open(out_dat, "rb") as f:
                f.seek(off)
                mp_dec = decode_dt2_blob(f.read(sz))
                for r in mp_dec["rows"][1:]:
                    if r and r[0] in SUPPORTED_M2_CHAPTERS:
                        self.assertEqual(r[21], 0)

            with open(out_dat, "rb") as f:
                for ch, meta in SUPPORTED_M2_CHAPTERS.items():
                    wap_h1 = gdat_hash(
                        f"asset/mission/csv/missionData{ch:03d}/playerWapPlacementData{ch:03d}"
                    )
                    self.assertIn((wap_h1, DT2_H2), idx)
                    off, sz = idx[(wap_h1, DT2_H2)]
                    f.seek(off)
                    dec = decode_dt2_blob(f.read(sz))
                    # Verify safe Mod Wanzer slots (ID strictly <= 9, total rows <= 10, strictly sorted)
                    all_ids = [r[0] for r in dec["rows"][1:] if r and isinstance(r[0], int)]
                    self.assertLessEqual(max(all_ids), 9, f"Ch{ch:03d} playerWap ID exceeded engine max 9: {all_ids}")
                    self.assertLessEqual(len(all_ids), 10, f"Ch{ch:03d} playerWap row count exceeded 10: {len(all_ids)}")
                    self.assertEqual(all_ids, sorted(all_ids), f"Ch{ch:03d} playerWap rows not strictly sorted by col[0]: {all_ids}")
                    for slot_wid, slot_gid in get_resupply_slots(meta["mod_wap_id"]):
                        row = next(r for r in dec["rows"][1:] if r[0] == slot_wid)
                        self.assertEqual(row[2], "playerOldWAP")
                        self.assertEqual(row[3], slot_gid)
                        self.assertEqual(row[8:12], [5030, 5410, 5200, 5100])

                    # Verify Wave Skirmish enemyPlacementData%03d for all 15 enemy-bearing chapters
                    if ch != 20:
                        ep_ch_h1 = gdat_hash(
                            f"asset/mission/csv/missionData{ch:03d}/enemyPlacementData{ch:03d}"
                        )
                        self.assertIn((ep_ch_h1, DT2_H2), idx)
                        off, sz = idx[(ep_ch_h1, DT2_H2)]
                        f.seek(off)
                        ep_ch_dec = decode_dt2_blob(f.read(sz))
                        ep_ids = [r[0] for r in ep_ch_dec["rows"][1:] if r and isinstance(r[0], int)]
                        self.assertEqual(
                            ep_ids,
                            sorted(ep_ids),
                            f"Ch{ch:03d} enemyPlacementData not strictly sorted by col[0]!",
                        )
                        groups_present = {r[2] for r in ep_ch_dec["rows"][1:] if len(r) > 2}
                        for wgid in WAVE_GROUP_IDS:
                            self.assertIn(wgid, groups_present, f"Missing wave group {wgid} in Ch{ch:03d}")
                        # Verify Ch130 Wave 1 infantry resolves to native ene_elite (not missing ene_normal)
                        if ch == 130:
                            w1_presets = [r[5] for r in ep_ch_dec["rows"][1:] if len(r) > 5 and r[2] == 9101]
                            self.assertNotIn("ene_normal", w1_presets)
                            self.assertIn("ene_elite", w1_presets)
                        # Verify Wave 5 has Boss Svarog (bossWAP_R on Ch130, bossWAP_B elsewhere)
                        w5_presets = [r[5] for r in ep_ch_dec["rows"][1:] if len(r) > 5 and r[2] == 9105]
                        expected_boss = "bossWAP_R" if ch == 130 else "bossWAP_B"
                        self.assertIn(expected_boss, w5_presets)

                    for pref in ("PROGRESS", "MISSION", "MAIN"):
                        sc_h1 = gdat_hash(f"asset/mission/event/chapter{ch:03d}/{pref}_{ch:03d}_0000")
                        self.assertIn((sc_h1, LUAC_H2), idx)
                        off, sz = idx[(sc_h1, LUAC_H2)]
                        f.seek(off)
                        self.assertTrue(f.read(4) == b"\x1bLJ\x01")


if __name__ == "__main__":
    unittest.main()
