/* Renderer adapter, world matrices: the billboard (kind 46/48) operands
 * and their memo, the world of a DObj, and the camera's matrices. A slice of
 * reloc_backend_renderer_dl.c. */

/* One camera's source-derived billboard operands, scoped to a stage frame.
 * Geometry bindings share these values; no persistent source-state mirror. */
/* The kind-48 Mod1's look-at, as its two direction cosines (Q30); `zero` is
 * the source's degenerate camera (syMatrixScaF 0). */
typedef struct NDSRendererAdapterMvpMod1Q
{
    s32 l1_q30;
    s32 l2_q30;
    u32 zero;
} NDSRendererAdapterMvpMod1Q;

typedef struct NDSRendererAdapterMvpCamera
{
    const NDSRendererMatrix20p12 *perspective;
    Mtx44f perspective_f;
    NDSRendererAdapterMvpMod1Q mod1;
    u32 perspective_f_valid;
    u32 mod1_valid;
} NDSRendererAdapterMvpCamera;

/* Billboard orientation memo (2026-09-27), used only with a stage camera and
 * emptied by ndsRendererAdapterMvpMemoReset wherever that camera's cached
 * Mod1/perspective are (once per stage prepare). Kind 48's rows are a function
 * of the camera's Mod1 and the two recalc scales; kind 46's of the camera's
 * perspective, rotate.z, both scales and the incoming gGCScaleX accumulator
 * (whose outgoing value is kept too). Bindings that share those inputs share
 * the rows, so a hit skips the float rows, syMatrixF2L and the N64 conversion
 * (~2.9K ticks a billboard). Same inputs, same bits. Static, not in the
 * camera: the stage prepare's camera lives on the DTCM stack. */
#define NDS_MVP_MEMO_48 4u
#define NDS_MVP_MEMO_46 8u
static u32 sNdsMvpMemoOn;
static u32 sNdsMvpMemo48Count;
static u32 sNdsMvpMemo48Key[NDS_MVP_MEMO_48][2];
static NDSRendererMatrix20p12 sNdsMvpMemo48Rows[NDS_MVP_MEMO_48];
static u32 sNdsMvpMemo46Count;
static u32 sNdsMvpMemo46Key[NDS_MVP_MEMO_46][4];
static u32 sNdsMvpMemo46AccAfter[NDS_MVP_MEMO_46];
static NDSRendererMatrix20p12 sNdsMvpMemo46Rows[NDS_MVP_MEMO_46];

/* The camera whose operands the rows were built from. The memo is shared by
 * the stage prepare's camera and the shared camera below, so a row is served
 * only to the camera that last reset it: whichever of the two built rows
 * last, the other one builds its own. */
static const NDSRendererAdapterMvpCamera *sNdsMvpMemoOwner;

static void ndsRendererAdapterMvpMemoReset(const NDSRendererAdapterMvpCamera *owner)
{
    sNdsMvpMemoOwner = owner;
    sNdsMvpMemoOn = 1u;
    sNdsMvpMemo48Count = 0u;
    sNdsMvpMemo46Count = 0u;
}

static inline sb32 ndsRendererAdapterMvpMemoFor(
    const NDSRendererAdapterMvpCamera *camera)
{
    return ((camera != NULL) && (camera == sNdsMvpMemoOwner) &&
            (sNdsMvpMemoOn != 0u)) ? TRUE : FALSE;
}

static void ndsRendererAdapterMvpPerspectiveF(
    CObj *cobj, Mtx44f out)
{
    u16 norm = cobj->projection.persp.norm;
    syMatrixPerspFastF(out, &norm, cobj->projection.persp.fovy,
        cobj->projection.persp.aspect, cobj->projection.persp.near,
        cobj->projection.persp.far, cobj->projection.persp.scale);
}

/* THE KIND-48 MOD1 IN INTEGERS (P2-2p8, 2026-10-06; owner: "Software floating
 * point should not exist, fixed point only"). The float form built
 * syMatrixLookAtF(0, eye.y, e; 0, at.y, 0; up 0, 1, 0) x the perspective
 * (objdisplay.c:3094-3118), e the eye's horizontal distance from the target:
 * three square roots, three reciprocals and a 4x4 product, ~5K ticks a frame
 * on Peach's Castle with syMatrixPerspFastF. That look-at turns about X alone.
 * With d = eye.y - at.y and m = sqrt(d^2 + e^2), L1 = d / m and L2 = e / m,
 * its rotation rows are (1, 0, 0), (0, L2, L1) and (0, -L1, L2), so the three
 * Mod1 rows kind 48 keeps are (P00, 0, 0, 0), (0, L2 P11, L1 P22, L1 P23) and
 * (0, -L1 P11, L2 P22, L2 P23): two cosines from the math unit's square root
 * and divider, and five terms of the camera's own 20.12 projection. A
 * horizontal distance under one Q12 step is the source's zero matrix (its
 * 0.0001F test). Render only. */
static void __attribute__((noinline, target("arm")))
ndsRendererAdapterMvpMod1Q(CObj *cobj, NDSRendererAdapterMvpMod1Q *out)
{
    const s64 dx = (s64)ndsF32ToFixed(cobj->vec.at.x, 12u) -
                   ndsF32ToFixed(cobj->vec.eye.x, 12u);
    const s64 dz = (s64)ndsF32ToFixed(cobj->vec.at.z, 12u) -
                   ndsF32ToFixed(cobj->vec.eye.z, 12u);
    const s64 d = (s64)ndsF32ToFixed(cobj->vec.eye.y, 12u) -
                  ndsF32ToFixed(cobj->vec.at.y, 12u);
    s64 e;
    s64 m;

    e = (s64)ndsHwMathSqrt64Fast((u64)((dx * dx) + (dz * dz)));
    out->zero = (e == 0) ? TRUE : FALSE;
    if (out->zero != FALSE)
    {
        out->l1_q30 = 0;
        out->l2_q30 = 0;
        return;
    }
    m = (s64)ndsHwMathSqrt64Fast((u64)((d * d) + (e * e)));
    out->l1_q30 = (s32)ndsHwMathDivideFast(d << 30, m);
    out->l2_q30 = (s32)ndsHwMathDivideFast(e << 30, m);
}

/* Q30 x Q12 -> Q12, rounded. */
static inline s32 ndsMvpMulQ30(s32 a_q30, s32 b_q12)
{
    return (s32)((((s64)a_q30 * b_q12) + (1 << 29)) >> 30);
}

/* Q12 x Q12 -> Q12, rounded away from zero and held in range, as
 * ndsRendererMtxMul20p12 does. */
