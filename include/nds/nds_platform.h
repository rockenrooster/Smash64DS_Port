/* The DS platform layer's interface (src/nds/nds_platform.c): the input
 * bits, the frame lifecycle, the clock, the console and the developer HUDs. */

#ifndef SSB64_NDS_PLATFORM_H
#define SSB64_NDS_PLATFORM_H

#include <PR/ultratypes.h>

enum NDSInput {
    NDS_INPUT_LEFT  = 1u << 0,
    NDS_INPUT_RIGHT = 1u << 1,
    NDS_INPUT_UP    = 1u << 2,
    NDS_INPUT_DOWN  = 1u << 3,
    NDS_INPUT_A     = 1u << 4,
    NDS_INPUT_START = 1u << 5,
    NDS_INPUT_B     = 1u << 6,
    NDS_INPUT_X     = 1u << 7,
    NDS_INPUT_Y     = 1u << 8,
    NDS_INPUT_L     = 1u << 9,
    NDS_INPUT_R     = 1u << 10,
    NDS_INPUT_SELECT = 1u << 11
};

enum NDSOriginalSpriteOverlayLayer {
    NDS_ORIGINAL_SPRITE_OVERLAY_BACKGROUND = 1u << 0,
    NDS_ORIGINAL_SPRITE_OVERLAY_FOREGROUND = 1u << 1,
    NDS_ORIGINAL_SPRITE_OVERLAY_ALL =
        NDS_ORIGINAL_SPRITE_OVERLAY_BACKGROUND |
        NDS_ORIGINAL_SPRITE_OVERLAY_FOREGROUND
};

/* Hardware-triangle builds use the retained sprite-display buffer only as the
 * immutable 300x220 wallpaper decode plus renderer scratch. Five 300-pixel
 * rows leave 1,500 u16 scratch pixels; the renderer statically proves its map
 * requirement fits this capacity. Software builds keep their legacy 320x240
 * retained display surface and do not use this decode-cache API. */

void ndsPlatformInit(void);
u32 ndsPlatformReadInput(void);
void ndsPlatformBeginFrame(void);
/* P8 V9: the bound, empty texture `name` shows `source`'s texels (same type
 * and size enums) through its own palette and parameters, with no VRAM block
 * of its own; FALSE when it cannot. The link's glTexImage2D and
 * glDeleteTextures wraps hand a holder's block to its aliases; the scene's
 * glResetTextures is followed by the reset. */
s32 ndsPlatformGlTextureAlias(int name, int source, int type,
                              int size_x, int size_y, int params);
void ndsPlatformGlTextureAliasReset(void);

/* While a battle shows pictures, what glTexImage2D and glColorTableEXT are given
 * goes into texture memory at the retrace that swaps its frame in (UNDER A
 * PICTURE, nds_platform_gl_wraps.c). The memory it waits in, whole cache lines;
 * NULL at the battle's end: nothing waits any more. */
void ndsPlatformGlLaterSetBuffer(void *memory, u32 bytes);
/* Whether so much more could wait now. TRUE where nothing has to. */
u32 ndsPlatformGlLaterHasRoom(u32 bytes);
/* Room for an upload that its caller makes there itself and gives to glTexImage2D
 * next. NULL: it does not wait, or there is none now. */
void *ndsPlatformGlLaterRoom(u32 bytes);
/* A copy into a texture bank that is not libnds's (`to`: the bank's place for the CPU).
 * TRUE when it waits like theirs, FALSE when the caller is to copy at once. */
u32 ndsPlatformGlLaterCopy(void *to, const void *from, u32 bytes);
/* The uploads made so far, a frame's when it is finished; and so many of them into
 * their places, at its retrace. */
u32 ndsPlatformGlLaterMade(void);
void ndsPlatformGlLaterCommit(u32 made);
/* Mandatory scene workspace; reserve before optional animation caches. */
s32 ndsPlatformReserveOriginalSpritePreview(void);
u16 *ndsPlatformBeginOriginalSpritePreview(u32 width, u32 height,
                                           s32 n64_x, s32 n64_y,
                                           u32 *out_pitch);
