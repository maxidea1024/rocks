"""Exports each asset as its own GLB (one mesh per file, origin at zero, metres, tangents included).

Aircraft and rotors are never part of the carrier mesh: scenes place and animate them. The files carry named material
slots but no images: make_carrier_content.py imports every texture once and gives the slots engine material instances.
"""
import pathlib
import bmesh
import bpy

import split_glass
import split_ship

OUT = pathlib.Path(__file__).resolve().parent / "Export"
# Aircraft in flight have their landing gear up: every loose part that reaches below this height (metres) is gear.
GEAR_BELOW = {"SM_CarrierFighter_Flight": 1.01, "SM_ReconDrone_Flight": .60}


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


def raise_gear(mesh, height):
    """Drops the loose parts that reach below height (wheels, legs, open doors)."""
    bm = bmesh.new(); bm.from_mesh(mesh); bm.verts.ensure_lookup_table()
    seen, gear, parts = set(), [], 0
    for start in bm.verts:
        if start in seen:
            continue
        seen.add(start); part, queue = [start], [start]
        while queue:
            for e in queue.pop().link_edges:
                for v in e.verts:
                    if v not in seen:
                        seen.add(v); part.append(v); queue.append(v)
        if min(v.co.z for v in part) < height:
            gear += part; parts += 1
    share = len(gear) / len(bm.verts)
    bmesh.ops.delete(bm, geom=gear, context="VERTS"); bm.to_mesh(mesh); bm.free()
    print(mesh.name, "gear up:", parts, "parts,", round(share * 100, 1), "% of the vertices")
    if not 0 < share < .5:
        raise RuntimeError(f"{mesh.name}: the gear height {height} matches no gear or the airframe itself")


def write(name, objects, gear_below=None):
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
    if gear_below is not None:
        raise_gear(ob.data, gear_below)
    clean(ob.data)
    plain = []                                           # the exporter reads texture x factor only without the grime node
    for m in ob.data.materials:
        worn = m.node_tree.nodes.get("Worn")
        if worn:
            sockets = [s for s in worn.inputs if s.type == "RGBA"]
            bsdf = next(n for n in m.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
            m.node_tree.links.new(sockets[0].links[0].from_socket, bsdf.inputs["Base Color"])
            plain.append((m, worn, bsdf))
    bpy.context.view_layer.update()                      # or the copies cannot be selected yet
    for o in bpy.context.view_layer.objects:
        o.select_set(o == ob)
    bpy.context.view_layer.objects.active = ob
    OUT.mkdir(exist_ok=True)
    path = OUT / f"{name}.glb"
    bpy.ops.export_scene.gltf(filepath=str(path), export_format="GLB", use_selection=True, export_apply=True, export_tangents=True,
                              export_image_format="NONE", export_vertex_color="ACTIVE", export_all_vertex_colors=False,
                              export_yup=True, export_animations=False, export_cameras=False, export_lights=False)
    for m, worn, bsdf in plain:
        m.node_tree.links.new(next(s for s in worn.outputs if s.type == "RGBA"), bsdf.inputs["Base Color"])
    if path.stat().st_size < 1000:
        raise RuntimeError(f"{name} was exported without a mesh")
    mesh = ob.data
    bpy.data.objects.remove(ob)
    bpy.data.meshes.remove(mesh)
    print(name, round(path.stat().st_size / 1e6, 1), "MB")
    if name in split_glass.GLAZED:
        split_glass.split(name)
    if name == split_ship.SOURCE:
        split_ship.split()


def steps():
    write("SM_SkyCarrier", list(bpy.data.collections["SkyCarrier"].objects)); yield
    for name in ("SM_LiftFan_Upper", "SM_LiftFan_Lower", "SM_CarrierTurret", "SM_CarrierTurret_Guns"):
        write(name, [bpy.data.objects[name]]); yield
    yield from aircraft_steps()
    yield from tunnel_steps()


def aircraft_steps():
    import stage_drones
    import stage_fighter
    import stage_lifter
    for name in [*stage_fighter.assets(), *stage_drones.ASSETS, *stage_lifter.assets()]:
        write(name, [bpy.data.objects[name]], GEAR_BELOW.get(name)); yield
    write("SM_ReconDrone_Flight", [bpy.data.objects["SM_ReconDrone"]], GEAR_BELOW["SM_ReconDrone_Flight"]); yield


def tunnel_steps():
    for part in list(bpy.data.collections["Tunnel"].objects):
        write(part.name, [part]); yield