static inline s32 ndsMvpScaleQ12(s32 a_q12, s32 s_q12)
{
    s64 v = (s64)a_q12 * s_q12;

    v = (v < 0) ? -((-v + (1 << 11)) >> 12) : ((v + (1 << 11)) >> 12);
    return (v > INT32_MAX) ? INT32_MAX : (v < INT32_MIN) ? INT32_MIN : (s32)v;
}

/* diag(x, y, x) times a projection, as ndsRendererMtxMul20p12 has it. */
static void ndsMvpScaleRows(const NDSRendererMatrix20p12 *projection, s32 x, s32 y,
                            NDSRendererMatrix20p12 *out)
{
    u32 row;
    u32 col;

    *out = *projection;
    for (row = 0u; row < 3u; row++)
    {
        for (col = 0u; col < 4u; col++)
        {
            out->m[row][col] = ndsMvpScaleQ12(projection->m[row][col],
                                              (row == 1u) ? y : x);
        }
    }
}

/* Q12 x Q16 -> Q12, rounded. */
static inline s32 ndsMvpScaleQ16(s32 a_q12, s32 s_q16)
{
    return (s32)((((s64)a_q12 * s_q16) + (1 << 15)) >> 16);
}

/* The kind-48 rows: Mod1 rows 0 and 2 by the X recalc scale, row 1 by the Y
 * one (the source's `mod1_f[row][col] * scale`), straight into 20.12. */
static void __attribute__((noinline, target("arm")))
ndsRendererAdapterMvpKind48RowsQ(const NDSRendererAdapterMvpMod1Q *mod1,
                                 const NDSRendererMatrix20p12 *persp,
                                 f32 scale_x, f32 scale_y,
                                 NDSRendererMatrix20p12 *out)
{
    s32 sx = ndsF32ToFixed(scale_x, 16u);
    s32 sy = ndsF32ToFixed(scale_y, 16u);
    const s32 p00 = persp->m[0][0];
    const s32 p11 = persp->m[1][1];
    const s32 p22 = persp->m[2][2];
    const s32 p23 = persp->m[2][3];
    u32 row;
    u32 col;

    for (row = 0u; row < 4u; row++)
    {
        for (col = 0u; col < 4u; col++)
        {
            out->m[row][col] = 0;
        }
    }
    out->m[3][3] = 1 << 12;
    if ((mod1->zero != FALSE) || (sx == NDS_COLLISION_F32_OVERFLOW) ||
        (sy == NDS_COLLISION_F32_OVERFLOW))
    {
        return;
    }
    out->m[0][0] = ndsMvpScaleQ16(p00, sx);
    out->m[1][1] = ndsMvpScaleQ16(ndsMvpMulQ30(mod1->l2_q30, p11), sy);
    out->m[1][2] = ndsMvpScaleQ16(ndsMvpMulQ30(mod1->l1_q30, p22), sy);
    out->m[1][3] = ndsMvpScaleQ16(ndsMvpMulQ30(mod1->l1_q30, p23), sy);
    out->m[2][1] = ndsMvpScaleQ16(-ndsMvpMulQ30(mod1->l1_q30, p11), sx);
    out->m[2][2] = ndsMvpScaleQ16(ndsMvpMulQ30(mod1->l2_q30, p22), sx);
    out->m[2][3] = ndsMvpScaleQ16(ndsMvpMulQ30(mod1->l2_q30, p23), sx);
}

/* One camera memo for every billboard recalc outside the stage prepare
 * (P2-2p8, 2026-09-27). Without it each recalc rebuilt the float perspective
 * and, for kind 48, the look-at Mod1 (syMatrixLookAtF + guMtxCatF) from the
 * CObj, and never hit the row memo: Yoshi's Island's nine cloud drawables cost
 * ~45K ticks a frame there, and every billboarded item and weapon the stage
 * DL submit draws paid ~3-4K ticks a call more than with it (Mushroom
 * Kingdom's Meowth coins: same-ROM A/B -8K WORK-H median, replay
 * identical; the efground actors share it too). The operands
 * are kept while the CObj's own inputs (eye, at, perspective) are
 * bit-identical, so every value it serves is the one the recalc would
 * compute: the perspectives while the lens is, which a camera that only moves
 * keeps (2026-12-23). It claims the row memo (resets it as its owner)
 * whenever the stage prepare's camera has claimed it since. */
typedef struct NDSRendererAdapterSharedMvpCameraKey
{
    Vec3f eye;
    Vec3f at;
    f32 fovy;
    f32 aspect;
    f32 near;
    f32 far;
    f32 scale;
} NDSRendererAdapterSharedMvpCameraKey;
static NDSRendererAdapterSharedMvpCameraKey sNdsSharedMvpCameraKey;
static const void *sNdsSharedMvpCameraCobj;
static NDSRendererAdapterMvpCamera sNdsSharedMvpCamera;
static NDSRendererMatrix20p12 sNdsSharedMvpPerspective;

static NDSRendererAdapterMvpCamera *ndsRendererAdapterSharedMvpCamera(CObj *cobj)
{
    NDSRendererAdapterSharedMvpCameraKey key;
    const u32 place = (u32)offsetof(NDSRendererAdapterSharedMvpCameraKey, fovy);
    u16 norm;
    sb32 lens;

    memset(&key, 0, sizeof(key));
    key.eye = cobj->vec.eye;
    key.at = cobj->vec.at;
    key.fovy = cobj->projection.persp.fovy;
    key.aspect = cobj->projection.persp.aspect;
    key.near = cobj->projection.persp.near;
    key.far = cobj->projection.persp.far;
    key.scale = cobj->projection.persp.scale;
    lens = ((sNdsSharedMvpCameraCobj == (const void *)cobj) &&
            (memcmp(&key.fovy, &sNdsSharedMvpCameraKey.fovy,
                    sizeof(key) - place) == 0)) ? TRUE : FALSE;
    if (lens == FALSE)
    {
        norm = cobj->projection.persp.norm;
        ndsRendererAdapterCameraPerspFast(&sNdsSharedMvpPerspective, &norm,
                                          cobj->projection.persp.fovy,
                                          cobj->projection.persp.aspect,
                                          cobj->projection.persp.near,
                                          cobj->projection.persp.far,
                                          cobj->projection.persp.scale);
        sNdsSharedMvpCamera.perspective = &sNdsSharedMvpPerspective;
        sNdsSharedMvpCamera.perspective_f_valid = FALSE;
    }
    if ((lens == FALSE) || (memcmp(&key, &sNdsSharedMvpCameraKey, place) != 0))
    {
        sNdsSharedMvpCamera.mod1_valid = FALSE;
        sNdsSharedMvpCameraKey = key;
        sNdsSharedMvpCameraCobj = cobj;
        ndsRendererAdapterMvpMemoReset(&sNdsSharedMvpCamera);
    }
    else if (sNdsMvpMemoOwner != &sNdsSharedMvpCamera)
    {
        ndsRendererAdapterMvpMemoReset(&sNdsSharedMvpCamera);
    }
    return &sNdsSharedMvpCamera;
}

