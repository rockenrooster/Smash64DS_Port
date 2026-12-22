/* The stage select's 3D previews.
 *
 * mnMapsMakePreview (mnmaps.c:1100) loads a stage when the cursor lands on it.
 * Here every offered stage is one span of nitro:/menus/stage_previews.bin,
 * baked whole by scripts/stages/generate_stage_previews.py, whose docstring
 * has the layout: finished textures with places of their own in texture
 * memory, and one constant list of geometry commands. Drawing a stage is the
 * camera's matrix and one DMA, so the cursor can go where it likes.
 *
 * The spans are read ahead of the cursor, nearest cell first, with the panel
 * and plaque pictures of each cell. All of them fit the screen's heap; after
 * about a second nothing on this screen waits for the card. */
#include <nds.h>
#include <string.h>

#include <ssb_types.h>
#include <nds/nds_card_read.h>
#include <nds/nds_gx_stream.h>
#include <nds/nds_hwmath_unit.h>
#include <nds/nds_platform.h>
#include <nds/nds_reloc_assets.h>
#include <nds/nds_renderer.h>
#include <nds/nds_stage_preview.h>
#include <nds/nds_ui_kit.h>
#if NDS_PLAYTEST_LINES
#include <nds/nds_menu_shell.h>
#endif

#define NDS_STAGE_PREVIEW_PATH "nitro:/menus/stage_previews.bin"
#define NDS_STAGE_PREVIEW_MAGIC 0x31565053u /* SPV1 */
#define NDS_STAGE_PREVIEW_VERSION 1u
/* The generator's bounds: the header, rows and palettes; the grid. */
#define NDS_STAGE_PREVIEW_HEAD_BYTES 1024u
#define NDS_STAGE_PREVIEW_ROWS 16u
#define NDS_STAGE_PREVIEW_CELLS 18u
/* A read's worth of textures, and the most one frame puts in place. */
#define NDS_STAGE_PREVIEW_STAGING (16u * 1024u)
/* What the screen's heap keeps free. */
#define NDS_STAGE_PREVIEW_HEAP_KEEP (32u * 1024u)
/* mnMapsPreviewCameraThreadUpdate (mnmaps.c:1319): the target goes 40 units
 * up and down, two degrees a tic. */
#define NDS_STAGE_PREVIEW_BOB 40
#define NDS_STAGE_PREVIEW_BOB_TICS 180u

typedef struct NDSStagePreviewHeader
{
    u32 magic;
    u32 version;
    u32 rows;
    u32 palette_bytes;  /* after the rows */
    s32 projection[4];  /* elements 0, 5, 10 and 14, Q12 */
    u32 word_bytes;     /* all stages', whole lines */
} NDSStagePreviewHeader;

/* A stage's row. The camera stands still but for the bob, so everything of
 * its frame that does not tip with the target's height is baked: `side` is
 * the horizontal direction to the eye (x, z), `reach` the eye's horizontal
 * distance from the target, `drop` its height over it, `along` the eye's
 * place along `side`, `right` along the view's right. Units Q8, directions
 * Q28. */
typedef struct NDSStagePreviewRow
{
    s32 gkind;
    u32 offset;         /* of its span: the textures, then the words */
    u32 texture_bytes;
    u32 texture_place;  /* in banks A and B */
    u32 words;
    u32 unit;           /* a position's step in world units, Q16 */
    s32 side[2];
    s32 reach;
    s32 drop;
    s32 along;
    s32 height;         /* the eye's */
    s32 right;
} NDSStagePreviewRow;

_Static_assert(sizeof(NDSStagePreviewHeader) == 36, "stage preview header ABI");
_Static_assert(sizeof(NDSStagePreviewRow) == 52, "stage preview row ABI");

extern struct SYMallocRegion gSYTaskmanGeneralHeap;
void *syTaskmanMalloc(size_t size, u32 alignment);
s32 ndsSyMallocWouldFit(const struct SYMallocRegion *bp, size_t size,
                        u32 alignment);
extern void ndsIFCommonNativeOamReleaseCloudTextures(void);
extern void ndsRendererHardwareDiscardParticleAtlas(void);
extern void ndsRendererHardwareResetSceneTextureVram(void);