u32 ndsPlatformGetOriginalSpritePreviewEpoch(void);
u16 *ndsPlatformGetOriginalSpriteOverlayLayer(s32 is_foreground,
                                               u32 *out_pitch,
                                               u32 *out_width,
                                               u32 *out_height,
                                               u32 *out_epoch);
u32 ndsPlatformCommitOriginalSpriteFinalLayer(s32 is_foreground,
                                               u32 pixel_write_count);
void ndsPlatformCommitOriginalSpritePreview(void);
void ndsPlatformCommitOriginalSpritePreviewLayer(s32 is_foreground);
void ndsPlatformClearOriginalSpriteOverlayLayer(s32 is_foreground);
/* Hide an overlay layer while a new picture is written into its visible
 * bitmap; the next ndsPlatformEndFrame shows it again with that frame's OBJ
 * and brightness commits. */
void ndsPlatformHideOriginalSpriteOverlayUntilCommit(s32 is_foreground);
void ndsPlatformClearOriginalSpritePreview(void);
void ndsPlatformSetOriginalSpriteOverlayLayerMask(u32 layer_mask);
void ndsPlatformSetOriginalSpriteOverlayEnabled(s32 is_enabled);
/* BG0 is the main engine's 3D display layer in MODE_5_3D. Menu scenes that
 * own no 3D content hide it so a retained previous 3D frame cannot bleed
 * through; CSS/battle/Results show it when they own 3D again. */
void ndsPlatformSet3DLayerEnabled(s32 is_enabled);
/* The scene exit: the old frame stays on screen (the transition hold below)
 * while the next scene loads. */
void ndsPlatformBeginSceneTransition(void);
/* SCENE TRANSITION HOLD (owner r64): the last complete frame stays on screen
 * until the next scene first writes the display, as the N64's framebuffer
 * does; only then the loading cover goes up, until that scene's first
 * complete present. HoldBegin is called after the leaving frame's present;
 * Thaw ends a hold (a no-op without one) and is called by every display
 * write the next scene makes, and before every scene's cover release. */
void ndsPlatformTransitionHoldBegin(void);
void ndsPlatformTransitionThaw(void);
/* Nonzero while the old scene's display is held. Its exit records a
 * teardown instead of performing it (the Thaw applies it). */
u32 ndsPlatformTransitionHolding(void);
/* Nonzero while the next scene has not presented a complete frame: its
 * software runs under the held frame or under the loading cover. */
u32 ndsPlatformSceneLoading(void);
/* Start the BGM a loading scene requested (src/port/reloc_backend_compat_
 * shims.c syAudioPlayBGM): called by every complete frame, beside its cover
 * release. A no-op when nothing waits. */
void ndsAudioReleaseDeferredBGM(void);
/* A texture write about to land: ends the hold when the held frame shows 3D,
 * whose texels it may overwrite. */
void ndsPlatformTransitionThawIf3DShown(void);
/* Ends the transition snapshot early, under the black cover. */
void ndsPlatformTransitionSnapshotAbort(void);
/* The banks (bit 0 A, bit 1 B) with textures libnds knows nothing of that the
 * frame drawn last reads, 0 for none: the hold's picture of that frame is
 * taken into the other one. */
void ndsPlatformSetForeignTextureBanks(u32 banks);
/* TRUE while the transition snapshot occupies bank C, BG2's bitmap: a BG2
 * write ends it under the black cover, so a writer that redraws every frame
 * may wait for the frame that will be presented. */
s32 ndsPlatformTransitionSnapshotHoldsBg2(void);
/* nSCKind1PGame and nSCKind1PBonusStage (include/sc/scene.h, whose headers
 * this one cannot take; battleship_sc1pstageclear.c asserts the values): the
 * battles whose exit takes the held frame over its wallpaper. */
#define NDS_PLATFORM_SCENE_KIND_1P_GAME 52u
#define NDS_PLATFORM_SCENE_KIND_1P_BONUS_STAGE 53u
/* nSCKindVSBattle (battleship_scvsbattle.c asserts it): the scene whose
 * wallpaper draws as texture tiles in a lent bank C (P8 V5). */
