/* The battle host loop's operations (ndsHostBattle*, called by
 * src/nds/nds_battle.c and the menu router): prepare, plan a frame, one logic
 * tick, present, and finish, with the logic clock and the frame pacing,
 * the audio update, the campaign and continue playback drivers the walk
 * audits use, and the per-frame low-water samples. A slice of
 * taskman_seam.c. */

#include <nds/nds_battle.h>
#include <nds/nds_gx_stream.h>
#include <nds/nds_ifcommon_oam.h>
#include <nds/nds_load_ahead.h>
#include <nds/nds_lower_screen.h>
#include <nds/nds_native_wallpaper.h>
#include <nds/nds_net_session.h>
#include <nds/nds_hwmath_unit.h>
#include <sys/video.h>
#include <nds/nds_p5.h>

/* Effect-instance pool free count (efmanager.c:1720), sampled per presented
 * frame for the NDS_EFFECT_POOL low-water. See include/nds/nds_effects.h. */
extern s32 sEFManagerStructsFreeNum;
extern volatile u32 gNdsEffectPoolFreeMin;


/* The natural combat chain (wait/walk/dash-run/brake/turn/approach/attack/
 * damage/guard) needs more scripted frames than the old wait+walk proof. */
#define NDS_FIGHTER_NATURAL_MOTION_UPDATE_MAX 2400u
/* Remaining specials add long original recovery windows, especially Mario's
 * Super Jump Punch fall-special landing path. */
#define NDS_FIGHTER_BATTLE_PLAYABLE_UPDATE_MAX 9000u
#define NDS_FIGHTER_BATTLE_PLAYABLE_REALTIME_SMOKE_UPDATE_MAX 600u
#define NDS_FIGHTER_BATTLE_PLAYABLE_LIVE_UPDATE_MAX 216000u
#define NDS_BATTLE_PLAYABLE_EARLY_COMBAT_TICKS 1800u

/* The logic ticks of the frame being built, and its VBlanks ("Frame pacing"
 * below). Every reader of a presented frame's length reads this: the pose
 * engine's and the materials' drawn tick, the entry retirements, FireGrind. */
volatile u32 gNdsBattleFrameTicks = 2u;
/* The battle loop is not in a tick: it draws, presents or idles. */
volatile u32 gNdsBattleBetweenTicks;

/* P2-2p8 (2026-10-05): the cpuGetTiming of this presented frame's start (set
 * by ndsHostBattleIterationBegin, never 0 once set), for render-side
 * decisions that weigh the frame's elapsed work (the heavy-frame particle
 * LOD, battleship_lbparticle.c). 0 = no iteration has begun. */
volatile u32 gNdsBattleIterationStartTick;
#if defined(NDS_TICK_HUD) && NDS_TICK_HUD && \
    defined(NDS_DIAG_COUNTERS) && NDS_DIAG_COUNTERS
/* Census lab ROMs: the presented battle frame that calls the hook below
 * (0 = never), for a gdb breakpoint on the hook. */
volatile u32 gNdsLabCensusFrame __attribute__((used));
void __attribute__((noinline, used)) ndsLabCensusFrameHook(void)
{
    __asm__ volatile("" ::: "memory");
}
/* nds_renderer_texture_scene.c (NDS_VRAM_CENSUS_LIVE follows the counters). */
void ndsVramCensusContent(void);
#endif
#if NDS_CPU_PROFILE
/* The census window (include/nds/nds_cpu_profile.h). */
volatile unsigned int gNdsCpuProfileStart
    __attribute__((used, section(".data"))) = NDS_CPU_PROFILE_START;
volatile unsigned int gNdsCpuProfileFrames
    __attribute__((used, section(".data"))) = NDS_CPU_PROFILE_FRAMES;
#endif
static u32 sNdsBattlePlayablePacingStartTick;
static u32 sNdsBattlePlayableLastPresentVBlank;
static u32 sNdsBattlePlayableLastDeadFrames;
static u32 sNdsBattlePlayableLastRebirthFrames;
#if NDS_TICK_HUD
static u32 sNdsBattlePlayableTickHudLoopStartTick;
/* P2-2p8 Phase 0 replay digest of the two logic ticks of this presented
 * frame (src/port/nds_replay_digest.c); published as DGSA/DGSB. */
static u32 sNdsReplayDigest[2];
#if NDS_TICK_HUD
/* The digest exists only in the measuring ROM, so its ticks are the
 * instrument's: they are charged to HUD and left out of WORK (owner ruling
 * D12a). */
static u32 sNdsReplayDigestTicks;
/* NDS_TICK_HUD_SPAN_CLOCK (nds_startup.h): 1 times the per-bucket spans,
 * 0 skips their clock reads (the four-CPU gate ROM's default). */
volatile u32 gNdsTickHudSpans __attribute__((used, section(".data"))) =
    NDS_TICK_HUD_SPANS_DEFAULT;
#endif
#endif


static void ndsBattlePlayableAdvanceFastLogicClock(void)
{
}

static void ndsBattlePlayableAdvanceRealtimeLogicClock(void)
{
    /* The original scheduler advances this clock once per VI retrace before
     * the corresponding 60 Hz source update. Mode 163 batches those updates,
     * so preserve that exact one-tic/one-update contract here. */
    sySchedulerSetTicCount(sySchedulerGetTicCount() + 1u);
}

/* Defined next to the rest of the R2-07 R1 telemetry in
 * `src/import/battleship_mnvsresults.c`, which is where the span is closed. */
extern volatile u32 gNdsVSResultsTransitionStartTick;
extern volatile u32 gNdsVSResultsTransitionTicks;

/* Whether this seam runs the source controller read/update pair itself.
 *
 * NOW 0, and the earlier REFUTATION of this flag is WITHDRAWN. That test ran
 * before the publish interlock existed, so with this pair removed the surviving
 * double publishes still zeroed the tap and a working arm read as a dead one.
 *
 * What settled it was reading the linked binary instead of the sources.
 * `syMainThread5` builds and starts `syControllerThreadMain` through
 * `osCreateThread`/`osStartThread`, and `syControllerFuncRead` sits in roughly
 * ten taskman setup tables -- every scene's `func_controller`, Results included.
 * Both are reached ONLY through function pointers, never a direct call, so a
 * source grep reports them dead while the binary shows them live. Believing the
 * grep is what made every writer of `gSYControllerDevices` look innocent.
 *
 * With this pair at 1 the port and the source both drive the pipeline, and the
 * source always publishes last:
 *   1. seam reads     -- the rising edge lands in `unk04`
 *   2. seam publishes -- `button_tap` = 0x1000, `unk04` drained to 0
 *   3. `task_update` calls `func_controller` -> `syControllerFuncRead`, whose
 *      UPDATE event finds `sSYControllerIsUpdateData` already FALSE and parks
 *      itself in `sSYControllerWaitUpdate`
 *   4. on retrace the thread reaches controller.c:484, `else
 *      syControllerUpdateGlobalData();` -- raw and unconditional -- republishing
 *      `button_tap` = `unk04` = 0 while `button_hold` = `unk00` keeps 0x1000
 * Hence a tap that died with the hold intact, and an `InputSeenMask` of exactly
 * 0x1000 and never garbage: nothing was corrupting memory, a legitimate publish
 * was draining an empty accumulator. The interlock in
 * `src/import/battleship_sys_controller.c` cannot reach step 4 -- it renames the
 * decomp symbol at include time, so it guards the port's nine direct callers but
 * not the decomp's own three internal call sites. Stop competing instead: let
 * the source read and publish once per frame, as it does on the original. */
#ifndef NDS_SEAM_CONTROLLER_PAIR
#define NDS_SEAM_CONTROLLER_PAIR 0
#endif

/* include/nds/renderer_fighter_lean.h (slice 2b). */
void ndsFtrLeanAdmitBattleExit(void);

static void ndsBattlePlayableRecordLifecycleTaskmanExit(void)
{
    /* R2-07 R1. Opens the Battle -> Results transition bracket that
     * `ndsMNVSResultsRecordFrame` closes on its first tick. This is the last
     * point the battle owns, so the span is exactly the dead air the owner sees
     * with the final battle frame still on screen. Re-armed on every exit, so a
     * later exit simply moves the start later, which is the wanted behaviour. */
    gNdsVSResultsTransitionStartTick = cpuGetTiming();
    gNdsVSResultsTransitionTicks = 0u;
    gNdsSCVSBattleLifecycleTaskmanExitCount++;
    gNdsSCVSBattleLifecycleTaskmanStatus = (u32)sSYTaskmanStatus;
    gNdsSCVSBattleLifecycleTimeLimit = gSCManagerBattleState->time_limit;
    gNdsSCVSBattleLifecycleTimeRemain = gSCManagerBattleState->time_remain;
    gNdsSCVSBattleLifecycleTimePassed = gSCManagerBattleState->time_passed;
    gNdsSCVSBattleLifecycleGameStatus = gSCManagerBattleState->game_status;
    /* The battle owned BG2 only for its native wallpaper. Drop the cached
     * resident identity and queue an affine reset before the next scene takes
     * the overlay, so a rematch or Results load cannot inherit this camera. */
    ndsNativeWallpaperInvalidate();
    /* P2-2p8 Phase 1 slice 2b: the battle's texture regions end here --
     * admitted fighter textures stop being pinned, the cache lets go of
     * everything in bank D, and D goes back to BG3 before the next scene can
     * use it (the remap itself waits for that scene's first displayed 3D
     * frame, so this final battle frame keeps its texels). */
    ndsFtrLeanAdmitBattleExit();
}

static void ndsAudioBackendUpdate(void)
{
    ndsAudioBgmUpdate();
    syAudioUpdateBGMState();
    ndsAudioFgmUpdate();
}

/* THE SCENE UPDATE THE BATTLE RUNNER TICKS (P2-6, 2026-09-05). The source
 * loop calls tfunc->scene_update (taskman.c:1076/:1096), which
 * syTaskmanLoadScene set from the running scene's own func_update
 * (:1166): scVSBattleFuncUpdate for the VS match, sc1PGameFuncUpdate for
 * the ladder fight, sc1PBonusStageFuncUpdate and sc1PTrainingModeFuncUpdate
 * for theirs. This runner had the VS name hard-wired, which was right while
 * VS was the only battle. The VS match keeps its port wrapper (the
 * scVSBattleFuncUpdate this file always called, which is not the base
 * function the setup carries); every other battle kind gets the update the
 * taskman recorded for it. */
static void ndsSeamSceneUpdate(void)
{
#if NDS_1P_GAME
    if ((gSCManagerSceneData.scene_curr != (u8)nSCKindVSBattle) &&
        (sSYTaskmanDefaultFunction.scene_update != NULL))
    {
        sSYTaskmanDefaultFunction.scene_update();
        return;
    }
#endif
    scVSBattleFuncUpdate();
}

static void ndsRunMarioFoxProofUpdate(volatile u32 *counter)
{
#if NDS_SHIP_TELEMETRY || NDS_TICK_HUD
    u32 start = cpuGetTiming();
#endif
#if NDS_TICK_HUD
    u32 phase_start = start;
#endif

    ndsSeamSceneUpdate();
#if NDS_TICK_HUD
    {
        u32 phase_ticks = cpuGetTiming() - phase_start;
#if NDS_TICK_HUD
        gNdsTickHudSourceTicks += phase_ticks;
#endif
    }
    phase_start = cpuGetTiming();
#endif
    ndsAudioBackendUpdate();
#if NDS_TICK_HUD
    {
        u32 phase_ticks = cpuGetTiming() - phase_start;
#if NDS_TICK_HUD
        gNdsTickHudAudioTicks += phase_ticks;
#endif
    }
#endif
#if NDS_SHIP_TELEMETRY || NDS_TICK_HUD
    gNdsRendererProfileUpdateTicks = cpuGetTiming() - start;
#endif
    dSYTaskmanUpdateCount++;
#if NDS_SHIP_TELEMETRY
    gNdsTaskmanBoundedUpdateCount = dSYTaskmanUpdateCount;
    if (counter != NULL)
    {
        (*counter)++;
    }
    NDS_DIAG(gNdsSCVSBattleOriginalUpdateCount++);
    gNdsSCVSBattleOriginalUpdateResult =
        NDS_SCVSBATTLE_ORIGINAL_UPDATE_PASS;
    gNdsSCVSBattleOriginalSetupMask |=
        NDS_SCVSBATTLE_SETUP_TASKMAN_UPDATE_READY;
#else
    (void)counter;
#endif
}

static void ndsBattlePlayablePacingStart(u32 fast_logic)
{
    u32 phase;
    u32 vblank = ndsPlatformVBlankCount();

    sNdsBattlePlayablePacingStartTick = cpuGetTiming();
    gNdsBattlePlayablePacingResult = 0;
    gNdsBattlePlayablePacingMode = fast_logic;
    gNdsBuildModeCanonicalWord =
        (fast_logic == 0u) ? NDS_BUILD_MODE_CANO_WORD : 0u;
    gNdsBuildModeShippedWord =
        (fast_logic == 0u) ? NDS_BUILD_MODE_SHIP_WORD : 0u;
    gNdsBuildModeFastWord =
        (fast_logic != 0u) ? NDS_BUILD_MODE_FAST_WORD : 0u;
    gNdsBattlePlayablePacingLogicFrames = 0;
    /* MATCH_START can stop inside an update. Capture the task's real baseline
     * when pacing restarts at the next iteration, including Sudden Death. */
    gNdsBattlePlayablePacingUpdateBase = dSYTaskmanUpdateCount;
    gNdsBattlePlayablePacingPresentedFrames = 0;
#if NDS_TICK_HUD
    ndsPlatformTickHudReset();
#endif
    gNdsBattlePlayablePacingDrawCalls = 0;
    gNdsBattlePlayablePacingTimerTicks = 0;
    gNdsBattlePlayablePacingPresentFpsX10 = 0;
    gNdsBattlePlayablePacingLogicFpsX10 = 0;
    gNdsBattlePlayablePacingVBlankStart = vblank;
    gNdsBattlePlayablePacingVBlanks = 0u;
    gNdsBattlePlayablePacingPresentIntervalMin = 0xffffffffu;
    gNdsBattlePlayablePacingPresentIntervalMax = 0u;
    for (phase = 0u;
         phase < NDS_BATTLE_PLAYABLE_PACING_INTERVAL_BUCKET_COUNT;
         phase++)
    {
        gNdsBattlePlayablePacingPresentIntervalBucket[phase] = 0u;
    }
    gNdsBattlePlayablePacingCadenceViolationCount = 0u;
    for (phase = 0u;
         phase < NDS_BATTLE_PLAYABLE_PACING_PHASE_COUNT;
         phase++)
    {
        gNdsBattlePlayablePacingPhasePresentCount[phase] = 0u;
        gNdsBattlePlayablePacingPhaseSlipCount[phase] = 0u;
    }
    sNdsBattlePlayableLastPresentVBlank = vblank;
    sNdsBattlePlayableLastDeadFrames =
        gNdsFighterBattlePlayableDeadFrames;
    sNdsBattlePlayableLastRebirthFrames =
        gNdsFighterBattlePlayableRebirthDownFrames +
        gNdsFighterBattlePlayableRebirthStandFrames +
        gNdsFighterBattlePlayableRebirthWaitFrames;
    if (fast_logic == 0u)
    {
        ndsPlatformSetOriginalSpriteOverlayEnabled(TRUE);
        if ((gSCManagerBattleState != NULL) &&
            ((u32)gSCManagerBattleState->gkind <= 8u) &&
            (gSCManagerSceneData.scene_curr != nSCKind1PTrainingMode))
        {
            /* Pay the single 84,480-byte NitroFS upload during battle setup.
             * The renderer owner replaces this setup affine from the live
             * camera before the first presented battle frame. Training draws
             * its own backdrop (the static wallpaper). A VS battle's
             * wallpaper tiles upload at its first submitted frame instead,
             * into a lent bank C (P8 V5, nds_native_wallpaper.c). */
            (void)ndsNativeBattleWallpaperPreload(
                (u32)gSCManagerBattleState->gkind);
        }
    }
}

