/* Renderer adapter: the short way of effects. A slice of
 * reloc_backend_renderer_dl.c.
 *
 * A hit, a catch, a KO, an entry: a DObj tree of small parts, each a root of
 * the entry packet or one of the port's own flat shapes. Every part used to
 * cross the whole submit alone -- the lanes, the admission of every owner,
 * its chain of matrices from the root, the executor -- at 17-22K ticks for a
 * triangle or two. Here the tree is walked once: every list is looked up
 * (ndsRendererEntryPartFind), everything the parts need is asked, and only
 * then do they go out, each world made from its parent's. A tree with a list
 * that has no short way is left alone and drawn as before.
 *
 * What stays live is what the source animates: the DObjs, their visibility,
 * the MObjs' colours and images, the colours and blend mode the effect's own
 * display proc set.
 *
 * Items and a board's platforms take the same walk with the lists their owners
 * drew before (nds_list_record.h). */

#define NDS_FX_NODES 40u
#define NDS_FX_ITEMS 32u
#define NDS_FX_DEPTH 8u
#define NDS_FX_MATERIALS 12u
/* A tree whose lists are asked for the first time comes back once for each. */
#define NDS_FX_LEARN_MAX NDS_FX_ITEMS

static const NDSRendererMatrix20p12 sNdsFxIdentity = {
    { { 4096, 0, 0, 0 }, { 0, 4096, 0, 0 }, { 0, 0, 4096, 0 }, { 0, 0, 0, 4096 } }
};

#define NDS_FX_DECLINED 0u
#define NDS_FX_DREW 1u
#define NDS_FX_UNKNOWN 2u       /* learn unknown_dl, then again */

/* The MObj fields a part's materials may come from; a list with any other
 * stays with the executor. */
#define NDS_FX_MOBJ_FLAGS \
    (MOBJ_FLAG_ALPHA | MOBJ_FLAG_PALETTE | 0x20u | MOBJ_FLAG_TEXTURE | \
     MOBJ_FLAG_PRIMCOLOR | MOBJ_FLAG_ENVCOLOR | MOBJ_FLAG_LIGHT1 | \
     MOBJ_FLAG_LIGHT2)

typedef struct NDSFxTree
{
    DObj *root;
    CObj *cobj;
    u32 kind;                   /* the display callback's */
    u32 geometry_mode;
    u32 variant;                /* the effect's own: a wave's colours */
    const NDSRendererMatrix20p12 *base; /* the parent's world: the root's
                                 * siblings are not drawn; NULL: it has none */
    f32 base_scale_x;           /* gGCScaleX there */
    u32 combines;               /* before it and, once drawn, behind it */
    u32 triangles;
    DObj *unknown_dobj;
    const Gfx *unknown_dl;
    u32 unknown_head;
} NDSFxTree;

typedef struct NDSFxNode
{
    DObj *dobj;
    u8 depth;
    u8 items;
} NDSFxNode;

typedef struct NDSFxItem
{
    const NDSEntryPart *part;           /* NULL: `record` */
    const NDSListRecord *record;
    u8 material;
    u8 variant;                         /* a record's: ndsFxListAlpha */
} NDSFxItem;

/* The colours and the blend mode a list of `owner`'s inherits
 * (ndsRendererAdapterEntryEffectSeedStats). The weapons that have no mode of
 * their own, Kirby's Final Cutter wave and the blade of Link's spin, set an alpha
 * compare, which alone makes ndsRendererHardwareAlpha read their alpha. */
static inline u32 ndsFxOtherMode(const GObj *owner, u32 head)
{
    if (sNdsRendererAdapterEffectSubmitActive == FALSE)
    {
        return ndsRendererAdapterOwnerMode(owner, head);
    }
    /* A list-1 draw whose proc set no mode inherits the battle camera's own
     * XLU head (gmcamera.c:1055), not the last effect's. */
    if ((sNdsRendererAdapterEffectOtherModeThisProc == 0u) && (head == 1u))
    {
        return G_RM_AA_ZB_XLU_SURF | G_RM_AA_ZB_XLU_SURF2;
    }
    return (sNdsRendererAdapterEffectOtherModeValid != FALSE) ?
        sNdsRendererAdapterEffectOtherModeL : 0u;
}

static inline void ndsFxSeeds(NDSEntryPartDraw *draw, const GObj *owner)
{
    const u32 mask = (sNdsRendererAdapterEffectSubmitActive != FALSE) ?
        sNdsRendererAdapterEffectColorMask : 0u;

    draw->prim_color = ((mask & 1u) != 0u) ? sNdsRendererAdapterEffectPrimColor : 0u;
    draw->env_color = ((mask & 2u) != 0u) ? sNdsRendererAdapterEffectEnvColor : 0u;
    draw->light = sNdsFighterDisplayCurrentLight.l.dir;
    /* itDisplayColAnimOPA's: alpha 0 while the item does not flash. */
    draw->flash = ((owner != NULL) && (owner->id == nGCCommonKindItem) &&
                   ((sNdsRendererAdapterItemColorMask[0] & 2u) != 0u)) ?
        sNdsRendererAdapterItemEnvColor[0] : 0u;
}

