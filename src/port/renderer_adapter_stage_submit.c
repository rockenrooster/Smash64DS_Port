/* The general stage DL submit (its owner claims and submits are the two
 * .inc fragments it includes) and the tree walks that call it: DObj trees,
 * the Race's bombs and bumpers, item GObj trees with replay. Included in order
 * by reloc_backend_renderer_dl.c; not a translation unit of its own. */

static void __attribute__((noinline)) ndsRendererAdapterSubmitStageDLBody(
    DObj *dobj, const Gfx *dl, GObj *camera_gobj, u32 initial_geometry_mode)
{
    NDSRelocLoadedFile *loaded;
    NDSRendererConfig config = {0};
    NDSRendererStats stats;
    NDSRendererStats *render_stats;
    NDSFighterDLDrawState state;
    NDSRendererCommandCallback callback;
    void *callback_user;
    NDSRendererMatrix20p12 initial_projection;
    NDSRendererMatrix20p12 initial_modelview;
    const NDSRendererMatrix20p12 *initial_projection_ptr;
    const NDSRendererMatrix20p12 *initial_modelview_ptr;
#if NDS_STAGE_INISHIE
    NDSRendererNativeMaterial inishie_pakkun_material;
    NDSRelocLoadedFile *inishie_pakkun_palette_file = NULL;
    sb32 inishie_pakkun_native_candidate = FALSE;
    sb32 inishie_pakkun_native_handled = FALSE;
    const void *inishie_powblock_tlut = NULL;
    const void *inishie_powblock_image_a = NULL;
    const void *inishie_powblock_image_b = NULL;
    sb32 inishie_powblock_native_candidate = FALSE;
    sb32 inishie_powblock_native_handled = FALSE;
#endif
    sb32 charge_shot_native_candidate = FALSE;
    sb32 charge_shot_native_handled = FALSE;
    sb32 thunder_jolt_native_candidate = FALSE;
    sb32 thunder_jolt_native_handled = FALSE;
    NDSRendererNativeMaterial thunder_ground_material;
    u32 thunder_ground_root_index = 0u;
    sb32 thunder_ground_native_candidate = FALSE;
    sb32 thunder_ground_native_handled = FALSE;
    NDSRendererNativeMaterial thunder_fx_material;
    const void *thunder_fx_base = NULL;
    u32 thunder_fx_bytes = 0u;
    sb32 thunder_fx_native_candidate = FALSE;
    sb32 thunder_fx_native_handled = FALSE;
    NDSRendererNativeMaterial ness_pkfire_materials[2];
    sb32 ness_pkfire_native_candidate = FALSE;
    sb32 ness_pkfire_native_handled = FALSE;
    NDSRendererNativeMaterial ness_pkthunder_material;
    u32 ness_pkthunder_root_index = 0u;
    u32 ness_pkthunder_trail_color = 0u;
    sb32 ness_pkthunder_native_candidate = FALSE;
    sb32 ness_pkthunder_native_handled = FALSE;
    NDSRendererNativeMaterial purin_sing_material;
    const void *purin_sing_image = NULL;
    u32 purin_sing_root_index = 0u;
    sb32 purin_sing_native_candidate = FALSE;
    sb32 purin_sing_native_handled = FALSE;
    sb32 kirby_vulcan_native_handled = FALSE;
    sb32 pikachu_thunder_native_handled = FALSE;
    sb32 samus_bomb_native_handled = FALSE;
    sb32 ness_pktail_native_handled = FALSE;
    NDSRendererNativeMaterial yoshi_entryegg_material;
    const void *yoshi_entryegg_palette = NULL;
    sb32 yoshi_entryegg_native_candidate = FALSE;
    sb32 yoshi_entryegg_native_handled = FALSE;
    sb32 yoshi_egg_is_weapon = FALSE;
    sb32 yoshi_egg_native_candidate = FALSE;
    sb32 yoshi_egg_native_handled = FALSE;
    const void *yoshi_egglay_palette = NULL;
    const void *yoshi_egglay_image = NULL;
    sb32 yoshi_egglay_native_candidate = FALSE;
    sb32 yoshi_egglay_native_handled = FALSE;
#if NDS_STAGE_CASTLE
    NDSRendererNativeMaterial castle_bumper_material;
    sb32 castle_bumper_native_candidate = FALSE;
    sb32 castle_bumper_native_handled = FALSE;
#endif
#if NDS_STAGE_SECTOR
    const void *sector_laser_tlut = NULL;
    const void *sector_laser_image = NULL;
    sb32 sector_laser_native_candidate = FALSE;
    sb32 sector_laser_native_handled = FALSE;
#endif
#if NDS_LINK
    u32 link_bomb_root = 0u;
    sb32 link_bomb_native_candidate = FALSE;
    sb32 link_bomb_native_handled = FALSE;
#endif
#if NDS_STAGE_YAMABUKI
    sb32 marumine_native_candidate = FALSE;
    sb32 marumine_native_handled = FALSE;
#endif
#if NDS_STAGE_YAMABUKI
    sb32 glucky_native_candidate = FALSE;
    sb32 glucky_native_handled = FALSE;
    sb32 porygon_native_candidate = FALSE;
    sb32 porygon_native_handled = FALSE;
    NDSRendererNativeMaterial hitokage_material;
    sb32 hitokage_native_candidate = FALSE;
    sb32 hitokage_native_handled = FALSE;
    NDSRendererNativeMaterial fushigibana_material;
    sb32 fushigibana_native_candidate = FALSE;
    sb32 fushigibana_native_handled = FALSE;
#endif
    sb32 item_tomato_native_candidate = FALSE;
    sb32 item_tomato_native_handled = FALSE;
    NDSRendererNativeMaterial item_star_material0;
    NDSRendererNativeMaterial item_star_material1;
    sb32 item_star_native_candidate = FALSE;
    sb32 item_star_native_handled = FALSE;
    u32 item_sword_root = 0u;
    sb32 item_sword_native_candidate = FALSE;
    sb32 item_sword_native_handled = FALSE;
    sb32 item_hammer_native_candidate = FALSE;
    sb32 item_hammer_native_handled = FALSE;
    u32 item_mball_root = 0u;
    NDSRendererNativeMaterial item_mball_material;
    sb32 item_mball_native_candidate = FALSE;
    sb32 item_mball_native_handled = FALSE;
    sb32 item_mball_from_effect = FALSE;
    sb32 item_kirbystar_native_candidate = FALSE;
    sb32 item_kirbystar_native_handled = FALSE;
    NDSRendererNativeMaterial item_gshell_material;
    sb32 item_gshell_native_candidate = FALSE;
    sb32 item_gshell_native_handled = FALSE;
    NDSRendererNativeMaterial item_rshell_material;
    sb32 item_rshell_native_candidate = FALSE;
    sb32 item_rshell_native_handled = FALSE;
    u32 item_bat_root = 0u;
    sb32 item_bat_native_candidate = FALSE;
    sb32 item_bat_native_handled = FALSE;
    u32 item_capsule_root = 0u;
    sb32 item_capsule_native_candidate = FALSE;
    sb32 item_capsule_native_handled = FALSE;
    NDSRendererNativeMaterial item_bombhei_material;
    sb32 item_bombhei_native_candidate = FALSE;
    sb32 item_bombhei_native_handled = FALSE;
    sb32 item_lgun_native_candidate = FALSE;
    sb32 item_lgun_native_handled = FALSE;
    sb32 item_harisen_native_candidate = FALSE;
    sb32 item_harisen_native_handled = FALSE;
    sb32 item_heart_native_candidate = FALSE;
    sb32 item_heart_native_handled = FALSE;
    u32 item_starrod_root = 0u;
    sb32 item_starrod_native_candidate = FALSE;
    sb32 item_starrod_native_handled = FALSE;
    u32 item_fflower_root = 0u;
    NDSRendererNativeMaterial item_fflower_material;
    sb32 item_fflower_native_candidate = FALSE;
    sb32 item_fflower_native_handled = FALSE;
    u32 item_msbomb_root = 0u;
    sb32 item_msbomb_native_candidate = FALSE;
    sb32 item_msbomb_native_handled = FALSE;
    NDSRendererNativeMaterial item_nbumper_material;
    sb32 item_nbumper_native_candidate = FALSE;
    sb32 item_nbumper_native_handled = FALSE;
    sb32 item_box_native_candidate = FALSE;
    sb32 item_box_native_handled = FALSE;
    sb32 item_taru_native_candidate = FALSE;
    sb32 item_taru_native_handled = FALSE;
    sb32 item_egg_native_candidate = FALSE;
    sb32 item_egg_native_handled = FALSE;
    sb32 item_iwark_native_candidate = FALSE;
    sb32 item_iwark_native_handled = FALSE;
    sb32 item_baked_native_handled = FALSE;
    u32 effect_seed_before = 0u;
    u32 effect_matrix_cmd_before = 0u;
    u32 effect_xform_before = 0u;
    u32 effect_hw_vertex_before = 0u;
    u32 effect_hw_triangle_before = 0u;
    void *saved_graphics_heap_ptr;
    sb32 detailed_output;
    sb32 inherited_texture = FALSE;
    sb32 inherited_tile = FALSE;
    sb32 inherited_segment = FALSE;

    if ((dobj == NULL) || (dl == NULL))
    {
        return;
    }

    /* Entry models execute their generated native owners (admitted by the
     * caller). Unhandled required roots below report a native failure; no
     * interpreter is available. */

    loaded = ndsRelocFindLoadedFileContaining(dl, sizeof(*dl));
    /* A list in a range the battle lent out (a stage layer's, or a content
     * article's that declined its native draw) is other allocations' bytes
     * now: rejected unread. */
    if ((loaded == NULL) && (ndsRelocAddressInLentSpan(dl) != FALSE))
    {
        extern volatile u32 gNdsNativeStageLentLayerSkips;

        gNdsNativeStageLentLayerSkips++;
        ndsStageRejectNativeRender(dobj, dl, NDS_NATIVE_FAILURE_NO_PROGRAM, NULL);
        return;
    }
    if ((loaded == NULL) &&
        (ndsFighterDLScanRangeInTaskmanArena(dl, sizeof(*dl)) == FALSE))
    {
        ndsStageRejectNativeRender(dobj, dl, NDS_NATIVE_FAILURE_BAD_ASSET, NULL);
        return;
    }
#include "renderer_adapter_stage_claims.inc"

    NDS_LAB_SDL_MARK(0);
    detailed_output = (ndsRendererHardwareNoOracleEnabled() == FALSE) ?
        TRUE : FALSE;
    if (detailed_output != FALSE)
    {
        bzero(&state, sizeof(state));
    }
    else
    {
        /* Profile 0/1 submit with a null command callback. Only the compact
         * branch/data resolver context is live; software-preview vertices
         * are already retained by the renderer's persistent vertex cache. */
        state.segment_e_base = NULL;
        state.segment_e_end = NULL;
    }
    state.primary_file = loaded;
    state.slot = 0u;
    if (sNdsRendererAdapterStagePersistentActive != FALSE)
    {
        inherited_texture = ndsRendererAdapterStatsHasArmedTexture(
            &sNdsRendererAdapterStagePersistentStats);
        inherited_tile = ndsRendererAdapterStatsHasArmedTile(
            &sNdsRendererAdapterStagePersistentStats);
        if (detailed_output != FALSE)
        {
            ndsFighterDLDrawSeedPersistentState(
                &state, &sNdsRendererAdapterStagePersistentState);
        }
        else
        {
            state.segment_e_base =
                sNdsRendererAdapterStagePersistentState.segment_e_base;
            state.segment_e_end =
                sNdsRendererAdapterStagePersistentState.segment_e_end;
        }
        inherited_segment = (state.segment_e_base != NULL) ? TRUE : FALSE;
        NDS_DIAG(gNdsStageGCDrawAllLoopHardwareCarrySeedCount++);
        if (inherited_texture != FALSE)
        {
            NDS_DIAG(gNdsStageGCDrawAllLoopHardwareCarryTextureSeedCount++);
        }
        if (inherited_tile != FALSE)
        {
            NDS_DIAG(gNdsStageGCDrawAllLoopHardwareCarryTileSeedCount++);
        }
        if (inherited_segment != FALSE)
        {
            NDS_DIAG(gNdsStageGCDrawAllLoopHardwareCarrySegmentSeedCount++);
        }
    }
    NDS_LAB_SDL_MARK(4);
    saved_graphics_heap_ptr = gSYTaskmanGraphicsHeap.ptr;
#if NDS_STAGE_CASTLE
    if (castle_bumper_native_candidate != FALSE)
    {
        /* The native item owner consumes the typed MObj snapshot directly.
         * Falling through to ndsRendererAdapterPrepareMaterialSegment would
         * build a segment-E Gfx stream for a DObj this owner is about to draw
         * natively, which is the capability the native-only review forbids. */
    }
    else
#endif
#if NDS_STAGE_INISHIE
    if (inishie_pakkun_native_candidate != FALSE)
    {
        /* The native item owner consumes the typed MObj snapshot directly. */
    }
    else if (inishie_powblock_native_candidate != FALSE)
    {
        /* The POW block owner draws the list's own immutable material; the
         * DObj has no MObj, so preparing a segment-E stream here would
         * manufacture Gfx for a list nothing executes. */
    }
    else
#endif
    if (ness_pkfire_native_candidate != FALSE)
    {
        /* The owner already captured the two live LIGHT1|LIGHT2 materials as
         * typed snapshots.  Building a segment-E Gfx stream here would
         * reintroduce the generic command path and duplicate those updates. */
    }
    else
    {
        ndsRendererAdapterPrepareMaterialSegment(dobj, &state);
    }
    NDS_LAB_SDL_MARK(5);
    ndsRendererAdapterPrepareInitialMatrices(dobj,
                                             (camera_gobj != NULL) ?
                                                 CObjGetStruct(camera_gobj) :
                                                 ((gGCCurrentCamera != NULL) ?
                                                      CObjGetStruct(
                                                          gGCCurrentCamera) :
                                                      NULL),
                                             &initial_projection,
                                             &initial_projection_ptr,
                                             &initial_modelview,
                                             &initial_modelview_ptr);

    NDS_LAB_SDL_MARK(1);
    config.max_depth = 8u;
    config.max_commands = 8192u;
    config.max_list_commands = 512u;
    config.initial_projection = initial_projection_ptr;
    config.initial_modelview = initial_modelview_ptr;
    config.initial_geometry_mode = 0u;
    config.initial_geometry_mode = initial_geometry_mode;
    config.texture_data_layout = NDS_RENDERER_TEXTURE_DATA_O2R_WORD_SWAPPED;
    config.validate_range = ndsRendererAdapterStageValidateRange;
    config.immutable_command_span = ndsRendererAdapterImmutableCommandSpan;
    config.resolve_branch = ndsFighterDLDrawResolveBranch;
    config.resolve_data = ndsFighterDLDrawResolveRendererData;
    config.user = &state;
    callback = (ndsRendererHardwareNoOracleEnabled() != FALSE) ?
        NULL : ndsFighterMarioFoxVisitDLDrawCommand;
    callback_user = &state;

    render_stats = &stats;
    if (sNdsRendererAdapterStagePersistentActive != FALSE)
    {
        render_stats = &sNdsRendererAdapterStagePersistentStats;
        sNdsRendererAdapterStagePersistentFresh = FALSE;
        if (detailed_output != FALSE)
        {
            ndsFighterDLDrawResetTransientRendererStats(render_stats);
        }
        else
        {
            ndsFighterDLDrawResetRuntimeRendererStats(render_stats);
        }
    }
    else
    {
        ndsRendererInitStats(render_stats);
    }
    if (sNdsRendererAdapterEffectSubmitActive != FALSE)
    {
        /* Source order: the proc emits prim/env into the head stream and THEN
         * the model list, so these must land before the list executes and must
         * be allowed to be overridden by the list's own colour commands. */
        /* Without the mode the effect layer inherits whatever othermode_l the
         * previous list left, which is an opaque stage mode, and
         * ndsRendererHardwareAlpha takes its alpha-31 early return for every
         * effect polygon. */
        ndsRendererAdapterSeedEffect(render_stats);
        /* Latched HERE, not at the display-proc marker, because the marker
         * publishes the layer's sticky value and a probe stopping at one effect
         * would read another effect's mode. This is the mode THIS list starts
         * with; the Out latch below is what it finishes with. */
        gNdsEffectDLSubmitOtherModeIn = render_stats->othermode_l;
        effect_seed_before = render_stats->hardware_matrix_seed_count;
        effect_matrix_cmd_before = render_stats->matrix_command_count;
        effect_xform_before = render_stats->transformed_vertex_count;
        effect_hw_vertex_before = render_stats->hardware_vertex_count;
        effect_hw_triangle_before = render_stats->hardware_triangle_count;
    }
    ndsRendererAdapterSeedWeapon(dobj->parent_gobj, render_stats);
    if (sNdsRendererAdapterItemSubmitActive != FALSE)
    {
        u32 head = (sNdsRendererAdapterItemSubmitHead <
                    NDS_RENDERER_STAGE_DL_HEADS) ?
            sNdsRendererAdapterItemSubmitHead : 0u;

        gNdsItemRendererLastHead = head;
        gNdsItemRendererLastColorMask =
            sNdsRendererAdapterItemColorMask[head];
        gNdsItemRendererLastEnvColor =
            sNdsRendererAdapterItemEnvColor[head];
        gNdsItemRendererLastOtherModeL =
            sNdsRendererAdapterItemOtherModeL[head];
        gNdsItemRendererLastOtherModeH =
            sNdsRendererAdapterItemOtherModeH[head];

        if ((sNdsRendererAdapterItemColorMask[head] & 1u) != 0u)
        {
            render_stats->prim_color = sNdsRendererAdapterItemPrimColor[head];
        }
        if ((sNdsRendererAdapterItemColorMask[head] & 2u) != 0u)
        {
            render_stats->env_color = sNdsRendererAdapterItemEnvColor[head];
        }
        if (sNdsRendererAdapterItemOtherModeLValid[head] != 0u)
        {
            render_stats->othermode_l =
                sNdsRendererAdapterItemOtherModeL[head];
        }
        if (sNdsRendererAdapterItemOtherModeHValid[head] != 0u)
        {
            render_stats->othermode_h =
                sNdsRendererAdapterItemOtherModeH[head];
        }
    }
    NDS_LAB_SDL_MARK(2);
#include "renderer_adapter_stage_submits.inc"
    NDS_LAB_SDL_MARK(3);
    if (sNdsRendererAdapterEffectSubmitActive != FALSE)
    {
        /* The config's matrices read from OUR locals, and the executor's own
         * verdict on them read as a delta. Cycles 53-55 tried to read the same
         * two pointers out of the callee's argument register and got three
         * different answers; nds_effects.h records why that read can never
         * settle it. */
        /* Out - In names an asset list that carries its own render mode: the
         * rebirth halo's DObj entry[2] list-0 leaves set TEX_EDGE and restore
         * OPA_SURF (85.vpk0.bin 0x23a8/0x2490), while its list-1 beam
         * (0x2890) emits no G_SETOTHERMODE_L at all and leaves Out == In. */
        gNdsEffectDLSubmitOtherModeOut = render_stats->othermode_l;
        NDS_DIAG(gNdsEffectDLSubmitCount++);
        gNdsEffectDLCfgMask =
            ((config.initial_projection != NULL) ? 1u : 0u) |
            ((config.initial_modelview != NULL) ? 2u : 0u);
        if (config.initial_modelview != NULL)
        {
            gNdsEffectDLCfgMvT[0] = config.initial_modelview->m[3][0];
            gNdsEffectDLCfgMvT[1] = config.initial_modelview->m[3][1];
            gNdsEffectDLCfgMvT[2] = config.initial_modelview->m[3][2];
        }
        gNdsEffectDLMatrixSeed =
            render_stats->hardware_matrix_seed_count - effect_seed_before;
        gNdsEffectDLMatrixCmd =
            render_stats->matrix_command_count - effect_matrix_cmd_before;
        gNdsEffectDLXformVertexCount =
            render_stats->transformed_vertex_count - effect_xform_before;
        gNdsEffectDLHwVertexCount =
            render_stats->hardware_vertex_count - effect_hw_vertex_before;
        gNdsEffectDLHwTriangleCount =
            render_stats->hardware_triangle_count - effect_hw_triangle_before;
        gNdsEffectDLBlocker = render_stats->blocker;
        gNdsEffectDLCommandCount = render_stats->command_count;
        gNdsEffectDLFirstOpcode = render_stats->first_opcode;
        gNdsEffectDLUnsupportedOpcode = render_stats->unsupported_opcode;
        /* vertex_count/triangle_count, NOT the *_command_count pair: every
         * site that increments those is wrapped in
         * NDS_RENDERER_RECORD_PROOF_ONLY, which is ((void)0) whenever
         * NDS_RENDERER_HW_TRIANGLES is set -- i.e. dead in every build that
         * can draw. Reading them cost this investigation one wrong conclusion. */
        gNdsEffectDLVertexCount = render_stats->vertex_count;
        gNdsEffectDLTriangleCount = render_stats->triangle_count;
        NDS_DIAG(gNdsEffectDLPublishCount++);
    }
    /* P2-3r13: the fighter's own graphics-heap peak, before it is rolled back
     * and becomes invisible to the end-of-frame sample. */
    ndsTaskmanSampleGraphicsHeap();
    gSYTaskmanGraphicsHeap.ptr = saved_graphics_heap_ptr;
    if (sNdsRendererAdapterStagePersistentActive != FALSE)
    {
        if (detailed_output != FALSE)
        {
            ndsFighterDLDrawCapturePersistentState(
                &sNdsRendererAdapterStagePersistentState, &state);
        }
        else
        {
            sNdsRendererAdapterStagePersistentState.segment_e_base =
                state.segment_e_base;
            sNdsRendererAdapterStagePersistentState.segment_e_end =
                state.segment_e_end;
        }
        NDS_DIAG(gNdsStageGCDrawAllLoopHardwareCarryCaptureCount++);
        if (render_stats->command_count <= 5u)
        {
            if (inherited_texture != FALSE)
            {
                NDS_DIAG(gNdsStageGCDrawAllLoopHardwareCarryShortTextureSeedCount++);
            }
            if (inherited_tile != FALSE)
            {
                NDS_DIAG(gNdsStageGCDrawAllLoopHardwareCarryShortTileSeedCount++);
            }
        }
    }
    gNdsStageGCDrawAllLoopHardwareTriangleCount +=
        render_stats->hardware_triangle_count;
    gNdsStageGCDrawAllLoopHardwareZBufferTriangleCount +=
        render_stats->hardware_zbuffer_triangle_count;
    gNdsStageGCDrawAllLoopHardwareProjectedDepthTriangleCount +=
        render_stats->hardware_projected_depth_triangle_count;
    gNdsStageGCDrawAllLoopHardwareDecalDepthTriangleCount +=
        render_stats->hardware_decal_depth_triangle_count;
    gNdsStageGCDrawAllLoopHardwareTextureBindCount +=
        render_stats->hardware_texture_bind_count;
    gNdsStageGCDrawAllLoopHardwareTextureUploadCount +=
        render_stats->hardware_texture_upload_count;
    gNdsStageGCDrawAllLoopHardwareTextureReadyCount +=
        render_stats->hardware_texture_ready_count;
    gNdsStageGCDrawAllLoopHardwareTextureRejectCount +=
        render_stats->hardware_texture_reject_count;
    if (render_stats->hardware_texture_ready_count != 0u)
    {
        if (render_stats->hardware_texture_format < 32u)
        {
            gNdsStageGCDrawAllLoopHardwareTextureFormatMask |=
                1u << render_stats->hardware_texture_format;
        }
        if (render_stats->hardware_texture_width >
            gNdsStageGCDrawAllLoopHardwareTextureMaxWidth)
        {
            gNdsStageGCDrawAllLoopHardwareTextureMaxWidth =
                render_stats->hardware_texture_width;
        }
        if (render_stats->hardware_texture_height >
            gNdsStageGCDrawAllLoopHardwareTextureMaxHeight)
        {
            gNdsStageGCDrawAllLoopHardwareTextureMaxHeight =
                render_stats->hardware_texture_height;
        }
    }
}

