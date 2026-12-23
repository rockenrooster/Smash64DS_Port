/* Relocation asset loading, the motion cache (R2-04): the elastic cache and its
 * arena, the resident figatree pack, the ring, the prefetch and the learned
 * successors, and the preload barrier. A slice of reloc_backend.c. */

#if NDS_TICK_HUD
/* R2-04 E0. Sizes the animation-cache opportunity: see the block inside
 * ndsRelocForceLoadFighterAObj16File for why AnimForceResident answering 0 does
 * not settle it. */
#define NDS_ANIM_ID_SPAN \
    ((NDS_RELOC_ASSET_FOX_ANIM_LAST - NDS_RELOC_ASSET_MARIO_ANIM_WAIT) + 1u)
volatile u32 gNdsAnimForceLoadTotal;
volatile u32 gNdsAnimForceLoadDistinct;
volatile u32 gNdsAnimForceLoadRepeat;
/* Non-static so the sampler can read the set itself, not just its size: the
 * warm list R2-04 needs is the ID set, and a count cannot be turned back into
 * one. 301 bits, 10 words. */
volatile u32 gNdsAnimSeen[(NDS_ANIM_ID_SPAN + 31u) / 32u];
#endif

/* R2-04 E1. Task 75's absorption: keep each fighter animation's payload resident
 * so the frame that needs a move does not re-walk NitroFS and re-read the
 * cartridge for it.
 *
 * Keyed by asset_id, not by destination heap. E0 measured the destination-keyed
 * check (AnimForceResident) at 0 across two windows because the destination is
 * caller-owned and reused, while 53 of 82 force-loads (64.6%) repeat an asset
 * already loaded once. The match's working set is 29 distinct animations, so
 * NDS_ANIM_CACHE_ENTRIES only has to cover that, not the 301-ID space --
 * which could not fit anyway against NDS_RELOC_LOADED_FILE_CAPACITY of 96.
 *
 * What is stored is the BYTE-SWAPPED, PRE-FIXUP image.
 * ndsRelocApplyInternalPointerFixups writes absolute pointers derived from
 * loaded->data, so a fixed-up image is position-dependent and must never be
 * replayed into a different heap. A hit copies the swapped bytes and re-runs the
 * fixups against the real destination, which is correct by construction and
 * still removes the directory walk and the cartridge read -- the part Task 71
 * profiled inside the frame.
 *
 * Every failure path degrades to the uncached load, so a full cache, a failed
 * allocation or an unexpected size is a performance outcome and never a
 * correctness one. */
/* 128, not 64. Cycle 105 read gNdsAnimForceLoadDistinct on the BOTH-CPU gate
 * arm over a whole 60-second match: the working set is 85 distinct animations,
 * not the 29 the E1 comment above was written against. 64 is below that, and the
 * entry count is a HARD refusal in both store paths -- ndsAnimWarmLoadOne
 * counts it as a warm failure and the miss path never fills -- so at 64 the last
 * 21 animations of the match could not be cached whatever the arena had left. */
/* 256 since the elastic cache (2026-09-28): with the compact ground maps it
 * reaches its byte cap on most rosters, and at ~2.1 KB a clip 128 entries
 * would refuse stores long before the bytes ran out. */
#define NDS_ANIM_CACHE_ENTRIES 256u

/* THIS CACHE MUST NEVER CALL syTaskmanMalloc, AND THAT IS NOT A STYLE RULE.
 *
 * 2026-07-29: the owner's "lots of freeze bugs that seem random" was this. A soak
 * caught it 3.5 minutes into a two-CPU match with the backtrace
 *
 *   syMallocSet (gSYTaskmanGeneralHeap, 3472, 16)  decomp/src/sys/malloc.c:30
 *     <- syTaskmanMalloc <- ndsAnimCacheStore <- ndsRelocForceLoadFighterAObj16File
 *     <- lbRelocGetForceExternHeapFile (llFTMarioAnimAttackAirDFileID)
 *     <- ftMainSetStatus (status_id=213) <- ftCommonAttackAirCheckInterruptCommon
 *
 * and malloc.c:30 is `while (TRUE);`. The source allocator does NOT return NULL
 * when its region overflows -- it spins forever. So the `payload == NULL` reject
 * paths below, which were written to make a full cache a performance outcome
 * rather than a correctness one, were DEAD CODE: the allocation could not fail,
 * it could only hang the console.
 *
 * Two properties of gSYTaskmanGeneralHeap make that inevitable rather than
 * unlucky. It is a bump region (SYMallocRegion: start/ptr/end) with no free, and
 * unlike the graphics heap nothing ever calls syMallocReset on it -- so every
 * byte this cache took was gone for the rest of the run, and the cache has no
 * eviction and bounds its ENTRY COUNT while leaving its BYTES unbounded. It also
 * meant the cached payload pointers would have dangled through any future reset.
 *
 * The fix is to stop borrowing the game's heap. A speculative cache gets its own
 * declared arena, and overflowing it returns NULL through the existing reject
 * path, which is what that path was always for.
 *
 * SIZE IS BOUNDED BY THE TASKMAN ARENA SEARCH, NOT BY THE WORKING SET. This was
 * first written at 128 KiB, sized from the 41 warm assets = 91,104 bytes above,
 * with the note that "a link failure on BSS is a loud, safe failure". **That was
 * wrong, and it shipped a ROM that could not start a battle.** BSS here does not
 * overflow a link; it silently competes with the runtime `calloc` that sizes
 * gSYTaskmanGeneralHeap. src/port/diagnostics.c:7403 searches downward from
 * 0x150000 in 0x1000 steps but FLOORS AT 0x130000, then drops to a coarse list
 * beginning at 0x100000 -- so crossing that floor costs 196,608 bytes in one
 * step, not the 0x1000 the loop implies.
 *
 * Measured, shipped hwtri ROM: without this arena the fine search secured
 * 1,286,144 bytes. With 128 KiB of it, all 33 fine steps failed
 * (TASKARENA=1048576,33) and battle start died in the exact way this comment was
 * written to prevent -- ftManagerSetupFilesAllKind(fkind=1) asking 116,752
 * against 58,024 free. The arena meant to stop a heap-exhaustion hang caused a
 * bigger one, two levels down, at a seam it never mentions.
 *
 * The static-BSS attempt was tried twice and failed twice, and BOTH failures were
 * the same misunderstanding: this buffer is not free, and its budget belongs to
 * the tightest configuration rather than the shipped one.
 *
 *   - 128 KiB: shipped arena 1,286,144 -> 1,048,576 (all 33 fine steps failed),
 *     battle start dead, 116,752 asked against 58,024 free. 131,072 was
 *     affordable in ISOLATION -- 1,286,144 - 131,072 still clears the 1,107,392
 *     battle start needs. The cliff, not the size, was fatal.
 *   - 32 KiB: failed by THIRTY-TWO BYTES. Sized against the shipped build's
 *     40,960 of headroom; the tick-HUD target starts from 1,277,952 and has only
 *     32,768, and arena plus counters is 32,800. Measured BSS also cleared the
 *     flag that had been blamed -- 1,742,216 against 1,709,416 is this arena and
 *     nothing else, so NDS_BOTH_CPU contributes none.
 *   - 16 KiB fit, and then MEASURED THE COST OF FITTING: WORK-H P95 1,096,768 ->
 *     1,204,352, +107,584, gate missed by 84,352, with Fills=2 against
 *     Rejects=44 and 76 overflows in 128 frames. A cache that small is not a
 *     cache, and a miss is not free: ndsRelocAssetLoadHeaderAndData does a real
 *     fopen/fread/fclose through NitroFS, which on the owner's DLDI setup is SD
 *     I/O inside a gameplay frame. P50 moved only +14,080 while P95 moved
 *     +107,584 -- a tail-shaped regression, which is exactly what a handful of
 *     frames doing file reads looks like.
 *
 * So the arena comes from gSYTaskmanGeneralHeap instead, which is where a buffer
 * sized by measured game data belongs. That costs the boot-time search NOTHING,
 * so it cannot cross the 0x130000 cliff or trip the Task 36 replay admission
 * guard (include/nds/nds_renderer.h:124-134) that shares that constant -- and
 * 92,160 is affordable there in a way it never was in BSS. Reserved lazily on
 * first store, so ftManagerSetupFilesAllKind has already taken the fighters'
 * 116,752 bytes and this can never be the allocation that starves battle start.
 *
 * Sized to the R2-04 E5 working set below: 41 warm assets = 91,104 bytes, rounded
 * to 92,160. Overflow still degrades to the uncached load, and the SAFETY of this
 * fix does not depend on the size at all -- even a zero-byte arena would be safe,
 * because the reject path is live. Only the tick cost depends on it.
 *
 * Two general lessons, in TASK_STANDING_RULES: never call an allocator that
 * cannot fail from a code path that is allowed to fail, and never fix a heap
 * problem with a static buffer without pricing it against the heap.
 *
 * CYCLE 105 RE-SIZED IT, AND THE OLD VALUE WAS THE GATE ARM'S TAIL. 92,160 was
 * sized against a 41-asset list measured on the Boundary arm. Read on the
 * both-CPU gate arm over a whole match, that arena is 100% FULL and has been
 * refusing loads all match:
 *
 *   ArenaReservedBytes 92,160   ArenaUsedBytes 92,160   Overflows 142
 *   Rejects 142   OverflowLastSize 912   OverflowLastUsed 92,160
 *   ForceLoadTotal 353 = Hits 206 + Misses 147   ForceLoadDistinct 85
 *
 * A refused asset is not merely uncached: every later use of it re-runs
 * ndsRelocAssetLoadHeaderAndData, which is a real fopen/fread/fclose through
 * NitroFS -- on DLDI, SD I/O inside a gameplay frame. Frames 478 -> 2007 did
 * gNdsRelocAssetPayloadReadCount +111 against 113 frames whose SINT bucket
 * exceeded 400,000 ticks, and the median SINT is 169,248. That is the whole-match
 * P95 tail: capping SINT at its own median takes WORK-H P95 1,638,582 ->
 * 1,333,093. The reads are also why AUD and HUD -- buckets whose WORK cannot vary
 * with the match -- read 4.9x and 2.5x on those frames: the cartridge stalls
 * everything, not just the caller.
 *
 * Sized to the MEASURED 85-asset working set below: aligned data totals 197,184
 * bytes, so 200,704 covers it with 3,520 spare. The budget it spends from is
 * gSYTaskmanGeneralHeap, whose low-water free read 154,776 with the old 92,160
 * already taken -- i.e. a pool of ~246,936 -- so the reserve's request plus
 * NDS_ANIM_CACHE_ARENA_KEEP_FREE (233,472) still fits, and the run's own
 * gNdsTaskmanGeneralHeapFreeMin is the check on that arithmetic rather than this
 * comment. Overflow still degrades to the uncached load. */
/* RESIZED 2026-08-11 from 200,704 to 262,144 (docs/RAM_RECOVERY_PLAN.md Phase
 * 6). The 200,704 above was correct for the 85-asset set it was measured
 * against, but the match outgrew it: the arena ran 200,384/200,704 = 99.85% full
 * and refused live assets, and because this is a bump allocator with no
 * eviction every refusal re-read that asset from the ROM for the rest of the
 * match. That streaming was the largest single owner of the P95 tail.
 *
 * The new size is measured, not estimated. gNdsAnimCacheRejectedUniqueBytes
 * (added for this) counts the DISTINCT assets refused, because the reject COUNT
 * cannot size anything -- a refused asset is re-requested every time it is
 * needed, so Boundary's 15 rejects were only 9 distinct assets:
 *
 *   used high-water            200,384   (bump allocator: used IS the high-water)
 *   + unique refused, aligned   18,336   (9 assets, track overflow 0)
 *   = ANIM_REQUIRED_BYTES      218,720
 *   chosen                     262,144   -> 43,424 spare (19.9%)
 *
 * The old campaign estimate was ~82 KiB; the real shortfall is 18,016, so that
 * figure was 4.5x too large and sizing from it would have wasted ~64 KiB.
 *
 * Affordable because Phases 1-2 recovered 169,152 bytes of static main RAM,
 * which the taskman probe converted into arena: gNdsTaskmanGeneralHeapFreeMin
 * went 15,120 -> 133,628, i.e. from 17,648 BELOW the 32,768 safety floor to
 * 100,860 above it. Spending 61,440 of that leaves the floor with ~39 KiB of
 * margin, and the run's own gNdsTaskmanGeneralHeapFreeMin is the check on this
 * arithmetic rather than this comment. Overflow still degrades to the uncached
 * load. */
/* SLICE 1 PHASE 5, 2026-08-15. When the resident figatree pack is on, the arena
 * stops being a raw-file cache and becomes the pack's home. The two cannot both
 * exist: the arena-internal budget is
 *
 *     262,144   this reservation, reclaimed outright by residency
 *   +  39,420   gSYTaskmanGeneralHeap free-min 72,188 less the 32,768 floor
 *   ---------
 *     301,564   (BATTLEPACK_POOL.md section 1)
 *
 * and one fighter's blob is 287,904 (Fox) or 271,728 (Mario). 290,816 leaves the
 * Fox blob 2,912 bytes of bump slack and projects a general-heap low-water of
 * 43,516 against the mandated 32,768 floor -- 10,748 of margin. Both fighters
 * would need ~559,632 and do not fit, which is why this slice packs one and the
 * other keeps the generic path.
 *
 * CONSEQUENCE, STATED BECAUSE IT IS NOT FREE: the un-packed fighter loses this
 * cache. Its acquisitions were 95% hits and become ROM loads. That is a
 * PERFORMANCE outcome and never a correctness one -- every failure path here
 * degrades to the on-demand load -- but it is real, it is unmeasured on the gate
 * arm, and the remedy is to pack both fighters, which needs the taskman arena
 * itself grown out of the 146,560 B that RAM_RECOVERY_PLAN Phase 2 recovered. */
/* The ARM9 data cache line is 32 bytes and the FAT/DLDI read path may maintain
 * the destination by line, so the blob is placed on a line boundary and the
 * reserve rounded up to one. */
#define NDS_BATTLEPACK_LINE_BYTES 32u
#define NDS_BATTLEPACK_RESERVE_BYTES \
    ((NDS_BATTLEPACK_BLOB_BYTES + (2u * NDS_BATTLEPACK_LINE_BYTES) - 1u) & \
     ~(NDS_BATTLEPACK_LINE_BYTES - 1u))
/* 4,096 of raw cache behind the pack. It is nearly nothing, and that is the
 * honest state of the one-fighter fit: the budget above is 301,564 and the Fox
 * blob is 287,904 of it. Projected general-heap low-water 42,236 against the
 * 32,768 floor.
 *
 * MEASURED 2026-08-15 (BATTLEPACK_GATE.md): that 4,096 is not "nearly nothing",
 * it is the whole verdict. The carve did not shrink the raw cache, it DELETED it
 * -- Fills 17 -> 2, Rejects 0 -> 126, hits 338 -> 30 -- and the 111 net-new
 * uncached acquisitions cost 3,873,969 ticks each, which is the entire
 * +2,261,376 at rank-80. So this pair cannot price the deletion's BENEFIT: the
 * starvation swamps it. NDS_BATTLEPACK_KEEP_CACHE builds the arm that can. */
/* 163,840 of raw cache behind the pack, NOT the control's 262,144, and the
 * reason is the heap rather than the design. Blob + full cache = 550,080 needs
 * an arena of 0x18f000, and the measured grantable ceiling is 1,564,672 (see
 * NDS_TASKMAN_ARENA_SIZE): that arm starved the general heap to 6,076 B and the
 * battle never started. 287,936 + 163,840 = 451,776 against a 0x17a000 arena
 * projects a general-heap low-water of ~54,588, i.e. 21,820 clear of the floor.
 *
 * THE ACCEPTANCE TEST IS gNdsAnimCacheRejects == 0, not the byte count. A
 * smaller cache is equivalent to the control's exactly when it still refuses
 * nothing, and with Fox served from the pack this holds only Mario's working set
 * -- against a 192,240 B both-fighter arena high-water (slice 46). If Rejects is
 * non-zero the arm did not isolate the deletion and its ticks price starvation
 * again, which is the whole thing this configuration exists to avoid.
 *
 * THAT TEST PASSES ON THE STRESS BATTERY, not just on one match (2026-08-15,
 * artifacts/performance/2026-08-15_battlepack-arena-price/ARENA_PRICE.md).
 * Over 12 battle-scene entries, 7 completed matches and 4 Sudden Deaths:
 * Rejects 0, Overflows 0, ReserveFailCount 0, and the arena bump high-water
 * 425,072 of the 451,776 reserved -- i.e. Mario's half used 137,136 of its
 * 163,840, 83.7%, with 26,704 spare. That spare is the real margin on this
 * constant; 163,840 is not a round number to be trimmed casually. */
#define NDS_ANIM_CACHE_PACK_RAW_BYTES 163840u
/* A declined BattlePack is not "a BattlePack with zero blob bytes". It is the
 * ordinary raw-cache configuration. P2-3f9 made the blob carve roster-aware,
 * but left the raw-cache size compile-time-selected by NDS_BATTLEPACK. On a
 * four-distinct-kind match that correctly declined Fox's one-kind pack while
 * accidentally keeping only the 163,840-byte behind-pack cache. The 2026-08-30
 * four-CPU run consequently recorded 520 misses / 516 rejects and streamed
 * fighter animations from NitroFS in live frames.
 *
 * Restore the qualified standalone reservation whenever the runtime declines
 * the pack. Source animation ownership and load/fixup semantics are unchanged;
 * this only restores the raw cache that a no-pack route owns. The pack-present
 * route keeps its independently measured smaller cache.
 *
 * BUGS.md four-CPU close, 2026-09-01: source-precision fighter matrices added
 * 4,160 B to the static image even after their working storage was overlaid on
 * the existing hierarchy workspace. That moved this exact four-kind match to a
 * 25,088 B general-heap low-water, 512 B under the 25,600 B GObj safety latch.
 * Its whole-match raw cursor reached 57,888 B with zero rejects in this
 * 262,144 B arena. Return one 4 KiB page from THIS pack-declined cache only;
 * the two-kind pack-present configuration and its 163,840 B qualified margin
 * do not move. Raw-cache exhaustion already recycles to the on-demand source
 * loader, so this is a capacity/performance adaptation, never missing state. */
#define NDS_ANIM_CACHE_STANDALONE_RAW_BYTES 258048u
/* THE CEILING, NOT THE RESERVATION (P2-3f9). The largest possible reservation
 * is still pack + its behind-pack cache; the standalone raw route is smaller.
 * `gNdsAnimCacheArenaReservedBytes` reports the roster-selected real one. */
#define NDS_ANIM_CACHE_ARENA_BYTES \
    (NDS_BATTLEPACK_RESERVE_BYTES + NDS_ANIM_CACHE_PACK_RAW_BYTES)

