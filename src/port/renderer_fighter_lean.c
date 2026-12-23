/* P2-2p8 Phase 1 slices 1-4 -- the lean fighter path, adapter side.
 *
 * #included at the end of renderer_adapter_fighter.c so it shares that
 * translation unit (reloc_backend_renderer_dl.c) with the draw plan, the
 * display contract and the matrix helpers it reads. Not in CFILES.
 *
 * Slice 4: Donkey, Samus, Link and Kirby, every program and detail, one
 * instance per battle slot, drawn from lists MATERIALIZED from the generated
 * owner tables (nds_renderer_native_common.c, ndsFtrLeanMaterialize) -- the
 * old path is never asked to draw or record first. Per draw:
 *   head (unchanged, already ran) -> the proofs of the active entry (tuple,
 *   status re-tuple, material identity, preambles once per memo fill, the
 *   list's guard) -> on any moved input, the event path: the plan the old
 *   path would resolve, the entry key, and the entry that holds its list or a
 *   new materialization -> ndsFtrLeanKernelCompose (12-word LOAD4x3 straight
 *   into the list) -> the replay's patches (P', tint tiles, shade, light,
 *   Link's texgen) -> the replay's submit tail.
 * Routes 2/3 stop after the patch and arm the TryReplay oracle instead of
 * drawing. See include/nds/renderer_fighter_lean.h. */

#include <nds/renderer_fighter_lean.h>
#include <nds/nds_gx_dma.h>
#include <nds/generated/nds_fighter_admission.generated.h>
#include <nds/nds_reloc_assets.h>
#include <nds/nds_collision_mtx.h>
#include <nds/nds_hwmath_unit.h>
#include <nds/nds_fixed_convert.h>

/* Slice 2b BSS diet: the per-root arrays hold the most DL-bearing joints any
 * kind x detail has (generator max, 24) instead of the draw collection's 32;
 * a plan with more selected roots is never adopted. */
#define NDS_FTR_LEAN_ROOT_MAX NDS_FIGHTER_ADMISSION_ROOT_MAX
_Static_assert(NDS_FTR_LEAN_ROOT_MAX < 30u,
               "bits 29-30 of a modelview-sites mask are NDS_FTR_LEAN_SITES_"
               "VTX10H and NDS_FTR_LEAN_SITES_VTX10");

/* Slice 7: the default is an initialiser (NDS_FTR_LEAN_ADMIT_BOOT: admission
 * 2 wherever the lean path is compiled). The ".dtcm.bss" input section is a LOADED one -- the linker
 * script's `*(.dtcm .dtcm.*)` rule places it in the .dtcm output section with
 * the other initialised DTCM data (these words were already 'D' there at 0),
 * so the value is copied from the image at boot and costs no byte. A rule
 * that moved `.dtcm.bss` into the NOLOAD .dtcm.bss output section would drop
 * the initialisers silently and ship route 0: the slice 7 README reads them
 * back from the shipping ELF (objdump of .dtcm) and at boot (gdb). */
#if defined(__arm__)
volatile u32 gNdsFtrLeanAdmit
    __attribute__((used, section(".dtcm.bss"), aligned(4))) =
        NDS_FTR_LEAN_ADMIT_BOOT;
#else
volatile u32 gNdsFtrLeanAdmit = NDS_FTR_LEAN_ADMIT_BOOT;
#endif
#if NDS_FTR_LEAN_LAB
NDSFtrLeanCounters gNdsFtrLean __attribute__((used, aligned(32)));
#endif
#if NDS_VRAM_CENSUS_LIVE
/* Slice 2a (lab): 1 = walk the texture/palette VRAM at every frame end.
 * DTCM like the route words, so a gdb poke is never hidden by the cache. */
#if defined(__arm__)
volatile u32 gNdsVramCensusEnable
    __attribute__((used, section(".dtcm.bss"), aligned(4)));
#else
volatile u32 gNdsVramCensusEnable;
#endif
#endif

/* ---- P2-2p8 Phase 1 slice 2b: fighter texture admission, adapter side ----
 * The creation seam (ndsFTManagerEnsureOwnerImages' caller) notes every
 * fighter of a battle; the admission itself (ndsFtrLeanAdmitRun, TU A) runs
 * once per battle: when gNdsFtrLeanAdmit is already set, at the end of the
 * battle scene's own texture preparation (ndsFtrLeanAdmitSceneTexturesReady,
 * slice 2c), else at the first frame end that sees it set. */
static u32 sNdsFtrAdmitGen;      /* gNdsTaskmanHeapGeneration + 1 noted */
static u32 sNdsFtrAdmitCount;
/* Every fighter noted, admissible or not: the scene preparation's admission
 * waits for the whole battle's. A kind past the admission table's twelve
 * (Metal Mario, selectable with P4) was never counted, so a battle with one
 * admitted at its first frame end instead -- after that frame's stage
 * prepare had only banks A and B for its textures (a two-console Hyrule
 * match: 15 stage lists failed on the first frame, 2026-10-12). */
static u32 sNdsFtrAdmitSeen;
static u32 sNdsFtrAdmitKind[NDS_FTR_LEAN_ADMIT_FIGHTERS];
static u32 sNdsFtrAdmitCostume[NDS_FTR_LEAN_ADMIT_FIGHTERS];
static u32 sNdsFtrAdmitDetail[NDS_FTR_LEAN_ADMIT_FIGHTERS];
static u32 sNdsFtrAdmitPlayer[NDS_FTR_LEAN_ADMIT_FIGHTERS];
static u32 sNdsFtrAdmitContent[NDS_FTR_LEAN_ADMIT_FIGHTERS];
static u32 sNdsFtrAdmitDone;     /* generation + 1 the admission ran for */

/* "Is this a fight" is the scene manager's battle flag (VS, every 1P fight,
 * Training, the demo), never a scene-kind literal (nds_scene_manager.h). */
extern volatile u32 gNdsSceneManagerCurrIsBattle;

static u32 ndsFtrLeanAdmitBattleScene(void)
{
    return ((gSCManagerBattleState != NULL) &&
            (gNdsSceneManagerCurrIsBattle != 0u)) ? TRUE : FALSE;
}

static void ndsFtrLeanAdmitSync(void)
{
    u32 gen = gNdsTaskmanHeapGeneration + 1u;

    if (sNdsFtrAdmitGen != gen)
    {
        sNdsFtrAdmitGen = gen;
        sNdsFtrAdmitCount = 0u;
        sNdsFtrAdmitSeen = 0u;
        sNdsFtrAdmitDone = 0u;
    }
}


/* The loaded files of the fighters present, as asset id -> loaded data: each
 * kind's FTData file pointers, named by the reloc backend's own provenance
 * (the id the admission table's records carry). */
#define NDS_FTR_ADMIT_BASE_MAX (NDS_FTR_LEAN_ADMIT_FIGHTERS * 9u)
static u32 sNdsFtrAdmitBaseAsset[NDS_FTR_ADMIT_BASE_MAX];
static const void *sNdsFtrAdmitBaseData[NDS_FTR_ADMIT_BASE_MAX];

static u32 ndsFtrLeanAdmitCollectBases(void)
{
    u32 n = 0u;
    u32 i;

    for (i = 0u; i < sNdsFtrAdmitCount; i++)
    {
        const FTData *data = dFTManagerDataFiles[sNdsFtrAdmitKind[i]];
        void **files[9];
        u32 f;

        /* A content's records name its own files: its model is a compact
         * battle pack, whose SOURCE offsets only its loaded data maps. */
        if (sNdsFtrAdmitContent[i] != 0u)
        {
            const NDSP4Fighter *p4 = ndsP4Fighter(sNdsFtrAdmitContent[i]);

            data = (p4 != NULL) ? p4->data : NULL;
        }
        if (data == NULL)
        {
            continue;
        }
        files[0] = data->p_file_main;
        files[1] = data->p_file_mainmotion;
        files[2] = data->p_file_submotion;
        files[3] = data->p_file_model;
        files[4] = data->p_file_shieldpose;
        files[5] = data->p_file_special1;
        files[6] = data->p_file_special2;
        files[7] = data->p_file_special3;
        files[8] = data->p_file_special4;
        for (f = 0u; f < 9u; f++)
        {
            u32 asset = 0u;
            u32 offset = 0u;
            u32 k;

            if ((files[f] == NULL) || (*files[f] == NULL) ||
                (ndsRelocGetLoadedPointerProvenance(*files[f], &asset,
                                                    &offset) == FALSE) ||
                (offset != 0u))
            {
                continue;
            }
            for (k = 0u; k < n; k++)
            {
                if (sNdsFtrAdmitBaseAsset[k] == asset)
                {
                    break;
                }
            }
            if ((k == n) && (n < NDS_FTR_ADMIT_BASE_MAX))
            {
                sNdsFtrAdmitBaseAsset[n] = asset;
                sNdsFtrAdmitBaseData[n] = *files[f];
                n++;
            }
        }
    }
    return n;
}

static void ndsFtrLeanAdmitMaybeRun(u32 word)
{
    /* Slice 5: the admission's renderer-state scratch lives on the stack for
     * the call (each record re-initializes it), not in a static. */
    NDSRendererStats scratch;
    u32 bases;

    if ((word == 0u) || (sNdsFtrAdmitSeen == 0u) ||
        (sNdsFtrAdmitDone == sNdsFtrAdmitGen) ||
        (ndsFtrLeanAdmitBattleScene() == FALSE))
    {
        return;
    }
    sNdsFtrAdmitDone = sNdsFtrAdmitGen;
    bases = ndsFtrLeanAdmitCollectBases();
    (void)ndsFtrLeanAdmitRun(&scratch, sNdsFtrAdmitKind,
                             sNdsFtrAdmitCostume, sNdsFtrAdmitDetail,
                             sNdsFtrAdmitPlayer, sNdsFtrAdmitContent,
                             sNdsFtrAdmitCount,
                             sNdsFtrAdmitBaseAsset, sNdsFtrAdmitBaseData,
                             bases, word);
}

/* (Slices 2c-6 had a lab-only boot value here, NDS_FTR_LEAN_ADMIT_DEFAULT,
 * applied at the first fighter note. Slice 7 made admission 2 every image's
 * initialiser -- gNdsFtrLeanAdmit above -- so the creation-time path this
 * existed to exercise is the default path.) */
NDS_COLD void ndsFtrLeanAdmitNoteFighter(u32 player, u32 fkind, u32 costume,
                                u32 detail, u32 content)
{
    ndsFtrLeanAdmitSync();
    if ((ndsFtrLeanAdmitBattleScene() == FALSE) ||
        (sNdsFtrAdmitDone == sNdsFtrAdmitGen))
    {
        return;
    }
    sNdsFtrAdmitSeen++;
    if ((sNdsFtrAdmitCount >= NDS_FTR_LEAN_ADMIT_FIGHTERS) || (fkind >= 12u))
    {
        return;
    }
    sNdsFtrAdmitKind[sNdsFtrAdmitCount] = fkind;
    sNdsFtrAdmitCostume[sNdsFtrAdmitCount] = costume;
    sNdsFtrAdmitDetail[sNdsFtrAdmitCount] = detail;
    sNdsFtrAdmitPlayer[sNdsFtrAdmitCount] = player;
    sNdsFtrAdmitContent[sNdsFtrAdmitCount] = content;
    sNdsFtrAdmitCount++;
}

/* Slice 2c: the creation-time admission. It used to run here, at the creation
 * of the battle's last fighter -- but every battle entry creates its fighters
 * BEFORE ndsBattlePrepareSceneTextures resets the texture VRAM
 * (glResetTextures) and places the scene's own static set, clouds and atlases,
 * so that reset discarded the whole admission (lab: exit_safety 1, and 458
 * fighter uploads after GO, exactly word 0's). The scene preparation calls
 * this last instead: the fighters are made, the scene's own textures are
 * placed, and the first frame has not been drawn. */
NDS_COLD void ndsFtrLeanAdmitSceneTexturesReady(void)
{
    ndsFtrLeanAdmitSync();
    if ((gSCManagerBattleState != NULL) &&
        (sNdsFtrAdmitSeen ==
         ((u32)gSCManagerBattleState->pl_count +
          (u32)gSCManagerBattleState->cp_count)))
    {
        ndsFtrLeanAdmitMaybeRun(gNdsFtrLeanAdmit);
    }
}


#if defined(__arm__)
volatile u32 gNdsFtrLeanSlow
    __attribute__((used, section(".dtcm.bss"), aligned(4)));
#else
volatile u32 gNdsFtrLeanSlow;
#endif

/* Slice 3: the texture-part writes of each battle slot (ftParamSetTexturePart-
 * ID / ResetTexturePartAll, reloc_backend_source_shims.c) -- the one in-status
 * writer of a fighter MObj's texture state that is not a material animation. */
static u32 sNdsFtrLeanTexPartSerial[GMCOMMON_PLAYERS_MAX];

void ndsFtrLeanNoteTexturePart(u32 slot)
{
    if (slot < GMCOMMON_PLAYERS_MAX)
    {
        sNdsFtrLeanTexPartSerial[slot]++;
    }
}


/* Material identity without hashing every MObj every draw. Within one status
 * generation a fighter MObj's animated words (colours, texture ids, lfrac,
 * palette) have exactly three writers: its material animation, which the
 * per-frame player runs only while anim_wait != AOBJ_ANIM_NULL and which only
 * MObj creation attaches (lbCommonAddMObjForFighterPartsDObj -- creation,
 * costume and model-part changes, all of which bump the status generation and
 * the rebind); the texture-part shims (counted per slot); and the old path's
 * own material preparation. So a draw proves: the texture-part count is
 * unchanged, each MObj with a live animation still hashes as when the entry
 * was selected, and -- after any old-path draw of this fighter, and on every
 * draw of the oracle routes -- the whole identity is still that one. */
#define NDS_FTR_LEAN_WATCH_MAX 6u
#define NDS_FTR_LEAN_WATCH_ALL 0xffu
/* Keys a slot remembers its lists' walks for (ndsFtrLeanMaterializeFor). */
#define NDS_FTR_LEAN_WALK_MEMO 16u

/* One instance per battle slot (slice 4). The lists themselves live in the
 * slot's region (ndsFtrLeanMaterialize, two entries); the instance holds the
 * plan the active entry was selected for -- the drawn roots' display-contract
 * events, matrix and material DObjs -- and the kernel's joint table. */
