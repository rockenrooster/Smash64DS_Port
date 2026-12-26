/* P2-2 compact shield-pose runtime.
 *
 * BattleShip guard selects one of eight 45-degree Event32 tables, evaluates it
 * once at the continuous local angle, blends against ShieldPose DObjDesc base
 * transforms by stick magnitude, then clears the animation.  The DS package
 * preserves that behavior but stores source data as one compact NitroFS blob
 * per selected fighter, so a four-kind match never pays for the roster.
 */
#include "nds_scene_harness_config.h"

#include <stddef.h>
#include <string.h>

#include <nds/nds_shield_pose.h>
#include <nds/nds_ft_pose.h>

#include <nds/nds_fcmp.h>
#include <nds/nds_anim_fixed.h>
#include <nds/nds_reloc_assets.h>
#include <nds/nds_frontend_overlay.h>
#include <nds/nds_startup.h>
#include <sys/obj.h>
#include <sys/taskman.h>
#include <nds/nds_p4_contents.h>
#include <nds/nds_p4.h>

__attribute__((used)) volatile u32 gNdsShieldPoseNativeFixupCount;
__attribute__((used)) volatile u32 gNdsShieldPoseNativeFixupRejectCount;
__attribute__((used)) volatile u32 gNdsShieldPoseSingleApplyCount;
__attribute__((used)) volatile u32 gNdsShieldPoseAllApplyCount;
__attribute__((used)) volatile u32 gNdsShieldPoseBatchPlayCount;
__attribute__((used)) volatile u32 gNdsShieldPoseDecodeFailCount;
__attribute__((used)) volatile u32 gNdsShieldPoseLoadCount;
__attribute__((used)) volatile u32 gNdsShieldPoseLoadFailCount;
__attribute__((used)) volatile u32 gNdsShieldPoseResidentBytes;


#include <nds/generated/nds_shield_pose_assets.generated.h>

#define NDS_SHIELD_POSE_CODE __attribute__((noinline, optimize("Os")))
/* The per-tick decode (P2-2p8, 2026-09-28). A shielding fighter decodes
 * every joint's script each tick, ~250-500 scratch words, and the Os Thumb
 * decode made an out-of-line value read and Q->f32 call per word. ARM,
 * O2, the helpers inline; the output words are unchanged (replay
 * identical). Saffron P95 -5.4K, Dream Land P95 -2.8K. */
#define NDS_SHIELD_POSE_HOT_CODE \
    __attribute__((noinline, optimize("O2"), target("arm")))
#define NDS_SHIELD_POSE_HOT_INLINE \
    static inline __attribute__((always_inline, target("arm")))
/* The same for a body too long to be unrolled into main RAM. */
#define NDS_SHIELD_POSE_LONG_CODE \
    __attribute__((noinline, optimize("Os"), target("arm")))

typedef struct NDSShieldPoseBlobHeader
{
    u32 magic;
    u16 version;
    u16 header_bytes;
    u16 total_bytes;
    u16 joint_count;
    u16 base_count;
    u16 scratch_words;
    u16 command_count;
    u16 op_count;
    u16 flag_count;
    u16 duration_count;
    u16 template_count;
    u16 template_token_count;
    u16 value_small_count;
    u16 value_large_count;
    u16 handle_count;
    u16 base_offset_count;
    u16 script_data_bytes;
    u16 base_data_bytes;
    u16 command_keys_offset;
    u16 command_ops_offset;
    u16 command_flags_offset;
    u16 command_durations_offset;
    u16 template_first_offset;
    u16 template_tokens_offset;
    u16 value_small_offset;
    u16 value_large_offset;
    u16 script_data_offset;
    u16 handles_offset;
    u16 base_offsets_offset;
    u16 base_data_offset;
} NDSShieldPoseBlobHeader;

_Static_assert(sizeof(NDSShieldPoseBlobHeader) == NDS_SHIELD_POSE_BLOB_HEADER_BYTES,
               "ShieldPose blob header ABI drifted");

typedef struct NDSShieldPoseAssetDesc
{
    s16 fkind;
    u16 main_asset;
    u16 shield_asset;
    u16 blob_bytes;
    u16 dobj_offset;
    u16 table_offsets[8];
    u16 main_fixup_slots[9];
} NDSShieldPoseAssetDesc;

#define NDS_SHIELD_POSE_ROW(fkind_, main_, shield_, bytes_, dobj_, \
                            t0_, t1_, t2_, t3_, t4_, t5_, t6_, t7_, \
                            s0_, s1_, s2_, s3_, s4_, s5_, s6_, s7_, s8_) \
    { (s16)(fkind_), (u16)(main_), (u16)(shield_), (u16)(bytes_), \
      (u16)(dobj_), { (u16)(t0_), (u16)(t1_), (u16)(t2_), (u16)(t3_), \
                       (u16)(t4_), (u16)(t5_), (u16)(t6_), (u16)(t7_) }, \
      { (u16)(s0_), (u16)(s1_), (u16)(s2_), (u16)(s3_), (u16)(s4_), \
        (u16)(s5_), (u16)(s6_), (u16)(s7_), (u16)(s8_) } },
static const NDSShieldPoseAssetDesc sNdsShieldPoseAssets[] = {
    NDS_SHIELD_POSE_ASSET_ROWS(NDS_SHIELD_POSE_ROW)
};
#undef NDS_SHIELD_POSE_ROW

_Static_assert(ARRAY_COUNT(sNdsShieldPoseAssets) == NDS_SHIELD_POSE_ASSET_COUNT,
               "ShieldPose descriptor count drifted");

/* P4 S15: a content's own package (scripts/p4/p4_shield_pose.py) is package
 * NDS_SHIELD_POSE_ASSET_COUNT + content - 1, its descriptor built from the
 * content's NDSP4ShieldPose row. Its limits are the content packages' (a
 * Remix guard script can need more words than the stack scratch holds: it
 * then decodes into a scratch of its own, allocated with the package). */
#define NDS_SHIELD_POSE_P4_PACKAGES ((u32)NDS_P4_CONTENT_LIMIT - 1u)
static NDSShieldPoseAssetDesc sNdsShieldPoseP4Descs[NDS_P4_CONTENT_LIMIT];
static AObjEvent32 *sNdsShieldPoseP4Scratch[NDS_P4_CONTENT_LIMIT];
/* A content package's base rows (its dobj_lookup), decoded once at load into
 * the heap beside the blob: the shared scratch below lives in DTCM, sized for
 * the original cast (a content has up to NDS_P4_SHIELD_POSE_MAX_BASE_COUNT). */
static DObjDesc *sNdsShieldPoseP4Base[NDS_P4_CONTENT_LIMIT];
#define NDS_SHIELD_POSE_BASE_LIMIT NDS_SHIELD_POSE_MAX_BASE_COUNT
#define NDS_SHIELD_POSE_PACKAGES (NDS_SHIELD_POSE_ASSET_COUNT + NDS_SHIELD_POSE_P4_PACKAGES)
/* scripts/p4/p4_shield_pose.py: the value token past a package's dictionary
 * that carries an s32, and the longest guard script it accepts. */
#define NDS_SHIELD_POSE_VALUE_WIDE_ESCAPE 253u
#define NDS_SHIELD_POSE_MAX_COMMANDS 256u

/* The package's descriptor, or NULL. */
static const NDSShieldPoseAssetDesc *ndsShieldPoseDesc(u32 package)
{
    if (package < NDS_SHIELD_POSE_ASSET_COUNT)
    {
        return &sNdsShieldPoseAssets[package];
    }
    if (package < NDS_SHIELD_POSE_PACKAGES)
    {
        u32 content = package - NDS_SHIELD_POSE_ASSET_COUNT + 1u;
        const NDSP4Fighter *f = ndsP4Fighter(content);
        NDSShieldPoseAssetDesc *d = &sNdsShieldPoseP4Descs[content];
        const NDSP4ShieldPose *row;
        u32 i;

        if (f == NULL)
        {
            return NULL;
        }
        row = f->shield_pose;
        if (row->blob_bytes == 0u)
        {
            return NULL;
        }
        d->fkind = (s16)(NDS_P4_SEL_BASE + content);
        d->main_asset = row->main_asset;
        d->shield_asset = row->shield_asset;
        d->blob_bytes = row->blob_bytes;
        d->dobj_offset = row->dobj_offset;
        for (i = 0u; i < 8u; i++)
        {
            d->table_offsets[i] = row->table_offsets[i];
        }
        for (i = 0u; i < 9u; i++)
        {
            d->main_fixup_slots[i] = row->main_fixup_slots[i];
        }
        return d;
    }
    return NULL;
}

typedef struct NDSShieldPoseView
{
    const NDSShieldPoseBlobHeader *h;
    /* The package's own decode scratch (P4), or NULL for the stack's. */
    AObjEvent32 *scratch;
    /* Its dobj_lookup rows: the shared scratch, or a content package's own
     * (decoded once at load). */
    DObjDesc *base;
    const u16 *command_keys;
    const u8 *command_ops;
    const u16 *command_flags;
    const u16 *command_durations;
    const u16 *template_first;
    const u8 *template_tokens;
    const s8 *value_small;
    const s16 *value_large;
    const u8 *script_data;
    const u16 *handles;
    const u16 *base_offsets;
    const u8 *base_data;
} NDSShieldPoseView;

static s32 NDS_SHIELD_POSE_HOT_CODE ndsShieldPoseDecodeBaseRow(
    const NDSShieldPoseView *view, u32 row, DObjDesc *dst);
extern DObj *lbCommonGetTreeDObjNextFromRoot(DObj *dobj, DObj *root);
extern void ftMainPlayAnimEventsAll(GObj *fighter_gobj);
extern void lbCommonPlayTranslateScaledDObjAnim(DObj *dobj, Vec3f *scale);
extern volatile u32 gNdsAnimAttachCount;
extern void ndsFtNoteAttach(const GObj *gobj);
extern void ndsBaseGcAddDObjAnimJoint(DObj *dobj, AObjEvent32 *anim_joint,
                                      f32 anim_frame);

/* Source guard only reads translate/rotate through dobj_lookup.  This 32-row
 * maximum is shared because guard evaluation is synchronous; script scratch is
 * stack-local so it never consumes the taskman arena or static BSS. */
static DObjDesc sNdsShieldPoseDObjScratch[NDS_SHIELD_POSE_BASE_LIMIT];
static void *sNdsShieldPoseLoaded[NDS_SHIELD_POSE_PACKAGES];
static u32 sNdsShieldPoseLoadedGeneration;

static GObj *sNdsShieldPoseBatchGObj;
static DObj *sNdsShieldPoseBatchRoot;
static u8 sNdsShieldPoseBatchPackage;
static u8 sNdsShieldPoseBatchSector;

static s32 NDS_SHIELD_POSE_CODE ndsShieldPoseSpanFits(
    const NDSShieldPoseBlobHeader *h, u32 offset, u32 count, u32 element_size)
{
    if ((h == NULL) || (element_size == 0u) ||
        (offset < h->header_bytes) || (offset > h->total_bytes))
    {
        return FALSE;
    }
    return count <= (((u32)h->total_bytes - offset) / element_size);
}

/* The slots of the held shield for a stick that is out (ndsShieldHeldFor), in a VS
 * battle that has the room. */
#define NDS_SHIELD_HELD_SLOTS 4u
#define NDS_SHIELD_HELD_BYTES 1600u
#define NDS_SHIELD_HELD_HEAP_KEEPS (96u * 1024u)
static u8 *sNdsShieldHeldOut;

static void ndsShieldPoseResetGeneration(void)
{
    u32 i;

    if (sNdsShieldPoseLoadedGeneration == gNdsTaskmanHeapGeneration)
    {
        return;
    }
    for (i = 0u; i < NDS_SHIELD_POSE_PACKAGES; i++)
    {
        sNdsShieldPoseLoaded[i] = NULL;
    }
    for (i = 0u; i < (u32)NDS_P4_CONTENT_LIMIT; i++)
    {
        sNdsShieldPoseP4Scratch[i] = NULL;
        sNdsShieldPoseP4Base[i] = NULL;
    }
    sNdsShieldHeldOut = NULL;
    sNdsShieldPoseLoadedGeneration = gNdsTaskmanHeapGeneration;
    gNdsShieldPoseResidentBytes = 0u;
}

