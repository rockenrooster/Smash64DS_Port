/* The kept lists (include/nds/nds_list_record.h). TEXTUAL INCLUDE ONLY, before
 * the emitters that fill them. */
#if NDS_RENDERER_HW_TRIANGLES

#include <nds/nds_list_record.h>

#define NDS_LIST_RECORD_WAYS 128u
#define NDS_LIST_RECORDS 64u
#define NDS_LIST_RECORD_TEXTURES 64u
#define NDS_LIST_RECORD_POOL 1536u      /* words: the platforms of the boards take 1,264 */
#define NDS_LIST_RECORD_ASKED 64u       /* keys that came once, a power of 2 */
#define NDS_LIST_RECORD_NONE 0xffu
#define NDS_LIST_RECORD_FLUSH_FRAMES 120u

/* A record's words are its pieces: the polygon word, how many words of packed
 * GX commands follow, those. The polygon's ID is counted from the record's
 * begin. Two bits that POLYGON_ATTR leaves free: 31, the alpha is the draw's;
 * 30, the piece is translucent and takes a number of its own at each draw
 * (ndsRendererNextPolyId). */
#define NDS_LIST_PIECE_WORDS 2u
#define NDS_LIST_PIECE_FADES 0x80000000u
#define NDS_LIST_PIECE_NUMBER 0x40000000u
#define NDS_LIST_PIECE_FORMAT 0x00ffffffu
/* POLYGON_ATTR's bit for "only where the depth is the same", and here the mark
 * of a flash (nds_native_item_wave1_emit.exec.inc), translucent always. */
#define NDS_POLY_DEPTH_EQUAL (1u << 14)
/* A corner that keeps one coordinate of the last. */
#define NDS_LIST_CMD_VTX_XY 0x25u
#define NDS_LIST_CMD_VTX_XZ 0x26u
#define NDS_LIST_CMD_VTX_YZ 0x27u

/* A picture as it was, by where it is kept: a cache entry, whose generation is
 * a count of every key and release, the upload the PRIM x TEXEL0-alpha
 * combiner has to itself, a graded quad's row. */
#define NDS_LIST_TEXTURE_PRIM 0xffffu
#define NDS_LIST_TEXTURE_GRADED 0x8000u     /* + the row */
typedef struct NDSListTexture
{
    u32 generation;
    u16 slot;
    u16 name;
} NDSListTexture;

static NDSListRecord sNdsListRecords[NDS_LIST_RECORDS];
static NDSListTexture sNdsListTextures[NDS_LIST_RECORD_TEXTURES];
static u32 sNdsListWords[NDS_LIST_RECORD_POOL];
static u8 sNdsListRecordOf[NDS_LIST_RECORD_WAYS];
static u32 sNdsListRecordAsked[NDS_LIST_RECORD_ASKED];
static u32 sNdsListRecordsUsed, sNdsListTexturesUsed, sNdsListWordsUsed;
static u32 sNdsListRecordsHeap;         /* the battle they are of */
static u32 sNdsListRecordsFlushSerial;
static u32 sNdsListRecordsFull;         /* the frame that found no room, + 1 */
/* The list an owner is drawing now. */
static struct
{
    u32 key[2];
    u32 words, textures;        /* behind the used ones */
    u32 *packed;                /* the command word being filled ... */
    u32 lane;                   /* ... and its next byte, 4: full */
    u32 triangle_count;
    u32 alpha_test;
    u32 guard;                  /* the radius ndsRendererNativeQuadGuardDepth had */
    u32 combines;               /* before it: where its polygon IDs begin */
    u32 fades;                  /* the key leaves PRIM's alpha out ... */
    u32 faded;                  /* ... and it was 0: nothing was sent */
    u32 calls;                  /* of an emitter, alpha 0 ones as well */
    u32 open;
    u32 failed;                 /* something no record can hold */
} sNdsListRecording;
#if NDS_TICK_HUD
volatile u32 gNdsListRecordDraws;
volatile u32 gNdsListRecordMakes;
volatile u32 gNdsListRecordFlushes;
volatile u32 gNdsListRecordFails;
volatile u32 gNdsListRecordWordsHighWater;
#endif

