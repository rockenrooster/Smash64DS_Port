/* Fixed four-vertex/six-index GX kernel shared by the baked effect owners.
 * Keep one out-of-line copy: duplicated texture/color submission exhausted
 * the all-content arena when Sing was added. No display-list execution.
 * Return polygon alpha (0 means invisible), or -1 for a failed texture bind. */
#if NDS_RENDERER_HW_TRIANGLES
/* GRADED ALPHA FOR IA8 QUADS. The generic cache uploads every entry as
 * RGB555 + ONE alpha bit. An IA8 glow (Pikachu's Thunder, Ness's PK Thunder) is
 * a four-texel bright core inside a twelve-texel alpha ramp, so the threshold
 * kept only the core: a bolt 300 units wide drew as a sub-pixel hairline and
 * Thunder was invisible with every draw counted. A3I5 is one byte a texel --
 * five index bits, three alpha bits -- so the 4-bit intensity lands exactly in
 * a 32-step palette and the ramp keeps eight coverage levels. Every owner here
 * uses the one combiner (PRIM - ENV) * TEXEL0 + ENV with TEXEL0 alpha, which
 * modulate cannot express: the palette IS that ramp, ENV at index 0 to PRIM at
 * 31, and the polygon colour is white. A grey palette drew the yellow fringe of
 * Thunder as grey. The ramp follows live material colours per entry. Dedicated
 * names, following the rebirth beam: no per-entry cache format, and half the
 * VRAM of the RGBA copy they replace. Names die with glResetTextures, so an
 * entry is only trusted inside the scene-texture generation that built it.
 *
 * CI4 OVER A 1-BIT TLUT takes the same road for a different reason. The source
 * draws those quads G_RM_AA_TEX_EDGE with bilinear filtering, so the one-bit
 * alpha arrives on screen as a one-texel coverage ramp; nearest sampling of the
 * same bit is a staircase. The sixteen colours fit the 32-entry palette as they
 * are, an opaque texel beside a clear one drops to 5/7 and the clear texel
 * beside it takes that neighbour's colour at 2/7 -- the ramp's integral, split
 * across the two texel cells the DS can address.
 *
 * EVERY TAP GOES THROUGH THE LANE. Fighter and effect files are O2R word
 * swapped in memory: logical byte i lives at i ^ 3. A fill that indexes the
 * image raw mirrors every four-texel group -- the defect family that has already
 * cost this port five sessions -- so both fills and the TLUT reader take the
 * lane from the config that names the file's layout.
 *
 * THE IMAGE, NOT THE TILE'S WINDOW. PK Thunder's head and wave and both of
 * Thunder Jolt's bursts are a quarter, 32 by 32, that the tile mirrors over 64
 * texels. Read as an image of the window's size they were stripes of the
 * quarter and of the images behind it (until 2026-12-24). The quarter goes up
 * as it is, and the texture's flip bits mirror it. */
/* SIXTEEN SLOTS, BECAUSE THE LIVE SET IS PER-FRAME AND ROSTER-SIZED.
 *
 * A slot cannot be recycled inside the frame that bound it: the geometry is
 * already in the list and the rasteriser reads its texels at scanline time, so
 * releasing that VRAM mid-frame corrupts polygons that are still pending. The
 * eviction rule below is therefore correct and must stay. The consequence is
 * that the table has to HOLD the whole set of distinct graded images drawn in
 * one frame, and that set is roster-sized: the five graded call sites are
 * Pikachu's Thunder, Thunder Jolt and the Jolt effect, plus Ness's PK Thunder
 * and PK tail, and each live instance contributes its own image because these
 * owners pass a LIVE `material->current_image` that changes per animation
 * frame. Four fighters can want twelve at once; eight refuses four of them.
 *
 * A refusal is not a crash and not a missing draw -- the caller falls through
 * to the generic cache -- but the generic cache carries ONE alpha bit, which
 * is the whole reason this helper exists: an IA8 glow reduced to a threshold
 * draws as a sub-pixel hairline. On screen that reads as "the effect did not
 * play", and which effects lose the race depends on who else is on the stage.
 * That is the owner's 2026-09-22 report of VFX that play or not depending on
 * the fighter combination.
 *
 * Sixteen rows cost 16 * 28 bytes of table and NO extra VRAM until a frame
 * actually needs the ninth texture, because entries are created on demand.
 * `gNdsGradedQuadLiveHighWater` reports the real peak so this number can be
 * set from a measurement instead of from this paragraph's arithmetic. */
