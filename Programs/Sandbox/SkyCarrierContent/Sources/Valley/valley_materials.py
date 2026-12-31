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
import valley_sheets  # noqa: E402
from make_showcase import Graph, asset_id, param_id  # noqa: E402

GROUND_CORNER = 4032.0                                  # metres from the corner of the ground to the middle of the world
WATER = 1400.0                                          # cm, height of the water (valley_land.py WATER)
# The painted layers in the order of the weights in valley.ground (valley.land has the first three; the splines of the roads paint Track). The tints lean to the olive, brown and grey of the look we want.
GROUND = [
    make_terrain.Layer("Grass", 2.0, False, .7, (.10, .45, .08), (.62, .74, .42), .95, 1.0, 1.0),
    make_terrain.Layer("Scree", 2.0, True, .6, (.75, .55, .20), (.98, .84, .66), .7, 1.0, 1.1),
    make_terrain.Layer("Rock", 6.8, True, .8, (.35, .35, .40), (.92, .88, .82), .35, 1.2, 1.0),
    make_terrain.Layer("Track", 3.0, False, .6, (.85, .70, .45), (.95, .92, .84), .8, 1.0, 1.0),
]


def picture(g, name, default, sampler):
    """A texture that the instances replace."""
    node = g.add("Material.TextureSampleParameter2D", "TextureSampleParameter2DProperties",
                 {"texture": {"assetId": asset_id(default), "expectedClass": "Texture2D"}, "samplerType": sampler,
                  "samplerSource": "FromTextureAsset", "parameterName": name, "parameterId": param_id(g.name, name)})
    g.link(g.uv(), node, "Coordinates")
    return node


def dissolve(g, share=1.0):
    """1 up close, then fewer and fewer pixels over the distance where the instance fades out; the next, simpler mesh is already
    drawn there. The temporal filters blend the pixels. share (0..1) takes away pixels in the same way for another reason."""
    at = g.add("Material.ScreenPosition")["PixelPosition"]
    return g.custom("dither of the fading instance", "return fade >= 1.0 ? 1.0 : (frac(52.9829189 * frac(dot(floor(at), float2(0.06711056, 0.00583715)))) < fade ? 1.0 : 0.0);",
                    "Float1", at=at, fade=g.mul(g.op("Material.PerInstanceFadeAmount"), share))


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


def place_in_floats(g):
    """The world position for the text of a custom node: a position in the world is a pair of floats there, which has no .xy and no dot()."""
    node = g.add("Material.TruncateWorldPosition")
    g.link(g.world_position(), node, "Input")
    return node


def wind(g):
    """Vertex colours: G is how freely the place moves, B a random value of the twig. Bark and leaves of a tree sway together."""
    colour = g.add("Material.VertexColor")
    g.out(WorldPositionOffset=g.custom("wind in the trees, cm", SWAY, "Float3", p=place_in_floats(g), t=g.time(), strength=colour["G"], random=colour["B"],
                                       sway=g.scalar_param("Sway", 26.0), flutter=g.scalar_param("Flutter", 2.4)))
    return {"traits.maxWorldPositionOffset": 60.0}


def world_normal(g, tangent_space):
    """The meshes carry normals of the whole crown: they stay as they are on the back of a card (tangentSpaceNormal is off)."""
    return g.normalize(g.transform_vector(tangent_space, "Tangent", "World"))


def kept_trunks(g, alpha, rows):
    """The alpha of a far picture (rows texels high), stronger the smaller the picture is on the screen. The mips keep the covered share
    of the whole tree, but not of its thin parts: the trunk falls under the clip value first, and the crown would hang in the air."""
    v = g.mul(g.mask(g.uv(), "g"), float(rows)); slopes = []
    for axis in ("Ddx", "Ddy"):
        node = g.add(f"Material.{axis}"); g.link(v, node, "Value"); slopes.append(node)
    gain = g.custom("alpha gain of a small picture", "return clamp(exp2((0.5 * log2(max(x * x + y * y, 1.0e-6)) - 2.5) * 0.7), 1.0, 6.0);", "Float1", x=slopes[0], y=slopes[1])
    return g.saturate(g.mul(alpha, gain))


