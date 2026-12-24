"""src/nds/nds_load_ahead.c on the PC, against an ARM7 that is always about to write.

The module is compiled whole. Its peer here takes requests as the ARM7 does, a
part of 8 KB at a time and at random moments, and the heap below the buffer
grows at random moments too. Every byte a scene gets is held against the ROM,
and a write to memory that was given back ends the test."""
from pathlib import Path
import shutil
import subprocess
import tempfile

import pytest

ROOT = Path(__file__).resolve().parents[2]

CALICO = r"""
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint16_t u16;
typedef struct NitroRom { u16 num_files; } NitroRom;
#define ticksFromUsec(us_) ((us_) / 2u)
static void arm7(void);
static uint32_t now;
static uint32_t tickGetCount(void) { arm7(); return now += 3u; }
NitroRom *nitroromGetSelf(void);
bool nitroromReadFile(NitroRom *rom, u16 file, uint32_t at, void *to, uint32_t bytes);
uint32_t nitroromGetFileSize(NitroRom *rom, u16 file);
uint32_t nitroromGetFileOffset(NitroRom *rom, u16 file);
"""

PEER = r"""
#define ROM_BYTES (1024u * 1024u)
#define HEAP_BYTES (512u * 1024u)
static uint8_t rom_data[ROM_BYTES], heap[HEAP_BYTES] __attribute__((aligned(32)));
static uint8_t *heap_ptr, *lent;            /* the cursor; where the lent bytes begin */
static uint8_t *(*yield)(uint8_t *);
static uint32_t random_state = 1u, bad_sector, loads_at, refusals, writes, stops;
static NitroRom the_rom = { 77 };
volatile uint32_t gNdsAudioStorageWaitTicks64;
uint32_t gNdsCardOptional;
static uint32_t rnd(uint32_t n) { random_state = random_state * 1664525u + 1013904223u; return (random_state >> 8) % n; }

static struct { NdsAudioStorageRequest *line; uint32_t offset, bytes; uint8_t *to; } queue[NDS_AUDIO_STORAGE_AHEAD_MAX];
static uint32_t queued, done_bytes;
static int lose_all;                        /* what is sent is never seen */

static void answer(uint32_t i, uint32_t status) {
    queue[i].line->reserved[1] = NDS_AUDIO_STORAGE_ASYNC_DONE | ndsAudioStorageReply(queue[i].line->sequence, status);
}
static void leave_all(uint32_t from) {
    for (uint32_t i = from; i < queued; i++) answer(i, NDS_AUDIO_STORAGE_STOPPED);
    queued = done_bytes = 0u;
}
static void part(void) {
    uint32_t n = queue[0].bytes - done_bytes, at = queue[0].offset + done_bytes;
    if (n > 8192u) n = 8192u;
    /* Only into what is lent. */
    assert(lent != NULL && queue[0].to + done_bytes >= lent && queue[0].to + done_bytes + n <= heap + HEAP_BYTES);
    writes++;
    if (bad_sector && at < (bad_sector + 1u) * 512u && at + n > bad_sector * 512u) {
        memset(queue[0].to + done_bytes, 0x77, n / 2u);
        answer(0u, NDS_AUDIO_STORAGE_IO_ERROR); refusals++; leave_all(1u); return;
    }
    memcpy(queue[0].to + done_bytes, rom_data + at, n);
    done_bytes += n;
    if (done_bytes < queue[0].bytes) return;
    answer(0u, NDS_AUDIO_STORAGE_OK); done_bytes = 0u; queued--;
    memmove(queue, queue + 1, queued * sizeof(queue[0]));
}
static uint32_t eager = 3u;
static void arm7(void) { if (queued && rnd(eager) == 0u) part(); }

int ndsAudioStorageReadAhead(NdsAudioStorageRequest *line, uint32_t offset, void *to, uint32_t bytes) {
    static uint32_t sequence;
    assert(((uintptr_t)line & 31u) == 0u && ((uintptr_t)to & 31u) == 0u && bytes && !(bytes & 511u) && !(offset & 511u));
    if (offset > ROM_BYTES || bytes > ROM_BYTES - offset) return 0;
    *line = (NdsAudioStorageRequest){ .operation = NDS_AUDIO_STORAGE_READ_CARD_AHEAD, .sequence = ++sequence & 0xffffu, .bytes = bytes };
    if (lose_all) return 1;
    assert(queued < NDS_AUDIO_STORAGE_AHEAD_MAX);
    queue[queued].line = line; queue[queued].offset = offset; queue[queued].to = to; queue[queued++].bytes = bytes;
    return 1;
}
int ndsAudioStorageAheadPoll(NdsAudioStorageRequest *line) {
    const uint32_t done = line->reserved[1];
    arm7();
    if (!(done & NDS_AUDIO_STORAGE_ASYNC_DONE)) return 0;
    return (done & 0xffu) == NDS_AUDIO_STORAGE_OK ? 1 : (done & 0xffu) == NDS_AUDIO_STORAGE_STOPPED ? 2 : -1;
}
/* A part that has begun is written to its end, and then nothing more. */
void ndsAudioStorageStopAhead(void) { stops++; if (queued && rnd(2u)) part(); leave_all(0u); }
int ndsAudioStorageIdles(void) { return queued == 0u; }

void *ndsTaskmanElasticTopLend(uint32_t bytes, uint32_t keep, uint8_t *(*give)(uint8_t *)) {
    if (lent != NULL || heap_ptr + bytes + keep > heap + HEAP_BYTES) return NULL;
    yield = give; return lent = heap + HEAP_BYTES - bytes;
}
void ndsTaskmanElasticTopReturn(void) { assert(queued == 0u); lent = NULL; }
/* The heap's one door: whoever allocates writes to all of it at once. */
static void allocate(uint32_t bytes) {
    if (heap_ptr + bytes > heap + HEAP_BYTES) return;
    if (lent != NULL && heap_ptr + bytes > lent) {
        uint8_t *const base = yield(heap_ptr + bytes);
        assert(base == NULL || (base >= heap_ptr + bytes && base < heap + HEAP_BYTES));
        if (base == NULL) assert(queued == 0u);
        lent = base;
        for (uint32_t i = 0u; i < queued; i++) assert(queue[i].to >= lent);
    }
    memset(heap_ptr, 0xa5, bytes); heap_ptr += bytes;
}
static void heap_is_its_own(void) { for (uint8_t *p = heap; p < heap_ptr; p++) assert(*p == 0xa5); }

NitroRom *nitroromGetSelf(void) { return &the_rom; }
int ndsAudioStorageFindFile(const char *path) { return strcmp(path, "loads.bin") ? -1 : 5; }
static uint32_t loads_bytes;
uint32_t nitroromGetFileSize(NitroRom *rom, u16 file) { assert(rom == &the_rom && file == 5u); return loads_bytes; }
uint32_t nitroromGetFileOffset(NitroRom *rom, u16 file) { assert(rom == &the_rom && file == 5u); return loads_at; }
bool nitroromReadFile(NitroRom *rom, u16 file, uint32_t at, void *to, uint32_t bytes) {
    assert(rom == &the_rom && file == 5u && at + bytes <= loads_bytes);
    memcpy(to, rom_data + loads_at + at, bytes); return true;
}

/* loads.bin with one list a key: `rows` words each, ended by 0. */
static uint32_t *file_words;
static uint32_t file_lists, file_at;
static void lists_begin(uint32_t lists, uint32_t turns) {
    loads_at = 512u * 1000u; file_words = (uint32_t *)(void *)(rom_data + loads_at);
    file_words[0] = 0x3153444cu; file_words[1] = 1000u; file_words[2] = 77u; file_words[3] = turns; file_words[4] = lists;
    file_lists = 0u; file_at = 5u + lists; loads_bytes = file_at * 4u;
}
static void list(uint32_t key, const uint32_t *rows, uint32_t count) {
    file_words[5u + file_lists++] = (key << 16) | file_at;
    file_words[file_at++] = count; memcpy(file_words + file_at, rows, count * 4u); file_at += count;
    loads_bytes = file_at * 4u;
}
#define ROW(sector_, count_, phase_) ((uint32_t)(sector_) | ((uint32_t)(count_) << 19) | ((uint32_t)(phase_) << 27))
static uint32_t card_reads, card_bytes;
/* A read of the scene's, as ndsAudioStorageReadCard makes it. */
static void scene_read(uint32_t offset, uint32_t bytes) {
    static uint8_t out[70000];
    uint32_t got = 0u;
    assert(bytes <= sizeof(out));
    memset(out, 0u, bytes);
    while (got < bytes) {
        uint32_t n = ndsLoadAheadTake(offset + got, out + got, bytes - got);
        assert(n <= bytes - got);
        if (n == 0u) {
            n = ndsLoadAheadMissing(offset + got, bytes - got);
            assert(n != 0u && n <= bytes - got);
            memcpy(out + got, rom_data + offset + got, n); card_reads++; card_bytes += n;
        }
        got += n;
    }
    assert(!memcmp(out, rom_data + offset, bytes));
}
static void fresh(uint32_t used) {
    ndsLoadAheadEnd(); assert(queued == 0u && lent == NULL);
    heap_ptr = heap; memset(heap, 0, sizeof(heap)); allocate(used);
    card_reads = card_bytes = writes = stops = refusals = bad_sector = 0u; eager = 3u; lose_all = 0;
}
static void rom_fill(void) { for (uint32_t i = 0u; i < ROM_BYTES; i++) rom_data[i] = (uint8_t)(i ^ (i >> 8) ^ (i >> 16) ^ (i * 7u)); }
"""


