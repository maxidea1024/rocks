# one flight deck crew member, assembled on the CC0 body in its rest pose
import os,bpy,bmesh,sys,math,time
from mathutils import Vector,Matrix,noise
from mathutils.bvhtree import BVHTree
import numpy as np
OUT=os.environ['CREW_WORK']; SRC=os.environ['CREW_BODY']
bpy.ops.wm.read_factory_settings(use_empty=True)
with bpy.data.libraries.load(SRC,link=False) as (a,b): b.objects=['GEO-body_male_realistic']
body=b.objects[0]; sc=bpy.context.scene; col=sc.collection; col.objects.link(body); body.location=(0,0,0)
def applied(o,lv):
    m=[x for x in o.modifiers if x.type=='MULTIRES'][0]; m.levels=lv; dg=bpy.context.evaluated_depsgraph_get(); dg.update(); return bpy.data.meshes.new_from_object(o.evaluated_get(dg),depsgraph=dg)
me=applied(body,1); fine=applied(body,2); col.objects.unlink(body)
clamp=lambda t:max(0.,min(1.,t)); lerp=lambda a,b,t:a+(b-a)*clamp(t); ss=lambda a,b,x:(lambda t:t*t*(3-2*t))(clamp((x-a)/(b-a)))
def add(name,mesh): o=bpy.data.objects.new(name,mesh); col.objects.link(o); return o
def smooth_shade(o):
    for p in o.data.polygons: p.use_smooth=True
SH=Vector((.19,.02,1.40)); WR=Vector((.392,-.02,.874)); D=(WR-SH); L=D.length; D/=L
armt=lambda p:(Vector((abs(p[0]),p[1],p[2]))-SH).dot(D)/L
def isarm(p): x=abs(p[0]); return p[2]>.69 and ((x>.21 and p[2]<1.28) or (x>.245 and p[2]<1.40))
def slimmer(mesh,rounds):
    """The scanned model is a body builder; the upper arms lose up to a sixth of their girth towards the bone, so a sleeve over them is no balloon."""
    n=len(mesh.vertices); X=np.empty(n*3); mesh.vertices.foreach_get('co',X); X=X.reshape(-1,3); e=np.empty(len(mesh.edges)*2,np.int64); mesh.edges.foreach_get('vertices',e); e=e.reshape(-1,2); deg=np.maximum(np.bincount(e.ravel(),minlength=n),1)
    a=np.array([float(isarm(p)) for p in X])
    for _ in range(rounds): a=.5*a+.5*(np.bincount(e[:,0],a[e[:,1]],n)+np.bincount(e[:,1],a[e[:,0]],n))/deg
    Q=np.c_[np.abs(X[:,0]),X[:,1:]]; J=[np.array(q) for q in ((.180,.012,1.378),(.271,.003,1.140),(.375,-.064,.884))]; best=np.full(n,9.); C=Q.copy(); T=np.zeros(n)
    for i in (0,1): d=J[i+1]-J[i]; t=np.clip((Q-J[i])@d/(d@d),0,1); c=J[i]+t[:,None]*d; r=np.linalg.norm(Q-c,axis=1); m=r<best; best[m]=r[m]; C[m]=c[m]; T[m]=i+t[m]
    k=np.interp(T,(0,.15,.35,.65,.9,1.1,1.35),(.03,.11,.16,.15,.11,.06,0))*a; Q+=(C-Q)*k[:,None]; Q[:,0]*=np.where(X[:,0]<0,-1,1); mesh.vertices.foreach_set('co',Q.ravel()); mesh.update()
slimmer(me,25); slimmer(fine,90)
def islands(bm):
    seen=set(); r=[]
    for v in bm.verts:
        if v in seen: continue
        st=[v]; seen.add(v); isl=[]
        while st:
            q=st.pop(); isl.append(q)
            for e in q.link_edges:
                w=e.other_vert(q)
                if w not in seen: seen.add(w); st.append(w)
        r.append(isl)
    return sorted(r,key=len,reverse=True)
def cut(src,keep,count=1,it=14,edge=10):
    bm=bmesh.new(); bm.from_mesh(src); bmesh.ops.delete(bm,geom=[f for f in bm.faces if not keep(f.calc_center_median())],context='FACES')
    bs={v for i in islands(bm)[:count] for v in i}; bmesh.ops.delete(bm,geom=[v for v in bm.verts if v not in bs],context='VERTS')
    org=bm.verts.layers.float_vector.new('org')
    for v in bm.verts: v[org]=v.co  # where on the body the cloth comes from: rig6 reads the weights there
    for _ in range(it): bmesh.ops.smooth_vert(bm,verts=[v for v in bm.verts if not v.is_boundary],factor=.5,use_axis_x=True,use_axis_y=True,use_axis_z=True)
    for _ in range(edge):
        n={}
        for v in bm.verts:
            if v.is_boundary:
                nb=[e.other_vert(v).co for e in v.link_edges if e.is_boundary]
                if len(nb)==2: n[v]=(v.co*2+nb[0]+nb[1])/4
        for v,c in n.items(): v.co=c
    bm.normal_update(); return bm
def finer(bm): bmesh.ops.subdivide_edges(bm,edges=bm.edges[:],cuts=1,use_grid_fill=True); bm.normal_update(); return bm
def shell(bm,off):
    d={v:v.co+v.normal*off(v.co) for v in bm.verts}
    for v,c in d.items(): v.co=c
    bm.normal_update()
def done(name,bm): m=bpy.data.meshes.new(name); bm.to_mesh(m); bm.free(); o=add(name,m); smooth_shade(o); return o
def bake(o):
    dg=bpy.context.evaluated_depsgraph_get(); dg.update(); m=bpy.data.meshes.new_from_object(o.evaluated_get(dg),depsgraph=dg); o.modifiers.clear(); o.data=m; smooth_shade(o); return o
def tube(name,pts,r,cyc=False,res=3):
    c=bpy.data.curves.new(name,'CURVE'); c.dimensions='3D'; c.bevel_depth=r; c.bevel_resolution=res; s=c.splines.new('POLY'); s.points.add(len(pts)-1); s.use_cyclic_u=cyc
    for i,p in enumerate(pts): s.points[i].co=(*p,1)
    o=add(name,c); dg=bpy.context.evaluated_depsgraph_get(); dg.update(); m=bpy.data.meshes.new_from_object(o.evaluated_get(dg),depsgraph=dg); bpy.data.objects.remove(o); return m
def join(name,meshes):
    bm=bmesh.new()
    for m in meshes: bm.from_mesh(m)
    return done(name,bm)
def spline(P,n):
    P=[Vector(p) for p in P]; r=[]
    for i in range(n):
        t=i/(n-1)*(len(P)-1); k=min(int(t),len(P)-2); f=t-k; a,b,c,d=P[max(k-1,0)],P[k],P[k+1],P[min(k+2,len(P)-1)]
        r.append(.5*((2*b)+(c-a)*f+(2*a-5*b+4*c-d)*f*f+(3*b-a-3*c+d)*f**3))
    return r
