"""What lies on the ground of the valley as decals: wheel tracks, puddles, loose stones, leaves, grass that creeps into the road, bare earth
in the meadows and dark stains on the rock (Docs/Design/SkyCarrierGlideJourney.ko.md).

    python valley_decals.py --pictures [--preview <file>]   # T_Decal<kind>_C (colour, opacity) and _R (normal XY, roughness)
    python valley_decals.py                                 # reads valley.ground, valley.plants and roads.npz, writes valley.decals

Pictures: U runs along the thing (the way the wheels roll, down the rock), V across it. The colours come from the pictures of the ground
(valley_sheets.py), so grass on the road is the grass beside it.
"""
import argparse
import pathlib
import struct
import typing

import numpy as np
from PIL import Image
from scipy.ndimage import gaussian_filter
from scipy.spatial import cKDTree

import valley_glide
import valley_plants
import valley_sheets
from valley_land import EXTENT, SEED, WATER, fractal, smoothstep

HERE = pathlib.Path(__file__).resolve().parent
OUT = HERE.parent / "Export" / "Valley"
SHEETS = HERE.parent / "Textures" / "ValleyDecals"
TEXELS = 1024


class Kind(typing.NamedTuple):
    length: float                                       # metres along U and V at scale 1
    width: float
    depth: float                                        # metres above and below the ground that it reaches


KINDS = {
    "Tyre": Kind(8.0, 2.4, .35), "PuddleA": Kind(3.4, 1.9, .30), "PuddleB": Kind(2.6, 2.2, .30), "Stones": Kind(2.4, 2.4, .30), "Leaves": Kind(2.8, 2.8, .35),
    "Grass": Kind(2.6, 2.6, .35), "Earth": Kind(5.0, 5.0, .9), "Stain": Kind(16.0, 10.0, 5.0),
}
NEAR = 130.0                                            # metres from a camera of the glide within which the small things are laid


# --- pictures -------------------------------------------------------------------------------------------------------

def grid(kind):
    """Metres from the middle along and across, for a picture of this kind."""
    length, width, _ = KINDS[kind]; v, u = np.meshgrid(((np.arange(TEXELS) + .5) / TEXELS - .5), ((np.arange(TEXELS) + .5) / TEXELS - .5), indexing="ij"); return u * length, v * width


def patch(u, v, kind, ragged, seed, size=.55):
    """1 in the middle, 0 at the border, with a torn outline."""
    length, width, _ = KINDS[kind]; out = np.hypot(u / length, v / width) * 2
    return 1 - smoothstep(size, .97, out + ragged * (fractal(u / .5, v / .5, 5, SEED + seed) * .6 + fractal(u / 1.4, v / 1.4, 3, SEED + seed + 5) * .5) * (1 - out**6).clip(0, 1))


def slope_of(height, kind):
    """The normal XY of a height in metres (green down, as the pictures of the ground)."""
    length, width, _ = KINDS[kind]; gy, gx = np.gradient(height, width / TEXELS, length / TEXELS); w = 1 / np.sqrt(1 + gx * gx + gy * gy); return np.dstack((-gx * w, -gy * w))


def ground(name, u, v, metres):
    """Colour (linear), height, normal XY and roughness of a picture of the ground, laid over the metres u, v."""
    bh, nra = (np.asarray(Image.open(valley_sheets.SHEETS / f"T_ValleyGround_{part}_{name}.png")) / 255. for part in ("BH", "NRA"))
    size = len(bh); step = max(1, int(round((u[0, 1] - u[0, 0]) / metres * size))); i, j = ((np.floor(c / metres * size).astype(int)) % size for c in (v, u))
    take = lambda p: gaussian_filter(p, (step * .5, step * .5, 0), mode="wrap")[i, j]
    bh = np.dstack((valley_sheets.linear(bh[..., :3]), bh[..., 3])); bh, nra = take(bh), take(nra); return bh[..., :3], bh[..., 3], nra[..., :2] * 2 - 1, nra[..., 2]