typedef struct NDSFtrLeanInstance
{
    u8 valid;                   /* an entry is active for the fields below */
    u8 kind;                    /* NDS_FTR_LEAN_OWNER_KIND */
    u8 detail;                  /* use_low_detail */
    u8 program;                 /* the plan's root program */
    u8 root_count;
    u8 joint_count;
    u8 rebind;
    u8 reprove;                 /* the old path drew since the last proof */
    u8 rerecord;                /* the old path's packet was invalidated */
    u8 skeleton;                /* slice 6: colanim.skeleton_id the plan was
                                   resolved under (Mario/Fox program 0xFE) */
    u8 wide_high;               /* slice 6: this slot's high-detail lists
                                   outgrow an entry (Donkey, Link): go wide
                                   at once instead of walking twice */
    u8 walk;                    /* 2026-10-12: each detail's lists took
                                   VTX_10 at half scale (NDS_FTR_LEAN_WALK_*) */
    u32 rr_key;                 /* its packet key's shadow at the last
                                   re-record (ndsFtrLeanRerecordKey) */
    u32 status_gen;
    u32 heap_gen;
    DObj *root;
    const NDSRelocLoadedFile *owner_file;   /* the file the plan resolved */
    const void *file_data;      /* ... and its identity when it did */
    u32 file_asset;
    u32 file_generation;
    u32 file_size;
    u32 head_key;               /* the Kirby trio head key the draw publishes */
    u32 ident_live;             /* material identity (MObj pointers too) */
    u32 texpart_serial;         /* texture-part writes seen at selection */
    u32 pre_hash;               /* the roots' key[3] preamble fields */
    u32 pre_serial;             /* memo fill serial + 1 they were proven at */
    u32 patch_serial;           /* memo fill serial + 1 of the last patch */
    u8 watch_count;             /* animated MObjs, or WATCH_ALL */
    u8 alias_dst;               /* a root bound to the same joint as another */
    u8 alias_src;               /* ... whose world it takes, 0xff = none */
    u8 walk_next;               /* the walk memo's next replacement */
    u32 walk_memo[NDS_FTR_LEAN_WALK_MEMO];  /* NDS_FTR_LEAN_WALK_* */
    const MObj *watch[NDS_FTR_LEAN_WATCH_MAX];
    u32 watch_hash[NDS_FTR_LEAN_WATCH_MAX];
    u32 root_offsets[NDS_FTR_LEAN_ROOT_MAX];
    u8 material_counts[NDS_FTR_LEAN_ROOT_MAX];
    u8 event_index[NDS_FTR_LEAN_ROOT_MAX];  /* each root's contract event */
    const Gfx *root_dl[NDS_FTR_LEAN_ROOT_MAX];
    const void *root_base[NDS_FTR_LEAN_ROOT_MAX];   /* its file's data */
    DObj *matrix_dobjs[NDS_FTR_LEAN_ROOT_MAX];
    DObj *material_dobjs[NDS_FTR_LEAN_ROOT_MAX];
    NDSFtrLeanJoint joints[NDS_RENDERER_NATIVE_FIGHTER_JOINT_MAX];
} NDSFtrLeanInstance;

static NDSFtrLeanInstance sNdsFtrLeanInstances[GMCOMMON_PLAYERS_MAX];
static u32 sNdsFtrLeanMatchHeapGen;
static u32 sNdsFtrLeanCamFrame;     /* profile frame + 1 of the fetch */
static const CObj *sNdsFtrLeanCamCobj;
static u32 sNdsFtrLeanCamOk;

/* A lean draw owns no per-draw BSS. The kernel's Q43.20 worlds are a
 * per-depth stack in its own frame; the LOAD4x3 parameters go straight into
 * the list (ndsFtrLeanPacketModelviewSites); the rest is borrowed from the old
 * path, which a draw of either kind rewrites before it reads (the old path
 * never runs inside a lean draw, and routes 2/3 finish the lean patch before
 * the old path starts):
 *   binding worlds  sNdsRendererAdapterNativeOwnerModelviews (the old path's
 *                   own binding modelviews; written only for a texgen list)
 *   projection      sNdsRendererAdapterNativeOwnerProjection (same camera)
 *   root inputs     the workspace's production roots/configs and material
 *                   rows: an event writes them as the old path's full input
 *                   producer does (which rebuilds every one of them before its
 *                   own next read); a lean draw refreshes exactly the fields
 *                   ndsRendererAdapterRefreshNativePacketInputs refreshes */
_Static_assert(NDS_FTR_LEAN_ROOT_MAX <= NDS_FIGHTER_DL_ALL_DRAW_MAX_SELECTED,
               "lean roots must fit the borrowed binding arrays");
#define sNdsFtrLeanWorlds sNdsRendererAdapterNativeOwnerModelviews
#define sNdsFtrLeanProjection sNdsRendererAdapterNativeOwnerProjection

#if NDS_FTR_LEAN_TIMED
/* `row` is the caller's own counter row, the battle slot (the per-row split
 * exists only in the slice 5 attribution ROM). */
#define NDS_FTR_LEAN_GUARD_PART(index, mark)                               \
    do                                                                     \
    {                                                                      \
        u32 part_now_ = NDS_FTR_LEAN_CLOCK();                              \
        gNdsFtrLean.guard_part_ticks[index] += part_now_ - (mark);         \
        (mark) = part_now_;                                                \
    } while (0)
#else
#define NDS_FTR_LEAN_GUARD_PART(index, mark) ((void)0)
#endif
#define NDS_FTR_LEAN_EVENT_PART(index, mark) ((void)0)

/* `row`: the counter row, the battle slot (slice 6; NDS_FTR_LEAN_KINDS). */
/* 2026-10-05 (owner: delete the old machinery): every build records which
 * owners declined and why (a bit per decline reason, per owner slot), so a
 * campaign walk names whatever still falls back to the old executor. */
volatile u32 gNdsFtrLeanDeclineCount;
volatile u32 gNdsFtrLeanDeclineReasons[NDS_RENDERER_NATIVE_FIGHTER_OWNER_COUNT];
static u32 sNdsFtrLeanRunOwner;

static void ndsFtrLeanDecline(u32 row, u32 reason)
{
    gNdsFtrLeanDeclineCount++;
    if (sNdsFtrLeanRunOwner < NDS_RENDERER_NATIVE_FIGHTER_OWNER_COUNT)
    {
        gNdsFtrLeanDeclineReasons[sNdsFtrLeanRunOwner] |= 1u << (reason & 31u);
    }
#if NDS_FTR_LEAN_LAB
    if (reason < nNDSFtrLeanDeclineCount)
    {
        gNdsFtrLean.decline[reason]++;
        if (row < NDS_FTR_LEAN_KINDS)
        {
            gNdsFtrLean.k_decline[row][reason]++;
        }
    }
#else
    (void)row;
    (void)reason;
#endif
}

static void ndsFtrLeanCountEvent(u32 row, u32 event)
{
#if NDS_FTR_LEAN_LAB
    if (event < nNDSFtrLeanEventCount)
    {
        gNdsFtrLean.event[event]++;
        if (row < NDS_FTR_LEAN_KINDS)
        {
            gNdsFtrLean.k_event[row][event]++;
        }
    }
#else
    (void)row;
    (void)event;
#endif
}

/* Forget the instance's plan; `lists` also drops the slot's materialized
 * entries (a new battle, a lost joint table). */
static void ndsFtrLeanInvalidate(u32 slot, u32 lists)
{
    NDSFtrLeanInstance *inst = &sNdsFtrLeanInstances[slot];

    if (lists != FALSE)
    {
        ndsFtrLeanPacketDrop(slot);
        inst->wide_high = 0u;
        inst->walk = 0u;
        inst->walk_next = 0u;
        memset(inst->walk_memo, 0, sizeof(inst->walk_memo));
        inst->joint_count = 0u;
    }
    inst->valid = 0u;
    inst->rebind = 0u;
}

void ndsFtrLeanNoteRebind(u32 player_slot)
{
    if (player_slot < GMCOMMON_PLAYERS_MAX)
    {
        /* The old path's packet for this slot is gone: its next draw
         * re-records whatever the lean path's instance state. */
        sNdsFtrLeanInstances[player_slot].rerecord = 1u;
        if (sNdsFtrLeanInstances[player_slot].valid != 0u)
        {
            sNdsFtrLeanInstances[player_slot].rebind = 1u;
        }
    }
}

/* P2-2p8 (2026-10-05, owner: "Software floating point should not exist,
 * fixed point only"): a lock fighter's joints (fp->is_use_animlocks, every
 * Yoshi motion) took the adapter's float builder for every joint, every draw
 * -- 59.5K soft-float ticks a frame for four Yoshis, the census's largest
 * single row (artifacts/performance/2026-10-05_float-census).
 * lbCommonFighterPartsFuncMatrix's lock branch (lb/lbcommon.c:1410-1440,
 * lbCommonMatrixTraRotScaInv) is integer arithmetic once its inputs are: the
 * sin table at the angle's index, the accumulated scales at 8.8 and the
 * translation at 16.16. This takes those inputs from the float bits (the exact
 * angle index; scales and translation at Q16, rounded) and threads the
 * accumulated scale down the tree at Q16, so no float operation remains. The
 * gameplay cache (transform_update_mode) holds the same NCS local of the same
 * TRS and scale chain and is not read; the source's draw-time vec_scale
 * write-back is not made (the next tick's latch walk rewrites it before any
 * reader). Mechanical equivalence, owner ruling D13: a cell can move by a low
 * bit where the source's float product rounds the other way. */
/* Which of the checks below refused a joint (bits 0-5, in order), for the
 * campaign walks. */
volatile u32 gNdsFtrLeanLockFail;

/* ARM state (2026-10-06): its 64-bit products were nine __aeabi_lmul calls
 * a joint in Thumb (every Yoshi motion locks). noinline: GCC inlines an ARM
 * function into a Thumb caller and compiles it as Thumb, which kept all nine
 * calls inside ndsFtrLeanSlowLocal. Since 2026-12-23 only for the joints that the
 * kernel's ndsFtrLeanLockJoint, the same arithmetic, leaves: a scale of nothing or
 * below, a value out of range, a joint without the plain transform. */
static s32 __attribute__((noinline, cold, optimize("Os"), target("arm")))
ndsFtrLeanLockLocal(DObj *dobj, s32 *accum, s32 *cells, u32 *has_local)
{
    s32 inv_x, inv_y, inv_z;
    s32 vec_x, vec_y, vec_z;
    s32 indexx, indexy, indexz;
    s32 sinx, cosx, siny, cosy, sinz, cosz;
    s32 scax_l, scay_l, scaz_l;
    s32 scax_inv_l, scay_inv_l, scaz_inv_l;
    s32 s;
    u32 parts_count = 0u;
    u32 i;

    *has_local = FALSE;
    if ((dobj == NULL) || (dobj == DOBJ_PARENT_NULL) ||
        (dobj->parent_gobj == NULL))
    {
        return FALSE;
    }
    /* ndsRendererAdapterBuildSourceFighterLocalMtx's XObj gate. */
    for (i = 0u; i < dobj->xobjs_num; i++)
    {
        XObj *xobj = dobj->xobjs[i];

        if ((xobj == NULL) || (xobj->kind == nGCMatrixKindNull))
        {
            continue;
        }
        if (xobj->kind != NDS_RENDERER_ADAPTER_FIGHTER_PARTS_MTX_KIND)
        {
            gNdsFtrLeanLockFail |= 1u;
            return FALSE;
        }
        parts_count++;
    }
    if (parts_count == 0u)
    {
        return TRUE; /* no local; the accumulator passes through untouched */
    }
    if ((parts_count != 1u) || (ftGetParts(dobj) == NULL))
    {
        gNdsFtrLeanLockFail |= 2u;
        return FALSE;
    }
    inv_x = accum[0];
    inv_y = accum[1];
    inv_z = accum[2];
    cells[9] = ndsCollisionF32ToFixed(dobj->translate.vec.f.x, 16u);
    cells[10] = ndsCollisionF32ToFixed(dobj->translate.vec.f.y, 16u);
    cells[11] = ndsCollisionF32ToFixed(dobj->translate.vec.f.z, 16u);
    if ((cells[9] == NDS_COLLISION_F32_OVERFLOW) ||
        (cells[10] == NDS_COLLISION_F32_OVERFLOW) ||
        (cells[11] == NDS_COLLISION_F32_OVERFLOW))
    {
        gNdsFtrLeanLockFail |= 4u;
        return FALSE;
    }
    if ((inv_x == 0) && (inv_y == 0) && (inv_z == 0))
    {
        /* The source's collapsed subtree (lbcommon.c:563-614): every row is
         * scaled by zero before the saturated reciprocal reaches it, so only
         * the translation survives, and the zero passes to the children. */
        for (i = 0u; i < 9u; i++)
        {
            cells[i] = 0;
        }
        *has_local = TRUE;
        return TRUE;
    }
    if ((inv_x <= 0) || (inv_y <= 0) || (inv_z <= 0))
    {
        gNdsFtrLeanLockFail |= 8u;
        return FALSE; /* the source's overflow case; the float builder declines it too */
    }
    if ((ndsFighterMatrixAngleToIndexExact(dobj->rotate.vec.f.x, &indexx) == 0) ||
        (ndsFighterMatrixAngleToIndexExact(dobj->rotate.vec.f.y, &indexy) == 0) ||
        (ndsFighterMatrixAngleToIndexExact(dobj->rotate.vec.f.z, &indexz) == 0))
    {
        gNdsFtrLeanLockFail |= 16u;
        return FALSE;
    }
    s = ndsCollisionF32ToFixed(dobj->scale.vec.f.x, 16u);
    vec_x = (s32)(((s64)s * inv_x) >> 16);
    s = ndsCollisionF32ToFixed(dobj->scale.vec.f.y, 16u);
    vec_y = (s32)(((s64)s * inv_y) >> 16);
    s = ndsCollisionF32ToFixed(dobj->scale.vec.f.z, 16u);
    vec_z = (s32)(((s64)s * inv_z) >> 16);
    if ((vec_x < 0) || (vec_y < 0) || (vec_z < 0) ||
        (vec_x >= (64 << 16)) || (vec_y >= (64 << 16)) ||
        (vec_z >= (64 << 16)))
    {
        gNdsFtrLeanLockFail |= 32u;
        return FALSE;
    }
    accum[0] = vec_x;
    accum[1] = vec_y;
    accum[2] = vec_z;

    sinx = ndsRendererAdapterFighterSinFromIndex(indexx);
    cosx = ndsRendererAdapterFighterCosFromIndex(indexx);
    siny = ndsRendererAdapterFighterSinFromIndex(indexy);
    cosy = ndsRendererAdapterFighterCosFromIndex(indexy);
    sinz = ndsRendererAdapterFighterSinFromIndex(indexz);
    cosz = ndsRendererAdapterFighterCosFromIndex(indexz);

    /* (s32)(x * 256.0F) for x >= 0, and (s32)((1.0F / inv) * 256.0F). */
    scax_l = vec_x >> 8;
    scay_l = vec_y >> 8;
    scaz_l = vec_z >> 8;
    scax_inv_l = ndsFtrLeanLockInverse(0u, inv_x);
    scay_inv_l = ndsFtrLeanLockInverse(1u, inv_y);
    scaz_inv_l = ndsFtrLeanLockInverse(2u, inv_z);

    /* lbCommonMatrixTraRotScaInv's 3x3, row-major at 16.16. */
    cells[0] = (((((cosy * cosz) >> 14) * scax_l) >> 8) * scax_inv_l) >> 8;
    cells[1] = (((((cosy * sinz) >> 14) * scax_l) >> 8) * scay_inv_l) >> 8;
    cells[2] = ((((-siny) * scax_l) >> 7) * scaz_inv_l) >> 8;
    cells[3] = ((((((((sinx * siny) >> 15) * cosz) >> 14) -
                   ((cosx * sinz) >> 14)) * scay_l) >> 8) * scax_inv_l) >> 8;
    cells[4] = ((((((((sinx * siny) >> 15) * sinz) >> 14) +
                   ((cosx * cosz) >> 14)) * scay_l) >> 8) * scay_inv_l) >> 8;
    cells[5] = (((((sinx * cosy) >> 14) * scay_l) >> 8) * scaz_inv_l) >> 8;
    cells[6] = ((((((((cosx * siny) >> 15) * cosz) >> 14) +
                   ((sinx * sinz) >> 14)) * scaz_l) >> 8) * scax_inv_l) >> 8;
    cells[7] = ((((((((cosx * siny) >> 15) * sinz) >> 14) -
                   ((sinx * cosz) >> 14)) * scaz_l) >> 8) * scay_inv_l) >> 8;
    cells[8] = (((((cosx * cosy) >> 14) * scaz_l) >> 8) * scaz_inv_l) >> 8;
    *has_local = TRUE;
    return TRUE;
}