def leaves(moves, relief):
    """Cards of leaves, flowers and grass: cut out by the alpha of the picture, light passes through them."""
    def build(g):
        colour, sheet = g.add("Material.VertexColor"), picture(g, "BaseColor", "T_Fir_Leaf_C", "Color")
        tone = g.add_(g.mul(g.op("Material.PerInstanceRandom"), .65), g.mul(colour["B"], .35))
        look = g.mul(g.mul(sheet["RGB"], g.vector_param("Tint", (1, 1, 1))), g.lerp(g.vector_param("ToneLow", (.80, .86, .74)), g.vector_param("ToneHigh", (1.22, 1.12, .92)), tone))
        shade = g.lerp(g.scalar_param("InnerShade", .35), 1.0, colour["R"])
        normal = world_normal(g, picture(g, "Normal", "T_Fir_Leaf_N", "Normal")["RGB"]) if relief else g.vertex_normal()
        if not relief:
            # The three cards of a far tree cross each other, so their own normals can only point up. Lean them to the camera, as the
            # near half of a round crown does. Straight up, against the sun, every far tree mirrors it and turns white.
            normal = g.normalize(g.add_(normal, g.mul(g.camera_vector(), .9)))
        g.surface("TwoSidedFoliage", BaseColor=g.saturate(look), Roughness=g.scalar_param("Roughness", .72), Specular=.10 if relief else .04, Normal=normal,
                  SubSurfaceColor=g.saturate(g.mul(g.mul(look, g.vector_param("Through", (1.15, 1.25, .5))), g.scalar_param("ThroughStrength", .8))))
        # A card that lies flat (vertex alpha 0) shows the plant from above. Seen from beside it is a bright streak, so it goes there and
        # the upright cards of the plant stay.
        lying = 1.0 if relief else g.lerp(g.smoothstep(.20, .45, g.abs_(g.mask(g.camera_vector(), "b"))), 1.0, colour["A"])
        g.out(OpacityMask=g.mul(sheet["A"] if relief else kept_trunks(g, sheet["A"], 512), dissolve(g, lying)), AmbientOcclusion=shade)
        properties = {"traits.blendMode": "Masked", "traits.twoSided": True, "traits.tangentSpaceNormal": False}
        return "leaves of the valley" + (", moved by the wind" if moves else "") + ("" if relief else ", without a normal map"), {**properties, **(wind(g) if moves else {})}
    return build


def solid(moves, wet, look="T_Fir_Bark", kind="bark", bends=False):
    """Bark, fallen trunks, stones and the wood of the fence, which bends along the splines. Near the water stones are wet."""
    def build(g):
        base = g.mul(picture(g, "BaseColor", f"{look}_C", "Color")["RGB"], g.vector_param("Tint", (1, 1, 1)))
        base = g.mul(base, g.lerp(.82, 1.16, g.op("Material.PerInstanceRandom")))
        rough, specular = g.scalar_param("Roughness", .86), .3
        if wet:
            damp = wetness(g, 0.0)
            base, rough, specular = g.mul(base, g.lerp(1.0, .48, damp)), g.lerp(rough, .24, damp), g.lerp(.3, .5, damp)
        g.surface("DefaultLit", BaseColor=g.saturate(base), Metallic=0.0, Roughness=rough, Specular=specular, Normal=picture(g, "Normal", f"{look}_N", "Normal")["RGB"])
        g.out(AmbientOcclusion=g.add("Material.VertexColor")["R"])
        return ("stones and fallen trunks, wet at the water" if wet else kind), {**(wind(g) if moves else {}), **({"usage.vertexInputs": "StaticMesh,SplineMesh"} if bends else {})}
    return build


def wetness(g, noise):
    """1 in the water and right above it, 0 where the waves and the damp of the soil do not reach (noise in cm moves the edge)."""
    above = g.add_(g.sub(g.mask(g.world_position(), "b"), g.scalar_param("WaterHeight", WATER)), noise)
    return g.one_minus(g.smoothstep(g.scalar_param("WetFull", 12.0), g.scalar_param("WetEnd", 70.0), above))


# The kinds of ground in the order of the code below: the slice up close, the slice far away, and where one gives way to the other (cm).
KINDS = (("Meadow", "MeadowFar", 1500, 7000), ("Forest", "MeadowFar", 2500, 9000), ("Dry", "MeadowFar", 1500, 7000),
         ("Scree", "ScreeFar", 2500, 14000), ("Rock", "RockFar", 6000, 26000), ("Track", "ScreeFar", 5000, 20000))

