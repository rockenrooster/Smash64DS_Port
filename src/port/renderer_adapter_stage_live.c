/* Renderer adapter, a stage's live half: the words of its GX program (format
 * 11, scripts/stages/compile_nds_stage_gx.py) that change in a battle -- each
 * segment's camera, the billboards' facing, and the world of a DObj that
 * moved. Everything else was written when the battle loaded the program. A
 * slice of reloc_backend_renderer_dl.c, before renderer_adapter_stage_packet.c.
 *
 * WHAT CAN MOVE is the source's own rule. A layer's DObj with no animation has
 * its matrices marked (XObj unk05 = 1, grDisplayDObjSetNoAnimXObj), and
 * gcPrepDObjMatrix builds a marked matrix once and draws with it for good. So
 * a DObj is watched when one of its matrices is unmarked, when it carries a
 * joint script (whose SetFlags hides and shows it), or when its parent is
 * watched; every other world is a constant of the battle.
 *
 * Each frame a watched DObj's translate, rotate and scale are compared with
 * the ones its world was built from. Worlds are the source's 16.16 cells
 * (syMatrixTraRotRpyRSca's integer products), which are at once the program's
 * matrix words: it wants them times 16, in 20.12.
 *
 * THE GROUND ACTORS the program carries (compile_nds_stage_gx.py, ACTORS) are
 * watched the same way: Yoshi's Island's three clouds, Congo Jungle's barrel
 * and Mushroom Kingdom's two Piranha Plants.
 *
 * THE FLOWS (Dream Land's ponds) are two layers of one run that move over each
 * other. Where the source's material script has them stands in the program, by
 * the frame that the material is at.
 *
 * WHAT TURNS (Mushroom Kingdom's Koopas, Planet Zebes' lamps) is a run whose
 * picture or palette its material changes: a frame looks at the material and
 * writes two texture words when it has. */

#include <nds/nds_arm_fixed.h>
#include <nds/nds_stage_gx.h>

#if NDS_STAGE_SECTOR
extern DObj *ndsGRSectorPlatformDObj(void);
#endif
#if NDS_STAGE_YOSTER
extern void *ndsGRYosterCloudGObj(u32 index);
#endif
#if NDS_STAGE_JUNGLE
extern void *ndsGRJungleTaruCannGObj(void);
#endif
#if NDS_STAGE_INISHIE
extern void *ndsGRInishiePakkunGObj(u32 index);
#endif
#define NDS_STAGE_LIVE_HAS_ACTORS (NDS_STAGE_YOSTER || NDS_STAGE_JUNGLE || NDS_STAGE_INISHIE)
extern void gmCameraDefaultProcDisplay(GObj *camera_gobj);
static sb32 ndsRendererAdapterStageDObjHiddenInTree(const DObj *dobj);
static sb32 ndsRendererAdapterNativeStageTransformFlags(const DObj *dobj, u16 *out_flags);

#define NDS_STAGE_LIVE_NONE 0xffu
/* The engine's unit is 256 source units. */
#define NDS_STAGE_LIVE_UNIT_SHIFT 8u
/* Kinds of a DObj's matrix, from the transform flags the topology walk
 * admits (ndsRendererAdapterNativeStageTransformFlags). */
#define NDS_STAGE_LIVE_TRA 0u           /* translation only */
#define NDS_STAGE_LIVE_TRA_ROT 1u
#define NDS_STAGE_LIVE_TRA_ROT_SCA 2u
#define NDS_STAGE_LIVE_EYE 3u           /* kind 40 + RotRpyR: faces the eye */
#define NDS_STAGE_LIVE_YAW 4u           /* Tra + kind 48: turns about Y only */
#define NDS_STAGE_LIVE_SCREEN 5u        /* Tra + kind 46, or 0x46 which has no
                                         * scale, or 44 which has no turn
                                         * (objdef.h names it RecalcRotRpyRSca):
                                         * faces the screen */
#define NDS_STAGE_LIVE_KIND_EYE 40u     /* objdisplay.c case 40 */
#define NDS_STAGE_LIVE_HIDE_FLAGS (DOBJ_FLAG_HIDDEN | DOBJ_FLAG_NOTEXTURE)
#define NDS_STAGE_SEGMENT_BLOOM_BIT(gobj) \
    (1u << (((u32)(uintptr_t)(gobj) >> 3) & 31u))

typedef u32 __attribute__((may_alias)) NDSStageLiveBits;

typedef struct NDSStageLiveWorld
{
    s32 cells[12];              /* three basis rows, Q16; the translation in
                                 * source units, Q12 */
} NDSStageLiveWorld;

/* A watched DObj, what every frame reads of it: two to a cache line, since
 * the lines are the cost. The nine TRS words are kept as two marks. */
typedef struct NDSStageLiveRow
{
    DObj *dobj;
    u32 place;                  /* the mark of its translation ... */
    u32 turn;                   /* ... and of its rotation and scale */
    u8 parent;                  /* its parent's node, or NONE */
    u8 flags;                   /* DObj flags (HIDE_FLAGS) last seen */
    u8 always;                  /* 2: it turns with the camera */
    u8 pad;
} NDSStageLiveRow;

/* The rows of one GObj. Scripts and the ground's own code move a stage part,
 * nothing else does: with every script at its end the rows stand until one is
 * attached to anything (gNdsAnimAttachCount), and no frame reads them. */
typedef struct NDSStageLiveGroup
{
    u8 count;                   /* its rows, in a run */
    u8 quiet;
    u8 driven;                  /* the ground's code moves it, or the camera */
    u8 pad;
} NDSStageLiveGroup;
#define NDS_STAGE_LIVE_GROUPS 16u

/* A watched DObj's world, or the unwatched parent's of one: a row's node is
 * its index past the parents. */
typedef struct NDSStageLiveNode
{
    NDSStageLiveWorld world;
    u8 kind;
    u8 first_binding;           /* a DLLink DObj owns one a link */
    u8 binding_count;
    u8 board;                   /* its first binding's billboard, or NONE */
    u8 steady;                  /* its basis is the identity for good */
    u8 pad[3];
} NDSStageLiveNode;

/* A billboard's binding: its world rows are this 2 x 2 (and depth) scale in
 * the camera's directions, Q16 x the binding's scale. */
typedef struct NDSStageLiveBoard
{
    u32 *words;                 /* its MTX_MULT_4x3 */
    s32 right_x, up_x;          /* the model's X row along right and up */
    s32 right_y, up_y;          /* its Y row */
    s32 back_z;                 /* its Z row along back */
    u32 yaw;                    /* kind 48, else 46 */
} NDSStageLiveBoard;

/* A ground actor's drawable: its polygon alpha is its material's live
 * primitive alpha (the clouds' Solid and Evaporate scripts); a plant's is
 * opaque and its image its MObj's current one. */
typedef struct NDSStageLiveActor
{
    const DObj *dobj;
    u32 *polygon;               /* its POLYGON_ATTR word, the texture's behind */
    u32 shown;                  /* the alpha that word holds, 0: hidden */
    u32 hidden;                 /* by a DObj flag */
    s32 image;                  /* the MObj image its texture words hold */
} NDSStageLiveActor;
#define NDS_STAGE_LIVE_ACTOR_GOBJS 3u
#define NDS_STAGE_LIVE_ACTOR_DRAWS 9u
#define NDS_STAGE_LIVE_ACTOR_DOBJS 21u
#define NDS_STAGE_LIVE_NODES (NDS_RENDERER_ADAPTER_STAGE_DOBJ_COUNT + NDS_STAGE_LIVE_ACTOR_DOBJS)

