/* Relocation asset loading, the force loads: fighter AObj16 force files and their
 * authoritative records, the status buffer files, the compact IFCommonGameStatus
 * load, lbRelocLoadFilesExtern and file data. A slice of reloc_backend.c. */

NDS_COLD void ndsRelocFinishSceneSetup(void)
{
    if ((gNdsSceneManagerCurrIsBattle != 0u) &&
        (sNdsAnimCacheSetupGeneration != gNdsTaskmanHeapGeneration))
    {
        /* A versus match has said so where its music starts. The clips
         * themselves come behind the last large allocations, in every battle
         * scene (ndsHostBattlePrepare). */
        ndsAnimCachePreloadMatch();
    }
}

/* What a motion begins with: where each joint's script lies. A fighter has
 * fewer joints than this has words. */
#define NDS_RELOC_MOTION_TABLE_BYTES 256u

/* `asset_id` is a fighter's clip (ndsRelocIsFighterAnimID) and `heap` is not
 * NULL: the callers ask first. NULL: no motion, and `heap` holds one in which
 * no joint has a script, so the fighter keeps the pose he has. */
static void *ndsRelocForceLoadFighterAObj16File(u32 token, u32 asset_id,
                                                void *heap)
{
    NDSRelocAssetHeader header;
    NDSRelocLoadedFile *loaded;
    size_t asset_size;
    u32 stream_size = 0u;
    void *packed;

    /* Slice 1 phase 7's denominator. Without it every K0 row could read zero
     * because nobody asked, which is indistinguishable from a deletion. */
    NDS_K0_MARK(gNdsK0AfterGoAcquisitions, asset_id);
    /* The install that follows this fetch replaces the fighter's binding; its
     * old clip is not read in between, so it needs no rescue. */
    ndsAnimPinsDropHeap(heap);

    /* Settle arena ownership BEFORE the pack lookup, not only before the raw
     * cache find further down. The pack's bytes live in that arena, and the
     * pack is consulted ahead of every other guard in this function -- so a
     * scene rewind that had not yet been noticed would otherwise return a
     * figatree pointing into memory the new scene already owns. Invalidating at
     * the seam where the invariant breaks, rather than at each reader, is the
     * shape the gMPCollisionGeometry fix settled on. */
    ndsAnimCacheValidateGeneration();
    /* The resident battlepack is still the measured Mario/Fox P2-2 feature.
     * P2-3 fighters use the same generic force-loader/cache semantics but are
     * not counted as misses against a pack that cannot contain them. */
    packed = (ndsRelocIsMarioFoxAnimID(asset_id) != FALSE) ?
        ndsBattlePackFindFigatree(asset_id) : NULL;

    /* SLICE 1 PHASE 5 -- the acquisition path, deleted.
     *
     * Everything below this block exists to reconstruct an N64 loaded-file
     * image at `heap` on every action change. For a resident clip none of it
     * is needed: the bytes are already in the parser's own format, at a fixed
     * address. Pristine BattleShip still hardcodes `figatree_heap`; the
     * import/compat seam records this function's return and substitutes it when
     * lbCommonAddFighterPartsFigatree receives that heap pointer.
     *
     * The three status writes stay. They are a table store each, they are what
     * `lbRelocGetStatusBufferFile` answers from, and pointing them at the pack
     * keeps every existing reader correct. What goes is the memcpy, the alias
     * strip, the loaded-file registration and the whole finalize chain --
     * internal fixups, AObj16 normalization, attribute/weapon normalization,
     * external fixups and the sprite pass. */
    if (packed != NULL)
    {
        ndsRelocSetStatusBufferFile(token, packed);
        ndsRelocSetStatusBufferFile(asset_id, packed);
        ndsRelocSetForceStatusBufferFile(token, packed);
        gNdsBattlePackHits++;
        NDS_K0_MARK(gNdsK0AfterGoPackHits, asset_id);
        return packed;
    }
    if (ndsRelocIsMarioFoxAnimID(asset_id) != FALSE)
    {
        gNdsBattlePackMisses++;
    }

    asset_size = 0u;
#if NDS_TICK_HUD && defined(NDS_LAB_FOURCPU_SWEEP) && NDS_LAB_FOURCPU_SWEEP
    /* Lab builds only: the destination scan below walks the whole loaded-file
     * table on every status change, and the gate ROM is not the place for an
     * instrument's own cost.
     *
     * Observation only -- the load below is unchanged. "Force" may well mean
     * the caller wants pristine data restored, and the renderer does mutate
     * loaded fighter data, so the reload is not assumed redundant. This just
     * measures how often it reloads an asset the destination already holds. */
    NDS_TICK_HUD_NATIVE_OWNER_MARK(
        nNDSTickHudNativeOwnerFallbackAnimForceLoad);
    {
        NDSRelocLoadedFile *resident = ndsRelocFindLoadedFileByData(heap);

        if ((resident != NULL) && (resident->asset_id == asset_id))
        {
            NDS_TICK_HUD_NATIVE_OWNER_MARK(
                nNDSTickHudNativeOwnerFallbackAnimForceResident);
        }
    }
    /* R2-04 E0. AnimForceResident reads 0 because it asks whether the
     * DESTINATION heap already holds the asset, and the destination is
     * caller-owned and reused, so it almost never does. That refutes a
     * destination-side residency check, not the whole opportunity: what decides
     * whether an asset-keyed cache is worth building is how often the SAME
     * animation is force-loaded more than once over a match. A 128-frame window
     * is ~4 seconds and cannot show it; Mario returns to Wait/Walk/Jump for the
     * whole minute.
     *
     * Bitmap over the 301 Mario+Fox animation IDs: total loads, distinct assets,
     * repeats. repeats/total is exactly the fraction a cache would remove, and
     * distinct sizes the cache. Lab counters, tick-HUD builds only. */
    if (ndsRelocIsMarioFoxAnimID(asset_id) != FALSE)
    {
        u32 anim_index = asset_id - NDS_RELOC_ASSET_MARIO_ANIM_WAIT;

        NDS_DIAG(gNdsAnimForceLoadTotal++);
        if (anim_index < NDS_ANIM_ID_SPAN)
        {
            u32 word = anim_index >> 5;
            u32 mask = 1u << (anim_index & 31u);

            if ((gNdsAnimSeen[word] & mask) != 0u)
            {
                NDS_DIAG(gNdsAnimForceLoadRepeat++);
            }
            else
            {
                gNdsAnimSeen[word] |= mask;
                NDS_DIAG(gNdsAnimForceLoadDistinct++);
            }
        }
    }
#endif
    /* R2-04 E1. A hit replaces the NitroFS walk, the cartridge read and the word
     * byte-swap with one copy. The fixups below still run against this heap,
     * because they write absolute pointers into it. */
    {
        const NDSAnimCacheEntry *cached = ndsAnimCacheFind(asset_id);
        sb32 direct = FALSE;

        if (cached == NULL)
        {
            cached = ndsAnimDirectReadEntry(asset_id);
            direct = (cached != NULL) ? TRUE : FALSE;
            /* Existence check without I/O. This used to be
             * ndsRelocAssetAllocSize, which answers it by opening the file and
             * parsing the header -- a full NitroFS directory walk for a
             * question the asset table already answers, and for a size the load
             * below reports anyway (Task 76). ndsRelocAssetGetPath is a table
             * lookup -- but for a generated fighter clip it FORMATS the path
             * string. A clip the raw cache or a stream pack holds exists; only
             * another asks the table. */
            if ((cached == NULL) && (ndsRelocAssetGetPath(asset_id) == NULL))
            {
                goto fail;
            }
        }
        if (cached != NULL)
        {
            if (direct == FALSE)
            {
                NDSAnimCacheEntry *used =
                    (NDSAnimCacheEntry *)(uintptr_t)cached;

                /* A use: the ring steps over this clip on its next pass. */
                used->referenced = 1u;
                sNdsAnimCacheRef[used - sNdsAnimCache] = 1u;
                if (used->prefetched != 0u)
                {
                    used->prefetched = 0u;
                    NDS_DIAG(gNdsAnimPrefetchUsed++);
                }
            }
            if (cached->aobj16_ready == NDS_ANIM_CACHE_READY_STREAM)
            {
                const u8 *payload = ndsAnimPinTake(heap, cached, asset_id);

                if (payload != NULL)
                {
                    if (direct != FALSE)
                    {
                        gNdsAnimCacheMisses++;
                        NDS_DIAG(gNdsAnimDirectReads++);
                    }
                    else
                    {
                        gNdsAnimCacheHits++;
                        gNdsAnimZeroCopyHits++;
                    }
                    ndsFighterManagerRecordExternToken(token, payload);
                    return (void *)(uintptr_t)payload;
                }
            }
            ndsAnimClipLandTo((const u8 *)cached->payload + cached->size);
            /* One that the card did not give has left the cache. */
            cached = ndsAnimCacheFind(asset_id);
            if (cached == NULL)
            {
                goto fail;
            }
            /* K0 line 6, "raw animation-file cache copies". */
            NDS_K0_MARK(gNdsK0AfterGoCacheCopies, asset_id);
            ndsRelocPrepareFighterAnimHeapOverwrite(asset_id, heap);
            u32 ready;

            memcpy(heap, cached->payload, cached->size);
            asset_size = cached->size;
            header = cached->header;
            /* Read everything the entry holds before anything can allocate:
             * an allocation may take an elastic cache's bytes back and drop
             * this entry (ndsAnimCacheElasticYield). */
            ready = cached->aobj16_ready;
            cached = NULL;
            loaded = ndsRelocRegisterLoadedFile(asset_id, 0, heap, &header);
            if (ready == NDS_ANIM_CACHE_READY_STREAM)
            {
                if (loaded == NULL)
                {
                    goto fail;
                }
                ndsRelocMarkLoadedFileRelativeOffsets(loaded);
                if (direct != FALSE)
                {
                    gNdsAnimCacheMisses++;
                }
                else
                {
                    gNdsAnimCacheHits++;
                }
                ndsFighterManagerRecordExternToken(token, heap);
                ndsRelocSetStatusBufferFile(token, heap);
                ndsRelocSetStatusBufferFile(asset_id, heap);
                ndsRelocSetForceStatusBufferFile(token, heap);
                return heap;
            }
            /* R2-06 E13. The script region of this copy already carries the
             * transform, applied once at warm time against the arena base --
             * position-independent, so byte-identical to what the pass would
             * write here. Claiming it is what removes the pass from the frame.
             * The flag is per entry: anything the prebake declined still runs
             * the pass below, unchanged. */
            if ((loaded != NULL) &&
                (ready == NDS_ANIM_CACHE_READY_PREBAKE))
            {
                loaded->format_fixups_applied = TRUE;
                NDS_DIAG(gNdsAObj16PrebakeSkips++);
            }
            if ((loaded == NULL) ||
                (ndsRelocFinalizeLoadedFile(loaded) == FALSE))
            {
                goto fail;
            }
            if (direct != FALSE)
            {
                gNdsAnimCacheMisses++;
            }
            else
            {
                gNdsAnimCacheHits++;
            }
            ndsFighterManagerRecordExternToken(token, heap);
            ndsRelocSetStatusBufferFile(token, heap);
            ndsRelocSetStatusBufferFile(asset_id, heap);
            ndsRelocSetForceStatusBufferFile(token, heap);
            return heap;
        }
        gNdsAnimCacheMisses++;
    }
    {
        ndsRelocPrepareFighterAnimHeapOverwrite(asset_id, heap);
        if (ndsRelocAssetLoadFighterStreamClip(asset_id, heap,
                                                &stream_size) != FALSE)
        {
            memset(&header, 0, sizeof(header));
            header.file_id = asset_id;
            header.data_size = stream_size;
            header.reloc_intern_offset = 0xffffu;
            header.reloc_extern_offset = 0xffffu;
            asset_size = stream_size;
            ndsAnimCacheStore(asset_id, heap, stream_size, &header,
                                NDS_ANIM_CACHE_READY_STREAM);
            loaded = ndsRelocRegisterLoadedFile(asset_id, 0, heap, &header);
            if (loaded == NULL)
            {
                goto fail;
            }
            ndsRelocMarkLoadedFileRelativeOffsets(loaded);
            ndsFighterManagerRecordExternToken(token, heap);
            ndsRelocSetStatusBufferFile(token, heap);
            ndsRelocSetStatusBufferFile(asset_id, heap);
            ndsRelocSetForceStatusBufferFile(token, heap);
            return heap;
        }
    }
    /* One open for the size, the zero and the payload. Task 72 collapsed the
     * probe-then-load pair here; the sizing call above was the third walk of
     * the same directory for the same header, and this is the on-demand
     * fighter-animation load Task 71 caught running inside the frame that needs
     * the move. The callee zeroes heap over the aligned payload size before
     * reading, which is the memset that used to stand here, and reports that
     * size back for the failure path below. */
    ndsRelocPrepareFighterAnimHeapOverwrite(asset_id, heap);
    gNdsRelocForceFighterAnimFallbackStep = 1u;
    if (ndsRelocAssetLoadIntoZeroedHeap(asset_id, heap, NDS_RELOC_ALIGN_BYTES,
                                        &asset_size, &header) == FALSE)
    {
        goto fail;
    }
    gNdsRelocForceFighterAnimFallbackStep = 2u;
    loaded = ndsRelocRegisterLoadedFile(asset_id, 0, heap, &header);
    if (loaded == NULL)
    {
        goto fail;
    }
    gNdsRelocForceFighterAnimFallbackStep = 3u;
    {
        s32 right;

        /* A scene can load without a motion. */
        gNdsCardOptional++;
        right = ndsRelocApplyWordByteSwap(loaded);
        gNdsCardOptional--;
        if (right == FALSE)
        {
            goto fail;
        }
    }
    /* Snapshot here: swapped, not yet fixed up. One instruction later the
     * fixups make the image position-dependent and unusable as a template. */
    ndsAnimCacheStore(asset_id, heap, (u32)asset_size, &header,
                        NDS_ANIM_CACHE_READY_RAW);
    /* The store can wrap the raw ring over another fighter's pinned
     * zero-copy clip. That clip's rescue re-registers it and compacts
     * sNdsRelocLoadedFiles (ndsRelocPrepareFighterAnimHeapOverwrite), so
     * `loaded` may now name a different record: finalizing that one left this
     * clip's relocation chain unresolved, every joint resolved NULL and the
     * fighter's new status played no animation (a Samus roll that ended the
     * tick it began, 2026-09-30). Whether the ring reaches a pin depends on
     * the arena's size, i.e. on the build's heap, so the simulation followed
     * the code layout. This clip's record is the one that holds its heap. */
    loaded = ndsRelocFindLoadedFileByAsset(asset_id);
    if ((loaded == NULL) || (loaded->data != heap))
    {
        goto fail;
    }
    gNdsRelocForceFighterAnimFallbackStep = 4u;
    {
        const NDSAnimCacheEntry *baked = ndsAnimCacheFind(asset_id);

        /* The store has just baked the script pass into its template: take it
         * from there, as a hit does, not run it again (Samus's rolls, which
         * the stream pack cannot hold: ~50K ticks of the tick that rolls). */
        if ((baked != NULL) && (baked->size == asset_size) &&
            (baked->aobj16_ready == NDS_ANIM_CACHE_READY_PREBAKE))
        {
            memcpy(heap, baked->payload, asset_size);
            loaded->format_fixups_applied = TRUE;
        }
    }
    if (ndsRelocFinalizeLoadedFile(loaded) == FALSE)
    {
        goto fail;
    }
    gNdsRelocForceFighterAnimFallbackStep = 0u;

    ndsFighterManagerRecordExternToken(token, heap);
    ndsRelocSetStatusBufferFile(token, heap);
    ndsRelocSetStatusBufferFile(asset_id, heap);
    ndsRelocSetForceStatusBufferFile(token, heap);
    return heap;

fail:
    ndsRelocPrepareFighterAnimHeapOverwrite(asset_id, heap);
    /* As much of it as has been written, a stream clip's part too. */
    if (asset_size < stream_size) asset_size = stream_size;
    if (asset_size < NDS_RELOC_MOTION_TABLE_BYTES)
    {
        asset_size = NDS_RELOC_MOTION_TABLE_BYTES;
    }
    memset(heap, 0, asset_size);
    ndsRelocRecordExternalFixupFail(asset_id);
    return NULL;
}