/* What a cell lacks, in the order it is read: the pictures, which the panel
 * shows at once, then its model. */
enum
{
    NDS_STAGE_PREVIEW_PANEL,
    NDS_STAGE_PREVIEW_PLAQUE,
    NDS_STAGE_PREVIEW_TEXTURES,
    NDS_STAGE_PREVIEW_WORDS,
    NDS_STAGE_PREVIEW_NOTHING
};

typedef struct NDSStagePreviewPicture
{
    u8 *bytes;          /* NULL: no room */
    u8 landed;
} NDSStagePreviewPicture;

static struct
{
    NdsCardRead read;
    union
    {
        u8 bytes[NDS_STAGE_PREVIEW_HEAD_BYTES];
        NDSStagePreviewHeader header;
    } head;
    NdsRelocAssetStream file;
    NdsRelocAssetStream surfaces;
    const NDSStagePreviewRow *rows;
    u32 row_count;
    s32 drop;                   /* the visit's (ndsStagePreviewInit) */
    u8 *staging;                /* textures on their way to their place */
    u32 staged;                 /* the bytes in it that wait for it */
    u32 placed[NDS_STAGE_PREVIEW_ROWS]; /* texture bytes that are there */
    u32 *words[NDS_STAGE_PREVIEW_ROWS];
    u8 ready[NDS_STAGE_PREVIEW_ROWS];
    NdsStagePreviewCell cells[NDS_STAGE_PREVIEW_CELLS];
    NDSStagePreviewPicture pictures[NDS_STAGE_PREVIEW_CELLS][2];
    u32 cell_count;
    u32 columns;
    u32 cursor;
    u32 reading;                /* what of which cell */
    u32 reading_cell;
    u32 bob;
    u32 drawn;                  /* the frame on screen has a model */
    u32 active;
#if NDS_PLAYTEST_LINES
    u32 wait_from;
#endif
} sView;

/* For the probes: the stage last drawn, the frames drawn, spans and pictures
 * read, and the bytes this screen's reads take of its heap. */
__attribute__((used)) volatile s32 gNdsStagePreviewShownGkind = -1;
__attribute__((used)) volatile u32 gNdsStagePreviewDraws;
__attribute__((used)) volatile u32 gNdsStagePreviewReads;
__attribute__((used)) volatile u32 gNdsStagePreviewFails;
__attribute__((used)) volatile u32 gNdsStagePreviewHeapBytes;

static u8 *ndsStagePreviewAlloc(u32 bytes)
{
    bytes = (bytes + 31u) & ~31u;
    if (ndsSyMallocWouldFit(&gSYTaskmanGeneralHeap,
                            bytes + NDS_STAGE_PREVIEW_HEAP_KEEP, 32u) == FALSE)
    {
        return NULL;
    }
    gNdsStagePreviewHeapBytes += bytes;
    return syTaskmanMalloc(bytes, 32u);
}

static u32 ndsStagePreviewRowOf(u32 cell)
{
    u32 i;

    for (i = 0u; (i < sView.row_count) && (cell < sView.cell_count); i++)
    {
        if (sView.rows[i].gkind == sView.cells[cell].gkind)
        {
            return i;
        }
    }
    return NDS_STAGE_PREVIEW_ROWS;
}

/* Steps from the cursor to a cell; a row's ends meet
 * (ndsMenuShellSssStepRow). */
static u32 ndsStagePreviewSteps(u32 cell)
{
    const s32 columns = (s32)sView.columns;
    s32 x = (s32)(cell % sView.columns) - (s32)(sView.cursor % sView.columns);
    s32 y = (s32)(cell / sView.columns) - (s32)(sView.cursor / sView.columns);

    x = (x < 0) ? -x : x;
    y = (y < 0) ? -y : y;
    return (u32)(((x * 2) > columns) ? (columns - x) : x) + (u32)y;
}

