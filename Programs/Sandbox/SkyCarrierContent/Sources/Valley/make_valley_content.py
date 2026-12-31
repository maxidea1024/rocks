#!/usr/bin/env python3
"""Builds the engine content of the valley: /Game/SkyCarrier/Valley (Docs/Design/SkyCarrierGlide.ko.md).

Makes the water sheets, the mountains on the horizon, the plane of the water and the grass, writes the material sources, then
runs RocksCommandlet to import everything. Asset ids come from the names, so a rebuild gives the same assets. The level itself
(/Game/SkyCarrier/Maps/L_Valley) is saved by SandboxSource --showcase sky-carrier-valley from valley.land and valley.plants.

Usage:   python make_valley_content.py [--skip-import] [--only=<text>]
Needs:   numpy, Pillow, the meshes and pictures of valley_trees.py and valley_small.py, RocksCommandlet (ROCKS_COMMANDLET, or
         the Debug build of this repository).
"""
import json
import math
import os
import pathlib
import re
import shutil
import struct
import subprocess
import sys

import numpy as np
from PIL import Image

HERE = pathlib.Path(__file__).resolve().parent
SOURCES = HERE.parent
PROJECT = SOURCES.parent
REPO = HERE.parents[4]
sys.dont_write_bytecode = True
import valley_decals  # noqa: E402
import valley_materials  # noqa: E402
import valley_sheets  # noqa: E402
from valley_land import EXTENT, SEED, WATER, fractal, ridged, smoothstep  # noqa: E402
import grass_meshes  # noqa: E402  (valley_materials put the terrain tools on the path)
from make_showcase import asset_id, param_id, write_glb  # noqa: E402
from make_terrain import terrain_id  # noqa: E402

ROOT = "/Game/SkyCarrier/Valley"
OUT, SHEETS = SOURCES / "Export" / "Valley", SOURCES / "Textures" / "Valley"
TERRAIN = REPO / "Programs/Sandbox/TestContentTerrain/Sources/Terrain"
TRACK = SOURCES / "Textures" / "ValleyTrack"
TOOL = os.environ.get("ROCKS_COMMANDLET", str(REPO / "out/dotnet-windows-commandlet-debug/bin/RocksCommandlet.exe"))
MASK, NORMAL = ["--compressionSettings=Masks", "--srgb=false"], ["--compressionSettings=Normalmap", "--flipGreenChannel=true"]
# The pictures of leaves keep the share of covered pixels in every mip, or the crowns would get thin with distance.
CUT = ["--doScaleMipsForAlphaCoverage=true", "--alphaCoverageThresholds.w=0.3333"]
# Look of each tree: tints of the leaves (dark, bright) and of the light through them.
LOOKS = {
    "Fir": {"Tint": (.92, 1.0, .80), "Through": (.85, 1.05, .45)}, "Sapling": {"Tint": (1.0, 1.08, .82), "Through": (.95, 1.15, .45)},
    "Broad": {"Tint": (1.05, 1.0, .72), "Through": (1.25, 1.30, .42)}, "Small": {"Tint": (1.05, 1.0, .75), "Through": (1.2, 1.25, .45)},
}


# --- the water, the horizon and the grass ---------------------------------------------------------------------------

def tiled_noise(rng, n, low, high, slope=1.0):
    """Noise that repeats without a seam, waves between low and high per picture, mean 0 and deviation 1."""
    f = np.hypot(*np.meshgrid(np.fft.fftfreq(n, 1 / n), np.fft.fftfreq(n, 1 / n)))
    wave = np.fft.fft2(rng.standard_normal((n, n))) * np.where((f >= low) & (f <= high), np.maximum(f, 1)**-slope, 0)
    field = np.fft.ifft2(wave).real
    return (field - field.mean()) / field.std()


