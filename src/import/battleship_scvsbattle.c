/* Compile the original BattleShip VS Battle translation unit. Live-input
 * battle_playable uses the original scene tail through a DS arena adapter;
 * bounded harness builds retain their short taskman path below. */
#include <PR/gbi.h>
#include <PR/os.h>
#include <PR/ultratypes.h>
#include <ft/fighter.h>
#include <gm/generic.h>
#include <gm/gmsound.h>
#include <gr/ground.h>
#include <if/interface.h>
#include <mn/menu.h>
#include <nds/nds_audio_assets.h>
#include <nds/nds_audio_bgm.h>
#include <nds/nds_audio_fgm.h>
#include <nds/nds_battle.h>
#include <nds/nds_effect_quads.h>
#include "nds_p4_effects.generated.h"
#include <nds/nds_effects.h>
#include <nds/nds_ft_pose.h>
#include <nds/nds_ifcommon_oam.h>
#include <nds/nds_platform.h>
#include <nds/nds_reloc_assets.h>
#include <nds/nds_renderer.h>
#include <nds/nds_kirby_hat_residency.h>
#include <nds/nds_load_ahead.h>
#include <nds/nds_p4.h>
#include <nds/nds_startup.h>
#include <nds/nds_net_session.h>
#include <reloc_data.h>
#include <sc/scene.h>
#include <sys/audio.h>
#include <sys/controller.h>
#include <sys/obj.h>
#include <sys/objhelper.h>
#include <sys/objman.h>
#include <sys/rdp.h>
#include <sys/taskman.h>
#include <sys/video.h>

extern void *ndsTaskmanArenaStart(void);
extern size_t ndsTaskmanArenaSize(void);
extern s32 gcGetGObjsActiveNum(void);
extern u32 sGCCamerasActiveNum;
extern u32 sGCSpritesActiveNum;
extern s32 sSYTaskmanStatus;
extern sb32 (*dLBCommonFuncMatrixList[])(void);

void scVSBattleSetupFiles(void);
void scVSBattleFuncUpdate(void);
void scVSBattleFuncLights(Gfx **dls);
void scVSBattleStartBattle(void);
void gmCameraSetViewportDimensions(s32 ulx, s32 uly, s32 lrx, s32 lry);
GObj *gmCameraMakeWallpaperCamera(void);
void gmCameraMakeBattleCamera(void);
void gmCameraMakePlayerArrowsCamera(void);
void gmCameraMakePlayerMagnifyCamera(void);
void gmCameraScreenFlashMakeCamera(void);
GObj *gmCameraMakeInterfaceCamera(void);
GObj *gmCameraMakeEffectCamera(void);
void itManagerInitItems(void);
void wpManagerAllocWeapons(void);
void efManagerInitEffects(void);
void gmRumbleMakeActor(void);
void gmRumbleInitPlayers(void);
void ndsSCVSBattleManagerFuncUpdate(SYTaskmanSetup *setup);
u32 ndsRendererHardwareReleaseEntryStartupTextures(u32 first, u32 limit);
u32 ndsRendererEntryEffectStartupIdleFrames(void);
/* Weak: the renderer defines them only in a build whose contents have
 * entry-only corners (generate_nds_entry_effects.py --p4). */
void ndsRendererEntryP4RetireEntries(void **storage) __attribute__((weak));
u32 ndsRendererEntryP4EntryIdleFrames(void) __attribute__((weak));
static void ndsSCVSBattleBeginScenePlacement(void);
static void ndsSCVSBattleStartPlayBGM(void);
static void ndsSCVSBattlePrepareBeforeTimer(void);
/* Retiring the entry's textures is 750K ticks of work, a frame and a half in
 * the second after "GO!", so each tick does a step of it. */
enum
{
    nNdsEntryRetireWait = 0,
    nNdsEntryRetireRelease,
    nNdsEntryRetireGameplay,
    nNdsEntryRetireDust,
    nNdsEntryRetireDone
};
#define NDS_ENTRY_RETIRE_NAMES_A_TICK 6u
#define NDS_ENTRY_RETIRE_IMAGES_A_TICK 3u
static u32 sNdsSCVSBattleEntryRetire;
static u32 sNdsSCVSBattleEntryRetireNext;
static u32 sNdsSCVSBattleEntryRootsRetired;

_Static_assert(nSCKindVSBattle == NDS_PLATFORM_SCENE_KIND_VS_BATTLE,
               "nds_platform.h names the VS battle's scene kind");

#define scVSBattleStartScene ndsBaseSCVSBattleStartScene
#define scVSBattleStartBattle ndsBaseSCVSBattleStartBattle
#define scVSBattleStartSuddenDeath ndsBaseSCVSBattleStartSuddenDeath
#define scVSBattleFuncUpdate ndsBaseSCVSBattleFuncUpdate
#define scManagerFuncUpdate ndsSCVSBattleManagerFuncUpdate
#define mpCollisionSetPlayBGM ndsSCVSBattleStartPlayBGM
void ndsBaseSCVSBattleStartScene(void);
void ndsBaseSCVSBattleStartBattle(void);
void ndsBaseSCVSBattleStartSuddenDeath(void);
void ndsBaseSCVSBattleFuncUpdate(void);

#include <battleship_overlay/src/sc/sccommon/scvsbattle.c>

/* The heap the finished battle left as this scene enters its Sudden Death
 * (ndsSCVSBattleManagerFuncUpdate; a match's heap only shrinks, so this is
 * its low-water): the same stage and no more fighters, the forecast of what
 * Sudden Death leaves. All ones outside it. */
static u32 sNdsSCVSBattleLastBattleFree = 0xffffffffu;

/* What Sudden Death must leave beside SUDDEN DEATH!'s letters:
 * ifCommonSetMaxNumGObj's latch (ifcommon.c:3160). */
#define NDS_SCVSBATTLE_LETTERS_KEEP_FREE (25u * 1024u)