static u32 ndsStagePreviewMissing(u32 cell)
{
    const u32 row = ndsStagePreviewRowOf(cell);
    u32 i;

    for (i = 0u; i < 2u; i++)
    {
        if ((sView.pictures[cell][i].bytes != NULL) &&
            (sView.pictures[cell][i].landed == FALSE))
        {
            return NDS_STAGE_PREVIEW_PANEL + i;
        }
    }
    if ((row == NDS_STAGE_PREVIEW_ROWS) || (sView.words[row] == NULL) ||
        (sView.ready[row] != FALSE))
    {
        return NDS_STAGE_PREVIEW_NOTHING;
    }
    return (sView.placed[row] < sView.rows[row].texture_bytes) ?
        NDS_STAGE_PREVIEW_TEXTURES : NDS_STAGE_PREVIEW_WORDS;
}

/* Starts the next read: what the nearest cell with something missing lacks
 * first. */
static void ndsStagePreviewReadNext(void)
{
    const NDSStagePreviewRow *r;
    u32 best = NDS_STAGE_PREVIEW_CELLS;
    u32 best_steps = 0xffffffffu;
    u32 row;
    u32 cell;

    for (cell = 0u; cell < sView.cell_count; cell++)
    {
        const u32 steps = ndsStagePreviewSteps(cell);

        if ((steps < best_steps) &&
            (ndsStagePreviewMissing(cell) != NDS_STAGE_PREVIEW_NOTHING))
        {
            best = cell;
            best_steps = steps;
        }
    }
    if (best == NDS_STAGE_PREVIEW_CELLS)
    {
        return;
    }
    sView.reading = ndsStagePreviewMissing(best);
    sView.reading_cell = best;
    if (sView.reading < NDS_STAGE_PREVIEW_TEXTURES)
    {
        u32 offset = 0u;
        const u32 bytes = ndsUiKitSurfaceSpan(
            sView.cells[best].surfaces[sView.reading], &offset);

        ndsCardReadStart(&sView.read, &sView.surfaces, offset,
                         sView.pictures[best][sView.reading].bytes, bytes,
                         FALSE);
        return;
    }
    row = ndsStagePreviewRowOf(best);
    r = &sView.rows[row];
    if (sView.reading == NDS_STAGE_PREVIEW_TEXTURES)
    {
        const u32 left = r->texture_bytes - sView.placed[row];

        sView.staged = (left < NDS_STAGE_PREVIEW_STAGING) ? left :
            NDS_STAGE_PREVIEW_STAGING;
        ndsCardReadStart(&sView.read, &sView.file,
                         r->offset + sView.placed[row], sView.staging,
                         sView.staged, FALSE);
    }
    else
    {
        ndsCardReadStart(&sView.read, &sView.file,
                         r->offset + r->texture_bytes, sView.words[row],
                         r->words * 4u, FALSE);
    }
}

/* The engine draws from banks A and B from line 214 on, and this screen's
 * models begin below line 80: a bank may be away until the lines above them
 * are out (it draws 48 lines ahead at most, and a part takes about ten). */
static s32 ndsStagePreviewBanksFree(void)
{
    const u32 line = REG_VCOUNT;

    return ((line >= 192u) || (line < 16u)) ? TRUE : FALSE;
}

static void ndsStagePreviewPlaceTextures(u32 row)
{
    vramSetBankA(VRAM_A_LCD);
    vramSetBankB(VRAM_B_LCD);
    dmaCopyWords(3, sView.staging, (u8 *)VRAM_A +
                     sView.rows[row].texture_place + sView.placed[row],
                 sView.staged);
    vramSetBankA(VRAM_A_TEXTURE);
    vramSetBankB(VRAM_B_TEXTURE);
    sView.placed[row] += sView.staged;
}

/* What landed goes where it belongs, and the next read starts. `now`: behind
 * the screen's entry, where nothing is drawn. */
