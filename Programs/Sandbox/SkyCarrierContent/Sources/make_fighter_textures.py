"""Paints the dedicated 4K texture set of the carrier fighter in aircraft coordinates (metres).

The atlas holds four orthographic views at PPM pixels per metre: top, bottom, right side and left side. stage_fighter.py uses the same
VIEWS table for its UVs, so a line painted at x = 2.9 m lies on the frame at x = 2.9 m.
"""
import sys
import numpy as np
import make_emblem
import make_textures as base

SIZE = int(sys.argv[1]) if len(sys.argv) > 1 and __name__ == "__main__" else 4096
ATLAS_M = 27.3
# view: (left, top) corner in metres inside the atlas, then the aircraft coordinates found at that corner
VIEWS = {"top": (0.3, 0.3), "bottom": (12.9, 0.3), "right": (0.3, 17.6), "left": (0.3, 22.3)}
NOSE, HALF_SPAN, ROOF = 8.7, 6.1, 4.8                    # x of row 0, y of column 0, z of row 0 in the side views
GLYPHS = {"A": "0E11111F111111", "C": "0E11101010110E", "D": "1E11111111111E", "E": "1F10101E10101F", "G": "0E11101711110F", "I": "0E04040404040E",
          "K": "11121418141211", "N": "11191513111111", "O": "0E11111111110E", "P": "1E11111E101010", "R": "1E11111E141211", "S": "0F10100E01011E",
          "T": "1F040404040404", "U": "1111111111110E", "Y": "11110A04040404", "0": "0E11131519110E", "1": "040C040404040E", "5": "1F101E0101110E", "7": "1F010204040404", "-": "0000001F000000", " ": "00000000000000"}


def uv(view, x, y, z):
    left, top = VIEWS[view]
    if view in ("top", "bottom"):
        a, b = left + (HALF_SPAN - y if view == "top" else HALF_SPAN + y), top + NOSE - x
    else:
        a, b = left + (NOSE - x if view == "left" else x + 8.2), top + ROOF - z
    return a / ATLAS_M, 1 - b / ATLAS_M


def smear(mask, length_px, axis=0):
    """Drags a mask towards higher rows (aft, or down) with an exponential tail."""
    n = mask.shape[axis]
    k = np.exp(-np.arange(n) / length_px); k /= k[0]
    shape = [1, 1]; shape[axis] = -1
    return np.fft.irfft(np.fft.rfft(mask, axis=axis) * np.fft.rfft(k).reshape(shape), n, axis=axis).astype(np.float32)


def text(canvas, string, row, col, cell, value=1.0):
    for ch in string:
        bits = [int(GLYPHS[ch][i:i + 2], 16) for i in range(0, 14, 2)]
        for r, b in enumerate(bits):
            for c in range(5):
                if b >> (4 - c) & 1:
                    y, x = int(row + r * cell), int(col + c * cell)
                    canvas[y:int(np.ceil(row + (r + 1) * cell)), x:int(np.ceil(col + (c + 1) * cell))] = value
        col += cell * 6


