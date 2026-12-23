/* The character select's fighters, drawn from finished lists.
 *
 * The source loads a fighter's files when a token comes to his portrait, makes
 * the fighter and draws him from his display lists (mnPlayersVSMakeFighter,
 * mnplayersvs.c:1628). Making him takes a quarter of a frame here too, but
 * what drew him took ten: the files, a table of his model, twenty textures to
 * convert, a list to build. scripts/fighters/generate_fighter_previews.py does
 * all of that beforehand; its docstring has the archive's layout.
 *
 * A FIGHTER IN MEMORY is one span of the archive, 9 to 43 KB, read while the
 * screen runs on: the nearest to the cursor first, as many as the memory the
 * select lends holds, which is nine tenths of the roster. All fighters'
 * textures have their own place in the 256 KB of texture memory and stay for
 * the visit, whether the rest of him does or not.
 *
 * HIS LIST is put together when what he shows changes -- a part, a face, a
 * costume -- from his roots, blocks of commands one after the other in the
 * order the source draws his joints. After that a frame is a matrix a root
 * (ndsFtrLeanKernelCompose) and one DMA. */
#include <nds/arm9/cache.h>
#include <nds/arm9/video.h>
#include <nds/arm9/videoGL.h>
#include <nds/interrupts.h>
#include <string.h>

#include <ft/fighter.h>
#include <nds/nds_card_read.h>
#include <nds/nds_fighter_preview.h>
#include <nds/nds_gx_stream.h>
#include <nds/nds_hwmath_unit.h>
#include <nds/nds_ifcommon_oam.h>
#include <nds/nds_platform.h>
#include <nds/nds_renderer.h>
#include <nds/nds_texture_place.h>
#include <nds/renderer_fighter_lean.h>

#define NDS_FIGHTER_PREVIEW_PATH "nitro:/fighters/previews.bin"
#define NDS_FIGHTER_PREVIEW_MAGIC 0x31565046u /* FPV1 */
#define NDS_FIGHTER_PREVIEW_VERSION 1u
/* The generator's bounds: header, rows and heads in one read; a list; a
 * costume's palettes, of sixteen colours. */
#define NDS_FIGHTER_PREVIEW_HEAD_BYTES 1024u
#define NDS_FIGHTER_PREVIEW_ROWS 36u
#define NDS_FIGHTER_PREVIEW_HEAD_WORDS 22u
#define NDS_FIGHTER_PREVIEW_LIST_WORDS 3584u
#define NDS_FIGHTER_PREVIEW_TAIL_WORDS 3u    /* behind a list's last root */
#define NDS_FIGHTER_PREVIEW_PALETTES 64u
#define NDS_FIGHTER_PREVIEW_FACES 9u
#define NDS_FIGHTER_PREVIEW_FACE_SITE 0x8000u
/* A joint has a list of its own at most, and one fighter's has a hat. */
#define NDS_FIGHTER_PREVIEW_JOINTS 40u
#define NDS_FIGHTER_PREVIEW_ROOTS 32u
#define NDS_FIGHTER_PREVIEW_RANGES 4u
#define NDS_FIGHTER_PREVIEW_BANK_BYTES (128u * 1024u)   /* A, and B behind it */
#define NDS_FIGHTER_PREVIEW_NONE 0xffu
/* How a list's corners are written (CORNER_*, fighter_preview_lists.py). */
enum
{
    NDS_FIGHTER_PREVIEW_CORNER_UNIT,
    NDS_FIGHTER_PREVIEW_CORNER_HALF,
    NDS_FIGHTER_PREVIEW_CORNER_FINE,
    NDS_FIGHTER_PREVIEW_CORNERS
};

typedef struct NDSFighterPreviewHeader
{
    u32 magic;
    u32 version;
    u32 rows;
    u32 texel_bytes;    /* all fighters' */
} NDSFighterPreviewHeader;

typedef struct NDSFighterPreviewRow
{
    u16 kind;
    u16 pad;
    u32 offset;
    u32 data_bytes;     /* both whole lines: his texels lie behind the rest */
    u32 texel_bytes;
    u32 texel_place;    /* in banks A and B */
} NDSFighterPreviewRow;

/* What a joint can draw. A DObj's `dl` points here. */
struct NDSFighterPreviewRoot
{
    const u32 *words;   /* the joint's matrix, twelve words from the second on */
    u16 count;          /* 0: a list without geometry */
    u16 texture;        /* its first site of each sort, ... */
    u16 shade;
    u16 shine;
    u8 textures;        /* ... and how many */
    u8 shades;
    u8 shines;
    u8 pad;
};

/* A word of a root the costume decides: a TEXIMAGE_PARAM, whose PLTT_BASE is
 * the next word, by its picture or, marked, its face; or a DIF_AMB by its
 * shade. */
struct NDSFighterPreviewSite
{
    u16 word;
    u16 what;
};

/* A reflection's texture matrix, and what its rows are scaled by. */
struct NDSFighterPreviewShine
{
    u16 word;
    u16 scale[2];
    u16 pad;
};

/* A picture a script swaps: the costume's own, then one for each number of
 * the texture part. */
struct NDSFighterPreviewFace
{
    u16 part;
    u16 pictures[NDS_FIGHTER_PREVIEW_FACES];
};

_Static_assert(sizeof(NDSFighterPreviewHeader) == 16u, "preview header ABI");
_Static_assert(sizeof(NDSFighterPreviewRow) == 20u, "preview row ABI");
_Static_assert(sizeof(NDSFighterPreviewSpan) == 104u, "preview span ABI");
_Static_assert(sizeof(NDSFighterPreviewRoot) == 16u, "preview root ABI");
_Static_assert(sizeof(NDSFighterPreviewSite) == 4u, "preview site ABI");
_Static_assert(sizeof(NDSFighterPreviewShine) == 8u, "preview shine ABI");
_Static_assert(sizeof(NDSFighterPreviewFace) == 20u, "preview face ABI");

