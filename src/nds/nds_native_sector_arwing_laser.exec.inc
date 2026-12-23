/* Sector Z Arwing laser GX executor. TEXTUAL INCLUDE ONLY.
 * File 153 root 0x1c50 is the ONE list nWPKindArwingLaser2D and
 * nWPKindArwingLaser3D both draw (262_GRSectorMap.c:95,125).  BattleShip keeps
 * the live DObj transform; this owner keeps the immutable geometry and the
 * list's own texture binding.  The two pointers are the source list's own
 * SETTIMG words, already relocated into file 161 by the loader's external
 * fixup pass (reloc_backend_assets.c:8420), so nothing is re-derived here.
 * There is no display-list scan or execution on this path. */
#if NDS_RENDERER_HW_TRIANGLES && NDS_STAGE_SECTOR

sb32 ndsRendererSubmitNativeSectorArwingLaser(
    const void *tlut, const void *image,
    const NDSRendererConfig *config, NDSRendererStats *stats)
{
    NDSRendererTraversalState state;

    /* Split so the witness names WHICH argument was wrong; the adapter has
     * already proved both texture pointers land in file 161 by the time it
     * calls here, so a step-11 decline was never going to be one of those. */
    if ((tlut == NULL) || (image == NULL) || (config == NULL) ||
        (stats == NULL))
    {
        gNdsSectorLaserSubmitStep = 11u;
        return FALSE;
    }
    gNdsSectorLaserTlut = (u32)(uintptr_t)tlut;
    gNdsSectorLaserImage = (u32)(uintptr_t)image;
    gNdsSectorLaserProjection = (u32)(uintptr_t)config->initial_projection;
    gNdsSectorLaserModelview = (u32)(uintptr_t)config->initial_modelview;
    if ((config->initial_projection == NULL) ||
        (config->initial_modelview == NULL))
    {
        /* Both NULL is a different failure from the split-camera case the
         * caller repairs on its config copy; keep it loud rather than
         * inventing a second identity here. */
        gNdsSectorLaserSubmitStep = 12u;
        return FALSE;
    }

    ndsRendererInitTraversalState(&state, config, stats, NULL, NULL, 0u);
    /* The source list emits no G_SETOTHERMODE_L, no prim and no env colour:
     * the blender, colours and cull state belong to the link-14 weapon pass
     * that reached us.  Do not seed them here -- inheriting them IS source
     * behaviour (wpDisplayDLHead1, wpmanager.c:270). */
    ndsNativeSectorLaserSetup(stats, tlut, image);
    /* All sixteen TLUT entries are opaque and the combiner takes alpha from
     * TEXEL0 only, so a zero here is the inherited blender's doing, not the
     * asset's.  Witness it rather than let an empty draw read as success. */
    if (ndsNativeItemWave1Emit(
            sNdsNativeSectorLaserVerts, sNdsNativeSectorLaserVertColors,
            sNdsNativeSectorLaserTriIndices, NDS_NATIVE_SECTOR_LASER_VERTEX_COUNT,
            NDS_NATIVE_SECTOR_LASER_TRIANGLE_COUNT, NDS_NATIVE_SECTOR_LASER_CORNER_COUNT,
            config, stats, &state, &gNdsSectorLaserSubmitStep, &gNdsSectorLaserAlpha) == FALSE)
    {
        return FALSE;
    }
    ndsNativeSectorLaserFinish(stats);
    gNdsSectorLaserSubmitStep = 9u;
    return TRUE;
}

#endif
