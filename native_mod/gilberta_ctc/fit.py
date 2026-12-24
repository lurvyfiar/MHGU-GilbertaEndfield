"""Carry over the authored collision radii, leaving all v58 force/angle calculations intact."""
from gpk import chains,names,world
from arcdata import *
from MT_Framework_Tools import MTframework_MHGU_physparams as params
import json, hashlib,zlib
mapping=json.loads((root/'work/physics_map.json').read_text('utf8'))
assert mapping['ctc_sha256']==hashlib.sha256(ctc).hexdigest()
radii={names[j]:radius for j,parent,radius,*_ in chains}
scale=np.linalg.norm(geo.centers[6]-geo.centers[7])/np.linalg.norm(world[50,:3,3]-world[51,:3,3])
adjusted=bytearray(ctc)
n_groups,n_nodes=struct.unpack_from('<II',ctc,16)
cursor=0
for group in range(n_groups):
    n,flags=struct.unpack_from('<II',ctc,60+80*group)
    assert flags&4
    prev=None
    for k in range(n):
        offset=60+80*n_groups+96*cursor
        bid=struct.unpack_from('<H',ctc,offset)[0]
        key,=mapping['names'][str(bid)]
        if key not in radii:
            assert k==1 and n==2 and key.startswith('b_')
            key=prev+'_End'
        radius=radii[key]*scale
        struct.pack_into('<f',adjusted,offset+8,radius)
        cursor+=1
        prev=key
assert cursor==n_nodes and n_groups==39
new=bytes(adjusted)
assert new[:60+80*n_groups]==ctc[:60+80*n_groups]
assert all(g['gravity']==(0.,0.,0.) for g in params.read_params(new)[1])
caps,changed,skipped=ccl.fit_body_capsules(mod,new,margin=.90)
print('scale',scale,'CCL fitted',len(caps),'changed',changed,'skipped',skipped)
for x,limit in zip(caps,ccl.capsule_clearances(mod,new,caps)):
    print(x['a'],x['b'],'radius',round(x['radius'],3),'spare',round(limit-x['radius'],4))

assert len(caps)==11 and not skipped
body=ccl.build_ccl(caps)
checked=ccl.parse_ccl(body)
assert min(limit-x["radius"] for x,limit in zip(checked,ccl.capsule_clearances(mod,new,checked)))>.149
item=phys.find_entry(entries,b'CTC\x00')
item.update(body=new,raw=zlib.compress(new,9))
ccl.apply_to_entries(entries,item['name'],body)
mapping['ctc_sha256']=hashlib.sha256(new).hexdigest()
(root/'mixed/198').mkdir(exist_ok=True,parents=True)
(root/'mixed/198/helm.arc').write_bytes(phys.arc_build(entries))
(root/'mixed/physics_map.json').write_text(json.dumps(mapping,ensure_ascii=False,indent=2),encoding='utf8')
