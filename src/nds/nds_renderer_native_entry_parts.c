/* Native renderer, entry effects: the short way of a known root. A slice of
 * nds_renderer.c.
 *
 * ndsRendererSubmitNativeEntryEffect proves and resolves a root from its
 * tables on every draw. What a match draws with it are mostly parts of one or
 * two triangles, whose 15 KB of code came out of main RAM each time, ~10K
 * ticks a part and as much again in the adapter in front of it. A PART is a
 * root as this battle draws it: what its groups' state comes to is worked out
 * once, by the same helpers, and what a draw changes -- the MObj's colours,
 * alpha and image, the light -- goes in by rule.
 *
 * Only groups the engine draws by itself have the short way: under the depth
 * buffer, every corner under the root's own matrix or the one's before it,
 * shaded by the engine's light, a ramp palette or one colour, or with the
 * corners' own colours. A root with any other group stays with the executor.
 * The GX words are the executor's (nds_renderer_native_entry.c), but for the
 * light's direction, normalised in integers, a joint's matrices, which wait on
 * the engine's stack instead of being loaded for each corner, and a colour
 * times the light, which the CPU made there and the engine makes here. */

#define NDS_ENTRY_PART_WAYS 128u        /* display lists asked for, a power of 2 */
/* (Falco, Ganondorf, Wolf and Bowser come in with 43 beside Sector Z's Arwing;
 * Fox, Captain Falcon, Falco and Wolf with 86 groups.) */
#define NDS_ENTRY_PART_COUNT 56u
#define NDS_ENTRY_PART_GROUPS 112u
#define NDS_ENTRY_PART_NONE 0xffu       /* a list with no short way */

/* The stack level a part of a joint keeps its matrix at. The two a joint has are
 * neighbours in the packet; a still tree (below) has all of its eight there at
 * once. The fighters' levels end up here as well, but each of them stores what it
 * restores. */
#define NDS_ENTRY_PART_JOINT_LEVEL(root_index) (23u + ((root_index) & 7u))

/* Where a group's live words come from. */
#define NDS_PART_PRIM_OWN 0x0001u       /* the list sets the colour itself */
#define NDS_PART_ENV_OWN 0x0002u
#define NDS_PART_ALPHA_PRIM 0x0004u     /* POLYGON_ATTR's alpha */
#define NDS_PART_ALPHA_ENV 0x0008u
#define NDS_PART_COLOR_PRIM 0x0010u     /* the material colour */
#define NDS_PART_COLOR_ENV 0x0020u
#define NDS_PART_TEXTURED 0x0040u
#define NDS_PART_RAMP 0x0080u           /* ndsRendererEntryRampPalette */
#define NDS_PART_KO 0x0100u             /* ndsRendererEntryKoPalette */
#define NDS_PART_LIT 0x0200u
#define NDS_PART_LIGHT_LIVE 0x0400u     /* the MObj's light colours */
#define NDS_PART_VCOLOR 0x0800u         /* the corners' own, several, colours ... */
#define NDS_PART_MCOLOR 0x1000u         /* ... times the material's */
#define NDS_PART_VARIANTS 0x2000u       /* the image is the MObj's TEXID */
#define NDS_PART_CLEAR 0x4000u          /* alpha 0 for good: draws nothing */
#define NDS_PART_PAINTER 0x8000u        /* no Z: flat, at the painter's next depth */

typedef struct NDSEntryPartGroup
{
    u32 poly_fmt;               /* alpha 0 where it is live */
    u32 prim_color, env_color;  /* the list's own */
    u32 color;                  /* COLOR, or DIF_AMB when lit */
    u32 params;                 /* TEXIMAGE_PARAM's wrap and flip */
    u16 first_vertex;
    u16 flags;                  /* NDS_PART_* */
    u8 corner_count;
    u8 texture_slot;
    u8 material_slot;
    u8 halved : 1;              /* a part's groups all: ndsRendererEntryPartHalves */
    u8 flashes : 1;             /* its combiner mixes an item's flash in */
} NDSEntryPartGroup;

/* nds_native_item_wave1_emit.exec.inc */
static s32 ndsNativeFlashCombine(u32 w0, u32 w1);
static u32 ndsNativeFlashAlpha(u32 env_color);

#include <nds/generated/nds_native_damage_fly_mdust.generated.h>
#include <nds/generated/nds_native_damage_slash.generated.h>

/* nds_native_damage_fly_mdust.exec.inc, nds_native_damage_slash.exec.inc */
static s32 ndsRendererDamageFlyMDustReady(u32 frame);
static void ndsRendererDamageFlyMDustDraw(u32 frame);
static s32 ndsRendererDamageSlashReady(u32 arc, u32 frame);
static void ndsRendererDamageSlashDraw(u32 arc, u32 frame);

/* The lists with tables of their own, by NDS_ENTRY_PART_FIXED_* - 1. Nothing
 * else can draw them, so each has a part of its own beside the table's. */
static const struct
{
    u16 owner_asset_id;
    u16 root_offset;
    u8 triangle_count;          /* the most it draws */
    u8 variants;
    u8 flags;
} sNdsEntryPartFixedLists[NDS_ENTRY_PART_FIXED_COUNT] = {
    /* Of the halo's lists only the platform's body has lit groups. */
    { 85u, 0x2378u, 33u, 0u, NDS_ENTRY_PART_LIT },
    { 85u, 0x2a88u, 12u, 0u, 0u },
    { 85u, 0x27e8u, 8u, 0u, 0u },
    { NDS_NATIVE_DAMAGE_FLY_MDUST_ASSET, NDS_NATIVE_DAMAGE_FLY_MDUST_ROOT, 8u,
      NDS_NATIVE_DAMAGE_FLY_MDUST_FRAME_COUNT, NDS_ENTRY_PART_TILE },
    { NDS_NATIVE_DAMAGE_SLASH_ASSET, NDS_NATIVE_DAMAGE_SLASH_ROOT0, 2u,
      NDS_NATIVE_DAMAGE_SLASH_CHILD0_TEXTURE_COUNT, 0u },
    { NDS_NATIVE_DAMAGE_SLASH_ASSET, NDS_NATIVE_DAMAGE_SLASH_ROOT1, 2u,
      NDS_NATIVE_DAMAGE_SLASH_CHILD1_TEXTURE_COUNT, 0u },
    { 83u, 0x7c28u, NDS_IMPACT_WAVE_TRIANGLES, 0u, NDS_ENTRY_PART_TILE },
};

static const void *sNdsEntryPartDl[NDS_ENTRY_PART_WAYS];
static u8 sNdsEntryPartOf[NDS_ENTRY_PART_WAYS];
static NDSEntryPart sNdsEntryParts[NDS_ENTRY_PART_COUNT + NDS_ENTRY_PART_FIXED_COUNT];
static NDSEntryPartGroup sNdsEntryPartGroups[NDS_ENTRY_PART_GROUPS];
static u32 sNdsEntryPartWaysUsed, sNdsEntryPartsUsed, sNdsEntryPartGroupsUsed;
/* The battle the parts are of: its heap, and the entries retired since. */
static u32 sNdsEntryPartsHeap, sNdsEntryPartsRetires;
/* The frame of the last flush: a room too small for one frame's effects is
 * not emptied for each of them. */
#define NDS_ENTRY_PARTS_FLUSH_FRAMES 120u
static u32 sNdsEntryPartsFlushSerial;
#if NDS_TICK_HUD
volatile u32 gNdsEntryPartDraws;
volatile u32 gNdsEntryPartMakes;
volatile u32 gNdsEntryPartFlushes;
#endif

NDS_RENDERER_COLD static void ndsRendererEntryPartsFlush(void)
{
    memset(sNdsEntryPartDl, 0, sizeof(sNdsEntryPartDl));
    sNdsEntryPartWaysUsed = 0u;
    sNdsEntryPartsUsed = 0u;
    sNdsEntryPartGroupsUsed = 0u;
    sNdsEntryPartsHeap = gNdsTaskmanHeapGeneration + 1u;
    sNdsEntryPartsFlushSerial = sNdsRendererHardwareFrameSerial;
    sNdsEntryStillsMoved++;
#if NDS_ENTRY_P4_RETIRE
    sNdsEntryPartsRetires = sNdsEntryP4RetireCount;
#endif
#if NDS_TICK_HUD
    gNdsEntryPartFlushes++;
#endif
}

/* The list's way in the table, or the empty one where it would go. */
static inline u32 ndsRendererEntryPartWay(const void *dl)
{
    u32 way = ((u32)(uintptr_t)dl * 2654435761u) >> 25;

    while ((sNdsEntryPartDl[way] != dl) && (sNdsEntryPartDl[way] != NULL))
    {
        way = (way + 1u) & (NDS_ENTRY_PART_WAYS - 1u);
    }
    return way;
}

/* The part a display list is: NULL with *known FALSE for one never asked for
 * (ndsRendererEntryPartMake is next), *known TRUE for one with no short way. */
const NDSEntryPart *ndsRendererEntryPartFind(const void *dl, u32 *known)
{
    u32 way;

    *known = FALSE;
    if ((sNdsEntryPartsHeap != gNdsTaskmanHeapGeneration + 1u)
#if NDS_ENTRY_P4_RETIRE
        || (sNdsEntryPartsRetires != sNdsEntryP4RetireCount)
#endif
        )
    {
        return NULL;
    }
    way = ndsRendererEntryPartWay(dl);
    if (sNdsEntryPartDl[way] == NULL)
    {
        return NULL;
    }
    *known = TRUE;
    return (sNdsEntryPartOf[way] == NDS_ENTRY_PART_NONE) ? NULL :
        &sNdsEntryParts[sNdsEntryPartOf[way]];
}