NDS_RENDERER_COLD static void ndsRendererListRecordsFlush(void)
{
    memset(sNdsListRecordOf, NDS_LIST_RECORD_NONE, sizeof(sNdsListRecordOf));
    sNdsListRecordsUsed = 0u;
    sNdsListTexturesUsed = 0u;
    sNdsListWordsUsed = 0u;
    sNdsListRecordsFull = 0u;
    sNdsListRecordsHeap = gNdsTaskmanHeapGeneration + 1u;
    sNdsListRecordsFlushSerial = sNdsRendererHardwareFrameSerial;
#if NDS_TICK_HUD
    gNdsListRecordFlushes++;
#endif
}

/* The key's way in the table, or the empty one where it would go. */
static inline u32 ndsRendererListRecordWay(const u32 key[2])
{
    u32 way = key[0] >> 25;

    _Static_assert(NDS_LIST_RECORD_WAYS == (1u << (32u - 25u)), "the key's top bits");
    while (sNdsListRecordOf[way] != NDS_LIST_RECORD_NONE)
    {
        const NDSListRecord *const record = &sNdsListRecords[sNdsListRecordOf[way]];

        if ((record->key[0] == key[0]) && (record->key[1] == key[1]))
        {
            break;
        }
        way = (way + 1u) & (NDS_LIST_RECORD_WAYS - 1u);
    }
    return way;
}

/* nds_native_textured_quad.exec.inc */
static u32 ndsGradedQuadRow(u32 name, u32 *serial);
static u32 ndsGradedQuadStands(u32 row, u32 name, u32 serial);
static void ndsGradedQuadUse(u32 row);
static void ndsRendererNativeQuadGuardDepth(NDSRendererMatrix20p12 *view, s32 radius);

static inline u32 ndsListTextureStands(const NDSListTexture *texture)
{
    const u32 slot = texture->slot;

    if (slot < NDS_RENDERER_HW_TEXTURE_CACHE_COUNT)
    {
        const NDSRendererHardwareTextureCacheEntry *const entry =
            &sNdsRendererHardwareTextureCache[slot];

        return ((entry->ready != FALSE) && ((u32)entry->name == texture->name) &&
                (entry->key_generation == texture->generation)) ? TRUE : FALSE;
    }
    if (slot == NDS_LIST_TEXTURE_PRIM)
    {
        return (((texture->generation == sNdsRendererPrimRgbTexel0AlphaGen) &&
                 (texture->name == sNdsRendererHardwarePrimRgbTexel0AlphaName)) ||
                ((texture->generation == sNdsRendererPrimRgbTexel0AlphaParked.gen) &&
                 (texture->name == sNdsRendererPrimRgbTexel0AlphaParked.name))) ?
            TRUE : FALSE;
    }
    return ndsGradedQuadStands(slot - NDS_LIST_TEXTURE_GRADED, texture->name,
                               texture->generation);
}

const NDSListRecord *ndsRendererListRecordFind(const u32 key[2])
{
    const NDSListRecord *record;
    const NDSListTexture *texture;
    u32 of;
    u32 i;

    if ((sNdsListRecordsFull != 0u) &&
        (sNdsListRecordsFull != sNdsRendererHardwareFrameSerial + 1u) &&
        (sNdsRendererHardwareFrameSerial - sNdsListRecordsFlushSerial >=
         NDS_LIST_RECORD_FLUSH_FRAMES))
    {
        /* The lists in use come back, those of the gone items do not. */
        ndsRendererListRecordsFlush();
    }
    if (sNdsListRecordsHeap != gNdsTaskmanHeapGeneration + 1u)
    {
        return NULL;
    }
    of = sNdsListRecordOf[ndsRendererListRecordWay(key)];
    if (of == NDS_LIST_RECORD_NONE)
    {
        return NULL;
    }
    record = &sNdsListRecords[of];
    texture = &sNdsListTextures[record->first_texture];
    for (i = record->texture_count; i != 0u; i--, texture++)
    {
        if (ndsListTextureStands(texture) == FALSE)
        {
            return NULL;        /* evicted: its owner brings it back */
        }
    }
    return record;
}