static void ndsBattlePlayablePacingUpdate(void)
{
    u32 ticks = cpuGetTiming() - sNdsBattlePlayablePacingStartTick;

    gNdsBattlePlayablePacingTimerTicks = ticks;
    gNdsBattlePlayablePacingVBlanks =
        ndsPlatformVBlankCount() - gNdsBattlePlayablePacingVBlankStart;
    if (ticks != 0u)
    {
        gNdsBattlePlayablePacingPresentFpsX10 =
            (u32)ndsHwMathDivideLead(
                (s64)((u64)gNdsBattlePlayablePacingPresentedFrames *
                      BUS_CLOCK * 10u), (s64)ticks);
        gNdsBattlePlayablePacingLogicFpsX10 =
            (u32)ndsHwMathDivideLead(
                (s64)((u64)gNdsBattlePlayablePacingLogicFrames *
                      BUS_CLOCK * 10u), (s64)ticks);
    }
    /* Short samples still need enough completed presentations to distinguish
     * sustained cadence from startup. Lifecycle verification resets this
     * epoch after its synchronized MATCH_START debugger stop. */
    if ((gNdsBattlePlayablePacingPresentedFrames >= 180u) ||
        (gNdsBattlePlayablePacingMode != 0u))
    {
        gNdsBattlePlayablePacingResult = NDS_BATTLE_PLAYABLE_PACING_PASS;
    }
}

static void ndsBattlePlayablePacingFinish(void)
{
    ndsBattlePlayablePacingUpdate();
    if (gNdsBattlePlayablePacingPresentIntervalMin == 0xffffffffu)
    {
        gNdsBattlePlayablePacingPresentIntervalMin = 0u;
    }
    gNdsBattlePlayablePacingResult = NDS_BATTLE_PLAYABLE_PACING_PASS;
}

static u32 ndsBattlePlayablePacingPhase(void)
{
    u32 rebirth_frames =
        gNdsFighterBattlePlayableRebirthDownFrames +
        gNdsFighterBattlePlayableRebirthStandFrames +
        gNdsFighterBattlePlayableRebirthWaitFrames;

    if ((gSCManagerBattleState == NULL) ||
        (gSCManagerBattleState->game_status == nSCBattleGameStatusWait))
    {
        return NDS_BATTLE_PLAYABLE_PACING_PHASE_COUNTDOWN;
    }
    if (gSCManagerBattleState->game_status != nSCBattleGameStatusGo)
    {
        return NDS_BATTLE_PLAYABLE_PACING_PHASE_RESULTS;
    }
    if ((gNdsFighterBattlePlayableDeadFrames !=
         sNdsBattlePlayableLastDeadFrames) ||
        (rebirth_frames != sNdsBattlePlayableLastRebirthFrames))
    {
        return NDS_BATTLE_PLAYABLE_PACING_PHASE_KO_REBIRTH;
    }
    if (gSCManagerBattleState->time_passed <
        NDS_BATTLE_PLAYABLE_EARLY_COMBAT_TICKS)
    {
        return NDS_BATTLE_PLAYABLE_PACING_PHASE_EARLY_COMBAT;
    }
    return NDS_BATTLE_PLAYABLE_PACING_PHASE_LATE_COMBAT;
}

void __attribute__((noinline, used)) ndsBattlePlayableFrameCompleteMarker(void)
{
    __asm__ volatile("" ::: "memory");
}

#if NDS_FOUR_CPU_STRESS && NDS_TICK_HUD
/* The four-CPU whole-match tick sampler consumes the in-guest 128-entry ring,
 * so the debugger only needs to wake often enough to drain that ring before it
 * wraps. Breaking on FrameComplete every presented frame makes GDB dominate
 * the measurement run. Keep that universal marker unchanged for all existing
 * harnesses, and expose a stress-only drain point every 32 presents instead.
 * 32 divides the sampler's 96-frame stop stride, leaves 4x ring-wrap margin,
 * and is compiled out of shipping and the non-stress Boundary regression
 * configurations. The P2-2 four-CPU Boundary arm is its only gate owner. */
void __attribute__((noinline, used)) ndsBattlePlayableTickHudSparseMarker(void)
{
    __asm__ volatile("" ::: "memory");
}
#endif

static void ndsBattlePlayablePresentFrame(void)
{
#if NDS_SHIP_TELEMETRY || NDS_TICK_HUD
    u32 start = cpuGetTiming();
    u32 draw_start;
    u32 hud_start;
#endif
    u32 logic_tick;

    gNdsRendererProfileFrameCount++;
#if defined(NDS_LAB_STACK_PAINT) && NDS_LAB_STACK_PAINT
    {
        extern void portCoroutineLabStackScan(void);

        if ((gNdsRendererProfileFrameCount & 255u) == 1u)
        {
            portCoroutineLabStackScan();
        }
    }
#endif
#if NDS_SHIP_TELEMETRY
    ndsRendererProfileFrameBegin();
#endif


    NDS_FREEZE_DIAGNOSTICS_MARK(NDS_FREEZE_BREADCRUMB_DRAW_START);
    /* REWIND THE SOURCE DISPLAY-LIST HEADS FOR THIS FRAME. This is a freeze fix,
     * not hygiene, and it is the source's own per-frame reset -- taskman.c
     * :1093-1100 runs it before every scene draw, and the Results loop below
     * (:7040) already does. The battle loop never did, so `gSYTaskmanDLHeads`
     * advanced monotonically for the whole session while `sSYTaskmanDLBuffers`
     * stayed 60 KiB, and BattleShip catches that itself:
     * `syTaskmanCheckBufferLengths` (decomp sys/taskman.c:329) ends in
     * `while (TRUE);`, so the overrun presents as a total freeze with a moving
     * picture one moment and a dead one the next.
     *
     * Measured 2026-07-31, reproduced twice on a START rematch and confirmed by
     * the owner ("froze at 52 secs left again on the 2nd match"): PC spinning at
     * taskman.c:338, kind 0, `used=61488` against `len=61440` -- 48 bytes over,
     * with head 0 running into buffer 1's allocation, `MALLOCOVF=0` and the
     * graphics heap at `used=0`. One match's emission very nearly fits, which is
     * exactly why match one always survived and match two died a few seconds in.
     *
     * `ndsFighterDisplayContractCapture` (reloc_backend_renderer_dl.c:10998)
     * already knew: it saves the heads AND the graphics-heap pointer around each
     * fighter's source draw and restores them after. That fixed the fighter path
     * locally and left every other source draw -- stage, sprites, camera,
     * effects -- accumulating.
     *
     * The graphics heap deliberately does NOT get a reset here: it measured
     * `used=0` at the freeze, so nothing accumulates in it (the fighter contract
     * owns its only consumer and rewinds it itself), and rewinding an arena the
     * port may hold pointers into would be new risk bought for no measured
     * need. Add it only if a capture ever shows taskman.c:344 instead of :338.
     *
     * 2026-08-02: A CAPTURE SHOWED taskman.c:344, so the reset is here now, and
     * this is the owner's "hitting Fox's shield freezes match sometimes".
     *
     * `used=0` was true of the frame that was sampled and false of the frame the
     * freeze lands on -- the graphics heap leaks SIXTEEN BYTES A FRAME on this
     * path, and the two captures prove it is a leak rather than a high-water:
     *
     *   graphics heap 53,248 -> spun at used=53,264 after 3,328 presented frames
     *   graphics heap 81,920 -> spun at used=81,936 after 5,120 presented frames
     *
     * Same +16 overshoot at both sizes, and 81,920/53,248 = 5,120/3,328 to three
     * decimal places. 53,248/3,328 is exactly 16 bytes per frame, which is one
     * `Light` (ftdisplaylights.c:26 bumps the heap by one and nothing gives it
     * back) or one `Vtx` -- and `scVSBattleFuncLights` runs once per frame.
     * Growing the heap only buys frames, which is why the re-budget in
     * battleship_scvsbattle.c moved the freeze without removing it.
     *
     * The other frame loop in this file has always done it (see the
     * `syTaskmanResetGraphicsHeap` beside `func_80004AB0` in the fast-verify
     * block), citing taskman.c:1093-1100 -- "resets these arenas before every
     * source scene draw", both arenas, which is the source contract this path
     * was honouring by half. `ndsFighterDisplayContractCapture` saving and
     * restoring the pointer around the fighter draw is what made the leak
     * invisible: it hides the fighter's own consumption, so what accumulates is
     * everything else, at a rate small enough to take minutes.
     *
     * The "pointers into the arena" risk is why the reset goes HERE, at the top
     * of the present, in the same position and order the other loop uses: the
     * arena's contents are per-frame display data that has already been consumed
     * by the previous frame's flush. */
    /* P2-3r13: last point at which this frame's graphics-heap peak is readable
     * for everything the fighter draw did not roll back. */
    ndsTaskmanSampleGraphicsHeap();
    syTaskmanResetGraphicsHeap();
    func_80004AB0();
    ndsPlatformBeginFrame();
    ndsSObjPreviewBeginFrame();
#if NDS_SHIP_TELEMETRY || NDS_TICK_HUD
    draw_start = cpuGetTiming();
#endif
    ndsFighterMarioFoxStageGCDrawAllLoopPresentHardwareFrame();
    ndsSObjPreviewEndFrame();
#if NDS_SHIP_TELEMETRY || NDS_TICK_HUD
    gNdsRendererProfileDrawTicks = cpuGetTiming() - draw_start;
#endif
    gNdsBattlePlayablePacingDrawCalls++;
#if NDS_SHIP_TELEMETRY || NDS_TICK_HUD
    hud_start = cpuGetTiming();
#endif
    ndsPlatformRenderDebugHud();
#if NDS_SHIP_TELEMETRY || NDS_TICK_HUD
    gNdsRendererProfileHudTicks = cpuGetTiming() - hud_start;
#endif
    /* A complete battle frame: it ends a transition hold that nothing ended
     * before it (a branch otherwise) and releases the loading cover. */
    ndsPlatformTransitionThaw();
    ndsVideoSetTransitionBlackout(FALSE);
    ndsAudioReleaseDeferredBGM();
    ndsPlatformEndFrame();
    /* The first picture has taken its wallpaper: the load is over, and nothing
     * is read ahead under the match. */
    ndsLoadAheadEnd();
    logic_tick = sySchedulerGetTicCount();
    ndsOsPostVBlank();
    ndsOsRunThreads();
    /* sySchedulerVRetrace performs required VI/client work but also increments
     * the original shared tic. Realtime game time already advanced once per
     * source update, so presentation must not add another logic tic. */
    sySchedulerSetTicCount(logic_tick);
    gNdsFrameCounter++;
#if defined(NDS_TICK_HUD) && NDS_TICK_HUD && \
    defined(NDS_DIAG_COUNTERS) && NDS_DIAG_COUNTERS
    /* Census lab ROMs: one unconditional gdb stop at the poked frame
     * (scripts/tools/vram_census.ps1) instead of a conditional stop every
     * frame, which the heavier stages did not survive. */
    if (gNdsFrameCounter == gNdsLabCensusFrame)
    {
        /* P8 V4: each live texture's content (hash, colours, 4x4 fit). */
        ndsVramCensusContent();
        ndsLabCensusFrameHook();
    }
#endif
    gNdsBattlePlayablePacingPresentedFrames++;
#if defined(NDS_LAB_HEAP_SQUEEZE) && NDS_LAB_HEAP_SQUEEZE
    /* P8 S2 heap squeeze (lab, CPPFLAGS=-DNDS_LAB_HEAP_SQUEEZE=16384): the
     * battle's first presented frame takes this many bytes of the general
     * heap for the rest of the match (the next scene's heap reset returns
     * them), so the match runs that far below its own low-water. */
    if (gNdsBattlePlayablePacingPresentedFrames == 1u)
    {
        (void)syTaskmanMalloc(NDS_LAB_HEAP_SQUEEZE, 0x8);
    }
#endif
    /* The battle-time low-water of the taskman general heap, which is the
     * number every memory decision on this target turns on:
     * ifCommonSetMaxNumGObj caps the GObj pool the instant it drops under
     * 25,600 and never lifts the cap, and until 2026-08-01 nothing sampled it
     * during a match -- the soak's end-of-run read is the Results scene, where
     * the heap has already been rewound. Two subtractions per presented
     * frame. */
    {
        u32 free_now = (u32)((uintptr_t)gSYTaskmanGeneralHeap.end -
                             (uintptr_t)gSYTaskmanGeneralHeap.ptr);

        if (free_now < gNdsTaskmanGeneralHeapFreeMin)
        {
            gNdsTaskmanGeneralHeapFreeMin = free_now;
        }
    }
    /* The DObj high-water, which is the other half of the same budget and had
     * no instrument until 2026-08-01. gcGetDObjSetNextAlloc (objman.c:692)
     * grows the pool out of gSYTaskmanGeneralHeap 136 bytes at a time and --
     * unlike GObjs, which ifCommonSetMaxNumGObj caps -- has NO ceiling, so a
     * DObj peak is heap claimed for the rest of the match. Routing an effect to
     * its source implementation trades a shared template for a real DObj tree,
     * and this is what prices that trade: peak x 136 bytes against the margin
     * between the low-water above and the 25,600 latch. */
    if ((u32)sGCDrawsActiveNum > gNdsGCDrawsActiveMax)
    {
        gNdsGCDrawsActiveMax = (u32)sGCDrawsActiveNum;
    }
    /* Saturation of the NDS_EFFECT_POOL bound. This is what sizes the pool
     * from measurement instead of a guess: the depth is right when the
     * low-water sits just above the source's 5-free refusal cut during heavy
     * combat, because that is the smallest pool that never refuses a cosmetic
     * effect the player would have seen. */
    if ((sEFManagerStructsFreeNum >= 0) &&
        ((u32)sEFManagerStructsFreeNum < gNdsEffectPoolFreeMin))
    {
        gNdsEffectPoolFreeMin = (u32)sEFManagerStructsFreeNum;
    }
#if NDS_SHIP_TELEMETRY || NDS_TICK_HUD
    gNdsRendererProfilePresentTicks = cpuGetTiming() - start;
#endif
#if NDS_SHIP_TELEMETRY
    ndsRendererProfileFramePublish();
#endif
    ndsBattlePlayablePacingUpdate();
}

/* FRAME PACING (2026-12-21). A presented frame carries one logic tick and is
 * shown for one VBlank, or carries two and is shown for two. The game runs the
 * source's 60 ticks a second either way; only how many of its states are drawn
 * changes, 60 or 30 a second.
 *
 * The choice is made after the frame's first tick, from the time that is
 * really left (ndsHostBattleFitFrame): the draw may start once the frame
 * before it has swapped in, and must flush before the next retrace. When the
 * last draws would not fit there, the frame takes its second tick and a
 * second VBlank, as every frame did before. A long tick is absorbed first:
 * after a one-tick frame's flush the next logic starts at once
 * (ndsPlatformPresentLeadWhole), on all the time its draw left. With the frame
 * queue (nds_platform.c) the draw does not wait for that swap either: it is
 * recorded, and the frame is sent at the swap before its own.
 *
 * A tick that is going to be drawn evaluates the fighters' body joints and
 * steps the material animations; the first of a planned pair skips both. A
 * match too heavy for one tick a frame must therefore plan two, not find out
 * every time: `one` holds the plan. It is dropped when frames planned for one
 * tick keep needing the second or come late (`slips`), and taken up after a
 * run of two-tick frames that one tick would have fitted, a longer run each
 * time it had to be dropped soon. A draw is estimated at the median of the
 * last three: a single frame that builds a fighter's list or uploads a
 * texture comes late once and says nothing about the next.
 *
 * In a lockstep match every console plans for itself, by its own clock, so a
 * tick must compute the same whether or not a draw follows it. The two things
 * above that a planned pair's first tick skips are therefore done on every
 * tick there ("exact ticks"): the body's joints, which the tick's hit tests
 * read, and the material animations. A frame of one tick pays nothing for it. */
