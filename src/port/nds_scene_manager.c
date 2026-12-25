/* The port's scene registry and seam: the scenes this build has, requests
 * and transitions between them (ndsSceneManagerRequest/Enter/Exit, called
 * by the imported taskman and the menus), each scene's draw-memory
 * preparation and the freeze report's scene, roster and heap words. A kind
 * that is not registered cannot be requested; every registered scene resets
 * the arena at its start. Contract and reasoning:
 * include/nds/nds_scene_manager.h. */

#include <string.h>
#include <gr/ground.h>
#include <nds/nds_card_errors.h>
#include <nds/nds_gx_engine.h>
#include <nds/nds_cold.h>
#include <nds/nds_freeze_diagnostics.h>
#include <nds/nds_lower_screen.h>
#include <nds/nds_os.h>
#include <nds/nds_p4.h>
#include <nds/nds_platform.h>
#include <nds/nds_scene_manager.h>
#include <nds/nds_frontend_overlay.h>
#include <nds/nds_particle_runtime.h>
#include <sc/scene.h>
#include <sys/malloc.h>
#include <sys/taskman.h>
#include "nds_build_config.h"
#if NDS_1P_INTRO_BAKE
#include <nds/arm9/cache.h>
#endif

/* THE REGISTRY. Only scenes this build actually has; a kind that is not here
 * cannot be requested. The order is the VS loop's order, which is also the
 * order P2-1d/e/f will fill the menus in.
 *
 * `NDS_SCENE_FLAG_ARENA_RESET` is not an aspiration: every one of these
 * reaches `syTaskmanStartTask`, which calls `syTaskmanInitGeneralHeap` on the
 * arena the scene declares (decomp sys/taskman.c:1227/:258). The flag is what
 * the exit hook keys the flat-high-water invariant on. */
