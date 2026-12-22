/* Source EFCommonEffects1 DamageSlash native GX owner.  TEXTUAL INCLUDE ONLY.
 *
 * File 83 roots 0x75A0/0x7668 are the two drawable children of
 * dEFManagerDamageSlashEffectDesc.  The generated packet owns their immutable
 * quad geometry, fixed TLUT and fixed display-list state.  The source MObj is
 * still authoritative for its animated CURRENT_IMAGE, PRIM and light colours;
 * the adapter snapshots that live state and this owner applies it at the exact
 * segment-E position in the source command stream.
 *
 * No display-list scan, generic list executor or software rasterizer is used.
 */
#if NDS_RENDERER_HW_TRIANGLES

volatile u32 gNdsDamageSlashRootMask;
volatile u32 gNdsDamageSlashEffectsSeen;
volatile u32 gNdsDamageSlashEffectsRejected;
volatile u32 gNdsDamageSlashCandidateStep;
volatile u32 gNdsDamageSlashSnapshotFailCount;
volatile u32 gNdsDamageSlashDrawCount;
volatile u32 gNdsDamageSlashSubmitFailCount;
volatile u32 gNdsDamageSlashSubmitStep;
volatile u32 gNdsDamageSlashAlphaZeroCount;
volatile u32 gNdsDamageSlashTriangleDrawCount;
volatile u32 gNdsDamageSlashTexturePrepareCount;
volatile u32 gNdsDamageSlashTexturePrepareFailCount;
volatile u32 gNdsDamageSlashTextureUpdateCount;
volatile u32 gNdsDamageSlashTextureBindCount;
volatile u32 gNdsDamageSlashBadImageCount;
extern volatile u32 gNdsRendererTextureScratchDamageSlashBytesHighWater;

static u32 sNdsDamageSlashTextureNames[NDS_NATIVE_DAMAGE_SLASH_TEXTURE_COUNT];
static u32 sNdsDamageSlashTextureGeneration;

#define NDS_DAMAGE_SLASH_MATERIAL_EFFECTS \
    (NDS_RENDERER_NATIVE_MATERIAL_LIGHT1 | \
     NDS_RENDERER_NATIVE_MATERIAL_LIGHT2 | \
     NDS_RENDERER_NATIVE_MATERIAL_PRIM | \
     NDS_RENDERER_NATIVE_MATERIAL_CURRENT_IMAGE)

typedef struct NDSDamageSlashTextureFill
{
    const NDSRendererConfig *config;
    const u8 *source;
    u32 source_width;
    u32 source_height;
    u32 upload_width;
    u32 upload_height;
    u32 mirror_s;
} NDSDamageSlashTextureFill;

NDS_RENDERER_COLD static s32 ndsDamageSlashTextureFill(u8 *pixels, u32 bytes, void *user_data)
{
    const NDSDamageSlashTextureFill *fill =
        (const NDSDamageSlashTextureFill *)user_data;
    u32 expected;
    u32 x;
    u32 y;

    if ((pixels == NULL) || (fill == NULL) || (fill->config == NULL) ||
        (fill->source == NULL) || (fill->source_width == 0u) ||
        (fill->source_height == 0u) || (fill->upload_width == 0u) ||
        (fill->upload_height == 0u) ||
        ((fill->upload_width * fill->upload_height) & 1u) != 0u)
    {
        return FALSE;
    }
    expected = (fill->upload_width * fill->upload_height) >> 1;
    if (bytes < expected)
    {
        return FALSE;
    }
    memset(pixels, 0, bytes);
    for (y = 0u; y < fill->upload_height; y++)
    {
        u32 source_y = (y < fill->source_height) ?
            y : (fill->source_height - 1u);

        for (x = 0u; x < fill->upload_width; x++)
        {
            u32 source_x = x;
            u32 dst = ((y * fill->upload_width) + x) >> 1;
            u32 index;

            if (fill->mirror_s != 0u)
            {
                u32 period = x / fill->source_width;

                source_x = x % fill->source_width;
                if ((period & 1u) != 0u)
                {
                    source_x = fill->source_width - 1u - source_x;
                }
            }
            else if (source_x >= fill->source_width)
            {
                source_x = fill->source_width - 1u;
            }
            index = ndsRendererReadTexturePackedNibble(
                fill->config, fill->source,
                (source_y * fill->source_width) + source_x,
                NDS_RENDERER_HW_TEXTURE_FMT_CI,
                NDS_RENDERER_HW_TEXTURE_SIZ_4B);
            if ((x & 1u) != 0u)
            {
                pixels[dst] = (u8)((pixels[dst] & 0x0fu) | (index << 4));
            }
            else
            {
                pixels[dst] = (u8)((pixels[dst] & 0xf0u) | index);
            }
        }
    }
    return TRUE;
}

