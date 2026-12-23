/* Fighter packs: the character-select previews' FPC1 packs (offline source
 * data, nds_preview_pack.h), the battle core's fighter data with its extern
 * and foreign-image patching, a P4 battle pack's half-resolution frames
 * (upsampled on use), the deferred entry files, and the native address
 * queries the renderer and effects resolve roots through
 * (ndsRelocNativeAssetAddress and family). Included at the end of
 * reloc_backend_force_load.c, the last asset slice: it shares the
 * scene-owned file registry and its source-format normalizers. Never pages
 * fighter data at runtime. */

#include <nds/nds_card_errors.h>
#include <nds/nds_preview_pack.h>
#include <nds/nds_scene_manager.h>
#include <nds/nds_word_sum.h>
#include <stdio.h>

NDS_COLD u32 ndsRelocUseBattleCoreFighterData(void)
{
#if NDS_COMPACT_BATTLE_FIGHTERS
    return (gNdsSceneManagerCurrIsBattle != 0u) ||
           (gSCManagerSceneData.scene_curr == nSCKindVSResults)
#if NDS_1P_GAME
           /* P7 C1: the 1P continue and the ending movie stand one fighter
            * in its demo poses, as Results does, and a content's whole main
            * tree did not fit there (Palutena's continue: 262,320 B asked,
            * 140,960 free, 2026-10-19). */
           || (gSCManagerSceneData.scene_curr == nSCKind1PContinue)
           || (gSCManagerSceneData.scene_curr == nSCKindEnding)
#endif
           ;
#else
    return FALSE;
#endif
}

#if NDS_COMPACT_BATTLE_FIGHTERS
typedef struct NDSBattleForeignImageRow {
    u16 asset_id;
    u16 reserved;
    u32 source_offset;
    u32 data_offset;
    u32 data_bytes;
} NDSBattleForeignImageRow;
_Static_assert(sizeof(NDSBattleForeignImageRow) == 16u, "foreign image row ABI");
#endif

/* A P4 battle pack's half-resolution material frames (owner, 2026-10-08:
 * half-res textures for a content in a three- or four-fighter battle;
 * scripts/p4/p4_preview_pack.py half_res_frames). The table and two frames
 * of scratch sit in the model section before its root cells; the header's
 * reserved_tail names the table. Rows are data offsets ascending. */
#define NDS_PREVIEW_HALF_MAGIC 0x31545248u /* HRT1 */
#define NDS_PREVIEW_HALF_MAX_BYTES 4096u
typedef struct NDSPreviewHalfHeader {
    u32 magic;
    u32 count;
    u32 scratch_offset;
    u32 scratch_bytes;
} NDSPreviewHalfHeader;
typedef struct NDSPreviewHalfRow {
    u32 data_offset;
    u32 size;   /* width << 16 | height, texels */
    u32 siz;    /* G_IM_SIZ_4b/8b/16b */
} NDSPreviewHalfRow;
_Static_assert(sizeof(NDSPreviewHalfHeader) == 16u, "half table header ABI");
_Static_assert(sizeof(NDSPreviewHalfRow) == 12u, "half table row ABI");

typedef struct NDSPreviewResident {
    u32 generation;
    u32 model_source_bytes;
    /* The pack's data and its half-resolution table, or NULL. */
    u8 *half_base;
    const NDSPreviewHalfHeader *half;
    /* Bit i: section i's spans ascend by source offset without overlap
     * (checked at REGISTER), so a lookup may binary-search them. */
    u32 sorted_sections;
    NDSPreviewPackSection *sections;
    NDSPreviewPackSpan *spans;
#if NDS_COMPACT_BATTLE_FIGHTERS
    NDSBattleForeignImageRow *foreign_images;
    u32 foreign_count;
#endif
} NDSPreviewResident;

/* A pack kind is an original's fkind (0-11) or, in P4 builds, a Remix
 * content's NDS_P4_SEL_BASE + content (scripts/p4/p4_preview_pack.py): the
 * VS character select's preview of that content. Its resident row follows
 * the twelve, and its FTData is the content's own. */
#define NDS_PREVIEW_P4_KINDS (NDS_P4_CONTENT_LIMIT - 1u)
static NDSPreviewResident sNdsPreviewResidents[12u + NDS_PREVIEW_P4_KINDS];

static s32 ndsPreviewKindIndex(s32 kind)
{
    if ((kind >= 0) && (kind < 12))
    {
        return kind;
    }
    if ((kind > 0) && (ndsP4Fighter(ndsP4SelContent((u32)kind)) != NULL))
    {
        return 12 + (s32)ndsP4SelContent((u32)kind) - 1;
    }
    return -1;
}

static FTData *ndsPreviewKindData(s32 kind)
{
    if (ndsP4SelContent((u32)kind) != 0u)
    {
        const NDSP4Fighter *f = ndsP4Fighter(ndsP4SelContent((u32)kind));

        return (f != NULL) ? f->data : NULL;
    }
    return dFTManagerDataFiles[kind];
}
volatile u32 gNdsPreviewPackLoadCount;
volatile u32 gNdsPreviewPackDataBytes;
volatile u32 gNdsPreviewPackFailure;
volatile u32 gNdsPreviewPackFailureKind;
#if NDS_COMPACT_BATTLE_FIGHTERS
volatile u32 gNdsBattleCoreExternPatchCount;
volatile u32 gNdsBattleCoreExternLoadCount;
volatile u32 gNdsBattleCoreExternFailure;
volatile u32 gNdsBattleCoreForeignImageBytes;
volatile u32 gNdsBattleCoreForeignImageRows;
volatile u32 gNdsBattleCoreForeignImageLoadCount;
#define NDS_BATTLE_EXTERN_MAGIC 0x31584542u
#define NDS_BATTLE_EXTERN_VERSION 3u
#define NDS_BATTLE_EXTERN_MAX 24u
/* A row's target for a Main word that pointed past its file on the N64 (Remix
 * kept a parent's offsets: p4_preview_pack.py): the file loads, as the
 * source's extern closure loaded it, and the word stays NULL. */
#define NDS_BATTLE_EXTERN_LOAD_ONLY 0xFFFFu
typedef struct NDSBattleExternHeader {
    u32 magic;
    u16 version;
    u16 count;
    u32 foreign_count;
    u32 foreign_bytes;
    u32 sum;                    /* nds_word_sum.h: ndsBattleExternRead */
    u32 reserved;
} NDSBattleExternHeader;
typedef struct NDSBattleExternRow {
    u16 slot;
    u16 dep_asset;
    u16 target_offset;
} NDSBattleExternRow;
_Static_assert(sizeof(NDSBattleExternHeader) == 24u, "battle extern header ABI");
_Static_assert(sizeof(NDSBattleExternRow) == 6u, "battle extern row ABI");
#endif

static s32 ndsPreviewRange(u32 offset, u32 bytes, u32 total)
{
    return (offset <= total) && (bytes <= total - offset);
}

typedef struct NDSPreviewPackLoad NDSPreviewPackLoad;
static const NDSPreviewHalfHeader *ndsPreviewHalfTable(const NDSPreviewPackLoad *load);

