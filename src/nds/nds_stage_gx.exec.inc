/* The stage GX program (format 13: scripts/stages/compile_nds_stage_gx.py),
 * the renderer's half: the load, the words only the prepared stage knows
 * (textures, a material's colours and coordinates), and the DMA that sends a
 * segment. The camera and the moving worlds are the adapter's
 * (src/port/renderer_adapter_stage_live.c). A segment with no program draws
 * by the per-run path (ndsRendererCommitNativeStageSegment). No N64 decoder
 * or runtime GX recorder. */

_Static_assert(sizeof(NDSStageGxHeader) == 48, "stage GX header ABI");
_Static_assert(sizeof(NDSStageGxSegment) == 16, "stage GX segment ABI");
_Static_assert(sizeof(NDSStageGxBinding) == 4, "stage GX binding ABI");
_Static_assert(sizeof(NDSStageGxPatch) == 4, "stage GX patch ABI");
_Static_assert(sizeof(NDSStageGxFlow) == 16, "stage GX flow ABI");
_Static_assert(sizeof(NDSStageGxFlowKey) == 10, "stage GX flow key ABI");

/* The program loads at the first stage draw. What the match allocates after
 * that is draw caches that check their own floors and decline, so the
 * program keeps the 25,600 B floor (the GObj cap latches under it) and 8 KB
 * for the allocations that cannot decline: a match's usual growth (2-5 KB in
 * a gate window). A Kirby copy hat (7.6 KB) or a five-minute match's object
 * pools (15-20 KB) end in a yield (ndsStageGxYield). */
#define NDS_STAGE_GX_HEAP_KEEP_FREE (25600u + 8192u)
#define NDS_STAGE_GX_MAX_SEGMENTS 9u
#define NDS_STAGE_GX_MAX_WORDS 16384u
#define NDS_STAGE_GX_CACHE_LINE 32u

volatile u32 gNdsStageProgDraws, gNdsStageProgWords;
volatile u32 gNdsStageProgLoads, gNdsStageProgBytes;
volatile u32 gNdsStageProgDeclines, gNdsStageProgReason;
volatile u32 gNdsStageProgDmas;
volatile u32 gNdsStageProgSegments;
volatile u32 gNdsStageProgYields;
NDSStageGxProgram gNdsStageGxProgram;
u32 gNdsStageTextureSerial;
u32 gNdsStageGxInFrame;
/* The program's one allocation, which ndsStageGxYield gives back, and the
 * owner's storage in it. */
static u8 *sNdsStageGxBody;
static u32 sNdsStageGxBodyBytes;
static void *sNdsStageGxExtra;
static u32 sNdsStageGxExtraBytes;
static u32 sNdsStageGxPatchCount;
static u32 sNdsStageGxPatchAt;
static u32 sNdsStageGxPatchSum;
/* The battle that has had its one chance at a program (ndsStageGxFirst). */
static u32 sNdsStageGxGeneration;

/* The packet a program was compiled from: its counts, its vertex rows and its
 * corners, two to a word. */
NDS_RENDERER_COLD static u32 ndsStageGxSourceSum(void)
{
    const u32 counts[] = { NDS_NATIVE_STAGE_DENSE_VERTEX_COUNT,
                           NDS_NATIVE_STAGE_RUN_COUNT, NDS_NATIVE_STAGE_CORNER_COUNT };
    u64 sum = ndsWordSumAdd(0u, counts, ARRAY_COUNT(counts));
    u32 i;

    sum = ndsWordSumAdd(sum, sNdsNativeStageVertices,
                        NDS_NATIVE_STAGE_DENSE_VERTEX_COUNT * (sizeof(sNdsNativeStageVertices[0]) / 4u));
    for (i = 0u; i < NDS_NATIVE_STAGE_CORNER_COUNT; i += 2u)
    {
        sum = ndsWordSumOne(sum, sNdsNativeStageCorners[i] |
            ((i + 1u < NDS_NATIVE_STAGE_CORNER_COUNT) ? (u32)sNdsNativeStageCorners[i + 1u] << 16 : 0u));
    }
    return ndsWordSumValue(sum);
}

/* One program per native stage gkind; NULL where none is compiled (10 and 11
 * have no native packet). A build without 1P content stages none of the 1P
 * venues' files, and a missing file declines to the per-run path. */
