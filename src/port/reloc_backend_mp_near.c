/* Map collision, what is near: the box test over a stage's lines that answers
 * most line queries before a line is read, the map step's tests that ask it
 * once for all their sweeps, and the CPU players' floor query. A slice of
 * reloc_backend.c, after reloc_backend_mp_lines.c. */

/* THE BOX TEST (2026-12-21). An airborne fighter's map step sweeps five
 * segments against each wall kind, three against the ceilings and three against
 * the floors, and looks for a cliff with another (mpprocess.c:1031-2110): ~15K
 * ticks a fighter tick, nearly all of it spent where no line is within reach.
 * A sweep that hits a line hits it inside both of their boxes -- the source's
 * surface tests gate on exactly that, with 0.001 of slack -- so when the boxes
 * of a kind's lines all miss a box around the segments it is swept with, each
 * of those sweeps returns FALSE having written nothing.
 *
 * All in whole units. An operand's truncation is within 1 of it, a sweep's end
 * is a rounded sum of two and a moving platform's edge and speed are two more,
 * so NDS_MP_NEAR_SLACK covers them; an operand past 2^20 has every line
 * near. */
#define NDS_MP_NEAR_SLACK 6

typedef struct NDSMPNearBox
{
    s32 x_lo;
    s32 x_hi;
    s32 y_lo;
    s32 y_hi;
} NDSMPNearBox;

/* trunc(v) when |v| < 2^20, else FALSE. */
static inline sb32 ndsMPWallSweepTruncInline(f32 v, s32 *out)
{
    u32 b;
    u32 e;
    s32 t;

    __builtin_memcpy(&b, &v, sizeof(b));
    e = (b >> 23) & 0xffu;
    if (e < 127u)
    {
        *out = 0;
        return TRUE;
    }
    if (e >= 147u)
    {
        return FALSE;
    }
    t = (s32)(((b & 0x7fffffu) | 0x800000u) >> (150u - e));
    *out = ((b & 0x80000000u) != 0u) ? -t : t;
    return TRUE;
}

#define NDS_MP_BOXES_MEET(q, line)                                     \
    (((((q).hi - (line)->lo) & ((line)->hi - (q).lo)) &                \
      NDS_MP_LINE_BOX_GUARD) == NDS_MP_LINE_BOX_GUARD)

/* Every group's platform as it stands. */
static void __attribute__((noinline)) ndsMPPlatformsRefresh(void)
{
    const GObj *owner = NULL;
    sb32 is_one_owner = TRUE;
    u32 kind;

    for (kind = 0u; kind < nMPLineKindEnumCount; kind++)
    {
        NDSMPKindGroup *g = sNdsMPKindGroups[kind];
        NDSMPKindGroup *const end = g + sNdsMPKindGroupCounts[kind];

        for (; g < end; g++)
        {
            const DObj *dobj;

            g->state = 0u;
            g->edge[0] = g->edge[1] = 0;
            g->speed[0] = g->speed[1] = 0;
            if (g->yakumono_id >= NDS_MP_YAKUMONO_DOBJ_SLOTS)
            {
                g->state = NDS_MP_GROUP_NONE | NDS_MP_GROUP_FAR;
                continue;
            }
            dobj = gMPCollisionYakumonoDObjs->dobjs[g->yakumono_id];
            if (dobj == NULL)
            {
                g->state = NDS_MP_GROUP_NONE;
                continue;
            }
            is_one_owner = ((owner == NULL) || (owner == dobj->parent_gobj)) ?
                is_one_owner : FALSE;
            owner = dobj->parent_gobj;
            if (dobj->user_data.s >= nMPYakumonoStatusOff)
            {
                g->state = NDS_MP_GROUP_OFF;
                continue;
            }
            if ((dobj->anim_joint.event32 == NULL) &&
                (dobj->user_data.s == nMPYakumonoStatusNone))
            {
                continue;
            }
            g->state = NDS_MP_GROUP_OWN;
            if (ndsF32Truncs(&dobj->translate.vec.f.x, g->edge, 2u) ==
                FALSE)
            {
                g->state |= NDS_MP_GROUP_FAR;
            }
            if (gMPCollisionSpeeds != NULL)
            {
                const Vec3f *moved = &gMPCollisionSpeeds[g->yakumono_id];

                if (ndsF32Truncs(&moved->x, g->speed, 2u) == FALSE)
                {
                    g->state |= NDS_MP_GROUP_STEPS_FAR;
                }
                if (g->speed[0] < 0)
                {
                    g->speed[0] = -g->speed[0];
                }
            }
        }
    }
    sNdsMPPlatformGObj = (is_one_owner != FALSE) ? owner : NULL;
    sNdsMPPlatformSeen = sNdsMPPlatformStamp;
}

/* `box` moved by `edge` and grown, as the lines hold their boxes. */
static inline __attribute__((always_inline)) void
ndsMPNearQuery(const NDSMPNearBox *box, const s32 *edge, s32 wide_x,
               s32 wide_y, NDSMPLineBox *q)
{
    q->lo = ndsMPBoxLo(box->x_lo - edge[0] - wide_x) |
        (ndsMPBoxLo(box->y_lo - edge[1] - wide_y) << 16);
    q->hi = ndsMPBoxHi(box->x_hi - edge[0] + wide_x) |
        (ndsMPBoxHi(box->y_hi - edge[1] + wide_y) << 16) |
        NDS_MP_LINE_BOX_GUARD;
}

