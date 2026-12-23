/* Compile the original BattleShip object-manager translation unit.
 * Provides real gcSetupObjman, gcRunAll, gcDrawAll, gcMakeGObjSPAfter,
 * gcAddGObjProcess, gcAddGObjDisplay, gcGetGObjSetNextAlloc, and the
 * free-list/object-pool bookkeeping used by startup scene setup. */

#include <sys/controller.h>
#include <sc/scene.h>
#include <string.h>

#include <nds/nds_controller.h>

/* R2-07 R3 bracket. `gcRunAll` IS the Results scene's `task_update`, so it is
 * the exact span between the controller publish (which measurably leaves
 * `button_tap` holding START) and `mnVSResultsCheckExit` inside it (which
 * measurably reads zero). The scene's setup table lives in a different
 * translation unit, so renaming the definition here leaves that table pointing
 * at this wrapper -- the same-file trap that makes this trick useless for
 * `mnVSResultsCheckExit` does not apply.
 *
 * Delete once the tap defect is closed; this is an instrument, not a seam. */
#include <nds/nds_os.h>
#include <nds/nds_itcm_placement.h>

#define gcRunAll ndsBaseGcRunAll
#define gcSetupObjman ndsBaseGcSetupObjman
#define gcMakeGObjSPAfter ndsBaseGcMakeGObjSPAfter
/* P4 Sonic: Remix's destroyed_target_fix_ at gcEjectGObj's head (the
 * wrapper below). The source's two deferred ejects inside this file call
 * the body directly; the request that deferred them came through here. */
#define gcEjectGObj ndsBaseGcEjectGObj
/* Every GObj joins and leaves its link through these two, so the run list
 * below learns of each. The definitions' argument text (`GObj *this_gobj`)
 * keeps the source bodies under base names; the calls take the hooks. */
static void ndsGcLinkGObj(GObj *gobj, GObj *link_gobj);
static void ndsGcUnlinkGObj(GObj *gobj);
#define gcLinkGObjAfter(gobj, link) NDS_GC_LINK_##gobj, link)
#define NDS_GC_LINK_GObj ndsBaseGcLinkGObjAfter(GObj
#define NDS_GC_LINK_this_gobj ndsGcLinkGObj(this_gobj
#define NDS_GC_LINK_new_gobj ndsGcLinkGObj(new_gobj
#define gcRemoveGObjFromLinkedList(gobj) NDS_GC_UNLINK_##gobj)
#define NDS_GC_UNLINK_GObj ndsBaseGcRemoveGObjFromLinkedList(GObj
#define NDS_GC_UNLINK_gobj ndsGcUnlinkGObj(gobj
#define NDS_GC_UNLINK_this_gobj ndsGcUnlinkGObj(this_gobj
/* P2-6 (2026-10-02): the process dispatch gcRunAll calls once per process,
 * 160 B ranked first among the census's ITCM admissions (1p-pf14r-st11:
 * 6,945 non-memory stall cycles a byte in .text.hot), into the room the
 * texgen and sweep work freed. */
#include <sys/objtypes.h>
GObjProcess *gcRunGObjProcess(GObjProcess *gobjproc) NDS_ITCM_PACK2_CODE;
#include <battleship_overlay/src/sys/objman.c>
#undef gcRunAll
#undef gcSetupObjman
#undef gcMakeGObjSPAfter
#undef gcLinkGObjAfter
#undef NDS_GC_LINK_GObj
#undef NDS_GC_LINK_this_gobj
#undef NDS_GC_LINK_new_gobj
#undef gcRemoveGObjFromLinkedList
#undef NDS_GC_UNLINK_GObj
#undef NDS_GC_UNLINK_gobj
#undef NDS_GC_UNLINK_this_gobj

/* The run list (2026-12-21). gcRunAll first visits every GObj of every link
 * to run the few that have a run function: ~80 objects with four fighters, a
 * cache line each, ~4,000 ticks a tick to find a handful. These are those, in
 * the walk's own order. A run function is given when a GObj is made (the
 * writes that replace one are to another, or to NULL, which the pass tests),
 * so the list changes only when such a GObj joins a link or a listed one
 * leaves; it is then made again from the links. */
#define NDS_GC_RUN_LIST_MAX 32u
static GObj *sNdsGcRunList[NDS_GC_RUN_LIST_MAX];
static u32 sNdsGcRunListCount;
static u32 sNdsGcRunListValid;

static void ndsGcLinkGObj(GObj *gobj, GObj *link_gobj)
{
    ndsBaseGcLinkGObjAfter(gobj, link_gobj);
    if (gobj->func_run != NULL)
    {
        sNdsGcRunListValid = FALSE;
    }
}

static void ndsGcUnlinkGObj(GObj *gobj)
{
    u32 i;

    ndsBaseGcRemoveGObjFromLinkedList(gobj);
    for (i = 0u; i < sNdsGcRunListCount; i++)
    {
        if (sNdsGcRunList[i] == gobj)
        {
            sNdsGcRunListValid = FALSE;
            break;
        }
    }
}

/* FALSE when the links hold more run functions than the list: the pass then
 * walks the links, as the source does. */
