/* Bounded original Dream Land ground setup import.
 *
 * This translation unit imports the original common ground display/setup code
 * and the Pupupu stage object setup, then wraps grCommonSetupInitAll so only
 * the verified Pupupu VSBattle boundary enters the original path. Continuous
 * stage update/draw and Whispy runtime behavior remain parked by the taskman
 * boundary; compatibility stubs record if those paths are touched.
 */
#include <PR/gbi.h>
#include <PR/os.h>
#include <PR/ultratypes.h>
#include <ef/effect.h>
#include <ft/fighter.h>
#include <gm/gmsound.h>
#include <gr/ground.h>
#include <if/interface.h>
#include <it/item.h>
#include <mn/menu.h>
#include <nds/nds_renderer.h>
#include <nds/nds_startup.h>
#include <reloc_data.h>
#include <sc/scene.h>
#include <sys/obj.h>
#include <sys/objhelper.h>
#include <sys/objman.h>
#include <sys/rdp.h>
#include <sys/taskman.h>
#include <nds/nds_p5.h>

extern s32 gcGetGObjsActiveNum(void);
extern u32 sGCDrawsActiveNum;
extern u32 sGCMaterialsActive;

void gcDrawDObjTreeForGObj(GObj *gobj);
void gcDrawDObjTreeDLLinksForGObj(GObj *gobj);
void gcSetupCustomDObjs(GObj *gobj, DObjDesc *dobjdesc, DObj **dobjs,
                        u8 tk1, u8 rk1, u8 sk1);
void gcAddMObjAll(GObj *gobj, MObjSub ***p_mobjsubs);
void gcAddAnimAll(GObj *gobj, AObjEvent32 **anim_joints,
                  AObjEvent32 ***matanim_joints, f32 anim_frame);
void gcAddAnimJointAll(GObj *gobj, AObjEvent32 **anim_joints,
                       f32 anim_frame);
void gcPlayAnimAll(GObj *gobj);
s32 syUtilsRandIntRange(s32 range);

GObj *grCastleMakeGround(void);
GObj *grSectorMakeGround(void);
GObj *grJungleMakeGround(void);
GObj *grZebesMakeGround(void);
GObj *grHyruleMakeGround(void);
GObj *grYosterMakeGround(void);
GObj *grPupupuMakeGround(void);
GObj *grYamabukiMakeGround(void);
GObj *grInishieMakeGround(void);
GObj *grBonus3MakeGround(void);
void sc1PBonusStageInitBonus2(void);
void sc1PBonusStageMakeBonus1Ground(void);

