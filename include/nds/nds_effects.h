/* The port's effect seams: the DS visual effect kinds and their bounded
 * presentations, the effect-pool samples and the counters the effect
 * owners publish. */

#ifndef SSB64_NDS_EFFECTS_H
#define SSB64_NDS_EFFECTS_H

#include <PR/ultratypes.h>
#include <ssb_types.h>
#include <sys/objdef.h>

/* Bounded, untextured DS presentations for the Mario/Fox P1 effect seams. */
typedef enum NDSVisualEffectKind
{
    nNDSVisualEffectDust,
    nNDSVisualEffectHitNormal,
    nNDSVisualEffectHitFire,
    nNDSVisualEffectHitElectric,
    nNDSVisualEffectCoin,
    nNDSVisualEffectSlash,
    nNDSVisualEffectSparkle,
    nNDSVisualEffectImpactWave,
    /* Shield, Reflector and Rebirth are GONE (2026-08-04). Those three kinds
     * were the procedural stand-ins for dEFManagerShieldEffectDesc,
     * dEFManagerFoxReflectorEffectDesc and dEFManagerRebirthHaloEffectDesc,
     * which all draw as source models now. The kinds that remain have no source
     * EFDesc route and are still the DS presentation for their effect ids. */
    nNDSVisualEffectDeath,
    nNDSVisualEffectCatch,
    nNDSVisualEffectKindCount
} NDSVisualEffectKind;

/* One camera-facing textured quad from the particle sheet, for a GObj effect
 * that is not a particle. Defined in src/import/battleship_lbparticle.c beside
 * the pass whose atlas and camera it borrows; texture_id is one of the
 * NDS_PARTICLE_QUAD_*_TEXTURE keys the bank generator emits. Fails closed. */
/* depth_bias pulls the quad this many world units STRAIGHT TOWARD THE CAMERA
 * EYE before it is submitted, which is the only way to put a quad in front of
 * a fighter on this hardware. The DS has no depth-test-disable: POLYGON_ATTR
 * exposes lights, shading mode, cull, fog, alpha and polygon id, and its one
 * depth-test bit selects EQUAL instead of LESS -- stricter, not looser. So
 * "always on top" is a position change, not a flag. 0 keeps the caller's own
 * position. */
sb32 ndsParticleDrawSourceAssetQuad(u32 texture_id, const Vec3f *pos, f32 size,
                                    u32 color, u8 alpha, f32 depth_bias);
/* The same submit over a texture the particle pass does not own, with the whole
 * image as the cell. For art the shared sheet cannot hold -- see the shield.
 * roll rotates the camera-facing quad about the axis pointing at the camera,
 * in radians, using the source's own sin table (macros.h SINTABLE_RAD_TO_ID):
 * the fireball's 0x47 orientation is RotRpyR(rotate.x, 0, 0) and its update
 * advances rotate.x by 20 deg/frame (wpmariofireball.c:98), which is exactly
 * the screen-plane spin this reproduces. mirror_x is the horizontal texture
 * mirror that same 0x47 matrix carries in its pitch term (rotate.y = +-90 deg
 * from wpMainVelSetModelPitch): the fireball's flame streaks point the other
 * way for one facing, and the apparent roll reverses with the mirror, so the
 * roll is applied AFTER the mirror exactly as the source composes it. 0 leaves
 * the caller's orientation. */
sb32 ndsParticleDrawOwnTextureQuad(u32 texture_name, u32 texture_w,
                                   u32 texture_h, const Vec3f *pos, f32 size,
                                   u32 color, u8 alpha, f32 depth_bias,
                                   f32 roll, sb32 mirror_x);
/* The hit effects that are one quad each (src/port/nds_effect_quads.c): the
 * orbs and sparks of a hard hit, the Star Rod's trail (sparks), the small shock
 * and the fire spark. Their display procs note them for the particle pass of
 * the same camera, which draws them first in its own batch: how many wait for
 * this pass, and their drawing (the pass has set its camera). */