/* The common interface files, less IFCommonAnnounceCommon outside Sudden
 * Death. Its 32,496 B hold the letters of SUDDEN DEATH! and of the 1P bonus
 * boards' FAILURE and COMPLETE! (ifcommon.c:2363, :3243, :3255); a VS battle
 * shows only the first, and only in the Sudden Death that restarts this scene
 * with every file loaded again. Four heavy contents on Congo Jungle ran the
 * heap out with those letters resident and unread (2026-10-18). Sudden Death
 * loads them when the battle before it left room for them above the latch;
 * otherwise it announces itself by voice alone
 * (battleship_ifcommon.c ifCommonSuddenDeathMakeInterface) rather than run
 * the heap out. The bonus boards and the 1P game load their own list. */
#if defined(NDS_LAB_FOURCPU_WORDS) && NDS_LAB_FOURCPU_WORDS
/* LAB: a song under the whole load (its id + 1), as the other scenes' loads have
 * one: it shares the card (the ARM7's sReport says how long its packets took). */
__attribute__((used)) volatile u32 gNdsLabLoadMusic;
#endif
/* Whose files the load takes with player `i`'s: the contents on his kind, in the
 * players' order, and then the kind itself (ftManagerSetupFilesAllKind). */
static u32 ndsSCVSBattleReadAheadKind(uint16_t *keys, s32 i, sb32 pair)
{
    const SCPlayerData *players = gSCManagerBattleState->players;
    const s32 fkind = players[i].fkind;
    sb32 is_kind = FALSE;
    u32 count = 0u;
    s32 k;

    for (k = 0; k < GMCOMMON_PLAYERS_MAX; k++)
    {
        if ((players[k].pkind == nFTPlayerKindNot) || (players[k].fkind != fkind))
        {
            continue;
        }
        if (k < i)
        {
            return 0u;                  /* they came with that player */
        }
#if NDS_P4
        if (gNdsP4PlayerContent[k] != 0u)
        {
            keys[count++] = NDS_LOAD_AHEAD_CONTENT(gNdsP4PlayerContent[k]);
            continue;
        }
#endif
        is_kind = TRUE;
    }
    if (is_kind != FALSE)
    {
        keys[count++] = NDS_LOAD_AHEAD_KIND(fkind);
        if (pair != FALSE)
        {
            keys[count++] = NDS_LOAD_AHEAD_PAIR(fkind);
        }
    }
    return count;
}

#if NDS_PLAYTEST_LINES
/* Where the load began, for the lower screen's LOAD row (ndsBattlePlaytestLoad). */
u32 gNdsPlaytestLoadBegan;
u32 gNdsPlaytestLoadBytes;
#endif
/* What this match reads from here on, ahead of it. */
static void ndsSCVSBattleReadAhead(void)
{
    const sb32 pair = ndsAnimCacheRosterIsPair();
    uint16_t keys[NDS_LOAD_AHEAD_KEYS];
    u32 count = 0u;
    s32 i;

#if defined(NDS_LAB_FOURCPU_WORDS) && NDS_LAB_FOURCPU_WORDS
    if (gNdsLabLoadMusic != 0u) syAudioPlayBGM(0, (s32)gNdsLabLoadMusic - 1);
#endif
#if NDS_PLAYTEST_LINES
    {
        extern volatile uint32_t gNdsAudioStorageBytes;

        gNdsPlaytestLoadBegan = ndsPlatformVBlankCount();
        gNdsPlaytestLoadBytes = gNdsAudioStorageBytes;
    }
#endif
    keys[count++] = NDS_LOAD_AHEAD_SCENE(nSCKindVSBattle);
    keys[count++] = NDS_LOAD_AHEAD_STAGE(gSCManagerBattleState->gkind);
    for (i = 0; i < GMCOMMON_PLAYERS_MAX; i++)
    {
        if (gSCManagerBattleState->players[i].pkind != nFTPlayerKindNot)
        {
            count += ndsSCVSBattleReadAheadKind(&keys[count], i, pair);
        }
    }
    ndsLoadAheadBegin(keys, count);
}

static void ndsSCVSBattleLoadCommonFiles(void)
{
    u32 count = ARRAY_COUNT(dGMCommonFileIDs);

    ndsSCVSBattleReadAhead();
    if (dGMCommonFileIDs[count - 1u] == (u32)&llIFCommonAnnounceCommonFileID)
    {
        u32 letters = (u32)lbRelocGetAllocSize(&dGMCommonFileIDs[count - 1u], 1u);

        if ((gSCManagerSceneData.is_suddendeath == FALSE) ||
            (sNdsSCVSBattleLastBattleFree <
             (letters + NDS_SCVSBATTLE_LETTERS_KEEP_FREE)))
        {
            count--;
            gGMCommonFiles[count] = NULL;
        }
    }
    lbRelocLoadFilesExtern(dGMCommonFileIDs, count, gGMCommonFiles,
        syTaskmanMalloc(lbRelocGetAllocSize(dGMCommonFileIDs, count), 0x10));
}
#pragma push_macro("lbRelocLoadFilesListed")
#undef lbRelocLoadFilesListed
#define lbRelocLoadFilesListed(file_ids, out_ptrs) ndsSCVSBattleLoadCommonFiles()
#include "../../decomp/BattleShip-main/decomp/src/sc/sccommon/scvsbattlefiles.c"
#pragma pop_macro("lbRelocLoadFilesListed")

#undef scVSBattleStartScene
#undef scVSBattleStartBattle
#undef scVSBattleStartSuddenDeath
#undef scVSBattleFuncUpdate
#undef scManagerFuncUpdate
#undef mpCollisionSetPlayBGM

/* Defined below, next to `scVSBattleStartBattle`. Declared here because the
 * adapter remaps `func_start` onto it and runs first in this file. */
void scVSBattleStartSuddenDeath(void);

