/* Native renderer, world quads: Whispy's packeted quads, the staff roll's names,
 * Fox's blaster beam and gun, the afterimage trail and the debug collision
 * diamond. A slice of nds_renderer.c. */

/* When the last commands in the pass are packeted Whispy quads, put the
 * balancing matrix pop behind those vertices in that same stream.  Returning
 * FALSE tells the ordinary end path that an immediate/generic draw followed
 * the packet and therefore still owns the pop. */
static NDS_RENDERER_FAST_RUN_CODE sb32
ndsRendererFinishWhispyNativePacket(void)
{
    u32 *out;

    if (sNdsRendererWhispyPacket.word_count == 0u)
    {
        return FALSE;
    }
    out = ndsRendererWhispyPacketReserve(2u);
    if (out == NULL)
    {
        return FALSE;
    }
    out[0] = FIFO_COMMAND_PACK(
        REG2ID(MATRIX_POP), FIFO_NOP, FIFO_NOP, FIFO_NOP);
    out[1] = 1u;
    ndsRendererFlushWhispyNativePacket();
    return TRUE;
}

/* ARM946E-S has no FPU. GCC lowers even `value * 4096.0F` followed by an int
 * cast to two libgcc calls, so the first fixed submit still paid eight soft-
 * float calls per quad. Decode the finite IEEE-754 value directly and shift
 * its mantissa into the requested binary fixed domain. The result is the same
 * truncation toward zero as a C cast; failure is the generic-fallback seam. */
static inline sb32 ndsRendererWhispyFloatToFixed(f32 value,
                                                  u32 fraction_bits,
                                                  s32 *fixed)
{
    return ndsRendererParticleFloatToFixed(value, fraction_bits, fixed);
}

s32 ndsRendererParticlePositionToQ12(const Vec3f *pos,
                                     s32 fixed_center_q12[3])
{
    if ((pos == NULL) || (fixed_center_q12 == NULL) ||
        (ndsRendererWhispyFloatToFixed(
             pos->x, NDS_RENDERER_WHISPY_COORD_SHIFT,
             &fixed_center_q12[0]) == FALSE) ||
        (ndsRendererWhispyFloatToFixed(
             pos->y, NDS_RENDERER_WHISPY_COORD_SHIFT,
             &fixed_center_q12[1]) == FALSE) ||
        (ndsRendererWhispyFloatToFixed(
             pos->z, NDS_RENDERER_WHISPY_COORD_SHIFT,
             &fixed_center_q12[2]) == FALSE))
    {
        return FALSE;
    }
    return TRUE;
}

static sb32 ndsRendererWhispyBasisComponent(f32 value, s32 *fixed)
{
    if ((ndsRendererWhispyFloatToFixed(
             value, NDS_RENDERER_WHISPY_BASIS_SHIFT, fixed) == FALSE) ||
        (*fixed < -(s32)(1u << NDS_RENDERER_WHISPY_BASIS_SHIFT)) ||
        (*fixed > (s32)(1u << NDS_RENDERER_WHISPY_BASIS_SHIFT)))
    {
        return FALSE;
    }
    return TRUE;
}

void ndsRendererSetWhispyNativeBasis(const Vec3f *right, const Vec3f *up)
{
    sNdsRendererWhispyBasisValid = FALSE;
    sNdsRendererWhispyLeanBindingMask = 0u;
    sNdsRendererWhispyLegCacheValid = FALSE;
    if ((right == NULL) || (up == NULL) ||
        (ndsRendererWhispyBasisComponent(
             right->x, &sNdsRendererWhispyRight[0]) == FALSE) ||
        (ndsRendererWhispyBasisComponent(
             right->y, &sNdsRendererWhispyRight[1]) == FALSE) ||
        (ndsRendererWhispyBasisComponent(
             right->z, &sNdsRendererWhispyRight[2]) == FALSE) ||
        (ndsRendererWhispyBasisComponent(
             up->x, &sNdsRendererWhispyUp[0]) == FALSE) ||
        (ndsRendererWhispyBasisComponent(
             up->y, &sNdsRendererWhispyUp[1]) == FALSE) ||
        (ndsRendererWhispyBasisComponent(
             up->z, &sNdsRendererWhispyUp[2]) == FALSE))
    {
        return;
    }
    sNdsRendererWhispyBasisValid = TRUE;
}

/* Mirror ndsRendererSubmitParticleQuad's state transitions without entering
 * its float corner builder. Keeping these exact transitions preserves source
 * draw order, per-particle alpha, texture changes, matrix ownership, and the
 * no-glEnd FIFO contract. */
static NDS_RENDERER_FAST_RUN_CODE void
ndsRendererPrepareWhispyQuadState(u32 texture_name, u32 poly_alpha,
                                  u32 texture_slot, u32 submit_route)
{
    if ((sNdsRendererParticleQuadOpen != 0u) &&
        ((poly_alpha != sNdsRendererParticleQuadAlpha) ||
         (texture_name != sNdsRendererParticleQuadTexture)))
    {
        if (texture_name != sNdsRendererParticleQuadTexture)
        {
            if (submit_route >= 3u)
            {
                (void)ndsRendererBindWhispyNativeTextureFast(
                    texture_name, texture_slot);
            }
            else
            {
                ndsRendererHardwareBindTextureName(NULL, texture_name);
            }
            sNdsRendererParticleQuadTexture = texture_name;
            gNdsParticleQuadSheetBreaks++;
        }
        ndsRendererHardwareSetPolyFmt(
            POLY_ALPHA(poly_alpha) | POLY_CULL_NONE | POLY_ID(0));
        if (poly_alpha != sNdsRendererParticleQuadAlpha)
        {
            gNdsParticleQuadAlphaBreaks++;
        }
        sNdsRendererParticleQuadAlpha = poly_alpha;
        glBegin(GL_QUAD);
    }
    if (sNdsRendererParticleQuadOpen == 0u)
    {
        gNdsParticleMatrixModeSeen |=
            1u << (sNdsRendererHardwareMatrixMode & 7u);
        gNdsParticleMatrixLoadedSeen = sNdsRendererHardwareMatrixLoaded;
        NDS_DIAG(gNdsParticleBatchOpens++);
        ndsRendererHardwareEndBatch();
        if (sNdsRendererParticleCameraValid != FALSE)
        {
            const NDSRendererMatrix20p12 *projection =
                &sNdsRendererParticleProjection;
            NDSRendererMatrix20p12 painter;
            NDSRendererMatrix20p12 scaled_modelview;
            m4x4 projection_hw;
            m4x4 modelview_hw;
            u32 col;

            if (sNdsRendererParticleNoDepth != FALSE)
            {
                /* These passes draw after the fighters and the stage; a frame
                 * with no source-Z triangle yet still belongs in front. */
                ndsRendererHardwareEnterProjectedForeground();
                ndsRendererParticlePainterProjection(&painter);
                projection = &painter;
                gNdsParticleNoDepthLoads++;
            }
            if (sNdsRendererParticleViewSpace != FALSE)
            {
                ndsRendererMatrixIdentity20p12(&scaled_modelview, 1 << 12);
            }
            else
            {
                ndsRendererMatrixCopy20p12(
                    &scaled_modelview, &sNdsRendererParticleModelview);
            }
            for (col = 0u; col < 4u; col++)
            {
                scaled_modelview.m[3][col] =
                    ndsRendererRoundShiftS32Signed(
                        scaled_modelview.m[3][col],
                        NDS_RENDERER_HW_WORLD_UNIT_SHIFT);
            }
            ndsRendererCopyMtx20p12ToM4x4(projection, &projection_hw);
            ndsRendererHardwareSetMatrixMode(GL_PROJECTION);
            glLoadMatrix4x4(&projection_hw);
            ndsRendererCopyMtx20p12ToM4x4(
                &scaled_modelview, &modelview_hw);
            ndsRendererHardwareSetMatrixMode(GL_MODELVIEW);
            glLoadMatrix4x4(&modelview_hw);
            sNdsRendererHardwareMatrixLoaded = FALSE;
            sNdsRendererHardwareMatrixMode = NDS_RENDERER_HW_MATRIX_MODE_NONE;
            gNdsParticleCameraLoads++;
            gNdsParticleCamTx = scaled_modelview.m[3][0];
            gNdsParticleCamTy = scaled_modelview.m[3][1];
            gNdsParticleCamTz = scaled_modelview.m[3][2];
        }
        sNdsRendererParticleScaleShift = 0u;
        glPushMatrix();
        glEnable(GL_TEXTURE_2D);
        if (submit_route >= 3u)
        {
            (void)ndsRendererBindWhispyNativeTextureFast(
                texture_name, texture_slot);
        }
        else
        {
            ndsRendererHardwareBindTextureName(NULL, texture_name);
        }
        sNdsRendererParticleQuadTexture = texture_name;
        ndsRendererHardwareSetPolyFmt(
            POLY_ALPHA(poly_alpha) | POLY_CULL_NONE | POLY_ID(0));
        sNdsRendererParticleQuadAlpha = poly_alpha;
        glBegin(GL_QUAD);
        sNdsRendererParticleQuadOpen = TRUE;
    }
}

static s32 ndsRendererWhispyAbsS32(s32 value)
{
    return (value < 0) ? -value : value;
}

static s32 ndsRendererWhispyTruncShiftS32(s32 value, u32 shift)
{
    if (value < 0)
    {
        return -(s32)(((u32)-value) >> shift);
    }
    return (s32)((u32)value >> shift);
}

