"""The pieces of the courtyard (Blender 5.3, metres). sponza_layout.py says where they stand."""
import math
import pathlib
import random
import sys

import bmesh
import bpy
from mathutils import Matrix, Vector

HERE = pathlib.Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parents[2] / "SkyCarrierContent/Sources")]
import carrier_lib as lib  # noqa: E402
from sponza_layout import BALL, BAY, COURT, CROWN, DEPTH, FLOOR, SPRING, TOP, WALL  # noqa: E402

H = BAY / 2
# name: (texture set, tile metres, tint, roughness factor, emissive colour, nits)
SURFACES = {
    "Ashlar":     ("Ashlar", 3.2, (1.0, 1.0, 1.0), 1.0, None, 0),
    "Trim":       ("Stone", 2.0, (1.0, 1.0, 1.0), 1.0, None, 0),
    "Marble":     ("Stone", 2.0, (1.12, 1.10, 1.06), .72, None, 0),
    "Paver":      ("Paver", 3.2, (1.0, 1.0, 1.0), 1.0, None, 0),
    "Plaster":    ("Plaster", 3.0, (1.0, 1.0, 1.0), 1.0, None, 0),
    "Wood":       ("Wood", 1.5, (1.0, 1.0, 1.0), 1.0, None, 0),
    "RoofTile":   ("Clay", 1.6, (1.0, 1.0, 1.0), 1.0, None, 0),
    "Pot":        ("Clay", 1.6, (1.0, .92, .84), .95, None, 0),
    "FabricRed":  ("Fabric", .5, (.56, .035, .028), 1.0, None, 0),
    "FabricGreen": ("Fabric", .5, (.050, .27, .075), 1.0, None, 0),
    "FabricBlue": ("Fabric", .5, (.040, .115, .42), 1.0, None, 0),
    "Iron":       (None, 1.0, (.055, .050, .046), .55, None, 0),
    "Leaf":       (None, 1.0, (.085, .19, .055), .50, None, 0),
    "White":      (None, 1.0, (.80, .80, .80), .55, None, 0),
    "Flame":      (None, 1.0, (.8, .8, .8), .5, (1.0, .72, .42), 4000),
}


def material(name):
    """The surface as Cycles sees it. make_sponza_content.py makes the engine's material from the same table."""
    found = bpy.data.materials.get(name)
    if found:
        return found
    sheet, _, tint, rough, emissive, nits = SURFACES[name]
    m = bpy.data.materials.new(name); m.use_nodes = True; m.use_backface_culling = True; m.diffuse_color = (*tint, 1)
    nodes, links = m.node_tree.nodes, m.node_tree.links; bsdf = next(n for n in nodes if n.type == "BSDF_PRINCIPLED")
    bsdf.inputs["Base Color"].default_value = (*tint, 1); bsdf.inputs["Roughness"].default_value = rough; bsdf.inputs["Metallic"].default_value = 0
    if emissive:
        bsdf.inputs["Emission Color"].default_value = (*emissive, 1); bsdf.inputs["Emission Strength"].default_value = nits
    base, packed = HERE / f"Textures/T_Sponza{sheet}_BC.png", HERE / f"Textures/T_Sponza{sheet}_NRA.png"
    if sheet and base.exists():
        def image(path, space):
            node = nodes.new("ShaderNodeTexImage"); node.image = bpy.data.images.load(str(path), check_existing=True); node.image.colorspace_settings.name = space
            return node
        mix = nodes.new("ShaderNodeMix"); mix.data_type, mix.blend_type = "RGBA", "MULTIPLY"; mix.inputs["Factor"].default_value = 1
        a, b = [s for s in mix.inputs if s.type == "RGBA"][:2]; links.new(image(base, "sRGB").outputs["Color"], a); b.default_value = (*tint, 1)
        links.new(next(s for s in mix.outputs if s.type == "RGBA"), bsdf.inputs["Base Color"])
        split = nodes.new("ShaderNodeSeparateColor"); links.new(image(packed, "Non-Color").outputs["Color"], split.inputs[0])
        gloss = nodes.new("ShaderNodeMath"); gloss.operation = "MULTIPLY"; links.new(split.outputs[2], gloss.inputs[0]); gloss.inputs[1].default_value = rough
        links.new(gloss.outputs[0], bsdf.inputs["Roughness"])
        # The sheet keeps X and Y of the normal; Z follows from them. +Y points up the texture (OpenGL).
        join = nodes.new("ShaderNodeCombineColor"); links.new(split.outputs[0], join.inputs[0]); links.new(split.outputs[1], join.inputs[1]); join.inputs[2].default_value = .94
        normal = nodes.new("ShaderNodeNormalMap"); links.new(join.outputs[0], normal.inputs["Color"]); links.new(normal.outputs["Normal"], bsdf.inputs["Normal"])
    return m


lib.MATERIALS = {name: (row[0], row[1], row[2], 0, row[3], row[4], row[5]) for name, row in SURFACES.items()}
lib.material = material


def run(points):
    """The way along a line of points, from 0."""
    out = [0.0]
    for a, b in zip(points, points[1:]):
        out.append(out[-1] + math.dist(a, b))
    return out


