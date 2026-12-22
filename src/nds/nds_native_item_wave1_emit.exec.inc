/* Shared fixed-geometry submit primitive for the five common-item owners in
 * this batch. TEXTUAL INCLUDE ONLY. State/material ownership remains in the
 * per-item executors; this helper only converts an already-baked vertex/index
 * packet into DS GX triangles under the supplied traversal state. */
#if NDS_RENDERER_HW_TRIANGLES && NDS_ITEM_CORE

#include <nds/nds_list_record.h>

#if defined(NDS_LAB_FOURCPU_SWEEP) && NDS_LAB_FOURCPU_SWEEP
/* LAB ONLY: the foreign-platform submit split (Board the Platforms).
 * [0] fast-lane offscreen test, [1] stats reset + material snapshots,
 * [2] baked submit total, [3] traversal init, [4] state/material/env ops,
 * [5] emit total, [6] emit entry (dma wait, end batch, setup), [7] texture
 * bind, [8] matrix load, [9] batch begin, [10] corners, [11] batch end,
 * [12] visible submits, [13] emitted groups, [14] corners, [15] culled. */
__attribute__((used)) volatile u32 gNdsLabBakedAcc[16];
#define NDS_LAB_BAKED_MARK(v) ((v) = cpuGetTiming())
#define NDS_LAB_BAKED_ADD(i, v) (gNdsLabBakedAcc[(i)] += cpuGetTiming() - (v))
#define NDS_LAB_BAKED_INC(i, n) (gNdsLabBakedAcc[(i)] += (n))
#else
#define NDS_LAB_BAKED_MARK(v) ((void)0)
#define NDS_LAB_BAKED_ADD(i, v) ((void)0)
#define NDS_LAB_BAKED_INC(i, n) ((void)0)
#endif

/* Texture memos for the baked runs (ndsRendererHardwareBindTextureOwnerMemo).
 * One vertex table is drawn under several material states -- Board the
 * Platforms draws one platform mesh in several colours and textures -- so a
 * memo per table missed on every alternation (and two tables could share a
 * direct-mapped slot): ~12 full resolves a frame on that stage, more when the
 * platforms' material animation steps. Each (table, texture, prim) picks a
 * two-way set; a hit or a refill makes the other way the next victim. A
 * collision only refills. */
#define NDS_NATIVE_ITEM_WAVE1_TEXMEMO_SETS 32u
static NDSRendererOwnerTextureMemo
    sNdsNativeItemWave1TexMemo[NDS_NATIVE_ITEM_WAVE1_TEXMEMO_SETS * 2u];
static u8 sNdsNativeItemWave1TexMemoVictim[NDS_NATIVE_ITEM_WAVE1_TEXMEMO_SETS];

/* P2-6 (2026-10-03): a baked root names its group's set directly (the
 * executor sets this around each EMIT; NONE elsewhere). Board the Platforms
 * binds ~20 platform groups a frame, consecutive in the group table, and the
 * hashed set put three of them in one two-way set often enough to refill
 * ~5 times a frame -- whether it did depended on the heap addresses of the
 * texture images, i.e. on the build's layout. Consecutive groups now take
 * consecutive sets. */
#define NDS_NATIVE_ITEM_WAVE1_TEXMEMO_SET_NONE 0xffffffffu
static u32 sNdsNativeItemWave1TexMemoSet = NDS_NATIVE_ITEM_WAVE1_TEXMEMO_SET_NONE;

/* P2-6 (2026-10-03): a baked root's groups share its matrices. The executor
 * names one matrix generation for the whole root (0 = none: each emit takes
 * its own, as before), so the loader elides the reload for the root's later
 * groups unless something else loaded a matrix in between. */
static u32 sNdsNativeItemWave1MatrixGeneration;