static v16 ndsRendererWhispyCoordToV16(s32 coord_q12, u32 scale_shift)
{
    s32 value = ndsRendererWhispyTruncShiftS32(
        coord_q12,
        (NDS_RENDERER_WHISPY_COORD_SHIFT - 4u) + scale_shift);

    if (value > 32767)
    {
        gNdsParticleWorldClampCount++;
        return (v16)32767;
    }
    if (value < -32768)
    {
        gNdsParticleWorldClampCount++;
        return (v16)-32768;
    }
    return (v16)value;
}

static inline __attribute__((always_inline)) v16
ndsRendererWhispyCoordToV16Unchecked(s32 coord_q12, u32 scale_shift)
{
    return (v16)ndsRendererWhispyTruncShiftS32(
        coord_q12,
        (NDS_RENDERER_WHISPY_COORD_SHIFT - 4u) + scale_shift);
}

NDS_RENDERER_FAST_RUN_CODE
s32 ndsRendererSubmitWhispyNativeQuad(u32 texture_name,
                                      u32 texture_slot,
                                      const Vec3f *pos, f32 size,
                                      const s32 fixed_center_q12[3],
                                      s32 fixed_size_q8,
                                      u32 color, u8 alpha,
                                      u32 mirror_mask,
                                      u32 texture_w, u32 texture_h,
                                      sb32 packet)
{
    NDS_FIGHTER_PACKET_DMA_WAIT();
    s32 center[3];
    s32 right[3];
    s32 up[3];
    v16 packed_vertex[4][3];
    s32 extent;
    s32 size_q8;
    u32 axis;
    u32 corner;
    u32 needed = 0u;
    u32 coordinates_safe = FALSE;
    u32 poly_alpha;

    /* These bounds make every 32-bit basis product total. Whispy's source
     * sizes top out at 350; an altered script or camera uses the generic submit
     * instead of wrapping this closed representation. */
    if ((sNdsRendererWhispyBasisValid == FALSE) ||
        (texture_name == 0u) ||
        ((fixed_center_q12 == NULL) && (pos == NULL)))
    {
        return -1;
    }
    if (alpha == 0u)
    {
        return 0;
    }
    poly_alpha = ((u32)alpha >> 3) & 31u;
    if (poly_alpha == 0u) { poly_alpha = 1u; }
    if (packet != FALSE)
    {
        u32 binding_bit;

        if (texture_slot >= NDS_WHISPY_NATIVE_TEXTURE_COUNT)
        {
            gNdsWhispyAOTTier4PacketFallbacks++;
            return -1;
        }
        binding_bit = 1u << texture_slot;
        if (((sNdsRendererWhispyLeanBindingMask & binding_bit) == 0u) &&
            (ndsRendererWhispyNativeBindingFor(
                 texture_name, texture_slot) == NULL))
        {
            gNdsWhispyAOTTier4PacketFallbacks++;
            return -1;
        }
        sNdsRendererWhispyLeanBindingMask |= binding_bit;
    }
    else if (ndsRendererWhispyNativeBindingFor(
                 texture_name, texture_slot) == NULL)
    {
        return -1;
    }
    if (packet == FALSE)
    {
        /* An immediate-mode quad (the Fox blaster glow) must not let an
         * older packet cross it. */
        ndsRendererFlushWhispyNativePacket();
    }
    else if (sNdsRendererWhispyPacket.word_count == 0u)
    {
        sNdsRendererWhispyPacket.lean_counters = TRUE;
    }

    if (fixed_center_q12 != NULL)
    {
        center[0] = fixed_center_q12[0];
        center[1] = fixed_center_q12[1];
        center[2] = fixed_center_q12[2];
        size_q8 = fixed_size_q8;
    }
    else if ((ndsRendererWhispyFloatToFixed(
                  pos->x, NDS_RENDERER_WHISPY_COORD_SHIFT,
                  &center[0]) == FALSE) ||
             (ndsRendererWhispyFloatToFixed(
                  pos->y, NDS_RENDERER_WHISPY_COORD_SHIFT,
                  &center[1]) == FALSE) ||
             (ndsRendererWhispyFloatToFixed(
                  pos->z, NDS_RENDERER_WHISPY_COORD_SHIFT,
                  &center[2]) == FALSE) ||
             (ndsRendererWhispyFloatToFixed(
                  size, NDS_RENDERER_WHISPY_SIZE_SHIFT,
                  &size_q8) == FALSE))
    {
        return -1;
    }
    if ((size_q8 <= 0) ||
        (size_q8 >= (s32)(512u << NDS_RENDERER_WHISPY_SIZE_SHIFT)) ||
        (center[0] < -(s32)(131072u << NDS_RENDERER_WHISPY_COORD_SHIFT)) ||
        (center[0] >  (s32)(131072u << NDS_RENDERER_WHISPY_COORD_SHIFT)) ||
        (center[1] < -(s32)(131072u << NDS_RENDERER_WHISPY_COORD_SHIFT)) ||
        (center[1] >  (s32)(131072u << NDS_RENDERER_WHISPY_COORD_SHIFT)) ||
        (center[2] < -(s32)(131072u << NDS_RENDERER_WHISPY_COORD_SHIFT)) ||
        (center[2] >  (s32)(131072u << NDS_RENDERER_WHISPY_COORD_SHIFT)))
    {
        return -1;
    }
    if (ndsRendererParticleTransformCenter(
            center, NDS_RENDERER_WHISPY_COORD_SHIFT) == FALSE)
    {
        return -1;
    }
    if (sNdsRendererParticleViewSpace != FALSE)
    {
        right[0] = ((mirror_mask & 1u) != 0u) ? -size_q8 * 16 : size_q8 * 16;
        right[1] = right[2] = 0;
        up[1] = ((mirror_mask & 2u) != 0u) ? -size_q8 * 16 : size_q8 * 16;
        up[0] = up[2] = 0;
    }
    else if ((packet != FALSE) &&
        (sNdsRendererWhispyLegCacheValid != FALSE) &&
        (sNdsRendererWhispyLegCacheSizeQ8 == size_q8) &&
        (sNdsRendererWhispyLegCacheMirrorMask == (mirror_mask & 3u)))
    {
        for (axis = 0u; axis < 3u; axis++)
        {
            right[axis] = sNdsRendererWhispyLegCacheRight[axis];
            up[axis] = sNdsRendererWhispyLegCacheUp[axis];
        }
    }
    else
    {
        s32 leg_size_q8 = size_q8;

        if ((mirror_mask & 1u) != 0u) { leg_size_q8 = -leg_size_q8; }
        for (axis = 0u; axis < 3u; axis++)
        {
            right[axis] = (sNdsRendererWhispyRight[axis] * leg_size_q8) /
                          (s32)(1u << NDS_RENDERER_WHISPY_LEG_SHIFT);
        }
        if ((mirror_mask & 1u) != 0u) { leg_size_q8 = -leg_size_q8; }
        if ((mirror_mask & 2u) != 0u) { leg_size_q8 = -leg_size_q8; }
        for (axis = 0u; axis < 3u; axis++)
        {
            up[axis] = (sNdsRendererWhispyUp[axis] * leg_size_q8) /
                       (s32)(1u << NDS_RENDERER_WHISPY_LEG_SHIFT);
        }
        if (packet != FALSE)
        {
            sNdsRendererWhispyLegCacheSizeQ8 = size_q8;
            sNdsRendererWhispyLegCacheMirrorMask = mirror_mask & 3u;
            for (axis = 0u; axis < 3u; axis++)
            {
                sNdsRendererWhispyLegCacheRight[axis] = right[axis];
                sNdsRendererWhispyLegCacheUp[axis] = up[axis];
            }
            sNdsRendererWhispyLegCacheValid = TRUE;
        }
    }

    extent = ndsRendererWhispyAbsS32(center[0]) +
             ndsRendererWhispyAbsS32(right[0]) +
             ndsRendererWhispyAbsS32(up[0]);
    for (axis = 1u; axis < 3u; axis++)
    {
        s32 candidate = ndsRendererWhispyAbsS32(center[axis]) +
                        ndsRendererWhispyAbsS32(right[axis]) +
                        ndsRendererWhispyAbsS32(up[axis]);
        if (candidate > extent) { extent = candidate; }
    }
    if (packet != FALSE)
    {
        needed = sNdsRendererParticleScaleShift;
    }
    while ((needed < NDS_RENDERER_PARTICLE_MAX_SCALE_SHIFT) &&
           ((extent / (s32)(1u <<
               ((NDS_RENDERER_WHISPY_COORD_SHIFT - 4u) + needed))) > 32767))
    {
        needed++;
    }
    if (packet != FALSE)
    {
        coordinates_safe =
            ((extent / (s32)(1u <<
                ((NDS_RENDERER_WHISPY_COORD_SHIFT - 4u) + needed))) <=
             32767) ? TRUE : FALSE;
    }

    if (packet != FALSE)
    {
        if (sNdsRendererParticleQuadOpen == 0u)
        {
            /* Establish the camera/matrix stack once. The first material bind
             * uses the exact direct-register transition; every later
             * state/quad command in this contiguous run goes through DMA. */
            ndsRendererPrepareWhispyQuadState(
                texture_name, poly_alpha, texture_slot, 3u);
        }
    }
    else
    {
        ndsRendererPrepareWhispyQuadState(
            texture_name, poly_alpha, texture_slot, 3u);
    }
    if (needed > sNdsRendererParticleScaleShift)
    {
        if (packet != FALSE)
        {
            if (ndsRendererAppendWhispyPacketScale(needed) == FALSE)
            {
                return -1;
            }
        }
        else
        {
            s32 factor = inttof32(1 << needed);

            glPopMatrix(1);
            glPushMatrix();
            glScalef32(factor, factor, factor);
        }
        sNdsRendererParticleScaleShift = needed;
        gNdsParticleScaleEscalations++;
        if (needed > gNdsParticleScaleShiftMax)
        {
            gNdsParticleScaleShiftMax = needed;
        }
    }
    if (packet != FALSE)
    {
        if (ndsRendererAppendWhispyPacketState(texture_slot) == FALSE)
        {
            return -1;
        }
        if (coordinates_safe != FALSE)
        {
            for (corner = 0u; corner < 4u; corner++)
            {
                s32 right_sign =
                    ((corner == 0u) || (corner == 3u)) ? -1 : 1;
                s32 up_sign = (corner < 2u) ? -1 : 1;
                u32 whispy_shift = sNdsRendererParticleScaleShift;
                u32 component;

                for (component = 0u; component < 3u; component++)
                {
                    packed_vertex[corner][component] =
                        ndsRendererWhispyCoordToV16Unchecked(
                            center[component] +
                            (right_sign * right[component]) +
                            (up_sign * up[component]), whispy_shift);
                }
            }
        }
        else
        {
            for (corner = 0u; corner < 4u; corner++)
            {
                s32 right_sign =
                    ((corner == 0u) || (corner == 3u)) ? -1 : 1;
                s32 up_sign = (corner < 2u) ? -1 : 1;
                u32 whispy_shift = sNdsRendererParticleScaleShift;
                u32 component;

                for (component = 0u; component < 3u; component++)
                {
                    packed_vertex[corner][component] =
                        ndsRendererWhispyCoordToV16(
                            center[component] +
                            (right_sign * right[component]) +
                            (up_sign * up[component]), whispy_shift);
                }
            }
        }
        if (ndsRendererAppendWhispyPacketQuad(
                color, packed_vertex, texture_w, texture_h,
                poly_alpha) == FALSE)
        {
            return -1;
        }
    }
    else
    {
        glColor((rgb)color);

        /* Four fixed corners, still in source draw order. A small integer loop
         * is materially cheaper in ARM9 code/RAM than cloning the diagnostic-
         * aware GX wrappers four times. */
        for (corner = 0u; corner < 4u; corner++)
        {
            s32 right_sign =
                ((corner == 0u) || (corner == 3u)) ? -1 : 1;
            s32 up_sign = (corner < 2u) ? -1 : 1;
            u32 texel_s =
                ((corner == 0u) || (corner == 3u)) ? 0u : texture_w;
            u32 texel_t = (corner < 2u) ? texture_h : 0u;
            u32 whispy_shift = sNdsRendererParticleScaleShift;

            glTexCoord2t16((t16)(texel_s << 4), (t16)(texel_t << 4));
            glVertex3v16(
                ndsRendererWhispyCoordToV16(
                    center[0] + (right_sign * right[0]) +
                        (up_sign * up[0]), whispy_shift),
                ndsRendererWhispyCoordToV16(
                    center[1] + (right_sign * right[1]) +
                        (up_sign * up[1]), whispy_shift),
                ndsRendererWhispyCoordToV16(
                    center[2] + (right_sign * right[2]) +
                        (up_sign * up[2]), whispy_shift));
        }
    }
    return 1;
}

