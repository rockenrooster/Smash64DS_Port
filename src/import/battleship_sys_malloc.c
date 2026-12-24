/* Compile the original BattleShip arena allocator unchanged -- except for what
 * it does when an arena is full.
 *
 * decomp/src/sys/malloc.c:30 is literally `while (TRUE);` after a
 * syDebugPrintf. On the N64 that was a developer assert next to a devkit
 * console. Here it is shipped code with nowhere to print, so every arena
 * exhaustion in this port presents as a total, silent, permanent ARM9 hang --
 * interrupts still enabled and still being serviced, VBlanks still counting,
 * the main loop simply never returning. Captured twice on 2026-07-29: once in
 * ndsAnimCacheStore mid-match, once in ftManagerSetupFilesMainKind at battle
 * start (docs/BUGS.md). It is the shared mechanism behind the "random freezes".
 *
 * decomp/ is read-only, so the fix is here. The success path is byte-for-byte
 * the original: the pre-check below is the same arithmetic the original does
 * after committing, so when it passes, battleship_syMallocSet cannot fail.
 * Only the overflow arm changes, and only so that it names itself -- it
 * publishes the arena, the request and the headroom, then halts in a symbol a
 * debugger can break on, instead of an anonymous `b .` inside reference source.
 *
 * It deliberately still halts. syTaskmanMalloc's decomp callers do not check
 * for NULL -- ftManagerSetupFilesMainKind writes through the result
 * immediately -- so returning NULL globally would trade a hang for a wild
 * write, which is worse and harder to find. A caller that CAN degrade must ask
 * ndsSyMallocWouldFit() first and take its own fallback; that is the
 * class-level guard, and reloc_backend_assets.c's animation cache is its first
 * user.
 */

/* Deliberately NOT include/sys/malloc.h: the decomp malloc.h that malloc.c
 * pulls in declares the same struct tag under a different guard, so including
 * both redefines SYMallocRegion. The types below come from that one. */
#include <stdint.h>
#include <nds/arm9/cache.h>
#include <PR/ultratypes.h>

#define syMallocSet battleship_syMallocSet
#define syMallocInit battleship_syMallocInit
#define syMallocReset battleship_syMallocReset
#include "../../decomp/BattleShip-main/decomp/src/sys/malloc.c"
#undef syMallocReset
#undef syMallocInit
#undef syMallocSet

void *battleship_syMallocSet(SYMallocRegion *bp, size_t size, u32 alignment);
void battleship_syMallocInit(SYMallocRegion *bp, u32 id, void *start,
                             size_t size);
void battleship_syMallocReset(SYMallocRegion *bp);

/* The general heap, by identity. Declared here rather than pulled in from
 * include/sys/taskman.h because this TU deliberately uses the decomp malloc.h
 * definition of SYMallocRegion -- see the note above the includes. */
extern SYMallocRegion gSYTaskmanGeneralHeap;

/* THE TASKMAN-HEAP GENERATION, and the contract that replaces a guess.
 *
 * gSYTaskmanGeneralHeap is a bump region. Every battle entry rewinds it --
 * syTaskmanStartTask calls syTaskmanInitGeneralHeap before allocating anything
 * for the new scene (decomp taskman.c:1244) -- and any pointer taken from it
 * before that rewind is dead afterwards, even though it still points inside the
 * region and still passes every range test.
 *
 * The animation cache used to INFER that from the cursor: "our block ends at or
 * before ptr, so it has not been reclaimed". That is a heuristic and it
 * false-positives exactly when it matters. A second scene entry rewinds the
 * heap and then allocates; once the new scene's allocations push the cursor
 * past the old block, the test passes again and the cache hands back pointers
 * into memory the new scene already owns.
 *
 * A counter cannot be fooled that way. Bumping it here -- at the only two
 * primitives that can move `ptr` backwards, keyed on the region's identity --
 * makes ownership a fact rather than an inference, and it keeps the property
 * the old comment was right to want: it cannot miss a rewind performed by some
 * future code path, because every such path goes through one of these two. */
volatile u32 gNdsTaskmanHeapGeneration;

