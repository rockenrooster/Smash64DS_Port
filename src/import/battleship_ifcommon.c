#include <ef/effect.h>
#include <ft/fighter.h>
#include <gm/generic.h>
#include <gm/gmsound.h>
#include <nds/nds_battle.h>
#include <nds/nds_battle_hud.h>
#include <nds/nds_ifcommon_oam.h>
#include <nds/nds_renderer.h>
#include <nds/nds_scene_harness.h>
#include <nds/nds_startup.h>
#include <sys/objhelper.h>
#include <sys/objman.h>
#include <nds/nds_scene_manager.h>
#include <nds/nds_p5.h>

#ifndef U16_MAX
#define U16_MAX 0xffffu
#endif

#ifndef DObjGetStruct
#define DObjGetStruct(gobj) ((DObj *)((gobj)->obj))
#endif

#ifndef SObjGetStruct
#define SObjGetStruct(gobj) ((SObj *)((gobj)->obj))
#endif

#ifndef CObjGetStruct
#define CObjGetStruct(gobj) ((CObj *)((gobj)->obj))
#endif

extern Mtx44f gGMCameraMatrix;
extern f32 gGMCameraPauseCameraEyeX;
extern f32 gGMCameraPauseCameraEyeY;
extern void gmCameraRunFuncCamera(GObj *camera_gobj);
extern void gmCameraSetStatusPrev(void);
extern void gmCameraSetStatusDefault(void);
extern void gmCameraSetStatusPlayerZoom(GObj *fighter_gobj, f32 eye_x,
                                        f32 eye_y, f32 dist, f32 pan_scale,
                                        f32 fov);
extern void gmCameraSetStatusMapZoom(Vec3f *origin, Vec3f *target);
extern sb32 gmCameraCheckTargetInBounds(f32 pos_x, f32 pos_y);
extern sb32 gmCameraCheckPausePlayerOutBounds(Vec3f *pos);
extern void func_ovl2_800EB924(CObj *cobj, Mtx44f matrix, Vec3f *pos,
                               f32 *dist_x, f32 *dist_y);
extern void gcDrawDObjDLHead0(GObj *gobj);
extern void gcDrawDObjTreeForGObj(GObj *gobj);
extern void gcAddAnimJointAll(GObj *gobj, AObjEvent32 **anim_joints,
                              f32 anim_frame);
extern void gcPlayAnimAll(GObj *gobj);
extern void gcSetupCustomDObjs(GObj *gobj, DObjDesc *dobjdesc, DObj **dobjs,
                               u8 matrix_kind, u8 mobj_kind, u8 aobj_kind);
extern void grWallpaperResumePerspUpdate(void);
extern void grWallpaperPausePerspUpdate(void);
extern void grWallpaperRunProcessAll(void);
extern void grWallpaperResumeProcessAll(void);
extern void sc1PGameSetCameraZoom(void);
extern s32 func_800264A4_270A4(void);
extern s32 func_80026594_27194(void);
extern void func_800266A0_272A0(void);
extern u32 sySchedulerGetTicCount(void);
extern void sySchedulerSetTicCount(u32 tics);
extern void lbCommonDrawSObjAttr(GObj *gobj);
extern void lbCommonEjectGObjLinkedList(GObj *gobj);
extern void lbCommonPrepSObjAttr(Gfx **dls, SObj *sobj);
extern void lbCommonPrepSObjDraw(Gfx **dls, SObj *sobj);
extern void lbCommonSetExternSpriteParams(Sprite *sprite);
extern void lbCommonClearExternSpriteParams(void);
extern SObj *lbCommonMakeSObjForGObj(GObj *gobj, Sprite *sprite);
extern void efManagerStockSnapMakeEffect(f32 pos_x, f32 pos_y);
extern void efManagerStockStealStartMakeEffect(f32 pos_x, f32 pos_y);
extern void efManagerStockStealEndMakeEffect(f32 pos_x, f32 pos_y);
extern LBParticle *efManagerBattleScoreMakeEffect(Vec3f *pos, s32 score);
extern GObj *gEFParticleStructsGObj;
extern GObj *gEFParticleGeneratorsGObj;
extern void efParticleGObjSetSkipAll(void);
extern void efParticleGObjClearSkipID(u32 id);
extern void gmRumbleInitPlayers(void);
extern void gmRumbleResumeProcessAll(void);
extern void ftParamUnlockPlayerControl(GObj *fighter_gobj);
extern void ftCommonAppearSetStatus(GObj *fighter_gobj);
extern sb32 ftCommonSleepCheckIgnorePauseMenu(GObj *fighter_gobj);
extern void ftPublicDefeatedAddID(u16 sfx_id);
extern void func_ovl65_8018F6DC(void);

static sb32 ndsIFCommonFastIterationIsEnabled(void);
static u32 ndsIFCommonGetTicCount(void);
static void ndsIFCommonSetTicCount(u32 tics);
static SObj *ndsIFCommonMakeSObjForGObj(GObj *gobj, Sprite *sprite);
static GObjProcess *ndsIFCommonAddGObjProcess(
    GObj *gobj, void (*proc)(GObj *), u8 kind, u32 priority);
static void ndsIFCommonAddGObjDisplay(GObj *gobj,
                                      void (*proc_display)(GObj *),
                                      u8 dl_link, u32 priority,
                                      u32 camera_tag);

/* NOT INSTRUMENTED HERE, and the reason is worth keeping: the announcement
 * question ("does the source announce GAME SET / TIME UP and the port fail to
 * draw, or does the source never announce?") CANNOT be answered by wrapping
 * these three functions at this seam. A `#define` rename renames the decomp's
 * DEFINITION and its internal call sites together, and every call that matters
 * here is internal to `ifcommon.c` (`sIFCommonBattlePlace` reaching 0 calls
 * `ifCommonAnnounceEndMessage`, which calls the GameSet constructor). So the
 * wrappers end up with no callers, `--gc-sections` drops them, and their
 * counters vanish from the ELF -- measured 2026-07-31: `nm` had no
 * `gNdsIFCommonAnnounceGameSetCount` at all while the EndMessage counter
 * survived only because `ftcommondead.c` and `sc1pgame.c` call that name from
 * OTHER translation units. This is the same seam limitation the L7/L9 rows
 * record; it is a property of the technique, not a mistake to retry.
 *
 * Read the source's own state instead -- `sIFCommonBattlePlace` and
 * `gSCManagerBattleState->game_status` -- which is what the harnesses now do. */

#define ifCommonEntryAllMakeInterface ndsIFCommonEntryAllMakeInterfaceOriginal
#define ifCommonBattleUpdateInterfaceAll ndsIFCommonBattleUpdateInterfaceAllOriginal
#define ifCommonPlayerTagMakeInterface ndsIFCommonPlayerTagMakeInterfaceOriginal
/* A tag draws natively (nds_ifcommon_oam_sobjs.c). The definition's argument
 * text keeps the source body under a base name, which nothing calls; the bare
 * name the maker registers stays the native one, declared here because the
 * source's own header is renamed with the definition. */
void ifCommonPlayerTagProcDisplay(GObj *interface_gobj);
#define ifCommonPlayerTagProcDisplay(gobj) \
    ndsBaseIFCommonPlayerTagProcDisplay(gobj)
#define ifCommonItemArrowSetAttr ndsIFCommonItemArrowSetAttrOriginal
#define ifCommonSuddenDeathMakeInterface ndsIFCommonSuddenDeathMakeInterfaceOriginal
#if NDS_P5
#define ifCommonBattleSetGameStatusWait ndsIFCommonBattleSetGameStatusWaitOriginal
#endif
#define sySchedulerGetTicCount ndsIFCommonGetTicCount
#define sySchedulerSetTicCount ndsIFCommonSetTicCount
#define lbCommonMakeSObjForGObj ndsIFCommonMakeSObjForGObj
#define gcAddGObjProcess ndsIFCommonAddGObjProcess
#define gcAddGObjDisplay ndsIFCommonAddGObjDisplay
#if NDS_P5
/* P5: ifCommonAnnounceEndMessage announces FAILURE for every kind at or past
 * the bonus boards (ifcommon.c:3317). A Remix stage's kind lies past them and
 * is a VS stage, so it reads the bound as unreachable and announces GAME SET;
 * the bound is unchanged for every source kind. */
#define nGRKindBonusStageStart \
    ((((u32)gSCManagerBattleState->gkind > (u32)nGRKindBonusStageEnd) && \
      (ndsP5BonusClass((u32)gSCManagerBattleState->gkind) == 0u)) ? \
     0x7FFFFFFF : nGRKindBonusStageStart)
