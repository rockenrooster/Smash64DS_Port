/* Map collision, sweeps and walls: the float edges of the fixed-point
 * kernels, the sweep groups and their rejects, segment crossings and the
 * wall collisions. A slice of reloc_backend.c. */

/* (s32)v -- truncation toward zero, as the cast does -- and whether v has a
 * fractional part, on the bit pattern alone. Exact for |v| < 2^31 (biased
 * exponent < 158); returns FALSE for anything larger, infinite or NaN so the
 * caller keeps its soft-float form. */
static inline sb32 ndsMPF32TruncFrac(f32 v, s32 *trunc, u32 *frac)
{
    union
    {
        f32 f;
        u32 u;
    } b;
    u32 e;
    u32 m;
    s32 t;

    b.f = v;
    e = (b.u >> 23) & 0xffu;
    if (e >= 158u)
    {
        return FALSE;
    }
    if (e < 127u)
    {
        *trunc = 0;
        *frac = ((b.u & 0x7fffffffu) != 0u) ? 1u : 0u;
        return TRUE;
    }
    m = (b.u & 0x7fffffu) | 0x800000u;
    if (e >= 150u)
    {
        t = (s32)(m << (e - 150u));
        *frac = 0u;
    }
    else
    {
        u32 sh = 150u - e;

        t = (s32)(m >> sh);
        *frac = ((m & ((1u << sh) - 1u)) != 0u) ? 1u : 0u;
    }
    *trunc = ((b.u & 0x80000000u) != 0u) ? -t : t;
    return TRUE;
}

/* Sign bit clear. Only asked of values with a fractional part, which are
 * never zero, so it is exactly `v > 0`. */
#define NDS_MP_F32_POSITIVE(v) \
    ((((union { f32 f; u32 u; }){ .f = (v) }).u & 0x80000000u) == 0u)

volatile u32 gNdsMPWallSweepCalls;
volatile u32 gNdsMPWallSweepSegmentTests;
volatile u32 gNdsMPWallSweepHits;
extern volatile u32 gNdsTaskmanHeapGeneration;

/* The floor and ceiling sweeps' per-segment x reject (P2-2p8, 2026-09-30).
 * ndsMPFCSegmentCrossesKernel's non-flat branch returns 0 when the segment's
 * x span [min(v1.x, v2.x), max(v1.x, v2.x)] misses the sweep's
 * [min(position.x, translate.x), max(...)] -- the same selections and the
 * same bit compares (nds_fcmp.h) on the same floats. Made in the sweep loop,
 * that test skips the call, its NULL guards and the two subtractions it opens
 * with; on Sector Z the kernel ran ~810 times a frame. A flat segment
 * (v1.y == v2.y) tests its crossing point instead of the span, so it always
 * goes to the kernel. */
volatile u32 gNdsMPSweepSegmentXRejects;

/* TRUE when a non-flat segment's x span misses the sweep's, with the sweep's
 * span as compare keys made once per group (2026-10-19; key_min the lesser of
 * position.x's and translate.x's keys, key_max the greater): the keys of the
 * segment's ends order as the floats do (nds_fcmp.h). */
static inline sb32 ndsMPSweepSegmentXMissesKeys(const Vec3f *v1, const Vec3f *v2,
                                                u32 key_min, u32 key_max)
{
    const u32 k1 = ndsFcmpKey(v1->x);
    const u32 k2 = ndsFcmpKey(v2->x);
    const u32 lo = (k1 < k2) ? k1 : k2;
    const u32 hi = (k1 > k2) ? k1 : k2;

    return ((hi < key_min) || (key_max < lo)) ? TRUE : FALSE;
}

/* The floor and ceiling sweeps' segment window (P2-2p8, 2026-10-05). The
 * per-segment x reject above still fetched both vertices of every segment and
 * keyed four floats to prove most of a long line irrelevant: Sector Z's floor
 * sweep ran ~570 instructions a line visit, 55K cycles a frame. On a line
 * whose vertex x never reverses (sNdsMPLineXOrder), the segments whose x span
 * meets an interval are one contiguous run, found by two binary searches, and
 * the sweep walks only that run.
 *
 * Exact, because the interval [lo, hi] contains everything a skipped segment
 * would need: a non-flat segment hits only where its x span meets the sweep's
 * [min, max] of position.x / translate.x (the reject above, and the kernel's
 * own gate), and lo/hi sit at least one unit outside that span (truncated
 * bounds less/plus one). A flat segment tests an extrapolated crossing x
 * instead (ndsMPFCSegmentCrossesKernel): for a floor it hits only while
 * position.y > translate.y, at position.x + t (position.x - translate.x) with
 * t in (-1, 0.001 / dy], so it can land outside the sweep's span by at most
 * 0.001 |dx| / dy. The window takes that as a margin when dy > 1 (truncated y
 * at least 3 apart): |dx| + 2 units, which also covers the truncation and the
 * rounding of the crossing; with dy <= 0 the flat branch never hits and needs
 * none; in between the line is walked whole. Ceilings mirror the sign. The
 * walked run is in the original order, so ties resolve as before. A long
 * ordered line whose whole x extent misses the window is skipped outright,
 * and the point queries (mpCollisionGetFCCommonFloor / ...Ceil) start their
 * walk where the point can first be bracketed (ndsMPLinePointSegmentSearch).
 * Only lines of at least NDS_MP_SEGMENT_WINDOW_MIN vertices take any of it:
 * on short or folded lines the bounds cost more than they saved. */
