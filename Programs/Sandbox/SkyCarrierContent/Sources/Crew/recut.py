# -b crew7.blend -P recut.py -- ssdr.npz : the recut shirt with its helper bones -> crew7b.blend
import bpy,bmesh,sys,os,time,numpy as np
from mathutils import Vector as V
from mathutils.bvhtree import BVHTree
from mathutils.kdtree import KDTree
H=os.environ['CREW_WORK']; a=sys.argv[sys.argv.index('--')+1:]; S=dict(np.load(H+'/'+a[0]).items()); P=dict(np.load(H+'/proxy2.npz').items()); O=bpy.data.objects; je=O['Jersey']; rig=O['Rig']; me=je.data; t0=time.time()
with bpy.data.libraries.load(H+'/crew6a.blend') as (s,d): d.objects=['Jersey','Trousers']
src={o.name.split('.')[0]:o.data for o in d.objects}; nh=len(P['hi_bind']); old=src['Jersey']; assert len(old.vertices)==nh
def vecs(m,at=None): a=np.empty(len(m.vertices)*3,np.float32); (m.vertices if at is None else m.attributes[at].data).foreach_get('co' if at is None else 'vector',a); return a.reshape(-1,3).astype(float)
def partner(m,o):
    # the shell is the source vertex for vertex; every hem vertex is found again through the edge of the turned rim or the nearest one 1.8 mm away, in order
    k=len(m.vertices)-len(o.vertices); c,c0=vecs(m),vecs(o); assert np.abs(c[k:]-c0).max()<1e-6; kd=KDTree(len(c0)); [kd.insert(x,i) for i,x in enumerate(c0)]; kd.balance(); r=[]; last=-1
    for x in c[:k]:                                                          # the hem keeps the order of its source: the first candidate at the right distance after the last one
        q=[(abs(dd-.0018),i) for _,i,dd in kd.find_n(x,40) if i>last and abs(dd-.0018)<6e-4]; r.append(min(q)[1] if q else -1); last=r[-1] if q else last
    return np.array(r),c,c0
def turn(m): bm=bmesh.new(); bm.from_mesh(m); bmesh.ops.reverse_faces(bm,faces=bm.faces[:]); bm.to_mesh(m); bm.free(); m.update()
r,c,c0=partner(O['Trousers'].data,src['Trousers']); print('TROUSERS hem',len(r),'unmatched',(r<0).sum()); c[:len(r)]=2*c0[r]-c[:len(r)]; O['Trousers'].data.vertices.foreach_set('co',c.astype(np.float32).ravel()); turn(O['Trousers'].data)
C0=np.empty(nh*3); old.vertices.foreach_get('co',C0); C0=C0.reshape(-1,3)
n=len(me.vertices); C=np.empty(n*3); me.vertices.foreach_get('co',C); C=C.reshape(-1,3); nk=n-nh; q,_,_=partner(me,old); idx=np.r_[q,np.arange(nh)].astype(int); print('HEM',nk,'unmatched',(q<0).sum())
# weights: the place of every point on the simulated sheet, in the pose it was cut in
B=S['weights'].shape[1]; cut=P['cut']; tri=P['tri']; tree=BVHTree.FromPolygons([tuple(x) for x in cut],[tuple(t) for t in tri]); hc=P['hi_cut'].astype(float); W=np.zeros((nh,B)); far=0; sheet=P['rest']; X=np.zeros((nh,3)); AP=np.tensordot(P['weights'],P['model'].reshape(len(P['bones']),16),1).reshape(-1,4,4)[:,:3,:3]
# The fine shirt folds deeper into the armpit than the sheet, and the fold would stay as a slit when the arm goes up: its points are spread evenly on the sheet. The cut edges of collar, cuffs and waist are evened out along the edge.
e=np.empty(len(old.edges)*2,np.int64); old.edges.foreach_get('vertices',e); e=e.reshape(-1,2); deg=np.bincount(e.ravel(),minlength=nh); lo=[lp for f in old.polygons for lp in f.edge_keys]; from collections import Counter
rim=np.array([k for k,v in Counter(lo).items() if v==1]); on=np.zeros(nh,bool); on[rim.ravel()]=True; rd=np.maximum(np.bincount(rim.ravel(),minlength=nh),1)
near=lambda ids: np.array([tree.find_nearest(V(hc[i]))[0][:] for i in ids]); mean=lambda x,e,deg: np.stack([np.bincount(e[:,0],x[e[:,1],k],nh)+np.bincount(e[:,1],x[e[:,0],k],nh) for k in range(3)],1)/np.maximum(deg,1)[:,None]
def grow(m,k):
    for _ in range(k): g=m.copy(); g[e[m[e[:,0]],1]]=True; g[e[m[e[:,1]],0]]=True; m=g
    return m
