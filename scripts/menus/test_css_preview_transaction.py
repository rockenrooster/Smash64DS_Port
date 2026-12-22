"""Host-execute the REAL character-select preview transaction (M03/M04).

The repaired path replaces one blocking closure -- ~8.6 frame budgets of
synchronous fighter-file setup wrapped in a BGM suspend/resume, eight times per
CSS visit -- with a resumable transaction whose steps share each update's time.

Four properties have to hold or the repair is worse than the bug, and all
four are state-machine properties that a host can execute directly:

  1. CANCELLATION IS SHARED-AWARE.  One in-flight closure can satisfy several
     slots that picked the same fighter.  A slot moving its cursor is only a
     cancellation when nobody else is still parked on that acquire, and the
     service pass re-checks before it actually retires anything.
  2. A STALE COMPLETION IS REJECTED.  A transaction opened against one taskman
     resource generation must never publish into the next one.
  3. THE STEPS OF AN UPDATE FIT ITS VBLANK, ALL FOUR SLOTS TOGETHER.  Every
     loader step is handed at most NDS_PLAYERS_VS_LOAD_STEP_BYTES, no step
     starts that would leave less than the previews' own frame needs, steps
     that fit share an update, and a screen that never has the time still
     loads, one step at a time.  The reader never asks the filesystem for more
     than the span it was handed.
  4. A CLOSURE MAKES ROOM IN ORDER OF ITS LAST USE, and never while a slot
     waits for it.

These tests EXTRACT the production bodies verbatim (source_test_helpers) and
run them on a host harness:

  * extracted, unmodified, from src/import/battleship_mnplayersvs.c:
    ndsMNPlayersVSPreviewStepBegin, ndsMNPlayersVSPreviewStepEnd,
    ndsMNPlayersVSPreviewStepUpdate, ndsMNPlayersVSPreviewRequestLoadCancel,
    ndsMNPlayersVSPreviewServiceLoadCancel, ndsMNPlayersVSPreviewServiceCompactLoad,
    ndsMNPlayersVSPreviewKindIsAwaited, ndsMNPlayersVSPreviewRetireForRoom,
    ndsMNPlayersVSPreviewAcquireResidentKind.
  * extracted, unmodified, from src/port/reloc_preview_pack.c:
    ndsPreviewHash, ndsPreviewRange, ndsPreviewSectionContains,
    ndsPreviewPackLoadRelease, ndsRelocPreviewFighterLoadStep, plus the
    NDSPreviewPackLoad record and its state enum.
  * stubbed (explicit fixture seams): the clock and the VBlank it runs to, which
    each stubbed step moves on by what that step costs; the resident-block
    cancel/retire helpers, the malloc-region swap, ftManagerSetupFilesAllKind,
    the preparation stages, the owner-image capacity test and copy, and -- for
    the loader -- the reloc register and normalize seams.  `fread` is redirected through a recording wrapper so
    the LARGEST SINGLE FILESYSTEM REQUEST is measurable; the file itself is a
    real synthetic FPC2 payload built by the harness, so the reader's chunking,
    running hash and byte-lane pass are the production ones.

Every test has a negative control that patches ONE line of the extracted
production body and must fail.  The mutations are listed on each control.

LIMITATIONS (deliberate): this proves the transaction's ownership, staleness
and time arithmetic.  It cannot prove wall-clock audio continuity or what a step
costs on a DS -- those need the runtime capture named in docs/VERIFYING.md.
"""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

from source_test_helpers import braced, clean, function

ROOT = Path(__file__).resolve().parents[2]
VS = (ROOT / "src/import/battleship_mnplayersvs.c").read_text(encoding="utf-8")
PACK = (ROOT / "src/port/reloc_preview_pack.c").read_text(encoding="utf-8")
HDR = (ROOT / "include/nds/nds_preview_pack.h").read_text(encoding="utf-8")


def pin_kib(source, name):
    """Parse back a `(N u * 1024u)` constant so a drift fails loudly here."""
    hit = re.search(rf"#define\s+{name}\s+\((\d+)u\s*\*\s*1024u\)", clean(source))
    if hit is None:
        raise AssertionError(f"{name} missing or no longer a KiB constant")
    return int(hit.group(1)) * 1024


def pin_plain(source, name):
    hit = re.search(rf"#define\s+{name}\s+(\d+)u\b", clean(source))
    if hit is None:
        raise AssertionError(f"{name} missing or no longer a plain constant")
    return int(hit.group(1))


STEP_BYTES = pin_kib(VS, "NDS_PLAYERS_VS_LOAD_STEP_BYTES")
FRAME_REST = pin_plain(VS, "NDS_PLAYERS_VS_PREVIEW_FRAME_REST")

# Largest shipped preview pack (Link, 05.fpc): its data span is what the
# reader has to chunk.  Held here as the fixture size, not read from the build.
LINK_DATA_BYTES = 32032
LINK_FIXUPS = 244


def not_suspended():
    """The compact acquire must no longer fence the track around a load."""
    body = braced(VS, r"^ndsMNPlayersVSPreviewServiceCompactLoad\(")
    for banned in ("ndsAudioBgmSuspendForBlockingLoad",
                   "ndsAudioBgmResumeAfterBlockingLoad"):
        if banned in body:
            raise AssertionError(
                f"the compact transaction still calls {banned}; M03 requires "
                "no routine preview suspend/resume")
    return body


COMPACT_BODY = not_suspended()

HEAD = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef int16_t s16;
typedef uint32_t u32;
typedef int32_t s32;
typedef s32 sb32;
typedef uintptr_t uptr;
#define TRUE 1
#define FALSE 0
#define ARRAY_COUNT(a) ((u32)(sizeof(a) / sizeof((a)[0])))
#define UINT32_MAX_U 0xffffffffu

static int gFailures;
#define CHECK(cond, ...)                                                       \
    do {                                                                       \
        if (!(cond)) {                                                         \
            gFailures++;                                                       \
            printf("FAIL %s:%d ", __func__, __LINE__);                         \
            printf(__VA_ARGS__);                                               \
            printf("\n");                                                      \
        }                                                                      \
    } while (0)
'''

VS_FIXTURE = r'''
/* ---- resident-block fixture (mirrors the production record) ------------- */
#define GMCOMMON_PLAYERS_MAX 4
#define NDS_PLAYERS_VS_RESIDENT_BLOCKS GMCOMMON_PLAYERS_MAX
#define NDS_PLAYERS_VS_SLOT_RESIDENT_BYTES (80u * 1024u)
#define nFTKindNull (-1)
#define nFTKindPlayableStart 0
#define nFTKindPlayableEnd 11

typedef struct SYMallocRegion { int tag; } SYMallocRegion;
typedef struct FTData { void **p_file_main; void **p_file_model; } FTData;

typedef enum NDSPlayersVSResidentAcquireResult {
    nNDSPlayersVSResidentAcquireFail = 0,
    nNDSPlayersVSResidentAcquireReady = 1,
    nNDSPlayersVSResidentAcquireRetry = 2
} NDSPlayersVSResidentAcquireResult;

typedef struct NDSPlayersVSResidentBlock {
    SYMallocRegion arena;
    void *base;
    u32 bytes;
    s32 fkind;
    u32 refs;
    void *load_cursor;
    void *load_root;
    s32 loading_fkind;
    sb32 load_tree_done;
    sb32 cancel_requested;
    u32 load_stage;
    u32 load_generation;
    u32 last_use;
} NDSPlayersVSResidentBlock;

typedef struct NDSPlayersVSPreviewPending {
    s32 fkind;
    sb32 seen_request;
    sb32 acquire_pending;
    u32 request_updates;
    sb32 request_warm;
} NDSPlayersVSPreviewPending;

