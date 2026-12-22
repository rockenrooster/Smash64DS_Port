/* A file span read by the ARM7 while the menu runs on (nds_card_read.h). */
#include <nds/nds_card_read.h>
#include <nds/arm9/cache.h>
#include <filesystem.h>

/* One request. Every other reader waits for the one in flight. */
#define NDS_CARD_READ_PART (16u * 1024u)

void ndsCardReadStart(NdsCardRead *read, NdsRelocAssetStream *file, u32 offset,
                      void *to, u32 bytes)
{
    read->file = file;
    read->offset = offset;
    read->to = to;
    read->left = (bytes + 31u) & ~31u;
    read->asked = 0u;
}

s32 ndsCardReadPoll(NdsCardRead *read)
{
    if (read->asked != 0u)
    {
        const s32 landed = ndsAudioStorageReadAsyncPoll(&read->request);

        if (landed <= 0)
        {
            if (landed < 0)
            {
                read->asked = 0u;
                read->left = 0u;
            }
            return landed;
        }
        read->offset += read->asked;
        read->to += read->asked;
        read->left -= read->asked;
        read->asked = 0u;
    }
    if (read->left == 0u)
    {
        return 1;
    }
    {
        const u32 part = (read->left < NDS_CARD_READ_PART) ?
            read->left : NDS_CARD_READ_PART;
        NitroRom *rom = (NitroRom *)read->file->rom;

        if ((rom != NULL) &&
            (ndsAudioStorageReadAsync(
                 &read->request,
                 nitroromGetFileOffset(rom, (u16)read->file->nitro_id) +
                     read->offset,
                 read->to, part) != 0))
        {
            read->asked = part;
            return 0;
        }
        /* No storage service (a loader without one), or the ROM's last line:
         * the bytes there are, read here. */
        {
            const u32 size = read->file->size;
            const u32 there = (read->offset < size) ? (size - read->offset) : 0u;

            if ((there == 0u) ||
                (ndsRelocAssetStreamRead(read->file, read->offset, read->to,
                                         (there < part) ? there : part) ==
                 FALSE))
            {
                read->left = 0u;
                return -1;
            }
            DC_FlushRange(read->to, part);
        }
        read->offset += part;
        read->to += part;
        read->left -= part;
        return (read->left == 0u) ? 1 : 0;
    }
}

void ndsCardReadStop(NdsCardRead *read)
{
    while ((read->asked != 0u) &&
           (ndsAudioStorageReadAsyncPoll(&read->request) == 0))
    {
    }
    read->asked = 0u;
    read->left = 0u;
}
