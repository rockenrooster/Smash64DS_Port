/* Ness PK Fire native weapon executor. TEXTUAL INCLUDE ONLY.
 *
 * BattleShip keeps the weapon state machine, collision and live MObjs.  This
 * replaces only NessSpecial3 root 0x0168: two source triangles with segment-E
 * material slots 0 then 1.  Both material snapshots are LIGHT1|LIGHT2 only,
 * so their animated light colours are replayed at the exact source boundary;
 * no runtime N64 display-list traversal remains. */
#if NDS_RENDERER_HW_TRIANGLES && NDS_NESS

static sb32 ndsNativeNessPKFireEmitGroup(
    u32 group, const NDSRendererConfig *config, NDSRendererStats *stats,
    NDSRendererTraversalState *state)
{
    /* Source G_TRI1 is (2,1,0) for both groups. */
    static const u16 corners[3] = { 2u, 1u, 0u };
    volatile u32 step;
    volatile u32 alpha;

    /* Source word 3 is G_TEXTURE off and neither live material can turn it
     * back on.  A textured state here means the AOT contract was violated. */
    if ((group >= NDS_NATIVE_NESS_PKFIRE_GROUP_COUNT) ||
        (ndsRendererHardwareUseTexture(stats) != FALSE))
    {
        return FALSE;
    }
    return ndsNativeItemWave1Emit(
        &sNdsNativeNessPKFireVerts[group * 15u], &sNdsNativeNessPKFireColors[group * 3u],
        corners, 3u, 1u, 3u, config, stats, state, &step, &alpha);
}

sb32 ndsRendererSubmitNativeNessPKFire(
    const NDSRendererNativeMaterial *materials, u32 material_count,
    const NDSRendererConfig *config, NDSRendererStats *stats)
{
    NDSRendererTraversalState state;
    u32 group;

    if ((materials == NULL) ||
        (material_count != NDS_NATIVE_NESS_PKFIRE_GROUP_COUNT) ||
        (config == NULL) || (stats == NULL) ||
        (config->initial_projection == NULL) ||
        (config->initial_modelview == NULL))
    {
        return FALSE;
    }
    for (group = 0u; group < material_count; group++)
    {
        if (materials[group].effects != NDS_NATIVE_NESS_PKFIRE_MATERIAL_EFFECTS)
        {
            return FALSE;
        }
    }

    ndsRendererInitTraversalState(&state, config, stats, NULL, NULL, 0u);
    ndsNativeNessPKFireSetup(stats);
    for (group = 0u; group < NDS_NATIVE_NESS_PKFIRE_GROUP_COUNT; group++)
    {
        /* Source DE calls slot 0 before the first triangle and slot 1 before
         * the second; applying any material outside this loop changes lighting. */
        ndsRendererNativeApplyMaterial(&materials[group], stats, &state);
        if (ndsNativeNessPKFireEmitGroup(group, config, stats, &state) == FALSE)
        {
            return FALSE;
        }
    }
    ndsNativeNessPKFireFinish(stats);
    return TRUE;
}

#endif
