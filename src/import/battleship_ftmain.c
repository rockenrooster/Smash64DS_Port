/*
 * Whole BattleShip ft/ftmain.c import.
 *
 * Compatibility declarations live in include/. Keep gameplay behavior in the
 * original TU instead of extending the old DS-side ftMain seam copies.
 */
#include <PR/ultratypes.h>

typedef struct alSoundEffect {
    u8 filler_0x00[0x26];
    u16 sfx_id;
} alSoundEffect;

#include <ef/effect.h>
#include <ft/fighter.h>
#include <nds/nds_cold.h>
#include <nds/nds_ft_pose.h>
#include <nds/nds_ft_trail.h>
#include <gm/gmsound.h>
#include <nds/nds_reloc_assets.h>

void lbCommonAddFighterPartsFigatree(DObj *root_dobj, void *figatree,
                                     f32 anim_frame);
void gcSetAnimSpeed(GObj *gobj, f32 anim_speed);
void ftParamSetAnimLocks(FTStruct *fp);
void ftParamClearAnimLocks(FTStruct *fp);
void mpCommonUpdateFighterSlopeContour(GObj *fighter_gobj);
void func_80026738_27338(alSoundEffect *sfx);
alSoundEffect *lbCommonMakePositionFGM(u16 fgm, f32 pos);
void ndsDiagnosticsRecordImportedFTMainAnimEvents(GObj *fighter_gobj);
void ndsDiagnosticsRecordImportedFTMainSetStatus(GObj *fighter_gobj,
                                                 s32 status_id,
                                                 f32 frame_begin,
                                                 f32 anim_speed, u32 flags);
void ndsFTParamsInvalidateFlatWalkCacheForFighter(GObj *fighter_gobj);
void ndsFighterRendererInvalidateStatusCachesOnSetStatus(GObj *fighter_gobj);
sb32 ndsDiagnosticsHandleImportedFTMainSetStatusBefore(GObj *fighter_gobj,
                                                       s32 status_id,
                                                       f32 frame_begin,
                                                       f32 anim_speed,
                                                       u32 flags);
#ifndef DObjGetStruct
#define DObjGetStruct(gobj) ((DObj *)((gobj)->obj))
#endif

#ifdef lbRelocGetFileData
#undef lbRelocGetFileData
#endif
#define lbRelocGetFileData(type, file, offset) \
    ((type)((uintptr_t)(file) + (intptr_t)(offset)))

/* The setter has put the common joints back to their rest and binds the next
 * clip: the pose of the last one is owed to nobody. */
static void ndsSetterAddFigatree(DObj *root_dobj, void *figatree,
                                 f32 anim_frame)
{
    ndsFtPoseForgo(root_dobj->parent_gobj);
    lbCommonAddFighterPartsFigatree(root_dobj, figatree, anim_frame);
}

#if (defined(NDS_LAB_FOURCPU_SWEEP) && NDS_LAB_FOURCPU_SWEEP) && NDS_TICK_HUD
/* LAB: price the parts of a status change, in columns the SRC split leaves
 * unused without it. SHDT = the motion fetch and SPRM = the figatree install,
 * each only as called from the setter below; SCPU = the whole setter. MCAP =
 * the new clip's first play (anim keys + part transforms) and MPRO = the
 * setter's part/effect/hit-status resets, both only while a setter runs; these
 * two are the cumulative MISC counters, so MCAM reads low in these rows. */
#define NDS_LAB_STATUS_PRICE 1
extern u32 cpuGetTiming(void);
extern volatile u32 gNdsTickHudSrcHitDetectTicks;
extern volatile u32 gNdsTickHudSrcParamsTicks;
extern volatile u32 gNdsTickHudSrcComputerTicks;
extern volatile u32 gNdsMiscCaptureTicks;
extern volatile u32 gNdsMiscProcDisplayTicks;
static u32 sNdsLabStatusDepth;

#define NDS_LAB_TIMED_IN_SETTER(counter_, call_)                              \
    do                                                                         \
    {                                                                          \
        if (sNdsLabStatusDepth != 0u)                                          \
        {                                                                      \
            u32 nds_lab_start_ = cpuGetTiming();                               \
                                                                               \
            call_;                                                             \
            (counter_) += cpuGetTiming() - nds_lab_start_;                     \
        }                                                                      \
        else                                                                   \
        {                                                                      \
            call_;                                                             \
        }                                                                      \
    } while (0)

static void ndsLabTimedUpdateAnimKeys(GObj *fighter_gobj)
{
    NDS_LAB_TIMED_IN_SETTER(gNdsMiscCaptureTicks,
                            ftParamUpdateAnimKeys(fighter_gobj));
}

static void ndsLabTimedPartsTransform(DObj *joint)
{
    NDS_LAB_TIMED_IN_SETTER(gNdsMiscCaptureTicks,
                            ftParamsUpdateFighterPartsTransform(joint));
}

#define NDS_LAB_RESET_WRAP1(name_, type_)                                      \
    static void ndsLabTimed_##name_(type_ a)                                   \
    {                                                                          \
        NDS_LAB_TIMED_IN_SETTER(gNdsMiscProcDisplayTicks, name_(a));           \
    }
#define NDS_LAB_RESET_WRAP2(name_, type_, type2_)                              \
    static void ndsLabTimed_##name_(type_ a, type2_ b)                         \
    {                                                                          \
        NDS_LAB_TIMED_IN_SETTER(gNdsMiscProcDisplayTicks, name_(a, b));        \
    }
NDS_LAB_RESET_WRAP2(ftParamSetModelPartDetailAll, GObj *, u8)
NDS_LAB_RESET_WRAP1(ftParamClearAttackCollAll, GObj *)
NDS_LAB_RESET_WRAP1(ftParamResetModelPartAll, GObj *)
NDS_LAB_RESET_WRAP1(ftParamResetTexturePartAll, GObj *)
NDS_LAB_RESET_WRAP1(ftParamProcStopEffect, GObj *)
NDS_LAB_RESET_WRAP1(ftParamStopLoopSFX, FTStruct *)
NDS_LAB_RESET_WRAP1(ftParamResetStatUpdateColAnim, GObj *)
NDS_LAB_RESET_WRAP2(ftParamSetHitStatusPartAll, GObj *, s32)
NDS_LAB_RESET_WRAP2(ftParamSetHitStatusAll, GObj *, s32)
NDS_LAB_RESET_WRAP1(ftParamResetFighterDamageCollsAll, GObj *)
NDS_LAB_RESET_WRAP2(ftParamMoveDLLink, GObj *, u8)
#define ftParamUpdateAnimKeys ndsLabTimedUpdateAnimKeys
#define ftParamsUpdateFighterPartsTransform ndsLabTimedPartsTransform
#define ftParamSetModelPartDetailAll ndsLabTimed_ftParamSetModelPartDetailAll
#define ftParamClearAttackCollAll ndsLabTimed_ftParamClearAttackCollAll
#define ftParamResetModelPartAll ndsLabTimed_ftParamResetModelPartAll
#define ftParamResetTexturePartAll ndsLabTimed_ftParamResetTexturePartAll
#define ftParamProcStopEffect ndsLabTimed_ftParamProcStopEffect
#define ftParamStopLoopSFX ndsLabTimed_ftParamStopLoopSFX
#define ftParamResetStatUpdateColAnim ndsLabTimed_ftParamResetStatUpdateColAnim
#define ftParamSetHitStatusPartAll ndsLabTimed_ftParamSetHitStatusPartAll
#define ftParamSetHitStatusAll ndsLabTimed_ftParamSetHitStatusAll
#define ftParamResetFighterDamageCollsAll ndsLabTimed_ftParamResetFighterDamageCollsAll
#define ftParamMoveDLLink ndsLabTimed_ftParamMoveDLLink

