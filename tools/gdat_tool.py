#!/usr/bin/env python3
"""
GDAT archive inspector & unpacker for LEFT ALIVE (Silicon Studio OROCHI 4).

Archive layout (GxArchivedFile000.dat ~ GxArchivedFile004.dat):
    0x00: char[4]  magic = "GDAT"
    0x04: uint32   file_count
    0x08: Entry[file_count], each 20 bytes: <IIQI (h1, h2, offset, size)
          followed by uint32[file_count] reserved/zeroed table.
"""

import argparse
import os
import struct
import sys
from collections import Counter
from typing import Iterator, Tuple

KNOWN_H2_EXT = {
    0x62E4DA11: "luac",
    0x7735E52E: "lua",
    0xC9460C63: "dt2",
    0xFC397BB3: "tex",
    0x428A4770: "tex1",
    0xFA61C1D7: "mdl",
    0xD91E9E65: "hlk",
    0x4755C663: "cms",
    0x5428F6D8: "cmss",
    0x78EE6CEF: "csd",
    0x72F36B37: "csdt",
    0x35030D48: "csdp",
    0xADD2E39F: "csh",
    0xD006196F: "cso",
    0x7228705A: "bps",
    0x3CE77FBD: "spk",
    0x0B8D984E: "asq",
    0xCC8191B1: "mcl",
    0x81995C35: "coj",
    0xDBB86B4B: "dssp",
}


def iter_gdat_entries(path: str) -> Tuple[int, Iterator[Tuple[int, int, int, int, int]]]:
    """Return (file_count, generator of (index, h1, h2, offset, size))."""
    with open(path, "rb") as f:
        header = f.read(8)
        if len(header) < 8:
            raise ValueError(f"File too small: {path}")
        magic, count = struct.unpack("<4sI", header)
        if magic != b"GDAT":
            raise ValueError(f"Not a GDAT archive (magic={magic!r}): {path}")
        table = f.read(count * 20)

    def _gen():
        for i in range(count):
            h1, h2, off, sz = struct.unpack_from("<IIQI", table, i * 20)
            yield i, h1, h2, off, sz

    return count, _gen()


def cmd_info(args: argparse.Namespace) -> None:
    count, entries = iter_gdat_entries(args.archive)
    size_mb = os.path.getsize(args.archive) / (1024 * 1024)
    h2_counts = Counter()
    total_data = 0
    min_off = 1 << 62
    for _, _, h2, off, sz in entries:
        h2_counts[h2] += 1
        total_data += sz
        if off < min_off:
            min_off = off

    print(f"Archive   : {args.archive}")
    print(f"File size : {size_mb:.2f} MB")
    print(f"Entries   : {count}")
    print(f"Data sum  : {total_data / (1024 * 1024):.2f} MB")
    print(f"Min offset: 0x{min_off:x} (table_end=0x{8 + count * 20:x}, gap={min_off - (8 + count * 20)} B)")
    print(f"Unique h2 : {len(h2_counts)}")
    for h2, cnt in h2_counts.most_common(20):
        ext = KNOWN_H2_EXT.get(h2, "unknown")
        print(f"  0x{h2:08x} ({ext:6s}): {cnt}")


def cmd_extract(args: argparse.Namespace) -> None:
    count, entries = iter_gdat_entries(args.archive)
    filter_h2 = None
    if args.h2:
        if args.h2.lower() in KNOWN_H2_EXT.values():
            rev = {v: k for k, v in KNOWN_H2_EXT.items()}
            filter_h2 = rev[args.h2.lower()]
        else:
            filter_h2 = int(args.h2, 16)

    os.makedirs(args.output, exist_ok=True)
    extracted = 0
    with open(args.archive, "rb") as f:
        for idx, h1, h2, off, sz in entries:
            if filter_h2 is not None and h2 != filter_h2:
                continue
            ext = KNOWN_H2_EXT.get(h2, f"{h2:08x}")
            sub_dir = os.path.join(args.output, ext)
            os.makedirs(sub_dir, exist_ok=True)
            out_path = os.path.join(sub_dir, f"{h1:08x}_{h2:08x}.{ext}")
            f.seek(off)
            data = f.read(sz)
            with open(out_path, "wb") as out_f:
                out_f.write(data)
            extracted += 1
            if args.limit and extracted >= args.limit:
                break

    print(f"Extracted {extracted} / {count} files to {args.output}")


def main() -> int:
    parser = argparse.ArgumentParser(description="LEFT ALIVE GDAT archive tool")
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_info = sub.add_parser("info", help="Print archive summary and type distribution")
    p_info.add_argument("archive", help="Path to GxArchivedFileXXX.dat")
    p_info.set_defaults(func=cmd_info)

    p_ext = sub.add_parser("extract", help="Extract files from a GDAT archive")
    p_ext.add_argument("archive", help="Path to GxArchivedFileXXX.dat")
    p_ext.add_argument("output", help="Output directory")
    p_ext.add_argument("--h2", help="Filter by extension name (lua/luac/dt2/...) or hex h2 hash")
    p_ext.add_argument("--limit", type=int, default=0, help="Max number of files to extract (0 = all)")
    p_ext.set_defaults(func=cmd_extract)

    args = parser.parse_args()
    args.func(args)
    return 0


if __name__ == "__main__":
    sys.exit(main())
