/* What an effect's list came to, kept (2026-12-22). A slice of nds_renderer.c.
 *
 * The native owners of the small effects still walk their N64 state -- tiles,
 * combiner, other modes, the live material -- to find the texture parameters,
 * polygon format, colour and texture coordinates of a few triangles: 8K ticks
 * for one square of a hit's flash, up to ten of them at once, 15K for an
 * impact's ring. One flash differs from the next in its matrices only. So what
 * a draw derived is kept under everything it was derived from, and a draw that
 * brings the same inputs sends it under its own matrices.
 *
 * An owner asks ndsRendererFxMemoFind before it walks; when that finds nothing
 * it walks as before and hands what it sent to ndsRendererFxMemoLearn. */
#if NDS_RENDERER_HW_TRIANGLES

typedef struct NDSFxMemo
{
    u32 key[2];
    u32 generation;             /* 0: holds nothing */
    u32 texture_name;           /* 0: the draw shows nothing */
    u32 texture_params;
    u32 poly_fmt;
    u32 color;                  /* one for every corner */
    u32 othermode_l;            /* the alpha test its batch opens with */
    u32 blend_color;
} NDSFxMemo;

#define NDS_FX_MEMO_QUADS 48u   /* a flash's thirteen pictures and their fades */
#define NDS_FX_MEMO_WAVES 16u
typedef struct NDSFxQuadMemo
{
    NDSFxMemo head;
    u32 tex[4];
} NDSFxQuadMemo;
typedef struct NDSFxWaveMemo
{
    NDSFxMemo head;
    u32 tex[18];
} NDSFxWaveMemo;
static NDSFxQuadMemo sNdsFxQuadMemos[NDS_FX_MEMO_QUADS];
static NDSFxWaveMemo sNdsFxWaveMemos[NDS_FX_MEMO_WAVES];

#if NDS_TICK_HUD
/* Draws sent from the memo, draws walked. Lab (poke Verify 1): every draw is
 * walked, and what a memo holds for it compared: [0] compared, [1] different. */
volatile u32 gNdsFxMemoCount[2];
volatile u32 gNdsFxMemoVerify;
volatile u32 gNdsFxMemoVerified[2];
#endif

static u32 ndsRendererFxMemoGeneration(void)
{
    return ((gNdsTaskmanHeapGeneration + 1u) |
            (gNdsRendererSceneTextureVramResetCount << 20)) | (1u << 31);
}

/* Everything the walks below read besides their constant tables. `tag` names
 * the list. */
static void __attribute__((noinline, target("arm")))
ndsRendererFxMemoKey(u32 key[2], u32 tag,
                     const NDSRendererNativeMaterial *material,
                     const NDSRendererConfig *config,
                     const NDSRendererStats *stats)
{
    typedef u32 __attribute__((may_alias)) NDSFxWord;
    const NDSFxWord *w = (const NDSFxWord *)material;
    const u32 more[10] = {
        stats->othermode_l, stats->othermode_h, stats->prim_color,
        stats->env_color, stats->geometry_mode, stats->texture_state_flags,
        stats->texture_scale_s, stats->texture_scale_t,
        config->initial_geometry_mode, config->color_modulate
    };
    u32 a = (2166136261u ^ tag) * 16777619u;
    u32 b = tag * 0x9E3779B1u;
    u32 i;

    _Static_assert((sizeof(*material) & 3u) == 0u, "the material is words");
    for (i = 0u; i < (sizeof(*material) / 4u); i++)
    {
        a = (a ^ w[i]) * 16777619u;
        b = (b + w[i]) * 0x9E3779B1u;
        b ^= b >> 15;
    }
    for (i = 0u; i < 10u; i++)
    {
        a = (a ^ more[i]) * 16777619u;
        b = (b + more[i]) * 0x9E3779B1u;
        b ^= b >> 15;
    }
    key[0] = a;
    key[1] = b;
}

/* TRUE when `m` holds this draw. */
static s32 ndsRendererFxMemoFind(const NDSFxMemo *m, const u32 key[2],
                                 const NDSRendererStats *stats)
{
    if ((m->key[0] != key[0]) || (m->key[1] != key[1]) ||
        (m->generation != ndsRendererFxMemoGeneration()) ||
        (stats->fog_status != 0u))
    {
#if NDS_TICK_HUD
        gNdsFxMemoCount[1]++;
#endif
        return FALSE;
    }
#if NDS_TICK_HUD
    if (gNdsFxMemoVerify != 0u)
    {
        return FALSE;
    }
    gNdsFxMemoCount[0]++;
#endif
    return TRUE;
}

