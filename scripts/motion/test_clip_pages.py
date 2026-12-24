"""The directory of the added fighters' clips (the P4 clip stream, src/nds/nds_reloc_assets.c), in pages of 512 bytes.

A VS battle keeps the pages its fighters' motions lie in. Until 24 December 2026 a page was taken from the battle's heap when
a clip in it was first asked for, and the read-ahead asks in idle time, for clips that followed in earlier matches as well. On
one of two linked consoles it took a page for a fighter of the match before, and all that was made after that lay 512 bytes
further on than on the other. Now the load takes them all, and the match none.

The code runs here on the PC, from a pack of its own: an allocation outside a load ends the test."""
from pathlib import Path
import re
import shutil
import subprocess

import pytest

ROOT = Path(__file__).resolve().parents[2]
ASSETS, CONTENTS = 'src/nds/nds_reloc_assets.c', 'src/port/nds_p4.c'

FRAME = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32;
enum { FALSE, TRUE, NITROROM_ROOT_DIR = 0xf000 };
typedef struct { int none; } NitroRom;
typedef struct { u8 *start, *end, *ptr; } SYMallocRegion;
static struct { u32 word[8], row[5004][2]; u8 clips[1024]; } pack;
static u8 arena[65536] __attribute__((aligned(512))), lent[8192] __attribute__((aligned(512)));
static SYMallocRegion gSYTaskmanGeneralHeap;
static NitroRom rom;
static u32 lent_used, lent_bytes, loading, versus = 1, reads, one_in, taken[64], takes, seed = 1, rests;
static volatile u32 gNdsTaskmanHeapGeneration, gNdsRelocAssetFighterStreamMisses, gNdsRelocAssetFighterStreamFailures, gNdsRelocAssetFighterStreamReads;
static u32 chance(u32 n) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) % n; }
static NitroRom *nitroromGetSelf(void) { return &rom; }
static int nitroromResolvePath(NitroRom *r, int dir, const char *path) { (void)r; (void)dir; (void)path; return 5; }
static u32 nitroromGetFileSize(NitroRom *r, u16 file) { (void)r; (void)file; return pack.word[2]; }
static u32 nitroromGetFileOffset(NitroRom *r, u16 file) { (void)r; (void)file; return 0x40000u; }
static u32 ndsSceneIsVSBattle(void) { return versus; }
static u32 ndsCardRests(u32 at, u32 bytes) { (void)at; (void)bytes; return (rests != 0u) && (chance(2u) != 0u); }
static bool ndsRelocReadMotion(NitroRom *r, u16 file, u32 at, void *to, u32 bytes) {
    (void)r; (void)file; reads++;
    assert(at + bytes <= sizeof(pack));
    if ((one_in != 0u) && (chance(one_in) == 0u)) { memset(to, 0xee, bytes); return false; }
    memcpy(to, (const u8 *)&pack + at, bytes);
    return true;
}
/* What a load takes: how much, and from where. */
static void take(u32 what) { assert(loading != 0u && "taken in the match"); assert(takes < 64u); taken[takes++] = what; }
static void *ndsVSBattleOverlayTryAlloc(size_t bytes, u32 align) {
    lent_used = (lent_used + align - 1u) & ~(align - 1u);
    if (lent_used + bytes > lent_bytes) return NULL;
    take(lent_used); lent_used += bytes;
    return lent + lent_used - bytes;
}
static u32 ndsSyMallocWouldFit(const SYMallocRegion *r, size_t bytes, u32 align) { (void)align; return (size_t)(r->end - r->ptr) >= bytes; }
static void *syTaskmanMalloc(size_t bytes, u32 align) {
    SYMallocRegion *r = &gSYTaskmanGeneralHeap;
    r->ptr = r->start + (((u32)(r->ptr - r->start) + align - 1u) & ~(align - 1u)); take(0x10000u + (u32)(r->ptr - r->start)); r->ptr += bytes;
    assert(r->ptr <= r->end);
    return r->ptr - bytes;
}
'''
PLAY = r'''
enum { FIRST = 0x854, ROWS = 5004, SECTORS = 79 };
static u16 motion[4096]; static u32 motions;

