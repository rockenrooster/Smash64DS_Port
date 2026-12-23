/* Native renderer, the lean list materializer: root blocks, root keys, material
 * corners and the walk's texture memo, compiled into an entry's packet words.
 * A slice of nds_renderer.c. */

/* ---- slice 4: the list materializer --------------------------------------
 * ndsRendererExecuteNativeFighterOwnerProduction's walk, its run prepare
 * (ndsRendererNativePrepareProductionRunCore, packet mode 0, no hierarchy
 * run), its shade (ndsRendererNativeShadeProductionActions) and its two
 * emitters, into a lean entry: no geometry reaches GX; the words and patch
 * tables are the ones the packet recorder (deleted 2026-10-05) captured from
 * a live draw, and the matrices take the lean layout. The run texture memo is never read: a
 * donor-table root binds its own texture (production's memo keys on the run
 * index and the player, so it replays the owner root's texture there -- the
 * oracle names that class instead of counting it). */
typedef struct NDSFtrLeanPacker
{
    u32 *words;
    u32 count;
    u32 capacity;
    u32 cmd_word;
    u32 cmd_slot;
    u32 last_params;            /* of the open header's last command */
    u32 header_valid;
    u32 fault;
} NDSFtrLeanPacker;

/* The packed GX command: a header word carries up to four opcodes and
 * each opcode's parameters follow in order. The last one must have a parameter
 * (GBATEK, GXFIFO: "top-most packed command MUST have parameters"; libnds,
 * glCallList: "sometimes a problem"; an emulator accepts it silently), so a
 * header whose last command has none gets one dummy word, a 0: its parameter to
 * a chip that takes one, a header of NOPs to one that does not. Every walk over
 * packed words steps over it (ndsFtrLeanPackPad). Returns the index of the
 * command's first parameter word. */
static u32 ndsFtrLeanPack(NDSFtrLeanPacker *pk, u32 opcode, u32 param_count)
{
    u32 first;

    if (pk->fault != 0u)
    {
        return 0u;
    }
    if (pk->cmd_slot >= 4u)
    {
        if ((pk->header_valid != 0u) && (pk->last_params == 0u))
        {
            if (pk->count >= pk->capacity)
            {
                pk->fault = 1u;
                return 0u;
            }
            pk->words[pk->count++] = 0u;
        }
        if (pk->count >= pk->capacity)
        {
            pk->fault = 1u;
            return 0u;
        }
        pk->cmd_word = pk->count++;
        pk->words[pk->cmd_word] = 0u;
        pk->cmd_slot = 0u;
        pk->header_valid = 1u;
    }
    if (pk->count + param_count > pk->capacity)
    {
        pk->fault = 1u;
        return 0u;
    }
    pk->words[pk->cmd_word] |= opcode << (pk->cmd_slot * 8u);
    pk->cmd_slot++;
    pk->last_params = param_count;
    first = pk->count;
    pk->count += param_count;
    return first;
}

static inline void ndsFtrLeanPack1(NDSFtrLeanPacker *pk, u32 opcode, u32 word)
{
    u32 i = ndsFtrLeanPack(pk, opcode, 1u);

    if (pk->fault == 0u)
    {
        pk->words[i] = word;
    }
}

typedef struct NDSFtrLeanMat
{
    NDSFtrLeanPacker pk;
    NDSFighterPacket *packet;
    u32 root;                   /* current root (rec->current_root) */
    u32 prim_overridden;        /* rec->prim_overridden */
    u32 texgen_group;           /* current run's group (rec->texgen_group) */
    u32 light_written;
    u32 light_cmd_word;         /* the head's LIGHT_VECTOR header word */
    u32 light_cmd_slot;         /* ... and its byte in it */
    u32 run_count;
    u32 triangle_count;
    u32 raw_triangles;
    u32 raw_reuse;
    u32 cross_triangles;
    u32 cross_reuse;
    u32 vertex_loads;
    u32 prepare_begin;
    u32 prepare_reuse;
    u32 texture_binds;
    u32 tint_binds;
    u32 tint_pending;
    u32 mark;                   /* lab: the materializer's part timer */
    u32 vtx10;                  /* corners as VTX_10: 1 at 4x, 2 at 2x
                                   (NDS_FTR_LEAN_ENTRY_VTX16/VTX10H) */
    u32 vtx10_fail;             /* NDS_FTR_LEAN_VTX_FAIL_*: walk again */
    u32 hw_texgen_ok;           /* the owner takes GX texgen (1P owners) */
    u32 hw_texgen;              /* the current run's texture matrix is loaded */
    u32 root_tex_mask;          /* packet->textures[] the current root bound */
    u32 root_lit;               /* the current root shaded a lit epoch */
    u32 root_fence;             /* ... bound a texture with no cache entry */
    u32 look;                   /* only what each run's material shows is
                                   wanted (nds_renderer_native_lean_blocks.c) */
} NDSFtrLeanMat;

/* P2-2p8 (2026-10-05): route-1 lists take VTX_10 corners where every corner
 * fits (NDS_FTR_LEAN_ENTRY_VTX16 in renderer_fighter_lean.h). The GXFIFO DMA
 * of the four lean lists cost ~14.8K ticks a frame of bus stalls on the gate
 * (same ROM, DMA skipped vs kept); VTX_16's second parameter word was a third
 * of those lists' words. */

/* ~300 clock reads per materialization, and materializations are tail
 * frames: attribution, so only in a phase-ticks build (NDS_FTR_LEAN_TIMED). */
#if NDS_FTR_LEAN_TIMED
#define NDS_FTR_LEAN_MAT_PART(mat, index)                                  \
    do                                                                     \
    {                                                                      \
        u32 part_now_ = cpuGetTiming();                                    \
        gNdsFtrLean.materialize_part_ticks[index] +=                       \
            part_now_ - (mat)->mark;                                       \
        (mat)->mark = part_now_;                                           \
    } while (0)
#else
#define NDS_FTR_LEAN_MAT_PART(mat, index) ((void)0)
#endif

/* A span that writes the prim colour sets the recorder's prim_overridden
 * (the PRIM case of ndsRendererNativeApplyStateDelta). */
static u32 ndsFtrLeanSpanSetsPrim(u16 first, u32 count)
{
    const NDSNativeFighterRuntimeTables *tables = sNdsNativeFighterActiveTables;
    u32 i;

    if ((count == 0u) || (first == NDS_NATIVE_STATE_NONE))
    {
        return FALSE;
    }
    for (i = 0u; i < count; i++)
    {
        u32 delta_index = tables->state_sequence[first + i];

        if (tables->state_deltas[delta_index].effect == NDS_NATIVE_STATE_PRIM)
        {
            return TRUE;
        }
    }
    return FALSE;
}

/* ---- 2026-10-13: ROOT BLOCKS ---------------------------------------------
 * A lean list is the head and then one block per root: the root's seed
 * LOAD4x3, its epochs' state, shades and runs. Four Crashes materialized 71
 * lists in 1,200 frames, 53 of them for keys the slot had never drawn -- a
 * blink, a mouth, a hand -- and each was a whole walk (~550K ticks) of twenty
 * roots of which one or two had changed. A root whose runs read only RDP state
 * the root sets first (ndsFtrLeanRootSelfContained: every root of every P4
 * owner image but a handful) walks to the same words whatever the roots before
 * it left: its block is a function of the root's own inputs -- tables,
 * preamble, light preamble, material rows, GX slots, colour modulate and corner
 * format (ndsFtrLeanRootKeyPrefix, ...KeyEnd). So a list keeps, per root, where its block sits
 * and what it added to the packet's tables (sites, tint binds, textures,
 * counters) under that key, and a later list of the slot whose root keys the
 * same copies the block from the other entry or the spare instead of walking
 * it. Blocks start and end on a packed-command header boundary, so a block is
 * position independent but for the word indices the packet keeps, which the
 * copy re-bases. A list copies only when every root of its plan is
 * self-contained; a donor only while it holds its base words under the live
 * tint-tile set, and a block only while every texture it binds is still the
 * cache entry it bound. The records live at the end of the packet's texgen site
 * table; a list whose sites need that room keeps none (until 2026-12-22 a list
 * with any site did not: each of Yoshi's blinks, 28 sites on his eyes, walked
 * all of his nineteen roots, ~650K ticks).
 * Lab: gNdsFtrLeanRootCopyOff = 1 walks every root. */
typedef struct NDSFtrLeanRootRec
{
    u32 key;                    /* ndsFtrLeanRootKeyEnd over its materials */
    u32 geo;                    /* ... over what they are but for the textures
                                   they show: roots of one geo have the same
                                   words everywhere else */
    u16 start;                  /* block words [start, end) */
    u16 end;
    u8 site_first;              /* packet->sites the block appended */
    u8 site_count;
    u8 tint_first;              /* packet->tint_binds it appended */
    u8 tint_count;
    u32 tex_mask;               /* packet->textures[] it bound */
    u16 triangles;
    u16 vertex_loads;
    u16 raw_triangles;
    u16 cross_triangles;
    u8 raw_runs;
    u8 cross_runs;
    u8 prepare_begin;
    u8 prepare_reuse;
    u8 texture_binds;
    u8 tint_binds;
    u8 tint_seen;
    u8 flags;                   /* NDS_FTR_LEAN_ROOT_*, and from bit 4 what its
                                   materials write (NDS_FTR_LEAN_ANY_*) */
    /* A run's POLYGON_ATTR carries the walk's combine count (mod 64) as its
     * polygon ID, a count that runs on across roots: the count at the
     * block's start and the combines the block applied, so a copy re-bases
     * the IDs (ndsFtrLeanCopyWords) and advances the count. */
    u8 combine_base;
    u8 combine_count;
    u8 texgen_first;            /* packet->texgen_groups it appended */
    u8 texgen_count;
} NDSFtrLeanRootRec;
#define NDS_FTR_LEAN_ROOT_ANY_SHIFT 4u
/* A list that walks more roots than this is no change of state. */
#define NDS_FTR_LEAN_BLOCK_STORE_MAX 6u
#define NDS_FTR_LEAN_ROOT_COPY 1u   /* the block may be copied */
#define NDS_FTR_LEAN_ROOT_LIT 2u    /* it shades a lit epoch */
#define NDS_FTR_LEAN_ROOT_FENCE 4u  /* it set needs_fence (a tint bind) */
/* The records a packet's texgen site table holds. */
/* (A lean plan has at most 24 roots: NDS_FTR_LEAN_ROOT_MAX.) */
#define NDS_FTR_LEAN_ROOT_RECS 25u
_Static_assert(sizeof(NDSFtrLeanRootRec) == 40u, "root record: 40 bytes");
_Static_assert(sizeof(((NDSFighterPacket *)0)->texgen_sites) >=
                   (NDS_FTR_LEAN_ROOT_RECS * sizeof(NDSFtrLeanRootRec)),
               "the root records fit the texgen site table");
_Static_assert((offsetof(NDSFighterPacket, texgen_sites) & 3u) == 0u,
               "the root records are word aligned");

#if defined(__arm__)
volatile u32 gNdsFtrLeanRootCopyOff __attribute__((used, section(".data"))) =
    0u;
#else
volatile u32 gNdsFtrLeanRootCopyOff;
#endif

/* packet->root_rec_count records, behind the texgen sites. */
static inline NDSFtrLeanRootRec *ndsFtrLeanRootRecs(NDSFighterPacket *packet)
{
    return (NDSFtrLeanRootRec *)(void *)
        &packet->texgen_sites[NDS_FIGHTER_PACKET_TEXGEN_SITE_MAX] -
        packet->root_rec_count;
}

/* The texgen sites a packet has room for beside its records. */
static inline u32 ndsFtrLeanTexgenSiteRoom(const NDSFighterPacket *packet)
{
    return NDS_FIGHTER_PACKET_TEXGEN_SITE_MAX -
        ((packet->root_rec_count * (u32)sizeof(NDSFtrLeanRootRec)) /
         (u32)sizeof(NDSFighterPacketTexgenSite));
}

/* What a block is copied from: a held list, or the store of blocks that
 * outlived theirs (nds_renderer_native_lean_blocks.c). Every index in the
 * record, the root, the sites and the binds is into `words`. */
typedef struct NDSFtrLeanBlockSrc
{
    const u32 *words;
    const NDSFighterPacketRoot *root;
    const NDSFighterPacketShadeSite *sites;     /* the block's own */
    const NDSFighterPacketTintBind *tints;      /* the block's own */
    const NDSFighterPacketTexgenGroup *texgens; /* the block's own */
    const NDSFighterPacketTexgenSite *texgen_sites; /* by their first_site */
    const NDSFighterPacketTexture *textures;    /* rec->tex_mask's table */
    const NDSFighterPacket *list;       /* NULL: a block of the store */
    u32 old_tints;      /* the tile set has moved since its binds were written */
    u32 plan_any;       /* what the roots of its list wrote */
} NDSFtrLeanBlockSrc;

/* The other lists of the slot a new one may copy from. */
typedef struct NDSFtrLeanDonor
{
    NDSFighterPacket *packet;
    const NDSFighterPacketTexture *textures;
    u32 touched;        /* roots whose words the variant it shows has changed */
    u32 old_tints;
    u32 plan_any;
} NDSFtrLeanDonor;

/* The textures one root shows in one state (nds_renderer_native_lean_blocks.c):
 * the TEXIMAGE_PARAM and PLTT_BASE words of its runs, in order. */
typedef struct NDSFtrLeanLook
{
    u8 texture_count;
    u8 run_count;
    u16 reserved;
    /* NDSFighterPacketTexture a texture, then two words a run: 0 and 0xffffffff
     * for one without a texture, 0xffffffff for one without a palette */
} NDSFtrLeanLook;
#define NDS_FTR_LEAN_LOOK_RUNS 48u

/* Where a root's block comes from (ndsFtrLeanPlanSource), and what it was found
 * by: it is asked for by the plan, by the proof that the roots stand alone and by
 * the copy. */
typedef struct NDSFtrLeanSource
{
    NDSFtrLeanBlockSrc from;
    const NDSFtrLeanRootRec *rec;
    const NDSFtrLeanLook *look;
    u32 held;
    u32 key;
    u32 ring;                   /* sNdsFtrLeanRingSerial + 1, 0 when empty */
    u32 fence;                  /* the textures it names were resident at */
} NDSFtrLeanSource;

/* Blocks and looks the ring has taken (nds_renderer_native_lean_blocks.c). */
static u32 sNdsFtrLeanRingSerial;

/* The list under way (ndsFtrLeanPlanBlocks). */
static struct
{
    u32 for_slot;               /* whose, and which list (entry and flags) */
    u32 for_entry;
    u32 sound;                  /* its roots and tables are */
    u32 changed;                /* ndsFtrLeanPlanLooks: roots to show anew */
    u32 any;                    /* what its roots write (NDS_FTR_LEAN_ANY_*) */
    u32 any_blend;              /* one of them may set the blend colour */
    u32 blend_roots;            /* ... and these read what the last left */
    u32 light_roots;            /* these read the lights the last left */
    u32 donor_count;
    NDSFtrLeanDonor donors[3];
    u32 key[NDS_FTR_LEAN_ROOT_RECS];
    u32 geo[NDS_FTR_LEAN_ROOT_RECS];
    NDSFtrLeanSource source[NDS_FTR_LEAN_ROOT_RECS];
} sNdsFtrLeanPlan;

static const NDSFtrLeanLook *ndsFtrLeanLookFind(u32 key);
static const NDSFtrLeanLook *ndsFtrLeanLookWalk(
    u32 root_index, const NDSRendererNativeFighterRoot *input,
    const void *asset_base, NDSRendererStats *stats,
    NDSRendererTraversalState *state);
static u32 ndsFtrLeanLookRun(u32 use_texture);
static u32 ndsFtrLeanLookApply(u32 *words, u32 count,
                               const NDSFtrLeanLook *look);
static u32 ndsFtrLeanBlockFind(u32 key, NDSFtrLeanBlockSrc *src,
                               const NDSFtrLeanRootRec **rec);
static void ndsFtrLeanBlockStore(const NDSFighterPacket *packet,
                                 u32 root_index, const NDSFtrLeanRootRec *rec,
                                 u32 plan_any);

#if NDS_TICK_HUD
/* Lab (poke 1): every copied block is undone and its root walked, and the two
 * compared: [0] compared, [1] different, [2] the last different one's root,
 * first word and length. (Poke 2): a list that shows a new look in place is
 * compared with one walked from nothing; [2] the first word that differs. */
volatile u32 gNdsFtrLeanBlocksVerify;
volatile u32 gNdsFtrLeanBlocksVerified[5];      /* [3] copied, [4] walked */
static struct
{
    NDSFtrLeanMat m;
    u32 site_count;
    u32 combines;
    u32 blend_color;
    u32 light_color[2];
    u32 light_word;
    u8 tint_bind_count;
    u8 tint_bind_seen;
    u8 texture_count;
    u8 needs_fence;
    u8 light_root;
    u8 light_valid;
    u8 texgen_group_count;
    u16 texgen_site_count;
    u32 *words;                 /* the copy, in the list's free tail; or NULL */
    NDSFtrLeanRootRec rec;
} sNdsFtrLeanBlockCheck;

static void __attribute__((noinline, cold))
ndsFtrLeanBlockCheckBegin(const NDSFtrLeanMat *m, const NDSFighterPacket *packet,
                          const NDSRendererStats *stats)
{
    sNdsFtrLeanBlockCheck.m = *m;
    sNdsFtrLeanBlockCheck.site_count = packet->site_count;
    sNdsFtrLeanBlockCheck.combines = stats->texture_combine_count;
    sNdsFtrLeanBlockCheck.blend_color = stats->blend_color;
    sNdsFtrLeanBlockCheck.light_color[0] = stats->light_color_1;
    sNdsFtrLeanBlockCheck.light_color[1] = stats->light_color_2;
    sNdsFtrLeanBlockCheck.light_word = packet->words[packet->light_index];
    sNdsFtrLeanBlockCheck.tint_bind_count = packet->tint_bind_count;
    sNdsFtrLeanBlockCheck.tint_bind_seen = packet->tint_bind_seen;
    sNdsFtrLeanBlockCheck.texture_count = packet->texture_count;
    sNdsFtrLeanBlockCheck.needs_fence = packet->needs_fence;
    sNdsFtrLeanBlockCheck.light_root = packet->light_root;
    sNdsFtrLeanBlockCheck.light_valid = packet->light_valid;
    sNdsFtrLeanBlockCheck.texgen_group_count = packet->texgen_group_count;
    sNdsFtrLeanBlockCheck.texgen_site_count = packet->texgen_site_count;
}

/* Keep the copy aside and put the list back; FALSE without room to keep it. */
static u32 __attribute__((noinline, cold))
ndsFtrLeanBlockCheckUndo(NDSFtrLeanMat *m, NDSFighterPacket *packet,
                         NDSRendererStats *stats, const NDSFtrLeanRootRec *rec)
{
    const u32 len = (u32)rec->end - (u32)rec->start;

    if ((u32)rec->end + len + 64u > m->pk.capacity)
    {
        return FALSE;
    }
    sNdsFtrLeanBlockCheck.words = &packet->words[m->pk.capacity - len];
    memcpy(sNdsFtrLeanBlockCheck.words, &packet->words[rec->start],
           len * sizeof(u32));
    sNdsFtrLeanBlockCheck.rec = *rec;
    *m = sNdsFtrLeanBlockCheck.m;
    packet->site_count = sNdsFtrLeanBlockCheck.site_count;
    stats->texture_combine_count = sNdsFtrLeanBlockCheck.combines;
    stats->blend_color = sNdsFtrLeanBlockCheck.blend_color;
    stats->light_color_1 = sNdsFtrLeanBlockCheck.light_color[0];
    stats->light_color_2 = sNdsFtrLeanBlockCheck.light_color[1];
    packet->words[packet->light_index] = sNdsFtrLeanBlockCheck.light_word;
    packet->tint_bind_count = sNdsFtrLeanBlockCheck.tint_bind_count;
    packet->tint_bind_seen = sNdsFtrLeanBlockCheck.tint_bind_seen;
    packet->texture_count = sNdsFtrLeanBlockCheck.texture_count;
    packet->needs_fence = sNdsFtrLeanBlockCheck.needs_fence;
    packet->light_root = sNdsFtrLeanBlockCheck.light_root;
    packet->light_valid = sNdsFtrLeanBlockCheck.light_valid;
    packet->texgen_group_count = sNdsFtrLeanBlockCheck.texgen_group_count;
    packet->texgen_site_count = sNdsFtrLeanBlockCheck.texgen_site_count;
    return TRUE;
}

static void __attribute__((noinline, cold))
ndsFtrLeanBlockCheckEnd(const NDSFighterPacket *packet, u32 root_index,
                        const NDSFtrLeanRootRec *rec)
{
    const NDSFtrLeanRootRec *was = &sNdsFtrLeanBlockCheck.rec;
    const u32 len = (u32)rec->end - (u32)rec->start;
    /* The root's matrix: every draw writes it. */
    const u32 matrix = (u32)packet->roots[root_index].seed_index - rec->start;
    u32 i = 0u;

    if (sNdsFtrLeanBlockCheck.words == NULL)
    {
        return;
    }
    gNdsFtrLeanBlocksVerified[0]++;
    if ((rec->start == was->start) && (rec->end == was->end) &&
        (rec->site_count == was->site_count) &&
        (rec->tint_count == was->tint_count) &&
        (rec->tex_mask == was->tex_mask) && (rec->flags == was->flags) &&
        (rec->triangles == was->triangles) &&
        (rec->combine_count == was->combine_count))
    {
        while (i < len)
        {
            u32 patched = ((i - matrix) < 12u) ? 1u : 0u;
            u32 k;

            for (k = 0u; k < rec->texgen_count; k++)
            {
                /* ... and its texture matrices, or its texgen sites. */
                const NDSFighterPacketTexgenGroup *group =
                    &packet->texgen_groups[rec->texgen_first + k];
                u32 s;

                patched |= ((group->reserved[1] != 0u) &&
                            ((rec->start + i - group->origin_s) < 12u)) ?
                    1u : 0u;
                for (s = 0u; s < (u32)group->site_count; s++)
                {
                    patched |= ((u32)packet->texgen_sites[
                                    group->first_site + s].index ==
                                rec->start + i) ? 1u : 0u;
                }
            }
            if ((patched == 0u) && (packet->words[rec->start + i] !=
                                    sNdsFtrLeanBlockCheck.words[i]))
            {
                break;
            }
            i++;
        }
    }
    if (i != len)
    {
        gNdsFtrLeanBlocksVerified[1]++;
        gNdsFtrLeanBlocksVerified[2] = (root_index << 24) |
            ((i & 0xfffu) << 12) | (len & 0xfffu);
        gNdsFtrLeanBlocksVerified[3] = sNdsFtrLeanBlockCheck.words[i];
        gNdsFtrLeanBlocksVerified[4] = packet->words[rec->start + i];
    }
    sNdsFtrLeanBlockCheck.words = NULL;
}
#endif

