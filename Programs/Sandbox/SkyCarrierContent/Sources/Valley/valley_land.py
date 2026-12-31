"""The land under the clouds: heights and layer weights of the valley the assault lifter glides through.

Rivers carve ridges out of rising ground (stream power erosion on a grid that doubles its detail four times), then loose
soil slides down the steep sides and settles. The same seed gives the same land. Heights are metres above the valley floor.

    python valley_land.py [--quick]      # writes Export/Valley/land.npz (--quick: a quarter of the vertices per side)
"""
import argparse
import pathlib
import time

import numpy as np
from numba import njit

HERE = pathlib.Path(__file__).parent
OUT = HERE.parent / "Export" / "Valley"
SEED = 11
SIZE = 2017                     # vertices per side: 16 x 16 components of 2 x 63 quads
CELL = 4.0                      # metres per quad
EXTENT = (SIZE - 1) * CELL
LAYERS = ("Grass", "Scree", "Rock")

# The river of the glide: x and y as shares of the extent and half its width in metres. It widens into a lake. The ground rises
# least here, so the flight has room between the ridges.
RIVER = np.array([(-.04, .28, 260), (.05, .33, 120), (.14, .43, 45), (.23, .47, 38), (.31, .41, 45), (.40, .37, 130), (.49, .42, 330), (.57, .50, 380),
                  (.66, .53, 170), (.74, .47, 48), (.82, .46, 40), (.90, .55, 90), (.98, .60, 240), (1.06, .62, 400)])
WATER = 14.0                    # height of the river, the lake and the sea round the land, one level


def smoothstep(low, high, value):
    t = np.clip((value - low) / (high - low), 0, 1)
    return t * t * (3 - 2 * t)


def gradient_noise(x, y, seed):
    """2D gradient noise, roughly -1..1."""
    rng = np.random.default_rng(seed)
    angle = rng.random((256, 256)) * 2 * np.pi
    gx, gy = np.cos(angle), np.sin(angle)
    x0, y0 = np.floor(x).astype(int), np.floor(y).astype(int)
    fx, fy = x - x0, y - y0
    u, v = fx**3 * (fx * (fx * 6 - 15) + 10), fy**3 * (fy * (fy * 6 - 15) + 10)

    def corner(dx, dy):
        i, j = (x0 + dx) & 255, (y0 + dy) & 255
        return gx[j, i] * (fx - dx) + gy[j, i] * (fy - dy)

    a, b = corner(0, 0) * (1 - u) + corner(1, 0) * u, corner(0, 1) * (1 - u) + corner(1, 1) * u
    return (a * (1 - v) + b * v) * 1.5


def fractal(x, y, octaves, seed):
    total, share = np.zeros_like(x), 1.0
    for octave in range(octaves):
        total += share * gradient_noise(x * 2**octave, y * 2**octave, seed + octave)
        share *= .5
    return total


def ridged(x, y, octaves, seed):
    total, share, weight, scale = np.zeros_like(x), 1.0, np.ones_like(x), 0.0
    for octave in range(octaves):
        ridge = (1 - np.abs(gradient_noise(x * 2**octave, y * 2**octave, seed + octave)))**2 * weight
        total += share * ridge
        scale += share
        weight, share = np.clip(ridge * 1.6, 0, 1), share * .5
    return total / scale


def river(x, y):
    """Metres from the middle of the river (a Catmull-Rom curve through RIVER) and half the width of the river there."""
    points = []
    for i in range(1, len(RIVER) - 2):
        p0, p1, p2, p3 = RIVER[i - 1:i + 3]
        for t in np.linspace(0, 1, 24, endpoint=False):
            points.append(.5 * (2 * p1 + (p2 - p0) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t * t + (3 * p1 - p0 - 3 * p2 + p3) * t**3))
    points = np.array([RIVER[0], *points, RIVER[-2], RIVER[-1]]) * (EXTENT, EXTENT, 1)
    best, width = np.full(x.shape, np.inf), np.zeros(x.shape)
    for a, b in zip(points[:-1], points[1:]):
        d = b[:2] - a[:2]
        t = np.clip(((x - a[0]) * d[0] + (y - a[1]) * d[1]) / (d @ d), 0, 1)
        far = np.hypot(x - a[0] - t * d[0], y - a[1] - t * d[1])
        nearer = far < best
        best = np.where(nearer, far, best)
        width = np.where(nearer, a[2] + t * (b[2] - a[2]), width)
    return best, width


