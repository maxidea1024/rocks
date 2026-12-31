"""Material graphs of the valley (Docs/Design/SkyCarrierGlide.ko.md): leaves, bark, stones, the ground, the grass and the water.

make_valley_content.py writes them as .rmaterial sources and imports them. The ground is built from the layers of the mountain
terrain (TestContentTerrain/Sources/Terrain/make_terrain.py) and adds the wet edge along the water.
"""
import pathlib
import sys

HERE = pathlib.Path(__file__).resolve().parent
REPO = HERE.parents[4]
for folder in ("Programs/Sandbox/TestContent/Sources/Showcase", "Programs/Sandbox/TestContentTerrain/Sources/Terrain"):
    if str(REPO / folder) not in sys.path:
        sys.path.insert(0, str(REPO / folder))
import make_terrain  # noqa: E402
from make_showcase import Graph, asset_id, param_id  # noqa: E402

WATER = 1400.0                                          # cm, height of the water (valley_land.py WATER)
# The painted layers in the order of the weights in valley.land. The tints lean to the olive, brown and grey of the look we want.
GROUND = [
    make_terrain.Layer("Grass", 2.0, False, .7, (.10, .45, .08), (.62, .74, .42), .95, 1.0, 1.0),
    make_terrain.Layer("Scree", 2.0, True, .6, (.75, .55, .20), (.98, .84, .66), .7, 1.0, 1.1),
    make_terrain.Layer("Rock", 6.8, True, .8, (.35, .35, .40), (.92, .88, .82), .35, 1.2, 1.0),
]


def picture(g, name, default, sampler):
    """A texture that the instances replace."""
    node = g.add("Material.TextureSampleParameter2D", "TextureSampleParameter2DProperties",
                 {"texture": {"assetId": asset_id(default), "expectedClass": "Texture2D"}, "samplerType": sampler,
                  "samplerSource": "FromTextureAsset", "parameterName": name, "parameterId": param_id(g.name, name)})
    g.link(g.uv(), node, "Coordinates")
    return node


def dissolve(g):
    """1 up close, then fewer and fewer pixels over the distance where the instance fades out; the next, simpler mesh is already
    drawn there. The temporal filters blend the pixels."""
    at = g.add("Material.ScreenPosition")["PixelPosition"]
    return g.custom("dither of the fading instance", "return fade >= 1.0 ? 1.0 : (frac(52.9829189 * frac(dot(floor(at), float2(0.06711056, 0.00583715)))) < fade ? 1.0 : 0.0);",
                    "Float1", at=at, fade=g.op("Material.PerInstanceFadeAmount"))


SWAY = """
float2 way = float2(0.86, 0.51);
float along = dot(p.xy, way) * 0.0009;
float gust = 0.6 + 0.4 * sin(t * 0.53 - along * 1.7) * sin(t * 0.31 - along * 0.6 + 1.3);
float slow = sin(t * 1.15 - along * 5.0) * 0.6 + 0.5;
float3 lean = float3(way * slow, 0.0) * sway;
float phase = random * 6.28 + dot(p, float3(0.021, 0.017, 0.023));
float3 shake = float3(sin(t * 4.1 + phase), sin(t * 3.3 + phase * 1.7), 0.7 * sin(t * 5.2 + phase * 0.6)) * flutter;
return (lean * strength * strength + shake * strength) * gust;
"""


def wind(g):
    """Vertex colours: G is how freely the place moves, B a random value of the twig. Bark and leaves of a tree sway together."""
    colour = g.add("Material.VertexColor")
    g.out(WorldPositionOffset=g.custom("wind in the trees, cm", SWAY, "Float3", p=g.world_position(), t=g.time(), strength=colour["G"], random=colour["B"],
                                       sway=g.scalar_param("Sway", 26.0), flutter=g.scalar_param("Flutter", 2.4)))
    return {"traits.maxWorldPositionOffset": 60.0}