/* Every joint the kernel's integer forms do not take. A lock fighter's joints
 * take ndsFtrLeanLockLocal above; the others take the adapter's own source
 * builder (the unlocked branches never read the accumulator), then the same
 * N64-cell decode that compose performs. */
static s32 ndsFtrLeanSlowLocal(DObj *dobj, s32 *accum, s32 *cells,
                               u32 *has_local)
{
    Vec3f unit = { 1.0F, 1.0F, 1.0F };
    const FTStruct *fp = ((dobj != NULL) && (dobj != DOBJ_PARENT_NULL) &&
                          (dobj->parent_gobj != NULL)) ?
        ftGetStruct(dobj->parent_gobj) : NULL;
    Mtx mtx;
    sb32 local = FALSE;
    u32 row;
    u32 col;

    if ((fp != NULL) && (fp->is_use_animlocks != FALSE))
    {
        return ndsFtrLeanLockLocal(dobj, accum, cells, has_local);
    }
    if (ndsRendererAdapterBuildSourceFighterLocalMtx(
            dobj, &unit, &unit, &mtx, &local) == FALSE)
    {
        return FALSE;
    }
    *has_local = (local != FALSE) ? TRUE : FALSE;
    if (local != FALSE)
    {
        for (row = 0u; row < 4u; row++)
        {
            for (col = 0u; col < 3u; col++)
            {
                cells[(row * 3u) + col] =
                    ndsRendererMtxCellS16p16(&mtx, row, col);
            }
        }
    }
    return TRUE;
}

/* The joint's XObj class, in ndsRendererAdapterBuildSourceFighterLocalMtx's
 * own order; fixed for the DObj's life, so classified once per joint table. */
static u32 ndsFtrLeanLocalKind(DObj *dobj)
{
    u32 xobj_index;
    u32 parts_count = 0u;

    if ((dobj == NULL) || (dobj == DOBJ_PARENT_NULL) ||
        (dobj->parent_gobj == NULL))
    {
        return NDS_FTR_LEAN_LOCAL_NO_GOBJ;
    }
    for (xobj_index = 0u; xobj_index < dobj->xobjs_num; xobj_index++)
    {
        XObj *xobj = dobj->xobjs[xobj_index];

        if ((xobj == NULL) || (xobj->kind == nGCMatrixKindNull))
        {
            continue;
        }
        if (xobj->kind != NDS_RENDERER_ADAPTER_FIGHTER_PARTS_MTX_KIND)
        {
            return NDS_FTR_LEAN_LOCAL_XOBJ;
        }
        parts_count++;
    }
    if (parts_count == 0u)
    {
        return NDS_FTR_LEAN_LOCAL_NONE;
    }
    if ((parts_count != 1u) || (ftGetStruct(dobj->parent_gobj) == NULL) ||
        (ftGetParts(dobj) == NULL))
    {
        return NDS_FTR_LEAN_LOCAL_XOBJ;
    }
    return NDS_FTR_LEAN_LOCAL_PARTS;
}

/* The live topology ComposeOwnerWorldsSource collects every draw, captured
 * once per event with the same link checks, then cut to the joints a drawn
 * binding hangs from: a binding's world (lock accumulator included) depends
 * on its ancestor chain alone, so the rest are never composed. Preorder is
 * kept, so every parent still precedes its children. */
static s32 __attribute__((noinline, cold, optimize("Os")))
ndsFtrLeanBuildJoints(NDSFtrLeanInstance *inst, DObj *root,
                      DObj *const *bindings, u32 binding_count)
{
    DObj *joints[NDS_RENDERER_NATIVE_FIGHTER_JOINT_MAX];
    u8 parents[NDS_RENDERER_NATIVE_FIGHTER_JOINT_MAX];
    u8 binding_of[NDS_RENDERER_NATIVE_FIGHTER_JOINT_MAX];
    u8 needed[NDS_RENDERER_NATIVE_FIGHTER_JOINT_MAX];
    u8 depth_of[NDS_RENDERER_NATIVE_FIGHTER_JOINT_MAX];
    u32 count = 0u;
    u32 kept = 0u;
    u32 j;
    u32 b;

    inst->joint_count = 0u;
    if ((root == NULL) || (root == DOBJ_PARENT_NULL) ||
        (binding_count == 0u) || (binding_count > NDS_FTR_LEAN_ROOT_MAX))
    {
        return FALSE;
    }
    memset(joints, 0, sizeof(joints));
    memset(parents, 0xff, sizeof(parents));
    if ((ndsRendererAdapterCollectFighterTopology(
             root, 0xffu, joints, parents, &count) == FALSE) ||
        (count == 0u) || (count > NDS_RENDERER_NATIVE_FIGHTER_JOINT_MAX))
    {
        return FALSE;
    }
    memset(binding_of, 0xff, sizeof(binding_of));
    memset(needed, 0, sizeof(needed));
    memset(depth_of, 0, sizeof(depth_of));
    inst->alias_dst = 0xffu;
    inst->alias_src = 0xffu;
    for (j = 0u; j < count; j++)
    {
        DObj *want_parent = (parents[j] == 0xffu) ?
            DOBJ_PARENT_NULL : joints[parents[j]];

        if ((joints[j] == NULL) ||
            ((parents[j] != 0xffu) && ((u32)parents[j] >= j)) ||
            (joints[j]->parent != want_parent))
        {
            return FALSE;
        }
    }
    for (b = 0u; b < binding_count; b++)
    {
        for (j = 0u; j < count; j++)
        {
            if (joints[j] == bindings[b])
            {
                break;
            }
        }
        if (j >= count)
        {
            return FALSE;
        }
        if (binding_of[j] != 0xffu)
        {
            /* A costume accessory (Pikachu's hat, Jigglypuff's bow) is a
             * second list under the joint its parts belong to
             * (ndsFighterDisplayContractSelectDL): the same world, so the
             * root takes the first root's after the compose
             * (ndsFtrLeanApplyAlias). Refusing it sent every hatted fighter
             * down the old path every frame -- four Pikachus drew at 15 FPS
             * (owner 2026-10-05). One such pair is all a costume makes. */
            if (inst->alias_dst != 0xffu)
            {
                return FALSE;
            }
            inst->alias_dst = (u8)b;
            inst->alias_src = binding_of[j];
            continue;
        }
        binding_of[j] = (u8)b;
    }
    for (j = count; j-- > 0u;)
    {
        if (binding_of[j] != 0xffu)
        {
            needed[j] = 1u;
        }
        if ((needed[j] != 0u) && (parents[j] != 0xffu))
        {
            needed[parents[j]] = 1u;
        }
    }
    for (j = 0u; j < count; j++)
    {
        NDSFtrLeanJoint *out;

        if (needed[j] == 0u)
        {
            continue;
        }
        /* Depth in the kept tree (a kept joint's parent is kept). */
        depth_of[j] = (parents[j] == 0xffu) ? 0u :
            (u8)(depth_of[parents[j]] + 1u);
        if (depth_of[j] >= NDS_FTR_LEAN_DEPTH_MAX)
        {
            return FALSE;
        }
        out = &inst->joints[kept++];
        out->dobj = joints[j];
        out->parent = joints[j]->parent;
        out->depth = depth_of[j];
        out->binding = binding_of[j];
        out->local_kind = (u8)ndsFtrLeanLocalKind(joints[j]);
        out->pad = 0u;
    }
    inst->joint_count = (u8)kept;
    return (kept != 0u) ? TRUE : FALSE;
}

/* TRUE when the instance's table is the one ndsFtrLeanBuildJoints would make for
 * its new plan: the same joints carry the roots, under the same parents. Most
 * events give a joint another list and move none (2026-12-23: 8.5K ticks an event
 * to find that out by making the table again). A joint that a hidden part took
 * the place of has its class: every joint of a fighter is made with the one
 * transform (0x4B: ftmanager.c:762, ftmain.c:4198). */
static s32 __attribute__((noinline))
ndsFtrLeanJointsStand(const NDSFtrLeanInstance *inst, const DObj *root,
                      u32 count)
{
    DObj *const *const bindings = inst->matrix_dobjs;
    u32 bound = 0u;
    u32 i;

    if ((inst->joint_count == 0u) || (inst->root != root) ||
        (inst->heap_gen != gNdsTaskmanHeapGeneration))
    {
        return FALSE;
    }
    for (i = 0u; i < inst->joint_count; i++)
    {
        const NDSFtrLeanJoint *const joint = &inst->joints[i];

        if (joint->dobj->parent != joint->parent)
        {
            return FALSE;
        }
        if (joint->binding != 0xffu)
        {
            if ((joint->binding >= count) ||
                (bindings[joint->binding] != joint->dobj))
            {
                return FALSE;
            }
            bound |= 1u << joint->binding;
        }
    }
    if (inst->alias_dst != 0xffu)
    {
        if ((inst->alias_dst >= count) || (inst->alias_src >= count) ||
            (bindings[inst->alias_dst] != bindings[inst->alias_src]))
        {
            return FALSE;
        }
        bound |= 1u << inst->alias_dst;
    }
    return (bound == ((1u << count) - 1u)) ? TRUE : FALSE;
}

/* ndsFtrLeanBuildJoints' alias root draws under its source root's world: its
 * LOAD4x3 parameters, and its Q20.12 world where the patch reads one (the
 * kernel writes a world only for a root in the mask). */
static void ndsFtrLeanApplyAlias(const NDSFtrLeanInstance *inst,
                                 u32 *const *mv_sites, u32 sites)
{
    u32 dst = inst->alias_dst;
    u32 src = inst->alias_src;

    if ((dst >= inst->root_count) || (src >= inst->root_count))
    {
        return;
    }
    if ((mv_sites[dst] != NULL) && (mv_sites[src] != NULL))
    {
        memcpy(mv_sites[dst], mv_sites[src], 12u * sizeof(u32));
    }
    if ((dst < 32u) && (src < 32u) && (((sites >> dst) & 1u) != 0u) &&
        (((sites >> src) & 1u) != 0u))
    {
        sNdsFtrLeanWorlds[dst] = sNdsFtrLeanWorlds[src];
    }
}

/* The per-root fields the recorder's key[3] folds in -- everything a list's
 * words depend on in the roots' inputs that no patch covers (prim, the colour
 * modulate and the light direction are patched): the root offset, the
 * display preamble's geometry / cycle / render mode, env colour and flags,
 * the config's initial geometry mode (the preamble's) and the material
 * count. */
static u32 ndsFtrLeanPreambleHash(const u8 *event_index,
                                  const u32 *root_offsets,
                                  const u8 *material_counts, u32 count)
{
    u32 h = 2166136261u;
    u32 i;

    for (i = 0u; i < count; i++)
    {
        const NDSRendererNativeFighterPreamble *pre =
            &sNdsFighterDisplayReplayPreambles[event_index[i]];

        h = (h ^ root_offsets[i]) * 16777619u;
        h = (h ^ (u32)pre->geometry_mode) * 16777619u;
        h = (h ^ (u32)pre->cycle_type) * 16777619u;
        h = (h ^ (u32)pre->render_mode) * 16777619u;
        h = (h ^ (u32)pre->env_color) * 16777619u;
        h = (h ^ (u32)pre->flags) * 16777619u;
        h = (h ^ (u32)material_counts[i]) * 16777619u;
    }
    return h;
}

#if NDS_FTR_LEAN_LAB
/* Lab census: the last 16 distinct entry keys each slot selected, so a run
 * says how many events re-selected a state it had already drawn (what more
 * entries or variants could keep) against how many were new. */
#define NDS_FTR_LEAN_KEY_CENSUS 16u
static u32 sNdsFtrLeanKeySeen[GMCOMMON_PLAYERS_MAX][NDS_FTR_LEAN_KEY_CENSUS];
static u32 sNdsFtrLeanKeySeenCount[GMCOMMON_PLAYERS_MAX];

static void ndsFtrLeanKeyCensus(u32 slot, u32 row, const u32 *key)
{
    u32 h = 2166136261u;
    u32 i;

    for (i = 0u; i < NDS_FTR_LEAN_KEY_WORDS; i++)
    {
        h = (h ^ key[i]) * 16777619u;
    }
    gNdsFtrLean.key_events++;
    if (row < NDS_FTR_LEAN_KINDS)
    {
        gNdsFtrLean.k_key_events[row]++;
    }
    for (i = 0u; i < sNdsFtrLeanKeySeenCount[slot]; i++)
    {
        if (sNdsFtrLeanKeySeen[slot][i] == h)
        {
            gNdsFtrLean.key_seen_before++;
            if (row < NDS_FTR_LEAN_KINDS)
            {
                gNdsFtrLean.k_key_seen_before[row]++;
            }
            return;
        }
    }
    gNdsFtrLean.key_distinct++;
    if (sNdsFtrLeanKeySeenCount[slot] < NDS_FTR_LEAN_KEY_CENSUS)
    {
        sNdsFtrLeanKeySeen[slot][sNdsFtrLeanKeySeenCount[slot]++] = h;
    }
}
#endif

/* The watch list: every MObj of the drawn roots whose material animation is
 * live, with its animation hash now. More than the list holds proves the whole
 * identity on every draw instead. */
static void ndsFtrLeanBuildWatch(NDSFtrLeanInstance *inst, u32 count)
{
    u32 n = 0u;
    u32 i;

    for (i = 0u; i < count; i++)
    {
        const DObj *dobj = inst->material_dobjs[i];
        const MObj *mobj;

        for (mobj = (dobj != NULL) ? dobj->mobj : NULL; mobj != NULL;
             mobj = mobj->next)
        {
            if (mobj->anim_wait == AOBJ_ANIM_NULL)
            {
                continue;
            }
            if (n >= NDS_FTR_LEAN_WATCH_MAX)
            {
                inst->watch_count = NDS_FTR_LEAN_WATCH_ALL;
                return;
            }
            inst->watch[n] = mobj;
            inst->watch_hash[n] = ndsRendererAdapterMaterialAnimHash(mobj);
            n++;
        }
    }
    inst->watch_count = (u8)n;
}

/* A status change that leaves the drawn roots exactly as they were: every
 * root's display-contract event, DL, matrix and material DObj are the ones
 * the active entry was selected for, so the plan the event path would resolve
 * is this one and the entry stays. The identity and the preambles are then
 * re-proven in full on this draw (the status change may have moved them); the
 * kernel's link check covers any re-parenting. */
