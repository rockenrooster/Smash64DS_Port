#ifndef NDS_P4_H
#define NDS_P4_H

/* P4: Smash Remix fighters on the DS.
 *
 * A P4 fighter is its donor's setup parent plus resolved donor content. The
 * fighter keeps fp->fkind == the parent's kind (Falco: Fox), so every
 * BattleShip kind-indexed table and kind comparison resolves exactly as
 * Remix's define_character resolves it: by copying the parent's row. What the
 * donor overrides is selected by fp->nds_p4_content (1-based; 0 = original
 * cast): its FTData (files, attributes, motion scripts), the status callbacks
 * its action table replaces, its kind-table rows and its DS-native assets.
 *
 * Content data is generated at build time from the user's own ROM by
 * scripts/p4/generate_p4_fighter.py; see docs/P4/P4_STATUS.md. */

#include <PR/ultratypes.h>
#include <ft/fighter.h>
#include <ft/ftcomputer.h>
#include <nds_build_config.h>

#include <nds/nds_p4_contents.h>

enum
{
    NDS_P4_CONTENT_NONE = 0,
#define NDS_P4_CONTENT_ENUM(id_, T_, N_, n_, parent_, model_, main_) \
    NDS_P4_CONTENT_##N_ = (id_),
    NDS_P4_CONTENT_ROWS(NDS_P4_CONTENT_ENUM)
#undef NDS_P4_CONTENT_ENUM
    NDS_P4_CONTENT_LIMIT = NDS_P4_CONTENT_MAX_ID + 1
};

/* A special-status callback slot the content keeps from its parent. The
 * generator never names a parent routine; the slot takes the parent's
 * routine for the same status the first time the table is used
 * (ndsP4SpecialStatusDescs). */
#define NDS_P4_PROC_INHERIT ((void (*)(GObj *))1)

/* A Sprite in a content file whose header the reloc loader normalizes
 * (reloc_backend_assets.c, the battle-interface sprite manifest). */
typedef struct NDSP4SpriteDesc
{
    u16 file_id;
    u16 bitmap_count;
    u32 offset;
    u16 width;
    u16 height;
    u8 bmfmt;
    u8 bmsiz;
} NDSP4SpriteDesc;

/* Results and menu presentation, from the donor's kind-table rows. */
typedef struct NDSP4Present
{
    const char *results_name; /* mnVSResultsMakeString text (digits = spacing) */
    f32 results_name_x;
    f32 results_name_scale;
    f32 results_wins_x;       /* "WINS!" left x */
    u8 results_label_kind;    /* label_height: the kind whose podium tag height it takes */
    u8 results_win_singular;  /* get_str_wins_lx_: "WIN!" (Banjo & Kazooie) */
    u16 announce_fgm;         /* winner_fgm: the announcer's name call */
    u16 victory_bgm;          /* winner_bgm */
    u16 crowd_chant_fgm;
    f32 menu_zoom;
    u8 default_costumes[8];
    /* The name's '&' (resultsscreen.asm add_ampersand_): Remix's glyph Sprite
     * at results_glyph_sprite in content file results_glyph_file, advanced by
     * results_glyph_width; file 0 when the name has none. */
    u16 results_glyph_file;
    u32 results_glyph_sprite;
    f32 results_glyph_width;
} NDSP4Present;

/* A content's hand-ported CPU routines: Remix code AI.asm runs from the
 * per-character tables (Character.asm). A NULL field keeps the parent's
 * vanilla path. The data rows (attack list, long range, input routines)
 * are generated: NDSP4Fighter.computer_*. */
typedef struct NDSP4Computer
{
    /* ai_attack_prevent: per detected attack, in place of the parent's
     * fkind switch (the jump table at 0x801334E4); NDS_P4_COMPUTER_*. */
    s32 (*prevent)(FTStruct *fp, s32 input_kind);
    /* recovery_logic: after the recover objective's walk. */
    void (*recover)(FTStruct *fp);
    /* cpu_post_process: after the objective, before the inputs run. */
    void (*post_process)(FTStruct *fp);
    /* AI.asm usp_check_: the input interpreter's Fox up-special test
     * (ftcomputer.c:3575) takes this content, as it takes Fox (Falco). */
    u8 fox_usp_check;
    /* Reflect.asm maintain_ and apply_reflect_input_'s own case for an
     * absorber of the Ness branch (NDS_P4_COMPUTER_REFLECT_NESS): its
     * absorb statuses [absorb_first, absorb_end) stand for Ness's
     * PSI Magnet scope (Mad Piano's 0xE5-0xED). */
    u16 absorb_first;
    u16 absorb_end;
} NDSP4Computer;

/* ai_long_range: the parent's own case, or one of the two cases of the
 * source's fkind switch in func_ovl3_80138AA8 (0x80138ECC no long-range
 * special; 0x80138D24 the projectile users' walk-and-shoot). */
enum
{
    NDS_P4_COMPUTER_LONG_RANGE_PARENT,
    NDS_P4_COMPUTER_LONG_RANGE_NONE,
    NDS_P4_COMPUTER_LONG_RANGE_PROJECTILE
};

/* Remix's reflect AI (Reflect.asm, AI.asm), per content: TABLE is its
 * Character.fighter_reflect row (CPUs hold their projectiles against a
 * reflector, and its own CPU flags item hazards to reflect); FOX is Fox's
 * branch in the reflect hooks (extend_projectile_reflect_initial_,
 * maintain_reflect_input_, apply_reflect_input_) and in the long-range
 * special's reflector-target roll (improve_remix_charged_NSP_2). Remix
 * compares the content's own id everywhere else, so the parent's id
 * compares at those sites see a foreign kind (generate_p4_fighter.py). */
#define NDS_P4_COMPUTER_REFLECT_TABLE 0x01u
#define NDS_P4_COMPUTER_REFLECT_FOX 0x02u
#define NDS_P4_COMPUTER_REFLECT_NESS 0x04u

/* A texture pointer in one of the content's own files whose image the
 * native entry packet already carries (scripts/3d_vfx/
 * generate_nds_entry_effects.py --p4): the loader resolves it to NULL and
 * never loads `dep` for it, as for Fox's Arwing (reloc_backend_assets.c
 * ndsRelocResolveNativeEntryExternalFixup). */
typedef struct NDSP4BakedRef
{
    u16 owner;
    u16 dep;
    u32 slot;
    u32 target;
} NDSP4BakedRef;

/* A content's native guard-pose package (scripts/p4/p4_shield_pose.py,
 * src/nds/nds_shield_pose.c): its own NSP1 blob at
 * nitro:/fighters/shield_pose/<NDS_P4_SEL_BASE + content>.bin, or its
 * parent's package when it guards with the parent's vanilla file at the
 * same nine targets (alias_fkind), or neither (blob_bytes 0, alias -1: the
 * raw file stays). main_fixup_slots are the content Main's nine guard
 * pointers: dobj_lookup, then shield_anim_joints[0..7]. */
#define NDS_P4_SHIELD_POSE_MAX_BASE_COUNT 40u
#define NDS_P4_SHIELD_POSE_MAX_SCRATCH_WORDS 512u
typedef struct NDSP4ShieldPose
{
    u16 blob_bytes;
    u16 main_asset;
    u16 shield_asset;
    u16 dobj_offset;
    u16 table_offsets[8];
    u16 main_fixup_slots[9];
    s8 alias_fkind;
    u8 base_count;
    u16 scratch_words;
} NDSP4ShieldPose;

/* P4: the parent's routines a content replaces, where Remix hooks the
 * parent's code on the content's character id. The effect makers (S6) build
 * the content's own effect from its own special files (the generator's
 * OWN_SPECIAL_FILES, g<Ident>Special<n>) in place of the parent's desc, file
 * and offsets. NULL keeps the parent's routine. Defined in
 * src/port/nds_p4_<name>.c as gNdsP4<Title>Overrides, weak, so a content
 * without one gets NULL. */
