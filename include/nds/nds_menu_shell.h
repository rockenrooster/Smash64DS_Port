/* The native menu shell's interface (src/nds/nds_menu_shell.c and its
 * slices): each screen's run call, the 1P mode, CSS and bonus panels, and
 * the VS select's 3D previews. A leaf header: it must not pull in the
 * source's scene or fighter headers (below). */

#ifndef NDS_MENU_SHELL_H
#define NDS_MENU_SHELL_H

#include <PR/ultratypes.h>

/* Keep this leaf header free of the BattleShip scene/fighter include graph.
 * `nds_platform.c` includes libnds first, whose ARM9 linked-list header reaches
 * the decomp sys/malloc.h; pulling our mirrored scene.h in here then reaches the
 * port sys/malloc.h and defines SYMallocRegion twice. The CSS's source bound is
 * four and nds_menu_shell.c statically checks this against GMCOMMON_PLAYERS_MAX. */
#define NDS_MENU_SHELL_PLAYERS 4u
/* Same leaf-header rule for the source's twelve playable fighter kinds. The
 * implementation statically checks this against nFTKindPlayableEnd once the
 * fighter headers are available. */
#define NDS_MENU_SHELL_FIGHTER_KINDS 12u

/* P2-1d -- the VS shell's real screens: title, main menu, VS menu and its
 * rules, plus P2-1e/1f's character and stage selects.
 * `docs/archive/p2/P2-1-vs-shell.md` work item 4.
 *
 * WHAT THIS IS. Native DS screens drawn out of the P2-1c UI kit, each
 * running as a REAL SCENE: `scManagerRunLoop` dispatches to a `<X>StartScene`,
 * `syTaskmanStartTask` rewinds the per-scene arena (and the scene manager
 * brackets that entry), and the screen owns its own frame loop until it
 * requests the next scene through `ndsSceneManagerRequest`. That replaces the
 * bounded park branches P2-1b inherited, whose whole behaviour was
 * `osStopThread(NULL)`.
 *
 * BEHAVIOUR IS THE SOURCE'S, PRESENTATION IS NOT. Cursor order, wrap
 * direction, the value ranges, which button does what, which cue plays where,
 * and which scene each entry leads to are all transcribed from
 * `mn/mncommon/mnmodeselect.c` and `mn/mnvsmode/mnvsmode.c`. The DRAWING is a
 * recognizable approximation per `PROJECT_GOAL.md`: the source composes N64
 * sprite objects (icon sheets, tab-button nine-slices, a 300x220 artwork
 * collage) through the RDP, and this composes the source's own menu font and
 * digit sprites onto the DS OBJ layer instead. The cascade layout, the entry
 * order and the source's own colours are kept; the artwork is not, and the
 * open background question is a board decision, not a choice made here.
 *
 * WHY THE SCREENS DRIVE THEIR OWN FRAME LOOP rather than running as GObjs
 * under `gcRunAll`/`gcDrawAll`: those need the RSP/RDP display-list backend
 * this target does not have, which is exactly why the branches being replaced
 * were bounded in the first place. A native loop reads input, updates its own
 * state, and calls `ndsPlatformEndFrame` -- the same present the battle uses.
 *
 * MODE 163 IS UNTOUCHED. Every entry point here is compiled out at
 * `NDS_MENU_SHELL == 0`, which is every published and Boundary
 * configuration, and the boot scene only reaches the title when the flag is
 * on. The battle scene, its harness seeding and its transitions are not
 * modified by this row at all. */

/* Which screen a published per-screen figure belongs to.
 *
 * P2-1h RENUMBERED THESE. Screen 0 used to be an invented "Smash64DS" splash
 * card; the owner's 2026-08-18 ruling deleted it -- this is a port, so the
 * original branding ships and nothing stands in for it -- and boot now reaches
 * the title with no screen in between, which is the N64 flow once the opening
 * cinematic (P2-7) is accounted for. Every index below moved down one. */
