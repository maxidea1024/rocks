#!/usr/bin/env python3
"""Builds the engine content of the lighting room: /Game/LightingRoom in the project of the sky carrier demo
(Docs/Design/LightingRoom.ko.md).

Usage:   python make_room_content.py [--only=<text>]     (--only reruns the steps whose path has the text)
Needs:   numpy, Pillow, Textures/ (make_room_textures.py), Export/ (Blender: export_room.py), RocksCommandlet.
"""
import ast
import pathlib
import sys

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import make_carrier_content as carrier  # noqa: E402
from make_showcase import Graph, asset_id  # noqa: E402

ROOT = carrier.ROOT = "/Game/LightingRoom"
FOLDER = HERE.relative_to(carrier.REPO).as_posix()
MASKS = ["--compressionSettings=Masks", "--srgb=false"]
TEXTURES = {"T_RoomScreen": ("T_Screen", []), "T_RoomLabel": ("T_Label", []), "T_RoomSmudge": ("T_Smudge", MASKS)}


def table(name):
    """A table of room_lib.py. That module needs Blender, so the table is read from its source."""
    for node in ast.parse((HERE / "room_lib.py").read_text(encoding="utf-8")).body:
        if isinstance(node, ast.Assign) and getattr(node.targets[0], "id", "") == name:
            return ast.literal_eval(node.value)
    sys.exit(f"make_room_content.py: room_lib.py has no {name} table")


SMUDGE_TILE, WORN = table("SMUDGE_TILE"), table("WORN")


def m_plain(g):
    """The texture coordinate is in metres (carrier_lib.Part.build). room_lib.material makes the same surface in Blender."""
    marks = g.texture("T_RoomSmudge", g.mul(g.uv(), 1 / SMUDGE_TILE), "Masks"); broad = g.texture("T_RoomSmudge", g.mul(g.uv(), .31 / SMUDGE_TILE), "Masks")
    worn = g.scalar_param("Worn", 0.5); rough = g.scalar_param("Roughness", 0.3)
    dull = g.mul(worn, g.add_(g.mul(marks["R"], .11), g.mul(g.mul(broad["B"], marks["G"]), .05)))
    tint = g.mul(g.vector_param("Tint", (0.5, 0.5, 0.5)), g.sub(1.0, g.mul(worn, g.mul(broad["B"], .05))))
    g.surface("DefaultLit", BaseColor=tint, Metallic=g.scalar_param("Metallic", 0.0), Roughness=g.saturate(g.add_(rough, dull)), Specular=0.5,
              EmissiveColor=g.mul(g.vector_param("Emissive", (0.0, 0.0, 0.0)), g.scalar_param("Luminance", 0.0)))
    return "painted panels, steel and lights: colour, wiping marks in the gloss, luminance", {}


def m_label(g):
    g.surface("DefaultLit", BaseColor=g.texture("T_RoomLabel", g.uv(), "Color")["RGB"], Metallic=0.0, Roughness=0.4, Specular=0.5)
    return "stickers", {}


def m_screen(g):
    g.surface("DefaultLit", BaseColor=(0.01, 0.01, 0.012), Metallic=0.0, Roughness=0.10, Specular=0.5,
              EmissiveColor=g.mul(g.texture("T_RoomScreen", g.uv(), "Color")["RGB"], g.scalar_param("Luminance", 170.0)))
    return "displays behind glass", {}


PARENTS = {"M_RoomPlain": m_plain, "M_RoomLabel": m_label, "M_RoomScreen": m_screen}
WHOLE = {"Label": "M_RoomLabel", "Screen": "M_RoomScreen"}


def main():
    if unknown := [a for a in sys.argv[1:] if not a.startswith("--only=")]:
        sys.exit(f"make_room_content.py: unknown option {unknown[0]}\n{__doc__}")
    only = next((a.removeprefix("--only=") for a in sys.argv[1:]), ""); wanted = lambda path: only in path; run = carrier.run

    def fresh(path):
        folder, name = (carrier.PROJECT / "Content" / path.removeprefix("/Game/")).parent, path.rsplit("/", 1)[1]
        for old in (*folder.glob(name + ".rasset"), *folder.glob(name + "_Material_*.rasset")):
            old.unlink()

    for name, (source, options) in TEXTURES.items():
        path = f"{ROOT}/Textures/{name}"
        if wanted(path):
            fresh(path); run(["asset-import", path, f"{FOLDER}/Textures/{source}.png", f"--asset-id={asset_id(name)}", *options])
    (HERE / "Materials").mkdir(exist_ok=True)
    for name, build in PARENTS.items():
        g = Graph(name); comment, properties = build(g)
        (HERE / "Materials" / f"{name}.rmaterial").write_text(g.document("Lighting room: " + comment, properties), encoding="utf-8", newline="\n")
        path = f"{ROOT}/Materials/{name}"
        if wanted(path):
            fresh(path); run(["asset-import", path, f"{FOLDER}/Materials/{name}.rmaterial", f"--asset-id={asset_id(name)}"])
    instance_of = {}
    for slot, (_, _, tint, metallic, roughness, emissive, nits) in table("MATERIALS").items():
        name = instance_of[slot] = WHOLE.get(slot, f"MI_Room{slot}"); path = f"{ROOT}/Materials/{name}"
        if slot in WHOLE or not wanted(path):
            continue
        fresh(path)
        run(carrier.instance(name, "M_RoomPlain", {"Metallic": metallic, "Roughness": roughness, "Worn": WORN.get(slot, 0.0), "Luminance": nits},
                             {"Tint": tint, "Emissive": emissive or (0, 0, 0)}, {}))
    for glb in sorted((HERE / "Export").glob("SM_Room_*.glb")):
        path = f"{ROOT}/Meshes/{glb.stem}"
        if not wanted(path):
            continue
        fresh(path); made = run(["asset-import", path, glb.relative_to(carrier.REPO).as_posix(), f"--asset-id={asset_id(glb.stem)}"])
        run(["asset-set", path, *[f"materialSlots[{i}].material={ROOT}/Materials/{instance_of[s]}" for i, s in enumerate(carrier.slots(glb))], *carrier.MESH_SETTINGS,
             *carrier.POLYTE_SETTINGS])                         # every material of the room is opaque
        for line in made.splitlines():                              # the importer's own flat materials are not used
            if ": output Material_" in line:
                run(["asset-delete", line.split()[3]])
        print(glb.stem)


if __name__ == "__main__":
    main()
