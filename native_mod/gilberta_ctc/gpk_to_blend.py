"""Blender 3.0.1. Run textures.py first with desktop Python + Pillow."""
import sys,json
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parent))
from gpk import *
import bpy
from mathutils import Vector
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.context.preferences.filepaths.save_version=0
collection=bpy.context.scene.collection.objects
rotation=np.array([[1,0,0],[0,0,-1],[0,1,0]],float)
floor=min(v['f0'][tri.ravel(),1].min() for _,_,_,tri in visible())
def xyz(pos):
    return ((pos-[0,floor,0])@rotation.T)*.01
centers=xyz(world[:,:3,3])
axes=rotation@world[:,:3,:3]
aliases=dict(root='全ての親',COG='センター',Hip='下半身',Spine_0='上半身',Spine_1='上半身1',Spine_2='上半身2',Neck_0='首',Neck_1='首1',Head='頭')
for side in 'LR':
    for old,new in zip('Shoulder UpperArm Forearm Hand Thigh Shin Foot Toe'.split(),'肩 腕 ひじ 手首 足 ひざ 足首 つま先'.split()):
        aliases[side+'_'+old]=new+'.'+side
    for old,new in zip('Thumb IndexF MiddleF RingF PinkyF'.split(),'親指 人指 中指 薬指 小指'.split()):
        for k in range(1,4):
            aliases[side+'_'+old+str(k)]=new+str(k-(old=='Thumb'))+'.'+side
labels=[aliases.get(x,x) for x in names]
skin=set(map(int,remap))
physical={x[0] for x in chains}
keep=skin|physical
for j in sorted(keep,reverse=True):
    while bones[j][1]>=0:
        j=bones[j][1]
        keep.add(j)
# Non-chain accessories and twist weights keep original groups in source.
# For GU only, fold them to their first animated ancestor.
folds={}
for j in sorted(skin-physical):
    if names[j] in aliases:continue
    parent=bones[j][1]
    while parent not in physical and names[parent] not in aliases:parent=bones[parent][1]
    folds[labels[j]]=labels[parent]
regions={'hair_base_*':'hair','clothes_piaodai_*':'cloth','pd_base_*':'ribbon','iron_base_*':'ribbon',
         'ear_base_*':'ribbon','tail_base_*':'tail','xiuzi_base_*':'sleeve','xiong_*':'breast','*_Bone_Chain_*':'ribbon'}
for path,content in [('folds.json',{'rigid':folds}),('regions.json',regions)]:
    (root/path).write_text(json.dumps(content,ensure_ascii=False,indent=2),encoding='utf8')
rig=bpy.data.armatures.new('Gilberta')
arm=bpy.data.objects.new('Gilberta',rig)
collection.link(arm)
arm.select_set(True)
bpy.context.view_layer.objects.active=arm
bpy.ops.object.mode_set(mode='EDIT')
chain_next={chains[parent][0]:j for j,parent,*_ in chains if parent>=0}
edit={}
for j in sorted(keep):
    b=edit[j]=rig.edit_bones.new(labels[j])
    assert b.name==labels[j]
    b.head=centers[j]
    parent=bones[j][1]
    if parent>=0:b.parent=edit[parent]
    b.use_deform=j in skin
    b['gpk_name']=names[j]
    b['gpk_index']=j
    b['gpk_inverse_bind']=bones[j][-16:]
    # Point Blender Y down each segment, preserve rest roll with source Z.
    children=[k for k in sorted(keep) if bones[k][1]==j and np.linalg.norm(centers[k]-centers[j])>1.e-4]
    if j in chain_next:end=centers[chain_next[j]]
    elif names[j].endswith('_Hand'):end=centers[names.index(names[j][:2]+'MiddleF1')]
    elif j in (2,3):end=centers[4]
    elif j==9:end=centers[j]+[0,0,.17]
    elif children:end=centers[children[0]]
    elif names[j].endswith('3') and names[j] in aliases:end=centers[j]+.80*(centers[j]-centers[parent])
    else:end=centers[j]+.02*axes[j,:,1]
    b.tail=end
    b.align_roll(Vector(axes[j,:,2]))
bpy.ops.object.mode_set(mode='OBJECT')
assert len(rig.bones)==len(keep)
print('ARMATURE',len(keep),'skin',len(skin),'chain nodes',len(physical),'chains',len(physical)-len(chain_next),'floor',floor)
deltas=np.frombuffer(gpk,'u4,3f',h[12],h[23])
counts=[0,0]
for label,s,m,tri in visible():
    ids,local=np.unique(tri.flatten(),return_inverse=True)
    pts=v[ids]
    verts=xyz(pts['f0'])
    mesh=bpy.data.meshes.new(label)
    mesh.from_pydata(verts.tolist(),[],local.reshape(-1,3).tolist())
    mesh.update()
    assert len(mesh.polygons)==len(tri)
    counts[int(s[5])]+=len(tri)
    obj=bpy.data.objects.new(label,mesh)
    collection.link(obj)
    obj.parent=arm
    obj.modifiers.new('Skin','ARMATURE').object=arm
    uv=pts['f3'].copy()
    uv[:,1]=1-uv[:,1]
    mesh.uv_layers.new(name='UVMap').data.foreach_set('uv',uv[local].ravel())
    mesh.polygons.foreach_set('use_smooth',np.ones(len(tri),dtype=bool))
    mesh.use_auto_smooth=True
    mesh.normals_split_custom_set_from_vertices((pts['f1']@rotation.T).tolist())
    material=bpy.data.materials.new(label)
    material.use_nodes=True
    material.use_backface_culling=bool(s[6])
    tree=material.node_tree
    shader=tree.nodes.get('Principled BSDF')
    node=tree.nodes.new('ShaderNodeTexImage')
    node.location=(-420,250)
    image=node.image=bpy.data.images.load(str(root/'textures'/(label+'.png')))
    image.pack()
    assert image.size[0] and image.packed_file
    tree.links.new(node.outputs['Color'],shader.inputs['Base Color'])
    if s[5]:
        material.blend_method='BLEND'
        tree.links.new(node.outputs['Alpha'],shader.inputs['Alpha'])
    mesh.materials.append(material)
    groups={}
    weights=pts['f6'].astype(float)
    total=weights.sum(1)
    assert total.min()>0
    for k,(joints,amounts) in enumerate(zip(pts['f5'].tolist(),(weights/total[:,None]).tolist())):
        for joint,value in zip(joints,amounts):
            if value<=0:continue
            j=int(remap[joint])
            if j not in groups:groups[j]=obj.vertex_groups.new(name=labels[j])
            groups[j].add([k],value,'ADD')
    assert max(abs(sum(g.weight for g in pt.groups)-1) for pt in mesh.vertices)<1e-6
    lookup={int(a):k for k,a in enumerate(ids)}
    for key,start,count in table(11,'48sII'):
        block=deltas[start:start+count]
        if not np.any((block['f0']>=ids[0])&(block['f0']<=ids[-1])):continue
        if not mesh.shape_keys:obj.shape_key_add(name='Basis')
        shape=obj.shape_key_add(name=name(key),from_mix=False)
        for index,delta in block:
            if index in lookup:
                k=lookup[index]
                shape.data[k].co=verts[k]+rotation@delta*.01
    print(label,len(mesh.vertices),len(mesh.polygons),len(groups),image.size[:],len(mesh.shape_keys.key_blocks) if mesh.shape_keys else 0)
print('TRIANGLES opaque + alpha',counts)
bpy.ops.wm.save_as_mainfile(filepath=str(root/'gilberta.blend'))
