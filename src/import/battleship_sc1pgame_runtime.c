/* P2 campaign runtime: import the source setup, spawn, waves and scoring.
 * The manager owns the persistent 1P battle state, including remaining stocks
 * and ally selections. The DS entry below preserves that state and boots the
 * original sc1PGameFuncStart, which calls sc1PGameSetupStageAll once. Platform
 * differences are confined to scene routing, video and taskman setup.
 */

#if NDS_1P_GAME

#include <nds/nds_frontend_overlay.h>
#include <nds/nds_ifcommon_oam.h>
#include <nds/nds_p7.h>
#include <stdint.h>
#include <ssb_types.h>
#include <ft/fighter.h>
#include <ft/ftcomputer.h>
#include <gm/generic.h>
#include <gr/ground.h>
#include <if/interface.h>
#include <wp/weapon.h>
#include <mn/menu.h>
#include <sc/scene.h>
#include <sys/dma.h>
#include <sys/video.h>
#include <reloc_data.h>

/* Same local extern as every other import TU; no port header publishes it. */
s32 syUtilsRandIntRange(s32 range);
/* The fight boot below (sc1pgame.c:2898-2920 on DS): the 3D layer reclaim
 * (nds_platform.h), the DS taskman arena (diagnostics_taskman_heap.c), the
 * battle re-budget (battleship_scvsbattle.c) and the rumble init the source
 * tail calls (gm/gmrumble.c, imported in battleship_ifcommon.c). */
#include <nds/nds_platform.h>
extern void *ndsTaskmanArenaStart(void);
extern size_t ndsTaskmanArenaSize(void);
extern void ndsBattleRebudgetSceneSetup(SYTaskmanSetup *setup);
extern void gmRumbleInitPlayers(void);
extern sb32 (*dLBCommonFuncMatrixList[])(void);
void gmRumbleMakeActor(void);
void gmRumbleResumeProcessAll(void);
void wpManagerAllocWeapons(void);
void efManagerInitEffects(void);
void func_ovl65_801910B0(void);
/* decomp sc/sc1pmode/sc1pgameboss.h:9. sc1pgame.c:2008 calls it; the boss TU
 * provides it behind the same flag. Narrow prototype, bonusstage pattern. */
void sc1PGameBossSetChangeWallpaper(void);

/* decomp ft/ftdef.h:5 verbatim (port include/ft/fighter.h lacks it; the
 * included TU uses it at sc1pgame.c:1385 setup path). */
#ifndef FTCOMMON_HANDICAP_DEFAULT
#define FTCOMMON_HANDICAP_DEFAULT 9
#endif

/* The source task setup references the overlay end; the DS entry replaces
 * its arena with the shared taskman arena before starting the scene. */
extern uintptr_t ovl65_BSS_END;

/* Owned by the step-1 pair battleship_sc1pmanager.c (originals there). */
extern s32 gSC1PManagerLevelDrop;
extern u8 gSC1PManagerKirbyTeamFinalCopy;

/* Keep the source runtime and replace only its platform entry. */
#define sc1PGameStartScene ndsExcludedSC1PGameStartScene

#include <nds/nds_kirby_hat_residency.h>
void ndsRendererNativeBeginKirbyHatMatch(void);
static void ndsSC1PGamePrepareKirbyHats(void);

static void ndsSC1PGameAllocFighters(u32 flags, s32 source_capacity)
{
    s32 capacity = 0;
    s32 player;
    /* SetupStageAll assigns the participating slots before this call.
     * Reserve one fighter/part pool per slot. Enemy waves keep all four;
     * sc1PGameSpawnEnemyTeamNext destroys its old actor before replacement. */
    if (gSCManagerBattleState != NULL)
    {
        for (player = 0; player < GMCOMMON_PLAYERS_MAX; player++)
        {
            if (gSCManagerBattleState->players[player].pkind != nFTPlayerKindNot)
            {
                capacity++;
            }
        }
    }
    ftManagerAllocFighter(flags,
        ((capacity > 0) && (capacity <= source_capacity)) ? capacity : source_capacity);
    ndsSC1PGamePrepareKirbyHats();
}
#define ftManagerAllocFighter ndsSC1PGameAllocFighters

