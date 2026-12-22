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
static uint8_t sStorageBounce[512] __attribute__((aligned(32)));
/* NitroROM path resolution walks the FNT in tiny slices, each an ARM7 round
 * trip: VS Results' tic 120 made 424 of them (2,624,640 waited ticks) and No
 * Contest's tic 1 566 (artifacts/bugs/2026-09-30_results-pacing, section 5 D).
 * The FNT is immutable, so one whole 512-byte sector is kept and slices are
 * served from it. Dropped on ROM open/close; payloads never use it. */
#define NDS_STORAGE_FNT_PAGE_BYTES 512u
static uint8_t sStorageFntPage[NDS_STORAGE_FNT_PAGE_BYTES]
    __attribute__((aligned(32)));
static uint32_t sStorageFntPageOffset;
static int sStorageFntPageReady;
volatile uint32_t gNdsAudioStorageFntPageHits;
volatile uint32_t gNdsAudioStorageFntPageFills;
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

void __attribute__((noinline, used, noreturn)) ndsAudioStorageInitHalt(uint32_t reason)
{
    gNdsAudioStorageMapFailure = reason;
    DC_FlushAll();
    for (;;) { __asm__ volatile("" ::: "memory"); }
}

static int ndsAudioStorageFatSector(void *unused, uint32_t sector, uint8_t *out)
{
    (void)unused;
    if (!dvmDiscReadSectors(sRomDisc, sStorageBounce, sector, 1u)) return 0;
    memcpy(out, sStorageBounce, 512u);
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
             read(fd, sStorageBounce, sizeof(sStorageBounce)) == sizeof(sStorageBounce);
    close(fd);
    if (!ok || !st.st_ino || (uint32_t)st.st_dev != sRomDisc->io_type) return 3;
    sRomBytes = ndsAudioStorageHeaderSize(sStorageBounce, (uint32_t)st.st_size);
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

/* P3 freeze report (owner hardware, 2026-10-07): a synchronous card read
 * sent with pxiSendAndReceive was never answered -- the game thread waited in
 * pxiEndReceive with both PXI FIFOs empty, so the ARM7 had taken the word
 * and never replied (its storage mailbox dropping it when full, or the
 * service stalled behind higher-priority radio threads). pxiEndReceive has
 * no timeout. A read now goes out as READ_CARD_ASYNC, whose answer the ARM7
 * writes into the request line, and the game thread polls that line; a read
 * not answered within half a second is sent again on the next line, three
 * times at most (gNdsAudioStorageResends), and the last send is waited for.
 * The ARM7 answers the game's reads in order, so no earlier send can land after
 * the one that returns. A dropped request is answered by its resend; a stalled
 * service keeps the report counting, which tells the two apart. */
static int ndsAudioStorageReadSync(uint32_t offset, void *destination,
                                   uint32_t bytes)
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
            .abi = NDS_AUDIO_STORAGE_ABI,
            .operation = NDS_AUDIO_STORAGE_READ_CARD_ASYNC,
            .sequence = sequence, .offset = offset,
            .destination = (uint32_t)(uintptr_t)destination, .bytes = bytes
        };
        DC_FlushRange(line, sizeof(*line));
        pxiSend((PxiChannel)NDS_AUDIO_STORAGE_GAME_CHANNEL,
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
                (((uint32_t)tickGetCount() - sent) >= NDS_STORAGE_RESEND_TICKS))
            {
                break;
            }
        }
        if ((done == (NDS_AUDIO_STORAGE_ASYNC_DONE |
                      ndsAudioStorageReply(sequence, NDS_AUDIO_STORAGE_OK))) ||
            ((done != 0u) && (attempt >= 2u)))
        {
            /* Answered, or refused three times running (a real error). */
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

static int ndsAudioStorageCall(uint32_t operation, uint32_t offset,
                               void *destination, uint32_t bytes)
{
    uint32_t reply;
    uint32_t sequence;

    if (operation == NDS_AUDIO_STORAGE_READ_CARD)
    {
        return ndsAudioStorageReadSync(offset, destination, bytes);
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

static bool ndsAudioStorageReadCard(void *unused, uint32_t offset,
                                   void *destination, uint32_t bytes)
{
    uint8_t *out = destination;
    uint32_t rom_bytes = sRomBytes;
    int ok = 1;
    (void)unused;
    if ((rom_bytes < sizeof(sStorageRequest)) ||
        (offset > rom_bytes) || (bytes > rom_bytes - offset) ||
        ((destination == NULL) && (bytes != 0u))) return false;
    mutexLock(&sStorageMutex);
    while (bytes != 0u)
    {
        uint32_t part;
        uintptr_t address = (uintptr_t)out;
        uint32_t fnt_offset = g_envAppNdsHeader->fnt_rom_offset;
        uint32_t fnt_size = g_envAppNdsHeader->fnt_size;
        uint32_t page_offset = offset & ~(NDS_STORAGE_FNT_PAGE_BYTES - 1u);

        if ((offset >= fnt_offset) && ((offset - fnt_offset) < fnt_size) &&
            (bytes <= fnt_size - (offset - fnt_offset)) &&
            (page_offset <= rom_bytes) &&
            (NDS_STORAGE_FNT_PAGE_BYTES <= rom_bytes - page_offset))
        {
            uint32_t skip = offset - page_offset;

            part = NDS_STORAGE_FNT_PAGE_BYTES - skip;
            if (part > bytes) part = bytes;
            if (!sStorageFntPageReady || (sStorageFntPageOffset != page_offset))
            {
                sStorageFntPageReady = 0;
                ok = ndsAudioStorageCall(NDS_AUDIO_STORAGE_READ_CARD,
                                         page_offset, sStorageFntPage,
                                         NDS_STORAGE_FNT_PAGE_BYTES);
                if (!ok) break;
                sStorageFntPageOffset = page_offset;
                sStorageFntPageReady = 1;
                gNdsAudioStorageFntPageFills++;
            }
            else gNdsAudioStorageFntPageHits++;
            memcpy(out, sStorageFntPage + skip, part);
        }
        else if (((address & 31u) == 0u) && (bytes >= 32u) &&
            (address <= UINT32_MAX) &&
            ndsAudioStorageMainRange((uint32_t)address, bytes))
        {
            part = bytes & ~31u;
            if (part > NDS_AUDIO_STORAGE_MAX_READ)
                part = NDS_AUDIO_STORAGE_MAX_READ;
            ok = ndsAudioStorageCall(NDS_AUDIO_STORAGE_READ_CARD,
                                     offset, out, part);
        }
        else
        {
            uint32_t transfer;
            uint32_t read_offset = offset;
            uint32_t head = 32u - (uint32_t)(address & 31u);
            part = bytes < sizeof(sStorageBounce) ? bytes : sizeof(sStorageBounce);
            /* An unaligned main-RAM destination bounces only up to its next
             * line; the lines after that are its own and read directly. One
             * 512 B round trip per chunk was 79% of match bytes. */
            if (((address & 31u) != 0u) && (bytes >= head + 32u) &&
                (address <= UINT32_MAX) &&
                ndsAudioStorageMainRange((uint32_t)address, bytes))
                part = head;
            transfer = (part + 31u) & ~31u;
            /* The final ROM bytes may not fill a cache line. Read a complete
             * preceding line into the owned bounce, then select its suffix. */
            if (transfer > rom_bytes - read_offset)
                read_offset = rom_bytes - transfer;
            ok = ndsAudioStorageCall(NDS_AUDIO_STORAGE_READ_CARD,
                                     read_offset, sStorageBounce, transfer);
            if (ok)
            {
                memcpy(out, sStorageBounce + offset - read_offset, part);
                gNdsAudioStorageBounceBytes += part;
            }
        }
        if (!ok) break;
        gNdsAudioStorageReads++;
        gNdsAudioStorageBytes += part;
        out += part;
        offset += part;
        bytes -= part;
    }
    mutexUnlock(&sStorageMutex);
    return ok != 0;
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
        (rom_offset > sRomBytes) || (bytes > sRomBytes - rom_offset))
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
 * done. `rom_offset` is ROM-absolute. -> 1 queued, 0 refused (nothing sent). */
int ndsAudioStorageReadAsync(NdsAudioStorageRequest *request,
                             uint32_t rom_offset, void *destination,
                             uint32_t bytes)
{
    return ndsAudioStorageReadQueue(request, NDS_AUDIO_STORAGE_READ_CARD_ASYNC,
                                    rom_offset, destination, bytes);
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
        if (age >= NDS_STORAGE_RESEND_TICKS)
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
        return -1;
    }
    DC_InvalidateRange((void *)(uintptr_t)request->destination,
                       request->bytes);
    gNdsAudioStorageReads++;
    gNdsAudioStorageBytes += request->bytes;
    return 1;
}

static void ndsAudioStorageCloseCard(void *unused)
{
    (void)unused;
    mutexLock(&sStorageMutex);
    (void)ndsAudioStorageCall(NDS_AUDIO_STORAGE_CLOSE_CARD, 0u, NULL, 0u);
    sCardRomReady = 0;
    sStorageFntPageReady = 0;
    free(sRomExtentAllocation);
    sRomExtentAllocation = NULL;
    mutexUnlock(&sStorageMutex);
}

static const NitroRomIface sCardInterface = {
    .read = ndsAudioStorageReadCard,
    .close = ndsAudioStorageCloseCard
};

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
            ndsAudioStorageInitHalt(8u);
        else
        {
            sRomBytes = ndsAudioStorageCardCapacity(g_envAppNdsHeader->device_capacity);
            if (!sRomBytes) ndsAudioStorageInitHalt(8u);
        }
        pxiWaitRemote((PxiChannel)NDS_AUDIO_STORAGE_CHANNEL);
        pxiWaitRemote((PxiChannel)NDS_AUDIO_STORAGE_GAME_CHANNEL);
        mutexLock(&sStorageMutex);
        sStorageFntPageReady = 0;
        int opened = argv0 ?
            ndsAudioStorageCall(NDS_AUDIO_STORAGE_OPEN_MAP, 0u, &sRomMap, sizeof(sRomMap)) :
            ndsAudioStorageCall(NDS_AUDIO_STORAGE_OPEN_CARD, 0u, NULL, 0u);
        mutexUnlock(&sStorageMutex);
        if (!opened) ndsAudioStorageInitHalt(9u);
        if (opened && nitroromOpen(&sCardRom, &params, &sCardInterface, NULL))
        {
            sCardRomReady = 1;
            gNdsAudioStorageCardRoute = argv0 ? 2u : 1u;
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
