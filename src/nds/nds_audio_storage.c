/* The ARM9's card reads served by the ARM7 (nds_audio_main.c): synchronous
 * reads sent as asynchronous requests in rotating lines (a late answer to an
 * abandoned send lands where nobody polls), resends after a timeout, the
 * asynchronous reads the FGM cache and the motion prefetch poll
 * (ndsAudioStorageReadAsync), and the clips used as they land
 * (ndsAudioStorageReadLanding). ndsAudioStorageHealth feeds the freeze
 * report. */

#include <calico.h>
#include <nds/arm9/cache.h>
#include <string.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <dvm.h>
#include <nds/nds_audio_storage.h>
#include <nds/nds_card_errors.h>
#include <nds/nds_cold.h>
#include <nds/nds_load_ahead.h>
#include <nds/nds_platform.h>
#include <nds/nds_video.h>

_Static_assert(PxiChannel_User0 == NDS_AUDIO_STORAGE_CHANNEL,
               "A8 storage PXI channel changed");
_Static_assert(PxiChannel_User3 == NDS_AUDIO_STORAGE_GAME_CHANNEL,
               "game storage PXI channel changed");

/* Capture public mount metadata rather than depending on FatFs's private FIL
 * layout. SDK callers are in separate archive objects, so the linker wrapper
 * sees both automatic mounts and the fatMount compatibility entry points. */
extern bool __real_dvmMountVolume(const char *, DvmDisc *, sec_t, const char *);
extern void __real_dvmUnmountVolume(const char *);
static const devoptab_t *sRomDevice;
static DvmDisc *sRomDisc;
static uint32_t sRomVolumeSector;
static void *sRomExtentAllocation;
static NdsAudioStorageMap sRomMap;

static Mutex sStorageMutex;
static Mutex sRomInitMutex;
static NdsAudioStorageRequest sStorageRequest;
/* Synchronous reads go out as READ_CARD_ASYNC through these lines, in
 * rotation, so a late answer to an abandoned send lands in a line nobody is
 * polling. */
#define NDS_STORAGE_SYNC_LINES 4u
static NdsAudioStorageRequest sStorageSyncLines[NDS_STORAGE_SYNC_LINES];
static uint32_t sStorageSyncLine;
static NdsAudioStorageHealth sStorageHealth;
/* A read the ARM7 has not answered after this long is sent again. */
#define NDS_STORAGE_RESEND_TICKS ticksFromUsec(500000u)
volatile uint32_t gNdsAudioStorageResends;
volatile uint32_t gNdsAudioStorageStaleReplies;
/* Small reads are served from the sectors kept here, a row of them read at a
 * time: most go on where the last one ended, or begin just behind a file's
 * end. A card reads whole sectors and takes its time before the first, so a
 * load pays for how often it asks. One four-player match asked 3,389 times
 * while it loaded: 2,070 times for the fighters' texture list (records of 112
 * bytes, three requests each: the bytes up to a line, the lines, the rest),
 * 707 times for names, a sector of the FNT each. With these rules and the name
 * table below it asks 460 times (test_audio_storage.py). Dropped on ROM
 * open/close. */
#define NDS_STORAGE_SECTOR 512u
#define NDS_STORAGE_KEPT_SECTORS 4u
/* Whole sectors go straight to where they are wanted from this size on. */
#define NDS_STORAGE_DIRECT_BYTES 1024u
static uint8_t sStorageKept[NDS_STORAGE_SECTOR * NDS_STORAGE_KEPT_SECTORS]
    __attribute__((aligned(32)));
static uint32_t sStorageKeptOffset;
static uint32_t sStorageKeptBytes; /* 0: none */
/* Every file of the ROM by its path's hash: names.bin, which
 * scripts/nds_nitrofs_names.py makes with the ROM. NitroROM finds a name by
 * walking the FNT entry by entry, through every directory on the way: three to
 * seven sectors a name. Here a hash says which sector has its row, or, if that
 * one is full, where to go on from. It is the hash of the path up to the file
 * name's fourth letter: files that are used together are mostly named alike,
 * and the sector that was read last often has the next name too (a match looks
 * up some 200 names in 65 to 80 reads). */
typedef struct NdsStorageName
{
    uint32_t hash;
    uint16_t check;
    uint16_t file_id;
} NdsStorageName;
#define NDS_STORAGE_NAMES_MAGIC 0x314d414eu /* "NAM1" */
#define NDS_STORAGE_NAMES_NONE 0xffffu
#define NDS_STORAGE_NAMES_LETTERS 4u
#define NDS_STORAGE_NAMES_PER_PAGE (NDS_STORAGE_SECTOR / sizeof(NdsStorageName))
static NdsStorageName sStorageNames[NDS_STORAGE_NAMES_PER_PAGE]
    __attribute__((aligned(32)));
static uint32_t sStorageNamesOffset; /* of its first page, 0: no table */
static uint32_t sStorageNamesPages;
static uint32_t sStorageNamesPage; /* the one that is here + 1, 0: none */
static uint32_t sStorageNamesBad;  /* one the card refused + 1: not asked again */
volatile uint32_t gNdsAudioStorageNameReads;
static uint32_t sStorageSequence;
static NitroRom sCardRom;
static int sCardRomReady;
static uint32_t sRomBytes;

volatile uint32_t gNdsAudioStorageCardRoute;
volatile uint32_t gNdsAudioStorageRequests;
volatile uint32_t gNdsAudioStorageReads;
volatile uint32_t gNdsAudioStorageBytes;
volatile uint32_t gNdsAudioStorageBounceBytes;
volatile uint32_t gNdsAudioStorageFailures;
/* ARM9 time blocked in the PXI round-trip, in /64 system ticks (x64 for
 * cpuGetTiming units). Zero them at a frame marker to price a window. */
