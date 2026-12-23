"""The stage select's 3D previews: a stage's layers standing as mnMapsMakeLayer
leaves them (mnmaps.c:1027), which plays each layer's animations once, to
their first frame, and never again. Poses, materials and which parts show, for
generate_stage_previews.py.
"""
import math
import struct

import generate_nds_native_stage as stage
import native_matrix_math as matrix
from stage_preview_material import PreviewError

DOBJ_DESC = 44
MOBJ_FLAG_FRAC, MOBJ_FLAG_SPLIT = stage.MOBJ_FLAG_FRAC, stage.MOBJ_FLAG_SPLIT
JOINT_TRACKS, MATERIAL_TRACKS, COLOUR_TRACKS = 1, 13, 37    # objdef.h nGCAnimTrack*
JOINT_FIELDS = {1: 3, 2: 4, 3: 5, 5: 0, 6: 1, 7: 2, 8: 6, 9: 7, 10: 8}  # a track's place in a DObjDesc's nine floats
DOBJ_NOTEXTURE, DOBJ_HIDDEN = 1, 2      # not drawn itself; not drawn with its children
# mnMapsMakeLayer's scale of the nine stages, by gkind.
SCALES = (0.5, 0.2, 0.6, 0.5, 0.3, 0.6, 0.5, 0.4, 0.2)


class Files:
    """The O2R resources of a stage by file id: big-endian words, and what
    their relocation tables point at, as (file id, offset)."""

    def __init__(self, resources):
        self.by_id = {r.file_id: r for r in resources}

    def word(self, at):
        return struct.unpack_from('>I', self.by_id[at[0]].payload, at[1])[0]

    def unpack(self, at, fmt):
        return struct.unpack_from('>' + fmt, self.by_id[at[0]].payload, at[1])

    def pointer(self, at):
        ref = self.by_id[at[0]].pointer_at(at[1])
        return None if ref is None else (ref.asset_id, ref.offset)

    def entry(self, table, index):
        return None if table is None else self.pointer((table[0], table[1] + index * 4))

    @property
    def payloads(self):
        return {i: r.payload for i, r in self.by_id.items()}


def as_float(word):
    return struct.unpack('>f', struct.pack('>I', word))[0]


def new_track():
    return dict(kind=None, base=0.0, target=0.0, rate_base=0.0, rate_target=0.0, inverse=1.0, length=0.0)


def first_frame(files, at, tracks_start, frame=0.0):
    """What an AObjEvent32 script sets on the tic it starts, as {track:
    value}, a colour's as its word: gcParseDObjAnimJoint or
    gcParseMObjMatAnimJoint started at `frame` with speed 1, then
    gcPlayDObjAnimJoint or gcPlayMObjMatAnim (sys/objanim.c)."""
    tracks, wait, joint_flags = {}, -frame, 0

    def set_values(start, flags, payload, kind, rate):
        nonlocal at
        for i in range(10 if start != COLOUR_TRACKS else 5):
            if not (flags >> i) & 1:
                continue
            t = tracks.setdefault(start + i, new_track())
            word = files.word(at)
            at = (at[0], at[1] + 4)
            t['base'], t['target'] = t['target'], word if start == COLOUR_TRACKS else as_float(word)
            if kind == 'cubic':
                t['rate_base'], t['rate_target'] = t['rate_target'], 0.0
                if rate:
                    t['rate_target'] = as_float(files.word(at))
                    at = (at[0], at[1] + 4)
            elif kind == 'linear' and start != COLOUR_TRACKS:
                if payload:
                    t['rate_base'] = (t['target'] - t['base']) / payload
                t['rate_target'] = 0.0
            if kind == 'step':
                t['inverse'] = payload
            elif payload:
                t['inverse'] = 1.0 / payload
            t['kind'], t['length'] = kind, -wait - 1.0

    for _ in range(4096):
        word = files.word(at)
        op, flags, payload = word >> 25, (word >> 15) & 0x3FF, float(word & 0x7FFF)
        at = (at[0], at[1] + 4)
        if op == 0:                                     # End
            for t in tracks.values():
                if t['kind']:
                    t['length'] += 1.0 + wait
            break
        if op in (1, 14):                               # Jump, SetAnim
            at = files.pointer(at)
            if at is None:
                raise PreviewError('a script that runs into nothing')
        elif op in (2, 15) or (op == 16 and tracks_start == JOINT_TRACKS):  # Wait, SetFlags, a callback
            wait += payload
            if op == 15:
                joint_flags = flags
        elif op == 13 and tracks_start == JOINT_TRACKS:  # SetInterp: a path, its place on it a track of its own
            at = (at[0], at[1] + 4)
        elif op in (3, 4):
            set_values(tracks_start, flags, payload, 'linear', False)
        elif op in (5, 6):
            set_values(tracks_start, flags, payload, 'cubic', True)
        elif op in (8, 9):
            set_values(tracks_start, flags, payload, 'cubic', False)
        elif op in (10, 11):
            set_values(tracks_start, flags, payload, 'step', False)
        elif op in (18, 19) and tracks_start == MATERIAL_TRACKS:
            set_values(COLOUR_TRACKS, flags, payload, 'step', False)
        elif op in (20, 21) and tracks_start == MATERIAL_TRACKS:
            set_values(COLOUR_TRACKS, flags, payload, 'linear', False)
        elif op in (7, 12):                             # SetTargetRate, a later start
            for i in range(10):
                if not (flags >> i) & 1:
                    continue
                t = tracks.setdefault(tracks_start + i, new_track())
                if op == 12:
                    t['length'] += payload
                else:
                    t['rate_target'] = as_float(files.word(at))
                    at = (at[0], at[1] + 4)
        else:
            raise PreviewError(f'animation command {op}')
        if op in (3, 5, 8, 10, 18, 20):                 # the blocking forms
            wait += payload
        if wait > 0.0:
            for t in tracks.values():
                t['length'] += 1.0
            break
    else:
        raise PreviewError('a script that never waits')

    out = {'flags': joint_flags}
    for track, t in tracks.items():
        if t['kind'] is None:
            continue
        n, inverse = t['length'], t['inverse']
        if t['kind'] == 'step':
            out[track] = t['target'] if inverse <= n else t['base']
        elif track >= COLOUR_TRACKS:
            f = max(0, min(256, int(n * inverse * 256.0)))
            out[track] = 0
            for shift in (24, 16, 8, 0):
                a, b = (int(v) >> shift & 0xFF for v in (t['base'], t['target']))
                out[track] |= (((256 - f) * a + f * b) >> 8) << shift
        elif t['kind'] == 'linear':
            out[track] = t['base'] + n * t['rate_base']
        else:
            a, b = n * n * n * inverse * inverse, n * n * inverse
            c, d = 2.0 * a * inverse, 3.0 * n * n * inverse * inverse
            out[track] = (t['base'] * (c - d + 1.0) + t['target'] * (d - c) +
                          t['rate_base'] * (a - 2.0 * b + n) + t['rate_target'] * (a - b))
    return out