def world_normal(g, tangent_space):
    """The meshes carry normals of the whole crown: they stay as they are on the back of a card (tangentSpaceNormal is off)."""
    return g.normalize(g.transform_vector(tangent_space, "Tangent", "World"))


def leaves(moves, relief):
    """Cards of leaves, flowers and grass: cut out by the alpha of the picture, light passes through them."""
    def build(g):
        colour, sheet = g.add("Material.VertexColor"), picture(g, "BaseColor", "T_Fir_Leaf_C", "Color")
        tone = g.add_(g.mul(g.op("Material.PerInstanceRandom"), .65), g.mul(colour["B"], .35))
        look = g.mul(g.mul(sheet["RGB"], g.vector_param("Tint", (1, 1, 1))), g.lerp(g.vector_param("ToneLow", (.80, .86, .74)), g.vector_param("ToneHigh", (1.22, 1.12, .92)), tone))
        shade = g.lerp(g.scalar_param("InnerShade", .35), 1.0, colour["R"])
        normal = world_normal(g, picture(g, "Normal", "T_Fir_Leaf_N", "Normal")["RGB"]) if relief else g.vertex_normal()
        g.surface("TwoSidedFoliage", BaseColor=g.saturate(look), Roughness=g.scalar_param("Roughness", .72), Specular=.28, Normal=normal,
                  SubSurfaceColor=g.saturate(g.mul(g.mul(look, g.vector_param("Through", (1.15, 1.25, .5))), g.scalar_param("ThroughStrength", .8))))
        g.out(OpacityMask=g.mul(sheet["A"], dissolve(g)), AmbientOcclusion=shade)
        properties = {"traits.blendMode": "Masked", "traits.twoSided": True, "traits.tangentSpaceNormal": False}
        return "leaves of the valley" + (", moved by the wind" if moves else "") + ("" if relief else ", without a normal map"), {**properties, **(wind(g) if moves else {})}
    return build


def solid(moves, wet):
    """Bark, fallen trunks and stones. Near the water they are wet."""
    def build(g):
        base = g.mul(picture(g, "BaseColor", "T_Fir_Bark_C", "Color")["RGB"], g.vector_param("Tint", (1, 1, 1)))
        base = g.mul(base, g.lerp(.82, 1.16, g.op("Material.PerInstanceRandom")))
        rough, specular = g.scalar_param("Roughness", .86), .3
        if wet:
            damp = wetness(g, 0.0)
            base, rough, specular = g.mul(base, g.lerp(1.0, .48, damp)), g.lerp(rough, .24, damp), g.lerp(.3, .5, damp)
        g.surface("DefaultLit", BaseColor=g.saturate(base), Metallic=0.0, Roughness=rough, Specular=specular, Normal=picture(g, "Normal", "T_Fir_Bark_N", "Normal")["RGB"])
        g.out(AmbientOcclusion=g.add("Material.VertexColor")["R"])
        return ("stones and fallen trunks, wet at the water" if wet else "bark"), wind(g) if moves else {}
    return build


def wetness(g, noise):
    """1 in the water and right above it, 0 where the waves and the damp of the soil do not reach (noise in cm moves the edge)."""
    above = g.add_(g.sub(g.mask(g.world_position(), "b"), g.scalar_param("WaterHeight", WATER)), noise)
    return g.one_minus(g.smoothstep(g.scalar_param("WetFull", 12.0), g.scalar_param("WetEnd", 70.0), above))