typedef struct NDSP4Overrides
{
    /* efManagerFoxReflectorMakeEffect (Fox's reflector statuses). */
    GObj *(*fox_reflector)(GObj *fighter_gobj);
    /* efManagerFoxEntryArwingMakeEffect (ftCommonAppearSetStatus). */
    GObj *(*fox_entry_arwing)(FTStruct *fp, Vec3f *pos, s32 lr);
    /* efManagerCaptainFalconPunchMakeEffect and FalconKickMakeEffect
     * (Captain's neutral and down specials; a Kirby holding the content's
     * power takes the punch too). */
    GObj *(*captain_falcon_punch)(GObj *fighter_gobj);
    GObj *(*captain_falcon_kick)(GObj *fighter_gobj);
    /* NDS_P4_ENTRY_PORT: the ftCommonAppearSetStatus case the content's
     * entry_script names, on its own files (Bowser's Clown Copter in the
     * Falcon Flyer's case). */
    void (*entry_case)(FTStruct *fp);
    /* The match loads, and the file below is in: what the entrance makes is
     * made ready (ndsEFManagerPrepareEffect). */
    void (*entry_prepare)(FTStruct *fp);
    /* 1-4: the special file only entry_case draws (Sonic's Tails plane,
     * 75 KB), which a match loads at the entry when the heap can spare it
     * (ndsP4EntryFileEnsure) instead of with the fighter; 0: none. */
    u8 entry_deferred_special;
    /* ftCommonThrowSetStatus's forward throw takes Kirby's path, airborne,
     * with this status (Bowser's 0xE5; 0: the parent's ground throw). */
    s32 throw_f_kirby_status;
    /* ftMainProcPhysicsMap, after the map proc, every frame (Bowser's flame
     * recharge). */
    void (*after_proc_map)(GObj *fighter_gobj);
    /* ftManagerDestroyFighterWeapons, on every fall (Bowser's refill). */
    void (*on_dead)(GObj *fighter_gobj);
    /* ftYoshiSpecialLwLandingProcUpdate makes no stars (Bowser). */
    u8 no_yoshi_lw_stars;
    /* ftParamUpdateDamage's head: the damage the hit deals (Marth's
     * counter takes it to 0 and marks the hit). */
    s32 (*update_damage)(FTStruct *fp, s32 damage);
    /* ftMainSetHitInteractStats's head, fp the attacker (Wario.asm
     * body_slam_recoil_: Wario's Body Slam, Sheik's and Banjo's recoils). */
    void (*on_hit_interact)(FTStruct *fp, s32 attack_type);
    /* ftPhysicsApplyGravityClampTVel's head: TRUE when the content holds
     * the fighter this frame, no gravity (Peach's float,
     * PeachFloat.handle_physics_). */
    sb32 (*gravity)(FTStruct *fp);
    /* The Jump, JumpAerial, Fall and Pass interrupts, between the aerial
     * check and the jump check: TRUE when the content changed the status
     * (Peach's float start, PeachFloat.check_float_). */
    sb32 (*air_jump_check)(GObj *fighter_gobj);
    /* ftCommonFallSetStatus' status change: TRUE when the content set its
     * own status instead (Peach floats on, PeachFloat.fall_override_). */
    sb32 (*fall_status)(GObj *fighter_gobj);
    /* ftCommonAttackAirCheckInterruptCommon: TRUE keeps a held item from
     * being thrown (Peach while floating, PeachFloat.prevent_item_throw_). */
    sb32 (*air_item_throw_block)(FTStruct *fp);
    /* ftParamStopVoiceRunProcDamage's head (Peach's float ends,
     * PeachFloat.end_float_on_hit_). */
    void (*on_damage)(FTStruct *fp);
    /* mpCommonSetFighterLandingParams after its kind case: the routine
     * Remix's grounded_script row names in place of a case; cliff is TRUE
     * for a ledge catch (Peach.grounded_script_ and ledge_patch_). */
    void (*on_landing)(FTStruct *fp, sb32 cliff);
    /* ftCommonFallSpecialSetStatus' status: the content's in place of
     * FallSpecial (Peach's parasol fall, PeachUSP.fall_special_patch_). */
    s32 (*fall_special_status)(FTStruct *fp, s32 status_id);
    /* ftMainProcPhysicsMap's head (Remix's Size.asm copies the attributes'
     * collision box every frame; Crash's dig changes his). */
    void (*before_physics_map)(GObj *fighter_gobj);
    /* ftMainSearchFighterCatch: FALSE keeps that hurtbox of the victim from
     * being grabbed (Crash's dig, Hitbox.asm force_grab_immunity_). */
    sb32 (*grabbable)(FTStruct *victim_fp, s32 damage_coll_id);
    /* The aerial start's down-air hit routine, in place of the source's
     * (Link's rehit case; Crash.asm dair_bounce_). */
    void (*attack_air_lw_hit)(GObj *fighter_gobj);
    /* ftCommonLightGetProcDamage's Maxim Tomato (Crash.asm crash_eat_sfx). */
    void (*on_eat_tomato)(FTStruct *fp);
    /* ftCommonDamageInitDamageVars' status change: the status the hit sets
     * and, for an electric hit, the one it leads to after (Lanky's balloon
     * damage, LankyUSP.damage_patch_). */
    s32 (*damage_status)(FTStruct *fp, s32 status_id, s32 *status_id_after);
    /* ftCommonSpecialAirCheckInterruptCommon's head: TRUE keeps every
     * aerial special from starting (Sonic's spent spring,
     * SonicUSP.action_check_patch_). */
    sb32 (*air_special_block)(FTStruct *fp);
    /* Non-NULL: the aerial jumps take Kirby's multi-jump branches with these
     * JumpAerialF2..F5 heights in place of his (jigglypuffkirbyshared.asm
     * jump_fix_1-5 on Dedede's id, Dedede.jump_multiplier_table). */
    const f32 *multi_jump_vel;
    /* ftManagerInitFighter's kind switch: Remix's initial_script routine
     * (spawn and rebirth; Dedede.initial_script_). */
    void (*on_init)(FTStruct *fp);
    /* ftkirbyspecialn.c's status changes: the content's status for each of
     * Kirby's inhale statuses (Remix's DededeNSP hooks). */
    s32 (*kirby_inhale_status)(s32 status_id);
    /* ftCommonCaptureWaitKirbySetStatus' breakout wait when this content
     * holds the victim (Dedede.custom_initial_absorbed_timer_). */
    s32 (*kirby_capture_wait)(FTStruct *victim_fp, s32 breakout_wait);
    /* efManagerKirbyInhaleWindProcUpdate's distance ahead of the fighter,
     * 0 for Kirby's (Dedede.dedede_gfx_). */
    f32 kirby_inhale_wind_x;
    /* ftMainProcParams' reflect switch, a special_coll of Remix's custom
     * kind (Reflect.asm extend_reflect_types, custom_reflect_table). */
    void (*on_custom_reflect)(GObj *fighter_gobj);
    /* itMainSetFighterDrop/Throw/Hold for one of the content's own item kinds
     * (Remix Item.asm's item_drop_table, extended_item_throw_table and
     * extended_item_pre_pickup_table): `which` is NDS_P4_ITEM_*; TRUE when the
     * item's kind is the content's. */
    sb32 (*item)(GObj *item_gobj, s32 which);
    /* ftParamResetStatUpdateColAnim's per-kind case when a colour animation
     * ends (Remix's gfx_routine_end): replaces the parent's case. */
    void (*colanim_end)(GObj *fighter_gobj);
    /* S8: after each status change of a Kirby holding this content's power
     * (the init Remix patches into the parent's copy routine: Falco's
     * Phantasm.set_variables_ on Kirby's Fox copy). */
    void (*kirby_on_status)(GObj *fighter_gobj, s32 status_id);
    /* S8: a landing of a Kirby holding the power (Remix's grounded_script
     * row for Kirby: Kirby.clear_marth_flag_). */
    void (*kirby_on_landing)(FTStruct *fp);
    /* S8: on_hit_interact for a Kirby holding the power (Wario.asm
     * body_slam_recoil_'s Kirby branch); kept apart from on_hit_interact,
     * whose status tests are the content's own ids. */
    void (*kirby_on_hit_interact)(FTStruct *fp, s32 attack_type);
    /* S8: colanim_end for a Kirby holding the power, in place of his
     * source case (samusshared.asm kirby_power_check_flash_: Sheik's and
     * Dedede's charge flashes). */
    void (*kirby_colanim_end)(GObj *fighter_gobj);
    /* S8: after_proc_map for a Kirby holding the power (bowser.asm
     * bowser_nsp_recharge's Kirby branch). */
    void (*kirby_after_proc_map)(GObj *fighter_gobj);
    /* S8: kirby_inhale_status for a Kirby holding the power, whose inhale
     * runs on his own copy statuses (Dedede's, DededeNSP's hat checks). */
    s32 (*kirby_copy_inhale_status)(s32 status_id);
    /* S8: on_custom_reflect for a Kirby holding the power (Dedede's absorb). */
    void (*kirby_on_custom_reflect)(GObj *fighter_gobj);
    /* Ness's absorb routine (ftNessSpecialLwProcAbsorb, called from the hit
     * processing) after its turn to face the shot: the content's absorb
     * status in place of Ness's (PianoSpecial.asm ground/
     * air_absorb_initial_patch_). */
    void (*absorb_hit)(GObj *fighter_gobj);
    /* ftMainUpdateAbsorbStatWeapon: the percent an absorbed projectile heals
     * when it heals at all (the source heals twice its damage;
     * PianoSpecial.asm absorb_behaviour_). */
    s32 (*absorb_heal)(FTStruct *fp, s32 damage);
    /* ftCommonCaptureYoshiProcCapture: the status a fighter its command grab
     * catches enters instead of CaptureYoshi (command_grab_action_fix_); 0
     * keeps the source's. */
    s32 command_capture_status;
    /* ftCommonCapturePulledProcCapture: the status its grab's victim enters
     * instead of CapturePulled, its first-frame position then taken by the
     * thrown statuses' physics (CustomGrabAction.asm,
     * Character.custom_capture_action: ThrownDK, here Shouldered); 0 keeps
     * the source's. */
    s32 capture_status;
    /* ftCommonCaptureShoulderedProcInterrupt of a victim it holds, ahead of
     * the source's mash-out (Character.custom_capture_dk_interrupt): TRUE
     * skips the source's. */
    sb32 (*shouldered_interrupt)(GObj *victim_gobj);
    /* Mario's fireball maker (the fireball table): the content's projectile
     * in its place, at the hand position the accessory found. */
    GObj *(*fireball)(GObj *fighter_gobj, Vec3f *pos);
    /* The same for a Kirby holding the power (kirby_fireball). */
    GObj *(*kirby_fireball)(GObj *fighter_gobj, Vec3f *pos);
    /* ftCommonThrownSetStatusImmediate: its victims are hidden and
     * intangible while thrown, as Yoshi's (yoshishared.asm
     * yoshi_throw_fix_1). */
    sb32 thrown_hidden;
    /* Character.action_replace_map: {original, replacement} status pairs,
     * ended by 0xFFFF. ftMainSetStatus keeps the original in fp->status_id
     * and sets up the replacement's descriptor, motion and procs (Meta
     * Knight's jab and forward tilt). */
    const u16 *status_replace;
    /* Character.static_part (EXTRA StaticPart.asm): joints that always
     * exist. Setup creates them, ftMainSetStatus never installs or ejects
     * them as hidden parts, a motion that does not install one gives it no
     * track, and the guard skips them. Bit 0x80000000 >> (joint - 4) of word
     * 0 for joints 4-35, of word 1 for the next 32 (Meta Knight's left-hand
     * item joint). */
    u32 static_parts[2];
    /* Joints the guard leaves out as it does a static part (its joint count
     * and pose walks), and nothing else: a P6 look's joints its base's guard
     * tables never had, which would shift every guard row after them (the
     * guard indexes its tables by the joints' running count). Bits as in
     * static_parts. */
    u32 guard_skip[2];
    /* ftMainProcPhysicsMap's hitbox positions lie in the fighter's plane
     * (its TopN's z): P6 clips are Ultimate's motions, swung toward and away
     * from the camera, and Ultimate's hits collide in two dimensions where
     * SSB64's test the third (owner p6r: "jabs seem to be offset diagonally
     * preventing hitting enemies"). */
    u8 planar_hits;
    /* A VS match of one or two fighters draws the content's high detail
     * (ndsP4DuelHighDetail; owner p6s, Palutena: "Lets try High for a
     * 1v1"); every other battle the low (ndsFTManagerBattleLowDetail). Such
     * a match loads the content's whole pack, both details (S15). */
    u8 duel_high_detail;
    /* The content's own clips move the joints FTAttributes.animlock names
     * (the base's shoulders, hips, shins: its N64 clips leave them to the
     * lock): a row with anim_flags bit 0 (p6_author.py "anim_locks") frees
     * them, every other row holds them at rest, and the fighter keeps the
     * plain parts matrices (ndsP4AnimLocksRest; owner p6t, Ike's in-game
     * yaw: the lock held his shoulders at rest under Ultimate's motions). */
    u8 anim_locks_rest;
} NDSP4Overrides;

