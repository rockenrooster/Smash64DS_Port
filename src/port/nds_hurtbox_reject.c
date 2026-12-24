/* P2-2p8 A5: the fighter hurtbox test's conservative reject.
 *
 * gmCollisionCheckFighterAttackDamageCollide (gm/gmcollision.c:1379) builds the
 * hurtbox joint's float world chain, its cofactor inverse and three axis-scale
 * square roots -- ~6,000 cycles of soft float the first time a joint is tested
 * in a tick -- and then gmCollisionTestRectangle decides. On the four-CPU stress
 * 12,376 such tests end in 39 hits: 99.7% are misses, and the joints tested are
 * mostly far from the attack.
 *
 * This kernel decides only "certainly a miss". It composes the joint's world
 * matrix in fixed point (include/nds/nds_collision_fixed.h, host-graded to
 * ~0.002 world units at depth 12) from the source's own cached locals, places
 * the hurtbox's world axis-aligned bounds around it, and rejects when the
 * attack's swept segment bounds are separated from them on some world axis by
 * more than NDS_HB_MARGIN_Q12 -- a thousand times the measured error. Every
 * other case returns 0 and the decomp float path decides exactly as before.
 * (Few pairs come this far: THE VICTIM'S BOXES below settle the rest.)
 *
 * Nothing here writes a source latch (FTParts unk_dobjtrans_0x5/6/7, locals,
 * matrices): a rejected test leaves the joint's latches as they were, and the
 * next consumer that needs them builds them itself through func_ovl2_800EDBA4.
 *
 * ARM state (Makefile -marm): the compose is 64-bit products, which Thumb would
 * turn into __aeabi_lmul calls. */

#include <stddef.h>
#include <string.h>

#include <ft/fighter.h>
#include <nds/nds_cold.h>
#include <nds/nds_hurtbox_node.h>
#include <nds/nds_hurtbox_pair.h>
#include <nds/nds_ft_pose.h>
#include <nds/nds_ft_slope.h>
#include <nds/nds_ft_trail.h>
#include <it/item.h>
#include <wp/weapon.h>
#include <sys/taskman.h>
#include <macros.h>

/* The DS divide and square-root units for the kernel's two overridable
 * hooks, as src/port/nds_collision_fixed.c binds them under
 * NDS_CFX_HWMATH: the same truncating 64-bit divide and floor root, proven
 * identical to the portable forms (scripts/check-hwmath.ps1). The portable
 * defaults were a bit-by-bit __aeabi_ldivmod and a 32-step digit root on every
 * slot miss. */
#include <nds/nds_hwmath_unit.h>
#include <nds/nds_fcmp.h>

#ifndef DObjGetStruct
#define DObjGetStruct(gobj) ((DObj *)((gobj)->obj))
#endif
#define NDS_CFX_DIV64(numerator, denominator) \
    ndsHwMathCfxDiv64((int64_t)(numerator), (int64_t)(denominator))
#define NDS_CFX_ISQRT64(value) ndsHwMathCfxIsqrt64(value)
/* From here they run on the few pairs that are near (nds/nds_cold.h). */
#define NDS_CFX_LONG __attribute__((optimize("Os")))
#include <nds/nds_collision_fixed.h>
#include <nds/nds_fixed_convert.h>

#define NDS_HB_CHAIN_MAX 18
/* Four world units, Q12. */
#define NDS_HB_MARGIN_Q12 (INT32_C(4) << NDS_CFX_POS_BITS)
/* The joints an attack hangs from and the few pairs the batch leaves over: two
 * or three chains a tick. The victims' own joints are the batch's
 * (sNdsHbVictim); while they went through here it took 128. */
#define NDS_HB_CACHE_SLOTS 64u
#define NDS_HB_CACHE_SHIFT 26u

__attribute__((used)) volatile u32 gNdsHurtboxRejects;
__attribute__((used)) volatile u32 gNdsHurtboxPasses;
__attribute__((used)) volatile u32 gNdsHurtboxDeclines;
/* Bumped wherever the source clears FTParts latches (the port's
 * ftParamsUpdateFighterPartsTransform shims and the flat-walk topology reset),
 * so a cached world never outlives the latch state it stands beside. */
__attribute__((used)) volatile u32 gNdsHurtboxLatchEpoch;

typedef struct NDSHbWorld
{
    const DObj *dobj;
    u32 epoch;
    NDSCfxMtx world;
    /* 1/s_min at Q26, rounded up (0 = not yet derived): s_min is the shortest
     * world row, so radius * |W[k][c]| / s_k <= radius * |W[k][c]| * this. */
    int32_t inv_smin_q26;
    /* 1 = composed by the animation-lock walk (ndsHbWorldOfLock), whose
     * entries also carry the joint's accumulated scale at Q16; each walk
     * takes only its own kind's entries. */
    u32 lock;
    int32_t nscale[3];
    /* Stamped from sNdsHbWorldGen each time the world is written: the
     * narrow-test frame below is valid only for the write it was built
     * from. */
    u32 gen;
} NDSHbWorld;

static NDSHbWorld sNdsHbCache[NDS_HB_CACHE_SLOTS];
static u32 sNdsHbWorldGen;

/* The narrow test's frame (ndsHbDecidePoints): the cofactor inverse of a
 * slot's world, with the lock walk's 1/nscale when the slot is a lock world.
 * Only the tests the reject cannot settle build one (a few a frame), so it
 * lives in its own small cache rather than in every world slot (2026-10-07:
 * it was half of each world slot's bytes).
 * The key is the slot write it was built from, exactly as the per-slot flag
 * it replaces was cleared on every write.
 *
 * Measured and dropped the same day: a memo of joint locals keyed on the
 * DObj's nine transform words (68 entries, two ways). A heavy frame's ~100
 * chain joints cycle through it every tick, so it hit 38% and every lookup
 * paid its line fills: Saffron P95 +14K / +27K, every seed slower. */
#define NDS_HB_FRAME_SLOTS 16u
typedef struct NDSHbFrameSlot
{
    const NDSHbWorld *slot;
    u32 gen;
    NDSCfxFrame frame;
} NDSHbFrameSlot;
static NDSHbFrameSlot sNdsHbFrames[NDS_HB_FRAME_SLOTS];

static inline NDSHbFrameSlot *ndsHbFrameSlot(const NDSHbWorld *slot)
{
    return &sNdsHbFrames[((u32)(uintptr_t)slot * 0x9E3779B1u) >> 28];
}

/* Tags a slot whose world was just written. */
static inline void ndsHbTag(NDSHbWorld *slot, const DObj *dobj, u32 epoch,
                              u32 lock)
{
    slot->dobj = dobj;
    slot->epoch = epoch;
    slot->inv_smin_q26 = 0;
    slot->lock = lock;
    slot->gen = ++sNdsHbWorldGen;
}

/* A world of this epoch for a DObj is in the slot its place hashes to. A
 * fighter's DObjs are 136 bytes apart, so (ptr >> 4) & 63 put a joint and the
 * joints eight or nine places along the pool on one slot; the multiplicative
 * hash spreads them.
 *
 * THE CONSOLES OF A WIRELESS MATCH KEEP THE SAME WORLDS (2026-12-24). A world that
 * was pushed out is worked out again, and where the source's own float walk has
 * marked the joint in between it comes from that, as much as one and a half units
 * away: a hitbox's place among others. So every console has to push the same out:
 *  - the place is the one in the battle's heap, whose start goes by the card (the
 *    heaps are equally large, ndsNetBattleArenaBytes). What lies outside it, in the
 *    overlay's loan and the shared WRAM, is at the same address everywhere;
 *  - a picture, drawn between two ticks, takes what is there and leaves its own
 *    beside: one console may draw a picture more than another. */
static inline NDSHbWorld *ndsHbSlot(const void *dobj)
{
    const u32 start = (u32)(uintptr_t)gSYTaskmanGeneralHeap.start;
    u32 at = (u32)(uintptr_t)dobj;

    if ((at - start) < ((u32)(uintptr_t)gSYTaskmanGeneralHeap.end - start))
    {
        at -= start;
    }
    return &sNdsHbCache[(at * 0x9E3779B1u) >> NDS_HB_CACHE_SHIFT];
}

extern volatile u32 gNdsBattleBetweenTicks;
/* (One is enough: a joint's world may be composed over its parent's.) */
static NDSHbWorld sNdsHbDrawn;

/* Where the world of `slot`'s joint is written. */
static inline NDSHbWorld *ndsHbSlotToWrite(NDSHbWorld *slot)
{
    return (gNdsBattleBetweenTicks == 0u) ? slot : &sNdsHbDrawn;
}

static inline u32 ndsHbBits(f32 value)
{
    u32 bits;

    __builtin_memcpy(&bits, &value, sizeof(bits));
    return bits;
}

#if NDS_JOINT_RESIDENT
/* The relaxed local below. lbCommonSin's table index, (s32)(angle * K) with
 * K = 0xa2f983 * 2^-14, as mantissa * 0xa2f983 * 2^(exponent - 164) truncated:
 * the lean kernel's form (src/nds/nds_ftr_lean_kernel.c), without the float
 * multiply's rounding step. The product's low word goes first: the mantissa
 * is shifted up 8, so 24 of the shift is the high word. 0 = decline
 * (|angle| >= 2^14 or not finite). */
static inline __attribute__((always_inline)) int
ndsHbAngleIndex(f32 angle, s32 *out)
{
    const u32 bits = ndsHbBits(angle);
    const u32 exponent = (bits << 1) >> 24;
    s32 index = 0;

    if (exponent > 140u)
    {
        return 0;
    }
    if (exponent > 116u)
    {
        index = (s32)((u32)(((u64)((bits << 8) | 0x80000000u) * 0xa2f983u) >>
                            32) >> (140u - exponent));
    }
    *out = ((s32)bits < 0) ? -index : index;
    return 1;
}

/* A loop of three kept a loop: one copy of its body to fetch. */
#define NDS_HB_LOOP_ONCE _Pragma("GCC unroll 1")

/* The lean kernel's DTCM copy of the table's first half (the table is
 * symmetric about 0x3ff.5; src/nds/nds_ftr_lean_kernel.c), filled at its first
 * draw -- entry 0x3ff (32768) doubles as the filled flag. gSYSinTable is 4 KB
 * of main RAM, the whole data cache, and its six lookups a local were a tenth
 * of the walk's cycles, nearly all of it misses (res-prof-r1, 2026-10-04).
 * Weak: a build without the copy reads gSYSinTable. */
extern u16 gNdsFtrLeanSinHalf[0x400] __attribute__((weak));

static inline s32 ndsHbSinQ15(const u16 *half, s32 index)
{
    const u32 id = (u32)index & 0xfffu;
    const u32 h = id & 0x7ffu;
    const s32 value = (s32)half[(h < 0x400u) ? h : (0x7ffu - h)];

    return ((id & 0x800u) != 0u) ? -value : value;
}

/* One copy of the float -> fixed edge for the six conversions a local takes. */
static int32_t __attribute__((noinline)) ndsHbToFixed(f32 value,
                                                        u32 frac_bits)
{
    return ndsCollisionF32ToFixed(value, frac_bits);
}

/* gmCollisionTransformMatrixAll's local from the DObj TRS in Q26 / Q12 (owner
 * ruling D13, 2026-10-04: the fighter joint chain is fixed point end to end).
 * The rotation terms are the source's, in its order, at Q30 from the Q15 table
 * the port's lbCommonSin reads. Two relaxations against the exact builder
 * (ndsCfxBuildLocal, about five times this code): the index truncates as
 * above, and the cosine reads the index a quarter turn on rather than indexing
 * angle + 90 degrees -- each one table step (1/4096 turn) at a rounding edge,
 * far inside the reject's four-unit margin. 0 = decline (a scale past 8, a
 * translation past 131,072 units, an angle the index declines). */
static int ndsHbLocalFromDObj(NDSCfxMtx *dst, const DObj *dobj)
{
    const f32 *const rotate = &dobj->rotate.vec.f.x;
    const f32 *const scale = &dobj->scale.vec.f.x;
    const f32 *const translate = &dobj->translate.vec.f.x;
    s32 trig[6]; /* the sine and cosine of x, y and z */
    s32 sx;
    s32 cx;
    s32 sy;
    s32 cy;
    s32 sz;
    s32 cz;
    s32 sxsy;
    s32 cxsy;
    s32 rot[3][3]; /* Q30 */
    const u16 *half = gNdsFtrLeanSinHalf;
    u32 row;
    u32 col;

    if ((half == NULL) || (half[0x3ff] == 0u))
    {
        half = gSYSinTable;
    }
    NDS_HB_LOOP_ONCE
    for (row = 0u; row < 3u; row++)
    {
        s32 index;

        if (ndsHbAngleIndex(rotate[row], &index) == 0)
        {
            return 0;
        }
        trig[row * 2u] = ndsHbSinQ15(half, index);
        trig[(row * 2u) + 1u] = ndsHbSinQ15(half, index + 0x400);
    }
    sx = trig[0];
    cx = trig[1];
    sy = trig[2];
    cy = trig[3];
    sz = trig[4];
    cz = trig[5];
    /* Pair products of Q15 entries are at most 2^30; each sum below is a
     * rotation cell, so it stays within 2^30 plus the table's rounding. */
    sxsy = sx * sy;
    cxsy = cx * sy;
    rot[0][0] = cy * cz;
    rot[0][1] = cy * sz;
    rot[0][2] = -sy * (1 << 15);
    rot[1][0] = (s32)(((s64)sxsy * cz) >> 15) - (cx * sz);
    rot[1][1] = (s32)(((s64)sxsy * sz) >> 15) + (cx * cz);
    rot[1][2] = sx * cy;
    rot[2][0] = (s32)(((s64)cxsy * cz) >> 15) + (sx * sz);
    rot[2][1] = (s32)(((s64)cxsy * sz) >> 15) - (sx * cz);
    rot[2][2] = cx * cy;
    NDS_HB_LOOP_ONCE
    for (row = 0u; row < 3u; row++)
    {
        int32_t s;

        if (ndsHbBits(scale[row]) == 0x3f800000u)
        {
            NDS_HB_LOOP_ONCE
            for (col = 0u; col < 3u; col++)
            {
                dst->r[row][col] = (rot[row][col] + 8) >> 4;
            }
            continue;
        }
        s = ndsHbToFixed(scale[row], NDS_CFX_ROT_BITS);
        /* Up to 8: its parents may make up for it, and the compose sees to
         * the product. */
        if ((s == NDS_COLLISION_F32_OVERFLOW) ||
            (ndsCfxAbs32(s) > (2 * NDS_CFX_ROT_MAX)))
        {
            return 0;
        }
        NDS_HB_LOOP_ONCE
        for (col = 0u; col < 3u; col++)
        {
            /* Q30 x Q26 -> Q26: at most 2^59 before the shift. */
            dst->r[row][col] =
                (int32_t)ndsCfxShr((int64_t)rot[row][col] * s, 30u);
        }
    }
    NDS_HB_LOOP_ONCE
    for (col = 0u; col < 3u; col++)
    {
        const int32_t t = ndsHbToFixed(translate[col], NDS_CFX_POS_BITS);

        if ((t == NDS_COLLISION_F32_OVERFLOW) ||
            (ndsCfxAbs32(t) >= NDS_CFX_POS_MAX))
        {
            return 0;
        }
        dst->t[col] = t;
    }
    return 1;
}
#else
static int ndsHbLocalFromDObj(NDSCfxMtx *dst, const DObj *dobj)
{
    const float rotate[3] = { dobj->rotate.vec.f.x, dobj->rotate.vec.f.y,
                              dobj->rotate.vec.f.z };
    const float scale[3] = { dobj->scale.vec.f.x, dobj->scale.vec.f.y,
                             dobj->scale.vec.f.z };
    const float translate[3] = { dobj->translate.vec.f.x,
                                 dobj->translate.vec.f.y,
                                 dobj->translate.vec.f.z };

    return ndsCfxBuildLocal(dst, gSYSinTable, rotate, scale, translate);
}
#endif

/* The joint's local, as the source would use it: its cached float local when
 * transform_update_mode is set, otherwise built from the DObj TRS in fixed
 * point (gmCollisionTransformMatrixAll's terms). */
static int ndsHbLocal(NDSCfxMtx *dst, const DObj *dobj,
                        const FTParts *parts)
{
    if (parts->transform_update_mode != 0)
    {
        return ndsCfxLoadF32(dst, (float (*)[4])parts->unk_dobjtrans_0x10);
    }
    return ndsHbLocalFromDObj(dst, dobj);
}


#if NDS_JOINT_RESIDENT
/* ndsCfxCompose for the resident walk: dst = rhs carried into lhs, the
 * same products with truncating reductions (2^-26 a cell, far under the Q12
 * every consumer keeps) and one unsigned range test a cell for the same
 * guards. dst may alias lhs. */
static int ndsHbCompose(NDSCfxMtx *dst, const NDSCfxMtx *lhs,
                          const NDSCfxMtx *rhs)
{
    NDSCfxMtx out;
    u32 row;
    u32 col;

    for (row = 0u; row < 3u; row++)
    {
        for (col = 0u; col < 3u; col++)
        {
            const int64_t cell = ((int64_t)lhs->r[0][col] * rhs->r[row][0] +
                                  (int64_t)lhs->r[1][col] * rhs->r[row][1] +
                                  (int64_t)lhs->r[2][col] * rhs->r[row][2]) >>
                                 NDS_CFX_ROT_BITS;

            if ((uint64_t)(cell + NDS_CFX_ROT_MAX) >
                (uint64_t)(2 * (int64_t)NDS_CFX_ROT_MAX))
            {
                return 0;
            }
            out.r[row][col] = (int32_t)cell;
        }
    }
    for (col = 0u; col < 3u; col++)
    {
        const int64_t cell = (((int64_t)lhs->r[0][col] * rhs->t[0] +
                               (int64_t)lhs->r[1][col] * rhs->t[1] +
                               (int64_t)lhs->r[2][col] * rhs->t[2]) >>
                              NDS_CFX_ROT_BITS) +
                             (int64_t)lhs->t[col];

        if ((uint64_t)(cell + (NDS_CFX_POS_MAX - 1)) >
            (uint64_t)(2 * ((int64_t)NDS_CFX_POS_MAX - 1)))
        {
            return 0;
        }
        out.t[col] = (int32_t)cell;
    }
    *dst = out;
    return 1;
}
#define NDS_HB_COMPOSE ndsHbCompose
#else
#define NDS_HB_COMPOSE ndsCfxCompose
#endif

