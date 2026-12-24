/* THE SLOPE CONTOUR: on a sloped floor a standing fighter's feet follow it, and a
 * lying one tilts with it (mpCommonUpdateFighterSlopeContour, mp/mpcommon.c:362, with
 * the leg of ft/ftparam.c:2443-2640). The motion scripts say when, in
 * fp->slope_contour. Until 2026-12-23 the port had no body for it.
 *
 * A foot is the end of the shin. It goes up or down by as much as the floor under it
 * is higher or lower than where the fighter stands, within what his hip and a
 * steepness of 30 degrees allow (func_ovl2_800DDF74), and the thigh and the knee are
 * turned until it is there (func_ovl2_800EBD08). The leg's plane keeps its angle about
 * the line from the hip to the foot; but the source measures that angle from one
 * direction and lays it off from another, so that a leg which has to move by a hair
 * also turns about that line, by two to nine degrees in the fighters' stances. That is
 * how the N64 looks, and it is so here.
 *
 * The source composes three float worlds and an inverse for each leg, and goes from
 * one angle to the next by way of its arcs and sines. Here a joint is a node of the hit
 * search's kernel (rows Q14, places Q12, both from the root), and a turn is the pair of
 * its cosine and sine at Q15 until the four angles that the joints hold are made. What
 * the kernel does not take, a scaled joint on the animation-lock walk (Bowser's breath
 * is the one such motion with feet), goes by the joints' worlds at Q26.
 * scripts/fighters/test_slope_contour.py holds this code against the source's own.
 *
 * It runs behind a fighter's map step, on a pose that is new. A tick that holds the
 * body (include/nds/nds_ft_pose.h) holds the legs as they were bent: a foot is moved
 * from where the pose has it, and would be moved twice.
 */

#include <ft/fighter.h>
#include <macros.h>
#include <nds/nds_arm_fixed.h>
#include <nds/nds_cold.h>
#include <nds/nds_fixed_convert.h>
#include <nds/nds_ft_pose.h>
#include <nds/nds_ft_slope.h>
#include <nds/nds_hurtbox_node.h>
#include <nds/nds_hwmath_unit.h>
#include <nds/nds_mpprocess_source.h>

#define NDS_FT_SLOPE_ONE (1 << 15)
#define NDS_FT_SLOPE_PI_Q28 843314857           /* pi */
#define NDS_FT_SLOPE_NONE 0x38d1b717u           /* 0.0001F */
#define NDS_FT_SLOPE_30_DEGREES 0x3f060a92u     /* FTAttributes.unk_0x320 */
#define NDS_FT_SLOPE_TAN_30_Q14 9459
#define NDS_FT_SLOPE_CHAIN 12u
#define NDS_FT_SLOPE_HIP_FAR 100    /* the farthest place of a hip whose product with a
                                     * row of twice the length is still 32 bits */

extern volatile u32 gNdsFtPartsLatchWrites;
extern volatile u32 gNdsHurtboxLatchEpoch;
f32 syUtilsTan(f32 angle);

/* The node of the joint both hips hang from, for the second leg too. */
typedef struct NDSFtSlopePelvis
{
    const DObj *dobj;   /* NULL: none made */
    NDSHbNode node;
    NDSHbRoot root;
    s32 shrink;         /* 1 / root.scale, Q14 */
} NDSFtSlopePelvis;

/* What is kept of a player's fighter. */
typedef struct NDSFtSlopeKept
{
    const FTStruct *fp;
    u32 walks;          /* gNdsFtPartsLatchWrites when his legs held no mark */
    u32 hips;           /* the motion lock holds them, turned as below */
    s32 hip[2][3];      /* their places, Q8: the right one's, the left one's */
} NDSFtSlopeKept;
static NDSFtSlopeKept sNdsFtSlopeKept[GMCOMMON_PLAYERS_MAX];

/* ftParamSetAnimLocks and ftParamClearAnimLocks tell. All fighters' hips rest a quarter
 * turn back about x and z: their axes are the pelvis's -y, -z and x, and a leg points
 * along x. While the lock holds them so (mode 3, and the matrix in the FTParts) nothing
 * of a hip need be fetched but which joint is its child. */