/* The select draws no fighter by the renderer, so its lists' memory is free
 * (ndsRendererFighterPacketRelease): four lists, and the rest for spans. */
extern u16 gSYFramebufferSets[1][231][320];
#define NDS_FIGHTER_PREVIEW_LISTS_BYTES \
    (NDS_FIGHTER_PREVIEW_SLOTS * NDS_FIGHTER_PREVIEW_LIST_WORDS * 4u)
_Static_assert(sizeof(gSYFramebufferSets) >= NDS_FIGHTER_PREVIEW_LISTS_BYTES,
               "the lists must fit the framebuffers");
_Static_assert((NDS_FIGHTER_PREVIEW_SLOTS * 2u * NDS_FIGHTER_PREVIEW_PALETTES *
                32u) <= (16u * 1024u), "the palettes must fit bank F");

/* A fighter of the archive. */
typedef struct NDSFighterPreviewKept
{
    NDSFighterPreviewSpan *span;    /* his memory, NULL for none */
    u32 bytes;
    u32 placed;                     /* his texels' that are in their place */
    u8 ready;
    u8 failed;
    u8 steps;
} NDSFighterPreviewKept;

typedef struct NDSFighterPreviewSlot
{
    u8 row;             /* whom it shows, whom it waits for */
    u8 want;
    u8 costume;         /* whose palettes its list takes: a row of the span's */
    u8 side;            /* where they are, of the slot's two places, ... */
    u8 worn;            /* ... once they are there */
    u8 joint_count;
    u8 root_count;
    u16 words;          /* its list's, 0 for none yet */
    u32 texels;         /* where his are in banks A and B */
    u32 look;           /* what the list was put together from */
    u32 tint;           /* ... and its shades */
    NDSFtrLeanJoint joints[NDS_FIGHTER_PREVIEW_JOINTS];
    const NDSFighterPreviewRoot *roots[NDS_FIGHTER_PREVIEW_ROOTS];
    u32 *matrices[NDS_FIGHTER_PREVIEW_ROOTS];
    u8 under[NDS_FIGHTER_PREVIEW_ROOTS];    /* the root whose joint it is on */
    u32 figatree[NDS_FIGHTER_PREVIEW_FIGATREE_WORDS];
} NDSFighterPreviewSlot;

static struct
{
    NdsCardRead read;
    union
    {
        u8 bytes[NDS_FIGHTER_PREVIEW_HEAD_BYTES];
        NDSFighterPreviewHeader header;
    } head;
    NdsRelocAssetStream file;
    const NDSFighterPreviewRow *rows;
    const u32 *heads;
    u32 row_count;
    struct
    {
        u8 *memory;
        u32 bytes;
    } ranges[NDS_FIGHTER_PREVIEW_RANGES];
    NDSFighterPreviewKept kept[NDS_FIGHTER_PREVIEW_ROWS];
    NDSFighterPreviewSlot slots[NDS_FIGHTER_PREVIEW_SLOTS];
    u8 reading;         /* the fighter on his way, */
    u8 given_up;        /* for whom somebody else waits */
    u8 drawn;           /* the frame on the screen has a fighter */
    u8 open;
} sPreviews;

/* For the probes: spans read and failed, frames drawn, the bytes lent. */
__attribute__((used)) volatile u32 gNdsFighterPreviewReads;
__attribute__((used)) volatile u32 gNdsFighterPreviewFails;
__attribute__((used)) volatile u32 gNdsFighterPreviewDraws;
__attribute__((used)) volatile u32 gNdsFighterPreviewLentBytes;

/* ---- memory ------------------------------------------------------------- */

static u32 ndsFighterPreviewRowOf(s32 kind)
{
    u32 i;

    for (i = 0u; i < sPreviews.row_count; i++)
    {
        if ((s32)sPreviews.rows[i].kind == kind)
        {
            return i;
        }
    }
    return NDS_FIGHTER_PREVIEW_NONE;
}

void ndsFighterPreviewLend(void *memory, u32 bytes)
{
    const u32 skip = (0u - (u32)(uintptr_t)memory) & 31u;
    u32 i;

    if ((memory == NULL) || (bytes <= skip))
    {
        return;
    }
    for (i = 0u; i < NDS_FIGHTER_PREVIEW_RANGES; i++)
    {
        if (sPreviews.ranges[i].memory == NULL)
        {
            sPreviews.ranges[i].memory = (u8 *)memory + skip;
            sPreviews.ranges[i].bytes = (bytes - skip) & ~31u;
            gNdsFighterPreviewLentBytes += sPreviews.ranges[i].bytes;
            return;
        }
    }
}

/* The first gap of `bytes`, NULL when there is none. */
static u8 *ndsFighterPreviewTake(u32 bytes)
{
    u32 r;
    u32 i;

    for (r = 0u; r < NDS_FIGHTER_PREVIEW_RANGES; r++)
    {
        u8 *at = sPreviews.ranges[r].memory;
        u8 *const end = at + sPreviews.ranges[r].bytes;

        while ((u32)(end - at) >= bytes)
        {
            u8 *behind = NULL;

            for (i = 0u; i < sPreviews.row_count; i++)
            {
                u8 *const from = (u8 *)(void *)sPreviews.kept[i].span;
                u8 *const to = from + sPreviews.kept[i].bytes;

                if ((from != NULL) && (from < (at + bytes)) && (to > at) &&
                    (to > behind))
                {
                    behind = to;
                }
            }
            if (behind == NULL)
            {
                return at;
            }
            at = behind;
        }
    }
    return NULL;
}

static s32 ndsFighterPreviewIsHeld(u32 row)
{
    u32 i;

    for (i = 0u; i < NDS_FIGHTER_PREVIEW_SLOTS; i++)
    {
        if ((sPreviews.slots[i].row == row) || (sPreviews.slots[i].want == row))
        {
            return TRUE;
        }
    }
    return FALSE;
}

/* Memory for a fighter: those the cursor is farthest from make room, but for
 * one nobody waits for only such as are farther than he is. */