/* The othermode_h bits a G_SETOTHERMODE_H / G_RDPSETOTHERMODE writes
 * (ndsRendererRecordOtherMode's decode). */
static u32 ndsFtrLeanOtherModeHBits(u32 w0)
{
    const u32 op = w0 >> 24;
    u32 bits;
    u32 pos;

    if (op == NDS_RENDERER_OP_RDPSETOTHERMODE)
    {
        return 0x00ffffffu;
    }
    if (op != NDS_RENDERER_OP_SETOTHERMODE_H)
    {
        return 0u;
    }
    bits = (w0 & 0xffu) + 1u;
    pos = (w0 >> 8) & 0xffu;
    if ((bits > 32u) || (pos >= 32u) || ((bits + pos) > 32u))
    {
        return 0u;
    }
    if (bits >= 32u)
    {
        return 0xffffffffu;
    }
    return ((1u << bits) - 1u) << (32u - pos - bits);
}

/* What any root of a table set writes: state no root writes is the walk's
 * own seed for every root, so reading it carries nothing between roots. */
#define NDS_FTR_LEAN_ANY_TLUT 1u
/* A blend colour a G_AC_THRESHOLD run would decline at (its reference is not 0
 * on the DS): the only thing a list reads of that colour, so one below it is no
 * write. (2026-12-22: Yoshi, Link and Ness set (0,0,0,0) somewhere and took none
 * of the short ways for it.) */
#define NDS_FTR_LEAN_ANY_BLEND 2u
#define NDS_FTR_LEAN_BLEND_READS(color) (((color) & 0xf0u) != 0u)
#define NDS_FTR_LEAN_ANY_LIGHT 4u
#define NDS_FTR_LEAN_ANY_LIGHT_DIR 8u
#define NDS_FTR_LEAN_SELF_IMAGES 8u
typedef struct NDSFtrLeanSelfImage
{
    const NDSNativeFighterRuntimeTables *tables;
    u32 oh_bits;
    u32 any;
    u32 tiles_one;      /* tiles every SETTILE puts at one place in TMEM */
} NDSFtrLeanSelfImage;
static NDSFtrLeanSelfImage sNdsFtrLeanSelfImages[NDS_FTR_LEAN_SELF_IMAGES];
static u32 sNdsFtrLeanSelfImageGen;
static u32 sNdsFtrLeanSelfImageNext;

static const NDSFtrLeanSelfImage *NDS_FIGHTER_PACKET_COLD_CODE
ndsFtrLeanSelfImageOf(const NDSNativeFighterRuntimeTables *tables)
{
    NDSFtrLeanSelfImage *img;
    u16 tile_at[8];
    u32 tiles = 0u;
    u32 moved = 0u;
    u32 i;

    if (sNdsFtrLeanSelfImageGen != gNdsTaskmanHeapGeneration + 1u)
    {
        memset(sNdsFtrLeanSelfImages, 0, sizeof(sNdsFtrLeanSelfImages));
        sNdsFtrLeanSelfImageGen = gNdsTaskmanHeapGeneration + 1u;
        sNdsFtrLeanSelfImageNext = 0u;
    }
    for (i = 0u; i < NDS_FTR_LEAN_SELF_IMAGES; i++)
    {
        if (sNdsFtrLeanSelfImages[i].tables == tables)
        {
            return &sNdsFtrLeanSelfImages[i];
        }
    }
    img = &sNdsFtrLeanSelfImages[sNdsFtrLeanSelfImageNext];
    sNdsFtrLeanSelfImageNext =
        (sNdsFtrLeanSelfImageNext + 1u) % NDS_FTR_LEAN_SELF_IMAGES;
    img->tables = tables;
    img->oh_bits = 0u;
    img->any = 0u;
    for (i = 0u; i < tables->state_delta_count; i++)
    {
        const NDSNativeStateDelta *d = &tables->state_deltas[i];

        if (d->effect == NDS_NATIVE_STATE_OTHERMODE)
        {
            img->oh_bits |= ndsFtrLeanOtherModeHBits(d->w0);
        }
        else if (d->effect == NDS_NATIVE_STATE_LOAD_TLUT)
        {
            img->any |= NDS_FTR_LEAN_ANY_TLUT;
        }
        else if ((d->effect == NDS_NATIVE_STATE_BLEND) &&
                 NDS_FTR_LEAN_BLEND_READS(d->w1))
        {
            img->any |= NDS_FTR_LEAN_ANY_BLEND;
        }
        else if (d->effect == NDS_NATIVE_STATE_LIGHT_COLOR)
        {
            img->any |= NDS_FTR_LEAN_ANY_LIGHT;
        }
        else if (d->effect == NDS_NATIVE_STATE_TILE)
        {
            const u32 tile = (d->w1 >> 24) & 7u;
            const u16 at = (u16)(d->w0 & 0x1ffu);

            if (((tiles >> tile) & 1u) == 0u)
            {
                tiles |= 1u << tile;
                tile_at[tile] = at;
            }
            else if (tile_at[tile] != at)
            {
                moved |= 1u << tile;
            }
        }
    }
    img->tiles_one = tiles & ~moved;
    return img;
}

/* One root's state writes in walk order, against what its runs read. A
 * material is not counted as a write (its effects vary by frame), so state
 * only a material sets reads as carried. Returns FALSE at the first read of
 * carried state, else NDS_FTR_LEAN_SELF_OK, with NDS_FTR_LEAN_SELF_BLEND when a
 * run reads the blend colour the roots before it left (where anything sets
 * one). The blend colour is in no list word: a list reads it only for the
 * G_AC_THRESHOLD decline (ndsFtrLeanMatRun), so such a root keys the carried
 * colour's decline bit (ndsFtrLeanRootKeyCarriedBlend) and a copy of it leaves
 * the colour as its walk would (ndsFtrLeanRootLeaves) -- 2026-10-18: Captain
 * Falcon's tables set one, and two thirds of the cast's materializations
 * walked every root for it (~300K ticks each, the P95 tail). And with
 * NDS_FTR_LEAN_SELF_LIGHT when an epoch is shaded in the lights they left: it
 * keys those (2026-12-23: a tool of Mr. Game & Watch and two pieces of Meta
 * Knight's set none; each list with one walked every root, 560K ticks).
 *   every run      the combine
 *   textured run   G_TEXTURE, an image, a block or tile load, the render
 *                  tile's SETTILE and SETTILESIZE, a TLUT load where anything
 *                  loads one, and every othermode_h bit any root writes
 *   shaded epoch   the preamble's light direction where any root's preamble
 *                  carries one
 *   a load         its tile's SETTILE first. It takes nothing of it but the place
 *                  in TMEM, so another root's does where they all name one
 *                  (2026-12-23: a piece of Meta Knight's loads through the tile
 *                  the list before it set, and each of his fifteen roots was
 *                  walked for it, ~450K ticks; a material sets tile 5 alone). */
#define NDS_FTR_LEAN_HAVE_COMBINE 1u
#define NDS_FTR_LEAN_HAVE_TEXTURE 2u
#define NDS_FTR_LEAN_HAVE_IMAGE 4u
#define NDS_FTR_LEAN_HAVE_LOAD 8u
#define NDS_FTR_LEAN_HAVE_TLUT 16u
#define NDS_FTR_LEAN_HAVE_BLEND 32u
#define NDS_FTR_LEAN_HAVE_LIGHT1 64u
#define NDS_FTR_LEAN_HAVE_LIGHT2 128u
#define NDS_FTR_LEAN_SELF_OK 1u
#define NDS_FTR_LEAN_SELF_BLEND 2u
#define NDS_FTR_LEAN_SELF_LIGHT 4u
typedef struct NDSFtrLeanSelfWalk
{
    u32 have;
    u32 oh;
    u32 tiles;
    u32 load_tiles;             /* ... and those a load may go through unset */
    u32 sizes;
    u32 render_tile;
    u32 bad;
    u8 tile_fmt[8];             /* each tile's SETTILE format */
} NDSFtrLeanSelfWalk;

static void ndsFtrLeanSelfSpan(const NDSNativeFighterRuntimeTables *tables,
                               u16 first, u32 count, NDSFtrLeanSelfWalk *w)
{
    u32 i;

    if ((count == 0u) || (first == NDS_NATIVE_STATE_NONE))
    {
        return;
    }
    for (i = 0u; i < count; i++)
    {
        const NDSNativeStateDelta *d =
            &tables->state_deltas[tables->state_sequence[first + i]];
        const u32 tile = (d->w1 >> 24) & 7u;

        switch (d->effect)
        {
        case NDS_NATIVE_STATE_OTHERMODE:
            w->oh |= ndsFtrLeanOtherModeHBits(d->w0);
            break;
        case NDS_NATIVE_STATE_COMBINE:
            w->have |= NDS_FTR_LEAN_HAVE_COMBINE;
            break;
        case NDS_NATIVE_STATE_TEXTURE:
            w->have |= NDS_FTR_LEAN_HAVE_TEXTURE;
            w->render_tile = (d->w0 >> 8) & 7u;
            break;
        case NDS_NATIVE_STATE_IMAGE:
            w->have |= NDS_FTR_LEAN_HAVE_IMAGE;
            break;
        case NDS_NATIVE_STATE_TILE:
            w->tiles |= 1u << tile;
            w->load_tiles |= 1u << tile;
            w->tile_fmt[tile] = (u8)((d->w0 >> 21) & 7u);
            break;
        case NDS_NATIVE_STATE_TILE_SIZE:
            w->sizes |= 1u << tile;
            break;
        case NDS_NATIVE_STATE_LOAD_BLOCK:
        case NDS_NATIVE_STATE_LOAD_TILE:
            if ((w->load_tiles & (1u << tile)) == 0u)
            {
                w->bad = 1u;
            }
            w->have |= NDS_FTR_LEAN_HAVE_LOAD;
            break;
        case NDS_NATIVE_STATE_LOAD_TLUT:
            if ((w->load_tiles & (1u << tile)) == 0u)
            {
                w->bad = 1u;
            }
            w->have |= NDS_FTR_LEAN_HAVE_TLUT;
            break;
        case NDS_NATIVE_STATE_BLEND:
            w->have |= NDS_FTR_LEAN_HAVE_BLEND;
            break;
        case NDS_NATIVE_STATE_LIGHT_COLOR:
            /* G_MW_LIGHTCOL: offset 0x00/0x04 light 1, 0x18/0x1c light 2. */
            w->have |= (((d->w0 & 0xffffu) >= 0x18u) ?
                        NDS_FTR_LEAN_HAVE_LIGHT2 : NDS_FTR_LEAN_HAVE_LIGHT1);
            break;
        default:
            break;
        }
    }
}

/* A material's writes (ndsRendererNativeApplyMaterial): the root key carries
 * its rows, so state a material sets is the root's own input. */
static void ndsFtrLeanSelfMaterial(const NDSRendererNativeMaterial *material,
                                   NDSFtrLeanSelfWalk *w)
{
    const u32 fx = material->effects;

    if ((fx & (NDS_RENDERER_NATIVE_MATERIAL_PALETTE_IMAGE |
               NDS_RENDERER_NATIVE_MATERIAL_BLOCK_IMAGE |
               NDS_RENDERER_NATIVE_MATERIAL_CURRENT_IMAGE)) != 0u)
    {
        w->have |= NDS_FTR_LEAN_HAVE_IMAGE;
    }
    if ((fx & NDS_RENDERER_NATIVE_MATERIAL_PALETTE_TLUT) != 0u)
    {
        const u32 tile = (material->palette_tile_w1 >> 24) & 7u;

        w->tiles |= 1u << tile;
        w->load_tiles |= 1u << tile;
        w->tile_fmt[tile] = (u8)((material->palette_tile_w0 >> 21) & 7u);
        w->have |= NDS_FTR_LEAN_HAVE_TLUT;
    }
    if ((fx & NDS_RENDERER_NATIVE_MATERIAL_LIGHT1) != 0u)
    {
        w->have |= NDS_FTR_LEAN_HAVE_LIGHT1;
    }
    if ((fx & NDS_RENDERER_NATIVE_MATERIAL_LIGHT2) != 0u)
    {
        w->have |= NDS_FTR_LEAN_HAVE_LIGHT2;
    }
    if ((fx & NDS_RENDERER_NATIVE_MATERIAL_BLEND) != 0u)
    {
        w->have |= NDS_FTR_LEAN_HAVE_BLEND;
    }
    if ((fx & NDS_RENDERER_NATIVE_MATERIAL_LOAD_BLOCK) != 0u)
    {
        if ((w->load_tiles &
             (1u << ((material->load_block_w1 >> 24) & 7u))) == 0u)
        {
            w->bad = 1u;
        }
        w->have |= NDS_FTR_LEAN_HAVE_LOAD;
    }
    if ((fx & NDS_RENDERER_NATIVE_MATERIAL_RENDER_TILE_SIZE) != 0u)
    {
        w->sizes |= 1u << ((material->render_tile_size_w1 >> 24) & 7u);
    }
    if ((fx & NDS_RENDERER_NATIVE_MATERIAL_SCROLL_TILE_SIZE) != 0u)
    {
        w->sizes |= 1u << ((material->scroll_tile_size_w1 >> 24) & 7u);
    }
    if ((fx & NDS_RENDERER_NATIVE_MATERIAL_TEXTURE) != 0u)
    {
        w->have |= NDS_FTR_LEAN_HAVE_TEXTURE;
        w->render_tile = (material->texture_w0 >> 8) & 7u;
    }
}

static u32 NDS_FIGHTER_PACKET_COLD_CODE
ndsFtrLeanRootSelfContained(const NDSNativeFighterRuntimeTables *tables,
                            const NDSNativeRoot *root, u32 light_ok,
                            const NDSRendererNativeFighterRoot *input,
                            const NDSFtrLeanSelfImage *img, u32 any)
{
    const NDSRendererNativeFighterPreamble *preamble = input->preamble;
    NDSFtrLeanSelfWalk w;
    u32 carried = 0u;
    u32 e;

    memset(&w, 0, sizeof(w));
    w.load_tiles = img->tiles_one;
    if (light_ok != FALSE)
    {
        w.have |= NDS_FTR_LEAN_HAVE_LIGHT1 | NDS_FTR_LEAN_HAVE_LIGHT2;
    }
    any |= img->any;
    for (e = 0u; e < (u32)root->epoch_count; e++)
    {
        const u32 epoch_index = (u32)root->first_epoch + e;
        const NDSNativeEpoch *epoch = &tables->epochs[epoch_index];
        const u32 family = tables->epoch_direct_policy[epoch_index] &
            NDS_NATIVE_DIRECT_POLICY_FAMILY_MASK;

        ndsFtrLeanSelfSpan(tables, epoch->before_state_first,
                           epoch->before_state_count, &w);
        if ((epoch->material_slot != NDS_NATIVE_MATERIAL_NONE) &&
            ((u32)epoch->material_slot < input->material_count) &&
            (input->materials != NULL))
        {
            ndsFtrLeanSelfMaterial(&input->materials[epoch->material_slot],
                                   &w);
        }
        ndsFtrLeanSelfSpan(tables, epoch->after_state_first,
                           epoch->after_state_count, &w);
        if (w.bad != 0u)
        {
            NDS_FTR_LEAN_CTR(gNdsFtrLean.root_self_fail[0]++);
            return FALSE;
        }
        if (epoch->action_count != 0u)
        {
            if (((any & NDS_FTR_LEAN_ANY_LIGHT) != 0u) &&
                ((w.have & (NDS_FTR_LEAN_HAVE_LIGHT1 |
                            NDS_FTR_LEAN_HAVE_LIGHT2)) !=
                 (NDS_FTR_LEAN_HAVE_LIGHT1 | NDS_FTR_LEAN_HAVE_LIGHT2)))
            {
                carried |= NDS_FTR_LEAN_SELF_LIGHT;
            }
            if (((any & NDS_FTR_LEAN_ANY_LIGHT_DIR) != 0u) &&
                ((preamble == NULL) ||
                 ((preamble->flags &
                   NDS_RENDERER_NATIVE_PREAMBLE_LIGHT_VALID) == 0u)))
            {
                NDS_FTR_LEAN_CTR(gNdsFtrLean.root_self_fail[2]++);
                return FALSE;
            }
        }
        if (epoch->run_count == 0u)
        {
            continue;
        }
        if ((w.have & NDS_FTR_LEAN_HAVE_COMBINE) == 0u)
        {
            NDS_FTR_LEAN_CTR(gNdsFtrLean.root_self_fail[3]++);
            return FALSE;
        }
        if (((any & NDS_FTR_LEAN_ANY_BLEND) != 0u) &&
            ((w.have & NDS_FTR_LEAN_HAVE_BLEND) == 0u))
        {
            carried |= NDS_FTR_LEAN_SELF_BLEND;
        }
        if ((family == NDS_NATIVE_DIRECT_POLICY_TEXTURED_LIT) ||
            (family == NDS_NATIVE_DIRECT_POLICY_TEXTURED_PASS2))
        {
            /* A TLUT only where the render tile is colour-indexed. */
            const u32 need = NDS_FTR_LEAN_HAVE_TEXTURE |
                NDS_FTR_LEAN_HAVE_IMAGE | NDS_FTR_LEAN_HAVE_LOAD |
                ((((any & NDS_FTR_LEAN_ANY_TLUT) != 0u) &&
                  (w.tile_fmt[w.render_tile] == 2u)) ?
                     NDS_FTR_LEAN_HAVE_TLUT : 0u);

            if ((w.have & need) != need)
            {
                NDS_FTR_LEAN_CTR(gNdsFtrLean.root_self_fail[5]++);
                return FALSE;
            }
            if (((w.tiles & (1u << w.render_tile)) == 0u) ||
                ((w.sizes & (1u << w.render_tile)) == 0u))
            {
                NDS_FTR_LEAN_CTR(gNdsFtrLean.root_self_fail[6]++);
                return FALSE;
            }
            if ((img->oh_bits & ~w.oh) != 0u)
            {
                NDS_FTR_LEAN_CTR(gNdsFtrLean.root_self_fail[7]++);
                return FALSE;
            }
        }
    }
    if ((carried & NDS_FTR_LEAN_SELF_BLEND) != 0u)
    {
        NDS_FTR_LEAN_CTR(gNdsFtrLean.root_self_fail[4]++);
    }
    if ((carried & NDS_FTR_LEAN_SELF_LIGHT) != 0u)
    {
        NDS_FTR_LEAN_CTR(gNdsFtrLean.root_self_fail[1]++);
    }
    return NDS_FTR_LEAN_SELF_OK | carried;
}

/* What a walk of `root` leaves in `stats` that a root behind it may read: the
 * blend colour and the lights, by the light preamble, the state spans and the
 * materials in walk order (before span, material, after span per epoch, then the
 * tail). */
static void NDS_FIGHTER_PACKET_COLD_CODE
ndsFtrLeanRootLeaves(const NDSNativeFighterRuntimeTables *tables,
                     const NDSNativeRoot *root,
                     const NDSRendererNativeFighterRoot *input,
                     NDSRendererStats *stats)
{
    u32 e;
    u32 pass;

    ndsRendererNativeApplyRootLightPreamble(root, stats);
    for (e = 0u; e <= (u32)root->epoch_count; e++)
    {
        const NDSNativeEpoch *epoch = (e < (u32)root->epoch_count) ?
            &tables->epochs[(u32)root->first_epoch + e] : NULL;

        for (pass = 0u; pass < 2u; pass++)
        {
            u16 first;
            u32 count;
            u32 i;

            if (epoch == NULL)
            {
                if (pass != 0u)
                {
                    break;
                }
                first = root->tail_state_first;
                count = root->tail_state_count;
            }
            else
            {
                first = (pass == 0u) ? epoch->before_state_first :
                    epoch->after_state_first;
                count = (pass == 0u) ? epoch->before_state_count :
                    epoch->after_state_count;
            }
            if ((count != 0u) && (first != NDS_NATIVE_STATE_NONE))
            {
                for (i = 0u; i < count; i++)
                {
                    const NDSNativeStateDelta *d = &tables->state_deltas[
                        tables->state_sequence[first + i]];

                    if (d->effect == NDS_NATIVE_STATE_BLEND)
                    {
                        stats->blend_color = d->w1;
                    }
                    else if (d->effect == NDS_NATIVE_STATE_LIGHT_COLOR)
                    {
                        ndsRendererRecordLightColorMoveWord(
                            stats, d->w0 & NDS_RENDERER_MOVEWORD_OFFSET_MASK,
                            d->w1);
                    }
                }
            }
            if ((epoch != NULL) && (pass == 0u) &&
                (epoch->material_slot != NDS_NATIVE_MATERIAL_NONE) &&
                ((u32)epoch->material_slot < input->material_count) &&
                (input->materials != NULL))
            {
                const NDSRendererNativeMaterial *material =
                    &input->materials[epoch->material_slot];

                if ((material->effects &
                     NDS_RENDERER_NATIVE_MATERIAL_BLEND) != 0u)
                {
                    stats->blend_color = material->blend_color;
                }
                if ((material->effects &
                     NDS_RENDERER_NATIVE_MATERIAL_LIGHT1) != 0u)
                {
                    ndsRendererRecordLightColor(stats, 1u, material->light1);
                }
                if ((material->effects &
                     NDS_RENDERER_NATIVE_MATERIAL_LIGHT2) != 0u)
                {
                    ndsRendererRecordLightColor(stats, 2u, material->light2);
                }
            }
        }
    }
}