static NDSPlayersVSResidentBlock sNdsPlayersVSResidentBlocks[4];
static NDSPlayersVSPreviewPending sNdsPlayersVSPreviewPending[4];
static u32 sNdsPlayersVSPreviewStepStart;
static u32 sNdsPlayersVSPreviewStepVBlank;
static u32 sNdsPlayersVSPreviewSteps;
static sb32 sNdsPlayersVSPreviewStepRefused;
static u32 sNdsPlayersVSPreviewStepStarved;
static u32 sNdsPlayersVSPreviewFrameCost[2];
static u32 sNdsPlayersVSPreviewUseClock;
static u32 sNdsPlayersVSPreviewDrawPhase;
static u32 sNdsPlayersVSPreviewServiceUpdateBytes;
static sb32 sNdsPlayersVSResidentPoolsReady = TRUE;
static sb32 sNdsPlayersVSPreviewEntryDrain;
static u32 gNdsTaskmanHeapGeneration = 7u;
static u32 gNdsRelocAssetPayloadReadCount;
static FTData sFighterData[12];
static void *sFighterMain[12];
static void *sFighterModel[12];
static FTData *dFTManagerDataFiles[12];

static u32 gNdsPlayersVSPreviewAcquireLoadCount;
static u32 gNdsPlayersVSPreviewAcquireLoadFinishCount;
static u32 gNdsPlayersVSPreviewAcquireRetryCount;
static u32 gNdsPlayersVSPreviewAcquireFailCount;
static u32 gNdsPlayersVSPreviewAcquirePayloadReadCount;
static u32 gNdsPlayersVSPreviewAcquirePayloadReadMax;
static u32 gNdsPlayersVSPreviewAcquireTreePayloadByteCount;
static u32 gNdsPlayersVSPreviewAcquireTreePayloadByteMax;
static u32 gNdsPlayersVSPreviewServiceStepCount;
static u32 gNdsPlayersVSPreviewServiceByteMax;
static u32 gNdsPlayersVSPreviewStaleCommitRejectCount;
static u32 gNdsPlayersVSPreviewPrepareStageCount;
static u32 gNdsPlayersVSPreviewResidentCapacityFailCount;

static u32 gNdsPlayersVSPreviewAcquireCount;
static u32 gNdsPlayersVSPreviewAcquireHitCount;
static u32 gNdsPlayersVSPreviewAcquireCachedHitCount;
static u32 gNdsPlayersVSPreviewWarmCommitCount;

/* ---- the clock ----------------------------------------------------------
 * A step's cost is what the DS measured for it (docs/BUG_NOTES.md, C1). */
#define VBLANK_TICKS 560190u
#define COST_RETIRE 45000u
#define COST_OPEN 215000u
#define COST_READ_KIB 24000u
#define COST_COMMIT 30000u
#define COST_CLIPS 90000u
#define COST_OWNER 180000u
static u32 sNow;
static u32 cpuGetTiming(void) { return sNow; }
static u32 ndsPlatformVBlankCount(void) { return sNow / VBLANK_TICKS; }
static u32 ndsPlatformTicksUntilVBlank(u32 vblank)
{
    u32 at = vblank * VBLANK_TICKS;

    return (at > sNow) ? (at - sNow) : 0u;
}

/* ---- fixture seams ------------------------------------------------------ */
static u32 sCancelCalls;
static s32 sCancelledKind;
static u32 sStepCalls;
static u32 sStepBudgetMax;       /* largest span any step was HANDED */
static u32 sStepMovedMax;        /* largest span any step actually moved */
static u32 sRetiredKinds[8];     /* closures that made room, in order */
static u32 sRetiredCount;
static sb32 sRegionFull;         /* the region has no gap for a new block */
static u32 sRemainingBytes;      /* payload the fake pack still owes */
static u32 sPrepareStagesRun;
static sb32 sPrepareFails;

/* The real loader's step contract, reduced to its budget behaviour. */
static s32 ndsRelocPreviewFighterLoadStepStub(void *handle, u32 byte_budget,
                                              u32 *out_bytes)
{
    u32 moved = byte_budget;

    (void)handle;
    sStepCalls++;
    if (byte_budget > sStepBudgetMax) { sStepBudgetMax = byte_budget; }
    if (byte_budget == 0u) { moved = sRemainingBytes; }   /* entry drain */
    if (moved > sRemainingBytes) { moved = sRemainingBytes; }
    sRemainingBytes -= moved;
    if (moved > sStepMovedMax) { sStepMovedMax = moved; }
    sNow += (moved * COST_READ_KIB) / 1024u;
    if (out_bytes != NULL) { *out_bytes = moved; }
    return (sRemainingBytes == 0u) ? 2 : 1;
}
#define NDS_PREVIEW_PACK_STEP_FAIL 0
#define NDS_PREVIEW_PACK_STEP_IN_PROGRESS 1
#define NDS_PREVIEW_PACK_STEP_DONE 2
#define ndsRelocPreviewFighterLoadStep ndsRelocPreviewFighterLoadStepStub

static void *ndsRelocPreviewFighterLoadBegin(s32 fkind)
{
    (void)fkind;
    sRemainingBytes = LINK_DATA_BYTES;
    sNow += COST_OPEN;
    return (void *)(uptr)0xf0c1u;
}
static void ndsRelocPreviewFighterLoadCancel(void *h, s32 fkind)
{
    (void)h; (void)fkind;
}
static SYMallocRegion sScene;
static SYMallocRegion *sCurrentRegion = &sScene;
static SYMallocRegion *ndsTaskmanSwapMallocRegion(SYMallocRegion *next)
{
    SYMallocRegion *previous = sCurrentRegion;
    sCurrentRegion = next;
    return previous;
}
static void syMallocReset(SYMallocRegion *r) { (void)r; }
static void ndsRelocReleaseHeapRange(void *b, u32 n) { (void)b; (void)n; }
static void ndsRendererNativeReleaseOwnerImagesInRange(void *b, u32 n)
{
    (void)b; (void)n;
}
static void ndsMNPlayersClearPreviewFighterFiles(s32 k) { (void)k; }
static void ndsRelocReleasePreviewFighter(s32 k) { (void)k; }
static void ndsMNPlayersVSPreviewMarkPermanentFailure(s32 k) { (void)k; }
static void ndsMNPlayersVSPreviewResetResidentLoadState(
    NDSPlayersVSResidentBlock *block)
{
    block->load_cursor = NULL;
    block->load_root = NULL;
    block->loading_fkind = nFTKindNull;
    block->load_tree_done = FALSE;
    block->cancel_requested = FALSE;
    block->load_stage = NDS_PLAYERS_VS_PREPARE_COMMIT;
    block->load_generation = 0u;
}
static sb32 ndsMNPlayersVSPreviewCancelResidentLoad(
    NDSPlayersVSResidentBlock *block)
{
    if ((block == NULL) || (block->load_cursor == NULL)) { return FALSE; }
    sCancelCalls++;
    sNow += COST_RETIRE;
    sCancelledKind = block->loading_fkind;
    ndsMNPlayersVSPreviewResetResidentLoadState(block);
    return TRUE;
}
static void ndsMNPlayersVSPreviewAbandonCompactLoad(
    NDSPlayersVSResidentBlock *block, s32 fkind)
{
    (void)fkind;
    ndsMNPlayersVSPreviewResetResidentLoadState(block);
}
static void ftManagerSetupFilesAllKind(s32 fkind)
{
    /* The owner boundary: this is the ONLY place the global fighter-file
     * pointers become non-NULL, exactly as production publishes them. */
    sFighterMain[fkind] = (void *)(uptr)0x1000u;
    sFighterModel[fkind] = (void *)(uptr)0x2000u;
    sNow += COST_COMMIT;
}
static sb32 ndsMNPlayersVSPreviewOwnerImagesFit(
    const NDSPlayersVSResidentBlock *block, s32 fkind)
{
    (void)block; (void)fkind;
    return TRUE;
}
/* R7: a block keeps its own copy of the owner image Mario and Fox share; the
 * fixture's kinds share none, so there is nothing to copy. */