def run_c(main, flags=()):
    cc = next((shutil.which(c) for c in ("gcc", "clang", "cc") if shutil.which(c)), None)
    assert cc, "host C compiler required"
    (ROOT / "builds").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="load-ahead-", dir=ROOT / "builds") as tmp:
        tmp = Path(tmp)
        (tmp / "nds/arm9").mkdir(parents=True)
        (tmp / "calico.h").write_text(CALICO)
        (tmp / "nds/arm9/cache.h").write_text("")
        (tmp / "nds/nds_cold.h").write_text("#define NDS_COLD\n")
        (tmp / "nds/nds_card_errors.h").write_text("#include <stdint.h>\nextern uint32_t gNdsCardOptional;\n")
        source = tmp / "test.c"
        source.write_text(f'#include "{(ROOT / "src/nds/nds_load_ahead.c").as_posix()}"\n' + PEER + main)
        binary = tmp / "test.exe"
        build = subprocess.run([cc, "-std=gnu11", "-O2", "-g", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
                                "-I", str(tmp), "-I", str(ROOT / "include"), str(source), "-o", str(binary), *flags],
                               text=True, capture_output=True)
        if build.returncode:
            raise RuntimeError(build.stderr)        # not what test_the_tests_would_see_it looks for
        run = subprocess.run([str(binary)], text=True, capture_output=True, timeout=300)
        assert run.returncode == 0, run.stdout + run.stderr


