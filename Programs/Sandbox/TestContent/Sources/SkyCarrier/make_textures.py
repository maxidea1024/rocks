"""Generates the tileable PBR texture sets of the sky carrier (numpy only, deterministic).

Usage: python make_textures.py [size]   (default 2048)
Each set writes T_<Set>_BaseColor (sRGB), T_<Set>_ORM (R AO, G roughness, B metallic) and
T_<Set>_Normal (+Y up, the glTF convention). Base colours are near neutral: materials tint them.
"""
import pathlib, struct, sys, zlib
from concurrent.futures import ThreadPoolExecutor
import numpy as np

OUT = pathlib.Path(__file__).resolve().parent / "Textures"
N = int(sys.argv[1]) if len(sys.argv) > 1 else 2048


def save(name, rgb):
    data = (np.clip(rgb, 0, 1) * 255 + 0.5).astype(np.uint8)
    raw = np.zeros((N, N * 3 + 1), np.uint8)
    raw[:, 1:] = data.reshape(N, -1)
    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body))
    (OUT / f"{name}.png").write_bytes(
        b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", N, N, 8, 2, 0, 0, 0))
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


def hull():
    tile = 16.0
    rng, height, tone, rv, dist = panels(11, tile, 1.5, 0.022, 0.004)
    grime, fine = noise(rng, 1.4), noise(rng, 0.7)
    streak = noise(rng, 1.1, sx=1.0, sy=14.0)
    seam = np.exp(-dist / 0.05)
    wear = np.clip((np.exp(-dist / 0.035) * 1.3 + fine * 0.8 - 1.45) * 4, 0, 1)
    dirt = np.clip(0.55 * grime * streak + 0.5 * seam * grime, 0, 1)
    base = 0.80 + 0.024 * tone + 0.010 * (fine - 0.5)
    base = base * (1 - 0.16 * dirt)
    rgb = np.dstack([base, base * (1 - 0.03 * dirt), base * (1 - 0.08 * dirt)])
    rgb = rgb * (1 - wear[..., None]) + np.array([0.60, 0.60, 0.61]) * wear[..., None]
    rough = np.clip(0.33 + 0.045 * rv + 0.20 * dirt + 0.05 * (fine - 0.5) - 0.10 * wear, 0.08, 1)
    ao = np.clip(1 - 0.55 * np.exp(-dist / 0.025), 0, 1)
    metal = np.clip(0.35 + 0.6 * wear, 0, 1)
    save("T_Hull_BaseColor", rgb); save("T_Hull_ORM", np.dstack([ao, rough, metal]))
    save("T_Hull_Normal", normal_map(height, tile))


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
    base = np.where(cup, 0.14, base); base = np.where(ring | bar, 0.52, base)
    height = height + 0.0035 * grit * ~cup - 0.035 * (cup & ~bar)
    rough = np.clip(0.86 + 0.02 * rv - 0.10 * grime * patches - 0.08 * skid * grime, 0.3, 1)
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
        for job in [pool.submit(f) for f in (hull, deck, mech, skin)]:
            job.result()
    print("textures", N, sorted(p.name for p in OUT.glob("*.png")))