typedef struct NDSRelocForceResult {
    void *heap;
    void *file;
    u32 heap_generation;
} NDSRelocForceResult;

#define NDS_RELOC_FORCE_RESULT_SLOTS 8u
static NDSRelocForceResult sNdsRelocForceResults[NDS_RELOC_FORCE_RESULT_SLOTS];
static u32 sNdsRelocForceResultNext;

static void ndsRelocRecordAuthoritativeForceFile(void *heap, void *file)
{
    u32 i;

    if (heap == NULL)
    {
        return;
    }
    for (i = 0u; i < NDS_RELOC_FORCE_RESULT_SLOTS; i++)
    {
        if (sNdsRelocForceResults[i].heap == heap)
        {
            sNdsRelocForceResults[i].file = file;
            sNdsRelocForceResults[i].heap_generation = gNdsTaskmanHeapGeneration;
            return;
        }
    }
    i = sNdsRelocForceResultNext++ % NDS_RELOC_FORCE_RESULT_SLOTS;
    sNdsRelocForceResults[i].heap = heap;
    sNdsRelocForceResults[i].file = file;
    sNdsRelocForceResults[i].heap_generation = gNdsTaskmanHeapGeneration;
}

void *ndsRelocResolveAuthoritativeForceFile(void *file)
{
    u32 i;

    if (file == NULL)
    {
        return NULL;
    }
    for (i = 0u; i < NDS_RELOC_FORCE_RESULT_SLOTS; i++)
    {
        if ((sNdsRelocForceResults[i].heap == file) &&
            (sNdsRelocForceResults[i].heap_generation == gNdsTaskmanHeapGeneration))
        {
            return sNdsRelocForceResults[i].file;
        }
    }
    return file;
}

