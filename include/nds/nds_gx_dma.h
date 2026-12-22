/* Bounded DMA0 geometry-FIFO waits; a stall past four frames is recorded for
 * the freeze report and cleared. */

#ifndef NDS_GX_DMA_H
#define NDS_GX_DMA_H

#include <PR/ultratypes.h>
#include <nds/nds_stage_gx.h>

/* DMA0 geometry-FIFO waits, bounded: a stall that outlasts four frames is
 * recorded for the freeze report and cleared (ndsGxDma0WaitSlow,
 * src/nds/nds_renderer_preamble.c). */
void ndsGxDma0WaitSlow(u32 site);
/* A queued stage segment is a transfer that has not started: it goes first. */
#define NDS_GX_DMA0_WAIT(site) \
    do \
    { \
        if (gNdsStageGxQueuedWords != 0u) \
        { \
            ndsStageGxKick(); \
        } \
        if ((DMA_CR(0) & DMA_BUSY) != 0u) \
        { \
            ndsGxDma0WaitSlow(site); \
        } \
    } while (0)

#endif /* NDS_GX_DMA_H */