#define NDS_RELOC_LVALUE(offset) (*(uintptr_t *)(uintptr_t)(offset))
#define llGRPupupuMapWhispyEyesTransformKindsMObjSub NDS_RELOC_LVALUE(0x0f00u)
#define llGRPupupuMapMapHead NDS_RELOC_LVALUE(0x10f0u)
#define llGRPupupuMapWhispyEyesTransformKindsDObjDesc NDS_RELOC_LVALUE(0x10f0u)
#define llGRPupupuMapWhispyMouthTransformKindsMObjSub NDS_RELOC_LVALUE(0x13b0u)
#define llGRPupupuMapWhispyMouthTransformKindsDObjDesc NDS_RELOC_LVALUE(0x1770u)
#define llGRPupupuMapFlowersBackTransformKindsDObjDesc NDS_RELOC_LVALUE(0x2a80u)
#define llGRPupupuMapFlowersFrontTransformKindsDObjDesc NDS_RELOC_LVALUE(0x31f8u)
#define llGRPupupuMapWhispyEyesLeftTurnAnimJoint NDS_RELOC_LVALUE(0x11a0u)
#define llGRPupupuMapWhispyEyesLeftTurnMatAnimJoint NDS_RELOC_LVALUE(0x11e0u)
#define llGRPupupuMapWhispyEyesLeftBlinkAnimJoint NDS_RELOC_LVALUE(0x12b0u)
#define llGRPupupuMapWhispyEyesRightTurnAnimJoint NDS_RELOC_LVALUE(0x1220u)
#define llGRPupupuMapWhispyEyesRightTurnMatAnimJoint NDS_RELOC_LVALUE(0x1270u)
#define llGRPupupuMapWhispyEyesRightBlinkAnimJoint NDS_RELOC_LVALUE(0x1330u)
#define llGRPupupuMapWhispyMouthLeftStretchAnimJoint NDS_RELOC_LVALUE(0x18b0u)
#define llGRPupupuMapWhispyMouthLeftStretchMatAnimJoint NDS_RELOC_LVALUE(0x1a00u)
#define llGRPupupuMapWhispyMouthLeftTurnAnimJoint NDS_RELOC_LVALUE(0x1be0u)
#define llGRPupupuMapWhispyMouthLeftTurnMatAnimJoint NDS_RELOC_LVALUE(0x1ce0u)
#define llGRPupupuMapWhispyMouthLeftOpenAnimJoint NDS_RELOC_LVALUE(0x1e80u)
#define llGRPupupuMapWhispyMouthLeftOpenMatAnimJoint NDS_RELOC_LVALUE(0x20b0u)
#define llGRPupupuMapWhispyMouthLeftCloseAnimJoint NDS_RELOC_LVALUE(0x2100u)
#define llGRPupupuMapWhispyMouthLeftCloseMatAnimJoint NDS_RELOC_LVALUE(0x22a0u)
#define llGRPupupuMapWhispyMouthRightStretchAnimJoint NDS_RELOC_LVALUE(0x1a40u)
#define llGRPupupuMapWhispyMouthRightStretchMatAnimJoint NDS_RELOC_LVALUE(0x1ba0u)
#define llGRPupupuMapWhispyMouthRightTurnAnimJoint NDS_RELOC_LVALUE(0x1d30u)
#define llGRPupupuMapWhispyMouthRightTurnMatAnimJoint NDS_RELOC_LVALUE(0x1e30u)
#define llGRPupupuMapWhispyMouthRightOpenAnimJoint NDS_RELOC_LVALUE(0x22f0u)
#define llGRPupupuMapWhispyMouthRightOpenMatAnimJoint NDS_RELOC_LVALUE(0x2540u)
#define llGRPupupuMapWhispyMouthRightCloseAnimJoint NDS_RELOC_LVALUE(0x2590u)
#define llGRPupupuMapWhispyMouthRightCloseMatAnimJoint NDS_RELOC_LVALUE(0x2740u)
#define llGRPupupuMapWhispyMouthLeftOpenTexture NDS_RELOC_LVALUE(0x2be0u)
#define llGRPupupuMapWhispyMouthLeftBlowTexture NDS_RELOC_LVALUE(0x2c30u)
#define llGRPupupuMapWhispyMouthLeftCloseTexture NDS_RELOC_LVALUE(0x2c80u)
#define llGRPupupuMapWhispyMouthRightOpenTexture NDS_RELOC_LVALUE(0x2cd0u)
#define llGRPupupuMapWhispyMouthRightBlowTexture NDS_RELOC_LVALUE(0x2d20u)
#define llGRPupupuMapWhispyMouthRightCloseTexture NDS_RELOC_LVALUE(0x2d70u)
#define llGRPupupuMapWhispyEyesLeft0Texture NDS_RELOC_LVALUE(0x33e0u)
#define llGRPupupuMapWhispyEyesLeft1Texture NDS_RELOC_LVALUE(0x3450u)
#define llGRPupupuMapWhispyEyesLeft2Texture NDS_RELOC_LVALUE(0x34b0u)
#define llGRPupupuMapWhispyEyesRight0Texture NDS_RELOC_LVALUE(0x3510u)
#define llGRPupupuMapWhispyEyesRight1Texture NDS_RELOC_LVALUE(0x35c0u)
#define llGRPupupuMapWhispyEyesRight2Texture NDS_RELOC_LVALUE(0x3660u)

#define grCommonSetupInitAll ndsBaseGRCommonSetupInitAll

void ndsBaseGRCommonSetupInitAll(void);

#include "../../decomp/BattleShip-main/decomp/src/gr/grdisplay.c"
#if NDS_P5
/* P5: grMainSetupMakeGround takes every kind past the VS stages and the Race
 * for a bonus board (gkind >= nGRKindBonus2Start, then Bonus1Start). A Remix
 * stage's kind lies past the boards and has no ground routine of its own
 * (Remix Stages.asm function_table: CLONE), so for it both bounds read as
 * unreachable and the dispatch makes nothing -- the bounds are unchanged for
 * every source kind. */
/* P7 C2: a content's own bonus board lies past them too, and reads its own
 * class's bound as its own kind (Board the Platforms reaches InitBonus2, Break
 * the Targets MakeBonus1Ground). */
#define nGRKindBonus2Start \
    ((ndsP5BonusClass((u32)gSCManagerBattleState->gkind) == 2u) ? \
     (s32)gSCManagerBattleState->gkind : \
     (((u32)gSCManagerBattleState->gkind > (u32)nGRKindBonusStageEnd) ? \
      0x7FFFFFFF : nGRKindBonus2Start))
#define nGRKindBonus1Start \
    ((ndsP5BonusClass((u32)gSCManagerBattleState->gkind) == 1u) ? \
     (s32)gSCManagerBattleState->gkind : \
     (((u32)gSCManagerBattleState->gkind > (u32)nGRKindBonusStageEnd) ? \
      0x7FFFFFFF : nGRKindBonus1Start))
#endif
#if NDS_P5
#define grMainSetupMakeGround ndsBaseGRMainSetupMakeGround
#endif
#include "../../decomp/BattleShip-main/decomp/src/gr/grmainsetup.c"
#if NDS_P5
#undef nGRKindBonus2Start
#undef nGRKindBonus1Start
#undef grMainSetupMakeGround
sb32 ndsP5StageMakeGround(u32 gkind);

