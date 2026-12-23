#ifndef NDS_CARD_READ_H
#define NDS_CARD_READ_H

/* A span of a NitroFS file on its way into main RAM while the menu runs on:
 * the ARM7 reads it a part at a time (nds_audio_storage.c), so a refill of the
 * music waits for one part at most. The next part is asked for before the one
 * at hand is through, or the card would stand idle until the menu looks
 * again. */

#include <PR/ultratypes.h>
#include <nds/nds_audio_storage.h>
#include <nds/nds_reloc_assets.h>

#define NDS_CARD_READ_DEPTH 2u  /* parts asked for at once, a power of two */

typedef struct NdsCardRead
{
    NdsAudioStorageRequest requests[NDS_CARD_READ_DEPTH]; /* a line each */
    NdsRelocAssetStream *file;
    u32 offset;         /* the next part's place in the file */
    u8 *to;
    u32 left;           /* bytes from there on, whole lines */
    u32 first;          /* the oldest request in flight ... */
    u32 asked;          /* ... of so many */
    u32 urgent;         /* they go ahead of every other span's */
} NdsCardRead;

/* `to` and the room behind it are whole 32-byte lines: the last one may take
 * bytes past the span. The file stays open until the read is over. An urgent
 * read is a short one: what is read without a NdsCardRead waits for it. */
void ndsCardReadStart(NdsCardRead *read, NdsRelocAssetStream *file, u32 offset,
                      void *to, u32 bytes, u32 urgent);
/* 0 on its way, 1 all there -- in main RAM, for a DMA too -- and -1 when the
 * card failed. */
s32 ndsCardReadPoll(NdsCardRead *read);
/* Gives up what was not yet asked for, and returns once nothing is in flight:
 * the memory is the caller's again. */
void ndsCardReadStop(NdsCardRead *read);

#endif