static void ndsStagePreviewService(s32 now)
{
    const u32 row = ndsStagePreviewRowOf(sView.reading_cell);

    if (sView.reading != NDS_STAGE_PREVIEW_NOTHING)
    {
        const s32 landed = ndsCardReadPoll(&sView.read);

        if ((landed == 0) ||
            ((landed > 0) && (sView.reading == NDS_STAGE_PREVIEW_TEXTURES) &&
             (now == FALSE) && (ndsStagePreviewBanksFree() == FALSE)))
        {
            return;
        }
        gNdsStagePreviewReads++;
        if (landed < 0)
        {
            gNdsStagePreviewFails++;
        }
        if (sView.reading < NDS_STAGE_PREVIEW_TEXTURES)
        {
            NDSStagePreviewPicture *picture =
                &sView.pictures[sView.reading_cell][sView.reading];

            /* One the card did not give is the kit's to read. */
            picture->bytes = (landed > 0) ? picture->bytes : NULL;
            picture->landed = TRUE;
        }
        else if (landed < 0)
        {
            sView.words[row] = NULL;
        }
        else if (sView.reading == NDS_STAGE_PREVIEW_TEXTURES)
        {
            ndsStagePreviewPlaceTextures(row);
        }
        else
        {
            sView.ready[row] = TRUE;
        }
        sView.reading = NDS_STAGE_PREVIEW_NOTHING;
    }
    ndsStagePreviewReadNext();
    if (sView.reading != NDS_STAGE_PREVIEW_NOTHING)
    {
        (void)ndsCardReadPoll(&sView.read);
    }
}

/* A projection's Q12 element times a direction's Q28 one, in the list's
 * positions: they are 4.12 numbers of `unit` steps, and the camera works in
 * world units over 256. */
static s32 ndsStagePreviewAxis(s32 element, s32 direction, u32 unit)
{
    return (s32)(((((s64)element * direction) >> 8) * unit +
                  ((s64)1 << 31)) >> 32);
}

/* The same of a distance (Q8), in world units over 256. */
static s32 ndsStagePreviewPlace(s32 element, s32 distance)
{
    return (s32)((((s64)element * distance) + (1 << 15)) >> 16);
}

static s32 ndsStagePreviewTurn(s32 distance, s32 direction)
{
    return (s32)(((s64)distance * direction) >> 28);
}

static void ndsStagePreviewSendCamera(const NDSStagePreviewRow *r)
{
    const s32 *const p = sView.head.header.projection;
    const s32 bob = (sinLerp((s16)((sView.bob * 2u * 32768u) / 360u)) *
                     NDS_STAGE_PREVIEW_BOB) >> 4;
    const s64 drop = sView.drop - bob;
    const s64 span = ndsHwMathSqrt64Fast((u64)((drop * drop) +
                                               ((s64)r->reach * r->reach)));
    /* The view's tip: sine and cosine. */
    const s32 tip = (s32)ndsHwMathDivideFast(drop << 28, span);
    const s32 flat = (s32)ndsHwMathDivideFast((s64)r->reach << 28, span);
    const s32 up = ndsStagePreviewTurn(r->along, tip) -
        ndsStagePreviewTurn(r->height, flat);
    const s32 depth = ndsStagePreviewTurn(r->along, flat) +
        ndsStagePreviewTurn(r->height, tip);
    /* The view's right, up and back, a world axis a row. */
    const s32 axes[3][3] = {
        { r->side[1], -ndsStagePreviewTurn(r->side[0], tip),
          ndsStagePreviewTurn(r->side[0], flat) },
        { 0, flat, tip },
        { -r->side[0], -ndsStagePreviewTurn(r->side[1], tip),
          ndsStagePreviewTurn(r->side[1], flat) }
    };
    u32 matrix[16];
    u32 i;

    for (i = 0u; i < 3u; i++)
    {
        matrix[i * 4u] = (u32)ndsStagePreviewAxis(p[0], axes[i][0], r->unit);
        matrix[(i * 4u) + 1u] =
            (u32)ndsStagePreviewAxis(p[1], axes[i][1], r->unit);
        matrix[(i * 4u) + 2u] =
            (u32)ndsStagePreviewAxis(p[2], axes[i][2], r->unit);
        matrix[(i * 4u) + 3u] =
            (u32)ndsStagePreviewAxis(-(1 << 12), axes[i][2], r->unit);
    }
    matrix[12] = (u32)ndsStagePreviewPlace(p[0], r->right);
    matrix[13] = (u32)ndsStagePreviewPlace(p[1], up);
    matrix[14] = (u32)(ndsStagePreviewPlace(p[2], -depth) + (p[3] >> 8));
    matrix[15] = (u32)ndsStagePreviewPlace(1 << 12, depth);
    ndsGxs1(NDS_GX_CMD_VIEWPORT, (255u << 16) | (191u << 24));
    ndsGxs1(NDS_GX_CMD_MTX_MODE, GL_PROJECTION);
    ndsGxs1(NDS_GX_CMD_MTX_IDENTITY, 0u);
    ndsGxs1(NDS_GX_CMD_MTX_MODE, GL_POSITION);
    ndsGxsWords(NDS_GX_CMD_MTX_LOAD4X4, matrix, 16u);
}

