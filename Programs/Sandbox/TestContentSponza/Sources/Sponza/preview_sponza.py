"""Path traced pictures of the courtyard: the reference that the baked level is compared with.

Usage: blender -b --factory-startup -P preview_sponza.py -- <camera,camera...|piece:NAME> <width> <samples> <out> [cpu threads]
Writes <out>_<camera>.png. piece:NAME draws one piece on its own.
"""
import math
import pathlib
import sys

import bpy
from mathutils import Vector

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import sponza_layout as plan  # noqa: E402
import sponza_parts as parts  # noqa: E402

cameras, width, samples, out, *rest = sys.argv[sys.argv.index("--") + 1:]
bpy.ops.wm.read_factory_settings(use_empty=True); scene = bpy.context.scene
for _ in parts.pieces():
    pass
bpy.data.collections["Sponza"].hide_render = True
shapes = {ob.name: ob for ob in bpy.data.collections["Sponza"].objects}


def place(name, at, yaw, cloth=None):
    source = shapes[name]; ob = bpy.data.objects.new(name, source.data); ob.location = at; ob.rotation_euler.z = math.radians(yaw); scene.collection.objects.link(ob)
    mod = ob.modifiers.new("Weighted", "WEIGHTED_NORMAL"); mod.keep_sharp = True; mod.weight = 60
    for i, slot in enumerate(source.data.materials):
        if cloth and slot.name.startswith("Fabric"):
            ob.material_slots[i].link = "OBJECT"; ob.material_slots[i].material = parts.material("Fabric" + cloth)


if cameras.startswith("piece:"):
    names = [f"SM_Sponza_{n}" for n in cameras[6:].split(",")]; x = 0
    for name in names:
        box = [Vector(c) for c in shapes[name].bound_box]; place(name, (x - min(v.x for v in box), -min(v.y for v in box), -min(v.z for v in box)), 0); x += max(v.x for v in box) - min(v.x for v in box) + .3
    tall = max(shapes[n].dimensions.z for n in names); middle = Vector((x / 2, 0, tall / 2)); far = max(x, tall * 1.7) * .95
    views = {"piece": (middle + Vector((-far * .45, -far, far * .30)), middle, 55)}
else:
    for name, at, yaw, cloth, _ in plan.layout():
        place(name, at, yaw, cloth)
    views = {name: plan.CAMERAS[name] for name in cameras.split(",")}
print("triangles in the scene", sum(sum(len(p.vertices) - 2 for p in ob.data.polygons) for ob in scene.collection.objects if ob.type == "MESH"))
sun = bpy.data.objects.new("Sun", bpy.data.lights.new("Sun", "SUN")); scene.collection.objects.link(sun); s = plan.SUN; e, a = math.radians(s["elevation"]), math.radians(s["azimuth"])
sun.rotation_euler = Vector((math.cos(e) * math.cos(a), math.cos(e) * math.sin(a), -math.sin(e))).to_track_quat("-Z", "Y").to_euler()
# Radiometric units: the sun and the sky keep the ratio of a clear day (the sun gives about 75000 lx, the sky 20000 lx).
sun.data.energy = 4.0; sun.data.color = s["colour"]; sun.data.angle = math.radians(s["angle"])
scene.world = bpy.data.worlds.new("World"); scene.world.use_nodes = True; sky = next(n for n in scene.world.node_tree.nodes if n.type == "BACKGROUND")
sky.inputs[0].default_value = (.42, .62, 1.0, 1); sky.inputs[1].default_value = .55
cam = bpy.data.objects.new("Camera", bpy.data.cameras.new("Camera")); scene.collection.objects.link(cam); scene.camera = cam; cam.data.clip_start = .02
r = scene.render; r.engine = "CYCLES"; r.resolution_x, r.resolution_y = int(width), int(width) * 9 // 16; r.image_settings.file_format = "PNG"
scene.cycles.samples = int(samples); scene.cycles.use_denoising = True; scene.cycles.max_bounces = 10; scene.cycles.diffuse_bounces = 8
r.threads_mode = "FIXED"; r.threads = int(rest[0]) if rest else 4; scene.cycles.device = "CPU"
scene.view_settings.view_transform = "AgX"; scene.view_settings.look = "AgX - Medium High Contrast"; scene.view_settings.exposure = -.25
for name, (eye, target, fov) in views.items():
    cam.location = eye; cam.rotation_euler = (Vector(target) - Vector(eye)).to_track_quat("-Z", "Y").to_euler(); cam.data.angle = math.radians(fov)
    r.filepath = f"{out}_{name}.png"; bpy.ops.render.render(write_still=True)