# Reads only what a pixel shows: the kinds with a weight, the planes the surface faces, the picture for this distance. A picture is never
# read as it lies: noise picks one of eight places in it and mixes it with the next, which leaves nothing that repeats.
READ_GROUND = """
const float Size[9] = { @SIZES@ };
const int Close[6] = { @CLOSE@ };
const int Away[6] = { @AWAY@ };
const float2 Change[6] = { @CHANGE@ };
const float3 Match[6] = { @MATCH@ };
float grass = painted.x, stones = painted.y;
float broken = shift.x - 0.5;
float ragged = shift.z - 0.5;
// The road keeps to the middle of its paint; grass grows into the rest of it, a metre more here and less there. From afar the paint is only as fine as the vertices of the
// ground, 4 m apart, and a narrow road would break into dots.
float afar = smoothstep(10000.0, 30000.0, farAway);
float road = smoothstep(lerp(0.82, 0.55, afar), lerp(0.98, 0.90, afar), painted.w + (broken * 0.16 + ragged * 0.55) * saturate((1.0 - painted.w) * 25.0) * (1.0 - afar));
float verge = saturate(painted.w - road);
float woods = smoothstep(0.30, 0.75, chart.r + broken * 0.5);
float parched = smoothstep(0.50, 0.86, chart.b + broken * 0.35 + ragged * 0.25) * (1.0 - woods);
float brook = smoothstep(0.62, 0.95, chart.g + broken * 0.3);
float w[6];
w[0] = grass * (1.0 - woods) * (1.0 - parched) * (1.0 - brook * 0.6) + verge * 0.62 + road * lane.y * 0.75;
w[1] = grass * woods;
w[2] = grass * parched + verge * 0.30 + road * lane.y * 0.25 + stones * smoothstep(0.60, 0.20, chart.b + broken * 0.5) * 0.75;
w[3] = stones + grass * brook * 0.6 + verge * 0.20 + road * lane.x * (1.0 - lane.y);
w[4] = painted.z;
w[5] = road * (1.0 - lane.x) * (1.0 - lane.y);
float3 sharp = pow(abs(normal), 4.0);
sharp /= dot(sharp, float3(1.0, 1.0, 1.0));
// Soil and grass lie flat until the slope is steep enough to stretch them.
float3 flat_ = pow(abs(normal), 8.0);
flat_ /= dot(flat_, float3(1.0, 1.0, 1.0));
float3 alongX = ddx(place), alongY = ddy(place);
float4 whole = 0.0;
float2 surface = 0.0;
float3 bumps = 0.0;
float total = 0.0;
[loop] for (int kind = 0; kind < 6; ++kind) {
    if (w[kind] < 0.015) { continue; }
    float away = smoothstep(Change[kind].x, Change[kind].y, farAway);
    bool steep = kind == 3 || kind == 4;
    float4 seen = 0.0;
    float2 rest = 0.0;
    float3 push = 0.0;
    float got = 0.0;
    [loop] for (int plane = 0; plane < 3; ++plane) {
        float3 faces = steep ? sharp : flat_;
        float facing = plane == 0 ? faces.z : plane == 1 ? faces.y : faces.x;
        if (facing < 0.05) { continue; }
        float2 at = plane == 0 ? place.xy : plane == 1 ? place.xz : place.yz;
        float2 atX = plane == 0 ? alongX.xy : plane == 1 ? alongX.xz : alongX.yz;
        float2 atY = plane == 0 ? alongY.xy : plane == 1 ? alongY.xz : alongY.yz;
        [loop] for (int range = 0; range < 2; ++range) {
            float part = range == 0 ? 1.0 - away : away;
            if (part < 0.01) { continue; }
            int slice = range == 0 ? Close[kind] : Away[kind];
            float scale = 1.0 / Size[slice];
            float pick = (range == 0 ? shift.x : shift.y) * 8.0;
            float whole8 = floor(pick);
            float next = smoothstep(0.30, 0.70, pick - whole8);
            [loop] for (int turn = 0; turn < 2; ++turn) {
                float share = turn == 0 ? 1.0 - next : next;
                if (share < 0.01) { continue; }
                float2 moved = frac(float2(0.7548777, 0.5698403) * (whole8 + turn) + slice * 0.37);
                float3 uv = float3(at * scale + moved, slice);
                float amount = facing * part * share;
                float4 colour = Colours.SampleGrad(ColoursSampler, uv, atX * scale, atY * scale);
                float4 relief = Reliefs.SampleGrad(ReliefsSampler, uv, atX * scale, atY * scale);
                if (range == 1) { colour.rgb *= Match[kind]; }
                float2 lean = (relief.rg * 2.0 - 1.0) * amount;
                seen += colour * amount;
                rest += relief.ba * amount;
                push += plane == 0 ? float3(lean, 0.0) : plane == 1 ? float3(lean.x, 0.0, lean.y) : float3(0.0, lean);
                got += amount;
            }
        }
    }
    // Stones stand out of the soil first where two kinds meet.
    float weight = w[kind] * exp2(seen.a / got * 4.0) / got;
    whole += seen * weight;
    surface += rest * weight;
    bumps += push * weight;
    total += weight * got;
}
total = max(total, 1.0e-5);
Height = whole.a / total;
Roughness = surface.x / total;
Occlusion = surface.y / total;
Bumps = bumps / total;
// Dark in the hollows and bright on the ridges, and the same grass is not the same green everywhere.
float3 tone = lerp(float3(0.84, 0.90, 0.80), float3(1.12, 1.08, 0.94), saturate(shift.y * 0.7 + shift.x * 0.3));
return whole.rgb / total * tone * lerp(0.58, 1.10, chart.a);
"""


def read_ground():
    entries = {s[0]: s for s in valley_sheets.SLICES}; number = {name: i for i, name in enumerate(valley_sheets.NAMES)}; row = lambda values: ", ".join(values)
    match = [[near / far for near, far in zip(entries[close][3], entries[away][3])] for close, away, *_ in KINDS]
    values = {"SIZES": row(f"{s[2]:.1f}" for s in valley_sheets.SLICES), "CLOSE": row(str(number[k[0]]) for k in KINDS), "AWAY": row(str(number[k[1]]) for k in KINDS),
              "CHANGE": row(f"float2({k[2]:.1f}, {k[3]:.1f})" for k in KINDS), "MATCH": row("float3(" + row(f"{v:.4f}" for v in m) + ")" for m in match)}
    code = READ_GROUND
    for key, value in values.items():
        code = code.replace(f"@{key}@", value)
    return code