void ndsSCVSBattleManagerFuncUpdate(SYTaskmanSetup *setup)
{
    SYTaskmanSetup ds_setup = *setup;

    ds_setup.scene_setup.arena_start = ndsTaskmanArenaStart();
    ds_setup.scene_setup.arena_size =
        ndsNetBattleArenaBytes((u32)ndsTaskmanArenaSize());
    if (ds_setup.scene_setup.func_update == ndsBaseSCVSBattleFuncUpdate)
    {
        ds_setup.scene_setup.func_update = scVSBattleFuncUpdate;
    }
    if (ds_setup.func_start == ndsBaseSCVSBattleStartBattle)
    {
        ds_setup.func_start = scVSBattleStartBattle;
    }
    /* Same remap for the other entry into this scene. Without it Sudden Death
     * kept the decomp start even once a wrapper existed, so the setup table and
     * this adapter have to agree. */
    if (ds_setup.func_start == ndsBaseSCVSBattleStartSuddenDeath)
    {
        ds_setup.func_start = scVSBattleStartSuddenDeath;
    }
    /* The finished battle's heap is still in place: its free bytes for the
     * Sudden Death's letters (ndsSCVSBattleLoadCommonFiles), or in a lockstep
     * match what all its consoles reckon it left. */
    sNdsSCVSBattleLastBattleFree =
        (ds_setup.func_start == scVSBattleStartSuddenDeath) ?
            ndsNetBattleHeapLeft((u32)((uintptr_t)gSYTaskmanGeneralHeap.end -
                                       (uintptr_t)gSYTaskmanGeneralHeap.ptr)) :
            0xffffffffu;
    gNdsSCVSBattleLifecycleArenaAdapterCount++;
    scManagerFuncUpdate(&ds_setup);
}


/* The DS-side texture preparation every entry into `nSCKindVSBattle` performs,
 * in one place so that entry one, a START rematch, and Sudden Death cannot drift
 * apart -- which is exactly how the second-entry corruption happened: the calls
 * matched and their effects did not.
 *
 * Order is load-bearing. The atlas release has to precede the allocator reset
 * (`glResetTextures` invalidates every texture name, so a software owner still
 * holding one must let go first), and the reset has to precede both prepares so
 * they upload into an empty pool. Cost is one atlas rebuild per entry at
 * scene-entry time, which is the cheap side of the load/gameplay trade this
 * project always takes. */
/* include/nds/renderer_fighter_lean.h (slice 2c). */
void ndsFtrLeanAdmitSceneTexturesReady(void);
/* src/port/reloc_backend_stage_draw_loop.c (S6). */
void ndsBattleWarmNativeStageTextures(void);

void ndsBattlePrepareSceneTextures(void)
{
    sNdsSCVSBattleEntryRetire = nNdsEntryRetireWait;
    sNdsSCVSBattleEntryRetireNext = 0u;
    sNdsSCVSBattleEntryRootsRetired = FALSE;
    ndsIFCommonNativeOamReleaseCloudTextures();
    /* Before the reset, for the reason above: glResetTextures invalidates
     * every name, so anything holding one has to let go first. */
    ndsRendererHardwareDiscardParticleAtlas();
    ndsRendererHardwareResetSceneTextureVram();
    /* The static corpus is Dream Land's pin set (P1). On any other stage it
     * only spent 83,840 bytes of texture VRAM and armed the Pupupu source-
     * frame image reuse; a blob stage pins its own textures at owner prepare. */
    if ((gSCManagerBattleState == NULL) ||
        (gSCManagerBattleState->gkind == nGRKindPupupu))
    {
        (void)ndsRendererHardwarePrepareBattleStaticTextures();
    }
    /* A blob stage's own images before the owners below: on Hyrule Castle
     * with four contents they left the stage none (S6). */
    ndsBattleWarmNativeStageTextures();
    (void)ndsIFCommonNativeOamPrepareClouds();
    /* LAST, and the order is the fix rather than a preference.
     *
     * Measured 2026-08-01 on three tick-HUD ROMs that differ only in these
     * flags. Control and NDS_PARTICLE_RUNTIME=1 both run a clean match with
     * ViolationCount 0 and StagePrepareBuildCount 2. Adding
     * NDS_PARTICLE_DRAW=1 -- with the atlas prepared HERE, between the
     * static set and the interface -- aborts at the GO countdown
     * (ifCommonTrafficMakeSObj, MALLOCOVF=0, so not the heap) and, on the runs
     * that got past it, reported ViolationCount 1 with stage rebuilds 197.
     *
     * Raw capacity was never short: 262,144 texture VRAM, 136,192 static,
     * 57,344 for the interface's three A3I5 atlases (256x128 + 128x128 +
     * 128x64), 32,768 for this one, ~30 KB spare. What is short is a
     * CONTIGUOUS 32,768 run -- libnds splits blocks per bank, and this
     * allocator has already refused a 4,096-byte upload with 268,800 free
     * (PORTING.md, the second-entry corruption). Taking the largest free run
     * before the interface asks for one is what breaks it.
     *
     * So the interface gets first refusal and the cosmetic atlas fails closed:
     * AtlasFailCount rises, ndsRendererHardwareParticleAtlasName returns 0, and
     * the quad emit draws nothing. A silent loss of effects beats an abort at
     * the countdown. Still after the static set, so it stays above that span. */
    (void)ndsRendererHardwarePrepareParticleAtlas();
    /* Tiny and last on purpose: five 16x32 PAL16 names cannot fragment the
     * allocator ahead of the large interface/particle allocations above. The
     * gameplay draw then performs a name bind only -- no N64 texel/TLUT decode,
     * conversion, cache lookup or texture allocation on an impact frame. */
    (void)ndsRendererHardwarePrepareImpactWaveTextures();
    /* M1: the 13 DamageSlash MaterialAnim frames are only 10,752 bytes in
     * PAL16.  Make them resident here so a hit frame performs a name bind and
     * never replaces texture storage from inside gcDrawAll. */
    (void)ndsRendererHardwarePrepareDamageSlashTextures();
    /* Five tiny AOT-native names (four PAL16, one A5I3) after every large
     * scene allocation. Rebirth frames therefore bind only resident DS data. */
    (void)ndsRendererHardwarePrepareRebirthHaloTextures();
    /* Mario pipe / Fox Arwing carry 24 small preconverted PAL16/A5I3 images.
     * Allocate them after every larger scene owner so entry frames perform only
     * resident DS texture binds -- no N64 texture/TLUT conversion and no hot
     * allocator traffic while the fighters are appearing. */
    (void)ndsRendererHardwarePrepareEntryEffectTextures();
    /* Allocate the small dust planes after the larger entry owners. Convert
     * once before GO; effect draws only bind these resident native names. */
    (void)ndsRendererHardwarePrepareDamageFlyMDustTextures(
        NDS_DAMAGE_FLY_MDUST_ALL_BANDS);
    /* The source can reveal Fox's gun long after GO. Prepare its 256-byte
     * texels and 32-byte palette now, after the large scene allocations;
     * first use must only bind the resident name. */
    (void)ndsRendererHardwarePrepareFoxGunTexture();
    /* The fighters' shadow, the hits' orbs, sparks and small shocks, and what
     * Remix's own effects need. A VS match, whose fighters need this room,
     * brings them in its first ticks instead (ndsSCVSBattleEntryRetireStep). */
    if (gSCManagerSceneData.scene_curr != nSCKindVSBattle)
    {
        u32 sheet;

        ndsRendererAdapterPrepareShadows();
        for (sheet = 0u; sheet < NDS_EFFECT_SHEET_FIRE; sheet++)
        {
            (void)ndsRendererHardwarePrepareEffectSheet(sheet);
        }
        for (sheet = 0u; sheet < NDS_P4_EFFECT_SHEETS; sheet++)
        {
            (void)ndsRendererHardwarePrepareP4EffectSheet(sheet);
        }
    }
    /* P2-2p8 Phase 1 slice 2c: LAST. The fighter texture admission (when
     * gNdsFtrLeanAdmit is set) packs around everything the scene placed above;
     * run before the reset, it was discarded by it. */
    ndsFtrLeanAdmitSceneTexturesReady();
}