#define NDS_BATTLE_VBLANK_TICKS 560190u     /* 263 lines of 2,130 */
/* Free time a one-tick frame keeps before its retrace: the flush and the
 * geometry engine's last commands, more after each late frame. */
#define NDS_BATTLE_PACE_MARGIN 12000u
#define NDS_BATTLE_PACE_MARGIN_STEP 8000u
#define NDS_BATTLE_PACE_MARGIN_MAX 60000u
/* ... and what a run of two-tick frames must show to be spare: the frame's
 * work outside its tick and draw (~25K) and room for the next ones to vary. */
#define NDS_BATTLE_PACE_ENTER_ROOM 30000u
/* (2026-12-22: 2 and 8 frames, were 6 and 24. On a real DS the owner saw the
 * drop from 60 to a held 30 more than anything else, and half of the frames
 * held there would have fitted: a busy second should mix, not hold.) */
#define NDS_BATTLE_PACE_ENTER_RUN 2u
#define NDS_BATTLE_PACE_ENTER_RUN_MAX 8u
/* A frame that slipped adds 2, one that kept its VBlank takes 1 back: up to
 * one slip in three frames is kept up with, ten in a row are not. */
#define NDS_BATTLE_PACE_SLIP 2u
#define NDS_BATTLE_PACE_SLIP_LEAVE 20u
#define NDS_BATTLE_PACE_SETTLED 60u

#ifndef NDS_BATTLE_PACE
#define NDS_BATTLE_PACE NDS_BATTLE_PACE_AUTO
#endif
volatile u32 gNdsBattlePace __attribute__((used, section(".data"))) =
    NDS_BATTLE_PACE;
/* Frames planned for one tick that took the second, and that came late. */
volatile u32 gNdsBattlePaceExtended;
/* Exact ticks outside a lockstep match too (lab: replay digests that do not
 * depend on the plan). */
#if defined(NDS_BENCHMARK) && NDS_BENCHMARK
volatile u32 gNdsBattleExactTicks __attribute__((used)) = 1u;
#else
volatile u32 gNdsBattleExactTicks __attribute__((used));
#endif
volatile u32 gNdsBattlePaceLate;
static struct
{
    u32 one;            /* frames are planned for one tick */
    u32 planned;        /* this frame was */
    u32 draw;           /* the next draw's estimate, start to flush, ticks */
    u32 draws[2];       /* the last two draws */
    u32 tick;           /* a drawn tick's average */
    u32 margin;
    u32 slips;
    u32 fit_run;        /* two-tick frames in a row that one would have fitted */
    u32 enter_run;      /* how long that run must be */
    u32 kept;           /* one-tick frames since the plan was taken up */
} sNdsBattlePace;

/* A match opens at one tick a frame, on a stage without fighters yet: a tick and a
 * draw of its first pictures took some 150K ticks with four of them on their way
 * (2026-12-23). Opened at two, its first three pictures stood for two VBlanks each,
 * four fifths of that waiting. */
static void ndsBattlePaceReset(void)
{
    memset(&sNdsBattlePace, 0, sizeof(sNdsBattlePace));
    sNdsBattlePace.one = 1u;
    sNdsBattlePace.draw = NDS_BATTLE_VBLANK_TICKS / 2u;
    sNdsBattlePace.draws[0] = NDS_BATTLE_VBLANK_TICKS / 2u;
    sNdsBattlePace.draws[1] = NDS_BATTLE_VBLANK_TICKS / 2u;
    sNdsBattlePace.tick = NDS_BATTLE_VBLANK_TICKS / 4u;
    sNdsBattlePace.margin = NDS_BATTLE_PACE_MARGIN;
    sNdsBattlePace.enter_run = NDS_BATTLE_PACE_ENTER_RUN;
    gNdsBattleFrameTicks = 2u;
}

/* THE FRAME QUEUE's frames, by number, from their sealing to their swap. */
static struct
{
    u32 phase;
    u32 vblanks;                /* how many it was to be shown after the last */
    u32 target;
} sNdsBattleQueued[4];
static u32 sNdsBattleQueueAccounted;    /* the first one not yet accounted */
static u32 sNdsBattleQueueLive;         /* the last frame went through it */
/* What the engine takes for a frame it is sent: a chain of transfers like the
 * last one, and the last polygons after it. */
static u32 ndsBattleQueueSend(void)
{
    const u32 last = ndsGxsSendTicks();

    return ((last < 40000u) ? 40000u : ((last > 240000u) ? 240000u : last)) +
        8000u;
}

static void ndsBattlePaceSlip(void)
{
    sNdsBattlePace.slips += NDS_BATTLE_PACE_SLIP;
    if (sNdsBattlePace.slips < NDS_BATTLE_PACE_SLIP_LEAVE)
    {
        return;
    }
    if (sNdsBattlePace.kept >= NDS_BATTLE_PACE_SETTLED)
    {
        sNdsBattlePace.enter_run = NDS_BATTLE_PACE_ENTER_RUN;
    }
    else if (sNdsBattlePace.enter_run < NDS_BATTLE_PACE_ENTER_RUN_MAX)
    {
        sNdsBattlePace.enter_run *= 2u;
    }
    sNdsBattlePace.one = 0u;
    sNdsBattlePace.fit_run = 0u;
}

/* The frame just flushed: what its draw cost, and whether it made its
 * retrace. */
#if NDS_PLAYTEST_LINES
/* The match's start, and whether its pictures are held (ndsBattlePlaytestSlowly). */
#define NDS_PLAYTEST_START_PICTURES 330u
static u32 sNdsBattleSlowly;
#endif

static void ndsBattlePaceNote(u32 draw, u32 late)
{
    const u32 a = sNdsBattlePace.draws[0];
    const u32 b = sNdsBattlePace.draws[1];
    const u32 low = (a < b) ? a : b;
    const u32 high = (a < b) ? b : a;

#if NDS_PLAYTEST_LINES
    if (sNdsBattleSlowly != 0u)
    {
        return;
    }
#endif
    sNdsBattlePace.draw = (draw < low) ? low : ((draw > high) ? high : draw);
    sNdsBattlePace.draws[1] = a;
    sNdsBattlePace.draws[0] = draw;
    if (sNdsBattlePace.planned != 0u)
    {
        if (gNdsBattleFrameTicks != 1u)
        {
            gNdsBattlePaceExtended++;
            ndsBattlePaceSlip();
        }
        else if (late != 0u)
        {
            gNdsBattlePaceLate++;
            sNdsBattlePace.margin += NDS_BATTLE_PACE_MARGIN_STEP;
            if (sNdsBattlePace.margin > NDS_BATTLE_PACE_MARGIN_MAX)
            {
                sNdsBattlePace.margin = NDS_BATTLE_PACE_MARGIN_MAX;
            }
            ndsBattlePaceSlip();
        }
        else
        {
            sNdsBattlePace.kept++;
            if (sNdsBattlePace.slips != 0u)
            {
                sNdsBattlePace.slips--;
            }
            if (sNdsBattlePace.margin > NDS_BATTLE_PACE_MARGIN)
            {
                sNdsBattlePace.margin -=
                    (sNdsBattlePace.margin - NDS_BATTLE_PACE_MARGIN + 63u) >> 6;
            }
        }
        return;
    }
    if ((sNdsBattlePace.tick + sNdsBattlePace.draw +
         NDS_BATTLE_PACE_ENTER_ROOM) > NDS_BATTLE_VBLANK_TICKS)
    {
        sNdsBattlePace.fit_run = 0u;
        return;
    }
    if (++sNdsBattlePace.fit_run >= sNdsBattlePace.enter_run)
    {
        sNdsBattlePace.one = 1u;
        sNdsBattlePace.slips = 0u;
        sNdsBattlePace.kept = 0u;
    }
}

/* When this frame's draw began, 0 outside a draw. */
static u32 sNdsBattleDrawStart;

/* Ticks this frame could still give to work that may as well wait: what is left
 * until its retrace, less the draw (what remains of it, once it runs) and the
 * margin. A frame that will miss its retrace anyway has the next one's. */
u32 ndsHostBattleSpareTicks(void)
{
    u32 rest = sNdsBattlePace.draw + sNdsBattlePace.margin;
    u32 target = sNdsBattlePlayableLastPresentVBlank;
    u32 left;

    if (sNdsBattleQueueLive != 0u)
    {
        const u32 spent = (sNdsBattleDrawStart != 0u) ?
            (cpuGetTiming() - sNdsBattleDrawStart) : 0u;
        const u32 send = ndsBattleQueueSend();

        rest = send + sNdsBattlePace.margin +
            ((sNdsBattlePace.draw > spent) ?
                 (sNdsBattlePace.draw - spent) : 0u) +
            ndsPlatformQueueTicksToFree(send);
        left = ndsPlatformTicksUntilVBlank(ndsPlatformQueueLastSwap() +
                                           gNdsBattleFrameTicks);
        return (left > rest) ? (left - rest) : 0u;
    }
    if (sNdsBattleDrawStart != 0u)
    {
        const u32 spent = cpuGetTiming() - sNdsBattleDrawStart;

        rest = (rest > (spent + sNdsBattlePace.margin)) ? (rest - spent) :
            sNdsBattlePace.margin;
    }
    else
    {
        target = ndsPlatformPresentLeadSwap(target);
    }
    left = ndsPlatformTicksUntilVBlank(target + gNdsBattleFrameTicks);
    if ((left + sNdsBattlePace.margin) < rest)
    {
        left += NDS_BATTLE_VBLANK_TICKS;
    }
    return (left > rest) ? (left - rest) : 0u;
}

/* What of its own refreshes this frame has left, by the work it has done -- the waits
 * are not in it -- the draw it still has to do, and what comes after a draw: 33K ticks
 * in the median of 191 frames, 10K to 63K. The queue's room is not asked: a frame that
 * has none of its own is a long one, whoever makes up for it. */
#define NDS_BATTLE_AFTER_DRAW 33000u
u32 ndsHostBattleOwnTicks(void)
{
    const u32 now = cpuGetTiming();
    const u32 spent = (sNdsBattleDrawStart != 0u) ?
        (now - sNdsBattleDrawStart) : 0u;
    const u32 used = (now - gNdsBattleIterationStartTick) +
        ((sNdsBattlePace.draw > spent) ? (sNdsBattlePace.draw - spent) : 0u) +
        NDS_BATTLE_AFTER_DRAW;
    const u32 all = NDS_BATTLE_VBLANK_TICKS * gNdsBattleFrameTicks;

    return ((gNdsBattleIterationStartTick != 0u) && (used < all)) ?
        (all - used) : 0u;
}

/* A led frame's phase and VBlanks, accounted when it is retired (bounded
 * pipelining, nds_platform.c ndsPlatformPresentLeadEnable). */
static u32 sNdsBattlePlayableLeadPhase;
static u32 sNdsBattlePlayableLeadVBlanks;

static void ndsBattlePlayableAccountPresent(u32 phase, u32 vblanks, u32 actual);

/* The led frame before this one has its swap retrace committed before this
 * frame draws, and is accounted at the VBlank it was swapped in at. */
static void ndsBattlePlayableRetireLed(void)
{
    const u32 wait_start = cpuGetTiming();
    const u32 led = ndsPlatformPresentLeadRetire();
    const u32 waited = cpuGetTiming() - wait_start;

#if NDS_TICK_HUD
    gNdsTickHudVBlankWaitTicks += waited;
#endif
    /* The particle LOD reads this iteration's work from its start stamp; the
     * wait for the led frame's swap is not work. */
    if (gNdsBattleIterationStartTick != 0u)
    {
        gNdsBattleIterationStartTick =
            (gNdsBattleIterationStartTick + waited) | 1u;
    }
    if (led != 0u)
    {
        ndsBattlePlayableAccountPresent(sNdsBattlePlayableLeadPhase,
                                        sNdsBattlePlayableLeadVBlanks, led);
    }
}

/* The queue's frames that have been swapped in since. */
static void ndsBattlePlayableAccountQueued(void)
{
    u32 at;

    while ((sNdsBattleQueueAccounted != ndsPlatformQueueCount()) &&
           (ndsPlatformQueueShownAt(sNdsBattleQueueAccounted, &at) != FALSE))
    {
        const u32 i = sNdsBattleQueueAccounted++ & 3u;

        if (((s32)(at - sNdsBattleQueued[i].target) > 0) &&
            (sNdsBattleQueued[i].vblanks == 1u))
        {
            gNdsBattlePaceLate++;
            sNdsBattlePace.margin += NDS_BATTLE_PACE_MARGIN_STEP;
            if (sNdsBattlePace.margin > NDS_BATTLE_PACE_MARGIN_MAX)
            {
                sNdsBattlePace.margin = NDS_BATTLE_PACE_MARGIN_MAX;
            }
            ndsBattlePaceSlip();
        }
        ndsBattlePlayableAccountPresent(sNdsBattleQueued[i].phase,
                                        sNdsBattleQueued[i].vblanks, at);
    }
}

/* A battle whose heap had no room for the queue's buffer (ndsBattleQueuePrepare)
 * takes the sprite tiles of GO once it has gone, and those of TIME UP and GAME SET
 * until they or the pause display need them: 38 KB of bank E, then 17. */
static void ndsBattleQueueTakeTiles(void)
{
    u32 bytes = 0u;
    u32 *const words = ndsIFCommonNativeOamLendBanks(&bytes);

    if (words != NULL)
    {
        ndsGxsSetBuffer(words, bytes / sizeof(u32));
    }
}

/* Record the frame and leave it to the queue. FALSE when it must be drawn into
 * the engine; every frame before it has then been shown and accounted. */
static u32 ndsBattlePlayableQueueFrame(u32 phase, u32 vblanks)
{
    const u32 number = ndsPlatformQueueCount();
    const u32 wait_start = cpuGetTiming();
    const u32 target = ((sNdsBattleQueueLive != 0u) ?
                            ndsPlatformQueueLastSwap() :
                            sNdsBattlePlayableLastPresentVBlank) + vblanks;
    u32 start;

    ndsPlatformSchedulePresentAtVBlank(target);
    if (ndsGxsHasBuffer() == 0u)
    {
        ndsBattleQueueTakeTiles();
    }
    if (ndsPlatformQueueBegin() == FALSE)
    {
        ndsBattlePlayableAccountQueued();
        sNdsBattleQueueLive = 0u;
        return FALSE;
    }
    start = cpuGetTiming();
#if NDS_TICK_HUD
    gNdsTickHudVBlankWaitTicks += start - wait_start;
#endif
    if (gNdsBattleIterationStartTick != 0u)
    {
        gNdsBattleIterationStartTick =
            (gNdsBattleIterationStartTick + (start - wait_start)) | 1u;
    }
    if (sNdsBattleQueueLive == 0u)
    {
        sNdsBattleQueueLive = 1u;
        sNdsBattleQueueAccounted = number;
    }
    sNdsBattleQueued[number & 3u].phase = phase;
    sNdsBattleQueued[number & 3u].vblanks = vblanks;
    sNdsBattleQueued[number & 3u].target = target;
    sNdsBattleDrawStart = start | 1u;
    ndsBattlePlayablePresentFrame();
    sNdsBattleDrawStart = 0u;
    ndsBattlePaceNote(gNdsPlatformFlushTick - start, 0u);
    ndsBattlePlayableAccountQueued();
    if (ndsPlatformQueueCount() == number)
    {
        /* A transition took it out of the queue: it has been presented. */
        sNdsBattleQueueLive = 0u;
        if (ndsPlatformPresentLeadPending() != 0u)
        {
            sNdsBattlePlayableLeadPhase = phase;
            sNdsBattlePlayableLeadVBlanks = vblanks;
        }
        else
        {
            ndsBattlePlayableAccountPresent(phase, vblanks,
                                            ndsPlatformVBlankCount());
        }
    }
    return TRUE;
}

