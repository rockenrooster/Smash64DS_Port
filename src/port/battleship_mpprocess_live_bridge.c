/*
 * Public ABI bridge for the renamed BattleShip mp/mpprocess.c TU.
 *
 * Forwarding wrappers. The tests first ask what is near the object
 * (reloc_backend_mp_near.c) and answer for the source test when it would have
 * found nothing, having made the writes it makes on that path. Two are ported
 * whole: the AdjNew wall tests, which skip sweep by sweep, and
 * mpProcessUpdateMain, whose steps bracket those questions and which picks the
 * stack it runs on. The source import owns the rest of collision behavior.
 */
#include <nds/nds_fcmp.h>
#include <nds/nds_mp_step.h>
#include <nds/nds_mpprocess_source.h>
#include <port/coroutine.h>

void mpProcessSetCollProjectFloorID(MPCollData *coll_data)
{
    ndsBaseMPProcessSetCollProjectFloorID(coll_data);
}

void mpProcessResetMultiWallCount(void)
{
    ndsBaseMPProcessResetMultiWallCount();
}

void mpProcessSetMultiWallLineID(s32 line_id)
{
    ndsBaseMPProcessSetMultiWallLineID(line_id);
}

sb32 mpProcessCheckTestLWallCollision(MPCollData *coll_data)
{
    if (ndsMPNear(coll_data, NDS_MP_NEAR_WALLS) & NDS_MP_NEAR_LWALL)
    {
        return ndsBaseMPProcessCheckTestLWallCollision(coll_data);
    }
    ndsBaseMPProcessResetMultiWallCount();
    return FALSE;
}

void mpProcessRunLWallCollision(MPCollData *coll_data)
{
    ndsBaseMPProcessRunLWallCollision(coll_data);
}

sb32 mpProcessCheckTestRWallCollision(MPCollData *coll_data)
{
    if (ndsMPNear(coll_data, NDS_MP_NEAR_WALLS) & NDS_MP_NEAR_RWALL)
    {
        return ndsBaseMPProcessCheckTestRWallCollision(coll_data);
    }
    ndsBaseMPProcessResetMultiWallCount();
    return FALSE;
}

void mpProcessRunRWallCollision(MPCollData *coll_data)
{
    ndsBaseMPProcessRunRWallCollision(coll_data);
}

sb32 mpProcessCheckTestFloorCollisionNew(MPCollData *coll_data)
{
    return ndsBaseMPProcessCheckTestFloorCollisionNew(coll_data);
}

sb32 mpProcessCheckTestFloorCollision(MPCollData *coll_data, s32 line_id)
{
    /* A sweep that meets only `line_id` finds nothing here. What it writes to
     * line_coll_dist then has no reader: each reads its own sweep's. */
    return (ndsMPNearOtherFloor(coll_data, line_id) != FALSE) ?
        ndsBaseMPProcessCheckTestFloorCollision(coll_data, line_id) : FALSE;
}

sb32 mpProcessCheckTestLCliffCollision(MPCollData *coll_data)
{
    return ((*coll_data->p_lr == +1) &&
            (ndsMPNear(coll_data, NDS_MP_NEAR_CLIFF) & NDS_MP_NEAR_CLIFF)) ?
        ndsBaseMPProcessCheckTestLCliffCollision(coll_data) : FALSE;
}

sb32 mpProcessCheckTestRCliffCollision(MPCollData *coll_data)
{
    return ((*coll_data->p_lr == -1) &&
            (ndsMPNear(coll_data, NDS_MP_NEAR_CLIFF) & NDS_MP_NEAR_CLIFF)) ?
        ndsBaseMPProcessCheckTestRCliffCollision(coll_data) : FALSE;
}

sb32 mpProcessCheckTestLWallCollisionAdjNew(MPCollData *coll_data)
{
    return ndsMPProcessCheckTestWallCollisionAdjNew(coll_data,
                                                    nMPLineKindLWall);
}

void mpProcessRunLWallCollisionAdjNew(MPCollData *coll_data)
{
    ndsBaseMPProcessRunLWallCollisionAdjNew(coll_data);
}

sb32 mpProcessCheckTestRWallCollisionAdjNew(MPCollData *coll_data)
{
    return ndsMPProcessCheckTestWallCollisionAdjNew(coll_data,
                                                    nMPLineKindRWall);
}

void mpProcessRunRWallCollisionAdjNew(MPCollData *coll_data)
{
    ndsBaseMPProcessRunRWallCollisionAdjNew(coll_data);
}