/* ONE NODE IS NOT A TREE, AND THAT IS WHY THE SHIELD WAS A QUARTER CIRCLE.
 *
 * This submitted the DObj it was handed and stopped. The source does not:
 * gcDrawDObjTree (objdisplay.c) recurses into `child` and, from the first
 * sibling, walks the whole `sib_next` chain. Every multi-node effect model
 * therefore drew only its ROOT node here -- the owner's own words on the first
 * build that routed the real asset were "it is using the correct asset but its
 * only like 1/2 or 1/4 of it, like a 1/4 slice of the complete circle".
 *
 * That single omission is what four BUGS.md rows have in common. The shield,
 * Fox's reflector, the rebirth halo and the impact wave are all EFDescs whose
 * geometry is a DObj tree, so all four were being drawn one node deep, and no
 * amount of atlas resolution or palette work could ever have shown the rest of
 * them.
 *
 * The sibling rule is the source's, kept exactly: only a node with no
 * `sib_prev` walks the chain, so a tree is traversed once rather than once per
 * sibling. Recursion depth is the model's own node depth, which these effect
 * descs keep shallow.
 *
 * NOT copied from the source: gcPrepDObjMatrix and the matching gSPPopMatrix.
 * The DS path composes its transform inside ndsRendererAdapterSubmitStageDL
 * per display list rather than pushing an N64 matrix stack here, so adding a
 * push/pop pair around the recursion would double-transform every child. */