static s32 ndsGcRunListBuild(void)
{
    u32 count = 0u;
    u32 i;

    sNdsGcRunListCount = 0u;
    for (i = 0u; i < GC_COMMON_MAX_LINKS; i++)
    {
        GObj *gobj;

        for (gobj = gGCCommonLinks[i]; gobj != NULL; gobj = gobj->link_next)
        {
            if (gobj->func_run == NULL)
            {
                continue;
            }
            if (count >= NDS_GC_RUN_LIST_MAX)
            {
                return FALSE;
            }
            sNdsGcRunList[count++] = gobj;
        }
    }
    sNdsGcRunListCount = count;
    sNdsGcRunListValid = TRUE;
    return TRUE;
}

/* objman.c:2203 gcRunAll, its first half over the run list. When a run
 * function changes the list, the rest of the pass is the source's own walk
 * from where it stands, so an object made ahead of it still runs this tick. */
static void NDS_ITCM_PACK2_CODE ndsGcRunAll(void)
{
    GObjProcess *gobjproc;
    GObj *gobj = NULL;
    s32 link = -1;              /* the walk starts at link 0 */
    s32 i;
    u32 n;

    sGCRunStatus = nGCRunStatusDefault;
    gGCCurrentCommon = NULL;
    gGCCurrentProcess = NULL;

    if ((sNdsGcRunListValid != FALSE) || (ndsGcRunListBuild() != FALSE))
    {
        link = GC_COMMON_MAX_LINKS;
        for (n = 0u; n < sNdsGcRunListCount; n++)
        {
            gobj = sNdsGcRunList[n];
            if ((gobj->flags & GOBJ_FLAG_NORUN) || (gobj->func_run == NULL))
            {
                continue;
            }
            i = gobj->link_id;
            gobj = gcRunGObj(gobj);
            if (sNdsGcRunListValid == FALSE)
            {
                link = i;
                break;
            }
        }
    }
    while (link < GC_COMMON_MAX_LINKS)
    {
        while ((link >= 0) && (gobj != NULL))
        {
            if (!(gobj->flags & GOBJ_FLAG_NORUN) && (gobj->func_run != NULL))
            {
                gobj = gcRunGObj(gobj);
            }
            else gobj = gobj->link_next;
        }
        link++;
        if (link < GC_COMMON_MAX_LINKS)
        {
            gobj = gGCCommonLinks[link];
        }
    }
    for (i = ARRAY_COUNT(sGCProcessQueue) - 1; i >= 0; i--)
    {
        gobjproc = sGCProcessQueue[i];

        while (gobjproc != NULL)
        {
            if (gobjproc->is_paused == FALSE)
            {
                gobjproc = gcRunGObjProcess(gobjproc);
            }
            else gobjproc = gobjproc->priority_next;
        }
    }
}

#undef gcEjectGObj
void ndsP4SonicOnEjectGObj(GObj *gobj);

void gcEjectGObj(GObj *gobj)
{
    ndsP4SonicOnEjectGObj(gobj);
    ndsBaseGcEjectGObj(gobj);
}

extern void ndsBaseGcSetupObjman(GCSetup *setup);

#include <nds/nds_arm9_wram.h>

_Static_assert(sizeof(GObj) <= NDS_ARM9_WRAM_GOBJ_BYTES, "WRAM GObj slot");
_Static_assert(sizeof(DObj) <= NDS_ARM9_WRAM_DOBJ_BYTES, "WRAM DObj slot");

/* P2-2p8: a battle fighter's GObj and its top joint are the sim's most
 * re-read objects after the FTStruct (ftGetStruct alone fills the GObj's
 * line ~20 times a frame), so they come from ARM9 shared WRAM. A donated
 * slot joins the free list like any pool object and is dropped with the
 * lists at the next gcSetupObjman, which also resets the slot count, so a
 * slot is never on a list twice. */
static u32 sNdsGcWramObjSlotsUsed;

/* His other joints lie where a cache line begins 16 bytes in (2026-12-23): what a walk
 * up the skeleton reads of one, its parent and its transform, is then in two lines, and
 * was in three at most of the places the pool gave. A hundred are read for every
 * picture. He takes them first, so in the walk's order; what he leaves is anybody's. */
#define NDS_GC_JOINTS 36u               /* nFTPartsJointNumMax but the top one */
#define NDS_GC_JOINT_BYTES 160u
#define NDS_GC_JOINTS_KEEP_FREE (96u * 1024u)
_Static_assert((offsetof(DObj, parent) >= 16u) &&
                   (offsetof(DObj, translate) >= 16u) &&
                   (offsetof(DObj, scale) + sizeof(((DObj *)0)->scale) <= 80u) &&
                   (16u + sizeof(DObj) <= NDS_GC_JOINT_BYTES) &&
                   ((NDS_GC_JOINT_BYTES % 32u) == 0u),
               "a joint's parent and transform fill two cache lines");

