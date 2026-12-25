"""Host-execute the A8 request validator and actual ARM9 range reader.

The fake peer asserts cache-line ownership and copies deterministic ROM bytes.
Target tests still owe the real PXI/cache/card handshake and sound/input service.
"""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import pytest

ROOT = Path(__file__).resolve().parents[2]


def run_c(text, extra_flags=()):
    cc = next((shutil.which(c) for c in ("gcc", "clang", "cc") if shutil.which(c)), None)
    assert cc, "host C compiler required"
    with tempfile.TemporaryDirectory(prefix="a8-storage-", dir=ROOT / "builds") as tmp:
        source = Path(tmp) / "storage.c"
        binary = Path(tmp) / "storage.exe"
        source.write_text(text)
        compile_run = subprocess.run([cc, "-std=c11", "-O2", "-Wall", "-Wextra",
                                      "-Werror", "-I", str(ROOT / "include"),
                                      str(source), "-o", str(binary), *extra_flags],
                                     text=True, capture_output=True)
        assert compile_run.returncode == 0, compile_run.stderr
        result = subprocess.run([str(binary)], text=True, capture_output=True)
        assert result.returncode == 0, result.stdout + result.stderr


def function(source, name):
    m = re.search(r"^(?:static )?(?:bool|int|int32_t|uint32_t|void) " + name + r"\([^;]*?\)\s*\{", source, re.M)
    assert m
    depth, end = 1, source.index("{", m.start()) + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[m.start():end]


# A card that is well (nds_card_errors.c, whose own test is test_card_errors.py).
CARD = r"""
#define UNUSED __attribute__((unused))
static UNUSED uint32_t gNdsCardPlaces;
static uint32_t card_refused, card_rests, card_waits;
static UNUSED void ndsCardRefused(uint32_t offset, uint32_t bytes, uint32_t took)
{ (void)offset; (void)bytes; assert((took != 0u) == (gNdsCardPlaces != 0u)); card_refused++; }
static UNUSED void ndsCardGave(uint32_t offset, uint32_t bytes) { (void)offset; (void)bytes; }
static UNUSED uint32_t ndsCardRests(uint32_t offset, uint32_t bytes)
{ (void)offset; (void)bytes; return card_rests; }
static UNUSED uint32_t card_suspects, gNdsCardOptional;
static UNUSED uint32_t ndsCardSuspects(uint32_t offset, uint32_t bytes)
{ (void)offset; (void)bytes; return card_suspects; }
/* A scene that loads asks again; any other goes on without the file. */
static UNUSED uint32_t ndsCardWaitForFile(void) { return card_waits ? card_waits-- : 0u; }
/* The ARM7 is at a read: silence is not a lost request. */
static uint32_t card_busy;
int ndsAudioStorageIdles(void) { return card_busy ? card_busy--, 0 : 1; }
"""


def test_request_bounds_and_reply_identity():
    run_c(r'''
#include <assert.h>
#include <nds/nds_audio_storage.h>
int main(void) {
    NdsAudioStorageRequest r = {NDS_AUDIO_STORAGE_ABI, NDS_AUDIO_STORAGE_READ_CARD,
                               1, 0x100, 0x02001000, 512, {0,0}};
    const uint32_t descriptor = 0x02000000, size = 0x10000;
    assert(ndsAudioStorageValidate(&r, descriptor, size));
    assert(_Alignof(NdsAudioStorageRequest) == 32);
    r.abi ^= 1; assert(!ndsAudioStorageValidate(&r, descriptor, size)); r.abi ^= 1;
    r.sequence = 0; assert(!ndsAudioStorageValidate(&r, descriptor, size));
    r.sequence = 0x10000; assert(!ndsAudioStorageValidate(&r, descriptor, size));
    r.sequence = 0xffff;
    r.reserved[1] = 1; assert(!ndsAudioStorageValidate(&r, descriptor, size)); r.reserved[1] = 0;
    r.destination = descriptor; assert(!ndsAudioStorageValidate(&r, descriptor, size));
    r.destination = descriptor + 16; assert(!ndsAudioStorageValidate(&r, descriptor, size));
    r.destination = 0x01ffffe0; assert(!ndsAudioStorageValidate(&r, descriptor, size));
    r.destination = 0x023f0000; assert(!ndsAudioStorageValidate(&r, descriptor, size));
    r.destination = 0x023effe0; assert(!ndsAudioStorageValidate(&r, descriptor, size));
    r.bytes = 32; assert(ndsAudioStorageValidate(&r, descriptor, size));
    r.destination = 0x02001001; assert(!ndsAudioStorageValidate(&r, descriptor, size));
    r.destination = 0x02001000;
    r.bytes = 31; assert(!ndsAudioStorageValidate(&r, descriptor, size));
    r.bytes = 0; assert(!ndsAudioStorageValidate(&r, descriptor, size));
    r.bytes = NDS_AUDIO_STORAGE_MAX_READ + 32; assert(!ndsAudioStorageValidate(&r, descriptor, size));
    r.bytes = 32; r.offset = size - 32; assert(ndsAudioStorageValidate(&r, descriptor, size));
    r.offset++; assert(!ndsAudioStorageValidate(&r, descriptor, size));
    r.offset = UINT32_MAX; assert(!ndsAudioStorageValidate(&r, descriptor, size));
    r.operation = NDS_AUDIO_STORAGE_OPEN_MAP; r.offset = 0;
    r.destination = descriptor + 32; r.bytes = sizeof(NdsAudioStorageMap);
    assert(ndsAudioStorageValidate(&r, descriptor, size));
    r.destination = descriptor; assert(!ndsAudioStorageValidate(&r, descriptor, size));
    for (uint32_t operation = 1; operation <= 9; ++operation) {
        r.operation = operation; r.offset = r.destination = r.bytes = 0;
        assert(ndsAudioStorageValidate(&r, descriptor, size) ==
               (operation == NDS_AUDIO_STORAGE_OPEN_CARD || operation == NDS_AUDIO_STORAGE_CLOSE_CARD ||
                operation == NDS_AUDIO_STORAGE_STOP_AHEAD));
    }
    assert(ndsAudioStorageReply(0xffff, 3) < (1u << 26));
    assert(ndsAudioStorageReply(2, 0) != ndsAudioStorageReply(1, 0));
    assert(ndsAudioStorageReply(1, 3) != ndsAudioStorageReply(1, 0));
    return 0;
}
''')


def test_file_header_size_survives_libnds_argv_alias():
    source = (ROOT / "src/nds/nds_audio_storage.c").read_text()
    fixture = r'''
#include <assert.h>
#include <stdint.h>
#include <nds/nds_audio_storage.h>
static struct {
    uint32_t device_capacity, ntr_rom_size;
    uint32_t fat_rom_offset, fat_size, fnt_rom_offset, fnt_size;
} env = {9, 0x02fff160, 0x20f600, 0x2130, 0x20ae00, 0x466e};
#define g_envAppNdsHeader (&env)
''' + function(source, "ndsAudioStorageHeaderWord") + "\n" + function(
        source, "ndsAudioStorageHeaderSize") + r'''
static void word(uint8_t *p, uint32_t v) {
    for (unsigned i=0;i<4;++i) p[i]=(uint8_t)(v>>(8*i));
}
int main(void) {
    uint8_t header[512]={0};
    word(header+0x40,env.fnt_rom_offset);word(header+0x44,env.fnt_size);
    word(header+0x48,env.fat_rom_offset);word(header+0x4c,env.fat_size);
    word(header+0x80,0x03c42000);
    assert(ndsAudioStorageHeaderSize(header,0x03c44800)==0x03c42000);
    assert(ndsAudioStorageHeaderSize(header,0x03c42000-1)==0);
    for (unsigned i=0x40;i<0x50;i+=4) {
        header[i]^=1;assert(!ndsAudioStorageHeaderSize(header,0x03c44800));header[i]^=1;
    }
    env.device_capacity=8;assert(!ndsAudioStorageHeaderSize(header,0x03c44800));
    assert(!ndsAudioStorageCardCapacity(13));
    return 0;
}
'''
    run_c(fixture)
    # A mutation that reads the overwritten RAM field must fail this fixture.
    mutant = fixture.replace("ndsAudioStorageHeaderWord(header + 0x80)",
                              "g_envAppNdsHeader->ntr_rom_size")
    assert mutant != fixture
    with pytest.raises(AssertionError):
        run_c(mutant)