static void ndsStagePreviewDraw(u32 row)
{
    const NDSStagePreviewRow *const r = &sView.rows[row];

    /* The flush waits for the DMA and nothing trusts what the engine holds. */
    ndsRendererHardwareForeignFrame();
    ndsGxsSetControl((ndsGxsControl() & ~(u32)(GL_ALPHA_TEST | GL_FOG)) |
                     GL_TEXTURE_2D | GL_BLEND);
    ndsStagePreviewSendCamera(r);
    ndsGxsCall(sView.words[row], r->words);
    /* A stage's textures lie in one bank (Memory.place, the generator). */
    ndsPlatformSetForeignTextureBanks(1u << (r->texture_place >> 17));
    gNdsStagePreviewShownGkind = r->gkind;
    gNdsStagePreviewDraws++;
}

void ndsStagePreviewInit(const NdsStagePreviewCell *cells, u32 count,
                         u32 columns, u32 cursor)
{
    const NDSStagePreviewHeader *const header = &sView.head.header;
    u32 steps;
    u32 i;

    memset(&sView, 0, sizeof(sView));
    gNdsStagePreviewHeapBytes = 0u;
    gNdsStagePreviewShownGkind = -1;
    if ((cells == NULL) || (count > NDS_STAGE_PREVIEW_CELLS) || (columns == 0u))
    {
        return;
    }
    /* The last battle's own owners (its particle atlas, the HUD's cloud
     * atlases) let go of banks A and B, and libnds of every name in them:
     * the previews' places are their own. */
    ndsIFCommonNativeOamReleaseCloudTextures();
    ndsRendererHardwareDiscardParticleAtlas();
    ndsRendererHardwareResetSceneTextureVram();
    if ((ndsRelocAssetStreamOpen(&sView.file, NDS_STAGE_PREVIEW_PATH) ==
         FALSE) ||
        (ndsRelocAssetStreamRead(&sView.file, 0u, sView.head.bytes,
                                 sizeof(sView.head.bytes)) == FALSE) ||
        (header->magic != NDS_STAGE_PREVIEW_MAGIC) ||
        (header->version != NDS_STAGE_PREVIEW_VERSION) ||
        (header->rows > NDS_STAGE_PREVIEW_ROWS) ||
        ((sizeof(*header) + (header->rows * sizeof(NDSStagePreviewRow)) +
          header->palette_bytes) > sizeof(sView.head.bytes)))
    {
        gNdsStagePreviewFails++;
    }
    else
    {
        u8 *words;

        sView.rows = (const NDSStagePreviewRow *)(const void *)(header + 1);
        sView.staging = ndsStagePreviewAlloc(NDS_STAGE_PREVIEW_STAGING);
        words = ndsStagePreviewAlloc(header->word_bytes);
        sView.row_count = ((sView.staging != NULL) && (words != NULL)) ?
            header->rows : 0u;
        for (i = 0u; i < sView.row_count; i++)
        {
            sView.words[i] = (u32 *)(void *)words;
            words += ((sView.rows[i].words * 4u) + 31u) & ~31u;
        }
        vramSetBankF(VRAM_F_LCD);
        for (i = 0u; i < (header->palette_bytes / 2u); i++)
        {
            VRAM_F[i] = ((const u16 *)(const void *)
                &sView.rows[header->rows])[i];
        }
        vramSetBankF(VRAM_F_TEX_PALETTE_SLOT0);
    }
    if (ndsRelocAssetStreamOpen(&sView.surfaces, NDS_UI_KIT_SURFACE_PATH) ==
        FALSE)
    {
        sView.surfaces.size = 0u;
    }
    memcpy(sView.cells, cells, count * sizeof(cells[0]));
    sView.cell_count = count;
    sView.columns = columns;
    sView.cursor = cursor;
    sView.reading = NDS_STAGE_PREVIEW_NOTHING;
    if (sView.row_count != 0u)
    {
        /* The source's camera thread takes the target's height once, as the
         * screen opens, and writes it back every tic: a stage picked later is
         * seen at the first one's. RANDOM has the first row's, Peach's
         * Castle's (mnmaps.c:1302). */
        const u32 row = ndsStagePreviewRowOf(cursor);

        sView.drop = sView.rows[(row < NDS_STAGE_PREVIEW_ROWS) ? row : 0u].drop;
    }
    /* Room for the pictures, the nearest cells' first: with every stage
     * offered it is all of them. */
    for (steps = 0u; steps < NDS_STAGE_PREVIEW_CELLS; steps++)
    {
        for (i = 0u; i < (count * 2u); i++)
        {
            u32 offset;
            const u32 bytes = ndsUiKitSurfaceSpan(
                cells[i / 2u].surfaces[i & 1u], &offset);

            if ((ndsStagePreviewSteps(i / 2u) == steps) && (bytes != 0u) &&
                (sView.surfaces.size != 0u))
            {
                sView.pictures[i / 2u][i & 1u].bytes =
                    ndsStagePreviewAlloc(bytes);
            }
        }
    }
    sView.active = TRUE;
    /* The cursor's cell is there when the screen opens. */
    while (ndsStagePreviewMissing(cursor) != NDS_STAGE_PREVIEW_NOTHING)
    {
        ndsStagePreviewService(TRUE);
    }
}