/* sc1pgame.c:1771 seeds each enemy-team stock SObj with the sprite at offset
 * llStagePupupuFile2FileID inside gGMCommonFiles[4] (IFCommonDigits): the
 * upstream symbol is a mis-named link constant (StagePupupuFile2 is file
 * 0x68, a file id, not an offset), and 0x68 inside IFCommonDigits IS
 * llIFCommonDigits0Sprite (tools/reloc_data_symbols.us.txt:2966). The
 * display proc (:1690-1707) replaces the sprite per stage before anything is
 * drawn, so the seed only has to be a valid Sprite; the port names the same
 * bytes the ROM read. */
#define llStagePupupuFile2FileID llIFCommonDigits0Sprite
/* The Boss camera base uses this address as raw file-offset arithmetic;
 * StageLastFile2's Layer1DObj starts at the source offset 0x4d48. */
#define llGRLastMapFileHead (*(uintptr_t *)(uintptr_t)0x4d48u)

/* P7 U5: a P7 challenger fights on its row's stage, which may have no
 * challenger start points (the source's four challenger stages do): its two
 * players then take the stage's VS starts. The source's spawn lookups
 * (sc1pgame.c:913-945) halt on a missing point. */
static s32 ndsSC1PGameP7MapObjKind(s32 kind)
{
    if ((gNdsP7Challenger.active == 0u) || (mpCollisionGetMapObjCountKind(kind) != 0))
    {
        return kind;
    }
    if (kind == nMPMapObjKind1PGameChallengerPlayer)
    {
        return nMPMapObjKindBattlePlayer1;
    }
    if ((kind >= nMPMapObjKind1PGameChallengerEnemyStart) &&
        (kind <= nMPMapObjKind1PGameChallengerEnemyEnd))
    {
        return nMPMapObjKindBattlePlayer2 + (kind - nMPMapObjKind1PGameChallengerEnemyStart);
    }
    return kind;
}

static s32 ndsSC1PGameMapObjCountKind(s32 kind)
{
    return mpCollisionGetMapObjCountKind(ndsSC1PGameP7MapObjKind(kind));
}

static void ndsSC1PGameMapObjIDsKind(s32 kind, s32 *ids)
{
    mpCollisionGetMapObjIDsKind(ndsSC1PGameP7MapObjKind(kind), ids);
}
#define mpCollisionGetMapObjCountKind ndsSC1PGameMapObjCountKind
#define mpCollisionGetMapObjIDsKind ndsSC1PGameMapObjIDsKind
/* The overlay copy of the source (scripts/import-overlays/battleship/
 * src_sc_sc1pmode_sc1pgame.patch): identical except that the N64
 * title-signature check in sc1PGameFuncStart -- a DMA read of the cartridge
 * header plus a CALL into relocData file 200's MIPS code -- is compiled out
 * under SSB64_TARGET_NDS, since no include-side seam can skip a call through
 * a data pointer inside the function. */
/* The common interface files, less IFCommonAnnounceCommon outside Race to
 * the Finish (below). */
void ndsSC1PLoadCommonFiles(sb32 keep_letters);
/* Master Hand's fight has neither the countdown nor GO's letters: its wait sets
 * the status by itself. The source's body keeps a base name, and the one call
 * (no argument) reaches the port's, below. */
#define NDS_BOSS_WAIT_void ndsBaseSC1PGameWaitStageBossUpdate(void
#define NDS_BOSS_WAIT_ ndsSC1PGameWaitStageBossUpdate(
#define sc1PGameWaitStageBossUpdate(arg) NDS_BOSS_WAIT_##arg)
static void ndsSC1PGameWaitStageBossUpdate(void);
#pragma push_macro("lbRelocLoadFilesListed")
#undef lbRelocLoadFilesListed
#define lbRelocLoadFilesListed(file_ids, out_ptrs)     ndsSC1PLoadCommonFiles(         (gSCManagerSceneData.spgame_stage == nSC1PGameStageBonus3) ? TRUE : FALSE)
#include <battleship_overlay/src/sc/sc1pmode/sc1pgame.c>
#pragma pop_macro("lbRelocLoadFilesListed")
#undef ftManagerAllocFighter
#undef mpCollisionGetMapObjCountKind
#undef mpCollisionGetMapObjIDsKind
#undef sc1PGameWaitStageBossUpdate

static void ndsSC1PGameWaitStageBossUpdate(void)
{
    ndsBaseSC1PGameWaitStageBossUpdate();
    ndsIFCommonStartWithoutLampsEnd();
}

