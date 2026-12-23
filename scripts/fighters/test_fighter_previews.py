"""The character select's baked fighters. Every list of the file, read back as
the DS reads it, is the source's in all costumes and faces; and the runtime's
own memory (src/nds/nds_fighter_preview.c, compiled here) against a slow card:
who is read first, who makes room, and that nobody on the screen does."""
import math
import re
import struct
import subprocess
import sys
from pathlib import Path

import pytest

REPO = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(REPO / 'scripts/menus'), str(REPO / 'scripts/stages')]
import fighter_preview_lists as lists
import fighter_preview_reader as reader
import fighter_preview_source as source
import generate_fighter_previews as bake
from source_test_helpers import braced, function
from test_stage_previews import TEXTURE_MEMORY, compiled

RUNTIME = (REPO / 'src/nds/nds_fighter_preview.c').read_text(encoding='utf-8')
HEADER = (REPO / 'include/nds/nds_fighter_preview.h').read_text(encoding='utf-8')
CLIPS = [REPO / 'assets/animation/ftanim_stream_pack.bin']


@pytest.fixture(scope='module')
def baked():
    """(the source's cast as Baked, the file of them)."""
    clips = bake.Clips(CLIPS)
    fighters = [bake.Baked(REPO, source.Fighter(kind), clips) for kind in source.CAST]
    return fighters, bake.bake(fighters)


def fields(text, name):
    """A C struct's fields as one struct character each, pointers a word."""
    body = re.sub(r'/\*.*?\*/', '', braced(text, name, True), flags=re.S)
    bounds = {'NDS_FIGHTER_PREVIEW_COSTUMES': 8, 'NDS_FIGHTER_PREVIEW_FACES': bake.FACES_MAX + 1}
    out = []
    for line in body[body.index('{') + 1:body.rindex('}')].split(';'):
        found = re.match(r'(?:const )?(?:struct )?(\w+)\s+(.*)', line.strip(), re.S)
        for one in found[2].split(',') if found else ():
            sizes = [bounds.get(n) or int(n) for n in re.findall(r'\[(\w+)\]', one)]
            out += ['I' if '*' in one else {'u8': 'B', 'u16': 'H', 'u32': 'I'}[found[1]]] * math.prod(sizes)
    return out


def expanded(layout):
    return [c for n, c in re.findall(r'(\d*)([A-Z])', layout.format) for _ in range(int(n or 1))]


def test_layouts():
    """The generator's structs are the runtime's, field by field."""
    assert fields(HEADER, r'typedef struct NDSFighterPreviewSpan$') == expanded(bake.SPAN)
    assert fields(RUNTIME, r'typedef struct NDSFighterPreviewHeader$') == expanded(bake.HEADER)
    assert fields(RUNTIME, r'typedef struct NDSFighterPreviewRow$') == expanded(bake.ROW)
    assert fields(RUNTIME, r'^struct NDSFighterPreviewRoot$') == expanded(bake.ROOT)
    value = {k: int(v, 0) for k, v in re.findall(r'^#define NDS_FIGHTER_PREVIEW_(\w+) (0x[0-9a-f]+|\d+)u?\b', RUNTIME, re.M)}
    assert (value['MAGIC'], value['VERSION'], value['HEAD_BYTES'], value['HEAD_WORDS'], value['LIST_WORDS'], value['TAIL_WORDS'],
            value['PALETTES'], value['FACES'], value['FACE_SITE']) == (
        bake.MAGIC, bake.VERSION, bake.HEAD_MAX, bake.HEAD_WORDS, bake.LIST_WORDS_MAX, bake.TAIL_WORDS,
        bake.PALETTES_MAX, bake.FACES_MAX + 1, bake.FACE_SITE)
    corners = re.findall(r'NDS_FIGHTER_PREVIEW_CORNER_(\w+)[,\s]', braced(RUNTIME, r'^enum$'))
    assert [getattr(lists, f'CORNER_{c}') for c in corners] == [0, 1, 2]


def words(commands):
    """Parameters as the file's unsigned words."""
    return [(op, tuple(v & 0xFFFFFFFF if isinstance(v, int) else v for v in value)
             if isinstance(value, tuple) and op != lists.TEXIMAGE else value) for op, value in commands]


def test_every_list_reads_back(baked):
    """Each root in every costume and with every face: its commands, texels
    and colours."""
    fighters, data = baked
    file = reader.File(data)
    for b in fighters:
        span = file.fighter(b.kind)
        ids = b.fighter.texture_ids()
        assert span.ids == tuple(b.fighter.costumes) and span.list_words == b.list_words()
        for root in b.roots:
            faces = [(None, None)]
            if root.part != 'access':
                faces += [(i, None) for i in ids[0]] + [(None, i) for i in ids[1]]
            for c in range(len(span.ids)):
                for face in faces:
                    want = [(op, lists.Shown(dict(v.faces)[face[v.part]]) if isinstance(v, lists.Shown) and v.part is not None
                             and face[v.part] is not None else v) for op, v in root.commands]
                    got = span.root(b.root_at[root.joint, root.part], c, face)
                    assert words(got) == words(reader.plain(want, c)), (b.name, root.joint, root.part, c, face)