static const char *const sNdsStageGxPaths[] = {
    NDS_NITRO_STAGES "castle.gxp", NDS_NITRO_STAGES "sector.gxp",
    NDS_NITRO_STAGES "jungle.gxp", NDS_NITRO_STAGES "zebes.gxp",
    NDS_NITRO_STAGES "hyrule.gxp", NDS_NITRO_STAGES "yoster.gxp",
    NDS_NITRO_STAGES "dreamland.gxp", NDS_NITRO_STAGES "yamabuki.gxp",
    NDS_NITRO_STAGES "inishie.gxp", NDS_NITRO_STAGES "pupupusmall.gxp",
    NULL, NULL,
    NDS_NITRO_STAGES "yostersmall.gxp", NDS_NITRO_STAGES "metal.gxp",
    NDS_NITRO_STAGES "zako.gxp", NDS_NITRO_STAGES "bonus3.gxp",
    NDS_NITRO_STAGES "last.gxp",
    NDS_NITRO_STAGES "bonus1_mario.gxp", NDS_NITRO_STAGES "bonus1_fox.gxp",
    NDS_NITRO_STAGES "bonus1_donkey.gxp", NDS_NITRO_STAGES "bonus1_samus.gxp",
    NDS_NITRO_STAGES "bonus1_luigi.gxp", NDS_NITRO_STAGES "bonus1_link.gxp",
    NDS_NITRO_STAGES "bonus1_yoshi.gxp", NDS_NITRO_STAGES "bonus1_captain.gxp",
    NDS_NITRO_STAGES "bonus1_kirby.gxp", NDS_NITRO_STAGES "bonus1_pikachu.gxp",
    NDS_NITRO_STAGES "bonus1_purin.gxp", NDS_NITRO_STAGES "bonus1_ness.gxp",
    NDS_NITRO_STAGES "bonus2_mario.gxp", NDS_NITRO_STAGES "bonus2_fox.gxp",
    NDS_NITRO_STAGES "bonus2_donkey.gxp", NDS_NITRO_STAGES "bonus2_samus.gxp",
    NDS_NITRO_STAGES "bonus2_luigi.gxp", NDS_NITRO_STAGES "bonus2_link.gxp",
    NDS_NITRO_STAGES "bonus2_yoshi.gxp", NDS_NITRO_STAGES "bonus2_captain.gxp",
    NDS_NITRO_STAGES "bonus2_kirby.gxp", NDS_NITRO_STAGES "bonus2_pikachu.gxp",
    NDS_NITRO_STAGES "bonus2_purin.gxp", NDS_NITRO_STAGES "bonus2_ness.gxp",
#if NDS_P5
    /* P5: the Remix stages' programs (scripts/p5/stage_generate.py). */
#define NDS_P5_GX_PATH(g, cname, name, map_file, map_offset) \
    [g] = NDS_NITRO_STAGES #name ".gxp",
    NDS_P5_NATIVE_STAGE_ROWS(NDS_P5_GX_PATH)
#undef NDS_P5_GX_PATH
#endif
};
#define NDS_STAGE_GX_PATH_COUNT \
    (sizeof(sNdsStageGxPaths) / sizeof(sNdsStageGxPaths[0]))

NDS_RENDERER_COLD static const char *ndsStageGxPath(void)
{
    const u32 gkind = sNdsNativeStagePacketActive->gkind;

    return (gkind < NDS_STAGE_GX_PATH_COUNT) ? sNdsStageGxPaths[gkind] : NULL;
}

/* Battle-lifetime bytes for a program or a part of one: a VS battle's idle
 * overlay tail first, then the dead bytes its files lent, then heap with
 * NDS_STAGE_GX_HEAP_KEEP_FREE left over, or NULL. */
void *ndsBattleDeadSpanAlloc(size_t size, u32 alignment);

NDS_RENDERER_COLD static u8 *ndsStageGxAllocBody(u32 bytes)
{
    u8 *body = ndsVSBattleOverlayTryAlloc(bytes, NDS_STAGE_GX_CACHE_LINE);

    if ((body == NULL) && (ndsSceneIsVSBattle() != FALSE))
    {
        body = ndsBattleDeadSpanAlloc(bytes, NDS_STAGE_GX_CACHE_LINE);
    }
    if (body == NULL)
    {
        if ((uintptr_t)gSYTaskmanGeneralHeap.end < (uintptr_t)gSYTaskmanGeneralHeap.ptr ||
            (uintptr_t)gSYTaskmanGeneralHeap.end - (uintptr_t)gSYTaskmanGeneralHeap.ptr <
                bytes + NDS_STAGE_GX_HEAP_KEEP_FREE)
        { return NULL; }
        body = syTaskmanMalloc(bytes, NDS_STAGE_GX_CACHE_LINE);
    }
    return body;
}

/* A run's POLYGON_ATTR, TEXIMAGE_PARAM and PLTT_BASE words. */
NDS_RENDERER_COLD static sb32 ndsStageGxMaterial(u32 *dst, const NDSNativeStagePreparedRun *run,
                             u32 submit_class, u32 owner)
{
    u32 poly = run->poly_fmt, texture = 0u, palette = 0u;
    if (run->textured != 0u)
    {
        const DynamicArray *textures = &glGlobalData.texturePtrs;
        const DynamicArray *palettes = &glGlobalData.palettePtrs;
        const gl_texture_data *tex;
        if (run->texture_name == 0u || run->texture_name >= textures->cur_size ||
            (tex = textures->data[run->texture_name]) == NULL) { return FALSE; }
        /* The same immutable address/format and mutable sampler split as
         * glTexParameter. The current whole-table proof owns the texture. */
        texture = (tex->texFormat & ~NDS_RENDERER_TEXTURE_PARAM_MUTABLE_MASK) |
                  (run->texture_params & NDS_RENDERER_TEXTURE_PARAM_MUTABLE_MASK);
        if (tex->palIndex != 0)
        {
            const gl_palette_data *pal;
            if ((u32)tex->palIndex >= palettes->cur_size ||
                (pal = palettes->data[tex->palIndex]) == NULL) { return FALSE; }
            /* libnds GL_COLOR_TABLE_FORMAT_EXT returns this encoded word. */
            palette = pal->addr;
        }
    }
    if (sNdsNativeStagePacketActive->gkind == NDS_NATIVE_STAGE_GKIND_PUPUPU &&
        submit_class == NDS_RENDERER_HW_SUBMIT_PROJECTED_NO_Z &&
        owner < NDS_RENDERER_NATIVE_STAGE_STATIC_OWNER_COUNT &&
        (poly & POLY_CULL_NONE) == POLY_CULL_NONE)
    { poly = (poly & ~POLY_CULL_NONE) | POLY_CULL_BACK; }
    dst[0] = poly; dst[1] = texture; dst[2] = palette;
    return TRUE;
}