def water_sheets(n=1024):
    """T_ValleyWater_N: wind ripples, waves that mostly cross the wind. T_ValleyWater_M: R patches of breeze, G lace of foam, B lapping."""
    rng = np.random.default_rng(SEED + 1200)
    kx, ky = np.meshgrid(np.fft.fftfreq(n, 1 / n), np.fft.fftfreq(n, 1 / n))
    k = np.hypot(kx, ky); k[0, 0] = 1
    along = np.abs(kx / k)
    power = k**-1.9 * np.exp(-(3.2 / k)**2) * np.exp(-(k / 210)**2) * (.22 + .78 * along**2)
    height = np.fft.ifft2(np.fft.fft2(rng.standard_normal((n, n))) * power).real
    # Crests are sharper than troughs.
    height /= height.std(); height = height + .16 * (height**2 - 1)
    gx, gy = ((np.roll(height, -1, a) - np.roll(height, 1, a)) / 2 for a in (1, 0))
    scale = .30 / np.sqrt((gx**2 + gy**2).mean()); normal = np.stack((-gx * scale, -gy * scale, np.ones_like(gx)), -1)
    normal /= np.linalg.norm(normal, axis=-1, keepdims=True)
    # Green down, as the other normal pictures here (imported with flipGreenChannel).
    normal[..., 1] *= -1
    Image.fromarray(np.rint((normal * .5 + .5) * 255).astype(np.uint8)).save(SHEETS / "T_ValleyWater_N.png")
    half = n // 2
    patches = tiled_noise(rng, half, 1, 9, 1.3)
    points = rng.random((420, 2)) * half; y, x = np.mgrid[0:half, 0:half]
    from scipy.spatial import cKDTree
    warp = tiled_noise(rng, half, 3, 30, .8) * 3
    near = cKDTree(points, boxsize=half).query(np.stack(((x + warp).ravel(), (y + np.roll(warp, 97, 0)).ravel()), 1) % half, 2)[0].reshape(half, half, 2)
    lace = np.exp(-((near[..., 1] - near[..., 0]) / 3.4)**2) + .16 * tiled_noise(rng, half, 20, 120, .5)
    lap = tiled_noise(rng, half, 1, 12, 1.0)
    spread = lambda f: np.clip(.5 + .21 * f, 0, 1)
    Image.fromarray(np.rint(np.stack((spread(patches), np.clip(lace, 0, 1), spread(lap)), -1) * 255).astype(np.uint8)).save(SHEETS / "T_ValleyWater_M.png")


def save(name, positions, normals, uvs, indices, colours=None):
    """Engine axes in, metres. The importer swaps the last two axes of the file."""
    swap = lambda a: np.asarray(a, np.float64)[:, [0, 2, 1]]
    write_mesh(OUT / f"{name}.glb", name, swap(positions), swap(normals), uvs, np.asarray(indices), colours)


def write_mesh(path, name, positions, normals, uvs, indices, colours):
    chunks, views, accessors, attributes = [], [], [], {}
    def put(key, array, component, kind, target):
        data = array.tobytes(); data += b"\0" * (-len(data) % 4); offset = sum(map(len, chunks)); chunks.append(data)
        views.append({"buffer": 0, "byteOffset": offset, "byteLength": len(data), "target": target})
        entry = {"bufferView": len(views) - 1, "componentType": component, "count": len(array.reshape(-1, {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[kind])), "type": kind}
        if key == "POSITION":
            entry |= {"min": array.min(0).tolist(), "max": array.max(0).tolist()}
        accessors.append(entry); return len(accessors) - 1
    for key, array, kind in (("POSITION", positions, "VEC3"), ("NORMAL", normals, "VEC3"), ("TEXCOORD_0", uvs, "VEC2"), ("COLOR_0", colours, "VEC4")):
        if array is not None:
            attributes[key] = put(key, np.asarray(array, np.float32), 5126, kind, 34962)
    index = put("", np.asarray(indices, np.uint32).ravel(), 5125, "SCALAR", 34963); body = b"".join(chunks)
    text = json.dumps({"asset": {"version": "2.0", "generator": "Rocks make_valley_content.py"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0, "name": name}],
                       "meshes": [{"name": name, "primitives": [{"attributes": attributes, "indices": index, "material": 0}]}], "materials": [{"name": "Surface"}],
                       "buffers": [{"byteLength": len(body)}], "bufferViews": views, "accessors": accessors}).encode()
    text += b" " * (-len(text) % 4)
    path.write_bytes(struct.pack("<4sII", b"glTF", 2, 28 + len(text) + len(body)) + struct.pack("<I4s", len(text), b"JSON") + text + struct.pack("<I4s", len(body), b"BIN\0") + body)