def test_what_the_list_names_is_there_and_right():
    run_c(r"""
int main(void) {
    rom_fill();
    uint32_t rows[64], n = 0u;
    for (uint32_t i = 0u; i < 40u; i++) rows[n++] = ROW(10u + i * 20u, 1u + i % 18u, 0u);
    lists_begin(1u, 0u); list(0x116u, rows, n);
    const uint16_t keys[] = { 0x116u };
    for (uint32_t round = 0u; round < 30u; round++) {
        fresh(1000u); eager = 1u + round % 5u;
        ndsLoadAheadBegin(keys, 1u); assert(lent != NULL && queued != 0u);
        for (uint32_t i = 0u; i < 40u; i++) {
            const uint32_t at = (10u + i * 20u) * 512u, size = (1u + i % 18u) * 512u - round;
            scene_read(at, size < 1024u ? size : 1024u);        /* its header, */
            scene_read(at, size);                                /* and the file */
        }
        assert(card_reads == 0u && gNdsLoadAheadMissed == 0u);
        ndsLoadAheadEnd(); assert(lent == NULL); heap_is_its_own();
    }
    return 0;
}
""")


def test_any_reads_any_lists_and_a_growing_heap():
    """Nothing is wrong and nothing is written where it was given back, whatever the
    scene reads, however stale its lists are and whenever the heap grows."""
    run_c(r"""
int main(void) {
    rom_fill();
    static uint32_t rows[4][700];
    uint32_t taken = 0u, asked = 0u, given = 0u;
    for (uint32_t round = 0u; round < 1500u; round++) {
        const uint16_t keys[] = { 0x116u, 0x201u, 0x300u, 0x405u, 0x300u, 0x4ffu };
        fresh(rnd(330000u)); eager = 1u + rnd(12u);
        lists_begin(4u, round & 0xffu);
        for (uint32_t l = 0u; l < 4u; l++) {
            const uint32_t n = rnd(round % 7u ? 60u : 700u);
            for (uint32_t i = 0u; i < n; i++) rows[l][i] = ROW(rnd(990u), rnd(8u) ? 1u + rnd(6u) : rnd(200u), i * 9u / (n + 1u));
            list(keys[l], rows[l], n);
        }
        if (rnd(6u) == 0u) bad_sector = 1u + rnd(900u);
        ndsLoadAheadBegin(keys, 6u);
        const uint32_t held = lent != NULL;
        for (uint32_t i = 0u; i < 150u; i++) {
            const uint32_t l = rnd(4u);
            if (rnd(4u) && loads_bytes) {                       /* something a list names */
                const uint32_t row = rows[l][rnd(40u)];
                uint32_t at = (row & 0x7ffffu) * 512u, size = ((row >> 19) & 0xffu) * 512u;
                if (at >= 990u * 512u) at = 0u;
                if (size == 0u || size > 65000u) size = 300u;
                at += rnd(700u); scene_read(at, 1u + rnd(size));
            }
            else scene_read(rnd(900u * 512u), 1u + rnd(20000u));
            if (rnd(9u) == 0u) allocate(rnd(rnd(5u) ? 3000u : 60000u));
            if (rnd(400u) == 0u) ndsLoadAheadEnd();
        }
        taken += gNdsLoadAheadTaken; asked += held; given += stops;
        heap_is_its_own(); ndsLoadAheadEnd(); heap_is_its_own(); assert(queued == 0u && lent == NULL);
    }
    assert(taken > 1000000u && asked > 500u && given > 200u);
    return 0;
}
""")