#endif
#include "../../decomp/BattleShip-main/decomp/src/if/ifcommon.c"
#if NDS_P5
#undef nGRKindBonusStageStart
#endif
#undef gcAddGObjDisplay
#undef gcAddGObjProcess
#undef lbCommonMakeSObjForGObj
#undef sySchedulerSetTicCount
#undef sySchedulerGetTicCount
#undef ifCommonPlayerTagMakeInterface
#undef ifCommonPlayerTagProcDisplay
#undef ifCommonBattleUpdateInterfaceAll
#undef ifCommonEntryAllMakeInterface
#undef ifCommonItemArrowSetAttr
#undef ifCommonSuddenDeathMakeInterface
#if NDS_P5
#undef ifCommonBattleSetGameStatusWait
#endif

/* The start is over in a battle without the lamps' countdown: GO's letters are
 * gone (the bonus boards, Race to the Finish, Sudden Death), Training has begun
 * or Master Hand has made his entrance.
 * Its scene prepared the lamps' atlases like any other where it has their file
 * (ndsBattlePrepareSceneTextures): their 57,344 bytes go back to the battle,
 * and the particles' later sheets come where there is room for them. */
void ndsIFCommonStartWithoutLampsEnd(void)
{
    ndsIFCommonNativeOamReleaseCloudTextures();
    ndsRendererParticleAnimationStartWithRoom();
}

static void ndsIFCommonCountdownProcUpdate(GObj *interface_gobj);

/* The countdown's own end does the same, once its lamps have slid out. */
static sb32 ndsIFCommonCountdownRuns(void)
{
    const GObj *gobj = gGCCommonLinks[nGCCommonLinkIDInterface];

    while ((gobj != NULL) &&
           ((gobj->gobjproc_head == NULL) ||
            (gobj->gobjproc_head->exec.func != ndsIFCommonCountdownProcUpdate)))
    {
        gobj = gobj->link_next;
    }
    return (gobj != NULL) ? TRUE : FALSE;
}

static void ndsIFCommonAnnounceProcUpdate(GObj *interface_gobj)
{
    if (interface_gobj->user_data.s != 0)
    {
        interface_gobj->user_data.s--;
        return;
    }
    gcEjectGObj(interface_gobj);
    if (ndsIFCommonCountdownRuns() == FALSE)
    {
        ndsIFCommonStartWithoutLampsEnd();
    }
}

/* ifCommonSuddenDeathThread (ifcommon.c:2328-2337): 90 ticks of SUDDEN
 * DEATH!, then GO and the GObj's end. */
static void ndsIFCommonSuddenDeathProcUpdate(GObj *interface_gobj)
{
    if (interface_gobj->user_data.s != 0)
    {
        interface_gobj->user_data.s--;
        return;
    }
    ifCommonAnnounceGoMakeInterface();
    ifCommonPlayerDamageSetShowInterface();
    ifCommonAnnounceGoSetStatus();
    func_800269C0_275C0(nSYAudioVoiceAnnounceGo);
    gcEjectGObj(interface_gobj);
}

/* ifCommonCountdownThread (ifcommon.c:2045-2187), the start lamps, one call a
 * tick: each call does what the thread did between two of its
 * gcSleepCurrentGObjThread(1) calls, the thread's locals kept here (one
 * countdown at a time; its GObj's user data holds the lamp SObj). Ticks
 * 1-60 slide the lamps in; from tick 61 the switch runs on 60.., the lamps
 * light at 2, 3, 4 and 5 seconds (GO at 5) and at 6 the slide out starts,
 * the GObj ending at tick 421 -- the thread's ticks exactly. */
typedef struct NDSIFCommonCountdown
{
    s32 timer;
    s32 phase;          /* 0 slide in, 1 lamps, 2 slide out */
    s32 lamp_status;
    f32 scale;
    SObj *sobj;
    SObj *child_sobj;
} NDSIFCommonCountdown;

static NDSIFCommonCountdown sNdsIFCommonCountdown;

static void ndsIFCommonCountdownSlide(GObj *interface_gobj, f32 step)
{
    SObj *sobj;

    for (sobj = SObjGetStruct(interface_gobj); sobj != NULL; sobj = sobj->next)
    {
        sobj->pos.y += step;
    }
}

static void ndsIFCommonCountdownProcUpdate(GObj *interface_gobj)
{
    NDSIFCommonCountdown *cd = &sNdsIFCommonCountdown;
    SObj *other_sobj;
    SObj *new_sobj;
    f32 rscale;
    s32 main_status = -1;

    if (cd->phase == 0)
    {
        ndsIFCommonCountdownSlide(interface_gobj, 0.8833333F);
        if (++cd->timer == 60)
        {
            cd->phase = 1;
        }
        return;
    }
    if (cd->phase == 2)
    {
        if (cd->timer >= I_SEC_TO_TICS(7))
        {
            gcEjectGObj(interface_gobj);
            /* The lamps have slid off screen and do not draw again this
             * scene: their atlases' 57,344 bytes of texture VRAM go back to
             * the battle (P8 loop V). A later countdown re-prepares them
             * (ndsIFCommonAddGObjProcess). */
            ndsIFCommonNativeOamReleaseCloudTextures();
            /* ...and the particle animation sheets take it, one a frame. */
            ndsRendererParticleAnimationStart();
#if defined(NDS_TICK_HUD) && NDS_TICK_HUD && \
    defined(NDS_DIAG_COUNTERS) && NDS_DIAG_COUNTERS
            {
                /* Census lab ROMs (NDS_VRAM_CENSUS_LIVE): P8 V0's reserve. */
                extern void ndsLabParticleReserveAfterCountdown(void);

                ndsLabParticleReserveAfterCountdown();
            }
#endif
            return;
        }
        ndsIFCommonCountdownSlide(interface_gobj, -0.8833333F);
        cd->timer++;
        return;
    }
    if (cd->sobj == NULL)
    {
        cd->sobj = ifGetSObj(interface_gobj);
        cd->lamp_status = -1;
        cd->child_sobj = cd->sobj->next->next;
    }
    switch (cd->timer)
    {
    case I_SEC_TO_TICS(2):
        main_status = cd->lamp_status = 6;
        func_800269C0_275C0(nSYAudioVoiceAnnounceThree);
        break;

    case I_SEC_TO_TICS(3):
        main_status = cd->lamp_status = 7;
        func_800269C0_275C0(nSYAudioVoiceAnnounceTwo);
        break;

    case I_SEC_TO_TICS(4):
        main_status = cd->lamp_status = 8;
        func_800269C0_275C0(nSYAudioVoiceAnnounceOne);
        break;

    case I_SEC_TO_TICS(5):
        ifCommonAnnounceGoMakeInterface();
        ifCommonAnnounceGoSetStatus();
        ifCommonPlayerDamageSetShowInterface();
        main_status = cd->lamp_status = 9;
        func_800269C0_275C0(nSYAudioVoiceAnnounceGo);
        break;

    case I_SEC_TO_TICS(6):
        /* The thread's goto finish: the slide out's first tick is this one. */
        cd->phase = 2;
        ndsIFCommonCountdownSlide(interface_gobj, -0.8833333F);
        cd->timer++;
        return;
    }
    if (cd->lamp_status != -1)
    {
        if (main_status != -1)
        {
            SObj *child_sobj = cd->child_sobj;

            gcEjectSObj(cd->sobj->next);
            gcEjectSObj(cd->sobj);

            cd->sobj = ifCommonTrafficMakeSObj(interface_gobj, cd->lamp_status);
            cd->sobj->sprite.scalex = cd->sobj->sprite.scaley = cd->scale = 3.0F;
            new_sobj = ifCommonTrafficMakeSObj(interface_gobj, cd->lamp_status + 5);

            if (cd->lamp_status == 9)
            {
                other_sobj = child_sobj->prev;

                child_sobj->sprite.red = dIFCommonTrafficGoBacklightR[1];
                child_sobj->sprite.green = dIFCommonTrafficGoBacklightG[1];
                child_sobj->sprite.blue = dIFCommonTrafficGoBacklightB[1];

                child_sobj->envcolor.r = dIFCommonTrafficGoShadowR[1];
                child_sobj->envcolor.g = dIFCommonTrafficGoShadowG[1];
                child_sobj->envcolor.b = dIFCommonTrafficGoShadowB[1];

                if (other_sobj != NULL)
                {
                    other_sobj->next = child_sobj->next;
                }
                other_sobj = child_sobj->next;

                if (other_sobj != NULL)
                {
                    other_sobj->prev = child_sobj->prev;
                }
                new_sobj->next = child_sobj;

                child_sobj->prev = new_sobj;
                child_sobj->next = NULL;
            }
        }
        if (cd->scale != 1.0F)
        {
            cd->scale -= 0.2F;

            if (cd->scale < 1.0F)
            {
                cd->scale = 1;
            }
            cd->sobj->sprite.scalex = cd->sobj->sprite.scaley = cd->scale;

            rscale = (cd->scale - 1.0F) * 0.5F;

            cd->sobj->pos.x = dIFCommonTrafficSpriteData[cd->lamp_status].pos.x -
                              (rscale * cd->sobj->sprite.width);
            cd->sobj->pos.y = dIFCommonTrafficSpriteData[cd->lamp_status].pos.y -
                              (rscale * cd->sobj->sprite.height);
        }
    }
    cd->timer++;
}