static const NdsSceneDesc sNdsSceneTable[] = {
    /* The placeholder menu. Today it is the imported BattleShip VS Mode scene
     * (src/import/battleship_mnvsmode.c), which is why the loop needs no new
     * screen and no UI kit -- P2-1c owns that, P2-1d replaces this scene's
     * body with the real VS menu, and the loop below does not change when it
     * does. */
    { (u8)nSCKindVSMode, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_NONE },
    /* Character select and stage select exist as imported scenes already
     * (battleship_mnplayersvs.c, battleship_mnmaps.c) and are the loop's real
     * middle once P2-1e/f land. They are in the table now because a request to
     * either must be accepted, not refused, the moment those rows start. */
    { (u8)nSCKindPlayersVS, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_NONE },
    { (u8)nSCKindMaps, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_NONE },
    /* The match. Sudden Death is NOT a separate row: it is a second entry into
     * this same kind (scVSBattleStartSuddenDeath is the func_start swapped in
     * by battleship_scvsbattle.c:118), so it is exactly the re-entry the
     * high-water ring has to hold flat. */
    { (u8)nSCKindVSBattle, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_BATTLE,
      NDS_SCENE_TRANSITION_NONE },
    { (u8)nSCKindVSResults, NDS_SCENE_FLAG_ARENA_RESET,
      NDS_SCENE_TRANSITION_SOURCE },
    { (u8)nSCKindTitle, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_NONE },
#if NDS_MENU_SHELL
    /* P2-1d. The main menu. It is the one scene in this table with no imported
     * translation unit behind it -- nSCKindModeSelect was an NDS_SCENE_STUB --
     * so its StartScene is the port's own (src/nds/nds_menu_shell.c). It
     * declares the same arena as every other row, which is what keeps the
     * high-water ring comparable across kinds.
     *
     * Gated because it can only be REQUESTED when the shell exists: with the
     * flag off nothing names this kind, and admitting it would advertise a
     * destination whose scene is still the stub that parks forever. */
    { (u8)nSCKindModeSelect, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_NONE },
    /* P2-5u1. The two option screens behind the VS menu's OPTIONS row. Both
     * were missing here, and this table fails CLOSED, so every request for
     * either was refused and the shell stayed on the VS menu -- the owner's
     * Item Switch screen was unreachable for this reason as much as for the
     * refusing row that used to sit in front of it. A scripted lap showed it
     * plainly: gNdsSceneManagerRejectCount 21 with a scene ring of nothing
     * but VSMode.
     *
     * Same flags as the menu rows above: each resets the arena and declares
     * itself a menu, which is what keeps the high-water ring comparable
     * across kinds. Gated with the shell for the same reason ModeSelect is --
     * with the flag off their scenes are still NDS_SCENE_STUBs that park. */
    { (u8)nSCKindVSOptions, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_NONE },
    { (u8)nSCKindVSItemSwitch,
      NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_NONE },
#endif
#if NDS_MENU_SHELL || NDS_1P_GAME
    /* These source menus have no campaign dependency. Their imports and the
     * source-menu pump use this same gate; each owns its own transitions. */
    /* mnoption.c (battleship_mnoption.c); the ModeSelect OPTION entry. */
    { (u8)nSCKindOption, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_SOURCE },
    /* mnscreenadjust.c (battleship_mnscreenadjust.c); the Option screen's
     * SCREEN ADJUST row. Imported 2026-09-05: until then its stub parked, so
     * the row was a hang. The offsets it writes are a DS no-op (lbbackup). */
    { (u8)nSCKindScreenAdjust, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_SOURCE },
    /* mnbackupclear.c (battleship_mnbackupclear.c); the Option screen's target. */
    { (u8)nSCKindBackupClear, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_SOURCE },
    /* mnsoundtest.c (battleship_mnsoundtest.c); the DATA menu's SoundTest
     * row. Under the shell it is the native
     * src/nds/nds_menu_shell_soundtest.c screen (like the native DATA
     * screen below); the source scene still runs shell-off through the
     * generic pump. */
    { (u8)nSCKindSoundTest, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_SOURCE },
#endif
#if NDS_MENU_SHELL || NDS_1P_GAME
    /* mndata.c (battleship_mndata.c); the ModeSelect DATA entry. Under the
     * shell it is the native src/nds/nds_menu_shell_data.c screen
     * (2026-09-07); its remaining source child (Characters) stays
     * campaign-gated below. */
    { (u8)nSCKindData, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_SOURCE },
    /* mnvsrecord.c (battleship_mnvsrecord.c); the DATA menu's VS RECORD
     * row. Under the shell it is the native
     * src/nds/nds_menu_shell_vsrecord.c screen (like the native DATA
     * screen above); the source scene still runs shell-off through the
     * generic pump. */
    { (u8)nSCKindVSRecord, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_SOURCE },
    /* mncharacters.c; DATA's CHARACTERS target. Under the shell this is the
     * native src/nds/nds_menu_shell_characters.c surface. It is a DATA child,
     * not a 1P-campaign dependency, so it must exist when NDS_1P_GAME=0. */
    { (u8)nSCKindCharacters, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_SOURCE },
#endif
#if NDS_1P_GAME
    /* mn1pmode.c (battleship_mn1pmode.c); the ModeSelect 1P GAME entry. */
    { (u8)nSCKind1PMode, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_SOURCE },
    /* mn1pcontinue.c (battleship_mn1pcontinue.c); the 1P Continue screen. */
    { (u8)nSCKind1PContinue, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_SOURCE },
    /* mnmessage.c (battleship_mnmessage.c); the unlock-message scene. */
    { (u8)nSCKindMessage, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_SOURCE },
    /* P2-7 item 6. The attract pair, reached from the native title's idle
     * timer (nds_menu_shell_core.c). Same arena-reset discipline as every
     * other row so the high-water ring stays comparable, and SOURCE like the
     * rows above: each builds its own transition (scautodemo.c makes its
     * fade in scAutoDemoMakeFade; scexplain.c likewise). AutoDemo carries
     * BATTLE: it is a four-CPU battle, mechanically (scautodemo.c:546-579);
     * Explain carries MENU: it is the scripted How to Play screen
     * (scexplain.c:151-169, GameKey fighters). */
    /* scautodemo.c (battleship_scautodemo.c); the title-idle demo battle. */
    { (u8)nSCKindAutoDemo, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_BATTLE,
      NDS_SCENE_TRANSITION_SOURCE },
    /* scexplain.c (battleship_scexplain.c); the How to Play screen. BATTLE,
     * not MENU (2026-09-05): it stands two GameKey fighters on nGRKindExplain
     * with the battle reservations, runs through the battle runner and takes
     * the DS battle re-budget at syTaskmanStartTask like the demo. */
    { (u8)nSCKindExplain, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_BATTLE,
      NDS_SCENE_TRANSITION_SOURCE },
#if defined(REGION_US)
    /* mncongra.c (battleship_mncongra.c); Congratulations, a US-only scene. */
    { (u8)nSCKindCongra, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_SOURCE },
#endif
    /* P2-6 (2026-09-05). The campaign itself. The 1P menus route here from
     * mn1pmode.c: the character selects (mnplayers1pgame.c,
     * mnplayers1ptraining.c, mnplayers1pbonus.c for both bonus rounds), then
     * the manager loop (sc1pmanager.c, dispatched as nSCKind1PGame) drives
     * the ladder through the intro (sc1pintro.c), the fight, the tally
     * (sc1pstageclear.c), the challenger (sc1pchallenger.c), the two bonus
     * boards (sc1pbonusstage.c), the ending movie (mvending.c) and the
     * credits (scstaffroll.c). The MENU rows run through the source-scene
     * pump; the three BATTLE rows -- the ladder fight, the bonus boards and
     * Training -- run through the battle runner, which ticks each scene's
     * own update (taskman_seam_battle_host.c ndsSeamSceneUpdate). */
    { (u8)nSCKind1PGamePlayers, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_SOURCE },
    { (u8)nSCKindPlayers1PTraining, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_SOURCE },
    { (u8)nSCKind1PBonus1Players, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_SOURCE },
    { (u8)nSCKind1PBonus2Players, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_SOURCE },
    { (u8)nSCKind1PIntro, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_SOURCE },
    { (u8)nSCKind1PChallenger, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_SOURCE },
    { (u8)nSCKind1PScoreUnk, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_SOURCE },
    { (u8)nSCKind1PStageClear, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_SOURCE },
    { (u8)nSCKindEnding, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_SOURCE },
    { (u8)nSCKindStaffroll, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_MENU,
      NDS_SCENE_TRANSITION_SOURCE },
    { (u8)nSCKind1PGame, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_BATTLE,
      NDS_SCENE_TRANSITION_NONE },
    { (u8)nSCKind1PBonusStage, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_BATTLE,
      NDS_SCENE_TRANSITION_NONE },
    { (u8)nSCKind1PTrainingMode, NDS_SCENE_FLAG_ARENA_RESET | NDS_SCENE_FLAG_BATTLE,
      NDS_SCENE_TRANSITION_NONE },
#endif
};