static NDSRendererOwnerTextureMemo *
ndsNativeItemWave1TexMemoFor(u32 id, const NDSRendererStats *stats)
{
    const u32 set =
        (sNdsNativeItemWave1TexMemoSet != NDS_NATIVE_ITEM_WAVE1_TEXMEMO_SET_NONE) ?
            (sNdsNativeItemWave1TexMemoSet &
             (NDS_NATIVE_ITEM_WAVE1_TEXMEMO_SETS - 1u)) :
            (((id ^ (stats->texture_image * 0x9E3779B1u) ^
               ((stats->prim_color & 0xffffff00u) * 0x85EBCA6Bu)) *
              2654435761u) >> 27);
    NDSRendererOwnerTextureMemo *ways = &sNdsNativeItemWave1TexMemo[set * 2u];
    u32 way;

    if (ndsRendererOwnerTexMemoKeyMatches(&ways[0], id, stats) != FALSE)
    {
        way = 0u;
    }
    else if (ndsRendererOwnerTexMemoKeyMatches(&ways[1], id, stats) != FALSE)
    {
        way = 1u;
    }
    else
    {
        way = sNdsNativeItemWave1TexMemoVictim[set];
    }
    sNdsNativeItemWave1TexMemoVictim[set] = (u8)(way ^ 1u);
    return &ways[way];
}

/* THE RECORDS (include/nds/nds_list_record.h). A list once written stays as it
 * is until the table is emptied, and that happens before a frame's first
 * record is asked for: a list may still be read when the next frame begins. */
#define NDS_LIST_RECORD_WAYS 128u
#define NDS_LIST_RECORDS 64u
#define NDS_LIST_RECORD_TEXTURES 96u
#define NDS_LIST_RECORD_POOL 2560u      /* words */
#define NDS_LIST_RECORD_ASKED 64u       /* keys that came once, a power of 2 */
#define NDS_LIST_RECORD_NONE 0xffu
#define NDS_LIST_RECORD_FLUSH_FRAMES 120u

/* A cache entry as it was: its generation is a count of every key and release,
 * so slot, name and generation prove the picture. */
typedef struct NDSListTexture
{
    u32 generation;
    u16 slot;
    u16 name;
} NDSListTexture;

static NDSListRecord sNdsListRecords[NDS_LIST_RECORDS];
static NDSListTexture sNdsListTextures[NDS_LIST_RECORD_TEXTURES];
static u32 sNdsListWords[NDS_LIST_RECORD_POOL] __attribute__((aligned(32)));
static u8 sNdsListRecordOf[NDS_LIST_RECORD_WAYS];
static u32 sNdsListRecordAsked[NDS_LIST_RECORD_ASKED];
static u32 sNdsListRecordsUsed, sNdsListTexturesUsed, sNdsListWordsUsed;
static u32 sNdsListRecordsHeap;         /* the battle they are of */
static u32 sNdsListRecordsFlushSerial;
static u32 sNdsListRecordsFull;         /* the frame that found no room, + 1 */
/* The list an owner is drawing now. */
static struct
{
    u32 key[2];
    u32 words, textures;        /* behind the used ones */
    u32 *packed;                /* the command word being filled ... */
    u32 lane;                   /* ... and its next byte, 4: full */
    u32 triangle_count;
    u32 alpha_test;
    u32 calls;                  /* of the emitter, alpha 0 ones as well */
    u32 open;
    u32 failed;                 /* something no record can hold */
} sNdsListRecording;
#if NDS_TICK_HUD
volatile u32 gNdsListRecordDraws;
volatile u32 gNdsListRecordMakes;
volatile u32 gNdsListRecordFlushes;
volatile u32 gNdsListRecordFails;
volatile u32 gNdsListRecordWordsHighWater;
#endif

NDS_RENDERER_COLD static void ndsRendererListRecordsFlush(void)
{
    memset(sNdsListRecordOf, NDS_LIST_RECORD_NONE, sizeof(sNdsListRecordOf));
    sNdsListRecordsUsed = 0u;
    sNdsListTexturesUsed = 0u;
    sNdsListWordsUsed = 0u;
    sNdsListRecordsFull = 0u;
    sNdsListRecordsHeap = gNdsTaskmanHeapGeneration + 1u;
    sNdsListRecordsFlushSerial = sNdsRendererHardwareFrameSerial;
#if NDS_TICK_HUD
    gNdsListRecordFlushes++;
#endif
}