void ndsRendererEndParticleQuads(void)
{
    NDS_FIGHTER_PACKET_DMA_WAIT();
    u32 whispy_packet_popped = FALSE;
    sNdsRendererParticleViewSpace = FALSE;

    /* Route 4 leaves the final source-ordered packet in cached RAM until this
     * natural pass boundary. The balancing pop rides after its last vertex. */
    whispy_packet_popped = ndsRendererFinishWhispyNativePacket();
    if (sNdsRendererParticleQuadOpen != 0u)
    {
        /* NO glEnd(). Task 29 removed libnds's dummy glEnd FIFO writes from
         * this renderer and check-gbi-decode-fixtures.ps1 pins the count at
         * one, because a primitive group ends when the NEXT glBegin starts --
         * an extra FIFO write desynchronises the command stream instead of
         * closing anything. The first build of this emitter called it and hung
         * the ROM with GXSTAT=0e008900, geometry-engine-busy forever.
         *
         * So the group is left open exactly as ndsRendererHardwareEndBatch
         * leaves its own, and the tracker is told nothing is open so a later
         * reuse check cannot match stale state. */
        sNdsRendererParticleQuadOpen = FALSE;
        sNdsRendererParticleQuadAlpha = 0u;
        sNdsRendererParticleQuadTexture = 0u;
        sNdsRendererParticleQuadPalette = 0u;
        ndsRendererHardwareEndBatch();
        /* AFTER EndBatch, not before. The comment above is explicit that this
         * group is left open exactly as EndBatch leaves its own and that an
         * extra FIFO write here hung the ROM at GXSTAT=0e008900; popping the
         * matrix before the batch is flushed would retroactively move vertices
         * already queued against it. Pairs with the unconditional push at batch
         * open, at whatever shift the pass escalated to. */
        if (whispy_packet_popped == FALSE)
        {
            glPopMatrix(1);
        }
        sNdsRendererParticleScaleShift = 0u;
        /* The bound-texture name is LEFT ALONE. Clearing it here forced the
         * next binder to re-issue every frame, and the stage's prepared-run
         * reuse rides on that state: rebuilds went 2 -> 197 a match purely
         * from this line. The tracker already knows the atlas is bound, and
         * the next real bind compares against it correctly. */
        sNdsRendererHardwareActiveTextureEntry = NULL;
    }
    sNdsRendererWhispyBasisValid = FALSE;
}

/* A frame whose only geometry is world quads (the staff roll's names) is still
 * a GX frame: the platform flushes it, and shows BG0, only for a submitted one.
 * Every other quad shares a frame with a fighter or stage that marks it. */
void ndsRendererHardwareNoteQuadFrame(void)
{
    sNdsRendererHardwareSubmitted = TRUE;
}

/* ARM946E-S has no FPU. The beam's source DObj is already a closed four-vertex
 * contract, so paying __aeabi_fmul/__aeabi_f2iz for every coordinate would
 * throw away most of the native-submit gain. Decode finite IEEE-754 directly
 * into Q12, with the same truncation toward zero as a C cast. */
static sb32 ndsRendererFoxBlasterFloatToQ12(f32 value, s32 *fixed)
{
    union { f32 f; u32 u; } bits;
    u32 exponent;
    u32 mantissa;
    u32 magnitude;
    u32 limit;
    u32 sign;
    s32 shift;

    bits.f = value;
    sign = bits.u >> 31;
    exponent = (bits.u >> 23) & 0xffu;
    mantissa = bits.u & 0x7fffffu;
    if ((fixed == NULL) || (exponent == 0xffu))
    {
        return FALSE;
    }
    if (exponent == 0u)
    {
        if (mantissa == 0u)
        {
            *fixed = 0;
            return TRUE;
        }
        shift = -126 - 23 + 12;
    }
    else
    {
        mantissa |= 0x800000u;
        shift = (s32)exponent - 127 - 23 + 12;
    }
    limit = (sign != 0u) ? 0x80000000u : 0x7fffffffu;
    if (shift >= 0)
    {
        if ((shift >= 32) || (mantissa > (limit >> (u32)shift)))
        {
            return FALSE;
        }
        magnitude = mantissa << (u32)shift;
    }
    else if (shift <= -32)
    {
        magnitude = 0u;
    }
    else
    {
        magnitude = mantissa >> (u32)-shift;
    }
    *fixed = (sign != 0u) ?
        ((magnitude == 0x80000000u) ? INT_MIN : -(s32)magnitude) :
        (s32)magnitude;
    return TRUE;
}

static u32 ndsRendererFoxBlasterAbsQ12(s32 value)
{
    return (value < 0) ? (u32)(-(s64)value) : (u32)value;
}

static v16 ndsRendererFoxBlasterQ12ToV16(s32 value, u32 scale_shift)
{
    u32 shift = 8u + scale_shift;

    if (value < 0)
    {
        return (v16)-(s32)((u32)(-(s64)value) >> shift);
    }
    return (v16)((u32)value >> shift);
}

/* relocData 316, decoded from the source bytes:
 *
 *   (  0,  24, 0), (  0, -26, 0),
 *   (-30, -26, 0), (-30,  24, 0), RGBA (219,0,134,0)
 *
 * Its combine mode uses shade RGB with full combiner alpha, texture disabled.
 * The DObj owns TraRotRpyRSca; the admitted path is exactly rotate.z 0 or pi,
 * selected from the source velocity by the caller. No texture, DL decode,
 * Vtx staging, matrix build, trig, or software-float multiply remains here. */
