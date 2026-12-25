#ifndef NDS_BATTLE_H
#define NDS_BATTLE_H

/* Runtime 2 battle path -- R2-01.
 *
 * docs/Smash64DS_Runtime2_SwitchPlan.md is the plan of record. This header is
 * the whole seam between src/nds/r2 and Runtime 1: src/nds/r2 owns battle scene
 * flow, Runtime 1 still owns the 60 Hz gameplay tick and the draw. Later phases
 * swap the renderer underneath without touching the loop again.
 *
 * The host side lives in src/port/taskman_seam.c under the same flag. Nothing
 * here exists when NDS_PATH is 0.
 */

/* Task 46 header idiom: this header does NOT #include nds_build_config.h (it is
 * force-included via CFLAGS -include). If the flag is undefined the include
 * order is broken and the build must fail loudly rather than silently compile
 * the R2 path out -- this project has paid for silent no-ops. */
#ifndef NDS_PATH
#error "nds_battle.h needs nds_build_config.h (CFLAGS -include)"
#endif

#include <nds/nds_startup.h>

/* FRAME PACING (src/port/taskman_seam_battle_host.c, "Frame pacing"): a
 * presented frame carries one logic tick or two and is shown for as many
 * VBlanks, so the game keeps the source's 60 ticks a second at 60 or 30
 * frames a second. The pace word is a boot-pokable choice; the lab's gate ROM
 * locks two (its replay digests must not depend on timing). */
#define NDS_BATTLE_PACE_AUTO 0u     /* one tick where the frame fits, else two */
#define NDS_BATTLE_PACE_60   1u     /* always one (lab: slow motion when late) */
#define NDS_BATTLE_PACE_30   2u     /* always two */
extern volatile u32 gNdsBattlePace;
/* The frame being built: its logic ticks, which are also its VBlanks. */
extern volatile u32 gNdsBattleFrameTicks;

/* What a battle, once it is loaded, may still take of the general heap, and what it
 * does without rather than touch (the frame queue's words, the waiting textures, the
 * bones of an electric hit). In the owner's match (Ike, Palutena, Fox, Mario on
 * Sector Z) the fight takes 51 KB up to the first list with every variant, and that
 * one wants 16 KB over 49 free (ndsFtrLeanWideScratch). */
#define NDS_BATTLE_KEEP_FREE (128u * 1024u)

#if NDS_PATH

/* Scene entry. Replaces the battle_playable arm of the NDS_DEV_SCENE_HARNESS
 * chain; runs the match to its natural end and returns. */
void ndsBattleRun(void);

/* Runtime 1 operations the R2 loop drives. */
void ndsHostBattlePrepare(void);
void ndsHostBattleIterationBegin(void);
u32 ndsHostBattleUpdateOnce(u32 update_index);
void ndsHostBattlePresent(void);
void ndsHostBattleFinish(void);
u32 ndsHostBattleNaturalMotionPassed(void);
u32 ndsHostBattlePlanFrame(void);   /* -> the frame's logic ticks */
u32 ndsHostBattleFitFrame(void);    /* after them: the same, or one more */
/* 1: the frame will be late even if its tick begins now (what a wait for a
 * peer's record costs). */
u32 ndsHostBattleTickOverdue(void);
u32 ndsHostBattleSpareTicks(void);  /* what the frame could give to work that may wait */
u32 ndsHostBattleUpdateMax(void);

/* ... and what is left of its own refreshes, without the queue's room. */
u32 ndsHostBattleOwnTicks(void);

#endif /* NDS_PATH */

#endif /* NDS_BATTLE_H */