s32 ndsRendererEntryPartsRoom(void)
{
    return ((sNdsEntryPartsHeap != gNdsTaskmanHeapGeneration + 1u) ||
            ((sNdsEntryPartsUsed + 6u <= NDS_ENTRY_PART_COUNT) &&
             (sNdsEntryPartGroupsUsed + 24u <= NDS_ENTRY_PART_GROUPS) &&
             (sNdsEntryPartWaysUsed < NDS_ENTRY_PART_WAYS / 2u))) ? TRUE : FALSE;
}

u32 ndsRendererEntryPartsState(void)
{
    return gNdsTaskmanHeapGeneration + sNdsEntryStillsMoved
#if NDS_ENTRY_P4_RETIRE
        + sNdsEntryP4RetireCount
#endif
        ;
}

/* The words a group resolves to for these colours, through the executor's own
 * helpers. */
typedef struct NDSEntryPartProbe
{
    u32 alpha;
    u32 color;
} NDSEntryPartProbe;

NDS_RENDERER_COLD static NDSEntryPartProbe ndsRendererEntryPartProbe(
    NDSRendererStats *stats, u32 prim_color, u32 env_color)
{
    NDSEntryPartProbe out;

    stats->prim_color = prim_color;
    stats->env_color = env_color;
    out.alpha = ndsRendererHardwareAlpha(stats, NULL);
    out.color = ndsRendererHardwareColorSource(stats);
    return out;
}

/* A group with corners of a list before it: FALSE when that is not the root
 * just before, the one whose matrix is still on the stack. */
NDS_RENDERER_COLD static s32 ndsRendererEntryPartTakes(
    NDSEntryPart *part, const NDSEntryEffectGroup *group)
{
    u32 i;

    for (i = 0u; i < (u32)group->matrix_override_count; i++)
    {
        if ((u32)sNdsEntryEffectMatrixOverrideRoot[
                (u32)group->matrix_override_first + i] + 1u != part->root_index)
        {
            return FALSE;
        }
        part->joint |= NDS_ENTRY_PART_JOINT_TAKES;
    }
    return TRUE;
}

/* The colour every corner of a group has, as most of them have: it goes in
 * front of the corners then, not with each. FALSE: they have several. */
NDS_RENDERER_COLD static s32 ndsRendererEntryPartOneColor(
    const NDSEntryEffectGroup *group, u32 *color)
{
    const u16 *const index = &sNdsEntryCornerColor[group->first_vertex];
    const NDSEntryEffectColor *const one = &sNdsEntryEffectColors[index[0]];
    u32 i;

    for (i = (u32)group->triangle_count * 3u; i-- != 0u; )
    {
        if (index[i] != index[0])
        {
            return FALSE;
        }
    }
    *color = ((u32)one->r << 24) | ((u32)one->g << 16) | ((u32)one->b << 8) | one->a;
    return TRUE;
}

/* PRIM x SHADE on the engine: the light brings the colour along. That is the
 * same only where each of the colour's channels is full or empty, as in the
 * Blue Falcon's blue: light past full is cut off before the product there, and
 * behind it here. */
static inline s32 ndsRendererEntryPartPureColor(u32 color)
{
    const u32 rgb = color >> 8;

    return (((rgb & 0x010101u) * 0xffu) == rgb) ? TRUE : FALSE;
}

/* Under a light whose ambient is full wherever the colour is, no corner is darker than
 * the colour itself: a plain one, as the CPU gave it. The engine makes 30 of 31 times
 * 31, and the white on Wolf's blaster lost a step where it turned from the light. */
static inline s32 ndsRendererEntryPartUnshaded(u32 color, u32 ambient)
{
    return (((color & ~ambient) >> 8) == 0u) ? TRUE : FALSE;
}

/* A root past the engine's 16 bits, as Link's beam with its 3,300 units, goes
 * out half as large under a matrix twice as large: TRUE where its corners fit
 * that way. (The executor cuts such corners off at 2,047 units.) */
NDS_RENDERER_COLD static s32 ndsRendererEntryPartHalves(const NDSEntryEffectRoot *root)
{
    const s32 limit = 65535 >> (12u - NDS_RENDERER_HW_WORLD_UNIT_SHIFT);
    u32 g;
    u32 i;

    for (g = 0u; g < (u32)root->group_count; g++)
    {
        const NDSEntryEffectGroup *const group =
            &sNdsEntryEffectGroups[(u32)root->first_group + g];

        for (i = 0u; i < (u32)group->triangle_count * 3u; i++)
        {
            const NDSEntryEffectPosition *const p = &sNdsEntryEffectPositions[
                sNdsEntryCornerPosition[(u32)group->first_vertex + i]];

            if ((abs(p->x) > limit) || (abs(p->y) > limit) || (abs(p->z) > limit))
            {
                return FALSE;
            }
        }
    }
    return TRUE;
}