static void ndsGcDonateFighterJoints(void)
{
    extern volatile u32 gNdsSceneManagerCurrIsBattle;
    u8 *block;
    u32 i;

    if ((gNdsSceneManagerCurrIsBattle == 0u) ||
        ((uintptr_t)gSYTaskmanGeneralHeap.end <
         (uintptr_t)gSYTaskmanGeneralHeap.ptr + NDS_GC_JOINTS_KEEP_FREE))
    {
        return;
    }
    block = syTaskmanMalloc(NDS_GC_JOINTS * NDS_GC_JOINT_BYTES, 32u);
    for (i = NDS_GC_JOINTS; i-- != 0u;)
    {
        DObj *dobj = (DObj *)(void *)(block + i * NDS_GC_JOINT_BYTES + 16u);

        dobj->alloc_free = sGCDrawHead;
        sGCDrawHead = dobj;
    }
}

void ndsGcDonateFighterObjs(void)
{
    u8 *slot;
    GObj *gobj;
    DObj *dobj;

    if ((sNdsGcWramObjSlotsUsed >= NDS_ARM9_WRAM_OBJ_SLOTS) ||
        (sGCCommonSize > NDS_ARM9_WRAM_GOBJ_BYTES) ||
        (sGCDrawSize > NDS_ARM9_WRAM_DOBJ_BYTES))
    {
        return;
    }
    ndsGcDonateFighterJoints();
    slot = (u8 *)NDS_ARM9_WRAM_OBJ_BASE +
           sNdsGcWramObjSlotsUsed *
               (NDS_ARM9_WRAM_GOBJ_BYTES + NDS_ARM9_WRAM_DOBJ_BYTES);
    sNdsGcWramObjSlotsUsed++;
    gobj = (GObj *)(void *)slot;
    gobj->link_next = sGCCommonHead;
    sGCCommonHead = gobj;
    dobj = (DObj *)(void *)(slot + NDS_ARM9_WRAM_GOBJ_BYTES);
    dobj->alloc_free = sGCDrawHead;
    sGCDrawHead = dobj;
}

/* AN EXHAUSTED ARENA IS A FROZEN GAME, SO THE LAST FEW KILOBYTES ARE NOT FOR
 * COSMETICS.
 *
 * The source protects itself once, at GO: ifCommonSetMaxNumGObj latches the
 * GObj count when less than 25 KiB is free. That caps GObjs, not bytes. Every
 * pool behind a GObj -- DObj (136 B a node), MObj, AObj, XObj -- still grows
 * from the same arena on demand and never shrinks, so a long match on a heavy
 * pair keeps creeping. Measured 2026-09-20, Kirby/Mario on Dream Land: 19.9 KB
 * free at GO, then `MALLOCOVF req=136 head=56` under
 * efManagerMakeEffect(dEFManagerDamageFlyOrbsEffectDesc) -> gcAddChildForDObj,
 * which is ndsSyMallocOverflowHalt: the match freezes on a hit spark.
 *
 * Every effect maker already handles a NULL GObj -- it is what the source
 * returns when the GObj cap or the effect-struct pool is spent -- so below the
 * floor an EFFECT GObj is refused exactly that way. Fighters, weapons, items
 * and the interface are untouched: they are gameplay, and they are why the
 * floor exists. 8 KiB covers the largest effect tree (DeadExplode builds
 * about twenty DObjs) with room left for the allocation that is not an
 * effect. Counted, because a refused effect is a missing effect. */
#define NDS_GC_EFFECT_ARENA_FLOOR_BYTES 8192u
volatile u32 gNdsGcEffectArenaFloorRefusals;

/* The serial lives in the GObj: buffer_mask is 8-aligned, so the word after
 * camera_tag belongs to no field. Until 2026-12-22 a table of 128 slots by
 * address held it, and of two objects that shared a slot the older one had no
 * serial from then on: it drew by the generic path for the rest of its life,
 * at a multiple of the cost, and Link's bomb half a texel off. */
_Static_assert(offsetof(GObj, buffer_mask) ==
                   (offsetof(GObj, camera_tag) + (2u * sizeof(u32))),
               "a GObj has no free word after camera_tag");
typedef u32 __attribute__((may_alias)) NDSGcNdlSerial;

static inline NDSGcNdlSerial *ndsGcNdlSerial(const GObj *gobj)
{
    return (NDSGcNdlSerial *)((uintptr_t)gobj + offsetof(GObj, camera_tag) +
                              sizeof(u32));
}

/* Never restarted: a record of the scene before (renderer_adapter_stage.c
 * keeps 64) must not match an object of this one. */
static u32 sNdsGcNdlNextSerial = 1u;
volatile u32 gNdsGcNdlLifetimeStampCount;
volatile u32 gNdsGcNdlLifetimeReuseCount;
volatile u32 gNdsGcNdlLifetimeReuseGObj;
volatile u32 gNdsGcNdlLifetimeReuseOldSerial;
volatile u32 gNdsGcNdlLifetimeReuseNewSerial;
volatile u32 gNdsGcNdlLifetimeStampKindCount[4];
volatile u32 gNdsGcNdlLifetimeReuseKindCount[4];