#define NDS_GRADED_QUAD_TEXTURES 16u
typedef struct NDSGradedQuadTexture
{
    const u8 *image;
    /* The rest of the identity. `image` alone is NOT a key: width and height
     * come from the live tile window, the TLUT selects CI4 over IA8 and its
     * sixteen colours, and the lane decides whether the fill reads the file
     * word-swapped. One pointer can arrive under any of these, and a hit on
     * the pointer alone binds texels built for different content. */
    const u8 *tlut;
    u32 name;
    u32 generation;
    u32 prim; /* RGB the palette was built for */
    u32 env;
    u32 frame; /* sNdsRendererHardwareFrameSerial + 1 at the last bind */
    u32 serial; /* counts every fill and every new palette, of all rows */
    u32 flips;
    u16 width;
    u16 height;
    u8 lane;
} NDSGradedQuadTexture;
static NDSGradedQuadTexture sNdsGradedQuadTextures[NDS_GRADED_QUAD_TEXTURES];
static u16 sNdsGradedQuadPalette[32];
static u32 sNdsGradedQuadSerial;
volatile u32 gNdsGradedQuadTextureBuilds;
volatile u32 gNdsGradedQuadTextureFails;
volatile u32 gNdsGradedQuadPaletteUpdates;
/* Non-zero means the table filled and a slot had to be taken back. Reading it
 * beside gNdsGradedQuadTextureFails separates "recycled, drew" from "gave up". */
volatile u32 gNdsGradedQuadTextureRecycles;
/* The most entries ever bound within one hardware frame. This is the number
 * NDS_GRADED_QUAD_TEXTURES has to cover; anything at or above it means the
 * next roster can start refusing again. */
volatile u32 gNdsGradedQuadLiveHighWater;
/* Key misses that were NOT a stale-pointer miss: same image, different tile
 * window, TLUT or lane. A non-zero value proves the pointer-only key that
 * shipped through r36 was binding the wrong texels. */
volatile u32 gNdsGradedQuadIdentityMisses;

static void ndsGradedQuadRamp(u32 prim, u32 env)
{
    u32 i;

    for (i = 0u; i < 32u; i++)
    {
        u32 shift;
        u32 color = 0u;

        /* RGBA8888 r,g,b at 24,16,8 -> RGB15 r,g,b at 0,5,10. */
        for (shift = 24u; shift >= 8u; shift -= 8u)
        {
            u32 bright = (prim >> shift) & 0xffu;
            u32 dark = (env >> shift) & 0xffu;
            u32 value = ((dark * (31u - i)) + (bright * i) + 15u) / 31u;

            color |= (value >> 3) << (((24u - shift) >> 3) * 5u);
        }
        sNdsGradedQuadPalette[i] = (u16)color;
    }
}

typedef struct NDSGradedQuadFill
{
    const u8 *image;
    const u8 *tlut; /* NULL: IA8. Else CI4 over a 16-entry RGBA5551 TLUT. */
    u32 width;
    u32 height;
    u32 lane; /* 3 for an O2R word-swapped file, else 0 */
    u32 flips; /* The texture's wrap and flip bits. */
} NDSGradedQuadFill;

/* The image's texels along an axis of a tile: its mask's, where the window
 * repeats or mirrors them. */
static u32 ndsGradedQuadExtent(u32 mask, u32 window)
{
    return ((mask >= 3u) && (mask < 31u) && ((1u << mask) < window)) ?
        (1u << mask) : window;
}