/* An upper bound on 2^39 / sqrt(s2) -- 1/s at Q26 for s^2 = s2 at Q26 -- for
 * s2 in [NDS_CFX_S2_MIN, NDS_CFX_S2_MAX] = [2^22, 2^30], without the
 * divide and square-root units (P2-2p8, 2026-09-29: their busy-waits were ~18%
 * of the kernel's hottest rows). With s2 = m * 2^q + r, m the top six bits
 * (32..63), s2 >= m * 2^q, so
 *   2^39 / sqrt(s2) <= 2^(39 - q/2) / sqrt(m)
 * and the tables hold ceil(2^24 / sqrt(m)) (q even) and ceil(2^24 * sqrt(2/m))
 * (q odd); the shift is exact. At most 1.56% above the exact value.
 * artifacts/performance/2026-09-29_p2-2p8-hurtbox-box/invsqrt_test.c checks
 * inv^2 * s2 >= 2^78 for every s2 in the range (1,069,547,521 values). */
static const uint32_t sNdsHbInvSqrtEven[32] = {
    2965821u, 2920539u, 2877269u, 2835868u,
    2796203u, 2758158u, 2721624u, 2686505u,
    2652711u, 2620161u, 2588781u, 2558502u,
    2529261u, 2501000u, 2473666u, 2447209u,
    2421583u, 2396746u, 2372657u, 2349281u,
    2326582u, 2304528u, 2283090u, 2262240u,
    2241950u, 2222197u, 2202957u, 2184208u,
    2165930u, 2148103u, 2130709u, 2113731u,
};
static const uint32_t sNdsHbInvSqrtOdd[32] = {
    4194304u, 4130266u, 4069073u, 4010522u,
    3954428u, 3900624u, 3848958u, 3799292u,
    3751500u, 3705468u, 3661089u, 3618268u,
    3576915u, 3536948u, 3498292u, 3460876u,
    3424635u, 3389510u, 3355444u, 3322384u,
    3290283u, 3259095u, 3228777u, 3199290u,
    3170596u, 3142661u, 3115451u, 3088936u,
    3063087u, 3037876u, 3013277u, 2989267u,
};

static int32_t ndsHbInvSqrtQ26(uint32_t s2)
{
    const uint32_t q = 26u - (uint32_t)__builtin_clz(s2);
    const uint32_t m = s2 >> q;
    const uint32_t t = ((q & 1u) != 0u) ? sNdsHbInvSqrtOdd[m - 32u]
                                        : sNdsHbInvSqrtEven[m - 32u];

    return (int32_t)(t << (15u - ((q + 1u) >> 1)));
}

/* 1/s_min for the world `w` (the caller keeps it in the joint's slot).
 * 0 = decline. */
static int32_t ndsHbInvSMinOf(const NDSCfxMtx *w)
{
    int32_t s2[3];
    int32_t s2_min;
    int32_t inv;

    if (ndsCfxRowScales(w, s2, NULL, NULL, NULL) == 0)
    {
        return 0;
    }
    s2_min = s2[0];
    if (s2[1] < s2_min) { s2_min = s2[1]; }
    if (s2[2] < s2_min) { s2_min = s2[2]; }
    /* RowScales' guard already put s2_min in the table's range. */
    inv = ndsHbInvSqrtQ26((uint32_t)s2_min);
    return inv;
}

#if NDS_JOINT_RESIDENT
/* 1/min(nscale) at Q26, rounded up, for a lock joint's accumulated scale at
 * Q16; the same [1/4, 4] range the row-scale guard above allows (so the box
 * test's products keep their bounds). 0 = decline. */
static int32_t ndsHbInvMinScaleOf(const int32_t nscale[3])
{
    int32_t m = nscale[0];

    if (nscale[1] < m) { m = nscale[1]; }
    if (nscale[2] < m) { m = nscale[2]; }
    if ((m < (INT32_C(1) << 14)) || (m > (INT32_C(1) << 18)))
    {
        return 0;
    }
    return (int32_t)NDS_CFX_DIV64((int64_t)1 << 42, m) + 1;
}
#endif

static int NDS_SMALL ndsHbVec(int32_t out[3], const Vec3f *v)
{
    out[0] = ndsCollisionF32ToFixed(v->x, NDS_CFX_POS_BITS);
    out[1] = ndsCollisionF32ToFixed(v->y, NDS_CFX_POS_BITS);
    out[2] = ndsCollisionF32ToFixed(v->z, NDS_CFX_POS_BITS);
    return ((out[0] != NDS_COLLISION_F32_OVERFLOW) &&
            (out[1] != NDS_COLLISION_F32_OVERFLOW) &&
            (out[2] != NDS_COLLISION_F32_OVERFLOW) &&
            (ndsCfxAbs32(out[0]) < NDS_CFX_POS_MAX) &&
            (ndsCfxAbs32(out[1]) < NDS_CFX_POS_MAX) &&
            (ndsCfxAbs32(out[2]) < NDS_CFX_POS_MAX)) ? 1 : 0;
}

/* The four float -> Q12 edge conversions are ~100 cycles each, and a test
 * repeats most of them: one attack is tried against every damage box of a
 * victim in turn, and a damage box's offset and size never change. Both are
 * memoized on the float bits they convert, so a hit returns exactly what the
 * conversion would (P2-2p8, 2026-09-27: Saffron's hazard frames made ~190
 * conversions a frame; same-ROM A/B there: top 5% -6.9K, replay identical). */
typedef struct NDSHbAttackMemo
{
    u32 bits[7];
    int32_t p0[3];      /* p0, p1, radius: ndsHbBoxesMissed's order */
    int32_t p1[3];
    int32_t radius;
    u32 ok;
    /* Stamped each time the points are converted anew. */
    u32 gen;
} NDSHbAttackMemo;
/* An FTDamageColl is 11 words, so a victim's eleven colls take eleven
 * distinct slots of sixteen under (ptr >> 2) & 15; eight slots put three pairs
 * of one victim's colls on the same slot (P2-2p8, 2026-09-29: memo misses on
 * the gate 8,499 -> 2,150 a match). */
#define NDS_HB_DAMAGE_MEMO_SLOTS 16u
typedef struct NDSHbDamageMemo
{
    const FTDamageColl *damage;
    u32 bits[6];
    int32_t off[3];
    int32_t size[3];
    u32 ok;
    /* The world-axis box this coll's world gave it in epoch box_epoch
     * (box_valid; cleared whenever the entry is refilled): the test's own
     * pieces, so a re-test in the epoch runs the same arithmetic on them. */
    u32 box_valid;
    u32 box_epoch;
    const FTStruct *box_fp;
    u32 box_lock; /* 1 = built from the lock walk's world */
    int32_t box_center[3];
    int32_t box_sum_abs[3];
    int32_t box_inv_smin;
    int64_t box_ext0[3];
} NDSHbDamageMemo;
static NDSHbAttackMemo sNdsHbAttackMemo;
static NDSHbDamageMemo sNdsHbDamageMemo[NDS_HB_DAMAGE_MEMO_SLOTS];

/* The float test's own frame (P2-2p8, 2026-09-29). The world-axis test below
 * bounds the box by its world-aligned extents, which for a rotated joint are up
 * to sqrt(3) wider than the box; the tests it passes on to the float path
 * (654 a gate match, ~2.4 a P90-98 frame, each a soft-float world chain,
 * inverse and three sqrtf) are mostly such corner misses.
 *
 * The source takes both attack points into the joint's frame (the inverse of
 * W, minus the offset) and clips the segment against +/- (size + radius / s_k).
 * Both points beyond the same face of one local axis is a miss whatever the
 * clip loop then does: an x or y face shares an outcode bit and returns at the
 * loop's first test, and every point the loop clips lies on the segment, so
 * for a z face its final z outcodes still share the bit.
 *
 * No inverse is formed. With W's rows R_k and n_k = R_i x R_j ((k, i, j)
 * cyclic), local_k(p) = (p - t) . n_k / (R_k . n_k), so a point is beyond the
 * face local_k = h when (p - t) . n_k - h * det_k > 0 (det_k = R_k . n_k, made
 * positive by flipping n_k), and that difference over |n_k| is its world
 * distance to the face plane. Requiring it to exceed NDS_HB_MARGIN_Q12 *
 * |n_k|_1 keeps the world-axis test's four-unit margin; h uses the table bound
 * on 1/s_k, which is never below the float's. Values outside the guards
 * decline. */
__attribute__((used)) volatile u32 gNdsHbLocalRejects;

static int ndsHbRejectLocal(const NDSCfxMtx *w, const int32_t off[3],
                              const int32_t size[3], int32_t radius,
                              const int32_t p0[3], const int32_t p1[3])
{
    static const u8 next[3] = { 1u, 2u, 0u };
    static const u8 prev[3] = { 2u, 0u, 1u };
    int32_t s2[3];
    int64_t v0[3];
    int64_t v1[3];
    u32 k;
    u32 c;

    if (ndsCfxRowScales(w, s2, NULL, NULL, NULL) == 0)
    {
        return 0;
    }
    for (c = 0u; c < 3u; c++)
    {
        v0[c] = (int64_t)p0[c] - w->t[c];
        v1[c] = (int64_t)p1[c] - w->t[c];
    }
    for (k = 0u; k < 3u; k++)
    {
        const u32 i = next[k];
        const u32 j = prev[k];
        int64_t n[3];
        int64_t n1 = 0;
        int64_t det;
        int64_t num0;
        int64_t num1;
        int64_t reach;
        int64_t hi;
        int64_t lo;
        int64_t thr;

        for (c = 0u; c < 3u; c++)
        {
            const u32 a = next[c];
            const u32 b = prev[c];

            n[c] = ndsCfxShr((int64_t)w->r[i][a] * w->r[j][b] -
                                   (int64_t)w->r[i][b] * w->r[j][a],
                               NDS_CFX_ROT_BITS);
        }
        det = ndsCfxShr((int64_t)w->r[k][0] * n[0] +
                              (int64_t)w->r[k][1] * n[1] +
                              (int64_t)w->r[k][2] * n[2],
                          NDS_CFX_ROT_BITS);
        if (det < 0)
        {
            det = -det;
            n[0] = -n[0];
            n[1] = -n[1];
            n[2] = -n[2];
        }
        /* det > 2^-10 at Q26 and below 2^7; |n| below 2^4 (Q26). */
        if ((det < ((int64_t)1 << 16)) || (det >= ((int64_t)1 << 33)))
        {
            return 0;
        }
        for (c = 0u; c < 3u; c++)
        {
            const int64_t m = (n[c] < 0) ? -n[c] : n[c];

            if (m >= ((int64_t)1 << 30))
            {
                return 0;
            }
            n1 += m;
        }
        /* size + radius / s_k, the radius term rounded up (Q12). */
        reach = (int64_t)size[k] +
                (((int64_t)radius * ndsHbInvSqrtQ26((uint32_t)s2[k]) +
                  (((int64_t)1 << NDS_CFX_ROT_BITS) - 1)) >>
                 NDS_CFX_ROT_BITS);
        hi = (int64_t)off[k] + reach;
        lo = (int64_t)off[k] - reach;
        if ((hi >= ((int64_t)1 << 26)) || (hi <= -((int64_t)1 << 26)) ||
            (lo >= ((int64_t)1 << 26)) || (lo <= -((int64_t)1 << 26)))
        {
            return 0;
        }
        num0 = v0[0] * n[0] + v0[1] * n[1] + v0[2] * n[2];
        num1 = v1[0] * n[0] + v1[1] * n[1] + v1[2] * n[2];
        thr = (int64_t)NDS_HB_MARGIN_Q12 * n1;
        if (((num0 - hi * det) > thr) && ((num1 - hi * det) > thr))
        {
            return 1;
        }
        if (((lo * det - num0) > thr) && ((lo * det - num1) > thr))
        {
            return 1;
        }
    }
    return 0;
}

/* World matrix of `joint`: func_ovl2_800EDBA4's walk (is_use_animlocks FALSE)
 * -- up to the first ancestor with a latched world or to the root -- composed in
 * fixed point, with each composed level cached for this latch epoch.
 *
 * Returns the joint's world -- in the joint's cache slot, or in *scratch when
 * the walk stopped on a latched world at the joint itself -- or NULL to
 * decline; *slot_out is the joint's slot when the world is in one. The slot is
 * checked before the DObj's FTParts is read, each level is composed straight
 * into its slot, and a slot's tag is cleared before its world is written, so a
 * failed build never leaves a tag on a stale world (P2-2p8, 2026-09-29: the
 * previous walk read FTParts first and copied every level three times). */
NDS_SMALL
static const NDSCfxMtx *ndsHbWorldOf(DObj *joint, NDSCfxMtx *scratch,
                                        NDSHbWorld **slot_out)
{
    DObj *chain[NDS_HB_CHAIN_MAX];
    const FTParts *chain_parts[NDS_HB_CHAIN_MAX];
    const u32 epoch = gNdsHurtboxLatchEpoch;
    const NDSCfxMtx *acc;
    NDSHbWorld *slot;
    DObj *cursor = joint;
    s32 depth = 0;

    *slot_out = NULL;
    for (;;)
    {
        const FTParts *parts;

        slot = ndsHbSlot(cursor);
        if ((slot->dobj == cursor) && (slot->epoch == epoch) &&
            (slot->lock == 0u))
        {
            acc = &slot->world;
            break;
        }
        parts = ftGetParts(cursor);
        if (parts == NULL)
        {
            return NULL;
        }
        if (parts->unk_dobjtrans_0x5 != 0)
        {
            if (ndsCfxLoadF32(scratch,
                                (float (*)[4])parts->mtx_translate) == 0)
            {
                return NULL;
            }
            if (depth == 0)
            {
                return scratch;
            }
            acc = scratch;
            break;
        }
        if (cursor->parent == DOBJ_PARENT_NULL)
        {
            /* The root's world is its local (gmCollisionCopyMatrix). */
            slot = ndsHbSlotToWrite(slot);
            slot->dobj = NULL;
            if (ndsHbLocal(&slot->world, cursor, parts) == 0)
            {
                return NULL;
            }
            ndsHbTag(slot, cursor, epoch, 0u);
            acc = &slot->world;
            break;
        }
        if (depth >= NDS_HB_CHAIN_MAX)
        {
            return NULL;
        }
        chain[depth] = cursor;
        chain_parts[depth] = parts;
        depth++;
        cursor = cursor->parent;
    }
    while (depth > 0)
    {
        NDSCfxMtx local;

        depth--;
        cursor = chain[depth];
        slot = ndsHbSlotToWrite(ndsHbSlot(cursor));
        if (ndsHbLocal(&local, cursor, chain_parts[depth]) == 0)
        {
            return NULL;
        }
        /* Compose reads lhs into a temp before writing dst, so acc may be
         * this very slot (a parent on the same slot). */
        slot->dobj = NULL;
        if (NDS_HB_COMPOSE(&slot->world, acc, &local) == 0)
        {
            return NULL;
        }
        ndsHbTag(slot, cursor, epoch, 0u);
        acc = &slot->world;
    }
    *slot_out = slot;
    return acc;
}

#if NDS_JOINT_RESIDENT
/* P2-2p8 (2026-10-05, owner: "Software floating point should not exist,
 * fixed point only"): the animation-lock chain in fixed point. A fighter whose
 * motion sets is_use_animlocks (every Yoshi motion) composes its joints the
 * source's other way (gm/gmcollision.c:396-447): each local is
 * gmCollisionSetMatrixNcs -- the rotation's rows scaled by the joint's
 * accumulated scale (its own scale times its parent's) and its columns divided
 * by the parent's -- and that accumulated scale, not the world's row lengths,
 * is the vec_scale the hurtbox test divides the radius by. Lock fighters
 * declined to the float chain here; for four Yoshis the census put that chain
 * at ~57K soft-float ticks a frame (artifacts/performance/
 * 2026-10-05_float-census). Scales at Q16; the column divide is one hardware
 * reciprocal an axis. `parent` is NULL at the topology root, whose local takes
 * no parent scale. 0 = a value outside the guards (the float chain decides). */
/* 2^32 / scale for a parent's accumulated scale at Q16, memoized per axis
 * as the lean builder's (perf, 2026-10-18): a scaled chain carries one
 * accumulated scale down most of its joints. */
static int32_t sNdsHbLockInvIn[3];
static int32_t sNdsHbLockInvOut[3];

static inline int32_t ndsHbLockInv(u32 axis, int32_t scale)
{
    if (scale != sNdsHbLockInvIn[axis])
    {
        sNdsHbLockInvOut[axis] =
            (int32_t)NDS_CFX_DIV64((int64_t)1 << 32, scale);
        sNdsHbLockInvIn[axis] = scale;
    }
    return sNdsHbLockInvOut[axis];
}