#define NDS_MENU_SHELL_SCREEN_TITLE 0u
#define NDS_MENU_SHELL_SCREEN_MODE 1u
#define NDS_MENU_SHELL_SCREEN_VSMODE 2u
/* P2-1e, the VS character select (mn/mnplayers/mnplayersvs.c). */
#define NDS_MENU_SHELL_SCREEN_CSS 3u
/* P2-1f, the VS stage select (mn/mnmaps/mnmaps.c). */
#define NDS_MENU_SHELL_SCREEN_SSS 4u
/* P2-5u1, the two screens behind the VS menu's OPTIONS row
 * (mn/mnvsmode/mnvsoptions.c and mnvsitemswitch.c). VSOPTIONS is the gateway
 * -- handicap, team attack, stage select, damage ratio -- and ITEMSWITCH is
 * the sixteen-row screen it opens onto. Appended rather than inserted: every
 * per-screen array below is indexed by these values and the shell-loop
 * verifier reads them positionally, so an insert would silently relabel every
 * existing screen's counters. */
#define NDS_MENU_SHELL_SCREEN_VSOPTIONS 5u
#define NDS_MENU_SHELL_SCREEN_ITEMSWITCH 6u
#define NDS_MENU_SHELL_SCREEN_OPTION 7u
#define NDS_MENU_SHELL_SCREEN_BACKUPCLEAR 8u
/* The DATA menu (mn/mndata/mndata.c): Characters, VSRecord, SoundTest rows
 * behind the main menu's DATA entry, shaped on the Option screen.
 * Appended rather than inserted, like every screen after the CSS: the
 * per-screen arrays below are indexed by these values and the shell-loop
 * verifier reads them positionally. */
#define NDS_MENU_SHELL_SCREEN_DATA 9u
/* The Sound Test screen (mn/mndata/mnsoundtest.c), behind the DATA menu's
 * SoundTest row when the SoundTest unlock bit is set. Appended, like every
 * screen after the CSS, so no existing screen's counters relabel. */
#define NDS_MENU_SHELL_SCREEN_SOUNDTEST 10u
/* The VS Record first view (mn/mndata/mnvsrecord.c, BattleScore kind),
 * behind the DATA menu's VS RECORD row. Appended, like every screen after
 * the CSS, so no existing screen's counters relabel. */
#define NDS_MENU_SHELL_SCREEN_VSRECORD 11u
/* Character Data (mn/mndata/mncharacters.c), behind DATA's CHARACTERS row.
 * Appended so every existing per-screen counter keeps its published index. */
#define NDS_MENU_SHELL_SCREEN_CHARACTERS 12u
#define NDS_MENU_SHELL_SCREEN_COUNT 13u

/* Per-screen work histogram: sixteen buckets of 35,012 ARM9 ticks, one
 * sixteenth of the 560,190-tick 60 Hz VBlank budget, so a bucket index is
 * 6.25% of budget and a percentile read off it carries a stated resolution.
 * Bucket b is [b*35012, (b+1)*35012). */
#define NDS_MENU_SHELL_TICK_BUCKET 35012u
#define NDS_MENU_SHELL_TICK_BUCKETS 16u
/* VBlank interval between presents: index i counts presents whose interval was
 * i+1, so index 0 is a clean 60 Hz present and anything else is a slip. */
#define NDS_MENU_SHELL_VBLANK_BUCKETS 4u
/* Transition/input evidence ring. Eight menu transitions is two full loops. */
#define NDS_MENU_SHELL_RING 16u

/* Screen entry points, called from the bounded scene branches in
 * src/port/taskman_seam.c. Each returns with the next scene already requested
 * through the scene manager. */
/* The boot scene, and NOT a screen: it presents no frame and draws nothing.
 * It exists because the source's own startup scene still runs its func_start
 * (and makes GObjs), so its teardown still has work, and because it is the
 * shell's earliest entry -- which is where the menu audio pack has to be
 * loaded, or every menu cue before the first battle resolves against an empty
 * pack. It requests the title and returns. */
