# -b crew6a.blend -P cloth.py -- role t0 t1 [k=v ...] : the jersey as inextensible cloth carried by the body; saves drape_<role>_<f0><tag>.npz
import bpy,sys,os,time,numpy as np
from mathutils.bvhtree import BVHTree
from mathutils.kdtree import KDTree
a=sys.argv[sys.argv.index('--')+1:]; role,T0,T1=a[0],float(a[1]),float(a[2]); OPT=dict(x.split('=') for x in a[3:]); opt=lambda k,d:float(OPT.get(k,d)); TAG=OPT.get('tag','')
H=os.environ['CREW_WORK']; O=bpy.data.objects; sc=bpy.context.scene; rig=O['Rig']; act=bpy.data.actions['Crew_'+role.capitalize()]; rig.animation_data.action=act; rig.animation_data.action_slot=act.slots[0]
FPS=30; N=round(act.frame_range[1]); f0=round(T0*FPS); f1=round(T1*FPS); WARM=int(opt('warm',20)); IT=int(opt('it',36)); SUB=int(opt('sub',2))
D=np.load(H+'/proxy2.npz'); C0=D['cut'].astype(float); AX=D['axis']; AX=AX/np.linalg.norm(AX,axis=1,keepdims=True); P0=D['rest'].astype(float); tri=D['tri']; e=D['edges']; bd=D['boundary']; W=D['weights']; W=W/np.maximum(W.sum(1,keepdims=True),1e-9); names=list(D['bones']); n=len(P0); ph=np.c_[P0,np.ones(n)]
ss=lambda x,lo,hi:(lambda q:q*q*(3-2*q))(np.clip((x-lo)/(hi-lo),0,1))
def near(mask):
    k=KDTree(int(mask.sum())); [k.insert(C0[i],0) for i in np.nonzero(mask)[0]]; k.balance(); return np.array([k.find(p)[2] for p in C0])
core=np.abs(C0[:,0])<.2; pin=np.maximum(1-ss(near(bd&core&(C0[:,2]>1.35)),.015,.05),1-ss(near(bd&core&(C0[:,2]<1.12)),.02,.09))
MOD=D['model']; nmz=names
for s,sx in (('L',1),('R',-1)):
    E,Wr=(( MOD[names.index('Forearm_'+s)]@np.array([*v,1]))[:3] for v in (rig.data.bones['Forearm_'+s].head_local,rig.data.bones['Forearm_'+s].tail_local)); q=((C0-E)@(Wr-E))/((Wr-E)@(Wr-E)); side=(C0[:,0]*sx>.2)&(D['arm']>.5); pin=np.where(side,np.maximum(pin,ss(q,.84,.95)),pin)
# how far a point may leave the place its skin weights give it: a close knit, free only under the arms, where the skin weights are wrong
gus=np.zeros(n)
for sx in (1,-1):
    m=(np.abs(D['arm']-.5)<.2)&(C0[:,0]*sx>0); p=C0[np.nonzero(m)[0][np.argsort(C0[m][:,2])[:12]]].mean(0); gus=np.maximum(gus,1-ss(np.linalg.norm(C0-p,axis=1),opt('g0',.05),opt('g1',.24)))
leash=opt('leash',.022)+opt('gleash',.13)*gus; print('GUSSET',(gus>.5).sum(),'leash mm',np.percentile(leash*1000,[5,50,95]).round())
hold=np.maximum(opt('hold',.004),.25*(1-ss(np.abs(P0[:,0]),.06,.13)))       # a slow pull home, so a minute of moves does not walk the shirt round the body
deg=np.maximum(np.bincount(e.ravel(),minlength=n),1); w=1-pin; w[w<.003]=0
# constraints: edges, and the far corners across each edge
opp={}
for t in tri:
    for i in range(3):
        k=(min(t[i],t[(i+1)%3]),max(t[i],t[(i+1)%3])); opp.setdefault(k,[]).append(t[(i+2)%3])
bn=np.array([v for v in opp.values() if len(v)==2 and v[0]!=v[1]])
def colour(c):
    used=[set() for _ in range(n)]; out=[]
    for i,(p,q) in enumerate(c):
        k=0
        while k in used[p] or k in used[q]: k+=1
        used[p].add(k); used[q].add(k)
        while len(out)<=k: out.append([])
        out[k].append(i)
    return [np.array(x) for x in out]