/* The key's way in the table, or the empty one where it would go. */
static inline u32 ndsRendererListRecordWay(const u32 key[2])
{
    u32 way = key[0] >> 25;

    _Static_assert(NDS_LIST_RECORD_WAYS == (1u << (32u - 25u)), "the key's top bits");
    while (sNdsListRecordOf[way] != NDS_LIST_RECORD_NONE)
    {
        const NDSListRecord *const record = &sNdsListRecords[sNdsListRecordOf[way]];

        if ((record->key[0] == key[0]) && (record->key[1] == key[1]))
        {
            break;
        }
        way = (way + 1u) & (NDS_LIST_RECORD_WAYS - 1u);
    }
    return way;
}

const NDSListRecord *ndsRendererListRecordFind(const u32 key[2])
{
    const NDSListRecord *record;
    const NDSListTexture *texture;
    u32 of;
    u32 i;

    if ((sNdsListRecordsFull != 0u) &&
        (sNdsListRecordsFull != sNdsRendererHardwareFrameSerial + 1u) &&
        (sNdsRendererHardwareFrameSerial - sNdsListRecordsFlushSerial >=
         NDS_LIST_RECORD_FLUSH_FRAMES))
    {
        /* The lists in use come back, those of the gone items do not. */
        ndsRendererListRecordsFlush();
    }
    if (sNdsListRecordsHeap != gNdsTaskmanHeapGeneration + 1u)
    {
        return NULL;
    }
    of = sNdsListRecordOf[ndsRendererListRecordWay(key)];
    if (of == NDS_LIST_RECORD_NONE)
    {
        return NULL;
    }
    record = &sNdsListRecords[of];
    texture = &sNdsListTextures[record->first_texture];
    for (i = record->texture_count; i != 0u; i--, texture++)
    {
        const NDSRendererHardwareTextureCacheEntry *const entry =
            &sNdsRendererHardwareTextureCache[texture->slot];

        if ((entry->ready == FALSE) || ((u32)entry->name != texture->name) ||
            (entry->key_generation != texture->generation))
        {
            return NULL;        /* evicted: its owner brings it back */
        }
    }
    return record;
}

/* The owner draws the key's list now. Only a key that came before is recorded. */
u32 ndsRendererListRecordOpen(const u32 key[2])
{
    u32 *const asked = &sNdsListRecordAsked[
        (key[1] >> 16) & (NDS_LIST_RECORD_ASKED - 1u)];

    sNdsListRecording.open = FALSE;
    if (sNdsListRecordsHeap != gNdsTaskmanHeapGeneration + 1u)
    {
        ndsRendererListRecordsFlush();
    }
    if (*asked != key[1])
    {
        *asked = key[1];
        return FALSE;
    }
    if ((sNdsListRecordsFull != 0u) || (sNdsListRecordsUsed >= NDS_LIST_RECORDS))
    {
        sNdsListRecordsFull = sNdsRendererHardwareFrameSerial + 1u;
        return FALSE;
    }
    memset(&sNdsListRecording, 0, sizeof(sNdsListRecording));
    sNdsListRecording.key[0] = key[0];
    sNdsListRecording.key[1] = key[1];
    sNdsListRecording.lane = 4u;
    sNdsListRecording.alpha_test = NDS_ENTRY_PARTS_NO_ALPHA_TEST;
    sNdsListRecording.open = TRUE;
    return TRUE;
}

