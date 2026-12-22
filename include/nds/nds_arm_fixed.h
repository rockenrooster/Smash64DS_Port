/* Floats to fixed point without a branch, for render code in ARM state (the
 * fighter joint kernel, the particle quads). The caller answers for the range:
 * a value too large for its format comes out as 0, not saturated. */
#ifndef NDS_ARM_FIXED_H
#define NDS_ARM_FIXED_H

#include <PR/ultratypes.h>

#if defined(__arm__)
/* ARM too, so that they inline into an ARM caller (a Thumb helper cannot, and
 * became a call into main RAM). */
#define NDS_ARM_FIXED_INLINE \
    static inline __attribute__((always_inline, unused, target("arm")))

/* A register LSR past 31 gives 0, which C leaves undefined. */
NDS_ARM_FIXED_INLINE u32 ndsArmLsr(u32 value, u32 shift)
{
    u32 r;

    __asm__("mov %0, %1, lsr %2" : "=r"(r) : "r"(value), "r"(shift));
    return r;
}
#else
#define NDS_ARM_FIXED_INLINE static inline __attribute__((unused))
NDS_ARM_FIXED_INLINE u32 ndsArmLsr(u32 value, u32 shift)
{
    return ((shift & 0xffu) < 32u) ? (value >> (shift & 0xffu)) : 0u;
}
#endif

NDS_ARM_FIXED_INLINE u32 ndsArmBits(f32 value)
{
    union
    {
        f32 f;
        u32 u;
    } bits = { value };

    return bits.u;
}

/* TRUE when |value| < 2^power. */
NDS_ARM_FIXED_INLINE u32 ndsArmBelow(u32 bits, u32 power)
{
    return ((bits << 1) >> 24) < (127u + power);
}

/* binary32 bits to fixed point, truncated toward zero. `bias` is 158 less the
 * fraction bits wanted: the significand, its leading one at bit 31, is worth
 * 2^(exponent - 158) a unit. Zero and anything below one unit give 0. */
#define NDS_ARM_BIAS(fraction) (158u - (fraction))
NDS_ARM_FIXED_INLINE s32 ndsArmFixed(u32 bits, u32 bias)
{
    const s32 sign = (s32)bits >> 31;
    const u32 magnitude = ndsArmLsr((bits << 8) | 0x80000000u,
                                    bias - ((bits << 1) >> 24));

    return (s32)(magnitude ^ (u32)sign) - sign;
}

/* An angle's index in 4096ths of a turn, truncated as the source's
 * (s32)(angle * (4096 / 2 pi)): 0xa2f9836e is that constant x 2^22, so the
 * product's high word is worth 2^(exponent - 148) a unit. */
NDS_ARM_FIXED_INLINE s32 ndsArmAngleIndex(u32 bits)
{
    const s32 sign = (s32)bits >> 31;
    const u32 high = (u32)(((u64)((bits << 8) | 0x80000000u) *
                            0xa2f9836eu) >> 32);
    const u32 magnitude = ndsArmLsr(high, 148u - ((bits << 1) >> 24));

    return (s32)(magnitude ^ (u32)sign) - sign;
}

/* gSYSinTable's rising quarter, 0x400 entries at Q15, in DTCM (filled when
 * first asked for: nds_ftr_lean_kernel.c). */
const u16 *ndsFtrLeanSinTable(void);

/* Sine and cosine of an index at Q15, from that table (`half`). `halfword`
 * holds 1.0 at 32,767, for the multiplies that take signed halves. */
NDS_ARM_FIXED_INLINE void ndsArmSinCos(const u16 *half, s32 index,
                                       u32 halfword, s32 *sine, s32 *cosine)
{
    const u32 h = (u32)index & 0x3ffu;
    s32 rise = half[h];
    s32 fall = half[0x3ffu - h];
    s32 s;
    s32 c;

    if (halfword != 0u)
    {
        rise -= rise >> 15;
        fall -= fall >> 15;
    }
    if ((index & 0x400) != 0)
    {
        s = fall;
        c = -rise;
    }
    else
    {
        s = rise;
        c = fall;
    }
    if ((index & 0x800) != 0)
    {
        s = -s;
        c = -c;
    }
    *sine = s;
    *cosine = c;
}

#endif