static inline sb32 ndsFxLightValid(void)
{
    return ((sNdsFighterDisplayCurrentLightValid != FALSE) &&
            (sNdsFighterDisplayCurrentLightCount != 0u)) ? TRUE : FALSE;
}

/* An image that has not moved on its tile, which the packet has baked. */
static sb32 ndsFxTileStands(const MObj *mobj)
{
    return (NDS_FCMP_EQ_C(mobj->sub.scau, 1.0F) &&
            NDS_FCMP_EQ_C(mobj->sub.scav, 1.0F) &&
            NDS_FCMP_EQ_C(mobj->sub.trau, 0.0F) &&
            NDS_FCMP_EQ_C(mobj->sub.trav, 0.0F)) ? TRUE : FALSE;
}

/* The part's MObjs, their live colours into `materials` and the image their
 * TEXID chooses into `variant`: FALSE when they are not the ones it was made
 * for. */
static inline sb32 ndsFxMaterials(const DObj *dobj, const NDSEntryPart *part,
                                  NDSEntryPartMaterial *materials, u8 *variant)
{
    const MObj *mobj = dobj->mobj;
    const u32 flags = part->mobj_flags;
    u32 i;

    for (i = 0u; i < part->material_count; i++, mobj = mobj->next, materials++)
    {
        if ((mobj == NULL) || (mobj->sub.flags != flags))
        {
            return FALSE;
        }
        if ((flags & MOBJ_FLAG_PRIMCOLOR) != 0u)
        {
            materials->prim_color = ndsRendererAdapterPackColor(&mobj->sub.primcolor);
        }
        if ((flags & MOBJ_FLAG_ENVCOLOR) != 0u)
        {
            materials->env_color = ndsRendererAdapterPackColor(&mobj->sub.envcolor);
        }
        if ((flags & MOBJ_FLAG_LIGHT1) != 0u)
        {
            materials->light1 = ndsRendererAdapterPackColor(&mobj->sub.light1color);
        }
        if ((flags & MOBJ_FLAG_LIGHT2) != 0u)
        {
            materials->light2 = ndsRendererAdapterPackColor(&mobj->sub.light2color);
        }
        if (part->variants != 0u)
        {
            if (mobj->texture_id_curr >= part->variants)
            {
                return FALSE;
            }
            *variant = (u8)mobj->texture_id_curr;
        }
        if ((((part->flags & NDS_ENTRY_PART_TILE) != 0u) &&
             (ndsFxTileStands(mobj) == FALSE)) ||
            (((part->flags & NDS_ENTRY_PART_PALETTE_0) != 0u) &&
             !NDS_FCMP_EQ_C(mobj->palette_id, 0.0F)) ||
            (((part->flags & NDS_ENTRY_PART_PALETTE_ID) != 0u) &&
             (mobj->palette_id != (f32)mobj->texture_id_curr)))
        {
            return FALSE;
        }
    }
    return (mobj == NULL) ? TRUE : FALSE;
}

/* Whether an effect's list is one with tables of its own: they are all in
 * EFCommonEffects1 to 3, assets 83 to 85. */
static sb32 ndsFxFixedList(const DObj *dobj, const Gfx *dl, u32 geometry_mode,
                           u32 *owner_asset_id, u32 *root_offset)
{
    u32 file;

    if (dobj->parent_gobj->id != nGCCommonKindEffect)
    {
        return FALSE;
    }
    for (file = 0u; file < 3u; file++)
    {
        if (gEFManagerFiles[file] != NULL)
        {
            *owner_asset_id = 83u + file;
            *root_offset = (u32)((uintptr_t)dl - (uintptr_t)gEFManagerFiles[file]);
            if (ndsRendererEntryPartFixed(*owner_asset_id, *root_offset, geometry_mode) != 0u)
            {
                return TRUE;
            }
        }
    }
    return FALSE;
}

/* A list's first draw in this battle: which root it is and what it draws
 * with, kept for the ones after it. NULL: no short way. */
