#include <ef/effect.h>
#include <ft/fighter.h>
#include <ft/ftdata_file_slots.h>
#include <sc/scene.h>
#include <nds/nds_startup.h>
#include <sys/taskman.h>
#if NDS_1P_GAME
#include <ft/ftchar/ftboss/ftboss.h>
#endif
#include <nds/nds_cold.h>
#include <nds/nds_p4.h>
#include <nds/nds_reloc_assets.h>

#ifndef DObjGetStruct
#define DObjGetStruct(gobj) ((DObj *)((gobj)->obj))
#endif

/* ENTRY WITNESSES. Two questions this file could not answer on 2026-09-21.
 *
 * 1. THE MASTER-BALL RAYS ARE MADE HERE AND REFUSE SILENTLY.
 *    efManagerMBallRaysMakeEffect returns NULL and nothing records it: the
 *    desc has no EFFECT_FLAG_USERDATA, so it takes no EFStruct, but
 *    efManagerMakeEffect still needs a GObj from gcMakeGObjSPAfter, and the
 *    ifCommonSetMaxNumGObj latch caps that pool the moment the arena drops
 *    under 25,600. "The rays did not draw" and "the rays were never built"
 *    are different defects with the same appearance, and the renderer's
 *    gNdsMBallRaysCandidateCount only answers the first. Request minus Null
 *    is what the renderer should then see.
 *
 * 2. A FIGHTER THAT NEVER LEAVES APPEAR IS FROZEN AND UNHITTABLE.
 *    ftCommonAppearInitStatusVars sets is_ghost, and Appear reads no input, so
 *    a fighter stuck here looks exactly like the owner's "opponent is frozen
 *    and cannot be hit". The only exit is anim_frame <= 0 below, which needs
 *    the Appear figatree to have actually force-loaded; lbRelocGetForceExternHeapFile
 *    hands the raw heap back on failure (reloc_backend_assets.c:15261) and
 *    ftMainSetStatus keeps the stale pointer, so the failure is silent.
 *
 *    EVENT-LOCAL, NOT CUMULATIVE. One record, armed once, describing the FIRST
 *    fighter to overrun Appear -- a running total cannot name a boundary. Read
 *    gNdsFTCommonAppearOverrunFighter for the kind and
 *    gNdsRelocForceFighterAnim{Resolve,Fallback}Count for whether that
 *    fighter's animation resolved. */
volatile u32 gNdsEntryMBallRaysRequestCount __attribute__((used));
volatile u32 gNdsEntryMBallRaysNullCount __attribute__((used));
/* Arena free at the instant the Poke Ball is constructed, and the delta that
 * construction cost. gcGetDObjSetNextAlloc grows the DObj pool out of
 * gSYTaskmanGeneralHeap and never gives it back, so this is what the ball
 * permanently charges every later entry in the same match. */
volatile u32 gNdsEntryMBallThrownArenaBefore __attribute__((used));
volatile u32 gNdsEntryMBallThrownArenaCost __attribute__((used));
/* First Appear overrun only. 0 = never fired. */
volatile u32 gNdsFTCommonAppearOverrunFighter __attribute__((used));
volatile u32 gNdsFTCommonAppearOverrunUpdates __attribute__((used));
volatile u32 gNdsFTCommonAppearOverrunAnimFrame __attribute__((used));
volatile u32 gNdsFTCommonAppearOverrunAnimFallback __attribute__((used));
volatile u32 gNdsFTCommonAppearOverrunArena __attribute__((used));

/* Well past the longest source Appear animation and past
 * NDS_FTCOMMON_ENTRY_WAIT, so a slow entry cannot trip it. */
#define NDS_FTCOMMON_APPEAR_OVERRUN_UPDATES 240u

static u32 sNdsFTCommonAppearPostGoUpdates;

static u32 ndsFTCommonEntryArenaFree(void)
{
    uintptr_t end = (uintptr_t)gSYTaskmanGeneralHeap.end;
    uintptr_t ptr = (uintptr_t)gSYTaskmanGeneralHeap.ptr;

    return (end >= ptr) ? (u32)(end - ptr) : 0u;
}

/* BattleShip ftcommon.h:20. The broad decomp header is intentionally not part
 * of the port ABI mirror, so keep the one source constant this bounded import
 * needs beside the code that consumes it. */
#define NDS_FTCOMMON_ENTRY_WAIT 120

GObj *efManagerMarioEntryDokanMakeEffect(Vec3f *pos, s32 fkind);
extern EFDesc dEFManagerMarioEntryDokanEffectDesc;
GObj *efManagerFoxEntryArwingMakeEffect(Vec3f *pos, s32 lr);
GObj *efManagerDonkeyEntryTaruMakeEffect(Vec3f *pos);
GObj *efManagerSamusEntryPointMakeEffect(Vec3f *pos);
#if NDS_LINK
GObj *efManagerLinkEntryWaveMakeEffect(Vec3f *pos);
GObj *efManagerLinkEntryBeamMakeEffect(Vec3f *pos);
#endif
/* Both halves of the source's one fkind test (ftcommonentry.c:97) need this,
 * and the update below already calls it under `#if NDS_PURIN`. The
 * declaration was Pikachu-only, so a Purin-without-Pikachu roster -- a legal
 * combination, the two flags default independently -- reached the call with no
 * prototype (2026-09-21, P03 sibling audit). The rays are EFCommonEffects3,
 * always resident, and are a SEPARATE source trigger from the thrown ball
 * below: the ball is made once at SetStatus, the rays when the Appear script
 * raises flag1 at update 40. Neither proves the other. */
