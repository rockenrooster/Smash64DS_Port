/* The slope contour (src/port/nds_ft_slope.c). */

#ifndef SSB64_NDS_FT_SLOPE_H
#define SSB64_NDS_FT_SLOPE_H

#include <stdint.h>

#include <ft/fighter.h>

/* Where a leg is. Its foot is the end of the shin. */
typedef struct NDSFtLeg
{
    int32_t foot[3];    /* in the hip's own axes, Q12 */
    int32_t hinge[3];   /* the thigh's z axis there, Q13, of any length */
    int32_t up[3];      /* one unit up in the world, there, Q14 */
    int32_t x;          /* the foot in the world, from the fighter's place, Q6 */
    int32_t y;
    int32_t hip_y;      /* the hip, likewise */
} NDSFtLeg;

/* The feet and the tilt on a floor line that is not level. `contour` is
 * fp->slope_contour, without the feet where the pose they are bent in is not new. */
void ndsFtSlopeContour(GObj *fighter_gobj, u32 contour);

/* The motion lock has been laid on the fighter's joints, or taken off. */
void ndsFtSlopeHips(const FTStruct *fp, sb32 locked);

/* `leg` from the joints' worlds at Q26 (src/port/nds_hurtbox_reject.c); `shin`
 * is the shin's length, Q6. 0: a value is outside the guards. */
int ndsJointLeg(DObj *hip, int32_t shin, NDSFtLeg *leg);

#endif