void ndsEffectOrbProcDisplay(GObj *effect_gobj);
void ndsEffectSparkProcDisplay(GObj *effect_gobj);
void ndsEffectShockProcDisplay(GObj *effect_gobj);
void ndsEffectFireProcDisplay(GObj *effect_gobj);
u32 ndsEffectQuadsPending(void);
void ndsEffectQuadsSubmit(void);
/* One textured parallelogram in world space under the current camera:
 * corners centre +- right_leg +- up_leg, the texture's (0,0)-(texture_w,
 * texture_h) texels across it with T increasing against up_leg. For quads the
 * source draws under a DObj matrix rather than facing the camera (the staff
 * roll's glyphs). */
sb32 ndsParticleDrawOwnTextureParallelogram(u32 texture_name, u32 texture_w,
                                            u32 texture_h, const Vec3f *centre,
                                            const Vec3f *right_leg,
                                            const Vec3f *up_leg, u32 color,
                                            u8 alpha);
/* A source LBTransform whose proc_dead is this marker has every particle it
 * carries drawn NDS_PARTICLE_TOWARD_EYE_BIAS world units straight toward the
 * camera eye -- the shield's depth bias, for effects that are particles rather
 * than display procs. The tag needs no table of its own: the marker does
 * nothing when the source pool ejects the transform, and lbParticleGetTransform
 * clears proc_dead when it hands the transform out again. */
struct LBTransform;
void ndsParticleTransformTowardEye(struct LBTransform *xf);
/* The same depth treatment for a model effect whose root follows a fighter
 * joint (matrix kind 0x50): Ness's PSI Magnet sits on his TopN joint and the
 * opaque body hid most of it (owner 2026-10-05: "Down B needs shield guard z
 * move treatment"); Falcon's punch and kick, and Ganondorf's, cut into the
 * fighter they follow (owner 2026-10-12: "move VFX towards camera ... so it
 * doesn't clip fighter"). Each maker registers the first display list of
 * its tree; the 0x50 builder pulls a root whose tree leads with a registered
 * list NDS_PARTICLE_TOWARD_EYE_BIAS units toward the camera eye. The lists
 * are a match's: efManagerInitEffects forgets them. */
struct DObj;
struct GObj;
void ndsEffectTowardEyeRegister(struct GObj *effect_gobj);
void ndsEffectTowardEyeReset(void);
int ndsEffectTowardEye(const struct DObj *root);
const void *ndsEffectTreeFirstDL(const struct DObj *root);
extern volatile u32 gNdsSourceAssetQuadAttempts;
extern volatile u32 gNdsSourceAssetQuadDrawn;
extern volatile u32 gNdsSourceAssetQuadMissMask;
/* NDS_FIREBALL_QUAD runtime, owned by the weapon submit in
 * reloc_backend_movement.c. Called from efManagerInitEffects beside the shield
 * release so the baked texture has the same match lifetime: START at the
 * results screen restarts the match, and a name held across restarts would
 * grow the texture cache by one per fireball palette every time. Also resets
 * the quad's engagement counters, which is the same reset the shield gets. */