static const NDSPreviewPackSection *ndsPreviewSection(
    const NDSRelocLoadedFile *loaded, const NDSPreviewResident **out_resident)
{
    const NDSPreviewResident *resident;
    u32 kind;
    if ((loaded == NULL) || (loaded->reserved[0] == 0u))
    {
        return NULL;
    }
    kind = loaded->reserved[0] - 1u;
    if ((ndsPreviewKindIndex((s32)kind) < 0) ||
        (loaded->reserved[1] >= NDS_PREVIEW_PACK_MAX_SECTIONS))
    {
        return NULL;
    }
    resident = &sNdsPreviewResidents[ndsPreviewKindIndex((s32)kind)];
    if ((resident->generation != sNdsRelocSceneGeneration) ||
        (loaded->owner_generation != sNdsRelocSceneGeneration))
    {
        return NULL;
    }
    if (out_resident != NULL) { *out_resident = resident; }
    return &resident->sections[loaded->reserved[1]];
}

static s32 ndsPreviewFileOffset(const NDSRelocLoadedFile *loaded,
                               u32 source_offset, u32 size, u32 *out_offset)
{
    const NDSPreviewResident *resident;
    const NDSPreviewPackSection *section = ndsPreviewSection(loaded, &resident);
    u32 i;
    if (section == NULL)
    {
        if (loaded->reserved[0] != 0u) { return FALSE; }
        if (!ndsPreviewRange(source_offset, size, loaded->data_size)) { return FALSE; }
        *out_offset = source_offset;
        return TRUE;
    }
    if ((size != 0u) &&
        ((resident->sorted_sections & (1u << loaded->reserved[1])) != 0u))
    {
        /* Ascending, non-overlapping spans: only the last span starting at or
         * before the offset can hold it, which is the one the scan below
         * would find (P2-2p8, 2026-10-06: a lean materialization maps every
         * image delta, ~750 cycles a scan on a battle core pack). */
        const NDSPreviewPackSpan *spans = &resident->spans[section->first_span];
        u32 lo = 0u;
        u32 hi = section->span_count;

        while (lo < hi)
        {
            const u32 mid = (lo + hi) >> 1;

            if (spans[mid].source_offset <= source_offset)
            {
                lo = mid + 1u;
            }
            else
            {
                hi = mid;
            }
        }
        if (lo != 0u)
        {
            const NDSPreviewPackSpan *span = &spans[lo - 1u];

            if (ndsPreviewRange(source_offset - span->source_offset, size,
                                span->data_bytes))
            {
                *out_offset = span->data_offset + source_offset -
                    span->source_offset;
                return TRUE;
            }
        }
        return FALSE;
    }
    for (i = 0u; i < section->span_count; i++)
    {
        const NDSPreviewPackSpan *span = &resident->spans[section->first_span + i];
        if ((source_offset >= span->source_offset) &&
            ndsPreviewRange(source_offset - span->source_offset, size, span->data_bytes))
        {
            *out_offset = span->data_offset + source_offset - span->source_offset;
            return TRUE;
        }
    }
    return FALSE;
}

static u32 ndsRelocNativeSourceSize(const NDSRelocLoadedFile *loaded)
{
    const NDSPreviewResident *resident;
    const NDSPreviewPackSection *section = ndsPreviewSection(loaded, &resident);
    if ((section == NULL) && (loaded->reserved[0] != 0u)) { return 0u; }
    if ((section != NULL) && (loaded->reserved[1] == 1u))
    {
        return resident->model_source_bytes;
    }
    return (section != NULL) ? section->source_bytes : loaded->data_size;
}

static u32 ndsRelocNativeRootOffset(const NDSRelocLoadedFile *loaded, const Gfx *dl)
{
    const NDSPreviewPackSection *section = ndsPreviewSection(loaded, NULL);
    u32 offset = (u32)((uintptr_t)dl - (uintptr_t)loaded->data);
    if ((section == NULL) && (loaded->reserved[2] != 0u))
    {
        /* A compact polygon model: its display lists are the same identity
         * cells, ahead of the joint tree (ndsRelocCompactModelProbe). */
        u32 cells = (u32)loaded->compact_lo + NDS_RELOC_COMPACT_MODEL_HEADER;

        if ((offset >= cells) && (offset < loaded->compact_hi) &&
            (((offset - cells) & 7u) == 0u) &&
            (ndsRelocReadNative32(dl) == 0xdf000000u))
        {
            return ndsRelocReadNative32((const u8 *)dl + 4u);
        }
        return offset;
    }
    if (section == NULL) { return loaded->reserved[0] ? UINT32_MAX : offset; }
    if ((offset < section->roots_offset) ||
        (((offset - section->roots_offset) & 7u) != 0u) ||
        ((offset - section->roots_offset) / 8u >= section->root_count) ||
        (ndsRelocReadNative32(dl) != 0xdf000000u))
    {
        return UINT32_MAX;
    }
    return ndsRelocReadNative32((const u8 *)dl + 4u);
}

const void *ndsRelocNativeRootAddress(const void *base, u32 root_offset)
{
    NDSRelocLoadedFile *loaded;
    const NDSPreviewPackSection *section;
    u32 i;

    if (base == NULL)
    {
        return NULL;
    }
    loaded = ndsRelocFindLoadedFileByData((void *)base);
    if ((loaded != NULL) && (loaded->reserved[2] != 0u))
    {
        return ndsRelocLoadedFileTarget(loaded, root_offset);
    }
    if ((loaded == NULL) || (loaded->reserved[0] == 0u))
    {
        return (const u8 *)base + root_offset;
    }
    section = ndsPreviewSection(loaded, NULL);
    if (section == NULL)
    {
        return NULL;
    }
    for (i = 0u; i < section->root_count; i++)
    {
        const u8 *cell = (const u8 *)base + section->roots_offset + (i * 8u);

        if ((ndsRelocReadNative32(cell) == 0xdf000000u) &&
            (ndsRelocReadNative32(cell + 4u) == root_offset))
        {
            return cell;
        }
    }
    return NULL;
}

/* The character selects whose one-fighter previews load from the preview
 * packs: VS, the 1P game, and the two bonus practice selects, which show the
 * same preview (mnplayers1pbonus.c) and loaded every fighter's full files
 * without it. */
static u32 ndsRelocSceneShowsPreviewFighter(void)
{
    u8 scene = gSCManagerSceneData.scene_curr;

    return ((scene == nSCKind1PGamePlayers) || (scene == nSCKindPlayersVS) ||
#if NDS_1P_GAME && NDS_MENU_SHELL
            /* P7 C4: the training select is the native VS screen. */
            (scene == nSCKindPlayers1PTraining) ||
#endif
            (scene == nSCKind1PBonus1Players) ||
            (scene == nSCKind1PBonus2Players)) ? TRUE : FALSE;
}

/* Pack bytes are words swapped to native order at load (NDS_FPC_STATE_READ),
 * so a texture's byte i sits at i ^ 3: the layout the texture converter
 * reads (NDS_RENDERER_TEXTURE_DATA_O2R_WORD_SWAPPED). */
static void ndsPreviewHalfUpsample(u8 *dst, const u8 *src, u32 w, u32 h,
                                   u32 siz)
{
    u32 half_w = w >> 1;
    u32 x;
    u32 y;

    if (siz == 0u)
    {
        /* 4-bit: an even destination texel and the next share one byte and
         * one source texel. */
        for (y = 0u; y < h; y++)
        {
            u32 row = (y >> 1) * half_w;

            for (x = 0u; x < w; x += 2u)
            {
                u32 si = row + (x >> 1);
                u32 sb = src[(si >> 1) ^ 3u];
                u32 v = ((si & 1u) != 0u) ? (sb & 0xfu) : (sb >> 4);

                dst[((y * w + x) >> 1) ^ 3u] = (u8)((v << 4) | v);
            }
        }
        return;
    }
    {
        u32 bpp = (siz == 1u) ? 1u : 2u;

        for (y = 0u; y < h; y++)
        {
            u32 row = (y >> 1) * half_w;

            for (x = 0u; x < w; x++)
            {
                u32 si = (row + (x >> 1)) * bpp;
                u32 di = (y * w + x) * bpp;
                u32 b;

                for (b = 0u; b < bpp; b++)
                {
                    dst[(di + b) ^ 3u] = src[(si + b) ^ 3u];
                }
            }
        }
    }
}

