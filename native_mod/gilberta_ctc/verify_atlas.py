from arcdata import *
from MT_Framework_Tools import MTframework_MHGU_tex as tex
from PIL import Image
target=Path(sys.argv[1]) if len(sys.argv)>1 else root/'mixed/198/helm.arc'
resources=phys.arc_entries(target.read_bytes())
image,=[e for e in resources if e['name'].endswith('f_helm198_BM')]
info=tex.parse_tex(image['body'])
atlas=tex.decode_mip(info)
print('TEX',atlas.shape,info.format_name,'mips',len(info.mips))
assert atlas.shape in ((2048,2048,4),(4096,4096,4))
def sample(a,u,v):
    h,w=a.shape[:2]
    return a[np.clip(((1-v)*h).astype(int),0,h-1),np.clip((u*w).astype(int),0,w-1)].astype(float)
uvs=np.load(root/'mixed/uv.npz')
assert len(uvs.files)==10
for key,data in uvs.items():
    label=key.split('.')[0]
    source=np.asarray(Image.open(root/'textures'/(label+'.png')))
    u,v,x,y=data.T
    ref=sample(source,u,v)
    result=sample(atlas,x,y)
    err=np.abs(result-ref).mean(0)
    print(label,len(data),'RGBA mean',result.mean(0).round(1),'mean error',err.round(2),'alpha range',result[:,3].min(),result[:,3].max())
    assert result[:,3].max()>0 and result[:,:3].mean()<250
    assert err.mean()<15

