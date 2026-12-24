/* IFCommon on OAM, the game status: the countdown and end assets' metadata,
 * the effects arena, preparing the native OAM, the announcements, the end
 * bake and the asset behind each SObj. A slice of nds_ifcommon_oam.c, which
 * includes it at its end. */

/* Indexed entries own no OBJ bytes: every one of them renders through the
 * retained traffic/cloud GX atlases. This binds sprite/bitmap/size metadata
 * for all 25 assets so traffic/cloud/GO/end matching keeps working, without
 * allocating or baking indexed OBJ cells. End letters additionally check
 * the exact source RGBA32 extents. */
static s32 ndsIFCommonBindGameStatusMetadata(
    const void *file_data, size_t file_size,
    s32 (*map)(u32 source_offset, u32 bytes, u32 *out_offset))
{
    u32 asset_index;
    u32 letter;

    memset(sNdsIFCommonAssets, 0, sizeof(sNdsIFCommonAssets));
    for (asset_index = 0u; asset_index < NDS_IFCOMMON_ASSET_COUNT;
         asset_index++)
    {
        const NDSIFCommonAssetSpec *spec =
            &sNdsIFCommonAssetSpecs[asset_index];
        NDSIFCommonNativeAsset *asset = &sNdsIFCommonAssets[asset_index];
        const Sprite *sprite;
        u32 at;

        if (map(spec->offset, sizeof(*sprite), &at) == FALSE)
        {
            return FALSE;
        }
        sprite = (const Sprite *)((const u8 *)file_data + at);
        if ((at + sizeof(*sprite) > file_size) ||
            (ndsIFCommonRangeValid(file_data, file_size, sprite->bitmap,
                                   (size_t)(u16)sprite->nbitmaps *
                                       sizeof(Bitmap)) == FALSE))
        {
            return FALSE;
        }
        asset->sprite = sprite;
        asset->bitmap = sprite->bitmap;
        asset->width = (u32)(u16)sprite->width;
        asset->height = (u32)(u16)sprite->height;
        asset->tile_count = spec->tile_count;
        asset->runtime_red = spec->red;
        asset->runtime_green = spec->green;
        asset->runtime_blue = spec->blue;
        asset->runtime_env_red = spec->env_red;
        asset->runtime_env_green = spec->env_green;
        asset->runtime_env_blue = spec->env_blue;
    }
    for (letter = 0u; letter < 9u; letter++)
    {
        const NDSIFCommonNativeAsset *asset =
            &sNdsIFCommonAssets[NDS_IFCOMMON_END_FIRST + letter];

        if ((asset->width != sNdsIFCommonEndLetters[letter].source_width) ||
            (asset->height != sNdsIFCommonEndLetters[letter].source_height) ||
            (asset->sprite->bmfmt != G_IM_FMT_RGBA) ||
            (asset->sprite->bmsiz != G_IM_SIZ_32b))
        {
            return FALSE;
        }
    }
    return TRUE;
}

/* Where the draw path finds a letter's tiles: one behind the other from
 * `vram_base` on, as generate_game_status.py laid their pixels out. */
static s32 ndsIFCommonLayTiles(u32 asset_index, u32 vram_base)
{
    const NDSIFCommonAssetSpec *spec = &sNdsIFCommonAssetSpecs[asset_index];
    NDSIFCommonNativeAsset *asset = &sNdsIFCommonAssets[asset_index];
    u32 cursor = vram_base;
    u32 tile_index;

    if ((asset->sprite == NULL) || (spec->tile_count > NDS_IFCOMMON_MAX_TILES))
    {
        return FALSE;
    }
    for (tile_index = 0u; tile_index < spec->tile_count; tile_index++)
    {
        const NDSIFCommonTileSpec *tile_spec = &spec->tiles[tile_index];
        NDSIFCommonNativeTile *tile = &asset->tiles[tile_index];
        const u32 bytes = (u32)tile_spec->cell_width *
                          (u32)tile_spec->cell_height * sizeof(u16);

        if ((cursor + bytes) > NDS_IFCOMMON_OBJ_VRAM_BYTES)
        {
            return FALSE;
        }
        tile->gfx = (u16 *)((u8 *)SPRITE_GFX + cursor);
        tile->size = ndsIFCommonSpriteSize(tile_spec->cell_width,
                                           tile_spec->cell_height);
        tile->color_format = SpriteColorFormat_Bmp;
        tile->spec = *tile_spec;
        cursor += bytes;
        gNdsIFCommonNativeOamPrepareTiles++;
    }
    gNdsIFCommonNativeOamPrepareAssets++;
    return TRUE;
}