class Piece(lib.Part):
    """A mesh made of closed shells. Faces that always touch a neighbour are marked hidden: they turn the shell the right way
    round and are then dropped, so that they take no lightmap.
    A surface that bends is unwrapped along its bend. The box mapping of the library turns to another side at 45 degrees and
    shows a crease there."""

    def __init__(self, name):
        super().__init__(f"SM_Sponza_{name}"); self.hidden = []

    def shell(self, quads, mat, hidden=(), along=()):
        """Faces of one closed shell. quads are lists of points; equal points become one vertex. along holds, in the order of
        quads, the texture place of every point in metres, or None for a face that takes the box mapping."""
        verts, faces = {}, []

        def vert(p):
            key = tuple(round(v, 5) for v in p)
            if key not in verts:
                verts[key] = self.bm.verts.new(p)
            return verts[key]

        for i, quad in enumerate(quads):
            loop = []
            for p in quad:
                v = vert(p)
                if v not in loop:
                    loop.append(v)
            if len(loop) < 3:
                continue
            name = mat[i] if isinstance(mat, list) else mat; f = self.bm.faces.new(loop); f.material_index = self.slot(name)
            faces.append(f)
            if i < len(along) and along[i]:
                tile, known = SURFACES[name][1], {}
                for q, (u, v) in zip(quad, along[i]):
                    known.setdefault(vert(q), (u / tile, v / tile))
                self.unwrapped[f] = known
            if i in hidden:
                self.hidden.append(f)
        # The quads may be wound either way: face_outwards turns whole shells and needs one winding in each.
        bmesh.ops.recalc_face_normals(self.bm, faces=faces)

    def block(self, x, y, z, mat, bevel=.012, hide=()):
        """A box from ranges. hide names sides that touch a neighbour, such as '-z +x'; those boxes have no bevel."""
        lo, hi = [Vector(v) for v in zip(x, y, z)]
        if not hide:
            return self.box((lo + hi) / 2, hi - lo, mat, bevel)
        faces = self.box((lo + hi) / 2, hi - lo, mat); names = ("-x", "+x", "-y", "+y", "-z", "+z")
        self.hidden += [f for f, name in zip(faces, names) if name in hide.split()]
        return faces

    def moulding(self, profile, x0, x1, mat, ends=False, hide=()):
        """A closed (y, z) profile drawn along X. hide lists profile edges that lie against a wall."""
        n = len(profile); a = [(x0, y, z) for y, z in profile]; b = [(x1, y, z) for y, z in profile]
        quads = [[a[i], a[(i + 1) % n], b[(i + 1) % n], b[i]] for i in range(n)]; way = run([*profile, profile[0]])
        self.shell([*quads, a, b[::-1]], mat, (*hide, *(() if ends else (n, n + 1))), [[(x0, way[i]), (x0, way[i + 1]), (x1, way[i + 1]), (x1, way[i])] for i in range(n)])

    def square_moulding(self, profile, mat, at=(0, 0), caps=True, hide=""):
        """A (half width, z) profile led round a square, listed upwards. caps closes both ends, neither (False) or the upper one ("top").
        hide names sides that nobody sees, such as '+x +y'."""
        rings = [[(at[0] + sx * r, at[1] + sy * r, z) for sx, sy in ((-1, -1), (1, -1), (1, 1), (-1, 1))] for r, z in profile]
        quads = [[p[i], p[(i + 1) % 4], q[(i + 1) % 4], q[i]] for p, q in zip(rings, rings[1:]) for i in range(4)]
        n = len(quads); sides = [i for i, name in enumerate(("-y", "+x", "+y", "-x")) if name in hide.split()]
        hidden = [i for i in range(n) if i % 4 in sides] + ([n] if caps == "top" else [] if caps else [n, n + 1])
        way = run(profile); along = [[(-r0, a), (r0, a), (r1, b), (-r1, b)] for (r0, _), (r1, _), a, b in zip(profile, profile[1:], way, way[1:]) for _ in range(4)]
        self.shell([*quads, rings[0][::-1], rings[-1]], mat, hidden, along)

    def turned(self, profile, mat, at=(0, 0, 0), sides=32, caps=(True, True)):
        """A (radius, z) profile revolved about the vertical, listed upwards; the ends are closed. The texture goes round a whole
        number of times. On a thin piece that would stretch it: there it goes half way round and comes back."""
        rings = [[(at[0] + r * math.cos(math.tau * i / sides), at[1] + r * math.sin(math.tau * i / sides), at[2] + z) for i in range(sides)] for r, z in profile]
        quads = [[p[i], p[(i + 1) % sides], q[(i + 1) % sides], q[i]] for p, q in zip(rings, rings[1:]) for i in range(sides)]
        tile = SURFACES[mat][1]; girth = math.tau * sum(r for r, _ in profile) / len(profile); times = max(1, round(girth / tile))
        if .7 < girth / (times * tile) < 1.4:
            around = [times * tile * i / sides for i in range(sides + 1)]
        else:
            around = [girth / 2 * (1 - abs(2 * i / sides - 1)) for i in range(sides + 1)]
        up = [at[2] + profile[0][1] + s for s in run(profile)]
        along = [[(around[i], a), (around[i + 1], a), (around[i + 1], b), (around[i], b)] for a, b in zip(up, up[1:]) for i in range(sides)]
        n = len(quads); self.shell([*quads, rings[0][::-1], rings[-1]], mat, [n + i for i in (0, 1) if not caps[i]], along)

    def arch_wall(self, half, a, h, spring, top, y0, y1, mat, inside, segments=28, middle=0.0, hide_back=False):
        """A wall across X with a round (half axes a, h) opening above spring. inside is the material of the reveal."""
        arc = [(-a * math.cos(math.pi * i / segments), spring + h * math.sin(math.pi * i / segments)) for i in range(segments + 1)]
        path = [(-half, spring), *arc, (half, spring)]; quads, mats, hidden, along = [], [], [], []; way = run(path)

        def add(quad, m, hide=False, place=None):
            if hide:
                hidden.append(len(quads))
            quads.append([(x + middle, y, z) for x, y, z in quad]); mats.append(m); along.append(place)

        for k, ((xa, za), (xb, zb)) in enumerate(zip(path, path[1:])):
            pier = k in (0, len(path) - 2)
            add([(xa, y0, za), (xb, y0, zb), (xb, y0, top), (xa, y0, top)], mat); add([(xa, y1, za), (xb, y1, zb), (xb, y1, top), (xa, y1, top)], mat, hide_back)
            add([(xa, y0, za), (xb, y0, zb), (xb, y1, zb), (xa, y1, za)], inside, pier, [(y0, way[k]), (y0, way[k + 1]), (y1, way[k + 1]), (y1, way[k])]); add([(xa, y0, top), (xb, y0, top), (xb, y1, top), (xa, y1, top)], mat, True)
        for x in (-half, half):
            add([(x, y0, spring), (x, y1, spring), (x, y1, top), (x, y0, top)], mat, True)
        self.shell(quads, mats, hidden, along)

    def arch_band(self, profile, a, h, spring, mat, segments=28, hide=()):
        """A closed (distance from the reveal, y) profile led round an arch."""
        rows = []
        for i in range(segments + 1):
            t = math.pi * i / segments; rows.append([(-(a + d) * math.cos(t), y, spring + (h + d) * math.sin(t)) for d, y in profile])
        n = len(profile); quads = [[p[i], p[(i + 1) % n], q[(i + 1) % n], q[i]] for p, q in zip(rows, rows[1:]) for i in range(n)]
        hidden = [i for i in range(len(quads)) if i % n in hide]; across = run([*profile, profile[0]])
        out = sum(d for d, _ in profile) / n; way = run([((a + out) * math.cos(math.pi * i / segments), (h + out) * math.sin(math.pi * i / segments)) for i in range(segments + 1)])
        along = [[(s, across[i]), (s, across[i + 1]), (e, across[i + 1]), (e, across[i])] for s, e in zip(way, way[1:]) for i in range(n)]
        self.shell([*quads, rows[0], rows[-1][::-1]], mat, (*hidden, len(quads), len(quads) + 1), along)

    def vault(self, x, y, spring, rise, mat, steps=14):
        """A groined vault over the ranges x and y, seen from below: the higher of two crossing barrels."""
        cx, cy, ax, ay = sum(x) / 2, sum(y) / 2, (x[1] - x[0]) / 2, (y[1] - y[0]) / 2
        at = [math.sin(math.pi / 2 * (2 * i / (2 * steps) * 2 - 2) / 2) for i in range(2 * steps + 1)]
        up = lambda u, v: spring + rise * max(math.sqrt(max(0, 1 - u * u)), math.sqrt(max(0, 1 - v * v)))
        grid = [[self.bm.verts.new((cx + ax * u, cy + ay * v, up(u, v))) for u in at] for v in at]; slot = self.slot(mat); n = 2 * steps; tile = SURFACES[mat][1]
        # Every barrel is unwrapped along its own bend, so the texture breaks only at the groins.
        bend = lambda half: [s - w[steps] for w in [run([(half * u, rise * math.sqrt(max(0, 1 - u * u))) for u in at])] for s in w]
        over_x, over_y, number = bend(ax), bend(ay), {grid[j][i]: (i, j) for j in range(n + 1) for i in range(n + 1)}
        for j in range(n):
            for i in range(n):
                p, q, r, s = grid[j][i], grid[j][i + 1], grid[j + 1][i + 1], grid[j + 1][i]
                rising = (i - steps + .5) * (j - steps + .5) > 0                     # the groins run along the diagonals of the cells
                for loop in ([p, r, q], [p, s, r]) if rising else ([p, s, q], [q, s, r]):
                    f = self.bm.faces.new(loop); f.material_index = slot; places = [number[v] for v in loop]
                    first = sum(abs(at[a]) for a, _ in places) < sum(abs(at[b]) for _, b in places)      # the barrel that arches over X
                    self.unwrapped[f] = {v: ((over_x[a] if first else v.co.x) / tile, (-v.co.y if first else -over_y[b]) / tile) for v, (a, b) in zip(loop, places)}

    def leaf(self, at, angle, length, width, foot, lean, curl, mat, rows=9, across=6, thick=.012, lobes=4):
        """A carved leaf on a bell: it climbs from radius foot, leans out and curls over at the tip."""
        grid = ([], []); c, s = math.cos(angle), math.sin(angle)
        for i in range(rows + 1):
            t = i / rows; bend = max(0, (t - .62) / .38)
            z = length * (t - .30 * bend * bend); r = foot + lean * t * t + curl * math.sin(bend * math.pi / 2) * .8
            w = width * (math.sin(math.pi * (.16 + .80 * t)) ** .7) * (1 + .13 * math.cos(t * lobes * math.tau)) / 2
            for side, row in enumerate(grid):
                line = []
                for k in range(across + 1):
                    u = 2 * k / across - 1; rib = .018 * (1 - abs(u)) ** 2 + .010 * math.cos(u * 3 * math.pi) * (1 - t)
                    out = r + (rib if side == 0 else -thick) - .22 * w * u * u; x, y = out, u * w
                    line.append((at[0] + x * c - y * s, at[1] + x * s + y * c, at[2] + z))
                row.append(line)
        front, back = grid; quads, along = [], []; place = lambda i, k: (angle + (k / across - .5) * width, at[2] + length * i / rows)
        for i in range(rows):
            for k in range(across):
                along += [[place(i, k), place(i, k + 1), place(i + 1, k + 1), place(i + 1, k)], [place(i, k), place(i + 1, k), place(i + 1, k + 1), place(i, k + 1)]]
                quads += [[front[i][k], front[i][k + 1], front[i + 1][k + 1], front[i + 1][k]], [back[i][k], back[i + 1][k], back[i + 1][k + 1], back[i][k + 1]]]
            for k in (0, across):
                quads.append([front[i][k], front[i + 1][k], back[i + 1][k], back[i][k]]); along.append(None)
        for k in range(across):
            quads += [[front[rows][k], front[rows][k + 1], back[rows][k + 1], back[rows][k]], [front[0][k], back[0][k], back[0][k + 1], front[0][k + 1]]]
        self.shell(quads, mat, (), along)

    def done(self, smooth=38):
        self.face_outwards()
        bmesh.ops.delete(self.bm, geom=[f for f in self.hidden if f.is_valid], context="FACES")
        self.hidden = []; ob = self.build("Sponza", smooth)
        mod = ob.modifiers.new("Weighted", "WEIGHTED_NORMAL"); mod.keep_sharp = True; mod.weight = 60
        return ob