static void ndsRendererAdapterApplyMvpRecalc(
    DObj *dobj,
    u32 kind,
    CObj *cobj,
    NDSRendererMatrix20p12 *projection,
    const NDSRendererMatrix20p12 **projection_ptr,
    NDSRendererMatrix20p12 *modelview,
    const NDSRendererMatrix20p12 **modelview_ptr,
    NDSRendererAdapterMvpCamera *camera)
{
    Mtx rotation_mtx;
    Mtx44f local_perspective_f;
    f32 (*perspective_f)[4] = local_perspective_f;
    Mtx44f zrot_f;
    Mtx44f source_orientation_f;
    NDSRendererMatrix20p12 rotation;
    NDSRendererMatrix20p12 local_perspective;
    const NDSRendererMatrix20p12 *perspective = &local_perspective;
    NDSRendererMatrix20p12 source_orientation;
    NDSRendererMatrix20p12 composed;
    s32 translate[4];
    s32 scale_x;
    s32 scale_y;
    f32 sinz;
    f32 cosz;
    f32 recalc_scale_x;
    f32 recalc_scale_y;
    u16 perspective_norm;
    u32 has_battle_camera = FALSE;
    u32 i;
    u32 row;
    u32 col;

    if ((dobj == NULL) || (ndsRendererAdapterIsMvpRecalcKind(kind) == FALSE))
    {
        return;
    }
    gNdsRendererAdapterCustom47LastKinds =
        ((dobj->xobjs_num > 0u) && (dobj->xobjs[0] != NULL) ?
            (u32)dobj->xobjs[0]->kind : 0u) |
        (((dobj->xobjs_num > 1u) && (dobj->xobjs[1] != NULL) ?
            (u32)dobj->xobjs[1]->kind : 0u) << 8);
    gNdsRendererAdapterCustom47LastRotateXBits =
        ndsFloatBits(dobj->rotate.vec.f.x);
    gNdsRendererAdapterCustom47LastRotateYBits =
        ndsFloatBits(dobj->rotate.vec.f.y);

    if ((cobj != NULL) && (cobj->xobjs_num > 0))
    {
        for (i = 0u; i < (u32)cobj->xobjs_num; i++)
        {
            if ((cobj->xobjs[i] != NULL) &&
                (cobj->xobjs[i]->kind ==
                    NDS_RENDERER_ADAPTER_GM_CAMERA_MTX_KIND))
            {
                has_battle_camera = TRUE;
                break;
            }
        }
    }
    if ((cobj == NULL) || (has_battle_camera == FALSE) ||
        (projection == NULL) || (projection_ptr == NULL) ||
        (modelview == NULL) || (modelview_ptr == NULL) ||
        ((*projection_ptr == NULL) && (*modelview_ptr == NULL)))
    {
        gNdsRendererAdapterCustom47RejectCount++;
        if (projection_ptr != NULL) { *projection_ptr = NULL; }
        if (modelview_ptr != NULL) { *modelview_ptr = NULL; }
        return;
    }

    /* Every kind below replaces rows 0-2 of the composed MVP and keeps its
     * translation row, so only that row is formed here, with the full
     * product's arithmetic (P2-2p8, 2026-09-29; the stage billboards'
     * ndsRendererMtxMulRow3_20p12). */
    if ((*modelview_ptr != NULL) && (*projection_ptr != NULL))
    {
        ndsRendererMtxMulRow3_20p12(
            *modelview_ptr, *projection_ptr, &composed);
    }
    else if (*modelview_ptr != NULL)
    {
        composed = **modelview_ptr;
    }
    else
    {
        composed = **projection_ptr;
    }
    for (col = 0u; col < 4u; col++)
    {
        translate[col] = composed.m[3][col];
    }

    /* Both callbacks replace all three orientation rows of the current MVP with
     * something built from gGCMatrixPerspF alone.  The translation row from
     * Tra * LookAt * Persp stays live.  The battle camera's adapter projection
     * contains LookAt * Persp, so seed the renderer with the completed MVP to
     * avoid applying LookAt a second time to the rewritten orientation. */
    perspective_norm = cobj->projection.persp.norm;
    if (camera != NULL)
    {
        perspective = camera->perspective;
    }
    else
    {
        ndsRendererAdapterCameraPerspFast(&local_perspective,
                                      &perspective_norm,
                                      cobj->projection.persp.fovy,
                                      cobj->projection.persp.aspect,
                                      cobj->projection.persp.near,
                                      cobj->projection.persp.far,
                                      cobj->projection.persp.scale);
    }
    if ((kind == nGCMatrixKind46) ||
        (kind == NDS_RENDERER_ADAPTER_MVP_RECALC_Z_0X46_KIND) ||
        (kind == NDS_RENDERER_ADAPTER_EF_GROUND_BILLBOARD_KIND))
    {
        if (camera != NULL)
        {
            if (camera->perspective_f_valid == FALSE)
            {
                ndsRendererAdapterMvpPerspectiveF(cobj, camera->perspective_f);
                camera->perspective_f_valid = TRUE;
            }
            perspective_f = camera->perspective_f;
        }
        else
        {
            ndsRendererAdapterMvpPerspectiveF(cobj, local_perspective_f);
        }
    }
    if ((kind == NDS_RENDERER_ADAPTER_MVP_RECALC_PERSP_SCA_KIND) ||
        (kind == nGCMatrixKind46) ||
        (kind == NDS_RENDERER_ADAPTER_EF_GROUND_BILLBOARD_KIND))
    {
        /* gGCScaleX is a TREE accumulator in the source: every matrix with a
         * scale multiplies it (objdisplay.c:590-1122, lbcommon.c:1877) before
         * this billboard reads it, those of the parents and those the DObj has
         * in front of its billboard. So a { TraRotRpyRSca, 46 } is scale.x
         * squared wide and scale.x * scale.y high. The port resets it per DObj
         * and only the joint attach raises it. Until 2026-12-25 the DObj's own
         * matrix was left out, and the parents for all but kind 46: eggs,
         * coins and whatever else has a scale stood there at the wrong size. */
        const DObj *scale_ancestor;

        for (scale_ancestor = dobj;
             (scale_ancestor != NULL) &&
             (scale_ancestor != DOBJ_PARENT_NULL);
             scale_ancestor = scale_ancestor->parent)
        {
            u32 xobj_index;

            for (xobj_index = 0u;
                 xobj_index < (u32)scale_ancestor->xobjs_num;
                 xobj_index++)
            {
                const XObj *xobj = scale_ancestor->xobjs[xobj_index];

                if (xobj == NULL)
                {
                    continue;
                }
                if ((scale_ancestor == dobj) && (xobj->kind == kind))
                {
                    break;
                }
                if ((xobj->kind == nGCMatrixKindTraRotRSca) ||
                    (xobj->kind == nGCMatrixKindTraRotRpyRSca) ||
                    (xobj->kind == nGCMatrixKindTraRotPyrRSca) ||
                    (xobj->kind == nGCMatrixKindSca) ||
                    ((xobj->kind >= nGCMatrixKindRecalcRotPyrRSca) &&
                     (xobj->kind <= nGCMatrixKind50)) ||
                    (xobj->kind ==
                        NDS_RENDERER_ADAPTER_EF_GROUND_BILLBOARD_KIND))
                {
                    sNdsRendererAdapterMvpRecalcScaleX *=
                        scale_ancestor->scale.vec.f.x;
                }
            }
        }
    }
    if (kind == NDS_RENDERER_ADAPTER_MVP_RECALC_PERSP_SCA_KIND)
    {
        /* objdisplay.c:876. Only four elements of the perspective block
         * survive, each scaled: [0][0] and [2][2]/[2][3] by gGCScaleX *
         * scale.x, [1][1] by gGCScaleX * scale.y.
         *
         * diag(sx, sy, sx) * Persp reproduces those four writes and nothing
         * else, because syMatrixPerspFast leaves every off-diagonal of rows 0-2
         * at zero.
         *
         * Both factors are formed in FLOAT first, exactly as source does, so
         * the guard-size term (see sNdsRendererAdapterMvpRecalcScaleX) is not
         * quantized twice. */
        if ((ndsRendererAdapterFloatPow2ToS32(
                 sNdsRendererAdapterMvpRecalcScaleX * dobj->scale.vec.f.x,
                 12u, &scale_x) == FALSE) ||
            (ndsRendererAdapterFloatPow2ToS32(
                 sNdsRendererAdapterMvpRecalcScaleX * dobj->scale.vec.f.y,
                 12u, &scale_y) == FALSE))
        {
            gNdsRendererAdapterCustom47RejectCount++;
            return;
        }
        ndsMvpScaleRows(perspective, scale_x, scale_y, &source_orientation);
    }
    else if (kind == nGCMatrixKindRecalcRotRpyR)
    {
        source_orientation = *perspective;
    }
    else if (kind == nGCMatrixKind48)
    {
        f32 parent_scale_x;
        NDSRendererAdapterMvpMod1Q local_mod1;
        const NDSRendererAdapterMvpMod1Q *mod1 = &local_mod1;

        if (ndsRendererAdapterMvpParentScaleX(dobj, &parent_scale_x) == FALSE)
        {
            gNdsRendererAdapterCustom47RejectCount++;
            *projection_ptr = NULL;
            *modelview_ptr = NULL;
            return;
        }
        /* gmCameraDefaultProcDisplay selects camera matrix mode 3. Its Mod1
         * removes yaw, preserves the vertical eye/target relation, and then
         * multiplies by perspective (objdisplay.c:3094-3118); see
         * ndsRendererAdapterMvpMod1Q. */
        if (camera != NULL)
        {
            if (camera->mod1_valid == FALSE)
            {
                ndsRendererAdapterMvpMod1Q(cobj, &camera->mod1);
                camera->mod1_valid = TRUE;
            }
            mod1 = &camera->mod1;
        }
        else
        {
            ndsRendererAdapterMvpMod1Q(cobj, &local_mod1);
        }
        recalc_scale_x = parent_scale_x * dobj->scale.vec.f.x;
        recalc_scale_y = parent_scale_x * dobj->scale.vec.f.y;
        {
            const u32 sx_bits = ndsFloatBits(recalc_scale_x);
            const u32 sy_bits = ndsFloatBits(recalc_scale_y);
            u32 slot = 0u;
            sb32 cached = FALSE;

            if (ndsRendererAdapterMvpMemoFor(camera))
            {
                for (slot = 0u; slot < sNdsMvpMemo48Count; slot++)
                {
                    if ((sNdsMvpMemo48Key[slot][0] == sx_bits) &&
                        (sNdsMvpMemo48Key[slot][1] == sy_bits))
                    {
                        source_orientation = sNdsMvpMemo48Rows[slot];
                        cached = TRUE;
                        break;
                    }
                }
            }
            if (cached == FALSE)
            {
                ndsRendererAdapterMvpKind48RowsQ(mod1, perspective,
                                                 recalc_scale_x,
                                                 recalc_scale_y,
                                                 &source_orientation);
                if (ndsRendererAdapterMvpMemoFor(camera) &&
                    (sNdsMvpMemo48Count < NDS_MVP_MEMO_48))
                {
                    slot = sNdsMvpMemo48Count++;
                    sNdsMvpMemo48Key[slot][0] = sx_bits;
                    sNdsMvpMemo48Key[slot][1] = sy_bits;
                    sNdsMvpMemo48Rows[slot] = source_orientation;
                }
            }
        }
        sNdsRendererAdapterMvpRecalcScaleX = recalc_scale_x;
    }
    else if ((kind == nGCMatrixKind46) ||
             (kind == NDS_RENDERER_ADAPTER_MVP_RECALC_Z_0X46_KIND))
    {
        /* objdisplay.c:960-1004 (kind 46) and lbcommon.c:1702-1771
         * (custom 0x46).  Both callbacks rewrite rows 0-2 of the CURRENT MVP
         * from gGCMatrixPerspF and leave row 3 alone.  Build those source rows
         * in float, convert once like the source's FTOFIX32 writes, and let the
         * common tail below restore the already-composed translation row.
         *
         * The built-in kind also carries the source's odd gGCScaleX contract:
         * X and Z use prior_scale_x * scale.x, Y uses prior_scale_x * scale.y.
         * Custom 0x46 is the unscaled Z-only version used by Samus Bomb. */
        sb32 orientation_ready = FALSE;

        memset(&source_orientation_f, 0, sizeof(source_orientation_f));
        source_orientation_f[3][3] = 1.0F;

        if (kind == nGCMatrixKind46)
        {
            /* Row core shared above (EF-GROUND seam): the efground lr +/-3
             * drawables reach this arm with the same threading the kind72
             * drawables use. */
            float ef_ground_kind46_rows[3][4];

            {
                const u32 key[4] = {
                    ndsFloatBits(dobj->rotate.vec.f.z),
                    ndsFloatBits(dobj->scale.vec.f.x),
                    ndsFloatBits(dobj->scale.vec.f.y),
                    ndsFloatBits(sNdsRendererAdapterMvpRecalcScaleX)
                };
                const sb32 memo = (ndsRendererAdapterMvpMemoFor(camera) &&
                    (dobj != sNdsRendererAdapterCustom4ARollDObj)) ?
                    TRUE : FALSE;
                u32 slot;

                if (memo != FALSE)
                {
                    for (slot = 0u; slot < sNdsMvpMemo46Count; slot++)
                    {
                        if ((sNdsMvpMemo46Key[slot][0] == key[0]) &&
                            (sNdsMvpMemo46Key[slot][1] == key[1]) &&
                            (sNdsMvpMemo46Key[slot][2] == key[2]) &&
                            (sNdsMvpMemo46Key[slot][3] == key[3]))
                        {
                            union { u32 u; f32 f; } after;

                            after.u = sNdsMvpMemo46AccAfter[slot];
                            sNdsRendererAdapterMvpRecalcScaleX = after.f;
                            source_orientation = sNdsMvpMemo46Rows[slot];
                            orientation_ready = TRUE;
                            break;
                        }
                    }
                }
                if (orientation_ready == FALSE)
                {
                    ndsRendererAdapterEfGroundKind46Rows(perspective_f,
                        dobj->rotate.vec.f.z,
                        dobj->scale.vec.f.x, dobj->scale.vec.f.y,
                        &sNdsRendererAdapterMvpRecalcScaleX,
                        ef_ground_kind46_rows);
                    if (dobj == sNdsRendererAdapterCustom4ARollDObj)
                    {
                        /* These rows just consumed the roll kind 0x4A wrote
                         * during this prepare's world build. Bits, not a
                         * float compare. */
                        u32 roll_bits = ndsFloatBits(dobj->rotate.vec.f.z);

                        sNdsRendererAdapterCustom4ARollDObj = NULL;
                        gNdsRendererAdapterCustom4AWitness[2] = roll_bits;
                        if ((roll_bits & 0x7fffffffu) != 0u)
                        {
                            gNdsRendererAdapterCustom4AWitness[1]++;
                        }
                        DC_FlushRange(
                            (const void *)(uintptr_t)
                                gNdsRendererAdapterCustom4AWitness,
                            sizeof(gNdsRendererAdapterCustom4AWitness));
                    }
                    for (row = 0u; row < 3u; row++)
                    {
                        for (col = 0u; col < 4u; col++)
                        {
                            source_orientation_f[row][col] =
                                ef_ground_kind46_rows[row][col];
                        }
                    }
                    syMatrixF2L(&source_orientation_f, &rotation_mtx);
                    ndsRendererAdapterMtxFromN64(&rotation_mtx,
                                                 &source_orientation);
                    orientation_ready = TRUE;
                    if ((memo != FALSE) &&
                        (sNdsMvpMemo46Count < NDS_MVP_MEMO_46))
                    {
                        slot = sNdsMvpMemo46Count++;
                        sNdsMvpMemo46Key[slot][0] = key[0];
                        sNdsMvpMemo46Key[slot][1] = key[1];
                        sNdsMvpMemo46Key[slot][2] = key[2];
                        sNdsMvpMemo46Key[slot][3] = key[3];
                        sNdsMvpMemo46AccAfter[slot] =
                            ndsFloatBits(sNdsRendererAdapterMvpRecalcScaleX);
                        sNdsMvpMemo46Rows[slot] = source_orientation;
                    }
                }
            }
        }
        else
        {
            /* Only the custom kind reads the Z rotation's sine and cosine;
             * kind 46 used to evaluate them here too and discard them. */
            syMatrixRotRpyRF(&zrot_f, 0.0F, 0.0F, dobj->rotate.vec.f.z);
            cosz = zrot_f[0][0];
            sinz = zrot_f[0][1];
            for (col = 0u; col < 4u; col++)
            {
                source_orientation_f[0][col] =
                    (perspective_f[0][col] * cosz) +
                    (perspective_f[1][col] * sinz);
                source_orientation_f[1][col] =
                    (perspective_f[0][col] * -sinz) +
                    (perspective_f[1][col] * cosz);
                source_orientation_f[2][col] = perspective_f[2][col];
            }
        }
        if (orientation_ready == FALSE)
        {
            syMatrixF2L(&source_orientation_f, &rotation_mtx);
            ndsRendererAdapterMtxFromN64(&rotation_mtx, &source_orientation);
        }
    }
    else if (kind == NDS_RENDERER_ADAPTER_EF_GROUND_BILLBOARD_KIND)
    {
        /* func_ovl0_800CAB48 (lbcommon.c:1852-1932): persp rows x rotX/rotY,
         * rows 0+2 by scalex (the threaded global *= scale.x), row 1 by
         * scaley (scale.y * the pre-mutation global). Rows core shared above;
         * convert once like the source's FTOFIX32 writes, and let the common
         * tail below restore the already-composed translation row. */
        float ef_ground_rows[3][4];

        ndsRendererAdapterEfGroundBillboardRows(perspective_f,
            dobj->rotate.vec.f.x, dobj->rotate.vec.f.y,
            dobj->scale.vec.f.x, dobj->scale.vec.f.y,
            &sNdsRendererAdapterMvpRecalcScaleX, ef_ground_rows);
        memset(&source_orientation_f, 0, sizeof(source_orientation_f));
        source_orientation_f[3][3] = 1.0F;
        for (row = 0u; row < 3u; row++)
        {
            for (col = 0u; col < 4u; col++)
            {
                source_orientation_f[row][col] = ef_ground_rows[row][col];
            }
        }
        syMatrixF2L(&source_orientation_f, &rotation_mtx);
        ndsRendererAdapterMtxFromN64(&rotation_mtx, &source_orientation);
    }
    else
    {
        /* func_ovl0_800CA5C8: RotRpyR(x, y, 0) * gGCMatrixPerspF. */
        syMatrixRotRpyR(&rotation_mtx,
                        dobj->rotate.vec.f.x,
                        dobj->rotate.vec.f.y,
                        0.0F);
        ndsRendererAdapterMtxFromN64(&rotation_mtx, &rotation);
        ndsRendererMtxMul20p12(
            &rotation, perspective, &source_orientation);
    }
    for (row = 0u; row < 3u; row++)
    {
        for (col = 0u; col < 4u; col++)
        {
            composed.m[row][col] = source_orientation.m[row][col];
        }
    }
    for (col = 0u; col < 4u; col++)
    {
        if (composed.m[3][col] != translate[col])
        {
            gNdsRendererAdapterCustom47TranslationMismatchCount++;
            composed.m[3][col] = translate[col];
        }
    }
    *modelview = composed;
    *modelview_ptr = modelview;
    *projection_ptr = NULL;
    gNdsRendererAdapterCustom47LastTranslateX20p12 =
        (u32)modelview->m[3][0];
    gNdsRendererAdapterCustom47LastTranslateY20p12 =
        (u32)modelview->m[3][1];
    gNdsRendererAdapterCustom47LastTranslateZ20p12 =
        (u32)modelview->m[3][2];
    gNdsRendererAdapterCustom47AppliedCount++;
}