/* A bank as the build packed it: a run of zeros by its length, others with bit
 * 15 and their halfwords. TRUE when it filled the bank exactly.
 *
 * Halfword stores (VRAM drops byte stores): volatile keeps the compiler from
 * turning the loops into memset and memcpy, which left a pixel of the picture
 * before at either end of a run that begins or ends at an odd halfword.
 * scripts/check_vram_stores.py looks at the linked function, by its name. */
static s32 __attribute__((noinline))
ndsIFCommonUnpack(const u16 *stream, u32 words, u32 vram_base, u32 bank_bytes)
{
    volatile u16 *const out = (volatile u16 *)((u8 *)SPRITE_GFX + vram_base);
    const u32 out_words = bank_bytes / sizeof(u16);
    u32 at = 0u;
    u32 i = 0u;

    while ((i < words) && (at < out_words))
    {
        const u32 control = stream[i++];
        u32 count = control & 0x7fffu;

        if ((count == 0u) || ((at + count) > out_words) ||
            (((control & 0x8000u) != 0u) && ((i + count) > words)))
        {
            return FALSE;
        }
        if ((control & 0x8000u) != 0u)
        {
            while (count-- != 0u)
            {
                out[at++] = stream[i++];
            }
        }
        else
        {
            while (count-- != 0u)
            {
                out[at++] = 0u;
            }
        }
    }
    return ((at == out_words) && (i == words)) ? TRUE : FALSE;
}

static s32 ndsIFCommonEndAssetActive(u32 asset_index)
{
    const NDSIFCommonEndSlot *slots;
    u32 slot;

    if ((sNdsIFCommonPrepared == FALSE) ||
        (sNdsIFCommonAnnounceActive == FALSE) ||
        (asset_index < NDS_IFCOMMON_END_FIRST) ||
        (asset_index >= NDS_IFCOMMON_ASSET_COUNT))
    {
        return FALSE;
    }
    slots = (sNdsIFCommonAnnounceGameSet != FALSE) ?
        sNdsIFCommonGameSetSlots : sNdsIFCommonTimeUpSlots;
    for (slot = 0u; slot < 6u; slot++)
    {
        if (slots[slot].asset_index == asset_index)
        {
            return TRUE;
        }
    }
    return FALSE;
}

void ndsFxEffectsEngage(u32 mask)
{
    gNdsFxEngagementMask |= mask;
}

/* Drop the retained texture NAMES when the VRAM behind them is dropped.
 *
 * These names were cleared in exactly one place -- ndsIFCommonNativeOamInit,
 * which runs once at boot (nds_platform.c:328) -- while the allocations they
 * refer to are released on every scene change, by the
 * ndsRendererHardwareDiscardBattleStaticTextures call inside the scene-cache
 * eviction (reloc_backend_assets.c). A boot-scoped cache guarding a
 * scene-scoped resource.
 *
 * The consequence is silent and specific: ndsIFCommonNativeOamPrepareClouds
 * early-returns TRUE as soon as both cloud names and the traffic name are
 * non-zero, so after a scene reload it re-uploads NOTHING and the OAM path
 * keeps emitting handles into VRAM that has since been reused. Sprites drawn
 * from freed texture names is what the owner's rematch screenshot shows.
 *
 * This is the same shape as sNdsRendererBattleStaticTexturePrepared, which is
 * already cleared by ndsRendererHardwareDiscardTextureCache -- that latch
 * survived the bug because someone wired its invalidation; this one was
 * missed. */
s32 ndsIFCommonNativeOamIsPrepared(void)
{
    return (sNdsIFCommonPrepared != FALSE) ? TRUE : FALSE;
}

void ndsIFCommonNativeOamDiscardTextures(void)
{
    memset(sNdsIFCommonCloudTextureNames, 0,
           sizeof(sNdsIFCommonCloudTextureNames));
    sNdsIFCommonTrafficTextureName = 0u;

    /* The prepare latch, for the same reason and one level up. Its guard reads
     * `sNdsIFCommonPrepared && sNdsIFCommonPreparedFile == file_data`, which
     * LOOKS self-invalidating -- it compares the asset pointer, so a different
     * file re-prepares -- and that is exactly why it survived review. Pointer
     * identity is not identity across a rewound allocator: the reloc heap is
     * rewound between scenes (docs/BUGS.md records AdapterCount 2 as the proof),
     * so the second entry loads the same asset into the same slot, gets the same
     * address, matches the guard and returns TRUE without re-preparing -- after
     * ndsRendererHardwareDiscardBattleStaticTextures has already released the
     * cloud and traffic atlases this latch claims are resident.
     *
     * Clearing it here makes the cache scene-scoped, which is the scope it
     * always needed; within a scene the pointer compare is still valid because
     * addresses are stable there. */
    sNdsIFCommonPrepared = FALSE;
    sNdsIFCommonPreparedFile = NULL;
    sNdsIFCommonPreparedFileSize = 0u;
    sNdsIFCommonGoShownAt = 0u;
    sNdsIFCommonGoLent = FALSE;
    sNdsIFCommonEndLent = FALSE;
    /* Scene reset returns GO ownership and drops the end phase with it; the
     * next scene re-bakes GO and the source-selected ending from scratch. */
    sNdsIFCommonAnnounceActive = FALSE;
    sNdsIFCommonAnnounceGameSet = NDS_IFCOMMON_ANNOUNCE_TIME_UP;

    ndsIFCommonResetPlayerTags();
    ndsIFCommonResetItemArrow();

    gNdsIFCommonNativeOamTextureDiscardCount++;
}

