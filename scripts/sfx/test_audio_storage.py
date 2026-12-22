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
    for (uint32_t operation = 1; operation <= 4; ++operation) {
        r.operation = operation; r.offset = r.destination = r.bytes = 0;
        assert(ndsAudioStorageValidate(&r, descriptor, size) ==
               (operation == NDS_AUDIO_STORAGE_OPEN_CARD || operation == NDS_AUDIO_STORAGE_CLOSE_CARD));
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


def test_real_reader_partial_lines_tail_and_failure():
    source = (ROOT / "src/nds/nds_audio_storage.c").read_text()
    run_c(r'''
#define _GNU_SOURCE
#include <assert.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <nds/nds_audio_storage.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif
static uint8_t rom_data[65539];
static uint32_t sRomBytes = sizeof(rom_data);
static uint8_t sStorageBounce[512] __attribute__((aligned(32)));
static NdsAudioStorageRequest sStorageRequest;
static unsigned sStorageMutex, calls, fail_at;
static uint32_t gNdsAudioStorageReads, gNdsAudioStorageBytes, gNdsAudioStorageBounceBytes;
/* The FNT page cache: this image has no name table, so no read takes it. */
#define NDS_STORAGE_FNT_PAGE_BYTES 512u
static uint8_t sStorageFntPage[NDS_STORAGE_FNT_PAGE_BYTES];
static uint32_t sStorageFntPageOffset;
static int sStorageFntPageReady;
static uint32_t gNdsAudioStorageFntPageHits, gNdsAudioStorageFntPageFills;
static struct { uint32_t fnt_rom_offset, fnt_size; } env = {0u, 0u};
#define g_envAppNdsHeader (&env)
static void mutexLock(unsigned *m) { assert((*m)++ == 0); }
static void mutexUnlock(unsigned *m) { assert(--(*m) == 0); }
static int ndsAudioStorageCall(uint32_t operation, uint32_t offset, void *dst, uint32_t bytes) {
    assert(operation == NDS_AUDIO_STORAGE_READ_CARD && sStorageMutex == 1);
    assert((((uintptr_t)dst | bytes) & 31) == 0);
    assert(bytes > 0 && bytes <= NDS_AUDIO_STORAGE_MAX_READ);
    assert(offset <= sizeof(rom_data) && bytes <= sizeof(rom_data) - offset);
    if (++calls == fail_at) return 0;
    memcpy(dst, rom_data + offset, bytes);
    return 1;
}
''' + function(source, "ndsAudioStorageReadCard") + r'''
int main(void) {
    for (size_t i = 0; i < sizeof(rom_data); ++i) rom_data[i] = (uint8_t)(i ^ (i >> 8));
    uint8_t *buffer;
#ifdef _WIN32
    buffer = VirtualAlloc((void *)0x02010000, 131072, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
#else
    buffer = mmap((void *)0x02010000, 131072, PROT_READ | PROT_WRITE,
                  MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
#endif
    assert(buffer == (void *)0x02010000);
    // All source/destination lane combinations; adjacent dirty bytes survive.
    for (unsigned from = 0; from < 32; ++from) {
        for (unsigned to = 0; to < 32; ++to) {
            memset(buffer, 0xa5, 2048);
            assert(ndsAudioStorageReadCard(NULL, from, buffer + 32 + to, 1001));
            assert(!memcmp(buffer + 32 + to, rom_data + from, 1001));
            for (unsigned i = 0; i < 32 + to; ++i) assert(buffer[i] == 0xa5);
            for (unsigned i = 32 + to + 1001; i < 2048; ++i) assert(buffer[i] == 0xa5);
        }
    }
    // An unaligned destination bounces only its head and tail lines.
    calls = 0;
    memset(buffer, 0xa5, 24576);
    assert(ndsAudioStorageReadCard(NULL, 5, buffer + 7, 20000));
    assert(!memcmp(buffer + 7, rom_data + 5, 20000));
    for (unsigned i = 0; i < 7; ++i) assert(buffer[i] == 0xa5);
    for (unsigned i = 20007; i < 24576; ++i) assert(buffer[i] == 0xa5);
    assert(calls == 3);
    // Cross the peer's bounded-read limit on the aligned fast path.
    calls = 0;
    assert(ndsAudioStorageReadCard(NULL, 1, buffer, 65536));
    assert(calls == 2 && !memcmp(buffer, rom_data + 1, 65536));
    for (unsigned count = 1; count <= 512; ++count) {
        assert(ndsAudioStorageReadCard(NULL, sizeof(rom_data) - count, buffer + 1, count));
        assert(!memcmp(buffer + 1, rom_data + sizeof(rom_data) - count, count));
    }
    unsigned before = calls;
    assert(ndsAudioStorageReadCard(NULL, sizeof(rom_data), NULL, 0));
    assert(!ndsAudioStorageReadCard(NULL, sizeof(rom_data), buffer, 1));
    assert(!ndsAudioStorageReadCard(NULL, UINT32_MAX, buffer, 32));
    assert(!ndsAudioStorageReadCard(NULL, 1, buffer, UINT32_MAX));
    assert(!ndsAudioStorageReadCard(NULL, 1, NULL, 32));
    sRomBytes = 20;
    assert(!ndsAudioStorageReadCard(NULL, 0, buffer, 20));
    sRomBytes = sizeof(rom_data);
    assert(calls == before && !sStorageMutex);
    calls = 0; fail_at = 2;
    assert(!ndsAudioStorageReadCard(NULL, 0, buffer, 65536));
    assert(calls == 2 && !sStorageMutex);
    assert(gNdsAudioStorageBounceBytes > 0 && gNdsAudioStorageBytes > 65536);
#ifdef _WIN32
    assert(VirtualFree(buffer, 0, MEM_RELEASE));
#else
    assert(munmap(buffer, 131072) == 0);
#endif
    return 0;
}
''')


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
static uint32_t gNdsAudioStorageWaitTicks64, gNdsAudioStorageWaitMaxTicks64, ticks;
static uint32_t gNdsAudioStorageWaitMaxFrame, gNdsAudioStorageWaitMaxOffset;
static uint32_t gNdsAudioStorageWaitMaxBytes, gNdsFrameCounter;
/* READ_CARD leaves this handshake for the queued async reader. */
static unsigned read_sync_calls;
static int ndsAudioStorageReadSync(uint32_t offset, void *dst, uint32_t bytes)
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
static bool ntrcardRomRead(int dma,uint32_t offset,void *out,uint32_t bytes) {
    assert(dma==-1);return ndsAudioStorageReadMap(offset,out,bytes);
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
    /* A small part ends on a sector; a whole one is cut as it always was. */
    calls=0;assert(ndsAudioStorageReadRomParts(612,output,3000,1024u,NULL,ndsAudioStorageServeGame)&&calls==4);
    assert(part[0].offset==612&&part[0].bytes==924&&part[1].offset==1536&&part[1].bytes==1024&&
           part[2].offset==2560&&part[2].bytes==1024&&part[3].offset==3584&&part[3].bytes==28);
    calls=0;assert(ndsAudioStorageReadRomParts(612,output,1024,8192u,NULL,ndsAudioStorageServeGame)&&calls==1&&part[0].bytes==1024);
    /* The music stands back between two small parts, never on a slow card. */
    calls=0;assert(ndsAudioStorageReadRom(0,output,8192)&&calls==1&&!slept);
    quick=1;calls=0;assert(ndsAudioStorageReadRom(0,output,8192)&&calls==8&&slept==7);
    calls=0;assert(ndsAudioStorageReadRomParts(612,output,9216,8192u,NULL,ndsAudioStorageServeGame)&&calls==2&&part[0].bytes==8192&&part[1].bytes==1024);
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
''' + function(source, "ndsAudioStorageReadQueue") + "\n" +
          function(source, "ndsAudioStorageReadAsync") + "\n" +
          function(source, "ndsAudioStorageReadLanding") + "\n" +
          function(source, "ndsAudioStorageReadAsyncPoll") + r'''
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

    /* A landing is the same request under its own operation. */
    flushes = 0;
    assert(ndsAudioStorageReadLanding(&line, 0x800, (void *)0x02001000, 4608));
    assert(line.operation == NDS_AUDIO_STORAGE_READ_CARD_LANDING && line.offset == 0x800);
    assert(ndsAudioStorageValidate(&line, 0x02000000, sRomBytes));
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
static uint32_t gNdsAudioStorageResends, gNdsAudioStorageWaitTicks64;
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
''' + function(source, "ndsAudioStorageLandingWait") + "\n"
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
    assert(now >= 5100 && gNdsAudioStorageResends == 1);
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
static uint32_t mailboxRecv(Mailbox *m) { uint32_t v; if (!mailboxTryRecv(m, &v)) longjmp(idle, 1); return v; }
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
static bool ntrcardRomRead(int d, uint32_t o, void *p, uint32_t n) { (void)d; (void)o; (void)p; (void)n; return false; }
static void ndsAudioStorageServeGame(void);
''' + function(source, "ndsAudioStorageReadRomParts") + r'''
/* A request is its letter: capitals are 10 KB of sound, the game's 4 KB. */
static void ndsAudioStorageServe(uint32_t message, int is_game) {
    static uint8_t to[16384]; const int sound = message >= 'A' && message <= 'Z';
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