static sb32 ndsGcIsNdlLifetimeKind(u32 id)
{
    return ((id == nGCCommonKindEffect) ||
            (id == nGCCommonKindWeapon) ||
            (id == nGCCommonKindItem) ||
            (id == nGCCommonKindGround)) ? TRUE : FALSE;
}

static void ndsGcRecordNdlLifetime(GObj *gobj)
{
    u32 kind_index;
    u32 old_serial;
    u32 new_serial;

    if (gobj == NULL)
    {
        return;
    }
    switch (gobj->id)
    {
    case nGCCommonKindEffect: kind_index = 0u; break;
    case nGCCommonKindWeapon: kind_index = 1u; break;
    case nGCCommonKindItem:   kind_index = 2u; break;
    case nGCCommonKindGround: kind_index = 3u; break;
    default: return;
    }
    if (sNdsGcNdlNextSerial == 0u)
    {
        sNdsGcNdlNextSerial = 1u;
    }
    /* A slot of the pool that never was a tracked object holds anything. */
    old_serial = *ndsGcNdlSerial(gobj);
    if (old_serial >= sNdsGcNdlNextSerial)
    {
        old_serial = 0u;
    }
    new_serial = sNdsGcNdlNextSerial++;
    if (old_serial != 0u)
    {
        NDS_DIAG(gNdsGcNdlLifetimeReuseCount++);
        gNdsGcNdlLifetimeReuseGObj = (u32)(uintptr_t)gobj;
        gNdsGcNdlLifetimeReuseOldSerial = old_serial;
        gNdsGcNdlLifetimeReuseNewSerial = new_serial;
        gNdsGcNdlLifetimeReuseKindCount[kind_index]++;
    }
    gNdsGcNdlLifetimeStampCount++;
    gNdsGcNdlLifetimeStampKindCount[kind_index]++;
    *ndsGcNdlSerial(gobj) = new_serial;
}

u32 ndsGcGetGObjLifetimeSerial(const GObj *gobj)
{
    if ((gobj == NULL) || (ndsGcIsNdlLifetimeKind(gobj->id) == FALSE))
    {
        return 0u;
    }
    return *ndsGcNdlSerial(gobj);
}

GObj *gcMakeGObjSPAfter(u32 id, void (*func_run)(GObj*), u8 link, u32 priority)
{
    GObj *gobj;

    if ((id == nGCCommonKindEffect) &&
        (gSYTaskmanGeneralHeap.ptr != NULL) &&
        (((uintptr_t)gSYTaskmanGeneralHeap.end -
          (uintptr_t)gSYTaskmanGeneralHeap.ptr) < NDS_GC_EFFECT_ARENA_FLOOR_BYTES))
    {
        NDS_DIAG(gNdsGcEffectArenaFloorRefusals++);
        return NULL;
    }
    gobj = ndsBaseGcMakeGObjSPAfter(id, func_run, link, priority);
    if ((gobj != NULL) && (ndsGcIsNdlLifetimeKind(id) != FALSE))
    {
        ndsGcRecordNdlLifetime(gobj);
    }
    return gobj;
}

/* Size the GObj thread stack pool for a DS coroutine, once, for every scene.
 *
 * This is the seam that makes the 2026-08-03 announcer freeze structurally
 * impossible. BattleShip gives a GObj thread 1536 bytes (`sizeof(u64) * 192`,
 * e.g. scvsbattle.c:47) drawn from the taskman arena at scene setup and
 * recycled through gcEjectGObjStack, and hands the top of that block to
 * `osCreateThread`. The port ignored it and mallocd a private 4 KiB coroutine
 * stack at the thread's FIRST START instead -- which, on a heap measured with
 * zero headroom, failed for the announcer at logic frame 390 and returned
 * silently while gcRunGObjProcess was already blocked in osRecvMesg waiting for
 * that thread to post. Raising the block here lets osCreateThread build the
 * coroutine in BattleShip's own pooled storage, so nothing is allocated at
 * thread-start time at all.
 *
 * `gcSetupObjman` is called from exactly one place -- taskman.c:1309, a
 * different translation unit -- so the rename interposes cleanly.
 *
 * Cost is arena, not heap, and the arena is where the headroom is: measured
 * 2026-08-03 at the frozen stop, arena headroom 149,840 bytes against a C heap
 * whose sbrk had reached its ceiling exactly. Roughly 2.7 KiB more per
 * concurrently live GObj thread, of which that battle had at most three.
 *
 * A setup that also preallocates the stack array is dropped rather than
 * re-carved: syTaskmanStartTask sized that array from the ORIGINAL stride, so
 * walking it at the raised one would run off the end. Every shipped setup
 * passes `gobjthreadstacks_num == 0` already, which makes gcGetGObjStackOfSize
 * grow the pool from the arena on demand -- the path this keeps. */