/* Cycle 99, charter section 3.12: the baked fighter draw plan holds DObj and
 * loaded-file pointers, so it is re-derived at every scene entry -- including a
 * START-restart out of Results -- and never trusted across one. Defined with
 * the plan itself, next to the draw. */
static void ndsFighterDrawPlanInvalidate(void);

/* The last world that ended in a link which is no plain transform
 * (ndsRendererAdapterBuildDObjWorldMatrix). */
static struct
{
    const DObj *dobj;
    const GObj *camera;         /* what the billboard kinds face */
    u32 frame;
    f32 recalc_scale_x;         /* what a fighter's joint leaves beside it */
    NDSRendererMatrix20p12 world;
} sNdsRendererAdapterLinkWorld;

static void ndsRendererAdapterResetSceneCaches(void)
{
    ndsRendererResetNativeStageValidationCache();
#if NDS_STAGE_SECTOR
    gNdsSectorArwingBasisDecline = 0u;
#endif
    ndsFighterDrawPlanInvalidate();
    sNdsRendererAdapterCameraCacheFrame = 0u;
    sNdsRendererAdapterCameraCacheCount = 0u;
    sNdsRendererAdapterLinkWorld.dobj = NULL;
    memset(&sNdsRendererAdapterNativeStageWorkspace, 0,
           sizeof(sNdsRendererAdapterNativeStageWorkspace));
}