volatile u32 gNdsMPSweepLineXRejects;

/* [*lo, *hi] for one sweep (ud +1 floor, -1 ceiling), or FALSE to walk every
 * segment. */
static sb32 __attribute__((noinline))
ndsMPSweepWindowBounds(const Vec3f *position, const Vec3f *translate, s32 ud,
                       s32 *lo, s32 *hi)
{
    s32 px;
    s32 tx;
    s32 py;
    s32 ty;
    s32 dx;
    s32 margin;

    if ((ndsMPWallSweepTruncInline(position->x, &px) == FALSE) ||
        (ndsMPWallSweepTruncInline(translate->x, &tx) == FALSE) ||
        (ndsMPWallSweepTruncInline(position->y, &py) == FALSE) ||
        (ndsMPWallSweepTruncInline(translate->y, &ty) == FALSE))
    {
        return FALSE;
    }
    dx = (px > tx) ? (px - tx) : (tx - px);
    if ((ud > 0) ? NDS_FCMP_LE(position->y, translate->y) :
                   NDS_FCMP_GE(position->y, translate->y))
    {
        margin = 0;
    }
    else if (((ud > 0) ? (py - ty) : (ty - py)) >= 3)
    {
        margin = dx + 2;
    }
    else
    {
        return FALSE;
    }
    *lo = ((px < tx) ? px : tx) - 1 - margin;
    *hi = ((px > tx) ? px : tx) + 1 + margin;
    return TRUE;
}

static inline s32 ndsMPLineVertexXAt(MPVertexArray *ids,
                                     MPVertexPosContainer *verts,
                                     u32 vertex_first, u32 k)
{
    return ndsMPVertexX(verts, ndsMPVertexID(ids, vertex_first + k));
}

/* The run [*first, *last] of a monotonic line's segments whose x span meets
 * [lo, hi] (empty when *first > *last). Segment j spans vertices j, j + 1. */
static void __attribute__((noinline))
ndsMPLineSegmentWindow(MPVertexArray *ids, MPVertexPosContainer *verts,
                       u32 vertex_first, u32 vertex_count, u32 order,
                       s32 lo, s32 hi, u32 *first, u32 *last)
{
    const sb32 up = (order == NDS_MP_LINE_XORDER_UP) ? TRUE : FALSE;
    u32 a = 0u;
    u32 b = vertex_count;

    /* The first vertex inside the window's near edge (up: x >= lo, down:
     * x <= hi); every segment ending before it misses. */
    while (a < b)
    {
        const u32 m = (a + b) >> 1;
        const s32 x = ndsMPLineVertexXAt(ids, verts, vertex_first, m);

        if ((up != FALSE) ? (x < lo) : (x > hi))
        {
            a = m + 1u;
        }
        else
        {
            b = m;
        }
    }
    *first = (a == 0u) ? 0u : (a - 1u);
    /* The first vertex past the far edge (up: x > hi, down: x < lo); every
     * segment starting there or later misses. */
    a = 0u;
    b = vertex_count;
    while (a < b)
    {
        const u32 m = (a + b) >> 1;
        const s32 x = ndsMPLineVertexXAt(ids, verts, vertex_first, m);

        if ((up != FALSE) ? (x <= hi) : (x >= lo))
        {
            a = m + 1u;
        }
        else
        {
            b = m;
        }
    }
    if (a == 0u)
    {
        *first = 1u;
        *last = 0u;
        return;
    }
    *last = ((a - 1u) < (vertex_count - 2u)) ? (a - 1u) : (vertex_count - 2u);
}