/* Cycle 109: give the AObj free list the contiguous block BattleShip already
 * asks for, and that nothing has ever supplied.
 *
 * `gcSetupObjman` threads `setup->aobjs[0 .. aobjs_num-1]` into `sGCAnimHead`
 * in ascending address order (objman.c:2462-2475) -- the same pooling the
 * comment above describes for GObj thread stacks. `aobjs_num` is **zero in
 * every scene**: an `rg` over `src/`, `sc/` and `vs/` finds no writer at all.
 * So `sGCAnimHead` starts NULL and `gcGetAObjSetNextAlloc` takes its
 * one-AObj-at-a-time fallback (objman.c:640-645), meaning every AObj in the
 * game is an individual 36-byte `syTaskmanMalloc` interleaved with everything
 * else the scene allocates.
 *
 * That scatter is the measured top cost in BOTH hot animation functions. Per
 * the cycle-106 whole-match profile, walking the resulting linked list costs
 * `aobj->kind` **24.1 cyc/ex over 143,916 executions = 20.9% of
 * `gcPlayDObjAnimJoint`**, and `aobj->track` **29.6 cyc/ex = 6.7% of
 * `ftAnimParseDObjFigatree`** -- about 6.2M cycles of pointer chasing between
 * them, on a machine whose non-idle CPI is 2.85. 143,916 visits over ~400
 * census regions is ~360 live AObj; at 36 bytes that is 12,960 bytes against a
 * 4 KB D-cache, so the set can never be resident and each scattered node is a
 * fresh miss. Contiguity cannot make it resident either, but 36-byte nodes in
 * ascending order share 32-byte lines, so a sequential walk stops paying two
 * lines per node.
 *
 * This changes no struct, no data format and no arithmetic -- allocation
 * locality only, so behavior is bit-identical.
 *
 * Heap cost is roughly neutral by construction: it replaces ~360 individual
 * 36-byte allocations (each carrying allocator overhead) with one block of the
 * same count. Undersizing is safe and degrades exactly to today's behavior --
 * `gcGetAObjSetNextAlloc` still mallocs a single AObj when the list runs dry --
 * so the count below is sized from a real run rather than from this estimate.
 * `ndsAObjLiveCount()` returns decomp's own `sGCAnimsActiveNum`, so sampling
 * it at ring stops gives the live peak with no hot-path code and no new bytes
 * on the traversal itself -- 512 is the starting guess against ~360 observed,
 * and it should be trimmed to the measured peak plus margin. */
/* P2-2p6: the fighter pose engine keeps its joint tracks in its own pool
 * (`NDS_FT_POSE_POOL`, 20-byte tracks carved per fighter from this same
 * general heap), so the figatree joints no longer draw AObjs here. The live
 * AObj peak on the four-CPU stress arm with the engine on measured 297
 * (`artifacts/verification/2026-08-23_ft-pose-fourcpu-counters.txt`: MObj
 * material animations, the event32 shield poses, effects, the stage), so 384
 * keeps 87 spare and returns 4,608 B of the engine's 13,696 B to the heap.
 * Undersizing still degrades to the per-AObj fallback, never a failure. */
#define NDS_AOBJ_POOL_COUNT 384
#define NDS_AOBJ_POOL_TWO_PLAYER_COUNT 224
/* Two-player DObj pool when the idle ports merge (see gcSetupObjman). The
 * measured Fox-vs-Kirby peak is 93 live DObjs with and without the GObj latch
 * engaged; 144 keeps 51 spare, and any excess takes the source's per-DObj
 * arena fallback. */
#define NDS_DOBJ_POOL_TWO_PLAYER_COUNT 144u

u32 gNdsAObjPoolCount;
u32 gNdsAObjPoolBytes;
u32 gNdsAObjPoolDeclines;
u32 gNdsAObjPoolBorrowedSlot = 0xffffffffu;
u32 gNdsDObjPoolBorrowedCount;

/* What the pools left of an idle region, as a bump allocator for other
 * battle-lifetime blocks (the figatree heaps are the first user). Re-seeded by
 * every gcSetupObjman, so nothing handed out can outlive the scene that asked,
 * and empty everywhere but a VS battle with two idle ports. */
static u8 *sNdsBattleIdleScratch;
static u32 sNdsBattleIdleScratchBytes;
u32 gNdsBattleIdleScratchServedBytes;
/* 1 when two adjacent idle port regions were carved as one block. */
volatile u32 gNdsBattleIdleRegionsMerged;

void *ndsBattleIdleScratchAlloc(size_t size, u32 alignment)
{
    uintptr_t base = (uintptr_t)sNdsBattleIdleScratch;
    uintptr_t aligned;
    u32 pad;

    if ((sNdsBattleIdleScratch == NULL) || (size == 0u) || (alignment == 0u) ||
        ((alignment & (alignment - 1u)) != 0u))
    {
        return NULL;
    }
    aligned = (base + (alignment - 1u)) & ~(uintptr_t)(alignment - 1u);
    pad = (u32)(aligned - base);
    if ((pad > sNdsBattleIdleScratchBytes) ||
        (size > (size_t)(sNdsBattleIdleScratchBytes - pad)))
    {
        return NULL;
    }
    sNdsBattleIdleScratch = (u8 *)(aligned + size);
    sNdsBattleIdleScratchBytes -= pad + (u32)size;
    NDS_DIAG(gNdsBattleIdleScratchServedBytes += (u32)size);
    return (void *)aligned;
}