void mpProcessSetLandingFloor(MPCollData *coll_data)
{
    ndsBaseMPProcessSetLandingFloor(coll_data);
}

void mpProcessSetCollideFloor(MPCollData *coll_data)
{
    ndsBaseMPProcessSetCollideFloor(coll_data);
}

sb32 mpProcessCheckTestCeilCollisionAdjNew(MPCollData *coll_data)
{
    if (((coll_data->mask_unk & (MAP_FLAG_LWALL | MAP_FLAG_RWALL)) == 0u) &&
        ((ndsMPNear(coll_data, NDS_MP_NEAR_CEILS) & NDS_MP_NEAR_CEIL) == 0u))
    {
        coll_data->mask_stat &= ~MAP_FLAG_CEIL;
        return FALSE;
    }
    return ndsBaseMPProcessCheckTestCeilCollisionAdjNew(coll_data);
}

void mpProcessRunCeilCollisionAdjNew(MPCollData *coll_data)
{
    ndsBaseMPProcessRunCeilCollisionAdjNew(coll_data);
}

void mpProcessRunCeilEdgeAdjust(MPCollData *coll_data)
{
    ndsBaseMPProcessRunCeilEdgeAdjust(coll_data);
}

sb32 mpProcessCheckTestFloorCollisionAdjNew(
    MPCollData *coll_data, sb32 (*proc_map)(GObj *), GObj *gobj)
{
    if (((coll_data->mask_unk & (MAP_FLAG_LWALL | MAP_FLAG_RWALL)) == 0u) &&
        ((ndsMPNear(coll_data, NDS_MP_NEAR_FLOORS) & NDS_MP_NEAR_FLOOR) == 0u))
    {
        coll_data->mask_stat &= ~MAP_FLAG_FLOOR;
        return FALSE;
    }
    return ndsBaseMPProcessCheckTestFloorCollisionAdjNew(
        coll_data, proc_map, gobj);
}

sb32 mpProcessRunFloorCollisionAdjNewNULL(MPCollData *coll_data)
{
    return mpProcessCheckTestFloorCollisionAdjNew(coll_data, NULL, NULL);
}

sb32 mpProcessCheckFloorEdgeCollisionL(MPCollData *coll_data)
{
    return ndsBaseMPProcessCheckFloorEdgeCollisionL(coll_data);
}

void mpProcessFloorEdgeLAdjust(MPCollData *coll_data)
{
    ndsBaseMPProcessFloorEdgeLAdjust(coll_data);
}

sb32 mpProcessCheckFloorEdgeCollisionR(MPCollData *coll_data)
{
    return ndsBaseMPProcessCheckFloorEdgeCollisionR(coll_data);
}

void mpProcessFloorEdgeRAdjust(MPCollData *coll_data)
{
    ndsBaseMPProcessFloorEdgeRAdjust(coll_data);
}

void mpProcessRunFloorEdgeAdjust(MPCollData *coll_data)
{
    if (ndsMPNear(coll_data, NDS_MP_NEAR_WALLS) & NDS_MP_NEAR_WALLS)
    {
        ndsBaseMPProcessRunFloorEdgeAdjust(coll_data);
    }
}

/* The map-collision step runs on the DTCM hot stack (port/coroutine.h). Its
 * geometry and collision callbacks set flags and positions only; status changes,
 * motion loads and every other I/O happen after it returns, in the caller's
 * proc_map. */
typedef struct NDSMPProcessUpdateCall
{
    MPCollData *coll_data;
    sb32 (*proc_coll)(MPCollData *, GObj *, u32);
    GObj *gobj;
    u32 flags;
} NDSMPProcessUpdateCall;

/* v + 0.0F: v itself, -0 becoming +0. */
static inline f32 ndsMPAddStill(f32 v)
{
    return (ndsFcmpBits(v) == 0x80000000u) ? 0.0F : v;
}

/* v += speed + push, the stage's share of a move: nearly always nothing. */
static inline f32 ndsMPAddStageSpeed(f32 v, f32 speed, f32 push)
{
    return ((ndsFcmpBits(speed) | ndsFcmpBits(push)) == 0u) ?
        ndsMPAddStill(v) : (v + (speed + push));
}