def uplift(x, y):
    """How fast the ground rises (0..1.3)."""
    u, v = x / EXTENT, y / EXTENT
    wu, wv = u + .05 * fractal(u * 4, v * 4, 3, SEED), v + .05 * fractal(u * 4 + 9, v * 4, 3, SEED + 3)
    far, half = river(x, y)
    far = far - half
    # Long ridges with room between them; higher away from the river, so rows of ridges stand behind each other.
    rise = .16 + 1.05 * smoothstep(.30, .85, ridged(wu * 2.3, wv * 2.3, 2, SEED + 20))
    rise *= .46 + .85 * smoothstep(500, 2600, far) + .18 * fractal(u * 2.2, v * 2.2, 2, SEED + 40)
    # Steep wooded hills come down to the water in places; elsewhere the shore is a meadow.
    meadow = smoothstep(-.25, .35, fractal(u * 5 + 3, v * 5, 2, SEED + 48))
    rise *= .04 + .96 * smoothstep(20 + 60 * meadow, 330 + 700 * meadow, far)
    edge = np.minimum(np.minimum(u, 1 - u), np.minimum(v, 1 - v)) + .025 * fractal(u * 7, v * 7, 3, SEED + 44)
    return np.clip(rise, 0, 1.4) * smoothstep(.01, .10, edge)


@njit(cache=True)
def route(height, cell):
    """Fills the pits, then returns every vertex after its receiver, the receivers, the step lengths and the drained areas."""
    n = height.shape[0]
    count = n * n
    flat = height.copy().reshape(count)
    dx = np.array((1, -1, 0, 0, 1, -1, 1, -1)); dy = np.array((0, 0, 1, -1, 1, 1, -1, -1))
    far = np.array((1., 1., 1., 1., 2**.5, 2**.5, 2**.5, 2**.5)) * cell
    seen = np.zeros(count, np.uint8); order = np.empty(count, np.int32); receiver = np.full(count, -1, np.int32)
    length = np.full(count, cell); area = np.full(count, cell * cell)
    heap_key = np.empty(count, np.float64); heap_at = np.empty(count, np.int32); size = 0; made = 0
    for step in range(n):
        for start in (step, (n - 1) * n + step, step * n, step * n + n - 1):
            if seen[start]:
                continue
            seen[start] = 1
            i = size; size += 1
            while i > 0 and heap_key[(i - 1) >> 1] > flat[start]:
                heap_key[i] = heap_key[(i - 1) >> 1]; heap_at[i] = heap_at[(i - 1) >> 1]; i = (i - 1) >> 1
            heap_key[i] = flat[start]; heap_at[i] = start
    while size > 0:
        vertex = heap_at[0]; level = heap_key[0]; size -= 1
        key = heap_key[size]; at = heap_at[size]; i = 0
        while True:
            child = 2 * i + 1
            if child >= size:
                break
            if child + 1 < size and heap_key[child + 1] < heap_key[child]:
                child += 1
            if heap_key[child] >= key:
                break
            heap_key[i] = heap_key[child]; heap_at[i] = heap_at[child]; i = child
        heap_key[i] = key; heap_at[i] = at
        order[made] = vertex; made += 1
        x = vertex % n; y = vertex // n
        for side in range(8):
            a = x + dx[side]; b = y + dy[side]
            if a < 0 or b < 0 or a >= n or b >= n:
                continue
            other = b * n + a
            if seen[other]:
                continue
            seen[other] = 1
            if flat[other] <= level:
                flat[other] = level + 1e-3; receiver[other] = vertex; length[other] = far[side]
            i = size; size += 1
            while i > 0 and heap_key[(i - 1) >> 1] > flat[other]:
                heap_key[i] = heap_key[(i - 1) >> 1]; heap_at[i] = heap_at[(i - 1) >> 1]; i = (i - 1) >> 1
            heap_key[i] = flat[other]; heap_at[i] = other
    for y in range(1, n - 1):
        for x in range(1, n - 1):
            vertex = y * n + x
            if receiver[vertex] >= 0:
                continue
            best = 0.0
            for side in range(8):
                other = (y + dy[side]) * n + x + dx[side]
                a, b = min(vertex, other), max(vertex, other)
                jitter = .6 + .8 * (((a * 73856093) ^ (b * 19349663)) % 1009) / 1009
                slope = (flat[vertex] - flat[other]) / far[side] * jitter
                if slope > best:
                    best = slope; receiver[vertex] = other; length[vertex] = far[side]
    for i in range(count - 1, -1, -1):
        if receiver[order[i]] >= 0:
            area[receiver[order[i]]] += area[order[i]]
    return order, receiver, length, area


