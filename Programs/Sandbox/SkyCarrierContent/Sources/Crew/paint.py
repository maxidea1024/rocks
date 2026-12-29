# -b crew7c.blend -P paint.py -- sheet size pass...   passes: orm normal shooter director checker : bakes tex/<Sheet>_<pass>.png
import bpy,sys,os,time,numpy as np
H=os.environ['CREW_WORK']; a=sys.argv[sys.argv.index('--')+1:]; SHEET,SIZE,PASSES=a[0],int(a[1]),a[2:]; O=bpy.data.objects; sc=bpy.context.scene; os.makedirs(H+'/tex',exist_ok=True)
from mathutils import Vector
SIL=(.40,.41,.42); ORG=(.62,.075,.012); BLACK=(.014,.014,.015); YEL=(.70,.40,.010); YELV=(.52,.335,.028); YF=(.60,.455,.115); WHT=(.60,.59,.55); WHTV=(.50,.49,.45); GRN=(.030,.105,.040); KHAKI=(.27,.205,.125); NAVY=(.020,.024,.040); TAN=(.30,.165,.065)
ROLE=dict(
 shooter=dict(jersey=YEL,vest=YELV,vfade=YF,shell=GRN,trousers=KHAKI,gloves=(.021,.020,.020),gaiter=(.022,.022,.024),boots=(.050,.022,.013),cups=(.36,.28,.17),ink=(.018,.017,.015),dirt=1.,at=0.),
 director=dict(jersey=(.72,.43,.016),vest=(.60,.375,.020),vfade=(.66,.50,.13),shell=(.52,.315,.014),trousers=NAVY,gloves=TAN,gaiter=(.030,.026,.020),boots=(.020,.018,.017),cups=(.30,.31,.31),ink=(.018,.017,.015),dirt=.70,at=3.7),
 checker=dict(jersey=WHT,vest=WHTV,vfade=(.60,.59,.56),shell=(.026,.092,.036),trousers=(.030,.035,.050),gloves=(.060,.070,.045),gaiter=(.035,.040,.030),boots=(.035,.026,.020),cups=(.10,.11,.075),ink=(.020,.019,.018),dirt=1.35,at=8.3))
# name: (colour or key of the role, roughness, metal, faded colour, dirt, dirt colour, bump, noise bump scale)
D1=(.05,.035,.02); D2=(.09,.07,.05); D3=(.20,.19,.17)
P=dict(Jersey=('jersey',.86,0,None,.40,D1,1,0),Trousers=('trousers',.86,0,'soft',.45,D1,1,0),Vest=('vest',.84,0,'vfade',1,D1,1,0),Pockets=('vest',.84,0,'vfade',1,D1,1,0),Piping=('piping',.8,0,None,.8,D1,.6,0),Tape=(SIL,.42,0,None,.45,D3,.4,0),
 TrouserSeams=('trousers',.86,0,None,.4,D1,.3,0),Belt=((.02,.018,.015),.6,0,None,.2,D2,.3,0),GloveStraps=((.022,.022,.023),.7,0,None,.4,D2,.3,0),Webbing=((.012,.012,.013),.75,0,None,.25,D2,.3,0),Gloves=('gloves',.80,0,'soft',.6,D2,1,0),GoggleStrap=((.014,.014,.015),.75,0,None,.2,D2,.3,0),Gaiter=('gaiter',.88,0,None,.25,D2,.6,0),
 Skin=((.40,.22,.15),.5,0,None,0,D1,.2,0),Snaps=((.09,.08,.065),.36,1,None,.3,D1,.2,0),BootSeams=((.04,.017,.01),.55,0,None,.3,D2,.1,0),Radio=((.016,.016,.017),.58,0,None,.5,D2,.5,0),Buckle=((.015,.015,.016),.42,0,None,.2,D2,.2,0),Boots=('boots',.44,0,'scuff',.65,(.10,.08,.06),1,0),Soles=((.014,.013,.012),.82,0,None,.6,D2,.8,0),Laces=((.02,.013,.01),.82,0,None,.3,D2,.1,0),
 Cap=((.30,.25,.17),.86,0,None,.4,D1,.6,0),ShellFront=('shell',.36,0,'chips',.5,D1,.5,0),ShellBack=('shell',.36,0,'chips',.5,D1,.5,0),Rims=((.02,.02,.02),.5,0,None,.2,D2,.2,0),Rivets=((.55,.54,.52),.34,1,None,.3,D1,.1,0),EarCups=('cups',.46,0,'chips',.45,D1,.3,0),EarCushions=((.03,.028,.025),.62,0,None,.2,D2,.3,0),GoggleFrame=((.012,.012,.013),.5,0,None,.2,D2,.2,0),GoggleLens=((.006,.007,.008),.07,0,None,.05,D2,0,0),Comms=((.012,.012,.013),.48,0,None,.15,D2,.1,0))