/* The battle's source threads as function processes: a DS GObj thread takes
 * a 4,208-byte coroutine block from the heap, and the countdown's was the
 * allocation four heavy contents on Congo Jungle could not make (2026-10-18;
 * the entry threads went the same way earlier, ndsIFCommonEntryAllProcUpdate).
 * Each keeps its thread's ticks; `user_data.s` counts a sleep. */
static GObjProcess *ndsIFCommonAddGObjProcess(
    GObj *gobj, void (*proc)(GObj *), u8 kind, u32 priority)
{
    if (kind == nGCProcessKindThread)
    {
        if (proc == ifCommonAnnounceThread)
        {
            /* The source thread only sleeps 60 ticks and ejects this GObj. */
            gobj->user_data.s = 60;
            proc = ndsIFCommonAnnounceProcUpdate;
            kind = nGCProcessKindFunc;
        }
        else if (proc == ifCommonSuddenDeathThread)
        {
            gobj->user_data.s = 90;
            proc = ndsIFCommonSuddenDeathProcUpdate;
            kind = nGCProcessKindFunc;
        }
        else if (proc == ifCommonCountdownThread)
        {
            static const NDSIFCommonCountdown start = { 0 };

            /* Idempotent: the battle prepared the lamps' atlases, and only a
             * second countdown in one scene finds them released. */
            (void)ndsIFCommonNativeOamPrepareClouds();
            sNdsIFCommonCountdown = start;
            proc = ndsIFCommonCountdownProcUpdate;
            kind = nGCProcessKindFunc;
        }
    }
    return gcAddGObjProcess(gobj, proc, kind, priority);
}

/* SUDDEN DEATH! when the battle could not keep its letters
 * (battleship_scvsbattle.c ndsSCVSBattleLoadCommonFiles): the source's
 * interface -- its thread's 90 ticks and GO, the voice, the wait -- without
 * the letters' SObjs. */
void ifCommonSuddenDeathMakeInterface(void)
{
    GObj *interface_gobj;

    if (gGMCommonFiles[7] != NULL)
    {
        ndsIFCommonSuddenDeathMakeInterfaceOriginal();
        return;
    }
    interface_gobj = gcMakeGObjSPAfter(nGCCommonKindInterface, NULL,
                                       nGCCommonLinkIDInterface,
                                       GOBJ_PRIORITY_DEFAULT);
    ndsIFCommonAddGObjProcess(interface_gobj, ifCommonSuddenDeathThread,
                              nGCProcessKindThread, 5);
    func_800269C0_275C0(nSYAudioVoiceAnnounceSuddenDeath);

    gSCManagerBattleState->game_status = nSCBattleGameStatusWait;
}

u32 ndsIFCommonSkipDamageDisplay(void);

/* The damage meter's display callback behind ndsIFCommonSkipDamageDisplay.
 * Installed where the source adds it (ifcommon.c:923), so the capture loop
 * pays one call and no test for every other GObj. */
static void ndsIFCommonPlayerDamageProcDisplayGate(GObj *interface_gobj)
{
    if (ndsIFCommonSkipDamageDisplay() != FALSE)
    {
        return;
    }
    ifCommonPlayerDamageProcDisplay(interface_gobj);
}

void ndsIFCommonNativeOamPauseBorder(void);

/* ifCommonBattlePauseProcDisplay's border frame as OBJ runs (the five fill
 * rectangles nothing native could draw), beside the pause decals the same
 * presenter draws (nds_ifcommon_oam.c). */
static void ndsIFCommonBattlePauseProcDisplayNative(GObj *interface_gobj)
{
    (void)interface_gobj;
    ndsIFCommonNativeOamPauseBorder();
    lbCommonClearExternSpriteParams();
}

static void ndsIFCommonAddGObjDisplay(GObj *gobj,
                                      void (*proc_display)(GObj *),
                                      u8 dl_link, u32 priority,
                                      u32 camera_tag)
{
    if (proc_display == ifCommonPlayerDamageProcDisplay)
    {
        proc_display = ndsIFCommonPlayerDamageProcDisplayGate;
    }
    if (proc_display == ifCommonBattlePauseProcDisplay)
    {
        proc_display = ndsIFCommonBattlePauseProcDisplayNative;
    }
    gcAddGObjDisplay(gobj, proc_display, dl_link, priority, camera_tag);
}

static SObj *ndsIFCommonMakeSObjForGObj(GObj *gobj, Sprite *sprite)
{
    /* Intercept the external SObj allocator, not an internal function rename:
     * source internal announcement calls must reach this adaptation too.
     * TIME UP starts with T and GAME SET with G in fresh interface GObjs. */
    if ((gobj != NULL) && (gobj->obj == NULL) &&
        (gobj->id == nGCCommonKindInterface) && (gobj->dl_link_id == 23u) &&
        (gGMCommonFiles[1] != NULL))
    {
        Sprite *time_first = lbRelocGetFileData(
            Sprite*, gGMCommonFiles[1], &llIFCommonGameStatusBlueLetterTSprite);
        Sprite *game_first = lbRelocGetFileData(
            Sprite*, gGMCommonFiles[1], &llIFCommonGameStatusBlueLetterGSprite);
        if (((sprite == time_first) || (sprite == game_first)) &&
            (ndsIFCommonNativeOamPrepareAnnouncement(sprite == game_first) == FALSE))
        {
            ndsRendererRecordNativeFailure(NDS_NATIVE_FAILURE_SPRITE,
                (u32)gSCManagerSceneData.scene_curr,
                ((u32)gobj->id << 16) | (u32)gobj->dl_link_id,
                ((u32)sprite->bmfmt << 16) | (u32)sprite->bmsiz,
                (u32)(uintptr_t)sprite->bitmap, 0u, NDS_NATIVE_FAILURE_BAD_ASSET);
        }
    }
    return lbCommonMakeSObjForGObj(gobj, sprite);
}

static sb32 ndsIFCommonFastIterationIsEnabled(void)
{
    return (gNdsSceneHarnessMode ==
            NDS_DEV_SCENE_HARNESS_BATTLE_PLAYABLE_REALTIME) &&
           (gNdsBattlePlayableFoxCpuEnabled == 0u);
}

static u32 ndsIFCommonGetTicCount(void)
{
    return (ndsIFCommonFastIterationIsEnabled() != FALSE) ?
           sIFCommonTimerStamp : sySchedulerGetTicCount();
}

static void ndsIFCommonSetTicCount(u32 tics)
{
    if (ndsIFCommonFastIterationIsEnabled() == FALSE)
    {
        sySchedulerSetTicCount(tics);
    }
}

enum
{
    nNDSIFCommonEntryPhaseAllWait = 0,
    nNDSIFCommonEntryPhaseFocusInitialWait,
    nNDSIFCommonEntryPhaseFocusPlayerCountWait,
    nNDSIFCommonEntryPhaseFocusFighter,
    nNDSIFCommonEntryPhaseFocusZoomWait,
    nNDSIFCommonEntryPhaseFocusNextWait,
    nNDSIFCommonEntryPhaseFocusDefaultWait
};

typedef struct NDSIFCommonEntryFocusState
{
    u32 phase;
    s32 id;
    s32 sleep_tics;
    GObj *fighter_gobj;
} NDSIFCommonEntryFocusState;

static NDSIFCommonEntryFocusState sNdsIFCommonEntryFocusState;

/* BattleShip freezes GObj growth at the exact live count as soon as the
 * general heap drops below 25 KiB (ifcommon.c:3156-3163). That is a useful
 * N64 OOM brake, but on the DS it can make an already-resident source move
 * fail deterministically: the full-content Yoshi proof reached 48/48 live
 * GObjs with 2,048 bytes free, then SpecialHi's source event called
 * wpYoshiEggThrowMakeWeapon and gcMakeGObjSPAfter returned NULL even though
 * the weapon pool itself had room. Do not remove the brake. Preserve its
 * entry/countdown decision exactly, then once the source reaches GO extend the
 * already-latched limit by a small, fixed number of gameplay actors and leave
 * it fixed. Opening those slots during entry is wrong: countdown/interface
 * actors can consume the reserve before a weapon ever exists while the heap is
 * at its tightest.
 *
 * Eight is deliberately a live-object bound, not an allocation budget. A
 * GObj ejected after the latch returns to objman's free list and does not
 * consume another slot. Four-fighter stress has historically stayed above
 * the 25 KiB latch; this reserve is for the memory-tight two-player/full-
 * content case where ordinary source weapons/effects still have to exist. */
