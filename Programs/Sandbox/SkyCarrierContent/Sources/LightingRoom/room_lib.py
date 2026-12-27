"""Shapes of the lighting room (Blender 5.3, metres, +Z up): what carrier_lib.Part does not have, and the material table."""
import math
import pathlib
import sys

import bpy
from mathutils import Matrix, Vector

HERE = pathlib.Path(__file__).resolve().parent
sys.path.append(str(HERE.parent))
import carrier_lib as lib  # noqa: E402

# name: (texture set, tile metres, colour, metallic, roughness, emissive colour, luminance)
MATERIALS = {
    "PanelWhite":  (None, 1, (0.84, 0.83, 0.81), 0, 0.28, None, 0),
    "ShellWhite":  (None, 1, (0.86, 0.85, 0.83), 0, 0.12, None, 0),
    "PanelGrey":   (None, 1, (0.34, 0.345, 0.355), 0, 0.42, None, 0),
    "FrameGrey":   (None, 1, (0.62, 0.615, 0.605), 0, 0.32, None, 0),
    "FloorGloss":  (None, 1, (0.70, 0.69, 0.67), 0, 0.075, None, 0),
    "Steel":       (None, 1, (0.60, 0.60, 0.61), 1, 0.24, None, 0),
    "Chrome":      (None, 1, (0.78, 0.78, 0.79), 1, 0.07, None, 0),
    "TrimBlack":   (None, 1, (0.014, 0.014, 0.016), 0, 0.16, None, 0),
    "Rubber":      (None, 1, (0.022, 0.022, 0.023), 0, 0.72, None, 0),
    "CableOrange": (None, 1, (0.80, 0.215, 0.025), 0, 0.38, None, 0),
    "LightWhite":  (None, 1, (0.8, 0.8, 0.8), 0, 0.5, (1.0, 0.955, 0.90), 1200),
    "LightStrip":  (None, 1, (0.8, 0.8, 0.8), 0, 0.5, (1.0, 0.965, 0.92), 700),
    "LightBlue":   (None, 1, (0.1, 0.1, 0.1), 0, 0.5, (0.30, 0.66, 1.0), 420),
    "KeyLight":    (None, 1, (0.1, 0.1, 0.1), 0, 0.5, (0.62, 0.86, 1.0), 160),
    "Screen":      ("Screen", None, (1, 1, 1), 0, 0.10, (1, 1, 1), 170),
    "Label":       ("Label", None, (1, 1, 1), 0, 0.40, None, 0),
}
lib.MATERIALS = MATERIALS
SCREENS = {"Vitals": (0, 0), "Scan": (1, 0), "Orbit": (0, 1), "Grid": (1, 1)}                 # cells of T_Screen (2 x 2)
LABELS = {"Hazard": (0, 0), "Arrow": (1, 0), "Barcode": (2, 0), "Number": (3, 0), "Stop": (0, 1), "Cross": (1, 1), "Lines": (2, 1), "Text": (3, 1)}


