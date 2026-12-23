/* The fighter joint kernel: the drawn joints' worlds, straight into the
 * fighter's command list (renderer_fighter_lean.c calls it once a draw).
 *
 * One forward pass over a fighter's flattened live topology (preorder, a
 * parent before its children). A joint's local is the source's own
 * translate / rotate / scale (sys/matrix.c syMatrixTraRotRpyRSca), its world
 * local x parent, and a joint that carries a drawn root writes that world as
 * the twelve LOAD4x3 parameters of the root's site in the list.
 *
 * Render data only: no gameplay reads these worlds, so they carry what the
 * geometry engine keeps (Q12) and no more. Until 2026-12-21 the kernel
 * reproduced the N64 compose's Q20 basis and 64-bit translation, ~560 ticks a
 * joint of which the multiplies were 45; the rest converted floats one test
 * at a time and moved cells through memory. This one is ~250 instructions a
 * joint with no branch on the common path:
 *
 *   basis        Q12, two entries a word: a joint's whole world is eight
 *                words, one cache line of the per-depth stack.
 *   rotation     the sines are Q15, a cell the sum of two Q30 products, and
 *                the high half of a Q30 word is the cell at Q14: SMLAxy takes
 *                it from there with no shift and no packing.
 *   translation  local Q16 x basis Q12 by SMLAWxy, whose >> 16 leaves Q12.
 *
 * Against the source's formulas in double precision, over random chains of
 * twelve joints with a fighter's offsets, a basis entry is off by at most 5
 * units of Q12 and a translation by 0.13 of a world unit, twice the sixteenth
 * a site can hold (scripts/fighters/test_lean_kernel.py). Rounding each entry
 * is what keeps it there: cut instead, the errors all lean one way and a
 * chain more than doubles them. An entry spans +/-8.
 *
 * The joint table is built once per adopted state (ndsFtrLeanBuildJoints): it
 * keeps only the joints a drawn root hangs from, and each joint's class, which
 * is fixed for its DObj's life (gcAddDObj3TransformsKind). The parent links
 * are the one thing the live tree must still prove a draw: a re-parented
 * joint refuses, and the caller builds the table again.
 *
 * ARM state (the DSP multiplies have no Thumb form) and ITCM; the half sine
 * table is in DTCM, because the source's 4 KB gSYSinTable is the size of the
 * whole data cache. The console's is nds_ftr_lean_kernel_arm.s, the same arithmetic
 * to the bit; the C one below is what a host builds, and the tests with it. */

#include <sys/obj.h>
#include <ft/fighter.h>
#include <nds/nds_arm_fixed.h>
#include <nds/nds_hwmath_unit.h>
#include <nds/renderer_fighter_lean.h>

extern u16 gSYSinTable[0x800];

#if defined(__arm__)
#define NDS_FTR_LEAN_RARE_CODE __attribute__((noinline, target("arm")))
#define NDS_FTR_LEAN_SIN_SECTION __attribute__((section(".dtcm")))
/* Helpers are ARM too, so they inline into the ARM kernel (a Thumb helper
 * cannot be inlined into an ARM caller and became a main-RAM call). */
#define NDS_FTR_LEAN_KERNEL_INLINE \
    static inline __attribute__((always_inline, target("arm")))
#else
#define NDS_FTR_LEAN_RARE_CODE __attribute__((noinline))
#define NDS_FTR_LEAN_KERNEL_INLINE static inline
#define NDS_FTR_LEAN_SIN_SECTION
#endif

/* One joint's world. `b0` is basis[0][0] | basis[0][1] << 16, `b1` and `b2`
 * the same of rows 1 and 2, `z01` basis[0][2] | basis[1][2] << 16 and `z2`
 * basis[2][2]; the translation is Q12 too. */
typedef struct NDSFtrLeanWorld
{
    s32 b0;
    s32 b1;
    s32 b2;
    s32 z01;
    s32 z2;
    s32 t[3];
} NDSFtrLeanWorld;

/* The ARMv5TE halfword multiplies, by name: B is a word's low half, T its
 * high half, W a whole word (the product then drops its low 16 bits). */