static s32 ndsFighterPreviewMakeRoom(u32 row)
{
    NDSFighterPreviewKept *const kept = &sPreviews.kept[row];
    const u32 bytes = sPreviews.rows[row].data_bytes +
        ((kept->placed == sPreviews.rows[row].texel_bytes) ? 0u :
             sPreviews.rows[row].texel_bytes);
    const s32 held = ndsFighterPreviewIsHeld(row);

    for (;;)
    {
        u8 *const memory = ndsFighterPreviewTake(bytes);
        NDSFighterPreviewKept *victim = NULL;
        u32 i;

        if (memory != NULL)
        {
            kept->span = (NDSFighterPreviewSpan *)(void *)memory;
            kept->bytes = bytes;
            return TRUE;
        }
        for (i = 0u; i < sPreviews.row_count; i++)
        {
            NDSFighterPreviewKept *const other = &sPreviews.kept[i];

            if ((other->ready != FALSE) &&
                (ndsFighterPreviewIsHeld(i) == FALSE) &&
                ((held != FALSE) || (other->steps > kept->steps)) &&
                ((victim == NULL) || (other->steps > victim->steps)))
            {
                victim = other;
            }
        }
        if (victim == NULL)
        {
            return FALSE;
        }
        victim->span = NULL;
        victim->ready = FALSE;
    }
}

/* ---- the archive -------------------------------------------------------- */

/* FALSE: the rest of them goes with the next retrace. */
static s32 ndsFighterPreviewPlaceTexels(u32 row)
{
    const NDSFighterPreviewRow *const r = &sPreviews.rows[row];
    NDSFighterPreviewKept *const kept = &sPreviews.kept[row];

    kept->placed += ndsTexturePlace(
        r->texel_place + kept->placed,
        (const u8 *)(const void *)kept->span + r->data_bytes + kept->placed,
        r->texel_bytes - kept->placed, sPreviews.drawn);
    if (kept->placed != r->texel_bytes)
    {
        return FALSE;
    }
    kept->bytes = r->data_bytes;
    return TRUE;
}

static void ndsFighterPreviewLink(NDSFighterPreviewSpan *span)
{
    u32 *const words = (u32 *)(void *)span;
    const u32 base = (u32)(uintptr_t)span;
    const u16 *const list =
        (const u16 *)(uintptr_t)(base + (u32)(uintptr_t)span->pointers);
    u32 i;

    for (i = 1u; i <= list[0]; i++)
    {
        words[list[i]] += base;
    }
}

static u32 ndsFighterPreviewNextRow(void)
{
    u32 best = NDS_FIGHTER_PREVIEW_NONE;
    u32 i;

    for (i = 0u; i < NDS_FIGHTER_PREVIEW_SLOTS; i++)
    {
        const u32 want = sPreviews.slots[i].want;

        if ((want != NDS_FIGHTER_PREVIEW_NONE) &&
            (sPreviews.kept[want].span == NULL) &&
            (sPreviews.kept[want].failed == FALSE))
        {
            return want;
        }
    }
    for (i = 0u; i < sPreviews.row_count; i++)
    {
        const NDSFighterPreviewKept *const kept = &sPreviews.kept[i];

        if ((kept->span == NULL) && (kept->failed == FALSE) &&
            (kept->steps != 255u) &&
            ((best == NDS_FIGHTER_PREVIEW_NONE) ||
             (kept->steps < sPreviews.kept[best].steps)))
        {
            best = i;
        }
    }
    return best;
}

void ndsFighterPreviewService(void)
{
    u32 row = sPreviews.reading;

    if (sPreviews.open == FALSE)
    {
        return;
    }
    if (row != NDS_FIGHTER_PREVIEW_NONE)
    {
        NDSFighterPreviewKept *const kept = &sPreviews.kept[row];
        const u32 next = ndsFighterPreviewNextRow();
        s32 landed;

        /* Somebody waits: of a fighter nobody waits for, only what is already
         * on its way still comes. */
        if ((next != NDS_FIGHTER_PREVIEW_NONE) &&
            (ndsFighterPreviewIsHeld(next) != FALSE) &&
            (ndsFighterPreviewIsHeld(row) == FALSE) &&
            (sPreviews.read.left != 0u))
        {
            sPreviews.read.left = 0u;
            sPreviews.given_up = TRUE;
        }
        landed = ndsCardReadPoll(&sPreviews.read);
        if (landed == 0)
        {
            return;
        }
        if ((landed < 0) || (sPreviews.given_up != FALSE))
        {
            kept->span = NULL;
            kept->failed = (landed < 0) ? TRUE : FALSE;
            gNdsFighterPreviewFails += (landed < 0) ? 1u : 0u;
        }
        else
        {
            if (ndsFighterPreviewPlaceTexels(row) == FALSE)
            {
                return;
            }
            ndsFighterPreviewLink(kept->span);
            kept->ready = TRUE;
            gNdsFighterPreviewReads++;
        }
        sPreviews.reading = NDS_FIGHTER_PREVIEW_NONE;
        sPreviews.given_up = FALSE;
    }
    row = ndsFighterPreviewNextRow();
    if ((row != NDS_FIGHTER_PREVIEW_NONE) &&
        (ndsFighterPreviewMakeRoom(row) != FALSE))
    {
        sPreviews.reading = (u8)row;
        ndsCardReadStart(&sPreviews.read, &sPreviews.file,
                         sPreviews.rows[row].offset, sPreviews.kept[row].span,
                         sPreviews.kept[row].bytes, FALSE);
        (void)ndsCardReadPoll(&sPreviews.read);
    }
}

void ndsFighterPreviewSetSteps(s32 kind, u32 steps)
{
    const u32 row = ndsFighterPreviewRowOf(kind);

    if (row != NDS_FIGHTER_PREVIEW_NONE)
    {
        sPreviews.kept[row].steps = (u8)((steps < 255u) ? steps : 255u);
    }
}