/* A root reading the carried blend colour keys what its walk reads of it:
 * whether a G_AC_THRESHOLD run would decline (ndsFtrLeanMatRun). */
static inline u32 ndsFtrLeanRootKeyCarriedBlend(u32 key, u32 blend_color)
{
    u32 h = (key ^ (((blend_color & 0xf0u) != 0u) ? 0x5bd1e995u :
                                                   0x27d4eb2fu)) * 16777619u;

    h ^= h >> 15;
    return (h != 0u) ? h : 1u;
}

/* A root shaded in the carried lights keys them: they are in its words. */
static inline u32 ndsFtrLeanRootKeyCarriedLight(u32 key,
                                                const NDSRendererStats *stats)
{
    u32 h = (key ^ stats->light_color_1) * 16777619u;

    h = (h ^ stats->light_color_2) * 16777619u;
    h ^= h >> 15;
    return (h != 0u) ? h : 1u;
}

/* ndsFtrLeanRootSelfContained's answers, by root and the inputs it reads
 * beyond the root's own tables (light preamble, preamble light flag, the
 * plan's writers, the materials' state words): most lists repeat them. */
#define NDS_FTR_LEAN_SELF_CACHE 64u
typedef struct NDSFtrLeanSelfCache
{
    const NDSNativeRoot *root;
    u32 sig;
    u32 self;
} NDSFtrLeanSelfCache;
static NDSFtrLeanSelfCache sNdsFtrLeanSelfCache[NDS_FTR_LEAN_SELF_CACHE];
static u32 sNdsFtrLeanSelfCacheGen;

static u32 NDS_FIGHTER_PACKET_COLD_CODE
ndsFtrLeanRootSelfContainedCached(const NDSNativeFighterRuntimeTables *tables,
                                  const NDSNativeRoot *root, u32 light_ok,
                                  const NDSRendererNativeFighterRoot *input,
                                  u32 any)
{
    NDSFtrLeanSelfCache *c;
    u32 sig = 2166136261u;
    u32 k;

    if (sNdsFtrLeanSelfCacheGen != gNdsTaskmanHeapGeneration + 1u)
    {
        memset(sNdsFtrLeanSelfCache, 0, sizeof(sNdsFtrLeanSelfCache));
        sNdsFtrLeanSelfCacheGen = gNdsTaskmanHeapGeneration + 1u;
    }
#define NDS_FTR_LEAN_SELF_MIX(v) sig = (sig ^ (u32)(v)) * 16777619u
    NDS_FTR_LEAN_SELF_MIX((uintptr_t)tables);
    NDS_FTR_LEAN_SELF_MIX(light_ok | (any << 1) |
                          (((input->preamble != NULL) &&
                            ((input->preamble->flags &
                              NDS_RENDERER_NATIVE_PREAMBLE_LIGHT_VALID) !=
                             0u)) ? 0x100u : 0u));
    NDS_FTR_LEAN_SELF_MIX(input->material_count);
    for (k = 0u; (input->materials != NULL) && (k < input->material_count);
         k++)
    {
        const NDSRendererNativeMaterial *mt = &input->materials[k];

        NDS_FTR_LEAN_SELF_MIX(mt->effects);
        NDS_FTR_LEAN_SELF_MIX(mt->palette_tile_w0);
        NDS_FTR_LEAN_SELF_MIX(mt->palette_tile_w1);
        NDS_FTR_LEAN_SELF_MIX(mt->load_block_w1);
        NDS_FTR_LEAN_SELF_MIX(mt->render_tile_size_w1);
        NDS_FTR_LEAN_SELF_MIX(mt->scroll_tile_size_w1);
        NDS_FTR_LEAN_SELF_MIX(mt->texture_w0);
    }
#undef NDS_FTR_LEAN_SELF_MIX
    c = &sNdsFtrLeanSelfCache[(((u32)(uintptr_t)root >> 2) ^ sig) &
                              (NDS_FTR_LEAN_SELF_CACHE - 1u)];
    if ((c->root != root) || (c->sig != sig))
    {
        c->root = root;
        c->sig = sig;
        c->self = ndsFtrLeanRootSelfContained(tables, root, light_ok, input,
                                              ndsFtrLeanSelfImageOf(tables),
                                              any);
    }
    return c->self;
}

/* The inputs a self-contained root's block is a function of: its tables,
 * root, asset base, light preamble, palette slot, corner format, GX slots,
 * preamble and material rows -- the rows by the material words they are
 * built from (`material_key`, the event path's per-root fold). Not the
 * colour modulate: it moves only the shade words (ndsRendererResolve-
 * EpochShade's diffuse/ambient), which a copy re-derives
 * (ndsFtrLeanRederiveSites).
 *
 * The root by its row, not its address: a content's root programs (Meta
 * Knight's Live1..Live6) repeat the base program's rows, and a walk reads
 * only the row. Keyed by address, a block recorded under one program never
 * served another (Meta Knight copied 10% of his roots). Not the preamble's
 * light direction either: the walk writes it only into the head's vector
 * word, which a copy writes from the live preamble (light_word). */
static u32 ndsFtrLeanRootKeyPrefix(const NDSNativeFighterRuntimeTables *tables,
                                   const NDSNativeRoot *root,
                                   const NDSRendererNativeFighterRoot *input,
                                   const void *root_asset_base,
                                   const void *light_preambles,
                                   u32 light_count, u32 palette_slot,
                                   u32 vtx10)
{
    const NDSRendererNativeFighterPreamble *pre = input->preamble;
    u32 h = 2166136261u;

#define NDS_FTR_LEAN_ROOT_MIX(v) h = (h ^ (u32)(v)) * 16777619u
    NDS_FTR_LEAN_ROOT_MIX((uintptr_t)tables);
    NDS_FTR_LEAN_ROOT_MIX(root->root_offset);
    NDS_FTR_LEAN_ROOT_MIX((u32)root->first_epoch |
                          ((u32)root->tail_state_first << 16));
    NDS_FTR_LEAN_ROOT_MIX((u32)root->source_command_count |
                          ((u32)root->epoch_count << 16) |
                          ((u32)root->tail_state_count << 24));
    NDS_FTR_LEAN_ROOT_MIX((u32)root->tail_sync_count |
                          ((u32)root->light_preamble << 8));
    NDS_FTR_LEAN_ROOT_MIX((uintptr_t)root_asset_base);
    NDS_FTR_LEAN_ROOT_MIX((uintptr_t)light_preambles);
    NDS_FTR_LEAN_ROOT_MIX(light_count);
    NDS_FTR_LEAN_ROOT_MIX(palette_slot | (vtx10 << 8));
    NDS_FTR_LEAN_ROOT_MIX((u32)input->gx_parent_slot |
                          ((u32)input->gx_store_slot << 8) |
                          ((u32)input->gx_seed_is_identity << 16));
    if (pre != NULL)
    {
        NDS_FTR_LEAN_ROOT_MIX(pre->geometry_mode);
        NDS_FTR_LEAN_ROOT_MIX(pre->cycle_type);
        NDS_FTR_LEAN_ROOT_MIX(pre->render_mode);
        NDS_FTR_LEAN_ROOT_MIX(pre->prim_color);
        NDS_FTR_LEAN_ROOT_MIX(pre->env_color);
        NDS_FTR_LEAN_ROOT_MIX(pre->flags);
    }
    NDS_FTR_LEAN_ROOT_MIX(input->material_count);
#undef NDS_FTR_LEAN_ROOT_MIX
    return h;
}

/* ... with its materials: all of their words, or their geometry. */
static inline u32 ndsFtrLeanRootKeyEnd(u32 prefix, u32 material_key)
{
    u32 h = (prefix ^ material_key) * 16777619u;

    h ^= h >> 15;
    return (h != 0u) ? h : 1u;
}

/* End the open packed header, so the next command starts a block. */
static void ndsFtrLeanPackClose(NDSFtrLeanPacker *pk)
{
    if (pk->fault != 0u)
    {
        return;
    }
    if ((pk->header_valid != 0u) && (pk->last_params == 0u))
    {
        if (pk->count >= pk->capacity)
        {
            pk->fault = 1u;
            return;
        }
        pk->words[pk->count++] = 0u;
    }
    pk->cmd_slot = 4u;
    pk->header_valid = 0u;
    pk->last_params = 0u;
}

/* A donor's block is still what a walk would write: its textures are the
 * cache entries it bound. */
static u32 ndsFtrLeanRootRecResident(const NDSFighterPacketTexture *textures,
                                     u32 texture_count,
                                     const NDSFtrLeanRootRec *rec)
{
    u32 mask = rec->tex_mask;

    while (mask != 0u)
    {
        const u32 i = (u32)__builtin_ctz(mask);
        const NDSFighterPacketTexture *t = &textures[i];
        const NDSRendererHardwareTextureCacheEntry *entry;

        mask &= mask - 1u;
        if ((i >= texture_count) || (t->slot_plus1 == 0u) ||
            ((u32)t->slot_plus1 > NDS_RENDERER_HW_TEXTURE_CACHE_COUNT))
        {
            return FALSE;
        }
        entry = &sNdsRendererHardwareTextureCache[t->slot_plus1 - 1u];
        if ((entry->ready == FALSE) || ((u32)(u16)entry->name != t->name) ||
            (entry->key_generation != t->key_generation))
        {
            return FALSE;
        }
    }
    return TRUE;
}

/* A copied block's shade words, re-derived as ndsFighterPacketApplyTintPrims
 * derives them for the list's modulate and the roots' live prims (the donor
 * may hold them at another modulate). */
static void ndsFtrLeanRederiveSites(NDSFighterPacket *packet, u32 first,
                                    u32 count,
                                    const NDSRendererNativeFighterRoot *inputs,
                                    u32 modulate)
{
    u32 i;

    for (i = first; i < first + count; i++)
    {
        const NDSFighterPacketShadeSite *site = &packet->sites[i];
        u32 material_color = site->material_color;
        u32 diffuse;
        u32 ambient;

        if ((site->prim_from_root != 0u) &&
            ((u32)site->root < packet->root_count) &&
            (inputs[site->root].preamble != NULL))
        {
            material_color = inputs[site->root].preamble->prim_color;
        }
        diffuse = ndsRendererMaterialColor15(
            site->light_color_1, material_color, site->use_material,
            modulate);
        ambient = ndsRendererMaterialColor15(
            site->light_color_2, material_color, site->use_material,
            modulate);
        diffuse = ndsRendererClampDiffuseToMaterial(
            diffuse, ambient, material_color, site->use_material, modulate);
        packet->words[site->index] = diffuse | (ambient << 16);
    }
}

/* The parameter words of each packed GX command a lean list carries (GBATEK
 * 0x10-0x41); 0xff for an opcode it never carries, which the block walk below
 * refuses. */
static const u8 sNdsFtrLeanGxParams[0x42] = {
    [0x00] = 0u,
    [0x01 ... 0x0f] = 0xffu,
    [0x10] = 1u,  [0x11] = 0u,  [0x12] = 1u,  [0x13] = 1u,
    [0x14] = 1u,  [0x15] = 0u,  [0x16] = 16u, [0x17] = 12u,
    [0x18] = 16u, [0x19] = 12u, [0x1a] = 9u,  [0x1b] = 3u,
    [0x1c] = 3u,  [0x1d ... 0x1f] = 0xffu,
    [0x20] = 1u,  [0x21] = 1u,  [0x22] = 1u,  [0x23] = 2u,
    [0x24] = 1u,  [0x25] = 1u,  [0x26] = 1u,  [0x27] = 1u,
    [0x28] = 1u,  [0x29] = 1u,  [0x2a] = 1u,  [0x2b] = 1u,
    [0x2c ... 0x2f] = 0xffu,
    [0x30] = 1u,  [0x31] = 1u,  [0x32] = 1u,  [0x33] = 1u,
    [0x34 ... 0x3f] = 0xffu,
    [0x40] = 1u,  [0x41] = 0u,
};

/* The dummy word behind a header's parameters (ndsFtrLeanPack): 1 if its last
 * command takes none. */
static u32 ndsFtrLeanPackPad(u32 header)
{
    while (header > 0xffu)
    {
        header >>= 8;
    }
    return ((header < sizeof(sNdsFtrLeanGxParams)) &&
            (sNdsFtrLeanGxParams[header] == 0u)) ? 1u : 0u;
}

/* Copy whole blocks of packed commands (the packer's layout: a header of four
 * opcodes, their parameters, a dummy word where the last opcode takes none) and
 * add `delta` (mod 64) to the polygon ID of every POLYGON_ATTR in them. FALSE when
 * they do not parse. In one pass: the words written are not in the data cache, and
 * to read them back took as long as the copy. Nearly every header is four corner
 * commands, of one parameter each unless the corners are VTX_16. */
static u32 __attribute__((noinline, target("arm"), optimize("O2")))
ndsFtrLeanCopyWords(u32 *to, const u32 *from, u32 count, u32 delta, u32 vtx10)
{
    const u32 *const end = from + count;

    if (delta == 0u)
    {
        memcpy(to, from, count * sizeof(u32));
        return TRUE;
    }
    while (from < end)
    {
        u32 header = *from;
        u32 params = 1u;
        u32 slot;

        if ((vtx10 != 0u) && ((header & 0xf8f8f8f8u) == 0x20202020u))
        {
#if defined(__arm__)
            /* (Five words at a time: a store by itself costs the bus twice what
             * one of a burst does.) */
            __asm__ volatile(
                "0:\tldmia\t%1!, {r4, r5, r6, r7, r8}\n\t"
                "stmia\t%0!, {r4, r5, r6, r7, r8}\n\t"
                "cmp\t%1, %2\n\t"
                "bhs\t1f\n\t"
                "ldr\tr4, [%1]\n\t"
                "and\tr4, r4, %3\n\t"
                "cmp\tr4, %4\n\t"
                "beq\t0b\n"
                "1:"
                : "+r"(to), "+r"(from)
                : "r"(end), "r"(0xf8f8f8f8u), "r"(0x20202020u)
                : "r4", "r5", "r6", "r7", "r8", "cc", "memory");
#else
            for (slot = 0u; slot < 5u; slot++)
            {
                *to++ = *from++;
            }
#endif
            continue;
        }
        for (slot = 0u; slot < 4u; slot++)
        {
            const u32 op = (header >> (slot * 8u)) & 0xffu;
            const u32 n = (op < sizeof(sNdsFtrLeanGxParams)) ?
                (u32)sNdsFtrLeanGxParams[op] : 0xffu;

            if (n == 0xffu)
            {
                return FALSE;
            }
            if ((op == 0x29u) && (from + params < end))
            {
                const u32 attr = from[params];

                to[params] = (attr & ~((u32)NDS_RENDERER_POLY_ID_MASK << 24)) |
                    ((((attr >> 24) + delta) & NDS_RENDERER_POLY_ID_MASK) <<
                     24);
            }
            else
            {
                u32 k;

                for (k = params; k < params + n; k++)
                {
                    to[k] = from[k];
                }
            }
            params += n;
        }
        to[0] = header;
        if (ndsFtrLeanPackPad(header) != 0u)
        {
            to[params++] = 0u;
        }
        from += params;
        to += params;
    }
    return (from == end) ? TRUE : FALSE;
}

/* A held list's block `k` as a source; FALSE when its record is not sound. */
static u32 ndsFtrLeanBlockOfDonor(const NDSFtrLeanDonor *donor, u32 k,
                                  const NDSFtrLeanRootRec *rec,
                                  NDSFtrLeanBlockSrc *src)
{
    const NDSFighterPacket *packet = donor->packet;

    if ((rec->end <= rec->start) || ((u32)rec->end > packet->word_count) ||
        (((u32)rec->site_first + rec->site_count) > packet->site_count) ||
        (((u32)rec->tint_first + rec->tint_count) >
         (u32)packet->tint_bind_count) ||
        (((u32)rec->texgen_first + rec->texgen_count) >
         (u32)packet->texgen_group_count) ||
        (k >= packet->root_count))
    {
        return FALSE;
    }
    src->words = packet->words;
    src->root = &packet->roots[k];
    src->sites = &packet->sites[rec->site_first];
    src->tints = &packet->tint_binds[rec->tint_first];
    src->texgens = &packet->texgen_groups[rec->texgen_first];
    src->texgen_sites = packet->texgen_sites;
    src->textures = donor->textures;
    src->list = packet;
    src->old_tints = donor->old_tints;
    src->plan_any = donor->plan_any;
    return TRUE;
}

/* The words of bind `t`'s tile in the live set, if it still has one and the
 * list keeps the same words for it. */
static u32 ndsFtrLeanTintBindNow(const NDSFighterPacketTintBind *t,
                                 u32 *teximage, u32 *pltt)
{
    *teximage = 0u;
    *pltt = 0xffffffffu;
    return ((ndsFtrLeanTintTileWords(t->rgb, 1u, teximage, pltt) != FALSE) &&
            (((u32)t->pal_index == NDS_FIGHTER_PACKET_INDEX_NONE) ==
             (*pltt == 0xffffffffu))) ? TRUE : FALSE;
}

/* Copy the `n` blocks from `source`'s on (ndsFtrLeanRunOf) as this list's roots
 * from `first` on: the words at a fresh header, the root entries, records, sites,
 * tint binds, texgen groups and textures re-based, the counters added. A block
 * with a look shows that one's textures instead. FALSE (nothing written but words
 * behind the list's end) when a table would overflow, a tint's tile is gone or
 * the look does not fit.
 * (2026-12-23: in one go. A new list is another's but for a root or two; root by
 * root the copy took 3.2K ticks each.) */
