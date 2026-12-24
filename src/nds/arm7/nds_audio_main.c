/* The ARM7 program: Calico's services, the DLDI wrapper (nds_audio_dldi.c),
 * the music service (nds_audio_bgm_service.c), and the storage thread that
 * serves the ARM9's card reads through the FAT extent map: synchronous
 * reads, clips landing, the FGM cache fills and the motion prefetch, up to 26
 * in flight, and what a loading scene will want (nds_load_ahead.c), each
 * answered in the request line it came on. */

#include <calico.h>
#include <nds/nds_audio_storage.h>
#include <string.h>

_Static_assert(PxiChannel_User0 == NDS_AUDIO_STORAGE_CHANNEL,
               "A8 storage PXI channel changed");
_Static_assert(PxiChannel_User3 == NDS_AUDIO_STORAGE_GAME_CHANNEL,
               "game storage PXI channel changed");

static Thread sStorageThread;
static Mailbox sStorageMailbox;
/* The most the ARM9 has in flight: a synchronous read and its three resends
 * (nds_audio_storage.c), four landings, the asynchronous FGM fills (two parts
 * for each of eight cache slots) and the motion prefetch's two reads -- 26 --
 * and a load's sixteen. Calico's PXI mailbox handler drops a message that finds
 * the mailbox full, so there is room to spare. */
#define NDS_ARM7_STORAGE_MESSAGES 48u
static uint32_t sStorageMessages[NDS_ARM7_STORAGE_MESSAGES];
/* The game's own: a synchronous read, its three resends and four landings. */
#define NDS_ARM7_STORAGE_GAME_MESSAGES 8u
static Mailbox sGameMailbox;
static uint32_t sGameMessages[NDS_ARM7_STORAGE_GAME_MESSAGES];
/* The game's reads go first (ndsAudioStorageGameHandler). */
static volatile int sGameFirst;
/* 2 KB, as the card's driver always had, and a game read inside another. */
static uint8_t sStorageStack[2048 + 208] __attribute__((aligned(8)));
static int sCardOpen;
static uint32_t sRomBytes;
static uint32_t sMediaGeneration;
static Mutex sMediaMutex;
static NdsAudioStorageMap sFileMap;
static volatile NdsAudioStorageHealth *sHealth;
/* What a loading scene will want (NDS_AUDIO_STORAGE_READ_CARD_AHEAD), in the
 * order it was asked for, and how much of the first has been read. */
static uint32_t sAhead[NDS_AUDIO_STORAGE_AHEAD_MAX];
static uint32_t sAheadCount;
static uint32_t sAheadDone;
/* A sector read for a part of it, or a small part on its way. */
static uint8_t sSectorBuffer[NDS_AUDIO_STORAGE_PART] __attribute__((aligned(4)));
extern bool ndsAudioDldiInstall(void);
extern bool ndsAudioDldiRomRead(uint32_t offset, void *out, uint32_t bytes);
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
 * every read is made as it was before there were landings: whole, in the order
 * it was asked for, and straight to where it goes. */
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
        /* A call another thread interrupted says nothing of the card: none
         * counts for more than two sectors. */
        if (ticks > sSectorTicks8 / 4u) ticks = sSectorTicks8 / 4u;
    }
    *mean = (*mean == 0u) ? ticks * 8u : *mean - *mean / 8u + ticks;
    if (sHealth != NULL)
    {
        sHealth->sector_ticks8 = sSectorTicks8;
        sHealth->start_ticks8 = sStartTicks8;
    }
}

/* Whether reads are made in small parts: for the ARM9 to use a landing's bytes
 * as they come, for the game's reads to go first, and to keep out of the ARM9's
 * way. */
static int ndsAudioStorageInParts(void)
{
    return sFileMap.extent_count && sStartTicks8 && sStartTicks8 <= sSectorTicks8 + 8u;
}