/* GAME SET never appeared -- owner, 2026-07-31: "No 'Game set' after winning
 * sudden death" -- and the cause is that this port never called the source's own
 * placement initializer.
 *
 * `ifCommonBattleInitPlacement` (decomp ifcommon.c:2558) counts the live teams
 * and sets `sIFCommonBattlePlace = teams - 1`. The announcement is driven by that
 * counter: when a team loses its last stock, `ifcommon.c:2735-2740` does
 * `sIFCommonBattlePlace--` and calls `ifCommonAnnounceEndMessage()` -- which is
 * the only VS path to `ifCommonAnnounceGameSetMakeInterface` -- **only if the
 * result is exactly 0**. Nothing in this tree called the initializer (the
 * original's caller is in one of the unmatched interface routines), so the
 * counter sat at its `.bss` zero, the first elimination took it to -1, and the
 * `== 0` test could never be true. Measured before changing anything: a Sudden
 * Death run read `SD-ANNOUNCE=place=0` at frame 40, before any death.
 *
 * That makes this a NORMAL-match defect too, not a Sudden-Death one: no VS match
 * of any length has ever announced GAME SET. It is called from both battle
 * entries for that reason, after `ndsBase...Start*` has populated
 * `gSCManagerBattleState->players[]`, which is what the initializer reads.
 *
 * Re-initialising per entry is also required rather than incidental: the counter
 * is a scene-lifetime static that the taskman arena rewind does not touch, so a
 * Sudden Death or rematch entry would otherwise inherit the previous match's
 * decremented value -- the same law as SwitchPlan 3.12. */
static void ndsSCVSBattleBeginScenePlacement(void)
{
    ifCommonBattleInitPlacement();
    gNdsSCVSBattlePlacementInitCount++;
    /* And the other half of making GAME SET survivable: the update proc that
     * announcement installs dereferences the two particle GObjs unconditionally,
     * and they are NULL while the particle runtime is off. See
     * unimported_source_stubs.c for the measurement. */
    ndsEFParticleEnsureGObjPlaceholders();
}

/* The DS overlay moves this source audio pair after timer/fade allocation;
 * object order and BGM-before-crowd order stay unchanged. Do every
 * DS-side scene prepare here and drain the animation preload before delegating
 * to the source BGM start. Previously these ran after ndsBase... returned, so
 * cartridge reads and texture preparation overlapped the countdown/audio and
 * produced the exact startup hitch the owner reported. */
static void ndsSCVSBattlePrepareBeforeTimer(void)
{
    ndsBattlePrepareSceneTextures();
    ndsSCVSBattleBeginScenePlacement();
}

void ndsEFManagerPrepareScripts(void);

static void ndsSCVSBattleStartPlayBGM(void)
{
    ndsKirbyHatPrepareMatch();
    ndsEFManagerPrepareScripts();
    /* The clips themselves come behind the match's last large allocations
     * (ndsHostBattlePrepare), which pushed most of them out again. */
    ndsAnimCachePreloadMatch();
    mpCollisionSetPlayBGM();
}