/* `box` as group `g`'s lines hold their boxes, in the group's own frame: a
 * line NDS_MP_BOXES_MEET says it misses cannot be hit. FALSE when the group is
 * switched off. */
static sb32 __attribute__((noinline, target("arm")))
ndsMPNearGroup(const NDSMPKindGroup *g, const NDSMPNearBox *box, sb32 is_diff,
               NDSMPLineBox *q)
{
    const u32 state = g->state;
    s32 wide_x = NDS_MP_NEAR_SLACK;
    s32 wide_y = NDS_MP_NEAR_SLACK;

    if ((state & NDS_MP_GROUP_OFF) != 0u)
    {
        return FALSE;
    }
    if (((state & NDS_MP_GROUP_FAR) != 0u) ||
        ((is_diff != FALSE) && ((state & NDS_MP_GROUP_STEPS_FAR) != 0u)))
    {
        q->lo = 0u;
        q->hi = 0xffffffffu;
        return TRUE;
    }
    if (is_diff != FALSE)
    {
        /* The speed moves the segment's start. */
        wide_x += g->speed[0];
        wide_y += (g->speed[1] < 0) ? -g->speed[1] : g->speed[1];
    }
    ndsMPNearQuery(box, g->edge, wide_x, wide_y, q);
    return TRUE;
}

/* BY SEGMENT (2026-12-24). `q` meets the box of line `line_id`: does it come to one of
 * its segments? A sweep hits a sloped segment only if it begins on the one side of its
 * line, or within 0.001 of it, and ends on the other (nds_mp_floor_crossing.h): what
 * lies on one side with all its corners is not hit, and `q`'s slack is wider than all
 * of that. The query answers for whole sweeps, so which line of several wins stays
 * with them. Before this a flame over Sector Z's hull had the floor swept three times
 * a tick, for nothing. */
static sb32 __attribute__((noinline, optimize("Os"), target("arm")))
ndsMPNearSlope(const NDSMPLineBox *q, s32 line_id)
{
    const u16 *const first = &sNdsMPSlopes.first[line_id];
    const NDSMPSlope *slope = &sNdsMPSlopes.slopes[first[0]];
    const NDSMPSlope *const end = &sNdsMPSlopes.slopes[first[1]];

    if ((line_id == sNdsMPSlopes.except) || (slope == end))
    {
        return (line_id != sNdsMPSlopes.except) ? TRUE : FALSE;
    }
    do
    {
        if (NDS_MP_BOXES_MEET(*q, &slope->box))
        {
            /* The query's box in whole units, from the segment's left end. */
            s32 left = (s32)((q->lo & 0x7fffu) << 1) - 0x8000 - slope->x;
            s32 right = (s32)((q->hi & 0x7fffu) << 1) - 0x8000 - slope->x;
            const s32 low = (s32)((q->lo >> 15) & 0xfffeu) - 0x8000 - slope->y;
            const s32 high = (s32)((q->hi >> 15) & 0xfffeu) - 0x8000 - slope->y;

            if (slope->dy < 0)
            {
                const s32 other = left;

                left = right;
                right = other;
            }
            /* Its lowest corner over the segment's line and its highest, `dx` times
             * as high as they are. */
            if ((((low * slope->dx) - (right * slope->dy)) <= 0) &&
                (((high * slope->dx) - (left * slope->dy)) >= 0))
            {
                return TRUE;
            }
        }
    }
    while (++slope < end);
    return FALSE;
}

/* TRUE when a line of `line_kind` may meet `box`. */
static sb32 __attribute__((noinline, target("arm")))
ndsMPNearLine(u32 line_kind, const NDSMPNearBox *box, sb32 is_diff)
{
    static const NDSMPKindGroup at_rest;
    const NDSMPLineBox *const lines = sNdsMPLineBoxes;
    const NDSMPKindGroup *g = sNdsMPKindGroups[line_kind];
    const NDSMPKindGroup *const end = g + sNdsMPKindGroupCounts[line_kind];
    NDSMPLineBox still;

    /* What does not move is all in one frame. */
    (void)ndsMPNearGroup(&at_rest, box, FALSE, &still);
    for (; g < end; g++)
    {
        const NDSMPLineBox *line = lines + g->first;
        const NDSMPLineBox *const line_end = line + g->count;
        NDSMPLineBox own;
        const NDSMPLineBox *q = &still;

        if ((g->state & (NDS_MP_GROUP_OFF | NDS_MP_GROUP_FAR |
                         NDS_MP_GROUP_OWN)) != 0u)
        {
            if (ndsMPNearGroup(g, box, is_diff, &own) == FALSE)
            {
                continue;
            }
            q = &own;
        }
        for (; line < line_end; line++)
        {
            if (NDS_MP_BOXES_MEET(*q, line) &&
                (ndsMPNearSlope(q, (s32)(line - lines)) != FALSE))
            {
                return TRUE;
            }
        }
    }
    return FALSE;
}

/* The boxes describe the geometry in use. Proved once per geometry and heap
 * generation: within both, only a topology reset or rebuild (which clears the
 * proof) or a scene's end (a new generation) can change what it tests. */
