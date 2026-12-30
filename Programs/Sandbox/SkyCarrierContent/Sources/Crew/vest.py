# -b crew7b.blend -P vest.py -- : lays the vest flat under the arms, where the draping crumpled it, and lays its piping on the rim again -> crew7c.blend
import bpy,sys,os,time,numpy as np
from mathutils.bvhtree import BVHTree
H=os.environ['CREW_WORK']; O=bpy.data.objects; o=O['Vest']; me=o.data; t0=time.time()
# places to lay flat: centre and reach in metres
SPOTS=[((.170,.018,1.115),.115),((-.170,.018,1.115),.115),((-.168,-.090,.962),.035)]; HALF=.0059; PULL=.3
def vecs(m): a=np.empty(len(m.vertices)*3,np.float32); m.vertices.foreach_get('co',a); return a.reshape(-1,3).astype(float)
unit=lambda v:v/np.maximum(np.linalg.norm(v,axis=-1,keepdims=True),1e-12)
# the vest is a sheet given a thickness and subdivided once: its corners come first (inner layer, outer layer), then edge points, then face points
X=vecs(me); nv,ne,nf=len(me.vertices),len(me.edges),len(me.polygons); Fc=nf//4; Ec=(ne-4*Fc)//2; Vc=nv-Ec-Fc; n=Vc//2
quad=np.empty(nf*4,np.int64); me.polygons.foreach_get('vertices',quad); quad=quad.reshape(-1,4); corner=np.argmax(quad<Vc,1); r=np.arange(nf); q=np.stack([quad[r,(corner+k)%4] for k in range(4)],1)   # corner, edge, face, edge
assert ((quad<Vc).sum(1)==1).all() and (q[:,2]>=Vc+Ec).all() and abs(np.median(np.linalg.norm(X[:n]-X[n:Vc],axis=1))-2*HALF)<.001
ends=[[] for _ in range(Ec)]; [ends[e-Vc].append(c) for c,e in np.r_[q[:,[0,1]],q[:,[0,3]]]]; ends=np.array([sorted(set(x)) for x in ends]); faces={}; [faces.setdefault(f,{}).__setitem__(c,(a,b)) for c,a,f,b in q]
def ring(f):    # the corners of a coarse face in order: the edge that leaves one corner enters the next
    d=faces[f]; into={b:c for c,(a,b) in d.items()}; c=next(iter(d)); out=[c]
    while len(out)<4: c=into[d[c][0]]; out.append(c)
    return out
FC=np.array([ring(Vc+Ec+i) for i in range(Fc)]); S=FC[(FC<n).all(1)]; se=ends[(ends<n).all(1)]; use={}
for f in S:
    for k in range(4): e=(min(f[k],f[(k+1)%4]),max(f[k],f[(k+1)%4])); use[e]=use.get(e,0)+1
rim=np.array([e for e,c in use.items() if c==1]); nb={}; [(nb.setdefault(a,[]).append(b),nb.setdefault(b,[]).append(a)) for a,b in rim.tolist()]; loops=[]; left=set(nb)
while left:
    a=next(iter(left)); lp=[a]; left.discard(a)
    while True:
        x=[y for y in nb[lp[-1]] if y in left]
        if not x: break
        lp.append(x[0]); left.discard(x[0])
    loops.append(np.array(lp))
