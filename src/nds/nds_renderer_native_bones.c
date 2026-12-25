/* The renderer's half of the bones an electric hit shows (include/nds/
 * nds_fighter_bones.h): their pictures, and the way of a finished list to the engine.
 * A slice of nds_renderer.c. */

/* What stays free of texture memory: the bones come last, and the match's own pictures
 * must never have to go for them. (They take a KB a fighter at most. Two heavy matches had
 * 208 and 228 KB free when they came, and 57 and 94 at the lowest of a minute with every
 * item.) */
#define NDS_BONES_TEXELS_KEEP_FREE (24u * 1024u)

/* The texture memory nobody has. */
static NDS_RENDERER_COLD u32 ndsRendererTexelsFree(void)
{
    const s_vramBlock *const memory = glGlobalData.vramBlocks[0];
    const s_SingleBlock *block = (memory != NULL) ? memory->firstBlock : NULL;
    u32 bytes = 0u;

    for (; block != NULL; block = block->node[1])
    {
        bytes += (block->indexOut == 0u) ? block->blockSize : 0u;
    }
    return bytes;
}

NDS_RENDERER_COLD s32 ndsRendererBonesPicture(const NDSBonesPicture *picture,
                                              const void *texels,
                                              const u16 *palette, u32 palettes,
                                              u32 *teximage, u32 *pltt)
{
    const u32 sixteen = (picture->format == 3u) ? TRUE : FALSE;
    const u32 bytes = (64u << (picture->width + picture->height)) >>
        ((sixteen != FALSE) ? 1u : 0u);
    const gl_texture_data *image;
    int name = 0;
    s32 made;

    if (ndsRendererTexelsFree() < bytes + NDS_BONES_TEXELS_KEEP_FREE)
    {
        return FALSE;
    }
    ndsRendererHardwareEndBatch();
    if (ndsRendererHardwareFencedGlGenTextures(1, &name) == 0)
    {
        return FALSE;
    }
    /* (Nothing makes room: no other picture goes for a bone.) */
    ndsRendererHardwareBindTextureState(name);
    made = ndsRendererHardwareFencedGlTexImage2D(
        GL_TEXTURE_2D, 0, (sixteen != FALSE) ? GL_RGB16 : GL_RGB32_A3,
        (int)picture->width, (int)picture->height, 0,
        (int)((u32)TEXGEN_TEXCOORD |
              (((picture->colours & NDS_BONES_PICTURE_CLEAR) != 0u) ?
                   (u32)GL_TEXTURE_COLOR0_TRANSPARENT : 0u)), texels);
    image = ndsRendererEntryPartImage((u32)name);
    if (made != 0)
    {
        glColorTableEXT(GL_TEXTURE_2D, 0,
                        (u16)(palettes * ((sixteen != FALSE) ? 16u : 32u)), 0, 0,
                        palette);
        made = (image->palIndex != 0u) ? 1 : 0;
    }
    if (made != 0)
    {
        *teximage = (u32)image->texFormat;
        *pltt = ndsRendererEntryPartPalette(image);
    }
    else
    {
        ndsRendererHardwareFencedGlDeleteTextures(1, &name);
    }
    /* Whoever draws next binds his own. */
    sNdsRendererHardwareBoundTextureName = 0u;
    sNdsRendererHardwareActiveTextureEntry = NULL;
    return (made != 0) ? TRUE : FALSE;
}

/* As ndsFtrLeanPacketSteadyPatch writes it. */
void ndsRendererBonesProjection(u32 *words, const NDSRendererMatrix20p12 *projection,
                                u32 corner)
{
    const u32 shift = NDS_RENDERER_HW_WORLD_UNIT_SHIFT - (2u - corner);
    u32 i;

    for (i = 0u; i < 12u; i++)
    {
        words[i] = (u32)projection->m[i >> 2][i & 3u];
    }
    for (i = 0u; i < 4u; i++)
    {
        words[12u + i] = (u32)ndsRendererRoundShiftS32Signed(projection->m[3][i],
                                                             shift);
    }
}

NDS_RENDERER_COLD u32 ndsRendererBonesLight(s32 x, s32 y, s32 z)
{
    return ndsFighterPacketLightWord(x, y, z);
}

/* What ndsFtrLeanPacketSubmit does around a fighter's list, for one that is not the
 * lean path's. */
void ndsRendererBonesSend(const u32 *words, u32 count, u32 triangles)
{
    ndsRendererHardwareEndBatch();
    glEnable(GL_TEXTURE_2D);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_FOG);
    sNdsRendererHardwareSubmitClassCounts[
        NDS_RENDERER_HW_SUBMIT_RAW_Z_CURRENT_MATRIX] += triangles;
    sNdsRendererHardwareSubmitted = TRUE;
    sNdsRendererFastTriangleCount += triangles;
    NDS_GX_DMA0_WAIT(6u);
    ndsGxsCall(words, count);
    sNdsFighterPacketDmaPending = 1u;

    ndsRendererHardwareInvalidateGXState(NDS_RENDERER_GX_STATE_ALL);
    sNdsRendererHardwareBoundTextureName = 0u;
    ndsRendererForgetLibndsTexture();
    sNdsRendererHardwareActiveTextureEntry = NULL;
    sNdsGxLastProjection = NULL;
    sNdsRendererHardwareMatrixMode =
        NDS_RENDERER_HW_MATRIX_MODE_RAW_COMPOSED;
    sNdsRendererHardwareMatrixGeneration = ndsRendererNextMatrixGeneration();
    sNdsRendererHardwareMatrixLoaded = FALSE;
}
