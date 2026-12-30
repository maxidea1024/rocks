# python hug.py : how the back of the vest follows the shirt when the shoulders go forward. Reads vest.npz (panel.py -- read), poses.npz, cloth_<role>.npz -> hug.npz: how much of each point of the vest one bone on either side carries, and where the two bones are in every frame
import time,numpy as np
from scipy.spatial import cKDTree
D=dict(np.load('vest.npz')); nm=[str(b) for b in D['bones']]; P=np.load('poses.npz'); PB=[nm.index(str(b)) for b in P['bones']]; J=len(nm); CH=nm.index('Chest'); ROLES=('shooter','director','checker'); N=1862; t0=time.time()
CLOTH={r:np.load(f'cloth_{r}.npz')['T'] for r in ROLES}; HB=[nm.index(f'H{b:03d}') for b in range(CLOTH['shooter'].shape[1])]
unit=lambda v:v/np.maximum(np.linalg.norm(v,axis=-1,keepdims=True),1e-12); step=lambda x,a,b:(lambda t:t*t*(3-2*t))(np.clip((x-a)/(b-a),0,1))
V=D['Vest_co'].astype(float); tri=D['Vest_tri']; reach=(V[:,1]>-.06)&(V[:,2]>1.03)&(V[:,2]<1.46); near=np.nonzero(reach)[0]
def bones(r,f): M=np.tile(np.eye(4),(J,1,1)); M[PB]=P[r][f]; M[HB,:3]=CLOTH[r][f]; return M
def skin(n,M,ix=slice(None)): A=np.einsum('vk,vkij->vij',D[n+'_W'][ix],M[D[n+'_J'][ix]][:,:,:3]); return np.einsum('vij,vj->vi',A[:,:,:3],D[n+'_co'][ix])+A[:,:,3]
def normals(X,t): f=np.cross(X[t[:,1]]-X[t[:,0]],X[t[:,2]]-X[t[:,0]]); return unit(np.stack([sum(np.bincount(t[:,k],f[:,a],len(X)) for k in range(3)) for a in range(3)],1))
back=(D['Jersey_co'][:,2]>.98); jt=D['Jersey_tri']; jt=jt[back[jt].all(1)]
rest=normals(V,tri)[near]; out=unit(np.c_[V[near,0],V[near,1]+.02,0*V[near,0]]); layer=np.sign((rest*out).sum(1))      # +1 the outer layer, -1 the lining
def gap(X,S,NS,M):     # how far each point is off the shirt under it, and which way the shirt faces there; only shirt that faces the way the vest does
    d,i=TREE.query(X,k=6); o=out@M[CH][:3,:3].T; ok=np.einsum('vkj,vj->vk',NS[i],o)>.45; k=np.argmax(ok,1); r=np.arange(len(X)); i=i[r,k]; return ((X-S[i])*NS[i]).sum(1),NS[i],ok.any(1)&(d[r,k]<.12)
def shirt(M):
    global TREE
    S=skin('Jersey',M); NS=normals(S,jt); k=np.nonzero(back)[0]; TREE=cKDTree(S[k]); return S[k],NS[k]
# its own place: the gap it was cut with, seen in the calm quarter of the performances
G=[]
for r in ROLES:
    for f in range(0,N,24): M=bones(r,f); S,NS=shirt(M); g,_,ok=gap(skin('Vest',M,near),S,NS,M); G.append(np.where(ok,g,np.nan))