def ground_at(g, metres, normal, painted, lane=(0.0, 0.0)):
    """What the ground looks like at a place (metres from its corner): colour, height, roughness, occlusion and the lean of the normal.
    lane: how much of the road is loose stones and how much is grass."""
    level = g.mask(metres, "rg"); noise = lambda size: g.texture("T_ValleyWater_M", g.div(level, size), "Masks")["R"]
    chart = g.texture("T_ValleyMap", g.div(level, 2 * GROUND_CORNER), "LinearColor")["RGBA"]
    sheets = {key: g.add("Material.TextureObject", "TextureObjectProperties", {"texture": {"assetId": asset_id(name), "expectedClass": "Texture2DArray"}, "samplerType": sampler})
              for key, name, sampler in (("Colours", "T_ValleyGround_BH", "Color"), ("Reliefs", "T_ValleyGround_NRA", "LinearColor"))}
    inputs = {**sheets, "place": metres, "normal": normal, "painted": painted, "chart": chart, "lane": lane, "shift": g.append(g.append(noise(61.0), noise(1310.0)), noise(7.3)), "farAway": g.op("Material.PixelDepth")}
    node = g.add("Material.CustomHlsl", "CustomHlslProperties", {
        "code": read_ground(), "outputType": "Float3", "description": "the ground of the valley", "inputs": [{"inputName": name} for name in inputs],
        "additionalOutputs": [{"outputName": name, "outputType": kind} for name, kind in (("Height", "Float1"), ("Roughness", "Float1"), ("Occlusion", "Float1"), ("Bumps", "Float3"))]})
    for name, value in inputs.items():
        g.link(value, node, name)
    return {"BaseColor": node["Result"], **{name: node[name] for name in ("Height", "Roughness", "Occlusion", "Bumps")}, "chart": chart}


def m_ground():
    """The painted kinds of ground, dark and smooth where the lake keeps it wet, and the places of grass and stones."""
    g = make_terrain.TerrainGraph("M_ValleyGround"); quad = g.scalar("QuadSize", "Mapping", 4.0); normal = g.vertex_normal()
    metres = g.append(g.mul(g.layer_coords("XY"), quad), g.mask(g.mul(g.layer_coords("XZ"), quad), "g"))
    weight = {layer.name: g.op("Terrain.LayerSample", "TerrainLayerSampleProperties", {"parameterName": layer.name, "previewWeight": .25}) for layer in GROUND}
    ground = ground_at(g, metres, normal, g.append(g.append(weight["Grass"], weight["Scree"]), g.append(weight["Rock"], weight["Track"])))
    # The bumps of the ground let the damp climb unevenly, so the wet edge is no line of one height.
    damp = wetness(g, g.mul(g.sub(ground["Height"], .5), 85.0))
    under = g.one_minus(g.smoothstep(-160.0, 0.0, g.sub(g.mask(g.world_position(), "b"), WATER)))
    base = g.mul(g.mul(ground["BaseColor"], g.lerp(1.0, .46, damp)), g.lerp((1.0, 1.0, 1.0), (.72, .80, .74), under))
    # From afar the bumps are smaller than a pixel: without them slopes and shores that face a low sun would shine like snow.
    distant = g.smoothstep(4000.0, 60000.0, g.op("Material.PixelDepth"))
    rough = g.lerp(g.lerp(ground["Roughness"], .97, g.mul(distant, .8)), g.lerp(.22, .58, distant), g.mul(damp, .85))
    make = g.add("Material.MakeAttributes")
    for pin, value in (("BaseColor", g.saturate(base)), ("Specular", g.lerp(g.mul(make_terrain.GROUND_SPECULAR, g.lerp(1.0, .3, distant)), g.lerp(.5, .3, distant), damp)), ("Roughness", rough),
                       ("Normal", g.normalize(g.add_(normal, g.mul(ground["Bumps"], g.scalar("Bumps", "Color", 1.15))))), ("AmbientOcclusion", g.lerp(1.0, ground["Occlusion"], .85))):
        g.link(value, make, pin)
    g.link(make, g.output, "Attributes")
    node = g.add("Terrain.GrassOutput", "TerrainGrassOutputProperties", {
        "grassTypes": [{"id": make_terrain.terrain_id("grass", name), "name": name, "grassType": {"assetId": asset_id(f"GT_Valley{name}"), "expectedClass": "TerrainGrassType"}}
                       for name in GRASS]})
    gentle = g.smoothstep(.55, .72, g.mask(normal, "b")); dry = g.smoothstep(28.0, 75.0, g.sub(g.mask(g.world_position(), "b"), WATER)); wood = g.smoothstep(.30, .75, g.mask(ground["chart"], "r"))
    grass = g.mul(g.mul(g.smoothstep(.30, .70, weight["Grass"]), gentle), dry); edge = g.mul(g.smoothstep(.08, .30, weight["Track"]), g.one_minus(g.smoothstep(.55, .80, weight["Track"])))
    for name, share in (("Meadow", g.mul(grass, g.one_minus(g.mul(wood, .65)))), ("Pebbles", g.mul(g.smoothstep(.30, .70, weight["Scree"]), gentle)), ("Woods", g.mul(grass, wood)), ("Verge", g.mul(g.mul(edge, gentle), dry))):
        g.link(share, node, "G_" + make_terrain.terrain_id("grass", name).replace("-", ""))
    return g.document("Valley ground (Docs/Design/SkyCarrierGlide.ko.md, SkyCarrierGlideJourney.ko.md): pictures for up close and from the air by the painted layers and the map of the valley, wet along the water. "
                      "A level that uses it needs grass maps (RocksStrata --run=terrain-grass).",
                      {"usage.vertexInputs": "Terrain", "traits.useMaterialAttributes": True, "traits.tangentSpaceNormal": False})