CL=('Jersey','Trousers','Vest','Pockets','Piping','Gaiter','Gloves','GloveStraps','Webbing','Belt','Tape','TrouserSeams','GoggleStrap')
LOCAL=('Jersey','Trousers','Gaiter','Gloves')      # these slide out from under the parts above them, so only their own folds may shade them
names=CL if SHEET=='Cloth' else [n for n in P if n not in CL]
sc.render.engine='CYCLES'; sc.cycles.device='CPU'; sc.cycles.use_denoising=False; sc.render.bake.use_clear=False
def build(n,mode):
    """Nodes of one part. mode: a role, orm or normal."""
    key,rough,metal,fade,dirt,dirtc,bump,_=P[n]; r=ROLE.get(mode,ROLE['shooter']); c=r['vest'] if key=='piping' else r[key] if isinstance(key,str) else key
    if key=='piping': c=tuple(x*.92 for x in c)
    m=bpy.data.materials.new(n); m.use_nodes=True; t=m.node_tree; N=t.nodes; L=t.links; N.clear(); at=N.new('ShaderNodeAttribute'); at.attribute_name='rest'; tc=at.outputs['Vector']
    def math(op,*v):
        q=N.new('ShaderNodeMath'); q.operation=op
        for i,x in enumerate(v): L.new(x,q.inputs[i]) if hasattr(x,'links') else setattr(q.inputs[i],'default_value',x)
        return q.outputs[0]
    mul=lambda *v:v[0] if len(v)==1 else math('MULTIPLY',v[0],mul(*v[1:])); add=lambda x,y:math('ADD',x,y)
    def vec(sx=1,sy=1,sz=1,o=0.):
        q=N.new('ShaderNodeMapping'); L.new(tc,q.inputs[0]); q.inputs['Scale'].default_value=(sx,sy,sz); q.inputs['Location'].default_value=(o,o*.7,o*1.3); return q.outputs[0]
    def noise(s,d=6,ro=.55,v=None,dist=0): q=N.new('ShaderNodeTexNoise'); q.inputs['Scale'].default_value=s; q.inputs['Detail'].default_value=d; q.inputs['Roughness'].default_value=ro; q.inputs['Distortion'].default_value=dist; L.new(v or here,q.inputs['Vector']); return q.outputs[0]
    def ramp(i,x,z,lo=0,hi=1): q=N.new('ShaderNodeMapRange'); q.interpolation_type='SMOOTHSTEP'; q.inputs[1].default_value=x; q.inputs[2].default_value=z; q.inputs[3].default_value=lo; q.inputs[4].default_value=hi; L.new(i,q.inputs[0]); return q.outputs[0]
    def mix(f,x,z):
        q=N.new('ShaderNodeMix'); q.data_type='RGBA'; L.new(f,q.inputs[0]) if hasattr(f,'links') else setattr(q.inputs[0],'default_value',f)
        for s,v in ((6,x),(7,z)): L.new(v,q.inputs[s]) if hasattr(v,'links') else setattr(q.inputs[s],'default_value',(*v,1))
        return q.outputs[2]
    here=vec(o=r['at'] if mode in ROLE else 0.); same=vec(); se=N.new('ShaderNodeSeparateXYZ'); L.new(tc,se.inputs[0]); X,Y,Z=se.outputs; AX=math('ABSOLUTE',X); dk=dirt*r['dirt'] if mode in ROLE else dirt
    ao=N.new('ShaderNodeAmbientOcclusion'); ao.inputs['Distance'].default_value=.02; ao.samples=8; ao.only_local=n in LOCAL; near=ao.outputs[1]
    # what lies on the surface: hand grease and soot in clouds, dust in the folds, more on cuffs, chest and seat
    big=ramp(mul(noise(9,10,.72),add(noise(60,8,.75),.5)),.36,.90); fold=mul(ramp(math('SUBTRACT',1,near),.25,.85),add(mul(noise(30,6,.6),.6),.2)); smear=ramp(noise(3.1,8,.68,vec(1,1,.45,r['at']+2 if mode in ROLE else 2),1.2),.50,.78)
    zone=0.
    if n=='Jersey': zone=math('MAXIMUM',mul(ramp(Z,1.02,.90),ramp(AX,.24,.30)),mul(ramp(math('ABSOLUTE',add(Z,-1.14)),.07,.02),ramp(AX,.20,.25),.7))
    if n=='Trousers': zone=math('MAXIMUM',ramp(Z,.30,.08),mul(ramp(math('ABSOLUTE',add(Z,-.52)),.12,.03),ramp(Y,.0,-.05),.9))
    if n in('Gloves','Boots','Soles'): zone=.45
    if n in('Vest','Pockets','Piping'): zone=mul(ramp(math('ABSOLUTE',add(Z,-1.16)),.16,.03),ramp(Y,-.05,-.12),.6)
    grime=math('MINIMUM',add(add(mul(big,.55),mul(smear,.28)),add(fold,mul(zone,add(mul(noise(14,8,.7),.9),-.05)) if zone else 0.)),1.); grime=math('MAXIMUM',mul(grime,dk),0.)
    if mode in ROLE:
        col=mix(ramp(noise(5),.35,.7),tuple(x*.86 for x in c),tuple(min(1,x*1.1) for x in c)); col=mix(mul(ramp(noise(150,4,.7),.35,.75),.25),col,tuple(x*.72 for x in c))
        geo=N.new('ShaderNodeNewGeometry').outputs['Pointiness']; edge=ramp(geo,.515,.56)
        if fade=='vfade': col=mix(mul(ramp(add(noise(3.2,7,.6),mul(noise(26,6,.7),.35)),.52,.86),.75),col,r['vfade']); col=mix(mul(edge,noise(80,6,.7),.8),col,tuple(min(1,x*1.35+.03) for x in r['vfade']))
        if fade=='soft': g=sum(c)/3; f=tuple(min(1,x*1.5+g*.25+.012) for x in c); col=mix(mul(ramp(add(noise(4,7,.6),mul(noise(30,6,.7),.3)),.50,.85),.45),col,f); col=mix(mul(edge,noise(90,6,.7),.9),col,f)
        if fade=='scuff': col=mix(mul(math('MAXIMUM',edge,mul(ramp(Z,.05,.0),.6)),ramp(noise(120,8,.75),.42,.62),.8),col,tuple(x*2.2+.05 for x in c))
        def box(x,x0,x1,z0,z1): return mul(math('GREATER_THAN',x,x0),math('LESS_THAN',x,x1),math('GREATER_THAN',Z,z0),math('LESS_THAN',Z,z1))
        front=math('LESS_THAN',Y,-.02); back=math('GREATER_THAN',Y,-.02); worn=ramp(noise(60,8,.7),.62,.70,0,.55)
        def tape(f,cc): return mix(mul(f,math('SUBTRACT',1,worn)),col,cc)
        side=SIL if mode!='checker' else (.60,.59,.55)
        if n=='ShellFront':
            col=tape(mul(box(AX,-1,.020,1.655,1.74),front),SIL)
            if mode!='director': col=tape(mul(box(AX,.020,.034,1.655,1.74),front),ORG if mode=='shooter' else BLACK)
            else: col=tape(mul(box(AX,.020,.034,1.655,1.74),front),BLACK)
        if n=='ShellBack': col=tape(mul(box(AX,.010,.030,1.56,1.66),back),SIL); col=tape(mul(box(AX,.030,.046,1.56,1.66),back),ORG if mode=='shooter' else BLACK); col=tape(mul(box(AX,-1,.010,1.56,1.66),back),ORG if mode=='shooter' else BLACK)
        if n in('ShellFront','ShellBack','EarCups'): col=mix(mul(ramp(add(noise(70,8,.8),mul(edge,.12)),.66,.70),.85),col,(.16,.15,.13))
        if n in('Vest','Pockets') and mode=='checker':      # checkerboard yoke of the final checkers, 32 mm fields
            q=math('PINGPONG',add(math('FLOOR',mul(add(X,1.),1/.032)),math('FLOOR',mul(add(Z,0.),1/.032))),1.); yoke=mul(q,math('GREATER_THAN',Z,1.300 if n=='Vest' else 9.)); col=mix(mul(yoke,math('SUBTRACT',1,ramp(noise(60,8,.7),.60,.72,0,.45))),col,(.020,.020,.021))
        if n=='Vest':
            cb=N.new('ShaderNodeCombineXYZ'); L.new(math('DIVIDE',math('SUBTRACT',.16,X),.32),cb.inputs[0]); L.new(math('DIVIDE',add(Z,-1.0),.32),cb.inputs[1]); im=N.new('ShaderNodeTexImage'); im.image=bpy.data.images.load(f'{H}/mark_{mode}.png',check_existing=True); im.image.colorspace_settings.name='Non-Color'; im.extension='CLIP'; L.new(cb.outputs[0],im.inputs[0]); nz=N.new('ShaderNodeSeparateXYZ'); L.new(N.new('ShaderNodeNewGeometry').outputs['Normal'],nz.inputs[0])
            col=mix(mul(ramp(im.outputs[0],.35,.65),math('GREATER_THAN',Y,0.),math('GREATER_THAN',nz.outputs[1],.05),ramp(add(noise(55,8,.72),mul(noise(300,3,.7),.25)),.70,.56,.25,.95)),col,r['ink'])
        out=mix(grime,col,dirtc if mode!='checker' or n not in('Jersey','Vest','Pockets','Piping') else (.075,.065,.050))
    elif mode=='orm':
        a2=N.new('ShaderNodeAmbientOcclusion'); a2.inputs['Distance'].default_value=.045; a2.samples=16; a2.only_local=n in LOCAL; q=N.new('ShaderNodeCombineColor'); ro=add(rough,add(mul(add(noise(45),-.5),.30),mul(grime,(.62 if rough<.6 else .92)-rough))); 
        if n in('ShellFront','ShellBack'): ro=add(ro,mul(ramp(noise(70,8,.8),.66,.70),.2))
        least=dict(Jersey=1.,Trousers=.75).get(n,.08); L.new(add(mul(a2.outputs[1],1-least),least),q.inputs[0])      # the shirt folds anew in every pose: the shade of the pose it was cut in would stay on it as stains
        L.new(math('MINIMUM',math('MAXIMUM',ro,.04),1.),q.inputs[1]); L.new(mul(math('SUBTRACT',1,mul(grime,.7)),float(metal)),q.inputs[2]); out=q.outputs[0]
    else:
        h=mul(noise(160,4,.6,same),(.12 if n=='Jersey' else .35)*bump)                                  # height in units of 1 mm
        if n in('Jersey','Trousers','Vest','Pockets','Gaiter','Gloves'):
            h=add(h,mul(noise(48,2 if n=='Jersey' else 5,.6,same,.8),(.6 if n=='Jersey' else 1.1)*bump))
        if n=='Jersey':                                                       # folds the cloth simulation leaves out: across the upper sleeve and under the arm
            warp=noise(9,3,.5,same); v=vec(16,20,74); f=noise(1.,1,.4,v,.8); ridge=math('POWER',math('SUBTRACT',1,math('ABSOLUTE',add(mul(f,2.),-1.))),3.); ar=mul(ramp(AX,.135,.185),ramp(Z,1.07,1.15),ramp(Z,1.43,1.36)); h=add(h,mul(ridge,ar,ramp(warp,.35,.6,.15,1),1.5)); f2=noise(1.,1,.4,vec(15,19,46,3.),1.); r2=math('POWER',math('SUBTRACT',1,math('ABSOLUTE',add(mul(f2,2.),-1.))),2.5); h=add(h,mul(r2,ramp(noise(7,3,.5,same),.36,.62,.1,1),1.2))
        if n=='Trousers': f=noise(1.,3,.55,vec(18,18,55),1.0); ridge=math('POWER',math('SUBTRACT',1,math('ABSOLUTE',add(mul(f,2.),-1.))),3.); h=add(h,mul(ridge,ramp(noise(6,3,.5,same),.42,.62),1.6))
        if n in('Boots',): h=add(h,mul(noise(420,3,.7,same),.35)); h=add(h,mul(ramp(noise(1.,3,.5,vec(30,95,30),.8),.45,.6),mul(ramp(Y,-.075,-.045),ramp(Z,.13,.06)),1.3))
        if n in('ShellFront','ShellBack','EarCups','Radio','Soles'): h=add(h,mul(ramp(noise(70,8,.8,same),.66,.70),-.35))
        bp=N.new('ShaderNodeBump'); bp.inputs['Strength'].default_value=1; bp.inputs['Distance'].default_value=.001; L.new(h,bp.inputs['Height']); b=N.new('ShaderNodeBsdfDiffuse'); L.new(bp.outputs[0],b.inputs['Normal']); o=N.new('ShaderNodeOutputMaterial'); L.new(b.outputs[0],o.inputs[0]); return m,t
    e=N.new('ShaderNodeEmission'); L.new(out,e.inputs[0]); o=N.new('ShaderNodeOutputMaterial'); L.new(e.outputs[0],o.inputs[0]); return m,t