/* A flow's second layer, shown or hidden: its material words, the polygon's for
 * the frame to complete (ndsStageLiveFlow). */
NDS_RENDERER_COLD static sb32 ndsStageGxSecondLayer(NDSStageGxFlow *flow, u32 owner, s32 hidden)
{
    const NDSNativeStagePreparedRun *second = ndsRendererNativeStageSecondLayer(flow->run);
    u32 *words = &gNdsStageGxProgram.words[flow->second];
    u32 material[3];

    if ((second == NULL) ||
        !ndsStageGxMaterial(material, second, sNdsNativeStageRuns[flow->run].submit_class, owner)) { return FALSE; }
    if (hidden != FALSE) { material[0] &= ~(u32)POLY_CULL_NONE; }
    words[0] = material[0]; words[1] = material[1]; words[2] = material[2];
    flow->polygon = material[0] & ~(u32)POLY_ALPHA(31);
    return TRUE;
}

/* The segment that draws a run, NO_WORD when its words stayed out. */
NDS_RENDERER_COLD static u32 ndsStageGxRunSegment(u32 run)
{
    u32 i;

    for (i = 0u; i < NDS_NATIVE_STAGE_SEGMENT_COUNT; i++)
    {
        if (run - sNdsNativeStageSegments[i].first_run < sNdsNativeStageSegments[i].run_count)
        { return ((gNdsStageGxProgram.segment_mask & (1u << i)) != 0u) ? i : NDS_STAGE_GX_NO_WORD; }
    }
    return NDS_STAGE_GX_NO_WORD;
}

NDS_RENDERER_COLD u32 ndsStageGxTurnCount(u32 *shown)
{
    const u32 rows = ndsRendererNativeStageTurnRowCount();
    u32 i;

    *shown = 0u;
    for (i = 0u; i < rows; i++) { *shown += sNdsNativeStageTurns.rows[i].count; }
    return rows;
}

NDS_RENDERER_COLD u32 ndsStageGxTurns(NDSStageGxTurn *turns, NDSStageGxTurnWords *words)
{
    const u32 rows = ndsRendererNativeStageTurnRowCount();
    u32 count = 0u, i, n;

    for (i = 0u; i < rows; i++)
    {
        const NDSNativeStageTurnRow *row = &sNdsNativeStageTurns.rows[i];
        const u16 *names = &sNdsNativeStageTurns.names[row->first];
        const u32 segment = ndsStageGxRunSegment(row->run);
        NDSStageGxTurn *turn = &turns[count];

        if (segment == NDS_STAGE_GX_NO_WORD) { continue; }
        turn->words = &gNdsStageGxProgram.words[gNdsStageGxProgram.run_words[row->run] + 1u];
        turn->shown = words;
        turn->seen = 0xffffu;
        turn->material = row->material;
        turn->kind = row->kind;
        turn->count = row->count;
        for (n = 0u; n < row->count; n++)
        {
            NDSNativeStagePreparedRun one = sNdsNativeStageWs.runs[row->run];
            NDSNativeStagePreparedRun other = one;
            u32 material[3], palette[3];

            /* A palette is a name's without an image; a picture is all the
             * name's. What could not be made shows the first. */
            if ((n != 0u) && (names[n] != 0u)) { other.texture_name = names[n]; }
            if (!ndsStageGxMaterial(material, (row->kind == NDS_STAGE_GX_TURN_PALETTE) ? &one : &other,
                                    sNdsNativeStageRuns[row->run].submit_class, 0u) ||
                !ndsStageGxMaterial(palette, &other, sNdsNativeStageRuns[row->run].submit_class, 0u)) { break; }
            words[n].texture = material[1];
            words[n].palette = palette[2];
        }
        if (n != row->count) { continue; }
        words += row->count;
        count++;
    }
    return count;
}

/* The words the prepared stage decides: every run's material, and the
 * colours and coordinates a material or an alpha ramp drives. They hold for
 * the battle: the runs' textures are kept (stage_warm), and a release of one
 * all the same moves gNdsStageTextureSerial, which has the owner prepare the
 * stage and come back here. */
