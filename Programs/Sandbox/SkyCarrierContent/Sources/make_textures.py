"""Generates the tileable PBR texture sets of the sky carrier (numpy only, deterministic).

Usage: python make_textures.py [size]   (default 2048)
Each set writes T_<Set>_BaseColor (sRGB), T_<Set>_ORM (R AO, G roughness, B metallic) and
T_<Set>_Normal (+Y up, the glTF convention). Base colours are near neutral: materials tint them.
"""
import pathlib, struct, sys, zlib
from concurrent.futures import ThreadPoolExecutor
import numpy as np

OUT = pathlib.Path(__file__).resolve().parent / "Textures"
N = int(sys.argv[1]) if len(sys.argv) > 1 and __name__ == "__main__" else 2048


def save(name, rgb, shrink=1):
    """Writes a PNG. The last bit of colours and the last two bits of ORM are noise that block compression drops anyway,
    but they double the size of the stored asset, so they are removed here. shrink averages shrink x shrink texels."""
    rgb = np.clip(rgb, 0, 1)
    if shrink > 1:
        rgb = rgb.reshape(rgb.shape[0] // shrink, shrink, rgb.shape[1] // shrink, shrink, 3).mean((1, 3))
    levels = 127 if name.endswith("_BaseColor") else 63 if name.endswith("_ORM") else 255
    data = (np.floor(rgb * levels + 0.5) * (255 / levels) + 0.5).astype(np.uint8)
    height, width = data.shape[:2]
    raw = np.zeros((height, width * 3 + 1), np.uint8)
    raw[:, 1:] = data.reshape(height, -1)
    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body))
    (OUT / f"{name}.png").write_bytes(
        b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(raw.tobytes(), 6)) + chunk(b"IEND", b""))


def noise(rng, beta, sx=1.0, sy=1.0):
    """Periodic filtered noise in 0..1. sx, sy > 1 stretch it along that axis."""
    fx, fy = np.meshgrid(np.fft.rfftfreq(N) * N * sx, np.fft.fftfreq(N) * N * sy)
    spectrum = np.fft.rfft2(rng.standard_normal((N, N))) / np.maximum(np.hypot(fx, fy), 1) ** beta
    spectrum[0, 0] = 0
    v = np.fft.irfft2(spectrum, (N, N))
    lo, hi = np.percentile(v, [1, 99])
    return np.clip((v - lo) / (hi - lo), 0, 1).astype(np.float32)


def normal_map(height_m, tile_m):
    texel = tile_m / N
    dx = (np.roll(height_m, -1, 1) - np.roll(height_m, 1, 1)) / (2 * texel)
    dy = (np.roll(height_m, 1, 0) - np.roll(height_m, -1, 0)) / (2 * texel)  # image row 0 is the top
    n = np.dstack([-dx, -dy, np.ones_like(dx)])
    return n / np.linalg.norm(n, axis=2, keepdims=True) * 0.5 + 0.5


