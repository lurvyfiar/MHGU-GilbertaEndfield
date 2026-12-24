"""Reopen the built MT project, apply the fitted CCL and export native mixed-set slots."""
import sys,bpy,addon_utils
from pathlib import Path
import numpy as np
root=Path(__file__).resolve().parent
out=root/'mixed'
sys.path.insert(0,str(root/'mt'))
assert addon_utils.enable('MT_Framework_Tools')
from MT_Framework_Tools import MTframework_MHGU_ccl as ccl,MTframework_MHGU_phys as phys
bpy.ops.wm.open_mainfile(filepath=str(root/'work/character.blend'))
bpy.context.preferences.filepaths.save_version=0
scene=bpy.context.scene
ops=bpy.ops.mt_framework
arm=bpy.data.objects['MT_Armature']
entries=phys.arc_entries((out/'198/helm.arc').read_bytes())
arc,_=phys.recalled_arc(bpy.context)
print('template',arc)
phys.remember_arc(bpy.context,arc,phys.find_entry(entries,b'CTC\x00')['body'])
scene.MT_CclCapsules=ccl.capsules_to_json(ccl.parse_ccl(ccl.find_ccl(entries)['body']))
assert ops.ccl_capsule_load()=={'FINISHED'}
assert ops.ccl_preview()=={'FINISHED'}
uvs={}
for obj in bpy.context.view_layer.objects:
    if obj.type!='MESH' or not obj.get('MT_AtlasUv'):continue
    mesh=obj.data
    print(obj.name,mesh.name,mesh.uv_layers.keys(),mesh.materials.keys())
    arrays=[]
    for layer in (mesh.uv_layers['UVMap'],mesh.uv_layers[obj['MT_AtlasUv']]):
        xy=np.empty(2*len(mesh.loops),dtype='f')
        layer.data.foreach_get('uv',xy)
        arrays.append(xy.reshape(-1,3,2).mean(1))
    uvs[mesh.name]=np.column_stack(arrays)
np.savez(str(out/'uv.npz'),**uvs)
bpy.ops.wm.save_as_mainfile(filepath=str(out/'character.blend'))
bpy.ops.object.select_all(action='DESELECT')
bpy.context.view_layer.objects.active=arm
for obj in bpy.context.view_layer.objects:
    if obj.type=='MESH':obj.hide_set(True)
scene.MT_CclEnable=False
scene.MT_CclCapsules=''
for part in ('body','arm','wst','leg'):
    num='223' if part=='leg' else '390'
    dest=out/num
    dest.mkdir(exist_ok=True)
    assert ops.part_transplant(target_gender='f',target_part=part,target_set=num,keep_ctc=False,with_atlas=False,out_dir=str(dest))=={'FINISHED'}
    path=dest/(part+'.arc')
    model=phys.find_entry(phys.arc_entries(path.read_bytes()),b'MOD\0')
    assert model['name']==f'player\\mod\\f\\pl{num}\\f_{part}{num}',model['name']
    print('SLOT',model['name'],path.stat().st_size)
