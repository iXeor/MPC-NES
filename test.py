#!/usr/bin/env python3
"""Host-side unit tests for the pure MPC NES control/MIDI code."""
from __future__ import annotations

import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parent
SDK = ROOT.parent / "mpc-plugin-builder-sdk"


def find_zig() -> Path:
    candidates = []
    if os.environ.get("ZIG"):
        candidates.append(Path(os.environ["ZIG"]))
    found = shutil.which("zig")
    if found:
        candidates.append(Path(found))
    candidates += [
        SDK / ".sdk-tools" / "zigenv" / "Lib" / "site-packages" / "ziglang" / "zig.exe",
        SDK / ".sdk-tools" / "zigenv" / "Lib" / "site-packages" / "ziglang" / "zig",
        SDK / ".sdk-tools" / "zigenv" / "bin" / "zig",
    ]
    for c in candidates:
        if c and c.is_file():
            return c
    sys.exit("Zig not found; set ZIG")


def main() -> int:
    zig = find_zig()
    test_dir = ROOT / "build" / "test"
    test_dir.mkdir(parents=True, exist_ok=True)
    exe = test_dir / ("test_core.exe" if os.name == "nt" else "test_core")
    target = "x86_64-windows-gnu" if os.name == "nt" else "x86_64-linux-musl"
    cmd = [
        str(zig), "cc", "-std=gnu11", "-O2", "-UNDEBUG", "-Wall", "-Wextra", "-Werror",
        "-I" + str(ROOT / "src"), "-target", target, "-o", str(exe),
        str(ROOT / "test" / "test_core.c"),
        str(ROOT / "src" / "mpc_controls.c"),
        str(ROOT / "src" / "mpc_midi.c"),
    ]
    print("+", subprocess.list2cmdline(cmd) if os.name == "nt" else " ".join(cmd))
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if p.returncode != 0:
        print(p.stdout)
        return 1
    p = subprocess.run([str(exe)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    print(p.stdout.rstrip())
    return 0 if p.returncode == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