def grid_triangles(rows, columns, wrap):
    """Counter-clockwise seen from outside in the file's axes, for a grid of rows x columns points."""
    r, c = np.mgrid[0:rows - 1, 0:columns if wrap else columns - 1]; n = (c + 1) % columns
    a, b, d, e = r * columns + c, r * columns + n, (r + 1) * columns + c, (r + 1) * columns + n
    return np.stack((a, d, b, b, d, e), -1).reshape(-1, 3)


def upward(positions, triangles):
    """Turns every triangle so that its front looks up in the engine (the importer keeps the winding of the file, seen from its +Y)."""
    p = np.asarray(positions)[:, [0, 2, 1]]; a, b, c = (p[triangles[:, i]] for i in range(3)); down = np.cross(b - a, c - a)[:, 1] < 0
    result = triangles.copy(); result[down] = result[down][:, [0, 2, 1]]; return result


def far_mountains():
    """A ring of mountains 7 to 30 km from the middle, in the water like the land. Fog hides all but their outlines."""
    turns, rings = 1440, 110
    angle, out = np.meshgrid(np.linspace(0, 2 * np.pi, turns, endpoint=False), np.geomspace(6800, 31000, rings))
    x, y = out * np.cos(angle), out * np.sin(angle)
    warp_x, warp_y = 700 * fractal(x / 5200, y / 5200, 3, SEED + 1300), 700 * fractal(x / 5200 + 7, y / 5200, 3, SEED + 1303)
    chains = ridged((x + warp_x) / 7600, (y + warp_y) / 7600, 2, SEED + 1310)
    ridges = ridged((x + warp_x * .6) / 1900, (y + warp_y * .6) / 1900, 5, SEED + 1320)
    land = smoothstep(7300, 11500, out + 2600 * fractal(x / 6000, y / 6000, 3, SEED + 1330)) * (1 - smoothstep(26000, 30500, out))
    # Higher with distance, so rows stand behind each other; two openings where the river of the valley reaches the sea.
    height = land * (90 + 820 * smoothstep(.25, .95, chains) * (.45 + .55 * smoothstep(8000, 20000, out)) * (.35 + .65 * ridges) + 260 * ridges * smoothstep(.2, .7, chains))
    for bearing in (np.arctan2(-.22 * EXTENT, -.5 * EXTENT), np.arctan2(.11 * EXTENT, .5 * EXTENT)):
        aside = np.abs((angle - bearing + np.pi) % (2 * np.pi) - np.pi); height *= .12 + .88 * smoothstep(.06, .34, aside + .05 * fractal(x / 2600, y / 2600, 2, SEED + 1340))
    z = np.where(land > .002, WATER + height, WATER - 40) - 30 * (1 - smoothstep(0, .05, land))
    points = np.stack((x, y, z), -1).reshape(-1, 3); triangles = upward(points, grid_triangles(rings, turns, True))
    normals = np.zeros_like(points); a, b, c = (points[triangles[:, i]] for i in range(3)); face = np.cross(b - a, c - a); face *= np.sign(face[:, 2:])
    for i in range(3):
        np.add.at(normals, triangles[:, i], face)
    normals /= np.linalg.norm(normals, axis=1, keepdims=True)
    green = np.clip(.5 + .5 * fractal(x / 1500, y / 1500, 3, SEED + 1350), 0, 1).ravel()
    keep = (points[triangles, 2] > WATER - 12).any(1); triangles = triangles[keep]; used, triangles = np.unique(triangles, return_inverse=True); triangles = triangles.reshape(-1, 3)
    points, normals, green = points[used], normals[used], green[used]
    save("SM_ValleyFar", points, normals, points[:, :2] / 1000, triangles, np.stack((green * 0 + 1, green, green * 0, green * 0 + 1), 1))
    return len(triangles), points[:, 2].max()