/* `drew` FALSE: the owner declined, another draws the list. */
void ndsRendererListRecordClose(u32 drew, u32 state)
{
    NDSListRecord *record;
    u32 way;

    if (sNdsListRecording.open == FALSE)
    {
        return;
    }
    sNdsListRecording.open = FALSE;
    if ((drew == FALSE) || (sNdsListRecording.failed != FALSE) ||
        (sNdsListRecording.calls == 0u))
    {
        /* Without one call the owner culled the list, or draws past the
         * emitter: a record would show nothing for good. */
#if NDS_TICK_HUD
        gNdsListRecordFails++;
#endif
        return;
    }
    /* A key that has a record comes here when its image was evicted: the new
     * one takes the way, the old words stay as they are. */
    way = ndsRendererListRecordWay(sNdsListRecording.key);
    record = &sNdsListRecords[sNdsListRecordsUsed];
    record->key[0] = sNdsListRecording.key[0];
    record->key[1] = sNdsListRecording.key[1];
    record->state = state;
    record->first_word = (u16)sNdsListWordsUsed;
    record->word_count = (u16)sNdsListRecording.words;
    record->first_texture = (u8)sNdsListTexturesUsed;
    record->texture_count = (u8)sNdsListRecording.textures;
    record->triangle_count = (u8)sNdsListRecording.triangle_count;
    record->alpha_test = (u8)sNdsListRecording.alpha_test;
    /* For a DMA; a list begins on a cache line of its own. */
    DC_FlushRange(&sNdsListWords[sNdsListWordsUsed], sNdsListRecording.words * 4u);
    sNdsListRecordOf[way] = (u8)sNdsListRecordsUsed++;
    sNdsListTexturesUsed += sNdsListRecording.textures;
    sNdsListWordsUsed = (sNdsListWordsUsed + sNdsListRecording.words + 7u) & ~7u;
#if NDS_TICK_HUD
    gNdsListRecordMakes++;
    if (sNdsListWordsUsed > gNdsListRecordWordsHighWater)
    {
        gNdsListRecordWordsHighWater = sNdsListWordsUsed;
    }
#endif
}

/* One command of the open list; its parameters follow it (ndsListParameter). */
static inline void ndsListCommand(u32 command)
{
    if (sNdsListRecording.lane == 4u)
    {
        sNdsListRecording.packed =
            &sNdsListWords[sNdsListWordsUsed + sNdsListRecording.words++];
        *sNdsListRecording.packed = 0u;
        sNdsListRecording.lane = 0u;
    }
    *sNdsListRecording.packed |= command << (8u * sNdsListRecording.lane++);
}

static inline void ndsListParameter(u32 parameter)
{
    sNdsListWords[sNdsListWordsUsed + sNdsListRecording.words++] = parameter;
}

/* One emit into the open list. `colors`, `tex`, `xy` and `z` are its vertices'
 * words. A vertex that shares a coordinate with the one before it needs one
 * parameter instead of two. */
