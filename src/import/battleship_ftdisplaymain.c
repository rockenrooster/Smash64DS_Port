#include <ft/fighter.h>
#include <if/interface.h>
#include <nds/nds_fighter_display.h>
#include <sys/objman.h>
#include <sys/taskman.h>
#include "../../decomp/BattleShip-main/decomp/src/sys/objdisplay.h"

/* Vtx_t / Vtx_tn / Vtx come from the shared <PR/gbi.h>, whose F3DEX2
 * gSPVertex / gSP2Triangles packets carry them by address. A local copy
 * hard-redefines the header, so none is kept here. */

#ifndef DObjGetStruct
#define DObjGetStruct(gobj) ((DObj *)((gobj)->obj))
#endif
#ifndef CObjGetStruct
#define CObjGetStruct(gobj) ((CObj *)((gobj)->obj))
#endif

extern GObj *gGMCameraGObj;
extern Mtx44f gGMCameraMatrix;

extern Vec3f gLBCommonScale;
extern s32 gcPrepDObjMatrix(Gfx **dls, DObj *dobj);
extern void gcDrawMObjForDObj(DObj *dobj, Gfx **dls);
extern sb32 gmCameraCheckTargetInBounds(f32 pos_x, f32 pos_y);
extern void func_ovl2_800EB924(CObj *cobj, Mtx44f matrix, Vec3f *pos,
                               f32 *dist_x, f32 *dist_y);

#define LIGHT_1 1
#define LIGHT_2 2
/* Preserve the source GBI encodings before the narrow port header stubs them. */
#undef G_CYC_1CYCLE
#define G_CYC_1CYCLE 0x00000000u
#define G_CYC_2CYCLE 0x00100000u
#define G_ON 1
/* G_TX_NOMIRROR comes from the shared header (same 0 word). */
#define G_RM_PASS 0x0c080000u
#define G_RM_FOG_PRIM_A 0xc4000000u
/* G_RM_AA_ZB_TEX_EDGE / TEX_EDGE2 come from the shared header (real words);
 * the local zeros hid them. They feed only the still-stubbed static
 * gsDPSetRenderMode, so this changes no emitted word. */
#undef G_RM_AA_ZB_OPA_SURF
#define G_RM_AA_ZB_OPA_SURF 0x00442078u
#undef G_RM_AA_ZB_OPA_SURF2
#define G_RM_AA_ZB_OPA_SURF2 0x00112078u
#undef G_RM_AA_ZB_XLU_SURF2
#define G_RM_AA_ZB_XLU_SURF2 0x001049d8u
#define GBL_c1(...) 0
#define GBL_c2(...) 0
#define AA_EN 0
#define Z_UPD 0
#define IM_RD 0
#define CLR_ON_CVG 0
#define CVG_DST_WRAP 0
#define ZMODE_OPA 0
#define FORCE_BL 0
#define G_BL_CLR_IN 0
#define G_BL_A_IN 0
#define G_BL_CLR_MEM 0
#define G_BL_1MA 0

/* gsDPSetCycleType comes from the shared header (real F3DEX2 word pair). */
#define gsSPLightColor(...) { 0 }
#define gsDPSetCombineLERP(...) { 0 }
#define gsSPTexture(...) { 0 }
#define gsDPSetTextureImage(...) { 0 }
#define gsDPSetTile(...) { 0 }
#define gsDPLoadSync(...) { 0 }
#define gsDPLoadBlock(...) { 0 }
#define gsDPSetTileSize(...) { 0 }
#define gsSPVertex(...) { 0 }
#define gsSP1Triangle(...) { 0 }
#define gsSP2Triangles(...) { 0 }
#define gsDPSetEnvColor(...) { 0 }
#undef gsSPClearGeometryMode
#define gsSPClearGeometryMode(...) { 0 }

/* gSPVertex / gSP2Triangles come from the shared header (real F3DEX2
 * packets). The guarded no-op fallbacks that stood here applied only
 * while the header still stubbed them, so they are gone. */

#undef gSPDisplayList
#define gSPDisplayList(pkt, dl) \
    ndsFighterDisplayContractSelectDL((const Gfx *)(dl))
#undef gDPSetCycleType
#define gDPSetCycleType(pkt, cycle) \
    ndsFighterDisplayContractSetCycleType((u32)(cycle))
#undef gDPSetRenderMode
#define gDPSetRenderMode(pkt, mode1, mode2) \
    ndsFighterDisplayContractSetRenderMode((u32)(mode1), (u32)(mode2))
#undef gSPSetGeometryMode
#define gSPSetGeometryMode(pkt, mode) \
    ndsFighterDisplayContractSetGeometryMode(0u, (u32)(mode))
#undef gSPClearGeometryMode
#define gSPClearGeometryMode(pkt, mode) \
    ndsFighterDisplayContractSetGeometryMode((u32)(mode), 0u)
#undef gDPSetEnvColor
#define gDPSetEnvColor(pkt, r, g, b, a) \
    ndsFighterDisplayContractSetEnvColor((r), (g), (b), (a))
