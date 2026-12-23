#ifndef NDS_TEXTURE_PLACE_H
#define NDS_TEXTURE_PLACE_H

/* Textures the selects put into banks A and B themselves, while the picture on
 * the screen reads others there. A bank takes writes only while it is no
 * texture memory, and the next picture is drawn from line 214 on -- by an
 * emulator all at once -- so what changes goes in right after a retrace has
 * begun (ndsStagePreviewRetrace, ndsFighterPreviewRetrace). */

#include <nds/arm9/video.h>
#include <nds/dma.h>
#include <nds/system.h>
#include <PR/ultratypes.h>

#define NDS_TEXTURE_PLACE_FIRST_LINE 192u
#define NDS_TEXTURE_PLACE_END_LINE 213u
/* Of a line: the copy makes some 1,600. */
#define NDS_TEXTURE_PLACE_LINE_BYTES 1024u

/* Copies what the time allows of `bytes`, whole words, to `place` in the two
 * banks, all of it while nothing is drawn. Returns how many went. */
static inline u32 ndsTexturePlace(u32 place, const void *from, u32 bytes,
                                  s32 is_drawn)
{
    const u32 line = REG_VCOUNT;
    u32 room = bytes;

    if (is_drawn != 0)
    {
        room = ((line >= NDS_TEXTURE_PLACE_FIRST_LINE) &&
                (line < NDS_TEXTURE_PLACE_END_LINE)) ?
            ((NDS_TEXTURE_PLACE_END_LINE - line) *
             NDS_TEXTURE_PLACE_LINE_BYTES) : 0u;
    }
    bytes = (bytes < room) ? bytes : room;
    if (bytes != 0u)
    {
        vramSetBankA(VRAM_A_LCD);
        vramSetBankB(VRAM_B_LCD);
        dmaCopyWords(3, from, (u8 *)VRAM_A + place, bytes);
        vramSetBankA(VRAM_A_TEXTURE);
        vramSetBankB(VRAM_B_TEXTURE);
    }
    return bytes;
}

#endif