/* R2-07 E2. The cloud and traffic atlases ONLY -- not the prepare latch, and
 * not the hit-spark OBJ VRAM. ndsIFCommonNativeOamDiscardTextures above is the
 * scene-teardown form and clears everything; this is the re-entry form, and the
 * difference matters because ndsIFCommonNativeOamPrepareClouds needs
 * sNdsIFCommonPrepared and sNdsIFCommonPreparedFile to still hold in order to
 * rebuild the atlases from the asset it already has.
 *
 * Why a second entry needs it: texture VRAM is allocated by libnds inside
 * glTexImage2D, and these three names are the only textures that survive
 * ndsRendererHardwareDiscardTextureCache -- PrepareClouds early-returns while
 * all three are non-zero. So entry one allocates statics first and atlases
 * after, while entry two frees and re-uploads the 24 statics AROUND atlas
 * blocks already sitting in the middle of the pool. Same bytes, different
 * layout, and the dynamic stage textures that fit on entry one no longer fit:
 * measured as TEXREJECT bit 12 (TEXIMAGE) on the second entry against a mask of
 * 0 on the first, which fails PrepareRun for run 42 and rejects the whole
 * native stage owner.
 *
 * Releasing them here restores entry one's allocation ORDER, which is what the
 * allocator actually depends on. */
void ndsIFCommonNativeOamReleaseCloudTextures(void)
{
    ndsIFCommonReleaseCloudAtlases();
    ndsIFCommonReleaseTrafficAtlas();
    gNdsIFCommonNativeOamCloudReleaseCount++;
}

void ndsIFCommonNativeOamInit(void)
{
    /* Traffic conversion and all four IFCommon atlases happen before
     * gameplay; the draw path only emits retained hardware handles. */
    gNdsIFCommonNativeOamPreparePaletteBytes = 0u;
    gNdsIFCommonNativeOamPrepareCloudTextureBytes = 0u;
    gNdsIFCommonNativeOamPrepareCloudTextureCount = 0u;
    gNdsIFCommonNativeOamPrepareCloudFailureStage = 0u;
    memset((void *)gNdsIFCommonNativeOamPrepareCloudNonzeroTexels, 0,
           sizeof(gNdsIFCommonNativeOamPrepareCloudNonzeroTexels));
    gNdsIFCommonNativeOamHotConvertCount = 0u;
    gNdsIFCommonNativeOamRuntimeUploadBytes = 0u;
    memset(sNdsIFCommonCloudTextureNames, 0,
           sizeof(sNdsIFCommonCloudTextureNames));
    sNdsIFCommonTrafficTextureName = 0u;
    sNdsIFCommonPreparedFile = NULL;
    sNdsIFCommonPreparedFileSize = 0u;
    sNdsIFCommonAnnounceActive = FALSE;
    sNdsIFCommonAnnounceGameSet = NDS_IFCOMMON_ANNOUNCE_TIME_UP;
    ndsIFCommonResetPlayerTags();
    ndsIFCommonResetCommonLetters();
    gNdsFxEngagementMask = 0u;
    gNdsFxFlashDrawCount = 0u;
    /* The battle's first OBJ write: a held frame's OBJs (the 1P intro's,
     * nds_source2d.c) still read bank E and the OAM, so the hold ends here
     * (ndsPlatformTransitionThaw), before the init and the atlas bakes. */
    ndsPlatformTransitionThaw();
    oamInit(&oamMain, SpriteMapping_Bmp_1D_128, false);
    oamClear(&oamMain, 0, 128);
    oamUpdate(&oamMain);
}

/* Fixed GO slot bases inside the GO bank. G 7168 + O 7168 + ! 3072. */
static const u32 sNdsIFCommonGoSlotBases[3] = { 0u, 7168u, 14336u };

/* Of the sub screen's spare bytes (ndsIFCommonEndBakeStore). */
__attribute__((used)) volatile u32 gNdsIFCommonEndBakedSpareBytes;