typedef struct NDSStageLive
{
    NDSStageLiveRow *rows;
    NDSStageLiveNode *nodes;
    NDSStageLiveBoard *boards;
    NDSStageLiveActor *actors;
    NDSStageGxTurn *turns;      /* their words stand behind them */
    const CObj *cobj;
    const u16 *sines;           /* ndsFtrLeanSinTable */
    u32 row_count, first_watched, board_count, actor_count, turn_count;
    NDSStageLiveGroup groups[NDS_STAGE_LIVE_GROUPS];
    u32 group_count;
    u32 attached;               /* gNdsAnimAttachCount as last seen */
    u32 round;                  /* which quiet GObj is read all the same */
    u32 actor_opaque;           /* the actors' POLYGON_ATTR at full alpha */
    u32 actor_images;           /* the images they have, 1 for an animated one */
    NDSStageGxActorFace actor_faces[NDS_STAGE_GX_ACTOR_FACES];
    NDSStageGxActorAsset actor_asset;
    GObj *actor_gobjs[NDS_STAGE_LIVE_ACTOR_GOBJS];
    u32 rolled;                 /* the boards' constant cells were rewritten */
    u32 segments;               /* the segments it draws; 0: not armed */
    u32 drawing;                /* ... and drives this frame */
    u32 undrawn;                /* ... and has yet to send */
    u32 generation;             /* the heap and the DObj tree it was armed */
    u32 topology;               /* for (an attempt that failed stands too) */
    u8 early[NDS_RENDERER_ADAPTER_STAGE_SEGMENT_COUNT];
    u32 early_count;            /* the segments up to link 6, in order */
} NDSStageLive;
static NDSStageLive sNdsStageLive;
/* Set around the scene's texture preparation: no program before the first
 * frame that draws (ndsRendererAdapterWarmNativeStageOwner). */
static u32 sNdsStageLiveWarming;
/* Moved worlds and armed programs: the live path's engagement. */
volatile u32 gNdsStageLiveMoves;
volatile u32 gNdsStageLiveArms;
#if NDS_TICK_HUD
/* Quiet rows found moved: something else than a script or a known ground
 * moved them (lab, 0 on every stage). */
volatile u32 gNdsStageLiveStirred;
#endif
extern volatile u32 gNdsAnimAttachCount;

static u32 ndsStageLiveKind(const DObj *dobj)
{
    if (dobj->xobjs_num == 2u)
    {
        if (dobj->xobjs[0]->kind == NDS_STAGE_LIVE_KIND_EYE)
        {
            return NDS_STAGE_LIVE_EYE;
        }
        switch (dobj->xobjs[1]->kind)
        {
        case nGCMatrixKind48: return NDS_STAGE_LIVE_YAW;
        case nGCMatrixKindRecalcRotRpyRSca:
        case nGCMatrixKind46:
        case NDS_RENDERER_ADAPTER_MVP_RECALC_Z_0X46_KIND: return NDS_STAGE_LIVE_SCREEN;
        default: return NDS_STAGE_LIVE_TRA_ROT_SCA;
        }
    }
    switch (dobj->xobjs[0]->kind)
    {
    case nGCMatrixKindTra: return NDS_STAGE_LIVE_TRA;
    case nGCMatrixKindTraRotRpyR: return NDS_STAGE_LIVE_TRA_ROT;
    default: return NDS_STAGE_LIVE_TRA_ROT_SCA;
    }
}

/* An angle's sine and cosine, Q15, off the source's table. */
static void __attribute__((noinline, target("arm")))
ndsStageLiveSinCos(const f32 *angle, s32 *sine, s32 *cosine)
{
    ndsArmSinCos(sNdsStageLive.sines, ndsArmAngleIndex(ndsArmBits(*angle)), FALSE, sine, cosine);
}

/* A coordinate in Q12, to the nearest. */
NDS_ARM_FIXED_INLINE s32 ndsStageLiveQ12(f32 value)
{
    return (ndsArmFixed(ndsArmBits(value), NDS_ARM_BIAS(13u)) + 1) >> 1;
}

/* world = local x parent, in place, from row `first` on (3: a world whose
 * basis stands). */
static void __attribute__((noinline, target("arm")))
ndsStageLiveCompose(NDSStageLiveWorld *world, const NDSStageLiveWorld *parent, u32 first)
{
    const s32 *b = parent->cells;
    s32 *row = &world->cells[first * 3u];
    u32 i;

    for (i = first; i < 4u; i++, row += 3)
    {
        const s32 x = row[0];
        const s32 y = row[1];
        const s32 z = row[2];
        const s64 half = 1 << 15;

        row[0] = (s32)((((s64)x * b[0]) + ((s64)y * b[3]) + ((s64)z * b[6]) + half) >> 16);
        row[1] = (s32)((((s64)x * b[1]) + ((s64)y * b[4]) + ((s64)z * b[7]) + half) >> 16);
        row[2] = (s32)((((s64)x * b[2]) + ((s64)y * b[5]) + ((s64)z * b[8]) + half) >> 16);
    }
    world->cells[9] += parent->cells[9];
    world->cells[10] += parent->cells[10];
    world->cells[11] += parent->cells[11];
}

#if NDS_STAGE_JUNGLE
/* Kind 40 (func_80010918): Z runs from the DObj to the eye and X stays level;
 * the DObj's own rotation, already in the cells, comes before it. */
NDS_COLD static void ndsStageLiveFaceEye(NDSStageLiveWorld *world)
{
    const Vec3f *eye = &sNdsStageLive.cobj->vec.eye;
    const s64 dx = (s64)world->cells[9] - ndsF32ToFixed(eye->x, 12u);
    const s64 dy = (s64)world->cells[10] - ndsF32ToFixed(eye->y, 12u);
    const s64 dz = (s64)world->cells[11] - ndsF32ToFixed(eye->z, 12u);
    const u64 across = (u64)((dx * dx) + (dz * dz));
    const s64 level = (s64)ndsHwMathSqrt64Fast(across);
    const s64 distance = (s64)ndsHwMathSqrt64Fast(across + (u64)(dy * dy));
    NDSStageLiveWorld facing;
    s32 x;
    s32 y;
    s32 z;
    s32 up;

    if (level == 0)
    {
        return;                 /* the source's identity */
    }
    x = (s32)ndsHwMathDivideFast(dx << 16, level);
    z = (s32)ndsHwMathDivideFast(dz << 16, level);
    y = (s32)ndsHwMathDivideFast(dy << 16, distance);
    up = (s32)ndsHwMathDivideFast(level << 16, distance);
    facing.cells[0] = -z;
    facing.cells[1] = 0;
    facing.cells[2] = x;
    facing.cells[3] = -(s32)(((s64)y * x) >> 16);
    facing.cells[4] = up;
    facing.cells[5] = -(s32)(((s64)y * z) >> 16);
    facing.cells[6] = -(s32)(((s64)up * x) >> 16);
    facing.cells[7] = -y;
    facing.cells[8] = -(s32)(((s64)up * z) >> 16);
    facing.cells[9] = world->cells[9];
    facing.cells[10] = world->cells[10];
    facing.cells[11] = world->cells[11];
    world->cells[9] = world->cells[10] = world->cells[11] = 0;
    ndsStageLiveCompose(world, &facing, 0u);
}
#endif

/* The DObj's own matrix: syMatrixTraRotRpyRSca's and syMatrixTraRotRpyR's
 * integer cells before they are split into an N64 Mtx. A billboard's is its
 * translation (its rows are the camera's). Without `basis` the translation
 * alone. */
static void __attribute__((noinline, target("arm")))
ndsStageLiveLocal(const DObj *dobj, u32 kind, NDSStageLiveWorld *out, u32 basis)
{
    s32 sinr, cosr, sinp, cosp, siny, cosy;
    s32 *row = out->cells;
    u32 i;

    out->cells[9] = ndsStageLiveQ12(dobj->translate.vec.f.x);
    out->cells[10] = ndsStageLiveQ12(dobj->translate.vec.f.y);
    out->cells[11] = ndsStageLiveQ12(dobj->translate.vec.f.z);
    if (basis == 0u)
    {
        return;
    }
    if ((kind == NDS_STAGE_LIVE_TRA) || (kind >= NDS_STAGE_LIVE_YAW))
    {
        for (i = 0u; i < 9u; i++)
        {
            out->cells[i] = ((i & 3u) == 0u) ? (1 << 16) : 0;
        }
        return;
    }
    ndsStageLiveSinCos(&dobj->rotate.vec.f.x, &sinr, &cosr);
    ndsStageLiveSinCos(&dobj->rotate.vec.f.y, &sinp, &cosp);
    ndsStageLiveSinCos(&dobj->rotate.vec.f.z, &siny, &cosy);
    out->cells[0] = (cosp * cosy) >> 14;
    out->cells[1] = (cosp * siny) >> 14;
    out->cells[2] = -sinp * 2;
    out->cells[3] = ((((sinr * sinp) >> 15) * cosy) >> 14) - ((cosr * siny) >> 14);
    out->cells[4] = ((((sinr * sinp) >> 15) * siny) >> 14) + ((cosr * cosy) >> 14);
    out->cells[5] = (sinr * cosp) >> 14;
    out->cells[6] = ((((cosr * sinp) >> 15) * cosy) >> 14) + ((sinr * siny) >> 14);
    out->cells[7] = ((((cosr * sinp) >> 15) * siny) >> 14) - ((sinr * cosy) >> 14);
    out->cells[8] = (cosr * cosp) >> 14;
#if NDS_STAGE_JUNGLE
    if (kind == NDS_STAGE_LIVE_EYE)
    {
        ndsStageLiveFaceEye(out);
        return;
    }
#endif
    if (kind == NDS_STAGE_LIVE_TRA_ROT)
    {
        return;
    }
    /* The source's row scales: 8.8, truncated. */
    for (i = 0u; i < 3u; i++, row += 3)
    {
        const s32 scale = ndsArmFixed(ndsArmBits((&dobj->scale.vec.f.x)[i]), NDS_ARM_BIAS(8u));

        if (scale != (1 << 8))
        {
            row[0] = (s32)(((s64)row[0] * scale) >> 8);
            row[1] = (s32)(((s64)row[1] * scale) >> 8);
            row[2] = (s32)(((s64)row[2] * scale) >> 8);
        }
    }
}