static void ndsRendererAdapterSubmitStageDObjNode(DObj *dobj, u32 kind,
                                                  GObj *camera_gobj,
                                                  u32 initial_geometry_mode);

/* BOUNDED, because this walks a tree the PORT builds from resolved offsets and
 * not one the N64 shipped. Those offsets have held raw symbol addresses before
 * -- the note at Makefile:1393 records gcSetupCustomDObjs walking garbage and
 * allocating a DObj per bogus node until the allocator gave up -- so a cycle or
 * a wild pointer here is a real possibility, and unbounded recursion over one
 * is a hung handheld rather than a wrong picture. The first build of this walk
 * timed out a 300-second probe, which is exactly that failure.
 *
 * The limits are far above any real effect model (these descs are a root plus a
 * handful of parts) and both overruns are counted, so hitting one is a
 * diagnosable defect instead of a freeze. */
#define NDS_RENDERER_STAGE_DOBJ_MAX_DEPTH 16u
#define NDS_RENDERER_STAGE_DOBJ_MAX_SIBLINGS 64u

/* The three counters live in diagnostics.c, not here. Defining them inside this
 * `#if NDS_RENDERER_HW_TRIANGLES` block would make them exist only in the
 * configurations that increment them, and a probe naming an absent symbol loses
 * its whole gdb run. nds_effects.h declares them; cliff_ledge.c resets them,
 * which is also what keeps --gc-sections from collecting them. */