/* renderer_fighter_steady.c */
void ndsFighterPrepareDraw(void);
void ndsFighterPrepareMatch(void);
/* battleship_ftcommon_entry.c */
void ndsFTCommonPrepareEntrances(void);

static void ndsBattlePlayablePresentRealtimeFrame(void)
{
    const u32 phase = ndsBattlePlayablePacingPhase();
    const u32 vblanks = gNdsBattleFrameTicks + ndsNetBattleHold();
    u32 target;
    u32 start;
    u32 shown;

    ndsBattlePlayableAccountQueued();
    if (sNdsBattleQueueLive == 0u)
    {
        /* (The last frame drawn into the engine may still lead.) */
        ndsFighterPrepareDraw();
        ndsBattlePlayableRetireLed();
    }
    if (ndsBattlePlayableQueueFrame(phase, vblanks) != FALSE)
    {
        return;
    }
    ndsFighterPrepareDraw();
    ndsBattlePlayableRetireLed();
    start = cpuGetTiming();
    sNdsBattleDrawStart = start | 1u;
    target = sNdsBattlePlayableLastPresentVBlank + vblanks;
    ndsPlatformSchedulePresentAtVBlank(target);
    ndsPlatformPresentLeadWhole((vblanks == 1u) ? 1u : 0u);
    ndsBattlePlayablePresentFrame();
    sNdsBattleDrawStart = 0u;
    shown = ndsPlatformPresentLeadSwap(ndsPlatformVBlankCount());
    ndsBattlePaceNote(gNdsPlatformFlushTick - start,
                      ((s32)(shown - target) > 0) ? 1u : 0u);
    if (ndsPlatformPresentLeadPending() != 0u)
    {
        sNdsBattlePlayableLeadPhase = phase;
        sNdsBattlePlayableLeadVBlanks = vblanks;
        return;
    }
    ndsBattlePlayableAccountPresent(phase, vblanks, shown);
}

/* `vblanks`: how many the frame was to be shown after the one before it. */
static void ndsBattlePlayableAccountPresent(u32 phase, u32 vblanks, u32 actual)
{
    u32 interval;

    interval = actual - sNdsBattlePlayableLastPresentVBlank;
    if (interval < vblanks)
    {
        gNdsBattlePlayablePacingCadenceViolationCount++;
    }
    if (interval < gNdsBattlePlayablePacingPresentIntervalMin)
    {
        gNdsBattlePlayablePacingPresentIntervalMin = interval;
    }
    if (interval > gNdsBattlePlayablePacingPresentIntervalMax)
    {
        gNdsBattlePlayablePacingPresentIntervalMax = interval;
    }
    /* Bucket the interval into 1/2/3/4/(5+) for the device A/B histogram. */
    {
        u32 bucket = (interval < NDS_BATTLE_PLAYABLE_PACING_INTERVAL_BUCKET_5PLUS)
            ? interval
            : NDS_BATTLE_PLAYABLE_PACING_INTERVAL_BUCKET_5PLUS;

        gNdsBattlePlayablePacingPresentIntervalBucket[bucket]++;
    }
#if defined(NDS_BENCHMARK) && NDS_BENCHMARK
    ndsBenchmarkShown(interval,
        ((gSCManagerBattleState != NULL) &&
         ((u32)gSCManagerBattleState->game_status !=
          (u32)nSCBattleGameStatusWait)) ? 1u : 0u);
#endif
    gNdsBattlePlayablePacingPhasePresentCount[phase]++;
    if (interval > vblanks)
    {
        gNdsBattlePlayablePacingPhaseSlipCount[phase] += interval - vblanks;
    }
    sNdsBattlePlayableLastPresentVBlank = actual;
    sNdsBattlePlayableLastDeadFrames =
        gNdsFighterBattlePlayableDeadFrames;
    sNdsBattlePlayableLastRebirthFrames =
        gNdsFighterBattlePlayableRebirthDownFrames +
        gNdsFighterBattlePlayableRebirthStandFrames +
        gNdsFighterBattlePlayableRebirthWaitFrames;
}

static void ndsBattlePlayableFinalizePresentedIteration(void)
{
#if NDS_TICK_HUD
    {
        u32 draw_known = gNdsTickHudFighterTicks + gNdsTickHudStageTicks +
            gNdsTickHudBackgroundTicks + gNdsTickHudForegroundTicks;
        u32 misc_draw = (gNdsRendererProfileDrawTicks >= draw_known) ?
            (gNdsRendererProfileDrawTicks - draw_known) : 0u;
        u32 all = cpuGetTiming() - sNdsBattlePlayableTickHudLoopStartTick;
        u32 named;

        misc_draw += gNdsTickHudFlushTicks;
        /* R2-07 MISC split reader. Names all three cumulative sub-path
         * counters so --gc-sections keeps them (a debugger is not a reader),
         * and carries the running total the split accounts for -- MISC minus
         * this, differenced across two ring stops, is the part still
         * unexplained. */
        gNdsMiscSplitAccountedTicks =
            gNdsMiscWeaponDrawTicks + gNdsMiscItemDrawTicks +
            gNdsMiscEffectDrawTicks + gNdsMiscActorDrawTicks +
            gNdsMiscParticleDrawTicks + gNdsMiscTexUploadTicks +
            gNdsMiscTexUploadCount + gNdsMiscTexUploadBytes +
            /* R2-08 phase split, same reason: every one of these is written
             * only from a #if NDS_TICK_HUD block and read only by a debugger,
             * which is precisely the shape --gc-sections collects. Naming them
             * here is what keeps the measuring run from reading eleven zeros.
             * gNdsEffectPhaseActive is excluded deliberately -- it is a live
             * flag tested by nds_renderer.c, so it already has a reader. */
            gNdsEffectPhaseColorTicks + gNdsEffectPhaseTreeTicks +
            gNdsEffectPhaseDLTicks + gNdsEffectPhaseFindTicks +
            gNdsEffectPhaseMaterialTicks + gNdsEffectPhaseMatrixTicks +
            gNdsEffectPhaseExecTicks + gNdsEffectPhaseTexTicks +
            gNdsEffectPhaseDLCount + gNdsEffectPhaseNodeCount +
            gNdsEffectDLCommandTotal + gNdsEffectDLTermCapCount +
            gNdsEffectDLTermEndCount + gNdsEffectDLTermOtherCount +
            gNdsEffectDLTermOtherMask +
            /* G3 step 0 census, same reason again: written only from a
             * #if NDS_TICK_HUD block, read only by a debugger. */
            gNdsEffectDLCensusUnique + gNdsEffectDLCensusOverflow +
            gNdsEffectDLCensusStateVariants +
            gNdsEffectDLCensusCommandVariants +
            gNdsEffectDLCensusCommandMax +
            gNdsEffectDLCensusUniqueCommandTotal +
            gNdsEffectDLTriangleTotal + gNdsEffectDLVertexTotal +
            gNdsEffectDLCensusGeomVariants +
            gNdsEffectDLCensusTrisMaxTotal +
            gNdsEffectDLCensusVertsMaxTotal +
            /* Cycle 98 FTR pre-submission census, same reason a fourth time:
             * written only from #if NDS_TICK_HUD blocks and read only by a
             * debugger, which is exactly the shape --gc-sections collects.
             * Naming them here is what keeps the measuring run from reading
             * thirteen zeros and calling every seam already-dead. */
            gNdsFtrPreValidateReuse + gNdsFtrPreValidateBuild +
            gNdsFtrPreValidateReject + gNdsFtrPreWalkSame +
            gNdsFtrPreWalkVariant + gNdsFtrPreWalkFirst +
            gNdsFtrPreResetTransient +
            gNdsFtrPreResetRuntime +
            /* Cycle 99 baked-plan engagement counters, same reason: written
             * only from #if NDS_TICK_HUD blocks and read only by a debugger. */
            gNdsFtrPlanHit + gNdsFtrPlanBuild;
        gNdsTickHudBuckets[nNDSTickHudBucketFighters] =
            gNdsTickHudFighterTicks;
        gNdsTickHudBuckets[nNDSTickHudBucketStage] = gNdsTickHudStageTicks;
        gNdsTickHudBuckets[nNDSTickHudBucketBackground] =
            gNdsTickHudBackgroundTicks;
        gNdsTickHudBuckets[nNDSTickHudBucketAudio] = gNdsTickHudAudioTicks;
        gNdsTickHudBuckets[nNDSTickHudBucketHud] =
            gNdsTickHudForegroundTicks + gNdsRendererProfileHudTicks +
            sNdsReplayDigestTicks;
        gNdsTickHudBuckets[nNDSTickHudBucketSourceUpdate] =
            gNdsTickHudSourceTicks;
        gNdsTickHudBuckets[nNDSTickHudBucketMiscDraw] = misc_draw;
        named = gNdsTickHudBuckets[nNDSTickHudBucketFighters] +
            gNdsTickHudBuckets[nNDSTickHudBucketStage] +
            gNdsTickHudBuckets[nNDSTickHudBucketBackground] +
            gNdsTickHudBuckets[nNDSTickHudBucketAudio] +
            gNdsTickHudBuckets[nNDSTickHudBucketHud] +
            gNdsTickHudBuckets[nNDSTickHudBucketSourceUpdate] +
            gNdsTickHudBuckets[nNDSTickHudBucketMiscDraw];
        gNdsTickHudBuckets[nNDSTickHudBucketAll] = all;
        gNdsTickHudBuckets[nNDSTickHudBucketOther] =
            (all >= named) ? (all - named) : 0u;
        /* Task 66. ALL and OTHR keep their exact prior meaning so every number
         * in the task ledger stays comparable; WAIT and WORK are additive.
         *
         * WAIT is the span the loop spends parked in swiWaitForVBlank, which is
         * what OTHR has really been made of -- Task 65 measured idle at 17.50%
         * of wall against an OTHR of 16.4%, and confirmed that GX backpressure
         * is not pooled here but distributed through the named buckets as
         * memory stall on the write that could not retire. WORK is the search
         * quantity: unlike ALL it is not quantized, so a saving smaller than
         * one VBlank shows up in it instead of vanishing into the wait. */
        gNdsTickHudBuckets[nNDSTickHudBucketVBlankWait] =
            gNdsTickHudVBlankWaitTicks;
        /* P2-2p8 (2026-10-04, owner ruling D12a): the replay digest is the
         * instrument's (it exists only in measuring ROMs), so its measured
         * span leaves WORK as WAIT does. It stays in HUD, so WORK-H (WORK -
         * HUD, harness side) now drops it twice; the gate reads WORK. */
        {
            const u32 not_work =
                gNdsTickHudVBlankWaitTicks + sNdsReplayDigestTicks;

            gNdsTickHudBuckets[nNDSTickHudBucketWork] =
                (all >= not_work) ? (all - not_work) : 0u;
        }
        /* Cycle 85 SRC split. Published AFTER `named` is summed and deliberately
         * absent from it: both spans are nested inside SRC, which `named`
         * already counts, so adding them would double-count against ALL and
         * corrupt OTHR -- the accounting remainder every excursion ranking
         * depends on. Appending here instead keeps the identity
         * WORK-H = (FTR+STG+BG+AUD+SRC+MISC) + (OTHR-WAIT) byte-identical. */
        gNdsTickHudBuckets[nNDSTickHudBucketSrcHitDetect] =
            gNdsTickHudSrcHitDetectTicks;
        gNdsTickHudBuckets[nNDSTickHudBucketSrcAnimWarm] =
            gNdsTickHudSrcAnimWarmTicks;
        /* Cycle 86 SBAS split, published on the same terms and for the same
         * reason: nested inside SRC, so after `named` and never part of it. */
        gNdsTickHudBuckets[nNDSTickHudBucketSrcRunAll] =
            gNdsTickHudSrcRunAllTicks;
        gNdsTickHudBuckets[nNDSTickHudBucketSrcComputer] =
            gNdsTickHudSrcComputerTicks;
        gNdsTickHudBuckets[nNDSTickHudBucketSrcCatch] =
            gNdsTickHudSrcCatchTicks;
        gNdsTickHudBuckets[nNDSTickHudBucketSrcParams] =
            gNdsTickHudSrcParamsTicks;
        /* Cycle 92 SGCO split, published on the same terms: nested inside GCRA,
         * so after `named` and never part of it. */
        gNdsTickHudBuckets[nNDSTickHudBucketSrcInterrupt] =
            gNdsTickHudSrcInterruptTicks;
        gNdsTickHudBuckets[nNDSTickHudBucketSrcPhysicsDefault] =
            gNdsTickHudSrcPhysicsDefaultTicks;
        gNdsTickHudBuckets[nNDSTickHudBucketSrcPhysicsCapture] =
            gNdsTickHudSrcPhysicsCaptureTicks;
        /* P2-2p8 Phase 2 B3 MISC split. The owner counters are cumulative
         * (they were read by differencing two ring stops), so publish this
         * frame's delta. Unsigned subtraction is wrap-safe. */
        {
            static u32 s_misc_weapon_prev;
            static u32 s_misc_item_prev;
            static u32 s_misc_effect_prev;
            static u32 s_misc_actor_prev;
            static u32 s_misc_particle_prev;
            static u32 s_misc_tex_prev;
            static u32 s_misc_capture_prev;
            static u32 s_misc_proc_prev;
            const u32 misc_weapon = gNdsMiscWeaponDrawTicks;
            const u32 misc_item = gNdsMiscItemDrawTicks;
            const u32 misc_effect = gNdsMiscEffectDrawTicks;
            const u32 misc_actor = gNdsMiscActorDrawTicks;
            const u32 misc_particle = gNdsMiscParticleDrawTicks;
            const u32 misc_tex = gNdsMiscTexUploadTicks;
            const u32 misc_capture = gNdsMiscCaptureTicks;
            const u32 misc_proc = gNdsMiscProcDisplayTicks;

            gNdsTickHudBuckets[nNDSTickHudBucketMiscWeapon] =
                misc_weapon - s_misc_weapon_prev;
            gNdsTickHudBuckets[nNDSTickHudBucketMiscItem] =
                misc_item - s_misc_item_prev;
            gNdsTickHudBuckets[nNDSTickHudBucketMiscEffect] =
                misc_effect - s_misc_effect_prev;
            gNdsTickHudBuckets[nNDSTickHudBucketMiscActor] =
                misc_actor - s_misc_actor_prev;
            gNdsTickHudBuckets[nNDSTickHudBucketMiscParticle] =
                misc_particle - s_misc_particle_prev;
            gNdsTickHudBuckets[nNDSTickHudBucketMiscTexUpload] =
                misc_tex - s_misc_tex_prev;
            gNdsTickHudBuckets[nNDSTickHudBucketMiscCapture] =
                misc_capture - s_misc_capture_prev;
            gNdsTickHudBuckets[nNDSTickHudBucketMiscProc] =
                misc_proc - s_misc_proc_prev;
            {
                const u32 misc_partition =
                    gNdsTickHudBuckets[nNDSTickHudBucketMiscWeapon] +
                    gNdsTickHudBuckets[nNDSTickHudBucketMiscItem] +
                    gNdsTickHudBuckets[nNDSTickHudBucketMiscEffect] +
                    gNdsTickHudBuckets[nNDSTickHudBucketMiscActor] +
                    gNdsTickHudBuckets[nNDSTickHudBucketMiscParticle] +
                    gNdsTickHudBuckets[nNDSTickHudBucketMiscCapture] +
                    gNdsTickHudBuckets[nNDSTickHudBucketMiscProc];
                const u32 misc_draw_only =
                    (misc_draw >= gNdsTickHudFlushTicks) ?
                        (misc_draw - gNdsTickHudFlushTicks) : 0u;

                /* B3 MCAM is the exact draw remainder after every disjoint
                 * per-GObj owner/capture/proc span. It includes the camera
                 * loop/setup plus SObj end-frame and the tiny draw-shell work
                 * that has no GObj owner. MTEX is intentionally absent: it is
                 * nested inside the owner spans and remains a diagnostic
                 * overlay, not a second owner. */
                gNdsTickHudBuckets[nNDSTickHudBucketMiscCamera] =
                    (misc_draw_only >= misc_partition) ?
                        (misc_draw_only - misc_partition) : 0u;
            }
            gNdsTickHudBuckets[nNDSTickHudBucketMiscFlush] =
                gNdsTickHudFlushTicks;
            s_misc_weapon_prev = misc_weapon;
            s_misc_item_prev = misc_item;
            s_misc_effect_prev = misc_effect;
            s_misc_actor_prev = misc_actor;
            s_misc_particle_prev = misc_particle;
            s_misc_tex_prev = misc_tex;
            s_misc_capture_prev = misc_capture;
            s_misc_proc_prev = misc_proc;
        }
        if (sNdsBattleQueueLive != 0u)
        {
            /* A queued frame's own: its words (and transfers << 16), and the
             * VBlank the last accounted frame was swapped in at (its number
             * << 24). The engine's counts belong to another frame. */
            extern u32 gNdsGxsFrameWords;

            gNdsTickHudBuckets[nNDSTickHudBucketGxPolygons] =
                gNdsGxsFrameWords;
            gNdsTickHudBuckets[nNDSTickHudBucketGxVertices] =
                (sNdsBattleQueueAccounted << 24) |
                (sNdsBattlePlayableLastPresentVBlank & 0xffffffu);
        }
        else
        {
            gNdsTickHudBuckets[nNDSTickHudBucketGxPolygons] =
                gNdsHardwareRendererPolyRamCount;
            gNdsTickHudBuckets[nNDSTickHudBucketGxVertices] =
                gNdsHardwareRendererVertexRamCount;
        }
#if NDS_PATH
        gNdsTickHudBuckets[nNDSTickHudBucketDigestA] = sNdsReplayDigest[0];
        gNdsTickHudBuckets[nNDSTickHudBucketDigestB] = sNdsReplayDigest[1];
#endif
        {
            /* The storage service counts its waits in Calico ticks (64
             * cpuGetTiming ticks each, battleship_mnmaps.c's reader). */
            extern volatile u32 gNdsAudioStorageWaitTicks64;
            static u32 s_storage_wait_prev;
            const u32 storage_wait = gNdsAudioStorageWaitTicks64;

            gNdsTickHudBuckets[nNDSTickHudBucketStorageWait] =
                (storage_wait - s_storage_wait_prev) * 64u;
            s_storage_wait_prev = storage_wait;
        }
        /* Feed the HUD percentile window here, on the per-iteration path. The
         * HUD renderer only runs about twice a second, so sampling inside it
         * would build the distribution from half-second-spaced single frames
         * instead of from every presented frame. */
        ndsPlatformTickHudSample();
#if defined(NDS_BENCHMARK) && NDS_BENCHMARK
        ndsBenchmarkFrame(gNdsBattlePlayablePacingPresentedFrames);
#endif
    }
#endif
    NDS_CPU_PROFILE_FRAME_TICK(gNdsBattlePlayablePacingPresentedFrames);
    /* Publish here and not one line later: the harness breaks on
     * ndsBattlePlayableFrameCompleteMarker, GDB stops at its entry, and GDB
     * cannot see the ARM9 D-cache. This is also the only point in the
     * iteration where the whole tuple is consistent -- DrawCalls,
     * PresentedFrames, PhasePresentCount, LogicFrames and the taskman update
     * count have all advanced. See NDS_PUBLISH_DEBUGGER_GROUP in
     * nds_platform.h. */
    ndsPlatformPublishBattleFrameCompleteGroups();
#if NDS_FOUR_CPU_STRESS && NDS_TICK_HUD
    if ((gNdsBattlePlayablePacingPresentedFrames & 31u) == 0u)
    {
        ndsBattlePlayableTickHudSparseMarker();
    }
#endif
    ndsBattlePlayableFrameCompleteMarker();
    NDS_FREEZE_DIAGNOSTICS_HEARTBEAT();
}