static sb32 ndsMNPlayersVSPreviewKeepOwnerImageCopy(
    NDSPlayersVSResidentBlock *block, s32 fkind)
{
    (void)block; (void)fkind;
    return TRUE;
}
/* The block's span from the select's preview region (the fixture's blocks
 * keep their own arenas, so the take succeeds), and a kind's FTData (no
 * content here: the source table's). */
static sb32 ndsMNPlayersVSPreviewBlockTake(NDSPlayersVSResidentBlock *block,
                                           s32 fkind)
{
    (void)block; (void)fkind;
    return TRUE;
}
static FTData *ndsCssPreviewKindData(s32 kind)
{
    return dFTManagerDataFiles[kind];
}
static u32 ndsCssPreviewKindContent(s32 kind) { (void)kind; return 0u; }
static sb32 ndsFTManagerSetupPreviewFilesP4(u32 content)
{
    (void)content;
    return FALSE;
}
/* The span goes back to the region on a failed load, and a ready block keeps
 * only what its load used: the fixture's arenas are their own. */
static void ndsMNPlayersVSPreviewBlockGive(NDSPlayersVSResidentBlock *block)
{
    (void)block;
}
static void ndsMNPlayersVSPreviewBlockTrim(NDSPlayersVSResidentBlock *block)
{
    (void)block;
}
static sb32 ndsMNPlayersVSPreviewPrepareResidentStage(
    s32 fkind, SYMallocRegion *anim_region, u32 stage)
{
    (void)fkind; (void)stage;
    /* Production swaps to the block arena and hands the PREVIOUS region in as
     * the animation region; a stage that saw the block arena here would put
     * scene-lifetime cache bytes in a resettable block. */
    CHECK(anim_region == &sScene, "stage %u got the wrong anim region", stage);
    sNow += (stage == NDS_PLAYERS_VS_PREPARE_OWNER) ? COST_OWNER : COST_CLIPS;
    sPrepareStagesRun++;
    return (sPrepareFails != FALSE) ? FALSE : TRUE;
}
/* ---- the cache's seams --------------------------------------------------- */
typedef enum NDSPlayersVSResidentRetireReason {
    nNDSPlayersVSResidentRetireReuse = 0,
    nNDSPlayersVSResidentRetireExit = 1
} NDSPlayersVSResidentRetireReason;
static sb32 ndsCssPreviewKindValid(s32 kind)
{
    return ((kind >= 0) && (kind < 12)) ? TRUE : FALSE;
}
static sb32 ndsMNPlayersVSPreviewIsPermanentFailure(s32 kind)
{
    (void)kind;
    return FALSE;
}
static u32 ndsMNPlayersVSPreviewBlockBytes(s32 kind) { (void)kind; return 1u; }
static void *ndsMNPlayersVSRegionTake(u32 bytes)
{
    (void)bytes;
    return (sRegionFull != FALSE) ? NULL : (void *)(uptr)0x100000u;
}
static sb32 ndsMNPlayersVSPreviewRetireResidentBlock(
    NDSPlayersVSResidentBlock *block, NDSPlayersVSResidentRetireReason reason)
{
    (void)reason;
    if ((block->refs != 0u) || (block->fkind == nFTKindNull)) { return FALSE; }
    sRetiredKinds[sRetiredCount++ & 7u] = (u32)block->fkind;
    block->fkind = nFTKindNull;
    block->base = NULL;
    sRegionFull = FALSE;
    sNow += COST_RETIRE;
    return TRUE;
}

/*@@ALLOWANCE@@*/

static void fixture_reset(void)
{
    u32 i;

    memset(sNdsPlayersVSResidentBlocks, 0, sizeof(sNdsPlayersVSResidentBlocks));
    memset(sNdsPlayersVSPreviewPending, 0, sizeof(sNdsPlayersVSPreviewPending));
    for (i = 0u; i < 4u; i++)
    {
        sNdsPlayersVSResidentBlocks[i].fkind = nFTKindNull;
        sNdsPlayersVSResidentBlocks[i].loading_fkind = nFTKindNull;
        sNdsPlayersVSResidentBlocks[i].base = (void *)(uptr)(0x100000u + i);
        sNdsPlayersVSPreviewPending[i].fkind = nFTKindNull;
    }
    for (i = 0u; i < 12u; i++)
    {
        sFighterMain[i] = NULL;
        sFighterModel[i] = NULL;
        sFighterData[i].p_file_main = &sFighterMain[i];
        sFighterData[i].p_file_model = &sFighterModel[i];
        dFTManagerDataFiles[i] = &sFighterData[i];
    }
    sCancelCalls = 0u;
    sCancelledKind = nFTKindNull;
    sStepCalls = 0u;
    sStepBudgetMax = 0u;
    sStepMovedMax = 0u;
    sRetiredCount = 0u;
    sRegionFull = FALSE;
    sPrepareStagesRun = 0u;
    sPrepareFails = FALSE;
    sRemainingBytes = 0u;
    sCurrentRegion = &sScene;
    sNdsPlayersVSPreviewEntryDrain = FALSE;
    gNdsTaskmanHeapGeneration = 7u;
    gNdsPlayersVSPreviewStaleCommitRejectCount = 0u;
    gNdsPlayersVSPreviewPrepareStageCount = 0u;
    sNdsPlayersVSPreviewSteps = 0u;
    sNdsPlayersVSPreviewStepRefused = FALSE;
    sNdsPlayersVSPreviewStepStarved = 0u;
    sNdsPlayersVSPreviewUseClock = 0u;
    sNdsPlayersVSPreviewDrawPhase = 0u;
    sNow = 0u;
}

/* What a frame of the previews costs the update that is about to load: a
 * quiet screen's, and one that never leaves room for a step. */
static void frame_cost(u32 ticks)
{
    sNdsPlayersVSPreviewFrameCost[0] = ticks;
    sNdsPlayersVSPreviewFrameCost[1] = ticks;
}
#define FRAME_QUIET 200000u
#define FRAME_BUSY 540000u

/* One CSS update, as SyncRules opens it: from the next VBlank, the shell's own
 * work before the previews' sync done. */
static void update_begin(void)
{
    sNow = ((sNow / VBLANK_TICKS) + 1u) * VBLANK_TICKS + 20000u;
    ndsMNPlayersVSPreviewStepUpdate();
}

/* What this update's loading may leave the frame: its own cost and the rest,
 * unless one step ran because none had fitted. */