#define NDS_SCENE_TABLE_COUNT \
    (u32)(sizeof(sNdsSceneTable) / sizeof(sNdsSceneTable[0]))

/* --gc-sections drops a global whose only readers are gdb and a verifier
 * script; that has reddened Boundary once already on "Missing ELF symbol". */
#define NDS_SCENE_PUBLISHED __attribute__((used))

NDS_SCENE_PUBLISHED volatile u32 gNdsSceneManagerEnterCount;
NDS_SCENE_PUBLISHED volatile u32 gNdsSceneManagerExitCount;
NDS_SCENE_PUBLISHED volatile u32 gNdsSceneManagerRequestCount;
NDS_SCENE_PUBLISHED volatile u32 gNdsSceneManagerRejectCount;
NDS_SCENE_PUBLISHED volatile u32 gNdsSceneManagerCurrKind = 0xffffffffu;
volatile u32 gNdsSceneManagerCurrIsBattle = 0u;
NDS_SCENE_PUBLISHED volatile u32 gNdsSceneManagerPrevKind = 0xffffffffu;
NDS_SCENE_PUBLISHED volatile u32 gNdsSceneManagerArenaBase;
NDS_SCENE_PUBLISHED volatile u32 gNdsSceneManagerArenaSize;
NDS_SCENE_PUBLISHED volatile u32 gNdsSceneManagerArenaMismatchCount;
NDS_SCENE_PUBLISHED volatile u8 gNdsSceneManagerRingKind[NDS_SCENE_MANAGER_RING];
NDS_SCENE_PUBLISHED volatile u32
    gNdsSceneManagerRingArenaHigh[NDS_SCENE_MANAGER_RING];