static s32 NDS_SHIELD_POSE_CODE ndsShieldPoseValidateBlob(
    u32 package, const void *data, NDSShieldPoseView *view)
{
    const NDSShieldPoseAssetDesc *desc;
    const NDSShieldPoseBlobHeader *h;
    const u8 *base = data;

    desc = ndsShieldPoseDesc(package);
    if ((desc == NULL) || (data == NULL) || (view == NULL))
    {
        return FALSE;
    }
    h = (const NDSShieldPoseBlobHeader *)data;
    view->scratch = NULL;
    view->base = sNdsShieldPoseDObjScratch;
    if (package >= NDS_SHIELD_POSE_ASSET_COUNT)
    {
        u32 content = package - NDS_SHIELD_POSE_ASSET_COUNT + 1u;

        view->scratch = sNdsShieldPoseP4Scratch[content];
        view->base = sNdsShieldPoseP4Base[content];
        if (((h->scratch_words > NDS_SHIELD_POSE_MAX_SCRATCH_WORDS) &&
             ((view->scratch == NULL) ||
              (h->scratch_words > NDS_P4_SHIELD_POSE_MAX_SCRATCH_WORDS))) ||
            (view->base == NULL) ||
            (h->base_count > NDS_P4_SHIELD_POSE_MAX_BASE_COUNT) ||
            (h->base_count != ndsP4Fighter(content)->shield_pose->base_count))
        {
            return FALSE;
        }
    }
    else
    if ((h->scratch_words > NDS_SHIELD_POSE_MAX_SCRATCH_WORDS) ||
        (h->base_count > NDS_SHIELD_POSE_MAX_BASE_COUNT))
    {
        return FALSE;
    }
    if ((h->magic != NDS_SHIELD_POSE_BLOB_MAGIC) ||
        (h->version != NDS_SHIELD_POSE_BLOB_VERSION) ||
        (h->header_bytes != NDS_SHIELD_POSE_BLOB_HEADER_BYTES) ||
        (h->total_bytes != desc->blob_bytes) ||
        (h->handle_count != (u16)(h->joint_count * 8u)) ||
        (h->base_offset_count != h->base_count) ||
        (ndsShieldPoseSpanFits(h, h->command_keys_offset,
                               h->command_count, sizeof(u16)) == FALSE) ||
        (ndsShieldPoseSpanFits(h, h->command_ops_offset,
                               h->op_count, sizeof(u8)) == FALSE) ||
        (ndsShieldPoseSpanFits(h, h->command_flags_offset,
                               h->flag_count, sizeof(u16)) == FALSE) ||
        (ndsShieldPoseSpanFits(h, h->command_durations_offset,
                               h->duration_count, sizeof(u16)) == FALSE) ||
        (ndsShieldPoseSpanFits(h, h->template_first_offset,
                               h->template_count, sizeof(u16)) == FALSE) ||
        (ndsShieldPoseSpanFits(h, h->template_tokens_offset,
                               h->template_token_count, sizeof(u8)) == FALSE) ||
        (ndsShieldPoseSpanFits(h, h->value_small_offset,
                               h->value_small_count, sizeof(s8)) == FALSE) ||
        (ndsShieldPoseSpanFits(h, h->value_large_offset,
                               h->value_large_count, sizeof(s16)) == FALSE) ||
        (ndsShieldPoseSpanFits(h, h->script_data_offset,
                               h->script_data_bytes, sizeof(u8)) == FALSE) ||
        (ndsShieldPoseSpanFits(h, h->handles_offset,
                               h->handle_count, sizeof(u16)) == FALSE) ||
        (ndsShieldPoseSpanFits(h, h->base_offsets_offset,
                               h->base_offset_count, sizeof(u16)) == FALSE) ||
        (ndsShieldPoseSpanFits(h, h->base_data_offset,
                               h->base_data_bytes, sizeof(u8)) == FALSE))
    {
        return FALSE;
    }
    view->h = h;
    view->command_keys = (const u16 *)(base + h->command_keys_offset);
    view->command_ops = base + h->command_ops_offset;
    view->command_flags = (const u16 *)(base + h->command_flags_offset);
    view->command_durations = (const u16 *)(base + h->command_durations_offset);
    view->template_first = (const u16 *)(base + h->template_first_offset);
    view->template_tokens = base + h->template_tokens_offset;
    view->value_small = (const s8 *)(base + h->value_small_offset);
    view->value_large = (const s16 *)(base + h->value_large_offset);
    view->script_data = base + h->script_data_offset;
    view->handles = (const u16 *)(base + h->handles_offset);
    view->base_offsets = (const u16 *)(base + h->base_offsets_offset);
    view->base_data = base + h->base_data_offset;
    return TRUE;
}

/* A pose package lives as long as the battle: a VS battle's idle overlay
 * tail first (ndsVSBattleOverlayTryAlloc), the scene heap otherwise. */
static void *ndsShieldPoseAlloc(size_t bytes)
{
    void *data = ndsVSBattleOverlayTryAlloc(bytes, 4u);

    return (data != NULL) ? data : syTaskmanMalloc(bytes, 4u);
}

static void *NDS_SHIELD_POSE_CODE ndsShieldPoseLoad(u32 package)
{
    const NDSShieldPoseAssetDesc *desc;
    NDSShieldPoseView view;
    char path[] = "nitro:/fighters/shield_pose/00.bin";
    void *data;
    const u32 digit_at = sizeof("nitro:/fighters/shield_pose/") - 1u;

    desc = ndsShieldPoseDesc(package);
    if (desc == NULL)
    {
        return NULL;
    }
    ndsShieldPoseResetGeneration();
    if (sNdsShieldPoseLoaded[package] != NULL)
    {
        return sNdsShieldPoseLoaded[package];
    }
    if (package >= NDS_SHIELD_POSE_ASSET_COUNT)
    {
        u32 content = package - NDS_SHIELD_POSE_ASSET_COUNT + 1u;
        u32 words = ndsP4Fighter(content)->shield_pose->scratch_words;

        if ((words > NDS_SHIELD_POSE_MAX_SCRATCH_WORDS) &&
            (sNdsShieldPoseP4Scratch[content] == NULL))
        {
            sNdsShieldPoseP4Scratch[content] =
                ndsShieldPoseAlloc(words * sizeof(AObjEvent32));
        }
        if (sNdsShieldPoseP4Base[content] == NULL)
        {
            sNdsShieldPoseP4Base[content] = ndsShieldPoseAlloc(
                ndsP4Fighter(content)->shield_pose->base_count * sizeof(DObjDesc));
        }
    }
    data = ndsShieldPoseAlloc(desc->blob_bytes);
    if (data == NULL)
    {
        gNdsShieldPoseLoadFailCount++;
        return NULL;
    }
    path[digit_at] = (char)('0' + ((u32)desc->fkind / 10u));
    path[digit_at + 1u] = (char)('0' + ((u32)desc->fkind % 10u));
    if ((ndsRelocAssetReadRawRange(path, 0u, data, desc->blob_bytes) == FALSE) ||
        (ndsShieldPoseValidateBlob(package, data, &view) == FALSE))
    {
        gNdsShieldPoseLoadFailCount++;
        return NULL;
    }
    if (view.base != sNdsShieldPoseDObjScratch)
    {
        u32 row;

        for (row = 0u; row < view.h->base_count; row++)
        {
            if ((view.base_offsets[row] >= view.h->base_data_bytes) ||
                (ndsShieldPoseDecodeBaseRow(&view, row, &view.base[row]) == FALSE))
            {
                gNdsShieldPoseLoadFailCount++;
                return NULL;
            }
        }
    }
    if ((sNdsShieldHeldOut == NULL) && (ndsSceneIsVSBattle() != FALSE))
    {
        sNdsShieldHeldOut = ndsSceneAssetTryAlloc(
            NDS_SHIELD_HELD_SLOTS * NDS_SHIELD_HELD_BYTES, 4u,
            NDS_SHIELD_HELD_HEAP_KEEPS);
        if (sNdsShieldHeldOut != NULL)
        {
            memset(sNdsShieldHeldOut, 0, NDS_SHIELD_HELD_SLOTS * NDS_SHIELD_HELD_BYTES);
        }
    }
    sNdsShieldPoseLoaded[package] = data;
    gNdsShieldPoseLoadCount++;
    gNdsShieldPoseResidentBytes += desc->blob_bytes;
    return data;
}

/* A package lies still for the battle: its header is checked once. */
static struct
{
    u32 package;            /* + 1 */
    u32 heap_generation;
    NDSShieldPoseView view;
} sNdsShieldPoseViews[4];

static s32 NDS_SHIELD_POSE_CODE ndsShieldPoseGetView(
    u32 package, NDSShieldPoseView *view)
{
    const u32 slot = package & 3u;
    void *data;

    if ((sNdsShieldPoseViews[slot].package != (package + 1u)) ||
        (sNdsShieldPoseViews[slot].heap_generation != gNdsTaskmanHeapGeneration))
    {
        sNdsShieldPoseViews[slot].package = 0u;
        data = ndsShieldPoseLoad(package);
        if ((data == NULL) ||
            (ndsShieldPoseValidateBlob(package, data,
                                       &sNdsShieldPoseViews[slot].view) == FALSE))
        {
            return FALSE;
        }
        sNdsShieldPoseViews[slot].package = package + 1u;
        sNdsShieldPoseViews[slot].heap_generation = gNdsTaskmanHeapGeneration;
    }
    *view = sNdsShieldPoseViews[slot].view;
    return TRUE;
}

/* The Polygon Team's fighters guard with their base fighter's ShieldPose file
 * (dFTN<Name>Data names it), and each polygon Main points at the same nine
 * targets in it as the base Main does -- the generator proves both and that
 * neither Main has translate_scales. The base package therefore serves the
 * polygon too: twelve kinds load in that one stage, and the raw files were
 * 79 KB it could not spare. */
typedef struct NDSShieldPosePolygonDesc
{
    s16 fkind;
    s16 base_fkind;
    u16 main_asset;
} NDSShieldPosePolygonDesc;

#define NDS_SHIELD_POSE_POLYGON_ROW(fkind_, base_, main_)                     \
    { (s16)(fkind_), (s16)(base_), (u16)(main_) },
static const NDSShieldPosePolygonDesc sNdsShieldPosePolygons[] = {
    NDS_SHIELD_POSE_POLYGON_ROWS(NDS_SHIELD_POSE_POLYGON_ROW)
};
#undef NDS_SHIELD_POSE_POLYGON_ROW

static s32 ndsShieldPosePackageForBaseFKind(s32 fkind)
{
    u32 i;

    for (i = 0u; i < NDS_SHIELD_POSE_ASSET_COUNT; i++)
    {
        if (sNdsShieldPoseAssets[i].fkind == fkind)
        {
            return (s32)i;
        }
    }
    return -1;
}

/* The package a fighter of this kind guards with: its own, or for a polygon
 * its base fighter's. */
static s32 ndsShieldPosePackageForFKind(s32 fkind)
{
    u32 i;

    for (i = 0u; i < ARRAY_COUNT(sNdsShieldPosePolygons); i++)
    {
        if (sNdsShieldPosePolygons[i].fkind == fkind)
        {
            return ndsShieldPosePackageForBaseFKind(
                sNdsShieldPosePolygons[i].base_fkind);
        }
    }
    return ndsShieldPosePackageForBaseFKind(fkind);
}

static s32 ndsShieldPosePolygonMainPackage(u32 owner_asset, u32 dep_asset)
{
    u32 i;

    for (i = 0u; i < ARRAY_COUNT(sNdsShieldPosePolygons); i++)
    {
        if (sNdsShieldPosePolygons[i].main_asset == owner_asset)
        {
            s32 package = ndsShieldPosePackageForBaseFKind(
                sNdsShieldPosePolygons[i].base_fkind);

            return ((package >= 0) &&
                    (sNdsShieldPoseAssets[package].shield_asset == dep_asset))
                       ? package : -1;
        }
    }
    return -1;
}

/* A content's package: its own, or the parent's it aliases; -1 keeps the
 * raw file. */
static s32 ndsShieldPosePackageForContent(u32 content)
{
    const NDSP4Fighter *f = ndsP4Fighter(content);

    if (f == NULL)
    {
        return -1;
    }
    if (f->shield_pose->blob_bytes != 0u)
    {
        return (s32)(NDS_SHIELD_POSE_ASSET_COUNT + content - 1u);
    }
    return (f->shield_pose->alias_fkind >= 0) ?
        ndsShieldPosePackageForBaseFKind(f->shield_pose->alias_fkind) : -1;
}

/* The package a fighter guards with (a content's by its content, not its
 * parent's kind). */
static s32 ndsShieldPosePackageForFighter(const FTStruct *fp)
{
    if (fp == NULL)
    {
        return -1;
    }
    if (fp->nds_p4_content != 0u)
    {
        return ndsShieldPosePackageForContent(fp->nds_p4_content);
    }
    return ndsShieldPosePackageForFKind(fp->fkind);
}