static sb32 __attribute__((noinline)) ndsMPNearProve(void)
{
    MPGeometryData *geometry = gMPCollisionGeometry;

    if ((geometry == NULL) || (sNdsMPKindGroupGeometry != geometry) ||
        (sNdsMPTopologyGeometry != geometry) || (sNdsMPLineBoxes == NULL) ||
        (gMPCollisionVertexInfo == NULL) ||
        (gMPCollisionYakumonoDObjs == NULL) ||
        (ndsStageCollisionLoopGeometryReady() == FALSE))
    {
        return FALSE;
    }
    sNdsMPNearGeometry = geometry;
    sNdsMPNearGeneration = gNdsTaskmanHeapGeneration;
    sNdsMPPlatformStamp++;
    return TRUE;
}

static inline sb32 ndsMPNearReady(void)
{
    if ((gMPCollisionGeometry != sNdsMPNearGeometry) ||
        (gMPCollisionGeometry == NULL) ||
        (sNdsMPNearGeneration != gNdsTaskmanHeapGeneration))
    {
        if (ndsMPNearProve() == FALSE)
        {
            return FALSE;
        }
    }
    if (sNdsMPPlatformSeen != sNdsMPPlatformStamp)
    {
        ndsMPPlatformsRefresh();
    }
    return TRUE;
}

static inline void ndsMPNearSpan(s32 a, s32 b, s32 *lo, s32 *hi)
{
    *lo = (a < b) ? a : b;
    *hi = (a < b) ? b : a;
}

/* One sweep's own question. FALSE: no line of the kind can be hit. TRUE: `box`
 * tells which may be. NDS_MP_NEAR_UNKNOWN: any. */
#define NDS_MP_NEAR_UNKNOWN 2u

static u32 __attribute__((noinline))
ndsMPNearSegment(const Vec3f *from, const Vec3f *to, u32 line_kind,
                 sb32 is_diff, NDSMPNearBox *box)
{
    s32 f[2];
    s32 t[2];

    if ((from == NULL) || (to == NULL) || (ndsMPNearReady() == FALSE) ||
        (ndsF32Truncs(&from->x, f, 2u) == FALSE) ||
        (ndsF32Truncs(&to->x, t, 2u) == FALSE))
    {
        return NDS_MP_NEAR_UNKNOWN;
    }
    ndsMPNearSpan(f[0], t[0], &box->x_lo, &box->x_hi);
    ndsMPNearSpan(f[1], t[1], &box->y_lo, &box->y_hi);
    return (u32)ndsMPNearLine(line_kind, box, is_diff);
}

/* THE MAP STEP'S QUESTION. mpProcessUpdateMain's step tests one object at one
 * place, wall by wall, ceiling, floor and cliff: what is near is worked out
 * when a test first asks and held for the rest of the step, for as long as the
 * object has not been moved. */
typedef struct NDSMPNearHeld
{
    const MPCollData *coll_data;    /* NULL: nothing held */
    sb32 is_step;                   /* inside a step: worth holding */
    u32 prev_x;                     /* the positions' bits */
    u32 prev_y;
    u32 x;
    u32 y;
    s32 walls_y;                    /* whole y the walls were worked out for */
    u32 known;
    u32 near;
} NDSMPNearHeld;
static NDSMPNearHeld sNdsMPNearHeld;

/* Following a slope moves an object between its wall test and its floor-edge
 * test: the walls' box is that much taller, and stays good for it. */
#define NDS_MP_NEAR_RISE 24

void ndsMPNearStep(sb32 is_step)
{
    sNdsMPNearHeld.coll_data = NULL;
    sNdsMPNearHeld.is_step = is_step;
}

/* A position and the box on it, in the floats' own order. */
typedef struct NDSMPNearPose
{
    s32 x;
    s32 y;
    s32 top;
    s32 center;
    s32 bottom;
    s32 width;
} NDSMPNearPose;

static sb32 ndsMPNearPoseLoad(NDSMPNearPose *pose, const Vec3f *position,
                              const MPObjectColl *box)
{
    if ((ndsF32Truncs(&position->x, &pose->x, 2u) == FALSE) ||
        (ndsF32Truncs(&box->top, &pose->top, 4u) == FALSE))
    {
        return FALSE;
    }
    pose->top += pose->y;
    pose->center += pose->y;
    pose->bottom += pose->y;
    pose->width = (pose->width < 0) ? -pose->width : pose->width;
    return TRUE;
}

static inline void ndsMPNearGrow(s32 a, s32 *lo, s32 *hi)
{
    *lo = (a < *lo) ? a : *lo;
    *hi = (a > *hi) ? a : *hi;
}

/* One segment of the step's own, from the previous box's `from_y` to the
 * current one's `to_y`, `width` to either side. */
static u32 ndsMPNearSweep(const NDSMPNearPose *was, const NDSMPNearPose *now,
                          u32 line_kind, s32 from_y, s32 to_y, s32 width,
                          sb32 is_diff)
{
    NDSMPNearBox box;

    ndsMPNearSpan(was->x, now->x, &box.x_lo, &box.x_hi);
    box.x_lo -= width;
    box.x_hi += width;
    ndsMPNearSpan(from_y, to_y, &box.y_lo, &box.y_hi);
    return (u32)ndsMPNearLine(line_kind, &box, is_diff);
}

