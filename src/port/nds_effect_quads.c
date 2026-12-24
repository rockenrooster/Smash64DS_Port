/* The hit effects that are one quad each (nds/nds_effect_quads.h). In the
 * source all five descriptors draw with lbCommonDObjScaleXProcDisplay on link
 * 15 or 18, between efDisplayMakeCLD's and efDisplayMakeXLU's states: no depth
 * is compared, so they lie over the fighters, and under link 18's particles,
 * whose pass comes last. Their DObj trees, tracks and lives are the source's.
 * Here their display procs only note them, and that pass draws them in its own
 * batch: at link 15 the renderer still waited for the fighters' DMA, and a
 * batch of their own cost more than eight of the quads. */

#include <ft/fighter.h>
#include <sys/obj.h>
#include <sys/objman.h>

#include <nds/nds_effect_quads.h>
#include <nds/nds_effects.h>
#include <nds/nds_renderer.h>
#include <nds/nds_startup.h>

int ndsJointWorldMatrix(DObj *joint, s32 m[4][4], f32 *row0);
volatile u32 gNdsEffectQuadDrawCount;
volatile u32 gNdsEffectQuadMissCount;

/* What waits for the pass: of which frame and camera, and each GObj with its
 * kind in the two bits its address leaves free. The effect pool has no more. */
#define NDS_EFFECT_QUADS_MAX 38u
static uintptr_t sNdsEffectQuads[NDS_EFFECT_QUADS_MAX];
static u32 sNdsEffectQuadCount;
static u32 sNdsEffectQuadFrame;
static const GObj *sNdsEffectQuadCamera;

u32 ndsEffectQuadsPending(void)
{
    return ((sNdsEffectQuadFrame == gNdsRendererProfileFrameCount) &&
            (sNdsEffectQuadCamera == gGCCurrentCamera)) ?
        sNdsEffectQuadCount : 0u;
}

static void ndsEffectQuadNote(const GObj *gobj, u32 kind, u32 sheet)
{
    u32 count = ndsEffectQuadsPending();

    if (((gNdsEffectSheetsScene != gNdsTaskmanHeapGeneration) ||
         (((gNdsEffectSheetsResident >> sheet) & 1u) == 0u)) &&
        (ndsRendererHardwarePrepareEffectSheet(sheet) == FALSE))
    {
        gNdsEffectQuadMissCount++;
        return;
    }
    if (count < NDS_EFFECT_QUADS_MAX)
    {
        sNdsEffectQuads[count] = (uintptr_t)gobj | kind;
        sNdsEffectQuadCount = count + 1u;
        sNdsEffectQuadFrame = gNdsRendererProfileFrameCount;
        sNdsEffectQuadCamera = gGCCurrentCamera;
    }
}

void ndsEffectOrbProcDisplay(GObj *effect_gobj)
{
    ndsEffectQuadNote(effect_gobj, nNDSEffectQuadOrb, NDS_EFFECT_SHEET_SMALL);
}

void ndsEffectSparkProcDisplay(GObj *effect_gobj)
{
    ndsEffectQuadNote(effect_gobj, nNDSEffectQuadSpark, NDS_EFFECT_SHEET_SPARK);
}

void ndsEffectShockProcDisplay(GObj *effect_gobj)
{
    ndsEffectQuadNote(effect_gobj, nNDSEffectQuadShock, NDS_EFFECT_SHEET_SMALL);
}

void ndsEffectFireProcDisplay(GObj *effect_gobj)
{
    ndsEffectQuadNote(effect_gobj, nNDSEffectQuadFire, NDS_EFFECT_SHEET_FIRE);
}

/* A vector of length one, Q12; FALSE for none. */
static NDS_COLD sb32 ndsEffectQuadUnit(const Vec3f *from, s32 to[3])
{
    const f32 length = sqrtf((from->x * from->x) + (from->y * from->y) +
                             (from->z * from->z));

    if (length == 0.0F)
    {
        return FALSE;
    }
    to[0] = (s32)((from->x * 4096.0F) / length);
    to[1] = (s32)((from->y * 4096.0F) / length);
    to[2] = (s32)((from->z * 4096.0F) / length);
    return TRUE;
}

/* The fire spark's root, matrix kinds 0x50, 0x49 and 0x12: at the joint, its y
 * axis along the joint's x axis, its x axis across that and the camera's line
 * of sight (func_ovl0_800CB140), and the root's own translate in that frame. */
static NDS_COLD sb32 ndsEffectQuadAtJoint(const DObj *root, s32 basis[2][3],
                                          s32 center_q8[3])
{
    DObj *joint = root->user_data.p;
    CObj *cobj = CObjGetStruct(gGCCurrentCamera);
    s32 world[4][4];
    Vec3f along;
    Vec3f sight;
    Vec3f across;
    u32 i;

    if ((joint == NULL) || (joint == DOBJ_PARENT_NULL) ||
        (ndsJointWorldMatrix(joint, world, NULL) == 0))
    {
        return FALSE;
    }
    along.x = (f32)world[0][0];
    along.y = (f32)world[0][1];
    along.z = (f32)world[0][2];
    sight.x = cobj->vec.eye.x - cobj->vec.at.x;
    sight.y = cobj->vec.eye.y - cobj->vec.at.y;
    sight.z = cobj->vec.eye.z - cobj->vec.at.z;
    across.x = (along.y * sight.z) - (along.z * sight.y);
    across.y = (along.z * sight.x) - (along.x * sight.z);
    across.z = (along.x * sight.y) - (along.y * sight.x);
    if ((ndsEffectQuadUnit(&along, basis[1]) == FALSE) ||
        (ndsEffectQuadUnit(&across, basis[0]) == FALSE))
    {
        return FALSE;
    }
    for (i = 0u; i < 3u; i++)
    {
        center_q8[i] = (world[3][i] >> 4) +
            (s32)(((root->translate.vec.f.x * (f32)basis[0][i]) +
                   (root->translate.vec.f.y * (f32)basis[1][i])) / 16.0F);
    }
    return TRUE;
}