/* The texture converter's source for `ptr`: a P4 battle pack's half-resolution
 * material frame comes back repeated to its full size in one of the pack's
 * two scratch frames (alternating, for a texel-0/texel-1 pair); anything else
 * is `ptr`. Only a conversion (a texture-cache miss) asks. */
const void *ndsRelocPreviewHalfResSource(const void *ptr)
{
    static u32 toggle;
    NDSRelocLoadedFile *loaded;
    const NDSPreviewResident *resident;
    const NDSPreviewHalfRow *rows;
    u32 offset;
    u32 lo;
    u32 hi;

    if (ptr == NULL)
    {
        return ptr;
    }
    loaded = ndsRelocFindLoadedFileContaining(ptr, 1u);
    if ((loaded == NULL) || (ndsPreviewSection(loaded, &resident) == NULL) ||
        (resident->half == NULL))
    {
        return ptr;
    }
    offset = (u32)((const u8 *)ptr - resident->half_base);
    rows = (const NDSPreviewHalfRow *)(resident->half + 1);
    lo = 0u;
    hi = resident->half->count;
    while (lo < hi)
    {
        u32 mid = (lo + hi) >> 1;

        if (rows[mid].data_offset < offset)
        {
            lo = mid + 1u;
        }
        else
        {
            hi = mid;
        }
    }
    if ((lo >= resident->half->count) || (rows[lo].data_offset != offset))
    {
        return ptr;
    }
    {
        u8 *dst = resident->half_base + resident->half->scratch_offset +
            ((toggle & 1u) * resident->half->scratch_bytes);

        toggle++;
        ndsPreviewHalfUpsample(dst, (const u8 *)ptr, rows[lo].size >> 16,
                               rows[lo].size & 0xffffu, rows[lo].siz);
        return dst;
    }
}

const void *ndsRelocNativeAssetAddress(const void *base, u32 offset)
{
    NDSRelocLoadedFile *loaded;
    u32 mapped;
    if ((ndsRelocSceneShowsPreviewFighter() == FALSE)
#if NDS_COMPACT_BATTLE_FIGHTERS
        && (ndsRelocUseBattleCoreFighterData() == FALSE)
#endif
       )
    {
        return (const u8 *)base + offset;
    }
    loaded = ndsRelocFindLoadedFileByData((void *)base);
    if ((loaded == NULL) || (loaded->reserved[0] == 0u))
    {
        return (const u8 *)base + offset;
    }
    if (ndsPreviewFileOffset(loaded, offset, 1u, &mapped) == FALSE) { return NULL; }
    return (const u8 *)base + mapped;
}

NDS_COLD const void *ndsRelocNativeForeignImageAddress(const void *base, u32 asset_id,
                                             u32 offset)
{
    NDSRelocLoadedFile *owner = ndsRelocFindLoadedFileByData((void *)base);
    NDSRelocLoadedFile *foreign;
    u32 mapped;
    if ((base == NULL) || (owner == NULL) ||
        (owner->owner_generation != sNdsRelocSceneGeneration) ||
        (owner->owner_scene != (u32)gSCManagerSceneData.scene_curr)) { return NULL; }
    if (owner->reserved[0] != 0u)
    {
#if NDS_COMPACT_BATTLE_FIGHTERS
        const NDSPreviewResident *resident;
        u32 i;
        if (ndsPreviewSection(owner, &resident) == NULL) { return NULL; }
        for (i = 0u; i < resident->foreign_count; i++)
        {
            const NDSBattleForeignImageRow *row = &resident->foreign_images[i];
            if ((row->asset_id == asset_id) && (offset >= row->source_offset) &&
                ndsPreviewRange(offset - row->source_offset, 1u, row->data_bytes))
            {
                const u8 *data = (const u8 *)(resident->foreign_images +
                                            resident->foreign_count);
                return data + row->data_offset + offset - row->source_offset;
            }
        }
#endif
        /* Never let a missing private span borrow a different fighter's bank.
         * P4 S8: a power's Remix hat textures are their own file, loaded for
         * the match (ndsP4KirbyMatchData), not any fighter's bank. */
        if (ndsP4KirbyHatTextureAsset(asset_id) == FALSE)
        {
            return NULL;
        }
    }
    foreign = ndsRelocFindLoadedFileByAsset(asset_id);
    if ((foreign == NULL) || (foreign->data == NULL) ||
        (foreign->owner_generation != sNdsRelocSceneGeneration) ||
        (foreign->owner_scene != (u32)gSCManagerSceneData.scene_curr) ||
        !ndsPreviewFileOffset(foreign, offset, 1u, &mapped)) { return NULL; }
    return (const u8 *)foreign->data + mapped;
}

/* THE RENDERER'S DECLINE WITNESS, REPUBLISHED WHERE IT SURVIVES THE LINK.
 *
 * Reason 20 is "a packed preview reached the draw with no native owner", so
 * the renderer's own decline words are the entire explanation -- and they are
 * write-only diagnostics, which `--gc-sections` discards even with
 * `__attribute__((used))`: `used` keeps a symbol inside its object, not its
 * section through the link. On 2026-09-21 that made gdb resolve four freshly
 * added witness names to one stale word. Reading them here is what keeps them:
 * the read comes from surviving code, so the linker keeps the sections, and
 * the copy lands in an array this terminal function writes. */
extern volatile u32 gNdsFtrDeclineStage;
extern volatile u32 gNdsFtrDeclineDisplayListClause;
extern volatile u32 gNdsFtrDeclineDisplayListAsset;
extern volatile u32 gNdsFtrDeclineDisplayListExpected;
extern volatile u32 gNdsFtrDeclineDisplayListOwnerAsset;
__attribute__((used)) volatile u32 gNdsPreviewPackHaltDecline[5];

/* The reasons that say the file, or the fighter's guard poses, are not there or
 * not what was built. */
#define NDS_PREVIEW_HALT_FILE ((1u << 2) | (1u << 3) | (1u << 4) | (1u << 6) | \
                               (1u << 7) | (1u << 13) | (1u << 14) | (1u << 15))

static __attribute__((noinline, noreturn)) void ndsPreviewPackLoadHalt(u32 reason, u32 kind)
{
    gNdsPreviewPackFailure = reason;
    gNdsPreviewPackFailureKind = kind;
    gNdsRelocAssetFormatFailCount++;
    gNdsPreviewPackHaltDecline[0] = gNdsFtrDeclineStage;
    gNdsPreviewPackHaltDecline[1] = gNdsFtrDeclineDisplayListClause;
    gNdsPreviewPackHaltDecline[2] = gNdsFtrDeclineDisplayListAsset;
    gNdsPreviewPackHaltDecline[3] = gNdsFtrDeclineDisplayListExpected;
    gNdsPreviewPackHaltDecline[4] = gNdsFtrDeclineDisplayListOwnerAsset;
    /* Everything a debugger wants at this halt was written in the frames just
     * before it and is still sitting dirty in the data cache; the spin below
     * never writes again, so those lines are never evicted and every witness
     * reads back as whatever was last in that line. That is how the renderer's
     * stage-2 decline witness came back as four copies of one stale word
     * (2026-09-21). The halt is terminal -- flushing once here costs nothing
     * and makes every counter that explains it readable. */
    DC_FlushAll();
    if (((NDS_PREVIEW_HALT_FILE >> reason) & 1u) != 0u) { ndsCardStop(); }
    for (;;) { __asm__ volatile("nop"); }
}