/* One group's rules: FALSE for one the short way does not draw. */
NDS_RENDERER_COLD static s32 ndsRendererEntryPartGroup(
    NDSEntryPart *part, u32 index, const NDSEntryPartSource *source, u32 halved,
    NDSRendererStats *stats, NDSEntryPartGroup *out)
{
    /* Two colours with nothing in common, to see which one comes through. */
    const u32 prim = 0x2a4c86ffu;
    const u32 env = 0xd3b579ffu;
    const NDSEntryEffectGroup *group = &sNdsEntryEffectGroups[index];
    const NDSEntryEffectPairState *geometry =
        &sNdsEntryEffectGeometryStates[group->geometry_state];
    const NDSEntryEffectPairState *combine =
        &sNdsEntryEffectCombineStates[group->combine_state];
    const NDSEntryEffectPairState *othermode =
        &sNdsEntryEffectOthermodeStates[group->othermode_state];
    const NDSEntryEffectPairState *writes =
        &sNdsEntryEffectOtherModeWriteMasks[index];
    const u32 color_writes = sNdsEntryEffectColorWriteMasks[index];
    const u32 material = (group->material_slot != 0xffu) ?
        source->material_effects : 0u;
    u32 light_mask = sNdsEntryEffectLightMasks[group->light_state];
    NDSEntryPartProbe probe;
    u32 flags = 0u;
    s32 lit;

    if ((ndsRendererEntryPartTakes(part, group) == FALSE) ||
        ((group->material_slot != 0xffu) &&
         ((u32)group->material_slot >= part->material_count)))
    {
        return FALSE;
    }
    stats->geometry_mode = (source->geometry_mode & ~geometry->b) | geometry->a;
    if ((stats->geometry_mode & NDS_RENDERER_GEOM_ZBUFFER) == 0u)
    {
        flags |= NDS_PART_PAINTER;
    }
    stats->othermode_h = (source->othermode_h & ~writes->a) |
                         (othermode->a & writes->a);
    stats->othermode_l = (source->othermode_l & ~writes->b) |
                         (othermode->b & writes->b);
    part->othermode_in |= ~writes->b;
    ndsRendererRecordSetCombine(stats, combine->a, combine->b);
    memset(out, 0, sizeof(*out));

    probe = ndsRendererEntryPartProbe(stats, prim, env);
    if (ndsRendererEntryPartProbe(stats, prim & ~0xffu, env).alpha != probe.alpha)
    {
        flags |= NDS_PART_ALPHA_PRIM;
    }
    else if (ndsRendererEntryPartProbe(stats, prim, env & ~0xffu).alpha != probe.alpha)
    {
        flags |= NDS_PART_ALPHA_ENV;
    }
    (void)ndsRendererEntryPartProbe(stats, prim, env);
    lit = ndsRendererHardwareLitShadeCombine(stats);

    out->material_slot = group->material_slot;
    out->first_vertex = group->first_vertex;
    out->corner_count = (u8)((u32)group->triangle_count * 3u);
    out->texture_slot = group->texture_slot;
    if (((color_writes & 1u) != 0u) &&
        ((material & NDS_RENDERER_NATIVE_MATERIAL_PRIM) == 0u))
    {
        flags |= NDS_PART_PRIM_OWN;
        out->prim_color = sNdsEntryEffectPrimColors[group->prim_color_index];
    }
    if (((color_writes & 2u) != 0u) &&
        ((material & NDS_RENDERER_NATIVE_MATERIAL_ENV) == 0u))
    {
        flags |= NDS_PART_ENV_OWN;
        out->env_color = sNdsEntryEffectEnvColors[group->env_color_index];
    }
    if (((flags & (NDS_PART_ALPHA_PRIM | NDS_PART_ALPHA_ENV)) == 0u) &&
        (probe.alpha == 0u))
    {
        out->flags = (u16)(NDS_PART_CLEAR | flags);
        return TRUE;
    }
    out->poly_fmt = ndsRendererHardwarePolyFmt(
        stats, ((flags & (NDS_PART_ALPHA_PRIM | NDS_PART_ALPHA_ENV)) != 0u) ?
            0u : probe.alpha) &
        ~((u32)POLY_FORMAT_LIGHT0 | POLY_ID(NDS_RENDERER_POLY_ID_MASK));

    if (group->texture_slot != NDS_ENTRY_EFFECT_TEXTURE_NONE)
    {
        const NDSEntryEffectTexture *texture =
            &sNdsEntryEffectTextures[group->texture_slot];
        NDSRendererTileState tile = {0};

        flags |= NDS_PART_TEXTURED;
        tile.set_seen = TRUE;
        tile.width = texture->width;
        tile.height = texture->height;
        tile.cms = group->cms;
        tile.cmt = group->cmt;
        tile.masks = group->masks;
        tile.maskt = group->maskt;
        out->params = ndsRendererHardwareTextureParams(
            stats, &tile, texture->width, texture->height) &
            NDS_RENDERER_TEXTURE_PARAM_MUTABLE_MASK;
        if (part->variants != 0u)
        {
            flags |= NDS_PART_VARIANTS;
        }
        if (part->ko_part < 3u)
        {
            flags |= NDS_PART_KO;
        }
        else if ((ndsRendererEntryRampCombine(combine) != FALSE) &&
                 (ndsRendererEntryRampSlotEligible(group->texture_slot) != FALSE))
        {
            flags |= NDS_PART_RAMP;
        }
        if (sNdsEntryEffectTextureStartupOnly[group->texture_slot] != 0u)
        {
            part->flags |= NDS_ENTRY_PART_STARTUP;
        }
    }

    if ((flags & NDS_PART_RAMP) != 0u)
    {
        /* The palette holds the whole colour combiner. */
        out->color = 0x7fffu;
    }
    else if (lit != FALSE)
    {
        u32 light_1 = sNdsEntryEffectLightColors[group->light_state].a;
        u32 light_2 = sNdsEntryEffectLightColors[group->light_state].b;
        const s32 tinted = ndsRendererHardwareUseMaterialColor(stats);

        if ((material & NDS_RENDERER_NATIVE_MATERIAL_LIGHT1) != 0u)
        {
            light_mask |= 1u;
            flags |= NDS_PART_LIGHT_LIVE;
        }
        if ((material & NDS_RENDERER_NATIVE_MATERIAL_LIGHT2) != 0u)
        {
            light_mask |= 2u;
            flags |= NDS_PART_LIGHT_LIVE;
        }
        /* PRIM x SHADE of another colour than its own pure one, a light the
         * root leaves to what drew before it, no light at all, a lit list
         * without Z: the executor's, on the CPU. */
        if (((flags & NDS_PART_PAINTER) != 0u) ||
            ((tinted != FALSE) &&
             ((probe.color != prim) || ((flags & NDS_PART_PRIM_OWN) == 0u) ||
              ((flags & NDS_PART_LIGHT_LIVE) != 0u) ||
              (ndsRendererEntryPartPureColor(out->prim_color) == FALSE))) ||
            ((light_mask & 3u) != 3u) || (source->light_dir_valid == 0u) ||
            (((flags & NDS_PART_LIGHT_LIVE) != 0u) &&
             ((material & (NDS_RENDERER_NATIVE_MATERIAL_LIGHT1 |
                           NDS_RENDERER_NATIVE_MATERIAL_LIGHT2)) !=
              (NDS_RENDERER_NATIVE_MATERIAL_LIGHT1 |
               NDS_RENDERER_NATIVE_MATERIAL_LIGHT2))) ||
            (ndsRendererEntryEffectFastCornersReady() == 0u))
        {
            return FALSE;
        }
        if (tinted != FALSE)
        {
            light_1 &= out->prim_color;
            light_2 &= out->prim_color;
        }
        if ((tinted != FALSE) && (halved == 0u) &&
            (ndsRendererEntryPartUnshaded(out->prim_color, light_2) != FALSE))
        {
            out->color = RGB15((out->prim_color >> 27) & 0x1fu,
                               (out->prim_color >> 19) & 0x1fu,
                               (out->prim_color >> 11) & 0x1fu);
        }
        else
        {
            flags |= NDS_PART_LIT;
            part->flags |= NDS_ENTRY_PART_LIT;
            out->poly_fmt |= (u32)POLY_FORMAT_LIGHT0;
            out->color = ndsRendererEntryEffectDiffuseAmbient(light_1, light_2);
        }
    }
    else
    {
        const s32 use_material = ndsRendererHardwareUseMaterialColor(stats);
        u32 one_color;

        if (use_material != FALSE)
        {
            flags |= (probe.color == prim) ? NDS_PART_COLOR_PRIM :
                     (probe.color == env) ? NDS_PART_COLOR_ENV : 0u;
        }
        if (ndsRendererHardwareUseVertexColor(stats) == FALSE)
        {
            out->color = ndsRendererHardwarePackedValidVertexColor(
                probe.color, use_material, FALSE, 0u, 0u);
        }
        else if ((use_material == FALSE) &&
                 (ndsRendererEntryPartOneColor(group, &one_color) != FALSE))
        {
            out->color = ndsRendererHardwarePackedResolvedColor(
                one_color, probe.color, FALSE, 0u);
        }
        else
        {
            flags |= NDS_PART_VCOLOR |
                     ((use_material != FALSE) ? NDS_PART_MCOLOR : 0u);
            out->color = probe.color;
        }
    }
    out->flags = (u16)flags;
    /* (The painter's groups leave no depth to find again.) */
    out->flashes = (((flags & NDS_PART_PAINTER) == 0u) &&
                    (ndsNativeFlashCombine(combine->a, combine->b) != FALSE)) ? 1u : 0u;
    return TRUE;
}

/* A list with tables of its own (NDS_ENTRY_PART_FIXED_*), or 0. The smoke's
 * list leaves culling as it finds it, and its words cull backs, as the mode
 * every effect starts from does. */
NDS_RENDERER_COLD u32 ndsRendererEntryPartFixed(u32 owner_asset_id, u32 root_offset,
                                                u32 geometry_mode)
{
    u32 fixed;

    for (fixed = 1u; fixed <= NDS_ENTRY_PART_FIXED_COUNT; fixed++)
    {
        if ((sNdsEntryPartFixedLists[fixed - 1u].owner_asset_id == owner_asset_id) &&
            (sNdsEntryPartFixedLists[fixed - 1u].root_offset == root_offset))
        {
            return ((fixed == NDS_ENTRY_PART_FIXED_DUST) &&
                    ((geometry_mode & (NDS_RENDERER_GEOM_CULL_FRONT |
                                       NDS_RENDERER_GEOM_CULL_BACK)) !=
                     NDS_RENDERER_GEOM_CULL_BACK)) ? 0u : fixed;
        }
    }
    return 0u;
}

/* The part `dl` is, a root of the entry packet drawn from `source`'s state,
 * for every later draw of it. NULL: it has none, which is kept as well. */