/* Whether the key came before; it is noted if not, in one of four places, with
 * the frame in its low byte: in the one noted longest ago. (The last of the four
 * had each key of a cluster push out the one before it: ten of the sixteen colours
 * a bomb of Link's flashes through never came to a list, 45K ticks each time.) A
 * place taken in this frame or the last is not given up: lists that share theirs
 * would go on pushing each other out. They come through four at a time. */
static u32 ndsListAskedBefore(u32 key)
{
    const u32 now = sNdsRendererHardwareFrameSerial & 0xffu;
    u32 *old = NULL;
    u32 oldest = 1u;
    u32 i;

    for (i = 0u; i < 4u; i++)
    {
        u32 *const asked = &sNdsListRecordAsked[
            ((key >> 16) + i) & (NDS_LIST_RECORD_ASKED - 1u)];
        const u32 age = (now - *asked) & 0xffu;

        if (((*asked ^ key) >> 8) == 0u)
        {
            return TRUE;
        }
        if (age > oldest)
        {
            oldest = age;
            old = asked;
        }
    }
    if (old != NULL)
    {
        *old = (key & ~0xffu) | now;
    }
    return FALSE;
}

/* The owner draws the key's list now. Only a key that came before is recorded. */
u32 ndsRendererListRecordOpen(const u32 key[2], u32 fades, u32 combines)
{
    sNdsListRecording.open = FALSE;
    if (sNdsListRecordsHeap != gNdsTaskmanHeapGeneration + 1u)
    {
        ndsRendererListRecordsFlush();
    }
    if (ndsListAskedBefore(key[1]) == FALSE)
    {
        return FALSE;
    }
    if ((sNdsListRecordsFull != 0u) || (sNdsListRecordsUsed >= NDS_LIST_RECORDS))
    {
        sNdsListRecordsFull = sNdsRendererHardwareFrameSerial + 1u;
        return FALSE;
    }
    memset(&sNdsListRecording, 0, sizeof(sNdsListRecording));
    sNdsListRecording.key[0] = key[0];
    sNdsListRecording.key[1] = key[1];
    sNdsListRecording.lane = 4u;
    sNdsListRecording.alpha_test = NDS_ENTRY_PARTS_NO_ALPHA_TEST;
    sNdsListRecording.fades = fades;
    sNdsListRecording.combines = combines;
    sNdsListRecording.open = TRUE;
    return TRUE;
}

/* `drew` FALSE: the owner declined, another draws the list. */
NDSListRecord *ndsRendererListRecordClose(u32 drew, u32 combines, u32 *never)
{
    NDSListRecord *record;
    u32 way;

    *never = FALSE;
    if (sNdsListRecording.open == FALSE)
    {
        return NULL;
    }
    sNdsListRecording.open = FALSE;
    if ((sNdsListRecording.fades != FALSE) && (sNdsListRecording.faded != FALSE))
    {
        return NULL;            /* once it can be seen */
    }
    if ((drew == FALSE) || (sNdsListRecording.failed != FALSE) ||
        (sNdsListRecording.calls == 0u))
    {
        /* Without one call the owner culled the list, or draws past the
         * emitter: a record would show nothing for good. */
#if NDS_TICK_HUD
        gNdsListRecordFails++;
#endif
        *never = ((drew != FALSE) && (sNdsListRecordsFull == 0u)) ? TRUE : FALSE;
        return NULL;
    }
    /* A key that has a record comes here when its image was evicted: the new
     * one takes the way, the old words stay as they are. */
    way = ndsRendererListRecordWay(sNdsListRecording.key);
    record = &sNdsListRecords[sNdsListRecordsUsed];
    record->key[0] = sNdsListRecording.key[0];
    record->key[1] = sNdsListRecording.key[1];
    record->state = 0u;
    record->first_word = (u16)sNdsListWordsUsed;
    record->word_count = (u16)sNdsListRecording.words;
    record->first_texture = (u8)sNdsListTexturesUsed;
    record->texture_count = (u8)sNdsListRecording.textures;
    record->triangle_count = (u8)sNdsListRecording.triangle_count;
    record->alpha_test = (u8)sNdsListRecording.alpha_test;
    record->guard = (u16)sNdsListRecording.guard;
    record->combines = (u8)(combines - sNdsListRecording.combines);
    sNdsListRecordOf[way] = (u8)sNdsListRecordsUsed++;
    sNdsListTexturesUsed += sNdsListRecording.textures;
    sNdsListWordsUsed += sNdsListRecording.words;
#if NDS_TICK_HUD
    gNdsListRecordMakes++;
    if (sNdsListWordsUsed > gNdsListRecordWordsHighWater)
    {
        gNdsListRecordWordsHighWater = sNdsListWordsUsed;
    }
#endif
    return record;
}

