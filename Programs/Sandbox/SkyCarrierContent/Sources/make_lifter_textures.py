"""Paints the 4K texture set of the assault lifter in aircraft coordinates (metres) and the pictures on its cockpit screens.

The skin sheet holds four orthographic views: the port half from above and from below (the starboard half mirrors them), and
both sides. stage_lifter.py uses uv() for its UVs, so a line painted at x = 2.9 m lies on the frame at x = 2.9 m.

Usage: python make_lifter_textures.py [size]   (default 4096)
"""
import math
import sys

import numpy as np

import make_emblem
import make_fighter_textures as fighter
import make_textures as base

SIZE = int(sys.argv[1]) if len(sys.argv) > 1 and sys.argv[1].isdigit() and __name__ == "__main__" else 4096
ATLAS_M = 26.9
VIEWS = {"top": (.25, .25), "bottom": (10.20, .25), "right": (20.05, .25), "left": (.25, 17.15)}      # corner in metres inside the sheet
SPAN, LENGTH, HEIGHT = 9.70, 16.0, 6.70                  # size of the views
NOSE, ROOF = 7.85, 7.60                                  # x of row 0, z of row 0
# x of the leading and the trailing edge over y, as in stage_lifter.WING
WING = [(1.10, 3.05, -5.20), (2.20, 2.40, -5.05), (3.60, 1.52, -4.55), (5.00, .62, -4.02), (6.40, -.42, -3.60), (7.40, -1.45, -3.90), (8.50, -2.75, -4.55), (9.40, -3.95, -5.25)]
FAN = (-.95, 4.10, 1.42)
FRAMES = (3.0, 1.2, -.9, -3.0, -5.0)                     # hold
HULL = np.array([.150, .152, .138]); SHADE = np.array([.112, .116, .106]); LIGHT = np.array([.265, .270, .255])


def uv(view, x, y, z):
    left, top = VIEWS[view]
    if view in ("top", "bottom"):
        a, b = abs(y), NOSE - x
    elif view == "left":
        a, b = NOSE - x, ROOF - z
    else:                                                # seen from starboard, turned a quarter: the nose is up, the roof left
        a, b = ROOF - z, NOSE - x
    return (left + a) / ATLAS_M, 1 - (top + b) / ATLAS_M


def edge(y, column):
    return float(np.interp(y, [r[0] for r in WING], [r[column] for r in WING]))