/* A battle's countdown file comes in (ndsRelocLoadIfGameStatus, which reads
 * it): this when GO's tiles are at hand, then the three streams, then the image
 * that stays. The held frame (the 1P intro's banners, the SSS) still reads bank
 * E, so GO's tiles showed through its sprites (owner 2026-10-01: intro banners
 * full of blue blocks): the hold ends here, not sooner, and the cover stands
 * until the battle presents. */
void ndsIFCommonNativeOamBeginGameStatus(void)
{
    _Static_assert(NDS_IFCOMMON_GO_BANK_BYTES == 17408u,
                   "GO bank size drifted");
    _Static_assert(NDS_IFCOMMON_END_BANK_BYTES == 20736u,
                   "end bank size drifted");
    _Static_assert(NDS_IFCOMMON_USED_BYTES <= NDS_IFCOMMON_OBJ_VRAM_BYTES,
                   "fixed banks exceed OBJ VRAM");

    ndsPlatformTransitionThaw();
    gNdsIFCommonNativeOamPrepareCount++;
    gNdsIFCommonNativeOamPrepareTicks = 0u;
    gNdsIFCommonNativeOamPrepareAssets = 0u;
    gNdsIFCommonNativeOamPrepareTiles = 0u;
    gNdsIFCommonNativeOamPrepareBytes = 0u;
    gNdsIFCommonNativeOamPreparePaletteBytes = 0u;
    gNdsIFCommonNativeOamPrepareCloudTextureBytes = 0u;
    gNdsIFCommonNativeOamPrepareCloudTextureCount = 0u;
    gNdsIFCommonNativeOamPrepareCloudFailureStage = 0u;
    memset((void *)gNdsIFCommonNativeOamPrepareCloudNonzeroTexels, 0,
           sizeof(gNdsIFCommonNativeOamPrepareCloudNonzeroTexels));
    gNdsIFCommonNativeOamPrepareProfileFrame =
        gNdsRendererProfileFrameCount;
    ndsIFCommonReleaseCloudAtlases();
    ndsIFCommonReleaseTrafficAtlas();
    ndsIFCommonResetPlayerTags();
    ndsIFCommonResetItemArrow();
    ndsIFCommonResetCommonLetters();
    sNdsIFCommonPrepared = FALSE;
    sNdsIFCommonPreparedFile = NULL;
    sNdsIFCommonPreparedFileSize = 0u;
    sNdsIFCommonGoShownAt = 0u;
    sNdsIFCommonGoLent = FALSE;
    sNdsIFCommonEndLent = FALSE;
    sNdsIFCommonAnnounceActive = FALSE;
    sNdsIFCommonAnnounceGameSet = NDS_IFCOMMON_ANNOUNCE_TIME_UP;
    /* The last scene's end banks died with its heap. */
    sNdsIFCommonEndBaked[0] = NULL;
    sNdsIFCommonEndBaked[1] = NULL;
    sNdsIFCommonEndBakedWords[0] = 0u;
    sNdsIFCommonEndBakedWords[1] = 0u;
    gNdsIFCommonEndBakedBytes = 0u;
    gNdsIFCommonEndBakedSpareBytes = 0u;
}

static u16 *ndsIFCommonEndBakeStore(u32 words);

/* `index` 0: GO, unpacked to its bank. 1 and 2: TIME UP and GAME SET, kept as
 * they are until the match ends (ndsIFCommonNativeOamPrepareAnnouncement). */
s32 ndsIFCommonNativeOamTakeStream(u32 index, const u16 *stream, u32 words)
{
    volatile u16 *kept;
    u32 i;

    if (index == 0u)
    {
        return ndsIFCommonUnpack(stream, words, NDS_IFCOMMON_GO_BANK_BASE,
                                 NDS_IFCOMMON_GO_BANK_BYTES);
    }
    /* A second reading of the file: to where the first one's lies. */
    kept = (u16 *)sNdsIFCommonEndBaked[index - 1u];
    if (kept == NULL)
    {
        kept = ndsIFCommonEndBakeStore(words);
    }
    if (kept == NULL)
    {
        NDS_DIAG(gNdsIFCommonEndBakedFailCount++);
        return FALSE;
    }
    /* Halfword stores (VRAM drops byte stores): volatile keeps the compiler
     * from turning the loop into memcpy. */
    for (i = 0u; i < words; i++)
    {
        kept[i] = stream[i];
    }
    sNdsIFCommonEndBaked[index - 1u] = (u16 *)kept;
    sNdsIFCommonEndBakedWords[index - 1u] = words;
    NDS_DIAG(gNdsIFCommonEndBakedBytes += words * sizeof(u16));
    return TRUE;
}

/* The image is in place and has its pointers. `map` turns an offset of the
 * extracted file into one of the image. */