static s32 ndsShieldPosePackageForAssets(u32 owner_asset, u32 dep_asset)
{
    u32 i;

    for (i = 0u; i < NDS_SHIELD_POSE_ASSET_COUNT; i++)
    {
        if ((sNdsShieldPoseAssets[i].main_asset == owner_asset) &&
            (sNdsShieldPoseAssets[i].shield_asset == dep_asset))
        {
            return (s32)i;
        }
    }
    for (i = 1u; i < (u32)NDS_P4_CONTENT_LIMIT; i++)
    {
        const NDSP4Fighter *f = ndsP4Fighter(i);

        if ((f != NULL) && (f->shield_pose->main_asset == owner_asset) &&
            (f->shield_pose->shield_asset == dep_asset))
        {
            return ndsShieldPosePackageForContent(i);
        }
    }
    return ndsShieldPosePolygonMainPackage(owner_asset, dep_asset);
}

s32 ndsShieldPoseReplacesSourceFile(s32 fkind)
{
    return (ndsShieldPosePackageForFKind(fkind) >= 0) ? TRUE : FALSE;
}

s32 ndsShieldPoseNamesDependency(u32 owner_asset, u32 dep_asset)
{
    return (ndsShieldPosePackageForAssets(owner_asset, dep_asset) >= 0) ? TRUE : FALSE;
}

s32 ndsShieldPoseServesDependency(u32 owner_asset, u32 dep_asset)
{
    s32 package = ndsShieldPosePackageForAssets(owner_asset, dep_asset);
    NDSShieldPoseView view;

    return ((package >= 0) &&
            (ndsShieldPoseGetView((u32)package, &view) != FALSE)) ? TRUE
                                                                   : FALSE;
}

s32 NDS_SHIELD_POSE_CODE ndsShieldPosePatchCompactMain(
    s32 fkind, void *main_data, u32 main_bytes)
{
    s32 package = ndsShieldPosePackageForFKind(fkind);
    const u16 *slots;
    NDSShieldPoseView view;
    void *resolved[9];
    u8 *base = main_data;
    u32 i;

    /* A content's pack kind (NDS_P4_SEL_BASE + content): its package, and
     * the guard slots of its own Main (an aliased package's descriptor
     * names the parent's). */
    if ((u32)fkind > NDS_P4_SEL_BASE)
    {
        const NDSP4Fighter *f = ndsP4Fighter((u32)fkind - NDS_P4_SEL_BASE);

        if (f == NULL)
        {
            return 0;
        }
        package = ndsShieldPosePackageForContent((u32)fkind - NDS_P4_SEL_BASE);
        slots = f->shield_pose->main_fixup_slots;
    }
    else
    {
        slots = (package >= 0) ? ndsShieldPoseDesc((u32)package)->main_fixup_slots : NULL;
    }
    if (package < 0)
    {
        return 0;
    }
    if ((main_data == NULL) ||
        (ndsShieldPoseGetView((u32)package, &view) == FALSE))
    {
        gNdsShieldPoseNativeFixupRejectCount++;
        return -1;
    }
    resolved[0] = view.base;
    for (i = 1u; i < ARRAY_COUNT(resolved); i++)
    {
        resolved[i] = (void *)&view.handles[(i - 1u) * view.h->joint_count];
    }

    /* FPC Main keeps source Main byte offsets but deliberately NULLs external
     * dependencies outside its own compact sections.  The generator proves
     * these are exactly the nine source Main->ShieldPose slots.  Validate the
     * NULL sentinel contract before publishing any native pointer so a stale
     * FPC/header pair fails closed rather than becoming a mixed representation. */
    for (i = 0u; i < ARRAY_COUNT(resolved); i++)
    {
        u32 slot = slots[i];

        if ((slot > main_bytes) || (sizeof(void *) > (main_bytes - slot)) ||
            (*(void **)(base + slot) != NULL))
        {
            gNdsShieldPoseNativeFixupRejectCount++;
            return -1;
        }
    }
    for (i = 0u; i < ARRAY_COUNT(resolved); i++)
    {
        *(void **)(base + slots[i]) = resolved[i];
    }
    gNdsShieldPoseNativeFixupCount += ARRAY_COUNT(resolved);
    return 1;
}

static void ndsShieldPoseMarkBatchFailure(GObj *fighter_gobj)
{
    sNdsShieldPoseBatchGObj = fighter_gobj;
    sNdsShieldPoseBatchRoot = NULL;
}

static s32 NDS_SHIELD_POSE_CODE ndsShieldPoseNativeSelected(
    const FTStruct *fp, u32 package, u32 sector, NDSShieldPoseView *view)
{
    const void *expected;

    if ((fp == NULL) || (fp->attr == NULL) || (sector >= 8u) ||
        (ndsShieldPoseGetView(package, view) == FALSE))
    {
        return FALSE;
    }
    expected = (const void *)&view->handles[sector * view->h->joint_count];
    return (((const void *)fp->attr->shield_anim_joints[sector] == expected) &&
            ((const void *)fp->attr->dobj_lookup ==
             (const void *)view->base)) ? TRUE : FALSE;
}

static s32 NDS_SHIELD_POSE_HOT_CODE ndsShieldPoseReadValue(
    const NDSShieldPoseView *view, const u8 **cursor, const u8 *end, s32 *out)
{
    u32 token;
    u32 index;

    if (*cursor >= end)
    {
        return FALSE;
    }
    token = *(*cursor)++;
    if (token < NDS_SHIELD_POSE_VALUE_ESCAPE)
    {
        if (token < view->h->value_small_count)
        {
            *out = (s32)view->value_small[token];
            return TRUE;
        }
        index = token - view->h->value_small_count;
        if (index < view->h->value_large_count)
        {
            *out = (s32)view->value_large[index];
            return TRUE;
        }
        /* Past the dictionary: a content package's value beyond Q6's s16
         * range (Marth's and Roy's guard poses) follows as an s32. The
         * original cast's packages never emit a token here. */
        if ((token != NDS_SHIELD_POSE_VALUE_WIDE_ESCAPE) ||
            ((size_t)(end - *cursor) < 4u))
        {
            return FALSE;
        }
        *out = (s32)((u32)(*cursor)[0] | ((u32)(*cursor)[1] << 8) |
                     ((u32)(*cursor)[2] << 16) | ((u32)(*cursor)[3] << 24));
        *cursor += 4;
        return TRUE;
    }
    if ((token != NDS_SHIELD_POSE_VALUE_ESCAPE) ||
        ((size_t)(end - *cursor) < 2u))
    {
        return FALSE;
    }
    *out = (s32)(s16)((u16)(*cursor)[0] | ((u16)(*cursor)[1] << 8));
    *cursor += 2;
    return TRUE;
}

/* Q`frac` -> f32 for the blob's s16-range values: the bits
 * ndsAnimFixedToF32(value << (NDS_AQ_VF - frac), NDS_AQ_VF) returns,
 * built directly -- |value| < 2^16 fits the significand, so no rounding
 * (checked for every s16 at fracs 6, 11 and 12). */
NDS_SHIELD_POSE_HOT_INLINE f32 ndsShieldPoseQToF32(s32 value, u32 frac)
{
    u32 m;
    u32 msb;
    u32 bits;
    f32 f;

    if (value == 0)
    {
        return 0.0F;
    }
    m = (value < 0) ? (0u - (u32)value) : (u32)value;
    msb = 31u - (u32)__builtin_clz(m);
    bits = ((value < 0) ? 0x80000000u : 0u) |
           ((msb + 127u - frac) << 23) |
           ((m << (23u - msb)) & 0x7fffffu);
    __builtin_memcpy(&f, &bits, sizeof(f));
    return f;
}

static s32 NDS_SHIELD_POSE_CODE ndsShieldPoseUnpackScript(
    const NDSShieldPoseView *view, u16 handle, AObjEvent32 *scratch)
{
    const u8 *cursor;
    const u8 *end = view->script_data + view->h->script_data_bytes;
    u32 template_id;
    u32 command_at;
    u32 scratch_at = 0u;
    u32 guard;

    if ((handle == NDS_SHIELD_POSE_NULL_HANDLE) ||
        (handle >= view->h->script_data_bytes))
    {
        return FALSE;
    }
    cursor = view->script_data + handle;
    template_id = *cursor++;
    if (template_id == NDS_SHIELD_POSE_TEMPLATE_ESCAPE)
    {
        if ((size_t)(end - cursor) < 2u)
        {
            return FALSE;
        }
        template_id = (u32)cursor[0] | ((u32)cursor[1] << 8);
        cursor += 2;
    }
    if (template_id >= view->h->template_count)
    {
        return FALSE;
    }
    command_at = view->template_first[template_id];
    for (guard = 0u; guard < NDS_SHIELD_POSE_MAX_COMMANDS; guard++, command_at++)
    {
        u32 command_index;
        u32 key;
        u32 opcode_index;
        u32 flag_index;
        u32 duration_index;
        u32 opcode;
        u32 flags;
        u32 duration;
        u32 bit;

        if (command_at >= view->h->template_token_count)
        {
            return FALSE;
        }
        command_index = view->template_tokens[command_at];
        if (command_index >= view->h->command_count)
        {
            return FALSE;
        }
        key = view->command_keys[command_index];
        opcode_index = key & 0x0fu;
        flag_index = (key >> 4) & 0x3fu;
        duration_index = (key >> 10) & 0x3fu;
        if ((opcode_index >= view->h->op_count) ||
            (flag_index >= view->h->flag_count) ||
            (duration_index >= view->h->duration_count) ||
            (scratch_at >= view->h->scratch_words))
        {
            return FALSE;
        }
        opcode = view->command_ops[opcode_index];
        flags = view->command_flags[flag_index];
        duration = view->command_durations[duration_index];
        scratch[scratch_at++].u = opcode | (flags << 7) | (duration << 17);
        if (opcode == 0u)
        {
            return TRUE;
        }
        if ((opcode == 2u) || (opcode == 12u))
        {
            continue;
        }
        if ((opcode != 3u) && (opcode != 4u) && (opcode != 5u) &&
            (opcode != 6u) && (opcode != 7u) && (opcode != 8u) &&
            (opcode != 9u) && (opcode != 10u) && (opcode != 11u))
        {
            return FALSE;
        }
        for (bit = 0u; bit < 10u; bit++)
        {
            s32 value;

            if ((flags & (1u << bit)) == 0u)
            {
                continue;
            }
            /* TraI carries an SYInterpDesc pointer, not a scalar.  The host
             * generator refuses it from this compact guard corpus. */
            if ((bit == 3u) ||
                (ndsShieldPoseReadValue(view, &cursor, end, &value) == FALSE) ||
                (scratch_at >= view->h->scratch_words))
            {
                return FALSE;
            }
            scratch[scratch_at++].f =
                ndsShieldPoseQToF32(value, NDS_SHIELD_POSE_VALUE_FRAC);
            if ((opcode == 5u) || (opcode == 6u))
            {
                if ((ndsShieldPoseReadValue(view, &cursor, end, &value) == FALSE) ||
                    (scratch_at >= view->h->scratch_words))
                {
                    return FALSE;
                }
                scratch[scratch_at++].f =
                    ndsShieldPoseQToF32(value, NDS_SHIELD_POSE_RATE_FRAC);
            }
        }
    }
    return FALSE;
}

/* What the last whole apply did with each node of the tree from XRotN down, in its order:
 * the tracks of the script it plays, and POSED; 0 for a node the guard leaves alone. No
 * nodes: there was none, or not all of it. */
#define NDS_SHIELD_HELD_NODES 64u
#define NDS_SHIELD_HELD_POSED 0x8000u
#define NDS_SHIELD_HELD_UNREAD 0xffffu      /* a script not read whole */
#define NDS_SHIELD_HELD_SCALES 0x380u
#define NDS_SHIELD_HELD_BLENDED 0x400u      /* blended with the rest pose behind it */
static u16 sNdsShieldPoseNodeTracks[NDS_SHIELD_HELD_NODES];
static u32 sNdsShieldPoseNodes;
static u32 sNdsShieldPoseEnded;     /* a script was over at the angle, which is told to
                                     * the fighter's object, or its player is not known */

/* A posed joint's AObjs go back to the pool. The guard never plays them again
 * (anim_wait is AOBJ_ANIM_NULL until the next apply parses its script from
 * the start), every script is checked independent of stale AObj state
 * (generate_nds_shield_pose_pack.py, p4_shield_pose.py), and the pose engine
 * keeps fighter motions in its own tracks. Left attached they stayed on every
 * joint after a fighter's first shield: four Sonics held 511 AObjs, 18 KB of
 * the heap's per-AObj fallback once the pool ran dry (2026-10-11). Kirby kept his until
 * 2026-12-24, for his copy of Donkey Kong's charge, the one animjoint motion a fighter
 * has within a match: the generic player parses it over whatever his joints hold. It reads
 * none of that: each script sets a track before it uses it
 * (scripts/fighters/test_shield_held.py). */

