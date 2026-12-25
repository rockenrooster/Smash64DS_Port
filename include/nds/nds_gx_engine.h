/* A 3D engine that has stopped (src/nds/nds_gx_engine.c). */
#ifndef NDS_GX_ENGINE_H
#define NDS_GX_ENGINE_H

#include <stdint.h>

/* Who waited for it in vain, a digit in the reports. 1 to 10 are the waits for DMA 0
 * (NDS_GX_DMA0_WAIT, nds_gx_dma.h). */
#define NDS_GX_SITE_LOOK 11u            /* the processor, about to write words itself */
#define NDS_GX_SITE_CHAIN 12u           /* a recorded frame's chain of transfers */
#define NDS_GX_SITE_SWAP 13u            /* the end of such a frame */

#define NDS_GX_QUEUED(status) (((status) >> 16) & 0x1ffu)      /* of 256 */

/* So long nobody waits for an engine that works: four frames. */
#define NDS_GX_ENGINE_PATIENCE ticksFromUsec(67000u)

/* It did not come back: its geometry half has no power, and the stream's words go
 * nowhere. */
extern volatile uint32_t gNdsGxEngineOff;
/* The line on the lower screen stands. */
extern volatile uint32_t gNdsGxEngineLine;

/* Somebody has waited in vain. What may bring the engine back is tried here and now, a
 * tenth of a second at most; gNdsGxEngineOff says whether it did. */
void ndsGxEngineStopped(uint32_t site);
/* A scene begins to load, nothing is under way to the engine: an engine that is off gets
 * another try. */
void ndsGxEngineSceneBegins(void);
void ndsGxEnginePicture(void);

/* A picture has been presented. */
static inline void ndsGxEnginePictureShown(void)
{
    if (gNdsGxEngineLine != 0u)
    {
        ndsGxEnginePicture();
    }
}

#endif