def bvh(*os):
    bm=bmesh.new()
    for o in os: bm.from_mesh(o.data)
    t=BVHTree.FromBMesh(bm); bm.free(); return t
def ribbon(name,pts,nrm,w,th): # pts centre line, nrm outward normals, w along the binormal
    bm=bmesh.new(); rows=[]
    for i,p in enumerate(pts):
        t=(pts[min(i+1,len(pts)-1)]-pts[max(i-1,0)]).normalized(); n=nrm[i].normalized(); u=t.cross(n).normalized(); rows.append([bm.verts.new(p+u*w*s+n*(th*h)) for s,h in ((-.5,0),(-.5,1),(-.17,1.15),(.17,1.15),(.5,1),(.5,0))])
    for a,b in zip(rows,rows[1:]):
        for k in range(6): bm.faces.new((a[k],a[(k+1)%6],b[(k+1)%6],b[k]))
    bm.faces.new(rows[0][::-1]); bm.faces.new(rows[-1]); bmesh.ops.recalc_face_normals(bm,faces=bm.faces); m=bpy.data.meshes.new(name); bm.to_mesh(m); bm.free(); return m
NT,NZ=72,62; EZ0=.90; tab=np.zeros((NZ,NT))
for v in fine.vertices:
    p=v.co
    if EZ0<=p.z<1.52 and not isarm(p) and abs(p.x)<.21:
        r=math.hypot(p.x,p.y+.02); k=int((p.z-EZ0)/.01); a=int((math.atan2(p.x,-(p.y+.02))/(2*math.pi)+.5)*NT)%NT; tab[min(k,NZ-1),a]=max(tab[min(k,NZ-1),a],r)
for k in range(NZ):
    row=tab[k]
    if (row==0).any() and (row>0).any(): i=np.arange(NT); g=row>0; tab[k]=np.interp(i,np.r_[i[g]-NT,i[g],i[g]+NT],np.r_[row[g],row[g],row[g]])
env=tab.copy()
for k in range(NZ):
    z=EZ0+k*.01; w=[tab[j]*(1-.55*abs(j-k)*.01) for j in range(max(0,k-20),min(NZ,k+10)) if EZ0+j*.01<1.36 or j==k]; env[k]=np.max(w+[tab[k]],0) if z<1.36 else tab[k]
for _ in range(6): env=(env+np.roll(env,1,1)+np.roll(env,-1,1))/3; e=np.pad(env,((1,1),(0,0)),'edge'); env=(e[:-2]+2*e[1:-1]+e[2:])/4
def envr(p):
    a=((math.atan2(p.x,-(p.y+.02))/(2*math.pi)+.5)*NT-.5)%NT; k=max(0,min(NZ-1.001,(p.z-EZ0)/.01-.5)); a0=int(a); k0=int(k); fa,fk=a-a0,k-k0; g=lambda i,j:env[i,j%NT]
    return (g(k0,a0)*(1-fa)+g(k0,a0+1)*fa)*(1-fk)+(g(k0+1,a0)*(1-fa)+g(k0+1,a0+1)*fa)*fk
def span(bm,off,sel):
    for v in bm.verts:
        p=v.co
        if not sel(p): continue
        r=math.hypot(p.x,p.y+.02); w=ss(1.42,1.30,p.z); t=max(r,envr(p)+off(p)); f=1+(t/r-1)*w; v.co=Vector((p.x*f,(p.y+.02)*f-.02,p.z))
    bm.normal_update()
def patch(name,T,x0,x1,z0,z1,front,h,edge=.006,n=36,rad=.010,puff=0,base=.0005,flat=8):
    cx,cz=(x0+x1)/2,(z0+z1)/2; hx,hz=(x1-x0)/2,(z1-z0)/2; dy=1 if front else -1; X=np.zeros((n+1,n+1)); Z=X.copy(); Y=np.full((n+1,n+1),np.nan)
    for j in range(n+1):
        for i in range(n+1):
            u,w=i/n*2-1,j/n*2-1; qx,qz=u*hx,w*hz; ax,az=abs(qx)-(hx-rad),abs(qz)-(hz-rad)
            if ax>0 and az>0: l=math.hypot(ax,az); k=min(1,rad/l) if l else 1; qx=math.copysign(hx-rad+ax*k,qx); qz=math.copysign(hz-rad+az*k,qz)
            X[j,i]=cx+qx; Z[j,i]=cz+qz; hit=T.ray_cast(Vector((cx+qx,-.6*dy,cz+qz)),Vector((0,dy,0)))
            if hit[0]: Y[j,i]=-hit[0].y*dy
    if np.isnan(Y).all(): raise RuntimeError(name)
    Y=np.where(np.isnan(Y),np.nanmin(Y),Y); S=Y.copy()
    for _ in range(flat):
        for ax in (0,1): e=np.pad(S,[(1,1) if a==ax else (0,0) for a in (0,1)],'edge'); S=(np.take(e,range(0,n+1),ax)+2*S+np.take(e,range(2,n+3),ax))/4
    S=np.maximum(S,Y-.0015)
    for _ in range(2):
        for ax in (0,1): e=np.pad(S,[(1,1) if a==ax else (0,0) for a in (0,1)],'edge'); S=(np.take(e,range(0,n+1),ax)+2*S+np.take(e,range(2,n+3),ax))/4
    bm=bmesh.new(); G=[]
    for j in range(n+1):
        row=[]
        for i in range(n+1):
            u,w=i/n*2-1,j/n*2-1; d=min(hx-abs(X[j,i]-cx),hz-abs(Z[j,i]-cz)); e=math.sqrt(clamp(d/edge)) if edge else 1
            a,b=max(i-1,0),min(i+1,n); c,g=max(j-1,0),min(j+1,n); N3=Vector((-(S[j,b]-S[j,a])/max(1e-5,X[j,b]-X[j,a]),1,-(S[g,i]-S[c,i])/max(1e-5,Z[g,i]-Z[c,i]))).normalized(); o=(base+h*e+puff*(1-u*u)*(1-w*w)) if (0<i<n and 0<j<n) else -.004
            row.append(bm.verts.new((X[j,i]+N3.x*o,-(S[j,i]+N3.y*o)*dy,Z[j,i]+N3.z*o)))
        G.append(row)
    for a,b in zip(G,G[1:]):
        for i in range(n): bm.faces.new((a[i],a[i+1],b[i+1],b[i]) if front else (b[i],b[i+1],a[i+1],a[i]))
    m=bpy.data.meshes.new(name); bm.to_mesh(m); bm.free(); return m