class Part(lib.Part):
    def slab(self, centre, size, mat, bevel=.012, rot=None, taper=(1, 1)):
        return self.box(centre, size, mat, bevel, rot, taper)

    def picture(self, centre, size, mat, cell, rot=None):
        """A flat picture that looks along -Y (before rot). cell is its place in the sheet: column, row, columns, rows."""
        m = rot or Matrix.Identity(3); w, h = size[0] / 2, size[1] / 2
        f = self.poly([Vector(centre) + m @ Vector((x * w, 0, z * h)) for x, z in ((-1, -1), (1, -1), (1, 1), (-1, 1))], mat)
        c, r, cols, rows = cell; pad = .004
        u0, u1 = (c + pad) / cols, (c + 1 - pad) / cols; v0, v1 = 1 - (r + 1 - pad) / rows, 1 - (r + pad) / rows
        self.unwrapped[f] = dict(zip(f.verts, ((u0, v0), (u1, v0), (u1, v1), (u0, v1))))

    def label(self, centre, size, name, rot=None):
        self.picture(centre, size, "Label", (*LABELS[name], 4, 2), rot)

    def screen(self, centre, size, name, rot=None):
        self.picture(centre, size, "Screen", (*SCREENS[name], 2, 2), rot)

    def revolve(self, profile, mats, half=0.0, at=(0, 0, 0), rot=None, sides=64):
        """A closed (radius, height) profile led round a racetrack: two half circles joined by straights of 2 x half along X.
        half = 0 is a plain ring. mats names the material of every edge of the profile, or of all of them."""
        m, at = rot or Matrix.Identity(3), Vector(at); path = []
        for i in range(sides + 1):
            a = -math.pi / 2 + math.pi * i / sides; path.append((half, a))
        for i in range(0 if half else 1, sides + 1 if half else sides):
            a = math.pi / 2 + math.pi * i / sides; path.append((-half, a))
        rows = [[self.bm.verts.new(at + m @ Vector((x + r * math.cos(a), r * math.sin(a), z))) for x, a in path] for r, z in profile]
        n = len(path)
        for k in range(len(profile)):
            a, b = rows[k], rows[(k + 1) % len(profile)]; slot = self.slot(mats if isinstance(mats, str) else mats[k])
            for i in range(n):
                f = self.bm.faces.new((a[i], a[(i + 1) % n], b[(i + 1) % n], b[i])); f.material_index = slot

    def track(self, radius, half, z0, z1, mat, soft=.01, at=(0, 0, 0), top=None, sides=64):
        """A solid racetrack slab with softened edges. top names another material for the upper face."""
        path = [(half if i < sides + 1 else -half, -math.pi / 2 + math.pi * (i if i < sides + 1 else i - 1) / sides) for i in range(2 * sides + 2)] if half else [(0, math.tau * i / (2 * sides)) for i in range(2 * sides)]
        rows = [[self.bm.verts.new(Vector(at) + Vector((x + r * math.cos(a), r * math.sin(a), z))) for x, a in path]
                for r, z in ((radius - soft, z0), (radius - soft * .3, z0 + soft * .3), (radius, z0 + soft), (radius, z1 - soft), (radius - soft * .3, z1 - soft * .3), (radius - soft, z1))]
        n = len(path); slot = self.slot(mat)
        for a, b in zip(rows, rows[1:]):
            for i in range(n):
                self.bm.faces.new((a[i], a[(i + 1) % n], b[(i + 1) % n], b[i])).material_index = slot
        self.bm.faces.new(rows[0][::-1]).material_index = slot
        self.bm.faces.new(rows[-1]).material_index = self.slot(top or mat)

    def drum(self, a, b, radius, mat, soft=.012, sides=40, cap=None):
        """A cylinder with softened rims from a to b."""
        a, b = Vector(a), Vector(b); q = (b - a).to_track_quat("Z", "Y"); long = (b - a).length; soft = min(soft, radius * .5, long * .45)
        rows = [[self.bm.verts.new(a + q @ Vector((r * math.cos(t), r * math.sin(t), z))) for t in (math.tau * i / sides for i in range(sides))]
                for r, z in ((radius - soft, 0), (radius - soft * .3, soft * .3), (radius, soft), (radius, long - soft), (radius - soft * .3, long - soft * .3), (radius - soft, long))]
        slot = self.slot(mat)
        for r0, r1 in zip(rows, rows[1:]):
            for i in range(sides):
                self.bm.faces.new((r0[i], r0[(i + 1) % sides], r1[(i + 1) % sides], r1[i])).material_index = slot
        for ring in (rows[0][::-1], rows[-1]):
            self.bm.faces.new(ring).material_index = self.slot(cap or mat)

    def limb(self, a, b, sizes, side, mat, power=3.2, around=36, along=14, bow=0.0):
        """A moulded arm shell from a to b. sizes are (place 0..1, width across side, height) rows; side is the hinge axis."""
        a, b, side = Vector(a), Vector(b), Vector(side).normalized(); way = (b - a).normalized(); up = side.cross(way).normalized(); rows = []
        for k in range(along + 1):
            t = k / along; w, h = lib.lerp_table(sizes, t); c = a.lerp(b, t) + up * bow * math.sin(math.pi * t); row = []
            for i in range(around):
                s = math.tau * i / around; x, y = math.cos(s), math.sin(s)
                row.append(self.bm.verts.new(c + side * math.copysign(abs(x) ** (2 / power), x) * w / 2 + up * math.copysign(abs(y) ** (2 / power), y) * h / 2))
            rows.append(row)
        slot = self.slot(mat)
        for r0, r1 in zip(rows, rows[1:]):
            for i in range(around):
                self.bm.faces.new((r0[i], r0[(i + 1) % around], r1[(i + 1) % around], r1[i])).material_index = slot
        for ring in (rows[0][::-1], rows[-1]):
            self.bm.faces.new(ring).material_index = slot

    def screw(self, at, normal, size=.012, mat="Steel"):
        at, normal = Vector(at), Vector(normal).normalized()
        self.drum(at - normal * .004, at + normal * size * .35, size, mat, .003, 14); self.drum(at + normal * size * .2, at + normal * size * .42, size * .5, "Rubber", .001, 6)

    def rail(self, points, radius=.02, mat="Chrome", bend=.09):
        """A bar whose corners are bent round."""
        points = [Vector(p) for p in points]; path = [points[0]]
        for a, c, b in zip(points, points[1:], points[2:]):
            u, v = (a - c).normalized(), (b - c).normalized(); d = min(bend, (a - c).length * .49, (b - c).length * .49)
            p, q = c + u * d, c + v * d
            path += [p.lerp(c, t).lerp(c.lerp(q, t), t) for t in (0, .2, .4, .6, .8, 1)]
        self.tube([*path, points[-1]], radius, mat, 18)

    def finish(self, smooth=42):
        ob = self.build("Room", smooth); mod = ob.modifiers.new("Weighted", "WEIGHTED_NORMAL"); mod.keep_sharp = True; mod.weight = 60
        return ob