static s32 ndsFtrLeanRetuple(u32 slot, FTStruct *fp, NDSFtrLeanInstance *inst)
{
    NDSFighterDLAllDrawCollection live;
    u32 i;

    ndsFighterCollectAllDObjsWithDL(fp->joints[nFTPartsJointTopN], &live);
    ndsFighterCollectStripFoxGunSidecar(fp, &live);
    if (live.selected_count != inst->root_count)
    {
        return FALSE;
    }
    for (i = 0u; i < inst->root_count; i++)
    {
        const NDSFighterDisplayContractEvent *event;

        if (live.indices[i] != (u32)inst->event_index[i])
        {
            return FALSE;
        }
        event = &sNdsFighterDisplayReplayEvents[live.indices[i]];
        if ((event->dl != inst->root_dl[i]) ||
            (event->matrix_dobj != inst->matrix_dobjs[i]) ||
            (event->material_dobj != inst->material_dobjs[i]))
        {
            return FALSE;
        }
    }
    inst->status_gen = sNdsFighterStatusGeneration[slot];
    inst->reprove = 1u;
    inst->pre_serial = 0u;
    inst->patch_serial = 0u;
    /* A status change may add or drop DObjs that draw nothing (the drawn
     * collection above is unchanged), which moves the kept joints' child and
     * sibling links but no drawn world. Re-parenting a kept joint is the
     * kernel's to refuse. */
    NDS_FTR_LEAN_CTR(gNdsFtrLean.retuples++);
    return TRUE;
}

/* Every VS kind (slice 6), any detail, native production mode; since
 * 2026-10-05 the 1P scenes' Demo actors too, on the scratch slot
 * (ndsFtrLeanTransientDraw). */
static u32 ndsFtrLeanEligible(FTStruct *fp, u32 *owner_slot)
{
    u32 kind;

    if (ndsFighterGetNativeOwnerSlot(fp, owner_slot) == FALSE)
    {
        return NDS_FTR_LEAN_KIND_NONE;
    }
    kind = NDS_FTR_LEAN_OWNER_KIND(*owner_slot);
    if ((kind == NDS_FTR_LEAN_KIND_NONE) ||
        ((gNdsRendererFastRunMode !=
          NDS_RENDERER_FAST_RUN_NATIVE_FIGHTER_OWNER_PRODUCTION) &&
         (gNdsRendererFastRunMode !=
          NDS_RENDERER_FAST_RUN_NATIVE_COMPLETE_STAGE)))
    {
        return NDS_FTR_LEAN_KIND_NONE;
    }
    return kind;
}

/* The draw's per-frame production inputs: exactly the fields
 * ndsRendererAdapterRefreshNativePacketInputs refreshes (the primed
 * root->config already points at its config). */
static void ndsFtrLeanRefreshInputs(const NDSFtrLeanInstance *inst,
                                    u32 color_modulate)
{
    u32 i;

    if (sNdsRendererAdapterProductionInputsPrimed == FALSE)
    {
        ndsRendererAdapterPrimeProductionInputs(
            &sNdsRendererAdapterNativeOwnerWorkspace);
    }
    for (i = 0u; i < inst->root_count; i++)
    {
        NDSRendererNativeFighterRoot *input =
            &sNdsRendererAdapterNativeOwnerWorkspace.production_roots[i];
        NDSRendererConfig *config =
            &sNdsRendererAdapterNativeOwnerWorkspace.production_configs[i];
        const NDSRendererNativeFighterPreamble *preamble =
            &sNdsFighterDisplayReplayPreambles[inst->event_index[i]];

        config->initial_geometry_mode = preamble->geometry_mode;
        config->color_modulate = color_modulate;
        input->root_offset = inst->root_offsets[i];
        input->material_count = inst->material_counts[i];
        input->preamble = preamble;
        input->modelview_matrix = &sNdsFtrLeanWorlds[i];
        input->projection_matrix = &sNdsFtrLeanProjection;
        input->gx_valid = 0u;
        input->gx_locals = NULL;
        input->gx_seed = NULL;
        input->gx_local_count = 0u;
        input->gx_parent_slot = (u8)NDS_RENDERER_FIGHTER_GX_SLOT_NONE;
        input->gx_store_slot = (u8)NDS_RENDERER_FIGHTER_GX_SLOT_NONE;
        input->gx_seed_is_identity = 0u;
    }
}

/* Slice 5: the per-draw patch view (NDSFtrLeanPatchView) -- the draw's replay
 * preambles through the instance's event indices, the colour modulate, P's
 * source projection and the binding worlds. */
/* BUGS.md (owner): a fighter knocked off the top that falls toward the
 * camera must draw over all of the stage. ftCommonDeadUpFallSetStatus puts
 * it on DL link 19, which the battle camera draws last (gmcamera.c), after
 * the stage's no-Z foreground layers; the DS paints those layers at depths
 * nearer than any source depth (the renderer's foreground painter band), so
 * this fighter's depths go to the band's nearest NDS_FTR_LEAN_FRONT_DEPTH_BAND
 * units, which the painter leaves to it. The window of view depth
 * NDS_FTR_LEAN_FRONT_REACH game units either side of its TopN is mapped onto
 * [-4095, -4097 + band] (z/w, 1/4096) by clip z' = s z + t w (column 2 of the
 * DS's row-vector matrix; w, column 3, is view depth with a 4096-long
 * gradient): its own ordering kept at about 7 units a depth step. Mapping
 * all of [-1, 1] there left the whole fighter in one depth step and it
 * fought itself (lab, 2026-10-14). Integer math (fixed only, owner
 * 2026-10-05); a window it cannot form keeps the camera's projection. */
#define NDS_FTR_LEAN_FRONT_REACH 400
static NDSRendererMatrix20p12 sNdsFtrLeanProjectionFront;

static const NDSRendererMatrix20p12 * __attribute__((noinline, cold))
ndsFtrLeanFrontProjection(const NDSRendererMatrix20p12 *m, const FTStruct *fp)
{
    const DObj *topn = fp->joints[nFTPartsJointTopN];
    const s64 lo = 1 - 4096;
    const s64 hi = NDS_FTR_LEAN_FRONT_DEPTH_BAND - 1 - 4096;
    s64 p[3];
    s64 reach = NDS_FTR_LEAN_FRONT_REACH;
    s64 w0, zn, wn, zf, wf, zcn, zcf, sq, tq;
    u32 r;

    if (topn == NULL)
    {
        return m;
    }
    p[0] = ndsF32ToFixed(topn->translate.vec.f.x, 0u);
    p[1] = ndsF32ToFixed(topn->translate.vec.f.y, 0u);
    p[2] = ndsF32ToFixed(topn->translate.vec.f.z, 0u);
    w0 = (p[0] * m->m[0][3]) + (p[1] * m->m[1][3]) + (p[2] * m->m[2][3]) +
         m->m[3][3];
    if ((w0 >> 12) < (2 * reach))
    {
        reach = (w0 >> 12) / 2;
    }
    if (reach < 16)
    {
        return m;
    }
    /* p -/+ reach along the view axis: w's gradient over its 4096 length. */
    zn = wn = zf = wf = 0;
    for (r = 0u; r < 3u; r++)
    {
        s64 d = (reach * m->m[r][3]) >> 12;

        zn += (p[r] - d) * m->m[r][2];
        wn += (p[r] - d) * m->m[r][3];
        zf += (p[r] + d) * m->m[r][2];
        wf += (p[r] + d) * m->m[r][3];
    }
    zn += m->m[3][2];
    wn += m->m[3][3];
    zf += m->m[3][2];
    wf += m->m[3][3];
    if ((wn <= 0) || (wf <= 0))
    {
        return m;
    }
    zcn = (zn << 12) / wn;
    zcf = (zf << 12) / wf;
    if (zcf <= zcn)
    {
        return m;
    }
    sq = ((hi - lo) << 12) / (zcf - zcn);
    tq = lo - ((sq * zcn) >> 12);
    sNdsFtrLeanProjectionFront = *m;
    for (r = 0u; r < 4u; r++)
    {
        sNdsFtrLeanProjectionFront.m[r][2] = (s32)(
            ((sq * (s64)m->m[r][2]) + (tq * (s64)m->m[r][3])) >> 12);
    }
    return &sNdsFtrLeanProjectionFront;
}

static void ndsFtrLeanView(NDSFtrLeanPatchView *view,
                           const NDSFtrLeanInstance *inst, u32 color_modulate,
                           const FTStruct *fp)
{
    view->preambles = sNdsFighterDisplayReplayPreambles;
    view->event_index = inst->event_index;
    view->root_count = inst->root_count;
    view->modulate = color_modulate;
    view->projection = (fp == sNdsFighterMagnifyFp) ?
        &sNdsFighterMagnifyProjection :
        ((fp->dl_link == 19u) ?
         ndsFtrLeanFrontProjection(&sNdsFtrLeanProjection, fp) :
         &sNdsFtrLeanProjection);
    view->worlds = sNdsFtrLeanWorlds;
}

/* Materialize `key`'s list into `*entry` from the plan the event path just
 * resolved: the production inputs' remaining fields and the draw's initial
 * renderer state, seeded as the old path seeds its own
 * (ndsFighterMarioFoxDLAllDrawForSlot). Returns 0 or a decline reason.
 *
 * Slice 6: a list that outgrows an entry (Capacity) is materialized again
 * WIDE -- entry 0 over the slot's whole region, *entry set to 0 -- when
 * `allow_wide` (route 1's event path; never the lab verify, whose held list
 * the wide list would overwrite). A slot whose high-detail list went wide
 * once goes wide directly (wide_high). The walk mutates the renderer state,
 * so each walk starts from a fresh seed. */
/* What a slot's walks learned (2026-10-12); a walk is a whole
 * materialization. Per key (walk_memo, 16 a slot): the corner format its
 * list took -- 1 + 0 VTX_16, 1 VTX_10, 2 VTX_10 at half scale -- and that it
 * went wide, under a 24-bit tag of the key, so a list materialized again
 * walks once (four Meta Knights' lists walked two or three times each:
 * VTX_10 declined, then Capacity). Per detail (walk): the model has corners
 * that need half scale, or a list of the slot took it, so a new key starts
 * there. A slot-wide VTX_16 or width
 * would put every later list on the larger format: that cost Meta Knight
 * +88K at P95. A tag that collides only picks a first format the ladder
 * still proves. */
#define NDS_FTR_LEAN_WALK_HALF(low) ((low) ? 2u : 1u)
#define NDS_FTR_LEAN_WALK_SEEN(low) ((low) ? 8u : 4u)  /* its model was asked */
#define NDS_FTR_LEAN_WALK_MODE_MASK 3u
#define NDS_FTR_LEAN_WALK_WIDE 4u
#define NDS_FTR_LEAN_WALK_TAG_MASK 0xffffff00u

/* An MObj's material words -- MObjSub, then the texture ids, lfrac and the
 * palette id that follow it -- folded into an entry key's word 0: the inputs
 * ndsRendererAdapterBuildNativeMaterialSnapshot builds a row from. */
_Static_assert((offsetof(MObj, palette_id) + sizeof(f32)) -
                   offsetof(MObj, sub) == 33u * sizeof(u32),
               "an MObj's material words are MObjSub and the three after it");
u32 gNdsFtrLeanRootMaterialKey[NDS_FTR_LEAN_ROOT_MAX];
u32 gNdsFtrLeanRootGeometryKey[NDS_FTR_LEAN_ROOT_MAX];

/* Word 30 is the pair of picture numbers, 32 the palette's: what a material
 * shows, apart from what it is (`geometry`, folded first). */
_Static_assert((offsetof(MObj, texture_id_curr) - offsetof(MObj, sub) ==
                    30u * sizeof(u32)) &&
                   (offsetof(MObj, lfrac) - offsetof(MObj, sub) ==
                    31u * sizeof(u32)) &&
                   (offsetof(MObj, palette_id) - offsetof(MObj, sub) ==
                    32u * sizeof(u32)),
               "a material's picture words");

/* (ARM and by hand off -Os: 52 materials an event for two fighters, 325 ticks
 * each in Thumb.) */
static u32 __attribute__((noinline, target("arm"), optimize("O2")))
ndsFtrLeanMaterialContent(const MObj *mobj, u32 *geometry)
{
    const u32 *w = (const u32 *)(const void *)&mobj->sub;
    u32 h = 2166136261u;
    u32 i;

    for (i = 0u; i < 30u; i++)
    {
        h = (h ^ w[i]) * 16777619u;
    }
    h = (h ^ w[31]) * 16777619u;
    *geometry = h;
    h = (h ^ w[30]) * 16777619u;
    return (h ^ w[32]) * 16777619u;
}

/* The material rows of the plan's roots in `roots` (bit i: root i), for a list
 * about to be materialized: each row rebuilt where its key moved (the old path's
 * own key: MObj, heap generation, animation hash), then validated. 0 or a
 * decline. */
static u32 __attribute__((noinline, cold, optimize("Os")))
ndsFtrLeanBuildRows(const NDSFtrLeanInstance *inst, u32 count, u32 roots)
{
    u32 i;

    sNdsRendererAdapterMaterialRowsUsed = 1u;
    for (i = 0u; i < count; i++)
    {
        if ((roots & (1u << i)) == 0u)
        {
            continue;
        }
        {
            const u32 row = sNdsRendererAdapterNativeOwnerMaterialRows[i];
            NDSRendererNativeMaterial *rows =
                sNdsRendererAdapterNativeOwnerMaterials[row];
            NDSRendererAdapterMaterialKey *keys =
                sNdsRendererAdapterNativeOwnerMaterialKeys[row];
            const MObj *mobj;
            u32 n = 0u;

            for (mobj = (inst->material_dobjs[i] != NULL) ?
                     inst->material_dobjs[i]->mobj : NULL;
                 mobj != NULL; mobj = mobj->next)
            {
                const u32 hash = ndsRendererAdapterMaterialAnimHash(mobj);

                if (n >= NDS_RENDERER_ADAPTER_NATIVE_MATERIAL_MAX)
                {
                    return nNDSFtrLeanDeclineMaterial;
                }
                /* The row's key (2026-10-06), as the old path keeps it: a row
                 * entry built from this MObj with these complete inputs this
                 * heap generation holds the snapshot a build would make, bit for
                 * bit (the build is a pure function of the hashed inputs; this
                 * one does not advance the texture ids, so the hash is the
                 * MObj's before and after). */
                if ((keys[n].mobj != mobj) ||
                    (keys[n].heap_generation != gNdsTaskmanHeapGeneration) ||
                    (keys[n].hash != hash))
                {
                    if (ndsRendererAdapterBuildNativeMaterialSnapshot(
                            (MObj *)mobj, &rows[n], FALSE, NULL, NULL) == FALSE)
                    {
                        keys[n].mobj = NULL;
                        return nNDSFtrLeanDeclineMaterial;
                    }
                    keys[n].mobj = mobj;
                    keys[n].heap_generation = gNdsTaskmanHeapGeneration;
                    keys[n].hash = hash;
                }
                n++;
            }
            if ((n != inst->material_counts[i]) ||
                (ndsRendererAdapterValidateNativeOwnerMaterials(rows, n) == FALSE))
            {
                return nNDSFtrLeanDeclineMaterial;
            }
        }
    }
    return 0u;
}

static u32 ndsFtrLeanWalkTag(const u32 *key)
{
    u32 h = 0x9e3779b9u;
    u32 i;

    for (i = 0u; i < NDS_FTR_LEAN_KEY_WORDS; i++)
    {
        h = (h ^ key[i]) * 0x01000193u;
        h ^= h >> 15;
    }
    return h & NDS_FTR_LEAN_WALK_TAG_MASK;
}

