/* The fighters' shadows on the floor (decomp ft/ftshadow.c). A slice of
 * reloc_backend.c, after the map lines it reads.
 *
 * Until 2026-12-23 ftShadowMakeShadow was empty and nobody had one. The source
 * gives every fighter an object whose display lays a round 16x16 image, mirrored
 * both ways, on the floor under him: as wide as his attributes say, 400 units deep,
 * bent with the floor's corners and cut off at its ends. Here one object draws them
 * all, under one matrix, and the floor is read in whole numbers.
 *
 * Two things the source asks each time are not asked:
 * - The floor under a fighter in the air. Every tick's map test leaves it in his
 *   collision data (mpProcessSetCollProjectFloorID). Only when he is no longer over
 *   that floor -- held, thrown, carried by something that has no map test -- is it
 *   looked for.
 * - Whether a wall stands between him and the floor. The source draws its shadows over
 *   everything, whatever is nearer; the DS compares depths, and the wall hides it. */
#include <nds/nds_fixed_convert.h>

/* sys/objdef.h:27, :97. */
#ifndef nGCCommonLinkIDShadow
#define nGCCommonKindShadow 1020
#define nGCCommonLinkIDShadow 13
#endif

/* Half units: the vertices reach 16,383 units to every side. */
#define NDS_SHADOW_UNIT_BITS 1u
#define NDS_SHADOW_REACH 32000
/* The image's 31 texels from edge to edge (its 32nd is the seam), in sixteenths. */
#define NDS_SHADOW_TEXELS 496

/* Players whose fighter was given one (a fighter who takes over from another keeps
 * his: sc1pgame.c's desc.is_skip_shadow_setup). */
static u32 sNdsShadowPlayers;

typedef struct NDSShadowFloor
{
    const DObj *platform;
    MPVertexArray *ids;
    MPVertexPosContainer *verts;
    s32 first;          /* the leftmost corner's place in ids */
    s32 step;           /* to the next one to its right */
    s32 last;           /* how many follow it */
    s32 at_x;           /* where the platform has carried it, half units */
    s32 at_y;
} NDSShadowFloor;

/* The stretch of floor, from one corner to the next, that a player's shadow began on the
 * last time it was looked for. Mostly all of it lies there still, and then nothing of the
 * map is read. */
typedef struct NDSShadowKept
{
    const FTAttributes *attr;   /* his, NULL for none */
    const DObj *platform;
    s32 line_id;
    s32 size;                   /* in half units, as what follows */
    s32 x0;
    s32 y0;
    s32 x1;
    s32 y1;
} NDSShadowKept;
static NDSShadowKept sNdsShadowKept[GMCOMMON_PLAYERS_MAX] __attribute__((aligned(32)));

static inline sb32 ndsShadowPlatformRests(const DObj *platform)
{
    return ((platform->anim_joint.event32 == NULL) &&
            (platform->user_data.s == nMPYakumonoStatusNone)) ? TRUE : FALSE;
}

static sb32 ndsShadowFloorOf(s32 line_id, NDSShadowFloor *floor)
{
    MPGeometryData *const geometry = gMPCollisionGeometry;
    DObj *platform;
    u32 count;

    if ((line_id < 0) || (ndsStageCollisionLoopGeometryReady() == FALSE) ||
        (ndsMPGetLineYakumonoDObj(line_id, &platform) == FALSE))
    {
        return FALSE;
    }
    count = ndsMPVertexLinkCount(geometry->vertex_links, (u32)line_id);
    if ((count < 2u) || (count > 128u))
    {
        return FALSE;
    }
    floor->platform = platform;
    floor->ids = geometry->vertex_id;
    floor->verts = geometry->vertex_data;
    floor->first = (s32)ndsMPVertexLinkFirst(geometry->vertex_links, (u32)line_id);
    floor->last = (s32)count - 1;
    floor->step = 1;
    if (ndsMPVertexX(floor->verts, ndsMPVertexID(floor->ids, (u32)floor->first)) >
        ndsMPVertexX(floor->verts, ndsMPVertexID(floor->ids, (u32)(floor->first + floor->last))))
    {
        floor->first += floor->last;
        floor->step = -1;
    }
    floor->at_x = 0;
    floor->at_y = 0;
    if (ndsShadowPlatformRests(platform) == FALSE)
    {
        floor->at_x = ndsF32ToFixed(platform->translate.vec.f.x, NDS_SHADOW_UNIT_BITS);
        floor->at_y = ndsF32ToFixed(platform->translate.vec.f.y, NDS_SHADOW_UNIT_BITS);
    }
    return TRUE;
}