void ndsMenuShellRunStartup(void);
void ndsMenuShellRunTitle(void);
void ndsMenuShellRunModeSelect(void);
void ndsMenuShellRunVSMode(void);
void ndsMenuShellRunOption(void);
void ndsMenuShellRunData(void);
void ndsMenuShellRunCharacters(void);
void ndsMenuShellRunSoundTest(void);
void ndsMenuShellRunVsRecord(void);
void ndsMenuShellRunBackupClear(void);
void ndsMenuShellRunCharSelect(void);
void ndsMenuShellRunStageSelect(void);
/* P2-5u1, the Item Switch screen behind the VS menu's OPTIONS row. */
void ndsMenuShellRunItemSwitch(void);
void ndsMenuShellRunVsOptions(void);

/* P2-6. Native presentation sink for BattleShip's source 1P Mode menu.
 * `mn1pmode.c` remains the sole behaviour owner; its draw seam publishes only
 * the already-evaluated current option and whether A/START has selected it.
 * Values are MN1PModeOptions (0..3). */
void ndsMenuShellOnePlayerModePresent(u32 option, u32 is_selected);
void ndsMenuShellOnePlayerModeExit(void);

/* P2-6. Native presentation sink for the imported source 1P character-select
 * scene. BattleShip remains the ONLY behaviour owner: mnplayers1pgame.c moves
 * its cursor/puck, chooses fighters, edits time/difficulty/stock, changes
 * costume and commits campaign state. Its draw seam publishes that already-
 * evaluated state here so the DS can present the source art through the same
 * generated UI kit as VS CSS instead of the retired N64 SObj compositor.
 * Coordinates are in the source's 320x240 frame. */
void ndsMenuShellOnePlayerCssPresent(s32 cursor_x, s32 cursor_y,
                                     u32 cursor_status,
                                     s32 puck_x, s32 puck_y,
                                     u32 puck_visible,
                                     s32 fkind, u32 time_setting,
                                     u32 difficulty, u32 stock,
                                     u32 fighter_mask, u32 ready_visible,
                                     u32 total_tics);
/* TRUE only while the native 1P CSS presenter owns the source scene's 2D
 * output. The source object graph still runs because it owns menu behaviour;
 * this is the narrow hand-off that prevents those already-represented SObjs
 * and fill words from being diagnosed as missing native programs. It and
 * ndsMenuShellOnePlayerCssExit serve the Bonus Practice selects below too:
 * one owner, never live for two scenes at once. */
u32 ndsMenuShellOnePlayerCssOwnsSource2D(void);
void ndsMenuShellOnePlayerCssExit(void);

/* P2-6. The Bonus 1/2 Practice character selects: mnplayers1pbonus.c, ONE
 * source TU behind nSCKind1PBonus1Players and nSCKind1PBonus2Players, is the
 * only behaviour owner -- hit tests, puck and pick, costume, the record read
 * from the save and every transition. Its draw seam
 * (battleship_mnplayers1pbonus.c) publishes the evaluated state below.
 * Coordinates are in the source's 320x240 frame. */
#define NDS_MENU_SHELL_BONUS_RECORD_NONE 0u
#define NDS_MENU_SHELL_BONUS_RECORD_TIME 1u
#define NDS_MENU_SHELL_BONUS_RECORD_COUNT 2u

typedef struct NdsMenuShellBonusCssState {
    s32 cursor_x;
    s32 cursor_y;
    u32 cursor_status;
    s32 puck_x;
    s32 puck_y;
    u32 puck_visible;
    /* The fighter kind whose emblem and name the gate shows, or -1. */
    s32 gate_fkind;
    /* sMNPlayers1PBonusBonusKind: 0 Break the Targets, 1 Board the
     * Platforms. */
    u32 bonus_kind;
    u32 fighter_mask;
    u32 ready_visible;
    /* The puck fighter's record (mnPlayers1PBonusMakeHiScore): TIME carries
     * minutes, seconds and hundredths; COUNT carries the count in [0]. */
    u32 record_kind;
    u32 record_value[3];
    /* The all-fighter total (mnPlayers1PBonusMakeTotalTime): minutes,
     * seconds and hundredths after that function's own carries. */
    u32 total_visible;
    u32 total_value[3];
} NdsMenuShellBonusCssState;