def picture(kind):
    """Colour (linear), opacity, normal XY, roughness."""
    u, v = grid(kind); flat = lambda value: np.full(u.shape, float(value))
    if kind == "Tyre":
        # Blocks of a coarse tread pressed into soft ground, worn off here and there.
        side = np.abs(v) - .85; row = u / .085 + np.abs(side) * 5.0; block = smoothstep(.10, .24, np.abs((row % 1) - .5)) * smoothstep(.012, .03, np.abs(np.abs(side) - .045)); inside = 1 - smoothstep(.115, .15, np.abs(side) + .02 * fractal(u / .3, v / .3, 4, SEED + 1501))
        left = smoothstep(-.35, .25, fractal(u / .9, v / .5, 4, SEED + 1500 + 1)); ends = smoothstep(0, 1.6, KINDS[kind].length / 2 - np.abs(u)); opacity = inside * ends * (.25 + .75 * left)
        colour, height, normal, rough = ground("Track", u, v, 3.0); press = inside * left; normal = normal * (1 - .6 * press[..., None]) + slope_of(gaussian_filter(-.022 * inside + .012 * block * press, 1.2), kind)
        return colour * (.80 - .22 * (1 - block) * press)[..., None], opacity * .85, normal, np.clip(rough + .03, 0, 1)
    if kind.startswith("Puddle"):
        seed = 1510 if kind == "PuddleA" else 1520; colour, height, normal, _ = ground("Track", u, v, 3.0)
        bed = gaussian_filter(patch(u, v, kind, 1.0, seed, .02), 8) + (gaussian_filter(height, 1.5) - .5) * -.34; water = smoothstep(.52, .60, bed); wet = smoothstep(.02, .50, bed + .06 * fractal(u / .25, v / .25, 3, SEED + seed + 9)); soil = colour * (1 - .55 * wet)[..., None]
        return soil * (1 - water)[..., None] + np.array((.058, .047, .032)) * water[..., None], np.maximum(wet * .92, water * .97), normal * (1 - water)[..., None] * (1 - .4 * wet)[..., None], (.85 - .45 * wet) * (1 - water) + .11 * water
    if kind == "Stones":
        colour, height, normal, rough = ground("Scree", u, v, 2.0); outline = patch(u, v, kind, .8, 1530, .20); stand = smoothstep(.0, .10, outline * .95 + height * .75 - .95)
        return colour * (.85 + .35 * height)[..., None], stand, normal * 1.1, rough
    if kind == "Leaves":
        raw = [valley_sheets.original("forest_leaves_04", k, m) for k, m in (("diff", "8e8bb44c218cf80224c90fd19eb21e12"), ("nor_dx", "0626b7b7db3da996a35ac7678df5cdd4"), ("disp", "4d36f558b5fcdc64e488b558ffc38309"))]; i, j = ((np.floor((c / 2.0) * 2048).astype(int)) % 2048 for c in (v, u))
        colour = valley_sheets.linear(raw[0][..., :3])[i, j]; normal = raw[1][..., :2][i, j] * 2 - 1; height = raw[2][..., 0]; low, high = np.percentile(height, (2, 98)); height = np.clip((height - low) / (high - low), 0, 1)[i, j]
        grey = (colour @ (.2126, .7152, .0722))[..., None]; colour = (grey + (colour - grey) * .75) * np.array((.80, .88, .80)); outline = patch(u, v, kind, .8, 1540, .15)
        return colour * .75, smoothstep(.0, .14, outline * .95 + height * .8 - 1.0) * .95, normal, flat(.78)
    if kind == "Grass":
        colour, height, normal, rough = ground("Meadow", u, v, 2.0); outline = patch(u, v, kind, 1.0, 1550, .15)
        return colour * (.80 + .4 * height)[..., None], smoothstep(.0, .22, outline * .95 + height * .6 - .72), normal, rough
    if kind == "Earth":
        colour, height, normal, rough = ground("Track", u, v, 3.0); outline = patch(u, v, kind, 1.0, 1560, .10)
        return colour * .88, smoothstep(.0, .35, outline * .95 + height * .5 - .62) * .92, normal, rough
    # Stain: water runs down the rock (U) in thin dark threads that widen and fade; lichen grows along them.
    threads = fractal(u / 9.0, v / .55, 5, SEED + 1570) * .6 + fractal(u / 14.0, v / 1.9, 4, SEED + 1575) * .8; ends = smoothstep(0, .30, .5 - np.abs(u) / KINDS[kind].length) * smoothstep(0, .25, .5 - np.abs(v) / KINDS[kind].width)
    lichen = smoothstep(-.3, .8, fractal(u / 1.6, v / .5, 6, SEED + 1580)) * .7; colour = np.array((.050, .046, .038)) * (1 - lichen[..., None]) + np.array((.105, .108, .050)) * lichen[..., None]
    return colour, smoothstep(.02, .55, threads) * ends * .62, np.zeros((*u.shape, 2)), flat(.80)


