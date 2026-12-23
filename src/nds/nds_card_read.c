/* A file span read by the ARM7 while the menu runs on (nds_card_read.h). */
#include <nds/nds_card_read.h>
#include <nds/arm9/cache.h>
#include <filesystem.h>

/* One request. Every other reader waits for the one the ARM7 is at. */
#define NDS_CARD_READ_PART (16u * 1024u)

void ndsCardReadStart(NdsCardRead *read, NdsRelocAssetStream *file, u32 offset,
                      void *to, u32 bytes, u32 urgent)
{
    read->file = file;
    read->offset = offset;
    read->to = to;
    read->left = (bytes + 31u) & ~31u;
    read->first = 0u;
    read->asked = 0u;
    read->urgent = urgent;
}

/* Asks for the next part, or reads it here. FALSE when the card failed. */
static s32 ndsCardReadAsk(NdsCardRead *read)
{
    const u32 part = (read->left < NDS_CARD_READ_PART) ?
        read->left : NDS_CARD_READ_PART;
    NitroRom *rom = (NitroRom *)read->file->rom;

    /* A landing is served between the parts of an ordinary read. */
    if ((rom != NULL) &&
        (((read->urgent != 0u) ? ndsAudioStorageReadLanding :
                                 ndsAudioStorageReadAsync)(
             &read->requests[(read->first + read->asked) &
                             (NDS_CARD_READ_DEPTH - 1u)],
             nitroromGetFileOffset(rom, (u16)read->file->nitro_id) +
                 read->offset,
             read->to, part) != 0))
    {
        read->asked++;
    }
    else
    {
        /* No storage service (a loader without one), or the ROM's last line:
         * the bytes there are, read here. */
        const u32 size = read->file->size;
        const u32 there = (read->offset < size) ? (size - read->offset) : 0u;

        if ((there == 0u) ||
            (ndsRelocAssetStreamRead(read->file, read->offset, read->to,
                                     (there < part) ? there : part) == FALSE))
        {
            return FALSE;
        }
        DC_FlushRange(read->to, part);
    }
    read->offset += part;
    read->to += part;
    read->left -= part;
    return TRUE;
}

s32 ndsCardReadPoll(NdsCardRead *read)
{
    while (read->asked != 0u)
    {
        const s32 landed =
            ndsAudioStorageReadAsyncPoll(&read->requests[read->first]);

        if (landed == 0)
        {
            break;
        }
        read->first = (read->first + 1u) & (NDS_CARD_READ_DEPTH - 1u);
        read->asked--;
        if (landed < 0)
        {
            ndsCardReadStop(read);
            return -1;
        }
    }
    while ((read->asked < NDS_CARD_READ_DEPTH) && (read->left != 0u))
    {
        const u32 asked = read->asked;

        if (ndsCardReadAsk(read) == FALSE)
        {
            ndsCardReadStop(read);
            return -1;
        }
        if (read->asked == asked)
        {
            /* Read here: enough for one call. */
            break;
        }
    }
    return ((read->asked == 0u) && (read->left == 0u)) ? 1 : 0;
}

void ndsCardReadStop(NdsCardRead *read)
{
    while (read->asked != 0u)
    {
        while (ndsAudioStorageReadAsyncPoll(&read->requests[read->first]) == 0)
        {
        }
        read->first = (read->first + 1u) & (NDS_CARD_READ_DEPTH - 1u);
        read->asked--;
    }
    read->left = 0u;
}
