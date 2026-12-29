# python sheets.py Sheet pass : tex/<Sheet>_<pass>.png -> Textures/T_Crew..., with the few broken texels of a normal map filled from their surroundings
import os,sys,numpy as np
from PIL import Image
Image.MAX_IMAGE_PIXELS=None
s,p=sys.argv[1:3]; T=os.path.dirname(os.path.dirname(os.path.abspath(__file__)))+'/Textures/'
a=np.asarray(Image.open(f'tex/{s}_{p}.png').convert('RGB')); name={'orm':'ORM','normal':'Normal'}.get(p) or p.capitalize()+'_BaseColor'
if p=='normal':
    n=a.astype(np.float32)/127.5-1; l=np.linalg.norm(n,axis=2); bad=(n[...,2]<.35)|(l<.6)|(l>1.3); first=bad.mean()
    for _ in range(60):
        if not bad.any(): break
        g=~bad; y,x=np.nonzero(bad); s0=np.zeros((len(y),3),np.float32); c=np.zeros(len(y),np.float32)
        for dy in(-1,0,1):
            for dx in(-1,0,1): yy=np.clip(y+dy,0,len(a)-1); xx=np.clip(x+dx,0,len(a)-1); w=g[yy,xx].astype(np.float32); s0+=n[yy,xx]*w[:,None]; c+=w
        k=c>0; n[y[k],x[k]]=s0[k]/c[k,None]; bad[y[k],x[k]]=False
    n[bad]=(0,0,1); slope=np.linalg.norm(n[...,:2],axis=2)/np.maximum(n[...,2],1e-3); n[...,:2]*=np.where(slope>.5,(.5+.4*np.tanh((slope-.5)/.4))/np.maximum(slope,1e-3)*1.,1.)[...,None]; n/=np.linalg.norm(n,axis=2,keepdims=True); a=((n*.5+.5)*255+.5).astype(np.uint8); print(s,p,'filled %',round(100*first,3))
else:
    # The gaps between the islands take the colour around them: a coarse triangle of the virtual geometry may reach into a gap.
    full=a.astype(np.float32); have=(a.sum(2)>0).astype(np.float32); levels=[(full*have[...,None],have)]
    while levels[-1][1].shape[0]>1:
        c,w=levels[-1]; k=lambda x:x.reshape(x.shape[0]//2,2,x.shape[1]//2,2,*x.shape[2:]).sum((1,3)); c,w=k(c),k(w); m=np.maximum(w,1.); levels.append((c/m[...,None],np.minimum(w,1.)))
    fill=levels[-1][0]
    for c,w in levels[-2::-1]: fill=fill.repeat(2,0).repeat(2,1); fill=c+fill*(1-w[...,None])
    print(s,p,'gaps %',round(100*(1-float(have.mean())),1)); a=(fill+.5).clip(0,255).astype(np.uint8)
Image.fromarray(a).save(f'{T}T_Crew{s}_{name}.png'); print(name,a.shape)