class Sheet:
    def __init__(self):
        self.ppm = SIZE / ATLAS_M
        self.line, self.rivet, self.hinge, self.pale, self.dull, self.band, self.vent = (np.zeros((SIZE, SIZE), np.float32) for _ in range(7))
        self.rng = np.random.default_rng(9)

    def px(self, view, x, y, z=0.0):
        u, v = uv(view, x, y, z)
        return u * SIZE, (1 - v) * SIZE

    def stroke(self, target, a, b, width_m, soft=.7, value=1.0):
        w = max(.8, width_m * self.ppm / 2); m = int(w + 3)
        x0, x1 = int(min(a[0], b[0]) - m), int(max(a[0], b[0]) + m + 1)
        y0, y1 = int(min(a[1], b[1]) - m), int(max(a[1], b[1]) + m + 1)
        x0, y0 = max(0, x0), max(0, y0)
        yy, xx = np.mgrid[y0:min(SIZE, y1), x0:min(SIZE, x1)].astype(np.float32)
        d = np.array([b[0] - a[0], b[1] - a[1]]); L = max(1e-6, d @ d)
        t = np.clip(((xx - a[0]) * d[0] + (yy - a[1]) * d[1]) / L, 0, 1)
        q = np.hypot(xx - a[0] - t * d[0], yy - a[1] - t * d[1])
        s = np.s_[y0:min(SIZE, y1), x0:min(SIZE, x1)]
        target[s] = np.maximum(target[s], value * np.clip((w - q) / soft + .5, 0, 1))

    def fill(self, target, view, points, value=1.0):
        """Fills a convex polygon given in aircraft coordinates."""
        q = np.array([self.px(view, *p) for p in points]); m = q.mean(0)
        (x0, y0), (x1, y1) = q.min(0).astype(int) - 1, q.max(0).astype(int) + 2
        yy, xx = np.mgrid[y0:y1, x0:x1].astype(np.float32); inside = np.ones_like(xx)
        for a, b in zip(q, np.roll(q, -1, 0)):
            n = np.array([a[1] - b[1], b[0] - a[0]]) / max(1e-6, np.hypot(*(b - a))); n = n if (m - a) @ n > 0 else -n
            inside = np.minimum(inside, np.clip((xx - a[0]) * n[0] + (yy - a[1]) * n[1] + .5, 0, 1))
        target[y0:y1, x0:x1] = np.maximum(target[y0:y1, x0:x1], inside * value)

    def seam(self, view, points, width=.007, rivets=True, target=None, tape=.15, saw=0.0):
        """A hairline joint below a strip of sealing tape, with a fastener row on both sides; saw makes the joint serrated."""
        if saw:
            out = [points[0]]
            for a, b in zip(points, points[1:]):
                a, b = np.array((*a, 0)[:3], float), np.array((*b, 0)[:3], float); n = max(2, int(np.abs(b - a).sum() / .24))
                out += [tuple(a + (b - a) * (i + .5) / n + np.array([saw * (-1) ** i, 0, 0])) for i in range(n)] + [tuple(b)]
            points = out
        q = [self.px(view, *p) for p in points]
        if target is None and tape:
            strip, strength = (self.pale if self.rng.random() < .55 else self.dull), self.rng.uniform(.35, 1)
            for a, b in zip(q, q[1:]):
                self.stroke(strip, a, b, tape, value=strength)
        for a, b in zip(q, q[1:]):
            self.stroke(self.line if target is None else target, a, b, width)
            length = np.hypot(b[0] - a[0], b[1] - a[1]); n = int(length / (.075 * self.ppm))
            if rivets and n > 1:
                nx, ny = -(b[1] - a[1]) / length, (b[0] - a[0]) / length
                for i in range(1, n):
                    for side in (-1, 1):
                        r, c = (a[1] + (b[1] - a[1]) * i / n + side * ny * .042 * self.ppm, a[0] + (b[0] - a[0]) * i / n + side * nx * .042 * self.ppm)
                        r, c = int(round(r)), int(round(c))
                        if 1 < r < SIZE - 2 and 1 < c < SIZE - 2:
                            self.rivet[r:r + 2, c:c + 2] = 1

    def panel(self, view, x, y, w, h, z=None, saw=False):
        """Access panel centred at x, y; saw gives the serrated fore and aft edges of a low-observable door."""
        def p(a, b):
            return (x + a, y + b, 0) if z is None else (x + a, 0, z + b)
        if saw:
            n = max(2, int(h / .28)); s = [(-1) ** i * .07 for i in range(n + 1)]
            for e in (1, -1):
                self.seam(view, [p(e * w / 2 + s[i], -h / 2 + h * i / n) for i in range(n + 1)], .008, tape=.11)
            for e in (1, -1):
                self.seam(view, [p(-w / 2 + s[0 if e < 0 else n], e * h / 2), p(w / 2 + s[0 if e < 0 else n], e * h / 2)], .007, tape=.11)
        else:
            self.seam(view, [p(-w / 2, -h / 2), p(w / 2, -h / 2), p(w / 2, h / 2), p(-w / 2, h / 2), p(-w / 2, -h / 2)], .006, tape=.07)