u32 __attribute__((noinline))
ndsMPNear(const MPCollData *coll_data, u32 parts)
{
    NDSMPNearHeld *const held = &sNdsMPNearHeld;
    const Vec3f *translate = coll_data->p_translate;
    const MPObjectColl *was_box = coll_data->p_map_coll;
    const MPObjectColl *now_box = &coll_data->map_coll;
    const sb32 is_diff =
        (coll_data->update_tic != gMPCollisionUpdateTic) ? TRUE : FALSE;
    NDSMPNearPose was;
    NDSMPNearPose now;
    NDSMPNearBox box;

    if ((held->coll_data == coll_data) &&
        (held->prev_x == ndsFcmpBits(coll_data->pos_prev.x)) &&
        (held->prev_y == ndsFcmpBits(coll_data->pos_prev.y)) &&
        (held->x == ndsFcmpBits(translate->x)))
    {
        if (held->y != ndsFcmpBits(translate->y))
        {
            s32 y;

            held->known &=
                ((ndsMPWallSweepTruncInline(translate->y, &y) != FALSE) &&
                 ((y - held->walls_y) <= NDS_MP_NEAR_RISE) &&
                 ((y - held->walls_y) >= -NDS_MP_NEAR_RISE)) ?
                    NDS_MP_NEAR_WALLS : 0u;
            held->near &= held->known;
            held->y = ndsFcmpBits(translate->y);
        }
        if ((parts & ~held->known) == 0u)
        {
            return held->near & parts;
        }
    }
    else
    {
        held->coll_data = (held->is_step != FALSE) ? coll_data : NULL;
        held->prev_x = ndsFcmpBits(coll_data->pos_prev.x);
        held->prev_y = ndsFcmpBits(coll_data->pos_prev.y);
        held->x = ndsFcmpBits(translate->x);
        held->y = ndsFcmpBits(translate->y);
        held->known = 0u;
        held->near = 0u;
    }
    if ((ndsMPNearReady() == FALSE) ||
        (ndsMPNearPoseLoad(&was, &coll_data->pos_prev, was_box) == FALSE) ||
        (ndsMPNearPoseLoad(&now, translate, now_box) == FALSE))
    {
        held->known = 0u;
        return parts;
    }
    parts &= ~held->known;
    if ((parts & NDS_MP_NEAR_WALLS) != 0u)
    {
        /* Every segment of either wall test, and of the floor-edge test. */
        const s32 width = (was.width > now.width) ? was.width : now.width;

        ndsMPNearSpan(was.x, now.x, &box.x_lo, &box.x_hi);
        box.x_lo -= width;
        box.x_hi += width;
        ndsMPNearSpan(was.top, now.top, &box.y_lo, &box.y_hi);
        ndsMPNearGrow(was.center, &box.y_lo, &box.y_hi);
        ndsMPNearGrow(now.center, &box.y_lo, &box.y_hi);
        ndsMPNearGrow(was.bottom, &box.y_lo, &box.y_hi);
        ndsMPNearGrow(now.bottom, &box.y_lo, &box.y_hi);
        box.y_lo -= NDS_MP_NEAR_RISE;
        box.y_hi += NDS_MP_NEAR_RISE;
        if (ndsMPNearLine(nMPLineKindLWall, &box, is_diff) != FALSE)
        {
            held->near |= NDS_MP_NEAR_LWALL;
        }
        if (ndsMPNearLine(nMPLineKindRWall, &box, is_diff) != FALSE)
        {
            held->near |= NDS_MP_NEAR_RWALL;
        }
        held->walls_y = now.y;
        held->known |= NDS_MP_NEAR_WALLS;
    }
    if ((parts & NDS_MP_NEAR_CEILS) != 0u)
    {
        const s32 width = (was.width > now.width) ? was.width : now.width;

        if (ndsMPNearSweep(&was, &now, nMPLineKindCeil, was.center, now.center,
                           width, is_diff) != 0u)
        {
            held->near |= NDS_MP_NEAR_SIDE_CEIL;
        }
        if (ndsMPNearSweep(&was, &now, nMPLineKindCeil, was.top, now.top, 0,
                           is_diff) != 0u)
        {
            held->near |= NDS_MP_NEAR_CEIL;
        }
        held->known |= NDS_MP_NEAR_CEILS;
    }
    if ((parts & NDS_MP_NEAR_FLOORS) != 0u)
    {
        const s32 width = (was.width > now.width) ? was.width : now.width;

        if (ndsMPNearSweep(&was, &now, nMPLineKindFloor, was.center, now.center,
                           width, is_diff) != 0u)
        {
            held->near |= NDS_MP_NEAR_SIDE_FLOOR;
        }
        if (ndsMPNearSweep(&was, &now, nMPLineKindFloor, was.bottom, now.bottom,
                           0, is_diff) != 0u)
        {
            held->near |= NDS_MP_NEAR_FLOOR;
        }
        held->known |= NDS_MP_NEAR_FLOORS;
    }
    if ((parts & NDS_MP_NEAR_CLIFF) != 0u)
    {
        const Vec2f *reach = &coll_data->cliffcatch_coll;
        s32 at[2];

        if ((ndsF32Truncs(&reach->x, at, 2u) == FALSE) ||
            (ndsMPNearSweep(&was, &now, nMPLineKindFloor, was.y + at[1],
                            now.y + at[1], (at[0] < 0) ? -at[0] : at[0],
                            is_diff) != 0u))
        {
            held->near |= NDS_MP_NEAR_CLIFF;
        }
        held->known |= NDS_MP_NEAR_CLIFF;
    }
    return held->near;
}