/* Dead bytes of the battle's own files lent as allocation space: a stage's
 * display lists and vertex arrays, which nothing reads once its native packet
 * draws (ndsNativeStageLendDeadSpans), and the contents' article lists, which
 * only the entry-effect packet draws (ndsP4LendArticleDeadSpans).
 * syTaskmanMalloc takes them after a VS battle's loan and before the heap,
 * best fit. Re-seeded by every gcSetupObjman, like the idle scratch above. */
#define NDS_BATTLE_DEAD_SPAN_MAX 64u
extern volatile u32 gNdsTaskmanHeapGeneration;
static u8 *sNdsBattleDeadSpanCursor[NDS_BATTLE_DEAD_SPAN_MAX];
static u8 *sNdsBattleDeadSpanEnd[NDS_BATTLE_DEAD_SPAN_MAX];
static u32 sNdsBattleDeadSpanCount;
/* The heap generation the spans were lent in: a Sudden Death re-entry
 * allocates before its own gcSetupObjman, and the last instance's bytes are
 * the new one's by then. */
static u32 sNdsBattleDeadSpanGeneration;
__attribute__((used)) volatile u32 gNdsBattleDeadSpanLentBytes;
__attribute__((used)) volatile u32 gNdsBattleDeadSpanServedBytes;
__attribute__((used)) volatile u32 gNdsBattleDeadSpanServedCount;

void ndsBattleDeadSpanAdd(void *base, u32 bytes)
{
    if ((base == NULL) || (bytes == 0u))
    {
        return;
    }
    if (sNdsBattleDeadSpanGeneration != gNdsTaskmanHeapGeneration)
    {
        sNdsBattleDeadSpanCount = 0u;
        sNdsBattleDeadSpanGeneration = gNdsTaskmanHeapGeneration;
    }
    if (sNdsBattleDeadSpanCount >= NDS_BATTLE_DEAD_SPAN_MAX)
    {
        return;
    }
    sNdsBattleDeadSpanCursor[sNdsBattleDeadSpanCount] = (u8 *)base;
    sNdsBattleDeadSpanEnd[sNdsBattleDeadSpanCount] = (u8 *)base + bytes;
    sNdsBattleDeadSpanCount++;
    gNdsBattleDeadSpanLentBytes += bytes;
}

void *ndsBattleDeadSpanAlloc(size_t size, u32 alignment)
{
    u32 best = NDS_BATTLE_DEAD_SPAN_MAX;
    uintptr_t best_start = 0u;
    uintptr_t best_left = ~(uintptr_t)0u;
    u32 i;

    if ((sNdsBattleDeadSpanCount == 0u) || (size == 0u) || (alignment == 0u) ||
        ((alignment & (alignment - 1u)) != 0u) ||
        (sNdsBattleDeadSpanGeneration != gNdsTaskmanHeapGeneration))
    {
        return NULL;
    }
    for (i = 0u; i < sNdsBattleDeadSpanCount; i++)
    {
        uintptr_t start = ((uintptr_t)sNdsBattleDeadSpanCursor[i] +
                           (alignment - 1u)) & ~(uintptr_t)(alignment - 1u);
        uintptr_t end = (uintptr_t)sNdsBattleDeadSpanEnd[i];

        if ((start <= end) && (size <= end - start) &&
            ((end - start - size) < best_left))
        {
            best = i;
            best_start = start;
            best_left = end - start - size;
        }
    }
    if (best == NDS_BATTLE_DEAD_SPAN_MAX)
    {
        return NULL;
    }
    sNdsBattleDeadSpanCursor[best] = (u8 *)(best_start + size);
    gNdsBattleDeadSpanServedBytes += (u32)size;
    gNdsBattleDeadSpanServedCount++;
    return (void *)best_start;
}

/* Weak: the accessor exists only when fighter packets are compiled in. */
void *ndsRendererFighterPacketIdleRegion(u32 battle_slot, u32 *bytes)
    __attribute__((weak));

u32 ndsAObjLiveCount(void)
{
    return sGCAnimsActiveNum;
}