void ndsWeaponReleaseBakedTextures(void);
extern volatile u32 gNdsFireballQuadDrawCount;
extern volatile u32 gNdsFireballQuadFallbackCount;
extern volatile u32 gNdsFoxBlasterQuadDrawCount;
extern volatile u32 gNdsFoxBlasterQuadFallbackCount;
/* Fox Blaster's owner-approved DS bore line. BattleShip's source shot point is
 * mechanically correct but sits below the rendered pistol bore in this port.
 * The owner tuned the presentation correction 24 -> 36 -> 48 -> 72 and on
 * 2026-08-14 confirmed 72 was noticeably better but still a little low.
 *
 * That playtest also confirmed Mario still could not crouch under the visibly
 * raised beam. The natural crouch probe explains why: gameplay collision was
 * still centered at source Y=223.398 with radius 20 while crouching Mario's
 * highest hurtbox ended at Y=242.218 -- only about 1.18 units of overlap.
 * Keeping collision at the old Y while drawing the beam elsewhere was the bug.
 *
 * 84 is the final bounded visual step (+12 world ~= -1.5 screen rows at the
 * locked firing camera) and is now the ONE Y contract for beam, flash, and the
 * weapon attack-collision center. Weapon/root motion and map collision remain
 * source-owned and unchanged.
 *
 * 2026-08-15 -- THE OWNER HAS SETTLED IT: THE SHIPPING DEFAULT IS 0.
 *   OWNER, verbatim: "bore should be zero, no offset, not needed anymore"
 * The 84 above was tuned by eye on 2026-08-14 in the steps 24 -> 36 -> 48 ->
 * 72 -> 84, i.e. one day BEFORE the segment-phase parser repair
 * (`64c41c361a7`).  That defect started every new animation segment at phase 0
 * instead of `-anim_wait - anim_speed` in 82.7% of write commands, so the gun
 * joint's pose at the firing instant was a whole frame stale and the shot point
 * derived from it sat low.  The 84 was compensation for that, and the
 * compensation is no longer needed; at 0 the laser sits on BattleShip's own
 * source line.  The owner's earlier play acceptance of the bore-0 build
 * (`build-c198-bore0`) covered the CROUCH CASE, not only the visual:
 *   OWNER, verbatim 2026-08-15: "fox beam is perfect!"
 *   OWNER, verbatim 2026-08-15: "i said it was perfect, that includes the
 *                                mario crouching avoiding the beam"
 * `FOX_BORE_COLLISION_V5.md`'s contrary geometry is measurement on a stale
 * pose (both of its terms are evaluated poses captured 2026-08-12, inside the
 * defect window) AND is read from two different edges of one sphere; read
 * consistently its bore-0 figure is -38.819352, and the bore that would clear
 * that stale pose is >= 38.82, not 84.  It does not contradict the owner.
 * Still overridable so trialling a value costs one `make` variable and no
 * source edit:
 *   make TARGET=... BUILD=... NDS_FOX_BLASTER_BORE_OFFSET_Y=<n>
 * All three consumers -- beam draw (`nds_renderer.c`), muzzle/impact glow draw
 * (`battleship_lbparticle.c`) and the weapon attack collision
 * (`battleship_fox_blaster.c`) -- read THIS ONE constant, proven by enumeration
 * over the whole tree, so any value keeps presentation and collision on one
 * shared line and a visual/hitbox desync is not expressible here. */
#define NDS_FOX_BLASTER_BORE_OFFSET_Y_Q12 \
    ((s32)NDS_FOX_BLASTER_BORE_OFFSET_Y << 12)
/* EFCommon script 0x62's closed Fox muzzle/impact flash. The native path keeps
 * the source position and nine visible sizes, but owns no LBParticle: its
 * 16x8 PAL16 half-disc is mirrored by the DS texture unit into one quad. */
sb32 ndsParticleSpawnFoxBlasterGlowAOT(const Vec3f *pos);
extern volatile u32 gNdsFoxBlasterGlowAOTSpawnCount;
extern volatile u32 gNdsFoxBlasterGlowAOTDrawCount;
extern volatile u32 gNdsFoxBlasterGlowAOTFallbackCount;
extern volatile u32 gNdsFoxBlasterGlowAOTMissCount;

GObj *ndsEFManagerMakeVisualEffect(NDSVisualEffectKind kind,
                                    const Vec3f *pos, f32 scale, s32 lr,
                                    GObj *fighter_gobj);
s32 ndsEFManagerIsVisualEffectGObj(GObj *effect_gobj);
/* Resolves an effect GObj to its baked template index (0..6) for the native
 * owner. Identity only; the maker and the update proc still own the GObj.
 * FALSE for anything that is not a procedural visual template, including a
 * rebirth halo whose phase happens to land inside the kind range. */
