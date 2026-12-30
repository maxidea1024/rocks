# -b crew6a.blend -P sheet.py -- edge_mm : an even, wrinkle-free sheet of the jersey with its weights -> proxy2.npz
import bpy,bmesh,sys,os,time,numpy as np
from mathutils import Vector as V
from mathutils.bvhtree import BVHTree
from mathutils.kdtree import KDTree
L=float(sys.argv[sys.argv.index('--')+1])/1000; H=os.environ['CREW_WORK']; O=bpy.data.objects; je=O['Jersey']; rig=O['Rig']; t0=time.time(); import math; from mathutils import Matrix
ss=lambda x,lo,hi:(lambda q:q*q*(3-2*q))(np.clip((x-lo)/(hi-lo),0,1))
me=je.data; n=len(me.vertices); G=np.empty(n*3); me.attributes['org'].data.foreach_get('vector',G); G=G.reshape(-1,3); e=np.empty(len(me.edges)*2,np.int64); me.edges.foreach_get('vertices',e); e=e.reshape(-1,2); deg=np.bincount(e.ravel(),minlength=n)
def avg(X): return np.stack([np.bincount(e[:,0],X[e[:,1],k],n)+np.bincount(e[:,1],X[e[:,0],k],n) for k in range(X.shape[1])],1)/np.maximum(deg,1)[:,None]
# the body's own weights at the place each vertex was cut from
bo=O['BodyCollide']; names=[b.name for b in rig.data.bones]; bi={b:i for i,b in enumerate(names)}; gn={g.index:g.name for g in bo.vertex_groups}; bk=KDTree(len(bo.data.vertices)); [bk.insert(v.co,v.index) for v in bo.data.vertices]; bk.balance(); W=np.zeros((n,len(names))); far=0
for i in range(n):
    for _,j,d in bk.find_n(G[i],3):
        far=max(far,d)
        for g in bo.data.vertices[j].groups:
            if gn[g.group] in bi: W[i,bi[gn[g.group]]]+=g.weight/(d+.001)
W/=W.sum(1,keepdims=True)
for _ in range(10): W=.5*W+.5*avg(W)
print('ORG far mm',round(far*1000,1),'cut mm from jersey',flush=True)
# the pose the shirt is cut in: arms out about sixty degrees from hanging
rig.animation_data.action=None
for pb in rig.pose.bones: pb.matrix_basis.identity()
bpy.context.view_layer.update()
for sd,sx in (('L',1),('R',-1)):
    for b,ang in (('Clavicle_',6),('UpperArm_',36)):
        pb=rig.pose.bones[b+sd]; h=pb.head.copy(); pb.matrix=Matrix.Translation(h)@Matrix.Rotation(math.radians(-ang*sx),4,'Y')@Matrix.Translation(-h)@pb.matrix; bpy.context.view_layer.update()
MM=np.array([np.array(rig.pose.bones[b].matrix)@np.array(rig.data.bones[b].matrix_local.inverted()) for b in names]); A=np.tensordot(W,MM.reshape(len(names),16),1).reshape(-1,4,4); X=np.einsum('nij,nj->ni',A,np.c_[G,np.ones(n)])[:,:3]
tv=np.array([p.vertices[:] if len(p.vertices)==4 else list(p.vertices)+[p.vertices[2]] for p in me.polygons])
def nrm(X):
    f=np.cross(X[tv[:,2]]-X[tv[:,0]],X[tv[:,3]]-X[tv[:,1]]); f=np.where((tv[:,3]==tv[:,2])[:,None],np.cross(X[tv[:,1]]-X[tv[:,0]],X[tv[:,2]]-X[tv[:,0]]),f); r=np.zeros_like(X)
    for k in range(4): np.add.at(r,tv[:,k],f)
    return r/np.maximum(np.linalg.norm(r,axis=1,keepdims=True),1e-12)
bdv=np.zeros(n,bool); 
bm=bmesh.new(); bm.from_mesh(me)
for v in bm.verts:
    if v.is_boundary: bdv[v.index]=True
bm.free(); free=(~bdv)[:,None]
for _ in range(40): X+=.5*(avg(X)-X)*free
arm=W[:,[bi[q+s] for q in('UpperArm_','Forearm_','Hand_') for s in 'LR']].sum(1); wr=np.zeros(n); axis=np.zeros((n,3)); axis[:,2]=1
for sd,sx in (('L',1),('R',-1)):
    S,E,R=(np.array(q) for q in (rig.pose.bones['UpperArm_'+sd].head,rig.pose.bones['Forearm_'+sd].head,rig.pose.bones['Forearm_'+sd].tail)); m=(X[:,0]*sx>0); q=((X-E)@(R-E))/((R-E)@(R-E)); u=np.where((q>0)[:,None],(R-E)/np.linalg.norm(R-E),(E-S)/np.linalg.norm(E-S)); t=ss(arm,.35,.75)[:,None]*m[:,None]; axis=axis*(1-t)+u*t; wr=np.where(m,np.maximum(wr,ss(q,.55,1.)*ss(arm,.5,.9)),wr)
