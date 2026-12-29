# skeleton, skin weights, saves crew6r.blend
import os,bpy,bmesh,sys,math
import numpy as np
from mathutils import Vector,Matrix
from mathutils.kdtree import KDTree
from mathutils.bvhtree import BVHTree
OUT=os.environ['CREW_WORK']; bpy.ops.wm.open_mainfile(filepath=OUT+'/crew6.blend'); sc=bpy.context.scene; O=bpy.data.objects
clamp=lambda t:max(0.,min(1.,t)); ss=lambda a,b,x:(lambda t:t*t*(3-2*t))(clamp((x-a)/(b-a))); V=Vector
skin=O['Skin']
# finger centre lines, walking inwards from the measured tips
bm=bmesh.new(); bm.from_mesh(skin.data); kd=KDTree(len(bm.verts)); [kd.insert(v.co,v.index) for v in bm.verts]; kd.balance(); bm.verts.ensure_lookup_table()
import heapq
def line(tip,far):
    s=bm.verts[kd.find(tip)[1]]; D={s:0.}; h=[(0.,s.index)]; bk={}
    while h:
        d,i=heapq.heappop(h); v=bm.verts[i]
        if d>D[v]: continue
        bk.setdefault(int(d/.004),[]).append(v.co)
        for e in v.link_edges:
            w=e.other_vert(v); n=d+e.calc_length()
            if n<far and n<D.get(w,9): D[w]=n; heapq.heappush(h,(n,w.index))
    return [(k*.004,sum(c,V())/len(c),max((x-sum(c,V())/len(c)).length for x in c)) for k,c in sorted(bk.items())]
TIPS={'Thumb':(.3679,-.1785,.8059),'Index':(.4182,-.1707,.7424),'Middle':(.4332,-.1472,.7187),'Ring':(.4277,-.1156,.7133),'Pinky':(.4259,-.0648,.7207)}
LEN={'Thumb':(.028,.060,.105),'Index':(.025,.050,.092),'Middle':(.026,.054,.098),'Ring':(.026,.052,.094),'Pinky':(.022,.042,.078)}
FJ={}
for n,t in TIPS.items():
    l=line(V(t),.115); at=lambda d:min(l,key=lambda q:abs(q[0]-d))[1]; a,b,c=LEN[n]; tip=V(t); j1,j2=at(a),at(b); far=[q for q in l if q[2]<.016 and q[0]<c]; j3=far[-1][1]; d=(j3-j2).normalized() if (j3-j2).length>.004 else (j2-j1).normalized(); j3=j2+((j2-j1).normalized()*.4+d*.6).normalized()*(c-b); FJ[n]=(j3,j2,j1,tip); print('F',n,[tuple(round(x,3) for x in p) for p in FJ[n]])
bm.free()
B={} # name:(head,tail,parent)
def bone(n,h,t,p): B[n]=(V(h),V(t),p)
bone('Root',(0,0,0),(0,0,.1),None); bone('Pelvis',(0,-.015,.93),(0,-.022,1.05),'Root'); bone('Spine1',(0,-.022,1.05),(0,-.015,1.18),'Pelvis'); bone('Spine2',(0,-.015,1.18),(0,.0,1.31),'Spine1'); bone('Chest',(0,.0,1.31),(0,.005,1.435),'Spine2'); bone('Neck',(0,.005,1.435),(0,-.035,1.535),'Chest'); bone('Head',(0,-.035,1.535),(0,-.035,1.70),'Neck')
for s,sx in (('L',1),('R',-1)):
    m=lambda p:(p[0]*sx,p[1],p[2]); W=(.375,-.064,.884); E=(.271,.003,1.140); S=(.180,.012,1.378)
    bone('Clavicle_'+s,m((.025,-.005,1.405)),m(S),'Chest'); bone('UpperArm_'+s,m(S),m(E),'Clavicle_'+s); bone('UpperArmTwist_'+s,m(S),m(tuple((a+b)/2 for a,b in zip(S,E))),'Clavicle_'+s); bone('Forearm_'+s,m(E),m(W),'UpperArm_'+s); bone('ForearmTwist_'+s,m(tuple(a*.4+b*.6 for a,b in zip(E,W))),m(W),'Forearm_'+s); bone('Hand_'+s,m(W),m(FJ['Middle'][0]),'Forearm_'+s)
    for n,j in FJ.items():
        for i in range(3): bone(f'{n}{i+1}_{s}',m(j[i]),m(j[i+1]),'Hand_'+s if i==0 else f'{n}{i}_{s}')
    bone('Thigh_'+s,m((.092,-.005,.905)),m((.136,.016,.480)),'Pelvis'); bone('Calf_'+s,m((.136,.016,.480)),m((.172,.055,.085)),'Thigh_'+s); bone('Foot_'+s,m((.172,.055,.085)),m((.198,-.070,.008)),'Calf_'+s); bone('Toe_'+s,m((.198,-.070,.008)),m((.205,-.125,.004)),'Foot_'+s)