s32 ndsEFManagerVisualTemplateIndex(GObj *effect_gobj, u32 *template_out);
/* Identity only; the source maker/update still own the GObj. The renderer uses
 * this to replace only ImpactWave's hot display-list execution. */
s32 ndsEFManagerImpactWaveVariant(GObj *effect_gobj, u32 *variant_out);
/* Runtime header emitted by efManagerImpactWaveProcDisplay, packed exactly as
 * G_SETPRIMCOLOR/G_SETENVCOLOR consume it. NDL uses this when it skips the
 * source proc_display and submits the already-native owner directly. */
s32 ndsEFManagerImpactWaveNdlHeader(GObj *effect_gobj, u32 *variant_out,
                                    u32 *prim_out, u32 *env_out);
extern volatile u32 gNdsImpactWaveNativeDrawCount;
extern volatile u32 gNdsImpactWaveNativeFallbackCount;
extern volatile u32 gNdsImpactWaveNativeTexturePrepareCount;
extern volatile u32 gNdsImpactWaveNativeTextureBindCount;
/* Named for what it does: it stops EVERY effect attached to the fighter, source
 * models included, exactly as source's ftParamProcStopEffect does. The old name
 * said "VisualEffects" and the body matched the name rather than the contract,
 * which is how source effects went a whole campaign with no owner ejecting
 * them. */
void ndsEFManagerStopAttachedEffects(GObj *fighter_gobj);
/* Source-kind effects ejected by that walk. The engagement control for the fix:
 * it must be non-zero on a flag-1 run in which anyone guards, and it stays 0 on
 * a flag-0 run because no source effect is attached there. */
extern volatile u32 gNdsEFManagerSourceEffectStopCount;

/* DS effect-instance pool depth, replacing the source's EFFECT_ALLOC_NUM 38.
 *
 * Every source effect that allocates takes an EFStruct from
 * efManagerGetEffectNoForce FIRST and a GObj from gcMakeGObjSPAfter second;
 * particles and transforms come from lbParticle's own fixed pools
 * (sLBParticleTransformsAllocFree, sLBParticleStructsAllocLinks), so the GObj
 * is the only unbounded allocation in an effect. gcGetDObjSetNextAlloc
 * (objman.c:692) grows the DObj pool out of gSYTaskmanGeneralHeap 136 bytes at
 * a time with no ceiling and never shrinks it, so peak concurrency -- not
 * lifetime churn -- is what drives the heap under the 25,600-byte
 * ifCommonSetMaxNumGObj latch. Bounding the EFStruct free list therefore
 * bounds the DObj peak, with the source's real scripts, textures, transforms
 * and DObj trees intact: no substitute templates, no second renderer.
 *
 * The source's own reserve is preserved and is the reason this works:
 * efManagerGetNextStructAlloc refuses a non-forced request below 5 free, so a
 * depth of N yields (N - 4) concurrent cosmetic effects and keeps 4 slots for
 * the forced makers -- the KO burst takes efManagerGetEffectForce precisely so
 * that it always spawns. Refusal is a path the source already takes when it is
 * busy, and every caller tolerates the NULL return, so an over-subscribed
 * frame drops the newest cosmetic effect exactly as the N64 does rather than
 * growing the heap. */
#ifndef NDS_EFFECT_POOL
#define NDS_EFFECT_POOL 12
#endif
/* Depth actually installed, and the battle-time low-water of
 * sEFManagerStructsFreeNum. A low-water pinned at 4 means the pool is
 * saturating and cosmetic effects are being refused; 0 means the forced
 * reserve is being consumed too. */
extern volatile u32 gNdsEffectPoolDepth;
extern volatile u32 gNdsEffectPoolFreeMin;

/* KO burst (efManagerDeadExplodeMakeEffect). The source walks its DObj tree
 * with no NULL guard; the port implementation in
 * src/import/battleship_efmanager.c checks every link and records the missing
 * one here instead of faulting. Attempt == Complete means the tree is whole. */
