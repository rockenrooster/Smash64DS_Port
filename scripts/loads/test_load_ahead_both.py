"""The reader ahead of a load with both processors: the ARM9's code
(src/nds/nds_load_ahead.c, the requests of nds_audio_storage.c, the heap's lending in
battleship_sys_malloc.c) and the ARM7's storage thread (arm7/nds_audio_main.c), as they
are, in one program that goes from one to the other at any moment.

What must hold, whatever comes between: the ARM7 writes only to memory that is lent at
that moment, or that a read of the scene's or a sound's is waiting for; a scene gets the
ROM's bytes; what an allocation got stays its own; and no byte is taken out of a cache
line that the ARM7 has written behind the ARM9's back."""
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "scripts/sfx"), str(ROOT / "scripts/menus")]
from test_audio_storage import function as storage_function  # noqa: E402
from source_test_helpers import function as port_function  # noqa: E402

SHARED = r"""
#ifndef SHARED_H
#define SHARED_H
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <nds/nds_audio_storage.h>
typedef unsigned PxiChannel;
#define ROM_BYTES (1024u * 1024u)
#define HEAP_BYTES (448u * 1024u)
#define ARENA_LINE 32u
/* Main memory both see, below 4 GB: a request's address goes through 32 bits. */
typedef struct {
    NdsAudioStorageRequest sync_lines[4];
    NdsAudioStorageRequest sound_lines[4];
    NdsAudioStorageHealth health;
    uint8_t card[32768] __attribute__((aligned(32)));
    uint8_t sound[4][8192] __attribute__((aligned(32)));
    uint8_t heap[HEAP_BYTES] __attribute__((aligned(32)));
} Shared;
extern Shared *shared;
extern uint8_t rom_data[ROM_BYTES];
extern uint32_t quick, bad_sector, lose, seed;
uint32_t rnd(uint32_t n);
void to_arm7(void), to_arm9(void);
/* At any of these the other processor may go on. */
void arm9_point(void), arm7_point(void);
void pxiSend(PxiChannel channel, uint32_t word);
int pxi_next(PxiChannel *channel, uint32_t *word);
void arm7_main(void);
uint8_t *lent_from(void);
/* The scene's read and the sounds' that are waited for. */
extern uintptr_t wanted[5], wanted_end[5];
extern uint32_t arm7_writes, arm7_stops, lost;
void arm7_wrote(uint8_t *at, uint32_t bytes);
#endif
"""

SCHEDULER = r"""
#include "shared.h"
#ifdef _WIN32
#include <windows.h>
static void *fiber9, *fiber7;
static void CALLBACK run7(void *unused) { (void)unused; arm7_main(); }
void to_arm7(void) { SwitchToFiber(fiber7); }
void to_arm9(void) { SwitchToFiber(fiber9); }
static void start(void) { fiber9 = ConvertThreadToFiber(NULL); fiber7 = CreateFiber(1u << 20, run7, NULL); assert(fiber9 && fiber7); }
static void *low(uintptr_t at, size_t bytes) { return VirtualAlloc((void *)at, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); }
#else
#include <sys/mman.h>
#include <ucontext.h>
static ucontext_t fiber9, fiber7; static uint8_t stack7[1u << 20];
void to_arm7(void) { swapcontext(&fiber9, &fiber7); }
void to_arm9(void) { swapcontext(&fiber7, &fiber9); }
static void start(void) { getcontext(&fiber7); fiber7.uc_stack.ss_sp = stack7; fiber7.uc_stack.ss_size = sizeof(stack7); makecontext(&fiber7, arm7_main, 0); }
static void *low(uintptr_t at, size_t bytes) { void *p = mmap((void *)at, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0); return p == MAP_FAILED ? NULL : p; }
#endif
Shared *shared; uint8_t rom_data[ROM_BYTES]; uint32_t quick, bad_sector, lose, seed = 1u; uintptr_t wanted[5], wanted_end[5]; uint32_t lost;
uint32_t rnd(uint32_t n) { seed = seed * 1664525u + 1013904223u; return (seed >> 7) % n; }
static uint32_t eager = 4u;
void arm9_point(void) { if (rnd(eager) == 0u) to_arm7(); }
void arm7_point(void) { if (rnd(3u) == 0u) to_arm9(); }
static struct { PxiChannel channel; uint32_t word; } fifo[64]; static uint32_t fifo_first, fifo_count;
void pxiSend(PxiChannel channel, uint32_t word) {
    if (lose && rnd(lose) == 0u) { lost++; return; }
    assert(fifo_count < 64u); fifo[(fifo_first + fifo_count++) % 64u].channel = channel; fifo[(fifo_first + fifo_count - 1u) % 64u].word = word; arm9_point(); }
int pxi_next(PxiChannel *channel, uint32_t *word) {
    if (!fifo_count) return 0;
    *channel = fifo[fifo_first].channel; *word = fifo[fifo_first].word; fifo_first = (fifo_first + 1u) % 64u; fifo_count--; return 1; }
int scene_main(int argc, char **argv);
int main(int argc, char **argv) {
    for (uintptr_t at = 0x02010000u; !shared && at + sizeof(Shared) < 0x023f0000u; at += 0x10000u) shared = low(at, sizeof(Shared));
    assert(shared); for (uint32_t i = 0u; i < ROM_BYTES; i++) rom_data[i] = (uint8_t)(i ^ (i >> 8) ^ (i >> 16) ^ (i * 7u));
    start(); (void)eager; return scene_main(argc, argv); }
"""