def split(rng, x, y, w, h, smallest, out, stop=0.12):
    if max(w, h) < 2 * smallest or (max(w, h) < N // 3 and rng.random() < stop):
        out.append((x, y, w, h))
        return
    f = rng.choice([0.33, 0.5, 0.5, 0.67])
    if w >= h:
        c = int(w * f); split(rng, x, y, c, h, smallest, out, stop); split(rng, x + c, y, w - c, h, smallest, out, stop)
    else:
        c = int(h * f); split(rng, x, y, w, c, smallest, out, stop); split(rng, x, y + c, w, h - c, smallest, out, stop)


def edge_distance(w, h):
    x = np.minimum(np.arange(w) + 0.5, w - np.arange(w) - 0.5)
    y = np.minimum(np.arange(h) + 0.5, h - np.arange(h) - 0.5)
    return np.minimum(x[None, :], y[:, None]).astype(np.float32)


def panels(seed, tile_m, smallest_m, groove_m, step_m, rivets=True, hatches=0.1):
    rng = np.random.default_rng(seed)
    px = N / tile_m
    rects = []
    split(rng, 0, 0, N, N, max(8, int(smallest_m * px)), rects)
    height, tone, rough, dist = (np.zeros((N, N), np.float32) for _ in range(4))
    groove = max(1.2, groove_m * px)
    for x, y, w, h in rects:
        s = np.s_[y:y + h, x:x + w]
        d = edge_distance(w, h)
        level = rng.choice([0, 0, 0, 1, -1]) * step_m
        height[s] = level - groove_m * 0.5 * np.clip(1 - d / groove, 0, 1)
        tone[s], rough[s], dist[s] = rng.normal(0, 1), rng.normal(0, 1), d
        if rivets and min(w, h) > 0.7 * px:
            inset, pitch, r = 0.11 * px, 0.2 * px, max(1.1, 0.018 * px)
            yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
            on_edge = np.abs(d - inset) < 2 * r
            cx = (xx / pitch - np.floor(xx / pitch) - 0.5) * pitch
            cy = (yy / pitch - np.floor(yy / pitch) - 0.5) * pitch
            horizontal = np.minimum(yy, h - yy) < np.minimum(xx, w - xx)
            q = np.where(horizontal, np.hypot(cx, d - inset), np.hypot(cy, d - inset))
            height[s] += np.where(on_edge, 0.004 * np.clip(1.3 - q / r, 0, 1), 0)
        if min(w, h) > 1.4 * px and rng.random() < hatches:
            m = int(min(w, h) * 0.28)
            box = np.s_[y + m:y + h - m, x + m:x + w - m]
            e = edge_distance(w - 2 * m, h - 2 * m)
            height[box] += np.where(e < groove, -0.012, 0.006)
            tone[box] -= 0.6
    return rng, height, tone, rough, dist / px


def drag(mask, length_px):
    """Drags a mask down the texture with an exponential tail (periodic): rain and leaks run from the seams."""
    k = np.exp(-np.arange(N) / length_px)
    return np.fft.irfft(np.fft.rfft(mask, axis=0) * np.fft.rfft(k)[:, None], N, axis=0).astype(np.float32)


def hull():
    """Painted armour in service: faded touch-ups, chipped edges, grime in the seams, leaks and rust running down."""
    tile = 16.0
    rng, height, tone, rv, dist = panels(11, tile, 2.3, 0.014, 0.003)
    px = N / tile
    grime, fine, broad = noise(rng, 1.4), noise(rng, 0.7), noise(rng, 2.0)
    streak = noise(rng, 0.9, sx=1.0, sy=18.0)
    line = (dist < 0.02).astype(np.float32)
    seam = np.exp(-dist / 0.035)
    brushed = noise(rng, 0.45, sx=14.0, sy=1.0)
    smudge = noise(rng, 1.7)
    sources = line * (noise(rng, 0.6) > 0.83)
    leak = np.clip(drag(sources, 1.1 * px) * 0.20, 0, 1) * np.clip(streak * 1.5 - 0.15, 0, 1)
    rust = np.clip(drag(line * (noise(rng, 0.5) > 0.955), 0.55 * px) * 0.30, 0, 1) * np.clip(streak * 1.3, 0, 1)
    chips = np.clip((np.exp(-dist / 0.05) * 1.1 + fine * 0.95 + grime * 0.35 - 1.62) * 9, 0, 1)
    scratch = np.clip((noise(rng, 0.35, sx=1.0, sy=40.0) - 0.93) * 14, 0, 1) * (broad > 0.55)
    wear = np.clip(chips + 0.5 * scratch, 0, 1)
    patch = np.clip((broad - 0.62) * 9, 0, 1) * 0.10                      # sun-faded paint
    dirt = np.clip(0.34 * seam * (0.2 + grime) + 0.50 * leak + 0.30 * grime * streak + 0.14 * (grime - 0.4), 0, 0.88)
    value = 0.80 + 0.030 * tone + patch + 0.03 * (fine - 0.5)
    rgb = value[..., None] * (1 - dirt[..., None] * np.array([0.62, 0.69, 0.77]))
    rgb = rgb * (1 - 0.75 * rust[..., None]) + np.array([0.52, 0.29, 0.15]) * 0.75 * rust[..., None]
    rgb = rgb * (1 - wear[..., None]) + np.array([0.70, 0.69, 0.67]) * wear[..., None]
    rough = np.clip(0.25 + 0.035 * rv + 0.42 * dirt + 0.35 * rust + 0.14 * (smudge - 0.4) + 0.07 * (brushed - 0.5) - 0.05 * wear, 0.10, 1)
    save("T_Hull_BaseColor", rgb)
    save("T_Hull_ORM", np.dstack([np.clip(1 - 0.6 * np.exp(-dist / 0.03), 0, 1), rough, np.clip(0.92 - 0.75 * dirt - 0.8 * rust + 0.3 * wear, 0, 1)]))
    save("T_Hull_Normal", normal_map(height - 0.0012 * chips + 0.0025 * noise(rng, 2.2), tile))


def deck():
    tile = 12.0
    rng, height, tone, rv, dist = panels(23, tile, 2.6, 0.025, 0.0, rivets=False, hatches=0)
    grime, patches, grit = noise(rng, 1.5), noise(rng, 2.0), noise(rng, 0.05)
    skid = noise(rng, 1.0, sx=26.0, sy=1.0)
    base = 0.36 + 0.012 * tone + 0.10 * (grit - 0.5) + 0.02 * (patches - 0.5) - 0.05 * grime * skid
    px = N / tile
    pitch = int(round(N / 6))                       # tie-down cups every 2 m
    yy, xx = np.mgrid[0:N, 0:N].astype(np.float32)
    q = np.hypot((xx % pitch) - pitch / 2, (yy % pitch) - pitch / 2) / px
    cup, ring = q < 0.075, (q >= 0.075) & (q < 0.10)
    ang = np.minimum(np.abs((xx % pitch) - pitch / 2), np.abs((yy % pitch) - pitch / 2)) / px
    bar = cup & (ang < 0.014)
    oil = np.clip((noise(rng, 1.7) - 0.80) * 7, 0, 1) * (0.5 + 0.5 * grit)            # spills, repairs and worn grit
    bare = np.clip((patches * 0.6 + noise(rng, 1.0) * 0.6 - 0.86) * 8, 0, 1)
    base = base * (1 - 0.60 * oil) * (1 - 0.35 * np.exp(-dist / 0.09)) + 0.07 * bare
    base = np.where(cup, 0.14, base); base = np.where(ring | bar, 0.52, base)
    height = height + 0.0035 * grit * ~cup - 0.035 * (cup & ~bar)
    rough = np.clip(0.86 + 0.02 * rv - 0.10 * grime * patches - 0.08 * skid * grime - 0.42 * oil - 0.12 * bare, 0.22, 1)
    rough = np.where(ring | bar, 0.38, rough)
    ao = np.clip(1 - 0.5 * np.exp(-dist / 0.03), 0, 1) * np.where(cup, 0.45, 1)
    save("T_Deck_BaseColor", np.dstack([base, base * 1.005, base * 1.02]))
    save("T_Deck_ORM", np.dstack([ao, rough, np.where(ring | bar, 0.9, 0.0)]))
    save("T_Deck_Normal", normal_map(height, tile))


def mech():
    tile = 8.0
    rng, height, tone, rv, dist = panels(37, tile, 0.35, 0.05, 0.05, hatches=0.35)
    px, grime = N / tile, noise(rng, 1.3)
    yy, xx = np.mgrid[0:N, 0:N].astype(np.float32)
    for _ in range(26):                              # pipes and cable runs, wrapped at the tile edge
        r, c = rng.uniform(0.03, 0.11), rng.uniform(0, tile)
        axis = xx if rng.random() < 0.5 else yy
        d = np.abs((axis / px - c + tile / 2) % tile - tile / 2)
        pipe = np.sqrt(np.clip(r * r - d * d, 0, None))
        height = np.where(pipe > 0, np.maximum(height, 0.04 + pipe), height)
        tone = np.where(pipe > 0, rng.normal(0.6, 0.5), tone)
    low = np.clip((0.02 - height) / 0.10, 0, 1)
    base = np.clip(0.42 + 0.05 * tone - 0.16 * grime - 0.16 * low, 0.05, 1)
    save("T_Mech_BaseColor", np.dstack([base * 1.02, base, base * 0.96]))
    save("T_Mech_ORM", np.dstack([1 - 0.65 * low, np.clip(0.42 + 0.06 * rv + 0.30 * grime, 0.1, 1),
                                  np.clip(0.85 - 0.5 * grime, 0, 1)]))
    save("T_Mech_Normal", normal_map(height, tile))


def smooth_curve(xs, ys, at):
    """Catmull-Rom through the points (xs falling), sampled at the positions in at."""
    x, y = np.asarray(xs[::-1], float), np.asarray(ys[::-1], float)
    i = np.clip(np.searchsorted(x, at, "right") - 1, 0, len(x) - 2)
    slope = np.gradient(y, x); h = x[i + 1] - x[i]; t = (np.asarray(at) - x[i]) / h
    return (2 * t ** 3 - 3 * t ** 2 + 1) * y[i] + (t ** 3 - 2 * t ** 2 + t) * h * slope[i] + (3 * t ** 2 - 2 * t ** 3) * y[i + 1] + (t ** 3 - t ** 2) * h * slope[i + 1]


def drone():
    """Composite skin of the unmanned aircraft: taped joints, screws, soft camouflage, stains; 3 m tile."""
    tile = 3.0
    rng, height, tone, rv, dist = panels(29, tile, 0.36, 0.004, 0.0, rivets=False, hatches=0.3)
    px = N / tile
    grime, fine, broad, stain = noise(rng, 1.4), noise(rng, 0.7), noise(rng, 2.3), noise(rng, 1.7)
    streak = noise(rng, 0.9, sx=1.0, sy=14.0)
    line, seam = np.exp(-dist / 0.0022), np.exp(-dist / 0.03)
    tape = np.clip((0.030 - dist) * px * 0.5 + 0.5, 0, 1)
    yy, xx = np.mgrid[0:N, 0:N].astype(np.float32) / px
    pitch = 0.075                                                          # screws in a row inside each joint
    screw = np.clip(1.4 - np.hypot(((xx / pitch) % 1 - 0.5) * pitch, dist - 0.019) * px / 3.2, 0, 1) + np.clip(1.4 - np.hypot(((yy / pitch) % 1 - 0.5) * pitch, dist - 0.019) * px / 3.2, 0, 1)
    screw = np.clip(screw, 0, 1) * (rng.random((N // 32, N // 32)) > 0.06).repeat(32, 0).repeat(32, 1)
    camo = np.clip((broad - 0.5) * 14 + 0.5, 0, 1)
    dirt = np.clip(0.30 * seam * (0.3 + grime) + 0.34 * grime * streak + 0.35 * np.clip(drag(line * (noise(rng, 0.5) > 0.82), 0.3 * px) * 0.2, 0, 1) * streak, 0, 0.8)
    chips = np.clip((np.exp(-dist / 0.012) + fine * 0.8 + grime * 0.35 - 1.62) * 9, 0, 1)
    value = (0.86 - 0.09 * camo) * (1 + 0.032 * tone + 0.08 * tape * np.sign(rv) + 0.05 * (fine - 0.5))
    rgb = value[..., None] * (1 - np.clip((stain - 0.5) * 2.4, 0, 1)[..., None] * np.array([0.05, 0.10, 0.16])) * (1 - dirt[..., None] * np.array([0.66, 0.75, 0.84]))
    rgb = rgb * (1 - 0.60 * line[..., None]) * (1 - 0.45 * screw[..., None]) * (1 - chips[..., None]) + np.array([0.86, 0.80, 0.72]) * chips[..., None]
    save("T_Drone_BaseColor", rgb)
    save("T_Drone_ORM", np.dstack([1 - 0.55 * line, np.clip(0.40 + 0.04 * rv + 0.05 * camo + 0.36 * dirt + 0.10 * (stain - 0.4), 0.12, 1), np.clip(0.55 - 0.5 * dirt + 0.3 * chips, 0, 1)]))
    save("T_Drone_Normal", normal_map(height + 0.0012 * tape - 0.0010 * screw + 0.0012 * noise(rng, 2.0), tile))


def skin():
    """Aircraft skin: fine flush panels and fasteners, 4 m tile."""
    tile = 4.0
    rng, height, tone, rv, dist = panels(53, tile, 0.42, 0.006, 0.0, hatches=0.15)
    grime, fine = noise(rng, 1.4), noise(rng, 0.6)
    line = np.exp(-dist / 0.008)
    base = 0.78 + 0.018 * tone + 0.03 * (fine - 0.5) - 0.13 * grime * grime - 0.16 * line
    save("T_Skin_BaseColor", np.dstack([base, base, base * 0.995]))
    save("T_Skin_ORM", np.dstack([1 - 0.4 * line, np.clip(0.40 + 0.03 * rv + 0.22 * grime, 0.1, 1),
                                  np.full_like(base, 0.25)]))
    save("T_Skin_Normal", normal_map(height * 0.5, tile))


def trim():
    """Soft moulded lining of a cockpit: leather grain, barely lighter where it is touched, 0.5 m tile."""
    tile, rng = .5, np.random.default_rng(131)
    fx, fy = np.meshgrid(np.fft.rfftfreq(N) * N, np.fft.fftfreq(N) * N)
    def band(centre, wide):
        v = np.fft.irfft2(np.fft.rfft2(rng.standard_normal((N, N))) * np.exp(-((np.hypot(fx, fy) - centre) / wide) ** 2), (N, N))
        return (v / v.std()).astype(np.float32)
    grain = np.clip(np.abs(band(150, 45)) * 1.1, 0, 1) ** .6 + .10 * band(420, 120)      # pebbles between fine creases
    broad, blot = noise(rng, 1.7), noise(rng, 1.1)
    base = .80 + .08 * (grain - .8) + .07 * (broad - .5)
    save("T_Trim_BaseColor", np.dstack([base, base, base]), 2)
    save("T_Trim_ORM", np.dstack([np.clip(.72 + .35 * grain, 0, 1), np.clip(.70 - .07 * (grain - .8) + .10 * (blot - .5), 0, 1), np.zeros_like(base)]), 2)
    save("T_Trim_Normal", normal_map(.00016 * grain, tile), 2)


STENCIL_FONT = pathlib.Path(__file__).resolve().parents[4] / "Engine/Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/Roboto-Bold.ttf"
RIM_LENGTH, RIM_WIDTH = 6.4, 3.2                        # metres of the largest lift duct: an eighth of its rim, and across it


def rim():
    """Rim of the lift ducts, an eighth of the ring per repeat. U runs round the ring, V from the intake lip over the
    top and down the outer wall: worn lip, armour segments with bolted flanges, walkway with faded warning stripes,
    stencils, outer skirt. Streaks run down V, as rain and oil do on the wall."""
    rng = np.random.default_rng(83)
    px, rows = N / RIM_LENGTH, N // 2
    yy, xx = np.mgrid[0:rows, 0:N].astype(np.float32) / px
    crop = lambda v: v[:rows]
    grime, fine, broad, blot = (crop(noise(rng, b)) for b in (1.4, 0.6, 2.1, 1.0))
    streak, scratch = crop(noise(rng, 0.9, sx=1.0, sy=16.0)), crop(noise(rng, 0.35, sx=1.0, sy=40.0))
    ringwise = crop(noise(rng, 0.4, sx=30.0, sy=1.0))
    height, tone = np.zeros((rows, N), np.float32), np.zeros((rows, N), np.float32)
    # bands across the rim: lip, inner flange, walkway, outer flange, shoulder, skirt
    bands = [(0.0, 0.62, 2, 0.0), (0.62, 0.90, 8, 0.012), (0.90, 1.52, 4, 0.0), (1.52, 1.80, 8, 0.012), (1.80, 2.36, 4, 0.004), (2.36, 3.2, 8, 0.0)]
    dist = np.full((rows, N), 9.0, np.float32)
    for index, (a, b, count, level) in enumerate(bands):
        inside = (yy >= a) & (yy < b)
        pitch = RIM_LENGTH / count
        shift = pitch * 0.5 * (index % 2)
        along = (xx + shift) % pitch
        d = np.minimum(np.minimum(along, pitch - along), np.minimum(yy - a, b - yy))
        cell = np.floor((xx + shift) / pitch).astype(int) % count
        shade = rng.normal(0, 1, count)[cell]
        dist = np.where(inside, d, dist); tone = np.where(inside, shade, tone)
        height = np.where(inside, level + 0.004 * np.sign(shade) * (np.abs(shade) > 0.8), height)
    groove = np.clip(1 - dist / 0.012, 0, 1)
    height -= 0.016 * groove
    bolts, washers = np.zeros_like(height), np.zeros_like(height)
    def bolt_row(at, pitch, radius, skip=0.0):
        nonlocal height, bolts, washers
        count = round(RIM_LENGTH / pitch); pitch = RIM_LENGTH / count
        cell = np.floor(xx / pitch).astype(int) % count
        q = np.hypot((xx / pitch - np.floor(xx / pitch) - 0.5) * pitch, yy - at)
        there = (rng.random(count) >= skip)[cell]
        height += there * (0.004 * np.clip((radius * 1.55 - q) * px / 1.5, 0, 1) + 0.012 * np.clip((radius - q) * px / 1.5, 0, 1))
        height -= ~there * 0.012 * np.clip((radius * 0.7 - q) * px / 1.5, 0, 1)
        bolts = np.maximum(bolts, there * np.clip((radius - q) * px / 1.5 + 0.5, 0, 1))
        washers = np.maximum(washers, np.clip(1 - np.abs(q - radius * 1.2) / (radius * 0.7), 0, 1))
    bolt_row(0.76, 0.16, 0.028, 0.02); bolt_row(1.66, 0.16, 0.028, 0.03); bolt_row(0.50, 0.40, 0.022)
    bolt_row(1.88, 0.32, 0.024); bolt_row(2.28, 0.32, 0.024); bolt_row(2.46, 0.20, 0.022); bolt_row(3.08, 0.20, 0.022)
    # recessed latches and a service hatch on the walkway, vents on the skirt
    def plate(cx, cy, w, h, depth, ring=0.010):
        nonlocal height, dist
        d = np.minimum(w / 2 - np.abs((xx - cx + RIM_LENGTH / 2) % RIM_LENGTH - RIM_LENGTH / 2), h / 2 - np.abs(yy - cy))
        height += np.where(d > 0, depth, 0) - 0.014 * np.clip(1 - np.abs(d) / ring, 0, 1)
        dist = np.minimum(dist, np.abs(d))
        return d
    plate(2.4, 1.21, 0.95, 0.34, 0.004)
    for cx in (2.02, 2.78):
        plate(cx, 1.21, 0.10, 0.18, -0.022, 0.006)
    shade = np.zeros_like(height)
    for cx in (0.8, 2.4, 4.0, 5.6):
        d = plate(cx, 2.77, 0.62, 0.34, -0.012)
        slats = np.clip(np.sin((yy - 2.6) * 2 * np.pi / 0.055), 0, 1)
        height -= np.where(d > 0.03, 0.022 * slats, 0); shade = np.maximum(shade, np.where(d > 0.03, slats, 0))
    # painted marks, worn: warning stripes on the inner half of the walkway, a danger line, stencils
    wear = np.clip((fine * 0.8 + blot * 0.9 + 0.35 * np.exp(-dist / 0.05) - 1.08) * 6, 0, 1)
    band = (yy > 0.95) & (yy < 1.03) | (yy > 1.40) & (yy < 1.47)
    stripes = (yy > 0.665) & (yy < 0.855) & (((xx + yy * 1.0) / 0.32) % 1 < 0.5) & (((xx / RIM_LENGTH * 4) % 1) < 0.55)
    from PIL import Image, ImageDraw, ImageFont          # absent in Blender, which imports this module through uv()
    marks = Image.new("L", (N, rows), 0); draw = ImageDraw.Draw(marks)
    def stencil(text, x, y, size):
        font = ImageFont.truetype(str(STENCIL_FONT), int(size * px * 1.1))
        draw.text((x * px, y * px), text, fill=255, font=font, anchor="mm")
        for i in range(1, 7):                                    # bridges of the stencil
            draw.line([(x * px - 3 * size * px + i * size * px * 0.86, (y - size) * px), (x * px - 3 * size * px + i * size * px * 0.86, (y + size) * px)], fill=0, width=max(1, int(0.006 * px)))
    stencil("DANGER INTAKE", 4.0, 1.21, 0.155); stencil("NO STEP", 0.8, 1.21, 0.17); stencil("LF-02  LATCH", 2.4, 1.21, 0.085)
    stencil("TORQUE 480 Nm", 2.8, 2.08, 0.085); stencil("JACK POINT", 5.6, 2.08, 0.10); stencil("NO STEP", 5.6, 1.21, 0.14)
    text = np.asarray(marks, np.float32) / 255
    amber = np.clip(band + stripes, 0, 1).astype(np.float32) * (1 - wear) * (0.55 + 0.45 * blot)
    black = ((yy > 0.665) & (yy < 0.855) & (((xx / RIM_LENGTH * 4) % 1) < 0.55) & ~stripes).astype(np.float32) * (1 - wear)
    white = text * (1 - wear) * 0.85
    def down(mask, length):                                     # stains run down V; the image does not wrap that way
        padded = np.zeros((N, N), np.float32); padded[:rows] = mask
        return np.clip(drag(padded, length * px)[:rows], 0, 1)
    rust_from = washers * (blot > 0.45) + np.exp(-dist / 0.010) * (fine > 0.80)
    rust = np.clip((down(rust_from, 0.16) * 0.10 + washers * 0.75 * (blot > 0.42)) * np.clip(streak * 1.9 - 0.25, 0, 1) * 1.3, 0, 1)
    oil = np.clip((blot * 0.7 + grime * 0.6 - 0.86) * 5, 0, 1) * np.clip(1.6 - np.abs(yy - 0.75) * 1.7, 0.10, 1)
    soot = np.clip(1.15 - yy / 0.75, 0, 1) * (0.45 + 0.65 * grime) + 0.35 * np.clip((yy - 2.5) / 0.7, 0, 1) * grime
    leak = np.clip(down(np.exp(-dist / 0.012) * (fine > 0.72), 0.45) * 0.05, 0, 1) * np.clip(streak * 1.7 - 0.3, 0, 1)
    dirt = np.clip(0.55 * np.exp(-dist / 0.03) * (0.35 + grime) + 0.55 * leak + 0.62 * soot + 0.35 * grime * streak + 0.4 * washers * (1 - bolts), 0, 0.9)
    corner = np.minimum(np.abs(yy - 0.62), np.minimum(np.abs(yy - 1.80), np.abs(yy - 2.36)))    # the profile bends here: paint goes first
    chips = np.clip((1.05 * np.exp(-corner / 0.035) + 0.75 * np.exp(-dist / 0.022) + fine * 0.95 + grime * 0.35 - 1.50) * 8, 0, 1)
    chips = np.clip(chips + 0.65 * np.clip((scratch - 0.93) * 14, 0, 1) * (broad > 0.5) + 0.75 * np.clip((ringwise - 0.80) * 6, 0, 1) * (yy < 0.55), 0, 1)
    paint = (0.215 + 0.018 * tone + 0.035 * (broad - 0.5) + 0.02 * (fine - 0.5))[..., None] * np.array([0.90, 0.97, 1.06])
    paint = paint * (1 - 0.35 * (yy < 0.60))[..., None]
    for mask, colour in ((black, (0.045, 0.045, 0.045)), (amber, (0.78, 0.40, 0.07)), (white, (0.72, 0.72, 0.68))):
        paint = paint * (1 - mask[..., None]) + np.array(colour) * mask[..., None]
    primer = np.clip(chips * 1.6, 0, 1)[..., None]
    rgb = paint * (1 - 0.45 * primer * (1 - chips[..., None])) * (1 - chips[..., None]) + np.array([0.56, 0.55, 0.53]) * chips[..., None]
    rgb = rgb * (1 - bolts[..., None]) + np.array([0.40, 0.39, 0.37]) * bolts[..., None]
    rgb = rgb * (1 - rust[..., None]) + np.array([0.36, 0.165, 0.065]) * (0.6 + 0.6 * fine[..., None]) * rust[..., None]
    rgb = rgb * (1 - dirt[..., None] * np.array([0.70, 0.76, 0.82])) * (1 - 0.55 * oil[..., None]) * (1 - 0.72 * shade[..., None])
    rough = np.clip(0.44 + 0.07 * (grime - 0.5) + 0.05 * tone + 0.36 * dirt + 0.30 * rust - 0.14 * chips * (1 - dirt) - 0.24 * oil + 0.08 * (fine - 0.5), 0.12, 1)
    metal = np.clip(np.maximum(chips, bolts) * (1 - 0.7 * dirt) * (1 - rust) + 0.12, 0, 1) * (1 - 0.8 * np.maximum(amber, white))
    save("T_Rim_BaseColor", rgb ** (1 / 2.2)); save("T_Rim_ORM", np.dstack([np.clip(1 - 0.6 * np.exp(-dist / 0.02) - 0.3 * washers * (1 - bolts) - 0.6 * shade, 0, 1), rough, metal]))
    save("T_Rim_Normal", normal_map(height - 0.0010 * chips + 0.0012 * grime * rust, RIM_LENGTH))


def wear():
    """What age does to painted steel, tiled every 2.4 m over every part: R how easily paint chips here, G rust with its
    streaks, B oil and soot. The material compares R with the edge wear of the vertices."""
    rng = np.random.default_rng(97)
    fine, broad, blot, streak = noise(rng, 0.75), noise(rng, 1.8), noise(rng, 1.15), noise(rng, 0.9, sx=1.0, sy=12.0)
    scratch = np.maximum(noise(rng, 0.35, sx=1.0, sy=40.0), noise(rng, 0.35, sx=36.0, sy=1.0))
    chip = np.clip(0.62 * fine + 0.38 * broad + 0.35 * np.clip((scratch - 0.9) * 10, 0, 1) * broad, 0, 1)
    source = (noise(rng, 0.5) > 0.965).astype(np.float32)
    rust = np.clip(np.clip(drag(source, N * 0.09) * 0.16, 0, 1) * np.clip(streak * 1.8 - 0.3, 0, 1) + np.clip((blot - 0.72) * 3, 0, 1) * fine, 0, 1)
    save("T_Wear_ORM", np.dstack([chip, rust, np.clip(0.6 * blot + 0.4 * streak * broad, 0, 1)]), 2)


if __name__ == "__main__":
    OUT.mkdir(exist_ok=True)
    with ThreadPoolExecutor(2) as pool:
        for job in [pool.submit(f) for f in (hull, deck, mech, skin, trim, drone, rim, wear)]:
            job.result()
    print("textures", N, sorted(p.name for p in OUT.glob("*.png")))
