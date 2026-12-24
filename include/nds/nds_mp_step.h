/* The map steps that take a short way where they meet nothing. */

#ifndef SSB64_NDS_MP_STEP_H
#define SSB64_NDS_MP_STEP_H

#include <mp/map.h>

/* mpProcessUpdateMain for a step that is the source's four AdjNew tests in a row and
 * what follows from a yes (src/port/battleship_mpprocess_live_bridge.c). An import of
 * such steps defines mpProcessUpdateMain so that the step's own name picks the way:
 * NDS_MP_STEP_<step> is ndsMPProcessUpdateFree or (mpProcessUpdateMain). */
sb32 ndsMPProcessUpdateFree(MPCollData *coll_data,
                            sb32 (*proc_coll)(MPCollData *, GObj *, u32),
                            GObj *gobj, u32 flags);

#endif
