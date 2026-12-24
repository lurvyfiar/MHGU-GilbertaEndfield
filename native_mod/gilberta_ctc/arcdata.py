from pathlib import Path
import sys, numpy as np,struct
from zipfile import ZipFile
root=Path(__file__).resolve().parent
sys.path.insert(0,str(root/'mt'))
from MT_Framework_Tools import MTframework_MHGU_ccl as ccl,MTframework_MHGU_phys as phys
with ZipFile(root/'Gilberta198.zip') as z:
    entries=phys.arc_entries(z.read(next(x for x in z.namelist() if x.endswith('/helm.arc'))))
mod=phys.find_entry(entries,b'MOD\x00')['body']
ctc=phys.find_entry(entries,b'CTC\x00')['body']
caps=ccl.parse_ccl(ccl.find_ccl(entries)['body'])
geo=ccl._CclClearance(mod,ctc,.75,None)
seeds,frame=ccl._body_capsule_seeds(geo.mats,geo.centers,None)
if __name__=='__main__':
    for e in entries:print(e['name'],len(e['body']))
    for x in caps:print(x['a'],x['b'],geo.radius(*geo.p_q(x))-x['radius'])
    for x in seeds:
        p,q=geo.p_q(x)
        print(x['a'],x['b'],p.round(2),q.round(2),round(x['radius'],2),round(geo.radius(p,q),2))
        if x['a'] in (0,1,6,10):
            for f in [0,.25,.5,.75,1]:
                u=p+(q-p)*f
                g=geo.gaps(u,u)
                print(' ',f,round(g.min()-.75,2),geo.ids[g.argmin()],geo.starts[g.argmin()].round(1),geo.radii[g.argmin()])
    print(frame)