/* A DObj's world through its whole chain (the load; a frame composes with
 * the parent node's). */
NDS_COLD static void ndsStageLiveChainWorld(const DObj *dobj, NDSStageLiveWorld *world)
{
    const DObj *parent;

    ndsStageLiveLocal(dobj, ndsStageLiveKind(dobj), world, 1u);
    for (parent = dobj->parent; (parent != NULL) && (parent != DOBJ_PARENT_NULL);
         parent = parent->parent)
    {
        NDSStageLiveWorld local;

        ndsStageLiveLocal(parent, ndsStageLiveKind(parent), &local, 1u);
        ndsStageLiveCompose(world, &local, 0u);
    }
}

static void __attribute__((noinline, target("arm")))
ndsStageLiveWriteWorld(u32 binding, const NDSStageLiveWorld *world, u32 turned)
{
    const NDSStageGxBinding *row = &gNdsStageGxProgram.bindings[binding];
    u32 *words = &gNdsStageGxProgram.words[row->world_word];
    const s32 scale = row->scale;
    u32 i;

    for (i = (turned != 0u) ? 0u : 9u; i < 9u; i++)
    {
        words[i] = (u32)(world->cells[i] * scale);
    }
    for (; i < 12u; i++)
    {
        words[i] = (u32)((world->cells[i] + (1 << 7)) >> NDS_STAGE_LIVE_UNIT_SHIFT);
    }
}

/* A billboard's own part. gGCScaleX reaches it as the product of its
 * ancestors' X scales (objdisplay.c:574-670) and scales both its axes. */
static void ndsStageLiveBoardScale(NDSStageLiveBoard *board, DObj *dobj, u32 kind,
                                   u32 binding)
{
    const s64 scale = gNdsStageGxProgram.bindings[binding].scale;
    f32 parent_scale = 1.0F;
    s32 sx;
    s32 sy;
    s32 sinz = 0;
    s32 cosz = 1 << 15;

    (void)ndsRendererAdapterMvpParentScaleX(dobj, &parent_scale);
    sx = ndsF32ToFixed(parent_scale * dobj->scale.vec.f.x, 16u);
    sy = ndsF32ToFixed(parent_scale * dobj->scale.vec.f.y, 16u);
    if (dobj->xobjs[1]->kind == NDS_RENDERER_ADAPTER_MVP_RECALC_Z_0X46_KIND)
    {
        sx = sy = 1 << 16;
    }
    board->words = &gNdsStageGxProgram.words[gNdsStageGxProgram.bindings[binding].world_word];
    board->yaw = (kind == NDS_STAGE_LIVE_YAW) ? 1u : 0u;
    if ((kind == NDS_STAGE_LIVE_SCREEN) &&
        (dobj->xobjs[1]->kind != nGCMatrixKindRecalcRotRpyRSca))
    {
        ndsStageLiveSinCos(&dobj->rotate.vec.f.z, &sinz, &cosz);
    }
    board->right_x = (s32)(((sx * scale) * cosz) >> 15);
    board->up_x = (s32)(((sy * scale) * sinz) >> 15);
    board->right_y = -(s32)(((sx * scale) * sinz) >> 15);
    board->up_y = (s32)(((sy * scale) * cosz) >> 15);
    board->back_z = (s32)(sx * scale);
}

/* Every binding's visibility from the live tree (a watched DObj's flags
 * changed, or the program was just loaded). */
NDS_COLD static void ndsStageLiveApplyHidden(
    const NDSRendererAdapterNativeStageWorkspace *workspace)
{
#if NDS_STAGE_SECTOR
    /* Owner (r58): the Sector Z wing-platform collision proxy is not drawn
     * (ndsGRSectorPlatformDObj). */
    const DObj *proxy = ndsGRSectorPlatformDObj();
#else
    const DObj *proxy = NULL;
#endif
    u32 i;

    for (i = 0u; i < workspace->binding_count; i++)
    {
        const DObj *dobj = workspace->binding_dobjs[i];

        ndsStageGxSetBindingHidden(i,
            (((dobj->flags & DOBJ_FLAG_NOTEXTURE) != 0u) || (dobj == proxy) ||
             (ndsRendererAdapterStageDObjHiddenInTree(dobj) != FALSE)) ? TRUE : FALSE);
    }
    for (i = 0u; i < sNdsStageLive.actor_count; i++)
    {
        const DObj *dobj = sNdsStageLive.actors[i].dobj;

        sNdsStageLive.actors[i].hidden =
            (((dobj->flags & DOBJ_FLAG_NOTEXTURE) != 0u) ||
             (ndsRendererAdapterStageDObjHiddenInTree(dobj) != FALSE)) ? TRUE : FALSE;
    }
}

/* Three TRS words folded into a mark. One word that changes always changes
 * it (an odd multiplier); several at once pass unseen one time in 2^32, and
 * the next change shows them. */
static inline __attribute__((always_inline)) u32
ndsStageLiveMark(const f32 *vector, u32 mark)
{
    const NDSStageLiveBits *bits = (const NDSStageLiveBits *)vector;

    mark = (mark + bits[0]) * 0x9e3779b1u;
    mark = (mark + bits[1]) * 0x9e3779b1u;
    return (mark + bits[2]) * 0x9e3779b1u;
}

static inline __attribute__((always_inline)) u32
ndsStageLiveTurnMark(const DObj *dobj)
{
    return ndsStageLiveMark(&dobj->scale.vec.f.x, ndsStageLiveMark(&dobj->rotate.vec.f.x, 0u));
}

/* The DObj (or its parent) moved: its world, and the words of what hangs on
 * it. A basis no turn or stretch reached stands. */
static void __attribute__((noinline, target("arm")))
ndsStageLiveMoveNode(u32 index, DObj *dobj, u32 parent_index, u32 turned)
{
    NDSStageLiveNode *node = &sNdsStageLive.nodes[index];
    const NDSStageLiveNode *const parent = (parent_index != NDS_STAGE_LIVE_NONE) ?
        &sNdsStageLive.nodes[parent_index] : NULL;
    u32 i;

    ndsStageLiveLocal(dobj, node->kind, &node->world, turned);
    if (parent != NULL)
    {
        /* Under an upright parent the translations only add. */
        ndsStageLiveCompose(&node->world, &parent->world,
                            (turned != 0u) ? 0u : ((parent->steady != 0u) ? 4u : 3u));
    }
    NDS_DIAG(gNdsStageLiveMoves++);
    for (i = 0u; i < node->binding_count; i++)
    {
        const u32 binding = (u32)node->first_binding + i;
        const u32 board_index = node->board;

        if ((board_index != NDS_STAGE_LIVE_NONE) && (turned != 0u))
        {
            NDSStageLiveBoard *board = &sNdsStageLive.boards[board_index + i];

            /* A plant's first blow turns it over and makes its second matrix
             * 0x46 (itPakkunAppearProcDamage). */
            node->kind = (u8)ndsStageLiveKind(dobj);
            ndsStageLiveBoardScale(board, dobj, node->kind, binding);
            board->words[4] = (u32)board->up_y;
        }
        ndsStageLiveWriteWorld(binding, &node->world,
                               (board_index != NDS_STAGE_LIVE_NONE) ? 0u : turned);
    }
}

/* What a frame finds out about the rows, by node: a bit each, 1 moved and 2
 * turned; bit 255 (NONE) never set. */
typedef struct NDSStageLiveChange
{
    u32 changed[2][8];
    u32 flags;                  /* the DObj flags that changed */
} NDSStageLiveChange;