/* The tracks a decoded script sets (its value commands' flags, bit b the
 * track nGCAnimTrackJointStart + b): what the play writes, and all it writes
 * of the joint's transform. `words` is the package's scratch: a P4 content's
 * scripts run past the original cast's 58 words (Sonic's two longest, of 148,
 * read as unbounded, so his shield memo never filled). */
static u32 ndsShieldPoseScriptTracks(const AObjEvent32 *scratch, u32 words)
{
    u32 mask = 0u;
    u32 at = 0u;
    u32 guard;

    for (guard = 0u; guard < words; guard++)
    {
        u32 word;
        u32 opcode;
        u32 flags;

        if (at >= words)
        {
            break;
        }
        word = scratch[at++].u;
        opcode = word & 0x7fu;
        flags = (word >> 7) & 0x3ffu;
        if (opcode == 0u)
        {
            return mask;
        }
        if ((opcode == 2u) || (opcode == 12u))
        {
            continue;
        }
        mask |= flags;
        at += (u32)__builtin_popcount(flags) *
            (((opcode == 5u) || (opcode == 6u)) ? 2u : 1u);
    }
    return 0xffffffffu;
}

/* The translate scale the source's guard plays a joint with: the row of
 * translate_scales at the joint's fp->joints index (ftParamUpdateAnimKeys
 * under ftCommonGuardInitJoints; YRotN's row in ftCommonGuardUpdateJoints,
 * whose joint is YRotN), NULL for a fighter without them. The tree walk
 * meets the joints in their array order, so the search starts at `hint`. */
static Vec3f *ndsShieldPoseJointScale(const FTStruct *fp, const DObj *dobj,
                                      u32 *hint)
{
    const u32 count = ARRAY_COUNT(fp->joints);
    u32 i = *hint;
    u32 k;

    if ((fp->is_have_translate_scale == FALSE) ||
        (fp->attr->translate_scales == NULL))
    {
        return NULL;
    }
    for (k = 0u; k < count; k++, i++)
    {
        if (i >= count)
        {
            i = 0u;
        }
        if (fp->joints[i] == dobj)
        {
            *hint = i + 1u;
            return &fp->attr->translate_scales[i];
        }
    }
    return NULL;
}

/* A GUARD SCRIPT PLAYED WHERE IT LIES (2026-12-22). A joint's script was
 * unpacked whole into source words, given to the source's parser with an AObj a
 * track, played, and the AObjs returned: ~6.3K ticks a joint of Sonic's, 170K in
 * the tick a shield went up or turned. This reads the commands up to the angle
 * out of the package, keeps the tracks on the stack in the parser's Q form and
 * evaluates them as ndsAnimEvalQ does, the basis shared by the tracks of one
 * command: gcParseDObjAnimJoint's and gcPlayDObjAnimJoint's arithmetic, without
 * the float words between. FALSE, with nothing written, for a command that guard
 * scripts do not have: the source's path takes it. */
typedef struct NDSShieldPoseTrack
{
    s32 value_base;
    s32 value_target;
    s32 rate_base;
    s32 rate_target;
    s32 length;
    s32 invert;
    u32 kind;
} NDSShieldPoseTrack;

/* 2^30/n to nearest, as the event32 parser has it (ndsOARecipQ). */
NDS_SHIELD_POSE_HOT_INLINE s32 ndsShieldPoseRecipQ(u32 n)
{
    return (s32)(((1u << NDS_AQ_IF) + (n >> 1)) / n);
}

static const u8 sNdsShieldPoseTrackOffset[10] =
{
    (u8)offsetof(DObj, rotate.vec.f.x),
    (u8)offsetof(DObj, rotate.vec.f.y),
    (u8)offsetof(DObj, rotate.vec.f.z),
    0u,
    (u8)offsetof(DObj, translate.vec.f.x),
    (u8)offsetof(DObj, translate.vec.f.y),
    (u8)offsetof(DObj, translate.vec.f.z),
    (u8)offsetof(DObj, scale.vec.f.x),
    (u8)offsetof(DObj, scale.vec.f.y),
    (u8)offsetof(DObj, scale.vec.f.z)
};

/* A time in the script's Q form. */
static s32 NDS_SHIELD_POSE_LONG_CODE ndsShieldPoseTimeQ(f32 frames)
{
    return ndsAnimF32ToFixed(frames, NDS_AQ_LF);
}

static s32 NDS_SHIELD_POSE_LONG_CODE ndsShieldPosePlayScript(
    const NDSShieldPoseView *view, DObj *dobj, u16 handle, f32 angle,
    u32 *out_tracks, const Vec3f *scale)
{
    const NDSShieldPoseBlobHeader *h = view->h;
    const u8 *cursor = view->script_data + handle;
    const u8 *end = view->script_data + h->script_data_bytes;
    const s32 speed_q = ndsShieldPoseTimeQ(dobj->anim_speed);
    NDSShieldPoseTrack track[10];
    f32 wait = -angle;
    s32 play_q = speed_q;               /* since the last command */
    u32 ended = 0u;
    u32 template_id;
    u32 command_at;
    u32 used = 0u;
    u32 still = 0u;                     /* at the start of their segment */
    u32 tracks = 0u;
    u32 left;
    s32 basis_length = 0;
    s32 basis_invert = 0;
    s32 h_vb = 0;
    s32 h_vt = 0;
    s32 h_rb = 0;
    s32 h_rt = 0;

    if ((handle == NDS_SHIELD_POSE_NULL_HANDLE) ||
        (handle >= h->script_data_bytes))
    {
        return FALSE;
    }
    template_id = *cursor++;
    if (template_id == NDS_SHIELD_POSE_TEMPLATE_ESCAPE)
    {
        if ((size_t)(end - cursor) < 2u)
        {
            return FALSE;
        }
        template_id = (u32)cursor[0] | ((u32)cursor[1] << 8);
        cursor += 2;
    }
    if (template_id >= h->template_count)
    {
        return FALSE;
    }
    command_at = view->template_first[template_id];
    /* The commands, until one's wait runs past the angle. */
    do
    {
        u32 key;
        u32 opcode;
        u32 flags;
        u32 payload;
        s32 length;
        s32 invert = 0;
        u32 bit;

        if ((command_at >= h->template_token_count) ||
            (view->template_tokens[command_at] >= h->command_count))
        {
            return FALSE;
        }
        key = view->command_keys[view->template_tokens[command_at++]];
        if (((key & 0x0fu) >= h->op_count) ||
            (((key >> 4) & 0x3fu) >= h->flag_count) ||
            (((key >> 10) & 0x3fu) >= h->duration_count))
        {
            return FALSE;
        }
        opcode = view->command_ops[key & 0x0fu];
        if (opcode == nGCAnimEvent32End)
        {
            /* The parser's tail: the rest of the wait too, and the clock at
             * it. */
            play_q += ndsShieldPoseTimeQ(wait);
            ended = 1u;
            break;
        }
        flags = view->command_flags[(key >> 4) & 0x3fu];
        /* A source word's field. */
        payload = view->command_durations[(key >> 10) & 0x3fu] & 0x7fffu;
        if ((opcode < nGCAnimEvent32Wait) || (opcode > ANIM_CMD_12) ||
            (opcode == nGCAnimEvent32SetTargetRate) || ((flags & 8u) != 0u) ||
            (flags > 0x3ffu))
        {
            return FALSE;
        }
        if (opcode == ANIM_CMD_12)
        {
            /* So many frames of the tracks' segments are over. */
            if ((flags & ~used) != 0u)
            {
                return FALSE;
            }
            for (; flags != 0u; flags &= flags - 1u)
            {
                track[__builtin_ctz(flags)].length +=
                    (s32)(payload << NDS_AQ_LF);
            }
        }
        else if (opcode != nGCAnimEvent32Wait)
        {
            const u32 reads = ((opcode == nGCAnimEvent32SetValRateBlock) ||
                               (opcode == nGCAnimEvent32SetValRate)) ? 2u : 1u;

            if (((ndsAnimFloatBits(wait) << 1) == 0u) && (payload != 0u) && ((opcode == nGCAnimEvent32SetValBlock) ||
                                    (opcode == nGCAnimEvent32SetValRateBlock) ||
                                    (opcode == nGCAnimEvent32SetVal0RateBlock)))
            {
                /* The last one, begun at this very frame: its tracks stand where
                 * they were, and what they go to is not read. An upright shield
                 * is this at every joint. */
                for (; flags != 0u; flags &= flags - 1u)
                {
                    const u32 at = (u32)__builtin_ctz(flags);

                    track[at].value_base = (((used >> at) & 1u) != 0u) ?
                        track[at].value_target : 0;
                    used |= 1u << at;
                    still |= 1u << at;
                }
                wait += (f32)payload;
                break;
            }
            length = -(ndsShieldPoseTimeQ(wait) + speed_q);
            if ((payload != 0u) && (opcode >= nGCAnimEvent32SetValRateBlock) &&
                (opcode < nGCAnimEvent32SetValAfterBlock))
            {
                invert = ndsShieldPoseRecipQ(payload);
            }
            for (bit = 0u; (flags >> bit) != 0u; bit++)
            {
                NDSShieldPoseTrack *t = &track[bit];
                s32 read[2] = { 0, 0 };
                s32 value;
                s32 rate;
                u32 i;

                if (((flags >> bit) & 1u) == 0u)
                {
                    continue;
                }
                for (i = 0u; i < reads; i++)
                {
                    if (ndsShieldPoseReadValue(view, &cursor, end, &read[i]) ==
                        FALSE)
                    {
                        return FALSE;
                    }
                }
                value = read[0] *
                    (1 << (NDS_AQ_VF - NDS_SHIELD_POSE_VALUE_FRAC));
                rate = read[1] *
                    (1 << (NDS_AQ_VF - NDS_SHIELD_POSE_RATE_FRAC));
                if ((used & (1u << bit)) == 0u)
                {
                    used |= 1u << bit;
                    t->value_target = 0;
                    t->rate_base = 0;
                    t->rate_target = 0;
                    t->invert = 1 << NDS_AQ_IF;
                    t->kind = 0u;
                }
                t->value_base = t->value_target;
                t->value_target = value;
                t->length = length;
                if (opcode >= nGCAnimEvent32SetValAfterBlock)
                {
                    t->kind = NDS_AQ_KIND_STEP;
                    t->invert = (s32)(payload << NDS_AQ_LF);
                }
                else if (opcode <= nGCAnimEvent32SetVal)
                {
                    if (payload != 0u)
                    {
                        const s32 d = (value - t->value_base) *
                            (1 << (NDS_AQ_RF - NDS_AQ_VF));
                        const u32 half = payload >> 1;

                        t->rate_base = (d < 0) ?
                            -(s32)(((u32)(-d) + half) / payload) :
                            (s32)(((u32)d + half) / payload);
                    }
                    else if (t->kind != NDS_AQ_KIND_LINEAR)
                    {
                        t->rate_base *= 1 << (NDS_AQ_RF - NDS_AQ_VF);
                    }
                    t->kind = NDS_AQ_KIND_LINEAR;
                }
                else
                {
                    t->rate_base = t->rate_target;
                    t->kind = NDS_AQ_KIND_CUBIC;
                    if (payload != 0u)
                    {
                        t->invert = invert;
                    }
                }
                t->rate_target = rate;
            }
        }
        if ((opcode == nGCAnimEvent32Wait) ||
            (opcode == nGCAnimEvent32SetValBlock) ||
            (opcode == nGCAnimEvent32SetValRateBlock) ||
            (opcode == nGCAnimEvent32SetVal0RateBlock) ||
            (opcode == nGCAnimEvent32SetValAfterBlock))
        {
            wait += (f32)payload;
        }
    }
    while (NDS_FCMP_LE0(wait));
    if (out_tracks != NULL)
    {
        /* The whole script's (ndsShieldPoseScriptTracks). */
        const u32 limit = h->template_token_count;
        u32 at = view->template_first[template_id];

        for (;; at++)
        {
            u32 key;
            u32 opcode;

            if ((at >= limit) ||
                (view->template_tokens[at] >= h->command_count))
            {
                return FALSE;
            }
            key = view->command_keys[view->template_tokens[at]];
            opcode = view->command_ops[key & 0x0fu];
            if (opcode == nGCAnimEvent32End)
            {
                break;
            }
            if ((opcode != nGCAnimEvent32Wait) && (opcode != ANIM_CMD_12))
            {
                tracks |= view->command_flags[(key >> 4) & 0x3fu];
            }
        }
        *out_tracks = tracks;
    }
    for (left = used; left != 0u; left &= left - 1u)
    {
        const u32 bit = (u32)__builtin_ctz(left);
        const NDSShieldPoseTrack *t = &track[bit];
        const s32 length =
            (((still >> bit) & 1u) != 0u) ? 0 : (t->length + play_q);
        f32 value;
        s32 out;

        /* ndsAnimEvalQ's three arms. */
        if (((still >> bit) & 1u) != 0u)
        {
            out = t->value_base;
        }
        else if (t->kind == NDS_AQ_KIND_STEP)
        {
            out = (t->invert <= length) ? t->value_target : t->value_base;
        }
        else if (t->kind == NDS_AQ_KIND_LINEAR)
        {
            out = ndsAnimClamp64((s64)t->value_base +
                ((((s64)length * t->rate_base) +
                  (1 << (NDS_AQ_RF - 1))) >> NDS_AQ_RF));
        }
        else
        {
            s64 acc;

            if ((length != basis_length) || (t->invert != basis_invert))
            {
                const s32 lenc = ndsAnimClamp(length, NDS_AQ_LEN_MAX);
                const s32 x = ndsAnimClamp((s32)((((s64)length * t->invert) +
                    ((s64)1 << (NDS_AQ_TSH - 1))) >> NDS_AQ_TSH), NDS_AQ_T_MAX);
                const s32 x2 =
                    (s32)((((s64)x * x) + (NDS_AQ_BONE / 2)) >> NDS_AQ_BF);
                const s32 x3 =
                    (s32)((((s64)x2 * x) + (NDS_AQ_BONE / 2)) >> NDS_AQ_BF);

                h_vt = (3 * x2) - (2 * x3);
                h_vb = NDS_AQ_BONE - h_vt;
                h_rb = (s32)((((s64)lenc * ((x2 - (2 * x)) + NDS_AQ_BONE)) +
                    (1 << (NDS_AQ_VF - 1))) >> NDS_AQ_VF);
                h_rt = (s32)((((s64)lenc * (x2 - x)) +
                    (1 << (NDS_AQ_VF - 1))) >> NDS_AQ_VF);
                basis_length = length;
                basis_invert = t->invert;
            }
            acc = (s64)t->value_base * h_vb;
            acc += (s64)t->value_target * h_vt;
            acc += (s64)t->rate_base * h_rb;
            acc += (s64)t->rate_target * h_rt;
            out = ndsAnimClamp64((acc + (NDS_AQ_BONE / 2)) >> NDS_AQ_BF);
        }
        value = ndsAnimFixedToF32(out, NDS_AQ_VF);
        if ((scale != NULL) && (bit >= 4u) && (bit <= 6u))
        {
            value *= (&scale->x)[bit - 4u];
        }
        *(f32 *)(void *)((u8 *)dobj + sNdsShieldPoseTrackOffset[bit]) = value;
    }
    dobj->anim_frame = (ended != 0u) ? wait : angle;
    if (ended != 0u)
    {
        dobj->parent_gobj->anim_frame = wait;
        sNdsShieldPoseEnded = 1u;
    }
    return TRUE;
}