class Material:
    """An MObj as gcAddMObjForDObj makes it from its MObjSub, after its
    script's first frame (a fighter's costume script starts at the costume's
    number); apply() is the commands the renderer takes from it
    (ndsRendererAdapterBuildNativeMaterialSnapshot, then
    ndsRendererNativeApplyMaterial)."""

    def __init__(self, files, at, script, frame=0.0):
        self.files = files
        (_, self.fmt, self.siz) = files.unpack(at, 'HBB')
        self.sprites = files.pointer((at[0], at[1] + 4))
        (self.u08, self.u0a, self.u0c, self.u0e) = files.unpack((at[0], at[1] + 8), '4H')
        (self.u10,) = files.unpack((at[0], at[1] + 0x10), 'i')
        (self.trau, self.trav, self.scau, self.scav) = files.unpack((at[0], at[1] + 0x14), '4f')
        self.palettes = files.pointer((at[0], at[1] + 0x2C))
        (self.flags, self.block_fmt, self.block_siz, self.block_dxt, self.u36, self.u38, self.u3a) = (
            files.unpack((at[0], at[1] + 0x30), 'HBB4H'))
        (self.scrollu, self.scrollv, self.u44) = files.unpack((at[0], at[1] + 0x3C), '3f')
        (self.prim, prim_l, self.prim_m) = files.unpack((at[0], at[1] + 0x50), 'IBB')
        (self.env, self.blend) = files.unpack((at[0], at[1] + 0x58), '2I')
        self.u24, self.u28 = self.trau, self.scau
        self.lfrac = prim_l / 255.0
        self.current = self.next = 0
        self.palette = 0.0
        self.tracks = first_frame(files, script, MATERIAL_TRACKS, frame) if script else {}
        for track, value in self.tracks.items():
            name = {13: 'current', 14: 'trau', 15: 'trav', 16: 'scau', 17: 'scav', 18: 'next', 19: 'scrollu',
                    20: 'scrollv', 21: 'lfrac', 22: 'palette', 37: 'prim', 38: 'env', 39: 'blend'}.get(track)
            if name in ('current', 'next'):
                value = int(value)
            if name:
                setattr(self, name, value)
        self.flags = self.flags or (stage.MOBJ_FLAG_TEXTURE | 0x20 | stage.MOBJ_FLAG_ALPHA)

    def tile_size(self, r, tile, uls, ult, width, height):
        mask = 0xFFF
        r.set_tile_size(((uls & mask) << 12) | (ult & mask),
                        (tile << 24) | (((((width - 1) << 2) + uls) & mask) << 12) | ((((height - 1) << 2) + ult) & mask))

    def apply(self, r):
        flags, image = self.flags, lambda fmt, siz: (fmt << 21) | (siz << 19)
        alpha, split, frac = (bool(flags & f) for f in (stage.MOBJ_FLAG_ALPHA, MOBJ_FLAG_SPLIT, MOBJ_FLAG_FRAC))
        scau = scav = trau = trav = scrollu = scrollv = 0.0
        if flags & (stage.MOBJ_FLAG_TEXTURE | 0x60):
            scau, scav, trau, trav = self.scau, self.scav, self.trau, self.trav
            scrollu, scrollv = self.scrollu, self.scrollv
            if self.u10 == 1:
                scau *= 0.5
                trau = ((trau - self.u24) + 1.0 - self.u28 * 0.5) * 0.5
                scrollu = ((scrollu - self.u44) + 1.0 - self.u28 * 0.5) * 0.5
        palette = self.files.entry(self.palettes, int(self.palette))
        if flags & stage.MOBJ_FLAG_PALETTE or palette:
            r.set_image(image(0, 2), palette)
        if flags & stage.MOBJ_FLAG_PALETTE and (split or alpha):
            r.set_tile(0x100, 5 << 24)
            r.load_tlut((5 << 24) | ((0xFF if self.siz == 1 else 0xF) << 14))
        current, following = self.current, self.next
        if flags & (stage.MOBJ_FLAG_PRIMCOLOR | MOBJ_FLAG_FRAC | 8):
            level = self.lfrac * 255.0
            if frac:
                current, following = int(self.lfrac), int(self.lfrac) + 1
                level = (self.lfrac - int(self.lfrac)) * 256.0
            r.set_prim(max(0, min(255, int(level))), self.prim)
        if flags & stage.MOBJ_FLAG_ENVCOLOR:
            r.env = self.env
        if flags & stage.MOBJ_FLAG_BLENDCOLOR:
            r.blend = self.blend
        if frac or split:
            r.set_image(image(self.block_fmt, 3 if self.block_siz == 3 else 2), self.files.entry(self.sprites, following))
            if frac or alpha:
                texels = self.block_dxt * self.u36
                texels = {0: ((texels + 3) >> 2) - 1, 1: ((texels + 1) >> 1) - 1}.get(self.block_siz, texels - 1)
                row = max(1, (self.block_dxt << self.block_siz) // 16)
                r.load(1, 0, (6 << 24) | (max(0, min(2047, texels)) << 12) | ((row + 0x7FF) // row & 0xFFF))
        if frac or alpha:
            r.set_image(image(self.fmt, self.siz), self.files.entry(self.sprites, current))
        near = lambda v: abs(v) <= 1.0 / 65535.0
        if flags & 0x20:
            if self.u10 == 2:
                uls = 0 if near(scau) else max(0, int(self.u0c * trau / scau * 4.0))
                ult = 0 if near(scav) else max(0, int(self.u0e * trav / scav * 4.0))
            else:
                uls = 0 if near(scau) else int((self.u0c * trau + self.u0a) / scau * 4.0)
                ult = 0 if near(scav) else int(((1.0 - scav - trav) * self.u0e + self.u0a) / scav * 4.0)
            self.tile_size(r, 0, uls, ult, self.u0c, self.u0e)
        if flags & 0x40:
            uls = 0 if near(scau) else int((self.u38 * scrollu + self.u0a) / scau * 4.0)
            ult = 0 if near(scav) else int(((1.0 - scav - scrollv) * self.u3a + self.u0a) / scav * 4.0)
            self.tile_size(r, 1, uls, ult, self.u38, self.u3a)
        if flags & stage.MOBJ_FLAG_TEXTURE:
            if self.u10 == 2:
                s = 0 if near(scau) else int(self.u0c * 64.0 / scau)
                t = 0 if near(scav) else int(self.u0e * 64.0 / scav)
            else:
                s = 0 if near(scau) or not self.u08 else int(2097152.0 / self.u08 / scau)
                t = 0 if near(scav) or not self.u08 else int(2097152.0 / self.u08 / scav)
            r.set_texture(1 << 1, ((min(s, 0xFFFF) & 0xFFFF) << 16) | (min(t, 0xFFFF) & 0xFFFF))


class Model:
    """The four layers of a ground (MPGroundData.gr_desc, mptypes.h) at the
    preview's scale: each binding's world as twelve 20.12 words, None for a
    part the preview hides or a battle-only actor's."""

    def __init__(self, repo, packet, desc, resources, ground, scale, hidden, axes):
        files = Files(resources.values())
        table = matrix._load_sint_table(repo)
        owners = stage._owner_specs_from_descriptor(desc)
        layers = [[files.pointer((ground[0], ground[1] + layer * 16 + field * 4)) for field in range(4)]
                  for layer in range(4)]
        # The packet's owners that are a layer: the others are a battle's
        # actors (Zebes' acid, Saffron's gate, Dream Land's map objects).
        self.layer_of = {}
        for o in owners:
            at = (resources[o.resource_name].file_id, o.dobj_offset)
            self.layer_of[o.owner] = next((i for i, layer in enumerate(layers) if layer[0] == at), None)
        self.payloads = files.payloads
        self.materials = {}
        mobj_scripts = {}
        poses, spans, gone, undrawn = [], [], set(), set()
        for owner in owners:
            count = 1 if owner.direct_root is not None else owner.descriptor_count - 1
            first = len(poses)
            if self.layer_of[owner.owner] is None:
                poses.extend([None] * count)
                continue
            descs, joints, mobjs, scripts = layers[self.layer_of[owner.owner]]
            for i in range(count):
                translate_rotate_scale = list(files.unpack((descs[0], descs[1] + i * DOBJ_DESC + 8), '9f'))
                script = files.entry(joints, i)
                if script:
                    values = first_frame(files, script, JOINT_TRACKS)
                    flags = values.pop('flags')
                    if flags & DOBJ_HIDDEN:
                        gone.add(first + i)
                    if flags & DOBJ_NOTEXTURE:
                        undrawn.add(first + i)
                    for track, value in values.items():
                        if track not in JOINT_FIELDS:
                            raise PreviewError('a joint that starts along a path')
                        translate_rotate_scale[JOINT_FIELDS[track]] = value
                if i == 0:
                    translate_rotate_scale[6:] = [scale] * 3
                poses.append((translate_rotate_scale[:3], translate_rotate_scale[3:6], translate_rotate_scale[6:]))
                subs, chain = files.entry(mobjs, i), files.entry(scripts, i)
                slot = 0
                while subs and files.entry(subs, slot):
                    mobj_scripts[files.entry(subs, slot)] = files.entry(chain, slot)
                    slot += 1
            spans.append((self.layer_of[owner.owner], first, count))
        assets = [a.asset_id for a in packet.assets]
        for slot, event in enumerate(packet.materials):
            at = (assets[event.asset_index], event.mobj_offset)
            self.materials[slot] = Material(files, at, mobj_scripts.get(at))
        gone |= {first + i for layer, first, _ in spans for l, i in hidden if l == layer}
        self.worlds = [None] * len(packet.bindings)
        mapping = (enumerate(packet.binding_dobjs) if packet.binding_dobjs else
                   ((d.binding_index, i) for i, d in enumerate(packet.dobjs) if d.binding_index != stage.INVALID_U16))
        for binding, index in mapping:
            chain, at = [], index
            while at != stage.INVALID_U16:
                chain.append(at)
                at = packet.dobjs[at].parent_index
            if index in undrawn or any(poses[i] is None or i in gone for i in chain):
                continue
            self.worlds[binding] = self.world(packet, poses, chain, table, axes)

    @staticmethod
    def world(packet, poses, chain, table, axes):
        """A joint's world through its parents. One the source turns to the
        camera (gcDecideDObj3TransformsKind: kind 48 upright, kinds 44 and 46
        flat to the screen) stands in its place and faces the preview's, whose
        bob (mnMapsPreviewCameraThreadUpdate) tips the view by a quarter of a
        degree and never turns it. `axes`: the view's right, up and back."""
        turned = packet.dobjs[chain[0]].transform_flags
        locals_ = [matrix.build_local_from_descriptor(*poses[i], table) for i in reversed(chain)]
        if turned not in (2, 4, 8):
            world = matrix.build_world_from_chain(locals_)
            return tuple(world.m[r][c] for r in range(4) for c in range(3))
        translate, rotate, (x, y, _) = poses[chain[0]]
        for i in chain[1:]:
            x, y = x * poses[i][2][0], y * poses[i][2][0]
        place = matrix.build_world_from_chain(
            locals_[:-1] + [matrix.build_local_from_descriptor(translate, (0, 0, 0), (1, 1, 1), table)])
        right, up, back = axes
        c, s = 1.0, 0.0
        if turned == 2:
            level = math.hypot(back[0], back[2])
            up, back = (0.0, 1.0, 0.0), (back[0] / level, 0.0, back[2] / level)
        elif turned == 4:
            c, s = math.cos(rotate[2]), math.sin(rotate[2])
        # The source stretches the screen's axes, not the part's.
        rows = ([x * c * r + y * s * u for r, u in zip(right, up)],
                [y * c * u - x * s * r for r, u in zip(right, up)], [x * b for b in back])
        return tuple(round(v * 4096) for row in rows for v in row) + tuple(place.m[3][:3])
