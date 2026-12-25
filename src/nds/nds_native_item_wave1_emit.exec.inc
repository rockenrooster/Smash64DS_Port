/* Shared fixed-geometry submit primitive of the native owners. TEXTUAL INCLUDE
 * ONLY. State/material ownership remains in the per-item executors; this helper
 * only converts an already-baked vertex/index packet into DS GX triangles under
 * the supplied traversal state. */
#if NDS_RENDERER_HW_TRIANGLES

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

/* A native owner's triangles from its vertices' words, under `config`'s
 * matrices and with `poly_fmt`, and into the record that is open. `tex`
 * NULL: untextured, else with the bound picture. `generation` names the
 * matrices, 0: their own. The caller ends the batch.
 *
 * A picture with soft edges takes a number of its own, whatever `poly_fmt` has:
 * the DS draws nothing translucent over something translucent of the same
 * number, and a fire is several such pictures over each other. */
static void __attribute__((noinline)) ndsRendererNativeTriangles(
    const u16 *indices, u32 triangle_count, const u32 *colors, const u32 *tex,
    const u32 *xy, const s32 *z, u32 poly_fmt, u32 generation,
    const NDSRendererConfig *config, NDSRendererStats *stats)
{
    const u32 textured = (tex != NULL) ? TRUE : FALSE;
    const u32 corner_count = triangle_count * 3u;
    const u32 name = sNdsRendererHardwareBoundTextureName;
    u32 i;
#if defined(NDS_LAB_FOURCPU_SWEEP) && NDS_LAB_FOURCPU_SWEEP
    u32 lab_mark = cpuGetTiming();
#endif

    if ((textured != FALSE) && (name != 0u) && !NDS_FTR_CARVE_IS_NAME(name) &&
        (ndsRendererTextureIsSoft(
             ((const gl_texture_data *)glGlobalData.texturePtrs.data[name])
                 ->texFormat) != FALSE))
    {
        poly_fmt = (poly_fmt & ~(u32)POLY_ID(NDS_RENDERER_POLY_ID_MASK)) |
            POLY_ID(ndsRendererNextPolyId());
    }
    if (generation == 0u)
    {
        generation = ndsRendererNextMatrixGeneration();
    }
    ndsRendererLoadHardwareSplitMatrices(
        config->initial_projection, config->initial_modelview, generation);
    NDS_LAB_BAKED_ADD(8, lab_mark);
    NDS_LAB_BAKED_MARK(lab_mark);
    ndsRendererHardwareBeginTriangleBatch(
        stats, textured,
        (textured != FALSE) ? sNdsRendererHardwareBoundTextureName : 0u,
        poly_fmt, sNdsRendererHardwareMatrixMode, generation);
    NDS_LAB_BAKED_ADD(9, lab_mark);
    NDS_LAB_BAKED_MARK(lab_mark);
    for (i = 0u; i < corner_count; i++)
    {
        const u32 k = indices[i];

        if (textured != FALSE)
        {
            ndsGxsCorner(colors[k], tex[k], xy[k], (u32)z[k]);
        }
        else
        {
            ndsGxsCornerOne(NDS_GX_CMD_COLOR, colors[k], xy[k], (u32)z[k]);
        }
    }
    for (i = 0u; i < triangle_count; i++)
    {
        ndsRendererProfileRecordHardwareTriangle();
    }
    stats->hardware_triangle_count += triangle_count;
    stats->hardware_vertex_count += corner_count;
    sNdsRendererHardwareSubmitted = TRUE;
    if (sNdsListRecording.open != FALSE)
    {
        ndsRendererListRecordEmit(indices, corner_count, triangle_count,
                                  textured, poly_fmt, colors, tex, xy, z, stats);
    }
    NDS_LAB_BAKED_ADD(10, lab_mark);
}

/* THE FLASH OF AN ITEM WHOSE TIME IS UP: Link's bomb, the Bob-omb, the hammer
 * (itDisplayColAnimOPA and XLU, it/itdisplay.c:236-315). The item's animation
 * gives a colour, and the second cycle of these lists' combiner mixes it in
 * behind the texture and the light: (ENV - COMBINED) * ENV_ALPHA + COMBINED. The
 * DS has no second cycle, but it blends: the same triangles come once more,
 * without the texture, in that colour and with that alpha, and only where the
 * depth is their own, so the texture's holes stay holes. Until 2026-12-25 the
 * colour came as far as `stats` and was not used.
 *
 * Dedede's Waddle Doo blinks before its beam in the same way, but goes out as an
 * entry part (ndsRendererEntryPartFlash). */
