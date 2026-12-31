"""Blender side of valley_trees.py: thins out the bark meshes.  blender -b -P valley_decimate.py -- <folder>
Reads <folder>/*.in.npz (position, uv, index, target) and writes <folder>/*.out.npz (position, normal, uv, one row per corner)."""
import pathlib
import sys

import bpy
import numpy as np

for path in sorted(pathlib.Path(sys.argv[sys.argv.index("--") + 1]).glob("*.in.npz")):
    data = np.load(path)
    position, uv, index, target = data["position"], data["uv"], data["index"], int(data["target"])
    # The source splits vertices along UV seams: the shape has to be closed for the decimation, the UVs stay with the corners.
    _, first, weld = np.unique(np.round(position * 2e4).astype(np.int64), axis=0, return_index=True, return_inverse=True)
    corners = weld.ravel()[index]
    keep = (corners[:, 0] != corners[:, 1]) & (corners[:, 1] != corners[:, 2]) & (corners[:, 0] != corners[:, 2])
    corners, index = corners[keep], index[keep]
    mesh = bpy.data.meshes.new("bark")
    mesh.from_pydata(position[first].tolist(), [], corners.tolist())
    layer = mesh.uv_layers.new(name="uv")
    layer.data.foreach_set("uv", uv[index].astype(np.float32).ravel())
    item = bpy.data.objects.new("bark", mesh)
    bpy.context.collection.objects.link(item)
    thin = item.modifiers.new("thin", "DECIMATE")
    thin.ratio = min(1., target / len(corners))
    thin.use_collapse_triangulate = True
    done = item.evaluated_get(bpy.context.evaluated_depsgraph_get()).to_mesh()
    done.calc_loop_triangles()
    loops = np.empty(len(done.loop_triangles) * 3, np.int64); done.loop_triangles.foreach_get("loops", loops)
    vertex = np.empty(len(done.loops), np.int64); done.loops.foreach_get("vertex_index", vertex)
    co = np.empty(len(done.vertices) * 3); done.vertices.foreach_get("co", co)
    normal = np.empty(len(done.vertices) * 3); done.vertices.foreach_get("normal", normal)
    st = np.empty(len(done.loops) * 2); done.uv_layers[0].data.foreach_get("uv", st)
    np.savez(str(path).replace(".in.npz", ".out.npz"), position=co.reshape(-1, 3)[vertex[loops]],
             normal=normal.reshape(-1, 3)[vertex[loops]], uv=st.reshape(-1, 2)[loops])
    print(path.name, len(corners), "->", len(loops) // 3, flush=True)
    bpy.data.objects.remove(item); bpy.data.meshes.remove(mesh)