#define NDS_IFCOMMON_GOBJ_LATCH_RESERVE 8
static sb32 sNdsIFCommonGObjLatchReserveApplied;
volatile u32 gNdsIFCommonGObjLatchReserveApplyCount;
volatile u32 gNdsIFCommonGObjLatchBase;
volatile u32 gNdsIFCommonGObjLatchLimit;

static void ndsIFCommonPreserveGObjRuntimeReserve(void)
{
    s16 max_num = gcGetMaxNumGObj();

    if (max_num < 0)
    {
        sNdsIFCommonGObjLatchReserveApplied = FALSE;
        return;
    }
    if ((gSCManagerBattleState == NULL) ||
        (gSCManagerBattleState->game_status != nSCBattleGameStatusGo))
    {
        /* Source owns entry capacity. The eight-slot reserve is exclusively
         * post-entry gameplay headroom for transient weapons/effects. */
        return;
    }
    if (sNdsIFCommonGObjLatchReserveApplied == FALSE)
    {
        s32 limit = (s32)max_num + NDS_IFCOMMON_GOBJ_LATCH_RESERVE;

        gNdsIFCommonGObjLatchBase = (u32)(u16)max_num;
        gcSetMaxNumGObj(limit);
        gNdsIFCommonGObjLatchLimit = (u32)limit;
        gNdsIFCommonGObjLatchReserveApplyCount++;
        sNdsIFCommonGObjLatchReserveApplied = TRUE;
    }
}

/* BattleShip implements entry startup with TWO GObj threads. EntryAll sleeps
 * 90 updates, creates Countdown plus EntryFocus, then ejects itself. EntryFocus
 * sleeps according to dIFCommonEntryFocusSleepTics and walks the live fighter
 * list, calling ftCommonAppearSetStatus one fighter at a time (and doing the
 * source camera zoom choreography for focus id 2).
 *
 * A DS GObj thread needs a 4,208-byte static coroutine block. The first thread
 * was already collapsed into this function process because that backend-only
 * stack made four-fighter startup fail before frame 1; leaving the SECOND
 * EntryFocus thread intact simply moved the same failure 90 updates later. In
 * the full-content Yoshi run gcMakeGObjSPAfter returned NULL there and source
 * line ifcommon.c:2305 dereferenced it.
 *
 * Keep one already-allocated interface actor and express both source threads as
 * this tiny explicit state machine. `user_data.s` is the sleep counter: a
 * thread that calls gcSleepCurrentGObjThread(N) goes on in the Nth update after
 * that one, and so does this. (Until 2026-12-25 every sleep but the first took
 * one more. It matters: when the camera goes from fighter to fighter, the
 * fourth's appearance of 120 updates ends on GO's own, and here it ended six
 * later.) EntryFocus's process is linked behind EntryAll's, so it starts in the
 * update that makes it. No fighter status, camera operation, random focus id,
 * or source delay is skipped. */
static void ndsIFCommonEntryAllProcUpdate(GObj *interface_gobj)
{
    if (--interface_gobj->user_data.s > 0)
    {
        return;
    }

    for (;;)
    {
        switch (sNdsIFCommonEntryFocusState.phase)
        {
        case nNDSIFCommonEntryPhaseAllWait:
            ifCommonCountdownMakeInterface();
            sNdsIFCommonEntryFocusState.id = syUtilsRandIntRange(3);
            sNdsIFCommonEntryFocusState.sleep_tics =
                dIFCommonEntryFocusSleepTics[sNdsIFCommonEntryFocusState.id];
            if (sNdsIFCommonEntryFocusState.id == 1)
            {
                interface_gobj->user_data.s = 90;
                sNdsIFCommonEntryFocusState.phase =
                    nNDSIFCommonEntryPhaseFocusInitialWait;
                return;
            }
            sNdsIFCommonEntryFocusState.phase =
                nNDSIFCommonEntryPhaseFocusInitialWait;
            break;

        case nNDSIFCommonEntryPhaseFocusInitialWait:
            if ((gSCManagerBattleState->pl_count +
                 gSCManagerBattleState->cp_count) < 3)
            {
                interface_gobj->user_data.s =
                    sNdsIFCommonEntryFocusState.sleep_tics;
                sNdsIFCommonEntryFocusState.phase =
                    nNDSIFCommonEntryPhaseFocusPlayerCountWait;
                return;
            }
            sNdsIFCommonEntryFocusState.phase =
                nNDSIFCommonEntryPhaseFocusPlayerCountWait;
            break;

        case nNDSIFCommonEntryPhaseFocusPlayerCountWait:
            sNdsIFCommonEntryFocusState.fighter_gobj =
                gGCCommonLinks[nGCCommonLinkIDFighter];
            sNdsIFCommonEntryFocusState.phase =
                nNDSIFCommonEntryPhaseFocusFighter;
            break;

        case nNDSIFCommonEntryPhaseFocusFighter:
            if (sNdsIFCommonEntryFocusState.fighter_gobj == NULL)
            {
                if (sNdsIFCommonEntryFocusState.id == 2)
                {
                    interface_gobj->user_data.s = 30;
                    sNdsIFCommonEntryFocusState.phase =
                        nNDSIFCommonEntryPhaseFocusDefaultWait;
                    return;
                }
                gcEjectGObj(NULL);
                return;
            }
            ftCommonAppearSetStatus(
                sNdsIFCommonEntryFocusState.fighter_gobj);
            if (sNdsIFCommonEntryFocusState.id == 2)
            {
                interface_gobj->user_data.s = 30;
                sNdsIFCommonEntryFocusState.phase =
                    nNDSIFCommonEntryPhaseFocusZoomWait;
                return;
            }
            interface_gobj->user_data.s =
                sNdsIFCommonEntryFocusState.sleep_tics;
            sNdsIFCommonEntryFocusState.phase =
                nNDSIFCommonEntryPhaseFocusNextWait;
            return;

        case nNDSIFCommonEntryPhaseFocusZoomWait:
            gmCameraSetStatusPlayerZoom(
                sNdsIFCommonEntryFocusState.fighter_gobj,
                0.0F, 0.0F,
                ftGetStruct(sNdsIFCommonEntryFocusState.fighter_gobj)
                    ->attr->closeup_camera_zoom,
                0.1F, 28.0F);
            interface_gobj->user_data.s =
                sNdsIFCommonEntryFocusState.sleep_tics - 30;
            sNdsIFCommonEntryFocusState.phase =
                nNDSIFCommonEntryPhaseFocusNextWait;
            return;

        case nNDSIFCommonEntryPhaseFocusNextWait:
            sNdsIFCommonEntryFocusState.fighter_gobj =
                sNdsIFCommonEntryFocusState.fighter_gobj->link_next;
            sNdsIFCommonEntryFocusState.phase =
                nNDSIFCommonEntryPhaseFocusFighter;
            break;

        case nNDSIFCommonEntryPhaseFocusDefaultWait:
            gmCameraSetStatusDefault();
            gcEjectGObj(NULL);
            return;

        default:
            gcEjectGObj(NULL);
            return;
        }
    }
}

void ifCommonEntryAllMakeInterface(void)
{
    if (ndsIFCommonFastIterationIsEnabled() != FALSE)
    {
        ifCommonAnnounceGoSetStatus();
        return;
    }
    {
        GObj *interface_gobj = gcMakeGObjSPAfter(
            nGCCommonKindInterface, NULL, nGCCommonLinkIDInterfaceActor,
            GOBJ_PRIORITY_DEFAULT);

        if (interface_gobj == NULL)
        {
            /* Fail closed instead of reproducing the source's NULL dereference
             * under a DS-only arena exhaustion. The caller cannot schedule the
             * source entry sequence without its private actor. */
            return;
        }
        sNdsIFCommonEntryFocusState.phase = nNDSIFCommonEntryPhaseAllWait;
        sNdsIFCommonEntryFocusState.id = 0;
        sNdsIFCommonEntryFocusState.sleep_tics = 0;
        sNdsIFCommonEntryFocusState.fighter_gobj = NULL;
        gcAddGObjProcess(interface_gobj, ndsIFCommonEntryAllProcUpdate,
                         nGCProcessKindFunc, 5);
        interface_gobj->user_data.s = 1 + 90;   /* the update that begins the sleep, too */
        gSCManagerBattleState->game_status = nSCBattleGameStatusWait;
    }
}

