"""Where everything grows in the valley: trees, bushes, flowers, reeds, ferns, stones and fallen trunks.

Every thing is set on the lowest of all the surfaces the terrain can show at its distance (valley_ground.py), measured at its middle
and round its foot, so nothing stands in the air at any level of detail. --check measures everything again from the written file.

    python valley_plants.py --keep <file>  # the same, but what an older valley.plants has stays at its place, set on the new ground,
                                           # and only what is missing comes in between. A new road moves no tree that way.
    python valley_plants.py            # reads Export/Valley/valley.ground, writes valley.plants, then checks them
    python valley_plants.py --check    # only checks
"""
import argparse
import functools
import pathlib
import struct
import sys
import time

import blake3
import numpy as np
from numba import njit
from scipy.spatial import cKDTree

import valley_glide
import valley_ground
from valley_land import EXTENT, SEED, WATER, fractal, smoothstep

HERE = pathlib.Path(__file__).resolve().parent
OUT = HERE.parent / "Export" / "Valley"
ROOT = 1.5
# kind: (reach of the foot at scale 1, how far the mesh goes under its origin, all levels of the terrain or only the full one)
# The things without "all" are drawn only where the terrain is at its full detail.
KINDS = {
    "FirA": (.35, ROOT, True), "FirB": (.35, ROOT, True), "BroadA": (1.6, ROOT, True), "SmallA": (.15, ROOT, True), "SaplingA": (.08, ROOT, True),
    "SaplingB": (.08, ROOT, True), "BushA": (.75, .55, True), "StoneA": (.9, .55, True), "StoneB": (.8, .35, True), "StoneC": (.8, .5, True), "StoneD": (.45, .0, True),
    "StoneE": (.8, .0, True), "StoneF": (.8, .2, True), "Log": (1.7, .3, True), "ReedA": (.5, .35, True), "ReedB": (.5, .35, True),
    "BloomA": (.95, .02, False), "BloomB": (.95, .02, False), "BloomC": (.95, .02, False), "FernA": (.9, .02, False),
}
TREES = ("FirA", "FirB", "BroadA", "SmallA", "SaplingA", "SaplingB")
SPACE = {"FirA": 2.3, "FirB": 2.1, "BroadA": 5.2, "SmallA": 1.5, "SaplingA": 1.4, "SaplingB": 1.1}      # metres of room round the trunk at scale 1
STONE_SINK = {"StoneA": .10, "StoneB": .10, "StoneC": .10, "StoneD": .16, "StoneE": .2, "StoneF": .25}
TILT = {"BushA": .5, "Log": 1., "BloomA": 1., "BloomB": 1., "BloomC": 1., "FernA": .9, **dict.fromkeys(STONE_SINK, .8)}      # how far a thing lies along the slope
SINK = {**STONE_SINK, "Log": .10, "FernA": .03}
ROADSIDE, ROADSIDE_TREES = 5.0, 8.0                    # metres from the middle of a road where nothing grows
DENSE_END = 1300.0                                      # metres from the flight where the woods get no more trees between the old ones
NEAR_FLIGHT = 700.0                                     # metres: from higher up nothing small is seen, so the flight there asks for no plants
MAX_DEPTH = 1.2                                         # how much deeper than the full ground a tree may stand


class Land:
    def __init__(self):
        self.height, self.weights, self.cell, raw = valley_ground.read_ground(OUT / "valley.ground"); self.hash = blake3.blake3(raw).digest(); self.roads = cKDTree(np.concatenate([v[:, :2] for v in np.load(OUT / "roads.npz").values()])); self.ground = valley_ground.Ground(self.height, self.cell); gy, gx = np.gradient(self.height, self.cell)
        self.slopes = np.stack((gx, gy), -1); near = self.height > WATER
        from scipy.ndimage import distance_transform_edt
        self.shore = np.where(near, distance_transform_edt(near), -distance_transform_edt(~near)) * self.cell                               # metres from the water, negative in it

    def pick(self, field, x, y):
        i, j = (np.clip(np.rint(v / self.cell).astype(int), 0, len(self.height) - 1) for v in (x, y)); return field[j, i]


