#!/usr/bin/env python3
"""The README's banner, docs/images/banner.png (1600x420): original art drawn here, no game assets -- the same
dusk sea and Greek key band as make-icon.py, with plain text.

    python3 ps4/scripts/make-banner.py [out.png]
"""
import os
import sys

from PIL import Image, ImageDraw

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
icon = __import__("make-icon")


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(here, "..", "..", "docs", "images", "banner.png")
    w, h = 1600, 420
    img = icon.backdrop(w, h)
    d = ImageDraw.Draw(img)
    bronze = (214, 168, 96)
    icon.key_band(d, 60, w - 60, 28, 10, bronze)
    icon.key_band(d, 60, w - 60, h - 70, 10, bronze)
    icon.text_centred(d, w, 112, "ASCENSION", icon.font(132), (240, 226, 200))
    icon.text_centred(d, w, 262, "a static recompilation for the PS4  ·  abandoned", icon.font(40), bronze)
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    img.save(out)
    print("banner:", out)


if __name__ == "__main__":
    main()
