/* The ARM7 program: Calico's services, the DLDI wrapper (nds_audio_dldi.c),
 * the music service (nds_audio_bgm_service.c), and the storage thread that
 * serves the ARM9's card reads through the FAT extent map: synchronous
 * reads, the FGM cache fills and the motion prefetch, up to 22 in flight,
 * each answered in the request line it came on. */

#include <calico.h>
#include <nds/nds_audio_storage.h>
#include <string.h>

_Static_assert(PxiChannel_User0 == NDS_AUDIO_STORAGE_CHANNEL,
               "A8 storage PXI channel changed");

static Thread sStorageThread;
static Mailbox sStorageMailbox;
/* The most the ARM9 has in flight: a synchronous read and its three resends
 * (nds_audio_storage.c), the asynchronous FGM fills (two parts for each of
 * eight cache slots) and the motion prefetch's two reads -- 22. Calico's PXI
 * mailbox handler drops a message that finds the mailbox full, so there is
 * room to spare. */
#define NDS_ARM7_STORAGE_MESSAGES 32u
static uint32_t sStorageMessages[NDS_ARM7_STORAGE_MESSAGES];
static uint8_t sStorageStack[2048] __attribute__((aligned(8)));
static int sCardOpen;
static uint32_t sRomBytes;
static uint32_t sMediaGeneration;
static Mutex sMediaMutex;
static NdsAudioStorageMap sFileMap;
static volatile NdsAudioStorageHealth *sHealth;
/* A sector read for a part of it, or a landing's part on its way. */
static uint8_t sSectorBuffer[NDS_AUDIO_STORAGE_LANDING_PART] __attribute__((aligned(4)));
extern bool ndsAudioDldiInstall(void);
extern volatile uint32_t gNdsArm7DldiSerialized;

volatile uint32_t gNdsArm7StorageRequests;
volatile uint32_t gNdsArm7StorageReads;
volatile uint32_t gNdsArm7StorageBytes;
volatile uint32_t gNdsArm7StorageFailures;

static bool ndsAudioStorageOpenMap(const NdsAudioStorageMap *map)
{
    if (sCardOpen || map->abi != NDS_AUDIO_STORAGE_ABI || map->device > BlkDevice_TwlNandAes ||
        map->rom_bytes < 512u ||
        map->rom_bytes > ndsAudioStorageCardCapacity(g_envAppNdsHeader->device_capacity) ||
        (map->reserved[0] && ((map->reserved[0] & 31u) ||
            !ndsAudioStorageMainRange(map->reserved[0], sizeof(NdsAudioStorageHealth)))) ||
        map->reserved[1] || map->reserved[2] ||
        !map->extent_count || map->extent_count > UINT32_MAX / sizeof(NdsAudioExtent) ||
        (map->extents & 31u) ||
        !ndsAudioStorageMainRange(map->extents, map->extent_count * sizeof(NdsAudioExtent)) ||
        (map->device == BlkDevice_Dldi && !gNdsArm7DldiSerialized)) return false;
    if (!ndsAudioExtentsValid((const NdsAudioExtent *)(uintptr_t)map->extents,
            map->extent_count, map->rom_bytes, blkDevGetSectorCount((BlkDevice)map->device)))
        return false;
    sFileMap = *map;
    sRomBytes = map->rom_bytes;
    sHealth = (volatile NdsAudioStorageHealth *)(uintptr_t)map->reserved[0];
    return true;
}

/* Through a file map every part of a read is a command to the SD card's driver.
 * On some cards starting one costs less than a sector, on others more than the
 * clip that is waited for. So the driver's calls are timed, from boot on
 * (running means, x8, in tickGetCount units): a sector in the long ones, and
 * what a call for one or two takes beyond its sectors. Until starting one has
 * been seen to cost no more than a sector, and again if it turns out dearer,
 * every read is made as it was before there were landings: whole, and straight
 * to where it goes. */
static uint32_t sSectorTicks8;
static uint32_t sStartTicks8;   /* and 1, so that 0 is not known */