# ---------------------------------------------------------------- lower storey

R = 1.25                                                # opening of the lower arches; the wall above a column is as wide as .7
PROUD = .006                                            # keeps faces of two pieces out of one plane, where they would flicker
THICK = .35                                             # half of the thickness of the lower arch wall


def column(name, plinth, r0, r1, height, foot, capital, leaves, half):
    """half is half of the abacus: it must cover the foot of the wall that stands on it."""
    p = Piece(name); z = foot
    if foot:                                            # the gallery's columns stand on the pedestals of the balustrade
        p.square_moulding([(plinth + .035, 0), (plinth + .035, .10), (plinth, .14), (plinth, foot - .16), (plinth + .02, foot - .13), (plinth + .05, foot - .09), (plinth + .05, foot)], "Trim")
    side = r0 * 1.42
    p.block((-side, side), (-side, side), (z, z + r0 * .55), "Marble", .012); z += r0 * .55
    b = r0 * 1.36; k = r0 / .30
    torus = lambda big, mid, tall, start: [(mid + big * math.cos(t), start + tall / 2 + tall / 2 * math.sin(t)) for t in (math.radians(v) for v in range(-80, 81, 20))]
    base = [(b * .93, 0), *torus(.055 * k, b - .055 * k, .11 * k, 0), (b * .90, .115 * k), (b * .84, .135 * k), (b * .84, .155 * k), *torus(.035 * k, b * .86 - .02 * k, .07 * k, .16 * k), (r0 * 1.05, .245 * k), (r0, .28 * k)]
    neck = height - capital; shaft = [(r0 - (r0 - r1) * t ** 1.8, .28 * k + (neck - z - .28 * k) * t) for t in (i / 7 for i in range(1, 8))]
    p.turned([*base, *shaft], "Marble", (0, 0, z), 40, (False, False))
    ring = [(r1 * 1.0, 0), (r1 * 1.16, .012), (r1 * 1.20, .028 * k), (r1 * 1.16, .046 * k), (r1 * 1.02, .055 * k)]
    bell = [*ring, (r1 * 1.0, .08 * k), *[(r1 * (1.0 + .52 * t ** 2.6), .08 * k + (capital - .20 * k) * t) for t in (i / 7 for i in range(1, 8))]]
    p.turned(bell, "Marble", (0, 0, neck), 40, (False, False))
    for row, (count, share, wide) in enumerate(leaves):
        for i in range(count):
            p.leaf((0, 0, neck + .06 * k), math.tau * (i + .5 * row) / count, (capital - .16 * k) * share, wide, r1 * 1.0, r1 * (.18 + .16 * row), r1 * (.30 + .10 * row), "Marble")
    top = height - .12 * k
    for q in range(4):                                  # scrolls under the corners of the abacus
        a = math.pi / 4 + q * math.pi / 2; d = Vector((math.cos(a), math.sin(a), 0)); c = d * (half * 1.13) + Vector((0, 0, top - .075 * k))
        path = [c + (d * math.cos(t) + Vector((0, 0, 1)) * math.sin(t)) * (.068 * k * (1 - i / 26)) for i, t in enumerate(math.pi / 2 - v * .42 for v in range(23))]
        p.tube([d * r1 * 1.15 + Vector((0, 0, top - .19 * k)), d * r1 * 1.55 + Vector((0, 0, top - .065 * k)), *path], .017 * k, "Marble", 8)
    p.square_moulding([(half * .90, top), (half * .94, top + .035 * k), (half, top + .06 * k), (half, height)], "Marble")
    return p.done(48)