/* One command of the open list; its parameters follow it (ndsListParameter). */
static inline void ndsListCommand(u32 command)
{
    if (sNdsListRecording.lane == 4u)
    {
        sNdsListRecording.packed =
            &sNdsListWords[sNdsListWordsUsed + sNdsListRecording.words++];
        *sNdsListRecording.packed = 0u;
        sNdsListRecording.lane = 0u;
    }
    *sNdsListRecording.packed |= command << (8u * sNdsListRecording.lane++);
}

static inline void ndsListParameter(u32 parameter)
{
    sNdsListWords[sNdsListWordsUsed + sNdsListRecording.words++] = parameter;
}

/* The bound picture; FALSE for one a record could not prove later. */
static u32 ndsListTextureBound(NDSListTexture *texture)
{
    const NDSRendererHardwareTextureCacheEntry *const entry =
        sNdsRendererHardwareActiveTextureEntry;
    const u32 name = sNdsRendererHardwareBoundTextureName;

    texture->name = (u16)name;
    if (entry != NULL)
    {
        texture->generation = entry->key_generation;
        texture->slot = (u16)(entry - sNdsRendererHardwareTextureCache);
    }
    else if ((name != 0u) && (name == sNdsRendererHardwarePrimRgbTexel0AlphaName))
    {
        texture->generation = sNdsRendererPrimRgbTexel0AlphaGen;
        texture->slot = NDS_LIST_TEXTURE_PRIM;
    }
    else
    {
        texture->slot = (u16)(NDS_LIST_TEXTURE_GRADED +
                              ndsGradedQuadRow(name, &texture->generation));
    }
    return ((name != 0u) && !NDS_FTR_CARVE_IS_NAME(name) &&
            (ndsListTextureStands(texture) != FALSE)) ? TRUE : FALSE;
}

/* Whether a picture's texels have an alpha of their own, by its TEXIMAGE_PARAM
 * (A3I5 and A5I3). */
static inline u32 ndsRendererTextureIsSoft(u32 format)
{
    const u32 type = (format >> 26) & 7u;

    return ((type == (u32)GL_RGB32_A3) || (type == (u32)GL_RGB8_A5)) ? TRUE : FALSE;
}

/* Whether the polygon's alpha is the PRIM colour's, whatever that is. */
static u32 ndsListAlphaIsPrim(NDSRendererStats *stats)
{
    const u32 prim = stats->prim_color;
    u32 thin;
    u32 thick;

    stats->prim_color = (prim & ~0xffu) | (8u << 3);
    thin = ndsRendererHardwareAlpha(stats, NULL);
    stats->prim_color = (prim & ~0xffu) | (25u << 3);
    thick = ndsRendererHardwareAlpha(stats, NULL);
    stats->prim_color = prim;
    return ((thin == 8u) && (thick == 25u)) ? TRUE : FALSE;
}

