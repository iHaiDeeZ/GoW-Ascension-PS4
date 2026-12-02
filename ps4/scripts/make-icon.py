#!/usr/bin/env python3
"""The pkg's icon0.png (512x512) and pic1.png (1920x1080).

    make-icon.py <sce_sys folder>               original art, no game assets: a dusk sky over a sea, a
                                                Greek key band and plain text (no logo, emblem or character
                                                of the game) -- what the public repository carries
    make-icon.py --from-disc <PS3_GAME> <dir>   your own disc's ICON0.PNG and PIC1.PNG made into the PS4
                                                sizes, for your own package: put them in sce_sys/local/,
                                                which scripts/build-gowa.sh pkg prefers and git ignores
"""
import os
import sys

from PIL import Image, ImageDraw, ImageFilter, ImageFont


def font(size):
    for name in ("DejaVuSerif-Bold.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSerif-Bold.ttf",
                 "C:/Windows/Fonts/timesbd.ttf", "DejaVuSans-Bold.ttf",
                 "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", "C:/Windows/Fonts/arialbd.ttf"):
        try:
            return ImageFont.truetype(name, size)
        except OSError:
            pass
    return ImageFont.load_default()


def backdrop(w, h):
    """A stormy dusk: slate at the top to a bronze glow on the horizon, a dark sea below it."""
    img = Image.new("RGB", (w, h))
    d = ImageDraw.Draw(img)
    horizon = int(h * 0.62)
    top, glow = (18, 20, 30), (150, 82, 34)
    for y in range(horizon):
        t = (y / max(1, horizon - 1)) ** 2.2
        d.line([(0, y), (w, y)], fill=tuple(int(top[i] + (glow[i] - top[i]) * t) for i in range(3)))
    sea_top, sea_low = (46, 30, 22), (8, 10, 14)
    for y in range(horizon, h):
        t = (y - horizon) / max(1, h - horizon - 1)
        d.line([(0, y), (w, y)], fill=tuple(int(sea_top[i] + (sea_low[i] - sea_top[i]) * t) for i in range(3)))
    sun = Image.new("L", (w, h), 0)
    sd = ImageDraw.Draw(sun)
    r = int(min(w, h) * 0.18)
    sd.ellipse([w // 2 - r, horizon - r, w // 2 + r, horizon + r], fill=150)
    sun = sun.filter(ImageFilter.GaussianBlur(min(w, h) // 12))
    return Image.composite(Image.new("RGB", (w, h), (235, 150, 70)), img, sun)


def key_band(d, x0, x1, y, size, colour):
    """A Greek key (meander) band from x0 to x1 with its top at y."""
    s = size
    x = x0
    while x + 4 * s <= x1:
        pts = [(x, y + 4 * s), (x, y), (x + 3 * s, y), (x + 3 * s, y + 3 * s), (x + s, y + 3 * s),
               (x + s, y + s), (x + 2 * s, y + s), (x + 2 * s, y + 2 * s)]
        d.line(pts, fill=colour, width=max(2, s // 2))
        d.line([(x, y + 4 * s), (x + 4 * s, y + 4 * s)], fill=colour, width=max(2, s // 2))
        x += 4 * s


def text_centred(d, w, y, txt, f, fill, shadow=(0, 0, 0)):
    box = d.textbbox((0, 0), txt, font=f)
    tw = box[2] - box[0]
    d.text(((w - tw) // 2 + 3, y + 3), txt, font=f, fill=shadow)
    d.text(((w - tw) // 2, y), txt, font=f, fill=fill)


def original(out):
    os.makedirs(out, exist_ok=True)
    bronze = (214, 168, 96)
    icon = backdrop(512, 512)
    d = ImageDraw.Draw(icon)
    key_band(d, 24, 488, 36, 9, bronze)
    key_band(d, 24, 488, 440, 9, bronze)
    text_centred(d, 512, 170, "ASCENSION", font(66), (240, 226, 200))
    text_centred(d, 512, 262, "PS4", font(92), bronze)
    icon.save(os.path.join(out, "icon0.png"))
    pic = backdrop(1920, 1080)
    d = ImageDraw.Draw(pic)
    key_band(d, 80, 1840, 90, 16, bronze)
    key_band(d, 80, 1840, 920, 16, bronze)
    text_centred(d, 1920, 400, "ASCENSION", font(170), (240, 226, 200))
    pic.save(os.path.join(out, "pic1.png"))
    print("original art:", os.path.join(out, "icon0.png"), os.path.join(out, "pic1.png"))


def from_disc(ps3_game, out):
    """The disc's ICON0.PNG (320x176) letterboxed on 512x512 over its own blurred, darkened copy, and
    PIC1.PNG (1920x1080) as it is."""
    os.makedirs(out, exist_ok=True)
    icon_src = Image.open(os.path.join(ps3_game, "ICON0.PNG")).convert("RGB")
    bg = icon_src.resize((512, 512), Image.LANCZOS).filter(ImageFilter.GaussianBlur(18))
    bg = Image.eval(bg, lambda v: int(v * 0.45))
    fg = icon_src.resize((512, int(512 * icon_src.height / icon_src.width)), Image.LANCZOS)
    bg.paste(fg, (0, (512 - fg.height) // 2))
    bg.save(os.path.join(out, "icon0.png"))
    pic = Image.open(os.path.join(ps3_game, "PIC1.PNG")).convert("RGB")
    if pic.size != (1920, 1080):
        pic = pic.resize((1920, 1080), Image.LANCZOS)
    pic.save(os.path.join(out, "pic1.png"))
    print("from the disc:", os.path.join(out, "icon0.png"), os.path.join(out, "pic1.png"))


if __name__ == "__main__":
    if len(sys.argv) == 4 and sys.argv[1] == "--from-disc":
        from_disc(sys.argv[2], sys.argv[3])
    elif len(sys.argv) == 2:
        original(sys.argv[1])
    else:
        print(__doc__)
        sys.exit(2)