/* One GObj's watched DObjs, parents before children: -> any changed. */
static inline __attribute__((always_inline, target("arm"))) u32
ndsStageLiveWatchRows(NDSStageLiveRow *row, u32 count, u32 node, NDSStageLiveChange *seen)
{
    const NDSStageLiveRow *const end = row + count;
    u32 any = 0u;

    for (; row != end; row++, node++)
    {
        DObj *const dobj = row->dobj;
        const u32 place = ndsStageLiveMark(&dobj->translate.vec.f.x, 0u);
        const u32 turn = ndsStageLiveTurnMark(dobj);
        const u32 flags = dobj->flags & NDS_STAGE_LIVE_HIDE_FLAGS;
        const u32 parent = row->parent;
        const u32 word = parent >> 5;
        u32 change = row->always;

        change |= (place != row->place) ? 1u : 0u;
        change |= (turn != row->turn) ? 2u : 0u;
        change |= (seen->changed[0][word] >> (parent & 31u)) & 1u;
        change |= ((seen->changed[1][word] >> (parent & 31u)) & 1u) << 1;
        any |= change;
        if (flags != row->flags)
        {
            any = 1u;
            seen->flags |= flags ^ row->flags;
            row->flags = (u8)flags;
        }
        if (change != 0u)
        {
            row->place = place;
            row->turn = turn;
            seen->changed[0][node >> 5] |= 1u << (node & 31u);
            seen->changed[1][node >> 5] |= (change >> 1) << (node & 31u);
            ndsStageLiveMoveNode(node, dobj, parent, change >> 1);
        }
    }
    return any;
}

/* No script runs on any of a GObj's rows. */
static sb32 __attribute__((noinline))
ndsStageLiveScriptsEnded(const NDSStageLiveRow *row, u32 count)
{
    for (; count != 0u; row++, count--)
    {
        if (!NDS_FCMP_EQ_C(row->dobj->anim_wait, AOBJ_ANIM_NULL))
        {
            return FALSE;
        }
    }
    return TRUE;
}

/* The watched DObjs that may have moved: -> the DObj flags that changed. One
 * quiet GObj is read every eighth frame all the same: had something else moved
 * it, it shows within a round and is read every frame from then on. */
static u32 __attribute__((noinline, target("arm")))
ndsStageLiveWatch(void)
{
    NDSStageLiveRow *row = sNdsStageLive.rows;
    NDSStageLiveChange seen = { { { 0u } }, 0u };
    u32 node = sNdsStageLive.first_watched;
    const u32 attached = gNdsAnimAttachCount;
    const u32 woken = attached ^ sNdsStageLive.attached;
    const u32 round = sNdsStageLive.round;
    u32 i;

    sNdsStageLive.attached = attached;
    sNdsStageLive.round = (round < sNdsStageLive.group_count * 8u) ? round + 1u : 0u;
    for (i = 0u; i < sNdsStageLive.group_count; i++)
    {
        NDSStageLiveGroup *const group = &sNdsStageLive.groups[i];
        const u32 count = group->count;
        const u32 quiet = (woken == 0u) ? group->quiet : 0u;

        if ((quiet == 0u) || (round == i * 8u))
        {
            const u32 any = ndsStageLiveWatchRows(row, count, node, &seen);

            if ((quiet != 0u) && (any != 0u))
            {
                group->driven = 1u;
#if NDS_TICK_HUD
                gNdsStageLiveStirred++;
#endif
            }
            group->quiet = ((any == 0u) && (group->driven == 0u) &&
                            (ndsStageLiveScriptsEnded(row, count) != FALSE)) ? 1u : 0u;
        }
        row += count;
        node += count;
    }
    return seen.flags;
}

/* The billboards. Kind 48's rows are the camera's right, the world's Y and
 * their horizontal normal (ndsRendererAdapterMvpMod1Q's look-at turns about X
 * alone, so undoing the camera's own turn leaves the yaw); kind 46's are the
 * camera's three axes. `look` is world to camera, Q12: its columns are those
 * axes. */
static void __attribute__((noinline, target("arm")))
ndsStageLiveFaceBoards(const NDSRendererMatrix20p12 *look)
{
    const NDSStageLiveBoard *board = sNdsStageLive.boards;
    const NDSStageLiveBoard *const end = board + sNdsStageLive.board_count;
    const s32 rx = look->m[0][0];
    const s32 rz = look->m[2][0];

    for (; board != end; board++)
    {
        u32 *words = board->words;
        u32 i;

        if (board->yaw != 0u)
        {
            const s32 c = (s32)(((s64)board->right_x * rx) >> 12);
            const s32 s = (s32)(((s64)board->right_x * rz) >> 12);

            words[0] = (u32)c;
            words[2] = (u32)s;
            words[6] = (u32)-s;
            words[8] = (u32)c;
            continue;
        }
        for (i = 0u; i < 3u; i++)
        {
            const s32 right = look->m[i][0];
            const s32 up = look->m[i][1];

            words[i] = (u32)(s32)((((s64)board->right_x * right) + ((s64)board->up_x * up)) >> 12);
            words[3u + i] = (u32)(s32)((((s64)board->right_y * right) + ((s64)board->up_y * up)) >> 12);
            words[6u + i] = (u32)(s32)(((s64)board->back_z * look->m[i][2]) >> 12);
        }
    }
}

/* A camera with roll (no battle camera has one: gmcamera.c leaves up at Y),
 * and the frame after it: kind 48's rows in full, L1 and L2 the source's
 * pitch cosines. */
NDS_COLD static void ndsStageLiveFaceBoardsRolled(CObj *cobj, const NDSRendererMatrix20p12 *look)
{
    NDSRendererAdapterMvpMod1Q mod1;
    u32 b;
    u32 i;

    ndsRendererAdapterMvpMod1Q(cobj, &mod1);
    for (b = 0u; b < sNdsStageLive.board_count; b++)
    {
        const NDSStageLiveBoard *board = &sNdsStageLive.boards[b];

        for (i = 0u; (board->yaw != 0u) && (i < 3u); i++)
        {
            const s64 up = look->m[i][1];
            const s64 back = look->m[i][2];
            s32 y = (s32)(((mod1.l2_q30 * up) + (mod1.l1_q30 * back)) >> 30);
            s32 z = (s32)(((mod1.l2_q30 * back) - (mod1.l1_q30 * up)) >> 30);

            if (sNdsStageLive.rolled == 0u)
            {
                y = (i == 1u) ? (1 << 12) : 0;
                z = (i == 1u) ? 0 : ((i == 0u) ? -look->m[2][0] : look->m[0][0]);
            }
            board->words[i] = (u32)(s32)(((s64)board->right_x * look->m[i][0]) >> 12);
            board->words[3u + i] = (u32)(s32)(((s64)board->up_y * y) >> 12);
            board->words[6u + i] = (u32)(s32)(((s64)board->back_z * z) >> 12);
        }
    }
}

/* Sixteen words in two bursts. The cache never holds the program's words, and
 * alone each store pays the bus its way in. */
static inline __attribute__((always_inline, target("arm"))) void
ndsStageLivePut16(u32 *to, const NDSRendererMatrix20p12 *from)
{
#if defined(__arm__)
    __asm__ volatile("ldmia %1!, {r4-r11}\n\tstmia %0!, {r4-r11}\n\t"
                     "ldmia %1, {r4-r11}\n\tstmia %0, {r4-r11}"
                     : "+r"(to), "+r"(from) : :
                     "r4", "r5", "r6", "r7", "r8", "r9", "r10", "r11", "memory");
#else
    memcpy(to, from, sizeof(*from));
#endif
}