/* TRUE when the bottom's sweep may meet a floor other than `line_id`. */
sb32 ndsMPNearOtherFloor(const MPCollData *coll_data, s32 line_id)
{
    NDSMPNearPose was;
    NDSMPNearPose now;
    u32 near;

    if ((ndsMPNearReady() == FALSE) ||
        (ndsMPNearPoseLoad(&was, &coll_data->pos_prev, coll_data->p_map_coll) ==
         FALSE) ||
        (ndsMPNearPoseLoad(&now, coll_data->p_translate, &coll_data->map_coll) ==
         FALSE))
    {
        return TRUE;
    }
    sNdsMPSlopes.except = line_id;
    near = ndsMPNearSweep(
        &was, &now, nMPLineKindFloor, was.bottom, now.bottom, 0,
        (coll_data->update_tic != gMPCollisionUpdateTic) ? TRUE : FALSE);
    sNdsMPSlopes.except = -1;
    return (sb32)near;
}

/* A WHOLE STEP IN ONE QUESTION (ndsMPProcessUpdateFree). FALSE when no line comes near
 * the way of the object's box from pos_prev to `to`: none of the four AdjNew tests'
 * sweeps would hit one, for all of them lie in the box around that way. TRUE
 * otherwise, and for what this does not judge: a tic of more than one step, and a box
 * that is not the last tic's. */
sb32 NDS_SMALL
ndsMPNearStepAny(const MPCollData *coll_data, const Vec3f *to)
{
    const Vec3f *const prev = &coll_data->pos_prev;
    const sb32 is_diff =
        (coll_data->update_tic != gMPCollisionUpdateTic) ? TRUE : FALSE;
    NDSMPNearBox box;
    s32 coll[4];                    /* top, center, bottom, width */
    s32 from[2];
    s32 at[2];
    s32 end[2];
    s32 low;
    s32 high;
    u32 kind;

    if ((coll_data->p_map_coll != &coll_data->map_coll) ||
        (ndsMPNearReady() == FALSE) ||
        (ndsF32Truncs(&prev->x, from, 2u) == FALSE) ||
        (ndsF32Truncs(&to->x, end, 2u) == FALSE) ||
        (ndsF32Truncs(&coll_data->p_translate->x, at, 2u) == FALSE) ||
        (ndsF32Truncs(&coll_data->map_coll.top, coll, 4u) == FALSE))
    {
        return TRUE;
    }
    /* mpProcessUpdateMain takes a move of more than 250 in several steps. */
    if (((u32)(at[0] - from[0] + 248) > 496u) ||
        ((u32)(at[1] - from[1] + 248) > 496u))
    {
        return TRUE;
    }
    low = high = coll[0];
    ndsMPNearGrow(coll[1], &low, &high);
    ndsMPNearGrow(coll[2], &low, &high);
    coll[3] = (coll[3] < 0) ? -coll[3] : coll[3];
    ndsMPNearSpan(from[0], end[0], &box.x_lo, &box.x_hi);
    box.x_lo -= coll[3];
    box.x_hi += coll[3];
    ndsMPNearSpan(from[1], end[1], &box.y_lo, &box.y_hi);
    box.y_lo += low;
    box.y_hi += high;
    /* The floors first: they are what is near most often. */
    for (kind = nMPLineKindFloor; kind < nMPLineKindEnumCount; kind++)
    {
        if (ndsMPNearLine(kind, &box, is_diff) != FALSE)
        {
            return TRUE;
        }
    }
    return FALSE;
}

/* One segment of a wall test, from the previous box to the current one (Diff
 * on the tick's first step, as the source picks) or within the current one
 * (Same). */
typedef sb32 (*NDSMPLineSweep)(Vec3f *, Vec3f *, Vec3f *, s32 *, u32 *,
                               Vec3f *);

static sb32 __attribute__((noinline))
ndsMPSweepLine(NDSMPLineSweep sweep, f32 from_x, f32 from_y, f32 to_x,
               f32 to_y, s32 *line_id, u32 *flags)
{
    Vec3f from;
    Vec3f to;

    from.x = from_x;
    from.y = from_y;
    from.z = 0.0F;
    to.x = to_x;
    to.y = to_y;
    to.z = 0.0F;
    return sweep(&from, &to, NULL, line_id, flags, NULL);
}

/* mpprocess.c:1132 mpProcessCheckTestLWallCollisionAdjNew and :1502, its RWall
 * twin (the same function with the box's other side), less the sweeps nothing
 * is near enough to meet. */
