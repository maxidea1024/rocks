"""The gravel roads of the valley: where they run, how high, and the control points of the terrain splines that make them.

The engine shapes and paints the ground from these splines (ValleyShowcase, TerrainSplineEdit). Here the ways are only chosen: a road
along the lake that keeps its distance from the water, a road up the side valley with a limited grade, and hairpins up to the shoulder.

    python valley_roads.py                    # writes Export/Valley/valley.land and valley.roads and prints lengths, grades, cuts and fills
    python valley_roads.py --sheet <file>     # also draws the glide over a rough copy of the shaped land (a sketch, not the engine)
"""
import argparse
import heapq
import pathlib
import struct

import numpy as np
from numba import njit
from PIL import Image, ImageDraw
from scipy.interpolate import splev, splprep
from scipy.ndimage import distance_transform_edt, gaussian_filter, gaussian_filter1d
from scipy.spatial import cKDTree

import valley_ground
import valley_preview
from valley_preview import at

OUT = pathlib.Path(__file__).resolve().parent.parent / "Export" / "Valley"
WATER = 14.0
STEPS = np.array([(3, 0), (3, 1), (2, 2), (1, 3), (0, 3), (-1, 3), (-2, 2), (-3, 1), (-3, 0), (-3, -1), (-2, -2), (-1, -3), (0, -3), (1, -3), (2, -2), (3, -1)])
SHELF, SIDE, TRACK, VERGE = 9.0, 9.0, 2.6, 4.5     # metres: half the level shelf, the least slope beside it, half the gravel, its soft edge
WIDEST = 24.0                                      # metres: the widest slope beside the shelf (ValleyRoadSplines.cpp SideFalloff)
APART, STRIP, LOOSE, BEND = 30.0, 7.0, 20.0, 14.0  # metres: roads closer than this share a height, strips closer than this overlap, an open end sinks back over this, the tightest bend
SHAPE, ROAD, FENCE = 0, 1, 2                       # what a segment makes: ground only, ground and the strip, a fence only
NEAR_EYE = 350.0                                   # metres: the strip is drawn no farther than this (M_ValleyTrack)
MAGIC, VERSION = b"RKVR", 2
RAIL, PIECE = 5.7, 6.0                               # metres: the fence stands this far from the middle of the road; one piece of it
# Where the flight sees the shore beside a road from near: the road and the metres along it. A fence with no end would look like a wall.
FENCES = (("Lake", 664, 916), ("Lake", 3640, 3880), ("Lake", 3950, 4250), ("North", 1620, 1860), ("North", 2010, 2210))


