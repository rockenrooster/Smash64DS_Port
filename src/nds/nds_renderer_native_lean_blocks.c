/* Root blocks that outlive their lists, and looks (2026-12-22). A slice of
 * nds_renderer.c.
 *
 * A fighter's list is one block of words a root (ROOT BLOCKS,
 * nds_renderer_native_lean_lists.c), and a new state changes the blocks of one
 * to four roots of about twenty. The others are copied from the slot's other
 * lists.
 *
 * LOOKS. Most new states are eyes: a face's material shows its next picture,
 * and of the largest block of the list, ~500 words, the texture words of a run
 * or two change. Nothing else can: a root's `geo` key holds everything its
 * walk reads but the picture numbers of its materials, and a picture of another
 * size or format does not fit the look (ndsFtrLeanLookApply). So a look is only
 * those words, a TEXIMAGE_PARAM and a PLTT_BASE a run, and the textures they
 * name: ~90 bytes. The first time, a walk of the root's state and materials
 * binds them, without a corner; from then on the held block of the same geo
 * takes them, either in a copy, or, when nothing but looks changed, in place as
 * a variant of the held list (ndsFtrLeanShowLooks).
 *
 * BLOCKS. A root that draws another display list, a hand say, is walked; its
 * block is kept here as well, under its root's key, with the root entry, shade
 * sites, tint binds, texgen groups and textures it added.
 *
 * One ring for all fighters, from the battle's heap; the oldest make room. */

#define NDS_FTR_LEAN_BLOCK_RING_WORDS 6144u     /* 24 KB */
#define NDS_FTR_LEAN_BLOCK_RING_LEAST 2048u
#define NDS_FTR_LEAN_BLOCK_MAX 96u

typedef struct NDSFtrLeanBlock
{
    NDSFtrLeanRootRec rec;      /* as its list had it, but for tex_mask */
    NDSFighterPacketRoot root;
    u8 texture_count;
    u8 plan_any;                /* what the roots of its list wrote */
    u16 texgen_sites;
    u32 tint_generation;
    /* sites, tint binds, texgen groups and their sites, textures, words */
} NDSFtrLeanBlock;
_Static_assert((sizeof(NDSFtrLeanLook) & 3u) == 0u, "looks are whole words");
_Static_assert((sizeof(NDSFighterPacketTexgenGroup) & 3u) == 0u, "whole words");
_Static_assert((sizeof(NDSFtrLeanBlock) & 3u) == 0u, "blocks are whole words");
_Static_assert((sizeof(NDSFighterPacketShadeSite) & 3u) == 0u, "whole words");
_Static_assert((sizeof(NDSFighterPacketTintBind) & 3u) == 0u, "whole words");
_Static_assert((sizeof(NDSFighterPacketTexgenSite) & 3u) == 0u, "whole words");
_Static_assert((sizeof(NDSFighterPacketTexture) & 3u) == 0u, "whole words");

static struct
{
    u32 *words;
    u32 capacity;
    u32 generation;             /* gNdsTaskmanHeapGeneration + 1 asked for */
    u32 head;                   /* where the next block goes */
    u32 count;
    u32 key[NDS_FTR_LEAN_BLOCK_MAX];
    u16 at[NDS_FTR_LEAN_BLOCK_MAX];
    u16 size[NDS_FTR_LEAN_BLOCK_MAX];   /* NDS_FTR_LEAN_RING_LOOK: a look */
} sNdsFtrLeanBlocks;
#define NDS_FTR_LEAN_RING_LOOK 0x8000u
#define NDS_FTR_LEAN_RING_SIZE 0x7fffu

/* The look being walked. */
static struct
{
    u32 texture_count;
    u32 run_count;
    u32 failed;
    NDSFighterPacketTexture textures[NDS_FIGHTER_PACKET_TEXTURE_MAX];
    u32 words[2u * NDS_FTR_LEAN_LOOK_RUNS];
} sNdsFtrLeanLookWalk;

#if NDS_TICK_HUD
/* Blocks copied from the ring, stored, and pushed out (looks too); looks taken
 * from the ring, walked, and shown in place. Off (poke 1): nothing is kept; the
 * pool of whole lists is used as before. */