/* P5: a Remix stage's ground routine (src/port/nds_p5_stages.c: Bowser's
 * Stadium's bombs, nothing for Remix's CLONE stages), where the source's
 * dispatch makes a ground -- between the layers' yakumono clear and init,
 * before the item and effect appear actors. Every source kind dispatches as
 * before. */
void grMainSetupMakeGround(void)
{
    if (ndsP5StageMakeGround((u32)gSCManagerBattleState->gkind) != FALSE)
    {
        return;
    }
    ndsBaseGRMainSetupMakeGround();
}
#endif
#include "../../decomp/BattleShip-main/decomp/src/gr/grcommonsetup.c"
#include "../../decomp/BattleShip-main/decomp/src/gr/grcommon/grpupupu.c"

#undef grCommonSetupInitAll

static void ndsGRPupupuRecordBefore(void)
{
    gNdsPupupuGroundGObjCountBefore = (u32)gcGetGObjsActiveNum();

    if ((gSCManagerBattleState != NULL) &&
        (gSCManagerBattleState->gkind == nGRKindPupupu) &&
        (gMPCollisionGroundData != NULL) &&
        (gNdsSCVSBattleStageGroundDataReady != 0u))
    {
        gNdsPupupuGroundSetupMask |= 1u << 0;
    }
    gNdsPupupuGroundSetupMask |= 1u << 1;
}

static void ndsGRPupupuRecordLayer(GObj *gobj, u32 bit)
{
    DObj *dobj;

    if (gobj == NULL)
    {
        return;
    }

    gNdsPupupuGroundLayerGObjCount++;
    gNdsPupupuGroundLayerGObjMask |= bit;

    dobj = DObjGetStruct(gobj);
    if (dobj != NULL)
    {
        gNdsPupupuGroundLayerDObjMask |= bit;
        if (dobj->mobj != NULL)
        {
            gNdsPupupuGroundLayerMObjMask |= bit;
        }
        if (dobj->aobj != NULL)
        {
            gNdsPupupuGroundLayerAnimMask |= bit;
        }
    }
}

static void ndsGRPupupuRecordMapGObj(GObj *gobj, u32 bit, volatile u32 *out_id)
{
    if (gobj == NULL)
    {
        return;
    }

    gNdsPupupuGroundMapGObjCount++;
    gNdsPupupuGroundMapGObjMask |= bit;
    *out_id = gobj->id;
}

static void ndsGRPupupuRecordAfter(void)
{
    u32 i;

    gNdsPupupuGroundSetupMask |= 1u << 2;

    for (i = 0; i < 4u; i++)
    {
        ndsGRPupupuRecordLayer(gGRCommonLayerGObjs[i], 1u << i);
    }
    if (gNdsPupupuGroundLayerGObjCount != 0u)
    {
        gNdsPupupuGroundSetupMask |= 1u << 3;
        gNdsPupupuGroundDisplayResult = NDS_PUPUPU_GROUND_DISPLAY_PASS;
    }

    gNdsPupupuGroundSetupMask |= 1u << 4;
    gNdsPupupuGroundSetupMask |= 1u << 5;

    if (gGRCommonStruct.pupupu.map_head != NULL)
    {
        gNdsPupupuGroundMapHeadReady = 1;
        gNdsPupupuGroundMapHeadOffset = 0x10f0u;
        gNdsPupupuGroundSetupMask |= 1u << 6;
    }

    ndsGRPupupuRecordMapGObj(gGRCommonStruct.pupupu.map_gobj[0], 1u << 0,
                             &gNdsPupupuGroundWhispyEyesGObjID);
    ndsGRPupupuRecordMapGObj(gGRCommonStruct.pupupu.map_gobj[1], 1u << 1,
                             &gNdsPupupuGroundWhispyMouthGObjID);
    ndsGRPupupuRecordMapGObj(gGRCommonStruct.pupupu.map_gobj[2], 1u << 2,
                             &gNdsPupupuGroundFlowersBackGObjID);
    ndsGRPupupuRecordMapGObj(gGRCommonStruct.pupupu.map_gobj[3], 1u << 3,
                             &gNdsPupupuGroundFlowersFrontGObjID);

    if (gNdsPupupuGroundMapGObjCount == 4u)
    {
        gNdsPupupuGroundSetupMask |= 1u << 7;
    }

    if ((gNdsPupupuGroundLayerDObjMask != 0u) ||
        (gNdsPupupuGroundMapGObjMask != 0u))
    {
        gNdsPupupuGroundSetupMask |= 1u << 8;
    }

    gNdsPupupuGroundParticleBankID =
        (u32)gGRCommonStruct.pupupu.particle_bank_id;
    gNdsPupupuGroundGObjCountAfter = (u32)gcGetGObjsActiveNum();
    gNdsPupupuGroundDObjCountAfter = sGCDrawsActiveNum;
    gNdsPupupuGroundMObjCountAfter = sGCMaterialsActive;
    gNdsPupupuGroundAObjCountAfter =
        (gNdsPupupuGroundLayerAnimMask != 0u) ? 1u : 0u;
    gNdsPupupuGroundProcessAttachCount =
        gNdsPupupuGroundGObjCountAfter -
        gNdsPupupuGroundGObjCountBefore;

    if (gGCCommonLinks[nGCCommonLinkIDGround] != NULL)
    {
        gNdsPupupuGroundRootGObjID =
            gGCCommonLinks[nGCCommonLinkIDGround]->id;
    }

    gNdsPupupuGroundDeferredMask |= 1u << 3;
    gNdsPupupuGroundDeferredMask |= 1u << 4;
    gNdsPupupuGroundGObjResult = NDS_PUPUPU_GROUND_GOBJ_PASS;

    if ((gNdsPupupuGroundSetupMask & 0x3ffu) == 0x3ffu)
    {
        gNdsPupupuGroundSetupResult = NDS_PUPUPU_GROUND_SETUP_PASS;
    }
}

