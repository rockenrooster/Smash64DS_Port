/* Peach's Castle bumper GX executor. TEXTUAL INCLUDE ONLY.
 * File 86 root 0x7558 is a fixed two-triangle quad over ONE resident 32x32
 * CI4 image; the live half is the MOBJ_FLAG_PALETTE selection between file
 * 86's 0x7260 and 0x7238.  There is no display-list scan or execution on this
 * path: every state word below came from the generator, and the only runtime
 * input is the typed material snapshot the adapter already built.
 *
 * THE ORDER IS THE DESIGN.  ndsRendererNativeApplyMaterial emits the source's
 * word-10 palette SETTIMG; ndsNativeCastleBumperSetupTail then emits the
 * source's word-12 LOADTLUT, which copies stats->texture_image into
 * stats->texture_tlut_image (nds_renderer_dl_core.c:1058).  Because
 * texture_tlut_image is part of the hardware texture cache key
 * (nds_renderer_textures_effects.c:10607), the two palettes get two cache
 * entries over one resident image and no second image is ever baked.  Swap
 * those two calls and both palettes key to ONE entry: the three-tick hit
 * flash silently stops appearing and nothing counts it. */
#if NDS_RENDERER_HW_TRIANGLES && NDS_STAGE_CASTLE

/* P2-6 (2026-10-02): the fast lane's early exit for the quad
 * (renderer_adapter_stage.c, NDS_SDL_ROUTE_CASTLE_BUMPER). The Race places
 * four bumpers along its course and drew all four every frame, a few
 * thousand cycles each, while the camera shows one at most. TRUE when every
 * corner lies outside one side plane of the draw's clip matrix (modelview x
 * projection, the stage GX runs' and the baked roots' test). The lane resets
 * its stats per draw, so a skipped quad leaves nothing for the next list. */
volatile u32 gNdsCastleBumperCulled;

sb32 ndsNativeCastleBumperOffscreen(const NDSRendererConfig *config)
{
    NDSRendererMatrix20p12 m;
    u32 plane;

    if ((config == NULL) || (config->initial_projection == NULL) ||
        (config->initial_modelview == NULL))
    {
        return FALSE;
    }
    ndsRendererMtxMul20p12(config->initial_modelview,
                           config->initial_projection, &m);
    for (plane = 0u; plane < 4u; plane++)
    {
        const u32 col = plane >> 1;
        const s64 sign = ((plane & 1u) != 0u) ? 1 : -1;
        u32 i;

        for (i = 0u; i < NDS_NATIVE_CASTLE_BUMPER_VERTEX_COUNT; i++)
        {
            const s16 *v = &sNdsNativeCastleBumperVerts[i * 5u];
            s64 d = (s64)m.m[3][3] + (sign * (s64)m.m[3][col]);
            u32 axis;

            for (axis = 0u; axis < 3u; axis++)
            {
                d += ((s64)m.m[axis][3] + (sign * (s64)m.m[axis][col])) *
                     (s64)v[axis];
            }
            if (d >= 0)
            {
                break;
            }
        }
        if (i == NDS_NATIVE_CASTLE_BUMPER_VERTEX_COUNT)
        {
            NDS_DIAG(gNdsCastleBumperCulled++);
            return TRUE;
        }
    }
    return FALSE;
}