static void ndsAudioStorageNoteCall(uint32_t sectors, uint32_t ticks)
{
    uint32_t *mean = &sSectorTicks8;

    if (sectors >= 8u) ticks /= sectors;
    else
    {
        const uint32_t bytes = (sectors * sSectorTicks8) / 8u;

        if ((sectors > 2u) || (sSectorTicks8 == 0u)) return;
        mean = &sStartTicks8;
        ticks = (ticks > bytes ? ticks - bytes : 0u) + 1u;
    }
    *mean = (*mean == 0u) ? ticks * 8u : *mean - *mean / 8u + ticks;
}

static int ndsAudioStorageStartsQuickly(void)
{
    return sStartTicks8 && sStartTicks8 <= sSectorTicks8 + 8u;
}

/* The parts a landing comes in. On the card bus a sector is a command anyway. */
static uint32_t ndsAudioStorageLandingPart(void)
{
    return (!sFileMap.extent_count || ndsAudioStorageStartsQuickly()) ?
        NDS_AUDIO_STORAGE_LANDING_PART : 8192u;
}

static bool ndsAudioStorageReadMap(uint32_t offset, uint8_t *out, uint32_t bytes)
{
    const NdsAudioExtent *map = (const NdsAudioExtent *)(uintptr_t)sFileMap.extents;
    while (bytes)
    {
        uint32_t lba, available, part;
        uint32_t skip = offset & 511u;
        uint32_t sectors = !skip && !((uintptr_t)out & 3u) ? bytes / 512u : 0u;
        if (!ndsAudioExtentResolve(map, sFileMap.extent_count, offset / 512u,
                                    sectors ? sectors : 1u, &lba, &available)) return false;
        if (sectors)
        {
            uint32_t start = (uint32_t)tickGetCount();

            if (!blkDevReadSectors((BlkDevice)sFileMap.device, out, lba, available)) return false;
            ndsAudioStorageNoteCall(available, (uint32_t)tickGetCount() - start);
            part = available * 512u;
        }
        else
        {
            if (!blkDevReadSectors((BlkDevice)sFileMap.device, sSectorBuffer, lba, 1)) return false;
            part = bytes < 512u - skip ? bytes : 512u - skip;
            memcpy(out, sSectorBuffer + skip, part);
        }
        offset += part; out += part; bytes -= part;
    }
    return true;
}

uint32_t ndsAudioStorageRomSize(void) { return sRomBytes; }

/* ndsAudioStorageReadRom in parts of at most `most` bytes; `landed`, if not
 * NULL, counts those that are in main memory.
 *
 * They are when it says so. The ARM7 has no cache and no write buffer: a store
 * is done when the next instruction runs, and main memory is one chip that
 * takes them in that order. The part is copied there by this CPU
 * (armCopyMem32), or, of a read made whole, by a call that returns when its
 * transfer is over (blkDevReadSectors); either way it is there before the count
 * is stored, and the barrier keeps the compiler from storing it sooner. What the
 * ARM9 must do to see them is told at ndsAudioStorageLandingWait
 * (nds_audio_storage.c).
 *
 * A landing's small part comes by way of this CPU's own memory because the ARM9
 * is at work meanwhile: a card's driver stores word after word as they come, each a
 * main-memory access of its own, and the ARM9's cache misses took twice as long
 * under it. The copy goes in bursts of eight words. A landing is whole sectors,
 * so its part never meets sSectorBuffer's other use. */