def pack(c,lo,hi,ks,kc,grow):
    d=C0[c[:,0]]-C0[c[:,1]]; u=AX[c[:,0]]+AX[c[:,1]]; u/=np.maximum(np.linalg.norm(u,axis=1,keepdims=True),1e-9); ax2=(d*u).sum(1)**2; L=np.sqrt(((d*d).sum(1)-ax2)*(1+opt('girth',.03))**2+ax2*(1+grow+opt('gease',.10)*(gus[c[:,0]]+gus[c[:,1]])/2)**2); L=np.maximum(L,.003); r=[]
    for ix in colour(c):
        i,j=c[ix,0],c[ix,1]; ws=w[i]+w[j]; k=ws>0; i,j,ws,l=i[k],j[k],ws[k],L[ix][k]; r.append((i,j,(w[i]/ws)[:,None],(w[j]/ws)[:,None],l*lo,l*hi,ks,kc))
    return r
G=opt('ease',.03); CE=pack(e,1.0,opt('give',1.05),1.0,opt('com',.35),G); CB=pack(bn,1.0,1.0,opt('bend',.12),opt('bend',.12),G)
def relax(x,sets):
    for i,j,wi,wj,lo,hi,ks,kc in sets:
        d=x[j]-x[i]; l=np.sqrt(np.einsum('ij,ij->i',d,d))+1e-9; c=np.where(l>hi,ks*(l-hi),np.where(l<lo,kc*(l-lo),0))/l; d*=c[:,None]; x[i]+=wi*d; x[j]-=wj*d
# body
bo=O['BodyCollide']; bo.hide_viewport=False; bpy.context.view_layer.objects.active=bo; [bo.modifiers.remove(m) for m in list(bo.modifiers)]; m=bo.modifiers.new('d','DECIMATE'); m.ratio=.3; bo.select_set(True); bpy.ops.object.modifier_apply(modifier='d'); bm=bo.data; bm.calc_loop_triangles(); bt=[t.vertices[:] for t in bm.loop_triangles]; bn_=len(bm.vertices); B0=np.array([v.co[:]+(1,) for v in bm.vertices]) if False else np.c_[np.array([v.co[:] for v in bm.vertices]),np.ones(bn_)]
gn={g.index:g.name for g in bo.vertex_groups}; BW=np.zeros((bn_,len(names))); bi={b:i for i,b in enumerate(names)}
for v in bm.vertices:
    for g in v.groups:
        if gn[g.group] in bi: BW[v.index,bi[gn[g.group]]]+=g.weight
BW/=np.maximum(BW.sum(1,keepdims=True),1e-9)
ve=O['Vest'].data; VW=np.zeros((len(ve.vertices),len(names))); vgn={g.index:g.name for g in O['Vest'].vertex_groups}
for v in ve.vertices:
    for g in v.groups:
        if vgn[g.group] in bi: VW[v.index,bi[vgn[g.group]]]+=g.weight
VW/=np.maximum(VW.sum(1,keepdims=True),1e-9); V0=np.c_[np.array([v.co[:] for v in ve.vertices]),np.ones(len(ve.vertices))]; ve.calc_loop_triangles(); vfull=BVHTree.FromPolygons([v.co[:] for v in ve.vertices],[t.vertices[:] for t in ve.loop_triangles]); inner=[]
from mathutils import Vector as V
for t in ve.loop_triangles:
    c=t.center; k=t.normal; ax=V((0,-.01,c.z)); h=vfull.ray_cast(c-k*.001,-k,.03)      # an outer face stands behind it, and it looks at the axis of the trunk
    if h[0] is not None and k.dot((ax-c).normalized())>.15: inner.append(t.vertices[:])
ued={}
for t in inner:
    for i in range(3): k=(min(t[i],t[(i+1)%3]),max(t[i],t[(i+1)%3])); ued[k]=ued.get(k,0)+1
vt=BVHTree.FromPolygons(V0[:,:3].tolist(),inner); under=np.zeros(n,bool); AB=D['arm']
for i in range(n):
    r=vt.find_nearest(P0[i],.06)
    if r[0] is not None and (V(P0[i])-r[0]).dot(r[1])>-.012 and AB[i]<.6: under[i]=True
under&=w>0; uv_=np.nonzero(under)[0]; print('VEST inner',len(inner),'under',len(uv_),flush=True)
def tuck(x,vtree):
    for i in uv_:
        r=vtree.find_nearest(x[i],.05)
        if r[0] is None: continue
        d=x[i]-np.array(r[0]); k=np.array(r[1]); h=d@k; l=np.sqrt(d@d)
        if h<.002 and (abs(h)>.75*l or l<.003): x[i]+=k*(.002-h)