#if NDS_PATH
/* Runtime 2 host surface (R2-01, docs/Smash64DS_Runtime2_SwitchPlan.md).
 *
 * src/nds/r2 owns battle scene flow; Runtime 1 still owns the 60 Hz tick and
 * the draw. These are the operations the R2 loop drives, and nothing more --
 * the whole block compiles out when NDS_PATH is 0, so the published arm is
 * byte-identical to a build without the family. That matters more than it
 * looks: Tasks 87-89/94/95 all regressed because editing this translation unit
 * re-addressed its neighbours, so the 0 arm must not be edited at all, only
 * added to under a flag.
 *
 * The per-iteration profile accumulators were locals in the harness loop. They
 * become file statics here because the loop that owns them now lives in
 * another translation unit; the arithmetic is unchanged. */

/* The queue's buffer: the words a frame writes itself, beside the lists it only
 * names. A frame that needs more sends what it has ahead (ndsGxsSpill). A battle
 * whose heap has no room for it draws its entrance into the engine, as before the
 * queue, and then takes GO's sprite tiles (ndsBattleQueueTakeTiles).
 *
 * No room: when what the battle still takes would not get all it asks for. In the
 * owner's match (Ike, Palutena, Fox, Mario on Sector Z) that is 51 KB up to the
 * first list with every variant, and that one wants 16 KB over 49 free
 * (ndsFtrLeanWideScratch). 232 bytes short of it, Palutena's list was made again
 * at every blink, 600K ticks each, eight late frames of the fight; the tiles in
 * the heap's place cost five of the entrance. */
#define NDS_BATTLE_QUEUE_BYTES (32u * 1024u)
#define NDS_BATTLE_QUEUE_KEEP_FREE (128u * 1024u)
/* Lab: every match as one without that room (the menus' ROMs:
 * CPPFLAGS=-DNDS_LAB_QUEUE_TIGHT=1). */
#if defined(NDS_LAB_FOURCPU_WORDS) && NDS_LAB_FOURCPU_WORDS
volatile u32 gNdsLabQueueNoHeap __attribute__((used));
#elif defined(NDS_LAB_QUEUE_TIGHT)
#define gNdsLabQueueNoHeap 1u
#else
#define gNdsLabQueueNoHeap 0u
#endif
static NDS_COLD void ndsBattleQueuePrepare(void)
{
    const uintptr_t free_bytes = (uintptr_t)gSYTaskmanGeneralHeap.end -
        (uintptr_t)gSYTaskmanGeneralHeap.ptr;

    sNdsBattleQueueLive = 0u;
    if ((gNdsLabQueueNoHeap == 0u) &&
        ((uintptr_t)gSYTaskmanGeneralHeap.end >
         (uintptr_t)gSYTaskmanGeneralHeap.ptr) &&
        (free_bytes >= NDS_BATTLE_QUEUE_BYTES + NDS_BATTLE_QUEUE_KEEP_FREE))
    {
        ndsGxsSetBuffer(syTaskmanMalloc(NDS_BATTLE_QUEUE_BYTES, 32u),
                        NDS_BATTLE_QUEUE_BYTES / sizeof(u32));
    }
}

/* Where textures wait for the retrace that brings them (nds_platform_gl_wraps.c, UNDER
 * A PICTURE), if the battle can spare it: two of the particles' sheets and what else
 * two frames want. In four matches a frame had 9,344 bytes at the most, a sheet
 * 8,192 of them. */
#define NDS_BATTLE_UPLOADS_BYTES (20u * 1024u)
static NDS_COLD void ndsBattleUploadsPrepare(void)
{
    if (((uintptr_t)gSYTaskmanGeneralHeap.end >
         (uintptr_t)gSYTaskmanGeneralHeap.ptr) &&
        ((u32)((uintptr_t)gSYTaskmanGeneralHeap.end -
               (uintptr_t)gSYTaskmanGeneralHeap.ptr) >=
         NDS_BATTLE_UPLOADS_BYTES + NDS_BATTLE_QUEUE_KEEP_FREE))
    {
        ndsPlatformGlLaterSetBuffer(
            syTaskmanMalloc(NDS_BATTLE_UPLOADS_BYTES, 32u),
            NDS_BATTLE_UPLOADS_BYTES);
    }
}

NDS_COLD void ndsHostBattlePrepare(void)
{
#if defined(NDS_BENCHMARK) && NDS_BENCHMARK
    ndsBenchmarkMemories();
#endif
    ndsStageCollisionLoopPrepareRuntime();
    ndsAudioAssetLoadFenced();
    ndsFighterMarioFoxNaturalMotionPrepare();
    ndsBattlePlayablePacingStart(0u);
    ndsBattlePaceReset();
    /* Bounded pipelining for this battle's frames (owner 2026-10-19). */
    ndsPlatformPresentLeadEnable(TRUE);
    ndsBattleQueuePrepare();
    ndsBattleUploadsPrepare();
    ndsFighterPrepareMatch();
    ndsFTCommonPrepareEntrances();
    (void)ndsAnimCachePreloadFinish();
    /* Last: it has been read ahead by now. */
    ndsLowerScreenShowStage();
}

void ndsHostBattleIterationBegin(void)
{
    gNdsBattleIterationStartTick = cpuGetTiming() | 1u;
#if NDS_TICK_HUD
    sNdsBattlePlayableTickHudLoopStartTick = cpuGetTiming();
    gNdsTickHudFighterTicks = 0u;
    gNdsTickHudStageTicks = 0u;
    gNdsTickHudBackgroundTicks = 0u;
    gNdsTickHudForegroundTicks = 0u;
    gNdsTickHudAudioTicks = 0u;
    gNdsTickHudSourceTicks = 0u;
    sNdsReplayDigestTicks = 0u;
    gNdsTickHudSrcHitDetectTicks = 0u;
    gNdsTickHudSrcAnimWarmTicks = 0u;
    gNdsTickHudSrcRunAllTicks = 0u;
    gNdsTickHudSrcComputerTicks = 0u;
    gNdsTickHudSrcCatchTicks = 0u;
    gNdsTickHudSrcParamsTicks = 0u;
    gNdsTickHudSrcInterruptTicks = 0u;
    gNdsTickHudSrcPhysicsDefaultTicks = 0u;
    gNdsTickHudSrcPhysicsCaptureTicks = 0u;
    gNdsTickHudFlushTicks = 0u;
    gNdsTickHudVBlankWaitTicks = 0u;
#endif
    /* The lifecycle verifier requests this only after its synchronized
     * MATCH_START stop, so debugger time is never reported as slowdown. */
    if (gNdsBattlePlayablePacingRestartRequested != 0u)
    {
        ndsBattlePlayablePacingStart(0u);
        gNdsBattlePlayablePacingRestartRequested = 0u;
    }
}

#endif /* NDS_PATH */

#if NDS_1P_GAME && NDS_MENU_WALK
/* P2-6 transition proof. The campaign probe already enables the controller
 * backend's DTCM playback pad for player 0 while it drives 1P Mode/CSS. Keep
 * using that same pad after GO, but move the fight/tally/Continue sequence
 * into guest code so the emulator can run at natural cadence with no GDB stop
 * per frame. Both flags are lab-only together; the published ROM compiles this
 * whole block out. */
volatile u32 gNdsCampaignBattlePlaybackFrameCount;
volatile u32 gNdsCampaignBattlePlaybackAttackCount;
volatile u32 gNdsCampaignBattlePlaybackApproachCount;
volatile u32 gNdsCampaignBattlePlaybackMissingOpponentCount;
volatile u32 gNdsCampaignStageClearPlaybackFrameCount;
volatile u32 gNdsCampaignStageClearPlaybackTapCount;
volatile u32 gNdsCampaignContinuePlaybackFrameCount;
volatile u32 gNdsCampaignContinuePlaybackTapCount;
/* The training walk's menu cycle (600 updates each) that takes EXIT instead
 * of closing the menu (P7 C4's exit witness); 0 never exits. */
volatile u32 gNdsCampaignTrainingExitCycle = 2u;
volatile u32 gNdsCampaignTransitionHeapFreeMin = 0xffffffffu;
volatile u32 gNdsCampaignTransitionStartStage = 0xffffffffu;
/* Pacing measurement window, GDB-written at a 1P battle's scene entry and
 * cleared when the window closes: while set the enemies keep the source's
 * level and damage and nothing is KO'd for the walk, so the fight is the one a
 * player sees (the level-9 human stays: a stand-in for a player who never
 * idles). */
volatile u32 gNdsCampaignWalkMeasure;

static u32 sNdsCampaignBattlePlaybackFrame;
static u32 sNdsCampaignStageClearPlaybackFrame;
static u32 sNdsCampaignContinuePlaybackFrame;
static u32 sNdsCampaignTapFrame;
static sb32 sNdsCampaignTapPlayback;
static sb32 sNdsCampaignTransitionTracking;
static sb32 sNdsCampaignTallyFinalProofStopped;

extern s32 sSC1PStageClearIsAllowProceedNext;

__attribute__((used, noinline)) void ndsControllerCampaignTallyProofStop(void)
{
    __asm__ volatile("" ::: "memory");
}

__attribute__((used, noinline)) void ndsControllerCampaignTallyFinalProofStop(void)
{
    __asm__ volatile("" ::: "memory");
}

__attribute__((used, noinline)) void ndsControllerCampaignContinueProofStop(void)
{
    __asm__ volatile("" ::: "memory");
}

static void ndsCampaignTransitionTrackHeap(void)
{
    if ((gSYTaskmanGeneralHeap.ptr != NULL) &&
        (gSYTaskmanGeneralHeap.end != NULL))
    {
        const u32 free_bytes = (u32)(
            (uintptr_t)gSYTaskmanGeneralHeap.end -
            (uintptr_t)gSYTaskmanGeneralHeap.ptr);

        if (free_bytes < gNdsCampaignTransitionHeapFreeMin)
        {
            gNdsCampaignTransitionHeapFreeMin = free_bytes;
        }
    }
}

/* The first battle-like update of a walk arms the stage clear and continue
 * drives below. */
static void ndsCampaignTransitionTrackingBegin(void)
{
    if (sNdsCampaignTransitionTracking != FALSE)
    {
        return;
    }
    sNdsCampaignTransitionTracking = TRUE;
    sNdsCampaignTallyFinalProofStopped = FALSE;
    gNdsCampaignTransitionStartStage = (u32)gSCManagerSceneData.spgame_stage;
    gNdsCampaignTransitionHeapFreeMin = 0xffffffffu;
    gNdsCampaignBattlePlaybackFrameCount = 0u;
    gNdsCampaignBattlePlaybackAttackCount = 0u;
    gNdsCampaignBattlePlaybackApproachCount = 0u;
    gNdsCampaignBattlePlaybackMissingOpponentCount = 0u;
    gNdsCampaignStageClearPlaybackFrameCount = 0u;
    gNdsCampaignStageClearPlaybackTapCount = 0u;
    gNdsCampaignContinuePlaybackFrameCount = 0u;
    gNdsCampaignContinuePlaybackTapCount = 0u;
}

extern void ndsCampaignWalkBreakOneTarget(void);
extern void ndsCampaignWalkBoardOnePlatform(void);

