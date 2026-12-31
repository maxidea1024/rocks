#!/usr/bin/env python3
"""Builds the engine content of the sky carrier demo: /Game/SkyCarrier (Docs/Design/SkyCarrierDemo.ko.md).

Writes the cloud volume textures and the material sources, then runs RocksCommandlet to import them with the textures
and the exported meshes. Every texture is imported once; the mesh slots get instances of two parent materials. Asset
ids come from the names, so a rebuild gives the same assets.

Usage:   python make_carrier_content.py [--skip-import] [--only=<text>]   (--only reruns the steps whose path has the text)
Needs:   numpy, Pillow, Textures/ (make_textures.py, make_fighter_textures.py, make_hud_letters.py), Export/ (Blender: stage_export.py),
         RocksCommandlet (ROCKS_COMMANDLET, or the Debug build of this repository).
"""
import ast
import json
import math
import os
import pathlib
import shutil
import struct
import subprocess
import sys

import numpy as np
from PIL import Image

HERE = pathlib.Path(__file__).resolve().parent
PROJECT = HERE.parent
REPO = HERE.parents[3]
sys.dont_write_bytecode = True
sys.path.insert(0, str(REPO / "Programs/Sandbox/TestContent/Sources/Showcase"))
import cockpit_displays  # noqa: E402
import split_glass  # noqa: E402
import tunnel_path  # noqa: E402
from make_showcase import (Graph, ABS_SINE_MEAN, CARBON_WEAVE_DETAIL, asset_id, band_limit, param_id,  # noqa: E402  (the shared material
                           pattern_fade, write_glb as write_named_glb)                                                            # graph writer)


def write_glb(*mesh):
    write_named_glb(*mesh, "Rocks make_carrier_content.py")


ROOT = "/Game/SkyCarrier"
TOOL = os.environ.get("ROCKS_COMMANDLET", str(REPO / "out/dotnet-windows-commandlet-debug/bin/RocksCommandlet.exe"))
SETS = ("Hull", "Deck", "Mech", "Rim", "Fighter", "Skin", "Trim", "Drone", "Lifter")
# The aircraft come in one piece for the deck and in parts for flight: every exported file of these names is a mesh.
AIRCRAFT = ("SM_CarrierFighter", "SM_ReconDrone", "SM_StrikeDrone", "SM_AssaultLifter")
# The carrier is drawn in parts (split_ship.py): one mesh of its size gets too coarse a distance field and too few cards.
MESHES = (*(p.stem for p in sorted((HERE / "Export").glob("SM_SkyCarrier_Part*.glb"))), "SM_SkyCarrier_Grilles",
          "SM_LiftFan_Upper", "SM_LiftFan_Lower", "SM_CarrierTurret", "SM_CarrierTurret_Guns",
          *(p.stem for p in sorted((HERE / "Export").glob("SM_Tunnel_*.glb"))),
          *(p.stem for a in AIRCRAFT for p in sorted((HERE / "Export").glob(a + "*.glb"))))
# Jet flames: one generated mesh, imported once per look. core and edge colour, brightness, shock diamonds per length.
FLAMES = {"Lifter": ((1.0, 0.86, 0.66), (0.95, 0.26, 0.05), 11.0, 7.0), "Ship": ((0.55, 0.85, 1.0), (0.05, 0.24, 1.0), 9.0, 5.0), "Fighter": ((1.0, 0.86, 0.66), (0.95, 0.26, 0.05), 11.0, 7.0)}
ROUND_NOZZLES = {"JetFlame_Lifter": "JetFlameRound"}
# Heat haze behind each nozzle: how far (metres) the strongest eddies shift what is behind them.
HAZE = {"Ship": 4.0, "Fighter": 0.8}
# Turning lift fans: the blades are smeared into a disc. pitch hand of each rotor, as in stage_airframe.py rotor().
SPINS = {"Upper": 1, "Lower": -1}
# The letters of the cockpit instruments.
CONDENSED_FONT = REPO / "Engine/Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/RobotoCondensed-Bold.ttf"
ROTOR_RADIUS, ROTOR_HUB = 7.0, 7.0 * .28
# Rings of the flight course: colour and brightness of each state.
RINGS = {"Ahead": ((0.03, 0.42, 1.0), 5.0), "Next": ((1.0, 0.36, 0.02), 9.0), "Passed": ((0.05, 1.0, 0.22), 14.0)}
# Paint lost at the edges and rust in the crevices, per texture set ("" is every one colour part); the rest is 0.
WEAR = {"Hull": (1.0, 1.0), "Mech": (1.0, 1.0), "Deck": (0.6, 0.5), "Rim": (0.0, 0.5), "": (1.0, 1.0)}
# The belly is coated against the sky: hardly worn, its plates close in tone, soot that does not turn brown.
BELLY_LOOK = {"EdgeWear": 0.12, "Rust": 0.08, "BroadStrength": 0.25, "GrimeColor": 0.4}
WEAR_TILE = 2.4                                         # metres (make_textures.py wear)
SHAPE, EROSION, WEATHER = 128, 64, 512
# The demo has no baked lighting, so the meshes carry no lightmap UV channel.
MESH_SETTINGS = ("sourceLods[0].build.generateLightmapUVs=false",)
# Polyte draws a mesh only when every surface of it is opaque: every exported mesh but the panes (split_glass.py). The
# fallback mesh keeps every triangle, so the picture is the same with Polyte off.
POLYTE_SETTINGS = ("virtualGeometry.enabled=true", "virtualGeometry.fallbackTarget=PercentTriangles",
                   "virtualGeometry.fallbackPercentTriangles=1")


def surface_table():
    """MATERIALS of carrier_lib.py. That module needs Blender, so the table is read from its source."""
    for node in ast.parse((HERE / "carrier_lib.py").read_text(encoding="utf-8")).body:
        if isinstance(node, ast.Assign) and node.targets[0].id == "MATERIALS":
            return ast.literal_eval(node.value)
    sys.exit("make_carrier_content.py: carrier_lib.py has no MATERIALS table")


# --- cloud textures -------------------------------------------------------------------------------------------------

def worley(rng, n, cells, dims=3):
    """Tileable inverted cell noise in 0..1: 1 at the feature points, one point per cell."""
    points = np.stack(np.meshgrid(*[np.arange(cells)] * dims, indexing="ij"), -1) + rng.random((cells,) * dims + (dims,))
    axis = (np.arange(n) + .5) * cells / n
    grid = np.stack(np.meshgrid(*[axis] * dims, indexing="ij"), -1).astype(np.float32)
    cell = np.floor(grid).astype(int)
    best = np.full(grid.shape[:-1], 9.0, np.float32)
    for step in np.ndindex(*(3,) * dims):
        c = cell + np.array(step) - 1
        p = points[tuple(np.moveaxis(c % cells, -1, 0))] + (c - c % cells)
        best = np.minimum(best, ((p - grid) ** 2).sum(-1).astype(np.float32))
    return 1 - np.minimum(np.sqrt(best), 1)


def smooth_noise(rng, n, low, high, dims=3, slope=.6):
    """Tileable band-limited noise in 0..1 with energy between the two frequencies."""
    f = np.fft.fftfreq(n) * n
    r = np.sqrt(sum(a ** 2 for a in np.meshgrid(*[f] * dims, indexing="ij")))
    spectrum = np.fft.fftn(rng.standard_normal((n,) * dims)) * ((r >= low) & (r <= high)) / np.maximum(r, 1) ** (dims / 2 + slope)
    v = np.fft.ifftn(spectrum).real
    lo, hi = np.percentile(v, (1, 99))
    return np.clip((v - lo) / (hi - lo), 0, 1)


