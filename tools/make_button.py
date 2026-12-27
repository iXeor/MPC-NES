#!/usr/bin/env python3
"""Generate the 70x70 RGBA Launcher tile: a small NES controller."""
from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "launcher" / "button.png"


def main() -> None:
    s = 5
    img = Image.new("RGBA", (70, 70), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((1, 1, 68, 68), radius=9, fill=(8, 22, 43, 255),
                        outline=(79, 209, 255, 255), width=2)
    # controller body and shoulder buttons
    d.rounded_rectangle((7, 24, 62, 53), radius=6, fill=(232, 236, 243, 255),
                        outline=(36, 44, 60, 255), width=1)
    d.rectangle((12, 21, 27, 26), fill=(180, 188, 204, 255))
    d.rectangle((42, 21, 57, 26), fill=(180, 188, 204, 255))
    # D-pad
    d.rectangle((20, 30, 26, 46), fill=(34, 42, 61, 255))
    d.rectangle((14, 35, 32, 41), fill=(34, 42, 61, 255))
    d.rectangle((22, 33, 24, 43), fill=(100, 120, 158, 255))
    d.rectangle((17, 37, 29, 39), fill=(100, 120, 158, 255))
    # A/B buttons
    d.ellipse((42, 32, 51, 41), fill=(214, 43, 53, 255))
    d.ellipse((50, 36, 59, 45), fill=(214, 43, 53, 255))
    d.rectangle((43, 33, 45, 35), fill=(255, 150, 150, 255))
    # Select / Start
    d.rounded_rectangle((31, 44, 39, 47), radius=1, fill=(70, 84, 110, 255))
    d.rounded_rectangle((41, 44, 49, 47), radius=1, fill=(70, 84, 110, 255))
    # decorative 8-bit-like edge pixels
    for x, y in ((6, 55), (10, 59), (14, 62), (18, 60), (56, 58), (60, 54)):
        d.rectangle((x, y, x + s // 2, y + s // 2), fill=(79, 209, 255, 255))
    OUT.parent.mkdir(parents=True, exist_ok=True)
    img.save(OUT, "PNG", optimize=True)
    print(f"wrote {OUT} ({OUT.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