volatile u32 gNdsFtrLeanBlockCount[6];
volatile u32 gNdsFtrLeanBlocksOff;
#endif

static u32 NDS_FIGHTER_PACKET_COLD_CODE ndsFtrLeanBlocksReady(void)
{
    if (sNdsFtrLeanBlocks.generation != gNdsTaskmanHeapGeneration + 1u)
    {
        const u32 floor = NDS_FTR_LEAN_SPARE_KEEP_FREE;
        const u32 free_bytes = ((uintptr_t)gSYTaskmanGeneralHeap.end >
                                (uintptr_t)gSYTaskmanGeneralHeap.ptr) ?
            (u32)((uintptr_t)gSYTaskmanGeneralHeap.end -
                  (uintptr_t)gSYTaskmanGeneralHeap.ptr) : 0u;
        u32 words = (free_bytes > floor) ?
            ((free_bytes - floor) / (u32)sizeof(u32)) : 0u;

        sNdsFtrLeanBlocks.generation = gNdsTaskmanHeapGeneration + 1u;
        sNdsFtrLeanBlocks.words = NULL;
        sNdsFtrLeanBlocks.head = 0u;
        sNdsFtrLeanBlocks.count = 0u;
        if (words > NDS_FTR_LEAN_BLOCK_RING_WORDS)
        {
            words = NDS_FTR_LEAN_BLOCK_RING_WORDS;
        }
#if NDS_TICK_HUD
        if (gNdsFtrLeanBlocksOff != 0u)
        {
            words = 0u;
        }
#endif
        if ((gNdsSceneManagerCurrIsBattle != 0u) &&
            (words >= NDS_FTR_LEAN_BLOCK_RING_LEAST))
        {
            words &= ~7u;
            sNdsFtrLeanBlocks.words =
                syTaskmanMalloc(words * sizeof(u32), 32u);
            sNdsFtrLeanBlocks.capacity = words;
        }
    }
    return (sNdsFtrLeanBlocks.words != NULL) ? TRUE : FALSE;
}

static void ndsFtrLeanBlockForget(u32 i)
{
    const u32 last = --sNdsFtrLeanBlocks.count;

    sNdsFtrLeanBlocks.key[i] = sNdsFtrLeanBlocks.key[last];
    sNdsFtrLeanBlocks.at[i] = sNdsFtrLeanBlocks.at[last];
    sNdsFtrLeanBlocks.size[i] = sNdsFtrLeanBlocks.size[last];
}

/* The block kept under `key`, if its textures are where they were. */
static u32 NDS_FIGHTER_PACKET_COLD_CODE
ndsFtrLeanBlockFind(u32 key, NDSFtrLeanBlockSrc *src,
                    const NDSFtrLeanRootRec **rec)
{
    u32 i;

    if (ndsFtrLeanBlocksReady() == FALSE)
    {
        return FALSE;
    }
    for (i = 0u; i < sNdsFtrLeanBlocks.count; i++)
    {
        if ((sNdsFtrLeanBlocks.key[i] == key) &&
            ((sNdsFtrLeanBlocks.size[i] & NDS_FTR_LEAN_RING_LOOK) == 0u))
        {
            const NDSFtrLeanBlock *block = (const NDSFtrLeanBlock *)
                (const void *)&sNdsFtrLeanBlocks.words[sNdsFtrLeanBlocks.at[i]];
            const u8 *p = (const u8 *)(block + 1);

            src->root = &block->root;
            src->sites = (const NDSFighterPacketShadeSite *)(const void *)p;
            p += block->rec.site_count * sizeof(NDSFighterPacketShadeSite);
            src->tints = (const NDSFighterPacketTintBind *)(const void *)p;
            p += block->rec.tint_count * sizeof(NDSFighterPacketTintBind);
            src->texgens = (const NDSFighterPacketTexgenGroup *)
                (const void *)p;
            p += block->rec.texgen_count * sizeof(NDSFighterPacketTexgenGroup);
            src->texgen_sites = (const NDSFighterPacketTexgenSite *)
                (const void *)p - ((block->texgen_sites != 0u) ?
                                       src->texgens[0].first_site : 0u);
            p += block->texgen_sites * sizeof(NDSFighterPacketTexgenSite);
            src->textures = (const NDSFighterPacketTexture *)(const void *)p;
            src->list = NULL;
            p += block->texture_count * sizeof(NDSFighterPacketTexture);
            src->words = (const u32 *)(const void *)p - block->rec.start;
            src->old_tints =
                (block->tint_generation != gNdsFighterTintSetGeneration) ?
                    1u : 0u;
            src->plan_any = block->plan_any;
            if (ndsFtrLeanRootRecResident(src->textures, block->texture_count,
                                          &block->rec) == FALSE)
            {
                ndsFtrLeanBlockForget(i);
                return FALSE;
            }
            *rec = &block->rec;
#if NDS_TICK_HUD
            gNdsFtrLeanBlockCount[0]++;
#endif
            return TRUE;
        }
    }
    return FALSE;
}

