"""src/nds/nds_renderer_native_entry_parts.c on the host: which matrix, which
colour and which words a part's corners go out with.

A joint's corners (Palutena's wings, Kirby's trail, Mario's pipe) lie under two
matrices; they go out in runs, and each must meet the one its table names, and
the light in that one's space where the engine lights them. A group has one
colour in front only when all its corners have that one. A colour goes on the
light only where every channel is full or empty, and stays a plain one where the
light cannot shade it. A root goes out half as large
only when all of its corners fit the engine's 16 bits that way. The list that
stays (the Arwing's body) is written again when an image has moved, and only
then. And a tree of eight roots that has its words (the wings again) goes out as
them only when its parts are those, in their order: behind its own matrix each, and
in the memory it was lent."""
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/menus'))
from source_test_helpers import braced, function

PARTS = ROOT / 'src/nds/nds_renderer_native_entry_parts.c'
HEADER = ROOT / 'include/nds/nds_renderer.h'
NAMES = ('ndsRendererEntryPartTakes', 'ndsRendererEntryPartOneColor',
         'ndsRendererEntryPartPureColor', 'ndsRendererEntryPartUnshaded',
         'ndsRendererEntryPartHalves',
         'ndsRendererEntryPartJointCorners', 'ndsRendererEntryStillWords',
         'ndsRendererEntryStillStood',
         'ndsRendererEntryStillStamp', 'ndsRendererEntryStillWrite',
         'ndsRendererEntryStillName', 'ndsRendererEntryStillDraw',
         'ndsRendererEntryStillTree', 'ndsRendererEntryStillTreeEnd')