/* EFDesc file-offset fields translated from symbol-address to offset. Non-zero
 * proves the resolver ran; see the block comment in
 * src/import/battleship_efmanager.c for why an unresolved field is a heap
 * exhaustion hang rather than a wrong picture. */
extern volatile u32 gNdsEFDescResolveCount;
/* Descs neutralised because their file cannot back their offsets, and the
 * measured byte span of EFCommonEffects1/2/3. A span equal to sizeof(Sprite)
 * means that asset is absent and lbRelocGetFileSize fell back to its stub. */
extern volatile u32 gNdsEFDescDisabledCount;
/* Descs whose file_head ndsEFManagerFileSpan does not recognise, so their
 * offsets were never bounds-checked at all. This branch used to return in
 * silence, and it swallowed the shield and Fox's reflector for three cycles --
 * "unvalidated" read exactly like "validated and fine". Must be 0 for the P1
 * desc set now that the span table covers gFTManagerCommonFile and
 * gFTDataFoxSpecial2 as well as the three EF-common files. */
extern volatile u32 gNdsEFDescUnknownFileCount;
/* WHICH desc, not just how many. The first run with the two counters above read
 * disabled=1 unknownfile=1 and could not say whether that was one desc failing
 * both tests or two different ones -- and the answer decides the next move
 * entirely (an out-of-span offset is a data bug; a NULL file slot is a missing
 * asset). These hold the EFDesc address, which gdb symbolises, so one printf
 * names it. Read them only when the counts above are non-zero. */
extern volatile u32 gNdsEFDescDisabledLast;
extern volatile u32 gNdsEFDescUnknownFileLast;
/* Descs deferred because their file was not resident at effect-init time, and
 * recovered once it loaded. recover>0 with disabled back to 0 is the proof the
 * reflector's file simply arrived late rather than being unbacked. */
extern volatile u32 gNdsEFDescDeferRecoverCount;
extern volatile u32 gNdsEFDescDeferOverflowCount;
extern volatile u32 gNdsEFDescEffectsSpan[3];
/* Fighter-special EFDescs are resolved at effect init but may not be resident
 * until the source fighter manager loads that kind. Safe/idempotent; callers
 * invoke this at the residency seam, never from a draw path. */
void ndsEFManagerRetryDeferredDescs(void);
/* Last checkpoint the KO burst reached. Latched, not cleared, so a frozen
 * capture names the step that faulted even with no usable backtrace -- the
 * burst runs with the game thread already tearing down a fighter, and the
 * 2026-08-01 captures came back as a bare armWaitForIrq idle loop with every
 * register zeroed. */
extern volatile u32 gNdsKOBurstStage;
#define NDS_KO_BURST_STAGE_ENTER      1u
#define NDS_KO_BURST_STAGE_PARTICLE   2u
#define NDS_KO_BURST_STAGE_MATANIM    3u
#define NDS_KO_BURST_STAGE_MAKEFORCE  4u /* inside efManagerMakeEffectForce */
#define NDS_KO_BURST_STAGE_TREE       5u /* force returned; walking the tree */
#define NDS_KO_BURST_STAGE_DONE       6u
extern volatile u32 gNdsKOBurstAttemptCount;
extern volatile u32 gNdsKOBurstCompleteCount;
extern volatile u32 gNdsKOBurstDropMask;
#define NDS_KO_BURST_DROP_PARTICLE     (1u << 0) /* lbParticleMakeScriptID */
#define NDS_KO_BURST_DROP_XF           (1u << 1) /* no transform for particle */
#define NDS_KO_BURST_DROP_XF_UNUSED    (1u << 2) /* xf->users_num == 0 */
#define NDS_KO_BURST_DROP_GOBJ         (1u << 3) /* efManagerMakeEffectForce */
#define NDS_KO_BURST_DROP_ROOT_DOBJ    (1u << 4) /* DObjGetStruct == NULL */
#define NDS_KO_BURST_DROP_CHILD        (1u << 5) /* dobj->child == NULL */
#define NDS_KO_BURST_DROP_SIBLING      (1u << 6) /* child->sib_next->sib_next */
#define NDS_KO_BURST_DROP_SIBLING_MOBJ (1u << 7)
#define NDS_KO_BURST_DROP_CHILD_MOBJ   (1u << 8)
/* Damage-spark size adjust (src/import/battleship_efmanager.c). The source ramp
 * is left untouched in decomp/ -- the specification stays the specification --
 * and the DS scale is applied to the transform on the way out of the maker.
 * Non-zero proves that adjust ran; see the block comment at its definition. */