void gcSetupObjman(GCSetup *setup)
{
    GCSetup ds_setup = *setup;
    size_t needed = ndsOsGObjThreadBlockBytes();

    sNdsGcWramObjSlotsUsed = 0u;
    sNdsBattleIdleScratch = NULL;
    sNdsBattleIdleScratchBytes = 0u;
    gNdsBattleIdleScratchServedBytes = 0u;
    sNdsBattleDeadSpanCount = 0u;
    gNdsBattleDeadSpanLentBytes = 0u;
    gNdsBattleDeadSpanServedBytes = 0u;
    gNdsBattleDeadSpanServedCount = 0u;
    u32 aobj_pool_count = NDS_AOBJ_POOL_COUNT;

    if ((gSCManagerSceneData.scene_curr == nSCKindVSBattle) &&
        (gSCManagerBattleState != NULL))
    {
        u32 players = 0u;
        u32 i;

        for (i = 0u; i < ARRAY_COUNT(gSCManagerBattleState->players); i++)
        {
            if (gSCManagerBattleState->players[i].pkind != nFTPlayerKindNot)
            {
                players++;
            }
        }
        if (players <= 2u)
        {
            /* Two-player pose proofs peak at 199 live AObjs. Keep 25 spare
             * pooled entries; any later excess uses the source fallback. */
            aobj_pool_count = NDS_AOBJ_POOL_TWO_PLAYER_COUNT;
        }
    }

    if (ds_setup.gobjthreadstack_size < needed)
    {
        ds_setup.gobjthreadstack_size = (needed + 7u) & ~(size_t)7u;
        ds_setup.gobjthreadstacks = NULL;
        ds_setup.gobjthreadstacks_num = 0;
    }
    if (ds_setup.aobjs_num == 0)
    {
        /* Re-carved every setup, deliberately. The arena is reset between
         * scenes, so a block cached across one would dangle -- this mirrors how
         * the stack pool is handled rather than holding a static pointer. */
        AObj *block = NULL;

        /* A VS match with an empty port has a whole fighter-packet region idle
         * in static storage for exactly this scene's lifetime. Put the pool
         * there -- at full size, since it is free -- and keep its 8-14 KB in
         * the arena, where Kirby/Mario starts a match under the 25 KiB GObj
         * latch. No idle port, no packets compiled in, or any other scene:
         * the arena path below, unchanged. */
        gNdsAObjPoolBorrowedSlot = 0xffffffffu;
        if ((ndsRendererFighterPacketIdleRegion != NULL) &&
            (gSCManagerSceneData.scene_curr == nSCKindVSBattle) &&
            (gSCManagerBattleState != NULL))
        {
            u32 slot;

            /* The DObj pool rides along. Every scene passes dobjs_num == 0, so
             * each DObj is a separate 136-byte arena allocation that is never
             * returned; gcSetupObjman already knows how to thread a
             * preallocated array (objman.c:2368). A second idle port gives it a
             * whole region (260 nodes, a two-player match's fighters and then
             * some); with only one, it takes what the AObj pool left. DObjs are
             * never range-checked against the arena -- MObjs are
             * (renderer_adapter_stage.c), so they stay where they were. */
            u8 *dobj_block = NULL;
            u32 dobj_bytes = 0u;
            u8 *first_region = NULL;
            u32 first_bytes = 0u;
            /* NDS_AOBJ_POOL_TWO_PLAYER_COUNT when two or fewer players,
             * per the pose-engine block above; the full count otherwise. */
            u32 sized_aobj_count = aobj_pool_count;

            gNdsDObjPoolBorrowedCount = 0u;
            gNdsBattleIdleRegionsMerged = 0u;
            for (slot = 0u; slot < ARRAY_COUNT(gSCManagerBattleState->players); slot++)
            {
                u32 bytes = 0u;
                u8 *region;

                if (gSCManagerBattleState->players[slot].pkind != nFTPlayerKindNot)
                {
                    continue;
                }
                region = ndsRendererFighterPacketIdleRegion(slot, &bytes);
                if (region == NULL)
                {
                    continue;
                }
                if (block == NULL)
                {
                    size_t pool_bytes =
                        sizeof(AObj) * (size_t)NDS_AOBJ_POOL_COUNT;

                    if (bytes < pool_bytes)
                    {
                        continue;
                    }
                    block = (AObj *)(void *)region;
                    aobj_pool_count = NDS_AOBJ_POOL_COUNT;
                    gNdsAObjPoolBorrowedSlot = slot;
                    dobj_block = region + pool_bytes;
                    dobj_bytes = bytes - (u32)pool_bytes;
                    first_region = region;
                    first_bytes = bytes;
                }
                else
                {
                    /* TWO ADJACENT IDLE PORTS ARE ONE 70,720-BYTE BLOCK, AND
                     * THE POOLS NEED LESS THAN HALF OF IT.
                     *
                     * Measured 2026-09-22, Fox vs Kirby on the walk ROM,
                     * sampled every 30 frames through the whole match: live
                     * DObjs peaked at 93 on Peach's Castle (83 KB free, no
                     * GObj latch) and 92 on Zebes; live AObjs at 176 and 183.
                     * The layout above gave those 260 DObjs and 384 AObjs --
                     * 38 KB of static storage no object ever used -- while the
                     * taskman arena the same match draws everything else from
                     * ran out: Kongo Jungle froze at load asking for Kirby's
                     * 30,160-byte owner image with 25,904 left.
                     *
                     * So when the two regions touch (ports 3 and 4 idle, the
                     * ordinary two-player case), carve them as one: the AObj
                     * pool at its two-player count, the DObj pool at
                     * NDS_DOBJ_POOL_TWO_PLAYER_COUNT, and everything after
                     * that as the battle scratch, where owner images and copy
                     * hats now go before they touch the arena. Either pool
                     * running dry still takes the source's own per-object
                     * arena fallback, never a failure. Non-adjacent idle ports
                     * and three-player matches keep the layout below. */
                    if ((first_region != NULL) &&
                        ((first_region + first_bytes) == region) &&
                        (sized_aobj_count < NDS_AOBJ_POOL_COUNT) &&
                        (ds_setup.dobjs_num == 0) &&
                        (ds_setup.dobj_size >= sizeof(DObj)) &&
                        ((ds_setup.dobj_size & 3u) == 0u))
                    {
                        u32 total = first_bytes + bytes;
                        u32 aobj_bytes =
                            (u32)(sizeof(AObj) * (size_t)sized_aobj_count);
                        u32 dobj_pool_bytes =
                            (u32)NDS_DOBJ_POOL_TWO_PLAYER_COUNT *
                            (u32)ds_setup.dobj_size;

                        if ((aobj_bytes + dobj_pool_bytes) < total)
                        {
                            aobj_pool_count = sized_aobj_count;
                            dobj_block = first_region + aobj_bytes;
                            dobj_bytes = dobj_pool_bytes;
                            sNdsBattleIdleScratch = dobj_block + dobj_bytes;
                            sNdsBattleIdleScratchBytes =
                                total - aobj_bytes - dobj_pool_bytes;
                            gNdsBattleIdleRegionsMerged = 1u;
                            break;
                        }
                    }
                    /* Two idle ports: the DObj pool takes the second region
                     * whole, and what the AObj pool left of the first becomes
                     * the scratch above instead of going unused. */
                    sNdsBattleIdleScratch = dobj_block;
                    sNdsBattleIdleScratchBytes = dobj_bytes;
                    dobj_block = region;
                    dobj_bytes = bytes;
                    break;
                }
            }
            if ((dobj_block != NULL) && (ds_setup.dobjs_num == 0) &&
                (ds_setup.dobj_size >= sizeof(DObj)) &&
                ((ds_setup.dobj_size & 3u) == 0u) &&
                ((dobj_bytes / ds_setup.dobj_size) >= 2u))
            {
                ds_setup.dobjs = (DObj *)(void *)dobj_block;
                ds_setup.dobjs_num = (s32)(dobj_bytes / ds_setup.dobj_size);
                gNdsDObjPoolBorrowedCount = (u32)ds_setup.dobjs_num;
            }
        }
        if (block == NULL)
        {
            block = syTaskmanMalloc(
                sizeof(AObj) * (size_t)aobj_pool_count, 0x4);
        }

        if (block != NULL)
        {
            ds_setup.aobjs = block;
            ds_setup.aobjs_num = aobj_pool_count;
            gNdsAObjPoolCount = aobj_pool_count;
            gNdsAObjPoolBytes =
                (u32)(sizeof(AObj) * (size_t)aobj_pool_count);
        }
        else
        {
            /* Arena too tight for the block: leave the scene exactly as it was
             * and let the per-AObj fallback run. Never a boot failure. */
            gNdsAObjPoolDeclines++;
        }
    }
    ndsBaseGcSetupObjman(&ds_setup);
    sNdsGcRunListCount = 0u;
    sNdsGcRunListValid = FALSE;
}