G=np.array(G); own=np.maximum(np.nan_to_num(np.nanpercentile(G,25,0),nan=.01),np.where(layer>0,.014,.003)); print('OWN gap cm p10 50 90',(100*np.percentile(own,[10,50,90])).round(1),round(time.time()-t0,1),flush=True)
# the share of the bones: where the cloth is left behind most, smooth over the cloth and nothing at the hem, the shoulder strap and the front
ex=np.nan_to_num(np.nanpercentile(G,90,0),nan=0)-own; full=np.zeros(len(V)); full[near]=np.clip(ex,0,None); e=np.unique(np.sort(np.r_[tri[:,:2],tri[:,1:],tri[:,::2]],1),axis=0); deg=np.bincount(e.ravel(),minlength=len(V))
fade=step(V[:,2],1.03,1.15)*step(V[:,2],1.45,1.36)*step(V[:,1],-.06,.0)
_,twin=np.unique(np.round(V*2e4).astype(int),axis=0,return_inverse=True)
s=full.copy()
for _ in range(260): a=np.bincount(e[:,0],s[e[:,1]],len(V))+np.bincount(e[:,1],s[e[:,0]],len(V)); s=.5*s+.5*a/np.maximum(deg,1)
s=np.clip(s/np.percentile(s[near],97),0,1)*fade
from scipy.sparse import coo_matrix
k=cKDTree(V[near]); a=k.query_pairs(.045,output_type='ndarray'); a=np.r_[a,a[:,::-1],np.repeat(np.arange(len(near)),2).reshape(-1,2)]; d2=((V[near][a[:,0]]-V[near][a[:,1]])**2).sum(1); alone=1/np.bincount(a[:,0],np.exp(-d2/(2*.004**2)),len(near)); far=coo_matrix((np.exp(-d2/(2*.018**2))*alone[a[:,1]],(a[:,0],a[:,1]))).tocsr(); s2=s.copy()
for _ in range(2): s2[near]=far@s2[near]/np.asarray(far.sum(1)).ravel()
s=np.clip(s2,0,.98)      # the lining and the outer layer go together
left=step(V[:,0],-.05,.05); SH=np.stack([s*left,s*(1-left)],1); print('SHARE points over .1 .5 .9',[(s>x).sum() for x in (.1,.5,.9)],flush=True)
def rigid(w,x,y): p,q=(w@x)/w.sum(),(w@y)/w.sum(); U,_,Vt=np.linalg.svd(((x-p)*w[:,None]).T@(y-q)); d=np.sign(np.linalg.det(Vt.T@U.T)); R=Vt.T@np.diag([1,1,d])@U.T; m=np.eye(4); m[:3,:3]=R; m[:3,3]=q-R@p; return m
X0=V[near]; Xh=np.c_[X0,np.ones(len(X0))]; sh=SH[near]; own_share=1-sh.sum(1); TT={}
for r in ROLES:
    L=np.tile(np.eye(4),(N//2,2,1,1)); stat=[]
    for h in range(N//2):
        M=bones(r,2*h); S,NS=shirt(M); base=skin('Vest',M,near); C=M[CH]; H=[C.copy(),C.copy()]
        for turn in range(3):
            X=own_share[:,None]*base+sum(sh[:,b,None]*(Xh@H[b][:3].T) for b in range(2)); g,ns,ok=gap(X,S,NS,M)
            if turn==0: first=g
            pull=np.where(ok,np.clip(g-own,-.03,.09),0)[:,None]*-ns
            for b in range(2):
                k=(sh[:,b]>.15)&ok; mine=Xh[k]@H[b][:3].T; w=sh[k,b]**2; H[b]=rigid(np.r_[w,.06*w],np.r_[X0[k],X0[k]],np.r_[mine+pull[k]*np.minimum(1/sh[k,b],1.6)[:,None],Xh[k]@C[:3].T])
        L[h]=np.linalg.inv(C)@np.array(H); q=ok&(s[near]>.5); stat.append((np.percentile((first-own)[q],90),np.percentile((g-own)[q],90),np.percentile(g[q&(layer<0)],2)))
    # calm in time: the matrices are close to one, so they are averaged and made rigid again
    w=np.exp(-.5*(np.arange(-5,6)/1.8)**2); w/=w.sum(); L=sum(a*np.roll(L,k,0) for a,k in zip(w,range(-5,6))); F=np.empty((N,2,4,4)); F[::2]=L; F[1::2]=.5*(L+np.roll(L,-1,0)); U,_,Vt=np.linalg.svd(F[:,:,:3,:3]); F[:,:,:3,:3]=U@Vt
    TT[r]=(P[r][:N,PB.index(CH)][:,None]@F)[:,:,:3].astype(np.float32); stat=np.array(stat)*100
    print('HUG',r,'left behind cm p50 max',np.percentile(stat[:,0],[50,100]).round(1),'after',np.percentile(stat[:,1],[50,100]).round(1),'lining least off the shirt cm p5 min',np.percentile(stat[:,2],[5,0]).round(1),'turn max deg',np.degrees(np.arccos(np.clip((np.trace(F[:,:,:3,:3],axis1=2,axis2=3)-1)/2,-1,1))).max().round(1),round(time.time()-t0,1),flush=True)
np.savez('hug.npz',share=SH,**TT)