/* mpprocess.c:402 mpProcessUpdateMain. */
static unsigned int ndsMPProcessUpdateMainOnHotStack(void *arg)
{
    const NDSMPProcessUpdateCall *call = arg;
    MPCollData *coll_data = call->coll_data;
    Vec3f *translate = coll_data->p_translate;
    Vec3f *pos_prev = &coll_data->pos_prev;
    Vec3f add = coll_data->pos_diff;
    s32 update_count = 1;
    sb32 result = FALSE;
    s32 i;
    f32 diff_x = __builtin_fabsf(translate->x - pos_prev->x);
    f32 diff_y = __builtin_fabsf(translate->y - pos_prev->y);

    /* Up to ten steps a tic, 250 units each. */
    if (NDS_FCMP_GT_C(diff_x, 250.0F) || NDS_FCMP_GT_C(diff_y, 250.0F))
    {
        update_count = (s32)((NDS_FCMP_GT(diff_x, diff_y) ? diff_x : diff_y) /
                             250.0F);
        update_count++;
        add.x /= update_count;
        add.y /= update_count;
        add.z /= update_count;
    }
    *translate = *pos_prev;
    for (i = 0; (i < update_count) && (coll_data->is_coll_end == FALSE); i++)
    {
        *pos_prev = *translate;
        if (i == 0)
        {
            translate->x = ndsMPAddStageSpeed(translate->x,
                coll_data->vel_speed.x, coll_data->vel_push.x);
            translate->y = ndsMPAddStageSpeed(translate->y,
                coll_data->vel_speed.y, coll_data->vel_push.y);
            translate->z = ndsMPAddStageSpeed(translate->z,
                coll_data->vel_speed.z, coll_data->vel_push.z);
        }
        translate->x += add.x;
        translate->y += add.y;
        translate->z += add.z;
        ndsMPNearStep(TRUE);
        result = call->proc_coll(coll_data, call->gobj, call->flags);
    }
    ndsMPNearStep(FALSE);
    coll_data->update_tic = gMPCollisionUpdateTic;
    return (unsigned int)result;
}

sb32 mpProcessUpdateMain(
    MPCollData *coll_data,
    sb32 (*proc_coll)(MPCollData *, GObj *, u32),
    GObj *gobj,
    u32 flags)
{
    NDSMPProcessUpdateCall call = { coll_data, proc_coll, gobj, flags };

    return (sb32)ndsDtcmHotStackRun(ndsMPProcessUpdateMainOnHotStack, &call);
}

/* A STEP THAT MEETS NOTHING (2026-12-24). Five map steps are the four AdjNew tests in
 * a row, left wall, right wall, ceiling and floor, and what follows from a yes:
 * wpMapProcAll, wpMapProcAllCheckFloor and wpMapProcAllCheckCollEnd (wp/wpmap.c),
 * itMapProcAllCheckCollEnd and itMapProcAllCheckCollisionFlag (it/itmap.c). With no
 * line near its way all four say no, and what is left of mpProcessUpdateMain is the
 * move and these writes; the last of the five answers by its flags, which the others
 * have none of. In the owner's match a Fire Flower's flame asked six questions and had
 * Sector Z's floor swept three times in each of its thirty ticks, 7.7K ticks each time,
 * and met nothing. */
sb32 ndsMPProcessUpdateFree(MPCollData *coll_data,
                            sb32 (*proc_coll)(MPCollData *, GObj *, u32),
                            GObj *gobj, u32 flags)
{
    const Vec3f *pos_prev = &coll_data->pos_prev;
    Vec3f to;

    to.x = ndsMPAddStageSpeed(pos_prev->x, coll_data->vel_speed.x,
                              coll_data->vel_push.x) + coll_data->pos_diff.x;
    to.y = ndsMPAddStageSpeed(pos_prev->y, coll_data->vel_speed.y,
                              coll_data->vel_push.y) + coll_data->pos_diff.y;
    to.z = ndsMPAddStageSpeed(pos_prev->z, coll_data->vel_speed.z,
                              coll_data->vel_push.z) + coll_data->pos_diff.z;
    if ((coll_data->is_coll_end != FALSE) ||
        (ndsMPNearStepAny(coll_data, &to) != FALSE))
    {
        return mpProcessUpdateMain(coll_data, proc_coll, gobj, flags);
    }
    *coll_data->p_translate = to;
    coll_data->mask_unk &= ~(MAP_FLAG_LWALL | MAP_FLAG_RWALL);
    coll_data->mask_stat &= ~(MAP_FLAG_LWALL | MAP_FLAG_RWALL | MAP_FLAG_CEIL |
                              MAP_FLAG_FLOOR);
    ndsBaseMPProcessResetMultiWallCount();
    coll_data->update_tic = gMPCollisionUpdateTic;
    return ((coll_data->mask_curr & flags) != 0u) ? TRUE : FALSE;
}