static s32 NDS_SHIELD_POSE_CODE ndsShieldPoseApplyScript(
    const NDSShieldPoseView *view, DObj *dobj, u16 handle, f32 angle,
    u32 *out_tracks, Vec3f *scale)
{
    AObjEvent32 stack_scratch[NDS_SHIELD_POSE_MAX_SCRATCH_WORDS];
    AObjEvent32 *scratch = (view->scratch != NULL) ? view->scratch : stack_scratch;

    if (dobj == NULL)
    {
        return FALSE;
    }
    gNdsAnimAttachCount++;
    ndsFtNoteAttach(dobj->parent_gobj);
    ndsFtPoseNoteKinds(dobj);
    if (((dobj->parent_gobj->flags & GOBJ_FLAG_NOANIM) == 0u) &&
        (ndsShieldPosePlayScript(view, dobj, handle, angle, out_tracks,
                                 scale) != FALSE))
    {
        dobj->anim_joint.event32 = NULL;
        if (dobj->aobj != NULL)
        {
            gcRemoveAObjFromDObj(dobj);
        }
        dobj->anim_wait = AOBJ_ANIM_NULL;
        return TRUE;
    }
    sNdsShieldPoseEnded = 1u;
    if (ndsShieldPoseUnpackScript(view, handle, scratch) == FALSE)
    {
        return FALSE;
    }
    if (out_tracks != NULL)
    {
        *out_tracks = ndsShieldPoseScriptTracks(scratch,
                                                view->h->scratch_words);
    }
    ndsBaseGcAddDObjAnimJoint(dobj, scratch, angle);
    gcParseDObjAnimJoint(dobj);
    /* A content on its own proportions (translate_scales, a P6 look) plays
     * its guard as the source does, through the scaled player
     * (2026-10-18: Palutena's raw ShieldPose file was 22 KB of a four-heavy
     * match's heap). */
    if (scale != NULL)
    {
        lbCommonPlayTranslateScaledDObjAnim(dobj, scale);
    }
    else
    {
        gcPlayDObjAnimJoint(dobj);
    }
    dobj->anim_joint.event32 = NULL;
    gcRemoveAObjFromDObj(dobj);
    dobj->anim_wait = AOBJ_ANIM_NULL;
    return TRUE;
}

/* Which blob each scratch row was last decoded from (P2-2p8). The scratch is
 * shared by every guarding fighter, so each apply decodes its base rows again
 * (~3.8K ticks an all-joint apply); a row that already holds this blob's
 * values, decoded in this heap generation, is left as it is. Only
 * ndsShieldPoseRefreshBaseRow writes the scratch. */
static const void *sNdsShieldPoseScratchOwner[NDS_SHIELD_POSE_BASE_LIMIT];
static u32 sNdsShieldPoseScratchGeneration;
__attribute__((used)) volatile u32 gNdsShieldPoseBaseMemoHits;

static s32 NDS_SHIELD_POSE_HOT_CODE ndsShieldPoseRefreshBaseRow(
    const NDSShieldPoseView *view, u32 row)
{
    u32 i;

    if ((row >= view->h->base_count) ||
        (view->base_offsets[row] >= view->h->base_data_bytes))
    {
        return FALSE;
    }
    if (view->base != sNdsShieldPoseDObjScratch)
    {
        /* A content package's own rows, decoded once when it loaded. */
        return TRUE;
    }
    if (sNdsShieldPoseScratchGeneration != gNdsTaskmanHeapGeneration)
    {
        for (i = 0u; i < NDS_SHIELD_POSE_BASE_LIMIT; i++)
        {
            sNdsShieldPoseScratchOwner[i] = NULL;
        }
        sNdsShieldPoseScratchGeneration = gNdsTaskmanHeapGeneration;
    }
    if (sNdsShieldPoseScratchOwner[row] == (const void *)view->h)
    {
        NDS_DIAG(gNdsShieldPoseBaseMemoHits++);
        return TRUE;
    }
    sNdsShieldPoseScratchOwner[row] = NULL;
    if (ndsShieldPoseDecodeBaseRow(view, row, &sNdsShieldPoseDObjScratch[row]) == FALSE)
    {
        return FALSE;
    }
    sNdsShieldPoseScratchOwner[row] = (const void *)view->h;
    return TRUE;
}

/* One dobj_lookup row: its translate and rotate from the package, unit
 * scale, no list. */
static s32 NDS_SHIELD_POSE_HOT_CODE ndsShieldPoseDecodeBaseRow(
    const NDSShieldPoseView *view, u32 row, DObjDesc *dst)
{
    const u8 *src;
    const u8 *end = view->base_data + view->h->base_data_bytes;
    f32 *out;
    u32 mask;
    u32 i;

    src = view->base_data + view->base_offsets[row];
    if (src >= end)
    {
        return FALSE;
    }
    out = &dst->translate.x;
    mask = *src++;
    dst->id = (s32)row;
    dst->dl = NULL;
    for (i = 0u; i < 6u; i++)
    {
        s32 value = 0;

        if ((mask & (1u << i)) != 0u)
        {
            if ((size_t)(end - src) < 2u)
            {
                return FALSE;
            }
            value = (s32)(s16)((u16)src[0] | ((u16)src[1] << 8));
            src += 2;
        }
        out[i] = ndsShieldPoseQToF32(
            value, (i < 3u) ? NDS_SHIELD_POSE_BASE_TRA_FRAC
                             : NDS_SHIELD_POSE_BASE_ROT_FRAC);
    }
    dst->scale.x = dst->scale.y = dst->scale.z = 1.0F;
    return TRUE;
}

static s32 NDS_SHIELD_POSE_CODE ndsShieldPoseRefreshBaseAll(
    const NDSShieldPoseView *view)
{
    u32 i;

    for (i = 0u; i < view->h->base_count; i++)
    {
        if (ndsShieldPoseRefreshBaseRow(view, i) == FALSE)
        {
            return FALSE;
        }
    }
    return TRUE;
}

s32 ndsShieldPoseResolveExternalFixup(u32 owner_asset, u32 dep_asset,
                                      u32 target_offset, void **resolved)
{
    s32 package = ndsShieldPosePackageForAssets(owner_asset, dep_asset);
    NDSShieldPoseView view;
    const NDSShieldPoseAssetDesc *desc;
    u32 sector;

    if (package < 0)
    {
        return 0;
    }
    if ((resolved == NULL) ||
        (ndsShieldPoseGetView((u32)package, &view) == FALSE))
    {
        gNdsShieldPoseNativeFixupRejectCount++;
        /* A polygon Main whose base package is not staged in this build
         * keeps the raw file: every one of its nine fixups misses the same
         * way, and ndsShieldPoseNativeSelected then sees source pointers. */
        return (ndsShieldPosePolygonMainPackage(owner_asset, dep_asset) >= 0)
                   ? 0 : -1;
    }
    desc = ndsShieldPoseDesc((u32)package);
    if (target_offset == desc->dobj_offset)
    {
        *resolved = view.base;
        gNdsShieldPoseNativeFixupCount++;
        return 1;
    }
    for (sector = 0u; sector < 8u; sector++)
    {
        if (target_offset == desc->table_offsets[sector])
        {
            *resolved = (void *)&view.handles[sector * view.h->joint_count];
            gNdsShieldPoseNativeFixupCount++;
            return 1;
        }
    }
    gNdsShieldPoseNativeFixupRejectCount++;
    return -1;
}

/* A joint past the package's table: the source reads the table's NULL
 * terminator there (every guard table ends with one), so the joint gets no
 * script -- a content whose skeleton has more joints than its guard file
 * covers (Palutena: Peach's 29-entry tables, 30 joints from XRotN). Its old
 * script must not stay behind for the source's parser. */
static void ndsShieldPoseApplyNone(DObj *dobj)
{
    AObj *aobj;

    for (aobj = dobj->aobj; aobj != NULL; aobj = aobj->next)
    {
        aobj->kind = nGCAnimKindNone;
    }
    dobj->anim_joint.event32 = NULL;
    dobj->anim_wait = AOBJ_ANIM_NULL;
    if (dobj->aobj != NULL)
    {
        gcRemoveAObjFromDObj(dobj);
    }
}

s32 ndsShieldPoseTryApplySingle(DObj *dobj, f32 angle)
{
    FTStruct *fp;
    NDSShieldPoseView view;
    s32 package;
    u32 sector;
    s32 i;
    s32 joint_num = 0;
    u16 handle;
    u32 hint = nFTPartsJointYRotN;

    if ((dobj == NULL) || (dobj->parent_gobj == NULL))
    {
        return 0;
    }
    fp = ftGetStruct(dobj->parent_gobj);
    package = ndsShieldPosePackageForFighter(fp);
    if (package < 0)
    {
        return 0;
    }
    sector = (u32)fp->status_vars.common.guard.angle_i;
    if (ndsShieldPoseNativeSelected(fp, (u32)package, sector, &view) == FALSE)
    {
        return 0;
    }
    for (i = nFTPartsJointXRotN; i < ARRAY_COUNT(fp->joints); i++)
    {
        if ((fp->joints[i] != NULL)
            /* EXTRA's static parts are left out of the count
             * (StaticPart.asm fix_ftCommonGuardUpdateJoints_). */
            && (ndsP4GuardSkips(fp, i) == FALSE)
            )
        {
            joint_num++;
        }
    }
    joint_num--;
    if ((joint_num < 0) || ((u32)joint_num >= view.h->base_count))
    {
        dobj->anim_joint.event32 = NULL;
        dobj->anim_wait = AOBJ_ANIM_NULL;
        gNdsShieldPoseDecodeFailCount++;
        return -1;
    }
    if ((u32)joint_num >= view.h->joint_count)
    {
        ndsShieldPoseApplyNone(dobj);
        if (ndsShieldPoseRefreshBaseRow(&view, (u32)joint_num) == FALSE)
        {
            gNdsShieldPoseDecodeFailCount++;
            return -1;
        }
        gNdsShieldPoseSingleApplyCount++;
        return 1;
    }
    handle = view.handles[(sector * view.h->joint_count) + (u32)joint_num];
    if ((handle == NDS_SHIELD_POSE_NULL_HANDLE) ||
        (ndsShieldPoseApplyScript(&view, dobj, handle, angle, NULL,
                                  ndsShieldPoseJointScale(fp, dobj, &hint)) ==
         FALSE) ||
        (ndsShieldPoseRefreshBaseRow(&view, (u32)joint_num) == FALSE))
    {
        dobj->anim_joint.event32 = NULL;
        dobj->anim_wait = AOBJ_ANIM_NULL;
        gNdsShieldPoseDecodeFailCount++;
        return -1;
    }
    gNdsShieldPoseSingleApplyCount++;
    return 1;
}

