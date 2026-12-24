/* BattleShip EFCommonEffects1 DamageFlyMDust: the smoke a flying fighter
 * leaves, one quad that shows seven images in turn. TEXTUAL INCLUDE ONLY.
 *
 * It goes out as an entry part (nds_renderer_native_entry_parts.c), which finds
 * the image by the MObj's TEXID and loads the matrices. Four A5I3 layers, a
 * quarter of the intensities each, keep the image's five bits of grey and of
 * alpha; there is no binary-alpha substitute. The list takes no colour from
 * the display proc: white, and the texture's alpha. */
#if NDS_RENDERER_HW_TRIANGLES
#include <nds/nds_damage_fly_mdust_texture.h>
extern volatile u32 gNdsTaskmanHeapGeneration;

volatile u32 gNdsDamageFlyMDustTexturePrepareCount;
volatile u32 gNdsDamageFlyMDustTexturePrepareFailCount;
volatile u32 gNdsDamageFlyMDustTextureBytes;
static u32 sNdsDamageFlyMDustTextureNames[7][4];
static u32 sNdsDamageFlyMDustTextureGeneration;

typedef struct NDSDamageFlyMDustFill
{
    const u8 *image;
    u32 band;
} NDSDamageFlyMDustFill;

NDS_RENDERER_COLD static s32 ndsDamageFlyMDustFill(u8 *pixels, u32 bytes, void *user)
{
    const NDSDamageFlyMDustFill *fill = user;
    u32 i;

    if (bytes != 32u * 32u) { return FALSE; }
    for (i = 0u; i < bytes; i++)
    {
        pixels[i] = ndsDamageFlyMDustLayerTexel(fill->image, i, 3u, fill->band);
    }
    return TRUE;
}

/* Prepares at most `limit` of the bands that are missing. */
NDS_RENDERER_COLD s32 ndsRendererHardwarePrepareDamageFlyMDustTextures(u32 limit)
{
    const void *asset_view = NULL;
    u32 asset_bytes = 0u;
    u32 frame;

    if (ndsRelocGetLoadedAssetView(NDS_NATIVE_DAMAGE_FLY_MDUST_ASSET,
                                  &asset_view, &asset_bytes) == FALSE)
    {
        gNdsDamageFlyMDustTexturePrepareFailCount++;
        return FALSE;
    }
    if (sNdsDamageFlyMDustTextureGeneration != gNdsTaskmanHeapGeneration)
    {
        memset(sNdsDamageFlyMDustTextureNames, 0,
               sizeof(sNdsDamageFlyMDustTextureNames));
        sNdsDamageFlyMDustTextureGeneration = gNdsTaskmanHeapGeneration;
        gNdsDamageFlyMDustTextureBytes = 0u;
    }
    for (frame = 0u; frame < 7u; frame++)
    {
        u32 offset = sNdsDamageFlyMDustFrameOffsets[frame];
        u32 band;
        if ((offset > asset_bytes) || (2048u > asset_bytes - offset))
        {
            gNdsDamageFlyMDustTexturePrepareFailCount++;
            return FALSE;
        }
        for (band = 0u; band < 4u; band++)
        {
            u16 palette[8];
            u32 index;
            NDSDamageFlyMDustFill fill;
            if (((sNdsDamageFlyMDustBandMasks[frame] & (1u << band)) == 0u) ||
                (sNdsDamageFlyMDustTextureNames[frame][band] != 0u)) { continue; }
            if (limit == 0u) { return FALSE; }
            limit--;
            for (index = 0u; index < 8u; index++)
            {
                u32 intensity = band * 8u + index;
                palette[index] = (u16)(intensity | (intensity << 5) |
                                       (intensity << 10));
            }
            fill.image = (const u8 *)asset_view + offset;
            fill.band = band;
            if (ndsRendererHardwarePrepareIFCommonCloudAtlas(
                    32u, 32u, palette, ndsDamageFlyMDustFill, &fill,
                    &sNdsDamageFlyMDustTextureNames[frame][band]) == FALSE)
            {
                gNdsDamageFlyMDustTexturePrepareFailCount++;
                return FALSE;
            }
            gNdsDamageFlyMDustTexturePrepareCount++;
            gNdsDamageFlyMDustTextureBytes += 1024u;
        }
    }
    return TRUE;
}

/* Every layer of an image is resident. */
static s32 ndsRendererDamageFlyMDustReady(u32 frame)
{
    u32 band;

    if ((frame >= NDS_NATIVE_DAMAGE_FLY_MDUST_FRAME_COUNT) ||
        (sNdsDamageFlyMDustTextureGeneration != gNdsTaskmanHeapGeneration))
    {
        return FALSE;
    }
    for (band = 0u; band < 4u; band++)
    {
        if (((sNdsDamageFlyMDustBandMasks[frame] & (1u << band)) != 0u) &&
            (sNdsDamageFlyMDustTextureNames[frame][band] == 0u))
        {
            return FALSE;
        }
    }
    return TRUE;
}

static void __attribute__((noinline, target("arm")))
ndsRendererDamageFlyMDustDraw(u32 frame)
{
    u32 bands = sNdsDamageFlyMDustBandMasks[frame];
    const u32 *name = sNdsDamageFlyMDustTextureNames[frame];

    /* TEXEL0 x SHADE over white, translucent by the texture alone. (The layers
     * of one image do not overlap.) */
    GFX_POLY_FORMAT = POLY_ALPHA(31) | POLY_CULL_BACK |
                      POLY_ID(ndsRendererNextPolyId());
    GFX_COLOR = 0x7fffu;
    for (; bands != 0u; bands >>= 1, name++)
    {
        const gl_texture_data *image;
        u32 corner;

        if ((bands & 1u) == 0u)
        {
            continue;
        }
        image = (const gl_texture_data *)glGlobalData.texturePtrs.data[*name];
        GFX_TEX_FORMAT = image->texFormat & ~NDS_RENDERER_TEXTURE_PARAM_MUTABLE_MASK;
        GFX_PAL_FORMAT = ((const gl_palette_data *)
            glGlobalData.palettePtrs.data[image->palIndex])->addr;
        GFX_BEGIN = GL_TRIANGLES;
        for (corner = 0u; corner < NDS_NATIVE_DAMAGE_FLY_MDUST_CORNER_COUNT; corner++)
        {
            GFX_TEX_COORD = sNdsDamageFlyMDustCorners[corner][0];
            NDS_GX_VERTEX16(sNdsDamageFlyMDustCorners[corner][1], 0u);
        }
    }
}

#endif /* NDS_RENDERER_HW_TRIANGLES */