sb32 ndsRendererSubmitNativeCastleBumper(
    const void *actor_base_ptr, u32 actor_bytes,
    const NDSRendererNativeMaterial *material,
    const NDSRendererConfig *config, NDSRendererStats *stats)
{
    const u8 *actor_base = (const u8 *)actor_base_ptr;
    const void *image;
    const void *palette0;
    const void *palette1;
    NDSRendererTraversalState state;

    /* Split so the witness names WHICH argument was wrong.  The adapter has
     * already proved the kind, the MObj flags and the effects by the time it
     * calls here, so a step-11 or step-13 decline was never going to be one
     * of those. */
    if ((actor_base == NULL) || (material == NULL) || (config == NULL) ||
        (stats == NULL))
    {
        gNdsCastleBumperSubmitStep = 11u;
        return FALSE;
    }
    gNdsCastleBumperPaletteImage = material->palette_image;
    gNdsCastleBumperProjection = (u32)(uintptr_t)config->initial_projection;
    gNdsCastleBumperModelview = (u32)(uintptr_t)config->initial_modelview;
    if ((config->initial_projection == NULL) ||
        (config->initial_modelview == NULL))
    {
        /* Both NULL is a different failure from the split-camera case the
         * caller repairs on its config copy; keep it loud rather than
         * inventing a second identity here. */
        gNdsCastleBumperSubmitStep = 12u;
        return FALSE;
    }
    if (material->effects != NDS_RENDERER_NATIVE_MATERIAL_PALETTE_IMAGE)
    {
        gNdsCastleBumperSubmitStep = 13u;
        return FALSE;
    }
    if (actor_bytes < NDS_NATIVE_CASTLE_BUMPER_IMAGE_END)
    {
        gNdsCastleBumperSubmitStep = 2u;
        return FALSE;
    }
    /* Direct source offsets, the same way the Pakkun owner addresses its own
     * frames. The compact-preview translation seam exists only under
     * NDS_1P_GAME, and Peach's Castle is a VS stage; if a campaign build
     * ever creates this item, that seam has to be taken here as well. */
    image = actor_base + NDS_NATIVE_CASTLE_BUMPER_IMAGE_OFFSET;
    palette0 = actor_base + NDS_NATIVE_CASTLE_BUMPER_PALETTE0_OFFSET;
    palette1 = actor_base + NDS_NATIVE_CASTLE_BUMPER_PALETTE1_OFFSET;
    /* palette_id is an f32 the source writes only 0 or 1 into (itgbumper.c:50,
     * :76, :125).  Anything else would index past mobj->sub.palettes and hand
     * the TLUT loader a foreign pointer, so two exact addresses are the whole
     * legal set.  This also proves the material really selected THIS object's
     * palettes rather than a stale snapshot. */
    if (((const void *)(uintptr_t)material->palette_image != palette0) &&
        ((const void *)(uintptr_t)material->palette_image != palette1))
    {
        gNdsCastleBumperSubmitStep = 14u;
        return FALSE;
    }
    gNdsCastleBumperPaletteId =
        (((const void *)(uintptr_t)material->palette_image == palette1) ?
             1u : 0u);

    ndsRendererInitTraversalState(&state, config, stats, NULL, NULL, 0u);
    ndsNativeCastleBumperSetup(stats);
    /* Source word 10 is gSPDisplayList(0x0E000000).  The PALETTE-only MObj
     * emits one gDPSetTextureImage and EndDL (objdisplay.c:1261-1265);
     * translate it through the shared typed material path, never through a
     * segment-E Gfx stream.  MUST precede SetupTail's LOADTLUT. */
    ndsRendererNativeApplyMaterial(material, stats, &state);
    ndsNativeCastleBumperSetupTail(stats, image);
    /* The four source vertex alpha bytes are 0 and the generator promotes them
     * to 0xFF, because POLY_ALPHA 0 is WIREFRAME on DS rather than invisible.
     * A zero here is therefore the inherited item-layer blender's doing, not
     * the asset's; witness it rather than let an empty draw read as success. */
    if (ndsNativeItemWave1Emit(
            sNdsNativeCastleBumperVerts, sNdsNativeCastleBumperVertColors,
            sNdsNativeCastleBumperTriIndices, NDS_NATIVE_CASTLE_BUMPER_VERTEX_COUNT,
            NDS_NATIVE_CASTLE_BUMPER_TRIANGLE_COUNT, NDS_NATIVE_CASTLE_BUMPER_CORNER_COUNT,
            config, stats, &state, &gNdsCastleBumperSubmitStep, &gNdsCastleBumperAlpha) == FALSE)
    {
        return FALSE;
    }
    ndsNativeCastleBumperFinish(stats);
    gNdsCastleBumperSubmitStep = 9u;
    return TRUE;
}

#endif