s32 ndsIFCommonNativeOamEndGameStatus(
    const void *image, size_t bytes,
    s32 (*map)(u32 source_offset, u32 bytes, u32 *out_offset))
{
    u32 go;

    if (ndsIFCommonBindGameStatusMetadata(image, bytes, map) == FALSE)
    {
        goto failed;
    }
    for (go = 0u; go < 3u; go++)
    {
        if (ndsIFCommonLayTiles(go, NDS_IFCOMMON_GO_BANK_BASE +
                                        sNdsIFCommonGoSlotBases[go]) == FALSE)
        {
            goto failed;
        }
    }
    sNdsIFCommonPrepared = TRUE;
    sNdsIFCommonPreparedFile = image;
    sNdsIFCommonPreparedFileSize = bytes;
    gNdsIFCommonNativeOamPrepareBytes = NDS_IFCOMMON_USED_BYTES;
    gNdsIFCommonNativeOamPrepareSuccessCount++;
    return TRUE;
failed:
    gNdsIFCommonNativeOamPrepareFailCount++;
    gNdsIFCommonNativeOamLastFallbackReason = nNDSIFCommonFallbackBadAsset;
    return FALSE;
}

/* A battle announces GO once, and nothing draws its tiles again: half a second
 * after the last frame with it, long after the queue has shown that frame, the
 * 17 KB of its bank are lent for the rest of the scene, and with them the 20 KB of
 * the end bank until that is wanted (ndsIFCommonTakeEndBank). NULL before, and in
 * a scene that never drew GO (Training lays its own display there). The next
 * scene bakes GO again (ndsIFCommonNativeOamDiscardTextures). */
#define NDS_IFCOMMON_GO_REST_VBLANKS 30
_Static_assert(NDS_IFCOMMON_END_BANK_BASE ==
                   (NDS_IFCOMMON_GO_BANK_BASE + NDS_IFCOMMON_GO_BANK_BYTES),
               "the end bank follows GO's");
u32 *ndsIFCommonNativeOamLendBanks(u32 *bytes)
{
    if ((sNdsIFCommonPrepared == FALSE) || (sNdsIFCommonGoLent != FALSE) ||
        (sNdsIFCommonGoShownAt == 0u) ||
        ((s32)(ndsPlatformVBlankCount() - sNdsIFCommonGoShownAt) <
         NDS_IFCOMMON_GO_REST_VBLANKS))
    {
        return NULL;
    }
    sNdsIFCommonGoLent = TRUE;
    sNdsIFCommonEndLent = ((sNdsIFCommonAnnounceActive == FALSE) &&
                           (ndsIFCommonEndBankIdle() != FALSE)) ? TRUE : FALSE;
    *bytes = NDS_IFCOMMON_GO_BANK_BYTES +
        ((sNdsIFCommonEndLent != FALSE) ? NDS_IFCOMMON_END_BANK_BYTES : 0u);
    return (u32 *)(void *)((u8 *)SPRITE_GFX + NDS_IFCOMMON_GO_BANK_BASE);
}

/* TIME UP and GAME SET, the pause display and the common letters take the end
 * bank: what the queue recorded there is sent first, and it goes on in GO's. */
static void ndsIFCommonTakeEndBank(void)
{
    if (sNdsIFCommonEndLent != FALSE)
    {
        sNdsIFCommonEndLent = FALSE;
        ndsPlatformQueueShrink(NDS_IFCOMMON_GO_BANK_BYTES / sizeof(u32));
    }
}

/* Bake the source-selected ending into the end bank. The source SObj
 * creation seam calls this before adding the first end-message glyph, so
 * GO can still be live: GO bytes are never touched here. TIME UP (0) and
 * GAME SET (1) are source-exclusive per round and share the bank. Repeat
 * calls with the active phase upload nothing. A partial failure leaves the
 * phase inactive so a retry re-bakes cleanly without falsely reading ready. */
