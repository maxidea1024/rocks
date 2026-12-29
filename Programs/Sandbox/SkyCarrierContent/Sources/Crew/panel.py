# -b crew7c.blend -P panel.py -- read|write : read saves the vest and the shirt with their weights for hug.py -> vest.npz; write gives the vest, and what is sewn on it, the two bones of hug.npz -> crew7d.blend
import bpy,sys,os,numpy as np
from mathutils.kdtree import KDTree
H=os.environ['CREW_WORK']; O=bpy.data.objects; rig=O['Rig']; nm=[b.name for b in rig.data.bones]
def vecs(m): a=np.empty(len(m.vertices)*3,np.float32); m.vertices.foreach_get('co',a); return a.reshape(-1,3)
if sys.argv[-1]=='read':
    out={'bones':np.array(nm)}
    for n in ('Vest','Jersey'):
        o=O[n]; m=o.data; g={x.index:nm.index(x.name) for x in o.vertex_groups if x.name in nm}; J=np.zeros((len(m.vertices),8),np.int16); W=np.zeros((len(m.vertices),8),np.float32)
        for v in m.vertices:
            for k,(w,j) in enumerate(sorted(((x.weight,g[x.group]) for x in v.groups if x.group in g and x.weight>0),reverse=True)[:8]): J[v.index,k]=j; W[v.index,k]=w
        m.calc_loop_triangles(); out.update({n+'_co':vecs(m),n+'_J':J,n+'_W':W/W.sum(1,keepdims=True),n+'_tri':np.array([t.vertices[:] for t in m.loop_triangles])})
    np.savez(H+'/vest.npz',**out); print('READ',{k:v.shape for k,v in out.items()}); raise SystemExit(0)
S=np.load(H+'/hug.npz')['share']; V=vecs(O['Vest'].data); first=sum(n[0]=='H' and n[1:].isdigit() for n in nm); names=[f'H{first+b:03d}' for b in range(S.shape[1])]
bpy.context.view_layer.objects.active=rig; rig.select_set(True); bpy.ops.object.mode_set(mode='EDIT')
for b,n in enumerate(names): c=(S[:,b]@V)/S[:,b].sum(); e=rig.data.edit_bones.new(n); e.head=c; e.tail=c+np.array([0,0,.02]); e.parent=rig.data.edit_bones['Chest']; e.use_connect=False
bpy.ops.object.mode_set(mode='OBJECT'); tree=KDTree(len(V)); [tree.insert(v,i) for i,v in enumerate(V)]; tree.balance()
def give(o,s):      # the bones take their share, the others keep their proportions
    gs=[o.vertex_groups.new(name=n) for n in names]; most=0
    for v in o.data.vertices:
        t=s[v.index].copy(); t[t<.01]=0
        if not t.any(): continue
        for x in list(v.groups): x.weight*=1-t.sum()
        for g,w in zip(gs,t):
            if w>0: g.add([v.index],float(w),'REPLACE')
        most=max(most,len(v.groups))
    print('GIVE',o.name,'points',int((s.sum(1)>.01).sum()),'of',len(s),'most',round(float(s.sum(1).max()),2),'influences',most)
give(O['Vest'],S)
for n in ('Piping','Tape','Pockets','Belt','Radio','Buckle','Snaps'):
    o=O.get(n)
    if o is None: print('no part',n); continue
    m=o.data; X=vecs(m); s=np.zeros((len(X),S.shape[1]))
    for i,x in enumerate(X):
        near=[(j,d) for _,j,d in tree.find_n(x,4) if d<.035]
        if near: w=np.array([1/(d+.002) for _,d in near]); s[i]=w@S[[j for j,_ in near]]/w.sum()
    if n in ('Radio','Buckle','Snaps'):     # what is solid moves as one
        up=list(range(len(X)))
        def root(a):
            while up[a]!=a: up[a]=up[up[a]]; a=up[a]
            return a
        for e in m.edges: a,b=map(root,e.vertices); up[a]=b
        r=np.array([root(i) for i in range(len(X))])
        for k in np.unique(r): s[r==k]=s[r==k].mean(0)
    give(o,s)
bpy.ops.wm.save_as_mainfile(filepath=H+'/crew7d.blend'); print('PANEL bones',names)