/* `need` words of the ring for `key`, or NULL. What lies there goes, and an
 * older one of the same key and kind. */
static u32 *NDS_FIGHTER_PACKET_COLD_CODE
ndsFtrLeanRingTake(u32 key, u32 need, u32 kind)
{
    u32 head;
    u32 i;

    if ((ndsFtrLeanBlocksReady() == FALSE) ||
        (need > (sNdsFtrLeanBlocks.capacity >> 2)))
    {
        return NULL;
    }
    head = sNdsFtrLeanBlocks.head;
    if (head + need > sNdsFtrLeanBlocks.capacity)
    {
        head = 0u;
    }
    for (i = sNdsFtrLeanBlocks.count; i-- != 0u;)
    {
        const u32 at = sNdsFtrLeanBlocks.at[i];
        const u32 size = sNdsFtrLeanBlocks.size[i];

        if (((sNdsFtrLeanBlocks.key[i] == key) &&
             ((size & NDS_FTR_LEAN_RING_LOOK) == kind)) ||
            ((at < head + need) &&
             (at + (size & NDS_FTR_LEAN_RING_SIZE) > head)))
        {
            ndsFtrLeanBlockForget(i);
#if NDS_TICK_HUD
            gNdsFtrLeanBlockCount[2]++;
#endif
        }
    }
    if (sNdsFtrLeanBlocks.count == NDS_FTR_LEAN_BLOCK_MAX)
    {
        /* The next one the ring would reach. */
        u32 victim = 0u;
        u32 nearest = 0xffffffffu;

        for (i = 0u; i < sNdsFtrLeanBlocks.count; i++)
        {
            const u32 at = sNdsFtrLeanBlocks.at[i];
            const u32 ahead = (at >= head) ? (at - head) :
                (at + sNdsFtrLeanBlocks.capacity - head);

            if (ahead < nearest)
            {
                nearest = ahead;
                victim = i;
            }
        }
        ndsFtrLeanBlockForget(victim);
    }
    sNdsFtrLeanRingSerial++;
    i = sNdsFtrLeanBlocks.count++;
    sNdsFtrLeanBlocks.key[i] = key;
    sNdsFtrLeanBlocks.at[i] = (u16)head;
    sNdsFtrLeanBlocks.size[i] = (u16)(need | kind);
    sNdsFtrLeanBlocks.head = head + need;
#if NDS_TICK_HUD
    gNdsFtrLeanBlockCount[1]++;
#endif
    return &sNdsFtrLeanBlocks.words[head];
}