/* ---------------------------------------------------------------------------
 * The world of a DObj outside the fighters' and the stage's own lists: its
 * chain from the root down, each link's local before its parent's world.
 *
 * Nearly all of them -- items, weapons, effects -- hang one or two links deep
 * on plain transforms and move every frame, so nothing is kept of those: a
 * plain link is built in integers, with the bits its N64 matrix would come to
 * (nds_dobj_local.h). A link that is something else -- held by a fighter, a
 * source matrix, two transforms -- goes through that form, ~2K ticks, and the
 * world it ends in stays for the lists that follow it in the frame: the parts
 * of a held item, or of an Arwing, all hang under one. */

#define NDS_DIRECT_WORLD_NOT 0xffu

#if NDS_TICK_HUD
/* Worlds built, and the links among them that took the N64's form; and (lab,
 * poke Verify 1) worlds built a second time in that form alone, those that
 * differed. */
volatile u32 gNdsDirectWorldCount[2];
volatile u32 gNdsDirectWorldVerify;
volatile u32 gNdsDirectWorldVerified[2];
#endif

/* NDS_DOBJ_LOCAL_*, 0 for a link that leaves its parent's world as it is: the
 * rules of ndsRendererAdapterBuildDObjLocalMatrix. */
static u32 ndsRendererAdapterDirectParts(const DObj *dobj)
{
    u32 parts = 0u;
    u32 recalc = FALSE;
    u32 i;

    for (i = 0u; i < dobj->xobjs_num; i++)
    {
        const XObj *xobj = dobj->xobjs[i];
        u32 one;

        if (xobj == NULL)
        {
            continue;
        }
        switch (xobj->kind)
        {
        case nGCMatrixKindTra:
            one = NDS_DOBJ_LOCAL_TRA;
            break;
        case nGCMatrixKindRotRpyR:
            one = NDS_DOBJ_LOCAL_ROT;
            break;
        case nGCMatrixKindTraRotRpyR:
            one = NDS_DOBJ_LOCAL_TRA | NDS_DOBJ_LOCAL_ROT;
            break;
        case nGCMatrixKindTraRotRpyRSca:
            one = NDS_DOBJ_LOCAL_TRA | NDS_DOBJ_LOCAL_ROT | NDS_DOBJ_LOCAL_SCA;
            break;
        default:
            if (ndsRendererAdapterIsMvpRecalcKind(xobj->kind) != FALSE)
            {
                recalc = TRUE;
                continue;
            }
            if (ndsRendererAdapterRecalcXObjSuperseded(dobj, i) != FALSE)
            {
                continue;
            }
            return NDS_DIRECT_WORLD_NOT;
        }
        if (parts != 0u)
        {
            return NDS_DIRECT_WORLD_NOT;
        }
        parts = one;
    }
    return ((parts != 0u) || (recalc != FALSE)) ? parts : NDS_DIRECT_WORLD_NOT;
}

