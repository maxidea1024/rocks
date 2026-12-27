"""Moves the glass of an exported aircraft into a mesh of its own: Export/<aircraft>_Glass.glb.

Polyte draws a mesh only when every surface of it is opaque. Without its panes the airframe qualifies, and the panes stay an ordinary
translucent mesh at the same origin. The glTF exporter writes one primitive per material, so no vertex changes. stage_export.py calls this
for every aircraft; run it alone to split files that were exported before:
    python split_glass.py
"""
import array
import json
import pathlib
import struct

OUT = pathlib.Path(__file__).resolve().parent / "Export"
# Material slots that are see-through.
GLASS = ("CanopyGlass", "SmokedGlass", "HudGlass")
SUFFIX = "_Glass"
# Meshes of the same aircraft in another state: they have the panes of the first one.
SAME_PANES = {"SM_CarrierFighter_Flight": "SM_CarrierFighter", "SM_AssaultLifter_Body": "SM_AssaultLifter"}
GLAZED = ("SM_CarrierFighter", "SM_CarrierFighter_Flight", "SM_AssaultLifter", "SM_AssaultLifter_Body")


def read(path):
    data = path.read_bytes()
    size = struct.unpack("<I", data[12:16])[0]
    return json.loads(data[20:20 + size]), data[28 + size:]


def subset(document, blob, name, primitives):
    """A GLB of one mesh with only these primitives, their materials (in the order of the file) and their data."""
    kept = sorted({p["material"] for p in primitives})
    accessors, views, body, out = [], [], bytearray(), []

    def copy(index):
        accessor = dict(document["accessors"][index])
        view = dict(document["bufferViews"][accessor["bufferView"]])
        start = view.get("byteOffset", 0)
        data = blob[start:start + view["byteLength"]]
        body.extend(b"\0" * (-len(body) % 4))
        view.update(buffer=0, byteOffset=len(body))
        body.extend(data)
        accessor["bufferView"] = len(views)
        views.append(view)
        accessors.append(accessor)
        return len(accessors) - 1

    for p in primitives:
        out.append({**p, "attributes": {k: copy(v) for k, v in p["attributes"].items()}, "indices": copy(p["indices"]),
                    "material": kept.index(p["material"])})
    body.extend(b"\0" * (-len(body) % 4))
    made = {**document, "nodes": [{"mesh": 0, "name": name}], "materials": [document["materials"][m] for m in kept],
            "meshes": [{"name": name, "primitives": out}], "accessors": accessors, "bufferViews": views, "buffers": [{"byteLength": len(body)}]}
    text = json.dumps(made, separators=(",", ":")).encode("utf-8")
    text += b" " * (-len(text) % 4)
    return b"".join((struct.pack("<III", 0x46546C67, 2, 28 + len(text) + len(body)), struct.pack("<II", len(text), 0x4E4F534A), text,
                     struct.pack("<II", len(body), 0x004E4942), bytes(body)))


def shape(document, blob):
    """The data of the panes without their vertex colours."""
    def data(index):
        view = document["bufferViews"][document["accessors"][index]["bufferView"]]
        return blob[view.get("byteOffset", 0):view.get("byteOffset", 0) + view["byteLength"]]

    panes = [p for p in document["meshes"][0]["primitives"] if document["materials"][p["material"]]["name"] in GLASS]
    return [(document["materials"][p["material"]]["name"], data(p["indices"]), {k: data(v) for k, v in p["attributes"].items() if k != "COLOR_0"})
            for p in panes]


def same_shape(ours, theirs):
    """Equal up to rounding: the exporter computes the tangents of every mesh anew, and their last digits depend on the other faces."""
    def close(a, b):
        return len(a) == len(b) and all(abs(x - y) < 1e-3 for x, y in zip(array.array("f", a), array.array("f", b)))
    return len(ours) == len(theirs) and all(
        a[:2] == b[:2] and a[2].keys() == b[2].keys() and all(close(v, b[2][k]) for k, v in a[2].items()) for a, b in zip(ours, theirs))


def split(name):
    path = OUT / f"{name}.glb"
    document, blob = read(path)
    if len(document["meshes"]) != 1 or len(document["nodes"]) != 1 or set(document["nodes"][0]) - {"mesh", "name"}:
        raise RuntimeError(f"{name}: expected one mesh at the origin")
    primitives = document["meshes"][0]["primitives"]
    slot = lambda p: document["materials"][p["material"]]["name"]
    panes = [p for p in primitives if slot(p) in GLASS]
    if not panes:
        return
    panes_name = SAME_PANES.get(name, name) + SUFFIX
    target = OUT / f"{panes_name}.glb"
    if name in SAME_PANES:                               # wear is baked per mesh into the vertex colours, no glass reads them
        if not same_shape(shape(*read(target)), shape(document, blob)):
            raise RuntimeError(f"{name}: its panes differ from {target.name}, export {SAME_PANES[name]} first")
    else:
        target.write_bytes(subset(document, blob, panes_name, panes))
    path.write_bytes(subset(document, blob, name, [p for p in primitives if slot(p) not in GLASS]))
    print(name, "glass:", ", ".join(slot(p) for p in panes), "->", target.name)


if __name__ == "__main__":
    for aircraft in GLAZED:
        split(aircraft)