void ndsMenuShellBonusCssPresent(const NdsMenuShellBonusCssState *state);

/* The shell's 2D CSS owns source fighter previews through a deliberately
 * bounded PlayersVS subset; these are implemented by the imported source TU.
 * P2-2 restores the source's full four-slot preview capacity while keeping the
 * available character set bounded to the Mario/Fox assets this build ships. */
void ndsMNPlayersVSPreviewInit(void);
void ndsMNPlayersVSPreviewSyncRules(sb32 is_team_battle, const u8 *teams,
                                    u32 team_count);
void ndsMNPlayersVSPreviewSync(u32 slot, s32 pkind, s32 fkind,
                               sb32 is_selected);
/* P4: the Remix content the slot's next sync shows on its kind (0 = the
 * original); a content change rebuilds the preview like a kind change. */
void ndsMNPlayersVSPreviewSetContent(u32 slot, u32 content);
/* Whether the slot's token is being carried over the grid at its next sync:
 * no load starts until it rests. */
void ndsMNPlayersVSPreviewSetTravelling(u32 slot, sb32 is_travelling);
/* P7 C1: nonzero while the screen is the 1P select, whose one fighter stands
 * on its own card (mnPlayers1PGameMakeFighter) rather than on slot 0's. */
void ndsMNPlayersVSPreviewSetOnePlayerLayout(u32 enabled);
s32 ndsMNPlayersVSPreviewCycleCostume(u32 slot);
u32 ndsMNPlayersVSPreviewGetAppearance(u32 slot);
/* P3: mirror the costume the host resolved (TRUE when the preview changed). */
sb32 ndsMNPlayersVSPreviewSetCostume(u32 slot, s32 fkind, s32 costume);
/* The kind (a selection) a slot opens with and the costume its last visit
 * committed (-1: none): the slot's first fighter wears it if it is that kind.
 * Set after ndsMNPlayersVSPreviewInit, before the first sync. */
void ndsMNPlayersVSPreviewSetEntryCostume(u32 slot, u32 kind, s32 costume);
/* The slot shows the fighter it was last asked for, made and selected, with
 * no change in flight. */
sb32 ndsMNPlayersVSPreviewSettled(u32 slot);
void ndsMNPlayersVSPreviewFrame(void);
void ndsMNPlayersVSPreviewExit(void);
#if NDS_PLAYTEST_LINES
/* Playtest ROMs: a 3D preview of either select reached the screen this many
 * VBlanks after its cursor came to rest on it. */
void ndsMenuShellPreviewWait(u32 vblanks);
#endif

/* --- Published state. Read by scripts/menus/probe-p2-1d-menus.ps1; none of it
 * is read by gameplay. --- */

/* The screen currently running, or 0xffffffff between scenes. */
extern volatile u32 gNdsMenuShellScreen;
/* Entries and exits per screen. Entry k and entry k+1 of the same screen must
 * agree on every other per-screen figure, or the screen is not re-entrant. */
extern volatile u32 gNdsMenuShellEnterCount[NDS_MENU_SHELL_SCREEN_COUNT];
extern volatile u32 gNdsMenuShellExitCount[NDS_MENU_SHELL_SCREEN_COUNT];
/* Presented frames measured per screen, and the ARM9 work each one cost. The
 * window for any percentile is gNdsMenuShellFrames of that screen. */
extern volatile u32 gNdsMenuShellFrames[NDS_MENU_SHELL_SCREEN_COUNT];
extern volatile u32
    gNdsMenuShellWorkHist[NDS_MENU_SHELL_SCREEN_COUNT]
                         [NDS_MENU_SHELL_TICK_BUCKETS];
extern volatile u32 gNdsMenuShellWorkMax[NDS_MENU_SHELL_SCREEN_COUNT];
/* P2-1g: the worst frame's LABEL. `Frame` is which presented frame of that
 * screen it was; `Cues` is how many FGM play calls that same frame made. A
 * maximum with no label is what left the P2-1e/1f one-frame outlier
 * unattributed and on the board as a suspicion. */