/* Item kinds past the source's last (nITKindEnumCount, as Remix numbers its
 * custom items from 0x2D), one per content item. */
#define NDS_P4_IT_KIND_TURNIP (nITKindEnumCount + 0)
#define NDS_P4_IT_KIND_WADDLE_DEE (nITKindEnumCount + 1)
#define NDS_P4_IT_KIND_WADDLE_DOO (nITKindEnumCount + 2)
#define NDS_P4_IT_KIND_GORDO (nITKindEnumCount + 3)
#define NDS_P4_IT_KIND_SNAKE_C4 (nITKindEnumCount + 4)
#define NDS_P4_IT_KIND_SNAKE_GRENADE (nITKindEnumCount + 5)
#define NDS_P4_IT_KIND_SNAKE_NIKITA (nITKindEnumCount + 6)
#define NDS_P4_IT_KIND_SNAKE_CYPHER (nITKindEnumCount + 7)
#define NDS_P4_IT_KIND_MRGAW_DANGO (nITKindEnumCount + 8)
#define NDS_P4_IT_KIND_MRSATURN (nITKindEnumCount + 9)
#define NDS_P4_IT_KIND_FIRST NDS_P4_IT_KIND_TURNIP
#define NDS_P4_IT_KIND_LAST NDS_P4_IT_KIND_MRSATURN
#define NDS_P4_ITEM_DROPPED 0
#define NDS_P4_ITEM_THROWN 1
#define NDS_P4_ITEM_HOLD 2
/* ftCommonLightGetProcDamage: a consumable's pickup (Remix's
 * item_pickup_table). */
#define NDS_P4_ITEM_CONSUME 3
/* battleship_item_link_core.c: a P4 item kind's drop, throw or hold routine,
 * from the overrides of the contents in the match. */
void ndsP4ItemProc(GObj *item_gobj, s32 which);
/* battleship_ftcommon_get.c: the Maxim Tomato's case with another heal
 * (Remix's custom consumables jump into it at 0x80145C40). */
void ndsFTCommonGetEatHeal(FTStruct *fp, GObj *item_gobj, s32 heal);
/* reloc_backend_source_shims.c ftParamResetStatUpdateColAnim: TRUE when the
 * fighter's content has its own gfx_routine_end case (run here). */
sb32 ndsP4ColAnimEnd(GObj *fighter_gobj);

/* Weapon kinds past the source's last (nWPKindMonsterEnd, wp/weapon.h), one
 * per content weapon: the DS renderer keys its native weapon owners on the
 * kind, and Remix's projectile ids reuse the source's. */
#define NDS_P4_WP_KIND_WOLF_BLASTER (nWPKindMonsterEnd + 1)
#define NDS_P4_WP_KIND_SHEIK_NEEDLE (nWPKindMonsterEnd + 2)
/* nWPKindMonsterEnd + 3 was Banjo's egg (content 12, retired 2026-10-17). */
#define NDS_P4_WP_KIND_LANKY_GRAPE (nWPKindMonsterEnd + 4)
#define NDS_P4_WP_KIND_SONIC_SPRING (nWPKindMonsterEnd + 5)
#define NDS_P4_WP_KIND_WADDLEDOO_BEAM (nWPKindMonsterEnd + 6)
#define NDS_P4_WP_KIND_PIANO_BOOK (nWPKindMonsterEnd + 7)
#define NDS_P4_WP_KIND_MRGAW_CHEF (nWPKindMonsterEnd + 8)
#define NDS_P4_WP_KIND_SNAKE_MORTAR (nWPKindMonsterEnd + 9)
#define NDS_P4_WP_KIND_PALUTENA_FLAME (nWPKindMonsterEnd + 10)

/* Remix's custom reflect kind (Reflect.asm reflect_type.CUSTOM): the low
 * half of FTSpecialColl.kind (the N64's second halfword), the routine index
 * in the high half; index 0 is the Franklin Badge's plain reflect. */
#define NDS_P4_SPECIAL_COLL_CUSTOM 3
#define NDS_P4_SPECIAL_COLL_CUSTOM_KIND(index_) \
    (((s32)(index_) << 16) | NDS_P4_SPECIAL_COLL_CUSTOM)

/* A Remix CPU input routine (AI.asm add_cpu_input_routine) as assembled:
 * its id and its bytes in the content's ComputerScriptBytes. */
typedef struct NDSP4ComputerScript
{
    u16 input;
    u16 offset;
    u16 length;
    u16 reserved;
} NDSP4ComputerScript;

/* ai_attack_prevent results: keep the attack, run the ledge-ground test
 * the parent switch sets for recovery specials (is_attempt_cliffcatch),
 * or skip the attack (0x80133A14). */
enum
{
    NDS_P4_COMPUTER_ALLOW,
    NDS_P4_COMPUTER_CHECK_GROUND,
    NDS_P4_COMPUTER_SKIP
};

/* Remix's added CPU input routines (AI.asm add_cpu_input_routine) keep
 * Remix's ids, past the vanilla table's 0x31 (bass log "CPU input routine
 * added"). */
#define NDS_P4_COMPUTER_INPUT_BASE 0x31
enum
{
    nNDSP4ComputerInputMultiShine = 0x3A,
    nNDSP4ComputerInputNSPTowards = 0x42,
    nNDSP4ComputerInputFair = 0x43,
    nNDSP4ComputerInputBair = 0x44,
    nNDSP4ComputerInputDashAttack = 0x47,
    nNDSP4ComputerInputPointStickToTarget = 0x49,
    nNDSP4ComputerInputNull = 0x4C
};

/* Remix SwordTrail.asm: a trail the SET AFTERIMAGE motion command selects
 * with is_itemswing >= 2 (0 and 1 are the vanilla Link-sword and item-swing
 * trails). It follows model part `model_part` (joint model_part +
 * nFTPartsJointCommonStart) along that joint's matrix row `axis` (0 X, 1 Y,
 * 2 Z) from `start` to `end`, base colour `colour_1` to tip colour
 * `colour_2` (RGBA32, alpha unused). A content lists the rows whose
 * character is its own. Axis 3 (P6, Palutena's staff: its grip-to-gem line
 * is none of its joint's matrix rows) runs along `local`, a direction in the
 * joint's own frame (unit length), instead. `gap_lo` < `gap_hi` leaves that
 * stretch of the line out: the trail is two strips, start to gap_lo and gap_hi
 * to end (P6, owner 2026-10-19: her staff's middle third); 0, 0 is the whole line. */
typedef struct NDSP4SwordTrail
{
    u8 id;
    u8 model_part;
    u8 axis;
    u8 reserved;
    u32 colour_1;
    u32 colour_2;
    f32 start;
    f32 end;
    f32 local[3];
    f32 gap_lo;
    f32 gap_hi;
} NDSP4SwordTrail;

/* Remix's entry_action and entry_script rows (Character.asm): the appear
 * statuses for entering facing right and left, and the entry effect. Remix
 * repoints a fighter's entry_script at another kind's case of the source's
 * switch (ftCommonAppearSetStatus) or past it (no effect), and patches the
 * shared makers to read its own files. Only two forms need no port: no
 * effect, and the parent's own case when the content's special files are the
 * parent's or same-layout copies of them. */
enum
{
    NDS_P4_ENTRY_NONE,   /* entry_script skips the switch */
    NDS_P4_ENTRY_PARENT, /* the parent's case, on parent-layout files */
    NDS_P4_ENTRY_PORT    /* another kind's case, ported: NDSP4Overrides.entry_case */
};
typedef struct NDSP4Entry
{
    s32 appear_status[2]; /* entry_action: facing right, facing left */
    u8 effect;            /* NDS_P4_ENTRY_* */
    u8 lab_fallback;      /* lab builds: an unported effect, run as NONE */
    u8 reserved[2];
} NDSP4Entry;

/* Special-move starters: Remix's ground_nsp ... air_dsp tables, which
 * replace the source's dFTCommonSpecial*StatusList rows by kind. A content's
 * row is NULL where it equals the parent's; lab builds start nothing for a
 * donor routine with no port (ndsP4LabSpecialStandIn). */
enum
{
    NDS_P4_SPECIAL_GROUND_N,
    NDS_P4_SPECIAL_AIR_N,
    NDS_P4_SPECIAL_GROUND_HI,
    NDS_P4_SPECIAL_AIR_HI,
    NDS_P4_SPECIAL_GROUND_LW,
    NDS_P4_SPECIAL_AIR_LW,
    NDS_P4_SPECIAL_COUNT
};
typedef void (*NDSP4SpecialStart)(GObj *fighter_gobj);

/* Jab rows: Remix's jab_3, jab_3_timer, jab_3_action, rapid_jab and the
 * rapid jab's four action rows, which replace the source's kind tests in
 * ftcommonattack1.c and ftcommonattack100.c. A content runs those files'
 * P4 copy (battleship_ftcommon_jab_p4.c), which reads these in place of
 * the kind tests Remix tabled and fails the others, as its own id does. A
 * zero row is DISABLED: the switch's end, where the N64 reads a stale
 * register for the status. */