holes=[l for l in loops if len(l)<=30]; loops=[l for l in loops if len(l)>30]; pin=np.zeros(n,bool); [pin.__setitem__(l,True) for l in holes]; rim=rim[~pin[rim[:,0]]]; onrim=np.zeros(n,bool); onrim[rim.ravel()]=True
print('SHEET',n,'faces',len(S),'edges',len(se),'rims',[len(l) for l in loops],'holes',[len(l) for l in holes])     # a hole the cutting left is drawn together
M=(X[:n]+X[n:Vc])/2; print('HOLES at',[M[l].mean(0).round(3).tolist() for l in holes]); low=onrim&(M[:,2]<1.); D=(X[n:Vc]-X[:n])/2; free=np.zeros(n,bool)
for c,d in SPOTS: free|=np.linalg.norm(M-np.array(c),axis=1)<d
# there the cloth is the smoothest sheet through the sound cloth around it (the Laplacian of its Laplacian is zero), pulled, because crumpled cloth is longer than its place; the rim of an armhole is free, the hem keeps to its own line
R=np.zeros((n,n)); R[rim[:,0],rim[:,1]]=.5; R[rim[:,1],rim[:,0]]=.5; U=np.zeros((n,n)); U[se[:,0],se[:,1]]=1; U[se[:,1],se[:,0]]=1; U/=np.maximum(U.sum(1,keepdims=True),1); U[low]=R[low]; K=np.eye(n)-U; near=np.abs(K[free]).max(0)>0; B=K[free][:,near]@K[near]+PULL*K[free]
fi=np.nonzero(free)[0]; new=M.copy(); new[fi]=np.linalg.solve(B[:,fi],-B[:,~free]@M[~free]); [new.__setitem__(l,new[l].mean(0)) for l in holes if free[l].all()]
# the shirt hangs out of the armholes this low when an arm is raised, so the pulled rim goes down again, the cloth below it less and less
for (cx,cy,cz),d in SPOTS[:2]:
    k=free&(new[:,0]*cx>0)&(new[:,2]>1.02); top=new[k&onrim,2].min(); new[k,2]-=.045*np.clip((new[k,2]-1.02)/(top-1.02),0,1)*np.exp(-((new[k,1]-cy)/.065)**2)
for c,d in SPOTS: k=np.linalg.norm(M-np.array(c),axis=1)<d; m=np.linalg.norm(new-M,axis=1); print('SPOT',c,int(k.sum()),'moved mm p50 max',(np.percentile(m[k],[50,100])*1000).round(1),'lowest rim',round(M[k&onrim,2].min(),3),'->',round(new[k&onrim,2].min(),3))
def normals(P): f=np.cross(P[S[:,2]]-P[S[:,0]],P[S[:,3]]-P[S[:,1]]); r=np.zeros_like(P); [np.add.at(r,S[:,k],f) for k in range(4)]; return unit(r)
N=normals(new); N*=np.sign((N*D)[~free].sum()); Dn=D.copy(); Dn[fi]=N[fi]*HALF
for _ in range(6): Dn[fi]=unit((.5*Dn+.5*U@Dn)[fi])*HALF
f=((normals(new)*np.sign((normals(M)*D)[~free].sum())*Dn).sum(1)<.2*HALF)[fi]; print('FOLDED',int(f.sum()))
# keep the inner layer off the shirt it is worn over, with room at the sides for the trunk to turn
room=.002+.018*np.clip(np.max([2*(1-np.linalg.norm(new-np.array(c),axis=1)/d) for c,d in SPOTS[:2]],0),0,1)[fi]
sm=O['Jersey'].data; sm.calc_loop_triangles(); shirt=BVHTree.FromPolygons([v.co[:] for v in sm.vertices],[t.vertices[:] for t in sm.loop_triangles])
def gap(P,K):     # over the shirt of the trunk; the shirt of the raised arm looks another way
    d=np.full(len(P),.05)
    for i,p in enumerate(P):
        h=shirt.find_nearest(p,.05)
        if h[0] is not None and np.array(h[1])@K[i]>.6: v=p-np.array(h[0]); k=np.array(h[1]); s=np.linalg.norm(v); d[i]=s if v@k>0 else -s
    return d
for _ in range(8):
    g=gap((new-Dn)[fi],unit(Dn[fi])); lift=np.zeros(n); lift[fi]=np.where(g<room,np.minimum(room-g,.004),0)
    if lift.max()<5e-4: break
    for _ in range(4): lift[fi]=np.maximum(lift,.9*(U@lift))[fi]
    new[fi]+=unit(Dn[fi])*lift[fi,None]
print('SHIRT gap mm least',round(g.min()*1000,1),'short of its room by 2 mm',int((g<room-.002).sum()),'of',len(g))
# weights: spread again from the cloth around the spot
names=[g.name for g in o.vertex_groups]; W=np.zeros((nv,len(names)))
for v in me.vertices:
    for g in v.groups: W[v.index,g.group]=g.weight
