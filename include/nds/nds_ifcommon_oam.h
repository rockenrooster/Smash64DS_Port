/* The source's IFCommon interface on OAM (src/nds/nds_ifcommon_oam.c and
 * its slices): the game-status, ending and pause sprites. */

#ifndef SSB64_NDS_IFCOMMON_OAM_H
#define SSB64_NDS_IFCOMMON_OAM_H

#include <stddef.h>

#include <PR/ultratypes.h>
#include <sys/vector.h>


struct GObj;
struct sprite;

void ndsIFCommonNativeOamInit(void);
/* The countdown's file (src/port/reloc_backend_force_load.c reads it): before
 * it, each of its three packed OBJ banks (GO, TIME UP, GAME SET), and the image
 * that stays; `map` turns an offset of the extracted file into one of it. */
void ndsIFCommonNativeOamBeginGameStatus(void);
s32 ndsIFCommonNativeOamTakeStream(u32 index, const u16 *stream, u32 words);
s32 ndsIFCommonNativeOamEndGameStatus(
    const void *image, size_t bytes,
    s32 (*map)(u32 source_offset, u32 bytes, u32 *out_offset));
/* Prepare the source-selected ending in its own bank; GO can still be live. */
s32 ndsIFCommonNativeOamPrepareAnnouncement(u32 game_set);
/* GO's and the end letters' tiles for the frame queue, NULL while GO may still
 * show; the end letters' are taken back by ndsPlatformQueueShrink. */
u32 *ndsIFCommonNativeOamLendBanks(u32 *bytes);
/* Bake one IA8 player-tag glyph (1P/2P/3P/4P/CP) into a 4bpp 32x32 OBJ cell.
 * Called at interface-make time and as a backstop on first draw; TRUE means
 * the glyph is resident. FALSE leaves an explicit native-render failure. */
s32 ndsIFCommonNativeOamBakePlayerTag(const struct sprite *sprite);
/* Bake IFCommonItem's 9x7 I4 pickup arrow into its fixed native OBJ cell. */
s32 ndsIFCommonNativeOamBakeItemArrow(const struct sprite *sprite);
s32 ndsIFCommonNativeOamPrepareClouds(void);
void ndsIFCommonNativeOamDiscardTextures(void);
/* TRUE while this file's assets occupy main OBJ VRAM and OAM. P2-1c's UI kit
 * asks before claiming the same bank in a menu scene: the packing here bumps
 * from offset zero with no cap, so an overlap would be silent. */
s32 ndsIFCommonNativeOamIsPrepared(void);
/* Re-entry form: the cloud/traffic atlases only, keeping the prepare latch so
 * ndsIFCommonNativeOamPrepareClouds rebuilds them immediately. See the comment
 * at its definition for why a second battle entry needs the allocation order
 * restored rather than just the bytes freed. */
void ndsIFCommonNativeOamReleaseCloudTextures(void);
void ndsIFCommonNativeOamBeginFrame(void);
s32 ndsIFCommonNativeOamDrawGObj(struct GObj *gobj);
void ndsIFCommonNativeOamCommit(void);
u32 ndsIFCommonNativeOamSeal(u32 *sprites);     /* 256 words */
/* P7 C4: Training's menu box and cursor underline (source frame, inclusive
 * corners; alpha < 255 blends), and the box blend's end at scene exit. */
void ndsIFCommonTrainingFillRect(s32 ulx, s32 uly, s32 lrx, s32 lry,
                                 u32 rgb, u32 alpha);
void ndsIFCommonTrainingEnd(void);

#define NDS_FX_ENGAGED_SPRITES (1u << 0)
#define NDS_FX_ENGAGED_FLASH (1u << 1)

void ndsFxEffectsEngage(u32 mask);

extern volatile u32 gNdsIFCommonNativeOamPrepareCount;
extern volatile u32 gNdsIFCommonNativeOamPrepareSuccessCount;
extern volatile u32 gNdsIFCommonNativeOamPrepareFailCount;
extern volatile u32 gNdsIFCommonNativeOamPrepareTicks;
extern volatile u32 gNdsIFCommonNativeOamPrepareBytes;
extern volatile u32 gNdsIFCommonNativeOamPrepareAssets;
extern volatile u32 gNdsIFCommonNativeOamPrepareTiles;
extern volatile u32 gNdsIFCommonNativeOamPrepareProfileFrame;
extern volatile u32 gNdsIFCommonNativeOamPreparePaletteBytes;
extern volatile u32 gNdsIFCommonNativeOamPrepareCloudTextureBytes;
extern volatile u32 gNdsIFCommonNativeOamPrepareCloudTextureCount;
extern volatile u32 gNdsIFCommonNativeOamPrepareCloudFailureStage;
extern volatile u32 gNdsIFCommonNativeOamPrepareCloudNonzeroTexels[16];
extern volatile u32 gNdsIFCommonNativeOamHotConvertCount;
extern volatile u32 gNdsIFCommonNativeOamTextureDiscardCount;
extern volatile u32 gNdsIFCommonNativeOamCloudReleaseCount;
extern volatile u32 gNdsIFCommonNativeOamRuntimeUploadBytes;
extern volatile u32 gNdsIFCommonNativeOamFrameBeginTicks;
extern volatile u32 gNdsIFCommonNativeOamFrameTicks;
extern volatile u32 gNdsIFCommonNativeOamFrameCommitTicks;
extern volatile u32 gNdsIFCommonNativeOamFrameCommitCalls;
extern volatile u32 gNdsIFCommonNativeOamFrameClearedObjects;
extern volatile u32 gNdsIFCommonNativeOamFrameIdle;
extern volatile u32 gNdsIFCommonNativeOamIdleFrameCount;
extern volatile u32 gNdsIFCommonNativeOamFrameRecognizedCalls;
extern volatile u32 gNdsIFCommonNativeOamFrameDrawCalls;
extern volatile u32 gNdsIFCommonNativeOamFrameFallbackCalls;
extern volatile u32 gNdsIFCommonNativeOamFrameSObjCount;
extern volatile u32 gNdsIFCommonNativeOamFrameObjectCount;
extern volatile u32 gNdsIFCommonNativeOamFrameCloudDrawCount;
extern volatile u32 gNdsIFCommonNativeOamFrameSemanticHash;
extern volatile u32 gNdsIFCommonNativeOamLastFallbackReason;
extern volatile u32 gNdsIFCommonNativeOamCommitCount;
extern volatile u32 gNdsFxSpawnTicks;
extern volatile u32 gNdsFxUpdateTicks;
extern volatile u32 gNdsFxDrawTicks;
extern volatile u32 gNdsFxFrameTicks;
extern volatile u32 gNdsFxMaxFrameTicks;
extern volatile u32 gNdsFxEngagementMask;
extern volatile u32 gNdsFxFlashDrawCount;
extern volatile u32 gNdsFxObjVramBytes;
extern volatile u32 gNdsFxObjVramRemaining;

#endif