/* The point queries' (mpCollisionGetFCCommonFloor / ...Ceil) first segment
 * worth testing for `object_x`. Their loop takes the first segment whose ends
 * bracket object_x; on a line whose x never reverses, every segment before
 * the one ending at the first vertex past object_x (up: x >= object_x, down:
 * x <= object_x) ends short of it, so starting there finds the same segment.
 * Same word as the sweeps' window; NaN and infinities walk the whole line. */
static u32 __attribute__((noinline))
ndsMPLinePointSegmentSearch(MPVertexArray *ids, MPVertexPosContainer *verts,
                            s32 line_id, u32 vertex_first, u32 vertex_count,
                            f32 object_x)
{
    sb32 up;
    u32 a = 0u;
    u32 b = vertex_count;

    if ((vertex_count < NDS_MP_SEGMENT_WINDOW_MIN) || (line_id < 0) ||
        ((u32)line_id >= NDS_MP_LINE_EXTENT_MAX) ||
        (sNdsMPLineExtentValid[line_id] == 0u) ||
        (sNdsMPLineXOrder[line_id] == NDS_MP_LINE_XORDER_NONE) ||
        (((ndsFcmpBits(object_x) >> 23) & 0xffu) == 0xffu))
    {
        return 0u;
    }
    up = (sNdsMPLineXOrder[line_id] == NDS_MP_LINE_XORDER_UP) ? TRUE : FALSE;
    while (a < b)
    {
        const u32 m = (a + b) >> 1;
        f32 fx;
        f32 fy;

        ndsMPVertexF32Get(verts, ndsMPVertexID(ids, vertex_first + m), &fx,
                          &fy);
        if ((up != FALSE) ? NDS_FCMP_LT(fx, object_x) :
                            NDS_FCMP_GT(fx, object_x))
        {
            a = m + 1u;
        }
        else
        {
            b = m;
        }
    }
    return (a == 0u) ? 0u : (a - 1u);
}

/* The segment run a sweep walks on `line_id` (`state`: 0 bounds not yet
 * computed for this group, 1 held in `lo` and `hi`, 2 none). On a long line
 * whose x never reverses: FALSE when the line's whole x extent misses the
 * window (every segment's span lies inside it, so none can meet the sweep),
 * else TRUE with the window's run. Any other line: TRUE with all of it. */
static inline sb32 ndsMPSweepSegmentRun(MPVertexArray *ids,
                                        MPVertexPosContainer *verts,
                                        s32 line_id, u32 vertex_first,
                                        u32 vertex_count,
                                        const Vec3f *sweep_position,
                                        const Vec3f *sweep_translate, s32 ud,
                                        u32 *state, s32 *lo, s32 *hi,
                                        u32 *first, u32 *last)
{
    *first = 0u;
    *last = vertex_count - 2u;
    /* Only a long line whose x never reverses pays for the bounds (Yoshi's
     * Island's short or folded lines paid them for nothing: +2.5K a frame). */
    if ((vertex_count < NDS_MP_SEGMENT_WINDOW_MIN) || (line_id < 0) ||
        ((u32)line_id >= NDS_MP_LINE_EXTENT_MAX) ||
        (sNdsMPLineExtentValid[line_id] == 0u) ||
        (sNdsMPLineXOrder[line_id] == NDS_MP_LINE_XORDER_NONE))
    {
        return TRUE;
    }
    if (*state == 0u)
    {
        *state = (ndsMPSweepWindowBounds(sweep_position, sweep_translate, ud,
                                         lo, hi) != FALSE) ? 1u : 2u;
    }
    if (*state != 1u)
    {
        return TRUE;
    }
    if (((s32)sNdsMPLineExtentMaxXi[line_id] < *lo) ||
        ((s32)sNdsMPLineExtentMinXi[line_id] > *hi))
    {
        NDS_DIAG(gNdsMPSweepLineXRejects++);
        return FALSE;
    }
    ndsMPLineSegmentWindow(ids, verts, vertex_first, vertex_count,
                           sNdsMPLineXOrder[line_id], *lo, *hi, first, last);
    return TRUE;
}

/* ud: +1 floor (crossed downward), -1 ceiling (crossed upward). */
static sb32 ndsMPFCSegmentCrosses(const Vec3f *position,
                                  const Vec3f *translate,
                                  const Vec3f *v1,
                                  const Vec3f *v2,
                                  s32 ud,
                                  f32 *hit_x,
                                  f32 *hit_y)
{
    if ((position == NULL) || (translate == NULL) || (v1 == NULL) ||
        (v2 == NULL) || (hit_x == NULL) || (hit_y == NULL))
    {
        return FALSE;
    }
    return (ndsMPFCSegmentCrossesKernel(
        position->x, position->y, translate->x, translate->y,
        v1->x, v1->y, v2->x, v2->y, (int)ud, hit_x, hit_y) != 0) ?
        TRUE : FALSE;
}