NDS_RENDERER_COLD static sb32 ndsStageGxWriteMaterials(NdsRelocAssetStream *stream)
{
    NDSStageGxSegment *segments = (NDSStageGxSegment *)gNdsStageGxProgram.segments;
    u32 *words = gNdsStageGxProgram.words;
    NDSStageGxPatch patch[32];
    u64 sum = 0u;
    u32 segment_index, done;

    for (segment_index = 0u; segment_index < NDS_NATIVE_STAGE_SEGMENT_COUNT; segment_index++)
    {
        const NDSNativeStageSegment *s = &sNdsNativeStageSegments[segment_index];
        const NDSNativeStagePreparedRun *prepared = NULL;
        u32 r;

        if ((gNdsStageGxProgram.segment_mask & (1u << segment_index)) == 0u) { continue; }
        for (r = s->first_run; r < (u32)s->first_run + s->run_count; r++)
        {
            prepared = &sNdsNativeStageWs.runs[r];
            if (!ndsStageGxMaterial(&words[gNdsStageGxProgram.run_words[r]], prepared,
                                    sNdsNativeStageRuns[r].submit_class, s->owner)) { return FALSE; }
            if (prepared->texture_entry != NULL) { prepared->texture_entry->stage_warm = TRUE; }
        }
        for (r = 0u; r < gNdsStageGxProgram.flow_count; r++)
        {
            NDSStageGxFlow *flow = (NDSStageGxFlow *)&gNdsStageGxProgram.flows[r];

            if ((u32)flow->run - s->first_run >= s->run_count) { continue; }
            if (!ndsStageGxSecondLayer(flow, s->owner, FALSE)) { return FALSE; }
        }
        /* The alpha test is a register the frame samples once: the last
         * run's setting is the segment's (ndsStageGxCommit). */
        segments[segment_index].alpha = ((prepared != NULL) && (prepared->alpha_test != 0u)) ?
            (0x100u | prepared->alpha_ref) : 0u;
    }
    for (done = 0u; done < sNdsStageGxPatchCount; )
    {
        u32 count = sNdsStageGxPatchCount - done, i;

        if (count > ARRAY_COUNT(patch)) { count = ARRAY_COUNT(patch); }
        if (!ndsRelocAssetStreamRead(stream, sNdsStageGxPatchAt + done * sizeof(patch[0]),
                                     patch, count * sizeof(patch[0]))) { return FALSE; }
        sum = ndsWordSumAdd(sum, patch, count);
        for (i = 0u; i < count; i++)
        {
            const u32 dense = patch[i].dense & ~NDS_STAGE_GX_PATCH_COLOR;
            const NDSNativeStagePreparedDense *v = &sNdsNativeStagePreparedDense[dense];

            for (segment_index = 0u; segment_index < NDS_NATIVE_STAGE_SEGMENT_COUNT; segment_index++)
            {
                if (((gNdsStageGxProgram.segment_mask & (1u << segment_index)) != 0u) &&
                    ((u32)patch[i].word - segments[segment_index].first_word <
                     segments[segment_index].word_count)) { break; }
            }
            if ((dense >= NDS_NATIVE_STAGE_DENSE_VERTEX_COUNT) ||
                (segment_index == NDS_NATIVE_STAGE_SEGMENT_COUNT)) { continue; }
            words[patch[i].word] = ((patch[i].dense & NDS_STAGE_GX_PATCH_COLOR) != 0u) ?
                (u32)v->packed_color : ((u32)(u16)v->s | ((u32)(u16)v->t << 16));
        }
        done += count;
    }
    /* A wrong patch may have hit a command. */
    if (ndsWordSumValue(sum) != sNdsStageGxPatchSum) { ndsCardNotice(); return FALSE; }
    gNdsStageGxProgram.texture_serial = gNdsStageTextureSerial;
    return TRUE;
}

/* A heap short of the whole program (P7, 2026-10-21: the heaviest mixes of
 * four contents on Hyrule Temple) takes the consecutive segments, in the
 * words' order, that hold the most triangles in `bytes`; the others draw per
 * run. */
NDS_RENDERER_COLD static u32 ndsStageGxBestRange(const NDSStageGxSegment *segments, u32 count,
                                                 const u8 *order, u32 max_words,
                                                 u32 *word_lo, u32 *word_hi)
{
    u32 best = 0u, best_mask = 0u, a, b;

    for (a = 0u; a < count; a++)
    {
        u32 triangles = 0u, mask = 0u;

        for (b = a; b < count; b++)
        {
            const NDSStageGxSegment *last = &segments[order[b]];
            const u32 lo = segments[order[a]].first_word;
            const u32 hi = (u32)last->first_word + last->word_count;

            if (hi - lo > max_words) { break; }
            triangles += last->triangles;
            mask |= 1u << order[b];
            if (triangles > best)
            {
                best = triangles; best_mask = mask;
                *word_lo = lo; *word_hi = hi;
            }
        }
    }
    return best_mask;
}

/* TRUE once a battle. Whatever comes of it, no later draw takes heap for a
 * program: not after a yield, not after a refused first preparation. */
NDS_RENDERER_COLD static u32 ndsStageGxFirst(void)
{
    if (sNdsStageGxGeneration == gNdsTaskmanHeapGeneration) { return FALSE; }
    sNdsStageGxGeneration = gNdsTaskmanHeapGeneration;
    sNdsStageGxBody = NULL;
    gNdsStageGxProgram.segment_mask = 0u;
    return TRUE;
}

NDS_RENDERER_COLD void ndsStageGxForgo(void)
{
    (void)ndsStageGxFirst();
}

/* The tables, and the words from word_lo up to word_hi: are they and the mask's
 * segments what was built? */