/* R2-04 E4. The match's animation working set, measured rather than guessed:
 * gNdsAnimSeen dumped at frame 1928 (roughly two thirds through the 3,600
 * tick match) after 230 force-loads, of which 189 (82.2%) were repeats of these
 * 41 assets. 14 Mario, 27 Fox, 91,104 bytes -- 12.5% of the 728,064 the full
 * 301-ID space would need, which E3 showed does not fit the arena.
 *
 * An asset missing from this list is a performance outcome, never a correctness
 * one: it simply takes the on-demand path it takes today. The list is derived
 * from observed play, so gNdsAnimForceLoadRepeat/Total is its regression
 * check -- if that ratio falls, the list has drifted from what the match uses.
 *
 * CYCLE 105 REPLACED THE LIST, BECAUSE IT WAS MEASURED ON THE WRONG ARM. The 41
 * above came off a Boundary match (Mario human vs one level-3 Fox). The gate arm
 * is NDS_BOTH_CPU, where Mario is also a level-3 CPU, and two CPUs playing
 * their whole movesets touch a substantially wider set: gNdsAnimSeen dumped
 * at presented frame 2038 of the 1,600-sample window holds 85 IDs, and the old
 * list covered only 27 of them. The 14 it warmed that this match never asks for
 * were spending arena on assets nobody used.
 *
 * That is why the list moved rather than merely growing. The union of the two
 * lists is 99 assets = 229,024 bytes, which does NOT fit the heap budget (see
 * NDS_ANIM_CACHE_ARENA_BYTES); the 85 measured here do, at 197,184. A Boundary
 * asset dropped from this list is a performance outcome and never a correctness
 * one -- it takes the on-demand path, and with the arena no longer full it is
 * then cached on that first use, which the old arena could not do.
 *
 * gNdsAnimForceLoadRepeat/Total remains the regression check on the list.
 *
 * SLICE 46 REPLACED IT AGAIN, FOR THE SAME REASON ONE LAYER DOWN. Cycle 105
 * fixed the ARM the list was measured on; it did not fix the fact that a list
 * measured once drifts. Dumped from the c123 gate ROM, `gNdsAnimSeen` holds
 * **87** ids and the 85-entry list above overlapped only **57** of them:
 *
 *   used AND warmed   57      warmed but NEVER used   28   (arena spent on nothing)
 *   used but NOT warm 30      <- these streamed from ROM inside the match
 *
 * The 30 are the misses. `gNdsAnimCacheMisses` reads 32 on the same run, and
 * they are not spread: the miss-only symbols `strncasecmp` and
 * `ndsRelocApplyWordByteSwap` sit on 22 of the 80 costliest frames, and capping
 * `SINT` on the 32 highest-`SINT` frames is worth **-32,512 WORK-H P95**.
 *
 * This SHRINKS the arena rather than growing it, which is why it needs no RAM
 * budget at all: the old list cached 83 warm entries and then filled 32 more on
 * demand -- 115 residents, 257,200 bytes, 98.1% of the arena -- where the
 * measured set is 87 at roughly 194,500. The 28 never-used warms were paying
 * for themselves twice, in arena bytes and in the countdown steps they consumed
 * while the assets the match actually wanted went unwarmed.
 *
 * An asset missing from this list is still a performance outcome and never a
 * correctness one, so tailoring it to the measured match is safe in the way a
 * gameplay change would not be: a miss simply takes the on-demand path.
 * `gNdsAnimForceLoadRepeat/Total` remains the drift check -- re-dump
 * `gNdsAnimSeen` and re-diff rather than assuming this list is still true.
 *
 * OWNER BUG CLOSURE 2026-08-16: that warning fired. After GX compose became the
 * shipping default, a fresh HUMAN-MARIO Boundary-style match ended with 46
 * distinct force-loaded assets and 12 IDs absent from the 87-ID gate list:
 * 20b/20f/217/219/221/222/23c/23d, 2c0, 2fe, 30d/30e. The old stepped loader
 * consequently took 14 misses and six payload reads after frame 535. Add that
 * natural-play set here, plus the complete common Catch/CatchPull/ThrowF/ThrowB
 * quartet for both Mario (231..234) and Fox (2c0..2c3). The Mario quartet is
 * deliberate even when a deterministic CPU seed does not choose it: the owner
 * reported the visible failure while manually doing Mario's back throw, and
 * those are exactly dFTMarioMotionDescs[146..149]. The barrier below moves this
 * whole union before BGM/countdown; arena usage is verified by the retained
 * runtime counters rather than assumed from this comment.
 */
static const u16 sNdsAnimWarmList[] = {
    0x1f3u, 0x1f4u, 0x1f5u, 0x1fbu, 0x1fdu, 0x1feu, 0x1ffu, 0x200u,
    0x201u, 0x202u, 0x203u, 0x204u, 0x205u, 0x206u, 0x207u, 0x209u,
    0x20bu, 0x20eu, 0x20fu, 0x212u, 0x216u, 0x217u, 0x218u, 0x219u,
    0x21au, 0x21cu, 0x21du, 0x21fu, 0x220u, 0x221u, 0x222u, 0x223u,
    0x228u, 0x229u, 0x22au, 0x22du, 0x22eu, 0x22fu, 0x230u, 0x231u,
    0x232u, 0x233u, 0x234u, 0x23cu, 0x23du, 0x26cu, 0x26du, 0x270u,
    0x271u, 0x272u, 0x27bu, 0x27cu, 0x27du, 0x27eu, 0x27fu, 0x280u,
    0x282u, 0x284u, 0x285u, 0x28au, 0x28cu, 0x28du, 0x28eu, 0x28fu,
    0x290u, 0x291u, 0x292u, 0x293u, 0x294u, 0x295u, 0x296u, 0x298u,
    0x2a0u, 0x2a7u, 0x2a8u, 0x2a9u, 0x2abu, 0x2acu, 0x2afu, 0x2b5u,
    0x2b9u, 0x2bcu, 0x2bdu, 0x2bfu, 0x2c0u, 0x2c1u, 0x2c2u, 0x2c3u,
    0x2f7u, 0x2fau, 0x2fbu, 0x2fcu, 0x2feu, 0x302u, 0x30bu, 0x30cu,
    0x30du, 0x30eu, 0x311u, 0x312u, 0x313u, 0x314u, 0x316u, 0x317u,
    0x318u, 0x319u
};

typedef struct NDSAnimCacheEntry {
    u32 asset_id;
    u32 size : 24;
    u32 image_units : 8;                /* of the start image that lies before
                                         * the payload */
    void *payload;
    NDSRelocAssetHeader header;
    /* R2-06 E13. TRUE when this payload's script region already carries the
     * ndsRelocNormalizeFighterAObj16File transform, so the load path can set
     * format_fixups_applied and skip it. Zero for anything the prebake declined,
     * which is why the load path reads the flag rather than assuming. */
    u16 aobj16_ready;
    /* Fetched since the ring's cursor last passed it (see
     * ndsAnimCacheRawRingAllocAligned). */
    u8 referenced;
    /* Read by the prefetch and not fetched yet (counters only). */
    u8 prefetched;
} NDSAnimCacheEntry;

#define NDS_ANIM_CACHE_READY_RAW 0u
#define NDS_ANIM_CACHE_READY_PREBAKE 1u
#define NDS_ANIM_CACHE_READY_STREAM 2u

static sb32 ndsAnimPrebakeAObj16(u32 asset_id, void *payload, u32 size,
                                   const NDSRelocAssetHeader *header);

static NDSAnimCacheEntry sNdsAnimCache[NDS_ANIM_CACHE_ENTRIES];
/* The entries' asset-id index (ndsAnimCacheFind). */
#define NDS_ANIM_CACHE_INDEX_SLOTS 512u
#define NDS_ANIM_CACHE_INDEX_NONE 0xffffffffu
_Static_assert(NDS_ANIM_CACHE_ENTRIES * 2u <= NDS_ANIM_CACHE_INDEX_SLOTS,
               "anim cache index load factor");
static u16 sNdsAnimCacheIndex[NDS_ANIM_CACHE_INDEX_SLOTS];
static u32 sNdsAnimCacheCount;
/* Each entry's ring extent and CLOCK mark, apart from the 32-byte entries
 * (P2-2p8, 2026-10-05). A ring allocation scans every entry up to nine times
 * (eight CLOCK steps and the eviction) for byte ranges overlapping its slot;
 * over the entries that was one line fill per entry per scan -- ~150 entries
 * missed nine times, ~40K cycles in a frame that fetches a clip, 7.5% of the
 * gate's frames and most of its heaviest. Here the scans read 5 bytes an entry
 * that stay in the data cache across them. Extents are 16-byte units from
 * sNdsAnimCacheExtentOrigin (the block's base when reserved, which the
 * elastic yield only moves forward), Hi rounded up: every payload and every
 * ring slot starts 16-aligned, so the unit test is the byte test. An entry
 * outside the units' range reads as never overlapping (and is scanned as
 * the entries were before). */
static u16 sNdsAnimCacheLo[NDS_ANIM_CACHE_ENTRIES];
static u16 sNdsAnimCacheHi[NDS_ANIM_CACHE_ENTRIES];
static u8 sNdsAnimCacheRef[NDS_ANIM_CACHE_ENTRIES];
static uintptr_t sNdsAnimCacheExtentOrigin;
#define NDS_ANIM_EXTENT_NONE 0xffffu

static inline u32 ndsAnimExtentUnitFloor(const void *p)
{
    const uintptr_t a = (uintptr_t)p;

    if ((a < sNdsAnimCacheExtentOrigin) ||
        (((a - sNdsAnimCacheExtentOrigin) >> 4) >= NDS_ANIM_EXTENT_NONE))
    {
        return NDS_ANIM_EXTENT_NONE;
    }
    return (u32)((a - sNdsAnimCacheExtentOrigin) >> 4);
}

static inline u32 ndsAnimExtentUnitCeil(const void *p)
{
    const uintptr_t a = (uintptr_t)p;

    if ((a < sNdsAnimCacheExtentOrigin) ||
        (((a - sNdsAnimCacheExtentOrigin + 15u) >> 4) >=
         NDS_ANIM_EXTENT_NONE))
    {
        return NDS_ANIM_EXTENT_NONE;
    }
    return (u32)((a - sNdsAnimCacheExtentOrigin + 15u) >> 4);
}

/* Where an entry's bytes begin: its start image's, if it has one. */
static inline const u8 *ndsAnimCacheEntryFirst(const NDSAnimCacheEntry *entry)
{
    return (const u8 *)entry->payload -
        (entry->image_units * NDS_FTANIM_STREAM_IMAGE_UNIT);
}

/* Entry `i`'s extent from its bytes, mark cleared. */
static void ndsAnimCacheSetExtent(u32 i)
{
    const u8 *s = (const u8 *)sNdsAnimCache[i].payload;
    const u32 lo =
        ndsAnimExtentUnitFloor(ndsAnimCacheEntryFirst(&sNdsAnimCache[i]));
    const u32 hi = ndsAnimExtentUnitCeil(s + sNdsAnimCache[i].size);

    if ((lo == NDS_ANIM_EXTENT_NONE) || (hi == NDS_ANIM_EXTENT_NONE))
    {
        sNdsAnimCacheLo[i] = NDS_ANIM_EXTENT_NONE;
        sNdsAnimCacheHi[i] = NDS_ANIM_EXTENT_NONE;
    }
    else
    {
        sNdsAnimCacheLo[i] = (u16)lo;
        sNdsAnimCacheHi[i] = (u16)hi;
    }
    sNdsAnimCacheRef[i] = 0u;
}
/* Reserved from gSYTaskmanGeneralHeap, NOT static BSS -- see the header comment on
 * NDS_ANIM_CACHE_ARENA_BYTES for why BSS cannot afford this. */
static u8 *sNdsAnimCacheArena;
static u32 sNdsAnimCacheArenaBytes;
static u32 sNdsAnimCacheArenaUsed;
/* The motion prefetch (after ndsAnimDirectReadEntry): an ARM7 read may be
 * landing in the ring, and nothing may take those bytes until it has. */
void ndsAnimPrefetchDrain(void);
static void ndsAnimPrefetchRetire(const u8 *lo, const u8 *hi);
static const NDSAnimCacheEntry *
ndsAnimLandingEntry(u32 asset_id, u8 *slot, const NDSFtAnimStreamSpan *clip);
/* The fetch under way may be handed a clip that is still landing. */
static sb32 sNdsAnimLandingWanted;
/* Prefetched clips dropped before any fetch used them, and first uses. */
__attribute__((used)) volatile u32 gNdsAnimPrefetchWasted;
__attribute__((used)) volatile u32 gNdsAnimPrefetchUsed;
/* CSS/setup callers only need a handful of imminent fighter clips resident.
 * Reserving the battle arena there would require ~452 KiB plus KEEP_FREE and
 * correctly declines in the menu scene.  A raw-only arena is intentionally
 * small and never owns BattlePack storage; the next scene generation drops it
 * before battle reserves the normal full arena. */
static sb32 sNdsAnimCacheArenaRawOnly;
/* The taskman-heap generation this block was reserved under. Ownership is this
 * value matching gNdsTaskmanHeapGeneration; see ndsAnimCacheArenaStillOwned. */
static u32 sNdsAnimCacheArenaGeneration;
/* The block is the general heap's elastic top (see ndsAnimCacheArena-
 * CarveElastic), not an allocation. */
static sb32 sNdsAnimCacheArenaElastic;
volatile u32 gNdsAnimCacheHits;
volatile u32 gNdsAnimCacheMisses;
volatile u32 gNdsAnimCacheFills;
volatile u32 gNdsAnimCacheBytes;
volatile u32 gNdsAnimCacheRejects;
/* The two ways ownership can fail, kept apart on purpose. A generation mismatch
 * is the ORDINARY second-entry case and should read non-zero on any run that
 * reaches Sudden Death or a rematch -- a zero there means the contract never
 * engaged and the run proves nothing. A range fault is not ordinary: it means
 * the block left the live region without a scene rewind. */
volatile u32 gNdsAnimCacheArenaGenerationMismatches;
volatile u32 gNdsAnimCacheArenaRangeFaults;
/* Engagement proof. An arena that never fills and an arena that overflows every
 * frame are indistinguishable from the reject count alone, and this campaign has
 * shipped a flag that silently never fired. */
volatile u32 gNdsAnimCacheArenaUsedBytes;
volatile u32 gNdsAnimCacheArenaOverflows;
volatile u32 gNdsAnimCacheArenaReservedBytes;
volatile u32 gNdsAnimCacheArenaReserveCount;
volatile u32 gNdsAnimCacheArenaReserveFailCount;
volatile u32 gNdsAnimCacheArenaInvalidations;
volatile u32 gNdsAnimCacheRawRecycles;
/* Stores of an asset this match already stored once: each is a clip the cache
 * held and gave up, then read from storage again. Cleared by
 * ndsAnimCachePreloadMatch. */
#define NDS_ANIM_STORED_BITS 72u
static u32 sNdsAnimStoredThisMatch[NDS_ANIM_STORED_BITS];
__attribute__((used)) volatile u32 gNdsAnimCacheRestores;
#if NDS_TICK_HUD
/* Tick-HUD census: one bit per fighter clip fetched this match (hit or read),
 * cleared with the stores above. */
__attribute__((used)) volatile u32 gNdsAnimUseBits[NDS_ANIM_STORED_BITS];
#endif
/* ANIM_REQUIRED_BYTES, measured. The plan (docs/RAM_RECOVERY_PLAN.md 0.3/6.1)
 * forbids sizing the arena from the old ~82 KiB estimate, and the reject COUNT
 * cannot size it either: a refused asset is re-requested every time it is
 * needed, so 15 rejects is 15 attempts over an unknown number of distinct
 * assets. Summing every refusal would therefore overcount badly.
 *
 * These track the DISTINCT assets that were refused and their bytes. The arena
 * is a bump allocator that never frees, so gNdsAnimCacheArenaUsedBytes is
 * already its high-water; the requirement is
 *     UsedBytes + RejectedUniqueBytes + per-entry 16-byte alignment slack.
 * 64 ids is far above the 15 refusals seen on Boundary and the 38 on the
 * both-CPU arm; Overflow is the tell if that assumption ever breaks. */
#define NDS_ANIM_REJECT_TRACK_MAX 64u
static u32 sNdsAnimRejectedIds[NDS_ANIM_REJECT_TRACK_MAX];
static u32 sNdsAnimRejectedCount;
volatile u32 gNdsAnimCacheRejectedUniqueBytes;
volatile u32 gNdsAnimCacheRejectedUniqueCount;
volatile u32 gNdsAnimCacheRejectedTrackOverflow;

/* Record a refusal once per distinct asset. Linear scan: the set is tiny and
 * this only runs on the failure path, which is by definition rare. */
NDS_COLD static void ndsAnimNoteRejected(u32 asset_id, u32 size)
{
    u32 i;

    for (i = 0u; i < sNdsAnimRejectedCount; i++)
    {
        if (sNdsAnimRejectedIds[i] == asset_id)
        {
            return;
        }
    }
    if (sNdsAnimRejectedCount >= NDS_ANIM_REJECT_TRACK_MAX)
    {
        NDS_DIAG(gNdsAnimCacheRejectedTrackOverflow++);
        return;
    }
    sNdsAnimRejectedIds[sNdsAnimRejectedCount++] = asset_id;
    gNdsAnimCacheRejectedUniqueCount = sNdsAnimRejectedCount;
    gNdsAnimCacheRejectedUniqueBytes += (size + 15u) & ~15u;
}
/* WHY the last overflow overflowed. Overflows 126 beside UsedBytes 3,728 and
 * ReservedBytes 92,160 is not self-consistent -- a 92 KiB arena holding 3.7 KiB
 * cannot refuse an animation of a few KiB -- and on 2026-08-02 that ambiguity
 * cost a reading. These two make the arithmetic checkable from the soak: the
 * request that was refused, and the arena's own cursor at that instant. */
volatile u32 gNdsAnimCacheArenaOverflowLastSize;
volatile u32 gNdsAnimCacheArenaOverflowLastUsed;

/* Take the arena from the heap it is protecting, once, and only out of what is
 * genuinely spare.
 *
 * The reservation happens LAZILY, on the first store rather than at battle start,
 * and that ordering is the safety property: by the time any animation wants to be
 * cached, ftManagerSetupFilesAllKind has already taken its 116,752 bytes for the
 * fighters. So this can never be the allocation that starves battle start -- the
 * failure mode that a 128 KiB static array caused and that cost the owner a ROM
 * that could not start a match.
 *
 * NDS_ANIM_CACHE_ARENA_KEEP_FREE is then the second half of that guarantee:
 * syTaskmanMalloc is only called when the request AND that reserve both fit, so
 * the cache declines rather than consuming the last of the heap. Declining is
 * free -- it degrades to the on-demand load, which is what the port did before
 * this cache existed. */
/* Startup is not the final heap peak: countdown threads and item actors are
 * created later. Keep the ledger's runtime reserve, not merely a setup floor
 * that can fall below ifCommonSetMaxNumGObj's 25 KiB latch after countdown. */
#define NDS_ANIM_CACHE_ARENA_KEEP_FREE NDS_RELOC_MEMORY_LEDGER_RESERVE_BYTES

/* True while the reserved block is still ours, decided by the heap GENERATION
 * and not by where the cursor happens to sit.
 *
 * gSYTaskmanGeneralHeap is a bump region that every scene entry rewinds. This
 * used to infer ownership from the cursor -- "our block ends at or before
 * `ptr`, so it has not been reclaimed" -- which is a heuristic, and it
 * false-positives exactly on the path that matters. A second entry into the
 * battle scene (Sudden Death, or START-rematch) rewinds the heap and then
 * allocates; as soon as the new scene's own allocations push the cursor back
 * past our stale block, the test starts passing again and every cached payload
 * pointer is handed out pointing into memory the new scene already owns. That
 * is silent corruption, and strictly worse than the hang the cache was moved to
 * the heap to avoid.
 *
 * `gNdsTaskmanHeapGeneration` cannot be fooled that way: it is bumped at the
 * two primitives that move the cursor backwards, so a mismatch is proof the
 * block is dead no matter where the cursor is now. The range test is retained
 * BELOW it as a secondary corruption check -- if the block ever falls outside
 * the live region while the generation still matches, something other than a
 * scene rewind has moved it, and that is worth failing on too. */
