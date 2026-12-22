/* Out-of-line float <-> fixed conversions (ARM, in battleship_sys_utils.c)
 * for code that runs a few times a frame. */

#ifndef SSB64_NDS_FIXED_CONVERT_H
#define SSB64_NDS_FIXED_CONVERT_H

#include <stdint.h>

/* One out-of-line copy of each float <-> fixed conversion (ARM state, in
 * battleship_sys_utils.c), for code that runs a few times a frame: inlined,
 * nds_collision_mtx.h's forms cost 20-40 instructions a site and turned
 * the camera, particle-transform and wallpaper kernels into 1.5-3 KB of cold
 * main-RAM code (P2-2p8 2026-10-06 profile: CPI 5-8). The results are those
 * forms' own: ndsCollisionF32ToFixed (round half away, INT32_MIN past the
 * range) and ndsCollisionFixedToF32 (round to nearest even). */
int32_t ndsF32ToFixed(float value, unsigned int frac_bits);
float ndsFixedToF32(int32_t value, unsigned int frac_bits);
float ndsFixed64ToF32(int64_t value, unsigned int frac_bits);

/* `count` floats in a row as whole numbers, toward zero. 0 when any is 2^20 or
 * more or not a number; its entry is then no use. In ITCM. */
int32_t ndsF32Truncs(const float *v, int32_t *out, unsigned int count);

#endif