/* THE PONDS FLOW IN THE DRAW (2026-12-25; from July on they stood still, since
 * every state of theirs was a texture of its own to mix and upload). The
 * stage's program holds their material scripts' loop (nds_stage_gx.h,
 * NDSStageGxFlow) and asks only for the frame they are at, so a tick counts that
 * and does not play them. Their layer holds nothing else that moves. */
#define NDS_PUPUPU_WATER_LOOP 216u  /* ticks: 104_StagePupupuFile2.c, 0x2540 and 0x2620 */
extern volatile u32 gNdsMObjTickMul;
static MObj *sNdsPupupuWater[2];
static u32 sNdsPupupuWaterFrame;

static void ndsGRPupupuWaterProcUpdate(GObj *ground_gobj)
{
    /* 0 on a batch's earlier ticks, like every material's. */
    const u32 ticks = gNdsMObjTickMul;

    (void)ground_gobj;
    if (ticks != 0u)
    {
        sNdsPupupuWaterFrame += ticks;
        if (sNdsPupupuWaterFrame >= NDS_PUPUPU_WATER_LOOP)
        {
            sNdsPupupuWaterFrame -= NDS_PUPUPU_WATER_LOOP;
        }
        sNdsPupupuWater[0]->anim_frame = (f32)sNdsPupupuWaterFrame;
        sNdsPupupuWater[1]->anim_frame = sNdsPupupuWater[0]->anim_frame;
    }
}

static void ndsGRPupupuFreezeSourceInitialWater(void)
{
    MObj *water[2] = { NULL, NULL };
    DObj *dobj;
    u32 count = 0u;
    u32 shape_mask = 0u;
    u32 i;

    if (gNdsRendererBattleStaticTextureEnabled == 0u)
    {
        gNdsPupupuWaterStillFreezeCount = 0u;
        gNdsPupupuWaterStillFreezeResult = FALSE;
        return;
    }

    for (dobj = DObjGetStruct(gGRCommonLayerGObjs[2]);
         dobj != NULL;
         dobj = gcGetTreeDObjNext(dobj))
    {
        MObj *mobj;

        for (mobj = dobj->mobj; mobj != NULL; mobj = mobj->next)
        {
            if ((mobj->sub.flags == 0x006bu) &&
                (mobj->aobj != NULL) &&
                (mobj->matanim_joint.event32 != NULL))
            {
                if (count < 2u)
                {
                    water[count] = mobj;
                }
                count++;
            }
        }
    }
    gNdsPupupuWaterStillFreezeCount = count;
    if (count != 2u)
    {
        gNdsPupupuWaterStillFreezeFailCount++;
        gNdsPupupuWaterStillFreezeResult = FALSE;
        return;
    }
    for (i = 0u; i < 2u; i++)
    {
        MObj *mobj = water[i];
        union { f32 f; u32 u; } lfrac = { mobj->lfrac };
        union { f32 f; u32 u; } trau = { mobj->sub.trau };
        union { f32 f; u32 u; } trav = { mobj->sub.trav };
        union { f32 f; u32 u; } scau = { mobj->sub.scau };
        union { f32 f; u32 u; } scav = { mobj->sub.scav };
        union { f32 f; u32 u; } scrollu = { mobj->sub.scrollu };
        union { f32 f; u32 u; } scrollv = { mobj->sub.scrollv };
        union { f32 f; u32 u; } palette = { mobj->palette_id };
        union { f32 f; u32 u; } anim_frame = { mobj->anim_frame };
        union { f32 f; u32 u; } anim_wait = { mobj->anim_wait };
        union { f32 f; u32 u; } anim_speed = { mobj->anim_speed };
        u32 shape = 0u;

        if ((mobj->sub.unk0C == 128u) && (mobj->sub.unk0E == 128u) &&
            (scau.u == 0x40000000u) && (scav.u == 0x40800000u))
        {
            shape = 1u;
        }
        else if ((mobj->sub.unk0C == 32u) && (mobj->sub.unk0E == 64u) &&
                 (scau.u == 0x3fa00000u) && (scav.u == 0x40000000u))
        {
            shape = 2u;
        }
        if ((shape == 0u) || ((shape_mask & shape) != 0u) ||
            (mobj->texture_id_curr != 0u) ||
            (mobj->texture_id_next != 1u) ||
            (lfrac.u != 0x3ee66666u) ||
            (((u32)(mobj->lfrac * 255.0F) & 0xffu) != 114u) ||
            (trau.u != 0x3bd844d0u) || (trav.u != 0u) ||
            (scrollu.u != 0x3bd844d0u) || (scrollv.u != 0u) ||
            (palette.u != 0u) || (anim_frame.u != 0u) ||
            (anim_wait.u != 0x41d80000u) ||
            (anim_speed.u != 0x3f800000u))
        {
            gNdsPupupuWaterStillFreezeFailCount++;
            gNdsPupupuWaterStillFreezeResult = FALSE;
            return;
        }
        shape_mask |= shape;
    }
    if (shape_mask != 3u)
    {
        gNdsPupupuWaterStillFreezeFailCount++;
        gNdsPupupuWaterStillFreezeResult = FALSE;
        return;
    }
    for (i = 0u; i < 2u; i++)
    {
        water[i]->anim_speed = 0.0F;
        sNdsPupupuWater[i] = water[i];
    }
    sNdsPupupuWaterFrame = 0u;
    if ((gGRCommonLayerGObjs[2]->gobjproc_head != NULL) &&
        (gGRCommonLayerGObjs[2]->gobjproc_head->exec.func == gcPlayAnimAll))
    {
        gGRCommonLayerGObjs[2]->gobjproc_head->exec.func = ndsGRPupupuWaterProcUpdate;
    }
    gNdsPupupuWaterStillFreezeResult = TRUE;
}