static sb32 ndsAnimCacheArenaStillOwned(void)
{
    const u8 *cursor = (const u8 *)gSYTaskmanGeneralHeap.ptr;

    if ((sNdsAnimCacheArena == NULL) || (sNdsAnimCacheArenaBytes == 0u))
    {
        return FALSE;
    }
    if (sNdsAnimCacheArenaGeneration != gNdsTaskmanHeapGeneration)
    {
        gNdsAnimCacheArenaGenerationMismatches++;
        return FALSE;
    }
    if (sNdsAnimCacheArenaElastic != FALSE)
    {
        /* An elastic block lives ABOVE the cursor: every allocation that would
         * reach it takes the bytes back first (battleship_sys_malloc.c). */
        if ((sNdsAnimCacheArena < cursor) ||
            ((sNdsAnimCacheArena + sNdsAnimCacheArenaBytes) >
             (const u8 *)gSYTaskmanGeneralHeap.end))
        {
            gNdsAnimCacheArenaRangeFaults++;
            return FALSE;
        }
        return TRUE;
    }
    if ((sNdsAnimCacheArena < (const u8 *)gSYTaskmanGeneralHeap.start) ||
        ((sNdsAnimCacheArena + sNdsAnimCacheArenaBytes) > cursor))
    {
        /* Same generation but out of range: not a scene rewind. Fail closed and
         * count it separately so the two causes are never conflated. */
        gNdsAnimCacheArenaRangeFaults++;
        return FALSE;
    }
    return TRUE;
}

/* The elastic block's bytes this scene, 0 without one. It sits above the
 * cursor, so `end - ptr` counts it as free; a content's deferred entry file
 * leaves it a floor (nds_p4.c ndsP4EntryFileEnsure). */
u32 ndsAnimCacheElasticBytes(void)
{
    if ((sNdsAnimCacheArenaElastic == FALSE) || (sNdsAnimCacheArena == NULL) ||
        (sNdsAnimCacheArenaGeneration != gNdsTaskmanHeapGeneration))
    {
        return 0u;
    }
    return sNdsAnimCacheArenaBytes;
}

/* Defined below with the residency loader; declared here because THIS is the
 * one seam where the arena stops being ours, and the pack lives in it. Binding
 * the invalidation to the writer rather than to each reader is the shape the
 * gMPCollisionGeometry fix settled on. */
static void ndsBattlePackResidencyDrop(void);

static void ndsRelocRecordAuthoritativeForceFile(void *heap, void *file);
void ndsFtPoseRelocateScripts(GObj *gobj, const void *base, u32 size,
                              intptr_t delta);

/* The clip goes to the fighter's own heap and every pointer into it follows
 * (see the block at sNdsAnimPins). A pin of a rewound scene is only
 * forgotten: its fighter and heap are gone. */
static void ndsAnimPinRescue(NDSAnimPin *pin)
{
    const u32 state = pin->state;
    u8 *heap = pin->heap;
    const u8 *payload = pin->payload;
    const u32 size = pin->size;
    const intptr_t delta = (intptr_t)heap - (intptr_t)payload;
    NDSRelocLoadedFile *loaded;
    u32 j;

    pin->state = NDS_ANIM_PIN_FREE;
    if ((state == NDS_ANIM_PIN_FREE) ||
        (pin->generation != gNdsTaskmanHeapGeneration) ||
        (heap == NULL) || (pin->fp == NULL))
    {
        NDS_DIAG(gNdsAnimZeroCopyDrops++);
        return;
    }
    ndsRelocPrepareFighterAnimHeapOverwrite(pin->asset_id, heap);
    memcpy(heap, payload, size);
    loaded = ndsRelocRegisterLoadedFile(pin->asset_id, 0, heap, &pin->header);
    if (loaded != NULL)
    {
        ndsRelocMarkLoadedFileRelativeOffsets(loaded);
    }
    ndsRelocRecordAuthoritativeForceFile(heap, heap);
    if ((const u8 *)pin->fp->figatree == payload)
    {
        pin->fp->figatree = (void *)heap;
    }
    if (state == NDS_ANIM_PIN_BOUND)
    {
        ndsFtPoseRelocateScripts(pin->gobj, payload, size, delta);
        for (j = 0u; j < ARRAY_COUNT(pin->fp->joints); j++)
        {
            DObj *dobj = pin->fp->joints[j];
            const u8 *script = (dobj != NULL) ?
                (const u8 *)dobj->anim_joint.event16 : NULL;

            if ((script != NULL) && (script >= payload) &&
                (script < payload + size))
            {
                dobj->anim_joint.event16 =
                    (AObjEvent16 *)(void *)((u8 *)(uintptr_t)script + delta);
            }
        }
    }
    NDS_DIAG(gNdsAnimZeroCopyRescues++);
}

static void ndsAnimPinsRescueRange(const u8 *start, const u8 *end)
{
    u32 i;

    for (i = 0u; i < NDS_ANIM_PIN_SLOTS; i++)
    {
        NDSAnimPin *pin = &sNdsAnimPins[i];

        const u8 *first = (pin->image != NULL) ?
            (const u8 *)pin->image : pin->payload;

        if ((pin->state != NDS_ANIM_PIN_FREE) && (first < end) &&
            (start < pin->payload + pin->size))
        {
            ndsAnimPinRescue(pin);
        }
    }
}

static void ndsAnimPinsDropHeap(const void *heap)
{
    u32 i;

    for (i = 0u; i < NDS_ANIM_PIN_SLOTS; i++)
    {
        if ((sNdsAnimPins[i].state != NDS_ANIM_PIN_FREE) &&
            (sNdsAnimPins[i].heap == (const u8 *)heap))
        {
            sNdsAnimPins[i].state = NDS_ANIM_PIN_FREE;
        }
    }
}

/* The fighter is being destroyed (ndsFtPoseRelease): its heap is not a place
 * a later rescue may write. */
NDS_COLD void ndsAnimPinsDropGObj(GObj *gobj)
{
    u32 i;

    for (i = 0u; i < NDS_ANIM_PIN_SLOTS; i++)
    {
        if ((sNdsAnimPins[i].state != NDS_ANIM_PIN_FREE) &&
            (sNdsAnimPins[i].gobj == gobj))
        {
            sNdsAnimPins[i].state = NDS_ANIM_PIN_FREE;
            NDS_DIAG(gNdsAnimZeroCopyDrops++);
        }
    }
}

/* lbCommonAddFighterPartsFigatree bound `figatree` for `gobj`: a pending pin
 * of that clip in this fighter's heap is now the binding, and this fighter
 * owns it; any other pin of the fighter is not.
 *
 * Owned by the binder, not by whoever the fetch found. ndsAnimPinTake names
 * the first linked fighter with the heap, and the Polygon Team's next polygon
 * (sc1PGameSpawnEnemyTeamNext) takes its predecessor's heap -- and FTStruct --
 * in the same frame that predecessor's GObj is still linked. The pin then named
 * the old GObj: this bind never marked it, a later rescue moved fp->figatree
 * into the heap without moving the joints' scripts (it moves them only for a
 * bound pin), and the new polygon played on from cache bytes the next clip
 * overwrote -- the Polygon Team's TraI crash. */
void ndsAnimZeroCopyNoteBind(GObj *gobj, const void *figatree)
{
    FTStruct *fp = (gobj != NULL) ? ftGetStruct(gobj) : NULL;
    u32 i;

    for (i = 0u; i < NDS_ANIM_PIN_SLOTS; i++)
    {
        NDSAnimPin *pin = &sNdsAnimPins[i];

        if (pin->state == NDS_ANIM_PIN_FREE)
        {
            continue;
        }
        if ((fp != NULL) && (pin->payload == (const u8 *)figatree) &&
            (pin->heap == (u8 *)fp->figatree_heap))
        {
            pin->gobj = gobj;
            pin->fp = fp;
            pin->state = NDS_ANIM_PIN_BOUND;
        }
        else if (pin->gobj == gobj)
        {
            pin->state = NDS_ANIM_PIN_FREE;
        }
    }
}

/* A pending pin for the battle fighter whose figatree heap is `heap`, or NULL
 * (not a fighter heap, or no free slot): the caller then copies. */
static const u8 *ndsAnimPinTake(void *heap, const NDSAnimCacheEntry *cached,
                                  u32 asset_id)
{
    GObj *gobj;
    u32 i;

    for (gobj = gGCCommonLinks[nGCCommonLinkIDFighter]; gobj != NULL;
         gobj = gobj->link_next)
    {
        FTStruct *fp = ftGetStruct(gobj);

        if ((fp == NULL) || (fp->figatree_heap != heap))
        {
            continue;
        }
        for (i = 0u; i < NDS_ANIM_PIN_SLOTS; i++)
        {
            NDSAnimPin *pin = &sNdsAnimPins[i];

            if ((pin->state == NDS_ANIM_PIN_FREE) ||
                (pin->generation != gNdsTaskmanHeapGeneration))
            {
                pin->heap = (u8 *)heap;
                pin->fp = fp;
                pin->gobj = gobj;
                pin->payload = (const u8 *)cached->payload;
                pin->size = cached->size;
                pin->image = (cached->image_units != 0u) ?
                    (const u32 *)(const void *)ndsAnimCacheEntryFirst(cached) :
                    NULL;
                pin->asset_id = asset_id;
                pin->generation = gNdsTaskmanHeapGeneration;
                pin->header = cached->header;
                pin->state = NDS_ANIM_PIN_PENDING;
                return pin->payload;
            }
        }
        return NULL;
    }
    return NULL;
}

NDS_COLD static void ndsAnimCacheArenaDropForReset(void)
{
    ndsAnimPrefetchDrain();
    /* Every pinned clip leaves the arena first (a rewound scene's pins are
     * only forgotten -- ndsAnimPinRescue checks the generation). */
    if (sNdsAnimCacheArena != NULL)
    {
        ndsAnimPinsRescueRange(sNdsAnimCacheArena,
                                 sNdsAnimCacheArena +
                                     sNdsAnimCacheArenaBytes);
    }
    /* BEFORE the pointers are cleared: the pack's storage is inside this block,
     * so a lookup that survived the rewind would otherwise hand the parser a
     * figatree pointing into memory the next scene already owns. */
    ndsBattlePackResidencyDrop();
    sNdsAnimCacheArena = NULL;
    sNdsAnimCacheArenaBytes = 0u;
    sNdsAnimCacheArenaUsed = 0u;
    sNdsAnimCacheArenaRawOnly = FALSE;
    sNdsAnimCacheArenaElastic = FALSE;
    sNdsAnimCacheArenaGeneration = 0u;
    /* Drops every entry, which is what makes the payload pointers unreachable.
     * The entries are the only holders of those pointers. */
    sNdsAnimCacheCount = 0u;
    memset(sNdsAnimCacheIndex, 0, sizeof(sNdsAnimCacheIndex));
    gNdsAnimCacheArenaUsedBytes = 0u;
    gNdsAnimCacheArenaReservedBytes = 0u;
    gNdsAnimCacheBytes = 0u;
    gNdsAnimCacheArenaInvalidations++;
}

/* Invalidate before ANY use, not only on the lookup path. Called at the top of
 * every cache entry point: a stale generation must never survive into a find, a
 * store or a preload step, and the preload path in particular used to touch the
 * cursor and the warm list without consulting ownership at all. Cheap -- one
 * compare when the cache is empty, which is the state this leaves it in. */
static void ndsAnimCacheValidateGeneration(void)
{
    if ((sNdsAnimCacheArena != NULL) &&
        (ndsAnimCacheArenaStillOwned() == FALSE))
    {
        ndsAnimCacheArenaDropForReset();
    }
}

/* P2-3f9 -- THE PACK IS ONE FIGHTER'S CLIPS, AND IT STOPS PAYING AS THE ROSTER
 * GROWS.
 *
 * `battlepack_fox.bin` (Makefile: NDS_BATTLEPACK_BLOB) is Fox's prebuilt
 * animation set, and its reserve is 287,936 B of the SAME scene arena every
 * distinct fighter kind in the match has to fit in. On the two-fighter shipping
 * arm that trade is excellent: measured -34,304 ticks. On four distinct kinds
 * P2-3r13 measured it at **-64 ticks at P50** -- because the pack serves one
 * fighter in four and the other three take the on-demand path either way -- for
 * the same 287,936 B. That is the wrong side of the trade, and it is the reason
 * the argmax four-kind roster could not be seated: measured 2026-08-25, a shell
 * -driven Luigi/Fox/Captain/Donkey match halted in ndsSyMallocOverflowHalt with
 * 5,824 B free.
 *
 * So the carve is now a per-match decision taken where the roster is already
 * known. `gSCManagerBattleState` is populated by ndsMatchConfigApply long before
 * scVSBattleStartBattle runs, and this reservation is lazy (first pack preload
 * step, or the first cache store), so both callers read a settled roster.
 *
 * THE RULE: carve only when the packed kind is actually in the match AND the
 * match has at most two distinct kinds. Anything else keeps the raw cache and
 * returns the reserve to the arena. Declining costs the packed fighter its
 * prebuilt clips and nothing else -- every path here degrades to the on-demand
 * load, which is a PERFORMANCE outcome and never a correctness one. An unknown
 * roster keeps today's behaviour rather than guessing.
 *
 * `NDS_BATTLEPACK_FIGHTER_KIND` is pinned to the blob the Makefile builds. If
 * the pack ever holds a different fighter, this constant moves with it. */
/* Defined whether or not the pack is built, and `used` so --gc-sections cannot
 * drop them: a verifier that names a symbol only some configurations carry
 * fails on "Missing ELF symbol" instead of on the thing it guards. */
__attribute__((used)) volatile u32 gNdsBattlePackCarveDeclineCount;
__attribute__((used)) volatile u32 gNdsBattlePackCarveMatchKinds;

#define NDS_BATTLEPACK_FIGHTER_KIND nFTKindFox
#define NDS_BATTLEPACK_CARVE_MAX_KINDS 2u

static sb32 ndsBattlePackCarveWorthIt(void)
{
    s32 i;
    u32 seen = 0u;
    u32 distinct = 0u;
    sb32 has_packed_kind = FALSE;
    sb32 has_content = FALSE;

    if (gSCManagerBattleState == NULL)
    {
        return TRUE;
    }
    for (i = 0; i < (s32)GMCOMMON_PLAYERS_MAX; i++)
    {
        u32 fkind = (u32)gSCManagerBattleState->players[i].fkind;

        if (gSCManagerBattleState->players[i].pkind == nFTPlayerKindNot)
        {
            continue;
        }
        if (fkind > (u32)nFTKindPlayableEnd)
        {
            continue;
        }
        /* A content plays its own clips, never the pack's: its kind is its
         * parent's, so four Palutenas (Fox) took the pack's carve, its
         * 128 KB keep-free declined it, the decline latched, and the match
         * ran with no motion cache at all (2026-10-18; every Fox-parent
         * content: Falco, Wolf, Peach, Sonic, Palutena). It neither wants
         * the pack nor counts as one of its kinds. */
        if (ndsP4MatchContent(i) != 0u)
        {
            has_content = TRUE;
            continue;
        }
        if ((seen & (1u << fkind)) == 0u)
        {
            seen |= 1u << fkind;
            distinct++;
        }
        if (fkind == (u32)NDS_BATTLEPACK_FIGHTER_KIND)
        {
            has_packed_kind = TRUE;
        }
    }
    gNdsBattlePackCarveMatchKinds = distinct;
    if (distinct == 0u)
    {
        /* No roster yet -- do not spend the decision on an empty state --
         * unless every player is a content (no pack kind at all). */
        return (has_content != FALSE) ? FALSE : TRUE;
    }
    return ((has_packed_kind != FALSE) &&
            (distinct <= NDS_BATTLEPACK_CARVE_MAX_KINDS)) ? TRUE : FALSE;
}

/* What this match still has to load AFTER the reservation is taken.
 *
 * The reservation runs early in battle setup and the fighters' file trees are
 * the largest thing that follows it, so a reservation that fits by itself can
 * still starve them -- which is exactly what a ten-fighter ROM does: measured
 * 2026-09-03, Kirby versus Fox reserved 451,776 for pack plus cache, then
 * halted loading Fox's 115,440-byte tree with 40,636 bytes left. The old fit
 * test only kept the 32,768-byte GObj latch free, which says nothing about the
 * fighters.
 *
 * Ask the DS extern-tree size provider for each distinct, not-yet-resident
 * Main. Its converted allocation can differ from the N64 census. */
static u32 ndsAnimCacheMatchFighterBytes(void)
{
    s32 i;
    u32 seen = 0u;
    u32 total = 0u;

    if (gSCManagerBattleState == NULL)
    {
        return 0u;
    }
    for (i = 0; i < (s32)GMCOMMON_PLAYERS_MAX; i++)
    {
        u32 fkind = (u32)gSCManagerBattleState->players[i].fkind;
        FTData *data;
        NDSRelocLoadedFile *loaded;
        u32 fallback_before;
        size_t bytes;

        if (gSCManagerBattleState->players[i].pkind == nFTPlayerKindNot)
        {
            continue;
        }
        if (fkind >= (u32)nFTKindEnumCount)
        {
            continue;
        }
        /* A P4 player's kind is its parent's (Banjo and Dedede are Captain):
         * its own pack is loaded at setup, and the parent's Main never is.
         * Sizing the parent's tree here charged a match for a file it does
         * not load, and the size walk loaded the parent's guard-pose
         * package as a side effect -- 3.3 KB in the match's last 2 KB. */
        if (ndsP4MatchContent(i) != 0u)
        {
            continue;
        }
        if ((seen & (1u << fkind)) != 0u)
        {
            continue;
        }
        seen |= 1u << fkind;
        data = dFTManagerDataFiles[fkind];
        if (data == NULL)
        {
            return UINT32_MAX;
        }
        loaded = ((data->p_file_main != NULL) && (*data->p_file_main != NULL)) ?
            ndsRelocFindLoadedFileContaining(*data->p_file_main, 1u) : NULL;
        if ((loaded != NULL) &&
            (loaded->owner_generation == sNdsRelocSceneGeneration))
        {
            continue;
        }
        /* The DS extern-tree allocation can differ from the N64 census.
         * Ask the same provider the pending source load will call. */
        fallback_before = gNdsRelocFileSizeFallbackCount;
        bytes = lbRelocGetFileSize(data->file_main_id);
        if ((gNdsRelocFileSizeFallbackCount != fallback_before) ||
            (bytes > UINT32_MAX - total))
        {
            return UINT32_MAX;
        }
        total += (u32)bytes;
    }
    return total;
}

__attribute__((used)) volatile u32 gNdsAnimCacheMatchFighterBytes;
__attribute__((used)) volatile u32 gNdsAnimCachePackDroppedForFightersCount;
__attribute__((used)) volatile u32 gNdsAnimCacheArenaReserveFailSkips;
static u32 sNdsAnimCacheSetupGeneration;
static u32 sNdsAnimCacheReserveFailGeneration;
static sb32 sNdsAnimCacheReserveFailLatched;

/* Once a post-setup reservation cannot fit, this scene generation cannot make
 * it fit later: gSYTaskmanGeneralHeap is a bump allocator and pending fighter
 * bytes are explicitly reserved in the fit calculation.  Before this latch a
 * four-kind match that had no cache room repeated the full roster/heap sizing
 * path on every animation store (1,354 times in the 2026-09-15 P2-2p8 stress).
 * Keep one observed failure for the verifier, then make later attempts in the
 * same generation a constant-time decline. */
static sb32 ndsAnimCacheArenaReserveDecline(void)
{
    gNdsAnimCacheArenaReserveFailCount++;
    sNdsAnimCacheReserveFailGeneration = gNdsTaskmanHeapGeneration;
    sNdsAnimCacheReserveFailLatched = TRUE;
    return FALSE;
}

/* THE ELASTIC MOTION CACHE (P2-2p8, 2026-09-28).
 *
 * The raw cache used to be a block allocated below the cursor and sized by
 * what the heap spared after the fighters and a fixed 128 KiB keep-free: 51 KB
 * on the four-CPU gate's Dream Land and 0 B for a four-kind roster on the
 * full-content image, where every status change then read its clip from
 * storage mid-frame (~30K ticks). Most of that keep-free is never used -- the
 * match's low-water sits well above the 25,600 B floor -- but a static block
 * cannot give bytes back when the match does grow.
 *
 * The elastic cache borrows the free bytes at the TOP of the heap instead,
 * without allocating them: `end` does not move, so the source's GObj latch
 * and every admission check still read the true free space. An allocation
 * that would reach the borrowed range asks for it back first (the allocator
 * calls ndsAnimCacheElasticYield); the entries in the returned range are
 * dropped and the block's base moves up. Cached templates are copied into a
 * fighter's own heap before use, so nothing ever points into the block and
 * giving bytes back is always safe. */