NDS_RENDERER_COLD const NDSEntryPart *ndsRendererEntryPartMake(
    const void *dl, u32 owner_asset_id, u32 root_offset,
    const NDSEntryPartSource *source)
{
    const NDSEntryEffectRoot *root = (source != NULL) ?
        ndsRendererEntryEffectRoot(owner_asset_id, root_offset) : NULL;
    const u32 fixed = (source != NULL) ?
        ndsRendererEntryPartFixed(owner_asset_id, root_offset,
                                  source->geometry_mode) : 0u;
    NDSEntryPartSource from;
    NDSRendererStats stats;
    NDSEntryPart *part = NULL;
    u32 changes = 0u;
    u32 halved;
    u32 full;
    u32 way;
    u32 g;

    full = ((fixed == 0u) &&
            ((sNdsEntryPartWaysUsed >= NDS_ENTRY_PART_WAYS * 3u / 4u) ||
             ((root != NULL) &&
              ((sNdsEntryPartsUsed >= NDS_ENTRY_PART_COUNT) ||
               (sNdsEntryPartGroupsUsed + (u32)root->group_count >
                NDS_ENTRY_PART_GROUPS))))) ? TRUE : FALSE;
    if ((sNdsEntryPartsHeap != gNdsTaskmanHeapGeneration + 1u) ||
#if NDS_ENTRY_P4_RETIRE
        (sNdsEntryPartsRetires != sNdsEntryP4RetireCount) ||
#endif
        ((fixed != 0u) && (sNdsEntryPartWaysUsed >= NDS_ENTRY_PART_WAYS - 1u)) ||
        ((full != FALSE) &&
         (sNdsRendererHardwareFrameSerial - sNdsEntryPartsFlushSerial >=
          NDS_ENTRY_PARTS_FLUSH_FRAMES)))
    {
        /* The lists in use come back, those of the entries do not. */
        ndsRendererEntryPartsFlush();
        full = FALSE;
    }
    if (sNdsEntryPartWaysUsed >= NDS_ENTRY_PART_WAYS - 1u)
    {
        return NULL;            /* one way stays empty for the search to end */
    }
    way = ndsRendererEntryPartWay(dl);
    if (sNdsEntryPartDl[way] == NULL)
    {
        sNdsEntryPartDl[way] = dl;
        sNdsEntryPartWaysUsed++;
    }
    else if (sNdsEntryPartOf[way] != NDS_ENTRY_PART_NONE)
    {
        /* The list came back under another blend mode or from another kind of
         * GObj: once more or twice, not every time. */
        changes = (u32)sNdsEntryParts[sNdsEntryPartOf[way]].changes + 1u;
    }
    sNdsEntryPartOf[way] = NDS_ENTRY_PART_NONE;
    if (fixed != 0u)
    {
        part = &sNdsEntryParts[NDS_ENTRY_PART_COUNT + fixed - 1u];
        memset(part, 0, sizeof(*part));
        part->fixed = (u8)fixed;
        part->othermode_l = source->othermode_l;
        part->geometry_mode = source->geometry_mode;
        part->mobj_flags = source->mobj_flags;
        part->owner_kind = source->owner_kind;
        part->material_count = source->material_count;
        part->triangle_count = sNdsEntryPartFixedLists[fixed - 1u].triangle_count;
        part->variants = sNdsEntryPartFixedLists[fixed - 1u].variants;
        part->flags = sNdsEntryPartFixedLists[fixed - 1u].flags;
        part->group_count = 1u;         /* it draws */
        sNdsEntryPartOf[way] = (u8)(NDS_ENTRY_PART_COUNT + fixed - 1u);
#if NDS_TICK_HUD
        gNdsEntryPartMakes++;
#endif
        return part;
    }
    /* The shield keeps palettes of its own (sNdsEntryShieldTextureName). */
    if ((root == NULL) || (full != FALSE) || (owner_asset_id == 163u) ||
        (changes > 4u))
    {
        return NULL;
    }
    part = &sNdsEntryParts[sNdsEntryPartsUsed];
    memset(part, 0, sizeof(*part));
    part->changes = (u8)changes;
    part->othermode_l = source->othermode_l;
    part->geometry_mode = source->geometry_mode;
    part->root_index = (u8)(root - &sNdsEntryEffectRoots[0]);
    part->first_group = (u8)sNdsEntryPartGroupsUsed;
    part->group_count = root->group_count;
    part->mobj_flags = source->mobj_flags;
    part->owner_kind = source->owner_kind;
    part->material_count = source->material_count;
    part->variants = source->variants;
    part->flags = (u8)(source->flags |
        (((source->material_effects & NDS_RENDERER_NATIVE_MATERIAL_PRIM) != 0u) ?
             NDS_ENTRY_PART_PRIM : 0u) |
        (((source->material_effects & NDS_RENDERER_NATIVE_MATERIAL_ENV) != 0u) ?
             NDS_ENTRY_PART_ENV : 0u));
#if NDS_ENTRY_P4_RETIRE
    if ((part->root_index >= NDS_ENTRY_EFFECT_P4_ROOT_FIRST) &&
        (ndsRendererEntryP4IsEntry(
             part->root_index - NDS_ENTRY_EFFECT_P4_ROOT_FIRST) != FALSE))
    {
        part->flags |= NDS_ENTRY_PART_P4_ENTRY;
    }
#endif
    part->ko_part = 3u;
    if (owner_asset_id == 84u)
    {
        for (g = 0u; g < 3u; g++)
        {
            if (root_offset == sNdsEntryKoRootOffsets[g])
            {
                part->ko_part = (u8)g;
            }
        }
    }
    if ((root->group_count != 0u) &&
        ((ndsRendererEntryEffectCornersSelect(part->root_index) == FALSE) ||
         (ndsRendererEntryEffectProve(root, part->root_index) == FALSE)))
    {
        return NULL;
    }
    halved = ((sNdsEntryEffectRootCoordsFit[part->root_index >> 5] &
               (1u << (part->root_index & 31u))) == 0u) ? 1u : 0u;
    if ((root->group_count != 0u) && (halved != 0u) &&
        (ndsRendererEntryPartHalves(root) == FALSE))
    {
        return NULL;
    }
    if (ndsRendererEntryEffectIsOverrideSource(part->root_index) != 0u)
    {
        part->joint = NDS_ENTRY_PART_JOINT_GIVES;
    }
    ndsRendererInitStats(&stats);
    from = *source;
    from.othermode_h = stats.othermode_h;
    for (g = 0u; g < (u32)root->group_count; g++)
    {
        if (ndsRendererEntryPartGroup(
                part, (u32)root->first_group + g, &from, halved, &stats,
                &sNdsEntryPartGroups[sNdsEntryPartGroupsUsed + g]) == FALSE)
        {
            return NULL;
        }
        if (((sNdsEntryPartGroups[sNdsEntryPartGroupsUsed + g].flags ^
              sNdsEntryPartGroups[sNdsEntryPartGroupsUsed].flags) &
             NDS_PART_PAINTER) != 0u)
        {
            return NULL;        /* its matrices are loaded once, for the part */
        }
        if (((part->joint | halved) != 0u) &&
            ((sNdsEntryPartGroups[sNdsEntryPartGroupsUsed + g].flags &
              NDS_PART_PAINTER) != 0u))
        {
            return NULL;        /* the painter's matrix is not the root's */
        }
        if ((halved != 0u) &&
            ((part->joint != 0u) ||
             ((sNdsEntryPartGroups[sNdsEntryPartGroupsUsed + g].flags &
               (NDS_PART_LIT | NDS_PART_TEXTURED)) !=
              (NDS_PART_LIT | NDS_PART_TEXTURED))))
        {
            return NULL;        /* the only corners made half as large */
        }
        sNdsEntryPartGroups[sNdsEntryPartGroupsUsed + g].halved = (u8)halved;
        part->triangle_count = (u16)(part->triangle_count +
            sNdsEntryEffectGroups[(u32)root->first_group + g].triangle_count);
    }
    sNdsEntryPartGroupsUsed += (u32)root->group_count;
    sNdsEntryPartOf[way] = (u8)sNdsEntryPartsUsed++;
#if NDS_TICK_HUD
    gNdsEntryPartMakes++;
#endif
    return part;
}

/* What the first sight of any root would pay in the middle of a fight, at the
 * battle's load instead: the corners' normals, the proof of every root whose
 * corners are here, which images take a ramp palette. */
NDS_RENDERER_COLD static void ndsRendererEntryEffectPrepareFirstSights(void)
{
    u32 i;

    (void)ndsRendererEntryEffectFastCornersReady();
    for (i = 0u; i < NDS_ENTRY_EFFECT_ROOT_COUNT; i++)
    {
#ifdef NDS_ENTRY_EFFECT_P4_CORNER_BLOCKS
        if (i >= NDS_ENTRY_EFFECT_P4_ROOT_FIRST)
        {
            const u32 content =
                sNdsEntryEffectP4Roots[i - NDS_ENTRY_EFFECT_P4_ROOT_FIRST].content;

            if ((content >= NDS_ENTRY_EFFECT_P4_CONTENT_SLOTS) ||
                ((sNdsEntryEffectP4CornerBlocks[content].count != 0u) &&
                 (sNdsEntryP4CornerData[content] == NULL)))
            {
                continue;       /* a content that is not in this match */
            }
        }
#endif
        if (ndsRendererEntryEffectCornersSelect(i) != FALSE)
        {
            (void)ndsRendererEntryEffectProve(&sNdsEntryEffectRoots[i], i);
        }
    }
    for (i = 0u; i < NDS_ENTRY_EFFECT_TEXTURE_COUNT; i++)
    {
        (void)ndsRendererEntryRampSlotEligible(i);
    }
}

/* The image a TEXID root shows. */
static u32 ndsRendererEntryPartVariantSlot(u32 root_index, u32 variant)
{
#ifdef NDS_ENTRY_EFFECT_P4_ROOT_COUNT
    if (root_index >= NDS_ENTRY_EFFECT_P4_ROOT_FIRST)
    {
        return sNdsEntryEffectP4Roots[
            root_index - NDS_ENTRY_EFFECT_P4_ROOT_FIRST].variant_slots[variant];
    }
#endif
    if (root_index == NDS_ENTRY_EFFECT_SAMUS_GRAPPLE_ROOT_FIRST)
    {
        return (variant == 0u) ? NDS_ENTRY_EFFECT_SAMUS_GRAPPLE_TEXTURE0_SLOT :
            NDS_ENTRY_EFFECT_SAMUS_GRAPPLE_TEXTURE1_SLOT;
    }
    if (root_index == NDS_ENTRY_EFFECT_FALCON_KICK_ROOT_FIRST)
    {
        return (variant == 0u) ? NDS_ENTRY_EFFECT_FALCON_KICK_TEXTURE0_SLOT :
            NDS_ENTRY_EFFECT_FALCON_KICK_TEXTURE1_SLOT;
    }
    return (variant == 0u) ? NDS_ENTRY_EFFECT_FALCON_PUNCH_TEXTURE0_SLOT :
        (variant == 1u) ? NDS_ENTRY_EFFECT_FALCON_PUNCH_TEXTURE1_SLOT :
        NDS_ENTRY_EFFECT_FALCON_PUNCH_TEXTURE2_SLOT;
}

/* How many images a root's TEXID chooses from, 0 for a root with one. */
NDS_RENDERER_COLD u32 ndsRendererEntryPartVariants(u32 owner_asset_id,
                                                   u32 root_offset)
{
    const NDSEntryEffectRoot *root =
        ndsRendererEntryEffectRoot(owner_asset_id, root_offset);
    const u32 index = (root != NULL) ? (u32)(root - &sNdsEntryEffectRoots[0]) : 0u;

#ifdef NDS_ENTRY_EFFECT_P4_ROOT_COUNT
    if (index >= NDS_ENTRY_EFFECT_P4_ROOT_FIRST)
    {
        return sNdsEntryEffectP4Roots[
            index - NDS_ENTRY_EFFECT_P4_ROOT_FIRST].variant_count;
    }
#endif
    return (index == NDS_ENTRY_EFFECT_SAMUS_GRAPPLE_ROOT_FIRST) ? 2u :
        (index == NDS_ENTRY_EFFECT_FALCON_KICK_ROOT_FIRST) ? 2u :
        (index == NDS_ENTRY_EFFECT_FALCON_PUNCH_ROOT_FIRST) ? 3u : 0u;
}

