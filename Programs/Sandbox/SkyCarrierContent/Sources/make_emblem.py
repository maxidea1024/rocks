"""The squadron emblem of the sky carrier: a scowling skull over crossed cutlasses, drawn from curves and worn like paint.

mask(size) gives coverage 0..1 (row 0 at the top); worn(mask, rng, amount) chips it. The aircraft sheets stamp it into their
paint. Running the file writes T_Emblem_BaseColor.png (RGBA) and T_Emblem_ORM.png for the large hull markings.
"""
import math
import sys

import numpy as np


def curve(points, closed=True, n=12):
    """Catmull-Rom through the points."""
    out, m = [], len(points)
    for i in range(m if closed else m - 1):
        at = lambda k: np.array(points[k % m] if closed else points[min(m - 1, max(0, k))], float)
        a, b, c, d = at(i - 1), at(i), at(i + 1), at(i + 2)
        for t in np.linspace(0, 1, n, endpoint=False):
            out.append(tuple(.5 * (2 * b + (c - a) * t + (2 * a - 5 * b + 4 * c - d) * t * t + (3 * b - a - 3 * c + d) * t ** 3)))
    return out if closed else out + [tuple(points[-1])]


def both(points):
    """Closed outline from its right half, listed from the top to the bottom."""
    return points + [(-x, y) for x, y in points[::-1] if abs(x) > 1e-6]


def mask(size):
    from PIL import Image, ImageDraw, ImageFilter        # absent in Blender, which imports this module through uv()
    k = size * 2                                         # drawn at twice the size
    im = Image.new("L", (k, k), 0); d = ImageDraw.Draw(im)
    px = lambda q: (k / 2 + q[0] * k / 2.08, k / 2 - (q[1] - .02) * k / 2.08)
    fill = lambda pts, v: d.polygon([px(q) for q in pts], fill=v)
    def line(pts, w, v):
        pts = [px(q) for q in pts]; w = max(1, int(w * k / 2.08)); d.line(pts, fill=v, width=w, joint="curve")
        for q in (pts[0], pts[-1]):
            d.ellipse((q[0] - w / 2, q[1] - w / 2, q[0] + w / 2, q[1] + w / 2), fill=v)
    def cutlass(m, grow, v):
        spine = curve([(-.62, -.70), (-.20, -.38), (.30, .02), (.72, .46), (.98, .92)], False)
        edge = curve([(-.53, -.80), (-.06, -.52), (.46, -.10), (.86, .38), (.98, .92)], False)
        put = lambda pts: [(m * x, y) for x, y in pts]
        blade = put(spine + edge[::-1])
        fill(blade, v); line(blade + blade[:1], grow, v) if grow else None
        line(put([(-.60, -.76), (-.84, -.94)]), .085 + grow, v)                                # grip, pommel, guard, knuckle bow
        q = px((m * -.87, -.965)); w = (.065 + grow / 2) * k / 2.08; d.ellipse((q[0] - w, q[1] - w, q[0] + w, q[1] + w), fill=v)
        line(put(curve([(-.72, -.56), (-.60, -.66), (-.50, -.76), (-.42, -.92)], False)), .060 + grow, v)
        line(put(curve([(-.42, -.92), (-.58, -1.0), (-.76, -1.0), (-.86, -.97)], False)), .034 + grow, v)
        if not grow:
            line(put(curve([(-.44, -.64), (.02, -.33), (.48, .06), (.82, .50)], False)), .012, 0)                                   # fuller
            for t in (.25, .5, .75):
                line(put([(-.60 - .24 * t - .035, -.76 - .18 * t + .04), (-.60 - .24 * t + .035, -.76 - .18 * t - .04)]), .012, 0)
    cutlass(1, 0, 255); cutlass(-1, .07, 0); cutlass(-1, 0, 255)
    small = lambda pts: [(x * .80, y * .80 + .19) for x, y in pts]                             # the skull sits above the crossing
    flat = px; px = lambda q: flat(small([q])[0])
    dome = curve(both([(0, .82), (.26, .79), (.48, .66), (.61, .44), (.62, .20), (.55, .02), (.575, -.11), (.53, -.24), (.40, -.30), (.325, -.37), (.31, -.50), (.18, -.565), (0, -.58)]))
    jaw = curve(both([(0, -.52), (.20, -.52), (.36, -.40), (.445, -.34), (.43, -.52), (.36, -.72), (.22, -.85), (0, -.875)]))
    for shape in (jaw, dome):
        fill(shape, 0); line(shape + shape[:1], .10, 0)
    fill(jaw, 255); line(dome + dome[:1], .035, 0); fill(dome, 255)
    for m in (1, -1):                                    # sockets slant towards the nose
        put = lambda pts: [(m * x, y) for x, y in pts]
        fill(put(curve([(.085, .00), (.17, .085), (.33, .165), (.475, .20), (.50, .06), (.43, -.09), (.29, -.155), (.14, -.12)], True)), 0)
        fill(put([(.0, -.14), (.035, -.13), (.10, -.27), (.085, -.325), (.03, -.30), (.0, -.265)]), 0)
        line(put(curve([(.43, -.21), (.36, -.255), (.28, -.27)], False)), .030, 0)            # hollow below the cheekbone
        line(put(curve([(.10, .22), (.24, .275), (.42, .36)], False)), .018, 0)               # frown
        for x in (.065, .150, .225, .285):               # teeth
            line(put([(x, -.405 - .02 * (x > .2)), (x * .98, -.555)]), .016, 0); line(put([(x * .98, -.60), (x * .9, -.70)]), .016, 0)
    line([(0, -.40), (0, -.555)], .016, 0); line([(0, -.60), (0, -.705)], .016, 0)
    line(curve([(-.33, -.545), (0, -.592), (.33, -.545)], False), .030, 0)
    line([(-.20, .80), (-.15, .66), (-.215, .58), (-.14, .47), (-.17, .40)], .020, 0); line([(-.215, .58), (-.29, .53)], .014, 0)          # crack
    return np.asarray(im.filter(ImageFilter.GaussianBlur(k / 1600)).resize((size, size), Image.LANCZOS), np.float32) / 255