def test_actual_arm7_mapped_reader_across_fragments():
    source = (ROOT / "src/nds/arm7/nds_audio_main.c").read_text()
    run_c(r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <nds/nds_audio_extent.h>
#include <nds/nds_audio_storage.h>
typedef unsigned BlkDevice;
static struct { uintptr_t extents; unsigned extent_count, device; } sFileMap;
static uint8_t sSectorBuffer[1024] __attribute__((aligned(4)));
static unsigned detours;
static int in_main_ram;
#define ndsAudioStorageMainRange(address, bytes) in_main_ram
static void armCopyMem32(void *to, const void *from, size_t bytes) { assert(from == sSectorBuffer && !(bytes & 3)); memcpy(to, from, bytes); ++detours; }
static uint8_t disk[32*512], expected[8*512], result[8*512+32];
static unsigned calls, fail_at;
static uint32_t sStartTicks8, sSectorTicks8, now, start_ticks = 5, sector_ticks = 50;
static NdsAudioStorageHealth health, *sHealth = &health;
static uint32_t tickGetCount(void) { return now; }
static bool blkDevReadSectors(unsigned dev, void *out, uint32_t sector, uint32_t count) {
    assert(dev == 0 && ((uintptr_t)out & 3) == 0 && count > 0 && sector + count <= 32);
    now += start_ticks + count * sector_ticks;
    if (++calls == fail_at) return false;
    memcpy(out, disk + sector * 512, count * 512);
    return true;
}
''' + f'\n#include "{(ROOT / "src/nds/nds_audio_extent.c").as_posix()}"\n' + function(
        source, "ndsAudioStorageNoteCall") + "\n" + function(
        source, "ndsAudioStorageInParts") + "\n" + function(
        source, "ndsAudioStoragePart") + "\n" + function(
        source, "ndsAudioStorageReadMap") + r'''
int main(void) {
    const NdsAudioExtent map[3] = {{0,10,3},{3,2,4},{7,25,1}};
    sFileMap.extents = (uintptr_t)map; sFileMap.extent_count = 3;
    for (unsigned i = 0; i < sizeof(disk); ++i) disk[i] = (uint8_t)(i ^ (i >> 8));
    for (unsigned i = 0; i < 3; ++i)
        memcpy(expected + map[i].file_sector * 512, disk + map[i].device_sector * 512, map[i].sector_count * 512);
    const unsigned sizes[] = {1,31,32,511,512,1001,2049};
    for (unsigned offset = 0; offset < sizeof(expected); offset += 17)
        for (unsigned lane = 0; lane < 4; ++lane)
            for (unsigned i = 0; i < sizeof(sizes)/sizeof(sizes[0]); ++i) {
                unsigned n = sizes[i] < sizeof(expected) - offset ? sizes[i] : sizeof(expected) - offset;
                memset(result, 0x5a, sizeof(result));
                assert(ndsAudioStorageReadMap(offset, result + lane, n));
                assert(!memcmp(result + lane, expected + offset, n));
                assert(result[lane+n] == 0x5a);
            }
    calls = 0; fail_at = 2;
    assert(!ndsAudioStorageReadMap(0, result, sizeof(expected)) && calls == 2);
    fail_at = 0;
    assert(!ndsAudioStorageReadMap(sizeof(expected), result, 32));

    /* A landing is whole until the card is known to start a call quickly. */
    const NdsAudioExtent whole[1] = {{0,0,32}};
    sFileMap.extents = (uintptr_t)whole; sFileMap.extent_count = 1;
    static uint8_t long_read[16*512];
    sStartTicks8 = sSectorTicks8 = 0;
    assert(ndsAudioStoragePart() == 8192u);
    assert(ndsAudioStorageReadMap(0, result, 512));            /* nothing to hold it against */
    assert(ndsAudioStoragePart() == 8192u);
    assert(ndsAudioStorageReadMap(0, long_read, sizeof(long_read)));
    assert(ndsAudioStoragePart() == 8192u);
    assert(ndsAudioStorageReadMap(0, result, 512));
    assert(ndsAudioStoragePart() == NDS_AUDIO_STORAGE_PART);
    assert(health.sector_ticks8 == sSectorTicks8 && health.start_ticks8 == sStartTicks8 && health.start_ticks8);
    /* One slow call does not undo it, were it ever so slow; a card that is slow
     * to start does. */
    start_ticks = 100000; assert(ndsAudioStorageReadMap(0, result, 1024));
    assert(ndsAudioStoragePart() == NDS_AUDIO_STORAGE_PART);
    start_ticks = 100; assert(ndsAudioStorageReadMap(0, result, 1024));
    assert(ndsAudioStoragePart() == NDS_AUDIO_STORAGE_PART);
    for (unsigned i = 0; i < 40; ++i) {
        assert(ndsAudioStorageReadMap(0, long_read, sizeof(long_read)));
        assert(ndsAudioStorageReadMap(0, result, 1024));
    }
    assert(ndsAudioStoragePart() == 8192u);
    /* From the start, too, and however quick its sectors are. */
    sStartTicks8 = sSectorTicks8 = 0; sector_ticks = 20;
    for (unsigned i = 0; i < 40; ++i) {
        assert(ndsAudioStorageReadMap(0, long_read, sizeof(long_read)));
        assert(ndsAudioStorageReadMap(0, result, 512));
        assert(ndsAudioStoragePart() == 8192u);
    }
    /* On such a card nothing goes by the detour; on a quick one a small part
     * for main memory does. */
    in_main_ram = 1; assert(ndsAudioStorageReadMap(0, result, 1024) && detours == 0);
    sStartTicks8 = 8; sSectorTicks8 = 160; start_ticks = 0;
    assert(ndsAudioStorageReadMap(0, result, 1024) && detours == 1 && !memcmp(result, disk, 1024));
    assert(ndsAudioStorageReadMap(0, result, 1536) && detours == 1);
    in_main_ram = 0; assert(ndsAudioStorageReadMap(0, result, 1024) && detours == 1);
    /* Nor is anything new on the card bus, whatever the last card was. */
    assert(ndsAudioStoragePart() == NDS_AUDIO_STORAGE_PART);
    sFileMap.extent_count = 0;
    assert(ndsAudioStoragePart() == 8192u);
    return 0;
}
''')


def storage_constants(source):
    """The reader's own sizes and buffers, from the source."""
    start = source.index("#define NDS_STORAGE_SECTOR 512u")
    return source[start:source.index("static uint32_t sStorageSequence;")]


READER_FIXTURE = r'''
#define _GNU_SOURCE
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <nds/nds_audio_storage.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif
static uint8_t rom_data[262147];
static uint32_t sRomBytes = sizeof(rom_data);
static unsigned sStorageMutex, calls, fail_at, transfers, bad_sector;
static uint32_t gNdsAudioStorageReads, gNdsAudioStorageBytes, gNdsAudioStorageBounceBytes;
/* The destination of the read under way: the caller owns nothing around it. */
static uintptr_t own_begin, own_end;
static void mutexLock(unsigned *m) { assert((*m)++ == 0); }
static void mutexUnlock(unsigned *m) { assert(--(*m) == 0); }
static int ndsAudioStorageCall(uint32_t operation, uint32_t offset, void *dst, uint32_t bytes);
/* What a load has read ahead (nds_load_ahead.c, whose own test is
 * scripts/loads/test_load_ahead.py): these bytes are there. */
static uint32_t ahead_at, ahead_bytes, ahead_taken;
static uint32_t ndsLoadAheadTake(uint32_t offset, void *to, uint32_t bytes) {
    assert(sStorageMutex == 1 && bytes);
    if (offset - ahead_at >= ahead_bytes) return 0;
    if (bytes > ahead_at + ahead_bytes - offset) bytes = ahead_at + ahead_bytes - offset;
    memcpy(to, rom_data + offset, bytes); ahead_taken += bytes; return bytes;
}
static uint32_t ndsLoadAheadMissing(uint32_t offset, uint32_t bytes) {
    return ahead_bytes && ahead_at - offset < bytes ? ahead_at - offset : bytes;
}
'''

READER_PEER = r'''
/* The ARM7: what its driver is called for, and that every cache line of the
 * transfer belongs to the read or to the storage's own buffer. */
static int ndsAudioStorageCall(uint32_t operation, uint32_t offset, void *dst, uint32_t bytes) {
    uintptr_t from = (uintptr_t)dst & ~(uintptr_t)31, to = ((uintptr_t)dst + bytes + 31) & ~(uintptr_t)31;
    assert(operation == NDS_AUDIO_STORAGE_READ_CARD && sStorageMutex == 1);
    assert(((uintptr_t)dst & 3) == 0 && (bytes & 31) == 0);
    assert(bytes > 0 && bytes <= NDS_AUDIO_STORAGE_MAX_READ);
    assert(offset <= sizeof(rom_data) && bytes <= sizeof(rom_data) - offset);
    assert((from >= own_begin && to <= own_end) ||
           (from >= (uintptr_t)sStorageKept && to <= (uintptr_t)sStorageKept + sizeof(sStorageKept)) ||
           (from >= (uintptr_t)sStorageNames && to <= (uintptr_t)sStorageNames + sizeof(sStorageNames)));
    for (uint32_t at = offset, left = bytes; left; ) {
        uint32_t skip = at & 511, part = skip || left < 512 ? 512 - skip : left & ~511u;
        if (part > left) part = left;
        ++transfers; at += part; left -= part;
    }
    /* A read straight to its place does not fetch again what is there. */
    assert(dst == (void *)sStorageKept || dst == (void *)sStorageNames || ahead_bytes == 0 ||
           offset + bytes <= ahead_at || offset >= ahead_at + ahead_bytes);
    if (++calls == fail_at) { memset(dst, 0x77, bytes / 2); return 0; }
    if (bad_sector && offset < (bad_sector + 1) * 512 && offset + bytes > bad_sector * 512) { memset(dst, 0x77, bytes / 2); return 0; }
    memcpy(dst, rom_data + offset, bytes);
    return 1;
}
/* A row of several sectors, which is asked for once. */
static int ndsAudioStorageReadSync(uint32_t offset, void *dst, uint32_t bytes, uint32_t tries) {
    assert(tries == 1 && dst == sStorageKept);
    return ndsAudioStorageCall(NDS_AUDIO_STORAGE_READ_CARD, offset, dst, bytes);
}
static bool read_card(uint32_t offset, void *dst, uint32_t bytes) __attribute__((unused));
'''

READER_MAIN = r'''
static bool read_card(uint32_t offset, void *dst, uint32_t bytes) {
    own_begin = (uintptr_t)dst; own_end = own_begin + bytes;
    return ndsAudioStorageReadCard(NULL, offset, dst, bytes);
}
static void __attribute__((unused)) drop(void) { sStorageKeptBytes = 0; calls = transfers = 0; }
static __attribute__((unused)) uint8_t *low_memory(void) {
    uint8_t *buffer;
#ifdef _WIN32
    buffer = VirtualAlloc((void *)0x02010000, 131072, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
#else
    buffer = mmap((void *)0x02010000, 131072, PROT_READ | PROT_WRITE,
                  MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
#endif
    assert(buffer == (void *)0x02010000);
    return buffer;
}
'''


def reader_program(main):
    source = (ROOT / "src/nds/nds_audio_storage.c").read_text()
    return (READER_FIXTURE + CARD + storage_constants(source) + READER_PEER
            + function(source, "ndsAudioStorageDirectBytes") + "\n"
            + function(source, "ndsAudioStorageKeep") + "\n"
            + function(source, "ndsAudioStorageReadCard") + "\n"
            + function(source, "ndsAudioStorageFindFile") + READER_MAIN + main)


def test_real_reader_partial_lines_tail_and_failure():
    run_c(reader_program(r'''
int main(void) {
    for (size_t i = 0; i < sizeof(rom_data); ++i) rom_data[i] = (uint8_t)(i ^ (i >> 8) ^ (i >> 16));
    uint8_t *buffer = low_memory();
    // All source/destination lane combinations; adjacent dirty bytes survive.
    static const unsigned sizes[] = {1, 31, 112, 511, 512, 1001, 1024, 1535, 1536, 2048, 2561, 5000};
    for (unsigned s = 0; s < sizeof(sizes) / sizeof(sizes[0]); ++s) {
        const unsigned n = sizes[s];
        for (unsigned from = 0; from < 544; from += from < 36 || from > 476 ? 1 : 37) {
            for (unsigned to = 0; to < 32; ++to) {
                memset(buffer, 0xa5, 6144);
                if ((from + to) & 1) drop();
                assert(read_card(1000 + from, buffer + 32 + to, n));
                assert(!memcmp(buffer + 32 + to, rom_data + 1000 + from, n));
                for (unsigned i = 0; i < 32 + to; ++i) assert(buffer[i] == 0xa5);
                for (unsigned i = 32 + to + n; i < 6144; ++i) assert(buffer[i] == 0xa5);
            }
        }
    }
    // Any order of reads gives the ROM's bytes, whatever is kept.
    uint32_t random = 1, at = 0;
    for (unsigned i = 0; i < 60000; ++i) {
        random = random * 1664525u + 1013904223u;
        uint32_t n = (random >> 8) % ((random >> 28) < 13 ? 300 : 9000) + 1, to = (random >> 5) & 63;
        if ((random >> 30) == 0) at = (random >> 3) % sizeof(rom_data);   // else it goes on
        if (n > sizeof(rom_data) - at) { at = 0; continue; }
        buffer[63 + to] = 0x5a; buffer[64 + to + n] = 0xa5;
        assert(read_card(at, buffer + 64 + to, n));
        assert(!memcmp(buffer + 64 + to, rom_data + at, n));
        assert(buffer[63 + to] == 0x5a && buffer[64 + to + n] == 0xa5);
        at += n;
    }
    // Whole sectors go straight to their place, from the first sector's start.
    drop(); assert(read_card(1024, buffer, 65536) && calls == 2 && transfers == 2);
    assert(!memcmp(buffer, rom_data + 1024, 65536));
    // What lies before and after them comes by the kept sectors, once each.
    drop(); memset(buffer, 0xa5, 24576);
    assert(read_card(5, buffer + 9, 20000) && calls == 3 && transfers == 3);
    assert(!memcmp(buffer + 9, rom_data + 5, 20000));
    // Not to a word: all of it by the kept sectors, a row of them at a time.
    drop(); assert(read_card(5, buffer + 7, 20000) && calls == 10 && transfers == 10);
    assert(!memcmp(buffer + 7, rom_data + 5, 20000));
    // Beyond what the ARM7 may write, too.
    static uint8_t outside[20000];
    drop(); assert(read_card(5, outside + 3, 19000) && calls == 10 && !memcmp(outside + 3, rom_data + 5, 19000));
    // A list of small records costs the sectors it lies in, four at a time.
    drop();
    for (unsigned i = 0; i < 689; ++i) assert(read_card(20720 + i * 112, buffer + 4, 112));
    assert(calls <= 40);
    // What begins just behind a file's end came with that end.
    drop(); assert(read_card(4096, buffer, 1500) && calls == 2);
    assert(read_card(5632, buffer, 500) && calls == 2 && !memcmp(buffer, rom_data + 5632, 500));
    // So do a picture's rows, on a line or not.
    for (unsigned lane = 0; lane <= 8; lane += 8) {
        drop();
        for (unsigned y = 0; y < 176; ++y) assert(read_card(51200 + y * 480, buffer + lane, 480));
        assert(calls <= 43);
    }
    // A header and then the file behind it: the sector they share is read once.
    drop(); assert(read_card(2048, buffer + 8, 80) && calls == 1);
    assert(read_card(2048 + 80, buffer + 96, 10000 - 80) && calls == 3 && transfers == 3);
    assert(!memcmp(buffer + 96, rom_data + 2048 + 80, 10000 - 80));
    // The last bytes of a ROM that ends inside a line.
    for (unsigned count = 1; count <= 3000; ++count) {
        if (count & 1) drop();
        assert(read_card(sizeof(rom_data) - count, buffer + 1, count));
        assert(!memcmp(buffer + 1, rom_data + sizeof(rom_data) - count, count));
    }
    unsigned before = calls;
    assert(read_card(sizeof(rom_data), NULL, 0));
    assert(!read_card(sizeof(rom_data), buffer, 1));
    assert(!read_card(UINT32_MAX, buffer, 32));
    assert(!read_card(1, buffer, UINT32_MAX));
    assert(!read_card(1, NULL, 32));
    sRomBytes = 20;
    assert(!read_card(0, buffer, 20));
    sRomBytes = sizeof(rom_data);
    assert(calls == before && !sStorageMutex);
    // A read that failed leaves nothing behind that a later one would take.
    drop(); fail_at = 2;
    assert(!read_card(0, buffer, 65536) && calls == 2 && !sStorageMutex);
    drop(); fail_at = 1;
    assert(read_card(100, buffer, 50) && calls == 2 && sStorageKeptBytes == 512);
    assert(!memcmp(buffer, rom_data + 100, 50) && !sStorageMutex);
    fail_at = 0;
    // A bad sector costs only what lies in it, before, behind and in a long run
    // of small reads; what was read around it is right.
    bad_sector = 9;
    for (unsigned size = 60; size <= 700; size += 160)
        for (unsigned round = 0; round < 2; ++round) {
            drop();
            for (unsigned from = 5 * 512; from + size <= 14 * 512; from += round ? size : 512) {
                const bool good = from + size <= 9 * 512 || from >= 10 * 512;
                assert(read_card(from, buffer + 32, size) == good);
                if (good) assert(!memcmp(buffer + 32, rom_data + from, size));
                else assert(!sStorageKeptBytes && !sStorageMutex);
            }
        }
    bad_sector = 0;
    /* No row where the card has refused something: the wanted sector alone. */
    drop(); card_suspects = 1;
    assert(read_card(20 * 512 + 9, buffer, 60) && calls == 1 && sStorageKeptBytes == 512);
    card_suspects = 0;
    /* In a load the refused part is asked for again, and only that one. */
    drop(); fail_at = 2; card_waits = 1; memset(buffer, 0xa5, 65536);
    assert(read_card(0, buffer, 65536) && calls == 3 && !card_waits);
    assert(!sStorageMutex && !memcmp(buffer, rom_data, 65536));
    drop(); fail_at = 0; card_waits = 1; bad_sector = 9;
    assert(!read_card(9 * 512 + 5, buffer, 40) && calls == 4 && !card_waits && !sStorageKeptBytes);
    bad_sector = 0;
    /* What was read ahead is taken from there, the rest from the card, whatever
     * of a read lies in it. */
    for (unsigned i = 0; i < 40000; ++i) {
        random = random * 1664525u + 1013904223u;
        if (i % 16 == 0) { ahead_at = ((random >> 7) % 500) * 512; ahead_bytes = ((random >> 17) % 17) * 512; drop(); }
        uint32_t n = (random >> 9) % ((random >> 29) < 4 ? 700 : 20000) + 1, to = (random >> 5) & 63;
        at = (random >> 30) ? ahead_at + ahead_bytes / 2 + (random >> 3) % 9000 : (random >> 3) % sizeof(rom_data);
        at = at > 7000 ? at - 7000 : at;
        if (n > sizeof(rom_data) - at) continue;
        buffer[63 + to] = 0x5a; buffer[64 + to + n] = 0xa5;
        assert(read_card(at, buffer + 64 + to, n) && !memcmp(buffer + 64 + to, rom_data + at, n));
        assert(buffer[63 + to] == 0x5a && buffer[64 + to + n] == 0xa5 && !sStorageMutex);
    }
    assert(ahead_taken > 1000000u);
    /* All of it there: the card is not asked at all. */
    ahead_at = 1024; ahead_bytes = 65536; drop(); assert(read_card(1024, buffer, 65536) && !calls);
    /* The middle: only what lies before and behind it. */
    ahead_at = 9216; ahead_bytes = 8192; drop(); assert(read_card(1024, buffer, 65536) && calls == 3 && !memcmp(buffer, rom_data + 1024, 65536));
    ahead_bytes = 0;
    assert(gNdsAudioStorageBounceBytes > 0 && gNdsAudioStorageBytes > 65536);
    return 0;
}
'''))


def names_tool():
    import importlib.util
    spec = importlib.util.spec_from_file_location("nds_nitrofs_names", ROOT / "scripts/nds_nitrofs_names.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def test_names_are_found_with_one_read():
    """The game's lookup in a table the tool made."""
    tool = names_tool()
    files = {f"reloc/p4/{i:04x}": i for i in range(900)}
    files.update({"names.bin": 900, "stages/sector.gxp": 901, "reloc/reloc_stages/GRSectorMap": 902})
    files.update({f"reloc/reloc_fighters_main/SamusMotion{i}": 910 + i for i in range(20)})
    files.update({f"intro/p1_c{i:03}.png": 1000 + i for i in range(150)})   # a group of more than two pages
    pages = tool.pages_for(len(files))
    assert pages == 48
    table = tool.head(1150, 0x1000, 0x2000, pages) + tool.fill_table(files, pages)
    rows = "\n".join(f'    assert(ndsAudioStorageFindFile("{"/" if i % 3 == 0 else ""}{path}") == {i});' for path, i in files.items())
    run_c(reader_program(
        f"static const uint8_t table[] = {{{','.join(map(str, table))}}};\n"
        f"enum {{ PAGES = {pages} }};\n" + r'''
int main(void) {
    memcpy(rom_data + 7 * 512, table, sizeof(table));
    assert(ndsAudioStorageFindFile("names.bin") == -1 && !calls);       /* no table yet */
    sStorageNamesOffset = 8 * 512; sStorageNamesPages = PAGES;
''' + rows + r'''
    assert(calls <= 1500 && gNdsAudioStorageNameReads == calls);
    calls = 0;
    for (unsigned i = 0; i < 5; ++i) assert(ndsAudioStorageFindFile("/stages/sector.gxp") == 901);
    assert(calls <= 1);                                                 /* its page stays */
    calls = 0;                                      /* and so it does for names like it */
    for (int i = 0; i < 20; ++i) {
        char name[64];
        sprintf(name, "/reloc/reloc_fighters_main/SamusMotion%d", i);
        assert(ndsAudioStorageFindFile(name) == 910 + i);
    }
    assert(calls <= 3);
    /* None of these is there; the search ends at the first page with room. */
    calls = 0;
    assert(ndsAudioStorageFindFile("intro/p1_c999.png") == -1 && calls >= 3 && calls <= 6);
    assert(ndsAudioStorageFindFile("stages/sector.gx") == -1);
    assert(ndsAudioStorageFindFile("reloc/p4") == -1);
    assert(ndsAudioStorageFindFile("") == -1 && !sStorageMutex);
    /* A page that could not be read finds nothing, is not kept and is not asked
     * for again: the name table's walk finds its names. The others go on. */
    sStorageNamesPage = 0; fail_at = ++calls + 1;
    assert(ndsAudioStorageFindFile("/stages/sector.gxp") == -1 && !sStorageNamesPage && sStorageNamesBad);
    fail_at = 0; calls = 0;
    assert(ndsAudioStorageFindFile("/stages/sector.gxp") == -1 && !calls && !sStorageMutex);
    assert(ndsAudioStorageFindFile("names.bin") == 900 && calls);
    sStorageNamesBad = 0; assert(ndsAudioStorageFindFile("/stages/sector.gxp") == 901);
    return 0;
}
'''))


def small_rom(tmp_path, names):
    """A ROM image as ndstool lays one out: header, FNT, FAT, files."""
    import struct
    tree = {}
    for name in names:
        node = tree
        *folders, leaf = name.split("/")
        for folder in folders:
            node = node.setdefault(folder, {})
        node[leaf] = None
    order, main, subs = [], [], []

    def number(node, prefix, parent):
        index = len(main)
        main.append(None)
        subs.append(b"")
        first = len(order)
        order.extend(prefix + n for n, child in sorted(node.items()) if child is None)
        entries = b"".join(bytes([len(n)]) + n.encode() for n, child in sorted(node.items()) if child is None)
        for n, child in sorted(node.items()):
            if child is not None:
                entries += bytes([0x80 | len(n)]) + n.encode() + struct.pack("<H", 0xF000 + number(child, f"{prefix}{n}/", index))
        subs[index] = entries + b"\0"
        main[index] = (first, 0xF000 + parent)
        return index

    number(tree, "", 0)
    at, table = 8 * len(main), b""
    for index, (first, parent) in enumerate(main):
        table += struct.pack("<IHH", at, first, len(main) if index == 0 else parent)
        at += len(subs[index])
    fnt = table + b"".join(subs)
    fnt_at = 1024
    fat_at = (fnt_at + len(fnt) + 511) & ~511
    data_at = (fat_at + 8 * len(order) + 511) & ~511
    fat, data = b"", b""
    for name in order:
        body = (tmp_path / name).read_bytes()
        fat += struct.pack("<II", data_at + len(data), data_at + len(data) + len(body))
        data += body.ljust((len(body) + 511) & ~511, b"\0")
    rom = bytearray(data_at + len(data))
    struct.pack_into("<IIII", rom, 0x40, fnt_at, len(fnt), fat_at, len(fat))
    rom[fnt_at:fnt_at + len(fnt)] = fnt
    rom[fat_at:fat_at + len(fat)] = fat
    rom[data_at:] = data
    return rom, order


def test_names_tool_reserves_and_fills(tmp_path, monkeypatch, capsys):
    tool = names_tool()
    folder = tmp_path / "nitrofs"
    names = ["a.bin", "net/build.id", "reloc/p4/0001", "reloc/p4/0002", "stages/x/deep.gxp"]
    for name in names:
        (folder / name).parent.mkdir(parents=True, exist_ok=True)
        (folder / name).write_bytes(name.encode() * 9)

    def run(*args):
        monkeypatch.setattr("sys.argv", ["nds_nitrofs_names.py", *map(str, args)])
        return tool.main()

    assert run("--reserve", folder) == 0
    reserved = (folder / "names.bin").read_bytes()
    assert reserved == b"\xff" * (17 * 512)
    stamp = (folder / "names.bin").stat().st_mtime_ns
    assert run("--reserve", folder) == 0 and (folder / "names.bin").stat().st_mtime_ns == stamp
    image, order = small_rom(folder, names + ["names.bin"])
    rom = tmp_path / "small.nds"
    rom.write_bytes(image)
    assert run(rom, "--check") == 1
    assert run(rom) == 0 and run(rom, "--check") == 0
    filled = rom.read_bytes()
    assert len(filled) == len(image)
    assert [i for i in range(len(image)) if filled[i] != image[i]]
    start, table, count = tool.table_of(filled)
    assert count == 6 and filled[:start] == image[:start] and filled[start + len(table):] == image[start + len(table):]
    rows = {tool.ROW.unpack_from(table, 512 + i * 8) for i in range((len(table) - 512) // 8)} - {(0xFFFFFFFF, 0xFFFF, 0xFFFF)}
    assert rows == {(*tool.hashes(name), order.index(name)) for name in names + ["names.bin"]}
    # More names than rows, and two that the game could not tell apart.
    with pytest.raises(tool.NamesError):
        tool.fill_table({str(i): i for i in range(16 * 64)}, 16)
    monkeypatch.setattr(tool, "hashes", lambda path: (7, 7))
    with pytest.raises(tool.NamesError):
        tool.fill_table({"a": 0, "b": 1}, 16)


def test_real_call_cache_handoff_and_acknowledgement():
    source = (ROOT / "src/nds/nds_audio_storage.c").read_text()
    run_c(r'''
#include <assert.h>
#include <stddef.h>
#include <string.h>
#include <nds/nds_audio_storage.h>
typedef unsigned PxiChannel;
static NdsAudioStorageRequest sStorageRequest;
static uint32_t sStorageSequence;
static uint32_t gNdsAudioStorageRequests, gNdsAudioStorageFailures;
volatile uint32_t gNdsAudioStorageWaitTicks64;
static uint32_t gNdsAudioStorageWaitMaxTicks64, ticks;
static uint32_t gNdsAudioStorageWaitMaxFrame, gNdsAudioStorageWaitMaxOffset;
static uint32_t gNdsAudioStorageWaitMaxBytes, gNdsFrameCounter;
/* READ_CARD leaves this handshake for the queued async reader. */
static unsigned read_sync_calls;
static int ndsAudioStorageReadWanted(uint32_t offset, void *dst, uint32_t bytes)
{ (void)offset; (void)dst; (void)bytes; read_sync_calls++; return 1; }
static uint32_t tickGetCount(void) { return ticks += 7u; }
static uint8_t output[64] __attribute__((aligned(32)));
static unsigned order, failure, empty;
static void DC_FlushRange(void *address, size_t bytes) {
    if (address == &sStorageRequest) {
        assert(order++ == (empty ? 0u : 1u) && bytes == 32);
        assert(sStorageRequest.abi == NDS_AUDIO_STORAGE_ABI);
        assert(!sStorageRequest.reserved[0] && !sStorageRequest.reserved[1]);
    } else {
        assert(order++ == 0 && address == output && bytes == sizeof(output));
    }
}
static uint32_t pxiSendAndReceive(PxiChannel channel, uint32_t packet) {
    assert(channel == NDS_AUDIO_STORAGE_CHANNEL && order++ == (empty ? 1u : 2u));
    assert(packet == (uint32_t)(uintptr_t)&sStorageRequest >> 5);
    if (!empty) memset(output, 0x65, sizeof(output));
    return ndsAudioStorageReply(sStorageRequest.sequence + (failure == 1),
                                failure == 2 ? NDS_AUDIO_STORAGE_IO_ERROR : 0);
}
static void DC_InvalidateRange(void *address, size_t bytes) {
    assert(order++ == 3 && address == output && bytes == sizeof(output));
}
''' + function(source, "ndsAudioStorageCall") + r'''
int main(void) {
    memset(&sStorageRequest, 0xdd, sizeof(sStorageRequest));
    sStorageSequence = 0xffff;
    /* An output-carrying request (the ROM map) through the handshake. */
    assert(ndsAudioStorageCall(NDS_AUDIO_STORAGE_OPEN_MAP, 100, output, sizeof(output)));
    assert(order == 4 && sStorageRequest.sequence == 1 && !gNdsAudioStorageFailures);
    for (unsigned i = 0; i < sizeof(output); ++i) assert(output[i] == 0x65);
    for (failure = 1; failure <= 2; ++failure) {
        order = 0;
        assert(!ndsAudioStorageCall(NDS_AUDIO_STORAGE_OPEN_MAP, 100, output, sizeof(output)));
        assert(order == 4 && gNdsAudioStorageFailures == failure);
    }
    failure = 0; order = 0; empty = 1;
    assert(ndsAudioStorageCall(NDS_AUDIO_STORAGE_OPEN_CARD, 0, NULL, 0));
    assert(order == 2 && gNdsAudioStorageRequests == 4);
    /* A card read never touches the handshake. */
    order = 0;
    assert(ndsAudioStorageCall(NDS_AUDIO_STORAGE_READ_CARD, 100, output, sizeof(output)));
    assert(read_sync_calls == 1 && order == 0 && gNdsAudioStorageRequests == 4);
    return 0;
}
''')


def test_media_owner_chunk_bounds_and_close_generation():
    source = (ROOT / "src/nds/arm7/nds_audio_main.c").read_text()
    run_c(r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <nds/nds_audio_storage.h>
static uint32_t sMediaMutex, sMediaGeneration=1, sRomBytes=40000, calls, close_after, fail_at;
static bool sCardOpen, counting;
static volatile uint32_t landed;
static struct { uint32_t offset, bytes; } part[32];
static struct { uint32_t extent_count; } sFileMap={1};
static unsigned served, slept, quick;
static int ndsAudioStorageInParts(void) { return quick; }
static void threadSleepTicks(uint32_t ticks) { assert(ticks && !sMediaMutex); ++slept; }
static void ndsAudioStorageServeGame(void) { assert(!sMediaMutex); ++served; }
static void mutexLock(uint32_t *m) { assert((*m)++==0); }
static void mutexUnlock(uint32_t *m) {
    assert(--(*m)==0);
    if(close_after&&calls==close_after) {sMediaGeneration++;sRomBytes=0;sFileMap.extent_count=0;close_after=0;}
}
static bool ndsAudioStorageReadMap(uint32_t offset,uint8_t *out,uint32_t bytes) {
    assert(sMediaMutex&&bytes<=8192&&offset<=40000&&bytes<=40000-offset);
    if(counting)assert(landed==offset-8192); /* what the count covers has been read */
    part[calls&31].offset=offset;part[calls&31].bytes=bytes;
    if(++calls==fail_at)return false;
    memset(out,(int)(offset/8192),bytes);return true;
}
static bool ndsAudioDldiRomRead(uint32_t offset,void *out,uint32_t bytes) {
    return ndsAudioStorageReadMap(offset,out,bytes);
}
''' + function(source, "ndsAudioStorageReadRomParts") + "\n" +
          function(source, "ndsAudioStorageLetOthers") + "\n" +
          function(source, "ndsAudioStorageReadRom") + r'''
int main(void) {
    uint8_t output[20000];
    assert(ndsAudioStorageReadRom(0,output,sizeof(output))&&calls==3&&!sMediaMutex);
    assert(output[0]==0&&output[8192]==1&&output[16384]==2);
    calls=0;close_after=1;
    assert(!ndsAudioStorageReadRom(0,output,sizeof(output))&&calls==1&&!sMediaMutex);
    sRomBytes=40000;sCardOpen=true;sFileMap.extent_count=0;calls=0;fail_at=2;
    assert(!ndsAudioStorageReadRom(0,output,sizeof(output))&&calls==2&&!sMediaMutex);
    assert(!ndsAudioStorageReadRom(UINT32_MAX,output,10));
    assert(!ndsAudioStorageReadRom(0,NULL,10));
    /* A landing counts each part once it is read, and none that failed. */
    counting=true;calls=0;fail_at=0;memset(output,0xff,sizeof(output));
    assert(ndsAudioStorageReadRomParts(8192,output,4608,1024u,&landed,NULL)&&calls==5&&landed==4608);
    for(unsigned i=0;i<sizeof(output);i++)assert(output[i]==(i<4608?1:0xff));
    landed=0;calls=0;fail_at=3;
    assert(!ndsAudioStorageReadRomParts(8192,output,4608,1024u,&landed,NULL)&&landed==2048&&!served);
    /* The game's reads come between two parts, not after the last. */
    counting=false;calls=0;fail_at=0;
    assert(ndsAudioStorageReadRomParts(0,output,4096,1024u,NULL,ndsAudioStorageServeGame)&&calls==4&&served==3);
    /* A part ends on a sector, small or large. */
    calls=0;assert(ndsAudioStorageReadRomParts(612,output,3000,1024u,NULL,ndsAudioStorageServeGame)&&calls==4);
    assert(part[0].offset==612&&part[0].bytes==924&&part[1].offset==1536&&part[1].bytes==1024&&
           part[2].offset==2560&&part[2].bytes==1024&&part[3].offset==3584&&part[3].bytes==28);
    calls=0;assert(ndsAudioStorageReadRomParts(612,output,1024,8192u,NULL,ndsAudioStorageServeGame)&&calls==1&&part[0].bytes==1024);
    /* The music stands back between two small parts, never on a slow card. */
    calls=0;assert(ndsAudioStorageReadRom(0,output,8192)&&calls==1&&!slept);
    quick=1;calls=0;assert(ndsAudioStorageReadRom(0,output,8192)&&calls==8&&slept==7);
    calls=0;assert(ndsAudioStorageReadRomParts(612,output,9216,8192u,NULL,ndsAudioStorageServeGame)&&calls==2&&part[0].bytes==8092&&part[1].bytes==1124);
    return 0;
}
''')

def test_async_read_submit_poll_and_refusals():
    """READ_CARD_ASYNC: validator parity with READ_CARD, the ARM9 submit (flush
    order, one PXI word, no wait) and the poll over the ARM7-written reply."""
    source = (ROOT / "src/nds/nds_audio_storage.c").read_text()
    run_c(r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <nds/nds_audio_storage.h>
typedef unsigned PxiChannel;
static int sCardRomReady = 1;
static uint32_t sRomBytes = 0x100000;
static uint32_t gNdsAudioStorageRequests, gNdsAudioStorageAsyncRequests;
static uint32_t gNdsAudioStorageReads, gNdsAudioStorageBytes, gNdsAudioStorageFailures;
static unsigned sends, flushes, invalidates;
static uint32_t last_packet;
static NdsAudioStorageRequest line;
static void DC_FlushRange(void *address, size_t bytes) {
    (void)address; (void)bytes; ++flushes;
}
static void DC_InvalidateRange(void *address, size_t bytes) {
    (void)address; (void)bytes; ++invalidates;
}
static void pxiSend(PxiChannel channel, uint32_t imm) {
    assert(channel == (line.operation == NDS_AUDIO_STORAGE_READ_CARD_LANDING ?
        NDS_AUDIO_STORAGE_GAME_CHANNEL : NDS_AUDIO_STORAGE_CHANNEL) && flushes == 2);
    last_packet = imm; ++sends;
}
''' + CARD + function(source, "ndsAudioStorageReadQueue") + "\n" +
          function(source, "ndsAudioStorageReadAsync") + "\n" +
          function(source, "ndsAudioStorageReadLanding") + "\n" +
          function(source, "ndsAudioStorageReadAsyncPoll") + "\n" +
          function(source, "ndsAudioStorageReadAhead") + "\n" +
          function(source, "ndsAudioStorageAheadPoll") + r'''
int main(void) {
    NdsAudioStorageRequest r = {NDS_AUDIO_STORAGE_ABI, NDS_AUDIO_STORAGE_READ_CARD_ASYNC,
                               1, 0x100, 0x02001000, 512, {0,0}};
    assert(ndsAudioStorageValidate(&r, 0x02000000, 0x10000));
    r.bytes = 31; assert(!ndsAudioStorageValidate(&r, 0x02000000, 0x10000));

    /* Refused requests send nothing. */
    assert(!ndsAudioStorageReadAsync(&line, 0, (void *)0x02001001, 64));
    assert(!ndsAudioStorageReadAsync(&line, 0, (void *)0x02001000, 48));
    assert(!ndsAudioStorageReadAsync(&line, 0, (void *)0x02001000,
                                     NDS_AUDIO_STORAGE_MAX_READ + 32));
    assert(!ndsAudioStorageReadAsync(&line, sRomBytes - 32, (void *)0x02001000, 64));
    assert(!ndsAudioStorageReadAsync((NdsAudioStorageRequest *)((char *)&line + 4),
                                     0, (void *)0x02001000, 64));
    sCardRomReady = 0;
    assert(!ndsAudioStorageReadAsync(&line, 0, (void *)0x02001000, 64));
    sCardRomReady = 1;
    card_rests = 1;
    assert(!ndsAudioStorageReadAsync(&line, 0, (void *)0x02001000, 64));
    card_rests = 0;
    assert(sends == 0 && flushes == 0);

    assert(ndsAudioStorageReadAsync(&line, 0x4000, (void *)0x02001000, 8192));
    assert(sends == 1 && last_packet == ((uint32_t)(uintptr_t)&line >> 5));
    assert(line.operation == NDS_AUDIO_STORAGE_READ_CARD_ASYNC && line.offset == 0x4000);
    assert(line.reserved[0] == 0 && line.reserved[1] == 0 && line.sequence != 0);
    assert(ndsAudioStorageValidate(&line, 0x02000000, sRomBytes));
    /* In flight until the ARM7 writes the reply word into reserved[1]. */
    assert(ndsAudioStorageReadAsyncPoll(&line) == 0 && gNdsAudioStorageReads == 0);
    line.reserved[1] = NDS_AUDIO_STORAGE_ASYNC_DONE |
        ndsAudioStorageReply(line.sequence, NDS_AUDIO_STORAGE_OK);
    assert(ndsAudioStorageReadAsyncPoll(&line) == 1);
    assert(gNdsAudioStorageReads == 1 && gNdsAudioStorageBytes == 8192);

    /* An I/O error or a reply for another sequence is a failure. */
    flushes = 0;
    assert(ndsAudioStorageReadAsync(&line, 0, (void *)0x02001000, 64));
    line.reserved[1] = NDS_AUDIO_STORAGE_ASYNC_DONE |
        ndsAudioStorageReply(line.sequence, NDS_AUDIO_STORAGE_IO_ERROR);
    assert(ndsAudioStorageReadAsyncPoll(&line) == -1);
    flushes = 0;
    assert(ndsAudioStorageReadAsync(&line, 0, (void *)0x02001000, 64));
    line.reserved[1] = NDS_AUDIO_STORAGE_ASYNC_DONE |
        ndsAudioStorageReply(line.sequence + 1u, NDS_AUDIO_STORAGE_OK);
    assert(ndsAudioStorageReadAsyncPoll(&line) == -1);
    assert(gNdsAudioStorageFailures == 2 && gNdsAudioStorageAsyncRequests == 3);
    assert(card_refused == 2);

    /* A landing is the same request under its own operation. */
    flushes = 0;
    assert(ndsAudioStorageReadLanding(&line, 0x800, (void *)0x02001000, 4608));
    assert(line.operation == NDS_AUDIO_STORAGE_READ_CARD_LANDING && line.offset == 0x800);
    assert(ndsAudioStorageValidate(&line, 0x02000000, sRomBytes));

    /* So is one ahead of a load, with the sounds' and not the game's; never where
     * the card has refused something. */
    flushes = 0; card_suspects = 1;
    assert(!ndsAudioStorageReadAhead(&line, 0x800, (void *)0x02001000, 8192) && !flushes);
    card_suspects = 0;
    assert(ndsAudioStorageReadAhead(&line, 0x800, (void *)0x02001000, 8192));
    assert(line.operation == NDS_AUDIO_STORAGE_READ_CARD_AHEAD && ndsAudioStorageValidate(&line, 0x02000000, sRomBytes));
    const unsigned failures = gNdsAudioStorageFailures, refused = card_refused;
    assert(ndsAudioStorageAheadPoll(&line) == 0);
    line.reserved[1] = NDS_AUDIO_STORAGE_ASYNC_DONE | ndsAudioStorageReply(line.sequence, NDS_AUDIO_STORAGE_OK);
    assert(ndsAudioStorageAheadPoll(&line) == 1);
    line.reserved[1] = NDS_AUDIO_STORAGE_ASYNC_DONE | ndsAudioStorageReply(line.sequence, NDS_AUDIO_STORAGE_STOPPED);
    assert(ndsAudioStorageAheadPoll(&line) == 2);
    line.reserved[1] = NDS_AUDIO_STORAGE_ASYNC_DONE | ndsAudioStorageReply(line.sequence, NDS_AUDIO_STORAGE_IO_ERROR);
    assert(ndsAudioStorageAheadPoll(&line) == -1);
    line.reserved[1] = NDS_AUDIO_STORAGE_ASYNC_DONE | ndsAudioStorageReply(line.sequence + 1u, NDS_AUDIO_STORAGE_OK);
    assert(ndsAudioStorageAheadPoll(&line) == -1);
    /* Nobody waited for it: no place of the card's is remembered as refused. */
    assert(gNdsAudioStorageFailures == failures && card_refused == refused);
    return 0;
}
''')


def test_landing_wait_needs_the_bytes_and_the_reply():
    """ndsAudioStorageLandingWait: no more than has landed is let on, the read is
    over only with the ARM7's reply, and an error or half a second's silence
    is told apart from both. The peer moves at each look."""
    source = (ROOT / "src/nds/nds_audio_storage.c").read_text(encoding="utf-8")
    peer = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <nds/nds_audio_storage.h>
#define NDS_STORAGE_RESEND_TICKS 5000u
#if defined(NDS_LAB_FOURCPU_WORDS) && NDS_LAB_FOURCPU_WORDS
static volatile uint32_t gNdsLabLandingTicks;
#endif
static uint32_t gNdsAudioStorageReads, gNdsAudioStorageBytes, gNdsAudioStorageFailures;
static uint32_t gNdsAudioStorageResends;
volatile uint32_t gNdsAudioStorageWaitTicks64;
static NdsAudioStorageRequest line;
static uint32_t now, step, reply_at, reply;
static uint32_t tickGetCount(void) { return now; }
/* A look: the ARM7 lands `step` more bytes, and replies at `reply_at`. */
static void DC_InvalidateRange(void *address, size_t bytes)
{
    assert(address == &line && bytes == 32u);
    now++;
    if (line.reserved[0] + step <= line.bytes) line.reserved[0] += step;
    if (reply_at && now >= reply_at) line.reserved[1] = reply;
}
static void start(uint32_t bytes, uint32_t part, uint32_t at, uint32_t status)
{
    line = (NdsAudioStorageRequest){NDS_AUDIO_STORAGE_ABI,
        NDS_AUDIO_STORAGE_READ_CARD_LANDING, 7, 0, 0x02001000, bytes, {0, 0}};
    now = 100; step = part; reply_at = at;
    reply = NDS_AUDIO_STORAGE_ASYNC_DONE | ndsAudioStorageReply(7, status);
}
''' + CARD + function(source, "ndsAudioStorageLandingWait") + "\n"
    run_c(peer + r'''
int main(void) {
    /* A part at a time, and only as long as it takes. */
    start(4608, 1024, 0, 0);
    assert(ndsAudioStorageLandingWait(&line, 0, now) == 1024 && now == 101);
    assert(ndsAudioStorageLandingWait(&line, 1000, 100) == 2048 && now == 102);
    assert(ndsAudioStorageLandingWait(&line, 2049, 100) == 3072 && now == 103);
    /* All counted, no reply: the line is still the ARM7's. */
    start(4096, 1024, 0, 0);
    assert(ndsAudioStorageLandingWait(&line, 4064, now) == 4064 && now == 104);
    assert(gNdsAudioStorageReads == 0);
    start(4096, 1024, 150, NDS_AUDIO_STORAGE_OK);
    assert(ndsAudioStorageLandingWait(&line, 4096, now) == 4096 && now == 150);
    assert(gNdsAudioStorageReads == 1 && gNdsAudioStorageBytes == 4096);
    /* More than there is means all of it. */
    start(4096, 1024, 120, NDS_AUDIO_STORAGE_OK);
    assert(ndsAudioStorageLandingWait(&line, 9000, now) == 4096);
    /* A failed read, a reply to another request, and silence. */
    start(4096, 1024, 102, NDS_AUDIO_STORAGE_IO_ERROR);
    assert(ndsAudioStorageLandingWait(&line, 4096, now) == -1);
    start(4096, 1024, 102, NDS_AUDIO_STORAGE_OK); reply += 0x100u;
    assert(ndsAudioStorageLandingWait(&line, 4096, now) == -1);
    assert(gNdsAudioStorageFailures == 2 && gNdsAudioStorageResends == 0);
    start(4096, 0, 0, 0);
    assert(ndsAudioStorageLandingWait(&line, 32, now) == -1);
    assert(now >= 5100 && gNdsAudioStorageResends == 1 && card_refused == 2);
    /* Silence while the ARM7 is still at a read: it is waited for. */
    start(4096, 0, 9000, NDS_AUDIO_STORAGE_OK); card_busy = 1u << 20;
    assert(ndsAudioStorageLandingWait(&line, 4096, now) == 4096 && now == 9000);
    assert(gNdsAudioStorageResends == 1);
    /* On a card that has refused something, a refused landing was waited for. */
    gNdsCardPlaces = 1;
    start(4096, 1024, 102, NDS_AUDIO_STORAGE_IO_ERROR);
    assert(ndsAudioStorageLandingWait(&line, 4096, now) == -1 && card_refused == 3);
    return 0;
}
''')
    # The lab's slow landing: evenly, never ahead of the real one, all at the end.
    run_c("#define NDS_LAB_FOURCPU_WORDS 1\n" + peer + r'''
int main(void) {
    gNdsLabLandingTicks = 1000u * 64u;
    start(4096, 4096, 101, NDS_AUDIO_STORAGE_OK);
    assert(ndsAudioStorageLandingWait(&line, 0, now) == 0);
    assert(ndsAudioStorageLandingWait(&line, 1024, 100) == 1024 && now >= 350 && now < 360);
    assert(ndsAudioStorageLandingWait(&line, 4096, 100) == 4096 && now >= 1100 && now < 1105);
    return 0;
}
''')


def test_the_games_reads_go_first_and_only_on_a_quick_card():
    """The storage thread, the PXI handler and the part reader as they are, with
    the reads they make written down. Requests come in as interrupts would, in
    the middle of a sound fill's part."""
    source = (ROOT / "src/nds/arm7/nds_audio_main.c").read_text(encoding="utf-8")
    run_c(r'''
#include <assert.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <nds/nds_audio_storage.h>
#define threadSleep(x) ((void)0)
typedef unsigned IrqState;
typedef struct { uint32_t slots[32]; unsigned num, first, pending_slots; } Mailbox;
static Mailbox sStorageMailbox = {.num = 32}, sGameMailbox = {.num = 8};
static uint32_t sMediaMutex, sMediaGeneration = 1, sRomBytes = 1u << 24, sStorageMailbox_drops;
static int locked, quick, sCardOpen;
static volatile int sGameFirst;
static struct { uint32_t extent_count; } sFileMap = {1};
static char log_[4096]; static jmp_buf idle;
static NdsAudioStorageHealth health; static volatile NdsAudioStorageHealth *sHealth = &health;
static IrqState irqLock(void) { assert(!locked); locked = 1; return 0; }
static void irqUnlock(IrqState s) { (void)s; locked = 0; }
static void mutexLock(uint32_t *m) { assert((*m)++ == 0); }
static void mutexUnlock(uint32_t *m) { assert(--(*m) == 0); }
static bool mailboxTrySend(Mailbox *m, uint32_t v) {
    if (m->pending_slots == m->num) { ++sStorageMailbox_drops; return false; }
    m->slots[(m->first + m->pending_slots++) % m->num] = v; return true;
}
static bool mailboxTryRecv(Mailbox *m, uint32_t *v) {
    if (!m->pending_slots) return false;
    *v = m->slots[m->first]; m->first = (m->first + 1) % m->num; --m->pending_slots; return true;
}
/* It sleeps here, and says before that it is at nothing. */
static uint32_t mailboxRecv(Mailbox *m) { uint32_t v; assert(health.current == 0u); if (!mailboxTryRecv(m, &v)) longjmp(idle, 1); return v; }
static int ndsAudioStorageInParts(void) { return quick; }
static uint32_t ndsAudioStoragePart(void) { return quick ? 1024u : 8192u; }
/* What comes in while the nth read is under way: up to three of the game's. */
static struct { unsigned at, n; } come[4]; static unsigned reads;
static void ndsAudioStorageGameHandler(void *unused, uint32_t message);
static uint32_t next_game = 'a';
static bool ndsAudioStorageReadMap(uint32_t offset, uint8_t *out, uint32_t bytes) {
    assert(sMediaMutex && !locked && out);
    char s[32]; snprintf(s, sizeof(s), "%c%u ", (char)(offset >> 16), (unsigned)(bytes / 1024u)); strcat(log_, s);
    ++reads;
    for (unsigned i = 0; i < 4; ++i)
        for (unsigned k = 0; come[i].at == reads && k < come[i].n; ++k) ndsAudioStorageGameHandler(NULL, next_game++);
    return true;
}
static bool ndsAudioDldiRomRead(uint32_t o, void *p, uint32_t n) { (void)o; (void)p; (void)n; return false; }
static void ndsAudioStorageServeGame(void);
/* Nothing is read ahead here (the next test). */
static uint32_t sAheadCount;
static void ndsAudioStorageServeAhead(void) { assert(0); }
''' + function(source, "ndsAudioStorageReadRomParts") + r'''
/* A request is its letter: capitals are 10 KB of sound, the game's 4 KB. */
static void ndsAudioStorageServe(uint32_t message, int is_game) {
    static uint8_t to[16384]; const int sound = message >= 'A' && message <= 'Z';
    health.current = message;
    assert(ndsAudioStorageReadRomParts(message << 16, to, sound ? 10240u : 4096u, ndsAudioStoragePart(), NULL, is_game ? NULL : ndsAudioStorageServeGame));
}
''' + function(source, "ndsAudioStorageServeGame") + "\n" +
          function(source, "ndsAudioStorageGameHandler") + "\n" +
          function(source, "ndsAudioStorageThread") + r'''
static const char *run(void) { reads = 0; log_[0] = 0; if (!setjmp(idle)) ndsAudioStorageThread(NULL); assert(!locked && !sMediaMutex); return log_; }
static void clear(void) { memset(come, 0, sizeof(come)); next_game = 'a'; }
int main(void) {
    /* Not known to be quick: whole, and each in its turn. */
    run(); mailboxTrySend(&sStorageMailbox, 'A'); mailboxTrySend(&sStorageMailbox, 'B');
    come[0].at = 1; come[0].n = 1;
    assert(!strcmp(run(), "A8 A2 B8 B2 a4 "));
    /* Quick: the thread is told while nothing waits, and then a clip waits for
     * one part of a fill, whatever is queued behind it. */
    quick = 1; clear(); run(); assert(sGameFirst);
    mailboxTrySend(&sStorageMailbox, 'A'); mailboxTrySend(&sStorageMailbox, 'B');
    come[0].at = 3; come[0].n = 1; come[1].at = 17; come[1].n = 2;
    assert(!strcmp(run(), "A1 A1 A1 a1 a1 a1 a1 A1 A1 A1 A1 A1 A1 A1 B1 B1 B1 b1 b1 b1 b1 c1 c1 c1 c1 B1 B1 B1 B1 B1 B1 B1 "));
    /* Asleep: the 0 wakes it, once. */
    clear(); ndsAudioStorageGameHandler(NULL, 'x'); ndsAudioStorageGameHandler(NULL, 'y');
    assert(sStorageMailbox.pending_slots == 1 && sGameMailbox.pending_slots == 2);
    assert(!strcmp(run(), "x1 x1 x1 x1 y1 y1 y1 y1 "));
    /* However many come during fills, they take no room of theirs. */
    clear(); for (unsigned i = 0; i < 31; ++i) assert(mailboxTrySend(&sStorageMailbox, 'A'));
    for (unsigned i = 0; i < 6; ++i) ndsAudioStorageGameHandler(NULL, 'g');
    assert(sStorageMailbox.pending_slots == 31 && !sStorageMailbox_drops); run();
    /* One that arrives during a fill's last part does not wait for the next. */
    mailboxTrySend(&sStorageMailbox, 'A'); mailboxTrySend(&sStorageMailbox, 'B'); clear(); come[0].at = 10; come[0].n = 1;
    assert(!strncmp(run(), "A1 A1 A1 A1 A1 A1 A1 A1 A1 A1 a1 a1 a1 a1 B1 ", 45));
    /* The card turns out slow with reads waiting: what was sent before keeps its
     * place, and the order changes only once nothing waits. */
    clear(); ndsAudioStorageGameHandler(NULL, 'p'); mailboxTrySend(&sStorageMailbox, 'A'); quick = 0;
    ndsAudioStorageGameHandler(NULL, 'q'); assert(sGameFirst && sGameMailbox.pending_slots == 2);
    assert(!strcmp(run(), "p4 q4 A8 A2 ")); assert(!sGameFirst);
    mailboxTrySend(&sStorageMailbox, 'A'); ndsAudioStorageGameHandler(NULL, 'r');
    assert(!sGameMailbox.pending_slots && !strcmp(run(), "A8 A2 r4 "));
    return 0;
}
''')


def test_a_loads_list_waits_for_everybody_else():
    """The storage thread and everything of the list's as they are, over request
    lines in main memory. A read is written down as its letter and its KB, an answer
    as the letter behind a sign: + read, ! refused, - left."""
    source = (ROOT / "src/nds/arm7/nds_audio_main.c").read_text(encoding="utf-8")
    run_c(r'''
#define _GNU_SOURCE
#include <assert.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <nds/nds_audio_storage.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif
typedef unsigned IrqState; typedef unsigned PxiChannel;
typedef struct { uint32_t slots[48]; unsigned num, first, pending_slots; } Mailbox;
static Mailbox sStorageMailbox = {.num = 48}, sGameMailbox = {.num = 8};
static uint32_t sMediaMutex, sMediaGeneration = 1, sRomBytes = 1u << 26;
static int quick, sCardOpen; static volatile int sGameFirst;
static NdsAudioStorageMap sFileMap = {.extent_count = 1};
static NdsAudioStorageHealth health, *sHealth = &health;
static uint32_t gNdsArm7StorageRequests, gNdsArm7StorageFailures, gNdsArm7StorageReads, gNdsArm7StorageBytes;
static struct { uint32_t device_capacity; } env = {9};
#define g_envAppNdsHeader (&env)
static bool ndsAudioStorageOpenSlot(void) { return true; }
static void ntrcardClose(void) {}
static bool ndsAudioStorageOpenMap(const NdsAudioStorageMap *map) { (void)map; return true; }
static void pxiReply(PxiChannel c, uint32_t v) { (void)c; (void)v; assert(0); }
static char log_[8192]; static jmp_buf idle;
static void note(char sign, uint32_t offset, uint32_t bytes) {
    char s[32]; if (bytes) snprintf(s, sizeof(s), "%c%u ", (char)(offset >> 16), (unsigned)(bytes / 1024u)); else snprintf(s, sizeof(s), "%c%c ", sign, (char)(offset >> 16)); strcat(log_, s); }
static IrqState irqLock(void) { return 0; }
static void irqUnlock(IrqState s) { (void)s; }
static void mutexLock(uint32_t *m) { assert((*m)++ == 0); }
static void mutexUnlock(uint32_t *m) { assert(--(*m) == 0); }
static bool mailboxTrySend(Mailbox *m, uint32_t v) { assert(m->pending_slots < m->num); m->slots[(m->first + m->pending_slots++) % m->num] = v; return true; }
/* The ARM9 may look at the health's line at any moment: with something left to do it is never 0. */
static uint32_t left_to_do;
static void look(void) { assert(!left_to_do || health.current != 0u); }
static bool mailboxTryRecv(Mailbox *m, uint32_t *v) {
    look(); if (!m->pending_slots) return false;
    *v = m->slots[m->first]; m->first = (m->first + 1) % m->num; --m->pending_slots; return true; }
static uint32_t mailboxRecv(Mailbox *m) { uint32_t v; if (!mailboxTryRecv(m, &v)) longjmp(idle, 1); return v; }
static int ndsAudioStorageInParts(void) { return quick; }
static uint32_t ndsAudioStoragePart(void) { return quick ? 1024u : 8192u; }
/* What comes in while the nth read is under way. */
static struct { unsigned at; NdsAudioStorageRequest *line; } come[4]; static unsigned reads, refuse_at;
static void ndsAudioStorageGameHandler(void *unused, uint32_t message);
static uint32_t message_of(const NdsAudioStorageRequest *line) { return (uint32_t)(uintptr_t)line >> 5; }
static bool ndsAudioStorageReadMap(uint32_t offset, uint8_t *out, uint32_t bytes) {
    assert(sMediaMutex && out && health.current); note(0, offset, bytes); ++reads;
    for (unsigned i = 0; i < 4; ++i) if (come[i].line && come[i].at == reads) {
        if (come[i].line->operation == NDS_AUDIO_STORAGE_READ_CARD_LANDING || come[i].line->operation == NDS_AUDIO_STORAGE_STOP_AHEAD)
            ndsAudioStorageGameHandler(NULL, message_of(come[i].line));
        else mailboxTrySend(&sStorageMailbox, message_of(come[i].line)); }
    if (reads == refuse_at) return false;
    memset(out, (int)(offset >> 16), bytes); return true; }
static bool ndsAudioDldiRomRead(uint32_t o, void *p, uint32_t n) { (void)o; (void)p; (void)n; return false; }
static void ndsAudioStorageServeGame(void);
static uint32_t sAhead[NDS_AUDIO_STORAGE_AHEAD_MAX], sAheadCount, sAheadDone;
''' + "\n".join(function(source, n) for n in (
        "ndsAudioStorageReadRomParts", "ndsAudioStorageAnswer", "ndsAudioStorageAheadOver", "ndsAudioStorageServeAhead", "ndsAudioStorageServe",
        "ndsAudioStorageServeGame", "ndsAudioStorageGameHandler", "ndsAudioStorageThread")) + r'''
static NdsAudioStorageRequest *lines; static uint8_t *memory; static uint32_t made;
/* A capital: the list's, 16 KB. A digit: a sound's, 4 KB. A small letter: the game's, 2 KB. 's' stops the list. */
static NdsAudioStorageRequest *request(char c) {
    NdsAudioStorageRequest *r = &lines[made++ % 256u];
    const uint32_t bytes = c == 's' ? 0u : c >= 'a' ? 2048u : c >= 'A' ? 16384u : 4096u;
    *r = (NdsAudioStorageRequest){ .abi = NDS_AUDIO_STORAGE_ABI, .operation = c == 's' ? NDS_AUDIO_STORAGE_STOP_AHEAD :
        c >= 'a' ? NDS_AUDIO_STORAGE_READ_CARD_LANDING : c >= 'A' ? NDS_AUDIO_STORAGE_READ_CARD_AHEAD : NDS_AUDIO_STORAGE_READ_CARD_ASYNC,
        .sequence = made, .offset = c == 's' ? 0u : (uint32_t)c << 16, .destination = c == 's' ? 0u : (uint32_t)(uintptr_t)memory + 16384u * (made % 8u), .bytes = bytes };
    return r; }
static NdsAudioStorageRequest *ask[64]; static unsigned asked;
static void post(const char *what) {
    for (; *what; ++what) { NdsAudioStorageRequest *r = ask[asked++] = request(*what);
        if (*what == 's' || *what >= 'a') ndsAudioStorageGameHandler(NULL, message_of(r)); else mailboxTrySend(&sStorageMailbox, message_of(r)); } }
/* During the nth read. */
static void later(unsigned slot, unsigned at, char c) { come[slot].at = at; come[slot].line = ask[asked++] = request(c); }
/* What was read, and how each was answered, in the order they were asked for. */
static const char *run(void) {
    reads = 0; log_[0] = 0; left_to_do = sAheadCount;
    if (!setjmp(idle)) ndsAudioStorageThread(NULL);
    assert(!sMediaMutex && !sAheadCount && !sAheadDone && health.current == 0u && !sStorageMailbox.pending_slots && !sGameMailbox.pending_slots);
    strcat(log_, "| ");
    for (unsigned i = 0; i < asked; ++i) { const uint32_t done = ask[i]->reserved[1], status = done & 0xffu;
        assert((done & NDS_AUDIO_STORAGE_ASYNC_DONE) && ((done >> 8) & 0xffffu) == ask[i]->sequence);
        note(status == NDS_AUDIO_STORAGE_OK ? '+' : status == NDS_AUDIO_STORAGE_STOPPED ? '-' : '!', ask[i]->operation == NDS_AUDIO_STORAGE_STOP_AHEAD ? 's' << 16 : ask[i]->offset, 0); }
    asked = 0; memset(come, 0, sizeof(come)); refuse_at = 0; assert(health.received == health.completed); return log_; }
#define IS(want_) do { const char *got = run(); if (strcmp(got, want_)) { printf("%s\n", got); assert(0); } } while (0)
int main(void) {
    uint8_t *low;
#ifdef _WIN32
    low = VirtualAlloc((void *)0x02010000, 262144, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
#else
    low = mmap((void *)0x02010000, 262144, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
#endif
    assert(low == (void *)0x02010000); lines = (NdsAudioStorageRequest *)(void *)low; memory = low + 32768;
    /* A slow card: the list in parts of 8 KB; a sound and the game wait for one of them. */
    post("AB"); IS("A8 A8 B8 B8 | +A +B ");
    post("ABC"); later(0, 1, 'x'); later(1, 3, '5'); IS("A8 x2 A8 54 B8 B8 C8 C8 | +A +B +C +x +5 ");
    /* What was sent behind the list goes before it. */
    post("AB1c"); IS("14 c2 A8 A8 B8 B8 | +A +B +1 +c ");
    /* Stopped in the middle of a part: that one is read, and nothing after it. */
    post("ABC"); later(0, 3, 's'); IS("A8 A8 B8 | +A -B -C +s ");
    post("ABC"); later(0, 1, 's'); later(1, 1, 'x'); IS("A8 x2 | -A -B -C +s +x ");
    /* With nothing to stop. */
    post("s"); IS("| +s ");
    /* A new list behind the stop is another one. */
    post("AB"); later(0, 1, 's'); later(1, 1, 'D'); IS("A8 D8 D8 | -A -B +s +D ");
    /* The card refuses one: the others are left, the game goes on. */
    post("ABCD"); refuse_at = 3; later(0, 3, 'x'); IS("A8 A8 B8 x2 | +A !B -C -D +x "); assert(gNdsArm7StorageFailures == 1);
    /* A quick card: small parts, and a stop in the middle of a sound's read. */
    run(); quick = 1; run(); assert(sGameFirst);
    post("A"); later(0, 2, 'x'); IS("A1 A1 x1 x1 A1 A1 A1 A1 A1 A1 A1 A1 A1 A1 A1 A1 A1 A1 | +A +x ");
    post("A"); later(0, 1, '7'); later(1, 3, 's'); IS("A1 71 71 71 71 | -A +7 +s ");
    /* Sixteen at a time; one more is refused at once and the others go on. */
    quick = 0; run(); post("AAAAAAAAAAAAAAAAZ"); { const char *got = run(); assert(strstr(got, "| +A +A +A +A +A +A +A +A +A +A +A +A +A +A +A +A !Z ") && !strstr(got, "Z8")); }
    return 0;
}
''')


def test_a_rom_whose_start_did_not_say_where_it_is():
    """An SD driver that works through the card slot marks the slot as in use at the start, and
    calico's ntrcardOpen takes the mark for its own: it said yes and refused every read. melonDS
    starts a ROM this way when its DLDI image has no room left for it (2026-12-23). The slot is
    put down and taken up again, and the ROM is known by its file table: a flash card, whose
    slot answers with bytes of its own, gets the message instead."""
    seven = (ROOT / "src/nds/arm7/nds_audio_main.c").read_text(encoding="utf-8")
    nine = (ROOT / "src/nds/nds_audio_storage.c").read_text(encoding="utf-8")
    OUT_OF_THE_WAY = 'static bool __attribute__((noinline, section(".main.nds_storage")))\n'
    assert OUT_OF_THE_WAY in seven          # the ARM7's own memory is full
    run_c(r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#define NDS_CARD_FIRST 0x8000u
#define NDS_STORAGE_SECTOR 512u
/* calico's: the mark in the shared memory, and whether the library has set itself up. */
static bool in_slot = true, marked, set_up; static unsigned opened, closed;
static bool ntrcardOpen(void) { opened++; if (marked) return true; if (!in_slot) return false; marked = set_up = true; return true; }
static void ntrcardClose(void) { closed++; marked = false; }
static uint8_t sSectorBuffer[512];
static bool ndsAudioDldiRomRead(uint32_t offset, void *out, uint32_t bytes) { assert(offset == 0x8000u && out == sSectorBuffer && bytes == 512u); return marked && set_up; }
''' + function(seven.replace(OUT_OF_THE_WAY, "static bool "), "ndsAudioStorageOpenSlot") + r'''
static struct { uint32_t fat_rom_offset, fat_size; } header = {0x25bc00, 3829u * 8u};
#define g_envAppNdsHeader (&header)
static uint32_t card[128], sRomBytes = 0x8000000u; static bool gives = true;
static uint8_t sStorageKept[2048] __attribute__((aligned(32)));
static int ndsAudioStorageReadSync(uint32_t offset, void *out, uint32_t bytes, uint32_t tries) {
    assert(offset == header.fat_rom_offset && bytes == 512u && tries == 2u); memcpy(out, card, bytes); return gives; }
''' + function(nine, "ndsAudioStorageSlotHasUs") + r'''
static void table(void) { for (unsigned i = 0; i < 64; i++) { card[2 * i] = 0x1dc800u + i * 0x4000u; card[2 * i + 1] = card[2 * i] + 0x3000u; } }
int main(void) {
    assert(ndsAudioStorageOpenSlot() && opened == 1u && !closed);          /* a card, or melonDS without an image */
    marked = true; set_up = false; opened = 0u;                             /* marked for the SD driver */
    assert(ndsAudioStorageOpenSlot() && opened == 2u && closed == 1u && set_up);
    marked = false; in_slot = false; assert(!ndsAudioStorageOpenSlot());    /* the ARM9's */
    table(); assert(ndsAudioStorageSlotHasUs());
    card[7] = card[6]; assert(ndsAudioStorageSlotHasUs());                  /* an empty file */
    card[9] = card[8] - 4u; assert(!ndsAudioStorageSlotHasUs());
    table(); card[127] = 0x8000001u; assert(!ndsAudioStorageSlotHasUs());
    memset(card, 0xff, sizeof(card)); assert(!ndsAudioStorageSlotHasUs());
    memset(card, 0, sizeof(card)); assert(!ndsAudioStorageSlotHasUs());
    for (unsigned i = 0; i < 128; i++) card[i] = 0xe59f0000u + i;           /* a menu's code */
    assert(!ndsAudioStorageSlotHasUs());
    table(); gives = false; assert(!ndsAudioStorageSlotHasUs());
    gives = true; header.fat_size = 16u; memset(card + 4, 0xff, 496); assert(ndsAudioStorageSlotHasUs());
    header.fat_size = 0u; assert(!ndsAudioStorageSlotHasUs());
    return 0;
}
''')
    halt = nine[nine.index("ndsAudioStorageInitHalt(uint32_t reason)"):]
    halt = halt[:halt.index("\n}")]
    texts = re.findall(r'ndsConsolePrintf\((.*?)\);', halt, re.S)
    assert len(texts) == 4
    for text in texts:              # ndsConsoleWriteV cuts a call off at 255 bytes, a row has 32 letters
        whole = "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', text)).replace(r"\x1b", "\x1b")
        assert len(whole) < 255
        for row in re.findall(r"\x1b\[\d+;(\d+)H([^\x1b]*)", whole):
            assert int(row[0]) + len(row[1]) <= 32, row


def test_a_wait_ends_when_the_request_was_lost():
    """The ARM7 may never get a request (a DS lost one, 2026-10-07): old, and the ARM7 idle, it is given up. A slow card is waited for."""
    source = (ROOT / 'src/nds/nds_audio_storage.c').read_text(encoding='utf-8')
    run_c(r'''
#include <stdint.h>
#include <stdio.h>
typedef struct { int polls_until_done, result; } NdsAudioStorageRequest;
#define NDS_STORAGE_RESEND_TICKS 1000u
static volatile uint32_t gNdsAudioStorageResends; static uint32_t now; static int idle_from;
static uint32_t tickGetCount(void) { return now; }
static int ndsAudioStorageIdles(void) { return (int)now >= idle_from; }
static int ndsAudioStorageReadAsyncPoll(NdsAudioStorageRequest *r)
{ now += 10u; return (r->polls_until_done-- <= 0) ? r->result : 0; }
''' + function(source, 'ndsAudioStorageReadAsyncWait') + r'''
static int check(int polls, int result, int idle, int want, uint32_t lost, uint32_t least, uint32_t most)
{
    NdsAudioStorageRequest r = { polls, result };
    int got;

    now = 5000u; gNdsAudioStorageResends = 0u; idle_from = idle;
    got = ndsAudioStorageReadAsyncWait(&r);
    if ((got == want) && (gNdsAudioStorageResends == lost) && (now - 5000u >= least) && (now - 5000u <= most)) return 0;
    printf("%d %d %d: %d, lost %u, after %u\n", polls, result, idle, got, (unsigned)gNdsAudioStorageResends, (unsigned)(now - 5000u));
    return 1;
}
int main(void)
{
    return check(3, 1, 0, 1, 0u, 0u, 60u) |            /* it lands */
           check(3, -1, 0, -1, 0u, 0u, 60u) |          /* the card refuses it */
           check(1000000, 1, 0, -1, 1u, 1000u, 1100u) |   /* lost: given up, and not before its time */
           check(900, 1, 5000 + 20000, 1, 0u, 9000u, 9100u) |   /* a slow card: the ARM7 is at it */
           check(100, 1, 0, 1, 0u, 1000u, 1100u);      /* it comes between the two looks */
}
''')