GObj *efManagerMBallRaysMakeEffect(Vec3f *pos);
/* The thrown Poke Ball, through the efmanager seam's checked wrapper.
 *
 * Not efManagerMBallThrownMakeEffect directly: its first act dereferences
 * gITManagerCommonData through lbRelocGetFileData, and the port may legally
 * have no such file -- itManagerSetupItems refuses the load when it cannot be
 * sized or will not fit the general heap. Restoring the omitted call raw
 * turned a missing effect into a data abort on the first Pikachu entry
 * (2026-09-21). The wrapper owns that residency test because the offset
 * symbols it has to resolve are file-static to that translation unit.
 *
 * THE DEPENDENCY IS DECLARED, NOT SILENTLY DROPPED. The ball's geometry,
 * constructor and native owner all live behind NDS_ITEM_CORE: the DObjDesc
 * is ITCommonObject+0x9430 (the ITEM Poke Ball's own descriptor -- see the
 * renderer note beside NDS_NATIVE_ITEM_MBALL_LIVE_ROOT), the file is loaded by
 * battleship_item_link_core.c, and ndsRendererSubmitNativeItemMBall is compiled
 * under the same flag. The Makefile already makes that dependency explicit --
 * `NDS_ITEM_CORE = $(if $(filter 1,... $(NDS_PIKACHU) $(NDS_PURIN)
 * ...),1,0)` (Makefile:888) -- so a Pikachu/Purin build cannot legally have the
 * core off. Assert it here instead of wrapping the call in `#if
 * NDS_ITEM_CORE`: that guard silently produced an entry with no ball, which
 * is the defect this row exists to fix. If a future configuration really wants
 * Pikachu without item gameplay it must add ITCommonData/ITCommonObject and
 * this one constructor to that configuration, not delete the effect.
 *
 * `#if !NDS_ITEM_CORE` rather than `_Static_assert`, because an UNDEFINED
 * macro must fail too: in `#if` it evaluates to 0 and trips this; in a
 * `_Static_assert` it would be an unknown identifier and a confusing error. */
GObj *ndsEFManagerMBallThrownMakeEffectChecked(Vec3f *pos, s32 lr);

/* WHAT THE BALL CHARGES THE REST OF THE ENTRY.
 *
 * Pikachu and Jigglypuff are the only fighters whose entry constructs an item
 * effect, and the entry-focus thread (battleship_ifcommon.c:364) calls
 * ftCommonAppearSetStatus for one fighter at a time -- so whatever this costs
 * is already spent when the NEXT fighter's entry runs. The EFStruct comes from
 * a pre-allocated pool and the GObj from the capped GObj pool, but the DObj,
 * MObj and AObj trees grow out of gSYTaskmanGeneralHeap and are never given
 * back (objman.c:692), so a permanent arena charge is the one cost that can
 * outlive this call. Measure it rather than argue about it. */
static void ndsFTCommonEntryMakeMBallThrown(FTStruct *fp)
{
    u32 before = ndsFTCommonEntryArenaFree();
    u32 after;

    gNdsEntryMBallThrownArenaBefore = before;
    (void)ndsEFManagerMBallThrownMakeEffectChecked(
        &fp->entry_pos, fp->status_vars.common.entry.lr);
    after = ndsFTCommonEntryArenaFree();
    gNdsEntryMBallThrownArenaCost = (before >= after) ? (before - after) : 0u;
}
GObj *efManagerYoshiEntryEggMakeEffect(Vec3f *pos);
GObj *efManagerKirbyEntryStarMakeEffect(Vec3f *pos, s32 lr);
#if NDS_CAPTAIN
/* Already compiled in battleship_efmanager.o and dropped by --gc-sections for
 * want of a caller; it links the moment Falcon's branch below calls it. */
GObj *efManagerCaptainEntryCarMakeEffect(Vec3f *pos, s32 lr);
void ftCaptainAppearEndSetStatus(GObj *fighter_gobj);
#endif
void ndsEFManagerRetryDeferredDescs(void);

/* The pipe's desc is shared by Mario, Luigi and Metal Mario, and
 * efManagerMarioEntryDokanMakeEffect (efmanager.c:5669-5683) points it at the
 * entering fighter's Special2 slot itself -- for Mario and Luigi only, and only
 * AFTER the port's deferred-desc retry above has run against whichever slot the
 * previous pipe named. After the Mario Bros stage that was Luigi's slot from a
 * freed scene: the desc deferred at effect init, the retry could not map it,
 * and the next pipe (a Mario ally on Giant DK's stage, walk cwalk44; Metal
 * Mario, cwalk43) was a bare GObj whose NULL DObj the maker wrote through.
 * Name the entering fighter's slot first, then retry. */
