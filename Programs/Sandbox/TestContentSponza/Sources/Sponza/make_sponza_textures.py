"""Computes the textures of the courtyard. Every sheet tiles. The same script always writes the same bytes.

Usage: blender -b --factory-startup -P make_sponza_textures.py [-- <sheet> ...]     (Blender's Python has numpy)
Writes Textures/T_Sponza<sheet>_BC.png (base colour, sRGB) and _NRA.png: normal X and Y (+Y up the texture), roughness, occlusion
in alpha.
"""
import pathlib
import struct
import sys
import zlib

import numpy as np

OUT = pathlib.Path(__file__).resolve().parent / "Textures"
N = 1024
V, U = np.meshgrid((np.arange(N) + .5) / N, (np.arange(N) + .5) / N, indexing="ij")       # V grows downwards in the image


def noise(seed, low, high, slope=1.0, stretch=(1, 1)):
    """Tiling noise with the frequencies low..high (cycles per tile), mean 0, deviation 1."""
    f = np.fft.fft2(np.random.default_rng(seed).standard_normal((N, N))); k = np.fft.fftfreq(N) * N
    r = np.hypot(*np.meshgrid(k * stretch[1], k * stretch[0], indexing="ij")); band = np.where((r >= low) & (r <= high), 1 / np.maximum(r, 1) ** slope, 0)
    out = np.fft.ifft2(f * band).real; return (out - out.mean()) / out.std()


def smooth(lo, hi, x):
    t = np.clip((x - lo) / (hi - lo), 0, 1); return t * t * (3 - 2 * t)


def blur(x, radius):
    k = np.fft.fftfreq(N); g = np.exp(-2 * (np.pi * radius) ** 2 * (k[:, None] ** 2 + k[None, :] ** 2)); return np.fft.ifft2(np.fft.fft2(x) * g).real


def cells(rows, seed, columns, shift):
    """A bond of blocks: the distance to the nearest joint (in tiles) and a number for every block."""
    rng = np.random.default_rng(seed); wander = noise(seed + 50, 1, 24, 1.2)
    v = (V + .0006 * wander) % 1; u = (U + .0006 * np.roll(wander, 311, 1)) % 1
    row = np.minimum((v * rows).astype(int), rows - 1); down = v * rows - row; near, number = np.minimum(down, 1 - down) / rows, np.zeros((N, N), int)
    for r in range(rows):
        count = columns if isinstance(columns, int) else int(rng.integers(columns[0], columns[1] + 1)); cuts = np.arange(count) / count
        if not isinstance(columns, int):
            cuts = cuts + rng.uniform(-.13, .13, count) / count
        cuts = np.sort((cuts + shift * (r % 2) / count + (rng.uniform(0, 1) if not isinstance(columns, int) else 0)) % 1); here = row == r; x = u[here]
        index = np.searchsorted(cuts, x) - 1; left = np.where(index < 0, x + 1 - cuts[-1], x - cuts[index]); right = np.where(index + 1 >= count, cuts[0] + 1 - x, cuts[(index + 1) % count] - x)
        right = np.where(index < 0, cuts[0] - x, right); near[here] = np.minimum(near[here], np.minimum(left, right)); number[here] = r * 64 + index % count
    return near, number


def per_block(number, seed, spread):
    return np.random.default_rng(seed).normal(0, spread, 4096)[number % 4096]


def srgb(x):
    x = np.clip(x, 0, 1); return np.where(x <= .0031308, x * 12.92, 1.055 * np.maximum(x, 1e-9) ** (1 / 2.4) - .055)


def png(path, image):
    data = (np.clip(image, 0, 1) * 255 + .5).astype(np.uint8); h, w, c = data.shape; raw = np.zeros((h, 1 + w * c), np.uint8); left = data.reshape(h, w * c)
    raw[:, 0] = 1; raw[:, 1:] = left; raw[:, 1 + c:] -= left[:, :-c]                                      # the Sub filter
    chunk = lambda kind, body: struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, {3: 2, 4: 6}[c], 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw.tobytes(), 9)) + chunk(b"IEND", b""))


