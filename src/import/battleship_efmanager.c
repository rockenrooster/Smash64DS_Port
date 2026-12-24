#include <ef/effect.h>
#include <ft/ftdata_file_slots.h>
#include <ft/fighter.h>
#include <gm/gmsound.h>
#include <it/item.h>
#include <sc/scene.h>
#include <wp/weapon.h>
#include <reloc_data.h>
#include <reloc_data_ftdata_symbols.h>
#include <nds/generated/nds_particle_banks.generated.h>
#include <nds/nds_effects.h>
#include <nds/nds_firegrind.h>
#include <nds/nds_ifcommon_oam.h>
#include <nds/nds_preview_pack.h>
#include <nds/nds_renderer.h>
#include <nds/nds_startup.h>
#include <nds/nds_fx_effect_census.h>
#include <nds/timers.h>
#include <sys/audio.h>
#include <string.h>
/* sqrtf, for the shield quad's guard scale. float only -- a double here would
 * be a defect on ARM9. */
#include <math.h>
#include <nds/nds_p4_contents.h>
#include <nds/nds_p4.h>

#include "battleship_efmanager_symbols.h"

struct LBGenerator
{
    LBGenerator *next;
    u16 generator_id;
    u16 flags;
    u8 kind;
    u8 bank_id;
    u16 texture_id;
    u16 particle_lifetime;
    u16 generator_lifetime;
    u8 *bytecode;
    Vec3f pos;
    Vec3f vel;
    f32 gravity;
    f32 friction;
    f32 size;
    f32 unk_gn_0x38;
    f32 unk_gn_0x3C;
    f32 update_rate;
    f32 frame;
    DObj *dobj;
    LBTransform *xf;

    union
    {
        struct { f32 base, target; } rotate;
        Vec3f move;
        struct { f32 f; u16 lifetime; } vortex;
    } generator_vars;
};

struct LBParticle
{
    LBParticle *next;
    u16 generator_id;
    u16 flags;
    u8 bank_id;
    u8 loop_count;
    u8 texture_id;
    u8 frame_id;
    ub16 bytecode_timer;
    u16 size_target_length;
    u16 primcolor_target_length;
    u16 envcolor_target_length;
    u8 *bytecode;
    u16 bytecode_csr;
    u16 return_ptr;
    u16 loop_ptr;
    u16 lifetime;
    Vec3f pos;
    Vec3f vel;
    f32 gravity;
    f32 friction;
    f32 size;
    f32 size_target;
    SYColorRGBA primcolor;
    SYColorRGBA target_primcolor;
    SYColorRGBA envcolor;
    SYColorRGBA target_envcolor;
    LBGenerator *gn;
    LBTransform *xf;
};

/* P2-3 LinkBomb keeps LBParticle opaque outside the effect owner. BattleShip's
 * item source scales the explosion particle's transform directly; expose that
 * exact three-lane operation here rather than duplicating the private particle
 * layout in the item TU. */
void ndsEFManagerScaleParticle(LBParticle *pc, f32 scale)
{
    if ((pc != NULL) && (pc->xf != NULL))
    {
        pc->xf->scale.x = scale;
        pc->xf->scale.y = scale;
        pc->xf->scale.z = scale;
    }
}

void lbCommonDObjScaleXProcDisplay(GObj *gobj);
DObj *lbCommonGetTreeDObjNextFromRoot(DObj *a, DObj *b);
void lbCommonAddDObjAnimJointAll(DObj *root_dobj,
                                 AObjEvent32 **anim_joints,
                                 f32 anim_frame);
void lbCommonAddTreeDObjsAnimAll(DObj *root_dobj,
                                 AObjEvent32 **anim_joints,
                                 AObjEvent32 ***p_matanim_joints,
                                 f32 anim_frame);
void lbCommonSetupTreeDObjs(DObj *root_dobj, DObjDesc *dobjdesc,
                            DObj **dobjs, u8 tk1, u8 tk2, u8 tk3);
void lbCommonAddMObjForTreeDObjs(DObj *root_dobj, MObjSub ***p_mobjsubs);
void lbCommonSetDObjTransformsForTreeDObjs(DObj *root_dobj,
                                           DObjDesc *dobjdesc);
f32 lbCommonSin(f32 x);
f32 lbCommonCos(f32 x);
extern GObj *gGMCameraGObj;
extern void *gFTManagerCommonFile;
extern void *gITManagerCommonData;
extern ftCommonYoshiEggDesc dFTCommonYoshiEggDamageCollDescs[];
void ftParamProcPauseEffect(GObj *effect_gobj);
void ftParamProcResumeEffect(GObj *fighter_gobj);
void gmCameraSetVelAt(Vec3f *move);

/* `nFTCaptainStatusSpecialAirLw` used to be stood up here as
 * `nFTCommonStatusSpecialStart + 13`, because `include/ft/fighter.h` carried
 * only a four-name Captain placeholder. It now carries the source's complete
 * nineteen-status window (P2-3f3), and `#ifndef` cannot see an ENUMERATOR, so
 * leaving this would quietly re-shadow the real enum with a macro that merely
 * happens to agree today. */

#ifndef nWPNessPKThunderStatusActive
#define nWPNessPKThunderStatusActive 0
#define nWPNessPKThunderStatusDestroy 1
#define nWPNessPKThunderStatusCollide 2
#endif

uintptr_t lEFCommonParticleScriptBankLo;
uintptr_t lEFCommonParticleScriptBankHi;
uintptr_t lEFCommonParticleTextureBankLo;
uintptr_t lEFCommonParticleTextureBankHi;

#define efParticleGetLoadBankID(script_lo, script_hi, texture_lo, texture_hi) \
    efParticleGetLoadBankID((uintptr_t)(script_lo), (uintptr_t)(script_hi), \
                            (uintptr_t)(texture_lo), (uintptr_t)(texture_hi))

#include "../../decomp/BattleShip-main/decomp/src/ef/efdisplay.c"

#undef efParticleGetLoadBankID

#define efManagerInitEffects ndsBaseEFManagerInitEffects
#define efManagerDamageNormalLightMakeEffect ndsBaseEFManagerDamageNormalLightMakeEffect
#define efManagerDamageNormalHeavyMakeEffect ndsBaseEFManagerDamageNormalHeavyMakeEffect
#define efManagerDamageFireMakeEffect ndsBaseEFManagerDamageFireMakeEffect
#define efManagerFireGrindMakeEffect ndsBaseEFManagerFireGrindMakeEffect
#define efManagerImpactWaveMakeEffect ndsBaseEFManagerImpactWaveMakeEffect
#define efManagerQuakeMakeEffect ndsBaseEFManagerQuakeMakeEffect
#define efManagerDeadExplodeMakeEffect ndsBaseEFManagerDeadExplodeMakeEffect
#define efManagerSparkleWhiteDeadMakeEffect ndsBaseEFManagerSparkleWhiteDeadMakeEffect
#define efManagerRebirthHaloMakeEffect ndsBaseEFManagerRebirthHaloMakeEffect
#define efManagerFoxReflectorMakeEffect ndsBaseEFManagerFoxReflectorMakeEffect
#define efManagerPikachuThunderTrailMakeEffect ndsBaseEFManagerPikachuThunderTrailMakeEffect
#define efManagerPikachuThunderShockMakeEffect ndsBaseEFManagerPikachuThunderShockMakeEffect
#define efManagerPikachuThunderJoltMakeEffect ndsBaseEFManagerPikachuThunderJoltMakeEffect
#define efManagerThunderAmpMakeEffect ndsBaseEFManagerThunderAmpMakeEffect
#define efManagerYoshiShieldMakeEffect \
    ndsBaseEFManagerYoshiShieldMakeEffect
#define efManagerYoshiEntryEggMakeEffect \
    ndsBaseEFManagerYoshiEntryEggMakeEffect
#define efManagerYoshiEggLayMakeEffect \
    ndsBaseEFManagerYoshiEggLayMakeEffect
#define efManagerYoshiEggEscapeMakeEffect \
    ndsBaseEFManagerYoshiEggEscapeMakeEffect
#define efManagerNessPKThunderTrailMakeEffect \
    ndsBaseEFManagerNessPKThunderTrailMakeEffect
#define efManagerNessPKReflectTrailMakeEffect \
    ndsBaseEFManagerNessPKReflectTrailMakeEffect
#define efManagerNessPKThunderWaveMakeEffect \
    ndsBaseEFManagerNessPKThunderWaveMakeEffect
#define efManagerNessPKFlashMakeEffect \
    ndsBaseEFManagerNessPKFlashMakeEffect
#define efManagerNessPsychicMagnetMakeEffect \
    ndsBaseEFManagerNessPsychicMagnetMakeEffect
#if NDS_CAPTAIN
#define efManagerCaptainFalconPunchMakeEffect \
    ndsBaseEFManagerCaptainFalconPunchMakeEffect
#define efManagerCaptainFalconKickMakeEffect \
    ndsBaseEFManagerCaptainFalconKickMakeEffect
#endif
#define efManagerFoxBlasterGlowMakeEffect \
    ndsBaseEFManagerFoxBlasterGlowMakeEffect

/* Shrink the effect-instance pool AT ITS ALLOCATION rather than truncating the
 * free list afterwards. efManagerInitEffects does one
 * syTaskmanMalloc(sizeof(EFStruct) * EFFECT_ALLOC_NUM) out of
 * gSYTaskmanGeneralHeap, and that heap is bump-allocated -- so a truncated list
 * bounds concurrency but hands nothing back, and the 26 unreachable entries go
 * on costing the match their full size. Redefining the count here makes the
 * source allocate exactly what the port will use, which is general heap
 * returned to the margin that ifCommonSetMaxNumGObj watches at 25,600.
 *
 * The list truncation in ndsEFManagerBoundEffectPool stays as the belt: it
 * no-ops when this define has already taken effect, and still bounds the pool
 * if a future include order stops it from applying. */
#undef EFFECT_ALLOC_NUM
#define EFFECT_ALLOC_NUM NDS_EFFECT_POOL

/* P4: the inhale wind's per-frame proc is told apart from its registration
 * by the call's parentheses: the definition becomes the base, and the maker
 * registers the wrapper below, which holds a content's own distance ahead
 * (Dedede.dedede_gfx_). The spat star reads the port's copy of Kirby's copy
 * table, his file or not in the match. */
void efManagerKirbyInhaleWindProcUpdate(GObj *effect_gobj);
#define efManagerKirbyInhaleWindProcUpdate(g_) ndsBaseEFManagerKirbyInhaleWindProcUpdate(g_)
#define gFTDataKirbyMainMotion ndsP4KirbyCopyFile()
#define efManagerKirbyInhaleWindMakeEffect ndsBaseEFManagerKirbyInhaleWindMakeEffect
#include "../../decomp/BattleShip-main/decomp/src/ef/efmanager.c"
#undef efManagerKirbyInhaleWindMakeEffect

/* The source's inhale wind takes an effect struct and an effect GObj before it
 * asks the particle bank for the wind, and keeps both when no wind comes back
 * (efmanager.c:6089: the pc == NULL, xf == NULL and users_num == 0 returns):
 * a GObj with no process that never leaves, holding its struct. The inhale
 * asks again every tic until one is made, so a bank that cannot make the wind
 * emptied the 38-struct pool within a second of the first inhale, and every
 * effect after it failed to make (owner 2026-10-18: Dedede's spat star never
 * showed; Kirby's bank, -1 with no Kirby in the match). No bank, no attempt;
 * any other failure hands the struct back and ejects the GObj it was given. */
LBParticle *efManagerKirbyInhaleWindMakeEffect(GObj *fighter_gobj)
{
    EFStruct *ep = sEFManagerStructsAllocFree;
    s32 free_num = sEFManagerStructsFreeNum;
    LBParticle *pc;
    GObj *gobj;

    if (gFTDataKirbyParticleBankID < 0)
    {
        return NULL;
    }
    pc = ndsBaseEFManagerKirbyInhaleWindMakeEffect(fighter_gobj);
    if ((pc == NULL) && (ep != NULL) && (sEFManagerStructsFreeNum < free_num))
    {
        for (gobj = gGCCommonLinks[nGCCommonLinkIDEffect]; gobj != NULL;
             gobj = gobj->link_next)
        {
            if (gobj->user_data.p == ep)
            {
                efManagerSetPrevStructAlloc(ep);
                gcEjectGObj(gobj);
                break;
            }
        }
    }
    return pc;
}

#undef efManagerKirbyInhaleWindProcUpdate
#undef gFTDataKirbyMainMotion

/* efManagerKirbyInhaleWindProcUpdate (decomp efmanager.c:6077) with the
 * content's distance ahead in place of Kirby's 800. */
void efManagerKirbyInhaleWindProcUpdate(GObj *effect_gobj)
{
    EFStruct *ep = efGetStruct(effect_gobj);
    LBTransform *xf = ep->xf;

    xf->translate = DObjGetStruct(ep->fighter_gobj)->translate.vec.f;

    xf->translate.x += ftGetStruct(ep->fighter_gobj)->lr *
                       ndsP4KirbyInhaleWindX(ep->fighter_gobj, 800.0F);
    xf->translate.y += 230.0F;
}

#undef efManagerInitEffects
#undef efManagerDamageNormalLightMakeEffect
#undef efManagerDamageNormalHeavyMakeEffect
#undef efManagerDamageFireMakeEffect
#undef efManagerFireGrindMakeEffect
#undef efManagerImpactWaveMakeEffect
#undef efManagerQuakeMakeEffect
#undef efManagerDeadExplodeMakeEffect
#undef efManagerSparkleWhiteDeadMakeEffect
#undef efManagerRebirthHaloMakeEffect
#undef efManagerFoxReflectorMakeEffect
#undef efManagerPikachuThunderTrailMakeEffect
#undef efManagerPikachuThunderShockMakeEffect
#undef efManagerPikachuThunderJoltMakeEffect
#undef efManagerThunderAmpMakeEffect
#undef efManagerYoshiShieldMakeEffect
#undef efManagerYoshiEntryEggMakeEffect
#undef efManagerYoshiEggLayMakeEffect
#undef efManagerYoshiEggEscapeMakeEffect
#undef efManagerNessPKThunderTrailMakeEffect
#undef efManagerNessPKReflectTrailMakeEffect
#undef efManagerNessPKThunderWaveMakeEffect
#undef efManagerNessPKFlashMakeEffect
#undef efManagerNessPsychicMagnetMakeEffect
#if NDS_CAPTAIN
#undef efManagerCaptainFalconPunchMakeEffect
#undef efManagerCaptainFalconKickMakeEffect
#endif
#undef efManagerFoxBlasterGlowMakeEffect

/* Owner BUGS.md: "Pikachu Down B self hit blue spark effect should be moved
 * towards the camera, similar to shield guard." The burst is bank script 0x74
 * at Pikachu's TopN (242_PikachuMainMotion.c:1378), so it sits in the middle of
 * his body and the opaque body hides whatever part of it is farther away. The
 * source maker runs unchanged; its transform is then tagged so the particle
 * pass draws every particle on it -- the children the script spawns share the
 * same transform -- toward the eye by the shield's floor. Nothing about where
 * the source puts the burst changes, only the depth it is drawn at. */
LBParticle *efManagerThunderAmpMakeEffect(Vec3f *pos)
{
    LBParticle *pc = ndsBaseEFManagerThunderAmpMakeEffect(pos);

    if ((pc != NULL) && (pc->xf != NULL))
    {
        pc->xf->proc_dead = ndsParticleTransformTowardEye;
    }
    return pc;
}

/* EFCommon script 0x62 is a closed ten-tick flash. Its only four source
 * callers are wpfoxblaster.c's spawn/map/hit/hop sites, and all four discard
 * the return value. That makes this the owning seam for replacing the
 * LBParticle allocation + bytecode interpreter with the fixed native pool.
 * Any admission failure calls the renamed source body, preserving a real
 * LBParticle and the original renderer as the correctness fallback. */
LBParticle *efManagerFoxBlasterGlowMakeEffect(Vec3f *pos)
{
    /* Owner 2026-09-21: Kirby's copied blaster fires without a muzzle
     * flash. The flag is set only around the source constructor, so the
     * map/hit/hop glows this same maker serves are untouched. */
    if (gNdsFoxBlasterSuppressMuzzleGlow != FALSE)
    {
        return NULL;
    }
    if (ndsParticleSpawnFoxBlasterGlowAOT(pos) != FALSE)
    {
        return NULL;
    }
    return ndsBaseEFManagerFoxBlasterGlowMakeEffect(pos);
}

/* EFCommonEffects3:0x2B7C is only a looping RotY track.  A live source trace
 * proves the visible states are exactly 0, k*(2pi/30) for k=1..29, then 0;
 * the script's setup gives the loop 31 update calls, not 30 visible values.
 * Store the IEEE-754 bits so ARM9 does no animation-script decode, float divide,
 * interpolation, or trig at runtime and still lands bit-for-bit on the source. */
static const u32 sNdsRebirthHaloRotYBits[31] = {
    0x00000000u,
    0x3e567750u, 0x3ed67750u, 0x3f20d97cu, 0x3f567750u,
    0x3f860a92u, 0x3fa0d97cu, 0x3fbba866u, 0x3fd67750u,
    0x3ff1463au, 0x40060a92u, 0x40137207u, 0x4020d97cu,
    0x402e40f1u, 0x403ba866u, 0x40490fdbu, 0x40567750u,
    0x4063dec5u, 0x4071463au, 0x407eadafu, 0x40860a92u,
    0x408cbe4cu, 0x40937207u, 0x409a25c2u, 0x40a0d97cu,
    0x40a78d36u, 0x40ae40f1u, 0x40b4f4acu, 0x40bba866u,
    0x40c25c20u,
    0x00000000u,
};

volatile u32 gNdsRebirthHaloAotUpdateCount;

static void ndsEFManagerRebirthHaloProcUpdateAOT(GObj *effect_gobj)
{
    EFStruct *ep = efGetStruct(effect_gobj);
    DObj *root = DObjGetStruct(effect_gobj);
    DObj *rotating;
    s32 phase;
    union
    {
        u32 bits;
        f32 value;
    } rot_y;

    if ((ep == NULL) || (root == NULL) || (root->child == NULL) ||
        (root->child->child == NULL))
    {
        return;
    }
    rotating = root->child->child;
    phase = ep->effect_vars.common.size;
    if ((u32)phase >= (sizeof(sNdsRebirthHaloRotYBits) /
                       sizeof(sNdsRebirthHaloRotYBits[0])))
    {
        phase = 0;
    }
    rot_y.bits = sNdsRebirthHaloRotYBits[phase];
    rotating->rotate.vec.f.y = rot_y.value;
    phase++;
    if ((u32)phase >= (sizeof(sNdsRebirthHaloRotYBits) /
                       sizeof(sNdsRebirthHaloRotYBits[0])))
    {
        phase = 0;
    }
    ep->effect_vars.common.size = phase;
    NDS_DIAG(gNdsRebirthHaloAotUpdateCount++);
}

GObj *efManagerRebirthHaloMakeEffect(GObj *fighter_gobj, f32 size)
{
    void (*source_update)(GObj *) = dEFManagerRebirthHaloEffectDesc.proc_update;
    intptr_t source_anim_joint = dEFManagerRebirthHaloEffectDesc.o_anim_joint;
    GObj *effect_gobj;
    EFStruct *ep;

    /* efManagerMakeEffect installs the descriptor's update function into the
     * GObj process while constructing it.  Temporarily point the descriptor at
     * the closed AOT updater and suppress creation of AObj interpreter state;
     * restore the source descriptor immediately so every non-native route stays
     * source-exact.  The scheduler is single-threaded here. */
    dEFManagerRebirthHaloEffectDesc.proc_update =
        ndsEFManagerRebirthHaloProcUpdateAOT;
    dEFManagerRebirthHaloEffectDesc.o_anim_joint = 0;
    effect_gobj = ndsBaseEFManagerRebirthHaloMakeEffect(fighter_gobj, size);
    dEFManagerRebirthHaloEffectDesc.proc_update = source_update;
    dEFManagerRebirthHaloEffectDesc.o_anim_joint = source_anim_joint;

    ep = (effect_gobj != NULL) ? efGetStruct(effect_gobj) : NULL;
    if (ep != NULL)
    {
        ep->effect_vars.common.size = 0;
    }
    return effect_gobj;
}

volatile u32 gNdsImpactWaveNativeDrawCount;
volatile u32 gNdsImpactWaveNativeFallbackCount;
volatile u32 gNdsImpactWaveNativeTexturePrepareCount;
volatile u32 gNdsImpactWaveNativeTextureBindCount;

