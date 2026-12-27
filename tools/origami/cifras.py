# python cifras.py: las cifras de la ballena (src/world/whale.h), en android/assets/whale_numbers.r8. Necesita numpy y Pillow.
# Cifras a brocha: haces de cerdas a lo largo de cada trazo, con carga desigual, final seco, bordes rotos y goterones
import numpy as np
from PIL import Image,ImageDraw,ImageFilter
W,H=640,896
def bez(p,n=60):
    p=[np.array(q,float) for q in p];t=np.linspace(0,1,n)[:,None]
    if len(p)==2:return p[0]*(1-t)+p[1]*t
    if len(p)==3:return p[0]*(1-t)**2+2*p[1]*t*(1-t)+p[2]*t*t
    return p[0]*(1-t)**3+3*p[1]*t*(1-t)**2+3*p[2]*t*t*(1-t)+p[3]*t**3
def path(*s):return np.concatenate([bez(q) for q in s])
D={
0:[path([(.62,.13),(.18,.02),(.08,.55),(.24,.80)],[(.24,.80),(.45,1.08),(.88,.75),(.86,.42)],[(.86,.42),(.84,.12),(.62,.06),(.42,.15)])],
1:[path([(.28,.30),(.45,.22),(.56,.09)],[(.56,.09),(.55,.5),(.53,.93)])],
2:[path([(.17,.30),(.26,.02),(.88,.04),(.78,.38)],[(.78,.38),(.68,.62),(.36,.78),(.17,.89)]),path([(.15,.89),(.5,.84),(.88,.90)])],
3:[path([(.20,.17),(.45,.04),(.86,.10),(.74,.32)],[(.74,.32),(.66,.44),(.52,.46),(.42,.46)]),path([(.42,.46),(.98,.44),(.96,.90),(.5,.92)],[(.5,.92),(.32,.92),(.18,.84)])],
4:[path([(.56,.08),(.42,.36),(.13,.62)],[(.13,.62),(.5,.60),(.92,.60)]),path([(.70,.32),(.69,.6),(.66,.94)])],
5:[path([(.27,.12),(.25,.28),(.21,.46)],[(.21,.46),(.6,.26),(1.02,.52),(.74,.80)],[(.74,.80),(.55,.96),(.3,.93),(.16,.83)]),path([(.25,.12),(.5,.13),(.84,.09)])],
6:[path([(.72,.08),(.30,.24),(.06,.62),(.24,.83)],[(.24,.83),(.46,1.04),(.90,.88),(.80,.62)],[(.80,.62),(.68,.42),(.34,.48),(.22,.68)])],
7:[path([(.14,.15),(.48,.17),(.86,.11)],[(.86,.11),(.58,.46),(.42,.94)]),path([(.36,.53),(.52,.52),(.74,.48)])],
8:[path([(.76,.18),(.54,.0),(.14,.14),(.30,.34)],[(.30,.34),(.5,.50),(.92,.60),(.80,.80)],[(.80,.80),(.60,1.02),(.12,.92),(.20,.70)],[(.20,.70),(.32,.50),(.76,.42),(.78,.2)])],
9:[path([(.78,.26),(.62,.02),(.16,.08),(.20,.34)],[(.20,.34),(.30,.58),(.72,.48),(.80,.24)],[(.80,.24),(.80,.6),(.62,.93)])],
}
def digit(d,seed=0):
    r=np.random.default_rng(100+d*7+seed);S=2;im=Image.new('L',(W*S,H*S),0);dr=ImageDraw.Draw(im)
    for st in D[d]:
        p=st*[W*.86,H*.94]+[W*.07,H*.03];p=p*S;L=np.r_[0,np.cumsum(np.hypot(*np.diff(p,axis=0).T))];n=int(L[-1]/6);q=np.linspace(0,L[-1],n)
        p=np.c_[np.interp(q,L,p[:,0]),np.interp(q,L,p[:,1])]
        k=np.ones(25)/25;pp=np.pad(p,((12,12),(0,0)),'edge');t=np.gradient(np.c_[np.convolve(pp[:,0],k,'valid'),np.convolve(pp[:,1],k,'valid')],axis=0);t/=np.hypot(*t.T)[:,None]+1e-9;nn=np.c_[-t[:,1],t[:,0]]
        s=q/L[-1];wid=W*S*.088*(1.05-.18*s+.05*np.sin(s*5+r.uniform(0,6)));NB=150
        for b in range(NB):
            o=-1+2*b/(NB-1)+r.normal(0,.012);e=abs(o)
            a0=r.uniform(-.012,.012)+.02*e;end=1-abs(r.normal(0,.035))-.06*(b%7==0)*r.random()
            dry=np.convolve(r.normal(0,1,n+40),np.ones(41)/41**.5,'valid')
            lim=2.6-1.9*s**2.2-1.0*e**6-(1.2 if r.random()<.10 else 0)*s
            x=p+nn*(o*wid)[:,None]+nn*np.convolve(r.normal(0,1,n+30),np.ones(31)/31,'valid')[:,None]*4
            ok=(s>=a0)&(s<=end)&(dry<lim)
            for i in np.nonzero(ok[:-1]&ok[1:])[0]:dr.line([tuple(x[i]),tuple(x[i+1])],fill=int(r.uniform(225,255)),width=int(wid[i]*2/NB*1.5)+2)
        # goterones, donde hay más pintura
        for _ in range(r.integers(1,3)):
            i=int(n*r.uniform(.25,.75));x,y=p[i]+nn[i]*wid[i]*r.uniform(-.3,.3);y+=wid[i]*.5;l=H*S*r.uniform(.05,.13);w0=r.uniform(7,11)*S/2
            dr.line([(x,y),(x+r.uniform(-3,3),y+l)],fill=245,width=int(w0));dr.ellipse([x-w0*.75,y+l-w0*.6,x+w0*.75,y+l+w0*1.3],fill=250)
    for _ in range(22):
        x,y=r.uniform(.05,.95)*W*S,r.uniform(.1,.97)*H*S;a=r.exponential(3)+1.5;dr.ellipse([x-a,y-a,x+a,y+a],fill=230)
    return im.resize((W,H),Image.LANCZOS)
if __name__ == '__main__':
    from pathlib import Path
    out = b''.join(digit(d).resize((320, 448), Image.LANCZOS).tobytes() for d in range(10))
    Path(__file__).resolve().parents[2].joinpath('android/assets/whale_numbers.r8').write_bytes(out)
