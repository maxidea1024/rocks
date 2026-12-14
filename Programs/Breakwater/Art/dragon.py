"""로완 계곡의 비룡. 미터 단위, -Y 전방. 관절 애니메이션은 제자리 반복한다."""

import json
from math import sin, cos, pi, tau
from pathlib import Path
import struct
import sys
import bpy
import numpy as np
from mathutils import Vector, Quaternion

sys.path.insert(0, str(Path(__file__).resolve().parent))
from station import OUTPUT, scene, material


def hide(name, color, membrane=False):
    m = material(name, (1, 1, 1), 0.58, 0.12)
    m.use_backface_culling = False
    n = 1024
    rng = np.random.default_rng(301)
    v, u = np.mgrid[:n, :n] / n
    row = v * 14
    dx = (u * 11 + 0.5 * (np.floor(row) % 2)) % 1 - 0.5
    dy = row % 1
    grain = rng.normal(size=(n, n))
    if membrane:
        veins = np.abs(
            np.sin(
                tau * (u * 9 + 0.43 * np.sin(v * tau * 2) + 0.21 * np.sin(tau * (v * 3 + u * 2)))
            )
        )
        folds = np.sin(tau * (u * 5 + 0.16 * np.sin(v * tau)))
        h = 0.073 * grain + 0.26 * folds + np.exp(-veins * 17) * 0.29
        value = 0.74 + 0.19 * folds + 0.11 * grain - 0.39 * np.exp(-veins * 13)
    else:
        ridge = np.sqrt((dx * 1.68) ** 2 + (dy - 0.95) ** 2)
        h = 0.045 * grain + np.clip((1 - ridge) * 4, 0, 1) * (1 - dy * 0.76)
        value = 0.36 + 0.88 * h + 0.19 * np.cos(v * tau * 2) + 0.09 * grain
    normal = np.stack(
        (
            np.roll(h, 1, 1) - np.roll(h, -1, 1),
            np.roll(h, 1, 0) - np.roll(h, -1, 0),
            np.ones_like(h) * 0.53,
        ),
        axis=2,
    )
    normal /= np.linalg.norm(normal, axis=2, keepdims=True)
    rgb = np.clip(value[:, :, None] * color, 0, 1)
    tree = m.node_tree
    for key, arr in [
        ("Base Color", np.clip(1.055 * rgb ** (1 / 2.4) - 0.055, 0, 1)),
        ("Normal", normal * 0.5 + 0.5),
        ("Roughness", np.clip(0.59 - 0.22 * h, 0.17, 0.86)[:, :, None]),
    ]:
        img = bpy.data.images.new(name + key, n, n)
        if key != "Base Color":
            img.colorspace_settings.name = "Non-Color"
        pixels = np.ones((n, n, 4), np.float32)
        pixels[:, :, :3] = arr
        img.pixels.foreach_set(pixels.ravel())
        img.pack()
        tex = tree.nodes.new("ShaderNodeTexImage")
        tex.image = img
        out = tex.outputs["Color"]
        if key == "Normal":
            node = tree.nodes.new("ShaderNodeNormalMap")
            tree.links.new(out, node.inputs["Color"])
            out = node.outputs["Normal"]
        tree.links.new(out, tree.nodes.get("Principled BSDF").inputs[key])
    return m


scale = hide("Obsidian", (0.061, 0.097, 0.114))
plate = hide("Ember", (0.34, 0.091, 0.026))
sail = hide("Oxblood", (0.42, 0.028, 0.014), True)
horn = hide("BurnishedHorn", (0.53, 0.354, 0.164))
eye = material("SunEye", (1, 0.33, 0.012), 0.24, 0, True)
eye.node_tree.nodes.get("Principled BSDF").inputs["Emission Strength"].default_value = 4000
mouth = material("Maw", (0.028, 0.002, 0.005), 0.7)
mats = [scale, plate, sail, horn, eye, mouth]
verts, faces, slots, uvs, weights = [], [], [], [], []
joints = {"Root": (None, (0, 0, 0)), "Chest": ("Root", (0, 0, 0))}


def vertex(p, bone):
    verts.append(tuple(p))
    weights.append({bone: 1} if isinstance(bone, str) else bone)
    return len(verts) - 1


def face(ids, m, uv=None):
    faces.append(ids)
    slots.append(mats.index(m))
    uvs.append(uv)