/* THE ELASTIC TOP OF THE GENERAL HEAP (P2-2p8, 2026-09-28).
 *
 * A cache may borrow the free bytes at the top of the general heap, between
 * the cursor and `end`, without allocating them: `end` never moves, so every
 * free-space reader -- ifCommonSetMaxNumGObj's 25 KiB latch, the effect-GObj
 * floor, every admission check and the low-water instrument -- still sees the
 * true free space, exactly as if the cache did not exist. The price is paid
 * here, in the one place the cursor advances: an allocation that would reach
 * the borrowed range first asks the owner to give back enough of it (the
 * owner drops whatever lived there and returns its new lowest byte). A cache
 * owns no live object, so giving back is always possible, down to nothing.
 *
 * Two owners at a time, one above the other: the fighter motion cache, and
 * at the very top, while a scene loads, what is read ahead of it
 * (nds_load_ahead.c). An allocation takes the lower one's bytes first. A heap
 * rewind makes the borrowed bytes the heap's again with nothing to hand back:
 * the owner's own generation test drops its entries. */
typedef struct NDSTaskmanElastic
{
    u8 *base;                           /* NULL: nothing lent */
    u32 generation;
    u8 *(*yield)(u8 *need_top);
} NDSTaskmanElastic;
#define NDS_TASKMAN_ELASTIC_CACHE 0u
#define NDS_TASKMAN_ELASTIC_TOP 1u
#define NDS_TASKMAN_ELASTIC_OWNERS 2u
static NDSTaskmanElastic sNdsTaskmanElastic[NDS_TASKMAN_ELASTIC_OWNERS];
/* The lowest byte that is lent, NULL if none is. */
static u8 *sNdsTaskmanElasticBase;
__attribute__((used)) volatile u32 gNdsTaskmanElasticYields;
__attribute__((used)) volatile u32 gNdsTaskmanElasticYieldBytes;

static void ndsTaskmanElasticLowest(void)
{
    u32 i;

    sNdsTaskmanElasticBase = NULL;
    for (i = 0u; i < NDS_TASKMAN_ELASTIC_OWNERS; i++)
    {
        NDSTaskmanElastic *owner = &sNdsTaskmanElastic[i];

        if (owner->generation != gNdsTaskmanHeapGeneration)
        {
            owner->base = NULL;
        }
        if ((owner->base != NULL) && (sNdsTaskmanElasticBase == NULL))
        {
            sNdsTaskmanElasticBase = owner->base;
        }
    }
}

static void ndsTaskmanElasticSet(u32 index, u8 *base,
                                 u8 *(*yield)(u8 *need_top))
{
    sNdsTaskmanElastic[index].base = base;
    sNdsTaskmanElastic[index].generation = gNdsTaskmanHeapGeneration;
    sNdsTaskmanElastic[index].yield = yield;
    ndsTaskmanElasticLowest();
}

void ndsTaskmanElasticRegister(void *base, u8 *(*yield)(u8 *need_top))
{
    ndsTaskmanElasticSet(NDS_TASKMAN_ELASTIC_CACHE, (u8 *)base, yield);
}

/* Where the free bytes end for the cache: below what is read ahead. */
void *ndsTaskmanElasticTop(void)
{
    const NDSTaskmanElastic *top = &sNdsTaskmanElastic[NDS_TASKMAN_ELASTIC_TOP];

    return ((top->base != NULL) &&
            (top->generation == gNdsTaskmanHeapGeneration)) ?
        (void *)top->base : gSYTaskmanGeneralHeap.end;
}

/* The heap's last `bytes`, if `keep` more are free and nobody has them. */
void *ndsTaskmanElasticTopLend(uint32_t bytes, uint32_t keep,
                               u8 *(*yield)(u8 *need_top))
{
    const uintptr_t end = (uintptr_t)gSYTaskmanGeneralHeap.end &
        ~(uintptr_t)31u;
    u8 *base = (u8 *)(end - bytes);

    ndsTaskmanElasticLowest();
    if ((gSYTaskmanGeneralHeap.ptr == NULL) ||
        (sNdsTaskmanElasticBase != NULL) ||
        (end < (uintptr_t)gSYTaskmanGeneralHeap.ptr + bytes + keep))
    {
        return NULL;
    }
    ndsTaskmanElasticSet(NDS_TASKMAN_ELASTIC_TOP, base, yield);
    return base;
}

#if NDS_LOWER_PICTURE
/* So many of the heap's bytes that nobody has, on a line of the cache, for as long as
 * the caller allocates nothing; NULL: there are not so many. */