ARM7 = r"""
#include "shared.h"
typedef unsigned IrqState;
typedef struct { uint32_t slots[48]; unsigned num, first, pending_slots; } Mailbox;
static Mailbox sStorageMailbox = {.num = 48}, sGameMailbox = {.num = 8};
static uint32_t sMediaMutex, sMediaGeneration = 1, sRomBytes = ROM_BYTES;
static int sCardOpen; static volatile int sGameFirst;
static NdsAudioStorageMap sFileMap = {.extent_count = 1};
static volatile NdsAudioStorageHealth *sHealth;
static uint32_t gNdsArm7StorageRequests, gNdsArm7StorageFailures, gNdsArm7StorageReads, gNdsArm7StorageBytes;
static struct { uint32_t device_capacity; } env = {9};
#define g_envAppNdsHeader (&env)
#define UNUSED __attribute__((unused))
static UNUSED bool ndsAudioStorageOpenSlot(void) { return true; }
static UNUSED void ntrcardClose(void) {}
static UNUSED bool ndsAudioStorageOpenMap(const NdsAudioStorageMap *map) { (void)map; return true; }
static UNUSED void pxiReply(PxiChannel c, uint32_t v) { (void)c; (void)v; assert(0); }
static IrqState irqLock(void) { return 0; }
static void irqUnlock(IrqState s) { (void)s; }
static void mutexLock(uint32_t *m) { assert((*m)++ == 0); }
static void mutexUnlock(uint32_t *m) { assert(--(*m) == 0); }
static void ndsAudioStorageGameHandler(void *unused, uint32_t message);
static bool mailboxTrySend(Mailbox *m, uint32_t v) {
    if (m->pending_slots == m->num) return false;
    m->slots[(m->first + m->pending_slots++) % m->num] = v; return true; }
/* The interrupts: what has been sent comes in, some of it or all. */
static void interrupts(void) {
    PxiChannel channel; uint32_t word;
    while (rnd(4u) && pxi_next(&channel, &word)) {
        if (channel == NDS_AUDIO_STORAGE_GAME_CHANNEL) ndsAudioStorageGameHandler(NULL, word);
        else { assert(channel == NDS_AUDIO_STORAGE_CHANNEL); (void)mailboxTrySend(&sStorageMailbox, word); } } }
static bool mailboxTryRecv(Mailbox *m, uint32_t *v) {
    interrupts(); arm7_point(); interrupts();
    if (!m->pending_slots) return false;
    *v = m->slots[m->first]; m->first = (m->first + 1) % m->num; --m->pending_slots; interrupts(); return true; }
static uint32_t mailboxRecv(Mailbox *m) { uint32_t v; while (!mailboxTryRecv(m, &v)) to_arm9(); return v; }
static int ndsAudioStorageInParts(void) { return (int)quick; }
static uint32_t ndsAudioStoragePart(void) { return quick ? 1024u : 8192u; }
uint32_t arm7_writes;
static bool ndsAudioStorageReadMap(uint32_t offset, uint8_t *out, uint32_t bytes) {
    assert(sMediaMutex && sHealth->current && offset % 512u == 0u && offset + bytes <= ROM_BYTES);
    for (uint32_t at = 0u; at < bytes; at += 512u) {
        const uint32_t n = bytes - at < 512u ? bytes - at : 512u;
        interrupts(); arm7_point(); interrupts();
        if (bad_sector && (offset + at) / 512u == bad_sector) return false;
        memcpy(out + at, rom_data + offset + at, n); arm7_wrote(out + at, n); arm7_writes++; }
    return true; }
static UNUSED bool ndsAudioDldiRomRead(uint32_t o, void *p, uint32_t n) { (void)o; (void)p; (void)n; return false; }
static void ndsAudioStorageServeGame(void);
static uint32_t sAhead[NDS_AUDIO_STORAGE_AHEAD_MAX], sAheadCount, sAheadDone;
@FUNCTIONS@
void arm7_main(void) { sHealth = &shared->health; ndsAudioStorageThread(NULL); }
"""