void NDS_COLD ndsFtSlopeHips(const FTStruct *fp, sb32 locked)
{
    static const s8 rest[3][3] = { { 0, -1, 0 }, { 0, 0, -1 }, { 1, 0, 0 } };
    NDSFtSlopeKept *const kept = &sNdsFtSlopeKept[(u32)fp->player & (GMCOMMON_PLAYERS_MAX - 1u)];
    u32 side;
    u32 r;
    u32 c;

    if ((u32)fp->player >= GMCOMMON_PLAYERS_MAX)
    {
        return;
    }
    if (kept->fp != fp)
    {
        kept->fp = fp;
        kept->walks = gNdsFtPartsLatchWrites - 1u;
    }
    kept->hips = 0u;
    if (locked == FALSE)
    {
        return;
    }
    for (side = 0u; side < 2u; side++)
    {
        const s32 id = (side == 0u) ? fp->attr->joint_rfoot_id : fp->attr->joint_lfoot_id;
        const DObj *const hip = (id >= 0) ? fp->joints[id] : NULL;
        const FTParts *const parts = (hip != NULL) ? ftGetParts(hip) : NULL;

        if ((parts == NULL) || (parts->transform_update_mode != 3))
        {
            return;
        }
        for (r = 0u; r < 3u; r++)
        {
            for (c = 0u; c < 3u; c++)
            {
                const s32 off = ndsF32ToFixed(parts->unk_dobjtrans_0x10[r][c], 14u) -
                    (rest[r][c] * (1 << 14));

                if ((off < -4) || (off > 4))
                {
                    return;
                }
            }
            kept->hip[side][r] = ndsF32ToFixed(parts->unk_dobjtrans_0x10[3][r], 8u);
            if ((u32)(kept->hip[side][r] + (NDS_FT_SLOPE_HIP_FAR << 8)) >
                ((2u * NDS_FT_SLOPE_HIP_FAR) << 8))
            {
                return;
            }
        }
    }
    kept->hips = 1u;
}

/* What the joints below a hip hang from, to have them in its axes. Its first word is
 * also what the kernel is told of the joints but the hips: that they have no local of
 * their own to be taken (FTParts.transform_update_mode 0). Only a hip has one that is
 * not in its DObj, the motion lock's, and the others' FTParts need not be fetched. */
static const NDSHbNode sNdsFtSlopeHip =
    { { 0, 0, 0 }, { { 1 << 14, 0, 0 }, { 0, 1 << 14, 0 }, { 0, 0, 1 << 14 } }, NULL };
#define NDS_FT_SLOPE_NO_LOCAL ((const FTParts *)(const void *)&sNdsFtSlopeHip)

/* The rest of a tick's code has long put this out of the cache when it runs, so what it
 * costs is its length: Thumb, but for what takes 64-bit products or CLZ. */
#define NDS_FT_SLOPE_ARM static __attribute__((noinline, optimize("O2"), target("arm")))
#define NDS_FT_SLOPE_THUMB static __attribute__((noinline, optimize("Os")))
#define NDS_FT_SLOPE_INLINE static inline __attribute__((always_inline, target("arm")))

/* The two math units work by themselves and side by side: what is started here is
 * fetched when something else has been done, for a root takes 26 cycles and a division
 * 68. Nobody else uses them meanwhile (include/nds/nds_hwmath_unit.h). */
NDS_FT_SLOPE_INLINE void ndsFtSlopeRootStart(u64 square)
{
    NDS_HWMATH_SQRTCNT = (uint16_t)NDS_HWMATH_SQRT_64;
    NDS_HWMATH_SQRT_PARAM = square;
}

NDS_FT_SLOPE_INLINE s32 ndsFtSlopeRoot(void)
{
    while ((NDS_HWMATH_SQRTCNT & NDS_HWMATH_BUSY) != 0u)
    {
    }
    return (s32)NDS_HWMATH_SQRT_RESULT;
}

NDS_FT_SLOPE_INLINE void ndsFtSlopeDivideStart(s64 a, s32 b)
{
    NDS_HWMATH_DIVCNT = (uint16_t)NDS_HWMATH_DIV_64_32;
    NDS_HWMATH_DIV_NUMER = a;
    NDS_HWMATH_DIV_DENOM_L = b;
}

