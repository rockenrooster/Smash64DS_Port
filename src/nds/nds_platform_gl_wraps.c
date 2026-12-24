/* The libnds texture-upload wraps of nds_platform.c's translation unit (it
 * includes this file in place, between the scene-transition hold and the 3D
 * viewport): every glTexImage2D / glColorTableEXT / glColorSubTableEXT /
 * glDeleteTextures the game makes ends a held 3D frame first (-Wl,--wrap,
 * mk/toolchain.mk), waits out a DMA0 copy, puts what libnds binds into a
 * recorded frame (glAssignColorTable too), refuses an upload whose VRAM
 * block split libnds's unchecked malloc would fail under the libc floor,
 * keeps P8 V9's texel aliases (ndsPlatformGlTextureAlias: a name that
 * shows a holder's block; a deleted holder hands its block to an alias), and
 * finds the free blocks libnds loses in a full memory (ndsPlatformGlFindFree).
 * Uses the hold state and helpers defined above its include. */

/* Texture writes the next scene makes while a frame with 3D is held would
 * overwrite that frame's texels under it: the link wraps libnds's uploads
 * (-Wl,--wrap, Makefile) to end the hold first. */
int __real_glTexImage2D(int target, int empty1, GL_TEXTURE_TYPE_ENUM type,
                        int sizeX, int sizeY, int empty2, int param,
                        const void *texture);
void __real_glColorTableEXT(int target, int empty1, u16 width, int empty2,
                            int empty3, const u16 *table);
void __real_glColorSubTableEXT(int target, int start, int count, int empty1,
                               int empty2, const u16 *data);
int __real_glDeleteTextures(int n, int *names);
void __real_glAssignColorTable(int target, int name);
static void ndsPlatformGlRecordTexture(void);

/* P8 V9: IDENTICAL TEXELS UPLOADED ONCE. A name made by
 * ndsPlatformGlTextureAlias shows another name's texels: its libnds record
 * takes the holder's VRAM address and size with no block of its own
 * (texIndex 0), so deleting it frees nothing, while its palette and texture
 * parameters stay its own. A holder with aliases has its bit here; before it
 * is deleted (the glDeleteTextures wrap) or re-uploaded into a block of its
 * own (the glTexImage2D wrap), the block passes to one of its aliases. Only
 * textures nothing rewrites in VRAM after their upload may be shared: not the
 * texture cache's refreshed entries, the particle sheets or the carved
 * fighter images. */
#define NDS_GL_ALIAS_NAME_MAX 512u
static u32 sNdsGlAliasHolders[NDS_GL_ALIAS_NAME_MAX / 32u];
volatile u32 gNdsGlAliasMade;
volatile u32 gNdsGlAliasHandOvers;

static gl_texture_data *ndsPlatformGlTextureRecord(int name)
{
    if ((name <= 0) ||
        ((unsigned)name >= glGlobalData.texturePtrs.cur_size))
    {
        return NULL;
    }
    return (gl_texture_data *)glGlobalData.texturePtrs.data[name];
}

void ndsPlatformGlTextureAliasReset(void)
{
    memset(sNdsGlAliasHolders, 0, sizeof(sNdsGlAliasHolders));
}