NDS_COLD static const NDSEntryPart *ndsRendererAdapterEntryPartLearn(
    DObj *dobj, const Gfx *dl, u32 othermode_l, u32 geometry_mode)
{
    NDSEntryPartSource source;
    const MObj *mobj;
    u32 owner_asset_id;
    u32 root_offset;
    u32 content;
    sb32 fixed;

    fixed = ndsFxFixedList(dobj, dl, geometry_mode, &owner_asset_id, &root_offset);
    if (fixed != FALSE)
    {
        content = 0u;
    }
    else if ((ndsRendererAdapterEntryEffectAdmit(dobj, dl, &owner_asset_id, &root_offset,
                                                 &content) == FALSE) ||
        ((content & NDS_P4_VARIANT_RETIRED) != 0u))
    {
        return ndsRendererEntryPartMake(dl, 0u, 0u, NULL);
    }
    memset(&source, 0, sizeof(source));
    source.othermode_l = othermode_l;
    source.geometry_mode = geometry_mode;
    source.light_dir_valid = 1u;
    source.owner_kind = (u16)dobj->parent_gobj->id;
    for (mobj = dobj->mobj; mobj != NULL; mobj = mobj->next)
    {
        if ((source.material_count == NDS_ENTRY_PART_MATERIALS) ||
            ((mobj->sub.flags == MOBJ_FLAG_NONE) && (fixed == FALSE)) ||
            ((mobj->sub.flags & ~NDS_FX_MOBJ_FLAGS) != 0u) ||
            ((source.material_count != 0u) && (mobj->sub.flags != source.mobj_flags)))
        {
            return ndsRendererEntryPartMake(dl, 0u, 0u, NULL);
        }
        source.mobj_flags = mobj->sub.flags;
        source.material_count++;
    }
    if (fixed != FALSE)
    {
        return ndsRendererEntryPartMake(dl, owner_asset_id, root_offset, &source);
    }
    source.variants = (u8)ndsRendererEntryPartVariants(owner_asset_id, root_offset);
    if (source.variants != 0u)
    {
        if ((source.material_count != 1u) || ((source.mobj_flags & MOBJ_FLAG_ALPHA) == 0u))
        {
            return ndsRendererEntryPartMake(dl, 0u, 0u, NULL);
        }
        if ((source.mobj_flags & (0x20u | MOBJ_FLAG_TEXTURE)) != 0u)
        {
            NDSRendererNativeMaterial material;

            /* The executor's test of the same: the tile at its origin, the
             * whole scale. */
            if ((ndsRendererAdapterBuildNativeMaterialSnapshot(
                     dobj->mobj, &material, FALSE, NULL, NULL) == FALSE) ||
                (ndsFxTileStands(dobj->mobj) == FALSE) ||
                (((source.mobj_flags & 0x20u) != 0u) &&
                 (material.render_tile_size_w0 != 0xf2000000u)) ||
                (((source.mobj_flags & MOBJ_FLAG_TEXTURE) != 0u) &&
                 (material.texture_w1 != 0xffffffffu)))
            {
                return ndsRendererEntryPartMake(dl, 0u, 0u, NULL);
            }
            source.flags |= NDS_ENTRY_PART_TILE;
        }
    }
    else if (((source.mobj_flags & (MOBJ_FLAG_ALPHA | MOBJ_FLAG_PALETTE)) != 0u) &&
             ((content & NDS_P4_VARIANT_MATERIAL) == 0u))
    {
        return ndsRendererEntryPartMake(dl, 0u, 0u, NULL);
    }
    if ((source.mobj_flags & MOBJ_FLAG_PALETTE) != 0u)
    {
        source.flags |= ((content & NDS_P4_VARIANT_PALETTE_FOLLOWS) != 0u) ?
            NDS_ENTRY_PART_PALETTE_ID : NDS_ENTRY_PART_PALETTE_0;
    }
    source.material_effects =
        (((source.mobj_flags & MOBJ_FLAG_PRIMCOLOR) != 0u) ?
             NDS_RENDERER_NATIVE_MATERIAL_PRIM : 0u) |
        (((source.mobj_flags & MOBJ_FLAG_ENVCOLOR) != 0u) ?
             NDS_RENDERER_NATIVE_MATERIAL_ENV : 0u) |
        (((source.mobj_flags & MOBJ_FLAG_LIGHT1) != 0u) ?
             NDS_RENDERER_NATIVE_MATERIAL_LIGHT1 : 0u) |
        (((source.mobj_flags & MOBJ_FLAG_LIGHT2) != 0u) ?
             NDS_RENDERER_NATIVE_MATERIAL_LIGHT2 : 0u);
    return ndsRendererEntryPartMake(dl, owner_asset_id, root_offset, &source);
}

/* The lists of a DObj that nothing has drawn yet, as its first draw will ask
 * for them (ndsRendererAdapterFxTreeOnHotStack). TRUE: there was one to learn, or its
 * words to write. */
NDS_COLD static sb32 ndsRendererAdapterFxLearnAhead(DObj *dobj, u32 kind,
                                                    u32 geometry_mode)
{
    const DObjDLLink *link =
        ((kind == NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_TREE_DLLINKS) ||
         (kind == NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_DLLINKS)) ? dobj->dl_link : NULL;
    u32 links = (link != NULL) ? GC_COMMON_MAX_DLLINKS : 1u;
    sb32 learned = FALSE;

    sNdsRendererAdapterEffectSubmitActive =
        (dobj->parent_gobj->id == nGCCommonKindEffect) ? TRUE : FALSE;
    sNdsRendererAdapterEffectOtherModeThisProc = 0u;
    for (; links != 0u; links--)
    {
        u32 head = (kind == NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_DLHEAD1) ? 1u : 0u;
        const Gfx *dl = dobj->dl;
        const NDSEntryPart *part;
        u32 known;

        if (link != NULL)
        {
            head = (u32)link->list_id;
            if (head >= NDS_RENDERER_STAGE_DL_HEADS)
            {
                break;
            }
            dl = link->dl;
            link++;
        }
        if (dl == NULL)
        {
            continue;
        }
        part = ndsRendererEntryPartFind(dl, &known);
        if (part != NULL)
        {
            learned |= ndsRendererEntryStillAhead(part);
        }
        else if ((known == FALSE) && (ndsRendererEntryPartsRoom() != FALSE))
        {
            (void)ndsRendererAdapterEntryPartLearn(
                dobj, dl, ndsFxOtherMode(dobj->parent_gobj, head), geometry_mode);
            learned = TRUE;
        }
    }
    sNdsRendererAdapterEffectSubmitActive = FALSE;
    return learned;
}