void scVSBattleStartBattle(void)
{
    gNdsSCVSBattleOriginalFuncStartResult =
        NDS_SCVSBATTLE_ORIGINAL_FUNC_START_PASS;

    ndsRendererNativeBeginKirbyHatMatch();
    ndsBaseSCVSBattleStartBattle();

    gNdsSCVSBattleOriginalGObjCount = (u32)gcGetGObjsActiveNum();
    gNdsSCVSBattleOriginalCameraCount = sGCCamerasActiveNum;
    gNdsSCVSBattleOriginalMainGObjID = 0xffffffffu;
    gNdsSCVSBattleOriginalPlayerCount = gSCManagerBattleState->pl_count;
    gNdsSCVSBattleOriginalCpuCount = gSCManagerBattleState->cp_count;
    gNdsSCVSBattleOriginalGameRule = gSCManagerBattleState->game_rules;
    gNdsSCVSBattleOriginalTime = gSCManagerBattleState->time_limit;
    gNdsSCVSBattleOriginalStock = gSCManagerBattleState->stocks;
    gNdsSCVSBattleOriginalIsTeam = gSCManagerBattleState->is_team_battle;
    gNdsSCVSBattleOriginalGKind = gSCManagerBattleState->gkind;
    gNdsSCVSBattleOriginalScenePrev = gSCManagerSceneData.scene_prev;
    gNdsSCVSBattleOriginalSceneCurr = gSCManagerSceneData.scene_curr;

    if (gNdsSCVSBattleOriginalLoadedFileCount != 0u)
    {
        gNdsSCVSBattleOriginalSetupMask |=
            NDS_SCVSBATTLE_SETUP_FILES_READY;
    }
    if (sGCCamerasActiveNum >= 1u)
    {
        gNdsSCVSBattleOriginalSetupMask |=
            NDS_SCVSBATTLE_SETUP_DEFAULT_CAMERA_READY;
    }
    if (gNdsSCVSBattleCompatManagerMask != 0u)
    {
        gNdsSCVSBattleOriginalSetupMask |=
            NDS_SCVSBATTLE_SETUP_MANAGER_STUBS_READY;
    }
    if (gNdsSCVSBattleOriginalFighterGObjCount != 0u)
    {
        gNdsSCVSBattleOriginalSetupMask |=
            NDS_SCVSBATTLE_SETUP_FIGHTER_DESCS_READY;
    }
    if (gNdsSCVSBattleCompatInterfaceMask != 0u)
    {
        gNdsSCVSBattleOriginalSetupMask |=
            NDS_SCVSBATTLE_SETUP_INTERFACE_STUBS_READY;
    }
    if (gNdsSCVSBattleCompatAudioMask != 0u)
    {
        gNdsSCVSBattleOriginalSetupMask |=
            NDS_SCVSBATTLE_SETUP_AUDIO_STUBS_READY;
    }

    gNdsSCVSBattleOriginalSetupResult =
        NDS_SCVSBATTLE_ORIGINAL_SETUP_PASS;
}

/* Sudden Death is a SECOND entry into the battle scene, and until now it was the
 * only one with no port wrapper at all: the `scVSBattleStartSuddenDeath`
 * define/undef pair existed above, but nothing replaced the symbol, so the
 * decomp's own start ran bare. Every piece of DS-side battle preparation that
 * `scVSBattleStartBattle` performs was therefore skipped -- the hardware static
 * textures, the native OAM cloud textures, and the animation-cache warm cursor.
 * A Sudden Death drawn against textures the scene load already tore down is the
 * corruption the owner reported, and `ndsSCVSBattleManagerFuncUpdate` below
 * compounded it by remapping `func_start` for the battle case only.
 *
 * The three prepares are safe to repeat: the texture prepare early-returns while
 * `sNdsRendererBattleStaticTexturePrepared` holds (and
 * `ndsRendererHardwareDiscardTextureCache` clears it when the cache is actually
 * dropped, counting a violation if it was still armed), the cloud prepare
 * early-returns once its texture names are non-zero, and the anim-cache preload
 * only rewinds a cursor. So this is the same call sequence, not a second one.
 *
 * R2-07 E2 CORRECTION: "the same call sequence" was true of the calls and false
 * of their effect, and that gap is the second-entry corruption. The cloud
 * prepare's early return is exactly the problem -- those three atlas textures
 * are the only ones that survive `ndsRendererHardwareDiscardTextureCache`, so
 * the static prepare below frees and re-uploads its 24 pinned textures AROUND
 * atlas blocks that entry one placed after them. libnds allocates texture VRAM
 * inside glTexImage2D, so the same bytes in a different order leave the dynamic
 * stage textures unable to fit: entry one's texture-reject mask is 0, entry
 * two's is 0x1000 (TEXIMAGE), which fails PrepareRun for run 42 and rejects the
 * entire native stage owner. The stage then draws from whatever the fallback
 * has, which is what looked like corrupt geometry.
 *
 * R2-07 E3/E4 CLOSED it one level down: releasing the atlases only reproduces
 * entry one's allocation ORDER, and reproducing a layout is not owning one. The
 * scene now resets the texture allocator itself
 * (`ndsBattlePrepareSceneTextures` above), so this entry and every other start
 * from an empty pool. */
void scVSBattleStartSuddenDeath(void)
{
    ndsRendererNativeBeginKirbyHatMatch();
    ndsBaseSCVSBattleStartSuddenDeath();
    gNdsSCVSBattleSuddenDeathPrepareCount++;
}