static void NDS_FIGHTER_PACKET_COLD_CODE
ndsFtrLeanBlockStore(const NDSFighterPacket *packet, u32 root_index,
                     const NDSFtrLeanRootRec *rec, u32 plan_any)
{
    const u32 textures = (u32)__builtin_popcount(rec->tex_mask);
    const u32 words = (u32)rec->end - (u32)rec->start;
    /* A root's texgen groups own one range of sites between them. */
    const NDSFighterPacketTexgenGroup *const texgens =
        &packet->texgen_groups[rec->texgen_first];
    const u32 texgen_sites = (rec->texgen_count == 0u) ? 0u :
        ((u32)texgens[rec->texgen_count - 1u].first_site +
         texgens[rec->texgen_count - 1u].site_count - texgens[0].first_site);
    const u32 need = words +
        ((u32)(sizeof(NDSFtrLeanBlock) +
               (rec->site_count * sizeof(NDSFighterPacketShadeSite)) +
               (rec->tint_count * sizeof(NDSFighterPacketTintBind)) +
               (rec->texgen_count * sizeof(NDSFighterPacketTexgenGroup)) +
               (texgen_sites * sizeof(NDSFighterPacketTexgenSite)) +
               (textures * sizeof(NDSFighterPacketTexture))) >> 2);
    NDSFtrLeanBlock *block;
    u32 mask;
    u8 *p;

    if (((rec->flags & NDS_FTR_LEAN_ROOT_COPY) == 0u) ||
        ((block = (NDSFtrLeanBlock *)(void *)
              ndsFtrLeanRingTake(rec->key, need, 0u)) == NULL))
    {
        return;
    }
    block->rec = *rec;
    block->rec.tex_mask = (textures >= 32u) ? 0xffffffffu :
        ((1u << textures) - 1u);
    block->root = packet->roots[root_index];
    block->texture_count = (u8)textures;
    block->plan_any = (u8)plan_any;
    block->texgen_sites = (u16)texgen_sites;
    block->tint_generation = gNdsFighterTintSetGeneration;
    p = (u8 *)(block + 1);
    memcpy(p, &packet->sites[rec->site_first],
           rec->site_count * sizeof(NDSFighterPacketShadeSite));
    p += rec->site_count * sizeof(NDSFighterPacketShadeSite);
    memcpy(p, &packet->tint_binds[rec->tint_first],
           rec->tint_count * sizeof(NDSFighterPacketTintBind));
    p += rec->tint_count * sizeof(NDSFighterPacketTintBind);
    memcpy(p, texgens, rec->texgen_count * sizeof(NDSFighterPacketTexgenGroup));
    p += rec->texgen_count * sizeof(NDSFighterPacketTexgenGroup);
    if (texgen_sites != 0u)
    {
        memcpy(p, &packet->texgen_sites[texgens[0].first_site],
               texgen_sites * sizeof(NDSFighterPacketTexgenSite));
        p += texgen_sites * sizeof(NDSFighterPacketTexgenSite);
    }
    for (mask = rec->tex_mask; mask != 0u; mask &= mask - 1u)
    {
        *(NDSFighterPacketTexture *)(void *)p =
            packet->textures[__builtin_ctz(mask)];
        p += sizeof(NDSFighterPacketTexture);
    }
    memcpy(p, &packet->words[rec->start], words * sizeof(u32));
}

/* ---- looks --------------------------------------------------------------- */

static const NDSFighterPacketTexture *
ndsFtrLeanLookTextures(const NDSFtrLeanLook *look)
{
    return (const NDSFighterPacketTexture *)(const void *)(look + 1);
}

/* The look kept for a root's `key`, its textures where they were; or NULL. */
static const NDSFtrLeanLook *NDS_FIGHTER_PACKET_COLD_CODE
ndsFtrLeanLookFind(u32 key)
{
    u32 i;

    if (ndsFtrLeanBlocksReady() == FALSE)
    {
        return NULL;
    }
    for (i = 0u; i < sNdsFtrLeanBlocks.count; i++)
    {
        if ((sNdsFtrLeanBlocks.key[i] == key) &&
            ((sNdsFtrLeanBlocks.size[i] & NDS_FTR_LEAN_RING_LOOK) != 0u))
        {
            const NDSFtrLeanLook *look = (const NDSFtrLeanLook *)
                (const void *)&sNdsFtrLeanBlocks.words[sNdsFtrLeanBlocks.at[i]];
            NDSFtrLeanRootRec all;

            all.tex_mask = (1u << look->texture_count) - 1u;
            if (ndsFtrLeanRootRecResident(ndsFtrLeanLookTextures(look),
                                          look->texture_count, &all) == FALSE)
            {
                ndsFtrLeanBlockForget(i);
                return NULL;
            }
#if NDS_TICK_HUD
            gNdsFtrLeanBlockCount[3]++;
#endif
            return look;
        }
    }
    return NULL;
}