NDS_FT_SLOPE_INLINE s32 ndsFtSlopeQuotient(void)
{
    while ((NDS_HWMATH_DIVCNT & NDS_HWMATH_BUSY) != 0u)
    {
    }
    return NDS_HWMATH_DIV_RESULT_L;
}

/* The square of the cosine of what has the sine `v`, or the other way round. */
#define NDS_FT_SLOPE_REST(v) \
    ((u32)((NDS_FT_SLOPE_ONE * NDS_FT_SLOPE_ONE) - ((v) * (v))))

/* The quotient makes a value of `length`'s scale one of Q15 (ndsFtSlopeOf). `length` is
 * taken for 2^16 at least: no leg is as short (16 units), and of the pairs only one that
 * says nothing any more, half a degree from where the thigh's x and z turn about one
 * line. */
NDS_FT_SLOPE_INLINE void ndsFtSlopeInvert(s32 length)
{
    ndsFtSlopeDivideStart((s64)1 << 47,
                          (length <= (1 << 16)) ? ((1 << 16) + 1) : length);
}

NDS_FT_SLOPE_INLINE s32 ndsFtSlopeOf(s32 v, s32 inverse)
{
    return (s32)(((s64)v * inverse) >> 32);
}

/* v / 2^q as a float, cut. */
NDS_FT_SLOPE_INLINE f32 ndsFtSlopeCut(s32 v, u32 q)
{
    const u32 sign = (u32)v & 0x80000000u;
    const u32 m = (v < 0) ? (u32)-v : (u32)v;
    f32 out = 0.0F;

    if (m != 0u)
    {
        const u32 up = (u32)__builtin_clz(m);
        const u32 bits = sign + ((157u - q - up) << 23) + ((m << up) >> 8);

        __builtin_memcpy(&out, &bits, sizeof(out));
    }
    return out;
}

NDS_FT_SLOPE_ARM f32 ndsFtSlopeF32(s32 v, u32 q)
{
    return ndsFtSlopeCut(v, q);
}

/* The angle of a sine and a cosine, Q15: the arcsine of the smaller one, by a
 * polynomial within 2e-5 of it up to 45 degrees, an 80th of the sine table's step. */
NDS_FT_SLOPE_ARM f32 ndsFtSlopeAngle(s32 sine, s32 cosine)
{
    const s32 up = (sine < 0) ? -sine : sine;
    const s32 along = (cosine < 0) ? -cosine : cosine;
    const s32 least = (up < along) ? up : along;
    const s32 square = (least * least) >> 15;
    s32 a = 1314 + ((3878 * square) >> 15);

    a = 5643 + ((a * square) >> 15);
    a = 32760 + ((a * square) >> 15);
    a = (a * least) >> 2;
    if (up > along)
    {
        a = (NDS_FT_SLOPE_PI_Q28 / 2) - a;
    }
    if (cosine < 0)
    {
        a = NDS_FT_SLOPE_PI_Q28 - a;
    }
    return ndsFtSlopeCut((sine < 0) ? -a : a, 28u);
}

/* func_ovl2_800EBB3C and func_ovl2_800EBD08: the thigh and the knee turned so that
 * the foot of `leg` is `rise` higher in the world, Q6; the lengths of the thigh, `a`,
 * and of the shin, `b`, as they are, Q12. */