static int ndsAudioStorageReadRomParts(uint32_t offset, void *destination,
                                       uint32_t bytes, uint32_t most,
                                       volatile uint32_t *landed)
{
    uint8_t *out = destination;
    uint32_t generation;
    mutexLock(&sMediaMutex);
    generation = sMediaGeneration;
    int valid = destination && offset <= sRomBytes && bytes <= sRomBytes - offset &&
                (sCardOpen || sFileMap.extent_count);
    mutexUnlock(&sMediaMutex);
    if (!valid) return 0;
    while (bytes)
    {
        /* Bound ownership so a high-priority refill can run between large
         * foreground transfers; the generation fences a close/reopen. */
        uint32_t part = bytes < most ? bytes : most;
        mutexLock(&sMediaMutex);
#if defined(NDS_ARM7_LAB_SLOW_CARD_US) && NDS_ARM7_LAB_SLOW_CARD_US
        /* P8 S2 slow storage (lab: NDS_ARM7_LAB_FLAGS=-DNDS_ARM7_LAB_SLOW_CARD_US=N,
         * and delete the lab build's nds-audio-arm7.o): every part of a card
         * read takes N microseconds longer, the medium held as a slow card
         * holds it, so the BGM refills wait too. */
        threadSleep(NDS_ARM7_LAB_SLOW_CARD_US);
#endif
        uint8_t *to = (landed != NULL && most <= sizeof(sSectorBuffer)) ? sSectorBuffer : out;
        int ok = generation == sMediaGeneration &&
            (sFileMap.extent_count ? ndsAudioStorageReadMap(offset, to, part) :
             sCardOpen && ntrcardRomRead(-1, offset, to, part));
        if (ok && to != out) armCopyMem32(out, to, part);
        mutexUnlock(&sMediaMutex);
        if (!ok) return 0;
        offset += part; out += part; bytes -= part;
        if (landed != NULL)
        {
            __asm__ volatile("" ::: "memory");
            *landed += part;
        }
    }
    return 1;
}

int ndsAudioStorageReadRom(uint32_t offset, void *destination, uint32_t bytes)
{
    return ndsAudioStorageReadRomParts(offset, destination, bytes, 8192u, NULL);
}

static int ndsAudioStorageThread(void *unused)
{
    (void)unused;
    for (;;)
    {
        uint32_t message = mailboxRecv(&sStorageMailbox);
        uint32_t address = message << 5;
        uint32_t status = NDS_AUDIO_STORAGE_BAD_REQUEST;
        uint32_t sequence = 0u;
        volatile NdsAudioStorageHealth *health = sHealth;

        gNdsArm7StorageRequests++;
        if (health != NULL)
        {
            /* The message just taken plus the ones still queued. */
            uint32_t pending = (uint32_t)sStorageMailbox.pending_slots + 1u;

            health->received++;
            health->current = message;
            if (pending > health->pending_max) health->pending_max = pending;
        }
        if ((message <= (UINT32_MAX >> 5)) &&
            ndsAudioStorageMainRange(address, sizeof(NdsAudioStorageRequest)))
        {
            const NdsAudioStorageRequest *request =
                (const NdsAudioStorageRequest *)(uintptr_t)address;
            sequence = request->sequence;
            if (ndsAudioStorageValidate(request, address, sRomBytes))
            {
                switch (request->operation)
                {
                case NDS_AUDIO_STORAGE_OPEN_CARD:
                    mutexLock(&sMediaMutex);
                    if (!sCardOpen) sCardOpen = ntrcardOpen();
                    if (sCardOpen)
                        sRomBytes = ndsAudioStorageCardCapacity(g_envAppNdsHeader->device_capacity);
                    if (!sRomBytes) sCardOpen = 0;
                    status = sCardOpen ? NDS_AUDIO_STORAGE_OK :
                                        NDS_AUDIO_STORAGE_IO_ERROR;
                    sMediaGeneration++;
                    mutexUnlock(&sMediaMutex);
                    break;
                case NDS_AUDIO_STORAGE_CLOSE_CARD:
                    mutexLock(&sMediaMutex);
                    if (sCardOpen) ntrcardClose();
                    sCardOpen = 0;
                    sRomBytes = 0u;
                    memset(&sFileMap, 0, sizeof(sFileMap));
                    sMediaGeneration++;
                    mutexUnlock(&sMediaMutex);
                    status = NDS_AUDIO_STORAGE_OK;
                    break;
                case NDS_AUDIO_STORAGE_READ_CARD:
                case NDS_AUDIO_STORAGE_READ_CARD_ASYNC:
                    if (!sCardOpen && !sFileMap.extent_count)
                        status = NDS_AUDIO_STORAGE_NOT_OPEN;
                    else if (!ndsAudioStorageReadRom(request->offset,
                                   (void *)(uintptr_t)request->destination, request->bytes))
                        status = NDS_AUDIO_STORAGE_IO_ERROR;
                    else
                    {
                        status = NDS_AUDIO_STORAGE_OK;
                        gNdsArm7StorageReads++;
                        gNdsArm7StorageBytes += request->bytes;
                    }
                    break;
                case NDS_AUDIO_STORAGE_READ_CARD_LANDING:
                    if (!sCardOpen && !sFileMap.extent_count)
                        status = NDS_AUDIO_STORAGE_NOT_OPEN;
                    else if (!ndsAudioStorageReadRomParts(request->offset,
                                   (void *)(uintptr_t)request->destination, request->bytes,
                                   ndsAudioStorageLandingPart(),
                                   (volatile uint32_t *)(uintptr_t)&request->reserved[0]))
                        status = NDS_AUDIO_STORAGE_IO_ERROR;
                    else
                    {
                        status = NDS_AUDIO_STORAGE_OK;
                        gNdsArm7StorageReads++;
                        gNdsArm7StorageBytes += request->bytes;
                    }
                    break;
                case NDS_AUDIO_STORAGE_OPEN_MAP:
                    mutexLock(&sMediaMutex);
                    status = ndsAudioStorageOpenMap((const NdsAudioStorageMap *)(uintptr_t)
                                request->destination) ? NDS_AUDIO_STORAGE_OK : NDS_AUDIO_STORAGE_BAD_REQUEST;
                    sMediaGeneration++;
                    mutexUnlock(&sMediaMutex);
                    break;
                }
            }
        }
        if (status != NDS_AUDIO_STORAGE_OK) gNdsArm7StorageFailures++;
        if ((message <= (UINT32_MAX >> 5)) &&
            ndsAudioStorageMainRange(address, sizeof(NdsAudioStorageRequest)) &&
            ((((const volatile NdsAudioStorageRequest *)(uintptr_t)address)->operation ==
              NDS_AUDIO_STORAGE_READ_CARD_ASYNC) ||
             (((const volatile NdsAudioStorageRequest *)(uintptr_t)address)->operation ==
              NDS_AUDIO_STORAGE_READ_CARD_LANDING)))
        {
            /* The ARM9 is not waiting: the reply goes into its request line.
             * A malformed async request still completes (with its status), so
             * the poller never spins on a line nobody will write. */
            ((volatile NdsAudioStorageRequest *)(uintptr_t)address)->reserved[1] =
                NDS_AUDIO_STORAGE_ASYNC_DONE | ndsAudioStorageReply(sequence, status);
            if (health != NULL) { health->completed++; health->current = 0u; }
            continue;
        }
        pxiReply((PxiChannel)NDS_AUDIO_STORAGE_CHANNEL,
                 ndsAudioStorageReply(sequence, status));
        if (health != NULL) { health->completed++; health->current = 0u; }
    }
    return 0;
}