/* TRUE when a motion that ends next to (tx, ty) certainly ends in front of the
 * slanted wall segment, which ndsMPCheckWallSurfaceTilt then answers no to:
 * its second question, from whole numbers (2026-12-21; it takes two float
 * divides to get there, and Hyrule Temple's walls are slanted). The side is
 * `end_side` times |dy|. An end point's truncation moves it by less than
 * |dx| + |dy|, 0.001 is less again, and the float form's rounding is under
 * |dy| / 32 and 2^-22 of the product. */
static sb32 __attribute__((noinline, target("arm")))
ndsMPTiltInFront(s32 tx, s32 ty, s32 v1x, s32 v1y, s32 dx, s32 dy, s32 lr)
{
    const s64 along = (s64)(ty - v1y) * dx;
    s64 side = ((s64)(tx - v1x) * dy) - along;
    const s64 margin = (2 * (s64)(((dx < 0) ? -dx : dx) +
                                  ((dy < 0) ? -dy : dy))) +
                       (((along < 0) ? -along : along) >> 20);

    if (dy == 0)
    {
        return FALSE;
    }
    side = ((dy < 0) != (lr < 0)) ? -side : side;
    return (side >= margin) ? TRUE : FALSE;
}

/* Main RAM: the box test (reloc_backend_mp_near.c) leaves it the few sweeps
 * with a wall in reach. */