extern volatile u32 gNdsMenuShellWorkMaxFrame[NDS_MENU_SHELL_SCREEN_COUNT];
extern volatile u32 gNdsMenuShellWorkMaxCues[NDS_MENU_SHELL_SCREEN_COUNT];
/* CSS-only residency attribution for that screen's latched worst presented
 * frame. These are DELTAS of the cumulative PlayersVS counters over exactly
 * that frame, not scene totals. */
extern volatile u32 gNdsMenuShellCssWorkMaxAcquireLoadDelta;
extern volatile u32 gNdsMenuShellCssWorkMaxAcquireLoadFinishDelta;
extern volatile u32 gNdsMenuShellCssWorkMaxReleaseRetireDelta;
extern volatile u32 gNdsMenuShellCssWorkMaxDwellCommitDelta;
extern volatile u32 gNdsMenuShellCssWorkMaxAcquirePayloadReadDelta;
extern volatile u32
    gNdsMenuShellVBlankHist[NDS_MENU_SHELL_SCREEN_COUNT]
                           [NDS_MENU_SHELL_VBLANK_BUCKETS];
extern volatile u32 gNdsMenuShellVBlankMax[NDS_MENU_SHELL_SCREEN_COUNT];
/* The scene-entry frame, reported on its own: it carries the NitroFS pack read
 * and the source scene's own file loads, which are load-time work and must not
 * be the max of a steady-state distribution. */
extern volatile u32 gNdsMenuShellEnterTicks[NDS_MENU_SHELL_SCREEN_COUNT];

/* ((from_screen << 8) | to_scene_kind) per menu transition this shell made. */
extern volatile u32 gNdsMenuShellTransitionRing[NDS_MENU_SHELL_RING];
extern volatile u32 gNdsMenuShellTransitionCount;
/* P2-1i. The 1-based presented title frame the fire was first shown on.
 * `mnTitleMakeFire` shows it during scene construction on our branch
 * (mntitle.c:990-993 -- the HIDDEN flag two lines above is the opening-movie
 * branch only), so a correct run reads 1 and 0 means it never fired. The
 * platform's own enable/frame/disable counters live beside the fire helpers
 * in nds_platform.c. */
extern volatile u32 gNdsTitleFireRevealFrame;
/* P2-1h. How many times the frameless boot scene ran and handed straight to
 * the title. Exactly 1 per run, and the audio-pack load rides on it: a run
 * that shows 0 here has no menu SFX, whatever the miss ring says. */
extern volatile u32 gNdsMenuShellStartupCount;
/* Input taps the screens acted on, ((screen << 16) | tap_mask), so a walk's
 * evidence pairs an INPUT with the transition it produced rather than
 * asserting that one caused the other. */
extern volatile u32 gNdsMenuShellInputRing[NDS_MENU_SHELL_RING];
extern volatile u32 gNdsMenuShellInputCount;
/* Refusals: a greyed main-menu entry or the not-yet-built VS OPTIONS button.
 * Non-zero is the proof the greyed rows are inert rather than absent. */
extern volatile u32 gNdsMenuShellDeniedCount;
/* The rules the VS screen last committed into the match descriptor. */
extern volatile u32 gNdsMenuShellCommitCount;
extern volatile u32 gNdsMenuShellCommitRule;
extern volatile u32 gNdsMenuShellCommitTime;
extern volatile u32 gNdsMenuShellCommitStocks;
/* Scripted-walk state (NDS_MENU_WALK). Steps injected and loops closed. */
extern volatile u32 gNdsMenuShellWalkSteps;
extern volatile u32 gNdsMenuShellWalkDwellSteps;
extern volatile u32 gNdsMenuShellWalkLoops;
/* P2-1g. Laps the walk will drive, seeded from NDS_MENU_WALK and writable,
 * so one linked ROM covers a three-lap smoke and a twenty-lap phase-close run.
 * Poke it before the first lap closes; the walk parks when Loops reaches it. */
extern volatile u32 gNdsMenuShellWalkBudget;
/* P2-1g. The Results START the walk synthesises: presses made (rising edges)
 * and frames spent on the Results screen this entry. Paired with
 * gNdsVSResultsRematchCount these split "the walk never pressed" from "the
 * source's own exit test refused the press". */