# ---- hands and feet
# A thin leather glove: 1.8 mm over the skin. It covers the nails, folds on the palm side of the joints only and has a seam down both sides of every finger.
MCP=[Vector(p) for p in ((.411,-.126,.815),(.420,-.109,.800),(.422,-.090,.798),(.412,-.068,.796))]
JT=[(Vector(p),r) for p,r in (((.419,-.149,.781),1),((.420,-.160,.759),.7),((.431,-.127,.762),1),((.432,-.137,.736),.7),((.430,-.099,.758),1),((.427,-.107,.731),.7),((.420,-.064,.761),1),((.424,-.063,.737),.7),((.369,-.135,.837),.8))]
TIP=[Vector(p) for p in ((.368,-.178,.806),(.418,-.171,.742),(.433,-.147,.719),(.428,-.116,.713),(.426,-.065,.721))]
FD=Vector((.12,-.35,-.93)).normalized(); half=lambda p:Vector((abs(p.x),p.y,p.z))
bm=cut(fine,lambda p:isarm(p) and armt(p)>.90,2,1,6)
tips=[v for v in bm.verts if min((half(v.co)-t).length for t in TIP)<.021]
for _ in range(22): bmesh.ops.smooth_vert(bm,verts=tips,factor=.5,use_axis_x=True,use_axis_y=True,use_axis_z=True)
bm.normal_update()
def glv(v):
    p=half(v.co); n=Vector((v.normal.x*(1 if v.co.x>0 else -1),v.normal.y,v.normal.z)); near=min((p-t).length for t in TIP); o=.0004+.0011*ss(.021,.008,near); out=min((p-m).dot(FD) for m in MCP)
    for j,r in JT:
        d=(p-j).length
        if d<.017: t=(p-j).dot(FD)+.0012*noise.noise(p*150); o-=.0009*r*ss(.1,.6,-n.x)*(math.exp(-(t/.0010)**2)+.6*math.exp(-((t-.0038)/.0009)**2))*ss(.017,.011,d)
    o+=.0008*math.exp(-(n.x/.14)**2)*ss(.012,.022,out)*ss(.004,.010,near)
    return o+.0005*noise.noise(Vector((p.x*70,p.y*70,p.z*110)))+.0003*noise.noise(p*190)*ss(.3,-.1,abs(n.x)-.4)
gd={v:v.co+v.normal*glv(v) for v in bm.verts}
for v,c in gd.items(): v.co=c
gl=done('Gloves',bm); s=gl.modifiers.new('s','SOLIDIFY'); s.thickness=.0014; s.offset=1; bake(gl)
parts=[]; soles=[]; laces=[]
for sx in (1,-1):
    P=[v.co.copy() for v in fine.vertices if v.co.x*sx>.02 and v.co.z<.26]
    bm=bmesh.new(); bm.from_mesh(fine); bmesh.ops.delete(bm,geom=[v for v in bm.verts if not(v.co.x*sx>.02 and v.co.z<.26)],context='VERTS'); bmesh.ops.holes_fill(bm,edges=[e for e in bm.edges if e.is_boundary]); bm.normal_update()
    for v in bm.verts: v.co+=v.normal*lerp(.007,.011,v.co.z/.1)
    for sel,up in ((lambda p:p.y<-.02 and p.z<.08,.012),(lambda p:p.y>.02 and p.z<.10,.0)):
        h=bmesh.new()
        for p in P:
            if sel(p): h.verts.new(p+Vector((0,-.006 if p.y<-.02 else .004,0))); 
        for p in P:
            if up and sel(p) and p.y<-.075: h.verts.new(p+Vector((0,-.006,up)))
        r=bmesh.ops.convex_hull(h,input=h.verts); bmesh.ops.delete(h,geom=[g for g in r['geom_interior'] if isinstance(g,bmesh.types.BMVert)],context='VERTS'); m=bpy.data.meshes.new('h'); h.to_mesh(m); h.free(); bm.from_mesh(m)
    m=bpy.data.meshes.new('boot'); bm.to_mesh(m); bm.free(); o=add('b',m); r=o.modifiers.new('r','REMESH'); r.mode='VOXEL'; r.voxel_size=.0042; k=o.modifiers.new('k','SMOOTH'); k.factor=.5; k.iterations=16; bake(o)
    for v in o.data.vertices: v.co.z=max(v.co.z,-.004)
    parts.append(o); T=bvh(o)
    # sole from the outline of the boot
    q=[Vector((v.co.x,v.co.y)) for v in o.data.vertices if v.co.z<.02]; cx=sum(p.x for p in q)/len(q); ys=[p.y for p in q]; y0,y1=min(ys),max(ys); out=[]
    N=90; c0=Vector((cx,(y0+y1)/2))
    H=[]
    for i in range(N):
        a=2*math.pi*i/N; d=Vector((math.cos(a)*.55,math.sin(a))).normalized(); best=max((p for p in q if (p-c0).length>1e-6),key=lambda p:(p-c0).normalized().dot(d)*10+(p-c0).length); H.append(best-c0)
    for _ in range(4): H=[(H[i-1]+H[i]*2+H[(i+1)%N])/4 for i in range(N)]
    bm=bmesh.new(); rings=[]
    def bot(y): return -.032 if (y<-.035 or y>.03) else -.032+.013*min(1,min(y+.035,.03-y)/.008)
    for z,g in ((.006,.0005),(.004,.0045),(-.002,.0055),(-.006,.0045),(-.009,.0058),(None,.0052),(None,-.002)):
        rings.append([bm.verts.new((c0.x+h.x+h.normalized().x*g,c0.y+h.y+h.normalized().y*g,(bot(c0.y+h.y) if g>0 else bot(c0.y+h.y)-.0) if z is None else z)) for h in H])
    for A,B in zip(rings,rings[1:]):
        for i in range(N): bm.faces.new((A[i],A[(i+1)%N],B[(i+1)%N],B[i]))
    bm.faces.new(rings[-1][::-1]); bmesh.ops.recalc_face_normals(bm,faces=bm.faces); m=bpy.data.meshes.new('sole'); bm.to_mesh(m); bm.free(); soles.append(m)
    # laces over the instep
    ax=.171*sx; rows=[]
    for i in range(9):
        t=i/8; o0=Vector((lerp(.205,.171,t)*sx,lerp(-.075,-.02,t**.8)-.1,lerp(.13,.30,t))); tgt=Vector((lerp(.200,.171,t)*sx,lerp(-.045,.055,t),lerp(.045,.205,t))); row=[]
        for s in (-1,1):
            off=Vector((s*.0145,0,0)); h=T.ray_cast(o0+off,(tgt-o0).normalized())
            if h[0]: row.append((h[0]+h[1]*.0016,h[1]))
        if len(row)==2: rows.append(row)
    for a,b in zip(rows,rows[1:]):
        for i in (0,1):
            p,q2=a[i][0],b[1-i][0]; n=(a[i][1]+b[1-i][1]).normalized(); laces.append(tube('l',[p,p.lerp(q2,.5)+n*.0035,q2],.0017))
    for r in rows:
        for p,n in r:
            bmx=bmesh.new(); bmesh.ops.create_uvsphere(bmx,u_segments=10,v_segments=6,radius=.0036,matrix=Matrix.Translation(p-n*.001)); m=bpy.data.meshes.new('e'); bmx.to_mesh(m); bmx.free(); laces.append(m)
