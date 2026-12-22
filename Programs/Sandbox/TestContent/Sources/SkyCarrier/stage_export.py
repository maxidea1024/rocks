"""Exports each asset as its own GLB (one mesh per file, origin at zero, metres, tangents included).

Aircraft and rotors are never part of the carrier mesh: scenes place and animate them. Rotor files carry named material
slots but no images: scenes give the slots the materials imported with the carrier or the aircraft.
"""
import pathlib
import bmesh
import bpy

OUT = pathlib.Path(__file__).resolve().parent / "Export"


def clean(mesh):
    """Triangulates and drops slivers without area: they have no normal or tangent and only cost memory."""
    bm = bmesh.new(); bm.from_mesh(mesh)
    bmesh.ops.triangulate(bm, faces=bm.faces, quad_method="BEAUTY", ngon_method="EAR_CLIP")
    bmesh.ops.dissolve_degenerate(bm, edges=bm.edges, dist=1e-4)
    bmesh.ops.triangulate(bm, faces=[f for f in bm.faces if len(f.verts) > 3])
    flat = [f for f in bm.faces if f.calc_area() < 1e-8]
    bmesh.ops.delete(bm, geom=flat, context="FACES")
    bm.to_mesh(mesh); bm.free()
    if mesh.validate(verbose=True):
        print(mesh.name, "had invalid geometry, repaired")


def write(name, objects, images=True):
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
    clean(ob.data)
    plain = []                                           # the exporter reads texture x factor only without the grime node
    for m in ob.data.materials:
        worn = m.node_tree.nodes.get("Worn")
        if worn:
            sockets = [s for s in worn.inputs if s.type == "RGBA"]
            bsdf = next(n for n in m.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
            m.node_tree.links.new(sockets[0].links[0].from_socket, bsdf.inputs["Base Color"])
            plain.append((m, worn, bsdf))
    for o in bpy.context.view_layer.objects:
        o.select_set(o == ob)
    bpy.context.view_layer.objects.active = ob
    OUT.mkdir(exist_ok=True)
    path = OUT / f"{name}.glb"
    bpy.ops.export_scene.gltf(filepath=str(path), export_format="GLB", use_selection=True, export_apply=True, export_tangents=True,
                              export_image_format="AUTO" if images else "NONE", export_vertex_color="ACTIVE", export_all_vertex_colors=False,
                              export_yup=True, export_animations=False, export_cameras=False, export_lights=False)
    for m, worn, bsdf in plain:
        m.node_tree.links.new(next(s for s in worn.outputs if s.type == "RGBA"), bsdf.inputs["Base Color"])
    mesh = ob.data
    bpy.data.objects.remove(ob)
    bpy.data.meshes.remove(mesh)
    print(name, round(path.stat().st_size / 1e6, 1), "MB")


def steps():
    write("SM_SkyCarrier", list(bpy.data.collections["SkyCarrier"].objects)); yield
    for name in ("SM_LiftFan_Upper", "SM_LiftFan_Lower"):
        write(name, [bpy.data.objects[name]], images=False); yield
    write("SM_CarrierFighter", [bpy.data.objects["SM_CarrierFighter"]]); yield
    import stage_drones
    for name in stage_drones.ASSETS:
        write(name, [bpy.data.objects[name]], images=not name.endswith(("_Propeller", "_Rotor"))); yield