static u32 ndsGRPupupuMapGObjMask(void)
{
    u32 mask = 0;
    u32 i;

    for (i = 0; i < 4u; i++)
    {
        if (gGRCommonStruct.pupupu.map_gobj[i] != NULL)
        {
            mask |= 1u << i;
        }
    }
    return mask;
}

void ndsGRPupupuRunSafeUpdateProbe(void)
{
    u32 mask = 0;

    gNdsPupupuUpdateResult = 0;
    gNdsPupupuUpdateMask = 0;
    gNdsPupupuUpdateTickCount = 0;

    if ((gNdsPupupuGroundSetupResult == NDS_PUPUPU_GROUND_SETUP_PASS) &&
        ((gNdsPupupuGroundSetupMask & 0x3ffu) == 0x3ffu) &&
        (gSCManagerBattleState != NULL) &&
        (gSCManagerBattleState->gkind == nGRKindPupupu) &&
        (gMPCollisionGroundData != NULL) &&
        (gGRCommonStruct.pupupu.map_head != NULL) &&
        (ndsGRPupupuMapGObjMask() == 0xfu))
    {
        mask |= 1u << 0;
    }
    else
    {
        gNdsPupupuUpdateMask = mask;
        return;
    }

    gNdsPupupuUpdateGameStatusBefore =
        (u32)gSCManagerBattleState->game_status;
    gNdsPupupuUpdateMapGObjMaskBefore = ndsGRPupupuMapGObjMask();
    gNdsPupupuUpdateGObjCountBefore = (u32)gcGetGObjsActiveNum();

    gSCManagerBattleState->game_status = nSCBattleGameStatusGo;

    gGRCommonStruct.pupupu.whispy_status =
        nGRPupupuWhispyWindStatusSleep;
    gGRCommonStruct.pupupu.whispy_wind_wait = 2;
    gGRCommonStruct.pupupu.whispy_wind_duration = 0;
    gGRCommonStruct.pupupu.whispy_blink_wait = 3;
    gGRCommonStruct.pupupu.whispy_eyes_status = -1;
    gGRCommonStruct.pupupu.whispy_mouth_status = -1;
    gGRCommonStruct.pupupu.whispy_mouth_texture = -1;
    gGRCommonStruct.pupupu.whispy_eyes_texture = -1;
    gGRCommonStruct.pupupu.flowers_back_status =
        nGRPupupuFlowerStatusDefault;
    gGRCommonStruct.pupupu.flowers_front_status =
        nGRPupupuFlowerStatusDefault;
    gGRCommonStruct.pupupu.flowers_back_wait = 15;
    gGRCommonStruct.pupupu.flowers_front_wait = 22;

    gNdsPupupuUpdateWhispyStatusBefore =
        gGRCommonStruct.pupupu.whispy_status;
    gNdsPupupuUpdateWindWaitBefore =
        gGRCommonStruct.pupupu.whispy_wind_wait;
    gNdsPupupuUpdateBlinkWaitBefore =
        (u32)gGRCommonStruct.pupupu.whispy_blink_wait;
    gNdsPupupuUpdateFlowersBackStatusBefore =
        gGRCommonStruct.pupupu.flowers_back_status;
    gNdsPupupuUpdateFlowersFrontStatusBefore =
        gGRCommonStruct.pupupu.flowers_front_status;

    mask |= 1u << 1;

    grPupupuProcUpdate(gGRCommonStruct.pupupu.map_gobj[0]);
    NDS_DIAG(gNdsPupupuUpdateTickCount++);

    gNdsPupupuUpdateWhispyStatusAfterFirst =
        gGRCommonStruct.pupupu.whispy_status;
    gNdsPupupuUpdateWindWaitAfterFirst =
        gGRCommonStruct.pupupu.whispy_wind_wait;

    if (gGRCommonStruct.pupupu.whispy_status ==
        nGRPupupuWhispyWindStatusWait)
    {
        mask |= 1u << 2;
    }

    grPupupuProcUpdate(gGRCommonStruct.pupupu.map_gobj[0]);
    NDS_DIAG(gNdsPupupuUpdateTickCount++);

    gNdsPupupuUpdateWhispyStatusAfterFinal =
        gGRCommonStruct.pupupu.whispy_status;
    gNdsPupupuUpdateWindWaitAfterFinal =
        gGRCommonStruct.pupupu.whispy_wind_wait;
    gNdsPupupuUpdateBlinkWaitAfterFinal =
        (u32)gGRCommonStruct.pupupu.whispy_blink_wait;
    gNdsPupupuUpdateFlowersBackStatusAfterFinal =
        gGRCommonStruct.pupupu.flowers_back_status;
    gNdsPupupuUpdateFlowersFrontStatusAfterFinal =
        gGRCommonStruct.pupupu.flowers_front_status;
    gNdsPupupuUpdateMapGObjMaskAfter = ndsGRPupupuMapGObjMask();
    gNdsPupupuUpdateGObjCountAfter = (u32)gcGetGObjsActiveNum();
    gNdsPupupuUpdateGameStatusAfter =
        (u32)gSCManagerBattleState->game_status;

    if ((gGRCommonStruct.pupupu.whispy_status ==
         nGRPupupuWhispyWindStatusWait) &&
        (gGRCommonStruct.pupupu.whispy_wind_wait == 1u))
    {
        mask |= 1u << 3;
    }

    if (gNdsPupupuUpdateMapGObjMaskAfter == 0xfu)
    {
        mask |= 1u << 4;
    }

    if ((gNdsPupupuUpdateVelPushCount == 0u) &&
        (gNdsPupupuUpdateQuakeCount == 0u) &&
        (gNdsPupupuUpdateParticleScriptCount == 0u) &&
        (gNdsPupupuUpdateWindFGMCount == 0u) &&
        (gGRCommonStruct.pupupu.flowers_back_status ==
         nGRPupupuFlowerStatusDefault) &&
        (gGRCommonStruct.pupupu.flowers_front_status ==
         nGRPupupuFlowerStatusDefault))
    {
        mask |= 1u << 5;
    }

    if (gNdsPupupuUpdateGObjCountAfter ==
        gNdsPupupuUpdateGObjCountBefore)
    {
        mask |= 1u << 6;
    }

    if ((gSCManagerSceneData.scene_curr == nSCKindVSBattle) &&
        (gSCManagerSceneData.scene_prev == nSCKindMaps))
    {
        mask |= 1u << 7;
    }

    gNdsPupupuUpdateMask = mask;
    if ((mask & 0xffu) == 0xffu)
    {
        gNdsPupupuUpdateResult = NDS_PUPUPU_UPDATE_PASS;
    }
}

