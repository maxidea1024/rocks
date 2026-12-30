# back markings, one per role: word and ship emblem. 0.32 m square centred on x 0, z 1.16
import os,sys; sys.dont_write_bytecode=True
sys.path.insert(0,os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import make_emblem,numpy as np
from PIL import Image,ImageDraw,ImageFont
N=1536; E=(make_emblem.mask(int(.150/.32*N))*255).astype(np.uint8)
for role,word,w in (('shooter','SHOOTER',.235),('director','DIRECTOR',.240),('checker','FINAL CHECK',.262)):
    im=Image.new('L',(N,N)); d=ImageDraw.Draw(im); f=ImageFont.truetype('C:/Windows/Fonts/STENCIL.TTF',400); b=d.textbbox((0,0),word,font=f); t=Image.new('L',(b[2]-b[0],b[3]-b[1])); ImageDraw.Draw(t).text((-b[0],-b[1]),word,font=f,fill=255)
    W=int(w/.32*N); Hh=int(.055/.32*N); t=t.resize((W,Hh),Image.LANCZOS); im.paste(t,((N-W)//2,int((1.32-1.268)/.32*N))); e=Image.fromarray(E); im.paste(e,((N-e.width)//2,int((1.32-1.203)/.32*N)),e); im.save(f'mark_{role}.png')
