/* Native renderer, the off-screen magnifier's frame (owner 2026-10-22: "the
 * fighter off screen camera circle views at the edge of the screen"): for each
 * magnified fighter, the bubble the source draws with two texture rectangles
 * -- ifCommonPlayerMagnifyUpdateRender's IFCommonPlayerMagnifyFrameImage,
 * filled with the stage's fog colour and soft-rimmed in the player's colour --
 * and ifCommonPlayerMagnifyProcDisplay's arrow toward the fighter. The fighter
 * inside is a lean replay (renderer_fighter_magnify.c, scene backend). A
 * slice of nds_renderer.c.
 *
 * Untextured GX polygons in screen space, drawn after the frame's fighter
 * packets: identity matrices and NDC vertices, as the IFCommon cloud quads
 * (ndsRendererHardwareEmitIFCommonClouds). Depth places the frame in front of
 * the scene (whose depths sit above z 0.4, but for a hill that comes up to the
 * camera) and behind the magnified fighter
 * (z -0.91..-0.33, the replay's projection); the arrow is in front of both.
 *
 * And the arrows at the picture's sides (ndsFighterMagnifyArrowCorners): over the scene,
 * under the bubbles, and drawn before them, for they are translucent and so is the
 * bubbles' rim. */

/* cos/sin of k * 22.5 degrees at Q12, the disc's 16 rim directions. */
static const s16 sNdsRendererMagnifyCircle[16][2] = {
    { 4096, 0 }, { 3784, 1567 }, { 2896, 2896 }, { 1567, 3784 },
    { 0, 4096 }, { -1567, 3784 }, { -2896, 2896 }, { -3784, 1567 },
    { -4096, 0 }, { -3784, -1567 }, { -2896, -2896 }, { -1567, -3784 },
    { 0, -4096 }, { 1567, -3784 }, { 2896, -2896 }, { 3784, -1567 },
};

#define NDS_RENDERER_MAGNIFY_FRAME_Z ((v16)-819)   /* z -0.2 */
#define NDS_RENDERER_MAGNIFY_ARROW_Z ((v16)-3891)  /* z -0.95 */
#define NDS_RENDERER_MAGNIFY_RIM_ALPHA 16u
#define NDS_RENDERER_MAGNIFY_POLY_ID 61u
#define NDS_RENDERER_MAGNIFY_RIM_POLY_ID 62u
/* The source looks at no depth here, and a hill can come up to the camera (Dinosaur
 * Land's): in front of all, or a step behind the disc of a bubble that is over them. */
#define NDS_RENDERER_MAGNIFY_SIDE_Z ((v16)-4095)
#define NDS_RENDERER_MAGNIFY_SIDE_UNDER_Z ((v16)(NDS_RENDERER_MAGNIFY_FRAME_Z + 1))
#define NDS_RENDERER_MAGNIFY_SIDE_ALPHA 16u        /* 0x80 of 0xff */
#define NDS_RENDERER_MAGNIFY_SIDE_POLY_ID 59u

/* The magnified fighter's viewport: screen pixels x0..x1, y0..y1 (y down),
 * after the previous fighter's packet has left the FIFO. */
void ndsRendererMagnifySetViewport(s32 x0, s32 y0, s32 x1, s32 y1)
{
    NDS_FIGHTER_PACKET_DMA_WAIT();
    glViewport((u8)x0, (u8)(SCREEN_HEIGHT - 1 - y1), (u8)x1,
               (u8)(SCREEN_HEIGHT - 1 - y0));
}

/* A corner of the frame, a DS screen point in pixels at Q12: x and y in NDC
 * (4096 = 1.0) in one word, as VTX_16 and VTX_XY take them. */
static inline __attribute__((always_inline)) u32
ndsRendererMagnifyCorner(s32 x_q12, s32 y_q12)
{
    s32 x = (x_q12 >> 7) - 4096;
    s32 y = 4096 - (y_q12 / 96);

    x = (x < -32768) ? -32768 : ((x > 32767) ? 32767 : x);
    y = (y < -32768) ? -32768 : ((y > 32767) ? 32767 : y);
    return (u32)(u16)x | ((u32)(u16)y << 16);
}

/* A run of polygons: the End of the one before, its state, its corners. All lie at
 * one depth, so the first brings z and the others keep it (VTX_XY), four in a
 * word. Returns the place behind it. */