typedef struct NDSP4Jab
{
    f32 jab3_followup;       /* jab_3_timer: frames left for the third jab */
    u16 jab3_status;         /* jab_3_action */
    u8 jab3;                 /* jab_3: ENABLED */
    u8 rapid;                /* rapid_jab: ENABLED */
    u16 rapid_count_status;  /* rapid_jab_unknown: the status A presses count in */
    u8 rapid_inputs;         /* ... and how many start the rapid jab */
    u8 reserved;
    u16 rapid_start;         /* rapid_jab_begin_action */
    u16 rapid_loop;          /* rapid_jab_loop_action */
    u16 rapid_end;           /* rapid_jab_ending_action */
} NDSP4Jab;

/* A content's match tables (generate_p4_fighter.py, nds_p4_<name>.tables.c):
 * its motion descriptors, CPU attack list and the Remix input routines the
 * list names, objcopied into nitro:/p4/<name>.tab and read into the scene
 * heap for the contents a scene makes fighters of (ndsP4LoadTables), so the
 * fourteen contents' tables stop costing every scene's arena. Offsets are
 * from the header; nothing inside is a pointer. */
#define NDS_P4_TABLES_MAGIC 0x31543450u /* "P4T1" */
#define NDS_P4_TABLES_VERSION 2u
typedef struct NDSP4TablesHeader
{
    u32 magic;
    u32 version;
    u32 bytes;
    u32 motion_off;       /* FTMotionDesc[motion_count]: FTData.mainmotion */
    u32 motion_count;
    u32 attack_off;       /* FTComputerAttack[attack_count]; 0: the parent's */
    u32 attack_count;
    u32 script_off;       /* NDSP4ComputerScript[script_count] */
    u32 script_count;
    u32 script_bytes_off;
    u32 sum;              /* what follows (nds_word_sum.h), written into the ROM
                           * by scripts/nds_file_sums.py */
} NDSP4TablesHeader;

/* Remix's per-kind jump tables whose rows name a case of a source fkind
 * switch (S3): mpCommonSetFighterLandingParams' (grounded_script) as the
 * vanilla kind whose case runs, NDS_P4_FOREIGN_FKIND for none; and
 * pipe_turn, Mario's turn in the Dokan statuses (marioshared.asm). */
typedef struct NDSP4KindCases
{
    s8 grounded;
    u8 pipe_turn;
    u8 pad[2];
} NDSP4KindCases;

/* Remix's kirby_inhale_struct row for this fighter (Character.asm): the power
 * and hat an inhaling Kirby takes (Remix character ids, S8), and the star he
 * spits it out as, its scale and damage. */
typedef struct NDSP4KirbyInhale
{
    s16 copy_id;
    s16 hat_id;
    f32 star_scale;
    s32 star_damage;
} NDSP4KirbyInhale;

/* S8: Kirby's copy of a content (scripts/p4/p4_kirby.py). Remix gives Kirby
 * his own statuses for each power (Kirby.asm add_new_action), numbered on
 * the DS densely from 0x12F past his 83 vanilla specials, their motions from
 * 276; a match with a Kirby and a content whose power he can take loads
 * their rows (ndsP4KirbyMatchData). Kirby's copy_id stays the parent's kind,
 * so the source's copy code runs the parent's power; FTStruct
 * .nds_p4_kirby_copy names the content, and these rows turn it into Remix's:
 * the starters Remix's kirby_ground_nsp / kirby_air_nsp name, and the
 * statuses Kirby.clone_power_action_swap_ sets in place of the parent's
 * copy statuses (Falco's Phantasm in place of Fox's blaster). */
typedef struct NDSP4KirbyClone
{
    u16 status; /* the status the parent's copy routine sets */
    u16 clone;  /* the power's status Remix sets in its place */
} NDSP4KirbyClone;
typedef struct NDSP4KirbyPower
{
    u16 hat_id;      /* Remix kirby_hat_id (KirbyHats.asm add_hat); 0: no power */
    u8 hat_base;     /* the source hat it re-skins (copy_modelpart_id) */
    u8 clone_count;
    u8 clone_first;  /* into gNdsP4KirbyClones */
    u8 hat_count;    /* its Remix hats (ids from 0xF), in hats[] */
    u16 hat_mask;    /* source hats (ids below 0xF) the power shows */
    u8 hats[4];      /* its Remix hats: its own, then its scripts' */
    u16 hat_texture_file; /* their textures (nitro:/reloc/p4/<id>); 0: none */
    u16 weapon_file; /* the list it holds on joint 17 (a sidecar root); 0: none */
    NDSP4SpecialStart nsp_ground; /* NULL: the parent's copy routine */
    NDSP4SpecialStart nsp_air;
} NDSP4KirbyPower;

typedef struct NDSP4Fighter
{
    const char *name;
    s32 parent_kind;
    FTData *data;
    /* Special statuses from nFTCommonStatusSpecialStart: Remix's action
     * array, statuses its add_new_action appended included. ftMainSetStatus
     * reads it in place of the parent's table. */
    FTStatusDesc *special_statuses;
    const u32 *special_status_count;
    /* Lab builds: donor routines that run a stand-in (0 when shipping). */
    const u32 *lab_fallback_count;
    /* The content's files in NitroFS (nitro:/reloc/p4/<id>), ascending. */
    const u16 *assets;
    const u32 *asset_count;
    const FTFileSize *file_size;
    const u16 *anims; /* own animation files, bit 15 = AObjEvent32 */
    const u32 *anim_count;
    /* Optional: after the status callbacks are applied (donor init hooks). */
    void (*on_status)(GObj *fighter_gobj, s32 status_id);
    /* Optional: the content's CPU rows. */
    const NDSP4Computer *computer;
    /* HUD: stock icon (8x8 OBJ4 cell, 32 B) and its costume LUTs. */
    const u8 *stock_gfx;
    const u16 (*stock_palettes)[16];
    const u32 *stock_palette_count;
    const NDSP4SpriteDesc *sprites;
    const u32 *sprite_count;
    const NDSP4Present *present;
    const NDSP4SwordTrail *sword_trails;
    const u32 *sword_trail_count;
    const NDSP4Entry *entry;
    const NDSP4SpecialStart *special_starts; /* NDS_P4_SPECIAL_COUNT rows */
    const NDSP4Jab *jab;
    /* yoshi_egg: the egg Yoshi lays around it, an ftCommonYoshiEggDesc. */
    const f32 *yoshi_egg;
    /* Lab builds: donor special files a stand-in replaces (never loaded). */
    const u16 *lab_skip_files;
    const u32 *lab_skip_file_count;
    /* Lab builds: special slots (bit 0 = special1) whose stand-in, the
     * parent's file, loads whole; 0 when shipping. */
    const u8 *open_special_mask;
    const NDSP4KindCases *kind_cases;
    const NDSP4KirbyInhale *kirby_inhale;
    /* CPU rows from the export: NDS_P4_COMPUTER_LONG_RANGE_*. The attack
     * list and the Remix input routines it names are in the content's
     * match tables (NDSP4TablesHeader). */
    const u8 *computer_long_range;
    /* Character.nsp_shoot_custom_move: the input routine the projectile
     * users' walk and shoot issues in place of the source's two (AI.asm
     * LONG_RANGE custom_move); 0 keeps the source's. */
    const u8 *computer_long_range_move;
    /* The event32 ledger entries one fighter of the content holds: its
     * largest event32 animation in commands (0: none). */
    const u16 *event32_commands;
    /* Its model's material scripts in ledger entries, shared by its
     * fighters: [0] low detail only, [1] both details. */
    const u16 *event32_matanims;
    /* Its fighters' measured ledger entries in a battle of four, its event32
     * animations aside (generate_p4_fighter.py EVENT32_LIVE). */
    const u16 *event32_allowance;
    /* NDS_P4_COMPUTER_REFLECT_* bits. */
    const u8 *computer_reflect;
    /* Entry-article texture pointers its native packets carry. */
    const NDSP4BakedRef *baked_refs;
    const u32 *baked_ref_count;
    /* Its guard-pose package (NDSP4ShieldPose). */
    const NDSP4ShieldPose *shield_pose;
    /* Its animations' rate (P7 B3, generate_p4_fighter.py OWNER_ANIM_RATES):
     * every speed ftMainSetStatus or Remix's frame speed multiplier sets on
     * its fighters takes this factor (1.0 for most). */
    const f32 *anim_rate;
    /* The statuses anim_rate applies to, ascending (OWNER_ANIM_RATE_STATUSES);
     * a count of 0: every status. */
    const u16 *anim_rate_statuses;
    const u16 *anim_rate_status_count;
    /* Its hitboxes' damage scale (generate_p4_fighter.py OWNER_DAMAGE_SCALES):
     * every hitbox its fighters' scripts make or re-damage, after staling
     * (1.0 for most). */
    const f32 *damage_scale;
    /* 1: damage_scale leaves the smash attacks (statuses AttackS4Hi..AttackLw4)
     * at their own damage (OWNER_DAMAGE_SCALE_SKIPS_SMASH: Bowser's +10%). */
    const u8 *damage_scale_skips_smash;
    /* Optional: the parent's routines it replaces (Remix's id hooks). */
    const NDSP4Overrides *overrides;
} NDSP4Fighter;

/* Character-select selection ids: an original's fkind, or NDS_P4_SEL_BASE +
 * content for a Remix selection (above every FTKind and nFTKindNull). */
#define NDS_P4_SEL_BASE 0x40u
/* The grid's random chooser (owner 2026-10-17, Banjo & Kazooie's cell): never
 * a fighter -- a token dropped on it takes a random unlocked selection. */
#define NDS_P4_SEL_RANDOM 0xFEu
static inline u32 ndsP4SelContent(u32 sel)
{
    return ((sel > NDS_P4_SEL_BASE) &&
            (sel < (NDS_P4_SEL_BASE + NDS_P4_CONTENT_LIMIT))) ?
        (sel - NDS_P4_SEL_BASE) : 0u;
}

/* Content selected for each battle player, written by the character select
 * (or a lab descriptor) next to gSCManagerBattleState->players[].fkind, which
 * holds the parent kind. */