static inline const NDSEntryPartGroup *ndsRendererEntryPartGroups(
    const NDSEntryPart *part)
{
    return &sNdsEntryPartGroups[part->first_group];
}

static s32 ndsRendererEntryPartFixedReady(u32 fixed, u32 variant)
{
    switch (fixed)
    {
    case NDS_ENTRY_PART_FIXED_DUST:
        return ndsRendererDamageFlyMDustReady(variant);
    case NDS_ENTRY_PART_FIXED_SLASH:
    case NDS_ENTRY_PART_FIXED_SLASH + 1u:
        return ndsRendererDamageSlashReady(fixed - NDS_ENTRY_PART_FIXED_SLASH, variant);
    case NDS_ENTRY_PART_FIXED_WAVE:
        return ndsRendererImpactWaveReady(variant);
    default:
        return ndsRendererRebirthHaloReady(fixed);
    }
}

static s32 ndsRendererEntryStillStands(u32 root_index);

/* Everything the draw needs stands: the images, a KO star's palette. Nothing
 * is written before every part of an effect has answered. */
s32 ndsRendererEntryPartReady(const NDSEntryPart *part,
                              const NDSEntryPartDraw *draw)
{
    const NDSEntryPartGroup *group = ndsRendererEntryPartGroups(part);
    const NDSEntryPartGroup *const end = group + part->group_count;

    if (part->fixed != 0u)
    {
        return ndsRendererEntryPartFixedReady(part->fixed, draw->variant);
    }
    if (ndsRendererEntryStillStands(part->root_index) != FALSE)
    {
        return TRUE;
    }
    for (; group != end; group++)
    {
        const u32 flags = group->flags;

        if ((flags & NDS_PART_TEXTURED) == 0u)
        {
            continue;           /* a clear group as well */
        }
        if (sNdsRendererEntryEffectTextureName[
                ((flags & NDS_PART_VARIANTS) != 0u) ?
                    ndsRendererEntryPartVariantSlot(part->root_index, draw->variant) :
                    group->texture_slot] == 0u)
        {
            return FALSE;
        }
        if (((flags & NDS_PART_KO) != 0u) &&
            (ndsRendererEntryKoPalette(
                 part->ko_part, draw->materials[0].prim_color,
                 ((part->flags & NDS_ENTRY_PART_ENV) != 0u) ?
                     draw->materials[0].env_color :
                 ((flags & NDS_PART_ENV_OWN) != 0u) ? group->env_color :
                     draw->env_color) == 0u))
        {
            return FALSE;
        }
    }
    return TRUE;
}

static inline const gl_texture_data *ndsRendererEntryPartImage(u32 name)
{
    return (const gl_texture_data *)glGlobalData.texturePtrs.data[name];
}

static inline u32 ndsRendererEntryPartPalette(const gl_texture_data *image)
{
    return (image->palIndex == 0) ? 0u :
        ((const gl_palette_data *)glGlobalData.palettePtrs.data[image->palIndex])->addr;
}

/* The battle light in the part's own space at length 127, as
 * ndsRendererHardwarePrepareLitDirection has it. Parts that are only set off from
 * each other (the Arwing's hull and cockpit) have one between them. */
static u32 __attribute__((noinline, target("arm")))
ndsRendererEntryPartLight(const s8 *light, const NDSRendererMatrix20p12 *modelview,
                          NDSRendererHardwareLightDirection *out)
{
    static struct
    {
        s32 rows[3][3];
        s8 light[4];
        NDSRendererHardwareLightDirection direction;
    } last;
    NDSRendererHardwareLightDirection direction = {
        light[0], light[1], light[2]
    };
    s64 cell[3];
    u64 square = 0u;
    s64 length;
    u32 other = 0u;
    u32 row;

    for (row = 0u; row < 3u; row++)
    {
        other |= (u32)(last.rows[row][0] ^ modelview->m[row][0]) |
            (u32)(last.rows[row][1] ^ modelview->m[row][1]) |
            (u32)(last.rows[row][2] ^ modelview->m[row][2]) |
            (u32)(last.light[row] ^ light[row]);
    }
    if (other == 0u)
    {
        *out = last.direction;
        return ndsRendererEntryEffectLightWord(out);
    }
    for (row = 0u; row < 3u; row++)
    {
        last.rows[row][0] = modelview->m[row][0];
        last.rows[row][1] = modelview->m[row][1];
        last.rows[row][2] = modelview->m[row][2];
        last.light[row] = light[row];
    }
    for (row = 0u; row < 3u; row++)
    {
        s64 v = ((s64)light[0] * modelview->m[row][0]) +
                ((s64)light[1] * modelview->m[row][1]) +
                ((s64)light[2] * modelview->m[row][2]);

        /* A scale past any effect's would leave the square's range. */
        v = (v > 0x3fffffff) ? 0x3fffffff : (v < -0x3fffffff) ? -0x3fffffff : v;
        cell[row] = v;
        square += (u64)(v * v);
    }
    length = (s64)ndsHwMathSqrt64Fast(square);
    if (length > 0)
    {
        direction.x = (s32)ndsHwMathDivideFast(cell[0] * 127, length);
        direction.y = (s32)ndsHwMathDivideFast(cell[1] * 127, length);
        direction.z = (s32)ndsHwMathDivideFast(cell[2] * 127, length);
    }
    last.direction = direction;
    *out = direction;
    return ndsRendererEntryEffectLightWord(&direction);
}

static const NDSRendererMatrix20p12 *sNdsEntryPartProjection;
/* The alpha test the last recorded list went out with (nds_list_record.h). */
#define NDS_ENTRY_PARTS_NO_ALPHA_TEST 0xffu
static u32 sNdsEntryPartsAlphaTest;

/* The parts of one effect or item go out between these two. */
void ndsRendererEntryPartsBegin(void)
{
    NDS_FIGHTER_PACKET_DMA_WAIT();
    ndsRendererHardwareEndBatch();
    sNdsEntryPartProjection = NULL;
    sNdsEntryPartsAlphaTest = NDS_ENTRY_PARTS_NO_ALPHA_TEST;
}

/* nds_renderer_native_fighter_packet.c */
static void ndsRendererForgetLibndsTexture(void);
static void ndsRendererEntryStillTreeEnd(void);

void ndsRendererEntryPartsEnd(void)
{
    ndsRendererEntryStillTreeEnd();
    /* What the executor's batches leave outside the FIFO, and every tracker
     * the words went past. */
    glEnable(GL_TEXTURE_2D);
    glDisable(GL_FOG | GL_ALPHA_TEST);
    if (sNdsEntryPartsAlphaTest != NDS_ENTRY_PARTS_NO_ALPHA_TEST)
    {
        glEnable(GL_ALPHA_TEST);
        glAlphaFunc((int)sNdsEntryPartsAlphaTest);
    }
    ndsRendererHardwareInvalidateGXState(NDS_RENDERER_GX_STATE_ALL);
    sNdsRendererHardwareBoundTextureName = 0u;
    ndsRendererForgetLibndsTexture();
    sNdsRendererHardwareActiveTextureEntry = NULL;
    sNdsGxLastProjection = NULL;
    sNdsRendererHardwareMatrixLoaded = FALSE;
    sNdsRendererHardwareSubmitted = TRUE;
}

/* A group's corners: a lit one brings its normal, a textured one its texture
 * coordinate. (`lit`, `textured` and `halved` are constants at each call.) */
static inline __attribute__((always_inline)) void
ndsRendererEntryPartCorners(const NDSEntryPartGroup *group, u32 lit, u32 textured,
                            u32 halved)
{
    const u32 shift = 12u - NDS_RENDERER_HW_WORLD_UNIT_SHIFT - halved;
    const u16 *position = &sNdsEntryCornerPosition[group->first_vertex];
    const u16 *normal = &sNdsEntryCornerColor[group->first_vertex];
    const NDS_ENTRY_EFFECT_UV_INDEX_T *s = &sNdsEntryCornerS[group->first_vertex];
    const NDS_ENTRY_EFFECT_UV_INDEX_T *t = &sNdsEntryCornerT[group->first_vertex];
    u32 left = group->corner_count;

    do
    {
        const NDSEntryEffectPosition *const p = &sNdsEntryEffectPositions[*position++];
        const u32 xy = ((u32)p->y << (16u + shift)) | (((u32)p->x << shift) & 0xffffu);
        const u32 z = ((u32)p->z << shift) & 0xffffu;
        u32 texcoord = 0u;

        if (textured != 0u)
        {
            texcoord = TEXTURE_PACK(sNdsEntryEffectS[*s], sNdsEntryEffectT[*t]);
            s++;
            t++;
        }
        if ((lit & textured) != 0u)
        {
            ndsGxsCornerTwo(NDS_GX_CMD_NORMAL, sNdsEntryEffectNormalWords[*normal++],
                            texcoord, xy, z);
        }
        else if (lit != 0u)
        {
            ndsGxsCornerOne(NDS_GX_CMD_NORMAL, sNdsEntryEffectNormalWords[*normal++],
                            xy, z);
        }
        else if (textured != 0u)
        {
            ndsGxsCornerOne(NDS_GX_CMD_TEXCOORD, texcoord, xy, z);
        }
        else
        {
            NDS_GX_VERTEX16(xy, z);
        }
    } while (--left != 0u);
}