static u32 NDS_FIGHTER_PACKET_COLD_CODE
ndsFtrLeanBlocksCopy(NDSFtrLeanMat *m, u32 first, u32 n,
                     const NDSFtrLeanSource *source,
                     const NDSRendererNativeFighterRoot *inputs,
                     NDSRendererStats *stats)
{
    const NDSFtrLeanBlockSrc *const from = &source->from;
    const NDSFtrLeanRootRec *const recs = source->rec;
    const NDSFtrLeanRootRec *const last = &recs[n - 1u];
    const NDSFtrLeanLook *const look = source->look;
    const NDSFighterPacketTexture *const textures = (look != NULL) ?
        (const NDSFighterPacketTexture *)(const void *)(look + 1) :
        from->textures;
    const NDSFighterPacketShadeSite *site = from->sites;
    const NDSFighterPacketTintBind *tint = from->tints;
    const NDSFighterPacketTexgenGroup *group = from->texgens;
    const u32 count = (u32)last->end - recs->start;
    const u32 sites = (u32)last->site_first + last->site_count -
        recs->site_first;
    const u32 tints = (u32)last->tint_first + last->tint_count -
        recs->tint_first;
    const u32 groups = (u32)last->texgen_first + last->texgen_count -
        recs->texgen_first;
    NDSFighterPacket *const packet = m->packet;
    NDSFtrLeanPacker *const pk = &m->pk;
    u32 *const words = &pk->words[pk->count];
    const u32 delta = pk->count - recs->start;
    const u32 ids = (stats->texture_combine_count - recs->combine_base) &
        NDS_RENDERER_POLY_ID_MASK;
    NDSFtrLeanRootRec *out;
    u8 texture_at[NDS_FIGHTER_PACKET_TEXTURE_MAX];
    u32 bound = (look != NULL) ? ((1u << look->texture_count) - 1u) : 0u;
    u32 texture_count = packet->texture_count;
    u32 texgen_sites = packet->texgen_site_count;
    u32 mask;
    u32 i;
    u32 k;

    if ((packet->site_count + sites > NDS_FIGHTER_PACKET_SITE_MAX) ||
        (packet->tint_bind_count + tints > NDS_FIGHTER_PACKET_TINT_BIND_MAX) ||
        (packet->texgen_group_count + groups >
         NDS_FIGHTER_PACKET_TEXGEN_GROUP_MAX) ||
        (pk->fault != 0u) || (pk->count + count > pk->capacity) ||
        (pk->count + count > 0xffffu))
    {
        return FALSE;
    }
    for (i = 0u; i < groups; i++)
    {
        texgen_sites += group[i].site_count;
    }
    if (texgen_sites > NDS_FIGHTER_PACKET_TEXGEN_SITE_MAX)
    {
        return FALSE;
    }
    for (i = 0u; (from->old_tints != 0u) && (i < tints); i++)
    {
        u32 teximage;
        u32 pltt;

        if (ndsFtrLeanTintBindNow(&tint[i], &teximage, &pltt) == FALSE)
        {
            return FALSE;
        }
    }
    for (i = 0u; (look == NULL) && (i < n); i++)
    {
        bound |= recs[i].tex_mask;
    }
    for (mask = bound; mask != 0u; mask &= mask - 1u)
    {
        const u32 b = (u32)__builtin_ctz(mask);

        /* (Two lists of a fighter have their tables alike.) */
        k = b;
        if ((b >= (u32)packet->texture_count) ||
            (packet->textures[b].slot_plus1 != textures[b].slot_plus1))
        {
            for (k = 0u; (k < (u32)packet->texture_count) &&
                         (packet->textures[k].slot_plus1 !=
                          textures[b].slot_plus1); k++)
            {
            }
        }
        if (k == (u32)packet->texture_count)
        {
            texture_count++;
            k = 0xffu;
        }
        texture_at[b] = (u8)k;
    }
    if (texture_count > NDS_FIGHTER_PACKET_TEXTURE_MAX)
    {
        return FALSE;
    }
    if ((ndsFtrLeanCopyWords(words, &from->words[recs->start], count, ids,
                             m->vtx10) == FALSE) ||
        ((look != NULL) && (ndsFtrLeanLookApply(words, count, look) == FALSE)))
    {
        return FALSE;
    }
    NDS_FTR_LEAN_CTR(gNdsFtrLean.root_copy_words += count);
    NDS_FTR_LEAN_CTR(gNdsFtrLean.root_copies += n);
    if (texgen_sites > ndsFtrLeanTexgenSiteRoom(packet))
    {
        packet->root_rec_count = 0u;        /* the records go */
    }
    out = &ndsFtrLeanRootRecs(packet)[first];
    texture_count = packet->texture_count;
    pk->count += count;
    k = packet->site_count;
    for (i = 0u; i < n; i++)
    {
        const NDSFtrLeanRootRec *const rec = &recs[i];
        const u32 root = first + i;
        const u32 seed = from->root[i].seed_index;
        u32 tex_mask = 0u;
        u32 c;

        for (mask = (look != NULL) ? bound : rec->tex_mask; mask != 0u;
             mask &= mask - 1u)
        {
            const u32 b = (u32)__builtin_ctz(mask);

            if (texture_at[b] == 0xffu)
            {
                texture_at[b] = (u8)texture_count;
                packet->textures[texture_count++] = textures[b];
            }
            tex_mask |= 1u << texture_at[b];
        }
        if (packet->root_rec_count != 0u)
        {
            out[i] = *rec;
            out[i].key = (look != NULL) ? source->key : rec->key;
            out[i].start = (u16)(rec->start + delta);
            out[i].end = (u16)(rec->end + delta);
            out[i].site_first = (u8)packet->site_count;
            out[i].tint_first = packet->tint_bind_count;
            out[i].texgen_first = packet->texgen_group_count;
            out[i].combine_base =
                (u8)((rec->combine_base + ids) & NDS_RENDERER_POLY_ID_MASK);
            out[i].tex_mask = tex_mask;
        }
        packet->roots[root].seed_index =
            (seed != NDS_FIGHTER_PACKET_INDEX_NONE) ? (u16)(seed + delta) :
                                                      (u16)seed;
        for (c = rec->site_count; c != 0u; c--, site++)
        {
            NDSFighterPacketShadeSite *const to =
                &packet->sites[packet->site_count++];

            *to = *site;
            to->index = (u16)(to->index + delta);
            to->root = (u8)root;
        }
        for (c = rec->tint_count; c != 0u; c--, tint++)
        {
            NDSFighterPacketTintBind *const to =
                &packet->tint_binds[packet->tint_bind_count++];

            *to = *tint;
            to->tex_index = (u16)(to->tex_index + delta);
            to->root = (u8)root;
            if (to->pal_index != NDS_FIGHTER_PACKET_INDEX_NONE)
            {
                to->pal_index = (u16)(to->pal_index + delta);
            }
            if (from->old_tints != 0u)
            {
                u32 teximage;
                u32 pltt;

                (void)ndsFtrLeanTintBindNow(to, &teximage, &pltt);
                pk->words[to->tex_index] = teximage;
                if (to->pal_index != NDS_FIGHTER_PACKET_INDEX_NONE)
                {
                    pk->words[to->pal_index] = pltt;
                }
            }
        }
        for (c = rec->texgen_count; c != 0u; c--, group++)
        {
            NDSFighterPacketTexgenGroup *const to =
                &packet->texgen_groups[packet->texgen_group_count++];
            const NDSFighterPacketTexgenSite *corner =
                &from->texgen_sites[group->first_site];
            u32 corners;

            *to = *group;
            if (to->reserved[1] != 0u)
            {
                to->origin_s += delta;  /* GX texgen: its matrix's first word */
            }
            to->first_site = packet->texgen_site_count;
            to->root = (u8)root;
            for (corners = to->site_count; corners != 0u; corners--, corner++)
            {
                NDSFighterPacketTexgenSite *const at =
                    &packet->texgen_sites[packet->texgen_site_count++];

                *at = *corner;
                at->index = (u16)(at->index + delta);
            }
        }
        c = (u32)packet->tint_bind_seen + rec->tint_seen;
        packet->tint_bind_seen = (u8)((c > 0xffu) ? 0xffu : c);
        if ((rec->flags & NDS_FTR_LEAN_ROOT_FENCE) != 0u)
        {
            packet->needs_fence = 1u;
        }
        if (((rec->flags & NDS_FTR_LEAN_ROOT_LIT) != 0u) &&
            (m->light_written == FALSE))
        {
            /* MatShade's first lit epoch: the head's vector (patched per draw
             * where the root's preamble carries one). */
            const NDSRendererNativeFighterPreamble *const pre =
                inputs[root].preamble;

            packet->light_root = (u8)root;
            packet->light_valid = 1u;
            pk->words[packet->light_index] =
                ((pre != NULL) &&
                 ((pre->flags & NDS_RENDERER_NATIVE_PREAMBLE_LIGHT_VALID) !=
                  0u)) ?
                    ndsFighterPacketLightWord(pre->light_dir_x,
                                              pre->light_dir_y,
                                              pre->light_dir_z) :
                    ndsFighterPacketLightWord(stats->light_dir_x,
                                              stats->light_dir_y,
                                              stats->light_dir_z);
            m->light_written = TRUE;
        }
        stats->texture_combine_count += rec->combine_count;
        m->run_count += (u32)rec->raw_runs + rec->cross_runs;
        m->triangle_count += rec->triangles;
        m->raw_triangles += rec->raw_triangles;
        m->raw_reuse += (u32)rec->raw_triangles - rec->raw_runs;
        m->cross_triangles += rec->cross_triangles;
        m->cross_reuse += (u32)rec->cross_triangles - rec->cross_runs;
        m->vertex_loads += rec->vertex_loads;
        m->prepare_begin += rec->prepare_begin;
        m->prepare_reuse += rec->prepare_reuse;
        m->texture_binds += rec->texture_binds;
        m->tint_binds += rec->tint_binds;
    }
    packet->texture_count = (u8)texture_count;
    /* A list has its shade words at the tint and the prims it was drawn in. */
    if ((from->list == NULL) || (from->root != &from->list->roots[first]) ||
        (from->list->tint_modulate != packet->tint_modulate) ||
        (from->list->tint_prim_hash != packet->tint_prim_hash))
    {
        ndsFtrLeanRederiveSites(packet, k, sites, inputs,
                                packet->tint_modulate);
    }
    return TRUE;
}

/* The list the slot draws, kept whole in the learn's buffer because the next one
 * is written over it (ndsFtrLeanKeepDonor). */
static NDSFtrLeanDonor sNdsFtrLeanHeldDonor;
static u32 sNdsFtrLeanHeldVtx10;
static u32 sNdsFtrLeanHeldFor;          /* battle slot + 1, 0: none */

/* The lists of the slot that a list for entry `entry` may copy from: those it is
 * not written over. A wide list takes both entries' halves, where only the one
 * in the spare buffer still stands, and any list lands on a wide one. */
static u32 NDS_FIGHTER_PACKET_COLD_CODE
ndsFtrLeanDonorsOf(u32 battle_slot, u32 entry, u32 wide, u32 vtx10,
                   NDSFtrLeanDonor *donors)
{
    const NDSFtrLeanSlotState *slot_state = &sNdsFtrLeanSlots[battle_slot];
    u32 donor_count = 0u;
    u32 e;

    if ((sNdsFtrLeanHeldFor == (battle_slot + 1u)) &&
        (sNdsFtrLeanHeldVtx10 == vtx10))
    {
        donors[donor_count++] = sNdsFtrLeanHeldDonor;
    }
    for (e = 0u; e <= NDS_FTR_LEAN_SPARE; e++)
    {
        const NDSFtrLeanEntryState *des = &slot_state->entry[e];
        NDSFtrLeanDonor *donor;
        NDSFighterPacket *dp;

        if ((des->valid == 0u) ||
            ((des->valid & NDS_FTR_LEAN_VALID_WIDE) != 0u) ||
            ((e < NDS_FTR_LEAN_ENTRIES) &&
             (ndsFtrLeanEntryUsable(e) == FALSE)) ||
            ((e == NDS_FTR_LEAN_SPARE) &&
             ((slot_state->spare_buf == NULL) ||
              (slot_state->spare_gen != gNdsTaskmanHeapGeneration))) ||
            (des->vtx10 != vtx10))
        {
            continue;
        }
        dp = ndsFtrLeanEntryPacket(battle_slot, e);
        if ((dp->valid == 0u) || (dp->root_rec_count == 0u) ||
            ((wide != FALSE) ?
                 ((const void *)dp != (const void *)slot_state->spare_buf) :
                 (e == entry)))
        {
            continue;
        }
        donor = &donors[donor_count++];
        donor->packet = dp;
        donor->textures = dp->textures;
        donor->touched = 0u;
        donor->plan_any = des->plan_any;
        donor->old_tints =
            ((des->tint_set_generation != gNdsFighterTintSetGeneration) ||
             (des->tint_repatch != 0u)) ? 1u : 0u;
        if ((des->variant_count != 0u) && (des->variant_cur != 0u))
        {
            /* It shows a variant: a few words of a few roots, and the
             * variant's texture table. Every other root still is the base's
             * block, under the base's table (its record 0). Until 2026-12-22
             * the whole list was passed over: a Samus mid-blink walked all of
             * her nineteen roots, ~700K ticks. */
            const NDSFtrLeanVariant *shown = ndsFtrLeanVariantRecord(
                battle_slot, e, des->variant_cur);
            const NDSFtrLeanRootRec *recs = ndsFtrLeanRootRecs(dp);
            u32 k;
            u32 i;

            donor->textures =
                ndsFtrLeanVariantRecord(battle_slot, e, 0u)->textures;
            for (k = 0u; k < (u32)dp->root_rec_count; k++)
            {
                for (i = 0u; i < (u32)shown->diff_count; i++)
                {
                    if (((u32)shown->index[i] >= recs[k].start) &&
                        ((u32)shown->index[i] < recs[k].end))
                    {
                        donor->touched |= 1u << k;
                        break;
                    }
                }
            }
        }
    }
    return donor_count;
}

/* The held block of a root: the one of `key`, in the plan's donors or the store;
 * else a donor's of the same `geo`, with the look that makes it that of `key`.
 * FALSE when there is none; `rec` is then the block a look would do for, or
 * NULL. A list of the fighter has it at the root's own place, `at`, nearly
 * always: it is asked there first. */
static u32 NDS_FIGHTER_PACKET_COLD_CODE
ndsFtrLeanPlanSource(u32 at, u32 key, u32 geo, NDSFtrLeanBlockSrc *src,
                     const NDSFtrLeanRootRec **rec,
                     const NDSFtrLeanLook **look)
{
    u32 pass;

    *rec = NULL;
    *look = NULL;
    for (pass = 0u; pass < 2u; pass++)
    {
        u32 d;

        for (d = 0u; d < sNdsFtrLeanPlan.donor_count; d++)
        {
            const NDSFtrLeanDonor *donor = &sNdsFtrLeanPlan.donors[d];
            const NDSFtrLeanRootRec *recs = ndsFtrLeanRootRecs(donor->packet);
            const u32 count = donor->packet->root_rec_count;
            u32 k = at;
            u32 left;

            for (left = count; left != 0u; left--, k++)
            {
                k = (k < count) ? k : 0u;
                if (((pass == 0u) ? (recs[k].key != key) :
                                    (recs[k].geo != geo)) ||
                    ((recs[k].flags & NDS_FTR_LEAN_ROOT_COPY) == 0u) ||
                    ((donor->touched & (1u << k)) != 0u))
                {
                    continue;
                }
                NDS_FTR_LEAN_CTR(gNdsFtrLean.root_key_hits++);
                if (((pass != 0u) ||
                     (ndsFtrLeanRootRecResident(
                          donor->textures, donor->packet->texture_count,
                          &recs[k]) != FALSE)) &&
                    (ndsFtrLeanBlockOfDonor(donor, k, &recs[k], src) != FALSE))
                {
                    *rec = &recs[k];
                    if (pass != 0u)
                    {
                        *look = ndsFtrLeanLookFind(key);
                    }
                    return ((pass == 0u) || (*look != NULL)) ? TRUE : FALSE;
                }
                break;
            }
        }
        if ((pass == 0u) && (ndsFtrLeanBlockFind(key, src, rec) != FALSE))
        {
            return TRUE;
        }
    }
    return FALSE;
}

/* Root `i`'s held block under `key` (its own, or with the blend colour the roots
 * before it leave), searched for once as long as nothing it may name has moved:
 * neither the ring nor a texture. */
static const NDSFtrLeanSource *NDS_FIGHTER_PACKET_COLD_CODE
ndsFtrLeanPlanSourceOf(u32 i, u32 key)
{
    NDSFtrLeanSource *source = &sNdsFtrLeanPlan.source[i];
    const u32 fence = sNdsRendererHardwareTextureKeyGeneration ^
        (sNdsRendererRuntimeTextureCacheEvictCount << 16);

    if ((source->ring != sNdsFtrLeanRingSerial + 1u) ||
        (source->key != key) || (source->fence != fence))
    {
        source->held = ndsFtrLeanPlanSource(i, key, sNdsFtrLeanPlan.geo[i],
                                            &source->from, &source->rec,
                                            &source->look);
        source->key = key;
        source->fence = fence;
        source->ring = sNdsFtrLeanRingSerial + 1u;
    }
    return source;
}

/* How many roots from `first` on, whose block `source` is, that block's list has
 * side by side: they are copied in one go. */
static u32 NDS_FIGHTER_PACKET_COLD_CODE
ndsFtrLeanRunOf(const NDSFtrLeanSource *source, u32 first, u32 root_count)
{
    const NDSFighterPacket *const list = source->from.list;
    const NDSFtrLeanRootRec *rec = source->rec;
    u32 n = 1u;

    if ((list == NULL) || (source->look != NULL) ||
        (source->from.old_tints != 0u) ||
        /* (a root reads the colours the ones before it leave) */
        ((sNdsFtrLeanPlan.any_blend | sNdsFtrLeanPlan.light_roots) != 0u)
#if NDS_TICK_HUD
        || (gNdsFtrLeanBlocksVerify != 0u)      /* each is walked again */
#endif
        )
    {
        return 1u;
    }
    for (; first + n < root_count; n++, rec++)
    {
        const NDSFtrLeanSource *const next = ndsFtrLeanPlanSourceOf(
            first + n, sNdsFtrLeanPlan.key[first + n]);

        /* (One list's records are in order: what each adds follows on what the
         * one before it added.) */
        if ((next->held == FALSE) || (next->look != NULL) ||
            (next->from.list != list) || (next->rec != rec + 1) ||
            (rec[1].start != rec->end) ||
            (rec[1].combine_base != ((rec->combine_base + rec->combine_count) &
                                     NDS_RENDERER_POLY_ID_MASK)))
        {
            break;
        }
    }
    return n;
}

/* What a root's materials write. */
static u32 ndsFtrLeanMaterialsAny(const NDSRendererNativeFighterRoot *input)
{
    u32 any = 0u;
    u32 k;

    for (k = 0u; k < input->material_count; k++)
    {
        const u32 fx = input->materials[k].effects;

        if ((fx & NDS_RENDERER_NATIVE_MATERIAL_PALETTE_TLUT) != 0u)
        {
            any |= NDS_FTR_LEAN_ANY_TLUT;
        }
        if (((fx & NDS_RENDERER_NATIVE_MATERIAL_BLEND) != 0u) &&
            NDS_FTR_LEAN_BLEND_READS(input->materials[k].blend_color))
        {
            any |= NDS_FTR_LEAN_ANY_BLEND;
        }
        if ((fx & (NDS_RENDERER_NATIVE_MATERIAL_LIGHT1 |
                   NDS_RENDERER_NATIVE_MATERIAL_LIGHT2)) != 0u)
        {
            any |= NDS_FTR_LEAN_ANY_LIGHT;
        }
    }
    return any;
}

/* The keys of root `i` of a resolved plan
 * (ndsRendererNativePreflightProductionOwner), and whether it may set the blend
 * colour, which the roots after it key. */
static void ndsFtrLeanPlanKey(const NDSRendererNativeFighterRoot *inputs, u32 i,
                              const void *asset_base, u32 vtx10)
{
    const NDSRendererNativeFighterRoot *input = &inputs[i];
    const u32 prefix = ndsFtrLeanRootKeyPrefix(
        sNdsNativeProductionResolvedTables[i],
        sNdsNativeProductionResolvedRoots[i], input,
        (input->asset_base != NULL) ? input->asset_base : asset_base,
        (const void *)sNdsNativeProductionResolvedLightPreambles[i],
        sNdsNativeProductionResolvedLightPreambleCounts[i],
        sNdsNativeFighterActiveOwner->cross_palette_slots[i], vtx10);

    sNdsFtrLeanPlan.key[i] =
        ndsFtrLeanRootKeyEnd(prefix, gNdsFtrLeanRootMaterialKey[i]);
    sNdsFtrLeanPlan.geo[i] =
        ndsFtrLeanRootKeyEnd(prefix, gNdsFtrLeanRootGeometryKey[i]);
    sNdsFtrLeanPlan.any_blend |= ndsFtrLeanSelfImageOf(
        sNdsNativeProductionResolvedTables[i])->any & NDS_FTR_LEAN_ANY_BLEND;
}

/* First half of a plan for entry `entry`: the keys and the lists to copy from.
 * Returns the roots whose material rows the materializer will read: those with
 * no held block, and every one when a root may set the blend colour. */
static u32 NDS_FIGHTER_PACKET_COLD_CODE
ndsFtrLeanPlanBlocks(u32 battle_slot, u32 entry, u32 wide,
                     const NDSRendererNativeFighterRoot *inputs, u32 root_count,
                     const void *asset_base, u32 vtx10)
{
    u32 missing = 0u;
    u32 i;

    sNdsFtrLeanPlan.any_blend = 0u;
    sNdsFtrLeanPlan.donor_count = 0u;
    if ((root_count > NDS_FTR_LEAN_ROOT_RECS) || (gNdsFtrLeanRootCopyOff != 0u)
#if NDS_TICK_HUD
        || (gNdsFtrLeanBlocksVerify != 0u)
#endif
        )
    {
        missing = 0xffffffffu;
    }
    if (root_count > NDS_FTR_LEAN_ROOT_RECS)
    {
        return missing;
    }
    if (gNdsFtrLeanRootCopyOff == 0u)
    {
        sNdsFtrLeanPlan.donor_count = ndsFtrLeanDonorsOf(
            battle_slot, entry, wide, vtx10, sNdsFtrLeanPlan.donors);
    }
    for (i = 0u; i < root_count; i++)
    {
        ndsFtrLeanPlanKey(inputs, i, asset_base, vtx10);
        sNdsFtrLeanPlan.source[i].ring = 0u;    /* of another plan's donors */
        if (ndsFtrLeanPlanSourceOf(i, sNdsFtrLeanPlan.key[i])->held == FALSE)
        {
            missing |= 1u << i;
        }
    }
    return (sNdsFtrLeanPlan.any_blend != 0u) ? 0xffffffffu : missing;
}

/* The second half: what the roots write (`any`), and TRUE when each stands alone
 * in such a list (ROOT BLOCKS), so blocks may be recorded and copied. A held
 * block says it of its own materials, and that it stood alone in the list it was
 * made in; another root is asked itself, by its material rows. A decline of
 * theirs goes to `*reason`. */
static u32 NDS_FIGHTER_PACKET_COLD_CODE
ndsFtrLeanPlanStands(const NDSRendererNativeFighterRoot *inputs, u32 root_count,
                     NDSFtrLeanRows *rows, u32 *reason)
{
    u8 made_in[NDS_FTR_LEAN_ROOT_RECS];
    u32 i;

    sNdsFtrLeanPlan.any = 0u;
    sNdsFtrLeanPlan.blend_roots = 0u;
    sNdsFtrLeanPlan.light_roots = 0u;
    if (root_count > NDS_FTR_LEAN_ROOT_RECS)
    {
        return FALSE;
    }
    for (i = 0u; i < root_count; i++)
    {
        const NDSRendererNativeFighterRoot *input = &inputs[i];
        const NDSFtrLeanSource *source;

        if (sNdsNativeProductionResolvedRoots[i]->light_preamble != 0u)
        {
            sNdsFtrLeanPlan.any |= NDS_FTR_LEAN_ANY_LIGHT;
        }
        if ((input->preamble != NULL) &&
            ((input->preamble->flags &
              NDS_RENDERER_NATIVE_PREAMBLE_LIGHT_VALID) != 0u))
        {
            sNdsFtrLeanPlan.any |= NDS_FTR_LEAN_ANY_LIGHT_DIR;
        }
        made_in[i] = 0xffu;
        source = ndsFtrLeanPlanSourceOf(i, sNdsFtrLeanPlan.key[i]);
        if (source->rec != NULL)
        {
            made_in[i] = (u8)source->from.plan_any;
            sNdsFtrLeanPlan.any |=
                (u32)source->rec->flags >> NDS_FTR_LEAN_ROOT_ANY_SHIFT;
        }
        else if ((*reason = rows->build(rows, 1u << i)) != 0u)
        {
            return FALSE;
        }
        else
        {
            sNdsFtrLeanPlan.any |= ndsFtrLeanMaterialsAny(input);
        }
    }
    sNdsFtrLeanPlan.any_blend |= sNdsFtrLeanPlan.any & NDS_FTR_LEAN_ANY_BLEND;
    for (i = 0u; i < root_count; i++)
    {
        const NDSNativeRoot *root = sNdsNativeProductionResolvedRoots[i];
        u32 self;

        if ((sNdsFtrLeanPlan.any_blend == 0u) && (made_in[i] != 0xffu) &&
            ((sNdsFtrLeanPlan.any & ~(u32)made_in[i]) == 0u))
        {
            continue;
        }
        if ((*reason = rows->build(rows, 1u << i)) != 0u)
        {
            return FALSE;
        }
        self = ndsFtrLeanRootSelfContainedCached(
            sNdsNativeProductionResolvedTables[i], root,
            ((root->light_preamble != 0u) &&
             ((u32)root->light_preamble <
              sNdsNativeProductionResolvedLightPreambleCounts[i])) ?
                TRUE : FALSE,
            &inputs[i], sNdsFtrLeanPlan.any);
        if (self == FALSE)
        {
            return FALSE;
        }
        if ((self & NDS_FTR_LEAN_SELF_BLEND) != 0u)
        {
            sNdsFtrLeanPlan.blend_roots |= 1u << i;
        }
        if ((self & NDS_FTR_LEAN_SELF_LIGHT) != 0u)
        {
            sNdsFtrLeanPlan.light_roots |= 1u << i;
        }
    }
    return TRUE;
}