/* A billboard of no size: its callback gives the rows their scale, and the source
 * draws nothing of it. The four lights at the guns of Sector Z's Arwing have a size
 * only while it charges and fires (grsector.c, func_ovl2_80107958): 0.00001 before the
 * first time and none after. They were a part each here, 4K ticks, for as long as it was
 * on the screen (24 December 2026). */
static inline sb32 ndsFxVanishes(DObj *dobj)
{
    const u32 least = 0x39000000u;      /* 1/8192, half of what a row can say */
    u32 kind;

    if (((ndsFloatBits(dobj->scale.vec.f.x) & 0x7fffffffu) >= least) ||
        ((ndsFloatBits(dobj->scale.vec.f.y) & 0x7fffffffu) >= least))
    {
        return FALSE;
    }
    kind = ndsRendererAdapterDirectMvpRecalcKind(dobj);
    return ((kind == NDS_RENDERER_ADAPTER_MVP_RECALC_PERSP_SCA_KIND) ||
            (kind == nGCMatrixKind46) || (kind == nGCMatrixKind48)) ? TRUE :
                                                                       FALSE;
}

/* What the camera leaves a part to do: the battle's own puts its whole
 * transform in the projection, and carries the 0x4C the billboards read. */
static const NDSRendererAdapterCameraCacheEntry *ndsFxCamera(CObj *cobj)
{
    const NDSRendererAdapterCameraCacheEntry *camera;
    u32 i;

    if (cobj == NULL)
    {
        return NULL;
    }
    camera = ndsRendererAdapterFrameCameraEntry(cobj);
    if ((camera == NULL) || (camera->projection_valid == FALSE) ||
        (camera->modelview_valid != FALSE))
    {
        return NULL;
    }
    for (i = 0u; i < (u32)cobj->xobjs_num; i++)
    {
        if ((cobj->xobjs[i] != NULL) &&
            (cobj->xobjs[i]->kind == NDS_RENDERER_ADAPTER_GM_CAMERA_MTX_KIND))
        {
            return camera;
        }
    }
    return NULL;
}

#if NDS_STAGE_SECTOR
/* TRUE: nothing within `reach` of a place in the world is in the camera's picture; it is
 * past one of its sides, or behind it. The DS leaves such polygons out as well, but only
 * when all the work for them is done. */
static sb32 __attribute__((noinline, target("arm")))
ndsFxOutside(GObj *camera_gobj, const Vec3f *place, s32 reach)
{
    const NDSRendererAdapterCameraCacheEntry *const camera =
        (camera_gobj != NULL) ? ndsFxCamera(CObjGetStruct(camera_gobj)) : NULL;
    const s32 at[3] = { (s32)place->x, (s32)place->y, (s32)place->z };
    s64 clip[4];
    u32 side;
    u32 axis;

    if (camera == NULL)
    {
        return FALSE;
    }
    for (side = 0u; side < 4u; side++)
    {
        if (side == 2u)
        {
            continue;           /* the depth */
        }
        clip[side] = camera->projection.m[3][side];
        for (axis = 0u; axis < 3u; axis++)
        {
            clip[side] += (s64)camera->projection.m[axis][side] * at[axis];
        }
    }
    for (side = 0u; side < 2u; side++)
    {
        const s32 sign = (clip[side] < 0) ? -1 : 1;
        const s64 beyond = (clip[side] * sign) - clip[3];
        u64 square = 0u;

        if (beyond <= 0)
        {
            continue;
        }
        /* The way to that side in units of the world: over its normal's length. */
        for (axis = 0u; axis < 3u; axis++)
        {
            const s64 cell = ((s64)camera->projection.m[axis][side] * sign) -
                camera->projection.m[axis][3];

            square += (u64)(cell * cell);
        }
        if (beyond > ((s64)ndsHwMathSqrt64(square) + 1) * reach)
        {
            return TRUE;
        }
    }
    return FALSE;
}
#endif

static inline void ndsFxDrawItem(const NDSFxItem *item,
                                 const NDSEntryPartMaterial *materials,
                                 NDSEntryPartDraw *draw)
{
    if (item->part == NULL)
    {
        ndsRendererListRecordDraw(item->record, draw, item->variant);
        draw->combines += item->record->combines;
        return;
    }
    draw->materials = &materials[item->material];
    draw->variant = item->variant;
    ndsRendererEntryPartDraw(item->part, draw);
}

/* A tree whose parts may have words that stay (Palutena's wings). */
static void __attribute__((noinline))
ndsFxStillTree(const NDSFxItem *items, const NDSEntryPartDraw *draw)
{
    const NDSEntryPart *parts[NDS_ENTRY_STILL_ROOTS];
    u32 i;

    for (i = 0u; i < NDS_ENTRY_STILL_ROOTS; i++)
    {
        parts[i] = items[i].part;
    }
    ndsRendererEntryStillTree(parts, draw);
}

