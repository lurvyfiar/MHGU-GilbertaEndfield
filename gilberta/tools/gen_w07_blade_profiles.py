"""Build a local-palette blade path for each v212 w07 rig (offline only)."""
from collections import defaultdict
from math import dist
from struct import unpack_from
from gen_armor_fingerprints import ROOT, extract, floats, read_mod

BACKEND = ROOT / 'backend'
FOLDER = ROOT.parents[1] / 'V0.20.0/runtime/data/romfs/nativeNX/arc/weapon/w07'


def models():
    rigs = (BACKEND/'weapon_fingerprints.h').read_text('ascii').split('};', 1)[0].splitlines()[2:]
    indices = {row.strip(): i for i, row in enumerate(rigs)}
    for path in sorted(FOLDER.glob('*.arc')):
        arc = path.read_bytes()
        names = [arc[12+80*i:76+80*i].split(b'\0')[0].split(b'\\')[-1].decode()
                 for i in range(unpack_from('<H', arc, 6)[0])
                 if unpack_from('<I', arc, 76+80*i)[0] == 0x58A15856]
        for name, data in zip(names, read_mod(path), strict=True):
            if name.startswith('saya'):
                continue
            (_, _, bb, scale), _ = next(extract(data, 5, weapon=True))
            n, m = unpack_from('<HH', data, 6)
            joints, mesh, vb, ib = unpack_from('<I8xIII', data, 36)
            if not 1 <= n <= 16 or data[joints+1] != 255:
                raise ValueError(name)
            key = '{{%s},%s,%d,0,0,1},' % (floats(bb), floats([scale]), n)
            vertices, triangles = [], []
            for i in range(m):
                h = mesh + i*48
                vc, stride, start, offset, fmt, first, count = unpack_from('<H6xBx5I', data, h+2)
                # Ignore the simplified shadow strips.
                if fmt in (0xB0983013, 0xDB7DA014):
                    continue
                strip = unpack_from(f'<{count}H', data, ib + first*2)
                verts = {}
                for j in sorted(set(strip) - {65535}):
                    assert start <= j < start+vc
                    at = vb + offset + j*stride
                    x, y, z, w = unpack_from('<4h', data, at)
                    pos = tuple(b + v*scale/32767 for b, v in zip(bb, (x, y, z)))
                    weights = [0.] * n
                    if fmt in (0xA8FAB018, 0xD877801B, 0xCBF6C01A):
                        weights[w] = 1.
                    elif fmt in (0xB3921020, 0xC31F201D, 0xA013501F):
                        a, b = unpack_from('<2e', data, at + (16 if fmt == 0xB3921020 else 20))
                        weights[int(a)] += w/32767
                        weights[int(b)] += 1-w/32767
                    elif fmt == 0x64593025:
                        u, v = unpack_from('<2e', data, at+24)
                        for k, f in zip(data[at+16:at+20], (w/32767, u, v, 1-w/32767-u-v)):
                            weights[k] += f
                    else:
                        raise ValueError(hex(fmt))
                    verts[j] = pos, tuple(weights)
                    vertices.append(verts[j])
                for a, b, c in zip(strip, strip[1:], strip[2:]):
                    if 65535 not in (a, b, c) and len({a,b,c}) == 3:
                        triangles.append((verts[a],verts[b],verts[c]))
            yield indices[key], name, vertices, triangles, data

# Guard centers on the shaft (model cm), measured in the full-detail strips.
# Models without a distinct tsuba use the socket plane.
GUARD = {
    827:10, 830:17, 832:28, 833:36, 834:24, 835:48, 836:22, 838:21, 840:10,
    841:8, 843:10, 845:20, 847:11, 849:17, 851:11, 852:22, 854:21,
    856:19, 858:10, 860:9, 861:25, 863:12, 865:14, 866:20, 868:19,
    870:23, 872:8, 873:14, 877:8, 878:20, 879:19, 881:21, 884:12,
    887:18, 888:10, 890:43, 891:19, 893:17, 894:27, 895:17, 897:10,
    899:5, 901:10, 902:17, 904:5, 905:20, 907:14, 908:12, 910:19,
    912:12, 914:14, 915:8, 916:13, 918:25, 920:10, 922:30, 924:9,
    926:32, 927:13, 929:20, 930:14, 934:23, 937:18, 939:19, 941:13,
    945:41, 946:15, 948:15, 949:15, 951:12, 953:14, 955:30, 956:66,
    957:13, 959:21, 960:24, 961:14, 963:22, 965:12, 966:47, 967:16,
    970:14, 972:18, 974:18, 976:47, 977:14, 979:24, 981:25, 982:49,
    984:23, 988:10, 989:17, 991:11,
}


def section(triangles, z, bone, axis=2, window=None):
    """Perimeter-weighted section center. Clip out other prongs and accessories."""
    samples = []
    for tri in triangles:
        if bone is not None and any(w[bone] < .999 for p,w in tri):
            continue
        hits = []
        for (p,w),(q,v) in zip(tri, tri[1:]+tri[:1]):
            if (p[axis] < z) != (q[axis] < z):
                t = (z-p[axis]) / (q[axis]-p[axis])
                hits.append(tuple(a+(b-a)*t for a,b in zip(p+w,q+v)))
        if len(hits) == 2:
            a,b = hits
            mid = tuple((x+y)*.5 for x,y in zip(a,b))
            if window and not window[0] < mid[2-axis] < window[1]:
                continue
            samples.append((dist(a[:3],b[:3]),mid))
    total = sum(k for k,_ in samples)
    if total <= 0:
        raise ValueError((z,bone,axis,window))
    center = tuple(sum(k*p[i] for k,p in samples)/total for i in range(len(samples[0][1])))
    return center[:3], center[3:]