#define NDS_PLATFORM_SCENE_KIND_VS_BATTLE 22u
/* P8 V5: bank C as texture slot 2 while a VS battle draws its wallpaper as
 * texture tiles (nds_native_wallpaper.c). Take: at the battle's first
 * submitted frame, FALSE while another bank's held frame shows; Return: the
 * battle exit asks, after the texture side released C and locked it. */
s32 ndsPlatformVramTakeBankC(void);
void ndsPlatformVramReturnBankC(void);
s32 ndsPlatformVramBankCLent(void);
/* The held frame resampled into a 320-wide N64 RGBA5551 framebuffer (the
 * 300x220 area at (10,10), words byte-swapped like the runtime files), for
 * a source photo reader; FALSE without a held frame. */
s32 ndsPlatformTransitionSnapshotToN64Frame(u16 *frame, u32 width,
                                            u32 height);
/* An exit that cleared an OAM shadow during the hold: the Thaw uploads it
 * (engine 0 main, 1 sub). */
void ndsPlatformTransitionHoldPendOamUpdate(u32 engine);
/* The main backdrop colour (BG palette entry 0), hold-aware. */
void ndsPlatformSetBackdropColor(u16 color);
/* Map the source engine's 320x240 viewport edge coordinates to the DS GX
 * viewport. CSS uses the source PlayersVS camera's (10,10)-(310,230) window;
 * restoring the full viewport afterwards prevents that menu camera from
 * leaking into the next 3D owner. */
void ndsPlatformSet3DViewportSource(s32 ulx, s32 uly, s32 lrx, s32 lry);
void ndsPlatformReset3DViewport(void);
/* Applies BG2's queued affine transform immediately rather than at the next
 * present. A caller that draws into the overlay bitmap between a clear and
 * the first present of a scene needs this, or one frame renders under the
 * previous scene's transform. */
void ndsPlatformCommitOriginalSpriteOverlayTransform(void);
/* Absolute BG2 source steps and reference point, all in hardware Q8 units.
 * The queued transform belongs to the current background bitmap epoch. */
u32 ndsPlatformQueueNativeWallpaperAffine(s32 pa, s32 pd, s32 dx, s32 dy);
/* P2-1i -- the title screen's animated fire background.
 *
 * `mnTitleMakeFire` (mntitle.c:934) fills the title's field with two hugely
 * upscaled 32x32 textures that advance a frame a tic. On the DS that is a
 * SCALE, not a blit: BG3 is already an extended-rotscale bitmap
 * (`bgInit(3, BgType_Bmp16, BgSize_B16_256x256, 8, 0)`), so the thirty baked
 * states live as cells of one 255x252 sheet in its own bank and a frame costs
 * the affine reference point -- six register writes, no pixels touched.
 *
 * Enable also moves BG3 BEHIND BG2 (priority 0 -> 3), because the title's own
 * art is a BG2 surface and the fire is what it burns over; disable restores
 * the identity transform and priority 0 the battle's foreground overlay
 * expects. Both are idempotent. */
void ndsPlatformSetTitleFireEnabled(s32 is_enabled, s32 pa, s32 pd);
void ndsPlatformSetTitleFireFrame(s32 atlas_x, s32 atlas_y);
extern volatile u32 gNdsTitleFireEnableCount;
extern volatile u32 gNdsTitleFireDisableCount;
extern volatile u32 gNdsTitleFireFrameCount;
u32 ndsPlatformSceneWallpaperQueueTransform(s32 origin_x, s32 origin_y,
                                             u32 scale_x_q16,
                                             u32 scale_y_q16);
u16 *ndsPlatformBeginOriginalDLPreview(u32 width, u32 height,
                                       u32 *out_pitch);