/* The inputs a materialization or a look's walk reads beyond what
 * ndsFtrLeanRefreshInputs sets. */
static void ndsFtrLeanSetInputs(const NDSFtrLeanInstance *inst, u32 count)
{
    NDSRendererAdapterNativeOwnerWorkspace *ws =
        &sNdsRendererAdapterNativeOwnerWorkspace;
    u32 i;

    for (i = 0u; i < count; i++)
    {
        NDSRendererNativeFighterRoot *input = &ws->production_roots[i];
        NDSRendererConfig *config = &ws->production_configs[i];

        /* ndsRendererAdapterBuildNativeProductionInputs' remaining fields;
         * texture data resolves through loaded-file pointers, so no DL
         * resolver is needed. */
        config->initial_projection = &sNdsFtrLeanProjection;
        config->initial_modelview = &sNdsFtrLeanWorlds[i];
        config->user = NULL;
        input->asset_base = inst->root_base[i];
        input->materials = sNdsRendererAdapterNativeOwnerMaterials[
            sNdsRendererAdapterNativeOwnerMaterialRows[i]];
        input->gx_modelview_mirror_valid = 0u;
    }
}

/* The draw's initial renderer state, seeded exactly as the old path seeds its
 * own (ndsFighterMarioFoxDLAllDrawForSlot). */
static void ndsFtrLeanSeedStats(NDSRendererStats *stats)
{
    ndsRendererInitStats(stats);
    if (sNdsFighterDisplayContractPlayback != FALSE)
    {
        stats->geometry_mode = sNdsFighterDisplayContract.geometry_mode;
        stats->prim_color = sNdsFighterDisplayContract.prim_color;
        stats->env_color = sNdsFighterDisplayContract.env_color;
        if (sNdsFighterDisplayContract.light_valid != 0u)
        {
            stats->light_dir_x = sNdsFighterDisplayContract.light.l.dir[0];
            stats->light_dir_y = sNdsFighterDisplayContract.light.l.dir[1];
            stats->light_dir_z = sNdsFighterDisplayContract.light.l.dir[2];
            stats->light_dir_mask = 1u;
        }
        ndsFighterDisplayContractSeedMaterialLights(stats);
    }
}

/* A state that only shows other pictures: the code of the active list with
 * them, or NDS_FTR_LEAN_ENTRY_NONE. */
static u32 __attribute__((noinline, cold, optimize("Os")))
ndsFtrLeanEventLooks(u32 slot, const NDSFtrLeanInstance *inst, const u32 *key,
                     u32 count, u32 owner_slot, u32 use_low_detail,
                     const NDSRelocLoadedFile *owner_file)
{
    const NDSRendererNativeFighterRoot *inputs =
        sNdsRendererAdapterNativeOwnerWorkspace.production_roots;
    NDSRendererStats stats;
    u32 missing;

    ndsFtrLeanSetInputs(inst, count);
    missing = ndsFtrLeanPlanLooks(slot, key, inputs, count, owner_slot,
                                  use_low_detail, owner_file->data, &stats);
    if (missing == NDS_FTR_LEAN_NO_LOOKS)
    {
        return NDS_FTR_LEAN_ENTRY_NONE;
    }
    if (missing != 0u)
    {
        if (ndsFtrLeanBuildRows(inst, count, missing) != 0u)
        {
            return NDS_FTR_LEAN_ENTRY_NONE;
        }
        ndsFtrLeanSeedStats(&stats);
        ndsRendererProfileSetOwner(ndsFighterNativeOwnerProfileId(owner_slot));
        ndsFtrLeanWalkLooks(missing, inputs, count, owner_file->data, &stats);
        ndsRendererProfileSetOwner(NDS_RENDERER_PROFILE_OWNER_NONE);
    }
    return ndsFtrLeanShowLooks(slot, key);
}

static u32 __attribute__((noinline, cold, optimize("Os")))
ndsFtrLeanRowsBuild(NDSFtrLeanRows *rows, u32 roots)
{
    const u32 need = roots & ~rows->have;
    const u32 reason = (need != 0u) ?
        ndsFtrLeanBuildRows(rows->plan, rows->count, need) : 0u;

    if (reason == 0u)
    {
        rows->have |= need;
    }
    return reason;
}

/* The one fighter whose every list outgrows an entry, at either detail:
 * Palutena, 3,698 words against 3,228. To find that out took a walk over all of
 * her, 480K ticks, before the one that counts. (Every fighter played, one on one
 * and four at once, 2026-12-22. A list that outgrows it now and then finds out by
 * itself, once a battle: it is begun again, and copies what the first walk
 * made.) */
static inline u32 ndsFtrLeanOwnerIsWide(u32 owner_slot)
{
#if NDS_P4_PALUTENA
    return (owner_slot == NDS_P4_RENDERER_OWNER_SLOT(NDS_P4_CONTENT_PALUTENA)) ?
        TRUE : FALSE;
#else
    (void)owner_slot;
    return FALSE;
#endif
}

static u32 __attribute__((noinline, cold, optimize("Os")))
ndsFtrLeanMaterializeFor(u32 slot, u32 *entry, const u32 *key, u32 count,
                         u32 owner_slot, u32 use_low_detail,
                         const NDSRelocLoadedFile *owner_file, u32 allow_wide)
{
    NDSRendererAdapterNativeOwnerWorkspace *ws =
        &sNdsRendererAdapterNativeOwnerWorkspace;
    /* Slice 5: the materializer's renderer state is this call's own (it was
     * a 1,300 B static); the old path's DrawForSlot keeps the same block on
     * its stack at the same depth. */
    NDSFtrLeanInstance *inst = &sNdsFtrLeanInstances[slot];
    NDSFtrLeanRows rows = { 0u, ndsFtrLeanRowsBuild, inst, count };
    NDSRendererStats stats;
    u32 reason;
    u32 wide;
    u32 mode;
    u32 tag;
    u32 memo = 0u;
    u32 at;
    u32 t1;

    ndsFtrLeanSetInputs(inst, count);
    tag = ndsFtrLeanWalkTag(key);
    for (at = 0u; at < NDS_FTR_LEAN_WALK_MEMO; at++)
    {
        if ((inst->walk_memo[at] != 0u) &&
            ((inst->walk_memo[at] & NDS_FTR_LEAN_WALK_TAG_MASK) == tag))
        {
            memo = inst->walk_memo[at];
            break;
        }
    }
    wide = ((allow_wide != FALSE) &&
            ((ndsFtrLeanOwnerIsWide(owner_slot) != FALSE) ||
             ((use_low_detail == FALSE) && (inst->wide_high != 0u)) ||
             ((memo & NDS_FTR_LEAN_WALK_WIDE) != 0u))) ? TRUE : FALSE;
    if ((inst->walk & NDS_FTR_LEAN_WALK_SEEN(use_low_detail)) == 0u)
    {
        inst->walk |= (u8)(NDS_FTR_LEAN_WALK_SEEN(use_low_detail) |
                           ((ndsFtrLeanModelIsWide(owner_slot,
                                                   use_low_detail) != FALSE) ?
                                NDS_FTR_LEAN_WALK_HALF(use_low_detail) : 0u));
    }
    mode = ((memo & NDS_FTR_LEAN_WALK_MODE_MASK) != 0u) ?
        ((memo & NDS_FTR_LEAN_WALK_MODE_MASK) - 1u) :
        (((inst->walk & NDS_FTR_LEAN_WALK_HALF(use_low_detail)) != 0u) ?
             2u : 1u);
    ndsRendererProfileSetOwner(ndsFighterNativeOwnerProfileId(owner_slot));
    t1 = cpuGetTiming();
    for (;;)
    {
        u32 code;

        ndsFtrLeanSeedStats(&stats);
        ndsFtrLeanKeepDonor(slot, wide);
        if (wide != FALSE)
        {
            *entry = 0u;
        }
        code = ((wide != FALSE) ? NDS_FTR_LEAN_ENTRY_WIDE : *entry) |
            ((mode == 0u) ? NDS_FTR_LEAN_ENTRY_VTX16 :
             ((mode == 2u) ? NDS_FTR_LEAN_ENTRY_VTX10H : 0u)) |
            /* The lab verify arm's fresh list walks every root. */
            ((allow_wide == FALSE) ? NDS_FTR_LEAN_ENTRY_NOCOPY : 0u);
        reason = ndsFtrLeanRowsBuild(
            &rows, ndsFtrLeanPlan(slot, code, ws->production_roots, count,
                                  owner_slot, use_low_detail, owner_file->data,
                                  &stats));
        if (reason != 0u)
        {
            break;
        }
        reason = ndsFtrLeanMaterialize(
            slot, code, key, ws->production_roots, count, owner_slot,
            owner_file->data, &rows, &stats);
        if ((reason == nNDSFtrLeanDeclineVtx10) && (mode != 0u))
        {
            /* A corner past VTX_10: at half scale when range alone failed
             * at full scale, else VTX_16. */
            mode = ((mode == 1u) &&
                    (ndsFtrLeanLastVtxFail() == NDS_FTR_LEAN_VTX_FAIL_RANGE)) ?
                2u : 0u;
            continue;
        }
        if ((wide != FALSE) || (allow_wide == FALSE) ||
            (reason != nNDSFtrLeanDeclineCapacity))
        {
            break;
        }
        wide = TRUE;                /* Capacity: again, wide */
    }
    ndsFtrLeanKeepDone();
    if ((wide != FALSE) && (reason == 0u) && (use_low_detail == FALSE))
    {
        inst->wide_high = 1u;
    }
    if ((reason == 0u) && (allow_wide != FALSE))
    {
        if (mode == 2u)
        {
            inst->walk |= (u8)NDS_FTR_LEAN_WALK_HALF(use_low_detail);
        }
        if (at == NDS_FTR_LEAN_WALK_MEMO)
        {
            at = inst->walk_next;
            inst->walk_next = (u8)((at + 1u) % NDS_FTR_LEAN_WALK_MEMO);
        }
        inst->walk_memo[at] = tag | ((wide != FALSE) ? NDS_FTR_LEAN_WALK_WIDE :
                                     0u) | (mode + 1u);
    }
    NDS_FTR_LEAN_CTR(gNdsFtrLean.materialize_list_ticks +=
                         cpuGetTiming() - t1);
    ndsRendererProfileSetOwner(NDS_RENDERER_PROFILE_OWNER_NONE);
    (void)t1;
    return reason;
}

#if NDS_FTR_LEAN_LAB
/* Lab verify (slice 5, gNdsFtrLeanSlow bit 16): the plan a material event
 * keeps -- the instance's -- against the plan the resolve just returned for
 * the same draw. TRUE when both name the same roots (contract events, root
 * offsets, display lists, material counts), the same matrix and material
 * DObjs, the same file and the same program. */
static s32 __attribute__((noinline, cold, optimize("Os")))
ndsFtrLeanVerifyPlan(const NDSFtrLeanInstance *inst,
                     const NDSFighterDLAllDrawCollection *collection,
                     const NDSRendererAdapterNativeOwnerWorkspace *ws,
                     u32 count, u32 program,
                     const NDSRelocLoadedFile *owner_file)
{
    u32 bad[3] = { 0u, 0u, 0u };
    u32 i;

    if ((count != inst->root_count) || (program != inst->program) ||
        (owner_file != inst->owner_file))
    {
        bad[0] = 1u;
    }
    for (i = 0u; (bad[0] == 0u) && (i < count); i++)
    {
        const NDSFighterDisplayContractEvent *event =
            &sNdsFighterDisplayReplayEvents[collection->indices[i]];

        if (((u32)inst->event_index[i] != (u32)collection->indices[i]) ||
            (inst->root_offsets[i] != ws->root_offsets[i]) ||
            ((u32)inst->material_counts[i] != ws->material_counts[i]) ||
            (inst->root_dl[i] != event->dl))
        {
            bad[1] = 1u;
        }
        if ((inst->matrix_dobjs[i] != ws->matrix_bindings[i]) ||
            (inst->material_dobjs[i] != ws->material_dobjs[i]))
        {
            bad[2] = 1u;
        }
    }
    gNdsFtrLean.verify_plan_runs++;
    for (i = 0u; i < 3u; i++)
    {
        gNdsFtrLean.verify_plan_mismatch[i] += bad[i];
    }
    return ((bad[0] | bad[1] | bad[2]) == 0u) ? TRUE : FALSE;
}
#endif

/* The event path's resolve: the plan the old path would resolve for this
 * draw's display contract (the same resolver, program selection and
 * validator), written into the instance's plan rows. The DObj collection is
 * this call's own, so it is off the event's frame while the materializer runs
 * below that frame (P8 S3: the hot stack's deepest reach). `*reuse_plan` is
 * set only by a lab verify arm whose kept plan differs. Returns 0 or a decline
 * reason. */
static u32 __attribute__((noinline, cold, optimize("Os")))
ndsFtrLeanEventResolve(u32 slot, FTStruct *fp, NDSFtrLeanInstance *inst,
                       u32 owner_slot, u32 use_low_detail, u32 *reuse_plan,
                       u32 *count_out, u32 *program_out,
                       NDSRelocLoadedFile **owner_file_out)
{
    NDSRendererAdapterNativeOwnerWorkspace *ws =
        &sNdsRendererAdapterNativeOwnerWorkspace;
    NDSFighterDLAllDrawCollection collection;
    NDSRelocLoadedFile *owner_file = NULL;
    u32 expected_asset_id = ndsFighterNativeOwnerModelAssetId(owner_slot);
    u32 tried = 0u;
    u32 program;
    u32 count;
    u32 i;

    ndsFighterCollectAllDObjsWithDL(fp->joints[nFTPartsJointTopN],
                                    &collection);
    ndsFighterCollectStripFoxGunSidecar(fp, &collection);
    if ((ndsFighterDrawPlanResolve(owner_slot, expected_asset_id,
                                   &collection, ws, &owner_file) !=
         nNDSFighterDrawPlanOk) ||
        (owner_file == NULL) || (owner_file->data == NULL))
    {
        return nNDSFtrLeanDeclinePlan;
    }
    count = collection.selected_count;
    if ((count == 0u) || (count > NDS_FTR_LEAN_ROOT_MAX))
    {
        return nNDSFtrLeanDeclineRoots;
    }
    for (i = 0u; i < count; i++)
    {
        if ((collection.indices[i] > 0xffu) ||
            (ws->material_counts[i] > 0xffu))
        {
            return nNDSFtrLeanDeclineRoots;
        }
    }
    NDS_FTR_LEAN_EVENT_PART(0u, ev_mark);
    program = ndsRendererNativeFighterSelectRootProgram(
        owner_slot, use_low_detail, ws->root_offsets, count, &tried);
    if (program == 0xffu)
    {
        program = 0u;
    }
    ndsRendererNativeFighterSetRootProgram(owner_slot, program);
    if (ndsRendererAdapterValidateNativeOwnerCached(
            owner_slot, slot, use_low_detail, owner_file, count,
            ws->root_offsets, ws->material_counts) == FALSE)
    {
        return nNDSFtrLeanDeclineValidate;
    }
    NDS_FTR_LEAN_EVENT_PART(1u, ev_mark);
#if NDS_FTR_LEAN_LAB
    /* Reached with a kept plan only by the verify arm. */
    if ((*reuse_plan != FALSE) &&
        (ndsFtrLeanVerifyPlan(inst, &collection, ws, count, program,
                              owner_file) == FALSE))
    {
        *reuse_plan = FALSE;
    }
#endif
    (void)reuse_plan;
    /* The instance now describes this plan (the kernel, the patches and the
     * per-frame proofs read it); the entry below is selected for it. */
    inst->valid = 0u;
    inst->root_count = (u8)count;
    for (i = 0u; i < count; i++)
    {
        const NDSFighterDisplayContractEvent *event =
            &sNdsFighterDisplayReplayEvents[collection.indices[i]];

        inst->event_index[i] = (u8)collection.indices[i];
        inst->root_offsets[i] = ws->root_offsets[i];
        inst->material_counts[i] = (u8)ws->material_counts[i];
        inst->root_dl[i] = event->dl;
        inst->root_base[i] = (ws->loaded[i] != NULL) ?
            ws->loaded[i]->data : NULL;
        inst->matrix_dobjs[i] = ws->matrix_bindings[i];
        inst->material_dobjs[i] = ws->material_dobjs[i];
    }
    *count_out = count;
    *program_out = program;
    *owner_file_out = owner_file;
    return 0u;
}