@njit(cache=True)
def search(height, steep, shore, steps, size, sx, sy, gx, gy, grade, near, facing):
    """The cheapest way over cells x 16 headings: long, steep, turning and climbing steps cost more."""
    n = height.shape[0]; dist = np.full(n * n * 16, 1e18); prev = np.full(n * n * 16, -1, np.int64); heap = [(0., np.int64(0)) for _ in range(0)]; end = np.int64(-1)
    for k in range(16):
        if (facing[0] * steps[k, 0] + facing[1] * steps[k, 1]) < .9 * np.hypot(steps[k, 0], steps[k, 1]) * np.hypot(facing[0], facing[1]):
            continue
        s = np.int64((sy * n + sx) * 16 + k); dist[s] = 0; heapq.heappush(heap, (0., s))
    while heap:
        _, s = heapq.heappop(heap); k = s % 16; cell = s // 16; x = cell % n; y = cell // n; g = dist[s]
        if abs(x - gx) <= 2 and abs(y - gy) <= 2:
            end = s; break
        for t in range(-2, 3):
            q = (k + t) % 16; i = x + steps[q, 0]; j = y + steps[q, 1]
            if i < 2 or j < 2 or i >= n - 2 or j >= n - 2 or shore[j, i] < near:
                continue
            length = np.hypot(steps[q, 0], steps[q, 1]) * size; climb = abs(height[j, i] - height[y, x]) / length
            cost = length * (1. + 1.2 * steep[j, i]**2 + .25 * abs(t)**1.5 + .15 * (climb / grade)**2 + 400 * max(0., climb - grade)); v = np.int64((j * n + i) * 16 + q)
            if g + cost < dist[v] - 1e-9:
                dist[v] = g + cost; prev[v] = s; heapq.heappush(heap, (g + cost + .95 * np.hypot(i - gx, j - gy) * size, v))
    out = [(0., 0.)]; out.pop()
    while end >= 0:
        out.append((end // 16 % n * size, end // 16 // n * size)); end = prev[end]
    return out[::-1]


class Roads:
    def __init__(self):
        self.height, self.weights, self.cell = valley_preview.load(); self.broad = gaussian_filter(self.height, 1.5); self.shore = (distance_transform_edt(self.height > WATER) * self.cell).astype(np.float32)
        self.calm = gaussian_filter(self.shore, 6.); self.flat = gaussian_filter(self.height, 3.); gy, gx = np.gradient(self.flat, self.cell); self.gx, self.gy = gx.astype(np.float32), gy.astype(np.float32)

    def pick(self, field, p):
        return np.array([at(field, x / self.cell, y / self.cell) for x, y in np.atleast_2d(p)])

    def way(self, points, grade, near, facing=(0., 0.)):
        """The cheapest way through the points. It leaves the first one towards facing (any way when it is zero)."""
        low = self.broad[::2, ::2].astype(np.float64); size = self.cell * 2; steep = np.hypot(*np.gradient(low, size)); whole = []
        for a, b in zip(points[:-1], points[1:]):
            part = search(low, steep, self.shore[::2, ::2], STEPS, size, *[int(round(v / size)) for v in (*a, *b)], grade, near, np.array(facing, float))
            assert len(part) > 1, f"no way from {a} to {b}"; whole += part if not whole else part[1:]; facing = np.array(whole[-1]) - whole[-4]    # the next part goes on the same way
        return np.array(whole)

    def beside(self, start, end, apart, step=8.):
        """Along the water, this far from it (metres by the way from the start). Bays smaller than the road would follow are cut."""
        p = np.array(start, float); out = [p.copy()]; gy, gx = np.gradient(self.calm, self.cell); gx, gy = gx.astype(np.float32), gy.astype(np.float32)
        for i in range(2000):
            g = np.array((at(gx, *(p / self.cell)), at(gy, *(p / self.cell)))); g /= np.linalg.norm(g); along = np.array((-g[1], g[0])); along *= np.sign(along @ (np.array(end) - np.array(start)))
            wanted = np.interp(i * step, *np.array(apart).T) if np.ndim(apart) else apart; d = along + g * np.clip((wanted - at(self.calm, *(p / self.cell))) / 30, -.5, .5); p = p + d / np.linalg.norm(d) * step; out.append(p.copy())
            if np.hypot(*(p - end)) < 1.5 * step or (p - end) @ (np.array(end) - np.array(start)) > 0:
                break
        return np.array(out)

    def hairpins(self, start, side, grade, west, east, top, radius, step=5.):
        """Climbs at one grade, to one side and then the other between the lines west and east (x by y), up to the height top."""
        p = np.array(start, float); out = [p.copy()]; since = 0
        for _ in range(4000):
            g = np.array((at(self.gx, *(p / self.cell)), at(self.gy, *(p / self.cell)))); m = np.hypot(*g); u = g / max(m, 1e-6); a = np.arccos(np.clip(grade / max(m, grade), 0, 1)) * side
            d = np.array((u[0] * np.cos(a) - u[1] * np.sin(a), u[0] * np.sin(a) + u[1] * np.cos(a))); p = p + d * step; out.append(p.copy()); since += 1; high = at(self.flat, *(p / self.cell)) > top
            if since * step > 90 and (d[0] > 0 and p[0] > np.interp(p[1], *east) or d[0] < 0 and p[0] < np.interp(p[1], *west)):
                if high and d[0] > 0:
                    break
                level = d - u * (d @ u); level = level / np.linalg.norm(level) if np.linalg.norm(level) > .05 else np.array((-u[1], u[0])) * side
                out += [p + u * radius * (1 - np.cos(t)) + level * radius * np.sin(t) for t in np.linspace(0, np.pi, 13)[1:]]; p = out[-1].copy(); side = -side; since = 0
        return np.array(out)

    def line(self, way, smooth, grade, main=None):
        """A smooth line through the way, a point every 2 m, with a height that follows the ground but never climbs more than grade.
        A branch keeps the height of its main road until they are APART: the engine blends the ground of one over the other."""
        way = way[np.append(True, np.hypot(*np.diff(way, axis=0).T) > .5)]; long = np.append(0, np.cumsum(np.hypot(*np.diff(way, axis=0).T))); weight = np.ones(len(way)); weight[[0, -1]] = 50; weight[1:4] = 50 if main is not None else 1
        tck, _ = splprep(way.T, u=long, w=weight, s=len(way) * smooth**2); fine = np.array(splev(np.arange(0, long[-1], .5), tck)).T
        for _ in range(300):                              # ease the bends no lorry could take
            d = np.diff(fine, axis=0); f = np.hypot(*d.T); bend = np.abs(np.diff(np.unwrap(np.arctan2(d[:, 1], d[:, 0])))) / f[1:]; tight = np.append(np.append(0., bend > 1 / BEND), 0.)
            if not tight.any():
                break
            ease = np.clip(gaussian_filter1d(tight, 14) * 40, 0, 1)[:, None]; ease[:40 if main is not None else 1] = 0; ease[-1] = 0; fine = fine * (1 - ease) + gaussian_filter1d(fine, 6, axis=0, mode="nearest") * ease
        s = np.append(0, np.cumsum(np.hypot(*np.diff(fine, axis=0).T)))
        at_m = np.linspace(0, s[-1], int(s[-1] / 2) + 1); xy = np.stack([np.interp(at_m, s, fine[:, i]) for i in (0, 1)], 1); step = at_m[1]; ground = self.pick(self.height, xy); z = gaussian_filter1d(ground, 12, mode="nearest")
        held = np.zeros(len(xy), bool)
        if main is not None:
            far, near = cKDTree(main[:, :2]).query(xy); held[:np.argmax(far > APART)] = True; level = main[near, 2]; z[held] = level[held]
        for _ in range(4000):                             # pull apart what is too steep, half up and half down
            d = np.diff(z); over = np.sign(d) * np.maximum(np.abs(d) - grade * step, 0)
            if np.abs(over).max() < 1e-3:
                break
            z[:-1] += over * .5; z[1:] -= over * .5
            if main is not None:
                z[held] = level[held]
        z = gaussian_filter1d(z, 5, mode="nearest")
        if main is not None:                               # what is left of the difference at the end of the shared stretch fades over 60 m
            last = int(np.argmin(held)) - 1; miss = np.where(held, level - z, (level - z)[last]); z += miss * np.clip(1 - (np.arange(len(z)) - last) * step / 60, 0, 1)
        return np.column_stack((xy, z)), ground

    def points(self, line, keep=()):
        """Control points: close together in the bends, far apart on the straights, and always at the indices to keep."""
        d = np.gradient(line, axis=0); yaw = np.unwrap(np.arctan2(d[:, 1], d[:, 0])); s = np.append(0, np.cumsum(np.linalg.norm(np.diff(line, axis=0), axis=1)))
        need = np.append(0, np.cumsum(np.maximum(np.diff(s) / 44, np.abs(np.diff(yaw)) / np.radians(32)))); i = [0]
        for a, b in zip([0, *keep], [*keep, len(line) - 1]):
            i += list(np.rint(np.interp(np.linspace(need[a], need[b], int(np.ceil(need[b] - need[a])) + 1), need, np.arange(len(line)))).astype(int))
        i = np.unique(i); t = d[i] / np.linalg.norm(d[i], axis=1, keepdims=True)
        return np.column_stack((line[i], np.degrees(np.arctan2(t[:, 1], t[:, 0])), np.degrees(np.arcsin(t[:, 2])))), s[i]


def curve(points, a, b, n=40):
    """The engine's curve between two control points: a cubic whose end tangents are as long as the way between the points."""
    p, q = points[a, :3], points[b, :3]; size = np.linalg.norm(q - p)

    def face(v):                                          # a point has one rotation: a branch leaves its main road forwards or backwards
        d = np.array((np.cos(np.radians(v[3])) * np.cos(np.radians(v[4])), np.sin(np.radians(v[3])) * np.cos(np.radians(v[4])), np.sin(np.radians(v[4])))); return d * size * (1 if d @ (q - p) >= 0 else -1)
    t = np.linspace(0, 1, n)[:, None]; return (2 * t**3 - 3 * t**2 + 1) * p + (t**3 - 2 * t**2 + t) * face(points[a]) + (3 * t**2 - 2 * t**3) * q + (t**3 - t**2) * face(points[b])


def shaped(height, weights, cell, roads):
    """A rough copy of what the engine makes of the land: near enough for choosing the ways and the flight."""
    height, weights = height.copy(), np.dstack((weights, np.zeros_like(height)))
    for name in ORDER:
        way = roads[name].curve; reach = SHELF + WIDEST + 1; low, high = ((way[:, :2].min(0) - reach) / cell).astype(int), ((way[:, :2].max(0) + reach) / cell).astype(int)
        j, i = np.mgrid[low[1]:high[1], low[0]:high[0]]; far, near = cKDTree(way[:, :2]).query(np.stack((i.ravel(), j.ravel()), 1) * cell, distance_upper_bound=reach); hit = np.isfinite(far); i, j, far, near = i.ravel()[hit], j.ravel()[hit], far[hit], near[hit]; z = way[near, 2]
        ahead = np.gradient(way[:, :2], axis=0)[near]; off = np.stack((i, j), 1) * cell - way[near, :2]; right = ahead[:, 0] * off[:, 1] - ahead[:, 1] * off[:, 0] > 0; side = np.where(right, *roads[name].slopes[near].T[::-1])
        soft = lambda v: .5 - .5 * np.cos(np.pi * np.clip(v, 0, 1)); a = soft(1 - (far - SHELF) / side); height[j, i] = height[j, i] * (1 - a) + z * a
        b = soft(1 - (far - TRACK) / VERGE); weights[j, i] *= (1 - b)[:, None]; weights[j, i, 3] += b
    return height, weights


def widen(r, roads):
    """How wide the slope beside the shelf is, at each control point, to the left and to the right. A steep hillside needs a wide one:
    over 9 m it would fall within two cells of the ground and the edge of the road would be a 4 m staircase."""
    tries = np.arange(SIDE, WIDEST + .1, 3)
    for road in roads.values():
        line = road.line; step = np.hypot(*(line[1, :2] - line[0, :2])); d = np.gradient(line[:, :2], axis=0); d /= np.hypot(*d.T)[:, None]; wish, room = np.zeros((len(line), 2)), np.zeros((len(line), 2)); every = np.arange(len(line))
        others = np.concatenate([v.line[:, :2] for v in roads.values() if v is not road]); mine = cKDTree(np.concatenate((line[:, :2], others)))
        for k, sign in enumerate((-1, 1)):                  # y points to the right of x, as in the world
            out = sign * np.stack((-d[:, 1], d[:, 0]), 1); steep = np.stack([np.abs(r.pick(r.height, line[:, :2] + out * (SHELF + v)) - line[:, 2]) / v for v in tries], 1)
            pick = np.where((steep <= 1).any(1), (steep <= 1).argmax(1), steep.argmin(1)); wish[:, k] = tries[pick]; room[:, k] = np.minimum(r.pick(r.shore, line[:, :2]) - SHELF - 2, WIDEST)
            for i, near in enumerate(mine.query_ball_point(line[:, :2], 2 * SHELF + WIDEST)):
                near = np.array(near); far = mine.data[near] - line[i, :2]; beside = far @ out[i]; facing = (beside > np.abs(far @ d[i])) & ((near >= len(line)) | (np.abs(near - i) * step > 30))
                if facing.any():
                    room[i, k] = min(room[i, k], np.hypot(*far[facing].T).min() - 2 * SHELF)
        at_line = road.along / road.along[-1] * (len(line) - 1); middle = np.concatenate(([0], (at_line[1:] + at_line[:-1]) / 2, [len(line)])); stretch = [(every >= a - 1) & (every <= b + 1) for a, b in zip(middle[:-1], middle[1:])]
        road.sides = np.array([np.maximum(np.minimum(wish[v].max(0), room[v].min(0)), SIDE) for v in stretch]); n = len(road.points) - 1; t = np.linspace(0, 1, len(road.curve) // n)[:, None]
        road.slopes = np.concatenate([road.sides[i] * (1 - t) + road.sides[i + 1] * t for i in range(n)]); print(f"{road.name:6s} slopes beside the road: left {road.sides[:, 0].mean():.0f} m, right {road.sides[:, 1].mean():.0f} m, wider than {SIDE:.0f} m at {(road.sides > SIDE + .5).any(1).sum()} of {n + 1} points")


ORDER = ("Pass", "South", "North", "Lake")              # branches first: the engine blends later segments over earlier ones


class Road:
    """A finished road: its line every 2 m, its control points, how far along each is, and what each segment makes."""
    def __init__(self, r, name, made, keep=(), main=None):
        self.name = name; self.line, ground = made; self.points, self.along = r.points(self.line, keep); self.main = main
        if main is not None:                                # the first point is the main road's own
            self.points[0] = main.points[np.argmin(np.hypot(*(main.points[:, :2] - self.points[0, :2]).T))]
        n = len(self.points) - 1; self.curve = np.concatenate([curve(self.points, i, i + 1) for i in range(n)]); self.kinds = np.full(n, ROAD); long = self.along[-1]
        if main is not None:
            far = cKDTree(main.line[:, :2]).query(self.points[:, :2])[0]; self.kinds[:np.argmax(far > STRIP)] = SHAPE
        self.kinds[self.along[1:] > long - LOOSE] = SHAPE
        if main is None:
            self.kinds[self.along[:-1] < LOOSE] = SHAPE
        off = cKDTree(self.line).query(self.curve)[0].max(); flat = np.hypot(*np.diff(self.line[:, :2], axis=0).T); grade = np.abs(np.diff(self.line[:, 2])) / np.maximum(flat, .1); cut = self.line[:, 2] - ground
        d = np.diff(self.line[:, :2], axis=0); bend = np.abs(np.diff(np.unwrap(np.arctan2(d[:, 1], d[:, 0])))) / flat[1:]; hill = np.abs(np.diff(np.diff(self.line[:, 2]) / flat)) / flat[1:]
        print(f"{name:6s} {long:6.0f} m, {n + 1:3d} points, height {self.line[:, 2].min():.1f}..{self.line[:, 2].max():.1f} m, steepest {grade.max() * 100:.1f} %, tightest bend {1 / bend.max():.0f} m, tightest hump {1 / hill.max():.0f} m, "
              f"cut {-cut.min():.1f} m, fill {cut.max():.1f} m, water {r.pick(r.shore, self.line[:, :2]).min():.0f} m away, curve {off * 100:.0f} cm off, strip on {self.along[1:][self.kinds == ROAD].size} of {n} segments")
        assert bend.max() < 1 / 11 and off < 1.5 and -cut.min() < 6.5 and cut.max() < 6.5, name


def fork(r, main, near, towards, grade, clear):
    """A way that leaves the main road at a control point near this place, along the road and then off to the places."""
    i = int(np.argmin(np.hypot(*(main[:, :2] - near).T))); d = main[i + 1, :2] - main[i - 1, :2]; d /= np.linalg.norm(d); d = d * np.sign(d @ (np.array(towards[0]) - main[i, :2])); start = main[i, :2]
    ahead = [start + d * v for v in (0, 8, 16)]; way = r.way([tuple(ahead[-1]), *towards], grade, clear, d); return i, np.concatenate((ahead, way[1:]))


def build():
    r = Roads()
    lake = r.beside((2960, 3165), (4700, 4545), [(0, 24), (560, 22), (700, 21), (840, 21), (1000, 30), (1500, 22), (1900, 24), (2300, 40)])
    lake = np.concatenate((lake, r.beside(lake[-1], (5560, 4300), 40)[1:])); lake = np.concatenate((lake, r.beside(lake[-1], (7560, 4960), 28)[1:])); lake = r.line(lake, 1.6, .05)
    north = r.line(r.beside((560, 2560), (4320, 3200), 30), 2.0, .06)
    at_pass, low = fork(r, north[0], (3560, 2850), [(3835, 2200), (3800, 1835)], .16, 20)
    west, east = ((1450, 1650, 1880), (3760, 3700, 3655)), ((1430, 1650, 1880), (3920, 3880, 3850))
    up = r.hairpins(low[-1], 1, .10, west, east, 235, 15); over = r.way([tuple(up[-1]), (4640, 420)], .13, 20, up[-1] - up[-4])
    at_south, south = fork(r, lake[0], (4900, 4560), [(4940, 5700), (3560, 6330)], .11, 20)
    roads = {"North": Road(r, "North", north, (at_pass,)), "Lake": Road(r, "Lake", lake, (at_south,))}
    roads["Pass"] = Road(r, "Pass", r.line(np.concatenate((low, up[1:], over[1:])), 2.0, .15, north[0]), main=roads["North"])
    roads["South"] = Road(r, "South", r.line(south, 2.0, .13, lake[0]), main=roads["Lake"]); widen(r, roads)
    return r, roads


def seen(roads):
    """The strip lies only where a camera of the glide comes near enough to see it; elsewhere the paint on the ground is all there is."""
    import valley_glide                                     # it reads the flight, which was laid over these roads
    flight = valley_glide.Flight(); eyes = cKDTree(np.array([m.eye for cut in flight.cuts for m in flight.moments(cut)])); kept = 0
    for road in roads.values():
        n = len(road.kinds); far = eyes.query(road.curve)[0].reshape(n, -1).min(1); road.kinds[(road.kinds == ROAD) & (far > NEAR_EYE)] = SHAPE; kept += (road.kinds == ROAD).sum()
    print(f"strip on {kept} segments near the flight")


def fences(r, roads):
    """The rail fence on the side of the water: for every stretch its control points (x y z yaw pitch). Its rails face the road, which is
    to the right of the way it goes (valley_fence.py)."""
    made = []
    for name, start, end in FENCES:
        line = roads[name].line; d = np.gradient(line[:, :2], axis=0); d /= np.hypot(*d.T)[:, None]; right = np.stack((-d[:, 1], d[:, 0]), 1)      # y points to the right of x
        s = np.append(0, np.cumsum(np.hypot(*np.diff(line[:, :2], axis=0).T))); i = np.flatnonzero((s >= start) & (s <= end)); water = [np.median(r.pick(r.shore, line[i, :2] + right[i] * side * 12)) for side in (-1, 1)]; side = -1 if water[0] < water[1] else 1
        way = np.column_stack((line[i, :2] + right[i] * side * RAIL, line[i, 2])); way = way if side < 0 else way[::-1]
        others = np.concatenate([v.line[:, :2] for k, v in roads.items() if k != name]); near = cKDTree(others).query(way[:, :2])[0].min(); assert near > SHELF, f"the fence at {start} m of {name} stands {near:.0f} m from another road"
        points, along = r.points(way); made.append(points); shore = r.pick(r.shore, way[:, :2]).min(); assert shore > 3, f"the fence at {start} m of {name} stands in the water"; print(f"fence on {name} from {start} m: {along[-1]:.0f} m, {len(points)} points, about {sum(max(1, round(v / PIECE)) for v in np.diff(along))} pieces, water {shore:.0f} m away")
    return made


def write(path, roads, rails):
    """valley.roads, little-endian: header, points (x y z in metres, yaw and pitch in degrees, the slopes to the left and right in metres), segments (start, end, kind, road)."""
    first = {}; points = []; segments = []
    for name in ("North", "Lake", "Pass", "South"):
        road = roads[name]; mine = np.arange(len(road.points)) + len(points)
        if road.main is not None:                           # the shared point is written once, by the main road
            mine -= 1; mine[0] = first[road.main.name] + np.argmin(np.hypot(*(road.main.points[:, :2] - road.points[0, :2]).T)); points += list(np.column_stack((road.points, road.sides))[1:])
        else:
            points += list(np.column_stack((road.points, road.sides)))
        first[name] = mine[0]; road.numbers = mine
    for k, name in enumerate(ORDER):
        road = roads[name]; segments += [(road.numbers[i], road.numbers[i + 1], kind, k) for i, kind in enumerate(road.kinds)]
    for rail in rails:
        segments += [(len(points) + i, len(points) + i + 1, FENCE, len(ORDER)) for i in range(len(rail) - 1)]; points += list(np.column_stack((rail, np.full((len(rail), 2), SIDE))))
    with open(path, "wb") as out:
        out.write(MAGIC + struct.pack("<4I", VERSION, len(ORDER) + 1, len(points), len(segments))); out.write(b"".join(name.encode().ljust(16, b"\0") for name in (*ORDER, "Fence")))
        out.write(np.array(points, "<f4").tobytes()); out.write(np.array(segments, "<u4").tobytes())
    return len(points), len(segments)


def sheet(path, r, roads):
    """The shaped land from above with the roads, and from a few places beside them."""
    height, weights = shaped(r.height, r.weights, r.cell, roads); color = valley_preview.shade(height, weights, r.cell); color[height < WATER] = (.04, .10, .16); tall = 540; pictures = []
    top = np.clip(color * 1.5, 0, 1)**(1 / 2.2); step = max(1, len(height) // (tall * 2)); top = Image.fromarray((top[::step, ::step] * 255).astype(np.uint8)); draw = ImageDraw.Draw(top)
    for name, road in roads.items():
        draw.line([tuple(q / r.cell / step) for q in road.line[::8, :2]], fill=(255, 210, 120), width=2)
    views = (("Lake", 700, 60, 9, 260), ("North", 2300, 90, 14, 300), ("Pass", 250, 80, 16, 260), ("Pass", 1500, 200, 70, 420), ("South", 700, 90, 14, 300), ("Pass", 0, 60, 25, 70))
    for name, along, back, up, ahead in views:              # beside the road, looking along it
        line = roads[name].line; i = along // 2; eye = line[max(i - back // 2, 0)] + (0, 0, up); aim = line[min(i + ahead // 2, len(line) - 1)]
        if i == 0:
            eye = line[0] + (-60, -20, up)
        pictures.append(np.clip(valley_preview.picture(height, color, r.cell, eye, aim, 62, (960, tall)) * 1.5, 0, 1)**(1 / 2.2))
    rows = [np.hstack(pictures[k:k + 2]) for k in range(0, len(pictures), 2)]; views = Image.fromarray((np.vstack(rows) * 255).astype(np.uint8)); whole = Image.new("RGB", (top.width + views.width, max(top.height, views.height))); whole.paste(top, (0, 0)); whole.paste(views, (top.width, 0)); whole.save(path)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter); parser.add_argument("--sheet"); args = parser.parse_args()
    r, roads = build(); seen(roads); valley_ground.write_land(OUT / "valley.land", r.height, r.weights, r.cell); points, segments = write(OUT / "valley.roads", roads, fences(r, roads)); np.savez(OUT / "roads.npz", **{k: v.line for k, v in roads.items()})
    print(f"{points} points, {segments} segments, {sum(v.along[-1] for v in roads.values()) / 1000:.1f} km -> {OUT / 'valley.roads'}")
    if args.sheet:
        sheet(args.sheet, r, roads)