s32 ndsEFManagerImpactWaveVariant(GObj *effect_gobj, u32 *variant_out)
{
    EFStruct *ep;

    if ((effect_gobj == NULL) || (variant_out == NULL))
    {
        return FALSE;
    }
    ep = efGetStruct(effect_gobj);
    if ((ep == NULL) || (ep->proc_update != efManagerImpactWaveProcUpdate) ||
        ((u32)ep->effect_vars.impact_wave.index >= 5u))
    {
        return FALSE;
    }
    *variant_out = (u32)ep->effect_vars.impact_wave.index;
    return TRUE;
}

s32 ndsEFManagerImpactWaveNdlHeader(GObj *effect_gobj, u32 *variant_out,
                                    u32 *prim_out, u32 *env_out)
{
    EFStruct *ep;
    u32 variant;
    u32 alpha;

    if ((variant_out == NULL) || (prim_out == NULL) || (env_out == NULL) ||
        (ndsEFManagerImpactWaveVariant(effect_gobj, &variant) == FALSE))
    {
        return FALSE;
    }
    ep = efGetStruct(effect_gobj);
    if (ep == NULL)
    {
        return FALSE;
    }
    alpha = (u32)((s32)ep->effect_vars.impact_wave.alpha) & 0xffu;
    *variant_out = variant;
    *prim_out =
        ((u32)dEFManagerImpactWavePrimColorR[variant] << 24) |
        ((u32)dEFManagerImpactWavePrimColorG[variant] << 16) |
        ((u32)dEFManagerImpactWavePrimColorB[variant] << 8) |
        alpha;
    *env_out = 0x000000ffu;
    return TRUE;
}


/* Seven, down from fourteen. The shield's five disc templates, the reflector's
 * and the respawn pad's went with the procedural stand-ins on 2026-08-04; what
 * remains serves the effect kinds the source path does NOT replace -- hit
 * sparks, flames, electric, sparkles/coins, the ripple/flash wave and the
 * generic death ring. */
#define NDS_VISUAL_TEMPLATE_COUNT 7
#define NDS_VISUAL_TEMPLATE_VERTICES 16
#define NDS_VISUAL_TEMPLATE_COMMANDS 12

typedef enum NDSVisualTemplateKind
{
    nNDSVisualTemplateDust,
    nNDSVisualTemplateNormal,
    nNDSVisualTemplateFire,
    nNDSVisualTemplateElectric,
    nNDSVisualTemplateSparkle,
    nNDSVisualTemplateWave,
    nNDSVisualTemplateDeath
} NDSVisualTemplateKind;

typedef struct NDSVisualTemplate
{
    u32 vertices[NDS_VISUAL_TEMPLATE_VERTICES][4];
    Gfx display_list[NDS_VISUAL_TEMPLATE_COMMANDS];
} NDSVisualTemplate;

static NDSVisualTemplate *sNdsVisualTemplates;

static void ndsEFManagerSetCommand(Gfx *command, u32 w0, u32 w1)
{
    command->words.w0 = w0;
    command->words.w1 = w1;
}

static void ndsEFManagerSetVertex(NDSVisualTemplate *template, u32 index,
                                  s16 x, s16 y, s16 z, u32 rgba)
{
    template->vertices[index][0] = ((u32)(u16)x << 16) | (u16)y;
    template->vertices[index][1] = (u32)(u16)z << 16;
    template->vertices[index][2] = 0u;
    template->vertices[index][3] = rgba;
}

static u32 ndsEFManagerPackTriangle(u32 v0, u32 v1, u32 v2)
{
    return ((v0 * 2u) << 16) | ((v1 * 2u) << 8) | (v2 * 2u);
}

static u32 ndsEFManagerBeginTemplate(NDSVisualTemplate *template,
                                     u32 vertex_count)
{
    ndsEFManagerSetCommand(&template->display_list[0], 0xd9000000u,
                           G_SHADE);
    ndsEFManagerSetCommand(&template->display_list[1], 0xd7000000u, 0u);
    ndsEFManagerSetCommand(
        &template->display_list[2],
        0x01000000u | (vertex_count << 12) | (vertex_count << 1),
        (u32)(uintptr_t)template->vertices);
    return 3u;
}

static void ndsEFManagerBuildStar(NDSVisualTemplate *template,
                                  u32 center_rgba, u32 outer_rgba)
{
    static const s16 outer[8][2] = {
        { 0, 180 }, { 42, 42 }, { 180, 0 }, { 42, -42 },
        { 0, -180 }, { -42, -42 }, { -180, 0 }, { -42, 42 }
    };
    u32 command;
    u32 i;

    ndsEFManagerSetVertex(template, 0u, 0, 0, 0, center_rgba);
    for (i = 0u; i < 8u; i++)
    {
        ndsEFManagerSetVertex(template, i + 1u, outer[i][0], outer[i][1],
                              0, outer_rgba);
    }
    command = ndsEFManagerBeginTemplate(template, 9u);
    for (i = 0u; i < 8u; i += 2u)
    {
        u32 next0 = ((i + 1u) & 7u) + 1u;
        u32 next1 = ((i + 2u) & 7u) + 1u;

        ndsEFManagerSetCommand(
            &template->display_list[command++],
            0x06000000u |
                ndsEFManagerPackTriangle(0u, i + 1u, next0),
            ndsEFManagerPackTriangle(0u, i + 2u, next1));
    }
    ndsEFManagerSetCommand(&template->display_list[command],
                           0xdf000000u, 0u);
}

static void ndsEFManagerBuildDust(NDSVisualTemplate *template,
                                  u32 center_rgba, u32 outer_rgba)
{
    static const s16 outer[6][2] = {
        { -170, -25 }, { -90, 55 }, { 0, 80 },
        { 90, 55 }, { 170, -25 }, { 0, -65 }
    };
    u32 command;
    u32 i;

    ndsEFManagerSetVertex(template, 0u, 0, 0, 0, center_rgba);
    for (i = 0u; i < 6u; i++)
    {
        ndsEFManagerSetVertex(template, i + 1u, outer[i][0], outer[i][1],
                              0, outer_rgba);
    }
    command = ndsEFManagerBeginTemplate(template, 7u);
    for (i = 0u; i < 6u; i += 2u)
    {
        u32 next0 = ((i + 1u) % 6u) + 1u;
        u32 next1 = ((i + 2u) % 6u) + 1u;

        ndsEFManagerSetCommand(
            &template->display_list[command++],
            0x06000000u |
                ndsEFManagerPackTriangle(0u, i + 1u, next0),
            ndsEFManagerPackTriangle(0u, i + 2u, next1));
    }
    ndsEFManagerSetCommand(&template->display_list[command],
                           0xdf000000u, 0u);
}

static void ndsEFManagerBuildRing(NDSVisualTemplate *template,
                                  u32 outer_rgba, u32 inner_rgba)
{
    static const s16 outer[8][2] = {
        { 0, 180 }, { 127, 127 }, { 180, 0 }, { 127, -127 },
        { 0, -180 }, { -127, -127 }, { -180, 0 }, { -127, 127 }
    };
    static const s16 inner[8][2] = {
        { 0, 105 }, { 74, 74 }, { 105, 0 }, { 74, -74 },
        { 0, -105 }, { -74, -74 }, { -105, 0 }, { -74, 74 }
    };
    u32 command;
    u32 i;

    for (i = 0u; i < 8u; i++)
    {
        ndsEFManagerSetVertex(template, i * 2u, outer[i][0], outer[i][1],
                              0, outer_rgba);
        ndsEFManagerSetVertex(template, (i * 2u) + 1u, inner[i][0],
                              inner[i][1], 0, inner_rgba);
    }
    command = ndsEFManagerBeginTemplate(template, 16u);
    for (i = 0u; i < 8u; i++)
    {
        u32 next = (i + 1u) & 7u;
        u32 outer0 = i * 2u;
        u32 inner0 = outer0 + 1u;
        u32 outer1 = next * 2u;
        u32 inner1 = outer1 + 1u;

        ndsEFManagerSetCommand(
            &template->display_list[command++],
            0x06000000u |
                ndsEFManagerPackTriangle(outer0, outer1, inner0),
            ndsEFManagerPackTriangle(inner0, outer1, inner1));
    }
    ndsEFManagerSetCommand(&template->display_list[command],
                           0xdf000000u, 0u);
}

/* ndsEFManagerBuildDisc IS GONE (2026-08-04). It built the shield bubble, Fox's
 * reflector barrier and the respawn pad as a procedural glinted disc, and all
 * three now draw their source EFDesc models. Nothing else ever used it. */

static void ndsEFManagerInitVisualTemplates(void)
{
    sNdsVisualTemplates = syTaskmanMalloc(sizeof(*sNdsVisualTemplates) *
                                              NDS_VISUAL_TEMPLATE_COUNT,
                                          0x10);
    if (sNdsVisualTemplates == NULL)
    {
        gNdsVisualEffectTemplateBytes = 0u;
        return;
    }
    memset(sNdsVisualTemplates, 0,
           sizeof(*sNdsVisualTemplates) * NDS_VISUAL_TEMPLATE_COUNT);
    ndsEFManagerBuildDust(&sNdsVisualTemplates[nNDSVisualTemplateDust],
                          0xddd0b0ffu, 0x806c54ffu);
    ndsEFManagerBuildStar(&sNdsVisualTemplates[nNDSVisualTemplateNormal],
                          0xffffffffu, 0xffd040ffu);
    ndsEFManagerBuildStar(&sNdsVisualTemplates[nNDSVisualTemplateFire],
                          0xffff90ffu, 0xff4a10ffu);
    ndsEFManagerBuildStar(&sNdsVisualTemplates[nNDSVisualTemplateElectric],
                          0xffffffffu, 0x3090ffffu);
    ndsEFManagerBuildStar(&sNdsVisualTemplates[nNDSVisualTemplateSparkle],
                          0xffffffffu, 0x90e8ffffu);
    ndsEFManagerBuildRing(&sNdsVisualTemplates[nNDSVisualTemplateWave],
                          0x60ff80ffu, 0xffff80ffu);
    ndsEFManagerBuildRing(&sNdsVisualTemplates[nNDSVisualTemplateDeath],
                          0xff4060ffu, 0xffffffffu);
    gNdsVisualEffectTemplateBytes =
        sizeof(*sNdsVisualTemplates) * NDS_VISUAL_TEMPLATE_COUNT;
}

/* The kind to template map, split out of ndsEFManagerGetVisualTemplate so the
 * renderer's key and the DObj's display-list token cannot disagree. TEN KINDS
 * SHARE SEVEN TEMPLATES on purpose: Coin and Sparkle draw the same star, so do
 * Slash, HitNormal and the default; ImpactWave and Catch share the ring. That
 * is not an ambiguity the owner has to resolve, because every per-kind
 * difference -- scale, growth, spin, lifetime, launch velocity -- is applied to
 * the DObj transform at creation and reaches the renderer through the
 * modelview, never through geometry. */
static NDSVisualTemplateKind ndsEFManagerVisualTemplateKind(
    NDSVisualEffectKind kind)
{
    NDSVisualTemplateKind template_kind;

    switch (kind)
    {
    case nNDSVisualEffectDust:
        template_kind = nNDSVisualTemplateDust;
        break;
    case nNDSVisualEffectHitFire:
        template_kind = nNDSVisualTemplateFire;
        break;
    case nNDSVisualEffectHitElectric:
        template_kind = nNDSVisualTemplateElectric;
        break;
    case nNDSVisualEffectCoin:
    case nNDSVisualEffectSparkle:
        template_kind = nNDSVisualTemplateSparkle;
        break;
    case nNDSVisualEffectImpactWave:
    case nNDSVisualEffectCatch:
        template_kind = nNDSVisualTemplateWave;
        break;
    case nNDSVisualEffectDeath:
        template_kind = nNDSVisualTemplateDeath;
        break;
    case nNDSVisualEffectSlash:
    case nNDSVisualEffectHitNormal:
    default:
        template_kind = nNDSVisualTemplateNormal;
        break;
    }
    return template_kind;
}

static NDSVisualTemplate *ndsEFManagerGetVisualTemplate(
    NDSVisualEffectKind kind)
{
    if ((sNdsVisualTemplates == NULL) ||
        ((u32)kind >= (u32)nNDSVisualEffectKindCount))
    {
        return NULL;
    }
    return &sNdsVisualTemplates[ndsEFManagerVisualTemplateKind(kind)];
}

static s32 ndsEFManagerVisualLifetime(NDSVisualEffectKind kind)
{
    switch (kind)
    {
    case nNDSVisualEffectDust:
        return 9;
    case nNDSVisualEffectCoin:
    case nNDSVisualEffectImpactWave:
        return 12;
    case nNDSVisualEffectCatch:
        return 14;
    case nNDSVisualEffectDeath:
        return 18;
    case nNDSVisualEffectHitFire:
    case nNDSVisualEffectSparkle:
        return 10;
    default:
        return 8;
    }
}

static f32 ndsEFManagerVisualGrowth(NDSVisualEffectKind kind)
{
    switch (kind)
    {
    case nNDSVisualEffectDust:
        return 0.06F;
    case nNDSVisualEffectImpactWave:
    case nNDSVisualEffectCatch:
        return 0.09F;
    case nNDSVisualEffectDeath:
        return 0.12F;
    case nNDSVisualEffectSlash:
        return 0.10F;
    default:
        return 0.04F;
    }
}

static f32 ndsEFManagerVisualSpin(NDSVisualEffectKind kind, s32 lr)
{
    f32 spin;

    switch (kind)
    {
    case nNDSVisualEffectCoin:
        spin = 0.26F;
        break;
    case nNDSVisualEffectHitElectric:
    case nNDSVisualEffectSparkle:
        spin = 0.20F;
        break;
    case nNDSVisualEffectHitNormal:
    case nNDSVisualEffectHitFire:
        spin = 0.14F;
        break;
    default:
        spin = 0.0F;
        break;
    }
    return (lr < 0) ? -spin : spin;
}

static void ndsEFManagerDestroyVisualEffect(GObj *effect_gobj)
{
    EFStruct *ep;

    if (ndsEFManagerIsVisualEffectGObj(effect_gobj) == FALSE)
    {
        return;
    }
    ep = efGetStruct(effect_gobj);
    if (ep != NULL)
    {
        efManagerSetPrevStructAlloc(ep);
    }
    if (gNdsVisualEffectActiveCount != 0u)
    {
        gNdsVisualEffectActiveCount--;
    }
    gNdsVisualEffectDestroyCount++;
    gcEjectGObj(effect_gobj);
}

/* THE PROCEDURAL SHIELD AND RESPAWN-PAD DRAW PATHS ARE GONE (2026-08-04).
 * ndsEFManagerShieldProcDisplay, ndsEFManagerShieldTemplate,
 * ndsEFManagerShieldQuadColor, ndsEFManagerRebirthProcDisplay and the
 * NDS_TASK39_FX_SHIELD flag that gated the first three all existed to draw a
 * stand-in where a source EFDesc model belonged. Both models draw now --
 * dEFManagerShieldEffectDesc on DL link 15 and dEFManagerRebirthHaloEffectDesc
 * on link 10 -- so the stand-ins are deleted rather than left selectable.
 * Their atlas cells (NDS_PARTICLE_QUAD_SHIELD_TEXTURE,
 * NDS_PARTICLE_QUAD_REBIRTH_TEXTURE) are deliberately still packed: dropping
 * them would re-run the quad packer's admission and could admit a different
 * set of textures, which is a picture change nobody asked for. */

static void ndsEFManagerVisualProcUpdate(GObj *effect_gobj)
{
    EFStruct *ep = efGetStruct(effect_gobj);
    DObj *dobj = DObjGetStruct(effect_gobj);

    if ((ep == NULL) || (dobj == NULL) || (ep->is_pause_effect != FALSE))
    {
        return;
    }
    if (ep->fighter_gobj != NULL)
    {
        DObj *joint = dobj->user_data.p;

        if (joint != NULL)
        {
            Vec3f pos = { 0.0F, 0.0F, 0.0F };

            gmCollisionGetFighterPartsWorldPosition(joint, &pos);
            dobj->translate.vec.f = pos;
        }
        return;
    }
    dobj->translate.vec.f.x += ep->effect_vars.common.vel.x;
    dobj->translate.vec.f.y += ep->effect_vars.common.vel.y;
    dobj->translate.vec.f.z += ep->effect_vars.common.vel.z;
    dobj->rotate.vec.f.z += dobj->anim_frame;
    dobj->scale.vec.f.x += dobj->anim_speed;
    dobj->scale.vec.f.y += dobj->anim_speed;
    effect_gobj->anim_frame -= 1.0F;
    if (effect_gobj->anim_frame <= 0.0F)
    {
        ndsEFManagerDestroyVisualEffect(effect_gobj);
    }
}

s32 ndsEFManagerIsVisualEffectGObj(GObj *effect_gobj)
{
    DObj *dobj;
    u32 i;

    if ((effect_gobj == NULL) || (effect_gobj->id != nGCCommonKindEffect) ||
        (sNdsVisualTemplates == NULL))
    {
        return FALSE;
    }
    dobj = DObjGetStruct(effect_gobj);
    if (dobj == NULL)
    {
        return FALSE;
    }
    for (i = 0u; i < NDS_VISUAL_TEMPLATE_COUNT; i++)
    {
        if (dobj->dl == sNdsVisualTemplates[i].display_list)
        {
            return TRUE;
        }
    }
    return FALSE;
}

/* THE RENDERER'S KEY, AND IT CANNOT BE THE DISPLAY-LIST POINTER.
 * sNdsVisualTemplates is static to this file, so renderer_adapter_stage.c has
 * no way to run the comparison above; and the failure rows prove there is no
 * asset id to key on instead, because these lists live in the taskman arena
 * and the recorder therefore publishes 0xffff with a raw RAM root. So the
 * adapter is handed the resolved template, exactly the way
 * ndsEFManagerImpactWaveVariant hands it a variant.
 *
 * BOTH TERMS ARE REQUIRED AND THE proc IS THE LOAD-BEARING ONE.
 * ep->effect_vars.common.size is ALSO where the rebirth-halo update keeps its
 * rotation phase, range 0 to 30, which overlaps the 0 to 9 kind range exactly
 * -- so a key on the vars field alone would admit a rebirth halo for eleven of
 * its thirty-one phases and draw a yellow star where the halo model belongs.
 * ep->proc_update separates them and is decisive: the assignment in
 * ndsEFManagerMakeVisualEffect is the only write of that field in port code,
 * and every source EFDesc effect gets its descriptor's proc instead. */
s32 ndsEFManagerVisualTemplateIndex(GObj *effect_gobj, u32 *template_out)
{
    EFStruct *ep;
    s32 kind;

    if ((effect_gobj == NULL) || (template_out == NULL) ||
        (effect_gobj->id != nGCCommonKindEffect) ||
        (sNdsVisualTemplates == NULL))
    {
        return FALSE;
    }
    ep = efGetStruct(effect_gobj);
    if ((ep == NULL) || (ep->proc_update != ndsEFManagerVisualProcUpdate))
    {
        return FALSE;
    }
    kind = ep->effect_vars.common.size;
    if ((u32)kind >= (u32)nNDSVisualEffectKindCount)
    {
        return FALSE;
    }
    *template_out =
        (u32)ndsEFManagerVisualTemplateKind((NDSVisualEffectKind)kind);
    return TRUE;
}

