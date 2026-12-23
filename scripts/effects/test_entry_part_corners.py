"""src/nds/nds_renderer_native_entry_parts.c on the host: which matrix, which
colour and which words a part's corners go out with.

A joint's corners (Palutena's wings, Kirby's trail) lie under two matrices;
they go out in runs, and each must meet the one its table names. A group has
one colour in front only when all its corners have that one. And the list that
stays (the Arwing's body) is written again when an image has moved, and only
then."""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/menus'))
from source_test_helpers import braced, function

PARTS = ROOT / 'src/nds/nds_renderer_native_entry_parts.c'
NAMES = ('ndsRendererEntryPartTakes', 'ndsRendererEntryPartOneColor',
         'ndsRendererEntryPartJointCorners', 'ndsRendererEntryStillStamp',
         'ndsRendererEntryStillDraw')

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
typedef struct { u32 first_group; } NDSEntryEffectRoot;
typedef struct { u8 r, g, b, a; } NDSEntryEffectColor;
typedef struct { u8 root_index, first_group, group_count, joint; } NDSEntryPart;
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
static u32 level, met[256], drawn, foregrounds;
#define MATRIX_RESTORE level
#define ndsRendererHardwareEnterProjectedForeground() (foregrounds++)
static void ndsRendererEntryPartGroupCorners(const NDSEntryPartGroup *group, u32 color)
{
    u32 i;
    assert(color == 7u && group->corner_count != 0u && group->first_vertex == 100u + drawn);
    for (i = 0u; i < group->corner_count; i++) { met[drawn++] = level; }
}
/* The list that stays. */
typedef struct { volatile u32 *at; u32 step; volatile u32 *limit; } NDSGxStream;
static u32 fifo[4096]; static NDSGxStream gNdsGxs = { fifo, 4u, 0 };
typedef struct { u32 texFormat, palette; } gl_texture_data;
static gl_texture_data images[8]; static u32 sNdsRendererEntryEffectTextureName[8] = { 0, 1, 2, 3, 4, 5, 6, 7 };
#define ndsRendererEntryPartImage(name) (&images[name])
#define ndsRendererEntryPartPalette(image) ((image)->palette)
static u32 gNdsTaskmanHeapGeneration = 4u, sNdsFighterPacketDmaPending, written, named, named_count, kept, flushed;
static const u32 *named_words;
#define NDS_FIGHTER_PACKET_DMA_WAIT() ((void)0)
static void ndsRendererEntryPartGroupsDraw(const NDSEntryPart *part, const NDSEntryPartDraw *draw, NDSRendererMatrix20p12 *painter)
{
    u32 i;
    (void)part; (void)draw; assert(painter == NULL); written++;
    for (i = 0u; i < 37u; i++) { *gNdsGxs.at++ = i + images[1].texFormat; }
}
static void ndsGxsKeep(const u32 *words, u32 count) { (void)words; (void)count; assert(gNdsGxs.at == fifo); kept++; }
static void ndsGxsCall(const u32 *words, u32 count) { assert(gNdsGxs.at == fifo && flushed == written); named++; named_words = words; named_count = count; }
static void DC_FlushRange(const void *words, u32 bytes) { (void)words; assert(bytes == 37u * 4u); flushed++; }
'''

MAIN = r'''
int main(void)
{
    static u32 memory[64];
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
        u32 joints = 0u;
        for (i = 0u; i < count; i++) {
            before[i] = (t % 7u == 0u) || ((u32)rand() % 4u == 0u);
            if (before[i]) { sNdsEntryEffectMatrixOverrideCorner[first + joints] = (u16)i; sNdsEntryEffectMatrixOverrideRoot[first + joints++] = 4u; }
        }
        sNdsEntryEffectGroups[2] = (NDSEntryEffectGroup){ 100u, (u16)(count / 3u), (u16)first, (u8)joints };
        sNdsEntryPartGroups[0] = (NDSEntryPartGroup){ 0u, 100u, 0u, (u8)count, 0u };
        part.joint = 0u; drawn = foregrounds = 0u; level = 99u;
        assert(ndsRendererEntryPartTakes(&part, &sNdsEntryEffectGroups[2]) != FALSE && part.joint == (joints != 0u));
        ndsRendererEntryPartJointCorners(&part, &sNdsEntryPartGroups[0], 7u);
        assert(drawn == count && foregrounds == 1u);
        for (i = 0u; i < count; i++) { assert(met[i] == NDS_ENTRY_PART_JOINT_LEVEL(before[i] ? 4u : 5u)); }
        assert(level == NDS_ENTRY_PART_JOINT_LEVEL(5u));      /* the next group's */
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
    /* Not lent, or lent in another battle: the part draws itself. */
    part = (NDSEntryPart){ 2u, 0u, 3u, 0u };
    for (i = 0u; i < 3u; i++) {
        sNdsEntryPartGroups[i] = (NDSEntryPartGroup){ 0x1f0080u + i, 0u, NDS_PART_LIT | ((i != 2u) ? NDS_PART_TEXTURED : 0u), 3u, (u8)(1u + i) };
        images[1u + i] = (gl_texture_data){ 0x1000u + i, 0x20u + i };
    }
    assert(ndsRendererEntryStillDraw(&part, &draw) == FALSE);
    sNdsEntryStill.words = memory; sNdsEntryStill.heap = gNdsTaskmanHeapGeneration;
    assert(ndsRendererEntryStillDraw(&part, &draw) == FALSE && written == 0u && named == 0u);
    /* Written once, named every time; the stream is where it was. */
    sNdsEntryStill.heap = gNdsTaskmanHeapGeneration + 1u;
    for (i = 1u; i < 5u; i++) {
        assert(ndsRendererEntryStillDraw(&part, &draw) != FALSE && written == 1u && named == i && named_words == memory && named_count == 37u);
        assert(gNdsGxs.at == fifo && gNdsGxs.step == 4u && memory[36] == 36u + 0x1000u && fifo[0] == 0u);
    }
    /* An image, its palette or a polygon's word moved: written again. */
    images[1].texFormat = 0x2000u; assert(ndsRendererEntryStillDraw(&part, &draw) != FALSE && written == 2u && memory[0] == 0x2000u);
    images[2].palette++; assert(ndsRendererEntryStillDraw(&part, &draw) != FALSE && written == 3u);
    sNdsEntryPartGroups[2].poly_fmt ^= 1u << 24; assert(ndsRendererEntryStillDraw(&part, &draw) != FALSE && written == 4u);
    images[3].palette++; assert(ndsRendererEntryStillDraw(&part, &draw) != FALSE && written == 4u);     /* a group without one */
    assert(kept == written);
    /* A colour or palette that is the draw's own: never. */
    sNdsEntryPartGroups[1].flags |= NDS_PART_RAMP;
    assert(ndsRendererEntryStillDraw(&part, &draw) == FALSE && written == 4u);
    puts("ok");
    return 0;
}
'''


class EntryPartCornerTests(unittest.TestCase):
    def test_every_corner_meets_its_matrix_colour_and_words(self):
        text = PARTS.read_text(encoding='utf-8')
        level = next(line for line in text.split('\n')
                     if line.startswith('#define NDS_ENTRY_PART_JOINT_LEVEL('))
        still = braced(text, r'^static struct\s*\{\s*u32 \*words;', semicolon=True)
        bodies = '\n'.join(function(text, name) for name in NAMES)
        with tempfile.TemporaryDirectory() as folder:
            source, program = Path(folder) / 'parts.c', Path(folder) / 'parts.exe'
            source.write_text('\n'.join((STUB, level, still, bodies, MAIN)), encoding='utf-8')
            built = subprocess.run(['gcc', '-std=gnu11', '-O1', '-Wall', '-Wno-unused',
                                    str(source), '-o', str(program)], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr[:3000])
            ran = subprocess.run([str(program)], capture_output=True, text=True)
            self.assertEqual((ran.returncode, ran.stdout.strip()), (0, 'ok'), ran.stderr[:2000])


if __name__ == '__main__':
    unittest.main()