static void ndsRendererAdapterSubmitStageDObjTreeDepth(
    DObj *dobj, u32 kind, GObj *camera_gobj, u32 initial_geometry_mode,
    u32 depth)
{
    DObj *sibling;
    u32 seen;

    if (dobj == NULL)
    {
        return;
    }
    if (depth >= NDS_RENDERER_STAGE_DOBJ_MAX_DEPTH)
    {
        NDS_DIAG(gNdsRendererStageDObjDepthOverrunCount++);
        return;
    }
    NDS_DIAG(gNdsRendererStageDObjNodeCount++);
    /* BattleShip gcDrawDObjTree makes HIDDEN a subtree visibility flag: the
     * node's own draw AND its child walk live inside the same !HIDDEN block.
     * The sibling walk is outside that block, so a hidden node must not hide
     * its siblings.  The port used to submit the node through the drawable
     * gate but recurse into its child unconditionally; Mario's pipe exposes
     * that at source frame 100, when the rim becomes HIDDEN for the final 20
     * frames but its barrel child was still emitted as a flat gray/white slab.
     * Keep NOTEXTURE behavior unchanged: it suppresses only this node's DL,
     * not descendants. */
    if ((dobj->flags & DOBJ_FLAG_HIDDEN) == 0u)
    {
        ndsRendererAdapterSubmitStageDObjNode(dobj, kind, camera_gobj,
                                              initial_geometry_mode);
        if (dobj->child != NULL)
        {
            ndsRendererAdapterSubmitStageDObjTreeDepth(
                dobj->child, kind, camera_gobj, initial_geometry_mode,
                depth + 1u);
        }
    }
    if (dobj->sib_prev == NULL)
    {
        seen = 0u;
        for (sibling = dobj->sib_next; sibling != NULL;
             sibling = sibling->sib_next)
        {
            if (++seen > NDS_RENDERER_STAGE_DOBJ_MAX_SIBLINGS)
            {
                NDS_DIAG(gNdsRendererStageDObjSiblingOverrunCount++);
                break;
            }
            ndsRendererAdapterSubmitStageDObjTreeDepth(
                sibling, kind, camera_gobj, initial_geometry_mode,
                depth + 1u);
        }
    }
}