def m_ground():
    """Grass, scree and rock by the painted weights, dark and smooth where the lake keeps it wet, and the places of grass and stones."""
    g = make_terrain.TerrainGraph("M_ValleyGround")
    surface = make_terrain.Surface(g)
    blend = g.add("Terrain.LayerBlend", "TerrainLayerBlendProperties", {
        "layers": [{"id": make_terrain.terrain_id("layer", layer.name), "layerName": layer.name, "blendType": "HeightBlend", "previewWeight": 1.0} for layer in GROUND]})
    for layer in GROUND:
        attributes, height = make_terrain.layer_attributes(g, surface, layer)
        g.link(attributes, blend, make_terrain.pin_key("L_", layer))
        g.link(height, blend, make_terrain.pin_key("H_", layer))
    parts = g.add("Material.BreakAttributes")
    g.link(blend, parts, "MaterialAttributes")
    # The noise of the ground lets the damp climb unevenly, so the wet edge is no line of one height.
    rough_edge = g.mul(g.sub(g.mask(g.terrain_texture("T_TerrainScree_BH", g.div(surface.meters["XY"], 23.0), "Color"), "a"), .5), 85.0)
    damp = wetness(g, rough_edge)
    under = g.one_minus(g.smoothstep(-160.0, 0.0, g.sub(g.mask(g.world_position(), "b"), WATER)))
    base = g.mul(g.mul(parts["BaseColor"], g.lerp(1.0, .46, damp)), g.lerp((1.0, 1.0, 1.0), (.72, .80, .74), under))
    make = g.add("Material.MakeAttributes")
    for pin, value in (("BaseColor", base), ("Specular", g.lerp(parts["Specular"], .5, damp)), ("Roughness", g.lerp(parts["Roughness"], .22, g.mul(damp, .85))),
                       ("Normal", parts["Normal"]), ("AmbientOcclusion", parts["AmbientOcclusion"])):
        g.link(value, make, pin)
    g.link(make, g.output, "Attributes")
    node = g.add("Terrain.GrassOutput", "TerrainGrassOutputProperties", {
        "grassTypes": [{"id": make_terrain.terrain_id("grass", name), "name": name, "grassType": {"assetId": asset_id(f"GT_Valley{name}"), "expectedClass": "TerrainGrassType"}}
                       for name, _ in GRASS]})
    gentle = g.smoothstep(.55, .72, g.mask(surface.normal, "b"))
    dry = g.smoothstep(28.0, 75.0, g.sub(g.mask(g.world_position(), "b"), WATER))
    for name, layer in GRASS:
        weight = g.op("Terrain.LayerSample", "TerrainLayerSampleProperties", {"parameterName": layer, "previewWeight": .25})
        g.link(g.mul(g.mul(g.smoothstep(.30, .70, weight), gentle), dry if name == "Meadow" else 1.0), node, "G_" + make_terrain.terrain_id("grass", name).replace("-", ""))
    return g.document("Valley ground (Docs/Design/SkyCarrierGlide.ko.md): the mountain layers with the look of the valley, wet along the water. "
                      "A level that uses it needs grass maps (RocksStrata --run=terrain-grass).",
                      {"usage.vertexInputs": "Terrain", "traits.useMaterialAttributes": True, "traits.tangentSpaceNormal": False})


# Terrain grass: (name, painted layer).
GRASS = (("Meadow", "Grass"), ("Pebbles", "Scree"))


def m_blade(g):
    """Grass blades: U is a random value of the blade, V its height. It shrinks into the ground where it fades out."""
    shade, height, place = g.mask(g.uv(), "r"), g.mask(g.uv(), "g"), g.op("Material.PerInstanceRandom")
    dry = g.saturate(g.sub(g.add_(g.mul(shade, .7), g.mul(place, .6)), .50))
    colour = g.lerp(g.lerp((.030, .052, .012), (.070, .062, .024), dry), g.lerp((.125, .200, .040), (.300, .255, .095), dry), height)
    g.surface("TwoSidedFoliage", BaseColor=colour, Roughness=.75, Specular=.25, SubSurfaceColor=g.mul(colour, (.95, 1.1, .45)), Normal=g.vertex_normal())
    shrink = g.transform_vector(g.mul(g.local_position(), g.sub(g.op("Material.PerInstanceFadeAmount"), 1.0)), "Local", "World")
    sway = g.custom("wind in the grass, cm", "float w = dot(p.xy, float2(0.0043, 0.0026)); float b = h * h; return float3(0.86, 0.51, -0.18) * b * amount * (0.55 + 0.45 * sin(t * 1.9 - w)) * (0.8 + 0.2 * sin(t * 6.3 + r * 6.28 - w * 4.0));",
                    "Float3", p=g.world_position(), t=g.time(), h=height, r=shade, amount=g.scalar_param("Bend", 6.0))
    g.out(AmbientOcclusion=g.lerp(.4, 1.0, height), WorldPositionOffset=g.add_(shrink, sway))
    return "grass blades of the meadow", {"traits.twoSided": True, "traits.tangentSpaceNormal": False, "traits.maxWorldPositionOffset": 90.0}