sb32 ndsMPProcessCheckTestWallCollisionAdjNew(MPCollData *coll_data,
                                              u32 line_kind)
{
    const sb32 is_left = (line_kind == nMPLineKindLWall) ? TRUE : FALSE;
    const u32 flag = (is_left != FALSE) ? MAP_FLAG_LWALL : MAP_FLAG_RWALL;
    const u32 wall = (is_left != FALSE) ? NDS_MP_NEAR_LWALL :
                                          NDS_MP_NEAR_RWALL;
    const MPObjectColl *map_coll = &coll_data->map_coll;
    const MPObjectColl *p_map_coll = coll_data->p_map_coll;
    const Vec3f *translate = coll_data->p_translate;
    const Vec3f *pos_prev = &coll_data->pos_prev;
    const sb32 is_diff =
        (coll_data->update_tic != gMPCollisionUpdateTic) ? TRUE : FALSE;
    sb32 is_collide = FALSE;
    s32 test_line_id;
    s32 ud_line_id;
    s32 edge_line_id;
    u32 floor_flags;
    u32 near;
    f32 prev_x;
    f32 prev_y;
    f32 side_x;
    f32 side_y;

    coll_data->mask_unk &= ~flag;
    coll_data->mask_stat &= ~flag;
    mpProcessResetMultiWallCount();
    near = ndsMPNear(coll_data, NDS_MP_NEAR_WALLS | NDS_MP_NEAR_CEILS |
                                NDS_MP_NEAR_FLOORS);
    if ((near & (wall | NDS_MP_NEAR_SIDE_CEIL | NDS_MP_NEAR_SIDE_FLOOR)) == 0u)
    {
        return FALSE;
    }
    if (is_left != FALSE)
    {
        prev_x = pos_prev->x + p_map_coll->width;
        side_x = translate->x + map_coll->width;
    }
    else
    {
        prev_x = pos_prev->x - p_map_coll->width;
        side_x = translate->x - map_coll->width;
    }
    prev_y = pos_prev->y + p_map_coll->center;
    side_y = translate->y + map_coll->center;
    if ((near & wall) != 0u)
    {
        const NDSMPLineSweep same = (is_left != FALSE) ?
            mpCollisionCheckLWallLineCollisionSame :
            mpCollisionCheckRWallLineCollisionSame;
        const NDSMPLineSweep sweep = (is_diff == FALSE) ? same :
            ((is_left != FALSE) ? mpCollisionCheckLWallLineCollisionDiff :
                                  mpCollisionCheckRWallLineCollisionDiff);
        const f32 bottom_y = translate->y + map_coll->bottom;
        const f32 top_y = translate->y + map_coll->top;

        if (ndsMPSweepLine(sweep, prev_x, prev_y, side_x, side_y,
                           &test_line_id, NULL) != FALSE)
        {
            mpProcessSetMultiWallLineID(test_line_id);
            is_collide = TRUE;
        }
        if (ndsMPSweepLine(sweep, pos_prev->x,
                           pos_prev->y + p_map_coll->bottom, translate->x,
                           bottom_y, &test_line_id, NULL) != FALSE)
        {
            mpProcessSetMultiWallLineID(test_line_id);
            is_collide = TRUE;
        }
        if (ndsMPSweepLine(sweep, pos_prev->x, pos_prev->y + p_map_coll->top,
                           translate->x, top_y, &test_line_id, NULL) != FALSE)
        {
            mpProcessSetMultiWallLineID(test_line_id);
            is_collide = TRUE;
        }
        if (ndsMPSweepLine(same, translate->x, bottom_y, side_x, side_y,
                           &test_line_id, NULL) != FALSE)
        {
            mpProcessSetMultiWallLineID(test_line_id);
            is_collide = TRUE;
        }
        if (ndsMPSweepLine(same, translate->x, top_y, side_x, side_y,
                           &test_line_id, NULL) != FALSE)
        {
            mpProcessSetMultiWallLineID(test_line_id);
            is_collide = TRUE;
        }
    }
    /* A ceiling, then a floor, the side ran into whose end joins one of these
     * walls: the wall's, unless the top or the bottom met that same line. */
    if ((near & NDS_MP_NEAR_SIDE_CEIL) != 0u)
    {
        const NDSMPLineSweep sweep = (is_diff != FALSE) ?
            mpCollisionCheckCeilLineCollisionDiff :
            mpCollisionCheckCeilLineCollisionSame;
        const f32 top_y = translate->y + map_coll->top;

        if (ndsMPSweepLine(sweep, prev_x, prev_y, side_x, side_y,
                           &test_line_id, NULL) != FALSE)
        {
            edge_line_id = (is_left != FALSE) ?
                mpCollisionGetEdgeUpperLLineID(test_line_id) :
                mpCollisionGetEdgeUpperRLineID(test_line_id);
            if ((edge_line_id != -1) &&
                (mpCollisionGetLineTypeID(edge_line_id) == (s32)line_kind) &&
                ((ndsMPSweepLine(sweep, pos_prev->x,
                                 pos_prev->y + p_map_coll->top, translate->x,
                                 top_y, &ud_line_id, NULL) == FALSE) ||
                 (test_line_id != ud_line_id)) &&
                ((ndsMPSweepLine(mpCollisionCheckCeilLineCollisionSame,
                                 translate->x, top_y, side_x, side_y,
                                 &ud_line_id, NULL) == FALSE) ||
                 (test_line_id != ud_line_id)))
            {
                mpProcessSetMultiWallLineID(edge_line_id);
                is_collide = TRUE;
            }
        }
    }
    if ((near & NDS_MP_NEAR_SIDE_FLOOR) != 0u)
    {
        const NDSMPLineSweep sweep = (is_diff != FALSE) ?
            mpCollisionCheckFloorLineCollisionDiff :
            mpCollisionCheckFloorLineCollisionSame;
        const f32 bottom_y = translate->y + map_coll->bottom;

        if ((ndsMPSweepLine(sweep, prev_x, prev_y, side_x, side_y,
                            &test_line_id, &floor_flags) != FALSE) &&
            ((floor_flags & MAP_VERTEX_COLL_PASS) == 0u))
        {
            edge_line_id = (is_left != FALSE) ?
                mpCollisionGetEdgeUnderLLineID(test_line_id) :
                mpCollisionGetEdgeUnderRLineID(test_line_id);
            if ((edge_line_id != -1) &&
                (mpCollisionGetLineTypeID(edge_line_id) == (s32)line_kind) &&
                ((ndsMPSweepLine(sweep, pos_prev->x,
                                 pos_prev->y + p_map_coll->bottom,
                                 translate->x, bottom_y, &ud_line_id,
                                 NULL) == FALSE) ||
                 (test_line_id != ud_line_id)) &&
                ((ndsMPSweepLine(mpCollisionCheckFloorLineCollisionSame,
                                 translate->x, bottom_y, side_x, side_y,
                                 &ud_line_id, NULL) == FALSE) ||
                 (test_line_id != ud_line_id)))
            {
                mpProcessSetMultiWallLineID(edge_line_id);
                is_collide = TRUE;
            }
        }
    }
    if (is_collide != FALSE)
    {
        coll_data->mask_curr |= flag;
    }
    return is_collide;
}