/* `source_form` (lab): every link in the N64's form, nothing kept. */
static inline __attribute__((always_inline)) sb32
ndsRendererAdapterComposeDObjWorld(DObj *dobj, NDSRendererMatrix20p12 *out,
                                   const u32 source_form)
{
    DObj *chain[NDS_RENDERER_ADAPTER_DOBJ_PARENT_MAX];
    u8 parts[NDS_RENDERER_ADAPTER_DOBJ_PARENT_MAX];
    DObj *cursor;
    u32 depth = 0u;
    u32 placed = FALSE;

    for (cursor = dobj; (cursor != NULL) && (cursor != DOBJ_PARENT_NULL);
         cursor = cursor->parent)
    {
        if (depth == NDS_RENDERER_ADAPTER_DOBJ_PARENT_MAX)
        {
            return FALSE;
        }
        parts[depth] = (source_form != FALSE) ? NDS_DIRECT_WORLD_NOT :
            (u8)ndsRendererAdapterDirectParts(cursor);
        if ((source_form == FALSE) && (parts[depth] == NDS_DIRECT_WORLD_NOT) &&
            (sNdsRendererAdapterLinkWorld.dobj == cursor) &&
            (sNdsRendererAdapterLinkWorld.frame == gNdsRendererProfileFrameCount) &&
            (sNdsRendererAdapterLinkWorld.camera == gGCCurrentCamera))
        {
            ndsRendererMatrixCopy20p12(out, &sNdsRendererAdapterLinkWorld.world);
            sNdsRendererAdapterMvpRecalcScaleX =
                sNdsRendererAdapterLinkWorld.recalc_scale_x;
            placed = TRUE;
            break;
        }
        chain[depth++] = cursor;
    }
    while (depth-- != 0u)
    {
        DObj *link = chain[depth];
        NDSRendererMatrix20p12 local;
        /* The first local is its own world. */
        NDSRendererMatrix20p12 *to = (placed != FALSE) ? &local : out;

        if (parts[depth] == 0u)
        {
            continue;
        }
        if (parts[depth] != NDS_DIRECT_WORLD_NOT)
        {
            ndsDObjLocalBuild(&link->translate.vec.f.x, &link->rotate.vec.f.x,
                              &link->scale.vec.f.x, parts[depth], to->m);
        }
        else
        {
            (void)ndsRendererAdapterBuildDObjLocalMatrix(link, to);
        }
        if (placed != FALSE)
        {
            ndsRendererMtxMulAffine20p12(&local, out, out);
        }
        placed = TRUE;
        if ((source_form == FALSE) && (parts[depth] == NDS_DIRECT_WORLD_NOT))
        {
#if NDS_TICK_HUD
            gNdsDirectWorldCount[1]++;
#endif
            sNdsRendererAdapterLinkWorld.dobj = link;
            sNdsRendererAdapterLinkWorld.camera = gGCCurrentCamera;
            sNdsRendererAdapterLinkWorld.frame = gNdsRendererProfileFrameCount;
            sNdsRendererAdapterLinkWorld.recalc_scale_x =
                sNdsRendererAdapterMvpRecalcScaleX;
            ndsRendererMatrixCopy20p12(&sNdsRendererAdapterLinkWorld.world, out);
        }
    }
    if (placed == FALSE)
    {
        ndsRendererAdapterMtxIdentity20p12(out);
    }
    return TRUE;
}

