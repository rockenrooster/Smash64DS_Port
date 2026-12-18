#!/usr/bin/env python3
"""Super Smash Bros. for Nintendo 3DS models (a .mbn mesh beside its .bch)
written as the COLLADA files and PNG textures the P6 tools read
(docs/RELEASE/RELEASE_STATUS.md, Palutena step P1).

The tools were written against a kit of DAE and PNG files exported from the
game's own files by a C# exporter. This writes the same data from the user's
dump: textures texel for texel (ctr_texture.py), and every number the DAE
reader parses (scripts/p6/dae_reader.py) as the exporter printed it, a
float32 value to 7 significant digits with ties away from zero, so the
reader gets the same floats.

.bch (H3D, version 0x21): sections listed in its header; pointers counted
from the section start. Content table at the main header (models,
materials, ..., textures: pointer table, count, name tree each). Name trees
are 12-byte nodes (bit, left, right, name), node i naming item i - 1.
Textures: GPU commands set PICA registers 0x82 (width << 16 | height), 0x85
(address in the data section), 0x8E (format). The model: materials (0x2C
bytes: three texture names at 0x1C, the name at 0x28), meshes (0x38 bytes:
material, object index, submesh count at 0x14), bones (100 bytes: flags,
parent, scale, Euler rotation (radians), translation, inverse bind 3x4,
name), object and material name trees.

.mbn: u16 format 6, u16 0xFFFF, u32 flags, u32 mode, u32 mesh count; vertex
attributes (type, format, scale): 0 position s16, 1 normal s8, 3 uv s16,
5 bone indices u8, 6 weights u8 x 0.01; the vertex buffer's size; per mesh
its submeshes (bone palette, index count). Data: the vertex buffer at the
header's end aligned to 0x20 (18-byte vertices), then each submesh's u16
indices, each aligned to 0x20.
"""
from __future__ import annotations

import math
import struct
from dataclasses import dataclass, field
from decimal import ROUND_HALF_UP, Decimal
from pathlib import Path
from xml.sax.saxutils import escape

import numpy as np

import ctr_texture

F32 = np.float32


def g7(x) -> str:
    """A float32 as the exporter printed it: .NET's "G7" (7 significant
    digits, ties away from zero, no trailing zeros; scientific notation,
    "4.971923E-05", when the exponent is below -4 or above 6). Importers
    parse these digits, not the float, so the text must be the same."""
    v = float(F32(x))
    if v == 0.0 or not math.isfinite(v):
        return "0"
    exact = Decimal(v)
    digits = exact.adjusted()
    q = Decimal(1).scaleb(digits - 6)
    r = exact.quantize(q, rounding=ROUND_HALF_UP)
    if r.adjusted() != digits:  # 9.9999995 -> 10.00000: one digit fewer after the point
        digits = r.adjusted()
        r = exact.quantize(Decimal(1).scaleb(digits - 6), rounding=ROUND_HALF_UP)
    if -5 < digits < 7:
        s = format(r.normalize(), "f")
        return "-0" if s == "-0" else s
    mant = (r.scaleb(-digits)).normalize()
    m = format(mant, "f")
    return f"{m}E{'-' if digits < 0 else '+'}{abs(digits):02d}"


@dataclass
class Bone:
    name: str
    parent: int
    scale: tuple
    rotation: tuple          # radians, x y z
    translation: tuple
    inverse_bind: tuple      # 3x4, row-major


@dataclass
class Texture:
    name: str
    width: int
    height: int
    fmt: int
    data: bytes

    def rgba(self) -> np.ndarray:
        return ctr_texture.decode(self.data, self.width, self.height, self.fmt)


@dataclass
class Bch:
    textures: list = field(default_factory=list)
    materials: list = field(default_factory=list)     # (name, tex0, tex1, tex2)
    model_name: str = ""
    objects: list = field(default_factory=list)       # object node names
    meshes: list = field(default_factory=list)        # (material index, object index, submeshes)
    bones: list = field(default_factory=list)