extern volatile u32 gNdsDamageSparkScaleCount;
extern volatile u32 gNdsVisualEffectCreateCount;
extern volatile u32 gNdsVisualEffectDestroyCount;
extern volatile u32 gNdsVisualEffectDropCount;
extern volatile u32 gNdsVisualEffectActiveCount;
extern volatile u32 gNdsVisualEffectMaxActiveCount;
extern volatile u32 gNdsVisualEffectKindMask;
extern volatile u32 gNdsVisualEffectTemplateBytes;
extern volatile u32 gNdsEffectRendererCaptureCount;
extern volatile u32 gNdsEffectRendererDObjDrawCount;
extern volatile u32 gNdsEffectRendererSubmitCount;
extern volatile u32 gNdsEffectRendererTriangleCount;
extern volatile u32 gNdsEffectRendererTextureReadyCount;
extern volatile u32 gNdsEffectRendererTextureRejectCount;
extern volatile u32 gNdsEffectRendererRejectedDrawCount;
/* Link-15 source effects (shield, Fox reflector) that actually DREW -- the
 * arming signal a shield capture needs. The wave and rebirth halo are link 10,
 * so this separates them; see reloc_backend_movement.c for why neither
 * existing counter could do it. */
extern volatile u32 gNdsEffectRendererLink15DrawCount;
/* Effect GObjs admitted to the hardware path because they carry a SOURCE model
 * rather than one of the procedural templates -- links 10 and 15 as well as 18.
 * NON-ZERO at the tracked default since 2026-08-04; zero means the source
 * models stopped being admitted and is a regression, not a configuration. */
extern volatile u32 gNdsEffectRendererSourceModelAdmitCount;

/* THE EXECUTOR'S OWN VERDICT ON AN EFFECT DISPLAY LIST, because "tris=0" cannot
 * distinguish "the list ran to its end and drew nothing" from "the walk stopped
 * at command k". The impact wave is the case that needs it: it is proven to
 * reach ndsRendererAdapterSubmitStageDL with a dl the loaded-file test accepts,
 * and its geometry sits at command indices 19-23 of the list at
 * EFCommonEffects1+0x7C28, INLINE AFTER the G_DL to segment 0x0E at index 14 --
 * so an unresolved segment E (which returns an empty list rather than aborting)
 * cannot be the explanation and a command count settles it in one read.
 * Published only while an effect tree submit is on the stack, so stage traffic
 * does not overwrite them. Last-value, not accumulating: one wave per read. */
extern volatile u32 gNdsEffectDLBlocker;
extern volatile u32 gNdsEffectDLCommandCount;
extern volatile u32 gNdsEffectDLFirstOpcode;
extern volatile u32 gNdsEffectDLUnsupportedOpcode;
extern volatile u32 gNdsEffectDLVertexCount;
extern volatile u32 gNdsEffectDLTriangleCount;
extern volatile u32 gNdsEffectDLPublishCount;

