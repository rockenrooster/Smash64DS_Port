/* The ARM9-ARM7 card read protocol: request lines, the PXI channel, the
 * largest read and the main-RAM range a read may write. The ARM9 side is
 * src/nds/nds_audio_storage.c, the ARM7 side src/nds/arm7/nds_audio_main.c. */

#ifndef NDS_AUDIO_STORAGE_H
#define NDS_AUDIO_STORAGE_H

#include <stdint.h>
#include <nds/nds_audio_extent.h>

/* A8 storage owner. One cache-line-owned request and one immediate PXI reply.
 * ARM9 never writes a destination cache line while ARM7 owns the transaction.
 * Byte offsets remain relative to the immutable, currently running ROM. */
#define NDS_AUDIO_STORAGE_ABI 0x41535431u
#define NDS_AUDIO_STORAGE_CHANNEL 23u /* Calico PxiChannel_User0 */
/* The reads the game stands waiting for. The ARM7's one storage thread looks
 * here between two parts of whatever it is reading, so a sound fill or a
 * read-ahead holds one of these up for a part at most. */
#define NDS_AUDIO_STORAGE_GAME_CHANNEL 26u /* Calico PxiChannel_User3 */
#define NDS_AUDIO_STORAGE_MAX_READ 32768u
#define NDS_AUDIO_STORAGE_MAIN_START 0x02000000u
/* The final 64 KiB belong to ARM7/SDK shared state, never to a read output. */
#define NDS_AUDIO_STORAGE_MAIN_END 0x023f0000u

enum {
    NDS_AUDIO_STORAGE_OPEN_CARD = 1,
    NDS_AUDIO_STORAGE_READ_CARD = 2,
    NDS_AUDIO_STORAGE_CLOSE_CARD = 3,
    NDS_AUDIO_STORAGE_OPEN_MAP = 4,
    /* READ_CARD without a PXI reply: ARM7 writes the reply word, with
     * NDS_AUDIO_STORAGE_ASYNC_DONE set, into reserved[1] of the request line
     * when the read has landed. The ARM9 polls that line (invalidate, read) and
     * never waits; it must not write the line or the destination meanwhile. */
    NDS_AUDIO_STORAGE_READ_CARD_ASYNC = 5,
    /* READ_CARD_ASYNC whose bytes may be used as they land: after each part
     * the ARM7 adds its size to reserved[0] of the request line. */
    NDS_AUDIO_STORAGE_READ_CARD_LANDING = 6,
    /* READ_CARD_ASYNC for what a loading scene will want (nds_load_ahead.c):
     * read while nothing else is asked for, everything else between two of its
     * parts. When the card refuses one, the ARM7 leaves the others too. */
    NDS_AUDIO_STORAGE_READ_CARD_AHEAD = 7,
    /* Leave them all. Answered, in reserved[1] as an asynchronous read is, when
     * every one that was sent before it has its own answer and nothing of theirs
     * is written any more; so it has to come by their channel. */
    NDS_AUDIO_STORAGE_STOP_AHEAD = 8
};
/* As many of them at a time. */
#define NDS_AUDIO_STORAGE_AHEAD_MAX 16u
/* The parts of a read on an SD card that starts one quickly
 * (nds_audio_main.c). */
#define NDS_AUDIO_STORAGE_PART 1024u
#define NDS_AUDIO_STORAGE_ASYNC_DONE 0x80000000u

enum {
    NDS_AUDIO_STORAGE_OK = 0,
    NDS_AUDIO_STORAGE_BAD_REQUEST = 1,
    NDS_AUDIO_STORAGE_NOT_OPEN = 2,
    NDS_AUDIO_STORAGE_IO_ERROR = 3,
    NDS_AUDIO_STORAGE_STOPPED = 4
};

typedef struct NdsAudioStorageRequest {
    uint32_t abi;
    uint32_t operation;
    uint32_t sequence;
    uint32_t offset;
    uint32_t destination;
    uint32_t bytes;
    uint32_t reserved[2];
} __attribute__((aligned(32))) NdsAudioStorageRequest;

typedef struct NdsAudioStorageMap {
    uint32_t abi;
    uint32_t device;
    uint32_t rom_bytes;
    uint32_t extent_count;
    uint32_t extents;
    uint32_t reserved[3];
} __attribute__((aligned(32))) NdsAudioStorageMap;

/* The ARM7 service's health, one ARM9-owned line the ARM7 writes as it
 * works, read by the P3 freeze report: requests taken from the mailbox and
 * answered, the request line being served (address >> 5, 0 = idle), the
 * most mailbox messages seen waiting, and the ARM7 main loop's VBlanks
 * (the lowest-priority ARM7 thread: it stops when anything starves it).
 * Its address rides in the map's reserved[0] (OPEN_MAP); 0 = none. */
typedef struct NdsAudioStorageHealth {
    uint32_t received;
    uint32_t completed;
    uint32_t current;
    uint32_t pending_max;
    uint32_t vblanks;
    /* What the card's driver was last held to take (ndsAudioStorageNoteCall):
     * reads are in small parts while the second is no more than the first. */
    uint32_t sector_ticks8;
    uint32_t start_ticks8;
    uint32_t reserved;
} __attribute__((aligned(32))) NdsAudioStorageHealth;