ad=bpy.data.armatures.new('Rig'); rig=bpy.data.objects.new('Rig',ad); sc.collection.objects.link(rig); bpy.context.view_layer.objects.active=rig; bpy.ops.object.mode_set(mode='EDIT')
for n,(h,t,p) in B.items():
    e=ad.edit_bones.new(n); e.head=h; e.tail=t; e.parent=ad.edit_bones[p] if p else None; e.use_deform=n!='Root' and 'Twist' not in n
bpy.ops.object.mode_set(mode='OBJECT')
# heat weights on a light copy of the body
lt=skin.copy(); lt.data=skin.data.copy(); sc.collection.objects.link(lt); d=lt.modifiers.new('d','DECIMATE'); d.ratio=.18; dg=bpy.context.evaluated_depsgraph_get(); dg.update(); lm=bpy.data.meshes.new_from_object(lt.evaluated_get(dg),depsgraph=dg); lt.modifiers.clear(); lt.data=lm
bm=bmesh.new(); bm.from_mesh(lm)
seen=set(); parts=[]
for v in bm.verts:
    if v in seen: continue
    st=[v]; seen.add(v); c=[]
    while st:
        q=st.pop(); c.append(q)
        for e in q.link_edges:
            w=e.other_vert(q)
            if w not in seen: seen.add(w); st.append(w)
    parts.append(c)
parts.sort(key=len); [bmesh.ops.delete(bm,geom=c,context='VERTS') for c in parts[:-1]]; bm.to_mesh(lm); bm.free()
bpy.ops.object.select_all(action='DESELECT'); lt.select_set(True); rig.select_set(True); bpy.context.view_layer.objects.active=rig; r=bpy.ops.object.parent_set(type='ARMATURE_AUTO'); print('AUTO',r,len(lm.vertices))
names=list(B); ix={n:i for i,n in enumerate(names)}; gi={g.index:ix[g.name] for g in lt.vertex_groups}
Wb=np.zeros((len(lm.vertices),len(names)))
for v in lm.vertices:
    for g in v.groups: Wb[v.index,gi[g.group]]=g.weight
print('AUTO zero',int((Wb.sum(1)<.01).sum())); Wb/=np.maximum(Wb.sum(1,keepdims=True),1e-6)
def twist(W,P):
    for s,sx in (('L',1),('R',-1)):
        for main,tw,h,t,a,b,near in (('UpperArm_','UpperArmTwist_',B['UpperArm_'+s][0],B['UpperArm_'+s][1],.05,.80,True),('Forearm_','ForearmTwist_',B['Forearm_'+s][0],B['Forearm_'+s][1],.30,.90,False)):
            d=np.array(t-h); q=np.clip(((P-np.array(h))@d)/(d@d),0,1); k=np.clip((q-a)/(b-a),0,1); k=k*k*(3-2*k); k=1-k if near else k; w=W[:,ix[main+s]].copy(); W[:,ix[tw+s]]+=w*k; W[:,ix[main+s]]=w*(1-k)
    return W