extern volatile u32 gNdsMenuShellWalkResultsPressCount;
extern volatile u32 gNdsMenuShellWalkResultsHoldFrames;
/* Returns 1 while the walk wants START held on the Results screen. Defined
 * only under NDS_MENU_WALK and called only from ndsPlatformReadInput under
 * the same guard -- the DS key constant stays on the platform side, the scene
 * test stays in the shell. Declared unconditionally: a declaration nothing
 * calls costs nothing, and a #if here would depend on every includer having
 * pulled nds_build_config.h first. */
u32 ndsMenuShellWalkWantsResultsStart(void);
/* P2-6/P2-7 walk (NDS_MENU_WALK). Route select, 0 = VS tour (default),
 * 1 = Title -> ModeSelect -> 1PMode -> 1P CSS -> first battle, 2 = Data menu
 * and all three children; GDB-writable before the first lap closes. Source-menu leg, called once per pump
 * iteration from the source-menu pump in taskman_seam_harness.c; drives the
 * two imported 1P menus through the controller playback override. Declared
 * unconditionally like ndsMenuShellWalkWantsResultsStart above: a declaration
 * nothing calls costs nothing. */
extern volatile u32 gNdsMenuShellWalkRoute;
void ndsMenuShellWalkDrive1PSourceMenus(void);

/* --- P2-1e, the character select. Everything below is the CSS's own seam
 * state; none of it is read by gameplay. --- */

/* Cursor position in the SOURCE's own 320x240 frame -- the frame every hit
 * test below is written in -- so a probe reads the same numbers
 * mnplayersvs.c's constants are expressed in. */
extern volatile s32 gNdsMenuShellCssCursorX;
extern volatile s32 gNdsMenuShellCssCursorY;
/* nMNPlayersCursorStatus{Pointer,Grab,Hover} = 0/1/2. */
extern volatile u32 gNdsMenuShellCssCursorStatus;
/* Token picked up, token dropped onto a portrait, token refused (dropped where
 * no unlocked fighter is), and token recalled with B. */
extern volatile u32 gNdsMenuShellCssGrabCount;
extern volatile u32 gNdsMenuShellCssDropCount;
extern volatile u32 gNdsMenuShellCssDropRefuseCount;
extern volatile u32 gNdsMenuShellCssRecallCount;
/* HMN/CP/NA button presses, and CPU-level arrow presses that changed a value. */
extern volatile u32 gNdsMenuShellCssKindToggleCount;
extern volatile u32 gNdsMenuShellCssCostumeCycleCount;
extern volatile u32 gNdsMenuShellCssLevelChangeCount;
extern volatile u32 gNdsMenuShellCssHandicapChangeCount;
/* START while READY TO FIGHT is up, START while it is not (the source's own
 * MenuDenied refusal), and the frame count the accepted START waits out. */
extern volatile u32 gNdsMenuShellCssStartCount;
extern volatile u32 gNdsMenuShellCssStartDeniedCount;
/* Back to the VS menu -- by the BACK button or by holding B. */
extern volatile u32 gNdsMenuShellCssBackCount;
/* The descriptor the CSS committed, and what it put in it. One entry a slot,
 * ((fkind << 16) | (pkind << 8) | cpu level), so the probe can read the match
 * the player built without walking the battle state. */
extern volatile u32 gNdsMenuShellCssCommitCount;
extern volatile u32 gNdsMenuShellCssCommitSlot[4];
/* THE FIGHTER PAIR THIS RUN IS FOR -- the character select's twin of the stage
 * select's gNdsMenuShellSssWalkTargetGkind. 0xff means "the canonical
 * Mario/Fox pair", so an unpoked build takes ndsMenuShellCssWalkRestoreGate's
 * historical assignment byte for byte and p2_shell_loop's lap pattern does not
 * move. BOTH slots are needed because that gate commits both: slot 0 is the
 * human and slot 1 the level-3 CPU. A diagnostic pokes the same kind into both
 * for a mirror match, which is what lets one case cover that fighter's entry,
 * idle, attack and damage in a single run. */