static sb32 __attribute__((noinline))
ndsRendererAdapterBuildDObjWorldMatrix(DObj *dobj, NDSRendererMatrix20p12 *out)
{
    if (ndsRendererAdapterComposeDObjWorld(dobj, out, FALSE) == FALSE)
    {
        return FALSE;
    }
#if NDS_TICK_HUD
    gNdsDirectWorldCount[0]++;
    if (gNdsDirectWorldVerify != 0u)
    {
        NDSRendererMatrix20p12 source;

        gNdsDirectWorldVerified[0]++;
        if ((ndsRendererAdapterComposeDObjWorld(dobj, &source, TRUE) == FALSE) ||
            (memcmp(&source, out, sizeof(source)) != 0))
        {
            gNdsDirectWorldVerified[1]++;
        }
    }
#endif
    return TRUE;
}

static sb32 ndsRendererAdapterBuildCameraMatrices(
    CObj *cobj,
    NDSRendererMatrix20p12 *projection,
    u32 *projection_valid,
    NDSRendererMatrix20p12 *modelview,
    u32 *modelview_valid,
    s32 *billboard_right_q12,
    s32 *billboard_up_q12,
    u32 *billboard_basis_valid,
    NDSRendererAdapterParticleCamera *particle)
{
    NDSRendererMatrix20p12 incoming;
    XObj *xobj;
    Mtx mtx;
    u32 i;

    if ((projection == NULL) || (projection_valid == NULL) ||
        (modelview == NULL) || (modelview_valid == NULL))
    {
        return FALSE;
    }

    *projection_valid = FALSE;
    *modelview_valid = FALSE;
    if (particle != NULL) { particle->valid = FALSE; }
    if (billboard_basis_valid != NULL)
    {
        *billboard_basis_valid = FALSE;
    }

    if (cobj == NULL)
    {
        return FALSE;
    }
    if (cobj->xobjs_num <= 0)
    {
        return FALSE;
    }

    for (i = 0u; i < (u32)cobj->xobjs_num; i++)
    {
        xobj = cobj->xobjs[i];
        if (xobj == NULL)
        {
            continue;
        }

        switch (xobj->kind)
        {
        case NDS_RENDERER_ADAPTER_GM_CAMERA_MTX_KIND:
        {
            LookAt look_at;
            NDSRendererMatrix20p12 lookat_local;
            NDSRendererMatrix20p12 persp_local;
            /* A camera of this matrix alone keeps its two factors. */
            const sb32 keep = ((particle != NULL) && (cobj->xobjs_num == 1)) ? TRUE : FALSE;
            NDSRendererMatrix20p12 *const lookat = (keep != FALSE) ? &particle->modelview : &lookat_local;
            NDSRendererMatrix20p12 *const persp = (keep != FALSE) ? &particle->projection : &persp_local;

            ndsRendererAdapterCameraLookAtReflect(
                lookat, &look_at,
                cobj->vec.eye.x, cobj->vec.eye.y,
                cobj->vec.eye.z, cobj->vec.at.x,
                cobj->vec.at.y, cobj->vec.at.z,
                cobj->vec.up.x, cobj->vec.up.y,
                cobj->vec.up.z);
            if ((billboard_right_q12 != NULL) &&
                (billboard_up_q12 != NULL) &&
                (billboard_basis_valid != NULL))
            {
                billboard_right_q12[0] = lookat->m[0][0];
                billboard_right_q12[1] = lookat->m[1][0];
                billboard_right_q12[2] = lookat->m[2][0];
                billboard_up_q12[0] = lookat->m[0][1];
                billboard_up_q12[1] = lookat->m[1][1];
                billboard_up_q12[2] = lookat->m[2][1];
                *billboard_basis_valid = TRUE;
            }
            ndsRendererAdapterCameraPerspFast(
                persp, &cobj->projection.persp.norm,
                cobj->projection.persp.fovy,
                cobj->projection.persp.aspect,
                cobj->projection.persp.near,
                cobj->projection.persp.far,
                cobj->projection.persp.scale);
            if (keep != FALSE)
            {
                particle->valid = TRUE;
            }
            ndsRendererMtxMul20p12(lookat, persp, projection);
            *projection_valid = TRUE;
            break;
        }
        case nGCMatrixKindPerspFastF:
            ndsRendererAdapterCameraPerspFast(
                projection, &cobj->projection.persp.norm,
                cobj->projection.persp.fovy,
                cobj->projection.persp.aspect,
                cobj->projection.persp.near,
                cobj->projection.persp.far,
                cobj->projection.persp.scale);
            *projection_valid = TRUE;
            break;
        case nGCMatrixKindPerspF:
            syMatrixPersp(&mtx, &cobj->projection.persp.norm,
                          cobj->projection.persp.fovy,
                          cobj->projection.persp.aspect,
                          cobj->projection.persp.near,
                          cobj->projection.persp.far,
                          cobj->projection.persp.scale);
            ndsRendererAdapterMtxFromN64(&mtx, projection);
            *projection_valid = TRUE;
            break;
        case nGCMatrixKindOrtho:
            syMatrixOrtho(&mtx,
                          cobj->projection.ortho.l,
                          cobj->projection.ortho.r,
                          cobj->projection.ortho.b,
                          cobj->projection.ortho.t,
                          cobj->projection.ortho.n,
                          cobj->projection.ortho.f,
                          cobj->projection.ortho.scale);
            ndsRendererAdapterMtxFromN64(&mtx, projection);
            *projection_valid = TRUE;
            break;
        case 6:
        case 7:
            syMatrixLookAt(&mtx,
                           cobj->vec.eye.x, cobj->vec.eye.y,
                           cobj->vec.eye.z, cobj->vec.at.x,
                           cobj->vec.at.y, cobj->vec.at.z,
                           cobj->vec.up.x, cobj->vec.up.y,
                           cobj->vec.up.z);
            ndsRendererAdapterMtxFromN64(&mtx, &incoming);
            if (xobj->kind == 6)
            {
                ndsRendererAdapterMulBefore(projection, &incoming,
                                            projection_valid);
            }
            else
            {
                *modelview = incoming;
                *modelview_valid = TRUE;
            }
            break;
        case 8:
        case 9:
            syMatrixModLookAt(&mtx,
                              cobj->vec.eye.x, cobj->vec.eye.y,
                              cobj->vec.eye.z, cobj->vec.at.x,
                              cobj->vec.at.y, cobj->vec.at.z,
                              cobj->vec.up.x, 0.0F, 1.0F, 0.0F);
            ndsRendererAdapterMtxFromN64(&mtx, &incoming);
            if (xobj->kind == 8)
            {
                ndsRendererAdapterMulBefore(projection, &incoming,
                                            projection_valid);
            }
            else
            {
                *modelview = incoming;
                *modelview_valid = TRUE;
            }
            break;
        case 10:
        case 11:
            syMatrixModLookAt(&mtx,
                              cobj->vec.eye.x, cobj->vec.eye.y,
                              cobj->vec.eye.z, cobj->vec.at.x,
                              cobj->vec.at.y, cobj->vec.at.z,
                              cobj->vec.up.x, 0.0F, 0.0F, 1.0F);
            ndsRendererAdapterMtxFromN64(&mtx, &incoming);
            if (xobj->kind == 10)
            {
                ndsRendererAdapterMulBefore(projection, &incoming,
                                            projection_valid);
            }
            else
            {
                *modelview = incoming;
                *modelview_valid = TRUE;
            }
            break;
        case 12:
        case 13:
        case 14:
        case 15:
        case 16:
        case 17:
        {
            /* objdisplay.c:2950-2983: the Reflect forms of 6-11 -- the same
             * view, plus the LookAt texgen reads
             * (ndsRendererAdapterCurrentLookAt). The 1P intro's stage cameras
             * are kind 15; without this arm their fighters had a projection
             * and no view and drew off screen. */
            LookAt look_at;

            ndsRendererAdapterReflectCameraView(cobj, (u32)xobj->kind, &mtx,
                                                &look_at);
            ndsRendererAdapterMtxFromN64(&mtx, &incoming);
            if ((xobj->kind & 1u) == 0u)
            {
                ndsRendererAdapterMulBefore(projection, &incoming,
                                            projection_valid);
            }
            else
            {
                *modelview = incoming;
                *modelview_valid = TRUE;
            }
            break;
        }
        default:
            break;
        }
    }

    return ((*projection_valid != 0u) || (*modelview_valid != 0u)) ?
        TRUE : FALSE;
}