/*
 * M1: make the complete 13-frame MaterialAnim texture set resident before the
 * first battle presentation.  The source frames total 10,752 bytes in DS
 * PAL16 form (8 x 32x64 plus 5 x 32x32).  DamageSlash can therefore select a
 * texture name from CURRENT_IMAGE at draw time without touching the texture
 * allocator, refilling scratch, or issuing glTexImage2D in the effect pass.
 */
NDS_RENDERER_COLD s32 ndsRendererHardwarePrepareDamageSlashTextures(void)
{
    const void *asset_view = NULL;
    const u8 *asset_base;
    u32 asset_bytes = 0u;
    NDSRendererConfig config;
    u32 slot;

    /* Keep the retired hot-path diagnostics link-visible.  M1 requires these
     * to read exactly zero after scene preparation: any later non-zero value
     * would prove that per-hit upload/scratch work returned. */
    gNdsDamageSlashTextureUpdateCount = 0u;
#if NDS_TICK_HUD
    gNdsRendererTextureScratchDamageSlashBytesHighWater = 0u;
#endif
    memset(&config, 0, sizeof(config));
    config.texture_data_layout = NDS_RENDERER_TEXTURE_DATA_O2R_WORD_SWAPPED;

    if (ndsRelocGetLoadedAssetView(
            NDS_NATIVE_DAMAGE_SLASH_ASSET, &asset_view, &asset_bytes) == FALSE)
    {
        gNdsDamageSlashTexturePrepareFailCount++;
        return FALSE;
    }
    asset_base = (const u8 *)asset_view;
    memset(sNdsDamageSlashTextureNames, 0,
           sizeof(sNdsDamageSlashTextureNames));
    sNdsDamageSlashTextureGeneration = gNdsTaskmanHeapGeneration;

    for (slot = 0u; slot < NDS_NATIVE_DAMAGE_SLASH_TEXTURE_COUNT; slot++)
    {
        const u8 *shape = sNdsDamageSlashTextureShape[slot];
        u32 offset = sNdsDamageSlashTextureOffsets[slot];
        u32 source_bytes = ((u32)shape[0] * shape[1]) >> 1;
        NDSDamageSlashTextureFill fill;

        if ((offset > asset_bytes) || (source_bytes > asset_bytes - offset))
        {
            gNdsDamageSlashTexturePrepareFailCount++;
            return FALSE;
        }
        fill.config = &config;
        fill.source = asset_base + offset;
        fill.source_width = shape[0];
        fill.source_height = shape[1];
        fill.upload_width = shape[2];
        fill.upload_height = shape[3];
        fill.mirror_s = shape[4];
        if (ndsRendererHardwarePrepareIFCommonPal16Atlas(
                fill.upload_width, fill.upload_height,
                sNdsDamageSlashPalette, ndsDamageSlashTextureFill, &fill,
                &sNdsDamageSlashTextureNames[slot]) == FALSE)
        {
            gNdsDamageSlashTexturePrepareFailCount++;
            return FALSE;
        }
        gNdsDamageSlashTexturePrepareCount++;
    }
    return TRUE;
}