static void ndsRendererListRecordEmit(
    const u16 *indices, u32 corner_count, u32 triangle_count, u32 textured,
    u32 poly_fmt, const u32 *colors, const u32 *tex, const u32 *xy, const s32 *z,
    const NDSRendererStats *stats)
{
    u32 format = 0u;
    u32 palette = 0u;
    u32 color = 0u;
    u32 last_xy = 0u;
    u32 last_z = 0u;
    u32 corner;

    /* At most two words a corner's commands and four parameters. */
    if ((sNdsListWordsUsed + sNdsListRecording.words + 8u + (corner_count * 5u) >
         NDS_LIST_RECORD_POOL) ||
        (sNdsListTexturesUsed + sNdsListRecording.textures >=
         NDS_LIST_RECORD_TEXTURES))
    {
        sNdsListRecordsFull = sNdsRendererHardwareFrameSerial + 1u;
        sNdsListRecording.failed = TRUE;
        return;
    }
    if ((sNdsListRecording.triangle_count + triangle_count > 0xffu) ||
        (ndsRendererHardwareFogStateKey(stats) != 0u))
    {
        sNdsListRecording.failed = TRUE;
        return;
    }
    if (textured != 0u)
    {
        const NDSRendererHardwareTextureCacheEntry *const entry =
            sNdsRendererHardwareActiveTextureEntry;
        const u32 slot = (entry != NULL) ?
            (u32)(entry - sNdsRendererHardwareTextureCache) : 0xffffffffu;
        const gl_texture_data *image;
        NDSListTexture *texture;

        if ((slot >= NDS_RENDERER_HW_TEXTURE_CACHE_COUNT) ||
            (entry->ready == FALSE) || (entry->name <= 0) ||
            NDS_FTR_CARVE_IS_NAME(entry->name) ||
            ((u32)entry->name != sNdsRendererHardwareBoundTextureName))
        {
            sNdsListRecording.failed = TRUE;
            return;
        }
        image = (const gl_texture_data *)glGlobalData.texturePtrs.data[entry->name];
        format = image->texFormat;
        palette = ndsRendererEntryPartPalette(image);
        texture = &sNdsListTextures[sNdsListTexturesUsed + sNdsListRecording.textures++];
        texture->generation = entry->key_generation;
        texture->slot = (u16)slot;
        texture->name = (u16)entry->name;
    }
    ndsListCommand(REG2ID(GFX_TEX_FORMAT));
    ndsListParameter(format);
    ndsListCommand(REG2ID(GFX_PAL_FORMAT));
    ndsListParameter(palette);
    ndsListCommand(REG2ID(GFX_POLY_FORMAT));
    ndsListParameter(poly_fmt);
    ndsListCommand(REG2ID(GFX_BEGIN));
    ndsListParameter(GL_TRIANGLES);
    for (corner = 0u; corner < corner_count; corner++)
    {
        const u32 k = indices[corner];
        const u32 zz = (u32)z[k] & 0xffffu;
        const u32 differ = xy[k] ^ last_xy;

        if ((corner == 0u) || (colors[k] != color))
        {
            color = colors[k];
            ndsListCommand(REG2ID(GFX_COLOR));
            ndsListParameter(color);
        }
        if (textured != 0u)
        {
            ndsListCommand(REG2ID(GFX_TEX_COORD));
            ndsListParameter(tex[k]);
        }
        if ((corner != 0u) && (zz == last_z))
        {
            ndsListCommand(REG2ID(GFX_VERTEX_XY));
            ndsListParameter(xy[k]);
        }
        else if ((corner != 0u) && ((differ & 0xffff0000u) == 0u))
        {
            ndsListCommand(REG2ID(GFX_VERTEX_XZ));
            ndsListParameter((xy[k] & 0xffffu) | (zz << 16));
        }
        else if ((corner != 0u) && ((differ & 0xffffu) == 0u))
        {
            ndsListCommand(REG2ID(GFX_VERTEX_YZ));
            ndsListParameter((xy[k] >> 16) | (zz << 16));
        }
        else
        {
            ndsListCommand(REG2ID(GFX_VERTEX16));
            ndsListParameter(xy[k]);
            ndsListParameter(zz);
        }
        last_xy = xy[k];
        last_z = zz;
    }
    sNdsListRecording.alpha_test =
        ((stats->othermode_l & NDS_RENDERER_ALPHA_COMPARE_MASK) ==
         NDS_RENDERER_ALPHA_COMPARE_THRESHOLD) ?
            ((stats->blend_color & 0xffu) >> 4) : NDS_ENTRY_PARTS_NO_ALPHA_TEST;
    sNdsListRecording.triangle_count += triangle_count;
}