/* TRUE when `gobj` is a fighter GObj linked in this scene. A player row keeps
 * the GObj of a team fighter that is already down, and a row the stage does
 * not use keeps the previous stage's: neither may be dereferenced. */
static sb32 ndsCampaignFighterLinked(const GObj *gobj)
{
    const GObj *link;

    if (gobj == NULL)
    {
        return FALSE;
    }
    for (link = gGCCommonLinks[nGCCommonLinkIDFighter]; link != NULL;
         link = link->link_next)
    {
        if (link == gobj)
        {
            return (DObjGetStruct(link) != NULL) ? TRUE : FALSE;
        }
    }
    return FALSE;
}

static GObj *ndsCampaignFindOpponentGObj(void)
{
    s32 player;

    if (gSCManagerBattleState == NULL)
    {
        return NULL;
    }
    for (player = 0; player < GMCOMMON_PLAYERS_MAX; player++)
    {
        if ((player != gSCManagerSceneData.player) &&
            (gSCManagerBattleState->players[player].pkind == nFTPlayerKindCom) &&
            (ndsCampaignFighterLinked(
                 gSCManagerBattleState->players[player].fighter_gobj) != FALSE))
        {
            return gSCManagerBattleState->players[player].fighter_gobj;
        }
    }
    return NULL;
}

static void ndsCampaignDrivePlayback(void)
{
    const u32 scene = (u32)gSCManagerSceneData.scene_curr;
    static u32 sNdsCampaignTapScene;

    /* Frames into the current scene, for the taps at the end. */
    if (sNdsCampaignTapScene != scene)
    {
        sNdsCampaignTapScene = scene;
        sNdsCampaignTapFrame = 0u;
        if (sNdsCampaignTapPlayback != FALSE)
        {
            ndsControllerPlaybackSetPad(0u, 0u, 0, 0);
            ndsControllerPlaybackSetEnabled(FALSE);
            ndsControllerPlaybackSetConnectedMask(0u);
            sNdsCampaignTapPlayback = FALSE;
        }
    }
    if (scene == (u32)nSCKind1PGame)
    {
        GObj *player_gobj;
        GObj *opponent_gobj;
        s8 direction;
        f32 distance_x;
        u32 phase;

        sNdsCampaignStageClearPlaybackFrame = 0u;
        sNdsCampaignContinuePlaybackFrame = 0u;
        if ((gNdsK0BattleInGo == 0u) || (gSCManagerBattleState == NULL))
        {
            sNdsCampaignBattlePlaybackFrame = 0u;
            ndsControllerPlaybackSetPad(0u, 0u, 0, 0);
            return;
        }
        ndsCampaignTransitionTrackingBegin();
        ndsCampaignTransitionTrackHeap();
        sNdsCampaignBattlePlaybackFrame++;
        gNdsCampaignBattlePlaybackFrameCount = sNdsCampaignBattlePlaybackFrame;

        /* Campaign walk only (route 1, owner 2026-09-30: the human is a
         * level-9 CPU, enemies level 1): every 45 battle frames after the
         * first 120, the first live enemy is placed below the bottom blast
         * zone, so the source's own dead check KOs it and the team/wave
         * machinery spawns the next. A level-9 Link could not clear the
         * 18-Yoshi team in its five minutes. Master Hand is left to the
         * fight (its defeat is HP, not a fall). */
        if ((gNdsMenuShellWalkRoute == 1u) && (gNdsCampaignWalkMeasure == 0u) &&
            (sNdsCampaignBattlePlaybackFrame > 120u) &&
            ((sNdsCampaignBattlePlaybackFrame % 45u) == 0u) &&
            (gMPCollisionGroundData != NULL))
        {
            /* Round-robin over the enemy slots: a team slot whose fighter is
             * already down keeps its GObj, and always taking the first slot
             * starved the live ones. The live fighter decides, not the slot:
             * after a whole ladder a slot the Master Hand stage leaves unused
             * still names an earlier stage's fighter and its GObj, which the
             * pool can hand to Master Hand, so the slot's own kind said
             * "not the boss" while its GObj was Master Hand (owner video
             * 2026-10-22: Master Hand dropped below the stage every 45
             * frames of the S1 campaign audit's Wario run). */
            static s32 sNdsCampaignKoNext;
            s32 step;

            for (step = 0; step < GMCOMMON_PLAYERS_MAX; step++)
            {
                s32 player = (sNdsCampaignKoNext + step) % GMCOMMON_PLAYERS_MAX;
                GObj *enemy_gobj =
                    gSCManagerBattleState->players[player].fighter_gobj;
                const FTStruct *enemy_fp;

                if ((player == gSCManagerSceneData.player) ||
                    (gSCManagerBattleState->players[player].is_spgame_enemy ==
                     FALSE) ||
                    (ndsCampaignFighterLinked(enemy_gobj) == FALSE))
                {
                    continue;
                }
                enemy_fp = ftGetStruct(enemy_gobj);
                if ((enemy_fp == NULL) || (enemy_fp->fkind == nFTKindBoss) ||
                    ((s32)enemy_fp->player != player))
                {
                    continue;
                }
                DObjGetStruct(enemy_gobj)->translate.vec.f.y =
                    gMPCollisionGroundData->map_bound_bottom - 4000.0F;
                sNdsCampaignKoNext = player + 1;
                break;
            }
        }

        player_gobj = gSCManagerBattleState->players[
            gSCManagerSceneData.player].fighter_gobj;
        opponent_gobj = ndsCampaignFindOpponentGObj();
        if ((player_gobj == NULL) || (opponent_gobj == NULL))
        {
            gNdsCampaignBattlePlaybackMissingOpponentCount++;
            ndsControllerPlaybackSetPad(0u, 0u, 0, 0);
            return;
        }

        distance_x = DObjGetStruct(opponent_gobj)->translate.vec.f.x -
            DObjGetStruct(player_gobj)->translate.vec.f.x;
        direction = (distance_x >= 0.0F) ? 80 : -80;

        /* Close distance, then issue a fresh direction+A edge every 24 source
         * reads. The neutral gap satisfies the source S4/tilt interrupt's tap
         * requirements; this never writes fighter state, damage or stocks. */
        if ((distance_x > 420.0F) || (distance_x < -420.0F))
        {
            gNdsCampaignBattlePlaybackApproachCount++;
            ndsControllerPlaybackSetPad(0u, 0u, direction, 0);
            return;
        }
        phase = sNdsCampaignBattlePlaybackFrame % 24u;
        if (phase <= 1u)
        {
            if (phase == 0u)
            {
                gNdsCampaignBattlePlaybackAttackCount++;
            }
            ndsControllerPlaybackSetPad(0u, A_BUTTON, direction, 0);
        }
        else if ((phase >= 10u) && (phase <= 17u))
        {
            ndsControllerPlaybackSetPad(0u, 0u, direction, 0);
        }
        else
        {
            ndsControllerPlaybackSetPad(0u, 0u, 0, 0);
        }
        return;
    }

    if (scene == (u32)nSCKind1PTrainingMode)
    {
        /* Training walk (route 1, P7 C4's witness): the menu opened and
         * worked the way a player works it -- START 150 updates in, DOWN at
         * 210 (CP to ITEM), RIGHT at 250 (the next item), START at 400 to
         * close -- every 600 updates; otherwise the pad stays neutral. */
        u32 t;
        u16 button = 0u;
        s8 stick_x = 0;
        s8 stick_y = 0;

        if ((gNdsMenuShellWalkRoute != 1u) || (gSCManagerBattleState == NULL))
        {
            ndsControllerPlaybackSetPad(0u, 0u, 0, 0);
            return;
        }
        ndsControllerPlaybackSetConnectedMask(1u);
        ndsControllerPlaybackSetEnabled(TRUE);
        sNdsCampaignBattlePlaybackFrame++;
        t = sNdsCampaignBattlePlaybackFrame % 600u;
        if ((gNdsCampaignTrainingExitCycle != 0u) &&
            ((sNdsCampaignBattlePlaybackFrame / 600u) >=
             gNdsCampaignTrainingExitCycle))
        {
            /* The exit: START, UP (the menu wraps from CP to EXIT), A. */
            if ((t == 150u) || (t == 151u))
            {
                button = START_BUTTON;
            }
            else if ((t == 210u) || (t == 211u))
            {
                stick_y = 80;
            }
            else if ((t == 260u) || (t == 261u))
            {
                button = A_BUTTON;
            }
        }
        else if ((t == 150u) || (t == 151u) || (t == 400u) || (t == 401u))
        {
            button = START_BUTTON;
        }
        else if ((t == 210u) || (t == 211u))
        {
            stick_y = -80;
        }
        else if ((t == 250u) || (t == 251u))
        {
            stick_x = 80;
        }
        ndsControllerPlaybackSetPad(0u, button, stick_x, stick_y);
        return;
    }

    if (scene == (u32)nSCKind1PBonusStage)
    {
        /* Campaign walk only (route 1): every 60 updates after the first 120,
         * one target breaks or one platform is boarded through the source's
         * own handlers (battleship_sc1pbonusstage.c), so the board completes
         * and the stage clear tallies the bonus. The pad stays neutral. */
        ndsControllerPlaybackSetPad(0u, 0u, 0, 0);
        if ((gNdsMenuShellWalkRoute != 1u) || (gNdsK0BattleInGo == 0u) ||
            (gSCManagerBattleState == NULL))
        {
            sNdsCampaignBattlePlaybackFrame = 0u;
            return;
        }
        ndsCampaignTransitionTrackingBegin();
        ndsCampaignTransitionTrackHeap();
        sNdsCampaignBattlePlaybackFrame++;
        if ((sNdsCampaignBattlePlaybackFrame > 120u) &&
            ((sNdsCampaignBattlePlaybackFrame % 60u) == 0u))
        {
            if (ndsGrBonusClass(gSCManagerBattleState->gkind) == 2u)
            {
                ndsCampaignWalkBoardOnePlatform();
            }
            else
            {
                ndsCampaignWalkBreakOneTarget();
            }
        }
        return;
    }

    if ((scene == (u32)nSCKind1PStageClear) &&
        (sNdsCampaignTransitionTracking != FALSE))
    {
        const u32 phase = sNdsCampaignStageClearPlaybackFrame % 24u;

        ndsCampaignTransitionTrackHeap();
        sNdsCampaignStageClearPlaybackFrame++;
        gNdsCampaignStageClearPlaybackFrameCount =
            sNdsCampaignStageClearPlaybackFrame;
        if (sNdsCampaignStageClearPlaybackFrame == 30u)
        {
            ndsControllerCampaignTallyProofStop();
        }
        if ((sSC1PStageClearIsAllowProceedNext != FALSE) &&
            (sNdsCampaignTallyFinalProofStopped == FALSE))
        {
            sNdsCampaignTallyFinalProofStopped = TRUE;
            ndsControllerCampaignTallyFinalProofStop();
        }
        if ((sNdsCampaignStageClearPlaybackFrame >= 40u) && (phase <= 1u))
        {
            if (phase == 0u)
            {
                gNdsCampaignStageClearPlaybackTapCount++;
            }
            ndsControllerPlaybackSetPad(0u, A_BUTTON, 0, 0);
        }
        else
        {
            ndsControllerPlaybackSetPad(0u, 0u, 0, 0);
        }
        return;
    }

    if ((scene == (u32)nSCKind1PContinue) &&
        (sNdsCampaignTransitionTracking != FALSE))
    {
        const u32 phase = sNdsCampaignContinuePlaybackFrame % 30u;

        ndsCampaignTransitionTrackHeap();
        sNdsCampaignContinuePlaybackFrame++;
        gNdsCampaignContinuePlaybackFrameCount =
            sNdsCampaignContinuePlaybackFrame;
        if (sNdsCampaignContinuePlaybackFrame == 30u)
        {
            ndsControllerCampaignContinueProofStop();
        }
        if ((sNdsCampaignContinuePlaybackFrame >= 60u) && (phase <= 1u))
        {
            if (phase == 0u)
            {
                gNdsCampaignContinuePlaybackTapCount++;
            }
            ndsControllerPlaybackSetPad(0u, A_BUTTON, 0, 0);
        }
        else
        {
            ndsControllerPlaybackSetPad(0u, 0u, 0, 0);
        }
        return;
    }

    if ((scene == (u32)nSCKind1PIntro) &&
        (sNdsCampaignTransitionTracking != FALSE))
    {
        ndsCampaignTransitionTrackHeap();
        ndsControllerPlaybackSetPad(0u, 0u, 0, 0);
    }

    /* P7 U10: the challenger screen and an unlock message wait for A after
     * 120 tics (sc1pchallenger.c:316, mnmessage.c:309); the walk taps it
     * from tic 150, so a challenger witness runs end to end. */
    if ((gNdsMenuShellWalkRoute == 1u) &&
        ((scene == (u32)nSCKind1PChallenger) || (scene == (u32)nSCKindMessage)))
    {
        /* The source screen reads the controller pipeline: the walk's pad
         * reaches it only while playback is on (off again at the next scene,
         * above). */
        if (gNdsControllerPlaybackEnabled == 0u)
        {
            ndsControllerPlaybackSetConnectedMask(0x1u);
            ndsControllerPlaybackSetEnabled(TRUE);
            sNdsCampaignTapPlayback = TRUE;
        }
        sNdsCampaignTapFrame++;
        ndsControllerPlaybackSetPad(0u,
            ((sNdsCampaignTapFrame >= 150u) && ((sNdsCampaignTapFrame % 24u) <= 1u)) ?
                A_BUTTON : 0u, 0, 0);
    }
}
#endif

#if NDS_PATH
/* P2-2p8 A6 (docs/archive/p2/FOUR_FIGHTER_30FPS_ARCHITECTURE.md). gGMCameraMatrix has a
 * GAMEPLAY reader: Link's boomerang projects its position through it to decide
 * the off-screen return (wp/wplink/wplinkboomerang.c:104-107). The source
 * rebuilds the matrix in every frame's draw (gmCameraLookAtFuncMatrix, called
 * from the camera's display process), so the boomerang's update on tick t reads
 * the camera of tick t-1. A two-tick frame is drawn once, so on its second
 * tick the boomerang read the camera of tick t-2. Rebuild the matrix
 * after each undrawn tick, exactly where the source's draw would have, while a
 * boomerang lives; the draw path is unchanged and recomputes it before any
 * draw-side reader. The call is the same NULL-out-pointer form the fighter
 * display contract already uses (renderer_adapter_fighter.c), so it only
 * refreshes gGMCameraMatrix and the published perspective. */
extern sb32 ndsLinkBoomerangLive(void) __attribute__((weak));
volatile u32 gNdsCameraUndrawnTickRebuildCount;

static void ndsBattleCameraMatrixAtUndrawnTick(void)
{
    extern GObj *gGMCameraGObj;
    extern sb32 gmCameraLookAtFuncMatrix(Mtx *mtx, CObj *cobj, Gfx **dls);

    if ((ndsLinkBoomerangLive == NULL) || (gGMCameraGObj == NULL) ||
        (CObjGetStruct(gGMCameraGObj) == NULL) ||
        (ndsLinkBoomerangLive() == FALSE))
    {
        return;
    }
    gmCameraLookAtFuncMatrix(NULL, CObjGetStruct(gGMCameraGObj),
                             gSYTaskmanDLHeads);
    NDS_DIAG(gNdsCameraUndrawnTickRebuildCount++);
}

static inline u32 ndsHostBattleExactTicks(void)
{
    extern volatile u32 gNdsNetSessionState;

    return ((gNdsNetSessionState == NDS_NET_SESSION_RUNNING) ||
            (gNdsBattleExactTicks != 0u)) ? 1u : 0u;
}