extern u8 gNdsP4PlayerContent[GMCOMMON_PLAYERS_MAX];
/* P7 C4: the training select's two contents, [0] the man and [1] the COM.
 * sc1PTrainingModeInitVars seats the man at gSCManagerSceneData.player and
 * the COM at the other of 0/1; ndsP4MatchContent answers the training battle
 * from these. Written by the native select's commit. */
extern u8 gNdsP4TrainingContent[2];
/* P7 C1: the 1P campaign player's content (0 for an original). The campaign
 * scenes seat the player at gSCManagerSceneData.player with
 * gSCManagerSceneData.fkind, the content's setup parent; ndsP4MatchContent
 * answers the player's slot from this while that parent is the kind. */
extern u8 gNdsP4OnePlayerContent;
/* P7 C2: the bonus practice's content, beside gSCManagerSceneData.bonus_fkind
 * (its parent); the practice board seats it as the campaign's boards seat
 * gNdsP4OnePlayerContent. Written by the native bonus select's commit. */
extern u8 gNdsP7BonusPracticeContent;

/* A vanilla `x->fkind == nFTKind<Parent>` compare that Remix leaves alone
 * sees a Remix fighter's own character id on the N64, so the fighter takes
 * the other branch (Bowser guards with the common shield, and his grab and
 * throws leave the victim visible). A content carries its parent's fkind
 * here, so around a decomp include whose every use of the parent's constant
 * is such a compare on one fighter variable, the wrapper redefines it:
 *
 *     #define nFTKindYoshi NDS_P4_PARENT_KIND(fp, nFTKindYoshi)
 *
 * and a content compares unequal (the constant inside the expansion is not
 * expanded again). scripts/p4/parent_checks.py lists the compares and the
 * contents Remix's hooks on them name. */
/* An fkind past every vanilla kind (FTKind ends at nFTKindGDonkey), as a
 * Remix fighter's own id is to the original code. */
#define NDS_P4_FOREIGN_FKIND 0x7F
#define NDS_P4_PARENT_KIND(fp_, kind_) \
    (((fp_)->nds_p4_content != 0u) ? NDS_P4_FOREIGN_FKIND : (s32)(kind_))


const NDSP4Fighter *ndsP4Fighter(u32 content);
/* `speed` times the fighter's content's animation rate (NDSP4Fighter
 * anim_rate) when it applies to `status_id` (anim_rate_statuses):
 * ftMainSetStatus's speed and Remix's frame speed multiplier. */
f32 ndsP4ScaleAnimSpeed(GObj *fighter_gobj, s32 status_id, f32 speed);
/* ftMainProcPhysicsMap's hitbox placement (battleship_ftmain.c): `pos` put in
 * the fighter's plane when its content has planar_hits. */
void ndsP4AttackCollPlanarSlow(const FTStruct *fp, Vec3f *pos);
static inline void ndsP4AttackCollWorldPosition(const FTStruct *fp, DObj *joint, Vec3f *pos)
{
    gmCollisionGetFighterPartsWorldPosition(joint, pos);
    if (__builtin_expect(fp->nds_p4_content != 0u, 0))
    {
        ndsP4AttackCollPlanarSlow(fp, pos);
    }
}
/* ftParamGetStaledDamage for a hitbox `fp` makes, times its content's damage
 * scale (NDSP4Fighter damage_scale): battleship_ftmain.c; and for a throw `fp`
 * makes (battleship_ftcommon_catch.c, fp the thrower). */
s32 ndsP4StaledDamage(const FTStruct *fp, s32 player, s32 damage, s32 attack_id,
                      u16 motion_count);
/* The content whose code a content runs (nds_p4_contents.h NDS_P4_CODE_ROWS):
 * itself, or a P6 authored content's base until the authored content has a
 * source file of its own. A base's code tests its own id through this
 * (NDS_P4_CODE_ID_<NAME>), so the authored content takes the base's paths;
 * the base itself need not be enabled, so the result is for compares, not
 * for ndsP4Fighter. */
u32 ndsP4CodeContent(u32 content);
static inline u32 ndsP4Content(const FTStruct *fp)
{
    return (fp != NULL) ? fp->nds_p4_content : 0u;
}
/* Each compiled content's id by name (NDS_P4_ID_WOLF), for a content's own
 * routines where Remix tests its character id (Character.id.WOLF). */
enum
{
#define NDS_P4_ID_ROW(id_, T_, N_, n_, parent_, model_, main_) NDS_P4_ID_##N_ = (id_),
    NDS_P4_CONTENT_ROWS(NDS_P4_ID_ROW)
#undef NDS_P4_ID_ROW
    NDS_P4_ID_NONE = 0
};
/* The content of a battle player's live fighter (0 = original cast or none). */
u32 ndsP4PlayerContent(u32 player);
/* The content a player's fighter is made with in the current scene: the
 * match's selection in the VS battle and its Results, the slot's hovered
 * selection on the VS character select, none anywhere else (a finished
 * match's selection must not reach the menus or the 1P modes). Only a
 * content whose parent is `fkind` counts. */
u32 ndsP4MakeContent(s32 player, s32 fkind);
/* A fighter made for `player` keeps its high detail in a VS match of one or
 * two fighters (NDSP4Overrides.duel_high_detail). */
sb32 ndsP4DuelHighDetail(s32 player, s32 fkind);
/* The match's selection: in the VS battle and its Results only. */
u32 ndsP4MatchContent(s32 player);
/* VS character select: the content a slot's preview shows (0 = none). */
void ndsP4SetPreviewContent(u32 slot, u32 content);
/* The VS character select's P4 preview files: the content's preview pack
 * (kind NDS_P4_SEL_BASE + content, scripts/p4/p4_preview_pack.py) into its
 * FTData, then its motion file, which holds the menu motions' scripts
 * (battleship_ftmanager.c). */
sb32 ndsFTManagerSetupPreviewFilesP4(u32 content);
/* ftManagerSetupFilesAllKind: TRUE when some live selection still needs the
 * parent's own files (not only P4 children that reuse its code). */
sb32 ndsP4ParentFilesNeeded(s32 fkind);
/* ftManagerAllocFighter: publish each registered content's file sizes. */
void ndsP4SetupFileSizes(u32 data_flags);
/* ftMainSetStatus: the special status table the source reads for this
 * fighter. The content's, its inherited slots filled from `parent` (the
 * parent's own table) at first use; NULL for the original cast. */
FTStatusDesc *ndsP4SpecialStatusDescs(const FTStruct *fp,
                                      const FTStatusDesc *parent);
/* ftMainSetStatus epilogue: the content's on_status hook. */
void ndsP4AfterSetStatus(GObj *fighter_gobj, s32 status_id);
/* The locked joints of a fighter with anim_locks_rest at rest, over the pose they have
 * (nds_ft_pose.c calls it behind one that was owed). */
void ndsP4AnimLocksRestNow(FTStruct *fp);
/* ftMainSetStatus: the status the content sets up in place of status_id
 * (NDSP4Overrides.status_replace), or status_id. */
s32 ndsP4ReplaceStatus(const FTStruct *fp, s32 status_id);
/* NDSP4Overrides.static_parts: TRUE when joint_id is one of the fighter's
 * static parts. */
sb32 ndsP4StaticPart(const FTStruct *fp, s32 joint_id);
/* lbCommonAddFighterPartsFigatree: TRUE when the motion gives this static
 * part no track (StaticPart.asm skip_static_parts_: its anim desc installs no
 * hidden part rooted at it). */
sb32 ndsP4StaticPartSkipsAnim(const FTStruct *fp, s32 joint_id);
/* FALSE when the fighter has none, so no joint need be asked. */
sb32 ndsP4HasStaticParts(const FTStruct *fp);
/* ftManagerMakeFighter: the setup_parts words with the static parts added
 * (always_create_static_parts_), or setup_parts. */
u32 *ndsP4SetupParts(const FTStruct *fp, u32 *setup_parts);
/* ftManagerMakeFighter's wrapper: the content being built (0 after), which
 * the static-part tests read until the fighter's own content is written. */
void ndsP4SetMakeContent(u32 content);
/* ftMainSetStatus' hidden-part loop: the source's install and eject, which
 * leave a static part alone (prevent_update/eject_static_part_). */
void ndsP4UpdateHiddenPartID(FTStruct *fp, s32 hiddenpart_id);
void ndsP4EjectHiddenPartID(FTStruct *fp, s32 hiddenpart_id);
/* The guard's joint count and pose walks: the static part's DObj, which the
 * guard tables leave out (fix_ftCommonGuardUpdateJoints_ and
 * lbCommonAddDObjAnimJointAll_extended_). */
sb32 ndsP4StaticPartDObj(const DObj *dobj);
/* The guard's joint count and pose walks: a static part or one of
 * NDSP4Overrides.guard_skip. */
sb32 ndsP4GuardSkips(const FTStruct *fp, s32 joint_id);
sb32 ndsP4GuardSkipsDObj(const DObj *dobj);
/* ftCommonAppearSetStatus: the content's entry row, or NULL. */
const NDSP4Entry *ndsP4Entry(const FTStruct *fp);
/* The content's effect makers (S6), or NULL. */
const NDSP4Overrides *ndsP4Overrides(const FTStruct *fp);
/* Memory (2026-10-18, the shipping layout: four heavy contents with Sonic
 * ran out of heap at battle start). The battle loader leaves a content's
 * entry-only special file (NDSP4Overrides.entry_deferred_special) out of its
 * Main closure (ndsRelocPatchCompactBattleMainExterns asks
 * ndsP4DefersEntryDependency); ftCommonAppearSetStatus loads it just before
 * the content's entry_case, if the match's load had no room for it (in a
 * lockstep match that is its last word), from the overlay loan or the heap with
 * NDS_P4_ENTRY_DEFER_KEEP_FREE left over, and publishes its special-file
 * global and Main slot. When it does not fit, the entry runs without the
 * file's effect (ndsP4EntryMakeEffect counts a miss): the fighter makes his
 * entry, the vehicle stays away. */
#define NDS_P4_ENTRY_DEFER_KEEP_FREE (40u * 1024u)
/* The motion cache's elastic block sits above the heap cursor and counts as
 * free, and the file stays for the whole match: Crash's 75,168 B taken from
 * the cache cost the heavy roster 22K-105K WORK P95 (P8, 2026-10-24, gate
 * `s94`). The file leaves the cache this much of its block. */