def scattered(rng, step, low, high):
    """One point in every cell of a grid, somewhere in its cell."""
    nx, ny = (int((h - l) / step) for l, h in zip(low, high)); j, i = np.mgrid[0:ny, 0:nx]; p = np.stack((i.ravel(), j.ravel()), 1) + rng.random((nx * ny, 2)); return p * step + np.array(low)


@njit(cache=True)
def crowded(points, room, pairs, keep):
    for a, b in pairs:
        if keep[a] and keep[b] and (points[a, 0] - points[b, 0])**2 + (points[a, 1] - points[b, 1])**2 < (room[a] + room[b])**2:
            keep[b] = False


def apart(points, room, rank):
    """Keeps the points of the highest rank that have room beside each other."""
    order = np.argsort(-rank); points, room = points[order], room[order]; keep = np.ones(len(points), np.bool_)
    pairs = np.sort(cKDTree(points).query_pairs(2 * room.max(), output_type="ndarray"), 1); crowded(points, room, pairs[np.lexsort((pairs[:, 1], pairs[:, 0]))], keep); return order[keep]


class Planting:
    def __init__(self, land, flight):
        self.land, self.rng, self.sets = land, np.random.default_rng(SEED + 900), {k: [] for k in KINDS}
        steps = [m for cut in flight.cuts for m in flight.moments(cut)]; self.path, self.eyes = np.array([m.lifter for m in steps]), np.array([m.eye for m in steps])
        near = np.concatenate((self.path, self.eyes)); self.route = cKDTree(near[near[:, 2] < NEAR_FLIGHT][:, :2]); self.low = cKDTree(self.eyes)
        side = np.arange(0, EXTENT + 1, 24.); gx, gy = np.meshgrid(side, side); self.reach = self.route.query(np.stack((gx.ravel(), gy.ravel()), 1))[0].reshape(gx.shape)
        self.seat = flight.named("Roadside").camera[0]    # the camera that stands beside the road

    def add(self, kind, xy, scale, tilt, turn=None, sink=0.):
        """tilt: 0 stands upright, 1 lies along the slope."""
        n = len(xy)
        if not n:
            return np.zeros(0, bool)
        reach, _, every = KINDS[kind]; scale = np.broadcast_to(scale, n); turn = self.rng.random(n) * 2 * np.pi if turn is None else np.broadcast_to(turn, n); g = self.land.ground
        around = np.linspace(0, 2 * np.pi, 8, endpoint=False); foot = np.concatenate((np.zeros((1, 2)), np.stack((np.cos(around), np.sin(around)), 1), .55 * np.stack((np.cos(around), np.sin(around)), 1)))
        spread = reach * scale[:, None, None] * foot; e = .6 * np.maximum(reach * scale, .4)
        slope = np.stack((g.at(xy[:, 0] + e, xy[:, 1]) - g.at(xy[:, 0] - e, xy[:, 1]), g.at(xy[:, 0], xy[:, 1] + e) - g.at(xy[:, 0], xy[:, 1] - e)), 1) / (2 * e)[:, None] * tilt
        x, y = xy[:, :1] + spread[..., 0], xy[:, 1:] + spread[..., 1]; plane = (spread * slope[:, None]).sum(-1)
        lowest = np.min([(g.at(x, y, s) - plane).min(1) for s in range(len(g.surfaces) if every else 1)], 0); full = (g.at(x, y) - plane).max(1)
        fine = full - lowest < (MAX_DEPTH if kind in TREES else .8 * scale if kind.startswith("Stone") or kind == "Log" else .5 if kind.startswith("Bush") else .22)
        fine &= self.land.roads.query(xy)[0] > (ROADSIDE_TREES if kind in TREES else ROADSIDE)
        if kind in TREES or kind == "BushA":              # nothing tall near the lifter or a camera
            top = lowest + {"BroadA": 20, "SmallA": 5, "BushA": 1.3}.get(kind, 26) * scale; far, at = cKDTree(np.concatenate((self.path, self.eyes))).query(np.stack((xy[:, 0], xy[:, 1], top), 1)); fine &= far > 25
        normal = np.stack((-slope[:, 0], -slope[:, 1], np.ones(n)), 1); normal /= np.linalg.norm(normal, axis=1, keepdims=True)
        # The turn round the thing's own axis, then the shortest turn of up to the normal.
        half = turn / 2; spin = np.stack((np.zeros(n), np.zeros(n), np.sin(half), np.cos(half)), 1); lean = np.stack((-normal[:, 1], normal[:, 0], np.zeros(n), 1 + normal[:, 2]), 1); lean /= np.linalg.norm(lean, axis=1, keepdims=True)
        ax, ay, az, aw = lean.T; bx, by, bz, bw = spin.T
        q = np.stack((aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx, aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz), 1)
        self.sets[kind].append(np.concatenate((xy, (lowest - sink * scale)[:, None], q, scale[:, None]), 1)[fine].astype(np.float32)); return fine

    def forest(self):
        land, rng = self.land, self.rng; xy = scattered(rng, 4.6, (60, 60), (EXTENT - 60, EXTENT - 60)); x, y = xy.T; z = land.pick(land.height, x, y); slope = land.pick(land.slopes, x, y); steep = np.hypot(*slope.T)
        grass = land.pick(land.weights, x, y)[:, 0]; shore = land.pick(land.shore, x, y); up = z - WATER; away = self.route.query(xy)[0]
        big, small = fractal(x / 520, y / 520, 3, SEED + 910), fractal(x / 90, y / 90, 3, SEED + 914); shade = np.clip((-slope[:, 0] * .616 - slope[:, 1] * .788) * -1, -.6, .6)      # the side away from the sun holds water
        want = big * .8 + small * .35 + shade * .45 - up / 420 + .42 - .35 * smoothstep(.5, .85, steep)
        woods = smoothstep(.0, .35, want) * smoothstep(.35, .75, grass) * (steep < .78) * smoothstep(7, 16, shore)
        lone = .05 * smoothstep(.5, .9, grass) * (steep < .7) * (up < 420) * (shore > 8); chance = np.maximum(woods * (.95 - .45 * smoothstep(900, 2200, away)), lone)
        here = rng.random(len(xy)) < chance; xy, woods, up, shore, away = xy[here], woods[here], up[here], shore[here], away[here]; x, y = xy.T; n = len(xy)
        leafy = smoothstep(-.05, .4, fractal(x / 260, y / 260, 3, SEED + 920)) * (1 - smoothstep(60, 170, up)); edge = 1 - smoothstep(.35, .9, woods); roll = rng.random(n); kind = np.full(n, "FirA", object)
        kind[rng.random(n) < .5] = "FirB"; young = roll < .10 + .32 * edge; kind[young] = np.where(rng.random(young.sum()) < .5, "SaplingA", "SaplingB"); kind[~young & (rng.random(n) < leafy * .55)] = "BroadA"
        kind[~young & (rng.random(n) < edge * .45 * (up < 200))] = "SmallA"; tall = fractal(x / 60, y / 60, 2, SEED + 924) * .16
        scale = np.clip(np.select([kind == "BroadA", kind == "SmallA", young], [rng.uniform(.62, 1.05, n), rng.uniform(1.0, 1.9, n), rng.uniform(.45, 1.1, n)], rng.uniform(.78, 1.2, n) + tall) * (1 - .3 * smoothstep(220, 480, up)), .35, 1.9)
        front = np.hypot(x - self.seat[0], y - self.seat[1]); clear = front > 16
        room = np.array([SPACE[k] for k in kind]) * scale; keep = apart(xy, room, (kind == "BroadA") * 1. + (~young) * .5 + rng.random(n)); keep = keep[clear[keep]]; self.trunks = []
        for k in TREES:
            m = keep[kind[keep] == k]; fine = self.add(k, xy[m], scale[m], 0.); self.trunks.append(xy[m][fine])
        self.trunks = np.concatenate(self.trunks); self.wood = cKDTree(self.trunks)

    def around(self, step, most):
        """One point in every cell of a grid within most metres of the flight, and how far away it is. A coarse map tells first where to look."""
        xy = scattered(self.rng, step, (60, 60), (EXTENT - 60, EXTENT - 60)); i, j = np.rint(xy.T / 24.).astype(int); xy = xy[self.reach[j, i] < most + 18]; away = self.route.query(xy)[0]; return xy[away < most], away[away < most]

    def keep(self, old):
        """Sets what an older file planted on this ground, where it was. What stands on a new road or in the way of the flight goes."""
        gone = 0; self.trunks = []; self.rooms = []
        for kind, items in old.items():
            fine = self.add(kind, items[:, :2], items[:, 7], TILT.get(kind, 0.), 2 * np.arctan2(items[:, 5], items[:, 6]), SINK.get(kind, 0.)); gone += (~fine).sum()
            if kind in TREES:
                self.trunks.append(items[fine, :2]); self.rooms.append(SPACE[kind] * items[fine, 7])
        self.trunks = np.concatenate(self.trunks); self.rooms = np.concatenate(self.rooms); self.wood = cKDTree(self.trunks); print(gone, "of the old ones have no place any more")

    def between(self):
        """More trees between the ones that stand, where the flight passes: full woods, groups of trees on the open slopes, young ones round them."""
        land, rng = self.land, self.rng; xy, away = self.around(3.6, DENSE_END)
        x, y = xy.T; z = land.pick(land.height, x, y); slope = land.pick(land.slopes, x, y); steep = np.hypot(*slope.T); grass = land.pick(land.weights, x, y)[:, 0]; shore = land.pick(land.shore, x, y); up = z - WATER
        shade = np.clip(slope[:, 0] * .616 + slope[:, 1] * .788, -.6, .6); want = fractal(x / 520, y / 520, 3, SEED + 910) * .8 + fractal(x / 90, y / 90, 3, SEED + 914) * .35 + shade * .45 - up / 460 + .60 - .35 * smoothstep(.6, .95, steep)
        woods = smoothstep(.0, .35, want); groups = smoothstep(.16, .46, fractal(x / 38, y / 38, 3, SEED + 916)) * smoothstep(520, 330, up)
        chance = np.maximum(woods * .72, groups * .50) * smoothstep(.35, .75, grass) * (steep < .85) * smoothstep(6, 14, shore) * smoothstep(DENSE_END, DENSE_END * .30, away)
        m = rng.random(len(xy)) < chance; xy, woods, up, z = xy[m], woods[m], up[m], z[m]; x, y = xy.T; n = len(xy); roll = rng.random(n); leafy = smoothstep(-.05, .4, fractal(x / 260, y / 260, 3, SEED + 920)) * (1 - smoothstep(60, 170, up))
        edge = 1 - smoothstep(.35, .9, woods); kind = np.where(rng.random(n) < .5, "FirA", "FirB").astype(object); young = roll < .28 + .25 * edge; kind[young] = np.where(rng.random(young.sum()) < .5, "SaplingA", "SaplingB")
        kind[~young & (rng.random(n) < leafy * .45)] = "BroadA"; kind[~young & (rng.random(n) < edge * .35 * (up < 200))] = "SmallA"
        scale = np.clip(np.select([kind == "BroadA", kind == "SmallA", young], [rng.uniform(.55, .95, n), rng.uniform(.9, 1.8, n), rng.uniform(.4, 1.1, n)], rng.uniform(.62, 1.12, n)) * (1 - .3 * smoothstep(220, 480, up)), .35, 1.9)
        room = np.array([SPACE[k] for k in kind]) * scale * .8; old = len(self.trunks); keep = apart(np.concatenate((self.trunks, xy)), np.concatenate((self.rooms * .8, room)), np.concatenate((np.full(old, 9.), (~young) * .5 + rng.random(n))))
        keep = keep[keep >= old] - old; keep = keep[np.hypot(x[keep] - self.seat[0], y[keep] - self.seat[1]) > 16]; trunks = [self.trunks]
        for k in TREES:
            m = keep[kind[keep] == k]; fine = self.add(k, xy[m], scale[m], 0.); trunks.append(xy[m][fine])
        print(sum(map(len, trunks)) - old, "trees between the old ones"); self.trunks = np.concatenate(trunks); self.wood = cKDTree(self.trunks)

    def undergrowth(self):
        """Bushes along the edges of the woods and beside the roads, ferns under the trees, flowers in drifts along the road."""
        land, rng = self.land, self.rng; xy, _ = self.around(3.6, 480.); x, y = xy.T; grass = land.pick(land.weights, x, y)[:, 0]; shore = land.pick(land.shore, x, y); steep = np.hypot(*land.pick(land.slopes, x, y).T)
        near = self.wood.query(xy)[0]; road = land.roads.query(xy)[0]; patch = fractal(x / 24, y / 24, 3, SEED + 932); side = smoothstep(18, 8, road) * smoothstep(5.8, 7.5, road); rim = smoothstep(1.2, 2.2, near) * smoothstep(13, 5, near)
        chance = smoothstep(-.05, .40, patch) * smoothstep(.40, .75, grass) * (steep < .85) * (shore > 4) * np.maximum(np.maximum(rim * .55, side * .40), .07) * (np.hypot(x - self.seat[0], y - self.seat[1]) > 13); bushes = np.concatenate([v[:, :2] for v in self.sets["BushA"]])
        chance *= cKDTree(bushes).query(xy)[0] > 1.3; m = rng.random(len(xy)) < chance; self.add("BushA", xy[m], rng.uniform(.5, 1.5, m.sum()), .5)
        xy, _ = self.around(2.0, 170.); x, y = xy.T; low = land.pick(land.height, x, y); eyes = self.low.query(np.column_stack((x, y, low)))[0]; xy = xy[eyes < 120]
        x, y = xy.T; near = self.wood.query(xy)[0]; shore = land.pick(land.shore, x, y); grass = land.pick(land.weights, x, y)[:, 0]; road = land.roads.query(xy)[0]; far = np.hypot(x - self.seat[0], y - self.seat[1]) > 62
        m = (rng.random(len(xy)) < .42 * smoothstep(7, 2, near) * smoothstep(-.1, .4, fractal(x / 12, y / 12, 3, SEED + 966)) * (near > .7) * (shore > 7)) & far; self.add("FernA", xy[m], rng.uniform(.7, 1.4, m.sum()), .9)
        m = (rng.random(len(xy)) < .8 * smoothstep(14, 7, road) * (road > 5.2) * smoothstep(-.05, .35, fractal(x / 17, y / 17, 3, SEED + 968)) * smoothstep(.15, .5, grass) * (near > 1.5) * (shore > 1)) & far; xy = xy[m]; tone = fractal(*(xy.T / 14), 2, SEED + 964) + rng.normal(0, .22, len(xy)); size = rng.uniform(.8, 1.4, len(xy))
        for kind, part in (("BloomA", tone > .12), ("BloomC", np.abs(tone) <= .12), ("BloomB", tone < -.12)):
            self.add(kind, xy[part], size[part], 1.)

    def bushes(self):
        land, rng = self.land, self.rng; xy = scattered(rng, 5., (60, 60), (EXTENT - 60, EXTENT - 60)); xy = xy[self.route.query(xy)[0] < 700]; x, y = xy.T; grass = land.pick(land.weights, x, y)[:, 0]; shore = land.pick(land.shore, x, y)
        steep = np.hypot(*land.pick(land.slopes, x, y).T); near = self.wood.query(xy)[0]; patch = fractal(x / 45, y / 45, 3, SEED + 930)
        chance = smoothstep(.05, .5, patch) * smoothstep(.45, .8, grass) * (steep < .8) * (shore > 4) * np.where(near < 9, .5, .16) * (near > 1.2) * (np.hypot(x - self.seat[0], y - self.seat[1]) > 13)
        m = rng.random(len(xy)) < chance; self.add("BushA", xy[m], rng.uniform(.7, 1.6, m.sum()), .5)

    def shores(self):
        """Reeds in the shallow water and on the edge, stones and fallen trunks on the shore."""
        land, rng = self.land, self.rng; line = np.argwhere(np.abs(land.shore) < 14)[:, ::-1] * land.cell
        line = line[self.route.query(line.astype(float))[0] < 650]; xy = np.repeat(line, 12, 0) + rng.uniform(-2, 2, (len(line) * 12, 2)); x, y = xy.T; g = land.ground; deep = WATER - g.at(x, y); seat = xy - self.seat[:2]; from_seat = np.hypot(*seat.T)
        beds = fractal(x / 34, y / 34, 3, SEED + 940); view = smoothstep(9, 24, from_seat)
        m = rng.random(len(xy)) < smoothstep(.05, .45, beds) * smoothstep(-.35, -.05, deep) * (1 - smoothstep(.35, .7, deep)) * .55 * view
        half = rng.random(len(xy)) < .5
        for kind, part in (("ReedA", m & half), ("ReedB", m & ~half)):
            self.add(kind, xy[part], rng.uniform(.75, 1.15, part.sum()), 0.)
        heaps = fractal(x / 22, y / 22, 3, SEED + 944); kinds = list(STONE_SINK); m = np.flatnonzero((rng.random(len(xy)) < .045 * smoothstep(-.1, .5, heaps) * smoothstep(-1.6, -.4, deep) * (1 - smoothstep(.5, 1.1, deep))) & (from_seat > 3.2))
        size = np.exp(rng.normal(-1.25, .55, len(m))).clip(.1, 1.1); which = rng.integers(0, 6, len(m))
        for i, kind in enumerate(kinds):
            s = which == i; self.add(kind, xy[m[s]], size[s], .8, sink=STONE_SINK[kind])
        m = np.flatnonzero((rng.random(len(xy)) < .0011) & (deep > -.9) & (deep < .25) & (from_seat > 7)); self.add("Log", xy[m], rng.uniform(.8, 1.7, len(m)), 1., sink=.10)

    def slopes(self):
        """Stones that came down the steep sides, where the flight passes near."""
        land, rng = self.land, self.rng; xy = scattered(rng, 7., (60, 60), (EXTENT - 60, EXTENT - 60)); xy = xy[self.route.query(xy)[0] < 600]; x, y = xy.T; scree = land.pick(land.weights, x, y)[:, 1]
        steep = np.hypot(*land.pick(land.slopes, x, y).T); heaps = fractal(x / 60, y / 60, 3, SEED + 950); m = np.flatnonzero((rng.random(len(xy)) < .22 * smoothstep(.4, .9, scree) * smoothstep(-.1, .5, heaps) * (steep > .2) * (steep < .85)) & (land.pick(land.shore, x, y) > 14))
        size = np.exp(rng.normal(-.55, .55, len(m))).clip(.2, 2.); which = rng.integers(0, 6, len(m))
        for i, kind in enumerate(STONE_SINK):
            s = which == i; self.add(kind, xy[m[s]], size[s], .8, sink=STONE_SINK[kind])

    def meadow(self):
        """Flowers and ferns: thick round the camera beside the road, in drifts along the water the flight follows."""
        land, rng = self.land, self.rng; seat = self.seat[:2]; near = scattered(rng, 1.05, seat - 62, seat + 62); far = scattered(rng, 3., (60, 60), (EXTENT - 60, EXTENT - 60)); far = far[self.route.query(far)[0] < 260]
        for xy, thick in ((near, True), (far, False)):
            x, y = xy.T; d = np.hypot(*(xy - seat).T); shore = land.pick(land.shore, x, y); grass = land.pick(land.weights, x, y)[:, 0]; drift = fractal(x / (9 if thick else 26), y / (9 if thick else 26), 3, SEED + 960); wood = self.wood.query(xy)[0]
            dry = land.ground.at(x, y) - WATER; chance = smoothstep(.35, .75, dry) * smoothstep(1.2, 2.2, wood) * (smoothstep(-.45, .15, drift) * (1 - smoothstep(18, 60, d)) if thick else .5 * smoothstep(.05, .5, drift) * smoothstep(.6, .9, grass) * (1 - smoothstep(40, 130, shore)) * (d > 40))
            m = np.flatnonzero((rng.random(len(xy)) < chance) & (d > 1.1)); tone = fractal(x[m] / 14, y[m] / 14, 2, SEED + 964) + rng.normal(0, .22, len(m)); size = rng.uniform(.8, 1.25, len(m)) * (1 if thick else 1.25)
            for kind, part in (("BloomA", tone > .12), ("BloomC", np.abs(tone) <= .12), ("BloomB", tone < -.12)):
                self.add(kind, xy[m[part]], size[part], 1.)
        xy = scattered(rng, 1.7, seat - 110, seat + 110); d = np.hypot(*(xy - seat).T); m = (rng.random(len(xy)) < .5 * (1 - smoothstep(1.5, 6, self.wood.query(xy)[0]))) & (land.pick(land.shore, *xy.T) > 9) & (d > 3); self.add("FernA", xy[m], rng.uniform(.7, 1.25, m.sum()), .9)