/* EXPLICIT TREE OWNERS ONLY, AND THE MEASUREMENT IS WHY.
 *
 * The first version of this recursed inside ndsRendererAdapterSubmitStageDObj,
 * which is the STAGE entry point -- the stage, the weapons and the effects all
 * reach the hardware through it. A synchronized tick-HUD A/B on identical
 * frames priced that at one whole VBlank:
 *
 *     frame   control      candidate
 *       441   1,119,936    1,120,000
 *       443   1,119,872    1,120,000
 *       447   1,119,488    1,680,384   <- 2 VBlanks -> 3
 *       449   1,119,872    1,680,256   <- 2 VBlanks -> 3
 *
 * +560,896 ticks is 560,190-per-VBlank almost exactly, on frames that were
 * inside the 1.12M gate. The stage carries 57 DObjs (M3_NATIVE_STAGE_CHECK
 * dobjs=57) and the native stage path already handles their geometry, so
 * re-walking them bought nothing and cost a frame.
 *
 * The source models that actually use tree display callbacks still need their
 * descendants. So recursion lives on the explicit effect/item/weapon call
 * sites, while the shared stage entry stays a single-node submit. This keeps
 * the measured stage regression out of normal frames without flattening a
 * source DObj tree such as Link's Boomerang into its transform-only root. */
