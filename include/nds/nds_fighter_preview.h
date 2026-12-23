#ifndef NDS_FIGHTER_PREVIEW_H
#define NDS_FIGHTER_PREVIEW_H

/* The character select's fighters (src/nds/nds_fighter_preview.c): all of each
 * one in a span of nitro:/fighters/previews.bin, read ahead while the screen
 * runs, and drawn from a finished list. The fighter himself stays the
 * source's: ftManagerMakeFighter makes him from what a span holds of his
 * files. */

#include <PR/ultratypes.h>
#include <sys/obj.h>

struct FTAttributes;

#define NDS_FIGHTER_PREVIEW_SLOTS 4u
#define NDS_FIGHTER_PREVIEW_COSTUMES 8u
/* The words of a figatree heap: an entry a joint. */
#define NDS_FIGHTER_PREVIEW_FIGATREE_WORDS 40u

typedef struct NDSFighterPreviewRoot NDSFighterPreviewRoot;
typedef struct NDSFighterPreviewSite NDSFighterPreviewSite;
typedef struct NDSFighterPreviewShine NDSFighterPreviewShine;
typedef struct NDSFighterPreviewFace NDSFighterPreviewFace;

/* A fighter's span (SPAN, scripts/fighters/generate_fighter_previews.py). */
typedef struct NDSFighterPreviewSpan
{
    u16 kind;
    u8 corner;          /* NDS_FIGHTER_PREVIEW_CORNER_* */
    u8 costumes;
    u8 costume_ids[NDS_FIGHTER_PREVIEW_COSTUMES];
    u16 pictures;       /* of a costume's row: its TEXIMAGE_PARAMs, ... */
    u16 shades;         /* ... its DIF_AMBs, a byte a picture for the ... */
    u16 palettes;       /* ... palette it takes, and a byte a palette */
    u16 costume_bytes;
    struct FTAttributes *attributes;
    const u32 *scripts[2];      /* the idle's and the pose's, NULL for none */
    const void *clips[2];       /* NULL: compiled into the ROM */
    const u8 *costume_rows;
    const u16 *palette_pool;
    const NDSFighterPreviewSite *textures;
    const NDSFighterPreviewSite *shade_sites;
    const NDSFighterPreviewShine *shines;
    const NDSFighterPreviewFace *faces;
    u32 clip_bytes[2];
    const u16 *pointers;        /* how many, then the words that are one */
    u16 clip_ids[2];
    u8 face_joints[2];          /* 0xff: the texture part swaps nothing */
    u8 face_materials[2];
    u8 face_counts[2];
    u8 face_ids[2][8];
    u16 list_words;
} NDSFighterPreviewSpan;

/* Opens the archive. Texture memory is the fighters' until the close. */
void ndsFighterPreviewOpen(void);
void ndsFighterPreviewClose(void);
/* Memory to keep fighters in, the caller's again after the close. */
void ndsFighterPreviewLend(void *memory, u32 bytes);

/* How far the cursor is from a kind, 0 on it: the nearest is read first, the
 * farthest makes room. 255, as at the open: not on the screen. */
void ndsFighterPreviewSetSteps(s32 kind, u32 steps);
/* The slot waits for a kind (-1: for none), so it comes before all others. */
void ndsFighterPreviewWant(u32 slot, s32 kind);
s32 ndsFighterPreviewIsReady(s32 kind);
s32 ndsFighterPreviewHasFailed(s32 kind);
/* Whether a slot's fighter is still on his way. */
s32 ndsFighterPreviewIsAwaited(void);
/* Whenever there is time: who has landed is ready, and the next read starts.
 * Nothing without an open archive. */
void ndsFighterPreviewService(void);
/* Right after a frame's retrace has begun (ndsPlatformEndFrame), the time to
 * change texture memory: the service, and the palettes of who is new. */
void ndsFighterPreviewRetrace(void);

/* From here on the slot shows a kind that is ready, first in this costume: he
 * stays in memory until it hides him or shows another. NULL: he is not. */
const NDSFighterPreviewSpan *ndsFighterPreviewShow(u32 slot, s32 kind,
                                                   s32 costume);
void ndsFighterPreviewHide(u32 slot);
/* The figatree heap of the slot's fighter. Nothing lands in it but the joint
 * table of a compiled clip. */
void *ndsFighterPreviewFigatree(u32 slot);
/* What a fighter with such a heap plays for a figatree's file id, NULL for any
 * other heap. NULL itself while no select runs: the function lies in the
 * frontend overlay (lbRelocGetForceExternHeapFile). */
extern const void *(*gNdsFighterPreviewClip)(u32 asset_id, const void *heap,
                                             u32 *bytes);

/* Before the last frame is drawn, which stays on the screen while the next
 * scene loads: a picture of it is taken into bank B, so its fighters read their
 * textures from bank A (ndsPlatformSetForeignTextureBanks). */
void ndsFighterPreviewLeave(void);
/* The frame's 3D: the slots' fighters as they stand, NULL for none. */
void ndsFighterPreviewDraw(GObj *const fighters[NDS_FIGHTER_PREVIEW_SLOTS]);

/* For the probes, since the boot: spans that landed. */
extern volatile u32 gNdsFighterPreviewReads;

#endif