static sb32
ndsStageMPAdjustFloorLoopWallSweep(Vec3f *position,
                                               Vec3f *translate,
                                               Vec3f *ga_last,
                                               s32 *stand_line_id,
                                               u32 *stand_coll_flags,
                                               Vec3f *angle,
                                               u32 line_kind,
                                               sb32 is_diff,
                                               const NDSMPNearBox *box)
{
    MPGeometryData *geometry = gMPCollisionGeometry;
    MPVertexLinks *links;
    MPVertexArray *ids;
    MPVertexPosContainer *verts;
    NDSMPKindGroup *group;
    u32 group_count;
    u32 i;
    s32 lr = (line_kind == nMPLineKindLWall) ? -1 : +1;
    f32 line_project_pos = 3.402823466e+38F;
    sb32 found = FALSE;

    if ((position == NULL) || (translate == NULL) ||
        ((line_kind != nMPLineKindLWall) && (line_kind != nMPLineKindRWall)) ||
        (ndsStageCollisionLoopGeometryReady() == FALSE) ||
        (gMPCollisionYakumonoDObjs == NULL))
    {
        return FALSE;
    }
    if ((sNdsMPTopologyGeometry != geometry) ||
        (gMPCollisionVertexInfo == NULL))
    {
        ndsMPCollisionEnsureLineGroups();
        if ((sNdsMPTopologyGeometry != geometry) ||
            (gMPCollisionVertexInfo == NULL))
        {
            return FALSE;
        }
    }
    if (sNdsMPKindGroupGeometry != geometry)
    {
        return FALSE;
    }
    NDS_DIAG(gNdsMPWallSweepCalls++);
    links = geometry->vertex_links;
    ids = geometry->vertex_id;
    verts = geometry->vertex_data;
    group = sNdsMPKindGroups[line_kind];
    group_count = sNdsMPKindGroupCounts[line_kind];
    for (i = 0u; i < group_count; i++, group++)
    {
        s32 first = (s32)group->first;
        s32 count = (s32)group->count;
        u32 yakumono_id = group->yakumono_id;
        DObj *yakumono_dobj;
        f32 vedge_x = 0.0F;
        f32 vedge_y = 0.0F;
        f32 dynamic_x = 0.0F;
        f32 vpdist_x = position->x;
        f32 vpdist_y = position->y;
        f32 vtdist_x = translate->x;
        f32 vtdist_y = translate->y;
        f32 vdist1;
        f32 vdist2;
        s32 range_lo;
        s32 range_hi;
        s32 y_lo;
        s32 y_hi;
        u32 frac_hi;
        s32 end[2];
        sb32 end_whole;
        s32 line_id;
        sb32 dynamic;
        NDSMPLineBox near;

        if ((count <= 0) || (yakumono_id >= NDS_MP_YAKUMONO_DOBJ_SLOTS))
        {
            continue;
        }
        if (count > 4096)
        {
            count = 4096;
        }
        yakumono_dobj = gMPCollisionYakumonoDObjs->dobjs[yakumono_id];
        if ((yakumono_dobj == NULL) ||
            (yakumono_dobj->user_data.s >= nMPYakumonoStatusOff))
        {
            continue;
        }
        dynamic = ((yakumono_dobj->anim_joint.event32 != NULL) ||
                   (yakumono_dobj->user_data.s != nMPYakumonoStatusNone)) ?
            TRUE : FALSE;
        if (box != NULL)
        {
            (void)ndsMPNearGroup(group, line_kind, box, is_diff, &near);
        }
        if (dynamic != FALSE)
        {
            vedge_x = yakumono_dobj->translate.vec.f.x;
            vedge_y = yakumono_dobj->translate.vec.f.y;
            vpdist_x -= vedge_x;
            vpdist_y -= vedge_y;
            vtdist_x -= vedge_x;
            vtdist_y -= vedge_y;
            if ((is_diff != FALSE) && (gMPCollisionSpeeds != NULL))
            {
                dynamic_x = gMPCollisionSpeeds[yakumono_id].x;
                vpdist_x += dynamic_x;
                vpdist_y += gMPCollisionSpeeds[yakumono_id].y;
            }
        }
        if (vpdist_x < vtdist_x)
        {
            vdist1 = vpdist_x - 0.001F;
            vdist2 = vtdist_x + 0.001F;
        }
        else
        {
            vdist1 = vtdist_x - 0.001F;
            vdist2 = vpdist_x + 0.001F;
        }
        /* ceil(vdist1) and floor(vdist2) from the bits (2026-09-27): the
         * truncate-then-compare form cost an __aeabi_f2iz, an __aeabi_i2f and a
         * float compare per bound, per group, per call (~180 i2f a frame).
         * Truncation toward zero plus a fraction flag gives the same integers
         * for every |v| < 2^31; anything else keeps the soft-float form. */
        {
            u32 frac;

            if (ndsMPF32TruncFrac(vdist1, &range_lo, &frac) != FALSE)
            {
                if ((frac != 0u) && NDS_MP_F32_POSITIVE(vdist1))
                {
                    range_lo++;
                }
            }
            else
            {
                range_lo = (s32)vdist1;
                if ((f32)range_lo < vdist1)
                {
                    range_lo++;
                }
            }
            if (ndsMPF32TruncFrac(vdist2, &range_hi, &frac) != FALSE)
            {
                if ((frac != 0u) && !NDS_MP_F32_POSITIVE(vdist2))
                {
                    range_hi--;
                }
            }
            else
            {
                range_hi = (s32)vdist2;
                if ((f32)range_hi > vdist2)
                {
                    range_hi--;
                }
            }
        }
        /* P2-2p8 (2026-10-05, owner: fixed point only): the motion's y span
         * as integers, floor of its low end and ceiling of its high one, for
         * the per-segment box test below. A segment whose integer x span
         * misses [range_lo, range_hi] or whose y span misses [y_lo, y_hi]
         * fails both surface tests' own bound checks (the x one carries the
         * same 0.001 slack range_lo/hi do; the y one has none), so it is
         * skipped before any float compare: exact, not an approximation.
         * Out-of-range motion keeps every segment (y_lo > y_hi never). */
        {
            const f32 y_min = NDS_FCMP_LT(vpdist_y, vtdist_y) ? vpdist_y :
                                                                vtdist_y;
            const f32 y_max = NDS_FCMP_LT(vpdist_y, vtdist_y) ? vtdist_y :
                                                                vpdist_y;
            u32 frac;

            if ((ndsMPF32TruncFrac(y_min, &y_lo, &frac) == FALSE) ||
                (ndsMPF32TruncFrac(y_max, &y_hi, &frac_hi) == FALSE))
            {
                y_lo = INT32_MIN;
                y_hi = INT32_MAX;
            }
            else
            {
                if ((frac != 0u) && !NDS_MP_F32_POSITIVE(y_min))
                {
                    y_lo--;
                }
                if ((frac_hi != 0u) && NDS_MP_F32_POSITIVE(y_max))
                {
                    y_hi++;
                }
            }
        }
        end_whole = ((ndsMPWallSweepTruncInline(vtdist_x, &end[0]) != FALSE) &&
                     (ndsMPWallSweepTruncInline(vtdist_y, &end[1]) != FALSE)) ?
            TRUE : FALSE;
        for (line_id = first; line_id < (first + count); line_id++)
        {
            const MPVertexInfo *vinfo;
            u32 vertex_first;
            u32 vertex_count;
            u32 vertex;
            s32 vpos_x;
            s32 vpos_y;

            if (line_id >= gMPCollisionLinesNum)
            {
                break;
            }
            vinfo = &gMPCollisionVertexInfo->vertex_info[line_id];
            /* Lines are ordered by x within a group -- ascending for LWalls,
             * descending for RWalls -- so the far-side miss ends the group. */
            if (lr < 0)
            {
                if ((s32)vinfo->coll_pos_next < range_lo)
                {
                    continue;
                }
                if ((s32)vinfo->coll_pos_prev > range_hi)
                {
                    break;
                }
            }
            else
            {
                if ((s32)vinfo->coll_pos_prev > range_hi)
                {
                    continue;
                }
                if ((s32)vinfo->coll_pos_next < range_lo)
                {
                    break;
                }
            }
            if ((box != NULL) &&
                !NDS_MP_BOXES_MEET(near, &sNdsMPLineBoxes[line_id]))
            {
                continue;
            }
            vertex_first = ndsMPVertexLinkFirst(links, (u32)line_id);
            vertex_count = ndsMPVertexLinkCount(links, (u32)line_id);
            if ((vertex_count < 2u) || (vertex_count > 128u))
            {
                NDS_DIAG(gNdsStageCollisionLoopBadVertexCount++);
                continue;
            }
            vpos_x = ndsMPVertexX(verts, ndsMPVertexID(ids, vertex_first));
            vpos_y = ndsMPVertexY(verts, ndsMPVertexID(ids, vertex_first));
            for (vertex = vertex_first;
                 vertex < (vertex_first + vertex_count - 1u); vertex++)
            {
                s32 prev_x = vpos_x;
                s32 prev_y = vpos_y;
                u32 next_id = ndsMPVertexID(ids, vertex + 1u);
                f32 hit_x;
                f32 hit_y;
                f32 project;
                sb32 flat;

                vpos_x = ndsMPVertexX(verts, next_id);
                vpos_y = ndsMPVertexY(verts, next_id);
                flat = (prev_x == vpos_x) ? TRUE : FALSE;
                NDS_DIAG(gNdsMPWallSweepSegmentTests++);
                /* The integer box test (see y_lo above). One unit of slack
                 * on x covers the rounding of the tests' own +-0.001. */
                if ((((prev_x > vpos_x) ? prev_x : vpos_x) + 1 < range_lo) ||
                    (((prev_x < vpos_x) ? prev_x : vpos_x) - 1 > range_hi) ||
                    (((prev_y > vpos_y) ? prev_y : vpos_y) < y_lo) ||
                    (((prev_y < vpos_y) ? prev_y : vpos_y) > y_hi))
                {
                    continue;
                }
                if (flat != FALSE)
                {
                    if (((lr < 0) ? (vtdist_x > vpdist_x) :
                                    (vtdist_x < vpdist_x)) == FALSE)
                    {
                        continue;
                    }
                    if (ndsMPCheckLRSurfaceFlat(prev_x, prev_y, vpos_y,
                            vpdist_x, vpdist_y, vtdist_x, vtdist_y,
                            &hit_x, &hit_y) == FALSE)
                    {
                        continue;
                    }
                }
                else if (((end_whole != FALSE) &&
                          (ndsMPTiltInFront(end[0], end[1], prev_x, prev_y,
                                            vpos_x - prev_x, vpos_y - prev_y,
                                            lr) != FALSE)) ||
                         (ndsMPCheckWallSurfaceTilt(prev_x, prev_y, vpos_x,
                             vpos_y, vpdist_x, vpdist_y, vtdist_x, vtdist_y,
                             lr, &hit_x, &hit_y) == FALSE))
                {
                    continue;
                }
                project = hit_x - (vpdist_x - dynamic_x);
                if (project < 0.0F)
                {
                    project = -project;
                }
                if (line_project_pos <= project)
                {
                    continue;
                }
                if (ga_last != NULL)
                {
                    ga_last->x = hit_x + vedge_x;
                    ga_last->y = hit_y + vedge_y;
                    ga_last->z = 0.0F;
                }
                if (stand_line_id != NULL)
                {
                    *stand_line_id = line_id;
                }
                if (angle != NULL)
                {
                    if (flat != FALSE)
                    {
                        angle->x = (f32)lr;
                        angle->y = 0.0F;
                        angle->z = 0.0F;
                    }
                    else
                    {
                        ndsMPGetLRAngle(angle, prev_x, prev_y, vpos_x, vpos_y,
                                        lr);
                    }
                }
                if (stand_coll_flags != NULL)
                {
                    *stand_coll_flags = ndsMPVertexFlags(
                        verts, ndsMPVertexID(ids, vertex));
                }
                line_project_pos = project;
                found = TRUE;
            }
        }
    }
    if (found != FALSE)
    {
        NDS_DIAG(gNdsMPWallSweepHits++);
    }
    return found;
}