def test_first_look(baked):
    """The lists a new fighter's joints get from the span are those he is to
    show first: his joints' own, then the parts ftManagerInitFighter sets
    (a joint with a list has part 0 on, one without has none)."""
    fighters, data = baked
    file = reader.File(data)
    for b in fighters:
        span, lay = file.fighter(b.kind), b.fighter.layout
        tables = span.u32(span.attributes + lay['FTAttributes.commonparts_container'])
        rows = span.u32(tables + b.fighter.detail * lay['sizeof(FTCommonPart)'] + lay['FTCommonPart.dobjdesc'])
        parts = span.u32(span.attributes + lay['FTAttributes.modelparts_container'])
        place = {at: root for root, at in b.root_at.items()}
        shown, set_first = {}, source.FIRST_PARTS.get(b.fighter.parent, {})
        wanted = set(b.fighter.selected())
        for i in range(b.fighter.joint_tree(b.fighter.detail)[1]):
            joint, dl = i + source.JOINT_COMMON_START, span.u32(rows + bake.DOBJ_DESC * i + 4)
            part = set_first.get(joint, 0 if dl else -1)
            if part != (0 if dl else -1):
                dl = 0 if part == -1 else span.u32(span.u32(parts + 4 * i) + (2 * part + b.fighter.detail) *
                                                   lay['sizeof(FTModelPart)'] + lay['FTModelPart.dl'])
            if i in wanted and dl and dl != b.nothing:
                shown[joint] = place[dl]
        first = {}
        for joint, part, _ in b.fighter.draws():
            if part != 'access' and joint - source.JOINT_COMMON_START in wanted:
                first.setdefault(joint, (joint, part))
        assert shown == {j: r for j, r in first.items() if r in b.root_at and r[1] != -1}, b.name