static s32 ndsNativeFlashCombine(u32 w0, u32 w1)
{
    return ((((w0 >> 5) & 0x0fu) == NDS_RENDERER_CCMUX_ENVIRONMENT) &&
            (((w1 >> 24) & 0x0fu) == NDS_RENDERER_CCMUX_COMBINED) &&
            ((w0 & 0x1fu) == NDS_RENDERER_CCMUX_ENV_ALPHA) &&
            (((w1 >> 6) & 0x07u) == NDS_RENDERER_CCMUX_COMBINED)) ? TRUE : FALSE;
}

/* The second pass's alpha for ENV's, 0: none. The DS takes (alpha + 1) / 32 of a
 * translucent polygon, the RDP (alpha + its top bit) / 256 of ENV. */
static u32 ndsNativeFlashAlpha(u32 env_color)
{
    const u32 env = env_color & 0xffu;
    const u32 alpha = (env + (env >> 7) + 4u) >> 3;

    return (alpha < 2u) ? 0u : (alpha > 31u) ? 30u : alpha - 1u;   /* 31 were opaque */
}

static u32 ndsNativeItemFlashAlpha(const NDSRendererStats *stats)
{
    return ((stats->texture_combine_count != 0u) &&
            (ndsRendererHardwareUseSecondCycle(stats) != FALSE) &&
            (ndsNativeFlashCombine(stats->texture_combine_w0,
                                   stats->texture_combine_w1) != FALSE)) ?
        ndsNativeFlashAlpha(stats->env_color) : 0u;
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
    s32 texture_offset;
    u32 i;
#if defined(NDS_LAB_FOURCPU_SWEEP) && NDS_LAB_FOURCPU_SWEEP
    u32 lab_mark = cpuGetTiming();
#endif

    if ((verts == NULL) || (colors == NULL) || (indices == NULL) ||
        (config == NULL) || (stats == NULL) || (state == NULL) ||
        (submit_step == NULL) || (alpha_witness == NULL) ||
        (vertex_count == 0u) || (vertex_count > 24u) ||
        (corner_count != triangle_count * 3u))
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
    if (use_texture != FALSE)
    {
        sb32 bound;

        sNdsRendererHardwareSoftEdges = 1u;
        bound = ndsRendererHardwareBindTextureOwnerMemo(
            ndsNativeItemWave1TexMemoFor((u32)(uintptr_t)verts, stats),
            (u32)(uintptr_t)verts, stats, config, state);
        sNdsRendererHardwareSoftEdges = 0u;
        if (bound == FALSE)
        {
            *submit_step = 3u;
            return FALSE;
        }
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
    sNdsListRecording.faded |= (poly_alpha == 0u) ? 1u : 0u;

    if (poly_alpha != 0u)
    {
        const u32 poly_fmt = ndsRendererHardwarePolyFmt(stats, poly_alpha);
        /* Something translucent leaves no depth to find again. */
        const u32 flash = (poly_alpha == 31u) ? ndsNativeItemFlashAlpha(stats) : 0u;
        const u32 generation = ((flash != 0u) &&
                                (sNdsNativeItemWave1MatrixGeneration == 0u)) ?
            ndsRendererNextMatrixGeneration() : sNdsNativeItemWave1MatrixGeneration;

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
        NDS_LAB_BAKED_ADD(6, lab_mark);
        ndsRendererNativeTriangles(indices, triangle_count, color_words,
                                   (use_texture != FALSE) ? tex_words : NULL,
                                   xy_words, z_words, poly_fmt, generation,
                                   config, stats);
        stats->hardware_zbuffer_triangle_count += triangle_count;
        if (flash != 0u)
        {
            const u32 color = RGB15(stats->env_color >> 27,
                                    (stats->env_color >> 19) & 0x1fu,
                                    (stats->env_color >> 11) & 0x1fu);

            for (i = 0u; i < vertex_count; i++)
            {
                color_words[i] = color;
            }
            ndsRendererNativeTriangles(
                indices, triangle_count, color_words, NULL, xy_words, z_words,
                (poly_fmt & POLY_CULL_NONE) | POLY_ALPHA(flash) |
                    NDS_POLY_DEPTH_EQUAL | POLY_ID(ndsRendererNextPolyId()),
                generation, config, stats);
            stats->hardware_zbuffer_triangle_count += triangle_count;
        }
        NDS_LAB_BAKED_MARK(lab_mark);
    }
    ndsRendererHardwareEndBatch();
    NDS_LAB_BAKED_ADD(11, lab_mark);
    return TRUE;
}

#endif