/* A group's corners by its kind; one colour for all of them is set before. */
static void __attribute__((noinline, target("arm")))
ndsRendererEntryPartGroupCorners(const NDSEntryPartGroup *group, u32 color)
{
    const u32 flags = group->flags;

    if ((flags & NDS_PART_VCOLOR) != 0u)
    {
        ndsRendererEntryEffectEmitShadedCorners(
            group->first_vertex, group->corner_count, color,
            ((flags & NDS_PART_MCOLOR) != 0u) ? TRUE : FALSE,
            ((flags & NDS_PART_TEXTURED) != 0u) ? 1u : 0u);
    }
    else if ((flags & NDS_PART_LIT) != 0u)
    {
        if (group->halved != 0u)
        {
            ndsRendererEntryPartCorners(group, 1u, 1u, 1u);
        }
        else if ((flags & NDS_PART_TEXTURED) != 0u)
        {
            ndsRendererEntryPartCorners(group, 1u, 1u, 0u);
        }
        else
        {
            ndsRendererEntryPartCorners(group, 1u, 0u, 0u);
        }
    }
    else if ((flags & NDS_PART_TEXTURED) != 0u)
    {
        ndsRendererEntryPartCorners(group, 0u, 1u, 0u);
    }
    else
    {
        ndsRendererEntryPartCorners(group, 0u, 0u, 0u);
    }
}

/* The flash of an item, such as Dedede's Waddle Doo before its beam: the
 * group's corners once more, plain, in its colour
 * (nds_native_item_wave1_emit.exec.inc). */
static void __attribute__((noinline))
ndsRendererEntryPartFlash(const NDSEntryPartGroup *group, u32 poly, u32 env)
{
    const u32 alpha = ndsNativeFlashAlpha(env);
    NDSEntryPartGroup plain;

    if (alpha == 0u)
    {
        return;
    }
    GFX_TEX_FORMAT = 0u;
    GFX_PAL_FORMAT = 0u;
    GFX_POLY_FORMAT = (poly & POLY_CULL_NONE) | POLY_ALPHA(alpha) |
        NDS_POLY_DEPTH_EQUAL | POLY_ID(ndsRendererNextPolyId());
    GFX_BEGIN = GL_TRIANGLES;
    GFX_COLOR = RGB15((env >> 27) & 0x1fu, (env >> 19) & 0x1fu, (env >> 11) & 0x1fu);
    plain = *group;
    plain.flags = 0u;
    ndsRendererEntryPartGroupCorners(&plain, 0u);
}

/* The light in the space of a joint's two parts, by their level. */
static u32 sNdsEntryPartJointLight[2];

/* The same where some are the part's before (Mario's pipe: its body begins at
 * the rim's corners): a run of corners at a time, each under its own of the
 * two matrices, and lit in that one's space. */
static void __attribute__((noinline))
ndsRendererEntryPartJointCorners(const NDSEntryPart *part,
                                 const NDSEntryPartGroup *group, u32 color)
{
    const NDSEntryEffectGroup *const source = &sNdsEntryEffectGroups[
        (u32)sNdsEntryEffectRoots[part->root_index].first_group +
        (u32)(group - ndsRendererEntryPartGroups(part))];
    const u16 *joint =
        &sNdsEntryEffectMatrixOverrideCorner[source->matrix_override_first];
    const u16 *const end = joint + source->matrix_override_count;
    NDSEntryPartGroup run = *group;
    u32 corner = 0u;

    do
    {
        const u32 before = ((joint != end) && (*joint == corner)) ? 1u : 0u;
        u32 next = corner;

        if (before != 0u)
        {
            do
            {
                next++;
                joint++;
            } while ((joint != end) && (*joint == next));
        }
        else
        {
            next = (joint != end) ? *joint : group->corner_count;
        }
        MATRIX_RESTORE = NDS_ENTRY_PART_JOINT_LEVEL(part->root_index - before);
        if ((group->flags & NDS_PART_LIT) != 0u)
        {
            GFX_LIGHT_VECTOR = sNdsEntryPartJointLight[(part->root_index - before) & 1u];
        }
        run.first_vertex = (u16)(group->first_vertex + corner);
        run.corner_count = (u8)(next - corner);
        ndsRendererEntryPartGroupCorners(&run, color);
        corner = next;
    } while (corner != group->corner_count);
    MATRIX_RESTORE = NDS_ENTRY_PART_JOINT_LEVEL(part->root_index);
    if ((group->flags & NDS_PART_LIT) != 0u)
    {
        GFX_LIGHT_VECTOR = sNdsEntryPartJointLight[part->root_index & 1u];
    }
    ndsRendererHardwareEnterProjectedForeground();
}

/* `draw->projection` NULL: the modelview holds it all. */
static inline __attribute__((always_inline)) void
ndsRendererEntryPartLoadProjection(const NDSEntryPartDraw *draw)
{
    const NDSRendererMatrix20p12 *const projection =
        (draw->projection != NULL) ? draw->projection : &sNdsGxIdentity20p12;

    if (projection != sNdsEntryPartProjection)
    {
        sNdsEntryPartProjection = projection;
        ndsRendererHardwareFighterSetMatrixMode(GL_PROJECTION);
        ndsRendererHardwareFighterLoadMatrix4x4(projection);
    }
}

/* A part without Z: its place on the screen, and one depth for every group
 * (ndsRendererEntryEffectLoadPainter). */
static void __attribute__((noinline, target("arm")))
ndsRendererEntryPartPainter(const NDSEntryPartDraw *draw,
                            NDSRendererMatrix20p12 *painter)
{
    NDSRendererMatrix20p12 composed;
    const NDSRendererMatrix20p12 *whole = draw->modelview;
    u32 row;

    if (draw->projection != NULL)
    {
        ndsRendererMtxMul20p12(draw->modelview, draw->projection, &composed);
        whole = &composed;
    }
    ndsRendererBuildRawHardwareMatrix(whole, painter);
    for (row = 0u; row < 3u; row++)
    {
        painter->m[row][2] = 0;
    }
    if (sNdsEntryPartProjection != &sNdsGxIdentity20p12)
    {
        sNdsEntryPartProjection = &sNdsGxIdentity20p12;
        ndsRendererHardwareFighterSetMatrixMode(GL_PROJECTION);
        ndsRendererHardwareFighterLoadMatrix4x4(&sNdsGxIdentity20p12);
    }
    ndsRendererHardwareFighterSetMatrixMode(GL_MODELVIEW);
}

static inline __attribute__((always_inline)) void
ndsRendererEntryPartMatrices(const NDSEntryPart *part, const NDSEntryPartDraw *draw,
                             NDSRendererHardwareLightDirection *direction)
{
    ndsRendererEntryPartLoadProjection(draw);
    if ((part->flags & NDS_ENTRY_PART_LIT) != 0u)
    {
        /* The light is stored under an identity vector matrix, and the
         * modelview then goes to the position matrix alone
         * (ndsRendererEntryEffectLoadLitMatrices). */
        const u32 light = ndsRendererEntryPartLight(draw->light, draw->modelview,
                                                    direction);

        ndsRendererHardwareFighterSetMatrixMode(GL_MODELVIEW);
        MATRIX_IDENTITY = 0;
        GFX_LIGHT_VECTOR = light;
        if (part->joint != 0u)
        {
            sNdsEntryPartJointLight[part->root_index & 1u] = light;
        }
        GFX_LIGHT_COLOR = (u32)RGB15(31, 31, 31);
        ndsRendererHardwareFighterSetMatrixMode(GL_POSITION);
    }
    else
    {
        ndsRendererHardwareFighterSetMatrixMode(GL_MODELVIEW);
    }
    ndsRendererHardwareFighterLoadModelviewWorldScaled(draw->modelview);
}