def noise(rng, n, falloff):
    f = np.fft.fftfreq(n); r = np.hypot(f[:, None], f[None]); r[0, 0] = 1
    a = np.fft.ifft2(np.fft.fft2(rng.normal(size=(n, n))) / r ** falloff).real
    return np.argsort(np.argsort(a, None)).reshape(n, n).astype(np.float32) / a.size


def worn(m, rng, amount=1.0):
    """Chips, scratches along the airflow (columns) and thin spots."""
    n = m.shape[0]; chips, thin = noise(rng, n, 1.15), noise(rng, n, 1.8)
    scratch = np.repeat(rng.random((n, n // 64 + 1)) ** 3, 64, 1)[:, :n]
    keep = np.clip((chips * .75 + thin * .55 - .14 * amount) * 9, 0, 1) * (1 - .55 * amount * (scratch > .965))
    return m * keep * (1 - .25 * amount * (1 - thin))


if __name__ == "__main__":
    from PIL import Image

    import make_textures as base
    n = int(sys.argv[1]) if len(sys.argv) > 1 else 2048
    rng = np.random.default_rng(31); a = worn(mask(n), rng); tone = noise(rng, n, 1.7)
    rgb = np.array([.60, .585, .53]) * (.74 + .30 * tone[..., None]); srgb = 1.055 * np.clip(rgb, 0, 1) ** (1 / 2.4) - .055
    Image.fromarray((np.dstack([srgb, a]) * 255 + .5).astype(np.uint8), "RGBA").save(base.OUT / "T_Emblem_BaseColor.png")
    Image.fromarray((np.dstack([np.ones_like(a), .55 + .25 * tone, np.zeros_like(a)]) * 255 + .5).astype(np.uint8)).save(base.OUT / "T_Emblem_ORM.png")