static void *ndsLabTimedForceExtern(const void *file_id, void *heap)
{
    u32 start = cpuGetTiming();
    void *file = ndsRelocGetMotionClip(file_id, heap);

    gNdsTickHudSrcHitDetectTicks += cpuGetTiming() - start;
    return file;
}

static void ndsLabTimedAddFigatree(DObj *root_dobj, void *figatree,
                                   f32 anim_frame)
{
    u32 start = cpuGetTiming();

    ndsSetterAddFigatree(root_dobj, figatree, anim_frame);
    gNdsTickHudSrcParamsTicks += cpuGetTiming() - start;
}
#define lbRelocGetForceExternHeapFile ndsLabTimedForceExtern
#define lbCommonAddFighterPartsFigatree ndsLabTimedAddFigatree
#else
#define NDS_LAB_STATUS_PRICE 0
/* The setter binds the clip it asks for: it may take one still landing. */
#define lbRelocGetForceExternHeapFile ndsRelocGetMotionClip
#define lbCommonAddFighterPartsFigatree ndsSetterAddFigatree
#endif

#define ftMainCheckGetUpdateDamage battleship_ftMainCheckGetUpdateDamage
#define ftMainPlayHitSFX battleship_ftMainPlayHitSFX
#define ftMainUpdateDamageStatFighter battleship_ftMainUpdateDamageStatFighter
#define ftMainSetHitInteractStats battleship_ftMainSetHitInteractStats
#define ftMainSetHitRebound battleship_ftMainSetHitRebound
#define ftMainUpdateAttackStatFighter battleship_ftMainUpdateAttackStatFighter
#define ftMainUpdateShieldStatFighter battleship_ftMainUpdateShieldStatFighter
#define ftMainUpdateCatchStatFighter battleship_ftMainUpdateCatchStatFighter
#if NDS_P5
/* P5: Remix's track_hit_object_ (Hazards.asm, patch at 0x800E3F14) heads
 * this function: the definition (its first argument's first token is the
 * type) becomes the base, and the TU's call and the runtime's go through
 * battleship_ftMainProcessHitCollisionStatsMain, defined after the source. */