def tube(points, radii, m, bones, n=10):
    last = None
    tangent = None
    dist = 0
    for k, p in enumerate(points):
        q = Vector(p)
        axis = (
            Vector(points[min(k + 1, len(points) - 1)]) - Vector(points[max(k - 1, 0)])
        ).normalized()
        if tangent is None:
            tangent = Vector((1, 0, 0)) if abs(axis.x) < 0.91 else Vector((0, 1, 0))
        tangent = (tangent - axis * axis.dot(tangent)).normalized()
        up = axis.cross(tangent)
        r = radii[k]
        rx, ry = r if isinstance(r, tuple) else (r, r)
        b = bones[k] if isinstance(bones, list) else bones
        row = [
            vertex(q + tangent * rx * cos(i * tau / n) + up * ry * sin(i * tau / n), b)
            for i in range(n)
        ]
        if last is not None:
            length = (q - Vector(points[k - 1])).length
            for i in range(n):
                j = (i + 1) % n
                a = i / n
                c = (i + 1) / n
                face(
                    [last[i], last[j], row[j], row[i]],
                    m,
                    [
                        (a, dist / 2),
                        (c, dist / 2),
                        (c, (dist + length) / 2),
                        (a, (dist + length) / 2),
                    ],
                )
            dist += length
        if k in (0, len(points) - 1):
            for i in range(1, n - 1):
                ids = [row[0], row[i], row[i + 1]]
                face(ids[::-1] if k == 0 else ids, m)
        last = row


def thorn(p, q, r, m, b):
    middle = Vector(p).lerp(Vector(q), 0.55)
    middle.z += r * 0.58
    tube([p, middle, q], [r, r * 0.56, 0.009], m, b, 8)


# 22m짜리 몸통에서 목과 꼬리 관절을 따로 이어 준다.
ys = [
    -7.8,
    -7.28,
    -6.55,
    -5.6,
    -4.6,
    -3.45,
    -2.1,
    -0.75,
    0.55,
    1.8,
    2.9,
    4.1,
    5.6,
    7.25,
    9,
    10.65,
    12.1,
    13.5,
    15,
]
zs = [
    0.55,
    0.55,
    0.4,
    0.17,
    0.01,
    0.06,
    0.16,
    0.02,
    -0.18,
    -0.24,
    -0.08,
    0.12,
    0.08,
    -0.11,
    -0.37,
    -0.56,
    -0.66,
    -0.52,
    -0.17,
]
radii = [
    0.46,
    0.63,
    0.55,
    0.62,
    0.77,
    1.04,
    1.41,
    1.67,
    1.55,
    1.23,
    0.98,
    0.78,
    0.59,
    0.45,
    0.36,
    0.29,
    0.221,
    0.13,
    0.018,
]
labels = ["Chest"] * len(ys)
for start, end, step, prefix in [(5, -1, -1, "Neck"), (10, 19, 1, "Tail")]:
    parent = "Chest"
    for k in range(start, end, step):
        label = prefix + str(k)
        j = k - step
        joints[label] = (parent, (0, ys[j], zs[j]))
        labels[k] = label
        parent = label
tube([(0, y, z) for y, z in zip(ys, zs)], [(r, 1.02 * r) for r in radii], scale, labels, 24)
for i in range(1, len(ys) - 1):
    y, z, r, b = ys[i], zs[i], radii[i], labels[i]
    for j in range(3):
        t = j / 3
        k = y + (ys[i + 1] - y) * t
        h = z + (zs[i + 1] - z) * t
        w = r + (radii[i + 1] - r) * t
        thorn(
            (0, k, h + 0.78 * w),
            (0, k + 0.61 * w, h + w * (1.51 if j == 0 else 1.31)),
            0.19 * w,
            horn if i < 6 else plate,
            b,
        )
        tube(
            [
                (0, k - 0.18 * w, h - 0.66 * w),
                (0, k, h - 0.78 * w),
                (0, k + 0.35 * w, h - 0.68 * w),
            ],
            [(0.65 * w, 0.27 * w), (0.72 * w, 0.34 * w), (0.55 * w, 0.21 * w)],
            plate,
            b,
            10,
        )