/* Require complete, disjoint sections and bounded remaps before publishing
 * anything to FTData. The sums catch payloads that are not what was built. */
static s32 ndsPreviewValidateSections(const NDSPreviewPackHeader *header,
                                      const NDSPreviewPackSection *sections)
{
    u32 i;
    u32 end = 0u;
    for (i = 0u; i < header->section_count; i++)
    {
        const NDSPreviewPackSection *s = &sections[i];
        u32 j;
        if ((s->data_bytes == 0u) || ((s->data_offset | s->data_bytes) & 3u) ||
            ((s->data_offset & 15u) != 0u) || (s->data_offset < end) ||
            !ndsPreviewRange(s->data_offset, s->data_bytes, header->data_bytes) ||
            !ndsPreviewRange(s->first_span, s->span_count, header->span_count) ||
            (s->source_bytes == 0u) || (s->root_count > s->data_bytes / 8u) ||
            !ndsPreviewRange(s->roots_offset, s->root_count * 8u, s->data_bytes) ||
            ((i != 1u) && (s->root_count != 0u || s->roots_offset != 0u)) ||
            ((i == 1u) && (s->root_count == 0u ||
                s->roots_offset + s->root_count * 8u != s->data_bytes)))
        {
            return FALSE;
        }
        for (j = 0u; j < i; j++)
        {
            if (sections[j].asset_id == s->asset_id) { return FALSE; }
        }
        end = s->data_offset + s->data_bytes;
    }
    return (sections[0].asset_id == header->main_asset_id) &&
           (sections[1].asset_id == header->model_asset_id) &&
           (end == header->data_bytes);
}

static s32 ndsPreviewSectionContains(const NDSPreviewPackSection *sections,
                                     u32 count, u32 offset, u32 size)
{
    u32 i;
    for (i = 0u; i < count; i++)
    {
        if ((offset >= sections[i].data_offset) &&
            ndsPreviewRange(offset - sections[i].data_offset, size, sections[i].data_bytes))
        {
            return TRUE;
        }
    }
    return FALSE;
}

void ndsFsLock(void);
void ndsFsUnlock(void);

/* One pack on its way in. Nothing is published before its whole closure is
 * relocated, registered and normalized. */
struct NDSPreviewPackLoad {
    FILE *file;
    u8 *data;
    NDSPreviewPackSection *sections;
    NDSPreviewPackSpan *spans;
    u32 allocation;
    u32 data_bytes;
    u32 fixup_count;
    u32 span_count;
    u32 data_sum;
    u32 fixup_sum;
    u32 span_sum;
    u32 model_source_bytes;
    u32 half_offset;
    u8 section_count;
    u8 is_battle_pack;
};

/* The loaded pack's half-resolution table, checked once at REGISTER: rows
 * ascending, each half image and the two frames of scratch inside the data.
 * NULL when the pack has none (or a malformed one, which then draws its
 * frames as stored rather than reading past them). */
static const NDSPreviewHalfHeader *ndsPreviewHalfTable(const NDSPreviewPackLoad *load)
{
    const NDSPreviewHalfHeader *half;
    const NDSPreviewHalfRow *rows;
    u32 previous = 0u;
    u32 i;

    if ((load == NULL) || (load->half_offset == 0u) ||
        !ndsPreviewRange(load->half_offset, sizeof(*half), load->data_bytes))
    {
        return NULL;
    }
    half = (const NDSPreviewHalfHeader *)(load->data + load->half_offset);
    if ((half->magic != NDS_PREVIEW_HALF_MAGIC) || (half->count == 0u) ||
        (half->scratch_bytes == 0u) ||
        (half->scratch_bytes > NDS_PREVIEW_HALF_MAX_BYTES) ||
        ((half->scratch_offset | half->scratch_bytes) & 3u) ||
        !ndsPreviewRange(load->half_offset + sizeof(*half),
                         half->count * sizeof(*rows), load->data_bytes) ||
        !ndsPreviewRange(half->scratch_offset, 2u * half->scratch_bytes,
                         load->data_bytes))
    {
        return NULL;
    }
    rows = (const NDSPreviewHalfRow *)(half + 1);
    for (i = 0u; i < half->count; i++)
    {
        u32 w = rows[i].size >> 16;
        u32 h = rows[i].size & 0xffffu;
        u32 full;

        if ((rows[i].siz > 2u) || (w < 8u) || (h < 8u) || ((w | h) & 1u) ||
            ((i != 0u) && (rows[i].data_offset <= previous)))
        {
            return NULL;
        }
        full = (w * h * (4u << rows[i].siz)) / 8u;
        if ((full > half->scratch_bytes) ||
            !ndsPreviewRange(rows[i].data_offset, full / 4u, load->data_bytes))
        {
            return NULL;
        }
        previous = rows[i].data_offset;
    }
    return half;
}

/* A content's low-detail pack (battle/<kind>.fpc): in a battle of three or
 * four fighters and on its Results podium. */
static sb32 ndsRelocPreviewP4LowPack(s32 fkind)
{
    return ((ndsP4SelContent((u32)fkind) != 0u) &&
            ((ndsP4LowDetailBattle() != FALSE) ||
             (ndsP4LowDetailResults() != FALSE))) ? TRUE : FALSE;
}

/* Opens the pack `fkind` has in this scene and takes its memory. FALSE: none
 * here, the source loader runs; TRUE: resident already; 2: opened. */