#if (defined(NDS_LAB_CLIP_TRACE) && NDS_LAB_CLIP_TRACE) && NDS_TICK_HUD
/* LAB (a lab build with CPPFLAGS=-DNDS_LAB_CLIP_TRACE=1): one word per
 * fighter clip fetch -- clip index (asset - 499, 15 bits: the contents' clips
 * run to 0x7fff), outcome (2: 0 zero-copy hit, 1 copy hit, 2 storage read,
 * 3 other), battle slot (2), frame (13). The source of
 * scripts/motion/generate_clip_successors.py's tables (--layout 2; the cast
 * table's traces were layout 1: an 11-bit index and a 17-bit frame); read
 * with gdb (x/4096xw &gNdsLabClipTrace) or -ExtraGlobals. */
#define NDS_LAB_CLIP_TRACE_ON 1
#define NDS_LAB_CLIP_TRACE_MAX 4096u
__attribute__((used)) volatile u32 gNdsLabClipTrace[NDS_LAB_CLIP_TRACE_MAX];
__attribute__((used)) volatile u32 gNdsLabClipTraceCount;
extern volatile u32 gNdsFrameCounter;

static void ndsLabClipTraceNote(u32 asset_id, const void *heap, u32 outcome)
{
    u32 slot = 3u;
    GObj *gobj;
    const u32 n = gNdsLabClipTraceCount;

    for (gobj = gGCCommonLinks[nGCCommonLinkIDFighter]; gobj != NULL;
         gobj = gobj->link_next)
    {
        FTStruct *fp = ftGetStruct(gobj);

        if ((fp != NULL) && (fp->figatree_heap == heap))
        {
            slot = (u32)fp->player & 3u;
            break;
        }
    }
    if (n < NDS_LAB_CLIP_TRACE_MAX)
    {
        gNdsLabClipTrace[n] = ((asset_id - 499u) & 0x7fffu) |
            ((outcome & 3u) << 15) | (slot << 17) |
            ((gNdsFrameCounter & 0x1fffu) << 19);
    }
    gNdsLabClipTraceCount = n + 1u;
}
#else
#define NDS_LAB_CLIP_TRACE_ON 0
#endif

/* Set while a character select runs (nds_fighter_preview.h). */
const void *(*gNdsFighterPreviewClip)(u32 asset_id, const void *heap,
                                      u32 *bytes);

