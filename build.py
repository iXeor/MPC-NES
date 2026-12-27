#!/usr/bin/env python3
"""Build and stage MPC NES for Akai MPC One Gen 1 (ARM32) / Gen 2 (ARM64)."""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import zipfile

ROOT = Path(__file__).resolve().parent
SDK = ROOT.parents[0] / "mpc-plugin-builder-sdk"
BUILD = ROOT / "build"
DIST = ROOT / "dist"
SRC = ROOT / "src"
QUICKNES = ROOT / "vendor" / "quicknes"
UNIFONT_BIN = ROOT / "vendor" / "unifont" / "unifont_bmp.bin"
UNIFONT_C = BUILD / "unifont_bmp.c"
LAUNCHER_SRC = ROOT / "launcher"
VERSION = "1.0.1"

PLATFORM_SOURCES = [
    "main.c", "mpc_audio.c", "mpc_controls.c", "mpc_input.c",
    "mpc_midi.c", "mpc_ui.c", "mpc_video.c", "nes_render.c",
]
QUICKNES_SOURCES = [
    "Blip_Buffer.c", "Effects_Buffer.c", "Multi_Buffer.c", "Nes_Apu.c",
    "Nes_Buffer.c", "Nes_Cart.c", "Nes_Core.c", "Nes_Cpu.c", "Nes_Cpu_Vt.c",
    "Nes_Emu.c", "Nes_Fds_Apu.c", "Nes_Fme7_Apu.c", "Nes_Mapper.c",
    "Nes_Mmc5_Apu.c", "Nes_Namco_Apu.c", "Nes_Ppu.c", "Nes_Ppu_Rendering.c",
    "Nes_State.c", "Nes_Vrc6_Apu.c", "Nes_Vrc7.c", "Nes_Vs.c", "Nes_Vt.c",
    "Nes_Vt369.c", "emu2413.c", "nes_ntsc.c", "nes_util.c",
]
TARGETS = {
    "arm32": {
        "target": "arm-linux-musleabihf", "cpu": "cortex_a17",
        "binary": "mpc-nes-arm32", "label": "MPC One Gen 1 / ARM32",
    },
    "arm64": {
        "target": "aarch64-linux-musl", "cpu": "cortex_a55",
        "binary": "mpc-nes-arm64", "label": "MPC One Gen 2 / ARM64 (ACVA3)",
    },
}


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def find_zig(explicit: str | None) -> Path:
    candidates = []
    if explicit:
        candidates.append(Path(explicit))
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
    sys.exit("Zig not found; use --zig PATH or set ZIG.")


def run(cmd: list[str], env: dict[str, str] | None = None, verbose: bool = False) -> None:
    printable = subprocess.list2cmdline(cmd) if os.name == "nt" else " ".join(cmd)
    if verbose:
        print("+", printable)
    p = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if p.returncode != 0:
        print(p.stdout)
        sys.exit(f"command failed ({p.returncode}): {printable}")
    if verbose and p.stdout.strip():
        print(p.stdout.rstrip())
    elif p.stdout.strip():
        print(p.stdout.rstrip())


def ensure_unifont_c() -> None:
    """Generate a C array from the dense BMP Unifont table when needed."""
    BUILD.mkdir(parents=True, exist_ok=True)
    if not UNIFONT_BIN.is_file():
        sys.exit(f"missing Unifont data: {UNIFONT_BIN}")
    data = UNIFONT_BIN.read_bytes()
    if len(data) != 0x10000 * 32:
        sys.exit("unifont_bmp.bin must be 65536 * 32 bytes")
    digest = hashlib.sha256(data).hexdigest()
    marker = BUILD / "unifont_bmp.sha256"
    if UNIFONT_C.is_file() and marker.is_file() and marker.read_text().strip() == digest:
        return
    lines = ["#include <stdint.h>", "const uint16_t mpc_unifont_bmp[65536][16] = {"]
    for cp in range(0x10000):
        base = cp * 32
        rows = [int.from_bytes(data[base + row * 2:base + row * 2 + 2], "big")
                for row in range(16)]
        lines.append("{" + ",".join("0x%04X" % v for v in rows) + "},")
    lines.append("};")
    UNIFONT_C.write_text("\n".join(lines) + "\n", encoding="ascii")
    marker.write_text(digest + "\n", encoding="ascii")
    print(f"[unifont] generated unifont_bmp.c from {len(data):,} BMP bytes")