NDS_RENDERER_FAST_RUN_CODE
s32 ndsRendererSubmitFoxBlasterQuad(const Vec3f *translate,
                                    f32 scale_x, f32 scale_y,
                                    s32 facing)
{
    NDS_FIGHTER_PACKET_DMA_WAIT();
    s32 tx;
    s32 ty;
    s32 tz;
    s32 sx;
    s32 sy;
    s32 x0;
    s32 x1;
    s32 y0;
    s32 y1;
    s32 span_x;
    s32 span_y0;
    s32 span_y1;
    v16 vx0;
    v16 vx1;
    v16 vy0;
    v16 vy1;
    v16 vz;
    u32 max_q12;
    u32 scale_shift = 0u;

    if ((translate == NULL) || ((facing != 1) && (facing != -1)) ||
        (ndsRendererFoxBlasterFloatToQ12(translate->x, &tx) == FALSE) ||
        (ndsRendererFoxBlasterFloatToQ12(translate->y, &ty) == FALSE) ||
        (ndsRendererFoxBlasterFloatToQ12(translate->z, &tz) == FALSE) ||
        (ndsRendererFoxBlasterFloatToQ12(scale_x, &sx) == FALSE) ||
        (ndsRendererFoxBlasterFloatToQ12(scale_y, &sy) == FALSE) ||
        (sx <= 0) || (sy <= 0) || (sx > (INT_MAX / 30)) ||
        (sy > (INT_MAX / 26)))
    {
        return FALSE;
    }
    /* OWNER DECISION 2026-08-13 -- the approved draw-only bore offset, and this
     * is the whole of it for the beam. `translate` is const and is the weapon
     * DObj's own world position: it is not written here, so spawn, attack_pos,
     * hitbox and collision are untouched by construction.
     *
     * The raise lands on the DECODED translation, before span_x/span_y0/span_y1
     * apply the source scale to the quad's four source vertices. scale.x runs
     * 1.0 -> 53.33 over a shot's first ten ticks; folding the offset in later
     * would stretch the raise by that same 53x as the beam grew. */
    if (ty > (INT_MAX - NDS_FOX_BLASTER_BORE_OFFSET_Y_Q12))
    {
        return FALSE;
    }
    ty += NDS_FOX_BLASTER_BORE_OFFSET_Y_Q12;
    span_x = 30 * sx;
    span_y0 = 24 * sy;
    span_y1 = 26 * sy;
    if (facing > 0)
    {
        if ((tx < (INT_MIN + span_x)) ||
            (ty > (INT_MAX - span_y0)) ||
            (ty < (INT_MIN + span_y1)))
        {
            return FALSE;
        }
        x0 = tx;
        x1 = tx - span_x;
        y0 = ty + span_y0;
        y1 = ty - span_y1;
    }
    else
    {
        /* Rz(pi): local -X becomes world +X and local Y changes sign. */
        if ((tx > (INT_MAX - span_x)) ||
            (ty < (INT_MIN + span_y0)) ||
            (ty > (INT_MAX - span_y1)))
        {
            return FALSE;
        }
        x0 = tx;
        x1 = tx + span_x;
        y0 = ty - span_y0;
        y1 = ty + span_y1;
    }
    max_q12 = ndsRendererFoxBlasterAbsQ12(x0);
#define NDS_FOX_BLASTER_MAX_Q12(value) do { \
    u32 magnitude__ = ndsRendererFoxBlasterAbsQ12((value)); \
    if (magnitude__ > max_q12) { max_q12 = magnitude__; } \
} while (0)
    NDS_FOX_BLASTER_MAX_Q12(x1);
    NDS_FOX_BLASTER_MAX_Q12(y0);
    NDS_FOX_BLASTER_MAX_Q12(y1);
    NDS_FOX_BLASTER_MAX_Q12(tz);
#undef NDS_FOX_BLASTER_MAX_Q12
    while ((scale_shift < NDS_RENDERER_PARTICLE_MAX_SCALE_SHIFT) &&
           ((max_q12 >> (8u + scale_shift)) > 32767u))
    {
        scale_shift++;
    }
    if ((max_q12 >> (8u + scale_shift)) > 32767u)
    {
        return FALSE;
    }

    ndsRendererFlushWhispyNativePacket();
    /* A direct weapon display cannot borrow an open particle primitive. Flush
     * it first if ordering ever places one here, then own one balanced matrix
     * push for this source quad. */
    ndsRendererEndParticleQuads();
    ndsRendererHardwareEndBatch();
    if (ndsRendererLoadFoxBlasterNoZCameraMatrices() == FALSE)
    {
        return FALSE;
    }
    glPushMatrix();
    if (scale_shift != 0u)
    {
        s32 factor = inttof32(1 << scale_shift);
        glScalef32(factor, factor, factor);
    }
    /* Match the interpreted renderer's GL_NOTEXTURE TEXIMAGE_PARAM contract.
     * Clearing DISP3DCNT's global texture bit is not the same GX material
     * state and visibly shifts this thin saturated beam on DS. The shared
     * no-texture name carries no texel payload and is normally already hot. */
    glEnable(GL_TEXTURE_2D);
    ndsRendererHardwareBindNoTexture(NULL);
    /* The generic source renderer derives ID 1 from this list's single
     * combine command. Keep that exact ID: the spawn glow uses particle ID 0,
     * and collapsing both to 0 changes their DS translucent-overlap result. */
    ndsRendererHardwareSetPolyFmt(
        POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(1));
    vx0 = ndsRendererFoxBlasterQ12ToV16(x0, scale_shift);
    vx1 = ndsRendererFoxBlasterQ12ToV16(x1, scale_shift);
    vy0 = ndsRendererFoxBlasterQ12ToV16(y0, scale_shift);
    vy1 = ndsRendererFoxBlasterQ12ToV16(y1, scale_shift);
    vz = ndsRendererFoxBlasterQ12ToV16(tz, scale_shift);
    /* The source quadrangle decodes to triangles 0/1/2 and 0/2/3. A DS
     * GL_QUAD covers the same mathematical area but rasterizes this five-pixel
     * beam differently, so retain the source triangle split exactly. */
    glBegin(GL_TRIANGLES);
    /* GX BEGIN establishes the primitive's vertex state. Match the generic
     * path and write COLOR after it; writing COLOR first inherits the prior
     * primitive's latched color on hardware. */
    glColor(RGB15(27, 0, 16));
    glVertex3v16(vx0, vy0, vz);
    glVertex3v16(vx0, vy1, vz);
    glVertex3v16(vx1, vy1, vz);
    glVertex3v16(vx0, vy0, vz);
    glVertex3v16(vx1, vy1, vz);
    glVertex3v16(vx1, vy0, vz);
    ndsRendererHardwareEndBatch();
    glPopMatrix(1);
    sNdsRendererHardwareMatrixLoaded = FALSE;
    sNdsRendererHardwareMatrixMode = NDS_RENDERER_HW_MATRIX_MODE_NONE;
    return TRUE;
}

/* Fox's blaster geometry, uploaded once. Unlike the glow this reads no asset
 * file: nds_fox_gun.c carries the source's own CI4 32x16 and its 16 RGBA5551
 * colours in the DS channel order, so the "conversion" is a memcpy into VRAM.
 * Its own immutable GL name is scene-owned directly, because a 22-triangle
 * part that appears and disappears with a motion script must not consume a
 * dynamic material-cache slot against the fighter's own materials. */
static int sNdsRendererFoxGunName;
static int sNdsRendererFoxGunPaletteFormat = -1;

static void ndsRendererHardwareResetFoxGunTextureState(void)
{
    sNdsRendererFoxGunName = 0;
    sNdsRendererFoxGunPaletteFormat = -1;
    gNdsRendererFoxGunBytes = 0u;
}

NDS_RENDERER_COLD static void ndsRendererHardwareReleaseFoxGunTexture(void)
{
    if (sNdsRendererFoxGunName != 0)
    {
        if (sNdsRendererHardwareBoundTextureName ==
            (u32)sNdsRendererFoxGunName)
        {
            sNdsRendererHardwareBoundTextureName = 0u;
        }
        ndsRendererHardwareFencedGlDeleteTextures(
            1, &sNdsRendererFoxGunName);
    }
    ndsRendererHardwareResetFoxGunTextureState();
}

NDS_RENDERER_COLD s32 ndsRendererHardwarePrepareFoxGunTexture(void)
{
    const u8 *texels;
    const u16 *palette;
    u32 texel_bytes = 0u;
    u32 palette_entries = 0u;
    int size_x;
    int size_y;
    int name = 0;
    /* No WRAP_S/WRAP_T: MiscData315's G_SETTILE (command 10) sets cmS and cmT
     * to G_TX_CLAMP, and libnds spells clamp as the absence of those bits. It
     * matters at the seam -- the baked texcoords touch the exact far edge
     * (s=512 of 512, t=1024 of 1024), which repeat wraps back to texel 0. */
    int params = TEXGEN_TEXCOORD;

    if (sNdsRendererFoxGunName != 0)
    {
        return TRUE;
    }
    gNdsRendererFoxGunPrepareCount++;
    texels = ndsFoxGunTexels(&texel_bytes);
    palette = ndsFoxGunPalette(&palette_entries);
    if ((texels == NULL) || (palette == NULL) ||
        (texel_bytes != ((NDS_FOX_GUN_TEXTURE_WIDTH *
                          NDS_FOX_GUN_TEXTURE_HEIGHT) >> 1)) ||
        (palette_entries != 16u) ||
        (ndsRendererHardwareTextureSizeEnum(
             NDS_FOX_GUN_TEXTURE_WIDTH, &size_x) == FALSE) ||
        (ndsRendererHardwareTextureSizeEnum(
             NDS_FOX_GUN_TEXTURE_HEIGHT, &size_y) == FALSE))
    {
        goto fail;
    }
    if (ndsRendererHardwareFencedGlGenTextures(1, &name) == 0)
    {
        goto fail;
    }
    sNdsRendererFoxGunName = name;
    ndsRendererHardwareBindTextureName(NULL, (u32)name);
    if (ndsRendererHardwareFencedGlTexImage2D(
            GL_TEXTURE_2D, 0, GL_RGB16, size_x, size_y, 0, params,
            texels) == 0)
    {
        goto fail;
    }
    glColorTableEXT(GL_TEXTURE_2D, 0, (int)palette_entries, 0, 0, palette);
    glGetColorTableParameterEXT(
        GL_TEXTURE_2D, GL_COLOR_TABLE_FORMAT_EXT,
        &sNdsRendererFoxGunPaletteFormat);
    if (sNdsRendererFoxGunPaletteFormat < 0)
    {
        goto fail;
    }
    gNdsRendererFoxGunBytes =
        texel_bytes + (palette_entries * sizeof(u16));
    return TRUE;

fail:
    ndsRendererHardwareReleaseFoxGunTexture();
    gNdsRendererFoxGunFailCount++;
    return FALSE;
}

