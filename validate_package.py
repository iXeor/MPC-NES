#!/usr/bin/env python3
"""Validate the MPC NES Launcher tree, ELFs, demo ROM and release ZIP."""
from __future__ import annotations

import hashlib
import json
from pathlib import Path, PurePosixPath
import struct
import sys
import zipfile

ROOT = Path(__file__).resolve().parent
DIST = ROOT / "dist"
LAUNCHER_ROOT = DIST / "Launchers" / "NES"
ZIP = DIST / "MPC-NES-MPC-One.zip"
EXPECTED_DEMO_SHA = "ae51e57252258f3e331b98255007d4796a4fe83bc28700325eda0a402c7ec98d"


def require(ok: bool, message: str) -> None:
    if not ok:
        raise AssertionError(message)
    print("  ok:", message)


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def validate_dir() -> None:
    require(LAUNCHER_ROOT.is_dir(), "Launcher directory exists")
    for rel in ["launcher.json", "launch.sh", "button.png", "README.txt", "QUICKNES-LICENSE.txt",
                "UNIFONT-LICENSE.txt",
                "bin/mpc-nes-arm32", "bin/mpc-nes-arm64", "data/controls.cfg",
                "roms/nes-starter-kit.nes", "roms/NES-STARTER-KIT-LICENSE.txt",
                "roms/falling.nes", "roms/FALLING-LICENSE.txt"]:
        require((LAUNCHER_ROOT / rel).is_file(), "present: " + rel)
    require(not any(p.is_symlink() for p in LAUNCHER_ROOT.rglob("*")), "no symlinks in Launcher tree")

    manifest = json.loads((LAUNCHER_ROOT / "launcher.json").read_text(encoding="utf-8"))
    require(manifest == {"name": "NES", "file": "launch.sh"}, "strict launcher.json")
    script = (LAUNCHER_ROOT / "launch.sh").read_bytes()
    require(b"\r" not in script and b"\0" not in script, "launch.sh is LF-only, NUL-free")
    text = script.decode("utf-8")
    require(text.startswith("#!/bin/sh\n"), "POSIX shell shebang")
    require("systemctl stop acvs" in text and "systemctl start acvs" in text, "stops/restores acvs")
    require("AZ0X_SCRIPT_SRCDIR" in text and "chmod 755" in text, "finds files and stages in RAM")
    require("set -e" not in text and "local " not in text and "[[" not in text, "POSIX cleanup-friendly shell")
    require("MPC_NES_ROM_DIR" in text and "MPC_NES_SAVE_DIR" in text, "passes ROM/save directories")

    png = (LAUNCHER_ROOT / "button.png").read_bytes()
    require(png[:8] == b"\x89PNG\r\n\x1a\n" and png[12:16] == b"IHDR", "tile is a PNG")
    w, h = struct.unpack(">II", png[16:24])
    require((w, h) == (70, 70) and png[25] in (2, 6), "tile is exactly 70x70 RGB/RGBA")

    info = json.loads((ROOT / "build-info.json").read_text(encoding="utf-8"))
    require(info["name"] == "MPC NES" and info["version"] == "1.0.1", "build-info name/version")
    specs = [("arm32", "mpc-nes-arm32", 1, 40, "EM_ARM"), ("arm64", "mpc-nes-arm64", 2, 183, "EM_AARCH64")]
    for target_id, filename, elf_class, machine, label in specs:
        b = (LAUNCHER_ROOT / "bin" / filename).read_bytes()
        require(b[:4] == b"\x7fELF" and b[4] == elf_class and b[5] == 1, f"{target_id}: little-endian ELF{32 if elf_class == 1 else 64}")
        if elf_class == 1:
            vals = struct.unpack_from("<HHIIIIIHHH", b, 16)
        else:
            vals = struct.unpack_from("<HHIQQQIHHH", b, 16)
        e_type, e_machine, _ver, _entry, e_phoff, _shoff, e_flags, _ehsize, phentsize, phnum = vals
        require(e_type in (2, 3) and e_machine == machine, f"{target_id}: {label} executable")
        if elf_class == 1:
            require((e_flags & 0xFF000000) == 0x05000000 and (e_flags & 0x400) != 0, "ARM EABI5 hard-float flags")
        interp = any(struct.unpack_from("<I", b, e_phoff + i * phentsize)[0] == 3 for i in range(phnum))
        require(not interp, f"{target_id}: static (no PT_INTERP)")
        require(len(b) > 300_000, f"{target_id}: plausible game size")
        rec = [x for x in info["binaries"] if x["id"] == target_id][0]
        require(rec["sha256"] == sha256(LAUNCHER_ROOT / "bin" / filename), f"{target_id}: build-info hash match")

    demo = LAUNCHER_ROOT / "roms" / "nes-starter-kit.nes"
    require(demo.read_bytes()[:4] == b"NES\x1a", "demo ROM has iNES magic")
    require(sha256(demo) == EXPECTED_DEMO_SHA, "demo ROM is the MIT-licensed NES Starter Kit build")
    require(info["demo_rom"]["sha256"] == EXPECTED_DEMO_SHA, "build-info demo hash")
    falling = LAUNCHER_ROOT / "roms" / "falling.nes"
    require(falling.read_bytes()[:4] == b"NES\x1a", "second demo ROM has iNES magic")
    require(sha256(falling) == "f597c76ef431eb1c2d79ffa6e1827f1d46006404398bfa0484d9d8f72c67e943",
            "Falling (MIT) ROM hash")
    controls = (LAUNCHER_ROOT / "data" / "controls.cfg").read_text(encoding="utf-8")
    pads = [line for line in controls.splitlines() if line.strip().lower().startswith("pad")]
    require(len(pads) == 16, "controls.cfg defines all 16 pads")
    require("pad10 = up" in controls and "pad4  = a" in controls and "pad3  = b" in controls, "default controls present")
    require("QUICKNES-LICENSE.txt" in [p.name for p in LAUNCHER_ROOT.iterdir()], "QuickNES license is packaged")


def validate_zip() -> None:
    require(ZIP.is_file(), "ZIP exists")
    with zipfile.ZipFile(ZIP) as z:
        require(z.testzip() is None, "ZIP CRCs pass")
        names = z.namelist()
        require(len(names) > 10, "ZIP contains the full package")
        require(all(n == "Launchers/NES/" or n.startswith("Launchers/NES/") for n in names), "ZIP root is Launchers/NES")
        require(all(".." not in PurePosixPath(n).parts for n in names), "ZIP paths stay in package")
        for rel in ["launcher.json", "launch.sh", "button.png", "bin/mpc-nes-arm32",
                    "bin/mpc-nes-arm64", "roms/nes-starter-kit.nes", "roms/falling.nes",
                    "data/controls.cfg"]:
            require(z.read("Launchers/NES/" + rel) == (LAUNCHER_ROOT / rel).read_bytes(), "ZIP entry matches staged: " + rel)


def main() -> int:
    try:
        validate_dir()
        validate_zip()
    except (AssertionError, OSError, ValueError, KeyError, IndexError, struct.error) as e:
        print("VALIDATION FAILED:", e, file=sys.stderr)
        return 1
    print("PACKAGE_OK: MPC NES Launcher, ARM32/ARM64 ELFs, demo ROM and ZIP are valid")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