static uint32_t ndsAudioStoragePart(void)
{
    return ndsAudioStorageInParts() ? NDS_AUDIO_STORAGE_PART : 8192u;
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
        const uint32_t start = (uint32_t)tickGetCount();
#if defined(NDS_ARM7_LAB_SLOW_CARD_US) && NDS_ARM7_LAB_SLOW_CARD_US
        /* P8 S2 slow storage (lab: NDS_ARM7_LAB_FLAGS=-DNDS_ARM7_LAB_SLOW_CARD_US=N,
         * and delete the lab build's nds-audio-arm7.o): every call of the
         * card's driver takes N microseconds longer, the medium held as a slow
         * card holds it, so the BGM refills wait too. */
        threadSleep(NDS_ARM7_LAB_SLOW_CARD_US);
#endif
        if (sectors)
        {
            /* A small part for main memory comes by way of this CPU's own. A
             * card's driver stores word after word as they come, each a
             * main-memory access of its own, and the ARM9's cache misses took
             * twice as long under it; the copy goes in bursts of eight words. */
            uint8_t *to = (available <= sizeof(sSectorBuffer) / 512u &&
                           ndsAudioStorageMainRange((uint32_t)(uintptr_t)out, 512u) &&
                           ndsAudioStorageInParts()) ? sSectorBuffer : out;

            if (!blkDevReadSectors((BlkDevice)sFileMap.device, to, lba, available)) return false;
            ndsAudioStorageNoteCall(available, (uint32_t)tickGetCount() - start);
            part = available * 512u;
            if (to != out) armCopyMem32(out, to, part);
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

/* ntrcardOpen says yes at once when the shared memory has the slot marked as in use:
 * it takes that for its own doing. Calico's start marks it too, for an SD driver that
 * works through the slot (_blkShelterDldi). The library then had never set itself up
 * and refused every read: a ROM in melonDS with a DLDI image that had no room left for
 * it stood still for ever. So one read is tried, and if it is refused the slot is put
 * down and taken up again: this time ntrcardOpen does all of its work. Once a start, so
 * it lies in main memory: this CPU's own is full (nds_arm7_contract.ld). */
#define NDS_CARD_FIRST 0x8000u          /* what lies before can only be read at start */
static bool __attribute__((noinline, section(".main.nds_storage")))
ndsAudioStorageOpenSlot(void)
{
    if (!ntrcardOpen()) return false;
    if (ndsAudioDldiRomRead(NDS_CARD_FIRST, sSectorBuffer, 512u)) return true;
    ntrcardClose();
    return ntrcardOpen() && ndsAudioDldiRomRead(NDS_CARD_FIRST, sSectorBuffer, 512u);
}

static void ndsAudioStorageServeGame(void);

/* ndsAudioStorageReadRom in parts of at most `most` bytes; `landed`, if not
 * NULL, counts those that are in main memory.
 *
 * They are when it says so. The ARM7 has no cache and no write buffer: a store
 * is done when the next instruction runs, and main memory is one chip that
 * takes them in that order. The part is copied there by this CPU
 * (armCopyMem32, ntrcardRomRead without a DMA channel), or, of a read made
 * whole, by a call that returns when its transfer is over (blkDevReadSectors);
 * either way it is there before the count is stored, and the barrier keeps the
 * compiler from storing it sooner. What the ARM9 must do to see them is told at
 * ndsAudioStorageLandingWait (nds_audio_storage.c).
 *
 * `between`, if not NULL, is called between two parts, with no lock held. The
 * storage thread serves the game's reads there (ndsAudioStorageServeGame), a
 * whole read at a time: no transfer is cut short, and none ever runs beside
 * another. */
static int ndsAudioStorageReadRomParts(uint32_t offset, void *destination,
                                       uint32_t bytes, uint32_t most,
                                       volatile uint32_t *landed, void (*between)(void))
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
        /* Each ends on a sector, so that none is read for two and the next one
         * begins with whole sectors: one call of the card's driver, not three. */
        if (part == most) part -= offset & 511u;
        mutexLock(&sMediaMutex);
        int ok = generation == sMediaGeneration &&
            (sFileMap.extent_count ? ndsAudioStorageReadMap(offset, out, part) :
             sCardOpen && ndsAudioDldiRomRead(offset, out, part));
        mutexUnlock(&sMediaMutex);
        if (!ok) return 0;
        offset += part; out += part; bytes -= part;
        if (landed != NULL)
        {
            __asm__ volatile("" ::: "memory");
            *landed += part;
        }
        if (between != NULL && bytes) between();
    }
    return 1;
}