/* The event path: the plan the old path would resolve for this draw's
 * display contract (the same resolver, program selection and validator),
 * the entry key from it, then the entry that holds that key's list or a new
 * list materialized from the templates -- no old-path draw, no recording.
 * Returns 0 or a decline reason.
 *
 * Slice 5, `reuse_plan`: a material event (the identity moved, and nothing
 * else did: the tuple, the status generation or a proven re-tuple, and no
 * rebind all held) keeps the instance's plan -- the same roots, display lists,
 * DObjs, file and program, which is what the resolve would return -- and
 * rebuilds only the material rows and the key. A held entry then takes the
 * draw; a key no entry holds, or a root whose MObj count moved, restarts as a
 * full event (the materializer needs the resolve's workspace). The slice 5
 * attribution priced a held-entry event at ~57K ticks, ~28K of it the
 * resolve, program + validate and joint-table steps this skips. The joint
 * table is kept as every event-free draw keeps it: the kernel proves each
 * kept joint's parent link per draw and rebuilds the table on a refusal.
 * The lab verify arm (gNdsFtrLeanSlow bit 16) resolves a kept plan anyway,
 * counts any difference (ndsFtrLeanVerifyPlan), then goes on exactly as the
 * kept plan would. */
static u32 __attribute__((noinline, cold, optimize("Os")))
ndsFtrLeanEvent(u32 slot, FTStruct *fp, NDSFtrLeanInstance *inst, u32 kind,
                u32 owner_slot, u32 use_low_detail, u32 color_modulate,
                u32 force_new, u32 reuse_plan)
{
    NDSRendererAdapterNativeOwnerWorkspace *ws =
        &sNdsRendererAdapterNativeOwnerWorkspace;
    NDSRelocLoadedFile *owner_file = NULL;
    NDSFtrLeanPatchView view;
    u32 key[NDS_FTR_LEAN_KEY_WORDS];
    u32 head_key = 0u;
    u32 program;
    u32 count;
    u32 entry;
    u32 code;
    u32 ident;
    u32 rr_key;
    u32 i;
    u32 row = slot & 3u;        /* counter row (NDS_FTR_LEAN_KINDS) */
    u32 materialized = 0u;
    u32 t0 = cpuGetTiming();
#if NDS_FTR_LEAN_LAB
    u32 reuse_check = ((reuse_plan != FALSE) &&
                       ((NDS_FTR_LEAN_SLOW_WORD() &
                         NDS_FTR_LEAN_SLOW_VERIFY) != 0u)) ? TRUE : FALSE;
#endif

restart:
    {
        sb32 body = ((owner_slot == 11u) &&
                     (ndsFighterKirbyTrioBodyActive(fp) != FALSE)) ?
            TRUE : FALSE;
        sb32 known = (ndsFighterKirbyTrioHeadKey(fp, &head_key) != FALSE) ?
            TRUE : FALSE;

        if ((body != FALSE) && (known == FALSE))
        {
            return nNDSFtrLeanDeclineKirbyHead;
        }
        if (known == FALSE)
        {
            head_key = 0u;
        }
        if ((reuse_plan != FALSE) && (head_key != inst->head_key))
        {
            reuse_plan = FALSE;
            NDS_FTR_LEAN_CTR(gNdsFtrLean.plan_reuse_restarts++);
        }
        ndsRendererNativeKirbyTrioSetHeadKey(head_key);
    }
#if NDS_FTR_LEAN_LAB
    if ((reuse_plan != FALSE) && (reuse_check == FALSE))
#else
    if (reuse_plan != FALSE)
#endif
    {
        count = inst->root_count;
        program = inst->program;
        owner_file = (NDSRelocLoadedFile *)inst->owner_file;
        ndsRendererNativeFighterSetRootProgram(owner_slot, program);
        goto rows;
    }
    {
        u32 reason = ndsFtrLeanEventResolve(
            slot, fp, inst, owner_slot, use_low_detail, &reuse_plan, &count,
            &program, &owner_file);

        if (reason != 0u)
        {
            return reason;
        }
    }
    /* The material rows (the old path's own storage and row mapping, built
     * from the live MObjs without advancing their texture ids) are what a
     * list takes its material words from, and a row is a pure function of
     * its MObj's material words (MObjSub, the texture ids, lfrac and the
     * palette id: ndsFtrLeanMaterialContent) -- so those words are the entry
     * key's word 0: a rebuilt MObj graph, or an animation that moved nothing
     * the rows carry, keeps its list. The rows themselves are built only for
     * a list this event materializes (ndsFtrLeanBuildRows, 2026-10-13): four
     * fighters' material DObjs share the 32 rows, so every event rebuilt
     * most of its own (Crash 36K ticks an event, 279 events in 1,200 frames,
     * 208 of them entry hits that never read a row). The instance holds the
     * plan's material DObjs and counts (just filled from the resolve, or
     * reused for a material event). */
rows:
    sNdsRendererAdapterMaterialRowClaimMask = 0u;
    key[0] = 2166136261u;
    /* ndsRendererAdapterMaterialIdentity's fold, taken here from the same
     * hashes the row keys need (same order: roots, then each chain). */
    ident = 2166136261u;
    for (i = 0u; i < count; i++)
    {
        const MObj *mobj;
        u32 root_key = 2166136261u;
        u32 root_geometry = 2166136261u;
        u32 n = 0u;

        sNdsRendererAdapterNativeOwnerMaterialRows[i] = (u8)
            ndsRendererAdapterMaterialRow(inst->material_dobjs[i], i);
        for (mobj = (inst->material_dobjs[i] != NULL) ?
                 inst->material_dobjs[i]->mobj : NULL;
             mobj != NULL; mobj = mobj->next)
        {
            u32 hash;
            u32 geometry;

            if (n >= NDS_RENDERER_ADAPTER_NATIVE_MATERIAL_MAX)
            {
                return nNDSFtrLeanDeclineMaterial;
            }
            hash = ndsRendererAdapterMaterialAnimHash(mobj);
            ident = (ident ^ hash) * 16777619u;
            ident ^= (u32)(uintptr_t)mobj;
            hash = ndsFtrLeanMaterialContent(mobj, &geometry);
            key[0] = (key[0] ^ hash) * 16777619u;
            root_key = (root_key ^ hash) * 16777619u;
            root_geometry = (root_geometry ^ geometry) * 16777619u;
            n++;
        }
        if ((n != inst->material_counts[i]) && (reuse_plan != FALSE))
        {
            /* The MObj chain moved under the reused plan: resolve it. */
            reuse_plan = FALSE;
            NDS_FTR_LEAN_CTR(gNdsFtrLean.plan_reuse_restarts++);
            goto restart;
        }
        if (n != inst->material_counts[i])
        {
            return nNDSFtrLeanDeclineMaterial;
        }
        key[0] = (key[0] ^ n) * 16777619u;
        /* The root's own material words, for its block key (ROOT BLOCKS in
         * nds_renderer_native_common.c, ndsFtrLeanRootKey). */
        gNdsFtrLeanRootMaterialKey[i] = (root_key ^ n) * 16777619u;
        gNdsFtrLeanRootGeometryKey[i] = (root_geometry ^ n) * 16777619u;
    }
    key[1] = (owner_slot & 0xffu) | ((use_low_detail & 1u) << 8) |
        ((slot & 3u) << 9) |
        (((((u32)fp->costume) | ((u32)fp->shade << 8)) & 0xffffu) << 11);
    key[2] = (u32)(uintptr_t)owner_file->data ^
        (owner_file->owner_generation * 0x9E3779B1u) ^
        (gNdsTaskmanHeapGeneration * 0x85EBCA77u);
    key[3] = ndsFtrLeanPreambleHash(inst->event_index, inst->root_offsets,
                                    inst->material_counts, count);
    key[4] = program | (count << 8);
    key[5] = head_key;
    ndsFtrLeanPacketNoteKind(slot, row);
#if NDS_FTR_LEAN_LAB
    ndsFtrLeanKeyCensus(slot, row, key);
#endif
    NDS_FTR_LEAN_EVENT_PART(2u, ev_mark);
    ndsFtrLeanRefreshInputs(inst, color_modulate);
    ndsFtrLeanView(&view, inst, color_modulate, fp);
    rr_key = ndsFtrLeanRerecordKey(ident, key, ws->production_roots, count);
    NDS_FTR_LEAN_EVENT_PART(3u, ev_mark);
    code = (force_new != FALSE) ? NDS_FTR_LEAN_ENTRY_NONE :
        ndsFtrLeanEntryFind(slot, key);
    if (code != NDS_FTR_LEAN_ENTRY_NONE)
    {
        NDS_FTR_LEAN_CTR(gNdsFtrLean.entry_hits++);
        if (ndsFtrLeanEntryActivate(slot, code) != FALSE)
        {
            /* A switch stands for the old path's re-record (its packet's
             * key moved): put the shade words where that record puts them. */
            ndsFtrLeanEntryResetShade(slot, &view);
            NDS_FTR_LEAN_CTR(gNdsFtrLean.entry_switches++);
        }
        else if ((inst->rerecord != 0u) || (inst->rr_key != rr_key))
        {
            /* The same list, but the old path re-records here (its packet
             * was invalidated -- a model part, a rebuilt MObj -- or its key
             * moved without moving this list's): the same derivation. */
            ndsFtrLeanEntryResetShade(slot, &view);
            NDS_FTR_LEAN_CTR(gNdsFtrLean.rerecord_resets++);
        }
#if NDS_FTR_LEAN_LAB
        if ((NDS_FTR_LEAN_SLOW_WORD() & NDS_FTR_LEAN_SLOW_VERIFY) != 0u)
        {
            /* Lab: the re-selected list against a fresh materialization of
             * the same key in the other entry. */
            u32 held = ndsFtrLeanEntryActiveIndex(slot);

            entry = ndsFtrLeanEntryVictim(slot);
            /* A wide list owns both halves: nothing to compare it in. */
            if ((held != NDS_FTR_LEAN_ENTRY_NONE) && (entry != held) &&
                (ndsFtrLeanEntryWide(slot, held) == FALSE) &&
                (ndsFtrLeanBuildRows(inst, count, 0xffffffffu) == 0u) &&
                (ndsFtrLeanMaterializeFor(slot, &entry, key, count,
                                          owner_slot, use_low_detail,
                                          owner_file, FALSE) == 0u))
            {
                ndsFtrLeanVerifyEntries(slot, held, entry);
            }
        }
#endif
        NDS_FTR_LEAN_EVENT_PART(4u, ev_mark);
    }
    else
    {
        u32 reason;
        u32 wide_hold;

        if (force_new == FALSE)
        {
            /* 2026-12-22: most new states are eyes. The active list takes the
             * other pictures' words, ~50K ticks, where a list of its own is
             * ~300K. */
            code = ndsFtrLeanEventLooks(slot, inst, key, count, owner_slot,
                                        use_low_detail, owner_file);
            if (code != NDS_FTR_LEAN_ENTRY_NONE)
            {
                (void)ndsFtrLeanEntryActivate(slot, code);
                ndsFtrLeanEntryResetShade(slot, &view);
#if NDS_TICK_HUD
                if (gNdsFtrLeanBlocksVerify == 2u)
                {
                    entry = ndsFtrLeanEntryVictim(slot);
                    if (ndsFtrLeanMaterializeFor(slot, &entry, key, count,
                                                 owner_slot, use_low_detail,
                                                 owner_file, FALSE) == 0u)
                    {
                        ndsFtrLeanLookCheck(slot, entry);
                    }
                }
#endif
                goto listed;
            }
        }
        entry = ndsFtrLeanEntryVictim(slot);
        code = ndsFtrLeanSpareTake(slot, entry, key);
        if ((code != NDS_FTR_LEAN_ENTRY_NONE) &&
            (ndsFtrLeanEntryActivate(slot, code) != FALSE))
        {
            /* The spare held this list: an entry switch, as above. */
            NDS_FTR_LEAN_CTR(gNdsFtrLean.entry_hits++);
            NDS_FTR_LEAN_CTR(gNdsFtrLean.entry_switches++);
            ndsFtrLeanEntryResetShade(slot, &view);
#if NDS_FTR_LEAN_LAB
            if ((NDS_FTR_LEAN_SLOW_WORD() & NDS_FTR_LEAN_SLOW_VERIFY) != 0u)
            {
                /* Lab: the spare's list against a fresh materialization of
                 * the same key in the other entry (as the hit path's). */
                u32 held = ndsFtrLeanEntryActiveIndex(slot);

                entry = ndsFtrLeanEntryVictim(slot);
                if ((held != NDS_FTR_LEAN_ENTRY_NONE) && (entry != held) &&
                    (ndsFtrLeanEntryWide(slot, held) == FALSE) &&
                    (ndsFtrLeanBuildRows(inst, count, 0xffffffffu) == 0u) &&
                    (ndsFtrLeanMaterializeFor(slot, &entry, key, count,
                                              owner_slot, use_low_detail,
                                              owner_file, FALSE) == 0u))
                {
                    ndsFtrLeanVerifyEntries(slot, held, entry);
                }
            }
#endif
            NDS_FTR_LEAN_EVENT_PART(4u, ev_mark);
            goto listed;
        }
        ndsFtrLeanNoteKeyMiss(slot, key);
        /* A wide list about to be materialized again in place keeps its
         * words for the learn below (2026-10-18). */
        wide_hold = ndsFtrLeanWideHoldBegin(slot);
        reason = ndsFtrLeanMaterializeFor(slot, &entry, key, count,
                                          owner_slot, use_low_detail,
                                          owner_file, TRUE);
        if (reason != 0u)
        {
            return reason;
        }
        materialized = 1u;
#if defined(NDS_LAB_LEAN_ROOT_CENSUS) && NDS_LAB_LEAN_ROOT_CENSUS
        ndsFtrLeanRootCensus(slot, entry);
#endif
        code = ndsFtrLeanLearnVariant(slot, entry);
        if (code != NDS_FTR_LEAN_ENTRY_NONE)
        {
            /* The held list now draws this state: its words moved as the
             * old path's re-record would move them. */
            (void)ndsFtrLeanEntryActivate(slot, code);
            ndsFtrLeanEntryResetShade(slot, &view);
        }
        else
        {
            if (wide_hold != FALSE)
            {
                ndsFtrLeanWideLearn(slot);
            }
            (void)ndsFtrLeanEntryActivate(slot, entry);
        }
#if NDS_FTR_LEAN_LAB
        {
            u32 ticks = cpuGetTiming() - t0;

            gNdsFtrLean.materialize_ticks += ticks;
            gNdsFtrLean.k_materialize_ticks[row] += ticks;
        }
#endif
        NDS_FTR_LEAN_EVENT_PART(5u, ev_mark);
    }
listed:
    inst->rr_key = rr_key;
    inst->rerecord = 0u;
    if ((reuse_plan == FALSE) &&
        (ndsFtrLeanJointsStand(inst, fp->joints[nFTPartsJointTopN], count) ==
         FALSE) &&
        (ndsFtrLeanBuildJoints(inst, fp->joints[nFTPartsJointTopN],
                               inst->matrix_dobjs, count) == FALSE))
    {
        return nNDSFtrLeanDeclineTopology;
    }
    NDS_FTR_LEAN_CTR(gNdsFtrLean.plan_reuses += (reuse_plan != FALSE) ? 1u : 0u);
    NDS_FTR_LEAN_EVENT_PART(6u, ev_mark);
    inst->kind = (u8)kind;
    inst->detail = (u8)use_low_detail;
    inst->skeleton = (u8)fp->colanim.skeleton_id;
    inst->program = (u8)program;
    inst->status_gen = sNdsFighterStatusGeneration[slot];
    inst->heap_gen = gNdsTaskmanHeapGeneration;
    inst->root = fp->joints[nFTPartsJointTopN];
    inst->owner_file = owner_file;
    inst->file_data = owner_file->data;
    inst->file_asset = owner_file->asset_id;
    inst->file_generation = owner_file->owner_generation;
    inst->file_size = owner_file->data_size;
    inst->head_key = head_key;
    inst->ident_live = ident;
    inst->texpart_serial = sNdsFtrLeanTexPartSerial[slot];
    ndsFtrLeanBuildWatch(inst, count);
    inst->pre_hash = key[3];
    inst->pre_serial = (sNdsFtrLeanMemoFromSlot != 0u) ?
        (sNdsFtrLeanMemoFill[slot] + 1u) : 0u;
    inst->patch_serial = 0u;
    inst->rebind = 0u;
    inst->reprove = 0u;
    inst->valid = 1u;
    NDS_FTR_LEAN_EVENT_PART(7u, ev_mark);
#if NDS_FTR_LEAN_LAB
    {
        u32 ticks = cpuGetTiming() - t0;

        gNdsFtrLean.event_ticks += ticks;
        gNdsFtrLean.k_event_ticks[row] += ticks;
#if (defined(NDS_LAB_FOURCPU_SWEEP) && NDS_LAB_FOURCPU_SWEEP) && NDS_TICK_HUD
        /* LAB: this frame's lean event ticks, in two columns the SRC split
         * leaves unused: SCAT for events that materialized, SINT for the
         * rest. */
        if (materialized != 0u)
        {
            gNdsTickHudSrcCatchTicks += ticks;
        }
        else
        {
            gNdsTickHudSrcInterruptTicks += ticks;
        }
#endif
    }
#endif
    (void)t0;
    (void)row;
    (void)materialized;
    return 0u;
}