void ndsFighterPreviewWant(u32 slot, s32 kind)
{
    const u32 row = ndsFighterPreviewRowOf(kind);

    if ((slot < NDS_FIGHTER_PREVIEW_SLOTS) &&
        (sPreviews.slots[slot].want != row))
    {
        sPreviews.slots[slot].want = (u8)row;
        /* His read starts now, not with the next update. */
        ndsFighterPreviewService();
    }
}

s32 ndsFighterPreviewIsReady(s32 kind)
{
    const u32 row = ndsFighterPreviewRowOf(kind);

    return ((row != NDS_FIGHTER_PREVIEW_NONE) &&
            (sPreviews.kept[row].ready != FALSE)) ? TRUE : FALSE;
}

s32 ndsFighterPreviewHasFailed(s32 kind)
{
    const u32 row = ndsFighterPreviewRowOf(kind);

    return ((row == NDS_FIGHTER_PREVIEW_NONE) ||
            (sPreviews.kept[row].failed != FALSE)) ? TRUE : FALSE;
}

s32 ndsFighterPreviewIsAwaited(void)
{
    u32 i;

    for (i = 0u; (i < NDS_FIGHTER_PREVIEW_SLOTS) && (sPreviews.open != FALSE);
         i++)
    {
        const u32 want = sPreviews.slots[i].want;

        if ((want != NDS_FIGHTER_PREVIEW_NONE) &&
            (sPreviews.kept[want].ready == FALSE) &&
            (sPreviews.kept[want].failed == FALSE))
        {
            return TRUE;
        }
    }
    return FALSE;
}

/* ---- a slot's fighter --------------------------------------------------- */

static const u8 *ndsFighterPreviewCostume(const NDSFighterPreviewSpan *span,
                                          u32 costume)
{
    return span->costume_rows + (costume * span->costume_bytes);
}

static u32 ndsFighterPreviewCostumeOf(const NDSFighterPreviewSpan *span,
                                      s32 id)
{
    u32 i;

    for (i = 0u; i < span->costumes; i++)
    {
        if ((s32)span->costume_ids[i] == id)
        {
            return i;
        }
    }
    return 0u;
}

/* The slot's next list takes this costume, its palettes from where the list on
 * the screen does not look. */
static void ndsFighterPreviewWear(NDSFighterPreviewSlot *slot, u32 costume)
{
    slot->costume = (u8)costume;
    slot->side ^= 1u;
    slot->worn = FALSE;
    slot->words = 0u;
}

static void ndsFighterPreviewPlacePalettes(u32 index)
{
    NDSFighterPreviewSlot *const slot = &sPreviews.slots[index];
    const NDSFighterPreviewSpan *const span = sPreviews.kept[slot->row].span;
    const u8 *const numbers =
        ndsFighterPreviewCostume(span, slot->costume) +
        ((span->pictures + span->shades) * 4u) + span->pictures;
    u32 *to = (u32 *)(void *)((u8 *)VRAM_F +
        (((index * 2u) + slot->side) * NDS_FIGHTER_PREVIEW_PALETTES * 32u));
    u32 i;
    u32 k;

    vramSetBankF(VRAM_F_LCD);
    for (i = 0u; i < span->palettes; i++)
    {
        const u32 *from = (const u32 *)(const void *)
            (span->palette_pool + (numbers[i] * 16u));

        for (k = 0u; k < 8u; k++)
        {
            *to++ = *from++;
        }
    }
    vramSetBankF(VRAM_F_TEX_PALETTE_SLOT0);
    slot->worn = TRUE;
}

/* The list drawn last is the screen's from here on: first the palettes it
 * reads, then the textures of who has landed. */
void ndsFighterPreviewRetrace(void)
{
    u32 i;

    for (i = 0u; (i < NDS_FIGHTER_PREVIEW_SLOTS) && (sPreviews.open != FALSE);
         i++)
    {
        if ((sPreviews.slots[i].row != NDS_FIGHTER_PREVIEW_NONE) &&
            (sPreviews.slots[i].worn == FALSE))
        {
            ndsFighterPreviewPlacePalettes(i);
        }
    }
    ndsFighterPreviewService();
}

const NDSFighterPreviewSpan *ndsFighterPreviewShow(u32 slot, s32 kind,
                                                   s32 costume)
{
    const u32 row = ndsFighterPreviewRowOf(kind);
    const NDSFighterPreviewSpan *span;

    if ((slot >= NDS_FIGHTER_PREVIEW_SLOTS) ||
        (row == NDS_FIGHTER_PREVIEW_NONE) ||
        (sPreviews.kept[row].ready == FALSE))
    {
        return NULL;
    }
    span = sPreviews.kept[row].span;
    sPreviews.slots[slot].row = (u8)row;
    sPreviews.slots[slot].texels = sPreviews.rows[row].texel_place;
    ndsFighterPreviewWear(&sPreviews.slots[slot],
                          ndsFighterPreviewCostumeOf(span, costume));
    return span;
}

void ndsFighterPreviewHide(u32 slot)
{
    if (slot < NDS_FIGHTER_PREVIEW_SLOTS)
    {
        sPreviews.slots[slot].row = NDS_FIGHTER_PREVIEW_NONE;
        sPreviews.slots[slot].words = 0u;
    }
}

void *ndsFighterPreviewFigatree(u32 slot)
{
    return sPreviews.slots[slot].figatree;
}

static const void *ndsFighterPreviewClip(u32 asset_id, const void *heap,
                                         u32 *bytes)
{
    u32 i;
    u32 k;

    for (i = 0u; i < NDS_FIGHTER_PREVIEW_SLOTS; i++)
    {
        NDSFighterPreviewSlot *const slot = &sPreviews.slots[i];

        if (heap != (const void *)slot->figatree)
        {
            continue;
        }
        if (slot->row != NDS_FIGHTER_PREVIEW_NONE)
        {
            const NDSFighterPreviewSpan *const span =
                sPreviews.kept[slot->row].span;

            for (k = 0u; k < 2u; k++)
            {
                if ((span->clips[k] != NULL) &&
                    (span->clip_ids[k] == asset_id))
                {
                    *bytes = span->clip_bytes[k];
                    return span->clips[k];
                }
            }
        }
        /* Not one the select plays: a table without a joint, for the heap has
         * no room for a clip. */
        memset(slot->figatree, 0, sizeof(slot->figatree));
        *bytes = sizeof(slot->figatree);
        return slot->figatree;
    }
    return NULL;
}