/* A run of the look being walked, its texture just bound (ndsFtrLeanMatRun).
 * Returns 0 or a decline. */
static u32 NDS_FIGHTER_PACKET_COLD_CODE ndsFtrLeanLookRun(u32 use_texture)
{
    const NDSRendererHardwareTextureCacheEntry *entry =
        sNdsRendererHardwareActiveTextureEntry;
    u32 *w;
    u32 slot;
    u32 i;
    int palette = -1;

    if (sNdsFtrLeanLookWalk.run_count == NDS_FTR_LEAN_LOOK_RUNS)
    {
        return nNDSFtrLeanDeclineCapacity;
    }
    w = &sNdsFtrLeanLookWalk.words[2u * sNdsFtrLeanLookWalk.run_count++];
    w[0] = 0u;
    w[1] = 0xffffffffu;
    if (use_texture == FALSE)
    {
        return 0u;
    }
    slot = (entry != NULL) ?
        (u32)(entry - sNdsRendererHardwareTextureCache) :
        NDS_RENDERER_HW_TEXTURE_CACHE_COUNT;
    if (slot >= NDS_RENDERER_HW_TEXTURE_CACHE_COUNT)
    {
        return nNDSFtrLeanDeclineTexture;       /* nothing to validate it by */
    }
    w[0] = (u32)glGetTexParameter();
    glGetColorTableParameterEXT(GL_TEXTURE_2D, GL_COLOR_TABLE_FORMAT_EXT,
                                &palette);
    if (palette >= 0)
    {
        w[1] = (u32)palette;
    }
    for (i = 0u; i < sNdsFtrLeanLookWalk.texture_count; i++)
    {
        if (sNdsFtrLeanLookWalk.textures[i].slot_plus1 == slot + 1u)
        {
            return 0u;
        }
    }
    if (i == NDS_FIGHTER_PACKET_TEXTURE_MAX)
    {
        return nNDSFtrLeanDeclineCapacity;
    }
    sNdsFtrLeanLookWalk.textures[i].slot_plus1 = (u16)(slot + 1u);
    sNdsFtrLeanLookWalk.textures[i].name = (u16)entry->name;
    sNdsFtrLeanLookWalk.textures[i].key_generation = entry->key_generation;
    sNdsFtrLeanLookWalk.texture_count++;
    return 0u;
}

/* Walk root `root_index` of the plan for its look and keep that; NULL when it
 * has none or there is nowhere to keep it. The list under way is not touched. */
static const NDSFtrLeanLook *NDS_FIGHTER_PACKET_COLD_CODE
ndsFtrLeanLookWalk(u32 root_index, const NDSRendererNativeFighterRoot *input,
                   const void *asset_base, NDSRendererStats *stats,
                   NDSRendererTraversalState *state)
{
    const NDSNativeRoot *root = sNdsNativeProductionResolvedRoots[root_index];
    const u32 combines = stats->texture_combine_count;
    const u32 blend_color = stats->blend_color;
    const u32 light_1 = stats->light_color_1;
    const u32 light_2 = stats->light_color_2;
    static NDSFtrLeanMat m;
    NDSFtrLeanLook *look;
    u32 textures;
    u32 runs;
    u32 reason;

    if (ndsFtrLeanBlocksReady() == FALSE)
    {
        return NULL;
    }
    memset(&m, 0, sizeof(m));
    m.look = 1u;
    m.root = root_index;
    sNdsFtrLeanLookWalk.texture_count = 0u;
    sNdsFtrLeanLookWalk.run_count = 0u;
    ndsFtrLeanSelectRoot(root_index);
    ndsRendererNativeBindProductionRoot(state, input, stats);
    ndsRendererNativeApplyRootLightPreamble(root, stats);
    reason = ndsFtrLeanMatEpochs(
        &m, root, input, (const u8 *)asset_base,
        sNdsNativeFighterActiveOwner->cross_palette_slots[root_index], stats,
        state);
    stats->texture_combine_count = combines;
    stats->blend_color = blend_color;
    stats->light_color_1 = light_1;
    stats->light_color_2 = light_2;
#if NDS_TICK_HUD
    gNdsFtrLeanBlockCount[4]++;
#endif
    textures = sNdsFtrLeanLookWalk.texture_count;
    runs = sNdsFtrLeanLookWalk.run_count;
    if ((reason != 0u) ||
        ((look = (NDSFtrLeanLook *)(void *)ndsFtrLeanRingTake(
              sNdsFtrLeanPlan.key[root_index],
              (u32)((sizeof(NDSFtrLeanLook) +
                     (textures * sizeof(NDSFighterPacketTexture))) >> 2) +
                  (2u * runs),
              NDS_FTR_LEAN_RING_LOOK)) == NULL))
    {
        return NULL;
    }
    look->texture_count = (u8)textures;
    look->run_count = (u8)runs;
    look->reserved = 0u;
    memcpy(look + 1, sNdsFtrLeanLookWalk.textures,
           textures * sizeof(NDSFighterPacketTexture));
    memcpy((NDSFighterPacketTexture *)(void *)(look + 1) + textures,
           sNdsFtrLeanLookWalk.words, 2u * runs * sizeof(u32));
    return look;
}