/* A queued frame's tick begins, and reads the buttons, no sooner than it needs
 * to: what the last frames took before the retrace the frame is for, and this
 * much sooner for a heavy one. By simulation on the frames of eight four-player
 * matches (2026-12-23), from a button to its picture, and of 12,866 frames after
 * GO those longer than a VBlank: 22 ms and 119 with a reserve of 300K ticks, 27
 * and 27 with 450K, 31 and 6 with 600K, 36 and 2 with 750K, 40 and none with 900K.
 * Kept at 750K until a console has been measured: it may be slower. One on one,
 * where a frame takes half a VBlank, 28 ms without the queue and 33 with 750K. */
#ifndef NDS_BATTLE_QUEUE_RESERVE
#define NDS_BATTLE_QUEUE_RESERVE 750000u
#endif
volatile u32 gNdsBattleQueueReserve __attribute__((used, section(".data"))) =
    NDS_BATTLE_QUEUE_RESERVE;

static void ndsBattleQueueAwaitStart(void)
{
    const u32 start = cpuGetTiming();
    u32 waited;

    ndsPlatformIdleUntil(ndsPlatformQueueLastSwap() + 1u,
                         sNdsBattlePace.tick + sNdsBattlePace.draw +
                             ndsBattleQueueSend() + sNdsBattlePace.margin +
                             gNdsBattleQueueReserve);
    waited = cpuGetTiming() - start;
#if NDS_TICK_HUD
    gNdsTickHudVBlankWaitTicks += waited;
#endif
    gNdsBattleIterationStartTick = (gNdsBattleIterationStartTick + waited) | 1u;
}

/* A lockstep match's first picture stands behind its first tick on every
 * console, however late one of them is there. Its draw can take battle heap
 * (the stage's program, where the other places for it are full), and the
 * consoles compare what is taken behind the second tick (ndsNetSetupDigest):
 * a console that had drawn by then and one that had not would find that their
 * setups differ, and end a good match (2026-12-24). */
static u32 ndsHostBattleFirstLockstepPicture(void)
{
    extern volatile u32 gNdsNetSessionState;

    return ((gNdsNetSessionState == NDS_NET_SESSION_RUNNING) &&
            (gNdsBattlePlayablePacingPresentedFrames == 0u)) ? 1u : 0u;
}

/* The frame's logic ticks ("Frame pacing" above). */
u32 ndsHostBattlePlanFrame(void)
{
    u32 one = sNdsBattlePace.one;

    if (gNdsBattlePace == NDS_BATTLE_PACE_30)
    {
        one = 0u;
    }
    else if (gNdsBattlePace == NDS_BATTLE_PACE_60)
    {
        one = 1u;
    }
#if NDS_PLAYTEST_LINES
    if (sNdsBattleSlowly != 0u)
    {
        one = 1u;
    }
#endif
    if (ndsHostBattleFirstLockstepPicture() != 0u)
    {
        one = 1u;
    }
    sNdsBattlePace.planned = one;
    gNdsBattleFrameTicks = (one != 0u) ? 1u : 2u;
    if ((one != 0u) && (sNdsBattleQueueLive != 0u))
    {
        ndsBattleQueueAwaitStart();
    }
    return gNdsBattleFrameTicks;
}

/* A queued frame that looks short by less than this is drawn all the same. What
 * its draw will take is a guess (the median of the last three), and a second
 * tick costs a refresh for certain. Simulated on eight four-player matches of
 * 2026-12-23, 12,866 frames longer than a VBlank after GO: 2 without it, none
 * with it; were a console 1.3 times as slow as the emulator, 114 and 96, and
 * the game 0.1% slower for it. */
#define NDS_BATTLE_QUEUE_TRY 50000u

/* The frame's ticks have run: does a one-tick frame's draw still fit before
 * its retrace? If not it is not drawn yet: one more tick. */
u32 ndsHostBattleFitFrame(void)
{
#if NDS_PLAYTEST_LINES
    if (sNdsBattleSlowly != 0u)
    {
        return gNdsBattleFrameTicks;
    }
#endif
    if ((gNdsBattleFrameTicks == 1u) && (gNdsBattlePace != NDS_BATTLE_PACE_60) &&
        (ndsHostBattleFirstLockstepPicture() == 0u))
    {
        const u32 shown = (sNdsBattleQueueLive != 0u) ?
            ndsPlatformQueueLastSwap() :
            ndsPlatformPresentLeadSwap(sNdsBattlePlayableLastPresentVBlank);
        u32 left = ndsPlatformTicksUntilVBlank(shown + 1u);

        if (sNdsBattleQueueLive != 0u)
        {
            /* The draw waits until the last frame has been sent, and the engine
             * needs its time before the retrace. */
            const u32 send = ndsBattleQueueSend();

            if ((left + NDS_BATTLE_QUEUE_TRY) <
                (ndsPlatformQueueTicksToFree(send) + sNdsBattlePace.draw +
                 send + sNdsBattlePace.margin))
            {
                gNdsBattleFrameTicks = 2u;
                ndsBattleCameraMatrixAtUndrawnTick();
            }
            return gNdsBattleFrameTicks;
        }
        /* The draw waits for the frame before it to swap in. */
        if (left > NDS_BATTLE_VBLANK_TICKS)
        {
            left = NDS_BATTLE_VBLANK_TICKS;
        }
        if (left < (sNdsBattlePace.draw + sNdsBattlePace.margin))
        {
            gNdsBattleFrameTicks = 2u;
            ndsBattleCameraMatrixAtUndrawnTick();
        }
    }
    return gNdsBattleFrameTicks;
}

u32 ndsHostBattleTickOverdue(void)
{
    const u32 live = sNdsBattleQueueLive;
    const u32 send = (live != 0u) ? ndsBattleQueueSend() : 0u;
    const u32 shown = (live != 0u) ? ndsPlatformQueueLastSwap() :
        ndsPlatformPresentLeadSwap(sNdsBattlePlayableLastPresentVBlank);
    u32 begin = sNdsBattlePace.tick;

    if (live != 0u)
    {
        /* The draw waits for the last frame's transfer, if the tick does not. */
        const u32 busy = ndsPlatformQueueTicksToFree(send);

        begin = (busy > begin) ? busy : begin;
    }
    return (ndsPlatformTicksUntilVBlank(shown + gNdsBattleFrameTicks) <
            (begin + sNdsBattlePace.draw + send)) ? 1u : 0u;
}

u32 ndsHostBattleUpdateOnce(u32 update_index)
{
    /* The last tick of the frame as planned: the one its draw will show. */
    const u32 drawn = ((update_index + 1u) >= gNdsBattleFrameTicks) ? 1u : 0u;
    const u32 exact = ndsHostBattleExactTicks();
    const u32 tick_start = cpuGetTiming();
    u32 battle_status_before = (gSCManagerBattleState != NULL) ?
        (u32)gSCManagerBattleState->game_status : 0xffffffffu;

    gNdsBattleBetweenTicks = 0u;

    /* Slice 1 phase 7's gate, from a read this function already performs. One
     * logic update of lag at the countdown edge, which can only ADD to the
     * pre-GO side; every acquisition inside a GO update is counted. */
    gNdsK0BattleInGo =
        (battle_status_before == (u32)nSCBattleGameStatusGo) ? 1u : 0u;
#if NDS_1P_GAME && NDS_MENU_WALK
    ndsCampaignDrivePlayback();
#endif
    NDS_FREEZE_DIAGNOSTICS_MARK(NDS_FREEZE_BREADCRUMB_UPDATE_START);
    (void)ndsPlatformReadInput();
    if (NDS_DEV_LIVE_INPUT_PREVIEW != 0)
    {
        syControllerReadDeviceData();
        syControllerUpdateGlobalData();
    }
    ndsBattlePlayableAdvanceRealtimeLogicClock();
    /* P2-2p6: the fighter pose engine evaluates body joints on the LAST source
     * tick of a presented frame -- the pose the present will draw -- and holds
     * them on the others. The Runtime 1 loop publishes the same word. */
    gNdsFtPoseEvalTick = drawn | exact;
    /* Material animations step once a presented frame, on the drawn tick, by
     * the ticks it stands for (src/import/battleship_sys_objanim.c): the ones
     * since the last step, which a one-tick frame that took its second tick
     * had already made. */
    {
        extern volatile u32 gNdsMObjTickMul;
        static u32 s_pending;

        s_pending = (update_index == 0u) ? 1u : (s_pending + 1u);
        gNdsMObjTickMul = ((drawn | exact) != 0u) ? s_pending : 0u;
        if ((drawn | exact) != 0u)
        {
            s_pending = 0u;
        }
    }
    ndsRunMarioFoxProofUpdate(&gNdsFighterGCRunAllLoopTaskmanUpdateCount);
    if (drawn != 0u)
    {
        /* A drawn tick's average cost, an eighth of the way a tick. */
        sNdsBattlePace.tick +=
            (u32)((s32)((cpuGetTiming() - tick_start) - sNdsBattlePace.tick) >> 3);
    }
    if ((battle_status_before == nSCBattleGameStatusWait) &&
        (gSCManagerBattleState != NULL) &&
        (gSCManagerBattleState->game_status == nSCBattleGameStatusGo))
    {
        /* Keep all prepare-once countdown atlases resident. */
        {
            u32 player;
            for (player = 0u; player < GMCOMMON_PLAYERS_MAX; player++)
                if (gSCManagerBattleState->players[player].pkind != nFTPlayerKindNot &&
                    gSCManagerBattleState->players[player].fkind == nFTKindKirby &&
                    !ndsRendererPrepareNativeKirbyVulcan())
                    ndsRendererRecordNativeFailure(NDS_NATIVE_FAILURE_FIGHTER,
                        gSCManagerSceneData.scene_curr, nFTKindKirby, 0u, 348u, 0u,
                        NDS_NATIVE_FAILURE_BAD_ASSET);
        }
        /* Gameplay entry images the scene start had no room for, retried at
         * GO in every battle but VSBattle, which retries two frames on in its
         * retired startup images' room (P8 S1, 2026-10-25). A 1P battle keeps
         * its startup images (a fighter may enter later), so this is its
         * only retry: the Kirby Team stage refused four of Palutena's, and
         * her light then failed natively all match. Banks A+B are locked by
         * now: open their holes. */
        if (gSCManagerSceneData.scene_curr != nSCKindVSBattle)
        {
            extern s32 ndsFtrLeanAdmitOpenHoles(void);
            extern void ndsFtrLeanAdmitCloseHoles(void);
            const s32 holes = ndsFtrLeanAdmitOpenHoles();

            (void)ndsRendererHardwarePrepareEntryEffectGameplayTextures(
                0u, 0xffffffffu);
            if (holes != FALSE)
            {
                ndsFtrLeanAdmitCloseHoles();
            }
        }
        ndsRendererHardwareArmBattleStaticTextures();
    }
#if NDS_TICK_HUD
    /* P2-2p8 Phase 0: fold this tick's gameplay state into the replay digest
     * (published per presented frame as DGSA/DGSB). */
    if (update_index < 2u)
    {
        u32 digest_start = cpuGetTiming();

        sNdsReplayDigest[update_index] = ndsReplayDigestTick();
        if (update_index == 0u)
        {
            sNdsReplayDigest[1] = 0u;
        }
        sNdsReplayDigestTicks += cpuGetTiming() - digest_start;
    }
#endif
    /* P2-2p8 A6: a logic tick that is not followed by a draw still ends at
     * the point where the source's per-frame draw rebuilt gGMCameraMatrix. */
    if (drawn == 0u)
    {
        ndsBattleCameraMatrixAtUndrawnTick();
    }
    gNdsBattleBetweenTicks = 1u;
    /* BattleShip syTaskmanRunTask checks LoadScene immediately after
     * task_update and never draws the terminal update. */
    return (sSYTaskmanStatus == nSYTaskmanStatusLoadScene) ? 1u : 0u;
}

#include <nds/nds_audio_storage.h>

const NdsAudioStorageHealth *ndsAudioStorageHealth(void);
extern volatile u32 gNdsNetSessionState;

/* The debug text of a battle (gNdsDebugText: SELECT on the title screen), under the FPS
 * row, once a second:
 *
 *   LOW 41  AVG 58.7           frames shown in the slowest second and on average
 *                              since GO, pauses left out
 *   SD 310+180us WHOLE         what the card's driver takes to start a read (it
 *                              is capped at two sectors) and for a sector, and
 *                              whether clips are read in parts
 *   NET DELAY 2 WAITS 14 MAX 3 a wireless match: this console's input delay in
 *                              ticks, the ticks that found a record missing, and
 *                              the longest wait in VBlanks
 *
 * A playtest ROM has rows of its own between them (ndsBattlePlaytestLines). */
#define NDS_BATTLE_DEBUG_ROW_CARD ((NDS_PLAYTEST_LINES != 0) ? 5u : 2u)
#define NDS_BATTLE_DEBUG_ROW_NET ((NDS_PLAYTEST_LINES != 0) ? 6u : 5u)
static struct
{
    u32 on;
    u32 held;                   /* 1: paused or over */
    u32 vblank;                 /* the running second's start */
    u32 frames;
    u32 vblanks_all;
    u32 frames_all;
    u32 low;
} sNdsBattleDebug;

static u32 ndsBattleDebugStatus(void)
{
    return (gSCManagerBattleState != NULL) ?
        (u32)gSCManagerBattleState->game_status : (u32)nSCBattleGameStatusWait;
}

/* TRUE: a second is full and its rows are written. */
static u32 ndsBattleDebugRows(void)
{
    extern volatile u32 gNdsNetWaits;
    extern volatile u32 gNdsNetStallMaxVBlanks;
    const u32 now = ndsPlatformVBlankCount();
    const u32 frames = gNdsBattlePlayablePacingPresentedFrames;
    const u32 status = ndsBattleDebugStatus();
    const NdsAudioStorageHealth *card;
    u32 vblanks;
    u32 fps;
    u32 average;

    if ((status == (u32)nSCBattleGameStatusWait) ||
        (frames < sNdsBattleDebug.frames))
    {
        sNdsBattleDebug.on = 0u;
        sNdsBattleDebug.frames = 0u;
        return FALSE;
    }
    if ((status != (u32)nSCBattleGameStatusGo) || (sNdsBattleDebug.on == 0u) ||
        (sNdsBattleDebug.held != 0u))
    {
        if (sNdsBattleDebug.on == 0u)
        {
            sNdsBattleDebug.on = 1u;
            sNdsBattleDebug.vblanks_all = 0u;
            sNdsBattleDebug.frames_all = 0u;
            sNdsBattleDebug.low = 60u;
        }
        sNdsBattleDebug.held = (status != (u32)nSCBattleGameStatusGo) ? 1u : 0u;
        sNdsBattleDebug.vblank = now;
        sNdsBattleDebug.frames = frames;
        return FALSE;
    }
    vblanks = now - sNdsBattleDebug.vblank;
    if (vblanks < 60u)
    {
        return FALSE;
    }
    sNdsBattleDebug.vblanks_all += vblanks;
    sNdsBattleDebug.frames_all += frames - sNdsBattleDebug.frames;
    fps = (((frames - sNdsBattleDebug.frames) * 60u) + (vblanks >> 1)) / vblanks;
    sNdsBattleDebug.vblank = now;
    sNdsBattleDebug.frames = frames;
    if (fps < sNdsBattleDebug.low)
    {
        sNdsBattleDebug.low = fps;
    }
    average = ((sNdsBattleDebug.frames_all * 600u) +
               (sNdsBattleDebug.vblanks_all >> 1)) / sNdsBattleDebug.vblanks_all;
    ndsPlatformPrintDebugLine(1u, "LOW %lu  AVG %lu.%lu",
                              (unsigned long)sNdsBattleDebug.low,
                              (unsigned long)(average / 10u),
                              (unsigned long)(average % 10u));
    /* (Eighths of a tick of 1.91 us.) */
    card = ndsAudioStorageHealth();
    ndsPlatformPrintDebugLine(NDS_BATTLE_DEBUG_ROW_CARD, "SD %lu+%luus %s",
                              (unsigned long)((card->start_ticks8 * 61u) >> 8),
                              (unsigned long)((card->sector_ticks8 * 61u) >> 8),
                              ((card->start_ticks8 != 0u) &&
                               (card->start_ticks8 <= card->sector_ticks8 + 8u)) ?
                                  "PARTS" : "WHOLE");
    if (gNdsNetSessionState == NDS_NET_SESSION_RUNNING)
    {
        ndsPlatformPrintDebugLine(NDS_BATTLE_DEBUG_ROW_NET,
                                  "NET DELAY %lu WAITS %lu MAX %lu",
                                  (unsigned long)gNdsNetDelay,
                                  (unsigned long)gNdsNetWaits,
                                  (unsigned long)gNdsNetStallMaxVBlanks);
    }
    return TRUE;
}