def pictures(preview):
    SHEETS.mkdir(parents=True, exist_ok=True); byte = lambda *parts: (np.clip(np.dstack(parts), 0, 1) * 255 + .5).astype(np.uint8); shown = []
    for kind in KINDS:
        colour, opacity, normal, rough = picture(kind); normal = np.clip(normal, -.95, .95)
        Image.fromarray(byte(valley_sheets.encoded(colour), opacity)).save(SHEETS / f"T_Decal{kind}_C.png"); Image.fromarray(byte(normal * .5 + .5, rough)).save(SHEETS / f"T_Decal{kind}_R.png")
        light = np.clip(normal @ np.array((-.45, -.45)) + .8, 0, 1.6)[..., None]; back = np.array((.168, .140, .102)); seen = (back * (1 - opacity[..., None]) + colour * opacity[..., None] * light) * 1.6
        shown.append(np.asarray(Image.fromarray(byte(valley_sheets.encoded(seen))).resize((480, 480), Image.LANCZOS))); print(kind, f"covers {opacity.mean():.2f}", flush=True)
    if preview:
        Image.fromarray(np.concatenate([np.concatenate(shown[i:i + 4], 1) for i in (0, 4)])).save(preview, quality=92)


# --- places ---------------------------------------------------------------------------------------------------------

