/* Mushroom Kingdom POW block GX executor. TEXTUAL INCLUDE ONLY.
 * File 155 root 0x10d0 is the ONE list nITKindPowerBlock draws.  BattleShip
 * keeps the live DObj transform and the AObj scale chains; this owner keeps
 * the immutable geometry and the list's own two-pass material.  The three
 * pointers are the source list's own SETTIMG words, already relocated by the
 * loader (TLUT into file 107 0x35f8, both CI4 images into file 155 itself),
 * so nothing is re-derived here.  There is no display-list scan or execution
 * on this path. */
#if NDS_RENDERER_HW_TRIANGLES && NDS_STAGE_INISHIE

sb32 ndsRendererSubmitNativeInishiePowblock(
    const void *tlut, const void *image_a, const void *image_b,
    const NDSRendererConfig *config, NDSRendererStats *stats)
{
    NDSRendererTraversalState state;
    sb32 drew;

    if ((tlut == NULL) || (image_a == NULL) || (image_b == NULL) ||
        (config == NULL) || (stats == NULL))
    {
        gNdsInishiePowblockSubmitStep = 11u;
        return FALSE;
    }
    gNdsInishiePowblockTlut = (u32)(uintptr_t)tlut;
    gNdsInishiePowblockImageA = (u32)(uintptr_t)image_a;
    gNdsInishiePowblockImageB = (u32)(uintptr_t)image_b;
    gNdsInishiePowblockProjection = (u32)(uintptr_t)config->initial_projection;
    gNdsInishiePowblockModelview = (u32)(uintptr_t)config->initial_modelview;
    if ((config->initial_projection == NULL) ||
        (config->initial_modelview == NULL))
    {
        gNdsInishiePowblockSubmitStep = 12u;
        return FALSE;
    }

    ndsRendererInitTraversalState(&state, config, stats, NULL, NULL, 0u);
    /* The source list emits no prim/env colour and no SETOTHERMODE_L: the
     * blender state belongs to the item pass that reached us.  Inheriting it
     * IS source behaviour. */
    ndsNativeInishiePowblockSetupA(stats, tlut, image_a);
    /* Two textured passes under one matrix load, as the source draws them. */
    sNdsNativeItemWave1MatrixGeneration = ndsRendererNextMatrixGeneration();
    drew = ndsNativeItemWave1Emit(
        sNdsNativeInishiePowblockVerts, sNdsNativeInishiePowblockVertColors,
        sNdsNativeInishiePowblockTriA, NDS_NATIVE_INISHIE_POWBLOCK_VERTEX_COUNT,
        NDS_NATIVE_INISHIE_POWBLOCK_PASS_A_TRIANGLE_COUNT,
        NDS_NATIVE_INISHIE_POWBLOCK_PASS_A_TRIANGLE_COUNT * 3u,
        config, stats, &state, &gNdsInishiePowblockSubmitStep,
        &gNdsInishiePowblockAlpha);
    if (drew != FALSE)
    {
        ndsNativeInishiePowblockSetupB(stats, image_b);
        drew = ndsNativeItemWave1Emit(
            sNdsNativeInishiePowblockVerts, sNdsNativeInishiePowblockVertColors,
            sNdsNativeInishiePowblockTriB, NDS_NATIVE_INISHIE_POWBLOCK_VERTEX_COUNT,
            NDS_NATIVE_INISHIE_POWBLOCK_PASS_B_TRIANGLE_COUNT,
            NDS_NATIVE_INISHIE_POWBLOCK_PASS_B_TRIANGLE_COUNT * 3u,
            config, stats, &state, &gNdsInishiePowblockSubmitStep,
            &gNdsInishiePowblockAlpha);
    }
    sNdsNativeItemWave1MatrixGeneration = 0u;
    if (drew == FALSE)
    {
        return FALSE;
    }
    ndsNativeInishiePowblockFinish(stats);
    gNdsInishiePowblockSubmitStep = 9u;
    return TRUE;
}

#endif