static void update_check(const char *what)
{
    u32 left = ndsPlatformTicksUntilVBlank(sNdsPlayersVSPreviewStepVBlank);

    if ((sNdsPlayersVSPreviewSteps == 1u) &&
        (sNdsPlayersVSPreviewStepStarved >= 2u))
    {
        return;
    }
    CHECK((sNdsPlayersVSPreviewSteps == 0u) ||
              (left >= (sNdsPlayersVSPreviewFrameCost[0] +
                        NDS_PLAYERS_VS_PREVIEW_FRAME_REST)),
          "%s: %u steps left the frame %u ticks", what,
          sNdsPlayersVSPreviewSteps, left);
}
'''

CANCEL_MAIN = r'''
int main(void)
{
    u32 pass;

    /* Two slots both parked on fighter 5; block 1 is loading it. */
    fixture_reset();
    sNdsPlayersVSResidentBlocks[1].load_cursor = (void *)(uptr)0xabcdu;
    sNdsPlayersVSResidentBlocks[1].loading_fkind = 5;
    sNdsPlayersVSPreviewPending[0].acquire_pending = TRUE;
    sNdsPlayersVSPreviewPending[0].fkind = 5;
    sNdsPlayersVSPreviewPending[2].acquire_pending = TRUE;
    sNdsPlayersVSPreviewPending[2].fkind = 5;

    /* Slot 0 moves away.  Slot 2 still needs that exact closure, so this is
     * not a cancellation -- moving one cursor is not permission to retire
     * another slot's transaction. */
    sNdsPlayersVSPreviewPending[0].acquire_pending = FALSE;
    ndsMNPlayersVSPreviewRequestLoadCancel(5, 0u);
    CHECK(sNdsPlayersVSResidentBlocks[1].cancel_requested == FALSE,
          "a shared in-flight kind was marked for cancellation by one slot");

    /* Even if something DID mark it, the service pass re-checks live demand. */
    sNdsPlayersVSResidentBlocks[1].cancel_requested = TRUE;
    frame_cost(FRAME_QUIET);
    update_begin();
    ndsMNPlayersVSPreviewServiceLoadCancel();
    CHECK(sCancelCalls == 0u,
          "service retired a block slot 2 is still waiting on (%u calls)",
          sCancelCalls);
    CHECK(sNdsPlayersVSResidentBlocks[1].load_cursor != NULL,
          "a referenced in-flight block lost its cursor");

    /* Now the last claimant leaves.  Exactly one retirement, one step. */
    sNdsPlayersVSPreviewPending[2].acquire_pending = FALSE;
    ndsMNPlayersVSPreviewRequestLoadCancel(5, 2u);
    CHECK(sNdsPlayersVSResidentBlocks[1].cancel_requested != FALSE,
          "an unwanted in-flight kind was never marked for cancellation");
    update_begin();
    ndsMNPlayersVSPreviewServiceLoadCancel();
    CHECK(sCancelCalls == 1u, "expected one retirement, saw %u", sCancelCalls);
    CHECK(sCancelledKind == 5, "retired the wrong kind: %d", sCancelledKind);
    CHECK(sNdsPlayersVSPreviewSteps == 1u,
          "a retirement did not count as a step of its update");

    /* A second pass must find nothing left to do and spend nothing. */
    update_begin();
    ndsMNPlayersVSPreviewServiceLoadCancel();
    CHECK(sCancelCalls == 1u, "service retired twice (%u)", sCancelCalls);
    CHECK(sNdsPlayersVSPreviewSteps == 0u, "an idle service pass ran a step");

    /* An update without the time must defer, and one step runs after two of
     * them: a busy screen may slow the previews, never stop them. */
    fixture_reset();
    sNdsPlayersVSResidentBlocks[2].load_cursor = (void *)(uptr)0xbeefu;
    sNdsPlayersVSResidentBlocks[2].loading_fkind = 9;
    sNdsPlayersVSResidentBlocks[2].cancel_requested = TRUE;
    frame_cost(FRAME_BUSY);
    for (pass = 0u; pass < 2u; pass++)
    {
        update_begin();
        ndsMNPlayersVSPreviewServiceLoadCancel();
    }
    CHECK(sCancelCalls == 0u, "service retired without the time for it");
    update_begin();
    ndsMNPlayersVSPreviewServiceLoadCancel();
    CHECK(sCancelCalls == 1u, "a starved retirement never ran");

    printf(gFailures ? "CANCEL FAIL\n" : "CANCEL OK\n");
    return gFailures ? 1 : 0;
}
'''

BUDGET_MAIN = r'''
int main(void)
{
    NDSPlayersVSResidentBlock *block = &sNdsPlayersVSResidentBlocks[0];
    NDSPlayersVSResidentAcquireResult result;
    u32 updates = 0u;
    u32 ready_update = 0u;
    u32 last_step_update = 0u;

    fixture_reset();
    frame_cost(FRAME_QUIET);

    /* Cold miss on Link, the largest shipped pack.  Drive whole updates until
     * the transaction reaches READY, exactly as the screen would. */
    for (updates = 1u; updates <= 400u; updates++)
    {
        update_begin();
        result = ndsMNPlayersVSPreviewServiceCompactLoad(block, 5);
        update_check("a quiet screen");
        CHECK(result != nNDSPlayersVSResidentAcquireFail,
              "the cold transaction failed at update %u", updates);
        if (result == nNDSPlayersVSResidentAcquireReady)
        {
            ready_update = updates;
            break;
        }
        CHECK(block->fkind == nFTKindNull,
              "a slot could see kind %d before READY (update %u)",
              block->fkind, updates);
    }
    CHECK(ready_update != 0u, "the cold transaction never completed");
    /* 1.27M ticks of steps at 0.29M an update; one step an update took 21. */
    CHECK(ready_update <= 8u, "the steps do not share updates: %u of them",
          ready_update);

    /* THE BOUND.  Not "a time check after one huge read": every unit the
     * loader was HANDED, and every unit it actually moved, is at or under the
     * per-unit span. */
    CHECK(sStepBudgetMax <= STEP_BYTES_PIN,
          "a loader step was handed %u bytes, over the %u-byte unit bound",
          sStepBudgetMax, (u32)STEP_BYTES_PIN);
    CHECK(sStepMovedMax <= STEP_BYTES_PIN,
          "a loader step moved %u bytes, over the %u-byte unit bound",
          sStepMovedMax, (u32)STEP_BYTES_PIN);
    CHECK(gNdsPlayersVSPreviewPrepareStageCount ==
              (u32)NDS_PLAYERS_VS_PREPARE_READY,
          "expected %d preparation stages, ran %u",
          (int)NDS_PLAYERS_VS_PREPARE_READY,
          gNdsPlayersVSPreviewPrepareStageCount);
    CHECK(block->fkind == 5, "READY did not name the kind (%d)", block->fkind);
    CHECK(block->refs == 1u, "READY did not take the first reference");
    CHECK(block->load_cursor == NULL, "READY left the transaction open");
    CHECK(sFighterMain[5] != NULL,
          "READY published a slot whose closure was never committed");

    /* A SCREEN THAT NEVER HAS THE TIME: one step every third update, to the
     * end. */
    fixture_reset();
    frame_cost(FRAME_BUSY);
    block = &sNdsPlayersVSResidentBlocks[3];
    result = nNDSPlayersVSResidentAcquireRetry;
    for (updates = 1u; (updates <= 400u) &&
         (result == nNDSPlayersVSResidentAcquireRetry); updates++)
    {
        update_begin();
        result = ndsMNPlayersVSPreviewServiceCompactLoad(block, 5);
        CHECK(sNdsPlayersVSPreviewSteps <= 1u,
              "a busy update ran %u steps", sNdsPlayersVSPreviewSteps);
        if (sNdsPlayersVSPreviewSteps != 0u)
        {
            CHECK((updates - last_step_update) == 3u,
                  "steps at updates %u and %u", last_step_update, updates);
            last_step_update = updates;
        }
    }
    CHECK(result == nNDSPlayersVSResidentAcquireReady,
          "a busy screen never got its preview (%d)", (int)result);

    /* FOUR SLOTS SHARE ONE UPDATE.  Four cold transactions must not each get
     * the time: the bound is a property of the update. */
    fixture_reset();
    frame_cost(FRAME_QUIET);
    update_begin();
    {
        u32 i;
        for (i = 0u; i < 4u; i++)
        {
            sNdsPlayersVSResidentBlocks[i].load_cursor = (void *)(uptr)0xf0c1u;
            sNdsPlayersVSResidentBlocks[i].loading_fkind = (s32)i;
            sNdsPlayersVSResidentBlocks[i].load_generation =
                gNdsTaskmanHeapGeneration;
        }
        sRemainingBytes = LINK_DATA_BYTES * 4u;
        for (i = 0u; i < 4u; i++)
        {
            (void)ndsMNPlayersVSPreviewServiceCompactLoad(
                &sNdsPlayersVSResidentBlocks[i], (s32)i);
        }
    }
    CHECK(sNdsPlayersVSPreviewSteps > 1u, "four loads shared no update");
    update_check("four loads");

    /* The entry load frame is the declared exception and runs before BGM. */
    fixture_reset();
    frame_cost(FRAME_BUSY);
    sNdsPlayersVSPreviewEntryDrain = TRUE;
    block = &sNdsPlayersVSResidentBlocks[1];
    result = ndsMNPlayersVSPreviewServiceCompactLoad(block, 3);
    CHECK(result == nNDSPlayersVSResidentAcquireReady,
          "the entry load frame did not complete in one update (%d)",
          (int)result);

    printf(gFailures ? "BUDGET FAIL\n" : "BUDGET OK\n");
    return gFailures ? 1 : 0;
}
'''

STALE_MAIN = r'''
int main(void)
{
    NDSPlayersVSResidentBlock *block = &sNdsPlayersVSResidentBlocks[0];
    NDSPlayersVSResidentAcquireResult result;
    u32 i;

    /* A busy screen runs one step at a time, so the fixture can stop at any. */
    fixture_reset();
    frame_cost(FRAME_BUSY);

    /* Open the transaction, advance it partway, then rewind the scene under
     * it -- Results returning to CSS is exactly this. */
    for (i = 0u; (i < 32u) && (sStepCalls < 3u); i++)
    {
        update_begin();
        result = ndsMNPlayersVSPreviewServiceCompactLoad(block, 5);
        CHECK(result == nNDSPlayersVSResidentAcquireRetry,
              "a transaction under way answered %d", (int)result);
        if (block->load_cursor != NULL)
        {
            CHECK(block->load_generation == gNdsTaskmanHeapGeneration,
                  "the transaction did not record its resource generation");
        }
    }
    CHECK(block->load_tree_done == FALSE, "the fixture pack finished too early");

    gNdsTaskmanHeapGeneration++;
    update_begin();
    result = ndsMNPlayersVSPreviewServiceCompactLoad(block, 5);
    CHECK(result == nNDSPlayersVSResidentAcquireFail,
          "a transaction from the previous generation was allowed to continue "
          "(%d)", (int)result);
    CHECK(gNdsPlayersVSPreviewStaleCommitRejectCount == 1u,
          "the stale completion was not counted (%u)",
          gNdsPlayersVSPreviewStaleCommitRejectCount);
    CHECK(block->fkind == nFTKindNull,
          "a stale transaction published kind %d", block->fkind);
    CHECK(block->load_cursor == NULL, "a stale transaction stayed open");
    CHECK(sCancelCalls == 1u,
          "a stale transaction was not cleaned up (%u cancels)", sCancelCalls);

    /* A transaction that reaches the preparation stages is just as stale. */
    fixture_reset();
    block = &sNdsPlayersVSResidentBlocks[2];
    for (i = 0u; i < 128u; i++)
    {
        update_begin();
        if (ndsMNPlayersVSPreviewServiceCompactLoad(block, 4) !=
            nNDSPlayersVSResidentAcquireRetry) { break; }
        if (block->load_stage == NDS_PLAYERS_VS_PREPARE_OWNER) { break; }
    }
    CHECK(block->load_stage == NDS_PLAYERS_VS_PREPARE_OWNER,
          "could not park the fixture mid-preparation (stage %u)",
          block->load_stage);
    gNdsTaskmanHeapGeneration++;
    update_begin();
    result = ndsMNPlayersVSPreviewServiceCompactLoad(block, 4);
    CHECK(result == nNDSPlayersVSResidentAcquireFail,
          "a mid-preparation transaction survived a scene rewind (%d)",
          (int)result);
    CHECK(block->fkind == nFTKindNull,
          "a mid-preparation stale transaction published kind %d", block->fkind);

    printf(gFailures ? "STALE FAIL\n" : "STALE OK\n");
    return gFailures ? 1 : 0;
}
'''

CACHE_MAIN = r'''
/* Four cached closures, 0..3, each used after the one before it. */
static void cache_fill(void)
{
    u32 i;

    fixture_reset();
    frame_cost(FRAME_QUIET);
    for (i = 0u; i < 4u; i++)
    {
        sNdsPlayersVSResidentBlocks[i].fkind = (s32)i;
        sNdsPlayersVSResidentBlocks[i].last_use = ++sNdsPlayersVSPreviewUseClock;
    }
}

