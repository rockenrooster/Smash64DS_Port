#ifndef NDS_CARD_READ_H
#define NDS_CARD_READ_H

/* A span of a NitroFS file on its way into main RAM while the menu runs on:
 * the ARM7 reads it a part at a time (nds_audio_storage.c), so a refill of the
 * music waits for one part at most, and so does the next span. */

#include <PR/ultratypes.h>
#include <nds/nds_audio_storage.h>
#include <nds/nds_reloc_assets.h>

typedef struct NdsCardRead
{
    NdsAudioStorageRequest request; /* an aligned line of its own */
    NdsRelocAssetStream *file;
    u32 offset;         /* the next part's place in the file */
    u8 *to;
    u32 left;           /* bytes from there on, whole lines */
    u32 asked;          /* of them in flight, 0 when none are */
} NdsCardRead;

/* `to` and the room behind it are whole 32-byte lines: the last one may take
 * bytes past the span. The file stays open until the read is over. */
void ndsCardReadStart(NdsCardRead *read, NdsRelocAssetStream *file, u32 offset,
                      void *to, u32 bytes);
/* 0 on its way, 1 all there -- in main RAM, for a DMA too -- and -1 when the
 * card failed. */
s32 ndsCardReadPoll(NdsCardRead *read);
/* Gives up what was not yet asked for, and returns once nothing is in flight:
 * the memory is the caller's again. */
void ndsCardReadStop(NdsCardRead *read);

#endif