WS=(W[:n]+W[n:Vc])/2; WS[fi]=np.linalg.solve(K[np.ix_(free,free)],-K[np.ix_(free,~free)]@WS[~free])
# points stand in heaps where the cloth was crumpled, so weights that run smoothly from point to point still jump from one place to the next: spread them by distance, a heap counting as one point
d2=((new[:,None]-new[None])**2).sum(2); alone=1/np.exp(-d2/(2*.004**2)).sum(1); far=np.exp(-d2[fi]/(2*.018**2))*alone; WS[fi]=far@WS/far.sum(1,keepdims=True)
Y=X.copy(); two=np.r_[free,free]; Y[:n][fi]=(new-Dn)[fi]; Y[n:Vc][fi]=(new+Dn)[fi]; W2=W.copy(); W2[:n][fi]=WS[fi]; W2[n:Vc][fi]=WS[fi]
ff=two[FC].any(1); Y[Vc+Ec:][ff]=Y[FC[ff]].mean(1); W2[Vc+Ec:][ff]=W2[FC[ff]].mean(1); acc=np.zeros((Ec,3)); cnt=np.zeros(Ec)
for k in (1,3): np.add.at(acc,q[:,k]-Vc,Y[q[:,2]]); np.add.at(cnt,q[:,k]-Vc,1)
fe=two[ends].any(1); Y[Vc:Vc+Ec][fe]=(.5*Y[ends].mean(1)+.5*acc/cnt[:,None])[fe]; W2[Vc:Vc+Ec][fe]=W2[ends[fe]].mean(1); me.vertices.foreach_set('co',Y.astype(np.float32).ravel()); me.update()
def put(ob,W,rows):
    gs=[ob.vertex_groups.get(x) or ob.vertex_groups.new(name=x) for x in names]
    for i in rows:
        w=np.maximum(W[i],0); w[np.argsort(-w)[4:]]=0; w[w<.004]=0; w/=max(w.sum(),1e-9)
        for j,g in enumerate(gs):
            if w[j]>0: g.add([int(i)],float(w[j]),'REPLACE')
            else:
                try: g.remove([int(i)])
                except RuntimeError: pass
put(o,W2,np.nonzero(np.abs(W2-W).max(1)>1e-4)[0])
f2=lambda P:unit(np.cross(P[quad[:,2]]-P[quad[:,0]],P[quad[:,3]]-P[quad[:,1]])); G=f2(Y); G0=f2(X); pairs={}
for i,f in enumerate(quad):
    for k in range(4): pairs.setdefault((min(f[k],f[(k+1)%4]),max(f[k],f[(k+1)%4])),[]).append(i)
pr=np.array([v for v in pairs.values() if len(v)==2]); print('CREASES over 60 degrees before',int(((G0[pr[:,0]]*G0[pr[:,1]]).sum(1)<.5).sum()),'after',int(((G[pr[:,0]]*G[pr[:,1]]).sum(1)<.5).sum()))
# piping: rings of ten around the rim, one for every point of it
p=O['Piping']; pm=p.data; P=vecs(pm).reshape(-1,10,3); C=P.mean(1)
def outward(P):     # along the cloth, away from it
    q=np.zeros((n,3)); k=~onrim[se]; a=k[:,1]&~k[:,0]; b=k[:,0]&~k[:,1]; np.add.at(q,se[a,0],unit(P[se[a,0]]-P[se[a,1]])); np.add.at(q,se[b,1],unit(P[se[b,1]]-P[se[b,0]])); q=unit(q)
    for _ in range(4): q=unit(q+R@q)
    return q