/* The per-frame proofs of the active entry: the tuple (kind, detail, heap
 * generation, root, owner file, status generation -- a status change keeps
 * the entry when the drawn roots are unchanged), the material identity
 * through its writers, the preamble fields once per memo fill, and the
 * list's own guard. Returns 0 or the event that moves the draw to the event
 * path. */
static u32 ndsFtrLeanProve(u32 slot, FTStruct *fp, NDSFtrLeanInstance *inst,
                           u32 kind, u32 use_low_detail, u32 slow_mode,
                           u32 *mark)
{
    const NDSRelocLoadedFile *file = inst->owner_file;
    u32 reason;
    u32 row = slot & 3u;        /* counter row (attribution ROM only) */

    (void)row;
    if (inst->valid == 0u)
    {
        return nNDSFtrLeanEventFirst;
    }
    if (inst->rebind != 0u)
    {
        return nNDSFtrLeanEventRebind;
    }
    /* Slice 6: the electric skeleton (Mario/Fox, program 0xFE) is a
     * colour-animation state with no status change and no writer to hook:
     * it toggles the drawn display lists every few frames, so the tuple
     * carries it and a toggle re-selects the list by key (both lists stay
     * held, one per entry). */
    if ((inst->kind != kind) || (inst->detail != use_low_detail) ||
        (inst->skeleton != (u8)fp->colanim.skeleton_id) ||
        (inst->heap_gen != gNdsTaskmanHeapGeneration) ||
        (inst->root != fp->joints[nFTPartsJointTopN]) ||
        (file == NULL) || (file->data != inst->file_data) ||
        (file->asset_id != inst->file_asset) ||
        (file->owner_generation != inst->file_generation) ||
        (file->data_size != inst->file_size))
    {
        return nNDSFtrLeanEventTuple;
    }
    NDS_FTR_LEAN_GUARD_PART(0u, *mark);
    if (inst->status_gen != sNdsFighterStatusGeneration[slot])
    {
        if (((slow_mode & NDS_FTR_LEAN_SLOW_GUARD) != 0u) ||
            (ndsFtrLeanRetuple(slot, fp, inst) == FALSE))
        {
            return nNDSFtrLeanEventStatus;
        }
        /* The status re-tuple is an event-time proof: its ticks go with
         * the event path's (part 7), not the tuple's. */
        NDS_FTR_LEAN_GUARD_PART(7u, *mark);
    }
    /* Topology: the kernel proves every kept joint's parent link per draw
     * (the source compose's own check). */
    NDS_FTR_LEAN_GUARD_PART(1u, *mark);
    /* The material identity, proven through its writers (see
     * NDS_FTR_LEAN_WATCH_MAX); a moved identity is an event: the entry for
     * the new state, or a new list. */
    {
        u32 watch_ok = (inst->texpart_serial ==
                        sNdsFtrLeanTexPartSerial[slot]) ? TRUE : FALSE;
        u32 full = (((slow_mode & NDS_FTR_LEAN_SLOW_GUARD) != 0u) ||
                    (inst->reprove != 0u) ||
                    (inst->watch_count == NDS_FTR_LEAN_WATCH_ALL)) ?
            TRUE : FALSE;

        if ((watch_ok != FALSE) &&
            (inst->watch_count != NDS_FTR_LEAN_WATCH_ALL))
        {
            u32 w;

            for (w = 0u; w < inst->watch_count; w++)
            {
                if (ndsRendererAdapterMaterialAnimHash(inst->watch[w]) !=
                    inst->watch_hash[w])
                {
                    watch_ok = FALSE;
                    break;
                }
            }
        }
        if ((watch_ok != FALSE) && (full != FALSE) &&
            (ndsRendererAdapterMaterialIdentity(
                 inst->material_dobjs, inst->root_count) != inst->ident_live))
        {
            /* A writer the watch did not see: after an old-path draw (its
             * material preparation) this is expected; on a draw that did not
             * follow one it is a hole in the watch. */
            if (inst->reprove == 0u)
            {
                NDS_FTR_LEAN_CTR(gNdsFtrLean.ident_watch_miss++);
            }
            watch_ok = FALSE;
        }
        if (watch_ok == FALSE)
        {
            if (ndsRendererAdapterMaterialIdentity(
                    inst->material_dobjs, inst->root_count) ==
                inst->ident_live)
            {
                /* Only the texture-part count moved (a write of the same id
                 * or to an undrawn MObj): nothing to select. */
                inst->texpart_serial = sNdsFtrLeanTexPartSerial[slot];
                ndsFtrLeanBuildWatch(inst, inst->root_count);
            }
            else
            {
                return nNDSFtrLeanEventMaterial;
            }
        }
        inst->reprove = 0u;
    }
    NDS_FTR_LEAN_GUARD_PART(3u, *mark);
    /* key[3]'s per-root fields. A memo hit replays the slot's stored
     * preambles byte for byte, so they are proven once per memo fill. */
    if ((sNdsFtrLeanMemoFromSlot == 0u) ||
        (inst->pre_serial != sNdsFtrLeanMemoFill[slot] + 1u) ||
        ((slow_mode & NDS_FTR_LEAN_SLOW_GUARD) != 0u))
    {
        NDS_FTR_LEAN_CTR(gNdsFtrLean.pre_checks++);
        if (ndsFtrLeanPreambleHash(inst->event_index, inst->root_offsets,
                                   inst->material_counts, inst->root_count) !=
            inst->pre_hash)
        {
            return nNDSFtrLeanEventPreamble;
        }
        inst->pre_serial = (sNdsFtrLeanMemoFromSlot != 0u) ?
            (sNdsFtrLeanMemoFill[slot] + 1u) : 0u;
    }
    else
    {
        NDS_FTR_LEAN_CTR(gNdsFtrLean.pre_skips++);
    }
    NDS_FTR_LEAN_GUARD_PART(4u, *mark);
    reason = ndsFtrLeanPacketGuard(slot, 1u);
    NDS_FTR_LEAN_GUARD_PART(5u, *mark);
    return reason;
}

/* The camera matrices are a per-frame, per-camera constant (the adapter's own
 * frame cache); fetched once per frame. The storage is the old path's
 * projection, which any draw of this frame rewrites with the same value. */
static sb32 __attribute__((noinline)) ndsFtrLeanCameraReady(void)
{
    CObj *cobj = (gGCCurrentCamera != NULL) ?
        CObjGetStruct(gGCCurrentCamera) : NULL;

    if ((sNdsFtrLeanCamFrame != gNdsRendererProfileFrameCount + 1u) ||
        (sNdsFtrLeanCamCobj != cobj))
    {
        NDSRendererMatrix20p12 camera_modelview;
        u32 camera_projection_valid = FALSE;
        u32 camera_modelview_valid = FALSE;

        ndsRendererAdapterGetFrameCameraMatrices(
            cobj, &sNdsFtrLeanProjection, &camera_projection_valid,
            &camera_modelview, &camera_modelview_valid, NULL, NULL,
            NULL);
        sNdsFtrLeanCamFrame = gNdsRendererProfileFrameCount + 1u;
        sNdsFtrLeanCamCobj = cobj;
        sNdsFtrLeanCamOk = ((camera_projection_valid != FALSE) &&
                            (camera_modelview_valid == FALSE)) ?
            TRUE : FALSE;
    }
    return (sNdsFtrLeanCamOk != FALSE) ? TRUE : FALSE;
}

/* Slice 6: Fox's blaster (and Kirby's Fox copy) is the sidecar the old path
 * submits after either body path (DrawForSlot's tail): the same builder --
 * which gates on the kind, the gameplay owner and the live joint-17 model
 * part, and refreshes that joint's mtx_translate exactly as the old path's
 * call does -- under the fighter's profile owner. The gun waits for this
 * list's DMA itself. Then a custom power's hat on joint 6, the same way, and
 * Meta Knight's tornado while he spins. */
static void ndsFtrLeanDrawSidecars(FTStruct *fp)
{
    if (ndsFighterHoldsFoxGunSource(fp) != FALSE)
    {
        ndsFighterDrawFoxGunSidecar(fp);
    }
    ndsFighterDrawKirbyHatSidecar(fp);
    ndsFighterDrawKirbyTornadoSidecar(fp);
}

/* The bookkeeping DrawForSlot does after a successful native draw (RAF tail),
 * so every verifier count agrees. */
static void ndsFtrLeanAccountDraw(u32 slot, const FTStruct *fp,
                                  u32 hardware_triangles)
{
    if (slot == 0u)
    {
        gNdsFighterDLAllDrawP0HardwareTriangleCount += hardware_triangles;
        gNdsFighterDLAllDrawP0StatusAfter = (u32)fp->status_id;
        gNdsFighterDLAllDrawP0MotionAfter = (u32)fp->motion_id;
        gNdsFighterDLAllDrawP0GAAfter = (u32)fp->ga;
    }
    else if (slot == 1u)
    {
        NDS_DIAG(gNdsFighterDLAllDrawP1HardwareTriangleCount += hardware_triangles);
        gNdsFighterDLAllDrawP1StatusAfter = (u32)fp->status_id;
        gNdsFighterDLAllDrawP1MotionAfter = (u32)fp->motion_id;
        NDS_DIAG(gNdsFighterDLAllDrawP1GAAfter = (u32)fp->ga);
    }
    if (hardware_triangles != 0u)
    {
        NDS_DIAG(gNdsFighterDLAllDrawSlotTriangleMask |= 1u << (slot & 3u));
    }
    gNdsFighterMarioFoxDLAllDrawCount++;
}

/* renderer_fighter_steady.c: the draws after this one that need none of it. */
static void ndsFtrSteadyDisarm(u32 slot);
static void ndsFtrSteadyArm(u32 slot, const FTStruct *fp,
                            const NDSFtrLeanInstance *inst,
                            u32 *const *mv_sites, u32 sites, u32 owner_slot);