GObj *ndsEFManagerMakeVisualEffect(NDSVisualEffectKind kind,
                                    const Vec3f *pos, f32 scale, s32 lr,
                                    GObj *fighter_gobj)
{
    NDSVisualTemplate *template = ndsEFManagerGetVisualTemplate(kind);
    EFStruct *ep;
    GObj *effect_gobj;
    DObj *dobj;

    if ((template == NULL) ||
        ((u32)kind >= (u32)nNDSVisualEffectKindCount))
    {
        gNdsVisualEffectDropCount++;
        return NULL;
    }
    ep = (fighter_gobj != NULL) ? efManagerGetEffectForce() :
                                  efManagerGetEffectNoForce();
    if (ep == NULL)
    {
        gNdsVisualEffectDropCount++;
        return NULL;
    }
    effect_gobj = gcMakeGObjSPAfter(nGCCommonKindEffect, NULL,
                                    nGCCommonLinkIDEffect,
                                    GOBJ_PRIORITY_DEFAULT);
    if (effect_gobj == NULL)
    {
        efManagerSetPrevStructAlloc(ep);
        gNdsVisualEffectDropCount++;
        return NULL;
    }
    effect_gobj->user_data.p = ep;
    dobj = gcAddDObjForGObj(effect_gobj, template->display_list);
    if ((dobj == NULL) ||
        (gcAddXObjForDObjFixed(dobj, nGCMatrixKindTraRotRpyRSca, 0) ==
         NULL))
    {
        efManagerSetPrevStructAlloc(ep);
        gcEjectGObj(effect_gobj);
        gNdsVisualEffectDropCount++;
        return NULL;
    }
    if (scale < 0.2F)
    {
        scale = 0.2F;
    }
    else if (scale > 5.0F)
    {
        scale = 5.0F;
    }
    dobj->scale.vec.f.x = scale;
    dobj->scale.vec.f.y = scale;
    dobj->scale.vec.f.z = scale;
    if (kind == nNDSVisualEffectDust)
    {
        dobj->scale.vec.f.y *= 0.65F;
    }
    else if (kind == nNDSVisualEffectSlash)
    {
        dobj->scale.vec.f.x *= 1.5F;
        dobj->scale.vec.f.y *= 0.35F;
    }
    if (pos != NULL)
    {
        dobj->translate.vec.f = *pos;
    }
    dobj->anim_speed = ndsEFManagerVisualGrowth(kind);
    dobj->anim_frame = ndsEFManagerVisualSpin(kind, lr);
    effect_gobj->anim_frame = (f32)ndsEFManagerVisualLifetime(kind);
    ep->proc_update = ndsEFManagerVisualProcUpdate;
    ep->effect_vars.common.vel.x = 0.0F;
    ep->effect_vars.common.vel.y = 0.0F;
    ep->effect_vars.common.vel.z = 0.0F;
    ep->effect_vars.common.size = kind;
    if (kind == nNDSVisualEffectDust)
    {
        ep->effect_vars.common.vel.x = (f32)-lr * 1.5F;
        ep->effect_vars.common.vel.y = 2.0F;
    }
    else if ((kind == nNDSVisualEffectCoin) ||
             (kind == nNDSVisualEffectSparkle))
    {
        ep->effect_vars.common.vel.y = 2.5F;
    }
    ep->fighter_gobj = fighter_gobj;
    if (fighter_gobj != NULL)
    {
        FTStruct *fp = ftGetStruct(fighter_gobj);
        DObj *joint = NULL;

        if (fp != NULL)
        {
            joint = fp->joints[nFTPartsJointTopN];
            fp->is_effect_attach = TRUE;
        }
        dobj->user_data.p = joint;
        if (joint != NULL)
        {
            Vec3f joint_pos = { 0.0F, 0.0F, 0.0F };

            gmCollisionGetFighterPartsWorldPosition(joint, &joint_pos);
            dobj->translate.vec.f = joint_pos;
        }
    }
    gcAddGObjProcess(effect_gobj, ndsEFManagerVisualProcUpdate,
                     nGCProcessKindFunc, 3);
    gcAddGObjDisplay(effect_gobj, gcDrawDObjTreeForGObj, 18, 2, -1);
    gNdsVisualEffectCreateCount++;
    gNdsVisualEffectActiveCount++;
    if (gNdsVisualEffectActiveCount > gNdsVisualEffectMaxActiveCount)
    {
        gNdsVisualEffectMaxActiveCount = gNdsVisualEffectActiveCount;
    }
    gNdsVisualEffectKindMask |= 1u << (u32)kind;
    return effect_gobj;
}

/* THE MATCH IS ep->fighter_gobj AND NOTHING ELSE, because that is what source
 * does. ftMainSetStatus calls ftParamProcStopEffect whenever the caller omits
 * FTSTATUS_PRESERVE_EFFECT (ftmain.c:4449); that runs ftParamRunProcEffect over
 * gGCCommonLinks[nGCCommonLinkIDEffect] and ejects EVERY effect whose
 * ep->fighter_gobj matches, never asking what kind of effect it is.
 *
 * This walk used to carry `&& ndsEFManagerIsVisualEffectGObj(...)` in the match,
 * and that predicate is true only when dobj->dl is one of the
 * sNdsVisualTemplates[] display lists -- only the PROCEDURAL stand-ins. A source
 * EFDesc effect carries the source model's display list, so it failed the test
 * and NOTHING IN THE BUILD EVER EJECTED IT. The filter was harmless while the
 * source path drew nothing; it became a leak the moment
 * NDS_SOURCE_EFFECTS_FULL made those effects real. Measured before the fix:
 * three guards in one match left three shields drawing, link-15 draw count
 * 1 -> 2 -> 3 and never down, still +3/frame 494 tics after the first spawn.
 *
 * So the kind test demotes from a MATCH filter to a TEARDOWN discriminator: the
 * two kinds are allocated differently and must be released differently. Source
 * effects mirror ftParamStopEffect (ftparam.c) exactly. */
void ndsEFManagerStopAttachedEffects(GObj *fighter_gobj)
{
    GObj *effect_gobj = gGCCommonLinks[nGCCommonLinkIDEffect];

    if (fighter_gobj == NULL)
    {
        return;
    }
    while (effect_gobj != NULL)
    {
        GObj *next = effect_gobj->link_next;
        EFStruct *ep = efGetStruct(effect_gobj);

        if ((ep != NULL) && (ep->fighter_gobj == fighter_gobj))
        {
            if (ndsEFManagerIsVisualEffectGObj(effect_gobj) != FALSE)
            {
                ndsEFManagerDestroyVisualEffect(effect_gobj);
            }
            else
            {
                if (ep->xf != NULL)
                {
                    lbParticleEjectStructID(ep->xf->generator_id,
                                            ep->bank_id >> 3);
                }
                efManagerSetPrevStructAlloc(ep);
                gcEjectGObj(effect_gobj);
                NDS_DIAG(gNdsEFManagerSourceEffectStopCount++);
            }
        }
        effect_gobj = next;
    }
}

/* ------------------------------------------------------------------------
 * EFDesc FILE-OFFSET RESOLUTION
 *
 * The root cause of the owner's 2026-08-01 "the KO burst freezes the game",
 * and -- because it is systemic -- of the heap exhaustion that has been read
 * as "source effects are too expensive" for this whole campaign.
 *
 * On N64, llEFCommonEffects2DeadExplodeDefaultDObjDesc and its ~180 siblings
 * are ABSOLUTE linker symbols: the symbol's ADDRESS *is* the byte offset into
 * the effect file, so `&llFoo` evaluates to something like 0x4F08 and
 * efManagerMakeEffect's raw `addr + effect_desc->o_dobjsetup` arithmetic is
 * correct. This port supplies them from a generated header as
 * `static uintptr_t llFoo = 0x4F08u`, so `&llFoo` is the VARIABLE'S ADDRESS in
 * main RAM, not 0x4F08 -- and every EFDesc initialiser in the decomp is written
 * `&llFoo`. All 182 references in efmanager.c are &-prefixed; none reads the
 * value, so nothing else caught it.
 *
 * The port's reloc design normally absorbs exactly this: a symbol's address is
 * a lookup TOKEN and ndsRelocGetFileData translates it. efManagerMakeEffect
 * does not go through that translation -- it adds the field to the file base
 * directly -- so this one seam kept the N64 assumption.
 *
 * The failure is not a wrong picture, it is a hang. `addr + &llFoo` is roughly
 * 0x023xxxxx + 0x021xxxxx = 0x044xxxxx, far outside the DS's 4 MB, and
 * gcSetupCustomDObjs then walks that as a DObjDesc tree and allocates a
 * 136-byte DObj per bogus node until syMallocSet gives up in its `for (;;)`.
 * Captured verbatim: MALLOCOVF=1 req=136 head=112, gcSetupCustomDObjs with
 * dobjdesc=0x446da28, under efManagerMakeEffect(dEFManagerDeadExplodeEffectDesc)
 * from ftCommonDeadLeftSetStatus. Note what this means for the earlier
 * measurement that priced a source effect at "~5 DObjs": that was never the
 * cost of the effect, it was a runaway walk over garbage.
 *
 * Recovering the offset is one dereference, because the generated symbol still
 * HOLDS it. The guard makes that idempotent, which matters: efManagerInitEffects
 * runs once per scene, and two of these descs have their offsets reassigned at
 * runtime from address-valued tables. */
static intptr_t ndsEFManagerResolveOffset(intptr_t value)
{
    /* File offsets are small (the largest in the generated header is ~0xD000);
     * anything at or above 0x01000000 is a RAM address, i.e. still unresolved.
     * Zero is meaningful -- efManagerMakeEffect tests it -- and passes through. */
    if ((uintptr_t)value >= 0x01000000u)
    {
        gNdsEFDescResolveCount++;
        return (intptr_t) * (uintptr_t *)value;
    }
    return value;
}

/* Byte span of the LOADED file a desc offsets into, or 0 when this port has no
 * way to know. file_head is a pointer to a slot, not a file id, so every entry
 * here is a slot-address comparison and the table has to be written out.
 *
 * The three EF common files were the whole table until 2026-08-03, and the two
 * fighter files below are why that mattered: a desc whose file_head is not
 * listed gets span 0, and span 0 makes ndsEFManagerResolveDescOffsets return
 * before it validates anything at all. The shield (&gFTManagerCommonFile) and
 * Fox's reflector (&gFTDataFoxSpecial2) were both in that hole. Returning 0 has
 * to mean "no such file", not "a file I decline to check", or the fail-closed
 * path below is decoration. */
static size_t ndsEFManagerFileSpanSource(void **file_head)
{
    if (file_head == &gEFManagerFiles[0])
    {
        return ndsRelocGetLoadedFileSize(&llEFCommonEffects1FileID);
    }
    if (file_head == &gEFManagerFiles[1])
    {
        return ndsRelocGetLoadedFileSize(&llEFCommonEffects2FileID);
    }
    if (file_head == &gEFManagerFiles[2])
    {
        return ndsRelocGetLoadedFileSize(&llEFCommonEffects3FileID);
    }
    if (file_head == &gITManagerCommonData)
    {
        /* P2-3f53: item common data is linked and loaded by
         * battleship_item_link_core.c. dEFManagerMBallThrownEffectDesc begins
         * with this source slot before its maker substitutes the temporary
         * per-effect base used by efManagerMakeEffect. Configurations without
         * the item core never load that data, so the compare stays out of
         * their link closure. */
        return ndsRelocGetLoadedFileSize(&llITCommonDataFileID);
    }
    if (file_head == &gFTManagerCommonFile)
    {
        return ndsRelocGetLoadedFileSize(&llFTManagerCommonFileID);
    }
    if (file_head == &gFTDataFoxSpecial2)
    {
        return ndsRelocGetLoadedFileSize(&llFoxSpecial2FileID);
    }
    if (file_head == &gFTMarioFileSpecial2)
    {
        return ndsRelocGetLoadedFileSize(&llMarioSpecial2FileID);
    }
#if NDS_LUIGI
    /* ftdata.c lists llMarioSpecial2FileID as Luigi's and Metal Mario's
     * Special2 too: one pipe file, three slots, and the pipe's desc names
     * whichever slot its last maker chose. A slot missing here gave span 0,
     * which no retry can ever map, so a pipe desc deferred while it named
     * Luigi's slot stayed disabled and the next pipe built a bare GObj. */
    if (file_head == &gFTDataLuigiSpecial2)
    {
        return ndsRelocGetLoadedFileSize(&llMarioSpecial2FileID);
    }
#endif
#if NDS_MMARIO
    if (file_head == &gFTDataMMarioSpecial2)
    {
        return ndsRelocGetLoadedFileSize(&llMarioSpecial2FileID);
    }
#endif
    if (file_head == &gFTDataFoxSpecial3)
    {
        return ndsRelocGetLoadedFileSize(&llFoxSpecial3FileID);
    }
#if NDS_DONKEY
    if (file_head == &gFTDataDonkeySpecial2)
    {
        /* BattleShip dEFManagerDonkeyEntryTaruEffectDesc owns DonkeySpecial2.
         * Keep the same deferred-file validation used by Mario's pipe and
         * Fox's Arwing/reflector; otherwise the source descriptor's linker
         * symbol addresses remain unresolved DS RAM tokens. */
        return ndsRelocGetLoadedFileSize(&llDonkeySpecial2FileID);
    }
#endif
    if (file_head == &gFTDataSamusSpecial2)
    {
        /* BattleShip dEFManagerSamusEntryPointEffectDesc owns SamusSpecial2.
         * Like the already-landed entry descriptors, these offsets are
         * linker-symbol addresses until this resolver sees the real file
         * span, and the file is not resident when efManagerInitEffects first
         * walks the table. Charge Shot itself is a WPDesc backed by
         * SamusSpecial1, not an EFDesc. */
        return ndsRelocGetLoadedFileSize(&llSamusSpecial2FileID);
    }
#if NDS_LINK
    if (file_head == &gFTDataLinkSpecial2)
    {
        /* BattleShip's Link entry wave, entry beam, and Spin Attack effect all
         * own LinkSpecial2. The file is intentionally loaded after the effect
         * table is initialized, so keep these descriptors on the same deferred
         * residency/recovery path as the other landed fighter effects. */
        return ndsRelocGetLoadedFileSize(&llLinkSpecial2FileID);
    }
#endif
    if (file_head == &gFTDataPikachuSpecial3)
    {
        /* dEFManagerThunderJoltEffectDesc owns PikachuSpecial3 (the same
         * file the grounded Thunder Jolt weapon draws from). Same deferred
         * residency/recovery path as the other landed fighter effects. */
        return ndsRelocGetLoadedFileSize(&llPikachuSpecial3FileID);
    }
    if (file_head == &gFTDataPikachuSpecial2)
    {
        /* dEFManagerPikachuThunderShockEffectDesc owns PikachuSpecial2; it is
         * the shock burst ftcommonattacks4.c spawns from his up smash. */
        return ndsRelocGetLoadedFileSize(&llPikachuSpecial2FileID);
    }
    if (file_head == &gFTDataPikachuModel)
    {
        /* dEFManagerPikachuThunderTrailEffectDesc draws Thunder's bolt segments
         * straight out of PikachuModel (llPikachuModelThunderTrail*). */
        return ndsRelocGetLoadedFileSize(&llPikachuModelFileID);
    }
    if (file_head == &gFTDataYoshiSpecial2)
    {
        /* dEFManagerYoshiEntryEggEffectDesc: the entry egg his Appear cracks
         * out of (efmanager.c:1312). */
        return ndsRelocGetLoadedFileSize(&llYoshiSpecial2FileID);
    }
    if (file_head == &gFTDataYoshiSpecial3)
    {
        /* dEFManagerYoshiEggLayEffectDesc: the egg the victim of Egg Lay
         * wears, with its wait/break/throw anim joints (efmanager.c:1345). */
        return ndsRelocGetLoadedFileSize(&llYoshiSpecial3FileID);
    }
    if (file_head == &gFTDataYoshiModel)
    {
        /* dEFManagerYoshiEggEscapeEffectDesc draws the escape burst straight
         * out of YoshiModel (efmanager.c:1375). */
        return ndsRelocGetLoadedFileSize(&llYoshiModelFileID);
    }
    if (file_head == &gFTDataPurinSpecial2)
    {
        /* dEFManagerPurinSingEffectDesc: Sing's note ring (efmanager.c:824). */
        return ndsRelocGetLoadedFileSize(&llPurinSpecial2FileID);
    }
    if (file_head == &gFTNessFileModel)
    {
        /* PK Thunder's wave/trail/reflected-trail descriptors all own
         * NessModel.  Without this span the resolver can defer them while the
         * slot is NULL, but can never recover them after FTManager loads the
         * model; efManagerMakeEffect then returns a bare GObj with no DObj and
         * the source maker dereferences it immediately. */
        return ndsRelocGetLoadedFileSize(&llNessModelFileID);
    }
    if (file_head == &gFTNessFileSpecial2)
    {
        /* PSI Magnet's source descriptor owns NessSpecial2 and needs the same
         * deferred-residency recovery contract. */
        return ndsRelocGetLoadedFileSize(&llNessSpecial2FileID);
    }
    if (file_head == &gFTDataKirbySpecial2)
    {
        /* Vulcan Jab, the four Final Cutter descs and the entry star (efmanager.c:704,896..986,1226). */
        return ndsRelocGetLoadedFileSize(&llKirbySpecial2FileID);
    }
#if NDS_CAPTAIN
    if (file_head == &gFTDataCaptainSpecial2)
    {
        /* dEFManagerCaptainEntryCarEffectDesc (efmanager.c:1495) and
         * dEFManagerCaptainFalconKickEffectDesc (:760) both own
         * CaptainSpecial2 -- the Falcon Flyer AND the Falcon Kick effect are
         * in that one file. */
        return ndsRelocGetLoadedFileSize(&llCaptainSpecial2FileID);
    }
    if (file_head == &gFTDataCaptainSpecial3)
    {
        /* dEFManagerCaptainFalconPunchEffectDesc (efmanager.c:790). */
        return ndsRelocGetLoadedFileSize(&llCaptainSpecial3FileID);
    }
#endif
    return 0u;
}

#include <nds/nds_reloc_assets.h>

static size_t ndsEFManagerFileSpan(void **file_head)
{
    size_t span = ndsEFManagerFileSpanSource(file_head);

    /* A P4 content's special files load into its parent's globals: when the
     * slot holds a file other than the parent's own (Ganondorf's re-skinned
     * Falcon Kick file in Captain's Special2), the span is that file's. */
    if ((span == 0u) && (file_head != NULL) && (*file_head != NULL))
    {
        u32 asset = 0u;
        u32 offset = 0u;

        if ((ndsRelocGetLoadedPointerProvenance(*file_head, &asset,
                                                &offset) != FALSE) &&
            (offset == 0u))
        {
            span = ndsRelocGetLoadedFileSize((const void *)(uintptr_t)asset);
        }
    }
    return span;
}

/* EFDesc offsets are SOURCE-file offsets. Compact fighter packs keep only the
 * spans that battle actually consumes, so `base + source_offset` is not valid
 * for them. Translate through the same source->packed map used by the reloc
 * backend, then validate the resulting relative address against the live
 * packed file. For ordinary files ndsRelocNativeAssetAddress is identity, so
 * this remains the old bounds check. Zero is the source's "no field" token. */
static sb32 ndsEFManagerMapFileOffset(void *base, size_t span,
                                      intptr_t source_offset,
                                      intptr_t *mapped_offset)
{
    uintptr_t relative;

    if (mapped_offset == NULL)
    {
        return FALSE;
    }
    if (source_offset == 0)
    {
        *mapped_offset = 0;
        return TRUE;
    }
    if ((base == NULL) || (source_offset < 0) ||
        ((uintptr_t)source_offset > 0xffffffffu))
    {
        return FALSE;
    }
#if (NDS_1P_GAME || NDS_MENU_SHELL) || NDS_COMPACT_BATTLE_FIGHTERS
    {
        const void *mapped = ndsRelocNativeAssetAddress(
            base, (u32)(uintptr_t)source_offset);

        if (mapped == NULL)
        {
            /* A DESC FIELD CAN NAME A DISPLAY LIST, NOT A DATA SPAN.
             *
             * An EFDesc carrying neither 0x1 nor 0x4 hands
             * `*file_head + o_dobjsetup` straight to gcAddDObjForGObj, which
             * stores it as DObj::dv (efmanager.c:2044, objman.c:1420).
             * dEFManagerYoshiShieldEffectDesc and
             * dEFManagerYoshiEggEscapeEffectDesc both do, and both name
             * YoshiModel 0xA860. The compact battle pack PRUNES geometry and
             * leaves one ENDDL + source-offset identity cell per retained
             * root, outside every retained DATA span, so the data resolver
             * answers NULL for a perfectly valid source root and the whole
             * descriptor is disabled for the match. That is the owner's
             * invisible guard egg, and it is upstream of every renderer arm
             * anyone has added for it: no effect GObj and no DObj are created
             * at all, so nothing ever reaches a native owner to be admitted.
             *
             * ndsRelocNativeRootAddress is the cell-aware resolver the weapon
             * side already uses for this exact root
             * (battleship_wpmanager_core.c:377-379). It is the identity on an
             * unpacked file and NULL for an offset that is not a root, so no
             * descriptor that maps today changes behaviour. */
            mapped = ndsRelocNativeRootAddress(
                base, (u32)(uintptr_t)source_offset);
        }
        if (mapped == NULL)
        {
            return FALSE;
        }
        relative = (uintptr_t)mapped - (uintptr_t)base;
    }
#else
    relative = (uintptr_t)source_offset;
#endif
    if (relative >= span)
    {
        return FALSE;
    }
    *mapped_offset = (intptr_t)relative;
    return TRUE;
}

static sb32 ndsEFManagerMapDescOffsets(const EFDesc *desc, EFDesc *mapped)
{
    size_t span;
    void *base;

    if ((desc == NULL) || (mapped == NULL) || (desc->file_head == NULL))
    {
        return FALSE;
    }
    base = *desc->file_head;
    span = ndsEFManagerFileSpan(desc->file_head);
    if ((base == NULL) || (span == 0u))
    {
        return FALSE;
    }
    *mapped = *desc;
    return
        ndsEFManagerMapFileOffset(base, span, desc->o_dobjsetup,
                                  &mapped->o_dobjsetup) &&
        ndsEFManagerMapFileOffset(base, span, desc->o_mobjsub,
                                  &mapped->o_mobjsub) &&
        ndsEFManagerMapFileOffset(base, span, desc->o_anim_joint,
                                  &mapped->o_anim_joint) &&
        ndsEFManagerMapFileOffset(base, span, desc->o_matanim_joint,
                                  &mapped->o_matanim_joint);
}