def column_lower():
    return column("ColumnLower", 0, .30, .255, SPRING, 0, .62, ((8, .52, .185), (8, .86, .185)), .42)


def column_upper():
    return column("ColumnUpper", .25, .175, .150, 2.6, 1.0, .40, ((8, .80, .110),), .325)


COURSE = [(0, -.30), (-.05, -.30), (-.07, -.27), (-.07, -.23), (-.10, -.20), (-.145, -.15), (-.16, -.11), (-.16, -.075), (-.19, -.06), (-.19, 0), (0, 0)]   # string course: (out of the wall, below the top)
ARCHIVOLT = [(0, 0), (0, -.035), (.075, -.035), (.085, -.055), (.16, -.055), (.175, -.085), (.215, -.085), (.225, 0)]


def arch(name, a, spring, top, thick, course):
    p = Piece(name)
    p.arch_wall(H, a, a, spring, top, -thick, thick, "Ashlar", "Trim")
    for face in (-1, 1):
        p.arch_band([(d, face * (thick - y)) for d, y in ARCHIVOLT], a, a, spring, "Trim", hide=(len(ARCHIVOLT) - 1,))
    y = -thick - .115; w0, w1, z0, z1 = .095, .15, spring + a - .015, spring + a + .33
    p.shell([[(-w0, y, z0), (w0, y, z0), (w1, y, z1), (-w1, y, z1)], [(-w0, -thick, z0), (-w1, -thick, z1), (w1, -thick, z1), (w0, -thick, z0)],
             *[[(s * w0, y, z0), (s * w1, y, z1), (s * w1, -thick, z1), (s * w0, -thick, z0)] for s in (-1, 1)],
             [(-w0, y, z0), (-w0, -thick, z0), (w0, -thick, z0), (w0, y, z0)], [(-w1, y, z1), (w1, y, z1), (w1, -thick, z1), (-w1, -thick, z1)]], "Trim", (1,))
    if course:
        p.moulding([(-thick + dy, top + dz) for dy, dz in COURSE], -H, H, "Trim", hide=(len(COURSE) - 1,))
    return p.done()


def arch_lower():
    return arch("ArchLower", R, SPRING, FLOOR, THICK, True)


def arch_upper():
    return arch("ArchUpper", 1.30, 2.6, TOP, .25, True)


RISE = 1.52
VAULT = (THICK, DEPTH)


def vault_lower():
    p = Piece("VaultLower"); p.vault((-H, H), VAULT, SPRING, RISE, "Plaster"); return p.done()


def vault_corner():
    p = Piece("VaultCorner"); p.vault((0, DEPTH), (0, DEPTH), SPRING, RISE, "Plaster"); return p.done()


def rib_lower():
    """The arch across the arcade behind every column, with the pilaster that carries it on the outer wall."""
    p = Piece("RibLower"); lo, hi = THICK, DEPTH; half = (hi - lo) / 2
    p.arch_wall(half, half - .20, 1.32, SPRING, FLOOR - .30, -.21, .21, "Trim", "Trim", 24, (lo + hi) / 2)
    for v in p.bm.verts:                                # made across X, turned to run away from the courtyard
        v.co = Vector((-v.co.y, v.co.x, v.co.z))
    p.block((-.21, .21), (DEPTH - .20, DEPTH), (.16, SPRING - .16), "Trim", 0, "+y -z +z")
    # The arch is deeper than the abacus of the column: a corbel carries the rest.
    p.shell([[(x, y, z) for y, z in ((.30, SPRING + PROUD), (.30, SPRING - .26), (.40, SPRING - .24), (.52, SPRING - .12), (.575, SPRING - .07), (.575, SPRING + PROUD))][::d] for x, d in ((-.235, 1), (.235, -1))]
            + [[(-.235, *a), (.235, *a), (.235, *b), (-.235, *b)] for a, b in (lambda q: list(zip(q, q[1:] + q[:1])))([(.30, SPRING + PROUD), (.30, SPRING - .26), (.40, SPRING - .24), (.52, SPRING - .12), (.575, SPRING - .07), (.575, SPRING + PROUD)])], "Trim", (2,))
    for z0, profile in ((0, [(0, 0), (.05, 0), (.05, .10), (.02, .14), (0, .16)]), (SPRING - .16, [(0, 0), (.02, .02), (.05, .06), (.05, .13), (0, .16)])):
        ring = lambda d, z: [(-.21 - d, DEPTH, z0 + z), (-.21 - d, DEPTH - .20 - d, z0 + z), (.21 + d, DEPTH - .20 - d, z0 + z), (.21 + d, DEPTH, z0 + z)]
        rows = [ring(d, z) for d, z in profile]; quads = [[a[i], a[(i + 1) % 4], b[(i + 1) % 4], b[i]] for a, b in zip(rows, rows[1:]) for i in range(4)]
        p.shell([*quads, rows[0][::-1], rows[-1]], "Trim", [i for i in range(len(quads)) if i % 4 == 3])
    return p.done()


def dado(p, x0, x1, y):
    p.moulding([(y, 0), (y - .05, 0), (y - .05, .18), (y - .03, .22), (y - .012, .24), (y, .25)], x0, x1, "Trim", hide=(5,))