/* `name`'s block, if aliases show it, to one of them. */
static NDS_COLD void ndsPlatformGlTextureAliasHandOver(int name)
{
    gl_texture_data *holder;
    gl_texture_data *heir = NULL;
    u32 heir_name = 0u;
    u32 others = 0u;
    u32 bit;
    u32 i;

    if ((name <= 0) || ((u32)name >= NDS_GL_ALIAS_NAME_MAX))
    {
        return;
    }
    bit = 1u << ((u32)name & 31u);
    if ((sNdsGlAliasHolders[(u32)name >> 5] & bit) == 0u)
    {
        return;
    }
    sNdsGlAliasHolders[(u32)name >> 5] &= ~bit;
    holder = ndsPlatformGlTextureRecord(name);
    if ((holder == NULL) || (holder->texIndex == 0u))
    {
        return;
    }
    for (i = 1u; i < glGlobalData.texturePtrs.cur_size; i++)
    {
        gl_texture_data *tex =
            (gl_texture_data *)glGlobalData.texturePtrs.data[i];

        if ((tex == NULL) || (tex == holder) || (tex->texIndex != 0u) ||
            (tex->vramAddr != holder->vramAddr))
        {
            continue;
        }
        if (heir == NULL)
        {
            heir = tex;
            heir_name = i;
        }
        else
        {
            others++;
        }
    }
    if (heir == NULL)
    {
        return;
    }
    heir->texIndex = holder->texIndex;
    holder->texIndex = 0u;
    holder->vramAddr = NULL;
    /* Aliases are made only under NDS_GL_ALIAS_NAME_MAX, so the heir always
     * has a bit for the others still showing its block. */
    if (others != 0u)
    {
        sNdsGlAliasHolders[heir_name >> 5] |= 1u << (heir_name & 31u);
    }
    NDS_DIAG(gNdsGlAliasHandOvers++);
}

NDS_COLD s32 ndsPlatformGlTextureAlias(int name, int source, int type,
                                       int size_x, int size_y, int params)
{
    gl_texture_data *tex = ndsPlatformGlTextureRecord(name);
    gl_texture_data *holder = ndsPlatformGlTextureRecord(source);
    u32 holder_name = (u32)source;
    u32 i;

    if ((tex == NULL) || (holder == NULL) || (name == source) ||
        (glGlobalData.activeTexture != name) ||
        ((u32)name >= NDS_GL_ALIAS_NAME_MAX) ||
        (tex->texIndex != 0u) || (holder->vramAddr == NULL) ||
        (type == GL_COMPRESSED) ||
        (((holder->texFormat >> 20) & 7u) != (u32)size_x) ||
        (((holder->texFormat >> 23) & 7u) != (u32)size_y) ||
        (((holder->texFormat >> 26) & 7u) != (u32)type))
    {
        return FALSE;
    }
    if (holder->texIndex == 0u)
    {
        /* `source` is an alias itself: find the name holding the block. */
        const void *block = holder->vramAddr;

        holder = NULL;
        for (i = 1u; i < glGlobalData.texturePtrs.cur_size; i++)
        {
            gl_texture_data *other =
                (gl_texture_data *)glGlobalData.texturePtrs.data[i];

            if ((other != NULL) && (other->texIndex != 0u) &&
                (other->vramAddr == block))
            {
                holder = other;
                holder_name = i;
                break;
            }
        }
    }
    if ((holder == NULL) || (holder_name >= NDS_GL_ALIAS_NAME_MAX))
    {
        return FALSE;
    }
    tex->vramAddr = holder->vramAddr;
    tex->texSize = holder->texSize;
    tex->texIndexExt = 0u;
    tex->texFormat = ((u32)size_x << 20) | ((u32)size_y << 23) |
                     ((u32)type << 26) | (holder->texFormat & 0xffffu);
    ndsGxsHold();
    glTexParameter(GL_TEXTURE_2D, params);
    ndsGxsRelease();
    ndsPlatformGlRecordTexture();
    sNdsGlAliasHolders[holder_name >> 5] |= 1u << (holder_name & 31u);
    NDS_DIAG(gNdsGlAliasMade++);
    return TRUE;
}

/* libnds splits a VRAM block with a malloc it never checks (videoGL.c,
 * vramBlock__allocateBlock), one ~28-byte node per texture and per palette.
 * The campaign walk faulted there in the Giant DK battle (2026-10-02): the
 * palette manager held 303 blocks and libc's top chunk was down to 624 B.
 * An upload refused here is glTexImage2D's 0, the answer the texture cache
 * already takes when VRAM is full: it evicts its oldest texture, whose blocks
 * go back to libc, and retries. The margin keeps libc's other users (stdio
 * buffers, storage calls) clear of the edge. A palette refused leaves the
 * texture's previous palette, not a fault. */
