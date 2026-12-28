# Writes the skinned glTF 2.0 characters of the retargeting golden bundle (RocksExport, Docs/Design/UnrealExchange section 26.7):
# a biped with the bone names of the UE mannequin, one box per bone (rigid weights), in a T pose facing +Z.
#   make_biped_gltf.py <output.gltf> tall    1.8 m character with the clip "Step" (30 fps, one second)
#   make_biped_gltf.py <output.gltf> short   the same bones with shorter legs, arms and spine, no clip
import base64
import json
import math
import struct
import sys

out = sys.argv[1]
short = sys.argv[2] == "short"
legs, arms, spine = (0.6, 0.75, 0.85) if short else (1.0, 1.0, 1.0)

# Name, parent and offset from the parent in metres (glTF: +Y up, +X is the character's left).
bones = [("root", None, (0.0, 0.0, 0.0)), ("pelvis", "root", (0.0, 0.1 + 0.86 * legs, 0.0))]
for name, parent, y in (("spine_01", "pelvis", 0.1), ("spine_02", "spine_01", 0.14), ("spine_03", "spine_02", 0.14), ("neck_01", "spine_03", 0.18), ("head", "neck_01", 0.1)):
    bones.append((name, parent, (0.0, y * spine, 0.0)))
for side, sign in (("l", 1.0), ("r", -1.0)):
    # The elbow and the knee are a little bent, so that two-bone IK has a hinge plane.
    bones += [("upperarm_" + side, "spine_03", (0.18 * sign, 0.12 * spine, 0.0)),
              ("lowerarm_" + side, "upperarm_" + side, (0.28 * sign * arms, 0.0, -0.015)),
              ("hand_" + side, "lowerarm_" + side, (0.26 * sign * arms, 0.0, 0.015)),
              ("upperarm_twist_01_" + side, "upperarm_" + side, (0.14 * sign * arms, 0.0, 0.0)),
              ("thigh_" + side, "pelvis", (0.1 * sign, -0.02, 0.0)),
              ("calf_" + side, "thigh_" + side, (0.0, -0.43 * legs, 0.02)),
              ("foot_" + side, "calf_" + side, (0.0, -0.42 * legs, -0.02)),
              ("ball_" + side, "foot_" + side, (0.0, -0.07, 0.13)),
              ("thigh_twist_01_" + side, "thigh_" + side, (0.0, -0.21 * legs, 0.01))]

index_of = {name: i for i, (name, _, _) in enumerate(bones)}
world = []
for name, parent, offset in bones:
    base = world[index_of[parent]] if parent else (0.0, 0.0, 0.0)
    world.append(tuple(base[k] + offset[k] for k in range(3)))

# One box per bone (none for the root), centred between the bone and its first child.
positions, normals, uvs, joints, weights, indices = [], [], [], [], [], []
faces = [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)]
for i, (name, _, _) in enumerate(bones):
    if name == "root":
        continue

    child = next((world[k] for k, bone in enumerate(bones) if bone[1] == name and "twist" not in bone[0]), None)
    start = world[i]
    end = child if child is not None else tuple(start[k] + (0.0, 0.1 if name == "head" else 0.0, 0.06)[k] for k in range(3))
    centre = [(start[k] + end[k]) * 0.5 for k in range(3)]
    half = [max(abs(end[k] - start[k]) * 0.5, 0.03) for k in range(3)]
    corners = [[centre[k] + (half[k] if (c >> k) & 1 else -half[k]) for k in range(3)] for c in range(8)]
    for face in faces:
        a, b, c = (corners[face[k]] for k in range(3))
        u, v = [b[k] - a[k] for k in range(3)], [c[k] - a[k] for k in range(3)]
        normal = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]]
        length = math.sqrt(sum(value * value for value in normal))
        normal = [value / length for value in normal]
        middle = [sum(corners[k][axis] for k in face) / 4.0 - centre[axis] for axis in range(3)]
        order = face
        if sum(normal[k] * middle[k] for k in range(3)) < 0.0:
            normal = [-value for value in normal]
            order = face[::-1]

        first = len(positions) // 3
        for k, corner in enumerate(order):
            positions += corners[corner]
            normals += normal
            uvs += [(0.0, 1.0, 1.0, 0.0)[k], (0.0, 0.0, 1.0, 1.0)[k]]
            joints += [i, 0, 0, 0]
            weights += [1.0, 0.0, 0.0, 0.0]

        indices += [first, first + 1, first + 2, first, first + 2, first + 3]

chunks, views, accessors = [], [], []