def wall(name, height, door, wide, tall, arched):
    """The outer wall. A door is a panelled leaf set into a stone frame."""
    p = Piece(name); y0, y1 = DEPTH, DEPTH + WALL
    if not door:
        p.block((-H, H), (y0, y1), (0, height), "Plaster", 0, "-x +x -z +z"); dado(p, -H, H, y0)
        return p.done()
    w = wide / 2; rise = w if arched else 0; deep = .24
    if arched:
        p.arch_wall(H, w, rise, tall, height, y0, y1, "Plaster", "Trim", 24)
        for s in (-1, 1):
            p.block(sorted((s * w, s * H)), (y0, y1), (0, tall), "Plaster", 0, "-z +z " + ("+x" if s > 0 else "-x"))
        band = [(d, y0 - y) for d, y in ((0, -.0), (0, .045), (.10, .045), (.12, .07), (.19, .07), (.20, 0))]
        p.arch_band(band, w, rise, tall, "Trim", 24, (len(band) - 1,))
        steps = 16; arc = [(-w * math.cos(math.pi * i / steps), tall + rise * math.sin(math.pi * i / steps)) for i in range(steps + 1)]
        front = [(x, y0 + deep, z) for x, z in arc]; back = [(x, y1 - .02, z) for x, z in arc]
        p.shell([front, back[::-1], *[[front[i], front[(i + 1) % len(front)], back[(i + 1) % len(front)], back[i]] for i in range(len(front))]], "Wood")
        for i in range(1, 4):                            # bars of the fanlight
            t = math.pi * i / 4; p.tube([(0, y0 + deep - .02, tall + .02), (-w * .97 * math.cos(t), y0 + deep - .02, tall + rise * .97 * math.sin(t))], .022, "Iron", 8)
    else:
        for s in (-1, 1):
            p.block(sorted((s * w, s * H)), (y0, y1), (0, height), "Plaster", 0, "-z +z " + ("+x" if s > 0 else "-x"))
        p.block((-w, w), (y0, y1), (tall, height), "Plaster", 0, "-x +x +z")
        p.moulding([(y0, tall + .20), (y0 - .10, tall + .20), (y0 - .10, tall + .15), (y0 - .06, tall + .10), (y0 - .05, tall + .0), (y0, tall + .0)], -w - .24, w + .24, "Trim", True, (5,))
    p.block((-w, w), (y0, y0 + deep), (-.05, .02), "Trim", 0, "-x +x +y -z")             # the sill: the floor ends at the wall
    p.block((-w, w), (y1 - .06, y1 - .02), (-.08, tall), "Wood", 0, "-x +x -z +z")       # shadow rays stop only at faces that look at the sun; the wall below has no top
    for s in (-1, 1):
        p.block(sorted((s * w, s * (w + .20))), (y0 - .06, y0), (0, tall), "Trim", 0, "+y -z +z")
        dado(p, *sorted((s * (w + .20), s * H)), y0)
        x0, x1 = sorted((s * .008, s * w)); p.block((x0, x1), (y0 + deep, y1 - .06), (0, tall), "Wood", 0, "+y -z +z")
        knob = Vector((s * .085, y0 + deep - .045, tall * .445)); p.tube([knob + Vector((.05 * math.cos(t), 0, .05 * math.sin(t))) for t in (math.tau * k / 20 for k in range(20))], .009, "Iron", 8, True)
        for lo, hi in ((.12, .42), (.47, .90)):          # raised panels of the leaf
            m = .09; a, b = x0 + m, x1 - m; za, zb = tall * lo, tall * hi; f, g = y0 + deep, y0 + deep - .028
            ring = [(a, f, za), (b, f, za), (b, f, zb), (a, f, zb)]; near = [(a + .05, g, za + .05), (b - .05, g, za + .05), (b - .05, g, zb - .05), (a + .05, g, zb - .05)]
            p.shell([near, ring[::-1], *[[ring[i], ring[(i + 1) % 4], near[(i + 1) % 4], near[i]] for i in range(4)]], "Wood", (1,))
    return p


def wall_lower():
    return wall("WallLower", FLOOR, False, 0, 0, False)


def wall_lower_door():
    return wall("WallLowerDoor", FLOOR, True, 1.5, 2.1, True).done()


def wall_upper():
    return wall("WallUpper", TOP, False, 0, 0, False)


def wall_upper_door():
    return wall("WallUpperDoor", TOP, True, 1.2, 2.3, False).done()


def wall_corner(name, height):
    p = Piece(name); a, b = DEPTH, DEPTH + WALL
    plan = [(0, a), (a, a), (a, 0), (b, 0), (b, b), (0, b)]; low = [(x, y, 0) for x, y in plan]; high = [(x, y, height) for x, y in plan]
    quads = [[low[i], low[(i + 1) % 6], high[(i + 1) % 6], high[i]] for i in range(6)]
    p.shell([*quads, low[::-1], high], "Plaster", (2, 5, 6, 7))
    dado(p, 0, a, a); first = len(p.bm.verts); dado(p, 0, a, a); p.bm.verts.ensure_lookup_table()
    for v in p.bm.verts[first:]:                        # the same moulding on the other wall
        v.co = Vector((v.co.y, v.co.x, v.co.z))
    return p.done()


def attic(name, corner):
    """The outer wall between the gallery and the roof. Without it the sun shines on the open backs of the ceilings."""
    p = Piece(name); a, b = DEPTH, DEPTH + WALL
    if not corner:
        p.block((-H, H), (a, b), (0, CROWN), "Plaster", 0, "-x +x -y -z +z")
        return p.done()
    plan = [(0, a), (a, a), (a, 0), (b, 0), (b, b), (0, b)]; low = [(x, y, 0) for x, y in plan]; high = [(x, y, CROWN) for x, y in plan]
    p.shell([*[[low[i], low[(i + 1) % 6], high[(i + 1) % 6], high[i]] for i in range(6)], low[::-1], high], "Plaster", (0, 1, 2, 5, 6, 7))
    return p.done()


def slab(name, plan, z0, z1, mat, hide="-x +x +y -z", nosing=False):
    p = Piece(name); (x, y) = plan; p.block(x, y, (z0, z1), mat, 0, hide)
    if nosing:                                          # the step down to the court
        p.moulding([(y[0], -.17), (y[0], 0), (y[0] - .44, 0), (y[0] - .47, -.02), (y[0] - .47, -.05), (y[0] - .44, -.065), (y[0] - .44, -.17)], *x, "Trim", hide=(0, 6))
    return p.done()


def corner_lower():
    p = Piece("CornerLower")
    p.square_moulding([(.50, COURT - .02), (.50, .20), (.47, .25), (.45, .28), (.45, SPRING - .24), (.47, SPRING - .21), (.52, SPRING - .13), (.52, SPRING - .02), (.50, SPRING)], "Trim")
    p.square_moulding([(.395, SPRING), (.395, FLOOR - .30), (.43, FLOOR - .24), (.52, FLOOR - .11), (.56, FLOOR - .06), (.56, FLOOR + PROUD)], "Trim", caps="top")
    return p.done()


def corner_upper():
    p = Piece("CornerUpper")
    p.square_moulding([(.36, 0), (.36, .10), (.33, .14), (.33, .86), (.35, .89), (.38, .93), (.38, 1.0), (.32, 1.02), (.32, 2.38), (.34, 2.41), (.39, 2.48), (.39, 2.57), (.37, 2.6)], "Trim")
    p.square_moulding([(.295, 2.6), (.295, TOP - .30), (.33, TOP - .24), (.42, TOP - .11), (.46, TOP - .06), (.46, TOP + PROUD)], "Trim", caps="top")
    return p.done()


def corner_top():
    # The outer two sides look into the closed space under the roof.
    p = Piece("CornerTop"); z = CROWN
    p.square_moulding([(.285, 0), (.285, z - .50), (.345, z - .47), (.44, z - .436), (.44, z - .29), (.46, z - .20), (.60, z - .08), (.62, z)], "Trim", caps=False, hide="+x +y")
    return p.done()


def balustrade():
    # The ends stand inside the pedestals and the top lies below theirs: faces in one plane flicker.
    p = Piece("Balustrade"); x = H - .245
    p.block((-x, x), (-.13, .13), (0, .13), "Trim", 0, "-x +x -z")
    rail = [(-.10, .82), (-.13, .85), (-.15, .88), (-.17, .92), (-.17, .955), (-.15, .985), (.15, .985), (.17, .955), (.17, .92), (.15, .88), (.13, .85), (.10, .82)]
    p.moulding(rail, -x, x, "Trim")
    shape = [(.062, 0), (.062, .035), (.044, .05), (.036, .075), (.050, .12), (.072, .19), (.076, .24), (.062, .31), (.040, .40), (.030, .48), (.028, .54), (.044, .56), (.044, .585), (.032, .60), (.040, .63), (.062, .65), (.062, .69)]
    for i in range(11):
        p.turned(shape, "Trim", (-x + (i + .5) * 2 * x / 11, 0, .13), 16, (False, False))
    return p.done(50)