head = "Neck0"
joints["Jaw"] = (head, (0, -7.6, 0.32))
tube(
    [
        (0, -7.11, 0.63),
        (0, -7.82, 0.82),
        (0, -8.44, 0.77),
        (0, -9.18, 0.56),
        (0, -9.93, 0.51),
        (0, -10.18, 0.52),
    ],
    [(0.55, 0.51), (1.01, 0.88), (0.92, 0.71), (0.53, 0.34), (0.57, 0.31), (0.43, 0.19)],
    scale,
    head,
    20,
)
tube(
    [(0, -7.61, 0.31), (0, -8.66, 0.03), (0, -9.82, -0.014), (0, -10.12, 0.068)],
    [0.52, (0.61, 0.21), (0.43, 0.141), 0.065],
    plate,
    "Jaw",
    14,
)
for s in (-1, 1):
    tube(
        [
            (s * 0.51, -8.05, 1.17),
            (s * 0.91, -7.52, 1.61),
            (s * 1.23, -6.75, 1.89),
            (s * 1.12, -5.73, 2.55),
        ],
        [0.349, 0.303, 0.163, 0.015],
        horn,
        head,
    )
    for j in range(4):
        thorn(
            (s * 0.73, -8.18 + j * 0.28, 0.86 - j * 0.12),
            (s * (1.71 - j * 0.12), -7.09 + j * 0.37, 1.49 - j * 0.52),
            0.23,
            plate,
            head,
        )
    tube(
        [(s * 0.72, -8.56, 0.9), (s * 0.86, -8.51, 0.89), (s * 0.92, -8.41, 0.94)],
        [0.14, 0.133, 0.04],
        eye,
        head,
    )
    thorn((s * 0.6, -8.9, 1.0), (s * 1.18, -7.83, 1.48), 0.205, horn, head)
    tube([(s * 0.29, -9.97, 0.71), (s * 0.35, -9.82, 0.768)], [0.11, 0.067], mouth, head)
    for j in range(10):
        x = s * (0.395 + 0.017 * j)
        y = -9.94 + j * 0.156
        thorn(
            (x, y, 0.34), (x * 1.018, y - 0.04, 0.018 if j in (1, 7) else 0.142), 0.068, horn, head
        )
    # 견갑에서 날개 손목까지 두 마디. 각 익지 사이를 휘어진 막으로 연결한다.
    arm = "Wing" + str(s)
    wrist = "Wrist" + str(s)
    joints[arm] = ("Chest", (0.87 * s, -1.44, 0.32))
    joints[wrist] = (arm, (5 * s, -0.21, 1.56))
    elbow = (5 * s, -0.21, 1.56)
    hand = (9.45 * s, -3.92, 2.8)
    tube(
        [(s * 0.73, -1.67, 0.212), (s * 2.75, -0.82, 0.92), elbow, (s * 7.35, -2.01, 1.96), hand],
        [0.72, 0.54, 0.47, 0.34, 0.25],
        scale,
        [arm, arm, arm, wrist, wrist],
        16,
    )
    thorn(hand, (s * 9.3, -5.33, 3.65), 0.216, horn, wrist)
    thorn(elbow, (s * 5.01, 1.04, 2.32), 0.281, plate, arm)
    tips = [
        (17.85, -0.95, 1.68),
        (15.35, 2.98, 0.44),
        (11.73, 5.33, -0.08),
        (7.15, 6.05, -0.49),
        (3.73, 5.64, -0.27),
        (0.41, 4.24, 0.01),
    ]

    def feather(i, t):
        root = (
            Vector(hand) if i < 4 else Vector(elbow) if i == 4 else Vector((s * 0.84, -1.43, 0.3))
        )
        x, y, z = tips[i]
        p = root.lerp(Vector((s * x, y, z)), t)
        p.z += sin(t * pi) * (0.56 if i < 4 else 0.16)
        return p

    def joint(i):
        return wrist if i < 4 else arm if i == 4 else "Chest"

    for i in range(5):
        ts = [k / 10 for k in range(11)]
        tube([feather(i, t) for t in ts], [0.163 * (1 - 0.91 * t) for t in ts], plate, joint(i), 8)
        thorn(feather(i, 0.94), feather(i, 1.047), 0.059, horn, joint(i))
        prev = None
        for k in range(13):
            t = k / 12
            row = []
            for j in range(9):
                f = j / 8
                a = t * (1 - 0.163 * sin(pi * f))
                p = feather(i, a).lerp(feather(i + 1, a), f)
                p.z += sin(pi * f) * a * (0.22 + 0.31 * sin(t * pi)) + 0.037 * sin(f * tau * 4) * a
                l, r = joint(i), joint(i + 1)
                b = l if l == r else {l: 1 - f, r: f}
                row.append(vertex(p, b))
            if prev:
                for j in range(8):
                    ids = [prev[j], row[j], row[j + 1], prev[j + 1]]
                    uv = [
                        (j / 8, t - 1 / 12),
                        (j / 8, t),
                        ((j + 1) / 8, t),
                        ((j + 1) / 8, t - 1 / 12),
                    ]
                    if k == 1 and i < 3:
                        ids.pop()
                        uv.pop()
                    face(ids, sail, uv)
            prev = row
    for j in range(2):
        foot = "Claw" + str(s) + "_" + str(j)
        start = -1.88 if j == 0 else 1.63
        joints[foot] = ("Chest", (s * 0.81, start, -0.51))
        tube(
            [
                (s * 0.76, start, -0.32),
                (s * 1.23, start + 0.25, -1.02),
                (s * 1.29, start + 1.21, -1.51),
                (s * 1.09, start + 1.11, -2.33),
            ],
            [0.536, 0.516, 0.262, 0.149],
            scale,
            foot,
            12,
        )
        for k in range(3):
            a = s * (0.89 + 0.21 * k)
            tip = (a, start + 0.54, -2.53)
            tube([(s * 1.09, start + 1.11, -2.33), tip], [0.145, 0.094], plate, foot)
            thorn(tip, (a, start + 0.35, -2.86), 0.098, horn, foot)