class Laying:
    def __init__(self):
        self.land = valley_plants.Land(); self.rng = np.random.default_rng(SEED + 1600); self.sets = {k: [] for k in KINDS}; flight = valley_glide.Flight(); moments = [m for cut in flight.cuts for m in flight.moments(cut)]
        self.eyes = cKDTree(np.array([m.eye for m in moments])); self.stands = np.array([m.eye for cut in flight.cuts if cut.stands for m in flight.moments(cut)][:1])
        _, plants = valley_plants.read(); self.wood = cKDTree(np.concatenate([plants[k][:, :2] for k in ("FirA", "FirB", "BroadA", "SmallA") if len(plants[k])])); self.leafy = cKDTree(plants["BroadA"][:, :2])

    def near(self, xy, most):
        """Whether a camera of the glide comes this near, and how near."""
        z = self.land.ground.at(xy[:, 0], xy[:, 1]); d = self.eyes.query(np.column_stack((xy, z)))[0]; return d < most, d

    def add(self, kind, xy, way, scale, tint, strength, turn=None):
        """way: the direction of U on the map. The decal lies on the slope of the ground under it."""
        n = len(xy)
        if not n:
            return
        kind_ = KINDS[kind]; scale = np.broadcast_to(scale, n); g = self.land.ground; e = np.maximum(kind_.length * scale * .3, 1.0); x, y = xy.T
        up = np.column_stack((-(g.at(x + e, y) - g.at(x - e, y)) / (2 * e), -(g.at(x, y + e) - g.at(x, y - e)) / (2 * e), np.ones(n))); up /= np.linalg.norm(up, axis=1, keepdims=True)
        u = np.column_stack((way, np.zeros(n))); u -= (u * up).sum(1, keepdims=True) * up; u /= np.linalg.norm(u, axis=1, keepdims=True)
        # The decal looks along its X into the ground, U is its Z and V its Y.
        axes = np.stack((-up, np.cross(u, -up), u), -1); tint = np.broadcast_to(np.asarray(tint, float), (n, 3)); strength = np.broadcast_to(strength, n)
        size = np.column_stack((np.full(n, kind_.depth) * np.maximum(scale, .7), kind_.width / 2 * scale, kind_.length / 2 * scale))
        self.sets[kind].append(np.column_stack((x, y, g.at(x, y), quaternions(axes), size, tint, strength)).astype("<f4"))

    def road(self, line):
        """Everything on and beside one road. line: a place every 2 m or so."""
        rng = self.rng; line = line[:, :2]; along = np.concatenate(([0], np.cumsum(np.linalg.norm(np.diff(line, axis=0), axis=1)))); way = np.gradient(line, axis=0); way /= np.linalg.norm(way, axis=1, keepdims=True)
        turn = np.abs(np.gradient(np.unwrap(np.arctan2(way[:, 1], way[:, 0])), along)); at = lambda s: (np.column_stack([np.interp(s, along, line[:, k]) for k in (0, 1)]), np.column_stack([np.interp(s, along, way[:, k]) for k in (0, 1)]))

        def spots(step, most, chance=1.0):
            s = np.arange(0, along[-1], step) + rng.uniform(0, step, int(np.ceil(along[-1] / step)))[:len(np.arange(0, along[-1], step))]; s = s[(s < along[-1]) & (rng.random(len(s)) < chance)]; p, d = at(s); keep, _ = self.near(p, most); return s[keep], p[keep], d[keep]

        def aside(p, d, offset):
            return p + np.column_stack((-d[:, 1], d[:, 0])) * np.asarray(offset)[:, None]

        def turned(d, angle):
            c, s_ = np.cos(angle), np.sin(angle); return np.column_stack((d[:, 0] * c - d[:, 1] * s_, d[:, 0] * s_ + d[:, 1] * c))
        s, p, d = spots(6.5, NEAR, .85); n = len(s); sharp = np.interp(s, along, turn); size = np.where(sharp > .03, .6, rng.uniform(.8, 1.05, n))
        self.add("Tyre", aside(p, d, rng.normal(0, .22, n)), turned(d, rng.normal(0, .03, n)), size, (1, 1, 1), rng.uniform(.45, 1, n))
        # Water stands where the ground is damp: low over the lake and in the shade of the woods, in one of the ruts.
        s, p, d = spots(9.0, NEAR); damp = smoothstep(26, 4, self.land.ground.at(p[:, 0], p[:, 1]) - WATER) * .5 + smoothstep(14, 5, self.wood.query(p)[0]) * .4 + smoothstep(.1, .5, fractal(p[:, 0] / 60, p[:, 1] / 60, 3, SEED + 1610)) * .4; wet = rng.random(len(s)) < damp * .42; s, p, d = s[wet], p[wet], d[wet]
        n = len(s); offset = np.where(rng.random(n) < .5, -.85, .85) + rng.normal(0, .15, n); pick = rng.random(n) < .5
        for kind, part in (("PuddleA", pick), ("PuddleB", ~pick)):
            self.add(kind, aside(p, d, offset)[part], turned(d, rng.normal(0, .15, n))[part], rng.uniform(.5, 1.05, n)[part], (1, 1, 1), rng.uniform(.85, 1, n)[part])
        for side in (-1, 1):
            s, p, d = spots(4.2, NEAR, .8); n = len(s); self.add("Stones", aside(p, d, side * rng.uniform(1.5, 3.1, n)), turned(d, rng.uniform(0, 6.28, n)), rng.uniform(.5, 1.3, n), np.ones(3) * rng.uniform(.85, 1.15, (n, 1)), rng.uniform(.7, 1, n))
            s, p, d = spots(3.0, NEAR, .85); n = len(s); green = self.land.pick(self.land.weights, *aside(p, d, side * np.full(n, 11.0)).T)[:, 0] > .35; p, d = p[green], d[green]; n = len(p)
            self.add("Grass", aside(p, d, side * rng.normal(3.0, .35, n)), turned(d, rng.uniform(0, 6.28, n)), rng.uniform(.5, 1.35, n), (1, 1, 1), rng.uniform(.75, 1, n))
        s, p, d = spots(3.2, NEAR); shade = rng.random(len(s)) < smoothstep(16, 6, self.leafy.query(p)[0]) * .9; p, d = p[shade], d[shade]; n = len(p); self.add("Leaves", aside(p, d, rng.uniform(-3.4, 3.4, n)), turned(d, rng.uniform(0, 6.28, n)), rng.uniform(.6, 1.4, n), np.ones(3) * rng.uniform(.8, 1.15, (n, 1)), rng.uniform(.7, 1, n))

    def fields(self, roads):
        """Bare earth where the meadow is thin, near the cameras."""
        rng, land = self.rng, self.land; xy = valley_plants.scattered(rng, 13.0, (60, 60), (EXTENT - 60, EXTENT - 60)); x, y = xy.T; keep, _ = self.near(xy, 190.0); steep = np.hypot(*land.pick(land.slopes, x, y).T)
        chance = smoothstep(.0, .45, fractal(x / 55, y / 55, 3, SEED + 1620)) * (land.pick(land.weights, x, y)[:, 0] > .6) * (steep < .45) * (land.pick(land.shore, x, y) > 6) * .75; keep &= (rng.random(len(xy)) < chance) & (roads.query(xy)[0] > 6.5); xy = xy[keep]; n = len(xy); a = rng.uniform(0, 6.28, n)
        self.add("Earth", xy, np.column_stack((np.cos(a), np.sin(a))), rng.uniform(.4, 1.3, n), np.ones(3) * rng.uniform(.85, 1.1, (n, 1)), rng.uniform(.6, 1, n))

    def rocks(self):
        """Dark threads of water down the steep rock."""
        rng, land = self.rng, self.land; xy = valley_plants.scattered(rng, 15.0, (60, 60), (EXTENT - 60, EXTENT - 60)); x, y = xy.T; slope = land.pick(land.slopes, x, y); steep = np.hypot(*slope.T); keep, _ = self.near(xy, 420.0)
        keep &= (steep > .75) & (land.pick(land.weights, x, y)[:, 2] > .5) & (rng.random(len(xy)) < .55); xy, slope, steep = xy[keep], slope[keep], steep[keep]; self.add("Stain", xy, -slope / steep[:, None], rng.uniform(.5, 1.6, len(xy)), np.ones(3) * rng.uniform(.8, 1.3, (len(xy), 1)), rng.uniform(.5, 1, len(xy)))