def compile_target(zig: Path, name: str, debug: bool, verbose: bool) -> Path:
    t = TARGETS[name]
    obj_dir = BUILD / "obj" / name
    obj_dir.mkdir(parents=True, exist_ok=True)
    cache_root = ROOT / ".cache"
    env = os.environ.copy()
    env["ZIG_GLOBAL_CACHE_DIR"] = str(cache_root / "zig-global")
    env["ZIG_LOCAL_CACHE_DIR"] = str(cache_root / "zig-local")
    (cache_root / "zig-global").mkdir(parents=True, exist_ok=True)
    (cache_root / "zig-local").mkdir(parents=True, exist_ok=True)
    out = BUILD / "bin" / t["binary"]
    out.parent.mkdir(parents=True, exist_ok=True)
    base = [
        str(zig), "cc", "-target", t["target"], "-mcpu=" + t["cpu"], "-static",
        "-O0" if debug else "-O2", "-DNDEBUG", "-D_DEFAULT_SOURCE",
        "-I" + str(SRC), "-I" + str(QUICKNES / "nes_emu"),
        "-I" + str(QUICKNES / "include"),
    ]
    if debug:
        base += ["-g"]
    print(f"[{name}] compiling {len(PLATFORM_SOURCES)} platform/frontend + {len(QUICKNES_SOURCES)} QuickNES files")
    objs: list[Path] = []
    for src in PLATFORM_SOURCES:
        obj = obj_dir / (Path(src).stem + ".o")
        objs.append(obj)
        cmd = base + [
            "-std=gnu11", "-Wall", "-Wextra", "-Wno-unused-parameter",
            "-Wno-sign-compare", "-Wno-pointer-sign", "-c",
            str(SRC / src), "-o", str(obj),
        ]
        run(cmd, env=env, verbose=verbose)
    for src in QUICKNES_SOURCES:
        obj = obj_dir / ("quicknes_" + Path(src).stem + ".o")
        objs.append(obj)
        cmd = base + ["-std=gnu11", "-w", "-c", str(QUICKNES / "nes_emu" / src), "-o", str(obj)]
        run(cmd, env=env, verbose=verbose)
    obj = obj_dir / "unifont_bmp.o"
    objs.append(obj)
    cmd = base + ["-std=gnu11", "-w", "-c", str(UNIFONT_C), "-o", str(obj)]
    run(cmd, env=env, verbose=verbose)
    link = base + ["-o", str(out)] + [str(p) for p in objs] + ["-pthread", "-lm"]
    if not debug:
        link += ["-s"]
    run(link, env=env, verbose=verbose)
    if not out.is_file() or out.stat().st_size < 100_000:
        sys.exit(f"compiler did not produce a plausible executable: {out}")
    print(f"[{name}] OK: {out.stat().st_size:,} bytes, sha256 {sha256(out)[:16]}...")
    return out