/* WHICH MATRIX THE EFFECT DISPLAY LIST ACTUALLY EXECUTED WITH, published by the
 * submitter from its OWN locals. The config is a stack object and reading it
 * through the argument register at ndsRendererExecuteDisplayListWithVertexCache
 * has now produced three mutually contradictory answers on three ROMs -- cycle
 * 53 read 8/8192/512 with both matrix pointers NULL, cycles 54 and 55 read five
 * zero words on a pointer whose config->user matched callback_user exactly. A
 * stack read is not evidence on this remote; a global written by the code that
 * owns the value is. CfgMask is bit 0 initial_projection, bit 1
 * initial_modelview. MatrixSeed is the DELTA of hardware_matrix_seed_count
 * across the call, which ndsRendererInitTraversalState increments only when the
 * config's matrices composed into a valid traversal matrix -- so
 * CfgMask 3 with MatrixSeed 1 closes the gap between the prep verdict
 * (gNdsRendererAdapterEffectPrepMask) and the executor with no register read at
 * all. MatrixCmd is the delta of the list's own matrix commands: non-zero means
 * the display list overrode what the config seeded. */
extern volatile u32 gNdsEffectDLCfgMask;
extern volatile s32 gNdsEffectDLCfgMvT[3];
extern volatile u32 gNdsEffectDLMatrixSeed;
extern volatile u32 gNdsEffectDLMatrixCmd;
extern volatile u32 gNdsEffectDLXformVertexCount;
extern volatile u32 gNdsEffectDLHwVertexCount;
extern volatile u32 gNdsEffectDLHwTriangleCount;
/* The prim/env this effect's own proc_display emitted, recovered from the DL
 * head span it wrote. Mask bit 0 prim, bit 1 env; zero means the proc emitted
 * neither and the effect keeps the previous list's RDP colour. */
extern volatile u32 gNdsEffectDLColorMask;
extern volatile u32 gNdsEffectDLPrimColor;
extern volatile u32 gNdsEffectDLEnvColor;
/* The effect LAYER's blend state, accumulated from the XLU/CLD bracket GObjs
 * and from any proc that sets its own mode. Valid is the engagement bit: 0
 * means no G_SETOTHERMODE_L word ever reached the scan, which is exactly the
 * pre-fix state and reads identically to "the scan never ran" without it. */
extern volatile u32 gNdsEffectDLOtherModeL;
extern volatile u32 gNdsEffectDLOtherModeValid;
/* PER-SUBMIT, NOT PER-LAYER -- and the distinction cost cycle 65 a conclusion.
 * gNdsEffectDLOtherModeL above is a single running LAYER value sampled at a
 * frame marker, so reading it after "rebirth-halo" tells you the effect layer's
 * sticky state when the core stopped, NOT the mode that effect's list ran with.
 * These three are latched around each effect DL submit: In is the mode the list
 * inherited, Out is what it left (an asset list carrying its own
 * G_SETOTHERMODE_L moves Out away from In), Count is the engagement bit AND the
 * ordinal a probe needs to attribute a reading to one submit. */
extern volatile u32 gNdsEffectDLSubmitOtherModeIn;
extern volatile u32 gNdsEffectDLSubmitOtherModeOut;
extern volatile u32 gNdsEffectDLSubmitCount;

/* Row 4: the impact wave has never been captured in nine cycles and had no
 * arming counter at all, so "not showing the green impact effect" could not be
 * separated from "never spawned". Index is the trigger identity, which is part
 * of the answer rather than a footnote: efManagerImpactWaveMakeEffect's `index`
 * selects the wave's appearance (efmanager.c:3329), the hard landing passes 4
 * (reloc_backend_source_shims.c:7681), and the owner reports grey/black. */
extern volatile u32 gNdsEffectImpactWaveMakeCount;
extern volatile u32 gNdsEffectImpactWaveMakeNullCount;
extern volatile s32 gNdsEffectImpactWaveLastIndex;
extern volatile u32 gNdsEffectImpactWaveLastGObjID;

