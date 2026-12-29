# drapes the jersey and the trousers in an easy stance and carries the folds back to the rest pose
import os,bpy,sys,time,runpy,math
import numpy as np
from mathutils import Vector as V,Matrix
OUT=os.environ['CREW_WORK']; O=bpy.data.objects; sc=bpy.context.scene; G=np.load(OUT+'/pre6.npz'); F=62; rig=O['Rig']; PB=rig.pose.bones; ONE=sys.argv[sys.argv.index('--')+1]; key={ONE:{'Trousers':'tr','Jersey':'je'}[ONE]}   # one garment a run: they never touch
ns=runpy.run_path(os.path.join(os.path.dirname(os.path.abspath(__file__)),'pose.py')); ns_=ns
def keys(f):
    for b in PB: b.rotation_mode='QUATERNION'; b.keyframe_insert('rotation_quaternion',frame=f); b.keyframe_insert('location',frame=f)
keys(1)
# the stance they stand in most, level and facing ahead: a stride or a turned hip would leave its folds winding round the seat for good
ns['trunk']((0,2,0),(0,-.012,.905),(0,2,0),(0,3,0),(0,3,0),(0,2,0),(0,0,0)); ns['leg']('L',(.180,-.035,.085),(.25,-1,0)); ns['foot']('L',12); ns['leg']('R',(-.180,.065,.085),(-.25,-1,0)); ns['foot']('R',-14)
for s,x in (('L',1),('R',-1)): ns['clav'](s,4,2); c=ns['head']('UpperArm_'+s); ns['arm'](s,c+V((.27*x,-.20,-.36)),(.6*x,.8,0))
keys(18)
sc.frame_start=1; sc.frame_end=F; sc.frame_set(1)
def col(o,th): o.modifiers.new('c','COLLISION'); o.collision.thickness_outer=th; o.collision.cloth_friction=8
lt=O['BodyCollide']; print('BODY',[m.type for m in lt.modifiers],len(lt.data.vertices)); col(lt,.003); col(O['Boots'],.003)
for n in list(O.keys()):
    if n not in ('Rig','BodyCollide','Boots',ONE): bpy.data.objects.remove(O[n])
for n,(sh,bend) in {'Trousers':(-.012,1.2),'Jersey':(-.085,.14)}.items():
    if n!=ONE: continue
    o=O[n]; o.modifiers.clear(); a=G[key[n]]; assert len(a)==len(o.data.vertices)*3; o.data.vertices.foreach_set('co',a); o.data.update(); g=o.vertex_groups.new(name='pin')
    for i,w in enumerate(G[key[n]+'pin']):
        if w>0: g.add([i],float(w),'REPLACE')
    m=o.modifiers.new('Armature','ARMATURE'); m.object=rig; m=o.modifiers.new('Cloth','CLOTH'); s=m.settings; s.quality=7; s.mass=.32; s.air_damping=2; s.vertex_group_mass='pin'; s.pin_stiffness=1; s.tension_stiffness=s.compression_stiffness=22; s.shear_stiffness=9; s.bending_stiffness=bend; s.bending_damping=.6; s.tension_damping=s.compression_damping=s.shear_damping=6; s.shrink_min=sh
    c=m.collision_settings; c.use_collision=True; c.distance_min=.004; c.collision_quality=3; c.use_self_collision=True; c.self_distance_min=.0022; c.self_friction=4; m.point_cache.frame_start=1; m.point_cache.frame_end=F
t=time.time()
for f in range(1,F+1): sc.frame_set(f)
print('SIMP',round(time.time()-t,1)); dg=bpy.context.evaluated_depsgraph_get(); r={}
S={b.name:np.array(b.matrix@b.bone.matrix_local.inverted()) for b in PB}
for n,k in key.items():
    o=O[n]; e=o.evaluated_get(dg).data; a=np.empty(len(e.vertices)*3,np.float32); e.vertices.foreach_get('co',a); P=a.reshape(-1,3).astype(float); names={g.index:g.name for g in o.vertex_groups}; M=np.zeros((len(P),4,4))
    for v in o.data.vertices:
        w=[(names[g.group],g.weight) for g in v.groups if names[g.group]!='pin']; q=sum(x[1] for x in w)
        for b,x in w: M[v.index]+=S[b]*(x/q)
    H=np.concatenate([P,np.ones((len(P),1))],1); R=np.linalg.solve(M,H[:,:,None])[:,:3,0]; d=np.linalg.norm(R-G[k].reshape(-1,3),axis=1); print('BACK',n,'moved mean %.4f p99 %.4f max %.4f'%(d.mean(),np.percentile(d,99),d.max()),'bad',int(np.isnan(R).sum())); r[k]=R.astype(np.float32).ravel()
np.savez(OUT+f'/sim6_{key[ONE]}.npz',**r)