def m_water(g):
    """The river, the lake and the sea in one plane. Lengths are in metres, coefficients per cm (as the engine reads them)."""
    world, t = g.world_position(), g.time()
    at = g.mul(g.mask(world, "rg"), .01)
    far = g.op("Material.PixelDepth")

    def ripples(metres, turn, speed):
        """Slope of one sheet of ripples of this size, turned and drifting."""
        c, s = turn
        u = g.add_(g.mul(g.mask(at, "r"), c), g.mul(g.mask(at, "g"), s))
        v = g.sub(g.mul(g.mask(at, "g"), c), g.mul(g.mask(at, "r"), s))
        sheet = g.texture("T_ValleyWater_N", g.div(g.add_(g.append(u, v), g.append(g.mul(t, speed), g.mul(t, speed * .27))), metres), "Normal")["RGB"]
        x, y = g.mask(sheet, "r"), g.mask(sheet, "g")
        return g.append(g.sub(g.mul(x, c), g.mul(y, s)), g.add_(g.mul(x, s), g.mul(y, c)))

    # Breezes ruffle some of the lake and leave the rest a mirror.
    breeze = g.smoothstep(.30, .72, g.texture("T_ValleyWater_M", g.add_(g.div(at, 640.0), g.mul(t, .0011)), "Masks")["R"])
    calm = g.lerp(g.scalar_param("CalmShare", .22), 1.0, breeze)
    small = g.mul(ripples(5.3, (.921, .389), .55), g.one_minus(g.smoothstep(3000.0, 16000.0, far)))
    middle = g.mul(ripples(19.0, (.755, -.656), .85), g.one_minus(g.smoothstep(15000.0, 90000.0, far)))
    long = g.mul(ripples(83.0, (.995, .100), 1.3), g.lerp(1.0, .35, g.smoothstep(60000.0, 400000.0, far)))
    slope = g.mul(g.mul(g.add_(g.add_(g.mul(small, .5), g.mul(middle, .55)), g.mul(long, .45)), calm), g.scalar_param("RippleStrength", .16))
    # The ripples that got too small for the pixels live on as roughness.
    rough = g.lerp(g.scalar_param("Roughness", .035), g.lerp(.07, .17, breeze), g.smoothstep(4000.0, 120000.0, far))

    # How deep the water is under the pixel: the way through the water along the view, straightened.
    bed = g.op("Material.SceneDepthWithoutWater", "SceneDepthWithoutWaterProperties", {"fallbackDepth": 1000000.0})
    deep = g.mul(g.sub(bed, far), g.abs_(g.mask(g.camera_vector(), "b")))
    foam_sheet = g.texture("T_ValleyWater_M", g.add_(g.div(at, 3.1), g.mul(slope, .6)), "Masks")["G"]
    lap = g.mul(g.sin(g.add_(g.mul(t, .8), g.mul(g.texture("T_ValleyWater_M", g.div(at, 47.0), "Masks")["B"], 9.0)), 6.2832), 1.6)
    edge = g.one_minus(g.smoothstep(1.0, g.scalar_param("FoamDepth", 13.0), g.add_(deep, lap)))
    # Up close only: from the air the depth of a pixel is too coarse for a line this thin.
    foam = g.mul(g.mul(g.smoothstep(.42, .75, g.add_(foam_sheet, g.mul(edge, .30))), edge), g.one_minus(g.smoothstep(6000.0, 30000.0, far)))
    foam = g.saturate(g.mul(foam, g.scalar_param("FoamStrength", .55)))
    g.surface("SingleLayerWater", BaseColor=(.62, .62, .56), Roughness=g.lerp(rough, .8, foam), Specular=.255, Opacity=foam,
              WaterScatteringCoefficients=g.vector_param("Scattering", (.00016, .00066, .00062)), WaterAbsorptionCoefficients=g.vector_param("Absorption", (.0058, .00115, .00135)),
              WaterPhaseG=.25, ColorScaleBehindWater=(1.0, 1.0, 1.0), Normal=g.normalize(g.append(slope, 1.0)))
    g.out(Refraction=g.append(g.append(1.33, 0.0), 0.0))
    return ("river, lake and sea: absorbing and scattering water with drifting ripples and a thin line of foam where it is a few cm deep",
            {"traits.shadingModel": "SingleLayerWater", "traits.refractionMethod": "IndexOfRefraction"})


