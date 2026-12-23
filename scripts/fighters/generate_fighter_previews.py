#!/usr/bin/env python3
"""Bake the character select's fighters: nitro:/fighters/previews.bin.

The select shows a fighter in his idle, and in the pose he strikes when he is
picked. He stays the source's fighter -- ftManagerMakeFighter makes him,
his figatree moves his joints, his script blinks, speaks and swaps his parts
-- but nothing of what draws him is made on the DS: his lists, textures and
shades are finished here (fighter_preview_lists.py), and the files behind them
are left out. All of a fighter lies in one span, read once
(src/nds/nds_fighter_preview.c, which mirrors the layouts below).

  file      HEADER, a ROW a fighter, the head of a list in each corner form,
            then each fighter's span at a multiple of 512
  a span    SPAN; what the source reads of his attributes, in the DS's word
            order; his scripts and clips; his ROOTs with their commands and
            sites; a costume's row for each costume; the palettes; the places
            of all pointers (`data_bytes`); then his texels (`texel_bytes`)

A pointer in a span is an offset from its start until the span is in memory.

TEXTURES. A fighter's costumes differ in palettes only, so his images have
sixteen colours of which each costume has its own, and one place in texture
memory for all of them, his own among all fighters': 156 KB of the 256.
What a costume changes is its row: the shade words, the TEXIMAGE_PARAMs (an
image that is another one in some costume) and which palettes it takes.

THE FACE. A script swaps the picture of one or two materials
(ftParamSetTexturePartID), until then each costume shows its own. The joints
these are on keep a material object to hold the number, made of FACE_MATERIAL,
whose first halfword marks it (reloc_backend_shims_fighter_parts.c); no other
joint has one.
"""
import argparse
import json
import math
import re
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import fighter_preview_lists as lists  # noqa: E402
import fighter_preview_source as source  # noqa: E402
import p4_contents  # noqa: E402

MAGIC, VERSION = 0x31565046, 1      # FPV1
HEADER = struct.Struct('<4I')       # magic, version, rows, texel bytes
ROW = struct.Struct('<2H4I')        # kind, 0, offset, data bytes, texel bytes, their place
HEAD_WORDS = 22
HEAD_MAX = 1024                     # NDS_FIGHTER_PREVIEW_HEAD_BYTES
SPAN = struct.Struct('<H2B8B4H14I2H2B2B2B8B8BH')
ROOT = struct.Struct('<I4H4B')
SECTOR, LINE = 512, 32
BANK_BYTES = 128 * 1024
VRAM_BYTES = 2 * BANK_BYTES
PALETTES_MAX = 64                   # of sixteen colours, a slot's (NDS_FIGHTER_PREVIEW_PALETTES)
LIST_WORDS_MAX = 3584               # NDS_FIGHTER_PREVIEW_LIST_WORDS
TAIL_WORDS = 3                      # the runtime's, behind the last root (NDS_FIGHTER_PREVIEW_TAIL_WORDS)
FACES_MAX = 8
FMT_16, FMT_256 = 3, 4
OPAQUE = 0x8000
COLOUR0_CLEAR = 1 << 29
FACE_SITE = 0x8000
TILE = 8                            # a plain colour's texture
MOBJ_SUB_BYTES = 120
FACE_MATERIAL = 0xFFFF              # its MObjSub.pad00
DOBJ_DESC, DOBJ_END = 44, 18
# The select's camera (mnPlayersVSMakeFighterCamera; the viewport is whole,
# ndsMNPlayersVSFitFighterCamera): five thousand units before the origin,
# looking at it, so the view is a step back and no turn. The projection's
# words 0, 5, 10 and 14 as the renderer's fixed-point syMatrixPerspFast makes
# them of fovy 32.58815 and aspect 1.3037037, the last in the lists' units:
# sixteenths of a world unit, a corner four or two times its own size.
PROJECTION = 10771, 14039, -4161
VIEW = {lists.CORNER_UNIT: (312177, 320000), lists.CORNER_HALF: (156089, 160000), lists.CORNER_FINE: (78044, 80000)}
# scSubsysFighterSetLightParams(45, 45): the light's way, normalised to 511.
LIGHT = 0x301A4F01


class BakeError(SystemExit):
    pass