NDS_SCENE_PUBLISHED volatile u32
    gNdsSceneManagerRingArenaFree[NDS_SCENE_MANAGER_RING];
NDS_SCENE_PUBLISHED volatile u32
    gNdsSceneManagerRingTransition[NDS_SCENE_MANAGER_RING];
NDS_SCENE_PUBLISHED volatile u32 gNdsSceneManagerUnregisteredEnterCount;
NDS_SCENE_PUBLISHED volatile u32 gNdsSceneManagerCurrTransition;

NDS_SCENE_PUBLISHED volatile u32 gNdsSceneWalkHopsRemaining;
NDS_SCENE_PUBLISHED volatile u32 gNdsSceneWalkLoopsCompleted;

/* Index of the entry currently running, so Exit writes the slot Enter claimed
 * even if a nested start ever appears. */
static u32 sNdsSceneManagerRingIndex;
static u32 sNdsSceneManagerDepth;

const NdsSceneDesc *ndsSceneManagerFind(u32 kind)
{
    u32 i;

    for (i = 0u; i < NDS_SCENE_TABLE_COUNT; i++)
    {
        if ((u32)sNdsSceneTable[i].kind == kind)
        {
            return &sNdsSceneTable[i];
        }
    }
    return NULL;
}

void ndsSceneManagerRequest(u32 next_kind, u32 prev_kind)
{
    const NdsSceneDesc *desc = ndsSceneManagerFind(next_kind);
    u32 slot;

    if (desc == NULL)
    {
        /* Fail closed. Leaving the current scene running is recoverable and
         * loud (the counter is non-zero); writing an unknown kind into
         * scene_curr hands scManagerRunLoop a switch case it does not have,
         * which falls through its while(TRUE) and hangs with no evidence. */
        gNdsSceneManagerRejectCount++;
        return;
    }

    slot = gNdsSceneManagerRequestCount % NDS_SCENE_MANAGER_RING;
    gNdsSceneManagerRingTransition[slot] =
        ((prev_kind & 0xffu) << 8) | (next_kind & 0xffu);
    gNdsSceneManagerRequestCount++;

    gSCManagerSceneData.scene_prev = (u8)prev_kind;
    gSCManagerSceneData.scene_curr = (u8)next_kind;
    syTaskmanSetLoadScene();
}

#if NDS_1P_INTRO_BAKE
/* Where the debugger writes what the next still is to be: as a scene starts, as the 1P
 * manager starts, and before the intro reads its players. Its stub writes main memory
 * behind the data cache; what the cache holds of it the game goes on reading, and the
 * write is lost. It was luck whether something had emptied the cache on the way here:
 * the release of 12-20 had it, a release build of dev on 12-24 had not, and every
 * opponent's still was the first one's, Link's. So the cache is emptied right before
 * each of these stops. */
#define NDS_INTRO_BAKE_STOP(where) \
    void __attribute__((noipa, used)) ndsIntroBakeAt##where(void) \
    { \
        __asm__ volatile("" ::: "memory"); \
    } \
    void ndsIntroBakeStopAt##where(void) \
    { \
        DC_FlushAll(); \
        ndsIntroBakeAt##where(); \
    }
NDS_INTRO_BAKE_STOP(Scene)
NDS_INTRO_BAKE_STOP(Manager)
NDS_INTRO_BAKE_STOP(Players)
#endif