def write(name, tile, colour, height, rough):
    """colour is linear, height in metres over a tile of tile metres."""
    step = tile / N; dx = (np.roll(height, -1, 1) - np.roll(height, 1, 1)) / (2 * step); dy = (np.roll(height, 1, 0) - np.roll(height, -1, 0)) / (2 * step)
    length = np.sqrt(dx * dx + dy * dy + 1); occlusion = np.clip(1 - np.maximum(0, blur(height, 5) - height) / .004 * .55, .25, 1)
    OUT.mkdir(exist_ok=True); png(OUT / f"T_Sponza{name}_BC.png", srgb(colour)); png(OUT / f"T_Sponza{name}_NRA.png", np.stack([.5 - dx / length / 2, .5 - dy / length / 2, rough, occlusion], -1))
    print(name, "mean colour", np.round(colour.mean((0, 1)), 3), "roughness", round(float(rough.mean()), 3), [round((OUT / f"T_Sponza{name}_{k}.png").stat().st_size / 1e6, 2) for k in ("BC", "NRA")], "MB")


def tone(base, *layers):
    """base colour times 1 + the sum of (field, (r, g, b) weight)."""
    scale = sum(field[..., None] * np.array(weight) for field, weight in layers); return np.clip(np.array(base) * (1 + scale), .01, .95)


def grain(seed):
    return noise(seed, 1, 6, .5), noise(seed + 1, 6, 60, .9), noise(seed + 2, 60, 480, .5)


def ashlar():
    near, block = cells(8, 11, (4, 5), .5); broad, middle, fine = grain(100); near = near * 3.2
    joint = 1 - smooth(.0035, .0085, near + .0012 * middle); edge = 1 - smooth(.008, .030, near + .004 * middle)
    pits = smooth(1.9, 2.8, noise(120, 30, 200, .4)); warm = per_block(block, 1, .5); light = per_block(block, 2, .07)
    height = .0009 * middle + .00028 * fine + per_block(block, 3, .0009) - .0065 * joint - .0014 * edge - .0022 * pits
    colour = tone((.585, .505, .395), (light, (1, 1, 1)), (warm, (.02, .0, -.05)), (broad, (.035, .04, .05)), (middle, (.030, .032, .036)), (fine, (.020, .021, .022)), (joint, (-.34, -.36, -.38)), (edge, (-.05, -.055, -.06)), (pits, (-.25, -.27, -.30)))
    write("Ashlar", 3.2, colour, height, np.clip(.80 + .04 * middle * .5 + .10 * joint + per_block(block, 4, .02), 0, 1))


def stone():
    broad, middle, fine = grain(200); veins = 1 - smooth(.0, .10, np.abs(noise(220, 1, 14, 1.5))); pits = smooth(2.3, 3.0, noise(221, 40, 260, .3))
    height = .00035 * middle + .00012 * fine - .0012 * pits
    colour = tone((.63, .565, .465), (broad, (.03, .034, .042)), (middle, (.020, .022, .026)), (fine, (.012, .012, .013)), (veins, (-.05, -.065, -.085)), (pits, (-.18, -.20, -.22)))
    write("Stone", 2.0, colour, height, np.clip(.66 + .03 * middle + .05 * broad * .5, 0, 1))


def paver():
    near, block = cells(4, 31, 4, 0.0); near = near * 3.2; broad, middle, fine = grain(300); row, col = block // 64, block % 64
    dark = ((row + col) % 2).astype(float); joint = 1 - smooth(.0025, .0065, near + .0008 * middle); edge = 1 - smooth(.006, .022, near + .003 * middle)
    worn = smooth(-.4, 1.4, broad + .4 * middle); chips = smooth(2.2, 2.9, noise(320, 20, 160, .5))
    height = .00045 * middle * (1 - .5 * worn) + .00010 * fine + per_block(block, 6, .0007) - .0045 * joint - .0010 * edge - .0015 * chips
    pale, rosy = np.array((.56, .50, .41)), np.array((.40, .285, .215)); base = pale + (rosy - pale) * dark[..., None]
    scale = per_block(block, 7, .055)[..., None] * np.ones(3) + broad[..., None] * .035 + middle[..., None] * np.array((.034, .036, .040)) + fine[..., None] * .015 - joint[..., None] * .42 - edge[..., None] * .06 - chips[..., None] * .2
    write("Paver", 3.2, np.clip(base * (1 + scale), .01, .95), height, np.clip(.56 - .13 * worn + .04 * middle + .25 * joint, .2, 1))