/* A fighter of the character select plays his clips where they lie, in his
 * span: each is pinned there as a clip of the cache's is, for as long as it is
 * his. NULL when `heap` is no such fighter's. */
NDS_COLD static void *ndsRelocGetPreviewClip(u32 asset_id, void *heap)
{
    NDSAnimCacheEntry clip;
    const void *file;
    u32 bytes = 0u;

    file = gNdsFighterPreviewClip(asset_id, heap, &bytes);
    if (file == NULL)
    {
        return NULL;
    }
    memset(&clip, 0, sizeof(clip));
    clip.size = bytes;
    clip.payload = (void *)(uintptr_t)file;
    ndsAnimPinsDropHeap(heap);
    file = ndsAnimPinTake(heap, &clip, asset_id);
    file = (file != NULL) ? file : heap;
    ndsRelocRecordAuthoritativeForceFile(heap, (void *)(uintptr_t)file);
    return (void *)(uintptr_t)file;
}

void *lbRelocGetForceExternHeapFile(const void *file_id, void *heap)
{
    u32 token = ndsRelocFileID(file_id);
    void *file;
    u32 asset_id = ndsRelocAssetIDForToken(token);
    NDSRelocLoadedFile *loaded;

    /* BattleShip lbreloc.c:363-369: every force load starts an empty force
     * status buffer. The port accumulated distinct tokens for the whole scene
     * in a 7-slot buffer, so the eighth distinct fighter animation of a match
     * was dropped with an open-fail count (2026-09-07). */
    sNdsRelocForceStatusBufferCount = 0;

    file = ndsBattleShipLoadCSSSelectedFigatree(file_id, heap);
    if (file != NULL)
    {
        /* The heap now holds the compiled Selected table, so neither the
         * zero-copy pin nor the authoritative result of the clip it held
         * before may outlive this load: ftMainSetStatus resolves fp->figatree
         * through that record, and a stale one handed the CSS preview the
         * previous clip (Pikachu and Ness contorted after selection, the
         * selection intro cut short; owner playtest r55, 2026-09-30). */
        ndsAnimPinsDropHeap(heap);
        ndsRelocRecordAuthoritativeForceFile(heap, file);
        return file;
    }
    if (gNdsFighterPreviewClip != NULL)
    {
        file = ndsRelocGetPreviewClip(asset_id, heap);
        if (file != NULL)
        {
            return file;
        }
    }

    if ((heap != NULL) &&
        (ndsRelocIsFighterAnimID(asset_id) != FALSE))
    {
        /* K0 line 7's other half, and it is the one the pack does NOT delete:
         * the token -> asset-id resolution above runs BEFORE the pack is
         * consulted, so it is still paid on every acquisition. The asset -> path
         * discovery (gNdsK0AfterGoPathLookups) is the half the pack removes. */
        NDS_K0_MARK(gNdsK0AfterGoTokenResolves, asset_id);
#if NDS_TICK_HUD
        /* Census: which fighter clips this match fetched (hit or read). */
        if (asset_id < (NDS_ANIM_STORED_BITS * 32u))
        {
            gNdsAnimUseBits[asset_id >> 5] |= 1u << (asset_id & 31u);
        }
#endif
        /* Finished prefetches become entries first; this clip in flight is
         * waited for rather than read again. */
        ndsAnimPrefetchPoll(asset_id);
#if NDS_LAB_CLIP_TRACE_ON
        {
            const u32 lab_zc = gNdsAnimZeroCopyHits;
            const u32 lab_hits = gNdsAnimCacheHits;
            const u32 lab_reads = gNdsRelocAssetFighterStreamReads;

            file = ndsRelocForceLoadFighterAObj16File(token, asset_id, heap);
            ndsLabClipTraceNote(asset_id, heap,
                (gNdsRelocAssetFighterStreamReads != lab_reads) ? 2u :
                (gNdsAnimZeroCopyHits != lab_zc) ? 0u :
                (gNdsAnimCacheHits != lab_hits) ? 1u : 3u);
        }
#else
        file = ndsRelocForceLoadFighterAObj16File(token, asset_id, heap);
#endif
        /* P2-3. THE FALLBACK IS SILENT, AND IT COSTS AN ANIMATION.
         * `ndsRelocForceLoadFighterAObj16File` returning NULL means the
         * fighter's animation was not loaded, and handing the raw heap back
         * makes ftMainSetStatus parse whatever the previous motion left there:
         * the status still changes, the figatree pointer still looks valid, and
         * the only symptom is an animation that does not play. Count both arms
         * so the next "the intro does not run" report is one counter read
         * rather than a hunt. */
        if (file != NULL)
        {
            gNdsRelocForceFighterAnimResolveCount++;
            ndsAnimLearnNote(heap, asset_id);
            ndsAnimPrefetchNote(asset_id);
        }
        else
        {
            gNdsRelocForceFighterAnimFallbackCount++;
            gNdsRelocForceFighterAnimFallbackLastAsset = asset_id;
        }
        file = (file != NULL) ? file : heap;
        ndsRelocRecordAuthoritativeForceFile(heap, file);
        if ((gNdsAnimLandings != 0u) && (sNdsAnimLandingWanted == FALSE))
        {
            ndsAnimClipLandTo(ndsAnimClipLandingEnd(file));
        }
        return file;
    }

    file = lbRelocGetExternHeapFile(file_id, heap);
    if ((file != NULL) && (heap != NULL) && (file != heap))
    {
        loaded = ndsRelocFindLoadedFileByData(file);
        /* A compact polygon model is not a contiguous image to copy. */
        if ((loaded != NULL) && (loaded->reserved[2] == 0u))
        {
            ndsRelocCopyLoadedFileToHeap(loaded, heap);
            file = heap;
        }
    }

    ndsRelocSetForceStatusBufferFile(token, file);
    ndsRelocRecordAuthoritativeForceFile(heap, file);
    return file;
}

/* ftMainSetStatus's clip, which may still be landing: the bind that follows
 * reads it, and knows (reloc_backend_motion_cache.c). */
void *ndsRelocGetMotionClip(const void *file_id, void *heap)
{
    void *file;

    sNdsAnimLandingWanted = TRUE;
    file = lbRelocGetForceExternHeapFile(file_id, heap);
    sNdsAnimLandingWanted = FALSE;
    return file;
}