/* The picture's row of a face (NDSFighterPreviewFace): the number the texture
 * part's material holds, 0 for the costume's own, which no script has changed
 * yet (FACE_MATERIAL in the generator). */
static u32 ndsFighterPreviewFace(const NDSFighterPreviewSpan *span,
                                 const FTStruct *fp, u32 part)
{
    const DObj *joint;
    const MObj *mobj;
    u32 i;

    if (span->face_joints[part] == NDS_FIGHTER_PREVIEW_NONE)
    {
        return 0u;
    }
    joint = fp->joints[span->face_joints[part]];
    mobj = (joint != NULL) ? joint->mobj : NULL;
    for (i = span->face_materials[part]; (mobj != NULL) && (i != 0u); i--)
    {
        mobj = mobj->next;
    }
    for (i = 0u; (mobj != NULL) && (i < span->face_counts[part]); i++)
    {
        if (mobj->texture_id_curr == span->face_ids[part][i])
        {
            return i + 1u;
        }
    }
    return 0u;
}

/* The next joint as the source draws them (ftDisplayMainDrawDefault,
 * ftdisplaymain.c:753): a hidden one's children are not drawn. */
static DObj *ndsFighterPreviewNextJoint(DObj *dobj, const DObj *top,
                                        u32 *depth)
{
    if ((dobj->child != NULL) && ((dobj->flags & DOBJ_FLAG_HIDDEN) == 0u))
    {
        (*depth)++;
        return dobj->child;
    }
    while (dobj != top)
    {
        if (dobj->sib_next != NULL)
        {
            return dobj->sib_next;
        }
        dobj = dobj->parent;
        (*depth)--;
    }
    return NULL;
}

/* What a joint draws: its own list, and Jigglypuff's bow before it or
 * Pikachu's hat behind it (ftDisplayMainDrawAccessory). */
static void ndsFighterPreviewJointRoots(const DObj *dobj, s32 fkind,
                                        const NDSFighterPreviewRoot *roots[2])
{
    const FTParts *const parts = ftGetParts(dobj);

    roots[0] = roots[1] = NULL;
    if ((dobj->dl == NULL) ||
        ((dobj->flags & (DOBJ_FLAG_HIDDEN | DOBJ_FLAG_NOTEXTURE)) != 0u))
    {
        return;
    }
    if ((parts != NULL) && (parts->gobj != NULL) &&
        ((fkind == nFTKindPurin) || (fkind == nFTKindPikachu)))
    {
        roots[(fkind == nFTKindPurin) ? 0u : 1u] =
            (const NDSFighterPreviewRoot *)(const void *)
                DObjGetStruct(parts->gobj)->dl;
        roots[(fkind == nFTKindPurin) ? 1u : 0u] =
            (const NDSFighterPreviewRoot *)(const void *)dobj->dl;
        return;
    }
    roots[0] = (const NDSFighterPreviewRoot *)(const void *)dobj->dl;
}

static u32 ndsFighterPreviewFold(u32 hash, u32 value)
{
    return (hash ^ value) * 16777619u;
}

/* Everything a list depends on but the costume. */
static u32 ndsFighterPreviewLook(const NDSFighterPreviewSpan *span,
                                 const FTStruct *fp, DObj *top)
{
    u32 hash = 2166136261u;
    u32 depth = 0u;
    DObj *dobj;

    for (dobj = top; dobj != NULL;
         dobj = ndsFighterPreviewNextJoint(dobj, top, &depth))
    {
        const NDSFighterPreviewRoot *roots[2];

        ndsFighterPreviewJointRoots(dobj, fp->fkind, roots);
        hash = ndsFighterPreviewFold(hash, (u32)(uintptr_t)dobj + depth);
        hash = ndsFighterPreviewFold(hash, (u32)(uintptr_t)roots[0]);
        hash = ndsFighterPreviewFold(hash, (u32)(uintptr_t)roots[1]);
    }
    hash = ndsFighterPreviewFold(hash, ndsFighterPreviewFace(span, fp, 0u));
    return ndsFighterPreviewFold(hash, ndsFighterPreviewFace(span, fp, 1u));
}

/* The joints a drawn root hangs from, a parent before its children, and the
 * roots in drawing order. */
