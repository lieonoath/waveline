#!/usr/bin/env python3
"""Generates the promo images:
  docs/images/social-preview.png  GitHub social preview (1280x640, upload in repo Settings)
  docs/images/phone-signin.gif    phone sign-in walkthrough for the README
  docs/images/fbi-qr.png          QR code for FBI Remote Install (needs: pip install segno)

The GIF uses real screenshots of web/ taken by the end-to-end test:
  node tests/phone_e2e.js --shots DIR && python3 tools/make_promo.py DIR
"""
import math
import os
import sys

sys.path.insert(0, os.path.dirname(__file__))
from make_assets import CORAL, VIOLET, MIDNIGHT, ROOT, emblem, font, lerp  # noqa: E402
from PIL import Image, ImageDraw, ImageFilter  # noqa: E402

OUT = os.path.join(ROOT, "docs", "images")


def backdrop(w, h):
    img = Image.new("RGBA", (w, h), MIDNIGHT + (255,))
    glow = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    g = ImageDraw.Draw(glow)
    g.ellipse([-w // 8, -h // 2, w * 2 // 5, h], fill=CORAL + (110,))
    g.ellipse([w * 3 // 5, -h // 6, w * 9 // 8, h * 4 // 3], fill=VIOLET + (120,))
    return Image.alpha_composite(img, glow.filter(ImageFilter.GaussianBlur(min(w, h) // 5)))


def centered(d, y, text, f, fill, w):
    tw = d.textlength(text, font=f)
    d.text(((w - tw) / 2, y), text, font=f, fill=fill)


def social_preview():
    W, H = 1280, 640
    img = backdrop(W, H)
    d = ImageDraw.Draw(img)
    for i in range(0, W, 10):   # waveform along the bottom, as in the hero image
        t = i / W
        amp = 18 + 30 * (0.5 + 0.5 * math.sin(i / 47.0)) * (0.6 + 0.4 * math.sin(i / 173.0))
        d.rounded_rectangle([i, H - 70 - amp, i + 5, H - 70 + amp * 0.35], radius=3, fill=lerp(CORAL, VIOLET, t) + (70,))
    img.alpha_composite(emblem(200), ((W - 200) // 2, 70))
    d = ImageDraw.Draw(img)
    centered(d, 290, "Waveline", font(110), (255, 255, 255, 255), W)
    centered(d, 425, "A Spotify Connect remote for Nintendo 3DS", font(36, bold=False), (225, 218, 255, 255), W)
    centered(d, 480, "Now playing  ·  synced lyrics  ·  search  ·  library  ·  sign in with your phone",
             font(24, bold=False), (190, 182, 220, 255), W)
    path = os.path.join(OUT, "social-preview.png")
    img.convert("RGB").save(path, optimize=True)
    print("wrote", path)


def phone_gif(shots):
    FW, SH, CAP = 400, 460, 96          # frame width, screenshot height, caption band
    H = CAP + SH + 24

    def frame(step, caption, sub, shot=None, crop=None):
        img = backdrop(FW, H)
        d = ImageDraw.Draw(img)
        d.ellipse([20, 22, 56, 58], fill=CORAL + (255,))
        centered_num = font(20)
        tw = d.textlength(str(step), font=centered_num)
        d.text((38 - tw / 2, 27), str(step), font=centered_num, fill=(255, 255, 255, 255))
        d.text((68, 22), caption, font=font(22), fill=(255, 255, 255, 255))
        d.text((68, 54), sub, font=font(16, bold=False), fill=(200, 192, 230, 255))
        if shot:
            ph = Image.open(os.path.join(shots, shot)).convert("RGBA").crop(crop)
            ph = ph.resize((FW - 48, round(ph.height * (FW - 48) / ph.width)), Image.LANCZOS)
            mask = Image.new("L", ph.size, 0)
            ImageDraw.Draw(mask).rounded_rectangle([0, 0, ph.width - 1, ph.height - 1], radius=22, fill=255)
            img.paste(ph, (24, CAP), mask)
        else:   # the 3DS step: no screenshot, a simple illustration of its top screen
            d.rounded_rectangle([24, CAP, FW - 24, CAP + SH], radius=22, fill=(24, 24, 36, 255))
            img.alpha_composite(emblem(110), ((FW - 110) // 2, CAP + 50))
            d = ImageDraw.Draw(img)
            centered(d, CAP + 190, "On your phone's browser, go to:", font(17, bold=False), (200, 192, 230, 255), FW)
            d.rounded_rectangle([60, CAP + 225, FW - 60, CAP + 295], radius=16, fill=(36, 36, 54, 255))
            centered(d, CAP + 238, "192.168.1.23", font(36), CORAL + (255,), FW)
            centered(d, CAP + 330, "Same Wi-Fi as your 3DS.", font(17, bold=False), (200, 192, 230, 255), FW)
            centered(d, CAP + 356, "No PC, no QR codes, no password", font(17, bold=False), (200, 192, 230, 255), FW)
            centered(d, CAP + 382, "typed on the 3DS.", font(17, bold=False), (200, 192, 230, 255), FW)
        return img.convert("RGB")

    crop = lambda h: (0, 0, 1170, h)
    sh_px = round(SH * 1170 / (FW - 48))
    frames = [
        frame(1, "Sign in with phone", "Waveline shows an address", None),
        frame(2, "Type it on your phone", "Paste your Client ID, continue", "phone-2-start.png", crop(min(sh_px, 1180))),
        frame(3, "Log in on Spotify", "Then tap Send to my 3DS", "phone-3-ready.png", crop(sh_px)),
        frame(4, "Done!", "The 3DS finishes signing in", "phone-4-sent.png", (0, 400, 1170, 400 + sh_px)),
    ]
    path = os.path.join(OUT, "phone-signin.gif")
    pal = [f.quantize(colors=128, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE) for f in frames]
    pal[0].save(path, save_all=True, append_images=pal[1:], duration=[2200, 2600, 2600, 2200], loop=0, optimize=True)
    print("wrote", path, os.path.getsize(path) // 1024, "KB")


# Always the newest release's CIA, so the code stays valid for every version.
CIA_URL = "https://github.com/lieonoath/waveline/releases/latest/download/Waveline.cia"


def fbi_qr():
    import io
    import segno
    # Plain black on white with a full quiet zone: easiest for the 3DS camera to read.
    buf = io.BytesIO()
    segno.make(CIA_URL, error="m", micro=False).save(buf, kind="png", scale=8, border=4, dark="#000000", light="#ffffff")
    buf.seek(0)
    code = Image.open(buf).convert("RGBA")
    W, H = code.width + 80, code.height + 150
    img = backdrop(W, H)
    d = ImageDraw.Draw(img)
    d.rounded_rectangle([24, 24, W - 24, 24 + code.height + 32], radius=24, fill=(255, 255, 255, 255))
    img.alpha_composite(code, (40, 40))
    d = ImageDraw.Draw(img)
    centered(d, code.height + 78, "Scan with FBI", font(30), (255, 255, 255, 255), W)
    centered(d, code.height + 118, "Remote Install \u2192 Scan QR Code", font(18, bold=False), (200, 192, 230, 255), W)
    path = os.path.join(OUT, "fbi-qr.png")
    img.convert("RGB").save(path, optimize=True)
    print("wrote", path)


if __name__ == "__main__":
    social_preview()
    fbi_qr()
    if len(sys.argv) > 1:
        phone_gif(sys.argv[1])