#if NDS_P5
/* P5 (Remix FD.asm music_fix_): updates since the battle scene loaded. Every
 * battle scene's start -- each battle and each sudden death -- sets the game
 * status to Wait first, and the interface update below runs once an update
 * from then on. */
static u32 sNdsP5StageSongFrames;
extern s32 syAudioPlayBGM(s32 sngplayer, u32 bgm);

void ifCommonBattleSetGameStatusWait(void)
{
    sNdsP5StageSongFrames = 0u;
    ndsIFCommonBattleSetGameStatusWaitOriginal();
}

/* A stage whose registry row names a second song switches to it at its frame
 * if the stage's first song is still the default: Final Destination plays
 * Master Hand's entrance (24) and then Final Destination (25) at 840. Remix
 * sets both songs and plays the new one at once, as here. */
static void ndsP5StageSongUpdate(void)
{
    s32 song;

    sNdsP5StageSongFrames++;
    if (gSCManagerBattleState == NULL)
    {
        return;
    }
    song = ndsP5StageSongSwitch((u32)gSCManagerBattleState->gkind,
                                sNdsP5StageSongFrames, gMPCollisionBGMDefault);
    if (song >= 0)
    {
        gMPCollisionBGMDefault = (u32)song;
        gMPCollisionBGMCurrent = (u32)song;
        syAudioPlayBGM(0, (u32)song);
    }
}
#endif

void ifCommonBattleUpdateInterfaceAll(void)
{
#if NDS_P5
    ndsP5StageSongUpdate();
#endif
    ndsIFCommonBattleUpdateInterfaceAllOriginal();

    /* The source call above owns the 25 KiB latch decision. Adapt only the
     * limit it just selected; never bypass the heap threshold itself. */
    ndsIFCommonPreserveGObjRuntimeReserve();

    if (ndsIFCommonFastIterationIsEnabled() != FALSE)
    {
        sIFCommonTimerIsStarted = FALSE;
    }
}

static void ndsIFCommonBakePlayerTagWalker(GObj *gobj, u32 unused)
{
    SObj *sobj;

    (void)unused;
    if ((gobj == NULL) ||
        (gobj->proc_display != ifCommonPlayerTagProcDisplay))
    {
        return;
    }
    sobj = SObjGetStruct(gobj);
    if ((sobj != NULL) && (sobj->next == NULL) &&
        (sobj->sprite.bitmap != NULL))
    {
        ndsIFCommonNativeOamBakePlayerTag(&sobj->sprite);
    }
}

void ifCommonPlayerTagMakeInterface(void)
{
    /* Source GObjs and display callback stay live for state; bake their
     * glyphs into main OBJ now so battle frames only emit OAM handles.
     * The draw arm retries an unprepared glyph and records a native failure
     * if it still cannot render it. */
    ndsIFCommonPlayerTagMakeInterfaceOriginal();
    gcFuncGObjByLink(nGCCommonLinkIDInterface,
                     ndsIFCommonBakePlayerTagWalker, 0u);
}

void ifCommonItemArrowSetAttr(void)
{
    /* BattleShip loads this one 9x7 I4 sprite once during common-item setup.
     * Bake its DS-native cell there so pickup frames only emit one OAM handle. */
    ndsIFCommonItemArrowSetAttrOriginal();
    ndsIFCommonNativeOamBakeItemArrow(sIFCommonItemArrowSprite);
}

static u32 ndsIFCommonPackDamageDigits(u32 player)
{
    return ((u32)sIFCommonPlayerDamageInterface[player].chars[0].image_id) |
           ((u32)sIFCommonPlayerDamageInterface[player].chars[1].image_id << 8) |
           ((u32)sIFCommonPlayerDamageInterface[player].chars[2].image_id << 16) |
           ((u32)sIFCommonPlayerDamageInterface[player].chars[3].image_id << 24);
}

/* P2-2: the source interface arrays are GMCOMMON_PLAYERS_MAX wide. Keep the
 * long-standing P0/P1 probe symbols for compatibility, but select the matching
 * per-player publication slot instead of collapsing every player > 0 into P1. */
static volatile u32 *ndsIFCommonDamageCurrentPtr(u32 player)
{
    switch (player)
    {
    case 0u: return &gNdsIFCommonHUDP0DamageCurrent;
    case 1u: return &gNdsIFCommonHUDP1DamageCurrent;
    case 2u: return &gNdsIFCommonHUDP2DamageCurrent;
    default: return &gNdsIFCommonHUDP3DamageCurrent;
    }
}

static volatile u32 *ndsIFCommonDamageMaxPtr(u32 player)
{
    switch (player)
    {
    case 0u: return &gNdsIFCommonHUDP0DamageMax;
    case 1u: return &gNdsIFCommonHUDP1DamageMax;
    case 2u: return &gNdsIFCommonHUDP2DamageMax;
    default: return &gNdsIFCommonHUDP3DamageMax;
    }
}

static volatile u32 *ndsIFCommonDigitCountPtr(u32 player)
{
    switch (player)
    {
    case 0u: return &gNdsIFCommonHUDP0DigitCount;
    case 1u: return &gNdsIFCommonHUDP1DigitCount;
    case 2u: return &gNdsIFCommonHUDP2DigitCount;
    default: return &gNdsIFCommonHUDP3DigitCount;
    }
}

static volatile u32 *ndsIFCommonDigitsPtr(u32 player)
{
    switch (player)
    {
    case 0u: return &gNdsIFCommonHUDP0Digits;
    case 1u: return &gNdsIFCommonHUDP1Digits;
    case 2u: return &gNdsIFCommonHUDP2Digits;
    default: return &gNdsIFCommonHUDP3Digits;
    }
}

static volatile u32 *ndsIFCommonStockCurrentPtr(u32 player)
{
    switch (player)
    {
    case 0u: return &gNdsIFCommonHUDP0StockCurrent;
    case 1u: return &gNdsIFCommonHUDP1StockCurrent;
    case 2u: return &gNdsIFCommonHUDP2StockCurrent;
    default: return &gNdsIFCommonHUDP3StockCurrent;
    }
}

static volatile u32 *ndsIFCommonStockMinPtr(u32 player)
{
    switch (player)
    {
    case 0u: return &gNdsIFCommonHUDP0StockMin;
    case 1u: return &gNdsIFCommonHUDP1StockMin;
    case 2u: return &gNdsIFCommonHUDP2StockMin;
    default: return &gNdsIFCommonHUDP3StockMin;
    }
}

static volatile u32 *ndsIFCommonStockMaxPtr(u32 player)
{
    switch (player)
    {
    case 0u: return &gNdsIFCommonHUDP0StockMax;
    case 1u: return &gNdsIFCommonHUDP1StockMax;
    case 2u: return &gNdsIFCommonHUDP2StockMax;
    default: return &gNdsIFCommonHUDP3StockMax;
    }
}

static void ndsIFCommonRecordDamageState(u32 player)
{
    u32 damage;
    u32 digits;
    volatile u32 *damage_current;
    volatile u32 *damage_max;
    volatile u32 *digit_count;
    volatile u32 *digit_bits;

    if (sIFCommonPlayerDamageInterface[player].interface_gobj != NULL)
    {
        NDS_DIAG(gNdsIFCommonHUDObjectMask |= 1u << player);
    }

    damage = (u32)sIFCommonPlayerDamageInterface[player].damage;
    digits = ndsIFCommonPackDamageDigits(player);
    damage_current = ndsIFCommonDamageCurrentPtr(player);
    damage_max = ndsIFCommonDamageMaxPtr(player);
    digit_count = ndsIFCommonDigitCountPtr(player);
    digit_bits = ndsIFCommonDigitsPtr(player);

    *damage_current = damage;
    if (damage > *damage_max)
    {
        *damage_max = damage;
        *digit_count =
            (u32)sIFCommonPlayerDamageInterface[player].char_display_count;
        *digit_bits = digits;
    }
}

static void ndsIFCommonRecordStockState(u32 player)
{
    u32 stock_display = (u32)sIFCommonPlayerStocksNum[player];
    volatile u32 *stock_current;
    volatile u32 *stock_min;
    volatile u32 *stock_max;

    stock_current = ndsIFCommonStockCurrentPtr(player);
    stock_min = ndsIFCommonStockMinPtr(player);
    stock_max = ndsIFCommonStockMaxPtr(player);

    *stock_current = stock_display;
    if ((stock_display != S8_MAX) && (stock_display > 0u))
    {
        gNdsIFCommonHUDObjectMask |= 1u << (player + 4u);
        if ((*stock_min == 0u) || (stock_display < *stock_min))
        {
            *stock_min = stock_display;
        }
        if (stock_display > *stock_max)
        {
            *stock_max = stock_display;
        }
    }
}