static unsigned int __attribute__((target("arm")))
ndsRendererAdapterFxTreeOnHotStack(void *arg)
{
    NDSFxTree *const tree = arg;
    const NDSRendererAdapterCameraCacheEntry *camera;
    NDSRendererMatrix20p12 world[NDS_FX_DEPTH];
    f32 scale_x[NDS_FX_DEPTH];          /* gGCScaleX below each node */
    NDSEntryPartMaterial materials[NDS_FX_MATERIALS];
    NDSFxNode nodes[NDS_FX_NODES];
    NDSFxItem items[NDS_FX_ITEMS];
    const NDSFxItem *item = items;
    NDSEntryPartDraw draw;
    DObj *dobj = tree->root;
    u32 node_count = 0u;
    u32 item_count = 0u;
    u32 material_count = 0u;
    u32 state = 0u;                     /* as the records so far leave it */
    u32 depth = 0u;
    u32 below = 0u;
    u32 i;

    ndsFxSeeds(&draw, tree->root->parent_gobj);
    draw.combines = tree->combines;
    tree->triangles = 0u;
    /* Every list, in the order ndsRendererAdapterSubmitStageDObjTreeDepth
     * submits them. Nothing is written before all of them have answered. */
    for (;;)
    {
        if ((dobj->flags & DOBJ_FLAG_HIDDEN) == 0u)
        {
            NDSFxNode *const node = &nodes[node_count];
            const DObjDLLink *link = NULL;
            const Gfx *dl = NULL;
            u32 head = 0u;
            u32 links = 0u;

            if ((node_count == NDS_FX_NODES) || (depth == NDS_FX_DEPTH))
            {
                return NDS_FX_DECLINED;
            }
            node_count++;
            node->dobj = dobj;
            node->depth = (u8)depth;
            node->items = 0u;
            if ((dobj->dv != NULL) &&
                (ndsRendererAdapterStageDObjDrawable(dobj, tree->kind) != FALSE) &&
                (ndsFxVanishes(dobj) == FALSE))
            {
                if ((tree->kind == NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_TREE_DLLINKS) ||
                    (tree->kind == NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_DLLINKS))
                {
                    link = dobj->dl_link;
                    links = (link != NULL) ? GC_COMMON_MAX_DLLINKS : 0u;
                }
                else
                {
                    dl = dobj->dl;
                    head = (tree->kind == NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_DLHEAD1) ? 1u : 0u;
                    links = 1u;
                }
            }
            for (; links != 0u; links--)
            {
                const NDSEntryPart *part;
                u32 othermode_l;
                u32 known;

                if (link != NULL)
                {
                    if (link->list_id == (s32)NDS_RENDERER_STAGE_DL_HEADS)
                    {
                        break;
                    }
                    head = (u32)link->list_id;
                    dl = (head < NDS_RENDERER_STAGE_DL_HEADS) ? link->dl : NULL;
                    link++;
                }
                if (dl == NULL)
                {
                    continue;
                }
                part = ndsRendererEntryPartFind(dl, &known);
                if (part == NULL)
                {
                    const NDSListRecord *record;
                    u32 key[2];

                    record = (ndsFxListKey(dobj, dl, head, tree->geometry_mode,
                                           state, key) != FALSE) ?
                        ndsRendererListRecordFind(key) : NULL;
                    if (record != NULL)
                    {
                        if (item_count == NDS_FX_ITEMS)
                        {
                            return NDS_FX_DECLINED;
                        }
                        items[item_count].part = NULL;
                        items[item_count].record = record;
                        items[item_count].variant = (u8)ndsFxListAlpha(dobj);
                        state = record->state;
                        item_count++;
                        node->items++;
                        tree->triangles += record->triangle_count;
                        continue;
                    }
                    if ((known != FALSE) ||
                        (dobj->parent_gobj->id == nGCCommonKindItem) ||
                        (dobj->parent_gobj->id == nGCCommonKindGroundDisplay))
                    {
                        return NDS_FX_DECLINED; /* its owner draws or records it */
                    }
                }
                othermode_l = ndsFxOtherMode(dobj->parent_gobj, head);
                if ((part == NULL) || (part->owner_kind != dobj->parent_gobj->id) ||
                    (part->geometry_mode != tree->geometry_mode) ||
                    (((part->othermode_l ^ othermode_l) & part->othermode_in) != 0u))
                {
                    tree->unknown_dobj = dobj;
                    tree->unknown_dl = dl;
                    tree->unknown_head = head;
                    return NDS_FX_UNKNOWN;
                }
                if (part->group_count == 0u)
                {
                    continue;   /* it only loads state */
                }
                if (((part->joint & NDS_ENTRY_PART_JOINT_TAKES) != 0u) &&
                    ((item_count == 0u) || (items[item_count - 1u].part == NULL) ||
                     ((items[item_count - 1u].part->joint &
                       NDS_ENTRY_PART_JOINT_GIVES) == 0u) ||
                     ((u32)items[item_count - 1u].part->root_index + 1u !=
                      part->root_index)))
                {
                    return NDS_FX_DECLINED; /* the list it shares corners with is hidden */
                }
                if ((item_count == NDS_FX_ITEMS) ||
                    (material_count + part->material_count > NDS_FX_MATERIALS))
                {
                    return NDS_FX_DECLINED;
                }
                items[item_count].variant = (u8)tree->variant;
                if ((ndsFxMaterials(dobj, part, &materials[material_count],
                                    &items[item_count].variant) == FALSE) ||
                    (((part->flags & NDS_ENTRY_PART_LIT) != 0u) &&
                     (ndsFxLightValid() == FALSE)))
                {
                    return NDS_FX_DECLINED;
                }
                draw.materials = &materials[material_count];
                draw.variant = items[item_count].variant;
                if (ndsRendererEntryPartReady(part, &draw) == FALSE)
                {
                    return NDS_FX_DECLINED;
                }
                items[item_count].part = part;
                items[item_count].material = (u8)material_count;
                item_count++;
                node->items++;
                material_count += part->material_count;
                tree->triangles += part->triangle_count;
            }
            if (dobj->child != NULL)
            {
                dobj = dobj->child;
                depth++;
                continue;
            }
        }
        while ((dobj->sib_next == NULL) && (depth != 0u))
        {
            dobj = dobj->parent;
            depth--;
        }
        if ((dobj->sib_next == NULL) || ((depth == 0u) && (tree->base != NULL)))
        {
            break;
        }
        dobj = dobj->sib_next;
    }
    if (item_count == 0u)
    {
        return NDS_FX_DREW;
    }
    camera = ndsFxCamera(tree->cobj);
    /* A world is made for a node that draws, or that one below it needs: a
     * bit a depth, from the last node back. */
    for (i = node_count; i-- != 0u; )
    {
        const u32 bit = 1u << nodes[i].depth;

        if ((nodes[i].items != 0u) || ((below & (bit << 1)) != 0u))
        {
            below = (below & (bit - 1u)) | bit;
        }
        else
        {
            below &= bit | (bit - 1u);
            nodes[i].dobj = NULL;
        }
    }

    ndsRendererEntryPartsBegin();
    if ((item_count == NDS_ENTRY_STILL_ROOTS) && (items[0].part != NULL) &&
        (items[0].part->joint != 0u))
    {
        ndsFxStillTree(items, &draw);
    }
    for (i = 0u; i < node_count; i++)
    {
        const NDSRendererMatrix20p12 *parent;
        NDSRendererMatrix20p12 *place;
        NDSRendererMatrix20p12 local;
        DObj *owner;
        u32 parts;
        u32 recalc;
        u32 n;

        dobj = nodes[i].dobj;
        if (dobj == NULL)
        {
            continue;
        }
        if (camera == NULL)
        {
            /* Not the battle's own camera: each node by the general way. */
            if (nodes[i].items == 0u)
            {
                continue;
            }
            ndsRendererAdapterPrepareInitialMatrices(
                dobj, tree->cobj, &world[0], &draw.projection, &local,
                &draw.modelview);
            if (draw.modelview == NULL)
            {
                draw.modelview = &sNdsFxIdentity;
            }
            for (n = nodes[i].items; n != 0u; n--, item++)
            {
                ndsFxDrawItem(item, materials, &draw);
            }
            continue;
        }
        depth = nodes[i].depth;
        place = &world[depth];
        parent = (depth != 0u) ? &world[depth - 1u] : tree->base;
        owner = ndsRendererAdapterMatrixDObj(dobj);
        parts = (owner == dobj) ? ndsRendererAdapterDirectParts(dobj) : 0u;
        /* The links ndsRendererAdapterComposeDObjWorld multiplies, and
         * gGCScaleX as each leaves it. */
        sNdsRendererAdapterMvpRecalcScaleX = (depth != 0u) ? scale_x[depth - 1u] :
            tree->base_scale_x;
        if (parts == 0u)
        {
            if (parent != NULL)
            {
                *place = *parent;
            }
            else
            {
                ndsRendererAdapterMtxIdentity20p12(place);
            }
        }
        else
        {
            NDSRendererMatrix20p12 *const to = (parent != NULL) ? &local : place;

            if (parts != NDS_DIRECT_WORLD_NOT)
            {
                ndsDObjLocalBuild(&dobj->translate.vec.f.x, &dobj->rotate.vec.f.x,
                                  &dobj->scale.vec.f.x, parts, to->m);
            }
            else
            {
                (void)ndsRendererAdapterBuildDObjLocalMatrix(dobj, to);
            }
            if (parent != NULL)
            {
                ndsRendererMtxMulAffine20p12(&local, parent, place);
            }
        }
        scale_x[depth] = sNdsRendererAdapterMvpRecalcScaleX;
        if (nodes[i].items == 0u)
        {
            continue;
        }
        draw.projection = &camera->projection;
        draw.modelview = place;
        recalc = ndsRendererAdapterDirectMvpRecalcKind(owner);
        if (recalc != 0u)
        {
            /* A billboard replaces the product's rows: it goes out whole. */
            local = *place;
            draw.modelview = &local;
            ndsRendererAdapterApplyMvpRecalc(
                owner, recalc, tree->cobj,
                (NDSRendererMatrix20p12 *)&camera->projection, &draw.projection,
                &local, &draw.modelview, ndsRendererAdapterSharedMvpCamera(tree->cobj));
        }
        for (n = nodes[i].items; n != 0u; n--, item++)
        {
            ndsFxDrawItem(item, materials, &draw);
        }
    }
    ndsRendererEntryPartsEnd();
    tree->combines = draw.combines;
    return NDS_FX_DREW;
}

