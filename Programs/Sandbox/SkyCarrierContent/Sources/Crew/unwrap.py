# -b crew6a.blend -P unwrap.py -- . : meshes as exported (thin hems applied), one UV sheet for cloth and one for gear, saves crew7.blend
import bpy,bmesh,sys,os,time,math,numpy as np
H=os.environ['CREW_WORK']; O=bpy.data.objects; sc=bpy.context.scene; t0=time.time()
def log(*a): print('UV',round(time.time()-t0,1),*a,flush=True)
CLOTH=dict(Jersey=1,Trousers=1,Vest=1,Pockets=1.1,Piping=.55,Gaiter=1,Gloves=1.25,GloveStraps=1,Webbing=.8,Belt=.5,Tape=1.2,TrouserSeams=.7,GoggleStrap=1)
GEAR=dict(Cap=.7,ShellFront=1.25,ShellBack=1.15,Rims=.8,Rivets=.8,EarCups=1.1,EarCushions=1,GoggleFrame=1.4,GoggleLens=1.2,Boots=1,Soles=.6,Laces=.7,BootSeams=.5,Radio=.8,Comms=.7,Snaps=1,Buckle=1,Skin=.6)
bpy.data.objects.remove(O['BodyCollide']); bpy.data.objects.remove(O['Stencil'])
rig=O['Rig']; rig.animation_data.action=None
for pb in rig.pose.bones: pb.matrix_basis.identity()
def sel(*o): bpy.ops.object.select_all(action='DESELECT'); [x.select_set(True) for x in o]; bpy.context.view_layer.objects.active=o[0]
# the cloth shells: outside only, with a turned hem of 14 mm at every open edge
for n in ('Jersey','Trousers'):
    o=O[n]
    for m in [m for m in o.modifiers if m.type in('SOLIDIFY','SUBSURF')]: o.modifiers.remove(m)
    bm=bmesh.new(); bm.from_mesh(o.data); far={v:0. for e in bm.edges if e.is_boundary for v in e.verts}; q=list(far)
    while q:
        nx=[]
        for v in q:
            for e in v.link_edges:
                w=e.other_vert(v); d=far[v]+e.calc_length()
                if d<.014 and d<far.get(w,9): far[w]=d; nx.append(w)
        q=nx
    bm.verts.index_update(); hem=sorted((v.index,far[v]) for v in far); bm.free(); nv=len(o.data.vertices); np0=len(o.data.polygons)
    s=o.modifiers.new('t','SOLIDIFY'); s.thickness=.0018; s.offset=1; sel(o); bpy.ops.object.modifier_move_to_index(modifier='t',index=0); bpy.ops.object.modifier_apply(modifier='t')
    # the copy of the surface behind the original keeps only the hem
    bm=bmesh.new(); bm.from_mesh(o.data); bm.verts.ensure_lookup_table(); bm.normal_update(); keep={i for i,_ in hem}; b0=bm.verts[0].co; dead=[]
    # with offset 1 the solidify copy is the outer one, and the original vertices are the inside
    for v in bm.verts:
        if v.index<nv and v.index not in keep: dead.append(v)
    ins=[v for v in bm.verts if v.index<nv]; log(n,'verts',nv,len(bm.verts),'hem',len(keep)); bmesh.ops.delete(bm,geom=dead,context='VERTS'); bm.to_mesh(o.data); bm.free()
# skin: only what shows between the gaiter and the shell
sk=O['Skin']; d=sk.modifiers.new('d','DECIMATE'); d.ratio=.25; sel(sk); bpy.ops.object.modifier_move_to_index(modifier='d',index=0); bpy.ops.object.modifier_apply(modifier='d')
def uvs(me): a=np.empty(len(me.loops)*2,np.float32); me.uv_layers.active.data.foreach_get('uv',a); return a.reshape(-1,2).astype(float)
def tri(me):
    me.calc_loop_triangles(); n=len(me.loop_triangles); l=np.empty(n*3,np.int32); me.loop_triangles.foreach_get('loops',l); ar=np.empty(n,np.float32); me.loop_triangles.foreach_get('area',ar); u=uvs(me)[l.reshape(-1,3)]; e1,e2=u[:,1]-u[:,0],u[:,2]-u[:,0]; return ar.astype(float),(e1[:,0]*e2[:,1]-e1[:,1]*e2[:,0])/2
