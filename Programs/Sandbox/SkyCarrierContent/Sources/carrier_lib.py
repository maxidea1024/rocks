"""Modelling helpers shared by the sky carrier stages (Blender 5.3, metres, +X bow, +Z up)."""
import math, pathlib, random
import bmesh, bpy
from mathutils import Matrix, Vector

SOURCE = pathlib.Path(__file__).resolve().parent
TEXTURES = SOURCE / "Textures"
# name: (texture set, tile metres, tint, metallic factor, roughness factor, emissive, strength)
MATERIALS = {
    "HullLight":    ("Hull", 16, (0.42, 0.445, 0.47), 1, 1, None, 0),
    "HullDark":     ("Hull", 16, (0.150, 0.168, 0.188), 1, 1, None, 0),
    "BellyPlate":   ("Hull", 16, (0.125, 0.134, 0.147), 1, 1, None, 0),          # Belly*: everything below the deck edge
    "BellyBand":    ("Hull", 16, (0.082, 0.089, 0.099), 1, 1, None, 0),
    "HullAccent":   ("Hull", 16, (0.030, 0.170, 0.195), 1, 1, None, 0),
    "Deck":         ("Deck", 12, (0.50, 0.53, 0.55), 1, 1, None, 0),
    "LineWhite":    ("Deck", 12, (4.5, 4.55, 4.35), 1, 1, None, 0),              # Line*: paint on the plates of the deck, whose set is dark
    "LineAmber":    ("Deck", 12, (6.6, 2.7, 0.20), 1, 1, None, 0),
    "DuctRim":      ("Rim", None, (1.0, 1.0, 1.0), 1, 1, None, 0),            # unwrapped by Part.lathe
    "Mech":         ("Mech", 8, (0.30, 0.31, 0.33), 1, 1, None, 0),
    "PaintWhite":   (None, 1, (0.72, 0.73, 0.71), 0, 0.62, None, 0),
    "PaintAmber":   (None, 1, (0.80, 0.33, 0.02), 0, 0.58, None, 0),
    "Glass":        (None, 1, (0.020, 0.020, 0.014), 0, 0.04, None, 0),
    "PaintRed":     (None, 1, (0.42, 0.030, 0.020), 0, 0.50, None, 0),
    "Cockpit":      (None, 1, (0.120, 0.125, 0.130), 0, 0.62, None, 0),
    "Carbon":       (None, 1, (0.022, 0.023, 0.026), 0.3, 0.30, None, 0),
    "Chrome":       (None, 1, (0.62, 0.62, 0.64), 1, 0.12, None, 0),
    "HudGlass":     (None, 1, (0.02, 0.05, 0.03), 0, 0.05, None, 0),
    "Helmet":       (None, 1, (0.105, 0.110, 0.105), 0, 0.42, None, 0),
    "StoreGrey":    (None, 1, (0.300, 0.310, 0.315), 0, 0.50, None, 0),
    "WheelHub":     (None, 1, (0.36, 0.36, 0.35), 1, 0.42, None, 0),
    "ScreenGreen":  (None, 1, (0.01, 0.03, 0.01), 0, 0.2, (0.10, 1.0, 0.32), 1.5),
    "FlightSuit":   (None, 1, (0.085, 0.100, 0.070), 0, 0.85, None, 0),
    "CanopyGlass":  (None, 1, (0.74, 0.40, 0.11), 1, 0.05, None, 0),
    "SmokedGlass":  (None, 1, (0.045, 0.060, 0.072), 1, 0.05, None, 0),
    "BareMetal":    (None, 1, (0.46, 0.45, 0.43), 1, 0.30, None, 0),
    "HotMetal":     (None, 1, (0.27, 0.185, 0.150), 1, 0.36, None, 0),
    "BladeMetal":   (None, 1, (0.20, 0.21, 0.225), 1, 0.27, None, 0),
    "Rubber":       (None, 1, (0.018, 0.018, 0.018), 0, 0.85, None, 0),
    "LightWarm":    (None, 1, (0.1, 0.1, 0.1), 0, 0.5, (1.0, 0.70, 0.38), 6),
    "LightCool":    (None, 1, (0.1, 0.1, 0.1), 0, 0.5, (0.55, 0.85, 1.0), 8),
    "LightRed":     (None, 1, (0.1, 0.0, 0.0), 0, 0.5, (1.0, 0.03, 0.02), 14),
    "LightGreen":   (None, 1, (0.0, 0.1, 0.0), 0, 0.5, (0.03, 1.0, 0.22), 10),
    "ThrusterGlow": (None, 1, (0.02, 0.05, 0.08), 0, 0.4, (0.05, 0.32, 1.0), 14),
    "JetBurner":    (None, 1, (0.03, 0.025, 0.022), 1, 0.5, None, 0),
    "JetSkin":      ("Fighter", None, (1.0, 1.0, 1.0), 1, 1, None, 0),
    "LifterSkin":   ("Lifter", None, (1.0, 1.0, 1.0), 1, 1, None, 0),
    "CockpitDisplay": (None, 1, (0.01, 0.012, 0.014), 0, 0.18, (0.10, 0.55, 0.45), 1.2),
    "DroneSkin":    ("Drone", 3, (0.225, 0.235, 0.235), 1, 1, None, 0),
    "DroneOlive":   ("Drone", 3, (0.150, 0.152, 0.120), 1, 1, None, 0),
    "DroneDark":    ("Drone", 3, (0.070, 0.074, 0.077), 1, 1, None, 0),
    "TunnelWall":   ("Hull", 16, (0.200, 0.215, 0.230), 1, 1, None, 0),          # Tunnel*: inside, out of reach of the sky
    "TunnelPanel":  ("Hull", 16, (0.360, 0.375, 0.390), 1, 1, None, 0),
    "TunnelRib":    ("Mech", 8, (0.220, 0.230, 0.250), 1, 1, None, 0),
    "TunnelDeck":   ("Deck", 12, (0.340, 0.360, 0.380), 1, 1, None, 0),
    "TunnelRim":    ("Rim", None, (0.80, 0.80, 0.80), 1, 1, None, 0),
    "TunnelPipe":   (None, 1, (0.46, 0.45, 0.43), 1, 0.36, None, 0),
    "TunnelAmber":  (None, 1, (0.80, 0.33, 0.02), 0, 0.58, None, 0),
    "LampAmber":    (None, 1, (0.1, 0.1, 0.1), 0, 0.5, (1.0, 0.48, 0.13), 8),
    "LampWhite":    (None, 1, (0.1, 0.1, 0.1), 0, 0.5, (0.70, 0.88, 1.0), 8),
    "LampRed":      (None, 1, (0.1, 0.1, 0.1), 0, 0.5, (1.0, 0.055, 0.03), 8),
    "CockpitTrim":  ("Trim", .5, (0.050, 0.052, 0.056), 1, 1, None, 0),       # padded lining of the cockpit
    "JetDark":      ("Skin", 4, (0.09, 0.10, 0.115), 1, 1, None, 0),
}


