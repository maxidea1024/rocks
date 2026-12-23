#!/usr/bin/env python3
"""Builds the engine content of the sky carrier demo: /Game/SkyCarrier (Docs/Design/SkyCarrierDemo.ko.md).

Writes the cloud volume textures and the material sources, then runs RocksCommandlet to import them with the textures
and the exported meshes. Every texture is imported once; the mesh slots get instances of two parent materials. Asset
ids come from the names, so a rebuild gives the same assets.

Usage:   python make_carrier_content.py [--skip-import] [--only=<text>]   (--only reruns the steps whose path has the text)
Needs:   numpy, Pillow, Textures/ (make_textures.py, make_fighter_textures.py), Export/ (Blender: stage_export.py),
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
from make_showcase import Graph, asset_id, param_id, write_glb  # noqa: E402  (the shared material graph writer)

ROOT = "/Game/SkyCarrier"
TOOL = os.environ.get("ROCKS_COMMANDLET", str(REPO / "out/dotnet-windows-commandlet-debug/bin/RocksCommandlet.exe"))
SETS = ("Hull", "Deck", "Mech", "Fighter", "Skin", "Drone", "Lifter")
MESHES = ("SM_SkyCarrier", "SM_LiftFan_Upper", "SM_LiftFan_Lower", "SM_CarrierFighter", "SM_CarrierFighter_Flight",
          "SM_ReconDrone", "SM_ReconDrone_Flight",
          "SM_ReconDrone_Propeller", "SM_StrikeDrone", "SM_StrikeDrone_Rotor", "SM_AssaultLifter", "SM_AssaultLifter_Flight")
# Jet flames: one generated mesh, imported once per look. core and edge colour, brightness, shock diamonds per length.
FLAMES = {"Ship": ((0.55, 0.85, 1.0), (0.05, 0.24, 1.0), 9.0, 5.0), "Fighter": ((1.0, 0.86, 0.66), (0.95, 0.26, 0.05), 11.0, 7.0)}
# Heat haze behind each nozzle: how far (metres) the strongest eddies shift what is behind them.
HAZE = {"Ship": 6.0, "Fighter": 1.2}
SHAPE, EROSION, WEATHER = 128, 64, 512
# The demo has no baked lighting, so the meshes carry no lightmap UV channel.
MESH_SETTINGS = ("sourceLods[0].build.generateLightmapUVs=false",)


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


# --- jet meshes -------------------------------------------------------------------------------------------------

def flame_mesh():
    """Two nested open shells, one metre wide, high and long, that trail towards the stern. U runs along the flame."""
    positions, normals, uvs, indices = [], [], [], []
    around, along = 40, 28
    for start, bulge, length in ((.47, .06, 1.0), (.30, .03, .62)):
        first = len(positions)

        def point(i, j):
            t, a = i / along, math.tau * j / around
            r = (start + bulge * math.sin(math.pi * min(1, t * 3))) * (1 - t) ** .55
            c, d = math.cos(a), math.sin(a)
            box = (abs(c) ** 4 + abs(d) ** 4) ** -.25                       # rounded box at the nozzle, round downstream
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
    write_glb(HERE / "Export/SM_JetFlame.glb", "SM_JetFlame", positions, normals, uvs, indices)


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
    g.surface("DefaultLit", BaseColor=base, Metallic=g.mul(orm["B"], g.one_minus(g.mul(g.saturate(dirt), 0.55))),
              Roughness=g.op("Material.Clamp", "ClampProperties", {}, Input=rough, Min=0.08, Max=1.0), Specular=0.5,
              Normal=texture_param(g, "Normal", "T_Hull_Normal", uv, "Normal")["RGB"])
    g.out(AmbientOcclusion=orm["R"])
    return "textured armour, deck and skin: tinted base colour, ORM, normal map, painted grime and large scale ageing", {}


def m_plain(g):
    tint, dirt = grime(g)
    g.surface("DefaultLit", BaseColor=g.mul(g.vector_param("Tint", (0.4, 0.4, 0.4)), tint), Metallic=g.scalar_param("Metallic", 0.0),
              Roughness=g.saturate(g.add_(g.scalar_param("Roughness", 0.5), g.mul(dirt, 0.2))), Specular=0.5,
              EmissiveColor=g.mul(g.vector_param("Emissive", (0.0, 0.0, 0.0)), g.scalar_param("EmissiveStrength", 0.0)))
    return "one colour parts: paint, bare metal, rubber, lamps", {}


def m_canopy(g):
    edge = g.fresnel(4.0, 0.04)
    g.surface("DefaultLit", BaseColor=g.vector_param("Tint", (0.74, 0.40, 0.11)), Metallic=1.0, Roughness=0.05, Specular=0.5,
              Opacity=g.lerp(g.scalar_param("Opacity", 0.5), 0.92, edge))
    return "coated window glass, gold by default", {"traits.blendMode": "Translucent", "traits.applyCloudFogging": True,
                                         "traits.translucency.lightingMode": "SurfacePerPixelLighting"}


def m_emblem(g):
    picture = g.texture("T_Emblem_BaseColor", g.uv(), "Color")
    g.surface("DefaultLit", BaseColor=picture["RGB"], Metallic=0.0, Roughness=g.texture("T_Emblem_ORM", g.uv(), "Masks")["G"], Specular=0.4)
    g.out(OpacityMask=picture["A"])
    return "squadron emblem painted on the hull", {"traits.blendMode": "Masked"}


def m_display(g):
    picture = g.texture("T_CockpitDisplay", g.uv(), "Color")["RGB"]
    g.surface("DefaultLit", BaseColor=(0.01, 0.012, 0.014), Metallic=0.0, Roughness=0.18, Specular=0.5,
              EmissiveColor=g.mul(picture, g.scalar_param("Strength", 3.0)))
    return "cockpit screens", {}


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
    coarse = g.saturate(g.div(g.add_(depth, 540.0), 40.0))
    lumps = g.mul(g.sub(sample("TV_CloudShape", g.mul(p, 1 / 3100))["R"], 0.5), g.scalar_param("LumpHeight", 620.0))
    heads = g.mul(g.sub(sample("TV_CloudErosion", g.mul(p, 1 / 1500))["R"], 0.55), g.scalar_param("HeadHeight", 330.0))
    puffs = g.mul(g.sub(sample("TV_CloudErosion", g.mul(g.add_(p, 311.0), 1 / 430))["R"], 0.55), g.scalar_param("PuffHeight", 95.0))
    # The large lumps move the surface by hundreds of metres, so near the ship they keep only this share of their height.
    # The heads keep half and the puffs grow there, or the ship would rise out of a flat fog.
    lumps = g.mul(lumps, g.lerp(g.scalar_param("SwellAtShip", 0.15), 1.0, beyond))
    heads = g.mul(heads, g.lerp(0.5, 1.0, beyond))
    puffs = g.mul(puffs, g.lerp(1.6, 1.0, beyond))
    surface = g.add_(depth, g.add_(lumps, g.add_(heads, puffs)))
    density = g.mul(g.saturate(g.div(surface, g.scalar_param("EdgeSoftness", 70.0))), g.smoothstep(0.0, 220.0, z))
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
    return "cloud deck of cumulus heads with towers in the distance, moved by wind", {"traits.domain": "Volume", "usage.vertexInputs": ""}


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
    u = g.mask(g.uv(), "r")
    facing = g.saturate(g.one_minus(g.fresnel(1.0, 0.0)))
    amount = g.mul(g.mul(facing, g.saturate(g.one_minus(u))), g.smoothstep(0.0, 0.12, u))
    # Eddies carried away from the nozzle: R holds the wide rolls, B the fine shimmer on them. Two samples far apart push
    # sideways and up. The push stays below the length of its own waves, otherwise the picture tears into bits.
    def eddies(channel, scale, speed, away):
        at = g.add_(g.mul(g.uv(), scale), g.mul(g.time(), speed))
        return g.append(g.texture("T_CloudWeather", at, "Masks")[channel], g.texture("T_CloudWeather", g.add_(at, away), "Masks")[channel])
    big, small = eddies("R", (3.5, 2.0), (-5.0, 0.11), (0.37, 0.61)), eddies("B", (1.3, 1.0), (-2.3, -0.07), (0.53, 0.29))
    push = g.add_(g.sub(big, 0.5), g.mul(g.sub(small, 0.5), 0.15))
    # The offset pin counts in screen fractions, so the same air bends the picture less from farther away. 1.1 turns metres
    # at one metre distance into the unit of the distortion pass (UE's 0.00023 per pixel at 1920 pixels).
    metres = g.mul(g.op("Material.PixelDepth"), 0.01)
    reach = g.div(g.mul(g.scalar_param("Shift", 0.9), 1.1), g.max_(metres, 1.0))
    g.surface("Unlit", EmissiveColor=(0.0, 0.0, 0.0), Opacity=0.0)
    g.out(Refraction=g.append(g.mul(push, g.mul(amount, reach)), 0.0))
    return "heat haze behind a jet nozzle", {"traits.blendMode": "Translucent", "traits.twoSided": True, "traits.usesDistortion": True, "traits.refractionMethod": "Offset2D"}


PARENTS = {"M_JetFlame": m_flame, "M_JetHaze": m_haze, "M_CarrierSurface": m_surface, "M_CarrierPlain": m_plain, "M_CarrierCanopy": m_canopy, "M_CarrierEmblem": m_emblem, "M_CarrierDisplay": m_display, "M_CarrierClouds": m_clouds}


# slots that take a parent material as it is
WHOLE = {"CanopyGlass": "M_CarrierCanopy", "HullEmblem": "M_CarrierEmblem", "CockpitDisplay": "M_CarrierDisplay"}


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
    textures += [("T_CloudWeather", mask), ("TV_CloudShape", mask + [f"--volume-tile={SHAPE}x{SHAPE}"]),
                 ("TV_CloudErosion", mask + [f"--volume-tile={EROSION}x{EROSION}"])]
    textures += [("T_Emblem_BaseColor", []), ("T_Emblem_ORM", mask), ("T_CockpitDisplay", [])]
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
        texture_set, _, tint, metallic, roughness, emissive, strength = table[slot]
        name = instance_of[slot] = WHOLE.get(slot, f"MI_{slot}")
        if slot in WHOLE or not wanted(f"{ROOT}/Materials/{name}"):
            continue
        fresh(f"{ROOT}/Materials/{name}")
        if slot == "SmokedGlass":
            run(instance(name, "M_CarrierCanopy", {"Opacity": 0.28}, {"Tint": tint}, {}))
        elif texture_set:
            broad = 0 if texture_set in ("Fighter", "Lifter") else 0.8          # one unwrapped sheet, not a tile
            mean = float(np.asarray(Image.open(HERE / f"Textures/T_{texture_set}_ORM.png"))[..., 1].mean() / 255)
            run(instance(name, "M_CarrierSurface", {"BroadStrength": broad, "BroadMean": round(mean, 4)}, {"Tint": tint},
                         {"BaseColor": f"T_{texture_set}_BaseColor", "Orm": f"T_{texture_set}_ORM", "OrmBroad": f"T_{texture_set}_ORM",
                          "Normal": f"T_{texture_set}_Normal"}))
        else:
            run(instance(name, "M_CarrierPlain", {"Metallic": metallic, "Roughness": roughness, "EmissiveStrength": strength},
                         {"Tint": tint, "Emissive": emissive or (0, 0, 0)}, {}))
    for name in MESHES:
        path = f"{ROOT}/Meshes/{name}"
        if not wanted(path):
            continue
        fresh(path)
        glb = HERE / "Export" / f"{name}.glb"
        made = run(["asset-import", path, glb.relative_to(REPO).as_posix(), f"--asset-id={asset_id(name)}"])
        run(["asset-set", path, *[f"materialSlots[{i}].material={ROOT}/Materials/{instance_of[s]}" for i, s in enumerate(slots(glb))], *MESH_SETTINGS])
        for line in made.splitlines():                              # the importer's own flat materials are not used
            if ": output Material_" in line:
                run(["asset-delete", line.split()[3]])

    jets = {f"JetFlame_{look}": ("M_JetFlame", {"Strength": strength, "Diamonds": diamonds}, {"Core": core, "Edge": edge})
            for look, (core, edge, strength, diamonds) in FLAMES.items()}
    jets |= {f"JetHaze_{look}": ("M_JetHaze", {"Shift": shift}, {}) for look, shift in HAZE.items()}
    for name, (parent, scalars, vectors) in jets.items():
        path, material = f"{ROOT}/Meshes/SM_{name}", f"MI_{name}"
        if wanted(f"{ROOT}/Materials/{material}"):
            fresh(f"{ROOT}/Materials/{material}")
            run(instance(material, parent, scalars, vectors, {}))
        if wanted(path):
            fresh(path)
            glb = HERE / f"Export/SM_{name.split('_')[0]}.glb"
            run(["asset-import", path, glb.relative_to(REPO).as_posix(), f"--asset-id={asset_id(f'SM_{name}')}"])
            run(["asset-set", path, f"materialSlots[0].material={ROOT}/Materials/{material}", *MESH_SETTINGS])
            run(["asset-delete", f"{path}_Material_0"])               # the importer's own flat material


def main():
    only = next((a.removeprefix("--only=") for a in sys.argv[1:] if a.startswith("--only=")), "")
    if not only or "Cloud" in only:
        cloud_textures()
    flame_mesh()
    haze_mesh()
    material_sources()
    if "--skip-import" in sys.argv:
        return
    if not only:                                                    # every input is there before the old content goes
        inputs = [HERE / "Export" / f"{m}.glb" for m in MESHES]
        inputs += [HERE / f"Textures/T_{s}_{kind}.png" for s in SETS for kind in ("BaseColor", "ORM", "Normal")]
        inputs += [HERE / f"Textures/{t}.png" for t in ("T_Emblem_BaseColor", "T_Emblem_ORM", "T_CockpitDisplay")]
        if missing := [p.relative_to(HERE).as_posix() for p in inputs if not p.exists()]:
            sys.exit(f"make_carrier_content.py: run the Blender stages and texture scripts first, missing {', '.join(missing)}")
        shutil.rmtree(PROJECT / "Content/SkyCarrier", ignore_errors=True)
    imports(only)
    size = sum(f.stat().st_size for f in (PROJECT / "Content").rglob("*.rasset"))
    print(f"make_carrier_content.py: {sum(1 for _ in (PROJECT / 'Content').rglob('*.rasset'))} assets, {size / 1e6:.1f} MB")


if __name__ == "__main__":
    main()