/* The words of a block that a look changes: each run writes one TEXIMAGE_PARAM
 * and, with a palette, one PLTT_BASE after it. Calls `put` with every textured
 * run's words in place. FALSE when the block does not have the look's runs, or
 * a texture of another size or format, whose corners would differ. The
 * transform mode stays the block's (GX texgen sets it). */
#define NDS_FTR_LEAN_LOOK_SHAPE 0x3fff0000u
typedef u32 (*NDSFtrLeanLookPut)(void *user, u32 index, u32 was, u32 now);

static u32 NDS_FIGHTER_PACKET_COLD_CODE
ndsFtrLeanLookEach(const u32 *words, u32 count, const NDSFtrLeanLook *look,
                   NDSFtrLeanLookPut put, void *user)
{
    const u32 *const first = (const u32 *)(const void *)
        (ndsFtrLeanLookTextures(look) + look->texture_count);
    const u32 *const end = first + (2u * look->run_count);
    const u32 *w = first;
    u32 palette = 0xffffffffu;      /* the last run's, still to come */
    u32 i = 0u;

    while (i < count)
    {
        const u32 header = words[i++];
        u32 params = 0u;
        u32 slot;

        if (ndsFtrLeanFourCorners(header) != FALSE)
        {
            i += 4u;
            continue;
        }
        for (slot = 0u; slot < 4u; slot++)
        {
            const u32 op = (header >> (slot * 8u)) & 0xffu;
            const u32 n = (op < sizeof(sNdsFtrLeanGxParams)) ?
                (u32)sNdsFtrLeanGxParams[op] : 0xffu;
            const u32 at = i + params;

            if ((n == 0xffu) || ((n != 0u) && (at >= count)))
            {
                return FALSE;
            }
            if (op == 0x2au)
            {
                if ((palette != 0xffffffffu) || (w == end))
                {
                    return FALSE;
                }
                if (w[0] != 0u)
                {
                    const u32 now = (w[0] & 0x3fffffffu) |
                        (words[at] & 0xc0000000u);

                    if ((((now ^ words[at]) & NDS_FTR_LEAN_LOOK_SHAPE) != 0u) ||
                        (put(user, at, words[at], now) == FALSE))
                    {
                        return FALSE;
                    }
                    palette = w[1];
                }
                w += 2;
            }
            else if (op == 0x2bu)
            {
                if (palette != 0xffffffffu)
                {
                    if (put(user, at, words[at], palette) == FALSE)
                    {
                        return FALSE;
                    }
                    palette = 0xffffffffu;
                }
                else if ((w == first) || (w[-2] != 0u))
                {
                    return FALSE;   /* a palette the look's run does not have */
                }
            }
            params += n;
        }
        i += params + ndsFtrLeanPackPad(header);
    }
    return ((i == count) && (w == end) && (palette == 0xffffffffu)) ?
        TRUE : FALSE;
}

