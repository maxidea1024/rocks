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
    size = data.shape[0]
    raw = np.zeros((size, size * 3 + 1), np.uint8)
    raw[:, 1:] = data.reshape(size, -1)
    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body))
    (OUT / f"{name}.png").write_bytes(
        b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 2, 0, 0, 0))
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


if __name__ == "__main__":
    OUT.mkdir(exist_ok=True)
    with ThreadPoolExecutor(2) as pool:
        for job in [pool.submit(f) for f in (hull, deck, mech, skin, drone)]:
            job.result()
    print("textures", N, sorted(p.name for p in OUT.glob("*.png")))