static s32 ndsRelocPreviewFighterLoadBegin(s32 fkind, NDSPreviewPackLoad *load)
{
    NDSPreviewPackHeader header;
    NDSPreviewPackSection sections[NDS_PREVIEW_PACK_MAX_SECTIONS];
    FTData *fighter;
    FILE *file;
    char preview_path[] = "nitro:/fighters/preview/00.fpc";
#if NDS_COMPACT_BATTLE_FIGHTERS
    char battle_path[] = "nitro:/fighters/battle/00.fpc";
#endif
    char *path = preview_path;
    u32 digit_at = sizeof("nitro:/fighters/preview/") - 1u;
    s32 is_battle_pack = FALSE;
    long file_size;
    u64 expected_size;

    if (((ndsRelocSceneShowsPreviewFighter() == FALSE)
#if NDS_COMPACT_BATTLE_FIGHTERS
         && (ndsRelocUseBattleCoreFighterData() == FALSE)
#endif
        ) ||
        (ndsPreviewKindIndex(fkind) < 0)) { return FALSE; }
#if NDS_1P_GAME
    /* Giant DK's stage. GDonkeyMain's extern tree names DonkeyModel, and the
     * relocator resolves those externs by SOURCE offset. A compact DK pack
     * (a DK player or ally) publishes DonkeyModel re-laid-out by its spans,
     * so Giant DK's commonparts pointed into the wrong bytes and its
     * construction faulted in lbCommonSetupFighterPartsDObjs (walk cwalk39,
     * reproduced with ally 0 forced to DK). DK loads its full files here. */
    if ((fkind == nFTKindDonkey) &&
        (gSCManagerSceneData.scene_curr == nSCKind1PGame) &&
        (gSCManagerSceneData.spgame_stage == (u8)nSC1PGameStageDonkey))
    {
        return FALSE;
    }
#endif
    fighter = ndsPreviewKindData(fkind);
    if ((fighter == NULL) || (fighter->p_file_main == NULL) ||
        (fighter->p_file_model == NULL)) { ndsPreviewPackLoadHalt(1u, fkind); }

    if (*fighter->p_file_main != NULL) { return TRUE; }

    /* The roster index is two decimal digits. Pulling in snprintf here
     * retained newlib's floating-point formatter for this integer-only path. */
#if NDS_COMPACT_BATTLE_FIGHTERS
    if ((ndsRelocUseBattleCoreFighterData() != FALSE) && (fkind < 12))
    {
        path = battle_path;
        digit_at = sizeof("nitro:/fighters/battle/") - 1u;
        is_battle_pack = TRUE;
    }
    /* S15: a content in a battle of three or four fighters draws only its
     * low detail, close-ups included, so it loads the pack without the data
     * only the high detail reads (p4_preview_pack.py --battle-out). Its Main
     * is the select pack's: the same manifest restores its externs. */
    else if (ndsRelocPreviewP4LowPack(fkind) != FALSE)
    {
        path = battle_path;
        digit_at = sizeof("nitro:/fighters/battle/") - 1u;
    }
#endif
    path[digit_at] = '0' + (u32)fkind / 10u;
    path[digit_at + 1u] = '0' + (u32)fkind % 10u;
    file = fopen(path, "rb");
    if (file == NULL) { ndsPreviewPackLoadHalt(2u, fkind); }
    if (fseek(file, 0, SEEK_END) != 0) { ndsPreviewPackLoadHalt(3u, fkind); }
    file_size = ftell(file);
    if ((file_size < (long)sizeof(header)) || (fseek(file, 0, SEEK_SET) != 0) ||
        (fread(&header, 1u, sizeof(header), file) != sizeof(header)))
    {
        ndsPreviewPackLoadHalt(3u, fkind);
    }
    expected_size = sizeof(header) + (u64)header.section_count * sizeof(sections[0]) +
        header.data_bytes + (u64)header.fixup_count * sizeof(NDSPreviewPackFixup) +
        (u64)header.span_count * sizeof(NDSPreviewPackSpan);
    if ((header.magic != NDS_PREVIEW_PACK_MAGIC) ||
        (header.version != NDS_PREVIEW_PACK_VERSION) || (header.fkind != (u32)fkind) ||
        (header.section_count < 2u) || (header.section_count > ARRAY_COUNT(sections)) ||
        (header.main_asset_id != ndsRelocAssetIDForToken((u32)fighter->file_main_id)) ||
        (header.model_asset_id != ndsRelocAssetIDForToken((u32)fighter->file_model_id)) ||
        (header.file_bytes != (u32)file_size) || (expected_size != (u32)file_size) ||
        (header.model_source_bytes == 0u) || (header.reserved != 0u) ||
        ((header.reserved_tail & 3u) != 0u) ||
        (header.reserved_tail >= header.data_bytes) ||
        (header.data_bytes & 3u) ||
        (sNdsRelocLoadedFileCount + header.section_count > NDS_RELOC_LOADED_FILE_CAPACITY) ||
        (fread(sections, sizeof(sections[0]), header.section_count, file) != header.section_count) ||
        !ndsPreviewValidateSections(&header, sections))
    {
        ndsPreviewPackLoadHalt(4u, fkind);
    }
    if (header.model_source_bytes > sections[1].source_bytes)
    {
        ndsPreviewPackLoadHalt(4u, fkind);
    }
    /* Metadata is smaller than its bytes on disk; the file-size equality above
     * proves this addition cannot overflow the positive signed file length. */
    load->allocation = header.data_bytes +
        header.section_count * sizeof(sections[0]) +
        header.span_count * sizeof(NDSPreviewPackSpan);
    load->data = ndsSceneAssetAlloc(load->allocation, 16u);
    if (load->data == NULL) { ndsPreviewPackLoadHalt(5u, fkind); }
    load->file = file;
    load->data_bytes = header.data_bytes;
    load->fixup_count = header.fixup_count;
    load->span_count = header.span_count;
    load->data_sum = header.data_sum;
    load->fixup_sum = header.fixup_sum;
    load->span_sum = header.span_sum;
    load->model_source_bytes = header.model_source_bytes;
    load->half_offset = header.reserved_tail;
    load->section_count = (u8)header.section_count;
    load->is_battle_pack = (u8)((is_battle_pack != FALSE) ? 1u : 0u);
    load->sections = (NDSPreviewPackSection *)(load->data + header.data_bytes);
    memcpy(load->sections, sections, header.section_count * sizeof(sections[0]));
    load->spans = (NDSPreviewPackSpan *)(load->sections + header.section_count);
    return 2;
}

/* The payload: its words to native order, its pointers relocated, and the span
 * map behind it. 0, or the reason of the halt when it is not what was built. */
static u32 ndsPreviewPackLoadOnce(NDSPreviewPackLoad *load)
{
    NDSPreviewPackFixup batch[32];
    u64 sum = 0u;
    u32 done;
    u32 i;

    if ((fread(load->data, 1u, load->data_bytes, load->file) != load->data_bytes) ||
        (ndsWordSumValue(ndsWordSumTurn(0u, load->data, load->data_bytes / 4u)) !=
         load->data_sum))
    {
        return 15u;
    }
    for (done = 0u; done < load->fixup_count;)
    {
        u32 count = load->fixup_count - done;

        if (count > ARRAY_COUNT(batch)) { count = ARRAY_COUNT(batch); }
        if (fread(batch, sizeof(batch[0]), count, load->file) != count)
        {
            return 6u;
        }
        sum = ndsWordSumAdd(sum, batch, count * 2u);
        for (i = 0u; i < count; i++)
        {
            const NDSPreviewPackFixup *pair = &batch[i];

            if ((pair->slot_offset & 3u) ||
                !ndsPreviewSectionContains(load->sections, load->section_count,
                                           pair->slot_offset, 4u) ||
                ((pair->target_offset != NDS_PREVIEW_PACK_NULL) &&
                 !ndsPreviewSectionContains(load->sections, load->section_count,
                                            pair->target_offset, 1u)))
            {
                return 6u;
            }
            ndsRelocWriteNativePointer(load->data + pair->slot_offset,
                (pair->target_offset == NDS_PREVIEW_PACK_NULL) ?
                    NULL : load->data + pair->target_offset);
        }
        done += count;
    }
    if (ndsWordSumValue(sum) != load->fixup_sum)
    {
        return 6u;
    }
    if ((fread(load->spans, sizeof(load->spans[0]), load->span_count,
               load->file) != load->span_count) ||
        (ndsWordSumValue(ndsWordSumAdd(0u, load->spans, load->span_count * 3u)) !=
         load->span_sum))
    {
        return 7u;
    }
    return 0u;
}