STUB = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32;
#define TRUE 1
#define FALSE 0
#define target(x) noinline
#define NDS_ENTRY_PART_JOINT_TAKES 1u
#define NDS_PART_PRIM_OWN 0x0001u
#define NDS_PART_ENV_OWN 0x0002u
#define NDS_PART_TEXTURED 0x0040u
#define NDS_PART_RAMP 0x0080u
#define NDS_PART_LIT 0x0200u
typedef struct { u16 first_vertex, triangle_count, matrix_override_first; u8 matrix_override_count; } NDSEntryEffectGroup;
typedef struct { u32 first_group, group_count; } NDSEntryEffectRoot;
typedef struct { int16_t x, y, z; } NDSEntryEffectPosition;
#define NDS_RENDERER_HW_WORLD_UNIT_SHIFT 8u
static u16 sNdsEntryCornerPosition[256]; static NDSEntryEffectPosition sNdsEntryEffectPositions[64];
typedef struct { u8 r, g, b, a; } NDSEntryEffectColor;
typedef struct { u8 root_index, first_group, group_count, joint, flags; } NDSEntryPart;
typedef struct { int unused; } NDSEntryPartDraw;
typedef struct { int unused; } NDSRendererMatrix20p12;
#define CORNERS 48u
static NDSEntryEffectGroup sNdsEntryEffectGroups[4];
static NDSEntryEffectRoot sNdsEntryEffectRoots[8];
static u16 sNdsEntryEffectMatrixOverrideCorner[64]; static u8 sNdsEntryEffectMatrixOverrideRoot[64];
static u16 sNdsEntryCornerColor[256]; static NDSEntryEffectColor sNdsEntryEffectColors[8];
typedef struct NDSEntryPartGroup { u32 poly_fmt; u16 first_vertex, flags; u8 corner_count, texture_slot; } NDSEntryPartGroup;
static NDSEntryPartGroup sNdsEntryPartGroups[4];
#define ndsRendererEntryPartGroups(part) (&sNdsEntryPartGroups[(part)->first_group])
/* The engine's stack level each corner met. */
static u32 level, met[256], drawn, foregrounds, restores;
static u32 *restored(void) { restores++; return &level; }
#define MATRIX_RESTORE (*restored())
static u32 light, lit_by[256], sNdsEntryPartJointLight[2] = { 0x3001u, 0x3002u };
#define GFX_LIGHT_VECTOR light
#define ndsRendererHardwareEnterProjectedForeground() (foregrounds++)
static void ndsRendererEntryPartGroupCorners(const NDSEntryPartGroup *group, u32 color)
{
    u32 i;
    assert(color == 7u && group->corner_count != 0u && group->first_vertex == 100u + drawn);
    for (i = 0u; i < group->corner_count; i++) { lit_by[drawn] = light; met[drawn++] = level; }
}
/* The list that stays. */
typedef struct { volatile u32 *at; u32 step; volatile u32 *limit; } NDSGxStream;
static u32 fifo[4096]; static NDSGxStream gNdsGxs = { fifo, 4u, 0 };
typedef struct { u32 texFormat, palette; } gl_texture_data;
static gl_texture_data images[8]; static u32 sNdsRendererEntryEffectTextureName[8] = { 0, 1, 2, 3, 4, 5, 6, 7 };
#define ndsRendererEntryPartImage(name) (&images[name])
#define ndsRendererEntryPartPalette(image) ((image)->palette)
static u32 gNdsTaskmanHeapGeneration = 4u, sNdsFighterPacketDmaPending, written, named, named_count, kept, flushed;
static u32 sNdsEntryStillsMoved = 1u;      /* an image was made or let go */
static const u32 *named_words; static u32 roots = 1u;     /* a list has */
static const NDSEntryEffectRoot *ndsRendererEntryEffectRoot(u32 owner, u32 offset) { return (owner == 5u) ? &sNdsEntryEffectRoots[offset] : NULL; }
#define NDS_FIGHTER_PACKET_DMA_WAIT() ((void)0)
static void ndsRendererEntryPartGroupsDraw(const NDSEntryPart *part, const NDSEntryPartDraw *draw, NDSRendererMatrix20p12 *painter)
{
    u32 i;
    (void)draw; assert(painter == NULL); written++;
    assert(roots == 1u || level == NDS_ENTRY_PART_JOINT_LEVEL(part->root_index));
    for (i = 0u; i < 37u; i++) { *gNdsGxs.at++ = i + images[1].texFormat; }
}
static void ndsGxsKeep(const u32 *words, u32 count) { (void)words; (void)count; assert(gNdsGxs.at == fifo); kept++; }
static void ndsGxsCall(const u32 *words, u32 count) { assert(gNdsGxs.at == fifo && flushed * roots == written); named++; named_words = words; named_count = count; }
static void DC_FlushRange(const void *words, u32 bytes) { (void)words; assert(bytes == roots * 37u * 4u); flushed++; }
'''

MAIN = r'''
int main(void)
{
    static u32 memory[400];
    const NDSEntryPartDraw draw = { 0 };
    NDSEntryPart part = { 5u, 0u, 1u, 0u };
    u32 t, i, color;

    srand(12);
    sNdsEntryEffectRoots[5].first_group = 2u;
    for (t = 0u; t < 4000u; t++) {
        /* Any corners may be the bone's before: none of them, the first, the
         * last, neighbours, all. */
        u8 before[CORNERS] = { 0 };
        const u32 count = 3u * (1u + (u32)rand() % (CORNERS / 3u)), first = (u32)rand() % 8u;
        const u32 lit = ((u32)rand() % 2u) * NDS_PART_LIT;
        u32 joints = 0u;
        for (i = 0u; i < count; i++) {
            before[i] = (t % 7u == 0u) || ((u32)rand() % 4u == 0u);
            if (before[i]) { sNdsEntryEffectMatrixOverrideCorner[first + joints] = (u16)i; sNdsEntryEffectMatrixOverrideRoot[first + joints++] = 4u; }
        }
        sNdsEntryEffectGroups[2] = (NDSEntryEffectGroup){ 100u, (u16)(count / 3u), (u16)first, (u8)joints };
        sNdsEntryPartGroups[0] = (NDSEntryPartGroup){ 0u, 100u, (u16)lit, (u8)count, 0u };
        part.joint = 0u; drawn = foregrounds = restores = 0u; level = light = 99u;
        assert(ndsRendererEntryPartTakes(&part, &sNdsEntryEffectGroups[2]) != FALSE && part.joint == (joints != 0u));
        ndsRendererEntryPartJointCorners(&part, &sNdsEntryPartGroups[0], 7u);
        assert(drawn == count && foregrounds == 1u);
        /* Eight such roots with their words: a corner's four, a state's ten, two for each matrix and one more in front. */
        for (i = 0u; i < 8u; i++) { sNdsEntryEffectRoots[i] = (NDSEntryEffectRoot){ 2u, 1u }; }
        assert(ndsRendererEntryStillWords(5u, 0u, 8u) >= 8u * (10u + count * 4u + (restores + 1u) * 2u));
        assert(ndsRendererEntryStillWords(5u, 0u, 1u) == 10u + count * 5u && ndsRendererEntryStillWords(4u, 0u, 8u) == 0u);
        for (i = 0u; i < count; i++) { assert(met[i] == NDS_ENTRY_PART_JOINT_LEVEL(before[i] ? 4u : 5u)); }
        assert(level == NDS_ENTRY_PART_JOINT_LEVEL(5u));      /* the next group's */
        for (i = 0u; i < count; i++) { assert(lit_by[i] == ((lit == 0u) ? 99u : sNdsEntryPartJointLight[before[i] ? 0u : 1u])); }
        assert(light == ((lit == 0u) ? 99u : sNdsEntryPartJointLight[1]));
        /* Only the root just before still has its matrix there. */
        if (joints != 0u) {
            sNdsEntryEffectMatrixOverrideRoot[first + (u32)rand() % joints] = (u8)(3u * ((u32)rand() % 2u));
            assert(ndsRendererEntryPartTakes(&part, &sNdsEntryEffectGroups[2]) == FALSE);
        }
        /* One corner of another colour, anywhere, and it goes with each. */
        for (i = 0u; i < count; i++) { sNdsEntryCornerColor[100u + i] = 3u; }
        sNdsEntryEffectColors[3] = (NDSEntryEffectColor){ 0x12u, 0x34u, 0x56u, 0x78u };
        assert(ndsRendererEntryPartOneColor(&sNdsEntryEffectGroups[2], &color) != FALSE && color == 0x12345678u);
        sNdsEntryCornerColor[100u + (u32)rand() % count] = 4u;
        assert(ndsRendererEntryPartOneColor(&sNdsEntryEffectGroups[2], &color) == FALSE);
    }
    for (t = 0u; t < 4096u; t++) {
        static const u8 some[16] = { 0u, 255u, 1u, 254u, 127u, 128u, 0u, 255u, 16u, 240u, 0u, 255u, 85u, 170u, 0u, 255u };
        const u32 r = some[t & 15u], g = some[(t >> 4) & 15u], b = some[t >> 8];
        const u32 pure = (r == 0u || r == 255u) && (g == 0u || g == 255u) && (b == 0u || b == 255u);
        assert(ndsRendererEntryPartPureColor((r << 24) | (g << 16) | (b << 8) | ((u32)rand() & 255u)) == (s32)pure);
    }
    for (t = 0u; t < 8u * 4096u; t++) {
        /* Colour times light as the CPU has it, for a corner that faces the light,
         * one that turns from it, one between: the same only when nothing shades. */
        static const u8 some[16] = { 0u, 255u, 255u, 254u, 127u, 128u, 153u, 255u, 77u, 240u, 255u, 8u, 85u, 170u, 247u, 255u };
        const u32 full[3] = { (t & 1u) * 255u, ((t >> 1) & 1u) * 255u, ((t >> 2) & 1u) * 255u };
        const u32 ambient[3] = { some[(t >> 3) & 15u], some[(t >> 7) & 15u], some[(t >> 11) & 15u] };
        u32 plain = 1u, facing, c;
        for (facing = 0u; facing <= 255u; facing += 51u) {
            for (c = 0u; c < 3u; c++) {
                const u32 shade = (ambient[c] + facing > 255u) ? 255u : ambient[c] + facing;
                if ((full[c] * shade) / 255u != full[c]) { plain = 0u; }
            }
        }
        assert(ndsRendererEntryPartUnshaded((full[0] << 24) | (full[1] << 16) | (full[2] << 8) | 0xffu,
                                            (ambient[0] << 24) | (ambient[1] << 16) | (ambient[2] << 8)) == (s32)plain);
    }
    for (t = 0u; t < 2000u; t++) {
        const NDSEntryEffectRoot root = { 0u, 2u };
        u32 fits = 1u, g;
        for (i = 0u; i < 64u; i++) {
            const s32 reach = (t % 3u == 0u) ? 32767 : (t % 3u == 1u) ? 4100 : 4095;
            sNdsEntryEffectPositions[i] = (NDSEntryEffectPosition){ (int16_t)(rand() % (2 * reach + 1) - reach), (int16_t)(rand() % (2 * reach + 1) - reach), (int16_t)(rand() % (2 * reach + 1) - reach) };
        }
        for (g = 0u; g < 2u; g++) {
            sNdsEntryEffectGroups[g] = (NDSEntryEffectGroup){ (u16)(g * 24u), 8u, 0u, 0u };
            for (i = 0u; i < 24u; i++) {
                const u32 index = (u32)rand() % 64u;
                const NDSEntryEffectPosition *const p = &sNdsEntryEffectPositions[index];
                sNdsEntryCornerPosition[g * 24u + i] = (u16)index;
                /* As the corners go out: 8 to a unit, in 16 bits. */
                if ((int16_t)(p->x * 8) != p->x * 8 || (int16_t)(p->y * 8) != p->y * 8 || (int16_t)(p->z * 8) != p->z * 8) { fits = 0u; }
            }
        }
        assert((ndsRendererEntryPartHalves(&root) != FALSE) == (fits != 0u) || fits != 0u);
        if (fits == 0u) { assert(ndsRendererEntryPartHalves(&root) == FALSE); }
        else if (t % 3u == 2u) { assert(ndsRendererEntryPartHalves(&root) != FALSE); }
    }
    /* Not lent, or lent in another battle: the part draws itself. */
    part = (NDSEntryPart){ 2u, 0u, 3u, 0u };
    for (i = 0u; i < 3u; i++) {
        sNdsEntryPartGroups[i] = (NDSEntryPartGroup){ 0x1f0080u + i, 0u, NDS_PART_LIT | ((i != 2u) ? NDS_PART_TEXTURED : 0u), 3u, (u8)(1u + i) };
        images[1u + i] = (gl_texture_data){ 0x1000u + i, 0x20u + i };
    }
    assert(ndsRendererEntryStillDraw(&part, &draw) == FALSE);
    sNdsEntryStills[NDS_ENTRY_STILL_ARWING].root_count = 1u; sNdsEntryStills[NDS_ENTRY_STILL_ARWING].words = memory; sNdsEntryStills[NDS_ENTRY_STILL_ARWING].heap = gNdsTaskmanHeapGeneration;
    assert(ndsRendererEntryStillDraw(&part, &draw) == FALSE && written == 0u && named == 0u);
    /* Written once, named every time; the stream is where it was. */
    sNdsEntryStills[NDS_ENTRY_STILL_ARWING].heap = gNdsTaskmanHeapGeneration + 1u;
    for (i = 1u; i < 5u; i++) {
        assert(ndsRendererEntryStillDraw(&part, &draw) != FALSE && written == 1u && named == i && named_words == memory && named_count == 37u);
        assert(gNdsGxs.at == fifo && gNdsGxs.step == 4u && memory[36] == 36u + 0x1000u && fifo[0] == 0u);
    }
    /* An image, its palette or a polygon's word moved: written again. Whether one has is asked when something was counted. */
    images[1].texFormat = 0x2000u; assert(ndsRendererEntryStillDraw(&part, &draw) != FALSE && written == 1u);
    sNdsEntryStillsMoved++; assert(ndsRendererEntryStillDraw(&part, &draw) != FALSE && written == 2u && memory[0] == 0x2000u);
    sNdsEntryStillsMoved++; assert(ndsRendererEntryStillDraw(&part, &draw) != FALSE && written == 2u);
    images[2].palette++; sNdsEntryStillsMoved++; assert(ndsRendererEntryStillDraw(&part, &draw) != FALSE && written == 3u);
    sNdsEntryPartGroups[2].poly_fmt ^= 1u << 24; sNdsEntryStillsMoved++; assert(ndsRendererEntryStillDraw(&part, &draw) != FALSE && written == 4u);
    images[3].palette++; sNdsEntryStillsMoved++; assert(ndsRendererEntryStillDraw(&part, &draw) != FALSE && written == 4u);     /* a group without one */
    assert(kept == written);
    /* Another battle: its memory is not this one's any more. */
    gNdsTaskmanHeapGeneration++; assert(ndsRendererEntryStillDraw(&part, &draw) == FALSE); gNdsTaskmanHeapGeneration--;
    /* A colour or palette that is the draw's own: never. */
    sNdsEntryPartGroups[1].flags |= NDS_PART_RAMP; sNdsEntryStillsMoved++;
    assert(ndsRendererEntryStillDraw(&part, &draw) == FALSE && written == 4u);
    /* The tree: its eight roots have a level each, wherever they lie in the packet. */
    for (i = 0u; i < 248u; i++) { u32 taken = 0u; for (t = 0u; t < 8u; t++) { assert(NDS_ENTRY_PART_JOINT_LEVEL(i + t) < 31u); taken |= 1u << NDS_ENTRY_PART_JOINT_LEVEL(i + t); } assert(__builtin_popcount(taken) == 8); }
    {
        NDSEntryStill *const tree = &sNdsEntryStills[NDS_ENTRY_STILL_TREE];
        NDSEntryPart bone[8]; const NDSEntryPart *parts[8];
        u32 fault;

        roots = 8u; written = named = kept = flushed = foregrounds = 0u; images[1].texFormat = 0x3000u;
        sNdsEntryPartGroups[0] = (NDSEntryPartGroup){ 0x1f0080u, 0u, NDS_PART_TEXTURED | NDS_PART_PRIM_OWN, 24u, 1u };
        for (i = 0u; i < 8u; i++) { bone[i] = (NDSEntryPart){ (u8)(204u + i), 0u, 1u, (u8)(1u + i % 3u), 0u }; parts[i] = &bone[i]; }
        *tree = (NDSEntryStill){ .words = memory, .heap = gNdsTaskmanHeapGeneration, .root_index = 204u, .root_count = 8u };
        ndsRendererEntryStillTree(parts, &draw); assert(sNdsEntryStillTree == NULL);     /* another battle's */
        tree->heap = gNdsTaskmanHeapGeneration + 1u;
        for (i = 1u; i < 4u; i++) {
            /* Written once, and named behind the parts, not in front of them. */
            ndsRendererEntryStillTree(parts, &draw); assert(sNdsEntryStillTree == tree && written == 8u && named == i - 1u && gNdsGxs.at == fifo);
            ndsRendererEntryStillTreeEnd(); assert(sNdsEntryStillTree == NULL && named == i && named_words == memory && named_count == 8u * 37u && foregrounds == i);
            ndsRendererEntryStillTreeEnd(); assert(named == i);
        }
        images[1].palette++; sNdsEntryStillsMoved++; ndsRendererEntryStillTree(parts, &draw); assert(written == 16u); ndsRendererEntryStillTreeEnd(); assert(named == 4u);
        /* Not the tree: a list of another kind, another order, one that is lit, one of no joint, a colour that is the draw's. */
        for (fault = 0u; fault < 5u; fault++) {
            i = (u32)rand() % 8u; sNdsEntryStillsMoved++;       /* (a part of other groups is another table's) */
            if (fault == 0u) { parts[i] = NULL; }
            else if (fault == 1u) { parts[i] = &bone[(i + 1u) % 8u]; parts[(i + 1u) % 8u] = &bone[i]; }
            else if (fault == 2u) { bone[i].flags = 1u; }
            else if (fault == 3u) { bone[i].joint = 0u; }
            else { sNdsEntryPartGroups[1] = sNdsEntryPartGroups[0]; sNdsEntryPartGroups[1].flags |= 0x0010u; bone[i].first_group = 1u; }
            ndsRendererEntryStillTree(parts, &draw); assert(sNdsEntryStillTree == NULL && written == 16u);
            for (i = 0u; i < 8u; i++) { bone[i] = (NDSEntryPart){ (u8)(204u + i), 0u, 1u, (u8)(1u + i % 3u), 0u }; parts[i] = &bone[i]; }
        }
        ndsRendererEntryStillTree(parts, &draw); assert(sNdsEntryStillTree == tree && written == 16u);
    }
    puts("ok");
    return 0;
}
'''


class EntryPartCornerTests(unittest.TestCase):
    def test_every_corner_meets_its_matrix_colour_and_words(self):
        text = PARTS.read_text(encoding='utf-8')
        level = next(line for line in text.split('\n')
                     if line.startswith('#define NDS_ENTRY_PART_JOINT_LEVEL('))
        still = '\n'.join([line for line in (HEADER.read_text(encoding='utf-8') + text).split('\n')
                           if line.startswith('#define NDS_ENTRY_STILL_')] +
                          [braced(text, r'^typedef struct NDSEntryStill\b', semicolon=True)] +
                          re.findall(r'^static (?:const )?NDSEntryStill \*?sNds\w+(?:\[\w+\])?;', text, re.M))
        bodies = '\n'.join(function(text, name) for name in NAMES)
        with tempfile.TemporaryDirectory() as folder:
            source, program = Path(folder) / 'parts.c', Path(folder) / 'parts.exe'
            source.write_text('\n'.join((level, STUB, still, bodies, MAIN)), encoding='utf-8')
            built = subprocess.run(['gcc', '-std=gnu11', '-O1', '-Wall', '-Wno-unused',
                                    str(source), '-o', str(program)], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr[:3000])
            ran = subprocess.run([str(program)], capture_output=True, text=True)
            self.assertEqual((ran.returncode, ran.stdout.strip()), (0, 'ok'), ran.stderr[:2000])

    def test_whoever_makes_or_drops_an_image_counts_it(self):
        """The words that stay are asked about their images only when sNdsEntryStillsMoved has moved on."""
        writes = re.compile(r'&sNdsRendererEntryEffectTextureName\[|\bsNdsRendererEntryEffectTextureName\[[^\]]*\]\s*=[^=]')
        found = {}
        for path in sorted((ROOT / 'src/nds').glob('*.c')):
            text = path.read_text(encoding='utf-8')
            for m in writes.finditer(text):
                # The function around it: the name in front of the last brace that begins a line.
                head = text[:text.rindex('\n{', 0, m.start())]
                name = re.search(r'\b(nds\w+)\(', head[max(head.rindex('\n}'), head.rindex('*/'), head.rindex(';')):]).group(1)
                found[name] = 'sNdsEntryStillsMoved++;' in function(text, name)
        # The one that shares another's texels is called by the preparing loop, which has counted.
        self.assertEqual({n for n, counts in found.items() if not counts}, {'ndsRendererEntryTextureShare'})
        self.assertEqual({n for n, counts in found.items() if counts},
                         {'ndsRendererPrepareEntryEffectTextureSet', 'ndsRendererHardwareReleaseEntryStartupTextures',
                          'ndsRendererHardwareDiscardTextureCache'})
        self.assertIn('sNdsEntryStillsMoved++;', function(PARTS.read_text(encoding='utf-8'), 'ndsRendererEntryPartsFlush'))


if __name__ == '__main__':
    unittest.main()