def head(corner):
    """The commands before a fighter's first root."""
    z, w = VIEW[corner]
    x, y, turn = PROJECTION
    packer = Packer()
    packer.add(0x33, 0x7FFF)                                    # LIGHT_COLOR
    packer.add(lists.MTX_MODE, 0)
    packer.add(0x16, x, 0, 0, 0, 0, y, 0, 0, 0, 0, turn, -4096, 0, 0, z, w)
    packer.add(lists.MTX_MODE, lists.MODE_VECTOR)
    packer.add(lists.MTX_IDENTITY)
    packer.add(0x32, LIGHT)                                     # LIGHT_VECTOR
    if len(packer.words) != HEAD_WORDS:
        raise BakeError(f'a head of {len(packer.words)} words')
    return packer.words


class Packer:
    """Packed geometry commands: a word of up to four opcodes, then their
    parameters in order."""

    def __init__(self):
        self.words, self.lane = [], 4

    def add(self, op, *parameters, whole=1):
        """Appends a command; the index of its first parameter. `whole`: so
        many commands from here on share an opcode word."""
        if self.lane + whole > 4:
            self.words.append(0)
            self.at, self.lane = len(self.words) - 1, 0
        self.words[self.at] |= op << 8 * self.lane
        self.lane += 1
        self.words += [p & 0xFFFFFFFF for p in parameters]
        return len(self.words) - len(parameters)


def native(data):
    """Big-endian words as the DS's."""
    data = data + bytes(-len(data) % 4)
    return struct.pack(f'<{len(data) // 4}I', *struct.unpack(f'>{len(data) // 4}I', data))


class Memory:
    """A span's bytes as they are put together. A pointer is the place of a
    word that holds an offset."""

    def __init__(self):
        self.data, self.pointers = bytearray(), []

    def put(self, data, align=4):
        self.data += bytes(-len(self.data) % align)
        self.data += data
        return len(self.data) - len(data)

    def point(self, at, target):
        if target is not None:
            struct.pack_into('<I', self.data, at, target)
            self.pointers.append(at)


# ---------------------------------------------------------------- pictures
class Pictures:
    """A fighter's textures and palettes. An index image is one for as many
    costumes as sixteen colours, each a colour a costume, are enough for."""

    def __init__(self, costumes):
        self.costumes = costumes
        self.texels, self.places = bytearray(), {}
        self.pool, self.pooled = [], {}         # palettes, as tuples of 16
        self.palettes, self.palette_at = [], {}  # rows of a slot: pool numbers by costume
        self.shown, self.shown_at = [], {}      # (TEXIMAGE_PARAM by costume, palette row)

    def image(self, width, height, indices, bits):
        """The place of an index image in his texels."""
        if bits == 4:
            data = bytes(a | b << 4 for a, b in zip(indices[::2], indices[1::2]))
        else:
            data = bytes(indices)
        if (width, height, data) not in self.places:
            self.places[width, height, data] = len(self.texels)
            self.texels += data
        return self.places[width, height, data]

    def add(self, pictures):
        """The number of a texture given as each costume's Picture."""
        if pictures in self.shown_at:
            return self.shown_at[pictures]
        n = len(self.costumes)
        words, rows = [0] * n, []
        for members in self.classes(pictures):
            size, _ = image_of(pictures[members[0]])
            columns = list(zip(*(image_of(pictures[c])[1] for c in members)))
            # In the order they come, a clear one first: images that differ
            # in their colours alone have the same indices.
            order = {}
            for v in sorted(dict.fromkeys(columns), key=lambda v: any(c & OPAQUE for c in v)):
                order[v] = len(order)
            clear = not next(iter(order))[0] & OPAQUE
            bits = 4 if len(order) <= 16 else 8
            if len(order) > 256:
                raise BakeError(f'{len(order)} colours')
            place = self.image(*size, [order[v] for v in columns], bits)
            word = (place >> 3) | (int(math.log2(size[0])) - 3) << 20 | (int(math.log2(size[1])) - 3) << 23
            word |= (FMT_16 if bits == 4 else FMT_256) << 26 | (COLOUR0_CLEAR if clear else 0)
            colours = list(order) + [(0,) * len(members)] * (-len(order) % 16)
            for i, c in enumerate(members):
                p = pictures[c]
                words[c] = word | p.sampler | (2 << 30 if p.shiny else 0)
                rows.append((c, [tuple(v[i] & 0x7FFF for v in colours[k:k + 16]) for k in range(0, len(colours), 16)]))
        count = max(len(r) for _, r in rows)
        numbers = [[0] * n for _ in range(count)]
        for c, palettes in rows:
            for k, p in enumerate(palettes):
                if p not in self.pooled:
                    self.pooled[p] = len(self.pool)
                    self.pool.append(p)
                numbers[k][c] = self.pooled[p]
        key = tuple(map(tuple, numbers))
        if key not in self.palette_at:
            self.palette_at[key] = len(self.palettes)
            self.palettes += key
        self.shown_at[pictures] = len(self.shown)
        self.shown.append((tuple(words), self.palette_at[key]))
        return self.shown_at[pictures]

    def classes(self, pictures):
        """The costumes in groups that share an index image: of one size, of
        one outline (the clear texels have an index of their own), and with
        indices enough."""
        images = [image_of(p) for p in pictures]
        outlines = [(size, tuple(t & OPAQUE for t in texels)) for size, texels in images]
        groups = []
        for c in range(len(pictures)):
            for g in groups:
                if outlines[c] == outlines[g[0]] and len(set(zip(*(images[m][1] for m in g + [c])))) <= 16:
                    g.append(c)
                    break
            else:
                groups.append([c])
        return groups


