/* Native renderer, the hit effects that are one quad each
 * (nds/nds_effect_quads.h): their three sheets, made from the effect files in
 * RAM, and their words in the particles' packet. A hard hit shows up to a dozen
 * at once; src/port/nds_effect_quads.c hands them to the particle pass. A slice
 * of nds_renderer.c. */

#include <nds/nds_effect_quads.h>

volatile u32 gNdsEffectSheetFailCount;
u32 gNdsEffectSheetsResident;
u32 gNdsEffectSheetsScene;
static NDSRendererWhispyNativeBinding sNdsEffectSheets[NDS_EFFECT_SHEETS];
/* The frame a sheet last found no room in: asked again a second later. */
static u32 sNdsEffectSheetRefused[NDS_EFFECT_SHEETS];

typedef struct NDSEffectSheetFill
{
    const u8 *files[2];
    u32 sheet;
} NDSEffectSheetFill;

NDS_RENDERER_COLD static s32 ndsRendererEffectSheetFill(u8 *pixels, u32 bytes,
                                                        void *user_data)
{
    const NDSEffectSheetFill *fill = user_data;
    u32 kind;

    memset(pixels, 0, bytes);
    for (kind = 0u; kind < nNDSEffectQuadKindNum; kind++)
    {
        if (dNDSEffectQuads[kind].sheet == fill->sheet)
        {
            ndsEffectSheetDraw(
                kind, fill->files[dNDSEffectQuads[kind].file - NDS_EFFECT_FILE1],
                pixels);
        }
    }
    return TRUE;
}

NDS_RENDERER_COLD static s32 ndsRendererEffectSheetUpload(
    const NDSEffectSheetFill *fill, const u16 *palette, u32 *name)
{
    const NDSEffectSheetDesc *desc = &dNDSEffectSheets[fill->sheet];

    return ndsRendererHardwarePrepareIFCommonPal16Atlas(
        desc->width, desc->height, palette, ndsRendererEffectSheetFill,
        (void *)fill, name);
}

/* What a pass binds a prepared texture by. One that got no palette is given
 * back, and FALSE. */
NDS_RENDERER_COLD static s32 ndsRendererEffectSheetBind(
    u32 *name, NDSRendererWhispyNativeBinding *binding)
{
    int palette_format = -1;

    if (*name != 0u)
    {
        glGetColorTableParameterEXT(GL_TEXTURE_2D, GL_COLOR_TABLE_FORMAT_EXT,
                                    &palette_format);
    }
    if (palette_format < 0)
    {
        ndsRendererHardwareReleaseIFCommonCloudAtlas(name);
        return FALSE;
    }
    binding->texture_name = *name;
    binding->texture_format = (u32)glGetTexParameter();
    binding->palette_format = (u32)palette_format;
    binding->palette_name = (s32)glGlob->activePalette;
    binding->valid = TRUE;
    return TRUE;
}

NDS_RENDERER_COLD s32 ndsRendererHardwareImageWords(NDSRendererImage *image)
{
    NDSRendererWhispyNativeBinding binding;

    if (ndsRendererEffectSheetBind(&image->name, &binding) == FALSE)
    {
        return FALSE;
    }
    image->format = binding.texture_format;
    image->palette = binding.palette_format;
    image->palette_name = binding.palette_name;
    return TRUE;
}

/* TRUE when the sheet is resident. A match brings the common two before GO and
 * the fire's when it is first drawn; by then the banks that hold the fighters'
 * textures are locked, and their holes are asked last. */
NDS_RENDERER_COLD s32 ndsRendererHardwarePrepareEffectSheet(u32 sheet)
{
    NDSEffectSheetFill fill = { .sheet = sheet };
    u16 palette[16];
    u32 name = 0u;
    u32 bytes[2] = { 0u, 0u };

    if (gNdsEffectSheetsScene != gNdsTaskmanHeapGeneration)
    {
        gNdsEffectSheetsResident = 0u;
        memset(sNdsEffectSheetRefused, 0, sizeof(sNdsEffectSheetRefused));
        gNdsEffectSheetsScene = gNdsTaskmanHeapGeneration;
    }
    if (((gNdsEffectSheetsResident >> sheet) & 1u) != 0u)
    {
        return TRUE;
    }
    if ((sNdsEffectSheetRefused[sheet] != 0u) &&
        ((gNdsRendererProfileFrameCount - sNdsEffectSheetRefused[sheet]) < 60u))
    {
        return FALSE;
    }
    if ((ndsRelocGetLoadedAssetView(NDS_EFFECT_FILE1,
                                    (const void **)&fill.files[0],
                                    &bytes[0]) != FALSE) &&
        (ndsRelocGetLoadedAssetView(NDS_EFFECT_FILE2,
                                    (const void **)&fill.files[1],
                                    &bytes[1]) != FALSE) &&
        (bytes[0] >= NDS_EFFECT_FILE1_BYTES) &&
        (bytes[1] >= NDS_EFFECT_FILE2_BYTES))
    {
        ndsEffectSheetPalette(
            sheet, fill.files[(sheet == NDS_EFFECT_SHEET_FIRE) ? 1u : 0u],
            palette);
        if ((ndsRendererEffectSheetUpload(&fill, palette, &name) == FALSE) &&
            (ndsFtrLeanAdmitOpenHoles() != FALSE))
        {
            (void)ndsRendererEffectSheetUpload(&fill, palette, &name);
            ndsFtrLeanAdmitCloseHoles();
        }
    }
    if (ndsRendererEffectSheetBind(&name, &sNdsEffectSheets[sheet]) == FALSE)
    {
        gNdsEffectSheetFailCount++;
        sNdsEffectSheetRefused[sheet] = gNdsRendererProfileFrameCount | 1u;
        return FALSE;
    }
    gNdsEffectSheetsResident |= 1u << sheet;
    return TRUE;
}