static void ndsShadowFloorCorner(const NDSShadowFloor *floor, s32 i, s32 *x, s32 *y)
{
    const u32 id = ndsMPVertexID(floor->ids, (u32)(floor->first + (i * floor->step)));

    *x = (ndsMPVertexX(floor->verts, id) * (1 << NDS_SHADOW_UNIT_BITS)) + floor->at_x;
    *y = (ndsMPVertexY(floor->verts, id) * (1 << NDS_SHADOW_UNIT_BITS)) + floor->at_y;
}

/* ftshadow.c:81-379, by the map. FALSE: no shadow. */
static __attribute__((noinline)) sb32
ndsFighterShadowStripFind(FTStruct *fp, DObj *root, s32 center, NDSRendererShadow *out)
{
    NDSShadowKept *const kept = &sNdsShadowKept[fp->player];
    NDSShadowFloor floor;
    s32 line_id = fp->coll_data.floor_line_id;
    s32 size;
    s32 left;
    s32 right;
    s32 x0;
    s32 y0;
    s32 x1;
    s32 y1;
    s32 i;
    u32 n;

    kept->attr = NULL;
    if (ndsShadowFloorOf(line_id, &floor) == FALSE)
    {
        line_id = -1;
    }
    else if (fp->ga != nMPKineticsGround)
    {
        ndsShadowFloorCorner(&floor, 0, &x0, &y0);
        ndsShadowFloorCorner(&floor, floor.last, &x1, &y1);
        if ((center < x0) || (center > x1))
        {
            line_id = -1;
        }
    }
    if (line_id == -1)
    {
        f32 distance;

        if ((fp->ga == nMPKineticsGround) ||
            (mpCollisionCheckProjectFloor(&root->translate.vec.f, &line_id,
                                          &distance, NULL, NULL) == FALSE) ||
            (ndsShadowFloorOf(line_id, &floor) == FALSE))
        {
            return FALSE;
        }
    }
    size = ndsF32ToFixed(fp->attr->shadow_size, NDS_SHADOW_UNIT_BITS);
    if (size <= 0)
    {
        return FALSE;
    }
    left = center - size;
    right = center + size;
    ndsShadowFloorCorner(&floor, floor.last, &x1, &y1);
    if (right > x1)
    {
        right = x1;
    }
    ndsShadowFloorCorner(&floor, 0, &x0, &y0);
    if (left < x0)
    {
        left = x0;
    }
    if ((left >= right) || (left < -NDS_SHADOW_REACH) || (right > NDS_SHADOW_REACH))
    {
        return FALSE;
    }
    for (i = 1;; i++)
    {
        ndsShadowFloorCorner(&floor, i, &x1, &y1);
        if ((x1 > left) || (i == floor.last))
        {
            break;
        }
        x0 = x1;
        y0 = y1;
    }
    if ((x0 >= -NDS_SHADOW_REACH) && (x1 <= NDS_SHADOW_REACH) &&
        (ndsShadowPlatformRests(floor.platform) != FALSE))
    {
        kept->attr = fp->attr;
        kept->platform = floor.platform;
        kept->line_id = line_id;
        kept->size = size;
        kept->x0 = x0;
        kept->y0 = y0;
        kept->x1 = x1;
        kept->y1 = y1;
    }
#define NDS_SHADOW_POINT(x_, y_) \
    (out->x[n] = (s16)(x_), out->y[n] = (s16)(y_), \
     out->t[n] = (s16)((((x_) - center + size) * NDS_SHADOW_TEXELS) / (2 * size)), n++)
#define NDS_SHADOW_HEIGHT(x_) \
    ((y1 == y0) ? y0 : (y0 + ((((x_) - x0) * (y1 - y0)) / (x1 - x0))))
    n = 0u;
    NDS_SHADOW_POINT(left, NDS_SHADOW_HEIGHT(left));
    /* The source goes around two corners at most. */
    while ((x1 < right) && (i < floor.last) && (n < (NDS_RENDERER_SHADOW_POINTS - 1u)))
    {
        NDS_SHADOW_POINT(x1, y1);
        x0 = x1;
        y0 = y1;
        ndsShadowFloorCorner(&floor, ++i, &x1, &y1);
    }
    if (right > x1)
    {
        right = x1;
    }
    NDS_SHADOW_POINT(right, NDS_SHADOW_HEIGHT(right));
#undef NDS_SHADOW_HEIGHT
#undef NDS_SHADOW_POINT
    out->points = (u8)n;
    return TRUE;
}