__attribute__((used)) volatile u32 gNdsAnimCacheElasticCarves;
__attribute__((used)) volatile u32 gNdsAnimCacheElasticDrops;
/* Bytes kept below the block at the carve, so the next small allocations do
 * not each take a slice back; and the extra slice a yield returns. */
#define NDS_ANIM_CACHE_ELASTIC_FLOOR 12288u
#define NDS_ANIM_CACHE_ELASTIC_SLACK 8192u
#define NDS_ANIM_CACHE_ELASTIC_MIN 4096u
/* The elastic block's own cap: it gives bytes back on demand, so it is not
 * bounded by the static reservation's 258,048. */
#define NDS_ANIM_CACHE_ELASTIC_MAX_BYTES (448u * 1024u)

void ndsTaskmanElasticRegister(void *base, u8 *(*yield)(u8 *need_top));
static void ndsAnimCacheEvictRawRange(u32 offset, u32 size);

static u8 *ndsAnimCacheElasticYield(u8 *need_top)
{
    u8 *arena = sNdsAnimCacheArena;
    u32 bytes = sNdsAnimCacheArenaBytes;
    uintptr_t want;
    u32 delta;

    if ((arena == NULL) || (sNdsAnimCacheArenaElastic == FALSE) ||
        (sNdsAnimCacheArenaGeneration != gNdsTaskmanHeapGeneration))
    {
        return (u8 *)gSYTaskmanGeneralHeap.end;
    }
    want = ((uintptr_t)need_top + NDS_ANIM_CACHE_ELASTIC_SLACK + 31u) &
        ~(uintptr_t)31u;
    if ((want + NDS_ANIM_CACHE_ELASTIC_MIN) >= ((uintptr_t)arena + bytes))
    {
        ndsAnimCacheArenaDropForReset();
        NDS_DIAG(gNdsAnimCacheElasticDrops++);
        return (u8 *)gSYTaskmanGeneralHeap.end;
    }
    if (want <= (uintptr_t)arena)
    {
        return arena;
    }
    delta = (u32)(want - (uintptr_t)arena);
    ndsAnimPrefetchRetire(arena, arena + delta);
    ndsAnimCacheEvictRawRange(0u, delta);
    sNdsAnimCacheArena = arena + delta;
    sNdsAnimCacheArenaBytes = bytes - delta;
    sNdsAnimCacheArenaUsed = (sNdsAnimCacheArenaUsed > delta) ?
        (sNdsAnimCacheArenaUsed - delta) : 0u;
    gNdsAnimCacheArenaReservedBytes = sNdsAnimCacheArenaBytes;
    gNdsAnimCacheArenaUsedBytes = sNdsAnimCacheArenaUsed;
    return sNdsAnimCacheArena;
}

/* `available` is the true free space above the aligned cursor. */
static sb32 ndsAnimCacheArenaCarveElastic(size_t available,
                                           u32 fighter_bytes)
{
    uintptr_t top = (uintptr_t)gSYTaskmanGeneralHeap.end & ~(uintptr_t)31u;
    u32 bytes;

    if ((fighter_bytes > available) ||
        ((available - fighter_bytes) <=
         (NDS_ANIM_CACHE_ELASTIC_FLOOR + NDS_ANIM_CACHE_ELASTIC_MIN + 32u)))
    {
        return ndsAnimCacheArenaReserveDecline();
    }
    bytes = (u32)(available - fighter_bytes - NDS_ANIM_CACHE_ELASTIC_FLOOR -
                  32u);
    if (bytes > NDS_ANIM_CACHE_ELASTIC_MAX_BYTES)
    {
        bytes = NDS_ANIM_CACHE_ELASTIC_MAX_BYTES;
    }
    bytes &= ~31u;
    sNdsAnimCacheReserveFailLatched = FALSE;
    sNdsAnimCacheArena = (u8 *)(top - bytes);
    sNdsAnimCacheExtentOrigin = (uintptr_t)sNdsAnimCacheArena & ~(uintptr_t)15u;
    sNdsAnimCacheArenaBytes = bytes;
    sNdsAnimCacheArenaUsed = 0u;
    sNdsAnimCacheArenaRawOnly = TRUE;
    sNdsAnimCacheArenaElastic = TRUE;
    sNdsAnimCacheArenaGeneration = gNdsTaskmanHeapGeneration;
    gNdsAnimCacheArenaReservedBytes = bytes;
    gNdsAnimCacheArenaUsedBytes = 0u;
    gNdsAnimCacheArenaReserveCount++;
    NDS_DIAG(gNdsAnimCacheElasticCarves++);
    ndsTaskmanElasticRegister(sNdsAnimCacheArena, ndsAnimCacheElasticYield);
    return TRUE;
}

static sb32 ndsAnimCacheArenaEnsure(void)
{
    void *block;
    u32 reserve = 0u;
    u32 raw_bytes = (u32)NDS_ANIM_CACHE_STANDALONE_RAW_BYTES;
    u32 arena_bytes;
    u32 fighter_bytes;
    uintptr_t aligned;
    size_t available;

    /* CSS may already own its explicitly sized setup cache. Preserve it;
     * a fresh lazy carve must wait for the post-setup warmer in every scene.
     * Results also loads animations before its mandatory sprite surface, so
     * treating only battle constructors as unfinished steals that surface's
     * reserve. Initial reads retain the existing uncached load path. */
    if (ndsAnimCacheArenaStillOwned() != FALSE)
    {
        return TRUE;
    }
    if (sNdsAnimCacheSetupGeneration != gNdsTaskmanHeapGeneration)
    {
        return FALSE;
    }
    if ((sNdsAnimCacheReserveFailLatched != FALSE) &&
        (sNdsAnimCacheReserveFailGeneration == gNdsTaskmanHeapGeneration))
    {
        gNdsAnimCacheArenaReserveFailSkips++;
        return FALSE;
    }
    if (sNdsAnimCacheArena != NULL)
    {
        /* Had a block, no longer owns it: the heap was rewound under us. Every
         * cached pointer is stale, so drop the whole cache before re-reserving. */
        ndsAnimCacheArenaDropForReset();
    }
    if (ndsBattlePackCarveWorthIt() != FALSE)
    {
        reserve = (u32)NDS_BATTLEPACK_RESERVE_BYTES;
        raw_bytes = (u32)NDS_ANIM_CACHE_PACK_RAW_BYTES;
    }
    else
    {
        gNdsBattlePackCarveDeclineCount++;
    }
    arena_bytes = reserve + raw_bytes;
    fighter_bytes = ndsAnimCacheMatchFighterBytes();
    gNdsAnimCacheMatchFighterBytes = fighter_bytes;
    aligned = ((uintptr_t)gSYTaskmanGeneralHeap.ptr + NDS_RELOC_ALIGN_BYTES - 1u) &
              ~((uintptr_t)NDS_RELOC_ALIGN_BYTES - 1u);
    available = ((uintptr_t)gSYTaskmanGeneralHeap.end >= aligned) ?
        (uintptr_t)gSYTaskmanGeneralHeap.end - aligned : 0u;
    if (reserve == 0u)
    {
        return ndsAnimCacheArenaCarveElastic(available, fighter_bytes);
    }
    if ((fighter_bytes > available) ||
        (NDS_ANIM_CACHE_ARENA_KEEP_FREE >= available - fighter_bytes))
    {
        return ndsAnimCacheArenaReserveDecline();
    }
    available -= fighter_bytes + NDS_ANIM_CACHE_ARENA_KEEP_FREE;
    /* Give the fighters right of way. The pack is a performance optimisation
     * whose every failure path degrades to the on-demand loader, so trading it
     * for a match that can actually load is not a fidelity decision -- the
     * alternative is a halt. After dropping the pack, the raw cache below is
     * capped to the remaining space; a smaller cache retains its miss path. */
    if ((reserve != 0u) &&
        (ndsSyMallocWouldFit(&gSYTaskmanGeneralHeap,
                             (size_t)arena_bytes + fighter_bytes +
                                 NDS_ANIM_CACHE_ARENA_KEEP_FREE,
                             NDS_RELOC_ALIGN_BYTES) == FALSE))
    {
        reserve = 0u;
        raw_bytes = (u32)NDS_ANIM_CACHE_STANDALONE_RAW_BYTES;
        arena_bytes = raw_bytes;
        gNdsAnimCachePackDroppedForFightersCount++;
    }
    /* A full standalone cache also starved Fox: 258,048 bytes were reserved
     * before his 116,752-byte tree, leaving only 75,788. Keep as much cache as
     * fits after pending trees and the setup floor, rather than discarding the
     * cache outright. Its existing miss path remains source-correct. */
    if ((reserve == 0u) && (arena_bytes > available))
    {
        arena_bytes = (u32)available & ~(NDS_RELOC_ALIGN_BYTES - 1u);
    }
    if (arena_bytes == 0u)
    {
        return ndsAnimCacheArenaReserveDecline();
    }
    if (ndsSyMallocWouldFit(&gSYTaskmanGeneralHeap,
                            (size_t)arena_bytes + fighter_bytes +
                                NDS_ANIM_CACHE_ARENA_KEEP_FREE,
                            NDS_RELOC_ALIGN_BYTES) == FALSE)
    {
        return ndsAnimCacheArenaReserveDecline();
    }
    block = syTaskmanMalloc((size_t)arena_bytes, NDS_RELOC_ALIGN_BYTES);
    if (block == NULL)
    {
        return ndsAnimCacheArenaReserveDecline();
    }
    sNdsAnimCacheReserveFailLatched = FALSE;
    sNdsAnimCacheArena = block;
    sNdsAnimCacheExtentOrigin = (uintptr_t)block & ~(uintptr_t)15u;
    sNdsAnimCacheArenaBytes = arena_bytes;
    /* RawOnly is what tells the pack loader there is no carved region to stream
     * into; it is TRUE here for exactly the same reason it is TRUE for the
     * setup arena, and the loader's existing arm handles it. */
    sNdsAnimCacheArenaRawOnly = (reserve == 0u) ? TRUE : FALSE;
    /* CARVE THE PACK'S REGION FIRST, at reservation, not by being the first
     * caller of the bump allocator. Ordering was the first design and it lost:
     * fighter setup stores 3,728 bytes of animation into this arena before the
     * first scene update runs a pack step, so the 287,936-byte request was
     * refused by 848 bytes and `gNdsBattlePackHits` read 0 with
     * `gNdsAnimCacheArenaOverflowLastSize 287936` naming the victim
     * (soak 2026-08-15_015724). Now the blob owns [0, RESERVE) of every arena
     * generation and no store can get in front of it. */
    sNdsAnimCacheArenaUsed = reserve;
    /* Stamp the generation the block was taken under. Must be read AFTER the
     * allocation: syTaskmanMalloc cannot rewind the heap, so this is the same
     * value either way, but taking it here keeps the store adjacent to the
     * pointer it qualifies. */
    sNdsAnimCacheArenaGeneration = gNdsTaskmanHeapGeneration;
    /* Report what was actually taken, not the build-time maximum: since P2-3f9
     * this reservation is roster-dependent, and a ledger that always printed
     * the constant would hide the whole decision. */
    gNdsAnimCacheArenaReservedBytes = arena_bytes;
    gNdsAnimCacheArenaUsedBytes = sNdsAnimCacheArenaUsed;
    gNdsAnimCacheArenaReserveCount++;
    return TRUE;
}

/* CSS pins its initial clips in a scene-generation cache separate from the
 * battle pack. Size them with the same provider as the warm loader below;
 * roster additions must not silently exceed a historical fixed carve. */
static size_t ndsAnimCachePayloadBytes(u32 asset_id, sb32 *stream_ready,
                                         u32 *stream_size)
{
    size_t bytes;

    *stream_ready = FALSE;
    *stream_size = 0u;
    *stream_ready = ndsRelocAssetLoadFighterStreamClip(asset_id, NULL, stream_size);
    if (*stream_ready != FALSE)
    {
        return *stream_size;
    }
    bytes = ndsRelocGeneratedAllocSize(asset_id);
    if (bytes != 0u)
    {
        return bytes;
    }
    return ndsRelocAssetAllocSize(asset_id);
}

/* BattleShip's submotion descriptor tables are source data, not fighter-file
 * residency. CSS lazy acquisition may have zero, one, or four live Mains when
 * the animation arena is first requested, so deriving the working set through
 * FTData::p_file_main makes the reservation depend on acquisition order.
 *
 * Keep the CSS manifest at the behavioral source seam instead. Row 0 is the
 * DemoNull/Opening2 pose ftManagerMakeFighter touches before CSS applies its
 * Selected status. Every admitted Selected pose is compiled directly into
 * battleship_scsubsysdata_ft.c and therefore consumes no raw animation-cache
 * storage in this roster. If that source contract changes, the Selected loader
 * remains the required place to add the new cached identity.
 *
 * These declarations name the exact BattleShip tables linked by the fighter
 * subsystem; they exist independently of whether the corresponding Main has
 * been acquired into one of CSS's four resident blocks. */
extern FTMotionDesc dFTMarioSubMotionDescs[];
extern FTMotionDesc dFTFoxSubMotionDescs[];
#if NDS_DONKEY
extern FTMotionDesc dFTDonkeySubMotionDescs[];
#endif
extern FTMotionDesc dFTSamusSubMotionDescs[];
#if NDS_LUIGI
extern FTMotionDesc dFTLuigiSubMotionDescs[];
#endif
#if NDS_LINK
extern FTMotionDesc dFTLinkSubMotionDescs[];
#endif
extern FTMotionDesc dFTYoshiSubMotionDescs[];
#if NDS_CAPTAIN
extern FTMotionDesc dFTCaptainSubMotionDescs[];
#endif
extern FTMotionDesc dFTKirbySubMotionDescs[];
extern FTMotionDesc dFTPikachuSubMotionDescs[];
extern FTMotionDesc dFTPurinSubMotionDescs[];
extern FTMotionDesc dFTNessSubMotionDescs[];

static const FTMotionDesc * const
sNdsCssInitialMotionDescs[nFTKindPlayableEnd + 1] = {
    [nFTKindMario] = dFTMarioSubMotionDescs,
    [nFTKindFox] = dFTFoxSubMotionDescs,
#if NDS_DONKEY
    [nFTKindDonkey] = dFTDonkeySubMotionDescs,
#endif
    [nFTKindSamus] = dFTSamusSubMotionDescs,
#if NDS_LUIGI
    [nFTKindLuigi] = dFTLuigiSubMotionDescs,
#endif
#if NDS_LINK
    [nFTKindLink] = dFTLinkSubMotionDescs,
#endif
    [nFTKindYoshi] = dFTYoshiSubMotionDescs,
#if NDS_CAPTAIN
    [nFTKindCaptain] = dFTCaptainSubMotionDescs,
#endif
    [nFTKindKirby] = dFTKirbySubMotionDescs,
    [nFTKindPikachu] = dFTPikachuSubMotionDescs,
    [nFTKindPurin] = dFTPurinSubMotionDescs,
    [nFTKindNess] = dFTNessSubMotionDescs,
};

/* Size every admitted source row-0 clip before lazy fighter acquisition begins.
 * Asset-ID dedup handles any shared source identity. Payload bytes come from the
 * warm loader's own provider and the total uses the bump allocator's exact
 * 16-byte placement rule, so the reservation cannot drift from what loading
 * actually consumes. */
static u32 ndsAnimCacheSetupBytes(void)
{
    u32 ids[nFTKindPlayableEnd + 1];
    u32 count = 0u;
    u32 total = 0u;
    s32 kind;

    for (kind = nFTKindPlayableStart; kind <= nFTKindPlayableEnd; kind++)
    {
        const FTMotionDesc *motion_desc = sNdsCssInitialMotionDescs[kind];
        u32 asset_id;
        u32 i;
        u32 stream_size;
        sb32 stream_ready;
        size_t bytes;

        if (motion_desc == NULL)
        {
            continue;
        }
        asset_id = ndsRelocAssetIDForToken(
            (u32)(uintptr_t)motion_desc[0].anim_file_id);
        if ((asset_id == NDS_RELOC_ASSET_INVALID) ||
            (ndsRelocIsFighterAnimID(asset_id) == FALSE))
        {
            return 0u;
        }
        for (i = 0u; i < count && ids[i] != asset_id; i++) {}
        if (i != count) { continue; }
        ids[count++] = asset_id;
        bytes = ndsAnimCachePayloadBytes(asset_id, &stream_ready, &stream_size);
        if ((bytes == 0u) || (total > UINT32_MAX - 15u) ||
            (bytes > UINT32_MAX - total - 15u))
        {
            return 0u;
        }
        total = ((total + 15u) & ~15u) + (u32)bytes;
    }
    /* A P4 content's menu clips are not reserved here (S15): fourteen
     * contents' five rows came to 450 KB, more than the select has. Its
     * preview reads them when it plays them, into the slot's figatree heap,
     * which the select sizes for that content's clips. */
    return total;
}

/* THE VS SELECT'S OWN RESERVE. The 128 KiB above protects a match's later
 * growth (countdown threads, item actors); the select has none of that.
 * Measured 2026-10-07 on the all-content walk ROM. This reservation found
 * 176,352 B free against 52,000 + 128 KiB, so it declined and every preview
 * was off (owner report on play-1007i: the code had grown 3.3 KB). What the
 * select must still allocate after it:
 *   - the four slots' figatree heaps, 4 x 11,792 B;
 *   - the UI surface cache, 9,768 B;
 *   - the preview fighters' objects, 25,880 B for two previews (about 40 KiB
 *     for four).
 * That is about 97 KiB, inside 104 KiB. The door underlay (31,376 B,
 * nds_menu_shell_css.c) is a cache with a streamed fallback and now keeps
 * 48 KiB free behind itself. The lean pool sizes itself to what is left. */
#define NDS_ANIM_CACHE_CSS_KEEP_FREE (104u * 1024u)

NDS_COLD static sb32 ndsAnimCacheArenaEnsureSetupWith(u32 keep_free)
{
    void *block;
    u32 bytes;

    ndsAnimCacheValidateGeneration();
    if (ndsAnimCacheArenaStillOwned() != FALSE)
    {
        return TRUE;
    }
    if (sNdsAnimCacheArena != NULL)
    {
        ndsAnimCacheArenaDropForReset();
    }
    bytes = ndsAnimCacheSetupBytes();
    if ((bytes == 0u) ||
        (ndsSyMallocWouldFit(&gSYTaskmanGeneralHeap,
                            (size_t)bytes + keep_free,
                            NDS_RELOC_ALIGN_BYTES) == FALSE))
    {
        gNdsAnimCacheArenaReserveFailCount++;
        return FALSE;
    }
    block = syTaskmanMalloc((size_t)bytes,
                            NDS_RELOC_ALIGN_BYTES);
    if (block == NULL)
    {
        gNdsAnimCacheArenaReserveFailCount++;
        return FALSE;
    }
    sNdsAnimCacheArena = block;
    sNdsAnimCacheExtentOrigin = (uintptr_t)block & ~(uintptr_t)15u;
    sNdsAnimCacheArenaBytes = bytes;
    sNdsAnimCacheArenaUsed = 0u;
    sNdsAnimCacheArenaRawOnly = TRUE;
    sNdsAnimCacheArenaGeneration = gNdsTaskmanHeapGeneration;
    gNdsAnimCacheArenaReservedBytes = bytes;
    gNdsAnimCacheArenaUsedBytes = 0u;
    gNdsAnimCacheArenaReserveCount++;
    return TRUE;
}

static sb32 ndsAnimCacheArenaEnsureSetup(void)
{
    return ndsAnimCacheArenaEnsureSetupWith(NDS_ANIM_CACHE_ARENA_KEEP_FREE);
}