#define NDS_CSS_WALK_TARGET_AUTO 0xffu
extern volatile u32 gNdsMenuShellCssWalkTargetKind;
extern volatile u32 gNdsMenuShellCssWalkTargetKind2;
u32 ndsMenuShellCssWalkTargetKind(u32 slot);
/* Cue requests this screen made, by the SOURCE's own FGM id, plus the last id.
 * Paired with the FGM miss ring this separates "the seam never asked" from
 * "the pack has no sample" -- the split P2-1c/P2-1c-1 established. */
extern volatile u32 gNdsMenuShellCssCueCount;
extern volatile u32 gNdsMenuShellCssCueLastId;
extern volatile u32 gNdsMenuShellCssAnnounceCount;
extern volatile u32 gNdsMenuShellCssModeToggleCount;
extern volatile u32 gNdsMenuShellCssRandomCount;
extern volatile u32 gNdsMenuShellCssRandomFallbackCount;
extern volatile u32 gNdsMenuShellCssRandomChooserCount;
extern volatile u32 gNdsMenuShellVsOptionsCheatCount;
extern volatile u32 gNdsMenuShellCssDoorSlideFrames;
/* Live source-fighter preview proof. Updated after the source process step and
 * before its display callbacks each CSS frame; retained across CSS teardown so
 * the scene-entry probe can inspect the last real preview state safely. */
extern volatile u32 gNdsPlayersVSPreviewFrameCount;
extern volatile u32 gNdsPlayersVSPreviewDrawCount;
/* Cumulative residency counters. The shell snapshots these at each CSS frame
 * boundary so its worst-frame recorder can publish per-frame deltas. */
extern volatile u32 gNdsPlayersVSPreviewAcquireLoadCount;
extern volatile u32 gNdsPlayersVSPreviewAcquireLoadFinishCount;
extern volatile u32 gNdsPlayersVSPreviewReleaseRetireCount;
extern volatile u32 gNdsPlayersVSPreviewDwellCommitCount;
extern volatile u32 gNdsPlayersVSPreviewAcquirePayloadReadCount;
extern volatile u32 gNdsPlayersVSPreviewResidentCapacityFailCount;
extern volatile f32 gNdsPlayersVSPreviewRotationY[NDS_MENU_SHELL_PLAYERS];
extern volatile s32 gNdsPlayersVSPreviewStatus[NDS_MENU_SHELL_PLAYERS];
extern volatile s32 gNdsPlayersVSPreviewMotion[NDS_MENU_SHELL_PLAYERS];
extern volatile u32
    gNdsPlayersVSPreviewFreeRotateFrames[NDS_MENU_SHELL_PLAYERS];
extern volatile f32
    gNdsPlayersVSPreviewLastFreeRotationY[NDS_MENU_SHELL_PLAYERS];
extern volatile s32
    gNdsPlayersVSPreviewLastFreeStatus[NDS_MENU_SHELL_PLAYERS];
extern volatile s32
    gNdsPlayersVSPreviewLastFreeMotion[NDS_MENU_SHELL_PLAYERS];
extern volatile u32 gNdsPlayersVSPreviewSelectedMask;
extern volatile u32 gNdsPlayersVSPreviewVisibleMask;
extern volatile u32 gNdsPlayersVSPreviewExitCount;
extern volatile u32 gNdsPlayersVSPreviewCostumeChangeCount;
extern volatile u32 gNdsPlayersVSPreviewSelectedKindMask;
extern volatile u32
    gNdsPlayersVSPreviewSelectedKindFrames[NDS_MENU_SHELL_FIGHTER_KINDS];
extern volatile s32
    gNdsPlayersVSPreviewSelectedKindStatus[NDS_MENU_SHELL_FIGHTER_KINDS];
extern volatile s32
    gNdsPlayersVSPreviewSelectedKindMotion[NDS_MENU_SHELL_FIGHTER_KINDS];