mesh = bpy.data.meshes.new("Ashwing")
mesh.from_pydata(verts, [], faces)
for m in mats:
    mesh.materials.append(m)
mesh.polygons.foreach_set("material_index", np.array(slots, np.int32))
mesh.update()
assert not mesh.validate()
layer = mesh.uv_layers.new()
for p in mesh.polygons:
    p.use_smooth = True
    a = max(range(3), key=lambda i: abs(p.normal[i]))
    for j, idx in enumerate(p.loop_indices):
        pos = mesh.vertices[mesh.loops[idx].vertex_index].co
        layer.data[idx].uv = (
            uvs[p.index][j] if uvs[p.index] else (pos[(a + 1) % 3], pos[(a + 2) % 3])
        )
obj = bpy.data.objects.new("SK_Ashwing", mesh)
scene.collection.objects.link(obj)
bpy.ops.object.armature_add(enter_editmode=True)
rig = bpy.context.object
rig.name = "AshwingRig"
bones = rig.data.edit_bones
for label, (parent, p) in joints.items():
    b = bones.new(label) if parent else bones[0]
    b.name = label
    b.head = p
    b.tail = Vector(p) + Vector((0, 0, 0.43))
    if parent:
        b.parent = bones[parent]
bpy.ops.object.mode_set(mode="OBJECT")
obj.parent = rig
obj.modifiers.new("Ashwing", "ARMATURE").object = rig
groups = {name: obj.vertex_groups.new(name=name) for name in joints}
for i, group in enumerate(weights):
    for key, w in group.items():
        if w > 0:
            groups[key].add([i], w, "REPLACE")

scene.frame_start, scene.frame_end, scene.render.fps = 0, 240, 30
for frame in range(0, 241, 3):
    t = frame * tau / 240
    beat = 4 * t
    power = 0.61 + 0.39 * cos(t)
    for label, (parent, p) in joints.items():
        if not parent:
            continue
        x, y, z = 0, 0, 0
        if label == "Chest":
            x = 0.034 * sin(beat - 0.3)
            y = -0.21 + 0.107 * cos(t)
        elif label.startswith("Wing"):
            y = -np.sign(p[0]) * (0.096 + 0.51 * power * sin(beat))
        elif label.startswith("Wrist"):
            y = -np.sign(p[0]) * (-0.085 + power * (0.32 * sin(beat - 1.67)))
            z = np.sign(p[0]) * 0.093 * cos(beat)
        elif label.startswith("Tail"):
            i = int(label[4:])
            x = 0.074 * sin(2 * t - 0.61 * i)
            z = 0.146 * sin(t - 0.39 * i) - 0.026
        elif label.startswith("Neck"):
            i = int(label[4:])
            x = 0.034 * cos(beat + 0.42 * i)
            z = 0.046 * sin(t + 0.28 * i)
        elif label == "Jaw":
            x = 0.19 * max(0, cos(t - 1.74)) ** 6
        elif label.startswith("Claw"):
            x = 0.096 * sin(beat + 1.1)
        joint = rig.pose.bones[label]
        joint.rotation_mode = "QUATERNION"
        basis = joint.bone.matrix_local.to_quaternion()
        joint.rotation_quaternion = (
            basis.inverted()
            @ Quaternion((0, 0, 1), z)
            @ Quaternion((0, 1, 0), y)
            @ Quaternion((1, 0, 0), x)
            @ basis
        )
        joint.keyframe_insert(data_path="rotation_quaternion", frame=frame)
scene.frame_set(0)
obj.select_set(True)
rig.select_set(True)
path = OUTPUT / "SK_Ashwing.glb"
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
raw = path.read_bytes()
doc = json.loads(raw[20 : 20 + struct.unpack_from("<I", raw, 12)[0]])
assert len(doc["animations"]) == len(doc["skins"]) == len(doc["meshes"]) == 1
assert len(doc["skins"][0]["joints"]) == len(joints)
for p in doc["meshes"][0]["primitives"]:
    assert {"TANGENT", "TEXCOORD_0", "JOINTS_0", "WEIGHTS_0"} <= p["attributes"].keys()
print("Ashwing", len(verts), len(faces), len(joints), path.stat().st_size)