static void ndsSCVSBattleEntryRetireStep(void)
{
    switch (sNdsSCVSBattleEntryRetire)
    {
    case nNdsEntryRetireWait:
        /* The shadow's 256 bytes and the hits' two common sheets, 6 KB, a sheet
         * a tick: there is room for them once bank C is a texture slot, from the
         * battle's first frame. (What finds none is asked for again when it is
         * drawn.) */
        ndsRendererAdapterPrepareShadows();
        if ((sNdsSCVSBattleEntryRetireNext < NDS_EFFECT_SHEET_FIRE) &&
            (ndsRendererHardwarePrepareEffectSheet(
                 sNdsSCVSBattleEntryRetireNext) != FALSE))
        {
            sNdsSCVSBattleEntryRetireNext++;
            return;
        }
        /* Then those of Remix's own effects, if a fighter here makes them. */
        if ((sNdsSCVSBattleEntryRetireNext >= NDS_EFFECT_SHEET_FIRE) &&
            (sNdsSCVSBattleEntryRetireNext <
             (NDS_EFFECT_SHEET_FIRE + NDS_P4_EFFECT_SHEETS)))
        {
            (void)ndsRendererHardwarePrepareP4EffectSheet(
                sNdsSCVSBattleEntryRetireNext - NDS_EFFECT_SHEET_FIRE);
            sNdsSCVSBattleEntryRetireNext++;
            return;
        }
        /* An entry effect already playing at GO keeps drawing for a few frames
         * (Samus's three on Jungle/Zebes/Hyrule/Dream Land found its textures
         * gone, 2026-09-30), so the retirement waits for four ticks' presented
         * frames in which no startup-texture root drew. */
        if ((gSCManagerBattleState->game_status != nSCBattleGameStatusGo) ||
            ((ndsRendererEntryEffectStartupIdleFrames() *
              gNdsBattleFrameTicks) < 4u))
        {
            return;
        }
        {
            /* Sector Z's fly-by draws Fox's entry Arwing list all match long
             * (grsector.c loads FoxSpecial3 for it), so there its textures are
             * not a startup lifetime. */
            extern volatile u32 gNdsEntryEffectKeepFoxArwingTextures;

            gNdsEntryEffectKeepFoxArwingTextures =
                (gSCManagerBattleState->gkind == nGRKindSector) ? 1u : 0u;
        }
        sNdsSCVSBattleEntryRetire = nNdsEntryRetireRelease;
        sNdsSCVSBattleEntryRetireNext = 0u;
        /* fall through */
    case nNdsEntryRetireRelease:
        sNdsSCVSBattleEntryRetireNext =
            ndsRendererHardwareReleaseEntryStartupTextures(
                sNdsSCVSBattleEntryRetireNext, NDS_ENTRY_RETIRE_NAMES_A_TICK);
        if (sNdsSCVSBattleEntryRetireNext == 0u)
        {
            sNdsSCVSBattleEntryRetire = nNdsEntryRetireGameplay;
        }
        return;
    case nNdsEntryRetireGameplay:
        /* Gameplay entry images the scene start had no room for (28 in a
         * four-content match on Dream Land) take the released names' room
         * first; none of them can draw before GO. */
        sNdsSCVSBattleEntryRetireNext =
            ndsRendererHardwarePrepareEntryEffectGameplayTextures(
                sNdsSCVSBattleEntryRetireNext, NDS_ENTRY_RETIRE_IMAGES_A_TICK);
        if (sNdsSCVSBattleEntryRetireNext == 0u)
        {
            sNdsSCVSBattleEntryRetire = nNdsEntryRetireDust;
        }
        return;
    case nNdsEntryRetireDust:
        /* The flying-dust planes are 25 resident 1 KB bands, prepared at
         * scene start after every larger owner. On Dream Land the pinned
         * static corpus leaves room for nine (lab gate q48: 9 prepared, 1
         * refused), and a dust frame whose bands are missing fails its
         * preflight -- a recorded native failure, the dust not drawn (27 in
         * a Poke Ball lab match). The startup names just released make room:
         * the prepare keeps the bands it holds and fills only the missing
         * ones, one a tick, within a second of GO. A band that finds no room
         * ends the attempt, as it does at scene start. */
        {
            extern volatile u32 gNdsDamageFlyMDustTexturePrepareFailCount;
            const u32 failed = gNdsDamageFlyMDustTexturePrepareFailCount;

            if ((ndsRendererHardwarePrepareDamageFlyMDustTextures(1u) != FALSE) ||
                (failed != gNdsDamageFlyMDustTexturePrepareFailCount))
            {
                sNdsSCVSBattleEntryRetire = nNdsEntryRetireDone;
            }
        }
        return;
    default:
        return;
    }
}

void ndsFtPartsTellRenderer(void);

void scVSBattleFuncUpdate(void)
{
    /* A fighter's body is posed when something looks at it, or here; a cue
     * starts when the frame's work is done. */
    ndsFtPoseTickBegin();
    ndsAudioFgmTickBegin();
    ndsBaseSCVSBattleFuncUpdate();
    ndsAudioFgmTickEnd();
    ndsFtPoseTickEnd();
    ndsFtPartsTellRenderer();

    /* VSBattle cannot request the fighter-specific match-entry props again
     * after the source transitions to GO; stock loss uses the separate rebirth
     * halo owner.  Retire only the generator-proved startup-only texture names
     * here so their direct GL allocations stop competing with gameplay items.
     * This stays VSBattle-local on purpose: 1P can introduce a new fighter
     * later in the same scene and therefore has a different lifetime. */
    if ((sNdsSCVSBattleEntryRetire != nNdsEntryRetireDone) &&
        (gSCManagerBattleState != NULL))
    {
        ndsSCVSBattleEntryRetireStep();
    }
    /* The contents' entry roots retire the same way, by their own draws: an
     * entry effect still flying at GO keeps its corners until it has not
     * drawn for four ticks' frames; then they are the battle's allocation
     * space (ndsRendererEntryP4RetireEntries). */
    if ((sNdsSCVSBattleEntryRootsRetired == FALSE) &&
        (ndsRendererEntryP4RetireEntries != NULL) &&
        (ndsRendererEntryP4EntryIdleFrames != NULL) &&
        (gSCManagerBattleState != NULL) &&
        (gSCManagerBattleState->game_status == nSCBattleGameStatusGo) &&
        ((ndsRendererEntryP4EntryIdleFrames() * gNdsBattleFrameTicks) >= 4u))
    {
        ndsRendererEntryP4RetireEntries(NULL);
        sNdsSCVSBattleEntryRootsRetired = TRUE;
    }

    /* Normally exhausted by the pre-BGM barrier. Keep the bounded step here as
     * fail-open recovery if a future larger preload exceeds the barrier bound. */
    ndsAnimCachePreloadStep();

    if (ndsFighterMarioFoxNaturalMotionUpdateEnabled() != FALSE)
    {
        gNdsFighterNaturalMotionBaseVSBattleUpdateCount++;
        ndsFighterMarioFoxNaturalMotionRunVSBattleUpdate();
    }
}

