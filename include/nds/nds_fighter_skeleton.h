/* The bones that an electric hit shows for a few ticks (colanim.skeleton_id).
 *
 * The hit's script goes by the fighter alone, as on the N64: it makes the sparks,
 * and those draw random numbers, so every console of a match must run the same
 * one (ftParamCheckSetSkeletonColAnimID). What is loaded may differ from console
 * to console, and only the drawing goes by that. */
#ifndef NDS_FIGHTER_SKELETON_H
#define NDS_FIGHTER_SKELETON_H

#include <ft/fighter.h>

/* A battle is prepared, its large allocations are made: the bones of its
 * fighters load, each only where the match has the room. */
void ndsFTManagerPrepareSkeletons(void);
sb32 ndsFTManagerSkeletonLoaded(const FTStruct *fp);

/* What the drawing takes for colanim.skeleton_id: without the bones 0, the body. */
static inline u32 ndsFighterSkeletonShown(const FTStruct *fp)
{
    const u32 id = (u32)(u8)fp->colanim.skeleton_id;

    return ((id != 0u) && (ndsFTManagerSkeletonLoaded(fp) != FALSE)) ? id : 0u;
}

#endif