static s32 ndsGradedQuadIa8Fill(u8 *pixels, u32 bytes, void *user_data)
{
    const NDSGradedQuadFill *fill = user_data;
    u32 i;

    for (i = 0u; i < bytes; i++)
    {
        u32 texel = fill->image[i ^ fill->lane];
        u32 intensity = texel >> 4;
        u32 alpha = texel & 0x0fu;

        /* I4 -> I5 by bit replication (0..15 -> 0..31), A4 -> A3. */
        pixels[i] = (u8)(((alpha >> 1) << 5) | (intensity << 1) | (intensity >> 3));
    }
    return TRUE;
}

static u32 ndsGradedQuadTlutEntry(const NDSGradedQuadFill *fill, u32 index)
{
    /* Big-endian halfword `index`, read through the lane one byte at a time. */
    return ((u32)fill->tlut[(index << 1) ^ fill->lane] << 8) |
           fill->tlut[((index << 1) + 1u) ^ fill->lane];
}

/* Each texel's palette index in A5I3's twin A3I5: 7 of alpha inside, 5 on the inner
 * side of an edge, 2 of its neighbour's colour on the outer one (the first of left, right,
 * above, below that has any), nothing elsewhere. Beyond the image is no edge: the tile
 * clamps or wraps there.
 *
 * Two passes over `pixels`: the indices first, 16 for a clear texel; then in reading
 * order what is above, i.e. a texel's left and upper neighbours are already what they
 * become (from 5 of alpha on they were opaque), the others still indices. One lookup a
 * texel: five, with the image's borders asked for at each, were 280K ticks for the 2,048
 * texels of Pikachu's Thunder Jolt, in the picture that first showed it (2026-12-23). */
#define NDS_GRADED_QUAD_CLEAR 16u
#define NDS_GRADED_QUAD_WAS_CLEAR(texel) ((texel) < (5u << 5))
#if defined(__arm__)
static s32 __attribute__((target("arm"))) ndsGradedQuadCi4Fill(u8 *pixels, u32 bytes, void *user_data);
#endif
static s32 ndsGradedQuadCi4Fill(u8 *pixels, u32 bytes, void *user_data)
{
    const NDSGradedQuadFill *fill = user_data;
    const u32 width = fill->width;
    const u32 count = width * fill->height;
    const u8 *const image = fill->image;
    const u32 lane = fill->lane;
    u8 index[16];
    u32 i;
    u32 x;

    (void)bytes;
    for (i = 0u; i < 16u; i++)
    {
        index[i] = (u8)(((ndsGradedQuadTlutEntry(fill, i) & 1u) != 0u) ?
            i : NDS_GRADED_QUAD_CLEAR);
    }
    /* (An even count: the caller's sizes are whole words.) */
    for (i = 0u; i < count; i += 2u)
    {
        const u32 pair = image[(i >> 1) ^ lane];

        pixels[i] = index[pair >> 4];
        pixels[i + 1u] = index[pair & 0x0fu];
    }
    x = 0u;
    for (i = 0u; i < count; i++)
    {
        const u32 self = pixels[i];
        const u32 left = (x != 0u) ? pixels[i - 1u] : ~0u;
        const u32 above = (i >= width) ? pixels[i - width] : ~0u;
        const u32 below = ((i + width) < count) ? pixels[i + width] : 17u;
        u32 right = 17u;
        u32 value;

        if (++x == width)
        {
            x = 0u;
        }
        else
        {
            right = pixels[i + 1u];
        }
        if (self < NDS_GRADED_QUAD_CLEAR)
        {
            value = ((right == NDS_GRADED_QUAD_CLEAR) ||
                     (below == NDS_GRADED_QUAD_CLEAR) ||
                     NDS_GRADED_QUAD_WAS_CLEAR(left) ||
                     NDS_GRADED_QUAD_WAS_CLEAR(above)) ?
                ((5u << 5) | self) : ((7u << 5) | self);
        }
        else if ((left != ~0u) && !NDS_GRADED_QUAD_WAS_CLEAR(left))
        {
            value = (2u << 5) | (left & 31u);
        }
        else if (right < NDS_GRADED_QUAD_CLEAR)
        {
            value = (2u << 5) | right;
        }
        else if ((above != ~0u) && !NDS_GRADED_QUAD_WAS_CLEAR(above))
        {
            value = (2u << 5) | (above & 31u);
        }
        else
        {
            value = (below < NDS_GRADED_QUAD_CLEAR) ? ((2u << 5) | below) : 0u;
        }
        pixels[i] = (u8)value;
    }
    return TRUE;
}