/* One emit into the open list. `colors`, `tex`, `xy` and `z` are its vertices'
 * words. A vertex that shares a coordinate with the one before it needs one
 * parameter instead of two. */
static void ndsRendererListRecordEmit(
    const u16 *indices, u32 corner_count, u32 triangle_count, u32 textured,
    u32 poly_fmt, const u32 *colors, const u32 *tex, const u32 *xy, const s32 *z,
    NDSRendererStats *stats)
{
    u32 format = 0u;
    u32 palette = 0u;
    u32 color = 0u;
    u32 last_xy = 0u;
    u32 last_z = 0u;
    u32 first;
    u32 corner;

    /* At most one word a corner's commands and four parameters. */
    if ((sNdsListWordsUsed + sNdsListRecording.words + 8u + (corner_count * 5u) >
         NDS_LIST_RECORD_POOL) ||
        (sNdsListTexturesUsed + sNdsListRecording.textures >=
         NDS_LIST_RECORD_TEXTURES))
    {
        sNdsListRecordsFull = sNdsRendererHardwareFrameSerial + 1u;
        sNdsListRecording.failed = TRUE;
        return;
    }
    if ((sNdsListRecording.triangle_count + triangle_count > 0xffu) ||
        (ndsRendererHardwareFogStateKey(stats) != 0u))
    {
        sNdsListRecording.failed = TRUE;
        return;
    }
    if (textured != 0u)
    {
        const gl_texture_data *image;
        NDSListTexture *const texture =
            &sNdsListTextures[sNdsListTexturesUsed + sNdsListRecording.textures];

        if (ndsListTextureBound(texture) == FALSE)
        {
            sNdsListRecording.failed = TRUE;
            return;
        }
        sNdsListRecording.textures++;
        image = (const gl_texture_data *)glGlobalData.texturePtrs.data[texture->name];
        format = image->texFormat;
        palette = ndsRendererEntryPartPalette(image);
    }
    poly_fmt = (poly_fmt & NDS_LIST_PIECE_FORMAT) |
        ((poly_fmt - (sNdsListRecording.combines << 24)) &
         POLY_ID(NDS_RENDERER_POLY_ID_MASK));
    if (((poly_fmt & NDS_POLY_DEPTH_EQUAL) != 0u) ||
        ((textured != 0u) && (ndsRendererTextureIsSoft(format) != FALSE)))
    {
        poly_fmt |= NDS_LIST_PIECE_NUMBER;
    }
    if ((sNdsListRecording.fades != FALSE) &&
        ((poly_fmt & NDS_POLY_DEPTH_EQUAL) == 0u) &&
        (ndsListAlphaIsPrim(stats) != FALSE))
    {
        poly_fmt = (poly_fmt & ~(u32)POLY_ALPHA(31)) | NDS_LIST_PIECE_FADES;
    }
    ndsListParameter(poly_fmt);
    ndsListParameter(0u);
    first = sNdsListRecording.words;
    sNdsListRecording.lane = 4u;
    ndsListCommand(NDS_GX_CMD_TEXIMAGE);
    ndsListParameter(format);
    ndsListCommand(NDS_GX_CMD_PLTT);
    ndsListParameter(palette);
    ndsListCommand(NDS_GX_CMD_BEGIN);
    ndsListParameter(GL_TRIANGLES);
    for (corner = 0u; corner < corner_count; corner++)
    {
        const u32 k = indices[corner];
        const u32 zz = (u32)z[k] & 0xffffu;
        const u32 differ = xy[k] ^ last_xy;

        if ((corner == 0u) || (colors[k] != color))
        {
            color = colors[k];
            ndsListCommand(NDS_GX_CMD_COLOR);
            ndsListParameter(color);
        }
        if (textured != 0u)
        {
            ndsListCommand(NDS_GX_CMD_TEXCOORD);
            ndsListParameter(tex[k]);
        }
        if ((corner != 0u) && (zz == last_z))
        {
            ndsListCommand(NDS_LIST_CMD_VTX_XY);
            ndsListParameter(xy[k]);
        }
        else if ((corner != 0u) && ((differ & 0xffff0000u) == 0u))
        {
            ndsListCommand(NDS_LIST_CMD_VTX_XZ);
            ndsListParameter((xy[k] & 0xffffu) | (zz << 16));
        }
        else if ((corner != 0u) && ((differ & 0xffffu) == 0u))
        {
            ndsListCommand(NDS_LIST_CMD_VTX_YZ);
            ndsListParameter((xy[k] >> 16) | (zz << 16));
        }
        else
        {
            ndsListCommand(NDS_GX_CMD_VTX16);
            ndsListParameter(xy[k]);
            ndsListParameter(zz);
        }
        last_xy = xy[k];
        last_z = zz;
    }
    sNdsListWords[sNdsListWordsUsed + first - 1u] = sNdsListRecording.words - first;
    sNdsListRecording.alpha_test =
        ((stats->othermode_l & NDS_RENDERER_ALPHA_COMPARE_MASK) ==
         NDS_RENDERER_ALPHA_COMPARE_THRESHOLD) ?
            ((stats->blend_color & 0xffu) >> 4) : NDS_ENTRY_PARTS_NO_ALPHA_TEST;
    sNdsListRecording.triangle_count += triangle_count;
}