void *ndsTaskmanFreeBytes(uint32_t bytes)
{
    const uintptr_t at = ((uintptr_t)gSYTaskmanGeneralHeap.ptr + 31u) &
        ~(uintptr_t)31u;

    ndsTaskmanElasticLowest();
    return ((gSYTaskmanGeneralHeap.ptr != NULL) &&
            (at + bytes <= (uintptr_t)((sNdsTaskmanElasticBase != NULL) ?
                sNdsTaskmanElasticBase : gSYTaskmanGeneralHeap.end))) ?
        (void *)at : NULL;
}
#endif

/* The cache's block grows into them (reloc_backend_motion_cache.c). */
__attribute__((weak)) void ndsAnimCacheArenaTopFree(void)
{
}

void ndsTaskmanElasticTopReturn(void)
{
    sNdsTaskmanElastic[NDS_TASKMAN_ELASTIC_TOP].base = NULL;
    ndsTaskmanElasticLowest();
    ndsAnimCacheArenaTopFree();
}

static void ndsTaskmanElasticMakeRoom(uintptr_t top)
{
    u32 i;

    ndsTaskmanElasticLowest();
    for (i = 0u; i < NDS_TASKMAN_ELASTIC_OWNERS; i++)
    {
        NDSTaskmanElastic *owner = &sNdsTaskmanElastic[i];
        u8 *base = owner->base;

        if ((base == NULL) || (top <= (uintptr_t)base))
        {
            continue;
        }
        owner->base = owner->yield((u8 *)top);
        if ((owner->base == NULL) || ((uintptr_t)owner->base >=
                                      (uintptr_t)gSYTaskmanGeneralHeap.end))
        {
            owner->base = NULL;
        }
        NDS_DIAG(gNdsTaskmanElasticYields++);
        gNdsTaskmanElasticYieldBytes += (u32)(((owner->base != NULL) ?
            (uintptr_t)owner->base : (uintptr_t)gSYTaskmanGeneralHeap.end) -
            (uintptr_t)base);
    }
    ndsTaskmanElasticLowest();
}

/* An ARM7 read may still be landing in the general heap's free bytes (the
 * fighter motion prefetch, reloc_backend_assets.c): the reset waits for it.
 * Weak so a target without the prefetch links. */
__attribute__((weak)) void ndsAnimPrefetchDrain(void)
{
}

/* So may one of a load's, read ahead (nds_load_ahead.c). */
__attribute__((weak)) void ndsLoadAheadEnd(void)
{
}

void syMallocInit(SYMallocRegion *bp, u32 id, void *start, size_t size)
{
    if (bp == &gSYTaskmanGeneralHeap)
    {
        ndsAnimPrefetchDrain();
        ndsLoadAheadEnd();
    }
    battleship_syMallocInit(bp, id, start, size);
    if (bp == &gSYTaskmanGeneralHeap)
    {
        gNdsTaskmanHeapGeneration++;
        sNdsTaskmanElasticBase = NULL;
    }
}

void syMallocReset(SYMallocRegion *bp)
{
    if (bp == &gSYTaskmanGeneralHeap)
    {
        ndsAnimPrefetchDrain();
        ndsLoadAheadEnd();
    }
    battleship_syMallocReset(bp);
    if (bp == &gSYTaskmanGeneralHeap)
    {
        gNdsTaskmanHeapGeneration++;
        sNdsTaskmanElasticBase = NULL;
    }
}

volatile u32 gNdsSyMallocOverflowCount;
volatile u32 gNdsSyMallocOverflowArenaID;
volatile u32 gNdsSyMallocOverflowRequest;
volatile u32 gNdsSyMallocOverflowAlignment;
volatile u32 gNdsSyMallocOverflowHeadroom;
volatile u32 gNdsSyMallocOverflowCallerLR;

/* R2-06 E4 REFUTED this function's call overhead as a cost, so it stays one plain
 * out-of-line function. Forcing the fit test inline at syMallocSet's call site
 * produced a DIFFERENT ROM (sha 8F0CDAAC -> EAEDFED0) whose every sampled tick
 * bucket was byte-identical, SRC P95 471,232 either way -- GCC had already inlined
 * the call at the only hot site, so there was nothing to win. Do not re-propose it;
 * see docs/P1_EXECUTION_BOARD.md "R2-06 E4". */