/* Its groups, behind the matrices. */
static void __attribute__((noinline, target("arm")))
ndsRendererEntryPartGroupsDraw(const NDSEntryPart *part, const NDSEntryPartDraw *draw,
                               NDSRendererMatrix20p12 *painter)
{
    const NDSEntryPartGroup *group = ndsRendererEntryPartGroups(part);
    const NDSEntryPartGroup *const end = group + part->group_count;
    /* One polygon number for the part, the next for the one drawn over it, as
     * the particles have it. (One a group would show its seams: the DS fills
     * both edges where two polygons meet.) */
    static u32 number;

    if ((part->joint & NDS_ENTRY_PART_JOINT_TAKES) == 0u)
    {
        number = POLY_ID(ndsRendererNextPolyId());  /* (or on with the last) */
    }
    (void)ndsRendererEntryEffectCornersSelect(part->root_index);

    for (; group != end; group++)
    {
        const u32 flags = group->flags;
        const NDSEntryPartMaterial *const material =
            (group->material_slot != 0xffu) ?
                &draw->materials[group->material_slot] : NULL;
        u32 prim = group->prim_color;
        u32 env = group->env_color;
        u32 poly = group->poly_fmt | number;
        u32 color = group->color;

        if ((flags & NDS_PART_CLEAR) != 0u)
        {
            continue;
        }
        if ((flags & NDS_PART_PRIM_OWN) == 0u)
        {
            prim = ((material != NULL) &&
                    ((part->flags & NDS_ENTRY_PART_PRIM) != 0u)) ?
                material->prim_color : draw->prim_color;
        }
        if ((flags & NDS_PART_ENV_OWN) == 0u)
        {
            env = ((material != NULL) &&
                   ((part->flags & NDS_ENTRY_PART_ENV) != 0u)) ?
                material->env_color : draw->env_color;
        }
        if ((flags & (NDS_PART_ALPHA_PRIM | NDS_PART_ALPHA_ENV)) != 0u)
        {
            const u32 alpha =
                (((flags & NDS_PART_ALPHA_PRIM) != 0u) ? prim : env) & 0xf8u;

            /* Alpha 0 is a wire frame on the DS: a faded group draws nothing. */
            if (alpha == 0u)
            {
                continue;
            }
            poly |= alpha << 13;
        }
        if ((flags & NDS_PART_PAINTER) != 0u)
        {
            /* The CPU painter took one depth a triangle; the group draws at
             * its first and uses up the rest. */
            painter->m[3][2] = ndsRendererRoundShiftS32Signed(
                ndsRendererHardwareNextProjectedDepth(),
                NDS_RENDERER_HW_WORLD_UNIT_SHIFT);
            sNdsRendererHardwareProjectedDepth -=
                NDS_RENDERER_HW_PROJECTED_DEPTH_STEP *
                ((s32)((u32)group->corner_count / 3u) - 1);
            ndsRendererHardwareEnterProjectedForeground();
            ndsRendererHardwareFighterLoadMatrix4x4(painter);
        }
        if ((flags & NDS_PART_TEXTURED) != 0u)
        {
            const gl_texture_data *image;
            const gl_texture_data *palette;

            image = ndsRendererEntryPartImage(sNdsRendererEntryEffectTextureName[
                ((flags & NDS_PART_VARIANTS) != 0u) ?
                    ndsRendererEntryPartVariantSlot(part->root_index, draw->variant) :
                    group->texture_slot]);
            palette = image;
            if ((flags & (NDS_PART_RAMP | NDS_PART_KO)) != 0u)
            {
                const u32 name = ((flags & NDS_PART_KO) != 0u) ?
                    ndsRendererEntryKoPalette(part->ko_part, prim, env) :
                    ndsRendererEntryRampPalette(
                        &sNdsEntryEffectTextures[group->texture_slot], prim, env);

                if (name != 0u)
                {
                    palette = ndsRendererEntryPartImage(name);
#if NDS_TICK_HUD
                    gNdsEntryRampPaletteDraws++;
#endif
                }
            }
            GFX_TEX_FORMAT = (image->texFormat & ~NDS_RENDERER_TEXTURE_PARAM_MUTABLE_MASK) |
                             group->params;
            GFX_PAL_FORMAT = ndsRendererEntryPartPalette(palette);
        }
        else
        {
            GFX_TEX_FORMAT = 0u;
            GFX_PAL_FORMAT = 0u;
        }
        if ((flags & NDS_PART_LIT) != 0u)
        {
            GFX_DIFFUSE_AMBIENT = ((flags & NDS_PART_LIGHT_LIVE) != 0u) ?
                ndsRendererEntryEffectDiffuseAmbient(material->light1, material->light2) :
                color;
        }
        else if ((flags & (NDS_PART_COLOR_PRIM | NDS_PART_COLOR_ENV)) != 0u)
        {
            color = ((flags & NDS_PART_COLOR_PRIM) != 0u) ? prim : env;
            if ((flags & NDS_PART_VCOLOR) == 0u)
            {
                color = RGB15((color >> 27) & 0x1fu, (color >> 19) & 0x1fu,
                              (color >> 11) & 0x1fu);
            }
        }
        GFX_POLY_FORMAT = poly;
        GFX_BEGIN = GL_TRIANGLES;
        if ((flags & (NDS_PART_VCOLOR | NDS_PART_LIT)) == 0u)
        {
            GFX_COLOR = color;
        }
        if ((part->joint & NDS_ENTRY_PART_JOINT_TAKES) != 0u)
        {
            ndsRendererEntryPartJointCorners(part, group, color);
        }
        else
        {
            ndsRendererEntryPartGroupCorners(group, color);
        }
        /* (No item's list has corners of the one before it or goes out half as
         * large: the plain corners know neither.) */
        if ((draw->flash != 0u) && (group->flashes != 0u) &&
            ((part->joint | group->halved) == 0u) &&
            ((poly & POLY_ALPHA(31)) == POLY_ALPHA(31)))
        {
            ndsRendererEntryPartFlash(group, poly, draw->flash);
        }
    }
}

/* THE STILL LISTS. The Arwing's body is 20 lit groups, 300 corners, and nothing
 * of them is the draw's but the matrix and the light in front: 28K ticks a
 * frame for the same words. The battle lends memory for them, the stream is
 * pointed there while they are drawn once, and from then on they are named.
 *
 * A TREE of eight roots goes the same way (2026-12-24): Palutena's wings, 288
 * corners whose quads reach from bone to bone, with a matrix fetched for every few
 * of them, 29K ticks a frame. Its parts only leave their matrices on the engine's
 * stack, each at a level of its own, and the words of all eight follow the last. */
#define NDS_ENTRY_STILL_GROUP_WORDS 10u     /* five commands of one parameter */
#define NDS_ENTRY_STILL_CORNER_WORDS 5u     /* one fewer in a tree: it is not lit */
#define NDS_ENTRY_STILL_MATRIX_WORDS 2u
/* What stays free of the battle's heap at the load, as Sector Z has it. */
#define NDS_ENTRY_STILL_KEEP_FREE 0x18000u
typedef struct NDSEntryStill
{
    u32 *words;
    u32 heap;                   /* gNdsTaskmanHeapGeneration + 1, 0: none lent */
    u32 count;
    u32 stamp;                  /* what they were drawn from, 0: not drawn */
    u32 moved;                  /* sNdsEntryStillsMoved when that was asked last:
                                 * 20 groups' images take 2K to ask */
    u32 root_index;             /* the first */
    u32 root_count;
} NDSEntryStill;
static NDSEntryStill sNdsEntryStills[NDS_ENTRY_STILL_COUNT];
/* The tree that is on its way: its parts only place their matrices. */
static const NDSEntryStill *sNdsEntryStillTree;

NDS_RENDERER_COLD u32 ndsRendererEntryStillWords(u32 owner_asset_id, u32 root_offset,
                                                 u32 root_count)
{
    const NDSEntryEffectRoot *const root =
        ndsRendererEntryEffectRoot(owner_asset_id, root_offset);
    const u32 tree = (root_count != 1u) ? 1u : 0u;
    u32 words = 0u;
    u32 r;
    u32 g;

    for (r = 0u; (root != NULL) && (r < root_count); r++)
    {
        for (g = 0u; g < (u32)root[r].group_count; g++)
        {
            const NDSEntryEffectGroup *const group =
                &sNdsEntryEffectGroups[(u32)root[r].first_group + g];

            words += NDS_ENTRY_STILL_GROUP_WORDS +
                ((NDS_ENTRY_STILL_CORNER_WORDS - tree) * 3u * group->triangle_count);
            if (tree != 0u)
            {
                /* In front, at each change of matrix, and behind. */
                words += NDS_ENTRY_STILL_MATRIX_WORDS *
                    ((2u * group->matrix_override_count) + 3u);
            }
        }
    }
    return words;
}

NDS_RENDERER_COLD void ndsRendererEntryStillLend(u32 still, u32 owner_asset_id,
                                                 u32 root_offset, u32 root_count,
                                                 u32 *words)
{
    NDSEntryStill *const lent = &sNdsEntryStills[still];

    memset(lent, 0, sizeof(*lent));
    lent->words = words;
    lent->heap = gNdsTaskmanHeapGeneration + 1u;
    lent->root_index = (u32)(
        ndsRendererEntryEffectRoot(owner_asset_id, root_offset) -
        &sNdsEntryEffectRoots[0]);
    lent->root_count = root_count;
}

#ifdef NDS_ENTRY_EFFECT_P4_ROOT_COUNT
NDS_RENDERER_COLD void ndsRendererEntryStillTreeLend(const void *dl)
{
    u32 owner_asset_id;
    u32 root_offset;
    u32 variants;
    u32 bytes;

    if ((sNdsEntryStills[NDS_ENTRY_STILL_TREE].heap == gNdsTaskmanHeapGeneration + 1u) ||
        (ndsRendererEntryEffectP4Admit(dl, &owner_asset_id, &root_offset,
                                       &variants) == FALSE))
    {
        return;
    }
    bytes = ndsRendererEntryStillWords(owner_asset_id, root_offset,
                                       NDS_ENTRY_STILL_ROOTS) * sizeof(u32);
    if ((bytes != 0u) &&
        (ndsSyMallocWouldFit(&gSYTaskmanGeneralHeap,
                             bytes + NDS_ENTRY_STILL_KEEP_FREE, 32u) != FALSE))
    {
        ndsRendererEntryStillLend(NDS_ENTRY_STILL_TREE, owner_asset_id, root_offset,
                                  NDS_ENTRY_STILL_ROOTS, syTaskmanMalloc(bytes, 32u));
    }
}
#endif