volatile uint32_t gNdsAudioStorageAsyncRequests;
volatile uint32_t gNdsAudioStorageWaitTicks64;
volatile uint32_t gNdsAudioStorageWaitMaxTicks64;
/* The longest wait's frame (gNdsFrameCounter), ROM offset and size. */
volatile uint32_t gNdsAudioStorageWaitMaxFrame;
volatile uint32_t gNdsAudioStorageWaitMaxOffset;
volatile uint32_t gNdsAudioStorageWaitMaxBytes;
extern volatile uint32_t gNdsFrameCounter;
volatile uint32_t gNdsAudioStorageMapFailure;
volatile uint32_t gNdsAudioStorageMapDevice;
volatile uint32_t gNdsAudioStorageMapVolumeSector;
volatile uint32_t gNdsAudioStorageMapFirstCluster;
volatile uint32_t gNdsAudioStorageMapExtentCount;
volatile uint32_t gNdsAudioStorageMapAddress;

bool __wrap_dvmMountVolume(const char *name, DvmDisc *disc,
                           sec_t start_sector, const char *fstype)
{
    bool ok = __real_dvmMountVolume(name, disc, start_sector, fstype);
    const char *argv0 = g_envNdsArgvHeader->argv[0];
    if (ok && argv0 && !strcmp(fstype, "vfat"))
    {
        char prefix[34];
        size_t len = strnlen(name, 32);
        memcpy(prefix, name, len);
        prefix[len] = ':'; prefix[len + 1] = 0;
        const devoptab_t *mounted = GetDeviceOpTab(prefix);
        if (mounted && mounted == GetDeviceOpTab(argv0))
        {
            sRomDevice = mounted;
            sRomDisc = disc;
            sRomVolumeSector = start_sector;
        }
    }
    return ok;
}

void __wrap_dvmUnmountVolume(const char *name)
{
    if (sRomDevice && GetDeviceOpTab(name) == sRomDevice)
    {
        sRomDevice = NULL;
        sRomDisc = NULL;
    }
    __real_dvmUnmountVolume(name);
}

/* The game cannot get at its own files, and nothing goes on without them. What can be
 * done about it, on the lower screen: until 2026-12-23 both screens stayed black. */
#define NDS_STORAGE_HALT_NO_VOLUME 1u   /* no SD card where the start says the ROM is */
#define NDS_STORAGE_HALT_NO_FILE 2u     /* or no such file there */
#define NDS_STORAGE_HALT_NO_NAME 8u     /* the start did not say, and the slot has not got it */
NDS_COLD void __attribute__((noinline, used, noreturn)) ndsAudioStorageInitHalt(uint32_t reason)
{
    gNdsAudioStorageMapFailure = reason;
    ndsVideoLightLowerScreen();
    if ((reason == NDS_STORAGE_HALT_NO_VOLUME) || (reason == NDS_STORAGE_HALT_NO_FILE) ||
        (reason == NDS_STORAGE_HALT_NO_NAME))
    {
        ndsConsolePrintf("\x1b[7;1HThe game cannot find its file."
                         "\x1b[9;1HOn a DS: start it from an up-"
                         "\x1b[10;1Hto-date menu, for example"
                         "\x1b[11;1HTWiLight Menu++.");
        ndsConsolePrintf("\x1b[13;1HIn melonDS: its SD card image"
                         "\x1b[14;1H(DLDI) may be full. Delete the"
                         "\x1b[15;1Himage or make it larger.");
    }
    else
    {
        ndsConsolePrintf("\x1b[9;1H" NDS_CARD_LINE);
    }
    ndsConsolePrintf("\x1b[17;1H(start %lu)", (unsigned long)reason);
    DC_FlushAll();
    for (;;) { __asm__ volatile("" ::: "memory"); }
}

static int ndsAudioStorageFatSector(void *unused, uint32_t sector, uint8_t *out)
{
    (void)unused;
    if (!dvmDiscReadSectors(sRomDisc, sStorageKept, sector, 1u)) return 0;
    memcpy(out, sStorageKept, 512u);
    return 1;
}