def occlusion_node(m):
    """The glTF exporter reads ambient occlusion from a node group with this exact name."""
    group = bpy.data.node_groups.get("glTF Material Output")
    if not group:
        group = bpy.data.node_groups.new("glTF Material Output", "ShaderNodeTree")
        group.interface.new_socket("Occlusion", in_out="INPUT", socket_type="NodeSocketFloat")
        group.nodes.new("NodeGroupInput")
    node = m.node_tree.nodes.new("ShaderNodeGroup")
    node.node_tree = group
    return node


def material(name):
    found = bpy.data.materials.get(name)
    if found:
        return found
    texture_set, _, tint, metallic, roughness, emissive, strength = MATERIALS[name]
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    m.use_backface_culling = True
    nodes, links = m.node_tree.nodes, m.node_tree.links
    bsdf = next(n for n in nodes if n.type == "BSDF_PRINCIPLED")
    bsdf.inputs["Base Color"].default_value = (*tint, 1)
    bsdf.inputs["Metallic"].default_value = metallic
    bsdf.inputs["Roughness"].default_value = roughness
    m.diffuse_color = (*tint, 1)
    if name in ("CanopyGlass", "SmokedGlass", "HudGlass"):                           # tinted, see-through; exported as alpha BLEND
        bsdf.inputs["Alpha"].default_value = 0.15 if name == "HudGlass" else 0.56
        m.surface_render_method = "BLENDED"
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
        grime, worn = nodes.new("ShaderNodeVertexColor"), nodes.new("ShaderNodeMix")   # stage_detail.py computes the colour
        grime.layer_name, worn.data_type, worn.blend_type, worn.name = "Grime", "RGBA", "MULTIPLY", "Worn"
        worn.inputs["Factor"].default_value = 1
        a, b = [s for s in worn.inputs if s.type == "RGBA"][:2]
        links.new(out, a); links.new(grime.outputs["Color"], b)
        links.new(next(s for s in worn.outputs if s.type == "RGBA"), bsdf.inputs["Base Color"])
        split = nodes.new("ShaderNodeSeparateColor")
        links.new(image("ORM", False).outputs["Color"], split.inputs[0])
        links.new(split.outputs[1], bsdf.inputs["Roughness"])
        links.new(split.outputs[2], bsdf.inputs["Metallic"])
        links.new(split.outputs[0], occlusion_node(m).inputs["Occlusion"])
        normal = nodes.new("ShaderNodeNormalMap")
        links.new(image("Normal", False).outputs["Color"], normal.inputs["Color"])
        links.new(normal.outputs["Normal"], bsdf.inputs["Normal"])
    return m