def ceiling(name, x, y, corner=False):
    """Boards on beams. The boards close the storey, so no light comes through."""
    p = Piece(name); p.block(x, y, (TOP - .12, TOP), "Wood", 0, "-x +x -y +y +z")
    count = round((x[1] - x[0]) / .80)
    for i in range(count):
        at = x[0] + (i + .5) * (x[1] - x[0]) / count; p.block((at - .075, at + .075), y, (TOP - .34, TOP - .12), "Wood", 0, "+z" if corner else "-y +y +z")
        for end, s in ((y[0], 1), (y[1], -1)):
            if not corner:
                p.block((at - .06, at + .06), sorted((end, end + s * .32)), (TOP - .50, TOP - .34), "Wood", .02)
    for v in (y[0] + .06, y[1] - .06):
        p.block(x, (v - .06, v + .06), (TOP - .27, TOP - .12), "Wood", 0, "-x +x +z")
    return p.done()


def wall_top():
    p = Piece("WallTop"); t = .25; w, lo, hi, deep = .52, .75, 2.05, .16
    for s in (-1, 1):
        p.block(sorted((s * w, s * H)), (-t, t), (0, CROWN), "Ashlar", 0, "+x -z +z" if s > 0 else "-x -z +z")
    p.block((-w, w), (-t, t), (0, lo), "Ashlar", 0, "-x +x -z"); p.block((-w, w), (-t, t), (hi, CROWN), "Ashlar", 0, "-x +x +z")
    for s in (-1, 1):
        p.block(sorted((s * w, s * (w + .15))), (-t - .05, -t), (lo, hi), "Trim", 0, "+y -z +z")
        x0, x1 = sorted((s * .01, s * w)); f = -t + deep
        for a, b, c, d in ((x0, x0 + .06, lo, hi), (x1 - .06, x1, lo, hi), (x0 + .06, x1 - .06, lo, lo + .08), (x0 + .06, x1 - .06, hi - .08, hi)):
            p.block((a, b), (f, f + .05), (c, d), "Wood", 0, "+y")
        rows = 14
        for i in range(rows):                            # slats of the shutter
            z = lo + .08 + (i + .5) * (hi - lo - .16) / rows
            p.box(((x0 + x1) / 2, f + .03, z), (x1 - x0 - .12, .012, .095), "Wood", 0, Matrix.Rotation(math.radians(-32), 3, "X"))
        p.block(sorted((0, s * w)), (f + .06, t), (lo, hi), "Wood", 0, "-x +x -z +z")
    p.moulding([(-t, hi + .16), (-t - .09, hi + .16), (-t - .09, hi + .12), (-t - .05, hi + .08), (-t - .05, hi), (-t, hi)], -w - .19, w + .19, "Trim", True, (5,))
    p.moulding([(-t, lo), (-t - .11, lo), (-t - .11, lo - .06), (-t - .07, lo - .10), (-t, lo - .10)], -w - .22, w + .22, "Trim", True, (4,))
    z = CROWN; p.moulding([(-t, z - .52), (-t - .05, z - .52), (-t - .05, z - .46), (-t - .07, z - .44), (-t - .07, z - .32), (-t - .20, z - .30), (-t - .20, z - .20), (-t - .26, z - .16), (-t - .33, z - .08), (-t - .35, z - .06), (-t - .35, z), (-t, z)], -H, H, "Trim", hide=(11,))
    for i in range(16):
        x = -H + (i + .5) * BAY / 16; p.block((x - .055, x + .055), (-t - .17, -t - .07), (z - .43, z - .31), "Trim", 0, "+y +z")
    return p.done()


PITCH = math.radians(17)


def tiles(p, along, slope, sides=7):
    """Rows of round clay tiles that climb away from the eaves at y = -.68. along lists the rows, slope their lengths."""
    for x, long in zip(along, slope):
        steps = max(1, math.ceil(long / .84))
        for k in range(steps):
            a, b = k * .84, min(long, k * .84 + .89); quads = []
            for u, r in ((a, .098), (b, .080)):
                y, z = -.68 + u * math.cos(PITCH), .05 + u * math.sin(PITCH) + (.018 if u == a else 0)
                quads.append([[(x + (r - d) * math.cos(t), y, z + (r - d) * math.sin(t)) for t in (math.pi * i / sides for i in range(sides + 1))] for d in (0, .018)])
            (fo, fi), (bo, bi) = quads; faces, along = [], []; low = x * 1.7 + k * .61; arc = lambda i: x + math.pi * .09 * i / sides
            for i in range(sides):
                along += [[(arc(i), low), (arc(i + 1), low), (arc(i + 1), low + b - a), (arc(i), low + b - a)], None, None, None]
                faces += [[fo[i], fo[i + 1], bo[i + 1], bo[i]], [fi[i + 1], fi[i], bi[i], bi[i + 1]], [fo[i + 1], fo[i], fi[i], fi[i + 1]], [bo[i], bo[i + 1], bi[i + 1], bi[i]]]
            faces += [[fo[0], bo[0], bi[0], fi[0]], [fo[-1], fi[-1], bi[-1], bo[-1]]]; p.shell(faces, "RoofTile", (), along)


def roof():
    p = Piece("Roof"); far = DEPTH + WALL; long = (far + .68) / math.cos(PITCH); up = (far + .62) * math.tan(PITCH)
    p.shell([[(-H, -.62, 0), (H, -.62, 0), (H, -.62, .05), (-H, -.62, .05)], [(-H, -.62, .05), (H, -.62, .05), (H, far, .05 + up), (-H, far, .05 + up)],
             [(-H, far, 0), (-H, far, .05 + up), (H, far, .05 + up), (H, far, 0)], [(-H, -.62, 0), (-H, far, 0), (H, far, 0), (H, -.62, 0)],
             [(-H, -.62, 0), (-H, -.62, .05), (-H, far, .05 + up), (-H, far, 0)], [(H, -.62, 0), (H, far, 0), (H, far, .05 + up), (H, -.62, .05)]], "RoofTile")
    n = 14; tiles(p, [-H + (i + .5) * BAY / n for i in range(n)], [long] * n); return p.done(50)