void ndsStagePreviewMove(u32 cursor)
{
    sView.cursor = cursor;
#if NDS_PLAYTEST_LINES
    sView.wait_from = (ndsStagePreviewRowOf(cursor) < NDS_STAGE_PREVIEW_ROWS) ?
        (ndsPlatformVBlankCount() + 1u) : 0u;
#endif
}

void ndsStagePreviewFrame(void)
{
    u32 row;

    if (sView.active == FALSE)
    {
        return;
    }
    ndsStagePreviewService(FALSE);
    sView.bob = (sView.bob + 1u) % NDS_STAGE_PREVIEW_BOB_TICS;
    row = ndsStagePreviewRowOf(sView.cursor);
    if ((row < NDS_STAGE_PREVIEW_ROWS) && (sView.ready[row] != FALSE))
    {
        ndsStagePreviewDraw(row);
        sView.drawn = TRUE;
#if NDS_PLAYTEST_LINES
        if (sView.wait_from != 0u)
        {
            /* The next VBlank swaps it in. */
            ndsMenuShellPreviewWait(ndsPlatformVBlankCount() + 2u -
                                    sView.wait_from);
            sView.wait_from = 0u;
        }
#endif
    }
    else if (sView.drawn != FALSE)
    {
        /* RANDOM, or a model still on its way: an empty frame takes the last
         * one off, and BG0 stays on for the next. */
        ndsRendererHardwareForeignFrame();
        ndsPlatformSetForeignTextureBanks(0u);
        sView.drawn = FALSE;
        gNdsStagePreviewShownGkind = -1;
    }
}

const u8 *ndsStagePreviewSurface(u32 surface, s32 *pending)
{
    u32 i;

    *pending = FALSE;
    for (i = 0u; (sView.active != FALSE) && (i < (sView.cell_count * 2u)); i++)
    {
        const NDSStagePreviewPicture *picture = &sView.pictures[i / 2u][i & 1u];

        if ((sView.cells[i / 2u].surfaces[i & 1u] == surface) &&
            (picture->bytes != NULL))
        {
            if (picture->landed != FALSE)
            {
                return picture->bytes;
            }
            *pending = TRUE;
        }
    }
    return NULL;
}

void ndsStagePreviewExit(void)
{
    if (sView.active == FALSE)
    {
        return;
    }
    ndsCardReadStop(&sView.read);
    ndsRelocAssetStreamClose(&sView.file);
    ndsRelocAssetStreamClose(&sView.surfaces);
    sView.active = FALSE;
    /* The hold has its picture of the last frame. */
    ndsPlatformSetForeignTextureBanks(0u);
    ndsPlatformSet3DLayerEnabled(FALSE);
}
