/*
 * P2-3 Kirby. Inhale's VICTIM side.
 *
 * `nFTCommonStatusCaptureKirby`, `nFTCommonStatusCaptureWaitKirby`,
 * `nFTCommonStatusThrownKirbyStar` and `nFTCommonStatusThrownCopyStar` are
 * COMMON statuses, so the fighter in them is whoever Kirby inhaled, running
 * common callbacks the shared status table already names (inactive stubs
 * until this TU is built). Same shape as battleship_ftcommon_captureyoshi.c.
 * The grabber half is battleship_kirby.c (ftkirbyspecialn.c).
 */
#include <common.h>
#include <ef/effect.h>
#include <ft/fighter.h>
#include <ft/ftstatus_callbacks.h>
#include <gm/gmsound.h>
#include <gr/ground.h>
#include <it/item.h>
#include <macros.h>
#include <mp/map.h>
#include <sys/audio.h>
#include <nds/nds_ft_pose.h>
#include <nds/nds_p4_contents.h>
#include <nds/nds_p4.h>

#ifndef DObjGetStruct
#define DObjGetStruct(gobj) ((DObj *)((gobj)->obj))
#endif

/* BattleShip ftcommon.h:277-289. */
#define FTCOMMON_CAPTUREKIRBY_WIGGLE_STICK_RANGE_MIN 53
#define FTCOMMON_CAPTUREKIRBY_WIGGLE_BUFFER_TICS_MAX 4
#define FTCOMMON_CAPTUREKIRBY_MAGNITUDE_MAX 220.0F
#define FTCOMMON_CAPTUREKIRBY_MAGNITUDE_MUL 0.45F
#define FTCOMMON_CAPTUREKIRBY_MAGNITUDE_ADD 0.55F
#define FTCOMMON_CAPTUREKIRBY_DIST_X_MIN 28.0F
#define FTCOMMON_CAPTUREKIRBY_DIST_Y_MIN 36.0F
#define FTCOMMON_CAPTUREKIRBY_WIGGLE_VEL 20.0F
#define FTCOMMON_THROWNKIRBYSTAR_BREAKOUT_INPUTS_MIN 3
#define FTCOMMON_THROWNKIRBYSTAR_DECELERATE 4.0F
#define FTCOMMON_THROWNKIRBYSTAR_RELEASE_VEL_X 22.0F
#define FTCOMMON_THROWNKIRBYSTAR_RELEASE_VEL_Y 70.0F

#include "battleship_kirby_common.h"

/* Source declarations kept narrow at the port ABI seam. */
void ftCommonCaptureKirbyProcPhysics(GObj *fighter_gobj);
void ftCommonCaptureWaitKirbyProcInterrupt(GObj *fighter_gobj);
void ftCommonCaptureWaitKirbyProcMap(GObj *fighter_gobj);
void ftCommonThrownKirbyStarProcUpdate(GObj *fighter_gobj);
void ftCommonThrownKirbyStarProcPhysics(GObj *fighter_gobj);
void ftCommonThrownKirbyStarProcStatus(GObj *fighter_gobj);
void ftCommonThrownCopyStarProcUpdate(GObj *fighter_gobj);
void ftCommonThrownCopyStarProcPhysics(GObj *fighter_gobj);
void ftCommonThrownCopyStarProcStatus(GObj *fighter_gobj);
void ftCommonCaptureWaitProcMap(GObj *fighter_gobj);
void ftCommonCaptureWaitSetStatus(GObj *fighter_gobj);
void mpCollisionGetFloorEdgeL(s32 line_id, Vec3f *object_pos);
void mpCollisionGetFloorEdgeR(s32 line_id, Vec3f *object_pos);

/* BattleShip fttypes.h:532-538, the same local mirror
 * battleship_ftcommon_catch.c keeps; the two knockback helpers are that TU's
 * base-named imports of ftcommoncapture.c. */
