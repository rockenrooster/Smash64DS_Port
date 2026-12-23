/* A sword trail's joint without its float walk (src/port/nds_hurtbox_reject.c). */

#ifndef SSB64_NDS_FT_TRAIL_H
#define SSB64_NDS_FT_TRAIL_H

#include <ft/fighter.h>
#include <nds/nds_ft_pose.h>

/* A trail is drawn, nothing else, and its two points want no more than the
 * fixed-point world of the sword's joint. The source takes them out of the float
 * walk (func_ovl2_800EDBA4), 19K ticks in every tick of a swing, and that walk
 * leaves the joints above the sword marked, so that what asks for one of them
 * before the fighter moves again starts from its floats: the last bits of a
 * hand's place, and a hit within a thousandth of a unit, hang on it. So the walk
 * is owed: made, on the joints as they stood, when something is about to look
 * (ndsFtPoseLook and ndsFtPoseLookJoint are where that is said), or void when
 * the fighter's joints are all marked afresh, as they are at his next motion
 * step. `gNdsFtPoseOwed` counts it from this bit up. */
#define NDS_FT_TRAIL_OWED 8u

/* func_ovl2_800EDBA4 for a trail: the joint's mtx_translate is written. */
void ndsFtTrailWalk(DObj *joint);

void ndsFtTrailSettle(const GObj *gobj);
void ndsFtTrailDrop(const GObj *gobj);

void ndsFtTrailClears(const DObj *joint, sb32 all);

/* The marks from `joint` down are about to be cleared, `all`: with those of the
 * joints' own matrices. */
static inline void ndsFtTrailMoves(const DObj *joint, sb32 all)
{
    if ((gNdsFtPoseOwed >> NDS_FT_TRAIL_OWED) != 0u)
    {
        ndsFtTrailClears(joint, all);
    }
}

#endif /* SSB64_NDS_FT_TRAIL_H */
