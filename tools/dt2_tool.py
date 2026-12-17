#!/usr/bin/env python3
"""
Orochi dt2 (BILZ/ZLIB) binary table parser for LEFT ALIVE.

Usage:
    python tools/dt2_tool.py inspect <GxArchivedFileXXX.dat> <hex_h1>
    python tools/dt2_tool.py parse <file.dt2>
"""

import argparse
import json
import struct
import sys
import zlib
from typing import Any, Dict, List, Tuple

DT2_H2 = 0xC9460C63


def decompress_dt2_blob(raw: bytes) -> Tuple[bytes, bytes]:
    """Split a raw dt2 file into (header_before_BILZ, decompressed_body)."""
    pos = raw.find(b"BILZ")
    if pos == -1:
        raise ValueError("BILZ signature not found in dt2 blob")
    uncomp_sz, comp_sz, _unk = struct.unpack_from(">III", raw, pos + 4)
    body = zlib.decompress(raw[pos + 16 : pos + 16 + comp_sz])
    if len(body) != uncomp_sz:
        # Warn via stderr but return what was decompressed
        print(
            f"[warn] decompressed size mismatch: got {len(body)}, header says {uncomp_sz}",
            file=sys.stderr,
        )
    return raw[:pos], body


def parse_dt2_body(body: bytes, encoding: str = "cp932") -> Dict[str, Any]:
    """Parse a decompressed dt2 body into structured rows."""
    max_cols, num_rows = struct.unpack_from("<II", body, 0)
    rows: List[List[Any]] = []
    for r in range(num_rows):
        base = 8 + r * 8
        data_off = struct.unpack_from("<I", body, base)[0]
        col_cnt = body[base + 4]
        meta_off = body[base + 5] | (body[base + 6] << 8) | (body[base + 7] << 16)
        row_vals: List[Any] = []
        for c in range(col_cnt):
            tag = struct.unpack_from("<H", body, meta_off + c * 2)[0]
            dtype = (tag >> 12) & 0xF
            rel = tag & 0xFFF
            pos = data_off + rel
            if dtype == 0:
                end = body.find(b"\x00", pos)
                val: Any = body[pos:end].decode(encoding, "replace")
            elif dtype == 4 or dtype == 8:
                val = round(struct.unpack_from("<f", body, pos)[0], 6)
            elif dtype == 5:
                val = struct.unpack_from("<B", body, pos)[0]
            elif dtype == 6:
                val = struct.unpack_from("<h", body, pos)[0]
            elif dtype == 7:
                val = struct.unpack_from("<i", body, pos)[0]
            else:
                val = {"unknown_type": dtype, "hex": body[pos : pos + 4].hex()}
            row_vals.append(val)
        rows.append(row_vals)
    return {
        "max_cols": max_cols,
        "num_rows": num_rows,
        "rows": rows,
    }


def load_dt2_from_gdat(archive_path: str, target_h1: int) -> bytes:
    with open(archive_path, "rb") as f:
        magic, count = struct.unpack("<4sI", f.read(8))
        if magic != b"GDAT":
            raise ValueError(f"Not a GDAT archive: {archive_path}")
        tbl = f.read(count * 20)
        for i in range(count):
            h1, h2, off, sz = struct.unpack_from("<IIQI", tbl, i * 20)
            if h1 == target_h1 and h2 == DT2_H2:
                f.seek(off)
                return f.read(sz)
    raise FileNotFoundError(f"dt2 entry h1=0x{target_h1:08x} not found in {archive_path}")


def main() -> int:
    parser = argparse.ArgumentParser(description="LEFT ALIVE dt2 table parser")
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_ins = sub.add_parser("inspect", help="Parse a dt2 entry directly from a GDAT archive")
    p_ins.add_argument("archive", help="Path to GxArchivedFileXXX.dat")
    p_ins.add_argument("h1", help="Entry h1 hash in hex (e.g. 0x0b945180)")
    p_ins.add_argument("--encoding", default="cp932", help="String decoding (default: cp932)")
    p_ins.add_argument("--out", help="Optional JSON output file path")

    p_parse = sub.add_parser("parse", help="Parse a standalone extracted .dt2 file")
    p_parse.add_argument("file", help="Path to .dt2 file")
    p_parse.add_argument("--encoding", default="cp932", help="String decoding (default: cp932)")
    p_parse.add_argument("--out", help="Optional JSON output file path")

    args = parser.parse_args()
    if args.cmd == "inspect":
        raw = load_dt2_from_gdat(args.archive, int(args.h1, 16))
    else:
        with open(args.file, "rb") as f:
            raw = f.read()

    _hdr, body = decompress_dt2_blob(raw)
    parsed = parse_dt2_body(body, encoding=args.encoding)
    text = json.dumps(parsed, ensure_ascii=False, indent=2)
    if args.out:
        with open(args.out, "w", encoding="utf-8") as out_f:
            out_f.write(text)
        print(f"Wrote {parsed['num_rows']} rows to {args.out}")
    else:
        print(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
