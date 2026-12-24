# Writes the skinned glTF 2.0 source of the golden clothing bundle (RocksExport, Docs/Design/UnrealExchange section 20.1):
# a two-joint box body with a cape and a skirt. Each part has its own material, so the skeletal mesh gets three sections with
# different triangle counts (body 12, cape 48, skirt 32) and a clothing binding can be checked by its triangle count.
import base64
import json
import math
import struct
import sys

out = sys.argv[1]
FLOAT = 5126

chunks = []
views = []
accessors = []


def add(data, fmt, count, kind, component, target=None, minmax=None):
    raw = struct.pack("<%d%s" % (len(data), fmt), *data)
    while len(b"".join(chunks)) % 4:
        chunks.append(b"\x00")
    offset = len(b"".join(chunks))
    chunks.append(raw)
    view = {"buffer": 0, "byteOffset": offset, "byteLength": len(raw)}
    if target is not None:
        view["target"] = target
    views.append(view)
    accessor = {"bufferView": len(views) - 1, "componentType": component, "count": count, "type": kind}
    if minmax is not None:
        accessor["min"], accessor["max"] = minmax
    accessors.append(accessor)
    return len(accessors) - 1


class Part:
    def __init__(self):
        self.positions = []
        self.normals = []
        self.uvs = []
        self.joints = []
        self.weights = []
        self.indices = []

    # chest is the weight of the Chest joint; the rest goes to Root.
    def vertex(self, position, normal, uv, chest):
        self.positions += position
        self.normals += normal
        self.uvs += uv
        self.joints += [1, 0, 0, 0]
        self.weights += [chest, 1.0 - chest, 0.0, 0.0]
        return len(self.positions) // 3 - 1

    def quad(self, a, b, c, d):
        self.indices += [a, b, c, a, c, d]

    def primitive(self, material):
        count = len(self.positions) // 3
        low = [min(self.positions[i::3]) for i in range(3)]
        high = [max(self.positions[i::3]) for i in range(3)]
        return {
            "attributes": {
                "POSITION": add(self.positions, "f", count, "VEC3", FLOAT, 34962, (low, high)),
                "NORMAL": add(self.normals, "f", count, "VEC3", FLOAT, 34962),
                "TEXCOORD_0": add(self.uvs, "f", count, "VEC2", FLOAT, 34962),
                "JOINTS_0": add(self.joints, "B", count, "VEC4", 5121, 34962),
                "WEIGHTS_0": add(self.weights, "f", count, "VEC4", FLOAT, 34962),
            },
            "indices": add(self.indices, "H", len(self.indices), "SCALAR", 5123, 34963),
            "material": material,
        }


def make_body():
    part = Part()
    half = 0.2
    height = 1.6
    faces = [
        ([1, 0, 0], [0, 0, -1], [0, 1, 0]), ([-1, 0, 0], [0, 0, 1], [0, 1, 0]),
        ([0, 0, 1], [1, 0, 0], [0, 1, 0]), ([0, 0, -1], [-1, 0, 0], [0, 1, 0]),
        ([0, 1, 0], [1, 0, 0], [0, 0, -1]), ([0, -1, 0], [1, 0, 0], [0, 0, 1]),
    ]
    for normal, u, v in faces:
        corners = []
        for s, t in [(-1, -1), (1, -1), (1, 1), (-1, 1)]:
            unit = [normal[i] + s * u[i] + t * v[i] for i in range(3)]
            y = (unit[1] + 1.0) * 0.5
            corners.append(part.vertex([unit[0] * half, y * height, unit[2] * half], normal, [(s + 1) / 2, (t + 1) / 2], y))
        part.quad(*corners)
    return part


# Hangs behind the body: 4 x 6 quads, the top row at shoulder height.
def make_cape():
    part = Part()
    columns, rows = 4, 6
    for row in range(rows + 1):
        for column in range(columns + 1):
            part.vertex([-0.3 + 0.6 * column / columns, 1.5 - 1.2 * row / rows, -0.25], [0, 0, -1],
                        [column / columns, row / rows], 1.0)
    for row in range(rows):
        for column in range(columns):
            a = row * (columns + 1) + column
            part.quad(a, a + 1, a + columns + 2, a + columns + 1)
    return part


# A cone around the body: 8 x 2 quads, the seam column repeated for the texture coordinates.
def make_skirt():
    part = Part()
    columns, rows = 8, 2
    for row in range(rows + 1):
        for column in range(columns + 1):
            angle = 2.0 * math.pi * column / columns
            radius = 0.3 + 0.1 * row
            part.vertex([radius * math.cos(angle), 0.9 - 0.3 * row, radius * math.sin(angle)],
                        [math.cos(angle), 0.0, math.sin(angle)], [column / columns, row / rows], 0.5)
    for row in range(rows):
        for column in range(columns):
            a = row * (columns + 1) + column
            part.quad(a, a + 1, a + columns + 2, a + columns + 1)
    return part


primitives = [make_body().primitive(0), make_cape().primitive(1), make_skirt().primitive(2)]
# Inverse bind matrices (column major): identity for the root, the inverse of the y = 1 translation for the chest.
inverse_bind = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1] + [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -1, 0, 1]
bind = add(inverse_bind, "f", 2, "MAT4", FLOAT)
buffer = b"".join(chunks)
gltf = {
    "asset": {"version": "2.0", "generator": "RocksExport golden"},
    "scene": 0,
    "scenes": [{"nodes": [0, 2]}],
    "nodes": [
        {"name": "Root", "children": [1]},
        {"name": "Chest", "translation": [0, 1, 0]},
        {"name": "SK_GoldenCloth", "mesh": 0, "skin": 0},
    ],
    "skins": [{"joints": [0, 1], "inverseBindMatrices": bind, "skeleton": 0}],
    "materials": [
        {"name": name, "doubleSided": True, "pbrMetallicRoughness": {"baseColorFactor": color}}
        for name, color in [("Body", [0.5, 0.5, 0.5, 1]), ("Cape", [0.7, 0.1, 0.1, 1]), ("Skirt", [0.1, 0.2, 0.7, 1])]
    ],
    "meshes": [{"name": "SK_GoldenCloth", "primitives": primitives}],
    "buffers": [{"byteLength": len(buffer), "uri": "data:application/octet-stream;base64," + base64.b64encode(buffer).decode("ascii")}],
    "bufferViews": views,
    "accessors": accessors,
}
with open(out, "w", encoding="utf-8") as f:
    json.dump(gltf, f, indent=1)