def test_a_match_s_load_ends_behind_its_first_picture():
    """The wallpaper goes to its bank in the first picture's end: with the load over
    before that, all of it was read twice (84,480 bytes, 2026-12-23)."""
    present = (ROOT / "src/port/taskman_seam_battle_host.c").read_text(encoding="utf-8")
    lift, picture, end = (present.index(call) for call in (
        "    ndsVideoSetTransitionBlackout(FALSE);\n", "    ndsPlatformEndFrame();\n", "    ndsLoadAheadEnd();\n"))
    assert lift < picture < end < present.index("    logic_tick = sySchedulerGetTicCount();\n")
    assert present.count("ndsLoadAheadEnd();") == 1
    assert "ndsLoadAheadEnd" not in (ROOT / "src/port/video_blackout.c").read_text(encoding="utf-8")


def test_a_refused_piece_ends_it_and_the_scene_asks_the_card():
    run_c(r"""
int main(void) {
    rom_fill();
    uint32_t rows[30];
    for (uint32_t i = 0u; i < 30u; i++) rows[i] = ROW(i * 32u, 32u, 0u);
    lists_begin(1u, 0u); list(0x116u, rows, 30u);
    const uint16_t keys[] = { 0x116u };
    for (uint32_t bad = 1u; bad < 900u; bad += 37u) {
        fresh(0u); bad_sector = bad; ndsLoadAheadBegin(keys, 1u);
        for (uint32_t i = 0u; i < 30u; i++) scene_read(i * 32u * 512u, 32u * 512u);
        assert(refusals == 1u && lent == NULL && card_bytes >= (30u - bad / 32u - 1u) * 16384u);
    }
    /* A request that is lost is not waited for for ever. */
    fresh(0u); lose_all = 1; ndsLoadAheadBegin(keys, 1u); assert(lent != NULL);
    scene_read(0u, 16384u); assert(card_reads == 1u && lent == NULL);
    return 0;
}
""")