/* 4K cycles: the storage thread comes from its mailbox to the medium's lock in
 * less, and there it is next. */
static void ndsAudioStorageLetOthers(void) { threadSleepTicks(64u); }

/* The music's, by its own thread, into ARM7 memory: a packet every 0.7 s. That
 * thread is above the storage thread, and the card's driver spins: a whole
 * packet kept a clip waiting for 70K ticks, be it read already and only its
 * reply missing. In small parts it stands back between two, and the two threads
 * take turns. */
int ndsAudioStorageReadRom(uint32_t offset, void *destination, uint32_t bytes)
{
    const int parts = ndsAudioStorageInParts();

    return ndsAudioStorageReadRomParts(offset, destination, bytes,
                                       parts ? NDS_AUDIO_STORAGE_PART : 8192u, NULL,
                                       parts ? ndsAudioStorageLetOthers : NULL);
}

/* The reply of an asynchronous request goes into its own line: the ARM9 is not
 * waiting for a word. */
static void ndsAudioStorageAnswer(uint32_t message, uint32_t status)
{
    volatile NdsAudioStorageRequest *request =
        (volatile NdsAudioStorageRequest *)(uintptr_t)(message << 5);

    request->reserved[1] = NDS_AUDIO_STORAGE_ASYNC_DONE |
                           ndsAudioStorageReply(request->sequence, status);
}

/* The first one has its answer, and with `stop` the others theirs: they are not
 * read. */
static void ndsAudioStorageAheadOver(uint32_t status, int stop)
{
    uint32_t i = 0u;

    do
    {
        ndsAudioStorageAnswer(sAhead[i++], status);
        if (sHealth != NULL) sHealth->completed++;
        status = NDS_AUDIO_STORAGE_STOPPED;
    } while (stop && i < sAheadCount);
    sAheadCount -= i;
    sAheadDone = 0u;
    for (uint32_t k = 0u; k < sAheadCount; k++) sAhead[k] = sAhead[k + i];
}

/* One part of the first one. Nothing else was asked for when it began, and the
 * thread looks again when it is over. */
static void ndsAudioStorageServeAhead(void)
{
    const NdsAudioStorageRequest *request =
        (const NdsAudioStorageRequest *)(uintptr_t)(sAhead[0] << 5);
    uint32_t bytes = request->bytes - sAheadDone;

    if (sHealth != NULL) sHealth->current = sAhead[0];
    /* Small ones on a card that starts quickly: they come by way of this CPU's
     * own memory (ndsAudioStorageReadMap), and the ARM9 is at work meanwhile. */
    if (bytes > ndsAudioStoragePart()) bytes = ndsAudioStoragePart();
    if (!ndsAudioStorageReadRomParts(request->offset + sAheadDone,
            (void *)(uintptr_t)(request->destination + sAheadDone), bytes,
            8192u, NULL, NULL))
    {
        gNdsArm7StorageFailures++;
        ndsAudioStorageAheadOver(NDS_AUDIO_STORAGE_IO_ERROR, 1);
    }
    else if ((sAheadDone += bytes) == request->bytes)
    {
        gNdsArm7StorageReads++;
        gNdsArm7StorageBytes += request->bytes;
        ndsAudioStorageAheadOver(NDS_AUDIO_STORAGE_OK, 0);
    }
}