void grCommonSetupInitAll(void)
{
    if ((gSCManagerBattleState != NULL) &&
        (gSCManagerBattleState->gkind == nGRKindPupupu) &&
        (gMPCollisionGroundData != NULL) &&
        (gNdsSCVSBattleStageGroundDataReady != 0u))
    {
        /* Scene-scoped particle transforms, cleared per entry.
         *
         * grPupupuInitAll (grpupupu.c:663) initialises map_head, all four
         * map_gobj slots, every scalar status/wait field and particle_bank_id --
         * but NOT leaves_xf or dust_xf. Those are assigned at grpupupu.c:246
         * and :506 and read back by grPupupuWhispyUpdateBlow (:333) and
         * grPupupuFlowersFrontLoopEnd (:533), which guard on `!= NULL` and then
         * dereference `->generator_id`. Both are per-frame update functions, so
         * a second entry reads them DURING the match, not at teardown.
         *
         * On the DS the whole stage is linked permanently rather than living in
         * an overlay, so a field the original could leave alone between scenes
         * now survives into the next one -- pointing into a taskman heap that
         * has since been rewound. Nulling here is before ndsBaseGRCommonSetupInitAll
         * builds the ground, so it is ahead of every reader.
         *
         * Inert today only because NDS_PARTICLE_RUNTIME=0 makes the
         * constructor a stub returning NULL, so the guard skips and nothing is
         * dereferenced. It arms itself the moment that flag goes to 1, which is
         * the first thing R2-07 clause 2 does -- so this is a precondition of
         * that work, not a bug to find after it. */
        gGRCommonStruct.pupupu.leaves_xf = NULL;
        gGRCommonStruct.pupupu.dust_xf = NULL;

        ndsGRPupupuRecordBefore();
        ndsBaseGRCommonSetupInitAll();
        ndsGRPupupuFreezeSourceInitialWater();
        ndsGRPupupuRecordAfter();
        return;
    }

#if NDS_STAGE_YOSTER
    /* P2-4 first stage. Same admission shape as Pupupu: Yoster enters the
     * original common setup (whose dispatch reaches grYosterMakeGround in
     * battleship_gryoster_ground.c) only on its own gkind with resolved
     * collision ground data. Flag off, this arm does not exist and the
     * Pupupu-only behaviour above is byte-for-byte the old path. */
    if ((gSCManagerBattleState != NULL) &&
        (gSCManagerBattleState->gkind == nGRKindYoster) &&
        (gMPCollisionGroundData != NULL) &&
        (gNdsSCVSBattleStageGroundDataReady != 0u))
    {
        ndsGRYosterSetupInitAll();
        return;
    }
#endif

#if NDS_STAGE_CASTLE
    /* P2-4 stage 2. Same admission shape as Pupupu and Yoster: Castle enters
     * the original common setup (whose dispatch reaches grCastleMakeGround in
     * battleship_grcastle_ground.c) only on its own gkind with resolved
     * collision ground data. Flag off, this arm does not exist. */
    if ((gSCManagerBattleState != NULL) &&
        (gSCManagerBattleState->gkind == nGRKindCastle) &&
        (gMPCollisionGroundData != NULL) &&
        (gNdsSCVSBattleStageGroundDataReady != 0u))
    {
        ndsGRCastleSetupInitAll();
        return;
    }
#endif

#if NDS_STAGE_JUNGLE
    /* P2-4 stage 3. Same admission shape as the three above; the dispatch
     * reaches grJungleMakeGround in battleship_grjungle_ground.c. */
    if ((gSCManagerBattleState != NULL) &&
        (gSCManagerBattleState->gkind == nGRKindJungle) &&
        (gMPCollisionGroundData != NULL) &&
        (gNdsSCVSBattleStageGroundDataReady != 0u))
    {
        ndsGRJungleSetupInitAll();
        return;
    }
#endif

#if NDS_STAGE_ZEBES
    /* P2-4 stage 4. Same admission shape; the dispatch reaches
     * grZebesMakeGround in battleship_grzebes_ground.c. */
    if ((gSCManagerBattleState != NULL) &&
        (gSCManagerBattleState->gkind == nGRKindZebes) &&
        (gMPCollisionGroundData != NULL) &&
        (gNdsSCVSBattleStageGroundDataReady != 0u))
    {
        ndsGRZebesSetupInitAll();
        return;
    }
#endif

#if NDS_STAGE_HYRULE
    /* P2-4 stage 5. Hazard validation belongs inside grHyruleMakeGround: an
     * invalid tornado table must not suppress the common geometry, yakumono,
     * item-appear and effect-appear setup that surrounds grMainSetupMakeGround. */
    if ((gSCManagerBattleState != NULL) &&
        (gSCManagerBattleState->gkind == nGRKindHyrule) &&
        (gMPCollisionGroundData != NULL) &&
        (gNdsSCVSBattleStageGroundDataReady != 0u))
    {
        ndsGRHyruleSetupInitAll();
        return;
    }
#endif

#if NDS_STAGE_YAMABUKI
    /* P2-4 stage 6. Same admission shape as the five above. */
    if ((gSCManagerBattleState != NULL) &&
        (gSCManagerBattleState->gkind == nGRKindYamabuki) &&
        (gMPCollisionGroundData != NULL) &&
        (gNdsSCVSBattleStageGroundDataReady != 0u))
    {
        ndsGRYamabukiSetupInitAll();
        return;
    }
#endif

#if NDS_STAGE_INISHIE
    /* P2-4 stage 7. The POW table is validated inside grInishieMakeGround so
     * a bad optional hazard cannot suppress the stage's common setup, scales
     * or Piranha Plants. */
    if ((gSCManagerBattleState != NULL) &&
        (gSCManagerBattleState->gkind == nGRKindInishie) &&
        (gMPCollisionGroundData != NULL) &&
        (gNdsSCVSBattleStageGroundDataReady != 0u))
    {
        ndsGRInishieSetupInitAll();
        return;
    }
#endif

#if NDS_STAGE_SECTOR
    /* P2-4 stage 8. Same admission shape as the seven above. */
    if ((gSCManagerBattleState != NULL) &&
        (gSCManagerBattleState->gkind == nGRKindSector) &&
        (gMPCollisionGroundData != NULL) &&
        (gNdsSCVSBattleStageGroundDataReady != 0u))
    {
        ndsGRSectorSetupInitAll();
        return;
    }
#endif

#if NDS_P5
    /* P5: a Remix stage is set up as the 1P arenas below are -- the source's
     * common setup builds its four layers and yakumono, its ground dispatch
     * makes nothing for it (the bonus bounds above), and it makes the item
     * and effect appear actors. */
    if ((gSCManagerBattleState != NULL) &&
        (ndsP5StageIsRemix((u32)gSCManagerBattleState->gkind) != FALSE) &&
        (gMPCollisionGroundData != NULL) &&
        (gNdsSCVSBattleStageGroundDataReady != 0u))
    {
        ndsBaseGRCommonSetupInitAll();
        return;
    }
#endif

#if NDS_1P_GAME
    /* The 1P-only grounds (small Yoshi's Island, Meta Crystal, Duel Zone,
     * Race to the Finish, Final Destination and the 24 bonus boards) have no
     * stage TU of their own: the original common setup builds their four
     * geometry layers and yakumono, its grMainSetupMakeGround dispatch
     * (grmainsetup.c:31-50) reaches the bonus constructors or nothing, and it
     * makes the item and effect appear actors. Without this arm they fell to
     * the compatibility setup below, which builds none of that: no stage
     * geometry drew, no target or platform existed (so the stage clear read
     * a never-written target count) and no item ever appeared. */
    if ((gSCManagerBattleState != NULL) &&
        ((gSCManagerBattleState->gkind == nGRKindYosterSmall) ||
         (gSCManagerBattleState->gkind == nGRKindMetal) ||
         (gSCManagerBattleState->gkind == nGRKindZako) ||
         (gSCManagerBattleState->gkind == nGRKindBonus3) ||
         (gSCManagerBattleState->gkind == nGRKindLast) ||
         (ndsGrBonusClass(gSCManagerBattleState->gkind) != 0u)) &&
        (gMPCollisionGroundData != NULL) &&
        (gNdsSCVSBattleStageGroundDataReady != 0u))
    {
        ndsBaseGRCommonSetupInitAll();
        return;
    }
#endif

    ndsGRCompatibilityNonPupupuSetup();
}