ARM9_HEAD = r"""
#include "shared.h"
typedef uint32_t u32; typedef uint8_t u8; typedef int32_t s32; typedef int32_t sb32; typedef uint16_t u16;
#define TRUE 1
#define FALSE 0
#define NDS_DIAG(...) do { __VA_ARGS__; } while (0)
/* The ARM9's data cache, as far as it can lie: lines held, those of them it has
 * written, and those the ARM7 has written since. */
static uint8_t held[HEAP_BYTES / ARENA_LINE], dirty[HEAP_BYTES / ARENA_LINE], stale[HEAP_BYTES / ARENA_LINE];
static int in_heap(const void *p) { return (const uint8_t *)p >= shared->heap && (const uint8_t *)p < shared->heap + HEAP_BYTES; }
static void lines(const void *at, size_t bytes, int how) {
    if (!in_heap(at) || !bytes) return;
    for (size_t i = (size_t)((const uint8_t *)at - shared->heap) / ARENA_LINE, last = ((size_t)((const uint8_t *)at - shared->heap) + bytes - 1u) / ARENA_LINE; i <= last; i++) {
        if (how == 0) { held[i] = dirty[i] = stale[i] = 0; continue; }        /* written back and dropped */
        assert(!stale[i]);                                                     /* old bytes, or the ARM7's lost at the next write-back */
        held[i] = 1; if (how == 2) dirty[i] = 1; } }
void arm7_wrote(uint8_t *at, uint32_t bytes) {
    int fine = in_heap(at) && lent_from() != NULL && at >= lent_from();
    for (uint32_t i = 0u; i < 5u; i++) fine |= wanted[i] && (uintptr_t)at >= wanted[i] && (uintptr_t)at + bytes <= wanted_end[i];
    if (!fine) { fprintf(stderr, "the ARM7 wrote %u bytes at heap+%d, lent from heap+%d\n", bytes, (int)(at - shared->heap), lent_from() ? (int)(lent_from() - shared->heap) : -1); abort(); }
    if (in_heap(at)) for (size_t i = (size_t)(at - shared->heap) / ARENA_LINE; i <= ((size_t)(at - shared->heap) + bytes - 1u) / ARENA_LINE; i++) { assert(!dirty[i]); if (held[i]) stale[i] = 1; } }
static void DC_FlushRange(const void *at, size_t bytes) { lines(at, bytes, 0); arm9_point(); }
static void DC_InvalidateRange(const void *at, size_t bytes) { lines(at, bytes, 0); arm9_point(); }
static void *cpu_copy(void *to, const void *from, size_t bytes) { lines(from, bytes, 1); lines(to, bytes, 2); arm9_point(); return (memcpy)(to, from, bytes); }
static void *cpu_fill(void *to, int with, size_t bytes) { lines(to, bytes, 2); return (memset)(to, with, bytes); }
static uint32_t now;
static uint32_t tickGetCount(void) { arm9_point(); return now += 60u; }
#define ticksFromUsec(us_) ((us_) / 2u)
typedef struct NitroRom { u16 num_files; } NitroRom;
NitroRom *nitroromGetSelf(void);
bool nitroromReadFile(NitroRom *rom, u16 file, uint32_t at, void *to, uint32_t bytes);
uint32_t nitroromGetFileSize(NitroRom *rom, u16 file);
uint32_t nitroromGetFileOffset(NitroRom *rom, u16 file);
#define memcpy cpu_copy
#define memset cpu_fill
"""

