"""Decode the top BC7 mip with Pillow's native BCN decoder, and bake flat RGBA."""
from gpk import *
from PIL import Image
from functools import lru_cache
out=root/'textures'
out.mkdir(exist_ok=True)

@lru_cache(None)
def decode(j):
    label,w,h,mips,fmt,offset,size=tex[j]
    assert j>=0 and fmt in (145,146) and size>=w*h
    im=Image.frombytes('RGBA',(w,h),gpk[offset:offset+w*h],'bcn',(7,'BC7'))
    print(name(label),im.getextrema())
    im.save(out/(name(label)+'.png'))
    return im

def srgb(x):
    x=np.clip(x,0,1)
    return np.where(x<=0.0031308,x*12.92,1.055*x**(1/2.4)-0.055)
def rgba(c,a):
    pixels=np.dstack((*[np.broadcast_to(t,a.shape) for t in c],a))
    return Image.fromarray((np.clip(pixels,0,1)*255).round().astype('uint8'))
def sample(j,u,v):
    data=np.asarray(decode(j),dtype='f')/255
    return data[(v*data.shape[0]).astype(int)%data.shape[0],(u*data.shape[1]).astype(int)%data.shape[1]]
for label,s,m,t in visible():
    if label.endswith('shadow'):
        mask=np.asarray(decode(m[4]))[:,:,0]/255
        im=rgba(srgb(np.array([.24,.16,.22] if label=='eyeshadow' else [.36,.22,.20])),mask*.4)
    elif label=='vfx':
        v0,u=(np.indices((1024,1024),dtype='f')+.5)/1024
        d=(sample(m[5],u,v0)*2-1)*.08
        main=sample(m[2],u+d[:,:,0],v0+d[:,:,1])[:,:,0]
        mask=sample(m[3],u,v0)[:,:,0]
        blend=sample(m[4],u*1.4,v0*1.4)[:,:,0]
        e=np.clip(main*mask*(.55+.85*blend),0,1.5)
        c=[srgb(tint*(1+.5*e)*gain) for tint,gain in zip([1,.36+.52*blend,.24+.32*blend],np.clip(np.array(m[14:17])*.15,.5,2))]
        im=rgba(c,np.where(e<.03,0,np.minimum(.92,e*.85)))
    else:
        im=decode(m[2]).copy()
        if not s[5]:im.putalpha(255)
        if m[3]>=0:decode(m[3])
    print('BAKED',label,im.getextrema())
    assert im.getextrema()[3][1]>0 and np.std(np.asarray(im).astype('f'),axis=(0,1)).max()>0
    im.save(out/(label+'.png'))