static void ndsFTCommonEntryDokanPrepare(s32 fkind)
{
#if NDS_LUIGI
    if (fkind == nFTKindLuigi)
    {
        dEFManagerMarioEntryDokanEffectDesc.file_head = &gFTDataLuigiSpecial2;
    }
    else
#endif
#if NDS_MMARIO
    if (fkind == nFTKindMMario)
    {
        dEFManagerMarioEntryDokanEffectDesc.file_head = &gFTDataMMarioSpecial2;
    }
    else
#endif
    {
        dEFManagerMarioEntryDokanEffectDesc.file_head = &gFTMarioFileSpecial2;
    }
    ndsEFManagerRetryDeferredDescs();
}

/* NDS_PARTIAL_IMPORT: decomp/BattleShip-main/decomp/src/ft/ftcommon/ftcommonentry.c
 *
 * A partial import. Importing the TU whole would
 * make every unlanded fighter's Appear status enums (nFTSamus*, nFTLink*,
 * nFTYoshi*, nFTKirby*, nFTPikachu*, nFTPurin*, nFTNess*, nFTBoss*) and nine
 * entry-effect makers link requirements of a build that has none of them, and
 * would index status tables that are 16-entry stubs. Landed kinds carry their
 * exact source branch; every new production fighter adds its branch HERE as it
 * lands, at the same time as its status table and assets.
 *
 * P2-2 normal-match entry parity.
 *
 * The full decomp ftcommonentry.c contains the entry status IDs and helpers for
 * every fighter in SSB64. P2-2 deliberately ships only Mario and Fox fighter
 * data, so pulling the whole TU into the DS ABI mirror would make unsupported
 * Donkey/Samus/Link/... status enums and character entry routines link
 * requirements of a Mario/Fox-only build. The functions below are the source
 * bodies for the common path, narrowed only where the source switches on fkind:
 * Mario and Fox keep their exact status IDs/effects; an unexpected kind falls
 * back to EntryNull instead of fabricating an unsupported character sequence.
 * When P2-3 brings another fighter live, its source branch belongs here at the
 * same time as its status table/assets.
 *
 * Source authority: decomp/src/ft/ftcommon/ftcommonentry.c:49-268. */

void ftCommonEntrySetStatus(GObj *fighter_gobj)
{
    FTStruct *fp = ftGetStruct(fighter_gobj);

    ftMainSetStatus(fighter_gobj, nFTCommonStatusEntry, 0.0F, 1.0F,
                    FTSTATUS_PRESERVE_NONE);

    fp->is_invisible = TRUE;
    fp->is_shadow_hide = TRUE;
    fp->is_ghost = TRUE;
    fp->is_playertag_hide = TRUE;
}

void ftCommonEntryNullProcUpdate(GObj *fighter_gobj)
{
    FTStruct *fp = ftGetStruct(fighter_gobj);

    if (fp->status_vars.common.entry.entry_wait != 0)
    {
        fp->status_vars.common.entry.entry_wait--;

        if (fp->status_vars.common.entry.entry_wait == 0)
        {
#if NDS_1P_GAME
            /* BattleShip ftcommonentry.c:72-75: Master Hand leaves the entry
             * for his own Wait, whose AI picks every attack. Taking the common
             * Wait below left him standing in a status he has no motion for,
             * the whole fight (owner 10-01: "master hand doing no
             * animations"). */
            if (fp->fkind == nFTKindBoss)
            {
                ftBossWaitSetStatus(fighter_gobj);
                return;
            }
#endif
            fp->lr = fp->status_vars.common.entry.lr;
            DObjGetStruct(fighter_gobj)->translate.vec.f = fp->entry_pos;
            fp->coll_data.floor_line_id =
                fp->status_vars.common.entry.floor_line_id;
            ftCommonWaitSetStatus(fighter_gobj);
        }
    }
}

static void ndsFTCommonAppearUpdateEffectsNoMBall(GObj *fighter_gobj)
{
    FTStruct *fp = ftGetStruct(fighter_gobj);

    if (fp->motion_vars.flags.flag1 != 0)
    {
        /* The source's one fkind test (ftcommonentry.c:97): Pikachu's Appear
         * script raises flag1 when the Master Ball opens, and the rays are an
         * EFCommonEffects3 desc this build resolves for him. */
        if (fp->fkind == nFTKindPikachu)
        {
            NDS_DIAG(gNdsEntryMBallRaysRequestCount++);
            if (efManagerMBallRaysMakeEffect(&fp->entry_pos) == NULL)
            {
                NDS_DIAG(gNdsEntryMBallRaysNullCount++);
            }
        }
        /* ftcommonentry.c:97's other half: Purin's Appear script raises the
         * same flag when her Master Ball opens. */
        if (fp->fkind == nFTKindPurin)
        {
            NDS_DIAG(gNdsEntryMBallRaysRequestCount++);
            if (efManagerMBallRaysMakeEffect(&fp->entry_pos) == NULL)
            {
                NDS_DIAG(gNdsEntryMBallRaysNullCount++);
            }
        }
        /* Source ftCommonAppearUpdateEffects (ftcommonentry.c:91) with its one
         * fkind test resolved: only Pikachu/Purin and their polygon variants
         * spawn Master-Ball rays for flag1, so every landed kind -- Mario, Fox,
         * Luigi, Donkey, Captain -- takes this arm and only consumes it. The
         * name said MarioFox until P2-3f5; it was never Mario/Fox-specific.
         * Samus also takes this exact consume-only arm. */
        fp->motion_vars.flags.flag1 = 0;
    }
    if (fp->motion_vars.flags.flag2 != 0)
    {
        fp->motion_vars.flags.flag2 = 0;
        fp->is_shadow_hide = FALSE;
    }
}