static void ndsGradedQuadTlutPalette(const NDSGradedQuadFill *fill)
{
    u32 i;

    for (i = 0u; i < 32u; i++)
    {
        u32 entry = (i < 16u) ? ndsGradedQuadTlutEntry(fill, i) : 0u;

        /* RGBA5551 r,g,b at 11,6,1 -> RGB15 r,g,b at 0,5,10. */
        sNdsGradedQuadPalette[i] = (u16)(((entry >> 11) & 31u) |
            (((entry >> 6) & 31u) << 5) | (((entry >> 1) & 31u) << 10));
    }
}

/* Stamp this frame on the entry and report the peak simultaneous live set.
 * The scan is over sixteen rows at the ~12 graded binds a frame this renderer
 * issues, so it is below the noise floor of the bind it accompanies, and it is
 * the only number that says whether NDS_GRADED_QUAD_TEXTURES is big enough for
 * a given roster. */
static void ndsGradedQuadNoteBind(NDSGradedQuadTexture *entry)
{
    u32 this_frame = sNdsRendererHardwareFrameSerial + 1u;
    u32 live = 0u;
    u32 i;

    entry->frame = this_frame;
    for (i = 0u; i < NDS_GRADED_QUAD_TEXTURES; i++)
    {
        if ((sNdsGradedQuadTextures[i].name != 0u) &&
            (sNdsGradedQuadTextures[i].frame == this_frame))
        {
            live++;
        }
    }
    if (live > gNdsGradedQuadLiveHighWater)
    {
        gNdsGradedQuadLiveHighWater = live;
    }
}

/* For the records (nds_list_record.exec.inc): the row that holds `name`, all
 * bits set for none; whether its texels and palette are still the ones they
 * were; its use by a kept list. */
static u32 ndsGradedQuadRow(u32 name, u32 *serial)
{
    u32 i;

    for (i = 0u; i < NDS_GRADED_QUAD_TEXTURES; i++)
    {
        if ((name != 0u) && (sNdsGradedQuadTextures[i].name == name))
        {
            *serial = sNdsGradedQuadTextures[i].serial;
            return i;
        }
    }
    *serial = 0u;
    return 0xffffffffu;
}

static u32 ndsGradedQuadStands(u32 row, u32 name, u32 serial)
{
    return ((row < NDS_GRADED_QUAD_TEXTURES) &&
            (sNdsGradedQuadTextures[row].name == name) &&
            (sNdsGradedQuadTextures[row].serial == serial) &&
            (sNdsGradedQuadTextures[row].generation ==
             gNdsRendererSceneTextureVramResetCount + 1u)) ? TRUE : FALSE;
}

static void ndsGradedQuadUse(u32 row)
{
    ndsGradedQuadNoteBind(&sNdsGradedQuadTextures[row]);
}