#define ftMainProcessHitCollisionStatsMain(a_) NDS_P5_HIT_STATS_##a_)
#define NDS_P5_HIT_STATS_GObj ndsP5BaseFTMainProcessHitCollisionStatsMain(GObj
#define NDS_P5_HIT_STATS_fighter_gobj \
    battleship_ftMainProcessHitCollisionStatsMain(fighter_gobj
void battleship_ftMainProcessHitCollisionStatsMain(GObj *fighter_gobj);
#else
#define ftMainProcessHitCollisionStatsMain battleship_ftMainProcessHitCollisionStatsMain
#endif
#if NDS_P5
/* P5: Remix's get_struct_ (Surface.asm, patch at 0x800E5C74) looks for its bounce
 * floor where the source looks up what a floor does to a fighter. The definition
 * (its first argument's first token is the type) becomes the base, and the call
 * in ftMainSearchGroundHit goes through ndsP5GetGroundHitObstacle, below the
 * include. */
static sb32 ndsP5GetGroundHitObstacle(FTStruct *fp, GRAttackColl **p_gr_attack_coll);
#define ftMainGetGroundHitObstacle(a_, b_) NDS_P5_GROUND_HIT_##a_, b_)
#define NDS_P5_GROUND_HIT_FTStruct ndsP5BaseFTMainGetGroundHitObstacle(FTStruct
#define NDS_P5_GROUND_HIT_fp ndsP5GetGroundHitObstacle(fp
#endif
#define ftMainCheckAddGroundObstacle battleship_ftMainCheckAddGroundObstacle
#define ftMainClearGroundObstacle battleship_ftMainClearGroundObstacle
#define ftMainSetHitHazard battleship_ftMainSetHitHazard
#define ftMainSearchHitHazard battleship_ftMainSearchHitHazard
#define ftMainSearchHitFighter battleship_ftMainSearchHitFighter
#define ftMainSearchFighterCatch battleship_ftMainSearchFighterCatch
#define ftMainProcSearchCatch battleship_ftMainProcSearchCatch
#define ftMainSearchHitItem battleship_ftMainSearchHitItem
/* P4: Remix's override_reflectability_ (Reflect.asm) lets a custom absorber
 * take weapons the source never reflects. The definition (first argument's
 * type) keeps the source body; the hit search's call goes through
 * ndsP4SearchHitWeapon below the include. */
/* Out of line: the hit search that calls it is ITCM code (nds_hot_text.ld). */
static void ndsP4SearchHitWeapon(GObj *fighter_gobj) __attribute__((noinline));
#define ftMainSearchHitWeapon(g_) NDS_P4_SEARCH_WEAPON_##g_)
#define NDS_P4_SEARCH_WEAPON_GObj battleship_ftMainSearchHitWeapon(GObj
#define NDS_P4_SEARCH_WEAPON_fighter_gobj ndsP4SearchHitWeapon(fighter_gobj
#define ftMainSearchGroundHit battleship_ftMainSearchGroundHit
#define ftMainProcSearchHitAll battleship_ftMainProcSearchHitAll
/* P4 wraps the source proc (Remix sword trails, below the include). */
#define ftMainProcParams ndsBaseFTMainProcParams
#define ftMainRunUpdateColAnim battleship_ftMainRunUpdateColAnim
#define ftMainPlayAnimEventsAll battleship_ftMainPlayAnimEventsAll
#define ftMainSetStatus battleship_ftMainSetStatus
/* Cycle 92 SGCO split. The last three of the six per-fighter procs registered
 * at decomp ft/ftmanager.c:858-863; the other three are renamed above. Each has
 * exactly ONE call site -- that gcAddGObjProcess registration, in a different TU
 * that never sees these renames -- so the registration binds the port wrapper in
 * src/port/reloc_backend_diagnostic_recorders.c and the bracket measures every
 * invocation. linker/nds_hot_text.ld carries the matching ITCM pins under these
 * new names, edited in place so the hot list keeps its order. */
#define ftMainProcUpdateInterrupt battleship_ftMainProcUpdateInterrupt
#define ftMainProcPhysicsMapDefault battleship_ftMainProcPhysicsMapDefault
#define ftMainProcPhysicsMapCapture battleship_ftMainProcPhysicsMapCapture
/* P4: Remix's custom motion commands (first byte 0xD0+, src/Command.asm) are
 * executed where Remix executes them -- at the event-kind read of each motion
 * loop (load_command_ / load_command_2_). In this TU every read of a command
 * word goes through ftMotionEventCast with FTMotionEventDefault or
 * FTMotionEventMakeEffect1; every other cast reads an operand word, which may
 * legitimately begin with 0xD0+ and must stay a plain cast. The two
 * fast-forward loops are the only enclosing functions whose names are 32 and
 * 38 bytes long, which is how the cursor knows to use Remix's second table. */
#include <nds/nds_p4.h>
#undef ftMotionEventCast
#define ftMotionEventCast(event, type) NDS_P4_EVCAST_##type(event, type)
#define NDS_P4_EVCAST_CURSOR(event, type)                                    \
    ((type *)ndsP4MotionEventCursor(fighter_gobj, (event),                  \
                                    (sizeof(__func__) == 32u) ||            \
                                    (sizeof(__func__) == 38u)))
#define NDS_P4_EVCAST_PLAIN(event, type) ((type *)(event)->p_script)
#define NDS_P4_EVCAST_FTMotionEventDefault NDS_P4_EVCAST_CURSOR
#define NDS_P4_EVCAST_FTMotionEventMakeEffect1 NDS_P4_EVCAST_CURSOR
#define NDS_P4_EVCAST_FTMotionEventGoto2 NDS_P4_EVCAST_PLAIN
/* Remix clears a hitbox's direction and sound overrides when the source
 * makes it (create_hitbox_): every read of the make-hitbox event is in
 * ftMainParseMotionEvent's handler, where fp is the maker. */
#define NDS_P4_EVCAST_FTMotionEventMakeAttack1(event, type) \
    ((type *)ndsP4MakeAttackCursor(fp, (event)))
#define NDS_P4_EVCAST_FTMotionEventMakeAttack2 NDS_P4_EVCAST_PLAIN
#define NDS_P4_EVCAST_FTMotionEventMakeAttack3 NDS_P4_EVCAST_PLAIN
#define NDS_P4_EVCAST_FTMotionEventMakeAttack4 NDS_P4_EVCAST_PLAIN
#define NDS_P4_EVCAST_FTMotionEventMakeAttack5 NDS_P4_EVCAST_PLAIN
#define NDS_P4_EVCAST_FTMotionEventMakeEffect2 NDS_P4_EVCAST_PLAIN
#define NDS_P4_EVCAST_FTMotionEventMakeEffect3 NDS_P4_EVCAST_PLAIN
#define NDS_P4_EVCAST_FTMotionEventMakeEffect4 NDS_P4_EVCAST_PLAIN
#define NDS_P4_EVCAST_FTMotionEventMakeRumble NDS_P4_EVCAST_PLAIN
#define NDS_P4_EVCAST_FTMotionEventParallel2 NDS_P4_EVCAST_PLAIN
#define NDS_P4_EVCAST_FTMotionEventSetAfterImage NDS_P4_EVCAST_PLAIN
#define NDS_P4_EVCAST_FTMotionEventSetAttackCollDamage NDS_P4_EVCAST_PLAIN
#define NDS_P4_EVCAST_FTMotionEventSetAttackCollSize NDS_P4_EVCAST_PLAIN
#define NDS_P4_EVCAST_FTMotionEventSetAttackCollSound NDS_P4_EVCAST_PLAIN
#define NDS_P4_EVCAST_FTMotionEventSetAttackOffset1 NDS_P4_EVCAST_PLAIN
#define NDS_P4_EVCAST_FTMotionEventSetAttackOffset2 NDS_P4_EVCAST_PLAIN
#define NDS_P4_EVCAST_FTMotionEventSetColAnimID NDS_P4_EVCAST_PLAIN
#define NDS_P4_EVCAST_FTMotionEventSetDamageCollPartID1 NDS_P4_EVCAST_PLAIN
#define NDS_P4_EVCAST_FTMotionEventSetDamageCollPartID2 NDS_P4_EVCAST_PLAIN
#define NDS_P4_EVCAST_FTMotionEventSetDamageCollPartID3 NDS_P4_EVCAST_PLAIN
#define NDS_P4_EVCAST_FTMotionEventSetDamageCollPartID4 NDS_P4_EVCAST_PLAIN
#define NDS_P4_EVCAST_FTMotionEventSetDamageThrown2 NDS_P4_EVCAST_PLAIN
#define NDS_P4_EVCAST_FTMotionEventSetHitStatusPartID NDS_P4_EVCAST_PLAIN
#define NDS_P4_EVCAST_FTMotionEventSetModelPartID NDS_P4_EVCAST_PLAIN
#define NDS_P4_EVCAST_FTMotionEventSetTexturePartID NDS_P4_EVCAST_PLAIN
#define NDS_P4_EVCAST_FTMotionEventSetThrow2 NDS_P4_EVCAST_PLAIN
#define NDS_P4_EVCAST_FTMotionEventSubroutine2 NDS_P4_EVCAST_PLAIN
/* P4 S14: the source's per-kind special status table, renamed so the
 * wrapper below can lend a P4 fighter's row its content's table for one
 * ftMainSetStatus call. ftMainSetStatus is its only reader. */
#define dFTMainSpecialStatusDescs gNdsFTMainSpecialStatusDescsView
/* P4 S4: Remix's hitbox overrides (Command.asm 0xD2, 0xD8). This TU's only
 * hit sound is ftMainPlayHitSFX's (fp the attacker), and every
 * ftParamUpdate1PGameDamageStats call follows the victim's damage_lr in
 * ftMainProcessHitCollisionStatsMain, with that hit's hitlog in scope. */
#define lbCommonMakePositionFGM(fgm_id, pos_x) \
    ndsP4MakeHitPositionFGM(fp, attack_coll, (fgm_id), (pos_x))
#define ftParamUpdate1PGameDamageStats(fp_, player_, class_, kind_, flags_, \
                                       count_) \
    ndsP4UpdateHitDamageStats(hitlog, (fp_), (player_), (class_), (kind_), \
                              (flags_), (count_))
/* A content's damage scale (NDSP4Fighter damage_scale; Ike's 1.5x): this TU's
 * two staled-damage calls, MakeAttackColl's and SetAttackCollDamage's, both
 * with the maker in fp (ft/fighter.h declared it above). */
#if NDS_MMARIO
/* VS Metal Mario's smash armour ends with the first hit made
 * (battleship_ftmanager.c ndsP7MMarioVsAttackMade). */
void ndsP7MMarioVsAttackMade(FTStruct *fp);
#define ftParamGetStaledDamage(player_, damage_, attack_id_, count_) \
    (ndsP7MMarioVsAttackMade(fp), \
     ndsP4StaledDamage(fp, (player_), (damage_), (attack_id_), (count_)))
#else
#define ftParamGetStaledDamage(player_, damage_, attack_id_, count_) \
    ndsP4StaledDamage(fp, (player_), (damage_), (attack_id_), (count_))
#endif
/* P4: Remix's per-frame hooks after the map proc (Bowser's flame recharge,
 * bowser.asm bowser_nsp_recharge) run where ftMainProcPhysicsMap updates the
 * part transforms, its one call in this TU. */