/* The short way alone: FALSE, with nothing drawn, for an effect that has none. */
static sb32 ndsRendererAdapterSubmitEffectShort(DObj *root, u32 kind,
                                                GObj *camera_gobj,
                                                u32 initial_geometry_mode)
{
    sb32 drawn;

    sNdsRendererAdapterEffectSubmitActive = TRUE;
    drawn = ndsRendererAdapterFxTree(root, kind, camera_gobj,
                                     initial_geometry_mode);
    sNdsRendererAdapterEffectSubmitActive = FALSE;
    return drawn;
}

void ndsRendererAdapterSubmitEffectDObjTree(void *dobj_ptr, u32 kind,
                                            void *camera_gobj_ptr,
                                            u32 initial_geometry_mode)
{
    if ((dobj_ptr == NULL) ||
        (ndsRendererAdapterSubmitEffectShort(dobj_ptr, kind, camera_gobj_ptr,
                                             initial_geometry_mode) != FALSE))
    {
        return;
    }
    ndsRendererAdapterBeginStageTraversal();
    sNdsRendererAdapterEffectSubmitActive = TRUE;
    ndsRendererAdapterSubmitStageDObjTreeDepth(dobj_ptr, kind, camera_gobj_ptr,
                                               initial_geometry_mode, 0u);
    sNdsRendererAdapterEffectSubmitActive = FALSE;
    ndsRendererAdapterEndStageTraversal();
}

/* P2-6 (2026-10-03): the Race's rolling barrel bombs and the stage bumpers
 * (Race, the bonus boards, Peach's Castle) wholly outside the view, skipped
 * before any of their lists pays the route, its MObj snapshots and its world
 * matrix (~21K ticks an off-screen barrel, ~13K a bumper; the Race drew three
 * barrels and four bumpers every frame, a camera showing one or two). The
 * bound is the item's root position with a sphere around it: the model's
 * radius (barrel +-222 cube, bumper quad +-180), widened by each child joint's
 * offset and scale and by the root's scale (a bumper doubles on a hit), in
 * the 20.12 camera matrices the lists' own culls use (the baked roots' and the
 * bumper quad's planes, ndsNativeBakedRootOutsideView). A held item, a deeper
 * tree or another kind draws as before. */
__attribute__((used)) volatile u32 gNdsItemPreCulled;

static sb32 __attribute__((target("arm")))
ndsRendererAdapterItemOffscreen(DObj *root, GObj *camera_gobj)
{
    GObj *item_gobj;
    const ITStruct *ip;
    const DObj *child;
    CObj *cobj;
    NDSRendererMatrix20p12 projection;
    NDSRendererMatrix20p12 modelview;
    NDSRendererMatrix20p12 m;
    u32 projection_valid = FALSE;
    u32 modelview_valid = FALSE;
    f32 model_radius;
    f32 extent;
    f32 scale;
    s64 radius;
    s32 p[3];
    u32 plane;
    u32 axis;

    if ((root == NULL) || (camera_gobj == NULL) ||
        (root->parent != DOBJ_PARENT_NULL))
    {
        return FALSE;
    }
    item_gobj = root->parent_gobj;
    ip = (item_gobj != NULL) ? itGetStruct(item_gobj) : NULL;
    cobj = CObjGetStruct(camera_gobj);
    if ((ip == NULL) || (cobj == NULL) || (ip->is_hold != FALSE))
    {
        return FALSE;
    }
    if (ip->kind == nITKindGBumper)
    {
        model_radius = 256.0F;
    }
    else if (ip->kind == nITKindTaruBomb)
    {
        model_radius = 400.0F;
    }
    else
    {
        return FALSE;
    }
    extent = model_radius;
    for (child = root->child; child != NULL; child = child->sib_next)
    {
        f32 t = 0.0F;
        f32 s = 0.0F;

        if (child->child != NULL)
        {
            return FALSE;
        }
        for (axis = 0u; axis < 3u; axis++)
        {
            f32 tc = (&child->translate.vec.f.x)[axis];
            f32 sc = (&child->scale.vec.f.x)[axis];

            t += (tc < 0.0F) ? -tc : tc;
            sc = (sc < 0.0F) ? -sc : sc;
            s = (sc > s) ? sc : s;
        }
        t += model_radius * s;
        extent = (t > extent) ? t : extent;
    }
    scale = 0.0F;
    for (axis = 0u; axis < 3u; axis++)
    {
        f32 sr = (&root->scale.vec.f.x)[axis];

        sr = (sr < 0.0F) ? -sr : sr;
        scale = (sr > scale) ? sr : scale;
        p[axis] = (s32)(&root->translate.vec.f.x)[axis];
    }
    extent *= scale;
    /* A sibling of the root is another world-space DObj the tree draws: its
     * offset from the root, unscaled by it. */
    for (child = root->sib_next; child != NULL; child = child->sib_next)
    {
        f32 t = 0.0F;
        f32 s = 0.0F;

        if (child->child != NULL)
        {
            return FALSE;
        }
        for (axis = 0u; axis < 3u; axis++)
        {
            f32 tc = (&child->translate.vec.f.x)[axis] -
                     (&root->translate.vec.f.x)[axis];
            f32 sc = (&child->scale.vec.f.x)[axis];

            t += (tc < 0.0F) ? -tc : tc;
            sc = (sc < 0.0F) ? -sc : sc;
            s = (sc > s) ? sc : s;
        }
        t += model_radius * s;
        extent = (t > extent) ? t : extent;
    }
    /* +2: the position truncates toward zero. */
    radius = (s64)extent + 2;
    ndsRendererAdapterGetFrameCameraMatrices(cobj, &projection,
                                             &projection_valid, &modelview,
                                             &modelview_valid, NULL, NULL,
                                             NULL);
    if (projection_valid == FALSE)
    {
        return FALSE;
    }
    /* The battle camera folds its look-at into the projection and leaves no
     * camera modelview: the lists' modelview is then the world matrix alone
     * (ndsRendererAdapterPrepareInitialMatrices). */
    if (modelview_valid != FALSE)
    {
        ndsRendererMtxMul20p12(&modelview, &projection, &m);
    }
    else
    {
        m = projection;
    }
    for (plane = 0u; plane < 4u; plane++)
    {
        const u32 col = plane >> 1;
        const s64 sign = ((plane & 1u) != 0u) ? 1 : -1;
        s64 d = (s64)m.m[3][3] + (sign * (s64)m.m[3][col]);
        s64 span = 0;

        for (axis = 0u; axis < 3u; axis++)
        {
            s64 c = (s64)m.m[axis][3] + (sign * (s64)m.m[axis][col]);

            d += c * (s64)p[axis];
            span += (c >= 0) ? c : -c;
        }
        if ((d + (span * radius)) < 0)
        {
            NDS_DIAG(gNdsItemPreCulled++);
            return TRUE;
        }
    }
    return FALSE;
}