NDS_COLD void *lbRelocGetStatusBufferFile(const void *file_id)
{
    u32 token = ndsRelocFileID(file_id);
    u32 asset_id = ndsRelocAssetIDForToken(token);
    void *file;

    ndsRelocPrepareSceneCache();

    file = ndsRelocFindStatusNode(sNdsRelocStatusBuffer,
                                  sNdsRelocStatusBufferCount,
                                  token);
    if ((file == NULL) && (asset_id != NDS_RELOC_ASSET_INVALID))
    {
        file = ndsRelocFindStatusNode(sNdsRelocStatusBuffer,
                                      sNdsRelocStatusBufferCount,
                                      asset_id);
    }
#if (NDS_1P_GAME || NDS_MENU_SHELL) || NDS_COMPACT_BATTLE_FIGHTERS
    if ((file == NULL) && (asset_id != NDS_RELOC_ASSET_INVALID))
    {
        /* A compact fighter pack makes Main and Model resident WITHOUT a
         * status node. scVSBattleStartBattle then runs the source's
         * ftManagerSetupFilesPlayablesAll, whose ftManagerSetupFilesKind
         * re-queries every Model here (ftmanager.c:312) -- and the miss wiped
         * the slot the pack loader had just published. Every Model-backed
         * EFDesc (Pikachu's Thunder trail, Yoshi's egg escape, Ness's PK
         * Thunder family) then saw a NULL file head and made no effect at
         * all. Still lookup-only: only a record THIS scene already made
         * resident answers, so an unselected fighter stays NULL.
         *
         * Not only pack records. PikachuSpecial3 (asset 342) is a full file
         * that arrives as Special1's external dependency, resident with no
         * node either, so gFTDataPikachuSpecial3 read NULL all match and the
         * grounded Thunder Jolt's effect desc could never be backed. */
        NDSRelocLoadedFile *packed = ndsRelocFindLoadedFileByAsset(asset_id);

        if ((packed != NULL) && (packed->data != NULL) &&
            (packed->owner_generation == sNdsRelocSceneGeneration) &&
            (packed->owner_scene == (u32)gSCManagerSceneData.scene_curr))
        {
            file = packed->data;
        }
    }
#endif
    if (file != NULL)
    {
        ndsFighterManagerRecordStatusToken(token, file);
    }

    /* BattleShip's lbRelocGetStatusBufferFile is a pure residency query:
     * lbreloc.c:63-66 delegates directly to lbRelocFindStatusBufferFile and
     * never allocates or loads on a miss.  Fighter setup relies on the selected
     * fighter's Main-file external closure having populated the status buffer;
     * ftManagerSetupFilesPlayablesAll intentionally leaves absent, unselected
     * fighters as NULL.  The old DS fallback turned those harmless misses into
     * taskman allocations, which both diverged from the source contract and
     * made roster admission consume RAM for fighters that were not in the
     * match.  Keep the DS-only symbol-address -> numeric-id fallback above, but
     * preserve the source's lookup-only behavior after that translation. */
    return file;
}

/* decomp lb/lbreloc.c:85-88. The same residency query as the function above,
 * taking a raw file id instead of a pointer to one: Sector Z looks its own
 * map file up this way (grsector.c:1094). Like its twin it is lookup-only --
 * the source never allocates on a miss and neither does this. */
NDS_COLD void *lbRelocGetForceStatusBufferFile(u32 id)
{
    u32 asset_id = ndsRelocAssetIDForToken(id);
    void *file;

    ndsRelocPrepareSceneCache();

    /* lbreloc.c:68-83 scans the force buffer first and only then falls back
     * to the status buffer; the port scanned the status buffer alone, so a
     * file that only a force load had made resident was invisible here. */
    file = ndsRelocFindStatusNode(sNdsRelocForceStatusBuffer,
                                  sNdsRelocForceStatusBufferCount, id);
    if (file == NULL)
    {
        file = ndsRelocFindStatusNode(sNdsRelocStatusBuffer,
                                      sNdsRelocStatusBufferCount, id);
    }
    if ((file == NULL) && (asset_id != NDS_RELOC_ASSET_INVALID))
    {
        file = ndsRelocFindStatusNode(sNdsRelocStatusBuffer,
                                      sNdsRelocStatusBufferCount, asset_id);
    }
    return file;
}

/* IFCommonGameStatus as a battle keeps it (scripts/menus/generate_game_status.py
 * has the file's plan). The extracted file is 152 KB, most of it the pixels of GO
 * and of the letters of TIME UP and GAME SET; until 2026-12-23 every load read it
 * whole, baked those and dropped them again. Now the build does: here GO's OBJ bank
 * is unpacked, the two end banks are kept packed, and the rest, 21 KB, gets its
 * pointers. ndsRelocGetFileData maps an offset of the extracted file through the
 * spans.
 *
 * The sizes and tables have a sum of their own, and nothing is allocated or
 * written by them before it is right: a wrong size would have a second, right
 * reading go beyond the block the first one asked for. What follows them passes
 * through the image's own memory, once. */
#define NDS_RELOC_IF_PATH "nitro:/menus/game_status.bin"
#define NDS_RELOC_IF_MAGIC 0x32534647u /* "GFS2" */
#define NDS_RELOC_IF_SPANS_MAX 48u
#define NDS_RELOC_IF_SLOTS_MAX 96u

typedef struct NDSRelocIfHead
{
    u32 magic;
    u32 tables_sum;                     /* from image_bytes to the last slot */
    u32 sum;                            /* of what follows the slots */
    u32 image_bytes;
    u32 source_bytes;
    u32 spans;
    u32 slots;
    u32 words[3];                       /* GO, TIME UP, GAME SET, in halfwords */
} NDSRelocIfHead;

typedef struct NDSRelocIfSpan
{
    u32 source;
    u32 data;
    u32 bytes;
} NDSRelocIfSpan;

static NDSRelocIfSpan sNdsRelocIfSpans[NDS_RELOC_IF_SPANS_MAX];
static u32 sNdsRelocIfSpanCount;

static s32 ndsRelocIfCompactMap(u32 source_offset, u32 bytes,
                                u32 *out_offset)
{
    u32 i;

    for (i = 0u; i < sNdsRelocIfSpanCount; i++)
    {
        const NDSRelocIfSpan *span = &sNdsRelocIfSpans[i];

        if ((source_offset >= span->source) &&
            ((source_offset - span->source) < span->bytes) &&
            (bytes <= (span->bytes - (source_offset - span->source))))
        {
            *out_offset = span->data + (source_offset - span->source);
            return TRUE;
        }
    }
    return FALSE;
}

/* The next `bytes` of the file, whole words, and what they add to its sum. */
static NDS_COLD s32 ndsRelocIfRead(NdsRelocAssetStream *stream, void *to,
                                   u32 bytes, u64 *sum)
{
    if (ndsRelocAssetStreamReadNext(stream, to, bytes) == FALSE)
    {
        return FALSE;
    }
    *sum = ndsWordSumAdd(*sum, to, bytes / sizeof(u32));
    return TRUE;
}

typedef struct NDSRelocIfLoad
{
    NDSRelocIfHead head;
    u16 slots[NDS_RELOC_IF_SLOTS_MAX][2]; /* a pointer's place, its target */
    u8 *image;                          /* once its size is known to be right */
    u32 begun;                          /* GO's bank is being written */
} NDSRelocIfLoad;