ARM9 = r"""
/* ---- nds_audio_storage.c */
uint32_t gNdsCardOptional; volatile uint32_t gNdsAudioStorageWaitTicks64;
static uint32_t gNdsAudioStorageRequests, gNdsAudioStorageAsyncRequests, gNdsAudioStorageResends, gNdsAudioStorageStaleReplies, gNdsAudioStorageFailures;
static uint32_t gNdsAudioStorageWaitMaxTicks64, gNdsAudioStorageWaitMaxFrame, gNdsAudioStorageWaitMaxOffset, gNdsAudioStorageWaitMaxBytes, gNdsFrameCounter;
static uint32_t sStorageSequence, sStorageSyncLine, sRomBytes = ROM_BYTES; static int sCardRomReady = 1;
#define NDS_STORAGE_SYNC_LINES 4u
#define NDS_STORAGE_RESEND_TICKS ticksFromUsec(500000u)
#define sStorageSyncLines shared->sync_lines
#define sStorageHealth shared->health
static uint32_t ndsCardSuspects(uint32_t offset, uint32_t bytes) { (void)offset; (void)bytes; return 0u; }
static uint32_t ndsCardRests(uint32_t offset, uint32_t bytes) { (void)offset; (void)bytes; return 0u; }
@STORAGE@
/* ---- battleship_sys_malloc.c */
typedef struct { u32 id; void *start, *end, *ptr; } SYMallocRegion;
static SYMallocRegion gSYTaskmanGeneralHeap; static volatile u32 gNdsTaskmanHeapGeneration;
static volatile u32 gNdsSyMallocOverflowCount, gNdsSyMallocOverflowArenaID, gNdsSyMallocOverflowRequest, gNdsSyMallocOverflowAlignment, gNdsSyMallocOverflowHeadroom, gNdsSyMallocOverflowCallerLR;
static void DC_FlushAll(void) {}
static void ndsSyMallocOverflowHalt(void) { assert(0); }
static void *battleship_syMallocSet(SYMallocRegion *bp, size_t size, u32 alignment) {
    u8 *at = (u8 *)(((uintptr_t)bp->ptr + alignment - 1u) & ~(uintptr_t)(alignment - 1u)); bp->ptr = at + size; return at; }
@HEAP@
uint8_t *lent_from(void) { NDSTaskmanElastic *top = &sNdsTaskmanElastic[NDS_TASKMAN_ELASTIC_TOP]; return top->generation == gNdsTaskmanHeapGeneration ? top->base : NULL; }

/* ---- the ROM's file of lists, and a load */
static NitroRom the_rom = { 77 }; static uint32_t words[3000], file_bytes;
NitroRom *nitroromGetSelf(void) { return &the_rom; }
int ndsAudioStorageFindFile(const char *path) { return strcmp(path, "loads.bin") ? -1 : 5; }
uint32_t nitroromGetFileSize(NitroRom *rom, u16 file) { (void)rom; (void)file; return file_bytes; }
uint32_t nitroromGetFileOffset(NitroRom *rom, u16 file) { (void)rom; (void)file; return 1000u * 512u; }
bool nitroromReadFile(NitroRom *rom, u16 file, uint32_t at, void *to, uint32_t bytes) { (void)rom; (void)file; assert(at + bytes <= file_bytes); memcpy(to, (uint8_t *)words + at, bytes); return true; }
/* As ndsAudioStorageReadCard: what is there, and the rest from the card. */
static uint8_t scene[65536];
static void scene_read(uint32_t offset, uint32_t bytes) {
    uint32_t got = 0u;
    while (got < bytes) {
        uint32_t n = ndsLoadAheadTake(offset + got, scene + got, bytes - got);
        if (n == 0u) {
            const uint32_t from = (offset + got) & ~511u, skip = offset + got - from; uint32_t whole;
            n = ndsLoadAheadMissing(offset + got, bytes - got); assert(n);
            if (n > sizeof(shared->card) - skip) n = sizeof(shared->card) - skip;
            whole = (skip + n + 511u) & ~511u;
            wanted[0] = (uintptr_t)shared->card; wanted_end[0] = wanted[0] + whole;
            const int read = ndsAudioStorageReadSync(from, shared->card, whole, 2u); wanted[0] = 0u;
            assert(read || bad_sector); (memcpy)(scene + got, read ? shared->card + skip : rom_data + offset + got, n); }
        assert(n && n <= bytes - got); got += n; }
    if (memcmp(scene, rom_data + offset, bytes)) { fprintf(stderr, "wrong bytes at %u +%u\n", offset, bytes); abort(); } }
/* What an allocation got is filled at once, and looked at until the heap is made anew. */
static void allocate(uint32_t bytes) {
    if (ndsSyMallocWouldFit(&gSYTaskmanGeneralHeap, bytes, 16u) == FALSE) return;
    u8 *const before = gSYTaskmanGeneralHeap.ptr, *at = syMallocSet(&gSYTaskmanGeneralHeap, bytes, 16u); assert(lent_from() == NULL || at + bytes <= lent_from());
    memset(before, 0xa5, (size_t)(at + bytes - before)); }
static void heap_is_its_own(void) { for (u8 *p = gSYTaskmanGeneralHeap.start; p < (u8 *)gSYTaskmanGeneralHeap.ptr; p++) if (*p != 0xa5) { fprintf(stderr, "heap+%d was written\n", (int)(p - shared->heap)); abort(); } }
static void heap_anew(uint32_t used) {
    ndsLoadAheadEnd(); assert(lent_from() == NULL);
    gNdsTaskmanHeapGeneration++; sNdsTaskmanElasticBase = NULL;
    gSYTaskmanGeneralHeap = (SYMallocRegion){ 1, shared->heap, shared->heap + HEAP_BYTES, shared->heap };
    memset(shared->heap, 0xa5, used); gSYTaskmanGeneralHeap.ptr = shared->heap + ((used + 15u) & ~15u); memset(shared->heap + used, 0xa5, ((used + 15u) & ~15u) - used); }
static uint32_t sounds;
static void sound(uint32_t i) {
    if (wanted[1u + i]) { const int r = ndsAudioStorageAheadPoll(&shared->sound_lines[i]); if (r) { if (r > 0) assert(!memcmp(shared->sound[i], rom_data + shared->sound_lines[i].offset, 4096u)); wanted[1u + i] = 0u; } return; }
    wanted[1u + i] = (uintptr_t)shared->sound[i]; wanted_end[1u + i] = wanted[1u + i] + 4096u; sounds++;
    if (!ndsAudioStorageReadQueue(&shared->sound_lines[i], NDS_AUDIO_STORAGE_READ_CARD_ASYNC, rnd(900u) * 512u, shared->sound[i], 4096u)) wanted[1u + i] = 0u; }
#define ROW(sector_, count_, phase_) ((uint32_t)(sector_) | ((uint32_t)(count_) << 19) | ((uint32_t)(phase_) << 27))
int scene_main(int argc, char **argv) {
    const uint32_t rounds = (uint32_t)atoi(argv[1]); uint32_t taken = 0u, stops = 0u, yields = 0u; (void)argc;
    seed = (uint32_t)atoi(argv[2]); lose = (uint32_t)atoi(argv[3]);
    for (uint32_t round = 0u; round < rounds; round++) {
        const u16 keys[] = { 0x116u, 0x204u, 0x301u };
        uint32_t at = 5u + 3u;
        quick = rnd(3u) != 0u; bad_sector = rnd(5u) ? 0u : 1u + rnd(900u);
        heap_anew(rnd(260000u));
        words[0] = 0x3153444cu; words[1] = 1000u; words[2] = 77u; words[3] = rnd(256u); words[4] = 3u;
        for (uint32_t l = 0u; l < 3u; l++) { const uint32_t n = 10u + rnd(50u); words[5u + l] = (uint32_t)keys[l] << 16 | at; words[at++] = n;
            for (uint32_t i = 0u; i < n; i++) words[at++] = ROW(rnd(900u), 1u + rnd(rnd(4u) ? 6u : 60u), i * 6u / n); }
        file_bytes = at * 4u;
        ndsLoadAheadBegin(keys, 3u);
        for (uint32_t i = 0u; i < 90u; i++) {
            const uint32_t row = words[8u + 1u + rnd(at - 9u)], sector = row & 0x7ffffu;
            if (rnd(5u) && sector < 900u) scene_read(sector * 512u + rnd(600u), 1u + rnd(rnd(3u) ? 9000u : 40000u)); else scene_read(rnd(900u * 512u), 1u + rnd(3000u));
            /* Often right behind a read, when the list has just gone on. */
            if (rnd(4u) == 0u) { const uint32_t before = gNdsTaskmanElasticYields; allocate(rnd(rnd(3u) ? 4000u : 50000u)); yields += gNdsTaskmanElasticYields - before; heap_is_its_own(); }
            if (rnd(6u) == 0u) sound(rnd(4u));
            if (rnd(200u) == 0u) ndsLoadAheadEnd(); }
        taken += gNdsLoadAheadTaken; stops += gNdsLoadAheadStops;
        ndsLoadAheadEnd();
        /* Whatever the ARM7 still had to do has time to be done; the sounds are waited for. */
        for (uint32_t i = 0u; i < 400u; i++) to_arm7();
        for (uint32_t i = 0u; i < 4u; i++) if (wanted[1u + i]) { sound(i); if (wanted[1u + i]) { assert(lose); wanted[1u + i] = 0u; } }
        heap_is_its_own(); }
    printf("%u %u %u %u %u\n", taken, stops, yields, sounds, lost);
    return 0; }
"""