s32 ndsAnimCacheReserveCSSWorkingSet(void)
{
    return ndsAnimCacheArenaEnsureSetupWith(NDS_ANIM_CACHE_CSS_KEEP_FREE);
}

/* Bump allocation from the cache's own arena. Returns NULL on overflow, which is
 * the whole point: see the comment on NDS_ANIM_CACHE_ARENA_BYTES. */
NDS_COLD static void *ndsAnimCacheArenaAlloc(u32 size)
{
    u32 aligned;

    if (ndsAnimCacheArenaEnsure() == FALSE)
    {
        gNdsAnimCacheArenaOverflows++;
        gNdsAnimCacheArenaOverflowLastSize = size;
        gNdsAnimCacheArenaOverflowLastUsed = sNdsAnimCacheArenaUsed;
        return NULL;
    }
    aligned = (sNdsAnimCacheArenaUsed + 15u) & ~15u;
    if ((size == 0u) || (aligned > sNdsAnimCacheArenaBytes) ||
        (size > (sNdsAnimCacheArenaBytes - aligned)))
    {
        gNdsAnimCacheArenaOverflows++;
        gNdsAnimCacheArenaOverflowLastSize = size;
        gNdsAnimCacheArenaOverflowLastUsed = sNdsAnimCacheArenaUsed;
        return NULL;
    }
    sNdsAnimCacheArenaUsed = aligned + size;
    gNdsAnimCacheArenaUsedBytes = sNdsAnimCacheArenaUsed;
    return &sNdsAnimCacheArena[aligned];
}

/* TRUE when no allocation of any size can succeed. Exact, not a threshold: this
 * is ndsAnimCacheArenaAlloc's own refusal test with `size` at its minimum.
 *
 * It exists because ndsAnimWarmLoadOne calls ndsRelocAssetAllocSize -- a real
 * fopen plus header read -- BEFORE it asks the arena for bytes, so a full arena
 * paid one NitroFS open per remaining warm entry to learn something it already
 * knew. That was tolerable when the arena had 19.9% spare; with the resident
 * pack occupying it, it would be the whole rest of the list. */
static sb32 ndsAnimCacheArenaExhausted(void)
{
    u32 aligned;

    if (ndsAnimCacheArenaEnsure() == FALSE)
    {
        return TRUE;
    }
    aligned = (sNdsAnimCacheArenaUsed + 15u) & ~15u;
    return (aligned >= sNdsAnimCacheArenaBytes) ? TRUE : FALSE;
}

/* Give back the most recent allocation. Only valid for the immediately preceding
 * alloc with nothing in between, which is exactly the shape of the warm loader's
 * failure path -- it used to leak the buffer it had just taken. */
static void ndsAnimCacheArenaRelease(void *payload, u32 size)
{
    u8 *bytes = payload;

    if ((sNdsAnimCacheArena != NULL) && (bytes != NULL) &&
        ((bytes + size) == &sNdsAnimCacheArena[sNdsAnimCacheArenaUsed]))
    {
        sNdsAnimCacheArenaUsed = (u32)(bytes - sNdsAnimCacheArena);
        gNdsAnimCacheArenaUsedBytes = sNdsAnimCacheArenaUsed;
    }
}

/* ---- Slice 1 phase 5: the resident figatree pack's setup-time load --------
 *
 * The blob is a NitroFS payload streamed into the arena above, NOT `.incbin`
 * into `.rodata`: +288,992 B of ARM9 image was MEASURED to push
 * gNdsTaskmanArenaChosenSize 0x150000 -> 0x140000 with 16 alloc failures,
 * because the arena is one calloc from the same libnds heap the image bounds.
 * See the NDS_ANIM_CACHE_ARENA_BYTES comment and BATTLEPACK_POOL.md.
 *
 * IT IS STEPPED. It rides ndsAnimCachePreloadStep so each read remains a
 * bounded chunk even though battle startup now drains the steps before BGM:
 *
 *   1. Historical safety. E4 loaded 41 assets in ONE call AFTER BGM was live
 *      and Boundary refused the build on the ADPCM smoke. The new startup
 *      barrier runs before mpCollisionSetPlayBGM, but keeping bounded chunks
 *      prevents this helper from regressing if another caller steps it live.
 *   2. Lazy reservation is a SAFETY property, not an optimisation. Taking the
 *      arena on the first step rather than before fighter setup means
 *      ftManagerSetupFilesAllKind has already taken its 116,752 bytes. The
 *      pre-BGM barrier is deliberately reached only after source battle setup,
 *      so this can never be the allocation that starves fighter construction.
 *
 * Every failure degrades to the generic acquisition path: the pack is simply
 * not published, ndsBattlePackFindFigatree returns NULL, and the load runs as
 * it does today. A partial blob is never published. */

#define NDS_BATTLEPACK_PATH "nitro:/animation/battlepack_fox.bin"
/* 40 B of header padded to the 48 B directory offset (generate_battlepack_anim
 * BLOB_DIR_OFF). Read as words so the u32 fields are naturally aligned -- an
 * unaligned ARM9 LDR rotates the word instead of faulting. */
#define NDS_BATTLEPACK_HEADER_WORDS 12u
/* One bounded chunk per preload step. 287,904 / 16,384 = 18 steps. */
#define NDS_BATTLEPACK_STEP_BYTES 16384u

#define NDS_BATTLEPACK_LOAD_IDLE 0u
#define NDS_BATTLEPACK_LOAD_STREAMING 1u
#define NDS_BATTLEPACK_LOAD_DONE 2u
#define NDS_BATTLEPACK_LOAD_FAILED 3u

static u8 *sNdsBattlePackDst;
static u32 sNdsBattlePackTotal;
static u32 sNdsBattlePackCursor;
static u32 sNdsBattlePackLoadState;

static void ndsBattlePackResidencyDrop(void)
{
    ndsBattlePackDrop();
    sNdsBattlePackDst = NULL;
    sNdsBattlePackTotal = 0u;
    sNdsBattlePackCursor = 0u;
    sNdsBattlePackLoadState = NDS_BATTLEPACK_LOAD_IDLE;
    gNdsBattlePackResidentBytes = 0u;
}

/* Retry a load that failed, without re-streaming one that succeeded. */
static void ndsBattlePackResidencyRearm(void)
{
    if (sNdsBattlePackLoadState == NDS_BATTLEPACK_LOAD_FAILED)
    {
        sNdsBattlePackLoadState = NDS_BATTLEPACK_LOAD_IDLE;
    }
}

NDS_COLD static void ndsBattlePackResidencyFail(void)
{
    /* Hand the reserve to the raw cache rather than stranding 288 KiB of arena
     * on a degraded run -- but ONLY while the cache has taken nothing yet, or
     * rewinding the cursor would alias entries that already live above it. */
    if ((sNdsAnimCacheArena != NULL) &&
        (sNdsAnimCacheArenaUsed == NDS_BATTLEPACK_RESERVE_BYTES))
    {
        sNdsAnimCacheArenaUsed = 0u;
        gNdsAnimCacheArenaUsedBytes = 0u;
    }
    ndsBattlePackResidencyDrop();
    sNdsBattlePackLoadState = NDS_BATTLEPACK_LOAD_FAILED;
    gNdsBattlePackLoadFails++;
}

/* TRUE while the pack still needs steps, so the caller holds the warm walk off
 * the arena until the blob owns its bytes. */
static sb32 ndsBattlePackResidencyStep(void)
{
    u32 want;

    /* P2-3f9. ASK BEFORE RESERVING, NOT AFTER. The carve is now a per-match
     * decision (see ndsBattlePackCarveWorthIt), and this function's lazy
     * `ndsAnimCacheArenaEnsure()` below is what takes it. Checking the arena's
     * RawOnly flag alone is NOT enough here: on the first step the arena does
     * not exist yet, so RawOnly reads FALSE, Ensure would build a raw-only
     * arena, and this body would then stream 287,904 bytes of blob into a
     * 163,840-byte block. Same predicate, asked first, and the load state
     * latches so the question is answered once per scene. */
    if (ndsBattlePackCarveWorthIt() == FALSE)
    {
        if (sNdsBattlePackLoadState != NDS_BATTLEPACK_LOAD_FAILED)
        {
            ndsBattlePackResidencyFail();
        }
        return FALSE;
    }
    /* A setup-only arena has no carved BattlePack region.  This can only be
     * reached if a caller starts the full match warm walk in the same scene;
     * fail the optional pack open rather than aliasing raw animation entries.
     * A normal scene transition invalidates the arena and restores IDLE. */
    if (sNdsAnimCacheArenaRawOnly != FALSE)
    {
        if (sNdsBattlePackLoadState != NDS_BATTLEPACK_LOAD_FAILED)
        {
            ndsBattlePackResidencyFail();
        }
        return FALSE;
    }
    if ((sNdsBattlePackLoadState == NDS_BATTLEPACK_LOAD_DONE) ||
        (sNdsBattlePackLoadState == NDS_BATTLEPACK_LOAD_FAILED))
    {
        return FALSE;
    }
    if (sNdsBattlePackLoadState == NDS_BATTLEPACK_LOAD_IDLE)
    {
        u32 head[NDS_BATTLEPACK_HEADER_WORDS];
        u32 total;
        uintptr_t base;

        /* The reserve exists only inside a live arena, so take ownership first.
         * This is also where the lazy reservation happens -- after source fighter
         * setup, at the first preload step, never before battle allocations. */
        if (ndsAnimCacheArenaEnsure() == FALSE)
        {
            ndsBattlePackResidencyFail();
            return FALSE;
        }
        if (ndsRelocAssetReadRawRange(NDS_BATTLEPACK_PATH, 0u, head,
                                      (u32)sizeof(head)) == FALSE)
        {
            ndsBattlePackResidencyFail();
            return FALSE;
        }
        /* head[2] is blob_bytes. Magic and version are re-checked by
         * ndsBattlePackAdopt against the bytes that actually landed; all this
         * needs is a length that fits the carved reserve. A blob larger than
         * the build-time NDS_BATTLEPACK_BLOB_BYTES the reserve was sized
         * from means the NitroFS payload and the ARM9 image disagree, which is
         * a build defect and is refused rather than truncated. */
        total = head[2];
        if ((total < (u32)sizeof(head)) ||
            (total > (NDS_BATTLEPACK_RESERVE_BYTES -
                      NDS_BATTLEPACK_LINE_BYTES)))
        {
            ndsBattlePackResidencyFail();
            return FALSE;
        }
        base = ((uintptr_t)sNdsAnimCacheArena +
                (NDS_BATTLEPACK_LINE_BYTES - 1u)) &
               ~(uintptr_t)(NDS_BATTLEPACK_LINE_BYTES - 1u);
        sNdsBattlePackDst = (u8 *)base;
        sNdsBattlePackTotal = total;
        /* From zero, not from sizeof(head): re-reading the 48 header bytes
         * through the same path costs nothing and keeps the CPU from having
         * written any byte the file read may later invalidate a line under. */
        sNdsBattlePackCursor = 0u;
        sNdsBattlePackLoadState = NDS_BATTLEPACK_LOAD_STREAMING;
    }
    want = sNdsBattlePackTotal - sNdsBattlePackCursor;
    if (want > NDS_BATTLEPACK_STEP_BYTES)
    {
        want = NDS_BATTLEPACK_STEP_BYTES;
    }
    if (ndsRelocAssetReadRawRange(NDS_BATTLEPACK_PATH, sNdsBattlePackCursor,
                                  &sNdsBattlePackDst[sNdsBattlePackCursor],
                                  want) == FALSE)
    {
        ndsBattlePackResidencyFail();
        return FALSE;
    }
    sNdsBattlePackCursor += want;
    gNdsBattlePackLoadSteps++;
    if (sNdsBattlePackCursor < sNdsBattlePackTotal)
    {
        return TRUE;
    }
    if (ndsBattlePackAdopt(sNdsBattlePackDst, sNdsBattlePackTotal) == FALSE)
    {
        ndsBattlePackResidencyFail();
        return FALSE;
    }
    sNdsBattlePackLoadState = NDS_BATTLEPACK_LOAD_DONE;
    gNdsBattlePackResidentBytes = sNdsBattlePackTotal;
    return FALSE;
}


/* An exact index over the entries (P2-2p8, 2026-09-29): a low-byte hint
 * answered a hit, but every miss scanned all entries, and most finds miss --
 * the preload steps ask after clips not yet held (1,348 finds a gate match at
 * 872 ticks each). Open addressing on the asset id, 512 slots for at most 256
 * entries, slot = entry index + 1 (0 empty), kept in step with every store,
 * removal and reset. Entries are unique per asset, so it returns the entry a
 * scan would. (The hint-and-scan arm and its A/B word left 2026-10-18.) */

static inline u32 ndsAnimCacheIndexHome(u32 asset_id)
{
    return (asset_id * 0x9E3779B1u) >> 23;
}

static u32 ndsAnimCacheIndexSlot(u32 asset_id)
{
    u32 slot = ndsAnimCacheIndexHome(asset_id);
    u32 probes;

    for (probes = 0u; probes < NDS_ANIM_CACHE_INDEX_SLOTS; probes++)
    {
        const u32 entry = sNdsAnimCacheIndex[slot];

        if (entry == 0u)
        {
            break;
        }
        if ((entry <= sNdsAnimCacheCount) &&
            (sNdsAnimCache[entry - 1u].asset_id == asset_id))
        {
            return slot;
        }
        slot = (slot + 1u) & (NDS_ANIM_CACHE_INDEX_SLOTS - 1u);
    }
    return NDS_ANIM_CACHE_INDEX_NONE;
}

static void ndsAnimCacheIndexInsert(u32 asset_id, u32 index)
{
    u32 slot = ndsAnimCacheIndexHome(asset_id);

    while (sNdsAnimCacheIndex[slot] != 0u)
    {
        slot = (slot + 1u) & (NDS_ANIM_CACHE_INDEX_SLOTS - 1u);
    }
    sNdsAnimCacheIndex[slot] = (u16)(index + 1u);
}

/* Linear probing's deletion: empty the slot, then pull back every later
 * member of the run whose home does not lie cyclically in (hole, it]. */
static void ndsAnimCacheIndexDelete(u32 hole)
{
    u32 next = hole;

    sNdsAnimCacheIndex[hole] = 0u;
    for (;;)
    {
        u32 home;
        u32 entry;

        next = (next + 1u) & (NDS_ANIM_CACHE_INDEX_SLOTS - 1u);
        entry = sNdsAnimCacheIndex[next];
        if (entry == 0u)
        {
            return;
        }
        home = ndsAnimCacheIndexHome(sNdsAnimCache[entry - 1u].asset_id);
        if ((hole <= next) ? ((hole < home) && (home <= next)) :
                             ((hole < home) || (home <= next)))
        {
            continue;
        }
        sNdsAnimCacheIndex[hole] = (u16)entry;
        sNdsAnimCacheIndex[next] = 0u;
        hole = next;
    }
}

static NDSAnimCacheEntry *ndsAnimCacheFind(u32 asset_id)
{
    u32 slot;

    /* The ownership test belongs on the READ path too, not only where the arena is
     * reserved. Every entry's payload points into the reserved block, so once the
     * heap has been rewound a hit would hand back a pointer into memory the next
     * scene is already reusing -- silent corruption, and strictly worse than the
     * hang this whole change set exists to remove. A miss is free.
     *
     * Cheap by construction: two pointer compares against a bump cursor, and only
     * when the cache is non-empty. */
    ndsAnimCacheValidateGeneration();
    if (sNdsAnimCacheCount == 0u)
    {
        return NULL;
    }
    slot = ndsAnimCacheIndexSlot(asset_id);
    return (slot == NDS_ANIM_CACHE_INDEX_NONE) ? NULL :
        &sNdsAnimCache[sNdsAnimCacheIndex[slot] - 1u];
}

static void ndsAnimCacheRemoveEntry(u32 index)
{
    if (index >= sNdsAnimCacheCount)
    {
        return;
    }
    if (sNdsAnimCache[index].prefetched != 0u)
    {
        NDS_DIAG(gNdsAnimPrefetchWasted++);
    }
    if (gNdsAnimCacheBytes >= sNdsAnimCache[index].size)
    {
        gNdsAnimCacheBytes -= sNdsAnimCache[index].size;
    }
    else
    {
        gNdsAnimCacheBytes = 0u;
    }
    {
        const u32 slot = ndsAnimCacheIndexSlot(sNdsAnimCache[index].asset_id);

        if (slot != NDS_ANIM_CACHE_INDEX_NONE)
        {
            ndsAnimCacheIndexDelete(slot);
        }
    }
    sNdsAnimCacheCount--;
    if (index != sNdsAnimCacheCount)
    {
        /* The last entry moves down: its slot, found on its probe run by
         * the old position it names, now names `index`. */
        u32 slot = ndsAnimCacheIndexHome(
            sNdsAnimCache[sNdsAnimCacheCount].asset_id);

        while (sNdsAnimCacheIndex[slot] != 0u)
        {
            if (sNdsAnimCacheIndex[slot] == sNdsAnimCacheCount + 1u)
            {
                sNdsAnimCacheIndex[slot] = (u16)(index + 1u);
                break;
            }
            slot = (slot + 1u) & (NDS_ANIM_CACHE_INDEX_SLOTS - 1u);
        }
        sNdsAnimCache[index] =
            sNdsAnimCache[sNdsAnimCacheCount];
        sNdsAnimCacheLo[index] = sNdsAnimCacheLo[sNdsAnimCacheCount];
        sNdsAnimCacheHi[index] = sNdsAnimCacheHi[sNdsAnimCacheCount];
        sNdsAnimCacheRef[index] = sNdsAnimCacheRef[sNdsAnimCacheCount];
    }
}

static void ndsAnimCacheEvictRawRange(u32 offset, u32 size)
{
    const u8 *write_start = &sNdsAnimCacheArena[offset];
    const u8 *write_end = write_start + size;
    u32 i = 0u;

    ndsAnimPinsRescueRange(write_start, write_end);

    {
        const u32 lo = ndsAnimExtentUnitFloor(write_start);
        const u32 hi = ndsAnimExtentUnitCeil(write_end);

        if ((lo != NDS_ANIM_EXTENT_NONE) && (hi != NDS_ANIM_EXTENT_NONE))
        {
            while (i < sNdsAnimCacheCount)
            {
                if ((sNdsAnimCacheLo[i] < hi) && (lo < sNdsAnimCacheHi[i]) &&
                    (sNdsAnimCacheHi[i] != NDS_ANIM_EXTENT_NONE))
                {
                    ndsAnimCacheRemoveEntry(i);
                }
                else
                {
                    i++;
                }
            }
            return;
        }
    }
    while (i < sNdsAnimCacheCount)
    {
        const u8 *entry_start = ndsAnimCacheEntryFirst(&sNdsAnimCache[i]);
        const u8 *entry_end = (const u8 *)sNdsAnimCache[i].payload +
            sNdsAnimCache[i].size;

        if ((write_start < entry_end) && (entry_start < write_end))
        {
            ndsAnimCacheRemoveEntry(i);
        }
        else
        {
            i++;
        }
    }
}

/* Raw templates are copied into each fighter's authoritative heap before any
 * fixup or use, so the cache owns no live object pointers. Keep the arena as a
 * variable-size circular log: wrapping evicts only byte ranges the incoming
 * template overwrites instead of invalidating every unrelated clip at once. */