/* The bind the prepare just made: its cache entry, validated per draw, or
 * the global texture fence when there is none. */
static void NDS_FIGHTER_PACKET_COLD_CODE
ndsFtrLeanMatNoteTexture(NDSFtrLeanMat *m, u32 tint)
{
    NDSFighterPacket *packet = m->packet;
    const NDSRendererHardwareTextureCacheEntry *entry =
        sNdsRendererHardwareActiveTextureEntry;
    u32 slot;
    u32 i;

    if (entry == NULL)
    {
        packet->needs_fence = 1u;
        m->root_fence = 1u;
        if ((tint == 0u) && (packet->fence_other < 0xffu))
        {
            packet->fence_other++;
        }
        return;
    }
    slot = (u32)(entry - sNdsRendererHardwareTextureCache);
    if (slot >= NDS_RENDERER_HW_TEXTURE_CACHE_COUNT)
    {
        packet->needs_fence = 1u;
        if (packet->fence_other < 0xffu)
        {
            packet->fence_other++;
        }
        return;
    }
    for (i = 0u; i < (u32)packet->texture_count; i++)
    {
        if (packet->textures[i].slot_plus1 == slot + 1u)
        {
            m->root_tex_mask |= 1u << i;
            return;
        }
    }
    if ((u32)packet->texture_count >= NDS_FIGHTER_PACKET_TEXTURE_MAX)
    {
        packet->needs_fence = 1u;
        if (packet->fence_other < 0xffu)
        {
            packet->fence_other++;
        }
        return;
    }
    m->root_tex_mask |= 1u << packet->texture_count;
    packet->textures[packet->texture_count].slot_plus1 = (u16)(slot + 1u);
    packet->textures[packet->texture_count].name = (u16)entry->name;
    packet->textures[packet->texture_count].key_generation =
        entry->key_generation;
    packet->texture_count++;
}

/* The shade of one epoch (ndsRendererNativeShadeProductionActions with the
 * hardware light and packet mode 0): the tint route, the DIF_AMB word and
 * its shade site, the first lit epoch's light (the head carries the vector
 * command), and the source vertex loads its actions account. */
static void
ndsFtrLeanMatShade(NDSFtrLeanMat *m, const NDSNativeEpoch *epoch,
                   u32 epoch_policy, const NDSRendererStats *stats,
                   const NDSRendererTraversalState *state)
{
    const NDSNativeDirectPolicy *policy =
        &sNdsNativeFighterDirectPolicies[
            epoch_policy & NDS_NATIVE_DIRECT_POLICY_FAMILY_MASK];
    u32 use_material =
        policy->vertex_flags & NDS_RENDERER_VERTEX_CONTEXT_USE_MATERIAL;
    u32 material_color = (use_material != 0u) ? stats->prim_color : 0u;
    u32 k;

    sNdsEpochTintTexture = 0u;
    if (epoch->action_count == 0u)
    {
        return;
    }
    if (((stats->geometry_mode & NDS_RENDERER_GEOM_LIGHTING) != 0u) &&
        ((stats->light_dir_mask & NDS_RENDERER_LIGHT_DIR_1_MASK) != 0u))
    {
        NDSFighterPacket *packet = m->packet;
        u32 shade;
        u32 tinted;
        u32 i;

        m->root_lit = 1u;
        if (m->light_written == FALSE)
        {
            /* The light vector's table entry; the vector
             * command itself sits in the head, under the identity. */
            packet->light_root = (u8)m->root;
            packet->light_valid = 1u;
            if (m->pk.fault == 0u)
            {
                m->pk.words[packet->light_index] = ndsFighterPacketLightWord(
                    stats->light_dir_x, stats->light_dir_y,
                    stats->light_dir_z);
            }
            m->light_written = TRUE;
        }
        shade = ndsRendererResolveEpochShade(
            stats->light_color_1, stats->light_color_2, material_color,
            use_material, state->color_modulate, policy->textured);
        tinted = (sNdsEpochTintTexture != 0u) ? 1u : 0u;
        if ((tinted == 0u) && (use_material != 0u) &&
            (policy->textured == 0u) &&
            (((material_color >> 8) & 0x00ffffffu) != 0x00ffffffu))
        {
            /* The colour's first sight: its tile is made here, and what it
             * binds is forgotten again. (Left for the frame's end, as a live
             * walk must leave it, the tile came a frame late: this list drew the
             * fold and was built a second time, 430-680K ticks, whenever a
             * fighter came onto the stage.) */
            if (sNdsFighterTintQueueCount != 0u)
            {
                ndsRendererHardwareServiceFighterTintTiles();
                ndsRendererHardwareForgetEngine();
                shade = ndsRendererResolveEpochShade(
                    stats->light_color_1, stats->light_color_2, material_color,
                    use_material, state->color_modulate, policy->textured);
                tinted = (sNdsEpochTintTexture != 0u) ? 1u : 0u;
            }
            /* No tile still (a full table, no room, a held frame): the fold is
             * drawn; the set generation moves when one is created. */
            m->tint_pending += tinted ^ 1u;
        }
        i = ndsFtrLeanPack(&m->pk, REG2ID(GFX_DIFFUSE_AMBIENT), 1u);
        if (m->pk.fault == 0u)
        {
            NDSFighterPacketShadeSite *site;
            u32 site_use = (tinted != 0u) ? 0u : use_material;

            m->pk.words[i] = shade;
            if (packet->site_count >= NDS_FIGHTER_PACKET_SITE_MAX)
            {
                m->pk.fault = 1u;
                return;
            }
            site = &packet->sites[packet->site_count++];
            site->index = (u16)i;
            site->root = (u8)m->root;
            site->use_material = (site_use != 0u) ? 1u : 0u;
            site->prim_from_root =
                ((site_use != 0u) && (m->prim_overridden == 0u)) ? 1u : 0u;
            /* Lean lists carry a tinted site's colour in its tile bind, which
             * ndsFtrLeanPatchTintTiles re-points: the site re-derives as the
             * no-material raw light it is (prim-independent), like any other
             * site. Slice 6: reserved[0] names it tinted, as the recorder's
             * site does, so ApplyTint fails closed where the old path's
             * replay does (any root's prim moved) and the lean patch mirrors
             * the re-record that follows (see ndsFtrLeanPacketPatch). */
            site->reserved[0] = (tinted != 0u) ? 1u : 0u;
            site->reserved[1] = 0u;
            site->reserved[2] = 0u;
            site->light_color_1 = stats->light_color_1;
            site->light_color_2 = stats->light_color_2;
            site->material_color = (tinted != 0u) ? 0u : material_color;
        }
    }
    for (k = 0u; k < (u32)epoch->action_count; k++)
    {
        const NDSNativeVertexAction *action =
            &sNdsNativeFighterActiveTables->vertex_actions[
                (u32)epoch->first_action + k];

        if (action->kind == NDS_NATIVE_VERTEX_BLOCK)
        {
            m->vertex_loads += action->count;
        }
    }
}

/* A run's corners in either emitter's packet twin (the cross run's RESTOREs
 * included): per corner the shade word (NORMAL, or COLOR for an unlit run),
 * the texture coordinate (ordinary UV from the run's prepared scale / origin /
 * offset -- ndsRendererNativeRebuildProductionRunUv's arithmetic; every
 * corner's dense vertex is in its run's unique list, host-proved over every
 * table set, so the prepared storage the emitter reads holds exactly this --
 * or a texgen site the per-draw patch fills) and the packed VTX16 position.
 * ndsFtrLeanPack's packing, with the packer held in locals and one
 * capacity check per corner. */
#define NDS_FTR_LEAN_OP(opcode, params)                                     \
    do                                                                     \
    {                                                                      \
        if (slot >= 4u)                                                    \
        {                                                                  \
            if ((hv != 0u) && (lp == 0u))                                  \
            {                                                              \
                w[n++] = 0u;                                               \
            }                                                              \
            cw = n++;                                                      \
            w[cw] = 0u;                                                    \
            slot = 0u;                                                     \
            hv = 1u;                                                       \
        }                                                                  \
        w[cw] |= (u32)(opcode) << (slot * 8u);                             \
        slot++;                                                            \
        lp = (params);                                                     \
    } while (0)

static void ndsFtrLeanMatCorners(NDSFtrLeanMat *m, const u16 *refs, u32 count,
                                 u32 cross, u32 palette_slot, u32 run_unlit,
                                 u32 textured,
                                 const NDSRendererTraversalState *state)
{
    NDSFtrLeanPacker *pk = &m->pk;
    NDSFighterPacket *packet = m->packet;
    const NDSNativeFighterRuntimeTables *tables = sNdsNativeFighterActiveTables;
    const NDSNativeDenseVertex *dense = tables->dense_vertices;
    const NDSNativePreparedDenseVertex *prepared = tables->prepared_dense;
    const u32 *normals = sNdsNativeFighterActiveDenseNormals;
    u32 *w = pk->words;
    u32 n = pk->count;
    u32 cap = pk->capacity;
    u32 cw = pk->cmd_word;
    u32 slot = pk->cmd_slot;
    u32 lp = pk->last_params;
    u32 hv = pk->header_valid;
    u32 shade_op = (run_unlit != FALSE) ? FIFO_COLOR : FIFO_NORMAL;
    u32 texgen = (m->texgen_group != NDS_FIGHTER_PACKET_TEXGEN_GROUP_NONE) ?
        TRUE : FALSE;
    s32 scale_s = (s32)state->texture_prepare_scale_s;
    s32 scale_t = (s32)state->texture_prepare_scale_t;
    s32 base_s = state->texture_prepare_offset -
        ((s32)state->texture_prepare_origin_s << 2);
    s32 base_t = state->texture_prepare_offset -
        ((s32)state->texture_prepare_origin_t << 2);
    u32 active = palette_slot;

    if (pk->fault != 0u)
    {
        return;
    }
    while (count-- != 0u)
    {
        u32 ref = *refs++;
        u32 d = (cross != FALSE) ? (ref & NDS_NATIVE_DENSE_ID_MASK) : ref;

        /* A corner writes at most two headers, a dummy and six params. */
        if (n + 12u > cap)
        {
            pk->fault = 1u;
            return;
        }
        if (cross != FALSE)
        {
            u32 corner_slot = ref >> NDS_NATIVE_PACKED_CORNER_MATRIX_SHIFT;

            if (corner_slot == NDS_NATIVE_GX_MATRIX_CURRENT)
            {
                corner_slot = palette_slot;
            }
            if (corner_slot != active)
            {
                NDS_FTR_LEAN_OP(REG2ID(MATRIX_RESTORE), 1u);
                w[n++] = corner_slot;
                active = corner_slot;
            }
        }
        NDS_FTR_LEAN_OP(shade_op, 1u);
        w[n++] = normals[d];
        /* Under GX texgen the engine forms the coordinate from the NORMAL;
         * a TEXCOORD here would replace it (RecordTexCoord). */
        if ((textured != 0u) && (m->hw_texgen == 0u))
        {
            NDS_FTR_LEAN_OP(FIFO_TEX_COORD, 1u);
            if (texgen == FALSE)
            {
                /* A LEAN_TRIM image has no dense_vertices: its source s/t
                 * ride in PreparedDense, which nothing else writes in a
                 * lean build. */
                const s32 vs = (dense != NULL) ? (s32)dense[d].s :
                    (s32)prepared[d].s;
                const s32 vt = (dense != NULL) ? (s32)dense[d].t :
                    (s32)prepared[d].t;
                s16 s = (s16)(((vs * scale_s) >> 17) + base_s);
                s16 t = (s16)(((vt * scale_t) >> 17) + base_t);

                w[n] = (u32)(u16)s | ((u32)(u16)t << 16);
            }
            else
            {
                if ((packet->texgen_site_count >=
                     NDS_FIGHTER_PACKET_TEXGEN_SITE_MAX) ||
                    (n > 0xffffu) || (d > 0xffffu))
                {
                    pk->fault = 1u;
                    return;
                }
                w[n] = 0u;
                if (packet->texgen_site_count == ndsFtrLeanTexgenSiteRoom(packet))
                {
                    packet->root_rec_count = 0u;    /* the records go */
                }
                packet->texgen_sites[packet->texgen_site_count].index = (u16)n;
                packet->texgen_sites[packet->texgen_site_count].dense_id =
                    (u16)d;
                packet->texgen_groups[m->texgen_group].site_count++;
                packet->texgen_site_count++;
            }
            n++;
        }
        if (m->vtx10 != 0u)
        {
            /* The VTX_16 words are whole source units at 4.12 (unit << 4);
             * VTX_10 at 4.6 holds the unit itself, 4x the VTX_16 value, or
             * at half scale the unit halved (rounded up), 2x. */
            const u32 xy = prepared[d].gx_xy;
            const u32 zw = prepared[d].gx_z;
            s32 x = (s32)(s16)xy >> 4;
            s32 y = (s32)(s16)(xy >> 16) >> 4;
            s32 z = (s32)(s16)zw >> 4;

            if (((xy & 0x000f000fu) | (zw & 0xfu)) != 0u)
            {
                m->vtx10_fail |= NDS_FTR_LEAN_VTX_FAIL_BITS;
            }
            if (m->vtx10 == 2u)
            {
                x = (x + 1) >> 1;
                y = (y + 1) >> 1;
                z = (z + 1) >> 1;
            }
            if (((u32)(x + 512) >= 1024u) || ((u32)(y + 512) >= 1024u) ||
                ((u32)(z + 512) >= 1024u))
            {
                m->vtx10_fail |= NDS_FTR_LEAN_VTX_FAIL_RANGE;
            }
            NDS_FTR_LEAN_OP(FIFO_VERTEX10, 1u);
            w[n++] = ((u32)x & 0x3ffu) | (((u32)y & 0x3ffu) << 10) |
                (((u32)z & 0x3ffu) << 20);
        }
        else
        {
            NDS_FTR_LEAN_OP(FIFO_VERTEX16, 2u);
            w[n++] = prepared[d].gx_xy;
            w[n++] = prepared[d].gx_z;
        }
    }
    if ((cross != FALSE) && (active != palette_slot))
    {
        if (n + 4u > cap)
        {
            pk->fault = 1u;
            return;
        }
        NDS_FTR_LEAN_OP(REG2ID(MATRIX_RESTORE), 1u);
        w[n++] = palette_slot;
    }
    pk->count = n;
    pk->cmd_word = cw;
    pk->cmd_slot = slot;
    pk->last_params = lp;
    pk->header_valid = hv;
}

/* 2026-10-12: THE WALK'S TEXTURE BINDS THROUGH A MEMO. Each textured run of
 * a list binds through the full resolver (tile sync, TMEM record search, the
 * ~30-field cache key, its hash, the lookup): a third of a P4
 * materialization (phase-tick lab, 1,200 frames: Banjo 294K ticks a walk,
 * Crash 189K, Meta Knight 126K), and nearly all of it re-resolves a texture
 * the walk or the slot's last walk already bound -- a texture is re-set at
 * every epoch that uses it, and a re-materialized key binds the same runs
 * again. A row answers a bind from a hash of the content's tables, the live
 * inputs the owner memo keys (texel and TLUT images, load size, prim/env
 * without alpha, both othermode words, the combine, the geometry mode), the
 * render tile's words and the TMEM load it samples -- not the run or the
 * battle slot: the resolver reads neither, and keyed by them Banjo's 161
 * runs a walk across four slots missed 46% of 256 rows -- and replays the
 * resolver's cache-hit tail exactly as the owner memo does
 * (tile sync, LRU stamp, name and parameter binds, active entry, pinned hit,
 * stats fields). The entry is revalidated by readiness, name and key
 * generation; anything else takes the full resolver and refills. Rows come
 * from a battle's general heap once per heap generation (5 KB), before the
 * list pool sizes; elsewhere there is no memo. Lab: gNdsFtrLeanTexMemoVerify
 * runs the full resolver on every hit and counts disagreements. */
#define NDS_FTR_LEAN_TEXMEMO_ROWS 256u
typedef struct NDSFtrLeanTexMemo
{
    u32 key;                    /* 0 = empty */
    u32 entry_generation;
    u16 slot_plus1;
    u16 name;
    u16 width;
    u16 height;
    u32 format;
} NDSFtrLeanTexMemo;
static NDSFtrLeanTexMemo *sNdsFtrLeanTexMemo;
static u32 sNdsFtrLeanTexMemoGen;   /* gNdsTaskmanHeapGeneration + 1 tried */
extern volatile u32 gNdsSceneManagerCurrIsBattle;
#if NDS_FTR_LEAN_LAB
volatile u32 gNdsFtrLeanTexMemoHits;
volatile u32 gNdsFtrLeanTexMemoFills;
volatile u32 gNdsFtrLeanTexMemoMisses;
volatile u32 gNdsFtrLeanTexMemoVerify __attribute__((used, section(".data"))) =
    0u;
volatile u32 gNdsFtrLeanTexMemoVerifyRuns;
volatile u32 gNdsFtrLeanTexMemoVerifyFail;
/* Lab: the hit path's parts (key, tile sync, binds) and the misses' full
 * resolves, in ticks. */
volatile u32 gNdsFtrLeanTexMemoKeyTicks;
volatile u32 gNdsFtrLeanTexMemoSyncTicks;
volatile u32 gNdsFtrLeanTexMemoBindTicks;
volatile u32 gNdsFtrLeanTexMemoMissTicks;
#endif

static NDSFtrLeanTexMemo *ndsFtrLeanTexMemoTable(void)
{
    if (sNdsFtrLeanTexMemoGen != gNdsTaskmanHeapGeneration + 1u)
    {
        const u32 bytes =
            NDS_FTR_LEAN_TEXMEMO_ROWS * (u32)sizeof(NDSFtrLeanTexMemo);
        const u32 free_bytes = ((uintptr_t)gSYTaskmanGeneralHeap.end >
                                (uintptr_t)gSYTaskmanGeneralHeap.ptr) ?
            (u32)((uintptr_t)gSYTaskmanGeneralHeap.end -
                  (uintptr_t)gSYTaskmanGeneralHeap.ptr) : 0u;

        sNdsFtrLeanTexMemoGen = gNdsTaskmanHeapGeneration + 1u;
        sNdsFtrLeanTexMemo = NULL;
        if ((gNdsSceneManagerCurrIsBattle != 0u) &&
            (free_bytes > bytes + NDS_FTR_LEAN_SPARE_KEEP_FREE))
        {
            sNdsFtrLeanTexMemo = syTaskmanMalloc(bytes, 32u);
            if (sNdsFtrLeanTexMemo != NULL)
            {
                memset(sNdsFtrLeanTexMemo, 0, bytes);
            }
        }
    }
    return sNdsFtrLeanTexMemo;
}

static u32 ndsFtrLeanTexMemoKey(const NDSRendererStats *stats)
{
    const u32 tile_index =
        ((stats->texture_state_flags & NDS_RENDERER_TEXTURE_STATE_SEEN) !=
         0u) ? (stats->texture_tile & 0x7u) : NDS_RENDERER_RENDER_TILE;
    const NDSRendererTileState *tile = &stats->texture_tiles[tile_index];
    const NDSRendererTextureLoadState *load =
        ndsRendererHardwareFindTextureLoadForTmem(stats, tile->tmem);
    u32 h = 0x811c9dc5u;

#define NDS_FTR_LEAN_TEXMEMO_MIX(value) \
    h = (h ^ (u32)(value)) * 0x01000193u
    NDS_FTR_LEAN_TEXMEMO_MIX((uintptr_t)sNdsNativeFighterActiveTables);
    NDS_FTR_LEAN_TEXMEMO_MIX(tile_index);
    NDS_FTR_LEAN_TEXMEMO_MIX(stats->texture_image);
    NDS_FTR_LEAN_TEXMEMO_MIX(stats->texture_format |
                             (stats->texture_size << 4) |
                             (stats->texture_image_width << 8));
    NDS_FTR_LEAN_TEXMEMO_MIX(stats->texture_tlut_image);
    NDS_FTR_LEAN_TEXMEMO_MIX(stats->texture_load_texels);
    NDS_FTR_LEAN_TEXMEMO_MIX(stats->prim_color & 0xffffff00u);
    NDS_FTR_LEAN_TEXMEMO_MIX(stats->env_color & 0xffffff00u);
    NDS_FTR_LEAN_TEXMEMO_MIX(stats->othermode_h);
    NDS_FTR_LEAN_TEXMEMO_MIX(stats->othermode_l);
    NDS_FTR_LEAN_TEXMEMO_MIX(stats->texture_combine_w0);
    NDS_FTR_LEAN_TEXMEMO_MIX(stats->texture_combine_w1);
    NDS_FTR_LEAN_TEXMEMO_MIX(stats->geometry_mode);
    NDS_FTR_LEAN_TEXMEMO_MIX(stats->texture_state_flags);
    NDS_FTR_LEAN_TEXMEMO_MIX(tile->format | (tile->size << 4) |
                             (tile->palette << 8) | (tile->cms << 12) |
                             (tile->cmt << 14) | (tile->masks << 16) |
                             (tile->maskt << 20) | (tile->shifts << 24) |
                             (tile->shiftt << 28));
    NDS_FTR_LEAN_TEXMEMO_MIX(tile->line | (tile->tmem << 16));
    NDS_FTR_LEAN_TEXMEMO_MIX(tile->uls | (tile->ult << 16));
    NDS_FTR_LEAN_TEXMEMO_MIX(tile->lrs | (tile->lrt << 16));
    NDS_FTR_LEAN_TEXMEMO_MIX(tile->set_seen | (tile->size_seen << 1) |
                             (tile->flags << 2));
    if (load != NULL)
    {
        NDS_FTR_LEAN_TEXMEMO_MIX(load->image);
        NDS_FTR_LEAN_TEXMEMO_MIX(load->image_width |
                                 ((u32)load->load_texels << 16));
        NDS_FTR_LEAN_TEXMEMO_MIX(load->load_uls | ((u32)load->load_ult << 16));
        NDS_FTR_LEAN_TEXMEMO_MIX(load->load_lrs | ((u32)load->load_dxt << 16));
        NDS_FTR_LEAN_TEXMEMO_MIX(load->image_format |
                                 ((u32)load->image_size << 8) |
                                 ((u32)load->load_kind << 16) |
                                 ((u32)load->load_tile << 24));
    }
#undef NDS_FTR_LEAN_TEXMEMO_MIX
    /* The row is the key's low byte, and a multiply carries bits only upward:
     * without this the row saw only each input's low bits, and aligned image
     * addresses put most textures in a few rows (Meta Knight's misses rose
     * 314 -> 463 when the run index left the key). */
    h ^= h >> 16;
    h *= 0x85ebca6bu;
    h ^= h >> 13;
    return (h != 0u) ? h : 1u;
}

