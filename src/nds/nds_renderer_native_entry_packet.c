/* Native renderer, entry effects: the lit corners (the normal and light
 * words) and the fast-corner loops. A slice of nds_renderer.c. */

/* libnds's NORMAL_PACK does not mask its z argument -- it is
 * `(x & 0x3FF) | ((y & 0x3FF) << 10) | (z << 20)` -- so a negative z sign-
 * extends into bits 30 and 31. Those bits are unused in GFX_NORMAL but are the
 * *light number* in GFX_LIGHT_VECTOR, so NORMAL_PACK(0, 0, -511) writes
 * 0xE0100000: light 3, which POLY_FORMAT never enables. Light 0 kept its
 * power-on zero vector, every dot product was zero, and the fighters rendered
 * with ambient only. Mask all three components. */
#define NDS_NORMAL_PACK(x, y, z) \
    ((((u32)(x)) & 0x3ffu) | \
     (((((u32)(y)) & 0x3ffu)) << 10) | \
     (((((u32)(z)) & 0x3ffu)) << 20))

/* Source normals are s8 with 1.0 == 127; the DS normal is 10-bit signed with
 * 1.0 == 0x1ff. Load time, so the exact scale costs nothing. */
static s32 ndsRendererNormalComponent(s32 source)
{
    s32 scaled = (source * 0x1ff) / 127;

    if (scaled > 511) { scaled = 511; }
    if (scaled < -512) { scaled = -512; }
    return scaled;
}

/* The entry-effect owner's two words in the same units: a corner's source
 * normal, and light 0 from a prepared direction (model space, normalised to
 * 127), negated for the engine's max(0, -L.N). */
static inline u32 ndsRendererEntryEffectNormalWord(
    const NDSRendererInputVertex *vtx)
{
    return NDS_NORMAL_PACK(
        (int)ndsRendererNormalComponent((s32)(s8)vtx->r),
        (int)ndsRendererNormalComponent((s32)(s8)vtx->g),
        (int)ndsRendererNormalComponent((s32)(s8)vtx->b));
}

static inline u32 ndsRendererEntryEffectLightWord(
    const NDSRendererHardwareLightDirection *direction)
{
    return NDS_NORMAL_PACK(
        (int)ndsRendererNormalComponent(-direction->x),
        (int)ndsRendererNormalComponent(-direction->y),
        (int)ndsRendererNormalComponent(-direction->z));
}

/* The GFX_NORMAL word of every source colour entry (the corners' normals are
 * colour entries). The table is const, so the words are built once. */
static u32 sNdsEntryEffectNormalWords[NDS_ENTRY_EFFECT_COLOR_COUNT];
static u8 sNdsEntryEffectFastCornersState;

static u32 __attribute__((noinline)) ndsRendererEntryEffectFastCornersBuild(void)
{
    u32 i;

    for (i = 0u; i < NDS_ENTRY_EFFECT_COLOR_COUNT; i++)
    {
        NDSRendererInputVertex vertex = {0};

        vertex.r = sNdsEntryEffectColors[i].r;
        vertex.g = sNdsEntryEffectColors[i].g;
        vertex.b = sNdsEntryEffectColors[i].b;
        sNdsEntryEffectNormalWords[i] = ndsRendererEntryEffectNormalWord(&vertex);
    }
    sNdsEntryEffectFastCornersState = 1u;
    return 1u;
}

static u32 ndsRendererEntryEffectFastCornersReady(void)
{
    if (sNdsEntryEffectFastCornersState == 0u)
    {
        return ndsRendererEntryEffectFastCornersBuild();
    }
    return 1u;
}

/* One corner run; `lit` and `textured` are constants at each call below, so
 * each of the four loops carries only its own writes. */