def test_the_lists_are_made_one():
    run_c(r"""
static uint32_t merged(uint32_t *out) {
    uint32_t n = sLoadAhead ? sLoadAhead->row_count : 0u;
    for (uint32_t i = 0u; i < n; i++) out[i] = sLoadAhead->rows[i] & 0x7ffffu;
    return n;
}
#define IS(...) do { const uint32_t want[] = { __VA_ARGS__ }; uint32_t got[64]; const uint32_t n = merged(got); \
    if (n != sizeof(want) / 4u || memcmp(got, want, sizeof(want))) { for (uint32_t i = 0u; i < n; i++) printf("%u ", got[i]); printf("\n"); assert(0); } } while (0)
int main(void) {
    rom_fill();
    const uint32_t scene[] = { ROW(1, 1, 0), ROW(2, 1, 2), ROW(3, 1, 4) };
    const uint32_t mario[] = { ROW(10, 1, 1), ROW(11, 1, 1), ROW(12, 1, 3), ROW(13, 1, 3), ROW(14, 1, 3) };
    const uint32_t fox[] = { ROW(20, 1, 1), ROW(11, 1, 1), ROW(22, 1, 3), ROW(23, 1, 4) };
    lists_begin(3u, 1u << 3); list(0x116u, scene, 3u); list(0x300u, mario, 5u); list(0x301u, fox, 4u);
    /* One fighter and then the next, what both have once; in phase 3 in turns. */
    { const uint16_t keys[] = { 0x116u, 0x300u, 0x301u }; fresh(0u); ndsLoadAheadBegin(keys, 3u);
      IS(1, 10, 11, 20, 2, 12, 22, 13, 14, 3, 23); }
    /* The same fighter twice is read once; one without a list is left out. */
    { const uint16_t keys[] = { 0x116u, 0x301u, 0x301u, 0x3ffu }; fresh(0u); ndsLoadAheadBegin(keys, 4u);
      IS(1, 20, 11, 2, 22, 3, 23); }
    /* No list at all, no room, a file made for another ROM: a load as ever. */
    { const uint16_t keys[] = { 0x3ffu }; fresh(0u); ndsLoadAheadBegin(keys, 1u); assert(sLoadAhead == NULL && lent == NULL); }
    { const uint16_t keys[] = { 0x116u }; fresh(HEAP_BYTES - 100000u); ndsLoadAheadBegin(keys, 1u); assert(sLoadAhead == NULL && lent == NULL);
      fresh(HEAP_BYTES - 116000u); ndsLoadAheadBegin(keys, 1u); assert(sLoadAhead != NULL && lent == heap + HEAP_BYTES - 48u * 1024u);
      for (uint32_t i = 0u; i < 3u; i++) {
          fresh(0u); file_words[i]++; ndsLoadAheadBegin(keys, 1u); assert(sLoadAhead == NULL && lent == NULL); file_words[i]--; } 
      fresh(0u); ndsLoadAheadBegin(keys, 1u); IS(1, 2, 3); }
    ndsLoadAheadEnd();
    return 0;
}
""")


def test_the_heap_takes_it_back_down_to_nothing():
    """Allocation by allocation, each while something is on its way."""
    run_c(r"""
int main(void) {
    rom_fill();
    uint32_t rows[60];
    for (uint32_t i = 0u; i < 60u; i++) rows[i] = ROW(i * 16u, 16u, 0u);
    lists_begin(1u, 0u); list(0x116u, rows, 60u);
    const uint16_t keys[] = { 0x116u };
    for (uint32_t step = 64u; step < 20000u; step = step * 3u / 2u) {
        fresh(HEAP_BYTES - 200u * 1024u); eager = 40u; ndsLoadAheadBegin(keys, 1u); assert(lent != NULL);
        for (uint32_t i = 0u; heap_ptr + step <= heap + HEAP_BYTES; i++) {
            allocate(step);
            if (i % 8u == 0u && i / 8u < 60u) scene_read((i / 8u) * 8192u, 8192u);
        }
        assert(lent == NULL && sLoadAhead == NULL); heap_is_its_own();
    }
    return 0;
}
""")


@pytest.mark.parametrize("broken", [
    ("    ndsAudioStorageStopAhead();\n", ""),                                     # nobody tells the ARM7
    ("        if (a->pieces[i].at < base) a->pieces[i].state = NDS_LOAD_AHEAD_FREE;\n", ""),   # given back, but still handed out
    ("p->state = (came == 1) ? NDS_LOAD_AHEAD_HERE : NDS_LOAD_AHEAD_FREE;", "p->state = NDS_LOAD_AHEAD_HERE;"),
])
def test_the_tests_would_see_it(broken, monkeypatch, tmp_path):
    source = (ROOT / "src/nds/nds_load_ahead.c").read_text()
    assert source.count(broken[0]) == 1
    copy = tmp_path / "tree"
    (copy / "src/nds").mkdir(parents=True)
    shutil.copytree(ROOT / "include/nds", copy / "include/nds")
    (copy / "src/nds/nds_load_ahead.c").write_text(source.replace(*broken))
    monkeypatch.setattr(f"{__name__}.ROOT", copy)
    with pytest.raises((AssertionError, subprocess.TimeoutExpired)):
        test_any_reads_any_lists_and_a_growing_heap()