/* A record's list under the draw's matrices. */
void __attribute__((target("arm")))
ndsRendererListRecordDraw(const NDSListRecord *record,
                          const struct NDSEntryPartDraw *draw, u32 alpha)
{
    const u32 *word = &sNdsListWords[record->first_word];
    const NDSListTexture *texture = &sNdsListTextures[record->first_texture];
    const NDSRendererMatrix20p12 *modelview = draw->modelview;
    NDSRendererMatrix20p12 front;
    u32 left = record->word_count;
    u32 i;

    if (left == 0u)
    {
        return;
    }
    for (i = record->texture_count; i != 0u; i--, texture++)
    {
        const u32 slot = texture->slot;

        if (slot < NDS_RENDERER_HW_TEXTURE_CACHE_COUNT)
        {
            sNdsRendererHardwareTextureCache[slot].last_used_frame =
                sNdsRendererHardwareFrameSerial + 1u;
        }
        else if (slot != NDS_LIST_TEXTURE_PRIM)
        {
            ndsGradedQuadUse(slot - NDS_LIST_TEXTURE_GRADED);
        }
    }
    if (record->guard != 0u)
    {
        front = *modelview;
        ndsRendererNativeQuadGuardDepth(&front, (s32)record->guard);
        modelview = &front;
    }
    ndsRendererEntryPartLoadProjection(draw);
    ndsRendererHardwareFighterSetMatrixMode(GL_MODELVIEW);
    ndsRendererHardwareFighterLoadModelviewWorldScaled(modelview);
    do
    {
        u32 poly_fmt = word[0];
        u32 count = word[1];

        word += NDS_LIST_PIECE_WORDS;
        left -= NDS_LIST_PIECE_WORDS + count;
        if ((poly_fmt & NDS_LIST_PIECE_FADES) != 0u)
        {
            /* Alpha 0 is a wire frame on the DS: it draws nothing. */
            if (alpha == 0u)
            {
                word += count;
                continue;
            }
            poly_fmt |= POLY_ALPHA(alpha);
        }
        GFX_POLY_FORMAT = (poly_fmt & NDS_LIST_PIECE_FORMAT) |
            (((poly_fmt & NDS_LIST_PIECE_NUMBER) != 0u) ?
                 POLY_ID(ndsRendererNextPolyId()) :
                 ((poly_fmt + (draw->combines << 24)) &
                  POLY_ID(NDS_RENDERER_POLY_ID_MASK)));
        /* Copied, not named: a piece is short, and every name is a transfer
         * of the frame's chain. */
        ndsGxsCopy(word, count);
        word += count;
    } while (left != 0u);
    sNdsEntryPartsAlphaTest = record->alpha_test;
#if NDS_TICK_HUD
    gNdsListRecordDraws++;
#endif
}

#endif