static inline __attribute__((always_inline)) void
ndsRendererEntryEffectFastCornerLoop(u32 first, u32 count, u32 lit,
                                     u32 textured)
{
    const u32 shift = 12u - NDS_RENDERER_HW_WORLD_UNIT_SHIFT;
    const u16 *position_index = &sNdsEntryCornerPosition[first];
    const u16 *color_index = &sNdsEntryCornerColor[first];
    const NDS_ENTRY_EFFECT_UV_INDEX_T *s_index = &sNdsEntryCornerS[first];
    const NDS_ENTRY_EFFECT_UV_INDEX_T *t_index = &sNdsEntryCornerT[first];
    const u16 *end = position_index + count;

    while (position_index != end)
    {
        const NDSEntryEffectPosition *position =
            &sNdsEntryEffectPositions[*position_index++];

        if (lit != 0u)
        {
            ndsRendererHardwareWriteNormalWord(
                sNdsEntryEffectNormalWords[*color_index]);
        }
        color_index++;
        if (textured != 0u)
        {
            glTexCoord2t16((t16)sNdsEntryEffectS[*s_index],
                           (t16)sNdsEntryEffectT[*t_index]);
        }
        s_index++;
        t_index++;
        glVertex3v16((v16)((s32)position->x << shift),
                     (v16)((s32)position->y << shift),
                     (v16)((s32)position->z << shift));
    }
}

/* A SHADE group's corners with their own vertex colours, packed as the corner
 * loop in ndsRendererSubmitNativeEntryEffect packs an unlit corner's
 * (ndsRendererHardwarePackedValidVertexColor with a vertex colour). One loop
 * for both texture cases: two cost 776 B of .main for a branch a corner. */
static void __attribute__((noinline)) ndsRendererEntryEffectEmitShadedCorners(
    u32 first, u32 count, u32 material_color, s32 use_material_color,
    u32 textured)
{
    const u32 shift = 12u - NDS_RENDERER_HW_WORLD_UNIT_SHIFT;
    const u16 *position_index = &sNdsEntryCornerPosition[first];
    const u16 *color_index = &sNdsEntryCornerColor[first];
    const NDS_ENTRY_EFFECT_UV_INDEX_T *s_index = &sNdsEntryCornerS[first];
    const NDS_ENTRY_EFFECT_UV_INDEX_T *t_index = &sNdsEntryCornerT[first];
    const u16 *end = position_index + count;

    while (position_index != end)
    {
        const NDSEntryEffectPosition *position =
            &sNdsEntryEffectPositions[*position_index++];
        const NDSEntryEffectColor *color =
            &sNdsEntryEffectColors[*color_index++];

        const u32 word = ndsRendererHardwarePackedResolvedColor(
            ((u32)color->r << 24) | ((u32)color->g << 16) |
            ((u32)color->b << 8) | (u32)color->a,
            material_color, use_material_color, 0u);
        const u32 xy = (((u32)position->x << shift) & 0xffffu) |
            ((u32)position->y << (16u + shift));
        const u32 z = ((u32)position->z << shift) & 0xffffu;

        if (textured != 0u)
        {
            ndsGxsCorner(word, TEXTURE_PACK(sNdsEntryEffectS[*s_index],
                                            sNdsEntryEffectT[*t_index]), xy, z);
        }
        else
        {
            ndsGxsCornerOne(NDS_GX_CMD_COLOR, word, xy, z);
        }
        s_index++;
        t_index++;
    }
}

static void __attribute__((noinline)) ndsRendererEntryEffectEmitFastCorners(
    u32 first, u32 count, u32 lit, u32 textured)
{
    if (lit != 0u)
    {
        if (textured != 0u)
        {
            ndsRendererEntryEffectFastCornerLoop(first, count, 1u, 1u);
        }
        else
        {
            ndsRendererEntryEffectFastCornerLoop(first, count, 1u, 0u);
        }
    }
    else if (textured != 0u)
    {
        ndsRendererEntryEffectFastCornerLoop(first, count, 0u, 1u);
    }
    else
    {
        ndsRendererEntryEffectFastCornerLoop(first, count, 0u, 0u);
    }
}