boots=join('Boots',[o.data for o in parts]); [bpy.data.objects.remove(o) for o in parts]; join('Soles',soles); join('Laces',laces)
# ---- trousers
bt=finer(cut(me,lambda p:.075<p.z<1.0 and not isarm(p) and abs(p.x)<.3)); shell(bt,lambda p:lerp(.014,.010,(p.z-.9)/.1))
AX=((.07,.171,.050),(.30,.156,.052),(.48,.130,.006),(.72,.106,-.004))
def axis(z):
    for a,b in zip(AX,AX[1:]):
        if z<=b[0]: t=clamp((z-a[0])/(b[0]-a[0])); return lerp(a[1],b[1],t),lerp(a[2],b[2],t)
    return AX[-1][1:]
for v in bt.verts:
    z=v.co.z
    if z<.80:
        s=1 if v.co.x>0 else -1; ax,ay=axis(z); dx=v.co.x*s-ax; dy=v.co.y-ay; r=math.hypot(dx,dy) or 1e-5; want=lerp(.084,.080,(z-.08)/.3) if z<.40 else lerp(.080,.104,(z-.40)/.35)
        nr=max(r+.002,lerp(r,want,1-ss(.62,.80,z))); f=nr/r; v.co.x=s*max(.006,ax+dx*f); v.co.y=ay+dy*f
tr=done('Trousers',bt)
# ---- jersey, tucked into the trousers
bj=cut(me,lambda p:(isarm(p) and armt(p)<.985) or (not isarm(p) and .93<p.z<1.468+(p.y+.08)*.25),1,34); finer(bj); shell(bj,lambda p:lerp(.008,.005,armt(p)**2) if isarm(p) else lerp(lerp(.002,.020,(p.z-.98)/.10),.006,(p.z-1.33)/.12)); span(bj,lambda p:.012*ss(.97,1.05,p.z),lambda p:not isarm(p) and p.z>1.0); je=done('Jersey',bj)
def pin(o,fn):
    g=o.vertex_groups.new(name='pin')
    for v in o.data.vertices:
        w=fn(v.co)
        if w>0: g.add([v.index],w,'REPLACE')
pin(tr,lambda p:1 if p.z>.965 else 0); pin(je,lambda p:1 if (isarm(p) and armt(p)>.96) or (not isarm(p) and (p.z>1.447+(p.y+.08)*.25 or p.z<.985)) else 0)
def cloth(o,shrink,bend=.35,dist=.004,stiff=22,selfc=True):
    m=o.modifiers.new('Cloth','CLOTH'); s=m.settings; s.quality=7; s.mass=.32; s.air_damping=2; s.vertex_group_mass='pin'; s.pin_stiffness=1; s.tension_stiffness=s.compression_stiffness=stiff; s.shear_stiffness=9; s.bending_stiffness=bend; s.bending_damping=.6
    s.tension_damping=s.compression_damping=s.shear_damping=6; s.shrink_min=shrink; c=m.collision_settings; c.use_collision=True; c.distance_min=dist; c.collision_quality=3; c.use_self_collision=selfc; c.self_distance_min=.0022; c.self_friction=4; m.point_cache.frame_end=F
F=50; colliders=[]
def collider(m,th=.003):
    o=add('Col',m); o.modifiers.new('c','COLLISION'); o.collision.thickness_outer=th; o.collision.cloth_friction=8; colliders.append(o)
collider(me); collider(boots.data.copy())

g={}
for o,k in ((tr,'tr'),(je,'je')): a=np.empty(len(o.data.vertices)*3,np.float32); o.data.vertices.foreach_get('co',a); g[k]=a; g[k+'pin']=np.array([(v.groups[0].weight if len(v.groups) else 0) for v in o.data.vertices],np.float32)
np.savez(OUT+'/pre6.npz',**g)
cloth(tr,-.045,.9); cloth(je,-.085,.16); sc.frame_end=F; t=time.time()
CA=OUT+'/sim5.npz'; S6=[OUT+f'/sim6_{k}.npz' for k in ('tr','je')]; Cc={k:np.load(f)[k] for k,f in zip(('tr','je'),S6)} if all(map(os.path.exists,S6)) else np.load(CA) if os.path.exists(CA) else None
if Cc is not None and len(Cc['tr'])==len(tr.data.vertices)*3 and len(Cc['je'])==len(je.data.vertices)*3:
    for o,k in ((tr,'tr'),(je,'je')): o.modifiers.clear(); o.data.vertices.foreach_set('co',Cc[k]); o.data.update()
else:
    for f in range(1,F+1): sc.frame_set(f)
    bake(tr); bake(je); g={}
    for o,k in ((tr,'tr'),(je,'je')): a=np.empty(len(o.data.vertices)*3,np.float32); o.data.vertices.foreach_get('co',a); g[k]=a
    np.savez(CA,**g)
print('SIM1',round(time.time()-t,1)); sc.frame_set(1)
# ---- float coat
def armhole(p): # rounded armhole in the side view of the shoulder
    x=abs(p.x); return x>.155+.035*ss(1.30,1.16,p.z) if p.z>1.13 else False
bv=cut(me,lambda p:not isarm(p) and .955<p.z<1.412+(p.y+.085)*.42 and abs(p.x)<.24 and not (p.z>1.16 and abs(p.x)>lerp(.205,.158,(p.z-1.16)/.10)),1,40,18)
shell(bv,lambda p:lerp(.040,.030,(p.z-1.0)/.3)-.016*ss(1.38,1.46,p.z))
span(bv,lambda p:.034,lambda p:True)
fe=[e for e in bv.edges if all(abs(v.co.x)<.0035 and v.co.y<0 for v in e.verts)]; print('FRONT',len(fe)); bmesh.ops.split_edges(bv,edges=fe); bv.normal_update()
for v in bv.verts:
    if v.is_boundary and abs(v.co.x)<.0035 and v.co.y<0: sg=1 if sum(f.calc_center_median().x for f in v.link_faces)>0 else -1; v.co.x=sg*.0025