#define ftParamsUpdateFighterPartsTransformAll(topn_) \
    (ndsP4AfterProcMap(fighter_gobj), ftParamsUpdateFighterPartsTransformAll(topn_))
/* P4 S5: Remix hooks ftMainSetHitInteractStats's head (Wario.asm
 * body_slam_recoil_). The source defines the function and calls it in this
 * TU, so the name is told apart by its first argument's first token: the
 * definition's (and a prototype's) is the type, the calls' are the attacker
 * variables named here, and those go through the hook first. A call site
 * with any other first argument does not compile. */
void battleship_ftMainSetHitInteractStats(FTStruct *fp, u32 attack_group_id,
                                          GObj *victim_gobj, s32 attack_type,
                                          u32 victim_group_id,
                                          sb32 ignore_damage_or_hit);
static inline void ndsP4FTMainSetHitInteractStats(FTStruct *fp, u32 attack_group_id,
                                                  GObj *victim_gobj, s32 attack_type,
                                                  u32 victim_group_id,
                                                  sb32 ignore_damage_or_hit)
{
    ndsP4OnHitInteract(fp, attack_type);
    battleship_ftMainSetHitInteractStats(fp, attack_group_id, victim_gobj, attack_type,
                                         victim_group_id, ignore_damage_or_hit);
}
#undef ftMainSetHitInteractStats
#define ftMainSetHitInteractStats(fp_, ...) NDS_P4_HIT_INTERACT_##fp_, __VA_ARGS__)
#define NDS_P4_HIT_INTERACT_FTStruct battleship_ftMainSetHitInteractStats(FTStruct
#define NDS_P4_HIT_INTERACT_fp ndsP4FTMainSetHitInteractStats(fp
#define NDS_P4_HIT_INTERACT_this_fp ndsP4FTMainSetHitInteractStats(this_fp
#define NDS_P4_HIT_INTERACT_other_fp ndsP4FTMainSetHitInteractStats(other_fp
#define NDS_P4_HIT_INTERACT_attacker_fp ndsP4FTMainSetHitInteractStats(attacker_fp
/* P4: Remix's Size.asm copies the attributes' collision box into the
 * fighter at ftMainProcPhysicsMap's head (ndsP4BeforePhysicsMap); the
 * definition and its two calls are told apart the same way. */
