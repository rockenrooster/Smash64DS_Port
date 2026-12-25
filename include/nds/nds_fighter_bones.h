/* The bones that an electric hit shows for a few ticks (colanim.skeleton_id): finished
 * lists, a fighter's in a span of nitro:/fighters/bones.bin
 * (scripts/fighters/generate_fighter_bones.py, whose docstring has the layout).
 *
 * The hit's script goes by the fighter alone, as on the N64: it makes the sparks, and
 * those draw random numbers, so every console of a match must run the same one
 * (ftParamCheckSetSkeletonColAnimID). What is loaded may differ from console to console,
 * and only the drawing goes by that (src/port/renderer_fighter_bones.c). */
#ifndef NDS_FIGHTER_BONES_H
#define NDS_FIGHTER_BONES_H

#include <PR/ultratypes.h>

#define NDS_BONES_PATH "nitro:/fighters/bones.bin"
/* The generator's bounds. */
#define NDS_BONES_SETS 2u
#define NDS_BONES_ROOTS 24u
#define NDS_BONES_PICTURES 8u
#define NDS_BONES_PROJECTION_WORD 2u    /* of every list */
#define NDS_BONES_CONTENT 0x40u         /* a content's key is this plus its number */

/* Which span is whose: NDS_FIGHTER_BONES_ROWS in nds_fighter_bones.generated.h. */
typedef struct NDSBonesRow
{
    u8 key;
    u8 sets;
    u16 bytes;
    u32 at;
} NDSBonesRow;

typedef struct NDSBonesRoot
{
    u8 joint;
    u8 pad;
    u16 word;                   /* its MTX_LOAD_4x3's first */
} NDSBonesRoot;

typedef struct NDSBonesTexture
{
    u16 word;                   /* its TEXIMAGE_PARAM, PLTT_BASE follows */
    u8 picture;
    u8 sampler;                 /* TEXIMAGE_PARAM's bits 16-19 */
} NDSBonesTexture;

typedef struct NDSBonesColour
{
    u16 word;                   /* a COLOR's or a DIF_AMB's */
    u16 row;
} NDSBonesColour;

#define NDS_BONES_PICTURE_CLEAR 0x80u   /* the first colour is */
#define NDS_BONES_PICTURE_WORN 0x40u    /* each costume has a palette, one behind another */
typedef struct NDSBonesPicture
{
    u8 width;                   /* 8 << width */
    u8 height;
    u8 format;                  /* TEXIMAGE_PARAM's: 3 sixteen colours, 1 A3I5 */
    u8 colours;                 /* and the two above */
    u16 texels;
    u16 palette;
} NDSBonesPicture;

typedef struct NDSBonesSet
{
    u16 words_at;               /* a cache line */
    u16 words;
    u16 roots_at;
    u16 textures_at;
    u16 colours_at;
    u16 triangles;
    u16 light;                  /* LIGHT_VECTOR's word; 0: nothing of it is lit */
    u16 colours;
    u8 roots;
    u8 textures;
    u8 corner;                  /* 0 VTX_10 in units, 1 in halves, 2 VTX_16 */
    u8 pad;
} NDSBonesSet;

/* Places are bytes from the span's start. */
typedef struct NDSBonesSpan
{
    u8 sets;
    u8 pictures;
    u8 costumes;
    u8 colour_rows;
    u8 costume_ids[8];
    u16 pictures_at;
    u16 palettes_at;
    u16 colours_at;             /* a row of words a costume */
    u16 pad;
    NDSBonesSet set[NDS_BONES_SETS];
} NDSBonesSpan;

_Static_assert((sizeof(NDSBonesRow) == 8u) && (sizeof(NDSBonesPicture) == 8u) &&
               (sizeof(NDSBonesSet) == 20u) && (sizeof(NDSBonesSpan) == 60u),
               "the layouts of generate_fighter_bones.py");

/* A battle is prepared, its large allocations are made: room for the bones of its
 * fighters, where the match has it. Then, last of all, they load. */
void ndsFtrBonesTakeRoom(void);
void ndsFtrBonesPrepareMatch(void);
/* A fighter has been made in this place. */
void ndsFtrBonesNoteFighter(u32 slot);

/* The renderer's half (src/nds/nds_renderer_native_bones.c). A picture into texture
 * memory for the rest of the scene, with as many palettes as it has, and its two words;
 * FALSE, and nothing taken, where there is no room beside what the match may still
 * want. */
s32 ndsRendererBonesPicture(const NDSBonesPicture *picture, const void *texels,
                            const u16 *palette, u32 palettes, u32 *teximage, u32 *pltt);
/* A list's projection from the camera's, for its corner form; and the word of a light
 * that comes from there. */
struct NDSRendererMatrix20p12;
void ndsRendererBonesProjection(u32 *words, const struct NDSRendererMatrix20p12 *projection,
                                u32 corner);
u32 ndsRendererBonesLight(s32 x, s32 y, s32 z);
/* A finished list, already written back to memory. */
void ndsRendererBonesSend(const u32 *words, u32 count, u32 triangles);

#endif
