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
/* No floor of the game has more (Sector Z's ship has 15). */
#define NDS_SHADOW_CORNERS_MAX 16u
/* Pictures until a fighter with nothing below him is asked for a floor again. */
#define NDS_SHADOW_REST 3u

/* Players whose fighter was given one (a fighter who takes over from another keeps
 * his: sc1pgame.c's desc.is_skip_shadow_setup). */
static u32 sNdsShadowPlayers;

/* The floor line a player was over last, as his shadow needs it: its corners from left
 * to right, on their platform. Mostly he is over it still, and then nothing of the map
 * is read (it was, for each of them in each picture, until 2026-12-24: 1.4K ticks). */
typedef struct NDSShadowFloor
{
    const FTAttributes *attr;   /* his, NULL for no floor */
    const DObj *platform;
    s16 line_id;
    s16 size;                   /* his, in half units */
    u8 last;                    /* the last corner */
    u8 right;                   /* the one to the right of where his shadow began */
    u8 rest;
    struct
    {
        s16 x;
        s16 y;
    } at[NDS_SHADOW_CORNERS_MAX];
} NDSShadowFloor;
static NDSShadowFloor sNdsShadowFloors[GMCOMMON_PLAYERS_MAX] __attribute__((aligned(32)));

/* Where the platform has carried the line, in half units. */
static inline s32 ndsShadowFloorMoved(const NDSShadowFloor *floor, s32 *y)
{
    const DObj *const platform = floor->platform;

    if ((platform->anim_joint.event32 == NULL) &&
        (platform->user_data.s == nMPYakumonoStatusNone))
    {
        *y = 0;
        return 0;
    }
    *y = ndsF32ToFixed(platform->translate.vec.f.y, NDS_SHADOW_UNIT_BITS);
    return ndsF32ToFixed(platform->translate.vec.f.x, NDS_SHADOW_UNIT_BITS);
}

/* Is what stands at `center` over the line? */
static inline sb32 ndsShadowFloorIsBelow(const NDSShadowFloor *floor, s32 center)
{
    s32 y;

    center -= ndsShadowFloorMoved(floor, &y);
    return ((center >= (floor->at[0].x * (1 << NDS_SHADOW_UNIT_BITS))) &&
            (center <= (floor->at[floor->last].x * (1 << NDS_SHADOW_UNIT_BITS)))) ? TRUE : FALSE;
}

/* FALSE: there is no such line, and `floor` has the one it had. */
static sb32 ndsShadowFloorRead(NDSShadowFloor *floor, s32 line_id)
{
    MPGeometryData *const geometry = gMPCollisionGeometry;
    DObj *platform;
    s32 step = 1;
    u32 count;
    u32 corner;
    u32 i;

    if ((line_id < 0) || (ndsStageCollisionLoopGeometryReady() == FALSE) ||
        (ndsMPGetLineYakumonoDObj(line_id, &platform) == FALSE))
    {
        return FALSE;
    }
    count = ndsMPVertexLinkCount(geometry->vertex_links, (u32)line_id);
    if ((count < 2u) || (count > NDS_SHADOW_CORNERS_MAX))
    {
        return FALSE;
    }
    corner = ndsMPVertexLinkFirst(geometry->vertex_links, (u32)line_id);
    if (ndsMPVertexX(geometry->vertex_data, ndsMPVertexID(geometry->vertex_id, corner)) >
        ndsMPVertexX(geometry->vertex_data,
                     ndsMPVertexID(geometry->vertex_id, corner + count - 1u)))
    {
        corner += count - 1u;
        step = -1;
    }
    for (i = 0u; i < count; i++)
    {
        const u32 id = ndsMPVertexID(geometry->vertex_id, corner);

        floor->at[i].x = (s16)ndsMPVertexX(geometry->vertex_data, id);
        floor->at[i].y = (s16)ndsMPVertexY(geometry->vertex_data, id);
        corner += (u32)step;
    }
    floor->platform = platform;
    floor->line_id = (s16)line_id;
    floor->last = (u8)(count - 1u);
    floor->right = 1u;
    return TRUE;
}

/* The floor under a fighter who is not over the one he had: the line he stands on, or
 * what the map says is below him. FALSE: there is none. */
static __attribute__((noinline)) sb32
ndsShadowFloorFind(NDSShadowFloor *floor, FTStruct *fp, DObj *root, s32 center)
{
    s32 line_id = fp->coll_data.floor_line_id;

    if (ndsShadowFloorRead(floor, line_id) == FALSE)
    {
        if (fp->ga == nMPKineticsGround)
        {
            return FALSE;
        }
        if ((line_id == -1) && (floor->rest != 0u))
        {
            floor->rest--;
            return FALSE;
        }
        line_id = -1;
    }
    else if ((fp->ga != nMPKineticsGround) &&
             (ndsShadowFloorIsBelow(floor, center) == FALSE))
    {
        line_id = -1;
    }
    if (line_id == -1)
    {
        f32 distance;

        if ((mpCollisionCheckProjectFloor(&root->translate.vec.f, &line_id,
                                          &distance, NULL, NULL) == FALSE) ||
            (ndsShadowFloorRead(floor, line_id) == FALSE))
        {
            floor->rest = NDS_SHADOW_REST;
            return FALSE;
        }
    }
    floor->attr = fp->attr;
    floor->size = (s16)ndsF32ToFixed(fp->attr->shadow_size, NDS_SHADOW_UNIT_BITS);
    floor->rest = 0u;
    return TRUE;
}

