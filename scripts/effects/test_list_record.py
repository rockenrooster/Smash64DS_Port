"""src/nds/nds_list_record.exec.inc on the host: what an owner's draw is kept
as, when, and when it no longer stands.

The include is compiled as it is over a model of the command stream's packed
words. Random pieces go into a record and come back out of its words, vertex by
vertex, through every way a vertex may be packed."""
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RECORD = ROOT / 'src/nds/nds_list_record.exec.inc'
HEADER = ROOT / 'include/nds/nds_list_record.h'

STUB = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef int16_t s16;
typedef uint32_t u32; typedef int32_t s32;
#define TRUE 1
#define FALSE 0
#define target(x) noinline
#define NDS_RENDERER_HW_TRIANGLES 1
#define NDS_TICK_HUD 1
#define NDS_RENDERER_COLD
enum { NDS_GX_CMD_COLOR = 0x20, NDS_GX_CMD_TEXCOORD = 0x22, NDS_GX_CMD_VTX16 = 0x23,
       NDS_GX_CMD_TEXIMAGE = 0x2a, NDS_GX_CMD_PLTT = 0x2b, NDS_GX_CMD_BEGIN = 0x40 };
#define GL_TRIANGLES 0
#define GL_MODELVIEW 2
#define GL_RGB32_A3 1
#define GL_RGB8_A5 6
#define NDS_RENDERER_ALPHA_COMPARE_MASK 3u
#define NDS_RENDERER_ALPHA_COMPARE_THRESHOLD 1u
#define NDS_ENTRY_PARTS_NO_ALPHA_TEST 0xffu
#define NDS_FTR_CARVE_IS_NAME(n) ((n) == 63u)
#define NDS_RENDERER_HW_TEXTURE_CACHE_COUNT 8u
#define POLY_ALPHA(n) ((u32)(n) << 16)
#define POLY_ID(n) ((u32)(n) << 24)
#define NDS_RENDERER_POLY_ID_MASK 63u
#define NDS_POLY_DEPTH_EQUAL (1u << 14)
typedef struct { s32 m[4][4]; } NDSRendererMatrix20p12;
typedef struct NDSEntryPartDraw { const NDSRendererMatrix20p12 *projection, *modelview; u32 combines; } NDSEntryPartDraw;
typedef struct { u32 othermode_l, blend_color, fog, prim_color, alpha_mode; } NDSRendererStats;
typedef struct { u32 name, key_generation, last_used_frame; u8 ready; } NDSRendererHardwareTextureCacheEntry;
typedef struct { u32 texFormat, palette; } gl_texture_data;
static NDSRendererHardwareTextureCacheEntry sNdsRendererHardwareTextureCache[NDS_RENDERER_HW_TEXTURE_CACHE_COUNT];
static NDSRendererHardwareTextureCacheEntry *sNdsRendererHardwareActiveTextureEntry;
static u32 sNdsRendererHardwareBoundTextureName, sNdsRendererHardwareFrameSerial, gNdsTaskmanHeapGeneration = 1u;
static u32 sNdsRendererPrimRgbTexel0AlphaGen, sNdsRendererHardwarePrimRgbTexel0AlphaName;
static struct { u32 gen, name; } sNdsRendererPrimRgbTexel0AlphaParked;
static u32 sNdsEntryPartsAlphaTest;
static u32 number = 8u;         /* of the next translucent polygon */
static u32 ndsRendererNextPolyId(void) { return number++; }
static gl_texture_data images[64];
static void *image_ptrs[64];
static struct { struct { void **data; } texturePtrs; } glGlobalData = { { image_ptrs } };
#define ndsRendererEntryPartPalette(image) ((image)->palette)
#define ndsRendererHardwareFogStateKey(stats) ((stats)->fog)
/* The combiner's alpha: none, PRIM's, or something no draw can give. */
#define ndsRendererHardwareAlpha(stats, vertex) (((stats)->alpha_mode == 0u) ? 31u : \
    ((stats)->alpha_mode == 1u) ? ((stats)->prim_color & 0xffu) >> 3 : ((stats)->prim_color & 0xffu) >> 4)