/* The four wall sweeps: the box test's answer, and the sweep over the lines
 * it leaves. */
static sb32 ndsMPCheckWallLineCollision(Vec3f *position, Vec3f *translate,
                                        Vec3f *ga_last, s32 *stand_line_id,
                                        u32 *stand_coll_flags, Vec3f *angle,
                                        u32 line_kind, sb32 is_diff)
{
    NDSMPNearBox box;
    const u32 near = ndsMPNearSegment(position, translate, line_kind, is_diff,
                                      &box);

    return (near == FALSE) ? FALSE :
        ndsStageMPAdjustFloorLoopWallSweep(
            position, translate, ga_last, stand_line_id, stand_coll_flags,
            angle, line_kind, is_diff,
            (near != NDS_MP_NEAR_UNKNOWN) ? &box : NULL);
}

sb32 mpCollisionCheckLWallLineCollisionSame(Vec3f *position,
                                            Vec3f *translate,
                                            Vec3f *ga_last,
                                            s32 *stand_line_id,
                                            u32 *stand_coll_flags,
                                            Vec3f *angle)
{
    return ndsMPCheckWallLineCollision(position, translate, ga_last,
                                       stand_line_id, stand_coll_flags, angle,
                                       nMPLineKindLWall, FALSE);
}

sb32 mpCollisionCheckRWallLineCollisionSame(Vec3f *position,
                                            Vec3f *translate,
                                            Vec3f *ga_last,
                                            s32 *stand_line_id,
                                            u32 *stand_coll_flags,
                                            Vec3f *angle)
{
    return ndsMPCheckWallLineCollision(position, translate, ga_last,
                                       stand_line_id, stand_coll_flags, angle,
                                       nMPLineKindRWall, FALSE);
}