def water_plane():
    """64 km of water around the land, finer near it."""
    side = np.sign(t := np.linspace(-1, 1, 81)) * np.abs(t)**2.2 * 32000; x, y = np.meshgrid(side, side); points = np.stack((x, y, 0 * x), -1).reshape(-1, 3)
    save("SM_ValleyWater", points, np.tile((0., 0, 1), (len(points), 1)), points[:, :2] / 100, upward(points, grid_triangles(81, 81, False)))


def track_strip(length=18.0, half=3.2):
    """SM_ValleyTrack: one piece of the road for the splines, along X from 0. Two wheel ruts, a crown between them where some grass grows, and
    edges that go into the ground. V is metres across the road, over 3. The mesh has only a shallow bed for the wheels: the material draws the
    tracks, which wander (valley_materials.py LANE). Vertex colours: G is how solid (0 at the edge)."""
    rows = np.arange(0, length + .01, .5); across = np.unique(np.round(np.concatenate((np.linspace(-half, half, 17), np.linspace(-1.35, -.35, 9), np.linspace(.35, 1.35, 9))), 3)); x, y = np.meshgrid(rows, across, indexing="ij")
    away = np.abs(y); rut = np.exp(-((away - .85) / .34)**2); crown = np.exp(-(away / .42)**2); edge = smoothstep(2.0, half, away)
    # The two ends are the same, so pieces meet without a step.
    wave = np.sin(2 * np.pi * x / length + np.sign(y) * .9) * .5 + .25 * np.sin(4 * np.pi * x / length + y); z = .045 * (1 - smoothstep(0, 2.4, away)) - .022 * rut * (1 + .5 * wave) + .02 * crown - .22 * smoothstep(2.7, half, away)
    points = np.stack((x, y, z), -1).reshape(-1, 3); gy = np.gradient(z, across, axis=1); gx = np.gradient(z, rows, axis=0); normals = np.stack((-gx, -gy, np.ones_like(z)), -1).reshape(-1, 3); normals /= np.linalg.norm(normals, axis=1, keepdims=True)
    colours = np.stack((edge * 0 + 1, 1 - edge, edge * 0, edge * 0 + 1), -1).reshape(-1, 4); triangles = upward(points, grid_triangles(len(rows), len(across), False))
    save("SM_ValleyTrack", points, normals, points[:, :2] / 3.0, triangles, colours)


GRASS = {  # blades, radius of the roots, heights, width (metres), how far they lean; tufts per 100 m2, fade (cm), scale
    "SM_ValleyGrassShort": ((26, .19, (.13, .30), .016, .55), 900., (5500., 8000.), (.7, 1.35)),
    "SM_ValleyGrassTall": ((20, .11, (.32, .68), .015, .42), 420., (5500., 8000.), (.6, 1.3)),
}


# --- import ---------------------------------------------------------------------------------------------------------

# Meshes that other plants already have, laid as grass of the terrain: {type: {mesh: (things per 100 m2, fade (cm), scale)}}.
LITTER = {
    "Meadow": {"SM_StoneD_1": (3., (6000., 9000.), (.05, .28))},
    "Pebbles": {"SM_StoneA_1": (26., (7000., 10000.), (.05, .22)), "SM_StoneD_1": (34., (7000., 10000.), (.04, .20)), "SM_StoneF_1": (20., (7000., 10000.), (.05, .26))},
    "Woods": {"SM_FernA_0": (5., (4500., 6500.), (.45, 1.05)), "SM_Log_1": (14., (3500., 5000.), (.03, .13)), "SM_StoneA_1": (5., (5000., 7000.), (.05, .30)), "SM_ValleyGrassShort": (260., (5000., 7500.), (.6, 1.2))},
    "Verge": {"SM_StoneA_1": (90., (4000., 6000.), (.02, .10)), "SM_StoneD_1": (120., (4000., 6000.), (.02, .08)), "SM_StoneF_1": (60., (4500., 6500.), (.03, .16)), "SM_ValleyGrassShort": (700., (5500., 8000.), (.6, 1.25)), "SM_ValleyGrassTall": (260., (5500., 8000.), (.5, 1.1))},
}
LITTER_MESHES = sorted({name for parts in LITTER.values() for name in parts} - set(GRASS))


