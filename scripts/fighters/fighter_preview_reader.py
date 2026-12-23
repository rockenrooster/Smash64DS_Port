"""nitro:/fighters/previews.bin as src/nds/nds_fighter_preview.c reads it:
what a fighter's list becomes on the DS, for the tests of
generate_fighter_previews.py."""
import struct

import fighter_preview_lists as lists
import generate_fighter_previews as bake

FIELDS = ('kind corner costumes ids pictures shades palettes stride attributes script0 script1 clip0 clip1 costume_rows '
          'pool textures shade_sites shines faces clip_bytes0 clip_bytes1 pointers clip_id0 clip_id1 face_joints '
          'face_materials face_counts face_ids list_words')


class File:
    def __init__(self, data):
        self.data = data
        magic, version, count, self.texel_bytes = bake.HEADER.unpack_from(data, 0)
        assert (magic, version) == (bake.MAGIC, bake.VERSION)
        rows = [bake.ROW.unpack_from(data, bake.HEADER.size + bake.ROW.size * i) for i in range(count)]
        self.rows = {r[0]: r for r in rows}
        at = bake.HEADER.size + bake.ROW.size * count
        self.heads = [struct.unpack_from(f'<{bake.HEAD_WORDS}I', data, at + 4 * bake.HEAD_WORDS * c) for c in range(3)]
        self.vram = bytearray(self.texel_bytes)
        for kind, _, offset, size, texels, place in rows:
            self.vram[place:place + texels] = data[offset + size:offset + size + texels]

    def fighter(self, kind):
        _, _, offset, size, _, _ = self.rows[kind]
        return Span(self, self.data[offset:offset + size])


class Span:
    def __init__(self, file, data):
        self.file, self.data = file, data
        v = bake.SPAN.unpack_from(data, 0)
        self.kind, self.corner, self.costumes = v[:3]
        self.ids = v[3:3 + self.costumes]
        self.pictures, self.shades, self.palettes, self.stride = v[11:15]
        (self.attributes, script0, script1, clip0, clip1, self.costume_rows, self.pool, self.textures, self.shade_sites,
         self.shines, self.faces, size0, size1, self.pointers) = v[15:29]
        self.scripts, self.clips = (script0, script1), ((clip0, size0, v[29]), (clip1, size1, v[30]))
        self.face_joints, self.face_materials, self.face_counts = v[31:33], v[33:35], v[35:37]
        self.face_ids = v[37:45], v[45:53]
        self.list_words = v[53]

    def u16(self, at, count=1):
        v = struct.unpack_from(f'<{count}H', self.data, at)
        return v if count > 1 else v[0]

    def u32(self, at):
        return struct.unpack_from('<I', self.data, at)[0]

    def costume(self, c):
        """(TEXIMAGE_PARAMs, shades, palette rows of the pictures, the slot's
        palettes) of a costume."""
        at = self.costume_rows + c * self.stride
        images = struct.unpack_from(f'<{self.pictures}I', self.data, at)
        at += 4 * self.pictures
        shades = struct.unpack_from(f'<{self.shades}I', self.data, at)
        at += 4 * self.shades
        rows = self.data[at:at + self.pictures]
        pool = self.data[at + self.pictures:at + self.pictures + self.palettes]
        colours = [struct.unpack_from('<16H', self.data, self.pool + 32 * p) for p in pool]
        return images, shades, rows, colours

    def root(self, at, c, face=(None, None)):
        """The commands of a root in costume `c`, `face` the number each
        texture part's material holds (None: the costume's own picture)."""
        words_at, count, texture, shade, shine, textures, shades, shines, _ = bake.ROOT.unpack_from(self.data, at)
        words = list(struct.unpack_from(f'<{count}I', self.data, words_at))
        images, shade_words, rows, colours = self.costume(c)
        for i in range(texture, texture + textures):
            word, picture = self.u16(self.textures + 4 * i, 2)
            if picture & bake.FACE_SITE:
                row = self.u16(self.faces + 20 * (picture & ~bake.FACE_SITE), 10)
                ids, number = self.face_ids[row[0]], face[row[0]]
                known = number is not None and number in ids[:self.face_counts[row[0]]]
                picture = row[1 + (1 + ids.index(number) if known else 0)]
            words[word], words[word + 1] = images[picture], rows[picture]
        for i in range(shade, shade + shades):
            word, n = self.u16(self.shade_sites + 4 * i, 2)
            words[word] = shade_words[n]
        turning = {}
        for i in range(shine, shine + shines):
            word, s, t, _ = self.u16(self.shines + 8 * i, 4)
            turning[word] = s, t
        out, last = [], None
        for at, op, values in decode(words):
            if op == lists.TEXIMAGE:
                last = values[0]
                if last & 0xFFFF == 0 and last == 0:
                    out.append((op, (0,)))
            elif op == lists.PLTT:
                out.append((lists.TEXIMAGE, self.texture(last, values[0], colours)))
            elif op == lists.MTX_LOAD_4x3:
                out.append((op, turning[at] if at in turning else 'world'))
            else:
                out.append((op, values))
        return out

    def texture(self, word, row, colours):
        """(width, height, sampler bits, texels)."""
        width, height, form, at = 8 << (word >> 20 & 7), 8 << (word >> 23 & 7), word >> 26 & 7, (word & 0xFFFF) << 3
        vram, count = self.file.vram, width * height
        if form == bake.FMT_16:
            indices = [v for b in vram[at:at + count // 2] for v in (b & 15, b >> 4)]
        else:
            indices = list(vram[at:at + count])
        palette = [c for p in colours[row:row + (1 if form == bake.FMT_16 else 16)] for c in p]
        clear = word & bake.COLOUR0_CLEAR
        return width, height, word & 0xC00F0000, tuple(0 if clear and i == 0 else palette[i] | bake.OPAQUE for i in indices)


def decode(words):
    """(index of the first parameter, opcode, parameters) of packed commands."""
    at = 0
    while at < len(words):
        ops = [words[at] >> 8 * i & 0xFF for i in range(4)]
        at += 1
        for op in ops:
            if op:
                n = lists.PARAMETERS[op]
                yield at, op, tuple(words[at:at + n])
                at += n


def plain(commands, costume):
    """A root's commands as fighter_preview_lists has them, in one costume and
    in the reader's terms. `costume`: its place among the fighter's."""
    out = []
    for op, value in commands:
        if isinstance(value, lists.Shown):
            p = value.own[costume]
            size, texels = bake.image_of(p)
            out.append((op, (*size, p.sampler | (2 << 30 if p.shiny else 0), texels)))
        elif isinstance(value, lists.Shade):
            out.append((op, (value.words[costume],)))
        elif isinstance(value, lists.Shine):
            out.append((op, value.scale))
        else:
            out.append((op, value))
    return out