/* THE RING STEPS OVER CLIPS IN USE (P2-2p8, 2026-09-30).
 *
 * The ring overwrote whatever its cursor reached, so a clip every fighter
 * keeps returning to -- each one's Wait, fetched 34-55 times a match -- was
 * dropped on every lap and read from storage again (~5 times a match each,
 * ~31K ticks a read). A clip fetched since the cursor last passed it is now
 * stepped over once (its mark is cleared) and the new clip goes after it:
 * the CLOCK approximation of LRU, over variable sizes and without moving a
 * byte. The bytes skipped before such a clip stay unused until the next lap.
 * Same ROM, four lab stages: 4-8% fewer reads (replayed on the lab traces:
 * 7-12%; LRU 8-12%). Bounded: after NDS_ANIM_CACHE_CLOCK_STEPS steps (each clears at
 * least one mark) the range is evicted as before. Only which clips stay
 * cached changes; a clip's bytes are the same wherever they come from. */
__attribute__((used)) volatile u32 gNdsAnimCacheClockSkips;
#define NDS_ANIM_CACHE_CLOCK_STEPS 8u

/* `align` (a power of two, >= 16) aligns the returned ADDRESS: the arena's
 * base is only guaranteed NDS_RELOC_ALIGN_BYTES. */
static void *ndsAnimCacheRawRingAllocAligned(u32 size, u32 align)
{
    uintptr_t base;
    u32 aligned;
    u32 first;

    if (ndsAnimCacheArenaEnsure() == FALSE)
    {
        return NULL;
    }
    base = (uintptr_t)sNdsAnimCacheArena;
    first = (u32)(((base + align - 1u) & ~(uintptr_t)(align - 1u)) -
                  (uintptr_t)sNdsAnimCacheArena);
    if ((size == 0u) || (first > sNdsAnimCacheArenaBytes) ||
        (size > (sNdsAnimCacheArenaBytes - first)))
    {
        gNdsAnimCacheArenaOverflows++;
        gNdsAnimCacheArenaOverflowLastSize = size;
        gNdsAnimCacheArenaOverflowLastUsed = sNdsAnimCacheArenaUsed;
        return NULL;
    }
    aligned = (u32)(((base + sNdsAnimCacheArenaUsed + align - 1u) &
                     ~(uintptr_t)(align - 1u)) - base);
    if ((aligned > sNdsAnimCacheArenaBytes) ||
        (size > (sNdsAnimCacheArenaBytes - aligned)))
    {
        aligned = first;
        gNdsAnimCacheRawRecycles++;
    }
    {
        u32 steps;

        for (steps = 0u; steps < NDS_ANIM_CACHE_CLOCK_STEPS; steps++)
        {
            const u8 *lo = sNdsAnimCacheArena + aligned;
            const u8 *hi = lo + size;
            const u8 *past = NULL;
            u32 i;
            const u32 ulo = ndsAnimExtentUnitFloor(lo);
            const u32 uhi = ndsAnimExtentUnitCeil(hi);

            if ((ulo != NDS_ANIM_EXTENT_NONE) &&
                (uhi != NDS_ANIM_EXTENT_NONE))
            {
                for (i = 0u; i < sNdsAnimCacheCount; i++)
                {
                    if ((sNdsAnimCacheRef[i] != 0u) &&
                        (sNdsAnimCacheLo[i] < uhi) &&
                        (ulo < sNdsAnimCacheHi[i]) &&
                        (sNdsAnimCacheHi[i] != NDS_ANIM_EXTENT_NONE))
                    {
                        NDSAnimCacheEntry *e = &sNdsAnimCache[i];
                        const u8 *t = (const u8 *)e->payload + e->size;

                        sNdsAnimCacheRef[i] = 0u;
                        e->referenced = 0u;
                        if ((past == NULL) || (t > past))
                        {
                            past = t;
                        }
                    }
                }
            }
            else for (i = 0u; i < sNdsAnimCacheCount; i++)
            {
                NDSAnimCacheEntry *e = &sNdsAnimCache[i];
                const u8 *s = ndsAnimCacheEntryFirst(e);
                const u8 *t = (const u8 *)e->payload + e->size;

                if ((e->referenced != 0u) && (s < hi) && (lo < t))
                {
                    e->referenced = 0u;
                    sNdsAnimCacheRef[i] = 0u;
                    if ((past == NULL) || (t > past))
                    {
                        past = t;
                    }
                }
            }
            if (past == NULL)
            {
                break;
            }
            NDS_DIAG(gNdsAnimCacheClockSkips++);
            aligned = (u32)((((uintptr_t)past + align - 1u) &
                             ~(uintptr_t)(align - 1u)) - base);
            if ((aligned > sNdsAnimCacheArenaBytes) ||
                (size > (sNdsAnimCacheArenaBytes - aligned)))
            {
                aligned = first;
                gNdsAnimCacheRawRecycles++;
            }
        }
    }
    ndsAnimPrefetchRetire(&sNdsAnimCacheArena[aligned],
                            &sNdsAnimCacheArena[aligned] + size);
    ndsAnimCacheEvictRawRange(aligned, size);
    sNdsAnimCacheArenaUsed = aligned + size;
    gNdsAnimCacheArenaUsedBytes = sNdsAnimCacheArenaUsed;
    return &sNdsAnimCacheArena[aligned];
}

static void *ndsAnimCacheRawRingAlloc(u32 size)
{
    return ndsAnimCacheRawRingAllocAligned(size, 16u);
}

/* Called with the payload already byte-swapped and not yet fixed up. */
static void ndsAnimCacheStore(u32 asset_id, const void *data, u32 size,
                                const NDSRelocAssetHeader *header,
                                u32 ready_kind)
{
    NDSAnimCacheEntry *entry;
    void *payload;

    if ((data == NULL) || (size == 0u) || (header == NULL))
    {
        gNdsAnimCacheRejects++;
        return;
    }
    if (sNdsAnimCacheCount >= NDS_ANIM_CACHE_ENTRIES)
    {
        if ((ndsAnimCacheArenaEnsure() != FALSE) &&
            (sNdsAnimCacheArenaRawOnly != FALSE))
        {
            /* A full metadata table can occur before the byte ring wraps when
             * clips are tiny. Evict one template; payload ownership is still
             * governed by the ring range and no live object points at it. */
            ndsAnimCacheRemoveEntry(0u);
        }
        else
        {
            gNdsAnimCacheRejects++;
            return;
        }
    }
    payload = ((ndsAnimCacheArenaEnsure() != FALSE) &&
               (sNdsAnimCacheArenaRawOnly != FALSE)) ?
        ndsAnimCacheRawRingAlloc(size) : ndsAnimCacheArenaAlloc(size);
    if (payload == NULL)
    {
        ndsAnimNoteRejected(asset_id, size);
        gNdsAnimCacheRejects++;
        return;
    }
    memcpy(payload, data, size);
    entry = &sNdsAnimCache[sNdsAnimCacheCount++];
    entry->asset_id = asset_id;
    entry->referenced = 0u;
    entry->prefetched = 0u;
    ndsAnimCacheIndexInsert(asset_id, sNdsAnimCacheCount - 1u);
    entry->size = size;
    entry->image_units = 0u;
    entry->payload = payload;
    ndsAnimCacheSetExtent(sNdsAnimCacheCount - 1u);
    entry->header = *header;
    /* Written unconditionally, and that is not defensive tidiness: entries are
     * reused across a scene rewind, so leaving this field alone would let a slot
     * keep a stale TRUE from a previous match's asset and skip a transform that
     * had never been applied to these bytes. */
    if (ready_kind == NDS_ANIM_CACHE_READY_STREAM)
    {
        entry->aobj16_ready = NDS_ANIM_CACHE_READY_STREAM;
    }
    else
    {
        entry->aobj16_ready =
            (ndsAnimPrebakeAObj16(asset_id, payload, size, header) != FALSE)
                ? NDS_ANIM_CACHE_READY_PREBAKE :
                  NDS_ANIM_CACHE_READY_RAW;
    }
    gNdsAnimCacheFills++;
    gNdsAnimCacheBytes += size;
    if (asset_id < (NDS_ANIM_STORED_BITS * 32u))
    {
        u32 word = asset_id >> 5;
        u32 bit = 1u << (asset_id & 31u);

        if ((sNdsAnimStoredThisMatch[word] & bit) != 0u)
        {
            NDS_DIAG(gNdsAnimCacheRestores++);
        }
        sNdsAnimStoredThisMatch[word] |= bit;
    }
}

/* A MISS READ STRAIGHT INTO THE RING (P2-2p8, 2026-09-30).
 *
 * The stream miss read a clip into the fighter's figatree heap, copied it
 * into the ring as a template, registered the heap as a loaded file and
 * returned the heap -- and the next fetch of the clip was a zero-copy hit on
 * the ring's copy. This reads the clip's whole sectors into the ring in one
 * storage command (ndsRelocAssetReadFighterStreamClipSpan), leaves the clip
 * where it landed, gives back the tail sector's spare bytes, and makes
 * the entry the READY_STREAM template the store would have made; the caller
 * then pins it exactly as it pins a hit. The heap copy, its registration and
 * the second storage request go; the bytes the parser reads are the pack's
 * own either way. Any refusal returns NULL before an entry exists and the
 * established miss path runs. */
__attribute__((used)) volatile u32 gNdsAnimDirectReads;
__attribute__((used)) volatile u32 gNdsAnimDirectRefusals;

/* A READY_STREAM entry for `size` clip bytes at `payload` in the ring, with
 * `image` bytes of start image before them. */
static NDSAnimCacheEntry *ndsAnimCacheAddStreamEntry(u32 asset_id,
                                                         u8 *payload, u32 size,
                                                         u32 image)
{
    NDSAnimCacheEntry *entry;

    if (sNdsAnimCacheCount >= NDS_ANIM_CACHE_ENTRIES)
    {
        /* As the store does: a full table before the ring wraps. */
        ndsAnimCacheRemoveEntry(0u);
    }
    entry = &sNdsAnimCache[sNdsAnimCacheCount++];
    entry->asset_id = asset_id;
    entry->referenced = 0u;
    entry->prefetched = 0u;
    ndsAnimCacheIndexInsert(asset_id, sNdsAnimCacheCount - 1u);
    entry->size = size;
    entry->image_units = image / NDS_FTANIM_STREAM_IMAGE_UNIT;
    entry->payload = payload;
    ndsAnimCacheSetExtent(sNdsAnimCacheCount - 1u);
    memset(&entry->header, 0, sizeof(entry->header));
    entry->header.file_id = asset_id;
    entry->header.data_size = size;
    entry->header.reloc_intern_offset = 0xffffu;
    entry->header.reloc_extern_offset = 0xffffu;
    entry->aobj16_ready = NDS_ANIM_CACHE_READY_STREAM;
    gNdsAnimCacheFills++;
    gNdsAnimCacheBytes += size;
    if (asset_id < (NDS_ANIM_STORED_BITS * 32u))
    {
        u32 word = asset_id >> 5;
        u32 bit = 1u << (asset_id & 31u);

        if ((sNdsAnimStoredThisMatch[word] & bit) != 0u)
        {
            NDS_DIAG(gNdsAnimCacheRestores++);
        }
        sNdsAnimStoredThisMatch[word] |= bit;
    }
    return entry;
}

/* A clip read as whole sectors to `slot` stays where its sector put it
 * (2026-12-21): sliding it down to the slot's start gave back ~250 of its 2-6
 * KB, and cost ~1.6 ticks a byte in the tick that changes the action. The
 * packs keep clips at 16-byte offsets, which is all the parser asks; in one
 * that did not, a clip would lose the start image before it. */
static u8 *ndsAnimClipInSectors(u8 *slot, u32 head, u32 size, u32 *image)
{
    if ((head & 15u) != 0u)
    {
        memmove(slot, slot + head, size);
        *image = 0u;
        return slot;
    }
    return slot + head;
}

static const NDSAnimCacheEntry *ndsAnimDirectReadEntry(u32 asset_id)
{
    NDSFtAnimStreamSpan clip;
    u8 *slot;

    if ((ndsRelocAssetFighterStreamClipSpan(asset_id, &clip) == FALSE) ||
        (ndsAnimCacheArenaEnsure() == FALSE) ||
        (sNdsAnimCacheArenaRawOnly == FALSE))
    {
        NDS_DIAG(gNdsAnimDirectRefusals++);
        return NULL;
    }
    slot = (u8 *)ndsAnimCacheRawRingAllocAligned(clip.span, 32u);
    if ((slot != NULL) && (sNdsAnimLandingWanted != FALSE))
    {
        const NDSAnimCacheEntry *landing =
            ndsAnimLandingEntry(asset_id, slot, &clip);

        if (landing != NULL)
        {
            return landing;
        }
    }
    if ((slot == NULL) ||
        (ndsRelocAssetReadFighterStreamClipSpan(asset_id, slot, clip.span) ==
         FALSE))
    {
        /* The slot's range was evicted and holds nothing: no entry names it. */
        NDS_DIAG(gNdsAnimDirectRefusals++);
        return NULL;
    }
    slot = ndsAnimClipInSectors(slot, clip.head, clip.size, &clip.image);
    sNdsAnimCacheArenaUsed = (u32)(slot - sNdsAnimCacheArena) + clip.size;
    gNdsAnimCacheArenaUsedBytes = sNdsAnimCacheArenaUsed;
    return ndsAnimCacheAddStreamEntry(asset_id, slot, clip.size, clip.image);
}

/* THE MOTION PREFETCH (P2-2p8, 2026-09-30).
 *
 * A clip read blocks the ARM9 for the whole ARM7 round trip (~21K ticks
 * after ndsAnimDirectReadEntry), and most reads are a fighter's FIRST use
 * of a clip, which no eviction policy can avoid. What follows a clip is
 * predictable: the table (scripts/motion/generate_clip_successors.py, from
 * lab clip traces) names the two clips that most often followed each one in
 * the same fighter's fetches. An installed clip is queued; in the frame's
 * idle time before its presentation VBlank (ndsAnimPrefetchIdle, called
 * from the VBlank wait) its successors are read into ring slots
 * ASYNCHRONOUSLY (ndsAudioStorageReadAsync) and landed as ordinary
 * READY_STREAM entries. A fetch of a clip still in flight waits for that read
 * instead of starting another. Issued at the install instead, the reads
 * queued the next blocking read behind them on the ARM7 and the issue and
 * landing added ~6K ticks a status change: blocking reads -55%, P95 +5..16K
 * (same ROM, seven stages). In the idle time both costs are off the frame.
 *
 * Nothing the game computes depends on it: a clip's bytes are the pack's
 * whether read now, earlier or never. An ARM7 write must never land in bytes
 * something else owns, so every path that takes ring bytes first waits for a
 * read covering them (ndsAnimPrefetchRetire: the ring allocation, the
 * elastic give-back, the arena drop) and the heap reset waits for all of them
 * (ndsAnimPrefetchDrain, battleship_sys_malloc.c). Two requests at most in
 * flight: the ARM7 mailbox holds 32 (FGM fills use 16, a sync read and its
 * resends 4). */
#include <nds/nds_audio_storage.h>
#include <nds/generated/nds_clip_successors.generated.h>

#define NDS_ANIM_PREFETCH_SLOTS 2u
typedef struct NDSAnimPrefetch {
    /* One D-cache line of its own: the ARM7 writes its reply here. */
    NdsAudioStorageRequest request;
    u8 *slot;
    u32 asset_id;
    u16 head;
    u16 image;                          /* the start image's bytes, up to head */
    u32 size;
    u32 span;
    u32 generation;
    u32 busy;
    u32 sent;                           /* a landing's tickGetCount; its `busy`
                                         * is 1 and the bytes seen landed */
} NDSAnimPrefetch;
static NDSAnimPrefetch sNdsAnimPrefetchSlots[NDS_ANIM_PREFETCH_SLOTS];

/* THE CLIP LANDS UNDER THE STATUS CHANGE (2026-12-22).
 *
 * A clip the ring does not hold takes ~30K ticks to come from the card, and
 * four fighters with contents miss on four fetches of five: the ring has room
 * for eleven clips. The status change that asks for one has as much work of its
 * own to do: it resets the joints, binds the slot table, and parses the joints'
 * streams one after the other, in the order they lie in the clip. So
 * ftMainSetStatus gets the clip's address while it lands (ndsRelocGetMotionClip)
 * and the pose engine waits for the bytes it is about to read, no more, when the
 * fighter's body is looked at: the slot table (at the bind, where the motion has
 * a root joint), a joint's stream at its first parse, the whole clip at anything
 * later (nds_ft_pose.c). Every other reader waits for the whole clip:
 * the generic bind, the copy to the fighter's heap, a caller of
 * lbRelocGetForceExternHeapFile, and whoever takes the bytes (Retire, Drain).
 *
 * What is computed, and in which order, is what it was with the clip there from
 * the start, and no byte is read before it has landed: the result cannot depend
 * on when it lands (bench.py --set gNdsLabLandingTicks=N).
 *
 * A landing owns its whole sectors in the ring, the spare bytes of the last one
 * too, until the ARM7 has replied. */
#define NDS_ANIM_LANDINGS 4u               /* a fighter each: nobody waits for
                                             * one before his body is looked at */
static NDSAnimPrefetch sNdsAnimLandings[NDS_ANIM_LANDINGS];
static u32 sNdsAnimLandingNext;
u32 gNdsAnimLandings;

/* Wait for `need` bytes of a landing; with the last of them it is over. */
static void ndsAnimLandingWait(NDSAnimPrefetch *p, u32 need)
{
    const s32 landed =
        ndsAudioStorageLandingWait(&p->request, need, p->sent);

    if ((landed >= 0) && ((u32)landed < p->span))
    {
        p->busy = (u32)landed | 1u;
        return;
    }
    if ((landed < 0) &&
        (ndsRelocAssetReadFighterStreamClipSpan(p->asset_id, p->slot,
                                                p->span) == FALSE))
    {
        /* The card does not give it: no joint has a script, every stream
         * ends. */
        memset(p->slot, 0, p->span);
    }
    p->busy = 0u;
    gNdsAnimLandings--;
    if ((p->generation == gNdsTaskmanHeapGeneration) &&
        (sNdsAnimCacheArenaUsed ==
         (u32)(p->slot - sNdsAnimCacheArena) + p->span))
    {
        /* Nothing was placed after it: the spare sector bytes go back. */
        sNdsAnimCacheArenaUsed =
            (u32)(p->slot - sNdsAnimCacheArena) + p->head + p->size;
        gNdsAnimCacheArenaUsedBytes = sNdsAnimCacheArenaUsed;
    }
}

/* Every landing that has bytes in [lo, hi) is waited for as a whole. */
static void ndsAnimLandingsFinish(const u8 *lo, const u8 *hi)
{
    u32 i;

    for (i = 0u; i < NDS_ANIM_LANDINGS; i++)
    {
        NDSAnimPrefetch *p = &sNdsAnimLandings[i];

        if ((p->busy != 0u) && (p->slot < hi) && (lo < p->slot + p->span))
        {
            ndsAnimLandingWait(p, p->span);
        }
    }
}

/* The clip's bytes below `end` have landed when this returns. */
void ndsAnimClipLandTo(const void *end)
{
    const u8 *at = end;
    u32 i;

    for (i = 0u; i < NDS_ANIM_LANDINGS; i++)
    {
        NDSAnimPrefetch *p = &sNdsAnimLandings[i];

        if ((p->busy != 0u) && (at > p->slot) && (at <= p->slot + p->span) &&
            ((u32)(at - p->slot) > (p->busy & ~31u)))
        {
            ndsAnimLandingWait(p, (u32)(at - p->slot));
        }
    }
}

/* Where the clip at `clip` ends if it is still landing, else NULL. */
const void *ndsAnimClipLandingEnd(const void *clip)
{
    u32 i;

    for (i = 0u; (gNdsAnimLandings != 0u) && (i < NDS_ANIM_LANDINGS); i++)
    {
        const NDSAnimPrefetch *p = &sNdsAnimLandings[i];

        if ((p->busy != 0u) && (clip == (const void *)(p->slot + p->head)))
        {
            return p->slot + p->head + p->size;
        }
    }
    return NULL;
}

/* Send for the clip's sectors, to `slot`, and enter the clip as if it were
 * there. NULL: nothing was sent. */