static inline s32 ndsRendererEntryStillStood(const NDSEntryStill *still)
{
    return ((still->stamp != 0u) && (still->moved == sNdsEntryStillsMoved) &&
            (still->heap == gNdsTaskmanHeapGeneration + 1u)) ? TRUE : FALSE;
}

/* TRUE: the root goes out as words that stay, whose images are all there. */
static s32 ndsRendererEntryStillStands(u32 root_index)
{
    u32 i;

    for (i = 0u; i < NDS_ENTRY_STILL_COUNT; i++)
    {
        const NDSEntryStill *const still = &sNdsEntryStills[i];

        if ((root_index - still->root_index < still->root_count) &&
            (ndsRendererEntryStillStood(still) != FALSE))
        {
            return TRUE;
        }
    }
    return FALSE;
}

/* What the words come from: 0 when something in them is the draw's. */
static u32 ndsRendererEntryStillStamp(const NDSEntryPart *part)
{
    const NDSEntryPartGroup *group = ndsRendererEntryPartGroups(part);
    const NDSEntryPartGroup *const end = group + part->group_count;
    u32 stamp = 0u;

    for (; group != end; group++)
    {
        if ((group->flags & ~(NDS_PART_LIT | NDS_PART_TEXTURED |
                              NDS_PART_PRIM_OWN | NDS_PART_ENV_OWN)) != 0u)
        {
            return 0u;
        }
        stamp = (stamp ^ group->poly_fmt) * 0x01000193u;
        if ((group->flags & NDS_PART_TEXTURED) != 0u)
        {
            const gl_texture_data *const image = ndsRendererEntryPartImage(
                sNdsRendererEntryEffectTextureName[group->texture_slot]);

            stamp = (stamp ^ (u32)image->texFormat) * 0x01000193u;
            stamp = (stamp ^ ndsRendererEntryPartPalette(image)) * 0x01000193u;
        }
    }
    return stamp | 1u;
}

/* The words of `parts` where they have moved since the last ones. */
static void ndsRendererEntryStillWrite(NDSEntryStill *still,
                                       const NDSEntryPart *const *parts,
                                       const NDSEntryPartDraw *draw, u32 stamp)
{
    NDSGxStream stream;
    u32 i;

    still->moved = sNdsEntryStillsMoved;
    if (stamp == still->stamp)
    {
        return;
    }
    ndsGxsKeep(still->words, still->count);
    stream = gNdsGxs;
    gNdsGxs.at = still->words;
    gNdsGxs.step = sizeof(u32);
    gNdsGxs.limit = (volatile u32 *)(uintptr_t)0xfffffffcu;
    for (i = 0u; i < still->root_count; i++)
    {
        if (still->root_count != 1u)
        {
            MATRIX_RESTORE = NDS_ENTRY_PART_JOINT_LEVEL(parts[i]->root_index);
        }
        ndsRendererEntryPartGroupsDraw(parts[i], draw, NULL);
    }
    still->count = (u32)(gNdsGxs.at - (volatile u32 *)still->words);
    gNdsGxs = stream;
    DC_FlushRange(still->words, still->count * sizeof(u32));
    still->stamp = stamp;
}

static void ndsRendererEntryStillName(const NDSEntryStill *still)
{
    ndsGxsCall(still->words, still->count);
    sNdsFighterPacketDmaPending = 1u;
    NDS_FIGHTER_PACKET_DMA_WAIT();
}

/* TRUE: the groups went out as the list. */
static s32 __attribute__((noinline))
ndsRendererEntryStillDraw(const NDSEntryPart *part, const NDSEntryPartDraw *draw)
{
    NDSEntryStill *const still = &sNdsEntryStills[NDS_ENTRY_STILL_ARWING];

    if (ndsRendererEntryStillStood(still) == FALSE)
    {
        const u32 stamp = (still->heap == gNdsTaskmanHeapGeneration + 1u) ?
            ndsRendererEntryStillStamp(part) : 0u;

        if (stamp == 0u)
        {
            return FALSE;
        }
        ndsRendererEntryStillWrite(still, &part, draw, stamp);
    }
    ndsRendererEntryStillName(still);
    return TRUE;
}

/* (Nothing in the words is the draw's: ndsRendererEntryStillStamp.) */
s32 ndsRendererEntryStillAhead(const NDSEntryPart *part)
{
    NDSEntryStill *const still = &sNdsEntryStills[NDS_ENTRY_STILL_ARWING];
    NDSEntryPartDraw draw;
    u32 stamp;

    if ((still->heap != gNdsTaskmanHeapGeneration + 1u) || (still->stamp != 0u) ||
        (part->root_index != still->root_index) || (part->fixed != 0u))
    {
        return FALSE;
    }
    memset(&draw, 0, sizeof(draw));
    stamp = (ndsRendererEntryPartReady(part, &draw) != FALSE) ?
        ndsRendererEntryStillStamp(part) : 0u;
    if (stamp == 0u)
    {
        return FALSE;
    }
    ndsRendererEntryStillWrite(still, &part, &draw, stamp);
    return TRUE;
}

/* What goes out until ndsRendererEntryPartsEnd is `parts` and nothing else. Where they
 * are the tree that has its words, in its order, they go out as those. */
void ndsRendererEntryStillTree(const NDSEntryPart *const *parts,
                               const NDSEntryPartDraw *draw)
{
    NDSEntryStill *const still = &sNdsEntryStills[NDS_ENTRY_STILL_TREE];
    const s32 stood = ndsRendererEntryStillStood(still);
    u32 stamp = 0u;
    u32 i;

    if (still->heap != gNdsTaskmanHeapGeneration + 1u)
    {
        return;
    }
    for (i = 0u; i < still->root_count; i++)
    {
        const NDSEntryPart *const part = parts[i];
        const u32 own = ((part != NULL) && (part->root_index == still->root_index + i) &&
                         (part->joint != 0u) && (part->flags == 0u)) ?
            ((stood != FALSE) ? 1u : ndsRendererEntryStillStamp(part)) : 0u;

        if (own == 0u)
        {
            return;
        }
        stamp = (stamp ^ own) * 0x01000193u;
    }
    if (stood == FALSE)
    {
        ndsRendererEntryStillWrite(still, parts, draw, stamp | 1u);
    }
    sNdsEntryStillTree = still;
}

static void ndsRendererEntryStillTreeEnd(void)
{
    if (sNdsEntryStillTree != NULL)
    {
        ndsRendererEntryStillName(sNdsEntryStillTree);
        sNdsEntryStillTree = NULL;
        ndsRendererHardwareEnterProjectedForeground();
    }
}

/* A part's GX words. */
void __attribute__((target("arm")))
ndsRendererEntryPartDraw(const NDSEntryPart *part, const NDSEntryPartDraw *draw)
{
    NDSRendererHardwareLightDirection direction = {0};
    NDSRendererMatrix20p12 painter;

    if ((part->fixed == 0u) &&
        ((ndsRendererEntryPartGroups(part)->flags & NDS_PART_PAINTER) != 0u))
    {
        ndsRendererEntryPartPainter(draw, &painter);
    }
    else
    {
        ndsRendererEntryPartMatrices(part, draw, &direction);
        if (part->joint != 0u)
        {
            MATRIX_STORE = NDS_ENTRY_PART_JOINT_LEVEL(part->root_index);
            if (sNdsEntryStillTree != NULL)
            {
                return;
            }
        }
        else if ((part->fixed == 0u) &&
                 (ndsRendererEntryPartGroups(part)->halved != 0u))
        {
            ndsGxsPut(NDS_GX_CMD_MTX_SCALE);
            ndsGxsPut(2u << 12);
            ndsGxsPut(2u << 12);
            ndsGxsPut(2u << 12);
        }
    }
    switch (part->fixed)
    {
    case 0u:
        break;
    case NDS_ENTRY_PART_FIXED_DUST:
        ndsRendererDamageFlyMDustDraw(draw->variant);
        return;
    case NDS_ENTRY_PART_FIXED_SLASH:
    case NDS_ENTRY_PART_FIXED_SLASH + 1u:
        ndsRendererDamageSlashDraw(part->fixed - NDS_ENTRY_PART_FIXED_SLASH, draw->variant);
        return;
    case NDS_ENTRY_PART_FIXED_WAVE:
        ndsRendererImpactWaveDraw(draw->variant, draw->prim_color);
        return;
    default:
        ndsRendererRebirthHaloDraw(part->fixed, &direction);
        return;
    }
    if ((part->root_index != sNdsEntryStills[NDS_ENTRY_STILL_ARWING].root_index) ||
        (ndsRendererEntryStillDraw(part, draw) == FALSE))
    {
        ndsRendererEntryPartGroupsDraw(part, draw, &painter);
    }
    if ((part->flags & NDS_ENTRY_PART_STARTUP) != 0u)
    {
        /* Its images stay while it is on the screen
         * (ndsRendererEntryEffectStartupIdleFrames). */
        sNdsEntryEffectStartupDrawSerial = sNdsRendererHardwareFrameSerial + 1u;
    }
#if NDS_ENTRY_P4_RETIRE
    if ((part->flags & NDS_ENTRY_PART_P4_ENTRY) != 0u)
    {
        sNdsEntryP4EntryDrawSerial = sNdsRendererHardwareFrameSerial + 1u;
    }
#endif
#if NDS_TICK_HUD
    gNdsEntryPartDraws++;
#endif
}