sb32 mpCollisionCheckLWallLineCollisionDiff(Vec3f *position,
                                            Vec3f *translate,
                                            Vec3f *ga_last,
                                            s32 *stand_line_id,
                                            u32 *stand_coll_flags,
                                            Vec3f *angle)
{
    return ndsMPCheckWallLineCollision(position, translate, ga_last,
                                       stand_line_id, stand_coll_flags, angle,
                                       nMPLineKindLWall, TRUE);
}

sb32 mpCollisionCheckRWallLineCollisionDiff(Vec3f *position,
                                            Vec3f *translate,
                                            Vec3f *ga_last,
                                            s32 *stand_line_id,
                                            u32 *stand_coll_flags,
                                            Vec3f *angle)
{
    return ndsMPCheckWallLineCollision(position, translate, ga_last,
                                       stand_line_id, stand_coll_flags, angle,
                                       nMPLineKindRWall, TRUE);
}

/* mpcollision.c:315 mpCollisionGetLRCommon. The earlier form interpolated
 * between a wall's first and last vertex and always answered (+-1, 0); a
 * multi-segment wall and a slanted one both need the segment that spans the
 * object's y, and the source's 0.001 tolerance at the two ends. */
static sb32 ndsMPGetLRCommonWall(s32 line_id, Vec3f *object_pos,
                                 f32 *dist, u32 *flags, Vec3f *angle,
                                 u32 line_kind)
{
    MPGeometryData *geometry = gMPCollisionGeometry;
    Vec3f object_local;
    u32 vertex_first;
    u32 vertex_count;
    u32 vertex;
    u32 segment;
    s32 v1x;
    s32 v1y;
    s32 v2x;
    s32 v2y;
    f32 vnear;
    f32 vfar;
    f32 object_y;
    f32 wall_x;

    if ((object_pos == NULL) ||
        (ndsMPGetLineKindForLineID(line_id) != (s32)line_kind) ||
        (ndsMPLinePositionWorldToLocal(line_id, object_pos, &object_local) ==
         FALSE))
    {
        return FALSE;
    }
    vertex_first = ndsMPVertexLinkFirst(geometry->vertex_links, (u32)line_id);
    vertex_count = ndsMPVertexLinkCount(geometry->vertex_links, (u32)line_id);
    if ((vertex_count < 2u) || (vertex_count > 128u))
    {
        NDS_DIAG(gNdsStageCollisionLoopBadVertexCount++);
        return FALSE;
    }
    v1y = ndsMPVertexY(geometry->vertex_data,
                       ndsMPVertexID(geometry->vertex_id, vertex_first));
    v2y = ndsMPVertexY(geometry->vertex_data,
                       ndsMPVertexID(geometry->vertex_id,
                                     vertex_first + vertex_count - 1u));
    if (v2y < v1y)
    {
        vfar = (f32)v1y;
        vnear = (f32)v2y;
    }
    else
    {
        vfar = (f32)v2y;
        vnear = (f32)v1y;
    }
    object_y = object_local.y;
    if ((object_y <= (vnear - 0.001F)) || ((vfar + 0.001F) <= object_y))
    {
        return FALSE;
    }
    if (object_y <= vnear)
    {
        object_y = vnear;
    }
    else if (vfar <= object_y)
    {
        object_y = vfar;
    }
    segment = vertex_first;
    if (vertex_count != 2u)
    {
        for (vertex = vertex_first;
             vertex < (vertex_first + vertex_count - 1u); vertex++)
        {
            s32 y1 = ndsMPVertexY(geometry->vertex_data,
                                  ndsMPVertexID(geometry->vertex_id, vertex));
            s32 y2 = ndsMPVertexY(geometry->vertex_data,
                                  ndsMPVertexID(geometry->vertex_id,
                                                vertex + 1u));

            segment = vertex;
            if ((((f32)y1 <= object_y) && (object_y <= (f32)y2)) ||
                (((f32)y2 <= object_y) && (object_y <= (f32)y1)))
            {
                break;
            }
        }
    }
    v1x = ndsMPVertexX(geometry->vertex_data,
                       ndsMPVertexID(geometry->vertex_id, segment));
    v1y = ndsMPVertexY(geometry->vertex_data,
                       ndsMPVertexID(geometry->vertex_id, segment));
    v2x = ndsMPVertexX(geometry->vertex_data,
                       ndsMPVertexID(geometry->vertex_id, segment + 1u));
    v2y = ndsMPVertexY(geometry->vertex_data,
                       ndsMPVertexID(geometry->vertex_id, segment + 1u));
    if (flags != NULL)
    {
        *flags = ndsMPVertexFlags(geometry->vertex_data,
                                  ndsMPVertexID(geometry->vertex_id, segment));
    }
    if (v2y == v1y)
    {
        wall_x = ((f32)v1x + (f32)v2x) * 0.5F;
    }
    else
    {
        /* mpCollisionGetLineDistanceLR */
        wall_x = (f32)v1x + (((object_y - (f32)v1y) /
            ((f32)v2y - (f32)v1y)) * ((f32)v2x - (f32)v1x));
    }
    if (dist != NULL)
    {
        *dist = wall_x - object_local.x;
    }
    if (angle != NULL)
    {
        ndsMPGetLRAngle(angle, v1x, v1y, v2x, v2y,
                        (line_kind == nMPLineKindLWall) ? -1 : +1);
    }
    return TRUE;
}

