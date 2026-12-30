#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""The decoders of a listening job on signals the radio's own encoders make: ear_test.c in the host GUI's code, a process
a case. ear_test.py BUILD [CASE ...]: BUILD is the host build's folder (tools/ft8_focus has the same way in)."""
import json
import os
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import shlex
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

CASES = {   # what it has to hear
    "ft8": "JA1ABC", "ft4": "JA1ABC", "ft2": "JA1ABC", "js8": "EA5XYZ", "wspr": "DL1ABC", "cw": "DL1ABC",
    "morse": "M7TKE", "rtty": "EA5XYZ", "psk31": "EA5XYZ", "psk63": "EA5XYZ", "olivia": "EA5XYZ",
    "contestia": "EA5XYZ", "jtty": "EA5XYZ", "hell": '"columns":"', "navtex": "GALE WARNING HUMBER", "ale": "DL1ABC",
    "sstv": ".png", "wefax": ".png", "signal": '"strongest_hz":2000', "record-signal": ".wav"}

build = Path(sys.argv[1]).resolve()
tests = Path(__file__).resolve().parent
src = tests.parents[1] / "src"
cache = dict(line.split("=", 1) for line in (build / "CMakeCache.txt").read_text().splitlines()
             if "=" in line and not line.startswith(("//", "#")))
if cache["HOST_BUILD:BOOL"] != "ON" or Path(cache["CMAKE_HOME_DIRECTORY:INTERNAL"]) != src.parent:
    sys.exit("BUILD must be this checkout's HOST_BUILD=ON Ninja build")
deps = Path(cache["HOST_DEPS:PATH"]).resolve() / "lib"
data = Path(cache["HOST_DATA_DIR:PATH"]).resolve()
rules = {entry["output"]: entry for entry in json.loads(
    subprocess.check_output(["ninja", "-t", "compdb", "-x"], cwd=build))}


def picture(path, w=320, h=240):
    """Coloured bars, a PNG"""
    line = b"\0" + b"".join(bytes(((x * 8 // w & 4) * 60, (x * 8 // w & 2) * 120, (x * 8 // w & 1) * 240))
                            for x in range(w))
    chunks = ((b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)), (b"IDAT", zlib.compress(line * h)), (b"IEND", b""))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + b"".join(
        struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d)) for t, d in chunks))


def link(work):
    args = shlex.split(rules["src/CMakeFiles/x6100_gui.dir/mcp_ear_modes.c.o"]["command"])
    for flag, value in (("-o", work / "ear.o"), ("-MT", work / "ear.o"), ("-MF", work / "ear.d"),
                        ("-c", tests / "ear_test.c")):
        if flag in args:
            args[args.index(flag) + 1] = str(value)
    subprocess.run([*args, f"-I{src}", "-UNDEBUG", "-Wno-unused-parameter"], cwd=build, check=True)
    args = shlex.split(rules["src/x6100_gui"]["command"].removeprefix(": && ").removesuffix(" && :"))
    args = [arg for arg in args if not arg.startswith("-Wl,--dependency-file=")]
    args[args.index("-o") + 1] = str(work / "ear_test")
    args.insert(args.index("-o"), str(work / "ear.o"))
    wraps = "main tx_player_stream tx_player_base_gain_offset ear_row ear_text clock_gettime time"
    subprocess.run([*args, *(f"-Wl,--wrap={name}" for name in wraps.split())], cwd=build, check=True)


def run(work, name):
    mine = work / name
    mine.mkdir()
    shutil.copyfile(build / "params.db", mine / "params.db")
    (mine / "rec").mkdir()
    picture(mine / "bars.png")
    try:
        r = subprocess.run([
            "bwrap", "--unshare-all", "--die-with-parent", "--clearenv", "--setenv", "LC_ALL", "C",
            "--ro-bind", "/usr", "/usr", "--ro-bind", "/lib", "/lib", "--ro-bind-try", "/lib64", "/lib64",
            "--proc", "/proc", "--dev", "/dev", "--tmpfs", "/tmp", "--ro-bind", str(deps), str(deps),
            "--ro-bind", str(build / "share"), str(build / "share"), "--bind", str(mine), str(data),
            "--ro-bind", str(work / "ear_test"), "/test", "--chdir", str(data), "/test", name, CASES[name],
            str(data / "bars.png")], timeout=100, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        return name, r.returncode, r.stdout.decode(errors="replace")
    except subprocess.TimeoutExpired as e:
        return name, "too long", (e.stdout or b"").decode(errors="replace")


with tempfile.TemporaryDirectory(dir=build, prefix="mcp-ear-") as tmp:
    link(Path(tmp))
    names = sys.argv[2:] or list(CASES)
    with ThreadPoolExecutor(2 * os.cpu_count()) as pool:
        done = list(pool.map(lambda name: run(Path(tmp), name), names))
    for name, code, out in done:
        print(f"{'FAIL' if code else 'ok':5}{name}" + (f" ({code}): {out[-1500:]}" if code or "-v" in os.environ.get("V", "")
                                                     else ""))
    sys.exit(any(code for _, code, _ in done))
