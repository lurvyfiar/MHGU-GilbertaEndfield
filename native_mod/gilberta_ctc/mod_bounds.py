"""Rebuild the MOD v212 per-mesh weight bounds lost during MT 1.4.31 export."""
import struct
import sys
import zlib
from pathlib import Path
from zipfile import ZipFile

import numpy as np

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT / 'mt'))
from MT_Framework_Tools import MTframework_MHGU_phys as phys

MESH_SIZE = 48
BOUND_SIZE = 144


def check_layout(mod):
    if mod[:6] != b'MOD\0\xd4\0':
        raise ValueError('Expected Switch MOD v212')
    bones, meshes, materials = struct.unpack_from('<3H', mod, 6)
    groups, joint, group, material, mesh, vertex, index, end = struct.unpack_from('<8I', mod, 32)
    bounds, = struct.unpack_from('<I', mod, 128)
    refs = sum(mod[mesh + i*MESH_SIZE + 37] for i in range(meshes))
    # 0xd49438, 0xd49504 consume these two arrays sequentially, then
    # 0xd49588 subtracts the cursor from the unsigned vertex offset.
    cursor = mesh + MESH_SIZE*meshes + BOUND_SIZE*bounds
    if cursor != vertex or bounds != refs:
        raise ValueError(f'MOD vertex offset={vertex:#x}, reader={cursor:#x}, '
                         f'skip={(vertex-cursor)&0xffffffff:#x}, bounds={bounds}, refs={refs}')
    index_count, _, vb_size = struct.unpack_from('<3I', mod, 16)
    if (joint != 132 or group != joint + bones*152 + 256 or
            material != group + groups*32 or mesh != material + materials*128 or
            index != vertex + vb_size or end != index + index_count*2 or end+4 != len(mod)):
        raise ValueError('Invalid Gilberta MOD section layout')
    return bounds


def bone_bound(slot, points):
    # All coordinates are local to the bone. An axis-aligned oriented box
    # uses identity rotation, as seen in the native body template.
    low, high = points.min(axis=0), points.max(axis=0)
    center = (low + high)*0.5
    radius = np.linalg.norm(points - center, axis=1).max()
    if not np.isfinite(radius):
        raise ValueError('Invalid bind matrix or vertex coordinates')
    return struct.pack('<I12x32f', slot, *center, radius, *low, 0, *high, 0,
                       1,0,0,0, 0,1,0,0, 0,0,1,0, *center,1, *((high-low)*0.5),0)


def rebuild(mod):
    if mod[:6] != b'MOD\0\xd4\0':
        raise ValueError('Expected Switch MOD v212')
    bones, meshes = struct.unpack_from('<HH', mod, 6)
    joint, = struct.unpack_from('<I', mod, 36)
    mesh, vertex, index, end = struct.unpack_from('<4I', mod, 48)
    # 24-byte joint info, 64-byte local matrices, 64-byte inverse binds.
    bind = np.frombuffer(mod, '<f4', 16*bones, joint + 88*bones).reshape(-1,4,4)
    prefix = bytearray(mod[:mesh + MESH_SIZE*meshes])
    records = bytearray()
    for i in range(meshes):
        h = mesh + MESH_SIZE*i
        count, = struct.unpack_from('<H', mod, h+2)
        start, base, fvf = struct.unpack_from('<3I', mod, h+12)
        offset = vertex + base + start*28
        if fvf != 0x14D40022 or mod[h+10] != 28 or offset + count*28 > index:
            raise ValueError(f'Unexpected vertex format or range on mesh {i}')
        xyz = np.ndarray((count,3), '<i2', mod, offset, (28,2)) / 32767.0
        # This exporter repeats the last active slot for zero-weight padding.
        slots = np.ndarray((count,4), 'u1', mod, offset+16, (28,1))
        used = np.unique(slots)
        if not 0 < len(used) <= 255 or used[-1] >= bones:
            raise ValueError(f'Invalid bone references on mesh {i}')
        prefix[h+37] = len(used)
        for slot in used:
            mat = bind[slot]
            points = xyz[np.any(slots == slot, axis=1)] @ mat[:3,:3] + mat[3,:3]
            records.extend(bone_bound(slot, points))

    delta = len(prefix) + len(records) - vertex
    struct.pack_into('<I', prefix, 128, len(records)//BOUND_SIZE)
    struct.pack_into('<3I', prefix, 52, vertex+delta, index+delta, end+delta)
    result = bytes(prefix + records) + mod[vertex:]
    check_layout(result)
    return result


def fix_arc(raw):
    entries = phys.arc_entries(raw)
    model = phys.find_entry(entries, b'MOD\0')
    mod = rebuild(model['body'])
    if mod == model['body']:
        return raw
    model.update(body=mod, raw=zlib.compress(mod, 9),
                 flag=(model['flag'] & 0xe0000000) | len(mod))
    return phys.arc_build(entries)


def process(mode, paths):
    for path in paths:
        raw = path.read_bytes()
        result = raw if mode == 'check' else fix_arc(raw)
        model = phys.find_entry(phys.arc_entries(result), b'MOD\0')
        mod = model['body']
        bounds = check_layout(mod)
        if model['flag'] & 0x1fffffff != len(mod):
            raise ValueError(f'ARC size mismatch in {path}')
        print(path, 'bounds', bounds, 'vertex', hex(struct.unpack_from('<I', mod, 52)[0]), 'skip=0')
        if result != raw:
            path.write_bytes(result)
    if mode == 'work':
        # Workshop adjusts MOD material names and MRL inside the ZIP only.
        # Preserve those changes when rebuilding the input for fit.py.
        archive = ROOT / 'Gilberta198.zip'
        tmp = archive.with_suffix('.zip.tmp')
        with ZipFile(archive) as src, ZipFile(tmp, 'w') as dst:
            for info in src.infolist():
                data = src.read(info)
                dst.writestr(info, fix_arc(data) if info.filename.endswith('.arc') else data)
        tmp.replace(archive)


if __name__ == '__main__':
    if len(sys.argv) < 3 or sys.argv[1] not in ('work', 'mixed', 'check'):
        raise SystemExit('Usage: mod_bounds.py work|mixed|check FILE.arc ...')
    process(sys.argv[1], list(map(Path, sys.argv[2:])))