static sb32 ndsFxTreeDraw(NDSFxTree *tree)
{
    u32 learned;

    for (learned = 0u; learned <= NDS_FX_LEARN_MAX; learned++)
    {
        const u32 answer =
            ndsDtcmHotStackRun(ndsRendererAdapterFxTreeOnHotStack, tree);

        if (answer == NDS_FX_DREW)
        {
            gNdsStageGCDrawAllLoopHardwareTriangleCount += tree->triangles;
            gNdsStageGCDrawAllLoopHardwareZBufferTriangleCount += tree->triangles;
            return TRUE;
        }
        /* A lit part cannot be made before a fighter has set the light. */
        if ((answer == NDS_FX_DECLINED) || (ndsFxLightValid() == FALSE) ||
            (ndsRendererAdapterEntryPartLearn(
                 tree->unknown_dobj, tree->unknown_dl,
                 ndsFxOtherMode(tree->unknown_dobj->parent_gobj, tree->unknown_head),
                 tree->geometry_mode) == NULL))
        {
            return FALSE;
        }
    }
    return FALSE;
}

/* A whole tree by the short way: FALSE with nothing drawn when it has none. */
static sb32 ndsRendererAdapterFxTree(DObj *root, u32 kind, GObj *camera_gobj,
                                     u32 initial_geometry_mode)
{
    /* The records' polygon numbers count on from tree to tree: the DS draws no
     * translucent pixel over one of the same number. */
    static u32 combines;
    NDSFxTree tree;
    sb32 drew;

    tree.variant = 0u;
    if (sNdsRendererAdapterEffectSubmitActive != FALSE)
    {
        (void)ndsEFManagerImpactWaveVariant(root->parent_gobj, &tree.variant);
    }
    tree.base = NULL;
    tree.base_scale_x = 1.0F;
    tree.combines = combines;
    tree.root = root;
    tree.cobj = (camera_gobj != NULL) ? CObjGetStruct(camera_gobj) :
        ((gGCCurrentCamera != NULL) ? CObjGetStruct(gGCCurrentCamera) : NULL);
    tree.kind = kind;
    tree.geometry_mode = initial_geometry_mode;
    drew = ndsFxTreeDraw(&tree);
    combines = tree.combines;
    return drew;
}

