"""Build GPK2 from the Wilds Gilberta v3.1 and Endfield Shader Pack v2.3 zips.
Windows x64, Python 3.10+, numpy. Cache the pinned DirectStorage CPU codec in build/.
"""
import argparse
from collections import Counter
import ctypes as ct
import hashlib
import io
from pathlib import Path
import struct
import urllib.request
import uuid
import zipfile

import numpy as np

BUILD = Path(__file__).resolve().parents[2] / 'build'
DEPLOY = Path(r'D:\Games\V0.20.0\engine_modules\GilbertaEndfield\gilberta_ef2.gpk')
HEADER = struct.Struct('<24I')
SIZES = (76, 4, 56, 212, 88, 144, 2, 24, 32, 56, 16)
LABELS = 'vertices indices submeshes materials textures bones skin chains colliders shapes deltas'.split()
DXGI = {28:37, 29:43, 71:133, 72:134, 77:137, 78:138, 80:139, 83:141, 98:145, 99:146}
VERT = np.dtype('3f4,3f4,4f4,2f4,2f4,4u2,4u2,u4')
CANON = ['root','Hip','Spine_0','Spine_2','Neck_0','Head']
for parts in [('Shoulder','UpperArm','Forearm','Hand'), ('Thigh','Shin','Foot','Toe')]:
    CANON += [side+'_'+part for side in 'LR' for part in parts]
# No dedicated right weapon or single rear hair socket. Use the palm and
# first rear braid. Coat L/R in the artist names are reversed in model space.
CANON += ['R_Palm','Spine_2_WpConst','clothes_piaodai_R_d_01_jnt',
          'clothes_piaodai_L_d_01_jnt','hair_base_L_a_01_jnt']


def check(ok, message):
    if not ok:
        raise ValueError(message)


def u(data, pos):
    return struct.unpack_from('<I', data, pos)[0]


def member(z, suffix):
    name, = [k for k in z.namelist() if k.endswith(suffix)]
    return z.read(name)


class GDeflate:
    def __init__(self):
        package = BUILD / 'ds.zip'
        if not package.exists():
            url = ('https://api.nuget.org/v3-flatcontainer/microsoft.direct3d.directstorage/'
                   '1.2.3/microsoft.direct3d.directstorage.1.2.3.nupkg')
            with urllib.request.urlopen(url, timeout=60) as response:
                package.write_bytes(response.read())
        data = package.read_bytes()
        check(hashlib.sha256(data).hexdigest() ==
              '00a555cbb5734b35b67f63c2c0a3878e3ab4a25fbef44351090721f4941867c0', 'DirectStorage hash')
        with zipfile.ZipFile(io.BytesIO(data)) as z:
            for dll in ('dstoragecore.dll','dstorage.dll'):
                path = BUILD / 'gpk-codec' / dll
                path.parent.mkdir(exist_ok=True)
                binary = z.read('native/bin/x64/'+dll)
                if not path.exists() or path.read_bytes() != binary:
                    path.write_bytes(binary)
        self.core = ct.WinDLL(str(path.with_name('dstoragecore.dll')))
        self.lib = ct.WinDLL(str(path))
        ptr, size = ct.c_void_p, ct.c_size_t
        self.codec = ptr()
        iid = uuid.UUID('84ef5121-9b43-4d03-b5c1-cc34606b262d').bytes_le
        check(self.lib.DStorageCreateCompressionCodec(1, 1, iid, ct.byref(self.codec)) == 0, 'GDeflate codec')
        table = ct.cast(self.codec, ct.POINTER(ct.POINTER(ptr)))[0]
        self.decode = ct.WINFUNCTYPE(ct.c_long, ptr, ptr, size, ptr, size, ptr)(table[4])
        self.release = ct.WINFUNCTYPE(ct.c_ulong, ptr)(table[2])

    def unpack(self, block, length):
        if block[:2] != b'\x04\xfb':
            check(len(block) == length, 'unrecognized TEX payload')
            return block
        output = ct.create_string_buffer(length)
        written = ct.c_size_t()
        hr = self.decode(self.codec, block, len(block), output, length, ct.byref(written))
        check(hr == 0 and written.value == length, f'GDeflate {hr:x} {written.value}/{length}')
        return output.raw