/* ftshadow.c:81-379. FALSE: no shadow. */
static inline sb32 ndsFighterShadowStrip(FTStruct *fp, DObj *root, NDSRendererShadow *out)
{
    NDSShadowFloor *const floor = &sNdsShadowFloors[fp->player];
    const s32 line_id = fp->coll_data.floor_line_id;
    s32 move_x;
    s32 move_y;
    s32 center;
    s32 size;
    s32 left;
    s32 right;
    s32 x0;
    s32 y0;
    s32 x1;
    s32 y1;
    u32 i;
    u32 n;

    if ((fp->is_invisible != FALSE) || (fp->is_shadow_hide != FALSE) ||
        (line_id == -2))
    {
        return FALSE;
    }
    center = ndsF32ToFixed(root->translate.vec.f.x, NDS_SHADOW_UNIT_BITS);
    if (((floor->attr != fp->attr) || (floor->line_id != line_id) ||
         ((fp->ga != nMPKineticsGround) &&
          (ndsShadowFloorIsBelow(floor, center) == FALSE))) &&
        (ndsShadowFloorFind(floor, fp, root, center) == FALSE))
    {
        return FALSE;
    }
    move_x = ndsShadowFloorMoved(floor, &move_y);
#define NDS_SHADOW_X(i_) ((floor->at[i_].x * (1 << NDS_SHADOW_UNIT_BITS)) + move_x)
#define NDS_SHADOW_Y(i_) ((floor->at[i_].y * (1 << NDS_SHADOW_UNIT_BITS)) + move_y)
    size = floor->size;
    left = center - size;
    right = center + size;
    x1 = NDS_SHADOW_X(floor->last);
    right = (right > x1) ? x1 : right;
    x0 = NDS_SHADOW_X(0u);
    left = (left < x0) ? x0 : left;
    if ((left >= right) || (left < -NDS_SHADOW_REACH) || (right > NDS_SHADOW_REACH))
    {
        return FALSE;
    }
    i = floor->right;
    while ((i > 1u) && (NDS_SHADOW_X(i - 1u) > left))
    {
        i--;
    }
    while ((i < floor->last) && (NDS_SHADOW_X(i) <= left))
    {
        i++;
    }
    floor->right = (u8)i;
    x0 = NDS_SHADOW_X(i - 1u);
    y0 = NDS_SHADOW_Y(i - 1u);
    x1 = NDS_SHADOW_X(i);
    y1 = NDS_SHADOW_Y(i);
#define NDS_SHADOW_POINT(x_, y_) \
    (out->x[n] = (s16)(x_), out->y[n] = (s16)(y_), \
     out->t[n] = ((x_) == (center - size)) ? 0 : \
         ((x_) == (center + size)) ? NDS_SHADOW_TEXELS : \
         (s16)((((x_) - center + size) * NDS_SHADOW_TEXELS) / (2 * size)), n++)
#define NDS_SHADOW_HEIGHT(x_) \
    ((y1 == y0) ? y0 : (y0 + ((((x_) - x0) * (y1 - y0)) / (x1 - x0))))
    n = 0u;
    NDS_SHADOW_POINT(left, NDS_SHADOW_HEIGHT(left));
    /* The source goes around two corners at most. */
    while ((x1 < right) && (i < floor->last) && (n < (NDS_RENDERER_SHADOW_POINTS - 1u)))
    {
        NDS_SHADOW_POINT(x1, y1);
        x0 = x1;
        y0 = y1;
        i++;
        x1 = NDS_SHADOW_X(i);
        y1 = NDS_SHADOW_Y(i);
    }
    right = (right > x1) ? x1 : right;
    NDS_SHADOW_POINT(right, NDS_SHADOW_HEIGHT(right));
#undef NDS_SHADOW_HEIGHT
#undef NDS_SHADOW_POINT
#undef NDS_SHADOW_Y
#undef NDS_SHADOW_X
    out->points = (u8)n;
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
/* ARM: Thumb's few registers made it half as long again. */
static __attribute__((noinline, target("arm"), optimize("Os"))) void
ndsFighterShadowProcDisplay(GObj *shadow_gobj)
{
    NDSRendererShadow shadows[NDS_RENDERER_SHADOWS_MAX];
    u32 count = 0u;
    s32 player;

    (void)shadow_gobj;
    for (player = 0; player < GMCOMMON_PLAYERS_MAX; player++)
    {
        GObj *fighter_gobj;

        if ((((sNdsShadowPlayers >> player) & 1u) != 0u) &&
            ((fighter_gobj = gSCManagerBattleState->players[player].fighter_gobj) != NULL) &&
            (DObjGetStruct(fighter_gobj) != NULL) &&
            (ndsFighterShadowStrip((FTStruct *)fighter_gobj->user_data.p,
                                   DObjGetStruct(fighter_gobj), &shadows[count]) != FALSE))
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
    sNdsShadowFloors[ftGetStruct(fighter_gobj)->player].attr = NULL;
    return shadow_gobj;
}
