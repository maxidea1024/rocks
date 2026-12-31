# python helpers.py out.npz bones iters files... : skin the simulated shirt with free helper bones (weights shared by every performance)
import os,sys,time,numpy as np
np.seterr(all='ignore'); out,B,IT=sys.argv[1],int(sys.argv[2]),int(sys.argv[3]); files=sys.argv[4:]; t0=time.time()
P=np.load('proxy2.npz'); X=P['rest']; names=list(P['bones']); PW=P['weights']; e=P['edges']; n=len(X); K=6; rng=np.random.default_rng(1)
D=[np.load(f) for f in files]; pin=D[0]['pin']; NP=int(os.environ.get('POSES','150')); allp=np.concatenate([d['pos'][::3] for d in D]).astype(np.float32); allm=np.concatenate([d['mats'][::3] for d in D]).astype(np.float32); q=allp[:,::37]; q=q-np.einsum('fij,nj->fni',np.eye(3)[None].repeat(len(q),0),X[::37]); ch=names.index('Chest'); inv=np.linalg.inv(allm[:,ch]); loc=np.einsum('fij,fnj->fni',inv[:,:3,:3],allp[:,::37])+inv[:,None,:3,3]; loc=loc.reshape(len(loc),-1); pick=[0]; dist=np.linalg.norm(loc-loc[0],axis=1)
while len(pick)<min(NP,len(loc)): j=int(np.argmax(dist)); pick.append(j); dist=np.minimum(dist,np.linalg.norm(loc-loc[j],axis=1))
pos=[allp[pick]]; mats=[allm[pick]]; del allp,allm
Y=np.concatenate(pos); M=np.concatenate(mats); F=len(Y); print('DATA',F,'poses',n,'verts',round(time.time()-t0,1),flush=True)
# anatomical bones that the pinned rims follow exactly, then helpers spread evenly over the cloth (denser where it moves against its bone)
use=[i for i in range(len(names)) if PW[pin>.6][:,i].max(initial=0)>.05]; A=len(use); C0=P['cut']
def spread(m):
    c=[int(np.argmax(C0[:,0]))]; d=np.linalg.norm(C0-C0[c[0]],axis=1); k=1+.8*np.clip(P['arm'],0,1)
    while len(c)<m: j=int(np.argmax(d*k)); c.append(j); d=np.minimum(d,np.linalg.norm(C0-C0[j],axis=1))
    return np.array(c)
ce=spread(B); near=np.linalg.norm(C0[:,None]-C0[ce][None],axis=2)                 # (n,B)
R=np.sort(near,axis=1)[:,3].mean(); G=np.exp(-(near/R)**2)
def kabsch(w):                                                              # w (n,B) -> transforms (F,B,3,4), least squares rigid
    s=w.sum(0); p0=(w.T@X)/s[:,None]; q0=np.einsum('nb,fnk->fbk',w,Y,optimize=True)/s[None,:,None]
    H=np.einsum('nb,ni,fnj->fbij',w,X,Y,optimize=True)-np.einsum('b,bi,fbj->fbij',s,p0,q0); U,S,Vt=np.linalg.svd(H+np.eye(3)*1e-9); d=np.sign(np.linalg.det(np.einsum('fbji,fbkj->fbik',Vt,U))); Vt=Vt.copy(); Vt[:,:,2]*=d[...,None]; Rm=np.einsum('fbji,fbkj->fbik',Vt,U); t=q0-np.einsum('fbij,bj->fbi',Rm,p0); return np.concatenate([Rm,t[...,None]],3)