#define ndsRendererEntryPartLoadProjection(draw) ((void)(draw))
#define ndsRendererHardwareFighterSetMatrixMode(m) ((void)0)
static const NDSRendererMatrix20p12 *loaded;
static NDSRendererMatrix20p12 loaded_copy;
#define ndsRendererHardwareFighterLoadModelviewWorldScaled(m) (loaded = (m), loaded_copy = *(m))
static u32 port[8192], port_words;
static void ndsGxsCopy(const u32 *words, u32 count) { while (count-- != 0u) port[port_words++] = *words++; }
static u32 polygon[32], polygons;
#define GFX_POLY_FORMAT polygon[polygons++]
'''
MAIN = r'''
static u32 graded_serial = 5u, graded_used;
static u32 ndsGradedQuadRow(u32 name, u32 *serial) { *serial = graded_serial; return (name == 40u) ? 3u : 0xffffffffu; }
static u32 ndsGradedQuadStands(u32 row, u32 name, u32 serial) { return row == 3u && name == 40u && serial == graded_serial; }
static void ndsGradedQuadUse(u32 row) { graded_used = row; }
static void ndsRendererNativeQuadGuardDepth(NDSRendererMatrix20p12 *view, s32 radius) { view->m[3][2] += radius; }

typedef struct { u32 color, tex; s16 x, y, z; } Corner;
static Corner out[1024]; static u32 outs, attr[4];
/* The stream: four commands a word, then their parameters. */
static void decode(void)
{
    static const u8 params[0x72] = { [0x20] = 1, [0x22] = 1, [0x23] = 2, [0x25] = 1, [0x26] = 1, [0x27] = 1,
                                     [0x29] = 1, [0x2a] = 1, [0x2b] = 1, [0x40] = 1 };
    Corner now = {0}; u32 at = 0u, i;
    outs = 0u;
    while (at < port_words) {
        const u32 word = port[at++];
        for (i = 0u; i < 4u; i++) {
            const u32 command = (word >> (8u * i)) & 0xffu, a = port[at];
            u32 vertex = 1u;
            if (command == 0u) continue;
            assert(command < sizeof(params) && params[command] != 0u);
            at += params[command];
            switch (command) {
            case 0x20: now.color = a; vertex = 0u; break;
            case 0x22: now.tex = a; vertex = 0u; break;
            case 0x23: now.x = (s16)a; now.y = (s16)(a >> 16); now.z = (s16)port[at - 1u]; break;
            case 0x25: now.x = (s16)a; now.y = (s16)(a >> 16); break;
            case 0x26: now.x = (s16)a; now.z = (s16)(a >> 16); break;
            case 0x27: now.y = (s16)a; now.z = (s16)(a >> 16); break;
            default: assert(command != 0x29u); attr[(command == 0x40u) ? 3u : command - 0x29u] = a; vertex = 0u; break;
            }
            if (vertex != 0u) out[outs++] = now;
        }
    }
    assert(at == port_words);
}

static u32 colors[24], tex[24], xy[24]; static s32 z[24]; static u16 indices[96];
static NDSRendererStats stats;
static void emit(u32 triangles, u32 textured, u32 poly)
{
    u32 i;
    for (i = 0u; i < 24u; i++) {
        colors[i] = rand() & 3; tex[i] = (u32)rand() * 7u;
        xy[i] = (u32)(u16)(rand() % 5 - 2) | ((u32)(u16)(rand() % 5 - 2) << 16); z[i] = rand() % 3 - 1;
    }
    for (i = 0u; i < triangles * 3u; i++) indices[i] = (u16)(rand() % 24);
    sNdsListRecording.calls++;
    ndsRendererListRecordEmit(indices, triangles * 3u, triangles, textured, poly, colors, tex, xy, z, &stats);
}
static void show(const NDSListRecord *record, u32 alpha, u32 combines)
{
    static NDSRendererMatrix20p12 view; const NDSEntryPartDraw d = { NULL, &view, combines };
    port_words = 0u; polygons = 0u; loaded = NULL; ndsRendererListRecordDraw(record, &d, alpha); decode();
}
#define draw(record) show((record), 0u, 5u)
static void bind(u32 slot, u32 name)
{
    sNdsRendererHardwareTextureCache[slot].ready = 1u; sNdsRendererHardwareTextureCache[slot].name = name;
    sNdsRendererHardwareActiveTextureEntry = &sNdsRendererHardwareTextureCache[slot]; sNdsRendererHardwareBoundTextureName = name;
}

