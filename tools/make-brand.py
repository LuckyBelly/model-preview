"""Generates the app icon and installer images from the Chainreactor mark.

    python tools/make-brand.py

Writes installer/brand/: ModelPreview.ico, wizard-large-*.bmp, wizard-small-*.bmp.
Needs Pillow. The mark is the trident from assets/chainreactor_logo.svg (absolute M/C/L/H/V/Z only).
"""
import re
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
SVG = ROOT / "assets" / "chainreactor_logo.svg"
OUT = ROOT / "installer" / "brand"
WORDMARK = ROOT / "assets" / "chainreactor-wordmark.png"
INK = (16, 16, 18)  # the website favicon's tile colour
CREAM = (243, 239, 230)
WHITE = (255, 255, 255)


def subpaths(d):
    """Parses the path into polygons (lists of points), flattening cubic curves."""
    tokens = re.findall(r"[MCLHVZ]|-?\d*\.?\d+(?:e-?\d+)?", d)
    polys, cur, pos, cmd, i = [], [], (0.0, 0.0), None, 0

    def num():
        nonlocal i
        i += 1
        return float(tokens[i - 1])

    while i < len(tokens):
        if tokens[i] in "MCLHVZ":
            cmd = tokens[i]
            i += 1
            if cmd == "Z":
                if cur:
                    polys.append(cur)
                cur = []
                continue
        if cmd == "M":
            if cur:
                polys.append(cur)
            pos = (num(), num())
            cur = [pos]
            cmd = "L"
        elif cmd == "L":
            pos = (num(), num())
            cur.append(pos)
        elif cmd == "H":
            pos = (num(), pos[1])
            cur.append(pos)
        elif cmd == "V":
            pos = (pos[0], num())
            cur.append(pos)
        elif cmd == "C":
            p1, p2, p3 = (num(), num()), (num(), num()), (num(), num())
            p0 = pos
            for k in range(1, 13):
                t = k / 12
                a, b, c, e = (1 - t) ** 3, 3 * (1 - t) ** 2 * t, 3 * (1 - t) * t * t, t ** 3
                cur.append((a * p0[0] + b * p1[0] + c * p2[0] + e * p3[0],
                            a * p0[1] + b * p1[1] + c * p2[1] + e * p3[1]))
            pos = p3
    if cur:
        polys.append(cur)
    return polys


def mark_mask(size):
    """The mark as an L-mode mask, fitted into a size x size square, supersampled."""
    svg = SVG.read_text(encoding="utf-8")
    vb = [float(v) for v in re.search(r'viewBox="([^"]+)"', svg).group(1).split()]
    d = re.search(r' d="([^"]+)"', svg).group(1)
    ss = 4
    big = size * ss
    scale = big / max(vb[2], vb[3])
    ox = (big - vb[2] * scale) / 2
    oy = (big - vb[3] * scale) / 2
    mask = Image.new("L", (big, big), 0)
    for poly in subpaths(d):  # even-odd: each subpath toggles coverage
        layer = Image.new("L", (big, big), 0)
        ImageDraw.Draw(layer).polygon([(ox + (x - vb[0]) * scale, oy + (y - vb[1]) * scale) for x, y in poly], fill=255)
        mask = ImageChops.difference(mask, layer)
    return mask.resize((size, size), Image.LANCZOS)


def tile(size):
    """Rounded black tile with the cream mark: the app icon."""
    ss = 4
    big = size * ss
    img = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    ImageDraw.Draw(img).rounded_rectangle([0, 0, big - 1, big - 1], radius=big * 0.22, fill=INK + (255,))
    inner = int(big * 0.64)
    m = mark_mask(inner)
    img.paste(Image.new("RGBA", (inner, inner), WHITE + (255,)), ((big - inner) // 2, int((big - inner) * 0.52)), m)
    return img.resize((size, size), Image.LANCZOS)


def font(size, bold=False):
    name = "segoeuib.ttf" if bold else "segoeui.ttf"
    return ImageFont.truetype(str(Path("C:/Windows/Fonts") / name), size)


def wizard_large(w, h):
    """Left panel of the welcome and finish pages: cream, mark, name."""
    img = Image.new("RGB", (w, h), CREAM)
    s = w / 164
    m = int(84 * s)
    mask = mark_mask(m)
    img.paste(Image.new("RGB", (m, m), INK), ((w - m) // 2, int(h * 0.30)), mask)
    d = ImageDraw.Draw(img)
    for text, f, y in (("Model Preview", font(int(17 * s), True), 0.62),
                       ("STL · 3MF · STEP", font(int(11 * s)), 0.70),
                       ("by", font(int(10 * s)), 0.855)):
        tw = d.textlength(text, font=f)
        d.text(((w - tw) / 2, h * y), text, font=f, fill=INK)
    wm = Image.open(WORDMARK).convert("RGBA")
    ww = int(w * 0.78)
    wm = wm.resize((ww, round(wm.height * ww / wm.width)), Image.LANCZOS)
    img.paste(wm, ((w - ww) // 2, int(h * 0.905)), wm)
    return img


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    sizes = [16, 20, 24, 32, 40, 48, 64, 256]
    icons = [tile(s) for s in sizes]
    icons[-1].save(OUT / "ModelPreview.ico", sizes=[(s, s) for s in sizes], append_images=icons[:-1])
    tile(512).save(OUT / "icon-512.png")
    # Inno Setup picks the best match for the display scale from these lists.
    for i, (w, h) in enumerate([(164, 314), (205, 393), (246, 471), (328, 628)]):
        wizard_large(w, h).save(OUT / f"wizard-large-{i}.bmp")
    for i, s in enumerate([55, 69, 83, 110]):
        bg = Image.new("RGB", (s, s), (255, 255, 255))
        t = tile(s)
        bg.paste(t, (0, 0), t)
        bg.save(OUT / f"wizard-small-{i}.bmp")
    print("wrote", OUT)


if __name__ == "__main__":
    main()