def run(args):
    done = subprocess.run([TOOL, *args, f"--project={PROJECT}"], cwd=REPO, capture_output=True, text=True, encoding="utf-8")
    if done.returncode:
        sys.exit(f"make_valley_content.py: {' '.join(args[:3])} failed ({done.returncode})\n{done.stdout[-3000:]}{done.stderr[-3000:]}")
    return done.stdout


def slots(glb):
    data = glb.read_bytes(); return [m["name"] for m in json.loads(data[20:20 + struct.unpack("<I", data[12:16])[0]])["materials"]]


def instance(name, parent, scalars, vectors, textures):
    args = ["asset-new", "MaterialInstance", f"{ROOT}/Materials/{name}", f"--asset-id={asset_id(name)}", f"parent={ROOT}/Materials/{parent}"]
    for field, values in (("scalarOverrides", scalars), ("vectorOverrides", vectors), ("textureOverrides", textures)):
        for i, (param, value) in enumerate(values.items()):
            args += [f"{field}[{i}]={{}}", f"{field}[{i}].key.ownerAssetId={asset_id(parent)}", f"{field}[{i}].key.parameterId={param_id(parent, param)}"]
            args += [f"{field}[{i}].value.{c}={v:g}" for c, v in zip("rgba", (*value, 1))] if field == "vectorOverrides" else [
                f"{field}[{i}].value=" + (f"{value:g}" if field == "scalarOverrides" else f"{ROOT}/Textures/{value}")]
    return args


def surfaces():
    """Every material instance: name -> arguments of instance()."""
    made = {}
    for tree, look in LOOKS.items():
        pictures = lambda part: {"BaseColor": f"T_{tree}_{part}_C", "Normal": f"T_{tree}_{part}_N"}
        made[f"MI_{tree}_Leaf_0"] = ("M_ValleyLeaf", {}, look, pictures("Leaf"))
        made[f"MI_{tree}_Leaf_1"] = ("M_ValleyLeafStill", {}, look, pictures("Leaf"))
        made[f"MI_{tree}_Bark_0"] = ("M_ValleyBark", {}, {}, pictures("Bark"))
        made[f"MI_{tree}_Bark_1"] = ("M_ValleyBarkStill", {}, {}, pictures("Bark"))
        made[f"MI_{tree}_Far"] = ("M_ValleyLeafFar", {}, look, {"BaseColor": f"T_{tree}_Far_C"})
    made["MI_Bush_Leaf_0"] = ("M_ValleyLeaf", {"Sway": 5, "Flutter": 1.6}, LOOKS["Small"], {"BaseColor": "T_Small_Leaf_C", "Normal": "T_Small_Leaf_N"})
    made["MI_Bush_Leaf_1"] = ("M_ValleyLeafStill", {}, LOOKS["Small"], {"BaseColor": "T_Small_Leaf_C", "Normal": "T_Small_Leaf_N"})
    made["MI_Plants_0"] = ("M_ValleyLeaf", {"Sway": 6, "Flutter": 1.2, "InnerShade": .45}, {"ToneLow": (.88, .90, .84), "ToneHigh": (1.12, 1.08, .98), "Through": (1.1, 1.15, .7)},
                           {"BaseColor": "T_Small_Plants_C", "Normal": "T_Small_Plants_N"})
    made["MI_Plants_1"] = ("M_ValleyLeafFar", {"InnerShade": .45}, {"ToneLow": (.88, .90, .84), "ToneHigh": (1.12, 1.08, .98), "Through": (1.1, 1.15, .7)}, {"BaseColor": "T_Small_Far_Plants_C"})
    for kind in valley_decals.KINDS:
        made[f"MI_Decal{kind}"] = ("M_ValleyDecal", {"Specular": .25} if kind.startswith("Puddle") else {}, {}, {"BaseColor": f"T_Decal{kind}_C", "Relief": f"T_Decal{kind}_R"})
    for name in ("Stone1", "Stone2", "Log"):
        made[f"MI_{name}"] = ("M_ValleyStone", {}, {}, {"BaseColor": f"T_{name}_C", "Normal": f"T_{name}_N"})
    return made