/* Submit the blaster.
 *
 * `composed` is the FINAL matrix, built by the caller exactly the way a fighter
 * root's is: joint 17's world matrix, times the frame camera modelview, times
 * the projection.
 *
 * THE MATRIX GOES THROUGH ndsRendererLoadHardwareRawComposedMatrix, NOT
 * glLoadMatrix4x4. Loading it by hand is what made this row look fixed while the
 * gun was invisible, and it got two separate things wrong:
 *
 *   * The world-unit half of the encoding. Vertices are submitted as
 *     `source << (12 - NDS_RENDERER_HW_WORLD_UNIT_SHIFT)` -- the x16 below --
 *     and the composed matrix's complete homogeneous row 3 must be divided by
 *     the same 256 (ndsRendererBuildRawHardwareMatrix). Applying one half and
 *     not the other renders the mesh at 1/256 scale, correctly placed and
 *     correctly oriented and far too small to rasterize. MEASURED on
 *     build-c128-foxgun with no rebuild: the 44 corners spanned 0.036 x 0.032
 *     px around (143.97, 47.90), 44/44 inside the viewport, 0 behind the
 *     camera. The same captured matrix with the shift gives 9.245 x 8.191 px.
 *     Evidence: artifacts/verification/2026-08-12_fox-gun-matrix.txt, replayed
 *     by scripts/fox_gun_screen_bounds.py.
 *   * GL_PROJECTION. A composed MVP in GL_MODELVIEW is only right when the
 *     projection is identity, and it is NOT identity here -- this target builds
 *     NDS_FIGHTER_HW_MTX=1, so the fighter that draws immediately before
 *     leaves the camera projection loaded. The pair loader sets identity.
 *
 * This runs immediately after the fighter's own production run, so it inherits
 * a live GX context and owns only what it changes: one matrix pair, one texture
 * bind, one poly format, one colour, one batch. It never touches the fighter's
 * baked stream, which is the whole point of an overlay.
 */
s32 ndsRendererSubmitFoxGun(const NDSRendererMatrix20p12 *composed)
{
    NDS_FIGHTER_PACKET_DMA_WAIT();
    const NDSFoxGunVertex *vertices;
    const u8 (*triangles)[3];
    u32 vertex_count = 0u;
    u32 triangle_count = 0u;
    u32 index;

    if (composed == NULL)
    {
        return FALSE;
    }
    if (ndsRendererHardwarePrepareFoxGunTexture() == FALSE)
    {
        return FALSE;
    }
    vertices = ndsFoxGunVertices(&vertex_count);
    triangles = ndsFoxGunTriangles(&triangle_count);
    if ((vertices == NULL) || (triangles == NULL) ||
        (vertex_count == 0u) || (triangle_count == 0u))
    {
        return FALSE;
    }

    ndsRendererHardwareEndBatch();
    ndsRendererLoadHardwareRawComposedMatrix(
        composed, ndsRendererNextMatrixGeneration());

    glEnable(GL_TEXTURE_2D);
    ndsRendererHardwareBindTextureName(NULL, (u32)sNdsRendererFoxGunName);
    /* CULL_NONE, not CULL_BACK. The source triangles wind for the N64's
     * front-face convention, and the DS's is the other one, so culling here
     * would show the gun's inside faces or nothing at all. Twenty-two triangles
     * do not pay for getting that wrong; tighten it only against a screenshot
     * pair that proves which faces the DS keeps. */
    ndsRendererHardwareSetPolyFmt(
        POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(0));
    glBegin(GL_TRIANGLES);
    /* AFTER glBegin, and never omitted. The source combiner for this display
     * list is TEXEL0 x SHADE (G_SETCOMBINE at command 6 of MiscData315's list),
     * so the DS's MODULATE needs a latched colour; with none the gun inherits
     * whatever the fighter's last vertex left in GX and can come out black.
     * White is the honest stand-in: it shows the source palette unmodulated.
     * The source's directional term (light 0xb3b3b3 over ambient 0x808080,
     * G_MOVEWORD commands 1..4) is NOT reproduced, because hardware lighting
     * would have to rotate these normals by the vector matrix and this path
     * deliberately loads a composed MVP there -- R2-03 E16b's rule that normals
     * must never be rotated by the projection. Recorded as a fidelity delta. */
    glColor(RGB15(31, 31, 31));
    for (index = 0u; index < triangle_count; index++)
    {
        u32 corner;

        for (corner = 0u; corner < 3u; corner++)
        {
            const NDSFoxGunVertex *vertex =
                &vertices[triangles[index][corner]];

            glTexCoord2t16(
                (t16)(vertex->st[0] >> NDS_FOX_GUN_TEXCOORD_SHIFT),
                (t16)(vertex->st[1] >> NDS_FOX_GUN_TEXCOORD_SHIFT));
            glVertex3v16(
                (v16)(vertex->pos[0] * NDS_FOX_GUN_VERTEX_SCALE),
                (v16)(vertex->pos[1] * NDS_FOX_GUN_VERTEX_SCALE),
                (v16)(vertex->pos[2] * NDS_FOX_GUN_VERTEX_SCALE));
        }
    }
    ndsRendererHardwareEndBatch();
    sNdsRendererHardwareMatrixLoaded = FALSE;
    sNdsRendererHardwareMatrixMode = NDS_RENDERER_HW_MATRIX_MODE_NONE;
    gNdsRendererFoxGunDrawCount++;
    gNdsRendererFoxGunTriangleCount += triangle_count;
    return TRUE;
}

/* The afterimage trail (nds_renderer.h). The source strip
 * (ftdisplaymain.c:589-596) is one gSPVertex of `count` shaded vertices and
 * the triangles (i, i+1, i+2), (i+1, i+3, i+2) for each pair step, drawn on
 * the translucent list with combine G_CC_SHADE and culling and lighting off
 * (dFTDisplayMainAfterImageVertexDL). The DS keeps the shade colour per
 * vertex but has one alpha per polygon, so each quad is its own group at the
 * mean of its two edges' alpha; a quad whose alpha rounds to 0 is skipped
 * (DS alpha 0 draws wireframe). One polygon number for the whole trail: where
 * the strip folds over itself the DS blends it once, the N64 twice, but with
 * one a quad the edges where two meet would be drawn twice. */
volatile u32 gNdsRendererAfterImageDrawCount;
volatile u32 gNdsRendererAfterImageRejectCount;
static void ndsRendererLoadHardwareRawComposedMatrix(
    const NDSRendererMatrix20p12 *composed, u32 generation);

#define NDS_AFTERIMAGE_VERTEX_SCALE (1 << (12u - NDS_RENDERER_HW_WORLD_UNIT_SHIFT))
_Static_assert(NDS_RENDERER_AFTERIMAGE_VERTEX_LIMIT * NDS_AFTERIMAGE_VERTEX_SCALE <= 32767,
               "afterimage vertices must fit a v16");
#define NDS_AFTERIMAGE_VERTEX_LIMIT NDS_RENDERER_AFTERIMAGE_VERTEX_LIMIT