void ndsPlatformCommitOriginalDLPreview(void);
extern volatile u32 gNdsOriginalSpritePreviewReady;
extern volatile u32 gNdsOriginalSpritePreviewCommitCount;
extern volatile u32 gNdsOriginalSpritePreviewDrawCount;
extern volatile u32 gNdsOriginalSpritePreviewDisplayWidth;
extern volatile u32 gNdsOriginalSpritePreviewDisplayHeight;
extern volatile u32 gNdsOriginalSpriteBg2ClearBytes;
extern volatile u32 gNdsOriginalSpriteBg2CopyBytes;
extern volatile u32 gNdsOriginalSpriteBg2FinalWriteBytes;
extern volatile u32 gNdsOriginalSpriteBg3ClearBytes;
extern volatile u32 gNdsOriginalSpriteBg3CopyBytes;
extern volatile u32 gNdsOriginalSpriteBg3FinalWriteBytes;
extern volatile u32 gNdsOriginalDLPreviewReady;
extern volatile u32 gNdsOriginalDLPreviewWidth;
extern volatile u32 gNdsOriginalDLPreviewHeight;
extern volatile u32 gNdsOriginalDLPreviewCommitCount;
extern volatile u32 gNdsOriginalDLPreviewDrawCount;
extern volatile u32 gNdsBattlePlayableHudFpsX10;
extern volatile u32 gNdsBattlePlayableHudFpsSampleCount;
extern volatile u32 gNdsBattlePlayableHudFpsFrameWindow;
extern volatile u32 gNdsBattlePlayableHudFpsTickWindow;
extern volatile u32 gNdsMenuFpsHudRefreshCount;
/* The debug text on the lower screen: the frame rate, a battle's lowest and average, the
 * card, a wireless match's delay. SELECT on the title screen turns it on and off; a test
 * ROM starts with it (NDS_BATTLE_FPS_HUD_DRAW), the release without. Only what draws
 * reads it. */
extern u32 gNdsDebugText;
void ndsPlatformDebugTextTurn(void);
void ndsPlatformPrintDebugLine(u32 row, const char *format, ...);
extern volatile u32 gNdsBattleTextHudRenderCount;
extern volatile u32 gNdsBattleTextHudChangeCount;
extern volatile u32 gNdsBattleTextHudFingerprint;
extern volatile u32 gNdsBattleTextHudTimeSeconds;
extern volatile u32 gNdsBattleTextHudP0Damage;
extern volatile u32 gNdsBattleTextHudP1Damage;
extern volatile u32 gNdsBattleTextHudP2Damage;
extern volatile u32 gNdsBattleTextHudP3Damage;
extern volatile u32 gNdsBattleTextHudP0Stock;
extern volatile u32 gNdsBattleTextHudP1Stock;
extern volatile u32 gNdsBattleTextHudP2Stock;
extern volatile u32 gNdsBattleTextHudP3Stock;
extern volatile u32 gNdsBattleTextHudActiveMask;
extern volatile u32 gNdsBattleTextHudShowDamageMask;
extern volatile u32 gNdsBattleTextHudClearCount;
extern volatile u32 gNdsHardwareRendererSubmittedFrameCount;
extern volatile u32 gNdsHardwareRendererFlushCount;
extern volatile u32 gNdsHardwareRendererOverlayOnlyFlushCount;
extern volatile u32 gNdsHardwareRendererPolyRamCount;
extern volatile u32 gNdsHardwareRendererVertexRamCount;
extern volatile u32 gNdsHardwareRendererStatus;
extern volatile u32 gNdsHardwareRendererControl;
void ndsPlatformRenderDebugHud(void);
void ndsPlatformClearBattleTextHud(void);
/* iprintf for the sub console, without newlib's stream printf engine. */
void ndsConsolePrintf(const char *format, ...)
    __attribute__((format(printf, 1, 2)));
/* Push one presented-iteration snapshot of gNdsTickHudBuckets into the tick-HUD
 * percentile window. Must be called from the per-frame path: the HUD renderer
 * itself only runs about twice a second, so sampling there would build the
 * distribution out of half-second-spaced single frames. No-op unless the tick
 * HUD is compiled in. */