#undef gDPSetPrimColor
#define gDPSetPrimColor(pkt, m, l, r, g, b, a) \
    ndsFighterDisplayContractSetPrimColor((r), (g), (b), (a))

/* --------------------------------------------------------------------------
 * The fighter draw-contract memo's two seams. Both are here rather than in the
 * renderer because both need to sit INSIDE ftDisplayMainProcDisplay, and the
 * preprocessor cannot rename a definition apart from its uses, so
 * ftDisplayMainDrawAll's two same-translation-unit call sites cannot be
 * intercepted by a shim rename. decomp/ stays byte-pristine and no new
 * import-overlay input is added (the Makefile forbids one).
 *
 * SEAM 1, the head boundary. ftDisplayMainProcDisplay's last contract-visible
 * head action before the walk is its fog colour: :1211-1213 calls
 * ftDisplayMainSetFogColor or ftDisplayMainDecideFogColor, and those hold the
 * only three gDPSetFogColor sites in the file (:668, :676, :682). All three
 * have `fp` in scope, so the display-mode test is taken here where the enum is
 * visible. The call is one-shot per capture on the renderer's side; the walk's
 * own ftDisplayMainDecideFogDraw reaches the same macro and is ignored. On the
 * magnify / is_invisible early returns the head never gets this far, which is
 * exactly right: those captures produce no events and must not be memoised.
 *
 * SEAM 2, the walk root. On a hit the renderer points gNdsFtrDrawMemoSkipRoot
 * at this fighter's live root DObj and DObjGetStruct hands ftDisplayMainDrawAll
 * an empty HIDDEN stub, so ftDisplayMainDrawDefault(stub) is a flag test and a
 * NULL sibling test. Nothing in the live tree is written. Disarmed, SkipRoot
 * equals the stub's own address, so no live root can ever match it and the
 * expansion costs one load and one compare.
 * ------------------------------------------------------------------------- */
#undef gDPSetFogColor
#define gDPSetFogColor(pkt, r, g, b, a)                                    \
    do {                                                                   \
        (void)(pkt); (void)(r); (void)(g); (void)(b); (void)(a);           \
        ndsFighterDisplayContractHeadBoundary(                             \
            (u32)sFTDisplayMainSkyFogAlpha,                                \
            (u32)(sFTDisplayMainIsShadeFog != FALSE),                      \
            (u32)((fp)->display_mode == nDBDisplayModeMaster));            \
    } while (0)

#undef DObjGetStruct
#define DObjGetStruct(gobj)                                                \
    ((DObj *)(((void *)((gobj)->obj) == gNdsFtrDrawMemoSkipRoot) ?         \
              gNdsFtrDrawMemoStubRoot : (void *)((gobj)->obj)))
#ifndef gSPPopMatrix
#define gSPPopMatrix(pkt, mode) do { (void)(pkt); (void)(mode); } while (0)
#endif

#define mpCollisionSetLightColorGetAlpha \
    ndsFighterDisplayContractSetStageEnvColor
#define scSubsysFighterDrawLightColorGetAlpha \
    ndsFighterDisplayContractSetStageEnvColor
#define gmCameraCheckTargetInBounds \
    ndsFighterDisplayContractCheckTargetInBounds
#define func_ovl2_800EB924 ndsFighterDisplayContractProjectTarget

#define ftDisplayMainProcDisplay ndsBaseFTDisplayMainProcDisplay
/* The afterimage trail is drawn natively after the fighter
 * (ndsFighterDrawAfterImage, renderer_adapter_fighter.c), and this display
 * runs inside the contract capture, whose lists are dropped. The definition's
 * argument text (`FTStruct *fp`) keeps the source body under a base name; the
 * two calls in ftDisplayMainDrawAll (`fp`) skip it. */
static inline void ndsFTDisplayMainSkipAfterImage(FTStruct *fp)
{
    (void)fp;
}
#define ftDisplayMainDrawAfterImage(first) NDS_AFTERIMAGE_##first)
#define NDS_AFTERIMAGE_FTStruct ndsBaseFTDisplayMainDrawAfterImage(FTStruct
#define NDS_AFTERIMAGE_fp ndsFTDisplayMainSkipAfterImage(fp
/* ftDisplayMainDrawAll asks fp->colanim.skeleton_id whether it draws the bones of an
 * electric hit. Those are a list of their own, sent before anybody comes here
 * (renderer_fighter_bones.c): what is drawn here is always the body. */
#define skeleton_id skeleton_id & 0u
#include "../../decomp/BattleShip-main/decomp/src/ft/ftdisplaymain.c"
#undef skeleton_id
#undef ftDisplayMainDrawAfterImage
#undef NDS_AFTERIMAGE_FTStruct
#undef NDS_AFTERIMAGE_fp
#undef ftDisplayMainProcDisplay
#undef mpCollisionSetLightColorGetAlpha
#undef scSubsysFighterDrawLightColorGetAlpha
#undef gmCameraCheckTargetInBounds
#undef func_ovl2_800EB924
#undef gDPSetFogColor
#undef DObjGetStruct
#define DObjGetStruct(gobj) ((DObj *)((gobj)->obj))