axis/=np.linalg.norm(axis,axis=1,keepdims=True); Z=G[:,2]
off=arm*(.0045-.001*wr)+(1-arm)*np.where(Z<1.33,.004+.009*ss(Z,.98,1.10),.013-.006*ss(Z,1.33,1.44)); X=X+nrm(X)*off[:,None]
for _ in range(60): X+=.5*(avg(X)-X)*free; X+=(nrm(X)*(.00022-.00014*arm)[:,None])*free
S=X
bm=bmesh.new(); bm.from_mesh(me); bm.verts.ensure_lookup_table()
for v,s in zip(bm.verts,S): v.co=s
bmesh.ops.triangulate(bm,faces=bm.faces[:]); tree=BVHTree.FromBMesh(bm)
print('IN',n,'boundary',sum(x.is_boundary for x in bm.edges),'nonmanifold',sum(not x.is_manifold and not x.is_boundary for x in bm.edges),flush=True)
bmesh.ops.remove_doubles(bm,verts=bm.verts[:],dist=L*.12)
for it in range(12):
    lo=[x for x in bm.edges if x.calc_length()>L*1.34]
    if lo: bmesh.ops.subdivide_edges(bm,edges=lo,cuts=1); bmesh.ops.triangulate(bm,faces=[f for f in bm.faces if len(f.verts)>3])
    used=set(); pick=[]
    for l,x in sorted(((x.calc_length(),x) for x in bm.edges),key=lambda q:q[0]):
        if l>L*.72: break
        a,b=x.verts
        if a.is_boundary!=b.is_boundary or (a.is_boundary and not x.is_boundary): continue
        na={y.other_vert(a) for y in a.link_edges}; nb={y.other_vert(b) for y in b.link_edges}
        if len(na&nb)!=len(x.link_faces) or a in used or b in used: continue
        used|=na|nb; pick.append(x)
    if pick: bmesh.ops.collapse(bm,edges=pick)
    print('PASS',it,len(lo),len(pick),len(bm.verts),round(time.time()-t0,1),flush=True)
    loose=[v for v in bm.verts if not v.link_faces]; bmesh.ops.delete(bm,geom=loose,context='VERTS')
    # flips towards six neighbours
    for x in bm.edges[:]:
        if not x.is_valid or len(x.link_faces)!=2 or len(x.link_faces[0].verts)!=3 or len(x.link_faces[1].verts)!=3: continue
        a,b=x.verts; c=[next(v for v in f.verts if v not in (a,b)) for f in x.link_faces]
        if c[0]==c[1] or bm.edges.get(c): continue
        w=lambda v:len(v.link_edges)-(4 if v.is_boundary else 6)
        if sum(w(v)**2 for v in (a,b))+sum(w(v)**2 for v in c)>sum((w(v)-1)**2 for v in (a,b))+sum((w(v)+1)**2 for v in c) and x.link_faces[0].normal.dot(x.link_faces[1].normal)>.8:
            bmesh.utils.edge_rotate(x,True)
    bm.normal_update()
    for _ in range(4):
        new={}
        for v in bm.verts:
            if v.is_boundary: nb=[y.other_vert(v) for y in v.link_edges if y.is_boundary]
            else: nb=[y.other_vert(v) for y in v.link_edges]
            if len(nb)<2: continue
            d=sum((x.co for x in nb),V())/len(nb)-v.co; d-=v.normal*d.dot(v.normal); q=tree.find_nearest(v.co+d*.6)[0]; new[v]=v.co+d*.4 if v.is_boundary else q
        for v,c in new.items(): v.co=c
        bm.normal_update()
bmesh.ops.delete(bm,geom=[v for v in bm.verts if not v.link_faces],context='VERTS'); bm.verts.index_update(); bm.verts.ensure_lookup_table()
X=np.array([v.co[:] for v in bm.verts]); T=np.array([[v.index for v in f.verts] for f in bm.faces]); E=np.array([[v.index for v in x.verts] for x in bm.edges]); bd=np.array([v.is_boundary for v in bm.verts])
kd=KDTree(n); [kd.insert(q,i) for i,q in enumerate(S)]; kd.balance(); PW=np.zeros((len(X),len(names))); AX=np.zeros((len(X),3)); AR=np.zeros(len(X))
for i,x in enumerate(X):
    q=kd.find_n(x,8); w=np.array([1/(d+.002) for _,_,d in q]); w/=w.sum(); j=[k for _,k,_ in q]; PW[i]=w@W[j]; AX[i]=w@axis[j]; AR[i]=w@arm[j]
AP=np.tensordot(PW,MM.reshape(len(names),16),1).reshape(-1,4,4); bind=np.einsum('nij,nj->ni',np.linalg.inv(AP),np.c_[X,np.ones(len(X))])[:,:3]
Ahi=A; hb=np.einsum('nij,nj->ni',np.linalg.inv(Ahi),np.c_[S,np.ones(n)])[:,:3]
ln=np.linalg.norm(X[E[:,0]]-X[E[:,1]],axis=1); print('PROXY',len(X),'edge mm p1 p50 p99',(np.percentile(ln,[1,50,99])*1000).round(1),'nonman',sum(not x.is_manifold and not x.is_boundary for x in bm.edges),round(time.time()-t0,1))
np.savez(H+'/proxy2.npz',rest=bind,cut=X,tri=T,edges=E,boundary=bd,weights=PW,bones=np.array(names),axis=AX,arm=AR,model=MM,hi_cut=S,hi_w=W,hi_bind=hb)