u32 ndsIFCommonGetBattleHudDamageState(u32 player,
                                       NDSBattleHudDamageState *out)
{
    IFPlayerDamage *source;
    f32 damage_scale;
    u32 color_id;
    u32 char_count;
    u32 visible;
    u32 i;

    if ((out == NULL) || (player >= (u32)GMCOMMON_PLAYERS_MAX))
    {
        return FALSE;
    }

    source = &sIFCommonPlayerDamageInterface[player];
    char_count = source->char_display_count;
    if (char_count > NDS_BATTLE_HUD_DAMAGE_CHARS)
    {
        char_count = NDS_BATTLE_HUD_DAMAGE_CHARS;
    }

    /* ifCommonPlayerDamageProcDisplay:795-802.  This is deliberately the
     * source's DISPLAY predicate rather than the broader active-player mask:
     * after a stock reaches -1 the digits linger for dead_stopupdate_wait, and
     * only then disappear. */
    visible = ((source->is_show_interface != FALSE) &&
               ((gSCManagerBattleState->players[player].stock_count >= 0) ||
                (source->dead_stopupdate_wait != 0))) ? TRUE : FALSE;

    out->scale = source->scale;
    out->damage = source->damage;
    color_id = source->color_id;
    if (color_id > (u32)GMCOMMON_PLAYERS_MAX)
    {
        color_id = player;
    }
    out->color_id = (u8)color_id;
    if (color_id == (u32)GMCOMMON_PLAYERS_MAX)
    {
        out->color_r = dIFCommonPlayerDamageDigitColorsR[color_id];
        out->color_g = dIFCommonPlayerDamageDigitColorsG[color_id];
        out->color_b = dIFCommonPlayerDamageDigitColorsB[color_id];
    }
    else
    {
        /* ifCommonPlayerDamageProcDisplay:815-823, expression-for-expression.
         * The DS sink consumes the already-resolved primitive colour instead
         * of reimplementing this float/truncation rule with integer math.
         * The colour is a function of (damage, color_id) alone, so each
         * player's is kept and the float expression runs only when either
         * moves (P2-2p8, 2026-09-30: ~11 soft-float calls a player a frame). */
        static u8 sNdsIFCommonHudColorValid[GMCOMMON_PLAYERS_MAX];
        static s32 sNdsIFCommonHudColorDamage[GMCOMMON_PLAYERS_MAX];
        static u8 sNdsIFCommonHudColorId[GMCOMMON_PLAYERS_MAX];
        static u8 sNdsIFCommonHudColorRgb[GMCOMMON_PLAYERS_MAX][3];

        if ((sNdsIFCommonHudColorValid[player] == 0u) ||
            (sNdsIFCommonHudColorDamage[player] != source->damage) ||
            (sNdsIFCommonHudColorId[player] != (u8)color_id))
        {
            damage_scale = 1.0F - (source->damage / 300.0F);
            if (damage_scale < 0.0F)
            {
                damage_scale = 0.0F;
            }
            sNdsIFCommonHudColorRgb[player][0] = (u8)((s32)
                ((dIFCommonPlayerDamageDigitColorsR[color_id] - 0x64) *
                 damage_scale) + 0x64);
            sNdsIFCommonHudColorRgb[player][1] = (u8)((s32)
                ((dIFCommonPlayerDamageDigitColorsG[color_id] - 0x14) *
                 damage_scale) + 0x14);
            sNdsIFCommonHudColorRgb[player][2] = (u8)((s32)
                ((dIFCommonPlayerDamageDigitColorsB[color_id] - 0x14) *
                 damage_scale) + 0x14);
            sNdsIFCommonHudColorDamage[player] = source->damage;
            sNdsIFCommonHudColorId[player] = (u8)color_id;
            sNdsIFCommonHudColorValid[player] = 1u;
        }
        out->color_r = sNdsIFCommonHudColorRgb[player][0];
        out->color_g = sNdsIFCommonHudColorRgb[player][1];
        out->color_b = sNdsIFCommonHudColorRgb[player][2];
    }
    out->is_update_anim = source->is_update_anim;
    out->char_count = (u8)char_count;
    out->visible = (u8)visible;

    for (i = 0u; i < NDS_BATTLE_HUD_DAMAGE_CHARS; i++)
    {
        out->chars[i].pos_x = source->chars[i].pos.x;
        out->chars[i].pos_y = source->chars[i].pos.y;
        out->chars[i].image_id = source->chars[i].image_id;
        out->chars[i].visible =
            (u8)((visible != FALSE) && (i < char_count));
    }
    return TRUE;
}

/* The source x a player's meter, stock row and emblem hang from: the table
 * the scene installed -- VS's (ifCommonPlayerDamageSetDigitPositions) or the
 * 1P game's per-player-count layout (sc1PGameSetPlayerInterfacePositions) --
 * which ifCommonPlayerStockMultiProcDisplay:1055/1071 reads for the icons. */
s32 ndsIFCommonGetBattleHudPlayerX(u32 player)
{
    if (player >= (u32)GMCOMMON_PLAYERS_MAX)
    {
        return 0;
    }
    return (gIFCommonPlayerInterface.player_pos_x != NULL) ?
        gIFCommonPlayerInterface.player_pos_x[player] :
        dIFCommonPlayerDamagePositionOffsetsX[player];
}

/* ifCommonPlayerDamageInitInterface (:929-951) gives every meter's GObj the
 * fighter's emblem as its first SObj, placed and tinted, or a hidden
 * placeholder; ifCommonPlayerDamageProcDisplay draws that SObj every frame
 * the meter displays, with or without the digits (:787-788). */
u32 ndsIFCommonGetBattleHudEmblem(u32 player, NDSBattleHudEmblemState *out)
{
    GObj *interface_gobj;
    SObj *sobj;
    const Bitmap *bitmap;
    u32 height;

    if ((out == NULL) || (player >= (u32)GMCOMMON_PLAYERS_MAX))
    {
        return FALSE;
    }
    interface_gobj = sIFCommonPlayerDamageInterface[player].interface_gobj;
    if (interface_gobj == NULL)
    {
        return FALSE;
    }
    sobj = SObjGetStruct(interface_gobj);
    if ((sobj == NULL) || ((sobj->sprite.attr & SP_HIDDEN) != 0u) ||
        (sobj->sprite.bitmap == NULL) || (sobj->sprite.bmfmt != G_IM_FMT_I) ||
        (sobj->sprite.bmsiz != G_IM_SIZ_4b) || (sobj->sprite.nbitmaps != 1))
    {
        return FALSE;
    }
    bitmap = sobj->sprite.bitmap;
    height = (u32)(u16)sobj->sprite.height;
    if ((bitmap->actualHeight != 0) && ((u32)(u16)bitmap->actualHeight < height))
    {
        height = (u32)(u16)bitmap->actualHeight;
    }
    out->pixels = bitmap->buf;
    out->width = (u16)sobj->sprite.width;
    out->height = (u16)height;
    out->stride = (u16)((bitmap->width_img != 0) ? bitmap->width_img :
                                                   bitmap->width);
    out->x = (s16)sobj->pos.x;
    out->y = (s16)sobj->pos.y;
    out->color_r = sobj->sprite.red;
    out->color_g = sobj->sprite.green;
    out->color_b = sobj->sprite.blue;
    return (out->pixels != NULL) ? TRUE : FALSE;
}

static u32 ndsIFCommonHudKeyWord(u32 key, u32 value)
{
    return (key ^ value) * 16777619u;
}

static u32 ndsIFCommonHudKeyFloat(u32 key, f32 value)
{
    union { f32 f; u32 u; } bits;

    bits.f = value;
    return ndsIFCommonHudKeyWord(key, bits.u);
}