/* A HELD SHIELD STANDS STILL (2026-12-24; from 2026-10-12 only the scripts' values were
 * kept).
 *
 * The source makes the whole guard pose anew in every tick a fighter shields
 * (ftCommonGuardInitJoints): each joint's script is parsed and played, then blended with
 * the rest pose by how far the stick is out, and all his world places are marked, 23 to
 * 84K ticks. A held shield repeats it: in 376 shield ticks of four matches the stick was
 * the last tick's in 338.
 *
 * What a tick does to a joint depends on the fighter's package and the stick, and is one
 * of three things. A track of the joint's script gets the same value whatever it held; one
 * that no script sets goes from where it stands towards the rest pose, by the stick's
 * range, and is there at once with the stick at rest; and XRotN's own, which the source
 * does not blend, stay as they are. So for each posed joint a value a track is kept, a slot
 * a player: what the tick gives it, or what it goes towards. A tick of the same stick
 * looks which tracks do not stand there, nearly always none, and does those. (On a sloped
 * floor the legs are bent behind it, nds_ft_slope.c, and are among them each time.)
 *
 * That goes for the shield's first tick too, when the joints' players have to be stopped
 * as well, and for its own joint (YRotN) before that, while the guard's clip still plays
 * (ftCommonGuardUpdateJoints). Another stick goes the source's way, and what that gives is
 * kept from then on.
 *
 * Every tick begins with no world place of the fighter known, here too: a picture drawn
 * since the last one has worked some out, and how many pictures there are must not show.
 *
 * The slots lie in the framebuffer's tail past the fighter packets
 * (ndsFighterPacketArenaTail): no memory of their own. A computer player tilts the stick
 * for a tick or two at the end of a shield, so a VS battle has a second slot for a stick
 * that is out, or the pose at rest would be made again each time. */
extern u8 *ndsFighterPacketArenaTail(u32 *out_bytes);
extern u32 gNdsFtAttachCount[4];
extern void ndsBaseFTCommonGuardUpdateShieldAngle(FTStruct *fp);
extern void ndsBaseFTCommonGuardUpdateShieldCollision(FTStruct *fp);

typedef struct NDSShieldHeldJoint
{
    DObj *dobj;             /* where the last tick had it: XRotN and YRotN are taken
                             * out and made anew by some motions */
    u16 tracks;             /* its script's, and BLENDED */
    u16 id;                 /* FTParts.joint_id */
    u32 at[9];              /* rotate, translate, scale: the floats' words */
} NDSShieldHeldJoint;

typedef struct NDSShieldHeld
{
    const GObj *gobj;
    u32 heap_generation;
    u32 chain;              /* the shield's ticks this has been put down in
                             * (NDSShieldChain) */
    u32 speed;              /* floats' words, these four */
    u32 angle;
    u32 range;
    u32 scale;              /* YRotN's, the shield's size, and the health it is of */
    s32 health;
    f32 gobj_frame;
    s32 lr;
    s16 fkind;
    s8 stick_x;
    s8 stick_y;
    u8 content;
    u8 sector;
    u8 valid;
    u8 ended;               /* sNdsShieldPoseEnded: good for a held shield, not for one
                             * that goes up */
    u8 nodes;               /* of the tree from XRotN down */
    u8 joints;              /* those of them that the guard poses */
    u8 scaled;              /* fp->is_have_translate_scale */
    u8 unused;
    u32 posed[2];           /* and which they are */
    NDSShieldHeldJoint joint[];
} NDSShieldHeld;

#define NDS_SHIELD_HELD_JOINTS \
    ((NDS_SHIELD_HELD_BYTES - (u32)sizeof(NDSShieldHeld)) / (u32)sizeof(NDSShieldHeldJoint))
_Static_assert(NDS_SHIELD_HELD_JOINTS >= 34u, "a shield's slot is short of joints");

__attribute__((used)) volatile u32 gNdsShieldHeldTicks;
__attribute__((used)) volatile u32 gNdsShieldHeldRaised;
__attribute__((used)) volatile u32 gNdsShieldHeldKept;

static u32 ndsShieldPoseF32Bits(f32 value)
{
    u32 bits;

    __builtin_memcpy(&bits, &value, sizeof(bits));
    return bits;
}

static inline f32 ndsShieldPoseBitsF32(u32 bits)
{
    f32 value;

    __builtin_memcpy(&value, &bits, sizeof(value));
    return value;
}

/* The DObj field of a joint's track, by its bit (TraI never: the decode refuses
 * it). */
static inline u32 *ndsShieldPoseTrackField(DObj *dobj, u32 bit)
{
    return (u32 *)(void *)((u8 *)dobj + sNdsShieldPoseTrackOffset[bit]);
}

/* A player's guard ticks that follow each other without anything between them: the same
 * status, whose clock goes on by one, and no motion or script begun by the fighter. Only
 * then are the joints' players as the last tick left them, stopped. A shield that is taken
 * for the last one going on keeps its motion's 16-bit scripts in the joints, which the
 * fighter's next step reads as 32-bit ones: the game hangs. It did twice: a motion that the
 * pose engine binds is no attach (lbCommonAddFighterPartsFigatree; 2026-12-24), and the
 * status and its clock do not tell either: a shield hit, let go, raised and hit again while
 * it rose came to its first tick, behind the hit's pause, one past the old hit's last
 * (2026-12-25, a random hand after 45 minutes). So the bound motions are counted, too. */
typedef struct NDSShieldChain
{
    const FTStruct *fp;
    u32 heap_generation;
    u32 attach_count;
    u32 bind_count;
    u32 tics;
    s32 status_id;
    u32 number;
} NDSShieldChain;
static NDSShieldChain sNdsShieldChains[4];

/* At a guard tick: the number of its chain. */
static u32 NDS_SHIELD_POSE_CODE ndsShieldChainNumber(const FTStruct *fp)
{
    NDSShieldChain *chain = &sNdsShieldChains[(u32)fp->player & 3u];

    if ((chain->fp != fp) || (chain->status_id != fp->status_id) ||
        (fp->status_total_tics != (chain->tics + 1u)) ||
        (chain->attach_count != gNdsFtAttachCount[(u32)fp->player & 3u]) ||
        (chain->bind_count != gNdsFtBindCount[(u32)fp->player & 3u]) ||
        (chain->heap_generation != gNdsTaskmanHeapGeneration))
    {
        chain->number++;
    }
    return chain->number;
}

/* Behind it, whichever way it went. */
static u32 NDS_SHIELD_POSE_CODE ndsShieldChainNote(const FTStruct *fp)
{
    NDSShieldChain *chain = &sNdsShieldChains[(u32)fp->player & 3u];

    chain->fp = fp;
    chain->heap_generation = gNdsTaskmanHeapGeneration;
    chain->attach_count = gNdsFtAttachCount[(u32)fp->player & 3u];
    chain->bind_count = gNdsFtBindCount[(u32)fp->player & 3u];
    chain->tics = fp->status_total_tics;
    chain->status_id = fp->status_id;
    return chain->number;
}

static NDSShieldHeld *ndsShieldHeldFor(const FTStruct *fp, u32 is_out)
{
    u32 bytes = 0u;
    u8 *slots = ndsFighterPacketArenaTail(&bytes);

    if (((u32)fp->player >= NDS_SHIELD_HELD_SLOTS) || (slots == NULL) ||
        (bytes < (NDS_SHIELD_HELD_SLOTS * NDS_SHIELD_HELD_BYTES)))
    {
        return NULL;
    }
    if ((is_out != 0u) && (sNdsShieldHeldOut != NULL) &&
        (sNdsShieldPoseLoadedGeneration == gNdsTaskmanHeapGeneration))
    {
        slots = sNdsShieldHeldOut;
    }
    return (NDSShieldHeld *)(void *)(slots + ((u32)fp->player * NDS_SHIELD_HELD_BYTES));
}

/* The slot, if it holds this fighter's pose for the stick as it is; the source's angle
 * and range are written as ftCommonGuardUpdateShieldAngle does. */
static NDSShieldHeld * __attribute__((noinline, optimize("O2"), target("arm")))
ndsShieldHeldFind(const GObj *fighter_gobj, FTStruct *fp)
{
    ftCommonGuardStatusVars *guard = &fp->status_vars.common.guard;
    const s8 stick_x = fp->input.pl.stick_range.x;
    const s8 stick_y = fp->input.pl.stick_range.y;
    /* A shield that was hit keeps its angle whatever the stick does. */
    const u32 is_hit = (fp->status_id == nFTCommonStatusGuardSetOff) ? 1u : 0u;
    NDSShieldHeld *held = ndsShieldHeldFor(fp, (is_hit != 0u) ?
        ndsShieldPoseF32Bits(guard->shield_rotate_range) :
        ((u32)(u8)stick_x | (u32)(u8)stick_y));

    if ((held == NULL) || (held->valid != 1u) || (held->gobj != fighter_gobj) ||
        (held->heap_generation != gNdsTaskmanHeapGeneration) ||
        (held->fkind != (s16)fp->fkind) || (held->content != (u8)fp->nds_p4_content) ||
        (held->scaled != ((fp->is_have_translate_scale != FALSE) ? 1u : 0u)) ||
        ((fighter_gobj->flags & GOBJ_FLAG_NOANIM) != 0u))
    {
        return NULL;
    }
    if (is_hit == 0u)
    {
        if ((held->stick_x == stick_x) && (held->stick_y == stick_y) &&
            (held->lr == fp->lr))
        {
            guard->angle_i = held->sector;
            guard->angle_f = ndsShieldPoseBitsF32(held->angle);
            guard->shield_rotate_range = ndsShieldPoseBitsF32(held->range);
            return held;
        }
        ndsBaseFTCommonGuardUpdateShieldAngle(fp);
    }
    if ((guard->angle_i != (s32)held->sector) ||
        (ndsShieldPoseF32Bits(guard->angle_f) != held->angle) ||
        (ndsShieldPoseF32Bits(guard->shield_rotate_range) != held->range))
    {
        return NULL;
    }
    if (is_hit == 0u)
    {
        held->stick_x = stick_x;
        held->stick_y = stick_y;
        held->lr = fp->lr;
    }
    return held;
}

/* No motion script runs, no material animates and no joint but the guard's plays
 * anything: then the pose is all that a tick of the guard makes. The whole fighter is
 * walked for it, once a chain: a script is started by an attach, and those are counted.
 * (XRotN's wait is the guard's, END where it is posed and not blended.) */
static s32 NDS_SHIELD_POSE_CODE ndsShieldHeldAlone(const FTStruct *fp)
{
    const MObj *mobj;
    u32 i;

    if (fp->motion_id == -2)
    {
        return FALSE;
    }
    for (i = 0u; i < ARRAY_COUNT(fp->motion_scripts[0]); i++)
    {
        if ((fp->motion_scripts[0][i].p_script != NULL) ||
            (fp->motion_scripts[1][i].p_script != NULL))
        {
            return FALSE;
        }
    }
    for (i = 0u; i < ARRAY_COUNT(fp->joints); i++)
    {
        const DObj *joint = fp->joints[i];

        if (joint == NULL)
        {
            continue;
        }
        if ((i != (u32)nFTPartsJointXRotN) &&
            NDS_FCMP_NE_C(joint->anim_wait, AOBJ_ANIM_NULL))
        {
            return FALSE;
        }
        for (mobj = joint->mobj; mobj != NULL; mobj = mobj->next)
        {
            if (NDS_FCMP_NE_C(mobj->anim_wait, AOBJ_ANIM_NULL))
            {
                return FALSE;
            }
        }
    }
    return TRUE;
}