def quaternions(axes):
    """xyzw of rotations whose columns are the axes."""
    m = axes; w = np.sqrt(np.maximum(0, 1 + m[:, 0, 0] + m[:, 1, 1] + m[:, 2, 2])) / 2; x = np.sqrt(np.maximum(0, 1 + m[:, 0, 0] - m[:, 1, 1] - m[:, 2, 2])) / 2; y = np.sqrt(np.maximum(0, 1 - m[:, 0, 0] + m[:, 1, 1] - m[:, 2, 2])) / 2; z = np.sqrt(np.maximum(0, 1 - m[:, 0, 0] - m[:, 1, 1] + m[:, 2, 2])) / 2
    q = np.column_stack((x, y, z, w)); most = q.argmax(1); r = np.arange(len(q)); a, b, c = m[:, 2, 1] - m[:, 1, 2], m[:, 0, 2] - m[:, 2, 0], m[:, 1, 0] - m[:, 0, 1]; d, e, f = m[:, 0, 1] + m[:, 1, 0], m[:, 0, 2] + m[:, 2, 0], m[:, 1, 2] + m[:, 2, 1]
    rows = np.stack((np.column_stack((4 * x * x, d, e, a)), np.column_stack((d, 4 * y * y, f, b)), np.column_stack((e, f, 4 * z * z, c)), np.column_stack((a, b, c, 4 * w * w))), 1)[r, most]; return rows / np.linalg.norm(rows, axis=1, keepdims=True)


def check(sets):
    """The middle of every decal lies on the ground, its box looks into it and holds the ground under its corners."""
    land = valley_plants.Land(); bad = 0
    for kind, d in sets.items():
        if not len(d):
            print(f"{kind:8s} none"); bad += 1; continue
        x, y, z, w = d[:, 3:7].T; into = np.column_stack((1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w))); v = np.column_stack((2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w))); u = np.column_stack((2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)))
        out = []
        for a, b in ((-.6, -.6), (-.6, .6), (.6, -.6), (.6, .6)):
            p = d[:, :3] + u * (a * d[:, 9])[:, None] + v * (b * d[:, 8])[:, None]; out.append(np.abs((land.ground.at(p[:, 0], p[:, 1]) - p[:, 2]) * into[:, 2]) / d[:, 7])
        out = np.max(out, 0); wrong = int((into[:, 2] > -.2).sum()); bad += wrong; print(f"{kind:8s} {len(d):6d}  corners outside the box {(out > 1).mean() * 100:5.1f}%  {'ok' if not wrong else f'{wrong} LOOK AWAY FROM THE GROUND'}")
    return bad == 0


def main():
    options = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter); options.add_argument("--pictures", action="store_true"); options.add_argument("--preview", type=pathlib.Path); options = options.parse_args()
    if options.pictures:
        return pictures(options.preview)
    laying = Laying(); lines = np.load(OUT / "roads.npz")
    for name in lines.files:
        laying.road(lines[name])
    laying.fields(laying.land.roads); laying.rocks(); sets = {k: np.concatenate(v) if v else np.zeros((0, 14), "<f4") for k, v in laying.sets.items()}
    (OUT / "valley.decals").write_bytes(struct.pack("<4sI32sI", b"RKVD", 1, laying.land.hash, len(sets)) + b"".join(struct.pack("<16sI", k.encode(), len(v)) for k, v in sets.items()) + b"".join(v.tobytes() for v in sets.values()))
    print(sum(map(len, sets.values())), "decals"); return 0 if check(sets) else 1


if __name__ == "__main__":
    raise SystemExit(main())