NDS_RENDERER_COLD static sb32 ndsStageGxReadBody(NdsRelocAssetStream *stream, const NDSStageGxHeader *h,
                                                 void *tables, u32 *words,
                                                 u32 word_lo, u32 word_hi, u32 mask)
{
    const NDSStageGxSegment *segments = tables;
    u32 i;

    if (!ndsRelocAssetStreamRead(stream, sizeof(*h), tables, h->table_bytes) ||
        ndsWordSumValue(ndsWordSumAdd(0u, tables, h->table_bytes / 4u)) != h->table_sum ||
        !ndsRelocAssetStreamRead(stream, sizeof(*h) + h->table_bytes + word_lo * 4u,
                                 words, (word_hi - word_lo) * 4u)) { return FALSE; }
    for (i = 0u; i < h->segment_count; i++)
    {
        if (((mask >> i) & 1u) != 0u &&
            ndsWordSumValue(ndsWordSumAdd(0u, &words[segments[i].first_word - word_lo],
                                          segments[i].word_count)) != segments[i].sum) { return FALSE; }
    }
    return TRUE;
}

NDS_RENDERER_COLD u32 ndsStageGxLoad(u32 extra_bytes, void **extra)
{
    NdsRelocAssetStream stream = { NULL };
    NDSStageGxHeader h;
    NDSStageGxSegment segments[NDS_STAGE_GX_MAX_SEGMENTS];
    u8 order[NDS_STAGE_GX_MAX_SEGMENTS];
    const char *path = ndsStageGxPath();
    u32 reason = 1u, count = NDS_NATIVE_STAGE_SEGMENT_COUNT;
    u32 word_lo, word_hi, word_bytes, bytes, mask, drawn = 0u, i, j;
    u8 *body;

    if (path == NULL) { return 0u; }
    if (ndsStageGxFirst() == FALSE)
    {
        /* The same battle's stage collected again: its program stands. */
        if ((gNdsStageGxProgram.segment_mask == 0u) || (extra_bytes > sNdsStageGxExtraBytes)) { return 0u; }
        *extra = sNdsStageGxExtra;
        return gNdsStageGxProgram.segment_mask;
    }
    /* Without it the stage draws uncompiled. */
    gNdsCardOptional++;
    if (!ndsRelocAssetStreamOpen(&stream, path) ||
        !ndsRelocAssetStreamRead(&stream, 0u, &h, sizeof(h))) { goto failed; }
    reason = 2u;
    count += h.actor_segments;
    if (h.magic != NDS_STAGE_GX_MAGIC || h.version != NDS_STAGE_GX_VERSION ||
        h.gkind != sNdsNativeStagePacketActive->gkind || count > NDS_STAGE_GX_MAX_SEGMENTS ||
        h.segment_count != count || h.binding_count < NDS_NATIVE_STAGE_BINDING_COUNT ||
        (u32)h.run_count - NDS_NATIVE_STAGE_RUN_COUNT !=
            (u32)h.binding_count - NDS_NATIVE_STAGE_BINDING_COUNT ||
        h.word_count > NDS_STAGE_GX_MAX_WORDS ||
        h.flow_count > NDS_NATIVE_STAGE_SECOND_LAYER_MAX ||
        h.table_bytes != ((((count * sizeof(NDSStageGxSegment) +
                             h.binding_count * sizeof(NDSStageGxBinding) + h.run_count * 2u + 3u) & ~3u) +
                           h.flow_count * sizeof(NDSStageGxFlow) +
                           h.flow_key_count * sizeof(NDSStageGxFlowKey) + 3u) & ~3u) ||
        h.source_sum != ndsStageGxSourceSum() ||
        !ndsRelocAssetStreamRead(&stream, sizeof(h), segments, count * sizeof(segments[0]))) { goto failed; }
    for (i = 0u; i < count; i++)
    {
        if ((u32)segments[i].first_word + segments[i].word_count > h.word_count) { goto failed; }
        for (j = i; (j != 0u) && (segments[order[j - 1u]].first_word > segments[i].first_word); j--)
        { order[j] = order[j - 1u]; }
        order[j] = (u8)i;
        drawn |= (segments[i].word_count != 0u) ? (1u << i) : 0u;
    }
    /* The words start and end on a cache line: no line of theirs is ever
     * read, so none is ever held (NDSStageGxProgram). */
    reason = 3u;
    extra_bytes = (extra_bytes + 7u) & ~7u;
    word_lo = 0u; word_hi = h.word_count; mask = drawn;
    for (;;)
    {
        word_bytes = ((word_hi - word_lo) * 4u + NDS_STAGE_GX_CACHE_LINE - 1u) & ~(NDS_STAGE_GX_CACHE_LINE - 1u);
        bytes = word_bytes + extra_bytes + h.table_bytes;
        body = ndsStageGxAllocBody(bytes);
        if (body != NULL) { break; }
        /* The next smaller range (a refused try allocates nothing). */
        mask = drawn &
            ndsStageGxBestRange(segments, count, order, word_hi - word_lo - 1u, &word_lo, &word_hi);
        if (mask == 0u) { goto failed; }
    }
    sNdsStageGxBody = body;
    sNdsStageGxBodyBytes = bytes;
    sNdsStageGxExtra = body + word_bytes;
    sNdsStageGxExtraBytes = extra_bytes;
    {
        u8 *tables = body + word_bytes + extra_bytes;

        reason = 4u;
        /* Once more when it is not right. */
        if (!ndsStageGxReadBody(&stream, &h, tables, (u32 *)(void *)body, word_lo, word_hi, mask) &&
            (ndsAudioStorageForget(), TRUE) &&
            !ndsStageGxReadBody(&stream, &h, tables, (u32 *)(void *)body, word_lo, word_hi, mask))
        {
            ndsCardNotice();
            goto failed;
        }
        gNdsStageGxProgram.segments = (const NDSStageGxSegment *)(void *)tables;
        gNdsStageGxProgram.bindings = (const NDSStageGxBinding *)(void *)
            (gNdsStageGxProgram.segments + count);
        gNdsStageGxProgram.run_words = (const u16 *)(void *)
            (gNdsStageGxProgram.bindings + h.binding_count);
        gNdsStageGxProgram.flows = (const NDSStageGxFlow *)(void *)
            (gNdsStageGxProgram.run_words + ((h.run_count + 1u) & ~1u));
        gNdsStageGxProgram.flow_keys = (const NDSStageGxFlowKey *)(void *)
            (gNdsStageGxProgram.flows + h.flow_count);
        gNdsStageGxProgram.flow_count = h.flow_count;
        /* Indexed as the whole program's; only the loaded segments' words
         * are ever reached. */
        gNdsStageGxProgram.words = (u32 *)(void *)body - word_lo;
        gNdsStageGxProgram.segment_mask = mask;
        gNdsStageGxProgram.whole = (((mask ^ drawn) &
            ((1u << NDS_NATIVE_STAGE_SEGMENT_COUNT) - 1u)) == 0u) ? TRUE : FALSE;
        gNdsStageGxProgram.actor_segments = h.actor_segments;
        /* A binding whose words stayed out has none. */
        for (i = 0u; i < h.binding_count; i++)
        {
            NDSStageGxBinding *row = (NDSStageGxBinding *)&gNdsStageGxProgram.bindings[i];

            if ((row->world_word < word_lo) || (row->world_word >= word_hi))
            { row->world_word = NDS_STAGE_GX_NO_WORD; }
        }
        for (i = 0u; i < h.flow_count; i++)
        {
            NDSStageGxFlow *row = (NDSStageGxFlow *)&gNdsStageGxProgram.flows[i];

            if ((row->second < word_lo) || (row->second >= word_hi))
            { row->second = NDS_STAGE_GX_NO_WORD; }
        }
    }
    sNdsStageGxPatchCount = h.patch_count;
    sNdsStageGxPatchAt = sizeof(h) + h.table_bytes + h.word_count * 4u;
    sNdsStageGxPatchSum = h.patch_sum;
    DC_FlushRange(body, word_bytes);
    reason = 5u;
    if (!ndsStageGxWriteMaterials(&stream)) { goto failed; }
    ndsRelocAssetStreamClose(&stream);
    gNdsCardOptional--;
    gNdsStageProgLoads++;
    gNdsStageProgBytes = bytes;
    gNdsStageProgSegments = mask;
    *extra = sNdsStageGxExtra;
    return mask;
failed:
    ndsRelocAssetStreamClose(&stream);
    gNdsCardOptional--;
    gNdsStageGxProgram.segment_mask = 0u;
    gNdsStageProgDeclines++;
    gNdsStageProgReason = reason;
    return 0u;
}

