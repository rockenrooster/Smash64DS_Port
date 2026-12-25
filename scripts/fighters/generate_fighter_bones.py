#!/usr/bin/env python3
"""Bake the bones an electric hit shows: nitro:/fighters/bones.bin.

The N64 draws them from display lists for two or three ticks at a time, up to ten times
a hit. Here they come finished (fighter_bones.py): the DS reads a fighter's when a match
loads, puts his pictures into texture memory, and from then on writes a matrix a joint
and sends the list (src/port/renderer_fighter_bones.c, which mirrors the layouts below).

  file      the spans by rising key, each at a multiple of 32
  a span    SPAN; for each set its ROOTs, texture sites and colour sites; the PICTUREs,
            their palettes and texels; the colours, a row a costume; the lists' words,
            each list at a multiple of 32

A key is the fighter's kind, or 0x40 plus the content's number. Places in a span are
bytes from its start, a site's is a word of its set's list. Which span is whose stands in
the program (--rows): every console of a match then takes the same of its heap for the
bones, whether or not its card can read them.
"""
import argparse
import math
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import fighter_bones as bones  # noqa: E402
import fighter_preview_lists as lists  # noqa: E402
import fighter_preview_source as source  # noqa: E402
import p4_contents  # noqa: E402
from generate_fighter_previews import Packer, image_of  # noqa: E402

SPAN = struct.Struct('<4B8B4H')         # sets, pictures, costumes, colour rows; costume ids; places of the
                                        # pictures, palettes and colours, 0
SET = struct.Struct('<8H4B')            # words' place, words, roots', texture sites', colour sites' places,
                                        # triangles, the light's word (0: nothing is lit), colour sites; roots,
                                        # texture sites, corner form, 0
ROOT = struct.Struct('<2BH')            # joint, 0, its matrix's first word
TEXTURE = struct.Struct('<H2B')         # word of the TEXIMAGE_PARAM (PLTT_BASE follows), picture, sampler bits 16-19
COLOUR = struct.Struct('<2H')           # word, colour row
PICTURE = struct.Struct('<4B2H')        # log2 of width and height less 3, format, colours; texels' place, palette
CLEAR, WORN = 0x80, 0x40                # of a picture's colours: the first is clear; each costume has a palette
FMT_A3I5, FMT_16 = 1, 3
LINE, COSTUMES, SETS_MAX, ROOTS_MAX, PICTURES_MAX, WORDS_MAX = 32, 8, 2, 24, 8, 1800
PROJECTION_WORD = 2                     # NDS_BONES_PROJECTION_WORD
MODE_PROJECTION = 0
LIGHT_VECTOR, LIGHT_COLOR = 0x32, 0x33


class BakeError(SystemExit):
    pass


class Pictures:
    """A fighter's textures: up to sixteen colours, a clear one first, or up to 32 as
    A3I5; a palette for each costume."""

    def __init__(self, name):
        self.name, self.rows, self.at = name, [], {}
        self.texels, self.places, self.palettes, self.palette_at = bytearray(), {}, [], {}

    def add(self, own):
        """The number of a texture given as each costume's Picture."""
        seen = [image_of(p) for p in own]
        if seen[0] in self.at and all(s == seen[0] for s in seen):
            return self.at[seen[0]]
        if len({size for size, _ in seen}) != 1:
            raise BakeError(f'{self.name}: a picture of two sizes')
        (width, height), columns = seen[0][0], list(zip(*(texels for _, texels in seen)))
        order = {}
        for v in sorted(dict.fromkeys(columns), key=lambda v: any(c & 0x8000 for c in v)):
            order[v] = len(order)
        clear = not next(iter(order))[0] & 0x8000
        if any(any(c & 0x8000 for c in v) != all(c & 0x8000 for c in v) for v in order):
            raise BakeError(f'{self.name}: a picture clear in one costume alone')
        if len(order) > 32:
            raise BakeError(f'{self.name}: a picture of {len(order)} colours')
        wide = len(order) > 16
        indices = [order[v] for v in columns]
        if wide:                        # three bits of alpha over five of colour
            data = bytes(i | (0 if clear and i == 0 else 7 << 5) for i in indices)
        else:
            data = bytes(a | b << 4 for a, b in zip(indices[::2], indices[1::2]))
        if data not in self.places:
            self.places[data] = len(self.texels)
            self.texels += data + bytes(-len(data) % 4)
        count = 32 if wide else 16
        first = len(self.palettes)
        worn = [tuple(v[c] & 0x7FFF for v in order) + (0,) * (count - len(order)) for c in range(len(own))]
        alike = all(p == worn[0] for p in worn)
        self.palettes += worn[:1] if alike else worn
        self.rows.append((int(math.log2(width)) - 3, int(math.log2(height)) - 3, FMT_A3I5 if wide else FMT_16,
                          len(order) | (CLEAR if clear and not wide else 0) | (0 if alike else WORN), self.places[data], first))
        if all(s == seen[0] for s in seen):
            self.at[seen[0]] = len(self.rows) - 1
        return len(self.rows) - 1