int main(void)
{
    NDSPlayersVSResidentAcquireResult result;

    /* A step back to the kind just left is a hit; the next miss retires the
     * one left alone longest, and goes on in the same update. */
    cache_fill();
    update_begin();
    result = ndsMNPlayersVSPreviewAcquireResidentKind(0);
    CHECK(result == nNDSPlayersVSResidentAcquireReady, "a cached kind missed");
    sNdsPlayersVSResidentBlocks[0].refs = 0u;
    result = ndsMNPlayersVSPreviewAcquireResidentKind(5);
    CHECK(result == nNDSPlayersVSResidentAcquireRetry,
          "a load began and answered %d", (int)result);
    CHECK((sRetiredCount == 1u) && (sRetiredKinds[0] == 1u),
          "%u closures retired, kind %u first", sRetiredCount,
          sRetiredKinds[0]);
    CHECK(sNdsPlayersVSResidentBlocks[1].load_cursor != NULL,
          "the room was made and not used in the same update");

    /* A closure a slot waits for makes no room, however old. */
    cache_fill();
    sNdsPlayersVSPreviewPending[2].acquire_pending = TRUE;
    sNdsPlayersVSPreviewPending[2].fkind = 0;
    update_begin();
    (void)ndsMNPlayersVSPreviewAcquireResidentKind(5);
    CHECK((sRetiredCount == 1u) && (sRetiredKinds[0] == 1u),
          "an awaited closure made room (%u retired, kind %u)", sRetiredCount,
          sRetiredKinds[0]);

    /* All referenced: the slot waits, and nothing is taken from another. */
    cache_fill();
    for (u32 i = 0u; i < 4u; i++) { sNdsPlayersVSResidentBlocks[i].refs = 1u; }
    update_begin();
    result = ndsMNPlayersVSPreviewAcquireResidentKind(5);
    CHECK((result == nNDSPlayersVSResidentAcquireRetry) &&
              (sRetiredCount == 0u), "a live closure was taken (%d, %u)",
          (int)result, sRetiredCount);

    /* A free block, but no gap in the region: the same order makes one. */
    cache_fill();
    sNdsPlayersVSResidentBlocks[3].fkind = nFTKindNull;
    sNdsPlayersVSResidentBlocks[3].base = NULL;
    sRegionFull = TRUE;
    update_begin();
    (void)ndsMNPlayersVSPreviewAcquireResidentKind(5);
    CHECK((sRetiredCount == 1u) && (sRetiredKinds[0] == 0u),
          "no room was made in a full region (%u retired, kind %u)",
          sRetiredCount, sRetiredKinds[0]);

    printf(gFailures ? "CACHE FAIL\n" : "CACHE OK\n");
    return gFailures ? 1 : 0;
}
'''


def vs_sources():
    """Verbatim production bodies from the character-select transaction."""
    request = function(VS, "ndsMNPlayersVSPreviewRequestLoadCancel")
    service = function(VS, "ndsMNPlayersVSPreviewServiceLoadCancel")
    for needle in ("changing_slot", "acquire_pending", "cancel_requested"):
        if needle not in request:
            raise AssertionError(f"extracted RequestLoadCancel lost '{needle}'")
    if "acquire_pending" not in service:
        raise AssertionError("extracted ServiceLoadCancel lost its demand re-check")
    return request, service


def allowance_sources():
    """What an update may spend: the stage and step enums, the costs a step
    starts with and the three functions, as they stand."""
    stages = braced(VS, r"^enum \{\s*\n\s*NDS_PLAYERS_VS_PREPARE_COMMIT = 0", True)
    steps = braced(VS, r"^enum \{\s*\n\s*NDS_PLAYERS_VS_STEP_RETIRE = 0", True)
    seeds = braced(VS, r"^static u32 sNdsPlayersVSPreviewStepCost\[", True)
    return stages + "\n" + steps + "\n" + seeds, "\n".join(
        function(VS, name) for name in ("ndsMNPlayersVSPreviewStepBegin",
                                        "ndsMNPlayersVSPreviewStepEnd",
                                        "ndsMNPlayersVSPreviewStepUpdate"))


def cache_source(mutation=None):
    body = "\n".join(
        [function(VS, "ndsMNPlayersVSPreviewRetireForRoom"),
         function(VS, "ndsMNPlayersVSPreviewKindIsAwaited"),
         "static NDSPlayersVSResidentAcquireResult\n" +
         braced(VS, r"^ndsMNPlayersVSPreviewAcquireResidentKind\(")])
    if mutation is not None:
        anchor, patched = mutation
        if body.count(anchor) != 1:
            raise AssertionError(f"negative-control anchor not unique: {anchor!r}")
        body = body.replace(anchor, patched)
    return body


def compact_source(mutation=None):
    body = "static NDSPlayersVSResidentAcquireResult\n" + COMPACT_BODY
    if mutation is not None:
        anchor, patched = mutation
        if body.count(anchor) != 1:
            raise AssertionError(f"negative-control anchor not unique: {anchor!r}")
        body = body.replace(anchor, patched)
    return body


def build_vs(main_text, mutation=None, with_compact=True, cancel_mutation=None,
             cache=False, cache_mutation=None):
    request, service = vs_sources()
    if cancel_mutation is not None:
        anchor, patched = cancel_mutation
        if request.count(anchor) + service.count(anchor) != 1:
            raise AssertionError(f"negative-control anchor not unique: {anchor!r}")
        request = request.replace(anchor, patched)
        service = service.replace(anchor, patched)
    pins = (f"#define LINK_DATA_BYTES {LINK_DATA_BYTES}u\n"
            f"#define STEP_BYTES_PIN {STEP_BYTES}u\n"
            f"#define NDS_PLAYERS_VS_LOAD_STEP_BYTES {STEP_BYTES}u\n"
            + "".join(f"#define {name} {pin_plain(VS, name)}u\n" for name in (
                "NDS_PLAYERS_VS_PREVIEW_STEP_COST_MAX",
                "NDS_PLAYERS_VS_PREVIEW_FRAME_REST")))
    allowance_state, allowance = allowance_sources()
    # The production functions stand between the fixture's state and the
    # programs' own update_begin, which opens an update with one of them.
    fixture = VS_FIXTURE.replace("/*@@ALLOWANCE@@*/", allowance)
    parts = [HEAD, pins, allowance_state, fixture, request, service]
    if with_compact:
        parts.append(compact_source(mutation))
    if cache:
        parts.append(cache_source(cache_mutation))
    parts.append(main_text)
    return "\n".join(parts)


# --------------------------------------------------------------------------
# The reader itself: real chunking, real running hash, real byte-lane pass.
# --------------------------------------------------------------------------

PACK_FIXTURE = r'''
#define NDS_PREVIEW_PACK_MAX_SECTIONS 4u
#define NDS_PREVIEW_PACK_NULL 0xffffffffu
#define NDS_SHELL_ARGMAX_ROSTER 0
#define NDS_COMPACT_BATTLE_FIGHTERS 0

