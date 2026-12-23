#ifndef NDS_STAGE_PREVIEW_H
#define NDS_STAGE_PREVIEW_H

/* The stage select's 3D previews and the two pictures beside them, read ahead
 * of the cursor (src/nds/nds_stage_preview.c). */

#include <PR/ultratypes.h>

/* A cell of the select's grid: its ground, and the UI kit's surfaces that
 * follow the cursor onto it. */
typedef struct NdsStagePreviewCell
{
    s32 gkind;          /* none of the baked ones: no model */
    u32 surfaces[2];
} NdsStagePreviewCell;

/* The screen's entry: returns with the cursor's cell ready to show. */
void ndsStagePreviewInit(const NdsStagePreviewCell *cells, u32 count,
                         u32 columns, u32 cursor);
void ndsStagePreviewMove(u32 cursor);
/* Every menu frame's 3D. */
void ndsStagePreviewFrame(void);
/* Right after its retrace has begun (ndsPlatformEndFrame), the time to change
 * texture memory: what has landed finds its place, and the next read starts. */
void ndsStagePreviewRetrace(void);
/* A surface's bytes, for ndsUiKitBlitSurfaceCopy. NULL: not there yet
 * (`*pending` TRUE), or never will be. */
const u8 *ndsStagePreviewSurface(u32 surface, s32 *pending);
void ndsStagePreviewExit(void);

#endif