static u32 ndsFtrLeanLookPutWord(void *user, u32 index, u32 was, u32 now)
{
    (void)was;
    ((u32 *)user)[index] = now;
    return TRUE;
}

/* Give a copied block the look. */
static u32 ndsFtrLeanLookApply(u32 *words, u32 count,
                               const NDSFtrLeanLook *look)
{
    return ndsFtrLeanLookEach(words, count, look, ndsFtrLeanLookPutWord, words);
}

/* ---- a held list that shows other looks ---------------------------------- */

static u32 ndsFtrLeanEntryMatch(u32 battle_slot, u32 e, const u32 *key,
                                u32 fence);

/* The slot's list that is the state of `key` but for the pictures of its materials:
 * the one on the screen, or another. (Until 2026-12-23 only that one was asked: a hand
 * he had had before, with an eye shut now, was a list of its own, 160K ticks for
 * 70K.) */
static u32 NDS_FIGHTER_PACKET_COLD_CODE
ndsFtrLeanLooksEntry(u32 battle_slot, const u32 *key)
{
    const NDSFtrLeanSlotState *const s = &sNdsFtrLeanSlots[battle_slot];
    const u32 fence = sNdsRendererHardwareTextureKeyGeneration ^
        (sNdsRendererRuntimeTextureCacheEvictCount << 16);
    u32 pass;

    for (pass = 0u; pass <= NDS_FTR_LEAN_SPARE; pass++)
    {
        const u32 e = (pass < NDS_FTR_LEAN_ENTRIES) ? (s->active ^ pass) :
            NDS_FTR_LEAN_SPARE;
        const NDSFtrLeanEntryState *const es = &s->entry[e];
        const u32 *base_key;
        u32 i;

        if ((es->valid == 0u) || (es->variant_max < 2u) ||
            ((es->tint_folds != 0u) &&
             (es->tint_set_generation != gNdsFighterTintSetGeneration)) ||
            ((es->fence_needed != 0u) && (es->fence != fence)) ||
            ((e == NDS_FTR_LEAN_SPARE) &&
             ((s->spare_buf == NULL) ||
              (s->spare_gen != gNdsTaskmanHeapGeneration) ||
              ((s->entry[s->active].valid & NDS_FTR_LEAN_VALID_WIDE) != 0u) ||
              /* (That is the state itself: ndsFtrLeanSpareTake.) */
              (ndsFtrLeanEntryMatch(battle_slot, e, key, fence) !=
               NDS_FTR_LEAN_ENTRY_NONE))) ||
            /* (One not shown for a while may have lost a texture.) */
            ((es->all_pinned == 0u) &&
             (ndsFighterPacketTexturesResident(
                  ndsFtrLeanEntryPacket(battle_slot, e)) == FALSE)))
        {
            continue;
        }
        base_key = (es->variant_count != 0u) ?
            ndsFtrLeanVariantRecord(battle_slot, e, 0u)->key : es->key;
        for (i = 1u; (i < NDS_FTR_LEAN_KEY_WORDS) && (base_key[i] == key[i]);
             i++)
        {
        }
        if (i == NDS_FTR_LEAN_KEY_WORDS)
        {
            return e;
        }
    }
    return NDS_FTR_LEAN_ENTRY_NONE;
}

/* Can a list of the slot show the state of `key` with other looks alone? Returns the
 * roots whose look is not kept yet (ndsFtrLeanWalkLooks walks them, with their
 * material rows), or NDS_FTR_LEAN_NO_LOOKS. */