NDS_FT_SLOPE_ARM void ndsFtSlopeTurn(DObj *thigh, const NDSFtLeg *leg, s32 rise,
                                     s32 a, s32 b)
{
    const s32 *const h = leg->hinge;
    s32 x = leg->foot[0] >> 6;  /* the way to the foot, from the hip */
    s32 y = leg->foot[1] >> 6;
    s32 z = leg->foot[2] >> 6;
    s32 n = (x * x) + (y * y) + (z * z);
    s32 cosine;                 /* of the angle of the leg's plane about the way */
    s32 sine;
    s32 flat;                   /* the length of the way's x and y */
    s32 bend;                   /* the knee: its cosine */
    s32 s;
    s32 across;
    s32 along;
    s32 side;
    s32 level;
    s32 cut;
    s32 inverse;
    s64 c;
    s64 d;
    u32 bits;

    /* Where the hinge stands about the old way, from what is square to that and to
     * the hip's y axis: the upper 22 bits of the two. */
    ndsFtSlopeRootStart((u32)n);
    side = (x * h[2]) - (z * h[0]);
    along = (x * h[0]) + (y * h[1]) + (z * h[2]);
    d = ((s64)along * y) - ((s64)n * h[1]);
    c = (s64)side * ndsFtSlopeRoot();
    bits = (u32)(((c < 0) ? -c : c) >> 22) | (u32)(((d < 0) ? -d : d) >> 22);
    bits = (bits != 0u) ? (u32)(32 - __builtin_clz(bits)) : 0u;
    cosine = (s32)(c >> bits);
    sine = (s32)(d >> bits);
    ndsFtSlopeRootStart((u64)(((s64)cosine * cosine) + ((s64)sine * sine)));
    /* The new way. */
    x = leg->foot[0] + ((rise * leg->up[0]) >> 8);
    y = leg->foot[1] + ((rise * leg->up[1]) >> 8);
    z = leg->foot[2] + ((rise * leg->up[2]) >> 8);
    c = ((s64)x * x) + ((s64)y * y) + ((s64)z * z);
    ndsFtSlopeInvert(ndsFtSlopeRoot());
    ndsFtSlopeRootStart((u64)c);
    d = (c - ((s64)a * a) - ((s64)b * b)) << 3;
    side = (s32)(((s64)a * b) >> 11);
    along = ndsFtSlopeRoot();
    inverse = ndsFtSlopeQuotient();
    ndsFtSlopeInvert(along);
    cosine = ndsFtSlopeOf(cosine, inverse);
    sine = ndsFtSlopeOf(sine, inverse);
    inverse = ndsFtSlopeQuotient();
    /* The triangle of the thigh, the shin and that way: how far the shin bends from
     * the thigh. */
    ndsFtSlopeDivideStart(d, side);
    x = ndsFtSlopeOf(x, inverse);
    y = ndsFtSlopeOf(y, inverse);
    z = ndsFtSlopeOf(z, inverse);
    ndsFtSlopeRootStart((u32)((x * x) + (y * y)));
    bend = ndsFtSlopeQuotient();
    if (bend >= NDS_FT_SLOPE_ONE)
    {
        /* Out of the leg's reach. */
        bend = NDS_FT_SLOPE_ONE;
        n = NDS_FT_SLOPE_ONE;
    }
    else
    {
        bend = (bend < -NDS_FT_SLOPE_ONE) ? -NDS_FT_SLOPE_ONE : bend;
        n = ndsFtSlopeOf(a + (s32)(((s64)b * bend) >> 15), inverse);
        n = (n < 0) ? 0 : (n > NDS_FT_SLOPE_ONE) ? NDS_FT_SLOPE_ONE : n;
    }
    flat = ndsFtSlopeRoot();
    /* n: the cosine of the angle at the hip between the thigh and the way; s: its
     * sine, to the side the knee is on. */
    ndsFtSlopeRootStart(NDS_FT_SLOPE_REST(n));
    s = -ndsFtSlopeRoot();
    /* The thigh's x axis in the hip's, x and y of it, and the z of the thigh's other
     * two: these are here `flat` times as long. */
    across = (s * cosine) >> 15;
    along = (s * sine) >> 15;
    side = ((n * z) + (along * flat)) >> 15;
    along = ((n * flat) - (along * z)) >> 15;
    ndsFtSlopeRootStart((u32)((across * across) + (along * along)));
    sine = ((((n * sine) >> 15) * flat) - (s * z)) >> 15;
    sine *= flat;
    cosine = ((cosine * flat) >> 15) * flat;
    n = (along * y) + (across * x);
    s = (along * x) - (across * y);
    level = ndsFtSlopeRoot();
    /* How long these two pairs are, Q30. A leg held out along the hip's z axis (a low
     * kick to the side) makes them short: they are cut by no more than fits. */
    along = level * flat;
    cut = 10 - __builtin_clz((u32)along | 1u);
    cut = (cut < 0) ? 0 : cut;
    ndsFtSlopeInvert(along >> cut);
    ndsFtSlopeRootStart(NDS_FT_SLOPE_REST(bend));
    thigh->rotate.vec.f.y = ndsFtSlopeAngle(-side, level);
    thigh->child->rotate.vec.f.z = ndsFtSlopeAngle(ndsFtSlopeRoot(), bend);
    inverse = ndsFtSlopeQuotient();
    thigh->rotate.vec.f.x = ndsFtSlopeAngle(ndsFtSlopeOf(sine >> cut, inverse),
                                            ndsFtSlopeOf(cosine >> cut, inverse));
    thigh->rotate.vec.f.z = ndsFtSlopeAngle(ndsFtSlopeOf(n >> cut, inverse),
                                            ndsFtSlopeOf(s >> cut, inverse));
}

