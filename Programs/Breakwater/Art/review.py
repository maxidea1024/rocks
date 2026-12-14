"""Blender Cycles에서 촬영 기준점의 구도와 기하를 확인한다. Rocks 프레임과 별도다."""

import sys
from math import cos, radians, sin
from pathlib import Path

import _cycles
import bpy
from mathutils import Vector

scene = bpy.context.scene
output = Path(bpy.data.filepath).parent / "Saved" / "Review"
output.mkdir(parents=True, exist_ok=True)
args = [int(x) for x in sys.argv[sys.argv.index("--") + 1 :]] if "--" in sys.argv else []
width, samples, *frames = args or [1280, 16, 16, 32, 57, 70, 90]
scene.render.engine = "CYCLES"
scene.cycles.samples = samples
scene.cycles.max_bounces = 6
scene.cycles.use_denoising = _cycles.with_openimagedenoise
scene.render.resolution_x = width
scene.render.resolution_y = width * 9 // 16
scene.render.resolution_percentage = 100
scene.render.image_settings.file_format = "PNG"
scene.view_settings.look = "AgX - Medium High Contrast"
world = bpy.data.worlds.new("North Atlantic")
scene.world = world
world.use_nodes = True
sky = world.node_tree.nodes.new("ShaderNodeTexSky")
sky.sky_type = "MULTIPLE_SCATTERING" if bpy.app.version >= (5, 0, 0) else "NISHITA"
sky.sun_elevation = radians(11)
sky.sun_rotation = radians(170)
sky.sun_disc = False
sky.air_density = 1.3
if hasattr(sky, "dust_density"):
    sky.dust_density = 3.0
else:
    sky.aerosol_density = 3.0
background = world.node_tree.nodes.get("Background")
world.node_tree.links.new(sky.outputs[0], background.inputs[0])
background.inputs[1].default_value = 0.15


def light(kind, location, color, energy, size):
    data = bpy.data.lights.new(kind, kind)
    data.energy = energy
    data.color = color
    if kind == "SUN":
        data.angle = radians(size)
    elif kind == "AREA":
        data.shape = "RECTANGLE"
        data.size = size
        data.size_y = 0.55
    else:
        data.shadow_soft_size = size
    obj = bpy.data.objects.new(kind, data)
    scene.collection.objects.link(obj)
    obj.location = location
    return obj


sun = light("SUN", (0, 0, 20), (1.0, 0.70, 0.41), 8, 0.6)
sun.rotation_euler = Vector((0.174, 0.985, -0.194)).to_track_quat("-Z", "Y").to_euler()
for side in (-1, 1):
    for y in range(3, 30, 5):
        light("AREA", (side * 13, y, 12.1), (0.53, 0.74, 1), 90, 2.26)
    for face in (-1, 1):
        light("POINT", (side * 9.45, face * 1.45, 3), (1, 0.15, 0.02), 16, 0.26)
light("POINT", (4.23, 14.15, 1.31), (0.57, 0.76, 1), 4, 0.12)
bpy.ops.object.camera_add()
camera = scene.camera = bpy.context.object
camera.data.clip_start = 0.04
camera.data.clip_end = 6000
# cm에서 m로 바꾼 Sequence.cpp의 키다. 자동 노출과 구분하기 위해 검토용 EV를 명시한다.
shots = {
    16: ((-13.1, -30.9, 2.45), 5, 30, 77, -1),
    32: ((14.8, 3.4, 1.69), 4, -127, 96, 0),
    57: ((2.3, 21.4, 1.73), 12, -174, 83, 2),
    70: ((2.3, 21.4, 1.73), 12, -174, 83, -1),
    90: ((-3.2, 10.1, 1.64), 9, -190, 86, -1),
}
for second in frames:
    location, pitch, yaw, fov, exposure = shots[second]
    p, y = radians(pitch), radians(yaw)
    view = Vector((sin(y) * cos(p), cos(y) * cos(p), sin(p)))
    camera.location = location
    camera.rotation_euler = view.to_track_quat("-Z", "Y").to_euler()
    camera.data.angle = radians(fov)
    scene.view_settings.exposure = exposure
    travel = 8.25 if second >= 68 else 0
    west = ("West", "WestMiddle", "WestOuter")
    for i, name in enumerate(("East", "Middle", "Outer")):
        offset = travel - i * 8.2 / 3 if travel else 0
        scene.objects["SM_Shutter" + name].location.x = offset
        scene.objects["SM_Shutter" + west[i]].location.x = -offset
    scene.render.filepath = str(output / f"Breakwater_{second}_Cycles.png")
    bpy.ops.render.render(write_still=True)