static s32 __attribute__((noinline))
ndsFtrLeanBindTexture(NDSRendererStats *stats,
                      const NDSRendererConfig *config,
                      NDSRendererTraversalState *state)
{
    NDSFtrLeanTexMemo *table = ndsFtrLeanTexMemoTable();
    NDSFtrLeanTexMemo *row;
    NDSRendererHardwareTextureCacheEntry *entry;
    u32 key;
#if NDS_FTR_LEAN_LAB
    u32 lab_mark = cpuGetTiming();
#define NDS_FTR_LEAN_TEXMEMO_LAB_PART(counter)                              \
    do                                                                      \
    {                                                                       \
        const u32 lab_now_ = cpuGetTiming();                                \
        (counter) += lab_now_ - lab_mark;                                   \
        lab_mark = lab_now_;                                                \
    } while (0)
#else
#define NDS_FTR_LEAN_TEXMEMO_LAB_PART(counter) ((void)0)
#endif

    if ((table == NULL) || (ndsRendererHardwareUsesTexel01Lerp(stats) != FALSE))
    {
        return ndsRendererHardwareBindTexture(stats, config, state);
    }
    key = ndsFtrLeanTexMemoKey(stats);
    row = &table[key & (NDS_FTR_LEAN_TEXMEMO_ROWS - 1u)];
    NDS_FTR_LEAN_TEXMEMO_LAB_PART(gNdsFtrLeanTexMemoKeyTicks);
    if ((row->key == key) && (row->slot_plus1 != 0u))
    {
        entry = &sNdsRendererHardwareTextureCache[row->slot_plus1 - 1u];
        if ((entry->ready != FALSE) && ((u32)entry->name == row->name) &&
            (entry->key_generation == row->entry_generation))
        {
#if NDS_FTR_LEAN_LAB
            if (gNdsFtrLeanTexMemoVerify != 0u)
            {
                s32 ok = ndsRendererHardwareBindTexture(stats, config, state);

                gNdsFtrLeanTexMemoVerifyRuns++;
                if ((ok == FALSE) ||
                    (sNdsRendererHardwareActiveTextureEntry != entry) ||
                    (sNdsRendererHardwareBoundTextureName != row->name) ||
                    (stats->hardware_texture_format != row->format) ||
                    (stats->hardware_texture_width != row->width) ||
                    (stats->hardware_texture_height != row->height))
                {
                    gNdsFtrLeanTexMemoVerifyFail++;
                }
                return ok;
            }
#endif
            ndsRendererSyncTextureTile(stats);
            NDS_FTR_LEAN_TEXMEMO_LAB_PART(gNdsFtrLeanTexMemoSyncTicks);
            entry->last_used_frame = sNdsRendererHardwareFrameSerial + 1u;
            if (entry->pinned != 0u)
            {
                ndsRendererHardwareBindTextureName(stats, row->name);
                ndsRendererHardwareApplyTextureParams(entry->params);
                sNdsRendererHardwareActiveTextureEntry = entry;
                ndsRendererHardwareRecordBattleStaticTextureHit(entry);
            }
            else if ((sNdsRendererHardwareActiveTextureEntry != entry) ||
                     (sNdsRendererHardwareBoundTextureName != row->name))
            {
                ndsRendererHardwareBindTextureName(stats, row->name);
                ndsRendererHardwareApplyTextureParams(entry->params);
                sNdsRendererHardwareActiveTextureEntry = entry;
            }
            NDS_FTR_LEAN_TEXMEMO_LAB_PART(gNdsFtrLeanTexMemoBindTicks);
            stats->hardware_texture_ready_count++;
            stats->hardware_texture_format = row->format;
            stats->hardware_texture_width = row->width;
            stats->hardware_texture_height = row->height;
            NDS_FTR_LEAN_CTR(gNdsFtrLeanTexMemoHits++);
            return TRUE;
        }
        row->key = 0u;
    }
    NDS_FTR_LEAN_CTR(gNdsFtrLeanTexMemoMisses++);
    if (ndsRendererHardwareBindTexture(stats, config, state) == FALSE)
    {
        return FALSE;
    }
    NDS_FTR_LEAN_TEXMEMO_LAB_PART(gNdsFtrLeanTexMemoMissTicks);
    entry = sNdsRendererHardwareActiveTextureEntry;
    if ((entry != NULL) && (entry->ready != FALSE) && (entry->name > 0) &&
        ((u32)entry->name == sNdsRendererHardwareBoundTextureName) &&
        ((u32)entry->name <= 0xffffu) &&
        (stats->hardware_texture_width <= 0xffffu) &&
        (stats->hardware_texture_height <= 0xffffu))
    {
        const u32 slot = (u32)(entry - sNdsRendererHardwareTextureCache);

        if (slot < NDS_RENDERER_HW_TEXTURE_CACHE_COUNT)
        {
            row->key = key;
            row->entry_generation = entry->key_generation;
            row->slot_plus1 = (u16)(slot + 1u);
            row->name = (u16)entry->name;
            row->width = (u16)stats->hardware_texture_width;
            row->height = (u16)stats->hardware_texture_height;
            row->format = stats->hardware_texture_format;
            NDS_FTR_LEAN_CTR(gNdsFtrLeanTexMemoFills++);
        }
    }
    return TRUE;
}

#undef NDS_FTR_LEAN_TEXMEMO_LAB_PART

/* One run: SubmitProductionRun -> PrepareProductionRunCore (packet mode 0) ->
 * the prepare hook -> the emitter's packet twin -> the run's accounting.
 * Returns 0 or the decline reason where production would reject the run. */
static u32 __attribute__((noinline))
ndsFtrLeanMatRun(NDSFtrLeanMat *m, u32 run_index, u32 epoch_policy,
                 u32 palette_slot, const NDSRendererConfig *config,
                 NDSRendererStats *stats, NDSRendererTraversalState *state)
{
    const NDSNativeFighterRuntimeTables *tables = sNdsNativeFighterActiveTables;
    const NDSNativeDirectPolicy *policy;
    const NDSNativeRun *run;
    NDSFtrLeanPacker *pk = &m->pk;
    NDSFighterPacket *packet = m->packet;
    u32 family = epoch_policy & NDS_NATIVE_DIRECT_POLICY_FAMILY_MASK;
    u32 expected_geometry_cull =
        ((epoch_policy & NDS_NATIVE_DIRECT_POLICY_CULL_NONE) != 0u) ?
            0u : NDS_RENDERER_GEOM_CULL_BACK;
    u32 expected_poly_cull =
        ((epoch_policy & NDS_NATIVE_DIRECT_POLICY_CULL_NONE) != 0u) ?
            POLY_CULL_NONE : POLY_CULL_BACK;
    u32 geometry_cull;
    u32 run_unlit;
    u32 run_poly_alpha;
    u32 run_poly_light = 0u;
    u32 use_texture;
    u32 tint;
    u32 submit_class;
    u32 textured;
    u32 triangles;
    NDSFighterPacketTexgenGroup *hw_group;

    if ((run_index >= tables->run_count) ||
        (family >= (sizeof(sNdsNativeFighterDirectPolicies) /
                    sizeof(sNdsNativeFighterDirectPolicies[0]))))
    {
        return nNDSFtrLeanDeclinePolicy;
    }
    run = &tables->runs[run_index];
    triangles = run->triangle_count;
    if (triangles == 0u)
    {
        return nNDSFtrLeanDeclinePolicy;
    }
    submit_class = ndsRendererNativeRunSubmitClass(run);
    run_unlit = ndsRendererNativeRunUsesVertexColor(run);
    run_poly_alpha = (run_unlit != FALSE) ?
        ndsRendererNativeRunPolyAlpha(run) : 31u;
    if (run_unlit == FALSE)
    {
        run_poly_light = POLY_FORMAT_LIGHT0;
    }
    policy = &sNdsNativeFighterDirectPolicies[family];
    geometry_cull = stats->geometry_mode &
        (NDS_RENDERER_GEOM_CULL_FRONT | NDS_RENDERER_GEOM_CULL_BACK);
    if (((stats->geometry_mode & NDS_RENDERER_GEOM_ZBUFFER) == 0u) ||
        ((run_unlit == FALSE) &&
         ((stats->geometry_mode & NDS_RENDERER_GEOM_LIGHTING) == 0u)) ||
        ((run_unlit != FALSE) &&
         ((stats->geometry_mode & NDS_RENDERER_GEOM_LIGHTING) != 0u)) ||
#if NDS_LINK
        /* G_TEXTURE_GEN_LINEAR only selects the texgen mapping (the polygon
         * team's Link, Captain and Ness parts); without G_TEXTURE_GEN the RSP
         * ignores it. */
        ((stats->geometry_mode & NDS_RENDERER_GEOM_FOG) != 0u) ||
        ((((stats->geometry_mode & NDS_RENDERER_GEOM_TEXTURE_GEN) != 0u) &&
          ((policy->textured == 0u) || (state->modelview_valid == 0u)))) ||
#else
        ((stats->geometry_mode &
          (NDS_RENDERER_GEOM_FOG |
           NDS_RENDERER_GEOM_TEXTURE_GEN_LINEAR)) != 0u) ||
        ((stats->geometry_mode & NDS_RENDERER_GEOM_TEXTURE_GEN) != 0u) ||
#endif
        (geometry_cull != expected_geometry_cull) ||
        ((((stats->othermode_l & NDS_RENDERER_ALPHA_COMPARE_MASK) != 0u) &&
          ((stats->othermode_l & NDS_RENDERER_ALPHA_COMPARE_MASK) !=
           NDS_RENDERER_ALPHA_COMPARE_THRESHOLD))) ||
        ((stats->othermode_l & NDS_RENDERER_ZMODE_MASK) ==
         NDS_RENDERER_ZMODE_DEC) ||
        ((stats->othermode_l & NDS_RENDERER_ZSOURCE_MASK) != 0u) ||
        (stats->texture_combine_w0 != policy->combine_w0) ||
        (stats->texture_combine_w1 != policy->combine_w1) ||
        ((family != NDS_NATIVE_DIRECT_POLICY_LIT_ONLY) &&
         (family != NDS_NATIVE_DIRECT_POLICY_TEXTURED_PASS2) &&
         (family != NDS_NATIVE_DIRECT_POLICY_LIT_PASS2) &&
         (stats->env_color != 0xffffffffu)) ||
        (state->matrix_valid == 0u) ||
        (state->matrix_generation == 0u))
    {
        return nNDSFtrLeanDeclinePolicy;
    }
    /* Slice 6: a G_AC_THRESHOLD run is exact in a list only at DS reference 0
     * (blend alpha below 16; the old path's glAlphaFunc(alpha >> 4)). The DS
     * never draws an alpha-0 fragment, so that test decides no pixel (melonDS:
     * `alpha <= RenderAlphaRef`, 0 with the test off), and the frame-global
     * alpha register -- which no FIFO list carries -- is left as the old
     * path's draw leaves it after its next batch: disabled (the lean submit
     * disables it too). Captain HIGH's cutout compares against
     * G_SETBLENDCOLOR (0,0,0,0). */
    if (((stats->othermode_l & NDS_RENDERER_ALPHA_COMPARE_MASK) ==
         NDS_RENDERER_ALPHA_COMPARE_THRESHOLD) &&
        ((stats->blend_color & 0xf0u) != 0u))
    {
        return nNDSFtrLeanDeclineAlphaTest;
    }
    state->texture_prepare_source_zbuffered = TRUE;
    state->texture_prepare_decal_depth = FALSE;
    state->texture_prepare_prim_depth = FALSE;
    state->texture_prepare_material_color =
        ((policy->vertex_flags &
          NDS_RENDERER_VERTEX_CONTEXT_USE_MATERIAL) != 0u) ?
            stats->prim_color : 0u;
    state->texture_prepare_vertex_flags = policy->vertex_flags;
    if (state->texture_prepare_valid == 0u)
    {
        u32 texture_name = 0u;
        u32 texture_scale_s = 0u;
        u32 texture_scale_t = 0u;
        u32 texture_origin_s = 0u;
        u32 texture_origin_t = 0u;
        s32 texture_offset = 0;

        use_texture = FALSE;
        if (policy->textured != 0u)
        {
            u32 render_tile_index =
                ((stats->texture_state_flags &
                  NDS_RENDERER_TEXTURE_STATE_SEEN) != 0u) ?
                    (stats->texture_tile & 0x7u) :
                    NDS_RENDERER_RENDER_TILE;
            const NDSRendererTileState *render_tile =
                &stats->texture_tiles[render_tile_index];
            u32 implicit_texture_on = FALSE;
            u32 required_texture_mask =
                NDS_RENDERER_TEXTURE_SETTIMG |
                NDS_RENDERER_TEXTURE_SETTILE |
                NDS_RENDERER_TEXTURE_SETTILESIZE;

            if ((stats->texture_state_flags &
                 NDS_RENDERER_TEXTURE_STATE_ON) == 0u)
            {
                implicit_texture_on =
                    (((stats->texture_mask & required_texture_mask) ==
                      required_texture_mask) &&
                     ((stats->texture_mask &
                       (NDS_RENDERER_TEXTURE_LOADBLOCK |
                        NDS_RENDERER_TEXTURE_LOADTILE)) != 0u) &&
                     (stats->texture_image != 0u) &&
                     (stats->texture_load_texels != 0u) &&
                     (render_tile->set_seen != 0u) &&
                     (render_tile->size_seen != 0u) &&
                     (render_tile->line != 0u) &&
                     (render_tile->width != 0u) &&
                     (render_tile->height != 0u)) ? TRUE : FALSE;
            }
            /* The production bind path itself (resolve, convert on a miss,
             * bind, texture parameters), so the words read back below are
             * the ones a record of this run would read; a repeat answers
             * from the memo with the same binds. */
            NDS_FTR_LEAN_MAT_PART(m, 4u);
            use_texture = ndsFtrLeanBindTexture(stats, config, state);
            NDS_FTR_LEAN_MAT_PART(m, 6u);
            if (use_texture == FALSE)
            {
                return nNDSFtrLeanDeclineTexture;
            }
            texture_name = sNdsRendererHardwareBoundTextureName;
            texture_scale_s = stats->texture_scale_s;
            texture_scale_t = stats->texture_scale_t;
            if (implicit_texture_on != FALSE)
            {
                if ((stats->texture_state_flags &
                     NDS_RENDERER_TEXTURE_STATE_SCALE_S) == 0u)
                {
                    texture_scale_s = NDS_RENDERER_HW_IMPLICIT_TEXTURE_SCALE;
                }
                if ((stats->texture_state_flags &
                     NDS_RENDERER_TEXTURE_STATE_SCALE_T) == 0u)
                {
                    texture_scale_t = NDS_RENDERER_HW_IMPLICIT_TEXTURE_SCALE;
                }
            }
            texture_origin_s = render_tile->uls;
            texture_origin_t = render_tile->ult;
            texture_offset =
                ((stats->othermode_h & NDS_RENDERER_TEXTFILT_MASK) !=
                 NDS_RENDERER_TF_POINT) ?
                    NDS_RENDERER_TEXCOORD_FILTER_OFFSET : 0;
        }
        state->texture_prepare_valid = TRUE;
        state->texture_prepare_enabled = use_texture;
        state->texture_prepare_name = texture_name;
        state->texture_prepare_alpha_constant = TRUE;
        state->texture_prepare_poly_alpha = run_poly_alpha;
        state->texture_prepare_poly_fmt =
            expected_poly_cull | POLY_ALPHA(run_poly_alpha) | run_poly_light |
            POLY_ID(stats->texture_combine_count &
                    NDS_RENDERER_POLY_ID_MASK);
        state->texture_prepare_scale_s = texture_scale_s;
        state->texture_prepare_scale_t = texture_scale_t;
        state->texture_prepare_origin_s = texture_origin_s;
        state->texture_prepare_origin_t = texture_origin_t;
        state->texture_prepare_offset = texture_offset;
        m->prepare_begin++;
    }
    else
    {
        use_texture = state->texture_prepare_enabled;
        if ((use_texture != FALSE) != (policy->textured != 0u))
        {
            return nNDSFtrLeanDeclinePolicy;
        }
        state->texture_prepare_poly_alpha = run_poly_alpha;
        state->texture_prepare_poly_fmt =
            (state->texture_prepare_poly_fmt &
             ~((u32)POLY_CULL_NONE | (u32)POLY_ALPHA(31u) |
               (u32)POLY_FORMAT_LIGHT0)) |
            expected_poly_cull | POLY_ALPHA(run_poly_alpha) | run_poly_light;
        m->prepare_reuse++;
    }
    if (m->look != 0u)
    {
        return ndsFtrLeanLookRun(use_texture);
    }
    tint = (policy->textured == 0u) ? sNdsEpochTintTexture : 0u;
    NDS_FTR_LEAN_MAT_PART(m, 4u);
    if (tint != 0u)
    {
        ndsRendererBindTintTile(stats, tint);
    }
    /* The run's prepare: texture matrix, bind, POLYGON_ATTR, BEGIN. */
    if (m->hw_texgen != 0u)
    {
        /* The previous run's GX texgen
         * matrix stops here; the mode-1 binds everywhere else expect the
         * identity. */
        ndsFtrLeanPack1(pk, REG2ID(MATRIX_CONTROL), (u32)GL_TEXTURE);
        (void)ndsFtrLeanPack(pk, REG2ID(MATRIX_IDENTITY), 0u);
        ndsFtrLeanPack1(pk, REG2ID(MATRIX_CONTROL), (u32)GL_MODELVIEW);
        m->hw_texgen = 0u;
    }
    m->texgen_group = NDS_FIGHTER_PACKET_TEXGEN_GROUP_NONE;
    hw_group = NULL;
    if (((use_texture != FALSE) || (tint != 0u)) &&
        ((stats->geometry_mode & NDS_RENDERER_GEOM_TEXTURE_GEN) != 0u))
    {
        NDSFighterPacketTexgenGroup *group;

        if (((u32)packet->texgen_group_count >=
             NDS_FIGHTER_PACKET_TEXGEN_GROUP_MAX) ||
            (m->root >= NDS_FIGHTER_PACKET_ROOT_MAX))
        {
            pk->fault = 1u;
            return nNDSFtrLeanDeclineCapacity;
        }
        group = &packet->texgen_groups[packet->texgen_group_count];
        group->scale_s = state->texture_prepare_scale_s;
        group->scale_t = state->texture_prepare_scale_t;
        group->origin_s = state->texture_prepare_origin_s;
        group->origin_t = state->texture_prepare_origin_t;
        group->offset = state->texture_prepare_offset;
        group->first_site = packet->texgen_site_count;
        group->site_count = 0u;
        group->root = (u8)m->root;
        group->reserved[0] = (u8)(((stats->geometry_mode &
            NDS_RENDERER_GEOM_TEXTURE_GEN_LINEAR) != 0u) ? 1u : 0u);
        group->reserved[1] = 0u;
        group->reserved[2] = 0u;
        m->texgen_group = packet->texgen_group_count;
        packet->texgen_group_count++;
        /* 2026-10-05: the recorder's GX texgen (gNdsFighterPacketHwTexgen)
         * for the 1P owners, whose spherical texgen covers the whole model
         * (a Polygon's CPU sites outgrew the list): a lit, textured,
         * spherical run takes TEXIMAGE_PARAM texgen mode 2 and a texture
         * matrix the per-draw patch fills (ndsFighterPacketPatchTexgen's
         * reserved[1] branch), and its corners carry no TEXCOORD. */
        if ((m->hw_texgen_ok != 0u) && (use_texture != FALSE) &&
            (tint == 0u) && (run_poly_light != 0u) &&
            (group->reserved[0] == 0u) && (gNdsFighterPacketHwTexgen != 0u))
        {
            hw_group = group;
        }
    }
    if ((use_texture != FALSE) || (tint != 0u))
    {
        /* The words libnds holds for the
         * bind just made (the prepare's or the tint tile's). */
        int palette_format = -1;
        u32 tex_index = ndsFtrLeanPack(pk, REG2ID(GFX_TEX_FORMAT), 1u);
        u32 pal_index = NDS_FIGHTER_PACKET_INDEX_NONE;

        if (pk->fault == 0u)
        {
            pk->words[tex_index] = (u32)glGetTexParameter();
            if (hw_group != NULL)
            {
                pk->words[tex_index] =
                    (pk->words[tex_index] & ~((u32)3u << 30)) |
                    ((u32)2u << 30);
            }
        }
        glGetColorTableParameterEXT(
            GL_TEXTURE_2D, GL_COLOR_TABLE_FORMAT_EXT, &palette_format);
        if (palette_format >= 0)
        {
            pal_index = ndsFtrLeanPack(pk, REG2ID(GFX_PAL_FORMAT), 1u);
            if (pk->fault == 0u)
            {
                pk->words[pal_index] = (u32)palette_format;
            }
        }
        if ((tint != 0u) && (pk->fault == 0u))
        {
            if (packet->tint_bind_seen < 0xffu)
            {
                packet->tint_bind_seen++;
            }
            if (((u32)packet->tint_bind_count >=
                 NDS_FIGHTER_PACKET_TINT_BIND_MAX) ||
                (tex_index >= NDS_FIGHTER_PACKET_INDEX_NONE) ||
                (m->root >= NDS_FIGHTER_PACKET_ROOT_MAX))
            {
                packet->tint_bind_overflow = 1u;
            }
            else
            {
                NDSFighterPacketTintBind *bind =
                    &packet->tint_binds[packet->tint_bind_count++];

                bind->tex_index = (u16)tex_index;
                bind->pal_index = (u16)pal_index;
                bind->root = (u8)m->root;
                bind->prim_from_root = (m->prim_overridden == 0u) ? 1u : 0u;
                bind->reserved[0] = 0u;
                bind->reserved[1] = 0u;
                bind->rgb = sNdsEpochTintRgb;
            }
            m->tint_binds++;
        }
        ndsFtrLeanMatNoteTexture(m, tint);
        m->texture_binds++;
        NDS_FTR_LEAN_MAT_PART(m, 7u);
    }
    else
    {
        ndsFtrLeanPack1(pk, REG2ID(GFX_TEX_FORMAT), 0u);
    }
    if (hw_group != NULL)
    {
        /* RecordPrepare's GX texgen tail: the matrix words (zero until the
         * patch), then the source texcoord's constant part. */
        const u32 base = ndsFighterPacketTexgenBaseWord(
            hw_group->scale_s, hw_group->scale_t, hw_group->origin_s,
            hw_group->origin_t, hw_group->offset);
        u32 at;
        u32 k;

        ndsFtrLeanPack1(pk, REG2ID(MATRIX_CONTROL), (u32)GL_TEXTURE);
        at = ndsFtrLeanPack(pk, REG2ID(MATRIX_LOAD4x3), 12u);
        if (pk->fault == 0u)
        {
            for (k = 0u; k < 12u; k++)
            {
                pk->words[at + k] = 0u;
            }
            hw_group->origin_s = at;
            hw_group->reserved[1] = 1u;
        }
        ndsFtrLeanPack1(pk, REG2ID(MATRIX_CONTROL), (u32)GL_MODELVIEW);
        ndsFtrLeanPack1(pk, FIFO_TEX_COORD, base);
        m->hw_texgen = 1u;
    }
    ndsFtrLeanPack1(pk, REG2ID(GFX_POLY_FORMAT),
                    state->texture_prepare_poly_fmt);
    ndsFtrLeanPack1(pk, FIFO_BEGIN, (u32)GL_TRIANGLE);
    if (tint != 0u)
    {
        /* ndsRendererOpenTintBatch: the tile-centre coordinate every vertex
         * of the run keeps, then the prepare is invalidated so the next run
         * re-binds its own texture. */
        ndsFtrLeanPack1(pk, FIFO_TEX_COORD,
                        (u32)TEXTURE_PACK((NDS_FIGHTER_TINT_DIM / 2u) << 4,
                                          (NDS_FIGHTER_TINT_DIM / 2u) << 4));
        NDS_RENDERER_INVALIDATE_TEXTURE_PREPARE(state);
    }
    /* ndsRendererNativeSubmitProductionRun's emit and accounting. */
    textured = state->texture_prepare_enabled;
    NDS_FTR_LEAN_MAT_PART(m, 4u);
    if (submit_class == NDS_NATIVE_RUN_CROSS_MATRIX)
    {
        u32 group = tables->primitive_group_first[run_index];

        if (palette_slot > NDS_NATIVE_GX_MATRIX_SLOT_MAX)
        {
            return nNDSFtrLeanDeclinePolicy;
        }
        ndsFtrLeanMatCorners(
            m, &tables->primitive_vertices[
                tables->primitive_group_first_vertex[group]],
            triangles * 3u, TRUE, palette_slot, run_unlit, textured, state);
        m->cross_triangles += triangles;
        m->cross_reuse += triangles - 1u;
    }
    else if (submit_class == NDS_NATIVE_RUN_RAW_CURRENT)
    {
        u32 g = tables->primitive_group_first[run_index];
        u32 remaining_groups = tables->primitive_group_count[run_index];
        u32 current_type = (u32)GL_TRIANGLE;

        while (remaining_groups-- != 0u)
        {
            u32 gtype = tables->primitive_group_type[g];
            const u16 *vref = &tables->primitive_vertices[
                tables->primitive_group_first_vertex[g]];
            u32 remaining = tables->primitive_group_vertex_count[g];

            g++;
            if ((gtype != current_type) || (gtype != (u32)GL_TRIANGLE))
            {
                ndsFtrLeanPack1(pk, FIFO_BEGIN, gtype);
                current_type = gtype;
            }
            ndsFtrLeanMatCorners(m, vref, remaining, FALSE, palette_slot,
                                 run_unlit, textured, state);
        }
        if (current_type != (u32)GL_TRIANGLE)
        {
            ndsFtrLeanPack1(pk, FIFO_BEGIN, (u32)GL_TRIANGLE);
        }
        m->raw_triangles += triangles;
        m->raw_reuse += triangles - 1u;
    }
    else
    {
        return nNDSFtrLeanDeclinePolicy;
    }
    m->run_count++;
    m->triangle_count += triangles;
    NDS_FTR_LEAN_MAT_PART(m, 5u);
    return (pk->fault != 0u) ? nNDSFtrLeanDeclineCapacity : 0u;
}