static const NDSAnimCacheEntry *
ndsAnimLandingEntry(u32 asset_id, u8 *slot, const NDSFtAnimStreamSpan *clip)
{
    NDSAnimPrefetch *p = &sNdsAnimLandings[sNdsAnimLandingNext];

    if ((clip->head & 15u) != 0u)
    {
        /* It would have to be moved. */
        return NULL;
    }
    if (p->busy != 0u)
    {
        /* The oldest; the ARM7 reads them in turn. */
        ndsAnimLandingWait(p, p->span);
    }
    p->sent = (u32)tickGetCount();
    if (ndsAudioStorageReadLanding(&p->request, clip->sector, slot,
                                   clip->span) == 0)
    {
        return NULL;
    }
    ndsRelocAssetNoteFighterStreamRead(clip->size);
    sNdsAnimLandingNext = (sNdsAnimLandingNext + 1u) % NDS_ANIM_LANDINGS;
    p->slot = slot;
    p->asset_id = asset_id;
    p->head = (u16)clip->head;
    p->size = clip->size;
    p->span = clip->span;
    p->generation = gNdsTaskmanHeapGeneration;
    p->busy = 1u;
    gNdsAnimLandings++;
    return ndsAnimCacheAddStreamEntry(asset_id, slot + clip->head, clip->size,
                                      clip->image);
}
__attribute__((used)) volatile u32 gNdsAnimPrefetchIssued;
__attribute__((used)) volatile u32 gNdsAnimPrefetchLanded;
__attribute__((used)) volatile u32 gNdsAnimPrefetchWaits;
__attribute__((used)) volatile u32 gNdsAnimPrefetchRetired;
__attribute__((used)) volatile u32 gNdsAnimPrefetchRefused;
/* Refusals by cause: [0] no stream span, [1] no raw ring, [2] ring slot,
 * [3] storage request. */
__attribute__((used)) volatile u32 gNdsAnimPrefetchRefusedWhy[4];

/* Spin until the ARM7 has finished with this request (landed or failed). */
static s32 ndsAnimPrefetchWait(NDSAnimPrefetch *p)
{
    s32 r;

    while ((r = ndsAudioStorageReadAsyncPoll(&p->request)) == 0)
    {
    }
    return r;
}

/* Every in-flight read whose slot meets [lo, hi) finishes and is discarded:
 * those bytes are about to belong to someone else. */
static void ndsAnimPrefetchRetire(const u8 *lo, const u8 *hi)
{
    u32 i;

    for (i = 0u; i < NDS_ANIM_PREFETCH_SLOTS; i++)
    {
        NDSAnimPrefetch *p = &sNdsAnimPrefetchSlots[i];

        if ((p->busy != 0u) && (p->slot < hi) && (lo < p->slot + p->span))
        {
            (void)ndsAnimPrefetchWait(p);
            p->busy = 0u;
            NDS_DIAG(gNdsAnimPrefetchRetired++);
        }
    }
    if (gNdsAnimLandings != 0u)
    {
        ndsAnimLandingsFinish(lo, hi);
    }
}

NDS_COLD void ndsAnimPrefetchDrain(void)
{
    u32 i;

    for (i = 0u; i < NDS_ANIM_LANDINGS; i++)
    {
        if (sNdsAnimLandings[i].busy != 0u)
        {
            ndsAnimLandingWait(&sNdsAnimLandings[i],
                               sNdsAnimLandings[i].span);
        }
    }

    for (i = 0u; i < NDS_ANIM_PREFETCH_SLOTS; i++)
    {
        NDSAnimPrefetch *p = &sNdsAnimPrefetchSlots[i];

        if (p->busy != 0u)
        {
            (void)ndsAnimPrefetchWait(p);
            p->busy = 0u;
            NDS_DIAG(gNdsAnimPrefetchRetired++);
        }
    }
}

/* Land every finished read as a cache entry; a read of `wanted` still in
 * flight is waited for (the fetch needs it now). */
static void ndsAnimPrefetchPoll(u32 wanted)
{
    u32 i;

    for (i = 0u; (gNdsAnimLandings != 0u) && (i < NDS_ANIM_LANDINGS); i++)
    {
        /* Nobody may be waiting for the end of one. */
        if (sNdsAnimLandings[i].busy != 0u)
        {
            ndsAnimLandingWait(&sNdsAnimLandings[i], 0u);
        }
    }
    for (i = 0u; i < NDS_ANIM_PREFETCH_SLOTS; i++)
    {
        NDSAnimPrefetch *p = &sNdsAnimPrefetchSlots[i];
        u8 *clip;
        u32 image;
        s32 r;

        if (p->busy == 0u)
        {
            continue;
        }
        r = ndsAudioStorageReadAsyncPoll(&p->request);
        if ((r == 0) && (p->asset_id == wanted))
        {
            r = ndsAnimPrefetchWait(p);
            NDS_DIAG(gNdsAnimPrefetchWaits++);
        }
        if (r == 0)
        {
            continue;
        }
        p->busy = 0u;
        if ((r < 0) || (p->generation != gNdsTaskmanHeapGeneration) ||
            (ndsAnimCacheArenaStillOwned() == FALSE) ||
            (p->slot < sNdsAnimCacheArena) ||
            ((p->slot + p->span) >
             (sNdsAnimCacheArena + sNdsAnimCacheArenaBytes)) ||
            (ndsAnimCacheFind(p->asset_id) != NULL))
        {
            NDS_DIAG(gNdsAnimPrefetchRetired++);
            continue;
        }
        image = p->image;
        clip = ndsAnimClipInSectors(p->slot, p->head, p->size, &image);
        if (sNdsAnimCacheArenaUsed ==
            (u32)(p->slot - sNdsAnimCacheArena) + p->span)
        {
            /* Nothing was placed after it: the spare sector bytes go back. */
            sNdsAnimCacheArenaUsed =
                (u32)(clip - sNdsAnimCacheArena) + p->size;
            gNdsAnimCacheArenaUsedBytes = sNdsAnimCacheArenaUsed;
        }
        ndsAnimCacheAddStreamEntry(p->asset_id, clip, p->size, image)
            ->prefetched = 1u;
        NDS_DIAG(gNdsAnimPrefetchLanded++);
    }
}

/* Installed clips whose successors the idle time has not read yet. */
#define NDS_ANIM_PREFETCH_QUEUE 8u
static u16 sNdsAnimPrefetchQueue[NDS_ANIM_PREFETCH_QUEUE];
static u32 sNdsAnimPrefetchQueueCount;
/* Idle-time budget: stop this many ticks before the presentation VBlank
 * (the longest step -- a ring allocation or an 11.5 KB landing -- is well
 * under it), and start a read only with time left for it to land: one left
 * in flight at the frame's end queues the next frame's first blocking read
 * behind it on the ARM7. */
#define NDS_ANIM_PREFETCH_IDLE_MARGIN 40000u
#define NDS_ANIM_PREFETCH_ISSUE_MARGIN 90000u
__attribute__((used)) volatile u32 gNdsAnimPrefetchIdleCalls;
__attribute__((used)) volatile u32 gNdsAnimPrefetchIdleStops;
u32 ndsPlatformTicksToPresentVBlank(void);

/* LEARNED SUCCESSORS (2026-10-13). The measured table names the cast's
 * clips only; a P4 content's (and Kirby's powers', ids past the cast's) never
 * had a successor, so every one of their misses blocked: four Meta Knights
 * read storage on 240 of 413 fetches, over 95 clip ids. Per fighter (its
 * figatree heap), the clip fetched after each clip, direct-mapped by id; a
 * clip the measured table lacks prefetches the one that followed it last
 * time. A wrong guess costs ring bytes and an ARM7 read, never a different
 * frame -- a clip's bytes are the pack's wherever they come from. */
#define NDS_ANIM_LEARN_WAYS 256u
#define NDS_ANIM_LEARN_FIGHTERS 4u
static u16 sNdsAnimLearnKey[NDS_ANIM_LEARN_WAYS];
static u16 sNdsAnimLearnNext[NDS_ANIM_LEARN_WAYS];
static const void *sNdsAnimLearnHeap[NDS_ANIM_LEARN_FIGHTERS];
static u16 sNdsAnimLearnLast[NDS_ANIM_LEARN_FIGHTERS];
static u32 sNdsAnimLearnVictim;
__attribute__((used)) volatile u32 gNdsAnimLearnIssued;

static void ndsAnimLearnNote(const void *heap, u32 asset_id)
{
    u32 f;

    if (asset_id > 0xffffu)
    {
        return;
    }
    for (f = 0u; f < NDS_ANIM_LEARN_FIGHTERS; f++)
    {
        if (sNdsAnimLearnHeap[f] == heap)
        {
            break;
        }
    }
    if (f == NDS_ANIM_LEARN_FIGHTERS)
    {
        f = sNdsAnimLearnVictim;
        sNdsAnimLearnVictim = (f + 1u) % NDS_ANIM_LEARN_FIGHTERS;
        sNdsAnimLearnHeap[f] = heap;
        sNdsAnimLearnLast[f] = 0u;
    }
    if ((sNdsAnimLearnLast[f] != 0u) &&
        ((u32)sNdsAnimLearnLast[f] != asset_id))
    {
        const u32 way = (u32)sNdsAnimLearnLast[f] &
            (NDS_ANIM_LEARN_WAYS - 1u);

        sNdsAnimLearnKey[way] = sNdsAnimLearnLast[f];
        sNdsAnimLearnNext[way] = (u16)asset_id;
    }
    sNdsAnimLearnLast[f] = (u16)asset_id;
}

static void ndsAnimPrefetchNote(u32 asset_id)
{
    u32 i;

    if (sNdsAnimCacheArenaElastic == FALSE)
    {
        return;
    }
    for (i = 0u; i < sNdsAnimPrefetchQueueCount; i++)
    {
        if (sNdsAnimPrefetchQueue[i] == asset_id)
        {
            return;
        }
    }
    if (sNdsAnimPrefetchQueueCount == NDS_ANIM_PREFETCH_QUEUE)
    {
        /* The oldest install is the least likely to matter now. */
        memmove(&sNdsAnimPrefetchQueue[0], &sNdsAnimPrefetchQueue[1],
                (NDS_ANIM_PREFETCH_QUEUE - 1u) * sizeof(u16));
        sNdsAnimPrefetchQueueCount--;
    }
    sNdsAnimPrefetchQueue[sNdsAnimPrefetchQueueCount++] = (u16)asset_id;
}

/* The row of `asset_id` in the successor table, or NDS_CLIP_SUCCESSOR_ROWS. */
static u32 ndsAnimPrefetchRow(u32 asset_id)
{
    u32 lo = 0u;
    u32 hi = NDS_CLIP_SUCCESSOR_ROWS;

    while (lo < hi)
    {
        const u32 mid = (lo + hi) >> 1;

        if (sNdsClipSuccessorKey[mid] < asset_id)
        {
            lo = mid + 1u;
        }
        else
        {
            hi = mid;
        }
    }
    return ((lo < NDS_CLIP_SUCCESSOR_ROWS) &&
            (sNdsClipSuccessorKey[lo] == asset_id)) ?
        lo : NDS_CLIP_SUCCESSOR_ROWS;
}

static sb32 ndsAnimPrefetchInFlight(u32 asset_id)
{
    u32 i;

    for (i = 0u; i < NDS_ANIM_PREFETCH_SLOTS; i++)
    {
        if ((sNdsAnimPrefetchSlots[i].busy != 0u) &&
            (sNdsAnimPrefetchSlots[i].asset_id == asset_id))
        {
            return TRUE;
        }
    }
    return FALSE;
}

/* The next clip worth reading: the oldest queued install's first successor
 * that is neither cached nor in flight. Installs with none left leave the
 * queue. 0 = nothing to read. */
static u32 ndsAnimPrefetchNextCandidate(void)
{
    while (sNdsAnimPrefetchQueueCount != 0u)
    {
        const u32 row = ndsAnimPrefetchRow(sNdsAnimPrefetchQueue[0]);
        u32 k;

        if (row != NDS_CLIP_SUCCESSOR_ROWS)
        {
            for (k = 0u; k < 2u; k++)
            {
                const u32 next = sNdsClipSuccessorNext[row][k];

                if ((next != 0u) && (ndsAnimCacheFind(next) == NULL) &&
                    (ndsAnimPrefetchInFlight(next) == FALSE))
                {
                    return next;
                }
            }
        }
        else
        {
            const u32 clip = sNdsAnimPrefetchQueue[0];
            const u32 way = clip & (NDS_ANIM_LEARN_WAYS - 1u);
            const u32 next = sNdsAnimLearnNext[way];

            if (((u32)sNdsAnimLearnKey[way] == clip) && (next != 0u) &&
                (ndsAnimCacheFind(next) == NULL) &&
                (ndsAnimPrefetchInFlight(next) == FALSE))
            {
                NDS_DIAG(gNdsAnimLearnIssued++);
                return next;
            }
        }
        memmove(&sNdsAnimPrefetchQueue[0], &sNdsAnimPrefetchQueue[1],
                (sNdsAnimPrefetchQueueCount - 1u) * sizeof(u16));
        sNdsAnimPrefetchQueueCount--;
    }
    return 0u;
}

/* One asynchronous read of `next` into a free slot. FALSE: nothing issued. */
static sb32 ndsAnimPrefetchIssue(u32 next)
{
    NDSAnimPrefetch *p = NULL;
    NDSFtAnimStreamSpan clip;
    u32 i;
    u8 *slot;

    for (i = 0u; i < NDS_ANIM_PREFETCH_SLOTS; i++)
    {
        if (sNdsAnimPrefetchSlots[i].busy == 0u)
        {
            p = &sNdsAnimPrefetchSlots[i];
            break;
        }
    }
    if (p == NULL)
    {
        return FALSE;
    }
    if (ndsRelocAssetFighterStreamClipSpan(next, &clip) == FALSE)
    {
        NDS_DIAG(gNdsAnimPrefetchRefused++);
        NDS_DIAG(gNdsAnimPrefetchRefusedWhy[0]++);
        return FALSE;
    }
    if ((ndsAnimCacheArenaEnsure() == FALSE) ||
        (sNdsAnimCacheArenaRawOnly == FALSE))
    {
        NDS_DIAG(gNdsAnimPrefetchRefused++);
        NDS_DIAG(gNdsAnimPrefetchRefusedWhy[1]++);
        return FALSE;
    }
    slot = (u8 *)ndsAnimCacheRawRingAllocAligned(clip.span, 32u);
    if (slot == NULL)
    {
        NDS_DIAG(gNdsAnimPrefetchRefused++);
        NDS_DIAG(gNdsAnimPrefetchRefusedWhy[2]++);
        return FALSE;
    }
    if (ndsAudioStorageReadAsync(&p->request, clip.sector, slot, clip.span) ==
        0)
    {
        /* The reserved bytes hold nothing and no entry names them. */
        NDS_DIAG(gNdsAnimPrefetchRefused++);
        NDS_DIAG(gNdsAnimPrefetchRefusedWhy[3]++);
        return FALSE;
    }
    p->slot = slot;
    p->asset_id = next;
    p->head = (u16)clip.head;
    p->image = (u16)clip.image;
    p->size = clip.size;
    p->span = clip.span;
    p->generation = gNdsTaskmanHeapGeneration;
    p->busy = 1u;
    NDS_DIAG(gNdsAnimPrefetchIssued++);
    return TRUE;
}

void ndsAnimPrefetchIdle(void)
{
    /* The clip reads went ahead of a cue's sample: it starts here. */
    s32 cues = ndsAudioFgmIdle();

    if ((cues == FALSE) && (sNdsAnimPrefetchQueueCount == 0u) &&
        (sNdsAnimPrefetchSlots[0].busy == 0u) &&
        (sNdsAnimPrefetchSlots[1].busy == 0u))
    {
        return;
    }
    NDS_DIAG(gNdsAnimPrefetchIdleCalls++);
    for (;;)
    {
        u32 next;
        sb32 busy;
        u32 i;

        if (ndsPlatformTicksToPresentVBlank() < NDS_ANIM_PREFETCH_IDLE_MARGIN)
        {
            NDS_DIAG(gNdsAnimPrefetchIdleStops++);
            return;
        }
        cues = ndsAudioFgmIdle();
        ndsAnimPrefetchPoll(0u);
        next = (ndsPlatformTicksToPresentVBlank() >=
                NDS_ANIM_PREFETCH_ISSUE_MARGIN) ?
            ndsAnimPrefetchNextCandidate() : 0u;
        if ((next != 0u) && (ndsAnimPrefetchIssue(next) != FALSE))
        {
            continue;
        }
        busy = FALSE;
        for (i = 0u; i < NDS_ANIM_PREFETCH_SLOTS; i++)
        {
            busy |= (sNdsAnimPrefetchSlots[i].busy != 0u) ? TRUE : FALSE;
        }
        if ((busy == FALSE) && (next == 0u))
        {
            const u32 at = (u32)tickGetCount();

            if (cues == FALSE)
            {
                return;
            }
            /* Only a sample is waited for: the bus is the ARM7's meanwhile. */
            while (((u32)tickGetCount() - at) < 32u)
            {
            }
        }
        if ((busy == FALSE) && (next != 0u))
        {
            /* Refused with every slot free: drop that install's turn. */
            if (sNdsAnimPrefetchQueueCount != 0u)
            {
                memmove(&sNdsAnimPrefetchQueue[0], &sNdsAnimPrefetchQueue[1],
                        (sNdsAnimPrefetchQueueCount - 1u) * sizeof(u16));
                sNdsAnimPrefetchQueueCount--;
            }
        }
    }
}


volatile u32 gNdsAnimWarmLoaded;
volatile u32 gNdsAnimWarmBytes;
volatile u32 gNdsAnimWarmFailed;
static u32 sNdsAnimWarmCursor;

/* R2-04's warm list was measured on the historical Mario/Fox gate. Once P2-3
 * admitted four distinct fighter kinds, blindly loading that same list became
 * actively harmful: an argmax Samus/Fox/Captain/Donkey match spent scarce raw
 * cache bytes on Mario clips that cannot execute, then rejected live Samus /
 * Captain / Donkey clips and fell back to NitroFS during gameplay.
 *
 * This is only a preload filter. It does not alter BattleShip's motion tables,
 * asset identity, force-load semantics, or the cache miss path. Unknown setup
 * state keeps the historical behaviour; once the battle roster is settled, a
 * Mario/Fox warm asset is useful only if that source fighter is actually in the
 * match. P2-3 fighters are still admitted on demand through the exact generic
 * loader until they earn their own measured warm set. */
static sb32 ndsAnimWarmAssetMatchesRoster(u32 asset_id)
{
    s32 i;
    u32 wanted_kind;
    u32 seen = 0u;
    u32 distinct = 0u;
    sb32 wanted_present = FALSE;

    if (gSCManagerBattleState == NULL)
    {
        return TRUE;
    }
    if ((asset_id >= NDS_RELOC_ASSET_MARIO_ANIM_WAIT) &&
        (asset_id <= NDS_RELOC_ASSET_MARIO_ANIM_FIRE_FLOWER_AIR))
    {
        wanted_kind = (u32)nFTKindMario;
    }
    else if ((asset_id >= NDS_RELOC_ASSET_FOX_ANIM_FIRST) &&
             (asset_id <= NDS_RELOC_ASSET_FOX_ANIM_LAST))
    {
        wanted_kind = (u32)nFTKindFox;
    }
    else
    {
        return TRUE;
    }

    for (i = 0; i < (s32)GMCOMMON_PLAYERS_MAX; i++)
    {
        u32 fkind;

        if (gSCManagerBattleState->players[i].pkind == nFTPlayerKindNot)
        {
            continue;
        }
        fkind = (u32)gSCManagerBattleState->players[i].fkind;
        if (fkind <= (u32)nFTKindPlayableEnd)
        {
            u32 mask = 1u << fkind;

            if ((seen & mask) == 0u)
            {
                seen |= mask;
                distinct++;
            }
        }
        if (fkind == wanted_kind)
        {
            wanted_present = TRUE;
        }
    }
    /* The historical list is a measured two-kind optimization, not a gameplay
     * requirement. At three or more distinct kinds it displaces the active
     * roster's own clips and turns future action changes into cartridge I/O.
     * Leave the whole raw cache demand-driven on that topology. */
    if (distinct > 2u)
    {
        return FALSE;
    }
    return wanted_present;
}