#if NDS_STAGE_YOSTER || NDS_STAGE_JUNGLE || NDS_STAGE_INISHIE
/* The ground actors' textures: their owners' own state words and binder
 * (ndsRendererNativeActorBind), which stay the way an actor draws in a battle
 * with no program. */
NDS_RENDERER_COLD u32 ndsStageGxActorMaterial(u32 count, const NDSStageGxActorAsset *asset, u32 **polygons,
                                              u32 *opaque, NDSStageGxActorFace *faces)
{
    NDSStageGxSegment *segments = (NDSStageGxSegment *)gNdsStageGxProgram.segments;
    const u32 images = (sNdsNativeStagePacketActive->gkind == NDS_NATIVE_STAGE_GKIND_INISHIE) ?
        NDS_STAGE_GX_ACTOR_FACES : 1u;
    NDSNativeStagePreparedRun run;
    NDSRendererStats stats;
    u32 material[3], i;

    NDS_FIGHTER_PACKET_DMA_WAIT();
    ndsRendererHardwareEndBatch();
    for (i = images; i-- != 0u; )
    {
        const NDSRendererOwnerTextureMemo *memo;

        ndsRendererInitStats(&stats);
        memo = ndsRendererNativeActorBind(asset, i, &faces[i].image, &stats);
        if (memo == NULL) { return 0u; }
        memset(&run, 0, sizeof(run));
        run.poly_fmt = ndsRendererHardwarePolyFmt(&stats, 31u);
        run.textured = 1u;
        run.texture_name = sNdsRendererHardwareBoundTextureName;
        run.texture_params = sNdsRendererGXStateShadow.texture_params;
        if (!ndsStageGxMaterial(material, &run, NDS_RENDERER_HW_SUBMIT_RAW_Z_CURRENT_MATRIX, 0u)) { return 0u; }
        faces[i].texture = material[1];
        faces[i].palette = material[2];
        if ((memo->valid != 0u) && (memo->dedicated == 0u))
        {
            sNdsRendererHardwareTextureCache[memo->slot].stage_warm = TRUE;
        }
    }
    for (i = 0u; i < gNdsStageGxProgram.actor_segments; i++)
    {
        segments[NDS_NATIVE_STAGE_SEGMENT_COUNT + i].alpha =
            ((stats.othermode_l & NDS_RENDERER_ALPHA_COMPARE_MASK) ==
             NDS_RENDERER_ALPHA_COMPARE_THRESHOLD) ?
            (u16)(0x100u | ((stats.blend_color & 0xffu) >> 4)) : 0u;
    }
    for (i = 0u; i < count; i++)
    {
        u32 *words = &gNdsStageGxProgram.words[
            gNdsStageGxProgram.run_words[NDS_NATIVE_STAGE_RUN_COUNT + i]];

        words[0] = material[0]; words[1] = material[1]; words[2] = material[2];
        polygons[i] = words;
    }
    *opaque = material[0];
    return images;
}