/* FALSE when the card did not give what was built. */
static NDS_COLD s32 ndsRelocIfLoadOnce(NDSRelocIfLoad *load)
{
    NDSRelocIfHead *const head = &load->head;
    NdsRelocAssetStream stream;
    u64 sum = 0u;
    s32 good = FALSE;
    u32 i;

    if (ndsRelocAssetStreamOpen(&stream, NDS_RELOC_IF_PATH) == FALSE)
    {
        return FALSE;
    }
    if ((ndsRelocAssetStreamReadNext(&stream, head, sizeof(*head)) == FALSE) ||
        (head->magic != NDS_RELOC_IF_MAGIC) ||
        (head->spans > NDS_RELOC_IF_SPANS_MAX) ||
        (head->slots > NDS_RELOC_IF_SLOTS_MAX))
    {
        goto done;
    }
    sum = ndsWordSumAdd(sum, &head->image_bytes,
                        (sizeof(*head) / sizeof(u32)) - 3u);
    if ((ndsRelocIfRead(&stream, sNdsRelocIfSpans,
                        head->spans * sizeof(sNdsRelocIfSpans[0]), &sum) ==
         FALSE) ||
        (ndsRelocIfRead(&stream, load->slots,
                        head->slots * sizeof(load->slots[0]), &sum) == FALSE) ||
        (ndsWordSumValue(sum) != head->tables_sum))
    {
        goto done;
    }
    sNdsRelocIfSpanCount = head->spans;
    if (load->image == NULL)
    {
        load->image = syTaskmanMalloc(NDS_RELOC_ALIGN(head->image_bytes), 0x10);
    }
    sum = 0u;
    for (i = 0u; i < 3u; i++)
    {
        const u32 bytes = ((head->words[i] + 1u) & ~1u) * sizeof(u16);

        if ((bytes > head->image_bytes) ||
            (ndsRelocIfRead(&stream, load->image, bytes, &sum) == FALSE))
        {
            goto done;
        }
        if (load->begun == FALSE)
        {
            load->begun = TRUE;
            ndsIFCommonNativeOamBeginGameStatus();
        }
        if (ndsIFCommonNativeOamTakeStream(
                i, (const u16 *)(void *)load->image, head->words[i]) == FALSE)
        {
            goto done;
        }
    }
    good = ((ndsRelocIfRead(&stream, load->image, head->image_bytes, &sum) !=
             FALSE) &&
            (ndsWordSumValue(sum) == head->sum)) ? TRUE : FALSE;
done:
    ndsRelocAssetStreamClose(&stream);
    return good;
}

static NDS_COLD void *ndsRelocLoadIfGameStatus(u32 token, u32 asset_id, u32 bit)
{
    NDSRelocIfLoad load;
    NDSRelocAssetHeader header;
    NDSRelocLoadedFile *loaded;
    u32 i;

    load.image = NULL;
    load.begun = FALSE;
    if (ndsRelocIfLoadOnce(&load) == FALSE)
    {
        /* Once more, and from the card. */
        ndsAudioStorageForget();
        if (ndsRelocIfLoadOnce(&load) == FALSE)
        {
            ndsCardWrong();
            return NULL;
        }
    }
    for (i = 0u; i < load.head.slots; i++)
    {
        const u32 slot = (u32)load.slots[i][0] * sizeof(u32);
        const u32 target = (u32)load.slots[i][1] * sizeof(u32);

        if ((slot < load.head.image_bytes) &&
            ((target < load.head.image_bytes) || (load.slots[i][1] == 0xffffu)))
        {
            ndsRelocWriteNativePointer(load.image + slot,
                (load.slots[i][1] == 0xffffu) ? NULL : load.image + target);
        }
    }
    memset(&header, 0, sizeof(header));
    header.file_id = asset_id;
    header.data_size = load.head.image_bytes;
    header.reloc_intern_offset = 0xffffu;
    header.reloc_extern_offset = 0xffffu;
    loaded = ndsRelocRegisterLoadedFile(asset_id, bit, load.image, &header);
    if (loaded == NULL)
    {
        return NULL;
    }
    loaded->internal_fixups_applied = TRUE;
    loaded->external_fixups_applied = TRUE;
    loaded->format_fixups_applied = TRUE;
    loaded->reserved[0] = NDS_RELOC_IF_COMPACT_MARK;
    ndsRelocAddStatusBufferFile(token, load.image);
    /* What was built fits these tables (test_game_status.py); the letters' own
     * pixels are not here, so nothing else could draw them. */
    if (ndsIFCommonNativeOamEndGameStatus(load.image, load.head.image_bytes,
                                          ndsRelocIfCompactMap) == FALSE)
    {
        ndsCardWrong();
    }
    return load.image;
}

NDS_COLD size_t lbRelocGetAllocSize(u32 *ids, u32 len)
{
    size_t total = 0;
    u32 i;

    for (i = 0; i < len; i++)
    {
        u32 asset_id = ndsRelocAssetIDForToken(ids[i]);
        /* One is loaded outside this block (ndsRelocLoadIfGameStatus). */
        size_t asset_size =
            (asset_id == NDS_RELOC_ASSET_IF_COMMON_GAME_STATUS) ?
                0u : ndsRelocAssetAllocSize(asset_id);

        total = NDS_RELOC_ALIGN(total);
        if (asset_size != 0)
        {
            total += asset_size;
        }
        else
        {
            total += sizeof(uintptr_t);
        }
    }
    return total;
}

