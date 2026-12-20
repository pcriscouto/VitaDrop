#!/usr/bin/env python3
"""Generates the VitaDrop icon, LiveArea art and in-app logo (needs Pillow).

The Vita requires 8-bit palette PNGs for sce_sys images; the in-app logo is RGBA.
"""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parent.parent
ASSETS = ROOT / "receiver" / "assets"
SCE = ASSETS / "sce_sys"
LIVE = SCE / "livearea" / "contents"
IPHONE_ICON = ROOT / "ios" / "VitaDrop" / "Assets.xcassets" / "AppIcon.appiconset" / "icon.png"
AQUA = (77, 238, 220)
NAVY = (10, 22, 52)
TEAL = (12, 120, 132)
BOLD = ("/System/Library/Fonts/HelveticaNeue.ttc", 1)


def font(size, face=BOLD):
    return ImageFont.truetype(face[0], size, index=face[1])


def gradient(w, h, top, bottom):
    img = Image.new("RGB", (w, h))
    d = ImageDraw.Draw(img)
    for y in range(h):
        t = y / max(1, h - 1)
        d.line([(0, y), (w, y)], fill=tuple(int(a + (b - a) * t) for a, b in zip(top, bottom)))
    return img


def icon(size=1024):
    """The same artwork as the iPhone app icon, so both apps share one identity."""
    return Image.open(IPHONE_ICON).convert("RGBA").resize((size, size), Image.LANCZOS)


def rounded_badge(size, radius_ratio=0.225):
    badge = icon(size * 4).resize((size, size), Image.LANCZOS)
    mask = Image.new("L", (size * 4, size * 4), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, size * 4 - 1, size * 4 - 1], radius=size * 4 * radius_ratio, fill=255)
    badge.putalpha(mask.resize((size, size), Image.LANCZOS))
    return badge


def palette(img):
    return img.convert("RGB").quantize(256, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.FLOYDSTEINBERG)


def landscape_cover(w, h):
    art = Image.open(ASSETS / "landscape.png").convert("RGB")
    scale = max(w / art.width, h / art.height)
    art = art.resize((round(art.width * scale), round(art.height * scale)), Image.NEAREST)
    x, y = (art.width - w) // 2, (art.height - h) // 2
    return art.crop((x, y, x + w, y + h)).convert("RGBA")


def livearea_bg():
    w, h = 840, 500
    img = landscape_cover(w, h)
    shade = Image.new("RGBA", (w, h))
    d = ImageDraw.Draw(shade)
    for x in range(w):
        a = int(max(0, 190 - x * 0.42))
        d.line([(x, 0), (x, h)], fill=(6, 12, 28, a))
    img.alpha_composite(shade)
    badge = rounded_badge(150)
    img.alpha_composite(badge, (60, 120))
    d = ImageDraw.Draw(img)
    d.text((60, 310), "VitaDrop", font=font(56), fill=(255, 255, 255))
    d.text((62, 376), "Arquivos do iPhone para o Vita, pelo Wi-Fi.", font=font(22, ("/System/Library/Fonts/HelveticaNeue.ttc", 0)), fill=(210, 226, 240))
    return img


def startup():
    w, h = 280, 158
    img = gradient(w, h, (17, 52, 74), (8, 18, 32)).convert("RGBA")
    img.alpha_composite(rounded_badge(96), (14, 31))
    d = ImageDraw.Draw(img)
    d.text((112, 64), "VitaDrop", font=font(34), fill=(255, 255, 255))
    d.text((114, 102), "Receber arquivos", font=font(15, ("/System/Library/Fonts/HelveticaNeue.ttc", 0)), fill=(210, 236, 240))
    return img


def main():
    LIVE.mkdir(parents=True, exist_ok=True)
    palette(icon(128)).save(SCE / "icon0.png", optimize=True)
    palette(livearea_bg()).save(LIVE / "bg.png", optimize=True)
    palette(startup()).save(LIVE / "startup.png", optimize=True)
    (LIVE / "template.xml").write_text(
        '<?xml version="1.0" encoding="utf-8"?>\n'
        '<livearea style="a1" format-ver="01.00" content-rev="1">\n'
        '  <livearea-background>\n    <image>bg.png</image>\n  </livearea-background>\n'
        '  <gate>\n    <startup-image>startup.png</startup-image>\n  </gate>\n'
        '</livearea>\n', encoding="utf-8")
    # In-app header mark (RGBA, drawn by vita2d) and a large preview for review.
    badge = rounded_badge(64)
    badge.save(ASSETS / "logo.png")
    icon(512).save(ROOT / "build" / "vitadrop-icon-preview.png")
    print("Arte gerada em", SCE)


if __name__ == "__main__":
    main()