s32 ndsStageGxActorTextureStands(void)
{
#if NDS_STAGE_INISHIE
    if (sNdsNativeStagePacketActive->gkind == NDS_NATIVE_STAGE_GKIND_INISHIE)
    {
        return ndsNativeInishiePakkunFacesStand();
    }
#endif
#if NDS_STAGE_YOSTER || NDS_STAGE_JUNGLE
    return ndsRendererOwnerTextureMemoStands(&sNdsNativeActorTextureMemo);
#else
    return FALSE;
#endif
}
#endif

NDS_RENDERER_COLD s32 ndsStageGxRefreshMaterials(void)
{
    NdsRelocAssetStream stream = { NULL };
    const char *path = ndsStageGxPath();
    s32 written;

    NDS_FIGHTER_PACKET_DMA_WAIT();
    written = ((gNdsStageGxProgram.segment_mask != 0u) && (path != NULL) &&
               ndsRelocAssetStreamOpen(&stream, path) &&
               ndsStageGxWriteMaterials(&stream)) ? TRUE : FALSE;
    ndsRelocAssetStreamClose(&stream);
    if (written == FALSE) { gNdsStageGxProgram.segment_mask = 0u; gNdsStageProgReason = 6u; }
    return written;
}

NDS_RENDERER_COLD void ndsStageGxSetBindingHidden(u32 binding, s32 hidden)
{
    const NDSNativeStageBinding *b = &sNdsNativeStageBindings[binding];
    u32 r;

    if (gNdsStageGxProgram.bindings[binding].world_word == NDS_STAGE_GX_NO_WORD) { return; }
    for (r = b->first_run; r < (u32)b->first_run + b->run_count; r++)
    {
        u32 segment_index, material[3], i;

        for (segment_index = 0u; segment_index < NDS_NATIVE_STAGE_SEGMENT_COUNT; segment_index++)
        {
            const NDSNativeStageSegment *s = &sNdsNativeStageSegments[segment_index];

            if (r - s->first_run < s->run_count) { break; }
        }
        if ((segment_index == NDS_NATIVE_STAGE_SEGMENT_COUNT) ||
            ((gNdsStageGxProgram.segment_mask & (1u << segment_index)) == 0u) ||
            !ndsStageGxMaterial(material, &sNdsNativeStageWs.runs[r], sNdsNativeStageRuns[r].submit_class,
                                sNdsNativeStageSegments[segment_index].owner)) { continue; }
        /* Neither face drawn: the engine drops the polygon, and the run
         * keeps its place in the painter's depths. */
        gNdsStageGxProgram.words[gNdsStageGxProgram.run_words[r]] =
            (hidden != FALSE) ? (material[0] & ~(u32)POLY_CULL_NONE) : material[0];
        for (i = 0u; i < gNdsStageGxProgram.flow_count; i++)
        {
            NDSStageGxFlow *flow = (NDSStageGxFlow *)&gNdsStageGxProgram.flows[i];

            if (flow->run == r)
            { (void)ndsStageGxSecondLayer(flow, sNdsNativeStageSegments[segment_index].owner, hidden); }
        }
    }
}

/* THE PROGRAM GIVES WAY TO THE FLOOR (P7, 2026-10-21). A program loads with
 * 8 KB over the 25,600 B floor, and cannot know what the match will ask for
 * later: Congo Jungle with Ganondorf, Peach, Snake and Kirby fell to
 * 24,788 B (Kirby's copy hat, 7,636 B at f1401, then the source's object
 * pools, 10 KB), and those pools keep growing through a five-minute match
 * (14.8-19.8 KB). syTaskmanMalloc asks this before the heap would fall under
 * the floor: between two frames' draws, the program's bytes become a lent
 * span, which the allocation takes, and the stage draws per run for the rest
 * of the battle. */
extern volatile u32 gNdsBattleDeadSpanLentBytes;
void ndsBattleDeadSpanAdd(void *base, u32 bytes);