def save_volume(name, channels):
    n = channels[0].shape[0]
    rows = 1 << (n.bit_length() - 1) // 2
    data = (np.stack(channels, -1).clip(0, 1) * 255 + .5).astype(np.uint8)           # [z, y, x, channel]
    sheet = data.reshape(rows, n // rows, n, n, len(channels)).transpose(0, 2, 1, 3, 4).reshape(rows * n, n * (n // rows), -1)
    Image.fromarray(sheet).save(HERE / "Textures" / f"{name}.png")


def stretch(v):
    lo, hi = np.percentile(v, (1, 99))
    return np.clip((v - lo) / (hi - lo), 0, 1)


def lens_bokeh(n=256, fine=4):
    """T_LensBokeh: the opening of a lens with six blades, thin inside with a bright rim. Red is a little wider than blue, so colours part at the rim."""
    y, x = np.abs((np.mgrid[0:n * fine, 0:n * fine] + .5) / (n * fine) * 2 - 1); part = []
    for size in (.80, .775, .75):
        corner = .16; side = size - corner; fold = 2 * np.minimum(-3**.5 / 2 * y + .5 * x, 0); u, v = y + fold * 3**.5 / 2, x - fold * .5
        u = u - np.clip(u, -side / 3**.5, side / 3**.5); v = v - side; far = np.hypot(u, v) * np.sign(v) - corner                      # signed distance to a hexagon with round corners
        part.append((1 - np.clip(far / .024 + .5, 0, 1)) * (.30 + .70 * np.exp(-((far + .075) / .055)**2)))
    sheet = np.stack(part, -1).reshape(n, fine, n, fine, 3).mean((1, 3)); Image.fromarray((sheet * 255 + .5).astype(np.uint8)).save(HERE / "Textures/T_LensBokeh.png")


def cloud_textures():
    """Only large, round forms. A cell of a few texels reads as frosted glass once it covers the whole deck."""
    rng = np.random.default_rng(7)
    cells = lambda n, base, weights, dims=3: sum(w * worley(rng, n, base * 2 ** i, dims) for i, w in enumerate(weights))
    billow, puffs = smooth_noise(rng, SHAPE, 1, 8, 3, 1.0), cells(SHAPE, 3, (.6, .28, .12))
    save_volume("TV_CloudShape", [stretch(np.clip((billow - (puffs - 1)) / (2 - puffs), 0, 1)), stretch(puffs), billow])
    save_volume("TV_CloudErosion", [stretch(cells(EROSION, 3, (.6, .4))), stretch(cells(EROSION, 4, (.6, .4))), smooth_noise(rng, EROSION, 2, 12)])
    # R regions of higher and lower deck, G towers in the distance, B cumulus heads
    towers = np.clip((worley(rng, WEATHER, 7, 2) - .45) / .4, 0, 1) * smooth_noise(rng, WEATHER, 1, 6, 2)
    heads = stretch(.6 * worley(rng, WEATHER, 12, 2) + .4 * worley(rng, WEATHER, 25, 2))
    Image.fromarray((np.stack([smooth_noise(rng, WEATHER, 1, 14, 2, 1.0), towers, heads], -1).clip(0, 1) * 255 + .5).astype(np.uint8)
                    ).save(HERE / "Textures/T_CloudWeather.png")
    Image.fromarray(np.dstack([(tunnel_path.cloud_mask() * 255 + .5).astype(np.uint8)] * 3)).save(HERE / "Textures/T_CloudTunnel.png")


# --- generated meshes -------------------------------------------------------------------------------------------------

def flame_mesh(name, round_nozzle):
    """Two nested open shells, one metre wide, high and long, that trail towards the stern. U runs along the flame."""
    positions, normals, uvs, indices = [], [], [], []
    around, along = 40, 28
    for start, bulge, length in ((.47, .06, 1.0), (.30, .03, .62)):
        first = len(positions)

        def point(i, j):
            t, a = i / along, math.tau * j / around
            r = (start + bulge * math.sin(math.pi * min(1, t * 3))) * (1 - t) ** .55
            c, d = math.cos(a), math.sin(a)
            box = 1 if round_nozzle else (abs(c) ** 4 + abs(d) ** 4) ** -.25    # rounded box at the nozzle, round downstream
            r *= box + (1 - box) * min(1, t * 2.5)
            return np.array((r * c, r * d, t * length))

        for i in range(along + 1):
            for j in range(around + 1):
                e = .02
                du = point(min(i + e, along), j) - point(max(i - e, 0), j)
                dv = point(min(i, along - .05), j + e) - point(min(i, along - .05), j - e)
                n = np.cross(dv, du)
                positions.append(tuple(point(i, j))); normals.append(tuple(n / max(np.linalg.norm(n), 1e-9)))
                uvs.append((i / along * length, j / around))
        for i in range(along):
            for j in range(around):
                a = first + i * (around + 1) + j
                indices += [a, a + 1, a + around + 1, a + 1, a + around + 2, a + around + 1]
    (HERE / "Export").mkdir(exist_ok=True)
    write_glb(HERE / f"Export/{name}.glb", name, positions, normals, uvs, indices)


def haze_mesh():
    """The hot air behind a nozzle: a shell as wide as the nozzle (one metre) that opens as it mixes with the air around it."""
    around, along, widen = 40, 40, 1.1
    slope = math.atan(.5 * widen)
    positions, normals, uvs, indices = [], [], [], []
    for i in range(along + 1):
        t = i / along
        for j in range(around + 1):
            c, d = math.cos(math.tau * j / around), math.sin(math.tau * j / around)
            r = .5 * (1 + widen * t)
            positions.append((r * c, r * d, t)); normals.append((c * math.cos(slope), d * math.cos(slope), -math.sin(slope))); uvs.append((t, j / around))
    for i in range(along):
        for j in range(around):
            a = i * (around + 1) + j
            indices += [a, a + 1, a + around + 1, a + 1, a + around + 2, a + around + 1]
    write_glb(HERE / "Export/SM_JetHaze.glb", "SM_JetHaze", positions, normals, uvs, indices)


def boost_meshes():
    """The leap at the end of the course: a square that carries the pressure wave (one metre in radius, it looks at the viewer)
    and the cone of vapour round the aircraft, one metre long and wide, open towards the stern."""
    corners = ((-1, -1), (1, -1), (1, 1), (-1, 1))
    write_glb(HERE / "Export/SM_ShockWave.glb", "SM_ShockWave", [(x, y, 0.0) for x, y in corners], [(0.0, 0.0, 1.0)] * 4,
              [(.5 + .5 * x, .5 + .5 * y) for x, y in corners], [0, 1, 2, 0, 2, 3])
    around, along = 64, 20
    positions, normals, uvs, indices = [], [], [], []
    for i in range(along + 1):
        t = i / along
        r, slope = .12 + .88 * t ** .7, math.atan(.88 * .7 * max(t, .05) ** -.3)
        for j in range(around + 1):
            c, d = math.cos(math.tau * j / around), math.sin(math.tau * j / around)
            positions.append((r * c, r * d, t)); normals.append((c * math.cos(slope), d * math.cos(slope), -math.sin(slope))); uvs.append((t, j / around))
    for i in range(along):
        for j in range(around):
            a = i * (around + 1) + j
            indices += [a, a + 1, a + around + 1, a + 1, a + around + 2, a + around + 1]
    write_glb(HERE / "Export/SM_VaporCone.glb", "SM_VaporCone", positions, normals, uvs, indices)


def facing(positions, normals, triangle):
    """The triangle in the order whose front looks along the vertex normals."""
    a, b, c = (np.asarray(positions[i]) for i in triangle)
    return triangle if np.dot(np.cross(b - a, c - a), sum(np.asarray(normals[i]) for i in triangle)) >= 0 else triangle[::-1]


def spin_mesh(name, hand):
    """A fast rotor as the eye sees it: hub and a smeared disc, origin on the shaft. The disc leans its normals the way
    the blades are pitched, so the light it catches stays in place while the disc turns."""
    positions, normals, uvs, indices = [], [], [], []
    around = 96

    def sheet(rows, tilt):
        """rows of (radius, z, normal out, normal up, texture V)."""
        first = len(positions)
        for r, z, out, up, v in rows:
            for j in range(around + 1):
                a = math.tau * j / around
                radial, tangent = np.array((math.cos(a), math.sin(a), 0)), np.array((-math.sin(a), math.cos(a), 0)) * hand
                n = radial * out + np.array((0, 0, up)) - tangent * tilt(r) * up
                n /= np.linalg.norm(n)
                at = radial * r + np.array((0, 0, z))
                for value, into in ((at, positions), (n, normals)):          # Blender axes to those of write_glb
                    into.append((-value[1], value[2], -value[0]))
                uvs.append((j / around, v))
        for i in range(len(rows) - 1):
            for j in range(around):
                a = first + i * (around + 1) + j
                indices.extend(facing(positions, normals, (a, a + 1, a + around + 1)))
                indices.extend(facing(positions, normals, (a + 1, a + around + 2, a + around + 1)))

    R, hub = ROTOR_RADIUS, ROTOR_HUB
    lean = lambda r: .7 * math.tan(math.radians(46 - 26 * (r - hub) / (R - hub)))
    radii = [hub * .97 + (R - hub * .97) * i / 12 for i in range(13)]
    for side in (1, -1):
        sheet([(r, side * (.30 - .20 * (r - hub) / (R - hub)), 0, side, .28 + .72 * (r - hub) / (R - hub)) for r in radii], lean)
    sheet([(R, .10, 1, 0, 1), (R, -.10, 1, 0, 1)], lean)
    cap = [(.02, .95), (hub * .45, .86), (hub * .80, .60), (hub, .20), (hub, -.55), (hub * .76, -1.05), (hub * .36, -1.45), (.02, -1.55)]
    slopes = [math.atan2(b[0] - a[0], a[1] - b[1]) for a, b in zip(cap, cap[1:])]           # 0 looks out, pi / 2 up
    for (a, b), slope in zip(zip(cap, cap[1:]), slopes):
        sheet([(r, z, math.cos(slope), math.sin(slope), .27 * r / hub) for r, z in (a, b)], lambda r: 0)
    write_glb(HERE / f"Export/SM_LiftFan_{name}_Spin.glb", f"SM_LiftFan_{name}_Spin", positions, normals, uvs, indices)


def spin_textures():
    """The smeared disc: U runs round, V from the shaft to the tip. Five uneven soft lobes tell that and how fast it turns."""
    width, height = 1024, 512
    rng = np.random.default_rng(41)
    u, v = np.meshgrid((np.arange(width) + .5) / width, (np.arange(height) + .5) / height)
    t = np.clip((v - .28) / .72, 0, 1)
    swept = u * 5 + (.10 * np.sin(t * np.pi) - .20 * t * t) * 5 / math.tau * 2.2
    strength, offset = np.array((1.0, .50, .80, .38, .66)), np.array((0, .10, -.06, .08, -.10))
    lobe = np.floor(swept).astype(int) % 5
    phase = np.abs((swept + offset[lobe]) % 1 - .5) * 2
    blade = .05 + .95 * strength[lobe] * np.clip(1 - phase, 0, 1) ** 1.35
    # what the blades carry past the eye smears into circles
    circles = np.convolve(rng.standard_normal(height), np.ones(3) / 3, "same")[:, None]
    blade = np.clip(blade * (1 + .10 * circles) * (.80 + .20 * t), 0, 1)
    metal = np.array((.200, .210, .225)) * 2.3
    rgb = .010 + metal * blade[..., None]
    tip = np.clip((v - .952) * 160, 0, 1)[..., None]
    rgb = rgb * (1 - tip) + np.array((.80, .33, .02)) * (.08 + .92 * blade[..., None]) * tip
    root = np.clip((.305 - v) * 60, 0, 1)[..., None] * (v > .275)[..., None]                       # shade next to the hub
    rgb *= 1 - .7 * root
    hub = (v <= .275)[..., None]
    hubs = np.array((.050, .055, .062)) * (1 + .25 * circles[..., None]) * (1 + .5 * (np.abs(v - .125) < .006) + .5 * (np.abs(v - .215) < .006))[..., None]
    # The painted spiral of a jet engine spinner: the eye reads the turning from it.
    along = np.clip((v - .045) / .19, 0, 1)
    spiral = np.clip((.075 - np.abs((u - .80 * along) % 1 - .5)) * 60, 0, 1) * ((v > .045) & (v < .235))
    hubs = hubs * (1 - spiral[..., None]) + .62 * spiral[..., None]
    rgb = np.where(hub, hubs, rgb)
    metallic = np.where(hub[..., 0], .6 * (1 - spiral), (.45 + .55 * blade) * (1 - tip[..., 0]))
    rough = np.where(hub[..., 0], .48, .46 - .10 * blade + .15 * tip[..., 0])
    write = lambda name, x: Image.fromarray((np.clip(x, 0, 1) * 255 + .5).astype(np.uint8)).save(HERE / "Textures" / f"{name}.png")
    write("T_RotorSpin_BaseColor", rgb ** (1 / 2.2))
    write("T_RotorSpin_ORM", np.dstack([1 - .5 * root[..., 0], rough, metallic]))


def ring_mesh():
    """A ring of the flight course, one metre in radius, that looks along X: a neon tube, a fine inner hoop and eight
    pairs of brackets. V tells the parts apart: tube 0..1, hoop 2, brackets 3."""
    positions, normals, uvs, indices = [], [], [], []

    def tube(radius, thick, sides, start, end, count, v, flat=1.0):
        first = len(positions)
        for i in range(count + 1):
            a = start + (end - start) * i / count
            c, d = math.cos(a), math.sin(a)
            for j in range(sides + 1):
                b = math.tau * j / sides
                e, f = math.cos(b), math.sin(b)
                positions.append(((radius + thick * e) * c, (radius + thick * e) * d, thick * f * flat)); normals.append((e * c, e * d, f))
                uvs.append((a / math.tau, v(j / sides)))
        for i in range(count):
            for j in range(sides):
                a = first + i * (sides + 1) + j
                indices.extend(facing(positions, normals, (a, a + 1, a + sides + 1)))
                indices.extend(facing(positions, normals, (a + 1, a + sides + 2, a + sides + 1)))

    tube(1.05, .034, 12, 0, math.tau, 128, lambda t: t)
    tube(.985, .008, 6, 0, math.tau, 128, lambda t: 2)
    for i in range(8):
        for half in (-1, 1):
            middle = math.tau * (i + .5) / 8 + half * .075
            tube(1.15, .030, 4, middle - .055, middle + .055, 6, lambda t: 3, 2.2)
    write_glb(HERE / "Export/SM_CourseRing.glb", "SM_CourseRing", positions, normals, uvs, indices)


# --- materials ------------------------------------------------------------------------------------------------------

def texture_param(g, name, default, coordinates, sampler):
    node = g.add("Material.TextureSampleParameter2D", "TextureSampleParameter2DProperties",
                 {"texture": {"assetId": asset_id(default), "expectedClass": "Texture2D"}, "samplerType": sampler,
                  "samplerSource": "FromTextureAsset", "parameterName": name, "parameterId": param_id(g.name, name)})
    g.link(coordinates, node, "Coordinates")
    return node


def grime(g):
    """Vertex colour that multiplies the base colour, and how dirty the surface is (0..1)."""
    colour = g.add("Material.VertexColor")
    return colour["Result"], g.mul(g.one_minus(colour["R"]), g.scalar_param("GrimeStrength", 1.0))


def aged(g, base, metallic, rough, dirt, metres):
    """Service life on top of a painted surface: bare metal where the vertices say the edge is exposed (alpha), rust where
    dirt and water stay, oil that shines. metres is the texture coordinate in metres."""
    wear = g.texture("T_Wear_ORM", g.mul(metres, 1 / WEAR_TILE), "Masks")
    edge = g.one_minus(g.add("Material.VertexColor")["A"])
    chip = g.mul(g.saturate(g.mul(g.sub(g.add_(wear["R"], g.mul(edge, 0.52)), 1.06), 10.0)), g.scalar_param("EdgeWear", 0.0))
    rust = g.mul(g.saturate(g.mul(wear["G"], g.add_(g.mul(dirt, 0.75), g.mul(edge, 0.12)))), g.scalar_param("Rust", 0.0))
    oil = g.mul(g.saturate(g.mul(g.sub(wear["B"], 0.45), g.mul(dirt, 4.0))), g.scalar_param("Rust", 0.0))
    base = g.mul(g.lerp(base, (0.40, 0.39, 0.37), chip), g.one_minus(g.mul(oil, 0.35)))
    base = g.lerp(base, (0.115, 0.042, 0.014), rust)
    rough = g.lerp(g.sub(g.lerp(rough, 0.36, chip), g.mul(oil, 0.18)), 0.85, rust)
    return base, g.mul(g.lerp(metallic, 1.0, chip), g.one_minus(rust)), rough


def m_surface(g):
    uv = g.uv()
    orm = texture_param(g, "Orm", "T_Hull_ORM", uv, "Masks")
    # The same map read far larger breaks the repeat of the tile and gives plates their own age.
    broad = texture_param(g, "OrmBroad", "T_Hull_ORM", g.mul(g.uv(), 0.137), "Masks")
    age = g.mul(g.sub(broad["G"], g.scalar_param("BroadMean", 0.5)), g.scalar_param("BroadStrength", 0.8))
    tint, dirt = grime(g)
    base = g.mul(texture_param(g, "BaseColor", "T_Hull_BaseColor", uv, "Color")["RGB"], g.vector_param("Tint", (0.4, 0.4, 0.4)))
    base = g.mul(g.mul(base, g.lerp((1.0, 1.0, 1.0), tint, g.scalar_param("GrimeColor", 1.0))), g.sub(1.0, age))
    rough = g.add_(g.mul(orm["G"], g.scalar_param("RoughnessScale", 1.0)), g.add_(g.mul(age, 0.5), g.mul(dirt, 0.25)))
    metallic = g.mul(orm["B"], g.one_minus(g.mul(g.saturate(dirt), 0.55)))
    base, metallic, rough = aged(g, base, metallic, rough, dirt, g.mul(uv, g.scalar_param("TileMetres", 16.0)))
    g.surface("DefaultLit", BaseColor=base, Metallic=metallic,
              Roughness=g.op("Material.Clamp", "ClampProperties", {}, Input=rough, Min=0.08, Max=1.0), Specular=0.5,
              Normal=texture_param(g, "Normal", "T_Hull_Normal", uv, "Normal")["RGB"])
    g.out(AmbientOcclusion=g.mul(orm["R"], g.scalar_param("Occlusion", 1.0)))
    return "textured armour, deck and skin: tinted base colour, ORM, normal map, painted grime, large scale ageing, worn edges and rust", {}


def m_plain(g):
    tint, dirt = grime(g)
    base, metallic, rough = aged(g, g.mul(g.vector_param("Tint", (0.4, 0.4, 0.4)), tint), g.scalar_param("Metallic", 0.0),
                                 g.add_(g.scalar_param("Roughness", 0.5), g.mul(dirt, 0.2)), dirt, g.uv())
    g.surface("DefaultLit", BaseColor=base, Metallic=metallic, Roughness=g.saturate(rough), Specular=0.5,
              EmissiveColor=g.mul(g.vector_param("Emissive", (0.0, 0.0, 0.0)), g.scalar_param("EmissiveStrength", 0.0)))
    g.out(AmbientOcclusion=g.scalar_param("Occlusion", 1.0))
    return "one colour parts: paint, bare metal, rubber, lamps", {}


# The blast of a launch in the clothes of the crew. p is the place on the man at rest (cm, arms hanging, he looks at +Y), lee is how far the
# cloth looks downwind. The cloth only fills and swings outward: inward it would go through the leg.
FLUTTER_HEIGHT = """
float x = abs(p.x);
float legs = smoothstep(13.0, 30.0, p.z) * (1.0 - smoothstep(66.0, 90.0, p.z)) * (1.0 - smoothstep(28.0, 32.0, x));
float sleeves = smoothstep(22.0, 27.0, x) * smoothstep(91.0, 101.0, p.z) * (1.0 - smoothstep(122.0, 136.0, p.z));
float side = p.x > 0.0 ? 1.7 : 0.0;
float gust = 0.75 + 0.25 * sin(t * 5.3 + side * 2.0);
float wave = 0.55 * sin(p.z * 0.46 + p.y * 0.21 + t * 34.0 + side + 1.3 * sin(t * 6.1 + side)) + 0.45 * sin(p.z * 0.27 - p.x * 0.33 + t * 25.0 - side);
return amount * gust * saturate(lee * 0.4 + 0.6) * (legs * 2.2 + sleeves * 1.1) * (0.75 + 0.75 * wave);
"""
# The tilt of the shading normal by the slope of that height on the screen, in world space.
FLUTTER_TILT = """
float3 r1 = cross(dpy, n), r2 = cross(n, dpx);
float det = dot(dpx, r1);
return -sign(det) * (dhx * r1 + dhy * r2) / max(abs(det), 1e-6);
"""


def m_crew_cloth(g):
    """The clothes: m_crew that the wind moves."""
    height = lambda p, lee: g.custom("the wind in the cloth, cm", FLUTTER_HEIGHT, "Float1", p=p, lee=lee, t=g.time(), amount=g.scalar_param("Flutter", 0.12))

    def carry(value):
        """From the vertex to the pixel."""
        node = g.add("Material.VertexInterpolator")
        g.link(value, node, "Input")
        return node["PS"]

    place, normal = g.op("Material.PreSkinnedPosition"), g.vertex_normal()
    lee = g.dot(normal, g.vector_param("Wind", (-0.94, -0.30, 0.15)))
    over = height(carry(place), carry(lee))
    at = g.world_position()
    tilt = g.custom("slope of the wind waves", FLUTTER_TILT, "Float3", n=normal, dpx=g.ddx(at), dpy=g.ddy(at), dhx=g.ddx(over), dhy=g.ddy(over))
    comment, properties = m_crew(g, g.transform_vector(tilt, "World", "Tangent"))
    g.out(WorldPositionOffset=g.mul(normal, height(place, lee)))
    return comment + ", moved by the wind", {**properties, "traits.maxWorldPositionOffset": 4.0}


def m_crew(g, tilt=None):
    """Cloth and gear of the deck crew: baked sheets, and up close the threads of the cloth that no sheet has room for."""
    uv = g.uv()
    orm = texture_param(g, "Orm", "T_CrewCloth_ORM", uv, "Masks")
    normal = texture_param(g, "Normal", "T_CrewCloth_Normal", uv, "Normal")["RGB"]
    weave = g.texture("T_CrewWeave_Normal", g.mul(uv, g.scalar_param("WeaveTiles", CREW_WEAVE_TILES)), "Normal")["RGB"]
    slope = g.mul(g.mask(weave, "rg"), g.scalar_param("Weave", 1.0))
    if tilt is not None:
        slope = g.add_(slope, g.mask(tilt, "rg"))
    g.surface("DefaultLit", BaseColor=texture_param(g, "BaseColor", "T_CrewCloth_Shooter_BaseColor", uv, "Color")["RGB"], Metallic=orm["B"],
              Roughness=orm["G"], Specular=g.scalar_param("Specular", 0.5),
              Normal=g.normalize(g.append(g.add_(g.mask(normal, "rg"), slope), g.mask(normal, "b"))))
    g.out(AmbientOcclusion=orm["R"])
    return "clothes and gear of the deck crew", {"traits.twoSided": True}          # folds, cuffs and hems show the inside of the cloth


def m_canopy(g):
    edge = g.fresnel(4.0, 0.04)
    g.surface("DefaultLit", BaseColor=g.vector_param("Tint", (0.74, 0.40, 0.11)), Metallic=1.0, Roughness=0.05, Specular=0.5,
              Opacity=g.lerp(g.scalar_param("Opacity", 0.5), 0.92, edge))
    # Before the depth of field: drawn after it, the glass stays sharp on a blurred aircraft and jumps when the engine moves it.
    return "coated window glass, gold by default", {"traits.blendMode": "Translucent", "traits.applyCloudFogging": True,
                                         "traits.translucency.lightingMode": "SurfacePerPixelLighting",
                                         "traits.translucency.pass": "BeforeDepthOfField"}


def m_emblem(g):
    picture = g.texture("T_Emblem_BaseColor", g.uv(), "Color")
    g.surface("DefaultLit", BaseColor=picture["RGB"], Metallic=0.0, Roughness=g.texture("T_Emblem_ORM", g.uv(), "Masks")["G"], Specular=0.4,
              Opacity=picture["A"])
    return "squadron emblem, a decal painted on the plates of the hull", {"traits.domain": "DeferredDecal", "traits.blendMode": "Translucent"}


def m_display(g):
    return cockpit_displays.display(g, asset_id)


def m_hud(g):
    return cockpit_displays.hud(g, asset_id)


def m_carbon(g):
    """Woven carbon under clear lacquer, as M_CarbonFiber of the showcase. The texture coordinate is in metres: one strand is 1 cm."""
    uv = g.uv(100.0, 100.0)
    cell, f = g.floor(uv), g.frac(uv)
    parity = g.mul(g.frac(g.mul(g.add_(g.mask(cell, "r"), g.mask(cell, "g")), 0.5)), 2.0)
    weave = g.lerp(g.abs_(g.sin(g.mul(g.mask(f, "g"), 3.0))), g.abs_(g.sin(g.mul(g.mask(f, "r"), 3.0))), parity)
    weave = band_limit(g, weave, ABS_SINE_MEAN, pattern_fade(g, uv, CARBON_WEAVE_DETAIL, "rg"))
    tint, dirt = grime(g)
    g.surface("ClearCoat", BaseColor=g.mul(g.lerp((0.008, 0.008, 0.010), (0.080, 0.085, 0.090), weave), tint), Metallic=0.4,
              Roughness=g.lerp(0.55, 0.3, weave), ClearCoat=1.0, ClearCoatRoughness=g.add_(0.04, g.mul(dirt, 0.25)))
    return "carbon fibre of the cockpit and the hold", {}


def m_clouds(g):
    """Cloud sea under the ship. The wind moves the noise, not the ship."""
    def sample(name, coordinates, kind="VolumeTexture"):
        node = g.add("Material.TextureSample", "TextureSampleProperties",
                     {"texture": {"assetId": asset_id(name), "expectedClass": kind}, "samplerType": "Masks", "samplerSource": "FromTextureAsset",
                      "mipValueMode": "MipLevel", "constMipValue": 0})
        g.link(coordinates, node, "Coordinates")
        return node

    # The deck is a height field of cumulus heads whose surface three scales of volume noise push in and out, so the
    # billows stay round. Everything below is in metres above the layer bottom.
    world = g.world_position()
    wind = g.mul(g.time(), g.append(g.append(g.scalar_param("WindSpeed", 9000.0), 0.0), 0.0))
    p = g.mul(g.add_(world, wind), 0.01)
    z = g.sub(g.mul(g.mask(world, "b"), 0.01), g.scalar_param("LayerBottom", 1200.0))
    weather = sample("T_CloudWeather", g.mul(g.mask(p, "rg"), 1 / 26000), "Texture2D")
    away = g.mul(g.length(g.mask(world, "rg")), 0.01)
    base = g.add_(430.0, g.mul(g.mul(g.saturate(g.mul(weather["B"], 1.1)), g.add_(0.45, g.mul(weather["R"], 0.55))), 620.0))
    # Around the ship the deck keeps one height, so the ascent breaks through at the same moment every time. Towers grow
    # only far away and nothing passes through the ship.
    beyond = g.smoothstep(350.0, 1100.0, away)
    base = g.lerp(g.scalar_param("DeckAtShip", 950.0), base, beyond)
    base = g.add_(base, g.mul(g.mul(weather["G"], g.smoothstep(3500.0, 10000.0, away)), 1300.0))
    depth = g.sub(base, z)
    lumps = g.mul(g.sub(sample("TV_CloudShape", g.mul(p, 1 / 3100))["R"], 0.5), g.scalar_param("LumpHeight", 620.0))
    heads = g.mul(g.sub(sample("TV_CloudErosion", g.mul(p, 1 / 1500))["R"], 0.55), g.scalar_param("HeadHeight", 330.0))
    puffs = g.mul(g.sub(sample("TV_CloudErosion", g.mul(g.add_(p, 311.0), 1 / 430))["R"], 0.55), g.scalar_param("PuffHeight", 95.0))
    # The large lumps move the surface by hundreds of metres, so near the ship they keep only this share of their height.
    # The heads keep half and the puffs grow there, or the ship would rise out of a flat fog.
    lumps = g.mul(lumps, g.lerp(g.scalar_param("SwellAtShip", 0.15), 1.0, beyond))
    heads = g.mul(heads, g.lerp(0.5, 1.0, beyond))
    puffs = g.mul(puffs, g.lerp(1.6, 1.0, beyond))
    # Empty air is told by the lumps alone: the heads and the puffs rise at most 220 m above them. Most samples on the way to
    # the sun are such air, and they then cost three texture reads instead of all of them.
    coarse = g.saturate(g.div(g.add_(g.add_(depth, lumps), 220.0), 40.0))
    surface = g.add_(depth, g.add_(lumps, g.add_(heads, puffs)))
    density = g.mul(g.saturate(g.div(surface, g.scalar_param("EdgeSoftness", 70.0))), g.smoothstep(0.0, 220.0, z))
    # Small clouds on their own round the flight through the tunnel, flat below and round above. The map keeps them off the tubes.
    # They stay where the tunnel is: in the wind they would form and dissolve at the edges of the map within seconds.
    still = g.mul(world, 0.01)
    at = g.div(g.sub(g.mul(g.mask(world, "rg"), 0.01), tunnel_path.CLOUDS_CORNER), tunnel_path.CLOUDS_SIZE)
    aside = g.abs_(g.sub(at, 0.5))
    allowed = g.mul(sample("T_CloudTunnel", at, "Texture2D")["R"], g.step(g.max_(g.mask(aside, "r"), g.mask(aside, "g")), 0.5))
    height = g.sub(z, g.scalar_param("SmallCloudBase", 1830.0))
    share = g.div(height, g.scalar_param("SmallCloudHeight", 230.0))
    body = sample("TV_CloudErosion", g.mul(still, 1 / 1150))["R"]
    clump = g.add_(body, g.mul(g.sub(sample("TV_CloudErosion", g.mul(g.add_(still, 97.0), 1 / 260))["R"], 0.5), 0.30))
    bar = g.add_(g.lerp(1.5, g.scalar_param("SmallCloudCover", 0.60), allowed), g.mul(g.power(g.saturate(share), 2.0), 0.45))
    small = g.mul(g.saturate(g.mul(g.sub(clump, bar), 5.0)), g.smoothstep(0.0, 45.0, height))
    density = g.max_(density, small)
    # The fine noise adds at most 0.15.
    coarse = g.max_(coarse, g.mul(g.saturate(g.mul(g.sub(g.add_(body, 0.155), bar), 100.0)), g.mul(g.step(0.0, share), g.step(share, 1.0))))
    extinction = g.mul(density, g.scalar_param("Extinction", 0.022))

    fog = g.add("Material.SurfaceVolumetricFogCloud", "SurfaceVolumetricFogCloudProperties", {"emissiveOnly": False})
    g.link((0.985, 0.985, 0.985), fog, "Albedo")
    g.link(g.append(g.append(extinction, extinction), extinction), fog, "Extinction")
    g.link(fog, g.output, "Surface")
    out = g.add("Material.VolumetricAdvancedOutput", "VolumetricAdvancedOutputProperties",
                {"perSamplePhaseEvaluation": False, "multiScatteringApproximationOctaveCount": 2, "groundContribution": False,
                 "grayScaleMaterial": True, "rayMarchVolumeShadow": True, "clampMultiScatteringContribution": True})
    for pin, value in (("PhaseG", 0.62), ("PhaseG2", -0.18), ("PhaseBlend", 0.35), ("MultiScatteringContribution", 0.7),
                       ("MultiScatteringOcclusion", 0.32), ("MultiScatteringEccentricity", 0.5), ("ConservativeDensity", coarse)):
        g.link(value, out, pin)
    return "cloud deck of cumulus heads with towers in the distance, moved by wind", {"traits.domain": "Volume", "traits.blendMode": "Additive", "usage.vertexInputs": ""}


def m_flame(g):
    """Jet flame: bright where the shell faces the camera, fading along U, with standing shock diamonds."""
    u = g.mask(g.uv(), "r")
    left = g.saturate(g.one_minus(u))
    facing = g.saturate(g.one_minus(g.fresnel(1.0, 0.0)))
    flow = g.add_(g.mul(g.uv(), (0.9, 1.0)), g.mul(g.time(), (-2.6, 0.13)))
    noise = g.texture("T_CloudWeather", flow, "Masks")["B"]
    # The gas rolls: the pattern slides back and forth along the flame, more towards its open end.
    u = g.saturate(g.add_(u, g.mul(g.mul(g.sub(noise, 0.5), g.scalar_param("Roll", 0.22)), g.smoothstep(0.05, 0.5, u))))
    left = g.saturate(g.one_minus(u))
    wave = g.add_(g.mul(g.cos(g.mul(u, g.scalar_param("Diamonds", 5.0))), 0.5), 0.5)
    diamonds = g.mul(g.power(wave, 3.0), g.power(left, 2.0))
    body = g.mul(g.mul(g.power(facing, 1.7), g.power(left, 2.2)), g.smoothstep(0.0, 0.03, u))
    glow = g.mul(g.mul(body, g.add_(0.45, g.mul(diamonds, 1.3))), g.add_(0.65, g.mul(noise, 0.7)))
    colour = g.lerp(g.vector_param("Edge", (0.05, 0.24, 1.0)), g.vector_param("Core", (0.55, 0.85, 1.0)), g.saturate(g.mul(glow, 1.4)))
    g.surface("Unlit", EmissiveColor=g.mul(colour, g.mul(glow, g.scalar_param("Strength", 9.0))))
    return "jet flame", {"traits.blendMode": "Additive", "traits.twoSided": True, "traits.applyCloudFogging": True}


def m_haze(g):
    """Hot air behind a nozzle: draws nothing itself, only bends the picture behind it."""
    def view(name, pin="Property"):
        return g.add("Material.ViewProperty", "ViewPropertyProperties", {"property": name})[pin]
    def depth_at(offset):
        node = g.add("Material.SceneDepth", "SceneDepthProperties", {"inputMode": "OffsetFraction"})
        g.link(offset, node, "Input")
        return node["Result"]
    u = g.mask(g.uv(), "r")
    # The square starts softly at the outline of the plume, where the wall turns away as a square root: a plain cosine draws the
    # outline as a hard line. The quotient keeps most of the push when the camera looks along the plume.
    square = g.power(g.saturate(g.one_minus(g.fresnel(1.0, 0.0))), 2.0)
    facing = g.div(g.mul(square, 1.5), g.add_(square, 0.5))
    amount = g.mul(g.mul(facing, g.saturate(g.one_minus(u))), g.smoothstep(0.0, 0.12, u))
    # Eddies carried away from the nozzle: R is smooth noise, wide for the rolls and finer for the shimmer on them (the cells
    # in B have creases, which show as cuts). Two samples far apart push sideways and up. The push stays below the length of
    # its own waves, otherwise the picture tears into bits.
    def eddies(channel, scale, speed, away):
        at = g.add_(g.mul(g.uv(), scale), g.mul(g.time(), speed))
        return g.append(g.texture("T_CloudWeather", at, "Masks")[channel], g.texture("T_CloudWeather", g.add_(at, away), "Masks")[channel])
    big, small = eddies("R", (2.0, 1.0), (-2.9, 0.06), (0.37, 0.61)), eddies("R", (3.4, 2.0), (-4.6, -0.07), (0.53, 0.29))
    push = g.add_(g.sub(big, 0.5), g.mul(g.sub(small, 0.5), 0.15))
    # The offset pin counts in 0.00023 screen widths per output pixel (UE), and the same air bends the picture less from farther
    # away. 2174 / output width turns metres at one metre distance into that unit at every resolution.
    metres = g.max_(g.mul(g.op("Material.PixelDepth"), 0.01), 1.0)
    # The long plume of a burner reaches past the camera, whose near plane cuts the shell open: no push at the cut.
    amount = g.mul(amount, g.smoothstep(6.0, 18.0, metres))
    shift = g.scalar_param("Shift", 0.45)
    unit = g.div(g.mul(view("ResolutionFraction"), 2174.0), g.mask(view("ViewSize"), "r"))
    reach = g.div(g.mul(shift, unit), metres)
    g.surface("Unlit", EmissiveColor=(0.0, 0.0, 0.0), Opacity=0.0)
    # Air bends what is far behind it, not the aircraft around the nozzle: nothing up to 30 m behind the plume, all of it 30 m later.
    # Two nozzles with two walls each push one after another, and the engine tests each push alone. So the picture is also tested
    # at the distance all of them reach together (and at half of it, for a softer end): near things there stop the push here.
    def clear(depth):
        return g.saturate(g.mul(g.sub(g.sub(depth, g.op("Material.PixelDepth")), 3000.0), 1.0 / 3000.0))
    around = g.mul(view("TanHalfFieldOfView", "InvProperty"), g.div(g.mul(shift, 0.5), metres))
    def ring(size):
        near = [clear(depth_at(g.mul(around, (x * size, y * size)))) for x, y in ((1.0, 0.0), (-1.0, 0.0), (0.0, 1.0), (0.0, -1.0))]
        return g.min_(g.min_(near[0], near[1]), g.min_(near[2], near[3]))
    inner = ring(0.5)
    behind = g.mul(g.min_(clear(g.op("Material.SceneDepth", "SceneDepthProperties", {})), inner), g.add_(g.mul(ring(1.0), 0.5), 0.5))
    g.out(Refraction=g.append(g.mul(push, g.mul(g.mul(amount, behind), reach)), 0.0))
    return "heat haze behind a jet nozzle", {"traits.blendMode": "Translucent", "traits.twoSided": True, "traits.refractionMethod": "Offset2D",
            "traits.refractionDepthBias": 80.0}  # a pixel is never pushed onto something nearer than 80 * 80 / 2 cm behind the air


def m_wave(g):
    """A pressure wave seen face on: a ring that bends the picture outwards, with a weaker trough behind it. Shift is in metres.
    Clouds have little to bend, so the squeezed air of the front also carries a thin band of mist."""
    at = g.sub(g.mul(g.uv(), 2.0), 1.0)
    radius = g.max_(g.length(at), 0.001)
    def bell(middle, width):
        x = g.div(g.sub(radius, middle), width)
        return g.power(g.saturate(g.one_minus(g.mul(x, x))), 2.0)
    push = g.sub(bell(0.74, 0.26), g.mul(bell(0.36, 0.22), 0.35))
    # A pixel pushed off the screen is not bent at all, which shows as a cut: the push fades towards the edges of the picture.
    screen = g.add("Material.ScreenPosition")["ViewportUV"]
    edges = g.smoothstep(0.0, 0.12, g.min_(screen, g.one_minus(screen)))
    inside = g.mul(g.mask(edges, "r"), g.mask(edges, "g"))
    view = lambda name: g.add("Material.ViewProperty", "ViewPropertyProperties", {"property": name})["Property"]
    metres = g.max_(g.mul(g.op("Material.PixelDepth"), 0.01), 1.0)
    unit = g.div(g.mul(view("ResolutionFraction"), 2174.0), g.mask(view("ViewSize"), "r"))       # as in m_haze
    # What flies in front of the wave or just behind it stays whole.
    behind = g.saturate(g.div(g.sub(g.op("Material.SceneDepth", "SceneDepthProperties", {}), g.op("Material.PixelDepth")), 2500.0))
    shred = g.texture("T_CloudWeather", g.add_(g.mul(at, 0.45), g.mul(g.time(), (0.11, 0.07))), "Masks")["R"]
    front = g.mul(g.smoothstep(0.62, 0.84, radius), g.one_minus(g.smoothstep(0.84, 0.94, radius)))
    g.surface("DefaultLit", BaseColor=(0.92, 0.94, 0.97), Metallic=0.0, Roughness=1.0, Specular=0.0,
              Opacity=g.saturate(g.mul(g.mul(front, g.mul(behind, g.add_(g.mul(g.smoothstep(0.25, 0.75, shred), 0.4), 0.6))), g.scalar_param("Mist", 0.0))))
    # The picture moves outwards when a pixel reads what lies further in.
    offset = g.mul(g.mul(g.div(g.sub((0.0, 0.0), at), radius), g.mul(push, g.mul(behind, inside))), g.div(g.mul(g.scalar_param("Shift", 1.0), unit), metres))
    g.out(Refraction=g.append(offset, 0.0))
    return "pressure wave of the leap", {"traits.translucency.lightingMode": "VolumetricNonDirectional", "traits.blendMode": "Translucent", "traits.twoSided": True, "traits.refractionMethod": "Offset2D",
            "traits.refractionDepthBias": 80.0}


def m_vapor(g):
    """Vapour that the shock squeezes out of the air round the aircraft: densest in the middle of the cone, torn at its open end."""
    u = g.mask(g.uv(), "r")
    noise = g.texture("T_CloudWeather", g.add_(g.mul(g.uv(), (0.35, 2.0)), g.mul(g.time(), (-1.6, 0.0))), "Masks")["R"]
    body = g.mul(g.smoothstep(0.0, 0.35, u), g.one_minus(g.smoothstep(0.45, 1.0, g.add_(u, g.mul(g.sub(noise, 0.5), 0.5)))))
    soft = g.saturate(g.mul(g.one_minus(g.fresnel(1.0, 0.0)), 2.0))
    g.surface("DefaultLit", BaseColor=(0.92, 0.94, 0.97), Metallic=0.0, Roughness=1.0, Specular=0.0,
              Opacity=g.saturate(g.mul(g.mul(body, soft), g.scalar_param("Amount", 0.5))))
    return "cone of vapour round the leaping aircraft", {"traits.blendMode": "Translucent", "traits.twoSided": True, "traits.applyCloudFogging": True,
                                                         "traits.translucency.lightingMode": "VolumetricNonDirectional"}


def m_rotor(g):
    orm = g.texture("T_RotorSpin_ORM", g.uv(), "Masks")
    g.surface("DefaultLit", BaseColor=g.texture("T_RotorSpin_BaseColor", g.uv(), "Color")["RGB"], Metallic=orm["B"], Roughness=orm["G"], Specular=0.5)
    g.out(AmbientOcclusion=orm["R"])
    return "lift fan at speed: blades smeared into a disc", {}


def m_course_ring(g):
    """Neon of the flight course: light runs round the tube, the brackets pulse towards the pilot's line."""
    u, v = g.mask(g.uv(), "r"), g.mask(g.uv(), "g")
    run = g.power(g.add_(g.mul(g.sin(g.sub(g.mul(u, 16.0), g.mul(g.time(), 1.6))), 0.5), 0.5), 2.0)
    pulse = g.add_(g.mul(g.sin(g.mul(g.time(), 1.3)), 0.35), 0.65)
    bracket = g.step(2.5, v)
    light = g.lerp(g.add_(0.55, g.mul(run, 0.9)), pulse, bracket)
    # looking into the tube shows its white core
    core = g.mul(g.power(g.saturate(g.one_minus(g.fresnel(1.0, 0.0))), 3.0), g.one_minus(bracket))
    colour = g.lerp(g.vector_param("Colour", (0.03, 0.42, 1.0)), (1.0, 1.0, 1.0), g.mul(core, 0.45))
    g.surface("Unlit", EmissiveColor=g.mul(colour, g.mul(light, g.scalar_param("Strength", 5.0))))
    return "ring of the flight course", {}


PARENTS = {"M_CarrierRotor": m_rotor, "M_CourseRing": m_course_ring, "M_JetFlame": m_flame, "M_JetHaze": m_haze, "M_ShockWave": m_wave, "M_VaporCone": m_vapor, "M_CarrierSurface": m_surface, "M_CarrierPlain": m_plain, "M_CarrierCanopy": m_canopy, "M_CarrierEmblem": m_emblem, "M_CarrierDisplay": m_display, "M_CarrierHud": m_hud, "M_CarrierCarbon": m_carbon, "M_CarrierClouds": m_clouds, "M_CarrierCrew": m_crew, "M_CarrierCrewCloth": m_crew_cloth}


# The deck crew: one skinned mesh for three people, who differ in their colours. A sheet of cloth is 3.13 m wide and a
# tile of the weave 25.6 mm (make_crew_weave).
CREW = "SK_CarrierCrew"
CREW_ROLES = ("Shooter", "Director", "Checker")
CREW_SHEETS = {"Cloth": {"Weave": 0.8, "Specular": 0.3}, "Gear": {"Weave": 0.0, "Specular": 0.5}}
CREW_WEAVE_TILES = 122.0
CREW_PARENTS = {"Cloth": "M_CarrierCrewCloth", "Gear": "M_CarrierCrew"}
# Polyte culls by the box of the asset: it has to hold the arms at full stretch, not only the pose of the file (cm).
CREW_REACH = tuple(f"{side}BoundsExtension.{axis}={reach}" for side, reach in (("positive", 60), ("negative", 60)) for axis in "xyz")


def make_crew_weave():
    """Twill of 32 threads across and 32 down per tile: every thread goes over two and under two, one step on per row."""
    n, threads = 512, 32
    v, u = np.mgrid[0:n, 0:n] / n * threads
    row, col = np.floor(v).astype(int), np.floor(u).astype(int)
    over = ((col + row) % 4) < 2                                                    # the warp lies on top
    along = lambda x, start: np.sin(np.pi * np.clip(((x - start) % 4) / 2, 0, 1))   # a float rises and dives over its two crossings
    rng = np.random.default_rng(46)
    thick = 1 + 0.10 * rng.standard_normal(threads)[col] * over + 0.10 * rng.standard_normal(threads)[row] * ~over
    warp = np.sqrt(np.clip(1 - ((u % 1) * 2 - 1) ** 2, 0, 1)) * (0.45 + 0.55 * along(v, -col))
    weft = np.sqrt(np.clip(1 - ((v % 1) * 2 - 1) ** 2, 0, 1)) * (0.45 + 0.55 * along(u, 2 - row))
    height = np.where(over, warp, weft) * thick * 0.10                                  # mm
    texel = 25.6 / n
    dx = (np.roll(height, -1, 1) - np.roll(height, 1, 1)) / (2 * texel)
    dy = (np.roll(height, 1, 0) - np.roll(height, -1, 0)) / (2 * texel)                 # image row 0 is the top
    normal = np.dstack([-dx, -dy, np.ones_like(dx)])
    normal /= np.linalg.norm(normal, axis=2, keepdims=True)
    Image.fromarray(((normal * 0.5 + 0.5) * 255 + 0.5).astype(np.uint8)).save(HERE / "Textures/T_CrewWeave_Normal.png")


# slots that take a parent material as it is
WHOLE = {"CanopyGlass": "M_CarrierCanopy", "CockpitDisplay": "M_CarrierDisplay", "HudGlass": "M_CarrierHud", "Carbon": "M_CarrierCarbon"}


def material_sources():
    (HERE / "Materials").mkdir(exist_ok=True)
    for name, build in PARENTS.items():
        g = Graph(name)
        comment, properties = build(g)
        text = g.document("Sky carrier demo: " + comment, properties)
        if properties.get("usage.vertexInputs") == "":
            text = text.replace('    "usage.vertexInputs": "",\n', "").replace(',\n    "usage.vertexInputs": ""', "")
        (HERE / "Materials" / f"{name}.rmaterial").write_text(text, encoding="utf-8", newline="\n")


def instance(name, parent, scalars, vectors, textures):
    args = ["asset-new", "MaterialInstance", f"{ROOT}/Materials/{name}", f"--asset-id={asset_id(name)}", f"parent={ROOT}/Materials/{parent}"]

    def key(field, i, param):
        return [f"{field}[{i}]={{}}", f"{field}[{i}].key.ownerAssetId={asset_id(parent)}", f"{field}[{i}].key.parameterId={param_id(parent, param)}"]

    for i, (param, value) in enumerate(scalars.items()):
        args += key("scalarOverrides", i, param) + [f"scalarOverrides[{i}].value={value:g}"]
    for i, (param, value) in enumerate(vectors.items()):
        args += key("vectorOverrides", i, param) + [f"vectorOverrides[{i}].value.{c}={v:g}" for c, v in zip("rgba", (*value, 1))]
    for i, (param, value) in enumerate(textures.items()):
        args += key("textureOverrides", i, param) + [f"textureOverrides[{i}].value={ROOT}/Textures/{value}"]
    return args


# --- import ---------------------------------------------------------------------------------------------------------

# "Unholy Surge" by vitalezzz, public domain (CC0): https://opengameart.org/content/unholy-surge
MUSIC = "Music/UnholySurge.flac"
# "Vltava" (The Moldau) by Bedrich Smetana, played by the Musopen Symphony, public domain:
# https://commons.wikimedia.org/wiki/File:Smetana_-_M%C3%A1_Vlast_-_Vltava_(Musopen_Symphony).flac (sha1 503422b5cdbde1266b1ffd92390a0aa4d7462e27)
# Its springs, the theme of the river and the hunt, up to where the music fades by itself:
# ffmpeg -ss 45 -t 180 -i <the original> -map 0:a -map_metadata -1 -c:a flac -sample_fmt s16 Music/Vltava.flac
GLIDE = "Music/Vltava.flac"
# Long sounds that follow the tour: the radio comes from make_radio.py.
TRACKS = {"S_CarrierTheme": MUSIC, "S_CarrierGlide": GLIDE, "S_CarrierRadio": "Radio/CarrierRadio.flac"}


def run(args):
    done = subprocess.run([TOOL, *args, f"--project={PROJECT}"], cwd=REPO, capture_output=True, text=True, encoding="utf-8")
    if done.returncode:
        sys.exit(f"make_carrier_content.py: {' '.join(args[:3])} failed ({done.returncode})\n{done.stdout[-3000:]}{done.stderr[-3000:]}")
    return done.stdout


def slots(glb):
    data = glb.read_bytes()
    document = json.loads(data[20:20 + struct.unpack("<I", data[12:16])[0]])
    return [m["name"] for m in document["materials"]]


def imports(only):
    wanted = lambda path: only in path

    def fresh(path):
        """An asset is rebuilt from nothing: old packages of the path go first, with what an interrupted import left behind."""
        folder, name = (PROJECT / "Content" / path.removeprefix("/Game/")).parent, path.rsplit("/", 1)[1]
        for old in (*folder.glob(name + ".rasset"), *folder.glob(name + "_Material_*.rasset")):
            old.unlink()

    textures = [(f"T_{s}_{kind}", options) for s in SETS for kind, options in (
        ("BaseColor", []), ("ORM", ["--compressionSettings=Masks", "--srgb=false"]),
        ("Normal", ["--compressionSettings=Normalmap", "--flipGreenChannel=true"]))]
    mask = ["--compressionSettings=Masks", "--srgb=false"]
    textures += [("T_CloudWeather", mask), ("T_CloudTunnel", mask + ["--mipGenSettings=NoMipmaps"]), ("TV_CloudShape", mask + [f"--volume-tile={SHAPE}x{SHAPE}"]),
                 ("TV_CloudErosion", mask + [f"--volume-tile={EROSION}x{EROSION}"])]
    textures += [("T_Wear_ORM", mask), ("T_RotorSpin_BaseColor", []), ("T_RotorSpin_ORM", mask),
                 ("T_CourseHud", ["--compressionSettings=EditorIcon", "--lodGroup=UI", "--mipGenSettings=NoMipmaps"])]
    textures += [("T_Emblem_BaseColor", []), ("T_Emblem_ORM", mask),
                 ("T_CockpitGlyphs", ["--compressionSettings=Grayscale", "--srgb=false", "--mipGenSettings=NoMipmaps"])]
    normal = ["--compressionSettings=Normalmap", "--flipGreenChannel=true"]
    textures += [("T_CrewWeave_Normal", normal), ("T_LensBokeh", ["--compressionSettings=BC7", "--srgb=false"])]
    for sheet in CREW_SHEETS:
        textures += [(f"T_Crew{sheet}_ORM", mask), (f"T_Crew{sheet}_Normal", normal), *((f"T_Crew{sheet}_{role}_BaseColor", []) for role in CREW_ROLES)]
    for name, options in textures:
        path = f"{ROOT}/Textures/{name}"
        if wanted(path):
            fresh(path)
            run(["asset-import", path, f"{HERE.relative_to(REPO).as_posix()}/Textures/{name}.png", f"--asset-id={asset_id(name)}", *options])
    for name in PARENTS:
        path = f"{ROOT}/Materials/{name}"
        if wanted(path):
            fresh(path)
            run(["asset-import", path, f"{HERE.relative_to(REPO).as_posix()}/Materials/{name}.rmaterial", f"--asset-id={asset_id(name)}"])
    table, used = surface_table(), {s: None for m in MESHES for s in slots(HERE / "Export" / f"{m}.glb")}
    instance_of = {}
    for slot in used:
        texture_set, tile, tint, metallic, roughness, emissive, strength = table[slot]
        name = instance_of[slot] = WHOLE.get(slot, f"MI_{slot}")
        if slot in WHOLE:
            continue
        looks = {name: BELLY_LOOK if slot.startswith("Belly") else {}}
        if slot.startswith("Tunnel"):
            # The sky light knows no walls: what stands inside the tunnel says itself that it does not see the sky. Radia works
            # the walls out by itself and would lose the lamps' bounced light to this, so the tunnel swaps to _Open under it.
            looks = {name: {"Occlusion": 0.04}, f"{name}_Open": {"Occlusion": 1.0}}
        for name, shade in looks.items():
            if not wanted(f"{ROOT}/Materials/{name}"):
                continue
            fresh(f"{ROOT}/Materials/{name}")
            if slot == "SmokedGlass":
                run(instance(name, "M_CarrierCanopy", {"Opacity": 0.28}, {"Tint": tint}, {}))
            elif texture_set:
                chips, rust = WEAR.get(texture_set, (0.0, 0.0))
                broad = 0 if texture_set in ("Fighter", "Lifter", "Rim") else 0.8          # one unwrapped sheet, not a tile
                mean = float(np.asarray(Image.open(HERE / f"Textures/T_{texture_set}_ORM.png"))[..., 1].mean() / 255)
                run(instance(name, "M_CarrierSurface", {"BroadStrength": broad, "BroadMean": round(mean, 4), "TileMetres": tile or 6.4,
                                                           "EdgeWear": chips, "Rust": rust, **shade}, {"Tint": tint},
                             {"BaseColor": f"T_{texture_set}_BaseColor", "Orm": f"T_{texture_set}_ORM", "OrmBroad": f"T_{texture_set}_ORM",
                              "Normal": f"T_{texture_set}_Normal"}))
            else:
                chips, rust = (0.0, 0.0) if emissive or slot in ("Glass", "Rubber") else WEAR[""]
                run(instance(name, "M_CarrierPlain", {"Metallic": metallic, "Roughness": roughness, "EmissiveStrength": strength,
                                                      "EdgeWear": chips, "Rust": rust, **shade},
                             {"Tint": tint, "Emissive": emissive or (0, 0, 0)}, {}))
    for name in MESHES:
        path = f"{ROOT}/Meshes/{name}"
        if not wanted(path):
            continue
        fresh(path)
        glb = HERE / "Export" / f"{name}.glb"
        made = run(["asset-import", path, glb.relative_to(REPO).as_posix(), f"--asset-id={asset_id(name)}"])
        run(["asset-set", path, *[f"materialSlots[{i}].material={ROOT}/Materials/{instance_of[s]}" for i, s in enumerate(slots(glb))], *MESH_SETTINGS,
             *(() if set(slots(glb)) & set(split_glass.GLASS) else POLYTE_SETTINGS)])
        for line in made.splitlines():                              # the importer's own flat materials are not used
            if ": output Material_" in line:
                run(["asset-delete", line.split()[3]])

    for role in CREW_ROLES:
        for sheet, look in CREW_SHEETS.items():
            path = f"{ROOT}/Materials/MI_Crew{sheet}_{role}"
            if wanted(path):
                fresh(path)
                run(instance(f"MI_Crew{sheet}_{role}", CREW_PARENTS[sheet], look, {}, {"BaseColor": f"T_Crew{sheet}_{role}_BaseColor",
                             "Orm": f"T_Crew{sheet}_ORM", "Normal": f"T_Crew{sheet}_Normal"}))
    path = f"{ROOT}/Meshes/{CREW}"
    if wanted(path):
        # The file brings the skeleton and one clip per role, in the order of CREW_ROLES: {CREW}_Animation_0 to _2.
        folder = PROJECT / "Content" / path.removeprefix("/Game/")
        for old in folder.parent.glob(f"{CREW}*.rasset"):
            old.unlink()
        glb = HERE / "Export" / f"{CREW}.glb"
        run(["asset-import", path, glb.relative_to(REPO).as_posix(), f"--asset-id={asset_id(CREW)}"])
        run(["asset-set", path, *[f"materialSlots[{i}].material={ROOT}/Materials/MI_{s}_{CREW_ROLES[0]}" for i, s in enumerate(slots(glb))],
             "virtualGeometry.enabled=true", *CREW_REACH])
        for i in range(len(CREW_ROLES)):                            # the file has 30 poses a second; the importer asks for 60
            run(["asset-set", f"{path}_Animation_{i}", "targetFrameRate.defaultRate.numerator=30"])
        for i in range(len(slots(glb))):                            # the importer's own flat materials are not used
            run(["asset-delete", f"{path}_Material_{i}"])

    jets = {f"JetFlame_{look}": ("M_JetFlame", {"Strength": strength, "Diamonds": diamonds}, {"Core": core, "Edge": edge})
            for look, (core, edge, strength, diamonds) in FLAMES.items()}
    jets |= {f"JetHaze_{look}": ("M_JetHaze", {"Shift": shift}, {}) for look, shift in HAZE.items()}
    jets |= {f"CourseRing_{state}": ("M_CourseRing", {"Strength": strength}, {"Colour": colour}) for state, (colour, strength) in RINGS.items()}
    jets |= {"ShockWave_Boost": ("M_ShockWave", {"Shift": 1.0, "Mist": 0.0}, {}), "VaporCone_Boost": ("M_VaporCone", {"Amount": 0.5}, {})}
    for name, source in TRACKS.items():
        path = f"{ROOT}/Sounds/{name}"
        if not wanted(path):
            continue
        # Minutes of sound: the cook compresses it to Opus and the game reads it in chunks while it plays. Late chunks
        # skip ahead, so the sound keeps time with the tour.
        fresh(path)
        run(["asset-import", path, (HERE / source).relative_to(REPO).as_posix(), f"--asset-id={asset_id(name)}"])
        run(["asset-set", path, "compression=Opus", "compressionQuality=80", "loadingBehavior=PrimeOnLoad", "starvationPolicy=Skip"])
    for name in SPINS:
        path = f"{ROOT}/Meshes/SM_LiftFan_{name}_Spin"
        if wanted(path):
            fresh(path)
            run(["asset-import", path, (HERE / f"Export/SM_LiftFan_{name}_Spin.glb").relative_to(REPO).as_posix(), f"--asset-id={asset_id(f'SM_LiftFan_{name}_Spin')}"])
            run(["asset-set", path, f"materialSlots[0].material={ROOT}/Materials/M_CarrierRotor", *MESH_SETTINGS])
            run(["asset-delete", f"{path}_Material_0"])
    for name, (parent, scalars, vectors) in jets.items():
        path, material = f"{ROOT}/Meshes/SM_{name}", f"MI_{name}"
        if wanted(f"{ROOT}/Materials/{material}"):
            fresh(f"{ROOT}/Materials/{material}")
            run(instance(material, parent, scalars, vectors, {}))
        if wanted(path):
            fresh(path)
            glb = HERE / f"Export/SM_{ROUND_NOZZLES.get(name, name.split('_')[0])}.glb"
            run(["asset-import", path, glb.relative_to(REPO).as_posix(), f"--asset-id={asset_id(f'SM_{name}')}"])
            run(["asset-set", path, f"materialSlots[0].material={ROOT}/Materials/{material}", *MESH_SETTINGS])
            run(["asset-delete", f"{path}_Material_0"])               # the importer's own flat material


def main():
    if unknown := [a for a in sys.argv[1:] if a != "--skip-import" and not a.startswith("--only=")]:
        sys.exit(f"make_carrier_content.py: unknown option {unknown[0]}\n{__doc__}")
    only = next((a.removeprefix("--only=") for a in sys.argv[1:] if a.startswith("--only=")), "")
    if not only or "Cloud" in only:
        cloud_textures()
    flame_mesh("SM_JetFlame", False)
    flame_mesh("SM_JetFlameRound", True)
    haze_mesh()
    boost_meshes()
    for name, hand in SPINS.items():
        spin_mesh(name, hand)
    spin_textures()
    ring_mesh()
    cockpit_displays.glyph_sheet(CONDENSED_FONT, HERE / "Textures/T_CockpitGlyphs.png")
    make_crew_weave()
    lens_bokeh()
    material_sources()
    if "--skip-import" in sys.argv:
        return
    if not only:                                                    # every input is there before the old content goes
        inputs = [HERE / "Export" / f"{m}.glb" for m in MESHES]
        inputs += [HERE / f"Textures/T_{s}_{kind}.png" for s in SETS for kind in ("BaseColor", "ORM", "Normal")]
        inputs += [HERE / source for source in TRACKS.values()]
        inputs += [HERE / f"Textures/{t}.png" for t in ("T_Wear_ORM", "T_Emblem_BaseColor", "T_Emblem_ORM", "T_CourseHud")]
        inputs += [HERE / f"Export/{CREW}.glb", *(HERE / f"Textures/T_Crew{sheet}_{kind}.png" for sheet in CREW_SHEETS
                                                  for kind in ("ORM", "Normal", *(f"{role}_BaseColor" for role in CREW_ROLES)))]
        if missing := [p.relative_to(HERE).as_posix() for p in inputs if not p.exists()]:
            sys.exit(f"make_carrier_content.py: run the Blender stages, the texture scripts and make_radio.py first, missing {', '.join(missing)}")
        shutil.rmtree(PROJECT / "Content/SkyCarrier", ignore_errors=True)
    imports(only)
    size = sum(f.stat().st_size for f in (PROJECT / "Content").rglob("*.rasset"))
    print(f"make_carrier_content.py: {sum(1 for _ in (PROJECT / 'Content').rglob('*.rasset'))} assets, {size / 1e6:.1f} MB")


if __name__ == "__main__":
    main()