s32 ndsRendererSubmitAfterImage(const NDSRendererMatrix20p12 *composed,
                                const s16 (*xyz)[3], const u8 (*rgba)[4],
                                u32 count)
{
    NDS_FIGHTER_PACKET_DMA_WAIT();
    const u32 number = POLY_ID(ndsRendererNextPolyId());
    u32 i;

    if ((composed == NULL) || (xyz == NULL) || (rgba == NULL) || (count < 4u))
    {
        return FALSE;
    }
    for (i = 0u; i < count; i++)
    {
        u32 axis;

        for (axis = 0u; axis < 3u; axis++)
        {
            if ((xyz[i][axis] > NDS_AFTERIMAGE_VERTEX_LIMIT) ||
                (xyz[i][axis] < -NDS_AFTERIMAGE_VERTEX_LIMIT))
            {
                gNdsRendererAfterImageRejectCount++;
                return FALSE;
            }
        }
    }
    ndsRendererFlushWhispyNativePacket();
    ndsRendererEndParticleQuads();
    ndsRendererHardwareEndBatch();
    ndsRendererLoadHardwareRawComposedMatrix(
        composed, ndsRendererNextMatrixGeneration());
    /* The interpreted renderer's untextured contract, as the Fox blaster's. */
    glEnable(GL_TEXTURE_2D);
    ndsRendererHardwareBindNoTexture(NULL);
    for (i = 0u; (i + 3u) < count; i += 2u)
    {
        static const u8 kCorner[6] = { 0u, 1u, 2u, 1u, 3u, 2u };
        u32 alpha = (((u32)rgba[i][3] + (u32)rgba[i + 2u][3]) / 2u) >> 3;
        u32 corner;

        if (alpha == 0u)
        {
            continue;
        }
        ndsRendererHardwareSetPolyFmt(POLY_ALPHA(alpha) | POLY_CULL_NONE | number);
        glBegin(GL_TRIANGLES);
        for (corner = 0u; corner < 6u; corner++)
        {
            u32 v = i + kCorner[corner];

            glColor(RGB15(rgba[v][0] >> 3, rgba[v][1] >> 3, rgba[v][2] >> 3));
            glVertex3v16((v16)(xyz[v][0] * NDS_AFTERIMAGE_VERTEX_SCALE),
                         (v16)(xyz[v][1] * NDS_AFTERIMAGE_VERTEX_SCALE),
                         (v16)(xyz[v][2] * NDS_AFTERIMAGE_VERTEX_SCALE));
        }
        ndsRendererHardwareEndBatch();
    }
    sNdsRendererHardwareMatrixLoaded = FALSE;
    sNdsRendererHardwareMatrixMode = NDS_RENDERER_HW_MATRIX_MODE_NONE;
    gNdsRendererAfterImageDrawCount++;
    return TRUE;
}

/* THE FIGHTERS' SHADOWS (ft/ftshadow.c; nds_renderer.h). The source draws a four-bit
 * image as black (or a team's colour) by its own strength times the primitive's alpha,
 * with the texels under 15 of 255 left out, over whatever is there: it asks no depth.
 * The DS keeps the strength as a five-bit alpha of its own (A5I3, 256 bytes) and does
 * compare: a shadow under a wall or behind a hill is hidden like everything else. */
/* 4 to 7, one each: of two with the same number the DS draws the second only where the
 * first is not, and where two shadows meet the source's are darker. */
#define NDS_SHADOW_POLY_ID 4u
/* It lies in the floor, so its camera stands a little nearer. The DS moves a corner to
 * a whole pixel and leaves its depth as it was: seen at a slant, a floor's depth is
 * that of up to a row beside, and so is the shadow's. Two rows (Hyrule Castle: at less
 * than one, half of it was gone), and in units whatever two rows are from here. */
#define NDS_SHADOW_NEARER_ROWS 2u
#define NDS_SHADOW_NEARER_MIN 32u
#define NDS_SHADOW_NEARER_MAX 400u              /* a floor seen from its edge */
#define NDS_SHADOW_SCALE_BITS 3u                /* from half units to a v16's 1/16 */
#define NDS_SHADOW_DEEP 400                     /* 200 units to each side */
#define NDS_SHADOW_TEXELS_ACROSS 496            /* 31 texels, in sixteenths */
/* Words of the command FIFO: the camera and the image, and of a shadow a head and
 * seven for each point. */
#define NDS_SHADOW_WORDS_HEAD 22u
#define NDS_SHADOW_WORDS(points) (6u + (7u * (points)))
static int sNdsRendererShadowName;
static u32 sNdsRendererShadowFormat;            /* TEXIMAGE_PARAM and PLTT_BASE */
static u32 sNdsRendererShadowPalette;
static int sNdsRendererShadowPaletteName;
volatile u32 gNdsRendererShadowDrawCount;

NDS_RENDERER_COLD static void ndsRendererHardwareReleaseShadowTexture(void)
{
    if (sNdsRendererShadowName != 0)
    {
        if (sNdsRendererHardwareBoundTextureName == (u32)sNdsRendererShadowName)
        {
            sNdsRendererHardwareBoundTextureName = 0u;
        }
        ndsRendererHardwareFencedGlDeleteTextures(1, &sNdsRendererShadowName);
        sNdsRendererShadowName = 0;
    }
}

NDS_RENDERER_COLD s32 ndsRendererHardwarePrepareShadowTexture(const u32 *image)
{
    static const u16 kWhite[8] = { 0x7FFFu, 0x7FFFu, 0x7FFFu, 0x7FFFu,
                                   0x7FFFu, 0x7FFFu, 0x7FFFu, 0x7FFFu };
    /* (Not on the stack: libnds copies by DMA, which does not see it.) */
    u8 *const texels = (u8 *)(void *)sNdsRendererHardwareTextureScratch;
    int name = 0;
    int palette = -1;
    u32 i;

    if (sNdsRendererShadowName != 0)
    {
        return TRUE;
    }
    if ((image == NULL) || (ndsRendererHardwareFencedGlGenTextures(1, &name) == 0))
    {
        return FALSE;
    }
    for (i = 0u; i < (16u * 16u); i++)
    {
        /* A team's alpha, 180 of 255 (ftcommondata.c:353); without teams it is 160,
         * which the polygon's own alpha makes of it. */
        const u32 strength = (((image[i >> 3] >> (28u - ((i & 7u) * 4u))) & 15u) * 17u * 180u) / 255u;

        texels[i] = (strength < 15u) ? 0u : (u8)((((strength * 31u) + 127u) / 255u) << 3);
    }
    sNdsRendererShadowName = name;
    ndsRendererHardwareBindTextureName(NULL, (u32)name);
    if (ndsRendererHardwareFencedGlTexImage2D(
            GL_TEXTURE_2D, 0, GL_RGB8_A5, TEXTURE_SIZE_16, TEXTURE_SIZE_16, 0,
            TEXGEN_OFF | GL_TEXTURE_WRAP_S | GL_TEXTURE_WRAP_T |
                GL_TEXTURE_FLIP_S | GL_TEXTURE_FLIP_T,
            texels) == 0)
    {
        ndsRendererHardwareReleaseShadowTexture();
        return FALSE;
    }
    glColorTableEXT(GL_TEXTURE_2D, 0, 8, 0, 0, kWhite);
    glGetColorTableParameterEXT(GL_TEXTURE_2D, GL_COLOR_TABLE_FORMAT_EXT,
                                &palette);
    if (palette < 0)
    {
        ndsRendererHardwareReleaseShadowTexture();
        return FALSE;
    }
    sNdsRendererShadowFormat = (u32)glGetTexParameter();
    sNdsRendererShadowPalette = (u32)palette;
    sNdsRendererShadowPaletteName = glGlob->activePalette;
    return TRUE;
}

/* NDS_SHADOW_NEARER_ROWS rows of the picture at a shadow, in units of w, which is the
 * distance. With a step dz on the floor its row moves by (y'w - w'y) dz / w^2 halves of
 * the picture, 96 rows each, and w by w' dz. */
static inline __attribute__((always_inline, target("arm"))) u32
ndsRendererShadowNearer(const NDSRendererMatrix20p12 *camera,
                        const NDSRendererShadow *shadow)
{
    const s32 x = shadow->x[0];         /* half units */
    const s32 y = shadow->y[0];
    const s32 w = (s32)((((s64)x * camera->m[0][3]) +
                         ((s64)y * camera->m[1][3])) >> 13) +
                  (camera->m[3][3] >> 12);
    const s32 up = (s32)((((s64)x * camera->m[0][1]) +
                          ((s64)y * camera->m[1][1])) >> 13) +
                   (camera->m[3][1] >> 12);
    const s32 along = (s32)(((s64)w * camera->m[2][3]) >> 12);
    const s32 slant = (s32)((((s64)w * camera->m[2][1]) -
                             ((s64)up * camera->m[2][3])) >> 12);
    u32 units;

    if ((w <= 0) || (w > 0xffff))
    {
        return NDS_SHADOW_NEARER_MIN;
    }
    if (slant == 0)
    {
        return NDS_SHADOW_NEARER_MAX;
    }
    units = ((u32)w * (u32)((along < 0) ? -along : along)) /
            ((96u / NDS_SHADOW_NEARER_ROWS) *
             (u32)((slant < 0) ? -slant : slant));
    return (units < NDS_SHADOW_NEARER_MIN) ? NDS_SHADOW_NEARER_MIN :
        ((units > NDS_SHADOW_NEARER_MAX) ? NDS_SHADOW_NEARER_MAX : units);
}

/* All of it is whole command words, straight into the stream: piece by piece through the
 * renderer this took 5K ticks a picture (2026-12-24). */