/* The node of `dobj`, from the root down. 0: there is none. */
NDS_FT_SLOPE_THUMB int ndsFtSlopePelvisMake(NDSFtSlopePelvis *pelvis,
                                            const DObj *dobj, sb32 lock)
{
    const DObj *chain[NDS_FT_SLOPE_CHAIN];
    NDSHbNode other;
    NDSHbNode *node = &other;
    const NDSHbNode *parent = NULL;
    u32 depth = 0u;

    do
    {
        if (depth == NDS_FT_SLOPE_CHAIN)
        {
            return 0;
        }
        chain[depth++] = dobj;
        node = (node == &other) ? &pelvis->node : &other;
        dobj = dobj->parent;
    }
    while (dobj != DOBJ_PARENT_NULL);
    /* Two nodes by turns, the last one pelvis->node. */
    (void)ndsFtrLeanSinTable();
    while (depth != 0u)
    {
        const DObj *const joint = chain[--depth];

        if (ndsHbNodeMake(node, parent, joint, NDS_FT_SLOPE_NO_LOCAL, lock,
                          &pelvis->root) == 0)
        {
            return 0;
        }
        if (parent == NULL)
        {
            ndsHbNodeMirror(node, joint);
        }
        parent = node;
        node = (node == &other) ? &pelvis->node : &other;
    }
    pelvis->dobj = chain[0];
    pelvis->shrink = ndsHwMathDiv64((s64)1 << 28, pelvis->root.scale);
    return 1;
}

/* func_ovl2_800EBC0C, from the nodes: 0 where one of them is none. */
NDS_FT_SLOPE_THUMB int ndsFtSlopeLeg(NDSFtSlopePelvis *pelvis, const DObj *dobj,
                                     const s32 *place, s32 shin, sb32 lock,
                                     NDSFtLeg *leg)
{
    const NDSHbNode *parent = &sNdsFtSlopeHip;
    NDSHbNode hip;
    NDSHbNode node[2];                      /* in the hip's axes */
    const s32 (*const r)[3] = (const s32 (*)[3])hip.r;
    s32 x = 0;
    s32 y = 0;
    s32 whole;
    u32 i;

    if ((pelvis->dobj != dobj->parent) &&
        (ndsFtSlopePelvisMake(pelvis, dobj->parent, lock) == 0))
    {
        return 0;
    }
    if (place != NULL)
    {
        for (i = 0u; i < 3u; i++)
        {
            hip.r[0][i] = -pelvis->node.r[1][i];
            hip.r[1][i] = -pelvis->node.r[2][i];
            hip.r[2][i] = pelvis->node.r[0][i];
            hip.at[i] = pelvis->node.at[i] + (((place[0] * pelvis->node.r[0][i]) +
                                               (place[1] * pelvis->node.r[1][i]) +
                                               (place[2] * pelvis->node.r[2][i])) >> 10);
        }
    }
    else if (ndsHbNodeMake(&hip, &pelvis->node, dobj, ftGetParts(dobj), lock,
                           &pelvis->root) == 0)
    {
        return 0;
    }
    for (i = 0u; i < 2u; i++)
    {
        dobj = dobj->child;
        if (ndsHbNodeMake(&node[i], parent, dobj, NDS_FT_SLOPE_NO_LOCAL, lock,
                          &pelvis->root) == 0)
        {
            return 0;
        }
        parent = &node[i];
    }
    for (i = 0u; i < 3u; i++)
    {
        s32 foot = node[1].at[i] + ((shin * node[1].r[0][i]) >> 8);

        leg->foot[i] = foot;
        leg->hinge[i] = node[0].r[2][i] >> 1;
        foot >>= 6;
        x += foot * r[i][0];
        y += foot * r[i][1];
    }
    leg->x = (((hip.at[0] >> 6) + (x >> 14)) * pelvis->root.scale) >> 14;
    leg->y = (((hip.at[1] >> 6) + (y >> 14)) * pelvis->root.scale) >> 14;
    leg->hip_y = ((hip.at[1] >> 6) * pelvis->root.scale) >> 14;
    /* What goes up in the world and nowhere else: the hip's rows may be scaled, and
     * askew below a scaled joint. */
    leg->up[0] = ((r[1][2] * r[2][0]) - (r[1][0] * r[2][2])) >> 14;
    leg->up[1] = ((r[0][0] * r[2][2]) - (r[0][2] * r[2][0])) >> 14;
    leg->up[2] = ((r[0][2] * r[1][0]) - (r[0][0] * r[1][2])) >> 14;
    whole = ((r[0][1] * leg->up[0]) + (r[1][1] * leg->up[1]) +
             (r[2][1] * leg->up[2])) >> 14;
    if (whole == 0)
    {
        return 0;
    }
    whole = ((u32)(whole - ((1 << 14) - 256)) <= 512u) ? ((2 << 14) - whole) :
        ndsHwMathDiv64((s64)1 << 28, whole);
    whole = (whole * pelvis->shrink) >> 14;
    for (i = 0u; i < 3u; i++)
    {
        leg->up[i] = (leg->up[i] * whole) >> 14;
    }
    return 1;
}