/* The flows' shifts and the second layers' opacity, between two keys. */
static void __attribute__((noinline, target("arm")))
ndsStageLiveFlow(const NDSRendererAdapterNativeStageWorkspace *workspace)
{
    const NDSStageGxFlow *flow = gNdsStageGxProgram.flows;
    const NDSStageGxFlow *const end = flow + gNdsStageGxProgram.flow_count;
    u32 *const words = gNdsStageGxProgram.words;

    for (; flow != end; flow++)
    {
        const NDSStageGxFlowKey *key = &gNdsStageGxProgram.flow_keys[flow->first_key];
        u32 frame = (u32)(s32)workspace->material_mobjs[flow->material]->anim_frame;
        s32 cover;
        s32 part;
        u32 layer;

        if (flow->second == NDS_STAGE_GX_NO_WORD)
        {
            continue;
        }
        frame = (frame < flow->period) ? frame : 0u;
        key += frame / NDS_STAGE_GX_FLOW_STEP;
        part = (s32)(frame % NDS_STAGE_GX_FLOW_STEP);
        for (layer = 0u; layer < 2u; layer++)
        {
            u32 *const shift = &words[flow->shift[layer]];

            /* 1/16 texels in the matrix's 20.12. */
            shift[0] = (u32)((key[0].s[layer] * (s32)NDS_STAGE_GX_FLOW_STEP +
                              (key[1].s[layer] - key[0].s[layer]) * part) *
                             (4096 / (s32)NDS_STAGE_GX_FLOW_STEP));
            shift[1] = (u32)((key[0].t[layer] * (s32)NDS_STAGE_GX_FLOW_STEP +
                              (key[1].t[layer] - key[0].t[layer]) * part) *
                             (4096 / (s32)NDS_STAGE_GX_FLOW_STEP));
        }
        cover = key[0].cover +
            (((key[1].cover - key[0].cover) * part) / (s32)NDS_STAGE_GX_FLOW_STEP);
        words[flow->second] = flow->polygon | ((u32)((cover + 128) >> 8) << 16);
    }
}

/* What has turned since the last frame: its run's texture words. */
static void __attribute__((noinline, target("arm")))
ndsStageLiveTurn(void)
{
    NDSStageGxTurn *turn = sNdsStageLive.turns;
    const NDSStageGxTurn *const end = turn + sNdsStageLive.turn_count;

    for (; turn != end; turn++)
    {
        const u32 now = *turn->watch;
        u32 index = now;

        if (now == turn->seen)
        {
            continue;
        }
        turn->seen = (u16)now;
        if (turn->kind == NDS_STAGE_GX_TURN_PALETTE)
        {
            /* A small number: the upper half of its float holds all of it. */
            index = (now < 0x3f80u) ? 0u :
                (((now & 0x7fu) | 0x80u) >> (0x86u - (now >> 7)));
        }
        if (index < turn->count)
        {
            turn->words[0] = turn->shown[index].texture;
            turn->words[1] = turn->shown[index].palette;
        }
    }
}

/* The rows of what turns, for the words the program holds now. */
NDS_COLD static void ndsStageLiveTakeTurns(
    const NDSRendererAdapterNativeStageWorkspace *workspace)
{
    u32 shown;
    const u32 room = ndsStageGxTurnCount(&shown);
    u32 i;

    sNdsStageLive.turn_count = ndsStageGxTurns(
        sNdsStageLive.turns,
        (NDSStageGxTurnWords *)(void *)(sNdsStageLive.turns + room));
    for (i = 0u; i < sNdsStageLive.turn_count; i++)
    {
        NDSStageGxTurn *const turn = &sNdsStageLive.turns[i];
        const MObj *const mobj = workspace->material_mobjs[turn->material];

        turn->watch = (turn->kind == NDS_STAGE_GX_TURN_PALETTE) ?
            (const u16 *)(const void *)&mobj->palette_id + 1 :
            &mobj->texture_id_curr;
    }
}

/* Each segment's camera: view x projection in hardware units (its last row
 * over 256), a painter's with no z column. */
static void __attribute__((noinline, target("arm")))
ndsStageLiveWriteCamera(const NDSRendererMatrix20p12 *camera)
{
    const NDSStageGxSegment *segment = gNdsStageGxProgram.segments;
    u32 mask = sNdsStageLive.segments;
    NDSRendererMatrix20p12 cells[2];        /* a painter's second */
    u32 i;

    for (i = 0u; i < 16u; i++)
    {
        const s32 cell = camera->m[i >> 2][i & 3u];
        const s32 unit = (i < 12u) ? cell : ((cell + (1 << 7)) >> NDS_STAGE_LIVE_UNIT_SHIFT);

        cells[0].m[i >> 2][i & 3u] = unit;
        cells[1].m[i >> 2][i & 3u] = ((i & 3u) == 2u) ? 0 : unit;
    }
    for (; mask != 0u; mask >>= 1u, segment++)
    {
        if ((mask & 1u) != 0u)
        {
            ndsStageLivePut16(&gNdsStageGxProgram.words[segment->camera_word],
                              &cells[(segment->depth_word != NDS_STAGE_GX_NO_WORD) ? 1u : 0u]);
        }
    }
}

#if NDS_STAGE_INISHIE
/* A plant opens and shuts its mouth with its MObj's image (itpakkun.c's
 * matanim joints). */
NDS_COLD static void ndsStageLiveShowPlant(NDSStageLiveActor *actor)
{
    const MObj *const mobj = actor->dobj->mobj;
    const void *image = ndsRendererAdapterReadPointerEntry(mobj->sub.sprites, (s32)mobj->texture_id_curr);
    u32 i;

    actor->image = (s32)mobj->texture_id_curr;
    for (i = 0u; i < sNdsStageLive.actor_images; i++)
    {
        if (sNdsStageLive.actor_faces[i].image == image)
        {
            actor->polygon[1] = sNdsStageLive.actor_faces[i].texture;
            actor->polygon[2] = sNdsStageLive.actor_faces[i].palette;
        }
    }
}
#endif

#if NDS_STAGE_LIVE_HAS_ACTORS
/* The actors' polygon words: alpha 0 is a wireframe to the engine, so a puff
 * that has none shows neither face, and keeps its place in the list. */
static void ndsStageLiveShowActors(void)
{
    NDSStageLiveActor *actor = sNdsStageLive.actors;
    const NDSStageLiveActor *const end = actor + sNdsStageLive.actor_count;

    for (; actor != end; actor++)
    {
        const MObj *mobj = actor->dobj->mobj;
        u32 alpha = (actor->hidden != 0u) ? 0u :
            ((mobj != NULL) ? ((u32)mobj->sub.primcolor.s.a >> 3) : 31u);

#if NDS_STAGE_INISHIE
        if (sNdsStageLive.actor_images > 1u)
        {
            alpha = (actor->hidden != 0u) ? 0u : 31u;
            if ((s32)mobj->texture_id_curr != actor->image)
            {
                ndsStageLiveShowPlant(actor);
            }
        }
#endif
        if (alpha != actor->shown)
        {
            actor->shown = alpha;
            *actor->polygon = (alpha != 0u) ?
                ((sNdsStageLive.actor_opaque & ~(31u << 16)) | (alpha << 16)) :
                (sNdsStageLive.actor_opaque & ~(3u << 6));
        }
    }
}

/* The actors' material words, at the load and whenever another owner took
 * their texture's place. With no texture they are not the program's to draw. */
NDS_COLD static void ndsStageLiveActorMaterial(void)
{
    const u32 first = ndsRendererAdapterNativeStageActiveSegmentCount();
    const u32 wanted = ((1u << gNdsStageGxProgram.actor_segments) - 1u) << first;
    u32 *polygons[NDS_STAGE_LIVE_ACTOR_DRAWS];
    u32 i;

    sNdsStageLive.actor_images = 0u;
    if ((sNdsStageLive.actor_count != 0u) && (gNdsStageGxProgram.actor_segments != 0u) &&
        ((gNdsStageGxProgram.segment_mask & wanted) == wanted))
    {
        sNdsStageLive.actor_images = ndsStageGxActorMaterial(
            sNdsStageLive.actor_count, &sNdsStageLive.actor_asset, polygons,
            &sNdsStageLive.actor_opaque, sNdsStageLive.actor_faces);
    }
    if (sNdsStageLive.actor_images == 0u)
    {
        sNdsStageLive.actor_count = 0u;
        return;
    }
    for (i = 0u; i < sNdsStageLive.actor_count; i++)
    {
        sNdsStageLive.actors[i].polygon = polygons[i];
        sNdsStageLive.actors[i].shown = 0xffffffffu;
        sNdsStageLive.actors[i].image = -1;
    }
}
#endif

/* The segments the display hook matches: the packet's, which a topology walk
 * leaves, and the actors' GObjs behind them; and, in the program's order,
 * those the battle camera draws first (links 4 and 6, gmcamera.c:1065-1075). */
