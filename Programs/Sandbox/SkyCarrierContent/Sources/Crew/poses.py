# -b crew6a.blend -P poses.py : skinning matrices of every frame of the three performances -> poses.npz
import bpy,numpy as np,os,time; H=os.environ['CREW_WORK']; O=bpy.data.objects; rig=O['Rig']; sc=bpy.context.scene; t=time.time()
for o in list(O):
    if o is not rig: bpy.data.objects.remove(o)
B=rig.data.bones; inv=[np.array(b.matrix_local.inverted()) for b in B]; out={'bones':np.array([b.name for b in B])}
for r in('Shooter','Director','Checker'):
    a=bpy.data.actions['Crew_'+r]; rig.animation_data.action=a; rig.animation_data.action_slot=a.slots[0]; N=round(a.frame_range[1]); M=np.empty((N+1,len(B),4,4))
    for f in range(N+1):
        sc.frame_set(f); P=rig.pose.bones
        for i,b in enumerate(B): M[f,i]=np.array(P[b.name].matrix)@inv[i]
    out[r.lower()]=M; print('POSES',r,N,'seam',np.abs(M[0]-M[N]).max().round(5),round(time.time()-t,1),flush=True)
np.savez(H+'/poses.npz',**out)
