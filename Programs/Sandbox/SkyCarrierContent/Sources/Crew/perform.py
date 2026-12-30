# -b crew6r.blend -P perform.py -- : actions for every role, checks, saves crew6a.blend
import bpy, sys, os, math, numpy as np
H=os.environ['CREW_WORK']; sys.path.insert(0,os.path.dirname(os.path.abspath(__file__))); sys.dont_write_bytecode=True
import motion as M
rig=bpy.data.objects['Rig']; FPS=30; N=round(M.CYCLE*FPS); sc=bpy.context.scene; sc.render.fps=FPS
bones={b.name:(b.head_local.copy(),b.tail_local.copy(),b.parent.name if b.parent else None,b.matrix_local.to_3x3()) for b in rig.data.bones}
rig.animation_data_create()
for pb in rig.pose.bones: pb.rotation_mode='QUATERNION'
for role,fn in M.ROLES.items():
    tr=fn(); R=M.Rig(bones); R.prepare(tr); Q={n:[] for n in bones}; P=[]; heads={n:[] for n in bones}; tw=[]; bad={}
    for f in range(N+1):
        t=f*M.CYCLE/N if f<N else 0.; i=R.solve(tr,t); L=R.local(); tw.append((i['twL'],i['twR']))
        for k,v in i['reach'].items():
            if v>.004: bad.setdefault(k,[]).append((round(t,2),round(v,3)))
        for n,(q,l) in L.items():
            if Q[n] and Q[n][-1].dot(q)<0: q.negate()
            Q[n].append(q)
        P.append(L['Pelvis'][1])
        for n in bones: heads[n].append(R.at[n].copy())
    a=bpy.data.actions.new('Crew_'+role.capitalize()); a.use_fake_user=True; rig.animation_data.action=a; sl=a.slots.new(id_type='OBJECT',name='Rig'); rig.animation_data.action_slot=sl; bag=a.layers.new('L').strips.new(type='KEYFRAME').channelbag(sl,ensure=True)
    fr=np.arange(N+1,dtype=float)
    def curve(path,i,v):
        c=bag.fcurves.new(path,index=i); c.keyframe_points.add(len(v)); co=np.empty(2*len(v)); co[::2]=fr; co[1::2]=v; c.keyframe_points.foreach_set('co',co); c.keyframe_points.foreach_set('interpolation',[1]*len(v)); c.update()
    for n in bones:
        for i in range(4): curve(f'pose.bones["{n}"].rotation_quaternion',i,[q[i] for q in Q[n]])
    for i in range(3): curve('pose.bones["Pelvis"].location',i,[p[i] for p in P])
    tw=np.array(tw); print(role,'frames',N,'twist L',tw[:,0].min().round(),tw[:,0].max().round(),'R',tw[:,1].min().round(),tw[:,1].max().round())
    for s,l in R.report.items():
        q=[x for x in l if abs(x[1])>105 or x[2]>72]
        if q: print('  hand key',s,'(t,twist,bend)',q[:14],len(q))
    for s in ():
        w=np.nonzero(np.abs(tw[:,s])>105)[0]
        if len(w): print('  twist over',"LR"[s],[round(x/FPS,1) for x in w[::max(1,len(w)//12)]])
    for k,v in bad.items(): print('  reach',k,len(v),max(v,key=lambda q:q[1]),v[::max(1,len(v)//8)])
    for n in bones:
        s=np.array([2*math.degrees(math.acos(min(1,abs(Q[n][i].dot(Q[n][i+1]))))) for i in range(N)])*FPS
        if s.max()>(1500 if 'Hand' in n or n[-3:-2] in '123' else 900): print('  fast',n,round(s.max()),'deg/s at',round(s.argmax()/FPS,2))
    if role=='shooter': z=[h.z for h in heads['Middle3_R']]; k=min(range(int(38.8*FPS),int(39.8*FPS)),key=lambda i:z[i]); print('  HAND LOW',round(z[k],3),'at',round(k/FPS,2))
    low=min((min(h.z for h in heads[n]),n) for n in ('Calf_L','Calf_R','Hand_L','Hand_R','Middle3_R','Foot_L','Foot_R')); print('  lowest',round(low[0],3),low[1])
bpy.ops.wm.save_as_mainfile(filepath=H+'/crew6a.blend'); print('BAKED')