/* Resolving the offsets is necessary but not sufficient: a correct offset into
 * a file this port never shipped is still a walk over unrelated heap.
 * lbRelocGetExternHeapFile returns the raw uninitialised malloc when an asset
 * is absent, and lbRelocGetFileSize then answers sizeof(Sprite), so the base
 * pointer looks perfectly valid and `base + 0x4F08` lands twenty kilobytes past
 * it -- which is the CPU abort that replaced the malloc spin once the offsets
 * were fixed.
 *
 * Neutralising the desc uses a door the source already opens: efManagerMakeEffect
 * returns the bare GObj as soon as proc_display is NULL, before it touches
 * file_head at all. So a desc whose file cannot back it produces an effect GObj
 * with no DObj tree -- nothing drawn, nothing walked -- and the guarded
 * accessors downstream see a NULL DObjGetStruct and return cleanly. */
/* Descs whose file was not resident at efManagerInitEffects time.
 *
 * THE TABLE MUST HOLD EVERY DESC THE RESOLVER CAN HAND IT. A desc it cannot
 * remember is a desc it can never re-enable, and the paragraph above is then
 * false in the one way that matters: `efManagerMakeEffect` answers a
 * permanently-neutralised desc with a GObj carrying NO DObj tree, and the
 * source makers do NOT all guard that. `efManagerCaptainEntryCarMakeEffect`
 * walks `DObjGetStruct(effect_gobj)->child->child->child` (efmanager.c:5639)
 * on the very next line, so a lost slot is a data abort, not a missing effect.
 *
 * Four slots covered the closed Mario/Fox set with one spare. With Donkey and
 * Captain landed the resolver visits SEVEN deferrable descs -- Mario's pipe,
 * Fox's Arwing and reflector, DK's barrel, and Falcon's Flyer/Kick/Punch --
 * so the last three overflowed and stayed disabled for the whole match. Board
 * row P2-3f10 measured exactly that at Falcon's entry: `EFDESC disabled=7
 * unknownfile=7 recover=2 overflow=3`, `CARDESC proc=(nil)`, then an
 * ABORT-mode (`cpsr` 0x…97) data abort on `dobj->child`. The size is derived
 * from the two desc lists below, so another fighter cannot re-open this by
 * adding a desc and forgetting a number. Overflow stays counted rather than
 * silently dropped, because "the retry table was full" and "the file never
 * loaded" are different failures and must not read alike. */
/* A single list owns both resolver visits and deferral capacity. */
#define NDS_EF_MANAGER_DESCS(X) \
    X(dEFManagerDeadExplodeEffectDesc) \
    X(dEFManagerDamageSlashEffectDesc) \
    X(dEFManagerShockSmallEffectDesc) \
    X(dEFManagerDamageFlyOrbsEffectDesc) \
    X(dEFManagerDamageSpawnOrbsEffectDesc) \
    X(dEFManagerImpactWaveEffectDesc) \
    X(dEFManagerDamageFlySparksEffectDesc) \
    X(dEFManagerDamageSpawnSparksEffectDesc) \
    X(dEFManagerDamageFlyMDustEffectDesc) \
    X(dEFManagerDamageSpawnMDustEffectDesc) \
    X(dEFManagerFireSparkEffectDesc) \
    X(dEFManagerStarRodSparkEffectDesc) \
    X(dEFManagerShieldEffectDesc) \
    X(dEFManagerCatchSwirlEffectDesc) \
    /* itMainSetFighterHold always spawns BattleShip's item-pickup swirl. Its
     * EFCommonEffects3 descriptor carries four &ll... linker symbols in fields
     * efManagerMakeEffect treats as byte offsets. Leaving it out of this resolver
     * therefore makes the LinkBomb hold path walk DS RAM as a DObjDesc tree. */ \
    X(dEFManagerItemGetSwirlEffectDesc) \
    X(dEFManagerReflectBreakEffectDesc) \
    X(dEFManagerMarioEntryDokanEffectDesc) \
    X(dEFManagerFoxEntryArwingEffectDesc) \
    X(dEFManagerRebirthHaloEffectDesc) \
    X(dEFManagerFoxReflectorEffectDesc)

/* THE PER-ROSTER DESCS, as a list rather than a run of hand-written calls, so
 * the deferral table's size assertion below counts them. A fighter landing an
 * effect desc adds one line here and nothing else -- which is what P2-3f10
 * needed and did not have: Falcon's three descs were resolved by name, so
 * nothing tied them to NDS_EF_DEFERRED_MAX and the table silently overflowed. */
#if NDS_DONKEY
/* P2-3 admits DK's source barrel entry effect at the same seam as the
 * already-qualified Mario/Fox entry descriptors.  The decomp initializer
 * stores &llDonkeySpecial2* linker symbols in offset fields, so this must
 * run before efManagerMakeEffect performs its source `base + offset` math. */
#define NDS_EF_ROSTER_DESCS_DONKEY(X) \
    X(dEFManagerDonkeyEntryTaruEffectDesc)
#else
#define NDS_EF_ROSTER_DESCS_DONKEY(X)
#endif
/* SamusSpecial2 backs her source entry point and grapple beam. Keep both in
 * the same resolve/defer contract as the already-landed Mario/Fox/DK/Falcon
 * fighter-file effects. Charge Shot is a weapon owner, so it does not belong
 * in this EFDesc list. */
#define NDS_EF_ROSTER_DESCS_SAMUS(X) \
    X(dEFManagerSamusEntryPointEffectDesc) \
    X(dEFManagerSamusGrappleBeamEffectDesc)
#if NDS_CAPTAIN
/* Falcon's three source descriptors carry &llCaptainSpecial2/3* linker symbols
 * in their offset fields, the same as DK's barrel above, so they need the same
 * resolve before efManagerMakeEffect does `base + offset`. The Flyer is the
 * entry effect; the Kick and Punch descs are reached from
 * ftcaptainspeciallw.c / ftcaptainspecialn.c. */
#define NDS_EF_ROSTER_DESCS_CAPTAIN(X) \
    X(dEFManagerCaptainEntryCarEffectDesc) \
    X(dEFManagerCaptainFalconKickEffectDesc) \
    X(dEFManagerCaptainFalconPunchEffectDesc)
#else
#define NDS_EF_ROSTER_DESCS_CAPTAIN(X)
#endif
#if NDS_LINK
#define NDS_EF_ROSTER_DESCS_LINK(X) \
    X(dEFManagerLinkEntryWaveEffectDesc) \
    X(dEFManagerLinkEntryBeamEffectDesc) \
    X(dEFManagerLinkSpinAttackEffectDesc)
#else
#define NDS_EF_ROSTER_DESCS_LINK(X)
#endif
/* Pikachu's three fighter-file descs carry &llPikachu* linker symbols in their
 * offset fields exactly like DK's barrel, so they take the same resolve. The
 * thrown ball itself is shared item-common data and is resolved above.
 * dEFManagerPikachuUnkEffectDesc remains intentionally unresolved in this
 * package: the current DS configuration has no reachable path to its maker, so
 * admitting it would increase the live resolver set without runtime coverage. */
#define NDS_EF_ROSTER_DESCS_PIKACHU(X) \
    X(dEFManagerThunderJoltEffectDesc) \
    X(dEFManagerPikachuThunderTrailEffectDesc) \
    X(dEFManagerPikachuThunderShockEffectDesc)

/* Shared Master-Ball entry rays. BattleShip's common entry path reaches this
 * descriptor for BOTH Pikachu and Purin. Its four &llEFCommonEffects3... fields
 * are linker-symbol addresses in the decomp and must be converted to source
 * byte offsets before efManagerMakeEffect adds them to gEFManagerFiles[2].
 * Leaving the desc under Pikachu alone made a Purin-only build hand a RAM
 * address to gcSetupCustomDObjs, which then allocated 136-byte DObjs until the
 * scene heap exhausted. Keep one shared row so Pikachu+Purin never double-count
 * the resolver/deferral capacity either. */
#define NDS_EF_ROSTER_DESCS_MBALL_RAYS(X) \
    X(dEFManagerMBallRaysEffectDesc)
/* The source shield wrapper also creates an EFDesc tree. Resolve its model
 * offset alongside Yoshi's entry and Egg Lay effects. */
#define NDS_EF_ROSTER_DESCS_YOSHI(X) \
    X(dEFManagerYoshiShieldEffectDesc) \
    X(dEFManagerYoshiEntryEggEffectDesc) \
    X(dEFManagerYoshiEggLayEffectDesc) \
    X(dEFManagerYoshiEggEscapeEffectDesc)
/* Purin's fighter-file descs carry &llPurin* linker symbols (admit_fighter.py). */
#define NDS_EF_ROSTER_DESCS_PURIN(X) \
    X(dEFManagerPurinSingEffectDesc)
/* Ness's five fighter-file descs carry &llNess* linker symbols, the same shape
 * as Yoshi's and Pikachu's above (decomp efmanager.c:1012-1160). He was the
 * only landed-or-pending kind with no block here at all, so his specials
 * resolved nothing: PSI Magnet, PK Thunder's trail and wave, the reflected
 * trail and PK Flash all reach efManagerMakeEffect* in the source (:4958,
 * :5035, :5085, :5111, :5138) and had no desc for the resolver to visit.
 * Found by the P2-3 readiness sweep, 2026-09-04.
 *
 * The deferral capacity is derived from this enabled roster list. */
#define NDS_EF_ROSTER_DESCS_NESS(X) \
    X(dEFManagerNessPsychicMagnetEffectDesc) \
    X(dEFManagerNessPKThunderTrailEffectDesc) \
    X(dEFManagerNessPKReflectTrailEffectDesc) \
    X(dEFManagerNessPKThunderWaveEffectDesc) \
    X(dEFManagerNessPKFlashEffectDesc)
/* Kirby's fighter-file descs carry &llKirby* linker symbols (admit_fighter.py). */
#define NDS_EF_ROSTER_DESCS_KIRBY(X) \
    X(dEFManagerVulcanJabEffectDesc) \
    X(dEFManagerKirbyCutterUpEffectDesc) \
    X(dEFManagerKirbyCutterDownEffectDesc) \
    X(dEFManagerKirbyCutterDrawEffectDesc) \
    X(dEFManagerKirbyCutterTrailEffectDesc) \
    X(dEFManagerKirbyEntryStarEffectDesc)
/* The thrown Poke Ball descriptor's llITCommonData* fields must be turned into
 * offsets before efManagerMBallThrownMakeEffect swaps file_head to its
 * temporary derived base. Its initializer names &gITManagerCommonData, which
 * battleship_item_link_core.c defines only with the item core, so the entry is
 * gated exactly like the span compare in ndsEFManagerFileSpan. */
#define NDS_EF_ROSTER_DESCS_ITEM(X) \
    X(dEFManagerMBallThrownEffectDesc)
#define NDS_EF_ROSTER_DESCS(X) \
    NDS_EF_ROSTER_DESCS_ITEM(X) \
    NDS_EF_ROSTER_DESCS_DONKEY(X) \
    NDS_EF_ROSTER_DESCS_SAMUS(X) \
    NDS_EF_ROSTER_DESCS_CAPTAIN(X) \
    NDS_EF_ROSTER_DESCS_LINK(X) \
    NDS_EF_ROSTER_DESCS_PIKACHU(X) \
    NDS_EF_ROSTER_DESCS_MBALL_RAYS(X) \
    NDS_EF_ROSTER_DESCS_YOSHI(X) \
    NDS_EF_ROSTER_DESCS_PURIN(X) \
    NDS_EF_ROSTER_DESCS_NESS(X) \
    NDS_EF_ROSTER_DESCS_KIRBY(X)

#define NDS_EF_DESC_COUNT_ONE(name) + 1u
#define NDS_EF_DEFERRED_MAX (0u NDS_EF_MANAGER_DESCS(NDS_EF_DESC_COUNT_ONE) \
    NDS_EF_ROSTER_DESCS(NDS_EF_DESC_COUNT_ONE))
static EFDesc *sNdsEFDeferredDescs[NDS_EF_DEFERRED_MAX];
static void (*sNdsEFDeferredProcs[NDS_EF_DEFERRED_MAX])(GObj *);
/* What a slot's last failed retry saw: the loaded-file epoch (+1, so 0 means
 * not yet tried) and the desc's file slot. The mapping is a function of those
 * two and the desc's own offsets, so it is retried only when one changed. */
static u32 sNdsEFDeferredTriedEpoch[NDS_EF_DEFERRED_MAX];
static void *sNdsEFDeferredTriedBase[NDS_EF_DEFERRED_MAX];
static u32 sNdsEFDeferredCount;

static void ndsEFManagerResetDeferredDescs(void)
{
    u32 i;

    /* EFDesc globals outlive the taskman arena. If a previous match never
     * loaded the fighter file for one deferred desc, that desc still has its
     * display callback cleared here. Restore the source definition before the
     * new match sweeps residency again; otherwise "Mario-only match, then Fox"
     * permanently disables Fox's entry effect. Recovered entries are already
     * restored and their table slot is NULL, so this is idempotent. */
    for (i = 0u; i < sNdsEFDeferredCount; i++)
    {
        if ((sNdsEFDeferredDescs[i] != NULL) &&
            (sNdsEFDeferredProcs[i] != NULL))
        {
            sNdsEFDeferredDescs[i]->proc_display = sNdsEFDeferredProcs[i];
        }
        sNdsEFDeferredDescs[i] = NULL;
        sNdsEFDeferredProcs[i] = NULL;
        sNdsEFDeferredTriedEpoch[i] = 0u;
        sNdsEFDeferredTriedBase[i] = NULL;
    }
    sNdsEFDeferredCount = 0u;
}

static void ndsEFManagerDeferDesc(EFDesc *desc)
{
    u32 i;

    for (i = 0u; i < sNdsEFDeferredCount; i++)
    {
        if (sNdsEFDeferredDescs[i] == desc)
        {
            return;
        }
    }
    if (sNdsEFDeferredCount >= NDS_EF_DEFERRED_MAX)
    {
        gNdsEFDescDeferOverflowCount++;
        return;
    }
    sNdsEFDeferredDescs[sNdsEFDeferredCount] = desc;
    sNdsEFDeferredProcs[sNdsEFDeferredCount] = desc->proc_display;
    sNdsEFDeferredTriedEpoch[sNdsEFDeferredCount] = 0u;
    sNdsEFDeferredTriedBase[sNdsEFDeferredCount] = NULL;
    sNdsEFDeferredCount++;
}

/* Call before making an effect whose file loads after startup. Restores
 * proc_display once the span is real and the slot is populated, and applies the
 * same bounds check the startup path would have. Idempotent and cheap: it walks
 * at most four entries and clears each one the first time it succeeds, so it is
 * not a per-effect cost after the file arrives. */
void ndsEFManagerRetryDeferredDescs(void)
{
    /* P2-2p8 (2026-10-05): every effect maker calls this, and a desc whose
     * fighter is not in the match never leaves the table -- the comment above
     * predates every kind's descs being deferrable. In forced four-Pikachu
     * Thunder frames the retries (file span, token chain, loaded-file scans)
     * cost ~110K. A slot is tried again only when the loaded-file table or the
     * desc's file slot changed since it last failed. */
    const u32 epoch = ndsRelocLoadedFilesEpoch() + 1u;
    u32 i;

    for (i = 0u; i < sNdsEFDeferredCount; i++)
    {
        EFDesc *desc = sNdsEFDeferredDescs[i];
        EFDesc mapped;
        void *base;

        if (desc == NULL)
        {
            continue;
        }
        base = (desc->file_head != NULL) ? *desc->file_head : NULL;
        if ((sNdsEFDeferredTriedEpoch[i] == epoch) &&
            (sNdsEFDeferredTriedBase[i] == base))
        {
            continue;
        }
        sNdsEFDeferredTriedEpoch[i] = epoch;
        sNdsEFDeferredTriedBase[i] = base;
        /* Do not clear the retry slot until the SOURCE offsets can actually be
         * represented by the current file image. With compact fighter packs,
         * comparing those source offsets directly to packed data_size falsely
         * rejected NessModel and permanently left PK Thunder's proc_display
         * NULL after the fighter loaded. The next source maker then received a
         * bare GObj and dereferenced a NULL DObj. */
        if (ndsEFManagerMapDescOffsets(desc, &mapped) == FALSE)
        {
            continue;
        }
        sNdsEFDeferredDescs[i] = NULL;
        desc->proc_display = sNdsEFDeferredProcs[i];
        gNdsEFDescDeferRecoverCount++;
    }
}

static void ndsEFManagerResolveDescOffsets(EFDesc *desc)
{
    size_t span;
    EFDesc mapped;

    desc->o_dobjsetup     = ndsEFManagerResolveOffset(desc->o_dobjsetup);
    desc->o_mobjsub       = ndsEFManagerResolveOffset(desc->o_mobjsub);
    desc->o_anim_joint    = ndsEFManagerResolveOffset(desc->o_anim_joint);
    desc->o_matanim_joint = ndsEFManagerResolveOffset(desc->o_matanim_joint);

    if (desc->proc_display == NULL) { return; }

    /* The thrown Poke Ball offsets do not belong to the file its initializer
     * names, so they cannot be span-checked against it.
     *
     * 251_ITCommonData.c declares every one of them
     * `extern u8 dITCommonObject_MBall_Item_*`: they address ITCommonObject
     * (file 86). The maker reads the fixed-up pointer at ITCommonData+0x6E4,
     * subtracts 0x9430 from it to recover ITCommonObject's base, and points
     * file_head at that derived base for the duration of one construction.
     * Checking 0x9430..0x9810 against ITCommonData's own 3,392 bytes therefore
     * rejects on principle -- and a rejected desc is deferred with its
     * proc_display cleared, which is why the effect produced a GObj with a
     * NULL DObj and faulted on the first Pikachu entry (2026-09-21, P03).
     *
     * ndsEFManagerMBallThrownMakeEffectChecked owns the residency question for
     * this one descriptor instead, testing the two pointers the maker actually
     * dereferences. */
    if (desc == &dEFManagerMBallThrownEffectDesc)
    {
        return;
    }
    /* Kirby's spit-out and lose-copy stars are the same construction: both
     * read the fixed-up pointer at ITCommonData+0x4D4, subtract 0x5458 to
     * recover ITCommonObject's base, and offset into THAT file. Same reason,
     * same exemption; ndsEFManagerKirbyStar*Checked below own their residency. */
    if ((desc == &dEFManagerCaptureKirbyStarEffectDesc) ||
        (desc == &dEFManagerLoseKirbyStarEffectDesc))
    {
        return;
    }
    span = ndsEFManagerFileSpan(desc->file_head);
    if (span == 0u)
    {
        /* No span means the table above does not know this desc's file, so the
         * offset checks below would be theatre. The NULL test is NOT theatre:
         * an empty file slot makes efManagerMakeEffect compute 0 + offset and
         * hand gcSetupCustomDObjs a DObjDesc in low memory, which is fatal
         * whatever the span is, and this early return used to skip it.
         *
         * Counted rather than silent. Before 2026-08-03 this branch swallowed
         * the shield and Fox's reflector without a trace, and "unvalidated"
         * read exactly like "validated and fine". It must read 0 for the P1
         * desc set now that the table covers both fighter files. */
        gNdsEFDescUnknownFileCount++;
        gNdsEFDescUnknownFileLast = (u32)(uintptr_t)desc;
        if (*desc->file_head == NULL)
        {
            /* DEFERRED, NOT DEAD. efManagerInitEffects resolves every desc once
             * at startup, but gFTDataFoxSpecial2 is a Fox special-move file that
             * is not resident yet at that point -- so the reflector was being
             * disabled for a file that simply had not loaded, and stayed
             * disabled forever because this function returns early once
             * proc_display is NULL and can never re-enable it. Measured
             * 2026-08-03: EFDESC disabled=1 unknownfile=1 naming
             * dEFManagerFoxReflectorEffectDesc.
             *
             * The OFFSETS above are already correct -- resolving them does not
             * depend on residency -- so all that is owed is the span check,
             * retried once the file arrives. Remember the proc so the retry has
             * something to restore. */
            ndsEFManagerDeferDesc(desc);
            desc->proc_display = NULL;
            gNdsEFDescDisabledCount++;
            gNdsEFDescDisabledLast = (u32)(uintptr_t)desc;
        }
        return;
    }

    if ((*desc->file_head == NULL) ||
        (ndsEFManagerMapDescOffsets(desc, &mapped) == FALSE))
    {
        /* Backend residency can precede publication of the FTData slot, and
         * a preview image may not contain battle-only spans. Preserve the
         * callback for the same validated retry used by a missing file. */
        ndsEFManagerDeferDesc(desc);
        desc->proc_display = NULL;
        gNdsEFDescDisabledCount++;
        gNdsEFDescDisabledLast = (u32)(uintptr_t)desc;
    }
}