sheet_rim=KDTree(int(P['boundary'].sum())); [sheet_rim.insert(x,0) for x in cut[P['boundary']]]; sheet_rim.balance(); edge=grow(on,4)
off=np.linalg.norm(near(range(nh))-hc,axis=1); deep=(off>.0012)&~edge; fold=grow(deep,6)&~edge; print('FOLD points',int(deep.sum()),'spread',int(fold.sum()),'at',np.unique((hc[deep]*20).round()/20,axis=0)[:12].tolist())
for _ in range(60): x=mean(hc,rim,rd); hc[on]+=.5*(x-hc)[on]
for k in range(30): x=mean(hc,e,deg); m=edge&~on; hc[m]+=.5*(x-hc)[m]
ids=np.nonzero(fold)[0]; before=hc.copy()
for k in range(200): x=mean(hc,e,deg); hc[ids]+=.7*(x-hc)[ids]; hc[ids]=near(ids)
print('FOLD moved mm p50 max',(np.percentile(np.linalg.norm(hc-before,axis=1)[ids],[50,100])*1000).round(1),round(time.time()-t0,1))
for i in range(nh):
    p,_,f,dd=tree.find_nearest(V(hc[i])); far=max(far,dd); A,Bv,Cv=cut[tri[f]]; M=np.stack([A,Bv,Cv],1); b=np.linalg.lstsq(np.r_[M,[[1,1,1]]*1],np.r_[np.array(p),1],rcond=None)[0]; b=np.clip(b,0,1); b/=b.sum(); W[i]=b@S['weights'][tri[f]]
    X[i]=b@sheet[tri[f]]+np.linalg.inv(np.tensordot(b,AP[tri[f]],1))@(hc[i]-b@M.T)      # the place in the bind pose comes from the sheet too: the skin weights of the shirt jump at the bottom of the armpit and would tear it there
for _ in range(2): W=.5*W+.5*np.stack([np.bincount(e[:,0],W[e[:,1],k],nh)+np.bincount(e[:,1],W[e[:,0],k],nh) for k in range(B)],1)/deg[:,None]
o=np.argsort(-W,axis=1)[:,:7]; keep=np.zeros_like(W); np.put_along_axis(keep,o,np.take_along_axis(W,o,1),1); keep[keep<.004]=0; lost=1-keep.sum(1)/W.sum(1); W=keep/keep.sum(1,keepdims=True); print('WEIGHTS far mm',round(far*1000,2),'lost p99 max',np.percentile(lost,[99,100]).round(3),'influences',(W>0).sum(1).max())
np.savez(H+'/fine.npz',weights=W.astype(np.float32),rest=X); print('BIND moved mm p50 p99 max',(np.percentile(np.linalg.norm(X-P['hi_bind'],axis=1),[50,99,100])*1000).round(1)); bm=bmesh.new(); bm.from_mesh(old)
for v,x in zip(bm.verts,X): v.co=x
bm.normal_update(); N=np.array([v.normal[:] for v in bm.verts]); bm.free(); D=np.einsum('ij,ij->i',C[nk:]-C0,C[nk:]-C0)**.5; Y=np.r_[X[idx[:nk]]-N[idx[:nk]]*.0018,X]
np.savez(H+'/hi_shirt.npz',rest=X,weights=W.astype(np.float32),idx=idx,hem=nk)
me.vertices.foreach_set('co',Y.astype(np.float32).ravel()); me.update(); turn(me)
# what is tucked into the trousers goes: it would come through their seat when he crouches
tz=[v.co for v in O['Trousers'].data.vertices]; top={}; 
for v in tz: k=int((np.arctan2(v.y,v.x)+np.pi)/(2*np.pi)*48)%48; top[k]=max(top.get(k,-9),v.z)
bm=bmesh.new(); bm.from_mesh(me); arm=np.r_[P['hi_w'][idx]][:,[[str(x) for x in P['bones']].index(b+s) for b in('UpperArm_','Forearm_','Hand_') for s in 'LR']].sum(1); low=np.array([arm[v.index]<.3 and v.co.z<top[int((np.arctan2(v.co.y,v.co.x)+np.pi)/(2*np.pi)*48)%48]-.025 for v in bm.verts]); fs=[f for f in bm.faces if all(low[v.index] for v in f.verts)]; lay=bm.verts.layers.int.new('src')
for v in bm.verts: v[lay]=v.index
bmesh.ops.delete(bm,geom=fs,context='FACES'); bmesh.ops.delete(bm,geom=[v for v in bm.verts if not v.link_faces],context='VERTS'); bm.verts.index_update(); src_=np.array([v[lay] for v in bm.verts]); bm.to_mesh(me); bm.free(); me.update(); me.attributes.remove(me.attributes['src']); print('TUCKED',len(fs),'faces, trousers top',round(min(top.values()),3),round(max(top.values()),3))
# what paint.py needs: the shirt spread out as it was cut, and its new place at rest
bm=bmesh.new(); bm.from_mesh(old)
for v,x in zip(bm.verts,hc): v.co=x
bm.normal_update(); Nc=np.array([v.normal[:] for v in bm.verts]); bm.free(); flat=np.r_[hc[idx[:nk]]-Nc[idx[:nk]]*.0018,hc][src_]
(me.attributes.get('cut') or me.attributes.new('cut','FLOAT_VECTOR','POINT')).data.foreach_set('vector',flat.astype(np.float32).ravel()); me.attributes['rest'].data.foreach_set('vector',vecs(me).astype(np.float32).ravel())
# bones: H000.. sit at the centres, children of the bone that carries them most
names=[str(x) for x in P['bones']]; pw=P['weights']; cen=S['centres']; ce=P['rest'][cen]; par=[names[int(np.argmax(S['weights'][:,k]**2@pw))] for k in range(B)]
bpy.context.view_layer.objects.active=rig; rig.select_set(True); bpy.ops.object.mode_set(mode='EDIT')
for k in range(B): b=rig.data.edit_bones.new(f'H{k:03d}'); b.head=ce[k]; b.tail=ce[k]+np.array([0,0,.02]); b.parent=rig.data.edit_bones[par[k]]; b.use_connect=False
bpy.ops.object.mode_set(mode='OBJECT')
je.vertex_groups.clear(); W2=W[idx][src_]
for k in range(B):
    g=je.vertex_groups.new(name=f'H{k:03d}')
    for i in np.nonzero(W2[:,k])[0]: g.add([int(i)],float(W2[i,k]),'REPLACE')
