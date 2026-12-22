"""Modelling helpers shared by the sky carrier stages (Blender 5.3, metres, +X bow, +Z up)."""
import math, pathlib, random
import bmesh, bpy
from mathutils import Matrix, Vector

SOURCE = pathlib.Path(__file__).resolve().parent
TEXTURES = SOURCE / "Textures"
# name: (texture set, tile metres, tint, metallic factor, roughness factor, emissive, strength)
MATERIALS = {
    "HullLight":    ("Hull", 16, (0.215, 0.235, 0.255), 1, 1, None, 0),
    "HullDark":     ("Hull", 16, (0.062, 0.071, 0.081), 1, 1, None, 0),
    "HullAccent":   ("Hull", 16, (0.012, 0.085, 0.10), 1, 1, None, 0),
    "Deck":         ("Deck", 12, (0.50, 0.53, 0.55), 1, 1, None, 0),
    "Mech":         ("Mech", 8, (0.30, 0.31, 0.33), 1, 1, None, 0),
    "PaintWhite":   (None, 1, (0.72, 0.73, 0.71), 0, 0.62, None, 0),
    "PaintAmber":   (None, 1, (0.80, 0.33, 0.02), 0, 0.58, None, 0),
    "Glass":        (None, 1, (0.010, 0.016, 0.020), 0, 0.06, None, 0),
    "BareMetal":    (None, 1, (0.46, 0.45, 0.43), 1, 0.30, None, 0),
    "Rubber":       (None, 1, (0.018, 0.018, 0.018), 0, 0.85, None, 0),
    "LightWarm":    (None, 1, (0.1, 0.1, 0.1), 0, 0.5, (1.0, 0.70, 0.38), 6),
    "LightCool":    (None, 1, (0.1, 0.1, 0.1), 0, 0.5, (0.55, 0.85, 1.0), 8),
    "LightRed":     (None, 1, (0.1, 0.0, 0.0), 0, 0.5, (1.0, 0.03, 0.02), 14),
    "LightGreen":   (None, 1, (0.0, 0.1, 0.0), 0, 0.5, (0.03, 1.0, 0.22), 10),
    "ThrusterGlow": (None, 1, (0.02, 0.05, 0.08), 0, 0.4, (0.05, 0.32, 1.0), 14),
    "JetSkin":      ("Skin", 4, (0.30, 0.33, 0.36), 1, 1, None, 0),
    "JetDark":      ("Skin", 4, (0.09, 0.10, 0.115), 1, 1, None, 0),
}


def material(name):
    found = bpy.data.materials.get(name)
    if found:
        return found
    texture_set, _, tint, metallic, roughness, emissive, strength = MATERIALS[name]
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nodes, links = m.node_tree.nodes, m.node_tree.links
    bsdf = next(n for n in nodes if n.type == "BSDF_PRINCIPLED")
    bsdf.inputs["Base Color"].default_value = (*tint, 1)
    bsdf.inputs["Metallic"].default_value = metallic
    bsdf.inputs["Roughness"].default_value = roughness
    m.diffuse_color = (*tint, 1)
    if emissive:
        bsdf.inputs["Emission Color"].default_value = (*emissive, 1)
        bsdf.inputs["Emission Strength"].default_value = strength
    if texture_set:
        def image(kind, colour):
            path = str(TEXTURES / f"T_{texture_set}_{kind}.png")
            node = nodes.new("ShaderNodeTexImage")
            node.image = bpy.data.images.load(path, check_existing=True)
            node.image.colorspace_settings.name = "sRGB" if colour else "Non-Color"
            return node
        mix = nodes.new("ShaderNodeMix")
        mix.data_type, mix.blend_type = "RGBA", "MULTIPLY"
        mix.inputs["Factor"].default_value = 1
        a, b = [s for s in mix.inputs if s.type == "RGBA"][:2]
        out = next(s for s in mix.outputs if s.type == "RGBA")
        links.new(image("BaseColor", True).outputs["Color"], a)
        b.default_value = (*tint, 1)
        links.new(out, bsdf.inputs["Base Color"])
        split = nodes.new("ShaderNodeSeparateColor")
        links.new(image("ORM", False).outputs["Color"], split.inputs[0])
        links.new(split.outputs[1], bsdf.inputs["Roughness"])
        links.new(split.outputs[2], bsdf.inputs["Metallic"])
        normal = nodes.new("ShaderNodeNormalMap")
        links.new(image("Normal", False).outputs["Color"], normal.inputs["Color"])
        links.new(normal.outputs["Normal"], bsdf.inputs["Normal"])
    return m