def stage(zig: Path, targets: list[str]) -> tuple[Path, Path]:
    ldir = DIST / "Launchers" / "NES"
    if DIST.exists():
        shutil.rmtree(DIST)
    (ldir / "bin").mkdir(parents=True)
    (ldir / "data").mkdir(parents=True)
    (ldir / "roms").mkdir(parents=True)
    for name in ["launcher.json", "launch.sh", "button.png", "README.txt",
                 "MPC-PORT-LICENSE.txt"]:
        shutil.copyfile(LAUNCHER_SRC / name, ldir / name)
    if (LAUNCHER_SRC / "data" / "controls.cfg").is_file():
        shutil.copyfile(LAUNCHER_SRC / "data" / "controls.cfg", ldir / "data" / "controls.cfg")
    for p in sorted((LAUNCHER_SRC / "roms").glob("*")):
        if p.is_file():
            shutil.copyfile(p, ldir / "roms" / p.name)
    shutil.copyfile(QUICKNES / "LICENSE", ldir / "QUICKNES-LICENSE.txt")
    shutil.copyfile(ROOT / "vendor" / "unifont" / "LICENSE.txt", ldir / "UNIFONT-LICENSE.txt")
    os.chmod(ldir / "launch.sh", 0o755)
    records = []
    for name in targets:
        src = BUILD / "bin" / TARGETS[name]["binary"]
        dst = ldir / "bin" / TARGETS[name]["binary"]
        shutil.copyfile(src, dst)
        os.chmod(dst, 0o755)
        records.append({
            "id": name,
            "binary": "bin/" + TARGETS[name]["binary"],
            "size": dst.stat().st_size,
            "sha256": sha256(dst),
            "elf_target": TARGETS[name]["target"],
        })
    demo = ldir / "roms" / "nes-starter-kit.nes"
    extra_roms = []
    for extra_name, extra_license in [("falling.nes", "MIT (Falling by tragicmuffin)")]:
        extra_path = ldir / "roms" / extra_name
        if extra_path.is_file():
            extra_roms.append({
                "file": "roms/" + extra_name,
                "size": extra_path.stat().st_size,
                "sha256": sha256(extra_path),
                "license": extra_license,
            })
    info = {
        "name": "MPC NES",
        "version": VERSION,
        "target": "Akai MPC One Gen 2 (ACVA3, ARM64) / MPC One Gen 1 (ARM32), MPC OS 3.11+",
        "frontend": "MPC NES custom frontend (GPL-2.0-or-later)",
        "core": "QuickNES nes_emu (LGPL-2.1-or-later modules)",
        "zig": zig.name,
        "unifont": {
            "version": "18.0.02",
            "coverage": "BMP U+0000..U+FFFF (16x16 / 8x16 glyphs)",
            "sha256": sha256(UNIFONT_BIN),
            "license": "SIL OFL 1.1 + GPL-2.0-or-later with font embedding exception",
        },
        "binaries": records,
        "demo_rom": {
            "file": "roms/nes-starter-kit.nes",
            "size": demo.stat().st_size if demo.is_file() else 0,
            "sha256": sha256(demo) if demo.is_file() else "",
            "license": "MIT (NES Starter Kit by igwgames)",
        },
        "extra_roms": extra_roms,
    }
    (ROOT / "build-info.json").write_text(json.dumps(info, indent=2) + "\n", encoding="utf-8")
    (ldir / "BUILD-INFO.json").write_text(json.dumps(info, indent=2) + "\n", encoding="utf-8")
    zpath = DIST / "MPC-NES-MPC-One.zip"
    with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for p in sorted(ldir.rglob("*")):
            if p.is_file():
                z.write(p, Path("Launchers") / "NES" / p.relative_to(ldir))
    print(f"staged: {ldir}")
    print(f"archive: {zpath} ({zpath.stat().st_size:,} bytes)")
    return ldir, zpath


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--zig", help="path to zig (or set ZIG)")
    ap.add_argument("--target", choices=["arm32", "arm64", "all"], default="all")
    ap.add_argument("--debug", action="store_true")
    ap.add_argument("--no-stage", action="store_true")
    ap.add_argument("--verbose", action="store_true")
    args = ap.parse_args()
    zig = find_zig(args.zig)
    targets = ["arm32", "arm64"] if args.target == "all" else [args.target]
    print(f"zig: {zig}")
    ensure_unifont_c()
    for name in targets:
        compile_target(zig, name, args.debug, args.verbose)
    if not args.no_stage:
        stage(zig, targets)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
