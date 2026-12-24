"""Textures that wait for their retrace (UNDER A PICTURE, src/nds/nds_platform_gl_wraps.c),
compiled here with a video memory that takes nothing while the engine has it: each picture
is shown with its own uploads in place, whatever a frame wants and however many wait."""
import re
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(REPO / 'scripts/menus'), str(REPO / 'scripts/stages')]
from source_test_helpers import braced, function                    # noqa: E402
from test_stage_previews import compiled                            # noqa: E402

SOURCE = (REPO / 'src/nds/nds_platform_gl_wraps.c').read_text(encoding='utf-8')

PROGRAM = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32; typedef volatile u8 vu8;
#define TRUE 1
#define FALSE 0
#define NDS_COLD
#define NDS_FREEZE_DIAGNOSTICS_VBLANK_WAIT() ((void)0)
#define NDS_GL_LATER_LAB(statement) (statement)
#define VRAM_ENABLE 0x80u
#define CHECK(x) do { if (!(x)) { printf("line %d: %s (frame %u)\n", __LINE__, #x, frame); exit(1); } } while (0)
/* Banks A to D of 128 KB, E of 64, F and G of 16, as the CPU sees them. */
static _Alignas(32) u8 vram[0x98000], want[0x98000];
#define VRAM_A ((u16 *)(void *)vram)
#define VRAM_E ((u16 *)(void *)(vram + 0x80000))
#define VRAM_F ((u16 *)(void *)(vram + 0x90000))
#define VRAM_G ((u16 *)(void *)(vram + 0x94000))
static vu8 registers[7] = { 0x83, 0x8b, 0x93, 0x9b, 0x82, 0x83, 0x8b };
#define VRAM_A_CR registers[0]
static u32 frame, in_retrace, loading, gNdsGlLaterWaits;
static s32 ndsPlatformSceneLoading(void) { return (s32)loading; }
static void swiWaitForVBlank(void);
static u32 bank(u32 at) { return at < 0x80000 ? at >> 17 : at < 0x90000 ? 4 : at < 0x94000 ? 5 : 6; }
static void armCopyMem32(void *to, const void *from, size_t bytes)
{
    const u32 at = (u32)((u8 *)to - vram); u32 i;

    CHECK((in_retrace != 0u) && ((bytes & 3u) == 0u) && ((at & 3u) == 0u));
    for (i = bank(at); i <= bank(at + (u32)bytes - 1u); i++) CHECK(registers[i] == VRAM_ENABLE);
    memcpy(to, from, bytes);
}
/* DEFINES */
/* STRUCTS */
/* FUNCTIONS */

/* What each frame's uploads are, and which frames wait to be shown. */
typedef struct Wish { u32 at, bytes, seed; } Wish;
typedef struct Frame { u32 made, count; Wish wish[24]; } Frame;
static Frame queue[2], now;
static u32 sealed, shown, seed = 7u;
static u32 dice(u32 n) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) % n; }
static void fill(u8 *to, u32 bytes, u32 s) { u32 i; for (i = 0u; i < bytes; i++) to[i] = (u8)((s * 167u) + (i * 31u) + (i >> 7)); }
static void apply(const Frame *f) { u32 i; for (i = 0u; i < f->count; i++) fill(want + f->wish[i].at, f->wish[i].bytes, f->wish[i].seed); }
static u32 early;       /* the game has put what waits in place itself */

static void show(void)
{
    static const u8 mapped[7] = { 0x83, 0x8b, 0x93, 0x9b, 0x82, 0x83, 0x8b };
    const Frame *f = &queue[shown & 1u];

    in_retrace = 1u;
    ndsPlatformGlLaterCommit(f->made);
    in_retrace = 0u;
    apply(f);
    shown++;
    CHECK(memcmp((const void *)registers, mapped, sizeof(mapped)) == 0);
    /* Its own are there and, but for a wait, nobody else's yet. */
    if (early == 0u) CHECK(memcmp(vram, want, sizeof(vram)) == 0);
}

static void swiWaitForVBlank(void)
{
    if (sealed != shown) show();
    in_retrace = 1u;            /* the game goes on in the same one */
    early = 1u;
}

