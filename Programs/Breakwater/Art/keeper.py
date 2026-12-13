"""관측소 근무자. 부츠가 고정된 대기 동작용 3본 리그와 방수복, 장비를 한 GLB로 내보낸다."""

import json
import struct
from math import cos, radians, sin, tau

import bpy


def keeper(batch, material, output):
    scene = bpy.context.scene
    g = batch("SK_Keeper")
    suit = material("SurvivalSuit", (0.68, 0.095, 0.016), 0.55)
    dark = material("Oilskin", (0.025, 0.035, 0.047), 0.48)
    band = material("Reflector", (0.78, 0.86, 0.74), 0.28, 0.36)
    glass = material("Visor", (0.014, 0.045, 0.06), 0.095, 0.7)
    trim = material("Buckle", (0.23, 0.25, 0.255), 0.29, 0.8)

    def shell(x, y, rows, mat):
        # 단면 중심과 장축·단축을 부위별로 바꾼다. 내부 단면의 중복 캡을 만들지 않는다.
        n = 24
        first = len(g.verts)
        for i, (z, dx, dy, rx, ry) in enumerate(rows):
            index = len(g.verts)
            for j in range(n):
                t = tau * j / n
                g.verts.append((x + dx + rx * cos(t), y + dy + ry * sin(t), z))
            if i:
                for j in range(n):
                    a, b = index + j, index + (j + 1) % n
                    g.poly((a - n, b - n, b, a), mat)
        g.poly(list(reversed(range(first, first + n))), mat)
        g.poly(list(range(index, index + n)), mat)

    def cuff(x, y, z, rx, ry, h, mat):
        shell(x, y, [(z, 0, 0, rx, ry), (z + h, 0, 0, rx, ry)], mat)

    for side in (-1, 1):
        x, y = side * 0.141, side * 0.052
        shell(
            x,
            y,
            [
                (0, 0, -0.045, 0.092, 0.166),
                (0.044, 0, -0.045, 0.094, 0.166),
                (0.098, 0, -0.043, 0.089, 0.15),
                (0.156, 0, 0, 0.081, 0.099),
                (0.32, 0, 0, 0.089, 0.099),
            ],
            dark,
        )
        cuff(x, y, 0.26, 0.094, 0.102, 0.026, band)
        shell(
            x,
            y,
            [
                (0.305, 0, 0, 0.091, 0.098),
                (0.34, 0, 0, 0.099, 0.111),
                (0.44, 0, -0.018, 0.092, 0.099),
                (0.48, 0, -0.018, 0.105, 0.108),
                (0.535, 0, -0.02, 0.093, 0.097),
                (0.57, 0, -0.018, 0.106, 0.119),
                (0.62, -side * 0.01, 0, 0.095, 0.108),
                (0.81, -side * 0.029, -y * 0.6, 0.12, 0.139),
                (0.98, -side * 0.043, -y, 0.122, 0.131),
            ],
            dark,
        )
        cuff(x, y - 0.02, 0.415, 0.102, 0.115, 0.032, band)
        g.box((x, y - 0.111, 0.54), (0.135, 0.061, 0.15), dark)
        g.box((side * 0.218, y * 0.5, 0.735), (0.057, 0.144, 0.165), suit)
        g.box((side * 0.222, y * 0.5, 0.796), (0.065, 0.15, 0.055), dark)
        # 팔꿈치에서 조작반 쪽으로 굽힌 소매와 장갑.
        x = side * 0.244
        shell(
            x,
            0,
            [
                (1.16, 0, -0.265, 0.066, 0.061),
                (1.185, 0, -0.19, 0.074, 0.126),
                (1.205, side * 0.027, -0.083, 0.079, 0.149),
                (1.245, side * 0.03, 0, 0.077, 0.086),
                (1.325, side * 0.021, 0, 0.086, 0.094),
                (1.443, 0, 0, 0.099, 0.117),
                (1.506, -side * 0.034, 0, 0.081, 0.088),
                (1.529, -side * 0.051, 0, 0.046, 0.062),
            ],
            suit,
        )
        cuff(x + side * 0.02, 0, 1.32, 0.092, 0.10, 0.046, band)
        g.tube((x, -0.315, 1.19), (x, -0.246, 1.19), 0.069, dark, 20)
        shell(
            x,
            -0.357,
            [
                (1.128, 0, 0, 0.042, 0.072),
                (1.16, 0, 0, 0.055, 0.095),
                (1.197, 0, 0, 0.051, 0.087),
                (1.229, 0, 0.021, 0.032, 0.057),
            ],
            dark,
        )
    shell(
        0,
        0,
        [
            (0.87, 0, 0, 0.215, 0.162),
            (0.907, 0, 0, 0.236, 0.17),
            (1.003, 0, 0, 0.205, 0.145),
            (1.041, 0, 0, 0.204, 0.153),
            (1.098, 0, 0, 0.201, 0.143),
            (1.16, 0, 0, 0.205, 0.153),
            (1.376, 0, -0.02, 0.243, 0.16),
            (1.475, 0, -0.02, 0.242, 0.149),
            (1.53, 0, -0.02, 0.18, 0.135),
            (1.55, 0, -0.02, 0.144, 0.126),
        ],
        suit,
    )
    cuff(0, 0, 1.026, 0.22, 0.161, 0.061, dark)
    cuff(0, -0.013, 1.372, 0.245, 0.165, 0.052, band)
    g.box((0, 0.153, 1.283), (0.277, 0.134, 0.351), dark)
    g.box((0, 0.219, 1.285), (0.226, 0.06, 0.284), suit)
    for side in (-1, 1):
        g.box((side * 0.081, 0.246, 1.29), (0.031, 0.025, 0.317), dark)
        g.box((side * 0.081, 0.261, 1.224), (0.039, 0.016, 0.039), trim)
        g.tube((side * 0.16, 0.11, 1.42), (side * 0.128, 0.067, 1.54), 0.022, dark)
    g.box((0, 0.252, 1.34), (0.125, 0.016, 0.04), band)
    g.tube((-0.108, 0.192, 1.41), (-0.139, 0.20, 1.674), 0.006, dark)
    cuff(0, -0.017, 1.497, 0.164, 0.144, 0.069, dark)
    shell(
        0,
        -0.045,
        [
            (1.531, 0, 0, 0.108, 0.121),
            (1.605, 0, 0, 0.139, 0.147),
            (1.718, 0, 0.004, 0.152, 0.156),
            (1.78, 0, 0, 0.137, 0.146),
            (1.832, 0, 0, 0.099, 0.104),
            (1.853, 0, 0, 0.035, 0.046),
        ],
        suit,
    )
    shell(
        0,
        -0.132,
        [
            (1.61, 0, 0, 0.112, 0.103),
            (1.689, 0, 0, 0.144, 0.112),
            (1.749, 0, 0, 0.138, 0.093),
            (1.772, 0, 0, 0.123, 0.064),
        ],
        glass,
    )
    cuff(0, -0.046, 1.763, 0.151, 0.159, 0.025, band)
    for side in (-1, 1):
        g.tube((side * 0.131, -0.042, 1.675), (side * 0.163, -0.042, 1.675), 0.062, dark, 24)
    mesh = g.finish(0.003)
    bpy.ops.object.select_all(action="DESELECT")
    bpy.ops.object.armature_add(enter_editmode=True)
    rig = bpy.context.object
    rig.name = "KeeperRig"
    bones = rig.data.edit_bones
    root = bones[0]
    root.name = "Root"
    root.tail = (0, 0, 1.02)
    for name, parent, height in [("Spine", "Root", 1.54), ("Head", "Spine", 1.86)]:
        bone = bones.new(name)
        bone.parent = bones[parent]
        bone.head = bone.parent.tail
        bone.tail = (0, 0, height)
        bone.use_connect = True
    bpy.ops.object.mode_set(mode="OBJECT")
    mesh.parent = rig
    armature = mesh.modifiers.new("Keeper", "ARMATURE")
    armature.object = rig
    groups = [mesh.vertex_groups.new(name=name) for name in ("Root", "Spine", "Head")]
    for vertex in mesh.data.vertices:
        _, y, z = vertex.co
        upper = min(1, max(0, (z - 0.97) / 0.16))
        head = min(1, max(0, (z - 1.51) / 0.085)) if y < 0.135 else 0
        for group, weight in zip(groups, (1 - upper, upper - head, head)):
            if weight > 0:
                group.add([vertex.index], weight, "REPLACE")
    scene.frame_start, scene.frame_end, scene.render.fps = 0, 240, 30
    for frame, breath, tilt, turn in [
        (1, 0, 12, -8),
        (61, 1.3, 10, -5),
        (104, 0, -6, 9),
        (148, 1.4, -6, 22),
        (193, 0, 4, 7),
        (241, 0, 12, -8),
    ]:
        for name, angles in [("Spine", (-4 + breath, 0, 0)), ("Head", (-tilt, turn, 0))]:
            bone = rig.pose.bones[name]
            bone.rotation_mode = "XYZ"
            bone.rotation_euler = tuple(radians(v) for v in angles)
            bone.keyframe_insert(data_path="rotation_euler", frame=frame - 1)
    scene.frame_set(0)
    mesh.select_set(True)
    rig.select_set(True)
    path = output / "SK_Keeper.glb"
    bpy.ops.export_scene.gltf(
        filepath=str(path),
        export_format="GLB",
        use_selection=True,
        export_yup=True,
        export_tangents=True,
        export_animations=True,
        export_force_sampling=True,
        export_optimize_animation_size=False,
        export_frame_range=True,
        export_animation_mode="ACTIVE_ACTIONS",
    )
    with path.open("rb") as f:
        f.seek(12)
        length, _ = struct.unpack("<II", f.read(8))
        doc = json.loads(f.read(length))
    assert len(doc["skins"]) == len(doc["animations"]) == len(doc["meshes"]) == 1
    assert len(doc["skins"][0]["joints"]) == 3
    for primitive in doc["meshes"][0]["primitives"]:
        assert {"NORMAL", "TANGENT", "TEXCOORD_0", "JOINTS_0", "WEIGHTS_0"} <= primitive[
            "attributes"
        ].keys()
    for sampler in doc["animations"][0]["samplers"]:
        assert sampler.get("interpolation", "LINEAR") == "LINEAR"
        assert doc["accessors"][sampler["input"]]["min"] == [0]
    rig.location = (4.4, 14.75, 0)
    print("Verified", mesh.name, len(mesh.data.polygons), path.stat().st_size)