static s32 ndsFighterPreviewCollect(NDSFighterPreviewSlot *slot,
                                    const FTStruct *fp, DObj *top)
{
    u8 parents[NDS_FIGHTER_PREVIEW_JOINTS];
    u8 needed[NDS_FIGHTER_PREVIEW_JOINTS];
    u8 last[NDS_FTR_LEAN_DEPTH_MAX];
    u32 joints = 0u;
    u32 roots = 0u;
    u32 depth = 0u;
    DObj *dobj;
    u32 i;

    for (dobj = top; dobj != NULL;
         dobj = ndsFighterPreviewNextJoint(dobj, top, &depth))
    {
        const NDSFighterPreviewRoot *own[2];
        NDSFtrLeanJoint *joint;

        if ((joints >= NDS_FIGHTER_PREVIEW_JOINTS) ||
            (depth >= NDS_FTR_LEAN_DEPTH_MAX))
        {
            return FALSE;
        }
        joint = &slot->joints[joints];
        joint->dobj = dobj;
        joint->parent = dobj->parent;
        joint->depth = (u8)depth;
        joint->binding = NDS_FIGHTER_PREVIEW_NONE;
        /* Every joint of a fighter has the parts' transform or none
         * (lbCommonInitDObj). */
        joint->local_kind = (dobj->xobjs_num != 0u) ?
            NDS_FTR_LEAN_LOCAL_PARTS : NDS_FTR_LEAN_LOCAL_NONE;
        joint->pad = 0u;
        parents[joints] = (depth != 0u) ? last[depth - 1u] :
            NDS_FIGHTER_PREVIEW_NONE;
        last[depth] = (u8)joints;
        ndsFighterPreviewJointRoots(dobj, fp->fkind, own);
        for (i = 0u; i < 2u; i++)
        {
            if ((own[i] == NULL) || (own[i]->count == 0u))
            {
                continue;
            }
            if (roots >= NDS_FIGHTER_PREVIEW_ROOTS)
            {
                return FALSE;
            }
            slot->roots[roots] = own[i];
            slot->under[roots] = joint->binding;
            if (joint->binding == NDS_FIGHTER_PREVIEW_NONE)
            {
                joint->binding = (u8)roots;
            }
            roots++;
        }
        needed[joints] = (joint->binding != NDS_FIGHTER_PREVIEW_NONE);
        joints++;
    }
    for (i = joints; i-- != 0u;)
    {
        if ((needed[i] != 0u) && (parents[i] != NDS_FIGHTER_PREVIEW_NONE))
        {
            needed[parents[i]] = 1u;
        }
    }
    slot->joint_count = 0u;
    for (i = 0u; i < joints; i++)
    {
        if (needed[i] != 0u)
        {
            slot->joints[slot->joint_count++] = slot->joints[i];
        }
    }
    slot->root_count = (u8)roots;
    return (roots != 0u) ? TRUE : FALSE;
}

static u32 *ndsFighterPreviewList(u32 index)
{
    return (u32 *)(void *)&gSYFramebufferSets[0][0][0] +
        (index * NDS_FIGHTER_PREVIEW_LIST_WORDS);
}

/* The slot's list: the head, then a root behind the other, with the textures
 * of its costume and its face. */
static s32 ndsFighterPreviewCompose(u32 index,
                                    const NDSFighterPreviewSpan *span,
                                    const FTStruct *fp)
{
    NDSFighterPreviewSlot *const slot = &sPreviews.slots[index];
    const u32 *const images = (const u32 *)(const void *)
        ndsFighterPreviewCostume(span, slot->costume);
    const u8 *const palettes = (const u8 *)(const void *)
        (images + span->pictures + span->shades);
    /* PLTT_BASE counts sixteen bytes. */
    const u32 palette_base = ((index * 2u) + slot->side) *
        NDS_FIGHTER_PREVIEW_PALETTES * 2u;
    const u32 faces[2] = { ndsFighterPreviewFace(span, fp, 0u),
                           ndsFighterPreviewFace(span, fp, 1u) };
    u32 *at = ndsFighterPreviewList(index);
    u32 *const end = at + NDS_FIGHTER_PREVIEW_LIST_WORDS;
    u32 i;
    u32 k;

    memcpy(at, sPreviews.heads + (span->corner * NDS_FIGHTER_PREVIEW_HEAD_WORDS),
           NDS_FIGHTER_PREVIEW_HEAD_WORDS * 4u);
    at += NDS_FIGHTER_PREVIEW_HEAD_WORDS;
    for (i = 0u; i < slot->root_count; i++)
    {
        const NDSFighterPreviewRoot *const root = slot->roots[i];
        const NDSFighterPreviewSite *site = &span->textures[root->texture];

        if ((u32)(end - at) < root->count)
        {
            return FALSE;
        }
        memcpy(at, root->words, root->count * 4u);
        slot->matrices[i] = at + 1;
        for (k = 0u; k < root->textures; k++, site++)
        {
            u32 picture = site->what;

            if ((picture & NDS_FIGHTER_PREVIEW_FACE_SITE) != 0u)
            {
                const NDSFighterPreviewFace *const face =
                    &span->faces[picture & ~NDS_FIGHTER_PREVIEW_FACE_SITE];

                picture = face->pictures[faces[face->part]];
            }
            /* Its place counts eight bytes, from his own among all. */
            at[site->word] = images[picture] +
                (u32)((s32)(slot->texels -
                            sPreviews.rows[slot->row].texel_place) / 8);
            at[site->word + 1u] = palette_base + (palettes[picture] * 2u);
        }
        at += root->count;
    }
    if ((u32)(end - at) < NDS_FIGHTER_PREVIEW_TAIL_WORDS)
    {
        return FALSE;
    }
    /* A reflection leaves its texture matrix behind, no picture of these lists
     * reads it (shorten, fighter_preview_lists.py). All of the game's do, and a
     * stage trusts it for a whole match: after a look at Link, Mario fought on a
     * castle that had lost its pictures. */
    at[0] = NDS_GX_CMD_MTX_MODE | (NDS_GX_CMD_MTX_IDENTITY << 8) |
        (NDS_GX_CMD_MTX_MODE << 16);
    at[1] = GL_TEXTURE;
    at[2] = GL_MODELVIEW;
    at += NDS_FIGHTER_PREVIEW_TAIL_WORDS;
    slot->words = (u16)(at - ndsFighterPreviewList(index));
    return TRUE;
}

/* A shade word under the fighter's colour modulate: both of its colours as the
 * renderer mixes a corner's (ndsRendererHardwareModulatePackedColor). */
static u32 ndsFighterPreviewTint(u32 shade, u32 tint)
{
    const u32 alpha = tint & 0xffu;
    u32 out = 0u;
    u32 i;

    for (i = 0u; i < 6u; i++)
    {
        const u32 at = ((i / 3u) * 16u) + ((i % 3u) * 5u);
        const u32 level = (shade >> at) & 31u;
        const u32 other = (tint >> (27u - ((i % 3u) * 8u))) & 31u;

        out |= (((level * (255u - alpha)) + (other * alpha) + 127u) / 255u) <<
            at;
    }
    return out;
}