NDS_COLD static void ndsStageLivePublish(NDSRendererAdapterNativeStageWorkspace *workspace)
{
    const NDSStageGxSegment *rows = gNdsStageGxProgram.segments;
    u32 i;
    u32 j;

    sNdsStageLive.early_count = 0u;
#if NDS_STAGE_LIVE_HAS_ACTORS
    for (i = 0u; i < NDS_STAGE_LIVE_ACTOR_GOBJS; i++)
    {
        const u32 slot = ndsRendererAdapterNativeStageActiveSegmentCount() + i;
        GObj *gobj = (sNdsStageLive.actor_count != 0u) ? sNdsStageLive.actor_gobjs[i] : NULL;

        if (slot < NDS_RENDERER_ADAPTER_STAGE_SEGMENT_COUNT)
        {
            workspace->segments[slot] = gobj;
            workspace->steady_segment_roots[slot] = (gobj != NULL) ? DObjGetStruct(gobj) : NULL;
            workspace->segment_bloom |= (gobj != NULL) ? NDS_STAGE_SEGMENT_BLOOM_BIT(gobj) : 0u;
        }
    }
#endif
#if NDS_1P_GAME
    /* A platform board's pads draw behind their own layer
     * (ndsStageGCDrawAllLoopSubmitForeignSubtrees): no layer overtakes them. */
    if ((gSCManagerBattleState != NULL) &&
        (ndsGrBonusClass(gSCManagerBattleState->gkind) == 2u))
    {
        return;
    }
#endif
    for (i = 0u; i < NDS_RENDERER_ADAPTER_STAGE_SEGMENT_COUNT; i++)
    {
        const GObj *gobj = workspace->segments[i];

        if ((((sNdsStageLive.segments >> i) & 1u) == 0u) || (gobj == NULL) || (gobj->dl_link_id > 6u))
        {
            continue;
        }
        for (j = sNdsStageLive.early_count++;
             (j != 0u) && (rows[sNdsStageLive.early[j - 1u]].first_word > rows[i].first_word); j--)
        {
            sNdsStageLive.early[j] = sNdsStageLive.early[j - 1u];
        }
        sNdsStageLive.early[j] = (u8)i;
    }
}

/* The program stands and nothing it was built from has changed. */
static inline sb32 ndsStageLiveReady(const NDSRendererAdapterNativeStageWorkspace *workspace)
{
    return ((sNdsStageLive.segments != 0u) && (workspace->topology_valid != FALSE) &&
            (workspace->steady_admission_generation != 0u) &&
            (workspace->steady_admission_generation == sNdsRelocStageAssetMutation) &&
            (gNdsStageGxProgram.segment_mask == sNdsStageLive.segments) &&
            (gNdsStageGxProgram.texture_serial == gNdsStageTextureSerial)) ? TRUE : FALSE;
}

/* The segment's display GObj came up: it draws once a frame. */
static inline void ndsStageLiveCommit(u32 segment_index)
{
    const u32 bit = 1u << segment_index;

    if ((sNdsStageLive.undrawn & bit) != 0u)
    {
        sNdsStageLive.undrawn &= ~bit;
        ndsStageGxCommit(segment_index);
    }
}

/* A frame of the live stage: FALSE, with nothing drawn, for a camera it
 * cannot follow (any but the battle's 0x4C). */
static sb32 ndsStageLiveFrame(NDSRendererAdapterNativeStageWorkspace *workspace,
                              const GObj *camera_gobj, CObj *cobj)
{
    const NDSRendererAdapterCameraCacheEntry *camera = ndsRendererAdapterFrameCameraEntry(cobj);
    const NDSRendererMatrix20p12 *look;
    u32 rolled;
    u32 i;

    if ((camera == NULL) || (camera->particle.valid == FALSE))
    {
        return FALSE;
    }
    look = &camera->particle.modelview;
    sNdsStageLive.cobj = cobj;
    gNdsStageGxInFrame = 1u;
    sNdsStageLive.drawing = sNdsStageLive.segments;
    sNdsStageLive.undrawn = sNdsStageLive.segments;
    ndsStageLiveWriteCamera(&camera->projection);
    if (ndsStageLiveWatch() != 0u)
    {
        ndsStageLiveApplyHidden(workspace);
    }
#if NDS_STAGE_LIVE_HAS_ACTORS
    if (sNdsStageLive.actor_count != 0u)
    {
        if (ndsStageGxActorTextureStands() == FALSE)
        {
            ndsStageLiveActorMaterial();
            ndsStageLivePublish(workspace);
        }
        ndsStageLiveShowActors();
    }
#endif
    ndsStageLiveFaceBoards(look);
    if (gNdsStageGxProgram.flow_count != 0u)
    {
        ndsStageLiveFlow(workspace);
    }
    ndsStageLiveTurn();
    rolled = (look->m[1][0] != 0) ? 1u : 0u;
    if ((rolled | sNdsStageLive.rolled) != 0u)
    {
        sNdsStageLive.rolled = rolled;
        ndsStageLiveFaceBoardsRolled(cobj, look);
    }
    /* Links 1 and 2 are all the battle camera draws before the stage's
     * background (gmcamera.c:1057). With nothing on them the stage is the
     * frame's first geometry, and the engine starts on it now instead of
     * holding up the fighters behind it. */
    if ((gGCCommonDLLinks[1] == NULL) && (gGCCommonDLLinks[2] == NULL) &&
        (camera_gobj->proc_display == gmCameraDefaultProcDisplay) &&
        ((camera_gobj->flags & GOBJ_FLAG_HIDDEN) == 0u))
    {
        for (i = 0u; i < sNdsStageLive.early_count; i++)
        {
            const u32 segment = sNdsStageLive.early[i];

            if ((workspace->segments[segment]->flags & GOBJ_FLAG_HIDDEN) == 0u)
            {
                ndsStageLiveCommit(segment);
            }
        }
        ndsStageGxKick();
    }
    return TRUE;
}

static void ndsStageLiveEndFrame(void)
{
    ndsStageGxKick();
    sNdsStageLive.drawing = 0u;
    gNdsStageGxInFrame = 0u;
}

static sb32 ndsStageLiveWatched(const DObj *dobj)
{
    u32 i;

    if (dobj->anim_joint.event32 != NULL)
    {
        return TRUE;
    }
    for (i = 0u; i < dobj->xobjs_num; i++)
    {
        if (dobj->xobjs[i]->unk05 == 0u)
        {
            return TRUE;
        }
    }
    return FALSE;
}

/* What the nodes are made from: the packet's tree, then the actors', a DObj
 * each in preorder. */
typedef struct NDSStageLiveSource
{
    DObj *dobj;
    u8 parent;                  /* its parent's index here, or NONE */
    u8 watched;
    u8 draws;                   /* it, or something under it, has a binding */
    u8 node;
} NDSStageLiveSource;

#if NDS_STAGE_LIVE_HAS_ACTORS
/* The stages with ground actors: how many GObjs, the drawables of each, and
 * the list one draws, by its file and offset. */
static const struct
{
    u8 gkind, gobjs, draws, asset;
    u16 list;
} kNdsStageLiveActors[] = {
    { (u8)nGRKindYoster, 3u, 3u, 154u, 0x580u },
    { (u8)nGRKindJungle, 1u, 1u, 158u, 0xa08u },
    { (u8)nGRKindInishie, 2u, 1u, 155u, 0xb40u }
};
#define NDS_STAGE_LIVE_PLANT_PALETTE_ASSET 107u
#define NDS_STAGE_LIVE_PLANT_PALETTE 0x3620u

static GObj *ndsStageLiveActorGObj(u32 gkind, u32 index)
{
    GObj *gobj = NULL;

#if NDS_STAGE_YOSTER
    if (gkind == (u32)nGRKindYoster)
    {
        gobj = (GObj *)ndsGRYosterCloudGObj(index);
    }
#endif
#if NDS_STAGE_JUNGLE
    if (gkind == (u32)nGRKindJungle)
    {
        gobj = (GObj *)ndsGRJungleTaruCannGObj();
    }
#endif
#if NDS_STAGE_INISHIE
    if (gkind == (u32)nGRKindInishie)
    {
        gobj = (GObj *)ndsGRInishiePakkunGObj(index);
        return ((gobj != NULL) && (gobj->id == nGCCommonKindItem) && (DObjGetStruct(gobj) != NULL) &&
                (DObjGetStruct(gobj)->mobj != NULL) && (DObjGetStruct(gobj)->mobj->next == NULL) &&
                (ndsRendererAdapterMaterialFlags(DObjGetStruct(gobj)->mobj) == MOBJ_FLAG_ALPHA)) ?
            gobj : NULL;
    }
#endif
    return (ndsStageGCDrawAllLoopNdlGroundKind(gobj) != NDS_NDL_KIND_COUNT) ? gobj : NULL;
}

