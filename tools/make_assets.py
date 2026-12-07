#!/usr/bin/env python3
"""Generates Waveline's original artwork: SMDH icon, HOME Menu banner,
banner jingle and the Windows setup utility icon.

Visual identity: deep midnight background, coral-to-violet gradient "disc"
with a stylised waveform + play glyph. Nothing here is derived from Spotify's
logo or brand assets.
"""
import math
import os
import struct
import sys
import wave

from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
CORAL = (255, 92, 122)
VIOLET = (124, 92, 255)
MIDNIGHT = (14, 14, 22)


def lerp(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


def gradient(size, c0, c1, diagonal=True):
    w, h = size
    img = Image.new("RGB", size)
    px = img.load()
    for y in range(h):
        for x in range(w):
            t = ((x / max(w - 1, 1)) + (y / max(h - 1, 1))) / 2 if diagonal else y / max(h - 1, 1)
            px[x, y] = lerp(c0, c1, t)
    return img


def emblem(size):
    """Rounded-square app emblem rendered at 8x then downsampled."""
    S = size * 8
    base = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    mask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, S - 1, S - 1], radius=S // 4, fill=255)
    bg = gradient((S, S), (30, 24, 48), MIDNIGHT).convert("RGBA")
    base.paste(bg, (0, 0), mask)

    d = ImageDraw.Draw(base)
    # gradient disc
    disc = gradient((S, S), CORAL, VIOLET).convert("RGBA")
    dmask = Image.new("L", (S, S), 0)
    m = int(S * 0.14)
    ImageDraw.Draw(dmask).ellipse([m, m, S - m, S - m], fill=255)
    base.paste(disc, (0, 0), dmask)
    # inner ring
    r0 = int(S * 0.27)
    c = S // 2
    d.ellipse([c - r0, c - r0, c + r0, c + r0], fill=(16, 14, 26, 255))
    # play glyph
    pr = int(S * 0.13)
    d.polygon([(c - pr * 0.6, c - pr), (c - pr * 0.6, c + pr), (c + pr, c)], fill=(255, 255, 255, 255))
    # waveform bars on the disc rim
    for i, hgt in enumerate([0.35, 0.6, 0.9, 0.6, 0.35]):
        ang = math.radians(-60 + i * 30)
        rr = S * 0.39
        x = c + math.cos(ang) * rr
        y = c + math.sin(ang) * rr
        bw = S * 0.028
        bh = S * 0.06 * hgt + S * 0.02
        d.rounded_rectangle([x - bw, y - bh, x + bw, y + bh], radius=int(bw), fill=(255, 255, 255, 230))
    return base.resize((size, size), Image.LANCZOS)


def font(px, bold=True):
    for path in [
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf" if bold else "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
    ]:
        if os.path.exists(path):
            return ImageFont.truetype(path, px)
    return ImageFont.load_default()


def make_icon(path):
    emblem(48).save(path)


def make_banner(path):
    W, H = 256, 128
    img = gradient((W, H), (28, 20, 46), MIDNIGHT).convert("RGBA")
    glow = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    gd = ImageDraw.Draw(glow)
    gd.ellipse([-40, -60, 140, 120], fill=CORAL + (110,))
    gd.ellipse([150, 30, 320, 190], fill=VIOLET + (120,))
    glow = glow.filter(ImageFilter.GaussianBlur(28))
    img = Image.alpha_composite(img, glow)
    em = emblem(72)
    img.alpha_composite(em, (16, 28))
    d = ImageDraw.Draw(img)
    d.text((100, 38), "Waveline", font=font(24), fill=(255, 255, 255, 255))
    d.text((101, 70), "Music remote & lyrics", font=font(12, bold=False), fill=(220, 210, 255, 255))
    # little equaliser
    for i, hgt in enumerate([8, 14, 20, 12, 17, 9, 15]):
        x = 102 + i * 7
        d.rounded_rectangle([x, 100 - hgt, x + 4, 100], radius=2, fill=lerp(CORAL, VIOLET, i / 6) + (255,))
    img.convert("RGB").save(path)


def make_jingle(path):
    rate = 22050
    notes = [(523.25, 0.0), (659.25, 0.12), (783.99, 0.24), (1046.5, 0.38)]
    dur = 1.6
    n = int(rate * dur)
    samples = []
    for i in range(n):
        t = i / rate
        v = 0.0
        for f, start in notes:
            if t >= start:
                tt = t - start
                env = math.exp(-tt * 3.2) * min(1.0, tt * 80)
                v += env * (math.sin(2 * math.pi * f * tt) + 0.3 * math.sin(4 * math.pi * f * tt))
        samples.append(int(max(-1, min(1, v * 0.22)) * 32767))
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(struct.pack("<%dh" % len(samples), *samples))


def make_windows_ico(path):
    sizes = [16, 24, 32, 48, 64, 128, 256]
    em = emblem(256)
    em.save(path, sizes=[(s, s) for s in sizes])


def make_png_preview(path):
    emblem(256).save(path)


if __name__ == "__main__":
    os.makedirs(os.path.join(ROOT, "assets"), exist_ok=True)
    make_icon(os.path.join(ROOT, "assets", "icon.png"))
    make_banner(os.path.join(ROOT, "assets", "banner.png"))
    make_jingle(os.path.join(ROOT, "assets", "banner.wav"))
    make_png_preview(os.path.join(ROOT, "assets", "icons", "emblem-256.png"))
    make_windows_ico(os.path.join(ROOT, "windows-setup", "src", "app.ico"))
    print("assets generated")