def surface_of(name, level, slot):
    """The material instance for a slot of level <level> of the plant <name>, a kind and its variant (FirA)."""
    kind = name if name == "Log" else name[:-1]
    if slot in ("Stone1", "Stone2", "Log"):
        return f"MI_{slot}"
    if slot in ("Small", "SmallFar"):
        return f"MI_Plants_{level}"
    return f"MI_{kind}_Far" if slot == "Far" else f"MI_{kind}_{slot}_{level}"


# What a plant looks like from afar: the distance (metres) at which each further level takes over for a plant of its natural size, and
# whether the last level drops shadows. The renderer picks a level for every plant by its size on the screen, so a small one changes nearer.
PLANTS = {"Fir": ((65, 250), True), "Broad": ((65, 250), True), "Small": ((40, 148), True), "Sapling": ((40, 148), True), "Bush": ((38,), True),
          "Stone": ((62,), True), "Log": ((62,), True), "Reed": ((45,), False), "Bloom": ((16,), False), "Fern": ((16,), False)}
# Half of the angle the glide sees from the top of the screen to its bottom (65 degrees across, 16:9).
HALF_VIEW = math.tan(math.radians(65 / 2)) * 9 / 16


def screen_size(glb, metres):
    """The part of the screen height that the bounds of a mesh cover from this far."""
    data = glb.read_bytes(); accessors = (head := json.loads(data[20:20 + struct.unpack("<I", data[12:16])[0]]))["accessors"]
    boxes = [accessors[p["attributes"]["POSITION"]] for m in head["meshes"] for p in m["primitives"]]
    size = [max(b["max"][i] for b in boxes) - min(b["min"][i] for b in boxes) for i in range(3)]
    return math.hypot(*size) / (2 * metres * HALF_VIEW)


def renamed(glb, names):
    """A copy of the file with other material names: a further level with its own material needs its own slot."""
    data = glb.read_bytes(); length = struct.unpack("<I", data[12:16])[0]; head = json.loads(data[20:20 + length])
    for material in head["materials"]:
        material["name"] = names[material["name"]]
    text = json.dumps(head).encode(); text += b" " * (-len(text) % 4); rest = data[20 + length:]
    path = OUT / "Lods" / glb.name; path.parent.mkdir(exist_ok=True)
    path.write_bytes(data[:8] + struct.pack("<I", 20 + len(text) + len(rest)) + struct.pack("<I4s", len(text), b"JSON") + text + rest); return path