/* Returns TRUE when the lean path drew the fighter. */
static inline __attribute__((always_inline)) sb32
ndsFtrLeanRun(u32 slot, FTStruct *fp)
{
    NDSFtrLeanInstance *inst = &sNdsFtrLeanInstances[slot];
    u32 owner_slot = 0u;
    u32 kind;
    u32 use_low_detail;
    u32 slow_mode = NDS_FTR_LEAN_SLOW_WORD();
    u32 reason;
    u32 event;
    u32 pass;
    u32 t0;
    u32 t1;
    u32 mark;
    u32 locks;
    u32 color_modulate;
    u32 sites;
    u32 *mv_sites[NDS_FTR_LEAN_ROOT_MAX];
    s32 shuffle_x = 0;
    s32 shuffle_y = 0;
    NDSFtrLeanPatchView view;
    u32 hardware_triangles;
    u32 row = slot & 3u;        /* counter row (NDS_FTR_LEAN_KINDS) */

    ndsFtrSteadyDisarm(slot);
    if (gNdsFtrLeanAlphaPending != 0u)
    {
        ndsFtrLeanPacketAlphaRestore();
    }
    kind = ndsFtrLeanEligible(fp, &owner_slot);
    if (kind == NDS_FTR_LEAN_KIND_NONE)
    {
        return FALSE;   /* not a lean kind: not an attempt */
    }
    sNdsFtrLeanRunOwner = owner_slot;
    NDS_FTR_LEAN_CTR(gNdsFtrLean.attempts++);
    NDS_FTR_LEAN_CTR(gNdsFtrLean.k_attempts[row]++);
    NDS_FTR_LEAN_CTR(gNdsFtrLean.k_owner[row] = owner_slot + 1u);
    t0 = NDS_FTR_LEAN_CLOCK();
    mark = t0;
    /* Slice 6: Mario and Fox own a native electric body (program 0xFE, the
     * generated skeleton owner); the lean path resolves it like any program
     * (the tuple re-selects on a toggle). The port gives no other kind the
     * skeleton colour family (ftParamCheckSetSkeletonColAnimID selects the
     * source's no-skeleton flash for them), so a skeleton frame of any other
     * kind is not reachable -- named, never drawn wrong, if it ever is. */
    if ((fp->colanim.skeleton_id != 0) &&
        (owner_slot != NDS_RENDERER_NATIVE_FIGHTER_OWNER_MARIO) &&
        (owner_slot != NDS_RENDERER_NATIVE_FIGHTER_OWNER_FOX))
    {
        ndsFtrLeanDecline(row, nNDSFtrLeanDeclineSkeleton);
        return FALSE;
    }
    if (ndsFtrLeanCameraReady() == FALSE)
    {
        ndsFtrLeanDecline(row, nNDSFtrLeanDeclineCamera);
        return FALSE;
    }
    NDS_FTR_LEAN_GUARD_PART(2u, mark);
    /* Slice 6: Captain HIGH is a lean draw. Its G_AC_THRESHOLD cutout (root 6)
     * compares against G_SETBLENDCOLOR alpha 0, DS reference 0 -- a test that
     * decides no pixel, since the DS never draws an alpha-0 fragment with the
     * test on or off -- so the list carries no alpha register state, and the
     * materializer declines any threshold run whose reference is not 0
     * (nNDSFtrLeanDeclineAlphaTest). */
    use_low_detail = (fp->detail_curr == nFTPartsDetailLow) ? TRUE : FALSE;
    color_modulate = ndsRendererAdapterFighterColorModulate(fp);
    ndsFtrLeanPacketNoteKind(slot, row);
    event = ndsFtrLeanProve(slot, fp, inst, kind, use_low_detail,
                            slow_mode, &mark);
    for (pass = 0u;; pass++)
    {
        if (event != 0u)
        {
            u32 t_event = NDS_FTR_LEAN_CLOCK();

            ndsFtrLeanCountEvent(row, event);
            if ((event == nNDSFtrLeanEventTintSet) ||
                (event == nNDSFtrLeanEventFence))
            {
                /* The active list is stale against the live tile set or
                 * texture fence (the recorder re-records on the same key
                 * words); the other entry keeps its own. */
                ndsFtrLeanEntryDropActive(slot);
            }
            if (event == nNDSFtrLeanEventKernel)
            {
                inst->valid = 0u;
            }
            reason = ndsFtrLeanEvent(
                slot, fp, inst, kind, owner_slot, use_low_detail,
                color_modulate,
                (event == nNDSFtrLeanEventTintTile) ? TRUE : FALSE,
                ((event == nNDSFtrLeanEventMaterial) && (inst->valid != 0u)) ?
                    TRUE : FALSE);
#if NDS_FTR_LEAN_TIMED
            /* The event path is its own part (7); the guard parts after it
             * restart from here. */
            mark = t_event;
            NDS_FTR_LEAN_GUARD_PART(7u, mark);
#endif
            (void)t_event;
            if (reason != 0u)
            {
                ndsFtrLeanInvalidate(slot, FALSE);
                ndsFtrLeanDecline(row, reason);
                return FALSE;
            }
            event = ndsFtrLeanPacketGuard(slot, 1u);
            if (event != 0u)
            {
                ndsFtrLeanInvalidate(slot, TRUE);
                ndsFtrLeanDecline(row, nNDSFtrLeanDeclineStale);
                return FALSE;
            }
            NDS_FTR_LEAN_GUARD_PART(5u, mark);
        }
        /* The old path latches this every draw; so does the lean one, so the
         * statics read after this draw are the same in both routes. */
        ndsRendererAdapterSetShuffleOffset(fp);
        shuffle_x = sNdsShuffleWorldX;
        shuffle_y = sNdsShuffleWorldY;
        NDS_FTR_LEAN_GUARD_PART(6u, mark);
        t1 = NDS_FTR_LEAN_CLOCK();
        NDS_FTR_LEAN_TCTR(gNdsFtrLean.guard_ticks += t1 - t0);
        NDS_FTR_LEAN_TCTR(gNdsFtrLean.k_guard_ticks[row] += t1 - t0);
        locks = (fp->is_use_animlocks != FALSE) ? 1u : 0u;
        /* The LOAD4x3 parameters go straight into the list; only a texgen
         * group's root also needs its Q20.12 world (PatchTexgen reads it). */
        sites = ndsFtrLeanPacketModelviewSites(slot, mv_sites,
                                               inst->root_count);
        if ((sites == NDS_FTR_LEAN_SITES_NONE) ||
            (ndsFtrLeanKernelCompose(
                 inst->joints, inst->joint_count, mv_sites, sNdsFtrLeanWorlds,
                 sites, shuffle_x, shuffle_y, locks,
                 ndsFtrLeanSlowLocal) == FALSE))
        {
            /* A kept joint was re-parented (a status change that moves no
             * drawn root: the re-tuple proved the roots). The world is a
             * function of the live tree, which the source compose re-collects
             * every draw, so re-collect it once and compose again; a second
             * refusal is the source compose's own. */
            NDS_FTR_LEAN_CTR(gNdsFtrLean.kernel_fail++);
            if ((sites == NDS_FTR_LEAN_SITES_NONE) ||
                (ndsFtrLeanBuildJoints(inst, fp->joints[nFTPartsJointTopN],
                                       inst->matrix_dobjs,
                                       inst->root_count) == FALSE) ||
                (ndsFtrLeanKernelCompose(
                     inst->joints, inst->joint_count, mv_sites,
                     sNdsFtrLeanWorlds, sites, shuffle_x, shuffle_y, locks,
                     ndsFtrLeanSlowLocal) == FALSE))
            {
                ndsFtrLeanInvalidate(slot, FALSE);
                ndsFtrLeanDecline(row, nNDSFtrLeanDeclineKernel);
                return FALSE;
            }
            NDS_FTR_LEAN_CTR(gNdsFtrLean.kernel_rebuilds++);
        }
        if (inst->alias_dst != 0xffu)
        {
            ndsFtrLeanApplyAlias(inst, mv_sites, sites);
        }
        t0 = NDS_FTR_LEAN_CLOCK();
        NDS_FTR_LEAN_TCTR(gNdsFtrLean.kernel_ticks += t0 - t1);
        NDS_FTR_LEAN_TCTR(gNdsFtrLean.k_kernel_ticks[row] += t0 - t1);
        NDS_FTR_LEAN_CTR(gNdsFtrLean.kernel_joints += inst->joint_count);
        NDS_FTR_LEAN_CTR(gNdsFtrLean.k_kernel_joints[row] +=
                             inst->joint_count);

        /* The patch reads the view, not the shared production inputs. */
        ndsFtrLeanView(&view, inst, color_modulate, fp);
        /* The global state the old path's draw leaves behind: the owner's
         * root program (Link's texgen tables are selected from it) and the
         * Kirby trio head key it publishes for every fighter. */
        ndsRendererNativeFighterSetRootProgram(owner_slot, inst->program);
        ndsRendererNativeKirbyTrioSetHeadKey(inst->head_key);
        /* pre_same: this draw's preambles are the same memo fill the last
         * patch read, so their prim and light words cannot have moved. */
        reason = ndsFtrLeanPacketPatch(
            slot, &view, owner_slot, use_low_detail,
            ((sNdsFtrLeanMemoFromSlot != 0u) &&
             (inst->patch_serial == sNdsFtrLeanMemoFill[slot] + 1u)) ?
                TRUE : FALSE);
        if ((reason == NDS_FTR_LEAN_PATCH_REMATERIALIZE) && (pass == 0u))
        {
            /* A tinted prim went white or lost its tile: the live draw
             * binds differently now (the recorder re-records). */
            event = nNDSFtrLeanEventTintTile;
            continue;
        }
        if (reason != 0u)
        {
            ndsFtrLeanInvalidate(slot, FALSE);
            ndsFtrLeanDecline(row,
                (reason == NDS_FTR_LEAN_PATCH_REMATERIALIZE) ?
                    nNDSFtrLeanDeclineStale : reason);
            return FALSE;
        }
        break;
    }
    inst->patch_serial = (sNdsFtrLeanMemoFromSlot != 0u) ?
        (sNdsFtrLeanMemoFill[slot] + 1u) : 0u;
    if (sNdsFtrPreparing != 0u)
    {
        /* A rehearsal ends here: the list is ready for the draw. */
        ndsFtrSteadyArm(slot, fp, inst, mv_sites, sites, owner_slot);
        return TRUE;
    }
    t1 = NDS_FTR_LEAN_CLOCK();
    NDS_FTR_LEAN_TCTR(gNdsFtrLean.patch_ticks += t1 - t0);
    NDS_FTR_LEAN_TCTR(gNdsFtrLean.k_patch_ticks[row] += t1 - t0);

    /* Submit, then the bookkeeping. */
    gNdsFtrDeclineStage = 0u;
    gNdsFtrDeclineDisplayListClause = 0u;
    gNdsFtrRootProgramsTried = 0u;
#if NDS_TICK_HUD
    NDS_TICK_HUD_NATIVE_OWNER_MARK(nNDSTickHudNativeOwnerFallbackCalls);
    NDS_TICK_HUD_NATIVE_OWNER_MARK(nNDSTickHudNativeOwnerFallbackEligible);
#endif
    {
        /* Remix 0xD9: alpha 0 draws nothing, a partial alpha translucent. */
        u32 env_alpha = ndsP4EnvAlpha(fp);

        if (env_alpha == 0u)
        {
            return TRUE;
        }
        if (env_alpha != 0xFFu)
        {
            ndsFtrLeanPacketSetAlpha(slot, env_alpha);
        }
    }
    ndsRendererProfileSetOwner(ndsFighterNativeOwnerProfileId(owner_slot));
    t0 = NDS_FTR_LEAN_CLOCK();
    NDS_FTR_LEAN_TCTR(gNdsFtrLean.book_ticks += t0 - t1);
    hardware_triangles = ndsFtrLeanPacketSubmit(slot);
    t1 = NDS_FTR_LEAN_CLOCK();
    NDS_FTR_LEAN_TCTR(gNdsFtrLean.submit_ticks += t1 - t0);
    NDS_FTR_LEAN_TCTR(gNdsFtrLean.k_submit_ticks[row] += t1 - t0);
    ndsFtrLeanDrawSidecars(fp);
    ndsRendererProfileSetOwner(NDS_RENDERER_PROFILE_OWNER_NONE);
    ndsFtrLeanAccountDraw(slot, fp, hardware_triangles);
    ndsFtrSteadyArm(slot, fp, inst, mv_sites, sites, owner_slot);
    NDS_FTR_LEAN_TCTR(gNdsFtrLean.book_ticks += NDS_FTR_LEAN_CLOCK() - t1);
    NDS_FTR_LEAN_CTR(gNdsFtrLean.draws++);
    NDS_FTR_LEAN_CTR(gNdsFtrLean.k_draws[row]++);
    NDS_FTR_LEAN_CTR(gNdsFtrLean.k_program_draws[row][
        (inst->program < 15u) ? inst->program : 15u]++);
    if (use_low_detail == FALSE)
    {
        NDS_FTR_LEAN_CTR(gNdsFtrLean.k_high_draws[row]++);
    }
    (void)t0;
    (void)t1;
    (void)mark;
    return TRUE;
}

/* Slice 2b: the lab pokes gNdsFtrLeanAdmit after setup, so the admission of
 * an already-made battle runs at the first frame end that sees the word. Once
 * the admission has run, this frame end is past the battle's setup uploads:
 * lock A+B so D alone allocates from here on (word 2; idempotent). */
static void ndsFtrLeanAdmitFrame(void)
{
    ndsFtrLeanAdmitSync();
    ndsFtrLeanAdmitMaybeRun(gNdsFtrLeanAdmit);
    if ((sNdsFtrAdmitDone != 0u) && (sNdsFtrAdmitDone == sNdsFtrAdmitGen))
    {
        ndsFtrLeanAdmitLockRegions();
    }
}

/* End of the fighter submit loop, once per presented frame: per-match reset,
 * the admission at the first frame after the poke, the GO latch, the GE busy
 * sample, and the counter publish. */
/* Once per taskman heap generation (a new battle or scene): every slot's plan
 * and lists go, since the DObjs and files they name are gone. */
static void ndsFtrLeanMatchReset(void)
{
    if (sNdsFtrLeanMatchHeapGen != gNdsTaskmanHeapGeneration)
    {
        u32 slot;

        sNdsFtrLeanMatchHeapGen = gNdsTaskmanHeapGeneration;
        for (slot = 0u; slot < GMCOMMON_PLAYERS_MAX; slot++)
        {
            ndsFtrLeanInvalidate(slot, TRUE);
#if NDS_FTR_LEAN_LAB
            sNdsFtrLeanKeySeenCount[slot] = 0u;
#endif
        }
        NDS_FTR_LEAN_CTR(gNdsFtrLean.go_frame = 0u);
    }
}

/* 2026-10-05 (owner: delete the old machinery). The 1P scenes' Demo actors --
 * the ending's figure, the challenger's silhouette, the continue screen's
 * fallen figure (renderer_adapter_fighter.c ndsFighterIntroTransientSubmit)
 * -- are never registered, so they draw on the scratch slot: per heap
 * generation like a battle, and from a fresh plan whenever a different actor
 * binds it. TRUE when the lean draw submitted. */
volatile u32 gNdsFtrLeanTransientDraws;

#if NDS_1P_GAME
static sb32 ndsFtrLeanTransientDraw(FTStruct *fp, sb32 rebind)
{
    NDSFtrLeanRunCall call = { NDS_INTRO_TRANSIENT_SCRATCH_SLOT, fp };
    sb32 drew;

    ndsFtrLeanMatchReset();
    if (rebind != FALSE)
    {
        ndsFtrLeanInvalidate(NDS_INTRO_TRANSIENT_SCRATCH_SLOT, TRUE);
    }
    drew = (sb32)ndsDtcmHotStackRun(ndsFtrLeanRunOnHotStack, &call);
    if (drew != FALSE)
    {
        gNdsFtrLeanTransientDraws++;
    }
    return drew;
}
#endif

static void ndsFtrLeanFrameEnd(void)
{
    /* The list's memory can change hands at a scene change. */
    if (gNdsFtrLeanAlphaPending != 0u)
    {
        ndsFtrLeanPacketAlphaRestore();
    }
    ndsFtrLeanMatchReset();
    ndsFtrLeanAdmitFrame();
#if NDS_FTR_LEAN_LAB
    if ((gNdsFtrLean.go_frame == 0u) && (gSCManagerBattleState != NULL) &&
        (gSCManagerBattleState->game_status == nSCBattleGameStatusGo))
    {
        ndsFtrLeanNoteGo(gNdsRendererProfileFrameCount);
    }
    NDS_FTR_LEAN_CTR(gNdsFtrLean.ge_busy_samples++);
    if (((*(volatile u32 *)0x04000600u) & (1u << 27)) != 0u)
    {
        NDS_FTR_LEAN_CTR(gNdsFtrLean.ge_busy_hits++);
    }
    ndsFtrLeanCountersPublish();
#endif
#if NDS_VRAM_CENSUS_LIVE
    ndsVramCensusFrame();   /* slice 2a lab census; no-op unless enabled */
#endif
}