/* Admit the copy hats this ladder fight can show before its fighter loop,
 * as the VS battle does (battleship_scvsbattle.c): the Kirby Team's members
 * are made already holding a power, so their hat binds inside
 * ftManagerMakeFighter (ftmanager.c:634) and has to be resident by then.
 * Without this no hat was admitted and the first copied Kirby halted the
 * draw. The copy table lives in Kirby's MainMotion, so his files are set up
 * here, where the loop would have set them up a moment later. */
static void ndsSC1PGamePrepareKirbyHats(void)
{
    s32 player;

    if (gSCManagerBattleState == NULL)
    {
        return;
    }
    ndsRendererNativeBeginKirbyHatMatch();
    for (player = 0; player < GMCOMMON_PLAYERS_MAX; player++)
    {
        if ((gSCManagerBattleState->players[player].pkind != nFTPlayerKindNot) &&
            (gSCManagerBattleState->players[player].fkind == nFTKindKirby))
        {
            ftManagerSetupFilesAllKind(nFTKindKirby);
            break;
        }
    }
    ndsKirbyHatPrepare1PMatch(
        (gSCManagerSceneData.spgame_stage == nSC1PGameStageKirby) ?
            dSC1PGameKirbyTeamCopyKinds : NULL,
        ARRAY_COUNT(dSC1PGameKirbyTeamCopyKinds),
        gSC1PManagerKirbyTeamFinalCopy);
}

#undef sc1PGameStartScene

/* The common interface files (gmcommon.c), less IFCommonAnnounceCommon unless
 * `keep_letters`. Its 32,496 B are the letters of SUDDEN DEATH!, FAILURE and
 * COMPLETE! (ifcommon.c:2363, :3243, :3255): the campaign shows the last two
 * only in Race to the Finish (sc1PGameInitTimeUpMessage, grbonus3.c:86) and
 * Training never, while TIME UP and GAME SET are IFCommonGameStatus's. VS
 * drops them the same way (battleship_scvsbattle.c), which these battles did
 * not: Giant DK's and the Polygon Team's setups ran the heap out with them
 * resident and unread (P7 C1, Palutena's campaign). */
void ndsSC1PLoadCommonFiles(sb32 keep_letters)
{
    u32 count = ARRAY_COUNT(dGMCommonFileIDs);

    if ((keep_letters == FALSE) &&
        (dGMCommonFileIDs[count - 1u] == (u32)&llIFCommonAnnounceCommonFileID))
    {
        count--;
        gGMCommonFiles[count] = NULL;
    }
    lbRelocLoadFilesExtern(dGMCommonFileIDs, count, gGMCommonFiles,
        syTaskmanMalloc(lbRelocGetAllocSize(dGMCommonFileIDs, count), 0x10));
}

/* Bridge diagnostics: what was asked, what booted, what was refused and why.
 * RefusedStage is indexed by spgame_stage (CommonStart..ChallengerEnd). */
volatile u32 gNdsSC1PGameBridgeStageRequested;
volatile u32 gNdsSC1PGameBridgeAppliedCount;
volatile u32 gNdsSC1PGameBridgeRefusedCount;
volatile u32 gNdsSC1PGameBridgeRefusedStage[nSC1PGameStageChallengerEnd + 1];

static void ndsSC1PGameBridgeRefuse(u8 stage)
{
    gNdsSC1PGameBridgeRefusedCount++;
    if (stage <= (u8)nSC1PGameStageChallengerEnd)
    {
        NDS_DIAG(gNdsSC1PGameBridgeRefusedStage[stage]++);
    }
}