s32 ndsIFCommonNativeOamPrepareAnnouncement(u32 game_set)
{
    const NDSIFCommonEndSlot *slots;
    u32 start;
    u32 slot;

    if (game_set > NDS_IFCOMMON_ANNOUNCE_GAME_SET)
    {
        gNdsIFCommonNativeOamPrepareFailCount++;
        return FALSE;
    }
    if ((sNdsIFCommonPrepared == FALSE) ||
        (sNdsIFCommonPreparedFile == NULL))
    {
        gNdsIFCommonNativeOamPrepareFailCount++;
        gNdsIFCommonNativeOamLastFallbackReason =
            nNDSIFCommonFallbackNotPrepared;
        return FALSE;
    }
    if ((sNdsIFCommonAnnounceActive != FALSE) &&
        (sNdsIFCommonAnnounceGameSet == game_set))
    {
        return TRUE;
    }
    start = cpuGetTiming();
    /* TIME UP / GAME SET take the end bank the common letters live in. */
    ndsIFCommonTakeEndBank();
    ndsIFCommonResetCommonLetters();
    slots = (game_set != FALSE) ? sNdsIFCommonGameSetSlots :
                                  sNdsIFCommonTimeUpSlots;
    for (slot = 0u; slot < 6u; slot++)
    {
        if (ndsIFCommonLayTiles(slots[slot].asset_index,
                                NDS_IFCOMMON_END_BANK_BASE +
                                    slots[slot].bank_offset) == FALSE)
        {
            break;
        }
    }
    if ((slot != 6u) || (sNdsIFCommonEndBaked[game_set] == NULL) ||
        (ndsIFCommonUnpack(sNdsIFCommonEndBaked[game_set],
                           sNdsIFCommonEndBakedWords[game_set],
                           NDS_IFCOMMON_END_BANK_BASE,
                           NDS_IFCOMMON_END_BANK_BYTES) == FALSE))
    {
        for (slot = 0u; slot < 6u; slot++)
        {
            NDSIFCommonNativeAsset *dead =
                &sNdsIFCommonAssets[slots[slot].asset_index];
            u32 tile;

            for (tile = 0u; tile < NDS_IFCOMMON_MAX_TILES; tile++)
            {
                dead->tiles[tile].gfx = NULL;
            }
        }
        sNdsIFCommonAnnounceActive = FALSE;
        NDS_DIAG(gNdsIFCommonEndBakedFailCount++);
        gNdsIFCommonNativeOamPrepareFailCount++;
        gNdsIFCommonNativeOamPrepareTicks += cpuGetTiming() - start;
        gNdsIFCommonNativeOamLastFallbackReason =
            nNDSIFCommonFallbackBadAsset;
        return FALSE;
    }
    NDS_DIAG(gNdsIFCommonEndBakedDecodeCount++);
    sNdsIFCommonAnnounceActive = TRUE;
    sNdsIFCommonAnnounceGameSet = game_set;
    gNdsIFCommonNativeOamPrepareTicks += cpuGetTiming() - start;
    gNdsIFCommonNativeOamPrepareSuccessCount++;
    return TRUE;
}

s32 ndsIFCommonNativeOamPrepareClouds(void)
{
    u32 start;

    if ((sNdsIFCommonPrepared == FALSE) ||
        (sNdsIFCommonPreparedFile == NULL))
    {
        gNdsIFCommonNativeOamPrepareCloudFailureStage = 1u;
        gNdsIFCommonNativeOamPrepareFailCount++;
        return FALSE;
    }
    if ((sNdsIFCommonCloudTextureNames[0] != 0u) &&
        (sNdsIFCommonCloudTextureNames[1] != 0u) &&
        (sNdsIFCommonTrafficTextureName != 0u))
    {
        return TRUE;
    }

    start = cpuGetTiming();
    ndsIFCommonReleaseCloudAtlases();
    ndsIFCommonReleaseTrafficAtlas();
    gNdsIFCommonNativeOamPrepareCloudTextureBytes = 0u;
    gNdsIFCommonNativeOamPrepareCloudTextureCount = 0u;
    gNdsIFCommonNativeOamPrepareCloudFailureStage = 0u;
    memset((void *)gNdsIFCommonNativeOamPrepareCloudNonzeroTexels, 0,
           sizeof(gNdsIFCommonNativeOamPrepareCloudNonzeroTexels));
    if ((ndsIFCommonPrepareCloudAtlases(
             sNdsIFCommonPreparedFile,
             sNdsIFCommonPreparedFileSize) == FALSE) ||
        (ndsIFCommonPrepareTrafficAtlas(
            sNdsIFCommonPreparedFile,
            sNdsIFCommonPreparedFileSize) == FALSE))
    {
        ndsIFCommonReleaseCloudAtlases();
        ndsIFCommonReleaseTrafficAtlas();
        gNdsIFCommonNativeOamPrepareFailCount++;
        gNdsIFCommonNativeOamPrepareTicks += cpuGetTiming() - start;
        gNdsIFCommonNativeOamLastFallbackReason =
            nNDSIFCommonFallbackBadAsset;
        return FALSE;
    }
    gNdsIFCommonNativeOamPrepareTicks += cpuGetTiming() - start;
    return TRUE;
}

extern void *syTaskmanMalloc(size_t size, u32 align);

#if NDS_LOWER_PICTURE
/* Where an end stream is kept: bank H is all the lower screen's picture's and its
 * letters' (nds_lower_screen.c), and the hit sparks' bank, right behind the end
 * bank, is nobody's since they are drawn as particles: 22,528 B for the two of
 * them, 22,104 B. The caller copies halfwords and the decode reads them. */