def plaster():
    broad, middle, fine = grain(400); trowel = noise(420, 3, 60, 1.0, (1, 3)); crack = (1 - smooth(.0, .018, np.abs(noise(421, 1, 9, 1.3)))) * smooth(.6, 1.4, noise(422, 1, 5, .8)); stain = smooth(.7, 2.2, noise(423, 1, 10, 1.2))
    height = .0011 * trowel + .00022 * fine - .0016 * crack
    colour = tone((.69, .62, .50), (broad, (.022, .026, .034)), (trowel, (.014, .015, .018)), (fine, (.010, .010, .011)), (stain, (-.09, -.11, -.15)), (crack, (-.22, -.24, -.26)))
    write("Plaster", 3.0, colour, height, np.clip(.86 + .03 * trowel, 0, 1))


def wood():
    boards = 6; x = U * boards; plank = x.astype(int) % boards; near = np.minimum(x % 1, 1 - x % 1) / boards * 1.5; gap = 1 - smooth(.002, .006, near)
    fibre = noise(500, 8, 420, .75, (1, 22)); swirl = noise(501, 1, 10, 1.4, (1, 5)); ring = np.zeros((N, N))
    for b in range(boards):
        here = plank == b; ring[here] = np.sin(((x[here] % 1 - .5) * (5 + b % 3) + .55 * np.roll(swirl, 137 * b, 0)[here]) * np.pi * 2)
    height = .00045 * fibre + .00025 * ring - .0045 * gap; dark = per_block(plank + 9, 8, .10)
    colour = tone((.155, .088, .046), (dark, (1, 1, 1)), (ring, (.13, .14, .15)), (fibre, (.13, .14, .15)), (gap, (-.75, -.75, -.75)))
    write("Wood", 1.5, colour, height, np.clip(.62 + .05 * fibre + .2 * gap, 0, 1))


def clay():
    broad, middle, fine = grain(600); bloom = smooth(.5, 2.0, noise(620, 2, 24, 1.1)); soot = smooth(.9, 2.2, noise(621, 2, 16, 1.2))
    height = .0005 * middle + .00022 * fine
    colour = tone((.46, .185, .095), (broad, (.07, .08, .08)), (middle, (.05, .055, .06)), (fine, (.03, .03, .03)), (bloom, (.12, .42, .70)), (soot, (-.22, -.22, -.20)))
    write("Clay", 1.6, colour, height, np.clip(.83 + .03 * middle, 0, 1))


def fabric():
    threads = 128; a, b = U * threads, V * threads; over = ((a.astype(int) + b.astype(int)) % 2).astype(float)
    warp, weft = np.sin(np.pi * (a % 1)) ** .7, np.sin(np.pi * (b % 1)) ** .7; slub = noise(700, 4, 300, .7, (1, 26)) * .5 + noise(701, 4, 300, .7, (26, 1)) * .5
    lift = np.where(over > 0, warp * (.55 + .45 * np.sin(np.pi * (b % 1))), weft * (.55 + .45 * np.sin(np.pi * (a % 1)))); height = .00055 * lift + .00008 * slub
    shade = np.clip(.62 + .40 * lift + .06 * slub + .03 * noise(702, 1, 8, .8), .1, 1)
    write("Fabric", .5, np.repeat(shade[..., None], 3, 2), height, np.clip(.93 - .05 * lift, 0, 1))


SHEETS = {"Ashlar": ashlar, "Stone": stone, "Paver": paver, "Plaster": plaster, "Wood": wood, "Clay": clay, "Fabric": fabric}

if __name__ == "__main__":
    wanted = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    if unknown := [w for w in wanted if w not in SHEETS]:
        sys.exit(f"make_sponza_textures.py: no sheet {unknown[0]}\n{__doc__}")
    for sheet in wanted or SHEETS:
        SHEETS[sheet]()
