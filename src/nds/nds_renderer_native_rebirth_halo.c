/* Native renderer, the rebirth halo: three lists of its tree as the generator
 * finished them (nds_rebirth_halo.generated.inc). A slice of nds_renderer.c.
 * They go out as entry parts (nds_renderer_native_entry_parts.c), which load
 * the matrices and the light. Only the light is live: the body turns in it. */

/* 0x2378 the platform's body, 0x2a88 the beam, 0x27e8 the turning leaves:
 * which one, from 1; 0 for any other list. */
static u32 ndsRendererRebirthHaloList(u32 owner_asset_id, u32 root_offset)
{
    return (owner_asset_id != 85u) ? 0u : (root_offset == 0x2378u) ? 1u :
        (root_offset == 0x2a88u) ? 2u : (root_offset == 0x27e8u) ? 3u : 0u;
}

static const u8 sNdsRebirthHaloFirstGroup[4] = { 0u, 4u, 5u, 6u };

static s32 ndsRendererRebirthHaloReady(u32 list)
{
    u32 g;

    for (g = sNdsRebirthHaloFirstGroup[list - 1u];
         g < sNdsRebirthHaloFirstGroup[list]; g++)
    {
        const u32 texture = sNdsRebirthHaloGroups[g].texture;

        if ((texture != 0xffu) &&
            (sNdsRendererRebirthHaloTextureName[texture] == 0u))
        {
            return FALSE;
        }
    }
    return TRUE;
}

static void __attribute__((noinline, target("arm")))
ndsRendererRebirthHaloDraw(u32 list, const NDSRendererHardwareLightDirection *light)
{
    const NDSRebirthHaloGroup *group =
        &sNdsRebirthHaloGroups[sNdsRebirthHaloFirstGroup[list - 1u]];
    const NDSRebirthHaloGroup *const end =
        &sNdsRebirthHaloGroups[sNdsRebirthHaloFirstGroup[list]];

    for (; group != end; group++)
    {
        const NDSRebirthHaloCorner *corner = &sNdsRebirthHaloCorners[group->first_corner];
        const NDSRebirthHaloCorner *const last = corner + group->corner_count;
        const u32 *const normals = &sNdsRebirthHaloNormals[group->first_normal];
        u32 before = 0xffffffffu;
        u32 shade[8];
        u32 i;

        if (group->texture != 0xffu)
        {
            const gl_texture_data *const image = (const gl_texture_data *)
                glGlobalData.texturePtrs.data[
                    sNdsRendererRebirthHaloTextureName[group->texture]];

            GFX_TEX_FORMAT = (image->texFormat & ~NDS_RENDERER_TEXTURE_PARAM_MUTABLE_MASK) |
                             group->params;
            GFX_PAL_FORMAT = ((const gl_palette_data *)
                glGlobalData.palettePtrs.data[image->palIndex])->addr;
        }
        else
        {
            GFX_TEX_FORMAT = 0u;
            GFX_PAL_FORMAT = 0u;
        }
        if (group->shade == 1u)
        {
            /* The source's 0xffffff light over 0xb3b3b3. */
            GFX_DIFFUSE_AMBIENT = 0x5ad67fffu;
        }
        else if (group->shade == 2u)
        {
            for (i = 0u; i < group->normal_count; i++)
            {
                /* 0xffffff over 0xcccccc, all greys: ambient + 255 n / 127. */
                const u32 n = normals[i];
                s32 dot = ((s32)(s8)n * light->x) + ((s32)(s8)(n >> 8) * light->y) +
                          ((s32)(s8)(n >> 16) * light->z);
                u32 grey;

                dot = (dot <= 0) ? 0 : (dot >= 127 * 127) ? 127 :
                    (s32)ndsRendererHardwareDivideLitDotBy127((u32)dot);
                grey = 0xccu + ((u32)dot * 2u) + ((dot == 127) ? 1u : 0u);
                grey = ((grey > 255u) ? 255u : grey) >> 3;
                shade[i] = RGB15(grey, grey, grey);
            }
        }
        GFX_POLY_FORMAT = group->poly_fmt;
        GFX_BEGIN = GL_TRIANGLES;
        if (group->shade == 0u)
        {
            GFX_COLOR = 0x7fffu;
        }
        for (; corner != last; corner++)
        {
            const u32 normal = corner->z_normal >> 16;

            if ((group->shade != 0u) && (normal != before))
            {
                before = normal;
                if (group->shade == 1u)
                {
                    GFX_NORMAL = normals[normal];
                }
                else
                {
                    GFX_COLOR = shade[normal];
                }
            }
            GFX_TEX_COORD = corner->uv;
            GFX_VERTEX16 = corner->xy;
            GFX_VERTEX16 = corner->z_normal;
        }
    }
}