/* 81,904 RESERVED BYTES THIS PORT WILL NEVER WRITE.
 *
 * This is NOT the shield-freeze fix -- that is the missing
 * syTaskmanResetGraphicsHeap in taskman_seam.c, which has the derivation. This
 * is the waste the same investigation walked into on the way there, and it is
 * worth taking on its own.
 *
 * Measured at the freeze, twice:
 *
 *   DLBUF0   len=61,440  used=16
 *   DLBUF1   len=20,480  used=0
 *   DLBUF2/3 len=0
 *
 * dSCVSBattleTaskmanSetup is the N64's budget, and those two buffers are sized
 * for the RSP/RDP display-list pipeline that the DS hardware renderer replaced.
 * Sixteen bytes of 81,920 are ever written -- the gSPEndDisplayList the reset
 * path puts in each. DL buffer 0 keeps 16,384 (a thousand times its observed
 * use), DL buffer 1 keeps 4,096, the graphics heap stays at the source's own
 * 0xD000, and the remaining 61,440 bytes go back to gSYTaskmanGeneralHeap --
 * which lifts the free-space low-water (24,404 on 2026-08-02) clear of the
 * 25,600 threshold ifCommonSetMaxNumGObj latches the GObj cap at, and buys back
 * the arena margin that has been the stated blocker on the crowd actor and the
 * shield rim.
 *
 * Do NOT reduce a DL buffer to zero. syTaskmanCheckBufferLengths tests
 * `start + length < head` for all four and the reset writes into each, so a
 * zero-length buffer hangs at the OTHER `while (TRUE);` on decomp taskman.c:338
 * instead -- the same freeze wearing a different backtrace.
 *
 * P2-3r13 TOOK 30,720 MORE OF THE SAME BYTES, and it is the same measurement
 * being spent twice rather than a new guess. The observed use is still 16 bytes
 * in buffer 0 and 0 in buffer 1: the fighter draw redirects gSYTaskmanDLHeads
 * into its own contract scratch, and the stage/effect paths go through the
 * hardware adapter, so nothing on this port emits a real command stream into
 * these buffers. 2048 Gfx was "a thousand times its observed use" and 512 Gfx
 * is still 256 times it -- both allocated per context, so the two together
 * return 30,720 B to a scene arena that now has to seat four distinct fighter
 * kinds. The reason to keep any length at all is the buffer-length check
 * above, not a byte the renderer needs.
 *
 * P2-2 startup, 2026-09-10: the four-fighter scene reached the second player
 * tag with one 108-byte SObj live and only 88 bytes left. Pre-seeding all four
 * tag SObjs is preferable to four late allocator races, but the 432-byte pool
 * has to exist before scene startup; without a real rebate it merely moves the
 * same OOM earlier. DL buffer 1 still measures zero live commands, so halve its
 * retained 128-Gfx reserve. With two taskman contexts that returns 1,024 bytes,
 * funding the 432-byte SObj pool selected by the import overlay and leaving
 * 592 bytes of additional arena capacity before alignment.
 *
 * The rebuilt argmax then got past the tag pool but still exhausted the same
 * arena while constructing the fourth fighter: first a 72-byte XObj allocation
 * with 24 bytes free, then (after a 4 KiB rebate) a 3,072-byte pose allocation
 * with 788 bytes free. There is no reason to preserve hundreds of unwritten Gfx
 * entries while source-owned fighter state cannot be created. The current
 * frame-0 path reaches the timer digits before exhausting the arena. Keep
 * 16 Gfx (128 B, 8x the measured DL0 peak) and 4 Gfx (32 B) respectively.
 * Both stay nonzero, the taskman's bounds checker remains authoritative, and
 * the two task contexts return another 320 bytes to the scene arena. */
#define NDS_VSBATTLE_DL_BUFFER0_BYTES (sizeof(Gfx) * 16u)
#define NDS_VSBATTLE_DL_BUFFER1_BYTES (sizeof(Gfx) * 4u)
/* MEASURED BY P2-3r13, THEN BOUNDED AND CUT BY P2-3f9: 0xD000 -> 0x2000, which
 * returns 2 x 45,056 = 90,112 B of scene arena.
 *
 * P2-3r13 instrumented this reservation instead of trimming it blind, and read
 * a per-FRAME peak of **96 B of 53,248, overflow 0, over a whole VS match**
 * (gNdsTaskmanGraphicsHeapHighWater / ...Capacity / ...OverflowCount,
 * src/port/diagnostics.c, sampled at the frame reset AND at every point the
 * fighter draw rolls its own consumption back). It declined to cut on that
 * number alone -- correctly, because one match's sample is not a bound and
 * three writers were not in it. P2-3f9 needed the bytes, so it bounded the
 * writers from the SOURCE rather than sampling harder:
 *
 *   afterimage vertices (ftdisplaymain.c:457-581) -- `FTAfterImage desc[3]`
 *     (ft/fighter.h), so `drawstatus` is at most 3. Each of the 3 segments
 *     writes 2 Vtx; each of the 2 joins writes 2 more per interpolation step,
 *     and the step count is `angle_diff / 30 degrees` + 1, at most 7 for the
 *     180-degree worst case, i.e. 6 steps. Worst case 3*2 + 2*12 = 30 Vtx =
 *     **480 B**, and the fighter draw restores the heap pointer around itself
 *     so four fighters do not stack (worst case even if they did: 1,920 B).
 *   the fighter light (ftdisplaylights.c:19-26) -- one Light, 16 B, inside the
 *     same rollback bracket.
 *   debug hurtbox matrices (ftdisplaymain.c:985/991) -- two 64 B matrices
 *     per damage collision, at most 11 pairs = 1,408 B per fighter. The same
 *     per-fighter rollback prevents four fighters from accumulating this.
 *   the adapter's per-DObj material branch table
 *     (reloc_backend_renderer_dl.c) -- (mobj_count + branch_commands) * 8 B,
 *     and it is the only unbounded one. It already REFUSES rather than
 *     overruns, so its failure mode is a missing material branch, not
 *     corruption; P2-3f9 made that refusal countable
 *     (gNdsTaskmanGraphicsHeapNoRoomCount) so an undersized heap is loud
 *     instead of merely visible.
 *
 * The 2026-09-06 real-items four-CPU window measured 56 B, overflow/no-room 0.
 * P2-2's 2026-09-10 argmax now reaches all four fighter constructions and the
 * timer interface. Keep 0x600 per context: 1,536 B remains above the 1,408 B
 * debug-hurtbox bound and 480 B afterimage bound, while returning another
 * 1,024 B to the source object arena. The material-branch path remains guarded
 * by gNdsTaskmanGraphicsHeapNoRoomCount. Future content must keep both guards
 * zero. */
#define NDS_VSBATTLE_GRAPHICS_ARENA_BYTES 0x600u

