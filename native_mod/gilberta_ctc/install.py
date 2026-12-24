"""Install the validated mixed set (top-level or --wardrobe single-folder pack), keep SHA-256 hashes and a portable archive."""
import argparse
from pathlib import Path
from hashlib import sha256
from zipfile import ZipFile,ZIP_DEFLATED
from arcdata import phys,root
from mod_bounds import check_layout
from datetime import datetime

parser=argparse.ArgumentParser(description='Install Gilberta Native CTC ARCs')
parser.add_argument('--wardrobe',action='store_true',help='Deploy all 5 ARCs merged under Hunter Wardrobe skin/mods/Gilberta/romfs/nativeNX/arc/player/com/f/198/')
parser.add_argument('--name',default='洁尔佩塔',help='Display name written to name.txt when --wardrobe is used')
args=parser.parse_args()

base=Path(r'D:\Games\V0.20.0\mods')
if args.wardrobe:
    pack=Path('MHGU_Wardrobe_Forge/romfs/nativeNX/skin/mods/Gilberta')
    prefix=pack/'romfs/nativeNX/arc/player/com/f'
    archive=root/'Gilberta_Wardrobe_Pack.zip'
else:
    pack=Path('Gilberta_Native_CTC')
    prefix=pack/'romfs/nativeNX/arc/player/com/f'
    archive=root/'Gilberta_Native_CTC.zip'

slots={'helm':'198','body':'390','arm':'390','wst':'390','leg':'223'}
data={}
for part,num in slots.items():
    relative=Path(num)/(part+'.arc')
    raw=(root/'mixed'/relative).read_bytes()
    resources=phys.arc_entries(raw)
    name=f'player\\mod\\f\\pl{num}\\f_{part}{num}'
    model=phys.find_entry(resources,b'MOD\0')
    assert model['name']==name
    check_layout(model['body'])
    assert all(r['name'] in (name,name+'_BM',r'player\mod\common\f_skin_BM') for r in resources)
    dst_rel=(Path('198')/(part+'.arc')) if args.wardrobe else relative
    data[prefix/dst_rel]=raw
with ZipFile(archive,'w',compression=ZIP_DEFLATED) as z:
    for relative,raw in data.items():z.writestr(relative.as_posix(),raw)
backup=root/('backup_'+datetime.now().strftime('%Y%m%d_%H%M%S'))
with ZipFile(archive) as z:
    for relative,raw in data.items():
        assert z.read(relative.as_posix())==raw
        path=base/relative
        path.parent.mkdir(exist_ok=True,parents=True)
        if path.exists() and path.read_bytes()!=raw:
            old=backup/relative
            old.parent.mkdir(exist_ok=True,parents=True)
            old.write_bytes(path.read_bytes())
        path.write_bytes(raw)
        assert path.read_bytes()==raw
        print(path,len(raw),sha256(raw).hexdigest())
if args.wardrobe:
    name_file=base/pack/'name.txt'
    name_file.write_text(args.name,encoding='utf-8')
    print(name_file,args.name)