# Two wheels a metre and seventy apart, never quite on the same line and never equally deep, a fainter pair beside them, grass on the crown
# where nobody drives, loose stones where the wheels threw them.
LANE = """
float y = across + (n.x - 0.5) * 0.42 + (n.y - 0.5) * 0.16;
float off = abs(y) - 0.85;
float width = lerp(0.12, 0.26, n.y);
float rut = exp(-off * off / (width * width));
float other = abs(across - 0.34 + (n.x - 0.5) * 0.50) - 0.85;
float second = exp(-other * other / 0.0196) * smoothstep(0.42, 0.66, n.x) * 0.6;
float worn = saturate(max(rut * lerp(0.35, 1.0, smoothstep(0.25, 0.70, (n.y + n.z) * 0.5)), second));
Loose = saturate(0.25 + 0.55 * smoothstep(0.35, 0.75, n.y)) * (1.0 - worn);
Green = smoothstep(0.38, 0.80, exp(-y * y / 0.16) * (0.10 + 1.05 * n.x) + (n.z - 0.5) * 0.9 + (n.w - 0.5) * 0.5);
// The road ends where the last wheels and the grass agreed on, half a metre more here and less there, and tufts stand in its last metre.
float reach = clamp(2.42 + (n.x - 0.5) * 1.2 + (n.y - 0.5) * 0.8 + (n.z - 0.5) * 0.7, 1.75, 2.85);
Reach = reach - abs(across);
Green = max(Green, smoothstep(0.95, 0.05, Reach) * smoothstep(0.42, 0.66, n.z * 0.6 + n.w * 0.4 + (0.45 - Reach) * 0.18));
Lean = 0.070 * rut * off / (width * width) * sign(y);
Paint = 0.5 - 0.5 * cos(3.14159 * saturate(1.0 - (abs(across) - 2.3) / 4.5));
return worn;
"""


def m_track():
    """The strip of a gravel road: the ground of the road with wheel tracks, stones and grass, and an edge that follows the stones."""
    g = Graph("M_ValleyTrack"); colour = g.add("Material.VertexColor"); normal = g.vertex_normal(); far = g.op("Material.PixelDepth")
    metres = g.add_(g.mul(place_in_floats(g), .01), (GROUND_CORNER, GROUND_CORNER, 0.0)); noise = lambda size: g.texture("T_ValleyWater_M", g.div(g.mask(metres, "rg"), size), "Masks")["R"]
    inputs = {"across": g.mul(g.mask(g.uv(), "g"), 3.0), "n": g.append(g.append(noise(23.0), noise(7.3)), g.append(noise(1.9), noise(.63)))}
    lane = g.add("Material.CustomHlsl", "CustomHlslProperties", {
        "code": LANE, "outputType": "Float1", "description": "wheel tracks of the road", "inputs": [{"inputName": name} for name in inputs],
        "additionalOutputs": [{"outputName": name, "outputType": "Float1"} for name in ("Loose", "Green", "Lean", "Paint", "Reach")]})
    for name, value in inputs.items():
        g.link(value, lane, name)
    worn = lane["Result"]; ground = ground_at(g, metres, normal, g.append(g.append(g.one_minus(lane["Paint"]), 0.0), g.append(0.0, lane["Paint"])), g.append(lane["Loose"], lane["Green"]))
    distant = g.smoothstep(4000.0, 60000.0, far); aside = g.transform_vector((0.0, 1.0, 0.0), "Tangent", "World")
    lean = g.sub(g.mul(ground["Bumps"], g.lerp(1.2, .7, worn)), g.mul(aside, g.mul(lane["Lean"], g.one_minus(g.smoothstep(3000.0, 12000.0, far)))))
    g.surface("DefaultLit", BaseColor=g.saturate(g.mul(ground["BaseColor"], g.lerp(1.0, .86, worn))), Metallic=0.0, Roughness=g.lerp(ground["Roughness"], .92, g.max_(g.mul(worn, .7), distant)),
              Specular=g.mul(make_terrain.GROUND_SPECULAR, g.lerp(1.0, .3, distant)), Normal=g.normalize(g.add_(normal, lean)))
    # Stones reach farther out than the sand between them, from an edge that wanders. Only where the strip gives way to the paint on the ground, far away, single pixels go.
    solid_ = g.add_(g.min_(g.mul(lane["Reach"], 1.3), g.mul(colour["G"], 1.6)), g.mul(ground["Height"], .6)); near = g.one_minus(g.smoothstep(25000.0, 34000.0, far)); at = g.add("Material.ScreenPosition")["PixelPosition"]
    g.out(AmbientOcclusion=g.mul(g.lerp(1.0, ground["Occlusion"], .85), g.lerp(1.0, .78, worn)),
          OpacityMask=g.custom("edge of stones, dithered far away", "return solidity > 0.30 && frac(52.9829189 * frac(dot(floor(at), float2(0.06711056, 0.00583715)))) < near_ ? 1.0 : 0.0;", "Float1", at=at, solidity=solid_, near_=near))
    return g.document("Valley of the sky carrier demo: the strip of a gravel road, laid along the splines of the terrain", {"traits.blendMode": "Masked", "traits.tangentSpaceNormal": False, "usage.vertexInputs": "StaticMesh,SplineMesh"})