s32 __attribute__((noinline, target("arm"), optimize("Os")))
ndsRendererSubmitShadows(const NDSRendererMatrix20p12 *camera,
                         const NDSRendererShadow *shadows, u32 count)
{
    const NDSRendererShadow *const end = shadows + count;
    u32 number = POLY_CULL_NONE | POLY_ID(NDS_SHADOW_POLY_ID);
    volatile uint32_t *out;
    u32 move;
    s32 step;
    s32 share;
    u32 way = 0u;
    u32 row;
    u32 col;

    NDS_FIGHTER_PACKET_DMA_WAIT();
    if ((sNdsRendererShadowName == 0) || (count == 0u) ||
        (count > NDS_RENDERER_SHADOWS_MAX))
    {
        return FALSE;
    }
    /* A step towards the camera takes as much from w, which is the distance, and the
     * projection's share of it from z: the ratio of the two in any row but the last;
     * the one that looks the most along the view has it best. */
    for (row = 1u; row < 3u; row++)
    {
        const s32 most = camera->m[way][3];
        const s32 its = camera->m[row][3];

        if (((its < 0) ? -its : its) > ((most < 0) ? -most : most))
        {
            way = row;
        }
    }
    if (camera->m[way][3] == 0)
    {
        return FALSE;
    }
    step = (s32)ndsRendererShadowNearer(camera, shadows);
    share = (step * 16) * ((camera->m[way][2] * 256) / camera->m[way][3]);
    if ((sNdsRendererParticleQuadOpen != 0u) ||
        (sNdsRendererWhispyPacket.word_count != 0u))
    {
        ndsRendererFlushWhispyNativePacket();
        ndsRendererEndParticleQuads();
    }
    ndsRendererHardwareEndBatch();
    glEnable(GL_TEXTURE_2D);
    move = gNdsGxs.step;
    if ((move != 0u) &&
        ((gNdsGxs.at + NDS_SHADOW_WORDS_HEAD +
          (count * NDS_SHADOW_WORDS(NDS_RENDERER_SHADOW_POINTS))) > gNdsGxs.limit))
    {
        ndsGxsSpill();
    }
    out = gNdsGxs.at;
#define NDS_SHADOW_PUT(word_) (*out = (word_), out = ndsGxsNext(out, move))
    NDS_SHADOW_PUT(FIFO_COMMAND_PACK(NDS_GX_CMD_MTX_MODE, NDS_GX_CMD_MTX_IDENTITY,
                                     NDS_GX_CMD_MTX_MODE, NDS_GX_CMD_MTX_LOAD4X4));
    NDS_SHADOW_PUT(GL_PROJECTION);
    NDS_SHADOW_PUT(GL_MODELVIEW);
    for (row = 0u; row < 3u; row++)
    {
        for (col = 0u; col < 4u; col++)
        {
            NDS_SHADOW_PUT((u32)camera->m[row][col] << NDS_SHADOW_SCALE_BITS);
        }
    }
    for (col = 0u; col < 4u; col++)
    {
        const s32 nearer = (col == 2u) ? share : (col == 3u) ? (step << 12) : 0;

        NDS_SHADOW_PUT((u32)((camera->m[3][col] - nearer +
                              (1 << (NDS_RENDERER_HW_WORLD_UNIT_SHIFT - 1u))) >>
                             NDS_RENDERER_HW_WORLD_UNIT_SHIFT));
    }
    NDS_SHADOW_PUT(FIFO_COMMAND_PACK(NDS_GX_CMD_TEXIMAGE, NDS_GX_CMD_PLTT, 0u, 0u));
    NDS_SHADOW_PUT(sNdsRendererShadowFormat);
    NDS_SHADOW_PUT(sNdsRendererShadowPalette);
    for (; shadows != end; shadows++)
    {
        const u32 points = shadows->points;
        u32 i;

        NDS_SHADOW_PUT(FIFO_COMMAND_PACK(NDS_GX_CMD_POLY_ATTR, NDS_GX_CMD_BEGIN,
                                         NDS_GX_CMD_COLOR, NDS_GX_CMD_TEXCOORD));
        NDS_SHADOW_PUT(POLY_ALPHA((shadows->is_team != FALSE) ? 31u : 27u) | number);
        number += POLY_ID(1u);
        NDS_SHADOW_PUT(GL_QUAD_STRIP);
        NDS_SHADOW_PUT(shadows->color);
        for (i = 0u; i < points; i++)
        {
            const u32 across = (u32)(u16)shadows->t[i] << 16;
            const u32 xy = (u32)(u16)shadows->x[i] |
                ((u32)(u16)shadows->y[i] << 16);

            NDS_SHADOW_PUT(across);
            NDS_SHADOW_PUT(FIFO_COMMAND_PACK(
                NDS_GX_CMD_VTX16, NDS_GX_CMD_TEXCOORD, NDS_GX_CMD_VTX16,
                ((i + 1u) == points) ? 0u : NDS_GX_CMD_TEXCOORD));
            NDS_SHADOW_PUT(xy);
            NDS_SHADOW_PUT(NDS_SHADOW_DEEP);
            NDS_SHADOW_PUT(across | NDS_SHADOW_TEXELS_ACROSS);
            NDS_SHADOW_PUT(xy);
            NDS_SHADOW_PUT((u16)-NDS_SHADOW_DEEP);
        }
        /* In a word of its own: the last command of a packed word has to have a
         * parameter (GBATEK, the geometry FIFO), and END has none. */
        NDS_SHADOW_PUT(NDS_GX_CMD_END);
        NDS_SHADOW_PUT(0u);
        gNdsRendererShadowDrawCount++;
    }
#undef NDS_SHADOW_PUT
    gNdsGxs.at = out;
    /* What the others are told: this image is bound, and no matrix is theirs. */
    sNdsRendererHardwareBoundTextureName = (u32)sNdsRendererShadowName;
    sNdsRendererHardwareActiveTextureEntry = NULL;
    glGlob->activeTexture = sNdsRendererShadowName;
    glGlob->activePalette = sNdsRendererShadowPaletteName;
    ndsRendererHardwareInvalidateGXState(NDS_RENDERER_GX_STATE_ALL);
    sNdsRendererHardwareMatrixLoaded = FALSE;
    sNdsRendererHardwareMatrixMode = NDS_RENDERER_HW_MATRIX_MODE_NONE;
    return TRUE;
}

/* A QUAD THAT FACES THE CAMERA. Its corners are always one unit from its middle, and the
 * matrix has the rest: a unit to its right and a unit up as they are on the screen, and
 * where its middle is there. Through the particles' batch, which one quad had to open and
 * close for itself, this took 11K ticks (2026-12-24). */
#define NDS_FACING_WORDS 36u
s32 __attribute__((noinline, target("arm"), optimize("Os")))
ndsRendererSubmitFacingQuad(const NDSRendererMatrix20p12 *camera,
                            const s32 right[3], const s32 up[3],
                            const NDSRendererFacingQuad *quad)
{
    const NDSRendererImage *const image = quad->image;
    const u32 across = quad->texels << 4;               /* in sixteenths */
    const u32 down = quad->texels << (4u + 16u);
    s32 words[3][4];
    volatile uint32_t *out;
    u32 move;
    u32 row;
    u32 col;

    NDS_FIGHTER_PACKET_DMA_WAIT();
    if (image->name == 0u)
    {
        return FALSE;
    }
    for (col = 0u; col < 4u; col++)
    {
        const s32 a = camera->m[0][col];
        const s32 b = camera->m[1][col];
        const s32 c = camera->m[2][col];
        s32 x = (s32)((((s64)right[0] * a) + ((s64)right[1] * b) +
                       ((s64)right[2] * c)) >> 4);
        const s32 y = (s32)((((s64)up[0] * a) + ((s64)up[1] * b) +
                             ((s64)up[2] * c)) >> 4);

        if (quad->is_mirrored != FALSE)
        {
            x = -x;
        }
        /* Q20 of the axis, Q15 of the turn, Q8 of the size, to Q12; and a vertex's unit
         * is 256 of the world's. */
        words[0][col] = (s32)((((((s64)quad->cosine * x) + ((s64)quad->sine * y)) >> 15) *
                               quad->half + (1 << 23)) >> 24);
        words[1][col] = (s32)((((((s64)quad->cosine * y) - ((s64)quad->sine * x)) >> 15) *
                               quad->half + (1 << 23)) >> 24);
        words[2][col] = (s32)((((((s64)quad->center[0] * a) + ((s64)quad->center[1] * b) +
                                 ((s64)quad->center[2] * c)) >> 8) +
                               camera->m[3][col] + 128) >> 8);
    }
    if ((sNdsRendererParticleQuadOpen != 0u) ||
        (sNdsRendererWhispyPacket.word_count != 0u))
    {
        ndsRendererFlushWhispyNativePacket();
        ndsRendererEndParticleQuads();
    }
    ndsRendererHardwareEndBatch();
    glEnable(GL_TEXTURE_2D);
    move = gNdsGxs.step;
    if ((move != 0u) && ((gNdsGxs.at + NDS_FACING_WORDS) > gNdsGxs.limit))
    {
        ndsGxsSpill();
    }
    out = gNdsGxs.at;
#define NDS_FACING_PUT(word_) (*out = (word_), out = ndsGxsNext(out, move))
#define NDS_FACING_CORNER(x_, y_) \
    ((((u32)(x_) * 64u) & 0x3ffu) | ((((u32)(y_) * 64u) & 0x3ffu) << 10))
    NDS_FACING_PUT(FIFO_COMMAND_PACK(NDS_GX_CMD_MTX_MODE, NDS_GX_CMD_MTX_IDENTITY,
                                     NDS_GX_CMD_MTX_MODE, NDS_GX_CMD_MTX_LOAD4X4));
    NDS_FACING_PUT(GL_PROJECTION);
    NDS_FACING_PUT(GL_MODELVIEW);
    for (row = 0u; row < 4u; row++)
    {
        for (col = 0u; col < 4u; col++)
        {
            /* (Nothing has a third dimension here.) */
            NDS_FACING_PUT((row == 2u) ? 0u : (u32)words[(row == 3u) ? 2u : row][col]);
        }
    }
    NDS_FACING_PUT(FIFO_COMMAND_PACK(NDS_GX_CMD_TEXIMAGE, NDS_GX_CMD_PLTT,
                                     NDS_GX_CMD_POLY_ATTR, NDS_GX_CMD_BEGIN));
    NDS_FACING_PUT(image->format);
    NDS_FACING_PUT(image->palette);
    NDS_FACING_PUT(POLY_ALPHA(quad->alpha) | POLY_CULL_NONE |
                   POLY_ID(ndsRendererNextPolyId()));
    NDS_FACING_PUT(GL_QUAD);
    NDS_FACING_PUT(FIFO_COMMAND_PACK(NDS_GX_CMD_COLOR, NDS_GX_CMD_TEXCOORD,
                                     NDS_GX_CMD_VTX10, NDS_GX_CMD_TEXCOORD));
    NDS_FACING_PUT(0x7FFFu);
    NDS_FACING_PUT(down);
    NDS_FACING_PUT(NDS_FACING_CORNER(-1, -1));
    NDS_FACING_PUT(across | down);
    NDS_FACING_PUT(FIFO_COMMAND_PACK(NDS_GX_CMD_VTX10, NDS_GX_CMD_TEXCOORD,
                                     NDS_GX_CMD_VTX10, NDS_GX_CMD_TEXCOORD));
    NDS_FACING_PUT(NDS_FACING_CORNER(1, -1));
    NDS_FACING_PUT(across);
    NDS_FACING_PUT(NDS_FACING_CORNER(1, 1));
    NDS_FACING_PUT(0u);
    NDS_FACING_PUT(NDS_GX_CMD_VTX10);
    NDS_FACING_PUT(NDS_FACING_CORNER(-1, 1));
#undef NDS_FACING_CORNER
#undef NDS_FACING_PUT
    gNdsGxs.at = out;
    /* What the others are told: this image is bound, and no matrix is theirs. */
    sNdsRendererHardwareBoundTextureName = image->name;
    sNdsRendererHardwareActiveTextureEntry = NULL;
    glGlob->activeTexture = (int)image->name;
    glGlob->activePalette = image->palette_name;
    ndsRendererHardwareInvalidateGXState(NDS_RENDERER_GX_STATE_ALL);
    sNdsRendererHardwareMatrixLoaded = FALSE;
    sNdsRendererHardwareMatrixMode = NDS_RENDERER_HW_MATRIX_MODE_NONE;
    return TRUE;
}