void ftCommonAppearProcUpdate(GObj *fighter_gobj)
{
    FTStruct *fp = ftGetStruct(fighter_gobj);

    ndsFTCommonAppearUpdateEffectsNoMBall(fighter_gobj);

    /* THE FIRST FIGHTER THAT DOES NOT LEAVE APPEAR, NAMED ONCE.
     *
     * The exit below is the only one, and it needs a live Appear animation.
     * If that figatree force-load fell back, anim_frame never reaches 0, the
     * fighter keeps is_ghost from ftCommonAppearInitStatusVars, and the match
     * shows a frozen opponent nothing can hit while sudden death -- which uses
     * ftCommonEntryNullProcUpdate's plain entry_wait countdown and needs no
     * animation -- behaves normally. That asymmetry is the whole signature.
     *
     * Event-local: the record latches on the first overrun and is never
     * rewritten, so it names a boundary rather than accumulating. Costs one
     * compare per Appear update on the non-overrun path. */
    if (gNdsFTCommonAppearOverrunFighter == 0u)
    {
        /* Counts Appear updates that happen AFTER the match has started. A
         * healthy entry runs every Appear to completion before GO, so this
         * stays at zero; the threshold only exists so an ordinary one- or
         * two-frame overlap at the GO boundary cannot latch. The counter is
         * this file's own -- nothing here writes source state, and in
         * particular status_vars.common.entry.entry_wait belongs to
         * ftCommonEntryNullProcUpdate's countdown and is not touched. */
        if ((gSCManagerBattleState == NULL) ||
            (gSCManagerBattleState->game_status != nSCBattleGameStatusGo))
        {
            sNdsFTCommonAppearPostGoUpdates = 0u;
        }
        else if (sNdsFTCommonAppearPostGoUpdates <
                     NDS_FTCOMMON_APPEAR_OVERRUN_UPDATES)
        {
            sNdsFTCommonAppearPostGoUpdates++;
        }
        else
        {
            gNdsFTCommonAppearOverrunUpdates = sNdsFTCommonAppearPostGoUpdates;
            gNdsFTCommonAppearOverrunAnimFrame =
                *(const u32 *)&fighter_gobj->anim_frame;
            gNdsFTCommonAppearOverrunAnimFallback =
                gNdsRelocForceFighterAnimFallbackCount;
            gNdsFTCommonAppearOverrunArena = ndsFTCommonEntryArenaFree();
            /* Written LAST and non-zero, so a reader that sees a kind has the
             * whole record. +1 keeps kind 0 (Mario) distinguishable from
             * "never fired". */
            gNdsFTCommonAppearOverrunFighter = (u32)fp->fkind + 1u;
        }
    }

    /* Source-faithful end check. The figatree bind/play seam now publishes the
     * first live Appear frame before this callback runs (measured Mario: 1.0 on
     * its first pre-GO update), so no DS-only bind-tick guard belongs here.
     * `status_total_tics` cannot be such a guard anyway: BattleShip deliberately
     * leaves it at zero while player control is locked, which is the entire
     * pre-GO window. Gating on it therefore held Appear until GO and made the
     * fighters look frozen instead of entering their idle Wait animations. */
    if (fighter_gobj->anim_frame <= 0.0F)
    {
        fp->lr = fp->status_vars.common.entry.lr;
        DObjGetStruct(fighter_gobj)->translate.vec.f = fp->entry_pos;
        fp->coll_data.floor_line_id = fp->status_vars.common.entry.floor_line_id;
#if NDS_1P_GAME
        /* BattleShip ftcommonentry.c:125-129. */
        if (fp->fkind == nFTKindBoss)
        {
            ftBossWaitSetStatus(fighter_gobj);
            return;
        }
#endif
        ftCommonWaitSetStatus(fighter_gobj);
    }
}

void ftCommonAppearProcPhysics(GObj *fighter_gobj)
{
    FTStruct *fp = ftGetStruct(fighter_gobj);
    DObj *topn_joint = fp->joints[nFTPartsJointTopN];
    DObj *transn_joint = fp->joints[nFTPartsJointTransN];

    topn_joint->translate.vec.f.y =
        fp->entry_pos.y + transn_joint->translate.vec.f.y;

    if (fp->status_vars.common.entry.is_rotate != FALSE)
    {
        topn_joint->translate.vec.f.x =
            fp->entry_pos.x - transn_joint->translate.vec.f.x;
        topn_joint->translate.vec.f.z =
            fp->entry_pos.z - transn_joint->translate.vec.f.z;
        topn_joint->rotate.vec.f.y = F_CST_DTOR32(180.0F);
    }
    else
    {
        topn_joint->translate.vec.f.x =
            fp->entry_pos.x + transn_joint->translate.vec.f.x;
        topn_joint->translate.vec.f.z =
            fp->entry_pos.z + transn_joint->translate.vec.f.z;
    }
}

