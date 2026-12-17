#!/usr/bin/env python3
"""Unit tests for tools/gdat_tool.py (hash algorithm & GDAT build/patch round-trip)."""

import os
import sys
import tempfile
import unittest

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO_ROOT, "tools"))

import gdat_tool  # noqa: E402


class TestGdatTool(unittest.TestCase):
    def test_verified_gdat_hashes(self):
        expected = {
            "asset/csv/equipParam": 0x365ACC30,
            "asset/csv/wap/wapStatus": 0xEEB8FD4A,
            "asset/csv/missionStart": 0x74B43957,
            "asset/mission/csv/missionCommonData": 0x5C95B255,
            "asset/mission/csv/missionParamData": 0x4DE83429,
            "asset/mission/pack/missionSound010": 0xDD9C46F3,
            "asset/mission/pack/missionUnit130": 0xDF5C7119,
            "asset/mission/csv/missionData130/playerWapPlacementData130": 0x1C6AB27F,
            "asset/mission/event/common/common": 0xF2BE6F97,
        }
        for path, h1 in expected.items():
            self.assertEqual(gdat_tool.gdat_hash(path), h1, path)
            # Backslash normalization should match forward slash
            self.assertEqual(gdat_tool.gdat_hash(path.replace("/", "\\")), h1)

    def test_build_and_patch_roundtrip(self):
        with tempfile.TemporaryDirectory() as tmp:
            base_path = os.path.join(tmp, "base.dat")
            patched_path = os.path.join(tmp, "patched.dat")

            h_a = gdat_tool.gdat_hash("asset/test/a")
            h_b = gdat_tool.gdat_hash("asset/test/b")
            h_c = gdat_tool.gdat_hash("asset/test/c")
            h2_dt2 = gdat_tool.EXT_TO_H2["dt2"]
            h2_lua = gdat_tool.EXT_TO_H2["lua"]

            gdat_tool.build_gdat_archive(
                [(h_b, h2_dt2, b"payload_b"), (h_a, h2_lua, b"-- lua a")],
                base_path,
            )

            replaced, added = gdat_tool.patch_gdat_archive(
                base_path,
                {(h_b, h2_dt2): b"payload_b_v2", (h_c, h2_dt2): b"payload_c"},
                patched_path,
            )
            self.assertEqual((replaced, added), (1, 1))

            count, entries = gdat_tool.iter_gdat_entries(patched_path)
            self.assertEqual(count, 3)
            got = {}
            with open(patched_path, "rb") as f:
                for _idx, h1, h2, off, sz in entries:
                    f.seek(off)
                    got[(h1, h2)] = f.read(sz)

            self.assertEqual(got[(h_a, h2_lua)], b"-- lua a")
            self.assertEqual(got[(h_b, h2_dt2)], b"payload_b_v2")
            self.assertEqual(got[(h_c, h2_dt2)], b"payload_c")


if __name__ == "__main__":
    unittest.main(verbosity=2)
