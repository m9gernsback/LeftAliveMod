#!/usr/bin/env python3
"""
Orochi dt2 (BILZ/ZLIB) binary table codec for LEFT ALIVE.

Supported cell dtypes (high 4 bits of 16-bit tag; low 12 bits = row-relative byte offset):
    0: UTF-8 null-terminated string, padded to 4-byte multiple
    1: int64  (8 bytes, little-endian)
    2: int32  (4 bytes, little-endian)
    3: uint32 hex/color literal (4 bytes, little-endian)
    4: float32 (4 bytes, little-endian)
    5: uint8  (1 byte, 0..255)
    6: int16  (2 bytes, little-endian, -32768..32767)
    7: empty cell (0 bytes, rel_off = 0)
    8: empty cell (0 bytes, rel_off = 0)

Usage:
    python tools/dt2_tool.py inspect <GxArchivedFileXXX.dat> <hex_h1> [--typed] [--out file.json]
    python tools/dt2_tool.py decode  <input.dt2> <output.json> [--typed]
    python tools/dt2_tool.py encode  <input.json> <output.dt2> [--uncompressed]
"""

import argparse
import json
import struct
import sys
import zlib
from typing import Any, Dict, List, Optional, Tuple

DT2_H2 = 0xC9460C63

# Verified canonical 128-byte header shared by all 1,581 dt2 files in 003/004.dat
DEFAULT_DT2_HEADER = (
    b"dt2\x00"
    + struct.pack("<III", 2, 4, 3)
    + b"\x00" * 24
    + struct.pack("<I", 1)
    + b"\x00" * 84
)
assert len(DEFAULT_DT2_HEADER) == 128


def decompress_dt2_blob(raw: bytes) -> Tuple[bytes, bytes, int]:
    """Split a raw dt2 file into (header_before_BILZ, decompressed_body, bilz_flag)."""
    pos = raw.find(b"BILZ")
    if pos == -1:
        raise ValueError("BILZ signature not found in dt2 blob")
    uncomp_sz, comp_sz, flag = struct.unpack_from(">III", raw, pos + 4)
    payload = raw[pos + 16 : pos + 16 + comp_sz]
    if flag == 0:
        body = raw[pos + 16 : pos + 16 + uncomp_sz]
    else:
        body = zlib.decompress(payload)
    if len(body) != uncomp_sz:
        raise ValueError(
            f"Decompressed size mismatch: got {len(body)}, header says {uncomp_sz}"
        )
    return raw[:pos], body, flag


def compress_dt2_blob(
    body: bytes,
    header: bytes = DEFAULT_DT2_HEADER,
    flag: int = 7,
    level: int = 6,
) -> bytes:
    """Wrap a serialized dt2 body with the 128-byte header and BILZ container."""
    if len(header) != 128:
        raise ValueError(f"dt2 header must be 128 bytes, got {len(header)}")
    if flag == 0:
        payload = body
    else:
        payload = zlib.compress(body, level)
    bilz = b"BILZ" + struct.pack(">III", len(body), len(payload), flag)
    return header + bilz + payload


def decode_dt2_body(
    body: bytes,
    encoding: str = "utf-8",
    typed: bool = False,
) -> Dict[str, Any]:
    """Decode a decompressed dt2 body into a JSON-serializable dictionary."""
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
                if end == -1:
                    raise ValueError(f"Unterminated string at row {r} col {c}")
                val: Any = body[pos:end].decode(encoding, "replace")
            elif dtype == 1:
                val = struct.unpack_from("<q", body, pos)[0]
            elif dtype == 2:
                val = struct.unpack_from("<i", body, pos)[0]
            elif dtype == 3:
                u32 = struct.unpack_from("<I", body, pos)[0]
                val = f"0x{u32:08x}" if typed else {"hex32": f"0x{u32:08x}"}
            elif dtype == 4:
                val = struct.unpack_from("<f", body, pos)[0]
            elif dtype == 5:
                val = struct.unpack_from("<B", body, pos)[0]
            elif dtype == 6:
                val = struct.unpack_from("<h", body, pos)[0]
            elif dtype in (7, 8):
                val = None
            else:
                raise ValueError(f"Unsupported dt2 dtype {dtype} at row {r} col {c}")

            if typed:
                row_vals.append({"t": dtype, "v": val})
            else:
                row_vals.append(val)
        rows.append(row_vals)

    return {
        "typed": typed,
        "max_cols": max_cols,
        "num_rows": num_rows,
        "rows": rows,
    }