def unwrap(o,why): log(o.name,'smart',why); sel(o); bpy.ops.object.mode_set(mode='EDIT'); bpy.ops.mesh.select_all(action='SELECT'); bpy.ops.uv.smart_project(angle_limit=math.radians(88 if o.name in ('Vest','Pockets','Gaiter','Piping','Boots','Cap') else 70),island_margin=0,area_weight=.6); bpy.ops.object.mode_set(mode='OBJECT')
def islands(me):
    """label per loop of its UV island: faces that share a vertex with the same UV."""
    n=len(me.loops); vi=np.empty(n,np.int32); me.loops.foreach_get('vertex_index',vi); u=np.round(uvs(me)*65536).astype(np.int64); key=vi.astype(np.int64)*(1<<40)+(u[:,0]&0xfffff)*(1<<20)+(u[:,1]&0xfffff); _,k=np.unique(key,return_inverse=True); f=np.empty(n,np.int32); s=np.empty(len(me.polygons),np.int32); c=s.copy(); me.polygons.foreach_get('loop_start',s); me.polygons.foreach_get('loop_total',c); f=np.repeat(np.arange(len(s)),c)
    lab=np.arange(len(s))
    while True:
        m=np.full(k.max()+1,1<<30); np.minimum.at(m,k,lab[f]); nl=lab.copy(); np.minimum.at(nl,f,m[k]); nl=nl[nl]
        if (nl==lab).all(): break
        lab=nl
    return np.unique(lab,return_inverse=True)[1][f]
for names in (CLOTH,GEAR):
    for n in names:
        o=O[n]; me=o.data
        if not me.uv_layers: me.uv_layers.new(name='UVMap'); unwrap(o,'none')
        else:
            a,u=tri(me); r=np.abs(u)/np.maximum(a,1e-12); med=np.median(r); bad=a[(r<med*.12)|(r>med*8)|(med<1e-9)].sum()/a.sum()
            if bad>.04 or n in ('Vest','Piping','Radio','Comms','Laces','BootSeams','TrouserSeams','Rims','EarCups'): unwrap(o,round(bad,3))
            else: log(n,'keeps body uv, bad',round(bad,4))
for sheet,names in (('Cloth',CLOTH),('Gear',GEAR)):
    ob=[O[n] for n in names]; tot=0
    for o in ob:                                # every island to the same texel density, times the weight of the part
        me=o.data; lab=islands(me); u=uvs(me); a,ua=tri(me); l=np.empty(len(me.loop_triangles)*3,np.int32); me.loop_triangles.foreach_get('loops',l); il=lab[l[::3]]; n=lab.max()+1; A=np.bincount(il,a,n); U=np.bincount(il,np.abs(ua),n); s=np.sqrt(np.maximum(A,1e-10)/np.maximum(U,1e-14))*names[o.name]
        c=np.stack([np.bincount(lab,u[:,i],n)/np.bincount(lab,minlength=n) for i in (0,1)],1); u=(u-c[lab])*s[lab][:,None]*.25; me.uv_layers.active.data.foreach_set('uv',u.astype(np.float32).ravel()); tot+=(A*names[o.name]**2).sum(); log(sheet,o.name,'islands',n,'area',round(A.sum(),3))
    sel(*ob); bpy.ops.object.mode_set(mode='EDIT'); bpy.ops.mesh.select_all(action='SELECT'); bpy.ops.uv.select_all(action='SELECT')
    bpy.ops.uv.pack_islands(udim_source='CLOSEST_UDIM',rotate=True,rotate_method='ANY' if sheet=='Gear' else 'CARDINAL',scale=True,margin_method='FRACTION',margin=6/4096 if sheet=='Cloth' else 5/2048,shape_method='CONCAVE'); bpy.ops.object.mode_set(mode='OBJECT')
    cov=0
    for o in ob: a,u=tri(o.data); cov+=np.abs(u).sum(); lo,hi=uvs(o.data).min(0),uvs(o.data).max(0); assert lo.min()>=-1e-4 and hi.max()<=1.0001,(o.name,lo,hi)
    log(sheet,'coverage',round(cov,3),'texels per mm',round(math.sqrt(cov/tot)*(4096 if sheet=='Cloth' else 2048)/1000,2))
for o in rig.children:
    v=np.empty(len(o.data.vertices)*3,np.float32); o.data.vertices.foreach_get('co',v); o.data.attributes.new('rest','FLOAT_VECTOR','POINT').data.foreach_set('vector',v)
bpy.ops.wm.save_as_mainfile(filepath=H+'/crew7.blend'); log('SAVED')