NDS_COLD size_t lbRelocLoadFilesExtern(u32 *ids, u32 len, void **files, void *heap)
{
    u32 i;
    u32 mask = 0;
    u32 header_mask = 0;
    u32 payload_mask = 0;
    u32 word_swap_mask = 0;
    u32 pointer_fixup_mask = 0;
    uintptr_t heap_ptr = (uintptr_t)heap;
    uintptr_t heap_start = (uintptr_t)heap;

    ndsRelocPrepareSceneCache();

    for (i = 0; i < len; i++)
    {
        u32 token = ids[i];
        u32 asset_id = ndsRelocAssetIDForToken(token);
        u32 bit = ndsRelocOpeningRoomBitForAsset(asset_id);
        NDSRelocAssetHeader header;
        size_t asset_size = 0;
        void *file_alloc = (void *)(uintptr_t)token;

        mask |= bit;

        if ((heap != NULL) &&
            (asset_id == NDS_RELOC_ASSET_IF_COMMON_GAME_STATUS))
        {
            /* lbRelocGetAllocSize sized this entry as a placeholder. */
            void *image = ndsRelocLoadIfGameStatus(token, asset_id, bit);

            heap_ptr = NDS_RELOC_ALIGN(heap_ptr) + sizeof(uintptr_t);
            header_mask |= bit;
            if (image != NULL)
            {
                payload_mask |= bit;
                file_alloc = image;
            }
            if (files != NULL)
            {
                files[i] = file_alloc;
            }
            continue;
        }
        if ((asset_id != NDS_RELOC_ASSET_INVALID) &&
            (ndsRelocAssetReadHeader(asset_id, &header) != FALSE))
        {
            header_mask |= bit;
            asset_size = (size_t)NDS_RELOC_ALIGN(header.data_size);

            if ((heap != NULL) && (asset_size != 0))
            {
                heap_ptr = NDS_RELOC_ALIGN(heap_ptr);
                file_alloc = (void *)heap_ptr;

                if (ndsRelocAssetLoadData(asset_id, file_alloc, asset_size, &header) != FALSE)
                {
                    NDSRelocLoadedFile *loaded;

                    payload_mask |= bit;
                    if (bit != 0u)
                    {
                        gNdsOpeningRoomRelocBytesLoaded += header.data_size;
                        gNdsOpeningRoomRelocLastFileID = asset_id;
                        gNdsOpeningRoomRelocLastSize = header.data_size;
                    }

                    loaded = ndsRelocRegisterLoadedFile(asset_id, bit, file_alloc, &header);
                    ndsRelocAddStatusBufferFile(token, file_alloc);
                    if (ndsRelocApplyWordByteSwap(loaded) != FALSE)
                    {
                        word_swap_mask |= bit;
                        if (ndsRelocFinalizeLoadedFile(loaded) != FALSE)
                        {
                            pointer_fixup_mask |= bit;
                            if (asset_id == NDS_RELOC_ASSET_MV_COMMON)
                            {
                                ndsRelocNormalizeMVCommonMObjSubs(loaded);
                            }
                            if ((asset_id ==
                                 NDS_RELOC_ASSET_OPENING_PORTRAITS_SET1) ||
                                (asset_id ==
                                 NDS_RELOC_ASSET_OPENING_PORTRAITS_SET2))
                            {
                                ndsRelocNormalizeOpeningPortraitsSprites(
                                    loaded);
                            }
                            if (asset_id ==
                                NDS_RELOC_ASSET_IF_COMMON_ANNOUNCE)
                            {
                                ndsRelocNormalizeIFAnnounceMarioSprites(
                                    loaded);
                            }
                            if (asset_id == NDS_RELOC_ASSET_MN_VS_RESULTS)
                            {
                                ndsRelocNormalizeVSResultsSprites(loaded);
                            }
                            if (asset_id ==
                                NDS_RELOC_ASSET_MN_TITLE_FIRE_ANIM)
                            {
                                ndsRelocNormalizeTitleFireSprites(loaded);
                            }
                            ndsRelocNormalizeGroundMapAsset(loaded);
                            ndsRelocNormalizeStageDreamLandSprite(loaded);
                        }
                    }
                    heap_ptr += asset_size;
                }
            }
        }

        if (files != NULL)
        {
            files[i] = file_alloc;
        }
    }

    if (gSCManagerSceneData.scene_curr == nSCKindOpeningRoom)
    {
        gNdsOpeningRoomRelocLoadCount += len;
        gNdsOpeningRoomRelocFileMask |= mask;
        gNdsOpeningRoomRelocHeaderMask |= header_mask;
        gNdsOpeningRoomRelocPayloadMask |= payload_mask;
        gNdsOpeningRoomRelocWordSwapMask |= word_swap_mask;
        gNdsOpeningRoomRelocPointerFixupMask |= pointer_fixup_mask;
        gNdsOpeningRoomRelocContentReady =
            ((gNdsOpeningRoomRelocPayloadMask & NDS_RELOC_OPENING_ROOM_FILE_MASK) ==
             NDS_RELOC_OPENING_ROOM_FILE_MASK) ? 1u : 0u;
        if (((gNdsOpeningRoomRelocWordSwapMask & NDS_RELOC_OPENING_ROOM_FILE_MASK) ==
             NDS_RELOC_OPENING_ROOM_FILE_MASK) &&
            ((gNdsOpeningRoomRelocPointerFixupMask & NDS_RELOC_OPENING_ROOM_FILE_MASK) ==
             NDS_RELOC_OPENING_ROOM_FILE_MASK))
        {
            ndsOpeningRoomProbeSymbols(files);
        }
        /* Full data fixup still requires mixed-width struct fixups and
         * renderer-specific texture/display-list fixups. Keep the existing
         * gate false until those contracts are implemented and verified. */
        gNdsOpeningRoomRelocFixupReady = 0;

        if ((len == NDS_RELOC_OPENING_ROOM_FILE_COUNT) &&
            ((gNdsOpeningRoomRelocFileMask & NDS_RELOC_OPENING_ROOM_FILE_MASK) ==
             NDS_RELOC_OPENING_ROOM_FILE_MASK))
        {
            gNdsOpeningRoomRelocResult = NDS_OPENING_ROOM_RELOC_PASS;
        }
    }
    if (gSCManagerSceneData.scene_curr == nSCKindOpeningMario)
    {
        if ((ndsRelocFindLoadedFileByAsset(
                 NDS_RELOC_ASSET_IF_COMMON_ANNOUNCE) != NULL) &&
            (ndsRelocFindLoadedFileByAsset(
                 NDS_RELOC_ASSET_OPENING_COMMON) != NULL) &&
            (gNdsOpeningMarioSpriteNormalizeCount >= 5u) &&
            (gNdsOpeningMarioSpriteNormalizeFailCount == 0))
        {
            gNdsOpeningMarioRelocResult = NDS_OPENING_MARIO_RELOC_PASS;
        }
    }
    if ((gSCManagerSceneData.scene_curr == nSCKindPlayersVS) &&
        (len == 7u))
    {
        gNdsPlayersVSOriginalLoadedFileCount = len;
        gNdsPlayersVSOriginalRelocResult = NDS_PLAYERS_VS_ORIGINAL_RELOC_PASS;
    }
    if ((gSCManagerSceneData.scene_curr == nSCKindMaps) &&
        (len == 5u))
    {
        gNdsMapsOriginalLoadedFileCount = len;
        gNdsMapsOriginalRelocResult = NDS_MAPS_ORIGINAL_RELOC_PASS;
    }
    /* Seven outside Sudden Death: the announcer's letters load only for it
     * (battleship_scvsbattle.c ndsSCVSBattleLoadCommonFiles). */
    if ((gSCManagerSceneData.scene_curr == nSCKindVSBattle) &&
        ((len == 8u) || (len == 7u)))
    {
        gNdsSCVSBattleOriginalLoadedFileCount = len;
        gNdsSCVSBattleOriginalRelocResult =
            NDS_SCVSBATTLE_ORIGINAL_RELOC_PASS;
    }

    return (heap != NULL) ? (size_t)(heap_ptr - heap_start) : 0;
}

/* Byte span of an ALREADY-LOADED reloc file, or 0 if it is not resident.
 *
 * lbRelocGetFileSize cannot answer this and must not be used for it. It sizes
 * an allocation that has yet to be made, so ndsRelocExternTreeAllocSize
 * deliberately returns 0 once the asset has a status node -- a resident file
 * needs no further heap -- and lbRelocGetFileSize then falls back to
 * sizeof(Sprite). Asking it about a loaded file therefore reports 68 bytes for
 * a file that is resident and perfectly intact, which on 2026-08-01 read as
 * "EFCommonEffects1/2/3 are not in the ROM" when all three were loaded and
 * EFCommonEffects2 was 28,432 bytes on disk. Anything bounds-checking an
 * offset against a live file wants this function. */