static void ndsRendererAdapterBuildDefaultBattleCameraMatrices(
    NDSRendererMatrix20p12 *projection,
    u32 *projection_valid,
    NDSRendererMatrix20p12 *modelview,
    u32 *modelview_valid)
{
    u16 norm = 0u;
    Mtx mtx;

    if ((projection == NULL) || (projection_valid == NULL) ||
        (modelview == NULL) || (modelview_valid == NULL))
    {
        return;
    }

    ndsRendererAdapterCameraPerspFast(projection, &norm, 38.0F, 15.0F / 11.0F,
                                      256.0F, 39936.0F, 1.0F);
    *projection_valid = TRUE;

    syMatrixLookAt(&mtx,
                   0.0F, 300.0F, 1600.0F,
                   0.0F, 300.0F, 0.0F,
                   0.0F, 1.0F, 0.0F);
    ndsRendererAdapterMtxFromN64(&mtx, modelview);
    *modelview_valid = TRUE;
}

/* P2-2p8 (2026-10-04): the stage prepare's split camera from this frame's
 * camera cache. The 0x4C producer in ndsRendererAdapterBuildCameraMatrices
 * keeps look-at and perspective apart for the particle pass, and they are the
 * same two calls on the same CObj that
 * ndsRendererAdapterBuildHwStageCameraMatrices makes -- so the stage
 * built the battle camera twice a frame (gate STG P50 -1.3K without the
 * second build). Valid only for the frame that filled the entry. */

static sb32 ndsRendererAdapterStageCameraFromFrameCache(
    const CObj *cobj,
    NDSRendererMatrix20p12 *projection,
    NDSRendererMatrix20p12 *modelview)
{
    u32 i;

    if ((cobj == NULL) ||
        (sNdsRendererAdapterCameraCacheFrame != gNdsRendererProfileFrameCount))
    {
        return FALSE;
    }
    for (i = 0u; i < sNdsRendererAdapterCameraCacheCount; i++)
    {
        const NDSRendererAdapterCameraCacheEntry *entry =
            &sNdsRendererAdapterCameraCache[i];

        if ((entry->cobj == cobj) && (entry->particle.valid != FALSE))
        {
            MTXCOPY(projection, &entry->particle.projection);
            MTXCOPY(modelview, &entry->particle.modelview);
            return TRUE;
        }
    }
    return FALSE;
}

static sb32 ndsRendererAdapterBuildHwStageCameraMatrices(
    CObj *cobj,
    NDSRendererMatrix20p12 *projection,
    NDSRendererMatrix20p12 *modelview)
{
    LookAt look_at;
    u32 i;

    if ((cobj == NULL) || (projection == NULL) || (modelview == NULL))
    {
        return FALSE;
    }
    for (i = 0u; i < (u32)cobj->xobjs_num; i++)
    {
        if ((cobj->xobjs[i] == NULL) ||
            (cobj->xobjs[i]->kind != NDS_RENDERER_ADAPTER_GM_CAMERA_MTX_KIND))
        {
            continue;
        }
        ndsRendererAdapterCameraLookAtReflect(
            modelview, &look_at,
            cobj->vec.eye.x, cobj->vec.eye.y,
            cobj->vec.eye.z, cobj->vec.at.x,
            cobj->vec.at.y, cobj->vec.at.z,
            cobj->vec.up.x, cobj->vec.up.y,
            cobj->vec.up.z);
        ndsRendererAdapterCameraPerspFast(
            projection, &cobj->projection.persp.norm,
            cobj->projection.persp.fovy,
            cobj->projection.persp.aspect,
            cobj->projection.persp.near,
            cobj->projection.persp.far,
            cobj->projection.persp.scale);
        return TRUE;
    }
    return FALSE;
}