Xh=np.c_[X,np.ones(n)]
fixed=M[:,use][:,:,:3,:]
cand=np.argsort(near,axis=1)[:,:9]                                             # nine nearest helpers may move a vertex, plus its two strongest anatomical bones when pinned
def weights(T):                                                             # per vertex non negative least squares with unit sum, by projected gradient on the simplex
    W=np.zeros((n,B)); WA=np.zeros((n,A))
    for a in range(0,n,1200):
        b=min(n,a+1200); c=cand[a:b]; Q=np.einsum('fnkij,nj->fnki',T[:,c],Xh[a:b],optimize=True).astype(np.float64); y=Y[:,a:b].astype(np.float64); L=Q-y[:,:,None]; H=np.einsum('fnki,fnli->nkl',L,L,optimize=True)/F; k=c.shape[1]
        H+=np.einsum('nk,kl->nkl',(near[a:b][np.arange(b-a)[:,None],c]/R)**2*2e-7,np.eye(k)); w=np.full((b-a,k),1/k); lip=np.trace(H,axis1=1,axis2=2)[:,None]+1e-12; z=w.copy(); tk=1
        def simplex(v):
            u=-np.sort(-v,axis=1); cs=np.cumsum(u,1)-1; r=np.arange(1,v.shape[1]+1); rho=(u-cs/r>0).sum(1); th=cs[np.arange(len(v)),rho-1]/rho; return np.maximum(v-th[:,None],0)
        def solve(w,its,mask=None):
            z=w.copy(); tk=1.
            for _ in range(its):
                g=np.einsum('nkl,nl->nk',H,z); v=z-g/lip
                if mask is not None: v=np.where(mask,v,-1e3)
                nw=simplex(v); t2=(1+np.sqrt(1+4*tk*tk))/2; z=nw+(tk-1)/t2*(nw-w); w=nw; tk=t2
            return w
        w=solve(w,120); keep=np.zeros_like(w,bool); np.put_along_axis(keep,np.argsort(-w,axis=1)[:,:K],True,1); w=np.where(keep,w,0); w/=w.sum(1,keepdims=True); w=solve(w,120,keep); W[np.arange(a,b)[:,None],c]=w
    return W
def err(W,T):
    r=np.zeros((F,n),np.float32)
    for a in range(0,n,1500):
        b=min(n,a+1500); r[:,a:b]=np.linalg.norm(np.einsum('nb,fbij,nj->fni',W[a:b],T,Xh[a:b],optimize=True)-Y[:,a:b],axis=2)
    return r
W=G/G.sum(1,keepdims=True); T=kabsch(G**2)
for it in range(IT):
    W=weights(T)
    # transforms: each helper refit against what the others leave over
    for sweep in range(2):
        cur=np.einsum('nb,fbij,nj->fni',W,T,Xh,optimize=True); res=Y-cur; w2=W; s=(w2**2).sum(0)+1e-9
        own=np.einsum('fbij,nj->fbni',T,Xh,optimize=True) if B*n*F<4e7 else None
        for b in range(B):
            ix=np.nonzero(W[:,b]>1e-4)[0]
            if len(ix)<6: continue
            w=W[ix,b]; x=X[ix]; mine=np.einsum('fij,nj->fni',T[:,b],Xh[ix],optimize=True); tgt=mine+res[:,ix]/w[None,:,None]; ww=w*w; sw=ww.sum()+1e-9; p0=(ww@x)/sw; q0=np.einsum('n,fni->fi',ww,tgt)/sw; H=np.einsum('n,ni,fnj->fij',ww,x-p0,tgt-q0[:,None]); H+=2e-3*sw*1e-2*np.transpose(T[:,b,:,:3],(0,2,1)); U,S,Vt=np.linalg.svd(H); d=np.sign(np.linalg.det(Vt.transpose(0,2,1)@U.transpose(0,2,1))); Vt=Vt.copy(); Vt[:,2]*=d[:,None]; Rm=Vt.transpose(0,2,1)@U.transpose(0,2,1); t=q0-np.einsum('fij,j->fi',Rm,p0); new=np.concatenate([Rm,t[...,None]],2)
            res[:,ix]-=w[None,:,None]*(np.einsum('fij,nj->fni',new,Xh[ix],optimize=True)-mine); T[:,b]=new
    r=np.linalg.norm(res,axis=2); print('ITER',it,'mm mean p95 p99 max',(np.array([r.mean(),np.percentile(r,95),np.percentile(r,99),r.max()])*1000).round(2),round(time.time()-t0,1),flush=True)
np.savez(out,weights=W,centres=ce,T=T,bones=B)