/* Preserve the manager's live state; the imported scene owns stage setup. */
void sc1PGameStartScene(void)
{
    u8 stage = gSCManagerSceneData.spgame_stage;
    /* P7 U5: a P7 challenger rides the source's first challenger rows (A4)
     * with its stage and fighter in them, for this fight only. */
    sb32 p7 = ((gNdsP7Challenger.active != 0u) &&
               (stage == (u8)nSC1PGameStageChallengerStart)) ? TRUE : FALSE;
    SC1PGameStage p7_saved;

    gNdsSC1PGameBridgeStageRequested = stage;

    if (stage > (u8)nSC1PGameStageChallengerEnd)
    {
        ndsSC1PGameBridgeRefuse(stage);
        return;
    }
    if (p7 != FALSE)
    {
        p7_saved = dSC1PGameStageDesc[stage];
        /* A row with no stage of its own (NDS_P7_ANY: Peach) fights on the
         * carrier row's; writing 0xFF loaded no ground and faulted in
         * grWallpaperMakeStatic (walk witness, 2026-10-18). */
        if (gNdsP7Challenger.gkind != NDS_P7_ANY)
        {
            dSC1PGameStageDesc[stage].gkind = gNdsP7Challenger.gkind;
        }
        dSC1PGameStageDesc[stage].fkind[0] = gNdsP7Challenger.fkind;
    }
    /* Campaign dependencies carry every opponent, including all polygon
     * donors and Master Hand's native owner. The source setup chooses actual
     * team members; table placeholders are not an admission list. */

    gSCManagerBattleState = &gSCManager1PGameBattleState;
    gSCManagerBattleState->game_type = nSCBattleGameType1PGame;

    gNdsSC1PGameBridgeAppliedCount++;

    /* THE FIGHT ITSELF (sc1pgame.c:2898-2920), once the stage is
     * admitted. The source boots the battle task with dSC1PGameTaskmanSetup
     * and sc1PGameFuncStart through scManagerFuncUpdate and, when the task
     * returns, resets the bonus tallies, silences the BGM and re-arms the
     * rumble players. The DS differences are the ones every battle scene
     * carries: the 3D layer is reclaimed from the native menus
     * (battleship_scvsbattle.c), the setup is re-budgeted to the DS display
     * list, graphics heap and RDP sizes (ndsBattleRebudgetSceneSetup, the
     * same numbers the VS match uses; the N64 arena words are overridden at
     * syTaskmanStartTask for every registered kind), and the scene is marked
     * nSCKind1PGame for the seam: sc1pmanager.c:364-385 and :512-523 leave
     * scene_curr at the intro or the challenger when they call this, and the
     * seam routes the battle runner by scene_curr (taskman_seam_harness.c).
     * The manager writes the next scene_curr itself when the task returns
     * (:399, :469), so nothing is restored here. */
    ndsPlatformSet3DLayerEnabled(TRUE);
    gSCManagerSceneData.scene_prev = gSCManagerSceneData.scene_curr;
    gSCManagerSceneData.scene_curr = (u8)nSCKind1PGame;

    dSC1PGameVideoSetup.zbuffer = SYVIDEO_ZBUFFER_START(320, 240, 0, 10, u16);
    syVideoInit(&dSC1PGameVideoSetup);

    ndsBattleRebudgetSceneSetup(&dSC1PGameTaskmanSetup);
    /* The first Hyrule fight drives source DL kind 1 to 240 B while the
     * shared native battle budget keeps only 32 B.  Keep DL0 on the shared
     * admission value and give this source scene a bounded 512 B DL1; the
     * taskman rebudget predicate keys on DL0, so this survives scene load. */
    dSC1PGameTaskmanSetup.scene_setup.dl_buffer1_size = sizeof(Gfx) * 64u;
    dSC1PGameTaskmanSetup.func_start = sc1PGameFuncStart;
    {
        SYTaskmanSetup setup = dSC1PGameTaskmanSetup;

        setup.scene_setup.arena_start = ndsTaskmanArenaStart();
        setup.scene_setup.arena_size = ndsTaskmanArenaSize();
        scManagerFuncUpdate(&setup);
    }
    if (p7 != FALSE)
    {
        dSC1PGameStageDesc[stage] = p7_saved;
    }

    sc1PGameInitBonusStats();
    syAudioStopBGMAll();
    /* sc1pgame.c:2913-2916 spins until the BGM player reports stopped; the
     * DS mixer clears its playing flag inside StopAll (nds_audio_bgm.c), so
     * the spin exits at once and cannot outlive a stopped stream. */
    while (syAudioCheckBGMPlaying(0) != FALSE)
    {
        continue;
    }
    syAudioSetBGMVolume(0, 0x7800);
    func_800266A0_272A0();
    gmRumbleInitPlayers();
    /* The battle may have borrowed the frontend tail (nds_frontend_overlay.c):
     * reload it before the manager calls the next intro, tally, continue or
     * challenger scene. */
    ndsFrontendOverlayRestoreTail();
}

#endif /* NDS_1P_GAME */