def program(folder: Path, load_ahead: str, storage: str, arm7: str, malloc: str) -> Path:
    cc = next((shutil.which(c) for c in ("gcc", "clang", "cc") if shutil.which(c)), None)
    if cc is None:
        pytest.skip("no host C compiler")
    (folder / "nds/arm9").mkdir(parents=True, exist_ok=True)
    (folder / "calico.h").write_text("")
    (folder / "nds/arm9/cache.h").write_text("")
    (folder / "nds/nds_cold.h").write_text("#define NDS_COLD\n")
    (folder / "nds/nds_card_errors.h").write_text("#include <stdint.h>\nextern uint32_t gNdsCardOptional;\n")
    (folder / "shared.h").write_text(SHARED)
    (folder / "scheduler.c").write_text(SCHEDULER)
    (folder / "arm7.c").write_text(ARM7.replace("@FUNCTIONS@", "\n".join(storage_function(arm7, n) for n in (
        "ndsAudioStorageReadRomParts", "ndsAudioStorageAnswer", "ndsAudioStorageAheadOver", "ndsAudioStorageServeAhead", "ndsAudioStorageServe",
        "ndsAudioStorageServeGame", "ndsAudioStorageGameHandler", "ndsAudioStorageThread"))))
    begin = malloc.index("typedef struct NDSTaskmanElastic\n")
    lending = malloc[begin:malloc.index("/* An ARM7 read may still be landing in the general heap")]
    lending = lending.replace("__attribute__((weak)) ", "")
    body = ARM9.replace("@STORAGE@", "\n".join(storage_function(storage, n) for n in (
        "ndsAudioStorageNextSequence", "ndsAudioStorageIdles", "ndsAudioStorageAsk", "ndsAudioStorageReadSync", "ndsAudioStorageReadQueue",
        "ndsAudioStorageReadAhead", "ndsAudioStorageAheadPoll", "ndsAudioStorageStopAhead")) + r"""
""").replace("@HEAP@", lending + port_function(malloc, "ndsSyMallocWouldFit") + "\n" + port_function(malloc, "syMallocSet"))
    (folder / "arm9.c").write_text(ARM9_HEAD + '\n#include "load_ahead.c"\n' + body)
    (folder / "load_ahead.c").write_text(load_ahead)
    binary = folder / "both.exe"
    built = subprocess.run([cc, "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function", "-Wno-address-of-packed-member",
                            "-I", str(folder), "-I", str(ROOT / "include"), *(str(folder / f"{n}.c") for n in ("scheduler", "arm7", "arm9")),
                            "-o", str(binary)], text=True, capture_output=True)
    if built.returncode:
        raise RuntimeError(built.stderr[-4000:])
    return binary