void ndsPlatformTickHudReset(void);
void ndsPlatformTickHudSample(void);
u32 ndsPlatformVBlankCount(void);
/* cpuGetTiming ticks until VBlank `vblank` starts; 0 once it has. */
u32 ndsPlatformTicksUntilVBlank(u32 vblank);
void ndsPlatformSchedulePresentAtVBlank(u32 vblank);
/* ... until the retrace the frame being drawn is scheduled for (all ones when
 * none is): what is left of its time, for work that can wait or shrink. */
u32 ndsPlatformTicksToScheduledPresent(void);
/* cpuGetTiming when the last EndFrame had the frame's work done, before its
 * flush. */
extern u32 gNdsPlatformFlushTick;
void ndsPlatformEndFrame(void);
/* BOUNDED PIPELINING (owner 2026-10-19; nds_platform.c, the block above
 * ndsPlatformPresentLeadEnable). While enabled, a battle frame's EndFrame
 * returns once its swap retrace is gNdsPresentLeadLines scanlines away (the
 * next frame's game logic starts on this frame's spare time) and the retrace's
 * commits run on the present thread; Retire, before the next draw, waits for
 * that commit and returns the VBlank the frame was swapped in at (0 when no
 * frame led). Disable retires the last one. */
extern volatile u32 gNdsPresentLeadLines;
void ndsPlatformPresentLeadEnable(u32 enable);
u32 ndsPlatformPresentLeadRetire(void);
u32 ndsPlatformPresentLeadPending(void);
/* THE FRAME QUEUE (nds_platform.c): Begin before a battle frame's draw, TRUE when
 * the frame is recorded and its EndFrame only seals it; frames are numbered from
 * 0 as they are sealed. */
u32 ndsPlatformQueueBegin(void);
void ndsPlatformIdleUntil(u32 vblank, u32 ticks);
u32 ndsPlatformQueueCount(void);
void ndsPlatformQueueRelease(void);
/* The same, and the recording keeps to the first `words` of its memory. */
void ndsPlatformQueueShrink(u32 words);
void ndsPlatformQueueAwaitShown(void);
u32 ndsPlatformQueueShownAt(u32 number, u32 *vblank);
u32 ndsPlatformQueueLastSwap(void);
/* Playtest ROMs: what only a console can tell of its retraces, since this was last
 * asked. */
typedef struct NDSPlaytestRetraces
{
    u32 least;      /* the lines the 3D engine had in hand of its 48 while the screen read
                     * them, by its own count (RDLINES_COUNT): the fewest, 46 at the most;
                     * at 0 the screen runs into lines that are not drawn yet */
    u32 dry;        /* the pictures of which it says so (DISP3DCNT, bit 12) */
    u32 behind;     /* the lines from 192 on until a retrace's copies into texture memory
                     * were done, the most: from 22 on the engine draws again, and what
                     * it draws without the bank is black */
    u32 late;       /* the retraces that took longer */
} NDSPlaytestRetraces;
void ndsPlatformPlaytestRetraces(NDSPlaytestRetraces *taken);
/* One retrace of a picture that is held for the eye. */
void ndsPlatformPlaytestHold(void);
/* `turn`: the 3D engine's smoothing of edges off, or on again, for the picture that
 * stands too. Whether it is on. */
u32 ndsPlatformPlaytestEdges(u32 turn);
/* Whether the engine waited for the next retrace with a SWAP_BUFFERS it got on line 198
 * (bit 0), 222 (bit 1) and 100 (bit 2), asked once at the start. */
u32 ndsPlatformPlaytestSwapWaits(void);
/* TRUE: the lower screen's rows outlive the clears of a scene's end and start; FALSE:
 * the next clear takes them. */
void ndsPlatformPlaytestRowsStay(u32 stay);
u32 ndsPlatformQueueTicksToFree(u32 send);
/* The VBlank a led frame swaps in at; `shown` when none is pending. */
u32 ndsPlatformPresentLeadSwap(u32 shown);
/* While set, a led frame's EndFrame returns right after the flush instead of
 * gNdsPresentLeadLines before the retrace (a one-tick frame: its next logic
 * tick has all the time the draw left). */