static int NDS_SMALL ndsHbLocalLock(NDSCfxMtx *dst, int32_t nscale[3],
                            const DObj *dobj, const int32_t parent[3])
{
    const f32 scale[3] = { dobj->scale.vec.f.x, dobj->scale.vec.f.y,
                           dobj->scale.vec.f.z };
    const f32 translate[3] = { dobj->translate.vec.f.x,
                               dobj->translate.vec.f.y,
                               dobj->translate.vec.f.z };
    const u16 *half = gNdsFtrLeanSinHalf;
    s32 ix;
    s32 iy;
    s32 iz;
    s32 sx;
    s32 cx;
    s32 sy;
    s32 cy;
    s32 sz;
    s32 cz;
    s32 sxsy;
    s32 cxsy;
    s32 rot[3][3]; /* Q30 */
    int32_t inv[3]; /* Q16 reciprocals of the parent's accumulated scale */
    u32 row;
    u32 col;

    if ((half == NULL) || (half[0x3ff] == 0u))
    {
        half = gSYSinTable;
    }
    if ((ndsHbAngleIndex(dobj->rotate.vec.f.x, &ix) == 0) ||
        (ndsHbAngleIndex(dobj->rotate.vec.f.y, &iy) == 0) ||
        (ndsHbAngleIndex(dobj->rotate.vec.f.z, &iz) == 0))
    {
        return 0;
    }
    for (row = 0u; row < 3u; row++)
    {
        int32_t s = ndsHbToFixed(scale[row], 16u);

        if ((s == NDS_COLLISION_F32_OVERFLOW) || (s <= 0) ||
            (s >= (INT32_C(16) << 16)))
        {
            return 0;
        }
        if (parent != NULL)
        {
            /* The source spins on a zero divisor (gcSetMatrixNcs). */
            if ((parent[row] <= 0) || (parent[row] >= (INT32_C(16) << 16)))
            {
                return 0;
            }
            /* A unit parent scale (most of a lock chain) leaves s as it is
             * and has the reciprocal 2^16 exactly: no divide. */
            if (parent[row] == (INT32_C(1) << 16))
            {
                inv[row] = INT32_C(1) << 16;
            }
            else
            {
                s = (int32_t)(((int64_t)s * parent[row]) >> 16);
                if (s <= 0)
                {
                    return 0;
                }
                inv[row] = ndsHbLockInv(row, parent[row]);
            }
        }
        nscale[row] = s;
    }
    sx = ndsHbSinQ15(half, ix);
    cx = ndsHbSinQ15(half, ix + 0x400);
    sy = ndsHbSinQ15(half, iy);
    cy = ndsHbSinQ15(half, iy + 0x400);
    sz = ndsHbSinQ15(half, iz);
    cz = ndsHbSinQ15(half, iz + 0x400);
    sxsy = sx * sy;
    cxsy = cx * sy;
    rot[0][0] = cy * cz;
    rot[0][1] = cy * sz;
    rot[0][2] = -sy * (1 << 15);
    rot[1][0] = (s32)(((s64)sxsy * cz) >> 15) - (cx * sz);
    rot[1][1] = (s32)(((s64)sxsy * sz) >> 15) + (cx * cz);
    rot[1][2] = sx * cy;
    rot[2][0] = (s32)(((s64)cxsy * cz) >> 15) + (sx * sz);
    rot[2][1] = (s32)(((s64)cxsy * sz) >> 15) - (sx * cz);
    rot[2][2] = cx * cy;
    for (row = 0u; row < 3u; row++)
    {
        for (col = 0u; col < 3u; col++)
        {
            /* Q30 x Q16 >> 20 -> Q26 (the row's scale), then x Q16 >> 16
             * (the column's 1/parent scale). */
            int64_t cell = ndsCfxShr((int64_t)rot[row][col] * nscale[row],
                                       20u);

            if (parent != NULL)
            {
                cell = ndsCfxShr(cell * inv[col], 16u);
            }
            if ((cell > (int64_t)NDS_CFX_ROT_MAX) ||
                (cell < -(int64_t)NDS_CFX_ROT_MAX))
            {
                return 0;
            }
            dst->r[row][col] = (int32_t)cell;
        }
    }
    for (col = 0u; col < 3u; col++)
    {
        const int32_t t = ndsHbToFixed(translate[col], NDS_CFX_POS_BITS);

        if ((t == NDS_COLLISION_F32_OVERFLOW) ||
            (ndsCfxAbs32(t) >= NDS_CFX_POS_MAX))
        {
            return 0;
        }
        dst->t[col] = t;
    }
    return 1;
}

/* func_ovl2_800EDBA4's lock walk (gm/gmcollision.c:396-447) in fixed point:
 * up to the first ancestor with a lock world of this epoch (its accumulated
 * scale cached beside it) or one the source latched (its vec_scale latched with
 * it), or to the root; then each child's lock local carried into its parent's
 * world. *nscale_out is the joint's accumulated scale at Q16. */
NDS_SMALL
static const NDSCfxMtx *ndsHbWorldOfLock(DObj *joint, NDSCfxMtx *scratch,
                                            NDSHbWorld **slot_out,
                                            int32_t nscale_out[3])
{
    DObj *chain[NDS_HB_CHAIN_MAX];
    const u32 epoch = gNdsHurtboxLatchEpoch;
    const NDSCfxMtx *acc;
    const int32_t *acc_scale;
    int32_t latched_scale[3];
    NDSHbWorld *slot;
    DObj *cursor = joint;
    s32 depth = 0;
    u32 c;

    *slot_out = NULL;
    for (;;)
    {
        const FTParts *parts;

        slot = ndsHbSlot(cursor);
        if ((slot->dobj == cursor) && (slot->epoch == epoch) &&
            (slot->lock != 0u))
        {
            acc = &slot->world;
            acc_scale = slot->nscale;
            break;
        }
        parts = ftGetParts(cursor);
        if (parts == NULL)
        {
            return NULL;
        }
        if (parts->unk_dobjtrans_0x5 != 0)
        {
            /* Latched by the source's own walk this tick: its world, and the
             * accumulated scale that walk latched with it (0x6). */
            if ((parts->unk_dobjtrans_0x6 == 0) ||
                (ndsCfxLoadF32(scratch,
                                 (float (*)[4])parts->mtx_translate) == 0))
            {
                return NULL;
            }
            latched_scale[0] = ndsHbToFixed(parts->vec_scale.x, 16u);
            latched_scale[1] = ndsHbToFixed(parts->vec_scale.y, 16u);
            latched_scale[2] = ndsHbToFixed(parts->vec_scale.z, 16u);
            for (c = 0u; c < 3u; c++)
            {
                if ((latched_scale[c] == NDS_COLLISION_F32_OVERFLOW) ||
                    (latched_scale[c] <= 0))
                {
                    return NULL;
                }
            }
            acc = scratch;
            acc_scale = latched_scale;
            if (depth == 0)
            {
                for (c = 0u; c < 3u; c++)
                {
                    nscale_out[c] = acc_scale[c];
                }
                return acc;
            }
            break;
        }
        if (cursor->parent == DOBJ_PARENT_NULL)
        {
            slot = ndsHbSlotToWrite(slot);
            slot->dobj = NULL;
            if (ndsHbLocalLock(&slot->world, slot->nscale, cursor, NULL) ==
                0)
            {
                return NULL;
            }
            ndsHbTag(slot, cursor, epoch, 1u);
            acc = &slot->world;
            acc_scale = slot->nscale;
            break;
        }
        if (depth >= NDS_HB_CHAIN_MAX)
        {
            return NULL;
        }
        chain[depth] = cursor;
        depth++;
        cursor = cursor->parent;
    }
    while (depth > 0)
    {
        NDSCfxMtx local;
        int32_t scale[3];

        depth--;
        cursor = chain[depth];
        slot = ndsHbSlotToWrite(ndsHbSlot(cursor));
        if (ndsHbLocalLock(&local, scale, cursor, acc_scale) == 0)
        {
            return NULL;
        }
        /* As above, acc (and acc_scale) may be this very slot. */
        slot->dobj = NULL;
        if (NDS_HB_COMPOSE(&slot->world, acc, &local) == 0)
        {
            return NULL;
        }
        for (c = 0u; c < 3u; c++)
        {
            slot->nscale[c] = scale[c];
        }
        ndsHbTag(slot, cursor, epoch, 1u);
        acc = &slot->world;
        acc_scale = slot->nscale;
    }
    for (c = 0u; c < 3u; c++)
    {
        nscale_out[c] = acc_scale[c];
    }
    *slot_out = slot;
    return acc;
}
#endif /* NDS_JOINT_RESIDENT */

/* The attack's two points and radius, as ndsHbVec / the radius conversion
 * give them; NULL when any is out of range. */
NDS_SMALL
static const NDSHbAttackMemo *ndsHbAttackPoints(const Vec3f *pos_curr,
                                                     const Vec3f *pos_prev,
                                                     f32 attack_size)
{
    NDSHbAttackMemo *m = &sNdsHbAttackMemo;
    const u32 b0 = ndsHbBits(pos_curr->x);
    const u32 b1 = ndsHbBits(pos_curr->y);
    const u32 b2 = ndsHbBits(pos_curr->z);
    const u32 b3 = ndsHbBits(pos_prev->x);
    const u32 b4 = ndsHbBits(pos_prev->y);
    const u32 b5 = ndsHbBits(pos_prev->z);
    const u32 b6 = ndsHbBits(attack_size);

    if (((b0 ^ m->bits[0]) | (b1 ^ m->bits[1]) | (b2 ^ m->bits[2]) |
         (b3 ^ m->bits[3]) | (b4 ^ m->bits[4]) | (b5 ^ m->bits[5]) |
         (b6 ^ m->bits[6])) != 0u)
    {
        const int32_t radius =
            ndsCollisionF32ToFixed(attack_size, NDS_CFX_POS_BITS);

        m->ok = ((radius != NDS_COLLISION_F32_OVERFLOW) &&
                 (ndsCfxAbs32(radius) < NDS_CFX_POS_MAX) &&
                 (ndsHbVec(m->p0, pos_curr) != 0) &&
                 (ndsHbVec(m->p1, pos_prev) != 0)) ? 1u : 0u;
        m->radius = radius;
        m->gen++;
        m->bits[0] = b0; m->bits[1] = b1; m->bits[2] = b2; m->bits[3] = b3;
        m->bits[4] = b4; m->bits[5] = b5; m->bits[6] = b6;
    }
    return (m->ok != 0u) ? m : NULL;
}

/* The damage box's offset and size in Q12; NULL when either is out of range. */
NDS_SMALL
static NDSHbDamageMemo *ndsHbDamageBox(const FTDamageColl *damage)
{
    NDSHbDamageMemo *m =
        &sNdsHbDamageMemo[((u32)(uintptr_t)damage >> 2) &
                            (NDS_HB_DAMAGE_MEMO_SLOTS - 1u)];
    const u32 b0 = ndsHbBits(damage->offset.x);
    const u32 b1 = ndsHbBits(damage->offset.y);
    const u32 b2 = ndsHbBits(damage->offset.z);
    const u32 b3 = ndsHbBits(damage->size.x);
    const u32 b4 = ndsHbBits(damage->size.y);
    const u32 b5 = ndsHbBits(damage->size.z);

    if ((m->damage != damage) ||
        (((b0 ^ m->bits[0]) | (b1 ^ m->bits[1]) | (b2 ^ m->bits[2]) |
          (b3 ^ m->bits[3]) | (b4 ^ m->bits[4]) | (b5 ^ m->bits[5])) != 0u))
    {
        m->ok = ((ndsHbVec(m->off, &damage->offset) != 0) &&
                 (ndsHbVec(m->size, &damage->size) != 0)) ? 1u : 0u;
        m->damage = damage;
        m->bits[0] = b0; m->bits[1] = b1; m->bits[2] = b2;
        m->bits[3] = b3; m->bits[4] = b4; m->bits[5] = b5;
        m->box_valid = 0u;
    }
    return (m->ok != 0u) ? m : NULL;
}

/* THE VICTIM'S BOXES, all at once (2026-12-21). One attack is tried against
 * every hurtbox of a fighter in turn (ftmain.c's three searches), and each try
 * walked and composed its joint at Q26 and placed its box before the axes
 * separated the two: ~1,700 ticks a hurtbox, ~19K an attack within range of a
 * fighter, on the frames that are the slowest already. Here the first try
 * places all of the victim's boxes, on a skeleton composed once in 16-bit
 * rotations, and the attack is held against the lot: on the world's axes, then
 * on the box's own (ndsHbRejectLocal's faces). Against a box neither separates
 * its way is clipped (ndsHbBoxClip). What comes within four units of that box's
 * surface is asked of an exact one (ndsHbBoxOfWorld), and what comes within a
 * quarter of a unit of that, of the narrow test.
 *
 * The angles index the sine table exactly as ndsHbLocalFromDObj's do; what
 * differs from the worlds the narrow test decides on is the products' rounding
 * to Q14, a fraction of a unit at the end of the longest chain.
 *
 * The root's scale is uniform (a fighter's size) and is kept out of the
 * skeleton. The plain walk and the animation-lock walk give one world and one
 * radius divisor where the joints below it are unscaled, so a lock fighter gets
 * boxes there and nowhere else. A joint the source's own walk has been over is
 * composed from the local it left (on the lock walk it is not); any value
 * outside the guards leaves the hurtboxes below it to ndsHbBoxOfWorld, and to
 * the tests below where that has none either.
 *
 * NONE OF THEM WHERE THE FIGHTER IS OUT OF REACH (2026-12-22). The source's own
 * range is wide: four placings in five ended with every box 200 units and more
 * from the attack. However the joints below the hip are turned, no hurtbox is
 * farther from it than the bones between are long: their lengths are summed,
 * which composes nothing, and an attack beyond that misses them all. Asking all
 * the joints for them costs as much as half the boxes, though, so it is done
 * only for an attack farther from the hip than the sum was last (24 December). */
#define NDS_HB_VICTIM_NODES 26u
#define NDS_HB_VICTIM_BOXES 11u
#define NDS_HB_Q14_ONE (1 << 14)
/* 4,096 units at Q14: no bone, hurtbox offset or size comes near it, and a
 * chain of them stays inside a word at Q12. */
#define NDS_HB_BONE_MAX (1 << 26)
/* What a column of a node's rows may measure: turning rows keeps it, so every
 * cell below stays in 16 bits. */
#define NDS_HB_COLUMN_MAX 31000

typedef struct NDSHbVictimBox
{
    int32_t center[3];  /* twice the center, Q12 */
    int32_t half[3];    /* twice the half extent and margin, Q12 */
    int32_t grow[3];    /* the extent a unit of radius adds, Q13 */
    int32_t face[3];    /* half its faces' distances and margin, Q12 */
    int16_t axis[3][3]; /* its faces' normals, Q14, no longer than one. A box
                         * on scaled rows has the rows here until its normals
                         * are asked for (face[0] negated), and face[0] 0 when
                         * they give none */
    int16_t lean[3];    /* what of the radius counts along them, Q14: all of it,
                         * but for ndsHbBoxOfWorld's where they lean over */
} NDSHbVictimBox;

/* src/nds/nds_hurtbox_arm.s, whose offsets these and nds_hurtbox_node.h's are. */
int ndsHbBoxMake(NDSHbVictimBox *box, const NDSHbNode *node,
                 const FTDamageColl *coll, const NDSHbRoot *root);
