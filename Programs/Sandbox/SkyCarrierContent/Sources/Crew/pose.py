# world space posing helpers and poses; run on crew6r.blend: -P pose.py -- outprefix pose
import bpy,math
from mathutils import Vector as V,Matrix,Quaternion
rig=bpy.data.objects['Rig']; PB=rig.pose.bones; Rw={}
rest={b.name:b.matrix_local.copy() for b in rig.data.bones}; rdir={b.name:(b.tail_local-b.head_local).normalized() for b in rig.data.bones}
def upd(): bpy.context.view_layer.update()
def head(n):
    b=rig.data.bones[n]
    if not b.parent: return V(PB[n].head)
    return PB[b.parent.name].matrix@(rest[b.parent.name].inverted()@b.head_local)
def setr(n,R,at=None): Rw[n]=R.to_3x3(); PB[n].matrix=Matrix.Translation(at if at else head(n))@(Rw[n]@rest[n].to_3x3()).to_4x4(); upd()
def ax(a,d): return Matrix.Rotation(math.radians(d),3,a)
def rot(yaw=0,pitch=0,roll=0): return ax('Z',yaw)@ax('X',pitch)@ax('Y',roll) # pitch>0 leans forward (-y)
def par(n): p=rig.data.bones[n].parent; return Rw[p.name]
def basis(d,h): d=d.normalized(); h=(h-d*h.dot(d)).normalized(); return Matrix((d,h,d.cross(h))).transposed()
def swing(n,d,base=None): b=base or par(n); return (b@rdir[n]).rotation_difference(d.normalized()).to_matrix()@b
def two(up,lo,target,pole,tw):
    s=head(up); a=(rig.data.bones[lo].head_local-rig.data.bones[up].head_local).length; b=(rig.data.bones[lo].tail_local-rig.data.bones[lo].head_local).length
    t=V(target)-s; L=min(t.length,(a+b)*.998); t.normalize(); c=(a*a+L*L-b*b)/(2*a*L); p=V(pole); p=(p-t*p.dot(t)).normalized(); e=s+t*a*c+p*a*math.sqrt(max(0,1-c*c)); d1=(e-s).normalized(); d2=(s+t*L-e).normalized()
    h0=rdir[up].cross(rdir[lo]); h1=d1.cross(d2); R=basis(d1,h1)@basis(rdir[up],h0).transposed()
    if tw: setr(tw,swing(tw,d1))
    setr(up,R); setr(lo,basis(d2,h1)@basis(rdir[lo],h0).transposed())
def hand(s,fingers,palm,curl=(0,0,0),thumb=(0,0),each=None):
    n='Hand_'+s; b=rig.data.bones; pn=(b['Index1_'+s].head_local-b[n].head_local).cross(b['Pinky1_'+s].head_local-b[n].head_local).normalized()*(1 if s=='R' else -1)
    # rest palm normal: from the back of the hand to the palm
    R=basis(V(fingers),V(palm))@basis(rdir[n],pn).transposed(); q=(Rw['Forearm_'+s].transposed()@R).to_quaternion(); setr(n,R)
    d=rdir['Forearm_'+s]; ang=2*math.atan2(V((q.x,q.y,q.z)).dot(d),q.w); ang=(ang+math.pi)%(2*math.pi)-math.pi; setr('ForearmTwist_'+s,Rw['Forearm_'+s]@Matrix.Rotation(ang*.85,3,d))
    for f in ('Index','Middle','Ring','Pinky'):
        c=(each or {}).get(f,curl); R1=Rw[n]
        for i in range(3): m=f'{f}{i+1}_{s}'; axl=rdir[m].cross(pn).normalized(); R1=R1@Matrix.Rotation(math.radians(c[i]),3,axl); setr(m,R1)
    R1=Rw[n]; k=(b['Pinky1_'+s].head_local-b['Index1_'+s].head_local).normalized()
    for i in range(3): m=f'Thumb{i+1}_{s}'; R1=R1@Matrix.Rotation(math.radians(thumb[0] if i==0 else thumb[1]),3,rdir[m].cross(k if i else (k+pn).normalized()).normalized()); setr(m,R1)
    print('TWIST',s,round(math.degrees(ang)))
def foot(s,yaw,pitch=0,toe=0): R=rot(yaw,pitch); setr('Foot_'+s,R); setr('Toe_'+s,rot(yaw,toe))
def trunk(pel,at,sp1,sp2,ch,nk,hd):
    setr('Root',Matrix.Identity(3),V((0,0,0))); setr('Pelvis',rot(*pel),V(at))
    for n,r in (('Spine1',sp1),('Spine2',sp2),('Chest',ch),('Neck',nk),('Head',hd)): setr(n,rot(*r))
def clav(s,up=0,fwd=0): sx=1 if s=='L' else -1; setr('Clavicle_'+s,par('Clavicle_'+s)@ax('Y',-up*sx)@ax('Z',-fwd*sx))
def leg(s,ankle,pole): two('Thigh_'+s,'Calf_'+s,ankle,pole,None)
def arm(s,wrist,pole): two('UpperArm_'+s,'Forearm_'+s,wrist,pole,'UpperArmTwist_'+s)
def lunge(): # launch signal: long step forward, one arm thrown out to the bow (-y)
    trunk((8,34,0),(0,.0,.615),(4,40,0),(0,46,0),(-4,50,0),(10,28,0),(30,10,6))
    leg('L',(.13,-.36,.085),(.35,-1,.35)); foot('L',12)
    leg('R',(-.13,.69,.128),(-.10,-.6,-.6)); foot('R',-10,38,4)
    clav('R',8,18); c=head('UpperArm_R'); arm('R',c+V((-.08,-.60,.10)),(-.9,.05,-.43)); hand('R',(-.05,-1,.10),(.25,-.1,-1),(6,8,6),(10,10))
    clav('L',0,-6); c=head('UpperArm_L'); arm('L',c+V((.17,.20,-.42)),(.7,.7,.1)); hand('L',(.05,-.12,-1),(-1,-.2,0),(28,34,22),(15,18))
def stand(): trunk((0,0,0),(0,-.015,.93),(0,0,0),(0,0,0),(0,0,0),(0,0,0),(0,0,0))

def thumbs(): # final salute to the pilot: thumb up high, the other hand on the headset cord
    trunk((-6,3,0),(0,-.01,.915),(-8,4,2),(-10,2,3),(-12,-3,4),(-6,4,2),(2,4,0))
    leg('L',(.20,-.10,.085),(.25,-1,0)); foot('L',14)
    leg('R',(-.19,.14,.085),(-.25,-1,0)); foot('R',-20)
    clav('R',22,4); c=head('UpperArm_R'); arm('R',c+V((-.20,-.16,.47)),(-.79,.6,-.13)); hand('R',(-.42,-.72,.50),(.72,-.55,-.20),(72,88,55),(-28,-6))
    clav('L',2,6); c=head('UpperArm_L'); arm('L',c+V((-.06,-.36,-.16)),(1,.05,-.5)); hand('L',(-1,-.25,.12),(-.1,.5,-1),(58,75,45),(12,14))