/* Once more, from its data on, when it is not right. */
static void ndsPreviewPackLoadRead(NDSPreviewPackLoad *load, s32 fkind)
{
    const long data_at = ftell(load->file);
    u32 reason = ndsPreviewPackLoadOnce(load);

    if ((reason != 0u) && (fseek(load->file, data_at, SEEK_SET) == 0))
    {
        ndsAudioStorageForget();
        reason = ndsPreviewPackLoadOnce(load);
    }
    if (reason != 0u)
    {
        ndsPreviewPackLoadHalt(reason, (u32)fkind);
    }
    fclose(load->file);
}

static void ndsPreviewPackLoadRegister(const NDSPreviewPackLoad *load, s32 fkind)
{
    NDSPreviewResident *const resident =
        &sNdsPreviewResidents[ndsPreviewKindIndex(fkind)];
    NDSRelocAssetHeader reloc_header;
    NDSRelocLoadedFile *records[NDS_PREVIEW_PACK_MAX_SECTIONS];
    u32 i;

    resident->model_source_bytes = load->model_source_bytes;
#if NDS_COMPACT_BATTLE_FIGHTERS
    resident->foreign_images = NULL;
    resident->foreign_count = 0u;
#endif
    resident->sections = load->sections;
    resident->spans = load->spans;
    resident->half_base = load->data;
    resident->half = ndsPreviewHalfTable(load);
    resident->generation = sNdsRelocSceneGeneration;
    resident->sorted_sections = 0u;
    for (i = 0u; i < load->section_count; i++)
    {
        const NDSPreviewPackSection *s = &load->sections[i];
        u32 sorted = 1u;
        u32 j;

        for (j = 0u; j < s->span_count; j++)
        {
            const NDSPreviewPackSpan *span = &load->spans[s->first_span + j];

            if ((j != 0u) &&
                ((span[-1].source_offset > span->source_offset) ||
                 (span[-1].data_bytes >
                  span->source_offset - span[-1].source_offset)))
            {
                sorted = 0u;
            }

            if (!ndsPreviewRange(span->source_offset, span->data_bytes,
                                 s->source_bytes) ||
                !ndsPreviewRange(span->data_offset, span->data_bytes,
                                 s->data_bytes))
            {
                ndsPreviewPackLoadHalt(8u, (u32)fkind);
            }
        }
        if ((sorted != 0u) && (i < 32u))
        {
            resident->sorted_sections |= 1u << i;
        }
        if (ndsRelocFindLoadedFileByAsset(s->asset_id) != NULL)
        {
            ndsPreviewPackLoadHalt(9u, (u32)fkind);
        }
        memset(&reloc_header, 0, sizeof(reloc_header));
        reloc_header.file_id = s->asset_id;
        reloc_header.data_size = s->data_bytes;
        reloc_header.reloc_intern_offset = reloc_header.reloc_extern_offset = 0xffffu;
        records[i] = ndsRelocRegisterLoadedFile(s->asset_id, 0u,
                                                load->data + s->data_offset,
                                                &reloc_header);
        if (records[i] == NULL) { ndsPreviewPackLoadHalt(10u, (u32)fkind); }
        records[i]->internal_fixups_applied = TRUE;
        records[i]->external_fixups_applied = TRUE;
        records[i]->reserved[0] = (u8)(fkind + 1);
        records[i]->reserved[1] = (u8)i;
    }
    if (ndsRelocNormalizeFighterAttributesFile(records[0]) == FALSE)
    {
        ndsPreviewPackLoadHalt(11u, (u32)fkind);
    }
    for (i = 0u; i < load->section_count; i++)
    {
        if (ndsRelocNormalizeBattleInterfaceSprites(records[i]) == FALSE)
        {
            ndsPreviewPackLoadHalt(12u, (u32)fkind);
        }
    }
    /* Main is byte-for-byte source-sized in FPC1, but generic preview
     * packing deliberately NULLs dependencies outside the compact sections.
     * For the migrated P2-2 fighters those nine ShieldPose externs are not
     * optional: the native guard package replaces them. Repoint the
     * generated source slots only after all generic normalization is
     * complete so no later byte-lane pass can reinterpret a native
     * pointer. */
#if NDS_COMPACT_BATTLE_FIGHTERS
    if ((load->is_battle_pack != 0u) &&
        (ndsShieldPosePatchCompactMain(
            fkind, records[0]->data, records[0]->data_size) < 0))
    {
        ndsPreviewPackLoadHalt(13u, (u32)fkind);
    }
#endif
}

static s32 ndsRelocLoadPreviewFighterUnlocked(s32 fkind)
{
    NDSPreviewPackLoad load;
    const s32 begun = ndsRelocPreviewFighterLoadBegin(fkind, &load);
    const FTData *fighter;

    if (begun != 2) { return begun; }
    ndsPreviewPackLoadRead(&load, fkind);
    ndsPreviewPackLoadRegister(&load, fkind);
    fighter = ndsPreviewKindData(fkind);
    *fighter->p_file_main = load.data + load.sections[0].data_offset;
    *fighter->p_file_model = load.data + load.sections[1].data_offset;
    gNdsPreviewPackLoadCount++;
    gNdsPreviewPackDataBytes += load.allocation;
    return 2; /* Newly loaded, so the source particle bank must be initialized. */
}

#if NDS_COMPACT_BATTLE_FIGHTERS
static s32 ndsBattleForeignImagesValid(const NDSBattleForeignImageRow *rows,
                                       u32 count, u32 bytes)
{
    u32 i;
    if ((count == 0u) != (bytes == 0u)) { return FALSE; }
    for (i = 0u; i < count; i++)
    {
        const NDSBattleForeignImageRow *row = &rows[i];
        u32 j;
        if ((row->reserved != 0u) || (row->data_bytes == 0u) ||
            ((row->source_offset | row->data_offset | row->data_bytes) & 3u) ||
            !ndsPreviewRange(row->data_offset, row->data_bytes, bytes) ||
            (row->data_bytes > UINT32_MAX - row->source_offset)) { return FALSE; }
        for (j = 0u; j < i; j++)
        {
            const NDSBattleForeignImageRow *other = &rows[j];
            if ((row->asset_id == other->asset_id) &&
                (row->source_offset < other->source_offset + other->data_bytes) &&
                (other->source_offset < row->source_offset + row->data_bytes) &&
                ((row->source_offset != other->source_offset) ||
                 (row->data_offset != other->data_offset) ||
                 (row->data_bytes != other->data_bytes))) { return FALSE; }
            if ((row->data_offset < other->data_offset + other->data_bytes) &&
                (other->data_offset < row->data_offset + row->data_bytes) &&
                ((row->data_offset != other->data_offset) ||
                 (row->data_bytes != other->data_bytes))) { return FALSE; }
        }
    }
    return TRUE;
}

/* The rows and the image bank behind the header, the images' words to native order
 * (texture readers take that, not the stored one). FALSE: not what was built. */
static s32 ndsBattleExternRead(FILE *file, const NDSBattleExternHeader *header,
                               NDSBattleExternRow *rows, NDSBattleForeignImageRow *images)
{
    const u32 map_words = header->foreign_count * (sizeof(images[0]) / 4u);
    u64 sum;

    memset(rows, 0, NDS_BATTLE_EXTERN_MAX * sizeof(rows[0]));
    if (fread(rows, sizeof(rows[0]), header->count, file) != header->count)
    {
        return FALSE;
    }
    sum = ndsWordSumAdd(0u, rows, (header->count * sizeof(rows[0]) + 3u) / 4u);
    if (images != NULL)
    {
        const u32 bytes = map_words * 4u + header->foreign_bytes;

        if (fread(images, 1u, bytes, file) != bytes)
        {
            return FALSE;
        }
        sum = ndsWordSumAdd(sum, images, map_words);
        sum = ndsWordSumTurn(sum, images + header->foreign_count,
                             header->foreign_bytes / 4u);
    }
    return (ndsWordSumValue(sum) == header->sum) ? TRUE : FALSE;
}