W0,W1=outward(M),outward(new); cut=np.r_[0,np.nonzero(np.linalg.norm(np.diff(C,axis=0),axis=1)>.03)[0]+1,len(C)]; Q=P.copy(); rows=[]; PW=np.zeros((len(C),len(names)))
for a,b in zip(cut[:-1],cut[1:]):
    c=C[a:b]; m=b-a; best=(9,)
    for lp in loops:
        if not 0<=m-len(lp)<=1: continue
        for way in (lp,lp[::-1]):
            for s in range(len(lp)):
                ix=np.roll(way,-s)[np.arange(m)%len(lp)]; d=np.median(np.linalg.norm(M[ix]-c,axis=1))
                if d<best[0]: best=(d,ix)
    if len(best)<2: print('PIPE',m,'rings: no rim of that length',[len(l) for l in loops]); continue
    ix=best[1]; away=np.linalg.norm(c-new[ix]-W1[ix]*.003,axis=1)>.006; away=np.convolve(np.pad(away,4,'wrap'),np.ones(9),'valid')>0; fr=free[ix]|away; T=c.copy(); T[~fr]+=(new-M)[ix][~fr]; seat=np.median(((c-M[ix])*W0[ix]).sum(1)[~fr&~free[ix]]); T[fr]=(new+W1*seat)[ix][fr]
    ring=len(set(ix))<m; E=lambda T:np.r_[T[-2:-1],T,T[1:2]] if ring else np.r_[2*T[:1]-T[1:2],T,2*T[-1:]-T[-2:-1]]       # ring: a closed line, its last ring lies on the first
    for _ in range(6): e=E(T); T=np.where(fr[:,None],(e[:-2]+2*T+e[2:])/4,T)
    e=E(T); tn=unit(e[2:]-e[:-2]); off=P[a:b]-c[:,None]; k=0
    def turn(v,x,y):    # the least turn that brings x to y
        w=np.cross(x,y); d=x@y; return v+np.cross(w,v)+np.cross(w,np.cross(w,v))/(1+d)
    while k<m:
        if not fr[k]: k+=1; continue
        s=k
        while k<m and fr[k]: k+=1
        base=off[s-1] if s else turn(unit(off[k])*.0066,tn[k],tn[s]); run=[]; prev=tn[s-1] if s else tn[s]
        for j in range(s,k): base=turn(base,prev,tn[j]); prev=tn[j]; run.append(unit(base)*.0066)
        if k<m and s:   # the twist left over at the far end is shared out
            z=turn(run[-1],prev,tn[k])[0]; u=unit(z); v=np.cross(tn[k],u); w=unit(off[k][0]); th=np.arctan2(w@v,w@u)
            for j,x in enumerate(run): h=th*(j+1)/(len(run)+1); x[:]=x*np.cos(h)+np.cross(tn[s+j],x)*np.sin(h)
        off[s:k]=np.array(run)
    if ring and (np.linalg.norm(np.diff(T,axis=0),axis=1)[1:-1]<.001).sum()>3:     # rings that stand in a heap, because the rim was crumpled there, are set out evenly along the line
        k=[0]; [k.append(j) for j in range(1,m-1) if np.linalg.norm(T[j]-T[k[-1]])>.003]; L=T[k]
        while True:     # and the line does not double back
            z=unit(np.roll(L,-1,0)-L); turned=(z*np.roll(z,1,0)).sum(1); j=int(np.argmin(turned))
            if turned[j]>.5: break
            L=np.delete(L,j,0)
        L=np.r_[L,L[:1]]; way=np.r_[0,np.cumsum(np.linalg.norm(np.diff(L,axis=0),axis=1))]; T=np.stack([np.interp(np.linspace(0,way[-1],m),way,L[:,i]) for i in range(3)],1)
        for _ in range(4): e=E(T); T=(e[:-2]+2*T+e[2:])/4
        e=E(T); tn=unit(e[2:]-e[:-2]); base=turn(unit(off[0]),unit(np.cross(off[0,0],off[0,3])),tn[0]*np.sign(np.cross(off[0,0],off[0,3])@tn[0])); off=np.empty((m,10,3))
        for j in range(m): base=turn(base,tn[max(j-1,0)],tn[j]); base=unit(base-(base@tn[j])[:,None]*tn[j]); off[j]=base*.0066
        u=unit(off[-1,0]); v=np.cross(tn[-1],u); x=unit(off[0,0]); th=np.arctan2(x@v,x@u)
        for j in range(m): h=th*j/(m-1); off[j]=off[j]*np.cos(h)+np.cross(tn[j],off[j])*np.sin(h)
        rl=np.array(sorted(set(ix.tolist()))); ix=rl[np.argmin(np.linalg.norm(new[rl][None]-T[:,None],axis=2),1)]; print('PIPE set out evenly, step mm',(1000*np.linalg.norm(np.diff(T,axis=0),axis=1)[[0,m//2,-1]]).round(1),'closing twist deg',round(float(np.degrees(th))))
    Q[a:b]=T[:,None]+off; moved=np.linalg.norm(T-c,axis=1)>2e-4; rows+=[a+i for i in np.nonzero(moved)[0]]; PW[a:b]=np.r_[WS][ix]; print('PIPE',m,'rings fit mm',round(best[0]*1000,2),'seat mm',round(seat*1000,1),'relaid',int(fr.sum()),'moved',int(moved.sum()))
pm.vertices.foreach_set('co',Q.reshape(-1).astype(np.float32)); pm.update(); put(p,np.repeat(PW,10,0),[i*10+j for i in rows for j in range(10)])
bpy.ops.wm.save_as_mainfile(filepath=H+'/crew7c.blend'); print('SAVED',round(time.time()-t0,1))