typedef struct NDSPreviewPackSection {
    u32 asset_id; u32 data_offset; u32 data_bytes; u32 source_bytes;
    u32 first_span; u32 span_count; u32 roots_offset; u32 root_count;
} NDSPreviewPackSection;
typedef struct NDSPreviewPackFixup { u32 slot_offset; u32 target_offset; }
    NDSPreviewPackFixup;
typedef struct NDSPreviewPackSpan {
    u32 source_offset; u32 data_offset; u32 data_bytes;
} NDSPreviewPackSpan;
typedef struct NDSPreviewResident {
    u32 generation; u32 model_source_bytes;
    u8 *half_base; const void *half;
    u32 sorted_sections;
    NDSPreviewPackSection *sections; NDSPreviewPackSpan *spans;
} NDSPreviewResident;
/* The packs here carry no half-resolution table, and every kind is one of
 * the original twelve (no content rows). */
#define ndsPreviewHalfTable(load) ((void)(load), (const void *)0)
static s32 ndsPreviewKindIndex(s32 kind)
{
    return ((kind >= 0) && (kind < 12)) ? kind : -1;
}
typedef struct NDSRelocAssetHeader {
    u32 file_id; u32 data_size; u32 reloc_intern_offset; u32 reloc_extern_offset;
} NDSRelocAssetHeader;
typedef struct NDSRelocLoadedFile {
    void *data; u32 data_size;
    sb32 internal_fixups_applied; sb32 external_fixups_applied;
    u8 reserved[2];
} NDSRelocLoadedFile;

static NDSPreviewResident sNdsPreviewResidents[12];
static NDSRelocLoadedFile sLoadedFiles[8];
static u32 sLoadedFileCount;
static u32 sNdsRelocSceneGeneration = 3u;
static u32 gNdsPreviewPackStepCount;
static u32 gNdsPreviewPackStepByteMax;
static u32 sHaltReason;
static u32 sFsLockDepth;
static u32 sFsLockMaxRequest;   /* largest fread inside one lock span */

static void ndsFsLock(void) { sFsLockDepth++; }
static void ndsFsUnlock(void) { sFsLockDepth--; }

/* Redirect the extracted reader's I/O so the LARGEST SINGLE REQUEST -- which
 * is the span that would hold the filesystem mutex against a stream refill --
 * is measurable.  The file is real; only the call is instrumented. */
static u32 sReadMax;
static u32 sReadCalls;
static size_t harness_fread(void *dst, size_t size, size_t count, FILE *file)
{
    u32 bytes = (u32)(size * count);

    sReadCalls++;
    if (bytes > sReadMax) { sReadMax = bytes; }
    if ((sFsLockDepth != 0u) && (bytes > sFsLockMaxRequest))
    {
        sFsLockMaxRequest = bytes;
    }
    return fread(dst, size, count, file);
}
#define fread(d, s, n, f) harness_fread((d), (s), (n), (f))

static void ndsPreviewPackLoadHalt(u32 reason, u32 kind)
{
    sHaltReason = reason;
    printf("FAIL halt reason %u kind %u\n", reason, kind);
    exit(2);
}
static u32 ndsRelocReadBe32(const void *p)
{
    const u8 *b = p;
    return ((u32)b[0] << 24) | ((u32)b[1] << 16) | ((u32)b[2] << 8) | b[3];
}
static void ndsRelocWriteNative32(void *p, u32 v) { memcpy(p, &v, 4u); }
static void ndsRelocWriteNativePointer(void *p, void *v)
{
    /* A DS pointer slot is four bytes; a host pointer is eight, and writing
     * sizeof(v) here would clobber the NEXT word and make the decode check
     * below report damage the target never suffers. */
    u32 packed = (u32)(uptr)v;
    memcpy(p, &packed, 4u);
}
static NDSRelocLoadedFile *ndsRelocFindLoadedFileByAsset(u32 asset)
{
    (void)asset;
    return NULL;
}
static NDSRelocLoadedFile *ndsRelocRegisterLoadedFile(
    u32 asset, u32 flags, void *data, NDSRelocAssetHeader *header)
{
    NDSRelocLoadedFile *row = &sLoadedFiles[sLoadedFileCount++];
    (void)asset; (void)flags; (void)header;
    row->data = data;
    return row;
}
static sb32 ndsRelocNormalizeFighterAttributesFile(NDSRelocLoadedFile *f)
{
    (void)f;
    return TRUE;
}
static sb32 ndsRelocNormalizeBattleInterfaceSprites(NDSRelocLoadedFile *f)
{
    (void)f;
    return TRUE;
}
'''

PACK_MAIN = r'''
/* Build a synthetic FPC2 body: two sections, a big BE payload and a fixup
 * table, laid out exactly as the reader expects after the header. */
