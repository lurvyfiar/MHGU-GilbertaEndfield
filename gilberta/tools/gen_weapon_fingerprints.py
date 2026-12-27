"""Compile local v212 weapon strip fingerprints for optional socket snapping."""
from collections import Counter
from pathlib import Path
import struct
from gen_armor_fingerprints import ROOT, extract, read_mod, floats

folder = ROOT.parents[1] / 'V0.20.0/runtime/data/romfs/nativeNX/arc/weapon'
mods_root = ROOT.parents[1] / 'V0.20.0/mods'
mod_weapon_arcs = sorted(
    p for p in mods_root.rglob('*.arc')
    if (
        ('w07' in p.name.lower() or '\\w07\\' in str(p).lower())
        and '\\snd\\' not in str(p).lower()
        and '\\shell\\' not in str(p).lower()
        and '\\quest\\' not in str(p).lower()
    ) or (
        '\\arc\\frontier\\' in str(p).lower()
        and ('ls_' in p.name.lower() or p.name.lower() == 'relics.arc')
    )
)
# Keep vanilla weapon archives first so existing rig indices match weapon_blade_profiles.h.
all_arcs = sorted(folder.glob('w*/*.arc')) + mod_weapon_arcs
rigs, rows, skipped = {}, set(), Counter()
for path in all_arcs:
    # Some saya contain both a spare root 0 and the mounted joint 4.
    # Match the MOD member name, not its ordinal in the archive.
    low_path = str(path).lower()
    is_w07 = (
        path.parent.name == 'w07'
        or 'w07' in path.name.lower()
        or '\\w07\\' in low_path
        or 'ls_' in path.name.lower()
    )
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
            mname = members[index].lower()
            sheath = is_w07 and (mname.startswith(b'saya') or b'_saya' in mname)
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
                if count < 18 or count > 32768 or stride >= 64:
                    skipped["short strip" if count < 18 else "unsupported count or stride"] += 1
                    continue
                is_blade_mod = (
                    path.parent.name in ('w00', 'w07')
                    or 'w07' in path.name.lower()
                    or '\\w07\\' in low_path
                    or 'ls_' in path.name.lower()
                    or path.name.lower() == 'relics.arc'
                )
                blade = is_blade_mod and not sheath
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