static void ndsFTCommonAppearInitStatusVars(GObj *fighter_gobj)
{
    FTStruct *fp = ftGetStruct(fighter_gobj);

    fp->is_ghost = TRUE;
    fp->camera_mode = nFTCameraModeEntry;
    fp->is_shadow_hide = TRUE;
    fp->is_playertag_hide = TRUE;
}

/* battleship_ftmain.c */
u32 ndsFTMainStatusClip(FTStruct *fp, s32 status_id);

/* The statuses of a fighter's entrance, as ftCommonAppearSetStatus and what
 * follows it take them. One missing here has its clip read when it begins. */
static NDS_COLD u32 ndsFTCommonEntranceStatuses(const FTStruct *fp, s32 *ids)
{
    const s32 left = (fp->lr == +1) ? 0 : 1;
    const NDSP4Entry *p4_entry = ndsP4Entry(fp);

    if (p4_entry != NULL)
    {
        ids[0] = p4_entry->appear_status[left];
        return 1u;
    }
    switch (fp->fkind)
    {
    case nFTKindMario:
    case nFTKindLuigi:
    case nFTKindMMario:
        ids[0] = nFTMarioStatusAppearR + left;
        return 1u;
    case nFTKindFox:
        ids[0] = nFTFoxStatusAppearR + left;
        return 1u;
    case nFTKindDonkey:
    case nFTKindGDonkey:
        ids[0] = nFTDonkeyStatusAppearR + left;
        return 1u;
    case nFTKindSamus:
        ids[0] = nFTSamusStatusAppearR + left;
        return 1u;
    case nFTKindLink:
        ids[0] = nFTLinkStatusAppearR + left;
        return 1u;
    case nFTKindYoshi:
        ids[0] = nFTYoshiStatusAppearR + left;
        return 1u;
    case nFTKindKirby:
        ids[0] = nFTKirbyStatusAppearR + left;
        return 1u;
    case nFTKindPikachu:
        ids[0] = nFTPikachuStatusAppearR + left;
        return 1u;
    case nFTKindPurin:
        ids[0] = nFTPurinStatusAppearR + left;
        return 1u;
    case nFTKindCaptain:
        ids[0] = nFTCaptainStatusAppearRStart + left;
        ids[1] = nFTCaptainStatusAppearREnd + left;
        return 2u;
    case nFTKindNess:
        ids[0] = nFTNessStatusAppearRStart + left;
        ids[1] = nFTNessStatusAppearWait;
        ids[2] = nFTNessStatusAppearREnd + left;
        return 3u;
    default:
        return 0u;
    }
}

/* The match loads: the clips each entrance would read in ticks of its own go
 * into the motion cache now, and what the first draw of its effect would learn is
 * learnt. */
NDS_COLD void ndsFTCommonPrepareEntrances(void)
{
    GObj *fighter_gobj;

    for (fighter_gobj = gGCCommonLinks[nGCCommonLinkIDFighter];
         fighter_gobj != NULL; fighter_gobj = fighter_gobj->link_next)
    {
        FTStruct *fp = ftGetStruct(fighter_gobj);
        s32 ids[3];
        u32 count;
        u32 i;

        if (fp->status_id != nFTCommonStatusEntry)
        {
            continue;           /* he stands there already */
        }
        count = ndsFTCommonEntranceStatuses(fp, ids);
        for (i = 0u; i < count; i++)
        {
            const u32 file_id = ndsFTMainStatusClip(fp, ids[i]);

            if (file_id != 0u)
            {
                ndsAnimCachePreloadClip(file_id);
            }
        }
        /* (A content's own case: ndsP4PrepareEntrance.) */
        if ((ndsP4Entry(fp) == NULL) ||
            (ndsP4Entry(fp)->effect == NDS_P4_ENTRY_PARENT))
        {
            ndsEFManagerPrepareEntry(fp->fkind);
        }
    }
}