ve=done('Vest',bv); pin(ve,lambda p:.0)
for o in colliders: o.collision.thickness_outer=.016
g=ve.vertex_groups['pin']; g.add([v.index for v in ve.data.vertices if v.co.z>1.415],.5,'REPLACE'); g.add([v.index for v in ve.data.vertices if v.co.y<0 and abs(v.co.x)<.012],.6,'REPLACE')
F=26; cloth(ve,-.015,4,.012,40,False); t=time.time()
for f in range(1,F+1): sc.frame_set(f)
print('SIM2',round(time.time()-t,1)); bake(ve)
bm=bmesh.new(); bm.from_mesh(ve.data); bm.normal_update()
def pad(p):
    a=0
    if p.y<0:
        x=abs(p.x); a+=.013*ss(.028,.040,x)*ss(.150,.138,x)*ss(1.005,1.017,p.z)*ss(1.125,1.113,p.z)   # lower pocket
        a+=.007*ss(.030,.040,x)*ss(.128,.118,x)*ss(1.16,1.17,p.z)*ss(1.285,1.275,p.z)                 # chest pocket
    else: a+=.006*ss(.135,.120,abs(p.x))*ss(1.06,1.08,p.z)*ss(1.36,1.34,p.z)
    return a
shell(bm,lambda p:.004*ss(.135,.120,abs(p.x))*ss(1.06,1.08,p.z)*ss(1.36,1.34,p.z) if p.y>0 else 0)
for v in bm.verts: v.co+=v.normal*.0035*noise.fractal(v.co*Vector((9,9,16)) if False else Vector((v.co.x*9,v.co.y*9,v.co.z*17)),1,2,3)
bnd=[e for e in bm.edges if e.is_boundary]; loops=[]; left=set(bnd)
while left:
    e=left.pop(); lp=[e.verts[0],e.verts[1]]
    while True:
        n=[x for x in lp[-1].link_edges if x in left]
        if not n: break
        left.discard(n[0]); lp.append(n[0].other_vert(lp[-1]))
    if len(lp)>30: loops.append([v.co+v.normal*.006 for v in lp])
TI=BVHTree.FromBMesh(bm); np_=0
for v in je.data.vertices:
    p=v.co
    if .98<p.z<1.40 and abs(p.x)<.235:
        h=TI.find_nearest(p,.07)
        if h[0] and (p-h[0]).dot(h[1])>-.004 and h[1].z<.7: v.co=h[0]-h[1]*.005; np_+=1
print('SIM push',np_)
bm.to_mesh(ve.data); bm.free(); s=ve.modifiers.new('s','SOLIDIFY'); s.thickness=.012; s.offset=1; s.use_even_offset=False; b=ve.modifiers.new('u','SUBSURF'); b.levels=b.render_levels=1; bake(ve)
def relax(P,n=6):
    for _ in range(n): P=[P[0]]+[(P[i-1]+P[i]*2+P[i+1])/4 for i in range(1,len(P)-1)]+[P[-1]]
    return P
join('Piping',[tube('p',relax(l),.0066) for l in loops])
TV=bvh(ve); web=[]
def ring(z,n,w,th,T,c=(0,-.02),lift=.0008,zf=None):
    P=[];Q=[]
    for i in range(n+1):
        a=2*math.pi*i/n; d=Vector((math.sin(a),-math.cos(a),0)); zz=z if zf is None else zf(a); h=T.ray_cast(Vector((c[0],c[1],zz))+d*.6,-d)
        if h[0]: P.append(h[0]+d*lift); Q.append(d)
    for _ in range(5): P=[(P[i-1 if i else -2]+P[i]*2+P[(i+1) if i<len(P)-1 else 1])/4 for i in range(len(P))]
    return P,Q
P,Q=ring(1.040,120,.032,.003,TV); web.append(ribbon('belt',[p+q*.002 for p,q in zip(P,Q)],Q,.034,.003)); join('Webbing',web)
f=P[0]; bb=[]
for dx,w,h,d in ((0,.052,.044,.010),(0,.034,.052,.006)):
    bm=bmesh.new(); bmesh.ops.create_cube(bm,size=1,matrix=Matrix.Translation(f+Vector((dx,-.008,0)))@Matrix.Diagonal((w,d*1.6,h,1))); bmesh.ops.bevel(bm,geom=bm.edges[:],offset=.003,segments=3,affect='EDGES'); m=bpy.data.meshes.new('bk'); bm.to_mesh(m); bm.free(); bb.append(m)
for sx in (-1,1): bm=bmesh.new(); bmesh.ops.create_cube(bm,size=1,matrix=Matrix.Translation(f+Vector((sx*.034,-.002,0)))@Matrix.Diagonal((.012,.010,.040,1))); bmesh.ops.bevel(bm,geom=bm.edges[:],offset=.0025,segments=2,affect='EDGES'); m=bpy.data.meshes.new('bk'); bm.to_mesh(m); bm.free(); bb.append(m)
join('Buckle',bb)
pk=[]
for sx in (1,-1):
    a,b=sorted((sx*.040,sx*.150)); pk.append(patch('p',TV,a,b,1.072,1.190,True,.007,.010,puff=.011)); 
    a,b=sorted((sx*.036,sx*.154)); pk.append(patch('p',TV,a,b,1.158,1.196,True,.019,.005,puff=.004,rad=.006))
    a,b=sorted((sx*.046,sx*.128)); pk.append(patch('p',TV,a,b,1.222,1.296,True,.005,.008,puff=.006)); pk.append(patch('p',TV,a-.003,b+.003,1.274,1.302,True,.0125,.004,puff=.002,rad=.005))
pk.append(patch('p',TV,-.024,.024,.985,1.385,True,.0075,.005,n=60,rad=.004)); join('Pockets',pk)
tp=[]
for sx in (1,-1):
    A=np.zeros((61,7)); c=lambda k:Vector((sx*(.074+.046*k/6),-.02,1.30))
    dirs=[Vector((0,-math.cos(math.radians(q)),math.sin(math.radians(q)))) for q in np.linspace(6,168,61)]
    for i,d in enumerate(dirs):
        for k in range(7): h=TV.ray_cast(c(k)+d*.5,-d); A[i,k]=(h[0]-c(k)).length if h[0] else np.nan
    A[(A>.21)|(A<.05)]=np.nan
    for k in range(7):
        g=~np.isnan(A[:,k]); q=np.arange(61); A[:,k]=np.interp(q,q[g],A[g,k]); md=np.array([np.median(A[max(0,i-4):i+5,k]) for i in q]); A[:,k]=np.where(abs(A[:,k]-md)>.012,md,A[:,k])
    B0=A.copy()
    for _ in range(10): e=np.pad(A,((1,1),(1,1)),'edge'); A=np.maximum(B0,(e[:-2,1:-1]+e[2:,1:-1]+e[1:-1,:-2]+e[1:-1,2:]+4*A)/8)
    bm=bmesh.new(); V=[[bm.verts.new(c(k)+d*(A[i,k]+.0032)) for k in range(7)] for i,d in enumerate(dirs)]
    for a,b in zip(V,V[1:]):
        for k in range(6): bm.faces.new((a[k],a[k+1],b[k+1],b[k]))
    bmesh.ops.recalc_face_normals(bm,faces=bm.faces); bm.normal_update()
    if sum(f.normal.z for f in bm.faces)<0: bmesh.ops.reverse_faces(bm,faces=bm.faces)
    m=bpy.data.meshes.new('t'); bm.to_mesh(m); bm.free(); tp.append(m)