def m_decal(g):
    """What lies on the ground (valley_decals.py): the instances give the pictures, the decal its tint and strength."""
    sheet, relief = picture(g, "BaseColor", "T_DecalStones_C", "Color"), picture(g, "Relief", "T_DecalStones_R", "LinearColor"); given = g.add("Material.DecalColor")
    xy = g.mul(g.sub(g.mul(g.mask(relief["RGB"], "rg"), 2.0), (1.0, 1.0)), g.scalar_param("Bumps", 1.0))
    g.surface("DefaultLit", BaseColor=g.saturate(g.mul(sheet["RGB"], given["RGB"])), Metallic=0.0, Roughness=relief["B"], Specular=g.scalar_param("Specular", .3),
              Normal=g.normalize(g.append(xy, 1.0)), Opacity=g.saturate(g.mul(sheet["A"], given["A"])))
    return "tracks, puddles, stones, leaves, grass, bare earth and stains, as decals", {"traits.domain": "DeferredDecal", "traits.blendMode": "Translucent"}


# Terrain grass: GT_Valley<name>, where the output of the ground puts them.
GRASS = ("Meadow", "Pebbles", "Woods", "Verge")


def m_blade(g):
    """Grass blades: U is a random value of the blade, V its height. It shrinks into the ground where it fades out."""
    shade, height, place = g.mask(g.uv(), "r"), g.mask(g.uv(), "g"), g.op("Material.PerInstanceRandom")
    dry = g.saturate(g.sub(g.add_(g.mul(shade, .7), g.mul(place, .6)), .50))
    colour = g.lerp(g.lerp((.030, .052, .012), (.070, .062, .024), dry), g.lerp((.125, .200, .040), (.300, .255, .095), dry), height)
    g.surface("TwoSidedFoliage", BaseColor=colour, Roughness=.75, Specular=.05, SubSurfaceColor=g.mul(colour, (.80, .95, .36)), Normal=g.vertex_normal())
    shrink = g.transform_vector(g.mul(g.local_position(), g.sub(g.op("Material.PerInstanceFadeAmount"), 1.0)), "Local", "World")
    sway = g.custom("wind in the grass, cm", "float w = dot(p.xy, float2(0.0043, 0.0026)); float b = h * h; return float3(0.86, 0.51, -0.18) * b * amount * (0.55 + 0.45 * sin(t * 1.9 - w)) * (0.8 + 0.2 * sin(t * 6.3 + r * 6.28 - w * 4.0));",
                    "Float3", p=place_in_floats(g), t=g.time(), h=height, r=shade, amount=g.scalar_param("Bend", 6.0))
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
    breeze = g.smoothstep(.56, .90, g.texture("T_ValleyWater_M", g.add_(g.div(at, 640.0), g.mul(t, .0011)), "Masks")["R"])
    calm = g.lerp(g.scalar_param("CalmShare", .16), 1.0, breeze)
    small = g.mul(ripples(5.3, (.921, .389), .55), g.one_minus(g.smoothstep(6000.0, 30000.0, far)))
    middle = g.mul(ripples(19.0, (.755, -.656), .85), g.one_minus(g.smoothstep(30000.0, 180000.0, far)))
    long = g.mul(ripples(83.0, (.995, .100), 1.3), g.lerp(1.0, .35, g.smoothstep(60000.0, 400000.0, far)))
    slope = g.mul(g.mul(g.add_(g.add_(g.mul(small, .7), g.mul(middle, .55)), g.mul(long, .45)), calm), g.scalar_param("RippleStrength", .24))
    # The ripples that got too small for the pixels live on as roughness.
    rough = g.lerp(g.scalar_param("Roughness", .035), g.lerp(.05, .15, breeze), g.smoothstep(4000.0, 120000.0, far))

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
              WaterScatteringCoefficients=g.vector_param("Scattering", (.000045, .00020, .00020)), WaterAbsorptionCoefficients=g.vector_param("Absorption", (.0058, .00115, .00135)),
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