def pts(o): a=np.empty(len(o.data.vertices)*3,np.float32); o.data.vertices.foreach_get('co',a); return a.reshape(-1,3).astype(float)
lm.calc_loop_triangles(); TR=[tuple(t.vertices) for t in lm.loop_triangles]; bt=BVHTree.FromPolygons([v.co[:] for v in lm.vertices],TR); LP=pts(lt)
def sample(P):
    W=np.zeros((len(P),len(names)))
    for i,p in enumerate(P):
        c,_,f,_=bt.find_nearest(V(p)); T=TR[f]; a,b,d=(LP[k] for k in T); v0,v1,v2=b-a,d-a,np.array(c)-a; d00,d01,d11,d20,d21=v0@v0,v0@v1,v1@v1,v2@v0,v2@v1; q=d00*d11-d01*d01 or 1e-12; y=(d11*d20-d01*d21)/q; z=(d00*d21-d01*d20)/q; W[i]=np.clip(1-y-z,0,1)*Wb[T[0]]+np.clip(y,0,1)*Wb[T[1]]+np.clip(z,0,1)*Wb[T[2]]
    return W/np.maximum(W.sum(1,keepdims=True),1e-9)
def smooth(o,W,n):
    e=np.empty(len(o.data.edges)*2,np.int32); o.data.edges.foreach_get('vertices',e); e=e.reshape(-1,2); c=np.zeros(len(W)); np.add.at(c,e[:,0],1); np.add.at(c,e[:,1],1)
    for _ in range(n): S=np.zeros_like(W); np.add.at(S,e[:,0],W[e[:,1]]); np.add.at(S,e[:,1],W[e[:,0]]); W=(W+S/np.maximum(c,1)[:,None])/2
    return W
def put(o,W):
    o.vertex_groups.clear(); W=W.copy(); k=np.argsort(-W,1)[:,4:]; np.put_along_axis(W,k,0,1); W/=np.maximum(W.sum(1,keepdims=True),1e-9)
    for j,n in enumerate(names):
        q=np.nonzero(W[:,j]>.002)[0]
        if len(q):
            g=o.vertex_groups.new(name=n)
            for i in q: g.add([int(i)],float(W[i,j]),'REPLACE')
    o.parent=rig; a=o.modifiers.new('Armature','ARMATURE'); a.object=rig
def move(W,a,b,f=1): W[:,ix[b]]+=W[:,ix[a]]*f; W[:,ix[a]]*=1-f
def origin(o): a=np.empty(len(o.data.vertices)*3,np.float32); o.data.attributes['org'].data.foreach_get('vector',a); return a.reshape(-1,3).astype(float)
def rigid(o,n): W=np.zeros((len(o.data.vertices),len(names))); W[:,ix[n]]=1; put(o,W)
HEAD=('Cap','ShellFront','ShellBack','Rims','Rivets','EarCups','EarCushions','GoggleFrame','GoggleLens','GoggleStrap')
def edges(o): e=np.empty(len(o.data.edges)*2,np.int32); o.data.edges.foreach_get('vertices',e); return e.reshape(-1,2)
def avg(e,X,n):
    c=np.zeros(n); np.add.at(c,e[:,0],1); np.add.at(c,e[:,1],1); S=np.zeros_like(X); np.add.at(S,e[:,0],X[e[:,1]]); np.add.at(S,e[:,1],X[e[:,0]]); return S/np.maximum(c,1)[:,None]