static inline __attribute__((always_inline, target("arm"))) u32
ndsShieldHeldDiffers(const NDSShieldHeldJoint *joint)
{
    const u32 *rotate = (const u32 *)(const void *)&joint->dobj->rotate.vec.f;
    const u32 *translate = (const u32 *)(const void *)&joint->dobj->translate.vec.f;
    u32 differs = (rotate[0] ^ joint->at[0]) | (rotate[1] ^ joint->at[1]) |
        (rotate[2] ^ joint->at[2]) | (translate[0] ^ joint->at[3]) |
        (translate[1] ^ joint->at[4]) | (translate[2] ^ joint->at[5]);

    if ((joint->tracks & NDS_SHIELD_HELD_SCALES) != 0u)
    {
        const u32 *scale = (const u32 *)(const void *)&joint->dobj->scale.vec.f;

        differs |= (scale[0] ^ joint->at[6]) | (scale[1] ^ joint->at[7]) |
            (scale[2] ^ joint->at[8]);
    }
    return differs;
}

/* A tick of the guard for a joint that does not stand as kept. Whether it has moved. */
static u32 NDS_SHIELD_POSE_HOT_CODE ndsShieldHeldSettle(NDSShieldHeldJoint *joint,
                                                        u32 range)
{
    u32 *at = joint->at;
    u32 moved = 0u;
    u32 bit;

    for (bit = 0u; bit < 10u; bit++)
    {
        u32 *field;

        if (bit == 3u)
        {
            continue;
        }
        field = ndsShieldPoseTrackField(joint->dobj, bit);
        if (*field != *at)
        {
            if (((joint->tracks >> bit) & 1u) != 0u)
            {
                *field = *at;
                moved = 1u;
            }
            else if ((bit >= 7u) || ((joint->tracks & NDS_SHIELD_HELD_BLENDED) == 0u))
            {
                *at = *field;           /* not the guard's */
            }
            else if (range == 0u)
            {
                *field = *at;
                moved = 1u;
            }
            else
            {
                /* ftCommonGuardGetJointTransform */
                const f32 rest = ndsShieldPoseBitsF32(*at);
                const u32 value = ndsShieldPoseF32Bits(
                    ((ndsShieldPoseBitsF32(*field) - rest) *
                     ndsShieldPoseBitsF32(range)) + rest);

                if (value != *field)
                {
                    *field = value;
                    moved = 1u;
                }
            }
        }
        at++;
    }
    return moved;
}

/* The shield goes up: the joints' players are stopped, in the tree that the pose was kept
 * of. (The source's way does this to them too.) */
static s32 NDS_SHIELD_POSE_LONG_CODE ndsShieldHeldStop(NDSShieldHeld *held, DObj *root)
{
    NDSShieldHeldJoint *joint = held->joint;
    DObj *current;
    u32 node = 0u;

    for (current = root; current != NULL;
         current = lbCommonGetTreeDObjNextFromRoot(current, root), node++)
    {
        if (node >= held->nodes)
        {
            return FALSE;
        }
        current->anim_wait = AOBJ_ANIM_NULL;
        if (((held->posed[node >> 5] >> (node & 31u)) & 1u) == 0u)
        {
            continue;
        }
        if (ftGetParts(current)->joint_id != joint->id)
        {
            return FALSE;
        }
        joint->dobj = current;
        current->anim_joint.event32 = NULL;
        if (current->aobj != NULL)
        {
            gcRemoveAObjFromDObj(current);
        }
        current->anim_frame = ndsShieldPoseBitsF32(held->angle);
        joint++;
    }
    return (node == held->nodes) ? TRUE : FALSE;
}

/* ftCommonGuardInitJoints where the pose is kept. FALSE: it is not, the source's way. */
s32 NDS_SHIELD_POSE_HOT_CODE ndsShieldHeldTick(GObj *fighter_gobj, FTStruct *fp)
{
    const u32 chain = ndsShieldChainNumber(fp);
    NDSShieldHeld *held = ndsShieldHeldFind(fighter_gobj, fp);
    DObj *root = fp->joints[nFTPartsJointXRotN];
    DObj *yrotn = fp->joints[nFTPartsJointYRotN];
    NDSShieldHeldJoint *joint;
    const NDSShieldHeldJoint *end;
    u32 moved = 0u;

    if ((held == NULL) || (held->speed != ndsShieldPoseF32Bits(root->anim_speed)))
    {
        return FALSE;
    }
    ndsFtPoseLook(fighter_gobj);
    if (held->chain != chain)
    {
        if ((held->ended != 0u) || (ndsShieldHeldStop(held, root) == FALSE) ||
            (ndsShieldHeldAlone(fp) == FALSE))
        {
            return FALSE;
        }
        held->chain = chain;
        gNdsShieldHeldRaised++;
        moved = 1u;
    }
    joint = held->joint;
    for (end = joint + held->joints; joint != end; joint++)
    {
        if (ndsShieldHeldDiffers(joint) != 0u)
        {
            moved |= ndsShieldHeldSettle(joint, held->range);
        }
        if ((joint->tracks & NDS_SHIELD_HELD_BLENDED) == 0u)
        {
            /* XRotN's: the fighter's own motion step plays it out in every tick. */
            joint->dobj->anim_frame = ndsShieldPoseBitsF32(held->angle);
            joint->dobj->anim_wait = AOBJ_ANIM_END;
        }
    }
    fp->anim_desc.flags.is_anim_joint = TRUE;
    fighter_gobj->anim_frame = held->gobj_frame;
    if (fp->anim_desc.flags.is_use_transn_joint)
    {
        fp->anim_vel = fp->joints[nFTPartsJointTransN]->translate.vec.f;
    }
    if ((held->health != fp->shield_health) ||
        (held->scale != ndsShieldPoseF32Bits(yrotn->scale.vec.f.x)))
    {
        ndsBaseFTCommonGuardUpdateShieldCollision(fp);
        held->health = fp->shield_health;
        held->scale = ndsShieldPoseF32Bits(yrotn->scale.vec.f.x);
        moved = 1u;
    }
    if (moved != 0u)
    {
        ftParamsUpdateFighterPartsTransform(fp->joints[nFTPartsJointTopN]);
    }
    else
    {
        /* The joints' own matrices hold. */
        ftParamsUpdateFighterPartsTransformAll(fp->joints[nFTPartsJointTopN]);
    }
    (void)ndsShieldChainNote(fp);
    gNdsShieldHeldTicks++;
    return TRUE;
}

/* ftCommonGuardUpdateJoints, a tick of the shield going up: the guard's clip moves the
 * fighter, and the shield's joint has its guard pose already. FALSE: the source's way. */
s32 NDS_SHIELD_POSE_LONG_CODE ndsShieldHeldRise(GObj *fighter_gobj, FTStruct *fp)
{
    NDSShieldHeld *held;
    NDSShieldHeldJoint *joint;
    DObj *yrotn = fp->joints[nFTPartsJointYRotN];

    if (fp->is_shield == FALSE)
    {
        return TRUE;            /* none yet, and nothing to do */
    }
    held = ndsShieldHeldFind(fighter_gobj, fp);
    if ((held == NULL) || (held->ended != 0u) || (held->joints == 0u) ||
        (held->speed != ndsShieldPoseF32Bits(yrotn->anim_speed)))
    {
        return FALSE;
    }
    joint = &held->joint[held->joints - 1u];
    if ((joint->id != (u16)nFTPartsJointYRotN) ||
        ((joint->tracks & NDS_SHIELD_HELD_BLENDED) == 0u))
    {
        return FALSE;
    }
    joint->dobj = yrotn;
    /* Over the pose that the clip begins with; and the joint is the shield's from here. */
    ndsFtPoseLook(fighter_gobj);
    (void)ndsShieldHeldSettle(joint, held->range);
    ndsFtPoseJointTaken(yrotn);
    yrotn->anim_joint.event32 = NULL;
    if (yrotn->aobj != NULL)
    {
        gcRemoveAObjFromDObj(yrotn);
    }
    yrotn->anim_frame = ndsShieldPoseBitsF32(held->angle);
    yrotn->anim_wait = AOBJ_ANIM_NULL;
    ndsBaseFTCommonGuardUpdateShieldCollision(fp);
    ftParamsUpdateFighterPartsTransformAll(yrotn);
    return TRUE;
}

/* Behind an InitJoints that went the source's way: what it gives each joint. */
void NDS_SHIELD_POSE_LONG_CODE ndsShieldHeldKeep(GObj *fighter_gobj, FTStruct *fp)
{
    const ftCommonGuardStatusVars *guard = &fp->status_vars.common.guard;
    NDSShieldHeld *held =
        ndsShieldHeldFor(fp, ndsShieldPoseF32Bits(guard->shield_rotate_range));
    DObj *root = fp->joints[nFTPartsJointXRotN];
    const DObj *yrotn = fp->joints[nFTPartsJointYRotN];
    const u32 nodes = sNdsShieldPoseNodes;
    const u32 chain = ndsShieldChainNote(fp);
    u8 row_of[ARRAY_COUNT(fp->joints)];
    NDSShieldHeldJoint *joint;
    DObj *current;
    u32 node = 0u;
    u32 at_joint = nFTPartsJointCommonStart;
    u32 row = 1u;
    u32 i;

    sNdsShieldPoseNodes = 0u;
    if (held == NULL)
    {
        return;
    }
    held->valid = 0u;
    if ((nodes == 0u) || (nodes > NDS_SHIELD_HELD_NODES) ||
        ((fighter_gobj->flags & GOBJ_FLAG_NOANIM) != 0u) ||
        (ndsShieldHeldAlone(fp) == FALSE))
    {
        return;
    }
    /* The rows of the rest pose as the source's blend takes them: one a joint from
     * nFTPartsJointCommonStart on, then YRotN's. */
    for (i = nFTPartsJointCommonStart; i < ARRAY_COUNT(fp->joints); i++)
    {
        row_of[i] = 0u;
        if ((fp->joints[i] != NULL) &&
            ((fp->nds_p4_content == 0u) || (ndsP4GuardSkips(fp, (s32)i) == FALSE)))
        {
            row_of[i] = (u8)row++;
        }
    }
    row_of[nFTPartsJointYRotN] = (u8)row;
    held->posed[0] = 0u;
    held->posed[1] = 0u;
    joint = held->joint;
    for (current = root; current != NULL;
         current = lbCommonGetTreeDObjNextFromRoot(current, root), node++)
    {
        u32 tracks = (node < nodes) ? sNdsShieldPoseNodeTracks[node] :
            NDS_SHIELD_HELD_UNREAD;
        const DObjDesc *rest = NULL;
        const Vec3f *scale = NULL;
        u32 bit;

        if (tracks == 0u)
        {
            continue;
        }
        /* (TraI is a track the decode does not have.) */
        if (((tracks & 8u) != 0u) || (ftGetParts(current) == NULL) ||
            (joint == (held->joint + NDS_SHIELD_HELD_JOINTS)))
        {
            return;
        }
        held->posed[node >> 5] |= 1u << (node & 31u);
        tracks &= 0x3ffu;
        if (NDS_FCMP_EQ_C(current->anim_wait, AOBJ_ANIM_NULL))
        {
            /* The tree has the joints in their array's order. */
            i = nFTPartsJointYRotN;
            if (current != yrotn)
            {
                while ((at_joint < ARRAY_COUNT(fp->joints)) &&
                       (fp->joints[at_joint] != current))
                {
                    at_joint++;
                }
                i = at_joint;
            }
            if ((i >= ARRAY_COUNT(fp->joints)) || (row_of[i] == 0u))
            {
                return;
            }
            tracks |= NDS_SHIELD_HELD_BLENDED;
            rest = &fp->attr->dobj_lookup[row_of[i]];
            if (fp->is_have_translate_scale != FALSE)
            {
                scale = &fp->attr->translate_scales[i];
            }
        }
        if (current == yrotn)
        {
            tracks &= ~NDS_SHIELD_HELD_SCALES;  /* the shield's size is written over it */
        }
        joint->dobj = current;
        joint->tracks = (u16)tracks;
        joint->id = ftGetParts(current)->joint_id;
        for (bit = 0u, i = 0u; bit < 10u; bit++)
        {
            u32 value;

            if (bit == 3u)
            {
                continue;
            }
            value = *ndsShieldPoseTrackField(current, bit);
            if ((rest != NULL) && (bit < 7u) && (((tracks >> bit) & 1u) == 0u))
            {
                if (bit < 3u)
                {
                    value = ndsShieldPoseF32Bits((&rest->rotate.x)[bit]);
                }
                else if (scale == NULL)
                {
                    value = ndsShieldPoseF32Bits((&rest->translate.x)[bit - 4u]);
                }
                else
                {
                    value = ndsShieldPoseF32Bits((&rest->translate.x)[bit - 4u] *
                                                 (&scale->x)[bit - 4u]);
                }
            }
            joint->at[i++] = value;
        }
        joint++;
    }
    if (node != nodes)
    {
        return;
    }
    held->gobj = fighter_gobj;
    held->heap_generation = gNdsTaskmanHeapGeneration;
    held->chain = chain;
    held->speed = ndsShieldPoseF32Bits(root->anim_speed);
    held->angle = ndsShieldPoseF32Bits(guard->angle_f);
    held->range = ndsShieldPoseF32Bits(guard->shield_rotate_range);
    held->scale = ndsShieldPoseF32Bits(yrotn->scale.vec.f.x);
    held->health = fp->shield_health;
    held->gobj_frame = fighter_gobj->anim_frame;
    held->lr = (fp->status_id != nFTCommonStatusGuardSetOff) ? fp->lr : 0;
    held->fkind = (s16)fp->fkind;
    held->content = (u8)fp->nds_p4_content;
    held->stick_x = fp->input.pl.stick_range.x;
    held->stick_y = fp->input.pl.stick_range.y;
    held->sector = (u8)guard->angle_i;
    held->ended = (u8)sNdsShieldPoseEnded;
    held->scaled = (fp->is_have_translate_scale != FALSE) ? 1u : 0u;
    held->nodes = (u8)nodes;
    held->joints = (u8)(joint - held->joint);
    held->valid = 1u;
    gNdsShieldHeldKept++;
}

