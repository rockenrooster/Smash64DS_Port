/* The hit's slash of EFCommonEffects1: its images and the words of its two
 * arcs, TEXTUAL INCLUDE ONLY.
 *
 * File 83 roots 0x75A0 and 0x7668 hang one under the other in
 * dEFManagerDamageSlashEffectDesc's tree and go out as entry parts
 * (nds_renderer_native_entry_parts.c). Up to seven slashes stand at once. */
#if NDS_RENDERER_HW_TRIANGLES

volatile u32 gNdsDamageSlashTexturePrepareCount;
volatile u32 gNdsDamageSlashTexturePrepareFailCount;

static u32 sNdsDamageSlashTextureNames[NDS_NATIVE_DAMAGE_SLASH_TEXTURE_COUNT];
static u32 sNdsDamageSlashTextureGeneration;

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

/* All thirteen images of the MaterialAnim before the first battle frame:
 * 10,752 bytes of PAL16 (8 x 32x64 and 5 x 32x32), so that a draw only picks a
 * name by the MObj's TEXID. */
NDS_RENDERER_COLD s32 ndsRendererHardwarePrepareDamageSlashTextures(void)
{
    const void *asset_view = NULL;
    const u8 *asset_base;
    u32 asset_bytes = 0u;
    NDSRendererConfig config;
    u32 slot;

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

static s32 ndsRendererDamageSlashReady(u32 arc, u32 frame)
{
    const u32 first = (arc == 0u) ? 0u : NDS_NATIVE_DAMAGE_SLASH_CHILD0_TEXTURE_COUNT;

    return ((sNdsDamageSlashTextureGeneration == gNdsTaskmanHeapGeneration) &&
            (sNdsDamageSlashTextureNames[first + frame] != 0u)) ? TRUE : FALSE;
}

static void __attribute__((noinline, target("arm")))
ndsRendererDamageSlashDraw(u32 arc, u32 frame)
{
    const u32 first = (arc == 0u) ? 0u : NDS_NATIVE_DAMAGE_SLASH_CHILD0_TEXTURE_COUNT;
    const gl_texture_data *const image = (const gl_texture_data *)
        glGlobalData.texturePtrs.data[sNdsDamageSlashTextureNames[first + frame]];
    const u32 (*corner)[2] = sNdsDamageSlashCorners[arc];
    u32 left = NDS_NATIVE_DAMAGE_SLASH_CORNER_COUNT;

    GFX_TEX_FORMAT = (image->texFormat & ~NDS_RENDERER_TEXTURE_PARAM_MUTABLE_MASK) |
                     TEXGEN_TEXCOORD;
    GFX_PAL_FORMAT = ((const gl_palette_data *)
        glGlobalData.palettePtrs.data[image->palIndex])->addr;
    /* TEXEL0 x SHADE over white. The slash has always been drawn without the
     * translucent mode of its list, so its MObj's alpha does not count. */
    GFX_POLY_FORMAT = POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(1u + arc);
    GFX_COLOR = 0x7fffu;
    GFX_BEGIN = GL_TRIANGLES;
    do
    {
        GFX_TEX_COORD = (*corner)[0];
        GFX_VERTEX16 = (*corner)[1];
        GFX_VERTEX16 = 0u;
        corner++;
    } while (--left != 0u);
}

#endif /* NDS_RENDERER_HW_TRIANGLES */