def add(data, fmt, count, kind, component, target=None, minmax=None):
    raw = struct.pack("<%d%s" % (len(data), fmt), *data)
    while len(b"".join(chunks)) % 4:
        chunks.append(b"\x00")

    view = {"buffer": 0, "byteOffset": len(b"".join(chunks)), "byteLength": len(raw)}
    chunks.append(raw)
    if target is not None:
        view["target"] = target

    views.append(view)
    accessor = {"bufferView": len(views) - 1, "componentType": component, "count": count, "type": kind}
    if minmax is not None:
        accessor["min"], accessor["max"] = minmax

    accessors.append(accessor)
    return len(accessors) - 1


FLOAT = 5126
count = len(positions) // 3
bounds = ([min(positions[k::3]) for k in range(3)], [max(positions[k::3]) for k in range(3)])
attributes = {
    "POSITION": add(positions, "f", count, "VEC3", FLOAT, 34962, bounds),
    "NORMAL": add(normals, "f", count, "VEC3", FLOAT, 34962),
    "TEXCOORD_0": add(uvs, "f", count, "VEC2", FLOAT, 34962),
    "JOINTS_0": add(joints, "B", count, "VEC4", 5121, 34962),
    "WEIGHTS_0": add(weights, "f", count, "VEC4", FLOAT, 34962),
}
a_index = add(indices, "H", len(indices), "SCALAR", 5123, 34963)
inverse_bind = []
for x, y, z in world:
    inverse_bind += [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -x, -y, -z, 1]
a_bind = add(inverse_bind, "f", len(bones), "MAT4", FLOAT)

nodes = []
for i, (name, _, offset) in enumerate(bones):
    node = {"name": name, "translation": list(offset)}
    children = [k for k, bone in enumerate(bones) if bone[1] == name]
    if children:
        node["children"] = children

    nodes.append(node)

mesh_name = "SK_GoldenShort" if short else "SK_GoldenTall"
nodes.append({"name": mesh_name, "mesh": 0, "skin": 0})
gltf = {
    "asset": {"version": "2.0", "generator": "RocksExport golden"},
    "scene": 0,
    "scenes": [{"nodes": [0, len(bones)]}],
    "nodes": nodes,
    "skins": [{"joints": list(range(len(bones))), "inverseBindMatrices": a_bind, "skeleton": 0}],
    "meshes": [{"name": mesh_name, "primitives": [{"attributes": attributes, "indices": a_index}]}],
}

if not short:
    # One step: the root walks forward, the pelvis bobs, the limbs swing about X and the left arm comes down.
    frames = 31
    a_time = add([k / 30.0 for k in range(frames)], "f", frames, "SCALAR", FLOAT, None, ([0.0], [1.0]))
    samplers, channels = [], []

    def channel(bone, path, values, kind):
        samplers.append({"input": a_time, "output": add(values, "f", frames, kind, FLOAT), "interpolation": "LINEAR"})
        channels.append({"sampler": len(samplers) - 1, "target": {"node": index_of[bone], "path": path}})

    def swing(bone, axis, amplitude, phase, centre=0.0):
        values = []
        for k in range(frames):
            half_angle = math.radians(centre + amplitude * math.sin(2.0 * math.pi * k / 30.0 + phase)) * 0.5
            quat = [0.0, 0.0, 0.0, math.cos(half_angle)]
            quat[axis] = math.sin(half_angle)
            values += quat

        channel(bone, "rotation", values, "VEC4")

    channel("root", "translation", [value for k in range(frames) for value in (0.0, 0.0, 1.2 * k / 30.0)], "VEC3")
    height = bones[index_of["pelvis"]][2][1]
    channel("pelvis", "translation", [value for k in range(frames) for value in (0.0, height - 0.03 + 0.02 * math.cos(4.0 * math.pi * k / 30.0), 0.0)], "VEC3")
    swing("spine_02", 1, 8.0, 0.0)
    swing("upperarm_l", 2, 10.0, 0.0, -50.0)
    swing("upperarm_r", 2, 10.0, math.pi, 50.0)
    swing("lowerarm_l", 1, 15.0, 0.5, -30.0)
    swing("thigh_l", 0, 25.0, 0.0)
    swing("thigh_r", 0, 25.0, math.pi)
    swing("calf_l", 0, 20.0, 1.0, 25.0)
    swing("calf_r", 0, 20.0, 1.0 + math.pi, 25.0)
    gltf["animations"] = [{"name": "Step", "samplers": samplers, "channels": channels}]

buffer = b"".join(chunks)
gltf["buffers"] = [{"byteLength": len(buffer), "uri": "data:application/octet-stream;base64," + base64.b64encode(buffer).decode("ascii")}]
gltf["bufferViews"] = views
gltf["accessors"] = accessors
with open(out, "w", encoding="utf-8") as f:
    json.dump(gltf, f, indent=1)