/* 45,056 MORE RESERVED BYTES OF THE SAME CLASS, returned 2026-08-20: the RDP
 * OUTPUT BUFFER. The source sizes it 0xC000 (decomp scvsbattle.c:41) for the
 * N64 RDP's span-output capture, and nothing on the DS writes or reads one
 * byte of it -- the buffer's only CPU appearances are pointer pass-through
 * (decomp scheduler.c:790/:918) and an osInvalDCache of the separate 8-byte
 * sSYSchedulerRdpCache variable. The hardware-triangle renderer replaced that
 * pipeline exactly as it replaced the DL buffers above; this is the one field
 * the 2026-08-02 rebate missed.
 *
 * The bytes became owed the day P2-2 restored the source battle capacities
 * (particle pools 112/80 and EFFECT_ALLOC_NUM 38: +18,456 general-heap bytes
 * at efParticleInitAll/efManagerInitEffects). Measured on the first battle
 * entry of the shell loop: general-heap free 21,508, under the 25,600 margin
 * ifCommonSetMaxNumGObj latches at, so the latch capped the GObj pool at 46
 * before the countdown interface existed; ifCommonCountdownMakeInterface then
 * took NULL from gcMakeGObjSPAfter and the pristine decomp body stored
 * through it (decomp ifcommon.c:2222, LOOPABORT n=9).
 *
 * P2-2, 2026-09-10: source taskman inspection closes the remaining minimum-size
 * question. syTaskmanLoadScene promotes ONLY a literal zero to 0x1000, then
 * allocates the requested bytes at 16-byte alignment. syTaskmanSetRdpOutputBuffer
 * accepts every nonzero size for kind 2 and creates an RDP task only for kind 1.
 * Keep one aligned 16-byte block so the source's nonzero contract remains
 * explicit and return another 240 bytes to the battle general heap. */
#define NDS_VSBATTLE_RDP_OUTPUT_BYTES 0x10u

/* Engagement proof: the re-budget must be visible without a debugger, because
 * "the setup struct says X" and "the scene was built with X" have already
 * differed once in this campaign. */
volatile u32 gNdsSCVSBattleRebudgetCount;
volatile u32 gNdsSCVSBattleRebudgetGraphicsBytes;
volatile u32 gNdsSCVSBattleRebudgetRdpOutputBytes;

/* THE DS BATTLE BUDGET, exported (P2-6, 2026-09-05). The four sizes above
 * are the DS re-budget of an N64 battle scene's display-list, graphics-heap
 * and RDP-output reservations, and they are a property of the port's
 * renderer, not of the VS scene: the 1P ladder fight (sc1pgame.c:595-621
 * declares the same N64 sizes -- 7680 and 2560 Gfx, 0xD000, 0xC000), the
 * bonus boards and Training carry the identical numbers and run through the
 * same battle runner, so their bridges apply this to their own setup before
 * scManagerFuncUpdate. */
s32 ndsBattleSetupIsRebudgeted(const SYTaskmanSetup *setup)
{
    return (setup->scene_setup.dl_buffer0_size ==
            NDS_VSBATTLE_DL_BUFFER0_BYTES) ? TRUE : FALSE;
}

void ndsBattleRebudgetSceneSetup(SYTaskmanSetup *setup)
{
    setup->scene_setup.dl_buffer0_size = NDS_VSBATTLE_DL_BUFFER0_BYTES;
    setup->scene_setup.dl_buffer1_size = NDS_VSBATTLE_DL_BUFFER1_BYTES;
    setup->scene_setup.graphics_arena_size =
        NDS_VSBATTLE_GRAPHICS_ARENA_BYTES;
    setup->scene_setup.rdp_output_buffer_size =
        NDS_VSBATTLE_RDP_OUTPUT_BYTES;
}

static void ndsSCVSBattleRebudgetSceneArena(void)
{
    ndsBattleRebudgetSceneSetup(&dSCVSBattleTaskmanSetup);
    gNdsSCVSBattleRebudgetCount++;
    gNdsSCVSBattleRebudgetGraphicsBytes =
        (u32)dSCVSBattleTaskmanSetup.scene_setup.graphics_arena_size;
    gNdsSCVSBattleRebudgetRdpOutputBytes =
        (u32)dSCVSBattleTaskmanSetup.scene_setup.rdp_output_buffer_size;
}

void scVSBattleStartScene(void)
{
    /* Native menu scenes hide the retained MODE_5_3D BG0 when they own no 3D
     * content. VSBattle owns the geometry engine again from this boundary on,
     * so reclaim the layer before either taskman entry path can draw. */
    ndsPlatformSet3DLayerEnabled(TRUE);
    gNdsSCVSBattleOriginalStartResult =
        NDS_SCVSBATTLE_ORIGINAL_START_PASS;

    /* Stage the bounded DS-native audio bank at the scene boundary.  The
     * original func_start immediately plays PublicExcited, before the DS
     * task loop begins, so loading from syTaskmanRunTask is too late. */
    ndsAudioAssetLoadFenced();

    /* The N64 validation overlay is not staged on DS. */
    gSCManagerBackupData.boot = 0;
    ndsSCVSBattleRebudgetSceneArena();
    /* P3: a wireless match installs its agreed seed before the source's setup
     * draws its first random number. */
    ndsNetBattleSceneStart();
    ndsBaseSCVSBattleStartScene();
    ndsRendererHardwareDiscardBattleStaticTextures();

    gNdsSCVSBattleLifecycleScenePrev = gSCManagerSceneData.scene_prev;
    gNdsSCVSBattleLifecycleSceneCurr = gSCManagerSceneData.scene_curr;
    gNdsSCVSBattleLifecycleIsSuddenDeath =
        (u32)gSCManagerSceneData.is_suddendeath;
    if ((gNdsSCVSBattleLifecycleTaskmanExitCount != 0u) &&
        (gNdsSCVSBattleLifecycleTaskmanStatus ==
            nSYTaskmanStatusLoadScene) &&
        (gNdsSCVSBattleLifecycleTimeRemain == 0u) &&
        (gSCManagerSceneData.scene_prev == nSCKindVSBattle) &&
        (gSCManagerSceneData.scene_curr == nSCKindVSResults))
    {
        gNdsSCVSBattleLifecycleResult =
            NDS_SCVSBATTLE_LIFECYCLE_PASS;
    }
}