static void ndsFighterPreviewShade(u32 index, const NDSFighterPreviewSpan *span,
                                   u32 tint)
{
    NDSFighterPreviewSlot *const slot = &sPreviews.slots[index];
    const u32 *const shades = (const u32 *)(const void *)
        ndsFighterPreviewCostume(span, slot->costume) + span->pictures;
    u32 i;
    u32 k;

    for (i = 0u; i < slot->root_count; i++)
    {
        const NDSFighterPreviewRoot *const root = slot->roots[i];
        const NDSFighterPreviewSite *site = &span->shade_sites[root->shade];
        u32 *const words = slot->matrices[i] - 1;

        for (k = 0u; k < root->shades; k++, site++)
        {
            words[site->word] = ndsFighterPreviewTint(shades[site->what], tint);
        }
    }
    slot->tint = tint;
}

/* A reflection: a normal is looked up in its sphere map by two directions. The
 * select's camera sets none, so they are those the RSP starts with, y for S and
 * x for T (reset_look_at, renderer_adapter_matrix.c). The texture matrix is
 * those two columns of the joint's, made unit vectors of 32767, times the map's
 * scale; the engine multiplies a normal of 511 by it
 * (ndsFighterPacketHwTexgenEntry). */
static void ndsFighterPreviewReflect(const NDSFighterPreviewSpan *span,
                                     const NDSFighterPreviewRoot *root,
                                     u32 *matrix)
{
    const s64 reciprocal = ((s64)1 << 48) / (511 * 32767);
    const s32 *const joint = (const s32 *)(const void *)matrix;
    s32 axes[2][3];
    u32 i;
    u32 k;

    for (i = 0u; i < 2u; i++)
    {
        const u32 column = 1u - i;
        const s32 x = joint[column];
        const s32 y = joint[3u + column];
        const s32 z = joint[6u + column];
        const s32 length = (s32)ndsHwMathSqrt64(
            ((u64)((s64)x * x) + (u64)((s64)y * y) + (u64)((s64)z * z)) << 16);

        for (k = 0u; k < 3u; k++)
        {
            axes[i][k] = (length == 0) ? 0 :
                ndsHwMathDiv64((s64)joint[(k * 3u) + column] * (32767 << 8),
                               length);
        }
    }
    for (i = 0u; i < root->shines; i++)
    {
        const NDSFighterPreviewShine *const shine =
            &span->shines[root->shine + i];
        u32 *const to = (matrix - 1) + shine->word;

        for (k = 0u; k < 3u; k++)
        {
            to[k * 3u] = (u32)(s32)
                ((axes[0][k] * (s64)shine->scale[0] * reciprocal) >> 30);
            to[(k * 3u) + 1u] = (u32)(s32)
                ((axes[1][k] * (s64)shine->scale[1] * reciprocal) >> 30);
        }
    }
}

/* No joint here is another's than the kernel's own forms are for. */
static s32 ndsFighterPreviewNoLocal(DObj *dobj, s32 *accum, s32 *cells,
                                    u32 *has_local)
{
    (void)dobj;
    (void)accum;
    (void)cells;
    (void)has_local;
    return FALSE;
}

static s32 ndsFighterPreviewPose(NDSFighterPreviewSlot *slot,
                                 const NDSFighterPreviewSpan *span)
{
    static const u32 corners[NDS_FIGHTER_PREVIEW_CORNERS] = {
        NDS_FTR_LEAN_SITES_VTX10, NDS_FTR_LEAN_SITES_VTX10H, 0u
    };
    u32 i;

    if (ndsFtrLeanKernelCompose(slot->joints, slot->joint_count,
                                slot->matrices, NULL, corners[span->corner],
                                0, 0, FALSE, ndsFighterPreviewNoLocal) == FALSE)
    {
        return FALSE;
    }
    for (i = 0u; i < slot->root_count; i++)
    {
        if (slot->under[i] != NDS_FIGHTER_PREVIEW_NONE)
        {
            memcpy(slot->matrices[i], slot->matrices[slot->under[i]],
                   12u * sizeof(u32));
        }
        if (slot->roots[i]->shines != 0u)
        {
            ndsFighterPreviewReflect(span, slot->roots[i], slot->matrices[i]);
        }
    }
    return TRUE;
}

static void ndsFighterPreviewDrawSlot(u32 index, GObj *fighter_gobj)
{
    NDSFighterPreviewSlot *const slot = &sPreviews.slots[index];
    const NDSFighterPreviewSpan *const span = sPreviews.kept[slot->row].span;
    const FTStruct *const fp = ftGetStruct(fighter_gobj);
    DObj *const top = DObjGetStruct(fighter_gobj);
    const u32 costume = ndsFighterPreviewCostumeOf(span, fp->costume);
    const u32 look = ndsFighterPreviewLook(span, fp, top);
    const u32 tint = ndsFighterColorModulate(fp);
    u32 *const list = ndsFighterPreviewList(index);
    s32 shaded = (tint == slot->tint) ? TRUE : FALSE;

    if (costume != slot->costume)
    {
        ndsFighterPreviewWear(slot, costume);
    }
    if ((slot->words == 0u) || (look != slot->look))
    {
        slot->words = 0u;
        if ((ndsFighterPreviewCollect(slot, fp, top) == FALSE) ||
            (ndsFighterPreviewCompose(index, span, fp) == FALSE))
        {
            return;
        }
        slot->look = look;
        shaded = FALSE;
    }
    if (shaded == FALSE)
    {
        ndsFighterPreviewShade(index, span, tint);
    }
    if (ndsFighterPreviewPose(slot, span) == FALSE)
    {
        slot->words = 0u;
        return;
    }
    DC_FlushRange(list, slot->words * 4u);
    ndsGxsCall(list, slot->words);
    sPreviews.drawn = TRUE;
}