tp.append(patch('t',TV,-.122,.122,1.300,1.352,False,.0012,.001,rad=.002)); join('Tape',tp)
TP=bvh(bpy.data.objects['Pockets']); sn=[]
for x,z in [(0,z) for z in (1.01,1.085,1.16,1.235,1.31,1.37)]+[(sx*q,1.166) for sx in (1,-1) for q in (.060,.130)]+[(sx*.087,1.281) for sx in (1,-1)]:
    h=TP.ray_cast(Vector((x,-.6,z)),Vector((0,1,0)))
    if h[0]: bm=bmesh.new(); bmesh.ops.create_uvsphere(bm,u_segments=16,v_segments=8,radius=.0062,matrix=Matrix.Translation(h[0]-h[1]*.0036)); m=bpy.data.meshes.new('s'); bm.to_mesh(m); bm.free(); sn.append(m)
join('Snaps',sn)
# ---- head
HP=[v.co.copy() for v in fine.vertices if v.co.z>1.50 and abs(v.co.x)<.105 and (v.co.z>1.60 or v.co.y>-.10)]
def hullshell(name,off,keep,th,ear=True):
    h=bmesh.new(); [h.verts.new(Vector((max(-.081,min(.081,p.x)),p.y,p.z))) for p in HP]; r=bmesh.ops.convex_hull(h,input=h.verts); bmesh.ops.delete(h,geom=[g for g in r['geom_interior'] if isinstance(g,bmesh.types.BMVert)],context='VERTS'); m=bpy.data.meshes.new('h'); h.to_mesh(m); h.free(); o=add(name,m)
    r=o.modifiers.new('r','REMESH'); r.mode='VOXEL'; r.voxel_size=.004; k=o.modifiers.new('k','SMOOTH'); k.factor=.5; k.iterations=40; bake(o)
    bm=bmesh.new(); bm.from_mesh(o.data); bm.normal_update(); shell(bm,lambda p:off); bmesh.ops.delete(bm,geom=[f for f in bm.faces if not keep(f.calc_center_median())],context='FACES')
    bs=set(islands(bm)[0]); bmesh.ops.delete(bm,geom=[v for v in bm.verts if v not in bs],context='VERTS')
    for _ in range(14):
        n={}
        for v in bm.verts:
            if v.is_boundary:
                nb=[e.other_vert(v).co for e in v.link_edges if e.is_boundary]
                if len(nb)==2: n[v]=(v.co*2+nb[0]+nb[1])/4
        for v,c in n.items(): v.co=c
    bd=[];left={e for e in bm.edges if e.is_boundary}
    while left:
        e=left.pop(); lp=[e.verts[0],e.verts[1]]
        while True:
            n=[x for x in lp[-1].link_edges if x in left]
            if not n: break
            left.discard(n[0]); lp.append(n[0].other_vert(lp[-1]))
        if len(lp)>20: bd.append([v.co+v.normal*th*.5 for v in lp])
    bm.to_mesh(o.data); bm.free(); s=o.modifiers.new('s','SOLIDIFY'); s.thickness=th; s.offset=1; bake(o); return o,bd
cap,_=hullshell('Cap',.007,lambda p:p.z>1.512+.02*ss(-.02,-.09,p.y) and not(p.y<-.095 and p.z<1.618),.003)
low=lambda p:lerp(1.617,1.528,ss(-.02,.055,p.y)); seam=-.028
sf,b1=hullshell('ShellFront',.019,lambda p:p.z>low(p) and p.y<seam-.003,.0042); sb,b2=hullshell('ShellBack',.019,lambda p:p.z>low(p) and p.y>seam+.003,.0042)
rim=[tube('r',relax(l,3),.0027) for l in b1+b2]; join('Rims',rim)
TH=bvh(sf,sb,cap); riv=[]
for a,z in ((0,1.632),(35,1.632),(-35,1.632),(180,1.55),(150,1.55),(-150,1.55),(100,1.63),(-100,1.63),(70,1.632),(-70,1.632)):
    r=math.radians(a); d=Vector((math.sin(r),-math.cos(r),0)); h=TH.ray_cast(Vector((0,-.045,z))+d*.4,-d)
    if h[0]: bm=bmesh.new(); bmesh.ops.create_uvsphere(bm,u_segments=14,v_segments=8,radius=.0042,matrix=Matrix.Translation(h[0]-h[1]*.0018)); m=bpy.data.meshes.new('rv'); bm.to_mesh(m); bm.free(); riv.append(m)
join('Rivets',riv)
# ear cups: revolved oval profiles pushed out along x
cups=[];cush=[]
def lathe(prof,cx,cy,cz,sx,ry,rz):
    bm=bmesh.new(); R=[]; n=48
    for x,r in prof:
        ring=[]
        for i in range(n):
            a=2*math.pi*i/n; c,s=math.cos(a),math.sin(a); e=.8; ring.append(bm.verts.new((sx*(cx+x),cy+ry*r*math.copysign(abs(c)**e,c),cz+rz*r*math.copysign(abs(s)**e,s))))
        R.append(ring)
    for A,B in zip(R,R[1:]):
        for i in range(n): bm.faces.new((A[i],A[(i+1)%n],B[(i+1)%n],B[i]))
    bm.faces.new(R[-1]); bmesh.ops.recalc_face_normals(bm,faces=bm.faces); m=bpy.data.meshes.new('l'); bm.to_mesh(m); bm.free(); return m
EY,EZ=-.040,1.563
for sx in (1,-1):
    cush.append(lathe(((-.006,.80),(-.004,.95),(.001,1.02),(.007,1.03),(.012,.98),(.013,.86)),.088,EY,EZ,sx,.037,.047))
    cups.append(lathe(((.012,.86),(.0125,1.0),(.016,1.035),(.019,1.03),(.020,.99),(.030,.965),(.039,.90),(.045,.78),(.048,.60),(.049,.30),(.0495,.02)),.088,EY,EZ,sx,.037,.047))
    cups.append(tube('arm',spline([(sx*.137,EY+.01,EZ+.005),(sx*.139,EY+.004,EZ+.045),(sx*.118,EY,EZ+.075),(sx*.102,EY,EZ+.092)],14),.0024))
join('EarCups',cups); join('EarCushions',cush)
# goggles
GZ=1.581
def gp(u,k,out): # u along the face, k up, out along the normal
    a=u*math.radians(57); rx,ry=.084,.116; p=Vector((math.sin(a)*rx,-.050-math.cos(a)*ry,0)); n=Vector((math.sin(a)/rx,-math.cos(a)/ry,0)).normalized(); hz=.031*(1-.22*abs(u)**3); z=k*hz
    if k<0: z+=.015*math.exp(-(u/.16)**2)*(-k)
    return p+n*out+Vector((0,0,GZ+z))