def paint():
    fighter.SIZE, fighter.ATLAS_M, fighter.uv, base.N = SIZE, ATLAS_M, uv, SIZE
    s, rng, ppm = fighter.Sheet(), np.random.default_rng(118), SIZE / ATLAS_M
    chord = lambda y, c: (edge(y, 1) + (edge(y, 2) - edge(y, 1)) * c, y)
    ys = np.linspace(1.4, 6.3, 8); tip = np.linspace(6.5, 9.3, 5)
    joint = lambda view, pts, width=.009: s.seam(view, pts, width, False, tape=0)
    slot = lambda view, pts: s.seam(view, pts, .026, False, s.hinge)
    for view in ("top", "bottom"):
        joint(view, [chord(y, .15) for y in ys], .012); joint(view, [chord(y, .15) for y in tip])      # leading edge, in short segments
        for y in np.arange(1.75, 9.2, .52):
            joint(view, [chord(y, 0), chord(y, .15)], .008)
        for y in (2.35, 5.85, 7.6, 8.6):
            joint(view, [chord(y, .15), chord(y, .80 if y < 6.4 else 1)])
        joint(view, [chord(y, .80) for y in ys])
        slot(view, [chord(y, .81) for y in np.linspace(2.0, 6.2, 6)])                         # flaps
        for y in (2.0, 4.1, 6.2):
            slot(view, [chord(y, .81), chord(y, 1)])
        for r, w in ((FAN[2] + .30, .010), (FAN[2] + .52, .008)):
            joint(view, [(FAN[0] + r * math.cos(t), FAN[1] + r * math.sin(t)) for t in np.linspace(0, math.tau, 65)], w)
        for k in range(48):                              # bolts of the fan ring
            t = math.tau * k / 48; q = s.px(view, FAN[0] + (FAN[2] + .41) * math.cos(t), FAN[1] + (FAN[2] + .41) * math.sin(t)); a, b = int(q[1]), int(q[0]); s.rivet[a:a + 3, b:b + 3] = 1
        for x in FRAMES:
            joint(view, [(x, 0), (x, 1.36)])
        joint(view, [(2.4, .60), (-6.4, .62)])
        for x in (-2.6, -4.1, -5.4, -6.4):               # engine hoops, seen from above and below
            joint(view, [(x, 1.45), (x, 2.85)])
        joint(view, [(-1.9, 2.12), (-6.5, 2.12)], .007)
    slot("bottom", [(-3.0, 0), (-3.0, .98)]); slot("bottom", [(-3.0, .98), (-6.5, .84)])      # ramp
    s.panel("bottom", 4.7, .20, 1.7, .40); s.panel("bottom", 1.0, .45, 1.5, .8)
    for view in ("left", "right"):
        for x in FRAMES:
            joint(view, [(x, 0, 1.15), (x, 0, 4.0)])
        joint(view, [(3.2, 0, 3.02), (-6.4, 0, 3.02)]); joint(view, [(3.2, 0, 1.85), (-5.2, 0, 1.85)])
        for x in (-2.6, -4.1, -5.4, -6.4):
            joint(view, [(x, 0, 4.1), (x, 0, 5.6)])
        joint(view, [(-1.9, 0, 4.78), (-6.5, 0, 4.78)], .007)
        joint(view, [(6.45, 0, 2.60), (6.2, 0, 2.1), (6.35, 0, 1.4)]); joint(view, [(4.55, 0, 1.2), (4.55, 0, 2.6)])
        slot(view, [(-6.35, 0, 5.45), (-6.98, 0, 7.42)])                                       # rudder
        s.panel(view, 1.4, 0, .6, .45, z=2.2); s.panel(view, -1.9, 0, .5, .5, z=2.45); s.panel(view, 5.2, 0, .5, .3, z=1.95); s.panel(view, -3.3, 0, 1.0, .6, z=4.95)
    walk = np.zeros((SIZE, SIZE), np.float32)            # non-slip strip along the wing root
    s.fill(walk, "top", [(1.7, 1.75), (-4.3, 1.75), (-4.3, 2.15), (1.7, 2.15)])
    amber = np.zeros_like(walk)
    for view in ("top", "bottom"):                       # danger ring at the fan
        for k in range(72):
            if k % 6 < 4:
                a, b = math.tau * k / 72, math.tau * (k + 1) / 72; r = FAN[2] + .22
                s.stroke(amber, s.px(view, FAN[0] + r * math.cos(a), FAN[1] + r * math.sin(a)), s.px(view, FAN[0] + r * math.cos(b), FAN[1] + r * math.sin(b)), .035)

    # aircraft coordinates of every texel
    yy, xx = np.mgrid[0:SIZE, 0:SIZE].astype(np.float32) / ppm
    X, Y, Z = np.full((SIZE, SIZE), 20, np.float32), np.zeros((SIZE, SIZE), np.float32), np.full((SIZE, SIZE), 2.75, np.float32)
    where = {}
    for view, (left, top) in VIEWS.items():
        w, h = {"left": (LENGTH, HEIGHT), "right": (HEIGHT, LENGTH)}.get(view, (SPAN, LENGTH))
        m = where[view] = (xx >= left - .1) & (xx < left + w) & (yy >= top - .1) & (yy < top + h)
        X[m] = NOSE - ((xx - left) if view == "left" else (yy - top))[m]
        if view in ("top", "bottom"):
            Y[m] = (xx - left)[m]
        else:
            Z[m] = ROOF - ((yy - top) if view == "left" else (xx - left))[m]
    under, side, leftward = where["bottom"], where["left"] | where["right"], where["left"]
    fine, grime, broad = base.noise(rng, .8), base.noise(rng, 1.35), base.noise(rng, 2.3)
    aft, along = base.noise(rng, .9, sx=1, sy=16), base.noise(rng, .9, sx=16, sy=1)
    streak = np.where(leftward, along, aft)              # towards the tail in three views, across in the left one
    smear = lambda m, r: np.where(leftward, fighter.smear(m, r, 1), fighter.smear(m, r))

    # two close greys with a soft edge, a paler belly, a tone per bay
    cloud = np.clip((np.where(leftward, base.noise(rng, 2.6, sx=3, sy=1), base.noise(rng, 2.6, sx=1, sy=3)) - .5) * 7 + .5, 0, 1)
    rgb = SHADE * cloud[..., None] + HULL * (1 - cloud[..., None])
    low = np.clip(np.where(side, (1.75 + .2 * (broad - .5) - Z) / .35 + .5, under * 1.0), 0, 1)
    rgb = rgb * (1 + .30 * low[..., None])
    lead = np.zeros_like(walk)                           # bare leading edges, engine lips, corners of the nose
    for view in ("top", "bottom"):
        pts = [(edge(y, 1) + .02, y) for y in np.linspace(1.6, 9.4, 14)]
        for a, b in zip(pts, pts[1:]):
            s.stroke(lead, s.px(view, *a), s.px(view, *b), .13, soft=.09 * ppm)
    lead = np.maximum(lead, np.clip((X - 6.7) / .7, 0, 1) * (X < 9) * .8)
    seg = np.where(side, np.digitize(X, sorted(FRAMES)), np.floor((Y - 1.75) / .52).astype(int) % 24)
    bay = np.where(side, np.digitize(Z, [1.85, 3.02, 4.1, 4.78]), 5 + np.digitize(Y, [1.36, 2.35, 5.85, 6.4, 7.6, 8.6]) + 8 * under)
    tone = rng.normal(0, .045, (32, 24)).astype(np.float32)[seg % 32, bay % 24] * np.where(side, 1, .55)
    rgb = rgb * (1 + tone + .05 * (fine - .5))[..., None]

    # numbers and the emblem
    ink, orange = np.zeros_like(walk), amber * np.clip(1.25 - .7 * (fine > .66), 0, 1)
    def mark(view, string, x, z, cell_m, target=ink):
        c, r = s.px(view, x, 0, z)
        cell = cell_m * ppm; h, w, m = int(7 * cell), int(len(string) * 6 * cell), int(2 * cell) + 2
        local = np.zeros((h + 2 * m, w + 2 * m), np.float32); fighter.text(local, string, m, m, cell)
        for axis in (0, 1):
            for _ in range(3):
                k = max(1, int(round(cell * .30))); total = np.cumsum(local, axis)
                local = np.clip((np.roll(total, -k, axis) - np.roll(total, k + 1, axis)) / (2 * k + 1), 0, 1)
        stamp(target, view, np.clip((local - .47) * 5 + .5, 0, 1), c, r)
    def stamp(target, view, local, c, r, quarter=0):
        local = np.rot90(local, quarter + (view == "right"))
        r0, c0 = int(r) - local.shape[0] // 2, int(c) - local.shape[1] // 2
        part = target[r0:r0 + local.shape[0], c0:c0 + local.shape[1]]; np.maximum(part, local[:part.shape[0], :part.shape[1]], out=part)
    def emblem(view, size, *at, quarter=0):
        stamp(ink, view, make_emblem.worn(make_emblem.mask(int(size * ppm)), rng, .9), *s.px(view, *at), quarter)
    for view in ("left", "right"):
        mark(view, "15", -.1, 2.55, .070); mark(view, "SKYCARRIER", -3.9, 2.72, .020)
        emblem(view, .98, 6.0 - 11.98, 0, 6.30)          # fin
        emblem(view, .70, 4.05, 0, 2.15)                 # crew door
    emblem("top", 1.75, -2.75, 7.45, quarter=1)          # outer panel: upright when it is folded down
    ink *= np.clip(1.15 - .6 * (fine > .74), 0, 1)
    rgb = rgb * (1 - .85 * ink[..., None]) + np.array([.43, .425, .39]) * .85 * ink[..., None]
    rgb = rgb * (1 - .85 * orange[..., None]) + np.array([.46, .17, .020]) * .85 * orange[..., None]
    rgb = rgb * (1 - .8 * walk[..., None]) + np.array([.040, .041, .042]) * .8 * walk[..., None]

    gap = np.clip(s.line + s.hinge, 0, 1)
    soft = smear(gap, .14 * ppm); soft /= max(1e-6, np.percentile(soft, 99.7))
    leak = np.clip(smear(gap * (base.noise(rng, .5) > .86), .7 * ppm) * .24, 0, 1) * streak
    fan = np.hypot(X - FAN[0], Y - FAN[1])
    blown = np.clip(1 - np.abs(fan - FAN[2] - .1) / .7, 0, 1) * (~side) * grime * np.where(under, .9, .5)
    dirt = np.clip(.16 * soft + .55 * leak + .22 * grime * streak + .5 * blown + .18 * low * grime, 0, .8)
    soot = np.clip((-5.2 - X) / 1.6, 0, 1) * np.where(side, (Z > 4) & (Z < 5.6), (Y > 1.3) & (Y < 3)) * (.35 + .6 * streak)
    metal_mask = np.clip((lead * (.40 + fine) - .92) * 4, 0, 1)
    rgb = rgb * (1 - dirt[..., None] * np.array([.50, .56, .64])); rgb = rgb * (1 - .75 * soot[..., None])
    rgb = rgb * (1 - .8 * metal_mask[..., None]) + np.array([.30, .29, .27]) * .8 * metal_mask[..., None]
    lip = np.clip(np.roll(gap, 2, 0) + np.roll(gap, 2, 1) - gap - np.roll(gap, -2, 0), 0, 1)
    rgb = rgb * (1 + .22 * lip)[..., None] * (1 - np.maximum(.60 * s.line, .85 * s.hinge)[..., None]) * (1 - .35 * s.rivet[..., None])
    rough = np.clip(.33 + .10 * cloud + .45 * walk * .8 + .6 * np.abs(tone) + .10 * (grime - .4) + .30 * dirt + .36 * soot - .12 * metal_mask + .16 * ink + .08 * (fine - .5), .16, .95)
    metal = np.clip(.82 - .6 * walk - .4 * dirt - .6 * soot + .15 * metal_mask - .65 * ink - .7 * orange, 0, 1)
    ao = np.clip(1 - .7 * gap - .15 * np.clip(soft, 0, 1), 0, 1)
    height = -.006 * s.line - .016 * s.hinge + .0012 * s.rivet + .0010 * walk * fine + .0007 * (base.noise(rng, 2.0) - .5) * 3
    srgb = np.where(rgb <= .0031308, rgb * 12.92, 1.055 * np.clip(rgb, 0, 1) ** (1 / 2.4) - .055)
    base.save("T_Lifter_BaseColor", srgb); base.save("T_Lifter_ORM", np.floor(np.dstack([ao, rough, metal]) * 63) / 63)
    base.save("T_Lifter_Normal", base.normal_map(height, ATLAS_M))


