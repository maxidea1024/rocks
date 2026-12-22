"""Exports each asset as its own GLB (one mesh per file, origin at zero, metres, tangents included).

Aircraft and rotors are never part of the carrier mesh: scenes place and animate them.
"""
import pathlib
import bpy

OUT = pathlib.Path(__file__).resolve().parent / "Export"


def write(name, objects):
    copies = []
    for o in objects:
        c = bpy.data.objects.new(name, o.data.copy())
        bpy.context.scene.collection.objects.link(c)
        copies.append(c)
    with bpy.context.temp_override(active_object=copies[0], object=copies[0], selected_objects=copies, selected_editable_objects=copies):
        if len(copies) > 1:
            bpy.ops.object.join()
    ob = copies[0]
    ob.data.name = name
    t = ob.modifiers.new("Triangulate", "TRIANGULATE")
    t.keep_custom_normals = True
    for o in bpy.context.view_layer.objects:
        o.select_set(o == ob)
    bpy.context.view_layer.objects.active = ob
    OUT.mkdir(exist_ok=True)
    path = OUT / f"{name}.glb"
    bpy.ops.export_scene.gltf(filepath=str(path), export_format="GLB", use_selection=True, export_apply=True, export_tangents=True,
                              export_yup=True, export_animations=False, export_cameras=False, export_lights=False)
    mesh = ob.data
    bpy.data.objects.remove(ob)
    bpy.data.meshes.remove(mesh)
    print(name, round(path.stat().st_size / 1e6, 1), "MB")


def steps():
    write("SM_SkyCarrier", list(bpy.data.collections["SkyCarrier"].objects)); yield
    for name in ("SM_LiftFan_Upper", "SM_LiftFan_Lower"):
        write(name, [bpy.data.objects[name]]); yield
    write("SM_CarrierFighter", [bpy.data.objects["SM_CarrierFighter"]]); yield