void ndsSceneManagerEnter(const void *arena_start, u32 arena_size)
{
#if NDS_1P_INTRO_BAKE
    ndsIntroBakeStopAtScene();
#endif
    u32 kind = (u32)gSCManagerSceneData.scene_curr;
    const NdsSceneDesc *desc = ndsSceneManagerFind(kind);

    /* The scene's load presents nothing until its first frame (a VS battle's
     * for 2.4 s, the 1P Polygon Team stage's for 3.4 s): the freeze report's
     * long budget until then. */
    NDS_FREEZE_DIAGNOSTICS_SCENE_LOAD();
    ndsCardSceneLoads();
    ndsGxEngineSceneBegins();
    sNdsSceneManagerDepth++;

    /* The stage state union is scene-scoped: each stage's InitAll sets the
     * fields it starts with and leaves others for later (Hyrule's twister
     * velocity and waits are first written when it moves, grhyrule.c:168).
     * The original loads each stage as an overlay; the DS links them all for
     * the whole run, so those fields kept the previous scene's bytes, and two
     * consoles whose last matches had ended on different ticks (a guest that
     * left mid-match) entered the next match with different stage state (P3
     * soak, 2026-10-07). Every scene starts it zeroed, as a first boot does;
     * nothing writes it before this (the Inishie ground-data setup and every
     * InitAll run later in the scene's start). Never under a running battle,
     * should a nested start ever appear. */
    if (gNdsSceneManagerCurrIsBattle == 0u)
    {
        memset(&gGRCommonStruct, 0, sizeof(gGRCommonStruct));
    }

    if (desc == NULL)
    {
        /* `nSCKindStartup` lands here on every boot and is expected: BattleShip's
         * startup scene declares the N64 overlay-derived arena
         * (mncommon/mnstartup.c:272, `ovl1_VRAM - ovl58_BSS_END`), not
         * `ndsTaskmanArenaStart()`, so it is deliberately outside the registry
         * and outside the arena invariant below. Any OTHER unregistered kind
         * means the table is incomplete and a flat ring covers less than it
         * claims -- which is why this is one counter and not a silent skip. */
        gNdsSceneManagerUnregisteredEnterCount++;
        gNdsSceneManagerCurrTransition = NDS_SCENE_TRANSITION_NONE;
    }
    else
    {
        gNdsSceneManagerCurrTransition = (u32)desc->transition;

        if ((desc->flags & NDS_SCENE_FLAG_ARENA_RESET) != 0u)
        {
            /* THE REWIND IS ONE CALL AWAY -- ndsBaseSyTaskmanStartTask ->
             * syTaskmanInitGeneralHeap (decomp sys/taskman.c:1227 -> :258) --
             * so every GObj thread the OUTGOING scene left registered is about
             * to become a pointer into the incoming scene's memory. The port's
             * thread registry is the only structure that outlives the rewind
             * still holding those pointers, so it is dropped HERE, at the
             * rewind that invalidates them, and not by a validity test in each
             * reader.
             *
             * P2-1b-1 measured: the VS Mode scene left two GObj threads
             * registered (sThreads[5]/[6] = 0x022c6868/0x022c7f20, both inside
             * this arena), the next VSBattle entry rewound over them, and
             * ndsOsRunThreads then read 0xFFFFFFFF out of the reused memory as
             * their coroutine and took a data abort in portCoroutineIsFinished
             * -- reported as a SIGILL in a function --gc-sections had already
             * deleted. Reads 0 on the first entry of a run. */
            (void)ndsOsForgetThreadsInArena(arena_start, arena_size);

            if (gNdsSceneManagerArenaBase == 0u)
            {
                gNdsSceneManagerArenaBase = (u32)(uintptr_t)arena_start;
                gNdsSceneManagerArenaSize = arena_size;
            }
            else if ((gNdsSceneManagerArenaBase !=
                      (u32)(uintptr_t)arena_start) ||
                     (gNdsSceneManagerArenaSize != arena_size))
            {
                /* Two loop scenes rewinding DIFFERENT arenas is not a reset
                 * discipline, and their high-waters are not comparable.
                 * Counted rather than asserted: a legitimate future scene may
                 * want its own arena, and this is what would tell the reader
                 * that a flat ring stopped meaning what it says. */
                gNdsSceneManagerArenaMismatchCount++;
            }
        }
    }

    sNdsSceneManagerRingIndex =
        gNdsSceneManagerEnterCount % NDS_SCENE_MANAGER_RING;
    gNdsSceneManagerRingKind[sNdsSceneManagerRingIndex] = (u8)kind;
    gNdsSceneManagerRingArenaHigh[sNdsSceneManagerRingIndex] = 0u;
    gNdsSceneManagerRingArenaFree[sNdsSceneManagerRingIndex] = 0u;

    gNdsSceneManagerPrevKind = (u32)gSCManagerSceneData.scene_prev;
    gNdsSceneManagerCurrKind = kind;
    ndsFrontendOverlayBeginScene(kind);
    gNdsSceneManagerCurrIsBattle =
        ((desc != NULL) && ((desc->flags & NDS_SCENE_FLAG_BATTLE) != 0u)) ?
        1u : 0u;
    gNdsSceneManagerEnterCount++;
    /* The last match's notices went with its text. */
    ndsLowerScreenNotice(NDS_LOWER_NOTICE_NET, 0u);
    ndsLowerScreenEnterScene(kind);
}