def pitch(w, h, fmt):
    if fmt in (37,43):
        return w*4, h
    return ((w+3)//4)*(8 if fmt in (133,134,139) else 16), (h+3)//4


def texture(data, codec):
    check(data[:4] == b'TEX\0' and u(data,4) == 241106027, 'TEX version')
    w,h,depth,layers,table,dx = struct.unpack_from('<HHHBBI', data, 8)
    fmt, levels = DXGI[dx], table//16
    check(depth == layers == 1 and levels and table%16 == 0, 'TEX dimensionality')
    pixels = bytearray()
    for i in range(levels):
        stride, size = struct.unpack_from('<II', data, 48+i*16)
        length, off = struct.unpack_from('<II', data, 40+table+8*i)
        start = 40+levels*24+off
        raw = codec.unpack(data[start:start+length], size)
        row, rows = pitch(max(w>>i,1),max(h>>i,1),fmt)
        check(stride >= row and size == stride*rows, 'TEX row pitch')
        pixels.extend(np.frombuffer(raw,'u1').reshape(rows,stride)[:,:row].tobytes())
    return (w,h,levels,fmt), pixels


SLOTS = ['BaseDielectricMap BaseAlphaMap EF_MainTex', 'NormalRoughnessOcclusionMap EF_MaskTex',
         'AlphaTranslucentOcclusionSSSMap EF_BlendTex', 'EF_SDFMap EF_DisturbTex',
         'EF_DiffRamp','EF_ShadowLut','EF_SpecRamp EF_HairP','EF_MatcapTex EF_SpecNormal',
         'EF_EmissionMap EF_LineMap','EF_StrokeMap EF_EmotionMap','EF_SDFMask','EF_ExtraAlphaMask']
TYPES = dict(body=0,face=1,hair=2,hair2=2,brow=3,iris=3,cloth=4,vfx=5,eyeshadow=6,hairshadow=7)


def materials(data, shader, tex_names):
    def string(p):
        start = u(data,p)
        end = start
        while data[end:end+2] != b'\0\0' and end < len(data):
            end += 2
        return data[start:end].decode('utf-16-le')

    check(data[:4] == b'MDF\0', 'MDF magic')
    templates = {Path(k).name.split('.mmtr.')[0] for k in shader.namelist() if '.mmtr.' in k}
    check(b'HeadForward' in member(shader, 'endfield_npr_face_sdf.lua'), 'missing SDF driver')
    result = {}
    for i in range(u(data,4)>>16):
        a = 16+100*i
        name = string(a)
        st = 8 if name.startswith('zoutline_') else TYPES[name]
        template = Path(string(a+84)).stem
        if st <= 5:
            check(template in templates and template.endswith(['Skin','Skin','Hair','Eye','Cloth','VFX'][st]),
                  (name,template))
        props = {}
        for j in range(u(data,a+52),u(data,a+52)+24*u(data,a+16),24):
            props[string(j)] = struct.unpack_from('<%df'%u(data,j+20),data,u(data,a+76)+u(data,j+16))
        tex = {}
        for j in range(u(data,a+60),u(data,a+60)+32*u(data,a+20),32):
            key = Path(string(j+16)).stem.lower()
            if key in tex_names:
                tex[string(j)] = tex_names.index(key)
        slots = [max(tex.get(k,-1) for k in s.split()) for s in SLOTS]
        if st == 2:
            slots[6],slots[10] = tex['EF_HairP'],tex['EF_SpecRamp']
        check(set(tex.values()) <= set(slots), (name,tex))
        mask = sum(1<<j for j,t in enumerate(slots) if t >= 0)

        def val(k, default=0):
            return props.get(k,(default,))[0]

        def color(k, default):
            rgb = props.get(k,default)
            return (rgb*3)[:3]

        gpu = (*color('EF_TintColor',color('ColorParam',(1,1,1))),val('AlphaTest_Ref') if st==2 else 0,
               *color('EF_ShadowTint',(.72,.62,.68)),val('EF_ShadowMaskStrength',1),
               *color('EF_RimLightColor',(1,.88,.82)),val('EF_RimLightStart',.55),
               *color('EF_EmissionColor',(0,0,0)),val('EF_EmissionExposure'),
               st,val('EF_LitCos'),val('EF_ShadowCos'),val('EF_SDFStrength'),
               val('EF_SDFBack'),val('EF_UseShadowLut'),val('EF_ShadowColorBrightness',1),
               val('EF_ShadowColorSaturation',1),val('RoughnessParam',1),val('MetalParam'),
               val('EF_ToonSpecGain'),val('EF_IridescentGain'),val('EF_AnisotropyIntensity'),
               val('EF_ParallaxScale'),val('VertexPush'),mask)
        result[name] = struct.pack('<32sI12i32f',name.encode(),st,*slots,*gpu)
        print(f'  {name:16} {template:35} type={st} mask={mask:03x}')
    return result


def re_hash(name):
    data = name.encode('utf-16-le')
    h, mask = 0xffffffff, 0xffffffff
    for i in range(0, len(data), 4):
        k = int.from_bytes(data[i:i+4], 'little') * 0xcc9e2d51 & mask
        h ^= ((k << 15) | (k >> 17)) * 0x1b873593 & mask
        if i + 4 <= len(data):
            h = (((h << 13) | (h >> 19)) * 5 + 0xe6546b64) & mask
    h ^= len(data)
    h = (h ^ (h >> 16)) * 0x85ebca6b & mask
    h = (h ^ (h >> 13)) * 0xc2b2ae35 & mask
    return h ^ (h >> 16)


def physics(chain, clsp, bones, parents, scale):
    by_hash = {re_hash(n):i for i,n in enumerate(bones)}
    check(chain[:8] == b'\x0e\0\0\0chn2' and chain[82] == 0, 'expected Wilds CLSP colliders')
    settings = {}
    for i in range(chain[81]):
        p = u(chain,64)+184*i
        gravity,damping,spring = struct.unpack_from('<f8xf28xf',chain,p+20)
        settings[u(chain,p+8)] = (-gravity/9.8,damping,spring)
    nodes, collisions = bytearray(),bytearray()
    for i in range(chain[80]):
        p = u(chain,40)+104*i
        base,setting,count = struct.unpack_from('<QIB',chain,p)
        gravity,damping,spring = settings[setting]
        bone = by_hash[u(chain,p+88)]
        indices = []
        for j in range(count):
            check(bone >= 0, 'bad chain termination')
            indices.append(bone)
            bone = parents[bone]
        for j,idx in enumerate(reversed(indices)):
            angle,radius,weight = struct.unpack_from('<f12xf36xf',chain,base+96*j+16)
            parent = len(nodes)//24-1 if j else -1
            nodes.extend(struct.pack('<Hh5f',idx,parent,radius*scale,damping,spring,gravity*weight,angle))
    check(clsp[:4] == b'CLSP', 'CLSP magic')
    tapered = 0
    for i in range(u(clsp,4)):
        kind,h,h2,*v = struct.unpack_from('<3I20x9f',clsp,u(clsp,8)+112*i)
        check(kind in (0,1,3) and h == h2, 'unexpected CLSP shape')
        tapered += kind == 3
        radius = max(v[3],v[7]) if kind == 3 else v[8]
        collisions.extend(struct.pack('<HBB7f',by_hash[h],kind != 0,0,
                                      *(np.array(v[:3]+v[4:7]+[radius])*scale)))
    print(f'CHAIN2 groups={chain[80]} CLSP tapered capsules={tapered} (larger radius for GPK)')
    return nodes,collisions


def morphs(m, names, data, scale):
    # Wilds typing=1 stores shape-major 11:10:11 position + packed normal.
    # The contract only has positions. Neutral code is the lower midpoint.
    lod = u(m,u(m,u(m,80)+16))
    check(struct.unpack_from('<HH',m,lod) == (1,1), 'blend target layout')
    target,box = struct.unpack_from('<QQ',m,lod+16)
    count = struct.unpack_from('<H',m,target+2)[0]
    spans = np.frombuffer(m,'<u4',4*m[target+6],u(m,target+8)).reshape(-1,4)
    vertices = []
    for start,offset,n,_ in spans:
        check(len(vertices) == offset, 'sparse range order')
        vertices.extend(range(int(start),int(start+n)))
    ids = np.array(vertices,dtype='<u4')
    aabb = np.frombuffer(m,'<f4',8,box).reshape(2,4)[:,:3]
    check(np.allclose(aabb[0],-aabb[1]), 'asymmetric morph ranges')
    packed = np.frombuffer(m,'<u4',count*len(ids)*2,data).reshape(count,-1,2)
    headers, deltas = bytearray(),bytearray()
    for j,values in enumerate(packed[:,:,0]):
        name = names[struct.unpack_from('<H',m,u(m,144)+2*j)[0]]
        keep = values != 0x7feffbff
        v = values[keep]
        xyz = np.column_stack((v&2047,(v>>11)&1023,v>>21))
        delta = (xyz.astype(float)/[1023,511,1023]-1)*aabb[1]*scale
        out = np.empty(len(v),dtype='u4,3f4')
        out['f0'],out['f1'] = ids[keep],delta
        headers.extend(struct.pack('<48sII',name.encode(),len(deltas)//16,len(v)))
        deltas.extend(out.tobytes())
    return headers,deltas


def skeleton(m, bone_names, origin, scale):
    p = u(m,120)
    count,skin = struct.unpack_from('<II',m,p)
    parents = np.ndarray((count,),'<i2',m,u(m,p+16)+2,strides=(16,))
    world = np.frombuffer(m,'<f4',count*16,u(m,p+32)).reshape(-1,4,4).transpose(0,2,1).astype(float)
    inv = np.frombuffer(m,'<f4',count*16,u(m,p+40)).reshape(-1,4,4).transpose(0,2,1)
    check(np.max(abs(world@inv-np.eye(4))) < .001, 'source inverse bind')
    world[:,:3,3] = (world[:,:3,3]-origin)*scale
    # Project the source's slightly rounded bases onto SO(3) before calculating
    # local quaternions and inverse binds from the same rigid frames.
    left,sv,right = np.linalg.svd(world[:,:3,:3])
    check(np.max(abs(sv-1)) < .001, 'unexpected bone scale')
    world[:,:3,:3] = left@right
    inverse = np.linalg.inv(world)
    result = bytearray()
    check(set(CANON) <= set(bone_names), 'missing canonical bones')
    for i,name in enumerate(bone_names):
        parent = parents[i]
        check(-1 <= parent < i, 'bone topology')
        local = inverse[parent]@world[i] if parent >= 0 else world[i]
        # Principal eigenvector of the symmetric quaternion matrix, xyzw.
        r = local[:3,:3]
        k = np.zeros((4,4))
        k[:3,:3] = r+r.T-np.eye(3)*np.trace(r)
        k[3,:3] = r[2,1]-r[1,2], r[0,2]-r[2,0], r[1,0]-r[0,1]
        k[3,3] = np.trace(r)
        q = np.linalg.eigh(k)[1][:,-1]
        slot = CANON.index(name) if name in CANON else -1
        result.extend(struct.pack('<48shh23f',name.encode(),parent,slot,*local[:3,3],*q,*inverse[i].T.flat))
    return result,m[p+48:p+48+skin*2],parents


def mesh(m, mdf, chain, clsp):
    check(m[:4] == b'MESH' and u(m,4) == 240704828 and u(m,8) == len(m), 'mesh version')
    names = []
    for i in range(struct.unpack_from('<H',m,20)[0]):
        p = u(m,u(m,152)+8*i)
        names.append(m[p:m.index(0,p)].decode())
    lod = u(m,u(m,u(m,48)+56))
    check(m[lod] == 1, 'expected single LOD0 group')
    group = u(m,u(m,lod+8))
    n,ni = struct.unpack_from('<II',m,group+8)
    buf = u(m,88)
    base = u(m,buf+8)
    streams = {}
    for i in range(struct.unpack_from('<H',m,buf+32)[0]):
        kind,stride,offset = struct.unpack_from('<HHI',m,u(m,buf)+8*i)
        streams[kind] = np.ndarray((n,stride),'u1',m,base+offset)
    v = np.empty(n,dtype=VERT)
    pos = streams[0].view('<f4')
    sk = u(m,120)
    bone_names = [names[i] for i in np.frombuffer(m,'<u2',u(m,sk),u(m,136))]
    origin = np.frombuffer(m,'<f4',3,u(m,sk+32)+64*bone_names.index('Hip')+48).astype(float)
    scale = 105/(origin[1]-pos[:,1].min())
    v['f0'] = (pos-origin)*scale
    normal = streams[1].view('i1').astype('f4')/127
    v['f1'],v['f2'] = normal[:,:3],normal[:,4:]
    v['f3'],v['f4'] = streams[2].view('<f2'),streams.get(3,streams[2]).view('<f2')
    v['f7'] = streams[5].view('<u4')[:,0] if 5 in streams else 0xffffffff
    skin = streams[4]
    joint = skin[:,:8].view('<u4')
    v['f5'] = np.column_stack((joint[:,0]&1023,(joint[:,0]>>10)&1023,
                               (joint[:,0]>>20)&1023,joint[:,1]&1023))
    check(not skin[:,12:].any(), 'more than four weights')
    v['f6'] = skin[:,8:12].astype('<u2')*257
    print(f'streams={list(streams)} UV1={"source" if 3 in streams else "UV0"} '
          f'color={"source" if 5 in streams else "white"} cm/unit={scale:.8f} minY={v["f0"][:,1].min()}')
    indices = np.frombuffer(m,'<u2',ni,base+u(m,buf+28)).astype('<u4')
    materials,submeshes = bytearray(),bytearray()
    for i in range(m[group+1]):
        mat,count,start,offset = struct.unpack_from('<B7xIII',m,group+16+32*i)
        name = names[struct.unpack_from('<H',m,u(m,128)+mat*2)[0]]
        material = mdf[name]
        st = u(material,32)
        alpha = st in (5,6,7) or name == 'hair2'
        outline = st == 8
        if outline:
            # Source outlines are already inverted. Normalize to outward winding
            # so Vulkan's front culling only inverts once.
            tri = indices[start:start+count].reshape(-1,3)
            tri[:,[1,2]] = tri[:,[2,1]]
        cull = 2 if outline else (0 if alpha or st in (2,4) else 1)
        submeshes.extend(struct.pack('<IIiII4B32s',start,count,offset,i,st,alpha,cull,
                                     not (alpha or outline),2 if alpha else int(outline),name.encode()))
        materials.extend(material)
    bones,remap,parents = skeleton(m,bone_names,origin,scale)
    nodes,colliders = physics(chain,clsp,bone_names,parents,scale)
    shapes,deltas = morphs(m,names,base+u(m,buf+52),scale)
    return [v.tobytes(),indices.tobytes(),submeshes,materials,None,bones,remap,nodes,colliders,shapes,deltas]



def align(n):
    return (n+15)&~15


def build(z, shader):
    keys = [k for k in z.namelist() if '.tex.' in k]
    names = [Path(k).name.split('.')[0] for k in keys]
    mdf = materials(member(z,'0012.mdf2.45'),shader,[k.lower() for k in names])
    sections = mesh(member(z,'0012.mesh.241111606'),mdf,member(z,'0012.chain2.14'),member(z,'0012.clsp.3'))
    sections[4] = bytearray(len(keys)*88)
    offsets,counts = [],[]
    end = HEADER.size
    for section,size in zip(sections,SIZES):
        check(len(section)%size == 0,'record stride')
        offsets.append(align(end))
        counts.append(len(section)//size)
        end = align(end)+len(section)
    out = bytearray(end)
    HEADER.pack_into(out,0,0x324b5047,1,*counts,*offsets)
    codec = GDeflate()
    try:
        for i,key in enumerate(keys):
            desc,pixels = texture(z.read(key),codec)
            out.extend(bytes(align(len(out))-len(out)))
            struct.pack_into('<64s6I',sections[4],88*i,names[i].encode(),*desc,len(out),len(pixels))
            out.extend(pixels)
    finally:
        codec.release(codec.codec)
    for start,section in zip(offsets,sections):
        out[start:start+len(section)] = section
    return out


def verify(data):
    h = HEADER.unpack_from(data)
    check(h[:2] == (0x324b5047,1), 'header')
    counts,off = h[2:13],h[13:]
    end = HEADER.size
    for p,n,size in zip(off,counts,SIZES):
        check(p == align(end) and p+n*size <= len(data), 'section bounds')
        end = p+n*size
    v = np.frombuffer(data,VERT,counts[0],off[0])
    check(v['f5'].max() < counts[6] and (v['f6'].sum(1) == 65535).all(), 'skinning')
    check(np.frombuffer(data,'<u2',counts[6],off[6]).max() < counts[5], 'skin remap')
    index = np.frombuffer(data,'<u4',counts[1],off[1])
    total = 0
    used = set()
    for i in range(counts[2]):
        start,n,base,mat,st = struct.unpack_from('<IIiII',data,off[2]+56*i)
        check(n%3 == 0 and start+n <= len(index) and index[start:start+n].max()+base < len(v),'draw bounds')
        total += n
        p = off[3]+mat*212
        slots = struct.unpack_from('<12i',data,p+36)
        used.update(s for s in slots if s >= 0)
        mask = sum(1<<j for j,t in enumerate(slots) if t>=0)
        check(mat<counts[3] and u(data,p+32)==st and struct.unpack_from('<f',data,p+208)[0]==mask,'material')
    check(used == set(range(counts[4])), 'texture coverage')
    formats,mips = Counter(),0
    for i in range(counts[4]):
        w,h,levels,fmt,start,n = struct.unpack_from('<6I',data,off[4]+88*i+64)
        length = sum(int(np.prod(pitch(max(w>>j,1),max(h>>j,1),fmt))) for j in range(levels))
        check(start == align(end) and length == n, 'mip chain')
        end = start+n
        formats[fmt] += 1
        mips += levels
    check(end == len(data), 'payload end')
    slots = [struct.unpack_from('<h',data,off[5]+144*i+50)[0] for i in range(counts[5])]
    check(sorted(s for s in slots if s>=0)==list(range(27)), 'canonical mapping')
    for i in range(counts[9]):
        start,n = struct.unpack_from('<II',data,off[9]+56*i+48)
        check(start+n<=counts[10], 'shape span')
    check(np.frombuffer(data,'<u4',counts[10]*4,off[10])[::4].max()<len(v),'shape vertex')
    print(dict(zip(LABELS,counts)))
    print(f'drawn indices={total} triangles={total//3} padding={counts[1]-total} canonical=27/27')
    print(f'VkFormat={dict(formats)} mips={mips} bytes={end} sha256={hashlib.sha256(data).hexdigest()}')


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('--character',type=Path,default=Path(r'D:\edge chrome\MHWilds - Gilberta v3.1.zip'))
    cli.add_argument('--shader',type=Path,default=Path(r'D:\Games\Endfield Style Shader Pack 2 v2.3.0.zip'))
    cli.add_argument('--output',type=Path,default=BUILD/'gilberta_ef2.gpk')
    cli.add_argument('--deploy',action='store_true')
    args = cli.parse_args()
    BUILD.mkdir(exist_ok=True)
    with zipfile.ZipFile(args.character) as z, zipfile.ZipFile(args.shader) as shader:
        package = build(z,shader)
    verify(package)
    for path in dict.fromkeys([args.output]+([DEPLOY] if args.deploy else [])):
        path.parent.mkdir(parents=True,exist_ok=True)
        temp = path.with_suffix('.gpk.tmp')
        temp.write_bytes(package)
        check(temp.read_bytes() == package, 'disk verification')
        temp.replace(path)
        print('Verified',path)