flat=O['Jersey'].data; at=np.empty(len(flat.vertices)*3,np.float32); flat.attributes['cut'].data.foreach_get('vector',at); at[0::3]+=4.; flat.vertices.foreach_set('co',at); flat.update()      # the shirt is painted spread out as it was cut: in the pose of the rig the cloth under the arms is crumpled and would get pits; and aside, because spread out it runs through the sides of the vest and would shade them black
for n in O['Rig'].children: n.hide_render=n.name not in names and n.name not in ('Vest','Jersey','Trousers','Gaiter')
for p in PASSES:
    t0=time.time(); im=bpy.data.images.new(p,SIZE,SIZE,alpha=False,float_buffer=False); im.colorspace_settings.name='sRGB' if p in ROLE else 'Non-Color'
    if p=='normal': im.generated_color=(.5,.5,1,1)
    bpy.ops.object.select_all(action='DESELECT')
    for n in names:
        o=O[n]; m,t=build(n,p); o.data.materials.clear(); o.data.materials.append(m); [setattr(f,'material_index',0) for f in ()]; o.data.polygons.foreach_set('material_index',np.zeros(len(o.data.polygons),np.int32)); q=t.nodes.new('ShaderNodeTexImage'); q.image=im; t.nodes.active=q; o.select_set(True)
        for md in o.modifiers: md.show_render=md.show_viewport=False
    bpy.context.view_layer.objects.active=O[names[0]]; sc.cycles.samples=4 if p in ROLE else 6 if p=='orm' else 6
    if p=='normal': bpy.ops.object.bake(type='NORMAL',normal_space='TANGENT',margin=3,margin_type='EXTEND',use_clear=False)
    else: bpy.ops.object.bake(type='EMIT',margin=3,margin_type='EXTEND',use_clear=False)
    im.filepath_raw=f'{H}/tex/{SHEET}_{p}.png'; im.file_format='PNG'; im.save(); print('BAKE',SHEET,p,round(time.time()-t0,1),flush=True)