def m_far(g):
    """Mountains behind the land: woods below, rock on the steep sides, only seen through kilometres of air."""
    colour = g.add("Material.VertexColor")
    steep = g.one_minus(g.mask(g.vertex_normal(), "b"))
    grain = g.sub(g.texture("T_ValleyWater_M", g.div(g.mul(g.mask(g.world_position(), "rg"), .01), 900.0), "Masks")["R"], .5)
    rock = g.smoothstep(.10, .24, g.add_(steep, g.mul(grain, .12)))
    g.surface("DefaultLit", BaseColor=g.mul(g.lerp(g.lerp((.040, .058, .022), (.095, .088, .040), colour["G"]), (.17, .155, .135), rock), g.lerp(.75, 1.2, g.add_(grain, .5))),
              Roughness=.95, Specular=.15, Normal=(0, 0, 1))
    return "mountains on the horizon", {}


def m_clouds(g):
    """Fair weather over the valley: heaps with flat bases and wide gaps, and torn shreds that drift past the ridges below them.
    Metres above the sea. The heaps close where the glide comes down out of the clouds and where it leaves into them."""
    def sample(name, at, kind="VolumeTexture"):
        node = g.add("Material.TextureSample", "TextureSampleProperties",
                     {"texture": {"assetId": asset_id(name), "expectedClass": kind}, "samplerType": "Masks", "samplerSource": "FromTextureAsset",
                      "mipValueMode": "MipLevel", "constMipValue": 0})
        g.link(at, node, "Coordinates")
        return node

    world = g.mul(g.world_position(), .01)
    ground, z = g.mask(world, "rg"), g.mask(world, "b")
    # The pattern is read towards +X, so the clouds drift towards -X (cm/s, as the component's wind velocity).
    p = g.add_(world, g.mul(g.time(), g.append(g.append(g.mul(g.scalar_param("WindSpeed", 1400.0), .01), 0.0), 0.0)))
    weather = sample("T_CloudWeather", g.mul(g.mask(p, "rg"), 1 / 7400), "Texture2D")
    wide = sample("T_CloudWeather", g.add_(g.mul(g.mask(p, "rg"), 1 / 23000), .37), "Texture2D")["R"]

    def near(x, y, inner, outer):
        return g.one_minus(g.smoothstep(inner, outer, g.length(g.sub(ground, (x, y)))))

    lid = g.max_(near(-2900.0, -1050.0, 500.0, 1100.0), near(2150.0, -220.0, 350.0, 900.0))
    cover = g.add_(g.add_(g.mul(weather["R"], .55), g.mul(weather["B"], .30)), g.mul(g.sub(wide, .5), .55))
    cover = g.saturate(g.mul(g.sub(cover, g.scalar_param("Clear", .46)), 3.2))
    cover = g.max_(cover, g.mul(lid, .55))
    lumps = g.sub(sample("TV_CloudShape", g.mul(p, 1 / 2600))["R"], .5)
    heads = g.sub(sample("TV_CloudErosion", g.mul(p, 1 / 900))["R"], .55)
    puffs = g.sub(sample("TV_CloudErosion", g.mul(g.add_(p, 173.0), 1 / 260))["R"], .55)
    up = g.sub(z, g.scalar_param("HeapBase", 1180.0))
    roof = g.lerp(-420.0, g.scalar_param("HeapHeight", 1050.0), cover)
    body = g.add_(g.sub(roof, up), g.mul(lumps, 620.0))
    surface = g.add_(body, g.add_(g.mul(heads, 300.0), g.mul(puffs, 90.0)))
    heaps = g.mul(g.saturate(g.div(surface, 90.0)), g.smoothstep(-30.0, 110.0, g.add_(up, g.mul(heads, 160.0))))
    # Shreds: thin, half as dense, at the height of the ridges.
    rest = g.div(g.sub(z, g.scalar_param("ShredHeight", 470.0)), g.scalar_param("ShredDepth", 190.0))
    layer = g.saturate(g.one_minus(g.mul(rest, rest)))
    torn = g.add_(sample("TV_CloudErosion", g.mul(g.mul(p, (1.0, 1.0, 1.6)), 1 / 1500))["R"], g.mul(puffs, .35))
    shreds = g.mul(g.saturate(g.mul(g.sub(torn, g.add_(g.scalar_param("ShredClear", .72), g.mul(g.one_minus(layer), .4))), 3.0)), g.scalar_param("ShredDensity", .28))
    density = g.max_(heaps, shreds)
    # Told by few reads whether the air can hold a cloud: the heads and the puffs add at most 175 m to the heaps.
    coarse = g.max_(g.mul(g.saturate(g.div(g.add_(body, 180.0), 40.0)), g.step(-110.0, up)), g.step(.001, layer))
    extinction = g.mul(density, g.scalar_param("Extinction", .020))

    fog = g.add("Material.SurfaceVolumetricFogCloud", "SurfaceVolumetricFogCloudProperties", {"emissiveOnly": False})
    g.link((.985, .985, .985), fog, "Albedo")
    g.link(g.append(g.append(extinction, extinction), extinction), fog, "Extinction")
    g.link(fog, g.output, "Surface")
    out = g.add("Material.VolumetricAdvancedOutput", "VolumetricAdvancedOutputProperties",
                {"perSamplePhaseEvaluation": False, "multiScatteringApproximationOctaveCount": 2, "groundContribution": True,
                 "grayScaleMaterial": True, "rayMarchVolumeShadow": True, "clampMultiScatteringContribution": True})
    for pin, value in (("PhaseG", .62), ("PhaseG2", -.18), ("PhaseBlend", .35), ("MultiScatteringContribution", .7),
                       ("MultiScatteringOcclusion", .32), ("MultiScatteringEccentricity", .5), ("ConservativeDensity", coarse)):
        g.link(value, out, pin)
    return "heaped clouds and low shreds over the valley", {"traits.domain": "Volume", "traits.blendMode": "Additive", "usage.vertexInputs": ""}


MATERIALS = {
    "M_ValleyLeaf": leaves(True, True), "M_ValleyLeafStill": leaves(False, True), "M_ValleyLeafFar": leaves(False, False),
    "M_ValleyBark": solid(True, False), "M_ValleyBarkStill": solid(False, False), "M_ValleyStone": solid(False, True),
    "M_ValleyBlade": m_blade, "M_ValleyWater": m_water, "M_ValleyFar": m_far, "M_ValleyClouds": m_clouds,
}


def write(folder):
    """Writes every source and returns the names."""
    folder.mkdir(exist_ok=True)
    for name, build in MATERIALS.items():
        g = Graph(name)
        comment, properties = build(g)
        (folder / f"{name}.rmaterial").write_text(g.document("Valley of the sky carrier demo: " + comment, properties), encoding="utf-8", newline="\n")
    (folder / "M_ValleyGround.rmaterial").write_text(m_ground(), encoding="utf-8", newline="\n")
    return [*MATERIALS, "M_ValleyGround"]