static s32 ndsRendererNativeBindGraded(NDSGradedQuadFill *fill, u32 prim, u32 env)
{
    const u8 *image = fill->image;
    u32 width = fill->width;
    u32 height = fill->height;
    u32 generation = gNdsRendererSceneTextureVramResetCount + 1u;
    u32 i;
    u32 slot = NDS_GRADED_QUAD_TEXTURES;

    if ((image == NULL) || (width == 0u) || (((width * height) & 3u) != 0u) ||
        (width * height > sizeof(sNdsRendererHardwareTextureScratch)))
    {
        return FALSE;
    }
    for (i = 0u; i < NDS_GRADED_QUAD_TEXTURES; i++)
    {
        NDSGradedQuadTexture *entry = &sNdsGradedQuadTextures[i];

        if (entry->generation != generation)
        {
            entry->image = NULL; /* the name died with the scene reset */
            entry->name = 0u;
        }
        if ((entry->image == image) && (entry->name != 0u))
        {
            if ((entry->tlut != fill->tlut) ||
                (entry->width != (u16)width) ||
                (entry->height != (u16)height) ||
                (entry->flips != fill->flips) ||
                (entry->lane != (u8)fill->lane))
            {
                /* Same pointer, different content. Build a second entry rather
                 * than binding texels that were decoded for another tile
                 * window, another palette or the other byte lane. */
                NDS_DIAG(gNdsGradedQuadIdentityMisses++);
                continue;
            }
            ndsRendererHardwareEndBatch();
            ndsRendererHardwareBindTextureState((int)entry->name);
            sNdsRendererHardwareBoundTextureName = entry->name;
            sNdsRendererHardwareActiveTextureEntry = NULL;
            ndsGradedQuadNoteBind(entry);
            /* CI4 entries reach here with prim and env pinned at zero by the
             * caller, so this branch is IA8-only by construction and the ramp
             * can never overwrite a TLUT palette. */
            if ((entry->prim != prim) || (entry->env != env))
            {
                ndsGradedQuadRamp(prim, env);
                glColorTableEXT(GL_TEXTURE_2D, 0, 32, 0, 0, sNdsGradedQuadPalette);
                entry->prim = prim;
                entry->env = env;
                entry->serial = ++sNdsGradedQuadSerial;
                NDS_DIAG(gNdsGradedQuadPaletteUpdates++);
            }
            return TRUE;
        }
        if ((slot == NDS_GRADED_QUAD_TEXTURES) && (entry->name == 0u))
        {
            slot = i;
        }
    }
    if (slot == NDS_GRADED_QUAD_TEXTURES)
    {
        /* A FULL TABLE, AND NOTHING EVER GAVE A SLOT BACK.
         *
         * Until now a slot was freed only when `generation` changed, i.e. at a
         * whole-scene texture reset. But several owners pass a LIVE
         * `material->current_image` -- the Thunder Jolt family and Ness's PK
         * tail among them -- so their image pointer changes WITHIN a scene.
         * The old entry then matched nothing (its `image` is stale) and could
         * never be chosen as a free slot (its `name` is non-zero), so its VRAM
         * leaked and the table filled permanently. From that point every
         * graded request in the match returned FALSE and the owner fell to the
         * 1-bit-alpha path the helper exists to avoid, or was not drawn at all.
         *
         * Take the least-recently-bound resident slot instead -- never one
         * bound this frame, because the rasteriser has not read its texels yet.
         * The old name is NOT zeroed below, so PrepareIFCommonA3I5Atlas
         * releases it and the VRAM actually comes back.
         *
         * The original note here claimed "nothing that works today can be made
         * worse, because this branch previously always failed". That reasoning
         * is wrong and is worth leaving in place as a warning: the branch also
         * RELEASES a shared resource, and the release path inside
         * PrepareIFCommonAtlas can call ndsRendererHardwareEvictTexture(NULL)
         * on an upload failure, which takes entries out of the GENERIC texture
         * cache that unrelated draws depend on. A change that only ever runs
         * on a previously failing path can still be felt by every other
         * consumer of what it frees. */
        u32 oldest_frame = 0u;
        u32 this_frame = sNdsRendererHardwareFrameSerial + 1u;

        for (i = 0u; i < NDS_GRADED_QUAD_TEXTURES; i++)
        {
            NDSGradedQuadTexture *entry = &sNdsGradedQuadTextures[i];
            u32 age;

            if ((entry->name == 0u) || (entry->frame == this_frame))
            {
                continue;
            }
            age = this_frame - entry->frame;
            if (age >= oldest_frame)
            {
                oldest_frame = age;
                slot = i;
            }
        }
        if (slot == NDS_GRADED_QUAD_TEXTURES)
        {
            NDS_DIAG(gNdsGradedQuadTextureFails++);
            return FALSE;
        }
        sNdsGradedQuadTextures[slot].image = NULL;
        NDS_DIAG(gNdsGradedQuadTextureRecycles++);
    }
    if (fill->tlut != NULL) ndsGradedQuadTlutPalette(fill);
    else ndsGradedQuadRamp(prim, env);
    if (ndsRendererHardwarePrepareIFCommonA3I5Atlas(
            width, height, sNdsGradedQuadPalette,
            (fill->tlut != NULL) ? ndsGradedQuadCi4Fill : ndsGradedQuadIa8Fill,
            fill, &sNdsGradedQuadTextures[slot].name) == FALSE)
    {
        sNdsGradedQuadTextures[slot].name = 0u;
        NDS_DIAG(gNdsGradedQuadTextureFails++);
        return FALSE;
    }
    if (fill->flips != 0u)
    {
        glTexParameter(GL_TEXTURE_2D,
                       (int)((u32)glGetTexParameter() | fill->flips));
        ndsRendererHardwareInvalidateGXState(
            NDS_RENDERER_GX_STATE_TEXTURE_PARAMS);
    }
    sNdsRendererHardwareBoundTextureName = sNdsGradedQuadTextures[slot].name;
    sNdsRendererHardwareActiveTextureEntry = NULL;
    sNdsGradedQuadTextures[slot].image = image;
    sNdsGradedQuadTextures[slot].tlut = fill->tlut;
    sNdsGradedQuadTextures[slot].generation = generation;
    sNdsGradedQuadTextures[slot].prim = prim;
    sNdsGradedQuadTextures[slot].env = env;
    sNdsGradedQuadTextures[slot].serial = ++sNdsGradedQuadSerial;
    sNdsGradedQuadTextures[slot].width = (u16)width;
    sNdsGradedQuadTextures[slot].height = (u16)height;
    sNdsGradedQuadTextures[slot].lane = (u8)fill->lane;
    sNdsGradedQuadTextures[slot].flips = fill->flips;
    ndsGradedQuadNoteBind(&sNdsGradedQuadTextures[slot]);
    NDS_DIAG(gNdsGradedQuadTextureBuilds++);
    return TRUE;
}