int main(void)
{
    if (!ndsAudioDldiInstall())
    {
        gNdsArm7StorageFailures++;
        for (;;) { __asm__ volatile("" ::: "memory"); }
    }
    /* Keep the SDK services used by the game. P2 has no wireless or Maxmod
     * consumer; its audio uses Calico's sound service and the native packs. */
    envReadNvramSettings();
    keypadStartExtServer();
    lcdSetIrqMask(DISPSTAT_IE_ALL, DISPSTAT_IE_VBLANK);
    irqEnable(IRQ_VBLANK);
    rtcInit();
    rtcSyncTime();
    pmInit();
    blkInit();
    touchInit();
    touchStartServer(80, MAIN_THREAD_PRIO);
    soundStartServer(12);
    micStartServer(4);

    mailboxPrepare(&sStorageMailbox, sStorageMessages, NDS_ARM7_STORAGE_MESSAGES);
    pxiSetMailbox((PxiChannel)NDS_AUDIO_STORAGE_CHANNEL, &sStorageMailbox);
    threadPrepare(&sStorageThread, ndsAudioStorageThread, NULL,
                  sStorageStack + sizeof(sStorageStack), 24);
    threadStart(&sStorageThread);
    extern void ndsArm7BgmStartService(void);
    ndsArm7BgmStartService();
    /* P3: forward net PXI words to the radio module once the ARM9 loads it. */
    extern void ndsNetArm7Init(void);
    ndsNetArm7Init();
    while (pmMainLoop())
    {
        threadWaitForVBlank();
        if (sHealth != NULL) sHealth->vblanks++;
    }
    return 0;
}