/* --- P2-1j/P2-1N, state-dependent menu surfaces. -------------------------
 *
 * The VS menu buttons and CSS gates are BG2 surfaces rather than oversized OBJ
 * cells. P2-1N also added source-ordered CSS overlays/animations (team labels,
 * READY and portrait flashes), so the CSS counter names every non-backdrop CSS
 * surface blit across BG2 and BG3. These counters are read against the global
 * UI-kit surface count by the loop verifier; no unowned blit is allowed. */
extern volatile u32 gNdsMenuShellVsButtonBlitCount;
extern volatile u32 gNdsMenuShellCssPanelBlitCount;
extern volatile u32 gNdsMenuShellSssPlaqueBlitCount;

/* --- P2-1f, the stage select. Same rule: none of it is read by gameplay. --- */

/* The cursor's slot, 0..9, in mnMapsGetGroundKind's own numbering (mnmaps.c
 * :453), and the ground kind that slot names -- 0xde for RANDOM, exactly as
 * the source spells it. */
extern volatile u32 gNdsMenuShellSssCursorSlot;
extern volatile u32 gNdsMenuShellSssCursorGkind;
/* The stage an opt-in build is for, so the scripted walk confirms on THAT
 * stage rather than on whichever slot a fixed cursor path happens to reach.
 * Returns Dream Land when no stage flag is set. */
/* Stage-select grid width, so the walk can tell the rows apart (P5's grid,
 * docs/P5/New_Stages.md, is six wide and three deep). */
#if NDS_P5
#define NDS_SSS_WALK_ROW 6u
#else
#define NDS_SSS_WALK_ROW 5u
#endif
/* "no explicit target": the walk picks the first stage the build has. */
#define NDS_SSS_WALK_TARGET_AUTO 0xffu
/* 0xff means "whichever stage this build has"; the harness pokes a gkind
 * to steer the walk at one stage in particular on an all-stages ROM. */
extern volatile u32 gNdsMenuShellSssWalkTargetGkind;
u32 ndsMenuShellSssWalkTargetGkind(void);
u32 ndsMenuShellSssWalkTargetSlot(void);
/* TRUE when this build has a ground other than Dream Land, so the walk's
 * stage-select cursor can be somewhere the fixed script would not fix. */
u32 ndsMenuShellSssHasNonDefaultGround(void);
u32 ndsMenuShellSssWalkCursorSlot(void);
/* Cursor moves that CHANGED the slot, and direction presses the lock table
 * refused. Non-zero `blocked` is the proof the locked cells are inert rather
 * than absent -- the same role gNdsMenuShellDeniedCount plays on the main
 * menu. */
extern volatile u32 gNdsMenuShellSssMoveCount;
extern volatile u32 gNdsMenuShellSssBlockedCount;
/* A/START accepted, and B taken back to the character select. */
extern volatile u32 gNdsMenuShellSssConfirmCount;
extern volatile u32 gNdsMenuShellSssBackCount;
/* THE WRITE PATH, which is what makes the stage claim a measurement and not an
 * assertion. `Commit` counts mnMapsSaveSceneData-equivalents; `Gkind` is the
 * ground it resolved to; `SlotGkind` is what the CURSOR named, which differs
 * from `Gkind` on the random path and equals it on the direct one -- one pair,
 * two code paths, and a control that can fail. */
extern volatile u32 gNdsMenuShellSssCommitCount;
extern volatile u32 gNdsMenuShellSssCommitGkind;
extern volatile u32 gNdsMenuShellSssCommitSlotGkind;
/* Which arm of mnMapsSaveSceneData's random pick resolved: the source's own
 * do-while (`Random`), or the bounded fallback it needs while this build has
 * ONE unlocked ground and its no-repeat clause is unsatisfiable (`Fallback`).
 * Published because "the loop terminated" is otherwise an assertion. */
extern volatile u32 gNdsMenuShellSssRandomCount;
extern volatile u32 gNdsMenuShellSssRandomFallbackCount;
/* Cue requests this screen made, by the source's own FGM id. */
extern volatile u32 gNdsMenuShellSssCueCount;
extern volatile u32 gNdsMenuShellSssCueLastId;

#endif /* NDS_MENU_SHELL_H */