class Part:
    """A bmesh under construction. Faces carry material slots; UVs are box projected in metres."""

    def __init__(self, name):
        self.name, self.bm, self.slots, self.unwrapped = name, bmesh.new(), [], {}

    def slot(self, mat):
        if mat not in self.slots:
            self.slots.append(mat)
        return self.slots.index(mat)

    def poly(self, points, mat):
        f = self.bm.faces.new([self.bm.verts.new(p) for p in points])
        f.material_index = self.slot(mat)
        return f

    def box(self, centre, size, mat, bevel=0.0, rot=None, taper=(1, 1), shift=(0, 0)):
        """taper scales the top face in x and y, shift moves it. A bevel gives a chamfered box (26 faces)."""
        half, centre = [v / 2 for v in size], Vector(centre)
        c = min(bevel, min(half) * .9)
        signs = [(x, y, z) for x in (-1, 1) for y in (-1, 1) for z in (-1, 1)]
        def place(q):
            t = (q[2] / half[2] + 1) / 2
            v = Vector((q[0] * (1 + (taper[0] - 1) * t) + shift[0] * t, q[1] * (1 + (taper[1] - 1) * t) + shift[1] * t, q[2]))
            return centre + (rot @ v if rot else v)
        new, slot, middle = self.bm.verts.new, self.slot(mat), centre + (rot @ Vector((shift[0] / 2, shift[1] / 2, 0)) if rot else Vector((shift[0] / 2, shift[1] / 2, 0)))
        if c <= 0:
            v = {q: new(place([q[i] * half[i] for i in range(3)])) for q in signs}
            corner = lambda q, axis: v[q]
        else:
            v = {(q, k): new(place([q[i] * (half[i] - (0 if i == k else c)) for i in range(3)])) for q in signs for k in range(3)}
            corner = lambda q, axis: v[(q, axis)]
        loops = []
        for k in range(3):
            i, j = [m for m in range(3) if m != k]
            for e in (-1, 1):
                def at(u, w):
                    q = [0, 0, 0]; q[k], q[i], q[j] = e, u, w
                    return tuple(q)
                loops.append([corner(at(*uw), k) for uw in ((-1, -1), (1, -1), (1, 1), (-1, 1))])
        if c > 0:
            for k in range(3):                           # edges parallel to axis k
                i, j = [m for m in range(3) if m != k]
                for u in (-1, 1):
                    for w in (-1, 1):
                        lo, hi = [0, 0, 0], [0, 0, 0]
                        lo[k], hi[k] = -1, 1
                        lo[i] = hi[i] = u
                        lo[j] = hi[j] = w
                        lo, hi = tuple(lo), tuple(hi)
                        loops.append([v[(lo, i)], v[(hi, i)], v[(hi, j)], v[(lo, j)]])
            loops += [[v[(q, 0)], v[(q, 1)], v[(q, 2)]] for q in signs]
        faces = []
        for loop in loops:
            n = (loop[1].co - loop[0].co).cross(loop[2].co - loop[0].co)
            f = self.bm.faces.new(loop if n.dot(loop[0].co + loop[1].co + loop[2].co - 3 * middle) > 0 else loop[::-1])
            f.material_index = slot
            faces.append(f)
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

    def tube(self, points, r, mat, sides=12, closed=False):
        """A round bar bent through the points, without gaps at the bends."""
        points = [Vector(q) for q in points]
        if closed:
            points = points + points[:1]
        ways = [(b - a).normalized() for a, b in zip(points, points[1:])]
        rows, side = [], ways[0].orthogonal().normalized()
        for k, q in enumerate(points):
            before, after = ways[k - 1] if k else ways[-1] if closed else ways[0], ways[k] if k < len(ways) else ways[0] if closed else ways[-1]
            way = (before + after).normalized()
            side = (side - way * side.dot(way)).normalized()
            up, wide = way.cross(side), 1 / max(.5, way.dot(after))       # a mitred ring is wider across the bend
            bend = after - before
            across = (bend - way * bend.dot(way)).normalized() if bend.length > 1e-4 else None
            ring = []
            for t in (math.tau * i / sides for i in range(sides)):
                v = (side * math.cos(t) + up * math.sin(t)) * r
                ring.append(self.bm.verts.new(q + (v + across * v.dot(across) * (wide - 1) if across else v)))
            rows.append(ring)
        slot = self.slot(mat)
        faces = [self.bm.faces.new((a[i], a[(i + 1) % sides], b[(i + 1) % sides], b[i])) for a, b in zip(rows, rows[1:]) for i in range(sides)]
        if not closed:
            faces += [self.bm.faces.new(rows[0][::-1]), self.bm.faces.new(rows[-1])]
        for f in faces:
            f.material_index = slot
        return faces

    def lathe(self, at, profile, mat, sides=64, closed=False, across=None, turns=8):
        """Revolves (radius, z) points about the vertical axis through at. Listed downwards, the wall faces outwards.
        across gives the texture V of every point (0 is the top of the image); U then repeats turns times round the ring."""
        rows = [[self.bm.verts.new((at[0] + r * math.cos(a), at[1] + r * math.sin(a), at[2] + z)) for a in (math.tau * i / sides for i in range(sides))] for r, z in profile]
        slot = self.slot(mat)
        for k, (a, b) in enumerate(zip(rows, rows[1:] + (rows[:1] if closed else []))):
            for i in range(sides):
                j = (i + 1) % sides
                f = self.bm.faces.new((a[i], b[i], b[j], a[j]))
                f.material_index = slot
                if across:
                    u0, u1 = i * turns / sides, (i + 1) * turns / sides
                    self.unwrapped[f] = {a[i]: (u0, 1 - across[k]), b[i]: (u0, 1 - across[k + 1]), b[j]: (u1, 1 - across[k + 1]), a[j]: (u1, 1 - across[k])}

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

    def face_outwards(self):
        """Flips every closed shell whose signed volume is negative. Open shells keep the order they were built in."""
        self.bm.faces.ensure_lookup_table()
        seen, flipped = set(), 0
        for first in self.bm.faces:
            if first in seen:
                continue
            shell, stack, closed = [], [first], True
            seen.add(first)
            while stack:
                f = stack.pop(); shell.append(f)
                for e in f.edges:
                    closed &= len(e.link_faces) == 2
                    for g in e.link_faces:
                        if g not in seen:
                            seen.add(g); stack.append(g)
            if closed:
                o, volume = shell[0].verts[0].co, 0.0
                for f in shell:
                    v = [q.co - o for q in f.verts]
                    volume += sum(v[0].dot(v[i].cross(v[i + 1])) for i in range(1, len(v) - 1))
                if volume < 0:
                    flipped += 1
                    for f in shell:
                        f.normal_flip()
        return flipped

    @staticmethod
    def worn(face):
        """True for the faces that lose their paint first: chamfers, much narrower than the faces on both sides."""
        convex = [e.is_manifold and e.calc_face_angle_signed(0) > .26 for e in face.edges]
        if len(convex) == 3:
            return all(convex) and face.calc_area() < .01
        if len(convex) != 4:
            return False
        for e, f in ((face.edges[i], face.edges[i + 2]) for i in (0, 1) if convex[i] and convex[i + 2]):
            width = (e.verts[0].co + e.verts[1].co - f.verts[0].co - f.verts[1].co).length / 2
            beside = [g.calc_area() / max(q.calc_length(), 1e-6) for q in (e, f) for g in q.link_faces if g is not face]
            if width < .30 and width < .6 * min(beside):
                return True
        return False

    def build(self, collection="SkyCarrier", smooth_deg=None):
        bm = self.bm
        flipped = self.face_outwards()
        if flipped:
            print(self.name, "closed shells turned outwards:", flipped)
        bm.normal_update()
        uv = bm.loops.layers.uv.new("UVMap")
        tiles = [MATERIALS[m][1] for m in self.slots]
        for f in bm.faces:
            n, t = f.normal, tiles[f.material_index] or 1
            ax, ay, az = abs(n.x), abs(n.y), abs(n.z)
            known = self.unwrapped.get(f)
            for loop in f.loops:
                if known:
                    loop[uv].uv = known[loop.vert]
                    continue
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
        aged = collection in ("SkyCarrier", "Turrets", "Tunnel")   # the ship keeps the edge wear of every corner in the grime's alpha
        if aged:
            layer = bm.loops.layers.float_color.new("Grime")
            for f in bm.faces:
                colour = (1, 1, 1, 0 if self.worn(f) else 1)
                for loop in f.loops:
                    loop[layer] = colour
        mesh = bpy.data.meshes.new(self.name)
        bm.to_mesh(mesh)
        bm.free()
        for m in self.slots:
            mesh.materials.append(material(m))
        if not aged:
            grime = mesh.color_attributes.new("Grime", "FLOAT_COLOR", "POINT")
            grime.data.foreach_set("color", [1.0] * (4 * len(mesh.vertices)))
        grime = mesh.color_attributes["Grime"]
        mesh.color_attributes.active_color = grime
        mesh.color_attributes.render_color_index = 0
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
