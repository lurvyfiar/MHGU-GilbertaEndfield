"""Compile local v212 weapon strip fingerprints for optional socket snapping."""
from collections import Counter
from pathlib import Path
import struct
from gen_armor_fingerprints import ROOT, extract, read_mod, floats

folder = ROOT.parents[1] / 'V0.20.0/runtime/data/romfs/nativeNX/arc/weapon'
rigs, rows, skipped = {}, set(), Counter()
for path in sorted(folder.glob('w*/*.arc')):
    # Some saya contain both a spare root 0 and the mounted joint 4.
    # Match the MOD member name, not its ordinal in the archive.
    if path.parent.name == 'w07':
        arc = path.read_bytes()
        members = [arc[12+80*i:76+80*i].split(b'\0')[0].split(b'\\')[-1]
                   for i in range(struct.unpack_from('<H', arc, 6)[0])
                   if struct.unpack_from('<I', arc, 76+80*i)[0] == 0x58A15856]
    for index, data in enumerate(read_mod(path)):
        try:
            n, = struct.unpack_from('<H',data,6)
            joints, = struct.unpack_from('<I',data,36)
            # A separate w07 saya has global joint 4 and no joint 0.
            # Palette offsets are local indices, not global joint IDs.
            if not 1 <= n <= 255:
                raise ValueError('unsupported palette size')
            sheath = path.parent.name == 'w07' and members[index].startswith(b'saya')
            roots = [j for j in range(n) if data[joints+24*j+1] == 255]
            if sheath and len(roots) > 1:
                roots = [j for j in roots if data[joints+24*j] == 4]
            # Duplicate joint 0 roots use the MOD's own global->local map.
            # extract() also verifies that their inverse binds agree.
            if len(roots) > 1 and all(data[joints+24*j] == 0 for j in roots):
                groups, = struct.unpack_from('<I',data,40)
                roots = [j for j in roots if j == data[groups-256]]
            if len(roots) != 1:
                raise ValueError('ambiguous root')
            root = roots[0]
            # Part 5 enables the same restart-strip coalescing as face/hair.
            for (_,table,bb,scale),row in extract(data,5,weapon=True):
                count,vc,stride,base,first,fmt,digest,pos_hash = row
                if count < 18 or count > 4096 or stride >= 64:
                    skipped["short strip" if count < 18 else "unsupported count or stride"] += 1
                    continue
                blade = path.parent.name in ('w00','w07') and not sheath
                rig = rigs.setdefault((bb,scale,n,root,int(sheath),int(blade)),len(rigs))
                rows.add((count,stride,base,digest,rig))
        except ValueError as error:
            skipped[str(error).split(' mesh')[0]] += 1
out = ['/* Generated from local weapon MODs by tools/gen_weapon_fingerprints.py. */',
       'static const WeaponRig weapon_rigs[] = {']
for bb,scale,n,root,sheath,blade in rigs:
    out.append('    {{%s},%s,%d,%d,%d,%d},'%(floats(bb),floats([scale]),n,root,sheath,blade))
out += ['};','static const WeaponStrip weapon_strips[] = {']
for row in sorted(rows):
    out.append('    {%d,%d,%d,0x%08xu,%d},'%row)
out += ['};']
print(len(rigs),len(rows),skipped)
(ROOT/'backend/weapon_fingerprints.h').write_text('\n'.join(out)+'\n',encoding='ascii')

