"""Large squadron emblems painted on the carrier (make_emblem.py): sheets that follow the hull 4 cm above it.

Rays from the viewer's side find the hull, so a sheet bends with the plates and leaves out what stands in front of them.
"""
import carrier_lib as lib
from mathutils import Vector

LIFT, CELLS = .04, 28
# middle, size (metres), viewing direction, up; the ray starts half a size plus reach before the middle
PLACES = [
    ((-70.5, s * 34, 14.5), 11.0, (0, -s, 0), (0, 0, 1), 20) for s in (1, -1)] + [        # tail fins, outside
    ((-66.0, s * 22, 7.8), 8.5, (0, s, 0), (0, 0, 1), 2) for s in (1, -1)] + [            # tail fins, inside
    ((-43.0, s * 46, -6.9), 5.6, (0, -s, 0), (0, 0, 1), 8) for s in (1, -1)] + [          # armour of the lift nacelles
    ((40.5, 0, 0), 13.0, (0, 0, -1), (1, 0, 0), 2)]                                       # deck between the launch rails


def tree():
    import bmesh
    import bpy
    from mathutils.bvhtree import BVHTree
    bm = bmesh.new()
    for ob in bpy.data.collections["SkyCarrier"].objects:
        if ob.type == "MESH" and ob.name != "HullEmblems":
            first = len(bm.verts); bm.from_mesh(ob.data); bm.verts.ensure_lookup_table()
            for v in bm.verts[first:]:
                v.co = ob.matrix_world @ v.co
    return BVHTree.FromBMesh(bm)


def steps():
    hull, p, corners = tree(), lib.Part("HullEmblems"), []
    for middle, size, along, up, reach in PLACES:
        middle, along, up = Vector(middle), Vector(along), Vector(up); right = along.cross(up)
        hits = {}
        for i in range(CELLS + 1):
            for j in range(CELLS + 1):
                at = middle + right * (i / CELLS - .5) * size + up * (j / CELLS - .5) * size
                hits[i, j] = hull.ray_cast(at - along * (size / 2 + reach), along, size + 2 * reach)[0]
        made = 0
        for i in range(CELLS):
            for j in range(CELLS):
                cell = [(i, j), (i + 1, j), (i + 1, j + 1), (i, j + 1)]; q = [hits[k] for k in cell]
                if None in q:
                    continue
                depth = [v.dot(along) for v in q]
                if max(depth) - min(depth) > size / CELLS * 1.2:         # an edge: something stands in front of the plate
                    continue
                p.poly([v - along * LIFT for v in q], "HullEmblem"); corners += [(a / CELLS, b / CELLS) for a, b in cell]; made += 1
        print("emblem", tuple(round(v, 1) for v in middle), made, "of", CELLS ** 2, "cells")
    ob = p.build()
    for loop, uv in zip(ob.data.uv_layers[0].data, corners):
        loop.uv = uv
    yield
