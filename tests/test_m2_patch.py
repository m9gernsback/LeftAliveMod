"""Unit and integration tests for M2 patch builder, fixed-size dt2 invariant, and LuaJIT 2.0 compilation."""

import os
import tempfile
import unittest
from pathlib import Path

from tools.build_m2_patch import (
    DEFAULT_GAME_RES,
    SUPPORTED_M2_CHAPTERS,
    VALID_WANZER_PRESETS,
    build_m2_patch,
    generate_m2_main_script,
    generate_m2_mission_script,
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

        for ch, base_id, mod_id in [(10, 0, 9), (30, 0, 9), (100, 2, 9), (130, 0, 2)]:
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
                        raw, preset, r_arm, l_arm, r_shd, l_shd, base_wap_id=base_id, mod_wap_id=mod_id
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
                    self.assertEqual(target_row[6], 1)
                    self.assertEqual(target_row[8:12], [r_arm, l_arm, r_shd, l_shd])

            self.assertEqual(
                len(sizes),
                1,
                f"Ch{ch:03d} patched dt2 size varied across presets/weapons: {sizes}",
            )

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
            # Verify equipParam unlocks Railgun (5200) col[54] -> 1 for all frames
            ep_h1 = gdat_hash("asset/csv/equipParam")
            self.assertIn((ep_h1, DT2_H2), idx)
            off, sz = idx[(ep_h1, DT2_H2)]
            with open(out_dat, "rb") as f:
                f.seek(off)
                ep_dec = decode_dt2_blob(f.read(sz))
                rg_row = next(r for r in ep_dec["rows"][1:] if r and r[0] == 5200)
                self.assertEqual(rg_row[54], 1)

            # Verify missionUnit010 includes gatling001_l preload
            u010_h1 = gdat_hash("asset/mission/pack/missionUnit010")
            self.assertIn((u010_h1, DT2_H2), idx)
            off, sz = idx[(u010_h1, DT2_H2)]
            with open(out_dat, "rb") as f:
                f.seek(off)
                u010_paths = {r[0] for r in decode_dt2_blob(f.read(sz))["rows"] if r and isinstance(r[0], str)}
                self.assertIn("asset/model/equip/wap/gatling001_l/gatling001_l_l0_header", u010_paths)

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
                    row = next(r for r in dec["rows"][1:] if r[0] == meta["mod_wap_id"])
                    self.assertEqual(row[2], "playerOldWAP")
                    self.assertEqual(row[3], 900)
                    self.assertEqual(row[8:12], [5030, 5410, 5200, 5100])

                    for pref in ("PROGRESS", "MISSION", "MAIN"):
                        sc_h1 = gdat_hash(f"asset/mission/event/chapter{ch:03d}/{pref}_{ch:03d}_0000")
                        self.assertIn((sc_h1, LUAC_H2), idx)
                        off, sz = idx[(sc_h1, LUAC_H2)]
                        f.seek(off)
                        self.assertTrue(f.read(4) == b"\x1bLJ\x01")


if __name__ == "__main__":
    unittest.main()
