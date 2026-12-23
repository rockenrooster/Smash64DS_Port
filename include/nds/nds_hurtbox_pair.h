/* The hit searches' shortcut past the hurtbox test. */

#ifndef SSB64_NDS_HURTBOX_PAIR_H
#define SSB64_NDS_HURTBOX_PAIR_H

#include <ft/fighter.h>

/* The attack last held against a fighter's hurtboxes, and those it certainly
 * misses (src/port/nds_hurtbox_reject.c). A search tries one attack on all
 * eleven in a row: the first try works the verdicts out, and the others need
 * their bit, not the five calls it took to read it. They stand for one
 * ftMainProcSearchHitAll, which moves no pose and no attack; it moves
 * gNdsHbSearch on. */
typedef struct NDSHbPair
{
    const Vec3f *attack;            /* its pos_curr */
    const FTDamageColl *colls;      /* the fighter's damage_colls */
    u32 search;                     /* gNdsHbSearch when they were worked out */
    u32 missed;
} NDSHbPair;

extern NDSHbPair gNdsHbPair;
extern u32 gNdsHbSearch;

/* A joint of this fighter was made, taken off or hung elsewhere, or a hurtbox of
 * its was given another joint, offset or size. */
void ndsHbFighterChanged(const FTStruct *fp);

static inline sb32 ndsHbPairMisses(const Vec3f *attack,
                                   const FTDamageColl *damage)
{
    const u32 at = (u32)(damage - gNdsHbPair.colls);

    return ((gNdsHbPair.attack == attack) &&
            (gNdsHbPair.search == gNdsHbSearch) &&
            (at < ARRAY_COUNT(((FTStruct *)0)->damage_colls)) &&
            (((gNdsHbPair.missed >> at) & 1u) != 0u)) ? TRUE : FALSE;
}

#endif