def outline(n,k,out):
    r=[]
    for i in range(n):
        a=2*math.pi*i/n; c,s=math.cos(a),math.sin(a); r.append(gp(math.copysign(abs(c)**.55,c)*k,math.copysign(abs(s)**.6,s)*k,out))
    return r
def loft(R,cap):
    bm=bmesh.new(); V=[[bm.verts.new(p) for p in r] for r in R]; n=len(R[0])
    for A,B in zip(V,V[1:]):
        for i in range(n): bm.faces.new((A[i],A[(i+1)%n],B[(i+1)%n],B[i]))
    if cap: bm.faces.new(V[-1])
    bmesh.ops.recalc_face_normals(bm,faces=bm.faces); m=bpy.data.meshes.new('g'); bm.to_mesh(m); bm.free(); return m
N=96; join('GoggleFrame',[loft([outline(N,1.05,-.030),outline(N,1.08,-.014),outline(N,1.10,-.002),outline(N,1.08,.004),outline(N,1.0,.0055),outline(N,.95,.004),outline(N,.94,.0)],False)])
bm=bmesh.new(); G=[[bm.verts.new(gp(max(-1,min(1,(i/40*2-1)))*.97*(1-.10*abs(j/14*2-1)**4),(j/14*2-1)*.96,.0015)) for i in range(41)] for j in range(15)]
for j in range(14):
    for i in range(40): bm.faces.new((G[j][i],G[j][i+1],G[j+1][i+1],G[j+1][i]))
done('GoggleLens',bm)
TS=bvh(sf,sb,cap); P=[];Q=[]
for i in range(61):
    a=math.radians(62+236*i/60); d=Vector((math.sin(a),-math.cos(a),0)); z=GZ+.056*ss(0,.16,i/60)*ss(1,.84,i/60)-.012*ss(.3,.5,i/60)*ss(.7,.5,i/60); h=TS.ray_cast(Vector((0,-.045,z))+d*.4,-d); p=h[0] if h[0] else None
    if p: P.append(p+d*.002); Q.append(d)
P=relax(P,6); join('GoggleStrap',[ribbon('s',P,Q,.024,.0022)])
# gaiter over the lower face, neck
FP=[v.co for v in fine.vertices if 1.462<v.co.z<1.586 and abs(v.co.x)<.080 and v.co.y<.01]
h=bmesh.new(); [h.verts.new(p) for p in FP]; r=bmesh.ops.convex_hull(h,input=h.verts); bmesh.ops.delete(h,geom=[g for g in r['geom_interior'] if isinstance(g,bmesh.types.BMVert)],context='VERTS'); m=bpy.data.meshes.new('h'); h.to_mesh(m); h.free(); ga=add('Mask',m)
r=ga.modifiers.new('r','REMESH'); r.mode='VOXEL'; r.voxel_size=.0035; k=ga.modifiers.new('k','SMOOTH'); k.factor=.5; k.iterations=9; bake(ga)
bm=bmesh.new(); bm.from_mesh(ga.data); bm.normal_update(); bmesh.ops.delete(bm,geom=[f for f in bm.faces if not(f.normal.y<.55 and f.normal.z<.75 and f.calc_center_median().y<-.012)],context='FACES'); bs=set(islands(bm)[0]); bmesh.ops.delete(bm,geom=[v for v in bm.verts if v not in bs],context='VERTS'); bm.normal_update()
def wr(p): return .0028+.0035*math.exp(-((p.z-1.552)/.022)**2-(p.x/.022)**2)*ss(-.13,-.15,p.y)+.0026*abs(noise.noise(Vector((p.x*22,p.y*14,p.z*70))))*ss(1.565,1.53,p.z)+.0015*noise.noise(p*60)
shell(bm,wr); bm.to_mesh(ga.data); bm.free(); q=ga.modifiers.new('s','SOLIDIFY'); q.thickness=.0014; q.offset=1; bake(ga)
bg=cut(fine,lambda p:1.425+(p.y+.08)*.3<p.z<1.535+(p.y+.05)*.15 and abs(p.x)<.085 and p.y>-.125+(p.z>1.47)*.03,1,50,20); shell(bg,lambda p:.0012+(.0045+.006*max(0,noise.noise(Vector((p.x*7,p.y*7,p.z*62)))))*ss(1.470+(p.y+.08)*.25,1.486+(p.y+.08)*.25,p.z)); nk=done('Neck',bg); q=nk.modifiers.new('s','SOLIDIFY'); q.thickness=.0015; q.offset=1; bake(nk); join('Gaiter',[ga.data,nk.data]); bpy.data.objects.remove(ga); bpy.data.objects.remove(nk)
# microphone, boom and the coiled cord
mic=Vector((-.022,-.178,1.512)); start=Vector((-.134,EY-.028,EZ-.022)); boom=spline([start,(-.128,-.105,1.533),(-.095,-.155,1.515),(-.052,-.176,1.510),mic],40); cd=[tube('b',boom,.0021)]
bm=bmesh.new(); bmesh.ops.create_uvsphere(bm,u_segments=20,v_segments=12,radius=1,matrix=Matrix.Translation(mic)@Matrix.Rotation(.12,4,'Z')@Matrix.Diagonal((.021,.012,.012,1))); m=bpy.data.meshes.new('f'); bm.to_mesh(m); bm.free(); cd.append(m)
cen=spline([(-.132,EY,EZ-.045),(-.126,-.075,1.47),(-.112,-.150,1.415),(-.106,-.172,1.33),(-.112,-.178,1.22),(-.128,-.170,1.10),(-.140,-.150,1.035)],420); TA=bvh(*[bpy.data.objects[n] for n in ('Vest','Pockets','Piping','Jersey')]); hy=[]
for c in cen: h=TA.ray_cast(Vector((c.x,-.6,c.z)),Vector((0,1,0))); hy.append(min(c.y,h[0].y-.0085) if h[0] and c.z<1.45 else c.y)
hy=np.array(hy); lo=np.array([hy[max(0,i-14):i+15].min() for i in range(420)])
for _ in range(60): lo[1:-1]=(lo[:-2]+2*lo[1:-1]+lo[2:])/4
cen=[Vector((c.x,y,c.z)) for c,y in zip(cen,lo)]; fix=[]
for i,c in enumerate(cen):
    t=(cen[min(i+1,419)]-cen[max(i-1,0)]).normalized(); u=t.cross(Vector((1,0,0))).normalized(); w=t.cross(u); a=i*.62; r=.0055*ss(0,.12,i/419); fix.append(c+(u*math.cos(a)+w*math.sin(a))*r)
