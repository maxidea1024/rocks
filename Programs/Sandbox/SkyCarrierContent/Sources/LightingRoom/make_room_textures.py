#!/usr/bin/env python3
"""Pictures of the lighting room: T_Screen (four displays), T_Label (eight stickers), T_Smudge (wear of the gloss).

Usage: python make_room_textures.py      Needs numpy and Pillow. Writes Textures/.
"""
import math
import pathlib
import random

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = pathlib.Path(__file__).resolve().parent
OUT = HERE / "Textures"
REPO = HERE.parents[4]
FONT = REPO / "Engine/Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/RobotoCondensed-Bold.ttf"
W, H, UP = 1024, 640, 2                                 # one display, drawn twice as large
BACK, LINE, FAINT, BRIGHT, WARM = (5, 12, 34), (86, 146, 232), (26, 50, 104), (190, 222, 255), (255, 168, 84)


def font(size):
    return ImageFont.truetype(str(FONT), size * UP)


class Sheet:
    def __init__(self, seed, title):
        self.im = Image.new("RGB", (W * UP, H * UP), BACK); self.d = ImageDraw.Draw(self.im); self.rng = random.Random(seed)
        for x in range(0, W, 32):
            self.line([(x, 0), (x, H)], (9, 19, 47), 1)
        for y in range(0, H, 32):
            self.line([(0, y), (W, y)], (9, 19, 47), 1)
        self.text((28, 18), title, 30, BRIGHT); self.text((W - 200, 24), f"UNIT {seed:02d}  RUN 4417", 20, LINE); self.line([(24, 60), (W - 24, 60)], LINE, 2)
        for i in range(12):
            self.box((28 + i * 14, H - 26, 38 + i * 14, H - 16), fill=LINE if self.rng.random() < .6 else FAINT)

    def s(self, pts):
        return [(x * UP, y * UP) for x, y in pts]

    def line(self, pts, colour=LINE, width=2):
        self.d.line(self.s(pts), colour, max(1, round(width * UP)), joint="curve")

    def box(self, b, outline=None, fill=None, width=2):
        self.d.rectangle([v * UP for v in b], fill, outline, round(width * UP))

    def text(self, at, words, size=18, colour=LINE):
        self.d.text((at[0] * UP, at[1] * UP), words, colour, font(size))

    def ring(self, c, r, colour=LINE, width=2, a=0, b=360):
        self.d.arc([(c[0] - r) * UP, (c[1] - r) * UP, (c[0] + r) * UP, (c[1] + r) * UP], a, b, colour, round(width * UP))

    def dial(self, c, r):
        self.ring(c, r, LINE, 2); self.ring(c, r * .78, FAINT, 8); self.ring(c, r * .78, BRIGHT, 8, -90, self.rng.randrange(20, 210)); self.ring(c, r * .5, LINE, 2)
        for k in range(36):
            a = math.tau * k / 36; q = .90 if k % 3 else .85; self.line([(c[0] + math.cos(a) * r * q, c[1] + math.sin(a) * r * q), (c[0] + math.cos(a) * r * .97, c[1] + math.sin(a) * r * .97)], LINE, 1.5)
        self.text((c[0] - 17, c[1] - 14), str(self.rng.randrange(20, 99)), 26, BRIGHT)

    def wave(self, b, kind, colour=BRIGHT):
        x0, y0, x1, y1 = b; self.box(b, FAINT, (7, 16, 44)); mid, tall = (y0 + y1) / 2, (y1 - y0) / 2; pts = []
        for i in range(x1 - x0):
            t = i / (x1 - x0)
            if kind == "pulse":
                q = (t * 6) % 1; v = math.exp(-((q - .42) / .022) ** 2) * .9 - math.exp(-((q - .49) / .025) ** 2) * .4 + math.exp(-((q - .68) / .06) ** 2) * .22 + math.exp(-((q - .28) / .04) ** 2) * .12
            else:
                v = math.sin(t * 21) * .45 * math.sin(t * 3.1) + math.sin(t * 57) * .12
            pts.append((x0 + i, mid - v * tall * .85 + (tall * .35 if kind == "pulse" else 0)))
        self.line(pts, colour, 2.5)

    def rows(self, b, count, words):
        x0, y0, x1, y1 = b; step = (y1 - y0) / count
        for k in range(count):
            y = y0 + step * k; self.text((x0, y), words[k % len(words)], 18, LINE); part = self.rng.uniform(.2, .95)
            self.box((x0 + 92, y + 6, x1 - 54, y + 14), fill=FAINT); self.box((x0 + 92, y + 6, x0 + 92 + (x1 - 146 - x0) * part, y + 14), fill=WARM if part > .9 else LINE); self.text((x1 - 44, y), f"{part * 100:4.1f}", 18, BRIGHT)

    def cells(self, b, cols, rows):
        x0, y0, x1, y1 = b; w, h = (x1 - x0) / cols, (y1 - y0) / rows
        for i in range(cols):
            for j in range(rows):
                v = self.rng.random(); self.box((x0 + i * w + 2, y0 + j * h + 2, x0 + (i + 1) * w - 3, y0 + (j + 1) * h - 3), LINE if v > .3 else FAINT, (LINE if v > .93 else (30, 62, 132) if v > .7 else None), 1.5)