void ftCommonAppearSetStatus(GObj *fighter_gobj)
{
    FTStruct *fp = ftGetStruct(fighter_gobj);
    s32 status_id;
    s32 entry_id;
    const NDSP4Entry *p4_entry = ndsP4Entry(fp);

    /* Effects are initialized before fighter-special files in VSBattle. The DS
     * effect resolver defers those descriptors, so retry at the same seam
     * immediately before the source entry effect is requested. */
    ndsEFManagerRetryDeferredDescs();

    entry_id = (fp->lr == +1) ? 0 : 1;
    fp->entry_pos = DObjGetStruct(fighter_gobj)->translate.vec.f;
    fp->status_vars.common.entry.is_rotate = FALSE;
    fp->status_vars.common.entry.lr = fp->lr;
    fp->lr = 0;
    fp->status_vars.common.entry.floor_line_id = fp->coll_data.floor_line_id;

    /* A P4 content takes Remix's entry rows (nds_p4.h NDSP4Entry): no
     * effect, or its parent's case below, which then runs on the parent's own
     * special files; the appear status is the content's either way. */
    if ((p4_entry != NULL) && (p4_entry->effect == NDS_P4_ENTRY_NONE))
    {
        status_id = p4_entry->appear_status[entry_id];
    }
    else if ((p4_entry != NULL) && (p4_entry->effect == NDS_P4_ENTRY_PORT))
    {
        /* Another kind's case, on the content's own files (Bowser's Clown
         * Copter in the Falcon Flyer's). */
        const NDSP4Overrides *p4_port = ndsP4Overrides(fp);

        status_id = p4_entry->appear_status[entry_id];
        if ((p4_port != NULL) && (p4_port->entry_case != NULL))
        {
            ndsP4EntryFileEnsure(fp);
            p4_port->entry_case(fp);
        }
    }
    else
    if ((fp->fkind == nFTKindMario)
#if NDS_LUIGI
        /* BattleShip ftcommonentry.c:20 and :192-196. Luigi's row of
         * `dFTCommonEntryAppearStatusIDs` IS `{ nFTMarioStatusAppearR,
         * nFTMarioStatusAppearL }` -- those are status INDICES into the
         * fighter's own special table, and Luigi's real nine-entry table
         * (`dFTLuigiSpecialStatusDescs`, live under NDS_LUIGI) carries
         * AppearR/AppearL at exactly those two indices with his own
         * `nFTLuigiMotionAppearR/L` scripts. The source's Dokan switch arm is
         * `case nFTKindMario: case nFTKindLuigi: case nFTKindMMario:` and the
         * maker itself selects the file: `efManagerMarioEntryDokanMakeEffect`
         * (efmanager.c:5669-5682) points the effect desc at
         * `gFTDataLuigiSpecial2` for Luigi and `gFTMarioFileSpecial2` for
         * Mario, which is why it takes fkind at all.
         *
         * Metal Mario shares this arm in the source and is deliberately NOT
         * added: he is P2-6 content with no status table here, so he keeps the
         * EntryNull fallback below until his row lands. */
        || (fp->fkind == nFTKindLuigi)
#endif
        )
    {
        status_id = (entry_id == 0) ? nFTMarioStatusAppearR :
                                      nFTMarioStatusAppearL;
        ndsFTCommonEntryDokanPrepare(fp->fkind);
        efManagerMarioEntryDokanMakeEffect(&fp->entry_pos, fp->fkind);
    }
    else if (fp->fkind == nFTKindFox)
    {
        /* Remix's wolfen_entry hooks: a content with its own entry files
         * flies in on its own craft. */
        const NDSP4Overrides *p4_overrides = ndsP4Overrides(fp);

        status_id = (entry_id == 0) ? nFTFoxStatusAppearR :
                                      nFTFoxStatusAppearL;
        if ((p4_overrides != NULL) && (p4_overrides->fox_entry_arwing != NULL))
        {
            p4_overrides->fox_entry_arwing(
                fp, &fp->entry_pos, fp->status_vars.common.entry.lr);
        }
        else
        efManagerFoxEntryArwingMakeEffect(
            &fp->entry_pos, fp->status_vars.common.entry.lr);
    }
#if NDS_DONKEY
    else if (fp->fkind == nFTKindDonkey)
    {
        /* BattleShip ftcommonentry.c:15,204-207. DK owns distinct Appear
         * statuses and the Special2 barrel entry; using EntryNull here leaves
         * the source's initial invisibility latched for the whole match. */
        status_id = (entry_id == 0) ? nFTDonkeyStatusAppearR :
                                      nFTDonkeyStatusAppearL;
        efManagerDonkeyEntryTaruMakeEffect(&fp->entry_pos);
    }
#endif
    else if (fp->fkind == nFTKindSamus)
    {
        /* BattleShip ftcommonentry.c:16,209-211. Samus owns her own
         * AppearR/AppearL status pair and the Special2 entry-point effect.
         * EntryNull is not source-equivalent here: it suppresses both the
         * status motion and the entry-point effect. */
        status_id = (entry_id == 0) ? nFTSamusStatusAppearR :
                                      nFTSamusStatusAppearL;
        efManagerSamusEntryPointMakeEffect(&fp->entry_pos);
    }
#if NDS_LINK
    else if (fp->fkind == nFTKindLink)
    {
        /* BattleShip ftcommonentry.c:213-215. Link owns his Appear pair and
         * spawns both the entry wave and entry beam from LinkSpecial2. */
        status_id = (entry_id == 0) ? nFTLinkStatusAppearR :
                                      nFTLinkStatusAppearL;
        efManagerLinkEntryWaveMakeEffect(&fp->entry_pos);
        efManagerLinkEntryBeamMakeEffect(&fp->entry_pos);
    }
#endif
    else if (fp->fkind == nFTKindPikachu)
    {
        /* BattleShip ftcommonentry.c:22,226-229. Pikachu owns his Appear pair
         * and the source throws a Master Ball whose descriptor draws from
         * ITCommonData.
         *
         * That file IS linked now -- gITManagerCommonData is a real resident
         * owner and the roster resolver carries dEFManagerMBallThrownEffectDesc
         * (battleship_efmanager.c) -- so the old "not linked by this ROM yet"
         * note is stale and the omission was the whole of the owner's
         * "Pokeball Spawn Intro not playing VFX" (2026-09-21). The maker had
         * no caller at all, which is why the linker had collected it.
         *
         * Pass the ENTRY facing, not fp->lr: entry setup can clear the live
         * facing field while status_vars.common.entry.lr keeps the direction
         * the source reads here, and lr picks which of the ball's two anim
         * joints the descriptor binds. The rays are a separate source trigger
         * driven by the script's flag1 above; neither proves the other.
         *
         * MATCH INTRODUCTION ONLY. ftCommonAppearSetStatus has exactly one
         * caller, the entry-focus phase in battleship_ifcommon.c; the post-KO
         * platform is ftCommonRebirth*SetStatus in battleship_ftcommon_rebirth.c
         * and spawns only efManagerRebirthHaloMakeEffect. Do not move this call
         * into that path because both are called "spawn". */
        status_id = (entry_id == 0) ? nFTPikachuStatusAppearR :
                                      nFTPikachuStatusAppearL;
        ndsFTCommonEntryMakeMBallThrown(fp);
    }
    else if (fp->fkind == nFTKindYoshi)
    {
        /* BattleShip ftcommonentry.c:19,218-220. Yoshi owns his Appear pair
         * and spawns the entry egg from YoshiSpecial2. */
        status_id = (entry_id == 0) ? nFTYoshiStatusAppearR :
                                      nFTYoshiStatusAppearL;
        efManagerYoshiEntryEggMakeEffect(&fp->entry_pos);
    }
    else if (fp->fkind == nFTKindNess)
    {
        /* BattleShip ftcommonentry.c:24. Ness is the second two-status entry ladder (AppearRStart/AppearLStart -> Wait -> End). */
        status_id = (entry_id == 0) ? nFTNessStatusAppearRStart : nFTNessStatusAppearLStart;
    }
    else if (fp->fkind == nFTKindPurin)
    {
        /* BattleShip ftcommonentry.c:23,226-229. Jigglypuff shares Pikachu's
         * Master Ball entry -- the same source case label covers both kinds --
         * so it takes the same restored call and the same entry facing. */
        status_id = (entry_id == 0) ? nFTPurinStatusAppearR : nFTPurinStatusAppearL;
        ndsFTCommonEntryMakeMBallThrown(fp);
    }
    else if (fp->fkind == nFTKindKirby)
    {
        /* BattleShip ftcommonentry.c:21,222-224. Kirby rides in on the warp star from KirbySpecial2. */
        status_id = (entry_id == 0) ? nFTKirbyStatusAppearR : nFTKirbyStatusAppearL;
        efManagerKirbyEntryStarMakeEffect(&fp->entry_pos, fp->status_vars.common.entry.lr);
    }
#if NDS_GDONKEY
    else if (fp->fkind == nFTKindGDonkey)
    {
        /* BattleShip ftcommonentry.c:15,204-207. GDonkey reuses the Donkey AppearR/AppearL pair and the Special2 barrel entry. */
        status_id = (entry_id == 0) ? nFTDonkeyStatusAppearR : nFTDonkeyStatusAppearL;
        efManagerDonkeyEntryTaruMakeEffect(&fp->entry_pos);
    }
#endif
#if NDS_MMARIO
    else if (fp->fkind == nFTKindMMario)
    {
        /* BattleShip ftcommonentry.c:26,194-197. MMario reuses the Mario AppearR/AppearL pair and the Dokan pipe entry. */
        status_id = (entry_id == 0) ? nFTMarioStatusAppearR : nFTMarioStatusAppearL;
        /* The maker names no file for Metal Mario; his own slot is named
         * here (ndsFTCommonEntryDokanPrepare) and kept through the call. */
        ndsFTCommonEntryDokanPrepare(fp->fkind);
        efManagerMarioEntryDokanMakeEffect(&fp->entry_pos, fp->fkind);
    }
#endif
#if NDS_CAPTAIN
    else if (fp->fkind == nFTKindCaptain)
    {
        /* BattleShip ftcommonentry.c:20,231-238,264-267. FALCON IS THE ONLY
         * FIGHTER WHOSE ENTRY IS A TWO-STATUS LADDER: everyone else gets one
         * Appear status, `dFTCommonEntryAppearStatusIDs` gives Falcon
         * AppearRStart/AppearLStart, and ftCaptainAppearStartProcUpdate hands
         * off to AppearREnd/AppearLEnd below.
         *
         * Two more Falcon-only things live in this function, and both are
         * about the Falcon Flyer arriving from the far side of the stage:
         * `lr == -1` sets is_rotate, which ftCommonAppearProcPhysics turns into
         * the 180-degree TopN flip, and the ftParamMoveDLLink(gobj, 1) tail
         * below moves him to a different display list until the car has passed
         * z > -1000 (ftCaptainAppearStartProcUpdate moves him back). */
        status_id = (entry_id == 0) ? nFTCaptainStatusAppearRStart :
                                      nFTCaptainStatusAppearLStart;
        if (fp->status_vars.common.entry.lr == -1)
        {
            fp->status_vars.common.entry.is_rotate = TRUE;
        }
        efManagerCaptainEntryCarMakeEffect(
            &fp->entry_pos, fp->status_vars.common.entry.lr);
    }
#endif
#if NDS_1P_GAME
    else if (fp->fkind == nFTKindBoss)
    {
        /* BattleShip ftcommonentry.c:28,240-252. Master Hand's row is
         * nFTBossStatusAppear for both facings, and his AI's target is the
         * first fighter link that is not himself. EntryNull here skipped his
         * Appear and left target_gobj unset. */
        GObj *boss_target_gobj = gGCCommonLinks[nGCCommonLinkIDFighter];

        while (boss_target_gobj != NULL)
        {
            if (boss_target_gobj != fighter_gobj)
            {
                break;
            }
            boss_target_gobj = boss_target_gobj->link_next;
        }
        fp->passive_vars.boss.p->target_gobj = boss_target_gobj;
        status_id = nFTBossStatusAppear;
    }
#endif
    else
    {
        /* Unsupported in P2-2. Source uses EntryNull for polygon fighters;
         * using it here fails safely without inventing another fighter's entry. */
        status_id = nFTCommonStatusEntryNull;
    }

    if (p4_entry != NULL)
    {
        status_id = p4_entry->appear_status[entry_id];
    }
    mpCommonSetFighterAir(fp);
    ftMainSetStatus(fighter_gobj, status_id, 0.0F, 1.0F,
                    FTSTATUS_PRESERVE_NONE);
    ndsFTCommonAppearInitStatusVars(fighter_gobj);

    fp->status_vars.common.entry.entry_wait = NDS_FTCOMMON_ENTRY_WAIT;
    fp->motion_vars.flags.flag1 = 0;
    fp->motion_vars.flags.flag2 = 0;
    fp->motion_vars.flags.flag0 = 0;
#if NDS_CAPTAIN
    if ((fp->fkind == nFTKindCaptain) &&
        (fp->status_vars.common.entry.lr == -1)
        /* Remix tests the character id here: never a content's. */
        && (p4_entry == NULL)
        )
    {
        ftParamMoveDLLink(fighter_gobj, 1);
    }
#endif
}