def setp(o,P): o.data.vertices.foreach_set('co',P.astype(np.float32).ravel()); o.data.update()
o=O['Trousers']; P=pts(o); e=edges(o); w=np.clip((.20-P[:,2])/.07,0,1)[:,None]*.6
for _ in range(9): P=P+(avg(e,P,len(P))-P)*w
setp(o,P)
o=O['Jersey']; P=pts(o); e=edges(o); q=np.abs(P[:,0]); w=(np.clip((.262-q)/.03,0,1)*np.clip((q-.13)/.03,0,1)*np.clip((P[:,2]-.97)/.03,0,1)*np.clip((1.43-P[:,2])/.03,0,1))[:,None]*.7
for _ in range(26): P=P+(avg(e,P,len(P))-P)*w
setp(o,P)
o=O['Skin']; bm=bmesh.new(); bm.from_mesh(o.data); bmesh.ops.delete(bm,geom=[v for v in bm.verts if v.co.z<1.556 or v.co.z>1.64],context='VERTS'); bm.to_mesh(o.data); bm.free()
for n in HEAD: rigid(O[n],'Head')
for n,it in (('Skin',0),('Gloves',2),('Boots',4),('Soles',0),('Laces',0),('BootSeams',0),('GloveStraps',0),('Trousers',14),('Jersey',26),('TrouserSeams',0),('Belt',0)):
    o=O[n]; P=pts(o); W=sample(origin(o) if n in ('Trousers','Jersey') else P)
    if n in ('Trousers','Jersey'): print('ORG',n,np.linalg.norm(origin(o)-P,axis=1).max().round(3))
    if n in ('Trousers','TrouserSeams'):
        for s in 'LR': move(W,'Foot_'+s,'Calf_'+s); move(W,'Toe_'+s,'Calf_'+s)
    if n in ('Soles','Boots','Laces','BootSeams'):
        for s in 'LR':
            if n=='Soles': move(W,'Calf_'+s,'Foot_'+s)
    if n=='Jersey': # the sleeve follows the arm, not the side of the trunk it hangs against
        for s,sx in (('L',1),('R',-1)):
            S,E=(np.array(q) for q in B['UpperArm_'+s][:2]); Wr=np.array(B['Forearm_'+s][1]); u=E-S; lu=np.linalg.norm(u); u/=lu; f=Wr-E; f/=np.linalg.norm(f); m=(u+f); m/=np.linalg.norm(m)
            t=((P-S)@u)/lu; ax=np.linalg.norm(P-S-np.outer(np.clip(t,0,1)*lu,u),axis=1); st=lambda a,b,x:(lambda q:q*q*(3-2*q))(np.clip((x-a)/(b-a),0,1))
            own=W[:,[ix[q+s] for q in ('UpperArm_','Forearm_','Hand_')]].sum(1); a=st(.18,.50,t)*st(.45,.75,own)*st(.125,.100,np.where(t<1,ax,0)); k=st(-.050,.050,(P-E)@m); A=np.zeros_like(W); A[:,ix['UpperArm_'+s]]=1-k; A[:,ix['Forearm_'+s]]=k; W=W*(1-a)[:,None]+A*a[:,None]
    if it: W=smooth(o,W,12 if n=='Jersey' else it)
    put(o,twist(W,P))
# the vest hangs on the trunk; whatever is fastened to it copies its weights
# only the straps ride up with the collar bones: sides that followed them would swing out and leave the armholes gaping
ve=O['Vest']; W=sample(pts(ve)); q=np.clip((pts(ve)[:,2]-1.30)/.12,0,1); rise=1-.60*q*q*(3-2*q)
for s in 'LR':
    for a in ('UpperArm_','Forearm_','Hand_'): move(W,a+s,'Clavicle_'+s)
    move(W,'Clavicle_'+s,'Chest',rise); move(W,'Thigh_'+s,'Pelvis',.75)
move(W,'Neck','Chest'); move(W,'Head','Chest'); W=smooth(ve,W,40); put(ve,W); vk=KDTree(len(ve.data.vertices)); VP=pts(ve); [vk.insert(p,i) for i,p in enumerate(VP)]; vk.balance()
near=lambda P:np.array([np.mean([W[i] for _,i,_ in vk.find_n(p,6)],0) for p in P])
for n in ('Piping','Webbing','Buckle','Pockets','Tape','Snaps','Stencil'): put(O[n],near(pts(O[n])))
o=O['Radio']; put(o,np.repeat(near([pts(o).mean(0)]),len(o.data.vertices),0))
o=O['Comms']; P=pts(o); w=near(P); k=np.array([ss(1.43,1.51,p[2]) for p in P])[:,None]; h=np.zeros_like(w); h[:,ix['Head']]=1; put(o,w*(1-k)+h*k)
o=O['Gaiter']; P=pts(o); w=sample(P); k=np.array([ss(1.50,1.53,p[2]) if p[1]>-.09 else ss(1.47,1.50,p[2]) for p in P])[:,None]; h=np.zeros_like(w); h[:,ix['Head']]=1; put(o,smooth(o,w*(1-k)+h*k,8))
lt.name='BodyCollide'
for b in ad.bones: b.use_deform=b.name!='Root'
lt.hide_render=True; bpy.ops.wm.save_as_mainfile(filepath=OUT+'/crew6r.blend'); print('RIG saved')
