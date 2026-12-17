#!/usr/bin/env python3
"""
GDAT archive inspector, hash calculator, unpacker, and patcher for LEFT ALIVE
(Silicon Studio OROCHI 4).

Archive layout (GxArchivedFile000.dat ~ GxArchivedFile004.dat):
    0x00: char[4]  magic = "GDAT"
    0x04: uint32   file_count
    0x08: Entry[file_count], each 20 bytes: <IIQI (h1, h2, offset, size)
          followed by uint32[file_count] reserved/zeroed table
          followed by raw entry payloads.

Hash algorithm (verified against LEFT ALIVE archives):
    h1(path_without_ext) = polynomial rolling hash with seed=37, mul=37
    (case-sensitive, forward-slash '/' path separator, e.g. "asset/csv/equipParam").
"""

import argparse
import os
import struct
import sys
from collections import Counter
from typing import Dict, Iterator, List, Tuple

KNOWN_H2_EXT: Dict[int, str] = {
    0x62E4DA11: "luac",
    0x7735E52E: "lua",
    0xC9460C63: "dt2",
    0xFC397BB3: "tex",
    0x428A4770: "tex1",
    0x428A4771: "tex2",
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
    0xA0D5B4BC: "mdlc",
    0x22BD2F74: "rrd",
    0xA2675FFF: "iks",
    0x40620B5E: "rcp",
    0x524A23F3: "vsb",
    0xA0B392DF: "psb",
    0x78D18BA8: "dpp",
}

EXT_TO_H2: Dict[str, int] = {ext: h2 for h2, ext in KNOWN_H2_EXT.items()}


def gdat_hash(path: str) -> int:
    """Compute OROCHI 4 GDAT h1 hash for an asset path (without extension)."""
    normalized = path.replace("\\", "/")
    h = 37
    for b in normalized.encode("ascii"):
        h = (h * 37 + b) & 0xFFFFFFFF
    return h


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


def build_gdat_archive(entries: List[Tuple[int, int, bytes]], out_path: str) -> None:
    """
    Build a GDAT archive from a list of (h1, h2, payload_bytes).
    Entries are sorted by (h2, h1) to mirror official archive ordering (binary-search friendly).
    """
    sorted_entries = sorted(entries, key=lambda item: (item[1], item[0]))
    count = len(sorted_entries)
    data_start = 8 + count * 20 + count * 4

    table = bytearray()
    cur_off = data_start
    for h1, h2, payload in sorted_entries:
        table.extend(struct.pack("<IIQI", h1, h2, cur_off, len(payload)))
        cur_off += len(payload)

    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(struct.pack("<4sI", b"GDAT", count))
        f.write(table)
        f.write(b"\x00" * (count * 4))
        for _h1, _h2, payload in sorted_entries:
            f.write(payload)


def patch_gdat_archive(
    base_archive: str,
    overrides: Dict[Tuple[int, int], bytes],
    out_path: str,
) -> Tuple[int, int]:
    """
    Create a new GDAT archive starting from base_archive with (h1, h2) overrides
    replaced or added. Returns (replaced_count, added_count).
    """
    merged: Dict[Tuple[int, int], bytes] = {}
    _count, entries = iter_gdat_entries(base_archive)
    with open(base_archive, "rb") as f:
        for _idx, h1, h2, off, sz in entries:
            f.seek(off)
            merged[(h1, h2)] = f.read(sz)

    replaced = 0
    added = 0
    for key, payload in overrides.items():
        if key in merged:
            replaced += 1
        else:
            added += 1
        merged[key] = payload

    entry_list = [(h1, h2, payload) for (h1, h2), payload in merged.items()]
    build_gdat_archive(entry_list, out_path)
    return replaced, added


def cmd_info(args: argparse.Namespace) -> None:
    count, entries = iter_gdat_entries(args.archive)
    size_mb = os.path.getsize(args.archive) / (1024 * 1024)
    h2_counts: Counter = Counter()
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


def cmd_hash(args: argparse.Namespace) -> None:
    for p in args.paths:
        print(f"0x{gdat_hash(p):08x}  {p}")


def cmd_extract(args: argparse.Namespace) -> None:
    count, entries = iter_gdat_entries(args.archive)
    filter_h2 = None
    if args.h2:
        if args.h2.lower() in EXT_TO_H2:
            filter_h2 = EXT_TO_H2[args.h2.lower()]
        else:
            filter_h2 = int(args.h2, 16)

    os.makedirs(args.output, exist_ok=True)
    extracted = 0
    with open(args.archive, "rb") as f:
        for _idx, h1, h2, off, sz in entries:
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


def cmd_patch(args: argparse.Namespace) -> None:
    overrides: Dict[Tuple[int, int], bytes] = {}
    for spec in args.override:
        # Format: asset/path.ext=local_file  OR  0xH1:0xH2=local_file
        if "=" not in spec:
            raise ValueError(f"Invalid --override spec (expected target=local_file): {spec}")
        target, local_file = spec.split("=", 1)
        with open(local_file, "rb") as lf:
            payload = lf.read()
        if ":" in target and target.lower().startswith("0x"):
            h1_s, h2_s = target.split(":", 1)
            key = (int(h1_s, 16), int(h2_s, 16))
        else:
            base_path, ext = os.path.splitext(target)
            ext = ext.lstrip(".").lower()
            if ext not in EXT_TO_H2:
                raise ValueError(f"Unknown extension '{ext}' in override target: {target}")
            key = (gdat_hash(base_path), EXT_TO_H2[ext])
        overrides[key] = payload

    replaced, added = patch_gdat_archive(args.base, overrides, args.output)
    print(f"Patched GDAT written to {args.output} (replaced={replaced}, added={added})")


def main() -> int:
    parser = argparse.ArgumentParser(description="LEFT ALIVE GDAT archive tool")
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_info = sub.add_parser("info", help="Print archive summary and type distribution")
    p_info.add_argument("archive", help="Path to GxArchivedFileXXX.dat")
    p_info.set_defaults(func=cmd_info)

    p_hash = sub.add_parser("hash", help="Compute GDAT h1 hash for asset paths (without extension)")
    p_hash.add_argument("paths", nargs="+", help="Asset path(s), e.g. asset/csv/equipParam")
    p_hash.set_defaults(func=cmd_hash)

    p_ext = sub.add_parser("extract", help="Extract files from a GDAT archive")
    p_ext.add_argument("archive", help="Path to GxArchivedFileXXX.dat")
    p_ext.add_argument("output", help="Output directory")
    p_ext.add_argument("--h2", help="Filter by extension name (lua/luac/dt2/...) or hex h2 hash")
    p_ext.add_argument("--limit", type=int, default=0, help="Max number of files to extract (0 = all)")
    p_ext.set_defaults(func=cmd_extract)

    p_patch = sub.add_parser("patch", help="Build a patched GDAT archive with overridden entries")
    p_patch.add_argument("base", help="Base GDAT archive (e.g. GxArchivedFile004.dat)")
    p_patch.add_argument("output", help="Output patched GDAT path")
    p_patch.add_argument(
        "--override",
        action="append",
        required=True,
        help="Override entry as 'asset/path.dt2=local.dt2' or '0xH1:0xH2=local.bin'",
    )
    p_patch.set_defaults(func=cmd_patch)

    args = parser.parse_args()
    args.func(args)
    return 0


if __name__ == "__main__":
    sys.exit(main())