static s32 ndsDamageSlashEnsureTexture(
    const u8 *asset_base, u32 asset_bytes, u32 child, u32 slot,
    const NDSRendererConfig *config)
{
    (void)asset_bytes;
    if ((asset_base == NULL) || (config == NULL) || (child > 1u) ||
        (slot >= NDS_NATIVE_DAMAGE_SLASH_TEXTURE_COUNT))
    {
        return FALSE;
    }
    return ((sNdsDamageSlashTextureGeneration == gNdsTaskmanHeapGeneration) &&
            (sNdsDamageSlashTextureNames[slot] != 0u)) ? TRUE : FALSE;
}

static s32 ndsDamageSlashTextureSlot(
    const u8 *asset_base, u32 asset_bytes, u32 child,
    const void *image_ptr, u32 *slot_out)
{
    uintptr_t base;
    uintptr_t image;
    u32 offset;
    u32 first;
    u32 end;
    u32 i;

    if ((asset_base == NULL) || (image_ptr == NULL) || (slot_out == NULL) ||
        (child > 1u))
    {
        return FALSE;
    }
    base = (uintptr_t)asset_base;
    image = (uintptr_t)image_ptr;
    if ((image < base) || ((image - base) >= asset_bytes))
    {
        return FALSE;
    }
    offset = (u32)(image - base);
    first = (child == 0u) ? NDS_NATIVE_DAMAGE_SLASH_CHILD0_TEXTURE_FIRST :
        NDS_NATIVE_DAMAGE_SLASH_CHILD1_TEXTURE_FIRST;
    end = (child == 0u) ? NDS_NATIVE_DAMAGE_SLASH_CHILD0_TEXTURE_END :
        NDS_NATIVE_DAMAGE_SLASH_CHILD1_TEXTURE_END;
    for (i = first; i < end; i++)
    {
        if (sNdsDamageSlashTextureOffsets[i] == offset)
        {
            *slot_out = i;
            return TRUE;
        }
    }
    return FALSE;
}

static s32 ndsDamageSlashBindTexture(
    u32 child, u32 slot, NDSRendererStats *stats,
    NDSRendererTraversalState *state)
{
    const u8 *shape;
    const NDSRendererTileState *tile;
    u32 name;
    u32 params;

    if ((child > 1u) || (slot >= NDS_NATIVE_DAMAGE_SLASH_TEXTURE_COUNT) ||
        (stats == NULL) || (state == NULL))
    {
        return FALSE;
    }
    name = sNdsDamageSlashTextureNames[slot];
    if (name == 0u)
    {
        return FALSE;
    }
    shape = sNdsDamageSlashTextureShape[slot];
    tile = &stats->texture_tiles[ndsRendererActiveTextureTile(stats)];
    params = ndsRendererHardwareTextureParams(
        stats, tile, shape[2], shape[3]);
    ndsRendererHardwareBindTextureName(stats, name);
    ndsRendererHardwareApplyTextureParams(
        ndsRendererHardwareMergeTextureParams(params));
    sNdsRendererHardwareActiveTextureEntry = NULL;
    stats->hardware_texture_ready_count++;
    stats->hardware_texture_format = NDS_RENDERER_HW_TEXTURE_FMT_CI;
    stats->hardware_texture_width = tile->width;
    stats->hardware_texture_height = tile->height;
    state->texture_prepare_valid = TRUE;
    state->texture_prepare_enabled = TRUE;
    state->texture_prepare_name = name;
    state->texture_prepare_scale_s = stats->texture_scale_s;
    state->texture_prepare_scale_t = stats->texture_scale_t;
    state->texture_prepare_origin_s = tile->uls;
    state->texture_prepare_origin_t = tile->ult;
    state->texture_prepare_offset = ndsRendererHardwareTextureFilterOffset(stats);
    state->texture_prepare_vertex_flags |=
        NDS_RENDERER_VERTEX_CONTEXT_USE_TEXTURE;
    ndsRendererProfileRecordTexturePrepare();
    gNdsDamageSlashTextureBindCount++;
    return TRUE;
}

/* M1 admission is all-or-nothing for the two DamageSlash children.  The
 * camera loop may execute the source proc only when this native path has made
 * no GX writes, so validate every draw-time input that can still reject a
 * resident-texture submit before either child is emitted. */
