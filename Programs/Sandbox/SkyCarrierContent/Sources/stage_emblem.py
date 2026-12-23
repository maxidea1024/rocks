"""Where scenes project the large squadron emblems onto the carrier: decals, so the paint lies on the plates themselves.

PLACES feeds make_carrier_layout.py. After a change of the hull run this file with Blender: it finds the plate behind
every wish and prints the table again, with boxes that end before the plate on the other side.
    blender --background --factory-startup --python stage_emblem.py
"""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
sys.dont_write_bytecode = True

# middle, size (metres), viewing direction, up; the search starts half a size plus reach before the middle
WISHES = [
    ((-70.5, s * 34, 14.5), 11.0, (0, -s, 0), (0, 0, 1), 20) for s in (1, -1)] + [        # tail fins, outside
    ((-66.0, s * 22, 7.8), 8.5, (0, s, 0), (0, 0, 1), 2) for s in (1, -1)] + [            # tail fins, inside
    ((-43.0, s * 46, -6.9), 5.6, (0, -s, 0), (0, 0, 1), 8) for s in (1, -1)] + [          # armour of the lift nacelles
    ((40.5, 0, 0), 10.8, (0, 0, -1), (1, 0, 0), 2)]                                       # deck between the launch rails
# middle on the plate, size, half depth of the box, projection direction, up
PLACES = [
    ((-70.500, 26.614, 14.500), 11.0, 0.30, (-0.002, -0.982, 0.189), (0.000, 0.189, 0.982)),
    ((-70.500, -26.614, 14.500), 11.0, 0.30, (-0.002, 0.982, 0.189), (0.000, -0.189, 0.982)),
    ((-66.000, 23.331, 7.800), 8.5, 0.30, (-0.002, 0.970, -0.244), (0.000, 0.244, 0.970)),
    ((-66.000, -23.331, 7.800), 8.5, 0.30, (-0.002, -0.970, -0.244), (0.000, -0.244, 0.970)),
    ((-43.000, 48.621, -6.900), 5.6, 0.30, (0.000, -0.987, -0.159), (0.000, -0.159, 0.987)),
    ((-43.000, -48.621, -6.900), 5.6, 0.30, (0.000, 0.987, -0.159), (0.000, 0.159, 0.987)),
    ((40.500, 0.000, 0.000), 10.8, 0.30, (0.000, 0.000, -1.000), (1.000, 0.000, 0.000)),
]
CELLS = 40
# Half depth of a box (metres): it covers raised and sunken panels and ends well before the plate on the other side.
DEPTH = .30


def hull():
    import bmesh
    import bpy
    from mathutils.bvhtree import BVHTree
    bm = bmesh.new()
    for ob in bpy.data.collections["SkyCarrier"].objects:
        if ob.type == "MESH":
            first = len(bm.verts); bm.from_mesh(ob.data); bm.verts.ensure_lookup_table()
            for v in bm.verts[first:]:
                v.co = ob.matrix_world @ v.co
    return BVHTree.FromBMesh(bm)


def measure(tree):
    """Fits a plane to the plate that most of the emblem falls on, so the picture is not stretched on a slanted one."""
    import numpy as np
    from mathutils import Vector
    for middle, size, along, up, reach in WISHES:
        middle, along, up = Vector(middle), Vector(along), Vector(up); right = along.cross(up)
        rows = []
        for i in range(CELLS + 1):
            for j in range(CELLS + 1):
                a, b = (i / CELLS - .5) * size, (j / CELLS - .5) * size
                hit = tree.ray_cast(middle + right * a + up * b - along * (size / 2 + reach), along, size + 2 * reach)[0]
                if hit is not None:
                    rows.append((a, b, 1, (hit - middle).dot(along)))
        rows = np.array(rows); keep = abs(rows[:, 3] - np.median(rows[:, 3])) < size * .3
        for _ in range(20):
            plane = np.linalg.lstsq(rows[keep, :3], rows[keep, 3], rcond=None)[0]
            off = rows[:, 3] - rows[:, :3] @ plane
            keep = abs(off - np.median(off[keep])) < max(.12, 2 * np.median(abs(off[keep] - np.median(off[keep]))))
        low, high = off[keep].min(), off[keep].max()
        # depth = plane(a, b): the direction into the plate, and up turned with it
        into = (along - right * float(plane[0]) - up * float(plane[1])).normalized()
        turned = (up - into * up.dot(into)).normalized()
        at = middle + along * float(plane[2] + (low + high) / 2)
        behind = tree.ray_cast(at + into * (high - low + .02), into)[0]
        thick = (behind - at).dot(into) if behind else 9.9
        def row(v): return "(" + ", ".join(f"{c:.3f}" for c in v) + ")"
        if (high - low) / 2 > DEPTH or thick < 2 * DEPTH:
            raise RuntimeError(f"emblem at {tuple(middle)}: a box {2 * DEPTH} deep does not fit this plate")
        print(f"    ({row(at)}, {size}, {DEPTH:.2f}, {row(into)}, {row(turned)}),", f"# {keep.mean():.0%} on the plate, next face {thick:.2f}", flush=True)


if __name__ == "__main__":
    import bpy
    bpy.ops.wm.read_factory_settings(use_empty=True)
    import stage_airframe
    import stage_detail
    for stage in (stage_airframe, stage_detail):
        for _ in stage.steps():
            pass
    measure(hull())