#if defined(__arm__)
#define NDS_FTR_LEAN_SMUL(op) \
    NDS_FTR_LEAN_KERNEL_INLINE s32 ndsSmul##op(s32 a, s32 b) \
    { \
        s32 r; \
        __asm__("smul" #op " %0, %1, %2" : "=r"(r) : "r"(a), "r"(b)); \
        return r; \
    }
#define NDS_FTR_LEAN_SMLA(op) \
    NDS_FTR_LEAN_KERNEL_INLINE s32 ndsSmla##op(s32 a, s32 b, s32 c) \
    { \
        s32 r; \
        __asm__("smla" #op " %0, %1, %2, %3" \
                : "=r"(r) : "r"(a), "r"(b), "r"(c)); \
        return r; \
    }
#else
#define NDS_FTR_LEAN_HALF_b(v) ((s32)(s16)(v))
#define NDS_FTR_LEAN_HALF_t(v) ((v) >> 16)
#define NDS_FTR_LEAN_PRODUCT_bb(a, b) \
    (NDS_FTR_LEAN_HALF_b(a) * NDS_FTR_LEAN_HALF_b(b))
#define NDS_FTR_LEAN_PRODUCT_tb(a, b) \
    (NDS_FTR_LEAN_HALF_t(a) * NDS_FTR_LEAN_HALF_b(b))
#define NDS_FTR_LEAN_PRODUCT_tt(a, b) \
    (NDS_FTR_LEAN_HALF_t(a) * NDS_FTR_LEAN_HALF_t(b))
#define NDS_FTR_LEAN_PRODUCT_wb(a, b) \
    ((s32)(((s64)(a) * NDS_FTR_LEAN_HALF_b(b)) >> 16))
#define NDS_FTR_LEAN_PRODUCT_wt(a, b) \
    ((s32)(((s64)(a) * NDS_FTR_LEAN_HALF_t(b)) >> 16))
#define NDS_FTR_LEAN_SMUL(op) \
    static inline s32 ndsSmul##op(s32 a, s32 b) \
    { return NDS_FTR_LEAN_PRODUCT_##op(a, b); }
#define NDS_FTR_LEAN_SMLA(op) \
    static inline s32 ndsSmla##op(s32 a, s32 b, s32 c) \
    { return (s32)((u32)NDS_FTR_LEAN_PRODUCT_##op(a, b) + (u32)c); }
#endif
NDS_FTR_LEAN_SMUL(bb)
NDS_FTR_LEAN_SMUL(tb)
NDS_FTR_LEAN_SMUL(tt)
NDS_FTR_LEAN_SMUL(wb)
NDS_FTR_LEAN_SMLA(bb)
NDS_FTR_LEAN_SMLA(tb)
NDS_FTR_LEAN_SMLA(tt)
NDS_FTR_LEAN_SMLA(wb)
NDS_FTR_LEAN_SMLA(wt)

/* The kernel's sine table. gSYSinTable (u16[0x800], one half period) is
 * symmetric about 0x3ff.5 -- entry i equals entry 0x7ff - i for every i
 * (decomp/.../sys/sintable.c; checked over all 2,048 entries) -- so its first
 * 0x400 entries hold all of it. That half lives in DTCM (2 KB), filled at the
 * kernel's first call; entry 0x3ff (32,768) is never 0, so it doubles as the
 * "filled" flag. Gameplay keeps reading gSYSinTable itself. Not static: the
 * fighter joint worlds' fixed local builder (src/port/nds_hurtbox_reject.c)
 * reads it too, once filled. */
#define NDS_FTR_LEAN_SIN_HALF 0x400u
u16 gNdsFtrLeanSinHalf[NDS_FTR_LEAN_SIN_HALF]
    NDS_FTR_LEAN_SIN_SECTION __attribute__((aligned(32)));

void __attribute__((noinline, cold)) ndsFtrLeanSinHalfFill(void)
{
    u32 i;

    for (i = 0u; i < NDS_FTR_LEAN_SIN_HALF; i++)
    {
        gNdsFtrLeanSinHalf[i] = gSYSinTable[i];
    }
}

/* The table, filled: for a reader that may come before any fighter is drawn. */
const u16 *ndsFtrLeanSinTable(void)
{
    if (gNdsFtrLeanSinHalf[NDS_FTR_LEAN_SIN_HALF - 1u] == 0u)
    {
        ndsFtrLeanSinHalfFill();
    }
    return gNdsFtrLeanSinHalf;
}

#define NDS_FTR_LEAN_ONE_BITS 0x3f800000u

/* One row of local x parent. The cells' high halves are Q14, so x, y and z
 * come out at Q26; a scaled joint's row takes its scale (Q12) there. */
#define NDS_FTR_LEAN_ROW(cell0, cell1, cell2, scale) \
    do \
    { \
        const s32 c0_ = (cell0); \
        const s32 c1_ = (cell1); \
        const s32 c2_ = (cell2); \
        \
        x = ndsSmultb(c0_, b0); \
        y = ndsSmultt(c0_, b0); \
        z = ndsSmultb(c0_, z01); \
        x = ndsSmlatb(c1_, b1, x); \
        y = ndsSmlatt(c1_, b1, y); \
        z = ndsSmlatt(c1_, z01, z); \
        x = ndsSmlatb(c2_, b2, x); \
        y = ndsSmlatt(c2_, b2, y); \
        z = ndsSmlatb(c2_, z2, z); \
        if (scaled != 0u) \
        { \
            const s32 s_ = ndsArmFixed((scale), NDS_ARM_BIAS(12u)); \
            \
            x = ndsSmulwb(x, s_) * 16; \
            y = ndsSmulwb(y, s_) * 16; \
            z = ndsSmulwb(z, s_) * 16; \
        } \
        x = (x + (1 << 13)) >> 14; \
        y = (y + (1 << 13)) >> 14; \
        z = (z + (1 << 13)) >> 14; \
    } while (0)

#define NDS_FTR_LEAN_PACK(low, high) \
    ((s32)(((u32)(low) & 0xffffu) | ((u32)(high) << 16)))

/* ---- animation locks ------------------------------------------------------
 *
 * A joint of a fighter whose animation locks are on (every motion of Yoshi's,
 * some of Bowser's, Samus with her beam out) hands its children the scale of the
 * whole chain and takes its parent's out of its own axes. ndsFtrLeanLockLocal is the
 * source's arithmetic for it (lbCommonMatrixTraRotScaInv), and ndsFtrLeanRareJoint
 * puts its cells to the parent: 720 ticks a joint with what lies between them.
 * Below is the same to the bit in one function, for any joint with a plain
 * transform, scales above nothing and values in range
 * (scripts/fighters/test_lean_lock_joint.py, 2026-12-23). */

/* (s32)((1.0F / inv) * 256.0F) for an accumulated scale `inv` at Q16. A unit
 * scale is 256 exactly; any other is the hardware divide, memoized per axis: a
 * scaled chain's joints mostly carry their parent's accumulated scale on (a
 * scaled root over unit joints), so the value an axis divided by last usually
 * comes back (perf, 2026-10-18: four Bowsers spent 27% of the lock builder
 * waiting on the divider). */
s32 ndsFtrLeanLockInverse(u32 axis, s32 inv)
{
    static s32 of[3] = { NDS_FTR_LEAN_ACCUM_ONE, NDS_FTR_LEAN_ACCUM_ONE,
                         NDS_FTR_LEAN_ACCUM_ONE };
    static s32 inverse[3] = { 256, 256, 256 };

    if (inv != of[axis])
    {
        inverse[axis] = (s32)ndsHwMathDivideFast((s64)1 << 24, inv);
        of[axis] = inv;
    }
    return inverse[axis];
}

/* ndsCollisionF32ToFixed(value, 16), which rounds a half away from zero, for a
 * value below 2^14. */
NDS_FTR_LEAN_KERNEL_INLINE s32 ndsFtrLeanLockFixed(u32 bits)
{
    const s32 sign = (s32)bits >> 31;
    const u32 twice = ndsArmLsr((bits << 8) | 0x80000000u,
                                141u - ((bits << 1) >> 24));

    return (s32)(((twice + 1u) >> 1) ^ (u32)sign) - sign;
}

/* ndsFighterMatrixAngleToIndexExact, for an angle below 2^14: the product with
 * the source's constant (0xa2f983 is it times 2^14) rounded to 24 bits, a tie to
 * the even one, as single precision does, then cut. */
NDS_FTR_LEAN_KERNEL_INLINE s32 ndsFtrLeanLockAngle(u32 bits)
{
    const s32 sign = (s32)bits >> 31;
    const u64 product = (u64)((bits << 8) | 0x80000000u) * 0xa2f98300u;
    u32 high = (u32)(product >> 32);
    u32 low = (u32)product;
    u32 shift = 140u - ((bits << 1) >> 24);
    u32 rounded;

    if ((high & 0x80000000u) == 0u)
    {
        high = (high << 1) | (low >> 31);
        low <<= 1;
        shift++;
    }
    rounded = (high >> 8) + ((high >> 7) & 1u);
    if (((high & 0xffu) == 0x80u) && (low == 0u))
    {
        rounded &= ~1u;
    }
    rounded = ndsArmLsr(rounded, shift);
    return (s32)(rounded ^ (u32)sign) - sign;
}

/* `inv` is the parent's accumulated scale, `accum` the joint's own. FALSE: a
 * joint for the long way, and nothing is written. */
static s32 NDS_FTR_LEAN_RARE_CODE
ndsFtrLeanLockJoint(const DObj *dobj, const NDSFtrLeanWorld *parent,
                    NDSFtrLeanWorld *out, const s32 *inv, s32 *accum,
                    u32 *dst, u32 shift)
{
    const f32 *const translate = &dobj->translate.vec.f.x;
    const f32 *const rotate = &dobj->rotate.vec.f.x;
    const f32 *const scale = &dobj->scale.vec.f.x;
    s32 local[3];
    s32 chain[3];
    s32 sines[3];
    s32 cosines[3];
    s32 over[3];
    s32 cells[9];
    s32 world[9];
    u32 scaled = 0u;
    u32 i;

    for (i = 0u; i < 3u; i++)
    {
        const u32 place = ndsArmBits(translate[i]);
        const u32 turn = ndsArmBits(rotate[i]);
        const u32 size = ndsArmBits(scale[i]);

        if ((inv[i] <= 0) || (ndsArmBelow(place, 14u) == FALSE) ||
            (ndsArmBelow(turn, 14u) == FALSE))
        {
            return FALSE;
        }
        chain[i] = inv[i];
        if (size != NDS_FTR_LEAN_ONE_BITS)
        {
            if (ndsArmBelow(size, 14u) == FALSE)
            {
                return FALSE;
            }
            chain[i] = (s32)(((s64)ndsFtrLeanLockFixed(size) * inv[i]) >> 16);
        }
        if ((u32)chain[i] >= (64u << 16))
        {
            return FALSE;
        }
        over[i] = (inv[i] == NDS_FTR_LEAN_ACCUM_ONE) ? 256 :
            ndsFtrLeanLockInverse(i, inv[i]);
        scaled |= (u32)(inv[i] ^ NDS_FTR_LEAN_ACCUM_ONE) |
            (u32)(chain[i] ^ NDS_FTR_LEAN_ACCUM_ONE);
        local[i] = ndsFtrLeanLockFixed(place);
        ndsArmSinCos(gNdsFtrLeanSinHalf, ndsFtrLeanLockAngle(turn), FALSE,
                     &sines[i], &cosines[i]);
    }
    /* The rotation's cells at Q16, and each scaled as the source does; by one, as
     * nearly all are, that leaves it as it is. */
    {
        const s32 xy = (sines[0] * sines[1]) >> 15;
        const s32 cy = (cosines[0] * sines[1]) >> 15;

        cells[0] = (cosines[1] * cosines[2]) >> 14;
        cells[1] = (cosines[1] * sines[2]) >> 14;
        cells[2] = sines[1] * -2;
        cells[3] = ((xy * cosines[2]) >> 14) - ((cosines[0] * sines[2]) >> 14);
        cells[4] = ((xy * sines[2]) >> 14) + ((cosines[0] * cosines[2]) >> 14);
        cells[5] = (sines[0] * cosines[1]) >> 14;
        cells[6] = ((cy * cosines[2]) >> 14) + ((sines[0] * sines[2]) >> 14);
        cells[7] = ((cy * sines[2]) >> 14) - ((sines[0] * cosines[2]) >> 14);
        cells[8] = (cosines[0] * cosines[1]) >> 14;
    }
    for (i = 0u; i < 9u; i += 3u)
    {
        s32 x = cells[i];
        s32 y = cells[i + 1u];
        s32 z = cells[i + 2u];
        s32 to;

        if (scaled != 0u)
        {
            const s32 whole = chain[i / 3u] >> 8;

            x = (((x * whole) >> 8) * over[0]) >> 8;
            y = (((y * whole) >> 8) * over[1]) >> 8;
            z = (((z * whole) >> 8) * over[2]) >> 8;
        }
        to = (s32)((((s64)x * (s16)parent->b0) + ((s64)y * (s16)parent->b1) +
                    ((s64)z * (s16)parent->b2)) >> 16);
        world[i] = to;
        dst[i] = (u32)to;
        to = (s32)((((s64)x * (parent->b0 >> 16)) +
                    ((s64)y * (parent->b1 >> 16)) +
                    ((s64)z * (parent->b2 >> 16))) >> 16);
        world[i + 1u] = to;
        dst[i + 1u] = (u32)to;
        to = (s32)((((s64)x * (s16)parent->z01) +
                    ((s64)y * (parent->z01 >> 16)) +
                    ((s64)z * parent->z2)) >> 16);
        world[i + 2u] = to;
        dst[i + 2u] = (u32)to;
    }
    out->t[0] = parent->t[0] + (s32)(
        (((s64)local[0] * (s16)parent->b0) + ((s64)local[1] * (s16)parent->b1) +
         ((s64)local[2] * (s16)parent->b2)) >> 16);
    out->t[1] = parent->t[1] + (s32)(
        (((s64)local[0] * (parent->b0 >> 16)) +
         ((s64)local[1] * (parent->b1 >> 16)) +
         ((s64)local[2] * (parent->b2 >> 16))) >> 16);
    out->t[2] = parent->t[2] + (s32)(
        (((s64)local[0] * (s16)parent->z01) +
         ((s64)local[1] * (parent->z01 >> 16)) +
         ((s64)local[2] * parent->z2)) >> 16);
    out->b0 = NDS_FTR_LEAN_PACK(world[0], world[1]);
    out->b1 = NDS_FTR_LEAN_PACK(world[3], world[4]);
    out->b2 = NDS_FTR_LEAN_PACK(world[6], world[7]);
    out->z01 = NDS_FTR_LEAN_PACK(world[2], world[5]);
    out->z2 = world[8];
    dst[9] = (u32)(out->t[0] >> shift);
    dst[10] = (u32)(out->t[1] >> shift);
    dst[11] = (u32)(out->t[2] >> shift);
    accum[0] = chain[0];
    accum[1] = chain[1];
    accum[2] = chain[2];
    return TRUE;
}

/* A joint without a plain FighterParts transform, or one of a fighter whose
 * animation locks are on: the caller's source builder makes its local (16.16
 * cells, row major, the translation last), threading the locks' scale
 * accumulator down the tree; a joint with no local stands where its parent
 * does. */
s32 NDS_FTR_LEAN_RARE_CODE
ndsFtrLeanRareJoint(const NDSFtrLeanJoint *joint,
                    const NDSFtrLeanWorld *parent, NDSFtrLeanWorld *out,
                    s32 (*accum)[3], u32 *dst, u32 shift,
                    NDSFtrLeanSlowLocalFn slow)
{
    s32 cells[12];
    s32 basis[3][3];
    s32 world[3][3];
    u32 has_local = FALSE;
    u32 row;
    u32 col;

    if ((joint->local_kind == NDS_FTR_LEAN_LOCAL_PARTS) &&
        (ndsFtrLeanLockJoint(joint->dobj, parent, out, accum[0], accum[1], dst,
                             shift) != FALSE))
    {
        return TRUE;
    }
    accum[1][0] = accum[0][0];
    accum[1][1] = accum[0][1];
    accum[1][2] = accum[0][2];
    basis[0][0] = (s16)parent->b0;
    basis[0][1] = parent->b0 >> 16;
    basis[0][2] = (s16)parent->z01;
    basis[1][0] = (s16)parent->b1;
    basis[1][1] = parent->b1 >> 16;
    basis[1][2] = parent->z01 >> 16;
    basis[2][0] = (s16)parent->b2;
    basis[2][1] = parent->b2 >> 16;
    basis[2][2] = parent->z2;
    if ((joint->local_kind != NDS_FTR_LEAN_LOCAL_NONE) &&
        (slow(joint->dobj, accum[1], cells, &has_local) == FALSE))
    {
        return FALSE;
    }
    if (has_local == FALSE)
    {
        *out = *parent;
        for (row = 0u; row < 3u; row++)
        {
            for (col = 0u; col < 3u; col++)
            {
                world[row][col] = basis[row][col];
            }
        }
    }
    else
    {
        for (row = 0u; row < 3u; row++)
        {
            for (col = 0u; col < 3u; col++)
            {
                world[row][col] = (s32)(
                    (((s64)cells[(row * 3u) + 0u] * basis[0][col]) +
                     ((s64)cells[(row * 3u) + 1u] * basis[1][col]) +
                     ((s64)cells[(row * 3u) + 2u] * basis[2][col])) >> 16);
            }
        }
        for (col = 0u; col < 3u; col++)
        {
            out->t[col] = parent->t[col] + (s32)(
                (((s64)cells[9] * basis[0][col]) +
                 ((s64)cells[10] * basis[1][col]) +
                 ((s64)cells[11] * basis[2][col])) >> 16);
        }
        out->b0 = NDS_FTR_LEAN_PACK(world[0][0], world[0][1]);
        out->b1 = NDS_FTR_LEAN_PACK(world[1][0], world[1][1]);
        out->b2 = NDS_FTR_LEAN_PACK(world[2][0], world[2][1]);
        out->z01 = NDS_FTR_LEAN_PACK(world[0][2], world[1][2]);
        out->z2 = world[2][2];
    }
    for (row = 0u; row < 3u; row++)
    {
        dst[(row * 3u) + 0u] = (u32)world[row][0];
        dst[(row * 3u) + 1u] = (u32)world[row][1];
        dst[(row * 3u) + 2u] = (u32)world[row][2];
        dst[9u + row] = (u32)(out->t[row] >> shift);
    }
    return TRUE;
}

/* A texgen root's Q20.12 world (Link's), from the site just written. */
void NDS_FTR_LEAN_RARE_CODE
ndsFtrLeanStoreWorld(NDSRendererMatrix20p12 *world, const u32 *site,
                     const s32 *translation)
{
    u32 row;

    for (row = 0u; row < 3u; row++)
    {
        world->m[row][0] = (s32)site[(row * 3u) + 0u];
        world->m[row][1] = (s32)site[(row * 3u) + 1u];
        world->m[row][2] = (s32)site[(row * 3u) + 2u];
        world->m[row][3] = 0;
        world->m[3][row] = translation[row];
    }
    world->m[3][3] = 1 << 12;
}

#if defined(__arm__)
/* What nds_ftr_lean_kernel_arm.s takes for granted. */
_Static_assert((sizeof(NDSFtrLeanJoint) == 12u) &&
                   (offsetof(NDSFtrLeanJoint, parent) == 4u) &&
                   (offsetof(NDSFtrLeanJoint, depth) == 8u) &&
                   (offsetof(NDSFtrLeanJoint, binding) == 9u) &&
                   (offsetof(NDSFtrLeanJoint, local_kind) == 10u) &&
                   (NDS_FTR_LEAN_LOCAL_PARTS == 1u) &&
                   (NDS_FTR_LEAN_DEPTH_MAX == 20u),
               "the kernel's joints");
_Static_assert((offsetof(DObj, parent) == 20u) &&
                   (offsetof(DObj, translate.vec.f) == 28u) &&
                   (offsetof(DObj, rotate.vec.f) == 48u) &&
                   (offsetof(DObj, scale.vec.f) == 64u),
               "the kernel's DObj");
_Static_assert((sizeof(NDSFtrLeanWorld) == 32u) &&
                   (offsetof(NDSFtrLeanWorld, z01) == 12u) &&
                   (offsetof(NDSFtrLeanWorld, t) == 20u) &&
                   (sizeof(NDSRendererMatrix20p12) == 64u),
               "the kernel's worlds");
_Static_assert((NDS_FTR_LEAN_SITES_VTX10 == 0x40000000u) &&
                   (NDS_FTR_LEAN_SITES_VTX10H == 0x20000000u) &&
                   (NDS_FTR_LEAN_SITES_WORLDS == 0x1fffffffu) &&
                   (NDS_FTR_LEAN_ACCUM_ONE == 0x10000),
               "the kernel's sites");
#else
s32
ndsFtrLeanKernelCompose(const NDSFtrLeanJoint *joint, u32 joint_count,
                        u32 *const *mv_sites,
                        NDSRendererMatrix20p12 *binding_worlds,
                        u32 world_mask,
                        s32 shuffle_x, s32 shuffle_y,
                        u32 locks,
                        NDSFtrLeanSlowLocalFn slow)
{
    /* Preorder keeps a joint's parent the latest joint one level up, so the
     * worlds live on a per-depth stack, reused by every sibling subtree.
     * Entry 0 stands for the parent of the topology's roots. */
    NDSFtrLeanWorld stack[NDS_FTR_LEAN_DEPTH_MAX + 1u];
    s32 accum[NDS_FTR_LEAN_DEPTH_MAX + 1u][3];
    u32 unused_site[12];
    const NDSFtrLeanJoint *const end = joint + joint_count;
    /* A site's row 3 crosses the world-unit seam (Q12 to Q4, rounded half
     * up); a VTX_10 list's corners are 4x or 2x their VTX_16 value, and so is
     * its row 3. */
    const u32 shift = ((world_mask & NDS_FTR_LEAN_SITES_VTX10) != 0u) ? 6u :
        ((world_mask & NDS_FTR_LEAN_SITES_VTX10H) != 0u) ? 7u : 8u;
    const u32 worlds = world_mask & NDS_FTR_LEAN_SITES_WORLDS;

    if (joint_count == 0u)
    {
        return FALSE;
    }
    if (gNdsFtrLeanSinHalf[NDS_FTR_LEAN_SIN_HALF - 1u] == 0u)
    {
        ndsFtrLeanSinHalfFill();
    }
    /* A world's translation only ever adds to its parent's, so what every
     * site must carry -- the hitlag shake and the rounding -- goes in once,
     * here. */
    stack[0].b0 = 1 << 12;
    stack[0].b1 = 1 << 28;
    stack[0].b2 = 0;
    stack[0].z01 = 0;
    stack[0].z2 = 1 << 12;
    stack[0].t[0] = shuffle_x + (1 << (shift - 1u));
    stack[0].t[1] = shuffle_y + (1 << (shift - 1u));
    stack[0].t[2] = 1 << (shift - 1u);
    accum[0][0] = NDS_FTR_LEAN_ACCUM_ONE;
    accum[0][1] = NDS_FTR_LEAN_ACCUM_ONE;
    accum[0][2] = NDS_FTR_LEAN_ACCUM_ONE;

    for (; joint != end; joint++)
    {
        const DObj *dobj = joint->dobj;
        const NDSFtrLeanWorld *parent = &stack[joint->depth];
        NDSFtrLeanWorld *out = &stack[joint->depth + 1u];
        u32 *dst = (joint->binding != 0xffu) ? mv_sites[joint->binding] : NULL;

        if (dst == NULL)
        {
            dst = unused_site;
        }
        if (dobj->parent != joint->parent)
        {
            return FALSE;
        }
        if ((joint->local_kind != NDS_FTR_LEAN_LOCAL_PARTS) || (locks != 0u))
        {
            if (ndsFtrLeanRareJoint(joint, parent, out, &accum[joint->depth],
                                    dst, shift, slow) == FALSE)
            {
                return FALSE;
            }
        }
        else
        {
            const s32 b0 = parent->b0;
            const s32 b1 = parent->b1;
            const s32 b2 = parent->b2;
            const s32 z01 = parent->z01;
            const s32 z2 = parent->z2;
            const u32 scale_x = ndsArmBits(dobj->scale.vec.f.x);
            const u32 scale_y = ndsArmBits(dobj->scale.vec.f.y);
            const u32 scale_z = ndsArmBits(dobj->scale.vec.f.z);
            const u32 scaled = (scale_x ^ NDS_FTR_LEAN_ONE_BITS) |
                (scale_y ^ NDS_FTR_LEAN_ONE_BITS) |
                (scale_z ^ NDS_FTR_LEAN_ONE_BITS);
            s32 x = parent->t[0];
            s32 y = parent->t[1];
            s32 z = parent->t[2];
            s32 local;
            s32 sinr;
            s32 cosr;
            s32 sinp;
            s32 cosp;
            s32 siny;
            s32 cosy;

            local = ndsArmFixed(ndsArmBits(dobj->translate.vec.f.x),
                                    NDS_ARM_BIAS(16u));
            x = ndsSmlawb(local, b0, x);
            y = ndsSmlawt(local, b0, y);
            z = ndsSmlawb(local, z01, z);
            local = ndsArmFixed(ndsArmBits(dobj->translate.vec.f.y),
                                    NDS_ARM_BIAS(16u));
            x = ndsSmlawb(local, b1, x);
            y = ndsSmlawt(local, b1, y);
            z = ndsSmlawt(local, z01, z);
            local = ndsArmFixed(ndsArmBits(dobj->translate.vec.f.z),
                                    NDS_ARM_BIAS(16u));
            x = ndsSmlawb(local, b2, x);
            y = ndsSmlawt(local, b2, y);
            z = ndsSmlawb(local, z2, z);
            out->t[0] = x;
            out->t[1] = y;
            out->t[2] = z;
            dst[9] = (u32)(x >> shift);
            dst[10] = (u32)(y >> shift);
            dst[11] = (u32)(z >> shift);

            ndsArmSinCos(
                gNdsFtrLeanSinHalf,
                ndsArmAngleIndex(ndsArmBits(dobj->rotate.vec.f.x)), TRUE,
                &sinr, &cosr);
            ndsArmSinCos(
                gNdsFtrLeanSinHalf,
                ndsArmAngleIndex(ndsArmBits(dobj->rotate.vec.f.y)), TRUE,
                &sinp, &cosp);
            ndsArmSinCos(
                gNdsFtrLeanSinHalf,
                ndsArmAngleIndex(ndsArmBits(dobj->rotate.vec.f.z)), TRUE,
                &siny, &cosy);
            NDS_FTR_LEAN_ROW(ndsSmulbb(cosp, cosy), ndsSmulbb(cosp, siny),
                             -(sinp * 32768), scale_x);
            dst[0] = (u32)x;
            dst[1] = (u32)y;
            dst[2] = (u32)z;
            out->b0 = NDS_FTR_LEAN_PACK(x, y);
            local = z;
            {
                const s32 both = ndsSmulbb(sinr, sinp) >> 15;

                NDS_FTR_LEAN_ROW(
                    ndsSmulbb(both, cosy) - ndsSmulbb(cosr, siny),
                    ndsSmlabb(cosr, cosy, ndsSmulbb(both, siny)),
                    ndsSmulbb(sinr, cosp), scale_y);
            }
            dst[3] = (u32)x;
            dst[4] = (u32)y;
            dst[5] = (u32)z;
            out->b1 = NDS_FTR_LEAN_PACK(x, y);
            out->z01 = NDS_FTR_LEAN_PACK(local, z);
            {
                const s32 both = ndsSmulbb(cosr, sinp) >> 15;

                NDS_FTR_LEAN_ROW(
                    ndsSmlabb(sinr, siny, ndsSmulbb(both, cosy)),
                    ndsSmulbb(both, siny) - ndsSmulbb(sinr, cosy),
                    ndsSmulbb(cosr, cosp), scale_z);
            }
            dst[6] = (u32)x;
            dst[7] = (u32)y;
            dst[8] = (u32)z;
            out->b2 = NDS_FTR_LEAN_PACK(x, y);
            out->z2 = z;
        }
        if ((worlds != 0u) && (joint->binding < 29u) &&
            (((worlds >> joint->binding) & 1u) != 0u))
        {
            ndsFtrLeanStoreWorld(&binding_worlds[joint->binding], dst, out->t);
        }
    }
    return TRUE;
}
#endif