/* One foot onto the floor. */
NDS_FT_SLOPE_THUMB void ndsFtSlopeFoot(FTStruct *fp, NDSFtSlopePelvis *pelvis,
                                       u32 side, s32 joint_id, f32 shin_length)
{
    const Vec3f *const place = &fp->joints[nFTPartsJointTopN]->translate.vec.f;
    const FTAttributes *const attr = fp->attr;
    const s32 shin = ndsF32ToFixed(shin_length, 6u);
    const NDSFtSlopeKept *const kept =
        &sNdsFtSlopeKept[(u32)fp->player & (GMCOMMON_PLAYERS_MAX - 1u)];
    DObj *const hip = fp->joints[joint_id];
    DObj *const thigh = hip->child;
    NDSFtLeg leg;
    Vec3f at;
    f32 dist;
    u32 bits;
    s32 y;
    s32 limit;

    if ((ndsFtSlopeLeg(pelvis, hip, ((kept->fp == fp) && (kept->hips != 0u)) ?
                       kept->hip[side] : NULL, shin, fp->is_use_animlocks, &leg) == 0) &&
        (ndsJointLeg(hip, shin, &leg) == 0))
    {
        return;
    }
    /* func_ovl2_800DDF74. Past the end of the line its edge's height goes on. */
    at.x = place->x + ndsFtSlopeF32(leg.x, 6u);
    at.y = place->y;
    if (mpCollisionGetFCCommonFloor(fp->coll_data.floor_line_id, &at, &dist, NULL,
                                    NULL) == FALSE)
    {
        const f32 x = at.x;

        mpCollisionGetFloorEdgeL(fp->coll_data.floor_line_id, &at);
        if (at.x < x)
        {
            mpCollisionGetFloorEdgeR(fp->coll_data.floor_line_id, &at);
        }
        dist = at.y - place->y;
    }
    __builtin_memcpy(&bits, &dist, sizeof(bits));
    if ((bits & 0x7fffffffu) < NDS_FT_SLOPE_NONE)
    {
        return;
    }
    y = leg.y + ndsF32ToFixed(dist, 6u);
    if (y < 0)
    {
        __builtin_memcpy(&bits, &attr->unk_0x320, sizeof(bits));
        limit = (bits == NDS_FT_SLOPE_30_DEGREES) ? NDS_FT_SLOPE_TAN_30_Q14 :
            ndsF32ToFixed(syUtilsTan(attr->unk_0x320), 14u);
        limit = -((((leg.x < 0) ? -leg.x : leg.x) * limit) >> 14);
        y = (y < limit) ? limit : y;
    }
    limit = leg.hip_y - ndsF32ToFixed(attr->unk_0x31C, 6u);
    y = (y > limit) ? limit : y;
    ndsFtSlopeTurn(thigh, &leg, y - leg.y,
                   ndsF32ToFixed(thigh->child->translate.vec.f.x, 12u),
                   ndsF32ToFixed(shin_length, 12u));
}