#define NDS_P4_ENTRY_DEFER_CACHE_FLOOR (48u * 1024u)
sb32 ndsP4DefersEntryDependency(u32 content, u32 dep_asset);
void ndsP4EntryFileEnsure(FTStruct *fp);
/* The same at the match's load, ahead of the lists built there, when the heap
 * can spare it beside what those and the stage still take; then entry_prepare. */
void ndsP4PrepareEntrance(FTStruct *fp);
/* TRUE while his entry-only file is out: it will take what the heap has left
 * (NDS_P4_ENTRY_DEFER_KEEP_FREE), or the entry runs without its effect. */
sb32 ndsP4EntryFileWaits(const FTStruct *fp);
/* battleship_ftmanager.c: lend the loaded content files' dead article
 * geometry to a VS battle (each file once a heap generation). */
void ndsP4LendArticleDeadSpans(void);
/* reloc_preview_pack.c: the deferred row's load and Main patch; the file's
 * data, or NULL (no row this match, or no room). */
void *ndsRelocLoadDeferredEntryFile(u32 content, u32 keep_free);
extern volatile u32 gNdsP4EntryDeferLoads;
extern volatile u32 gNdsP4EntryDeferDeclines;

/* NDSP4Overrides.entry_case: one effect of a vanilla entry case on the
 * content's own description (Remix's struct for that case: its file, DObjDesc
 * and animation offsets), placed at the entry position as the source maker
 * places it. NULL, counted in gNdsP4EntryEffectMisses, when the content's
 * file is not resident or no effect slot is free. */
struct EFDesc;
GObj *ndsP4EntryMakeEffect(struct EFDesc *desc, const Vec3f *pos);
/* battleship_efmanager.c: an effect's scripts, made native ahead of it, and what
 * its first draw would learn of its lists; for a kind of the original cast, what
 * its entrance makes. */
void ndsEFManagerPrepareEffect(const struct EFDesc *desc);
void ndsEFManagerPrepareEntry(s32 fkind);
/* ftMainProcPhysicsMap after the map proc (battleship_ftmain.c): the
 * content's after_proc_map, at the cost of one load for everyone else. */
void ndsP4AfterProcMapSlow(GObj *fighter_gobj);
static inline void ndsP4AfterProcMap(GObj *fighter_gobj)
{
    const FTStruct *fp = ftGetStruct(fighter_gobj);

    if (__builtin_expect((fp->nds_p4_content | fp->nds_p4_kirby_copy |
                          fp->nds_kirby_metal) != 0u, 0))
    {
        ndsP4AfterProcMapSlow(fighter_gobj);
    }
}
/* ftManagerDestroyFighterWeapons in the dead statuses: the content's on_dead
 * after the source's. */
void ndsP4OnDead(GObj *fighter_gobj);
/* ftMainSetHitInteractStats's head (its source calls and the port's
 * wrapper): the attacking content's on_hit_interact. */
void ndsP4OnHitInteractSlow(FTStruct *fp, s32 attack_type);
static inline void ndsP4OnHitInteract(FTStruct *fp, s32 attack_type)
{
    if (__builtin_expect((fp->nds_p4_content | fp->nds_p4_kirby_copy) != 0u, 0))
    {
        ndsP4OnHitInteractSlow(fp, attack_type);
    }
}
/* The content's gravity hook (ftPhysicsApplyGravityClampTVel): TRUE skips
 * the source's gravity this frame. */
sb32 ndsP4GravitySlow(FTStruct *fp);
static inline sb32 ndsP4Gravity(FTStruct *fp)
{
    if (__builtin_expect(fp->nds_p4_content != 0u, 0))
    {
        return ndsP4GravitySlow(fp);
    }
    return FALSE;
}
/* The content's air_jump_check (battleship_ftcommon_jump.c, _fall.c,
 * _pass.c and the JumpAerial import): TRUE when it changed the status. */
sb32 ndsP4AirJumpCheck(GObj *fighter_gobj);
/* ftCommonFallSetStatus' status change through the content's fall_status. */
void ndsP4FallSetStatus(GObj *fighter_gobj, s32 status_id, f32 frame_begin,
                        f32 anim_speed, u32 flags);
/* ftCommonAttackAirCheckInterruptCommon's item-throw test: FALSE while the
 * content blocks it, else the source's. */
sb32 ndsP4AirLightThrowCheck(FTStruct *fp);
/* ftParamStopVoiceRunProcDamage's head: the content's on_damage. */
void ndsP4OnDamage(FTStruct *fp);
/* mpCommonSetFighterLandingParams: the content's on_landing. */
void ndsP4OnLanding(FTStruct *fp, sb32 cliff);
/* ftCommonFallSpecialSetStatus' status through the content's
 * fall_special_status. */
void ndsP4FallSpecialSetStatus(GObj *fighter_gobj, s32 status_id, f32 frame_begin,
                               f32 anim_speed, u32 flags);
/* ftMainProcPhysicsMap's head (battleship_ftmain.c): the content's
 * before_physics_map. */
void ndsP4BeforePhysicsMapSlow(GObj *fighter_gobj);
static inline void ndsP4BeforePhysicsMap(GObj *fighter_gobj)
{
    if (__builtin_expect(ftGetStruct(fighter_gobj)->nds_p4_content != 0u, 0))
    {
        ndsP4BeforePhysicsMapSlow(fighter_gobj);
    }
}
/* ftMainSearchFighterCatch's hurtbox test (battleship_ftmain.c): FALSE when
 * the victim's content keeps that hurtbox from a grab, else the source's
 * collision test. */
sb32 ndsP4CatchDamageCollide(FTStruct *victim_fp, FTAttackColl *attack_coll,
                             FTDamageColl *damage_coll);
/* ftCommonAttackAirCheckInterruptCommon's aerial start, before its events
 * (battleship_ftcommon_attackair.c): a content's down-air hit routine. */
void ndsP4AttackAirStart(GObj *fighter_gobj);
/* ftCommonLightGetProcDamage's Maxim Tomato: the content's on_eat_tomato. */
void ndsP4OnEatTomato(FTStruct *fp);
/* ftCommonDamageInitDamageVars' status change through the content's
 * damage_status (battleship_ftcommon_damage.c). */
s32 ndsP4DamageStatus(GObj *fighter_gobj, s32 status_id, s32 *status_id_after);
/* ftCommonSpecialAirCheckInterruptCommon's head: the content's
 * air_special_block (battleship_special_common.c). */
sb32 ndsP4AirSpecialBlocked(GObj *fighter_gobj);
/* The content's multi_jump_vel (battleship_ftcommon_normal_moveset.c), NULL
 * for every other fighter. */
const f32 *ndsP4MultiJumpVelocities(const FTStruct *fp);
/* ftManagerInitFighter's kind switch, for a content: its on_init
 * (battleship_ftmanager.c at spawn, battleship_ftcommon_rebirth.c). */
void ndsP4OnInitFighter(GObj *fighter_gobj);
/* ftkirbyspecialn.c's status changes (battleship_kirby.c): the content's
 * kirby_inhale_status. */
s32 ndsP4KirbyInhaleStatus(GObj *fighter_gobj, s32 status_id);
/* S8, Kirby's copies (NDSP4KirbyPower). ftManagerMakeFighter for a Kirby of
 * a VS battle: his FTData with the power rows (motions, scripts) when a
 * content of the match has a power, else NULL (battleship_ftmanager.c). */
FTData *ndsP4KirbyMatchData(void);
/* ftMainSetStatus' head (battleship_ftmain.c): the power's status in place
 * of the parent copy's (Kirby.clone_power_action_swap_). */
s32 ndsP4KirbyCloneStatus(FTStruct *fp, s32 status_id);
/* After that status change: the power's kirby_on_status. */
void ndsP4KirbyAfterSetStatus(GObj *fighter_gobj, s32 status_id);
/* ftKirbySpecialNCatchProcUpdate (battleship_kirby.c): the power the catch
 * takes, the victim content's or a victim Kirby's. */
void ndsP4KirbyCatch(FTStruct *kirby_fp, FTStruct *victim_fp);
/* ftKirbySpecialNCopyInitCopyVars, the power taken with the copy. */
void ndsP4KirbyCopyInitCopyVars(GObj *fighter_gobj);
/* ftKirbySpecialNLoseCopy, a Kirby swallowed by another, a new stock: the
 * power goes. */
void ndsP4KirbyLoseCopy(FTStruct *fp);
/* The black figure of MRGAW's custom power ends with the power. */
void ndsP4KirbyClearSilhouette(FTStruct *fp);
/* Owner 2026-10-18: a Kirby holding Metal Mario's copy (nds_kirby_metal),
 * set as he takes a copy (ndsP4KirbyCopyInitCopyVars) from what the catch
 * saw (ndsP4KirbyCatch); every battle's fighter pool starts without it. */
void ndsKirbyMetalTake(FTStruct *fp);
void ndsKirbyMetalResetMatch(void);
/* TRUE when it is first asked in a match (`generation`: the asker's own): what a
 * content keeps beside the fighter's struct is then the last match's, and has to go.
 * Two consoles in one match may have played different ones before. */
extern volatile u32 gNdsTaskmanHeapGeneration;
static inline sb32 ndsP4NewMatch(u32 *generation)
{
    const u32 now = gNdsTaskmanHeapGeneration;

    if (*generation == now)
    {
        return FALSE;
    }
    *generation = now;
    return TRUE;
}
/* A custom power's status runs its own motion events in place of the copy
 * motion's, which carry the copied fighter's sounds and flashes (owner
 * BUGS.md 2026-10-12): one word of the source's motion command encoding
 * (ftdef.h ftMotionCommand*), and the script (NULL: none) installed on both
 * passes of the first track from the next motion update. */
#define NDS_P4_MOTION_EVENT(op, value) \
    ((((u32)(op) & 0x3Fu) << 26) | ((u32)(value) & 0x3FFFFFFu))