sb32 ndsRendererPreflightNativeDamageSlash(
    const void *asset_base_ptr, u32 asset_bytes, u32 root_offset,
    const NDSRendererNativeMaterial *material,
    const NDSRendererConfig *config)
{
    const u8 *asset_base = (const u8 *)asset_base_ptr;
    u32 child;
    u32 texture_slot;

    if ((asset_base == NULL) || (material == NULL) || (config == NULL) ||
        (config->initial_projection == NULL) ||
        (config->initial_modelview == NULL) ||
        (asset_bytes < NDS_NATIVE_DAMAGE_SLASH_PALETTE_END) ||
        (root_offset > asset_bytes) ||
        (NDS_NATIVE_DAMAGE_SLASH_DL_BYTES > asset_bytes - root_offset) ||
        (material->effects != NDS_DAMAGE_SLASH_MATERIAL_EFFECTS))
    {
        return FALSE;
    }
    if (root_offset == NDS_NATIVE_DAMAGE_SLASH_ROOT0)
    {
        child = 0u;
    }
    else if (root_offset == NDS_NATIVE_DAMAGE_SLASH_ROOT1)
    {
        child = 1u;
    }
    else
    {
        return FALSE;
    }

    if ((ndsDamageSlashTextureSlot(
             asset_base, asset_bytes, child,
             (const void *)(uintptr_t)material->current_image,
             &texture_slot) == FALSE) ||
        (sNdsDamageSlashTextureGeneration != gNdsTaskmanHeapGeneration) ||
        (sNdsDamageSlashTextureNames[texture_slot] == 0u))
    {
        return FALSE;
    }
    return TRUE;
}