/* The stage's ground actors as the program expects them: their GObjs, their
 * trees behind the packet's sources, a drawable's list where the actor's own
 * renderer wants it. The DObjs found, 0 for no actors; the drawables in
 * `draws`. */
NDS_COLD static u32 ndsStageLiveFindActors(NDSStageLiveSource *sources, u32 first,
                                           DObj *draws[NDS_STAGE_LIVE_ACTOR_DRAWS])
{
    const u32 gkind = (gSCManagerBattleState != NULL) ? (u32)gSCManagerBattleState->gkind : 0xffu;
    const NDSRelocLoadedFile *file = NULL;
    u32 found = first;
    u32 drawn = 0u;
    u32 at = 0u;
    u32 g;

    while ((at < ARRAY_COUNT(kNdsStageLiveActors)) && (kNdsStageLiveActors[at].gkind != gkind))
    {
        at++;
    }
    if (at == ARRAY_COUNT(kNdsStageLiveActors))
    {
        return 0u;
    }
    for (g = 0u; g < kNdsStageLiveActors[at].gobjs; g++)
    {
        GObj *gobj = ndsStageLiveActorGObj(gkind, g);
        DObj *dobj;
        u32 parent = NDS_STAGE_LIVE_NONE;

        if (gobj == NULL)
        {
            return 0u;
        }
        sNdsStageLive.actor_gobjs[g] = gobj;
        for (dobj = DObjGetStruct(gobj); dobj != NULL; )
        {
            NDSStageLiveSource *source = &sources[found];
            u16 flags;

            if ((found - first >= NDS_STAGE_LIVE_ACTOR_DOBJS) ||
                ((ndsRendererAdapterNativeStageTransformFlags(dobj, &flags) == FALSE) &&
                 ((dobj->xobjs_num != 2u) || (dobj->xobjs[0]->kind != NDS_STAGE_LIVE_KIND_EYE) ||
                  (dobj->xobjs[1]->kind != nGCMatrixKindRotRpyR))))
            {
                return 0u;
            }
            source->dobj = dobj;
            source->parent = (u8)parent;
            source->watched = 1u;
            source->draws = (dobj->dv != NULL) ? 1u : 0u;
            if (dobj->dv != NULL)
            {
                file = ndsRelocFindLoadedFileContaining(dobj->dv, sizeof(Gfx));
                if ((drawn == NDS_STAGE_LIVE_ACTOR_DRAWS) || (file == NULL) ||
                    (file->asset_id != kNdsStageLiveActors[at].asset) ||
                    (dobj->dv != (void *)((u8 *)file->data + kNdsStageLiveActors[at].list)) ||
                    ((gkind == (u32)nGRKindYoster) && (dobj->mobj == NULL)))
                {
                    return 0u;
                }
                draws[drawn++] = dobj;
            }
            if (dobj->child != NULL)
            {
                parent = found++;
                dobj = dobj->child;
                continue;
            }
            found++;
            while ((dobj != NULL) && (dobj->sib_next == NULL))
            {
                dobj = ((dobj->parent != NULL) && (dobj->parent != DOBJ_PARENT_NULL)) ?
                    dobj->parent : NULL;
                parent = (parent != NDS_STAGE_LIVE_NONE) ? sources[parent].parent : parent;
            }
            dobj = (dobj != NULL) ? dobj->sib_next : NULL;
        }
    }
    if (drawn != (u32)kNdsStageLiveActors[at].gobjs * kNdsStageLiveActors[at].draws)
    {
        return 0u;
    }
    sNdsStageLive.actor_asset.data = file->data;
    sNdsStageLive.actor_asset.bytes = file->data_size;
    sNdsStageLive.actor_asset.palette = NULL;
    if (gkind == (u32)nGRKindInishie)
    {
        const NDSRelocLoadedFile *palette =
            ndsRelocFindLoadedFileByAsset(NDS_STAGE_LIVE_PLANT_PALETTE_ASSET);

        if ((palette != NULL) && (palette->data_size >= NDS_STAGE_LIVE_PLANT_PALETTE + 32u))
        {
            sNdsStageLive.actor_asset.palette = (const u8 *)palette->data + NDS_STAGE_LIVE_PLANT_PALETTE;
        }
    }
    return found - first;
}
#endif

/* A binding's first words, and its place on the node that moves it. */
NDS_COLD static void ndsStageLiveBind(u32 binding, DObj *dobj)
{
    const u32 kind = ndsStageLiveKind(dobj);
    NDSStageLiveNode *node = NULL;
    NDSStageLiveWorld world;
    u32 i;

    if (gNdsStageGxProgram.bindings[binding].world_word == NDS_STAGE_GX_NO_WORD)
    {
        return;
    }
    for (i = 0u; i < sNdsStageLive.row_count; i++)
    {
        if (sNdsStageLive.rows[i].dobj == dobj)
        {
            node = &sNdsStageLive.nodes[sNdsStageLive.first_watched + i];
            node->first_binding = (node->binding_count == 0u) ? (u8)binding : node->first_binding;
            node->binding_count++;
            break;
        }
    }
    ndsStageLiveChainWorld(dobj, &world);
    ndsStageLiveWriteWorld(binding, &world, 1u);
    if (kind >= NDS_STAGE_LIVE_YAW)
    {
        NDSStageLiveBoard *board = &sNdsStageLive.boards[sNdsStageLive.board_count];
        u32 *words;

        ndsStageLiveBoardScale(board, dobj, kind, binding);
        /* The cells of a yaw billboard no camera changes. */
        words = board->words;
        words[1] = words[3] = words[5] = words[7] = 0u;
        words[4] = (u32)board->up_y;
        if ((node != NULL) && (node->board == NDS_STAGE_LIVE_NONE))
        {
            node->board = (u8)sNdsStageLive.board_count;
        }
        sNdsStageLive.board_count++;
    }
}

static sb32 ndsStageLiveUpright(const NDSStageLiveWorld *world)
{
    u32 i;

    for (i = 0u; i < 9u; i++)
    {
        if (world->cells[i] != (((i & 3u) == 0u) ? (1 << 16) : 0))
        {
            return FALSE;
        }
    }
    return TRUE;
}

/* The ground's own code may move what hangs on this GObj: one it made itself,
 * except on Dream Land, whose Whispy and flowers have only scripts, and one
 * with a collision line's DObj (mpCollisionSetYakumonoPosID). */
NDS_COLD static sb32 ndsStageLiveDriven(const DObj *dobj)
{
    u32 i;

    if (gSCManagerBattleState->gkind != nGRKindPupupu)
    {
        for (i = 0u; (i < ARRAY_COUNT(gGRCommonLayerGObjs)) &&
                     (gGRCommonLayerGObjs[i] != dobj->parent_gobj); i++)
        {
        }
        if (i == ARRAY_COUNT(gGRCommonLayerGObjs))
        {
            return TRUE;
        }
    }
    for (i = 0u; (gMPCollisionYakumonoDObjs != NULL) && (i < (u32)gMPCollisionYakumonosNum); i++)
    {
        if (gMPCollisionYakumonoDObjs->dobjs[i] == dobj)
        {
            return TRUE;
        }
    }
    return FALSE;
}

/* Puts the row about to be added into its GObj's group, a run of rows. Past
 * the last there is one for all the rest, read every frame. */
NDS_COLD static void ndsStageLiveGroupFor(const DObj *dobj, u32 always)
{
    const u32 rows = sNdsStageLive.row_count;
    NDSStageLiveGroup *group;

    if ((rows == 0u) || ((sNdsStageLive.rows[rows - 1u].dobj->parent_gobj != dobj->parent_gobj) &&
                         (sNdsStageLive.group_count < NDS_STAGE_LIVE_GROUPS)))
    {
        memset(&sNdsStageLive.groups[sNdsStageLive.group_count++], 0, sizeof(NDSStageLiveGroup));
    }
    group = &sNdsStageLive.groups[sNdsStageLive.group_count - 1u];
    group->count++;
    group->driven |= ((always != 0u) || (sNdsStageLive.group_count == NDS_STAGE_LIVE_GROUPS) ||
                      (ndsStageLiveDriven(dobj) != FALSE)) ? 1u : 0u;
}

/* Loads the stage's program for a DObj tree just admitted and prepared, and
 * writes every world once. */
