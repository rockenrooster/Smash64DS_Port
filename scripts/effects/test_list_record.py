"""src/nds/nds_list_record.exec.inc on the host: what an owner's draw is kept
as, when, and when it no longer stands.

The include is compiled as it is over a model of the geometry engine's packed
port. Random pieces go into a record and come back out of its words, vertex by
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
#define REG2ID(r) ID_##r
enum { ID_GFX_COLOR = 0x20, ID_GFX_TEX_COORD = 0x22, ID_GFX_VERTEX16 = 0x23, ID_GFX_VERTEX_XY = 0x25,
       ID_GFX_VERTEX_XZ = 0x26, ID_GFX_VERTEX_YZ = 0x27, ID_GFX_POLY_FORMAT = 0x29,
       ID_GFX_TEX_FORMAT = 0x2a, ID_GFX_PAL_FORMAT = 0x2b, ID_GFX_BEGIN = 0x40 };
#define GL_TRIANGLES 0
#define GL_MODELVIEW 2
#define NDS_RENDERER_ALPHA_COMPARE_MASK 3u
#define NDS_RENDERER_ALPHA_COMPARE_THRESHOLD 1u
#define NDS_ENTRY_PARTS_NO_ALPHA_TEST 0xffu
#define NDS_FTR_CARVE_IS_NAME(n) ((n) == 63u)
#define NDS_RENDERER_HW_TEXTURE_CACHE_COUNT 8u
#define DC_FlushRange(a, n) ((void)0)
typedef struct { s32 m[4][4]; } NDSRendererMatrix20p12;
typedef struct NDSEntryPartDraw { const NDSRendererMatrix20p12 *projection, *modelview; } NDSEntryPartDraw;
typedef struct { u32 othermode_l, blend_color, fog; } NDSRendererStats;
typedef struct { u32 name, key_generation, last_used_frame; u8 ready; } NDSRendererHardwareTextureCacheEntry;
typedef struct { u32 texFormat, palette; } gl_texture_data;
static NDSRendererHardwareTextureCacheEntry sNdsRendererHardwareTextureCache[NDS_RENDERER_HW_TEXTURE_CACHE_COUNT];
static NDSRendererHardwareTextureCacheEntry *sNdsRendererHardwareActiveTextureEntry;
static u32 sNdsRendererHardwareBoundTextureName, sNdsRendererHardwareFrameSerial, gNdsTaskmanHeapGeneration = 1u;
static u32 sNdsRendererPrimRgbTexel0AlphaGen, sNdsRendererHardwarePrimRgbTexel0AlphaName;
static struct { u32 gen, name; } sNdsRendererPrimRgbTexel0AlphaParked;
static u32 sNdsEntryPartsAlphaTest;
static gl_texture_data images[64];
static void *image_ptrs[64];
static struct { struct { void **data; } texturePtrs; } glGlobalData = { { image_ptrs } };
#define ndsRendererEntryPartPalette(image) ((image)->palette)
#define ndsRendererHardwareFogStateKey(stats) ((stats)->fog)
#define ndsRendererEntryPartLoadProjection(draw) ((void)(draw))
#define ndsRendererHardwareFighterSetMatrixMode(m) ((void)0)
static const NDSRendererMatrix20p12 *loaded;
static NDSRendererMatrix20p12 loaded_copy;
#define ndsRendererHardwareFighterLoadModelviewWorldScaled(m) (loaded = (m), loaded_copy = *(m))
static u32 port[8192], port_words;
#define GFX_FIFO port[port_words++]
'''
MAIN = r'''
static u32 graded_serial = 5u, graded_used;
static u32 ndsGradedQuadRow(u32 name, u32 *serial) { *serial = graded_serial; return (name == 40u) ? 3u : 0xffffffffu; }
static u32 ndsGradedQuadStands(u32 row, u32 name, u32 serial) { return row == 3u && name == 40u && serial == graded_serial; }
static void ndsGradedQuadUse(u32 row) { graded_used = row; }
static void ndsRendererNativeQuadGuardDepth(NDSRendererMatrix20p12 *view, s32 radius) { view->m[3][2] += radius; }

typedef struct { u32 color, tex; s16 x, y, z; } Corner;
static Corner out[1024]; static u32 outs, attr[4];
/* The packed port: four commands a word, then their parameters. */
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
            default: attr[(command == 0x40u) ? 3u : command - 0x29u] = a; vertex = 0u; break;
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
static const NDSListRecord *draw(const NDSListRecord *record)
{
    static NDSRendererMatrix20p12 view; const NDSEntryPartDraw d = { NULL, &view };
    port_words = 0u; loaded = NULL; ndsRendererListRecordDraw(record, &d); decode();
    return record;
}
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
    assert(ndsRendererListRecordFind(key) == NULL && ndsRendererListRecordOpen(key) == FALSE);
    assert(ndsRendererListRecordClose(TRUE, &never) == NULL && never == FALSE);
    for (t = 0u; t < 400u; t++) {
        const u32 triangles = 1u + (u32)rand() % 8u, textured = (u32)rand() & 1u;
        key[0] += 0x9e3779b1u; key[1] += 0x3c6ef372u;
        if (NDS_LIST_RECORD_POOL - sNdsListWordsUsed < 200u) sNdsListRecordsFull = 1u;
        sNdsRendererHardwareFrameSerial += 200u;    /* a full table is emptied here */
        (void)ndsRendererListRecordFind(key); (void)ndsRendererListRecordOpen(key);
        assert(ndsRendererListRecordOpen(key) != FALSE);
        bind(t & 7u, 1u + (t & 31u)); sNdsRendererHardwareTextureCache[t & 7u].key_generation = t + 1u;
        stats.othermode_l = t & 1u; stats.blend_color = 0x90u;
        emit(triangles, textured, 0x1f0080u + t);
        made = ndsRendererListRecordClose(TRUE, &never);
        assert(made != NULL && made->triangle_count == triangles && made->guard == 0u && ndsRendererListRecordFind(key) == made);
        draw(made);
        assert(outs == triangles * 3u && attr[0] == 0x1f0080u + t && attr[3] == GL_TRIANGLES);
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
    (void)ndsRendererListRecordFind(key); (void)ndsRendererListRecordOpen(key); assert(ndsRendererListRecordOpen(key) != FALSE);
    bind(2u, 9u); emit(2u, TRUE, 1u); record = ndsRendererListRecordClose(TRUE, &never);
    assert(ndsRendererListRecordFind(key) == record);
    sNdsRendererHardwareTextureCache[2].key_generation++;
    assert(ndsRendererListRecordFind(key) == NULL && ndsRendererListRecordOpen(key) != FALSE);
    emit(1u, TRUE, 1u); made = ndsRendererListRecordClose(TRUE, &never);
    assert(made != record && ndsRendererListRecordFind(key) == made);
    /* The two kinds of picture outside the cache; the quads that stand in front. */
    key[0] ^= 2u; key[1] ^= 0x10000u; sNdsRendererHardwareFrameSerial += 200u;
    (void)ndsRendererListRecordFind(key); (void)ndsRendererListRecordOpen(key); assert(ndsRendererListRecordOpen(key) != FALSE);
    sNdsRendererHardwareActiveTextureEntry = NULL; sNdsRendererHardwareBoundTextureName = 30u;
    sNdsRendererHardwarePrimRgbTexel0AlphaName = 30u; sNdsRendererPrimRgbTexel0AlphaGen = 4u; emit(1u, TRUE, 1u);
    sNdsRendererHardwareBoundTextureName = 40u; emit(1u, TRUE, 1u); sNdsListRecording.guard = 77u;
    record = ndsRendererListRecordClose(TRUE, &never);
    assert(record != NULL && record->texture_count == 2u && record->guard == 77u && ndsRendererListRecordFind(key) == record);
    draw(record); assert(outs == 6u && graded_used == 3u && loaded_copy.m[3][2] == 77);
    sNdsRendererPrimRgbTexel0AlphaParked.gen = 4u; sNdsRendererPrimRgbTexel0AlphaParked.name = 30u; sNdsRendererPrimRgbTexel0AlphaGen = 5u;
    assert(ndsRendererListRecordFind(key) == record);       /* parked is still there */
    sNdsRendererPrimRgbTexel0AlphaParked.gen = 6u; assert(ndsRendererListRecordFind(key) == NULL);
    sNdsRendererPrimRgbTexel0AlphaParked.gen = 4u; graded_serial++; assert(ndsRendererListRecordFind(key) == NULL);
    /* Alpha 0: a record that draws nothing. */
    key[0] ^= 4u; key[1] ^= 0x20000u; (void)ndsRendererListRecordOpen(key); assert(ndsRendererListRecordOpen(key) != FALSE);
    sNdsListRecording.calls++; record = ndsRendererListRecordClose(TRUE, &never);
    assert(record != NULL && record->word_count == 0u); draw(record); assert(port_words == 0u && loaded == NULL);
    /* No record will hold these: one that never reached an emitter, a picture
     * nobody can prove, fog. A declined draw says nothing about the list. */
    for (t = 0u; t < 4u; t++) {
        key[0] ^= 8u << t; key[1] ^= 0x40000u << t; (void)ndsRendererListRecordOpen(key); assert(ndsRendererListRecordOpen(key) != FALSE);
        sNdsRendererHardwareActiveTextureEntry = NULL; sNdsRendererHardwareBoundTextureName = (t == 1u) ? 12u : 0u;
        stats.fog = (t == 2u); if (t != 0u) emit(1u, (t == 1u), 1u);
        assert(ndsRendererListRecordClose(t != 3u, &never) == NULL && never == (t != 3u)); stats.fog = 0u;
        assert(ndsRendererListRecordFind(key) == NULL);
    }
    /* Another battle: nothing of this one stands. */
    key[0] ^= 1u << 20; key[1] ^= 1u << 25; (void)ndsRendererListRecordOpen(key); assert(ndsRendererListRecordOpen(key) != FALSE);
    emit(1u, FALSE, 1u); assert(ndsRendererListRecordClose(TRUE, &never) != NULL && ndsRendererListRecordFind(key) != NULL);
    gNdsTaskmanHeapGeneration++; assert(ndsRendererListRecordFind(key) == NULL);
    /* A full table is emptied two seconds later, not sooner. */
    (void)ndsRendererListRecordOpen(key);
    for (i = 0u; i < NDS_LIST_RECORDS; i++) {
        key[0] += 0x9e3779b1u; key[1] += 0x3c6ef372u; (void)ndsRendererListRecordOpen(key); assert(ndsRendererListRecordOpen(key) != FALSE);
        emit(1u, FALSE, 1u); assert(ndsRendererListRecordClose(TRUE, &never) != NULL);
    }
    key[0] += 0x9e3779b1u; key[1] += 0x3c6ef372u; (void)ndsRendererListRecordOpen(key);
    assert(ndsRendererListRecordOpen(key) == FALSE);
    sNdsRendererHardwareFrameSerial += NDS_LIST_RECORD_FLUSH_FRAMES - 1u; (void)ndsRendererListRecordFind(key);
    assert(ndsRendererListRecordOpen(key) == FALSE);
    sNdsRendererHardwareFrameSerial += 1u; (void)ndsRendererListRecordFind(key);
    assert(ndsRendererListRecordOpen(key) != FALSE);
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