typedef struct NDSMappedEFDescOffsets
{
    intptr_t dobjsetup;
    intptr_t mobjsub;
    intptr_t anim_joint;
    intptr_t matanim_joint;
} NDSMappedEFDescOffsets;

/* Source efManagerMakeEffect performs raw `file + offset` arithmetic. Compact
 * battle files deliberately move retained source spans, so feed the source
 * maker packed-relative offsets only for its synchronous construction window.
 * Restoring immediately keeps the global EFDesc source-exact and makes the
 * mapping safe across scene generations and preview-vs-battle pack layouts. */
/* P2-2p8 (2026-10-05): the mapping above is a pure function of the desc's four
 * source offsets, its file slot's base and the loaded-file table (spans and
 * pack layouts), and the makers that bracket a construction ask it on every
 * effect -- each Thunder trail segment, every tick. Direct-mapped on the desc;
 * every input is part of the key, so a stale line can only miss. */
#define NDS_EF_MAP_MEMO_LINES 16u
typedef struct NDSEFMapMemo
{
    const EFDesc *desc;
    void *base;
    u32 epoch;
    sb32 ok;
    intptr_t source[4];
    intptr_t mapped[4];
} NDSEFMapMemo;
static NDSEFMapMemo sNdsEFMapMemo[NDS_EF_MAP_MEMO_LINES];

static sb32 ndsEFManagerMapDescOffsetsMemo(const EFDesc *desc,
                                           EFDesc *mapped)
{
    NDSEFMapMemo *line;
    void *base;
    u32 epoch;
    sb32 ok;

    if ((desc == NULL) || (mapped == NULL) || (desc->file_head == NULL))
    {
        return FALSE;
    }
    base = *desc->file_head;
    epoch = ndsRelocLoadedFilesEpoch() + 1u;
    line = &sNdsEFMapMemo[((u32)(uintptr_t)desc * 2654435761u) >> 28];
    if ((line->desc == desc) && (line->base == base) &&
        (line->epoch == epoch) &&
        (line->source[0] == desc->o_dobjsetup) &&
        (line->source[1] == desc->o_mobjsub) &&
        (line->source[2] == desc->o_anim_joint) &&
        (line->source[3] == desc->o_matanim_joint))
    {
        if (line->ok == FALSE)
        {
            return FALSE;
        }
        *mapped = *desc;
        mapped->o_dobjsetup = line->mapped[0];
        mapped->o_mobjsub = line->mapped[1];
        mapped->o_anim_joint = line->mapped[2];
        mapped->o_matanim_joint = line->mapped[3];
        return TRUE;
    }
    ok = ndsEFManagerMapDescOffsets(desc, mapped);
    line->desc = desc;
    line->base = base;
    line->epoch = epoch;
    line->ok = ok;
    line->source[0] = desc->o_dobjsetup;
    line->source[1] = desc->o_mobjsub;
    line->source[2] = desc->o_anim_joint;
    line->source[3] = desc->o_matanim_joint;
    if (ok != FALSE)
    {
        line->mapped[0] = mapped->o_dobjsetup;
        line->mapped[1] = mapped->o_mobjsub;
        line->mapped[2] = mapped->o_anim_joint;
        line->mapped[3] = mapped->o_matanim_joint;
    }
    return ok;
}

static sb32 ndsEFManagerBeginMappedDesc(EFDesc *desc,
                                        NDSMappedEFDescOffsets *saved)
{
    EFDesc mapped;

    if ((desc == NULL) || (saved == NULL))
    {
        return FALSE;
    }
    ndsEFManagerRetryDeferredDescs();
    if ((desc->proc_display == NULL) ||
        (ndsEFManagerMapDescOffsetsMemo(desc, &mapped) == FALSE))
    {
        return FALSE;
    }
    saved->dobjsetup = desc->o_dobjsetup;
    saved->mobjsub = desc->o_mobjsub;
    saved->anim_joint = desc->o_anim_joint;
    saved->matanim_joint = desc->o_matanim_joint;
    desc->o_dobjsetup = mapped.o_dobjsetup;
    desc->o_mobjsub = mapped.o_mobjsub;
    desc->o_anim_joint = mapped.o_anim_joint;
    desc->o_matanim_joint = mapped.o_matanim_joint;
    return TRUE;
}

static void ndsEFManagerEndMappedDesc(EFDesc *desc,
                                      const NDSMappedEFDescOffsets *saved)
{
    desc->o_dobjsetup = saved->dobjsetup;
    desc->o_mobjsub = saved->mobjsub;
    desc->o_anim_joint = saved->anim_joint;
    desc->o_matanim_joint = saved->matanim_joint;
}

/* AN EFFECT'S SCRIPTS ARE MADE NATIVE AT THE BATTLE'S LOAD (2026-12-22). An
 * event32 script is put into the DS's bit order when an object first attaches
 * it, 4-8K ticks a script: the first slash of a match cost its tick 24K, the
 * first quake 30K, in the ticks with the hits. The load does it for every
 * effect whose file this match has, by the tables the maker reads. */
void ndsAObjEvent32Prepare(AObjEvent32 *script, sb32 of_material);

/* reloc_backend_stage_draw_loop.c: what an effect's first draw would learn of a
 * DObj's lists. */
void ndsStageGCDrawAllLoopPrepareNdlEffect(void (*proc_display)(GObj *), void *dv,
                                           MObjSub *const *mobjsubs);

/* `lists`: as well, for one the match is sure to make. */
static void ndsEFManagerPrepareTree(const u8 *base, const EFDesc *mapped,
                                    sb32 lists)
{
    const DObjDesc *dobjdesc =
        (const DObjDesc *)(const void *)(base + mapped->o_dobjsetup);
    AObjEvent32 *const *anim_joint = (mapped->o_anim_joint != 0) ?
        (AObjEvent32 *const *)(const void *)(base + mapped->o_anim_joint) :
        NULL;
    AObjEvent32 *const *const *matanim_joint = (mapped->o_matanim_joint != 0) ?
        (AObjEvent32 *const *const *)(const void *)
            (base + mapped->o_matanim_joint) : NULL;
    MObjSub *const *const *mobjsub = (mapped->o_mobjsub != 0) ?
        (MObjSub *const *const *)(const void *)(base + mapped->o_mobjsub) :
        NULL;
    u32 i;

    /* A joint a row, or the one a display list gets. */
    for (i = 0u; i < DOBJ_ARRAY_MAX; i++)
    {
        if (((mapped->flags & 0x4u) != 0u) ? (dobjdesc[i].id == DOBJ_ARRAY_MAX) :
                                             (i != 0u))
        {
            break;
        }
        if (anim_joint != NULL)
        {
            ndsAObjEvent32Prepare(anim_joint[i], FALSE);
        }
        if ((matanim_joint != NULL) && (matanim_joint[i] != NULL) &&
            (mobjsub != NULL) && (mobjsub[i] != NULL))
        {
            u32 k;

            for (k = 0u; mobjsub[i][k] != NULL; k++)
            {
                ndsAObjEvent32Prepare(matanim_joint[i][k], TRUE);
            }
        }
        if (lists != FALSE)
        {
            ndsStageGCDrawAllLoopPrepareNdlEffect(
                mapped->proc_display,
                ((mapped->flags & 0x4u) != 0u) ? dobjdesc[i].dl :
                                                 (void *)(uintptr_t)dobjdesc,
                (mobjsub != NULL) ? mobjsub[i] : NULL);
        }
    }
}

/* One effect of a content, whose offsets are its file's own, as its maker reads
 * them. (No asking which file they lie in: the first bytes of one may be lent
 * out already.) */
NDS_COLD void ndsEFManagerPrepareEffect(const EFDesc *desc)
{
    if (*desc->file_head != NULL)
    {
        ndsEFManagerPrepareTree((const u8 *)*desc->file_head, desc, TRUE);
    }
}

/* What ftCommonAppearSetStatus makes for a kind. Mario's pipe has no short way,
 * and the ball of Pikachu and Purin is an item's. */
NDS_COLD void ndsEFManagerPrepareEntry(s32 fkind)
{
    const EFDesc *descs[2] = { NULL, NULL };
    u32 i;

    switch (fkind)
    {
    case nFTKindFox:
        descs[0] = &dEFManagerFoxEntryArwingEffectDesc;
        break;
#if NDS_DONKEY
    case nFTKindDonkey:
    case nFTKindGDonkey:
        descs[0] = &dEFManagerDonkeyEntryTaruEffectDesc;
        break;
#endif
    case nFTKindSamus:
        descs[0] = &dEFManagerSamusEntryPointEffectDesc;
        break;
#if NDS_LINK
    case nFTKindLink:
        descs[0] = &dEFManagerLinkEntryWaveEffectDesc;
        descs[1] = &dEFManagerLinkEntryBeamEffectDesc;
        break;
#endif
    case nFTKindYoshi:
        descs[0] = &dEFManagerYoshiEntryEggEffectDesc;
        break;
#if NDS_CAPTAIN
    case nFTKindCaptain:
        descs[0] = &dEFManagerCaptainEntryCarEffectDesc;
        break;
#endif
    case nFTKindKirby:
        descs[0] = &dEFManagerKirbyEntryStarEffectDesc;
        break;
    case nFTKindPikachu:
    case nFTKindPurin:
        descs[0] = &dEFManagerMBallRaysEffectDesc;
        break;
    default:
        break;
    }
    for (i = 0u; (i < ARRAY_COUNT(descs)) && (descs[i] != NULL); i++)
    {
        EFDesc mapped;

        if (ndsEFManagerMapDescOffsets(descs[i], &mapped) != FALSE)
        {
            ndsEFManagerPrepareTree((const u8 *)*descs[i]->file_head, &mapped,
                                    TRUE);
        }
    }
}

NDS_COLD void ndsEFManagerPrepareScripts(void)
{
#define NDS_EF_DESC_ADDRESS(name) &name,
    static EFDesc *const descs[] =
    {
        NDS_EF_MANAGER_DESCS(NDS_EF_DESC_ADDRESS)
        NDS_EF_ROSTER_DESCS(NDS_EF_DESC_ADDRESS)
    };
#undef NDS_EF_DESC_ADDRESS
    static const uintptr_t *const quakes[] =
    {
        &llEFCommonEffects1QuakeMag0AnimJoint,
        &llEFCommonEffects1QuakeMag1AnimJoint,
        &llEFCommonEffects1QuakeMag2AnimJoint,
        &llEFCommonEffects1QuakeMag3AnimJoint
    };
    u32 i;

    for (i = 0u; i < ARRAY_COUNT(descs); i++)
    {
        EFDesc mapped;

        /* The thrown ball's offsets are another file's than its initializer
         * names (ndsEFManagerResolveDescOffsets). */
        if ((descs[i] != &dEFManagerMBallThrownEffectDesc) &&
            (ndsEFManagerMapDescOffsets(descs[i], &mapped) != FALSE))
        {
            ndsEFManagerPrepareTree((const u8 *)*descs[i]->file_head, &mapped,
                                    FALSE);
        }
    }
    for (i = 0u; (gEFManagerFiles[0] != NULL) && (i < ARRAY_COUNT(quakes)); i++)
    {
        AObjEvent32 **anim_joint =
            lbRelocGetFileData(AObjEvent32 **, gEFManagerFiles[0], quakes[i]);

        if (anim_joint != NULL)
        {
            ndsAObjEvent32Prepare(*anim_joint, FALSE);
        }
    }
}

GObj *efManagerPikachuThunderTrailMakeEffect(Vec3f *pos, s32 lifetime, s32 texture_index)
{
    NDSMappedEFDescOffsets saved;
    GObj *effect;
    if (!ndsEFManagerBeginMappedDesc(&dEFManagerPikachuThunderTrailEffectDesc, &saved)) return NULL;
    effect = ndsBaseEFManagerPikachuThunderTrailMakeEffect(pos, lifetime, texture_index);
    ndsEFManagerEndMappedDesc(&dEFManagerPikachuThunderTrailEffectDesc, &saved);
    return effect;
}

GObj *efManagerPikachuThunderShockMakeEffect(GObj *fighter_gobj, Vec3f *pos, s32 frame)
{
    NDSMappedEFDescOffsets saved;
    GObj *effect;
    if (!ndsEFManagerBeginMappedDesc(&dEFManagerPikachuThunderShockEffectDesc, &saved)) return NULL;
    effect = ndsBaseEFManagerPikachuThunderShockMakeEffect(fighter_gobj, pos, frame);
    ndsEFManagerEndMappedDesc(&dEFManagerPikachuThunderShockEffectDesc, &saved);
    return effect;
}

/* The source maker writes DObjGetStruct(effect)->translate with no NULL test
 * (efmanager.c:4544). PikachuSpecial3 is not resident when efManagerInitEffects
 * sweeps, so the desc is deferred, and a deferred desc yields a bare GObj: the
 * first grounded Thunder Jolt was a data abort at 0x1c. Nothing retried the
 * desc on this path; the wrapper is that retry, and a desc that still cannot be
 * backed answers NULL, which the source caller already ignores. */
GObj *efManagerPikachuThunderJoltMakeEffect(Vec3f *pos, f32 rotate)
{
    NDSMappedEFDescOffsets saved;
    GObj *effect;
    if (!ndsEFManagerBeginMappedDesc(&dEFManagerThunderJoltEffectDesc, &saved)) return NULL;
    effect = ndsBaseEFManagerPikachuThunderJoltMakeEffect(pos, rotate);
    ndsEFManagerEndMappedDesc(&dEFManagerThunderJoltEffectDesc, &saved);
    return effect;
}

GObj *efManagerNessPKThunderTrailMakeEffect(GObj *fighter_gobj)
{
    NDSMappedEFDescOffsets saved;
    GObj *effect_gobj;

    if (ndsEFManagerBeginMappedDesc(&dEFManagerNessPKThunderTrailEffectDesc,
                                    &saved) == FALSE)
    {
        return NULL;
    }
    effect_gobj = ndsBaseEFManagerNessPKThunderTrailMakeEffect(fighter_gobj);
    ndsEFManagerEndMappedDesc(&dEFManagerNessPKThunderTrailEffectDesc, &saved);
    return effect_gobj;
}

GObj *efManagerNessPKReflectTrailMakeEffect(GObj *weapon_gobj)
{
    NDSMappedEFDescOffsets saved;
    GObj *effect_gobj;

    if (ndsEFManagerBeginMappedDesc(&dEFManagerNessPKReflectTrailEffectDesc,
                                    &saved) == FALSE)
    {
        return NULL;
    }
    effect_gobj = ndsBaseEFManagerNessPKReflectTrailMakeEffect(weapon_gobj);
    ndsEFManagerEndMappedDesc(&dEFManagerNessPKReflectTrailEffectDesc, &saved);
    return effect_gobj;
}

GObj *efManagerNessPKThunderWaveMakeEffect(GObj *fighter_gobj)
{
    NDSMappedEFDescOffsets saved;
    GObj *effect_gobj;

    if (ndsEFManagerBeginMappedDesc(&dEFManagerNessPKThunderWaveEffectDesc,
                                    &saved) == FALSE)
    {
        return NULL;
    }
    effect_gobj = ndsBaseEFManagerNessPKThunderWaveMakeEffect(fighter_gobj);
    ndsEFManagerEndMappedDesc(&dEFManagerNessPKThunderWaveEffectDesc, &saved);
    return effect_gobj;
}

GObj *efManagerNessPKFlashMakeEffect(Vec3f *pos)
{
    NDSMappedEFDescOffsets saved;
    GObj *effect_gobj;

    if (ndsEFManagerBeginMappedDesc(&dEFManagerNessPKFlashEffectDesc, &saved) ==
        FALSE)
    {
        return NULL;
    }
    effect_gobj = ndsBaseEFManagerNessPKFlashMakeEffect(pos);
    ndsEFManagerEndMappedDesc(&dEFManagerNessPKFlashEffectDesc, &saved);
    return effect_gobj;
}

/* Owner 2026-10-05: "Down B needs shield guard z move treatment (so it draws
 * over player)". The source maker runs unchanged; the first display list of
 * the tree it built names the effect to the 0x50 matrix builder, which draws
 * the bubble toward the eye by the shield's floor (nds_effects.h). */
GObj *efManagerNessPsychicMagnetMakeEffect(GObj *fighter_gobj)
{
    GObj *effect_gobj =
        ndsBaseEFManagerNessPsychicMagnetMakeEffect(fighter_gobj);

    ndsEffectTowardEyeRegister(effect_gobj);
    return effect_gobj;
}

#if NDS_CAPTAIN
/* Makers refused because their desc was deferred for a missing file (the
 * source maker would write the bare GObj's absent DObj). */
__attribute__((used)) volatile u32 gNdsEFDescBareMakeRefusals;

/* The content whose Captain makers a fighter takes: its own, or a Kirby's
 * held power's (captainshared.asm get_punch_anim_struct_ gives a Kirby
 * holding Ganondorf's power his punch). */
static const NDSP4Overrides *ndsEFManagerCaptainOverrides(GObj *fighter_gobj)
{
    const FTStruct *fp = ftGetStruct(fighter_gobj);
    const NDSP4Overrides *p4 = ndsP4Overrides(fp);

    if ((p4 == NULL) && (fp->nds_p4_kirby_copy != 0u))
    {
        const NDSP4Fighter *f = ndsP4Fighter(fp->nds_p4_kirby_copy);

        p4 = (f != NULL) ? f->overrides : NULL;
    }
    return p4;
}

/* Owner 2026-10-12: "move VFX towards camera for 'Falcon punch' and 'Falcon
 * Kick' so it doesn't clip fighter". The punch and the kick follow a fighter
 * joint (matrix kind 0x50) and cut into his body; registered, they draw
 * toward the eye as the PSI Magnet does (nds_effects.h). A content with its
 * own files (Ganondorf, captainshared.asm) builds its own. */
GObj *efManagerCaptainFalconPunchMakeEffect(GObj *fighter_gobj)
{
    GObj *effect_gobj;
    const NDSP4Overrides *p4 = ndsEFManagerCaptainOverrides(fighter_gobj);

    if ((p4 != NULL) && (p4->captain_falcon_punch != NULL))
    {
        effect_gobj = p4->captain_falcon_punch(fighter_gobj);
    }
    else if ((ndsEFManagerRetryDeferredDescs(), FALSE) ||
             (dEFManagerCaptainFalconPunchEffectDesc.proc_display == NULL))
    {
        /* Captain's special file is not in the match (Kirby once took
         * Captain's punch from Snake, whose copy the source disables): the
         * deferred desc would hand the source maker a bare GObj, whose
         * missing DObj it writes at once. No effect, as for any other file
         * the match never loaded. */
        gNdsEFDescBareMakeRefusals++;
        return NULL;
    }
    else
    {
        effect_gobj = ndsBaseEFManagerCaptainFalconPunchMakeEffect(fighter_gobj);
    }
    ndsEffectTowardEyeRegister(effect_gobj);
    return effect_gobj;
}

GObj *efManagerCaptainFalconKickMakeEffect(GObj *fighter_gobj)
{
    GObj *effect_gobj;
    const NDSP4Overrides *p4 = ndsP4Overrides(ftGetStruct(fighter_gobj));

    if ((p4 != NULL) && (p4->captain_falcon_kick != NULL))
    {
        effect_gobj = p4->captain_falcon_kick(fighter_gobj);
    }
    else if ((ndsEFManagerRetryDeferredDescs(), FALSE) ||
             (dEFManagerCaptainFalconKickEffectDesc.proc_display == NULL))
    {
        gNdsEFDescBareMakeRefusals++;
        return NULL;
    }
    else
    {
        effect_gobj = ndsBaseEFManagerCaptainFalconKickMakeEffect(fighter_gobj);
    }
    ndsEffectTowardEyeRegister(effect_gobj);
    return effect_gobj;
}
#endif

/* nds_effects.h: the toward-eye model effects' first display lists, a match's
 * (each list is its file's, so a few slots hold every maker that registers),
 * and the pre-order walk (three levels; the trees are shallow) that names a
 * tree by its first list. */
#define NDS_EFFECT_TOWARD_EYE_MAX 6u
static const void *sNdsEffectTowardEyeDLs[NDS_EFFECT_TOWARD_EYE_MAX];
static u32 sNdsEffectTowardEyeNext;