void ndsFighterPreviewLeave(void)
{
    u32 i;
    u32 k;

    for (i = 0u; i < NDS_FIGHTER_PREVIEW_SLOTS; i++)
    {
        NDSFighterPreviewSlot *const slot = &sPreviews.slots[i];
        u32 to = 0u;
        u32 bytes;
        u32 done;

        if ((slot->row == NDS_FIGHTER_PREVIEW_NONE) ||
            (slot->texels < NDS_FIGHTER_PREVIEW_BANK_BYTES))
        {
            continue;
        }
        /* The first room between those shown: four of them leave some. */
        bytes = sPreviews.rows[slot->row].texel_bytes;
        for (k = 0u; k < NDS_FIGHTER_PREVIEW_SLOTS;)
        {
            const NDSFighterPreviewSlot *const other = &sPreviews.slots[k++];
            const u32 end = (other->row == NDS_FIGHTER_PREVIEW_NONE) ? 0u :
                other->texels + sPreviews.rows[other->row].texel_bytes;

            if ((end > to) && (other->texels < (to + bytes)))
            {
                to = end;
                k = 0u;
            }
        }
        for (done = 0u; done < bytes;)
        {
            const u32 part = ndsTexturePlace(
                to + done, (const u8 *)VRAM_A + slot->texels + done,
                bytes - done, sPreviews.drawn);

            if (part == 0u)
            {
                swiWaitForVBlank();
            }
            done += part;
        }
        slot->texels = to;
        slot->words = 0u;
    }
}

void ndsFighterPreviewDraw(GObj *const fighters[NDS_FIGHTER_PREVIEW_SLOTS])
{
    u32 banks = 0u;
    u32 i;

    /* The flush waits for the last list, and nothing trusts what the engine
     * holds after it. */
    ndsRendererHardwareForeignFrame();
    ndsGxsSetControl(GL_TEXTURE_2D | GL_BLEND | GL_ANTIALIAS);
    ndsGxs1(NDS_GX_CMD_VIEWPORT, (255u << 16) | (191u << 24));
    sPreviews.drawn = FALSE;
    for (i = 0u; i < NDS_FIGHTER_PREVIEW_SLOTS; i++)
    {
        if ((fighters[i] != NULL) &&
            (sPreviews.slots[i].row != NDS_FIGHTER_PREVIEW_NONE))
        {
            ndsFighterPreviewDrawSlot(i, fighters[i]);
            /* A fighter's lie in one bank (bake, the generator). */
            banks |= 1u << (sPreviews.slots[i].texels /
                            NDS_FIGHTER_PREVIEW_BANK_BYTES);
        }
    }
    ndsPlatformSetForeignTextureBanks(banks);
    gNdsFighterPreviewDraws++;
}

/* ---- the screen --------------------------------------------------------- */

void ndsFighterPreviewOpen(void)
{
    const NDSFighterPreviewHeader *const header = &sPreviews.head.header;
    u32 i;

    ndsFighterPreviewClose();
    memset(&sPreviews, 0, sizeof(sPreviews));
    gNdsFighterPreviewLentBytes = 0u;
    sPreviews.reading = NDS_FIGHTER_PREVIEW_NONE;
    for (i = 0u; i < NDS_FIGHTER_PREVIEW_SLOTS; i++)
    {
        sPreviews.slots[i].row = NDS_FIGHTER_PREVIEW_NONE;
        sPreviews.slots[i].want = NDS_FIGHTER_PREVIEW_NONE;
    }
    for (i = 0u; i < NDS_FIGHTER_PREVIEW_ROWS; i++)
    {
        sPreviews.kept[i].steps = 255u;
    }
    gNdsFighterPreviewClip = ndsFighterPreviewClip;
    /* The last battle's lists, and its textures by whoever holds them. */
    ndsRendererFighterPacketInvalidateAll();
    ndsIFCommonNativeOamReleaseCloudTextures();
    ndsRendererHardwareDiscardParticleAtlas();
    ndsRendererHardwareResetSceneTextureVram();
    if (ndsRelocAssetStreamOpen(&sPreviews.file, NDS_FIGHTER_PREVIEW_PATH) ==
        FALSE)
    {
        gNdsFighterPreviewFails++;
        return;
    }
    sPreviews.open = TRUE;
    if ((ndsRelocAssetStreamRead(&sPreviews.file, 0u, sPreviews.head.bytes,
                                 sizeof(sPreviews.head.bytes)) == FALSE) ||
        (header->magic != NDS_FIGHTER_PREVIEW_MAGIC) ||
        (header->version != NDS_FIGHTER_PREVIEW_VERSION) ||
        (header->rows > NDS_FIGHTER_PREVIEW_ROWS) ||
        ((sizeof(*header) + (header->rows * sizeof(NDSFighterPreviewRow)) +
          (NDS_FIGHTER_PREVIEW_CORNERS * NDS_FIGHTER_PREVIEW_HEAD_WORDS *
           4u)) > sizeof(sPreviews.head.bytes)))
    {
        gNdsFighterPreviewFails++;
        return;
    }
    sPreviews.rows = (const NDSFighterPreviewRow *)(const void *)(header + 1);
    sPreviews.heads = (const u32 *)(const void *)&sPreviews.rows[header->rows];
    sPreviews.row_count = header->rows;
    ndsFighterPreviewLend(
        (u8 *)(void *)&gSYFramebufferSets[0][0][0] +
            NDS_FIGHTER_PREVIEW_LISTS_BYTES,
        sizeof(gSYFramebufferSets) - NDS_FIGHTER_PREVIEW_LISTS_BYTES);
}

void ndsFighterPreviewClose(void)
{
    gNdsFighterPreviewClip = NULL;
    if (sPreviews.open == FALSE)
    {
        return;
    }
    /* The hold has its picture of the last frame. */
    ndsPlatformSetForeignTextureBanks(0u);
    /* What is still on its way lands in memory that is somebody else's next. */
    ndsCardReadStop(&sPreviews.read);
    ndsRelocAssetStreamClose(&sPreviews.file);
    sPreviews.reading = NDS_FIGHTER_PREVIEW_NONE;
    sPreviews.row_count = 0u;
    sPreviews.open = FALSE;
}