/* func_ovl2_800F8FFC's question to one floor line (mpcollision.c:2606-2640). It lays
 * every segment of a line that has several off to the point's place, past the segment's
 * own ends too, and one that passes under the point there is a yes. So a point below a
 * sloped floor can count as over it: a CPU player who has dropped under the floor of
 * Planet Zebes or Congo Jungle finds that out only below the floor's lowest vertex.
 * Until 2026-12-25 only the segment over the point was asked. In Q12: which side of a
 * segment's line the point is on is the sign of a cross product. */
static sb32 __attribute__((noinline, optimize("Os"), target("arm")))
ndsMPLineUnder(s32 line_id, const Vec3f *position)
{
    const MPGeometryData *const geometry = gMPCollisionGeometry;
    const u32 first = NDS_MP_HALF(geometry->vertex_links, (u32)line_id * 2u);
    u32 count = NDS_MP_HALF(geometry->vertex_links, ((u32)line_id * 2u) + 1u) - 1u;
    const NDSMPHalf *id = (const NDSMPHalf *)geometry->vertex_id;
    const NDSMPHalf *const verts = (const NDSMPHalf *)geometry->vertex_data;
    Vec3f at;
    u32 vertex = first;
    s32 x;
    s32 y;
    s32 x1;
    s32 y1;
    s32 x2;

    if (ndsMPLinePositionWorldToLocal(line_id, position, &at) == FALSE)
    {
        return FALSE;
    }
    x = ndsCollisionF32ToFixed(at.x, 12u);
    y = ndsCollisionF32ToFixed(at.y, 12u);
    if ((x == NDS_COLLISION_F32_OVERFLOW) || (y == NDS_COLLISION_F32_OVERFLOW))
    {
        return FALSE;       /* a hundred times beyond any stage's bounds */
    }
    y += 4;                 /* the source's 0.001 */
    x1 = (s16)verts[(id[vertex ^ 1u] * 3u) ^ 1u] << 12;
    y1 = (s16)verts[((id[vertex ^ 1u] * 3u) + 1u) ^ 1u] << 12;
    x2 = (s16)verts[(id[(vertex + count) ^ 1u] * 3u) ^ 1u] << 12;
    if ((((s32)gMPCollisionVertexInfo->vertex_info[line_id].coll_pos_prev << 12) > y) ||
        (((x1 > x) || (x2 < x)) && ((x2 > x) || (x1 < x))))
    {
        return FALSE;
    }
    for (; count != 0u; count--)
    {
        const s32 x0 = x1;
        const s32 y0 = y1;
        s64 side;

        vertex++;
        x1 = (s16)verts[(id[vertex ^ 1u] * 3u) ^ 1u] << 12;
        y1 = (s16)verts[((id[vertex ^ 1u] * 3u) + 1u) ^ 1u] << 12;
        side = ((s64)(x - x0) * ((y1 - y0) >> 12)) - ((s64)(y - y0) * ((x1 - x0) >> 12));
        if ((x1 > x0) ? (side < 0) : (side > 0))
        {
            return TRUE;
        }
    }
    return FALSE;
}

/* The floor query of a stage without boxes, or past their range. */
static sb32 __attribute__((noinline)) ndsMPFloorUnderAll(Vec3f *position)
{
    const MPLineGroup *floors = &gMPCollisionLineGroups[nMPLineKindFloor];
    u32 i;

    if (gMPCollisionVertexInfo == NULL)
    {
        return FALSE;
    }
    for (i = 0u; i < floors->line_count; i++)
    {
        if (ndsMPLineUnder(floors->line_id[i], position) != FALSE)
        {
            return TRUE;
        }
    }
    return FALSE;
}

/* "Is there floor under this point, or within 0.001 above it?" -- the CPU
 * players ask it of every target they weigh and every place they might go
 * (ftcomputer.c), ~16 times a tick with four of them, and the source asks
 * each floor line in turn (ndsMPLineUnder). Any line's yes is the
 * answer. A line whose box lies beside the point or above it says no. One whose
 * ends lie well to either side of the point spans it -- a line's vertices are
 * joined, so one of its segments brackets any x between its ends -- and says
 * yes when it is wholly below; when it is flat, its height less the point's is
 * the query's own one subtraction. Only a slope the point is close to, or a
 * line near its end, is asked. */