/* Which corners failed the last VTX_10 walk (NDS_FTR_LEAN_VTX_FAIL_*). */
static u32 sNdsFtrLeanLastVtxFail;

u32 ndsFtrLeanLastVtxFail(void)
{
    return sNdsFtrLeanLastVtxFail;
}

#define NDS_FTR_LEAN_ENTRY_FLAGS \
    (NDS_FTR_LEAN_ENTRY_WIDE | NDS_FTR_LEAN_ENTRY_VTX16 | \
     NDS_FTR_LEAN_ENTRY_VTX10H | NDS_FTR_LEAN_ENTRY_NOCOPY)

/* TRUE when a vertex of the owner's model is past VTX_10's range at full scale
 * and none is at half. A state that draws one (Yoshi's tongue) would put its
 * list at half scale: every root walked anew, after a walk at full scale that
 * fails -- 950K ticks for the first tongue of a match. All lists of such a
 * model start there instead. */
u32 NDS_FIGHTER_PACKET_COLD_CODE
ndsFtrLeanModelIsWide(u32 owner_slot, u32 use_low_detail)
{
    const NDSNativePreparedDenseVertex *prepared;
    u32 wide = FALSE;
    u32 i;

    if ((ndsRendererNativeSelectFighterRuntimeTables(
             owner_slot, use_low_detail) == FALSE) ||
        ((prepared = sNdsNativeFighterActiveTables->prepared_dense) == NULL))
    {
        return FALSE;
    }
    for (i = 0u; i < sNdsNativeFighterActiveTables->dense_count; i++)
    {
        const s32 axis[3] = {
            (s32)(s16)prepared[i].gx_xy >> 4,
            (s32)(s16)(prepared[i].gx_xy >> 16) >> 4,
            (s32)(s16)prepared[i].gx_z >> 4
        };
        u32 k;

        for (k = 0u; k < 3u; k++)
        {
            if ((u32)(((axis[k] + 1) >> 1) + 512) >= 1024u)
            {
                return FALSE;
            }
            if ((u32)(axis[k] + 512) >= 1024u)
            {
                wide = TRUE;
            }
        }
    }
    return wide;
}

static inline u32 ndsFtrLeanEntryVtx10(u32 entry)
{
    return ((entry & NDS_FTR_LEAN_ENTRY_VTX16) != 0u) ? 0u :
        (((entry & NDS_FTR_LEAN_ENTRY_VTX10H) != 0u) ? 2u : 1u);
}

/* The roots a plan draws and their tables, for the functions below. */
static u32 ndsFtrLeanPlanResolve(u32 battle_slot,
                                 const NDSRendererNativeFighterRoot *inputs,
                                 u32 input_count, u32 owner_slot,
                                 u32 use_low_detail, const void *asset_base,
                                 NDSRendererStats *stats)
{
    return ((battle_slot < NDS_FIGHTER_PACKET_SLOTS) && (inputs != NULL) &&
            (stats != NULL) && (asset_base != NULL) && (input_count != 0u) &&
            (input_count <= NDS_FIGHTER_PACKET_ROOT_MAX) &&
            (input_count <= 32u) &&
            (ndsRendererNativeSelectFighterRuntimeTables(
                 owner_slot, use_low_detail) != FALSE) &&
            (ndsRendererNativePreflightProductionOwner(
                 owner_slot, battle_slot, use_low_detail, asset_base, inputs,
                 input_count, NULL, stats) != FALSE)) ? TRUE : FALSE;
}

u32 ndsFtrLeanPlan(u32 battle_slot, u32 entry,
                   const NDSRendererNativeFighterRoot *inputs, u32 input_count,
                   u32 owner_slot, u32 use_low_detail, const void *asset_base,
                   NDSRendererStats *stats)
{
    u32 missing;

    sNdsFtrLeanPlan.for_slot = battle_slot;
    sNdsFtrLeanPlan.for_entry = entry;
    sNdsFtrLeanPlan.sound = ndsFtrLeanPlanResolve(
        battle_slot, inputs, input_count, owner_slot, use_low_detail,
        asset_base, stats);
    if (sNdsFtrLeanPlan.sound == FALSE)
    {
        return 0u;
    }
    missing = ndsFtrLeanPlanBlocks(battle_slot,
                                   entry & ~NDS_FTR_LEAN_ENTRY_FLAGS,
                                   entry & NDS_FTR_LEAN_ENTRY_WIDE, inputs,
                                   input_count, asset_base,
                                   ndsFtrLeanEntryVtx10(entry));
    return ((entry & NDS_FTR_LEAN_ENTRY_NOCOPY) != 0u) ? 0xffffffffu : missing;
}

/* Make root `root_index` of the plan the one the shared execution walks. */
static void ndsFtrLeanSelectRoot(u32 root_index)
{
    sNdsNativeFighterActiveTables =
        sNdsNativeProductionResolvedTables[root_index];
    sNdsNativeFighterActiveRootLightPreambles =
        sNdsNativeProductionResolvedLightPreambles[root_index];
    sNdsNativeFighterActiveRootLightPreambleCount =
        sNdsNativeProductionResolvedLightPreambleCounts[root_index];
    if (sNdsNativeFighterActiveTables->dense_normals != NULL)
    {
        sNdsNativeFighterActiveDenseNormals =
            (u32 *)sNdsNativeFighterActiveTables->dense_normals;
    }
}

/* A selected and bound root's epochs: their state, materials, shades and runs.
 * 0 or a decline; stops where the list is already lost. */
static u32 NDS_FIGHTER_PACKET_COLD_CODE
ndsFtrLeanMatEpochs(NDSFtrLeanMat *m, const NDSNativeRoot *root,
                    const NDSRendererNativeFighterRoot *input,
                    const u8 *root_asset_base, u32 palette_slot,
                    NDSRendererStats *stats, NDSRendererTraversalState *state)
{
    u32 reason = 0u;
    u32 epoch_offset;

    for (epoch_offset = 0u;
         (epoch_offset < root->epoch_count) && (reason == 0u);
         epoch_offset++)
    {
        u32 epoch_index = root->first_epoch + epoch_offset;
        const NDSNativeEpoch *epoch =
            &sNdsNativeFighterActiveTables->epochs[epoch_index];
        u32 epoch_policy =
            sNdsNativeFighterActiveTables->epoch_direct_policy[epoch_index];
        u32 run_offset;

        if (ndsFtrLeanSpanSetsPrim(epoch->before_state_first,
                                   epoch->before_state_count) != FALSE)
        {
            m->prim_overridden = 1u;
        }
        ndsRendererNativeApplyStateSpanPreflight(
            epoch->before_state_first, epoch->before_state_count,
            epoch->before_sync_count, root_asset_base, stats, state);
        if (epoch->material_slot != NDS_NATIVE_MATERIAL_NONE)
        {
            const NDSRendererNativeMaterial *material =
                &input->materials[epoch->material_slot];

            if ((material->effects &
                 NDS_RENDERER_NATIVE_MATERIAL_PRIM) != 0u)
            {
                m->prim_overridden = 1u;
            }
            ndsRendererNativeApplyMaterialPreflight(material, stats,
                                                    state);
        }
        if (ndsFtrLeanSpanSetsPrim(epoch->after_state_first,
                                   epoch->after_state_count) != FALSE)
        {
            m->prim_overridden = 1u;
        }
        ndsRendererNativeApplyStateSpanPreflight(
            epoch->after_state_first, epoch->after_state_count,
            epoch->after_sync_count, root_asset_base, stats, state);
        if (stats->blocker != NDS_RENDERER_BLOCKER_NONE)
        {
            reason = nNDSFtrLeanDeclineTables;
            break;
        }
        NDS_FTR_LEAN_MAT_PART(m, 2u);
        if (m->look == 0u)
        {
            ndsFtrLeanMatShade(m, epoch, epoch_policy, stats, state);
        }
        NDS_FTR_LEAN_MAT_PART(m, 3u);
        for (run_offset = 0u;
             (run_offset < epoch->run_count) && (reason == 0u);
             run_offset++)
        {
            reason = ndsFtrLeanMatRun(
                m, (u32)epoch->first_run + run_offset, epoch_policy,
                palette_slot, input->config, stats, state);
        }
        if ((m->pk.fault | m->vtx10_fail) != 0u)
        {
            /* 2026-10-12: this walk's list is already lost (an entry
             * outgrown, a corner VTX_10 cannot hold) and the walk's
             * rest would be wasted: stop here (the caller walks again
             * wide or at another corner format, or declines). */
            break;
        }
    }
    return reason;
}