def roof_corner():
    """The hip over a corner: two slopes that meet on the diagonal."""
    p = Piece("RoofCorner"); far = DEPTH + WALL + .02; rise = math.tan(PITCH); e = -.62; up = .04 + (far - e) * rise   # a little thinner than the roofs that it runs under
    a, b, c, d = (e, e), (far, e), (far, far), (e, far)
    # The underside lies in the tops of the walls. One centimetre above them let a line of sun into the gallery.
    low = {k: (*k, -.02) for k in (a, b, c, d)}; top = {a: (*a, .04), b: (*b, .04), c: (*c, up), d: (*d, .04)}
    p.shell([[top[a], top[b], top[c]], [top[a], top[c], top[d]], [low[a], low[d], low[c], low[b]], *[[low[u], low[v], top[v], top[u]] for u, v in ((a, b), (b, c), (c, d), (d, a))]], "RoofTile")
    p.tube([(e - .05, e - .05, .12), (far, far, up + .07)], .09, "RoofTile", 12)
    return p.done(50)


def court_floor():
    p = Piece("CourtFloor"); p.block((-H, H), (-H, H), (-.12, 0), "Paver", 0, "-x +x -y +y -z"); return p.done()


# ---------------------------------------------------------------- things that stand and hang

def sheet(p, mat, place, nu=64, nv=28, thick=.014):
    """Cloth: place(u, v) is a point for u, v in 0..1; the back lies thick behind it."""
    front = [[Vector(place(i / nu, j / nv)) for i in range(nu + 1)] for j in range(nv + 1)]; back = []
    for j in range(nv + 1):
        row = []
        for i in range(nu + 1):
            du = front[j][min(nu, i + 1)] - front[j][max(0, i - 1)]; dv = front[min(nv, j + 1)][i] - front[max(0, j - 1)][i]
            row.append(front[j][i] - du.cross(dv).normalized() * thick)
        back.append(row)
    # The cloth is unwrapped as one band: the front, one side, the back and the other side. Lightmap charts are found from this
    # mapping, so the back must not lie on the front: the two then share their texels.
    lengths = [0.0]
    for i in range(nu):
        lengths.append(lengths[-1] + (front[nv // 3][i + 1] - front[nv // 3][i]).length)
    wide = lengths[-1]; down = [2.7 * j / nv for j in range(nv + 1)]
    ahead = lambda i, j: (lengths[i], down[j])                          # noqa: E731
    behind = lambda i, j: (2 * wide + thick - lengths[i], down[j])      # noqa: E731
    quads, along = [], []

    def add(*corners):
        quads.append([c[0] for c in corners]); along.append([c[1] for c in corners])

    for j in range(nv):
        for i in range(nu):
            add(*((front[b][a], ahead(a, b)) for a, b in ((i, j), (i + 1, j), (i + 1, j + 1), (i, j + 1))))
            add(*((back[b][a], behind(a, b)) for a, b in ((i, j), (i, j + 1), (i + 1, j + 1), (i + 1, j))))
        end = 2 * (wide + thick)
        add((front[j][0], (end, down[j])), (front[j + 1][0], (end, down[j + 1])), (back[j + 1][0], behind(0, j + 1)), (back[j][0], behind(0, j)))
        add((front[j][nu], ahead(nu, j)), (back[j][nu], behind(nu, j)), (back[j + 1][nu], behind(nu, j + 1)), (front[j + 1][nu], ahead(nu, j + 1)))
    for i in range(nu):
        for j, out in ((0, -thick), (nv, 2.7 + thick)):
            rim = [(front[j][i], ahead(i, j)), (back[j][i], (lengths[i], out)), (back[j][i + 1], (lengths[i + 1], out)), (front[j][i + 1], ahead(i + 1, j))]
            add(*(rim if j == 0 else rim[::-1]))
    p.shell(quads, mat, along=along)


ROD = 2.86


def hang(p):
    p.tube([(-R + .02, 0, ROD), (R - .02, 0, ROD)], .020, "Iron", 12)
    for i in range(12):
        x = -1.06 + i * 2.12 / 11
        p.tube([(x, .030 * math.cos(t), ROD - .012 + .034 * math.sin(t)) for t in (math.tau * k / 14 for k in range(14))], .005, "Iron", 6, True)


def folds(u, v, seed):
    rng = random.Random(seed); waves = [(rng.uniform(10, 12), rng.uniform(0, 6), 1.0), (rng.uniform(16, 21), rng.uniform(0, 6), .35), (rng.uniform(4, 6), rng.uniform(0, 6), .5)]
    # Pleats at the rod, wider and softer folds further down.
    pleat = math.sin(u * 11.5 * math.tau) * .030 * (1 - v) ** 2
    return pleat + sum(math.sin(u * f * math.tau * .55 + a + v * .5 * math.sin(a)) * k for f, a, k in waves) * (.022 + .040 * v)


def curtain():
    p = Piece("Curtain"); hang(p)
    sheet(p, "FabricRed", lambda u, v: (-1.08 + 2.16 * u + .012 * math.sin(v * 5 + u * 9), folds(u, v, 5), ROD - .035 - (2.66 + .03 * math.sin(u * 9)) * v))
    return p.done(80)


def curtain_tied():
    """Drawn to one side and held by a cord at breast height."""
    p = Piece("CurtainTied"); hang(p); waist = .56

    def place(u, v):
        near = math.exp(-((v - waist) / .17) ** 2); loose = v > waist
        full = 2.16 * (1 - .62 * min(1, v / waist) ** 1.6) if not loose else 2.16 * (.38 + .16 * ((v - waist) / (1 - waist)) ** .7)
        full *= 1 - .52 * near; middle = -1.08 + 2.16 / 2 * (1 - min(1, v / waist)) ** .8 * .98 + .30 * min(1, v / waist)
        middle = max(-1.08 + full / 2, middle * (1 - min(1, v / waist)) + (-1.08 + .44) * min(1, v / waist))
        sag = .16 * math.sin(math.pi * min(1, v / waist)) * u * (1 - u) * 2
        return middle + full * (u - .5), folds(u, v, 11) * (1.7 - .9 * near), ROD - .035 - 2.60 * v - sag

    sheet(p, "FabricRed", place, 64, 40)
    z = ROD - .035 - 2.60 * waist; pts = [place(i / 60, waist) for i in range(61)]; x0, x1 = min(q[0] for q in pts), max(q[0] for q in pts); cy = sum(q[1] for q in pts) / 61
    p.tube([((x0 + x1) / 2 + (x1 - x0) * .54 * math.cos(t), cy + .115 * math.sin(t), z + .03 * math.cos(t)) for t in (math.tau * i / 28 for i in range(28))], .020, "FabricRed", 8, True)
    return p.done(80)


def planter():
    p = Piece("Planter"); rng = random.Random(3)
    outer = [(.235, 0), (.25, .01), (.262, .04), (.255, .07), (.285, .20), (.335, .36), (.360, .46), (.352, .49), (.395, .51), (.402, .545), (.395, .575), (.345, .578)]
    p.turned([*outer, (.335, .50), (.02, .495)], "Pot", sides=40)
    for i in range(34):                                  # an agave: stiff blades, the young ones upright
        t = i / 33; a = i * 2.39996; long = .34 + .52 * t; lift = math.radians(82 - 62 * t); w0 = .050 + .045 * t; rows = []; n = 9
        for k in range(n + 1):
            s = k / n; bend = lift - math.radians(34) * s * s * t + math.radians(20) * s * s * (1 - t); r = .03 + long * s * math.cos((lift + bend) / 2); z = .50 + long * s * math.sin((lift + bend) / 2)
            w = w0 * (1 - s ** 2.2) * (.55 + 1.25 * s * (1 - s) + .45 * (1 - s)) + .0015; row = []
            for u, d in ((-1, .30), (-.5, .06), (0, 0), (.5, .06), (1, .30), (.5, -.16), (0, -.24), (-.5, -.16)):
                h = d * w; x, y = r - h * math.sin(bend), u * w
                row.append((x * math.cos(a) - y * math.sin(a), x * math.sin(a) + y * math.cos(a), z + h * math.cos(bend)))
            rows.append(row)
        quads = [[p0[j], p0[(j + 1) % 8], p1[(j + 1) % 8], p1[j]] for p0, p1 in zip(rows, rows[1:]) for j in range(8)]
        p.shell([*quads, rows[0][::-1], rows[-1]], "Leaf", (len(quads),))
    return p.done(50)


def well():
    """An eight sided well head on two steps."""
    p = Piece("Well"); eight = lambda r, z, turn=math.pi / 8: [(r / math.cos(math.pi / 8) * math.cos(turn + math.tau * i / 8), r / math.cos(math.pi / 8) * math.sin(turn + math.tau * i / 8), z) for i in range(8)]

    def stack(profile, mat, closed=False):
        rows = [eight(r, z) for r, z in profile]; pairs = list(zip(rows, rows[1:])) + ([(rows[-1], rows[0])] if closed else [])
        quads = [[a[i], a[(i + 1) % 8], b[(i + 1) % 8], b[i]] for a, b in pairs for i in range(8)]
        p.shell([*quads, *([] if closed else [rows[0][::-1], rows[-1]])], mat, () if closed else (len(quads),))

    stack([(1.30, 0), (1.30, .13), (1.27, .16)], "Trim"); stack([(1.0, .16), (1.0, .29), (.97, .32)], "Trim")
    stack([(.72, .32), (.72, .42), (.68, .47), (.62, .51), (.62, 1.02), (.66, 1.06), (.72, 1.12), (.74, 1.17), (.74, 1.24), (.71, 1.27), (.50, 1.27), (.48, 1.25), (.48, .40)], "Trim", True)
    p.turned([(.55, .60), (.55, .605)], "Iron", sides=8, caps=(True, True))
    for i in range(8):                                   # a raised field and a rosette on every side
        a = math.tau * (i + .5) / 8 + math.pi / 8; m = Matrix.Rotation(a, 3, "Z"); side = Matrix.Rotation(math.pi / 2, 3, "Z")
        for du, dz, w, h in ((0, .195, .40, .024), (0, -.195, .40, .024), (.188, 0, .024, .37), (-.188, 0, .024, .37)):
            p.box(m @ Vector((.628, du, .765 + dz)), (.030, w, h), "Trim", .008, m)
        for k in range(8):
            t = math.tau * k / 8; q = m @ Vector((.625, .075 * math.cos(t), .765 + .075 * math.sin(t)))
            p.box(q, (.030, .085, .040), "Trim", .012, m @ Matrix.Rotation(t, 3, "X"))
        p.box(m @ Vector((.632, 0, .765)), (.045, .05, .05), "Trim", .012, m @ Matrix.Rotation(math.pi / 4, 3, "X"))
    for s in (-1, 1):                                    # the iron yoke with its wheel
        p.tube([(0, s * .61, 1.26), (0, s * .61, 2.15), (0, s * .52, 2.36), (0, s * .30, 2.50), (0, 0, 2.55)], .026, "Iron", 12)
    p.tube([(0, 0, 2.55), (0, 0, 2.38)], .014, "Iron", 8)
    p.tube([(0, .145 * math.cos(t), 2.24 + .145 * math.sin(t)) for t in (math.tau * k / 28 for k in range(28))], .020, "Iron", 10, True)
    for k in range(3):
        t = math.pi * k / 3; d = Vector((0, math.cos(t), math.sin(t))) * .14; p.tube([Vector((0, 0, 2.24)) - d, Vector((0, 0, 2.24)) + d], .009, "Iron", 8)
    return p.done(50)


def lantern():
    """Hangs from its origin."""
    p = Piece("Lantern"); r = .105
    p.tube([(0, 0, .92), (0, 0, .02)], .008, "Iron", 8)
    six = [(math.cos(math.tau * i / 6), math.sin(math.tau * i / 6)) for i in range(6)]
    p.turned([(r + .03, -.10), (r + .035, -.085), (.075, -.02), (.028, .015), (.022, .04), (.006, .05)], "Iron", sides=6)
    p.turned([(.02, -.50), (.055, -.475), (r - .01, -.455), (r + .012, -.44), (r + .012, -.42)], "Iron", sides=6)
    for x, y in six:
        p.tube([(x * r, y * r, -.43), (x * r * 1.06, y * r * 1.06, -.09)], .008, "Iron", 6)
    p.turned([(.026, -.42), (.028, -.415), (.028, -.30), (.024, -.295)], "White", sides=16); p.turned([(.004, -.295), (.013, -.275), (.015, -.258), (.009, -.232), (.001, -.21)], "Flame", sides=12)
    return p.done(50)


def ball():
    p = Piece("Ball"); n = 24; p.turned([(BALL * math.cos(t) + 1e-4, BALL * math.sin(t)) for t in (-math.pi / 2 + math.pi * i / n for i in range(n + 1))], "White", sides=48); return p.done(80)


def pieces():
    """Every piece, one at a time."""
    inner = (THICK, DEPTH)
    yield from (f() for f in (column_lower, corner_lower, arch_lower, vault_lower, vault_corner, rib_lower, wall_lower, wall_lower_door, column_upper, corner_upper, arch_upper,
                              balustrade, wall_upper, wall_upper_door, wall_top, corner_top, roof, roof_corner, court_floor, curtain, curtain_tied, planter, well, lantern, ball))
    yield slab("FloorLower", ((-H, H), (0, DEPTH)), -.17, 0, "Paver", "-x +x +y -y -z", True); yield slab("FloorLowerCorner", ((0, DEPTH), (0, DEPTH)), -.17, 0, "Paver", "-x +x +y -y -z")
    # The vaults hide the underside of the gallery.
    yield slab("FloorUpper", ((-H, H), (-THICK, DEPTH)), -.30, 0, "Paver", "-x +x +y -y -z"); yield slab("FloorUpperCorner", ((0, DEPTH), (0, DEPTH)), -.30, 0, "Paver", "-x +x +y -y -z")
    yield wall_corner("WallLowerCorner", FLOOR); yield wall_corner("WallUpperCorner", TOP)
    yield attic("WallAttic", False); yield attic("WallAtticCorner", True)
    yield ceiling("CeilingUpper", (-H, H), (.25, DEPTH)); yield ceiling("CeilingUpperCorner", (0, DEPTH), (0, DEPTH), True)
