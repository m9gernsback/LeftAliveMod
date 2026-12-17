#!/usr/bin/env python3
"""
LuaJIT 2.0.x bytecode compiler wrapper for LEFT ALIVE (OROCHI 4 / LuaJIT 2.0.4).

Produces stripped LuaJIT 2.0 bytecode (\x1bLJ\x01\x02) verified byte-for-byte
identical to official GxArchivedFile004.dat .luac (h2 = 0x62E4DA11) entries.

Usage:
    python tools/luajit_tool.py compile <input.lua> <output.luac>
"""

import argparse
import os
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Optional

LUAC_H2 = 0x62E4DA11
LUA_H2 = 0x7735E52E

REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_LUAJIT_DIRS = [
    REPO_ROOT / "build" / "luajit-2.0" / "src",
    REPO_ROOT / "build" / "luajit-2.0.4" / "src",
]


def find_luajit_exe(explicit_path: Optional[str] = None) -> Path:
    """Locate the compiled LuaJIT 2.0.x executable."""
    candidates = []
    if explicit_path:
        candidates.append(Path(explicit_path))
    env_path = os.environ.get("LEFTALIVE_LUAJIT")
    if env_path:
        candidates.append(Path(env_path))
    for d in DEFAULT_LUAJIT_DIRS:
        candidates.append(d / "luajit.exe")

    for cand in candidates:
        if cand.is_file():
            return cand.resolve()

    searched = ", ".join(str(c) for c in candidates)
    raise FileNotFoundError(
        f"LuaJIT 2.0 compiler (luajit.exe) not found. Searched: {searched}. "
        "Build it via scripts/build_luajit.ps1 or set LEFTALIVE_LUAJIT."
    )


def compile_lua_source(
    source_text: str,
    luajit_exe: Optional[str] = None,
    strip: bool = True,
) -> bytes:
    """Compile Lua source text into LuaJIT 2.0 bytecode bytes (\\x1bLJ\\x01...)."""
    exe = find_luajit_exe(luajit_exe)
    exe_dir = exe.parent

    with tempfile.TemporaryDirectory(prefix="lamod_lj_") as td:
        in_path = os.path.join(td, "chunk.lua")
        out_path = os.path.join(td, "chunk.luac")
        with open(in_path, "wb") as f:
            f.write(source_text.encode("utf-8"))

        cmd = [str(exe), "-b"]
        if not strip:
            cmd.append("-g")
        cmd.extend([in_path, out_path])

        proc = subprocess.run(
            cmd,
            cwd=str(exe_dir),
            capture_output=True,
            text=True,
        )
        if proc.returncode != 0:
            raise RuntimeError(
                f"LuaJIT compilation failed (rc={proc.returncode}):\n"
                f"STDOUT: {proc.stdout}\nSTDERR: {proc.stderr}"
            )
        with open(out_path, "rb") as f:
            bytecode = f.read()

    if not bytecode.startswith(b"\x1bLJ\x01"):
        raise ValueError(
            f"Unexpected LuaJIT bytecode header: {bytecode[:8]!r} (expected \\x1bLJ\\x01)"
        )
    return bytecode


def compile_lua_file(
    in_file: str,
    out_file: str,
    luajit_exe: Optional[str] = None,
    strip: bool = True,
) -> bytes:
    """Compile a .lua file on disk to a .luac bytecode file."""
    with open(in_file, "rb") as f:
        raw = f.read()
    try:
        text = raw.decode("utf-8-sig")
    except UnicodeDecodeError:
        text = raw.decode("cp932")
    bytecode = compile_lua_source(text, luajit_exe=luajit_exe, strip=strip)
    os.makedirs(os.path.dirname(os.path.abspath(out_file)), exist_ok=True)
    with open(out_file, "wb") as f:
        f.write(bytecode)
    return bytecode


def main() -> int:
    parser = argparse.ArgumentParser(description="LEFT ALIVE LuaJIT 2.0 bytecode compiler")
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_comp = sub.add_parser("compile", help="Compile a .lua file to LuaJIT 2.0 .luac bytecode")
    p_comp.add_argument("input", help="Input .lua file")
    p_comp.add_argument("output", help="Output .luac file")
    p_comp.add_argument("--luajit", help="Explicit path to luajit.exe")
    p_comp.add_argument("--keep-debug", action="store_true", help="Keep debug info (do not strip)")

    args = parser.parse_args()
    if args.cmd == "compile":
        bc = compile_lua_file(
            args.input,
            args.output,
            luajit_exe=args.luajit,
            strip=not args.keep_debug,
        )
        print(f"Compiled {args.input} -> {args.output} ({len(bc)} bytes)")
        return 0
    return 1


if __name__ == "__main__":
    sys.exit(main())