/* Match the live guard renderer's max(150, half live radius) camera bias.
 * View-space eye is the origin; only translation changes, never source pose,
 * material animation or lifetime. Use the existing DS integer math units.
 * Shared: Sing's rings were the first user, Samus's Charge Shot the second.
 *
 * A billboard's matrix is the composed one, in the picture's own coordinates,
 * its last element the distance: the way to the eye changes only the depth
 * there. Until 2026-12-25 x and y shrank with it, and rings and ball stood off
 * towards the middle of the screen, up to nine pixels at its edge. */
static void ndsRendererNativeQuadGuardDepth(
    NDSRendererMatrix20p12 *view, s32 radius)
{
    s32 position[3];
    u64 distance_squared = 0u;
    u32 scale = 0u, distance, bias, axis, i;

    /* A record holds no matrix, but it can do the same to its draw's. */
    sNdsListRecording.guard = (u32)radius;
    for (i = 0u; i < 3u; i++)
    {
        position[i] = view->m[3][i] >> 12;
        distance_squared += (u64)((s64)position[i] * position[i]);
    }
    distance = ndsHwMathSqrt64(distance_squared);
    if (distance <= 1u) return;
    for (axis = 0u; axis < 2u; axis++)
    {
        u64 length_squared = 0u;
        u32 length;
        for (i = 0u; i < 3u; i++)
            length_squared += (u64)((s64)view->m[axis][i] * view->m[axis][i]);
        length = ndsHwMathSqrt64(length_squared);
        if (length > scale) scale = length;
    }
    bias = (u32)(((u64)scale * (u32)radius) >> 13);
    if (bias < 150u) bias = 150u;
    for (i = (view->m[3][3] != (1 << 12)) ? 2u : 0u; i < 3u; i++)
        view->m[3][i] -= (s32)ndsHwMathDiv64(
            (s64)position[i] * bias * 4096, (s32)distance);
}