#define ftMainProcPhysicsMap(g_) NDS_P4_PHYSICS_MAP_##g_)
#define NDS_P4_PHYSICS_MAP_GObj ftMainProcPhysicsMap(GObj
#define NDS_P4_PHYSICS_MAP_fighter_gobj \
    ndsP4BeforePhysicsMap(fighter_gobj), ftMainProcPhysicsMap(fighter_gobj
/* The hit searches first ask whether the attack's verdict on this hurtbox is
 * in already. (The two headers first: they declare what is renamed below.) */
#include <it/item.h>
#include <wp/weapon.h>
#include <nds/nds_hurtbox_pair.h>
static inline sb32 ndsHbSearchDamageCollide(FTAttackColl *attack_coll,
                                            FTDamageColl *damage_coll)
{
    return (ndsHbPairMisses(&attack_coll->pos_curr, damage_coll) != FALSE) ?
        FALSE :
        gmCollisionCheckFighterAttackDamageCollide(attack_coll, damage_coll);
}
#define gmCollisionCheckWeaponAttackFighterDamageCollide(coll_, id_, damage_) \
    ((ndsHbPairMisses(&(coll_)->attack_pos[id_].pos_curr, (damage_)) !=      \
      FALSE) ? FALSE :                                                       \
        gmCollisionCheckWeaponAttackFighterDamageCollide((coll_), (id_),     \
                                                         (damage_)))
#define gmCollisionCheckItemAttackFighterDamageCollide(coll_, id_, damage_)   \
    ((ndsHbPairMisses(&(coll_)->attack_pos[id_].pos_curr, (damage_)) !=      \
      FALSE) ? FALSE :                                                       \
        gmCollisionCheckItemAttackFighterDamageCollide((coll_), (id_),       \
                                                       (damage_)))
/* P4: Remix's force_grab_immunity_ (Hitbox.asm) answers the grab search's
 * hurtbox test, the call whose attack is `attack_coll`; the hit search's is
 * `other_attack_coll`, and any prototype stays the source's. */
#define gmCollisionCheckFighterAttackDamageCollide(a_, ...) \
    NDS_P4_DAMAGE_COLLIDE_##a_, __VA_ARGS__)
#define NDS_P4_DAMAGE_COLLIDE_FTAttackColl \
    gmCollisionCheckFighterAttackDamageCollide(FTAttackColl
#define NDS_P4_DAMAGE_COLLIDE_other_attack_coll \
    ndsHbSearchDamageCollide(other_attack_coll
#define NDS_P4_DAMAGE_COLLIDE_attack_coll ndsP4CatchDamageCollide(other_fp, attack_coll
/* P4: EXTRA's static parts stay put through the hidden-part loop
 * (ndsP4UpdateHiddenPartID); the definitions and prototypes keep their names
 * (first token `FTStruct`), the loop's calls (`fp`) take the wrappers. */
#define ftMainUpdateHiddenPartID(first, ...) NDS_P4_HIDDEN_UPDATE_##first, __VA_ARGS__)
#define NDS_P4_HIDDEN_UPDATE_FTStruct ftMainUpdateHiddenPartID(FTStruct
#define NDS_P4_HIDDEN_UPDATE_fp ndsP4UpdateHiddenPartID(fp
#define ftMainEjectHiddenPartID(first, ...) NDS_P4_HIDDEN_EJECT_##first, __VA_ARGS__)
#define NDS_P4_HIDDEN_EJECT_FTStruct ftMainEjectHiddenPartID(FTStruct
#define NDS_P4_HIDDEN_EJECT_fp ndsP4EjectHiddenPartID(fp
/* P4: Ness's absorb routine is the content's when it has one
 * (ndsP4ProcAbsorb), and an absorbed shot heals a content its own amount.
 * ftMainUpdateAbsorbStatWeapon's definition and its one call differ in their
 * first argument's first token (`WPStruct`, `wp`). */
#include <wp/weapon.h>
#define ftNessSpecialLwProcAbsorb(gobj_) ndsP4ProcAbsorb(gobj_)
#define ftMainUpdateAbsorbStatWeapon(first, ...) NDS_P4_ABSORB_##first, __VA_ARGS__)
#define NDS_P4_ABSORB_WPStruct ndsBaseFTMainUpdateAbsorbStatWeapon(WPStruct
#define NDS_P4_ABSORB_wp ndsP4FTMainUpdateAbsorbStatWeapon(wp
void ndsP4FTMainUpdateAbsorbStatWeapon(WPStruct *wp, WPAttackColl *wp_attack_coll,
                                       FTStruct *fp, GObj *fighter_gobj);
/* P6: a content's hitboxes in its plane (NDSP4Overrides.planar_hits).
 * ftMainProcPhysicsMap's two calls, the only ones in this TU, place the
 * attack collisions, its attacker in `fp`; ft/fighter.h declared the source
 * function above. */
#define gmCollisionGetFighterPartsWorldPosition(joint_, pos_) \
    ndsP4AttackCollWorldPosition(fp, (joint_), (pos_))
/* The source's own accessor (ft/fighter.h). The port's function of that name
 * also answers for GObjs that hold no fighter, and none gets here; it was
 * called ~150 times a tick from this file and ftcomputer.c, four fighters. */
#define ftGetStruct(fighter_gobj) ((FTStruct *)(fighter_gobj)->user_data.p)
/* P4: a fighter's hit of Remix's damage type 7 makes the dark cross alone
 * (Damage.asm create_shadow_gfx_), by the fire's maker. The source's switch
 * knows no such type, and what it makes of a plain hit is asked for there and
 * nowhere else in this TU, with the hit in `hitlog`. */
#include <ef/effect.h>
#include <nds/nds_effects.h>
#define NDS_P4_SHADOW_ELEMENT 7
#define NDS_P4_SHADOW_EFFECT 0x6C
static LBParticle *ndsP4DarkCrossMakeEffect(Vec3f *pos, s32 damage)
{
    LBParticle *pc;

    (void)ndsParticleP4EffectBegin(NDS_P4_SHADOW_EFFECT);
    pc = efManagerDamageFireMakeEffect(pos, damage);
    ndsParticleP4EffectEnd();
    return pc;
}
#define NDS_P4_SHADOW_HIT                                                    \
    ((hitlog->attacker_object_class == nFTHitLogObjectFighter) &&            \
     (((const FTAttackColl *)hitlog->attack_coll)->element ==                \
      NDS_P4_SHADOW_ELEMENT))
#define efManagerDamageNormalLightMakeEffect(pos_, player_, size_, static_)  \
    (NDS_P4_SHADOW_HIT ? ndsP4DarkCrossMakeEffect((pos_), (size_)) :         \
     (efManagerDamageNormalLightMakeEffect)((pos_), (player_), (size_),      \
                                            (static_)))
#define efManagerDamageNormalHeavyMakeEffect(pos_, player_, size_)           \
    (NDS_P4_SHADOW_HIT ? ndsP4DarkCrossMakeEffect((pos_), (size_)) :         \
     (efManagerDamageNormalHeavyMakeEffect)((pos_), (player_), (size_)))
#define efManagerDamageSpawnOrbsRandomMakeEffect(pos_)                       \
    (NDS_P4_SHADOW_HIT ? (void)0 :                                           \
     (void)(efManagerDamageSpawnOrbsRandomMakeEffect)(pos_))
#define efManagerDamageSpawnSparksRandomMakeEffect(pos_, lr_)                \
    (NDS_P4_SHADOW_HIT ? (void)0 :                                           \
     (void)(efManagerDamageSpawnSparksRandomMakeEffect)((pos_), (lr_)))
#define efManagerDamageSpawnMDustRandomMakeEffect(pos_, lr_)                 \
    (NDS_P4_SHADOW_HIT ? (void)0 :                                           \
     (void)(efManagerDamageSpawnMDustRandomMakeEffect)((pos_), (lr_)))
/* ftMainProcParams' last step, the sword trails: the one use of either here. */
#define func_ovl2_800EDBA4 ndsFtTrailWalk
#define func_ovl0_800C9A38 ndsFtTrailMatrix

#include "../../decomp/BattleShip-main/decomp/src/ft/ftmain.c"

#undef func_ovl2_800EDBA4
#undef func_ovl0_800C9A38
#undef efManagerDamageNormalLightMakeEffect
#undef efManagerDamageNormalHeavyMakeEffect
#undef efManagerDamageSpawnOrbsRandomMakeEffect
#undef efManagerDamageSpawnSparksRandomMakeEffect
#undef efManagerDamageSpawnMDustRandomMakeEffect
#undef gmCollisionGetFighterPartsWorldPosition
#if NDS_P5
#undef ftMainProcessHitCollisionStatsMain
#undef NDS_P5_HIT_STATS_GObj
#undef NDS_P5_HIT_STATS_fighter_gobj
void ndsP5TrackHitObject(u32 player, GObj *attacker_gobj);

/* Remix track_hit_object_: the first hit log's attacker, per port (read by
 * Bowser's Stadium's bomb hitstun, src/port/nds_p5_stages.c). */
void battleship_ftMainProcessHitCollisionStatsMain(GObj *fighter_gobj)
{
    ndsP5TrackHitObject(ftGetStruct(fighter_gobj)->player,
                        sFTMainHitLogs[0].attacker_gobj);
    ndsP5BaseFTMainProcessHitCollisionStatsMain(fighter_gobj);
}

#undef ftMainGetGroundHitObstacle
#undef NDS_P5_GROUND_HIT_FTStruct
#undef NDS_P5_GROUND_HIT_fp

/* The metal jump boxes on Crash's two bonus boards, the only ones of the added
 * boards with a floor the source does not know (Surface.asm add_surface(bounce)). */
#define NDS_P5_FLOOR_BOUNCE 0x24u
#define NDS_P5_BOUNCE_VEL_Y 130.0F   /* BOUNCE_Y_VELOCITY 0x4302 */
#define NDS_P5_BOUNCE_FGM 0x5C2      /* sounds/misc/crate_bounce */

static void ndsP5FloorBounce(FTStruct *fp);

static sb32 ndsP5GetGroundHitObstacle(FTStruct *fp, GRAttackColl **p_gr_attack_coll)
{
    if (((fp->coll_data.floor_flags & MAP_VERTEX_MAT_MASK) == NDS_P5_FLOOR_BOUNCE) &&
        (fp->damagefloor_wait == 0) && (fp->ga == nMPKineticsGround) &&
        (fp->coll_data.floor_line_id != -1) && (fp->coll_data.floor_line_id != -2))
    {
        ndsP5FloorBounce(fp);
        return FALSE;
    }
    return ndsP5BaseFTMainGetGroundHitObstacle(fp, p_gr_attack_coll);
}
#endif
#undef ftNessSpecialLwProcAbsorb
#undef ftMainUpdateAbsorbStatWeapon
#undef ftMainUpdateHiddenPartID
#undef NDS_P4_HIDDEN_UPDATE_FTStruct
#undef NDS_P4_HIDDEN_UPDATE_fp
#undef ftMainEjectHiddenPartID
#undef NDS_P4_HIDDEN_EJECT_FTStruct
#undef NDS_P4_HIDDEN_EJECT_fp

void ndsP4UpdateHiddenPartID(FTStruct *fp, s32 hiddenpart_id)
{
    if (ndsP4StaticPart(fp, fp->attr->hiddenparts[hiddenpart_id].root_joint_id) == FALSE)
    {
        ftMainUpdateHiddenPartID(fp, hiddenpart_id);
    }
}

void ndsP4EjectHiddenPartID(FTStruct *fp, s32 hiddenpart_id)
{
    if (ndsP4StaticPart(fp, fp->attr->hiddenparts[hiddenpart_id].root_joint_id) == FALSE)
    {
        ftMainEjectHiddenPartID(fp, hiddenpart_id);
    }
}

/* ftMainUpdateAbsorbStatWeapon with the content's heal (absorb_heal). */
void ndsP4FTMainUpdateAbsorbStatWeapon(WPStruct *wp, WPAttackColl *wp_attack_coll,
                                       FTStruct *fp, GObj *fighter_gobj)
{
    const NDSP4Overrides *o = ndsP4Overrides(fp);
    s32 damage;

    if ((o == NULL) || (o->absorb_heal == NULL))
    {
        ndsBaseFTMainUpdateAbsorbStatWeapon(wp, wp_attack_coll, fp, fighter_gobj);
        return;
    }
    damage = wpMainGetStaledDamage(wp);

    wpProcessUpdateHitInteractStats(wp, wp_attack_coll, fighter_gobj, nGMHitTypeAbsorb, 0);

    wp->absorb_gobj = fighter_gobj;

    fp->absorb_lr = (DObjGetStruct(fighter_gobj)->translate.vec.f.x <
                     DObjGetStruct(wp->weapon_gobj)->translate.vec.f.x) ? +1 : -1;

    if (!(wp_attack_coll->can_not_heal))
    {
        fp->percent_damage -= o->absorb_heal(fp, damage);

        if (fp->percent_damage < 0)
        {
            fp->percent_damage = 0;
        }
        gSCManagerBattleState->players[fp->player].stock_damage_all = fp->percent_damage;
    }
}
#undef lbCommonMakePositionFGM
#undef ftParamUpdate1PGameDamageStats
#undef ftParamGetStaledDamage
#undef NDS_P4_HIT_INTERACT_FTStruct
#undef NDS_P4_HIT_INTERACT_fp
#undef NDS_P4_HIT_INTERACT_this_fp
#undef NDS_P4_HIT_INTERACT_other_fp
#undef NDS_P4_HIT_INTERACT_attacker_fp
#undef ftMainProcPhysicsMap
#undef NDS_P4_PHYSICS_MAP_GObj
#undef NDS_P4_PHYSICS_MAP_fighter_gobj
#undef gmCollisionCheckFighterAttackDamageCollide
#undef gmCollisionCheckWeaponAttackFighterDamageCollide
#undef gmCollisionCheckItemAttackFighterDamageCollide
#undef NDS_P4_DAMAGE_COLLIDE_FTAttackColl
#undef NDS_P4_DAMAGE_COLLIDE_other_attack_coll
#undef NDS_P4_DAMAGE_COLLIDE_attack_coll
#undef NDS_P4_SEARCH_WEAPON_GObj
#undef NDS_P4_SEARCH_WEAPON_fighter_gobj
#undef ftParamsUpdateFighterPartsTransformAll
#undef ftMotionEventCast
#define ftMotionEventCast(event, type) ((type *)(event)->p_script)
#undef dFTMainSpecialStatusDescs
#undef ftMainCheckGetUpdateDamage
#undef ftMainPlayHitSFX
#undef ftMainUpdateDamageStatFighter
#undef ftMainSetHitInteractStats
#undef ftMainSetHitRebound
#undef ftMainUpdateAttackStatFighter
#undef ftMainUpdateShieldStatFighter
#undef ftMainUpdateCatchStatFighter
#undef ftMainProcessHitCollisionStatsMain
#undef ftMainCheckAddGroundObstacle
#undef ftMainClearGroundObstacle
#undef ftMainSetHitHazard
#undef ftMainSearchHitHazard
#undef ftMainSearchHitFighter
#undef ftMainSearchFighterCatch
#undef ftMainProcSearchCatch
#undef ftMainSearchHitItem
#undef ftMainSearchHitWeapon
#undef ftMainSearchGroundHit
#undef ftMainProcSearchHitAll
#undef ftMainProcParams
#undef ftMainRunUpdateColAnim
#undef ftMainPlayAnimEventsAll
#undef ftMainSetStatus
#undef ftParamCheckSetFighterColAnimID
#undef ftMainProcUpdateInterrupt
#undef ftMainProcPhysicsMapDefault
#undef ftMainProcPhysicsMapCapture
#undef lbRelocGetForceExternHeapFile
#undef lbCommonAddFighterPartsFigatree
#if NDS_LAB_STATUS_PRICE
#undef ftParamUpdateAnimKeys
#undef ftParamsUpdateFighterPartsTransform
#undef ftParamSetModelPartDetailAll
#undef ftParamClearAttackCollAll
#undef ftParamResetModelPartAll
#undef ftParamResetTexturePartAll
#undef ftParamProcStopEffect
#undef ftParamStopLoopSFX
#undef ftParamResetStatUpdateColAnim
#undef ftParamSetHitStatusPartAll
#undef ftParamSetHitStatusAll
#undef ftParamResetFighterDamageCollsAll
#undef ftParamMoveDLLink
#endif

/* Remix SwordTrail.asm: SET AFTERIMAGE with is_itemswing >= 2 picks a Remix
 * trail row. The source's afterimage switch, the last statement of
 * ftMainProcParams, has cases for the vanilla 0 and 1 only; Remix's
 * initial_setup_ sends a row matching the fighter through the Link-sword
 * step on the row's joint and axis. Same gate: no hitlag when the proc
 * began, drawstatus not -1. */
static sb32 ndsP4CustomReflectKind(const FTStruct *fp)
{
    return (((fp->nds_p4_content | fp->nds_p4_kirby_copy) != 0u) && (fp->special_coll != NULL) &&
            ((fp->special_coll->kind & 0xFFFF) == NDS_P4_SPECIAL_COLL_CUSTOM)) ? TRUE : FALSE;
}

/* Remix's override_reflectability_ (Reflect.asm): a custom absorber also
 * takes Samus's bomb and Pikachu's thunder, which the source never
 * reflects, so for its search they read reflectable. The clash test ahead
 * of the reflect test reads the same flag; an absorbing inhale has no
 * attack of its own to clash with. */
static void ndsP4SearchHitWeapon(GObj *fighter_gobj)
{
    FTStruct *fp = ftGetStruct(fighter_gobj);
    WPAttackColl *forced[WEAPON_ALLOC_MAX];
    GObj *weapon_gobj;
    s32 count = 0;
    s32 i;

    if ((fp->is_reflect) && (ndsP4CustomReflectKind(fp) != FALSE))
    {
        for (weapon_gobj = gGCCommonLinks[nGCCommonLinkIDWeapon]; weapon_gobj != NULL;
             weapon_gobj = weapon_gobj->link_next)
        {
            WPStruct *wp = wpGetStruct(weapon_gobj);

            if (((wp->kind == nWPKindSamusBomb) || (wp->kind == nWPKindThunderHead) ||
                 (wp->kind == nWPKindThunderTrail)) &&
                !(wp->attack_coll.can_reflect) && (count < WEAPON_ALLOC_MAX))
            {
                wp->attack_coll.can_reflect = TRUE;
                forced[count++] = &wp->attack_coll;
            }
        }
    }
    battleship_ftMainSearchHitWeapon(fighter_gobj);

    for (i = 0; i < count; i++)
    {
        forced[i]->can_reflect = FALSE;
    }
}

void battleship_ftMainProcParams(GObj *fighter_gobj)
{
    FTStruct *fp = ftGetStruct(fighter_gobj);
    u32 hitlag_tics = fp->hitlag_tics;
    /* Remix's extend_reflect_types: the reflect switch's default, a custom
     * special_coll, runs its custom routine (Dedede's absorb_initial_). The
     * branch is decided on the fields the source's chain reads before it
     * clears them; the routine runs after the source's tail, which only
     * clears the hit fields and steps sword afterimages. */
    sb32 is_custom_reflect = ((fp->damage_knockback == 0.0F) && (fp->shield_damage == 0) &&
                              (fp->attack_shield_push == 0) && (fp->attack_damage == 0) &&
                              (fp->reflect_damage == 0) && (fp->reflect_lr != 0) &&
                              (ndsP4CustomReflectKind(fp) != FALSE)) ? TRUE : FALSE;

    ndsBaseFTMainProcParams(fighter_gobj);
    if (is_custom_reflect != FALSE)
    {
        ndsP4OnCustomReflect(fighter_gobj);
    }
    if ((hitlag_tics == 0u) && (fp->afterimage.drawstatus != -1) &&
        (fp->afterimage.is_itemswing >= 2))
    {
        ndsP4UpdateSwordTrail(fp);
    }
}

/* Remix's define_character gives a fighter its own action array: the
 * parent's, with the statuses it changes and appends. The source reads the
 * special statuses (0xDC on) from the view's fkind row, which a P4 fighter
 * shares with its parent, so for one ftMainSetStatus call the row holds the
 * fighter's table -- its content's, or the source table when an original
 * fighter's status is set inside a P4 fighter's call -- and is put back
 * after. Outside the setter the view is the source table; the first call
 * keeps a copy of it, which is what an inherited slot reads. */
static FTStatusDesc *sNdsFTMainSourceSpecialStatusDescs[
    ARRAY_COUNT(gNdsFTMainSpecialStatusDescsView)];
static sb32 sNdsFTMainSourceSpecialStatusKept;

static FTStatusDesc **ndsFTMainLendSpecialStatusDescs(FTStruct *fp,
                                                      FTStatusDesc **saved)
{
    FTStatusDesc **row;
    FTStatusDesc *table;
    u32 i;

    if (sNdsFTMainSourceSpecialStatusKept == FALSE)
    {
        for (i = 0u; i < ARRAY_COUNT(gNdsFTMainSpecialStatusDescsView); i++)
        {
            sNdsFTMainSourceSpecialStatusDescs[i] =
                gNdsFTMainSpecialStatusDescsView[i];
        }
        sNdsFTMainSourceSpecialStatusKept = TRUE;
    }
    if ((u32)fp->fkind >= ARRAY_COUNT(gNdsFTMainSpecialStatusDescsView))
    {
        return NULL;
    }
    row = &gNdsFTMainSpecialStatusDescsView[fp->fkind];
    table = ndsP4SpecialStatusDescs(fp,
                                    sNdsFTMainSourceSpecialStatusDescs[fp->fkind]);
    if (table == NULL)
    {
        table = sNdsFTMainSourceSpecialStatusDescs[fp->fkind];
    }
    if (*row == table)
    {
        return NULL;
    }
    *saved = *row;
    *row = table;
    return row;
}

void ftMainPlayAnimEventsAll(GObj *fighter_gobj)
{
    battleship_ftMainPlayAnimEventsAll(fighter_gobj);
#if NDS_SHIP_TELEMETRY
    ndsDiagnosticsRecordImportedFTMainAnimEvents(fighter_gobj);
#endif
}


/* See the flattened-walk block in ftMainSetStatus below. */
__attribute__((used)) volatile u32 gNdsFtStatusFlatKept;
/* The renderer half of the same test (2026-10-02). */
__attribute__((used)) volatile u32 gNdsFtStatusRenderKept;

#if NDS_MMARIO
sb32 ndsP7MMarioVsFighter(const FTStruct *fp);
f32 ndsP7MMarioVsAnimSpeed(s32 status_id, f32 anim_speed);
void ndsP7MMarioVsAfterSetStatus(FTStruct *fp);
#endif

/* The file of the clip one of a fighter's own statuses begins with, as the setter
 * finds it, or 0: the load reads an entrance's ahead (ndsFTCommonPrepareEntrances). */
NDS_COLD u32 ndsFTMainStatusClip(FTStruct *fp, s32 status_id)
{
    FTStatusDesc *saved = NULL;
    FTStatusDesc **row = ndsFTMainLendSpecialStatusDescs(fp, &saved);
    const FTStatusDesc *table =
        ((u32)fp->fkind < ARRAY_COUNT(gNdsFTMainSpecialStatusDescsView)) ?
            gNdsFTMainSpecialStatusDescsView[fp->fkind] : NULL;
    const s32 motion_id =
        ((table != NULL) && (status_id >= nFTCommonStatusSpecialStart)) ?
            table[status_id - nFTCommonStatusSpecialStart].mflags.motion_id :
            -1;

    if (row != NULL)
    {
        *row = saved;
    }
    return ((motion_id < 0) || (fp->data->mainmotion == NULL) ||
            (fp->data->mainmotion->motion_desc[motion_id]
                 .anim_desc.flags.is_use_shieldpose)) ? 0u :
        (u32)fp->data->mainmotion->motion_desc[motion_id].anim_file_id;
}

void ftMainSetStatus(GObj *fighter_gobj, s32 status_id,
                     f32 frame_begin, f32 anim_speed, u32 flags)
{
#if NDS_LAB_STATUS_PRICE
    /* A status proc may set a status from inside a setter; only the outer
     * call is timed so the column is not counted twice. */
    u32 lab_start = cpuGetTiming();

    sNdsLabStatusDepth++;
#endif
    FTStruct *nds_topology_fp;
    u32 nds_topology_word;
    FTStatusDesc **nds_p4_row = NULL;
    FTStatusDesc *nds_p4_saved = NULL;
    s32 nds_p4_status = status_id;

    /* S8, Kirby.clone_power_action_swap_: a Kirby holding a content's power
     * takes the power's status where the parent's copy routine sets its
     * own (Falco's Phantasm for Fox's blaster). */
    if ((fighter_gobj != NULL) && (ftGetStruct(fighter_gobj)->nds_p4_kirby_copy != 0u))
    {
        status_id = ndsP4KirbyCloneStatus(ftGetStruct(fighter_gobj), status_id);
        /* The swap is the status the setter runs (the power's row and
         * motion), not only the id it stores: Wolf's shot ran Fox's
         * blaster from an unloaded file. */
        nds_p4_status = status_id;
    }
    if (ndsDiagnosticsHandleImportedFTMainSetStatusBefore(fighter_gobj,
            status_id, frame_begin, anim_speed, flags) != FALSE)
    {
#if NDS_LAB_STATUS_PRICE
        sNdsLabStatusDepth--;
#endif
        return;
    }
    nds_topology_fp = (fighter_gobj != NULL) ? ftGetStruct(fighter_gobj) : NULL;
    nds_topology_word = (nds_topology_fp != NULL) ?
        nds_topology_fp->anim_desc.word : 0xffffffffu;
    if (nds_topology_fp != NULL)
    {
        ndsP4OnSetStatus(fighter_gobj);
        nds_p4_row = ndsFTMainLendSpecialStatusDescs(nds_topology_fp,
                                                     &nds_p4_saved);
        /* Character.action_replace_map: the replacement is set up and the
         * original kept in status_id (Remix's hook stores the original,
         * then overwrites the setter's own argument). */
        if (nds_topology_fp->nds_p4_content != 0u)
        {
            nds_p4_status = ndsP4ReplaceStatus(nds_topology_fp, status_id);
            /* P7 B3: the content's animation rate (NDSP4Fighter anim_rate)
             * on the speed of the statuses it names (the one entered), the
             * motion script's clock with it. */
            anim_speed = ndsP4ScaleAnimSpeed(fighter_gobj, nds_p4_status, anim_speed);
        }
#if NDS_MMARIO
        /* VS Metal Mario's heavy landings and slow jabs and tornado
         * (battleship_ftmanager.c). */
        if (ndsP7MMarioVsFighter(nds_topology_fp) != FALSE)
        {
            anim_speed = ndsP7MMarioVsAnimSpeed(status_id, anim_speed);
        }
#endif
    }
    ndsFtPoseLeave(fighter_gobj);
    battleship_ftMainSetStatus(fighter_gobj, nds_p4_status, frame_begin,
                               anim_speed, flags);
#if NDS_MMARIO
    if (ndsP7MMarioVsFighter(nds_topology_fp) != FALSE)
    {
        ndsP7MMarioVsAfterSetStatus(nds_topology_fp);
    }
#endif
    if (nds_p4_status != status_id)
    {
        nds_topology_fp->status_id = status_id;
    }
    if (nds_p4_row != NULL)
    {
        *nds_p4_row = nds_p4_saved;
    }
    if (nds_topology_fp != NULL)
    {
        nds_topology_word |= nds_topology_fp->anim_desc.word;
        if (nds_topology_fp->nds_p4_content != 0u)
        {
            /* on_action_changed reads the replaced argument. */
            ndsP4AfterSetStatus(fighter_gobj, nds_p4_status);
        }
        else if (nds_topology_fp->nds_p4_kirby_copy != 0u)
        {
            ndsP4KirbyAfterSetStatus(fighter_gobj, status_id);
        }
    }
#if (defined(NDS_LAB_FOURCPU_SWEEP) && NDS_LAB_FOURCPU_SWEEP) && NDS_TICK_HUD
    /* LAB: status changes per frame, in the SPHC column (unused without the
     * SRC split). */
    {
        extern volatile u32 gNdsTickHudSrcPhysicsCaptureTicks;

        gNdsTickHudSrcPhysicsCaptureTicks++;
    }
#endif
    /* BattleShip's status setter owns the dynamic hidden-part topology used by
     * grab/throw animations. It can allocate/eject/re-parent a DObj without
     * changing either the fighter root pointer or the taskman heap generation.
     * Invalidate BOTH consumers that key on those stable identities: the
     * flattened per-frame transform-invalidation walk and the renderer caches.
     * The former is gameplay-critical: ftCommonCapturePulledRotateScale reads
     * the dynamically enabled item-heavy joint's world matrix.
     *
     * P2-2p8 (2026-09-29): the setter touches the topology only through the
     * hidden-part loop (ftmain.c:4630-4651) and the TransN re-link
     * (:4710-4722), and both are driven by the anim_desc bits above the five
     * flag bits: the loop runs an add, update or eject for every such bit set
     * in the OLD or the NEW word, and TransN's is one of them. With none set
     * in either word no DObj was added, ejected or re-linked, the flattened
     * walk still lists the same FTParts in the same order, and re-walking it
     * is ~3.6K ticks a change for nothing. */
    if ((nds_topology_fp == NULL) ||
        ((nds_topology_word & ~0x1Fu) != 0u))
    {
        ndsFTParamsInvalidateFlatWalkCacheForFighter(fighter_gobj);
        ndsFtPoseJointsChanged(fighter_gobj);
    }
    else
    {
        NDS_DIAG(gNdsFtStatusFlatKept++);
    }
    /* The renderer caches (display-contract memo, draw plan, lean instance)
     * key on the drawn DObjs and their DLs. A status change moves those only
     * through the topology above or through the model-part writers, which
     * invalidate on their own when they change a part
     * (ndsFTParamInvalidateModelPartRenderer); texture parts reach the lean
     * path through its writer serial. Re-deriving them after every change
     * cost the next draw the source DL walk, the material hashes and the
     * lean re-tuple and re-proof, which found the same answer. */
    if ((nds_topology_fp == NULL) ||
        ((nds_topology_word & ~0x1Fu) != 0u))
    {
        ndsFighterRendererInvalidateStatusCachesOnSetStatus(fighter_gobj);
    }
    else
    {
        NDS_DIAG(gNdsFtStatusRenderKept++);
    }
    /* The same topology change retires the hurtbox reject's cached worlds
     * (src/port/nds_hurtbox_reject.c keys them on the DObj pointer). */
    {
        extern volatile u32 gNdsHurtboxLatchEpoch;

        gNdsHurtboxLatchEpoch++;
    }
    {
        FTStruct *fp = ftGetStruct(fighter_gobj);
        if (fp != NULL)
        {
            fp->figatree = ndsRelocResolveAuthoritativeForceFile(fp->figatree);
        }
    }
#if NDS_SHIP_TELEMETRY
    ndsDiagnosticsRecordImportedFTMainSetStatus(fighter_gobj, status_id,
                                                 frame_begin, anim_speed,
                                                 flags);
#endif
#if NDS_LAB_STATUS_PRICE
    if (--sNdsLabStatusDepth == 0u)
    {
        gNdsTickHudSrcComputerTicks += cpuGetTiming() - lab_start;
    }
#endif
}

#if NDS_P5
/* Surface.asm _bounce: what the move does when he is hit out of it, then a
 * forward jump at the box's own speed, with his other jumps still to come. Here,
 * behind the source's names, for the setter below that knows the added fighters. */
static void NDS_COLD __attribute__((noinline)) ndsP5FloorBounce(FTStruct *fp)
{
    GObj *fighter_gobj = fp->fighter_gobj;
    void (*proc_leave)(GObj *) = (fp->proc_damage != NULL) ? fp->proc_damage : fp->proc_trap;

    if (proc_leave != NULL)
    {
        proc_leave(fighter_gobj);
    }
    ftParamResetFighterColAnim(fighter_gobj);
    ftMainSetStatus(fighter_gobj, nFTCommonStatusJumpF, 0.0F, 1.0F, FTSTATUS_PRESERVE_NONE);
    ftMainPlayAnimEventsAll(fighter_gobj);
    fp->physics.vel_air.y = NDS_P5_BOUNCE_VEL_Y;
    fp->physics.vel_damage_air.y = 0.0F;
    fp->is_absorb = FALSE;
    fp->absorb_lr = 0;
    fp->is_goto_attack100 = FALSE;
    fp->is_fastfall = FALSE;
    fp->ga = nMPKineticsAir;
    fp->jumps_used = 1;
    func_800269C0_275C0(NDS_P5_BOUNCE_FGM);
}
#endif