def test_pointers_stay_in_their_span(baked):
    """What the loader turns into addresses are offsets of the span, each word
    named once."""
    fighters, data = baked
    file = reader.File(data)
    for b in fighters:
        span = file.fighter(b.kind)
        count = span.u16(span.pointers)
        places = [span.u16(span.pointers + 2 * i) for i in range(1, count + 1)]
        assert len(set(places)) == count and places == sorted(places)
        assert all(0 < span.u32(4 * p) < span.pointers for p in places if 4 * p != 4 * (struct.calcsize('<H2B8B4H') // 4 + 13))


def test_texture_memory_is_shared_out(baked):
    """Every fighter's textures lie in his own place in one of the two banks,
    whole lines."""
    _, data = baked
    file = reader.File(data)
    at = 0
    for kind, _, offset, size, texels, place in file.rows.values():
        assert offset % bake.SECTOR == 0 and size % 32 == 0 and texels % 32 == 0
        assert place == at or (place > at and place % bake.BANK_BYTES == 0)
        assert place // bake.BANK_BYTES == (place + texels - 1) // bake.BANK_BYTES
        at = place + texels
        span = file.fighter(kind)
        for c in range(len(span.ids)):
            for word in span.costume(c)[0]:
                first = (word & 0xFFFF) << 3
                count = (8 << (word >> 20 & 7)) * (8 << (word >> 23 & 7)) >> (1 if word >> 26 & 7 == bake.FMT_16 else 0)
                assert place <= first and first + count <= place + texels
    assert at == file.texel_bytes <= bake.VRAM_BYTES


LIGHT = '''
#include <math.h>
#include <stdint.h>
#include <stdio.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32; typedef int64_t s64; typedef uint64_t u64;
#define RGB15(r, g, b) ((r) | ((g) << 5) | ((b) << 10))
/* The DS's own units (nds_hwmath_unit.h). */
static u32 ndsHwMathSqrt64(u64 v) { return (u32)sqrtl((long double)v); }
static s32 ndsHwMathDiv64(s64 a, s32 b) { return (s32)(a / b); }
/* The two words the reflection reads of its structs. */
typedef struct { const u32 *words; u16 count; u16 texture; u16 shade; u16 shine; u8 textures; u8 shades; u8 shines; u8 pad; } NDSFighterPreviewRoot;
typedef struct { u16 word; u16 scale[2]; u16 pad; } NDSFighterPreviewShine;
typedef struct { const NDSFighterPreviewShine *shines; } NDSFighterPreviewSpan;
/* FUNCTIONS */
int main(void)
{
    static const NDSFighterPreviewShine shine[2] = { { 14u, { 3008u, 2624u }, 0u }, { 27u, { 65535u, 1023u }, 0u } };
    const NDSFighterPreviewSpan span = { shine };
    const NDSFighterPreviewRoot root = { .shine = 0u, .shines = 2u };
    u32 seed = 3u, n, i, bad = 0u;

    for (n = 0u; n < 40000u; n++)
    {
        const u32 shade = (seed = seed * 1664525u + 1013904223u) & 0xffffu ? seed & 0x7fff7fffu : 0u;
        const u32 tint = (seed = seed * 1664525u + 1013904223u) ^ (seed >> 13);

        bad += ndsFighterPreviewTint(shade, tint) != ((u32)ndsRendererHardwareModulatePackedColor((u16)shade, tint) |
                                                      ((u32)ndsRendererHardwareModulatePackedColor((u16)(shade >> 16), tint) << 16));
    }
    printf("%u\\n", bad);
    for (n = 0u; n < 200u; n++)
    {
        s32 words[48] = { 0 };

        for (i = 0u; i < 9u; i++) { seed = seed * 1664525u + 1013904223u; words[1u + i] = (s32)((seed >> 8) % 12001u) - 6000; }
        ndsFighterPreviewReflect(&span, &root, (u32 *)&words[1]);
        for (i = 0u; i < 9u; i++) printf("%d ", (int)words[1u + i]);
        for (i = 0u; i < 9u; i++) printf("%d ", (int)words[14u + i]);
        for (i = 0u; i < 9u; i++) printf("%d ", (int)words[27u + i]);
        printf("\\n");
    }
    return 0;
}
'''


def test_tint_and_reflection(tmp_path):
    """A tinted shade is what the renderer makes of that colour, and a
    reflection's matrix has the joint's axes in the order in which the renderer
    looks them up when a camera sets none (its reset_look_at)."""
    renderer = (REPO / 'src/nds/nds_renderer_textures_effects.c').read_text(encoding='utf-8')
    adapter = (REPO / 'src/port/renderer_adapter_matrix.c').read_text(encoding='utf-8')
    functions = [function(renderer, 'ndsRendererHardwareModulatePackedColor'),
                 *(function(RUNTIME, f'ndsFighterPreview{n}') for n in ('Tint', 'Reflect'))]
    program = compiled(tmp_path, 'light', LIGHT.replace('/* FUNCTIONS */', '\n'.join(functions)))
    ran = subprocess.run([str(program)], capture_output=True, text=True)
    tints, *lines = ran.stdout.splitlines()
    assert ran.returncode == 0 and tints == '0' and len(lines) == 200
    reset = braced(adapter, r'static const LookAt reset_look_at', True)
    looks = [tuple(map(int, d.split(','))) for d in re.findall(r'\.dir = \{([-\d, ]+)\}', reset)]
    assert len(looks) == 2 and all(sorted(d) == [0, 0, 127] for d in looks)
    for line in lines:
        v = list(map(int, line.split()))
        joint = [v[0:3], v[3:6], v[6:9]]
        for matrix, scales in ((v[9:18], (3008, 2624)), (v[18:27], (65535, 1023))):
            for axis, (look, scale) in enumerate(zip(looks, scales)):
                along = [sum(c * d for c, d in zip(row, look)) for row in joint]
                size = math.hypot(*along) or 1.0
                want = [32767 * c / size * scale * 2 ** 18 / (511 * 32767) for c in along]
                got = [matrix[3 * k + axis] for k in range(3)]
                assert all(abs(a - b) <= 2 + scale * 512 / 20000 for a, b in zip(want, got)), (want, got)
            assert [matrix[3 * k + 2] for k in range(3)] == [0, 0, 0]


COMPOSE = '''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32;
#define TRUE 1
#define FALSE 0
#define GL_MODELVIEW 2
#define GL_TEXTURE 3
#define NDS_FIGHTER_PREVIEW_COSTUMES 8u
/* DEFINES */
/* STRUCTS */
typedef struct FTStruct { int unused; } FTStruct;
typedef struct NDSFighterPreviewSlot
{
    u8 row, costume, side, root_count; u16 words; u32 texels;
    const NDSFighterPreviewRoot *roots[NDS_FIGHTER_PREVIEW_ROOTS];
    u32 *matrices[NDS_FIGHTER_PREVIEW_ROOTS];
} NDSFighterPreviewSlot;
static struct { const u32 *heads; const NDSFighterPreviewRow *rows; NDSFighterPreviewSlot slots[1]; } sPreviews;
static NDSFighterPreviewRow row;
static u32 list[NDS_FIGHTER_PREVIEW_LIST_WORDS], head[4u * NDS_FIGHTER_PREVIEW_HEAD_WORDS];
static u32 *ndsFighterPreviewList(u32 i) { return list + i; }
static const u8 *ndsFighterPreviewCostume(const NDSFighterPreviewSpan *span, u32 costume)
{ (void)span; (void)costume; return (const u8 *)head; }
static u32 ndsFighterPreviewFace(const NDSFighterPreviewSpan *span, const FTStruct *fp, u32 part)
{ (void)span; (void)fp; (void)part; return 0u; }
/* FUNCTIONS */
int main(int argc, char **argv)
{
    static u32 words[1u << 16];
    static NDSFighterPreviewRoot roots[NDS_FIGHTER_PREVIEW_ROOTS];
    NDSFighterPreviewSpan span;
    FILE *f = fopen(argv[1], "rb");
    u32 at = 1u, i;

    if ((argc != 2) || (f == NULL) || (fread(words, 4, 1u << 16, f) == 0u)) return 1;
    memset(&span, 0, sizeof(span));
    sPreviews.heads = head; sPreviews.rows = &row;
    sPreviews.slots[0].root_count = (u8)words[0];
    for (i = 0u; i < words[0]; i++)
    {
        roots[i].count = (u16)words[at]; roots[i].words = &words[at + 1u];
        sPreviews.slots[0].roots[i] = &roots[i];
        at += words[at] + 1u;
    }
    if (ndsFighterPreviewCompose(0u, &span, NULL) == FALSE) return 2;
    for (i = NDS_FIGHTER_PREVIEW_HEAD_WORDS; i < sPreviews.slots[0].words; i++) printf("%u ", (unsigned)list[i]);
    return 0;
}
'''


def test_a_list_gives_the_texture_matrix_back(baked, tmp_path):
    """Behind a fighter's last root the texture matrix is the identity, which
    every other textured list of the game takes it for: a stage's trusts it for
    a whole match. His own roots leave a reflection's behind."""
    fighters, data = baked
    file, engine = reader.File(data), (REPO / 'include/nds/nds_gx_stream.h').read_text(encoding='utf-8')
    text = COMPOSE.replace('/* DEFINES */', ''.join(
        re.findall(r'^#define NDS_GX_CMD_MTX_\w+ .*\n', engine, re.M) +
        re.findall(r'^#define NDS_FIGHTER_PREVIEW_\w+ [^\\\s]+.*\n', RUNTIME, re.M)))
    text = text.replace('/* STRUCTS */', '\n'.join(
        [f'typedef struct NDSFighterPreview{n} NDSFighterPreview{n};' for n in ('Root', 'Site', 'Shine', 'Face')] +
        [braced(RUNTIME, r'typedef struct NDSFighterPreviewRow$', True)] +
        [braced(RUNTIME, rf'^struct NDSFighterPreview{n}$', True) for n in ('Root', 'Site', 'Shine', 'Face')] +
        [braced(HEADER, r'typedef struct NDSFighterPreviewSpan$', True)]))
    program = compiled(tmp_path, 'compose', text.replace('/* FUNCTIONS */', function(RUNTIME, 'ndsFighterPreviewCompose')))

    def left(commands):
        """The matrix mode and the texture matrix behind them."""
        mode, texture = lists.MODE_VECTOR, 'identity'
        for op, values in commands:
            if op == lists.MTX_MODE:
                mode = values[0]
            elif op in (lists.MTX_IDENTITY, lists.MTX_LOAD_4x3) and mode == lists.MODE_TEXTURE:
                texture = 'identity' if op == lists.MTX_IDENTITY else 'a reflection'
        return mode, texture

    reflecting = set()
    for b in fighters:
        span = file.fighter(b.kind)
        roots = {}
        for joint, part in b.root_at:
            if part != 'access':
                at, count = bake.ROOT.unpack_from(span.data, b.root_at[joint, part])[:2]
                roots.setdefault(joint, struct.unpack_from(f'<{count}I', span.data, at))
        (tmp_path / 'roots.bin').write_bytes(b''.join(struct.pack(f'<{len(r)}I', *r) for r in (
            (len(roots),), *((len(w), *w) for w in roots.values()))))
        ran = subprocess.run([str(program), str(tmp_path / 'roots.bin')], capture_output=True, text=True)
        assert ran.returncode == 0, b.name
        commands = [c[1:] for c in reader.decode(list(map(int, ran.stdout.split())))]
        assert left(commands) == (lists.MODE_VECTOR, 'identity'), b.name
        if left(c[1:] for w in roots.values() for c in reader.decode(w))[1] != 'identity':
            reflecting.add(b.name)
    assert any('ink' in name for name in reflecting), reflecting


LEAVE = '''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32;
#define TRUE 1
#define FALSE 0
#define NDS_FIGHTER_PREVIEW_SLOTS 4u
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\\n", __LINE__, #x); exit(1); } } while (0)
/* TEXTURE MEMORY */
/* DEFINES */
/* STRUCTS */
typedef struct NDSFighterPreviewSlot { u8 row; u16 words; u32 texels; } NDSFighterPreviewSlot;
static struct { const NDSFighterPreviewRow *rows; NDSFighterPreviewSlot slots[NDS_FIGHTER_PREVIEW_SLOTS]; u8 drawn; } sPreviews;
static u8 own[sizeof(vram)];
static u32 waited;
static void swiWaitForVBlank(void) { vcount = 192u + (waited++ % 7u); }
/* FUNCTIONS */
int main(int argc, char **argv)
{
    static u8 head[NDS_FIGHTER_PREVIEW_HEAD_BYTES];
    FILE *f = fopen(argv[1], "rb");
    u32 n, i, k, count, moved = 0u, seed = 7u;

    (void)argc;
    CHECK((f != NULL) && (fread(head, 1, sizeof(head), f) == sizeof(head)));
    count = ((const NDSFighterPreviewHeader *)(const void *)head)->rows;
    sPreviews.rows = (const NDSFighterPreviewRow *)(const void *)(head + sizeof(NDSFighterPreviewHeader));
    for (n = 0u; n < sizeof(vram); n++) own[n] = (u8)((n * 31u) ^ (n >> 9));
    on_screen = sPreviews.drawn = TRUE;
    for (n = 0u; n < 20000u; n++)
    {
        memcpy(vram, own, sizeof(vram)); waited = 0u; vcount = n % 263u;
        for (i = 0u; i < NDS_FIGHTER_PREVIEW_SLOTS; i++)
        {
            seed = seed * 1664525u + 1013904223u;
            /* Every other time all from the end of the file, where bank B is. */
            k = (seed >> 9) % ((n & 1u) ? count : 8u);
            k = (n & 1u) ? k : (count - 1u - k);
            sPreviews.slots[i].row = ((seed >> 28) < 3u) ? NDS_FIGHTER_PREVIEW_NONE : (u8)k;
            sPreviews.slots[i].words = 1u;
            sPreviews.slots[i].texels = (sPreviews.slots[i].row == NDS_FIGHTER_PREVIEW_NONE) ? 0u : sPreviews.rows[k].texel_place;
        }
        ndsFighterPreviewLeave();
        /* Four of the largest: 52 KB, 15 KB or more a retrace. */
        CHECK((banks_away == 0u) && (waited <= 5u));
        for (i = 0u; i < NDS_FIGHTER_PREVIEW_SLOTS; i++)
        {
            const NDSFighterPreviewSlot *const s = &sPreviews.slots[i];
            const NDSFighterPreviewRow *const r = &sPreviews.rows[s->row];

            if (s->row == NDS_FIGHTER_PREVIEW_NONE) continue;
            /* All in bank A, whole, and the list made again where he moved. */
            CHECK((s->texels + r->texel_bytes) <= NDS_FIGHTER_PREVIEW_BANK_BYTES);
            CHECK(memcmp(vram + s->texels, own + r->texel_place, r->texel_bytes) == 0);
            CHECK((s->words == 0u) == (s->texels != r->texel_place));
            moved += (s->words == 0u);
        }
    }
    printf("%u moved", moved);
    return (moved > 1000u) ? 0 : 2;
}
'''


def test_the_last_frame_leaves_bank_b(tmp_path):
    """Whoever is shown when the select is left: his texels are in bank A for
    the frame that is held (the platform's side: test_stage_previews.py)."""
    text = LEAVE.replace('/* TEXTURE MEMORY */', TEXTURE_MEMORY)
    text = text.replace('/* DEFINES */', ''.join(re.findall(r'^#define NDS_FIGHTER_PREVIEW_\w+ \S+.*\n', RUNTIME, re.M)))
    text = text.replace('/* STRUCTS */', '\n'.join(braced(RUNTIME, rf'typedef struct NDSFighterPreview{n}$', True) for n in ('Header', 'Row')))
    program = compiled(tmp_path, 'leave', text.replace('/* FUNCTIONS */', function(RUNTIME, 'ndsFighterPreviewLeave')))
    (tmp_path / 'head.bin').write_bytes(roster_head(at=0))
    ran = subprocess.run([str(program), str(tmp_path / 'head.bin')], capture_output=True, text=True)
    assert ran.returncode == 0, ran.stdout[-2000:]


def roster_head(at):
    """The file's first read for as many fighters as the whole roster has, with
    texels as large as the largest have."""
    rows, place = [], 0
    for i in range(32):
        size, texels = (43072, 13184) if i % 5 == 0 else (9600 + 1024 * i, 2560 + 224 * i)
        if place // bake.BANK_BYTES != (place + texels - 1) // bake.BANK_BYTES:
            place += -place % bake.BANK_BYTES
        rows.append(bake.ROW.pack(i if i < 12 else 53 + i, 0, at, size & ~31, texels & ~31, place))
        at, place = at + size + texels + 511 & ~511, place + (texels & ~31)
    assert place <= bake.VRAM_BYTES
    head = bake.HEADER.pack(bake.MAGIC, bake.VERSION, len(rows), place) + b''.join(rows)
    return head + bytes(bake.HEAD_MAX - len(head))


MEMORY = '''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32;
#define TRUE 1
#define FALSE 0
#define NDS_FIGHTER_PREVIEW_SLOTS 4u
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\\n", __LINE__, #x); exit(1); } } while (0)
typedef struct NDSFighterPreviewSpan { u8 byte; } NDSFighterPreviewSpan;
typedef struct NdsRelocAssetStream { int unused; } NdsRelocAssetStream;
typedef struct NdsCardRead { u32 left; u32 offset; u8 *to; int polls; int broken; } NdsCardRead;
typedef struct NDSFighterPreviewSlot { u8 row; u8 want; u16 words; } NDSFighterPreviewSlot;
/* TEXTURE MEMORY */
/* DEFINES */
/* STRUCTS */
static struct
{
    NdsCardRead read;
    NdsRelocAssetStream file;
    const NDSFighterPreviewRow *rows;
    u32 row_count;
    struct { u8 *memory; u32 bytes; } ranges[NDS_FIGHTER_PREVIEW_RANGES];
    NDSFighterPreviewKept kept[NDS_FIGHTER_PREVIEW_ROWS];
    NDSFighterPreviewSlot slots[NDS_FIGHTER_PREVIEW_SLOTS];
    u8 reading;
    u8 given_up;
    u8 drawn;
    u8 open;
} sPreviews;
static u32 gNdsFighterPreviewReads, gNdsFighterPreviewFails, gNdsFighterPreviewLentBytes;
static u32 fails_at = 0xffffffffu;

/* The card: a part of 16 KB takes `slow` looks at it, and a read lands only
 * where it was asked to. */
static int slow = 1;
static void ndsCardReadStart(NdsCardRead *read, NdsRelocAssetStream *file, u32 offset, void *to, u32 bytes, u32 urgent)
{
    (void)file;
    CHECK(urgent == 0u);
    CHECK((read->polls == 0) && !((uintptr_t)to & 31u) && !(bytes & 31u));
    read->left = bytes; read->offset = offset; read->to = to; read->broken = (offset == fails_at);
}
static s32 ndsCardReadPoll(NdsCardRead *read)
{
    if (read->polls != 0)
    {
        if (--read->polls != 0) return 0;
        if (read->broken) { read->left = 0u; return -1; }
    }
    if (read->left != 0u)
    {
        const u32 part = (read->left < 16384u) ? read->left : 16384u;

        memset(read->to, (int)(read->offset >> 9) & 0xff, part);
        read->to += part; read->left -= part; read->polls = slow;
        return 0;
    }
    return 1;
}
static void ndsFighterPreviewLink(NDSFighterPreviewSpan *span) { (void)span; }
/* FUNCTIONS */

static u32 seed = 1u;
static u32 any(u32 n) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) % n; }

static void look(void)
{
    u32 i, k, r;

    for (i = 0u; i < sPreviews.row_count; i++)
    {
        const u8 *const a = (const u8 *)sPreviews.kept[i].span;
        u32 inside = 0u;

        CHECK(sPreviews.kept[i].placed <= sPreviews.rows[i].texel_bytes);
        if (a == NULL) { CHECK(!sPreviews.kept[i].ready); continue; }
        for (r = 0u; r < NDS_FIGHTER_PREVIEW_RANGES; r++)
            inside += (a >= sPreviews.ranges[r].memory) && ((a + sPreviews.kept[i].bytes) <= (sPreviews.ranges[r].memory + sPreviews.ranges[r].bytes));
        CHECK(inside == 1u);
        CHECK(sPreviews.kept[i].ready || (sPreviews.reading == i));
        /* What is ready is whole: nothing was read over it, and his texels are in their place. */
        if (sPreviews.kept[i].ready)
        {
            for (k = 0u; k < sPreviews.rows[i].data_bytes; k += 512u) CHECK(a[k] == ((sPreviews.rows[i].offset >> 9) & 0xffu));
            for (k = 0u; k < sPreviews.rows[i].texel_bytes; k += 32u) CHECK(vram[sPreviews.rows[i].texel_place + k] == ((sPreviews.rows[i].offset >> 9) & 0xffu));
        }
        for (k = 0u; k < i; k++)
        {
            const u8 *const b = (const u8 *)sPreviews.kept[k].span;

            CHECK((b == NULL) || ((a + sPreviews.kept[i].bytes) <= b) || ((b + sPreviews.kept[k].bytes) <= a));
        }
    }
}

int main(int argc, char **argv)
{
    static union { u8 bytes[NDS_FIGHTER_PREVIEW_HEAD_BYTES]; NDSFighterPreviewHeader header; } head;
    static u8 memory[1u << 20];
    FILE *f = fopen(argv[1], "rb");
    const u32 lent[4] = { (u32)atoi(argv[2]), (u32)atoi(argv[3]), (u32)atoi(argv[4]), (u32)atoi(argv[5]) };
    u32 at = 5u, i, n, waited = 0u, cursor = 0u, total = 0u;

    (void)argc;
    CHECK((f != NULL) && (fread(head.bytes, 1, sizeof(head.bytes), f) == sizeof(head.bytes)));
    sPreviews.rows = (const NDSFighterPreviewRow *)(const void *)(&head.header + 1);
    sPreviews.row_count = head.header.rows;
    sPreviews.reading = NDS_FIGHTER_PREVIEW_NONE;
    for (i = 0u; i < NDS_FIGHTER_PREVIEW_ROWS; i++) sPreviews.kept[i].steps = 255u;
    for (i = 0u; i < NDS_FIGHTER_PREVIEW_SLOTS; i++) sPreviews.slots[i].row = sPreviews.slots[i].want = NDS_FIGHTER_PREVIEW_NONE;
    /* No archive, or no memory lent: nothing is read. */
    for (i = 0u; i < 2u; i++)
    {
        ndsFighterPreviewWant(0u, 0);
        ndsFighterPreviewService();
        CHECK(sPreviews.reading == NDS_FIGHTER_PREVIEW_NONE);
        CHECK(ndsFighterPreviewIsAwaited() == (s32)sPreviews.open);
        ndsFighterPreviewWant(0u, -1);
        CHECK((sPreviews.slots[0].want == NDS_FIGHTER_PREVIEW_NONE) && !ndsFighterPreviewIsAwaited());
        sPreviews.open = TRUE;
    }
    for (i = 0u; i < 4u; i++) { ndsFighterPreviewLend(memory + at, lent[i]); at += lent[i] + 40u; total += lent[i]; }
    /* A wish starts its read at once, and he is awaited until he is there. */
    ndsFighterPreviewWant(0u, 1);
    CHECK((sPreviews.reading == 1u) && (sPreviews.read.polls != 0));
    for (i = 0u; ndsFighterPreviewIsAwaited(); i++) { CHECK(i < 100u); ndsFighterPreviewService(); }
    CHECK(sPreviews.kept[1].ready);
    ndsFighterPreviewWant(0u, -1);
    /* A card that does not give one fighter: him alone, and once. */
    fails_at = sPreviews.rows[3].offset;
    /* A hand over the grid, four slots, and a card of any speed. */
    for (n = 0u; n < 60000u; n++)
    {
        const u32 slot = any(4u);
        const NDSFighterPreviewSpan *shown[4];

        if ((n % 7u) == 0u) slow = 1 + (int)any(4u);
        if (any(12u) == 0u)
        {
            cursor = any(sPreviews.row_count);
            for (i = 0u; i < sPreviews.row_count; i++) ndsFighterPreviewSetSteps(sPreviews.rows[i].kind, (i > cursor) ? (i - cursor) : (cursor - i));
        }
        if (any(9u) == 0u) ndsFighterPreviewWant(slot, any(5u) ? (s32)sPreviews.rows[any(sPreviews.row_count)].kind : -1);
        if ((sPreviews.slots[slot].want != NDS_FIGHTER_PREVIEW_NONE) && sPreviews.kept[sPreviews.slots[slot].want].ready)
        {
            sPreviews.slots[slot].row = sPreviews.slots[slot].want;
            sPreviews.slots[slot].want = NDS_FIGHTER_PREVIEW_NONE;
        }
        else if (any(200u) == 0u) sPreviews.slots[slot].row = NDS_FIGHTER_PREVIEW_NONE;
        for (i = 0u; i < 4u; i++) shown[i] = (sPreviews.slots[i].row != NDS_FIGHTER_PREVIEW_NONE) ? sPreviews.kept[sPreviews.slots[i].row].span : NULL;
        on_screen = sPreviews.drawn = (u8)any(2u);
        vcount = any(263u);
        ndsFighterPreviewService();
        look();
        for (i = 0u; i < 4u; i++) CHECK((shown[i] == NULL) || ((sPreviews.kept[sPreviews.slots[i].row].span == shown[i]) && sPreviews.kept[sPreviews.slots[i].row].ready));
    }
    CHECK(sPreviews.kept[3].failed && (gNdsFighterPreviewFails == 1u) && ndsFighterPreviewHasFailed(sPreviews.rows[3].kind) && !ndsFighterPreviewIsReady(sPreviews.rows[3].kind));
    CHECK(ndsFighterPreviewHasFailed(64) && !ndsFighterPreviewIsReady(-1));
    /* A wanted one comes before all others, whatever is on its way: his own
     * parts and the two still in flight. */
    on_screen = sPreviews.drawn = TRUE; slow = 2;
    for (n = 0u; n < 400u; n++)
    {
        const u32 row = any(sPreviews.row_count);
        const u32 parts = (sPreviews.rows[row].data_bytes + sPreviews.rows[row].texel_bytes + 16383u) / 16384u;
        u32 looks = 0u;

        if (row == 3u) continue;
        for (i = 0u; i < 4u; i++) sPreviews.slots[i].row = sPreviews.slots[i].want = NDS_FIGHTER_PREVIEW_NONE;
        for (i = any(9u); i != 0u; i--) { vcount = 195u; ndsFighterPreviewService(); }
        ndsFighterPreviewWant(1u, sPreviews.rows[row].kind);
        while (!sPreviews.kept[row].ready) { vcount = 195u; ndsFighterPreviewService(); look(); CHECK(++looks < 100u); }
        CHECK(looks <= ((parts * 2u) + 4u));
        waited = (looks > waited) ? looks : waited;
    }
    /* At rest the nearest are there: as many as fit whatever the gaps. */
    for (i = 0u; i < 4u; i++) sPreviews.slots[i].row = sPreviews.slots[i].want = NDS_FIGHTER_PREVIEW_NONE;
    for (cursor = 0u; cursor < sPreviews.row_count; cursor += 5u)
    {
        u32 bytes = 0u, steps;

        for (i = 0u; i < sPreviews.row_count; i++) ndsFighterPreviewSetSteps(sPreviews.rows[i].kind, (i > cursor) ? (i - cursor) : (cursor - i));
        for (n = 0u; n < 4000u; n++) { vcount = 195u; ndsFighterPreviewService(); }
        look();
        for (steps = 0u; steps < sPreviews.row_count; steps++)
        {
            for (i = 0u; i < sPreviews.row_count; i++) if ((sPreviews.kept[i].steps == steps) && (i != 3u)) bytes += sPreviews.rows[i].data_bytes;
            if (bytes > ((total * 3u) / 5u)) break;
            for (i = 0u; i < sPreviews.row_count; i++) CHECK((sPreviews.kept[i].steps != steps) || (i == 3u) || sPreviews.kept[i].ready);
        }
    }
    for (i = 0u, n = 0u; i < sPreviews.row_count; i++) n += sPreviews.kept[i].ready;
    printf("ready %u of %u, longest wait %u looks\\n", n, sPreviews.row_count, waited);
    return 0;
}
'''


@pytest.mark.parametrize('lent', [(90496, 226944, 90112, 223904), (90496, 226944, 90112, 0), (90496, 60000, 0, 0)])
def test_memory_and_order(tmp_path, lent):
    """The select's memory as each of its screens lends it, and next to none."""
    names = ('RowOf', 'Lend', 'Take', 'IsHeld', 'MakeRoom', 'PlaceTexels', 'NextRow', 'Service', 'SetSteps', 'Want', 'IsReady', 'HasFailed',
             'IsAwaited')
    text = MEMORY.replace('/* TEXTURE MEMORY */', TEXTURE_MEMORY)
    text = text.replace('/* DEFINES */', ''.join(re.findall(r'^#define NDS_FIGHTER_PREVIEW_\w+ \S+.*\n', RUNTIME, re.M)))
    text = text.replace('/* STRUCTS */', '\n'.join(braced(RUNTIME, rf'typedef struct NDSFighterPreview{n}$', True)
                                                   for n in ('Header', 'Row', 'Kept')))
    text = text.replace('/* FUNCTIONS */', '\n'.join(function(RUNTIME, f'ndsFighterPreview{n}') for n in names))
    program = compiled(tmp_path, 'memory', text)
    (tmp_path / 'head.bin').write_bytes(roster_head(at=1024))
    ran = subprocess.run([str(program), str(tmp_path / 'head.bin'), *map(str, lent)], capture_output=True, text=True)
    assert ran.returncode == 0, ran.stdout[-2000:]
    print(ran.stdout.strip())


if __name__ == '__main__':
    raise SystemExit(pytest.main([__file__, '-q']))