#define NDS_PLATFORM_GL_LIBC_ROOM 4096u
__attribute__((used)) volatile u32 gNdsPlatformGlLibcRefusals;

/* UNDER A PICTURE (owner's DS, 2026-12-23: black lines across the picture in the
 * first seconds of a match). A bank takes writes only while it is no texture
 * memory, and the 3D engine draws on every line but 192 to 213. What it draws with
 * a bank away is black: five lines of the screen while one of the particles' sheets
 * went in, right behind GO one a frame for eight frames, and a piece of one for each
 * palette. (melonDS draws a picture at one go and shows nothing of it.)
 *
 * So once a battle shows pictures, an upload only takes its place -- libnds copies
 * nothing from a NULL source -- and its bytes wait in a ring until the retrace that
 * swaps in the frame they were made for (ndsRendererCommitSealedPalettes, line 192).
 * What it replaces has then left the screen, too.
 *
 * With the ring full of frames that wait, the next retrace takes them all: the game
 * loses the rest of that one's time and the picture nothing. A battle whose heap had
 * no room for the ring uploads as libnds does. */
#define NDS_GL_LATER_COPIES 32u

typedef struct NDSGlLaterCopy
{
    u32 *to;                    /* the bank's place for the CPU */
    const u32 *from;
    u32 bytes;
    u32 end;                    /* `put` behind them */
} NDSGlLaterCopy;

static struct
{
    u8 *ring;
    u32 size;
    u32 at;                     /* where the next ones go */
    u8 *room;                   /* handed out, its upload still to come */
    volatile u32 put;           /* bytes ever taken from the ring, ... */
    volatile u32 taken;         /* ... and given back */
    volatile u32 made;          /* uploads ever, ... */
    volatile u32 done;          /* ... and in their places */
    NDSGlLaterCopy copies[NDS_GL_LATER_COPIES];
} sNdsGlLater;

#if NDS_TICK_HUD
/* Lab: uploads that waited, their bytes, the most at one retrace, retraces the
 * copies ran out of (the engine draws again from line 214), waits for a retrace, and
 * uploads that libnds copied under a picture. */
__attribute__((used)) volatile u32 gNdsGlLaterCount;
__attribute__((used)) volatile u32 gNdsGlLaterBytes;
__attribute__((used)) volatile u32 gNdsGlLaterMostBytes;
__attribute__((used)) volatile u32 gNdsGlLaterOverruns;
__attribute__((used)) volatile u32 gNdsGlLaterLastLine;
__attribute__((used)) volatile u32 gNdsGlLaterWaits;
__attribute__((used)) volatile u32 gNdsGlLaterDirect;
#define NDS_GL_LATER_LAB(statement) (statement)
#else
#define NDS_GL_LATER_LAB(statement) ((void)0)
#endif

/* Whether uploads wait: a battle's, once its cover is off. */
static u32 ndsPlatformGlUnderPicture(void)
{
    return ((sNdsGlLater.ring != NULL) &&
            (ndsPlatformSceneLoading() == FALSE)) ? TRUE : FALSE;
}

/* The ring's next `bytes`, whole lines, in one piece: how many of its last ones are
 * left out for that. ~0u while it is full of what waits. */
static u32 ndsPlatformGlLaterFits(u32 bytes)
{
    const u32 skip = ((sNdsGlLater.at + bytes) > sNdsGlLater.size) ?
        (sNdsGlLater.size - sNdsGlLater.at) : 0u;

    if (sNdsGlLater.made == sNdsGlLater.done)
    {
        /* Nothing waits, so nobody else looks at these. */
        sNdsGlLater.taken = sNdsGlLater.put;
        sNdsGlLater.at = 0u;
        return (bytes <= sNdsGlLater.size) ? 0u : ~0u;
    }
    return (((sNdsGlLater.made - sNdsGlLater.done) < NDS_GL_LATER_COPIES) &&
            ((sNdsGlLater.put + skip + bytes - sNdsGlLater.taken) <=
             sNdsGlLater.size)) ? skip : ~0u;
}