/* Everything the two above read that a battle changes; 0 for nothing to draw. */
void ndsIFCommonBattleHudMeterKeys(u32 player, u32 *digits, u32 *emblem)
{
    const IFPlayerDamage *meter = &sIFCommonPlayerDamageInterface[player];
    const SObj *sobj = (meter->interface_gobj != NULL) ?
        SObjGetStruct(meter->interface_gobj) : NULL;
    u32 count = meter->char_display_count;
    u32 key = 0u;
    u32 i;

    if ((meter->is_show_interface != FALSE) &&
        ((gSCManagerBattleState->players[player].stock_count >= 0) ||
         (meter->dead_stopupdate_wait != 0)))
    {
        if (count > NDS_BATTLE_HUD_DAMAGE_CHARS)
        {
            count = NDS_BATTLE_HUD_DAMAGE_CHARS;
        }
        key = ndsIFCommonHudKeyFloat(2166136261u, meter->scale);
        key = ndsIFCommonHudKeyWord(key, (u32)meter->damage);
        key = ndsIFCommonHudKeyWord(key, (u32)meter->color_id | (count << 8));
        for (i = 0u; i < count; i++)
        {
            key = ndsIFCommonHudKeyFloat(key, meter->chars[i].pos.x);
            key = ndsIFCommonHudKeyFloat(key, meter->chars[i].pos.y);
            key = ndsIFCommonHudKeyWord(key, meter->chars[i].image_id);
        }
    }
    *digits = key;
    key = 0u;
    if ((sobj != NULL) && ((sobj->sprite.attr & SP_HIDDEN) == 0u))
    {
        key = ndsIFCommonHudKeyWord(2166136261u, (u32)(uintptr_t)sobj->sprite.bitmap);
        key = ndsIFCommonHudKeyFloat(key, sobj->pos.x);
        key = ndsIFCommonHudKeyFloat(key, sobj->pos.y);
        key = ndsIFCommonHudKeyWord(key, (u32)sobj->sprite.red |
                                         ((u32)sobj->sprite.green << 8) |
                                         ((u32)sobj->sprite.blue << 16));
    }
    *emblem = key;
}

s32 ndsIFCommonBattleHudInterfaceVisible(void)
{
    u32 player;

    /* Source visibility of the whole interface link.  The meters/timer/stocks
     * hide exactly when ifCommonInterfaceSetGObjFlagsAll(GOBJ_FLAG_HIDDEN) has
     * run -- at game end via ifCommonBattleInterfaceProcSet (which then sets
     * game_status = Set, ifcommon.c:2974/:3305) and from pause (:2884, status
     * Pause; Unpause restores the flags before returning to Go, :3089).  The
     * announce window between End and Set still shows the meters, so only
     * Set and Pause are hidden.  Outside VSBattle the native sub HUD must
     * never render: its mirrors freeze once the interface gobjs stop drawing,
     * which is what used to redraw the battle HUD over the Results screen.
     *
     * The meters enter with the SOURCE INTERFACE, not merely with allocated
     * fighters.  VSBattle creates every fighter during scene setup while the
     * stage-select frame can still be the last presented image, so fighter_gobj
     * is deliberately too early a presentation boundary.  The HUD record
     * counter is reset at scene entry and advances only once a VSBattle source
     * interface display callback actually runs; that is the first intro frame
     * on which the lower HUD is allowed to appear. */
    if ((gNdsSceneManagerCurrIsBattle == 0u) ||
        (gSCManagerBattleState == NULL) ||
        (gNdsIFCommonHUDRecordCount == 0u) ||
        (gSCManagerBattleState->game_status == nSCBattleGameStatusSet) ||
        (gSCManagerBattleState->game_status == nSCBattleGameStatusPause))
    {
        return FALSE;
    }
    for (player = 0u; player < (u32)GMCOMMON_PLAYERS_MAX; player++)
    {
        if ((gSCManagerBattleState->players[player].pkind !=
             nFTPlayerKindNot) &&
            (gSCManagerBattleState->players[player].fighter_gobj != NULL))
        {
            return TRUE;
        }
    }
    return FALSE;
}

void ndsIFCommonRecordHUDState(void)
{
    u32 active_mask = 0u;
    u32 show_damage_mask = 0u;
    u32 damage_flash_mask = 0u;
    u32 single_stock_mask = 0u;
    u32 cpu_player_mask = 0u;
    u32 player;

    /* Any fight (the scene table's BATTLE flag): the 1P ladder, the bonus
     * boards and Training present the same lower HUD (2026-09-05). */
    if ((gNdsSceneManagerCurrIsBattle == 0u) ||
        (gSCManagerBattleState == NULL))
    {
        return;
    }

    gNdsIFCommonHUDRecordCount++;
    /* The lower screen leaves out these pictures (ndsPlatformRenderDebugHud). */
    if ((gNdsBattleFrameTicks == 1u) &&
        ((gNdsBattlePlayablePacingPresentedFrames & 1u) != 0u))
    {
        return;
    }

    for (player = 0u; player < (u32)GMCOMMON_PLAYERS_MAX; player++)
    {
        if (gSCManagerBattleState->players[player].pkind !=
            nFTPlayerKindNot)
        {
            active_mask |= 1u << player;
            ndsIFCommonRecordDamageState(player);
            ndsIFCommonRecordStockState(player);

            /* ifCommonPlayerStockInitInterface (source :1287-1308) tests
             * pkind first and never creates a stock GObj for an empty slot.
             * is_single_stockicon is therefore meaningful only for an active
             * player.  Empty transfer slots can retain TRUE in that field;
             * publishing it outside this branch made a 2-player match report
             * a four-player single-stock mask even though BattleShip created
             * only two stock interfaces. */
            if (gSCManagerBattleState->players[player].is_single_stockicon !=
                FALSE)
            {
                single_stock_mask |= 1u << player;
            }
        }
        if (sIFCommonPlayerDamageInterface[player].is_show_interface !=
            FALSE)
        {
            show_damage_mask |= 1u << player;
        }
        if (sIFCommonPlayerDamageInterface[player].color_id ==
            GMCOMMON_PLAYERS_MAX)
        {
            damage_flash_mask |= 1u << player;
        }
        if (gSCManagerBattleState->players[player].pkind ==
            nFTPlayerKindCom)
        {
            cpu_player_mask |= 1u << player;
        }
    }
    gNdsIFCommonHUDActivePlayerMask = active_mask;
    gNdsIFCommonHUDShowDamageMask = show_damage_mask;
    gNdsIFCommonHUDDamageFlashMask = damage_flash_mask;
    gNdsIFCommonHUDSingleStockMask = single_stock_mask;
    gNdsIFCommonHUDCPUPlayerMask = cpu_player_mask;
    gNdsIFCommonHUDP0FighterKind =
        (u32)gSCManagerBattleState->players[0].fkind;
    gNdsIFCommonHUDP1FighterKind =
        (u32)gSCManagerBattleState->players[1].fkind;
    gNdsIFCommonHUDP2FighterKind =
        (u32)gSCManagerBattleState->players[2].fkind;
    gNdsIFCommonHUDP3FighterKind =
        (u32)gSCManagerBattleState->players[3].fkind;
    gNdsIFCommonHUDP0Level =
        (u32)gSCManagerBattleState->players[0].level;
    gNdsIFCommonHUDP1Level =
        (u32)gSCManagerBattleState->players[1].level;
    gNdsIFCommonHUDP2Level =
        (u32)gSCManagerBattleState->players[2].level;
    gNdsIFCommonHUDP3Level =
        (u32)gSCManagerBattleState->players[3].level;
    /* P2-2 lower OBJ HUD: source stock sprites select their LUT from the live
     * fighter costume (`ifCommonPlayerStockMultiProcDisplay`:1051-1054).  Carry
     * that source field rather than re-deriving FFA/team colour in the DS sink. */
    gNdsIFCommonHUDP0Costume =
        (u32)gSCManagerBattleState->players[0].costume;
    gNdsIFCommonHUDP1Costume =
        (u32)gSCManagerBattleState->players[1].costume;
    gNdsIFCommonHUDP2Costume =
        (u32)gSCManagerBattleState->players[2].costume;
    gNdsIFCommonHUDP3Costume =
        (u32)gSCManagerBattleState->players[3].costume;
    gNdsIFCommonHUDP0LowerStock =
        (gSCManagerBattleState->players[0].stock_count < 0) ? S8_MAX :
        ((gSCManagerBattleState->players[0].is_single_stockicon != FALSE) ?
         1u : (u32)gSCManagerBattleState->players[0].stock_count + 1u);
    gNdsIFCommonHUDP1LowerStock =
        (gSCManagerBattleState->players[1].stock_count < 0) ? S8_MAX :
        ((gSCManagerBattleState->players[1].is_single_stockicon != FALSE) ?
         1u : (u32)gSCManagerBattleState->players[1].stock_count + 1u);
    gNdsIFCommonHUDP2LowerStock =
        (gSCManagerBattleState->players[2].stock_count < 0) ? S8_MAX :
        ((gSCManagerBattleState->players[2].is_single_stockicon != FALSE) ?
         1u : (u32)gSCManagerBattleState->players[2].stock_count + 1u);
    gNdsIFCommonHUDP3LowerStock =
        (gSCManagerBattleState->players[3].stock_count < 0) ? S8_MAX :
        ((gSCManagerBattleState->players[3].is_single_stockicon != FALSE) ?
         1u : (u32)gSCManagerBattleState->players[3].stock_count + 1u);
    gNdsIFCommonHUDTimeRemain = gSCManagerBattleState->time_remain;
    gNdsIFCommonHUDTimerLimit = sIFCommonTimerLimit;
    gNdsIFCommonHUDTimerStarted =
        (sIFCommonTimerIsStarted != FALSE) ? 1u : 0u;
    /* Same admission predicate as ifCommonTimerMakeDigits (:2445-2448).  A
     * zero time value alone cannot distinguish an absent/infinite timer from a
     * visible timer that actually reached 0:00. */
    gNdsIFCommonHUDTimerVisible =
        ((gSCManagerBattleState->game_rules & SCBATTLE_GAMERULE_TIME) &&
         (gSCManagerBattleState->time_limit != SCBATTLE_TIMELIMIT_INFINITE)) ?
            1u : 0u;
    gNdsIFCommonHUDGameStatus = gSCManagerBattleState->game_status;
}