void ndsP4KirbySetMotionScript(FTStruct *fp, const u32 *script);
/* nds_p4_metaknight.c: a Kirby spinning in Meta Knight's tornado with his
 * power (its turn, a turn in 65536, in *angle). */
sb32 ndsP4MetaknightKirbyTornado(const FTStruct *fp);
/* The power the catching player's last catch took (0: none). */
u32 ndsP4KirbyPendingPower(const FTStruct *fp);
/* A content's power row, NULL when it has none. */
const NDSP4KirbyPower *ndsP4KirbyPowerOf(u32 content);
/* nds_kirby_hat_residency.c: the hat bits a content player's power shows,
 * 0 for any other player. */
u32 ndsP4KirbyHatMask(s32 player);
/* ftParamSetModelPartID: a Remix hat id (0xF on) a Kirby's power script
 * sets on joint 6 stands on the source hat it re-skins, whose part the live
 * DObj keeps; FTStruct.nds_p4_kirby_hat records the Remix hat, whose image
 * draws in its place (S8). */
s32 ndsP4KirbyModelPart(FTStruct *fp, s32 joint_id, s32 modelpart_id);
/* ftParamSetModelPartDefaultID for a Kirby holding a power: the power's hat
 * as his default, its image bound; TRUE when the source hat's image is not
 * wanted (a Remix power never draws the parent's copy row). */
sb32 ndsP4KirbyDefaultHat(FTStruct *fp, s32 modelpart_id);
/* Binds the Remix hat a Kirby shows to his slot's hat image. */
void ndsP4KirbyBindHat(FTStruct *fp);
/* ftParamResetModelPartAll restores joint 6 without ftParamSetModelPartID:
 * the Remix hat follows the restored part. */
void ndsP4KirbyRefreshHat(FTStruct *fp);
/* nds_kirby_hat_residency.c: the player is a content whose power a Kirby
 * takes (its hats: ndsP4KirbyHatMask's source hats, ndsP4KirbyMatchHats'
 * Remix hats). */
sb32 ndsP4KirbyPlayerHasPower(s32 player);
/* The player is a content Kirby cannot copy (its source disables the copy:
 * the catch gives Kirby's own id), so no hat of its parent's loads. */
sb32 ndsP4KirbyPlayerNoCopy(s32 player);
/* The Remix hats the match's powers draw, at most `capacity`. */
u32 ndsP4KirbyMatchHats(u8 *hats, u32 capacity);
/* The foreign-image resolver: a power's hat texture file. */
sb32 ndsP4KirbyHatTextureAsset(u32 asset_id);
/* Kirby's copy table, the rows of his main motion file's
 * (relocData/228_KirbyMainMotion.c), for the inhale code a content runs
 * without Kirby's file in the match (battleship_kirby.c,
 * battleship_ftcommon_capturekirby.c, battleship_efmanager.c). */
void *ndsP4KirbyCopyFile(void);
/* ftCommonCaptureWaitKirbySetStatus' breakout wait: the holder content's
 * kirby_capture_wait (battleship_ftcommon_capturekirby.c). */
s32 ndsP4KirbyCaptureWait(FTStruct *victim_fp, s32 breakout_wait);
/* Remix's kirby_inhale_struct star damage of a content victim, -1 for an
 * original fighter (the copy table's row stands). */
s32 ndsP4KirbyStarDamage(const FTStruct *victim_fp);
/* efManagerKirbyInhaleWindProcUpdate's distance ahead (battleship_efmanager.c). */
f32 ndsP4KirbyInhaleWindX(GObj *fighter_gobj, f32 source_x);
/* TRUE when the fighter's special_coll is Remix's custom kind past the
 * Franklin Badge's index: the absorbers (Dedede's inhale), whose catch
 * destroys a weapon or item in place of reflecting it
 * (battleship_wpmanager_core.c, battleship_item_link_core.c). */
sb32 ndsP4CustomAbsorber(GObj *fighter_gobj);
/* ftMainProcParams' reflect switch for a custom special_coll: the content's
 * on_custom_reflect (battleship_ftmain.c). */
void ndsP4OnCustomReflect(GObj *fighter_gobj);
/* gcEjectGObj's head: Sonic's homing target let go (battleship_sys_objman.c,
 * src/port/nds_p4_sonic.c). */
void ndsP4SonicOnEjectGObj(GObj *gobj);
/* The content's match tables, read into this scene's heap at its first use
 * (FTData.mainmotion points into them from then on); halts on a missing or
 * malformed file, a build defect. */
const NDSP4TablesHeader *ndsP4LoadTables(u32 content);
/* The content's jab rows (all DISABLED for none). */
const NDSP4Jab *ndsP4JabRows(const FTStruct *fp);
/* The content's yoshi_egg row (7 words), or NULL for the original cast. */
const f32 *ndsP4YoshiEggRow(const FTStruct *fp);
/* The jab and rapid-jab files' P4 copy (battleship_ftcommon_jab_p4.c): the
 * source's entry points for a content; the source's copies send it here. */
void ndsP4JabAttack11ProcUpdate(GObj *fighter_gobj);
void ndsP4JabAttack12ProcUpdate(GObj *fighter_gobj);
void ndsP4JabAttack13ProcUpdate(GObj *fighter_gobj);
void ndsP4JabAttack11ProcInterrupt(GObj *fighter_gobj);
void ndsP4JabAttack12ProcInterrupt(GObj *fighter_gobj);
void ndsP4JabAttack13ProcInterrupt(GObj *fighter_gobj);
void ndsP4JabAttack11ProcStatus(GObj *fighter_gobj);
void ndsP4JabAttack11SetStatus(GObj *fighter_gobj);
void ndsP4JabAttack12SetStatus(GObj *fighter_gobj);
void ndsP4JabAttack13SetStatus(GObj *fighter_gobj);
sb32 ndsP4JabAttack1CheckInterruptCommon(GObj *fighter_gobj);
sb32 ndsP4JabAttack11CheckGoto(GObj *fighter_gobj);
sb32 ndsP4JabAttack12CheckGoto(GObj *fighter_gobj);
sb32 ndsP4JabAttack13CheckGoto(GObj *fighter_gobj);
void ndsP4JabAttack100StartProcUpdate(GObj *fighter_gobj);
void ndsP4JabAttack100StartSetStatus(GObj *fighter_gobj);
void ndsP4JabAttack100LoopKirbyUpdateEffect(FTStruct *fp);
void ndsP4JabAttack100LoopProcUpdate(GObj *fighter_gobj);
void ndsP4JabAttack100LoopProcInterrupt(GObj *fighter_gobj);
void ndsP4JabAttack100LoopSetStatus(GObj *fighter_gobj);
void ndsP4JabAttack100EndSetStatus(GObj *fighter_gobj);
sb32 ndsP4JabAttack100StartCheckInterruptCommon(GObj *fighter_gobj);
/* ftYoshiSpecialLwLandingProcUpdate's stars, unless the content has none. */
GObj *ndsP4YoshiStarMakeStars(GObj *fighter_gobj, Vec3f *pos);
/* ftCommonThrowSetStatus's one ftMainSetStatus (battleship_ftcommon_catch.c):
 * a content's forward throw on Kirby's airborne path. */
void ndsP4ThrowMainSetStatus(GObj *fighter_gobj, s32 status_id, f32 frame_begin,
                             f32 anim_speed, u32 flags);
/* ftCommonSpecial*CheckInterruptCommon: run `check` with the content's
 * special-move starters lent to the source tables' rows for its kind
 * (tables[i][fkind] takes starter slots[i]), then restore them. */
sb32 ndsP4CheckSpecialLent(GObj *fighter_gobj, sb32 (*check)(GObj *),
                           NDSP4SpecialStart *const *tables,
                           const u8 *slots, u32 count);
/* Lab builds: the starter of an unported donor special (starts nothing).
 * The count also takes per-fighter stand-ins inside ported routines. */
void ndsP4LabSpecialStandIn(GObj *fighter_gobj);
extern volatile u32 gNdsP4LabSpecialStandIns;
/* ftMainSetStatus prologue: Remix change_action_ resets. */
void ndsP4OnSetStatus(GObj *fighter_gobj);
/* CPU (src/import/battleship_ftcomputer*.c). The content's hand-ported
 * routines, or NULL for the original cast. */
const NDSP4Computer *ndsP4Computer(const FTStruct *fp);
/* The content's generated attack list, or NULL (the parent's). */
const FTComputerAttack *ndsP4ComputerAttacks(const FTStruct *fp);
/* NDS_P4_COMPUTER_LONG_RANGE_*; PARENT for the original cast. */
u32 ndsP4ComputerLongRange(const FTStruct *fp);
/* NDSP4Fighter.computer_long_range_move; 0 for the original cast. */
u32 ndsP4ComputerLongRangeMove(const FTStruct *fp);
/* NDSP4Fighter.event32_commands of a content (battleship_sys_objanim.c's
 * ledger bound); 0 for none. */
u32 ndsP4Event32Commands(u32 content);
/* NDSP4Fighter.event32_matanims[low_only ? 0 : 1]; 0 for none. */
u32 ndsP4Event32MatAnims(u32 content, sb32 low_only);
/* NDSP4Fighter.event32_allowance; 0 for none. */
u32 ndsP4Event32Allowance(u32 content);
/* Owner 2026-10-08 (S15 memory): a content in a battle of three or four
 * fighters draws its low-detail model everywhere, the source's KO and pause
 * close-ups included, and its high-detail owner image is never admitted.
 * TRUE when the player is such a content. */
sb32 ndsP4ContentLowDetailOnly(s32 player);
/* S3 kind-table cases (NDSP4KindCases). The kind whose case of
 * mpCommonSetFighterLandingParams' switch runs for the fighter (its own for
 * the original cast), and, for a content, the kind the Dokan statuses'
 * Mario compares see: its own when Remix's pipe_turn names it, else
 * NDS_P4_FOREIGN_FKIND. */
s32 ndsP4GroundedKind(const FTStruct *fp);
s32 ndsP4PipeTurnKind(const FTStruct *fp);
#define NDS_P4_PIPE_TURN_KIND(fp_, kind_) \
    (((fp_)->nds_p4_content != 0u) ? ndsP4PipeTurnKind(fp_) : (s32)(kind_))