void ndsRendererAdapterSubmitItemDObjTree(void *dobj_ptr, u32 kind,
                                          void *camera_gobj_ptr,
                                          u32 initial_geometry_mode)
{
#if defined(NDS_LAB_FOURCPU_SWEEP) && NDS_LAB_FOURCPU_SWEEP
    u32 lab_offscreen = cpuGetTiming();
#endif
    const sb32 offscreen = ndsRendererAdapterItemOffscreen(
        (DObj *)dobj_ptr, (GObj *)camera_gobj_ptr);

#if defined(NDS_LAB_FOURCPU_SWEEP) && NDS_LAB_FOURCPU_SWEEP
    NDS_DIAG(gNdsLabItemAcc[11] += cpuGetTiming() - lab_offscreen);
#endif

    if ((offscreen != FALSE) ||
        (ndsRendererAdapterFxTree(dobj_ptr, kind, camera_gobj_ptr,
                                  initial_geometry_mode) != FALSE))
    {
        return;
    }
    /* A list of it is not recorded yet, or no record can hold it. */
    ndsRendererAdapterBeginStageTraversal();
    sNdsRendererAdapterItemSubmitActive = TRUE;
    sNdsRendererAdapterItemSubmitHead = 0u;
    ndsRendererAdapterSubmitStageDObjTreeDepth(dobj_ptr, kind, camera_gobj_ptr,
                                               initial_geometry_mode, 0u);
    sNdsRendererAdapterItemSubmitActive = FALSE;
    sNdsRendererAdapterItemSubmitHead = 0u;
    ndsRendererAdapterEndStageTraversal();
}

/* A weapon by the short way: FALSE, with nothing drawn, when it has none. Only
 * the tree callbacks draw more than the root. */
static sb32 ndsRendererAdapterSubmitWeaponShort(DObj *root, u32 kind,
                                                GObj *camera_gobj,
                                                u32 initial_geometry_mode)
{
    return (((kind == NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_TREE) ||
             (kind == NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_TREE_DLLINKS) ||
             ((root->child == NULL) && (root->sib_next == NULL))) &&
            (ndsRendererAdapterFxTree(root, kind, camera_gobj,
                                      initial_geometry_mode) != FALSE)) ? TRUE : FALSE;
}

void ndsRendererAdapterSubmitWeaponDObjTree(void *dobj_ptr, u32 kind,
                                            void *camera_gobj_ptr,
                                            u32 initial_geometry_mode)
{
    ndsRendererAdapterSubmitStageDObjTreeDepth(dobj_ptr, kind, camera_gobj_ptr,
                                               initial_geometry_mode, 0u);
}

/* A weapon, an item or an effect gave no triangle: a fault, or meant so? Most
 * are meant: a flame is particles alone, a burst egg's list is taken away, the
 * blade of a spin is hidden at first and at last, a swarm and a stage's birds
 * come in from beyond the edge. The three RejectedDrawCounts count the others:
 * a list that draws something, on a node that is not hidden nor faded, whose
 * origin lies in the picture (as PK Fire's bolt was, 2026-12-25). In a lab
 * build alone: the release neither asks nor counts. */
#if defined(NDS_TICK_HUD) && NDS_TICK_HUD
#define NDS_COUNT_REFUSED(count) ((count)++)
#define NDS_COUNT_MISSED(count, root, kind, camera_gobj)                       \
    do                                                                         \
    {                                                                          \
        if (ndsRendererAdapterTreeIsMissed(root, kind, camera_gobj) != FALSE)  \
        {                                                                      \
            (count)++;                                                         \
        }                                                                      \
    } while (0)

static sb32 ndsRendererAdapterNodeHasLook(DObj *dobj, u32 kind)
{
    const sb32 links = ((kind == NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_TREE_DLLINKS) ||
                        (kind == NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_DLLINKS)) ?
        TRUE : FALSE;
    const DObjDLLink *link = dobj->dl_link;
    const MObj *mobj;
    u32 i;

    if ((dobj->dv == NULL) ||
        (ndsRendererAdapterStageDObjDrawable(dobj, kind) == FALSE) ||
        (ndsFxVanishes(dobj) != FALSE))
    {
        return FALSE;
    }
    for (mobj = dobj->mobj; mobj != NULL; mobj = mobj->next)
    {
        if (((mobj->sub.flags & MOBJ_FLAG_PRIMCOLOR) != 0u) &&
            ((mobj->sub.primcolor.s.a >> 3) == 0u))
        {
            return FALSE;
        }
    }
    for (i = 0u; i < ((links != FALSE) ? (u32)GC_COMMON_MAX_DLLINKS : 1u); i++)
    {
        const Gfx *dl = dobj->dl;
        const NDSEntryPart *part;
        u32 known;

        if (links != FALSE)
        {
            if (link[i].list_id == (s32)NDS_RENDERER_STAGE_DL_HEADS)
            {
                break;
            }
            dl = link[i].dl;
        }
        part = (dl != NULL) ? ndsRendererEntryPartFind(dl, &known) : NULL;
        /* (A part without a group only loads state.) */
        if ((dl != NULL) && ((part == NULL) || (part->group_count != 0u)))
        {
            return TRUE;
        }
    }
    return FALSE;
}

