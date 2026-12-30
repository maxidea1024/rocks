"""Path traced picture of the room: the reference that the global illumination of the engine is compared with.

Usage: blender -b --factory-startup -P preview_room.py -- <camera,camera...> <width> <samples> <out>     (writes <out>_<camera>.png)
"""
import math
import pathlib
import sys

import bpy
from mathutils import Vector

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import stage_room as room  # noqa: E402

cameras, width, samples, out = sys.argv[sys.argv.index("--") + 1:]
bpy.ops.wm.read_factory_settings(use_empty=True); scene = bpy.context.scene
for _ in room.steps():
    pass
faces = {}
for name, at, yaw in room.layout():
    ob = bpy.data.objects.new(name, bpy.data.objects[name].data); ob.location = at; ob.rotation_euler.z = math.radians(yaw)
    mod = ob.modifiers.new("Weighted", "WEIGHTED_NORMAL"); mod.keep_sharp = True; mod.weight = 60; scene.collection.objects.link(ob)
bpy.data.collections["Room"].hide_render = True
print("triangles in the scene", sum(sum(len(p.vertices) - 2 for p in bpy.data.objects[n].data.polygons) for n, _, _ in room.layout()))
cam = bpy.data.objects.new("Camera", bpy.data.cameras.new("Camera")); scene.collection.objects.link(cam); scene.camera = cam; cam.data.clip_start = .02
scene.world = bpy.data.worlds.new("World"); scene.world.use_nodes = True; next(n for n in scene.world.node_tree.nodes if n.type == "BACKGROUND").inputs[0].default_value = (0, 0, 0, 1)
r = scene.render; r.engine = "CYCLES"; r.resolution_x, r.resolution_y = int(width), int(width) * 9 // 16; r.image_settings.file_format = "PNG"
scene.cycles.samples = int(samples); scene.cycles.use_denoising = True; scene.cycles.max_bounces = 10; scene.cycles.diffuse_bounces = 6; r.threads_mode = "FIXED"; r.threads = 6
prefs = bpy.context.preferences.addons["cycles"].preferences
for kind in ("OPTIX", "CUDA"):
    try:
        prefs.compute_device_type = kind; prefs.get_devices()
        found = [d for d in prefs.devices if d.type == kind]
        if found:
            for d in prefs.devices:
                d.use = d.type == kind
            scene.cycles.device = "GPU"; print("renders on", kind, found[0].name); break
    except TypeError:
        pass
scene.view_settings.view_transform = "AgX"; scene.view_settings.look = "AgX - Medium High Contrast"; scene.view_settings.exposure = -.75
for camera in cameras.split(","):
    eye, target, fov = room.CAMERAS[camera]
    cam.location = eye; cam.rotation_euler = (Vector(target) - Vector(eye)).to_track_quat("-Z", "Y").to_euler(); cam.data.angle = math.radians(fov)
    r.filepath = f"{out}_{camera}.png"; bpy.ops.render.render(write_still=True)