@njit(cache=True)
def carve(height, rise, erode, limit, cell, years, diffusion):
    """One implicit step of uplift against river erosion, with a slope limit and creep."""
    n = height.shape[0]
    order, receiver, length, area = route(height, cell)
    flat = height.reshape(n * n); rise = rise.reshape(n * n); erode = erode.reshape(n * n); limit = limit.reshape(n * n)
    for vertex in order:
        down = receiver[vertex]
        if down < 0:
            continue
        pull = years * erode[vertex] * area[vertex]**.5 / length[vertex]
        value = (flat[vertex] + years * rise[vertex] + pull * flat[down]) / (1 + pull)
        flat[vertex] = min(value, flat[down] + limit[vertex] * length[vertex])
    height = flat.reshape(n, n)
    before = height.copy(); rate = min(diffusion * years / (cell * cell), .2)
    for y in range(1, n - 1):
        for x in range(1, n - 1):
            height[y, x] += rate * (before[y, x - 1] + before[y, x + 1] + before[y - 1, x] + before[y + 1, x] - 4 * before[y, x])
    return height


@njit(cache=True)
def settle(height, cell, steps, breaking, repose):
    """Breaks rock steeper than the angle of repose into soil and slides the soil down. Returns the soil in metres."""
    n = height.shape[0]
    soil = np.zeros_like(height)
    dx = np.array((1, -1, 0, 0, 1, -1, 1, -1)); dy = np.array((0, 0, 1, -1, 1, 1, -1, -1))
    far = np.array((1., 1., 1., 1., 2**.5, 2**.5, 2**.5, 2**.5)) * cell
    excess = np.zeros(8)
    for step in range(steps):
        moved = np.zeros_like(height)
        for y in range(1, n - 1):
            for x in range(1, n - 1):
                surface = height[y, x] + soil[y, x]; worst = 0.0; total = 0.0
                for side in range(8):
                    drop = surface - height[y + dy[side], x + dx[side]] - soil[y + dy[side], x + dx[side]]
                    excess[side] = max(drop - repose * far[side], 0.0)
                    total += excess[side]; worst = max(worst, excess[side])
                if worst <= 0:
                    continue
                if step < breaking:
                    broken = min(.055, .016 * worst)
                    height[y, x] -= broken; soil[y, x] += broken
                amount = min(soil[y, x], worst * .15)
                moved[y, x] -= amount
                for side in range(8):
                    moved[y + dy[side], x + dx[side]] += amount * excess[side] / total
        soil = np.maximum(soil + moved, 0)
    return soil


def refine(height, cell, seed):
    """Doubles the detail of the grid (cubic) and roughens it."""
    from scipy.ndimage import zoom
    n = height.shape[0] * 2 - 1
    fine = zoom(height, n / height.shape[0], order=3, grid_mode=False)
    y, x = np.mgrid[0:n, 0:n] * .23
    rough = cell * .5 * .35 * fractal(x, y, 3, seed)
    rough[0] = rough[-1] = 0; rough[:, 0] = rough[:, -1] = 0
    return fine + rough


def positions(n):
    axis = np.linspace(0, EXTENT, n)
    x, y = np.meshgrid(axis, axis)
    return x, y


def build(levels):
    size = (SIZE - 1) // 16 + 1
    x, y = positions(size)
    height = 10 + 20 * fractal(x / 500, y / 500, 4, SEED + 60)
    cell = EXTENT / (size - 1)
    for level, (steps, years) in enumerate(((240, 2500.), (110, 2500.), (55, 2000.), (26, 1200.), (10, 700.))[:levels]):
        started = time.time()
        if level:
            height = refine(height, cell, SEED + 70 + level)
            size, cell = height.shape[0], cell * .5
            x, y = positions(size)
        rise = .0023 * uplift(x, y)
        erode = 16e-6 / (1 + .7 * fractal(x / 420, y / 420, 4, SEED + 80))
        near = 1 - smoothstep(400, 2200, np.subtract(*river(x, y)))
        limit = np.clip(.50 - .14 * near + (.75 - .35 * near) * fractal(x / 260 + 3, y / 260, 5, SEED + 90) + .3 * ridged(x / 90, y / 90, 3, SEED + 95), .26, 1.3)
        for _ in range(steps):
            height = carve(height, rise, erode, limit, cell, years, 5e-3)
        print(f"level {level}: {size} x {size}, highest {height.max():.0f} m, {time.time() - started:.0f} s", flush=True)
    return height, cell