static GObj *ndsGRNonPupupuGroundStub(void)
{
    return NULL;
}

#if !NDS_STAGE_CASTLE
/* P2-4: the real grCastleMakeGround lives in battleship_grcastle_ground.c
 * when the flag is on; the stub below only exists while it is off. */
GObj *grCastleMakeGround(void) { return ndsGRNonPupupuGroundStub(); }
#endif
#if !NDS_STAGE_SECTOR
GObj *grSectorMakeGround(void) { return ndsGRNonPupupuGroundStub(); }
#endif
#if !NDS_STAGE_JUNGLE
/* P2-4: the real grJungleMakeGround lives in battleship_grjungle_ground.c
 * when the flag is on; the stub below only exists while it is off. */
GObj *grJungleMakeGround(void) { return ndsGRNonPupupuGroundStub(); }
#endif
#if !NDS_STAGE_ZEBES
GObj *grZebesMakeGround(void) { return ndsGRNonPupupuGroundStub(); }
#endif
#if !NDS_STAGE_HYRULE
GObj *grHyruleMakeGround(void) { return ndsGRNonPupupuGroundStub(); }
#endif
#if !NDS_STAGE_YOSTER
/* P2-4: the real grYosterMakeGround lives in battleship_gryoster_ground.c
 * when the flag is on; the stub below only exists while it is off. */
GObj *grYosterMakeGround(void) { return ndsGRNonPupupuGroundStub(); }
#endif
#if !NDS_STAGE_YAMABUKI
GObj *grYamabukiMakeGround(void) { return ndsGRNonPupupuGroundStub(); }
#endif
#if !NDS_STAGE_INISHIE
GObj *grInishieMakeGround(void) { return ndsGRNonPupupuGroundStub(); }
#endif
#if !NDS_1P_GAME
/* P2-6 step 6 (Race last): the real grBonus3MakeGround lives in
 * battleship_grbonus3.c when the flag is on; the stub below only exists
 * while it is off, so the strong definition owns the name. Prototype at the
 * top of this file stays ungated (the P2-4 per-stage pattern). */
GObj *grBonus3MakeGround(void) { return ndsGRNonPupupuGroundStub(); }
#endif

/* Stand-ins for the flag-off build only: battleship_sc1pbonusstage.c owns
 * both names when NDS_1P_GAME is 1 (P2-6 step 5). */
#if !NDS_1P_GAME
void sc1PBonusStageInitBonus2(void)
{
}

void sc1PBonusStageMakeBonus1Ground(void)
{
}
#endif