def _infer_cell(cell: Any, typed: bool) -> Tuple[int, Any]:
    if typed:
        if not isinstance(cell, dict) or "t" not in cell:
            raise ValueError(f"Expected typed cell dict {{'t', 'v'}}, got {cell!r}")
        return int(cell["t"]), cell.get("v")

    if cell is None:
        return 8, None
    if isinstance(cell, dict) and "hex32" in cell:
        return 3, cell["hex32"]
    if isinstance(cell, dict) and "t" in cell:
        return int(cell["t"]), cell.get("v")
    if isinstance(cell, bool):
        return 5, int(cell)
    if isinstance(cell, str):
        return 0, cell
    if isinstance(cell, float):
        return 4, cell
    if isinstance(cell, int):
        if 0 <= cell <= 255:
            return 5, cell
        if -32768 <= cell <= 32767:
            return 6, cell
        if -2147483648 <= cell <= 2147483647:
            return 2, cell
        return 1, cell
    raise ValueError(f"Cannot encode cell value: {cell!r}")


def encode_dt2_body(data: Dict[str, Any], encoding: str = "utf-8") -> bytes:
    """Serialize a decoded dt2 dictionary back into a binary dt2 body."""
    rows: List[List[Any]] = data["rows"]
    typed = bool(data.get("typed", False))
    num_rows = len(rows)
    inferred_max_cols = max((len(r) for r in rows), default=0)
    max_cols = int(data.get("max_cols", inferred_max_cols))
    if max_cols < inferred_max_cols:
        max_cols = inferred_max_cols

    # Layout:
    #   [0 .. 8)                        : max_cols (u32), num_rows (u32)
    #   [8 .. 8 + num_rows * 8)         : RowDesc[num_rows]
    #   [meta_start .. data_start)      : concatenated uint16 meta tags for all rows
    #   [data_start .. end)             : concatenated row data buffers
    meta_start = 8 + num_rows * 8
    total_cells = sum(len(r) for r in rows)
    data_start = meta_start + total_cells * 2

    row_descs = bytearray()
    meta_buf = bytearray()
    data_buf = bytearray()

    for r_idx, row in enumerate(rows):
        col_cnt = len(row)
        if col_cnt > 255:
            raise ValueError(f"Row {r_idx} has {col_cnt} columns (max 255)")
        cur_meta_off = meta_start + len(meta_buf)
        if cur_meta_off >= (1 << 24):
            raise ValueError(f"meta_off overflow (24-bit max): {cur_meta_off}")
        cur_data_off = data_start + len(data_buf)

        row_payload = bytearray()
        for c_idx, cell in enumerate(row):
            dtype, val = _infer_cell(cell, typed)
            if dtype in (7, 8):
                rel = 0
            else:
                rel = len(row_payload)
                if rel > 0xFFF:
                    raise ValueError(
                        f"Row {r_idx} col {c_idx} relative offset {rel} exceeds 12-bit max (4095)"
                    )
                if dtype == 0:
                    raw_s = str(val).encode(encoding) + b"\x00"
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
                    raise ValueError(f"Unsupported dtype {dtype} at row {r_idx} col {c_idx}")

            tag = ((dtype & 0xF) << 12) | (rel & 0xFFF)
            meta_buf.extend(struct.pack("<H", tag))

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
        data_buf.extend(row_payload)

    return struct.pack("<II", max_cols, num_rows) + bytes(row_descs) + bytes(meta_buf) + bytes(data_buf)


