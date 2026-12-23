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
 * the scene (whose depths sit above z 0.4) and behind the magnified fighter
 * (z -0.91..-0.33, the replay's projection); the arrow is in front of both. */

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

/* The magnified fighter's viewport: screen pixels x0..x1, y0..y1 (y down),
 * after the previous fighter's packet has left the FIFO. */
void ndsRendererMagnifySetViewport(s32 x0, s32 y0, s32 x1, s32 y1)
{
    NDS_FIGHTER_PACKET_DMA_WAIT();
    glViewport((u8)x0, (u8)(SCREEN_HEIGHT - 1 - y1), (u8)x1,
               (u8)(SCREEN_HEIGHT - 1 - y0));
}

/* A corner of the frame, a DS screen point in pixels at Q12: x and y in NDC
 * (4096 = 1.0), as VTX_16 packs them. ARM: Thumb divides by a call. */
static u32 __attribute__((noinline, target("arm")))
ndsRendererMagnifyCorner(s32 x_q12, s32 y_q12)
{
    s32 x = (x_q12 >> 7) - 4096;
    s32 y = 4096 - (y_q12 / 96);

    x = (x < -32768) ? -32768 : ((x > 32767) ? 32767 : x);
    y = (y < -32768) ? -32768 : ((y > 32767) ? 32767 : y);
    return (u32)(u16)x | ((u32)(u16)y << 16);
}

static void __attribute__((noinline)) ndsRendererMagnifyVertex(u32 xy, v16 z)
{
    NDS_GX_VERTEX16(xy, (u32)(u16)z);
}

static void __attribute__((noinline))
ndsRendererMagnifyBegin(u32 alpha, u32 poly_id, u32 color, u32 type)
{
    ndsRendererHardwareSetPolyFmt(POLY_ALPHA(alpha) | POLY_CULL_NONE |
                                  POLY_ID(poly_id));
    glColor(color);
    glBegin(type);
}

void ndsRendererDrawMagnifyFrames(const NDSRendererMagnifyFrame *frames,
                                  u32 count)
{
    u32 i;
    u32 k;

    if ((frames == NULL) || (count == 0u))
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
    glBindTexture(GL_TEXTURE_2D, 0);
    for (i = 0u; i < count; i++)
    {
        const NDSRendererMagnifyFrame *f = &frames[i];
        const u32 centre = ndsRendererMagnifyCorner(f->x_q12, f->y_q12);
        u32 fill[17];           /* once round, the first corner again */
        u32 rim[17];

        for (k = 0u; k < 17u; k++)
        {
            const s16 *c = sNdsRendererMagnifyCircle[k & 15u];

            fill[k] = ndsRendererMagnifyCorner(
                f->x_q12 + ((f->radius_x_q12 * c[0]) >> 12),
                f->y_q12 - ((f->radius_y_q12 * c[1]) >> 12));
            rim[k] = ndsRendererMagnifyCorner(
                f->x_q12 + ((f->rim_x_q12 * c[0]) >> 12),
                f->y_q12 - ((f->rim_y_q12 * c[1]) >> 12));
        }
        /* The fill: eight convex quads fanned from the centre. */
        ndsRendererMagnifyBegin(31u, NDS_RENDERER_MAGNIFY_POLY_ID,
                                f->fill_rgb15, GL_QUAD);
        for (k = 0u; k < 16u; k += 2u)
        {
            ndsRendererMagnifyVertex(centre, NDS_RENDERER_MAGNIFY_FRAME_Z);
            ndsRendererMagnifyVertex(fill[k], NDS_RENDERER_MAGNIFY_FRAME_Z);
            ndsRendererMagnifyVertex(fill[k + 1u], NDS_RENDERER_MAGNIFY_FRAME_Z);
            ndsRendererMagnifyVertex(fill[k + 2u], NDS_RENDERER_MAGNIFY_FRAME_Z);
        }
        glEnd();
        /* The rim: a translucent band in the player's colour, the source's
         * soft alpha edge (G_RM_AA_XLU_SURF over BLENDPEDECALA). */
        ndsRendererMagnifyBegin(NDS_RENDERER_MAGNIFY_RIM_ALPHA,
                                NDS_RENDERER_MAGNIFY_RIM_POLY_ID,
                                f->rim_rgb15, GL_QUAD_STRIP);
        for (k = 0u; k < 17u; k++)
        {
            ndsRendererMagnifyVertex(fill[k], NDS_RENDERER_MAGNIFY_FRAME_Z);
            ndsRendererMagnifyVertex(rim[k], NDS_RENDERER_MAGNIFY_FRAME_Z);
        }
        glEnd();
        /* The arrow toward the fighter, opaque in the player's colour. */
        ndsRendererMagnifyBegin(31u, NDS_RENDERER_MAGNIFY_POLY_ID,
                                f->arrow_rgb15, GL_TRIANGLE);
        for (k = 0u; k < 3u; k++)
        {
            ndsRendererMagnifyVertex(
                ndsRendererMagnifyCorner(f->arrow_q12[k][0],
                                         f->arrow_q12[k][1]),
                NDS_RENDERER_MAGNIFY_ARROW_Z);
        }
        glEnd();
    }
    glColor(RGB15(31, 31, 31));
    ndsRendererHardwareInvalidateGXState(NDS_RENDERER_GX_STATE_ALL);
    sNdsRendererHardwareBoundTextureName = 0u;
    sNdsRendererHardwareActiveTextureEntry = NULL;
    sNdsRendererHardwareMatrixLoaded = FALSE;
    sNdsRendererHardwareMatrixMode = NDS_RENDERER_HW_MATRIX_MODE_NONE;
    sNdsRendererHardwareMatrixGeneration = 0u;
    sNdsRendererHardwareSubmitted = TRUE;
}