pe=cen[-1]; bm=bmesh.new()
for r1,z0,h in ((.0085,.012,.030),(.0105,-.010,.016),(.0070,-.026,.018)): bmesh.ops.create_cone(bm,segments=24,radius1=r1,radius2=r1*.94,depth=h,cap_ends=True,matrix=Matrix.Translation(pe+Vector((0,.002,z0-.004))))
m=bpy.data.meshes.new('pl'); bm.to_mesh(m); bm.free(); cd.append(m); cd.append(tube('c',fix,.0015,res=1)); join('Comms',cd)
for o in list(colliders): bpy.data.objects.remove(o)
TT=bvh(tr); sm=[]
for sx in (1,-1):
    for inner in (0,1):
        P=[]
        for i in range(90):
            z=lerp(.045,.70 if inner else .955,i/89); ax,ay=axis(min(z,.72)); d=Vector((sx*(-1 if inner else 1),0,0)); h=TT.ray_cast(Vector((sx*ax,ay+.004,z)),d)
            if h[0] and h[0].x*sx>0 and abs(h[0].x-sx*ax)<.125: P.append(h[0]+d*.0012)
        if len(P)>10: sm.append(tube('s',relax(P,2),.0017))
    a,b=sorted((sx*.035,sx*.135)); sm.append(patch('bp',TT,a,b,.80,.925,False,.0022,.002,rad=.006))
    P=[]
    for i in range(20):
        t=i/19; h=TT.ray_cast(Vector((sx*lerp(.105,.158,t),-.6,lerp(.965,.845,t**1.5))),Vector((0,1,0)))
        if h[0]: P.append(h[0]+h[1]*.0004)
    if len(P)>5: sm.append(tube('s',P,.0016))
join('TrouserSeams',sm)
P,Q=ring(.957,120,.034,.003,TT,(0,-.015)); join('Belt',[ribbon('b',[p+q*.001 for p,q in zip(P,Q)],Q,.036,.0032)])
TB=bvh(boots); bs=[]
for sx in (1,-1):
    for y,tilt,r0 in ((-.083,.35,.0014),(-.079,.35,.0011)):
        P=[]
        for i in range(40):
            a=math.radians(-95+190*i/39); d=Vector((math.sin(a),0,math.cos(a))); c=Vector((.205*sx,y,.018)); c.y+=0; dd=(d+Vector((0,-tilt*math.cos(a)*.0,0))).normalized(); h=TB.ray_cast(c+dd*.2,-dd)
            if h[0] and h[0].z>.004: P.append(h[0]+h[1]*.0004)
        if len(P)>10: bs.append(tube('t',P,r0))
join('BootSeams',bs)
# wrist straps of the gloves
TG=bvh(gl); gs=[]
for sx in (1,-1):
    q=[v.co for v in gl.data.vertices if v.co.x*sx>0 and .975<armt(v.co)<1.0]; c=sum(q,Vector())/len(q); ax=Vector((D.x*sx,D.y,D.z)); u=ax.cross(Vector((0,1,0))).normalized(); w=ax.cross(u); P=[];Q=[]
    for i in range(65):
        a=2*math.pi*i/64; d=u*math.cos(a)+w*math.sin(a); h=TG.ray_cast(c+d*.09,-d)
        if h[0] and (h[0]-c).length<.06: P.append(h[0]+d*.0004); Q.append(d)
    if len(P)>40: gs.append(ribbon('g',relax(P,2),Q,.016,.0016))
    else: print('Error STRAP',len(P),c)
join('GloveStraps',gs)
# radio pouch on the belt, at the back of the right hip
h=TV.ray_cast(Vector((-.45,.10,1.035)),Vector((1,-.18,0)).normalized())
n=Vector((h[1].x,h[1].y,0)).normalized(); t=Vector((-n.y,n.x,0)); Mx=Matrix((( t.x,n.x,0,h[0].x+n.x*.021),(t.y,n.y,0,h[0].y+n.y*.021),(0,0,1,1.020),(0,0,0,1))); rd=[]
def boxm(size,at,r,seg=3):
    bm=bmesh.new(); bmesh.ops.create_cube(bm,size=1,matrix=Mx@Matrix.Translation(at)@Matrix.Diagonal((*size,1))); bmesh.ops.bevel(bm,geom=bm.edges[:],offset=r,segments=seg,affect='EDGES'); m=bpy.data.meshes.new('bx'); bm.to_mesh(m); bm.free(); return m
rd+=[boxm((.066,.038,.112),(0,0,-.012),.006),boxm((.070,.043,.034),(0,.001,.040),.005),boxm((.022,.004,.060),(0,.022,.018),.0015),boxm((.050,.028,.030),(0,0,.066),.004)]
rd.append(tube('a',[Mx@Vector((.016,0,.078+.012*i)) for i in range(11)],.0042)); 
for q in (-.012,): bm=bmesh.new(); bmesh.ops.create_cone(bm,segments=20,radius1=.0065,radius2=.0058,depth=.014,cap_ends=True,matrix=Mx@Matrix.Translation((q,0,.086))); m=bpy.data.meshes.new('k'); bm.to_mesh(m); bm.free(); rd.append(m)
join('Radio',rd)
# stencilled word on the back
c=bpy.data.curves.new('w','FONT'); c.body='SHOOTER'; c.size=.066; c.offset=.0012; c.align_x='CENTER'; c.align_y='CENTER'; c.space_character=1.06; o=add('w',c); dg=bpy.context.evaluated_depsgraph_get(); dg.update(); m=bpy.data.meshes.new_from_object(o.evaluated_get(dg),depsgraph=dg); bpy.data.objects.remove(o)
bm=bmesh.new(); bm.from_mesh(m); bmesh.ops.triangulate(bm,faces=bm.faces[:])
for _ in range(5):
    e=[e for e in bm.edges if e.calc_length()>.006]
    if not e: break
    bmesh.ops.subdivide_edges(bm,edges=e,cuts=1); bmesh.ops.triangulate(bm,faces=bm.faces[:])
wd=max(v.co.x for v in bm.verts)-min(v.co.x for v in bm.verts); k=.235/wd
for v in bm.verts:
    h=TV.ray_cast(Vector((-v.co.x*k,.6,1.238+v.co.y*k)),Vector((0,-1,0))); v.co=h[0]+Vector((0,.0011,0)) if h[0] else Vector((-v.co.x*k,0,1.238))
bmesh.ops.recalc_face_normals(bm,faces=bm.faces); done('Stencil',bm)


skin=add('Skin',fine); smooth_shade(skin)
for o in (tr,je): s=o.modifiers.new('t','SOLIDIFY'); s.thickness=.0018; s.offset=1; u=o.modifiers.new('s','SUBSURF'); u.levels=u.render_levels=1
print('OBJ',[(o.name,len(o.data.vertices)) for o in sc.objects])
bpy.ops.wm.save_as_mainfile(filepath=OUT+'/crew6.blend')