sb32 ndsSyMallocWouldFit(const SYMallocRegion *bp, size_t size, u32 alignment)
{
    uintptr_t aligned;

    if (bp == NULL)
    {
        return FALSE;
    }
    aligned = (uintptr_t)bp->ptr;
    if (alignment != 0u)
    {
        uintptr_t offset = (uintptr_t)alignment - 1u;

        aligned = (aligned + offset) & ~offset;
    }
    return ((aligned + size) <= (uintptr_t)bp->end) ? TRUE : FALSE;
}

/* Named on purpose: this is the symbol a GDB attach or the freeze soak lands
 * on, so an out-of-memory freeze is identified from the PC alone without
 * needing a symbolized backtrace through decomp. */
void __attribute__((noinline, used)) ndsSyMallocOverflowHalt(void)
{
    for (;;)
    {
        __asm__ volatile("" ::: "memory");
    }
}

void *syMallocSet(SYMallocRegion *bp, size_t size, u32 alignment)
{
    if ((bp == &gSYTaskmanGeneralHeap) && (sNdsTaskmanElasticBase != NULL))
    {
        uintptr_t aligned = (uintptr_t)bp->ptr;

        if (alignment != 0u)
        {
            uintptr_t offset = (uintptr_t)alignment - 1u;

            aligned = (aligned + offset) & ~offset;
        }
        ndsTaskmanElasticMakeRoom(aligned + size);
    }
    /* ndsSyMallocWouldFit mirrors the `bp->end < bp->ptr` test that
     * decomp/src/sys/malloc.c applies AFTER committing bp->ptr. There are
     * deliberately two copies of that expression; if the decomp one ever
     * changes, this one has to change with it. */
    if ((bp != NULL) && (ndsSyMallocWouldFit(bp, size, alignment) == FALSE))
    {
        gNdsSyMallocOverflowCount++;
        gNdsSyMallocOverflowArenaID = bp->id;
        gNdsSyMallocOverflowRequest = (u32)size;
        gNdsSyMallocOverflowAlignment = alignment;
        gNdsSyMallocOverflowHeadroom =
            (u32)((uintptr_t)bp->end - (uintptr_t)bp->ptr);
        gNdsSyMallocOverflowCallerLR =
            (u32)(uintptr_t)__builtin_return_address(0);
        /* THE SIX WORDS ABOVE WERE UNREADABLE UNTIL THIS LINE.
         * scripts/probe-arena-overflow.ps1 has carried a paragraph since
         * 2026-08-25 explaining that they read back as zeroes -- the GDB stub
         * reads main RAM behind the ARM9 data cache and these are dirty lines
         * the CPU wrote microseconds ago -- and telling the reader to treat a
         * row of zeroes as "unreadable, never as no overflow". That is a
         * workaround for a one-line omission: the halt spins forever, so
         * nothing was ever going to evict them. Flushing here makes the
         * published state mean what it says, including the caller address,
         * which is the field the corrupt backtrace past frame 1 cannot
         * supply. It costs one flush on a path that never returns. */
        DC_FlushAll();
        ndsSyMallocOverflowHalt();
    }
    return battleship_syMallocSet(bp, size, alignment);
}

#if defined(NDS_LAB_FOURCPU_WORDS) && NDS_LAB_FOURCPU_WORDS
/* LAB (nds_load_ahead.c, ndsLabLoadAheadSqueezeNow): an allocation that reaches
 * to `to`; NULL while the motion cache lies below. And as if it had not been. */
void *ndsLabTaskmanReach(u8 *to)
{
    void *was = gSYTaskmanGeneralHeap.ptr;

    if (sNdsTaskmanElastic[NDS_TASKMAN_ELASTIC_CACHE].base != NULL)
    {
        return NULL;
    }
    (void)syMallocSet(&gSYTaskmanGeneralHeap, (size_t)(to - (u8 *)was), 0u);
    return was;
}

void ndsLabTaskmanUnreach(void *was, u8 *lent)
{
    gSYTaskmanGeneralHeap.ptr = was;
    if (lent != NULL)
    {
        ndsTaskmanElasticSet(NDS_TASKMAN_ELASTIC_TOP, lent,
                             sNdsTaskmanElastic[NDS_TASKMAN_ELASTIC_TOP].yield);
    }
}
#endif