s32 ndsShieldPoseTryApplyAll(DObj *root_dobj, f32 angle)
{
    FTStruct *fp;
    u32 nodes = 0u;
    NDSShieldPoseView view;
    s32 package;
    u32 sector;
    u32 joint = 0u;
    u32 hint = 0u;
    DObj *current;

    sNdsShieldPoseNodes = 0u;
    if ((root_dobj == NULL) || (root_dobj->parent_gobj == NULL))
    {
        return 0;
    }
    fp = ftGetStruct(root_dobj->parent_gobj);
    package = ndsShieldPosePackageForFighter(fp);
    if (package < 0)
    {
        return 0;
    }
    sector = (u32)fp->status_vars.common.guard.angle_i;
    if (ndsShieldPoseNativeSelected(fp, (u32)package, sector, &view) == FALSE)
    {
        return 0;
    }
    if (ndsShieldPoseRefreshBaseAll(&view) == FALSE)
    {
        gNdsShieldPoseDecodeFailCount++;
        return -1;
    }
    root_dobj->parent_gobj->anim_frame = angle;
    sNdsShieldPoseEnded = 0u;
    for (current = root_dobj; current != NULL;
         current = lbCommonGetTreeDObjNextFromRoot(current, root_dobj), joint++)
    {
        u16 handle;
        u32 tracks = 0u;
        const u32 node = nodes++;

        if (node < NDS_SHIELD_HELD_NODES)
        {
            sNdsShieldPoseNodeTracks[node] = 0u;
        }

        /* A static part takes no guard row and no animation
         * (lbCommonAddDObjAnimJointAll_extended_), nor does a joint the
         * content's guard tables never had (NDSP4Overrides.guard_skip). */
        if (ndsP4GuardSkipsDObj(current) != FALSE)
        {
            current->anim_wait = AOBJ_ANIM_NULL;
            joint--;
            continue;
        }
        if (joint >= view.h->joint_count)
        {
            /* Past the table: its NULL terminator (ndsShieldPoseApplyNone),
             * as lbCommonAddDObjAnimJointAll plays a NULL entry. */
            current->anim_wait = AOBJ_ANIM_NULL;
            continue;
        }
        handle = view.handles[(sector * view.h->joint_count) + joint];
        if (handle == NDS_SHIELD_POSE_NULL_HANDLE)
        {
            current->anim_wait = AOBJ_ANIM_NULL;
            continue;
        }
        if (ndsShieldPoseApplyScript(&view, current, handle, angle,
                                     &tracks,
                                     ndsShieldPoseJointScale(fp, current,
                                                             &hint)) == FALSE)
        {
            current->anim_joint.event32 = NULL;
            current->anim_wait = AOBJ_ANIM_NULL;
            gNdsShieldPoseDecodeFailCount++;
            ndsShieldPoseMarkBatchFailure(root_dobj->parent_gobj);
            return -1;
        }
        if (node < NDS_SHIELD_HELD_NODES)
        {
            sNdsShieldPoseNodeTracks[node] = (tracks > 0x3ffu) ?
                (u16)NDS_SHIELD_HELD_UNREAD : (u16)(NDS_SHIELD_HELD_POSED | tracks);
        }
    }
    if (joint < view.h->joint_count)
    {
        gNdsShieldPoseDecodeFailCount++;
        ndsShieldPoseMarkBatchFailure(root_dobj->parent_gobj);
        return -1;
    }
    sNdsShieldPoseNodes = nodes;
    sNdsShieldPoseBatchGObj = root_dobj->parent_gobj;
    sNdsShieldPoseBatchRoot = root_dobj;
    sNdsShieldPoseBatchPackage = (u8)package;
    sNdsShieldPoseBatchSector = (u8)sector;
    gNdsShieldPoseAllApplyCount++;
    return 1;
}

s32 ndsShieldPoseTryPlayBatch(GObj *fighter_gobj)
{
    NDSShieldPoseView view;
    DObj *current;
    u32 joint = 0u;

    if ((fighter_gobj == NULL) || (fighter_gobj != sNdsShieldPoseBatchGObj))
    {
        return 0;
    }
    if ((sNdsShieldPoseBatchRoot == NULL) ||
        (ndsShieldPoseGetView(sNdsShieldPoseBatchPackage, &view) == FALSE))
    {
        sNdsShieldPoseBatchGObj = NULL;
        return -1;
    }
    sNdsShieldPoseBatchGObj = NULL;
    ftMainPlayAnimEventsAll(fighter_gobj);
    for (current = sNdsShieldPoseBatchRoot; current != NULL;
         current = lbCommonGetTreeDObjNextFromRoot(current,
                                                   sNdsShieldPoseBatchRoot),
         joint++)
    {
        u16 handle;

        if (ndsP4GuardSkipsDObj(current) != FALSE)
        {
            current->anim_wait = AOBJ_ANIM_NULL;
            joint--;
            continue;
        }
        if (joint >= view.h->joint_count)
        {
            current->anim_wait = AOBJ_ANIM_NULL;
            continue;
        }
        handle = view.handles[
            ((u32)sNdsShieldPoseBatchSector * view.h->joint_count) + joint];
        current->anim_wait = (handle == NDS_SHIELD_POSE_NULL_HANDLE) ?
            AOBJ_ANIM_NULL : AOBJ_ANIM_END;
    }
    sNdsShieldPoseBatchRoot = NULL;
    if (joint < view.h->joint_count)
    {
        gNdsShieldPoseDecodeFailCount++;
        return -1;
    }
    gNdsShieldPoseBatchPlayCount++;
    return 1;
}

#if defined(NDS_LAB_SHIELD_VERIFY) && NDS_LAB_SHIELD_VERIFY
/* LAB (poke gNdsLabShieldHeldVerify = 1): each tick that ndsShieldHeldTick or Rise takes
 * is made the source's way as well, from the fighter as he was, and the two are compared. */
__attribute__((used, section(".data"))) volatile u32 gNdsLabShieldHeldVerify = 0u;
__attribute__((used)) volatile u32 gNdsLabShieldHeldChecked;
__attribute__((used)) volatile u32 gNdsLabShieldHeldWrong;
/* Ticks (0) and Rises (1) that differ, by the word of a joint (ndsLabShieldCopy; 12: of
 * the fighter's own), and the first: joint << 8 | word, the source's way, the short one. */
__attribute__((used)) volatile u32 gNdsLabShieldHeldAt[2][13];
__attribute__((used)) volatile u32 gNdsLabShieldHeldFirst[2][3];

typedef struct NDSLabShieldFighter
{
    u32 joint[ARRAY_COUNT(((FTStruct *)0)->joints)][12];
    u32 rest[8];
} NDSLabShieldFighter;
static NDSLabShieldFighter sNdsLabShieldWas;
static NDSLabShieldFighter sNdsLabShieldShort;

static void NDS_SHIELD_POSE_CODE ndsLabShieldCopy(GObj *fighter_gobj, FTStruct *fp,
                                                  NDSLabShieldFighter *to, s32 back)
{
    ftCommonGuardStatusVars *guard = &fp->status_vars.common.guard;
    u32 *const rest[8] = {
        (u32 *)&guard->angle_i, (u32 *)&guard->angle_f,
        (u32 *)&guard->shield_rotate_range, (u32 *)&fighter_gobj->anim_frame,
        (u32 *)&fp->anim_vel.x, (u32 *)&fp->anim_vel.y, (u32 *)&fp->anim_vel.z,
        &fp->anim_desc.word };
    u32 i;
    u32 k;

    for (i = 0u; i < ARRAY_COUNT(fp->joints); i++)
    {
        DObj *joint = fp->joints[i];

        if (joint != NULL)
        {
            u32 *const field[12] = {
                (u32 *)&joint->rotate.vec.f.x, (u32 *)&joint->rotate.vec.f.y,
                (u32 *)&joint->rotate.vec.f.z, (u32 *)&joint->translate.vec.f.x,
                (u32 *)&joint->translate.vec.f.y, (u32 *)&joint->translate.vec.f.z,
                (u32 *)&joint->scale.vec.f.x, (u32 *)&joint->scale.vec.f.y,
                (u32 *)&joint->scale.vec.f.z, (u32 *)&joint->anim_wait,
                (u32 *)&joint->anim_joint, (u32 *)&joint->anim_frame };

            for (k = 0u; k < 12u; k++)
            {
                if (back != FALSE)
                {
                    *field[k] = to->joint[i][k];
                }
                else
                {
                    to->joint[i][k] = *field[k];
                }
            }
        }
        else if (back == FALSE)
        {
            memset(to->joint[i], 0, sizeof(to->joint[i]));
        }
    }
    for (k = 0u; k < 8u; k++)
    {
        if (back != FALSE)
        {
            *rest[k] = to->rest[k];
        }
        else
        {
            to->rest[k] = *rest[k];
        }
    }
}

s32 ndsLabShieldHeldBoth(GObj *fighter_gobj, FTStruct *fp,
                         s32 (*shortened)(GObj *, FTStruct *), void (*whole)(GObj *))
{
    u32 attach_count;
    const u32 *made = &sNdsLabShieldWas.joint[0][0];
    const u32 *shortly = &sNdsLabShieldShort.joint[0][0];
    u32 wrong = 0u;
    u32 i;

    if (gNdsLabShieldHeldVerify == 0u)
    {
        return shortened(fighter_gobj, fp);
    }
    ndsFtPoseLook(fighter_gobj);        /* a pose that is owed is made once */
    if (shortened == ndsShieldHeldRise)
    {
        ndsFtPoseJointTaken(fp->joints[nFTPartsJointYRotN]);    /* and what this owes */
    }
    ndsLabShieldCopy(fighter_gobj, fp, &sNdsLabShieldWas, FALSE);
    if (shortened(fighter_gobj, fp) == FALSE)
    {
        return FALSE;
    }
    ndsLabShieldCopy(fighter_gobj, fp, &sNdsLabShieldShort, FALSE);
    ndsLabShieldCopy(fighter_gobj, fp, &sNdsLabShieldWas, TRUE);
    /* The whole tick's attaches are not to be seen by the next short one. */
    attach_count = gNdsFtAttachCount[(u32)fp->player & 3u];
    whole(fighter_gobj);
    gNdsFtAttachCount[(u32)fp->player & 3u] = attach_count;
    sNdsShieldPoseNodes = 0u;
    ndsLabShieldCopy(fighter_gobj, fp, &sNdsLabShieldWas, FALSE);
    gNdsLabShieldHeldChecked++;
    for (i = 0u; i < (sizeof(sNdsLabShieldWas) / sizeof(u32)); i++)
    {
        /* (a frame of 0 may have either sign) */
        if ((made[i] != shortly[i]) &&
            ((i >= (u32)(sizeof(sNdsLabShieldWas.joint) / sizeof(u32))) ||
             ((i % 12u) != 11u) || (((made[i] | shortly[i]) << 1) != 0u)))
        {
            const u32 way = (shortened == ndsShieldHeldTick) ? 0u : 1u;
            const u32 of_joint =
                (i < (u32)(sizeof(sNdsLabShieldWas.joint) / sizeof(u32))) ? 1u : 0u;

            if (gNdsLabShieldHeldFirst[way][0] == 0u)
            {
                gNdsLabShieldHeldFirst[way][0] = 0x10000u | ((i / 12u) << 8) | (i % 12u);
                gNdsLabShieldHeldFirst[way][1] = made[i];
                gNdsLabShieldHeldFirst[way][2] = shortly[i];
            }
            gNdsLabShieldHeldAt[way][(of_joint != 0u) ? (i % 12u) : 12u]++;
            wrong = 1u;
        }
    }
    gNdsLabShieldHeldWrong += wrong;
    return TRUE;
}
#endif