/* TRUE in a VS battle of three or four fighters: every content there draws
 * only its low detail, so it loads its low-detail battle pack
 * (fighters/battle/<kind>.fpc, p4_preview_pack.py --battle-out). */
sb32 ndsP4LowDetailBattle(void);
/* TRUE on the character selects: a content's preview has its low detail (owner
 * 2026-10-08, lower content fidelity; a preview panel is 42 pixels wide). */
sb32 ndsP4LowDetailSelect(void);
/* TRUE on the Results podium of a three- or four-fighter match: its contents
 * keep the battle's low detail there too (owner 2026-10-08), from the battle
 * pack and the low owner image; the original cast keeps its high detail. */
sb32 ndsP4LowDetailResults(void);
/* FALSE on the Results podium, where no fighter guards: a content's Main
 * keeps its nine guard-pose pointers NULL and its native package (2-11 KB)
 * stays unloaded. */
sb32 ndsP4GuardPosesNeeded(void);
/* ftmain.c's absorb dispatch: Ness's absorb routine, or the content's
 * absorb_hit after its turn to face the shot. */
void ndsP4ProcAbsorb(GObj *fighter_gobj);
/* ftCommonCapturePulledProcCapture for a grabber with a capture_status:
 * TRUE when it made the capture. */
sb32 ndsP4CustomCapture(GObj *fighter_gobj, GObj *capture_gobj);
/* ftCommonCaptureShoulderedProcInterrupt: TRUE when the holder's
 * shouldered_interrupt replaced the source's. */
sb32 ndsP4ShoulderedInterrupt(GObj *victim_gobj);
/* ftCommonCaptureYoshiProcCapture's status for a fighter `fighter_gobj`
 * whose capturer is set: the capturer's command_capture_status, or
 * `status_id`. */
s32 ndsP4CommandCaptureStatus(GObj *fighter_gobj, s32 status_id);
/* wpMarioFireballMakeWeapon: the fighter's (or its copied power's)
 * fireball row, or NULL for Mario's fireball. */
GObj *(*ndsP4Fireball(const FTStruct *fp))(GObj *fighter_gobj, Vec3f *pos);
/* ftCommonThrownSetStatusImmediate: TRUE when the thrower hides its
 * victims as Yoshi does. */
sb32 ndsP4ThrownHidden(const FTStruct *fp);
/* NDS_P4_COMPUTER_REFLECT_* bits; 0 for the original cast. */
u32 ndsP4ComputerReflect(const FTStruct *fp);
/* TRUE while a Ness-branch absorber content is in its own absorb statuses
 * (NDSP4Computer.absorb_first/_end). */
sb32 ndsP4ComputerAbsorbing(const FTStruct *fp);
/* The fighter as the CPU reflect checks see it: Fox for a content with
 * Fox's branch, NDS_P4_FOREIGN_FKIND for any other content, else its kind. */
s32 ndsP4ComputerReflectKind(const FTStruct *fp);
/* ftComputerCheckDetectTarget's reflector test on the target (Remix's
 * fighter_reflect row: Fox and Ness for the original cast). */
sb32 ndsP4ComputerTargetReflects(const FTStruct *fp);
/* ftComputerFollowObjectiveRecover, after its walk: the content's CPU
 * recovery_logic (Remix AI.asm custom_recovery_logic). */
void ndsP4ComputerRecover(FTStruct *fp);
/* ftComputerProcessAll, after the objective (AI.asm cpu_post_process). */
void ndsP4ComputerPostProcess(FTStruct *fp);
/* ftComputerSetCommand* that also takes Remix's input routine ids. */
void ndsP4ComputerSetCommandWaitShort(FTStruct *fp, s32 index);
void ndsP4ComputerSetCommandImmediate(FTStruct *fp, s32 index);
/* ftComputerUpdateInputs for a P4 content: the source's interpreter with
 * Remix's stick-X values and custom commands, run on every script the
 * content's CPU issues; FALSE (the original cast) leaves the tick to the
 * source's. */
sb32 ndsP4ComputerRunInputs(FTStruct *this_fp);
/* After a content's motion file loads: bind menu-motion script pointers. */
void ndsP4BindMenuScripts(u32 content);
/* NitroFS path for a P4 file id, or NULL. */
const char *ndsP4RelocAssetPath(u32 file_id);
/* Lab builds: a P4 file's dependency on a donor special file that a lab
 * stand-in replaces. The loader neither sizes nor loads it and leaves the
 * slots naming it NULL (the main's header words, its only readers). */
sb32 ndsP4LabSkipsDependency(u32 owner_asset, u32 dep_asset);
/* A content file's dependency named only by texture pointers its native
 * entry packets carry (NDSP4BakedRef): never loaded in a match. */
sb32 ndsP4NativeOwnsDependency(u32 owner_asset, u32 dep_asset);
/* One such pointer: TRUE resolves it to NULL. */
sb32 ndsP4NativeBakedRef(u32 owner_asset, u32 dep_asset, u32 slot, u32 target);
/* Reloc normalizer seams: a content's own animation files, and the
 * FTAttributes offset when asset_id is a content's main file (else 0). */
sb32 ndsP4IsFighterAnim(u32 asset_id);
sb32 ndsP4IsFighterAnimEvent32(u32 asset_id);
u32 ndsP4MainAttributesOffset(u32 asset_id);

/* Remix custom motion commands (first byte 0xD0..0xDC, src/Command.asm).
 * Called at every motion-event boundary read; executes and steps past custom
 * commands, returning the first vanilla command. `forward` selects Remix's
 * command_table_2 (the fast-forward loops). */
u32 *ndsP4RunRemixMotionEvents(GObj *fighter_gobj, FTMotionScript *ms,
                               sb32 forward);
static inline void *ndsP4MotionEventCursor(GObj *fighter_gobj,
                                           FTMotionScript *ms, sb32 forward)
{
    u32 *p = ms->p_script;

    if (__builtin_expect((p == NULL) || ((*p >> 24) < 0xD0u), 1))
    {
        return p;
    }
    return ndsP4RunRemixMotionEvents(fighter_gobj, ms, forward);
}

/* Remix hitbox overrides (Command.asm 0xD2 OVERRIDE HITBOX DIRECTION, 0xD8
 * SET HITBOX FGM), per port and hitbox. Remix clears a hitbox's pair when the
 * source makes that hitbox (create_hitbox_) and all four when it clears them
 * all (end_hitbox_). Only a hitbox the source made reads its pair, so the
 * make-time clear alone gives the same reads; attack_id 4 or more clears
 * all. Contents only. */
void ndsP4ResetHitboxOverrides(const FTStruct *fp, u32 attack_id);
/* ftMainParseMotionEvent's make-hitbox reads (battleship_ftmain.c): the
 * hitbox id is bits 23-25 of the event's first word. */
static inline void *ndsP4MakeAttackCursor(const FTStruct *fp,
                                          FTMotionScript *ms)
{
    if (__builtin_expect(ndsP4Content(fp) != 0u, 0))
    {
        ndsP4ResetHitboxOverrides(fp, (*(const u32 *)ms->p_script >> 23) & 7u);
    }
    return ms->p_script;
}
/* ftMainPlayHitSFX's sound (apply_fgm_): the attacker's override for that
 * hitbox replaces the source's, or with bit 15 plays after it. */
void ndsP4MakeHitPositionFGM(FTStruct *attacker_fp, FTAttackColl *attack_coll,
                             u16 fgm_id, f32 pos_x);
/* ftMainProcessHitCollisionStatsMain, once the victim's damage_lr is set
 * (apply_direction_, fighter hits only): forward launches away from the
 * attacker's facing, backward along it; then the source's stats call. It
 * keeps the hit's knockback values first (ndsP4PickedHitKnockback). */
void ndsP4UpdateHitDamageStats(const FTHitLog *hitlog, FTStruct *fp,
                               s32 damage_player, s32 damage_object_class,
                               s32 damage_object_kind, u16 flags,
                               u16 damage_stat_count);
/* The knockback values of the hit ndsP4UpdateHitDamageStats last saw for the
 * fighter (the one the hit search picked: its largest knockback): set
 * knockback, growth and base; zeros for a stage's hit. Palutena's counter
 * inherits them. */
void ndsP4PickedHitKnockback(const FTStruct *fp, s32 *weight, s32 *scale, s32 *base);

/* The fighter's SwordTrail.asm row for a SET AFTERIMAGE id >= 2, or NULL
 * (not its trail: the source then records and draws nothing). */
const NDSP4SwordTrail *ndsP4SwordTrail(const FTStruct *fp, u32 id);
/* ftMainProcParams' afterimage step for a Remix trail (SwordTrail.asm
 * initial_setup_ and axis_setup_): the source's Link-sword step on the row's
 * joint and axis. The caller applies the source's gate (no hitlag at the
 * proc's start, drawstatus not -1). */
void ndsP4UpdateSwordTrail(FTStruct *fp);

/* Remix TOPJOINT TRANSLATION MULTIPLIER (0xD3), per player port. */
extern f32 gNdsP4TranslationMultiplier[GMCOMMON_PLAYERS_MAX];
static inline f32 ndsP4TranslationMultiplier(const FTStruct *fp)
{
    return gNdsP4TranslationMultiplier[fp->player & 3u];
}

/* Remix SET ENV COLOR (0xD9, CharEnvColor.moveset_table), per player port:
 * 0, or the RGBA that replaces the stage light colour in the fighter's draw.
 * Every action change clears it. Its alpha is what the DS draws: 0 hides the
 * fighter, anything under 0xFF draws it translucent (Remix's alpha render
 * modes). The entries use it (Marth and Roy hidden in the beam, Banjo's
 * fade-in). */
extern u32 gNdsP4EnvColor[GMCOMMON_PLAYERS_MAX];
static inline u32 ndsP4EnvAlpha(const FTStruct *fp)
{
    u32 color = (fp->nds_p4_content != 0u) ?
        gNdsP4EnvColor[fp->player & 3u] : 0u;

    return (color != 0u) ? (color & 0xFFu) : 0xFFu;
}


#endif /* NDS_P4_H */