static __attribute__((noinline, noreturn)) void ndsBattleCoreExternHalt(s32 fkind)
{
    gNdsBattleCoreExternFailure++;
    ndsPreviewPackLoadHalt(14u, (u32)fkind);
}

/* A content's deferred entry row (nds_p4.h ndsP4DefersEntryDependency), kept
 * for the match whose heap generation wrote it. */
typedef struct NDSRelocDeferredEntry
{
    void *main_data;
    u32 generation;
    u16 slot;
    u16 dep_asset;
    u16 target_offset;
    u16 pad;
} NDSRelocDeferredEntry;
static NDSRelocDeferredEntry sNdsRelocDeferredEntries[NDS_P4_CONTENT_LIMIT];

NDS_COLD void *ndsRelocLoadDeferredEntryFile(u32 content, u32 keep_free)
{
    NDSRelocDeferredEntry *d;
    NDSRelocLoadedFile *main_loaded;
    NDSRelocLoadedFile *dep;
    u32 main_offset;
    u32 dep_offset;

    if (content >= NDS_P4_CONTENT_LIMIT)
    {
        return NULL;
    }
    d = &sNdsRelocDeferredEntries[content];
    if ((d->generation != gNdsTaskmanHeapGeneration + 1u) || (d->main_data == NULL))
    {
        return NULL;
    }
    main_loaded = ndsRelocFindLoadedFileByData(d->main_data);
    if (main_loaded == NULL)
    {
        return NULL;
    }
    sNdsRelocEnsureKeepFree = keep_free;
    dep = ndsRelocEnsureLoadedAsset(d->dep_asset);
    sNdsRelocEnsureKeepFree = 0u;
    if (dep == NULL)
    {
        return NULL;
    }
    /* The load may have compacted the loaded-file table (motion entries
     * retired, sNdsRelocLoadedFilesEpoch bumped), so the row the lookup above
     * returned can now hold another file: soak m6 (Crash, Lanky, Sheik,
     * Sonic on Yoshi's Island) wrote the Tails plane's pointer into
     * SonicSpecial1 + 8 -- the spring's anim_joints -- and left Main's slot
     * NULL. Find Main again. */
    main_loaded = ndsRelocFindLoadedFileByData(d->main_data);
    if (main_loaded == NULL)
    {
        return NULL;
    }
    ndsRelocAddStatusBufferFile(d->dep_asset, dep->data);
    if ((d->target_offset != NDS_BATTLE_EXTERN_LOAD_ONLY) &&
        (ndsPreviewFileOffset(main_loaded, d->slot, sizeof(void *), &main_offset) != FALSE) &&
        (ndsPreviewFileOffset(dep, d->target_offset, 1u, &dep_offset) != FALSE))
    {
        ndsRelocWriteNativePointer((u8 *)main_loaded->data + main_offset,
                                   (u8 *)dep->data + dep_offset);
    }
    d->generation = 0u;
    return dep->data;
}

