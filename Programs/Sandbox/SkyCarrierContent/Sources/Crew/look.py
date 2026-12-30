# -b -P look.py -- role out samples size t:yaw,dist,z,lens ... : Cycles stills of the exported GLB with the final sheets, one sided as the engine draws it
import bpy,sys,math,os
from mathutils import Vector
a=sys.argv[sys.argv.index('--')+1:]; role,out,smp,sz=a[0],a[1],int(a[2]),int(a[3]); H=os.environ['CREW_WORK']; D=os.path.dirname(os.path.dirname(os.path.abspath(__file__)))+'/'
for o in list(bpy.data.objects): bpy.data.objects.remove(o)
bpy.ops.import_scene.gltf(filepath=D+'Export/SK_CarrierCrew.glb'); O=bpy.data.objects; rig=next(o for o in O if o.type=='ARMATURE'); body=next(o for o in O if o.type=='MESH' and len(o.data.vertices)>1e5); sc=bpy.context.scene; sc.render.fps=30
for t in rig.animation_data.nla_tracks: t.mute=True
act=bpy.data.actions['Crew_'+role]; rig.animation_data.action=act; rig.animation_data.action_slot=act.slots[0]; k=act.frame_range[1]/62.0667
for m in body.data.materials:
    s=m.name[4:].split('.')[0]; t=m.node_tree; N,L=t.nodes,t.links; b=N['Principled BSDF']; oo=next(n for n in N if n.type=='OUTPUT_MATERIAL')
    def tex(p,cs): q=N.new('ShaderNodeTexImage'); q.image=bpy.data.images.load(f'{D}Textures/T_Crew{s}_{p}.png'); q.image.colorspace_settings.name=cs; return q
    L.new(tex(role+'_BaseColor','sRGB').outputs[0],b.inputs['Base Color']); e=N.new('ShaderNodeSeparateColor'); L.new(tex('ORM','Non-Color').outputs[0],e.inputs[0]); L.new(e.outputs[1],b.inputs['Roughness']); L.new(e.outputs[2],b.inputs['Metallic']); n=N.new('ShaderNodeNormalMap'); L.new(tex('Normal','Non-Color').outputs[0],n.inputs['Color']); L.new(n.outputs[0],b.inputs['Normal'])
    g=N.new('ShaderNodeNewGeometry'); tr=N.new('ShaderNodeBsdfTransparent'); mx=N.new('ShaderNodeMixShader'); L.new(g.outputs['Backfacing'],mx.inputs[0]); L.new(b.outputs[0],mx.inputs[1]); L.new(tr.outputs[0],mx.inputs[2]); L.new(mx.outputs[0],oo.inputs[0])
cam=O.new('cam',bpy.data.cameras.new('cam')); sc.collection.objects.link(cam); sc.camera=cam; sun=O.new('sun',bpy.data.lights.new('sun','SUN')); sun.data.energy=4.2; sun.data.angle=.03; sun.rotation_euler=(math.radians(46),0,math.radians(38)); sc.collection.objects.link(sun)
w=bpy.data.worlds.new('w'); sc.world=w; w.use_nodes=True; w.node_tree.nodes['Background'].inputs[0].default_value=(.36,.45,.60,1)
bpy.ops.mesh.primitive_plane_add(size=60,location=(0,0,-.032)); m=bpy.data.materials.new('Deck'); m.use_nodes=True; m.node_tree.nodes['Principled BSDF'].inputs[0].default_value=(.035,.038,.042,1); bpy.context.object.data.materials.append(m)
sc.render.engine='CYCLES'; sc.cycles.samples=smp; sc.cycles.use_denoising=True; sc.render.threads_mode='FIXED'; sc.render.threads=4; sc.render.resolution_x=sc.render.resolution_y=sz; sc.render.resolution_percentage=100; sc.view_settings.view_transform='AgX'; sc.view_settings.look='AgX - Medium High Contrast'
for i,v in enumerate(a[4:]):
    t,c=v.split(':'); yaw,d,z,lens=map(float,c.split(',')); sc.frame_set(round(float(t)*k)); p=rig.matrix_world@rig.pose.bones['Chest'].head; c=Vector((p.x,p.y,z)); r=math.radians(yaw); cam.data.lens=lens; cam.location=c+Vector((math.sin(r)*d,-math.cos(r)*d,.1)); cam.rotation_euler=(c-cam.location).to_track_quat('-Z','Y').to_euler(); sc.render.filepath=f'{H}/{out}_{i:02d}.png'; bpy.ops.render.render(write_still=True)
print('LOOK done',role,act.frame_range[:])