static u16 *ndsIFCommonEndBakeStore(u32 words)
{
    const u32 bytes = ((words * (u32)sizeof(u16)) + 3u) & ~3u;
    const u32 at = gNdsIFCommonEndBakedSpareBytes;

    if ((at + bytes) <= NDS_IFCOMMON_SPARK_BANK_BYTES)
    {
        gNdsIFCommonEndBakedSpareBytes = at + bytes;
        return (u16 *)((u8 *)SPRITE_GFX + NDS_IFCOMMON_SPARK_BANK_BASE + at);
    }
    return (u16 *)syTaskmanMalloc(bytes, 4u);
}
#else
/* Where an end stream is kept (2026-10-18). Bank H is the sub screen's BG0
 * console (nds_platform.c consoleInit: 4bpp font tiles from its char base,
 * one 2 KB map at its map base), and the bytes between the font's last tile
 * and the map are drawn by nothing: 22,528 B, which hold both streams
 * (22,104 B, every one of them a match's heap before). VRAM takes no byte
 * stores, so the caller copies halfwords; the decode reads halfwords. A
 * stream that does not fit takes the scene heap, as it did. */
#define NDS_IFCOMMON_END_SPARE_BANK_BASE 0x06200000u
#define NDS_IFCOMMON_END_SPARE_BANK_BYTES 0x8000u

static u16 *ndsIFCommonEndBakeStore(u32 words)
{
    PrintConsole *console = consoleSelect(NULL);
    u32 bytes = ((words * (u32)sizeof(u16)) + 3u) & ~3u;
    uintptr_t lo;
    uintptr_t hi;
    uintptr_t at;

    consoleSelect(console);
    if ((console != NULL) && (console->consoleInitialised != false) &&
        (console->bgLayer == 0u) && ((REG_BG0CNT_SUB & BIT(7)) == 0u) &&
        (console->fontBgGfx != NULL) && (console->fontBgMap != NULL))
    {
        /* A 4bpp tile is 32 bytes. */
        lo = (uintptr_t)console->fontBgGfx +
             (((uintptr_t)console->fontCharOffset +
               (uintptr_t)console->font.numChars) * 32u);
        hi = (uintptr_t)console->fontBgMap;
        at = ((lo + 3u) & ~(uintptr_t)3u) + gNdsIFCommonEndBakedSpareBytes;
        if ((lo >= NDS_IFCOMMON_END_SPARE_BANK_BASE) && (hi > lo) &&
            (hi <= (NDS_IFCOMMON_END_SPARE_BANK_BASE +
                    NDS_IFCOMMON_END_SPARE_BANK_BYTES)) &&
            ((at + bytes) <= hi))
        {
            gNdsIFCommonEndBakedSpareBytes += bytes;
            return (u16 *)at;
        }
    }
    return (u16 *)syTaskmanMalloc(bytes, 4u);
}
#endif

#if NDS_1P_GAME
static void ndsIFCommonTrainingFrameBegin(void);
#endif

void ndsIFCommonNativeOamBeginFrame(void)
{
#if NDS_1P_GAME
    ndsIFCommonTrainingFrameBegin();
#endif
#if NDS_SHIP_TELEMETRY
    gNdsIFCommonNativeOamFrameBeginTicks = 0u;
    gNdsIFCommonNativeOamFrameCommitTicks = 0u;
#endif
    gNdsIFCommonNativeOamFrameCommitCalls = 0u;
    gNdsIFCommonNativeOamFrameClearedObjects = 0u;
    gNdsIFCommonNativeOamFrameIdle = 0u;
    sNdsIFCommonFrameNeedsCommit = FALSE;
    if (sNdsIFCommonPreviousLowestOamID < 128)
    {
        u32 start = NDS_IFCOMMON_TELEMETRY_TICK();

        gNdsIFCommonNativeOamFrameClearedObjects =
            (u32)(128 - sNdsIFCommonPreviousLowestOamID);
        oamClear(&oamMain, sNdsIFCommonPreviousLowestOamID,
                 (int)gNdsIFCommonNativeOamFrameClearedObjects);
        NDS_IFCOMMON_TELEMETRY_ADD(
            gNdsIFCommonNativeOamFrameBeginTicks, start);
        sNdsIFCommonFrameNeedsCommit = TRUE;
    }
    sNdsIFCommonNextOamID = 127;
    sNdsIFCommonMatrixCount = 0u;
#if NDS_SHIP_TELEMETRY
    gNdsIFCommonNativeOamFrameTicks = 0u;
#endif
    gNdsIFCommonNativeOamFrameRecognizedCalls = 0u;
    gNdsIFCommonNativeOamFrameDrawCalls = 0u;
    gNdsIFCommonNativeOamFrameFallbackCalls = 0u;
#if NDS_SHIP_TELEMETRY
    gNdsIFCommonNativeOamFrameSObjCount = 0u;
    gNdsIFCommonNativeOamFrameSemanticHash = NDS_IFCOMMON_HASH_SEED;
#endif
    gNdsIFCommonNativeOamFrameObjectCount = 0u;
    gNdsIFCommonNativeOamFrameCloudDrawCount = 0u;
    NDS_DIAG(gNdsIFCommonNativeOamLastFallbackReason =
        nNDSIFCommonFallbackNone);
}