def paint():
    s, rng, ppm = Sheet(), np.random.default_rng(71), SIZE / ATLAS_M
    base.N = SIZE
    body = [(8.4, .1), (7.4, .42), (6, .78), (4.4, 1.02), (2.6, 1.55), (.5, 2.05), (-2.5, 2.15), (-5, 1.95), (-6.9, 1.55)]
    half = lambda x: float(np.interp(x, [b[0] for b in body[::-1]], [b[1] for b in body[::-1]]))
    for view in ("top", "bottom"):
        for x in (7.3, 6.4, 5.2, 3.9, 2.55, 1.3, .1, -1.15, -2.4, -3.6, -4.8, -5.9):       # fuselage frames
            w = half(x) * .97
            s.seam(view, [(x, -w), (x, w)], saw=.06 if x in (7.3, 5.2, 2.55, -1.15, -3.6) else 0)
        for e in (1, -1):
            for f in (.42, .80):                                                           # longerons
                pts = [(x, e * half(x) * f) for x in (6.4, 3.9, 1.3, -1.15, -3.6, -6.8)]
                s.seam(view, pts)
            le = lambda t: (3.0 - 4.2 * t / .58 if t < .58 else -1.2 - 1.7 * (t - .58) / .42, e * (1.5 + 4.3 * t))
            te = lambda t: (-5.0 + 1.3 * t / .49 if t < .49 else -3.7 - .4 * (t - .49) / .51, e * (1.5 + 4.3 * t))
            for c in (.10, .34, .58):                                                      # spars
                s.seam(view, [(le(t)[0] + (te(t)[0] - le(t)[0]) * c, le(t)[1]) for t in (.12, .35, .58, .80, .97)])
            for t in (.16, .33, .50, .66, .82):                                            # ribs
                s.seam(view, [(le(t)[0] + (te(t)[0] - le(t)[0]) * c, le(t)[1]) for c in (.10, .78)])
            hinge = [(le(t)[0] + (te(t)[0] - le(t)[0]) * .80, le(t)[1]) for t in (.10, .49, .95)]
            s.seam(view, hinge, .026, False, s.hinge)
            for t in (.10, .49, .52, .95):
                s.seam(view, [(le(t)[0] + (te(t)[0] - le(t)[0]) * .80, le(t)[1]), te(t)], .020, False, s.hinge)
            s.seam(view, [(-5.1, e * 1.5), (-6.7, e * 2.8)]); s.seam(view, [(-6.1, e * 1.3), (-7.3, e * 2.9)], .022, False, s.hinge)
            for x, y, w, h, saw in ((4.5, .45, .9, .5, True), (1.9, 1.05, .8, .6, True), (.7, .55, .7, .45, False), (-.5, 1.3, .9, .6, True), (-1.8, .5, .8, .5, False),
                                    (-3.0, 1.2, .8, .5, True), (-4.2, .55, .7, .6, False), (-1.0, 2.9, .5, .4, False), (-2.6, 3.4, .45, .5, False), (-2.7, 4.6, .4, .4, False)):
                s.panel(view, x, e * y, w, h, saw=saw)
    for e in (1, -1):                                                                      # weapon bay and gear doors
        s.panel("bottom", .4, e * .56, 4.2, 1.02, saw=True); s.panel("bottom", -1.8, e * 1.45, 1.5, .6, saw=True)
    s.panel("bottom", 5.0, 0, 1.6, .56, saw=True)
    for view in ("left", "right"):
        for x in (7.3, 6.4, 5.2, 3.9, 2.55, 1.3, .1, -1.15, -2.4, -3.6, -4.8, -5.9):
            s.seam(view, [(x, 0, 1.15), (x, 0, 3.0)], saw=0)
        s.seam(view, [(7.3, 0, 1.98), (-6.8, 0, 2.0)]); s.seam(view, [(6.4, 0, 1.7), (-6, 0, 1.55)])
        for a, b in (((-4.0, 0, 2.5), (-6.4, 0, 2.55)), ((-4.8, 0, 3.4), (-6.6, 0, 3.4)), ((-5.3, 0, 4.0), (-6.6, 0, 4.0)), ((-4.5, 0, 2.3), (-5.9, 0, 4.4))):
            s.seam(view, [a, b])
        s.seam(view, [(-6.0, 0, 2.3), (-6.35, 0, 4.4)], .022, False, s.hinge)
        for x, z, w, h in ((5.7, 1.85, .5, .3), (4.4, 2.15, .55, .34), (2.0, 1.8, .7, .35), (-.4, 1.75, .6, .3), (-2.9, 2.1, .7, .35)):
            s.panel(view, x, 0, w, h, z=z)

    # broad edge treatment around every flying surface, pale sill around the canopy, dark flush vents and radome
    wing = [(3.75, 1.05), (3.0, 1.5), (-1.2, 4.0), (-2.9, 5.8), (-4.1, 5.8), (-3.7, 4.0), (-5.0, 1.5)]
    tail = [(-4.7, 1.3), (-6.6, 3.0), (-7.7, 3.0), (-7.4, 1.3)]
    for view in ("top", "bottom"):
        for e in (1, -1):
            for shape, w in ((wing, .56), (tail, .44)):
                for a, b in zip(shape, shape[1:]):
                    s.stroke(s.band, s.px(view, a[0], e * a[1]), s.px(view, b[0], e * b[1]), w)
            for a, b, c in ((2.35, 1.02, .30), (1.55, 1.18, .30), (-4.55, 1.12, .24)):
                s.fill(s.vent, view, [(a, e * b), (a - .16, e * (b + c)), (a - .46, e * (b + c)), (a - .30, e * b)])
                s.seam(view, [(a + .05, e * (b - .05)), (a - .14, e * (b + c + .05)), (a - .51, e * (b + c + .05)), (a - .32, e * (b - .05)), (a + .05, e * (b - .05))], .006, tape=0)
    sill = [(6.45, .03), (6.1, .25), (5.6, .40), (5.0, .49), (4.4, .52), (3.8, .51), (3.1, .43), (2.5, .28), (2.05, .05)]
    xs = np.linspace(6.45, 2.05, 90)
    glass = list(zip(xs, base.smooth_curve([q[0] for q in sill], [q[1] for q in sill], xs)))
    for e in (1, -1):
        for a, b in zip(glass, glass[1:]):
            s.stroke(s.band, s.px("top", a[0], e * a[1]), s.px("top", b[0], e * b[1]), .22)
    for view in ("left", "right"):
        fin = [(-3.6, 2.22), (-5.6, 4.45), (-6.7, 4.45), (-6.5, 2.22)]
        for a, b in zip(fin, fin[1:]):
            s.stroke(s.band, s.px(view, a[0], 0, a[1]), s.px(view, b[0], 0, b[1]), .46)

    # paint
    yy, xx = np.mgrid[0:SIZE, 0:SIZE].astype(np.float32) / ppm
    fine, grime, broad = base.noise(rng, .8), base.noise(rng, 1.35), base.noise(rng, 2.3)
    streak = base.noise(rng, .9, sx=1, sy=16)
    camo = np.clip((broad - .50) * 13 + .5, 0, 1)
    under = (xx > 12.6) & (yy < 17.45)
    aft = np.where(yy < 17.45, np.clip((yy - .3 - NOSE - 4.6) / 3.2, 0, 1), 0)           # soot towards the nozzles
    side_l, side_r = yy > 22.2, (yy > 17.5) & (yy <= 22.2)
    sx = np.where(side_l, NOSE - (xx - .3), np.where(side_r, xx - .3 - 8.2, 0))
    aft = np.where(side_l | side_r, np.clip((-4.6 - sx) / 3.2, 0, 1), aft)
    dark, light, belly, pale = np.array([.062, .066, .069]), np.array([.122, .127, .127]), np.array([.150, .156, .157]), np.array([.182, .187, .184])
    rgb = dark * camo[..., None] + light * (1 - camo[..., None])
    rgb = np.where(under[..., None], belly, rgb)
    for view in ("left", "right"):                                                       # carry the top scheme down to the chine, then fade to the belly
        r0, c0 = int((VIEWS[view][1]) * ppm), int(VIEWS[view][0] * ppm)
        h, w = int(4.3 * ppm), int(17 * ppm)
        xs = NOSE - np.arange(w) / ppm if view == "left" else np.arange(w) / ppm - 8.2
        zs = ROOF - np.arange(h) / ppm
        edge_y = np.array([half(v) * .8 for v in xs]) * (1 if view == "left" else -1)
        rows = np.clip(((VIEWS["top"][1] + NOSE - xs) * ppm).astype(int), 0, SIZE - 1)
        for i, z in enumerate(zs):
            cols = np.clip(((VIEWS["top"][0] + HALF_SPAN - edge_y - np.sign(edge_y) * (2.6 - z) * .4) * ppm).astype(int), 0, SIZE - 1)
            t = np.clip((1.95 - z) / .22 + .5, 0, 1)
            rgb[r0 + i, c0:c0 + w] = rgb[rows, cols] * (1 - t) + belly * t
    rgb = rgb * (1 - s.band[..., None]) + pale * s.band[..., None]
    station = np.where(side_l | side_r, sx, NOSE + .3 - yy)                               # radome: smoother and darker, serrated joint
    across = np.where(side_l | side_r, yy, xx)
    radome = np.clip((station - 7.3 - .06 * (np.abs((across / .24) % 2 - 1) * 2 - 1)) * ppm + .5, 0, 1)
    rgb = rgb * (1 - radome[..., None]) + np.array([.070, .074, .077]) * radome[..., None]
    tone = np.zeros((SIZE, SIZE), np.float32)                                             # replaced and faded panels
    frames = np.array([-9, -5.9, -4.8, -3.6, -2.4, -1.15, .1, 1.3, 2.55, 3.9, 5.2, 6.4, 7.3, 9])
    for view in ("top", "bottom", "left", "right"):                                      # every bay between frames and longerons ages on its own
        left, top = VIEWS[view]; flat = view in ("top", "bottom")
        r0, c0 = int(top * ppm), int(left * ppm)
        h, w = (int(16.9 * ppm), int(12.3 * ppm)) if flat else (int(4.3 * ppm), int(16.9 * ppm))
        r, c = np.mgrid[0:h, 0:w].astype(np.float32) / ppm
        X = NOSE - r if flat else (NOSE - c if view == "left" else c - 8.2)
        Y = (HALF_SPAN - c if view == "top" else c - HALF_SPAN) if flat else ROOF - r
        width = np.interp(X, [b[0] for b in body[::-1]], [b[1] for b in body[::-1]])
        cross = np.digitize(np.abs(Y) / width, [.42, .80, 1.05]) + 4 * (Y > 0) + 8 * np.digitize(np.abs(Y), [2.2, 2.9, 3.6, 4.3, 5.0]) if flat else np.digitize(Y, [1.55, 2.0, 2.55, 3.4, 4.0])
        table = rng.normal(0, .075, (len(frames) + 1, 80)).astype(np.float32)
        tone[r0:r0 + h, c0:c0 + w] += table[np.digitize(X, frames), cross]
    for _ in range(90):
        w, h = (rng.uniform(.3, 1.3, 2) * ppm).astype(int); r, c = rng.integers(0, SIZE - w), rng.integers(0, SIZE - h)
        tone[r:r + w, c:c + h] += rng.normal(0, .035)
    tone = tone * (1 - .8 * radome) * (1 - .5 * s.band) + .20 * s.pale - .17 * s.dull
    soft = smear(s.line, .16 * ppm) ; soft /= max(1e-6, np.percentile(soft, 99.7))
    leak = np.clip(smear(s.line * (base.noise(rng, .5) > .80), .55 * ppm) * .22, 0, 1) * streak
    dirt = np.clip(.30 * soft * (.35 + grime) + .62 * leak + .26 * grime * streak + .16 * (grime > .72) * fine, 0, .85)
    chips = np.clip((fine * .62 + grime * .5 - .93) * 14, 0, 1) * np.clip(smear(s.line + s.hinge, .03 * ppm) + smear((s.line + s.hinge)[::-1], .03 * ppm)[::-1], 0, 1)
    edge = np.zeros_like(tone)                                                           # sand-blasted leading edges
    for view in ("top", "bottom"):
        for e in (1, -1):
            for a, b in (((3.05, e * 1.5), (-1.2, e * 4.0)), ((-1.2, e * 4.0), (-2.9, e * 5.8)), ((-4.7, e * 1.3), (-6.6, e * 3.0))):
                s.stroke(edge, s.px(view, *a), s.px(view, *b), .24, soft=.10 * ppm)
    wear = np.clip((edge * (.40 + fine) - .86) * 5, 0, 1)
    rgb = rgb * (1 + tone + .06 * (fine - .5))[..., None]
    stain = np.clip((base.noise(rng, 1.7) - .55) * 3.2, 0, 1) * (.4 + .6 * fine)           # brown handling and hydraulic stains
    rgb = rgb * (1 - stain[..., None] * np.array([.10, .20, .31]))
    rgb = rgb * (1 - dirt[..., None] * np.array([.66, .75, .84]))
    soot = aft * np.clip(.45 + .75 * streak, 0, 1)
    rgb = rgb * (1 - .78 * soot[..., None]) + np.array([.030, .024, .020]) * .5 * soot[..., None]
    metal_mask = np.clip(chips + wear, 0, 1)
    rgb = rgb * (1 - metal_mask[..., None]) + np.array([.25, .225, .195]) * metal_mask[..., None]
    ink = np.zeros_like(tone)                                                            # low-visibility markings
    def mark(view, string, x, y, cell_m, z=0.0):
        c, r = s.px(view, x, y, z)
        cell = cell_m * ppm; h, w, m = int(7 * cell), int(len(string) * 6 * cell), int(2 * cell) + 2
        local = np.zeros((h + 2 * m, w + 2 * m), np.float32); text(local, string, m, m, cell)
        for axis in (0, 1):                                                                # rounds the bitmap letters into stencil shapes
            for _ in range(3):
                k = max(1, int(round(cell * .30))); total = np.cumsum(local, axis)
                local = (np.roll(total, -k, axis) - np.roll(total, k + 1, axis)) / (2 * k + 1)
                local = np.clip(local, 0, 1)
        local = np.clip((local - .47) * 5 + .5, 0, 1); r0, c0 = int(r) - m, int(c - len(string) * 3 * cell) - m
        ink[r0:r0 + local.shape[0], c0:c0 + local.shape[1]] = np.maximum(ink[r0:r0 + local.shape[0], c0:c0 + local.shape[1]], local)
    for e in (1, -1):
        mark("top", "NO STEP", -3.3, e * 3.1, .030); mark("top", "NO STEP", -1.6, e * 4.5, .024)
        mark("bottom", "DANGER", 3.1, e * 1.65, .026)
    mark("top", "07", -.6, 3.0, .115); mark("bottom", "07", -.6, 3.0, .115)
    for view in ("left", "right"):
        mark(view, "RESCUE", 4.6, 0, .020, 2.42); mark(view, "INTAKE", 2.6, 0, .024, 1.72); mark(view, "DANGER", 2.6, 0, .024, 1.50)
        mark(view, "07", 6.3, 0, .050, 2.12); mark(view, "R-07", -5.6, 0, .062, 3.70)
    skull = np.zeros_like(tone)                                                          # squadron emblem on the fins and the wings
    def emblem(view, size, x, y, z=0.0, quarter=0):
        c, r = s.px(view, x, y, z); local = np.rot90(make_emblem.worn(make_emblem.mask(int(size * ppm)), rng, .9), quarter)
        r0, c0 = int(r) - local.shape[0] // 2, int(c) - local.shape[1] // 2
        part = skull[r0:r0 + local.shape[0], c0:c0 + local.shape[1]]; np.maximum(part, local, out=part)
    for view in ("left", "right"):
        emblem(view, 1.15, -5.55, 0, 3.12)
    emblem("top", 1.7, -2.2, 3.4, quarter=0); emblem("top", 1.7, -2.2, -3.4, quarter=0)
    ink *= np.clip(1.15 - .75 * (fine > .70) - .5 * dirt, 0, 1)
    rgb = rgb * (1 - .80 * ink[..., None]) + np.array([.055, .058, .062]) * .80 * ink[..., None]
    rgb = rgb * (1 - .80 * skull[..., None]) + np.array([.36, .355, .33]) * .80 * skull[..., None]
    gap = np.clip(s.line + s.hinge, 0, 1)
    lip = np.clip(np.roll(gap, 3, 0) + np.roll(gap, 3, 1) - gap - np.roll(gap, -2, 0), 0, 1)  # worn, light-catching plate edges
    rgb = rgb * (1 + .28 * lip * (.4 + fine))[..., None]
    rgb = rgb * (1 - np.maximum(.52 * s.line, .84 * s.hinge)[..., None]) * (1 - .42 * s.rivet[..., None])
    rgb = rgb * (1 - s.vent[..., None]) + .016 * s.vent[..., None]
    rough = np.clip(.37 + .06 * camo - .07 * s.band - .08 * radome - .06 * s.pale + .10 * s.dull + .4 * s.vent + .5 * np.abs(tone) + .14 * (grime - .4) + .34 * dirt + .36 * soot - .20 * metal_mask + .10 * (fine - .5), .15, .95)
    metal = np.clip(.62 - .6 * s.vent - .5 * dirt - .6 * soot + .4 * metal_mask, 0, 1)
    ao = np.clip(1 - .75 * gap - .25 * np.clip(soft, 0, 1), 0, 1)
    height = -.006 * s.line - .018 * s.hinge + .0035 * np.maximum(s.pale > .1, s.dull > .1) - .02 * s.vent + .010 * tone + .0012 * s.rivet + .0009 * (base.noise(rng, 2.0) - .5) * 3
    srgb = np.where(rgb <= .0031308, rgb * 12.92, 1.055 * np.clip(rgb, 0, 1) ** (1 / 2.4) - .055)
    base.save("T_Fighter_BaseColor", srgb); base.save("T_Fighter_ORM", np.floor(np.dstack([ao, rough, metal]) * 63) / 63)
    base.save("T_Fighter_Normal", base.normal_map(height, ATLAS_M))


if __name__ == "__main__":
    paint(); print("fighter set", SIZE)