def read_bch(data: bytes) -> Bch:
    (mh, st, gpu, dsec, *_rest) = struct.unpack_from("<14I", data, 8)
    u32 = lambda o: struct.unpack_from("<I", data, mh + o)[0]

    def cstr(o: int) -> str:
        return data[st + o:data.index(b"\0", st + o)].decode("ascii")

    def tree(ptr: int, count: int) -> list[str]:
        return [cstr(u32(ptr + 12 * i + 8)) for i in range(1, count + 1)]

    out = Bch()
    tpt, tcount, _tnt = struct.unpack_from("<3I", data, mh + 3 * 12)
    for i in range(tcount):
        entry = u32(tpt + 4 * i)
        cmd_off, cmd_n = u32(entry), u32(entry + 4)
        name = cstr(u32(entry + 28))
        cmds = struct.unpack_from(f"<{cmd_n}I", data, gpu + cmd_off)
        regs: dict[int, int] = {}
        k = 0
        while k + 1 < len(cmds):
            param, header = cmds[k], cmds[k + 1]
            reg, extra = header & 0xFFFF, (header >> 20) & 0x7FF
            regs[reg] = param
            for j, v in enumerate(cmds[k + 2:k + 2 + extra]):
                regs[reg + (j + 1 if header >> 31 else 0)] = v
            k += 2 + extra + (extra & 1)
        w, h, fmt, addr = regs[0x82] >> 16, regs[0x82] & 0xFFFF, regs[0x8E], regs[0x85]
        bits = {12: 4, 13: 8, 0: 32, 1: 24, 2: 16, 3: 16, 4: 16, 5: 16, 7: 8, 8: 8, 9: 8, 10: 4, 11: 4}[fmt]
        out.textures.append(Texture(name, w, h, fmt, data[dsec + addr:dsec + addr + w * h * bits // 8]))
    mpt, mcount, _ = struct.unpack_from("<3I", data, mh)
    if mcount:
        model = u32(mpt)
        mat_table, mat_count = u32(model + 0x34), u32(model + 0x38)
        for k in range(mat_count):
            e = mat_table + k * 0x2C
            out.materials.append((cstr(u32(e + 0x28)), cstr(u32(e + 0x1C)), cstr(u32(e + 0x20)),
                                  cstr(u32(e + 0x24))))
        out.objects = tree(u32(model + 0x8C), u32(model + 0x88))
        mesh_table, mesh_count = u32(model + 0x40), u32(model + 0x44)
        for i in range(mesh_count):
            e = mesh_table + i * 0x38
            out.meshes.append((u32(e) & 0xFFFF, u32(e + 4) & 0xFFFF, u32(e + 0x14)))
        bone_table, bone_count = u32(model + 0x70), u32(model + 0x74)
        for i in range(bone_count):
            r = bone_table + i * 100
            w = struct.unpack_from("<25I", data, mh + r)
            f = struct.unpack_from("<25f", data, mh + r)
            parent = w[1] & 0xFFFF
            out.bones.append(Bone(cstr(w[23]), -1 if parent == 0xFFFF else parent,
                                  f[2:5], f[5:8], f[8:11], f[11:23]))
    return out


@dataclass
class Pool:
    attrs: list
    positions: np.ndarray      # float32 [n][3]
    normals: np.ndarray
    uvs: np.ndarray
    bone_index: np.ndarray     # u8 [n][2]
    bone_weight: np.ndarray    # u8 [n][2]


@dataclass
class Mbn:
    pools: list                # mode 1: one pool for every mesh; mode 0: one a mesh
    meshes: list               # per mesh: (pool index, [(palette, triangles), ...])

    # The first pool's arrays, for a model with one (mode 1).
    @property
    def positions(self):
        return self.pools[0].positions


LAYOUT = [(0, 3), (1, 2), (3, 3), (5, 1), (6, 1)]


def _attrs(data: bytes, p: int) -> tuple[list, int]:
    nattr = struct.unpack_from("<I", data, p)[0]
    attrs = [struct.unpack_from("<IIf", data, p + 4 + 12 * i) for i in range(nattr)]
    if [(a[0], a[1]) for a in attrs] != LAYOUT:
        raise ValueError(f"mbn: vertex layout {attrs} is not the one this reads")
    return attrs, p + 4 + 12 * nattr


def _submeshes(data: bytes, p: int) -> tuple[list, int]:
    nsub = struct.unpack_from("<I", data, p)[0]
    p += 4
    subs = []
    for _ in range(nsub):
        nb = struct.unpack_from("<I", data, p)[0]
        palette = struct.unpack_from(f"<{nb}I", data, p + 4)
        p += 4 + 4 * nb
        subs.append((palette, struct.unpack_from("<I", data, p)[0]))
        p += 4
    return subs, p


def _pool(data: bytes, at: int, attrs: list, size: int) -> Pool:
    n = size // 18
    raw = np.frombuffer(data, dtype=np.uint8, count=n * 18, offset=at).reshape(n, 18)
    return Pool(attrs,
                raw[:, 0:6].copy().view("<i2").astype(F32) * F32(attrs[0][2]),
                raw[:, 6:9].copy().view("i1").astype(F32) * F32(attrs[1][2]),
                raw[:, 10:14].copy().view("<i2").astype(F32) * F32(attrs[2][2]),
                raw[:, 14:16].copy(), raw[:, 16:18].copy())


def _indices(data: bytes, at: int, subs: list) -> tuple[list, int]:
    mesh = []
    for palette, nidx in subs:
        at = (at + 0x1F) & ~0x1F
        idx = struct.unpack_from(f"<{nidx}H", data, at)
        at += 2 * nidx
        mesh.append((palette, [tuple(idx[i:i + 3]) for i in range(0, nidx, 3)]))
    return mesh, at


def read_mbn(data: bytes) -> Mbn:
    """Mode 1: attributes and one vertex buffer for every mesh, then the
    meshes' submesh lists. Mode 0: per mesh, its submesh list, attributes
    and vertex buffer size. Data: each vertex buffer (0x20-aligned) followed
    by its meshes' index buffers (each 0x20-aligned)."""
    fmt, _ffff, _flags, mode, nmesh = struct.unpack_from("<HHIII", data, 0)
    if fmt != 6 or mode not in (0, 1):
        raise ValueError(f"mbn: format {fmt} mode {mode} is not one this reads")
    p = 16
    if mode == 1:
        attrs, p = _attrs(data, p)
        vbsize = struct.unpack_from("<I", data, p)[0]
        p += 4
        layout = []
        for _ in range(nmesh):
            subs, p = _submeshes(data, p)
            layout.append(subs)
        at = (p + 0x1F) & ~0x1F
        pools = [_pool(data, at, attrs, vbsize)]
        at += vbsize
        meshes = []
        for subs in layout:
            mesh, at = _indices(data, at, subs)
            meshes.append((0, mesh))
        return Mbn(pools, meshes)
    layout = []
    for _ in range(nmesh):
        subs, p = _submeshes(data, p)
        attrs, p = _attrs(data, p)
        vbsize = struct.unpack_from("<I", data, p)[0]
        p += 4
        layout.append((subs, attrs, vbsize))
    at = (p + 0x1F) & ~0x1F
    pools, meshes = [], []
    for subs, attrs, vbsize in layout:
        at = (at + 0x1F) & ~0x1F
        pools.append(_pool(data, at, attrs, vbsize))
        at += vbsize
        mesh, at = _indices(data, at, subs)
        meshes.append((len(pools) - 1, mesh))
    return Mbn(pools, meshes)


def _matrix_text(rows) -> str:
    return " ".join(g7(v) for v in rows)


def write_dae(path: Path, bch: Bch, mbn: Mbn) -> None:
    """A COLLADA file the P6 DAE reader parses to the kit's values."""
    out = ['<?xml version="1.0"?>',
           '<COLLADA xmlns="http://www.collada.org/2005/11/COLLADASchema" version="1.4.1">',
           '  <library_images>']
    for t in bch.textures:
        out.append(f'    <image id="{escape(t.name)}"><init_from>./{escape(t.name)}.png</init_from></image>')
    out.append('  </library_images>')
    out.append('  <library_effects>')
    for name, tex0, _t1, _t2 in bch.materials:
        out += [f'    <effect id="{name}_eff_id"><profile_COMMON>',
                f'      <newparam sid="{tex0}_surf"><surface type="2D"><init_from>{tex0}</init_from></surface></newparam>',
                f'      <newparam sid="{tex0}_samp"><sampler2D><source>{tex0}_surf</source></sampler2D></newparam>',
                f'      <technique sid="common"><phong><diffuse><texture texture="{tex0}_samp" texcoord="uv"/></diffuse></phong></technique>',
                '    </profile_COMMON></effect>']
    out.append('  </library_effects>')
    out.append('  <library_materials>')
    for name, *_ in bch.materials:
        out.append(f'    <material id="{name}_mat_id"><instance_effect url="#{name}_eff_id"/></material>')
    out.append('  </library_materials>')
    texts = [(" ".join(g7(v) for v in pool.positions.reshape(-1)),
              " ".join(g7(v) for v in pool.normals.reshape(-1)),
              " ".join(g7(v) for v in pool.uvs.reshape(-1)), len(pool.positions)) for pool in mbn.pools]
    geoms = []
    for mi, (mat, node, _nsub) in enumerate(bch.meshes):
        pool_index, subs = mbn.meshes[mi]
        for si, (palette, tris) in enumerate(subs):
            geoms.append((f"{bch.objects[node]}_{mi}_{si}", bch.materials[mat][0], palette, tris, pool_index))
    out.append('  <library_geometries>')
    for gname, mat, _palette, tris, pool_index in geoms:
        gid = f"{gname}_id"
        pos_text, nrm_text, uv_text, nverts = texts[pool_index]
        out += [f'    <geometry id="{gid}" name="{gname}"><mesh>',
                f'      <source id="{gid}_pos"><float_array id="{gid}_pos_a" count="{nverts * 3}">{pos_text}</float_array><technique_common><accessor source="#{gid}_pos_a" count="{nverts}" stride="3"/></technique_common></source>',
                f'      <source id="{gid}_nrm"><float_array id="{gid}_nrm_a" count="{nverts * 3}">{nrm_text}</float_array><technique_common><accessor source="#{gid}_nrm_a" count="{nverts}" stride="3"/></technique_common></source>',
                f'      <source id="{gid}_uv"><float_array id="{gid}_uv_a" count="{nverts * 2}">{uv_text}</float_array><technique_common><accessor source="#{gid}_uv_a" count="{nverts}" stride="2"/></technique_common></source>',
                f'      <vertices id="{gid}_vtx"><input semantic="POSITION" source="#{gid}_pos"/></vertices>',
                f'      <triangles material="{mat}" count="{len(tris)}">',
                f'        <input semantic="VERTEX" source="#{gid}_vtx" offset="0"/>',
                f'        <input semantic="NORMAL" source="#{gid}_nrm" offset="0"/>',
                f'        <input semantic="TEXCOORD" source="#{gid}_uv" offset="0"/>',
                '        <p>' + " ".join(str(i) for tri in tris for i in tri) + '</p>',
                '      </triangles>', '    </mesh></geometry>']
    out.append('  </library_geometries>')
    bone_names = " ".join(b.name for b in bch.bones)
    poses = []
    for b in bch.bones:
        m = b.inverse_bind
        poses += list(m[0:4]) + list(m[4:8]) + list(m[8:12]) + [0.0, 0.0, 0.0, 1.0]
    pose_text = _matrix_text(poses)
    out.append('  <library_controllers>')
    for gname, mat, palette, tris, pool_index in geoms:
        gid = f"{gname}_id"
        pool = mbn.pools[pool_index]
        nverts = len(pool.positions)
        weights_used: list[str] = []
        weight_index: dict[str, int] = {}
        vcount = []
        v = []
        for vi in range(nverts):
            infl = []
            for k in range(2):
                w = int(pool.bone_weight[vi][k])
                if not w:
                    continue
                local = int(pool.bone_index[vi][k])
                joint = palette[local] if local < len(palette) else 0
                text = g7(F32(w) * F32(0.01))
                if text not in weight_index:
                    weight_index[text] = len(weights_used)
                    weights_used.append(text)
                infl.append((joint, weight_index[text]))
            vcount.append(str(len(infl)))
            for joint, wi in infl:
                v += [str(joint), str(wi)]
        out += [f'    <controller id="{gname}_ctrl"><skin source="#{gid}">',
                '      <bind_shape_matrix>1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1</bind_shape_matrix>',
                f'      <source id="{gname}_joints"><Name_array count="{len(bch.bones)}">{bone_names}</Name_array>'
                '<technique_common><accessor><param name="JOINT" type="name"/></accessor></technique_common></source>',
                f'      <source id="{gname}_poses"><float_array count="{len(poses)}">{pose_text}</float_array>'
                '<technique_common><accessor><param name="TRANSFORM" type="float4x4"/></accessor></technique_common></source>',
                f'      <source id="{gname}_weights"><float_array count="{len(weights_used)}">{" ".join(weights_used)}</float_array>'
                '<technique_common><accessor><param name="WEIGHT" type="float"/></accessor></technique_common></source>',
                '      <vertex_weights count="' + str(nverts) + '">',
                f'        <input semantic="JOINT" source="#{gname}_joints" offset="0"/>',
                f'        <input semantic="WEIGHT" source="#{gname}_weights" offset="1"/>',
                '        <vcount>' + " ".join(vcount) + '</vcount>', '        <v>' + " ".join(v) + '</v>',
                '      </vertex_weights>', '    </skin></controller>']
    out.append('  </library_controllers>')
    out.append('  <library_visual_scenes><visual_scene id="scene">')

    def node(i: int, depth: int) -> None:
        b = bch.bones[i]
        pad = "  " * depth
        # Degrees as the exporter made them: float32 radians times float32
        # 180/pi (matches every joint of the kit's four DAEs, 267 angles).
        rx, ry, rz = (F32(a) * F32(180.0 / math.pi) for a in b.rotation)
        out.append(f'{pad}<node id="{b.name}_bone_id" name="{b.name}" sid="{b.name}" type="JOINT">')
        out.append(f'{pad}  <translate>{g7(b.translation[0])} {g7(b.translation[1])} {g7(b.translation[2])}</translate>')
        out.append(f'{pad}  <rotate>0 0 1 {g7(rz)}</rotate>')
        out.append(f'{pad}  <rotate>0 1 0 {g7(ry)}</rotate>')
        out.append(f'{pad}  <rotate>1 0 0 {g7(rx)}</rotate>')
        out.append(f'{pad}  <scale>{g7(b.scale[0])} {g7(b.scale[1])} {g7(b.scale[2])}</scale>')
        for c, child in enumerate(bch.bones):
            if child.parent == i:
                node(c, depth + 1)
        out.append(f'{pad}</node>')

    for i, b in enumerate(bch.bones):
        if b.parent < 0:
            node(i, 3)
    for gname, mat, _palette, _tris, _pool in geoms:
        out += [f'      <node id="{gname}_node" name="{gname}">',
                f'        <instance_controller url="#{gname}_ctrl"><bind_material><technique_common>'
                f'<instance_material symbol="{mat}" target="#{mat}_mat_id"/></technique_common></bind_material>'
                '</instance_controller>', '      </node>']
    out.append('  </visual_scene></library_visual_scenes>')
    out.append('  <scene><instance_visual_scene url="#scene"/></scene>')
    out.append('</COLLADA>')
    path.write_text("\n".join(out) + "\n", encoding="utf-8", newline="\n")