SMUDGE_TILE = 2.6                                       # metres
# How much a surface shows wiping marks and hands; the rest is nearly new.
WORN = {"FloorGloss": 1.0, "Steel": .9, "Chrome": .5, "ShellWhite": .45, "PanelWhite": .6, "PanelGrey": .6, "FrameGrey": .5, "TrimBlack": .7}


def wear(nodes, links, bsdf, worn, colour, roughness):
    """Wiping marks in the gloss, the same sums as m_plain of make_room_content.py."""
    def maths(kind, a, b):
        n = nodes.new("ShaderNodeMath"); n.operation = kind
        for socket, value in zip(n.inputs, (a, b)):
            if isinstance(value, (int, float)):
                socket.default_value = value
            else:
                links.new(value, socket)
        return n.outputs[0]

    def marks(scale):
        at = nodes.new("ShaderNodeVectorMath"); at.operation = "SCALE"; at.inputs["Scale"].default_value = scale
        links.new(nodes.new("ShaderNodeUVMap").outputs[0], at.inputs[0]); image = nodes.new("ShaderNodeTexImage")
        image.image = bpy.data.images.load(str(HERE / "Textures/T_Smudge.png"), check_existing=True); image.image.colorspace_settings.name = "Non-Color"
        split = nodes.new("ShaderNodeSeparateColor"); links.new(at.outputs[0], image.inputs[0]); links.new(image.outputs["Color"], split.inputs[0])
        return split.outputs

    near, broad = marks(1 / SMUDGE_TILE), marks(.31 / SMUDGE_TILE)
    dull = maths("ADD", maths("MULTIPLY", near[0], .11), maths("MULTIPLY", maths("MULTIPLY", broad[2], near[1]), .05))
    links.new(maths("ADD", maths("MULTIPLY", dull, worn), roughness), bsdf.inputs["Roughness"])
    tint = nodes.new("ShaderNodeVectorMath"); tint.operation = "SCALE"; tint.inputs[0].default_value = colour
    links.new(maths("SUBTRACT", 1.0, maths("MULTIPLY", broad[2], .05 * worn)), tint.inputs["Scale"]); links.new(tint.outputs[0], bsdf.inputs["Base Color"])


def material(name):
    found = bpy.data.materials.get(name)
    if found:
        return found
    sheet, _, colour, metallic, roughness, emissive, nits = MATERIALS[name]
    m = bpy.data.materials.new(name); m.use_nodes = True; m.use_backface_culling = True; m.diffuse_color = (*colour, 1)
    nodes, links = m.node_tree.nodes, m.node_tree.links; bsdf = next(n for n in nodes if n.type == "BSDF_PRINCIPLED")
    bsdf.inputs["Base Color"].default_value = (*colour, 1); bsdf.inputs["Metallic"].default_value = metallic; bsdf.inputs["Roughness"].default_value = roughness
    if emissive:
        bsdf.inputs["Emission Color"].default_value = (*emissive, 1); bsdf.inputs["Emission Strength"].default_value = nits / 100
    if sheet:
        image = nodes.new("ShaderNodeTexImage"); image.image = bpy.data.images.load(str(HERE / f"Textures/T_{sheet}.png"), check_existing=True)
        links.new(image.outputs["Color"], bsdf.inputs["Emission Color" if emissive else "Base Color"])
        if emissive:
            bsdf.inputs["Base Color"].default_value = (.01, .01, .012, 1)
    elif WORN.get(name):
        wear(nodes, links, bsdf, WORN[name], colour, roughness)
    return m


lib.material = material