static u8 *ndsPlatformGlLaterTake(u32 bytes)
{
    u8 *taken;
    u32 skip;

    bytes = (bytes + 31u) & ~31u;
    skip = ndsPlatformGlLaterFits(bytes);
    if (skip == ~0u)
    {
        return NULL;
    }
    if ((sNdsGlLater.at + bytes) > sNdsGlLater.size)
    {
        sNdsGlLater.at = 0u;    /* (with nothing to leave out at its very end) */
    }
    taken = sNdsGlLater.ring + sNdsGlLater.at;
    sNdsGlLater.at += bytes;
    sNdsGlLater.put += skip + bytes;
    return taken;
}

u32 ndsPlatformGlLaterHasRoom(u32 bytes)
{
    return ((ndsPlatformGlUnderPicture() == FALSE) ||
            (ndsPlatformGlLaterFits((bytes + 31u) & ~31u) != ~0u)) ?
        TRUE : FALSE;
}

void *ndsPlatformGlLaterRoom(u32 bytes)
{
    sNdsGlLater.room = (ndsPlatformGlUnderPicture() != FALSE) ?
        ndsPlatformGlLaterTake(bytes) : NULL;
    return sNdsGlLater.room;
}

u32 ndsPlatformGlLaterMade(void)
{
    return sNdsGlLater.made;
}

/* A bank's number, A to G, which is its control byte's behind A's. */
static u32 ndsPlatformGlBankOf(uintptr_t place)
{
    if (place < (uintptr_t)VRAM_E)
    {
        return (u32)((place - (uintptr_t)VRAM_A) >> 17);
    }
    return (place < (uintptr_t)VRAM_F) ? 4u :
           ((place < (uintptr_t)VRAM_G) ? 5u : 6u);
}

/* Not by DMA: the present thread does this, maybe in the middle of a draw that is
 * about to start one. */
static void ndsPlatformGlLaterPlace(const NDSGlLaterCopy *copy)
{
    vu8 *const control = &VRAM_A_CR;
    const u32 first = ndsPlatformGlBankOf((uintptr_t)copy->to);
    const u32 last = ndsPlatformGlBankOf((uintptr_t)copy->to + copy->bytes - 1u);
    u8 mapped[7];
    u32 i;

    for (i = first; i <= last; i++)
    {
        mapped[i] = control[i];
        control[i] = VRAM_ENABLE;
    }
    armCopyMem32(copy->to, copy->from, copy->bytes);
    for (i = first; i <= last; i++)
    {
        control[i] = mapped[i];
    }
}

void ndsPlatformGlLaterCommit(u32 made)
{
#if NDS_TICK_HUD
    const u32 before = sNdsGlLater.done;
    u32 bytes = 0u;
#endif

    while ((s32)(made - sNdsGlLater.done) > 0)
    {
        const NDSGlLaterCopy *const copy =
            &sNdsGlLater.copies[sNdsGlLater.done % NDS_GL_LATER_COPIES];

        ndsPlatformGlLaterPlace(copy);
#if NDS_TICK_HUD
        bytes += copy->bytes;
#endif
        sNdsGlLater.taken = copy->end;
        sNdsGlLater.done++;
    }
#if NDS_TICK_HUD
    if (sNdsGlLater.done != before)
    {
        const u32 line = REG_VCOUNT;

        gNdsGlLaterCount += sNdsGlLater.done - before;
        gNdsGlLaterBytes += bytes;
        if (bytes > gNdsGlLaterMostBytes)
        {
            gNdsGlLaterMostBytes = bytes;
        }
        if ((line < 192u) || (line > 213u))
        {
            gNdsGlLaterOverruns++;
        }
        else if (line > gNdsGlLaterLastLine)
        {
            gNdsGlLaterLastLine = line;
        }
    }
#endif
}