/* The source's two ftParamsUpdateFighterPartsTransformAll a leg. A joint is marked only
 * by the float walks, which count themselves first: with none of them since this was
 * last done for the fighter there is nothing to clear, and the four joints' FTParts
 * need not be fetched. No joint below a thigh is marked unless the thigh is, for a walk
 * marks all it comes through. */
static NDS_COLD void ndsFtSlopeClear(const FTStruct *fp)
{
    u32 i;

    for (i = 0u; i < 2u; i++)
    {
        DObj *const thigh = fp->joints[(i == 0u) ? fp->attr->joint_rfoot_id :
                                                   fp->attr->joint_lfoot_id]->child;

        if (ftGetParts(thigh)->unk_dobjtrans_word != 0)
        {
            ftParamsUpdateFighterPartsTransformAll(thigh);
        }
        if (ftGetParts(thigh)->transform_update_mode == 1)
        {
            ftGetParts(thigh)->transform_update_mode = 0;
        }
        if (ftGetParts(thigh->child)->transform_update_mode == 1)
        {
            ftGetParts(thigh->child)->transform_update_mode = 0;
        }
    }
    if ((u32)fp->player < GMCOMMON_PLAYERS_MAX)
    {
        if (sNdsFtSlopeKept[fp->player].fp != fp)
        {
            sNdsFtSlopeKept[fp->player].hips = 0u;
        }
        sNdsFtSlopeKept[fp->player].fp = fp;
        sNdsFtSlopeKept[fp->player].walks = gNdsFtPartsLatchWrites;
    }
}

/* `contour` is fp->slope_contour, without the feet where their pose is not new. The
 * caller (reloc_backend_mp_lines.c) has seen that the fighter stands, out of hitlag, on
 * a line that is not level. */
NDS_SMALL void ndsFtSlopeContour(GObj *fighter_gobj, u32 contour)
{
    FTStruct *const fp = ftGetStruct(fighter_gobj);
    const FTAttributes *const attr = fp->attr;

    if ((contour & (FTSLOPECONTOUR_FLAG_RFOOT | FTSLOPECONTOUR_FLAG_LFOOT)) != 0u)
    {
        const u32 player = (u32)fp->player & (GMCOMMON_PLAYERS_MAX - 1u);
        NDSFtSlopePelvis pelvis;

        pelvis.dobj = NULL;
        ndsFtPoseLook(fighter_gobj);
        if ((contour & FTSLOPECONTOUR_FLAG_RFOOT) != 0u)
        {
            ndsFtSlopeFoot(fp, &pelvis, 0u, attr->joint_rfoot_id,
                           attr->joint_rfoot_rotate);
        }
        if ((contour & FTSLOPECONTOUR_FLAG_LFOOT) != 0u)
        {
            ndsFtSlopeFoot(fp, &pelvis, 1u, attr->joint_lfoot_id,
                           attr->joint_lfoot_rotate);
        }
        if ((sNdsFtSlopeKept[player].fp != fp) ||
            (sNdsFtSlopeKept[player].walks != gNdsFtPartsLatchWrites))
        {
            ndsFtSlopeClear(fp);
        }
        gNdsHurtboxLatchEpoch++;
    }
    if ((contour & FTSLOPECONTOUR_FLAG_FULL) != 0u)
    {
        const f32 tilt = ndsFtSlopeAngle(
            ndsF32ToFixed(fp->coll_data.floor_angle.x, 15u),
            ndsF32ToFixed(fp->coll_data.floor_angle.y, 15u));

        fp->joints[nFTPartsJointTopN]->rotate.vec.f.x = (fp->lr < 0) ? -tilt : tilt;
    }
}