static void make_pack(void) {
    const u32 data = (sizeof(pack) + 511u) & ~511u;
    const u32 head[8] = { NDS_FTANIM_STREAM_MAGIC, NDS_FTANIM_STREAM_VERSION, data + ROWS * 64u, ROWS, FIRST, FIRST + ROWS - 1u, 32u, data };
    memcpy(pack.word, head, sizeof(head));
    /* One in five is no clip of the pack's: its row is empty. */
    for (u32 i = 0u; i < ROWS; i++) if (i % 5u != 3u) { pack.row[i][0] = data + i * 64u; pack.row[i][1] = 16u + (i * 7u) % 48u; }
}
/* A match: some fighters, each with clips in a few sectors (the header is as long as four rows); now and then one of the cast's. */
static void choose(u32 fighters, u32 sectors) {
    for (motions = 0u; fighters-- != 0u;) for (u32 s = 1u + chance(sectors), k; s-- != 0u;) {
        const u32 sector = chance(SECTORS);
        for (k = 0u; k < 40u; k++) motion[motions++] = (u16)((chance(9u) == 0u) ? chance(FIRST) : FIRST + ((sector == 0u) ? chance(60u) : (sector * 64u - 4u + chance(64u)) % ROWS));
    }
}
static void load(u32 heap_bytes, u32 lent_most) {
    gNdsTaskmanHeapGeneration++;
    gSYTaskmanGeneralHeap.start = gSYTaskmanGeneralHeap.ptr = arena; gSYTaskmanGeneralHeap.end = arena + heap_bytes;
    lent_used = takes = 0u; lent_bytes = lent_most; loading = 1u;
    memset(lent, 0xa5, sizeof(lent)); memset(arena, 0xa5, sizeof(arena));
    for (u32 i = 0u; i < motions; i++) ndsRelocAssetFighterStreamKnow(motion[i]);
    loading = 0u;
}
static void ask(u32 id) {
    NDSFtAnimStreamClip clip = { 0u, 0u, 0u };
    const s32 there = ndsRelocAssetP4StreamEntry(id, &clip);
    const u32 row = id - FIRST;
    if (there == FALSE) { assert(one_in != 0u || id < FIRST || row >= ROWS || pack.row[row][1] == 0u); return; }
    assert(row < ROWS && clip.offset == pack.row[row][0] && clip.size == pack.row[row][1]);
}
/* What the ticks ask for and what the read-ahead thinks of: a clip of this match's, or any at all. */
static void match(u32 asks) { while (asks-- != 0u) ask((chance(3u) != 0u && motions != 0u) ? motion[chance(motions)] : chance(FIRST + ROWS + 50u)); }
'''


def stream(assets):
    """The clip stream's part of the file, whole, and the types and helpers before it that it uses."""
    def part(first, last):
        a = assets.index(first)
        return assets[a:assets.index(last, a)]
    return part('#define NDS_FTANIM_STREAM_MAGIC', '#define NDS_FTANIM_STREAM_DIR_MAX_ENTRIES') + \
        part('/* FALSE for an empty row, or one that leaves the pack. */', 'static void ndsFtAnimStreamClipOfDir') + \
        part('/* THE P4 CLIP STREAM', '/* ndsRelocAssetLoadFighterStreamClip for an id past the cast')


def run_c(folder, main, change=None):
    compiler = next((c for c in map(shutil.which, ('gcc', 'clang', 'cc')) if c), None)
    assert compiler, 'host C compiler required'
    code = stream((ROOT / ASSETS).read_text(encoding='utf-8'))
    if change is not None:
        assert code.count(change[0]) == 1
        code = code.replace(*change)
    (folder / 'test.c').write_text(FRAME + code + PLAY + 'int main(void) { make_pack();\n' + main + '\nreturn 0; }\n', encoding='utf-8')
    built = subprocess.run([compiler, '-std=gnu11', '-O1', '-g', '-w', str(folder / 'test.c'), '-o', str(folder / 'test.exe')], text=True, capture_output=True)
    if built.returncode:
        raise RuntimeError(built.stderr)        # not what test_a_mistake_is_noticed looks for
    ran = subprocess.run([str(folder / 'test.exe')], text=True, capture_output=True, timeout=300)
    assert ran.returncode == 0, ran.stdout + ran.stderr
    return ran.stdout


def test_the_match_takes_nothing(tmp_path, change=None):
    run_c(tmp_path, r'''
    for (u32 i = 0u; i < 400u; i++) {
        choose(1u + chance(4u), 6u);
        one_in = (i % 3u == 1u) ? 4u : 0u; rests = i % 3u;
        load((i % 5u == 4u) ? 0u : sizeof(arena), chance(9u) * 1000u);
        match(3000u);
    }''', change)


def test_what_the_load_takes_goes_by_the_match_alone(tmp_path):
    """Not by the card, which gives every sector or refuses some, nor by the matches before."""
    run_c(tmp_path, r'''
    for (u32 i = 0u; i < 200u; i++) {
        const u32 room = chance(5000u), start = chance(1u << 24); u32 first[64], n = 0u;
        for (u32 console = 0u; console < 4u; console++) {
            one_in = rests = 0u;
            if (console & 1u) { choose(4u, 6u); load(sizeof(arena), 3000u); match(200u); }          /* another match before */
            if (console & 2u) { one_in = 3u; rests = 1u; }
            seed = start; choose(4u, 5u); load(sizeof(arena), room);
            if (console == 0u) { n = takes; memcpy(first, taken, sizeof(first)); assert(n != 0u); }
            assert(takes == n && !memcmp(taken, first, n * sizeof(u32)));
        }
    }''')


def test_the_match_reads_no_row_of_its_own(tmp_path):
    run_c(tmp_path, r'''
    for (u32 i = 0u; i < 100u; i++) {
        choose(4u, 6u); load(sizeof(arena), 4096u);
        assert(takes <= NDS_FTANIM_P4_PAGES);
        reads = 0u; for (u32 k = 0u; k < motions; k++) ask(motion[k]);
        assert(reads == 0u);
        ask(FIRST + chance(ROWS)); assert(reads <= 1u);
    }''')


def test_a_page_the_card_did_not_give_is_read_later(tmp_path):
    run_c(tmp_path, r'''
    choose(4u, 5u); ndsRelocAssetOpenP4Stream();
    one_in = 1u; load(sizeof(arena), 0u); assert(takes != 0u);          /* refuses all */
    one_in = 0u; reads = 0u;
    for (u32 round = 0u; round < 3u; round++) for (u32 k = 0u; k < motions; k++) ask(motion[k]);
    assert(reads == takes);''')


def test_more_sectors_than_pages_and_no_room(tmp_path):
    run_c(tmp_path, r'''
    for (motions = 0u; motions < 40u; motions++) motion[motions] = FIRST + motions * 64u;
    load(sizeof(arena), 0u); assert(takes == NDS_FTANIM_P4_PAGES); match(5000u);
    load(NDS_FTANIM_P4_PAGE_KEEP_FREE, 0u); assert(takes == 0u); match(5000u);
    versus = 0u; load(sizeof(arena), sizeof(lent)); assert(takes == 0u); match(5000u);''')


def functions(text):
    """name -> its body, for each function defined in a source file."""
    return {m[1]: m[2] for m in re.finditer(r'^(?!static inline|typedef|#)[\w *]+?\b(\w+)\([^;{}]*\)\n\{\n(.*?)^\}', text, re.M | re.S)}


def test_only_the_load_comes_to_the_place_that_takes(tmp_path):
    """From the read-ahead there is no way to it: the tables' load is all that calls it."""
    assets, contents = ((ROOT / f).read_text(encoding='utf-8') for f in (ASSETS, CONTENTS))
    calls = lambda text, name: {f for f, body in functions(text).items() if re.search(r'\b%s\(' % name, body)}
    code = stream(assets)
    assert calls(code, 'syTaskmanMalloc') == calls(code, 'ndsVSBattleOverlayTryAlloc') == {'ndsRelocAssetP4StreamTakePage'}
    assert calls(assets, 'ndsRelocAssetP4StreamTakePage') == {'ndsRelocAssetFighterStreamKnow'}
    assert calls(contents, 'ndsRelocAssetFighterStreamKnow') == {'ndsP4KnowClips'}
    assert calls(contents, 'ndsP4KnowClips') == {'ndsP4LoadTables', 'ndsP4KirbyMatchData'}
    others = [p for folder in ('src', 'include') for p in (ROOT / folder).rglob('*.[chi]*') if p not in (ROOT / ASSETS, ROOT / CONTENTS)]
    named = [p.name for p in others if 'ndsRelocAssetFighterStreamKnow' in p.read_text(encoding='utf-8', errors='replace')]
    assert named == ['nds_reloc_assets.h']


@pytest.mark.parametrize('change', (
    # a page for whoever asks, as it was
    ('    NDSFtAnimP4Page *const page = ndsRelocAssetP4StreamPage(sector);\n',
     '    ndsRelocAssetP4StreamTakePage(sector);\n    NDSFtAnimP4Page *const page = ndsRelocAssetP4StreamPage(sector);\n'),
    # what the card refused counts as read
    ('    if (page->read == FALSE)\n', '    if (page->read == FALSE && (page->read = TRUE))\n')))
def test_a_mistake_is_noticed(tmp_path, change):
    with pytest.raises(AssertionError):
        test_the_match_takes_nothing(tmp_path, change)