u32 NDS_FIGHTER_PACKET_COLD_CODE
ndsFtrLeanPlanLooks(u32 battle_slot, const u32 *key,
                    const NDSRendererNativeFighterRoot *inputs, u32 input_count,
                    u32 owner_slot, u32 use_low_detail, const void *asset_base,
                    NDSRendererStats *stats)
{
    const NDSFtrLeanRootRec *recs;
    NDSFighterPacket *packet;
    u32 missing = 0u;
    u32 vtx10;
    u32 e;
    u32 i;

    if ((battle_slot >= NDS_FIGHTER_PACKET_SLOTS) ||
        (sNdsFtrLeanSlots[battle_slot].active >= NDS_FTR_LEAN_ENTRIES) ||
        (gNdsFtrLeanRootCopyOff != 0u) ||
#if NDS_TICK_HUD
        (gNdsFtrLeanBlocksVerify == 1u) ||
#endif
        (ndsFtrLeanBlocksReady() == FALSE) ||
        ((e = ndsFtrLeanLooksEntry(battle_slot, key)) ==
         NDS_FTR_LEAN_ENTRY_NONE))
    {
        return NDS_FTR_LEAN_NO_LOOKS;
    }
    vtx10 = sNdsFtrLeanSlots[battle_slot].entry[e].vtx10;
    packet = ndsFtrLeanEntryPacket(battle_slot, e);
    recs = ndsFtrLeanRootRecs(packet);
    if (((u32)packet->root_rec_count != input_count) ||
        (ndsFtrLeanPlanResolve(battle_slot, inputs, input_count, owner_slot,
                               use_low_detail, asset_base, stats) == FALSE))
    {
        return NDS_FTR_LEAN_NO_LOOKS;
    }
    sNdsFtrLeanPlan.for_slot = battle_slot;
    sNdsFtrLeanPlan.for_entry = 0xffffffffu;    /* no list's plan */
    sNdsFtrLeanPlan.any_blend = 0u;
    sNdsFtrLeanPlan.changed_in = e;
    sNdsFtrLeanPlan.changed = 0u;
    for (i = 0u; i < input_count; i++)
    {
        ndsFtrLeanPlanKey(inputs, i, asset_base, vtx10);
        if (recs[i].key == sNdsFtrLeanPlan.key[i])
        {
            continue;
        }
        if ((recs[i].geo != sNdsFtrLeanPlan.geo[i]) ||
            ((recs[i].flags & NDS_FTR_LEAN_ROOT_COPY) == 0u))
        {
            return NDS_FTR_LEAN_NO_LOOKS;
        }
        sNdsFtrLeanPlan.changed |= 1u << i;
        if (ndsFtrLeanLookFind(sNdsFtrLeanPlan.key[i]) == NULL)
        {
            missing |= 1u << i;
        }
    }
    /* A root that may set the blend colour keys its followers by it. */
    return ((sNdsFtrLeanPlan.changed == 0u) ||
            (sNdsFtrLeanPlan.any_blend != 0u)) ?
        NDS_FTR_LEAN_NO_LOOKS : missing;
}

/* Walk the looks ndsFtrLeanPlanLooks missed, with the same arguments. */
u32 NDS_FIGHTER_PACKET_COLD_CODE
ndsFtrLeanWalkLooks(u32 missing, const NDSRendererNativeFighterRoot *inputs,
                    u32 input_count, const void *asset_base,
                    NDSFtrLeanRows *rows, NDSRendererStats *stats)
{
    NDSRendererTraversalState *state =
        &sNdsNativeFighterOwnerExecution.traversal;
    u32 reason = 0u;
    u32 i;

    /* The binds write GX registers, as the materializer's do. */
    ndsFighterPacketDmaWait();
    ndsRendererHardwareEndBatch();
    ndsRendererInitTraversalState(state, NULL, stats, NULL, NULL, 0u);
    state->color_modulate = inputs[0].config->color_modulate;
    for (i = 0u; (i < input_count) && (reason == 0u); i++)
    {
        /* (Asked again: five links of Samus's beam show one picture.) */
        if (((missing & (1u << i)) != 0u) &&
            (ndsFtrLeanLookFind(sNdsFtrLeanPlan.key[i]) == NULL) &&
            ((reason = rows->build(rows, i)) == 0u))
        {
            (void)ndsFtrLeanLookWalk(
                i, &inputs[i], (inputs[i].asset_base != NULL) ?
                    inputs[i].asset_base : asset_base, stats, state);
        }
    }
    ndsRendererHardwareInvalidateGXState(NDS_RENDERER_GX_STATE_ALL);
    sNdsRendererHardwareBoundTextureName = 0u;
    sNdsRendererHardwareActiveTextureEntry = NULL;
    return reason;
}