/* All that waits goes in at the next retrace. */
static NDS_COLD void ndsPlatformGlLaterWait(void)
{
    NDS_FREEZE_DIAGNOSTICS_VBLANK_WAIT();
    swiWaitForVBlank();
    ndsPlatformGlLaterCommit(sNdsGlLater.made);
    NDS_GL_LATER_LAB(gNdsGlLaterWaits++);
}

void ndsPlatformGlLaterSetBuffer(void *memory, u32 bytes)
{
    if (sNdsGlLater.made != sNdsGlLater.done)
    {
        ndsPlatformGlLaterWait();
    }
    memset(&sNdsGlLater, 0, sizeof(sNdsGlLater));
    if (memory != NULL)
    {
        sNdsGlLater.ring = memory;
        sNdsGlLater.size = bytes;
    }
}

/* What libnds has just made a place for, `from` a caller's memory or the room it
 * was given. `opaque`: texels that need their top bit, as libnds sets it. */
static void ndsPlatformGlLater(void *to, const void *from, u32 bytes, u32 opaque)
{
    NDSGlLaterCopy *copy;
    u8 *kept;

    bytes = (bytes + 3u) & ~3u;
    if ((to == NULL) || (bytes == 0u))
    {
        return;
    }
    if ((sNdsGlLater.room != NULL) && (from == sNdsGlLater.room))
    {
        kept = sNdsGlLater.room;
        sNdsGlLater.room = NULL;
    }
    else
    {
        kept = ndsPlatformGlLaterTake(bytes);
        if (kept == NULL)
        {
            ndsPlatformGlLaterWait();
            kept = ndsPlatformGlLaterTake(bytes);
        }
        if (kept == NULL)
        {
            /* Larger than the ring: right behind that retrace, then. */
            const NDSGlLaterCopy whole = { to, from, bytes, 0u };

            ndsPlatformGlLaterPlace(&whole);
            return;
        }
        memcpy(kept, from, bytes);
        if (opaque != FALSE)
        {
            u16 *const texels = (u16 *)(void *)kept;
            u32 i;

            for (i = 0u; i < (bytes / sizeof(u16)); i++)
            {
                texels[i] |= 0x8000u;
            }
        }
    }
    copy = &sNdsGlLater.copies[sNdsGlLater.made % NDS_GL_LATER_COPIES];
    copy->to = to;
    copy->from = (const u32 *)(const void *)kept;
    copy->bytes = bytes;
    copy->end = sNdsGlLater.put;
    /* The present thread may come in at any time, and looks at this first. */
    __asm__ volatile("" ::: "memory");
    sNdsGlLater.made++;
}

/* The same for a copy into a bank that is not libnds's: TRUE when it waits. */
u32 ndsPlatformGlLaterCopy(void *to, const void *from, u32 bytes)
{
    if (ndsPlatformGlUnderPicture() == FALSE)
    {
        return FALSE;
    }
    ndsPlatformGlLater(to, from, bytes, FALSE);
    return TRUE;
}

/* libnds's texture upload copies on DMA 0 (glTexImage2D programs DMA0SAD..
 * DMA0CNT), the channel the geometry FIFO's transfers run on, and the
 * renderer leaves a FIFO transfer running for the next writer to wait on.
 * Started meanwhile, the copy rewrote that transfer mid-list: the engine
 * waited on a command's missing parameters and the next CPU write to the
 * full FIFO stalled the ARM9 on the bus, the freeze watchdog with it
 * (2026-10-18, owner hardware: a silent host freeze, music still playing).
 * Every upload and palette load waits for the transfer first (bounded:
 * NDS_GX_DMA0_WAIT clears a stall that outlasts four frames).
 *
 * libnds sets the engine's texture and palette itself when it uploads, assigns or
 * deletes one, at their ports. A frame's chain may be under way (nds_platform.c,
 * THE FRAME QUEUE), and a word at a port would land inside one of its commands:
 * it ends first, and none starts at a retrace in the middle of the upload
 * (ndsGxsHold, until ndsGxsRelease). And a frame being recorded takes the words
 * too: what is bound is bound in its stream. */