u32 NDS_FIGHTER_PACKET_COLD_CODE
ndsFtrLeanMaterialize(u32 battle_slot, u32 entry, const u32 *key,
                      const NDSRendererNativeFighterRoot *inputs,
                      u32 input_count, u32 owner_slot, const void *asset_base,
                      NDSFtrLeanRows *rows, NDSRendererStats *stats)
{
    NDSFtrLeanSlotState *slot_state;
    NDSFtrLeanEntryState *es;
    NDSFighterPacket *packet;
    NDSRendererTraversalState *state =
        &sNdsNativeFighterOwnerExecution.traversal;
    const NDSNativeFighterRuntimeTables *owner_tables;
    const u8 *palette_slots;
    NDSFtrLeanMat m;
    u32 walked = 0u;
    u32 record;
    u32 root_count;
    u32 root_index;
    u32 reason = 0u;
    u32 i;
    /* Slice 6: NDS_FTR_LEAN_ENTRY_WIDE asks for entry 0 over the whole
     * region (route 1 only); the other entry is given up while it holds. */
    u32 wide = ((entry & NDS_FTR_LEAN_ENTRY_WIDE) != 0u) ? TRUE : FALSE;
    u32 vtx10 = ndsFtrLeanEntryVtx10(entry);
    u32 capacity = (wide != FALSE) ? ndsFtrLeanWideCapacity() :
        ndsFtrLeanWordCapacity();
    u32 no_copy = (((entry & NDS_FTR_LEAN_ENTRY_NOCOPY) != 0u) ||
                   (gNdsFtrLeanRootCopyOff != 0u)) ? TRUE : FALSE;
    /* Slice 6: the fence the old path's key would carry for this record --
     * built before its execute, so before any bind below uploads. */
    u32 record_fence = sNdsRendererHardwareTextureKeyGeneration ^
        (sNdsRendererRuntimeTextureCacheEvictCount << 16);

    sNdsFtrLeanLastVtxFail = 0u;
    if ((sNdsFtrLeanPlan.for_slot != battle_slot) ||
        (sNdsFtrLeanPlan.for_entry != entry))
    {
        return nNDSFtrLeanDeclineInputs;
    }
    entry &= ~NDS_FTR_LEAN_ENTRY_FLAGS;
    if ((battle_slot >= NDS_FIGHTER_PACKET_SLOTS) || (key == NULL) ||
        (ndsFtrLeanEntryUsable(entry) == FALSE) || (inputs == NULL) ||
        (stats == NULL) || (asset_base == NULL) || (input_count == 0u) ||
        (input_count > NDS_FIGHTER_PACKET_ROOT_MAX) ||
        (input_count > 32u) ||
        ((wide != FALSE) && (entry != 0u)))
    {
        return nNDSFtrLeanDeclineInputs;
    }
    if (sNdsFtrLeanPlan.sound == FALSE)
    {
        return nNDSFtrLeanDeclineTables;
    }
    /* ROOT BLOCKS: a plan whose roots are all self-contained records its
     * blocks, and copies those a held list or the block store has. */
    record = ndsFtrLeanPlanStands(inputs, input_count, rows, &reason);
    if (reason != 0u)
    {
        return reason;
    }
    slot_state = &sNdsFtrLeanSlots[battle_slot];
    if (wide != FALSE)
    {
        ndsFtrLeanSpareIdentity(slot_state);
    }
    es = &slot_state->entry[entry];
    es->valid = 0u;
    if (slot_state->active == entry)
    {
        slot_state->active = NDS_FTR_LEAN_ENTRY_NONE;
    }
    /* A wide list's words run through the other entry's half: whichever of
     * the two is written now, the other stops holding a list. */
    if ((wide != FALSE) ||
        ((slot_state->entry[entry ^ 1u].valid & NDS_FTR_LEAN_VALID_WIDE) !=
         0u))
    {
        slot_state->entry[entry ^ 1u].valid = 0u;
        if (slot_state->active == (entry ^ 1u))
        {
            slot_state->active = NDS_FTR_LEAN_ENTRY_NONE;
        }
    }
    /* The texture binds below write GX registers: nothing may still be
     * streaming the previous fighter's list into the FIFO, and no batch of
     * the previous draw is left open. */
    ndsFighterPacketDmaWait();
    ndsRendererHardwareEndBatch();
    root_count = sNdsNativeFighterActiveOwner->root_count;
    palette_slots = sNdsNativeFighterActiveOwner->cross_palette_slots;
    owner_tables = sNdsNativeFighterActiveTables;
    if (entry == 0u)
    {
        /* Entry 0 holds a list from here on: the spare may swap with it. */
        if (slot_state->lower_owned == 0u)
        {
            NDS_FTR_LEAN_CTR(gNdsFtrLean.region_takes++);
        }
        slot_state->lower_owned = 1u;
    }
    packet = ndsFtrLeanEntryPacket(battle_slot, entry);
    memset(packet, 0, offsetof(NDSFighterPacket, roots));
    packet->words = ndsFtrLeanEntryWords(battle_slot, entry);
    packet->word_capacity = capacity;
    packet->root_count = root_count;
    packet->projection_index = NDS_FIGHTER_PACKET_INDEX_NONE;
    packet->light_index = NDS_FIGHTER_PACKET_INDEX_NONE;
    packet->tint_bind_count = 0u;
    packet->tint_bind_overflow = 0u;
    packet->fence_other = 0u;
    packet->tint_bind_seen = 0u;
    /* TryReplay's arming: the packet names the live modulate, and the shade
     * words below are derived at it (the traversal takes it after its init
     * below), exactly as a record of this draw would; the per-frame ApplyTint
     * then evolves them as the replay evolves its packet's. They used to be
     * derived at the traversal's own 0 under the live name, so a fighter
     * recorded inside a colour animation -- the challenger's black, a hurt
     * flash -- drew and replayed in its plain colours. */
    packet->tint_modulate = inputs[0].config->color_modulate;
    packet->tint_prim_hash = 2166136261u;
    packet->root_rec_count = (record != FALSE) ? (u8)root_count : 0u;
    for (i = 0u; i < input_count; i++)
    {
        packet->tint_prim_hash = ndsFighterPacketMix(
            packet->tint_prim_hash, inputs[i].preamble->prim_color);
    }
    memset(&m, 0, sizeof(m));
#if NDS_FTR_LEAN_TIMED
    m.mark = cpuGetTiming();
#endif
    m.packet = packet;
    m.pk.words = packet->words;
    m.pk.capacity = capacity;
    m.pk.cmd_slot = 4u;
    m.texgen_group = NDS_FIGHTER_PACKET_TEXGEN_GROUP_NONE;
    m.vtx10 = vtx10;
    m.hw_texgen_ok = (owner_slot >= NDS_RENDERER_NATIVE_FIGHTER_OWNER_MMARIO) ?
        1u : 0u;
    ndsRendererInitTraversalState(state, NULL, stats, NULL, NULL, 0u);
    state->color_modulate = packet->tint_modulate;
    if (*sNdsNativeFighterActiveDenseNormalsBuilt == 0u)
    {
        ndsRendererBuildDenseNormals();
    }
    /* The head: the execute's light colour, P' once, and the light vector
     * under an identity vector matrix (its word is patched per draw). */
    ndsFtrLeanPack1(&m.pk, REG2ID(GFX_LIGHT_COLOR),
                    (u32)RGB15(31, 31, 31));
    ndsFtrLeanPack1(&m.pk, REG2ID(MATRIX_CONTROL), (u32)GL_PROJECTION);
    i = ndsFtrLeanPack(&m.pk, REG2ID(MATRIX_LOAD4x4), 16u);
    if (m.pk.fault == 0u)
    {
        memset(&m.pk.words[i], 0, 16u * sizeof(u32));
        packet->projection_index = (u16)i;
    }
    ndsFtrLeanPack1(&m.pk, REG2ID(MATRIX_CONTROL), (u32)GL_MODELVIEW);
    (void)ndsFtrLeanPack(&m.pk, REG2ID(MATRIX_IDENTITY), 0u);
    i = ndsFtrLeanPack(&m.pk, REG2ID(GFX_LIGHT_VECTOR), 1u);
    if (m.pk.fault == 0u)
    {
        m.pk.words[i] = 0u;
        packet->light_index = (u16)i;
        m.light_cmd_word = m.pk.cmd_word;
        m.light_cmd_slot = m.pk.cmd_slot - 1u;
    }
    es->donor_mask = 0u;
    for (i = 0u; i < root_count; i++)
    {
        if (sNdsNativeProductionResolvedTables[i] != owner_tables)
        {
            es->donor_mask |= 1u << i;
        }
    }
    NDS_FTR_LEAN_CTR(gNdsFtrLean.root_plans += (record != FALSE) ? 1u : 0u);
    NDS_FTR_LEAN_CTR(gNdsFtrLean.root_donor_plans +=
                         (sNdsFtrLeanPlan.donor_count != 0u) ? 1u : 0u);
    NDS_FTR_LEAN_MAT_PART(&m, 0u);
    for (root_index = 0u; (root_index < root_count) && (reason == 0u);
         root_index++)
    {
        const NDSRendererNativeFighterRoot *input = &inputs[root_index];
        const u8 *root_asset_base = (input->asset_base != NULL) ?
            (const u8 *)input->asset_base : (const u8 *)asset_base;
        const NDSNativeRoot *root =
            sNdsNativeProductionResolvedRoots[root_index];
        NDSFighterPacketRoot *root_entry = &packet->roots[root_index];
        u32 palette_slot = palette_slots[root_index];
        u32 root_key = 0u;
        u32 block_start;
        u32 snap_sites;
        u32 snap_tints;
        u32 snap_tint_seen;
        u32 snap_fence_other;
        u32 snap_combine;
        u32 snap_groups;
        NDSFtrLeanMat snap;

        ndsFtrLeanSelectRoot(root_index);
        if (record != FALSE)
        {
            root_key = sNdsFtrLeanPlan.key[root_index];
            if ((sNdsFtrLeanPlan.blend_roots & (1u << root_index)) != 0u)
            {
                root_key = ndsFtrLeanRootKeyCarriedBlend(root_key,
                                                         stats->blend_color);
            }
            if ((sNdsFtrLeanPlan.light_roots & (1u << root_index)) != 0u)
            {
                root_key = ndsFtrLeanRootKeyCarriedLight(root_key, stats);
                sNdsFtrLeanPlan.geo[root_index] =
                    ndsFtrLeanRootKeyCarriedLight(
                        sNdsFtrLeanPlan.geo[root_index], stats);
            }
        }
        if ((record != FALSE) && (no_copy == FALSE))
        {
            const NDSFtrLeanSource *source;
            u32 copied = 0u;

#if NDS_TICK_HUD
            sNdsFtrLeanBlockCheck.words = NULL;
            if (gNdsFtrLeanBlocksVerify != 0u)
            {
                ndsFtrLeanBlockCheckBegin(&m, packet, stats);
            }
#endif
            source = ndsFtrLeanPlanSourceOf(root_index, root_key);
            if ((source->held == FALSE) && (source->rec != NULL) &&
                (sNdsFtrLeanPlan.any_blend == 0u))
            {
                /* A held block shows this root with other textures: these take
                 * a walk of the materials alone. What it keeps goes to the ring,
                 * where the block itself may have lain: ask for it again. */
                reason = rows->build(rows, 1u << root_index);
                if (reason != 0u)
                {
                    break;
                }
                (void)ndsFtrLeanLookWalk(root_index, input, root_asset_base,
                                         stats, state);
                ndsFtrLeanSelectRoot(root_index);
                source = ndsFtrLeanPlanSourceOf(root_index, root_key);
            }
            if (source->held != FALSE)
            {
                ndsFtrLeanPackClose(&m.pk);
                copied = ndsFtrLeanRunOf(source, root_index, root_count);
                if (ndsFtrLeanBlocksCopy(&m, root_index, copied, source, inputs,
                                         stats) == FALSE)
                {
                    /* (A table is full before the run ends.) */
                    copied = ((copied > 1u) &&
                              (ndsFtrLeanBlocksCopy(&m, root_index, 1u, source,
                                                    inputs, stats) != FALSE)) ?
                        1u : 0u;
                }
            }
            if (copied != 0u)
            {
                if ((sNdsFtrLeanPlan.any_blend |
                     sNdsFtrLeanPlan.light_roots) != 0u)
                {
                    /* The roots after it read the colours its walk leaves. */
                    ndsFtrLeanRootLeaves(sNdsNativeFighterActiveTables, root,
                                         input, stats);
                }
#if NDS_TICK_HUD
                if ((gNdsFtrLeanBlocksVerify == 0u) ||
                    (packet->root_rec_count == 0u) ||
                    (ndsFtrLeanBlockCheckUndo(
                         &m, packet, stats,
                         &ndsFtrLeanRootRecs(packet)[root_index]) == FALSE))
#endif
                {
                    root_index += copied - 1u;
                    ndsFtrLeanSelectRoot(root_index);
                    continue;
                }
            }
        }
        /* (A held block that could not be taken after all -- a table is full, a
         * look of another size -- is walked like the ones nobody holds.) */
        reason = rows->build(rows, 1u << root_index);
        if (reason != 0u)
        {
            break;
        }
        NDS_FTR_LEAN_CTR(gNdsFtrLean.root_walks++);
        walked++;
        /* The block starts at a fresh header (ROOT BLOCKS). */
        if (record != FALSE)
        {
            ndsFtrLeanPackClose(&m.pk);
        }
        block_start = m.pk.count;
        snap = m;
        snap_sites = packet->site_count;
        snap_tints = packet->tint_bind_count;
        snap_tint_seen = packet->tint_bind_seen;
        snap_fence_other = packet->fence_other;
        snap_combine = stats->texture_combine_count;
        snap_groups = packet->texgen_group_count;
        m.root_tex_mask = 0u;
        m.root_lit = 0u;
        m.root_fence = 0u;
        ndsRendererNativeBindProductionRoot(state, input, stats);
        /* ndsFighterPacketBeginRoot, then the root's one LOAD4x3. */
        m.root = root_index;
        m.prim_overridden = 0u;
        root_entry->seed_index = NDS_FIGHTER_PACKET_INDEX_NONE;
        i = ndsFtrLeanPack(&m.pk, REG2ID(MATRIX_LOAD4x3), 12u);
        if (m.pk.fault == 0u)
        {
            memset(&m.pk.words[i], 0, 12u * sizeof(u32));
            root_entry->seed_index = (u16)i;
        }
        if (palette_slot <= NDS_NATIVE_GX_MATRIX_SLOT_MAX)
        {
            ndsFtrLeanPack1(&m.pk, REG2ID(MATRIX_STORE), palette_slot);
        }
        ndsRendererNativeApplyRootLightPreamble(root, stats);
        NDS_FTR_LEAN_MAT_PART(&m, 1u);
        reason = ndsFtrLeanMatEpochs(&m, root, input, root_asset_base,
                                     palette_slot, stats, state);
        if ((m.pk.fault | m.vtx10_fail) != 0u)
        {
            break;
        }
        ndsRendererNativeApplyStateSpanPreflight(
            root->tail_state_first, root->tail_state_count,
            root->tail_sync_count, root_asset_base, stats, state);
        if ((record != FALSE) && (m.hw_texgen != 0u))
        {
            /* A root's GX texgen matrix ends with the root, not with the next
             * run after it: the roots behind it stand alone too. */
            ndsFtrLeanPack1(&m.pk, REG2ID(MATRIX_CONTROL), (u32)GL_TEXTURE);
            (void)ndsFtrLeanPack(&m.pk, REG2ID(MATRIX_IDENTITY), 0u);
            ndsFtrLeanPack1(&m.pk, REG2ID(MATRIX_CONTROL), (u32)GL_MODELVIEW);
            m.hw_texgen = 0u;
        }
        if (record != FALSE)
        {
            /* The block ends at a closed header; its record (ROOT BLOCKS). */
            ndsFtrLeanPackClose(&m.pk);
            if ((m.pk.fault == 0u) && (packet->root_rec_count != 0u))
            {
                NDSFtrLeanRootRec *rec = &ndsFtrLeanRootRecs(packet)[root_index];
                const u32 raw_tri = m.raw_triangles - snap.raw_triangles;
                const u32 raw_runs = raw_tri - (m.raw_reuse - snap.raw_reuse);
                const u32 cross_tri = m.cross_triangles - snap.cross_triangles;
                const u32 cross_runs =
                    cross_tri - (m.cross_reuse - snap.cross_reuse);
                const u32 triangles = m.triangle_count - snap.triangle_count;
                const u32 vertex_loads = m.vertex_loads - snap.vertex_loads;
                const u32 prepare_begin = m.prepare_begin - snap.prepare_begin;
                const u32 prepare_reuse = m.prepare_reuse - snap.prepare_reuse;
                const u32 texture_binds = m.texture_binds - snap.texture_binds;
                const u32 tint_binds = m.tint_binds - snap.tint_binds;
                const u32 sites = packet->site_count - snap_sites;
                const u32 tints = packet->tint_bind_count - snap_tints;
                const u32 tint_seen = packet->tint_bind_seen - snap_tint_seen;
                const u32 combines =
                    stats->texture_combine_count - snap_combine;
                const u32 copyable =
                    ((combines <= 0xffu) && (snap.hw_texgen == 0u) &&
                     (m.tint_pending == snap.tint_pending) &&
                     (packet->fence_other == snap_fence_other) &&
                     (packet->tint_bind_overflow == 0u) &&
                     (m.pk.count <= 0xffffu) && (raw_runs <= 0xffu) &&
                     (cross_runs <= 0xffu) && (raw_tri <= 0xffffu) &&
                     (cross_tri <= 0xffffu) && (triangles <= 0xffffu) &&
                     (vertex_loads <= 0xffffu) && (prepare_begin <= 0xffu) &&
                     (prepare_reuse <= 0xffu) && (texture_binds <= 0xffu) &&
                     (tint_binds <= 0xffu) && (tint_seen <= 0xffu) &&
                     (snap_sites <= 0xffu) && (sites <= 0xffu) &&
                     (snap_tints <= 0xffu) && (tints <= 0xffu)) ?
                        TRUE : FALSE;

                rec->key = root_key;
                rec->start = (u16)block_start;
                rec->end = (u16)m.pk.count;
                rec->site_first = (u8)snap_sites;
                rec->site_count = (u8)sites;
                rec->tint_first = (u8)snap_tints;
                rec->tint_count = (u8)tints;
                rec->tex_mask = m.root_tex_mask;
                rec->triangles = (u16)triangles;
                rec->vertex_loads = (u16)vertex_loads;
                rec->raw_triangles = (u16)raw_tri;
                rec->cross_triangles = (u16)cross_tri;
                rec->raw_runs = (u8)raw_runs;
                rec->cross_runs = (u8)cross_runs;
                rec->prepare_begin = (u8)prepare_begin;
                rec->prepare_reuse = (u8)prepare_reuse;
                rec->texture_binds = (u8)texture_binds;
                rec->tint_binds = (u8)tint_binds;
                rec->tint_seen = (u8)tint_seen;
                rec->combine_base =
                    (u8)(snap_combine & NDS_RENDERER_POLY_ID_MASK);
                rec->combine_count = (u8)combines;
                rec->geo = sNdsFtrLeanPlan.geo[root_index];
                rec->texgen_first = (u8)snap_groups;
                rec->texgen_count = (u8)(packet->texgen_group_count -
                                         snap_groups);
                rec->flags = (u8)((ndsFtrLeanMaterialsAny(input) <<
                                   NDS_FTR_LEAN_ROOT_ANY_SHIFT) |
                                  ((copyable != FALSE) ?
                                   NDS_FTR_LEAN_ROOT_COPY : 0u) |
                                  ((m.root_lit != 0u) ?
                                   NDS_FTR_LEAN_ROOT_LIT : 0u) |
                                  ((m.root_fence != 0u) ?
                                   NDS_FTR_LEAN_ROOT_FENCE : 0u));
#if NDS_TICK_HUD
                if (gNdsFtrLeanBlocksVerify != 0u)
                {
                    ndsFtrLeanBlockCheckEnd(packet, root_index, rec);
                }
#endif
                /* A state's first draw: its block outlives this list. (A
                 * slot's first lists walk everything, and hold it.) */
                if ((sNdsFtrLeanPlan.donor_count != 0u) &&
                    (walked <= NDS_FTR_LEAN_BLOCK_STORE_MAX))
                {
                    ndsFtrLeanBlockStore(packet, root_index, rec,
                                         sNdsFtrLeanPlan.any);
                }
            }
        }
    }
    /* Every GX tracker is re-derived by the next writer (the lean submit
     * resets the same ones after its DMA). */
    ndsRendererHardwareInvalidateGXState(NDS_RENDERER_GX_STATE_ALL);
    sNdsRendererHardwareBoundTextureName = 0u;
    sNdsRendererHardwareActiveTextureEntry = NULL;
    if ((reason == 0u) && (m.hw_texgen != 0u))
    {
        /* The record's end restores the identity texture matrix too. */
        ndsFtrLeanPack1(&m.pk, REG2ID(MATRIX_CONTROL), (u32)GL_TEXTURE);
        (void)ndsFtrLeanPack(&m.pk, REG2ID(MATRIX_IDENTITY), 0u);
        ndsFtrLeanPack1(&m.pk, REG2ID(MATRIX_CONTROL), (u32)GL_MODELVIEW);
        m.hw_texgen = 0u;
    }
    if (reason == 0u)
    {
        if ((m.pk.header_valid != 0u) && (m.pk.last_params == 0u))
        {
            if (m.pk.count < m.pk.capacity)
            {
                m.pk.words[m.pk.count++] = 0u;
            }
            else
            {
                m.pk.fault = 1u;
            }
        }
        if ((m.pk.fault != 0u) ||
            (packet->projection_index == NDS_FIGHTER_PACKET_INDEX_NONE) ||
            (packet->light_index == NDS_FIGHTER_PACKET_INDEX_NONE))
        {
            reason = nNDSFtrLeanDeclineCapacity;
        }
    }
    if ((reason == 0u) && (m.vtx10_fail != 0u))
    {
        sNdsFtrLeanLastVtxFail = m.vtx10_fail;
        reason = nNDSFtrLeanDeclineVtx10;
    }
    if (reason != 0u)
    {
        return reason;
    }
    if (m.light_written == FALSE)
    {
        /* No lit epoch: the execute writes no light vector, so the head's
         * vector command becomes a MTX_MODE(MODELVIEW) -- the mode it is
         * already in -- and the list leaves the light untouched too. */
        m.pk.words[m.light_cmd_word] =
            (m.pk.words[m.light_cmd_word] &
             ~(0xffu << (m.light_cmd_slot * 8u))) |
            ((u32)REG2ID(MATRIX_CONTROL) << (m.light_cmd_slot * 8u));
        m.pk.words[packet->light_index] = (u32)GL_MODELVIEW;
        packet->light_index = NDS_FIGHTER_PACKET_INDEX_NONE;
        packet->light_valid = 0u;
    }
    packet->word_count = m.pk.count;
    packet->valid = 1u;
    /* (ROOT BLOCKS: root_rec_count is 0, or every root's record was written.) */
    packet->run_count = m.run_count;
    packet->triangle_count = m.triangle_count;
    packet->raw_triangles = m.raw_triangles;
    packet->raw_reuse = m.raw_reuse;
    packet->cross_triangles = m.cross_triangles;
    packet->cross_reuse = m.cross_reuse;
    /* The frame-summary counts this list presents to the hardware (the
     * lean submit credits them as the replay credits a packet's): one
     * prepare per fresh or reused run prepare, a batch per fresh prepare or
     * tint bind, the head's P' plus one LOAD4x3 per root, one bind per
     * textured prepare. */
    packet->prepare_begin = m.prepare_begin;
    packet->prepare_reuse = m.prepare_reuse;
    packet->batch_begin = m.prepare_begin + m.tint_binds;
    packet->batch_end = packet->batch_begin;
    packet->batch_reuse = (m.run_count > packet->batch_begin) ?
        (m.run_count - packet->batch_begin) : 0u;
    packet->matrix_loads = 1u + root_count;
    packet->texture_binds = m.texture_binds;
    packet->vertex_loads = m.vertex_loads;
    DC_FlushRange(packet->words, packet->word_count * sizeof(u32));
    memset(es->dirty, 0, sizeof(es->dirty));
    for (i = 0u; i < NDS_FTR_LEAN_KEY_WORDS; i++)
    {
        es->key[i] = key[i];
    }
    es->tint_set_generation = gNdsFighterTintSetGeneration;
    es->tint_folds = m.tint_pending;
    es->tint_repatch = 0u;
    es->variant_count = 0u;
    es->variant_cur = 0u;
    es->variant_next = 1u;
    es->vtx10 = m.vtx10;
    es->plan_any = sNdsFtrLeanPlan.any;
    es->fence_needed = ((packet->needs_fence != 0u) &&
                        ((packet->fence_other != 0u) ||
                         (packet->tint_bind_overflow != 0u))) ? 1u : 0u;
    es->fence = sNdsRendererHardwareTextureKeyGeneration ^
        (sNdsRendererRuntimeTextureCacheEvictCount << 16);
    /* Slice 6: the lean list's own key words are unused (the entry state
     * holds its key); key[5] is the fence of its last (virtual) record, as the
     * old path's packet keys it -- see ndsFtrLeanPacketPatch. */
    packet->key[5] = record_fence;
    es->all_pinned = 1u;
    for (i = 0u; i < (u32)packet->texture_count; i++)
    {
        u32 cache_slot = (u32)packet->textures[i].slot_plus1 - 1u;

        if ((cache_slot >= NDS_RENDERER_HW_TEXTURE_CACHE_COUNT) ||
            ((sNdsRendererHardwareTextureCache[cache_slot].pinned == 0u) &&
             (sNdsRendererHardwareTextureCache[cache_slot].admitted == 0u)))
        {
            es->all_pinned = 0u;
        }
#if NDS_FTR_LEAN_LAB
        if (cache_slot < NDS_RENDERER_HW_TEXTURE_CACHE_COUNT)
        {
            slot_state->union_mask[cache_slot >> 5] |=
                1u << (cache_slot & 31u);
        }
#endif
    }
    es->light_valid = 0u;
    es->texgen_first = 0xffffffffu;
    es->texgen_last = 0u;
    for (i = 0u; i < (u32)packet->texgen_site_count; i++)
    {
        u32 index = packet->texgen_sites[i].index;

        if (index < es->texgen_first)
        {
            es->texgen_first = index;
        }
        if (index > es->texgen_last)
        {
            es->texgen_last = index;
        }
    }
    for (i = 0u; i < (u32)packet->texgen_group_count; i++)
    {
        /* A GX texgen group's twelve matrix words (origin_s names the first)
         * are patched every draw like the sites. */
        const NDSFighterPacketTexgenGroup *group = &packet->texgen_groups[i];

        if (group->reserved[1] != 0u)
        {
            if (group->origin_s < es->texgen_first)
            {
                es->texgen_first = group->origin_s;
            }
            if ((group->origin_s + 11u) > es->texgen_last)
            {
                es->texgen_last = group->origin_s + 11u;
            }
        }
    }
#if NDS_LINK
    es->texgen_map = ndsFtrLeanBuildTexgenMap(packet);
#else
    es->texgen_map = NDS_FTR_LEAN_TEXGEN_MAP_NONE;
#endif
    /* Variant records fill the entry's tail top down (ndsFtrLeanVariant-
     * Record). Slice 6: above the texgen site map when the list has one --
     * the map sits right after the words, and Link's lists (28 sites) put
     * records 6-7 over it: the dense slots and site_slot[] would be
     * overwritten by the seventh learned record. A wide list keeps them
     * above the room a learn in place takes (NDSFtrLeanWideHold), and at
     * least two (its base and one more) or none. */
    {
        u32 floor = packet->word_count;
        u32 word_capacity = ndsFtrLeanWordCapacity();

#if NDS_LINK
        if (es->texgen_map != NDS_FTR_LEAN_TEXGEN_MAP_NONE)
        {
            floor = ((floor + 7u) & ~7u) + NDS_FTR_LEAN_TEXGEN_MAP_WORDS;
        }
#endif
        if (wide != FALSE)
        {
            /* The learn's copy off the region when the scratch takes it. */
            if (ndsFtrLeanWideScratch(packet->word_count, TRUE) == NULL)
            {
                floor += NDS_FTR_LEAN_WIDE_RELEARN_WORDS(packet->word_count);
            }
            word_capacity = ndsFtrLeanWideCapacity();
        }
        es->variant_max = (floor >= word_capacity) ? 0u :
            ((word_capacity - floor) /
             NDS_FTR_LEAN_VARIANT_WORDS(packet->texture_count));
        if ((wide != FALSE) && (es->variant_max < 2u))
        {
            es->variant_max = 0u;
        }
        if (es->variant_max > NDS_FTR_LEAN_VARIANT_MAX)
        {
            es->variant_max = NDS_FTR_LEAN_VARIANT_MAX;
        }
    }
    es->valid = (wide != FALSE) ? (1u | NDS_FTR_LEAN_VALID_WIDE) : 1u;
#if NDS_FTR_LEAN_LAB
    gNdsFtrLean.materializations++;
    gNdsFtrLean.materialize_words = packet->word_count;
    if (packet->word_count > gNdsFtrLean.materialize_words_max)
    {
        gNdsFtrLean.materialize_words_max = packet->word_count;
    }
    gNdsFtrLean.materialize_roots = root_count;
    gNdsFtrLean.materialize_textures = packet->texture_count;
    gNdsFtrLean.materialize_tint_binds = m.tint_binds;
    gNdsFtrLean.materialize_tint_pending = m.tint_pending;
    if (slot_state->kind < NDS_FTR_LEAN_KINDS)
    {
        gNdsFtrLean.k_materializations[slot_state->kind]++;
        if (packet->word_count > gNdsFtrLean.k_words_max[slot_state->kind])
        {
            gNdsFtrLean.k_words_max[slot_state->kind] = packet->word_count;
        }
    }
#endif
    return 0u;
}