# Cross the long hooks in X after the elbow. A single Z sweep would hit the
# spines instead of the terminal cutting point. Bounds select the outer arm.
HOOKS = {
    894: ((63,105,150), (-20,-60), 150),
    945: ((83,126,151), (-32,-78), 128),
    965: ((54,92,122), (-41,-85), 112),
    966: ((82,118,145), (-25,-72), 134),
    969: ((42,94,140), (-25,-80), 122),
    976: ((80,116,125), (-35,-86,-125), 110),
}
# Local palette joint and stations from hinge towards the folded tip.
FOLDS = {943:(3,(88,48,16)), 944:(1,(101,61,26)), 958:(3,(104,70,36))}


def profile(rig, name, verts, tris, data):
    n = len(verts[0][1])
    def rigid(p, bone):
        return p, tuple(int(i==bone) for i in range(n))
    start = GUARD.get(rig,0)
    guard = rigid((0.,0.,start),0)
    if rig in FOLDS:
        bone, levels = FOLDS[rig]
        joints, = unpack_from('<I',data,36)
        assert data[joints+24*bone+1] == 0
        pivot = unpack_from('<3f',data,joints+24*n+64*bone+48)
        blade = [v for v in verts if v[1][bone] == 1]
        if rig == 958:
            # The bevel has two ends. Choose the cutting corner, not the spine.
            tip = min(blade, key=lambda v: dist(v[0],(-17.2358,-2.4048,7.6458)))
            assert dist(tip[0],(-17.2358,-2.4048,7.6458)) < .001
        else:
            tip = min(blade,key=lambda v:v[0][2])
        shaft = [section(tris,55,0)] if rig == 943 else []
        return [guard,*shaft,rigid(pivot,bone),*(section(tris,z,bone) for z in levels),tip]
    if rig in HOOKS:
        zs,xs,low = HOOKS[rig]
        return [guard,*(section(tris,z,None) for z in zs),
                *(section(tris,x,None,0,(low,210)) for x in xs),min(verts,key=lambda v:v[0][0])]

    # Animated inserts on other weapons are tassels, chains or surface details.
    # These models instead weight the actual blade or the extending tip.
    bone = None if rig in (922,930,955,960) else 0
    candidates = [v for v in verts if bone is None or v[1][bone]>.999]
    if rig == 930:  # thin filament protruding from the ferrule
        candidates = [v for v in candidates if v[1][1]>.9]
    tip = max(candidates, key=lambda v:(v[0][2],v[0][0],-abs(v[0][1])))
    mid = []
    for f in (.22,.47,.70,.89):
        z = start + f*(tip[0][2]-start)
        bounds = None
        if rig in (934,960) or (rig in (840,851,959) and f >= .70):
            bounds = (0,60) if tip[0][0]>0 else (-60,0)
        if rig in (835,890) and f < .89:
            bounds = (-30,40)
        mid.append(section(tris,z,bone,window=bounds))
    return [guard,*mid,tip]


def encode(point):
    pos,weights = point
    slots = sorted(range(len(weights)),key=lambda i:-weights[i])[:4]
    total = sum(weights[i] for i in slots)
    assert abs(total-1) < .001 and min(weights) > -.001
    values = [round(255*weights[i]/total) for i in slots]
    values[0] += 255-sum(values)
    assert all(0 <= w <= 255 for w in values) and sum(values)==255
    ids = [i if w else 0 for i,w in zip(slots,values)]
    return (tuple(round(v,5) for v in pos),tuple(ids+[0]*(4-len(ids))),tuple(values+[0]*(4-len(ids))))


def generate():
    names, profiles = defaultdict(list), {}
    for rig,name,verts,tris,data in models():
        points = list(map(encode,profile(rig,name,verts,tris,data)))
        assert 4 <= len(points) <= (8 if rig in HOOKS or rig in FOLDS else 6)
        if rig not in HOOKS and rig not in FOLDS:
            assert all(a[0][2]<b[0][2] for a,b in zip(points,points[1:])), name
        if rig in profiles:
            for a,b in zip(points,profiles[rig]):
                if a[1:] != b[1:] or dist(a[0],b[0]) > 1:
                    raise ValueError((name,rig,a,b))
        else:
            profiles[rig] = points
        names[rig].append(name)
    count = sum(map(len,names.values()))
    assert count == 123 and len(profiles)==105
    out = ['/* Generated by tools/gen_w07_blade_profiles.py. Model cm, local palette indices. */',
           '#pragma once',
           'typedef struct WeaponBladePoint { float pos[3]; uint8_t bone[4], weight[4]; } WeaponBladePoint;',
           'typedef struct WeaponBladeProfile { uint16_t first; uint8_t count; } WeaponBladeProfile;',
           'static const WeaponBladePoint weapon_blade_points[] = {']
    index = ['static const WeaponBladeProfile weapon_blade_profiles[ARRAY_LEN(weapon_rigs)] = {']
    first = 0
    for rig,points in sorted(profiles.items()):
        out.append(f'    /* {rig}: {", ".join(names[rig])} */')
        index.append('    [%d] = {%d,%d},' % (rig,first,len(points)))
        for p,b,w in points:
            out.append('    {{%s},{%s},{%s}},' % (','.join(f'{x:.5f}f' for x in p),
                       ','.join(map(str,b)),','.join(map(str,w))))
        first += len(points)
    assert first <= 65535
    print(f'w07: {count} blades, {len(profiles)} rigs, {first} points')
    for p,b,w in profiles[958]:
        print('958',p,b,w)
    return '\n'.join(out+['};']+index+['};',''])


if __name__ == '__main__':
    (BACKEND/'weapon_blade_profiles.h').write_text(generate(),encoding='ascii')