#if NDS_CAPTAIN
/* BattleShip ftcommonentry.c:321-343. The Appear-Start half of Falcon's ladder
 * and the hand-off to his Appear-End statuses. The source puts both here rather
 * than in ft/ftchar/ftcaptain, so they land with the entry ladder they belong
 * to and not in battleship_captain.c. */
void ftCaptainAppearStartProcUpdate(GObj *fighter_gobj)
{
    FTStruct *fp = ftGetStruct(fighter_gobj);

    ndsFTCommonAppearUpdateEffectsNoMBall(fighter_gobj);

    if ((fp->status_vars.common.entry.lr == -1) &&
        (fp->dl_link != FTDISPLAY_DLLINK_DEFAULT) &&
        (DObjGetStruct(fighter_gobj)->translate.vec.f.z > -1000.0F))
    {
        ftParamMoveDLLink(fighter_gobj, FTDISPLAY_DLLINK_DEFAULT);
    }
    ftAnimEndCheckSetStatus(fighter_gobj, ftCaptainAppearEndSetStatus);
}

void ftCaptainAppearEndSetStatus(GObj *fighter_gobj)
{
    FTStruct *fp = ftGetStruct(fighter_gobj);

    ftMainSetStatus(fighter_gobj,
                    ((fp->status_vars.common.entry.lr == +1) ?
                         nFTCaptainStatusAppearREnd :
                         nFTCaptainStatusAppearLEnd),
                    0.0F, 1.0F, FTSTATUS_PRESERVE_NONE);
    ndsFTCommonAppearInitStatusVars(fighter_gobj);

    fp->is_shadow_hide = FALSE;
}
#endif