_Static_assert(sizeof(NdsAudioStorageHealth) == 32u,
               "storage health must own exactly one cache line");
_Static_assert(sizeof(NdsAudioStorageRequest) == 32u,
               "storage request must own exactly one cache line");
_Static_assert(sizeof(NdsAudioStorageMap) == 32u,
               "storage map header must own exactly one cache line");

static inline int ndsAudioStorageMainRange(uint32_t address, uint32_t bytes)
{
    return (address >= NDS_AUDIO_STORAGE_MAIN_START) &&
           (address < NDS_AUDIO_STORAGE_MAIN_END) &&
           (bytes <= NDS_AUDIO_STORAGE_MAIN_END - address);
}

/* Used by the real ARM7 receiver before touching the requested destination. */
static inline int ndsAudioStorageValidate(
    const NdsAudioStorageRequest *request, uint32_t request_address,
    uint32_t rom_bytes)
{
    if ((request_address & 31u) ||
        !ndsAudioStorageMainRange(request_address, sizeof(*request)) ||
        (request->abi != NDS_AUDIO_STORAGE_ABI) ||
        (request->sequence == 0u) || (request->sequence > 0xffffu) ||
        request->reserved[0] || request->reserved[1])
        return 0;
    if ((request->operation == NDS_AUDIO_STORAGE_READ_CARD) ||
        (request->operation == NDS_AUDIO_STORAGE_READ_CARD_ASYNC) ||
        (request->operation == NDS_AUDIO_STORAGE_READ_CARD_LANDING) ||
        (request->operation == NDS_AUDIO_STORAGE_READ_CARD_AHEAD))
    {
        if ((request->bytes == 0u) ||
            (request->bytes > NDS_AUDIO_STORAGE_MAX_READ) ||
            /* The lines at the ends of a read are the ARM9's to answer for
             * (ndsAudioStorageDirectBytes). */
            (request->destination & 3u) || (request->bytes & 31u) ||
            !ndsAudioStorageMainRange(request->destination, request->bytes) ||
            (request->offset > rom_bytes) ||
            (request->bytes > rom_bytes - request->offset))
            return 0;
        /* An output overlapping the descriptor would change its own command
         * while the receiver is still using it. */
        return (request->destination >= request_address + sizeof(*request)) ||
               (request->destination + request->bytes <= request_address);
    }
    if (request->operation == NDS_AUDIO_STORAGE_OPEN_MAP)
        return request->offset == 0u && request->bytes == sizeof(NdsAudioStorageMap) &&
               !(request->destination & 31u) &&
               ndsAudioStorageMainRange(request->destination, request->bytes) &&
               request->destination != request_address;
    return ((request->operation == NDS_AUDIO_STORAGE_OPEN_CARD) ||
            (request->operation == NDS_AUDIO_STORAGE_CLOSE_CARD) ||
            (request->operation == NDS_AUDIO_STORAGE_STOP_AHEAD)) &&
           (request->offset == 0u) && (request->destination == 0u) &&
           (request->bytes == 0u);
}

static inline uint32_t ndsAudioStorageReply(uint32_t sequence, uint32_t status)
{
    return ((sequence & 0xffffu) << 8) | (status & 0xffu);
}

static inline uint32_t ndsAudioStorageCardCapacity(uint32_t device_capacity)
{
    return device_capacity <= 12u ? 0x20000u << device_capacity : 0u;
}

#ifndef ARM7
int ndsAudioStorageFindFile(const char *path);
int ndsAudioStorageReadAsync(NdsAudioStorageRequest *request,
                             uint32_t rom_offset, void *destination,
                             uint32_t bytes);
int ndsAudioStorageReadAsyncPoll(NdsAudioStorageRequest *request);
int ndsAudioStorageReadAsyncWait(NdsAudioStorageRequest *request);
int ndsAudioStorageReadLanding(NdsAudioStorageRequest *request,
                               uint32_t rom_offset, void *destination,
                               uint32_t bytes);
int32_t ndsAudioStorageLandingWait(NdsAudioStorageRequest *request,
                                   uint32_t need, uint32_t sent);
/* For nds_load_ahead.c. Queued as ndsAudioStorageReadAsync, as
 * NDS_AUDIO_STORAGE_READ_CARD_AHEAD. -> 0 not queued. */
int ndsAudioStorageReadAhead(NdsAudioStorageRequest *request,
                             uint32_t rom_offset, void *destination,
                             uint32_t bytes);
/* -> 0 under way, 1 here, 2 left by the ARM7, -1 refused. */
int ndsAudioStorageAheadPoll(NdsAudioStorageRequest *request);
/* When this returns, none of them is written any more, and all are answered. */
void ndsAudioStorageStopAhead(void);
/* The ARM7 has nothing to read. */
int ndsAudioStorageIdles(void);
extern volatile uint32_t gNdsAudioStorageWaitTicks64;
#endif

#ifdef ARM7
/* The ARM7 audio worker and ARM9 RPC server share this serialized media owner.
 * Unlike RPC outputs, internal audio destinations may live in ARM7 WRAM. */
int ndsAudioStorageReadRom(uint32_t offset, void *destination, uint32_t bytes);
uint32_t ndsAudioStorageRomSize(void);
#endif

#endif
