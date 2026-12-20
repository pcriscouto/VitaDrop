import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont
src, land, dst = sys.argv[1:4]
img = Image.new("RGBA", (960, 544), (8, 14, 26, 255))
fonts = {}
def font(s):
    px = round(19 * s)
    if px not in fonts: fonts[px] = ImageFont.truetype("/System/Library/Fonts/HelveticaNeue.ttc", px, index=0)
    return fonts[px]
def layer(fn):
    global img
    o = Image.new("RGBA", img.size, (0, 0, 0, 0)); fn(ImageDraw.Draw(o)); img = Image.alpha_composite(img, o)
for line in open(src, encoding="utf-8"):
    p = line.rstrip("\n").split(" ")
    k = p[0]
    if k == "G":
        x, y, k2 = map(float, p[1:4])
        logo = Image.open(Path(land).parent / "logo.png").convert("RGBA")
        logo = logo.resize((round(64 * k2), round(64 * k2)), Image.LANCZOS)
        img.alpha_composite(logo, (round(x), round(y)))
        continue
    if k == "T":
        bg = Image.open(land).convert("RGBA").resize((960, 544), Image.NEAREST); img.alpha_composite(bg)
    elif k == "R":
        x, y, w, h = map(float, p[1:5]); c = tuple(map(int, p[5:9]))
        if w >= 0.5 and h >= 0.5: layer(lambda d: d.rectangle([x, y, x + max(w - 1, 0), y + max(h - 1, 0)], fill=c))
    elif k == "C":
        x, y, r = map(float, p[1:4]); c = tuple(map(int, p[4:8]))
        layer(lambda d: d.ellipse([x - r, y - r, x + r, y + r], fill=c))
    elif k == "L":
        a, b, x, y = map(float, p[1:5]); c = tuple(map(int, p[5:9]))
        layer(lambda d: d.line([a, b, x, y], fill=c))
    elif k == "X":
        x, y, s = int(p[1]), int(p[2]), float(p[3]); c = tuple(map(int, p[4:8])); t = " ".join(p[8:])
        layer(lambda d: d.text((x, y), t, font=font(s), fill=c, anchor="ls"))
img.convert("RGB").save(dst)