static u32 *__attribute__((noinline, target("arm")))
ndsRendererMagnifyRun(u32 *out, u32 poly_fmt, u32 color, u32 type, v16 z,
                      const u32 *corners, u32 count)
{
    *out++ = NDS_GX_CMD_END | (NDS_GX_CMD_POLY_ATTR << 8) |
        (NDS_GX_CMD_COLOR << 16) | (NDS_GX_CMD_BEGIN << 24);
    *out++ = poly_fmt;
    *out++ = color;
    *out++ = type;
    *out++ = NDS_GX_CMD_VTX16;
    *out++ = *corners++;
    *out++ = (u32)(u16)z;
    for (count--; count != 0u; )
    {
        u32 n = (count < 4u) ? count : 4u;

        *out++ = (NDS_GX_CMD_VTX_XY * 0x01010101u) >> ((4u - n) * 8u);
        count -= n;
        while (n-- != 0u)
        {
            *out++ = *corners++;
        }
    }
    return out;
}

/* A run's words, and a bubble's: the disc's 32 corners, the rim's 34, the
 * arrow's 3. */
#define NDS_RENDERER_MAGNIFY_RUN_WORDS(corners) \
    (7u + ((corners) - 1u) + (((corners) + 2u) / 4u))
#define NDS_RENDERER_MAGNIFY_WORDS \
    (NDS_RENDERER_MAGNIFY_RUN_WORDS(32u) + NDS_RENDERER_MAGNIFY_RUN_WORDS(34u) + \
     NDS_RENDERER_MAGNIFY_RUN_WORDS(3u))

static u32 __attribute__((noinline, target("arm")))
ndsRendererMagnifyWords(const NDSRendererMagnifyFrame *f, u32 *words)
{
    const u32 centre = ndsRendererMagnifyCorner(f->x_q12, f->y_q12);
    u32 band[34];               /* disc, rim, disc.. once round, the first again */
    u32 fan[32];
    u32 *out = words;
    u32 k;

    for (k = 0u; k < 16u; k++)
    {
        const s16 *const c = sNdsRendererMagnifyCircle[k];

        band[k * 2u] = ndsRendererMagnifyCorner(
            f->x_q12 + ((f->radius_x_q12 * c[0]) >> 12),
            f->y_q12 - ((f->radius_y_q12 * c[1]) >> 12));
        band[(k * 2u) + 1u] = ndsRendererMagnifyCorner(
            f->x_q12 + ((f->rim_x_q12 * c[0]) >> 12),
            f->y_q12 - ((f->rim_y_q12 * c[1]) >> 12));
    }
    band[32] = band[0];
    band[33] = band[1];
    /* The fill: eight convex quads fanned from the centre. */
    for (k = 0u; k < 32u; k += 4u)
    {
        fan[k] = centre;
        fan[k + 1u] = band[k];
        fan[k + 2u] = band[k + 2u];
        fan[k + 3u] = band[k + 4u];
    }
    out = ndsRendererMagnifyRun(
        out, POLY_ALPHA(31u) | POLY_CULL_NONE | POLY_ID(NDS_RENDERER_MAGNIFY_POLY_ID),
        f->fill_rgb15, GL_QUAD, NDS_RENDERER_MAGNIFY_FRAME_Z, fan, 32u);
    /* The rim: a translucent band in the player's colour, the source's
     * soft alpha edge (G_RM_AA_XLU_SURF over BLENDPEDECALA). */
    out = ndsRendererMagnifyRun(
        out, POLY_ALPHA(NDS_RENDERER_MAGNIFY_RIM_ALPHA) | POLY_CULL_NONE |
                 POLY_ID(NDS_RENDERER_MAGNIFY_RIM_POLY_ID),
        f->rim_rgb15, GL_QUAD_STRIP, NDS_RENDERER_MAGNIFY_FRAME_Z, band, 34u);
    /* The arrow toward the fighter, opaque in the player's colour. */
    for (k = 0u; k < 3u; k++)
    {
        fan[k] = ndsRendererMagnifyCorner(f->arrow_q12[k][0], f->arrow_q12[k][1]);
    }
    out = ndsRendererMagnifyRun(
        out, POLY_ALPHA(31u) | POLY_CULL_NONE | POLY_ID(NDS_RENDERER_MAGNIFY_POLY_ID),
        f->arrow_rgb15, GL_TRIANGLE, NDS_RENDERER_MAGNIFY_ARROW_Z, fan, 3u);
    return (u32)(out - words);
}