def decode_dt2_blob(
    raw: bytes,
    encoding: str = "utf-8",
    typed: bool = False,
) -> Dict[str, Any]:
    """Decode a full .dt2 file blob (including 128-byte header & BILZ wrapper)."""
    hdr, body, flag = decompress_dt2_blob(raw)
    result = decode_dt2_body(body, encoding=encoding, typed=typed)
    result["bilz_flag"] = flag
    if hdr != DEFAULT_DT2_HEADER:
        result["header_hex"] = hdr.hex()
    return result


def encode_dt2_blob(
    data: Dict[str, Any],
    encoding: str = "utf-8",
    force_flag: Optional[int] = None,
) -> bytes:
    """Encode a decoded dictionary back into a full .dt2 binary blob."""
    hdr = bytes.fromhex(data["header_hex"]) if "header_hex" in data else DEFAULT_DT2_HEADER
    flag = force_flag if force_flag is not None else int(data.get("bilz_flag", 7))
    body = encode_dt2_body(data, encoding=encoding)
    return compress_dt2_blob(body, header=hdr, flag=flag)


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
    raise FileNotFoundError(
        f"dt2 entry h1=0x{target_h1:08x} not found in {archive_path}"
    )


def main() -> int:
    parser = argparse.ArgumentParser(description="LEFT ALIVE dt2 binary table codec")
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_ins = sub.add_parser("inspect", help="Decode a dt2 entry directly from a GDAT archive")
    p_ins.add_argument("archive", help="Path to GxArchivedFileXXX.dat")
    p_ins.add_argument("h1", help="Entry h1 hash in hex (e.g. 0x0b945180)")
    p_ins.add_argument("--encoding", default="utf-8", help="String encoding (default: utf-8)")
    p_ins.add_argument("--typed", action="store_true", help="Preserve exact dt2 cell type tags")
    p_ins.add_argument("--out", help="Optional JSON output file path")

    p_dec = sub.add_parser("decode", help="Decode a standalone .dt2 file to JSON")
    p_dec.add_argument("input", help="Path to .dt2 file")
    p_dec.add_argument("output", help="Path to output .json file")
    p_dec.add_argument("--encoding", default="utf-8", help="String encoding (default: utf-8)")
    p_dec.add_argument("--typed", action="store_true", help="Preserve exact dt2 cell type tags")

    p_enc = sub.add_parser("encode", help="Encode a JSON table back into a .dt2 binary")
    p_enc.add_argument("input", help="Path to input .json file")
    p_enc.add_argument("output", help="Path to output .dt2 file")
    p_enc.add_argument("--encoding", default="utf-8", help="String encoding (default: utf-8)")
    p_enc.add_argument("--uncompressed", action="store_true", help="Write raw BILZ flag=0 (uncompressed)")

    args = parser.parse_args()

    if args.cmd == "inspect":
        raw = load_dt2_from_gdat(args.archive, int(args.h1, 16))
        parsed = decode_dt2_blob(raw, encoding=args.encoding, typed=args.typed)
        text = json.dumps(parsed, ensure_ascii=False, indent=2)
        if args.out:
            with open(args.out, "w", encoding="utf-8") as out_f:
                out_f.write(text)
            print(f"Wrote {parsed['num_rows']} rows to {args.out}")
        else:
            print(text)
        return 0

    if args.cmd == "decode":
        with open(args.input, "rb") as f:
            raw = f.read()
        parsed = decode_dt2_blob(raw, encoding=args.encoding, typed=args.typed)
        with open(args.output, "w", encoding="utf-8") as out_f:
            json.dump(parsed, out_f, ensure_ascii=False, indent=2)
        print(f"Decoded {parsed['num_rows']} rows -> {args.output}")
        return 0

    if args.cmd == "encode":
        with open(args.input, "r", encoding="utf-8") as f:
            data = json.load(f)
        blob = encode_dt2_blob(
            data,
            encoding=args.encoding,
            force_flag=0 if args.uncompressed else None,
        )
        with open(args.output, "wb") as out_f:
            out_f.write(blob)
        print(f"Encoded {len(data['rows'])} rows ({len(blob)} bytes) -> {args.output}")
        return 0

    return 1


if __name__ == "__main__":
    sys.exit(main())