#if NDS_STAGE_SECTOR
/* A tree on its way into the picture: a list of it is learned in each frame, 8K ticks, and
 * last the words that stay are written, 24K. All of that was the first picture's that it
 * was in, 150K. (At the match's load it would be lost again, with the entrances of the
 * added fighters: ndsRendererEntryPartsState.) */
NDS_COLD static void ndsRendererAdapterFxTreeAhead(DObj *root, u32 kind,
                                                   u32 geometry_mode)
{
    static u32 ready;
    DObj *dobj;

    if (ready == ndsRendererEntryPartsState())
    {
        return;
    }
    for (dobj = root; dobj != NULL;
         dobj = lbCommonGetTreeDObjNextFromRoot(dobj, root))
    {
        if ((dobj->dv != NULL) &&
            (ndsRendererAdapterFxLearnAhead(dobj, kind, geometry_mode) != FALSE))
        {
            return;
        }
    }
    ready = ndsRendererEntryPartsState();
}
#endif

#if NDS_1P_GAME
/* The platforms of a board (Board the Platforms): each a subtree of its
 * layer's tree, most of them under one parent, whose world stays for the next. */
typedef struct NDSFxPlatforms
{
    const DObj *parent;
    f32 scale_x;
    u32 combines;               /* of the layer's props so far */
    NDSRendererMatrix20p12 world;
} NDSFxPlatforms;

static sb32 ndsRendererAdapterFxPlatform(NDSFxPlatforms *platforms, DObj *root,
                                         GObj *camera_gobj,
                                         u32 initial_geometry_mode)
{
    NDSFxTree tree;
    sb32 drew;

    if ((root->parent == NULL) || (root->parent == DOBJ_PARENT_NULL) ||
        (camera_gobj == NULL))
    {
        return FALSE;
    }
    if (platforms->parent != root->parent)
    {
        platforms->parent = NULL;
        sNdsRendererAdapterMvpRecalcScaleX = 1.0F;
        if (ndsRendererAdapterBuildDObjWorldMatrix(root->parent,
                                                   &platforms->world) == FALSE)
        {
            return FALSE;
        }
        platforms->scale_x = sNdsRendererAdapterMvpRecalcScaleX;
        platforms->parent = root->parent;
    }
    tree.variant = 0u;
    tree.base = &platforms->world;
    tree.base_scale_x = platforms->scale_x;
    tree.combines = platforms->combines;
    tree.root = root;
    tree.cobj = CObjGetStruct(camera_gobj);
    tree.kind = NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_TREE_DLLINKS;
    tree.geometry_mode = initial_geometry_mode;
    drew = ndsFxTreeDraw(&tree);
    platforms->combines = tree.combines;
    return drew;
}
#endif

typedef struct NDSFxPartCall
{
    DObj *dobj;
    CObj *cobj;
    const NDSEntryPart *part;
} NDSFxPartCall;