static s32 ndsIFCommonAssetForSObj(const SObj *sobj)
{
    u32 asset_index;

    for (asset_index = 0u; asset_index < NDS_IFCOMMON_ASSET_COUNT;
         asset_index++)
    {
        const NDSIFCommonNativeAsset *asset =
            &sNdsIFCommonAssets[asset_index];

        if ((sobj->sprite.bitmap == asset->bitmap) &&
            ((u32)(u16)sobj->sprite.width == asset->width) &&
            ((u32)(u16)sobj->sprite.height == asset->height))
        {
            if ((asset_index == nNDSIFCommonAssetShadowInitial) ||
                (asset_index == nNDSIFCommonAssetShadowGo))
            {
                if (((u32)sobj->sprite.red != asset->runtime_red) ||
                    ((u32)sobj->sprite.green != asset->runtime_green) ||
                    ((u32)sobj->sprite.blue != asset->runtime_blue) ||
                    ((u32)sobj->envcolor.r != asset->runtime_env_red) ||
                    ((u32)sobj->envcolor.g != asset->runtime_env_green) ||
                    ((u32)sobj->envcolor.b != asset->runtime_env_blue))
                {
                    continue;
                }
            }
            else if ((asset_index >= nNDSIFCommonAssetRedDim) &&
                     (((u32)sobj->sprite.red != asset->runtime_red) ||
                      ((u32)sobj->sprite.green != asset->runtime_green) ||
                      ((u32)sobj->sprite.blue != asset->runtime_blue)))
            {
                return -2;
            }
            return (s32)asset_index;
        }
    }
    return -1;
}

static s32 ndsIFCommonMatrixForScale(u16 inverse)
{
    u32 matrix_index;

    for (matrix_index = 0u; matrix_index < sNdsIFCommonMatrixCount;
         matrix_index++)
    {
        if (sNdsIFCommonMatrixInverse[matrix_index] == inverse)
        {
            return (s32)matrix_index;
        }
    }
    if (sNdsIFCommonMatrixCount >= 32u)
    {
        return -1;
    }
    matrix_index = sNdsIFCommonMatrixCount++;
    sNdsIFCommonMatrixInverse[matrix_index] = inverse;
    oamRotateScale(&oamMain, (int)matrix_index, 0, inverse, inverse);
    return (s32)matrix_index;
}

#if NDS_SHIP_TELEMETRY
static void ndsIFCommonRecordSemantic(const SObj *sobj, u32 asset_index)
{
    u32 hash = gNdsIFCommonNativeOamFrameSemanticHash;

    hash = ndsIFCommonHashMix(hash, asset_index);
    hash = ndsIFCommonHashMix(hash, ndsIFCommonFloatBits(sobj->pos.x));
    hash = ndsIFCommonHashMix(hash, ndsIFCommonFloatBits(sobj->pos.y));
    hash = ndsIFCommonHashMix(hash,
                             ndsIFCommonFloatBits(sobj->sprite.scalex));
    hash = ndsIFCommonHashMix(hash,
                             ndsIFCommonFloatBits(sobj->sprite.scaley));
    hash = ndsIFCommonHashMix(
        hash, ((u32)sobj->sprite.red << 24) |
                  ((u32)sobj->sprite.green << 16) |
                  ((u32)sobj->sprite.blue << 8) | sobj->sprite.alpha);
    hash = ndsIFCommonHashMix(
        hash, ((u32)sobj->envcolor.r << 24) |
                  ((u32)sobj->envcolor.g << 16) |
                  ((u32)sobj->envcolor.b << 8) | sobj->envcolor.a);
    hash = ndsIFCommonHashMix(hash, sobj->sprite.attr);
    gNdsIFCommonNativeOamFrameSemanticHash = hash;
    gNdsIFCommonNativeOamFrameSObjCount++;
}
#endif

static u32 ndsIFCommonBitmapAlpha(u8 source_alpha)
{
    if (source_alpha == 0u)
    {
        return 0u;
    }
    return (((u32)source_alpha * 15u) + 127u) / 255u;
}