class Baked:
    """One fighter's span."""

    def __init__(self, key, fighter):
        self.key, self.name = key, fighter.name
        sets = bones.sets(fighter)
        if len(sets) > SETS_MAX or len(fighter.costumes) > COSTUMES:
            raise BakeError(f'{self.name}: {len(sets)} sets, {len(fighter.costumes)} costumes')
        pictures, colours = Pictures(self.name), {}
        packed = [self.pack(form, roots, pictures, colours) for form, roots, _ in sets]
        self.words = [len(p[0]) for p in packed]
        self.triangles = [len(bones.drawn(roots)) for _, roots, _ in sets]
        out = bytearray(SPAN.size + SET.size * SETS_MAX)
        heads = []

        def put(data, align=4):
            out.extend(bytes(-len(out) % align))
            out.extend(data)
            return len(out) - len(data)
        for (words, places, textures, tints, light), (form, _, _), count in zip(packed, sets, self.triangles):
            at = [put(b''.join(ROOT.pack(j, 0, w) for j, w in places)), put(b''.join(TEXTURE.pack(*t) for t in textures)),
                  put(b''.join(COLOUR.pack(*c) for c in tints))]
            heads.append([len(words), *at, count, light, len(tints), len(places), len(textures), form, 0])
        texels = put(bytes(pictures.texels))
        palettes = put(b''.join(struct.pack(f'<{len(p)}H', *p) for p in pictures.palettes))
        starts, at = [], palettes
        for p in pictures.palettes:
            starts.append(at)
            at += 2 * len(p)
        rows = put(b''.join(PICTURE.pack(*r[:4], texels + r[4], starts[r[5]]) for r in pictures.rows))
        shades = put(b''.join(struct.pack('<I', words[c]) for c in range(len(fighter.costumes)) for words in colours))
        ids = tuple(fighter.costumes) + (0xFF,) * (COSTUMES - len(fighter.costumes))
        out[:SPAN.size] = SPAN.pack(len(sets), len(pictures.rows), len(fighter.costumes), len(colours), *ids, rows, palettes, shades, 0)
        for i, (head, (words, *_)) in enumerate(zip(heads, packed)):
            head.insert(0, put(struct.pack(f'<{len(words)}I', *words), LINE))
            out[SPAN.size + i * SET.size:SPAN.size + (i + 1) * SET.size] = SET.pack(*head)
        put(b'', LINE)
        if len(out) > 0xFFFF or len(pictures.rows) > PICTURES_MAX or len(colours) > 255:
            raise BakeError(f'{self.name}: a span of {len(out)} bytes')
        self.data, self.texel_bytes = bytes(out), len(pictures.texels)

    def pack(self, form, roots, pictures, colours):
        """(words, matrices' places, texture sites, colour sites, light's word) of a set."""
        lit = any(op == lists.NORMAL for _, root in roots for op, _ in root)
        packer, places, textures, tints, light = Packer(), [], [], [], 0
        packer.add(lists.MTX_MODE, MODE_PROJECTION)
        if packer.add(0x16, *[0] * 16) != PROJECTION_WORD:
            raise BakeError('a head that starts with something else')
        packer.add(lists.MTX_MODE, lists.MODE_VECTOR)
        if lit:
            # (A word must not end in a command without a parameter.)
            packer.add(lists.MTX_IDENTITY, whole=2)
            light = packer.add(LIGHT_VECTOR, 0)
            packer.add(LIGHT_COLOR, 0x7FFF)
        for joint, root in roots:
            for op, value in root:
                if op == lists.MTX_LOAD_4x3:
                    places.append((joint, packer.add(op, *[0] * 12)))
                elif op == lists.TEXIMAGE and isinstance(value, lists.Shown):
                    at = packer.add(op, 0, whole=2)
                    packer.add(lists.PLTT, 0)
                    textures.append((at, pictures.add(value.own), value.own[0].sampler >> 16 & 15))
                elif isinstance(value, bones.Colours):
                    tints.append((packer.add(op, value.words[0]), colours.setdefault(value.words, len(colours))))
                else:
                    packer.add(op, *value)
        if len(packer.words) > WORDS_MAX or len(places) > ROOTS_MAX or len(textures) > 255:
            raise BakeError(f'{self.name}: {len(packer.words)} words, {len(places)} matrices, {len(textures)} textures, {len(tints)} colours')
        return packer.words, places, textures, tints, light


def bake(fighters):
    """The file, and the program's table of it."""
    out, rows = bytearray(), []
    for f in sorted(fighters, key=lambda f: f.key):
        rows.append(f'    {{ 0x{f.key:02x}u, {len(f.words)}u, {len(f.data)}u, {len(out)}u }}, /* {f.name} */')
        out += f.data
    return bytes(out), '\n'.join(['/* Made by generate_fighter_bones.py: an NDSBonesRow a fighter. */',
                                  ' \\\n'.join(['#define NDS_FIGHTER_BONES_ROWS', *rows]), ''])


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--rows', type=Path, required=True, help='the header with the table of the spans')
    parser.add_argument('--contents', default='', help='the added fighters of this build, by name')
    parser.add_argument('--generated', type=Path)
    parser.add_argument('--export-root', type=Path)
    args = parser.parse_args()
    # The twelve have bones; Metal Mario, Giant Donkey Kong, the polygons and Master Hand
    # none (dFTParamSkeletonColAnimIDs), nor has Mr. Game & Watch. Meta Knight's are the pink
    # ball of Jigglypuff, whom he is built from: that looks like a fault, so his body it is.
    baked = [Baked(kind, source.Fighter(kind)) for kind in range(12)]
    for name in (n for n in args.contents.split() if n != 'metaknight'):
        fighter = source.Fighter(source.SELECT_BASE, args.export_root, args.generated, name, 0)
        if bones.tables(fighter):
            baked.append(Baked(source.SELECT_BASE + p4_contents.row_of(name)['id'], fighter))
    data, table = bake(baked)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(data)
    args.rows.write_text(table, encoding='utf-8', newline='\n')
    for f in baked:
        print(f'BONES {f.name}: {"+".join(map(str, f.triangles))} triangles, {"+".join(map(str, f.words))} words, '
              f'{f.texel_bytes} texel bytes, {len(f.data)} bytes')
    print(f'BONES {len(baked)} fighters, {len(data)} bytes')


if __name__ == '__main__':
    main()