/* A walked draw: what it bound and opened its batch with, its corners' one
 * colour and its vertices' texture words. `texture_name` 0 for one that shows
 * nothing. */
static void ndsRendererFxMemoLearn(NDSFxMemo *m, u32 *kept_tex, u32 vertices,
                                   const u32 key[2], u32 texture_name,
                                   u32 poly_fmt, u32 color, const u32 *tex,
                                   const NDSRendererStats *stats)
{
    const u32 params = (texture_name != 0u) ?
        sNdsRendererGXStateShadow.texture_params : 0u;
    u32 i;

    if (stats->fog_status != 0u)
    {
        return;
    }
#if NDS_TICK_HUD
    if ((gNdsFxMemoVerify != 0u) && (m->key[0] == key[0]) &&
        (m->key[1] == key[1]) &&
        (m->generation == ndsRendererFxMemoGeneration()))
    {
        u32 differ = (m->texture_name ^ texture_name);

        if (texture_name != 0u)
        {
            differ |= (m->texture_params ^ params) | (m->poly_fmt ^ poly_fmt) |
                (m->color ^ color) | (m->othermode_l ^ stats->othermode_l) |
                (m->blend_color ^ stats->blend_color);
            for (i = 0u; i < vertices; i++)
            {
                differ |= kept_tex[i] ^ tex[i];
            }
        }
        gNdsFxMemoVerified[0]++;
        gNdsFxMemoVerified[1] += (differ != 0u) ? 1u : 0u;
    }
#endif
    m->key[0] = key[0];
    m->key[1] = key[1];
    m->generation = ndsRendererFxMemoGeneration();
    m->texture_name = texture_name;
    m->texture_params = params;
    m->poly_fmt = poly_fmt;
    m->color = color;
    m->othermode_l = stats->othermode_l;
    m->blend_color = stats->blend_color;
    for (i = 0u; (texture_name != 0u) && (i < vertices); i++)
    {
        kept_tex[i] = tex[i];
    }
}

/* The walk's own calls from the bind to the open batch, their arguments
 * known. */
static void ndsRendererFxMemoOpen(const NDSFxMemo *m,
                                  const NDSRendererConfig *config,
                                  NDSRendererStats *stats)
{
    const u32 othermode_l = stats->othermode_l;
    const u32 blend_color = stats->blend_color;
    u32 generation;

    NDS_FIGHTER_PACKET_DMA_WAIT();
    ndsRendererHardwareBindTextureName(stats, m->texture_name);
    ndsRendererHardwareApplyTextureParams(m->texture_params);
    sNdsRendererHardwareActiveTextureEntry = NULL;
    generation = ndsRendererNextMatrixGeneration();
    ndsRendererLoadHardwareSplitMatrices(
        config->initial_projection, config->initial_modelview, generation);
    /* The batch reads the alpha test and the fog of its stats, no more. */
    stats->othermode_l = m->othermode_l;
    stats->blend_color = m->blend_color;
    ndsRendererHardwareBeginTriangleBatch(
        stats, TRUE, m->texture_name, m->poly_fmt,
        sNdsRendererHardwareMatrixMode, generation);
    stats->othermode_l = othermode_l;
    stats->blend_color = blend_color;
}

static inline __attribute__((always_inline)) void
ndsRendererFxMemoCorner(u32 color, u32 tex, s32 x, s32 y, s32 z)
{
    GFX_COLOR = color;
    GFX_TEX_COORD = tex;
    GFX_VERTEX16 = (u32)((y << 16) | (x & 0xFFFF));
    GFX_VERTEX16 = (u32)(u16)z;
}

static void ndsRendererFxMemoClose(NDSRendererStats *stats, u32 triangles)
{
    u32 i;

    for (i = 0u; i < triangles; i++)
    {
        ndsRendererProfileRecordHardwareTriangle();
    }
    stats->hardware_triangle_count += triangles;
    stats->hardware_zbuffer_triangle_count += triangles;
    stats->hardware_vertex_count += triangles * 3u;
    sNdsRendererHardwareSubmitted = TRUE;
    ndsRendererHardwareEndBatch();
}

#endif /* NDS_RENDERER_HW_TRIANGLES */