def sources() -> dict[str, str]:
    read = lambda name: (ROOT / name).read_text(encoding="utf-8")  # noqa: E731
    return {"load_ahead": read("src/nds/nds_load_ahead.c"), "storage": read("src/nds/nds_audio_storage.c"),
            "arm7": read("src/nds/arm7/nds_audio_main.c"), "malloc": read("src/import/battleship_sys_malloc.c")}


def play(binary: Path, rounds: int, seed: int, lose: int = 0) -> list[int]:
    ran = subprocess.run([str(binary), str(rounds), str(seed), str(lose)], text=True, capture_output=True, timeout=600)
    assert ran.returncode == 0, f"seed {seed}: {ran.stdout}{ran.stderr}"
    return list(map(int, ran.stdout.split()))


def test_both_processors_at_any_moment():
    with tempfile.TemporaryDirectory(prefix="load-ahead-both-") as folder:
        binary = program(Path(folder), **sources())
        results = [play(binary, 400, seed) for seed in range(1, 9)]
        taken, stops, yields, sounds, _ = map(sum, zip(*results))
        assert taken > 20_000_000 and stops > 800 and yields > 800 and sounds > 2000
        # A request in forty never arrives, a stop too.
        lost = [play(binary, 25, seed, 40) for seed in range(20, 24)]
        assert sum(r[4] for r in lost) > 100