static sb32 ndsRendererAdapterNodeInPicture(DObj *dobj, CObj *cobj)
{
    NDSRendererMatrix20p12 projection;
    NDSRendererMatrix20p12 modelview;
    NDSRendererMatrix20p12 world;
    NDSRendererMatrix20p12 m;
    const f32 scale_x = sNdsRendererAdapterMvpRecalcScaleX;
    u32 projection_valid = FALSE;
    u32 modelview_valid = FALSE;
    sb32 placed;
    u32 plane;

    ndsRendererAdapterGetFrameCameraMatrices(cobj, &projection,
                                             &projection_valid, &modelview,
                                             &modelview_valid, NULL, NULL,
                                             NULL);
    placed = ndsRendererAdapterBuildDObjWorldMatrix(dobj, &world);
    sNdsRendererAdapterMvpRecalcScaleX = scale_x;
    if ((projection_valid == FALSE) || (placed == FALSE))
    {
        return FALSE;
    }
    if (modelview_valid != FALSE)
    {
        ndsRendererMtxMul20p12(&modelview, &projection, &m);
    }
    else
    {
        m = projection;
    }
    for (plane = 0u; plane < 4u; plane++)
    {
        const u32 col = plane >> 1;
        const s64 sign = ((plane & 1u) != 0u) ? 1 : -1;
        s64 d = ((s64)m.m[3][3] + (sign * (s64)m.m[3][col])) * 4096;
        u32 axis;

        for (axis = 0u; axis < 3u; axis++)
        {
            d += ((s64)m.m[axis][3] + (sign * (s64)m.m[axis][col])) *
                 (s64)world.m[3][axis];
        }
        if (d < 0)
        {
            return FALSE;
        }
    }
    return TRUE;
}

NDS_COLD static sb32 ndsRendererAdapterTreeIsMissed(DObj *root, u32 kind,
                                                    GObj *camera_gobj)
{
    CObj *const cobj = CObjGetStruct(camera_gobj);
    const sb32 tree = ((kind == NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_TREE) ||
                       (kind == NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_TREE_DLLINKS)) ?
        TRUE : FALSE;
    DObj *dobj = root;
    u32 depth = 0u;

    for (;;)
    {
        if ((ndsRendererAdapterNodeHasLook(dobj, kind) != FALSE) &&
            (ndsRendererAdapterNodeInPicture(dobj, cobj) != FALSE))
        {
            return TRUE;
        }
        if (tree == FALSE)
        {
            return FALSE;
        }
        if (((dobj->flags & DOBJ_FLAG_HIDDEN) == 0u) && (dobj->child != NULL))
        {
            dobj = dobj->child;
            depth++;
            continue;
        }
        while ((dobj->sib_next == NULL) && (depth != 0u))
        {
            dobj = dobj->parent;
            depth--;
        }
        dobj = dobj->sib_next;
        if (dobj == NULL)
        {
            return FALSE;
        }
    }
}
#else
#define NDS_COUNT_REFUSED(count) ((void)0)
#define NDS_COUNT_MISSED(count, root, kind, camera_gobj) ((void)0)
#endif

void ndsRendererAdapterSubmitStageDObj(void *dobj_ptr, u32 kind,
                                       void *camera_gobj_ptr,
                                       u32 initial_geometry_mode)
{
    ndsRendererAdapterSubmitStageDObjNode(dobj_ptr, kind, camera_gobj_ptr,
                                          initial_geometry_mode);
}

static void ndsRendererAdapterSubmitStageDObjNode(DObj *dobj, u32 kind,
                                                  GObj *camera_gobj,
                                                  u32 initial_geometry_mode)
{
    DObjDLLink *dl_link;
    u32 i;

    if (ndsRendererAdapterStageDObjDrawable(dobj, kind) == FALSE)
    {
        return;
    }

    switch (kind)
    {
    case NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_TREE:
    case NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_DLHEAD0:
    case NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_DLHEAD1:
        if (dobj->dv != NULL)
        {
            if (sNdsRendererAdapterItemSubmitActive != FALSE)
            {
                sNdsRendererAdapterItemSubmitHead =
                    (kind == NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_DLHEAD1) ?
                        1u : 0u;
            }
            sNdsRendererAdapterEffectSubmitHead =
                (kind == NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_DLHEAD1) ? 1u : 0u;
            ndsRendererAdapterSubmitStageDL(dobj, dobj->dl, camera_gobj,
                                            initial_geometry_mode);
        }
        break;

    case NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_TREE_DLLINKS:
    case NDS_OPENING_ROOM_DRAW_CALLBACK_DOBJ_DLLINKS:
        dl_link = dobj->dl_link;
        if (dl_link == NULL)
        {
            return;
        }
        for (i = 0u; i < GC_COMMON_MAX_DLLINKS; i++, dl_link++)
        {
            if (dl_link->list_id == (s32)NDS_RENDERER_STAGE_DL_HEADS)
            {
                break;
            }
            if ((dl_link->list_id >= 0) &&
                ((u32)dl_link->list_id < NDS_RENDERER_STAGE_DL_HEADS) &&
                (dl_link->dl != NULL))
            {
                if (sNdsRendererAdapterItemSubmitActive != FALSE)
                {
                    sNdsRendererAdapterItemSubmitHead =
                        (u32)dl_link->list_id;
                }
                sNdsRendererAdapterEffectSubmitHead = (u32)dl_link->list_id;
                ndsRendererAdapterSubmitStageDL(dobj, dl_link->dl,
                                                camera_gobj,
                                                initial_geometry_mode);
            }
        }
        break;

    default:
        break;
    }
}