NDS_RENDERER_COLD s32 __attribute__((noinline, cold)) ndsStageGxYield(size_t size)
{
    u32 lent;

    /* Only for an allocation the program's bytes can hold (32 B for the
     * span's alignment). */
    if ((gNdsStageGxProgram.segment_mask == 0u) || (sNdsStageGxBody == NULL) ||
        (sNdsStageGxGeneration != gNdsTaskmanHeapGeneration) ||
        (gNdsStageGxInFrame != 0u) || (size + 32u > sNdsStageGxBodyBytes))
    {
        return FALSE;
    }
    NDS_FIGHTER_PACKET_DMA_WAIT();
    ndsPlatformQueueRelease();
    lent = gNdsBattleDeadSpanLentBytes;
    ndsBattleDeadSpanAdd(sNdsStageGxBody, sNdsStageGxBodyBytes);
    if (gNdsBattleDeadSpanLentBytes == lent)
    {
        return FALSE;
    }
    /* The battle has had its chance: it never loads one again. */
    gNdsStageGxProgram.segment_mask = 0u;
    sNdsStageGxBody = NULL;
    gNdsStageProgYields++;
    return TRUE;
}

/* THE QUEUE. A stage's layers are drawn back to back (link 4's painter
 * background, then link 6's ground), and a geometry DMA takes as long as the
 * engine takes to draw what it sends, so starting the second layer meant
 * sitting out the first (3-4K ticks a frame). Their words are neighbours, so
 * a committed segment is only queued, a neighbour committed right after it
 * joins it, and whatever writes the FIFO next sends them as one transfer
 * first: its DMA wait (ndsFighterPacketDmaDrain, NDS_GX_DMA0_WAIT), the next
 * display that is not the stage's, or the end of the stage's frame. */
u32 gNdsStageGxQueuedWords;
u32 gNdsStageHookBits;
static u32 sNdsStageGxQueuedFirst;

void ndsStageGxKick(void)
{
    const u32 count = gNdsStageGxQueuedWords;

    if (count == 0u) { return; }
    gNdsStageGxQueuedWords = 0u;
    /* (The program's words are never in the cache.) */
    ndsGxsCall(&gNdsStageGxProgram.words[sNdsStageGxQueuedFirst], count);
    sNdsFighterPacketDmaPending = 1u;
    NDS_DIAG(gNdsStageProgDmas++);
}

void ndsStageGxCommit(u32 segment_index)
{
    const NDSStageGxSegment *s = &gNdsStageGxProgram.segments[segment_index];
    const u32 alpha = s->alpha;

    if (s->depth_word != NDS_STAGE_GX_NO_WORD)
    {
        const s32 steps = (s32)s->triangles * NDS_RENDERER_HW_PROJECTED_DEPTH_STEP;
        s32 depth = sNdsRendererHardwareProjectedDepth;

        /* Every triangle takes the next painter depth, as
         * ndsRendererHardwareNextProjectedDepth hands them out; where the
         * foreground band would end first, the segment takes its last ones. */
        if ((sNdsRendererHardwareProjectedBackground == FALSE) &&
            (depth - steps < (NDS_FTR_LEAN_FRONT_DEPTH_BAND - 0x1000) *
                                 NDS_RENDERER_HW_PROJECTED_DEPTH_STEP))
        {
            depth = (NDS_FTR_LEAN_FRONT_DEPTH_BAND - 0x1000) *
                NDS_RENDERER_HW_PROJECTED_DEPTH_STEP + steps;
        }
        sNdsRendererHardwareProjectedDepth = depth - steps;
        /* depth / 6: the counter is always a whole number of steps, and a
         * whole quotient is one multiply by the inverse of 3 mod 2^32. */
        gNdsStageGxProgram.words[s->depth_word] = (u32)(depth >> 1) * 0xaaaaaaabu;
    }
    else
    {
        ndsRendererHardwareEnterProjectedForeground();
    }
    if (gNdsStageGxQueuedWords == 0u)
    {
        sNdsStageGxQueuedFirst = s->first_word;
        ndsRendererHardwareEndBatch();
        /* The words move the engine's texture, matrix and polygon state behind
         * every tracker's back, and libnds's texture names. Once for a queue:
         * what sets a tracker writes to the engine, and sends the queue. */
        ndsRendererHardwareInvalidateGXState(NDS_RENDERER_GX_STATE_ALL);
        sNdsRendererHardwareBoundTextureName = 0u;
        glGlobalData.activeTexture = 0;
        glGlobalData.activePalette = 0;
        sNdsRendererHardwareActiveTextureEntry = NULL;
        sNdsGxLastProjection = NULL;
        sNdsRendererHardwareMatrixLoaded = FALSE;
        sNdsRendererHardwareSubmitted = TRUE;
    }
    else if (sNdsStageGxQueuedFirst + gNdsStageGxQueuedWords != s->first_word)
    {
        ndsStageGxKick();
        sNdsStageGxQueuedFirst = s->first_word;
    }
    gNdsStageGxQueuedWords += s->word_count;
    gNdsStageHookBits = 0xffffffffu;
    sNdsFighterPacketDmaPending = 1u;

    /* Registers outside the FIFO; the frame samples them once, at its end. */
    ndsGxsSetControl((ndsGxsControl() & ~(u32)(GL_ALPHA_TEST | GL_FOG)) | GL_TEXTURE_2D |
                     ((alpha != 0u) ? GL_ALPHA_TEST : 0u));
    if (alpha != 0u) { ndsGxsSetAlphaRef(alpha & 0xffu); }
    NDS_DIAG(gNdsStageProgDraws++);
    NDS_DIAG(gNdsStageProgWords += s->word_count);
}