/* DEBUG-ONLY world-space collision-diamond, for tuning the fireball's
 * stage-collision box. The DS geometry engine has no line primitive, so the
 * diamond is drawn as two filled translucent triangles (a flat diamond shape)
 * through the same particle camera matrix and scale the quad batch uses, so it
 * lands exactly where the collision probes reach. Must be called while a
 * particle quad batch is OPEN -- glBegin(GL_TRIANGLE) closes the preceding quad
 * group on this hardware (no glEnd needed) and the caller's
 * ndsRendererEndParticleQuads flushes everything. The diamond is axis-aligned
 * in world space: cx/cy/cz is the fireball translate; top/center/bottom/width
 * are the MPObjectColl offsets. */
void ndsRendererSubmitDebugDiamond(f32 cx, f32 cy, f32 cz,
                                   f32 top, f32 center,
                                   f32 bottom, f32 width)
{
    NDS_FIGHTER_PACKET_DMA_WAIT();
    ndsRendererFlushWhispyNativePacket();
    if (sNdsRendererParticleQuadOpen == 0u)
    {
        return;
    }
    /* Translucent green, unlit, both faces: a visible overlay that does not
     * fully occlude the fireball sprite beneath it. Disable the texture so the
     * triangles draw as flat colour. */
    glDisable(GL_TEXTURE_2D);
    ndsRendererHardwareSetPolyFmt(POLY_ALPHA(10) | POLY_CULL_NONE |
                                  POLY_ID(0));
    glColor(RGB15(0, 31, 0));
    glBegin(GL_TRIANGLE);
    /* The batch pushed a matrix scaled by the current shift; emit vertices in
     * the same world-fixed / shift units the quad submitter uses so they land
     * in the same place. */
    {
        s32 sx = ndsRendererParticleWorldToV16(cx, sNdsRendererParticleScaleShift);
        s32 sc = ndsRendererParticleWorldToV16(cy + center,
                                               sNdsRendererParticleScaleShift);
        s32 st = ndsRendererParticleWorldToV16(cy + top,
                                               sNdsRendererParticleScaleShift);
        s32 sb = ndsRendererParticleWorldToV16(cy + bottom,
                                               sNdsRendererParticleScaleShift);
        s32 sw = ndsRendererParticleWorldToV16(width,
                                               sNdsRendererParticleScaleShift);
        s32 sz = ndsRendererParticleWorldToV16(cz,
                                               sNdsRendererParticleScaleShift);
        /* Two triangles: top/right/center, center/bottom/left -- a flat diamond
         * spanning top..bottom and -width..+width. */
        glVertex3v16(sx, st, sz);
        glVertex3v16(sx + sw, sc, sz);
        glVertex3v16(sx - sw, sc, sz);

        glVertex3v16(sx - sw, sc, sz);
        glVertex3v16(sx + sw, sc, sz);
        glVertex3v16(sx, sb, sz);
    }
    /* Leave the triangle group open; ndsRendererEndParticleQuads flushes it. Do
     * NOT re-enable GL_TEXTURE_2D here -- the batch is about to close. */
}

NDS_RENDERER_COLD void ndsRendererHardwareArmBattleStaticTextures(void)
{
    if ((gNdsRendererBattleStaticTextureEnabled != 0u) &&
        (sNdsRendererBattleStaticTexturePrepared != 0u) &&
        (sNdsRendererBattleStaticTextureArmed == 0u))
    {
        memset((void *)gNdsRendererBattleTextureFenceCounts, 0,
               sizeof(gNdsRendererBattleTextureFenceCounts));
        gNdsRendererBattleTextureFenceFirstClassPlus1 = 0u;
        gNdsRendererBattleTextureFenceFirstFrame = 0u;
        gNdsRendererBattleTextureFallbackFirstFrame = 0u;
        gNdsRendererBattleTextureFallbackFirstKeyHash = 0u;
        gNdsRendererBattleTextureFallbackFirstImageAsset = 0u;
        gNdsRendererBattleTextureFallbackFirstImageOffset = 0u;
        gNdsRendererBattleTextureFallbackFirstTlutAsset = 0u;
        gNdsRendererBattleTextureFallbackFirstTlutOffset = 0u;
        gNdsRendererBattleTextureFallbackFirstFormat = 0u;
        gNdsRendererBattleTextureFallbackFirstSize = 0u;
        gNdsRendererBattleTextureFallbackFirstWidth = 0u;
        gNdsRendererBattleTextureFallbackFirstHeight = 0u;
        gNdsRendererBattleTextureFallbackFirstFlags = 0u;
        gNdsRendererBattleTextureFallbackFirstCombineW0 = 0u;
        gNdsRendererBattleTextureFallbackFirstCombineW1 = 0u;
        sNdsRendererBattleStaticTextureArmed = TRUE;
        gNdsRendererBattleStaticTextureArmCount++;
    }
}

NDS_RENDERER_COLD void ndsRendererHardwareDiscardBattleStaticTextures(void)
{
    u32 was_prepared = sNdsRendererBattleStaticTexturePrepared;

    sNdsRendererBattleStaticTexturePrepared = FALSE;
    sNdsRendererBattleStaticTextureArmed = FALSE;
    ndsRendererHardwareDiscardTextureCache();
    if (was_prepared != 0u)
    {
        gNdsRendererBattleStaticTextureTeardownCount++;
    }
    sNdsRendererBattleStaticTexturePrepared = FALSE;
    sNdsRendererBattleStaticTextureArmed = FALSE;
    gNdsRendererStaticTexturePreparedNow = 0u;
}

void ndsRendererHardwareAbortBattleStaticTextures(void)
{
    /* Counted unconditionally and before anything else can early-out: this is
     * the entry point that makes the scene's textures unrecoverable, so "was it
     * called" must never depend on a build flag. See the row 6 note above. */
    gNdsRendererStageOwnerAbortCount++;
    u32 was_prepared = sNdsRendererBattleStaticTexturePrepared;

    /* This deliberately retains the armed bit through every pinned delete.
     * DiscardTextureCache records the violation and clears the bit last. */
    ndsRendererHardwareDiscardTextureCache();
    if (was_prepared != 0u)
    {
        gNdsRendererBattleStaticTextureTeardownCount++;
    }
    sNdsRendererBattleStaticTexturePrepared = FALSE;
    sNdsRendererBattleStaticTextureArmed = FALSE;
    gNdsRendererStaticTexturePreparedNow = 0u;
}

static void ndsRendererHardwareBindNoTexture(NDSRendererStats *stats)
{
    if (sNdsRendererHardwareNoTextureName == 0)
    {
        ndsRendererHardwareEndBatch();
        if (ndsRendererHardwareFencedGlGenTextures(
                1, &sNdsRendererHardwareNoTextureName) == 0)
        {
            return;
        }
        ndsRendererHardwareBindTextureState(
            sNdsRendererHardwareNoTextureName);
        sNdsRendererHardwareBoundTextureName =
            (u32)sNdsRendererHardwareNoTextureName;
        ndsRendererHardwareFencedGlTexImage2D(
            GL_TEXTURE_2D, 0, GL_NOTEXTURE, 0, 0, 0,
            TEXGEN_TEXCOORD, NULL);
    }
    else
    {
        ndsRendererHardwareBindTextureName(
            stats, (u32)sNdsRendererHardwareNoTextureName);
    }
    sNdsRendererHardwareActiveTextureEntry = NULL;
}