volatile u32 gNdsGcRunAllTapAliveCount;
volatile u32 gNdsGcRunAllTapLostCount;
volatile u32 gNdsGcRunAllEntryTapMask;
volatile u32 gNdsGcRunAllExitTapMask;

void gcRunAll(void)
{
    u16 before = gSYControllerDevices[0].button_tap;
    u16 after;

    /* Cycle 86 GCRA. This wrapper is the SOLE gateway to the whole simulation
     * inside the SRC bracket: decomp's scene update (scvsbattle.c:75) calls
     * ifCommonBattleUpdateInterfaceAll, whose game_status switch reaches
     * ifCommonBattleGoUpdateInterface, which ends here (ifcommon.c:2970). So the
     * span below is every GObj process -- both fighters' six-proc chains, the
     * camera, effects, items, weapons and interface objects -- and SBAS - GCRA
     * is exactly the work SRC does OUTSIDE the simulation. cpuGetTiming reads the
     * free-running timer pair and never resets it, so nesting this inside SRC's
     * own bracket is safe. Bracketing the existing port wrapper is what keeps
     * decomp/ untouched. */
#if NDS_TICK_HUD
    /* cpuGetTiming and the bucket global are forward-declared here rather than
     * reached by including nds/timers.h and nds/nds_startup.h. This TU's include
     * order is load bearing -- it compiles decomp's objman.c in place behind two
     * renames -- and two prototypes are a smaller change than two headers in
     * that chain. libnds nds/timers.h:255 is the authority for the signature;
     * include/nds/nds_startup.h is the authority for the global. Same technique
     * as battleship_lbparticle.c:1697. */
    extern u32 cpuGetTiming(void);
    extern volatile u32 gNdsTickHudSrcRunAllTicks;
    u32 runall_start = cpuGetTiming();
#endif

    ndsGcRunAll();
#if NDS_TICK_HUD
    gNdsTickHudSrcRunAllTicks += cpuGetTiming() - runall_start;
#endif
    after = gSYControllerDevices[0].button_tap;

    NDS_DIAG(gNdsGcRunAllEntryTapMask |= before);
    gNdsGcRunAllExitTapMask |= after;
    if (before != 0u)
    {
        gNdsGcRunAllTapAliveCount++;
        if (after == 0u)
        {
            gNdsGcRunAllTapLostCount++;
        }
    }
}