/* FALSE: no shadow. */
static sb32 ndsFighterShadowStrip(FTStruct *fp, DObj *root, NDSRendererShadow *out)
{
    const NDSShadowKept *const kept = &sNdsShadowKept[fp->player];
    const s32 line_id = fp->coll_data.floor_line_id;
    s32 center;
    s32 left;
    s32 right;

    if ((fp->is_invisible != FALSE) || (fp->is_shadow_hide != FALSE) ||
        (line_id == -2))
    {
        return FALSE;
    }
    center = ndsF32ToFixed(root->translate.vec.f.x, NDS_SHADOW_UNIT_BITS);
    left = center - kept->size;
    right = center + kept->size;
    if ((kept->attr == fp->attr) && (kept->line_id == line_id) &&
        (left >= kept->x0) && (right <= kept->x1) &&
        (ndsShadowPlatformRests(kept->platform) != FALSE))
    {
        s32 y0 = kept->y0;
        s32 y1 = y0;

        if (kept->y1 != y0)
        {
            const s32 rise = kept->y1 - y0;
            const s32 run = kept->x1 - kept->x0;

            y1 = y0 + (((right - kept->x0) * rise) / run);
            y0 += ((left - kept->x0) * rise) / run;
        }
        out->x[0] = (s16)left;
        out->y[0] = (s16)y0;
        out->t[0] = 0;
        out->x[1] = (s16)right;
        out->y[1] = (s16)y1;
        out->t[1] = NDS_SHADOW_TEXELS;
        out->points = 2u;
    }
    else if (ndsFighterShadowStripFind(fp, root, center, out) == FALSE)
    {
        return FALSE;
    }
    /* ftcommondata.c:350-358. */
    out->color = 0u;
    out->is_team = FALSE;
    if ((gSCManagerBattleState->is_team_battle == TRUE) &&
        (gSCManagerBattleState->is_not_teamshadows == FALSE) && ((u32)fp->team < 3u))
    {
        static const u16 kTeam[3] = { 0x0010u, 0x4000u, 0x0200u };  /* 0x80 of red, blue, green */

        out->color = kTeam[fp->team];
        out->is_team = TRUE;
    }
    return TRUE;
}

_Static_assert(GMCOMMON_PLAYERS_MAX <= NDS_RENDERER_SHADOWS_MAX, "a shadow a player");
static void ndsFighterShadowProcDisplay(GObj *shadow_gobj)
{
    NDSRendererShadow shadows[NDS_RENDERER_SHADOWS_MAX];
    u32 count = 0u;
    s32 player;

    (void)shadow_gobj;
    for (player = 0; player < GMCOMMON_PLAYERS_MAX; player++)
    {
        GObj *const fighter_gobj = gSCManagerBattleState->players[player].fighter_gobj;

        if ((((sNdsShadowPlayers >> player) & 1u) != 0u) && (fighter_gobj != NULL) &&
            (DObjGetStruct(fighter_gobj) != NULL) &&
            (ndsFighterShadowStrip(ftGetStruct(fighter_gobj), DObjGetStruct(fighter_gobj),
                                   &shadows[count]) != FALSE))
        {
            count++;
        }
    }
    if (count != 0u)
    {
        ndsRendererAdapterDrawShadows(shadows, count);
    }
}

NDS_COLD GObj *ftShadowMakeShadow(GObj *fighter_gobj)
{
    GObj *shadow_gobj = gGCCommonLinks[nGCCommonLinkIDShadow];

    /* The list has other things too. */
    while ((shadow_gobj != NULL) &&
           (shadow_gobj->proc_display != ndsFighterShadowProcDisplay))
    {
        shadow_gobj = shadow_gobj->link_next;
    }
    if (shadow_gobj == NULL)
    {
        shadow_gobj = gcMakeGObjSPAfter(nGCCommonKindShadow, NULL,
                                        nGCCommonLinkIDShadow, GOBJ_PRIORITY_DEFAULT);
        if (shadow_gobj == NULL)
        {
            return NULL;
        }
        sNdsShadowPlayers = 0u;
        gcAddGObjDisplay(shadow_gobj, ndsFighterShadowProcDisplay, 7,
                         GOBJ_PRIORITY_DEFAULT, ~0);
    }
    sNdsShadowPlayers |= 1u << (u32)ftGetStruct(fighter_gobj)->player;
    sNdsShadowKept[ftGetStruct(fighter_gobj)->player].attr = NULL;
    return shadow_gobj;
}