#define SEC0_BYTES 16384u
#define SEC1_BYTES (LINK_DATA_BYTES - SEC0_BYTES)
#define FIXUPS LINK_FIXUPS_PIN
#define SPANS 4u

static u8 sRaw[LINK_DATA_BYTES];
static NDSPreviewPackSection sSections[2];
static NDSPreviewPackFixup sFixups[FIXUPS];
static NDSPreviewPackSpan sSpanRows[SPANS];
static u8 sArena[LINK_DATA_BYTES + 4096u];

int main(void)
{
    NDSPreviewPackLoad *load;
    FILE *file;
    u32 i;
    u32 expect_data_hash;
    u32 expect_fixup_hash;
    u32 steps = 0u;
    s32 step;
    u32 moved;
    u32 total_moved = 0u;

    for (i = 0u; i < LINK_DATA_BYTES; i++) { sRaw[i] = (u8)(i * 7u + 3u); }
    sSections[0].asset_id = 0x101u;
    sSections[0].data_offset = 0u;
    sSections[0].data_bytes = SEC0_BYTES;
    sSections[0].source_bytes = SEC0_BYTES;
    sSections[0].span_count = 2u;
    sSections[1].asset_id = 0x102u;
    sSections[1].data_offset = SEC0_BYTES;
    sSections[1].data_bytes = SEC1_BYTES;
    sSections[1].source_bytes = SEC1_BYTES;
    sSections[1].first_span = 2u;
    sSections[1].span_count = 2u;
    for (i = 0u; i < FIXUPS; i++)
    {
        sFixups[i].slot_offset = (i * 64u) & ~3u;
        sFixups[i].target_offset = SEC0_BYTES + ((i * 32u) % SEC1_BYTES);
    }
    for (i = 0u; i < SPANS; i++)
    {
        u32 half = (i < 2u) ? 0u : 1u;
        sSpanRows[i].source_offset = (i & 1u) ? 8u : 0u;
        sSpanRows[i].data_offset = (i & 1u) ? 8u : 0u;
        sSpanRows[i].data_bytes = (half == 0u) ? 8u : 8u;
    }
    expect_data_hash = ndsPreviewHash(sRaw, LINK_DATA_BYTES, 2166136261u);
    expect_fixup_hash = 2166136261u;
    for (i = 0u; i < FIXUPS; i++)
    {
        expect_fixup_hash = ndsPreviewHash(&sFixups[i], sizeof(sFixups[i]),
                                           expect_fixup_hash);
    }

    file = tmpfile();
    CHECK(file != NULL, "tmpfile unavailable");
    if (file == NULL) { return 1; }
    (void)fwrite(sRaw, 1u, LINK_DATA_BYTES, file);
    (void)fwrite(sFixups, sizeof(sFixups[0]), FIXUPS, file);
    (void)fwrite(sSpanRows, sizeof(sSpanRows[0]), SPANS, file);
    rewind(file);

    load = &sNdsPreviewPackLoads[0];
    memset(load, 0, sizeof(*load));
    load->file = file;
    load->data = sArena;
    load->sections = (NDSPreviewPackSection *)(sArena + LINK_DATA_BYTES);
    memcpy(load->sections, sSections, sizeof(sSections));
    load->spans = (NDSPreviewPackSpan *)(load->sections + 2u);
    load->data_bytes = LINK_DATA_BYTES;
    load->fixup_count = FIXUPS;
    load->span_count = SPANS;
    load->data_hash = expect_data_hash;
    load->fixup_hash = expect_fixup_hash;
    load->span_hash = ndsPreviewHash(sSpanRows, sizeof(sSpanRows), 2166136261u);
    load->model_source_bytes = SEC1_BYTES;
    load->section_count = 2u;
    load->generation = sNdsRelocSceneGeneration;
    load->fkind = 5;
    load->hash = 2166136261u;
    load->state = NDS_FPC_STATE_READ;

    do
    {
        moved = 0u;
        step = ndsRelocPreviewFighterLoadStep(load, STEP_BYTES_PIN, &moved);
        steps++;
        total_moved += moved;
        CHECK(moved <= STEP_BYTES_PIN,
              "step %u moved %u bytes, over the %u-byte unit bound",
              steps, moved, (u32)STEP_BYTES_PIN);
        CHECK(steps < 4096u, "the reader never finished");
    } while ((step == NDS_PREVIEW_PACK_STEP_IN_PROGRESS) && (steps < 4096u));

    CHECK(step == NDS_PREVIEW_PACK_STEP_DONE,
          "the reader did not complete (%d)", (int)step);
    CHECK(sReadMax <= STEP_BYTES_PIN,
          "a single filesystem request was %u bytes, over the %u-byte bound",
          sReadMax, (u32)STEP_BYTES_PIN);
    CHECK(sFsLockMaxRequest <= STEP_BYTES_PIN,
          "the filesystem lock was held across a %u-byte request",
          sFsLockMaxRequest);
    CHECK(sFsLockDepth == 0u, "the reader leaked a filesystem lock");
    CHECK(load->state == NDS_FPC_STATE_STAGED,
          "the completed transaction is not staged (%u)", (u32)load->state);
    CHECK(load->file == NULL, "the completed transaction kept its file open");

    /* The chunked read must reproduce the whole payload byte-lane normalized,
     * which is the one-pass replacement for read-all / hash-all / swap-all. */
    for (i = 0u; i < LINK_DATA_BYTES; i += 4u)
    {
        u32 want = ndsRelocReadBe32(&sRaw[i]);
        u32 got;
        memcpy(&got, &sArena[i], 4u);
        if (want != got)
        {
            /* A fixup may legitimately have overwritten this word. */
            u32 j;
            int patched = 0;
            for (j = 0u; j < FIXUPS; j++)
            {
                if (sFixups[j].slot_offset == i) { patched = 1; break; }
            }
            CHECK(patched, "word at %u decoded wrong (%08x != %08x)",
                  i, got, want);
        }
    }

    printf(gFailures ? "READER FAIL\n" : "READER OK\n");
    return gFailures ? 1 : 0;
}
'''


def pack_sources(mutation=None):
    state_enum = braced(PACK, r"enum \{\s*\n\s*NDS_FPC_STATE_FREE", True)
    # The record is typedef'd ahead (its users precede it) and defined here.
    record = ("typedef struct NDSPreviewPackLoad NDSPreviewPackLoad;\n" +
              braced(PACK, r"^struct NDSPreviewPackLoad \{", True))
    step = function(PACK, "ndsRelocPreviewFighterLoadStep")
    if mutation is not None:
        anchor, patched = mutation
        if step.count(anchor) != 1:
            raise AssertionError(f"negative-control anchor not unique: {anchor!r}")
        step = step.replace(anchor, patched)
    return "\n".join([
        state_enum,
        record,
        "static NDSPreviewPackLoad sNdsPreviewPackLoads[5];",
        function(PACK, "ndsPreviewHash"),
        function(PACK, "ndsPreviewRange"),
        function(PACK, "ndsPreviewSectionContains"),
        function(PACK, "ndsPreviewPackLoadRelease"),
        step,
    ])


def build_pack(mutation=None):
    pins = (f"#define LINK_DATA_BYTES {LINK_DATA_BYTES}u\n"
            f"#define LINK_FIXUPS_PIN {LINK_FIXUPS}u\n"
            f"#define STEP_BYTES_PIN {STEP_BYTES}u\n"
            "#define NDS_PREVIEW_PACK_STEP_FAIL 0\n"
            "#define NDS_PREVIEW_PACK_STEP_IN_PROGRESS 1\n"
            "#define NDS_PREVIEW_PACK_STEP_DONE 2\n")
    return "\n".join([HEAD, pins, PACK_FIXTURE, pack_sources(mutation), PACK_MAIN])


def bounded(text, limit=2400):
    text = (text or "").strip()
    return text if len(text) <= limit else text[:limit] + "... [truncated]"


class CssPreviewTransactionTest(unittest.TestCase):
    MAX_LOG = 2400

    def run_host(self, source_text, tag, expect_success=True):
        compiler = next((shutil.which(c) for c in ("clang", "gcc", "cc")
                         if shutil.which(c)), None)
        self.assertIsNotNone(compiler, "Host C compiler required (clang/gcc/cc)")
        version = subprocess.run([compiler, "--version"], capture_output=True)
        is_clang = b"clang" in version.stdout.lower()
        error_cap = ["-ferror-limit=8"] if is_clang else ["-fmax-errors=8"]
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / f"css_tx_{tag}.c"
            program = Path(directory) / f"css_tx_{tag}.exe"
            source.write_text(source_text, encoding="utf-8")
            built = subprocess.run(
                [compiler, "-std=c11", "-Wall", "-Wextra",
                 "-Wno-unused-function", "-Wno-unused-parameter",
                 *error_cap, str(source), "-o", str(program)],
                capture_output=True)
            self.assertEqual(
                built.returncode, 0,
                "host build failed:\n"
                f"{bounded(built.stderr.decode('utf-8', 'replace'), self.MAX_LOG)}")
            ran = subprocess.run([str(program)], capture_output=True, timeout=60)
            out = ran.stdout.decode("utf-8", "replace")
            if expect_success:
                self.assertEqual(
                    ran.returncode, 0,
                    f"host run failed:\n{bounded(out, self.MAX_LOG)}")
            return ran.returncode, out

    # -- 1. cancellation ---------------------------------------------------
    def test_cancel_respects_a_shared_in_flight_kind(self):
        self.run_host(build_vs(CANCEL_MAIN, with_compact=False), "cancel")

    def test_control_cancel_without_shared_demand_check(self):
        """MUTATION: drop RequestLoadCancel's other-slot early return.

        With `return;` turned into a no-op statement, one slot moving its
        cursor marks a closure two slots are waiting on, and the fixture's
        first assertion must fire.  If this control PASSES, the shared-kind
        guard is no longer load-bearing -- fix the patch, not the source.
        """
        code, out = self.run_host(
            build_vs(CANCEL_MAIN, with_compact=False,
                     cancel_mutation=(
                         "(sNdsPlayersVSPreviewPending[i].fkind == fkind))\n"
                         "        {\n            return;",
                         "(sNdsPlayersVSPreviewPending[i].fkind == fkind))\n"
                         "        {\n            (void)0;")),
            "cancel_ctl", expect_success=False)
        self.assertNotEqual(code, 0, f"negative control passed:\n{bounded(out)}")

    # -- 2. an update's time -----------------------------------------------
    def test_steps_share_an_update_and_fit_it(self):
        self.run_host(build_vs(BUDGET_MAIN), "budget")

    def test_control_unbounded_unit_breaks_the_bound(self):
        """MUTATION: hand the loader the whole pack instead of one unit.

        The step's NDS_PLAYERS_VS_LOAD_STEP_BYTES becomes a 64 KiB span, i.e.
        a time check after one huge blocking read.  The unit and the update
        assertions must both fire.
        """
        code, out = self.run_host(
            build_vs(BUDGET_MAIN,
                     mutation=("(drain != FALSE) ? 0u : NDS_PLAYERS_VS_LOAD_STEP_BYTES,",
                               "(drain != FALSE) ? 0u : 64u * 1024u,")),
            "budget_ctl", expect_success=False)
        self.assertNotEqual(code, 0, f"negative control passed:\n{bounded(out)}")
        self.assertIn("unit bound", out)
        self.assertIn("steps left the frame", out)

    def test_control_without_the_time_check(self):
        """MUTATION: read on without asking whether the unit still fits."""
        code, out = self.run_host(
            build_vs(BUDGET_MAIN,
                     mutation=("        if (ndsMNPlayersVSPreviewStepBegin("
                               "NDS_PLAYERS_VS_STEP_READ) == FALSE)",
                               "        if (0)")),
            "time_ctl", expect_success=False)
        self.assertNotEqual(code, 0, f"negative control passed:\n{bounded(out)}")
        self.assertIn("steps left the frame", out)

    # -- 3. staleness ------------------------------------------------------
    def test_stale_completion_is_rejected(self):
        self.run_host(build_vs(STALE_MAIN), "stale")

    def test_control_without_generation_guard(self):
        """MUTATION: remove the resource-generation comparison.

        `block->load_generation != gNdsTaskmanHeapGeneration` becomes a
        constant FALSE, so a transaction opened before a scene rewind keeps
        running and can publish into the new generation's arena.
        """
        code, out = self.run_host(
            build_vs(STALE_MAIN,
                     mutation=("    if (block->load_generation != gNdsTaskmanHeapGeneration)",
                               "    if (0)")),
            "stale_ctl", expect_success=False)
        self.assertNotEqual(code, 0, f"negative control passed:\n{bounded(out)}")

    # -- 4. the cache ------------------------------------------------------
    def test_room_is_made_in_order_of_last_use(self):
        self.run_host(build_vs(CACHE_MAIN, cache=True), "cache")

    def test_control_first_closure_found_makes_room(self):
        """MUTATION: take the first cached closure instead of the oldest."""
        code, out = self.run_host(
            build_vs(CACHE_MAIN, cache=True, cache_mutation=(
                "((s32)(candidate->last_use - victim->last_use) < 0)", "(0)")),
            "cache_ctl", expect_success=False)
        self.assertNotEqual(code, 0, f"negative control passed:\n{bounded(out)}")

    def test_control_awaited_closure_makes_room(self):
        """MUTATION: forget that a slot waits for a loaded closure."""
        code, out = self.run_host(
            build_vs(CACHE_MAIN, cache=True, cache_mutation=(
                "(ndsMNPlayersVSPreviewKindIsAwaited(candidate->fkind) ==\n"
                "                  FALSE)", "(1)")),
            "await_ctl", expect_success=False)
        self.assertNotEqual(code, 0, f"negative control passed:\n{bounded(out)}")

    # -- 5. the reader itself ----------------------------------------------
    def test_reader_chunks_every_span(self):
        self.run_host(build_pack(), "reader")

    def test_control_reader_reads_the_whole_payload_at_once(self):
        """MUTATION: restore the single unbounded payload read.

        The READ clamp becomes `chunk = load->data_bytes - load->cursor;`, i.e.
        the shipped one-call behaviour, and the per-request and per-step bounds
        must both fire.
        """
        code, out = self.run_host(
            build_pack(mutation=(
                "            chunk = byte_budget & ~3u;",
                "            chunk = load->data_bytes - load->cursor;")),
            "reader_ctl", expect_success=False)
        self.assertNotEqual(code, 0, f"negative control passed:\n{bounded(out)}")


if __name__ == "__main__":
    unittest.main()
