# python follow.py ssdr.npz role f1.npz f2.npz : helper transforms for every frame of a role with the shared weights -> cloth_<role>.npz
import sys,time,numpy as np
fit,role,*files=sys.argv[1:]; S=dict(np.load(fit).items()); P=dict(np.load('proxy2.npz').items()); X=P['rest']; n=len(X); W=S['weights']; B=W.shape[1]; Xh=np.c_[X,np.ones(n)]; t0=time.time(); N=1862; Y=np.full((N,n,3),np.nan,np.float32); c=np.zeros(N)
for f in files:                                                              # the halves meet: cross fade where both know a frame, over ten frames
    d=np.load(f); f0=int(d['f0']); p=d['pos']; m=len(p)
    for i in range(m):
        k=(f0+i)%N; Y[k]=p[i] if c[k]==0 else .5*(Y[k]+p[i]); c[k]+=1
assert (c>0).all(),np.nonzero(c==0)
# seams: the run that starts at a joint is settled by its warm-up, the run that ends there is not the same cloth; blend ten frames before each joint
for f in files:
    d=np.load(f); f0=int(d['f0']); e=f0+len(d['pos'])-1; k=e%N; jump=Y[(k+1)%N]-Y[k]; prev=Y[k]-Y[(k-1)%N]; gap=jump-prev
    for i in range(12):
        a=(12-i)/12; a=a*a*(3-2*a)*.5; Y[(k-i)%N]+=gap*a; Y[(k+1+i)%N]-=gap*a
    print('SEAM',role,k,'mm',round(1000*float(np.percentile(np.linalg.norm(gap,axis=1),99)),1))
# folds that snap over within a frame get a few frames: a small gaussian in time on every vertex as the skin sees it
Q=np.load('poses.npz'); M=Q[role][:N][:,[list(map(str,Q['bones'])).index(str(b)) for b in P['bones']]][:,:,:3].reshape(N,-1,12).astype(np.float32); PW=P['weights'].astype(np.float32); g=np.exp(-.5*(np.arange(-5,6)/1.6)**2); g/=g.sum(); before=np.linalg.norm(np.diff(Y,axis=0),axis=2).max(1)
for a in range(0,n,1200):
    A=np.einsum('vj,fjk->fvk',PW[a:a+1200],M,optimize=True).reshape(N,-1,3,4).astype(np.float64); l=np.linalg.solve(A[...,:3],(Y[:,a:a+1200]-A[...,3])[...,None])[...,0]; q=sum(w*np.roll(l,k,0) for w,k in zip(g,range(-5,6))); Y[:,a:a+1200]=np.einsum('fvij,fvj->fvi',A[...,:3],q)+A[...,3]
after=np.linalg.norm(np.diff(Y,axis=0),axis=2).max(1); print('SMOOTH',role,'fastest vertex mm/frame before',np.sort(before)[-3:]*1000,'after',np.sort(after)[-3:]*1000,round(time.time()-t0,1),flush=True)
wk=W**2; T=np.empty((N,B,3,4),np.float32); ERR=[]
def rigid(w,x,y):                                                           # w (m) x (m,3) y (F,m,3)
    sw=w.sum()+1e-9; p0=(w@x)/sw; q0=np.einsum('m,fmi->fi',w,y)/sw; H=np.einsum('m,mi,fmj->fij',w,x-p0,y-q0[:,None]); U,_,Vt=np.linalg.svd(H); d=np.sign(np.linalg.det(Vt.transpose(0,2,1)@U.transpose(0,2,1))); Vt=Vt.copy(); Vt[:,2]*=d[:,None]; R=Vt.transpose(0,2,1)@U.transpose(0,2,1); return np.concatenate([R,(q0-np.einsum('fij,j->fi',R,p0))[...,None]],2)
sup=[np.nonzero(W[:,b]>1e-4)[0] for b in range(B)]
for a in range(0,N,310):
    y=Y[a:a+310].astype(np.float64); t=np.empty((len(y),B,3,4))
    for b in range(B): ix=sup[b]; t[:,b]=rigid(wk[ix,b]**2+1e-12,X[ix],y[:,ix])
    cur=np.zeros_like(y)
    for b in range(B): ix=sup[b]; cur[:,ix]+=W[ix,b][None,:,None]*np.einsum('fij,mj->fmi',t[:,b],Xh[ix])
    res=y-cur
    for sweep in range(6):
        for b in range(B):
            ix=sup[b]
            if len(ix)<6: continue
            w=W[ix,b]; mine=np.einsum('fij,mj->fmi',t[:,b],Xh[ix]); tgt=mine+res[:,ix]/w[None,:,None]; new=rigid(np.r_[w*w,np.full(len(ix),2e-3)],np.r_[X[ix],X[ix]],np.concatenate([tgt,mine],1)); res[:,ix]-=w[None,:,None]*(np.einsum('fij,mj->fmi',new,Xh[ix])-mine); t[:,b]=new
    T[a:a+310]=t; r=np.linalg.norm(res,axis=2); ERR.append([r.mean(),np.percentile(r,95),np.percentile(r,99),r.max()]); print('FIT',role,a,'mm',(np.array(ERR[-1])*1000).round(2),round(time.time()-t0,1),flush=True)
# steadiness: how much a helper jerks beyond the cloth itself
C=X[S['centres']]; g=np.einsum('fbij,bj->fbi',T,np.c_[C,np.ones(B)]); j=np.linalg.norm(np.diff(g,2,axis=0),axis=2); jy=np.linalg.norm(np.diff(Y[:,S['centres']],2,axis=0),axis=2); print('JERK',role,'mm p99 helper',round(1000*float(np.percentile(j,99)),2),'cloth',round(1000*float(np.percentile(jy,99)),2))
np.savez(f'cloth_{role}.npz',T=T)
