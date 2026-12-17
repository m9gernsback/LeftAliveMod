#!/usr/bin/env python3
"""
Round-trip unit tests for tools/dt2_tool.py.

1. Synthetic unit tests (always run, no game files required) covering all 9 dtypes (0..8),
   uncompressed vs ZLIB BILZ containers, UTF-8 / Japanese strings, and plain vs typed mode.
2. Live game archive tests (run automatically when LEFT ALIVE is installed at GAME_DIR)
   verifying lossless round-trip across ALL 338 dt2 tables in GxArchivedFile004.dat and
   all key playerWapPlacementData tables in GxArchivedFile003.dat.
"""

import json
import math
import os
import struct
import sys
import unittest

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO_ROOT, "tools"))

import dt2_tool  # noqa: E402

GAME_MASTER_DIR = os.environ.get(
    "LEFTALIVE_MASTER_DIR",
    r"E:\SteamLibrary\steamapps\common\LEFT ALIVE\game\resource\masterWin64",
)


def _cells_equal(a, b):
    if isinstance(a, float) and isinstance(b, float):
        if math.isnan(a) and math.isnan(b):
            return True
        return struct.pack("<f", a) == struct.pack("<f", b)
    if isinstance(a, dict) and isinstance(b, dict):
        if a.keys() != b.keys():
            return False
        return all(_cells_equal(a[k], b[k]) for k in a)
    return a == b


class TestDt2CodecSynthetic(unittest.TestCase):
    def test_all_dtypes_typed_roundtrip(self):
        sample = {
            "typed": True,
            "max_cols": 9,
            "bilz_flag": 7,
            "rows": [
                [],
                [
                    {"t": 0, "v": "playerWAP"},
                    {"t": 0, "v": "新型ヴァンツァー"},
                    {"t": 1, "v": 9999999999},
                    {"t": 2, "v": 130500010},
                    {"t": 3, "v": "0xfff3eee5"},
                    {"t": 4, "v": 0.0625},
                    {"t": 5, "v": 255},
                    {"t": 6, "v": -550},
                    {"t": 7, "v": None},
                ],
                [
                    {"t": 8, "v": None},
                    {"t": 5, "v": 0},
                    {"t": 6, "v": 5010},
                    {"t": 4, "v": -12.5},
                ],
            ],
        }
        blob = dt2_tool.encode_dt2_blob(sample)
        decoded = dt2_tool.decode_dt2_blob(blob, typed=True)
        self.assertEqual(decoded["max_cols"], 9)
        self.assertEqual(decoded["num_rows"], 3)
        self.assertEqual(decoded["bilz_flag"], 7)
        for r1, r2 in zip(sample["rows"], decoded["rows"]):
            self.assertEqual(len(r1), len(r2))
            for c1, c2 in zip(r1, r2):
                self.assertTrue(_cells_equal(c1, c2), f"{c1!r} != {c2!r}")

    def test_plain_json_editing_roundtrip(self):
        sample = {
            "typed": False,
            "max_cols": 13,
            "rows": [
                [],
                [0, None, "playerWAP", 1000, 2, 0, 0, 750, 5010, 5300, 5200, 5100, 1],
                [1, "Volk Custom", "playerOldWAP", 0, 2, 1, 1, 751, 5030, 5030, 5211, 5100, 1],
            ],
        }
        blob = dt2_tool.encode_dt2_blob(sample)
        # Re-encode through JSON text to mirror CLI workflow
        decoded = dt2_tool.decode_dt2_blob(blob, typed=False)
        json_text = json.dumps(decoded, ensure_ascii=False)
        reloaded = json.loads(json_text)
        blob2 = dt2_tool.encode_dt2_blob(reloaded)
        decoded2 = dt2_tool.decode_dt2_blob(blob2, typed=False)
        self.assertEqual(decoded["rows"], sample["rows"])
        self.assertEqual(decoded2["rows"], sample["rows"])

    def test_uncompressed_bilz_flag0(self):
        sample = {
            "typed": True,
            "max_cols": 1,
            "bilz_flag": 0,
            "rows": [[]],
        }
        blob = dt2_tool.encode_dt2_blob(sample)
        decoded = dt2_tool.decode_dt2_blob(blob, typed=True)
        self.assertEqual(decoded["bilz_flag"], 0)
        self.assertEqual(decoded["rows"], [[]])


@unittest.skipUnless(
    os.path.isfile(os.path.join(GAME_MASTER_DIR, "GxArchivedFile004.dat")),
    "LEFT ALIVE game archives not found locally",
)
class TestDt2CodecRealArchives(unittest.TestCase):
    def test_all_dt2_in_archive_004_lossless_roundtrip(self):
        archive = os.path.join(GAME_MASTER_DIR, "GxArchivedFile004.dat")
        checked = 0
        with open(archive, "rb") as f:
            magic, count = struct.unpack("<4sI", f.read(8))
            self.assertEqual(magic, b"GDAT")
            tbl = f.read(count * 20)
            for i in range(count):
                h1, h2, off, sz = struct.unpack_from("<IIQI", tbl, i * 20)
                if h2 != dt2_tool.DT2_H2:
                    continue
                f.seek(off)
                raw = f.read(sz)
                dec1 = dt2_tool.decode_dt2_blob(raw, typed=True)
                reenc = dt2_tool.encode_dt2_blob(dec1)
                dec2 = dt2_tool.decode_dt2_blob(reenc, typed=True)

                self.assertEqual(dec1["max_cols"], dec2["max_cols"], f"h1=0x{h1:08x}")
                self.assertEqual(dec1["num_rows"], dec2["num_rows"], f"h1=0x{h1:08x}")
                self.assertEqual(dec1["bilz_flag"], dec2["bilz_flag"], f"h1=0x{h1:08x}")
                for r_idx, (r1, r2) in enumerate(zip(dec1["rows"], dec2["rows"])):
                    self.assertEqual(len(r1), len(r2), f"h1=0x{h1:08x} row={r_idx}")
                    for c_idx, (c1, c2) in enumerate(zip(r1, r2)):
                        self.assertTrue(
                            _cells_equal(c1, c2),
                            f"Mismatch h1=0x{h1:08x} r={r_idx} c={c_idx}: {c1!r} != {c2!r}",
                        )
                checked += 1
        self.assertEqual(checked, 338)

    def test_player_wap_placement_tables_in_archive_003(self):
        archive = os.path.join(GAME_MASTER_DIR, "GxArchivedFile003.dat")
        target_hashes = [
            0x027765FB,
            0x03FE2E3F,
            0x1AE3EA3B,
            0x1C6AB27F,
            0x43915B95,
            0x7EA67151,
            0x802D3995,
            0x833ACA1D,
            0x84C19261,
            0x9A208619,
            0x9BA74E5D,
            0x9D2E16A1,
            0xB370CF5D,
            0xDFCED47F,
        ]
        for h1 in target_hashes:
            raw = dt2_tool.load_dt2_from_gdat(archive, h1)
            dec1 = dt2_tool.decode_dt2_blob(raw, typed=True)
            reenc = dt2_tool.encode_dt2_blob(dec1)
            dec2 = dt2_tool.decode_dt2_blob(reenc, typed=True)
            self.assertEqual(dec1["rows"], dec2["rows"], f"h1=0x{h1:08x}")


if __name__ == "__main__":
    unittest.main(verbosity=2)