static uint32_t ndsAudioStorageHeaderWord(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t ndsAudioStorageHeaderSize(const uint8_t *header, uint32_t file_bytes)
{
    /* The libnds argv structure at 0x02fffe70 overlaps the application-header
     * ntr_rom_size field at 0x02fffe80. The original SDK reader never used that
     * overwritten field. Read the immutable file header, and bind its FAT/FNT
     * identity to the still-valid fields in the running application's header. */
    uint32_t bytes = ndsAudioStorageHeaderWord(header + 0x80);
    if (bytes < 512u || bytes > file_bytes ||
        bytes > ndsAudioStorageCardCapacity(g_envAppNdsHeader->device_capacity) ||
        ndsAudioStorageHeaderWord(header + 0x40) != g_envAppNdsHeader->fnt_rom_offset ||
        ndsAudioStorageHeaderWord(header + 0x44) != g_envAppNdsHeader->fnt_size ||
        ndsAudioStorageHeaderWord(header + 0x48) != g_envAppNdsHeader->fat_rom_offset ||
        ndsAudioStorageHeaderWord(header + 0x4c) != g_envAppNdsHeader->fat_size) return 0;
    return bytes;
}

static int ndsAudioStorageBuildMap(const char *path)
{
    struct stat st;
    NdsAudioFatVolume volume;
    uint32_t count, filled, bytes;
    int fd;
    _Static_assert(sizeof(st.st_ino) >= 4, "FAT first-cluster inode is truncated");
    if (!sRomDisc || sRomDevice != GetDeviceOpTab(path) ||
        sRomDisc->sector_shift != 9 || sRomDisc->io_type > BlkDevice_TwlNandAes)
        return 1;
    fd = open(path, O_RDONLY);
    if (fd < 0) return 2;
    int ok = fstat(fd, &st) == 0 && st.st_size >= 512 &&
             (uint64_t)st.st_size <= UINT32_MAX &&
             read(fd, sStorageKept, NDS_STORAGE_SECTOR) == (int)NDS_STORAGE_SECTOR;
    close(fd);
    if (!ok || !st.st_ino || (uint32_t)st.st_dev != sRomDisc->io_type) return 3;
    sRomBytes = ndsAudioStorageHeaderSize(sStorageKept, (uint32_t)st.st_size);
    if (!sRomBytes) return 3;
    if (!ndsAudioFatOpen(&volume, ndsAudioStorageFatSector, NULL,
                        sRomVolumeSector, sRomDisc->num_sectors)) return 4;
    if (!ndsAudioFatExtents(&volume, ndsAudioStorageFatSector, NULL,
                (uint32_t)st.st_ino, sRomBytes, NULL, 0, &count) ||
        count > (UINT32_MAX - 63u) / sizeof(NdsAudioExtent)) return 5;
    bytes = (count * sizeof(NdsAudioExtent) + 31u) & ~31u;
    sRomExtentAllocation = malloc(bytes + 31u);
    if (!sRomExtentAllocation) return 6;
    NdsAudioExtent *extents = (NdsAudioExtent *)
        (((uintptr_t)sRomExtentAllocation + 31u) & ~(uintptr_t)31u);
    if (!ndsAudioFatExtents(&volume, ndsAudioStorageFatSector, NULL,
                (uint32_t)st.st_ino, sRomBytes, extents, count, &filled) ||
        filled != count || !ndsAudioExtentsValid(extents, count,
                    sRomBytes, sRomDisc->num_sectors))
    {
        free(sRomExtentAllocation); sRomExtentAllocation = NULL;
        return 7;
    }
    sRomMap = (NdsAudioStorageMap){
        .abi = NDS_AUDIO_STORAGE_ABI, .device = sRomDisc->io_type,
        .rom_bytes = sRomBytes, .extent_count = count,
        .extents = (uint32_t)(uintptr_t)extents,
        .reserved = { (uint32_t)(uintptr_t)&sStorageHealth, 0u, 0u }
    };
    memset(&sStorageHealth, 0, sizeof(sStorageHealth));
    DC_FlushRange(&sStorageHealth, sizeof(sStorageHealth));
    DC_FlushRange(extents, bytes);
    gNdsAudioStorageMapDevice = sRomMap.device;
    gNdsAudioStorageMapVolumeSector = sRomVolumeSector;
    gNdsAudioStorageMapFirstCluster = (uint32_t)st.st_ino;
    gNdsAudioStorageMapExtentCount = count;
    gNdsAudioStorageMapAddress = sRomMap.extents;
    return 0;
}

/* The freeze report's view of the ARM7 service (nds_freeze_diagnostics.c). */
const NdsAudioStorageHealth *ndsAudioStorageHealth(void)
{
    DC_InvalidateRange(&sStorageHealth, sizeof(sStorageHealth));
    return &sStorageHealth;
}

static uint32_t ndsAudioStorageNextSequence(void)
{
    uint32_t sequence = (sStorageSequence + 1u) & 0xffffu;

    if (sequence == 0u) sequence = 1u;
    sStorageSequence = sequence;
    return sequence;
}

/* The ARM7 has nothing to read: a request it has not answered was lost. */
int ndsAudioStorageIdles(void)
{
    DC_InvalidateRange(&sStorageHealth, sizeof(sStorageHealth));
    return sStorageHealth.current == 0u;
}

/* P3 freeze report (owner hardware, 2026-10-07): a synchronous card read
 * sent with pxiSendAndReceive was never answered -- the game thread waited in
 * pxiEndReceive with both PXI FIFOs empty, so the ARM7 had taken the word
 * and never replied (its storage mailbox dropping it when full, or the
 * service stalled behind higher-priority radio threads). pxiEndReceive has
 * no timeout. A read now goes out as READ_CARD_ASYNC, whose answer the ARM7
 * writes into the request line, and the game thread polls that line; a read
 * not answered within half a second is sent again on the next line, three
 * times at most (gNdsAudioStorageResends), and the last send is waited for.
 * Not while the ARM7 is at a read, ours or one before it: a card may need
 * seconds to refuse one, and would refuse it four times over.
 * The ARM7 answers the game's reads in order, so no earlier send can land after
 * the one that returns. A dropped request is answered by its resend; a stalled
 * service keeps the report counting, which tells the two apart.
 *
 * A read the card refuses is asked for `tries` times in all.
 *
 * To leave what is read ahead goes the way of those requests
 * (ndsAudioStorageReadQueue) and not the game's: in one mailbox none of them can
 * be behind it. On a quick card the ARM7 empties the game's first; the stop was
 * answered there with requests still waiting in the other, which it then read
 * into memory that had been given back (found by reading, 2026-12-23;
 * scripts/loads/test_load_ahead_both.py). */
static int ndsAudioStorageAsk(uint32_t operation, uint32_t offset,
                              void *destination, uint32_t bytes,
                              uint32_t tries)
{
    uint32_t wait_start = (uint32_t)tickGetCount();
    uint32_t waited;
    uint32_t sequence;
    uint32_t done;
    uint32_t attempt;

    if (bytes != 0u)
    {
        DC_FlushRange(destination, bytes);
    }
    gNdsAudioStorageRequests++;
    for (attempt = 0u;; attempt++)
    {
        NdsAudioStorageRequest *line =
            &sStorageSyncLines[sStorageSyncLine++ % NDS_STORAGE_SYNC_LINES];
        uint32_t sent;

        sequence = ndsAudioStorageNextSequence();
        *line = (NdsAudioStorageRequest){
            .abi = NDS_AUDIO_STORAGE_ABI, .operation = operation,
            .sequence = sequence, .offset = offset,
            .destination = (uint32_t)(uintptr_t)destination, .bytes = bytes
        };
        DC_FlushRange(line, sizeof(*line));
        pxiSend((PxiChannel)((operation == NDS_AUDIO_STORAGE_STOP_AHEAD) ?
                             NDS_AUDIO_STORAGE_CHANNEL :
                             NDS_AUDIO_STORAGE_GAME_CHANNEL),
                (uint32_t)(uintptr_t)line >> 5);
        sent = (uint32_t)tickGetCount();
        done = 0u;
        for (;;)
        {
            uint32_t word;

            DC_InvalidateRange(line, sizeof(*line));
            word = ((volatile NdsAudioStorageRequest *)line)->reserved[1];
            if ((word & NDS_AUDIO_STORAGE_ASYNC_DONE) != 0u)
            {
                if (((word >> 8) & 0xffffu) == sequence)
                {
                    done = word;
                    break;
                }
                /* A late answer to this line's earlier send: ours, if it
                 * comes, overwrites it. */
                gNdsAudioStorageStaleReplies++;
            }
            if (((attempt + 1u) < NDS_STORAGE_SYNC_LINES) &&
                (((uint32_t)tickGetCount() - sent) >=
                 NDS_STORAGE_RESEND_TICKS) && ndsAudioStorageIdles())
            {
                break;
            }
        }
        if ((done == (NDS_AUDIO_STORAGE_ASYNC_DONE |
                      ndsAudioStorageReply(sequence, NDS_AUDIO_STORAGE_OK))) ||
            ((done != 0u) && ((attempt + 1u) >= tries)))
        {
            /* Answered, or refused as often as it may ask (a real error). */
            break;
        }
        gNdsAudioStorageResends++;
    }
    waited = (uint32_t)tickGetCount() - wait_start;
    gNdsAudioStorageWaitTicks64 += waited;
    if (waited > gNdsAudioStorageWaitMaxTicks64)
    {
        gNdsAudioStorageWaitMaxTicks64 = waited;
        gNdsAudioStorageWaitMaxFrame = gNdsFrameCounter;
        gNdsAudioStorageWaitMaxOffset = offset;
        gNdsAudioStorageWaitMaxBytes = bytes;
    }
    if (bytes != 0u) DC_InvalidateRange(destination, bytes);
    if (done != (NDS_AUDIO_STORAGE_ASYNC_DONE |
                 ndsAudioStorageReply(sequence, NDS_AUDIO_STORAGE_OK)))
    {
        gNdsAudioStorageFailures++;
        return 0;
    }
    return 1;
}

static int ndsAudioStorageReadSync(uint32_t offset, void *destination,
                                   uint32_t bytes, uint32_t tries)
{
    return ndsAudioStorageAsk(NDS_AUDIO_STORAGE_READ_CARD_ASYNC, offset,
                              destination, bytes, tries);
}

/* A read whose bytes are wanted: nds_card_errors.c says how often it may ask,
 * twice on a card that is well, and is told what came of it. */
static int ndsAudioStorageReadWanted(uint32_t offset, void *destination,
                                     uint32_t bytes)
{
    const uint32_t tries = ndsCardTries(offset, bytes);
    const uint32_t start = (uint32_t)tickGetCount();

    if (tries == 0u) return 0;
    if (ndsAudioStorageReadSync(offset, destination, bytes, tries))
    {
        ndsCardGave(offset, bytes);
        return 1;
    }
    ndsCardRefused(offset, bytes, ((uint32_t)tickGetCount() - start) | 1u);
    return 0;
}

static int ndsAudioStorageCall(uint32_t operation, uint32_t offset,
                               void *destination, uint32_t bytes)
{
    uint32_t reply;
    uint32_t sequence;

    if (operation == NDS_AUDIO_STORAGE_READ_CARD)
    {
        return ndsAudioStorageReadWanted(offset, destination, bytes);
    }
    sequence = (sStorageSequence + 1u) & 0xffffu;
    if (sequence == 0u) sequence = 1u;
    sStorageSequence = sequence;
    sStorageRequest = (NdsAudioStorageRequest){
        .abi = NDS_AUDIO_STORAGE_ABI, .operation = operation,
        .sequence = sequence, .offset = offset,
        .destination = (uint32_t)(uintptr_t)destination, .bytes = bytes
    };
    if (bytes != 0u)
    {
        /* Every output passed here owns whole cache lines. Flush before the
         * handoff so a later eviction cannot overwrite ARM7's fresh bytes. */
        DC_FlushRange(destination, bytes);
    }
    DC_FlushRange(&sStorageRequest, sizeof(sStorageRequest));
    gNdsAudioStorageRequests++;
    {
        uint32_t wait_start = (uint32_t)tickGetCount();
        uint32_t waited;
        reply = pxiSendAndReceive((PxiChannel)NDS_AUDIO_STORAGE_CHANNEL,
                                 (uint32_t)(uintptr_t)&sStorageRequest >> 5);
        waited = (uint32_t)tickGetCount() - wait_start;
        gNdsAudioStorageWaitTicks64 += waited;
        if (waited > gNdsAudioStorageWaitMaxTicks64)
        {
            gNdsAudioStorageWaitMaxTicks64 = waited;
            gNdsAudioStorageWaitMaxFrame = gNdsFrameCounter;
            gNdsAudioStorageWaitMaxOffset = offset;
            gNdsAudioStorageWaitMaxBytes = bytes;
        }
    }
    if (bytes != 0u) DC_InvalidateRange(destination, bytes);
    if (reply != ndsAudioStorageReply(sequence, NDS_AUDIO_STORAGE_OK))
    {
        gNdsAudioStorageFailures++;
        return 0;
    }
    return 1;
}

/* How much of a read may go straight from the card to `out` here: whole
 * sectors, from a sector's start, to a word. The lines at both ends must lie
 * in the read's own destination, [begin, end): the ARM9 drops them from its
 * cache around the transfer, and a neighbour's bytes with them. 0: nothing. */
static uint32_t ndsAudioStorageDirectBytes(uint32_t offset, uintptr_t out,
                                           uintptr_t begin, uintptr_t end)
{
    uint32_t bytes = (uint32_t)(end - out);

    if ((bytes < NDS_STORAGE_DIRECT_BYTES) || (end - 1u > UINT32_MAX) ||
        ((offset & (NDS_STORAGE_SECTOR - 1u)) != 0u) || ((out & 3u) != 0u) ||
        ((out & ~(uintptr_t)31u) < begin) ||
        !ndsAudioStorageMainRange((uint32_t)out, bytes))
    {
        return 0u;
    }
    if (bytes > NDS_AUDIO_STORAGE_MAX_READ) bytes = NDS_AUDIO_STORAGE_MAX_READ;
    bytes &= ~(NDS_STORAGE_SECTOR - 1u);
    if (((out + bytes + 31u) & ~(uintptr_t)31u) > end)
        bytes -= NDS_STORAGE_SECTOR;
    return bytes;
}

/* Keep the sectors that the `bytes` from `offset` on lie in, as far as there
 * is room. If the card refuses them, only the one with `offset`: a bad sector
 * must not take its good neighbours with it. */
static int ndsAudioStorageKeep(uint32_t offset, uint32_t bytes)
{
    const uint32_t rom_bytes = sRomBytes;

    sStorageKeptBytes = 0u;
    for (;;)
    {
        uint32_t first = offset & ~(NDS_STORAGE_SECTOR - 1u);
        uint32_t size = (offset - first + bytes + NDS_STORAGE_SECTOR - 1u) &
                        ~(NDS_STORAGE_SECTOR - 1u);
        const int one = (size <= NDS_STORAGE_SECTOR);
        int read;

        if (size > sizeof(sStorageKept)) size = sizeof(sStorageKept);
        if (size > rom_bytes - first)
        {
            /* The ROM may end inside a line: whole lines up to its last byte. */
            size = (rom_bytes - first + 31u) & ~31u;
            first = rom_bytes - size;
        }
        if (one)
            read = ndsAudioStorageCall(NDS_AUDIO_STORAGE_READ_CARD, first,
                                       sStorageKept, size);
        else
        {
            /* A row is asked for once, and none where the card has refused
             * something before. Nobody waits for what lies behind the wanted
             * sector: each of those may be asked for once more. */
            read = (ndsCardSuspects(first, size) == 0u);
            if (read)
            {
                read = ndsAudioStorageReadSync(first, sStorageKept, size, 1u);
                if (!read) ndsCardRefused(first, size, 0u);
            }
        }
        if (read)
        {
            sStorageKeptOffset = first;
            sStorageKeptBytes = size;
            return 1;
        }
        if (one) return 0;
        bytes = 1u;
    }
}

static bool ndsAudioStorageReadCard(void *unused, uint32_t offset,
                                   void *destination, uint32_t bytes)
{
    const uintptr_t begin = (uintptr_t)destination;
    const uintptr_t end = begin + bytes;
    uintptr_t out = begin;
    uint32_t rom_bytes = sRomBytes;
    int ok = 1;
    (void)unused;
    if ((rom_bytes < sizeof(sStorageKept)) ||
        (offset > rom_bytes) || (bytes > rom_bytes - offset) ||
        ((destination == NULL) && (bytes != 0u))) return false;
    mutexLock(&sStorageMutex);
    while (out != end)
    {
        const uint32_t left = (uint32_t)(end - out);
        const uint32_t kept = offset - sStorageKeptOffset;
        uint32_t part;

        if (kept < sStorageKeptBytes)
        {
            part = sStorageKeptBytes - kept;
            if (part > left) part = left;
            memcpy((void *)out, sStorageKept + kept, part);
            gNdsAudioStorageBounceBytes += part;
        }
        else if ((part = ndsLoadAheadTake(offset, (void *)out, left)) != 0u)
        {
            /* A loading scene's, read ahead (nds_load_ahead.c). */
            gNdsAudioStorageBounceBytes += part;
        }
        else
        {
            part = ndsAudioStorageDirectBytes(offset, out, begin, end);
            if (part != 0u) part = ndsLoadAheadMissing(offset, part);
            if (part == 0u)
            {
                /* Up to where the rest can go straight to its place, or else
                 * all there is room for. */
                uint32_t want = NDS_STORAGE_SECTOR -
                                (offset & (NDS_STORAGE_SECTOR - 1u));

                while ((want < left) && (want < sizeof(sStorageKept)) &&
                       (ndsAudioStorageDirectBytes(offset + want, out + want,
                                                   begin, end) == 0u))
                    want += NDS_STORAGE_SECTOR;
                ok = ndsAudioStorageKeep(offset, want < left ?
                                         want : sizeof(sStorageKept));
            }
            else
                ok = ndsAudioStorageCall(NDS_AUDIO_STORAGE_READ_CARD, offset,
                                         (void *)out, part);
            if (!ok)
            {
                /* A scene cannot load without its files: it waits for them. */
                if (ndsCardWaitForFile() == 0u) break;
                ok = 1;
                continue;
            }
            /* Kept: the next turn takes them from there. */
            if (part == 0u) continue;
        }
        gNdsAudioStorageReads++;
        gNdsAudioStorageBytes += part;
        out += part;
        offset += part;
    }
    mutexUnlock(&sStorageMutex);
    return ok != 0;
}

/* The file at `path` (from the root, with or without a leading slash) by the
 * name table. -1: it is not in there, or there is no table; the FNT knows. */
int ndsAudioStorageFindFile(const char *path)
{
    uint32_t hash = 0x811c9dc5u;
    uint32_t group = hash;
    uint32_t check = 0u;
    uint32_t letters = 0u;
    uint32_t page;
    uint32_t tries;
    int file_id = -1;

    if (sStorageNamesOffset == 0u) return -1;
    while (*path == '/') path++;
    for (; *path != '\0'; path++)
    {
        hash = (hash ^ (uint8_t)*path) * 0x01000193u;
        check = check * 31u + (uint8_t)*path;
        letters = (*path == '/') ? 0u : letters + 1u;
        if (letters <= NDS_STORAGE_NAMES_LETTERS) group = hash;
    }
    check = (check ^ (check >> 16)) & 0xffffu;
    page = (uint32_t)(((uint64_t)group * sStorageNamesPages) >> 32);
    mutexLock(&sStorageMutex);
    for (tries = 0u; (tries < sStorageNamesPages) && (file_id < 0); tries++)
    {
        uint32_t i;

        if (sStorageNamesPage != page + 1u)
        {
            if (sStorageNamesBad == page + 1u) break;
            int read;

            sStorageNamesPage = 0u;
            gNdsAudioStorageNameReads++;
            /* Without it a name is found all the same: no load waits for it. */
            gNdsCardOptional++;
            read = (ndsLoadAheadTake(sStorageNamesOffset + page * NDS_STORAGE_SECTOR,
                                     sStorageNames, sizeof(sStorageNames)) ==
                    sizeof(sStorageNames)) ||
                   ndsAudioStorageCall(NDS_AUDIO_STORAGE_READ_CARD,
                                       sStorageNamesOffset + page * NDS_STORAGE_SECTOR,
                                       sStorageNames, sizeof(sStorageNames));
            gNdsCardOptional--;
            if (!read)
            {
                sStorageNamesBad = page + 1u;
                break;
            }
            sStorageNamesPage = page + 1u;
        }
        for (i = 0u; (i < NDS_STORAGE_NAMES_PER_PAGE) &&
                     (sStorageNames[i].file_id != NDS_STORAGE_NAMES_NONE); i++)
        {
            if ((sStorageNames[i].hash == hash) && (sStorageNames[i].check == check))
            {
                file_id = sStorageNames[i].file_id;
                break;
            }
        }
        /* Rows are filled from the first on, and a name goes on to the next
         * page only when this one has no room left. */
        if (i < NDS_STORAGE_NAMES_PER_PAGE) break;
        page = (page + 1u) % sStorageNamesPages;
    }
    mutexUnlock(&sStorageMutex);
    return file_id;
}

/* names.bin begins with a sector that says which ROM it was made for. One that
 * another tool has packed anew may number its files otherwise: then the FNT is
 * walked, as it is in a ROM without the table. */
static void ndsAudioStorageOpenNames(NitroRom *rom)
{
    uint32_t head[5];
    const int file = nitroromResolvePath(rom, NITROROM_ROOT_DIR, "names.bin");
    uint32_t bytes;

    sStorageNamesOffset = 0u;
    sStorageNamesPage = 0u;
    sStorageNamesBad = 0u;
    if ((file < 0) || (file >= rom->num_files)) return;
    bytes = nitroromGetFileSize(rom, (uint16_t)file);
    if ((bytes < 2u * NDS_STORAGE_SECTOR) ||
        !nitroromReadFile(rom, (uint16_t)file, 0u, head, sizeof(head)) ||
        (head[0] != NDS_STORAGE_NAMES_MAGIC) ||
        (head[1] != rom->num_files) ||
        (head[2] != g_envAppNdsHeader->fnt_size) ||
        (head[3] != g_envAppNdsHeader->fnt_rom_offset) ||
        (head[4] != bytes / NDS_STORAGE_SECTOR - 1u))
        return;
    sStorageNamesPages = head[4];
    sStorageNamesOffset = nitroromGetFileOffset(rom, (uint16_t)file) +
                          NDS_STORAGE_SECTOR;
}

static int ndsAudioStorageReadQueue(NdsAudioStorageRequest *request,
                                    uint32_t operation, uint32_t rom_offset,
                                    void *destination, uint32_t bytes)
{
    static uint32_t sequence;
    uintptr_t address = (uintptr_t)destination;

    if ((request == NULL) || (((uintptr_t)request & 31u) != 0u) ||
        (sCardRomReady == 0) || (bytes == 0u) ||
        (bytes > NDS_AUDIO_STORAGE_MAX_READ) ||
        (((address | bytes) & 31u) != 0u) || (address > UINT32_MAX) ||
        !ndsAudioStorageMainRange((uint32_t)address, bytes) ||
        (rom_offset > sRomBytes) || (bytes > sRomBytes - rom_offset) ||
        (ndsCardRests(rom_offset, bytes) != 0u))
    {
        return 0;
    }
    sequence = (sequence + 1u) & 0xffffu;
    if (sequence == 0u) sequence = 1u;
    *request = (NdsAudioStorageRequest){
        .abi = NDS_AUDIO_STORAGE_ABI, .operation = operation,
        .sequence = sequence, .offset = rom_offset,
        .destination = (uint32_t)address, .bytes = bytes
    };
    /* No dirty line may later write back over the ARM7's bytes. */
    DC_FlushRange(destination, bytes);
    DC_FlushRange(request, sizeof(*request));
    gNdsAudioStorageRequests++;
    gNdsAudioStorageAsyncRequests++;
    pxiSend((PxiChannel)((operation == NDS_AUDIO_STORAGE_READ_CARD_LANDING) ?
                         NDS_AUDIO_STORAGE_GAME_CHANNEL :
                         NDS_AUDIO_STORAGE_CHANNEL),
            (uint32_t)(uintptr_t)request >> 5);
    return 1;
}

/* Queue one read and return at once; the ARM7 writes its reply into the
 * request's own line (NDS_AUDIO_STORAGE_READ_CARD_ASYNC). The caller owns
 * `request` (one aligned line) and the destination lines until the poll says
 * done. `rom_offset` is ROM-absolute. -> 1 queued, 0 refused (nothing sent), as
 * while the place rests. */
int ndsAudioStorageReadAsync(NdsAudioStorageRequest *request,
                             uint32_t rom_offset, void *destination,
                             uint32_t bytes)
{
    return ndsAudioStorageReadQueue(request, NDS_AUDIO_STORAGE_READ_CARD_ASYNC,
                                    rom_offset, destination, bytes);
}

int ndsAudioStorageReadAhead(NdsAudioStorageRequest *request,
                             uint32_t rom_offset, void *destination,
                             uint32_t bytes)
{
    /* Nobody waits for these: not where the card has refused something. */
    return (ndsCardSuspects(rom_offset, bytes) == 0u) &&
           ndsAudioStorageReadQueue(request, NDS_AUDIO_STORAGE_READ_CARD_AHEAD,
                                    rom_offset, destination, bytes);
}

int ndsAudioStorageAheadPoll(NdsAudioStorageRequest *request)
{
    uint32_t done;

    DC_InvalidateRange(request, sizeof(*request));
    done = ((volatile NdsAudioStorageRequest *)request)->reserved[1];
    if ((done & NDS_AUDIO_STORAGE_ASYNC_DONE) == 0u) return 0;
    if (done == (NDS_AUDIO_STORAGE_ASYNC_DONE |
                 ndsAudioStorageReply(request->sequence, NDS_AUDIO_STORAGE_OK)))
        return 1;
    return (done == (NDS_AUDIO_STORAGE_ASYNC_DONE |
                     ndsAudioStorageReply(request->sequence,
                                          NDS_AUDIO_STORAGE_STOPPED))) ? 2 : -1;
}

void ndsAudioStorageStopAhead(void)
{
    (void)ndsAudioStorageAsk(NDS_AUDIO_STORAGE_STOP_AHEAD, 0u, NULL, 0u, 1u);
}

void ndsAudioStorageForget(void)
{
    ndsLoadAheadEnd();
    sStorageKeptBytes = 0u;
}

/* ndsAudioStorageReadAsync, whose bytes may be used as they land. */
int ndsAudioStorageReadLanding(NdsAudioStorageRequest *request,
                               uint32_t rom_offset, void *destination,
                               uint32_t bytes)
{
    return ndsAudioStorageReadQueue(request,
                                    NDS_AUDIO_STORAGE_READ_CARD_LANDING,
                                    rom_offset, destination, bytes);
}

#if defined(NDS_LAB_FOURCPU_WORDS) && NDS_LAB_FOURCPU_WORDS
/* LAB: a landing is not let on before it could have landed evenly over this
 * many cpuGetTiming ticks from its request (0: as it lands). The match must
 * come out the same (bench.py --set, its digests). */
__attribute__((used)) volatile uint32_t gNdsLabLandingTicks;
#endif

/* Wait until the first `need` bytes of a landing may be read (0: only look).
 * -> how many may be, a multiple of 32; `bytes` only once the ARM7 has replied
 * and is done with the request's line. -1 when the read failed, or was not
 * answered within half a second of `sent` (its tickGetCount; see
 * ndsAudioStorageReadSync). A synchronous read of the same bytes is safe then:
 * the ARM7 answers the game's reads in order, and both are, so nothing sent
 * before it can land after it.
 *
 * WHY THE BYTES ARE READ RIGHT. The ARM7 counts a part once it is in main
 * memory (ndsAudioStorageReadRomParts, nds_audio_main.c). On this side only
 * the data cache can be in the way:
 * - The request's DC_FlushRange wrote back and dropped every line of the
 *   destination, and drained the write buffer, before the request was sent; no
 *   line of it is dirty, so none is written back over the ARM7's bytes.
 * - Nothing here reads or writes the destination until the count covers it.
 *   The first load of a line is then a miss, and main memory has the bytes. No
 *   line is filled unasked: this cache does not read ahead.
 * - Destination, size and parts are multiples of 32, so a line has landed whole
 *   or not at all, and shares no byte with a neighbour's data. The caller hands
 *   out nothing below destination + bytes meanwhile.
 * - The count is read from memory each time: its line is dropped first. */
int32_t ndsAudioStorageLandingWait(NdsAudioStorageRequest *request,
                                   uint32_t need, uint32_t sent)
{
    const uint32_t bytes = request->bytes;
    const uint32_t start = (uint32_t)tickGetCount();
    int32_t landed;

    if (need > bytes) need = bytes;
    for (;;)
    {
        const uint32_t age = (uint32_t)tickGetCount() - sent;
        uint32_t done;
        uint32_t count;
        int over;

        DC_InvalidateRange(request, sizeof(*request));
        done = ((volatile NdsAudioStorageRequest *)request)->reserved[1];
        count = ((volatile NdsAudioStorageRequest *)request)->reserved[0];
        over = (done & NDS_AUDIO_STORAGE_ASYNC_DONE) != 0u;
        if (over && (done != (NDS_AUDIO_STORAGE_ASYNC_DONE |
                              ndsAudioStorageReply(request->sequence,
                                                   NDS_AUDIO_STORAGE_OK))))
        {
            gNdsAudioStorageFailures++;
            /* On a card that has refused something lately this was the one try
             * (ndsCardTries); else the caller reads them once more. */
            ndsCardRefused(request->offset, bytes, (gNdsCardPlaces != 0u) ?
                (((uint32_t)tickGetCount() - start) | 1u) : 0u);
            landed = -1;
            break;
        }
#if defined(NDS_LAB_FOURCPU_WORDS) && NDS_LAB_FOURCPU_WORDS
        if ((gNdsLabLandingTicks >> 6) > age)
        {
            const uint32_t even = (bytes * age) / (gNdsLabLandingTicks >> 6);

            count = (count < even) ? count : even;
            over = 0;
        }
#endif
        /* Not all of them before the reply: until then the line is not ours. */
        if (count > bytes - 32u) count = bytes - 32u;
        landed = (int32_t)(over ? bytes : (count & ~31u));
        if ((uint32_t)landed >= need)
        {
            break;
        }
        if ((age >= NDS_STORAGE_RESEND_TICKS) && ndsAudioStorageIdles())
        {
            gNdsAudioStorageResends++;
            landed = -1;
            break;
        }
    }
    gNdsAudioStorageWaitTicks64 += (uint32_t)tickGetCount() - start;
    if (landed == (int32_t)bytes)
    {
        gNdsAudioStorageReads++;
        gNdsAudioStorageBytes += bytes;
        ndsCardGave(request->offset, bytes);
    }
    return landed;
}

/* -> 0 in flight, 1 landed (destination lines invalidated), -1 failed. */
int ndsAudioStorageReadAsyncPoll(NdsAudioStorageRequest *request)
{
    uint32_t done;

    DC_InvalidateRange(request, sizeof(*request));
    done = ((volatile NdsAudioStorageRequest *)request)->reserved[1];
    if ((done & NDS_AUDIO_STORAGE_ASYNC_DONE) == 0u)
    {
        return 0;
    }
    if (done != (NDS_AUDIO_STORAGE_ASYNC_DONE |
                 ndsAudioStorageReply(request->sequence,
                                      NDS_AUDIO_STORAGE_OK)))
    {
        gNdsAudioStorageFailures++;
        ndsCardRefused(request->offset, request->bytes, 0u);
        return -1;
    }
    DC_InvalidateRange((void *)(uintptr_t)request->destination,
                       request->bytes);
    gNdsAudioStorageReads++;
    gNdsAudioStorageBytes += request->bytes;
    ndsCardGave(request->offset, request->bytes);
    return 1;
}

/* The same, waited for. A request the ARM7 never got would be waited for without
 * end (2026-10-07, a DS did lose one): when it is old and the ARM7 has nothing to
 * read, it is lost. -> 1 landed, -1 failed or lost; nothing lands after either. */
int ndsAudioStorageReadAsyncWait(NdsAudioStorageRequest *request)
{
    const uint32_t start = (uint32_t)tickGetCount();
    int result;

    while ((result = ndsAudioStorageReadAsyncPoll(request)) == 0)
    {
        if ((((uint32_t)tickGetCount() - start) >= NDS_STORAGE_RESEND_TICKS) &&
            ndsAudioStorageIdles())
        {
            /* (It may have come between the two looks.) */
            result = ndsAudioStorageReadAsyncPoll(request);
            if (result == 0)
            {
                gNdsAudioStorageResends++;
                result = -1;
            }
            break;
        }
    }
    return result;
}

static void ndsAudioStorageCloseCard(void *unused)
{
    (void)unused;
    mutexLock(&sStorageMutex);
    (void)ndsAudioStorageCall(NDS_AUDIO_STORAGE_CLOSE_CARD, 0u, NULL, 0u);
    sCardRomReady = 0;
    sStorageKeptBytes = 0u;
    sStorageNamesOffset = 0u;
    free(sRomExtentAllocation);
    sRomExtentAllocation = NULL;
    mutexUnlock(&sStorageMutex);
}

static const NitroRomIface sCardInterface = {
    .read = ndsAudioStorageReadCard,
    .close = ndsAudioStorageCloseCard
};

/* Whether the slot holds this game's ROM: its file table, where the header in memory says
 * it is, must be one. A flash card answers the ROM's commands too, with bytes of its own. */
static int ndsAudioStorageSlotHasUs(void)
{
    const uint32_t *entry = (const uint32_t *)sStorageKept;
    uint32_t left = g_envAppNdsHeader->fat_size / (2u * sizeof(uint32_t));

    if (left > NDS_STORAGE_SECTOR / (2u * sizeof(uint32_t)))
        left = NDS_STORAGE_SECTOR / (2u * sizeof(uint32_t));
    if ((left == 0u) || !ndsAudioStorageReadSync(g_envAppNdsHeader->fat_rom_offset,
                                                 sStorageKept, NDS_STORAGE_SECTOR, 2u))
        return 0;
    for (; left != 0u; left--, entry += 2)
    {
        /* Where a file begins and ends. */
        if ((entry[0] < 0x8000u) || (entry[1] < entry[0]) || (entry[1] > sRomBytes))
            return 0;
    }
    return 1;
}

NitroRom *__wrap_nitroromGetSelf(void)
{
    NitroRom *rom = NULL;
    const char *argv0 = g_envNdsArgvHeader->argv[0];

    mutexLock(&sRomInitMutex);
    if (sCardRomReady)
        rom = &sCardRom;
    else
    {
        NitroRomParams params = {
            .fat_offset = g_envAppNdsHeader->fat_rom_offset,
            .fat_sz = g_envAppNdsHeader->fat_size,
            .fnt_offset = g_envAppNdsHeader->fnt_rom_offset,
            .fnt_sz = g_envAppNdsHeader->fnt_size, .img_offset = 0u
        };
        if (argv0)
        {
            uint32_t error = (uint32_t)ndsAudioStorageBuildMap(argv0);
            if (error) ndsAudioStorageInitHalt(error);
        }
        else if (g_envBootParam->boot_src != EnvBootSrc_Card)
            ndsAudioStorageInitHalt(NDS_STORAGE_HALT_NO_NAME);
        else
        {
            sRomBytes = ndsAudioStorageCardCapacity(g_envAppNdsHeader->device_capacity);
            if (!sRomBytes) ndsAudioStorageInitHalt(NDS_STORAGE_HALT_NO_NAME);
        }
        pxiWaitRemote((PxiChannel)NDS_AUDIO_STORAGE_CHANNEL);
        pxiWaitRemote((PxiChannel)NDS_AUDIO_STORAGE_GAME_CHANNEL);
        mutexLock(&sStorageMutex);
        sStorageKeptBytes = 0u;
        int opened = argv0 ?
            ndsAudioStorageCall(NDS_AUDIO_STORAGE_OPEN_MAP, 0u, &sRomMap, sizeof(sRomMap)) :
            ndsAudioStorageCall(NDS_AUDIO_STORAGE_OPEN_CARD, 0u, NULL, 0u) &&
                ndsAudioStorageSlotHasUs();
        mutexUnlock(&sStorageMutex);
        if (!opened) ndsAudioStorageInitHalt(argv0 ? 9u : NDS_STORAGE_HALT_NO_NAME);
        if (opened && nitroromOpen(&sCardRom, &params, &sCardInterface, NULL))
        {
            sCardRomReady = 1;
            gNdsAudioStorageCardRoute = argv0 ? 2u : 1u;
            gNdsCardOptional++;
            ndsAudioStorageOpenNames(&sCardRom);
            gNdsCardOptional--;
            rom = &sCardRom;
        }
        else if (opened)
        {
            ndsAudioStorageCloseCard(NULL);
            ndsAudioStorageInitHalt(10u);
        }
    }
    mutexUnlock(&sRomInitMutex);
    return rom;
}