static void ndsPlatformGlRecordTexture(void)
{
    const gl_texture_data *texture;
    const gl_palette_data *palette;

    if (ndsGxsRecording() == 0u)
    {
        return;
    }
    texture = (const gl_texture_data *)DynamicArrayGet(
        &glGlobalData.texturePtrs, (unsigned int)glGlobalData.activeTexture);
    palette = (const gl_palette_data *)DynamicArrayGet(
        &glGlobalData.palettePtrs, (unsigned int)glGlobalData.activePalette);
    ndsGxs1(NDS_GX_CMD_TEXIMAGE,
            ((glGlobalData.activeTexture != 0) && (texture != NULL)) ?
                texture->texFormat : 0u);
    ndsGxs1(NDS_GX_CMD_PLTT,
            ((glGlobalData.activePalette != 0) && (palette != NULL)) ?
                palette->addr : 0u);
}

/* A FULL MEMORY STAYED FULL FOR LIBNDS (2026-12-24). It keeps the free blocks of texture
 * and of palette memory in a list each. A block given back is linked to the free ones on
 * its two sides (vramBlock__deallocateBlock), and the list's head moves only when it was
 * one of these. With no other free block the head stays NULL: whatever is given back from
 * then on is never found, and every upload fails until the textures are reset, which is
 * the next scene. The links are right even then, so the head is all that is missing: the
 * first free block of all. */
static NDS_COLD void ndsPlatformGlFindFreeIn(s_vramBlock *memory)
{
    s_SingleBlock *block = memory->firstBlock;

    while ((block != NULL) && (block->indexOut != 0u))
    {
        block = block->node[1];
    }
    memory->firstEmpty = block;
}

static inline void ndsPlatformGlFindFree(void)
{
    u32 i;

    for (i = 0u; i < 2u; i++)
    {
        s_vramBlock *const memory = glGlobalData.vramBlocks[i];

        if ((memory != NULL) && (memory->firstEmpty == NULL))
        {
            ndsPlatformGlFindFreeIn(memory);
        }
    }
}

/* The ARM9's own data memory, where the stack is too. libnds copies texels by DMA, and
 * that does not see it: it takes what main memory has at the address. The shadows' image
 * was made on the stack, and in each match that was reached through the menus -- its
 * cover still on, so that no upload waited in the ring -- the fighters stood on black
 * specks (owner's DS, 2026-12-24; the gate ROMs, which boot into the match, had it
 * right). */
#define NDS_GL_DTCM_BASE 0x02ff0000u
#define NDS_GL_DTCM_BYTES 0x4000u

static inline u32 ndsPlatformGlBesidesDma(const void *texels)
{
    return (((uintptr_t)texels - NDS_GL_DTCM_BASE) < NDS_GL_DTCM_BYTES) ? TRUE : FALSE;
}