#if NDS_PLAYTEST_LINES
#include <nds/nds_net_ui.h>

/* Playtest ROMs (make NDS_PLAYTEST_LINES=1), on the lower screen besides the rows
 * above, whose places are 1, 5 and 6 here:
 *
 *   3D<5S 12 AT 143 DRY 3      the lines the 3D engine had in hand, 46 at the most, at
 *                              the worst of the match's first 330 pictures, which one
 *                              that was, and how many ran dry (black lines); the row
 *   3D>5S 40 AT 912 DRY 0      below it the same for all after them
 *   VB<5S 198 AT 143 LATE 0    the line on which the copies of a retrace into texture
 *                              memory ended, the latest: from 214 on the engine draws,
 *                              and what it finds no texture for is black
 *   VB>5S 198 AT 912 LATE 0
 *   LOAD 78VB 1471KB 896 AHEAD  a versus match: the VBlanks from its first file to its
 *                              first picture, what it read, and how much of that the
 *                              ARM7 had read ahead of it (nds_load_ahead.c)
 *   SWAP 198 WAIT 222 WAIT 100 WAIT   whether the engine waited for the next retrace
 *                              with a swap it got on that line, asked at the start; ONCE:
 *                              it changed over there and then
 *   MEM C 23.0/10.5 D 11.4/5.2         a cache line in ticks, from main memory and
 *                              from shared WRAM, asked at the start
 *                              (nds_playtest_memory.c); a wireless match has its
 *                              NET row there
 *   QUEUE ON                   whether frames wait in the queue (nds_platform.c);
 *                              SELECT switches it while the game is paused (ON; ON 2:
 *                              a chain rests while the 3D engine draws ahead; ON AS IN
 *                              1223C: a frame's swap goes out inside the blank; OFF),
 *                              and LOW and AVG start again. NONE: it is on but has
 *                              no buffer (until GO has gone, in a match whose
 *                              fighters fill the memory). 134 MHZ: a DSi or a
 *                              3DS in DSi mode runs its CPU at full speed
 *   LOWER PICTURE OFF          the picture behind these rows is off: SELECT with L held
 *                              switches it while the game is paused, and LOW and AVG
 *                              start again. It stays off in the next matches */
#if NDS_LOWER_PICTURE
static void ndsBattlePlaytestPictureLine(u32 turn)
{
    const u32 off = ndsLowerScreenPlaytestTurn(turn);

    if ((turn | off) != 0u)
    {
        ndsNetUiLine(11u, (off != 0u) ? "LOWER PICTURE OFF" : "");
    }
}
#else
#define ndsBattlePlaytestPictureLine(turn_) ((void)0)
#endif

static void ndsBattlePlaytestQueueLine(u32 live)
{
    extern volatile u32 gNdsQueueOff;
    extern volatile u32 gNdsGxsRest;
    extern volatile u32 gNdsGxsSwapLate;
    extern u32 gNdsCpuFast;

    ndsNetUiLine(7u, "QUEUE %s%s%s",
                 (gNdsQueueOff != 0u) ? "OFF" : (live != 0u) ? "ON" : "NONE",
                 (gNdsQueueOff != 0u) ? "" : (gNdsGxsRest != 0u) ? " 2" :
                     (gNdsGxsSwapLate == 0u) ? " AS IN 1223C" : "",
                 (gNdsCpuFast != 0u) ? "  134 MHZ" : "");
}

static u32 ndsBattlePlaytestQueueSwitch(u32 paused)
{
    extern volatile u32 gNdsQueueOff;
    extern volatile u32 gNdsGxsRest;
    extern volatile u32 gNdsGxsSwapLate;
    static u32 s_down;
    /* KEYINPUT, bit 2, down when 0. */
    const u32 down = ((*(volatile u16 *)0x04000130u >> 2) & 1u) ^ 1u;
    const u32 pressed = down & (s_down ^ 1u) & paused;

    s_down = down;
#if NDS_LOWER_PICTURE
    /* KEYINPUT, bit 9: L. */
    if ((pressed != 0u) && ((*(volatile u16 *)0x04000130u & (1u << 9)) == 0u))
    {
        ndsBattlePlaytestPictureLine(1u);
        return pressed;
    }
#endif
    if (pressed != 0u)
    {
        /* On; 2, chains that rest while the engine draws ahead; as in 1223c, the swap at
         * the chain's end, wherever that is (nds_gx_stream.c); off. */
        if (gNdsQueueOff != 0u)
        {
            gNdsQueueOff = 0u;
            gNdsGxsSwapLate = 1u;
        }
        else if (gNdsGxsSwapLate == 0u)
        {
            gNdsQueueOff = 1u;
        }
        else if (gNdsGxsRest != 0u)
        {
            gNdsGxsRest = 0u;
            gNdsGxsSwapLate = 0u;
        }
        else
        {
            gNdsGxsRest = 1u;
        }
        ndsBattlePlaytestQueueLine(1u);
    }
    return pressed;
}

/* `first`: this is the match's first picture. (The row is written with the others
 * behind it: the screen is wiped once more in between.) */
static void ndsBattlePlaytestLoad(u32 first)
{
    extern u32 gNdsPlaytestLoadBegan;
    extern u32 gNdsPlaytestLoadBytes;
    extern volatile uint32_t gNdsAudioStorageBytes;
    extern volatile uint32_t gNdsLoadAheadTaken;
    static u32 s_vblanks;
    static u32 s_bytes;
    static u32 s_ahead;

    if (first != 0u)
    {
        s_vblanks = 0u;
        if (gNdsPlaytestLoadBegan != 0u)
        {
            s_vblanks = ndsPlatformVBlankCount() - gNdsPlaytestLoadBegan;
            s_bytes = gNdsAudioStorageBytes - gNdsPlaytestLoadBytes;
            s_ahead = gNdsLoadAheadTaken;
        }
        gNdsPlaytestLoadBegan = 0u;
    }
    else if (s_vblanks != 0u)
    {
        ndsNetUiLine(4u, "LOAD %luVB %luKB %lu AHEAD",
                     (unsigned long)s_vblanks, (unsigned long)(s_bytes >> 10),
                     (unsigned long)(s_ahead >> 10));
    }
}

static void ndsBattlePlaytestLines(void)
{
    extern volatile u32 gNdsNetSessionState;
    static struct
    {
        /* The first 330 pictures, and those after them: the worst of the 3D engine's
         * lines in hand and of a retrace's copies, and the pictures' numbers. */
        NDSPlaytestRetraces retraces[2];
        u32 least_at[2];
        u32 behind_at[2];
    } s;
    const u32 frames = gNdsBattlePlayablePacingPresentedFrames;

    if (ndsBattlePlaytestQueueSwitch(
            (ndsBattleDebugStatus() == (u32)nSCBattleGameStatusPause) ? 1u : 0u) != 0u)
    {
        sNdsBattleDebug.on = 0u;
    }
    if (frames == 0u)
    {
        ndsBattlePlaytestLoad(1u);
    }
    if (frames < 3u)
    {
        /* (The first retrace still tells of the picture before the match.) */
        ndsPlatformPlaytestRetraces(&s.retraces[0]);
        ndsPlatformPlaytestRetraces(&s.retraces[0]);
        s.retraces[1] = s.retraces[0];
        s.least_at[0] = 0u;
        s.least_at[1] = 0u;
        s.behind_at[0] = 0u;
        s.behind_at[1] = 0u;
    }
    else
    {
        const u32 after = (frames < NDS_PLAYTEST_START_PICTURES) ? 0u : 1u;
        NDSPlaytestRetraces *const worst = &s.retraces[after];
        NDSPlaytestRetraces last;

        ndsPlatformPlaytestRetraces(&last);
        if (last.least < worst->least)
        {
            worst->least = last.least;
            s.least_at[after] = frames;
        }
        if (last.behind > worst->behind)
        {
            worst->behind = last.behind;
            s.behind_at[after] = frames;
        }
        worst->dry += last.dry;
        worst->late += last.late;
        if ((frames & 31u) == 0u)
        {
            u32 i;

            for (i = 0u; i <= after; i++)
            {
                ndsNetUiLine(2u + i, "3D%s5S %lu AT %lu DRY %lu",
                             (i == 0u) ? "<" : ">",
                             (unsigned long)s.retraces[i].least,
                             (unsigned long)s.least_at[i],
                             (unsigned long)s.retraces[i].dry);
                if (i == 0u)
                {
                    const u32 waits = ndsPlatformPlaytestSwapWaits();

                    ndsBattlePlaytestLoad(0u);

                    ndsNetUiLine(10u, "SWAP 198 %s 222 %s 100 %s",
                                 ((waits & 1u) != 0u) ? "WAIT" : "ONCE",
                                 ((waits & 2u) != 0u) ? "WAIT" : "ONCE",
                                 ((waits & 4u) != 0u) ? "WAIT" : "ONCE");
                }
                ndsNetUiLine(8u + i, "VB%s5S %lu AT %lu LATE %lu",
                             (i == 0u) ? "<" : ">",
                             (unsigned long)(192u + s.retraces[i].behind),
                             (unsigned long)s.behind_at[i],
                             (unsigned long)s.retraces[i].late);
            }
        }
    }
    if (ndsBattleDebugRows() == FALSE)
    {
        return;
    }
    ndsBattlePlaytestQueueLine(sNdsBattleQueueLive);
    ndsBattlePlaytestPictureLine(0u);
    if (gNdsNetSessionState != NDS_NET_SESSION_RUNNING)
    {
        extern u32 gNdsPlaytestMemory[4];
        const u32 *const m = gNdsPlaytestMemory;

        ndsNetUiLine(6u, "MEM C %lu.%lu/%lu.%lu D %lu.%lu/%lu.%lu",
                     (unsigned long)(m[0] / 10u), (unsigned long)(m[0] % 10u),
                     (unsigned long)(m[1] / 10u), (unsigned long)(m[1] % 10u),
                     (unsigned long)(m[2] / 10u), (unsigned long)(m[2] % 10u),
                     (unsigned long)(m[3] / 10u), (unsigned long)(m[3] % 10u));
    }
}
#endif

#if NDS_PLAYTEST_LINES
/* What is too quick to see at a match's start: SELECT held, every one of its pictures
 * stands for a third of a second, and with R held too for as long as that is. What a
 * picture itself has wrong stays with it, what goes wrong between two of them does not.
 * L turns the 3D engine's smoothing of edges off and on.
 *   PICTURE 143                which one it is, as bench.py counts them */
static void ndsBattlePlaytestSlowly(void)
{
    extern volatile u32 gNdsNetSessionState;
    static u32 s_left;
    const u32 picture = gNdsBattlePlayablePacingPresentedFrames;
    u32 vblanks = 20u;

    if (picture == 0u)
    {
        if (ndsPlatformPlaytestEdges(0u) == FALSE)
        {
            (void)ndsPlatformPlaytestEdges(1u);
        }
        ndsNetUiLine(11u, "");
    }
    sNdsBattleSlowly = 0u;
    while ((picture < NDS_PLAYTEST_START_PICTURES) &&
           (gNdsNetSessionState != NDS_NET_SESSION_RUNNING) &&
           (vblanks != 0u))
    {
        /* KEYINPUT: bit 2 SELECT, bit 8 R, bit 9 L, down when 0. */
        const u32 up = *(volatile u16 *)0x04000130u;
        const u32 left = ((up >> 9) & 1u) ^ 1u;

        if ((up & (1u << 2)) != 0u)
        {
            return;
        }
        if ((sNdsBattleSlowly == 0u) || ((left != 0u) && (s_left == 0u)))
        {
            const u32 edges = ndsPlatformPlaytestEdges(
                (sNdsBattleSlowly != 0u) ? 1u : 0u);

            ndsNetUiLine(11u, "PICTURE %lu%s", (unsigned long)picture,
                         (edges != 0u) ? "" : "  EDGES ROUGH");
        }
        s_left = left;
        sNdsBattleSlowly = 1u;
        NDS_FREEZE_DIAGNOSTICS_HEARTBEAT();
        ndsPlatformPlaytestHold();
        vblanks -= ((up & (1u << 8)) != 0u) ? 1u : 0u;
    }
}
#endif

void ndsHostBattlePresent(void)
{
#if NDS_PLAYTEST_LINES
    if (gNdsDebugText != 0u)
    {
        ndsBattlePlaytestLines();
    }
    ndsBattlePlaytestSlowly();
#else
    if (gNdsDebugText != 0u)
    {
        (void)ndsBattleDebugRows();
    }
#endif
    ndsBattlePlayablePresentRealtimeFrame();
    /* Count only updates committed to a presented frame; the source-faithful
     * LoadScene terminal update remains undrawn. */
    gNdsBattlePlayablePacingLogicFrames += gNdsBattleFrameTicks;
    ndsBattlePlayableFinalizePresentedIteration();
}

NDS_COLD void ndsHostBattleFinish(void)
{
    gNdsBattleBetweenTicks = 0u;
    /* The last frames swap in before the scene moves on. */
    ndsBattlePlayableRetireLed();
    ndsPlatformPresentLeadEnable(FALSE);
    ndsBattlePlayableAccountQueued();
    sNdsBattleQueueLive = 0u;
#if NDS_PLAYTEST_LINES
    if (gSCManagerSceneData.scene_curr == nSCKindVSBattle)
    {
        /* On the lower screen of the match's Results they can be read, and
         * photographed, without a pause in the match. They go with that scene
         * (ndsSceneManagerExit). */
        ndsPlatformPlaytestRowsStay(TRUE);
    }
    else
    {
        ndsNetUiLine(1u, "");
        ndsNetUiLine(5u, "");
        ndsNetUiLine(6u, "");
        ndsNetUiLine(7u, "");
    }
#else
    if (gNdsDebugText != 0u)
    {
        ndsPlatformPrintDebugLine(1u, "%s", "");
        ndsPlatformPrintDebugLine(NDS_BATTLE_DEBUG_ROW_CARD, "%s", "");
        ndsPlatformPrintDebugLine(NDS_BATTLE_DEBUG_ROW_NET, "%s", "");
    }
#endif
    ndsBattlePlayableRecordLifecycleTaskmanExit();
    ndsBattlePlayablePacingFinish();
}

u32 ndsHostBattleNaturalMotionPassed(void)
{
    return (gNdsFighterNaturalMotionResult ==
            NDS_FIGHTER_NATURAL_MOTION_PASS) ? 1u : 0u;
}

u32 ndsHostBattleUpdateMax(void)
{
    return (NDS_DEV_LIVE_INPUT_PREVIEW != 0) ?
        NDS_FIGHTER_BATTLE_PLAYABLE_LIVE_UPDATE_MAX :
        NDS_FIGHTER_BATTLE_PLAYABLE_REALTIME_SMOKE_UPDATE_MAX;
}
#endif /* NDS_PATH */