u32 ndsHbBoxesMissed(const NDSHbVictimBox *box, u32 boxes, const int32_t *p0);
#define NDS_HB_AT(type, field, offset) \
    _Static_assert(offsetof(type, field) == (offset), #type "." #field)
NDS_HB_AT(NDSHbNode, r, 12);
NDS_HB_AT(NDSHbNode, dobj, 48);
NDS_HB_AT(NDSHbVictimBox, half, 12);
NDS_HB_AT(NDSHbVictimBox, grow, 24);
NDS_HB_AT(NDSHbVictimBox, face, 36);
NDS_HB_AT(NDSHbVictimBox, axis, 48);
_Static_assert(sizeof(NDSHbVictimBox) == 72u, "NDSHbVictimBox size");
NDS_HB_AT(NDSHbRoot, scale, 12);
NDS_HB_AT(NDSHbAttackMemo, p1, offsetof(NDSHbAttackMemo, p0) + 12);
NDS_HB_AT(NDSHbAttackMemo, radius, offsetof(NDSHbAttackMemo, p0) + 24);
NDS_HB_AT(DObj, translate.vec.f, 0x1c);
NDS_HB_AT(DObj, rotate.vec.f, 0x30);
NDS_HB_AT(DObj, scale.vec.f, 0x40);
NDS_HB_AT(FTParts, transform_update_mode, 0);
NDS_HB_AT(FTParts, unk_dobjtrans_0x10, 0x10);
NDS_HB_AT(FTDamageColl, offset, 0x14);
NDS_HB_AT(FTDamageColl, size, 0x20);
_Static_assert(NDS_HB_MARGIN_Q12 == (4 << 12), "the kernel's MARGIN");

/* What a fighter's hurtboxes hang on, kept: the joints from the root to each of
 * them, parents first, as the walk up from the hurtboxes finds them. It stands
 * until the fighter's joints or hurtboxes change (ndsHbFighterChanged). `hip` is
 * the last joint that every hurtbox hangs below; before it are its parents. */
#define NDS_HB_PLAN_NONE 0xffu
typedef struct NDSHbPlan
{
    const FTStruct *fp;                     /* NULL: to be made */
    u8 nodes;                               /* 0: nothing can be placed */
    u8 hip;
    u8 box[NDS_HB_VICTIM_BOXES];            /* a hurtbox's joint, or NONE */
    u8 parent[NDS_HB_VICTIM_NODES];
    u8 whole;                               /* every hurtbox has its joint */
    int32_t reach;                          /* ndsHbPlanReach's, when it was
                                             * last asked for; 0: never */
    u16 corner[NDS_HB_VICTIM_NODES];        /* the farthest corner of a joint's
                                             * hurtboxes from it, Q4 */
    const DObj *dobj[NDS_HB_VICTIM_NODES];
    const FTParts *parts[NDS_HB_VICTIM_NODES];
} NDSHbPlan;
static NDSHbPlan sNdsHbPlans[GMCOMMON_PLAYERS_MAX];

typedef struct NDSHbVictim
{
    const FTStruct *fp;
    u32 epoch;
    sb32 lock;          /* fp->is_use_animlocks */
    u32 boxes;          /* bit i: box[i] is fp->damage_colls[i]'s */
    u32 scaled;         /* bit i: box[i]'s normals are still to be made */
    u32 plain;          /* bit i: box[i] is no larger than the hurtbox */
    u32 exact;          /* bit i: box[i] is ndsHbBoxOfWorld's */
    u32 aloof;          /* bit i: and keeps four units off, not a quarter */
    u32 tried;          /* bit i: it has been asked for one */
    u32 askew;          /* a joint was made that is not only turned */
    u32 attack;         /* the attack points `missed` is for (their gen) */
    u32 is_point;       /* ...and whether the first of them is all of it */
    u32 known;          /* bit i: `missed` speaks of hurtbox i */
    u32 missed;         /* bit i: that attack certainly misses hurtbox i */
    u32 hit;            /* bit i: it certainly hits hurtbox i */
    NDSHbPlan *plan;
    u32 placed;         /* the boxes are made, as far as they can be */
    u32 wide;           /* their axes may be askew */
    int32_t reach;      /* no hurtbox is farther from the hip (Q4, in the
                         * world); -1: not known; NDS_HB_REACH_OPEN: not
                         * asked for yet */
    int32_t middle[3];  /* twice the hip's place, Q4 */
    NDSHbNode hip;      /* its dobj NULL: none */
    NDSHbRoot root;
    NDSHbVictimBox box[NDS_HB_VICTIM_BOXES];
} NDSHbVictim;
#define NDS_HB_REACH_OPEN (-2)
static NDSHbVictim sNdsHbVictim;
NDSHbPair gNdsHbPair;
u32 gNdsHbSearch = 1u;

/* a * b of two values within 16 bits, and (a * b) >> 16 of a word and one. */
#define NDS_HB_MUL16(a, b) ((s32)(int16_t)(a) * (int16_t)(b))

static inline s32 ndsHbMulWord(int32_t a, s32 b)
{
    s32 product;

    __asm__("smulwb %0, %1, %2" : "=r"(product) : "r"(a), "r"(b));
    return product;
}

/* A float's bits at Q`q`, truncated; sets *bad at 2^(31 - q) and up. */
static inline int32_t ndsHbQ(u32 bits, u32 q, u32 *bad)
{
    const int32_t shift = (int32_t)(158u - q) - (int32_t)((bits >> 23) & 0xffu);
    u32 m;

    if (shift <= 0)
    {
        *bad = 1u;
        return 0;
    }
    m = (shift < 32) ? (((bits << 8) | 0x80000000u) >> shift) : 0u;
    return ((bits & 0x80000000u) != 0u) ? -(int32_t)m : (int32_t)m;
}

/* A row's square from 1/128 short of one to 1/512 over: the kernel's UNIT. */
static inline int ndsHbRowIsUnit(const int32_t *r)
{
    const u32 square = (u32)NDS_HB_MUL16(r[0], r[0]) +
        (u32)NDS_HB_MUL16(r[1], r[1]) + (u32)NDS_HB_MUL16(r[2], r[2]);

    return ((square - 0x0fe00000u) <= 0x00280000u) ? 1 : 0;
}

/* The ends of ndsHbNodeMake for a joint whose rows are more than turned: a
 * scaled one (`dobj`'s, up to four: more would blow up the rounding of a parent
 * that is flat; none on the animation-lock walk), and one on a cached local. 0 =
 * no boxes below it but ndsHbBoxOfWorld's. */
int ndsHbNodeColumns(const NDSHbNode *node)
{
    u32 c;

    /* A joint whose parents are only turned is as well if its rows are of one;
     * so while none was marked, no box is askew. */
    for (c = 0u; c < 3u; c++)
    {
        if (ndsHbRowIsUnit(node->r[c]) == 0)
        {
            sNdsHbVictim.askew = 1u;
        }
    }
    for (c = 0u; c < 3u; c++)
    {
        const int32_t a = node->r[0][c];
        const int32_t b = node->r[1][c];
        const int32_t d = node->r[2][c];

        if ((ndsCfxAbs32(a) > NDS_HB_COLUMN_MAX) ||
            (ndsCfxAbs32(b) > NDS_HB_COLUMN_MAX) ||
            (ndsCfxAbs32(d) > NDS_HB_COLUMN_MAX) ||
            (((u32)(a * a) + (u32)(b * b) + (u32)(d * d)) >
             (u32)(NDS_HB_COLUMN_MAX * NDS_HB_COLUMN_MAX)))
        {
            return 0;
        }
    }
    return 1;
}

int NDS_SMALL ndsHbNodeScale(NDSHbNode *node, const DObj *dobj, sb32 lock)
{
    u32 bad = 0u;
    u32 row;
    u32 c;

    for (row = 0u; row < 3u; row++)
    {
        const s32 scale =
            ndsHbQ(ndsHbBits((&dobj->scale.vec.f.x)[row]), 14u, &bad);

        /* Within 2^-12 of one is one: a motion's rounding. */
        if ((u32)(scale - (NDS_HB_Q14_ONE - 4)) <= 8u)
        {
            continue;
        }
        if ((bad != 0u) || (lock != FALSE) || (scale <= 0) ||
            (scale > (4 * NDS_HB_Q14_ONE)))
        {
            return 0;
        }
        for (c = 0u; c < 3u; c++)
        {
            node->r[row][c] = (int32_t)
                (((int64_t)node->r[row][c] * scale) >> 14);
        }
    }
    return ndsHbNodeColumns(node);
}

/* ndsHbNodeMake for a root the source's own walk has been over this tick (a
 * shield's test, a grab's): from the local it left, without the size. The DObj
 * is asked for that alone, and a local that is of another has no node. */
int NDS_SMALL
ndsHbNodeRoot(NDSHbNode *node, const DObj *dobj, const FTParts *parts,
                  NDSHbRoot *root)
{
    const f32 (*const local)[4] = parts->unk_dobjtrans_0x10;
    u32 bad = 0u;
    const int32_t scale =
        ndsCfxAbs32(ndsHbQ(ndsHbBits(dobj->scale.vec.f.x), 14u, &bad));
    int32_t inverse;
    u32 row;
    u32 c;

    if ((bad != 0u) || (scale < (NDS_HB_Q14_ONE / 4)) ||
        (scale >= (2 * NDS_HB_Q14_ONE)))
    {
        return 0;
    }
    inverse = NDS_CFX_DIV64((int64_t)1 << 28, scale);
    for (row = 0u; row < 3u; row++)
    {
        int32_t square = 0;

        for (c = 0u; c < 3u; c++)
        {
            const int32_t cell = (int32_t)
                (((int64_t)ndsHbQ(ndsHbBits(local[row][c]), 14u, &bad) *
                  inverse) >> 14);

            if (ndsCfxAbs32(cell) > (NDS_HB_Q14_ONE + 64))
            {
                return 0;
            }
            node->r[row][c] = cell;
            square += cell * cell;
        }
        if (ndsCfxAbs32(square - (NDS_HB_Q14_ONE * NDS_HB_Q14_ONE)) > (1 << 20))
        {
            return 0;
        }
    }
    for (c = 0u; c < 3u; c++)
    {
        node->at[c] = 0;
        root->at[c] = ndsHbQ(ndsHbBits(local[3][c]), NDS_CFX_POS_BITS, &bad);
        if (ndsCfxAbs32(root->at[c]) >= (1 << 28))
        {
            return 0;
        }
    }
    root->scale = scale;
    return (bad == 0u) ? 1 : 0;
}

/* The rest of ndsHbBoxMake for rows that are scaled: the radius counts over the
 * shortest of them. 0 = no box. */
static int NDS_SMALL
ndsHbBoxScale(NDSHbVictimBox *box, const NDSHbNode *node)
{
    int32_t least = INT32_MAX;
    int32_t inv_scale;
    u32 row;
    u32 c;

    for (row = 0u; row < 3u; row++)
    {
        const int32_t *r = node->r[row];
        /* At Q26, each square rounded down. */
        const int32_t s2 = (NDS_HB_MUL16(r[0], r[0]) >> 2) +
            (NDS_HB_MUL16(r[1], r[1]) >> 2) + (NDS_HB_MUL16(r[2], r[2]) >> 2);

        least = (s2 < least) ? s2 : least;
    }
    if (least < NDS_CFX_S2_MIN)
    {
        return 0;
    }
    /* 1/s_min at Q14, rounded up. */
    inv_scale = (ndsHbInvSqrtQ26((uint32_t)least) >> 12) + 2;
    for (c = 0u; c < 3u; c++)
    {
        const int32_t grow =
            (int32_t)(((int64_t)box->grow[c] * inv_scale) >> 14) + 1;

        if (grow > 0x7fff)
        {
            return 0;
        }
        box->grow[c] = grow;
    }
    box->face[0] = -box->face[0];
    return 1;
}

/* The faces of a box on scaled rows, which its joint's parents may have sheared:
 * the normals are the rows' cross products, and a face stands off by its row's
 * part along them (ndsHbRejectLocal's terms). The radius adds itself: a row's
 * length over itself, or less where they are sheared. The table's 1/|n| is up
 * to 1.56% over, which a distance may be and a normal may not. */
static void NDS_SMALL ndsHbBoxFaces(NDSHbVictimBox *box)
{
    static const u8 next[3] = { 1u, 2u, 0u };
    static const u8 prev[3] = { 2u, 0u, 1u };
    int16_t r[3][3];
    u32 k;
    u32 c;

    __builtin_memcpy(r, box->axis, sizeof(r));
    box->face[0] = -box->face[0];
    for (k = 0u; k < 3u; k++)
    {
        const int16_t *a = r[next[k]];
        const int16_t *b = r[prev[k]];
        int32_t n[3];
        int32_t s2 = 0;
        int32_t det = 0;
        int32_t inv;

        for (c = 0u; c < 3u; c++)
        {
            n[c] = (NDS_HB_MUL16(a[next[c]], b[prev[c]]) >> 14) -
                (NDS_HB_MUL16(a[prev[c]], b[next[c]]) >> 14);
            if (n[c] != (int16_t)n[c])
            {
                box->face[0] = 0;
                return;
            }
            s2 += NDS_HB_MUL16(n[c], n[c]) >> 2;
            det += NDS_HB_MUL16(r[k][c], n[c]) >> 14;
        }
        if ((s2 < NDS_CFX_S2_MIN) || (s2 > NDS_CFX_S2_MAX))
        {
            box->face[0] = 0;
            return;
        }
        inv = ndsHbInvSqrtQ26((uint32_t)s2) >> 12;
        for (c = 0u; c < 3u; c++)
        {
            box->axis[k][c] = (int16_t)((((n[c] * inv) >> 14) * 16120) >> 14);
        }
        box->face[k] = (int32_t)(((int64_t)(box->face[k] -
                                            (NDS_HB_MARGIN_Q12 / 2)) *
                                  ((ndsCfxAbs32(det) + 4) * (inv + 1))) >>
                                 28) + (NDS_HB_MARGIN_Q12 / 2) + 4;
    }
}

void ndsHbFighterChanged(const FTStruct *fp)
{
    u32 i;

    for (i = 0u; i < ARRAY_COUNT(sNdsHbPlans); i++)
    {
        if (sNdsHbPlans[i].fp == fp)
        {
            sNdsHbPlans[i].fp = NULL;
        }
    }
}

/* No shorter than (x, y, z) is, Q4: the longest part and half the others.
 * 0xffff from 1,024 units on. */
static u32 ndsHbLength(const Vec3f *v)
{
    const f32 *part = &v->x;
    u32 sum = 0u;
    u32 most = 0u;
    u32 c;

    for (c = 0u; c < 3u; c++)
    {
        const u32 bits = ndsHbBits(part[c]) << 1;
        const u32 shift = 154u - (bits >> 24);
        u32 m;

        if ((bits >> 24) > 136u)
        {
            return 0xffffu;
        }
        m = (shift < 32u) ?
            ((((bits << 7) | 0x80000000u) >> shift) + 1u) : (bits != 0u);
        sum += m;
        most = (m > most) ? m : most;
    }
    return (sum + most + 1u) >> 1;
}

static void __attribute__((noinline, cold, optimize("Os")))
ndsHbPlanMake(NDSHbPlan *plan, const FTStruct *fp)
{
    u8 node_of[nFTPartsJointNumMax];    /* by joint id; 0: none yet, else its
                                         * node + 1 */
    u32 hip = NDS_HB_PLAN_NONE;
    u32 i;

    memset(plan, 0, sizeof(*plan));
    memset(plan->box, NDS_HB_PLAN_NONE, sizeof(plan->box));
    memset(node_of, 0, sizeof(node_of));
    plan->fp = fp;
    plan->whole = 1u;
    for (i = 0u; i < NDS_HB_VICTIM_BOXES; i++)
    {
        const FTDamageColl *coll = &fp->damage_colls[i];
        const DObj *chain[NDS_HB_CHAIN_MAX];
        const DObj *cursor = coll->joint;
        u32 node = NDS_HB_PLAN_NONE;
        u32 depth = 0u;
        u32 corner;

        /* The searches stop at the first hurtbox without a status, and none
         * gets one back. */
        if (coll->hitstatus == nGMHitStatusNone)
        {
            break;
        }
        for (;;)
        {
            const FTParts *parts = (cursor != NULL) ? ftGetParts(cursor) :
                NULL;

            if ((parts == NULL) || (parts->joint_id >= nFTPartsJointNumMax))
            {
                goto unplaced;
            }
            if (node_of[parts->joint_id] != 0u)
            {
                node = node_of[parts->joint_id] - 1u;
                if (plan->dobj[node] != cursor)
                {
                    goto unplaced;
                }
                break;
            }
            if ((depth >= NDS_HB_CHAIN_MAX) ||
                ((plan->nodes + depth) >= NDS_HB_VICTIM_NODES))
            {
                goto unplaced;
            }
            chain[depth++] = cursor;
            if (cursor->parent == DOBJ_PARENT_NULL)
            {
                break;
            }
            cursor = cursor->parent;
        }
        if ((node == NDS_HB_PLAN_NONE) && (plan->nodes != 0u))
        {
            /* Another root. */
            goto unplaced;
        }
        while (depth > 0u)
        {
            const u32 made = plan->nodes++;

            depth--;
            plan->dobj[made] = chain[depth];
            plan->parts[made] = ftGetParts(chain[depth]);
            plan->parent[made] = (u8)node;
            node_of[plan->parts[made]->joint_id] = (u8)(made + 1u);
            node = made;
        }
        plan->box[i] = (u8)node;
        corner = ndsHbLength(&coll->offset) + ndsHbLength(&coll->size);
        if (corner > 0xffffu)
        {
            corner = 0xffffu;
        }
        if (corner > plan->corner[node])
        {
            plan->corner[node] = (u16)corner;
        }
        /* The last joint this one and the hip so far both hang below: a
         * parent's number is the lower one. */
        if (hip == NDS_HB_PLAN_NONE)
        {
            hip = node;
        }
        while (hip != node)
        {
            if (hip > node)
            {
                hip = plan->parent[hip];
            }
            else
            {
                node = plan->parent[node];
            }
        }
        continue;
unplaced:
        plan->whole = 0u;
    }
    plan->hip = (u8)hip;
}

/* What a joint of the plan can add to the way to a hurtbox: *place from its
 * parent, and by how much it lengthens what hangs below it, Q12, one at least.
 * *wide is set by a scale, which may leave its children's axes askew. 0: not
 * known. */
static u32 NDS_SMALL
ndsHbStretch(const DObj *dobj, const FTParts *parts, sb32 lock,
             const Vec3f **place, u32 *wide)
{
    u32 most = 0x3f800000u;
    u32 bad = 0u;
    u32 row;
    u32 c;

    if (parts->transform_update_mode != 0)
    {
        /* The local the source holds: a rotation, by its rows' lengths. */
        const f32 (*const local)[4] = parts->unk_dobjtrans_0x10;

        for (row = 0u; row < 3u; row++)
        {
            u32 square = 0u;

            for (c = 0u; c < 3u; c++)
            {
                const int32_t cell = ndsHbQ(ndsHbBits(local[row][c]), 12u,
                                            &bad);

                if (ndsCfxAbs32(cell) > 4160)
                {
                    return 0u;
                }
                square += (u32)(cell * cell);
            }
            if (square > (4160u * 4160u))
            {
                return 0u;
            }
        }
        *place = (const Vec3f *)(const void *)local[3];
        return ((bad == 0u) && (lock == FALSE)) ? 4160u : 0u;
    }
    if (parts->unk_dobjtrans_0x5 != 0)
    {
        return 0u;
    }
    *place = &dobj->translate.vec.f;
    for (c = 0u; c < 3u; c++)
    {
        const u32 bits =
            ndsHbBits((&dobj->scale.vec.f.x)[c]) & 0x7fffffffu;

        /* Within 2^-12 of one, as ndsHbNodeScale takes it. */
        if ((bits - 0x3f7ff000u) <= 0x1800u)
        {
            continue;
        }
        /* Up to 8, as ndsHbLocalFromDObj; a small one only draws things nearer. */
        if ((lock != FALSE) || (bits > 0x41000000u))
        {
            return 0u;
        }
        *wide = 1u;
        most = (bits > most) ? bits : most;
    }
    return (u32)ndsHbQ(most, 12u, &bad) + 2u;
}

/* No hurtbox of the plan is farther from the hip, whatever its joints are turned
 * to (Q4, in the skeleton's own measure); -1: not known. */
static int32_t ndsHbPlanReach(const NDSHbPlan *plan, sb32 lock, u32 *wide)
{
    u32 reach[NDS_HB_VICTIM_NODES];
    u32 n;

    if (plan->whole == 0u)
    {
        return -1;
    }
    for (n = 0u; n < plan->nodes; n++)
    {
        reach[n] = plan->corner[n];
    }
    for (n = (u32)plan->nodes - 1u; n != 0u; n--)
    {
        const DObj *dobj = plan->dobj[n];
        const FTParts *parts = plan->parts[n];
        const u32 parent = plan->parent[n];
        const u32 at = (n > plan->hip) ? n : plan->hip;
        const Vec3f *place = &dobj->translate.vec.f;
        u32 stretch = 0x1002u;
        int32_t v[3];
        u32 far;

        /* Nearly every joint is only turned. */
        if ((parts->transform_update_mode != 0) ||
            (parts->unk_dobjtrans_0x5 != 0) ||
            (((ndsHbBits(dobj->scale.vec.f.x) ^ 0x3f800000u) |
              (ndsHbBits(dobj->scale.vec.f.y) ^ 0x3f800000u) |
              (ndsHbBits(dobj->scale.vec.f.z) ^ 0x3f800000u)) != 0u))
        {
            stretch = ndsHbStretch(dobj, parts, lock, &place, wide);
        }
        if ((stretch == 0u) || (reach[at] > 0xffffu) ||
            (dobj->parent != plan->dobj[parent]))
        {
            return -1;
        }
        far = ((reach[at] * stretch) >> 12) + 1u;
        if (n <= plan->hip)
        {
            /* The hip's place has these joints in it, and their scales. */
            reach[at] = far;
            continue;
        }
        if (ndsF32Truncs(&place->x, v, 3u) == 0)
        {
            return -1;
        }
        /* Its place is no farther than the longest part and half the others. */
        v[0] = ndsCfxAbs32(v[0]) + 1;
        v[1] = ndsCfxAbs32(v[1]) + 1;
        v[2] = ndsCfxAbs32(v[2]) + 1;
        far += (u32)(v[0] + v[1] + v[2]) * 8u;
        v[0] = (v[0] > v[1]) ? v[0] : v[1];
        far += (u32)((v[0] > v[2]) ? v[0] : v[2]) * 8u;
        reach[parent] = (far > reach[parent]) ? far : reach[parent];
    }
    return (reach[plan->hip] < 0xffffu) ? (int32_t)reach[plan->hip] : -1;
}

/* Joint `n` of the plan from its parent's node. A world the source holds without
 * a local is no node's. */
static inline int ndsHbNodeOf(NDSHbNode *node, const NDSHbNode *parent,
                              const NDSHbPlan *plan, u32 n, NDSHbVictim *v)
{
    const FTParts *parts = plan->parts[n];

    return ((parts->transform_update_mode == 0) &&
            (parts->unk_dobjtrans_0x5 != 0)) ? 0 :
        ndsHbNodeMake(node, parent, plan->dobj[n], parts, v->lock, &v->root);
}

/* A new victim: its skeleton down to the hip, and how far the hurtboxes can be
 * from there. The boxes wait for an attack within that. */
static void ndsHbVictimTake(NDSHbVictim *v, const FTStruct *fp, u32 epoch)
{
    NDSHbPlan *plan = &sNdsHbPlans[(u32)fp->player &
                                   (ARRAY_COUNT(sNdsHbPlans) - 1u)];
    NDSHbNode path[2];
    u32 n;
    u32 c;

    if (plan->fp != fp)
    {
        ndsHbPlanMake(plan, fp);
    }
    v->fp = fp;
    v->epoch = epoch;
    v->lock = fp->is_use_animlocks;
    v->boxes = 0u;
    v->scaled = 0u;
    v->plain = 0u;
    v->exact = 0u;
    v->aloof = 0u;
    v->tried = 0u;
    v->askew = 0u;
    v->attack = 0u;
    v->plan = plan;
    v->reach = -1;
    v->wide = 0u;
    v->placed = 1u;
    /* The table's DTCM half, filled at the fighters' first draw. */
    if ((gNdsFtrLeanSinHalf == NULL) || (gNdsFtrLeanSinHalf[0x3ff] == 0u) ||
        (plan->nodes == 0u))
    {
        return;
    }
    v->placed = 0u;
    v->hip.dobj = NULL;
    for (n = 0u; n <= plan->hip; n++)
    {
        if (ndsHbNodeOf(&path[n & 1u], (n != 0u) ? &path[~n & 1u] : NULL,
                        plan, n, v) == 0)
        {
            /* Every hurtbox hangs below it: ndsHbBoxOfWorld's, if anyone's. */
            return;
        }
        if ((n == 0u) && (plan->parts[0]->transform_update_mode == 0))
        {
            ndsHbNodeMirror(&path[0], plan->dobj[0]);
        }
    }
    v->hip = path[plan->hip & 1u];
    v->reach = NDS_HB_REACH_OPEN;
    for (c = 0u; c < 3u; c++)
    {
        v->middle[c] = (v->root.at[c] + (int32_t)
            (((int64_t)v->hip.at[c] * v->root.scale) >> 14)) >> 7;
    }
}

/* 1 = the attack `am` is farther from the hip than any hurtbox can be. The radius
 * widens a box by itself along each of the joint's axes: by sqrt(3) of it at a
 * corner, or by all three where they may be askew. */
static int ndsHbVictimFar(NDSHbVictim *v, const NDSHbAttackMemo *am)
{
    int64_t apart = 0;
    int32_t span = 0;
    int32_t most = 0;
    int64_t near;
    u32 c;

    if ((v->reach == -1) || (am->radius < 0) || (am->radius > NDS_HB_BONE_MAX))
    {
        return 0;
    }
    for (c = 0u; c < 3u; c++)
    {
        const int32_t d = (am->p0[c] >> 8) + (am->p1[c] >> 8) - v->middle[c];
        const int32_t s = ndsCfxAbs32((am->p0[c] >> 8) - (am->p1[c] >> 8)) + 1;

        apart += (int64_t)d * d;
        span += s;
        most = (s > most) ? s : most;
    }
    /* All of it doubled: the margin, half the way the attack came, what the
     * shifts above dropped, the radius and the reach. */
    span = (2 * (NDS_HB_MARGIN_Q12 >> 8)) + ((span + most) >> 1) + 8;
    if (v->reach == NDS_HB_REACH_OPEN)
    {
        /* The reach asks all the joints. Once the boxes are made they answer
         * sooner, and an attack that was near by the last reach is so now. */
        near = (2 * v->plan->reach) + (((am->radius >> 8) * 7) >> 1) + span;
        if ((v->placed != 0u) || (apart <= (near * near)))
        {
            return 0;
        }
        v->reach = ndsHbPlanReach(v->plan, v->lock, &v->wide);
        if (v->reach < 0)
        {
            return 0;
        }
        v->reach = ((v->reach * v->root.scale) >> 14) + 1;
        v->plan->reach = v->reach;
    }
    near = (2 * v->reach) +
        (((am->radius >> 8) * ((v->wide != 0u) ? 12 : 7)) >> 1) + span;
    return (apart > (near * near)) ? 1 : 0;
}

/* What ndsHbBoxOfWorld's boxes may be off by and a good deal more: a quarter of a
 * unit, Q12. */
#define NDS_HB_FINE_Q12 (INT32_C(1) << (NDS_CFX_POS_BITS - 2))

/* 1 / a length, for the three cells it goes with: a divide is 110 to 220 ticks. */
typedef struct NDSHbOver
{
    int32_t mantissa;
    u32 shift;
} NDSHbOver;

static NDSHbOver ndsHbOver(uint32_t length)
{
    const u32 up = (u32)__builtin_clz(length);
    const NDSHbOver over = {
        NDS_CFX_DIV64(((int64_t)1 << 62) - 1, (int64_t)length << up), 48u - up
    };

    return over;
}

/* value / length at Q14. */
static inline int32_t ndsHbTimes(int32_t value, NDSHbOver over)
{
    return (int32_t)(((int64_t)value * over.mantissa) >> over.shift);
}

static inline uint32_t ndsHbLengthOf(const int32_t *v)
{
    return NDS_CFX_ISQRT64(((int64_t)v[0] * v[0]) + ((int64_t)v[1] * v[1]) +
                           ((int64_t)v[2] * v[2]));
}

static inline int32_t ndsHbDot(const int32_t *a, const int32_t *b)
{
    return (a[0] * b[0]) + (a[1] * b[1]) + (a[2] * b[2]);
}

/* A HURTBOX AS IT IS (24 December 2026), from its joint's world at Q26: each row by its
 * own length, and the faces' true normals where a parent's uneven scale leans the
 * rows over. For the pairs the 16-bit boxes leave open: it costs half of what the
 * matrix's inverse and the test on it do, and answers the next attack as well.
 *
 * And for a joint that has no 16-bit box, shrunk below a quarter or drawn out too
 * far. The matrix declines it too, so each pair was the source's float code's: Crash
 * curls up in one of his specials, a tenth a joint and three joints deep, and three
 * flames at him made 30 pairs a tick, 140K. Near such a box that code still has the
 * word: its cosines are a table step beside these.
 *
 * Hurtbox i of the victim; TRUE if box[i] is that now. */
static sb32 NDS_SMALL ndsHbBoxOfWorld(NDSHbVictim *v, u32 i)
{
    static const u8 next[4] = { 1u, 2u, 0u, 1u };
    const FTDamageColl *coll = &v->fp->damage_colls[i];
    const NDSHbDamageMemo *dm = ndsHbDamageBox(coll);
    NDSHbVictimBox box;
    NDSCfxMtx scratch;
    NDSHbWorld *slot;
    const NDSCfxMtx *w;
    int32_t nscale[3];
    int32_t unit[3][3];                 /* Q14 */
    int32_t size[3];                    /* in the world, Q12 */
    int32_t part[3];                    /* of the radius, along the row, Q14 */
    int32_t margin = NDS_HB_FINE_Q12;
    u32 past = 0u;
    u32 skew = 0u;
    u32 k;
    u32 c;

    v->tried |= 1u << i;
    w = (v->lock != FALSE) ?
        ndsHbWorldOfLock(coll->joint, &scratch, &slot, nscale) :
        ndsHbWorldOf(coll->joint, &scratch, &slot);
    if ((w == NULL) || (dm == NULL) ||
        ((dm->size[0] | dm->size[1] | dm->size[2]) < 0))
    {
        return FALSE;
    }
    for (c = 0u; c < 3u; c++)
    {
        box.center[c] = w->t[c];
        box.half[c] = 0;
        box.grow[c] = 3;
    }
    for (k = 0u; k < 3u; k++)
    {
        const int32_t *r = w->r[k];
        const uint32_t length = ndsHbLengthOf(r);
        NDSHbOver over;

        /* Twelve bits of it at least, and sizes within 8,192 units. */
        if ((length < (1u << 12)) || (dm->size[k] > (1 << 25)))
        {
            return FALSE;
        }
        /* The matrix's own range: ndsCfxRowScales. */
        if ((length < (u32)(NDS_CFX_ROT_ONE / 4)) ||
            (length > (u32)NDS_CFX_ROT_MAX))
        {
            margin = NDS_HB_MARGIN_Q12;
        }
        size[k] = (int32_t)(((int64_t)dm->size[k] * length) >>
                            NDS_CFX_ROT_BITS);
        /* The source adds the radius over the row's length, but on the lock walk
         * over its scale, and the table's sines and cosines are a half step off
         * each other: the rows of a long chain are up to a percent short. */
        part[k] = (v->lock != FALSE) ?
            NDS_CFX_DIV64((int64_t)length << 4, nscale[k]) : NDS_HB_Q14_ONE;
        over = ndsHbOver(length);
        for (c = 0u; c < 3u; c++)
        {
            unit[k][c] = ndsHbTimes(r[c], over);
            box.center[c] += (int32_t)(((int64_t)dm->off[k] * r[c]) >>
                                       NDS_CFX_ROT_BITS);
            box.half[c] += (int32_t)(((int64_t)dm->size[k] *
                                      ndsCfxAbs32(r[c])) >>
                                     NDS_CFX_ROT_BITS) + 1;
            box.grow[c] += ((ndsCfxAbs32(unit[k][c]) * part[k]) >> 14) + 1;
        }
    }
    for (k = 0u; k < 3u; k++)
    {
        /* Rows square to each other within a 256th are the normals, to four
         * units. */
        skew |= (u32)(ndsHbDot(unit[k], unit[next[k]]) + (1 << 20)) >> 21;
    }
    if (margin == NDS_HB_FINE_Q12)
    {
        skew = 1u;
    }
    for (k = 0u; k < 3u; k++)
    {
        const int32_t *axis = unit[k];
        int32_t n[3];
        int32_t lean = NDS_HB_Q14_ONE;

        if (skew != 0u)
        {
            const int32_t *a = unit[next[k]];
            const int32_t *b = unit[next[k + 1u]];
            uint32_t length;
            NDSHbOver over;

            n[0] = ((a[1] * b[2]) - (a[2] * b[1])) >> 8;        /* Q20 */
            n[1] = ((a[2] * b[0]) - (a[0] * b[2])) >> 8;
            n[2] = ((a[0] * b[1]) - (a[1] * b[0])) >> 8;
            length = ndsHbLengthOf(n);
            if (length < (1u << 14))
            {
                return FALSE;
            }
            over = ndsHbOver(length);
            for (c = 0u; c < 3u; c++)
            {
                n[c] = ndsHbTimes(n[c], over);
            }
            axis = n;
            lean = (ndsCfxAbs32(ndsHbDot(unit[k], n)) >> 14) + 1;
        }
        for (c = 0u; c < 3u; c++)
        {
            box.axis[k][c] = (int16_t)axis[c];
        }
        box.lean[k] = (int16_t)((lean * part[k]) >> 14);
        box.face[k] = ((int32_t)(((int64_t)size[k] * lean) >> 14) + margin +
                       2) >> 1;
        past |= (u32)(box.center[k] + (1 << 27)) >> 28;
        box.center[k] *= 2;
        box.half[k] = (box.half[k] + margin) * 2;
        box.grow[k] >>= 1;
    }
    if (past != 0u)
    {
        return FALSE;
    }
    v->box[i] = box;
    v->boxes |= 1u << i;
    v->exact |= 1u << i;
    v->aloof |= ((margin != NDS_HB_FINE_Q12) ? 1u : 0u) << i;
    return TRUE;
}

/* Places the boxes of the victim's hurtboxes, from the hip on. -> those it has none
 * for (bit i): ndsHbBoxOfWorld's, and that not from here, where the nodes already
 * take 1.4 of the tick's 6 KB of stack. */
static u32 __attribute__((noinline, optimize("Os")))
ndsHbVictimPlace(NDSHbVictim *v)
{
    const NDSHbPlan *plan = v->plan;
    const FTDamageColl *coll = v->fp->damage_colls;
    NDSHbNode nodes[NDS_HB_VICTIM_NODES];
    u32 turned = 0u;                        /* bit i: box[i]'s rows are of one */
    u32 none = 0u;
    u32 made;                               /* bit n: nodes[n] is */
    u32 n;
    u32 i;

    v->placed = 1u;
    n = plan->hip;
    nodes[n] = v->hip;
    made = (v->hip.dobj != NULL) ? (1u << n) : 0u;
    while (++n < plan->nodes)
    {
        const u32 parent = plan->parent[n];

        if ((((made >> parent) & 1u) != 0u) &&
            (ndsHbNodeOf(&nodes[n], &nodes[parent], plan, n, v) != 0))
        {
            made |= 1u << n;
        }
    }
    for (i = 0u; i < NDS_HB_VICTIM_BOXES; i++, coll++)
    {
        /* The searches stop at the first hurtbox without a status. */
        if (coll->hitstatus == nGMHitStatusNone)
        {
            break;
        }
        n = plan->box[i];
        if (n == NDS_HB_PLAN_NONE)
        {
            continue;
        }
        switch ((((made >> n) & 1u) == 0u) ? 0 :
                    ndsHbBoxMake(&v->box[i], &nodes[n], coll, &v->root))
        {
        case 1:
            v->boxes |= 1u << i;
            /* The box takes a size without its sign. */
            turned |= ((~(ndsHbBits(coll->size.x) | ndsHbBits(coll->size.y) |
                          ndsHbBits(coll->size.z))) >> 31) << i;
            break;
        case 2:
            if (ndsHbBoxScale(&v->box[i], &nodes[n]) != 0)
            {
                v->scaled |= 1u << i;
                v->boxes |= 1u << i;
                break;
            }
            /* fall through */
        default:
            none |= 1u << i;
            break;
        }
    }
    v->plain = (v->askew == 0u) ? turned : 0u;
    return none;
}

/* THE WAY CLIPPED (24 December 2026). The exact test asks whether the attack's way,
 * or its place alone in its second tick (`is_point`), passes through the hurtbox
 * grown by the radius: 3 to 4.5K ticks, most of them for the joint's world and its
 * inverse, and two in three of those asked passed an edge by, which no one face
 * tells. The box has all of that measured. In its own axes the way and it are apart
 * if they are on one of the three, or on one square to an axis and the way. 1: they
 * are apart with the box's margin added, a miss. 2: they are together with it taken
 * away and a little more for axes that are a little short, a hit; only for a box that
 * is no larger than the hurtbox. 0: neither is certain. */
#define NDS_HB_BOX_LARGE 0u
#define NDS_HB_BOX_PLAIN 1u
#define NDS_HB_BOX_EXACT 2u     /* ndsHbBoxOfWorld's */
#define NDS_HB_BOX_ALOOF 3u
static int NDS_SMALL
ndsHbBoxClip(const NDSHbVictimBox *box, const NDSHbAttackMemo *am, u32 is_point,
             u32 kind)
{
    static const u8 next[3] = { 1u, 2u, 0u };
    int32_t from[3];                    /* half Q12, from the box's middle */
    int32_t way[3];
    int32_t most[3];
    int apart = 1;
    u32 k;
    u32 c;

    if (box->face[0] <= 0)
    {
        return 0;
    }
    for (k = 0u; k < 3u; k++)
    {
        int32_t a = 0;
        int32_t b = 0;

        for (c = 0u; c < 3u; c++)
        {
            a += ndsHbMulWord((am->p0[c] * 2) - box->center[c],
                              box->axis[k][c]);
            b += ndsHbMulWord((am->p1[c] * 2) - box->center[c],
                              box->axis[k][c]);
        }
        from[k] = a;
        way[k] = (is_point != 0u) ? 0 : (b - a);
        most[k] = box->face[k] + 1 +
            ndsHbMulWord(am->radius * 2, (kind >= NDS_HB_BOX_EXACT) ?
                                             box->lean[k] : NDS_HB_Q14_ONE);
    }
    for (;;)
    {
        for (k = 0u; k < 3u; k++)
        {
            const u32 n = next[k];
            const int32_t end = from[k] + way[k];
            const int64_t off = ((int64_t)from[k] * way[n]) -
                                ((int64_t)from[n] * way[k]);
            const int64_t side = ((int64_t)most[k] * ndsCfxAbs32(way[n])) +
                                 ((int64_t)most[n] * ndsCfxAbs32(way[k]));

            if (((from[k] > most[k]) && (end > most[k])) ||
                ((from[k] < -most[k]) && (end < -most[k])) ||
                (off > side) || (off < -side))
            {
                return apart;
            }
        }
        if (apart == 0)
        {
            return 2;
        }
        if (kind == NDS_HB_BOX_LARGE)
        {
            return 0;
        }
        apart = 0;
        for (k = 0u; k < 3u; k++)
        {
            most[k] -= (kind == NDS_HB_BOX_EXACT) ?
                (NDS_HB_FINE_Q12 + (most[k] >> 11)) :
                (NDS_HB_MARGIN_Q12 + (most[k] >> 7));
            if (most[k] <= 0)
            {
                return 0;
            }
        }
    }
}

static u32 ndsHbBoxKind(const NDSHbVictim *v, u32 i)
{
    return (((v->exact >> i) & 1u) != 0u) ?
        (NDS_HB_BOX_EXACT + ((v->aloof >> i) & 1u)) : ((v->plain >> i) & 1u);
}

/* The hurtboxes the attack `am` is separated from; none for points or a radius
 * past the boxes' own range. */
static u32 ndsHbVictimMissed(NDSHbVictim *v, const NDSHbAttackMemo *am)
{
    u32 past = 0u;
    u32 missed;
    u32 left;
    u32 i;
    u32 c;

    for (c = 0u; c < 3u; c++)
    {
        past |= (u32)(am->p0[c] + (1 << 27)) >> 28;
        past |= (u32)(am->p1[c] + (1 << 27)) >> 28;
    }
    if ((past != 0u) || (am->radius < 0) || (am->radius > NDS_HB_BONE_MAX) ||
        (v->boxes == 0u))
    {
        return 0u;
    }
    missed = ndsHbBoxesMissed(v->box, v->boxes, am->p0);
    left = v->scaled & ~missed;
    if (left != 0u)
    {
        v->scaled &= ~left;
        for (i = 0u; i < NDS_HB_VICTIM_BOXES; i++)
        {
            if (((left >> i) & 1u) != 0u)
            {
                ndsHbBoxFaces(&v->box[i]);
            }
        }
        missed |= ndsHbBoxesMissed(v->box, left, am->p0);
    }
    /* The searches ask in this order, and no further than the first it hits. */
    left = v->boxes & ~missed;
    for (i = 0u; left != 0u; i++, left >>= 1)
    {
        if ((left & 1u) != 0u)
        {
            int answer = ndsHbBoxClip(&v->box[i], am, v->is_point,
                                      ndsHbBoxKind(v, i));

            if ((answer == 0) && (((v->tried >> i) & 1u) == 0u) &&
                (ndsHbBoxOfWorld(v, i) != FALSE))
            {
                answer = ndsHbBoxClip(&v->box[i], am, v->is_point,
                                      ndsHbBoxKind(v, i));
            }
            if (answer == 2)
            {
                v->hit = 1u << i;
                break;
            }
            missed |= (u32)answer << i;
        }
    }
    return missed;
}

/* Of `damage`, one of a fighter's hurtboxes: 1 = the attack certainly misses it,
 * 2 = it certainly hits it, 0 = it has a box the attack comes near, -1 = it has
 * none. */
static int NDS_SMALL
ndsHbVictimMiss(const NDSHbAttackMemo *am, const Vec3f *attack, u32 is_point,
                           const FTDamageColl *damage)
{
    NDSHbVictim *v = &sNdsHbVictim;
    const FTStruct *fp = v->fp;
    const u32 epoch = gNdsHurtboxLatchEpoch;
    /* Another fighter's box is no index of these: past the end. */
    u32 at = (u32)(damage - fp->damage_colls);

    if ((v->epoch != epoch) || (fp == NULL) ||
        (at >= ARRAY_COUNT(fp->damage_colls)) || (v->lock != fp->is_use_animlocks))
    {
        if ((damage->joint == NULL) || (damage->joint->parent_gobj == NULL))
        {
            return -1;
        }
        fp = ftGetStruct(damage->joint->parent_gobj);
        if (fp == NULL)
        {
            return -1;
        }
        at = (u32)(damage - fp->damage_colls);
        if (at >= ARRAY_COUNT(fp->damage_colls))
        {
            return -1;
        }
        ndsFtPoseLook(damage->joint->parent_gobj);
        ndsHbVictimTake(v, fp, epoch);
    }
    if ((v->attack != am->gen) || (v->is_point != is_point))
    {
        v->attack = am->gen;
        v->is_point = is_point;
        v->hit = 0u;
        if (ndsHbVictimFar(v, am) != 0)
        {
            v->known = ~0u;
            v->missed = ~0u;
        }
        else
        {
            if (v->placed == 0u)
            {
                u32 none = ndsHbVictimPlace(v);
                u32 i;

                for (i = 0u; none != 0u; i++, none >>= 1)
                {
                    if ((none & 1u) != 0u)
                    {
                        (void)ndsHbBoxOfWorld(v, i);
                    }
                }
            }
            v->known = v->boxes;
            v->missed = ndsHbVictimMissed(v, am);
        }
    }
    gNdsHbPair.attack = attack;
    gNdsHbPair.colls = fp->damage_colls;
    gNdsHbPair.search = gNdsHbSearch;
    gNdsHbPair.missed = v->missed;
    return (((v->known >> at) & 1u) == 0u) ? -1 :
        (((v->hit >> at) & 1u) != 0u) ? 2 : (int)((v->missed >> at) & 1u);
}

/* The world-axis separation test on its pieces: ext0[c] = margin + sum_k
 * |W[k][c]| * size_k (each term rounded up), sum_abs[c] = sum_k |W[k][c]|. */
static inline int ndsHbAxisReject(const int32_t center[3],
                                    const int64_t ext0[3],
                                    const int32_t sum_abs[3],
                                    int32_t inv_smin, int32_t radius,
                                    const int32_t p0[3], const int32_t p1[3])
{
    u32 c;

    for (c = 0u; c < 3u; c++)
    {
        const int32_t a = p0[c];
        const int32_t b = p1[c];
        const int32_t lo = (a < b) ? a : b;
        const int32_t hi = (a < b) ? b : a;
        int64_t rad_term;
        int64_t ext;

        /* radius * sum_abs * inv_smin, each reduction rounded up. */
        rad_term = ((int64_t)radius * sum_abs[c] +
                    (((int64_t)1 << NDS_CFX_ROT_BITS) - 1)) >>
                   NDS_CFX_ROT_BITS;
        rad_term = (rad_term * inv_smin +
                    (((int64_t)1 << NDS_CFX_ROT_BITS) - 1)) >>
                   NDS_CFX_ROT_BITS;
        ext = ext0[c] + rad_term;
        if (((int64_t)hi < (int64_t)center[c] - ext) ||
            ((int64_t)lo > (int64_t)center[c] + ext))
        {
            return 1;
        }
    }
    return 0;
}

/* A coll is tested once per attack coll that reaches its fighter, so within an
 * epoch most tests after the first find the joint's world cached and still
 * paid the head, the walk, 1/s_min, the transform and the extents (4,550 of
 * the gate's ~14,000 tests a match). The pieces the separation test reads are
 * kept in the coll's damage memo entry for the epoch; a re-test runs the same
 * separation test on them and goes on to the full path only when it does not
 * separate (the local test needs the world). */
__attribute__((used)) volatile u32 gNdsHbBoxHits;

/* 1 = the float test would certainly miss; 0 = let it decide.
 *
 * The float test clips the attack's segment (pos_curr..pos_prev, or pos_curr
 * alone for a transfer attack) against the joint-local box offset +/-
 * (size + radius / s_k), s_k being the world matrix's row lengths. In world
 * space that box's half extent along world axis c is
 *   sum_k |W[k][c]| * size_k + radius * sum_k |W[k][c]| / s_k
 * and s_k >= s_min bounds the second sum. The segment lies inside the box its
 * two ends span. Separation of the two boxes on one world axis, by more than
 * the margin, proves the miss.
 *
 * The memos and the world are read in place: nothing between their lookup and
 * the last use below writes another memo entry or cache slot. */
static int NDS_SMALL
ndsHbRejectPoints(const Vec3f *pos_curr, const Vec3f *pos_prev,
                               f32 attack_size, const FTDamageColl *damage)
{
    const u32 epoch = gNdsHurtboxLatchEpoch;
    DObj *joint = damage->joint;
    const FTStruct *fp;
    const NDSHbAttackMemo *am;
    NDSHbDamageMemo *dm;
    const NDSCfxMtx *w;
    NDSHbWorld *slot;
    NDSCfxMtx scratch;
    int32_t center[3];
    int32_t sum_abs[3];
    int64_t ext0[3];
    int32_t radius;
    int32_t inv_smin;
    u32 lock;
    u32 c;

    /* Every step below is a pure function of its inputs (the memos only
     * cache), so taking the damage memo first changes no result: a failure
     * anywhere returns 0 whichever step finds it. A box of this epoch was
     * built only after the head below passed, and nothing the head reads
     * (the joint, its fighter) changes within an epoch but the animlocks
     * flag, which is read again. */
    dm = ndsHbDamageBox(damage);
    if (dm == NULL)
    {
        return 0;
    }
    if ((dm->box_valid != 0u) && (dm->box_epoch == epoch) &&
        (dm->box_lock ==
         ((dm->box_fp->is_use_animlocks != FALSE) ? 1u : 0u)))
    {
        am = ndsHbAttackPoints(pos_curr, pos_prev, attack_size);
        if (am == NULL)
        {
            return 0;
        }
        if (ndsHbAxisReject(dm->box_center, dm->box_ext0, dm->box_sum_abs,
                              dm->box_inv_smin, ndsCfxAbs32(am->radius),
                              am->p0, am->p1) != 0)
        {
            NDS_DIAG(gNdsHbBoxHits++);
            return 1;
        }
        /* Not separated: the full path below repeats the test and goes on
         * to the local test. */
    }
    if ((joint == NULL) || (joint->parent_gobj == NULL))
    {
        return 0;
    }
    fp = ftGetStruct(joint->parent_gobj);
    if (fp == NULL)
    {
        return 0;
    }
    lock = (fp->is_use_animlocks != FALSE) ? 1u : 0u;
#if !NDS_JOINT_RESIDENT
    if (lock != 0u)
    {
        return 0;
    }
#endif
    am = ndsHbAttackPoints(pos_curr, pos_prev, attack_size);
    if (am == NULL)
    {
        return 0;
    }
#if NDS_JOINT_RESIDENT
    if (lock != 0u)
    {
        /* The lock chain's world (2026-10-07; these tests all went to the
         * narrow test before). The source divides the radius by the joint's
         * accumulated scale there, not by the world's row lengths, so the
         * radius term takes 1/min(nscale) in place of 1/s_min; the box test
         * itself holds for any world. */
        int32_t nscale[3];

        w = ndsHbWorldOfLock(joint, &scratch, &slot, nscale);
        if (w == NULL)
        {
            return 0;
        }
        if ((slot != NULL) && (slot->inv_smin_q26 != 0))
        {
            inv_smin = slot->inv_smin_q26;
        }
        else
        {
            inv_smin = ndsHbInvMinScaleOf(nscale);
            if (inv_smin <= 0)
            {
                return 0;
            }
            if (slot != NULL)
            {
                slot->inv_smin_q26 = inv_smin;
            }
        }
    }
    else
#endif
    {
        w = ndsHbWorldOf(joint, &scratch, &slot);
        if (w == NULL)
        {
            return 0;
        }
        if ((slot != NULL) && (slot->inv_smin_q26 != 0))
        {
            inv_smin = slot->inv_smin_q26;
        }
        else
        {
            inv_smin = ndsHbInvSMinOf(w);
            if (inv_smin <= 0)
            {
                return 0;
            }
            if (slot != NULL)
            {
                slot->inv_smin_q26 = inv_smin;
            }
        }
    }
    ndsCfxTransformPoint(center, w, dm->off);
    radius = ndsCfxAbs32(am->radius);
    for (c = 0u; c < 3u; c++)
    {
        int64_t ext = NDS_HB_MARGIN_Q12;
        int32_t abs_sum = 0;
        u32 k;

        /* |W| <= 2^28 (the guards), so three cells sum inside an int32. */
        for (k = 0u; k < 3u; k++)
        {
            int64_t cell = ndsCfxAbs32(w->r[k][c]);

            abs_sum += (int32_t)cell;
            ext += (cell * ndsCfxAbs32(dm->size[k]) +
                    (((int64_t)1 << NDS_CFX_ROT_BITS) - 1)) >>
                   NDS_CFX_ROT_BITS;
        }
        ext0[c] = ext;
        sum_abs[c] = abs_sum;
    }
    dm->box_valid = 1u;
    dm->box_epoch = epoch;
    dm->box_fp = fp;
    dm->box_lock = lock;
    dm->box_inv_smin = inv_smin;
    for (c = 0u; c < 3u; c++)
    {
        dm->box_center[c] = center[c];
        dm->box_sum_abs[c] = sum_abs[c];
        dm->box_ext0[c] = ext0[c];
    }
    if (ndsHbAxisReject(center, ext0, sum_abs, inv_smin, radius, am->p0,
                          am->p1) != 0)
    {
        return 1;
    }
    /* The local-frame test bounds radius / s_k by the world's row lengths,
     * which are not a lock joint's divisor. */
    if (lock != 0u)
    {
        return 0;
    }
    if (ndsHbRejectLocal(w, dm->off, dm->size, radius, am->p0,
                           am->p1) != 0)
    {
        NDS_DIAG(gNdsHbLocalRejects++);
        return 1;
    }
    return 0;
}

/* P2-2p8 (2026-10-05), owner: "Software floating point should not exist,
 * fixed point only". The hurtbox test DECIDED in fixed point. Where the
 * separation tests above cannot prove a miss, the source's float tail decided
 * -- func_ovl2_800EDE00 / 800EDE5C (the soft-float world chain, its cofactor
 * inverse, three sqrtf) and gmCollisionTestRectangle -- at ~7K ticks a joint,
 * most of the soft float in a heavy four-Yoshi frame. This takes the world the
 * reject composed (cached for the latch epoch), forms the source's cofactor
 * frame at Q26 with the hardware divider, and runs the source's clip on the
 * Q12 points (include/nds/nds_collision_fixed.h, the kernels R2-07 slice 53
 * proved against the float body with 0 flips over 1,938 pairs). Mechanical
 * equivalence, not identity: a segment within a fraction of a unit of a face
 * may decide the other way (owner ruling D13; the replay digest re-baselines).
 * The FTParts latches are not written, as for a rejected pair; their readers
 * build them as before. 1 = hit, 0 = miss, -1 = a value outside the fixed
 * guards, for the float tail. */
__attribute__((used)) volatile u32 gNdsHbNarrowDecided;
__attribute__((used)) volatile u32 gNdsHbNarrowDeclined;

/* `boxed` is ndsHbVictimMiss's answer, not a miss. Out of line: nearly every
 * attack ends at that answer. */
static int NDS_SMALL
ndsHbDecideNear(const Vec3f *pos_curr, const Vec3f *pos_prev, f32 attack_size,
                s32 attack_state, const FTDamageColl *damage, int boxed)
{
    const NDSHbAttackMemo *am;
    const NDSHbDamageMemo *dm;
    const NDSCfxMtx *w;
    const FTStruct *fp;
    NDSHbWorld *slot;
    NDSHbFrameSlot *fs;
    NDSCfxMtx scratch;
    NDSCfxFrame frame;
    int result;

    ndsFtPoseLookJoint(damage->joint);
    /* The reject is for a hurtbox the batch could not place. */
    if ((boxed < 0) &&
        (ndsHbRejectPoints(pos_curr, pos_prev, attack_size, damage) != 0))
    {
        return 0;
    }
    /* The reject left its pieces cached -- both memos and the joint's world
     * for the epoch -- so these are lookups; a head it declined declines here
     * too. */
    dm = ndsHbDamageBox(damage);
    if ((dm == NULL) || (damage->joint == NULL) ||
        (damage->joint->parent_gobj == NULL))
    {
        NDS_DIAG(gNdsHbNarrowDeclined++);
        return -1;
    }
    fp = ftGetStruct(damage->joint->parent_gobj);
    am = ndsHbAttackPoints(pos_curr, pos_prev, attack_size);
    if ((fp == NULL) || (am == NULL))
    {
        NDS_DIAG(gNdsHbNarrowDeclined++);
        return -1;
    }
    if (fp->is_use_animlocks != FALSE)
    {
#if NDS_JOINT_RESIDENT
        /* The lock chain's world, and its accumulated scale as the radius
         * divisor (the source's vec_scale for a lock joint) instead of the
         * frame's row lengths. */
        int32_t nscale[3];
        u32 c;

        w = ndsHbWorldOfLock(damage->joint, &scratch, &slot, nscale);
        fs = (slot != NULL) ? ndsHbFrameSlot(slot) : NULL;
        if ((fs != NULL) && (fs->slot == slot) && (fs->gen == slot->gen))
        {
            frame = fs->frame;
        }
        else
        {
            if ((w == NULL) || (ndsCfxMakeFrameCofactor(&frame, w) == 0))
            {
                NDS_DIAG(gNdsHbNarrowDeclined++);
                return -1;
            }
            for (c = 0u; c < 3u; c++)
            {
                /* 2^(26 + 16) / Q16 -> Q26; nscale > 0 by the walk's
                 * guards. */
                frame.inv_scale[c] =
                    (int32_t)NDS_CFX_DIV64((int64_t)1 << 42, nscale[c]);
            }
            if (fs != NULL)
            {
                fs->slot = slot;
                fs->gen = slot->gen;
                fs->frame = frame;
            }
        }
#else
        NDS_DIAG(gNdsHbNarrowDeclined++);
        return -1;
#endif
    }
    else
    {
        w = ndsHbWorldOf(damage->joint, &scratch, &slot);
        fs = (slot != NULL) ? ndsHbFrameSlot(slot) : NULL;
        if ((fs != NULL) && (fs->slot == slot) && (fs->gen == slot->gen))
        {
            frame = fs->frame;
        }
        else
        {
            if ((w == NULL) || (ndsCfxMakeFrameCofactor(&frame, w) == 0))
            {
                NDS_DIAG(gNdsHbNarrowDeclined++);
                return -1;
            }
            if (fs != NULL)
            {
                fs->slot = slot;
                fs->gen = slot->gen;
                fs->frame = frame;
            }
        }
    }
    result = ndsCfxTestRectangle(am->p0, am->p1, am->radius,
                                   (attack_state == 2) ? 1 : 0, &frame,
                                   dm->off, dm->size, frame.inv_scale);
    if (result == NDS_CFX_DECLINE)
    {
        NDS_DIAG(gNdsHbNarrowDeclined++);
        return -1;
    }
    NDS_DIAG(gNdsHbNarrowDecided++);
    return result;
}

static int NDS_SMALL
ndsHbDecidePoints(const Vec3f *pos_curr, const Vec3f *pos_prev,
                               f32 attack_size, s32 attack_state,
                               const FTDamageColl *damage)
{
    const NDSHbAttackMemo *am =
        ndsHbAttackPoints(pos_curr, pos_prev, attack_size);
    const int boxed = (am != NULL) ?
        ndsHbVictimMiss(am, pos_curr,
                        (attack_state == nGMAttackStateTransfer) ? 1u : 0u,
                        damage) : -1;

    return (boxed > 0) ? (boxed - 1) :
        ndsHbDecideNear(pos_curr, pos_prev, attack_size, attack_state, damage,
                        boxed);
}

int ndsHurtboxDecideTest(const FTAttackColl *attack,
                           const FTDamageColl *damage)
{
    return ndsHbDecidePoints(&attack->pos_curr, &attack->pos_prev,
                               attack->size, attack->attack_state, damage);
}

int ndsHurtboxDecidePoints(const Vec3f *pos_curr, const Vec3f *pos_prev,
                             f32 attack_size, s32 attack_state,
                             const FTDamageColl *damage)
{
    return ndsHbDecidePoints(pos_curr, pos_prev, attack_size, attack_state,
                               damage);
}

#if NDS_JOINT_RESIDENT
/* P2-2p8 (2026-10-04), owner ruling D13: fighter joint worlds stay in fixed
 * point end to end. The cache above holds one world per joint per latch
 * epoch; gmCollisionGetFighterPartsWorldPosition (src/import/
 * battleship_gmcollision.c) and the held item's 0x52 matrix
 * (src/port/renderer_adapter_matrix.c) read it in place of the float latch walk
 * (func_ovl2_800EDBA4 and the locals it latches), and write no FTParts latch.
 * A joint already latched by a float walk this epoch is read from its latch,
 * as before. Re-baselines the replay digest: the hitbox positions and the held
 * item's latches feed it. */

/* Animation-lock fighters take gmCollisionSetMatrixNcs's chain in fixed point
 * (ndsHbWorldOfLock, 2026-10-05); everyone else the plain walk. */
static const NDSCfxMtx *ndsJointWorldOf(DObj *joint, NDSCfxMtx *scratch)
{
    const FTStruct *fp;
    NDSHbWorld *slot;

    if ((joint == NULL) || (joint == DOBJ_PARENT_NULL) ||
        (joint->parent_gobj == NULL))
    {
        return NULL;
    }
    fp = ftGetStruct(joint->parent_gobj);
    if (fp == NULL)
    {
        return NULL;
    }
    if (fp->is_use_animlocks != FALSE)
    {
        /* 2026-10-05: the lock chain in fixed point (ndsHbWorldOfLock). */
        int32_t nscale[3];

        return ndsHbWorldOfLock(joint, scratch, &slot, nscale);
    }
    return ndsHbWorldOf(joint, scratch, &slot);
}

/* THE SWORD TRAILS' OWED WALKS (include/nds/nds_ft_trail.h): the joint, with those
 * above it up to the root or to one the source has marked, as they stood. */
#define NDS_FT_TRAIL_SLOTS 2u
#define NDS_FT_TRAIL_JOINTS 14u
typedef struct NDSFtTrail
{
    const GObj *gobj;
    u32 generation;                     /* the heap the joints are in */
    u32 worlds;                         /* sNdsHbWorldGen before it was owed */
    u32 count;
    struct
    {
        DObj *dobj;
        Vec3f translate;
        Vec3f rotate;
        Vec3f scale;
    } joint[NDS_FT_TRAIL_JOINTS];
} NDSFtTrail;
static NDSFtTrail sNdsFtTrails[NDS_FT_TRAIL_SLOTS];
extern volatile u32 gNdsTaskmanHeapGeneration;
extern volatile u32 gNdsFtPartsLatchWrites;
void func_ovl2_800EDBA4(DObj *main_dobj);
void ndsLatchBaseFuncOvl2800EDBA4(DObj *main_dobj);

static void NDS_SMALL ndsFtTrailSwap(NDSFtTrail *trail)
{
    u32 i;

    for (i = 0u; i < trail->count; i++)
    {
        DObj *dobj = trail->joint[i].dobj;
        const Vec3f translate = dobj->translate.vec.f;
        const Vec3f rotate = { dobj->rotate.vec.f.x, dobj->rotate.vec.f.y,
                               dobj->rotate.vec.f.z };
        const Vec3f scale = dobj->scale.vec.f;

        dobj->translate.vec.f = trail->joint[i].translate;
        dobj->rotate.vec.f.x = trail->joint[i].rotate.x;
        dobj->rotate.vec.f.y = trail->joint[i].rotate.y;
        dobj->rotate.vec.f.z = trail->joint[i].rotate.z;
        dobj->scale.vec.f = trail->joint[i].scale;
        trail->joint[i].translate = translate;
        trail->joint[i].rotate = rotate;
        trail->joint[i].scale = scale;
    }
}

void NDS_SMALL ndsFtTrailDrop(const GObj *gobj)
{
    u32 i;

    for (i = 0u; i < NDS_FT_TRAIL_SLOTS; i++)
    {
        if (sNdsFtTrails[i].gobj == gobj)
        {
            sNdsFtTrails[i].gobj = NULL;
            gNdsFtPoseOwed &= ~(1u << (NDS_FT_TRAIL_OWED + i));
        }
    }
}

/* The walks owed on this fighter, now. A draw does not ask for them: between two
 * ticks the walk leaves no marks, and gives the same floats without them. */
void NDS_SMALL ndsFtTrailSettle(const GObj *gobj)
{
    u32 i;

    if (gNdsBattleBetweenTicks != 0u)
    {
        return;
    }
    for (i = 0u; i < NDS_FT_TRAIL_SLOTS; i++)
    {
        NDSFtTrail *trail = &sNdsFtTrails[i];
        u32 k;

        if (trail->gobj != gobj)
        {
            continue;
        }
        trail->gobj = NULL;
        gNdsFtPoseOwed &= ~(1u << (NDS_FT_TRAIL_OWED + i));
        if (trail->generation != gNdsTaskmanHeapGeneration)
        {
            continue;
        }
        /* Fixed worlds worked out since, the trail's own, would not have been
         * from the root. */
        for (k = 0u; k < NDS_HB_CACHE_SLOTS; k++)
        {
            NDSHbWorld *slot = &sNdsHbCache[k];

            if ((slot->dobj != NULL) && (slot->epoch == gNdsHurtboxLatchEpoch) &&
                ((s32)(slot->gen - trail->worlds) > 0) &&
                (slot->dobj->parent_gobj == gobj))
            {
                slot->dobj = NULL;
            }
        }
        ndsFtTrailSwap(trail);
        gNdsFtPartsLatchWrites++;
        ndsLatchBaseFuncOvl2800EDBA4(trail->joint[0].dobj);
        ndsFtTrailSwap(trail);
    }
}

void NDS_SMALL ndsFtTrailClears(const DObj *joint, sb32 all)
{
    if ((all != FALSE) && (joint->parent == DOBJ_PARENT_NULL))
    {
        ndsFtTrailDrop(joint->parent_gobj);
    }
    else
    {
        ndsFtTrailSettle(joint->parent_gobj);
    }
}

void NDS_SMALL ndsFtTrailWalk(DObj *joint)
{
    FTParts *parts = ftGetParts(joint);
    NDSFtTrail *trail = NULL;
    NDSCfxMtx scratch;
    const NDSCfxMtx *world;
    DObj *dobj = joint;
    u32 slot;

    ndsFtPoseLookJoint(joint);
    if (parts->unk_dobjtrans_0x5 != 0)
    {
        return;
    }
    for (slot = 0u; slot < NDS_FT_TRAIL_SLOTS; slot++)
    {
        if (sNdsFtTrails[slot].gobj == NULL)
        {
            trail = &sNdsFtTrails[slot];
            break;
        }
    }
    if (trail != NULL)
    {
        trail->count = 0u;
        for (;;)
        {
            if (trail->count == NDS_FT_TRAIL_JOINTS)
            {
                trail = NULL;
                break;
            }
            trail->joint[trail->count].dobj = dobj;
            trail->joint[trail->count].translate = dobj->translate.vec.f;
            trail->joint[trail->count].rotate.x = dobj->rotate.vec.f.x;
            trail->joint[trail->count].rotate.y = dobj->rotate.vec.f.y;
            trail->joint[trail->count].rotate.z = dobj->rotate.vec.f.z;
            trail->joint[trail->count].scale = dobj->scale.vec.f;
            trail->count++;
            if ((dobj->parent == DOBJ_PARENT_NULL) ||
                (ftGetParts(dobj->parent)->unk_dobjtrans_0x5 != 0))
            {
                break;
            }
            dobj = dobj->parent;
        }
    }
    if (trail != NULL)
    {
        trail->worlds = sNdsHbWorldGen;
        world = ndsJointWorldOf(joint, &scratch);
        if (world != NULL)
        {
            ndsCfxStoreF32(parts->mtx_translate, world);
            trail->gobj = joint->parent_gobj;
            trail->generation = gNdsTaskmanHeapGeneration;
            gNdsFtPoseOwed |= 1u << (NDS_FT_TRAIL_OWED + slot);
            return;
        }
    }
    func_ovl2_800EDBA4(joint);
}

/* gmCollisionGetFighterPartsWorldPosition (gm/gmcollision.c:491): *vec carried
 * by the joint's world. The source carries it up the chain through each
 * joint's float local, latching the locals on the way. 1 = *vec written;
 * 0 = declined with *vec untouched (the caller runs the float body). */
int NDS_SMALL ndsJointWorldPosition(DObj *joint, Vec3f *vec)
{
    NDSCfxMtx scratch;
    const NDSCfxMtx *w;
    int32_t p[3];
    int64_t out[3];
    u32 col;

    if (ndsHbVec(p, vec) == 0)
    {
        return 0;
    }
    w = ndsJointWorldOf(joint, &scratch);
    if (w == NULL)
    {
        return 0;
    }
    for (col = 0u; col < 3u; col++)
    {
        out[col] = ndsCfxShr((int64_t)p[0] * w->r[0][col] +
                                   (int64_t)p[1] * w->r[1][col] +
                                   (int64_t)p[2] * w->r[2][col],
                               NDS_CFX_ROT_BITS) +
                   (int64_t)w->t[col];
        if ((out[col] >= (int64_t)NDS_CFX_POS_MAX) ||
            (out[col] <= -(int64_t)NDS_CFX_POS_MAX))
        {
            return 0;
        }
    }
    vec->x = ndsCollisionFixedToF32(out[0], NDS_CFX_POS_BITS);
    vec->y = ndsCollisionFixedToF32(out[1], NDS_CFX_POS_BITS);
    vec->z = ndsCollisionFixedToF32(out[2], NDS_CFX_POS_BITS);
    return 1;
}

/* THE SAME FOR A PICTURE (24 December 2026): a joint's world to hang something drawn
 * on. The glow at the end of Samus's grapple beam has a joint fourteen deep, and the
 * walks above compose that at Q26, the lock walk at 1,070 ticks a joint: 15K a picture
 * for as long as she holds it out, and 34K where that walk gave up on the way and the
 * floats' went over all of it again. The hit boxes' kernel takes a fifth of it and is
 * off by a fraction of a unit. No tick may ask here: what the game remembers comes
 * from one walk.
 *
 * On the lock walk the source multiplies a joint's rows by the scales from the root
 * down to it and divides its columns by those down to its parent
 * (gmCollisionSetMatrixNcs), which are just what the parent's rows were multiplied by.
 * What is left are the turns alone, each bone as long as the scales down to its parent
 * make it (`size`), and in the end the joint's rows times its own. Taken step by step,
 * a flat joint has the next one divided by next to nothing: one of the beam's is 0.008
 * along one axis, and the cells of the walk above end at 4. */
static int NDS_SMALL
ndsJointNodeLock(NDSHbNode *node, const NDSHbNode *parent, const DObj *dobj,
                 NDSHbRoot *root, f32 size[3])
{
    static const u32 no_local = 0u;     /* FTParts.transform_update_mode */
    const f32 *const translate = &dobj->translate.vec.f.x;
    const f32 *const scale = &dobj->scale.vec.f.x;
    DObj turned;                        /* what the kernel reads of it */
    u32 c;

    if (parent != NULL)
    {
        turned.rotate.vec.f = dobj->rotate.vec.f;
        for (c = 0u; c < 3u; c++)
        {
            (&turned.translate.vec.f.x)[c] = translate[c] * size[c];
            (&turned.scale.vec.f.x)[c] = 1.0F;
            size[c] *= scale[c];
        }
        dobj = &turned;
    }
    else
    {
        /* The root's own is in *root, without the sign of a mirrored axis. */
        for (c = 0u; c < 3u; c++)
        {
            size[c] = (scale[c] < 0.0F) ? -1.0F : 1.0F;
        }
    }
    return ndsHbNodeMake(node, parent, dobj, (const FTParts *)(const void *)&no_local,
                         TRUE, root);
}

static const NDSCfxMtx *NDS_SMALL
ndsJointWorldDrawn(DObj *joint, NDSCfxMtx *scratch)
{
    const DObj *chain[NDS_HB_CHAIN_MAX];
    const DObj *cursor = joint;
    const NDSHbWorld *slot;
    const NDSHbNode *node;
    const FTStruct *fp;
    NDSHbNode path[2];
    NDSHbRoot root;
    f32 size[3] = { 1.0F, 1.0F, 1.0F };
    u32 depth = 0u;
    u32 n;
    u32 c;

    if ((joint == NULL) || (joint == DOBJ_PARENT_NULL) ||
        (joint->parent_gobj == NULL) ||
        ((fp = ftGetStruct(joint->parent_gobj)) == NULL) ||
        (ftGetParts(joint) == NULL))
    {
        return NULL;
    }
    if (ftGetParts(joint)->unk_dobjtrans_0x5 != 0)
    {
        /* The source's own walk has been here (a shield's test): only loaded. */
        return ndsJointWorldOf(joint, scratch);
    }
    slot = ndsHbSlot(joint);
    if ((slot->dobj == joint) && (slot->epoch == gNdsHurtboxLatchEpoch) &&
        (slot->lock == ((fp->is_use_animlocks != FALSE) ? 1u : 0u)))
    {
        return &slot->world;
    }
    if ((gNdsFtrLeanSinHalf == NULL) || (gNdsFtrLeanSinHalf[0x3ff] == 0u))
    {
        return ndsJointWorldOf(joint, scratch);
    }
    for (;;)
    {
        const FTParts *parts = ftGetParts(cursor);

        /* A world the source holds without a local is no node's. */
        if ((parts == NULL) || (depth >= NDS_HB_CHAIN_MAX) ||
            ((parts->transform_update_mode == 0) &&
             (parts->unk_dobjtrans_0x5 != 0)))
        {
            return ndsJointWorldOf(joint, scratch);
        }
        chain[depth++] = cursor;
        if (cursor->parent == DOBJ_PARENT_NULL)
        {
            break;
        }
        cursor = cursor->parent;
    }
    for (n = 0u; n < depth; n++)
    {
        const DObj *const dobj = chain[depth - 1u - n];
        const FTParts *const parts = ftGetParts(dobj);
        const NDSHbNode *const parent = (n != 0u) ? &path[~n & 1u] : NULL;

        if (((fp->is_use_animlocks != FALSE) ?
                 ndsJointNodeLock(&path[n & 1u], parent, dobj, &root, size) :
                 ndsHbNodeMake(&path[n & 1u], parent, dobj, parts, FALSE, &root)) == 0)
        {
            return ndsJointWorldOf(joint, scratch);
        }
        if ((n == 0u) && (fp->is_use_animlocks == FALSE) &&
            (parts->transform_update_mode == 0))
        {
            ndsHbNodeMirror(&path[0], dobj);
        }
    }
    node = &path[~n & 1u];
    for (n = 0u; n < 3u; n++)
    {
        const int32_t row = ndsHbToFixed(size[n], 16u);

        if ((row == NDS_COLLISION_F32_OVERFLOW) ||
            (ndsCfxAbs32(row) >= (INT32_C(8) << 16)))
        {
            return ndsJointWorldOf(joint, scratch);
        }
        for (c = 0u; c < 3u; c++)
        {
            /* Q14 x Q14 x Q16 to Q26 */
            scratch->r[n][c] = (int32_t)
                (((int64_t)(node->r[n][c] * root.scale) * row) >> 18);
        }
        scratch->t[n] = root.at[n] + (int32_t)
            (((int64_t)node->at[n] * root.scale) >> 14);
    }
    return scratch;
}

/* lbcommon.c func_ovl0_800C9A38's branch for a held item on a non-root joint
 * without animation locks: the attach joint's local with its rows normalized,
 * each column c then divided by the length of the parent world's row c, the
 * result carried by the parent's world -- so the item keeps the joint's
 * orientation and drops every scale on the chain -- and the hitlag shuffle
 * added to the translation. Written as the Q20.12 matrix the GX takes
 * (m[r][c]: rotation rows 0-2, translation row 3, column 3 = 0, 0, 0, 1).
 * 0 = decline, nothing written (the caller runs the float builder). */
int NDS_SMALL
ndsJointItemAttach(DObj *attach, const Vec2f *shuffle, s32 m[4][4])
{
    NDSCfxMtx scratch;
    NDSCfxMtx local;
    NDSCfxMtx f;
    NDSCfxMtx item;
    const NDSCfxMtx *w;
    int32_t inv_l[3];
    int32_t inv_w[3];
    int32_t shuffle_q12[2] = { 0, 0 };
    u32 row;
    u32 col;

    if ((attach == NULL) || (attach->parent == NULL) ||
        (attach->parent == DOBJ_PARENT_NULL))
    {
        return 0;
    }
    ndsFtPoseLookJoint(attach);
    if (shuffle != NULL)
    {
        /* A few units (dFTDisplayMainShufflePositions); OVERFLOW is
         * INT32_MIN, which the magnitude test alone would pass. */
        shuffle_q12[0] = ndsHbToFixed(shuffle->x, NDS_CFX_POS_BITS);
        shuffle_q12[1] = ndsHbToFixed(shuffle->y, NDS_CFX_POS_BITS);
        if ((shuffle_q12[0] == NDS_COLLISION_F32_OVERFLOW) ||
            (shuffle_q12[1] == NDS_COLLISION_F32_OVERFLOW) ||
            (ndsCfxAbs32(shuffle_q12[0]) >= NDS_CFX_POS_ONE * 64) ||
            (ndsCfxAbs32(shuffle_q12[1]) >= NDS_CFX_POS_ONE * 64))
        {
            return 0;
        }
    }
    w = ndsJointWorldDrawn(attach->parent, &scratch);
    if ((w == NULL) || (ndsHbLocalFromDObj(&local, attach) == 0) ||
        (ndsCfxRowScales(&local, NULL, NULL, NULL, inv_l) == 0) ||
        (ndsCfxRowScales(w, NULL, NULL, NULL, inv_w) == 0))
    {
        return 0;
    }
    for (row = 0u; row < 3u; row++)
    {
        for (col = 0u; col < 3u; col++)
        {
            /* A unit cell times 1/s (s >= 1/4 by the guard): within 4. */
            const int32_t unit = (int32_t)ndsCfxShr(
                (int64_t)local.r[row][col] * inv_l[row], NDS_CFX_ROT_BITS);

            f.r[row][col] = (int32_t)ndsCfxShr((int64_t)unit * inv_w[col],
                                                 NDS_CFX_ROT_BITS);
        }
        f.t[row] = local.t[row];
    }
    if (NDS_HB_COMPOSE(&item, w, &f) == 0)
    {
        return 0;
    }
    for (row = 0u; row < 3u; row++)
    {
        for (col = 0u; col < 3u; col++)
        {
            m[row][col] = (item.r[row][col] + (1 << 13)) >> 14;
        }
        m[row][3] = 0;
    }
    m[3][0] = item.t[0] + shuffle_q12[0];
    m[3][1] = item.t[1] + shuffle_q12[1];
    m[3][2] = item.t[2];
    m[3][3] = NDS_CFX_POS_ONE;
    return 1;
}

/* The slope contour's leg (src/port/nds_ft_slope.c) where a node cannot say. The
 * foot is `shin` along the x axis of the thigh's child. */
int NDS_SMALL ndsJointLeg(DObj *hip, int32_t shin, NDSFtLeg *leg)
{
    const DObj *const root = DObjGetStruct(hip->parent_gobj);
    NDSCfxMtx scratch;
    NDSCfxFrame frame;
    const NDSCfxMtx *w;
    int32_t at[3];
    int32_t end[3];
    u32 i;
    u32 c;

    w = ndsJointWorldOf(hip, &scratch);
    if ((w == NULL) || (ndsHbVec(at, &root->translate.vec.f) == 0) ||
        (ndsCfxMakeFrameCofactor(&frame, w) == 0))
    {
        return 0;
    }
    w = ndsJointWorldOf(hip->child, &scratch);
    if (w == NULL)
    {
        return 0;
    }
    for (i = 0u; i < 3u; i++)
    {
        int64_t hinge = 0;

        for (c = 0u; c < 3u; c++)
        {
            hinge += (int64_t)w->r[2][c] * frame.inv[c][i];
        }
        leg->hinge[i] = (int32_t)(hinge >> ((2u * NDS_CFX_ROT_BITS) - 13u));
        leg->up[i] = frame.inv[1][i] >> (NDS_CFX_ROT_BITS - 14u);
    }
    w = ndsJointWorldOf(hip->child->child, &scratch);
    if (w == NULL)
    {
        return 0;
    }
    for (c = 0u; c < 3u; c++)
    {
        end[c] = w->t[c] +
            (int32_t)(((int64_t)shin * w->r[0][c]) >> (NDS_CFX_ROT_BITS - 6u));
    }
    ndsCfxWorldToLocal(leg->foot, &frame, end);
    leg->x = (end[0] - at[0]) >> 6;
    leg->y = (end[1] - at[1]) >> 6;
    leg->hip_y = (frame.t[1] - at[1]) >> 6;
    return 1;
}

/* TRUE when ndsJointWorldOf is sure to decline `joint` for its own scale. A guard's joint
 * carries the size of the bubble, 9 and more, where a world's cells end at 4
 * (NDS_CFX_ROT_MAX): each picture of a shield worked out his parents' worlds first and
 * threw them away, 2.4K ticks (2026-12-23). In the order of ndsHbWorldOf: a world of
 * this epoch and a latched one come before the joint's own numbers. */
static int NDS_SMALL ndsJointScalePast(DObj *joint)
{
    const NDSHbWorld *const slot = ndsHbSlot(joint);
    const FTParts *const parts = ftGetParts(joint);
    const f32 *const scale = &joint->scale.vec.f.x;
    const u32 most = 0x40800000u;       /* 4.0F */

    if ((parts == NULL) || (parts->transform_update_mode != 0) ||
        (parts->unk_dobjtrans_0x5 != 0) ||
        (ftGetStruct(joint->parent_gobj)->is_use_animlocks != FALSE) ||
        ((slot->dobj == joint) && (slot->epoch == gNdsHurtboxLatchEpoch) &&
         (slot->lock == 0u)))
    {
        return 0;
    }
    return (((ndsHbBits(scale[0]) & 0x7fffffffu) > most) ||
            ((ndsHbBits(scale[1]) & 0x7fffffffu) > most) ||
            ((ndsHbBits(scale[2]) & 0x7fffffffu) > most)) ? 1 : 0;
}

/* lbcommon.c func_ovl0_800C994C's matrix (kind 0x4F): a fighter joint's world
 * as it stands, every scale on its chain in it, as the Q20.12 matrix the GX
 * takes. `row0`, when wanted, is the length of its first row, the source's
 * gGCScaleX. 0 = decline, nothing written (the caller runs the float walk,
 * ~20K ticks for a hand). */
int NDS_SMALL ndsJointWorldMatrix(DObj *joint, s32 m[4][4], f32 *row0)
{
    NDSCfxMtx scratch;
    const NDSCfxMtx *w;
    u32 row;
    u32 col;

    if ((joint == NULL) || (joint == DOBJ_PARENT_NULL) ||
        (joint->parent_gobj == NULL) ||
        (joint->parent_gobj->id != nGCCommonKindFighter))
    {
        return 0;
    }
    ndsFtPoseLookJoint(joint);
    if (ndsJointScalePast(joint) != 0)
    {
        return 0;
    }
    w = ndsJointWorldDrawn(joint, &scratch);
    if (w == NULL)
    {
        return 0;
    }
    for (row = 0u; row < 3u; row++)
    {
        for (col = 0u; col < 3u; col++)
        {
            m[row][col] = (w->r[row][col] + (1 << 13)) >> 14;
        }
        m[row][3] = 0;
        m[3][row] = w->t[row];
    }
    m[3][3] = NDS_CFX_POS_ONE;
    if (row0 != NULL)
    {
        uint64_t square = 0u;

        for (col = 0u; col < 3u; col++)
        {
            square += (uint64_t)((int64_t)w->r[0][col] * w->r[0][col]);
        }
        *row0 = ndsCollisionFixedToF32((int64_t)ndsHwMathSqrt64(square),
                                       NDS_CFX_ROT_BITS);
    }
    return 1;
}

/* A guard's joint, whose own scale is the size of the bubble and past what a world's
 * cells hold: where it stands (Q12) and how long the first row of its world is, which is
 * its own row's length times its parents' scale (Q12). Its turn takes no part in either as
 * long as its parent's three rows are equally long. 0 = decline, nothing written. */
int NDS_SMALL ndsJointWorldBall(DObj *joint, s32 at[3], s32 *row0)
{
    NDSCfxMtx scratch;
    const NDSCfxMtx *w;
    const FTParts *parts;
    const FTParts *above;
    const f32 *place;
    const f32 *across;
    s32 to[3];
    s64 square[3];
    s64 own;
    u32 row;
    u32 col;

    if ((joint == NULL) || (joint == DOBJ_PARENT_NULL) || (joint->parent == NULL) ||
        (joint->parent == DOBJ_PARENT_NULL) || (joint->parent_gobj == NULL) ||
        (joint->parent_gobj->id != nGCCommonKindFighter))
    {
        return 0;
    }
    ndsFtPoseLookJoint(joint);
    parts = ftGetParts(joint);
    above = ftGetParts(joint->parent);
    if ((parts == NULL) || (above == NULL) ||
        (ftGetStruct(joint->parent_gobj)->is_use_animlocks != FALSE))
    {
        return 0;
    }
    /* (ndsHbLocal: a matrix of its own, or its vectors.) */
    place = (parts->transform_update_mode != 0) ?
        &((const f32 (*)[4])parts->unk_dobjtrans_0x10)[3][0] :
        &joint->translate.vec.f.x;
    across = (parts->transform_update_mode != 0) ?
        &((const f32 (*)[4])parts->unk_dobjtrans_0x10)[0][0] : &joint->scale.vec.f.x;
    own = 0;
    for (col = 0u; col < ((parts->transform_update_mode != 0) ? 3u : 1u); col++)
    {
        const s32 cell = ndsCollisionF32ToFixed(across[col], 16u);

        if (ndsCfxAbs32(cell) >= (64 << 16))
        {
            return 0;
        }
        own += (s64)cell * cell;
    }
    /* A guard's logic walks in floats and has left the parent's world latched. */
    w = (above->unk_dobjtrans_0x5 == 0) ? ndsJointWorldOf(joint->parent, &scratch) :
        ((ndsCfxLoadF32(&scratch, (float (*)[4])above->mtx_translate) != 0) ?
            &scratch : NULL);
    if (w == NULL)
    {
        return 0;
    }
    for (row = 0u; row < 3u; row++)
    {
        to[row] = ndsCollisionF32ToFixed(place[row], NDS_CFX_POS_BITS);
        if (ndsCfxAbs32(to[row]) >= NDS_CFX_POS_MAX)
        {
            return 0;
        }
        square[row] = 0;
        for (col = 0u; col < 3u; col++)
        {
            square[row] += (s64)w->r[row][col] * w->r[row][col];
        }
    }
    for (row = 1u; row < 3u; row++)
    {
        const s64 apart = square[row] - square[0];

        if (((apart < 0) ? -apart : apart) > (square[0] >> 9))
        {
            return 0;
        }
    }
    for (col = 0u; col < 3u; col++)
    {
        at[col] = w->t[col] + (s32)((((s64)w->r[0][col] * to[0]) +
                                     ((s64)w->r[1][col] * to[1]) +
                                     ((s64)w->r[2][col] * to[2])) >>
                                    NDS_CFX_ROT_BITS);
    }
    *row0 = (s32)(((u64)ndsHwMathSqrt64((u64)square[0]) *
                   ndsHwMathSqrt64((u64)own)) >>
                  (NDS_CFX_ROT_BITS + 16 - NDS_CFX_POS_BITS));
    return 1;
}
#else
int NDS_COLD ndsJointLeg(DObj *hip, int32_t shin, NDSFtLeg *leg)
{
    (void)hip;
    (void)shin;
    (void)leg;
    return 0;
}
#endif /* NDS_JOINT_RESIDENT */

/* gm/gmcollision.c's three "is this attack near that fighter" tests
 * (gmCollisionCheckFighterInFighterRange, ...WeaponInFighterRange,
 * ...ItemInFighterRange): gmCollisionCheckAttackInFighterRange on the current
 * position, and on the previous one too unless the attack is transferring.
 * Here the four bounds are formed once a test with the source's float
 * operations, and the comparisons are the order-key integer compares of
 * nds_fcmp.h (exact for two runtime floats, proven over every adjacent float
 * pair by scripts/check_fcmp_exact.py), so every answer is the source's, bit
 * for bit (P2-2p8, 2026-10-06; up to eight __aeabi_fcmp a test).
 * battleship_gmcollision.c makes the decomp definitions weak. */
static inline sb32 ndsAttackRangeHit(const Vec3f *attack, const Vec3f *obj,
                                     f32 lo_x, f32 hi_x, f32 lo_y, f32 hi_y)
{
    const f32 distx = attack->x - obj->x;
    const f32 disty = attack->y - obj->y;

    return (NDS_FCMP_LT(distx, lo_x) || NDS_FCMP_GT(distx, hi_x) ||
            NDS_FCMP_LT(disty, lo_y) || NDS_FCMP_GT(disty, hi_y)) ?
        FALSE : TRUE;
}

/* The test in the source's own float operations. */
static sb32 __attribute__((noinline, cold))
ndsAttackRangeTestFloat(const Vec3f *pos_curr, const Vec3f *pos_prev,
                        const Vec3f *obj, const Vec3f *range, f32 size)
{
    const f32 lo_x = -range->z - size;
    const f32 hi_x = range->z + size;
    const f32 lo_y = -range->y - size;
    const f32 hi_y = range->x + size;

    if (ndsAttackRangeHit(pos_curr, obj, lo_x, hi_x, lo_y, hi_y) != FALSE)
    {
        return TRUE;
    }
    return (pos_prev == NULL) ? FALSE :
        ndsAttackRangeHit(pos_prev, obj, lo_x, hi_x, lo_y, hi_y);
}

/* ndsAttackRangeHit in integers (owner: "Replace ALL soft float with fixed
 * point"): 1 a hit, 0 a miss, -1 too close to a bound to tell. The float
 * distance and each float bound is one rounded subtract or add of two
 * truncated floats (each within 1), under 2^21 (rounding within 1/8), so
 * each is within 2.125 of its integer form here; outside 5 units of every
 * bound the float compares give the same answer. */
static s32 __attribute__((noinline))
ndsAttackRangeHitInt(const Vec3f *attack, const s32 obj[2], const s32 lo[2],
                     const s32 hi[2])
{
    s32 at[2];
    s32 hit = 1;
    u32 c;

    if (ndsF32Truncs(&attack->x, at, 2u) == FALSE)
    {
        return -1;
    }
    NDS_HB_LOOP_ONCE
    for (c = 0u; c < 2u; c++)
    {
        const s32 d = at[c] - obj[c];

        if ((d < (lo[c] - 5)) || (d > (hi[c] + 5)))
        {
            return 0;
        }
        if ((d <= (lo[c] + 5)) || (d >= (hi[c] - 5)))
        {
            hit = -1;
        }
    }
    return hit;
}

/* pos_prev is NULL when the previous position does not count. */
static sb32 NDS_SMALL
ndsAttackRangeTest(const Vec3f *pos_curr, const Vec3f *pos_prev,
                               GObj *fighter_gobj, f32 size)
{
    const FTStruct *fp = fighter_gobj->user_data.p;
    const Vec3f *range = &fp->attr->hit_detect_range;
    const Vec3f *obj = &DObjGetStruct(fighter_gobj)->translate.vec.f;
    s32 o[2];
    s32 r[3];
    s32 sz;

    if ((ndsF32Truncs(&obj->x, o, 2u) != FALSE) &&
        (ndsF32Truncs(&range->x, r, 3u) != FALSE) &&
        (ndsF32Truncs(&size, &sz, 1u) != FALSE))
    {
        const s32 lo[2] = { -r[2] - sz, -r[1] - sz };
        const s32 hi[2] = { r[2] + sz, r[0] + sz };
        const s32 curr = ndsAttackRangeHitInt(pos_curr, o, lo, hi);

        if (curr == 1)
        {
            return TRUE;
        }
        if (curr == 0)
        {
            const s32 prev = (pos_prev == NULL) ? 0 :
                ndsAttackRangeHitInt(pos_prev, o, lo, hi);

            if (prev >= 0)
            {
                return (prev != 0) ? TRUE : FALSE;
            }
        }
    }
    return ndsAttackRangeTestFloat(pos_curr, pos_prev, obj, range, size);
}

#if NDS_JOINT_RESIDENT
/* gmcollision.c's four FTParts latch readers (weak in
 * src/import/battleship_gmcollision.c, 2026-10-06; owner: "hit VFX play at
 * wrong locations"). Each is the source's body with the hurt or shield joint's
 * world taken by gmCollisionGetFighterPartsWorldPosition -- the resident fixed
 * world ndsHbDecidePoints decided the hit on, the float walk as fallback --
 * instead of read from parts->mtx_translate, which the fixed hit test no
 * longer fills. */
void gmCollisionGetFighterAttackPosition(Vec3f *dst, FTAttackColl *attack_coll);
void gmCollisionGetWeaponAttackPosition(Vec3f *dst, WPAttackColl *attack_coll,
                                        s32 attack_id);
void gmCollisionGetItemAttackPosition(Vec3f *dst, ITAttackColl *attack_coll,
                                      s32 attack_id);
void gmCollisionGetCommonImpactPosition(Vec3f *dst, Vec3f *pos, Vec3f *offset);
void gmCollisionGetShieldPosition(Vec3f *dst, GObj *gobj, DObj *dobj)
{
    dst->x = 0.0F;
    dst->y = 0.0F;
    dst->z = 0.0F;
    gmCollisionGetFighterPartsWorldPosition(dobj, dst);
    dst->z = DObjGetStruct(gobj)->translate.vec.f.z;
}

void gmCollisionGetFighterAttackDamagePosition(Vec3f *dst,
                                               FTAttackColl *attack_coll,
                                               FTDamageColl *damage_coll)
{
    Vec3f attack_pos;
    Vec3f damage_pos;

    gmCollisionGetFighterAttackPosition(&attack_pos, attack_coll);
    damage_pos = damage_coll->offset;
    gmCollisionGetFighterPartsWorldPosition(damage_coll->joint, &damage_pos);
    gmCollisionGetCommonImpactPosition(dst, &attack_pos, &damage_pos);
}

void gmCollisionGetWeaponAttackFighterDamagePosition(Vec3f *dst,
                                                     WPAttackColl *attack_coll,
                                                     s32 attack_id,
                                                     FTDamageColl *damage_coll)
{
    Vec3f attack_pos;
    Vec3f damage_pos;

    gmCollisionGetWeaponAttackPosition(&attack_pos, attack_coll, attack_id);
    damage_pos = damage_coll->offset;
    gmCollisionGetFighterPartsWorldPosition(damage_coll->joint, &damage_pos);
    gmCollisionGetCommonImpactPosition(dst, &attack_pos, &damage_pos);
}

void gmCollisionGetItemAttackFighterDamagePosition(Vec3f *dst,
                                                   ITAttackColl *attack_coll,
                                                   s32 attack_id,
                                                   FTDamageColl *damage_coll)
{
    Vec3f attack_pos;
    Vec3f damage_pos;

    gmCollisionGetItemAttackPosition(&attack_pos, attack_coll, attack_id);
    damage_pos = damage_coll->offset;
    gmCollisionGetFighterPartsWorldPosition(damage_coll->joint, &damage_pos);
    gmCollisionGetCommonImpactPosition(dst, &attack_pos, &damage_pos);
}
#endif

sb32 gmCollisionCheckFighterInFighterRange(FTAttackColl *attack_coll,
                                           GObj *fighter_gobj)
{
    return ndsAttackRangeTest(
        &attack_coll->pos_curr,
        (attack_coll->attack_state == nGMAttackStateTransfer) ?
            NULL : &attack_coll->pos_prev,
        fighter_gobj, attack_coll->size);
}

sb32 gmCollisionCheckWeaponInFighterRange(WPAttackColl *attack_coll,
                                          s32 attack_id, GObj *fighter_gobj)
{
    return ndsAttackRangeTest(
        &attack_coll->attack_pos[attack_id].pos_curr,
        (attack_coll->attack_state == nGMAttackStateTransfer) ?
            NULL : &attack_coll->attack_pos[attack_id].pos_prev,
        fighter_gobj, attack_coll->size);
}

sb32 gmCollisionCheckItemInFighterRange(ITAttackColl *attack_coll,
                                        s32 attack_id, GObj *fighter_gobj)
{
    return ndsAttackRangeTest(
        &attack_coll->attack_pos[attack_id].pos_curr,
        (attack_coll->attack_state == nGMAttackStateTransfer) ?
            NULL : &attack_coll->attack_pos[attack_id].pos_prev,
        fighter_gobj, attack_coll->size);
}