fr=list(range(f0-WARM,f1+1)); M=np.empty((len(fr),len(names),4,4)); inv=[np.array(rig.data.bones[b].matrix_local.inverted()) for b in names]
PZ=np.load(H+'/poses.npz'); assert list(PZ['bones'])==names; PM=PZ[role]; assert len(PM)==N+1
for k,f in enumerate(fr): M[k]=PM[f%N]
def mix(Wt,m): return np.tensordot(Wt,m.reshape(len(names),16),1).reshape(-1,4,4)
app=lambda A,p:np.einsum('nij,nj->ni',A,p)[:,:3]
TH=opt('th',.0035); FR=opt('fric',.25); GR=np.array([0,0,-opt('grav',.003)]); mv=np.nonzero(w>0)[0]
def contact(x,tree,ref):
    p=np.empty((len(mv),3)); nn=np.empty((len(mv),3)); ok=np.zeros(len(mv),bool)
    for k,i in enumerate(mv):
        r=tree.find_nearest(x[i],.06)
        if r[0] is not None: p[k]=r[0]; nn[k]=r[1]; ok[k]=True
    return p,nn,ok
def push(x,c,ref):
    p,nn,ok=c; y=x[mv]; d=np.where(ok,np.einsum('ij,ij->i',y-p,nn),1); h=(d<TH)&ok; ix=mv[h]; y=y[h]+nn[h]*(TH-d[h])[:,None]; t=ref[ix]-y; t-=nn[h]*np.einsum('ij,ij->i',t,nn[h])[:,None]; x[ix]=y+FR*t*w[ix][:,None]
def rein(x,home): d=x-home; l=np.sqrt(np.einsum('ij,ij->i',d,d))+1e-9; x-=d*np.maximum(0,1-leash/l)[:,None]
print('CLOTH',n,'edges',len(e),'bend',len(bn),'colours',len(CE),len(CB),'body',bn_,'frames',len(fr),flush=True)
out=np.empty((f1-f0+1,n,3),np.float32); A=mix(W,M[0]); x=app(A,ph); prev=M[0]; t0=time.time(); pen=[]
for k in range(len(fr)):
    steps=SUB if k else 14
    for s in range(steps):
        m=prev+(M[k]-prev)*(s+1)/steps if k else M[0]; A2=mix(W,m); 
        if k: x=app(A2@np.linalg.inv(A),np.c_[x,np.ones(n)])
        A=A2; home=app(A2,ph); x[w==0]=home[w==0]; x+=GR*w[:,None]; x+=(home-x)*np.maximum(hold,pin**2*.6)[:,None]
        tree=BVHTree.FromPolygons(app(mix(BW,m),B0).tolist(),bt); vtree=BVHTree.FromPolygons(app(mix(VW,m),V0).tolist(),inner); ref=x.copy(); c=contact(x,tree,ref); push(x,c,ref)
        for it in range(IT):
            relax(x,CB if it%2 else CE) if it<IT-6 and it%2 else relax(x,CE)
            if it%4==3: push(x,c,ref)
            if it%3==2: rein(x,home)
            if it==IT//2: c=contact(x,tree,ref); push(x,c,ref); tuck(x,vtree)
        tuck(x,vtree)
    prev=M[k]
    if fr[k]>=f0:
        y=x.copy()
        for q in(.5,-.52,.5,-.52,.4): y+=q*(np.stack([np.bincount(e[:,0],y[e[:,1],z],n)+np.bincount(e[:,1],y[e[:,0],z],n) for z in range(3)],1)/deg[:,None]-y)*(w>0)[:,None]
        out[fr[k]-f0]=y
    if k%30==0: print('SIM',k,len(fr),round((time.time()-t0)/(k+1),3),'s/frame',flush=True)
L0=np.linalg.norm(P0[e[:,0]]-P0[e[:,1]],axis=1); L0=np.linalg.norm(C0[e[:,0]]-C0[e[:,1]],axis=1); ln=np.linalg.norm(out[:,e[:,0]]-out[:,e[:,1]],axis=2)/np.maximum(L0,.003); print('STRETCH p95 p99 max',np.percentile(ln,[95,99,100]).round(2),'frame step max mm',round(1000*float(np.linalg.norm(np.diff(out,axis=0),axis=2).max()),1),'nan',int(np.isnan(out).sum()))
np.savez(f'{H}/drape_{role}_{f0}{TAG}.npz',rest=P0,pos=out,mats=M[WARM:],bones=np.array(names),tri=tri,edges=e,pin=pin,f0=f0); print('DRAPED',role,round(time.time()-t0,1))