@pytest.mark.parametrize("where, right, wrong", [
    # As it was until 2026-12-23: the stop by the game's way overtakes the requests.
    ("storage", "        pxiSend((PxiChannel)((operation == NDS_AUDIO_STORAGE_STOP_AHEAD) ?\n                             NDS_AUDIO_STORAGE_CHANNEL :\n"
                "                             NDS_AUDIO_STORAGE_GAME_CHANNEL),\n", "        pxiSend((PxiChannel)NDS_AUDIO_STORAGE_GAME_CHANNEL,\n"),
    # Memory given back without a word to the ARM7.
    ("load_ahead", "    ndsAudioStorageStopAhead();\n", ""),
    # The ARM7 says it has stopped and goes on with the next one.
    ("arm7", "if (sAheadCount) ndsAudioStorageAheadOver(NDS_AUDIO_STORAGE_STOPPED, 1);", "if (sAheadCount) ndsAudioStorageAheadOver(NDS_AUDIO_STORAGE_STOPPED, 0);"),
    # The ARM9 keeps old lines of the memory it lets the ARM7 write to.
    ("storage", "    /* No dirty line may later write back over the ARM7's bytes. */\n    DC_FlushRange(destination, bytes);\n", ""),
    # An allocation is not asked about.
    ("malloc", "        ndsTaskmanElasticMakeRoom(aligned + size);\n", "        (void)aligned;\n"),
])
def test_it_would_show(where, right, wrong):
    code = sources()
    assert code[where].count(right) == 1, right
    code[where] = code[where].replace(right, wrong)
    with tempfile.TemporaryDirectory(prefix="load-ahead-both-") as folder:
        binary = program(Path(folder), **code)
        with pytest.raises((AssertionError, subprocess.TimeoutExpired)):
            for seed in range(1, 9):
                play(binary, 400, seed)