void ndsEffectTowardEyeRegister(GObj *effect_gobj)
{
    const void *dl = (effect_gobj != NULL) ?
        ndsEffectTreeFirstDL(DObjGetStruct(effect_gobj)) : NULL;
    u32 i;

    if (dl == NULL)
    {
        return;
    }
    for (i = 0u; i < NDS_EFFECT_TOWARD_EYE_MAX; i++)
    {
        if (sNdsEffectTowardEyeDLs[i] == dl)
        {
            return;
        }
    }
    sNdsEffectTowardEyeDLs[sNdsEffectTowardEyeNext] = dl;
    sNdsEffectTowardEyeNext =
        (sNdsEffectTowardEyeNext + 1u) % NDS_EFFECT_TOWARD_EYE_MAX;
}

void ndsEffectTowardEyeReset(void)
{
    memset(sNdsEffectTowardEyeDLs, 0, sizeof(sNdsEffectTowardEyeDLs));
    sNdsEffectTowardEyeNext = 0u;
}

int ndsEffectTowardEye(const DObj *root)
{
    const void *dl = ndsEffectTreeFirstDL(root);
    u32 i;

    if (dl == NULL)
    {
        return FALSE;
    }
    for (i = 0u; i < NDS_EFFECT_TOWARD_EYE_MAX; i++)
    {
        if (sNdsEffectTowardEyeDLs[i] == dl)
        {
            return TRUE;
        }
    }
    return FALSE;
}

const void *ndsEffectTreeFirstDL(const DObj *root)
{
    const DObj *dobj = root;
    u32 depth = 0u;

    while ((dobj != NULL) && (depth < 3u))
    {
        if (dobj->dv != NULL)
        {
            return dobj->dv;
        }
        dobj = dobj->child;
        depth++;
    }
    return NULL;
}

GObj *efManagerYoshiShieldMakeEffect(GObj *fighter_gobj)
{
    NDSMappedEFDescOffsets saved;
    GObj *effect_gobj;

    if (ndsEFManagerBeginMappedDesc(&dEFManagerYoshiShieldEffectDesc, &saved) ==
        FALSE)
    {
        return NULL;
    }
    effect_gobj = ndsBaseEFManagerYoshiShieldMakeEffect(fighter_gobj);
    ndsEFManagerEndMappedDesc(&dEFManagerYoshiShieldEffectDesc, &saved);
    return effect_gobj;
}

GObj *efManagerYoshiEntryEggMakeEffect(Vec3f *pos)
{
    NDSMappedEFDescOffsets saved;
    GObj *effect_gobj;

    if (ndsEFManagerBeginMappedDesc(&dEFManagerYoshiEntryEggEffectDesc, &saved) ==
        FALSE)
    {
        return NULL;
    }
    effect_gobj = ndsBaseEFManagerYoshiEntryEggMakeEffect(pos);
    ndsEFManagerEndMappedDesc(&dEFManagerYoshiEntryEggEffectDesc, &saved);
    return effect_gobj;
}

GObj *efManagerYoshiEggLayMakeEffect(GObj *fighter_gobj)
{
    NDSMappedEFDescOffsets saved;
    GObj *effect_gobj;

    if (ndsEFManagerBeginMappedDesc(&dEFManagerYoshiEggLayEffectDesc, &saved) ==
        FALSE)
    {
        return NULL;
    }
    effect_gobj = ndsBaseEFManagerYoshiEggLayMakeEffect(fighter_gobj);
    ndsEFManagerEndMappedDesc(&dEFManagerYoshiEggLayEffectDesc, &saved);
    return effect_gobj;
}

GObj *efManagerYoshiEggEscapeMakeEffect(GObj *fighter_gobj)
{
    NDSMappedEFDescOffsets saved;
    GObj *effect_gobj;

    if (ndsEFManagerBeginMappedDesc(&dEFManagerYoshiEggEscapeEffectDesc,
                                    &saved) == FALSE)
    {
        return NULL;
    }
    effect_gobj = ndsBaseEFManagerYoshiEggEscapeMakeEffect(fighter_gobj);
    ndsEFManagerEndMappedDesc(&dEFManagerYoshiEggEscapeEffectDesc, &saved);
    return effect_gobj;
}

/* The EFDescs reachable in the P1 milestone -- Mario, Fox and the shared
 * combat effects. Listed rather than swept, because they are separate globals
 * with no guaranteed layout, and because a desc left out is a heap-exhaustion
 * hang rather than a missing effect: too severe to leave to a pattern match.
 *
 * Deliberately NOT the full set of fifty.
 * Naming a desc here KEEPS IT LINKED, and this list is charged in boot arena,
 * measured twice on 2026-08-01:
 *
 *   all 50 descs   arena 1,265,664  battle heap low-water 21,784  (cap latched at 47)
 *   16 descs       arena 1,269,760  battle heap low-water 23,720  (still under)
 *   2 descs        arena 1,273,856  battle heap low-water 26,876  (clear)
 *
 * The latch is ifCommonSetMaxNumGObj at 25,600 free, so the first two both
 * capped the GObj pool for the whole match -- a correctness fix that shrinks
 * the arena is a regression with extra steps. Sixteen descs is what the
 * shipping default now carries, since the gate-6 flip made every entry below
 * unconditional; the 2026-08-04 publish soak is the reading that covers it.
 *
 * dEFManagerMBallThrown is now included above because item-common data is a
 * real linked/resident owner. CaptureKirbyStar/LoseKirbyStar remain outside
 * this bounded resolver package; add them only with their own reachable-state
 * coverage rather than restoring the old false "item common is unlinked"
 * premise. */
/* THE RESPAWN PLATFORM AND FOX'S REFLECTOR are the last two entries below, and
 * their absence from this list until 2026-08-03 IS those two rows.
 *
 * Measured on the flag-on ROM with no rebuild:
 * dEFManagerRebirthHaloEffectDesc.o_dobjsetup read 0x20E8610 -- still the
 * generated symbol's ADDRESS, never dereferenced to the offset it holds --
 * while dEFManagerImpactWaveEffectDesc, which IS listed, read 0x7C28 and the
 * shield read 0x300. Only a desc named here is ever passed to
 * ndsEFManagerResolveDescOffsets, so an unlisted one keeps a RAM address in a
 * field efManagerMakeEffect uses as a byte offset.
 *
 * It then computes *file_head + 0x20E8610 and hands gcSetupCustomDObjs a
 * DObjDesc thirty-four megabytes past the file, and every symptom in the
 * BUGS.md banner falls out of that one value: the tree is one node (measured
 * child=NULL sib=NULL, which is the "nodes=6 over 6 frames" the banner records
 * as a separate defect -- it is not separate), dobj->dl is whatever word was
 * there (measured 0x14006 and 0x3F800000, the second being 1.0f, a Vec3f
 * component, because DObjDesc is {id, dl, translate, rotate, scale}), and
 * ndsRendererAdapterSubmitStageDL returns at renderer_dl.c:8571 because that
 * value is inside no loaded file and no arena. That silent return is the only
 * exit leaving tris, texready and texreject all 0 with no stat of any kind,
 * which is exactly what three cycles chased through the atlas, the camera and
 * the tree walk. */

static void ndsEFManagerResolveAllDescOffsets(void)
{
    /* Recorded so a soak can tell "the effect is disabled because its file
     * cannot back it" from "the resolver is broken". These are the LOADED
     * spans: 0 means not resident. Do not switch this to lbRelocGetFileSize --
     * it answers sizeof(Sprite) for a resident file, and reading its 68 as
     * "the effect assets are missing" cost a wrong conclusion on 2026-08-01
     * when all three were loaded and EFCommonEffects2 was 28,432 bytes. */
    gNdsEFDescEffectsSpan[0] = (u32)ndsRelocGetLoadedFileSize(&llEFCommonEffects1FileID);
    gNdsEFDescEffectsSpan[1] = (u32)ndsRelocGetLoadedFileSize(&llEFCommonEffects2FileID);
    gNdsEFDescEffectsSpan[2] = (u32)ndsRelocGetLoadedFileSize(&llEFCommonEffects3FileID);

#if NDS_CAPTAIN
    /* Falcon Punch's source proc_display is the shared
     * lbCommonDObjScaleXProcDisplay, whose port definition is intentionally a
     * no-op because its weapon and effect users own their own DS seam. The
     * punch descriptor is a SINGLE DObj (no 0x4 tree flag), so on N64 that
     * callback reduces to: reset gGCScaleX, prepare this DObj's 0x50
     * joint-translation + RotRpyR matrices, then submit its MObj/DL through
     * display-list head 1. Route just this descriptor through the existing
     * DLHEAD1 submit seam, where the P2-3f53 native owner engages; without this
     * bridge the effect is never submitted at all. Set it before deferred-desc
     * resolution so a late CaptainSpecial3 load remembers/restores it. */
    dEFManagerCaptainFalconPunchEffectDesc.proc_display = gcDrawDObjDLHead1;
#endif
    /* Yoshi's Special2 entry egg is a transform-only root plus one drawable
     * child. Its source callback, lbCommonDObjScaleXProcDisplay, is a deliberate
     * no-op in the port because other users own DS-specific seams. Route this
     * one descriptor through the existing native tree-submit callback so the
     * animated child reaches the asset-354 owner without changing its source
     * DObj/MObj/AnimJoint state. */
    dEFManagerYoshiEntryEggEffectDesc.proc_display = gcDrawDObjTreeForGObj;
    /* K04. THE SPIT-OUT AND LOSE-COPY STARS WERE NEVER SUBMITTED AT ALL.
     *
     * Both descriptors (efmanager.c:1588, :1618) carry proc_display
     * lbCommonDObjScaleXProcDisplay, and the port's shared definition of that
     * symbol is an empty body -- battleship_wpmanager_core.c:138-141 -- because
     * its weapon and effect users each own a DS seam instead. Falcon Punch
     * (:1992 above) and Yoshi's entry egg (:2001) already hit this exact wall
     * and were repaired the same way. Restoring the two makers in
     * battleship_kirby_common.h therefore made the effect CONSTRUCT and tick
     * and still draw nothing: the DObj tree existed, and no callback ever
     * handed it to the renderer.
     *
     * gcDrawDObjDLHead1, not gcDrawDObjTreeForGObj. Their source callback
     * reduces to lbCommonDrawDObjScaleX (lbcommon.c:2025-2052), which resets
     * gGCScaleX, walks the tree and submits every drawable node through
     * DISPLAY-LIST HEAD 1 -- the XLU head. gcDrawDObjTreeForGObj is head 0.
     * The port's effect submit is what performs the tree walk
     * (ndsRendererAdapterSubmitEffectDObjTree), and it accepts DLHEAD1
     * (reloc_backend_movement.c:13762), so the head-1 callback both recurses
     * into the one drawable child and keeps the source's translucent layer.
     * Neither descriptor sets the 0x4 tree flag, so efManagerMakeEffect builds
     * exactly a transform-only root plus one child whose dl is
     * ITCommonObject+0x5458 -- a tree by the submit gate's own rule
     * ("a root with a child is a tree", :13827).
     *
     * This routing is necessary and NOT sufficient: file 86 root 0x5458 still
     * has no native owner, so until the bake and its admission arm land the
     * star reaches the submit path and publishes NO_PROGRAM -- the Poke Ball's
     * exact 2026-09-21 failure, which reads like missing geometry and is not.
     * Set before deferred-desc resolution so a late ITCommonObject load
     * remembers and restores it, as the two rows above do. */
    dEFManagerCaptureKirbyStarEffectDesc.proc_display = gcDrawDObjDLHead1;
    dEFManagerLoseKirbyStarEffectDesc.proc_display = gcDrawDObjDLHead1;
    /* The other five with that callback are one quad each. */
    dEFManagerDamageFlyOrbsEffectDesc.proc_display = ndsEffectOrbProcDisplay;
    dEFManagerDamageFlySparksEffectDesc.proc_display =
        ndsEffectSparkProcDisplay;
    dEFManagerStarRodSparkEffectDesc.proc_display = ndsEffectSparkProcDisplay;
    dEFManagerShockSmallEffectDesc.proc_display = ndsEffectShockProcDisplay;
    dEFManagerFireSparkEffectDesc.proc_display = ndsEffectFireProcDisplay;

#define NDS_EF_RESOLVE_ONE(name) ndsEFManagerResolveDescOffsets(&name);
    NDS_EF_MANAGER_DESCS(NDS_EF_RESOLVE_ONE)
    NDS_EF_ROSTER_DESCS(NDS_EF_RESOLVE_ONE)
#undef NDS_EF_RESOLVE_ONE
}

/* Install NDS_EFFECT_POOL as the effect-instance pool depth by truncating
 * the free list the source just built. See include/nds/nds_startup.h for why
 * bounding this bounds the DObj peak, and why refusal is source behaviour
 * rather than a dropped effect.
 *
 * Truncation, not a smaller syTaskmanMalloc: the block is one allocation of
 * EFFECT_ALLOC_NUM entries from a bump allocator, so shortening it would not
 * return anything, and the entries past the cut are simply never reachable.
 * Nothing outside efmanager.c indexes the array -- every user goes through the
 * head push/pop pair -- so the unreachable tail is inert. */
static void ndsEFManagerBoundEffectPool(void)
{
    EFStruct *ep = sEFManagerStructsAllocFree;
    s32 depth = 1;

    if ((ep == NULL) || (NDS_EFFECT_POOL >= EFFECT_ALLOC_NUM))
    {
        gNdsEffectPoolDepth = (u32)sEFManagerStructsFreeNum;
        return;
    }
    while ((depth < NDS_EFFECT_POOL) && (ep->next != NULL))
    {
        ep = ep->next;
        depth++;
    }
    ep->next = NULL;
    sEFManagerStructsFreeNum = depth;
    gNdsEffectPoolDepth = (u32)depth;
}

/* THE SHIELD AS A CAMERA-FACING QUAD. An experiment, DEFAULT OFF.
 *
 * Owner, 2026-08-06: "the shield is always camera facing too, so it behaves
 * like a billboard". The source asset agrees and says it more precisely --
 * dFTManagerCommon_Shield's one drawing node is a 21-command DL over exactly
 * FOUR vertices carrying an IA8 16x32 texture. Four vertices is a quad, so the
 * PICTURE is a textured quad on either route. What differs is the SUBMIT:
 * interpreting 21 display-list commands at ~626 ticks each, against one direct
 * camera-facing quad the particle pass already knows how to emit.
 *
 * THIS IS NOT A REVERT OF 2026-08-04. That change routed the shield to its
 * source EFDesc model and the owner priced it deliberately -- "36k p95 is worth
 * it for correctness". The model remains the default and this flag is off
 * unless a build asks for it. Two things make the trade worth re-TESTING rather
 * than re-litigating: the owner's observation above, and the fact that the 36k
 * was measured on a 128-frame window that the whole-match instrument later
 * showed reads the cheapest ~6% of a match, so the real price is unknown.
 *
 * The tree draw stays as the fallback on any quad refusal -- no atlas, texture
 * not seated, degenerate camera. That sentence is inherited from the path this
 * revives and it still holds: a shield that silently stops drawing is worse
 * than one drawn plainly. */
/* WORLD HALF-EXTENT PER UNIT OF GUARD SCALE, AND IT IS THE SOURCE'S OWN
 * NUMBER -- not a tuned one. dFTManagerCommon_gap_0x0000_sub_0x208, the
 * shield's four vertices, are at x/y = +-30 with z 0 (decoded 2026-08-06), and
 * the child DObj's matrix kind 0x2C is the billboard that multiplies them by
 * gGCScaleX, the guard scale. So the bubble is 30 * guard_scale, which for Fox
 * at full health is 30 * 9.3333 = 280 -- the same 280 as attr->shield_size,
 * which is the arithmetic checking itself.
 *
 * The 180 that stood here was multiplied by the ROOT DObj's scale, which is
 * always 1, so it asked for a flat 180 and sized the bubble that sat at the
 * world origin. Damage shrink now comes along for free: the source scales this
 * joint by ((0.65 * shield_health/55) + 0.35), which a constant could not
 * express at all. */
#define NDS_SHIELD_QUAD_SIZE 30.0F
/* THE SOURCE'S PRIM ALPHA, because the combiner's alpha term is exactly
 * `TEXEL0_alpha * PRIMITIVE_alpha` and nothing else (SETCOMBINE FC309661
 * 552EFF7F, decoded 2026-08-06). The texel's alpha nibble is a hard 15 across
 * the whole disc with a two-texel margin, so the source bubble is a UNIFORM
 * 0xC0 -- 75% -- and the generator now hands over that same flat coverage
 * instead of a fold.
 *
 * This briefly sat at 0xFF to fight the fold's attenuation. That was treating a
 * symptom: with coverage no longer multiplied by intensity there is nothing to
 * compensate, and 0xFF would simply be more opaque than the N64. */
#define NDS_SHIELD_QUAD_ALPHA 0xC0u
/* WORLD UNITS TOWARD THE CAMERA. The bubble sits ON the fighter's YRotN joint,
 * so its depth and the fighter's body interleave and the opaque body wins
 * wherever it is nearer -- the shield reads as being inside Mario rather than
 * around him. There is no draw-on-top flag to reach for (see the depth_bias
 * note on ndsParticleDrawSourceAssetQuad), so it is pulled forward instead.
 *
 * 150 is the FLOOR, chosen against the thing it has to clear, not tuned: the
 * fighter's body is a few tens of units deep either side of that joint, and
 * the bubble's own full-health radius is 280, so 150 clears the torso while
 * staying well inside the bubble's own extent -- it cannot detach and float.
 * Above the floor the bias is 1.25 x THE LIVE BUBBLE RADIUS (guard_scale * 30,
 * see the call site; half the radius until 2026-10-12, when Bowser's front
 * showed through it): bigger fighters travel with bigger bubbles -- DK's
 * guard_scale pulls his shield farther forward than Fox's without a per-fight
 * table -- and the quad shrinks by the distance it moved, so its size on
 * screen is the source's. The owner judges it; this is presentation, not
 * mechanics. */
#define NDS_SHIELD_QUAD_DEPTH_BIAS 150.0F
/* BGR555, NOT 0xRRGGBB. ndsRendererSubmitParticleQuad takes the DS's own vertex
 * colour packing -- red bits 0-4, green 5-9, blue 10-14. This function first
 * used 0xRRGGBB constants, and 0xff0000 read through that packing is r=0 g=0
 * b=0: the owner reported the shield as "Looks Black in color", which is
 * exactly what it was. A wrong-unit colour does not look wrong, it looks like a
 * different bug. */
#define NDS_BGR555(r, g, b) \
    ((((u32)(r) >> 3) & 31u) | ((((u32)(g) >> 3) & 31u) << 5) | \
     ((((u32)(b) >> 3) & 31u) << 10))

/* Engagement pair. Draw counting up with Fallback at 0 is the quad route
 * working; Fallback climbing means the quad is being refused every frame and
 * the tree is carrying the picture, which looks identical and costs MORE than
 * the default -- so a measurement taken without reading these would be
 * meaningless. */
volatile u32 gNdsShieldQuadDrawCount;
volatile u32 gNdsShieldQuadFallbackCount;

/* ONE GL_RGB8_A5 TEXTURE PER SHIELDING PLAYER, built on first use and kept for
 * the match. The texels are player-independent (generated, see
 * NDS_SHIELD_A5I3_*); only the eight-entry palette is not, which is the whole
 * reason the shield left the shared quad sheet -- that sheet's cells are white
 * and take their colour from one vertex colour, and this asset needs a colour
 * that varies per texel.
 *
 * Released in efManagerInitEffects rather than leaked: START at the results
 * screen restarts the match, so a name allocated per match and never given back
 * would accumulate across restarts. */
static u32 sNdsShieldTextureName[5];

static s32 ndsEFManagerShieldTexelFill(u8 *pixels, u32 bytes, void *user_data)
{
    (void)user_data;
    if ((pixels == NULL) || (bytes < NDS_SHIELD_TEX_BYTES))
    {
        return FALSE;
    }
    memcpy(pixels, gNdsShieldTexels, NDS_SHIELD_TEX_BYTES);
    return TRUE;
}

/* src/nds/nds_renderer_fighter_vram.c: VRAM A+B unlocked for one upload. */
s32 ndsFtrLeanAdmitOpenHoles(void);
void ndsFtrLeanAdmitCloseHoles(void);

/* One player's shield texture: an upload and a palette pointer. Same upload
 * either way; only the format's palette width differs, and the generator
 * emits the entry count that matches the texels it packed. */
