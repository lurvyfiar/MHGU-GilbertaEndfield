from pathlib import Path
import struct
import numpy as np
root=Path(__file__).resolve().parent
gpk=(root.parent.parent/'build/gilberta_ef2.gpk').read_bytes()
h=struct.unpack_from('<24I',gpk)
assert h[:2]==(0x324B5047,1)
def table(i,fmt):
    fmt=struct.Struct('<'+fmt)
    return [fmt.unpack_from(gpk,h[i+11]+j*fmt.size) for j in range(h[i])]
def name(x):return x.split(b'\0')[0].decode()
v=np.frombuffer(gpk,'3f,3f,4f,2f,2f,4u2,4u2,u4',h[2],h[13])
idx=np.frombuffer(gpk,'<u4',h[3],h[14])
sub=table(4,'IIiII4B32s')
mat=table(5,'32sI12i32f')
tex=table(6,'64s6I')
bones=table(7,'48shh23f')
remap=np.frombuffer(gpk,'<u2',h[8],h[19])
chains=table(9,'Hh5f')
names=[name(b[0]) for b in bones]
world=np.linalg.inv(np.array([b[-16:] for b in bones]).reshape(-1,4,4).transpose(0,2,1))
def visible():
    for s in sub:
        if s[4]==8:continue
        start,count,off,m=s[:4]
        tri=idx[start:start+count].reshape(-1,3)+off
        yield name(s[-1]),s,mat[m],tri
if __name__=='__main__':
    print(h)
    used=np.zeros(len(bones),int)
    for label,s,m,tri in visible():
        pts=v[np.unique(tri)]
        mask=pts['f6']>0
        np.add.at(used,remap[pts['f5'][mask]],1)
        u=pts['f3']
        print(label,s[:9],m[2:6],m[14:18],len(pts),u.min(0),u.max(0),pts['f0'].min(0),pts['f0'].max(0))
    for j,t in enumerate(tex):print(j,name(t[0]),t[1:5])
    for j,b in enumerate(bones):
        if used[j] or b[2]>=0 or j in [x[0] for x in chains] or any(x[1]==j and used[k] for k,x in enumerate(bones)):
            print(j,names[j],b[1],b[2],used[j], '*' if j in [x[0] for x in chains] else '', *np.round(world[j,:3,3],1))
