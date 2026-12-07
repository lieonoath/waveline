#!/usr/bin/env python3
"""Generates docs/images/hero.png, the README / release header (same artwork as the app)."""
import os
import sys

sys.path.insert(0, os.path.dirname(__file__))
from make_assets import CORAL, VIOLET, MIDNIGHT, ROOT, emblem, font, lerp  # noqa: E402
from PIL import Image, ImageDraw, ImageFilter  # noqa: E402

W, H = 1280, 400
img = Image.new("RGBA", (W, H), MIDNIGHT + (255,))
glow = Image.new("RGBA", (W, H), (0, 0, 0, 0))
g = ImageDraw.Draw(glow)
g.ellipse([-160, -220, 520, 420], fill=CORAL + (120,))
g.ellipse([760, -60, 1440, 560], fill=VIOLET + (130,))
glow = glow.filter(ImageFilter.GaussianBlur(90))
img = Image.alpha_composite(img, glow)

d = ImageDraw.Draw(img)
# soft waveform across the bottom
import math
for i in range(0, W, 10):
    t = i / W
    amp = 18 + 26 * (0.5 + 0.5 * math.sin(i / 47.0)) * (0.6 + 0.4 * math.sin(i / 173.0))
    col = lerp(CORAL, VIOLET, t) + (70,)
    d.rounded_rectangle([i, H - 40 - amp, i + 5, H - 40 + amp * 0.35], radius=3, fill=col)

em = emblem(190)
img.alpha_composite(em, (120, (H - 190) // 2 - 10))
d = ImageDraw.Draw(img)
d.text((350, 108), "Waveline", font=font(104), fill=(255, 255, 255, 255))
d.text((356, 236), "A Spotify Connect remote for Nintendo 3DS", font=font(32, bold=False), fill=(225, 218, 255, 255))
d.text((356, 282), "Now playing  ·  synced lyrics  ·  search  ·  library  ·  devices", font=font(22, bold=False),
       fill=(190, 182, 220, 255))
out = os.path.join(ROOT, "docs", "images", "hero.png")
os.makedirs(os.path.dirname(out), exist_ok=True)
img.convert("RGB").save(out, optimize=True)
print("wrote", out)