NDS_COLD static void ndsStageLiveArm(NDSRendererAdapterNativeStageWorkspace *workspace)
{
    NDSStageLiveSource sources[NDS_STAGE_LIVE_NODES];
    DObj *draws[NDS_STAGE_LIVE_ACTOR_DRAWS];
    u32 count = workspace->dobj_count;
    u32 parents = 0u;
    u32 rows = 0u;
    u32 boards = 0u;
    u32 actors = 0u;
    u32 shown = 0u;
    const u32 turns = ndsStageGxTurnCount(&shown);
    u32 pass;
    u32 i;
    void *storage = NULL;

    sNdsStageLive.sines = ndsFtrLeanSinTable();
    sNdsStageLive.segments = 0u;
    sNdsStageLive.row_count = 0u;
    sNdsStageLive.group_count = 0u;
    sNdsStageLive.board_count = 0u;
    sNdsStageLive.actor_count = 0u;
    sNdsStageLive.rolled = 0u;
    for (i = 0u; i < count; i++)
    {
        const u32 parent = workspace->live_dobjs[i].parent_index;

        sources[i].dobj = workspace->dobjs[i];
        sources[i].parent = (parent < i) ? (u8)parent : NDS_STAGE_LIVE_NONE;
        sources[i].watched = ((ndsStageLiveWatched(workspace->dobjs[i]) != FALSE) ||
                              ((parent < i) && (sources[parent].watched != 0u))) ? 1u : 0u;
        sources[i].draws = 0u;
    }
    for (i = 0u; i < workspace->binding_count; i++)
    {
        u32 n;

        for (n = 0u; n < count; n++)
        {
            sources[n].draws |= (sources[n].dobj == workspace->binding_dobjs[i]) ? 1u : 0u;
        }
        boards += (ndsStageLiveKind(workspace->binding_dobjs[i]) >= NDS_STAGE_LIVE_YAW) ? 1u : 0u;
    }
#if NDS_STAGE_LIVE_HAS_ACTORS
    {
        const u32 found = ndsStageLiveFindActors(sources, count, draws);

        for (i = count; i < count + found; i++)
        {
            actors += sources[i].draws;
            boards += ((sources[i].draws != 0u) &&
                       (ndsStageLiveKind(sources[i].dobj) >= NDS_STAGE_LIVE_YAW)) ? 1u : 0u;
        }
        count += found;
    }
#endif
    /* Only what a binding hangs on needs a world: children before parents,
     * then the unwatched parents of the watched. */
    for (i = count; i-- != 0u; )
    {
        const u32 parent = sources[i].parent;

        sources[i].node = NDS_STAGE_LIVE_NONE;
        sources[i].watched &= sources[i].draws;
        rows += sources[i].watched;
        if (parent != NDS_STAGE_LIVE_NONE)
        {
            sources[parent].draws |= sources[i].draws;
        }
    }
    for (i = 0u; i < count; i++)
    {
        const u32 parent = sources[i].parent;

        if ((sources[i].watched != 0u) && (parent != NDS_STAGE_LIVE_NONE) &&
            (sources[parent].watched == 0u) && (sources[parent].node == NDS_STAGE_LIVE_NONE))
        {
            sources[parent].node = 0u;
            parents++;
        }
    }
    sNdsStageLive.segments = ndsStageGxLoad(
        rows * sizeof(NDSStageLiveRow) + (parents + rows) * sizeof(NDSStageLiveNode) +
        boards * sizeof(NDSStageLiveBoard) + actors * sizeof(NDSStageLiveActor) +
        turns * sizeof(NDSStageGxTurn) + shown * sizeof(NDSStageGxTurnWords), &storage);
    if (sNdsStageLive.segments == 0u)
    {
        return;
    }
    sNdsStageLive.rows = storage;
    sNdsStageLive.nodes = (NDSStageLiveNode *)(void *)(sNdsStageLive.rows + rows);
    sNdsStageLive.boards = (NDSStageLiveBoard *)(void *)(sNdsStageLive.nodes + parents + rows);
    sNdsStageLive.actors = (NDSStageLiveActor *)(void *)(sNdsStageLive.boards + boards);
    sNdsStageLive.turns = (NDSStageGxTurn *)(void *)(sNdsStageLive.actors + actors);
    sNdsStageLive.first_watched = parents;
    parents = 0u;
    for (pass = 0u; pass < 2u; pass++)
    {
        for (i = 0u; i < count; i++)
        {
            NDSStageLiveSource *source = &sources[i];
            const u32 parent = ((pass != 0u) && (source->parent != NDS_STAGE_LIVE_NONE)) ?
                sources[source->parent].node : NDS_STAGE_LIVE_NONE;
            NDSStageLiveNode *node;

            if ((pass == 0u) ? ((source->watched != 0u) || (source->node == NDS_STAGE_LIVE_NONE)) :
                               (source->watched == 0u))
            {
                continue;
            }
            source->node = (u8)((pass == 0u) ? parents++ :
                                (sNdsStageLive.first_watched + sNdsStageLive.row_count));
            node = &sNdsStageLive.nodes[source->node];
            memset(node, 0, sizeof(*node));
            node->kind = (u8)ndsStageLiveKind(source->dobj);
            node->board = NDS_STAGE_LIVE_NONE;
            ndsStageLiveChainWorld(source->dobj, &node->world);
            node->steady = (((pass == 0u) || (node->kind == NDS_STAGE_LIVE_TRA)) &&
                            ((parent == NDS_STAGE_LIVE_NONE) ||
                             (sNdsStageLive.nodes[parent].steady != 0u)) &&
                            (ndsStageLiveUpright(&node->world) != FALSE)) ? 1u : 0u;
            if (pass != 0u)
            {
                NDSStageLiveRow *row = &sNdsStageLive.rows[sNdsStageLive.row_count];

                row->always = (node->kind == NDS_STAGE_LIVE_EYE) ? 2u : 0u;
                ndsStageLiveGroupFor(source->dobj, row->always);
                sNdsStageLive.row_count++;
                row->dobj = source->dobj;
                row->place = ndsStageLiveMark(&source->dobj->translate.vec.f.x, 0u);
                row->turn = ndsStageLiveTurnMark(source->dobj);
                row->parent = (u8)parent;
                row->flags = (u8)(source->dobj->flags & NDS_STAGE_LIVE_HIDE_FLAGS);
            }
        }
    }
    for (i = 0u; i < workspace->binding_count; i++)
    {
        ndsStageLiveBind(i, workspace->binding_dobjs[i]);
    }
#if NDS_STAGE_LIVE_HAS_ACTORS
    /* An actor's drawables take the bindings after the packet's, in order. */
    for (i = 0u; (i < actors) && (gNdsStageGxProgram.actor_segments != 0u); i++)
    {
        ndsStageLiveBind(workspace->binding_count + i, draws[i]);
        sNdsStageLive.actors[i].dobj = draws[i];
        sNdsStageLive.actor_count++;
    }
    ndsStageLiveActorMaterial();
#else
    (void)draws;
#endif
    ndsStageLiveApplyHidden(workspace);
    ndsStageLiveTakeTurns(workspace);
    NDS_DIAG(gNdsStageLiveArms++);
}

/* After a full prepare: the program, armed once for a DObj tree, and its
 * materials when the stage's textures were made again. */
NDS_COLD static void ndsStageLiveAdmit(NDSRendererAdapterNativeStageWorkspace *workspace, const CObj *cobj)
{
    if (sNdsStageLiveWarming != 0u)
    {
        return;
    }
    if (sNdsStageLive.generation != gNdsTaskmanHeapGeneration)
    {
        memset(&sNdsStageLive, 0, sizeof(sNdsStageLive));
        sNdsStageLive.generation = gNdsTaskmanHeapGeneration;
    }
    sNdsStageLive.cobj = cobj;
    if (sNdsStageLive.topology != workspace->topology_stamp)
    {
        sNdsStageLive.topology = workspace->topology_stamp;
        ndsStageLiveArm(workspace);
    }
    if ((sNdsStageLive.segments != 0u) &&
        (gNdsStageGxProgram.texture_serial != gNdsStageTextureSerial) &&
        (ndsStageGxRefreshMaterials() != FALSE))
    {
        ndsStageLiveApplyHidden(workspace);
        ndsStageLiveTakeTurns(workspace);
    }
    if (gNdsStageGxProgram.segment_mask != sNdsStageLive.segments)
    {
        sNdsStageLive.segments = 0u;    /* it gave its bytes back (ndsStageGxYield) */
        sNdsStageLive.actor_count = 0u;
    }
    ndsStageLivePublish(workspace);
}