int main(void)
{
    static _Alignas(32) u8 ring[/* RING */];
    static u8 texels[40000];
    u32 waits = 0u, whole = 0u, rooms = 0u, i, k;

    ndsPlatformGlLaterSetBuffer(ring, sizeof(ring));
    CHECK((ndsPlatformGlLaterRoom(64u) != NULL) && (ndsPlatformGlLaterHasRoom(sizeof(ring)) != FALSE));
    loading = 1u; CHECK((ndsPlatformGlUnderPicture() == FALSE) && (ndsPlatformGlLaterRoom(64u) == NULL) && (ndsPlatformGlLaterCopy(vram, texels, 64u) == FALSE)); loading = 0u;
    for (frame = 0u; frame < 60000u; frame++)
    {
        const u32 heavy = dice(16u) == 0u, sheet = dice(3u) == 0u;

        now.count = 0u;
        for (k = dice(4u) ? dice(5u) : dice(24u); k != 0u; k--)
        {
            Wish *w = &now.wish[now.count];
            u32 bytes = (dice(3u) ? 8u << dice(4u) : 512u << dice(heavy ? 7u : 3u)), palette = bytes <= 128u;

            /* A place nobody shows or waits for: each frame has a part of the memory of its own. */
            w->bytes = bytes; w->seed = seed;
            w->at = palette ? 0x90000u + ((frame & 3u) << 13) + (now.count * 128u)
                            : ((frame & 3u) << 17) + dice(4u) * 0x8000u;
            if (dice(9u) == 0u) { w->at = 0x20000u - (bytes & ~31u) / 2u; w->bytes &= ~31u; if (w->bytes == 0u) continue; if (frame & 3u) continue; }
            for (i = 0u; i < now.count; i++) if ((now.wish[i].at < w->at + w->bytes) && (w->at < now.wish[i].at + now.wish[i].bytes)) break;
            if (i != now.count) continue;
            fill(texels, w->bytes, w->seed);
            whole += (w->bytes > sizeof(ring));
            /* (Every second frame's as the fighters' own copy asks for it.) */
            if (frame & 1u) CHECK(ndsPlatformGlLaterCopy(vram + w->at, texels, w->bytes) != FALSE);
            else ndsPlatformGlLater(vram + w->at, texels, w->bytes, FALSE);
            in_retrace = 0u;
            memset(texels, 0xee, w->bytes);     /* the caller's memory is free again */
            now.count++;
        }
        if (sheet && ndsPlatformGlLaterHasRoom(8192u + 512u) && now.count < 23u)
        {
            Wish *w = &now.wish[now.count++];
            u8 *room = ndsPlatformGlLaterRoom(8192u);

            CHECK((room >= ring) && (room + 8192u <= ring + sizeof(ring)));
            w->at = ((frame & 3u) << 17) + 0x1c000u; w->bytes = 8192u; w->seed = seed;
            fill(room, 8192u, w->seed);
            i = gNdsGlLaterWaits;
            ndsPlatformGlLater(vram + w->at, room, 8192u, FALSE);
            CHECK(i == gNdsGlLaterWaits); rooms++;
            in_retrace = 0u;
        }
        now.made = ndsPlatformGlLaterMade();
        while (sealed - shown == 2u) show();
        queue[sealed & 1u] = now; sealed++;
        while ((sealed != shown) && dice(2u)) show();
        if (early != 0u)
        {
            waits++;
            while (sealed != shown) show();
            early = 0u;
            CHECK(memcmp(vram, want, sizeof(vram)) == 0);
        }
    }
    while (sealed != shown) show();
    CHECK(memcmp(vram, want, sizeof(vram)) == 0);
    /* 16-bit colour gets its top bit, and what still waits at a battle's end goes in first. */
    memset(texels, 0, 64u);
    ndsPlatformGlLater(vram, texels, 64u, TRUE);
    ndsPlatformGlLaterSetBuffer(NULL, 0u);
    for (i = 0u; i < 32u; i++) CHECK(((u16 *)(void *)vram)[i] == 0x8000u);
    CHECK((ndsPlatformGlUnderPicture() == FALSE) && (ndsPlatformGlLaterHasRoom(1u << 20) != FALSE));
    printf("%u waits, %u larger than the ring, %u rooms", waits, whole, rooms);
    return ((waits > 100u) && (whole > 100u) && (rooms > 1000u)) ? 0 : 2;
}
'''


def test_each_picture_has_its_uploads(tmp_path):
    host = (REPO / 'src/port/taskman_seam_battle_host.c').read_text(encoding='utf-8')
    ring = eval(re.search(r'^#define NDS_BATTLE_UPLOADS_BYTES \((.*)\)$', host, re.M)[1].replace('u', ''))
    names = ('UnderPicture', 'LaterFits', 'LaterTake', 'LaterHasRoom', 'LaterRoom', 'LaterMade', 'BankOf', 'LaterPlace',
             'LaterCommit', 'LaterWait', 'LaterSetBuffer', 'Later', 'LaterCopy')
    text = PROGRAM.replace('/* DEFINES */', ''.join(re.findall(r'^#define NDS_GL_LATER_COPIES .*\n', SOURCE, re.M)))
    text = text.replace('/* STRUCTS */', braced(SOURCE, r'typedef struct NDSGlLaterCopy$', True) + '\n' +
                        re.search(r'^static struct\n\{\n    u8 \*ring;.*?^\} sNdsGlLater;', SOURCE, re.M | re.S)[0])
    text = text.replace('/* FUNCTIONS */', '\n'.join(function(SOURCE, f'ndsPlatformGl{n}') for n in names))
    program = compiled(tmp_path, 'later', text.replace('/* RING */', str(ring)))
    ran = subprocess.run([str(program)], capture_output=True, text=True)
    assert ran.returncode == 0, ran.stdout[-2000:]


FULL = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
typedef uint32_t u32;
#define NDS_COLD
/* libnds's lists (videoGL.h): node 0 and 1 are the neighbours in memory, 2 and 3 those in the list of the free or the taken. */
typedef struct s_SingleBlock { u32 indexOut; struct s_SingleBlock *node[4]; } s_SingleBlock;
typedef struct { s_SingleBlock *firstBlock, *firstEmpty; } s_vramBlock;
static struct { s_vramBlock *vramBlocks[2]; } glGlobalData;
#define CHECK(x) do { if (!(x)) { printf("line %d: %s (step %u)\n", __LINE__, #x, step); exit(1); } } while (0)
/* FUNCTIONS */
#define COUNT 12u
static s_SingleBlock blocks[2][COUNT];
static s_vramBlock memory[2];
static u32 step;

static void take(s_vramBlock *m, s_SingleBlock *b)
{
    if (b->node[2]) b->node[2]->node[3] = b->node[3];
    if (b->node[3]) b->node[3]->node[2] = b->node[2];
    if (m->firstEmpty == b) m->firstEmpty = b->node[3];
    b->indexOut = 1u;
}
/* vramBlock__deallocateBlock, but for joining neighbours: the head moves only if it was the free block behind this one. */
static void give(s_vramBlock *m, s_SingleBlock *b)
{
    s_SingleBlock *before = b->node[0], *behind = b->node[1];

    while (before && before->indexOut) before = before->node[0];
    while (behind && behind->indexOut) behind = behind->node[1];
    b->node[2] = before; b->node[3] = behind; b->indexOut = 0u;
    if (before) before->node[3] = b;
    if (behind) { behind->node[2] = b; if (m->firstEmpty == behind) m->firstEmpty = b; }
}
int main(void)
{
    u32 i, k, seed = 3u, lost = 0u;

    ndsPlatformGlFindFree();        /* before libnds has any */
    for (k = 0u; k < 2u; k++)
    {
        for (i = 0u; i < COUNT; i++) { blocks[k][i].node[0] = blocks[k][i].node[2] = i ? &blocks[k][i - 1u] : NULL; blocks[k][i].node[1] = blocks[k][i].node[3] = (i + 1u < COUNT) ? &blocks[k][i + 1u] : NULL; }
        memory[k].firstBlock = memory[k].firstEmpty = blocks[k]; glGlobalData.vramBlocks[k] = &memory[k];
    }
    for (step = 0u; step < 200000u; step++)
    {
        s_vramBlock *m; s_SingleBlock *b; u32 found = 0u, there = 0u;

        seed = seed * 1664525u + 1013904223u; k = (seed >> 9) & 1u; m = &memory[k];
        b = &blocks[k][(seed >> 12) % COUNT];
        /* (Mostly full: three want a block for each that gives one back.) */
        if (b->indexOut && ((seed >> 20) & 3u)) continue;
        if (b->indexOut) { give(m, b); lost += (m->firstEmpty == NULL); ndsPlatformGlFindFree(); } else take(m, b);
        for (b = m->firstEmpty; b != NULL; b = b->node[3]) { CHECK(b->indexOut == 0u); found++; CHECK(found <= COUNT); }
        for (i = 0u; i < COUNT; i++) there += (blocks[k][i].indexOut == 0u);
        CHECK(found == there);
    }
    printf("%u times the head was lost", lost);
    return (lost > 1000u) ? 0 : 2;
}
'''


def test_a_full_memory_gets_its_free_blocks_back(tmp_path):
    text = FULL.replace('/* FUNCTIONS */', '\n'.join(function(SOURCE, f'ndsPlatformGl{n}') for n in ('FindFreeIn', 'FindFree')))
    ran = subprocess.run([str(compiled(tmp_path, 'full', text))], capture_output=True, text=True)
    assert ran.returncode == 0, ran.stdout[-2000:]
    print(ran.stdout)