_Static_assert(NDS_RENDERER_MAGNIFY_RUN_WORDS(NDS_RENDERER_MAGNIFY_ARROW_CORNERS) <=
                   NDS_RENDERER_MAGNIFY_WORDS,
               "the side arrows fit a bubble's words");
/* Whether a bubble reaches over one of the side arrows. (They are 10 pixels wide: a
 * corner, or half of that beside it.) */
static u32 ndsRendererMagnifyOverSides(const NDSRendererMagnifyFrame *frames, u32 count,
                                       const s32 (*arrows)[2], u32 corners)
{
    u32 i;
    u32 k;

    for (i = 0u; i < count; i++)
    {
        for (k = 0u; k < corners; k++)
        {
            const s32 dx = arrows[k][0] - frames[i].x_q12;
            const s32 dy = arrows[k][1] - frames[i].y_q12;

            if ((((dx < 0) ? -dx : dx) <= (frames[i].rim_x_q12 + (5 << 12))) &&
                (((dy < 0) ? -dy : dy) <= (frames[i].rim_y_q12 + (5 << 12))))
            {
                return TRUE;
            }
        }
    }
    return FALSE;
}

static u32 __attribute__((noinline, target("arm")))
ndsRendererMagnifySideWords(const s32 (*arrows)[2], u32 corners, v16 z, u32 *words)
{
    u32 at[NDS_RENDERER_MAGNIFY_ARROW_CORNERS];
    u32 k;

    for (k = 0u; k < corners; k++)
    {
        at[k] = ndsRendererMagnifyCorner(arrows[k][0], arrows[k][1]);
    }
    return (u32)(ndsRendererMagnifyRun(
        words, POLY_ALPHA(NDS_RENDERER_MAGNIFY_SIDE_ALPHA) | POLY_CULL_NONE |
                   POLY_ID(NDS_RENDERER_MAGNIFY_SIDE_POLY_ID),
        RGB15(31, 0, 0), GL_TRIANGLE, z, at, corners) - words);
}

void ndsRendererDrawMagnifyFrames(const NDSRendererMagnifyFrame *frames, u32 count,
                                  const s32 (*arrows)[2], u32 corners)
{
    u32 words[NDS_RENDERER_MAGNIFY_WORDS];
    u32 i;

    if (((frames == NULL) || (count == 0u)) && (corners == 0u))
    {
        return;
    }
    NDS_FIGHTER_PACKET_DMA_WAIT();
    ndsRendererHardwareEndBatch();
    /* The packets wrote POLY_FMT and the texture words behind the shadow. */
    ndsRendererHardwareInvalidateGXState(NDS_RENDERER_GX_STATE_ALL);
    ndsRendererHardwareSetMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    ndsRendererHardwareSetMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    /* No texture, written behind libnds: a fighter's list binds behind it too and
     * leaves it the name 0, so its own bind of 0 wrote nothing, and fill, rim and
     * arrow took the tint of the last fighter's last texture. */
    ndsRendererForgetLibndsTexture();
    GFX_TEX_FORMAT = 0u;
    if (corners != 0u)
    {
        const v16 z = (ndsRendererMagnifyOverSides(frames, count, arrows, corners) != FALSE) ?
            NDS_RENDERER_MAGNIFY_SIDE_UNDER_Z : NDS_RENDERER_MAGNIFY_SIDE_Z;

        ndsGxsCopy(words, ndsRendererMagnifySideWords(arrows, corners, z, words));
    }
    for (i = 0u; i < count; i++)
    {
        ndsGxsCopy(words, ndsRendererMagnifyWords(&frames[i], words));
    }
    glEnd();
    glColor(RGB15(31, 31, 31));
    ndsRendererHardwareInvalidateGXState(NDS_RENDERER_GX_STATE_ALL);
    sNdsRendererHardwareBoundTextureName = 0u;
    sNdsRendererHardwareActiveTextureEntry = NULL;
    sNdsRendererHardwareMatrixLoaded = FALSE;
    sNdsRendererHardwareMatrixMode = NDS_RENDERER_HW_MATRIX_MODE_NONE;
    sNdsRendererHardwareMatrixGeneration = 0u;
    sNdsRendererHardwareSubmitted = TRUE;
}
