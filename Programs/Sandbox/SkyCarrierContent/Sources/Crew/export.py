# -b crew8.blend -P export.py -- out.glb : the crew with its three performances. Written by hand: helper transforms come from cloth_<role>.npz
import bpy,sys,os,json,struct,time,numpy as np
H=os.environ['CREW_WORK']; A=sys.argv[sys.argv.index('--')+1:]; out=A[0]; PRE=A[1] if len(A)>1 else 'cloth'; O=bpy.data.objects; rig=O['Rig']; ob=O['CarrierCrew']; me=ob.data; sc=bpy.context.scene; t0=time.time(); N=1862; FPS=30
C=np.array([[1,0,0],[0,0,1],[0,-1,0]],float)                                 # Blender (z up) to glTF (y up)
bones=list(rig.data.bones); nm=[b.name for b in bones]; ix={n:i for i,n in enumerate(nm)}; par=[ix[b.parent.name] if b.parent else -1 for b in bones]; J=len(bones); REST=np.array([np.array(b.matrix_local) for b in bones]); helper=np.array([n[0]=='H' and n[1:].isdigit() for n in nm]); assert all(p<i for i,p in enumerate(par))
def conj(M): R=np.zeros_like(M); R[...,:3,:3]=C@M[...,:3,:3]@C.T; R[...,:3,3]=M[...,:3,3]@C.T; R[...,3,3]=1; return R
def inv(M): R=np.zeros_like(M); r=np.swapaxes(M[...,:3,:3],-1,-2); R[...,:3,:3]=r; R[...,:3,3]=-np.einsum('...ij,...j->...i',r,M[...,:3,3]); R[...,3,3]=1; return R
def quat(R):
    m=R; q=np.empty(R.shape[:-2]+(4,)); t=np.stack([m[...,0,0]-m[...,1,1]-m[...,2,2],m[...,1,1]-m[...,0,0]-m[...,2,2],m[...,2,2]-m[...,0,0]-m[...,1,1],m[...,0,0]+m[...,1,1]+m[...,2,2]],-1); k=t.argmax(-1); s=np.sqrt(np.maximum(1+np.take_along_axis(t,k[...,None],-1)[...,0],1e-12))*2
    a=[np.stack(v,-1) for v in ((s/4*1,(m[...,0,1]+m[...,1,0])/s,(m[...,0,2]+m[...,2,0])/s,(m[...,2,1]-m[...,1,2])/s),((m[...,0,1]+m[...,1,0])/s,s/4,(m[...,1,2]+m[...,2,1])/s,(m[...,0,2]-m[...,2,0])/s),((m[...,0,2]+m[...,2,0])/s,(m[...,1,2]+m[...,2,1])/s,s/4,(m[...,1,0]-m[...,0,1])/s),((m[...,2,1]-m[...,1,2])/s,(m[...,0,2]-m[...,2,0])/s,(m[...,1,0]-m[...,0,1])/s,s/4))]
    for i in range(4): q[k==i]=a[i][k==i]
    return q/np.linalg.norm(q,axis=-1,keepdims=True)
blob=bytearray(); views=[]; acc=[]
def put(a,comp,typ,target=None,mm=False):
    while len(blob)%4: blob.append(0)
    a=np.ascontiguousarray(a); views.append({'buffer':0,'byteOffset':len(blob),'byteLength':a.nbytes,**({'target':target} if target else {})}); blob.extend(a.tobytes()); r={'bufferView':len(views)-1,'componentType':comp,'count':len(a),'type':typ}
    if mm: r['min']=np.atleast_1d(a.min(0)).tolist(); r['max']=np.atleast_1d(a.max(0)).tolist()
    acc.append(r); return len(acc)-1
# mesh
nl=len(me.loops); vi=np.empty(nl,np.int32); me.loops.foreach_get('vertex_index',vi); co=np.empty(len(me.vertices)*3,np.float32); me.vertices.foreach_get('co',co); co=co.reshape(-1,3); uv=np.empty(nl*2,np.float32); me.uv_layers['UVMap'].data.foreach_get('uv',uv); uv=uv.reshape(-1,2); no=np.empty(nl*3,np.float32); me.corner_normals.foreach_get('vector',no); no=no.reshape(-1,3); mi=np.empty(len(me.polygons),np.int32); me.polygons.foreach_get('material_index',mi); assert nl==3*len(mi)
gmap={g.index:ix[g.name] for g in ob.vertex_groups if g.name in ix}; jo=np.zeros((len(co),8),np.uint16); we=np.zeros((len(co),8),np.float32)
for v in me.vertices:
    g=sorted(((x.weight,gmap[x.group]) for x in v.groups if x.weight>0 and x.group in gmap),reverse=True)[:8]
    for k,(w,j) in enumerate(g): jo[v.index,k]=j; we[v.index,k]=w