def screens():
    """Six pictures of 512 x 512 in a 4 x 2 sheet: flight display, moving map, engines, radar, systems, stores."""
    from PIL import Image, ImageDraw, ImageFilter, ImageFont
    K, G, C, A, W, R, B = 512, (70, 255, 130), (70, 215, 255), (255, 178, 40), (225, 238, 240), (255, 70, 50), (24, 70, 88)
    sheet = Image.new("RGB", (K * 4, K * 2), (3, 6, 8)); rng = np.random.default_rng(5)
    font = lambda n: ImageFont.load_default(n)
    def page(cell):
        im = Image.new("RGB", (K, K), (3, 7, 9)); return im, ImageDraw.Draw(im)
    def put(cell, im):
        glow = im.filter(ImageFilter.GaussianBlur(5)); im = Image.fromarray(np.clip(np.asarray(im, float) + .45 * np.asarray(glow, float), 0, 255).astype(np.uint8))
        sheet.paste(im, (cell % 4 * K, cell // 4 * K))
    def label(d, x, y, t, c=G, n=22, anchor="mm"):
        d.text((x, y), t, fill=c, font=font(n), anchor=anchor)
    im, d = page(0)                                      # flight display
    d.rectangle((92, 60, 420, 262), fill=(18, 74, 118)); d.rectangle((92, 262, 420, 400), fill=(84, 52, 22)); d.line((92, 262, 420, 262), fill=W, width=3)
    for k in range(-3, 4):
        if k:
            y = 262 - k * 40; w = 46 if k % 2 == 0 else 26; d.line((256 - w, y, 256 + w, y), fill=W, width=2); label(d, 256 + w + 20, y, str(abs(k) * 5), W, 16)
    d.line((176, 262, 226, 262), fill=A, width=6); d.line((286, 262, 336, 262), fill=A, width=6); d.rectangle((250, 256, 262, 268), fill=A)
    d.arc((126, 72, 386, 332), 210, 330, fill=W, width=2)
    for x, v, step in ((8, 310, 10), (430, 9800, 100)):
        d.rectangle((x, 60, x + 74, 400), outline=B, width=2)
        for k in range(-4, 5):
            label(d, x + 37, 230 - k * 40, str(v + k * step), G, 17)
        d.rectangle((x - 2, 214, x + 78, 248), fill=(3, 7, 9), outline=W, width=2); label(d, x + 37, 231, str(v), W, 22)
    label(d, 256, 30, "NAV   ALT HOLD   LVL", G, 20)
    for k in range(-4, 5):
        d.line((256 + k * 40, 440, 256 + k * 40, 452 if k % 2 else 460), fill=W, width=2)
        if k % 2 == 0:
            label(d, 256 + k * 40, 476, f"{(14 + k // 2) * 10 % 360:03d}", W, 18)
    put(0, im)
    im, d = page(1)                                      # moving map
    base.N = 512; f = base.noise(rng, 1.9)
    land = np.zeros((K, K, 3), float); land[..., 1] = 14 + 40 * f; land[..., 2] = 24 + 44 * f
    for level in np.linspace(.2, .8, 7):
        land[np.abs(f - level) < .006] = (20, 105, 90)
    im = Image.fromarray(land.astype(np.uint8)); d = ImageDraw.Draw(im)
    for r in (90, 180):
        d.ellipse((256 - r, 300 - r, 256 + r, 300 + r), outline=B, width=2)
    route = [(90, 470), (170, 380), (256, 300), (300, 190), (405, 120)]
    d.line(route, fill=(255, 90, 230), width=4)
    for i, q in enumerate(route):
        d.polygon([(q[0], q[1] - 11), (q[0] + 11, q[1]), (q[0], q[1] + 11), (q[0] - 11, q[1])], outline=W, width=2); label(d, q[0] + 32, q[1] + 4, f"W{i + 3}", W, 16)
    d.polygon([(256, 280), (270, 318), (256, 308), (242, 318)], fill=W); d.rectangle((385, 100, 425, 140), outline=C, width=3); label(d, 405, 84, "CV", C, 20)
    for q in ((190, 210), (340, 330)):
        d.arc((q[0] - 10, q[1] - 10, q[0] + 10, q[1] + 10), 180, 360, fill=C, width=3)
    label(d, 60, 24, "MAP 20", G, 20); label(d, 450, 24, "HDG", G, 20); put(1, im)
    im, d = page(2)                                      # engines and lift fans
    for i, (x, y, v, t) in enumerate(((128, 120, .82, "N1 L"), (384, 120, .81, "N1 R"), (128, 300, .64, "FAN L"), (384, 300, .66, "FAN R"))):
        d.arc((x - 74, y - 74, x + 74, y + 74), 140, 400, fill=B, width=12); d.arc((x - 74, y - 74, x + 74, y + 74), 140, 140 + 260 * v, fill=G, width=12)
        d.arc((x - 86, y - 86, x + 86, y + 86), 376, 400, fill=R, width=5); label(d, x, y, f"{v * 100:.1f}", W, 34); label(d, x, y + 44, t, C, 20)
    for k in range(8):
        h = int(rng.uniform(30, 80)); d.rectangle((46 + k * 56, 486 - h, 72 + k * 56, 486), fill=A if k == 5 else G); d.rectangle((46 + k * 56, 400, 72 + k * 56, 486), outline=B, width=2)
    put(2, im)
    im, d = page(3)                                      # radar sector
    for r in (120, 240, 360, 440):
        d.arc((256 - r, 480 - r, 256 + r, 480 + r), 215, 325, fill=(20, 110, 70), width=2)
    for a in range(-55, 56, 11):
        t = math.radians(a - 90); d.line((256, 480, 256 + 440 * math.cos(t), 480 + 440 * math.sin(t)), fill=(14, 72, 50), width=1)
    for k in range(26):
        t = math.radians(-90 + 12 + k * .8); d.line((256, 480, 256 + 440 * math.cos(t), 480 + 440 * math.sin(t)), fill=(0, 40 + 6 * k, 26 + 3 * k), width=4)
    for q, t in (((200, 220), "F1"), ((330, 250), "F2"), ((268, 130), "CV")):
        d.rectangle((q[0] - 9, q[1] - 9, q[0] + 9, q[1] + 9), outline=C, width=3); label(d, q[0] + 28, q[1] - 12, t, C, 18)
    label(d, 60, 24, "AIR  TWS", G, 20); label(d, 452, 24, "40 NM", G, 20); put(3, im)
    im, d = page(4)                                      # aircraft state from above
    plan = [(256, 40), (286, 90), (292, 170), (420, 260), (490, 330), (488, 356), (300, 330), (290, 420), (330, 470), (182, 470), (222, 420), (212, 330), (24, 356), (22, 330), (92, 260), (220, 170), (226, 90)]
    d.line(plan + plan[:1], fill=C, width=3)
    for x in (156, 356):
        d.ellipse((x - 34, 244, x + 34, 312), outline=G, width=5); d.line((x - 24, 278, x + 24, 278), fill=G, width=3); d.line((x, 254, x, 302), fill=G, width=3)
    for x in (234, 278):
        d.rectangle((x - 12, 340, x + 12, 410), outline=G, width=3)
    for q, t, c in (((66, 60), "HYD 1", G), ((66, 92), "HYD 2", G), ((66, 124), "ELEC", G), ((440, 60), "FUEL", W), ((440, 92), "6240", W), ((440, 124), "GEAR UP", A)):
        label(d, *q, t, c, 21)
    put(4, im)
    im, d = page(5)                                      # stores and messages
    for k, (t, c) in enumerate((("STORES", C), ("1  AAM   RDY", G), ("2  AAM   RDY", G), ("3  AGM   SAFE", A), ("4  AGM   SAFE", A), ("GUN  600", G), ("LINK  16  OK", G), ("IFF  AUTO", G), ("DECK  CLEAR", W))):
        label(d, 48, 46 + k * 48, t, c, 30, "lm")
    d.line((40, 72, 470, 72), fill=B, width=3); put(5, im)
    for cell in (6, 7):
        put(cell, Image.new("RGB", (K, K), (3, 6, 8)))
    sheet.save(base.OUT / "T_CockpitDisplay.png")


if __name__ == "__main__":
    if "--screens" not in sys.argv:
        paint(); print("lifter set", SIZE)
    screens()
