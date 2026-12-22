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
 * A watched DObj's translate, rotate and scale are compared each frame with
 * the ones its world was built from. Worlds are the source's 16.16 cells
 * (syMatrixTraRotRpyRSca's integer products), which are at once the program's
 * matrix words: it wants them times 16, in 20.12. */

#include <nds/nds_stage_gx.h>

#if NDS_STAGE_SECTOR
extern DObj *ndsGRSectorPlatformDObj(void);
#endif
static sb32 ndsRendererAdapterStageDObjHiddenInTree(const DObj *dobj);

#define NDS_STAGE_LIVE_NONE 0xffu
/* The engine's unit is 256 source units. */
#define NDS_STAGE_LIVE_UNIT_SHIFT 8u
/* Kinds of a DObj's matrix, from the transform flags the topology walk
 * admits (ndsRendererAdapterNativeStageTransformFlags). */
#define NDS_STAGE_LIVE_TRA 0u           /* translation only */
#define NDS_STAGE_LIVE_TRA_ROT 1u
#define NDS_STAGE_LIVE_TRA_ROT_SCA 2u   /* also Tra + RecalcRotRpyRSca */
#define NDS_STAGE_LIVE_YAW 3u           /* Tra + kind 48: turns about Y only */
#define NDS_STAGE_LIVE_SCREEN 4u        /* Tra + kind 46: faces the screen */
#define NDS_STAGE_LIVE_HIDE_FLAGS (DOBJ_FLAG_HIDDEN | DOBJ_FLAG_NOTEXTURE)

typedef struct NDSStageLiveWorld
{
    s32 cells[12];              /* three basis rows, Q16; the translation in
                                 * source units, Q12 */
} NDSStageLiveWorld;

/* A watched DObj, or the unwatched parent of one. */
typedef struct NDSStageLiveNode
{
    DObj *dobj;
    u32 key[9];                 /* the TRS bits its world was built from */
    u32 stamp;                  /* the frame its world last changed */
    u8 parent;                  /* node index, or NONE */
    u8 kind;
    u8 first_binding;           /* a DLLink DObj owns one a link */
    u8 binding_count;
    u8 flags;                   /* DObj flags (HIDE_FLAGS) last seen */
    u8 board;                   /* its first binding's billboard, or NONE */
    u8 pad[2];
    NDSStageLiveWorld world;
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

typedef struct NDSStageLive
{
    NDSStageLiveNode *nodes;
    NDSStageLiveBoard *boards;
    u32 first_watched, node_count, board_count;
    u32 frame;
    u32 rolled;                 /* the boards' constant cells were rewritten */
    u32 segments;               /* the segments it draws; 0: not armed */
    u32 drawing;                /* ... and drives this frame */
    u32 undrawn;                /* ... and has yet to send */
    u32 generation;             /* the heap and the DObj tree it was armed */
    u32 topology;               /* for (an attempt that failed stands too) */
} NDSStageLive;
static NDSStageLive sNdsStageLive;
/* Set around the scene's texture preparation: no program before the first
 * frame that draws (ndsRendererAdapterWarmNativeStageOwner). */
static u32 sNdsStageLiveWarming;
/* Moved worlds and armed programs: the live path's engagement. */
volatile u32 gNdsStageLiveMoves;
volatile u32 gNdsStageLiveArms;

static u32 ndsStageLiveKind(const DObj *dobj)
{
    if (dobj->xobjs_num == 2u)
    {
        switch (dobj->xobjs[1]->kind)
        {
        case nGCMatrixKind48: return NDS_STAGE_LIVE_YAW;
        case nGCMatrixKind46: return NDS_STAGE_LIVE_SCREEN;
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

/* The DObj's own matrix: syMatrixTraRotRpyRSca's and syMatrixTraRotRpyR's
 * integer cells before they are split into an N64 Mtx. A billboard's is its
 * translation (its rows are the camera's). */
static void __attribute__((noinline, target("arm")))
ndsStageLiveLocal(const DObj *dobj, u32 kind, NDSStageLiveWorld *out)
{
    s32 r = 0;
    s32 p = 0;
    s32 y = 0;
    s32 sinr, cosr, sinp, cosp, siny, cosy;
    s32 scale[3];
    u32 i;

    out->cells[9] = ndsF32ToFixed(dobj->translate.vec.f.x, 12u);
    out->cells[10] = ndsF32ToFixed(dobj->translate.vec.f.y, 12u);
    out->cells[11] = ndsF32ToFixed(dobj->translate.vec.f.z, 12u);
    if ((kind != NDS_STAGE_LIVE_TRA_ROT) && (kind != NDS_STAGE_LIVE_TRA_ROT_SCA))
    {
        for (i = 0u; i < 9u; i++)
        {
            out->cells[i] = ((i & 3u) == 0u) ? (1 << 16) : 0;
        }
        return;
    }
    (void)ndsFighterMatrixAngleToIndexExact(dobj->rotate.vec.f.x, &r);
    (void)ndsFighterMatrixAngleToIndexExact(dobj->rotate.vec.f.y, &p);
    (void)ndsFighterMatrixAngleToIndexExact(dobj->rotate.vec.f.z, &y);
    sinr = ndsRendererAdapterFighterSinFromIndex(r);
    cosr = ndsRendererAdapterFighterCosFromIndex(r);
    sinp = ndsRendererAdapterFighterSinFromIndex(p);
    cosp = ndsRendererAdapterFighterCosFromIndex(p);
    siny = ndsRendererAdapterFighterSinFromIndex(y);
    cosy = ndsRendererAdapterFighterCosFromIndex(y);
    out->cells[0] = (cosp * cosy) >> 14;
    out->cells[1] = (cosp * siny) >> 14;
    out->cells[2] = -sinp * 2;
    out->cells[3] = ((((sinr * sinp) >> 15) * cosy) >> 14) - ((cosr * siny) >> 14);
    out->cells[4] = ((((sinr * sinp) >> 15) * siny) >> 14) + ((cosr * cosy) >> 14);
    out->cells[5] = (sinr * cosp) >> 14;
    out->cells[6] = ((((cosr * sinp) >> 15) * cosy) >> 14) + ((sinr * siny) >> 14);
    out->cells[7] = ((((cosr * sinp) >> 15) * siny) >> 14) - ((sinr * cosy) >> 14);
    out->cells[8] = (cosr * cosp) >> 14;
    if (kind == NDS_STAGE_LIVE_TRA_ROT)
    {
        return;
    }
    /* The source's row scales: 8.8, truncated. */
    scale[0] = scale[1] = scale[2] = 1 << 8;
    (void)ndsRendererAdapterFloatPow2ToS32(dobj->scale.vec.f.x, 8u, &scale[0]);
    (void)ndsRendererAdapterFloatPow2ToS32(dobj->scale.vec.f.y, 8u, &scale[1]);
    (void)ndsRendererAdapterFloatPow2ToS32(dobj->scale.vec.f.z, 8u, &scale[2]);
    for (i = 0u; i < 9u; i++)
    {
        out->cells[i] = (s32)(((s64)out->cells[i] * scale[i / 3u]) >> 8);
    }
}

/* world = local x parent, in place. */
static void __attribute__((noinline, target("arm")))
ndsStageLiveCompose(NDSStageLiveWorld *world, const NDSStageLiveWorld *parent)
{
    const s32 *b = parent->cells;
    s32 *row = world->cells;
    u32 i;

    for (i = 0u; i < 4u; i++, row += 3)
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

/* A DObj's world through its whole chain (the load; a frame composes with
 * the parent node's). */
NDS_COLD static void ndsStageLiveChainWorld(const DObj *dobj, NDSStageLiveWorld *world)
{
    const DObj *parent;

    ndsStageLiveLocal(dobj, ndsStageLiveKind(dobj), world);
    for (parent = dobj->parent; (parent != NULL) && (parent != DOBJ_PARENT_NULL);
         parent = parent->parent)
    {
        NDSStageLiveWorld local;

        ndsStageLiveLocal(parent, ndsStageLiveKind(parent), &local);
        ndsStageLiveCompose(world, &local);
    }
}

static inline __attribute__((always_inline)) void
ndsStageLiveWriteTranslation(u32 *words, const NDSStageLiveWorld *world)
{
    words[9] = (u32)((world->cells[9] + (1 << 7)) >> NDS_STAGE_LIVE_UNIT_SHIFT);
    words[10] = (u32)((world->cells[10] + (1 << 7)) >> NDS_STAGE_LIVE_UNIT_SHIFT);
    words[11] = (u32)((world->cells[11] + (1 << 7)) >> NDS_STAGE_LIVE_UNIT_SHIFT);
}

static void __attribute__((target("arm")))
ndsStageLiveWriteWorld(u32 binding, const NDSStageLiveWorld *world)
{
    const NDSStageGxBinding *row = &gNdsStageGxProgram.bindings[binding];
    u32 *words = &gNdsStageGxProgram.words[row->world_word];
    const s32 scale = row->scale;
    u32 i;

    for (i = 0u; i < 9u; i++)
    {
        words[i] = (u32)(world->cells[i] * scale);
    }
    ndsStageLiveWriteTranslation(words, world);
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
    s32 z = 0;
    s32 sinz;
    s32 cosz;

    (void)ndsRendererAdapterMvpParentScaleX(dobj, &parent_scale);
    sx = ndsF32ToFixed(parent_scale * dobj->scale.vec.f.x, 16u);
    sy = ndsF32ToFixed(parent_scale * dobj->scale.vec.f.y, 16u);
    board->words = &gNdsStageGxProgram.words[gNdsStageGxProgram.bindings[binding].world_word];
    board->yaw = (kind == NDS_STAGE_LIVE_YAW) ? 1u : 0u;
    if (kind == NDS_STAGE_LIVE_SCREEN)
    {
        (void)ndsFighterMatrixAngleToIndexExact(dobj->rotate.vec.f.z, &z);
    }
    sinz = ndsRendererAdapterFighterSinFromIndex(z);
    cosz = ndsRendererAdapterFighterCosFromIndex(z);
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
}

typedef u32 __attribute__((may_alias)) NDSStageLiveBits;

static void ndsStageLiveTakeKey(NDSStageLiveNode *node)
{
    const DObj *dobj = node->dobj;

    memcpy(&node->key[0], &dobj->translate.vec.f, 3u * sizeof(u32));
    memcpy(&node->key[3], &dobj->rotate.vec.f, 3u * sizeof(u32));
    memcpy(&node->key[6], &dobj->scale.vec.f, 3u * sizeof(u32));
}

/* The DObj (or its parent) moved: its world, and the words of what hangs on
 * it. */
static void __attribute__((noinline))
ndsStageLiveMoveNode(NDSStageLiveNode *node)
{
    u32 i;

    ndsStageLiveTakeKey(node);
    ndsStageLiveLocal(node->dobj, node->kind, &node->world);
    if (node->parent != NDS_STAGE_LIVE_NONE)
    {
        ndsStageLiveCompose(&node->world, &sNdsStageLive.nodes[node->parent].world);
    }
    node->stamp = sNdsStageLive.frame;
    NDS_DIAG(gNdsStageLiveMoves++);
    for (i = 0u; i < node->binding_count; i++)
    {
        const u32 binding = (u32)node->first_binding + i;

        if (node->board != NDS_STAGE_LIVE_NONE)
        {
            NDSStageLiveBoard *board = &sNdsStageLive.boards[(u32)node->board + i];

            ndsStageLiveBoardScale(board, node->dobj, node->kind, binding);
            board->words[4] = (u32)board->up_y;
            ndsStageLiveWriteTranslation(board->words, &node->world);
        }
        else
        {
            ndsStageLiveWriteWorld(binding, &node->world);
        }
    }
}

/* The watched DObjs, parents before children. */
static u32 __attribute__((noinline, target("arm")))
ndsStageLiveWatch(void)
{
    NDSStageLiveNode *node = &sNdsStageLive.nodes[sNdsStageLive.first_watched];
    const NDSStageLiveNode *const end = &sNdsStageLive.nodes[sNdsStageLive.node_count];
    const u32 frame = sNdsStageLive.frame;
    u32 flags_changed = 0u;

    for (; node != end; node++)
    {
        const DObj *dobj = node->dobj;
        const NDSStageLiveBits *t = (const NDSStageLiveBits *)&dobj->translate.vec.f;
        const NDSStageLiveBits *r = (const NDSStageLiveBits *)&dobj->rotate.vec.f;
        const NDSStageLiveBits *s = (const NDSStageLiveBits *)&dobj->scale.vec.f;
        const u32 flags = dobj->flags & NDS_STAGE_LIVE_HIDE_FLAGS;
        u32 moved = (t[0] ^ node->key[0]) | (t[1] ^ node->key[1]) | (t[2] ^ node->key[2]);

        moved |= (r[0] ^ node->key[3]) | (r[1] ^ node->key[4]) | (r[2] ^ node->key[5]);
        moved |= (s[0] ^ node->key[6]) | (s[1] ^ node->key[7]) | (s[2] ^ node->key[8]);
        flags_changed |= flags ^ node->flags;
        node->flags = (u8)flags;
        if ((moved != 0u) ||
            ((node->parent != NDS_STAGE_LIVE_NONE) &&
             (sNdsStageLive.nodes[node->parent].stamp == frame)))
        {
            ndsStageLiveMoveNode(node);
        }
    }
    return flags_changed;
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

/* Each segment's camera: view x projection in hardware units (its last row
 * over 256), a painter's with no z column. */
static void __attribute__((noinline, target("arm")))
ndsStageLiveWriteCamera(const NDSRendererMatrix20p12 *camera)
{
    const NDSStageGxSegment *segment = gNdsStageGxProgram.segments;
    u32 mask = sNdsStageLive.segments;
    NDSRendererMatrix20p12 full = *camera;
    NDSRendererMatrix20p12 painter;
    u32 i;

    for (i = 0u; i < 4u; i++)
    {
        full.m[3][i] = (full.m[3][i] + (1 << 7)) >> NDS_STAGE_LIVE_UNIT_SHIFT;
    }
    painter = full;
    for (i = 0u; i < 4u; i++)
    {
        painter.m[i][2] = 0;
    }
    for (; mask != 0u; mask >>= 1u, segment++)
    {
        if ((mask & 1u) != 0u)
        {
            *(NDSRendererMatrix20p12 *)(void *)&gNdsStageGxProgram.words[segment->camera_word] =
                (segment->depth_word != NDS_STAGE_GX_NO_WORD) ? painter : full;
        }
    }
}

/* This frame's look-at and look-at x perspective, from the frame's camera
 * cache; NULL for a camera other than the battle's 0x4C. */
static const NDSRendererAdapterCameraCacheEntry *ndsStageLiveCamera(CObj *cobj)
{
    NDSRendererMatrix20p12 projection;
    NDSRendererMatrix20p12 modelview;
    u32 projection_valid;
    u32 modelview_valid;
    u32 i;

    ndsRendererAdapterGetFrameCameraMatrices(cobj, &projection, &projection_valid,
                                             &modelview, &modelview_valid, NULL, NULL, NULL);
    for (i = 0u; i < sNdsRendererAdapterCameraCacheCount; i++)
    {
        const NDSRendererAdapterCameraCacheEntry *entry = &sNdsRendererAdapterCameraCache[i];

        if ((entry->cobj == cobj) && (entry->particle.valid != FALSE))
        {
            return entry;
        }
    }
    return NULL;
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

/* A frame of the live stage: FALSE, with nothing drawn, for a camera it
 * cannot follow. */
static sb32 ndsStageLiveFrame(const NDSRendererAdapterNativeStageWorkspace *workspace, CObj *cobj)
{
    const NDSRendererAdapterCameraCacheEntry *camera = ndsStageLiveCamera(cobj);
    const NDSRendererMatrix20p12 *look;
    u32 rolled;

    if (camera == NULL)
    {
        return FALSE;
    }
    look = &camera->particle.modelview;
    gNdsStageGxInFrame = 1u;
    sNdsStageLive.frame++;
    sNdsStageLive.drawing = sNdsStageLive.segments;
    sNdsStageLive.undrawn = sNdsStageLive.segments;
    ndsStageLiveWriteCamera(&camera->projection);
    if (ndsStageLiveWatch() != 0u)
    {
        ndsStageLiveApplyHidden(workspace);
    }
    ndsStageLiveFaceBoards(look);
    rolled = (look->m[1][0] != 0) ? 1u : 0u;
    if ((rolled | sNdsStageLive.rolled) != 0u)
    {
        sNdsStageLive.rolled = rolled;
        ndsStageLiveFaceBoardsRolled(cobj, look);
    }
    return TRUE;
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

/* Loads the stage's program for a DObj tree just admitted and prepared, and
 * writes every world once. */
NDS_COLD static void ndsStageLiveArm(NDSRendererAdapterNativeStageWorkspace *workspace)
{
    u8 node_of[NDS_RENDERER_ADAPTER_STAGE_DOBJ_COUNT];
    u8 watched[NDS_RENDERER_ADAPTER_STAGE_DOBJ_COUNT];
    u32 parents = 0u;
    u32 nodes = 0u;
    u32 boards = 0u;
    u32 pass;
    u32 i;
    void *storage = NULL;

    sNdsStageLive.segments = 0u;
    sNdsStageLive.node_count = 0u;
    sNdsStageLive.board_count = 0u;
    sNdsStageLive.rolled = 0u;
    memset(node_of, NDS_STAGE_LIVE_NONE, sizeof(node_of));
    for (i = 0u; i < workspace->dobj_count; i++)
    {
        const u32 parent = workspace->live_dobjs[i].parent_index;

        watched[i] = ((ndsStageLiveWatched(workspace->dobjs[i]) != FALSE) ||
                      ((parent < i) && (watched[parent] != 0u))) ? 1u : 0u;
        if ((watched[i] != 0u) && (parent < i) && (watched[parent] == 0u) &&
            (node_of[parent] == NDS_STAGE_LIVE_NONE))
        {
            node_of[parent] = 0u;
            parents++;
        }
        nodes += watched[i];
    }
    for (i = 0u; i < workspace->binding_count; i++)
    {
        boards += (ndsStageLiveKind(workspace->binding_dobjs[i]) >= NDS_STAGE_LIVE_YAW) ? 1u : 0u;
    }
    sNdsStageLive.segments = ndsStageGxLoad(
        (parents + nodes) * sizeof(NDSStageLiveNode) + boards * sizeof(NDSStageLiveBoard), &storage);
    if (sNdsStageLive.segments == 0u)
    {
        return;
    }
    sNdsStageLive.nodes = storage;
    sNdsStageLive.boards = (NDSStageLiveBoard *)(void *)(sNdsStageLive.nodes + parents + nodes);
    sNdsStageLive.first_watched = parents;
    /* The unwatched parents first, then the watched DObjs in the tree's
     * preorder: a parent always stands before its children. */
    for (pass = 0u; pass < 2u; pass++)
    {
        for (i = 0u; i < workspace->dobj_count; i++)
        {
            const NDSRendererNativeStageDObj *row = &workspace->live_dobjs[i];
            NDSStageLiveNode *node = &sNdsStageLive.nodes[sNdsStageLive.node_count];

            if (((pass == 0u) && ((watched[i] != 0u) || (node_of[i] == NDS_STAGE_LIVE_NONE))) ||
                ((pass != 0u) && (watched[i] == 0u)))
            {
                continue;
            }
            memset(node, 0, sizeof(*node));
            node->dobj = workspace->dobjs[i];
            node->kind = (u8)ndsStageLiveKind(node->dobj);
            node->flags = (u8)(node->dobj->flags & NDS_STAGE_LIVE_HIDE_FLAGS);
            node->parent = ((pass != 0u) && (row->parent_index < i)) ?
                node_of[row->parent_index] : NDS_STAGE_LIVE_NONE;
            node->board = NDS_STAGE_LIVE_NONE;
            ndsStageLiveTakeKey(node);
            ndsStageLiveChainWorld(node->dobj, &node->world);
            node_of[i] = (u8)sNdsStageLive.node_count++;
        }
    }
    for (i = 0u; i < workspace->binding_count; i++)
    {
        DObj *dobj = workspace->binding_dobjs[i];
        const u32 kind = ndsStageLiveKind(dobj);
        NDSStageLiveNode *node = NULL;
        NDSStageLiveWorld world;
        u32 n;

        if (gNdsStageGxProgram.bindings[i].world_word == NDS_STAGE_GX_NO_WORD)
        {
            continue;
        }
        for (n = parents; n < sNdsStageLive.node_count; n++)
        {
            if (sNdsStageLive.nodes[n].dobj == dobj)
            {
                node = &sNdsStageLive.nodes[n];
                node->first_binding = (node->binding_count == 0u) ? (u8)i : node->first_binding;
                node->binding_count++;
                break;
            }
        }
        ndsStageLiveChainWorld(dobj, &world);
        ndsStageLiveWriteWorld(i, &world);
        if (kind >= NDS_STAGE_LIVE_YAW)
        {
            NDSStageLiveBoard *board = &sNdsStageLive.boards[sNdsStageLive.board_count];
            u32 *words;

            ndsStageLiveBoardScale(board, dobj, kind, i);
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
    ndsStageLiveApplyHidden(workspace);
    NDS_DIAG(gNdsStageLiveArms++);
}

/* After a full prepare: the program, armed once for a DObj tree, and its
 * materials when the stage's textures were made again. */
NDS_COLD static void ndsStageLiveAdmit(NDSRendererAdapterNativeStageWorkspace *workspace)
{
    if ((sNdsStageLiveWarming != 0u) || (sNdsRendererAdapterStagePreviewMode != 0u))
    {
        return;
    }
    if (sNdsStageLive.generation != gNdsTaskmanHeapGeneration)
    {
        memset(&sNdsStageLive, 0, sizeof(sNdsStageLive));
        sNdsStageLive.generation = gNdsTaskmanHeapGeneration;
    }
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
    }
    if (gNdsStageGxProgram.segment_mask != sNdsStageLive.segments)
    {
        sNdsStageLive.segments = 0u;    /* it gave its bytes back (ndsStageGxYield) */
    }
}