# Four places belong to the glide (SkyCarrierGlidePath.h, metres from the middle of the valley): the lid it comes down through (Cloud),
# the one it climbs into (the end of Climb), the walls it flies between (Canyon) and the white at the very end. The last three are only
# there for the camera that is close to them. The camera of Climb looks back, so its lid must not lie between it and the horizon before
# the last moments: thin air at that distance is finer than the step of the ray march and breaks into dots.
HEAPS = """
const float2 door[3] = {float2(-2900.0, -1050.0), float2(2148.0, -229.0), float2(3771.0, 79.0)};
const float high_ = step(1400.0, eye.z);
const float down = 1.0 - smoothstep(500.0, 1100.0, length(at - door[0]));
const float close_ = 1.0 - smoothstep(60.0, 300.0, length(eye.xy - door[1]));
const float out_ = (1.0 - smoothstep(350.0, 900.0, length(at - door[1]))) * close_ * close_ * (1.0 - high_);
const float white = (1.0 - smoothstep(350.0, 800.0, length(at - door[2]))) * (1.0 - smoothstep(60.0, 420.0, length(eye.xy - door[2]))) * high_;
float lid = max(max(down, out_), white);
const float2 way = float2(0.949, 0.314);
const float2 on = at - float2(1915.0, -535.0);
const float aside = abs(on.x * way.y - on.y * way.x);
const float run = dot(on, way);
const float wall = smoothstep(140.0, 380.0, aside) * (1.0 - smoothstep(900.0, 1700.0, aside)) * smoothstep(-300.0, 200.0, run) * (1.0 - smoothstep(3200.0, 4200.0, run)) *
                   high_ * (1.0 - smoothstep(2400.0, 2800.0, length(eye.xy - float2(1915.0, -535.0))));
float2 off = at - float2(2900.0, 3700.0);
float open = 1.0 - smoothstep(1300.0, 3300.0, length(float2(off.x * 0.788 - off.y * 0.615, (off.x * 0.615 + off.y * 0.788) * 0.6)));
float cover = max(max(saturate((weather * 0.62 + wide * 0.38 - clear) * 3.2) * (1.0 - open), wall * saturate(0.55 + 1.6 * (weather - 0.4))), lid);
// The underside of the lid hangs in lumps: a flat one is a straight white band across the picture. The large lumps alone hang down
// like walls with square corners, so small ones break their edges.
float up = (z - base + 270.0 * out_ + lid * (420.0 * (lump - 0.5) + 160.0 * (bits - 0.5))) / lerp(low, high, cover);
float need = 1.0 - 0.70 * cover * sqrt(saturate(1.0 - up * 0.87)) - 0.45 * smoothstep(0.55, 1.0, lid) * (1.0 - smoothstep(0.45, 0.80, up));
return float3(lerp(1.3, need, saturate(cover * 8.0)), up, lid);
"""

# How much is left of the lid the glide comes down through. It thins out within a second and a half once the camera is out of it, in the
# middle of the cut: what is left of it between the camera and the horizon is finer than the step of the ray march and breaks into dots.
# Air hides the view by the exponential of its thickness, so the thickness goes by the cube: else the view would open at the very end.
LEFT = """
const float2 door = float2(-2900.0, -1050.0);
const float left = 1.0 - smoothstep(250.0, 570.0, length(eye - door));
return lerp(1.0, left * left * left, saturate(8.0 - 8.0 * smoothstep(500.0, 1100.0, length(at - door))));
"""