static unsigned int ndsRendererAdapterEntryPartOnHotStack(void *arg)
{
    const NDSFxPartCall *const call = arg;
    NDSEntryPartMaterial materials[NDS_ENTRY_PART_MATERIALS];
    NDSRendererMatrix20p12 projection;
    NDSRendererMatrix20p12 modelview;
    NDSEntryPartDraw draw;
    u8 variant = 0u;

    if ((ndsFxMaterials(call->dobj, call->part, materials, &variant) == FALSE) ||
        (((call->part->flags & NDS_ENTRY_PART_LIT) != 0u) &&
         (ndsFxLightValid() == FALSE)))
    {
        return FALSE;
    }
    ndsFxSeeds(&draw, call->dobj->parent_gobj);
    draw.materials = materials;
    draw.variant = variant;
    if (ndsRendererEntryPartReady(call->part, &draw) == FALSE)
    {
        return FALSE;
    }
    ndsRendererAdapterPrepareInitialMatrices(
        call->dobj, call->cobj, &projection, &draw.projection, &modelview,
        &draw.modelview);
    if (draw.modelview == NULL)
    {
        return FALSE;
    }
    ndsRendererEntryPartsBegin();
    ndsRendererEntryPartDraw(call->part, &draw);
    ndsRendererEntryPartsEnd();
    return TRUE;
}

/* One list of a weapon, an item or a tree that has others beside it: FALSE
 * when it has no short way. */
static sb32 ndsRendererAdapterTryEntryPart(DObj *dobj, const Gfx *dl,
                                           GObj *camera_gobj,
                                           u32 initial_geometry_mode)
{
    const GObj *const owner = dobj->parent_gobj;
    const u32 othermode_l = ndsFxOtherMode(owner, sNdsRendererAdapterEffectSubmitHead);
    NDSFxPartCall call;
    u32 known;

    call.part = ndsRendererEntryPartFind(dl, &known);
    if ((call.part == NULL) && (known != FALSE))
    {
        return FALSE;
    }
    if ((owner == NULL) ||
        ((owner->id != nGCCommonKindEffect) && (owner->id != nGCCommonKindWeapon) &&
         (owner->id != nGCCommonKindItem)))
    {
        return FALSE;
    }
    if ((call.part == NULL) ||
        (((call.part->othermode_l ^ othermode_l) & call.part->othermode_in) != 0u) ||
        (call.part->geometry_mode != initial_geometry_mode) ||
        (call.part->owner_kind != owner->id))
    {
        if (ndsFxLightValid() == FALSE)
        {
            return FALSE;
        }
        call.part = ndsRendererAdapterEntryPartLearn(dobj, dl, othermode_l,
                                                     initial_geometry_mode);
        if (call.part == NULL)
        {
            return FALSE;
        }
    }
    if (call.part->group_count == 0u)
    {
        return TRUE;
    }
    if (call.part->joint != 0u)
    {
        return FALSE;           /* the executor keeps the matrices of both */
    }
    call.dobj = dobj;
    call.cobj = (camera_gobj != NULL) ? CObjGetStruct(camera_gobj) :
        ((gGCCurrentCamera != NULL) ? CObjGetStruct(gGCCurrentCamera) : NULL);
    if (ndsDtcmHotStackRun(ndsRendererAdapterEntryPartOnHotStack, &call) == FALSE)
    {
        return FALSE;
    }
    gNdsStageGCDrawAllLoopHardwareTriangleCount += call.part->triangle_count;
    gNdsStageGCDrawAllLoopHardwareZBufferTriangleCount += call.part->triangle_count;
    return TRUE;
}

/* A root of the packet that a fighter wears or holds (a copied power's hat or
 * sword), at its joint's matrices: FALSE when it has no short way. No list in
 * memory stands for it, but its asset and offset do, as an odd address. */
static sb32 ndsRendererAdapterTrySidecarPart(
    u32 owner_asset_id, u32 root_offset,
    const NDSRendererMatrix20p12 *projection,
    const NDSRendererMatrix20p12 *modelview)
{
    const void *const name =
        (const void *)(uintptr_t)((owner_asset_id << 16) | root_offset | 1u);
    const NDSEntryPart *part;
    NDSEntryPartDraw draw;
    u32 known;

    if ((root_offset > 0xffffu) || (ndsFxLightValid() == FALSE))
    {
        return FALSE;
    }
    part = ndsRendererEntryPartFind(name, &known);
    if (known == FALSE)
    {
        NDSEntryPartSource source;

        memset(&source, 0, sizeof(source));
        source.geometry_mode = NDS_RENDERER_GEOM_RESET_MODE;
        source.light_dir_valid = 1u;
        source.owner_kind = nGCCommonKindFighter;
        part = ndsRendererEntryPartMake(name, owner_asset_id, root_offset, &source);
    }
    if (part == NULL)
    {
        return FALSE;
    }
    ndsFxSeeds(&draw, NULL);
    draw.projection = projection;
    draw.modelview = modelview;
    draw.materials = NULL;
    draw.variant = 0u;
    if (ndsRendererEntryPartReady(part, &draw) == FALSE)
    {
        return FALSE;
    }
    ndsRendererEntryPartsBegin();
    ndsRendererEntryPartDraw(part, &draw);
    ndsRendererEntryPartsEnd();
    gNdsStageGCDrawAllLoopHardwareTriangleCount += part->triangle_count;
    gNdsStageGCDrawAllLoopHardwareZBufferTriangleCount += part->triangle_count;
    return TRUE;
}
