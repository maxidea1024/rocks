# -b crew7c.blend -P join.py -- : one skinned mesh with two material slots, actions kept -> crew8.blend
import bpy,sys,os,numpy as np
H=os.environ['CREW_WORK']; O=bpy.data.objects; rig=O['Rig']
CL=('Jersey','Trousers','Vest','Pockets','Piping','Gaiter','Gloves','GloveStraps','Webbing','Belt','Tape','TrouserSeams','GoggleStrap')
mats=[bpy.data.materials.new('CrewCloth'),bpy.data.materials.new('CrewGear')]; ob=sorted(rig.children,key=lambda o:o.name)
for o in ob:
    o.data.materials.clear(); [o.data.materials.append(m) for m in mats]; o.data.polygons.foreach_set('material_index',np.full(len(o.data.polygons),0 if o.name in CL else 1,np.int32)); o.data.uv_layers.active.name='UVMap'; o.data.polygons.foreach_set('use_smooth',np.ones(len(o.data.polygons),bool))
    for m in [m for m in o.modifiers if m.type!='ARMATURE']: raise SystemExit('Error modifier '+o.name+m.type)
bpy.ops.object.select_all(action='DESELECT'); [o.select_set(True) for o in ob]; bpy.context.view_layer.objects.active=O['Jersey']; bpy.ops.object.join(); c=bpy.context.object; c.name=c.data.name='CarrierCrew'
bm=__import__('bmesh').new(); bm.from_mesh(c.data); __import__('bmesh').ops.triangulate(bm,faces=bm.faces[:]); dead=[f for f in bm.faces if f.calc_area()<1e-10]; print('slivers',len(dead)); __import__('bmesh').ops.delete(bm,geom=dead,context='FACES'); bm.to_mesh(c.data); bm.free()
for a in ('org','rest','cut'):
    if a in c.data.attributes: c.data.attributes.remove(c.data.attributes[a])
for m in mats:
    m.use_nodes=True; t=m.node_tree; N,L=t.nodes,t.links; b=N['Principled BSDF']; s=m.name[4:]
    def tex(p,cs): q=N.new('ShaderNodeTexImage'); q.name=p; q.image=bpy.data.images.load(f'{H}/tex/{s}_{p}.png'); q.image.colorspace_settings.name=cs; return q
    q=tex('shooter','sRGB'); L.new(q.outputs[0],b.inputs['Base Color']); q.label='BC'; q=tex('orm','Non-Color'); e=N.new('ShaderNodeSeparateColor'); L.new(q.outputs[0],e.inputs[0]); L.new(e.outputs[1],b.inputs['Roughness']); L.new(e.outputs[2],b.inputs['Metallic']); q=tex('normal','Non-Color'); n=N.new('ShaderNodeNormalMap'); L.new(q.outputs[0],n.inputs['Color']); L.new(n.outputs[0],b.inputs['Normal'])
w=[len(v.groups) for v in c.data.vertices]; print('verts',len(c.data.vertices),'tris',len(c.data.polygons),'influences',max(w),'none',w.count(0),'groups',len(c.vertex_groups),'bones',len(rig.data.bones))
bpy.ops.wm.save_as_mainfile(filepath=H+'/'+(sys.argv[-1] if sys.argv[-1].endswith('.blend') else 'crew8.blend'))