int __wrap_glTexImage2D(int target, int empty1, GL_TEXTURE_TYPE_ENUM type,
                        int sizeX, int sizeY, int empty2, int param,
                        const void *texture)
{
    const u32 later = ((texture != NULL) && (type != GL_NOTEXTURE) &&
                       (type != GL_COMPRESSED)) ?
        ndsPlatformGlUnderPicture() : FALSE;
    /* (GL_RGB's are copied by the processor.) */
    const u32 by_hand = ((later == FALSE) && (texture != NULL) &&
                         (type != GL_NOTEXTURE) && (type != GL_COMPRESSED) &&
                         (type != GL_RGB)) ?
        ndsPlatformGlBesidesDma(texture) : FALSE;
    int result;

    ndsPlatformTransitionThawIf3DShown();
    if (ndsTaskmanLibcHasRoom(NDS_PLATFORM_GL_LIBC_ROOM) == FALSE)
    {
        NDS_DIAG(gNdsPlatformGlLibcRefusals++);
        return 0;
    }
    /* New texels into a block aliases show: they keep the old ones (V9). */
    ndsPlatformGlTextureAliasHandOver(glGlobalData.activeTexture);
    ndsGxsHold();
    result = __real_glTexImage2D(target, empty1, type, sizeX, sizeY, empty2, param,
                                 ((later | by_hand) != FALSE) ? NULL : texture);
    ndsGxsRelease();
    ndsPlatformGlFindFree();
    if ((later != FALSE) && (result != 0))
    {
        const gl_texture_data *const place =
            ndsPlatformGlTextureRecord(glGlobalData.activeTexture);

        if (place != NULL)
        {
            ndsPlatformGlLater(place->vramAddr, texture, place->texSize,
                               (type == GL_RGB) ? TRUE : FALSE);
        }
    }
    else if ((by_hand != FALSE) && (result != 0))
    {
        const gl_texture_data *const place =
            ndsPlatformGlTextureRecord(glGlobalData.activeTexture);

        if (place != NULL)
        {
            const NDSGlLaterCopy whole = {
                place->vramAddr, texture, (place->texSize + 3u) & ~3u, 0u };

            ndsPlatformGlLaterPlace(&whole);
        }
    }
#if NDS_TICK_HUD
    else if ((result != 0) && (texture != NULL) &&
             (gNdsBattlePlayablePacingPresentedFrames != 0u) &&
             (ndsPlatformSceneLoading() == FALSE))
    {
        gNdsGlLaterDirect++;
    }
#endif
    ndsPlatformGlRecordTexture();
    return result;
}

/* A deleted holder's block passes to an alias first (V9). */
int __wrap_glDeleteTextures(int n, int *names)
{
    const int active = glGlobalData.activeTexture;
    int result;
    int i;

    for (i = 0; i < n; i++)
    {
        ndsPlatformGlTextureAliasHandOver(names[i]);
    }
    ndsGxsHold();
    result = __real_glDeleteTextures(n, names);
    ndsGxsRelease();
    ndsPlatformGlFindFree();
    if (glGlobalData.activeTexture != active)
    {
        ndsPlatformGlRecordTexture();
    }
    return result;
}

void __wrap_glColorTableEXT(int target, int empty1, u16 width, int empty2,
                            int empty3, const u16 *table)
{
    const u32 later = ((width != 0u) && (table != NULL)) ?
        ndsPlatformGlUnderPicture() : FALSE;

    ndsPlatformTransitionThawIf3DShown();
    /* A zero width (with no table) frees the palette: never refused. */
    if ((width != 0u) && (table != NULL) &&
        (ndsTaskmanLibcHasRoom(NDS_PLATFORM_GL_LIBC_ROOM) == FALSE))
    {
        NDS_DIAG(gNdsPlatformGlLibcRefusals++);
        return;
    }
    ndsGxsHold();
    __real_glColorTableEXT(target, empty1, width, empty2, empty3,
                           (later != FALSE) ? NULL : table);
    ndsGxsRelease();
    ndsPlatformGlFindFree();
    if ((later != FALSE) && (glGlobalData.activeTexture != 0) &&
        (glGlobalData.activePalette != 0))
    {
        const gl_palette_data *const place =
            (const gl_palette_data *)DynamicArrayGet(
                &glGlobalData.palettePtrs,
                (unsigned int)glGlobalData.activePalette);

        if (place != NULL)
        {
            ndsPlatformGlLater(place->vramAddr, table,
                               (u32)width * sizeof(u16), FALSE);
        }
    }
    ndsPlatformGlRecordTexture();
}

void __wrap_glAssignColorTable(int target, int name)
{
    ndsGxsHold();
    __real_glAssignColorTable(target, name);
    ndsGxsRelease();
    ndsPlatformGlRecordTexture();
}

void __wrap_glColorSubTableEXT(int target, int start, int count, int empty1,
                               int empty2, const u16 *data)
{
    ndsPlatformTransitionThawIf3DShown();
    ndsGxsHold();
    __real_glColorSubTableEXT(target, start, count, empty1, empty2, data);
    ndsGxsRelease();
}