static sb32 __attribute__((noinline, target("arm")))
ndsMPFloorUnder(Vec3f *position)
{
    const NDSMPKindGroup *g;
    const NDSMPKindGroup *end;
    const NDSMPLineBox *lines;
    const MPVertexInfo *infos;
    s32 asked[8];
    u32 asked_count = 0u;
    s32 at[2];
    u32 i;

    if (ndsF32Truncs(&position->x, at, 2u) == FALSE)
    {
        return ndsMPFloorUnderAll(position);
    }
    lines = sNdsMPLineBoxes;
    infos = gMPCollisionVertexInfo->vertex_info;
    g = sNdsMPKindGroups[nMPLineKindFloor];
    end = g + sNdsMPKindGroupCounts[nMPLineKindFloor];
    for (; g < end; g++)
    {
        s32 line_id = g->first;
        const s32 line_end = line_id + g->count;
        const s32 y = at[1] - g->edge[1];
        u32 q_lo = 0u;
        u32 q_hi = 0xffffffffu;

        /* No floor on a platform with no DObj, or one switched off. */
        if ((g->state & (NDS_MP_GROUP_NONE | NDS_MP_GROUP_OFF)) != 0u)
        {
            continue;
        }
        if ((g->state & NDS_MP_GROUP_FAR) == 0u)
        {
            const s32 x = at[0] - g->edge[0];

            q_lo = ndsMPBoxLo(x - NDS_MP_NEAR_SLACK);
            q_hi = ndsMPBoxHi(x + NDS_MP_NEAR_SLACK) |
                (ndsMPBoxHi(y + NDS_MP_NEAR_SLACK) << 16) |
                NDS_MP_LINE_BOX_GUARD;
        }
        for (; line_id < line_end; line_id++)
        {
            const NDSMPLineBox *line = &lines[line_id];

            if ((((q_hi - line->lo) & (line->hi - q_lo)) &
                 NDS_MP_LINE_BOX_GUARD) != NDS_MP_LINE_BOX_GUARD)
            {
                continue;
            }
            /* The query's ends are the slack to either side of the point:
             * inside the line's, the line spans it. */
            if (((line->lo & 0x7fffu) < q_lo) &&
                ((line->hi & 0x7fffu) > (q_hi & 0x7fffu)))
            {
                /* A floor line's least and greatest y. */
                const s32 low = infos[line_id].coll_pos_prev;
                const s32 high = infos[line_id].coll_pos_next;

                if (high < (y - NDS_MP_NEAR_SLACK))
                {
                    return TRUE;
                }
                if (low == high)
                {
                    f32 object_y = position->y;

                    if ((g->state & NDS_MP_GROUP_OWN) != 0u)
                    {
                        object_y -= gMPCollisionYakumonoDObjs->dobjs
                            [g->yakumono_id]->translate.vec.f.y;
                    }
                    if (NDS_FCMP_LT_C((f32)high - object_y, 0.001F))
                    {
                        return TRUE;
                    }
                    continue;
                }
            }
            if (asked_count < ARRAY_COUNT(asked))
            {
                asked[asked_count++] = line_id;
            }
            else if (ndsMPLineUnder(line_id, position) != FALSE)
            {
                return TRUE;
            }
        }
    }
    for (i = 0u; i < asked_count; i++)
    {
        if (ndsMPLineUnder(asked[i], position) != FALSE)
        {
            return TRUE;
        }
    }
    return FALSE;
}

/* The last answers by the point's bits, each for the platforms it was given
 * for (sNdsMPPlatformStamp, the answer below it): four CPUs weigh the same
 * four targets, most of them where they stood the tick before. */
typedef struct NDSMPFloorAsked
{
    u32 x;
    u32 y;
    u32 stamp;
} NDSMPFloorAsked;
static NDSMPFloorAsked sNdsMPFloorAsked[16];

sb32 __attribute__((target("arm"))) func_ovl2_800F8FFC(Vec3f *position)
{
    NDSMPFloorAsked *held;
    u32 x;
    u32 y;
    u32 stamp;

    if (position == NULL)
    {
        return FALSE;
    }
    /* Boxes ready for this geometry are line groups built for it. */
    if (ndsMPNearReady() == FALSE)
    {
        ndsMPCollisionEnsureLineGroups();
        if (ndsMPNearReady() == FALSE)
        {
            return ndsMPFloorUnderAll(position);
        }
    }
    x = ndsFcmpBits(position->x);
    y = ndsFcmpBits(position->y);
    stamp = sNdsMPPlatformStamp << 1;
    held = &sNdsMPFloorAsked[(x ^ (x >> 16) ^ y ^ (y >> 16)) &
                             (ARRAY_COUNT(sNdsMPFloorAsked) - 1u)];
    if ((held->x != x) || (held->y != y) || ((held->stamp ^ stamp) > 1u))
    {
        held->x = x;
        held->y = y;
        held->stamp = stamp | (u32)ndsMPFloorUnder(position);
    }
    return (sb32)(held->stamp & 1u);
}