sb32 mpCollisionGetLRCommonLWall(s32 line_id, Vec3f *object_pos,
                                 f32 *dist, u32 *flags, Vec3f *angle)
{
    return ndsMPGetLRCommonWall(line_id, object_pos, dist, flags, angle,
                                nMPLineKindLWall);
}

sb32 mpCollisionGetLRCommonRWall(s32 line_id, Vec3f *object_pos,
                                 f32 *dist, u32 *flags, Vec3f *angle)
{
    return ndsMPGetLRCommonWall(line_id, object_pos, dist, flags, angle,
                                nMPLineKindRWall);
}

static void ndsMPGetWallEdgeU(s32 line_id, Vec3f *object_pos)
{
    Vec3f a;
    Vec3f b;

    if (object_pos == NULL)
    {
        return;
    }
    if (ndsMPFindLineEndpoints(line_id, &a, &b, NULL, NULL) == FALSE)
    {
        object_pos->x = 0.0F;
        object_pos->y = 0.0F;
        object_pos->z = 0.0F;
        return;
    }
    *object_pos = (a.y >= b.y) ? a : b;
    if (ndsMPLinePositionLocalToWorld(line_id, object_pos) == FALSE)
    {
        object_pos->x = 0.0F;
        object_pos->y = 0.0F;
        object_pos->z = 0.0F;
    }
}

void mpCollisionGetLWallEdgeU(s32 line_id, Vec3f *object_pos)
{
    ndsMPGetWallEdgeU(line_id, object_pos);
}

void mpCollisionGetRWallEdgeU(s32 line_id, Vec3f *object_pos)
{
    ndsMPGetWallEdgeU(line_id, object_pos);
}