typedef struct NDSFTThrowReleaseDesc
{
    s32 angle;
    s32 knockback_scale;
    s32 knockback_weight;
    s32 knockback_base;
} FTThrowReleaseDesc;
void ndsBaseFTCommonCaptureApplyCatchKnockback(GObj *fighter_gobj,
                                               FTThrowReleaseDesc *throw_release);
void ndsBaseFTCommonCaptureApplyCaptureKnockback(GObj *fighter_gobj,
                                                 FTThrowReleaseDesc *throw_release);
#define ftCommonCaptureApplyCatchKnockback ndsBaseFTCommonCaptureApplyCatchKnockback
#define ftCommonCaptureApplyCaptureKnockback ndsBaseFTCommonCaptureApplyCaptureKnockback

/* P4: a content holding the victim sets its own breakout wait (Dedede's
 * custom_initial_absorbed_timer_ in ftCommonCaptureWaitKirbySetStatus), and
 * the star's damage reads the port's copy of Kirby's copy table, his file or
 * not in the match. */
#define ftCommonCaptureTrappedInitBreakoutVars(fp_, wait_) \
    ftCommonCaptureTrappedInitBreakoutVars((fp_), ndsP4KirbyCaptureWait((fp_), (wait_)))
#define gFTDataKirbyMainMotion ndsP4KirbyCopyFile()
/* S8: a Kirby another swallows loses his copy, and a content's power with
 * it (the only call here is that loss). */
#define ftKirbySpecialNInitPassiveVars(fp_) \
    (ndsP4KirbyLoseCopy(fp_), ftKirbySpecialNInitPassiveVars(fp_))
/* Both scale the hip: it is posed first (nds_ft_pose.h). The definitions (first
 * token GObj) are the bases. */
void ndsBaseFTCommonThrownCommonStarUpdatePhysics(GObj *fighter_gobj,
                                                  f32 decelerate);
#define ftCommonThrownCommonStarUpdatePhysics(first, value) \
    NDS_KIRBY_STAR_##first, value)
#define NDS_KIRBY_STAR_GObj ndsBaseFTCommonThrownCommonStarUpdatePhysics(GObj
#define NDS_KIRBY_STAR_fighter_gobj \
    (ftCommonThrownCommonStarUpdatePhysics)(fighter_gobj
static void ndsKirbyCaptureMag(GObj *fighter_gobj, Vec3f *dist);
#define ftCommonCaptureKirbyUpdatePositionsMag(first, value) \
    NDS_KIRBY_MAG_##first, value)
#define NDS_KIRBY_MAG_GObj ndsBaseFTCommonCaptureKirbyUpdatePositionsMag(GObj
#define NDS_KIRBY_MAG_fighter_gobj ndsKirbyCaptureMag(fighter_gobj
#include "../../decomp/BattleShip-main/decomp/src/ft/ftcommon/ftcommoncapturekirby.c"
#undef ftCommonThrownCommonStarUpdatePhysics
#undef ftCommonCaptureKirbyUpdatePositionsMag

void ftCommonThrownCommonStarUpdatePhysics(GObj *fighter_gobj, f32 decelerate)
{
    ndsFtPoseLook(fighter_gobj);
    ndsBaseFTCommonThrownCommonStarUpdatePhysics(fighter_gobj, decelerate);
}

static void ndsKirbyCaptureMag(GObj *fighter_gobj, Vec3f *dist)
{
    ndsFtPoseLook(fighter_gobj);
    ndsBaseFTCommonCaptureKirbyUpdatePositionsMag(fighter_gobj, dist);
}
#undef ftCommonCaptureTrappedInitBreakoutVars
#undef gFTDataKirbyMainMotion
#undef ftKirbySpecialNInitPassiveVars
/* P4: as battleship_ftcommon_catch.c's copy (yoshi_grab_fix_2). */
#define nFTKindYoshi NDS_P4_PARENT_KIND(capture_fp, nFTKindYoshi)
#include "../../decomp/BattleShip-main/decomp/src/ft/ftcommon/ftcommoncapturewait.c"
#undef nFTKindYoshi