/* A file's whole loaded image, whatever is resident: the bytes
 * lbRelocGetForceExternHeapFile writes into a caller's heap. A resident copy's
 * span (ndsRelocGetLoadedFileSize) can be a pack's or a cache's, smaller than
 * that image, and lbRelocGetFileSize answers sizeof(Sprite) for a resident
 * file. VS Results sized Ganondorf's podium heap by a resident span 8,080 B
 * and the 10,784-byte opening clip overran his DObjs (owner, 2026-10-11). */
NDS_COLD size_t ndsRelocFullLoadSize(const void *file_id)
{
    u32 asset_id = ndsRelocAssetIDForToken(ndsRelocFileID(file_id));
    size_t bytes = ndsRelocAssetAllocSize(asset_id);
    size_t generated = ndsRelocGeneratedAllocSize(asset_id);

    if (generated > bytes)
    {
        bytes = generated;
    }
    return bytes;
}

size_t ndsRelocGetLoadedFileSize(const void *file_id)
{
    u32 token = ndsRelocFileID(file_id);
    u32 asset_id = ndsRelocAssetIDForToken(token);
    NDSRelocLoadedFile *loaded = ndsRelocFindLoadedFileByAsset(asset_id);

    return (loaded != NULL) ? (size_t)loaded->data_size : 0u;
}

/* The loaded-file table's change count (every add, replace, removal and
 * reset), for callers that keep an answer derived from it. */
u32 ndsRelocLoadedFilesEpoch(void)
{
    return sNdsRelocLoadedFilesEpoch;
}

void *ndsRelocGetFileData(void *file, const void *symbol)
{
    NDSRelocLoadedFile *loaded = ndsRelocFindLoadedFileByData(file);
    u32 offset;

    if (file == NULL)
    {
        gNdsOpeningRoomRelocSymbolResolveFailCount++;
        return NULL;
    }
    if (loaded == NULL)
    {
        return file;
    }
    if (ndsRelocResolveSymbolOffset(loaded, symbol, &offset) == FALSE)
    {
        gNdsOpeningRoomRelocSymbolResolveFailCount++;
        return NULL;
    }
    if ((loaded->reserved[0] == NDS_RELOC_IF_COMPACT_MARK) &&
        (ndsRelocIfCompactMap(offset, 1u, &offset) == FALSE))
    {
        gNdsOpeningRoomRelocSymbolResolveFailCount++;
        return NULL;
    }
#if (NDS_1P_GAME || NDS_MENU_SHELL) || NDS_COMPACT_BATTLE_FIGHTERS
    if ((loaded->reserved[0] != 0u) &&
        (loaded->reserved[0] != NDS_RELOC_IF_COMPACT_MARK) &&
        (ndsPreviewFileOffset(loaded, offset, 1u, &offset) == FALSE))
    {
        gNdsOpeningRoomRelocSymbolResolveFailCount++;
        return NULL;
    }
#endif
    if (offset >= loaded->data_size)
    {
        gNdsOpeningRoomRelocSymbolResolveFailCount++;
        return NULL;
    }

    if (loaded->asset_id != NDS_RELOC_ASSET_N64_LOGO)
    {
        gNdsOpeningRoomRelocSymbolResolveCount++;
        gNdsOpeningRoomRelocLastSymbolOffset = offset;
    }
    if ((loaded->asset_id == NDS_RELOC_ASSET_GR_PUPUPU_MAP) &&
        (symbol == &llGRPupupuMapMapHeader))
    {
        MPGroundData *ground_data = (MPGroundData *)((u8 *)file + offset);

        gNdsStagePupupuRelocResult = NDS_STAGE_PUPUPU_RELOC_PASS;
        gNdsStagePupupuMapHeaderOffset = offset;
        gNdsStagePupupuGroundDataPtrReady = (ground_data != NULL) ? 1u : 0u;
        if ((ground_data != NULL) && (ground_data->map_geometry != NULL))
        {
            gNdsStagePupupuGeometryPtrReady = 1;
        }
        if ((ground_data != NULL) && (ground_data->wallpaper != NULL))
        {
            gNdsStagePupupuWallpaperPtrReady = 1;
        }
        if ((ground_data != NULL) && (ground_data->map_nodes != NULL))
        {
            gNdsStagePupupuMapNodesPtrReady = 1;
        }
        if (ground_data != NULL)
        {
            gNdsStagePupupuLightAngleXBits =
                ndsFloatBits(ground_data->light_angle.x);
            gNdsStagePupupuLightAngleYBits =
                ndsFloatBits(ground_data->light_angle.y);
            gNdsStagePupupuBGM = ground_data->bgm_id;
        }
    }
    if ((loaded->asset_id == NDS_RELOC_ASSET_GR_INISHIE_MAP) &&
        (symbol == &llGRInishieMapMapHeader))
    {
        MPGroundData *ground_data = (MPGroundData *)((u8 *)file + offset);

        gNdsStageInishieMapHeaderOffset = offset;
        gNdsStageInishieGroundDataPtrReady = (ground_data != NULL) ? 1u : 0u;
        if ((ground_data != NULL) && (ground_data->map_geometry != NULL))
        {
            gNdsStageInishieGeometryPtrReady = 1u;
        }
        if ((ground_data != NULL) && (ground_data->map_nodes != NULL))
        {
            gNdsStageInishieMapNodesPtrReady = 1u;
        }
        if ((gNdsStageInishieGroundDataPtrReady != 0u) &&
            (gNdsStageInishieGeometryPtrReady != 0u))
        {
            gNdsStageInishieRelocResult = NDS_STAGE_INISHIE_RELOC_PASS;
        }
    }
    if ((loaded->asset_id == NDS_RELOC_ASSET_STAGE_DREAM_LAND) &&
        (symbol == &llStageDreamLandSprite))
    {
        gNdsStagePupupuWallpaperPtrReady = 1;
    }
    return (u8 *)file + offset;
}

/* KEEP THIS IDENTICAL TO THE DECLARATION GUARD in nds_preview_pack.h.
 * Two callers arrive from outside the roster flags: the VS CSS compact
 * preview transaction (a RENDERER condition) and wpManagerMakeWeapon's
 * Yoshi egg root mapping under NDS_YOSHI. The second is what stopped
 * NDS_KIRBY_COPYLINK_PROOF -- the only scripted Kirby inhale in the
 * tree -- from linking. Spelled out rather than hidden behind a macro:
 * this file does not include that header here, and an undefined macro in
 * an #if is silently 0, which is a quieter version of the same bug. */
#include "reloc_preview_pack.c"