/* Texture memo for the quads that bind through the generic cache (P2-2p8,
 * 2026-09-29): Charge Shot, Samus's bomb, the Pokemon, Sing, the egg quads.
 * Their texture state is generated and fixed, yet every draw ran the full
 * resolver (~3.6K ticks a Charge Shot). Same memo as the native items'
 * (ndsRendererHardwareBindTextureOwnerMemo: keyed on every live input,
 * revalidated against the cache entry, a hit replays the resolver's hit
 * tail), direct-mapped by the owner's static index table, which names the
 * call site; a collision only refills. */
#define NDS_NATIVE_QUAD_TEXMEMO_COUNT 16u
static NDSRendererOwnerTextureMemo
    sNdsNativeQuadTexMemo[NDS_NATIVE_QUAD_TEXMEMO_COUNT];

/* `image` non-NULL selects the graded copy -- IA8, or CI4 when `tlut` names its
 * fixed palette; the generic cache stays the fallback so a full table degrades,
 * never fails. */
static s32 __attribute__((noinline, noclone)) ndsRendererNativeTexturedQuadGraded(
    const NDSRendererInputVertex vertices[4], const u16 indices[6],
    const u8 *image, const u8 *tlut, const NDSRendererConfig *config,
    NDSRendererStats *stats, NDSRendererTraversalState *state,
    u32 resident_texture)
{
    const NDSRendererTileState *tile;
    u32 color_words[4], tex_words[4], xy_words[4];
    s32 z_words[4];
    u32 material_color, use_material, use_vertex, alpha, i;
    u32 graded = FALSE;
    /* The ramp of an IA8 texture is the combiner's mix of PRIM and ENV, where
     * it has one. Thunder Shock's bolt has TEXEL0 * SHADE and neither colour:
     * until 2026-12-25 its ramp went from black to black. */
    const u32 mixed = ((tlut == NULL) &&
        (ndsRendererHardwarePrimEnvTexel0BlendMode(stats) !=
         NDS_RENDERER_PRIM_ENV_BLEND_NONE)) ? TRUE : FALSE;
    s32 texture_offset;

    sNdsListRecording.calls++;
    NDS_FIGHTER_PACKET_DMA_WAIT();
    ndsRendererHardwareEndBatch();
    tile = &stats->texture_tiles[ndsRendererActiveTextureTile(stats)];
    if (resident_texture != 0u)
    {
        ndsRendererHardwareBindTextureName(stats, resident_texture);
    }
    else if (image != NULL)
    {
        NDSGradedQuadFill fill;

        fill.image = image;
        fill.tlut = tlut;
        fill.width = ndsGradedQuadExtent(tile->masks, tile->width);
        fill.height = ndsGradedQuadExtent(tile->maskt, tile->height);
        fill.flips = ndsRendererHardwareTextureParams(stats, tile, fill.width,
                                                      fill.height) &
            (GL_TEXTURE_WRAP_S | GL_TEXTURE_WRAP_T |
             GL_TEXTURE_FLIP_S | GL_TEXTURE_FLIP_T);
        fill.lane = (config->texture_data_layout ==
                     NDS_RENDERER_TEXTURE_DATA_O2R_WORD_SWAPPED) ? 3u : 0u;
        graded = (u32)ndsRendererNativeBindGraded(&fill,
            (tlut != NULL) ? 0u : (mixed != FALSE) ?
                (stats->prim_color & 0xffffff00u) : 0xffffff00u,
            (mixed != FALSE) ? (stats->env_color & 0xffffff00u) : 0u);
    }
    if ((resident_texture == 0u) && (graded == FALSE) &&
        (ndsRendererHardwareBindTextureOwnerMemo(
             &sNdsNativeQuadTexMemo[((u32)(uintptr_t)indices >> 2) &
                                    (NDS_NATIVE_QUAD_TEXMEMO_COUNT - 1u)],
             (u32)(uintptr_t)indices, stats, config, state) == FALSE)) return -1;
    alpha = ndsRendererHardwareAlpha(stats, &vertices[0]);
    sNdsListRecording.faded |= (alpha == 0u) ? 1u : 0u;
    if (alpha == 0u) return 0;
    material_color = ndsRendererHardwareColorSource(stats);
    use_material = ndsRendererHardwareUseMaterialColor(stats);
    use_vertex = ndsRendererHardwareUseVertexColor(stats);
    tile = &stats->texture_tiles[ndsRendererActiveTextureTile(stats)];
    texture_offset = ndsRendererHardwareTextureFilterOffset(stats);
    for (i = 0u; i < 4u; i++)
    {
        const NDSRendererInputVertex *v = &vertices[i];
        const v16 x = ndsRendererHardwareVertexCoord(v->x, TRUE);
        const v16 y = ndsRendererHardwareVertexCoord(v->y, TRUE);

        /* A mixed ramp already holds the combiner colour; the others are still
         * TEXEL0 * SHADE. */
        color_words[i] = ((graded != FALSE) && (mixed != FALSE)) ? 0x7fffu :
            (u32)ndsRendererHardwarePackedVertexColor(stats, v, material_color,
                use_material, use_vertex, 0u, FALSE, 0u);
        tex_words[i] = TEXTURE_PACK(
            ndsRendererHardwareTexCoord(v->s, stats->texture_scale_s, tile->uls, texture_offset),
            ndsRendererHardwareTexCoord(v->t, stats->texture_scale_t, tile->ult, texture_offset));
        xy_words[i] = (u32)((y << 16) | (x & 0xFFFF));
        z_words[i] = ndsRendererHardwareVertexCoord(v->z, TRUE);
    }
    ndsRendererNativeTriangles(indices, 2u, color_words, tex_words, xy_words, z_words,
                               ndsRendererHardwarePolyFmt(stats, (u32)alpha), 0u,
                               config, stats);
    if ((stats->geometry_mode & NDS_RENDERER_GEOM_ZBUFFER) != 0u)
        stats->hardware_zbuffer_triangle_count += 2u;
    ndsRendererHardwareEndBatch();
    return (s32)alpha;
}
static s32 ndsRendererNativeTexturedQuad(
    const NDSRendererInputVertex vertices[4], const u16 indices[6],
    const NDSRendererConfig *config, NDSRendererStats *stats,
    NDSRendererTraversalState *state)
{
    return ndsRendererNativeTexturedQuadGraded(vertices, indices, NULL, NULL, config, stats, state, 0u);
}
static s32 __attribute__((unused)) ndsRendererNativeTexturedQuadIa8(
    const NDSRendererInputVertex vertices[4], const u16 indices[6],
    const u8 *ia8_image, const NDSRendererConfig *config,
    NDSRendererStats *stats, NDSRendererTraversalState *state)
{
    return ndsRendererNativeTexturedQuadGraded(vertices, indices, ia8_image, NULL, config, stats, state, 0u);
}
static s32 __attribute__((unused)) ndsRendererNativeTexturedQuadCi4(
    const NDSRendererInputVertex vertices[4], const u16 indices[6],
    const void *ci4_image, const void *tlut, const NDSRendererConfig *config,
    NDSRendererStats *stats, NDSRendererTraversalState *state)
{
    return ndsRendererNativeTexturedQuadGraded(vertices, indices, ci4_image, tlut, config, stats, state, 0u);
}
#endif