/* One effect's quad, from the tree its tracks have moved. */
static inline __attribute__((always_inline, target("arm"))) sb32
ndsEffectQuadMake(const GObj *gobj, u32 kind, const u16 *half,
                  const s32 eye[3], NDSEffectQuad *quad)
{
    const DObj *root = DObjGetStruct(gobj);
    const DObj *dobj;
    NDSEffectQuadAxes axes = { { 4096, 0 }, { 0, 4096 } };
    s32 basis[2][3];
    u32 i;

    if ((root == NULL) || ((root->flags & DOBJ_FLAG_HIDDEN) != 0u))
    {
        return FALSE;
    }
    for (dobj = root; ; dobj = dobj->child)
    {
        const u32 turn = ndsArmBits(dobj->rotate.vec.f.z);
        const u32 scale_x = ndsArmBits(dobj->scale.vec.f.x);
        const u32 scale_y = ndsArmBits(dobj->scale.vec.f.y);
        s32 sine;
        s32 cosine;

        if ((ndsArmBelow(turn, 12u) & ndsArmBelow(scale_x, 3u) &
             ndsArmBelow(scale_y, 3u)) == 0u)
        {
            return FALSE;
        }
        ndsArmSinCos(half, ndsArmAngleIndex(turn), FALSE, &sine, &cosine);
        ndsEffectQuadTurn(&axes, sine, cosine,
                          ndsArmFixed(scale_x, NDS_ARM_BIAS(12u)),
                          ndsArmFixed(scale_y, NDS_ARM_BIAS(12u)));
        if (dobj->child == NULL)
        {
            break;
        }
    }
    if ((dobj->flags & DOBJ_FLAG_HIDDEN) != 0u)
    {
        return FALSE;
    }
    if (kind == nNDSEffectQuadFire)
    {
        if (ndsEffectQuadAtJoint(root, basis, quad->center_q8) == FALSE)
        {
            return FALSE;
        }
    }
    else
    {
        s32 sight[3];

        for (i = 0u; i < 3u; i++)
        {
            const u32 at = ndsArmBits((&root->translate.vec.f.x)[i]);

            quad->center_q8[i] = ndsArmFixed(at, NDS_ARM_BIAS(8u));
            sight[i] = (quad->center_q8[i] >> 8) - eye[i];
            if ((ndsArmBelow(at, 15u) == 0u) || (sight[i] < -32767) ||
                (sight[i] > 32767))
            {
                return FALSE;
            }
        }
        if (ndsEffectQuadFacing(sight, basis) == FALSE)
        {
            return FALSE;
        }
    }
    ndsEffectQuadShape(quad, kind,
                       (dobj->mobj != NULL) ? dobj->mobj->texture_id_curr : 0u,
                       &axes, (const s32 (*)[3])basis);
    return TRUE;
}

/* The pass has its camera. A few quads at a time are made, then sent: the two
 * halves fit the instruction cache one after the other, not together. The
 * sparks' sheet goes from the front and the rest from the back, which saves
 * the packet a new material with nearly every quad. */
#define NDS_EFFECT_QUADS_A_TIME 8u
void __attribute__((noinline, target("arm"), optimize("Os")))
ndsEffectQuadsSubmit(void)
{
    const CObj *cobj = CObjGetStruct(gGCCurrentCamera);
    const u16 *half = ndsFtrLeanSinTable();
    const s32 eye[3] = {
        (s32)cobj->vec.eye.x, (s32)cobj->vec.eye.y, (s32)cobj->vec.eye.z
    };
    NDSEffectQuad quads[NDS_EFFECT_QUADS_A_TIME];
    u32 next = 0u;

    while (next < sNdsEffectQuadCount)
    {
        u32 front = 0u;
        u32 back = NDS_EFFECT_QUADS_A_TIME;

        for (; (next < sNdsEffectQuadCount) && (front < back); next++)
        {
            const u32 kind = (u32)sNdsEffectQuads[next] & 3u;
            NDSEffectQuad *quad = (kind == nNDSEffectQuadSpark) ?
                &quads[front] : &quads[back - 1u];

            if (ndsEffectQuadMake((const GObj *)(sNdsEffectQuads[next] & ~3u),
                                  kind, half, eye, quad) == FALSE)
            {
                gNdsEffectQuadMissCount++;
            }
            else if (kind == nNDSEffectQuadSpark)
            {
                front++;
            }
            else
            {
                back--;
            }
        }
        ndsRendererSubmitEffectQuads(quads, front);
        ndsRendererSubmitEffectQuads(&quads[back],
                                     NDS_EFFECT_QUADS_A_TIME - back);
        gNdsEffectQuadDrawCount += front + NDS_EFFECT_QUADS_A_TIME - back;
    }
    sNdsEffectQuadCount = 0u;
}