int main(void)
{
    u32 key[2] = { 0x12345678u, 0x9abcdef0u }, never, i, t;
    const NDSListRecord *record;
    NDSListRecord *made;
    for (i = 0u; i < 64u; i++) { images[i].texFormat = 0x1000u + i; images[i].palette = 0x100u + i; image_ptrs[i] = &images[i]; }

    /* Kept from its second sight on, and as it was sent. */
    assert(ndsRendererListRecordFind(key) == NULL && ndsRendererListRecordOpen(key, 0u, 5u) == FALSE);
    assert(ndsRendererListRecordClose(TRUE, 7u, &never) == NULL && never == FALSE);
    for (t = 0u; t < 400u; t++) {
        const u32 triangles = 1u + (u32)rand() % 8u, textured = (u32)rand() & 1u;
        key[0] += 0x9e3779b1u; key[1] += 0x3c6ef372u;
        if (NDS_LIST_RECORD_POOL - sNdsListWordsUsed < 200u) sNdsListRecordsFull = 1u;
        sNdsRendererHardwareFrameSerial += 200u;    /* a full table is emptied here */
        (void)ndsRendererListRecordFind(key); (void)ndsRendererListRecordOpen(key, 0u, 5u);
        assert(ndsRendererListRecordOpen(key, 0u, 5u) != FALSE);
        bind(t & 7u, 1u + (t & 31u)); sNdsRendererHardwareTextureCache[t & 7u].key_generation = t + 1u;
        stats.othermode_l = t & 1u; stats.blend_color = 0x90u;
        emit(triangles, textured, 0x1f0080u + t);
        made = ndsRendererListRecordClose(TRUE, 7u, &never);
        assert(made != NULL && made->triangle_count == triangles && made->guard == 0u && ndsRendererListRecordFind(key) == made);
        draw(made);
        assert(outs == triangles * 3u && polygons == 1u && polygon[0] == 0x1f0080u + t && attr[3] == GL_TRIANGLES);
        assert(made->combines == 2u); show(made, 0u, 5u + t); assert(polygon[0] == (((t & 63u) << 24) | (0x1f0080u + t)));
        assert(attr[1] == (textured ? 0x1001u + (t & 31u) : 0u) && attr[2] == (textured ? 0x101u + (t & 31u) : 0u));
        assert(sNdsEntryPartsAlphaTest == ((t & 1u) ? 9u : NDS_ENTRY_PARTS_NO_ALPHA_TEST));
        for (i = 0u; i < outs; i++) {
            const u32 k = indices[i];
            assert(out[i].color == colors[k] && out[i].x == (s16)xy[k] && out[i].y == (s16)(xy[k] >> 16) && out[i].z == (s16)z[k]);
            assert(!textured || out[i].tex == tex[k]);
        }
    }
    /* Its picture went: the owner draws, and the next record takes the key. */
    key[0] ^= 1u; key[1] ^= 1u; sNdsRendererHardwareFrameSerial += 200u;
    (void)ndsRendererListRecordFind(key); (void)ndsRendererListRecordOpen(key, 0u, 5u); assert(ndsRendererListRecordOpen(key, 0u, 5u) != FALSE);
    bind(2u, 9u); emit(2u, TRUE, 1u); record = ndsRendererListRecordClose(TRUE, 7u, &never);
    assert(ndsRendererListRecordFind(key) == record);
    sNdsRendererHardwareTextureCache[2].key_generation++;
    assert(ndsRendererListRecordFind(key) == NULL && ndsRendererListRecordOpen(key, 0u, 5u) != FALSE);
    emit(1u, TRUE, 1u); made = ndsRendererListRecordClose(TRUE, 7u, &never);
    assert(made != record && ndsRendererListRecordFind(key) == made);
    /* The two kinds of picture outside the cache; the quads that stand in front. */
    key[0] ^= 2u; key[1] ^= 0x10000u; sNdsRendererHardwareFrameSerial += 200u;
    (void)ndsRendererListRecordFind(key); (void)ndsRendererListRecordOpen(key, 0u, 5u); assert(ndsRendererListRecordOpen(key, 0u, 5u) != FALSE);
    sNdsRendererHardwareActiveTextureEntry = NULL; sNdsRendererHardwareBoundTextureName = 30u;
    sNdsRendererHardwarePrimRgbTexel0AlphaName = 30u; sNdsRendererPrimRgbTexel0AlphaGen = 4u; emit(1u, TRUE, 1u);
    sNdsRendererHardwareBoundTextureName = 40u; emit(1u, TRUE, 1u); sNdsListRecording.guard = 77u;
    record = ndsRendererListRecordClose(TRUE, 7u, &never);
    assert(record != NULL && record->texture_count == 2u && record->guard == 77u && ndsRendererListRecordFind(key) == record);
    draw(record); assert(outs == 6u && graded_used == 3u && loaded_copy.m[3][2] == 77);
    sNdsRendererPrimRgbTexel0AlphaParked.gen = 4u; sNdsRendererPrimRgbTexel0AlphaParked.name = 30u; sNdsRendererPrimRgbTexel0AlphaGen = 5u;
    assert(ndsRendererListRecordFind(key) == record);       /* parked is still there */
    sNdsRendererPrimRgbTexel0AlphaParked.gen = 6u; assert(ndsRendererListRecordFind(key) == NULL);
    sNdsRendererPrimRgbTexel0AlphaParked.gen = 4u; graded_serial++; assert(ndsRendererListRecordFind(key) == NULL);
    /* Alpha 0: a record that draws nothing. */
    key[0] ^= 4u; key[1] ^= 0x20000u; (void)ndsRendererListRecordOpen(key, 0u, 5u); assert(ndsRendererListRecordOpen(key, 0u, 5u) != FALSE);
    sNdsListRecording.calls++; record = ndsRendererListRecordClose(TRUE, 7u, &never);
    assert(record != NULL && record->word_count == 0u); draw(record); assert(port_words == 0u && loaded == NULL);
    /* A colour that fades: kept once, whatever its alpha is, but not while it
     * cannot be seen; the alpha of another piece, and one the draw could not
     * give, stay as they were. */
    key[0] ^= 1u << 21; key[1] ^= 1u << 26; stats.prim_color = 0x11223300u;
    (void)ndsRendererListRecordOpen(key, 1u, 5u); assert(ndsRendererListRecordOpen(key, 1u, 5u) != FALSE);
    sNdsListRecording.calls++; sNdsListRecording.faded = 1u;
    assert(ndsRendererListRecordClose(TRUE, 7u, &never) == NULL && never == FALSE && ndsRendererListRecordOpen(key, 1u, 5u) != FALSE);
    stats.prim_color = 0x11223388u; stats.alpha_mode = 1u; emit(1u, FALSE, 0x07110080u); stats.alpha_mode = 0u; emit(2u, FALSE, 0x081f0040u);
    stats.alpha_mode = 2u; emit(3u, FALSE, 0x08080040u); stats.alpha_mode = 0u; assert(stats.prim_color == 0x11223388u);
    record = ndsRendererListRecordClose(TRUE, 8u, &never); assert(record != NULL && record->combines == 3u);
    show(record, 9u, 62u); assert(outs == 18u && polygons == 3u && polygon[0] == 0x00090080u && polygon[1] == 0x011f0040u && polygon[2] == 0x01080040u);
    show(record, 0u, 5u); assert(outs == 15u && polygons == 2u && polygon[0] == 0x081f0040u);
    /* An item's flash over its picture: its alpha stays, though PRIM has the
     * item's own, and each draw gives it a new number. */
    key[0] ^= 1u << 22; key[1] ^= 1u << 27; stats.prim_color = 0x11223388u; stats.alpha_mode = 1u;
    sNdsRendererHardwareFrameSerial += 200u; (void)ndsRendererListRecordFind(key); (void)ndsRendererListRecordOpen(key, 1u, 5u); assert(ndsRendererListRecordOpen(key, 1u, 5u) != FALSE);
    emit(2u, FALSE, 0x061100c0u); emit(2u, FALSE, 0x211140c0u); stats.alpha_mode = 0u;
    record = ndsRendererListRecordClose(TRUE, 6u, &never); assert(record != NULL);
    for (i = 0u; i < 3u; i++) {
        show(record, 20u, 5u); assert(outs == 12u && polygons == 2u && polygon[0] == 0x061400c0u);
        assert(polygon[1] == (0x001140c0u | ((8u + i) << 24)));
    }
    /* A picture with soft edges, of either format, beside one without: it is
     * translucent, so each draw gives it a new number too; its alpha may fade. */
    sNdsListRecordsFull = 1u; key[0] ^= 1u << 23; key[1] ^= 1u << 28; stats.alpha_mode = 0u; images[50].texFormat |= 6u << 26; images[51].texFormat |= 1u << 26;
    sNdsRendererHardwareFrameSerial += 200u; (void)ndsRendererListRecordFind(key); (void)ndsRendererListRecordOpen(key, 1u, 5u); assert(ndsRendererListRecordOpen(key, 1u, 5u) != FALSE);
    number = 20u; bind(3u, 50u); emit(1u, TRUE, 0x061f00c0u); bind(4u, 51u); stats.alpha_mode = 1u; emit(1u, TRUE, 0x061100c0u);
    stats.alpha_mode = 0u; bind(5u, 52u); emit(1u, TRUE, 0x061f00c0u); emit(1u, FALSE, 0x071f00c0u);
    record = ndsRendererListRecordClose(TRUE, 6u, &never); assert(record != NULL);
    for (i = 0u; i < 3u; i++) {
        show(record, 9u, 7u); assert(outs == 12u && polygons == 4u && polygon[0] == (0x001f00c0u | ((20u + 2u * i) << 24)));
        assert(polygon[1] == (0x000900c0u | ((21u + 2u * i) << 24)) && polygon[2] == 0x081f00c0u && polygon[3] == 0x091f00c0u);
    }
    /* No record will hold these: one that never reached an emitter, a picture
     * nobody can prove, fog. A declined draw says nothing about the list. */
    for (t = 0u; t < 4u; t++) {
        key[0] ^= 8u << t; key[1] ^= 0x40000u << t; (void)ndsRendererListRecordOpen(key, 0u, 5u); assert(ndsRendererListRecordOpen(key, 0u, 5u) != FALSE);
        sNdsRendererHardwareActiveTextureEntry = NULL; sNdsRendererHardwareBoundTextureName = (t == 1u) ? 12u : 0u;
        stats.fog = (t == 2u); if (t != 0u) emit(1u, (t == 1u), 1u);
        assert(ndsRendererListRecordClose(t != 3u, 7u, &never) == NULL && never == (t != 3u)); stats.fog = 0u;
        assert(ndsRendererListRecordFind(key) == NULL);
    }
    /* Another battle: nothing of this one stands. */
    key[0] ^= 1u << 20; key[1] ^= 1u << 25; (void)ndsRendererListRecordOpen(key, 0u, 5u); assert(ndsRendererListRecordOpen(key, 0u, 5u) != FALSE);
    emit(1u, FALSE, 1u); assert(ndsRendererListRecordClose(TRUE, 7u, &never) != NULL && ndsRendererListRecordFind(key) != NULL);
    gNdsTaskmanHeapGeneration++; assert(ndsRendererListRecordFind(key) == NULL);
    /* Lists of one frame whose keys fall on the same places: all of them come
     * to be recorded, four at a time; lists that never come twice go by. */
    for (t = 0u; t < 1500u; t++) {
        const u32 lists = 2u + (u32)rand() % 11u, place = (u32)rand() % 64u, passing = (u32)rand() % 5u;
        u32 keys[12][2], open[12] = { 0u }, other[2] = { 7u, 0u }, frame;
        for (i = 0u; i < lists; i++) {
            keys[i][0] = t; keys[i][1] = (((place + ((t & 1u) ? (u32)rand() % 4u : 0u)) & 63u) << 16) | (t << 22) | (i << 12) | ((u32)rand() & 0xfffu);
        }
        for (frame = 0u; frame < 16u; frame++) {
            sNdsRendererHardwareFrameSerial++;
            for (i = 0u; i < passing; i++) {
                other[1] = ((u32)rand() << 17) ^ ((u32)rand() << 8) ^ (u32)rand(); (void)ndsRendererListRecordOpen(other, 0u, 5u);
                (void)ndsRendererListRecordClose(FALSE, 5u, &never);
            }
            for (i = 0u; i < lists; i++) {
                if (open[i] == 0u) { open[i] = ndsRendererListRecordOpen(keys[i], 0u, 5u); (void)ndsRendererListRecordClose(FALSE, 5u, &never); }
            }
        }
        for (i = 0u; i < lists; i++) { assert(open[i] != 0u); }
    }
    /* A flash runs through its sixteen colours again and again, two lists each: in its
     * second round nearly all of them come to be recorded. */
    {
        u32 flash, round, missed = 0u;
        for (flash = 0u; flash < 500u; flash++) {
            u32 keys[32][2];
            for (i = 0u; i < 32u; i++) { keys[i][0] = flash; keys[i][1] = ((u32)rand() << 17) ^ ((u32)rand() << 8) ^ (u32)rand(); }
            for (round = 0u; round < 2u; round++) for (i = 0u; i < 32u; i++) {
                if ((i & 1u) == 0u) sNdsRendererHardwareFrameSerial++;
                missed += (ndsRendererListRecordOpen(keys[i], 0u, 5u) == FALSE) ? round : 0u;
                (void)ndsRendererListRecordClose(FALSE, 5u, &never);
            }
        }
        assert(missed < 500u * 32u / 20u);
    }
    /* A full table is emptied two seconds later, not sooner. */
    gNdsTaskmanHeapGeneration++;
    (void)ndsRendererListRecordOpen(key, 0u, 5u);
    for (i = 0u; i < NDS_LIST_RECORDS; i++) {
        memset(sNdsListRecordAsked, 0, sizeof(sNdsListRecordAsked));    /* (not all in one frame) */
        key[0] += 0x9e3779b1u; key[1] += 0x3c6ef372u; (void)ndsRendererListRecordOpen(key, 0u, 5u); assert(ndsRendererListRecordOpen(key, 0u, 5u) != FALSE);
        emit(1u, FALSE, 1u); assert(ndsRendererListRecordClose(TRUE, 7u, &never) != NULL);
    }
    key[0] += 0x9e3779b1u; key[1] += 0x3c6ef372u; (void)ndsRendererListRecordOpen(key, 0u, 5u);
    assert(ndsRendererListRecordOpen(key, 0u, 5u) == FALSE);
    sNdsRendererHardwareFrameSerial += NDS_LIST_RECORD_FLUSH_FRAMES - 1u; (void)ndsRendererListRecordFind(key);
    assert(ndsRendererListRecordOpen(key, 0u, 5u) == FALSE);
    sNdsRendererHardwareFrameSerial += 1u; (void)ndsRendererListRecordFind(key);
    assert(ndsRendererListRecordOpen(key, 0u, 5u) != FALSE);
    puts("ok");
    return 0;
}
'''


class ListRecordTests(unittest.TestCase):
    def test_a_record_is_what_was_sent_while_it_stands(self):
        header = HEADER.read_text(encoding='utf-8').replace('#include <nds/ndstypes.h>', '')
        record = RECORD.read_text(encoding='utf-8').replace('#include <nds/nds_list_record.h>', header)
        with tempfile.TemporaryDirectory() as folder:
            source, program = Path(folder) / 'record.c', Path(folder) / 'record.exe'
            source.write_text(STUB + record + MAIN, encoding='utf-8')
            built = subprocess.run(['gcc', '-std=gnu11', '-O1', '-Wall', '-Wno-unused', '-Wno-unknown-pragmas',
                                    str(source), '-o', str(program)], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr[:3000])
            ran = subprocess.run([str(program)], capture_output=True, text=True)
            self.assertEqual((ran.returncode, ran.stdout.strip()), (0, 'ok'), ran.stderr[:2000])


if __name__ == '__main__':
    unittest.main()