s32 ndsSceneManagerPrepareDrawMemory(void)
{
    /* The HW-triangle ROM no longer contains a producer/consumer for the old
     * 320x240 software sprite staging buffer. The generic rasterizer moved to
     * src/host/graphics_reference; target code commits HUD/effect sprites via
     * the native OAM/BG owners. Reserving 153,600 bytes here therefore bought
     * no drawable output and starved later fighter residency. Keep the taskman
     * seam for future draw-memory admission, but do not resurrect dead scratch. */
    return TRUE;
}

void ndsSceneManagerExit(void)
{
    u32 high = (u32)((uintptr_t)gSYTaskmanGeneralHeap.ptr -
                     (uintptr_t)gSYTaskmanGeneralHeap.start);
    u32 freed = (u32)((uintptr_t)gSYTaskmanGeneralHeap.end -
                      (uintptr_t)gSYTaskmanGeneralHeap.ptr);

#if NDS_PLAYTEST_LINES
    if (gNdsSceneManagerCurrKind != (u32)nSCKindVSBattle)
    {
        /* A match's rows, which its Results kept (ndsHostBattleFinish). */
        ndsPlatformPlaytestRowsStay(FALSE);
    }
#endif
    ndsPlatformBeginSceneTransition();

#if NDS_STAGE_HYRULE
    /* Taskman finished the frame/VBlank bracket before returning here. Drain
     * renderer-owned DMA before deleting the stage's names/palette references. */
    ndsRendererHardwareReleaseHyruleTextures();
#endif
    gNdsSceneManagerRingArenaHigh[sNdsSceneManagerRingIndex] = high;
    gNdsSceneManagerRingArenaFree[sNdsSceneManagerRingIndex] = freed;
    gNdsSceneManagerExitCount++;
    ndsFrontendOverlayEndScene();
    gNdsSceneManagerCurrIsBattle = 0u;
    if (sNdsSceneManagerDepth != 0u)
    {
        sNdsSceneManagerDepth--;
    }
}

#if NDS_FREEZE_DIAGNOSTICS
/* The freeze report's identity rows (nds_freeze_diagnostics.c, from its
 * watchdog tick, so nothing here may wait or allocate): the scene, the one
 * before it and the stage; each player's fighter kind -- the running battle's
 * state, else the menus' transfer copy -- and P4 content, player 1 in the top
 * byte; the general heap's free bytes. */
NDS_COLD void ndsSceneManagerFreezeIdentity(u32 words[4])
{
    const SCBattleState *state = gSCManagerBattleState;
    u32 i;

    if (((uintptr_t)state < 0x02000000u) || ((uintptr_t)state >= 0x02400000u) ||
        (((uintptr_t)state & 3u) != 0u))
    {
        state = &gSCManagerTransferBattleState;
    }
    words[0] = ((u32)gSCManagerSceneData.scene_curr << 16) |
               ((u32)gSCManagerSceneData.scene_prev << 8) |
               (u32)gSCManagerSceneData.gkind;
    words[1] = 0u;
    words[2] = 0u;
    for (i = 0u; i < GMCOMMON_PLAYERS_MAX; i++)
    {
        words[1] = (words[1] << 8) | (u32)state->players[i].fkind;
        words[2] = (words[2] << 8) | (u32)gNdsP4PlayerContent[i];
    }
    words[3] = (u32)((uintptr_t)gSYTaskmanGeneralHeap.end -
                     (uintptr_t)gSYTaskmanGeneralHeap.ptr);
}
#endif

sb32 ndsSceneWalkAdvance(u32 next_kind)
{
    (void)next_kind;
    return FALSE;
}