def write(land, planting):
    parts = [(k, np.concatenate(v) if v else np.zeros((0, 8), np.float32)) for k, v in planting.sets.items()]
    (OUT / "valley.plants").write_bytes(struct.pack("<4sI32sI", b"RKVP", 2, land.hash, len(parts)) + b"".join(struct.pack("<16sI", k.encode(), len(v)) for k, v in parts) + b"".join(v.astype("<f4").tobytes() for _, v in parts))


def read(path=None):
    raw = (path or OUT / "valley.plants").read_bytes(); magic, version, ground, count = struct.unpack_from("<4sI32sI", raw); assert magic == b"RKVP" and version == 2; at = 44 + 20 * count; result = {}
    for i in range(count):
        name, n = struct.unpack_from("<16sI", raw, 44 + 20 * i); result[name.rstrip(b"\0").decode()] = np.frombuffer(raw, "<f4", n * 8, at).reshape(-1, 8).astype(np.float64); at += n * 32
    assert at == len(raw); return ground, result


def check():
    """Measures the gap under the foot of everything, from the written files, on finer rings than the planting used."""
    height, _, cell, raw = valley_ground.read_ground(OUT / "valley.ground"); ground = valley_ground.Ground(height, cell); planted_on, sets = read(); good = planted_on == blake3.blake3(raw).digest(); total = 0
    if not good:
        print("valley.plants was made for another valley.ground")
    roads = cKDTree(np.concatenate([v[:, :2] for v in np.load(OUT / "roads.npz").values()]))
    around = np.linspace(0, 2 * np.pi, 20, endpoint=False) + .07; ring = np.stack((np.cos(around), np.sin(around), 0 * around), 1); foot = np.concatenate([[(0, 0, 0)], ring, ring * .7, ring * .35])
    for kind, items in sets.items():
        reach, depth, every = KINDS[kind]; blocked = (roads.query(items[:, :2])[0] < ROADSIDE).sum() if len(items) else 0; worst, count, deepest = -1e9, 0, 0.; total += len(items)
        for start in range(0, len(items), 20000):
            p = items[start:start + 20000]; u, w = p[:, None, 3:6], p[:, None, 6:7]; v = foot[None] * (reach * p[:, 7])[:, None, None] - np.array((0, 0, 1.)) * (depth * p[:, 7])[:, None, None]
            v = np.broadcast_to(v, (len(p), len(foot), 3)); t = 2 * np.cross(np.broadcast_to(u, v.shape), v); v = v + w * t + np.cross(np.broadcast_to(u, v.shape), t) + p[:, None, :3]
            gap = np.max([v[..., 2] - ground.at(v[..., 0], v[..., 1], s) for s in range(len(ground.surfaces) if every else 1)], 0).max(1); worst = max(worst, gap.max()); count += (gap > .035).sum(); deepest = max(deepest, (ground.at(p[:, 0], p[:, 1]) - p[:, 2]).max())
        ok = count == 0 and blocked == 0; good &= ok; print(f"{kind:9s} {len(items):7d}  highest foot {worst * 100:7.1f} cm over the ground, deepest {deepest:5.2f} m  {'ok' if ok else f'{count} IN THE AIR, {blocked} ON A ROAD'}")
    print(total, "things,", "nothing in the air or on a road" if good else "SOMETHING IS WRONG"); return good


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter); parser.add_argument("--check", action="store_true"); parser.add_argument("--keep", type=pathlib.Path, help="an older valley.plants whose things stay where they are"); args = parser.parse_args()
    if not args.check:
        started = time.time(); old = read(args.keep)[1] if args.keep else None; land = Land(); planting = Planting(land, valley_glide.Flight())
        for step in (functools.partial(planting.keep, old), planting.between, planting.undergrowth) if old else (planting.forest, planting.bushes, planting.shores, planting.slopes, planting.meadow):
            step(); print(f"{getattr(step, '__name__', 'keep')} {time.time() - started:.0f} s", flush=True)
        write(land, planting)
    sys.exit(0 if check() else 1)