static void ndsAudioStorageServe(uint32_t message, int is_game)
{
    {
        uint32_t address = message << 5;
        uint32_t status = NDS_AUDIO_STORAGE_BAD_REQUEST;
        uint32_t sequence = 0u;
        volatile NdsAudioStorageHealth *health = sHealth;
        /* What a read of the game's came in the middle of. */
        uint32_t held = (health != NULL) ? health->current : 0u;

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
                    if (!sCardOpen) sCardOpen = ndsAudioStorageOpenSlot();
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
                    else if (!ndsAudioStorageReadRomParts(request->offset,
                                   (void *)(uintptr_t)request->destination, request->bytes,
                                   /* The ARM9 stands still for a file: whole. */
                                   is_game ? 8192u : ndsAudioStoragePart(), NULL,
                                   is_game ? NULL : ndsAudioStorageServeGame))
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
                                   ndsAudioStoragePart(),
                                   (volatile uint32_t *)(uintptr_t)&request->reserved[0],
                                   is_game ? NULL : ndsAudioStorageServeGame))
                        status = NDS_AUDIO_STORAGE_IO_ERROR;
                    else
                    {
                        status = NDS_AUDIO_STORAGE_OK;
                        gNdsArm7StorageReads++;
                        gNdsArm7StorageBytes += request->bytes;
                    }
                    break;
                case NDS_AUDIO_STORAGE_READ_CARD_AHEAD:
                    if (sAheadCount == NDS_AUDIO_STORAGE_AHEAD_MAX ||
                        (!sCardOpen && !sFileMap.extent_count)) break;
                    sAhead[sAheadCount++] = message;
                    return;         /* answered when it is read, or left */
                case NDS_AUDIO_STORAGE_STOP_AHEAD:
                    if (sAheadCount) ndsAudioStorageAheadOver(NDS_AUDIO_STORAGE_STOPPED, 1);
                    status = NDS_AUDIO_STORAGE_OK;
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
        /* A malformed async request still completes (with its status), so the
         * poller never spins on a line nobody will write. */
        if ((message <= (UINT32_MAX >> 5)) &&
            ndsAudioStorageMainRange(address, sizeof(NdsAudioStorageRequest)) &&
            (((const volatile NdsAudioStorageRequest *)(uintptr_t)address)->operation -
             NDS_AUDIO_STORAGE_READ_CARD_ASYNC <=
             NDS_AUDIO_STORAGE_STOP_AHEAD - NDS_AUDIO_STORAGE_READ_CARD_ASYNC))
        {
            ndsAudioStorageAnswer(message, status);
        }
        else
        {
            pxiReply((PxiChannel)NDS_AUDIO_STORAGE_CHANNEL,
                     ndsAudioStorageReply(sequence, status));
        }
        if (health != NULL) { health->completed++; health->current = held; }
    }
}

static void ndsAudioStorageServeGame(void)
{
    uint32_t message;

    while (mailboxTryRecv(&sGameMailbox, &message)) ndsAudioStorageServe(message, 1);
}

/* Interrupt: a read of the game's. It goes to its own mailbox, and the thread,
 * which sleeps on the other, is woken by a 0 there; with anything waiting there
 * it is awake, and a word more would only take the room of a sound fill's. While
 * reads are made whole it waits its turn with them, as it always did. */
static void ndsAudioStorageGameHandler(void *unused, uint32_t message)
{
    (void)unused;
    if (!sGameFirst)
    {
        (void)mailboxTrySend(&sStorageMailbox, message);
        return;
    }
    (void)mailboxTrySend(&sGameMailbox, message);
    if (sStorageMailbox.pending_slots == 0u) (void)mailboxTrySend(&sStorageMailbox, 0u);
}

static int ndsAudioStorageThread(void *unused)
{
    (void)unused;
    for (;;)
    {
        uint32_t message;
        /* With nothing asked for: the game's reads are answered in the order
         * they were sent (ndsAudioStorageReadSync), so none may overtake
         * another when this changes. */
        IrqState lock = irqLock();

        if (!sStorageMailbox.pending_slots && !sGameMailbox.pending_slots)
            sGameFirst = ndsAudioStorageInParts();
        irqUnlock(lock);
        /* What is read ahead of a load waits for everybody else. */
        if (!sAheadCount)
        {
            /* At nothing: said here and nowhere else (ndsAudioStorageIdles). */
            if (sHealth != NULL) sHealth->current = 0u;
            message = mailboxRecv(&sStorageMailbox);
        }
        else if (!mailboxTryRecv(&sStorageMailbox, &message))
        {
            ndsAudioStorageServeGame();
            if (sAheadCount) ndsAudioStorageServeAhead();
            continue;
        }
        ndsAudioStorageServeGame();
        if (message != 0u) ndsAudioStorageServe(message, 0);
        /* One that came during the last part. */
        ndsAudioStorageServeGame();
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
    mailboxPrepare(&sGameMailbox, sGameMessages, NDS_ARM7_STORAGE_GAME_MESSAGES);
    pxiSetHandler((PxiChannel)NDS_AUDIO_STORAGE_GAME_CHANNEL, ndsAudioStorageGameHandler, NULL);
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
