#ifndef NDS_LIST_RECORD_H
#define NDS_LIST_RECORD_H

/* What a display list's owner sends to the GX, kept as a finished list.
 *
 * The native owners of items, weapons and the baked roots walk their list's N64
 * state -- tiles, combiner, modes, the MObjs' materials -- on every draw,
 * 10-15K ticks for a handful of triangles that come out the same each time:
 * only the matrices are new. They all emit through ndsNativeItemWave1Emit or
 * ndsRendererNativeTexturedQuad. A record opened around an owner's ordinary
 * draw therefore holds everything the GX sees but the matrices, and nothing of
 * the owner is written twice.
 *
 * It is kept under a key the adapter makes of all the owner read: the list,
 * the captured state of its display head, the light, the MObjs, and what the
 * lists before it in the tree left set (ndsFxListKey,
 * src/port/renderer_adapter_stage_lanes.c). A list is recorded when a key comes
 * back, so a state that is new every frame (a scrolling image, a flash) leaves
 * no records behind. A colour that only fades (the lights of Board the
 * Platforms) is such a state no more: its alpha stays out of the key and is
 * given at the draw. */

#include <nds/ndstypes.h>

struct NDSEntryPartDraw;

typedef struct NDSListRecord
{
    u32 key[2];
    u32 state;              /* what its owner leaves set: the adapter's to fill
                             * in (ndsFxListState) */
    u16 first_word;
    u16 word_count;         /* 0: it draws nothing (alpha 0) */
    u8 first_texture;
    u8 texture_count;
    u8 triangle_count;
    u8 alpha_test;          /* what its last piece leaves on */
    u16 guard;              /* 0, or the radius that brings it to the front
                             * (ndsRendererNativeQuadGuardDepth) */
    u8 combines;            /* that its owner sets: the polygon ID counts them */
    u8 pad;
} NDSListRecord;

/* The key's record, or NULL. Its images are resident. */
const NDSListRecord *ndsRendererListRecordFind(const u32 key[2]);
/* Around the owner's draw. TRUE: it is recorded, and must send the list also
 * when it is outside the view. `fades`: the key says nothing of PRIM's alpha.
 * `combines`: that the traversal has set so far. */
u32 ndsRendererListRecordOpen(const u32 key[2], u32 fades, u32 combines);
/* -> the record made, or NULL; `*never`: no record will ever hold this list. */
NDSListRecord *ndsRendererListRecordClose(u32 drew, u32 combines, u32 *never);
/* Between ndsRendererEntryPartsBegin and ndsRendererEntryPartsEnd. `alpha`:
 * PRIM's, 0 to 31. The caller moves draw->combines on. */
void ndsRendererListRecordDraw(const NDSListRecord *record,
                               const struct NDSEntryPartDraw *draw, u32 alpha);

#endif