sb32 ndsRendererSubmitNativeDamageSlash(
    const void *asset_base_ptr, u32 asset_bytes, u32 root_offset,
    const NDSRendererNativeMaterial *material,
    const NDSRendererConfig *config, NDSRendererStats *stats)
{
    const u8 *asset_base = (const u8 *)asset_base_ptr;
    const s16 *flat_vertices;
    const void *palette;
    NDSRendererTraversalState state;
    NDSRendererInputVertex vertices[NDS_NATIVE_DAMAGE_SLASH_VERTEX_COUNT];
    const NDSRendererTileState *tile;
    u32 child;
    u32 material_color;
    u32 use_material;
    u32 use_vertex;
    u32 poly_alpha;
    u32 generation;
    u32 texture_slot;
    s32 texture_offset;
    u32 corner;
    u32 i;
    NDSFxQuadMemo *memo;
    u32 key[2];
    u32 colors[NDS_NATIVE_DAMAGE_SLASH_VERTEX_COUNT];
    u32 tex[NDS_NATIVE_DAMAGE_SLASH_VERTEX_COUNT];

    if ((asset_base == NULL) || (material == NULL) || (config == NULL) ||
        (stats == NULL) || (config->initial_projection == NULL) ||
        (config->initial_modelview == NULL))
    {
        gNdsDamageSlashSubmitStep = 1u;
        return FALSE;
    }
    if ((asset_bytes < NDS_NATIVE_DAMAGE_SLASH_PALETTE_END) ||
        (root_offset + NDS_NATIVE_DAMAGE_SLASH_DL_BYTES > asset_bytes))
    {
        gNdsDamageSlashSubmitStep = 2u;
        return FALSE;
    }
    if (root_offset == NDS_NATIVE_DAMAGE_SLASH_ROOT0)
    {
        child = 0u;
        flat_vertices = sNdsDamageSlashVerts0;
        palette = asset_base + NDS_NATIVE_DAMAGE_SLASH_PALETTE0_OFFSET;
    }
    else if (root_offset == NDS_NATIVE_DAMAGE_SLASH_ROOT1)
    {
        child = 1u;
        flat_vertices = sNdsDamageSlashVerts1;
        palette = asset_base + NDS_NATIVE_DAMAGE_SLASH_PALETTE1_OFFSET;
    }
    else
    {
        gNdsDamageSlashSubmitStep = 3u;
        return FALSE;
    }
    if (material->effects != NDS_DAMAGE_SLASH_MATERIAL_EFFECTS)
    {
        gNdsDamageSlashEffectsRejected |= material->effects;
        gNdsDamageSlashSubmitStep = 4u;
        return FALSE;
    }

    /* The same picture in the same colour as an earlier hit's: only its place
     * is new (nds_renderer_fx_memo.c). */
    ndsRendererFxMemoKey(key, (u32)(uintptr_t)asset_base + root_offset,
                         material, config, stats);
    memo = &sNdsFxQuadMemos[key[0] % NDS_FX_MEMO_QUADS];
    if (ndsRendererFxMemoFind(&memo->head, key, stats) != FALSE)
    {
        if (memo->head.texture_name == 0u)
        {
            gNdsDamageSlashAlphaZeroCount++;
        }
        else
        {
            ndsRendererFxMemoOpen(&memo->head, config, stats);
            for (corner = 0u; corner < NDS_NATIVE_DAMAGE_SLASH_CORNER_COUNT;
                 corner++)
            {
                const u32 index = sNdsDamageSlashTriIndices[corner];
                const s16 *v = &flat_vertices[index * 5u];

                ndsRendererFxMemoCorner(
                    memo->head.color, memo->tex[index],
                    ndsRendererHardwareVertexCoord(v[0], TRUE),
                    ndsRendererHardwareVertexCoord(v[1], TRUE),
                    ndsRendererHardwareVertexCoord(v[2], TRUE));
            }
            ndsRendererFxMemoClose(stats,
                                   NDS_NATIVE_DAMAGE_SLASH_TRIANGLE_COUNT);
            gNdsDamageSlashTextureBindCount++;
            gNdsDamageSlashTriangleDrawCount++;
        }
        gNdsDamageSlashSubmitStep = 9u;
        return TRUE;
    }

    for (i = 0u; i < NDS_NATIVE_DAMAGE_SLASH_VERTEX_COUNT; i++)
    {
        const s16 *v = &flat_vertices[i * 5u];

        vertices[i] = (NDSRendererInputVertex){
            v[0], v[1], v[2], v[3], v[4], 0xffu, 0xffu, 0xffu, 0xffu
        };
    }

    ndsRendererInitTraversalState(&state, config, stats, NULL, NULL, 0u);
    if (child == 0u)
    {
        ndsDamageSlashSetup0(stats, palette);
    }
    else
    {
        ndsDamageSlashSetup1(stats, palette);
    }
    /* Keep every rejection before the first GX mutation. */
    ndsRendererNativeApplyMaterialPreflight(material, stats, &state);
    if (child == 0u)
    {
        ndsDamageSlashAfterMaterial0(stats);
    }
    else
    {
        ndsDamageSlashAfterMaterial1(stats);
    }

    material_color = ndsRendererHardwareColorSource(stats);
    use_material = ndsRendererHardwareUseMaterialColor(stats);
    use_vertex = ndsRendererHardwareUseVertexColor(stats);
    poly_alpha = ndsRendererHardwareAlpha(stats, &vertices[0]);

    /* POLY_ALPHA(0) is wireframe on DS. Source PRIM alpha 0 means this frame
     * is invisible, so consume it before texture resolution too. The source
     * MaterialAnim deliberately holds/fades at alpha zero; requiring texture
     * VRAM for a frame that submits no pixels turned late-match cache pressure
     * into a false native-render rejection. */
    if (poly_alpha == 0u)
    {
        gNdsDamageSlashAlphaZeroCount++;
        ndsRendererFxMemoLearn(&memo->head, memo->tex, 0u, key, 0u, 0u, 0u,
                               NULL, stats);
        if (child == 0u)
        {
            ndsDamageSlashFinish0(stats);
        }
        else
        {
            ndsDamageSlashFinish1(stats);
        }
        gNdsDamageSlashSubmitStep = 9u;
        return TRUE;
    }

    if (ndsDamageSlashTextureSlot(
            asset_base, asset_bytes, child,
            (const void *)(uintptr_t)material->current_image,
            &texture_slot) == FALSE)
    {
        gNdsDamageSlashBadImageCount++;
        gNdsDamageSlashSubmitStep = 5u;
        return FALSE;
    }
    if (ndsDamageSlashEnsureTexture(
            asset_base, asset_bytes, child, texture_slot, config) == FALSE)
    {
        gNdsDamageSlashSubmitStep = 6u;
        return FALSE;
    }
    NDS_FIGHTER_PACKET_DMA_WAIT();
    /* ndsDamageSlashBindTexture -> ndsRendererHardwareBindTextureName closes
     * any open batch itself. Delaying that bind until every check has passed
     * keeps FALSE a safe source fallback result. */
    if (ndsDamageSlashBindTexture(child, texture_slot, stats, &state) == FALSE)
    {
        gNdsDamageSlashSubmitStep = 7u;
        return FALSE;
    }
    tile = &stats->texture_tiles[ndsRendererActiveTextureTile(stats)];
    texture_offset = ndsRendererHardwareTextureFilterOffset(stats);
    generation = ndsRendererNextMatrixGeneration();
    ndsRendererLoadHardwareSplitMatrices(
        config->initial_projection, config->initial_modelview, generation);
    ndsRendererHardwareBeginTriangleBatch(
        stats, TRUE, sNdsRendererHardwareBoundTextureName,
        ndsRendererHardwarePolyFmt(stats, poly_alpha),
        sNdsRendererHardwareMatrixMode, generation);

    for (i = 0u; i < NDS_NATIVE_DAMAGE_SLASH_VERTEX_COUNT; i++)
    {
        const NDSRendererInputVertex *v = &vertices[i];

        colors[i] = (u32)ndsRendererHardwarePackedVertexColor(
            stats, v, material_color, use_material, use_vertex,
            0u, FALSE, 0u);
        tex[i] = TEXTURE_PACK(
            ndsRendererHardwareTexCoord(v->s, stats->texture_scale_s,
                tile->uls, texture_offset),
            ndsRendererHardwareTexCoord(v->t, stats->texture_scale_t,
                tile->ult, texture_offset));
    }
    for (corner = 0u; corner < NDS_NATIVE_DAMAGE_SLASH_CORNER_COUNT; corner++)
    {
        const u32 index = sNdsDamageSlashTriIndices[corner];
        const NDSRendererInputVertex *v = &vertices[index];

        ndsRendererFxMemoCorner(
            colors[index], tex[index],
            ndsRendererHardwareVertexCoord(v->x, TRUE),
            ndsRendererHardwareVertexCoord(v->y, TRUE),
            ndsRendererHardwareVertexCoord(v->z, TRUE));
    }
    if ((colors[0] == colors[1]) && (colors[0] == colors[2]) &&
        (colors[0] == colors[3]))
    {
        ndsRendererFxMemoLearn(
            &memo->head, memo->tex, NDS_NATIVE_DAMAGE_SLASH_VERTEX_COUNT, key,
            sNdsRendererHardwareBoundTextureName,
            ndsRendererHardwarePolyFmt(stats, poly_alpha), colors[0], tex,
            stats);
    }
    for (i = 0u; i < NDS_NATIVE_DAMAGE_SLASH_TRIANGLE_COUNT; i++)
    {
        ndsRendererProfileRecordHardwareTriangle();
    }
    stats->hardware_triangle_count += NDS_NATIVE_DAMAGE_SLASH_TRIANGLE_COUNT;
    stats->hardware_zbuffer_triangle_count += NDS_NATIVE_DAMAGE_SLASH_TRIANGLE_COUNT;
    stats->hardware_vertex_count += NDS_NATIVE_DAMAGE_SLASH_CORNER_COUNT;
    gNdsDamageSlashTriangleDrawCount++;
    sNdsRendererHardwareSubmitted = TRUE;
    ndsRendererHardwareEndBatch();

    if (child == 0u)
    {
        ndsDamageSlashFinish0(stats);
    }
    else
    {
        ndsDamageSlashFinish1(stats);
    }
    gNdsDamageSlashSubmitStep = 9u;
    return TRUE;
}

#undef NDS_DAMAGE_SLASH_MATERIAL_EFFECTS
#endif