class Part:
    """A bmesh under construction. Faces carry material slots; UVs are box projected in metres."""

    def __init__(self, name):
        self.name, self.bm, self.slots = name, bmesh.new(), []

    def slot(self, mat):
        if mat not in self.slots:
            self.slots.append(mat)
        return self.slots.index(mat)

    def poly(self, points, mat):
        f = self.bm.faces.new([self.bm.verts.new(p) for p in points])
        f.material_index = self.slot(mat)
        return f

    def box(self, centre, size, mat, bevel=0.0, rot=None, taper=(1, 1), shift=(0, 0)):
        """taper scales the top face in x and y, shift moves it."""
        hx, hy, hz = (s / 2 for s in size)
        base = Matrix.Translation(centre) @ (rot.to_4x4() if rot else Matrix())
        corners = [(-1, -1), (1, -1), (1, 1), (-1, 1)]
        low = [self.bm.verts.new(base @ Vector((x * hx, y * hy, -hz))) for x, y in corners]
        top = [self.bm.verts.new(base @ Vector((x * hx * taper[0] + shift[0], y * hy * taper[1] + shift[1], hz)))
               for x, y in corners]
        faces = [self.bm.faces.new(low[::-1]), self.bm.faces.new(top)]
        faces += [self.bm.faces.new((low[i], low[(i + 1) % 4], top[(i + 1) % 4], top[i])) for i in range(4)]
        for f in faces:
            f.material_index = self.slot(mat)
        if bevel:
            edges = list({e for f in faces for e in f.edges})
            made = bmesh.ops.bevel(self.bm, geom=edges, offset=bevel, segments=1, affect="EDGES", profile=0.5)
            for f in made["faces"]:
                f.material_index = self.slot(mat)
        return faces

    def cylinder(self, a, b, r0, mat, r1=None, sides=16, caps=True):
        a, b = Vector(a), Vector(b)
        r1 = r0 if r1 is None else r1
        q = (b - a).to_track_quat("Z", "Y")
        rings = [[self.bm.verts.new(p + q @ Vector((r * math.cos(t), r * math.sin(t), 0)))
                  for t in (2 * math.pi * i / sides for i in range(sides))] for p, r in ((a, r0), (b, r1))]
        faces = [self.bm.faces.new((rings[0][i], rings[0][(i + 1) % sides], rings[1][(i + 1) % sides], rings[1][i]))
                 for i in range(sides)]
        if caps:
            faces += [self.bm.faces.new(rings[0][::-1]), self.bm.faces.new(rings[1])]
        for f in faces:
            f.material_index = self.slot(mat)
        return faces

    def loft(self, rings, pick, caps=True):
        """Skins closed rings of equal length. pick(centre, normal, segment) names the material."""
        verts = [[self.bm.verts.new(p) for p in ring] for ring in rings]
        n, faces = len(rings[0]), []
        for a, b in zip(verts, verts[1:]):
            for i in range(n):
                quad = (a[i], a[(i + 1) % n], b[(i + 1) % n], b[i])
                faces.append((self.bm.faces.new(quad), i))
        if caps:
            faces += [(self.bm.faces.new(verts[0][::-1]), -1), (self.bm.faces.new(verts[-1]), -1)]
        self.bm.normal_update()
        for f, i in faces:
            f.material_index = self.slot(pick(f.calc_center_median(), f.normal, i))
        return [f for f, _ in faces]

    def relief(self, faces, seed, chance=0.35, gap=0.12, depth=(-0.18, 0.22), mat=None):
        """Raises or sinks a random subset of faces, so panels catch light as real geometry."""
        rng = random.Random(seed)
        faces = [f for f in faces if f.is_valid and len(f.verts) == 4]
        groups = {}
        for f in faces:
            if rng.random() < chance:
                groups.setdefault(round(rng.uniform(*depth), 2), []).append(f)
        for d, some in groups.items():
            bmesh.ops.inset_individual(self.bm, faces=some, thickness=gap, depth=d, use_even_offset=True)
            if mat:
                for f in some:
                    if rng.random() < 0.3:
                        f.material_index = self.slot(mat)

    def mirror_y(self):
        geom = self.bm.verts[:] + self.bm.edges[:] + self.bm.faces[:]
        copy = bmesh.ops.duplicate(self.bm, geom=geom)["geom"]
        for v in (g for g in copy if isinstance(g, bmesh.types.BMVert)):
            v.co.y = -v.co.y
        bmesh.ops.reverse_faces(self.bm, faces=[g for g in copy if isinstance(g, bmesh.types.BMFace)])

    def build(self, collection="SkyCarrier", smooth_deg=None):
        bm = self.bm
        bm.normal_update()
        uv = bm.loops.layers.uv.new("UVMap")
        tiles = [MATERIALS[m][1] for m in self.slots]
        for f in bm.faces:
            n, t = f.normal, tiles[f.material_index]
            ax, ay, az = abs(n.x), abs(n.y), abs(n.z)
            for loop in f.loops:
                p = loop.vert.co
                if az >= ax and az >= ay:
                    w = (p.x, p.y if n.z > 0 else -p.y)
                elif ay >= ax:
                    w = (p.x if n.y < 0 else -p.x, p.z)
                else:
                    w = (p.y if n.x > 0 else -p.y, p.z)
                loop[uv].uv = (w[0] / t, w[1] / t)
            f.smooth = smooth_deg is not None
        if smooth_deg is not None:
            limit = math.radians(smooth_deg)
            for e in bm.edges:
                e.smooth = len(e.link_faces) == 2 and e.calc_face_angle(3.2) < limit
        old = bpy.data.objects.get(self.name)
        if old:
            bpy.data.meshes.remove(old.data)
        mesh = bpy.data.meshes.new(self.name)
        bm.to_mesh(mesh)
        bm.free()
        for m in self.slots:
            mesh.materials.append(material(m))
        group = bpy.data.collections.get(collection)
        if not group:
            group = bpy.data.collections.new(collection)
            bpy.context.scene.collection.children.link(group)
        ob = bpy.data.objects.new(self.name, mesh)
        group.objects.link(ob)
        print(self.name, len(mesh.polygons), "faces", [round(v, 2) for v in ob.dimensions])
        return ob


def lerp_table(table, x):
    """Linear interpolation in rows (x, a, b, ...), ascending x."""
    if x <= table[0][0]:
        return table[0][1:]
    for lo, hi in zip(table, table[1:]):
        if x <= hi[0]:
            t = (x - lo[0]) / (hi[0] - lo[0])
            return tuple(a + (b - a) * t for a, b in zip(lo[1:], hi[1:]))
    return table[-1][1:]


def spaced(lo, hi, step):
    n = max(1, round((hi - lo) / step))
    return [lo + (hi - lo) * i / n for i in range(n + 1)]