def image_of(picture):
    """((width, height), RGB5A1 texels) of a Picture."""
    if picture.colour is not None:
        c = picture.colour
        return (TILE, TILE), (OPAQUE | c >> 19 & 31 | (c >> 11 & 31) << 5 | (c >> 3 & 31) << 10,) * (TILE * TILE)
    if picture.image.ramp:
        raise BakeError('a texture of coverage')
    return (picture.image.width, picture.image.height), tuple(t if t & OPAQUE else 0 for t in picture.image.texels)


# ---------------------------------------------------------------- the span
class Baked:
    """One fighter's span, but for the place of his texels."""

    def __init__(self, repo, fighter, clips, generated=None):
        self.kind, self.name = fighter.kind, fighter.name
        self.corner, self.roots = lists.roots(repo, fighter, generated)
        self.pictures = Pictures(fighter.costumes)
        self.shades = {}
        self.memory = Memory()
        self.memory.put(bytes(SPAN.size))
        self.fighter = fighter
        self.root_rows()
        attributes = self.attributes()
        scripts = [self.script(c.script) for c in fighter.clips]
        clip_at = []
        for clip in fighter.clips:
            data = b'' if clip.compiled else clips(clip.asset)
            clip_at.append((self.memory.put(data, 16) if data else None, len(data), 0 if clip.compiled else clip.asset))
        costume_rows, stride = self.costume_rows()
        pool = self.memory.put(b''.join(struct.pack('<16H', *p) for p in self.pictures.pool), 4)
        m = self.memory
        faces = self.faces()
        words = self.list_words()
        fields = [scripts[0], scripts[1], clip_at[0][0], clip_at[1][0]]
        pointers = [attributes, *fields, costume_rows, pool, self.textures_at, self.shades_at, self.shines_at, self.faces_at]
        end = len(m.data) + -len(m.data) % 4
        m.data[0:SPAN.size] = SPAN.pack(
            self.kind, self.corner, len(fighter.costumes), *padded(fighter.costumes, 8),
            len(self.pictures.shown), len(self.shades), len(self.pictures.palettes), stride,
            *[0] * len(pointers), clip_at[0][1], clip_at[1][1], end,
            clip_at[0][2], clip_at[1][2], *faces, words)
        at = struct.calcsize('<H2B8B4H')
        for i, target in enumerate(pointers):
            m.point(at + 4 * i, target)
        m.point(at + 4 * (len(pointers) + 2), end)
        # The last thing of the data: the word numbers of all pointers.
        if len(m.data) >= 0x40000:
            raise BakeError(f'{self.name}: a span of {len(m.data)} bytes')
        places = sorted(m.pointers)
        m.put(struct.pack(f'<{len(places) + 1}H', len(places), *(p // 4 for p in places)))
        m.put(b'', LINE)
        self.texels = bytes(self.pictures.texels) + bytes(-len(self.pictures.texels) % LINE)

    # ---- what draws him
    def root_rows(self):
        """The ROOTs: his lists' commands, and where in them stands what the
        costume, the face or the pose decides."""
        m, self.root_at = self.memory, {}
        textures, shades, shines, faces = [], [], [], {}
        rows = []
        for root in self.roots:
            packer, first = Packer(), (len(textures), len(shades), len(shines))
            for op, value in root.commands:
                if op == lists.TEXIMAGE and isinstance(value, lists.Shown):
                    at = packer.add(op, 0, whole=2)
                    packer.add(lists.PLTT, 0)
                    if value.part is None:
                        textures.append((at, self.pictures.add(value.own)))
                    else:
                        key = value.part, value.own, value.faces
                        faces.setdefault(key, len(faces))
                        textures.append((at, FACE_SITE | faces[key]))
                elif op == lists.DIF_AMB:
                    shades.append((packer.add(op, 0), self.shades.setdefault(value.words, len(self.shades))))
                elif op == lists.MTX_LOAD_4x3 and value == 'world':
                    if packer.add(op, *[0] * 12) != 1:
                        raise BakeError('a root that starts with something else')
                elif op == lists.MTX_LOAD_4x3:
                    shines.append((packer.add(op, *[0] * 12), *value.scale, 0))
                else:
                    packer.add(op, *value)
            counts = [len(l) - f for l, f in zip((textures, shades, shines), first)]
            if max(counts) > 255:
                raise BakeError(f'{self.name}: too many sites')
            rows.append((packer.words, first, counts))
        self.words = [len(words) for words, _, _ in rows]
        for root, (words, first, counts) in zip(self.roots, rows):
            at = m.put(ROOT.pack(0, len(words), *first, *counts, 0))
            self.root_at[root.joint, root.part] = at
            if words:
                m.point(at, m.put(struct.pack(f'<{len(words)}I', *words)))
        # A joint that has a list but never shows it here.
        self.nothing = m.put(ROOT.pack(0, 0, 0, 0, 0, 0, 0, 0, 0))
        self.textures_at = m.put(struct.pack(f'<{2 * len(textures)}H', *(v for t in textures for v in t)))
        self.shades_at = m.put(struct.pack(f'<{2 * len(shades)}H', *(v for s in shades for v in s)))
        self.shines_at = m.put(struct.pack(f'<{4 * len(shines)}H', *(v for s in shines for v in s))) if shines else None
        # A face's row: its part, then the picture of the costume's own and
        # of each of the part's ids.
        rows = []
        for part, own, shown in faces:
            pictures = [self.pictures.add(own)] + [self.pictures.add(p) for _, p in shown]
            rows.append(struct.pack('<10H', part, *padded(pictures, FACES_MAX + 1)))
        self.faces_at = m.put(b''.join(rows)) if rows else None
        self.face_parts = {part for part, _, _ in faces}

    def faces(self):
        """The joints and materials that hold the face's numbers, and which
        numbers there are, 0xFF where a part swaps nothing."""
        parts, ids = self.fighter.texture_parts(), self.fighter.texture_ids()
        joints, materials, counts, table = [0xFF] * 2, [0] * 2, [0] * 2, []
        for p in range(2):
            if p in self.face_parts:
                joints[p], materials[p] = parts[p]
                counts[p] = len(ids[p])
                if counts[p] > FACES_MAX:
                    raise BakeError(f'{self.name}: {counts[p]} faces')
            table += padded(ids[p] if p in self.face_parts else [], FACES_MAX, 0xFF)
        return joints + materials + counts + table

    def costume_rows(self):
        """A costume: its TEXIMAGE_PARAMs, its shades, and for each texture
        its palette's row; then the pool's palette of each row."""
        p, rows = self.pictures, []
        for c in range(len(p.costumes)):
            row = struct.pack(f'<{len(p.shown)}I', *(words[c] for words, _ in p.shown))
            row += struct.pack(f'<{len(self.shades)}I', *(words[c] for words in self.shades))
            row += bytes(at for _, at in p.shown) + bytes(numbers[c] for numbers in p.palettes)
            rows.append(row + bytes(-len(row) % 4))
        if len(p.palettes) > PALETTES_MAX or len(p.pool) > 256:
            raise BakeError(f'{self.name}: {len(p.palettes)} palettes of {len(p.pool)}')
        return self.memory.put(b''.join(rows)), len(rows[0])

    def list_words(self):
        """The longest list he can have: each joint's longest part."""
        most = {}
        for root, n in zip(self.roots, self.words):
            key = root.joint, root.part == 'access'
            most[key] = max(most.get(key, 0), n)
        total = HEAD_WORDS + sum(most.values())
        if total + TAIL_WORDS > LIST_WORDS_MAX:
            raise BakeError(f'{self.name}: a list of {total} words')
        return total

    # ---- what the source reads
    def attributes(self):
        """FTAttributes and what of it a fighter in a demo motion needs, its
        halfwords and colours as ndsRelocNormalizeFighterAttributesFile
        leaves them. Everything else it names is NULL."""
        f, m, lay = self.fighter, self.memory, self.fighter.layout
        data = f.files.payload(f.main)
        size = lay['sizeof(FTAttributes)']
        raw = bytearray(data[f.attributes:f.attributes + size])
        out = bytearray(native(bytes(raw)))
        field = {k.split('.')[1]: v for k, v in lay.items() if k.startswith('FTAttributes.')}
        for first, count in ((field['dead_fgm_ids'], 7), (field['heavyget_sfx'] - 4, 3)):
            for i in range(count):
                out[first + 2 * i:first + 2 * i + 2] = raw[first + 2 * i:first + 2 * i + 2][::-1]
        out[field['shade_color']:field['fog_color'] + 4] = raw[field['shade_color']:field['fog_color'] + 4]
        names = {'setup_parts', 'animlock', 'hiddenparts', 'commonparts_container', 'dobj_lookup', 'shield_anim_joints',
                 'translate_scales', 'modelparts_container', 'accesspart', 'textureparts_container', 'thrown_status',
                 'sprites', 'skeleton'}
        known = {field[n] for n in names} | {field['shield_anim_joints'] + 4 * i for i in range(8)}
        for slot in f.files.o2r[f.main].slots:
            if f.attributes <= slot < f.attributes + size:
                if slot - f.attributes not in known:
                    raise BakeError(f'{self.name}: a pointer at {slot - f.attributes:#x} of his attributes')
                out[slot - f.attributes:slot - f.attributes + 4] = bytes(4)
        at = m.put(bytes(out))
        for name, target in (('setup_parts', self.raw('setup_parts', 8)), ('animlock', self.raw('animlock', 8)),
                             ('translate_scales', self.raw('translate_scales', 37 * 12)),
                             ('textureparts_container', self.raw('textureparts_container', 8)),
                             ('hiddenparts', self.hidden_parts()),
                             ('commonparts_container', self.common_parts()),
                             ('modelparts_container', self.model_parts()), ('accesspart', self.access_part())):
            m.point(at + field[name], target)
        return at

    def raw(self, name, size):
        """A table without pointers, no further than it goes."""
        at = self.fighter.pointer(name)
        if at is None:
            return None
        end = min(at[1] + size, self.fighter.files.end(*at))
        return self.memory.put(native(self.fighter.files.payload(at[0])[at[1]:end]))

    def hidden_parts(self):
        rows = self.fighter.hidden_parts()
        if not rows:
            return None
        return self.memory.put(b''.join(struct.pack('<4I', *rows.get(i, (0,) * 4)) for i in range(max(rows) + 1)))

    def materials(self, joint, count):
        """The list of material objects a joint gets: as many of its `count`
        as hold a number of the face."""
        parts = self.fighter.texture_parts()
        wanted = max((parts[p][1] + 1 for p in self.face_parts if parts[p][0] == joint), default=0)
        if not wanted:
            return None
        if wanted > count:
            raise BakeError(f'{self.name}: joint {joint} has {count} materials')
        m = self.memory
        if not hasattr(self, 'face_material'):
            self.face_material = m.put(struct.pack('<I', FACE_MATERIAL << 16) + bytes(MOBJ_SUB_BYTES - 4))
        at = m.put(bytes(4 * (wanted + 1)))
        for i in range(wanted):
            m.point(at + 4 * i, self.face_material)
        return at

    def common_parts(self):
        """The joints of the detail he is drawn in, for both: each with the
        list lbCommonSetupFighterPartsDObjs would choose for it."""
        f, m = self.fighter, self.memory
        (asset, tree), count = f.joint_tree(f.detail)
        data = f.files.payload(asset)
        rows = m.put(native(data[tree:tree + (count + 1) * DOBJ_DESC]))
        materials = m.put(bytes(4 * (count + 1)))
        scripts = m.put(bytes(4 * (count + 1)))
        own = {}
        for row in f.rows:
            if row[4][0] == 'joint':
                own[row[4][1]] = len(row[1])
        for i in range(count + 1):
            struct.pack_into('<I', m.data, rows + i * DOBJ_DESC + 4, 0)
            if i in own:
                # Kirby's body: his own list stands for the part he starts with,
                # which is not put on again (ftParamResetModelPartAll).
                joint = i + source.JOINT_COMMON_START
                first = source.FIRST_PARTS.get(f.parent, {}).get(joint)
                own_list = self.root_at.get((joint, None), self.root_at.get((joint, first), self.nothing))
                m.point(rows + i * DOBJ_DESC + 4, own_list)
                m.point(materials + 4 * i, self.materials(joint, own[i]))
        if struct.unpack_from('<I', m.data, rows + count * DOBJ_DESC)[0] != DOBJ_END:
            raise BakeError(f'{self.name}: his joints do not end')
        at = m.put(bytes(2 * f.layout['sizeof(FTCommonPart)']))
        for detail in range(2):
            for name, target in (('dobjdesc', rows), ('p_mobjsubs', materials), ('p_costume_matanim_joints', scripts)):
                m.point(at + detail * f.layout['sizeof(FTCommonPart)'] + f.layout[f'FTCommonPart.{name}'], target)
        return at

    def model_parts(self):
        """Every joint's alternate parts, of which only those his scripts put
        on have a list here."""
        f, m, size = self.fighter, self.memory, self.fighter.layout['sizeof(FTModelPart)']
        if f.pointer('modelparts_container') is None:
            return None
        parts = {}
        for row in f.rows:
            if row[4][0] == 'mp':
                parts.setdefault(row[4][1], {})[row[4][2]] = row
        at = m.put(bytes(4 * (37 - source.JOINT_COMMON_START)))
        for index, rows in sorted(parts.items()):
            joint = index + source.JOINT_COMMON_START
            table = m.put(bytes(2 * size * (max(rows) + 1)))
            m.point(at + 4 * index, table)
            for part, row in rows.items():
                target = self.root_at.get((joint, part))
                if target is None and part == 0:
                    target = self.root_at.get((joint, None))
                for detail in range(2):
                    place = table + (2 * part + detail) * size
                    m.point(place + f.layout['FTModelPart.dl'], self.nothing if target is None else target)
                    if target is not None:
                        m.point(place + f.layout['FTModelPart.mobjsubs'], self.materials(joint, len(row[1])))
        return at

    def access_part(self):
        f, m = self.fighter, self.memory
        row = next((r for r in f.rows if r[4][0] == 'access'), None)
        if row is None:
            return None
        joint = row[4][1] + source.JOINT_COMMON_START
        at = m.put(struct.pack('<4I', joint, 0, 0, 0))
        m.point(at + 4, self.root_at.get((joint, 'access'), self.nothing))
        return at

    def script(self, script):
        """A motion script; the cast's are in the ROM's code."""
        if script.root is None or self.fighter.export is None:
            return None
        m, at = self.memory, {}
        for block, words in script.blocks.items():
            at[block] = m.put(struct.pack(f'<{len(words)}I', *(w if isinstance(w, int) else 0 for w in words)))
        for block, words in script.blocks.items():
            for i, w in enumerate(words):
                if not isinstance(w, int):
                    m.point(at[block] + 4 * i, at[w[0]])
        return at[script.root]


def padded(values, count, fill=0):
    return list(values) + [fill] * (count - len(values))


# ---------------------------------------------------------------- the file
def bake(fighters):
    """The file for a list of Baked."""
    heads = b''.join(struct.pack(f'<{HEAD_WORDS}I', *head(c)) for c in sorted(VIEW))
    at = HEADER.size + ROW.size * len(fighters) + len(heads)
    if at > HEAD_MAX:
        raise BakeError(f'{len(fighters)} fighters')
    at += -at % SECTOR
    rows, spans, place = [], [], 0
    for f in fighters:
        # In one bank or the other: a frame can do without bank B
        # (ndsFighterPreviewLeave).
        if place // BANK_BYTES != (place + len(f.texels) - 1) // BANK_BYTES:
            place += -place % BANK_BYTES
        data = bytearray(f.memory.data)
        # A TEXIMAGE_PARAM's place is of all fighters' texture memory.
        first = struct.unpack_from('<I', data, struct.calcsize('<H2B8B4H') + 4 * 5)[0]
        stride = struct.unpack_from('<H', data, struct.calcsize('<H2B8B3H'))[0]
        for c in range(len(f.pictures.costumes)):
            for i in range(len(f.pictures.shown)):
                struct.pack_into('<I', data, first + c * stride + 4 * i,
                                 struct.unpack_from('<I', data, first + c * stride + 4 * i)[0] + (place >> 3))
        rows.append(ROW.pack(f.kind, 0, at, len(data), len(f.texels), place))
        span = bytes(data) + f.texels
        spans.append(span + bytes(-len(span) % SECTOR))
        at += len(spans[-1])
        place += len(f.texels)
    if place > VRAM_BYTES:
        raise BakeError('the fighters do not fit the texture memory')
    out = HEADER.pack(MAGIC, VERSION, len(fighters), place) + b''.join(rows) + heads
    return out + bytes(-len(out) % SECTOR) + b''.join(spans)


class Clips:
    """The clip streams (generate_battlepack_anim.py, p4_anim_stream.py): a
    figatree by its file id, ready to play."""

    def __init__(self, paths):
        self.streams = [p.read_bytes() for p in paths]

    def __call__(self, asset):
        for data in self.streams:
            _, _, _, _, first, last, directory, _ = struct.unpack_from('<8I', data, 0)
            if first <= asset <= last:
                offset, size = struct.unpack_from('<2I', data, directory + 8 * (asset - first))
                size &= 0xffff          # above it: of the start image before the clip, which the select does without
                if size:
                    return data[offset:offset + size]
        raise BakeError(f'no clip {asset:#x}')


def picked_rows(screen):
    """{content id: the motion row of his picked pose} (p4_css.py)."""
    row = re.search(r'NDS_P4_CSS_SELECTED_ROWS \{(.*?)\}', screen.read_text(encoding='utf-8'))
    return {int(a): int(b) for a, b in re.findall(r'\[(\d+)\] = (\d+)u', row[1])}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--clips', type=Path, nargs='+', required=True, help='the clip streams')
    parser.add_argument('--contents', default='', help='the enabled added fighters, space separated')
    parser.add_argument('--generated', type=Path, help="the build's P4 directory")
    parser.add_argument('--export-root', type=Path, help="the added fighters' exports")
    parser.add_argument('--screen', type=Path, help='nds_p4_css_screen.generated.h')
    parser.add_argument('--report', type=Path)
    args = parser.parse_args()
    clips = Clips(args.clips)
    fighters = [Baked(source.REPO, source.Fighter(kind), clips) for kind in source.CAST]
    rows = p4_contents.enabled_rows(args.contents.split()) if args.contents.split() else []
    picked = picked_rows(args.screen) if rows else {}
    for row in sorted(rows, key=lambda r: r['id']):
        fighter = source.Fighter(source.SELECT_BASE + row['id'], args.export_root, args.generated, row['name'],
                                 picked.get(row['id'], 0) or 1)
        fighters.append(Baked(source.REPO, fighter, clips, args.generated))
    data = bake(fighters)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(data)
    texels, spans = sum(len(f.texels) for f in fighters), [len(f.memory.data) for f in fighters]
    print(f'FIGHTER_PREVIEWS fighters={len(fighters)} bytes={len(data)} texels={texels} largest={max(spans)}')
    if args.report:
        args.report.write_text(json.dumps([{
            'kind': f.kind, 'name': f.name, 'data': len(f.memory.data), 'texels': len(f.texels), 'words': f.list_words(),
            'palettes': len(f.pictures.palettes), 'pool': len(f.pictures.pool), 'pictures': len(f.pictures.shown),
            'shades': len(f.shades), 'roots': len(f.roots), 'corner': f.corner} for f in fighters], indent=1))


if __name__ == '__main__':
    main()