/* A point (w 256) or a side (w 0) of the world in the batch's space, Q8. */
static void __attribute__((noinline, target("arm"), optimize("Os")))
ndsRendererEffectQuadPlace(const s32 from[3], s32 w, s32 to[3])
{
    u32 axis;

    for (axis = 0u; axis < 3u; axis++)
    {
        to[axis] = (sNdsRendererParticleViewSpace == FALSE) ? from[axis] :
            (s32)((((s64)sNdsRendererParticleModelview.m[0][axis] * from[0]) +
                   ((s64)sNdsRendererParticleModelview.m[1][axis] * from[1]) +
                   ((s64)sNdsRendererParticleModelview.m[2][axis] * from[2]) +
                   ((s64)sNdsRendererParticleModelview.m[3][axis] * w)) >> 12);
    }
}

/* A quad past what the batch's coordinates hold is left out.
 *
 * They are opaque where their images are, and the pass gives everything in it
 * one depth, so the particles that follow would lose where they overlap. The
 * corners run clockwise for that: over the back of an opaque polygon the depth
 * test lets a front of the same depth through, and the glow lies over the
 * spark as the source's later pass draws it. */
void __attribute__((noinline, target("arm"), optimize("Os")))
ndsRendererSubmitEffectQuads(const NDSEffectQuad *quad, u32 count)
{
    /* Each corner's two words among the quad's sixteen. */
    static const u8 word[4] = { 3u, 7u, 10u, 14u };

    for (; count != 0u; quad++, count--)
    {
        const NDSRendererWhispyNativeBinding *binding =
            &sNdsEffectSheets[quad->sheet];
        /* (A sheet's last column and row, never its neighbour's first.) */
        const u32 s0 = (u32)quad->x << 4;
        const u32 s1 = (((u32)quad->x + quad->width) << 4) - 1u;
        const u32 t0 = (u32)quad->y << 20;
        const u32 t1 = ((((u32)quad->y + quad->height) << 4) - 1u) << 16;
        s32 center[3];
        s32 right[3];
        s32 up[3];
        u32 extent = 0u;
        u32 drop;
        u32 corner;
        u32 axis;
        u32 made[16];
        u32 *out;

        ndsRendererEffectQuadPlace(quad->center_q8, 256, center);
        ndsRendererEffectQuadPlace(quad->right_q8, 0, right);
        ndsRendererEffectQuadPlace(quad->up_q8, 0, up);
        /* Under a power of two exactly when every part is. */
        for (axis = 0u; axis < 3u; axis++)
        {
            extent |= ndsRendererParticleAbsQ8(center[axis]) +
                      ndsRendererParticleAbsQ8(right[axis]) +
                      ndsRendererParticleAbsQ8(up[axis]) +
                      NDS_RENDERER_PARTICLE_EXTENT_GUARD_Q8;
        }
        drop = (NDS_RENDERER_PARTICLE_COORD_SHIFT - 4u) + 15u;
        if (((extent >> (drop + sNdsRendererParticleScaleShift)) != 0u) &&
            (ndsRendererParticleViewGrow(binding, 31u, extent) == FALSE))
        {
            continue;
        }
        drop += sNdsRendererParticleScaleShift - 15u;
        if (((sNdsRendererParticleQuadOpen == 0u) ||
             (sNdsRendererParticlePacketStateDirty != FALSE) ||
             (sNdsRendererParticleQuadTexture != binding->texture_name) ||
             (sNdsRendererParticleQuadPalette != 0u) ||
             (sNdsRendererParticleQuadAlpha != 31u)) &&
            (ndsRendererParticleViewMaterial(binding, NULL, 31u) == FALSE))
        {
            continue;
        }
        for (corner = 0u; corner < 4u; corner++)
        {
            s32 at[3];

            for (axis = 0u; axis < 3u; axis++)
            {
                const s32 value = center[axis] +
                    (((corner & 2u) != 0u) ? right[axis] : -right[axis]) +
                    ((((corner + 1u) & 2u) != 0u) ? up[axis] : -up[axis]);

                at[axis] = (value + ((value >> 31) & ((1 << drop) - 1))) >>
                           drop;
            }
            made[word[corner]] = ((u32)at[0] & 0xffffu) | ((u32)at[1] << 16);
            made[word[corner] + 1u] = (u32)at[2] & 0xffffu;
        }
        made[0] = FIFO_COMMAND_PACK(
            FIFO_COLOR, FIFO_TEX_COORD, FIFO_VERTEX16, FIFO_TEX_COORD);
        made[1] = 0x7fffu;
        made[2] = s0 | t0;
        made[5] = s0 | t1;
        made[6] = FIFO_COMMAND_PACK(
            FIFO_VERTEX16, FIFO_TEX_COORD, FIFO_VERTEX16, FIFO_TEX_COORD);
        made[9] = s1 | t1;
        made[12] = s1 | t0;
        made[13] = FIFO_COMMAND_PACK(
            FIFO_VERTEX16, FIFO_NOP, FIFO_NOP, FIFO_NOP);
        out = ndsRendererWhispyPacketReserve(16u);
        if (out == NULL)
        {
            return;
        }
        ndsRendererPacketBurst(out, made, 16u);
        sNdsRendererWhispyPacket.generic_words += 16u;
    }
}