NDS_COLD s32 ndsRelocPatchCompactBattleMainExterns(s32 fkind)
{
    NDSBattleExternHeader header;
    NDSBattleExternRow rows[NDS_BATTLE_EXTERN_MAX] __attribute__((aligned(4)));
    NDSRelocLoadedFile *main_loaded;
    NDSPreviewResident *resident;
    NDSBattleForeignImageRow *foreign_images = NULL;
    FILE *file;
    long file_bytes;
    u64 bank_bytes;
    u64 expected_bytes;
    u32 allocation;
    FTData *fighter;
    char battle_path[] = "nitro:/fighters/battle/00.ext";
    char *path = battle_path;
    u32 digit_at = sizeof("nitro:/fighters/battle/") - 1u;
    /* A P4 content's match loads its select-screen pack, whose manifest sits
     * beside it (scripts/p4/p4_preview_pack.py). */
    char preview_path[] = "nitro:/fighters/preview/00.ext";
    u32 i;

    if ((ndsPreviewKindIndex(fkind) < 0) ||
        (ndsRelocUseBattleCoreFighterData() == FALSE))
    {
        return FALSE;
    }
    if (fkind >= 12)
    {
        path = preview_path;
        digit_at = sizeof("nitro:/fighters/preview/") - 1u;
    }
    fighter = ndsPreviewKindData(fkind);
    if ((fighter == NULL) || (fighter->p_file_main == NULL) ||
        (*fighter->p_file_main == NULL))
    {
        ndsBattleCoreExternHalt(fkind);
    }
    main_loaded = ndsRelocFindLoadedFileByData(*fighter->p_file_main);
    if ((main_loaded == NULL) || (main_loaded->reserved[0] != (u8)(fkind + 1u)))
    {
        ndsBattleCoreExternHalt(fkind);
    }

    path[digit_at] = (char)('0' + ((u32)fkind / 10u));
    path[digit_at + 1u] = (char)('0' + ((u32)fkind % 10u));
    ndsFsLock();
    file = fopen(path, "rb");
    if ((file == NULL) || (fseek(file, 0, SEEK_END) != 0) ||
        ((file_bytes = ftell(file)) < 0) || (fseek(file, 0, SEEK_SET) != 0) ||
        (fread(&header, 1u, sizeof(header), file) != sizeof(header)) ||
        (header.magic != NDS_BATTLE_EXTERN_MAGIC) ||
        (header.version != NDS_BATTLE_EXTERN_VERSION) ||
        (header.count > NDS_BATTLE_EXTERN_MAX) || (header.reserved != 0u) ||
        ((header.foreign_bytes & 3u) != 0u))
    {
        ndsBattleCoreExternHalt(fkind);
    }
    bank_bytes = (u64)header.foreign_count * sizeof(*foreign_images) +
        header.foreign_bytes;
    expected_bytes = sizeof(header) + (u64)header.count * sizeof(rows[0]) + bank_bytes;
    if ((expected_bytes != (u64)file_bytes) || (bank_bytes > UINT32_MAX - 15u))
    {
        ndsBattleCoreExternHalt(fkind);
    }
    allocation = ((u32)bank_bytes + 15u) & ~15u;
    if (allocation != 0u)
    {
        foreign_images = syTaskmanMalloc(allocation, 16u);
        if (foreign_images == NULL)
        {
            ndsBattleCoreExternHalt(fkind);
        }
    }
    /* Once more when it is not right. */
    if (((ndsBattleExternRead(file, &header, rows, foreign_images) == FALSE) &&
         (ndsAudioStorageForget(),
          (fseek(file, (long)sizeof(header), SEEK_SET) != 0) ||
          (ndsBattleExternRead(file, &header, rows, foreign_images) == FALSE))) ||
        !ndsBattleForeignImagesValid(foreign_images, header.foreign_count,
                                    header.foreign_bytes))
    {
        ndsBattleCoreExternHalt(fkind);
    }
    fclose(file);
    ndsFsUnlock();
    resident = &sNdsPreviewResidents[ndsPreviewKindIndex(fkind)];
    resident->foreign_images = foreign_images;
    resident->foreign_count = header.foreign_count;
    gNdsBattleCoreForeignImageBytes += allocation;
    gNdsBattleCoreForeignImageRows += header.foreign_count;
    if (header.foreign_count != 0u) { gNdsBattleCoreForeignImageLoadCount++; }

    for (i = 0u; i < header.count; i++)
    {
        NDSRelocLoadedFile *dep;
        s32 was_loaded;
        u32 main_offset;
        u32 dep_offset;

        /* A dependency load below may compact the loaded-file table and move
         * Main's row (ndsRelocLoadDeferredEntryFile): find it for every row,
         * and patch through Main's data, which does not move. */
        main_loaded = ndsRelocFindLoadedFileByData(*fighter->p_file_main);
        if ((main_loaded == NULL) ||
            (ndsPreviewFileOffset(main_loaded, rows[i].slot, sizeof(void *),
                                  &main_offset) == FALSE))
        {
            ndsBattleCoreExternHalt(fkind);
        }
        /* A lab build's stand-in replaces the donor file: the source loader
         * would not load it either (ndsRelocNativeEntryOwnsDependency). */
        if ((fkind >= 12) &&
            (ndsP4LabSkipsDependency(main_loaded->asset_id, rows[i].dep_asset) != FALSE))
        {
            continue;
        }
        /* The content's native guard-pose package serves its nine guard
         * pointers (patched below); the raw ShieldPose file never loads. On
         * the Results podium nobody guards: the pointers stay NULL and the
         * package does not load either (ndsP4GuardPosesNeeded). */
        if ((fkind >= 12) && (ndsP4GuardPosesNeeded() == FALSE) &&
            (ndsShieldPoseNamesDependency(main_loaded->asset_id,
                                          rows[i].dep_asset) != FALSE))
        {
            continue;
        }
        if ((fkind >= 12) &&
            (ndsShieldPoseServesDependency(main_loaded->asset_id,
                                           rows[i].dep_asset) != FALSE))
        {
            continue;
        }
        /* An entry-only special file waits for the entry (nds_p4.h,
         * ndsP4EntryFileEnsure): this row is kept to load and patch then. */
        if ((fkind >= (s32)NDS_P4_SEL_BASE) &&
            ((u32)fkind - NDS_P4_SEL_BASE < NDS_P4_CONTENT_LIMIT) &&
            (ndsP4DefersEntryDependency((u32)fkind - NDS_P4_SEL_BASE,
                                        rows[i].dep_asset) != FALSE))
        {
            NDSRelocDeferredEntry *d =
                &sNdsRelocDeferredEntries[(u32)fkind - NDS_P4_SEL_BASE];

            d->main_data = main_loaded->data;
            d->slot = rows[i].slot;
            d->dep_asset = rows[i].dep_asset;
            d->target_offset = rows[i].target_offset;
            d->generation = gNdsTaskmanHeapGeneration + 1u;
            continue;
        }
        dep = ndsRelocFindLoadedFileByAsset(rows[i].dep_asset);
        was_loaded = (dep != NULL) ? TRUE : FALSE;
        dep = ndsRelocEnsureLoadedAsset(rows[i].dep_asset);
        if (dep != NULL)
        {
            /* BattleShip's Main extern closure populates the STATUS buffer;
             * later ftmanager publication is deliberately a lookup-only
             * lbRelocGetStatusBufferFile().  EnsureLoadedAsset owns the actual
             * DS load/finalize but does not create that source residency alias,
             * so publish the same numeric asset key after a successful load. */
            ndsRelocAddStatusBufferFile(rows[i].dep_asset, dep->data);
            if (was_loaded == FALSE)
            {
                gNdsBattleCoreExternLoadCount++;
            }
        }
        if ((dep == NULL) ||
            (ndsRelocFindStatusNode(sNdsRelocStatusBuffer,
                                    sNdsRelocStatusBufferCount,
                                    rows[i].dep_asset) != dep->data))
        {
            ndsBattleCoreExternHalt(fkind);
        }
        if (rows[i].target_offset == NDS_BATTLE_EXTERN_LOAD_ONLY)
        {
            continue;
        }
        if (ndsPreviewFileOffset(dep, rows[i].target_offset, 1u,
                                 &dep_offset) == FALSE)
        {
            ndsBattleCoreExternHalt(fkind);
        }
        ndsRelocWriteNativePointer((u8 *)*fighter->p_file_main + main_offset,
                                   (u8 *)dep->data + dep_offset);
        gNdsBattleCoreExternPatchCount++;
    }
    main_loaded = ndsRelocFindLoadedFileByData(*fighter->p_file_main);
    if (main_loaded == NULL)
    {
        ndsBattleCoreExternHalt(fkind);
    }
    if ((fkind >= 12) && (ndsP4GuardPosesNeeded() != FALSE) &&
        (ndsShieldPosePatchCompactMain(fkind, main_loaded->data,
                                       main_loaded->data_size) < 0))
    {
        ndsBattleCoreExternHalt(fkind);
    }
    return TRUE;
}
#endif

#if !NDS_COMPACT_BATTLE_FIGHTERS
NDS_COLD void *ndsRelocLoadDeferredEntryFile(u32 content, u32 keep_free)
{
    (void)content;
    (void)keep_free;
    return NULL;
}
#endif

void ndsRelocReleasePreviewFighter(s32 fkind)
{
    u32 i = 0u;
    u8 owner;

    if (ndsPreviewKindIndex(fkind) < 0)
    {
        return;
    }
    owner = (u8)(fkind + 1);
    while (i < sNdsRelocLoadedFileCount)
    {
        NDSRelocLoadedFile *loaded = &sNdsRelocLoadedFiles[i];

        if (loaded->reserved[0] == owner)
        {
            void *data = loaded->data;
            u32 remaining;
            s32 status_i;

            ndsRelocForgetNormalizedWeaponAttrs(loaded->asset_id);
            status_i = 0;
            while (status_i < sNdsRelocStatusBufferCount)
            {
                if (sNdsRelocStatusBuffer[status_i].addr == data)
                {
                    ndsRelocRemoveStatusNodeAt(sNdsRelocStatusBuffer,
                                               &sNdsRelocStatusBufferCount,
                                               status_i);
                    continue;
                }
                status_i++;
            }
            status_i = 0;
            while (status_i < sNdsRelocForceStatusBufferCount)
            {
                if (sNdsRelocForceStatusBuffer[status_i].addr == data)
                {
                    ndsRelocRemoveStatusNodeAt(sNdsRelocForceStatusBuffer,
                                               &sNdsRelocForceStatusBufferCount,
                                               status_i);
                    continue;
                }
                status_i++;
            }
            remaining = (sNdsRelocLoadedFileCount - i) - 1u;
            if (remaining != 0u)
            {
                memmove(&sNdsRelocLoadedFiles[i],
                        &sNdsRelocLoadedFiles[i + 1u],
                        (size_t)remaining * sizeof(sNdsRelocLoadedFiles[0]));
            }
            sNdsRelocLoadedFileCount--;
            sNdsRelocLoadedFilesEpoch++;
            continue;
        }
        i++;
    }
    memset(&sNdsPreviewResidents[ndsPreviewKindIndex(fkind)], 0,
           sizeof(sNdsPreviewResidents[0]));
    sNdsRelocRelativeOffsetsMemo = NULL;
    sNdsRelocRelativeOffsetsMemoBase = NULL;
}

s32 ndsRelocLoadPreviewFighter(s32 fkind)
{
    s32 result;

    ndsFsLock();
    result = ndsRelocLoadPreviewFighterUnlocked(fkind);
    ndsFsUnlock();
    return result;
}