def screens():
    words = ("PRESS", "FLOW", "TEMP", "OXYG", "PULSE", "VOLT")
    a = Sheet(11, "VITAL SIGNS"); a.wave((28, 82, 640, 210), "pulse"); a.wave((28, 226, 640, 330), "wave", LINE); a.dial((760, 196), 104); a.dial((930, 150), 62); a.rows((690, 330, 996, 590), 9, words); a.cells((28, 350, 330, 588), 8, 6); a.wave((350, 350, 660, 460), "wave", WARM); a.wave((350, 476, 660, 588), "pulse", LINE)
    b = Sheet(12, "SECTION SCAN"); c = (330, 340)
    for k in range(9):                                                                              # an abstract slice: nested, wavy loops
        r = 232 - k * 24; b.line([(c[0] + (r + 9 * math.sin(3 * t + k) + 5 * math.sin(7 * t + 2 * k)) * math.cos(t), c[1] + (r * .86 + 9 * math.sin(3 * t + k)) * math.sin(t)) for t in (math.tau * i / 180 for i in range(181))], BRIGHT if k in (0, 5) else LINE, 3 if k in (0, 5) else 1.6)
    b.line([(60, 340), (600, 340)], WARM, 1.5); b.line([(330, 84), (330, 596)], WARM, 1.5); b.rows((650, 90, 996, 330), 8, words); b.wave((650, 350, 996, 460), "wave"); b.cells((650, 476, 996, 590), 10, 3)
    d = Sheet(13, "AXIS CONTROL"); d.dial((180, 210), 128); d.dial((180, 470), 100); d.dial((430, 170), 84)
    for k in range(5):
        d.box((330, 290 + k * 60, 640, 336 + k * 60), LINE if k != 2 else WARM); d.text((344, 300 + k * 60), f"JOINT {k + 1}   {d.rng.uniform(-90, 90):+06.1f}", 24, BRIGHT)
    d.cells((670, 84, 996, 330), 7, 6); d.wave((670, 350, 996, 590), "wave")
    e = Sheet(14, "ROOM MAP"); e.box((40, 90, 640, 580), LINE, None, 3); e.d.rounded_rectangle([v * UP for v in (180, 230, 500, 440)], 104 * UP, None, BRIGHT, 3 * UP); e.d.rounded_rectangle([v * UP for v in (214, 264, 466, 406)], 70 * UP, None, LINE, 2 * UP)
    for x, y in ((130, 160), (550, 160), (130, 510), (550, 510)):
        e.box((x - 24, y - 24, x + 24, y + 24), LINE, FAINT)
    for k in range(4):
        e.ring((340, 335), 20 + k * 22, WARM if k == 1 else FAINT, 2)
    e.rows((680, 90, 996, 330), 8, words); e.cells((680, 350, 996, 590), 6, 5)
    sheet = Image.new("RGB", (W * 2, H * 2))
    for k, one in enumerate((a, b, d, e)):
        im = one.im; glow = im.filter(ImageFilter.GaussianBlur(9)); im = Image.fromarray(np.clip(np.asarray(im, float) + .30 * np.asarray(glow, float), 0, 255).astype(np.uint8))
        sheet.paste(im.resize((W, H), Image.LANCZOS), ((k % 2) * W, (k // 2) * H))
    sheet.save(OUT / "T_Screen.png")


def labels():
    size, up = 256, 4; sheet = Image.new("RGB", (size * 4, size * 2)); dark, light, red = (26, 26, 28), (206, 204, 199), (176, 34, 22); big = lambda s: ImageFont.truetype(str(FONT), s * up)
    def tile(k, draw, back=light):
        im = Image.new("RGB", (size * up,) * 2, back); draw(ImageDraw.Draw(im)); sheet.paste(im.resize((size,) * 2, Image.LANCZOS), ((k % 4) * size, (k // 4) * size))
    q = lambda *v: [a * up for a in v]
    tile(0, lambda d: [d.polygon(q(-20, 40 * j + 20, 276, 40 * j - 130, 276, 40 * j - 110, -20, 40 * j + 40), dark) for j in range(-1, 12)])
    tile(1, lambda d: (d.polygon(q(60, 128, 150, 40, 150, 92, 226, 92, 226, 164, 150, 164, 150, 216), dark), d.rectangle(q(28, 40, 44, 216), dark)))
    def bars(d):
        rng, x = random.Random(3), 20
        while x < 232:
            w = rng.choice((3, 5, 8)); d.rectangle(q(x, 24, x + w, 176), dark); x += w + rng.choice((3, 5, 7))
        d.text(q(20, 184), "RX-4417-09", dark, big(48))
    tile(2, bars)
    tile(3, lambda d: (d.text(q(24, 6), "07", dark, big(196)), d.rectangle(q(24, 222, 232, 236), dark)))
    tile(4, lambda d: (d.polygon(q(0, 30, 226, 256, 256, 256, 256, 226, 30, 0, 0, 0), dark), d.rectangle(q(0, 0, 255, 255), None, dark, 8 * up)), red)
    tile(5, lambda d: (d.rectangle(q(100, 32, 156, 224), dark), d.rectangle(q(32, 100, 224, 156), dark)))
    tile(6, lambda d: [d.rectangle(q(28, 30 + 28 * j, 228 - (j * 53) % 90, 42 + 28 * j), dark) for j in range(7)])
    tile(7, lambda d: [d.text(q(20, 20 + 74 * j), t, dark, big(62)) for j, t in enumerate(("SERVICE", "PANEL C2", "24 V  6 A"))])
    sheet.save(OUT / "T_Label.png")


def smudge(n=1024):
    """R: how much rougher than new (wiped streaks and finger marks), G: fine grain, B: broad patches. Tileable."""
    rng = np.random.default_rng(5); f = np.fft.fftfreq(n) * n; fx, fy = np.meshgrid(f, f)
    def noise(sx, sy, slope):
        r = np.sqrt((fx * sx) ** 2 + (fy * sy) ** 2); r[0, 0] = 1; v = np.fft.ifft2(np.fft.fft2(rng.standard_normal((n, n))) * (r > .5) / r ** slope * np.exp(-(r / 180) ** 2)).real
        lo, hi = np.percentile(v, (1, 99)); return np.clip((v - lo) / (hi - lo), 0, 1)
    wipe = noise(1, 9, 1.35) * noise(1, 1, 2.2); cross = noise(7, 1, 1.3) * noise(1, 1, 2.0); grain = noise(1, 1, .35); broad = noise(1, 1, 2.0)
    Image.fromarray((np.dstack([np.clip(.8 * wipe + .6 * cross, 0, 1), grain, broad]) * 255 + .5).astype(np.uint8)).save(OUT / "T_Smudge.png")


if __name__ == "__main__":
    OUT.mkdir(exist_ok=True); screens(); labels(); smudge(); print("textures written to", OUT)