#if NDS_1P_GAME
/* Two entry helpers only the campaign reaches (2026-09-05): sc1pgame.c drops
 * every fighter from the top of the arena through ftCommonAppearSetPosition
 * (decomp ft/ftcommon/ftcommonentry.c:271-281), and Master Hand's fly and
 * launch statuses read their air velocity off the TransN joint through
 * ftPhysicsSetAirVelTransN (decomp ft/ftphysics.c:417-426). Neither had a
 * port body; both are the source verbatim over the port's FTStruct. */
#include <gr/ground.h>

extern void ftCommonFallSetStatus(GObj *fighter_gobj);

void ftCommonAppearSetPosition(GObj *fighter_gobj)
{
    FTStruct *fp = ftGetStruct(fighter_gobj);

    fp->camera_mode = 3;

    fp->entry_pos = DObjGetStruct(fighter_gobj)->translate.vec.f;

    DObjGetStruct(fighter_gobj)->translate.vec.f.y = (gMPCollisionGroundData->camera_bound_top + gMPCollisionGroundData->map_bound_top) * 0.5F;

    ftCommonFallSetStatus(fighter_gobj);
}

void ftPhysicsSetAirVelTransN(GObj *fighter_gobj)
{
    FTStruct *fp = ftGetStruct(fighter_gobj);
    DObj *topn_joint = fp->joints[nFTPartsJointTopN];
    DObj *transn_joint = fp->joints[nFTPartsJointTransN];

    fp->physics.vel_air.x = (transn_joint->translate.vec.f.x - fp->anim_vel.x) * topn_joint->scale.vec.f.x;
    fp->physics.vel_air.y = (transn_joint->translate.vec.f.y - fp->anim_vel.y) * topn_joint->scale.vec.f.y;
    fp->physics.vel_air.z = (transn_joint->translate.vec.f.z - fp->anim_vel.z) * topn_joint->scale.vec.f.z;
}
#endif /* NDS_1P_GAME */