/* A record's list under the draw's matrices. */
void __attribute__((target("arm")))
ndsRendererListRecordDraw(const NDSListRecord *record,
                          const struct NDSEntryPartDraw *draw)
{
    const u32 *word = &sNdsListWords[record->first_word];
    const NDSListTexture *texture = &sNdsListTextures[record->first_texture];
    u32 left = record->word_count;
    u32 i;

    if (left == 0u)
    {
        return;
    }
    for (i = record->texture_count; i != 0u; i--, texture++)
    {
        sNdsRendererHardwareTextureCache[texture->slot].last_used_frame =
            sNdsRendererHardwareFrameSerial + 1u;
    }
    ndsRendererEntryPartLoadProjection(draw);
    ndsRendererHardwareFighterSetMatrixMode(GL_MODELVIEW);
    ndsRendererHardwareFighterLoadModelviewWorldScaled(draw->modelview);
    do
    {
        GFX_FIFO = *word++;
    } while (--left != 0u);
    sNdsEntryPartsAlphaTest = record->alpha_test;
#if NDS_TICK_HUD
    gNdsListRecordDraws++;
#endif
}

static sb32 ndsNativeItemWave1Emit(
    const s16 *verts, const u32 *colors, const u16 *indices,
    u32 vertex_count, u32 triangle_count, u32 corner_count,
    const NDSRendererConfig *config, NDSRendererStats *stats,
    NDSRendererTraversalState *state,
    volatile u32 *submit_step, volatile u32 *alpha_witness)
{
    /* Per vertex, not per corner: the COLOR, TEX_COORD and VTX_16 words a
     * corner sends depend only on its vertex and this group's state, and the
     * corners name each vertex about twice. */
    u32 color_words[24];
    u32 tex_words[24];
    u32 xy_words[24];
    s32 z_words[24];
    NDSRendererInputVertex vertex0;
    const NDSRendererTileState *tile;
    u32 material_color;
    u32 use_material;
    u32 use_texture;
    u32 use_vertex;
    u32 poly_alpha;
    u32 poly_fmt;
    u32 generation;
    s32 texture_offset;
    u32 corner;
    u32 i;
#if defined(NDS_LAB_FOURCPU_SWEEP) && NDS_LAB_FOURCPU_SWEEP
    u32 lab_mark = cpuGetTiming();
#endif

    if ((verts == NULL) || (colors == NULL) || (indices == NULL) ||
        (config == NULL) || (stats == NULL) || (state == NULL) ||
        (submit_step == NULL) || (alpha_witness == NULL) ||
        (vertex_count == 0u) || (vertex_count > 24u))
    {
        if (submit_step != NULL)
        {
            *submit_step = 4u;
        }
        return FALSE;
    }
    sNdsListRecording.calls++;
    vertex0 = (NDSRendererInputVertex){
        verts[0], verts[1], verts[2], verts[3], verts[4],
        colors[0] >> 24, colors[0] >> 16, colors[0] >> 8, colors[0]
    };

    NDS_FIGHTER_PACKET_DMA_WAIT();
    ndsRendererHardwareEndBatch();
    /* Some baked item runs are source-untextured.  Beam Sword joint 1 is the
     * first natural witness: its source DL explicitly issues G_TEXTURE off and
     * combines SHADE only.  Requiring a texture bind here rejects that valid
     * run even though there is deliberately no image to bind.  Match the
     * generic native prepare path: bind only when the decoded source state
     * actually uses a texture, and submit an untextured DS batch otherwise. */
    use_texture = (ndsRendererHardwareUseTexture(stats) != FALSE) ? TRUE : FALSE;
    NDS_LAB_BAKED_ADD(6, lab_mark);
    NDS_LAB_BAKED_MARK(lab_mark);
    if ((use_texture != FALSE) &&
        (ndsRendererHardwareBindTextureOwnerMemo(
             ndsNativeItemWave1TexMemoFor((u32)(uintptr_t)verts, stats),
             (u32)(uintptr_t)verts, stats, config, state) == FALSE))
    {
        *submit_step = 3u;
        return FALSE;
    }

    NDS_LAB_BAKED_ADD(7, lab_mark);
    NDS_LAB_BAKED_MARK(lab_mark);
    material_color = ndsRendererHardwareColorSource(stats);
    use_material = ndsRendererHardwareUseMaterialColor(stats);
    use_vertex = ndsRendererHardwareUseVertexColor(stats);
    poly_alpha = ndsRendererHardwareAlpha(stats, &vertex0);
    tile = &stats->texture_tiles[ndsRendererActiveTextureTile(stats)];
    texture_offset = ndsRendererHardwareTextureFilterOffset(stats);
    *alpha_witness = poly_alpha;

    if (poly_alpha != 0u)
    {
        NDS_LAB_BAKED_ADD(6, lab_mark);
        NDS_LAB_BAKED_MARK(lab_mark);
        generation = (sNdsNativeItemWave1MatrixGeneration != 0u) ?
            sNdsNativeItemWave1MatrixGeneration :
            ndsRendererNextMatrixGeneration();
        ndsRendererLoadHardwareSplitMatrices(
            config->initial_projection, config->initial_modelview, generation);
        NDS_LAB_BAKED_ADD(8, lab_mark);
        NDS_LAB_BAKED_MARK(lab_mark);
        poly_fmt = ndsRendererHardwarePolyFmt(stats, poly_alpha);
        ndsRendererHardwareBeginTriangleBatch(
            stats, use_texture,
            (use_texture != FALSE) ? sNdsRendererHardwareBoundTextureName : 0u,
            poly_fmt, sNdsRendererHardwareMatrixMode, generation);
        NDS_LAB_BAKED_ADD(9, lab_mark);
        NDS_LAB_BAKED_MARK(lab_mark);
        for (i = 0u; i < vertex_count; i++)
        {
            const s16 *v = &verts[i * 5u];
            const u32 rgba = colors[i];
            const NDSRendererInputVertex vtx = {
                v[0], v[1], v[2], v[3], v[4],
                rgba >> 24, rgba >> 16, rgba >> 8, rgba
            };
            const v16 x = ndsRendererHardwareVertexCoord(v[0], TRUE);
            const v16 y = ndsRendererHardwareVertexCoord(v[1], TRUE);

            /* The words glColor, glTexCoord2t16 and glVertex3v16 write. */
            color_words[i] = (u32)ndsRendererHardwarePackedVertexColor(
                stats, &vtx, material_color, use_material, use_vertex,
                0u, FALSE, 0u);
            if (use_texture != FALSE)
            {
                tex_words[i] = TEXTURE_PACK(
                    ndsRendererHardwareTexCoord(v[3], stats->texture_scale_s,
                        tile->uls, texture_offset),
                    ndsRendererHardwareTexCoord(v[4], stats->texture_scale_t,
                        tile->ult, texture_offset));
            }
            xy_words[i] = (u32)((y << 16) | (x & 0xFFFF));
            z_words[i] = ndsRendererHardwareVertexCoord(v[2], TRUE);
        }
        for (corner = 0u; corner < corner_count; corner++)
        {
            const u32 k = indices[corner];

            GFX_COLOR = color_words[k];
            if (use_texture != FALSE)
            {
                GFX_TEX_COORD = tex_words[k];
            }
            GFX_VERTEX16 = xy_words[k];
            GFX_VERTEX16 = (u32)z_words[k];
        }
        for (i = 0u; i < triangle_count; i++)
        {
            ndsRendererProfileRecordHardwareTriangle();
        }
        stats->hardware_triangle_count += triangle_count;
        stats->hardware_zbuffer_triangle_count += triangle_count;
        stats->hardware_vertex_count += corner_count;
        sNdsRendererHardwareSubmitted = TRUE;
        if (sNdsListRecording.open != FALSE)
        {
            ndsRendererListRecordEmit(indices, corner_count, triangle_count,
                                      use_texture, poly_fmt, color_words,
                                      tex_words, xy_words, z_words, stats);
        }
        NDS_LAB_BAKED_ADD(10, lab_mark);
        NDS_LAB_BAKED_MARK(lab_mark);
    }
    ndsRendererHardwareEndBatch();
    NDS_LAB_BAKED_ADD(11, lab_mark);
    return TRUE;
}

#endif