for o in rig.children:                                                       # closed parts whose faces look inwards: Cycles draws both sides, the engine one
    bm=bmesh.new(); bm.from_mesh(o.data); left=set(bm.faces); bad=[]; cnt=0
    while left:
        q=[left.pop()]; part=list(q)
        while q:
            f=q.pop()
            for g in {g for e in f.edges for g in e.link_faces}&left: left.discard(g); q.append(g); part.append(g)
        if any(not e.is_manifold for f in part for e in f.edges): continue
        c=part[0].calc_center_median(); vol=sum((f.calc_center_median()-c).dot(f.normal)*f.calc_area() for f in part)
        if vol<0: bad+=part; cnt+=1
    if bad: bmesh.ops.reverse_faces(bm,faces=bad); bm.to_mesh(o.data); print('TURNED',o.name,cnt,'parts',len(bad),'faces')
    bm.free()
# inside the sleeve the glove hugs the wrist, so it does not come through the cuff
jv=vecs(O['Jersey'].data)
for s,sx in (('L',1),('R',-1)):
    b=rig.data.bones['Forearm_'+s]; e0,e1=np.array(b.head_local),np.array(b.tail_local); L=np.linalg.norm(e1-e0); ax=(e1-e0)/L; along=lambda x: (x-e0)@ax
    a=jv[(jv[:,0]*sx>.2)]; cuff=along(a)[np.linalg.norm(a-e1,axis=1)<.12].max()
    for name in ('Gloves','GloveStraps'):
        m=O[name].data; x=vecs(m); t=along(x); k=(x[:,0]*sx>.2)&(t<cuff-.006)&(t>L*.4); c0=e0+t[:,None]*ax; f=1-.28*np.clip((cuff-.006-t)/.02,0,1); x[k]=(c0+(x-c0)*f[:,None])[k]; m.vertices.foreach_set('co',x.astype(np.float32).ravel()); gone=(x[:,0]*sx>.2)&(t<cuff-.03); bm=bmesh.new(); bm.from_mesh(m); bm.verts.ensure_lookup_table(); bmesh.ops.delete(bm,geom=[bm.verts[i] for i in np.nonzero(gone)[0]],context='VERTS'); bm.to_mesh(m); bm.free(); m.update(); print('CUT',int(gone.sum()),end=' '); print('CUFF',s,name,int(k.sum()),'of',int((x[:,0]*sx>0).sum()),'cuff at',round(cuff/L,3))
# the hem of the vest hangs level: a point the draping pulled down on the right is lifted, the cloth above it less and less
vm=O['Vest'].data; vc=vecs(vm); an=np.degrees(np.arctan2(vc[:,0],-(vc[:,1]+.02))); g=np.arange(-84,-51,1.); low=np.array([vc[(np.abs(an-x)<1.5)&(vc[:,2]<1.02),2].min() for x in g]); want=np.interp(g,[g[0],g[-1]],[low[0],low[-1]]); lift=np.convolve(np.pad(np.maximum(want-low,0),1,'edge'),[.25,.5,.25],'valid')
k=(an>g[0])&(an<g[-1])&(vc[:,2]<1.02); base=np.interp(an[k],g,low); vc[k,2]+=np.interp(an[k],g,lift)*np.clip((1.02-vc[k,2])/(1.02-base),0,1); vm.vertices.foreach_set('co',vc.astype(np.float32).ravel()); vm.update(); print('VEST hem lifted mm',round(lift.max()*1000,1))
bpy.data.meshes.remove(old); bpy.ops.wm.save_as_mainfile(filepath=H+'/crew7b.blend'); print('SAVED',round(time.time()-t0,1))