/* The effect DObj tree walk (reloc_backend_renderer_dl.c). Declared and reset
 * here so they exist in EVERY build, not only the one that increments them:
 * -fdata-sections plus --gc-sections deletes a volatile counter with no reader,
 * and a probe that names an absent symbol loses its whole gdb run. NodeCount is
 * what separates "the walk emitted nothing" from "the walk never ran". */
extern volatile u32 gNdsRendererStageDObjNodeCount;
extern volatile u32 gNdsRendererStageDObjDepthOverrunCount;
extern volatile u32 gNdsRendererStageDObjSiblingOverrunCount;

/* Which NDS_OPENING_ROOM_DRAW_CALLBACK_* kinds reach the effect submit, and
 * which of them it refuses. Masks rather than last-values: several kinds arrive
 * per frame and the last one is not necessarily the refused one. */
extern volatile u32 gNdsEffectRendererCallbackKindMask;
extern volatile u32 gNdsEffectRendererRejectedKindMask;
/* OR of the effect root DObj->flags seen at the submit. Non-zero means the
 * DLHEAD0 drawable rule (flags == DOBJ_FLAG_NONE) rejects it. Measured 0x0. */
extern volatile u32 gNdsEffectRendererDObjFlagsMask;
/* Which DObj field carries the geometry: bit0 dl, bit1 dl_link, bit2 dv.
 * DLHEAD0 submits `dl`; only the *_DLLINKS kinds read `dl_link`. */
extern volatile u32 gNdsEffectRendererDObjFieldMask;

/* P2-2p8 native draw-list A/B word and evidence counters.  The first two
 * slots are the closed M1 meanings and stay stable for its same-ROM receipt;
 * later Phase-2 owners append new slots in source-order migration batches. */
/* 0: an effect drawn without its display proc. 1 was the damage slash, 2 and 3
 * Lakitu and Bronto Burt (baked effect roots since 2026-10-12); the numbers
 * stay so the dispatch counters keep their indices. */
#define NDS_NDL_KIND_EFFECT 0u
#define NDS_NDL_KIND_GR_YOSTER_CLOUD 4u
#define NDS_NDL_KIND_GR_TARUCANN     5u
#define NDS_NDL_KIND_WP_FIREBALL      6u
#define NDS_NDL_KIND_WP_BLASTER       7u
#define NDS_NDL_KIND_ITEM             8u
#define NDS_NDL_KIND_COUNT            9u
extern volatile u32 gNdsNdlDispatch[NDS_NDL_KIND_COUNT];
extern volatile u32 gNdsNdlFallback[NDS_NDL_KIND_COUNT];
extern volatile u32 gNdsNdlProcsSkipped;
extern volatile u32 gNdsNdlBindCount;
extern volatile u32 gNdsNdlNegativeBindCount;
s32 ndsRendererAdapterNdlDispatchEffect(void *camera_gobj,
                                        void *display_gobj,
                                        s32 link_id);
s32 ndsStageGCDrawAllLoopIsNdlEffect(void *display_gobj);
s32 ndsStageGCDrawAllLoopSubmitNdlEffect(void *camera_gobj,
                                         void *display_gobj);
s32 ndsStageGCDrawAllLoopIsNdlItem(void *display_gobj);
s32 ndsStageGCDrawAllLoopSubmitNdlItem(void *camera_gobj, void *display_gobj);
u32 ndsStageGCDrawAllLoopNdlGroundKind(void *display_gobj);
s32 ndsStageGCDrawAllLoopSubmitNdlGround(void *camera_gobj,
                                          void *display_gobj,
                                          u32 kind);
u32 ndsStageGCDrawAllLoopNdlWeaponKind(void *display_gobj);
s32 ndsStageGCDrawAllLoopSubmitNdlWeapon(void *camera_gobj,
                                          void *display_gobj,
                                          u32 kind);
sb32 ndsFoxBlasterIsNativeDisplayGObj(void *weapon_gobj);
void ndsStageGCDrawAllLoopRecordNdlEffectSubmit(
    u32 triangles, u32 texture_ready, u32 texture_reject);

#endif