/* P2-2p8, 2026-09-30: whether the source damage meter's display callback may
 * be left uncalled. With the lower-screen HUD its output has no reader: the
 * callback only sizes and places the meter's SObjs (lbCommonPrepSObjAttr and
 * lbCommonPrepSObjDraw are empty on the DS), while the lower screen draws the
 * meter from sIFCommonPlayerDamageInterface through
 * ndsIFCommonRecordHUDState / ndsIFCommonGetBattleHudDamageState, which the
 * update callback keeps. It was ~180 soft-float calls and ~7K ticks every
 * battle frame. */

u32 ndsIFCommonSkipDamageDisplay(void)
{
    return ((gNdsIFCommonHUDLowerTextMode != 0u) &&
            (gNdsSceneManagerCurrIsBattle != 0u)) ? TRUE : FALSE;
}

#if NDS_1P_GAME
/* 1P team battles (the Yoshi, Kirby and Polygon teams): the source's rows of
 * enemy stock icons (sc1PGameTeamStockDisplayProcDisplay, sc1pgame.c) join
 * the lower HUD with the rest of the battle interface (owner 2026-08-17: the
 * bottom screen is the battle HUD). The route records how many icons the
 * source shows this frame and each one's look; nds_battle_hud.c draws them.
 * The procedure's address is only compared here, never called. */
extern void sc1PGameTeamStockDisplayProcDisplay(GObj *interface_gobj);
/* sc1pgame.c:766, set for the Yoshi and Kirby Teams by
 * sc1PGameInitTeamStockDisplay (:1743): the team fighter's FTSprites, whose
 * stock_luts the display proc gives each icon (:1693-1699). */
extern FTSprites *sSC1PGameEnemyTeamSprites;
volatile u32 gNdsIFCommonHUDTeamStockCount;
volatile u8 gNdsIFCommonHUDTeamStockLook[NDS_BATTLE_HUD_TEAM_STOCK_MAX];

/* What the source gave one icon (sc1pgame.c:1690-1705), read back from its
 * SObj: the index of the stock LUT it draws with -- every Yoshi Team member
 * its own costume's (:1694) -- or the Polygon Team's sprite (:1703). The
 * Polygon Team never sets sSC1PGameEnemyTeamSprites, so its stage is tested
 * first, as the display proc's own switch does. The search ends at the
 * source's own index; Yoshi's six LUTs are the most a team fighter has. */
static u8 ndsIFCommonTeamStockLook(const SObj *sobj)
{
    u32 lut;

    if (gSCManagerSceneData.spgame_stage == nSC1PGameStageZako)
    {
        return NDS_BATTLE_HUD_TEAM_LOOK_ZAKO;
    }
    if (sSC1PGameEnemyTeamSprites != NULL)
    {
        for (lut = 0u; lut < 6u; lut++)
        {
            if (sobj->sprite.LUT == sSC1PGameEnemyTeamSprites->stock_luts[lut])
            {
                return (u8)lut;
            }
        }
    }
    return NDS_BATTLE_HUD_TEAM_LOOK_NONE;
}

/* Bonus Practice's count-up timer (sc1PBonusStageMakeTimer,
 * sc1pbonusstage.c:944-975: six digit SObjs, then the two marks, on one
 * interface GObj whose process is sc1PBonusStageTimerProcUpdate). It joins
 * the VS timer on the lower HUD; the source process still owns the value
 * (sSC1PBonusStageTimerDigits, :876-890) and each SObj's visibility (the
 * leading digit stays hidden until it first changes). Addresses only. */
extern void sc1PBonusStageTimerProcUpdate(GObj *interface_gobj);
extern u8 sSC1PBonusStageTimerDigits[6];
volatile u32 gNdsIFCommonHUDBonusTimerVisible;
volatile u32 gNdsIFCommonHUDBonusTimerMask;
volatile u8 gNdsIFCommonHUDBonusTimerDigits[6];

static s32 ndsIFCommonIsBonusTimerGObj(GObj *gobj)
{
    GObjProcess *proc;

    if ((gSCManagerSceneData.scene_curr != nSCKind1PBonusStage) ||
        (gobj->proc_display != lbCommonDrawSObjAttr))
    {
        return FALSE;
    }
    for (proc = gobj->gobjproc_head; proc != NULL; proc = proc->link_next)
    {
        if ((proc->kind == nGCProcessKindFunc) &&
            (proc->exec.func == sc1PBonusStageTimerProcUpdate))
        {
            return TRUE;
        }
    }
    return FALSE;
}
#endif

u32 ndsIFCommonRouteGObjToLowerTextHUD(GObj *gobj)
{
    u32 route = 0u;

    if (gobj == NULL)
    {
        return FALSE;
    }
    if (gNdsIFCommonHUDLowerTextMode == 0u)
    {
        return FALSE;
    }
    if (gobj->proc_display == ifCommonTimerProcDisplay)
    {
        route = 1u;
        gNdsIFCommonHUDLowerTimerRouteCount++;
    }
    else if ((gobj->proc_display == ifCommonPlayerStockMultiProcDisplay) ||
             (gobj->proc_display == ifCommonPlayerStockSingleProcDisplay))
    {
        route = 2u;
    }
    else if ((gobj->proc_display == ifCommonPlayerDamageProcDisplay) ||
             (gobj->proc_display == ndsIFCommonPlayerDamageProcDisplayGate))
    {
        /* P2-2's owner-approved screen split moves the steady VS HUD below:
         * timer, stock AND damage. The source damage GObj remains live -- its
         * proc/update state is still the authority recorded by
         * ndsIFCommonRecordHUDState -- but its source top-screen display must
         * not be composed a second time after the DS lower-screen sink has
         * consumed that state. Countdown/GO and other interface GObjs are not
         * admitted here and therefore keep their source top-screen route. */
        route = 4u;
        gNdsIFCommonHUDLowerDamageRouteCount++;
    }
#if NDS_1P_GAME
    else if (gobj->proc_display == sc1PGameTeamStockDisplayProcDisplay)
    {
        SObj *sobj;
        u32 count = 0u;

        for (sobj = SObjGetStruct(gobj); sobj != NULL; sobj = sobj->next)
        {
            if ((sobj->sprite.attr & SP_HIDDEN) == 0u)
            {
                if (count < NDS_BATTLE_HUD_TEAM_STOCK_MAX)
                {
                    gNdsIFCommonHUDTeamStockLook[count] =
                        ndsIFCommonTeamStockLook(sobj);
                }
                count++;
            }
        }
        gNdsIFCommonHUDTeamStockCount = count;
        route = 8u;
    }
    else if (ndsIFCommonIsBonusTimerGObj(gobj) != FALSE)
    {
        SObj *sobj;
        u32 mask = 0u;
        u32 i = 0u;

        for (sobj = SObjGetStruct(gobj); (sobj != NULL) && (i < 8u);
             sobj = sobj->next, i++)
        {
            if ((sobj->sprite.attr & SP_HIDDEN) == 0u)
            {
                mask |= 1u << i;
            }
        }
        for (i = 0u; i < 6u; i++)
        {
            gNdsIFCommonHUDBonusTimerDigits[i] = sSC1PBonusStageTimerDigits[i];
        }
        gNdsIFCommonHUDBonusTimerMask = mask;
        gNdsIFCommonHUDBonusTimerVisible = 1u;
        route = 16u;
    }
#endif
    if (route != 0u)
    {
        gNdsIFCommonHUDLowerRouteMask |= route;
        gNdsIFCommonHUDLowerRouteCount++;
        return TRUE;
    }
    return FALSE;
}