s=we.sum(1,keepdims=True); assert (s>0).all(); we/=s; print('influences',(we>0).sum(1).max(),flush=True); prims=[]
for m in range(2):
    l=np.nonzero(np.repeat(mi==m,3))[0]; key=np.c_[vi[l],np.round(uv[l]*65536).astype(np.int64),np.round(no[l]*512).astype(np.int64)]; _,first,ind=np.unique(key,axis=0,return_index=True,return_inverse=True); f=l[first]; v=vi[f]
    at={'POSITION':put((co[v]@C.T).astype(np.float32),5126,'VEC3',34962,True),'NORMAL':put((lambda q:(q/np.linalg.norm(q,axis=1,keepdims=True)).astype(np.float32))(no[f]@C.T),5126,'VEC3',34962),'TEXCOORD_0':put(np.c_[uv[f,0],1-uv[f,1]].astype(np.float32),5126,'VEC2',34962)}
    for k in range(2): at[f'JOINTS_{k}']=put(jo[v][:,4*k:4*k+4],5123,'VEC4',34962); at[f'WEIGHTS_{k}']=put(we[v][:,4*k:4*k+4],5126,'VEC4',34962)
    prims.append({'attributes':at,'indices':put(ind.astype(np.uint32).ravel(),5125,'SCALAR',34963),'material':m}); print(me.materials[m].name,'verts',len(f),'tris',len(l)//3,flush=True)
G=conj(REST); IB=inv(G); loc=np.array([G[i] if p<0 else inv(G[p])@G[i] for i,p in enumerate(par)]); nodes=[]
for i,n in enumerate(nm):
    ch=[k for k,p in enumerate(par) if p==i]; nodes.append({'name':n,'translation':loc[i,:3,3].tolist(),'rotation':quat(loc[i,:3,:3]).tolist(),**({'children':ch} if ch else {})})
roots=[i for i,p in enumerate(par) if p<0]; nodes.append({'name':'CarrierCrew','mesh':0,'skin':0})
skin={'joints':list(range(J)),'inverseBindMatrices':put(np.swapaxes(IB,1,2).astype(np.float32).reshape(-1,16),5126,'MAT4')}
if len(roots)==1: skin['skeleton']=roots[0]
tm=put((np.arange(N+1)/FPS).astype(np.float32),5126,'SCALAR',None,True); anims=[]; POSE={k:v for k,v in np.load(H+'/poses.npz').items()}; assert set(map(str,POSE['bones']))=={n for n,h in zip(nm,helper) if not h}
for role in ('Shooter','Director','Checker'):
    W=np.zeros((N+1,J,4,4)); K=POSE[role.lower()]; K[N]=K[0]
    for k,n in enumerate(POSE['bones']): W[:,ix[str(n)]]=K[:,k]@REST[ix[str(n)]]
    T=np.load(f'{H}/{PRE}_{role.lower()}.npz')['T'].astype(float); T=np.concatenate([T,T[:1]]); hp=[i for i in range(J) if helper[i]]; M=np.zeros((N+1,len(hp),4,4)); M[...,:3,:]=T[:,[int(nm[i][1:]) for i in hp]]; M[...,3,3]=1; W[:,hp]=M@REST[hp]
    g=conj(W); L=np.empty_like(g)
    for i,p in enumerate(par): L[:,i]=g[:,i] if p<0 else inv(g[:,p])@g[:,i]
    q=quat(L[...,:3,:3]); s=np.cumprod(np.where((q[1:]*q[:-1]).sum(-1)<0,-1,1),0); q[1:]*=s[...,None]; sam=[]; chn=[]
    print(role,'loop mm',round(1000*float(np.abs(L[-1,:,:3,3]-L[0,:,:3,3]).max()),3),'helper offset max cm',round(100*float(np.linalg.norm(L[:,hp][:,:,:3,3]-loc[hp][:,:3,3],axis=2).max()),1),flush=True)
    for i in range(J):
        for path,data,ty in (('rotation',q[:,i],'VEC4'),('translation',L[:,i,:3,3],'VEC3')):
            if path=='translation' and np.abs(data-loc[i,:3,3]).max()<1e-6: continue
            sam.append({'input':tm,'output':put(data.astype(np.float32),5126,ty),'interpolation':'LINEAR'}); chn.append({'sampler':len(sam)-1,'target':{'node':i,'path':path}})
    anims.append({'name':'Crew_'+role,'samplers':sam,'channels':chn})
doc={'asset':{'version':'2.0','generator':'stage_crew.py'},'scene':0,'scenes':[{'nodes':roots+[J]}],'nodes':nodes,'meshes':[{'name':'CarrierCrew','primitives':prims}],'skins':[skin],'materials':[{'name':m.name,'pbrMetallicRoughness':{'metallicFactor':0,'roughnessFactor':.8}} for m in me.materials],'animations':anims,'accessors':acc,'bufferViews':views,'buffers':[{'byteLength':0}]}
while len(blob)%4: blob.append(0)
doc['buffers'][0]['byteLength']=len(blob); j=json.dumps(doc,separators=(',',':')).encode(); j+=b' '*(-len(j)%4)
open(out,'wb').write(struct.pack('<4sII',b'glTF',2,28+len(j)+len(blob))+struct.pack('<I4s',len(j),b'JSON')+j+struct.pack('<I4s',len(blob),b'BIN\0')+bytes(blob)); print('EXPORTED',out,round(len(blob)/1e6,1),'MB joints',J,round(time.time()-t0,1))
