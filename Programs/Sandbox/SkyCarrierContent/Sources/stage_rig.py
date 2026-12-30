"""Moving parts of the aircraft: joints, two-piece rams, and lifting surfaces with a hinged rear part.

A rig is a list of joints in the coordinates of the aircraft, all at zero in the pose the parts are modelled in. The scene
builds the same tree of components from the table make_carrier_layout.py writes, so the names, pivots and axes live here only.
"""
import math

import carrier_lib as lib
from mathutils import Matrix, Vector


class Joint:
    """name: mesh suffix. parent: name of another joint or None for the airframe. channel: what drives it.
    turn: degrees about axis at channel 1. slide: metres it moves at channel 1."""

    def __init__(self, name, parent, pivot, axis, channel, turn=0.0, slide=(0, 0, 0)):
        self.name, self.parent, self.pivot, self.axis, self.channel, self.turn, self.slide = name, parent, Vector(pivot), Vector(axis).normalized(), channel, turn, Vector(slide)


class Ram:
    """A sleeve fixed to the airframe at a and a rod fixed to a joint at b; each points at the other."""

    def __init__(self, name, a, joint, b, sleeve, rod):
        self.name, self.a, self.joint, self.b, self.sleeve, self.rod = name, Vector(a), joint, Vector(b), sleeve, rod


def mirrored(axis):
    """The axis that turns a mirrored part the same way."""
    return Vector((-axis[0], axis[1], -axis[2]))


def pose(joints, values):
    """Matrix of every joint (aircraft space, applied to vertices modelled in aircraft coordinates)."""
    out = {None: Matrix.Identity(4)}
    for j in joints:
        v = values.get(j.channel, 0.0)
        move = Matrix.Translation(j.pivot + j.slide * v) @ Matrix.Rotation(math.radians(j.turn * v), 4, j.axis) @ Matrix.Translation(-j.pivot)
        out[j.name] = out[j.parent] @ move
    return out


def aim(at, to):
    """Places a part modelled along +x from the origin at a point, looking at another."""
    d = (to - at).normalized(); side = Vector((0, 1, 0)); up = d.cross(side).normalized(); side = up.cross(d)
    m = Matrix((d, side, up)).transposed().to_4x4(); m.translation = at
    return m


class Foil:
    """A lifting surface whose rear part between two span stations can turn.
    rib(y): leading edge x, trailing edge x, height, thickness. height(u): top and bottom in half thicknesses. us: chord samples."""

    def __init__(self, rib, height, us, place=None):
        self.rib, self.height, self.us, self.place = rib, height, us, place or Matrix.Identity(4)

    def ring(self, y, u0=0.0, u1=1.0, thin=1.0, nose=False):
        le, te, z, h = self.rib(y)
        q = [u0 + (u1 - u0) * u for u in self.us]
        at = lambda u, k: Vector((le + (te - le) * u, y, z + self.height(u)[k] * h / 2 * thin))
        top, low = [at(u, 0) for u in q], [at(u, 1) for u in q[::-1]]
        if not nose:
            return top + (low[:-1] if u0 == 0 else low)
        a, b = low[-1], top[0]; r = (b - a).length / 2; bulge = []
        for t in (math.pi * k / 6 for k in range(1, 6)):
            bulge.append((a + b) / 2 + (a - b) / 2 * math.cos(t) + Vector((r * .55 * math.sin(t), 0, 0)))
        return top + low + bulge

    def cut(self, y, flap):
        """Chord fraction of the hinge at y. flap: y0, y1, chord of the moving part at both ends in metres."""
        y0, y1, c0, c1 = flap; (_, a, _, _), (_, b, _, _) = self.rib(y0), self.rib(y1)
        w = (y - y0) / (y1 - y0); x = a + c0 + (b + c1 - a - c0) * w; le, te, _, _ = self.rib(y)
        return (le - x) / (le - te)

    def fixed(self, p, y0, y1, step, flaps, mat, tip):
        marks, gap = [y0, y1], .002
        for f in flaps:
            marks += [f[0] - gap, f[0], f[1], f[1] + gap]
        marks = sorted(m for m in marks if y0 - 1e-6 <= m <= y1 + 1e-6); ys = []
        for a, b in zip(marks, marks[1:]):
            ys += lib.spaced(a, b, step)[:-1] if b - a > gap * 1.5 else [a]
        rings = []
        for y in ys + [y1]:
            flap = next((f for f in flaps if f[0] - 1e-9 <= y <= f[1] + 1e-9), None)
            rings.append([self.place @ v for v in self.ring(y, 0, self.cut(y, flap) if flap else 1)])
        p.loft(rings, lambda c, n, i: mat if i >= 0 else tip)

    def moving(self, p, flap, step, mat, edge, gap=.014):
        y0, y1 = flap[0] + .012, flap[1] - .012; rings = []
        for y in lib.spaced(y0, y1, step):
            le, te, _, _ = self.rib(y)
            rings.append([self.place @ v for v in self.ring(y, self.cut(y, flap) + gap / (le - te), 1, .97, True)])
        n = 2 * len(self.us)
        p.loft(rings, lambda c, nn, i: mat if 0 <= i < n - 1 else edge)

    def hinge(self, flap):
        ends = []
        for y in flap[:2]:
            le, te, z, h = self.rib(y); u = self.cut(y, flap); a, b = self.height(u)
            ends.append(self.place @ Vector((le + (te - le) * u, y, z + (a + b) * h / 4)))
        return (ends[0] + ends[1]) / 2, (ends[1] - ends[0]).normalized()


def flip(p):
    """Mirrors a part to the other side."""
    import bmesh
    for v in p.bm.verts:
        v.co.y = -v.co.y
    bmesh.ops.reverse_faces(p.bm, faces=p.bm.faces[:])
    return p


def sides(make):
    """Port and starboard version of a part."""
    return [("L", make()), ("R", flip(make()))]


def rebase(ob, pivot):
    """Moves the origin of a finished part to its pivot."""
    for v in ob.data.vertices:
        v.co -= pivot
    ob.data.update(); ob.location = pivot


def join(name, parts):
    """One object from copies of parts: (object, matrix)."""
    import bpy
    copies = []
    for source, place in parts:
        c = bpy.data.objects.new(name, source.data.copy()); source.users_collection[0].objects.link(c)
        if place:
            c.data.transform(place)
        copies.append(c)
    with bpy.context.temp_override(active_object=copies[0], object=copies[0], selected_objects=copies, selected_editable_objects=copies):
        bpy.ops.object.join()
    copies[0].name = copies[0].data.name = name
    colours = copies[0].data.color_attributes            # the boolean leaves a colour per corner; weather() fills one per vertex
    if colours["Grime"].domain != "POINT":
        colours.remove(colours["Grime"]); colours.active_color = colours.new("Grime", "FLOAT_COLOR", "POINT"); colours.render_color_index = 0
    return copies[0]


def place(joints, rams, values):
    """(part name, matrix for vertices in aircraft coordinates) of every moving part in a pose; rams are modelled at the origin."""
    at = pose(joints, values); out = [(j.name, at[j.name]) for j in joints]
    for r in rams:
        b = at[r.joint] @ r.b; out.append((r.sleeve, aim(r.a, b)))
        if r.rod:
            out.append((r.rod, aim(b, r.a)))
    return out