static s32 ndsEFManagerShieldPrepare(u32 slot, const u16 *palette)
{
    u32 other;

    /* P8 V9: every player's shield is one image through its own palette: the
     * first slot prepared uploads it, the others show it. */
    for (other = 0u; other < ARRAY_COUNT(sNdsShieldTextureName); other++)
    {
        if ((other != slot) && (sNdsShieldTextureName[other] != 0u) &&
#if NDS_SHIELD_TEX_A3I5
            (ndsRendererHardwarePrepareIFCommonA3I5Alias(
#else
            (ndsRendererHardwarePrepareIFCommonCloudAlias(
#endif
                 sNdsShieldTextureName[other], NDS_SHIELD_TEX_WIDTH,
                 NDS_SHIELD_TEX_HEIGHT, palette,
                 &sNdsShieldTextureName[slot]) != FALSE))
        {
            return TRUE;
        }
    }
#if NDS_SHIELD_TEX_A3I5
    if (ndsRendererHardwarePrepareIFCommonA3I5Atlas(
            NDS_SHIELD_TEX_WIDTH, NDS_SHIELD_TEX_HEIGHT, palette,
            ndsEFManagerShieldTexelFill, NULL,
            &sNdsShieldTextureName[slot]) == FALSE)
#else
    if (ndsRendererHardwarePrepareIFCommonCloudAtlas(
            NDS_SHIELD_TEX_WIDTH, NDS_SHIELD_TEX_HEIGHT, palette,
            ndsEFManagerShieldTexelFill, NULL,
            &sNdsShieldTextureName[slot]) == FALSE)
#endif
    {
        sNdsShieldTextureName[slot] = 0u;
        return FALSE;
    }
    return TRUE;
}

static u32 ndsEFManagerShieldTexture(s32 player)
{
    /* NOTHING IS COMPUTED HERE. gNdsShieldPalettes is the combiner's own ramp
     * per dEFManagerShieldColors entry, evaluated by the generator out of that
     * array in source, and gNdsShieldTexels is already in the hardware's A3I5
     * layout -- so preparing the shield is an upload and a palette pointer,
     * with no per-texel or per-entry work on the ARM9 at all. */
    const u16 *palette;
    u32 slot = ((u32)player < NDS_SHIELD_PALETTE_COUNT)
        ? (u32)player : (NDS_SHIELD_PALETTE_COUNT - 1u);

    if (sNdsShieldTextureName[slot] != 0u)
    {
        return sNdsShieldTextureName[slot];
    }
    palette = gNdsShieldPalettes[slot];
    if (ndsEFManagerShieldPrepare(slot, palette) == FALSE)
    {
        /* The first shield of a match is made mid-battle, after the fighter
         * admission locked VRAM A+B, and on a full stage nothing else is
         * free: Dream Land with four heavy contents refused every shield
         * (gate s67-s72, one native failure a match, 159 fallback draws).
         * Take A+B's holes for this one upload, as the texture cache does. */
        if (ndsFtrLeanAdmitOpenHoles() != FALSE)
        {
            (void)ndsEFManagerShieldPrepare(slot, palette);
            ndsFtrLeanAdmitCloseHoles();
        }
    }
    return sNdsShieldTextureName[slot];
}

/* THE ROOT DObj CARRIES NEITHER THE POSITION NOR THE SIZE, and reading them
 * from it is why the owner saw the bubble at the world origin on the first
 * candidate ROM. dEFManagerShieldEffectDesc's root uses matrix kind 0x4F
 * (efmanager.c:462), whose callback func_ovl0_800C994C ignores the DObj's own
 * translate/rotate/scale entirely and loads the joint stored in user_data.p --
 * efManagerShieldMakeEffect puts fp->joints[nFTPartsJointYRotN] there
 * (efmanager.c:4139). The root's own vectors are therefore never written:
 * measured 2026-08-04, translate/rotate 0 and scale 1. Taking the tree draw
 * away takes that matrix builder away with it, so this proc has to do what
 * ndsRendererAdapterBuildJointAttachMtx (reloc_backend_renderer_dl.c:1242)
 * does, and it is deliberately the same four lines:
 *
 *   - func_ovl2_800EDBA4 FIRST, not as a formality. mtx_translate is a
 *     per-frame cache that ndsFTParamsInvalidateFighterParts clears, and the
 *     fighter's own draw does not fill it, so reading it without the rebuild
 *     returns all zeros -- the origin again, by a second route.
 *   - Position is row 3. nds_collision_mtx.h:639 pins the convention for
 *     this engine: world[c] = sum_k local[k]*M[k][c] + M[3][c].
 *   - Size is the LENGTH OF ROW 0, which for this joint is the shield size
 *     itself: ftCommonGuardUpdateShieldCollision writes
 *     ((0.65 * shield_health/55) + 0.35) * attr->shield_size / 30 into that
 *     joint's scale (ftcommonguard1.c:125). The local scale field holds the
 *     same number today, but the world row is what the source billboard
 *     actually multiplies by, so take it from the matrix and stay correct if a
 *     parent joint is ever scaled.
 *
 * Guard set is that builder's, for that builder's reason: func_ovl2_800EDBA4
 * dereferences ftGetStruct and ftGetParts without checking either. */
#if NDS_JOINT_RESIDENT
int ndsJointWorldMatrix(DObj *joint, s32 m[4][4], f32 *row0);
#endif
static void ndsEFManagerShieldQuadProcDisplay(GObj *effect_gobj)
{
    EFStruct *ep = efGetStruct(effect_gobj);
    DObj *dobj = DObjGetStruct(effect_gobj);
    DObj *attach;
    FTParts *parts;

    if ((ep == NULL) || (dobj == NULL))
    {
        return;
    }
    attach = (DObj *)dobj->user_data.p;
    if ((attach != NULL) && (attach != DOBJ_PARENT_NULL) &&
        (attach->parent_gobj != NULL) &&
        ((parts = ftGetParts(attach)) != NULL))
    {
        Vec3f world_pos;
        f32 guard_scale;
        f32 half_bubble;
        f32 depth_bias;
#if NDS_JOINT_RESIDENT
        s32 world[4][4];

        if (ndsJointWorldMatrix(attach, world, &guard_scale) != 0)
        {
            world_pos.x = (f32)world[3][0] / 4096.0F;
            world_pos.y = (f32)world[3][1] / 4096.0F;
            world_pos.z = (f32)world[3][2] / 4096.0F;
        }
        else
#endif
        {
            func_ovl2_800EDBA4(attach);
            world_pos.x = parts->mtx_translate[3][0];
            world_pos.y = parts->mtx_translate[3][1];
            world_pos.z = parts->mtx_translate[3][2];
            guard_scale = sqrtf(
                (parts->mtx_translate[0][0] * parts->mtx_translate[0][0]) +
                (parts->mtx_translate[0][1] * parts->mtx_translate[0][1]) +
                (parts->mtx_translate[0][2] * parts->mtx_translate[0][2]));
        }
        /* DK moves farther than Fox by construction, not by a table: the same
         * guard_scale that sizes the bubble also sizes this bias. Half the
         * radius left a big body's front showing through the disc (owner
         * BUGS.md 2026-10-12: Bowser; "audit the rest"): the disc now sits a
         * quarter past the bubble's front, and never nearer than
         * NDS_SHIELD_QUAD_DEPTH_BIAS, so every body the bubble encloses
         * is behind it, and the size below keeps its picture. */
        half_bubble = 0.5F * guard_scale * NDS_SHIELD_QUAD_SIZE;
        depth_bias = 2.5F * half_bubble;
        if (depth_bias < NDS_SHIELD_QUAD_DEPTH_BIAS)
        {
            depth_bias = NDS_SHIELD_QUAD_DEPTH_BIAS;
        }
        f32 quad_size = guard_scale * NDS_SHIELD_QUAD_SIZE;
        {
            /* Moved toward the eye, the same world size looks larger: shrink
             * it by the distance it moved, so the bubble keeps the size the
             * source draws on screen. */
            CObj *cobj = (gGCCurrentCamera != NULL) ?
                CObjGetStruct(gGCCurrentCamera) : NULL;

            if (cobj != NULL)
            {
                f32 dx = cobj->vec.eye.x - world_pos.x;
                f32 dy = cobj->vec.eye.y - world_pos.y;
                f32 dz = cobj->vec.eye.z - world_pos.z;
                f32 len = sqrtf((dx * dx) + (dy * dy) + (dz * dz));

                if (len > (depth_bias + 1.0F))
                {
                    quad_size *= (len - depth_bias) / len;
                }
            }
        }
        /* WHITE vertex colour on purpose: the palette carries the player's
         * colour now, and the polygon stays in modulation mode, so anything
         * other than white would tint the ramp a second time. */
        u32 texture_name =
            ndsEFManagerShieldTexture(ep->effect_vars.shield.player);

        if ((texture_name != 0u) &&
            (ndsParticleDrawOwnTextureQuad(
                 texture_name, NDS_SHIELD_TEX_WIDTH, NDS_SHIELD_TEX_HEIGHT,
                 &world_pos, quad_size,
                 NDS_BGR555(0xff, 0xff, 0xff),
                 NDS_SHIELD_QUAD_ALPHA,
                 depth_bias,
                 0.0F, FALSE) != FALSE))
        {
            gNdsShieldQuadDrawCount++;
            return;
        }
    }
    /* The source proc, not a bare tree walk: its DObj names a DL-link list
     * (FTManagerCommon 0x2F0), which only the DL-links walk reads, and its
     * prim/env are what the native entry shield (0x248) takes its colour
     * from. gcDrawDObjTreeForGObj handed the link list to the stage path as
     * a display list, a native failure on every fallback frame. */
    gNdsShieldQuadFallbackCount++;
    efManagerShieldProcDisplay(effect_gobj);
}

void efManagerInitEffects(void)
{
    ndsEFManagerResetDeferredDescs();
    ndsFxEffectCensusReset();
    gNdsVisualEffectCreateCount = 0u;
    gNdsVisualEffectDestroyCount = 0u;
    gNdsEFManagerSourceEffectStopCount = 0u;
    gNdsVisualEffectDropCount = 0u;
    gNdsVisualEffectActiveCount = 0u;
    gNdsVisualEffectMaxActiveCount = 0u;
    gNdsVisualEffectKindMask = 0u;
    gNdsVisualEffectTemplateBytes = 0u;
    ndsEffectTowardEyeReset();
    ndsBaseEFManagerInitEffects();
    gNdsImpactWaveNativeDrawCount = 0u;
    gNdsImpactWaveNativeFallbackCount = 0u;
    gNdsImpactWaveNativeTexturePrepareCount = 0u;
    gNdsImpactWaveNativeTextureBindCount = 0u;
    ndsEFManagerResolveAllDescOffsets();
    /* AFTER the resolver and BEFORE any shield exists. The source maker copies
     * proc_display off the desc when it builds the effect, so overriding the
     * desc here reaches every shield made this match without touching the maker
     * or decomp. Descs are already patched in place by the resolver above, so
     * writing one more field is the same kind of write. */
    {
        /* Give last match's names back before this one allocates. START at the
         * results screen restarts the match, so holding them would grow the
         * texture cache by one name per player per restart. */
        u32 slot;

        for (slot = 0u; slot < ARRAY_COUNT(sNdsShieldTextureName); slot++)
        {
            if (sNdsShieldTextureName[slot] != 0u)
            {
                ndsRendererHardwareReleaseIFCommonCloudAtlas(
                    &sNdsShieldTextureName[slot]);
                sNdsShieldTextureName[slot] = 0u;
            }
        }
    }
    gNdsShieldQuadDrawCount = 0u;
    gNdsShieldQuadFallbackCount = 0u;
    dEFManagerShieldEffectDesc.proc_display = ndsEFManagerShieldQuadProcDisplay;
    /* The fireball's baked texture has the same match lifetime as the shield's
     * and is released here for the same reason: START at the results screen
     * restarts the match. It lives in the port file that owns the weapon
     * submit, so this is the call rather than another release loop. The
     * NDS_RENDERER_HW_TRIANGLES term matches the definition's own home: the
     * quad hook sits inside the hardware-submit block in
     * reloc_backend_movement.c (12778-13413), so a software build that links
     * this call against nothing would fail exactly the way this one just did. */
    ndsWeaponReleaseBakedTextures();
    ndsEFManagerBoundEffectPool();
    ndsEFManagerInitVisualTemplates();
}

/* The source maker builds llFoxSpecial2ReflectorDObjDesc with its start/loop/
 * hit/end anim joints. The flat-disc stand-in that used to sit here is DELETED
 * (2026-08-04) -- it was what "still not using the correct asset" meant every
 * cycle, and resurrecting it would only re-hide the one seam left.
 *
 * THE RETRY IS THE LIVE PART, and it has never been observed to fire.
 * dEFManagerFoxReflectorEffectDesc resolves with EFDescDisabledCount=1 -- its
 * file is not resident when efManagerInitEffects sweeps -- so the desc is
 * disabled and this call is the only thing that can recover it.
 * gNdsEFDescDeferRecoverCount has read 0 in every automated run because level-3
 * Fox never down-Bs unattended (zero spawns in 150 s). The owner's own manual
 * down-B is what tests it live; keep this call and that counter together. */
GObj *efManagerFoxReflectorMakeEffect(GObj *fighter_gobj)
{
    /* A content with its own reflector file (Wolf) builds its own effect,
     * as Remix's hook on the character id does. */
    const NDSP4Overrides *p4 = ndsP4Overrides(ftGetStruct(fighter_gobj));

    if ((p4 != NULL) && (p4->fox_reflector != NULL))
    {
        return p4->fox_reflector(fighter_gobj);
    }
    ndsEFManagerRetryDeferredDescs();
    return ndsBaseEFManagerFoxReflectorMakeEffect(fighter_gobj);
}

/* ------------------------------------------------------------------------
 * SOURCE EFFECTS, not stand-ins.
 *
 * Every function below is a one-line forward to the decomp implementation that
 * this file already compiles as ndsBaseEFManager*. They exist because the port
 * shipped WEAK substitutes for all of them (reloc_backend_source_shims.c,
 * unimported_source_stubs.c) that build a 16-vertex untextured primitive
 * -- dust, star, ring or disc -- recoloured per effect. Thirteen effect kinds
 * shared four shapes, so a Coin looked like a Sparkle and a KO burst was a red
 * ring.
 *
 * Those substitutes existed for one reason: lbParticleMakeScriptID was a stub
 * and the particle bank was not resident, so the real scripts could not draw.
 * Both of those are false as of 2026-08-01 -- the imported interpreter owns the
 * constructor, the common and Dream Land banks are packed, and a five-minute
 * both-CPU soak drew 347,100 textured quads with zero atlas misses. The
 * stand-ins are now the only thing standing between the source scripts and the
 * screen, which is exactly what OPTIMIZATION_IDEAS.md means by "they are
 * stand-ins that should be deleted when the real particle scripts become
 * visible".
 *
 * A strong definition here overrides the weak one at link time, so this is a
 * deletion of the substitute rather than a second effect architecture.
 *
 * THE RISK IS COVERAGE, AND IT IS INSTRUMENTED. A particle whose texture is not
 * in the 8,192-byte atlas draws NOTHING rather than something wrong, so routing
 * an effect whose texture was never admitted trades a wrong-coloured shape for
 * an absent one. gNdsParticleQuadMissMask names the source ids that missed and
 * gNdsParticleQuadMissFrameMask the frames, so the admitted set is regraded
 * from a measured run rather than guessed. Read those two after any change
 * here. */

/*
 * MEASURED 2026-08-01: ROUTING ALL TWENTY AT ONCE DOES NOT FIT.
 * The first attempt forwarded every seam below and the ROM froze MID-MATCH on a
 * KO: `MALLOCOVF=1, id=65536, req=136, head=24`. The stack names the mechanism
 * exactly -- gcGetDObjSetNextAlloc (objman.c:692) <- gcAddDObjForGObj <-
 * gcSetupCustomDObjs <- efManagerMakeEffect(dEFManagerDeadExplodeEffectDesc) <-
 * ftCommonDeadDownSetStatus. The failing allocation is a 136-byte DObj, so the
 * cost is source effects building REAL DObj TREES out of gSYTaskmanGeneralHeap
 * while the match runs, where the stand-ins reused a handful of fixed
 * templates. The seventeen drained the heap and the KO burst's own DObj was the
 * straw. gSYTaskmanGeneralHeap had 26,876 bytes of battle-time headroom before
 * and 24 at the halt.
 *
 * (An earlier reading of this stack said "battle setup", from frames #25-#26
 * being syTaskmanLoadScene/syTaskmanStartTask. Those are the task that was
 * started, not a load in progress; #24 syTaskmanRunTask is the running task.
 * Read the middle of a stack before naming its phase.)
 *
 * So the set is graduated in measured groups rather than wholesale, smallest
 * blast radius first, with gNdsTaskmanGeneralHeapFreeMin read after each. The
 * KO group is first because it is what the owner named and because the
 * substitute for it was the furthest from source -- it discarded the `player`
 * argument entirely. Move a group above the #if only with a soak that keeps the
 * low-water above the 25,600 ifCommonSetMaxNumGObj latch.
 *
 */


/* The star KO. Source spawns efcommon script 0x5C directly.
 *
 * INSTRUMENTED because this row has now survived two fixes and the owner still
 * reports *"not playing at location of the fighter"*. The source spawns it at
 * fp->joints[nFTPartsJointTopN]->translate (ftcommondead.c:357) -- the
 * fighter's own root joint -- and the port imports that function, so the
 * position it receives SHOULD already be the fighter. Twice now this row has
 * been answered with a theory (the v16 rail, then the spawn position) instead
 * of a reading. These record what actually arrives, in whole units so the soak
 * dump is legible: if x/y land near the fighter the position is fine and the
 * complaint is resolution, and if they do not the caller is wrong. */
volatile s32 gNdsStarKOSparkleLastX;
volatile s32 gNdsStarKOSparkleLastY;
volatile s32 gNdsStarKOSparkleLastZ;
volatile u32 gNdsStarKOSparkleCount;

LBParticle *efManagerSparkleWhiteDeadMakeEffect(Vec3f *pos, f32 scale)
{
    if (pos != NULL)
    {
        gNdsStarKOSparkleLastX = (s32)pos->x;
        gNdsStarKOSparkleLastY = (s32)pos->y;
        gNdsStarKOSparkleLastZ = (s32)pos->z;
        gNdsStarKOSparkleCount++;
    }
    return ndsBaseEFManagerSparkleWhiteDeadMakeEffect(pos, scale);
}

/* The KO burst. Source selects a player- and type-specific DeathExplode
 * generator with its own orientation, DObj/material animation and player
 * colours; the substitute discarded `player` entirely and scaled one red ring
 * by `type`. */
/* The KO burst, reimplemented here rather than forwarded, because the source
 * body walks its own DObj tree with no NULL guard anywhere:
 *
 *     dobj        = DObjGetStruct(effect_gobj);
 *     dobj->translate.vec.f = *pos;
 *     child_dobj  = dobj->child;
 *     sibling_dobj = dobj->child->sib_next->sib_next;
 *     sibling_dobj->mobj->sub.envcolor... ;
 *     child_dobj->mobj->sub.envcolor... ;
 *
 * That is five unchecked dereferences behind a tree the caller does not build
 * and cannot inspect, and efManagerMakeEffect has three separate ways to hand
 * back something shorter than it assumes: it returns the bare GObj early when
 * proc_display is NULL (no DObj at all, so DObjGetStruct is NULL and the very
 * next line faults), it builds the tree from *effect_desc->file_head so a
 * bank that did not load yields an empty or garbage tree, and every
 * gcAddChildForDObj/gcAddDObjForGObj inside it draws from the same
 * gcGetDObjSetNextAlloc pool that runs out under heap pressure. On N64 that
 * pool never ran out during a KO, so the missing guards never showed; here the
 * KO burst is a forced allocation -- efManagerMakeEffectForce bypasses the
 * five-entry reserve precisely so a KO always spawns -- which means it is the
 * one effect guaranteed to be built at the worst moment. Owner report,
 * 2026-08-01: "the KO burst freezes the game".
 *
 * Behaviour is identical to the source whenever the tree is complete, which is
 * the normal case. When it is not, the burst is skipped and
 * gNdsKOBurstDropMask names the link that was missing, so an incomplete tree
 * is a diagnosable missing cosmetic instead of a hang. */
GObj *efManagerDeadExplodeMakeEffect(Vec3f *pos, s32 player, u32 type)
{
    GObj *effect_gobj;
    LBParticle *pc;
    LBTransform *xf;
    DObj *dobj;
    DObj *child_dobj;
    DObj *sibling_dobj;
    u8 index = (u8)(((type % 2) * GMCOMMON_PLAYERS_MAX) + player);

    u32 drop = 0u;

    gNdsKOBurstAttemptCount++;
    gNdsKOBurstStage = NDS_KO_BURST_STAGE_ENTER;

    gNdsKOBurstStage = NDS_KO_BURST_STAGE_PARTICLE;
    pc = lbParticleMakeScriptID(gEFManagerParticleBankID | LBPARTICLE_MASK_GENLINK(1),
                                dEFManagerDeadExplodeGenID[index]);
    if (pc != NULL)
    {
        xf = lbParticleAddTransformForStruct(pc, nLBTransformStatusReady);

        if (xf != NULL)
        {
            LBParticleProcessStruct(pc);

            if (xf->users_num == 0)
            {
                gNdsKOBurstDropMask |= NDS_KO_BURST_DROP_XF_UNUSED;
                return NULL;
            }
            xf->translate = *pos;
            xf->rotate.z = F_CLC_DTOR32(dEFManagerDeadExplodeRotateD[type]);
        }
        else
        {
            drop |= NDS_KO_BURST_DROP_XF;
            lbParticleEjectStruct(pc);
        }
    }
    else { drop |= NDS_KO_BURST_DROP_PARTICLE; }

    gNdsKOBurstStage = NDS_KO_BURST_STAGE_MATANIM;
    /* Reassigned per KO from an address-valued table, so it needs resolving
     * every time -- the once-per-scene sweep in efManagerInitEffects cannot
     * hold this field. */
    dEFManagerDeadExplodeEffectDesc.o_matanim_joint = ndsEFManagerResolveOffset(
        dEFManagerDeadExplodeMatAnimJoints[player]);

    gNdsKOBurstStage = NDS_KO_BURST_STAGE_MAKEFORCE;
    effect_gobj = efManagerMakeEffectForce(&dEFManagerDeadExplodeEffectDesc);

    if (effect_gobj == NULL)
    {
        gNdsKOBurstDropMask |= (drop | NDS_KO_BURST_DROP_GOBJ);
        return NULL;
    }
    gNdsKOBurstStage = NDS_KO_BURST_STAGE_TREE;
    /* Every link the source assumes, checked once. A short tree leaves the GObj
     * alive and harmless -- it simply has nothing to colour. */
    dobj = DObjGetStruct(effect_gobj);
    if (dobj == NULL)
    {
        gNdsKOBurstDropMask |= (drop | NDS_KO_BURST_DROP_ROOT_DOBJ);
        return effect_gobj;
    }
    dobj->translate.vec.f = *pos;
    dobj->rotate.vec.f.z = F_CLC_DTOR32(dEFManagerDeadExplodeRotateD[type]);

    child_dobj = dobj->child;
    if (child_dobj == NULL)
    {
        gNdsKOBurstDropMask |= (drop | NDS_KO_BURST_DROP_CHILD);
        return effect_gobj;
    }
    sibling_dobj = child_dobj->sib_next;
    sibling_dobj = (sibling_dobj != NULL) ? sibling_dobj->sib_next : NULL;
    if (sibling_dobj == NULL)
    {
        drop |= NDS_KO_BURST_DROP_SIBLING;
    }
    else if (sibling_dobj->mobj == NULL)
    {
        drop |= NDS_KO_BURST_DROP_SIBLING_MOBJ;
    }
    else
    {
        sibling_dobj->mobj->sub.envcolor.s.r = dEFManagerDeadExplodeEnvColorSiblingR[player];
        sibling_dobj->mobj->sub.envcolor.s.g = dEFManagerDeadExplodeEnvColorSiblingG[player];
        sibling_dobj->mobj->sub.envcolor.s.b = dEFManagerDeadExplodeEnvColorSiblingB[player];
        sibling_dobj->mobj->sub.flags |= MOBJ_FLAG_ENVCOLOR;
    }
    if (child_dobj->mobj == NULL)
    {
        drop |= NDS_KO_BURST_DROP_CHILD_MOBJ;
    }
    else
    {
        child_dobj->mobj->sub.envcolor.s.r = dEFManagerDeadExplodeEnvColorChildR[player];
        child_dobj->mobj->sub.envcolor.s.g = dEFManagerDeadExplodeEnvColorChildG[player];
        child_dobj->mobj->sub.envcolor.s.b = dEFManagerDeadExplodeEnvColorChildB[player];
        child_dobj->mobj->sub.flags |= MOBJ_FLAG_ENVCOLOR;
    }
    gNdsKOBurstStage = NDS_KO_BURST_STAGE_DONE;
    if (drop == 0u) { gNdsKOBurstCompleteCount++; }
    gNdsKOBurstDropMask |= drop;
    return effect_gobj;
}

/* Mew's water ripple and heal sparkles (decomp ef/efmanager.c:4231-4242
 * and :5316-5341) need no port work at all: this TU includes the whole of
 * decomp ef/efmanager.c at :206, so both are already compiled in. They were
 * only ever missing a DECLARATION, which include/ef/effect.h:142-143 now
 * carries -- without it Mew's calls compiled as implicit int-returning
 * functions. Defining them here as well was a redefinition error, and the
 * lesson is to check the included source before porting anything into this
 * file. */

/* THE PARTICLE-ONLY SPLIT WAS RIGHT AFTER ALL, and this is the second
 * correction -- the first one, which collapsed these eleven into
 * NDS_SOURCE_EFFECTS_FULL, was reasoning from a freeze that has since been
 * attributed elsewhere.
 *
 * It argued that "a GObj pulls DObjs", so calling gcMakeGObjSPAfter was as
 * expensive as calling efManagerMakeEffect. Read the signature:
 * gcMakeGObjSPAfter(u32 id, void (*func_run)(GObj*), u8 link, u32 priority)
 * (objman.c:1724). The second argument is a run function. Every one of these
 * eleven passes NULL there and never calls gcAddDObjForGObj, so the tree they
 * build is empty and they draw entirely through lbParticleDrawTextures.
 *
 * The stand-in they displace is the expensive one:
 * ndsEFManagerMakeVisualEffect takes the same EFStruct AND a real
 * gcAddDObjForGObj, so every substituted hit spark costs 136 bytes of general
 * heap that gcGetDObjSetNextAlloc never gives back. Routing these to source
 * LOWERS gNdsGCDrawsActiveMax.
 *
 * What actually froze the ROM when all twenty were routed was
 * dEFManagerDeadExplodeEffectDesc's offsets holding symbol addresses, which
 * sent gcSetupCustomDObjs walking garbage and allocating a DObj per bogus node
 * -- see ndsEFManagerResolveDescOffsets above. The "gSYTaskmanGeneralHeap down
 * to 200 bytes" reading was that walk, not eleven particles. */
/* DAMAGE-SPARK SIZE IS A DS DIVERGENCE, AND IT LIVES HERE RATHER THAN IN THE
 * SOURCE MAKER ON PURPOSE. `decomp/` is the behavioral specification: a reader
 * who opens efmanager.c to learn what SSB64 does must find SSB64, not a port
 * preference. So the source ramp is left exactly as it is and adjusted on the
 * way out.
 *
 * What source does (efmanager.c, efManagerDamageNormalLight/HeavyMakeEffect):
 * LIGHT ramps xf->scale with damage -- 0.5x below 10, (size-10)*0.13+1.0 above,
 * unclamped, so 4.9x at the 40-damage ceiling. HEAVY never touches xf->scale at
 * all, so it is a flat 1.0 and a big light spark out-sizes the heavy flash it
 * decays into (efManagerDamageNormalHeavyProcDead respawns a light one).
 *
 * Owner, 2026-08-06, reviewing against N64 capture and then playing the build:
 * halve both and give HEAVY the same ramp. Approved by eye -- this is a
 * presentation choice with the owner as oracle, not a defect being corrected.
 * 4.9x is right at 640x480 and reads as an orange ball at 256x192.
 *
 * Writing scale after the maker returns is the same position source writes it:
 * both land after LBParticleProcessStruct, and ndsParticleTransformForDraw
 * builds the affine lazily from transform_status, which is still Default here. */
#ifndef NDS_DAMAGE_SPARK_SCALE
#define NDS_DAMAGE_SPARK_SCALE 0.5F
#endif

/* Engagement proof for the route above: non-zero means the port-side adjust ran
 * on a real transform. Zero after a match with hits means either the maker was
 * never reached or pc->xf was NULL, and those need different fixes. */
volatile u32 gNdsDamageSparkScaleCount;

static void ndsDamageSparkScale(LBParticle *pc, s32 size)
{
    f32 ramp;

    if ((pc == NULL) || (pc->xf == NULL))
    {
        return;
    }
    if (size < 0)
    {
        size = 0;
    }
    else if (size > 40)
    {
        size = 40;
    }
    ramp = (size < 10) ? (((10 - size) * -0.05F) + 1.0F)
                       : (((size - 10) * 0.13F) + 1.0F);
    pc->xf->scale.x = pc->xf->scale.y = pc->xf->scale.z =
        ramp * NDS_DAMAGE_SPARK_SCALE;
    NDS_DIAG(gNdsDamageSparkScaleCount++);
}

LBParticle *efManagerDamageNormalLightMakeEffect(Vec3f *pos, s32 player,
                                                 s32 size, sb32 is_static)
{
    LBParticle *pc = ndsBaseEFManagerDamageNormalLightMakeEffect(
        pos, player, size, is_static);

    ndsDamageSparkScale(pc, size);
    return pc;
}
LBParticle *efManagerDamageNormalHeavyMakeEffect(Vec3f *pos, s32 player,
                                                 s32 size)
{
    LBParticle *pc = ndsBaseEFManagerDamageNormalHeavyMakeEffect(pos, player,
                                                                 size);

    ndsDamageSparkScale(pc, size);
    return pc;
}
LBParticle *efManagerDamageFireMakeEffect(Vec3f *pos, s32 size)
{
    /* BUGS.md fire-burn row: the only live fire request in P1. Called only
     * from the nGMHitElementFire arms of ftmain.c (2713/2771/2808) and the
     * item equivalents, which are off, so this counts fire hits that
     * dispatched. */
    NDS_DIAG(gNdsFighterDamageFireCallCount++);
    return ndsBaseEFManagerDamageFireMakeEffect(pos, size);
}
LBParticle *efManagerFireGrindMakeEffect(Vec3f *pos)
{
    /* DS-native FireGrind: three fixed-pool quads at the rebound point instead
     * of the source root particle + three generators + six sparks. The Mario
     * fireball caller ignores the returned LBParticle*, so NULL is safe. See
     * include/nds/nds_firegrind.h. */
    ndsFireGrindSpawn(pos);
    return NULL;
}
/* BattleShip ftparam.c:2059-2066 owns this tiny specialization at the fighter
 * layer, but LBParticle is deliberately opaque outside the effect owner on DS.
 * Keep the exact source result (scale 0.7, prim alpha 0xC0) here rather than
 * leaking the particle layout into reloc_backend_source_shims.c. */
LBParticle *ndsEFManagerChargeSparkleMakeEffect(Vec3f *pos)
{
    LBParticle *pc = efManagerSparkleWhiteScaleMakeEffect(pos, 0.7F);

    if (pc != NULL)
    {
        pc->primcolor.a = 0xC0;
    }
    return pc;
}

GObj *efManagerImpactWaveMakeEffect(Vec3f *pos, s32 index, f32 rotate)
{
    /* Row 4's arming counter. The wave has never been captured, and without
     * this a probe cannot tell "spawned and drew grey" from "never spawned":
     * efManagerMakeEffectNoForce returns NULL on a full EFStruct pool and the
     * source maker swallows it (efmanager.c:3335). Index is recorded because
     * it IS the trigger identity -- the hard landing passes 4 and the owner
     * reports neither white nor green. */
    GObj *effect_gobj =
        ndsBaseEFManagerImpactWaveMakeEffect(pos, index, rotate);

    gNdsEffectImpactWaveLastIndex = index;
    if (effect_gobj != NULL)
    {
        gNdsEffectImpactWaveMakeCount++;
        gNdsEffectImpactWaveLastGObjID = (u32)effect_gobj->id;
    }
    else
    {
        gNdsEffectImpactWaveMakeNullCount++;
    }
    return effect_gobj;
}

volatile u32 gNdsEntryMBallThrownCalls;
volatile u32 gNdsEntryMBallThrownUnresolved;
/* Which clause refused, and what the resolver was looking at when it did.
 * "Unresolved" on its own cannot tell an absent file from a present file whose
 * offsets do not resolve, and those are different repairs. */
volatile u32 gNdsEntryMBallThrownRefusalMask;
volatile u32 gNdsEntryMBallThrownFileSize;
volatile u32 gNdsEntryMBallThrownHeadPtr;
volatile u32 gNdsEntryMBallThrownDescPtr;
/* WHICH HALF OF THE BALL THE RENDERER ACTUALLY SAW, AND WHETHER IT DREW.
 *
 * The maker counter above says the effect was CONSTRUCTED; it says nothing
 * about pixels. When the constructor was first restored the effect built and
 * then declined in the renderer with DIAG_NATIVE domain 2 root 0x9340 reason 1
 * -- NO_PROGRAM -- because the only admission clause for those roots required
 * an ITEM GObj in the item display layer, and this is an EFFECT GObj in the
 * effect layer. Two roots make up the ball (ITCommonObject 0x9250 and 0x9340,
 * the two DObjDesc children at +0x9430), so one counter cannot say "admitted";
 * the mask names each root and the draw count is incremented only by a
 * successful native submit. Root mask bit 0 = 0x9250, bit 1 = 0x9340.
 * Defined here rather than in the renderer preamble because the whole thrown
 * closure is this file's, and defined even when no Pikachu/Purin is in the
 * roster so a probe reads a real zero instead of a missing symbol. */
volatile u32 gNdsEntryMBallThrownRootMask __attribute__((used));
volatile u32 gNdsEntryMBallThrownDrawCount __attribute__((used));
volatile u32 gNdsEntryMBallThrownSubmitFailCount __attribute__((used));
/* K04. THE SAME THREE QUESTIONS FOR KIRBY'S STAR, AND ITS ROOT IS SHARED.
 *
 * ITCommonObject+0x5458 is reached by four source owners -- both Star Rod
 * weapon swings and both of Kirby's stars -- so a draw counter alone cannot
 * say WHO drew. CandidateStep is the admission ladder (see the arm in
 * renderer_adapter_stage.c), FromEffectCount counts only the two effect
 * owners, and SubmitStep/Alpha are the executor's own witnesses. Defined here
 * rather than in the renderer preamble for the same reason the ball's are:
 * this file owns the Kirby star closure, and defining them unconditionally
 * lets a probe read a real zero instead of a missing symbol. */
volatile u32 gNdsItemKirbyStarCandidateStep __attribute__((used));
volatile u32 gNdsItemKirbyStarDrawCount __attribute__((used));
volatile u32 gNdsItemKirbyStarSubmitFailCount __attribute__((used));
volatile u32 gNdsItemKirbyStarFromEffectCount __attribute__((used));
volatile u32 gNdsItemKirbyStarSubmitStep __attribute__((used));
volatile u32 gNdsItemKirbyStarAlpha __attribute__((used));

/* THE THROWN POKE BALL, ASKED FOR ONLY WHEN ITS FILE IS ACTUALLY THERE.
 *
 * Pikachu's and Jigglypuff's source entry throws a Master Ball
 * (ftcommonentry.c:226-229). The port omitted that call for a long time behind
 * a note saying item-common data was not linked; it IS linked now, and the
 * omission was the whole of the owner's "Pokeball Spawn Intro not playing VFX"
 * (2026-09-21). But restoring the call raw crashes on the first entry, because
 * the source maker opens with
 *
 *     p_file = lbRelocGetFileData(void**, gITManagerCommonData, &llITCommon...);
 *     file   = *p_file - (intptr_t)&llITCommonDataMBallThrownDObjDesc;
 *
 * and dereferences the result unconditionally. On the console that file is
 * always resident. Here `itManagerSetupItems` legitimately leaves
 * gITManagerCommonData NULL when the file cannot be sized or will not fit the
 * general heap (battleship_item_link_core.c deliberately skips rather than
 * corrupt the heap), and the port's ndsRelocGetFileData returns NULL for an
 * unresolvable symbol instead of a wild address -- so `*p_file` faults.
 *
 * The offsets it resolves used to be file-static to this translation unit,
 * which meant they could never resolve at all: ndsRelocGetFileData keys its
 * registry on the symbol's ADDRESS, and a static is a different address in
 * every translation unit that sees it. They are now extern rows in
 * NDS_IT_COMMON_DATA_RELOC_SYMBOLS (include/reloc_data.h), registered against
 * asset 0xfb, so this check reports real residency instead of always failing.
 *
 * A refusal is counted, not swallowed. An entry with no ball because its file
 * is absent is an asset-residency failure with a name; it must not read as a
 * silently skipped effect. */
GObj *ndsEFManagerMBallThrownMakeEffectChecked(Vec3f *pos, s32 lr)
{
    /* The maker's own two dereferences, tested in its order: the head must
     * resolve inside ITCommonData, and the external pointer stored there must
     * have been fixed up to ITCommonObject. Anything else it touches is an
     * offset into the file that pointer names, so those cannot be checked
     * here without repeating the subtraction the maker does. */
    void **p_file;
    void *object_base = NULL;
    u32 mask = 0u;

    p_file = (gITManagerCommonData != NULL) ?
        lbRelocGetFileData(void **, gITManagerCommonData,
                           &llITCommonDataMBallThrownFileHead) : NULL;
    if (p_file != NULL)
    {
        object_base = *p_file;
    }
    gNdsEntryMBallThrownFileSize =
        (u32)ndsRelocGetLoadedFileSize(&llITCommonDataFileID);
    gNdsEntryMBallThrownHeadPtr = (u32)(uintptr_t)p_file;
    gNdsEntryMBallThrownDescPtr = (u32)(uintptr_t)object_base;
    if (pos == NULL)
    {
        mask |= 1u;
    }
    if (gITManagerCommonData == NULL)
    {
        mask |= 2u;
    }
    if (p_file == NULL)
    {
        mask |= 4u;
    }
    if (object_base == NULL)
    {
        mask |= 8u;
    }
    if (mask != 0u)
    {
        gNdsEntryMBallThrownRefusalMask |= mask;
        NDS_DIAG(gNdsEntryMBallThrownUnresolved++);
        return NULL;
    }
    NDS_DIAG(gNdsEntryMBallThrownCalls++);
    return efManagerMBallThrownMakeEffect(pos, lr);
}

/* KIRBY'S SPIT-OUT AND LOSE-COPY STARS, AS A BOUNDED FAMILY.
 *
 * battleship_kirby_common.h macro-replaced both source calls with NULL:
 *
 *     #define efManagerCaptureKirbyStarMakeEffect(fighter_gobj) ((GObj *)NULL)
 *     #define efManagerLoseKirbyStarMakeEffect(fighter_gobj) ((void)0)
 *
 * The note above them said ITCommonData was "a file the port does not pack or
 * load yet". It is packed and loaded now -- the same residency the Poke Ball
 * above needed -- so the suppression outlived its reason. The capture-star
 * state deliberately HIDES the ordinary fighter and expects the star in its
 * place, which is why a live gameplay object read as simply invisible
 * (BUGS.md "Inhale then spit-out star is invisible").
 *
 * Both makers dereference two pointers unconditionally, exactly like the Poke
 * Ball's, so both get the same checked entry rather than the raw call: the
 * source assumes a console where that file is always resident, and here
 * itManagerSetupItems may legitimately decline it. A refusal is COUNTED. An
 * absent star because its file is missing is an asset-residency failure with a
 * name, not a silently skipped effect, and per the handoff a low-memory
 * refusal remains a failed acceptance condition rather than a pass.
 *
 * The two are restored together and counted separately: a spit capture is not
 * proof of the lose-copy sibling, and the handoff asks for each on its own. */
volatile u32 gNdsKirbyStarCaptureCalls;
volatile u32 gNdsKirbyStarCaptureUnresolved;
volatile u32 gNdsKirbyStarLoseCalls;
volatile u32 gNdsKirbyStarLoseUnresolved;

static sb32 ndsEFManagerKirbyStarFileReady(void)
{
    void **p_addr;

    if (gITManagerCommonData == NULL)
    {
        return FALSE;
    }
    p_addr = lbRelocGetFileData(void **, gITManagerCommonData,
                                &llITCommonDataStarRodWeaponAttributes);
    if ((p_addr == NULL) || (*p_addr == NULL))
    {
        return FALSE;
    }
    return TRUE;
}

GObj *ndsEFManagerCaptureKirbyStarMakeEffectChecked(GObj *fighter_gobj)
{
    if ((fighter_gobj == NULL) || (ndsEFManagerKirbyStarFileReady() == FALSE))
    {
        NDS_DIAG(gNdsKirbyStarCaptureUnresolved++);
        return NULL;
    }
    NDS_DIAG(gNdsKirbyStarCaptureCalls++);
    return efManagerCaptureKirbyStarMakeEffect(fighter_gobj);
}

void ndsEFManagerLoseKirbyStarMakeEffectChecked(GObj *fighter_gobj)
{
    if ((fighter_gobj == NULL) || (ndsEFManagerKirbyStarFileReady() == FALSE))
    {
        NDS_DIAG(gNdsKirbyStarLoseUnresolved++);
        return;
    }
    NDS_DIAG(gNdsKirbyStarLoseCalls++);
    (void)efManagerLoseKirbyStarMakeEffect(fighter_gobj);
}