def dig(height, x, y):
    """The bed of the river and the lake, with banks that rise gently out of the water, and the sea floor round the land."""
    far, half = river(x, y)
    far = far + 26 * fractal(x / 170, y / 170, 4, SEED + 140) * smoothstep(20, 120, half) + 7 * fractal(x / 60, y / 60, 2, SEED + 144)
    into = half - far                                                          # metres inside the shore
    bed = WATER - np.minimum(np.maximum(into, 0) * .16, 5 + half * .03)
    bank = WATER + np.maximum(-into, 0)**1.25 * .055                           # the land never stands steeper right at the water
    height = np.minimum(height, np.where(into > 0, bed, np.maximum(bank, bed)))
    dry = WATER + 1.5 + .02 * np.maximum(-into, 0)                             # hollows beside the river stay above the water
    height = np.where((into < 0) & (height < dry), np.maximum(height, np.minimum(dry, bank)), height)
    u, v = x / EXTENT, y / EXTENT
    edge = np.minimum(np.minimum(u, 1 - u), np.minimum(v, 1 - v)) + .02 * fractal(u * 7, v * 7, 3, SEED + 44)
    return height + (np.minimum(height, WATER - 14) - height) * (1 - smoothstep(.004, .03, edge))


def finish(height, cell):
    """Low hills where the ground does not rise, rock texture on the steep sides, soil, and the layer weights."""
    x, y = positions(height.shape[0])
    rise = uplift(x, y)
    field = 1 - smoothstep(.05, .35, rise)
    height = height + field * (24 * (fractal(x / 620, y / 620, 3, SEED + 100) + .35) + 5 * fractal(x / 130, y / 130, 3, SEED + 103))
    slope = np.hypot(*np.gradient(height, cell))
    crags = 15 * (ridged(x / 110 + .4 * fractal(x / 60, y / 60, 2, SEED + 106), y / 110, 4, SEED + 107) - .45) + 3 * fractal(x / 14, y / 14, 2, SEED + 111)
    height = height + smoothstep(.45, 1.1, slope) * crags
    soil = settle(height, cell, 200, 120, .66)
    height = height + soil
    height = dig(height, x, y)
    _, _, _, area = route(height, cell)
    slope = np.hypot(*np.gradient(height, cell))
    patch, grain = fractal(x / 70, y / 70, 4, SEED + 120), fractal(x / 18, y / 18, 3, SEED + 124)
    broad = fractal(x / 380, y / 380, 3, SEED + 128)
    rock = smoothstep(.70, 1.0, slope + .4 * grain + .15 * patch + .0002 * height - .016 * soil)
    wash = smoothstep(10.6, 12.6, np.log(area.reshape(height.shape)) + 1.5 * grain) * (1 - smoothstep(.35, .6, slope)) * smoothstep(.03, .12, rise)
    talus = smoothstep(3.0, 8.0, soil + 5 * grain) * smoothstep(.40, .58, slope + .25 * patch + .0005 * height)
    dry = smoothstep(.30, .62, slope + .35 * broad + .25 * patch) * .75
    scree = (1 - rock) * np.maximum(np.maximum(wash, talus), dry)
    # Pebbles along the water and mud under it.
    shore = 1 - smoothstep(.6, 2.4, height - WATER + 1.2 * grain)
    rock, scree = rock * (1 - shore), np.maximum(scree, shore)
    grass = 1 - rock - scree
    return height, np.stack([grass, scree, rock], -1)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--quick", action="store_true")
    args = parser.parse_args()
    OUT.mkdir(parents=True, exist_ok=True)
    height, cell = build(3 if args.quick else 5)
    height, weights = finish(height, cell)
    share = weights.reshape(-1, 3).mean(0)
    print("layers", dict(zip(LAYERS, share.round(3))), f"heights {height.min():.0f}..{height.max():.0f} m")
    np.savez(OUT / ("land_quick.npz" if args.quick else "land.npz"), height=height.astype(np.float32), weights=(weights * 255 + .5).astype(np.uint8), cell=cell)
