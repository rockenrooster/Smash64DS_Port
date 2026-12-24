/* Native renderer, the images of Remix's own effects (scripts/p4/p4_effects.py):
 * the purple explosion of Ganondorf's foot, the dark cross of a hit of his and
 * the flames on whom it hit. They stand on four sheets behind the particle
 * atlas's, and are drawn as its cells are; a match without a content that asks
 * for them has none. A slice of nds_renderer.c. */

#define NDS_P4_EFFECT_PATH "nitro:/p4/effects.bin"

typedef struct NDSP4EffectSheet
{
    u16 texels;                     /* their place in the file */
    u16 bytes;                      /* none: the texels of the sheet before */
    u16 palette;                    /* its place */
    u8 width;
    u8 height;
    u8 format;
    u8 colors;
} NDSP4EffectSheet;

#define NDS_P4_EFFECT_SHEET(texels_, bytes_, width_, height_, format_,       \
                            palette_, colors_)                               \
    { texels_, bytes_, palette_, width_, height_, format_, colors_ },
static const NDSP4EffectSheet sNdsP4EffectSheets[NDS_P4_EFFECT_SHEETS] = {
    NDS_P4_EFFECT_SHEET_ROWS(NDS_P4_EFFECT_SHEET)
};
#undef NDS_P4_EFFECT_SHEET

volatile u32 gNdsP4EffectSheetFailCount;
/* A bit a sheet that was asked for in this scene. */
static u32 sNdsP4EffectSheetsTried;
static u32 sNdsP4EffectSheetsScene;

typedef struct NDSP4EffectFill
{
    FILE *file;
    u32 at;
} NDSP4EffectFill;

NDS_RENDERER_COLD static s32 ndsRendererP4EffectRead(u8 *to, u32 bytes,
                                                     void *user_data)
{
    const NDSP4EffectFill *from = user_data;

    return ((ndsRendererHardwareFencedTextureFseek(from->file, (long)from->at,
                                                   SEEK_SET) == 0) &&
            (ndsRendererHardwareFencedTextureFread(to, 1, bytes, from->file) ==
             bytes)) ? TRUE : FALSE;
}

/* FALSE when the match should have the sheet and it is not there. It is asked
 * for once a match: a card that fails to read would be read each tick. */
NDS_RENDERER_COLD s32 ndsRendererHardwarePrepareP4EffectSheet(u32 index)
{
    static const u8 contents[] = NDS_P4_EFFECT_CONTENTS;
    const NDSP4EffectSheet *desc = &sNdsP4EffectSheets[index];
    const u32 sheet = NDS_PARTICLE_QUAD_ATLAS_SHEETS + index;
    NDSP4EffectFill fill;
    u16 palette[16];
    u32 name = 0u;
    u32 i;

    for (i = 0u; (i < ARRAY_COUNT(contents)) &&
                 (ndsRendererEntryEffectP4ContentInMatch(contents[i]) == FALSE);
         i++)
    {
    }
    if (sNdsP4EffectSheetsScene != gNdsTaskmanHeapGeneration)
    {
        sNdsP4EffectSheetsScene = gNdsTaskmanHeapGeneration;
        sNdsP4EffectSheetsTried = 0u;
    }
    if ((i == ARRAY_COUNT(contents)) ||
        (sNdsRendererParticleAtlasBinding[sheet].valid != FALSE))
    {
        return TRUE;
    }
    if ((sNdsRendererParticleAtlasPrepared == 0u) ||
        (((sNdsP4EffectSheetsTried >> index) & 1u) != 0u))
    {
        return FALSE;
    }
    sNdsP4EffectSheetsTried |= 1u << index;
    fill.file = ndsRendererHardwareFencedTextureFopen(NDS_P4_EFFECT_PATH, "rb");
    if (fill.file != NULL)
    {
        fill.at = desc->palette;
        if (ndsRendererP4EffectRead((u8 *)palette, desc->colors * 2u, &fill) !=
            FALSE)
        {
            const u32 clear = (desc->format == GL_RGB16) ? TRUE : FALSE;

            fill.at = desc->texels;
            if (desc->bytes == 0u)
            {
                (void)ndsRendererHardwarePrepareIFCommonAlias(
                    (u32)sNdsRendererParticleAtlasName[sheet - 1u],
                    desc->width, desc->height, desc->format, palette,
                    desc->colors, clear, &name);
            }
            else if ((ndsRendererHardwarePrepareIFCommonAtlas(
                          desc->width, desc->height, desc->format, palette,
                          desc->colors, ndsRendererP4EffectRead, &fill, &name,
                          clear) == FALSE) &&
                     (ndsFtrLeanAdmitOpenHoles() != FALSE))
            {
                (void)ndsRendererHardwarePrepareIFCommonAtlas(
                    desc->width, desc->height, desc->format, palette,
                    desc->colors, ndsRendererP4EffectRead, &fill, &name,
                    clear);
                ndsFtrLeanAdmitCloseHoles();
            }
        }
        (void)ndsRendererHardwareFencedTextureFclose(fill.file);
    }
    if (ndsRendererEffectSheetBind(
            &name, &sNdsRendererParticleAtlasBinding[sheet]) == FALSE)
    {
        gNdsP4EffectSheetFailCount++;
        return FALSE;
    }
    sNdsRendererParticleAtlasName[sheet] = (int)name;
    sNdsParticleMaterialGen++;
    sNdsRendererParticlePacketStateDirty = TRUE;
    return TRUE;
}