def m_clouds(g):
    """Fair weather over the valley: cumulus with flat bases and round heads, and a few torn shreds that drift past the ridges.
    Metres above the sea. A volume of noise is cut by a cover that shrinks with height, so the heads are round on every side (a
    height field would draw its map out into pillars). The heaps close, and hang lower, where the glide comes down out of the clouds
    and where it leaves into them, and stand up on both sides of its last cut, but only while the camera is there: from afar such a lid is a smooth loaf. Between the sun and the valley they stay open, or their shadows would put out the whole scene."""
    def sample(name, at, kind="VolumeTexture"):
        node = g.add("Material.TextureSample", "TextureSampleProperties",
                     {"texture": {"assetId": asset_id(name), "expectedClass": kind}, "samplerType": "Masks", "samplerSource": "FromTextureAsset",
                      "mipValueMode": "MipLevel", "constMipValue": 0})
        g.link(at, node, "Coordinates")
        return node["R"]

    world = g.mul(place_in_floats(g), .01)
    ground, z = g.mask(world, "rg"), g.mask(world, "b")
    # The pattern is read towards +X, so the clouds drift towards -X (cm/s, as the component's wind velocity).
    p = g.add_(world, g.mul(g.time(), g.append(g.append(g.mul(g.scalar_param("WindSpeed", 1400.0), .01), 0.0), 0.0)))
    weather = sample("T_CloudWeather", g.mul(g.mask(p, "rg"), 1 / 9000), "Texture2D")
    wide = sample("T_CloudWeather", g.add_(g.mul(g.mask(p, "rg"), 1 / 27000), .37), "Texture2D")
    shape = sample("TV_CloudShape", g.mul(p, 1 / 3300))
    eye = g.add("Material.TruncateWorldPosition")
    g.link(g.op("Material.CameraPosition"), eye, "Input")
    heads = sample("TV_CloudErosion", g.mul(p, 1 / 900))
    puffs = sample("TV_CloudErosion", g.mul(p, 1 / 250))
    # x: how much of the noise it takes to be cloud here, y: height in the heap from 0 to 1, z: how much of the lid of the glide is here.
    heap = g.custom("cover of the heaps", HEAPS, "Float3", at=ground, eye=g.mul(eye, .01), z=z, weather=weather, wide=wide, lump=heads, bits=puffs, clear=g.scalar_param("Clear", .50),
                    base=g.scalar_param("HeapBase", 1180.0), low=g.scalar_param("HeapLow", 260.0), high=g.scalar_param("HeapHigh", 900.0))
    need, up, lid = g.mask(heap, "r"), g.mask(heap, "g"), g.mask(heap, "b")
    body = g.sub(shape, need)
    # The two finer noises add at most .11.
    fine = g.sub(g.add_(g.mul(heads, .16), g.mul(puffs, .06)), .11)
    heaps = g.mul(g.saturate(g.div(g.add_(body, fine), g.scalar_param("Edge", .07))), g.smoothstep(-.03, .10, g.add_(up, g.mul(g.sub(shape, .5), .08))))
    heaps = g.mul(heaps, g.step(up, 1.15))
    heaps = g.mul(heaps, g.custom("what is left of the first lid", LEFT, "Float1", at=ground, eye=g.mul(g.mask(eye, "rg"), .01)))
    # Shreds: thin, half as dense, at the height of the ridges and only over the valley.
    rest = g.div(g.sub(z, g.scalar_param("ShredHeight", 520.0)), g.scalar_param("ShredDepth", 170.0))
    layer = g.saturate(g.one_minus(g.mul(rest, rest)))
    region = g.mul(g.smoothstep(.50, .74, sample("T_CloudWeather", g.add_(g.mul(g.mask(p, "rg"), 1 / 5200), (.61, .13)), "Texture2D")),
                   g.one_minus(g.smoothstep(3800.0, 6500.0, g.length(ground))))
    torn = g.add_(g.mul(sample("TV_CloudErosion", g.mul(g.mul(p, (1.0, 1.0, 1.7)), 1 / 1700)), .7), g.mul(sample("TV_CloudErosion", g.mul(g.mul(p, (1.0, 1.0, 1.4)), 1 / 420)), .3))
    shreds = g.mul(g.saturate(g.mul(g.sub(torn, g.add_(g.scalar_param("ShredClear", .60), g.mul(g.one_minus(layer), .4))), 2.6)), g.mul(region, g.scalar_param("ShredDensity", .35)))
    shreds = g.mul(shreds, g.step(.001, layer))
    density = g.max_(heaps, shreds)
    # Told by four reads whether the air can hold a cloud.
    coarse = g.max_(g.mul(g.saturate(g.mul(g.add_(body, .12), 30.0)), g.mul(g.step(-.08, up), g.step(up, 1.15))), g.mul(g.step(.001, layer), g.step(.001, region)))
    # Inside the lid the air is a little thicker, so the horizon does not show through, but no more than that: a ray towards the horizon
    # takes a sample every 75 m, and air that one sample can hide the view with breaks into dots. It also glows a little: the light that
    # a real cloud scatters more often than the renderer follows it. Without it the way through the cloud is a flat dark grey, and with the same glow
    # everywhere a flat white. So the air comes in wisps that stream past, and the underside, which gets the least of that light, is greyer.
    wisps = g.add_(.45, g.mul(1.1, puffs))
    extinction = g.mul(g.mul(density, g.scalar_param("Extinction", .020)), g.lerp(1.0, g.mul(wisps, g.scalar_param("LidThickness", 1.3)), lid))
    lit = g.mul(g.lerp(.30, 1.0, g.smoothstep(.0, .45, up)), g.add_(.62, g.mul(.70, heads)))
    glow = g.mul(extinction, g.mul(g.mul(lid, lit), g.scalar_param("LidGlow", .75)))

    fog = g.add("Material.SurfaceVolumetricFogCloud", "SurfaceVolumetricFogCloudProperties", {"emissiveOnly": False})
    g.link((.985, .985, .985), fog, "Albedo")
    g.link(g.append(g.append(extinction, extinction), extinction), fog, "Extinction")
    g.link(g.append(g.append(glow, glow), glow), fog, "EmissiveColor")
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
    "M_ValleyFence": solid(False, False, "T_ValleyFence", "the weathered wood of the fence", True),
    "M_ValleyDecal": m_decal, "M_ValleyBlade": m_blade, "M_ValleyWater": m_water, "M_ValleyFar": m_far, "M_ValleyClouds": m_clouds,
}


def write(folder):
    """Writes every source and returns the names."""
    folder.mkdir(exist_ok=True)
    for name, build in MATERIALS.items():
        g = Graph(name)
        comment, properties = build(g)
        (folder / f"{name}.rmaterial").write_text(g.document("Valley of the sky carrier demo: " + comment, properties), encoding="utf-8", newline="\n")
    (folder / "M_ValleyGround.rmaterial").write_text(m_ground(), encoding="utf-8", newline="\n")
    (folder / "M_ValleyTrack.rmaterial").write_text(m_track(), encoding="utf-8", newline="\n")
    return [*MATERIALS, "M_ValleyGround", "M_ValleyTrack"]