void ndsPlatformPresentLeadWhole(u32 whole);
u32 ndsPlatformTicks(void);
u32 ndsPlatformHeldKeys(void);

/* PUBLISHING A DEBUGGER-VISIBLE COUNTER GROUP -- the one form, in one place.
 *
 * A "group" here is a set of globals the ROM writes and only GDB reads, whose
 * members a harness cross-checks against each other at a stop. melonDS reads
 * them through `ARMv5::ReadMem` (`src/ARM.cpp:1545`), which special-cases ITCM
 * and DTCM and otherwise falls through to `BusRead32` -- there is no DCache
 * lookup anywhere on that path. A word still sitting dirty in the ARM9 data
 * cache therefore reads STALE over GDB, and a group only PARTLY resident in
 * main RAM is observed TORN: one member current, its neighbour one behind.
 * ARM946E-S does not write-allocate, which is what makes the tearing possible
 * at all -- a store to a non-resident line reaches RAM, while the next store
 * to a line a load has since filled only marks it dirty and aborts the bus
 * write.
 *
 * This has now been diagnosed three times as three separate defects:
 *   * R2-04 E2, the FPS-HUD group, measured frame-by-frame in
 *     `artifacts/verification/2026-08-15_fpshud-publication.txt`;
 *   * `KNOWN_ISSUES.md`'s `phaseLag=-1` under NDS_CAMERA_MATRIX_LEAN=3
 *     (2026-08-09), which held that lever off by default for six days;
 *   * the resident-battlepack arm's `drawLead=-1` (2026-08-15).
 * In every one the counter written FIRST is the one that reads low, and in
 * every one the trigger was a change that moved heap layout -- which is what
 * decides which lines are resident when the debugger halts.
 *
 * So the group is declared ONCE as an X-macro list beside its externs, and the
 * publish is GENERATED from that list. A member cannot be added to a group and
 * silently left unpublished, because there is only one list and it is both the
 * group and the flush.
 *
 * Per member rather than as one span: the flush must not depend on the linker
 * keeping separate objects adjacent or in declaration order. Each call cleans
 * the containing line(s), so the cost is one CP15 clean per line however they
 * are laid out.
 *
 * Publish where the group is CONSISTENT and BEFORE the stop can observe it.
 * GDB breaks on a function's entry, so publishing inside the marker the
 * harness breaks on is too late -- it must precede the call. */
#define NDS_PUBLISH_DEBUGGER_GROUP_MEMBER(sym) \
    DC_FlushRange((const void *)&(sym), sizeof(sym));

#define NDS_PUBLISH_DEBUGGER_GROUP(members) \
    do { members(NDS_PUBLISH_DEBUGGER_GROUP_MEMBER) } while (0)

/* The FPS_HUD marker's group, in marker field order. */
#define NDS_BATTLE_FPS_HUD_GROUP(X) \
    X(gNdsBattlePlayableHudFpsX10) \
    X(gNdsBattlePlayableHudFpsSampleCount) \
    X(gNdsBattlePlayableHudFpsFrameWindow) \
    X(gNdsBattlePlayableHudFpsTickWindow)

/* P2-3f53 natural-path native-effect proof, sampled at frame completion. */
#define NDS_EFDESC_NATIVE_GROUP(X) \
    X(gNdsFalconKickNativeSubmitCount) \
    X(gNdsFalconPunchNativeSubmitCount) \
    X(gNdsEffectRendererRejectedDrawCount)

/* Clean every group the frame-complete stop reads as a self-consistent set out
 * of the D-cache. Called immediately before ndsBattlePlayableFrameCompleteMarker(),
 * which is the function the realtime harness breaks on; the group lists live in
 * nds_startup.h beside the externs.
 *
 * It publishes BPLAY_PACE and GCRUNALL_TASKMAN together because the harness
 * cross-checks ACROSS them (`taskmanPresentLead`), and publishing one side of a
 * subtraction is not a fix -- it just moves which counter is free to read
 * stale. A group joins this seam when a harness compares one of its members to
 * another live counter, not merely when it is printed. */
void ndsPlatformPublishBattleFrameCompleteGroups(void);

#endif