/* R2-06 E13. Move ndsRelocNormalizeFighterAObj16File off the gameplay frame.
 *
 * WHY THIS ONE. Cycle 107 attributed the load frame exactly
 * (cpu_census.py --split-by-symbol ndsRelocFinalizeLoadedFile, 74 load frames
 * against 326 control, premium 650,610 cycles/frame): the reloc + copy family is
 * 23.6% of it and ndsRelocFinalizeLoadedFile alone is 10.0%, of which the AObj16
 * pass is the bulk -- 10,236,800 ticks a match against a 63,115,584 SINT
 * excursion, i.e. 16.2%, or ~29,000 per force-load frame. R2-06 E11's standing
 * rule is that a load-frame saving cannot be banked by making the work faster,
 * only by moving it off the frame, which is what cycle 105's arena fix did for
 * the cartridge read. This does it for the transform.
 *
 * WHY IT IS SOUND, and the two facts that make it so:
 *
 *   1. The transform is position-INDEPENDENT. The swap loop runs from
 *      `table_bytes` to the end, and the normalize walks each script; neither
 *      touches the pointer table, and every quantity either derives from is an
 *      OFFSET (`value - base`). Running it at warm time against the arena base
 *      therefore produces byte-identical script bytes to running it at load time
 *      against the caller's heap.
 *   2. Nothing runs between. ndsRelocFinalizeLoadedFile's order is internal
 *      fixups, then AObj16, then attributes/weapon/sprites/external -- so the
 *      only pass that can change the input is the internal fixup, and that is
 *      what this reproduces.
 *
 * The internal fixups have to run first because the AObj16 pass reads the table
 * as ABSOLUTE pointers, which only exist once they are written. They are an
 * intrusive linked list threaded through the slots themselves -- each raw word
 * is (next_slot_index << 16 | target_word_index) -- so applying them CONSUMES
 * the list. This therefore records every (offset, raw word) pair while walking
 * the list, applies, transforms, and writes the raw words back. The restore is
 * exact by construction and independent of where the slots sit, which is
 * deliberately stronger than restoring a table region and assuming no slot lives
 * past it.
 *
 * Every failure declines the asset with `aobj16_ready` 0 and leaves the payload
 * as it was, so a decline is a performance outcome and never a correctness one --
 * the load path then runs the pass exactly as it does today.
 *
 * Sized by measurement, not by fear: the first arm ran a 512-slot scratch and
 * gNdsAObj16PrebakeSlotsMax read 21 over the whole match, so 64 keeps a 3x
 * margin and hands 3,584 bytes back to a heap whose free-min sits 9,368 above
 * the anim cache's own KEEP_FREE reserve. A longer list declines the asset. */
#define NDS_AOBJ16_PREBAKE_SLOTS_MAX 64u

typedef struct NDSAObj16PrebakeSlot {
    u32 offset;
    u32 word;
} NDSAObj16PrebakeSlot;

static NDSAObj16PrebakeSlot
    sNdsAObj16PrebakeSlots[NDS_AOBJ16_PREBAKE_SLOTS_MAX];

volatile u32 gNdsAObj16PrebakeReady;
volatile u32 gNdsAObj16PrebakeSlotsMax;
volatile u32 gNdsAObj16PrebakeDeclineKind;
volatile u32 gNdsAObj16PrebakeDeclineList;
volatile u32 gNdsAObj16PrebakeDeclineFixup;
volatile u32 gNdsAObj16PrebakeDeclineFormat;
volatile u32 gNdsAObj16PrebakeSkips;

static void ndsAObj16PrebakeRestore(void *payload, u32 count)
{
    u32 i;

    for (i = 0u; i < count; i++)
    {
        ndsRelocWriteNative32((u8 *)payload + sNdsAObj16PrebakeSlots[i].offset,
                              sNdsAObj16PrebakeSlots[i].word);
    }
}

static sb32 ndsAnimPrebakeAObj16(u32 asset_id, void *payload, u32 size,
                                   const NDSRelocAssetHeader *header)
{
    NDSRelocLoadedFile view;
    u32 count = 0u;
    u32 guard;
    u16 slot_index;

    if ((payload == NULL) || (size == 0u) || (header == NULL) ||
        (ndsRelocIsFighterAObj16Asset(asset_id) == FALSE))
    {
        NDS_DIAG(gNdsAObj16PrebakeDeclineKind++);
        return FALSE;
    }

    slot_index = header->reloc_intern_offset;
    guard = (size / sizeof(u32)) + 1u;
    while (slot_index != 0xffffu)
    {
        u32 offset = (u32)slot_index * sizeof(u32);

        if ((guard == 0u) || ((offset + sizeof(u32)) > size) ||
            (count >= NDS_AOBJ16_PREBAKE_SLOTS_MAX))
        {
            NDS_DIAG(gNdsAObj16PrebakeDeclineList++);
            return FALSE;
        }
        guard--;
        sNdsAObj16PrebakeSlots[count].offset = offset;
        sNdsAObj16PrebakeSlots[count].word =
            (u32)ndsRelocReadNative32((u8 *)payload + offset);
        slot_index = (u16)(sNdsAObj16PrebakeSlots[count].word >> 16);
        count++;
    }
    if (count > gNdsAObj16PrebakeSlotsMax)
    {
        gNdsAObj16PrebakeSlotsMax = count;
    }

    memset(&view, 0, sizeof(view));
    view.asset_id = asset_id;
    view.data = payload;
    view.data_size = size;
    view.reloc_intern_offset = header->reloc_intern_offset;
    view.reloc_extern_offset = header->reloc_extern_offset;

    if (ndsRelocApplyInternalPointerFixups(&view) == FALSE)
    {
        ndsAObj16PrebakeRestore(payload, count);
        NDS_DIAG(gNdsAObj16PrebakeDeclineFixup++);
        return FALSE;
    }
    if (ndsRelocNormalizeFighterAObj16File(&view) == FALSE)
    {
        ndsAObj16PrebakeRestore(payload, count);
        NDS_DIAG(gNdsAObj16PrebakeDeclineFormat++);
        return FALSE;
    }

    ndsAObj16PrebakeRestore(payload, count);
    NDS_DIAG(gNdsAObj16PrebakeReady++);
    return TRUE;
}

/* R2-04 E4. Task 75's absorption proper: make the match's animation streams
 * resident so no gameplay frame pays a NitroFS walk and a cartridge read for a
 * move.
 *
 * Deliberately does NOT go through ndsRelocRegisterLoadedFile. Registering 41
 * assets that all live at one scratch address would consume half of
 * NDS_RELOC_LOADED_FILE_CAPACITY (96) and leave every entry pointing at storage
 * this function owns. Instead each asset gets its own buffer and the word swap is
 * done here: ndsRelocApplyWordByteSwap is a plain big-endian-to-native pass over
 * data_size, and its only side effects are counters for the N64 logo and the
 * opening-room assets, neither of which a fighter animation can be. The cached
 * image is therefore identical to the one the miss path snapshots.
 *
 * Every failure degrades to the on-demand load. */
NDS_COLD static void ndsAnimWarmLoadOne(u32 asset_id)
{
    NDSRelocAssetHeader header;
    size_t alloc_size;
    size_t loaded_size = 0u;
    void *payload;
    u32 words;
    u32 w;
    u32 stream_size = 0u;
    sb32 stream_ready = FALSE;

    if (ndsAnimCacheFind(asset_id) != NULL)
    {
        return;
    }
    /* Already resident in the pack. Warming it into the raw cache would spend a
     * NitroFS open and a second copy of bytes the acquisition path stopped
     * reading the moment the pack answered for this id. */
    if (ndsBattlePackFindFigatree(asset_id) != NULL)
    {
        return;
    }
    if (ndsAnimCacheArenaExhausted() != FALSE)
    {
        gNdsAnimWarmFailed++;
        return;
    }
    alloc_size = ndsAnimCachePayloadBytes(asset_id, &stream_ready, &stream_size);
    if ((alloc_size == 0u) ||
        (sNdsAnimCacheCount >= NDS_ANIM_CACHE_ENTRIES))
    {
        gNdsAnimWarmFailed++;
        return;
    }
    payload = ndsAnimCacheArenaAlloc((u32)alloc_size);
    if (payload == NULL)
    {
        ndsAnimNoteRejected(asset_id, (u32)alloc_size);
        gNdsAnimWarmFailed++;
        return;
    }
    if (stream_ready != FALSE)
    {
        if (ndsRelocAssetLoadFighterStreamClip(asset_id, payload,
                                                &stream_size) == FALSE)
        {
            ndsAnimCacheArenaRelease(payload, (u32)alloc_size);
            gNdsAnimWarmFailed++;
            return;
        }
        memset(&header, 0, sizeof(header));
        header.file_id = asset_id;
        header.data_size = stream_size;
        header.reloc_intern_offset = 0xffffu;
        header.reloc_extern_offset = 0xffffu;
        loaded_size = stream_size;
    }
    else if (ndsRelocAssetLoadIntoZeroedHeap(asset_id, payload,
                                             NDS_RELOC_ALIGN_BYTES,
                                             &loaded_size, &header) == FALSE)
    {
        /* Used to return here having already taken the buffer, so a failed warm
         * load permanently consumed arena for nothing. */
        ndsAnimCacheArenaRelease(payload, (u32)alloc_size);
        gNdsAnimWarmFailed++;
        return;
    }
    if (stream_ready == FALSE)
    {
        /* K0 line 3 again: the warm loader swaps the same payload the miss path
         * would. It normally runs before GO, which is exactly why it is marked --
         * a warm step that slipped past GO would otherwise be invisible. */
        NDS_K0_MARK(gNdsK0AfterGoByteSwaps, asset_id);
        words = (u32)(loaded_size / sizeof(u32));
        for (w = 0u; w < words; w++)
        {
            void *word = (u8 *)payload + (w * sizeof(u32));

            ndsRelocWriteNative32(word, ndsRelocReadBe32(word));
        }
    }
    {
        NDSAnimCacheEntry *entry = &sNdsAnimCache[sNdsAnimCacheCount++];

        entry->asset_id = asset_id;
        entry->referenced = 0u;
        entry->prefetched = 0u;
        ndsAnimCacheIndexInsert(asset_id, sNdsAnimCacheCount - 1u);
        entry->size = (u32)loaded_size;
        entry->payload = payload;
        ndsAnimCacheSetExtent(sNdsAnimCacheCount - 1u);
        entry->header = header;
        if (stream_ready != FALSE)
        {
            entry->aobj16_ready = NDS_ANIM_CACHE_READY_STREAM;
        }
        else
        {
            /* AFTER the word swap above and BEFORE anyone can copy this out: the
             * transform's input is the swapped, pre-fixup image, which is exactly
             * what the miss path snapshots too. */
            entry->aobj16_ready =
                (ndsAnimPrebakeAObj16(asset_id, payload, (u32)loaded_size,
                                        &header) != FALSE) ?
                    NDS_ANIM_CACHE_READY_PREBAKE :
                    NDS_ANIM_CACHE_READY_RAW;
        }
    }
    gNdsAnimWarmLoaded++;
    gNdsAnimWarmBytes += (u32)loaded_size;
    gNdsAnimCacheBytes += (u32)loaded_size;
}

/* Scene-setup form of the match warmer.  The CSS creates every demo fighter in
 * submotion 0 before applying the selected pose; Luigi/Donkey's submotion-0
 * clips are ordinary reloc animations and were the two remaining live-BGM
 * NitroFS reads after native-owner images moved to setup.  Reuse the battle
 * cache rather than inventing a CSS cache: a later force load then follows the
 * exact cache-hit path already verified for gameplay. */
NDS_COLD s32 ndsAnimCachePreloadFighterFile(const void *file_id)
{
    u32 token;
    u32 asset_id;

    if (file_id == NULL)
    {
        return FALSE;
    }
    token = ndsRelocFileID(file_id);
    asset_id = ndsRelocAssetIDForToken(token);
    if ((asset_id == NDS_RELOC_ASSET_INVALID) ||
        (ndsRelocIsFighterAnimID(asset_id) == FALSE))
    {
        return FALSE;
    }

    ndsAnimCacheValidateGeneration();
    if ((ndsBattlePackFindFigatree(asset_id) != NULL) ||
        (ndsAnimCacheFind(asset_id) != NULL))
    {
        return TRUE;
    }
    if (ndsAnimCacheArenaEnsureSetup() == FALSE)
    {
        return FALSE;
    }
    ndsAnimWarmLoadOne(asset_id);
    return ((ndsBattlePackFindFigatree(asset_id) != NULL) ||
            (ndsAnimCacheFind(asset_id) != NULL)) ? TRUE : FALSE;
}

/* R2-04 E5. Arms the warm walk; it does not load anything itself.
 *
 * Historical E4 loaded all 41 in one call AFTER BGM was live and Boundary
 * refused the build on the ADPCM smoke: SeamMissCount 0 -> 1, ErrorStopCount
 * 0 -> 1, OverrunCount 0 -> 1, gNdsAudioBgmPlaying 1 -> 0 with StopCalls still
 * 0. That is why the loader remains chunked. Battle startup now arms this walk
 * and drains those chunks BEFORE mpCollisionSetPlayBGM, so the old audio budget
 * no longer limits total startup work and the visible countdown inherits no
 * warm-load I/O. */
NDS_COLD void ndsAnimCachePreloadMatch(void)
{
    memset(sNdsAnimStoredThisMatch, 0, sizeof(sNdsAnimStoredThisMatch));
#if NDS_TICK_HUD
    {
        u32 i;

        for (i = 0u; i < NDS_ANIM_STORED_BITS; i++)
        {
            gNdsAnimUseBits[i] = 0u;
        }
    }
#endif
    sNdsAnimCacheSetupGeneration = gNdsTaskmanHeapGeneration;
    /* Arm the walk AND settle ownership first. This is the second-entry seam:
     * Sudden Death and the rematch both call it after the heap has been rewound
     * under a cache still holding last match's entries, and it previously only
     * touched the cursor -- so the stale entries survived into the new match and
     * the first find could hand back a pointer into reused memory. */
    ndsAnimCacheValidateGeneration();
    sNdsAnimWarmCursor = 0u;
    /* And re-arm the pack. The generation test above already dropped it if the
     * heap moved; this covers the case where it did NOT -- a re-entry that
     * reuses the same generation must still not be left with a FAILED state
     * from the previous match's attempt. Re-arming a DONE pack would re-stream
     * 287,904 bytes for nothing, so only a failed load is retried. */
    ndsBattlePackResidencyRearm();
}

/* R2-04 E5. One bounded preload step. This used to run once per countdown scene
 * update; battle startup now drains it before BGM/countdown begins so neither
 * the visible countdown nor live audio carries cartridge I/O.
 *
 * SLICE 46: that stopped being true once the list grew to 85. Measured on the
 * c123 gate arm, `gNdsAnimWarmLoaded` is **83 of 85** at the end of a whole
 * match -- the walk never finishes -- and the match takes 32 anim-cache MISSES
 * inside the sample window. They are not cheap and they are not spread: the
 * miss-only symbols `strncasecmp` and `ndsRelocApplyWordByteSwap` sit on 22 of
 * the 80 costliest frames, and capping `SINT` on just the 32 highest-`SINT`
 * frames is worth **-32,512 WORK-H P95**.
 *
 * So step several per call. Four remains the ordinary bounded chunk; the new
 * pre-BGM barrier simply calls this helper repeatedly until the measured list is
 * resident. The bound is retained for fail-open/background callers and to keep
 * each NitroFS burst small, not because battle startup is racing live audio.
 *
 * (The step was a `.data` route word, gNdsAnimWarmStep, until 2026-10-06.) */
#define NDS_ANIM_WARM_STEP 4u

volatile u32 gNdsAnimPreloadBarrierRuns;
volatile u32 gNdsAnimPreloadBarrierSteps;
volatile u32 gNdsAnimPreloadBarrierCompleteCount;
volatile u32 gNdsAnimPreloadBarrierIncompleteCount;

static sb32 ndsAnimCachePreloadComplete(void)
{
    if (sNdsAnimWarmCursor <
        (sizeof(sNdsAnimWarmList) / sizeof(sNdsAnimWarmList[0])))
    {
        return FALSE;
    }
    if ((sNdsBattlePackLoadState != NDS_BATTLEPACK_LOAD_DONE) &&
        (sNdsBattlePackLoadState != NDS_BATTLEPACK_LOAD_FAILED))
    {
        return FALSE;
    }
    return TRUE;
}

void ndsAnimCachePreloadStep(void)
{
    /* Every tick of a match comes here, and after the barrier there is nothing
     * left to do. */
    if ((sNdsAnimCacheSetupGeneration == gNdsTaskmanHeapGeneration) &&
        (ndsAnimCachePreloadComplete() != FALSE))
    {
        return;
    }
    /* Cycle 85 SWRM. The one asset load inside SRC, and therefore the honest
     * load signal the owner's loading-state exclusion actually wants -- the
     * banked rule thresholds on SRC itself, which is circular for SRC (board,
     * cycle 81). The guard is inverted rather than early-returning so the
     * bracket has a single exit and the exhausted-cursor frames, which are most
     * of the match, are still charged their validate-and-compare cost. */
#if NDS_TICK_HUD
    u32 warm_start = cpuGetTiming();
#endif

    {
        u32 step = NDS_ANIM_WARM_STEP;
        u32 i;

        ndsAnimCacheValidateGeneration();
        /* The pack first, and ALONE while it is streaming. Two reasons: the
         * arena is a bump allocator, so the blob must own the low bytes before
         * any warm payload takes them; and a recovery/background caller should
         * still perform only one bounded I/O class per step. `step = 0` for a
         * 16 KB pack chunk. */
        if (ndsBattlePackResidencyStep() != FALSE)
        {
            step = 0u;
        }
        for (i = 0u; i < step; i++)
        {
            if (sNdsAnimWarmCursor >= (sizeof(sNdsAnimWarmList) /
                                           sizeof(sNdsAnimWarmList[0])))
            {
                break;
            }
            {
                u32 asset_id =
                    sNdsAnimWarmList[sNdsAnimWarmCursor++];

                if (ndsAnimWarmAssetMatchesRoster(asset_id) != FALSE)
                {
                    ndsAnimWarmLoadOne(asset_id);
                }
            }
        }
    }
#if NDS_TICK_HUD
    gNdsTickHudSrcAnimWarmTicks += cpuGetTiming() - warm_start;
#endif
}

/* Battle startup owns a loading barrier now. Do not turn this into one giant
 * read: PreloadStep's bounded chunks are also the failure containment boundary.
 * 256 iterations covers the 106-entry warm list even with WarmStep clamped to 1
 * plus the 18-chunk BattlePack stream, with large margin. If a future change
 * breaks that invariant, fail open into the old on-demand path rather than hang
 * before the match. */
NDS_COLD s32 ndsAnimCachePreloadFinish(void)
{
    u32 steps = 0u;

    NDS_DIAG(gNdsAnimPreloadBarrierRuns++);
    while ((ndsAnimCachePreloadComplete() == FALSE) && (steps < 256u))
    {
        ndsAnimCachePreloadStep();
        steps++;
    }
    NDS_DIAG(gNdsAnimPreloadBarrierSteps += steps);
    if (ndsAnimCachePreloadComplete() == FALSE)
    {
        NDS_DIAG(gNdsAnimPreloadBarrierIncompleteCount++);
        return FALSE;
    }
    NDS_DIAG(gNdsAnimPreloadBarrierCompleteCount++);
    return TRUE;
}