def imports(only):
    relative = lambda path: path.relative_to(REPO).as_posix()

    def fresh(path):
        folder, name = (PROJECT / "Content" / path.removeprefix("/Game/")).parent, path.rsplit("/", 1)[1]
        for old in (*folder.glob(name + ".rasset"), *folder.glob(name + "_Material_*.rasset")):
            old.unlink()

    def step(path, *commands):
        if only in path:
            fresh(path)
            for command in commands:
                run(command)

    def mesh(name, materials):
        path, glb = f"{ROOT}/Meshes/{name}", OUT / f"{name}.glb"
        step(path, ["asset-import", path, relative(glb), f"--asset-id={asset_id(name)}"],
             ["asset-set", path, *[f"materialSlots[{i}].material={ROOT}/Materials/{m}" for i, m in enumerate(materials)], "sourceLods[0].build.generateLightmapUVs=false"],
             *(["asset-delete", f"{path}_Material_{i}"] for i in range(len(materials))))

    def plant(name):
        """SM_<name> with every level as a LOD of the one mesh."""
        path = f"{ROOT}/Meshes/SM_{name}"
        if only not in path:
            return
        kind = name if name == "Log" else name[:-1]; distances, shaded = PLANTS[kind]
        levels = [OUT / f"SM_{name}_{i}.glb" for i in range(len(distances) + 1)]
        # The materials in the order the import adds their slots: a level with another material brings a slot of its own.
        materials, files = {}, []
        for i, glb in enumerate(levels):
            wanted = {slot: surface_of(name, i, slot) for slot in slots(glb)}
            names = {slot: slot if materials.get(slot, m) == m else f"{slot}{i}" for slot, m in wanted.items()}
            materials |= {names[slot]: m for slot, m in wanted.items()}
            files.append(renamed(glb, names) if any(a != b for a, b in names.items()) else glb)
        fresh(path)
        run(["asset-import", path, relative(files[0]), f"--asset-id={asset_id('SM_' + name)}"])
        for i, glb in enumerate(files[1:], 1):
            run(["asset-import-lod", path, str(i), relative(glb)])
        values = ["autoComputeLodScreenSize=false", "sourceLods[0].screenSize.defaultValue=1"]
        values += [f"sourceLods[{i}].screenSize.defaultValue={screen_size(levels[0], d):.4f}" for i, d in enumerate(distances, 1)]
        values += [f"sourceLods[{i}].build.generateLightmapUVs=false" for i in range(len(levels))]
        values += [f"materialSlots[{i}].material={ROOT}/Materials/{m}" for i, m in enumerate(materials.values())]
        if not shaded:
            info = run(["asset-info", path, "--all"]); last = len(levels) - 1
            entries = re.findall(rf"^sectionInfo\[(\d+)\]\.lod={last}\r?$", info, re.M)
            if not entries:
                sys.exit(f"make_valley_content.py: {path} has no section values for LOD {last}")
            values += [f"sectionInfo[{entry}].info.castShadow=false" for entry in entries]
        run(["asset-set", path, *values])
        for i in range(len(slots(levels[0]))):
            run(["asset-delete", f"{path}_Material_{i}"])

    for sheet in sorted(SHEETS.glob("T_*.png")):
        name = sheet.stem
        options = MASK if name == "T_ValleyWater_M" else NORMAL if name.endswith("_N") else CUT if any(p in name for p in ("Leaf", "Far", "Plants")) else []
        step(f"{ROOT}/Textures/{name}", ["asset-import", f"{ROOT}/Textures/{name}", relative(sheet), f"--asset-id={asset_id(name)}", *options])
    for sheet in sorted(valley_decals.SHEETS.glob("T_Decal*.png")):
        options = [] if sheet.stem.endswith("_C") else ["--srgb=false"]
        step(f"{ROOT}/Textures/{sheet.stem}", ["asset-import", f"{ROOT}/Textures/{sheet.stem}", relative(sheet), "--compressionSettings=BC7", *options, f"--asset-id={asset_id(sheet.stem)}"])
    for kind, options in (("BH", []), ("NRA", ["--srgb=false"])):
        name = f"T_ValleyGround_{kind}"; slices = ",".join(relative(valley_sheets.SHEETS / f"{name}_{part}.png") for part in valley_sheets.NAMES)
        step(f"{ROOT}/Textures/{name}", ["asset-import", f"{ROOT}/Textures/{name}", f"--array={slices}", "--compressionSettings=BC7", *options, f"--asset-id={asset_id(name)}"])
    step(f"{ROOT}/Textures/T_ValleyMap", ["asset-import", f"{ROOT}/Textures/T_ValleyMap", relative(valley_sheets.SHEETS / "T_ValleyMap.png"), "--compressionSettings=BC7", "--srgb=false", f"--asset-id={asset_id('T_ValleyMap')}"])
    for layer in valley_materials.GROUND:
        colour = [f"layerUsageDebugColor.{c}={v}" for c, v in zip("rgba", (*layer.debug_color, 1))]
        step(f"{ROOT}/Ground/LI_{layer.name}", ["asset-new", "TerrainLayerInfo", f"{ROOT}/Ground/LI_{layer.name}", f"layerName={layer.name}", "blendMethod=PremultipliedAlphaBlending", "blendGroup=Ground", *colour,
                                                 f"--asset-id={asset_id('LI_Valley' + layer.name)}"])
    for name in valley_materials.MATERIALS:
        step(f"{ROOT}/Materials/{name}", ["asset-import", f"{ROOT}/Materials/{name}", relative(SOURCES / f"Materials/{name}.rmaterial"), f"--asset-id={asset_id(name)}"])
    for name, (parent, *values) in surfaces().items():
        step(f"{ROOT}/Materials/{name}", instance(name, parent, *values))
    for glb in sorted(OUT.glob("SM_*_0.glb")):
        plant(glb.stem.split("_")[1])
    for name in LITTER_MESHES:
        mesh(name, [surface_of(name.split("_")[1], int(name[-1]), slot) for slot in slots(OUT / f"{name}.glb")])
    for name in GRASS:
        mesh(name, ["M_ValleyBlade"])
    mesh("SM_ValleyFar", ["M_ValleyFar"]); mesh("SM_ValleyWater", ["M_ValleyWater"])
    step(f"{ROOT}/Materials/M_ValleyTrack", ["asset-import", f"{ROOT}/Materials/M_ValleyTrack", relative(SOURCES / "Materials/M_ValleyTrack.rmaterial"), f"--asset-id={asset_id('M_ValleyTrack')}"])
    mesh("SM_ValleyTrack", ["M_ValleyTrack"])
    for letter in "AB":
        mesh(f"SM_ValleyFence{letter}", ["M_ValleyFence"])
    for grass in valley_materials.GRASS:
        parts = [(m, density, fade, scale) for m, (_, density, fade, scale) in GRASS.items()] if grass == "Meadow" else []
        parts += [(m, *values) for m, values in LITTER[grass].items()]
        values = []
        for i, (m, density, fade, scale) in enumerate(parts):
            p = f"varieties[{i}]"
            values += [f"{p}={{}}", f"{p}.grassMesh={ROOT}/Meshes/{m}", f"{p}.grassDensity.defaultValue={density}", f"{p}.startCullDistance.defaultValue={fade[0]}",
                       f"{p}.endCullDistance.defaultValue={fade[1]}", f"{p}.receivesDecals=false", f"{p}.scaleX.min={scale[0]}", f"{p}.scaleX.max={scale[1]}"]
        step(f"{ROOT}/Ground/GT_Valley{grass}", ["asset-new", "TerrainGrassType", f"{ROOT}/Ground/GT_Valley{grass}", *values, f"--asset-id={asset_id(f'GT_Valley{grass}')}"])
    step(f"{ROOT}/Materials/M_ValleyGround", ["asset-import", f"{ROOT}/Materials/M_ValleyGround", relative(SOURCES / "Materials/M_ValleyGround.rmaterial"), f"--asset-id={asset_id('M_ValleyGround')}"])


def main():
    if unknown := [a for a in sys.argv[1:] if a != "--skip-import" and not a.startswith("--only=")]:
        sys.exit(f"make_valley_content.py: unknown option {unknown[0]}\n{__doc__}")
    only = next((a.removeprefix("--only=") for a in sys.argv[1:] if a.startswith("--only=")), "")
    water_sheets(); water_plane(); track_strip(); triangles, top = far_mountains(); print(f"mountains on the horizon: {triangles} triangles, up to {top:.0f} m")
    for name, (shape, *_) in GRASS.items():
        write_glb(str(OUT / f"{name}.glb"), name, *grass_meshes.grass_tuft(name, *shape), "Rocks make_valley_content.py")
    valley_materials.write(SOURCES / "Materials")
    if "--skip-import" in sys.argv:
        return
    if not only:
        shutil.rmtree(PROJECT / "Content/SkyCarrier/Valley", ignore_errors=True)
    imports(only)
    made = list((PROJECT / "Content/SkyCarrier/Valley").rglob("*.rasset")); print(f"{len(made)} assets, {sum(f.stat().st_size for f in made) / 1e6:.0f} MB")


if __name__ == "__main__":
    main()
