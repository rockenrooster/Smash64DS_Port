/* The small hit effects that are one textured quad each: the orbs and the
 * sparks of a hard hit, the Star Rod's trail, the small shock and the fire
 * spark (ef/efmanager.c). Where their images lie in EFCommonEffects1 and 2,
 * how a sheet is made of them, and what turns a quad. No calls: the host test
 * (scripts/effects/test_effect_quads.py) runs it against the files. */
#ifndef NDS_EFFECT_QUADS_H
#define NDS_EFFECT_QUADS_H

#include <nds/nds_arm_fixed.h>
#include <nds/nds_hwmath_unit.h>

typedef enum NDSEffectQuadKind
{
    nNDSEffectQuadOrb,
    nNDSEffectQuadSpark,
    nNDSEffectQuadShock,
    nNDSEffectQuadFire,
    nNDSEffectQuadKindNum
} NDSEffectQuadKind;

/* A sheet is one 16-colour texture: the sparks' images, the orb's and the
 * shock's, the fire's. */
#define NDS_EFFECT_SHEETS 3u
#define NDS_EFFECT_SHEET_SPARK 0u
#define NDS_EFFECT_SHEET_SMALL 1u
#define NDS_EFFECT_SHEET_FIRE 2u
#define NDS_EFFECT_FILE1 83u        /* EFCommonEffects1 */
#define NDS_EFFECT_FILE2 84u        /* EFCommonEffects2 */
/* As far as the images reach in them. */
#define NDS_EFFECT_FILE1_BYTES 0x8ec0u
#define NDS_EFFECT_FILE2_BYTES 0x1ea0u

typedef struct NDSEffectSheetDesc
{
    u8 width;                       /* texels */
    u8 height;
    u16 palette;                    /* 16 colours of CI4 images, RGBA5551 */
} NDSEffectSheetDesc;

typedef struct NDSEffectQuadDesc
{
    u8 sheet;
    u8 file;
    u8 images;
    u8 line;                        /* bytes of a row in the file */
    u8 x;                           /* the first image's place on the sheet */
    u8 y;
    u8 width;                       /* an image, texels */
    u8 height;
    u8 row_shift;                   /* 1 << row_shift images in a row */
    u8 half_width;                  /* the source's quad, units */
    u8 half_height;
    u8 middle;                      /* its centre above its DObj's origin */
    u16 image[7];                   /* offsets in the file, by TEXID */
} NDSEffectQuadDesc;

static const NDSEffectSheetDesc dNDSEffectSheets[NDS_EFFECT_SHEETS] = {
    { 128u, 64u, 0x8068u },
    { 64u, 64u, 0x7de8u },          /* the orb's 7; the shock's greys are ours */
    { 64u, 64u, 0x1660u }
};

static const NDSEffectQuadDesc dNDSEffectQuads[nNDSEffectQuadKindNum] = {
    { 1u, NDS_EFFECT_FILE1, 1u, 8u, 32u, 32u, 8u, 8u, 0u, 16u, 16u, 0u,
      { 0x7e00u } },
    { 0u, NDS_EFFECT_FILE1, 7u, 16u, 0u, 0u, 32u, 32u, 2u, 73u, 73u, 0u,
      { 0x8cc0u, 0x8ab8u, 0x88b0u, 0x86a8u, 0x84a0u, 0x8298u, 0x8090u } },
    { 1u, NDS_EFFECT_FILE2, 5u, 64u, 0u, 0u, 32u, 16u, 1u, 90u, 60u, 0u,
      { 0x1028u, 0x0c20u, 0x0818u, 0x0410u, 0x0008u } },
    { NDS_EFFECT_SHEET_FIRE, NDS_EFFECT_FILE2, 4u, 16u, 0u, 0u, 32u, 32u, 1u,
      90u, 90u, 90u, { 0x1ca0u, 0x1a98u, 0x1890u, 0x1688u } }
};

/* The orb takes colours 0 to 6, the shock's greys (IA16, alpha 0 or 255) nine
 * steps from 7 on. */
#define NDS_EFFECT_SHOCK_COLOR 7u
#define NDS_EFFECT_SHOCK_STEPS 8u

/* A file in RAM has every word swapped: byte `at` of the source. */
static inline u8 ndsEffectFileByte(const u8 *file, u32 at)
{
    return file[at ^ 3u];
}

/* A sheet's 16 colours, BGR555. */
static inline void ndsEffectSheetPalette(u32 sheet, const u8 *file,
                                         u16 palette[16])
{
    const u32 from = dNDSEffectSheets[sheet].palette;
    u32 i;

    for (i = 0u; i < 16u; i++)
    {
        u32 color = ((u32)ndsEffectFileByte(file, from + (i * 2u)) << 8) |
                    ndsEffectFileByte(file, from + (i * 2u) + 1u);

        palette[i] = (u16)((color >> 11) | (((color >> 6) & 31u) << 5) |
                           (((color >> 1) & 31u) << 10));
    }
    if (sheet == dNDSEffectQuads[nNDSEffectQuadShock].sheet)
    {
        for (i = 0u; i <= NDS_EFFECT_SHOCK_STEPS; i++)
        {
            palette[NDS_EFFECT_SHOCK_COLOR + i] =
                (u16)((((i * 31u) + 4u) / NDS_EFFECT_SHOCK_STEPS) * 0x421u);
        }
    }
}

/* One kind's images on its sheet, two texels a byte, the left one low. */
static inline void ndsEffectSheetDraw(u32 kind, const u8 *file, u8 *sheet)
{
    const NDSEffectQuadDesc *desc = &dNDSEffectQuads[kind];
    const u32 pitch = dNDSEffectSheets[desc->sheet].width / 2u;
    u32 image;
    u32 row;
    u32 i;

    for (image = 0u; image < desc->images; image++)
    {
        const u32 column = image & ((1u << desc->row_shift) - 1u);
        u8 *out = &sheet[((desc->y + ((image >> desc->row_shift) *
                                      desc->height)) * pitch) +
                         ((desc->x + (column * desc->width)) / 2u)];

        for (row = 0u; row < desc->height; row++)
        {
            const u32 from = desc->image[image] + (row * desc->line);

            for (i = 0u; i < (desc->width / 2u); i++)
            {
                if (kind != nNDSEffectQuadShock)
                {
                    const u32 pair = ndsEffectFileByte(file, from + i);

                    out[i] = (u8)((pair >> 4) | (pair << 4));
                }
                else
                {
                    u32 pair = 0u;
                    u32 x;

                    for (x = 0u; x < 2u; x++)
                    {
                        const u32 at = from + (((i * 2u) + x) * 2u);

                        if (ndsEffectFileByte(file, at + 1u) >= 128u)
                        {
                            pair |= (NDS_EFFECT_SHOCK_COLOR +
                                     (((ndsEffectFileByte(file, at) *
                                        NDS_EFFECT_SHOCK_STEPS) + 128u) >> 8))
                                    << (x * 4u);
                        }
                    }
                    out[i] = (u8)pair;
                }
            }
            out += pitch;
        }
    }
}

/* The quad's own x and y axes in the plane it lies in, Q12. (Every number here
 * fits 32 bits: a DObj's scale is under 8, a place under 2^15 units off.) */
typedef struct NDSEffectQuadAxes
{
    s32 x[2];
    s32 y[2];
} NDSEffectQuadAxes;

/* One DObj deeper: its scale, then its turn, before all that is above it, as
 * lbCommonMatrixRotSca's rows (matrix kind 0x45) do for a turn about z only.
 * A scale or a turn the DObj's matrix kinds leave out is 1 or 0 there. */
NDS_ARM_FIXED_INLINE void ndsEffectQuadTurn(NDSEffectQuadAxes *axes,
                                            s32 sin_q15, s32 cos_q15,
                                            s32 scale_x_q12, s32 scale_y_q12)
{
    const NDSEffectQuadAxes above = *axes;
    const s32 xx = (scale_x_q12 * cos_q15) >> 15;
    const s32 xy = (scale_x_q12 * sin_q15) >> 15;
    const s32 yx = (scale_y_q12 * -sin_q15) >> 15;
    const s32 yy = (scale_y_q12 * cos_q15) >> 15;
    u32 i;

    for (i = 0u; i < 2u; i++)
    {
        axes->x[i] = ((xx * above.x[i]) + (xy * above.y[i])) >> 12;
        axes->y[i] = ((yx * above.x[i]) + (yy * above.y[i])) >> 12;
    }
}

/* A part of a whole, Q12. (Out of line: the division unit's registers are a
 * dozen instructions, and a plane asks four times.) */
static __attribute__((noinline, unused)) s32 ndsEffectQuadPart(s32 part,
                                                               s32 whole)
{
    return ndsHwMathDiv64(part * 4096, whole);
}

/* The plane of matrix kind 0x28 (the orbs, sparks and shocks): it faces the
 * camera's eye, its y axis as upright as that lets it. `sight` runs from the
 * eye to the quad, in units; two unit vectors of the world, Q12. */
NDS_ARM_FIXED_INLINE u32 ndsEffectQuadFacing(const s32 sight[3],
                                             s32 basis[2][3])
{
    const u32 ground = (u32)((sight[0] * sight[0]) + (sight[2] * sight[2]));
    const s32 flat = (s32)ndsHwMathSqrt64(ground);
    const s32 length = (s32)ndsHwMathSqrt64(
        ground + (u32)(sight[1] * sight[1]));
    s32 lean;

    if (flat == 0)
    {
        return FALSE;
    }
    lean = ndsEffectQuadPart(sight[1], length);
    basis[0][0] = ndsEffectQuadPart(-sight[2], flat);
    basis[0][1] = 0;
    basis[0][2] = ndsEffectQuadPart(sight[0], flat);
    basis[1][0] = -((lean * basis[0][2]) >> 12);
    basis[1][1] = ndsEffectQuadPart(flat, length);
    basis[1][2] = (lean * basis[0][0]) >> 12;
    return TRUE;
}

/* One quad as the renderer takes it: its centre and its two half sides in the
 * world, Q8. The image's rows run up `up`. */
typedef struct NDSEffectQuad
{
    s32 center_q8[3];
    s32 right_q8[3];
    s32 up_q8[3];
    u8 sheet;
    u8 x;
    u8 y;
    u8 width;
    u8 height;
} NDSEffectQuad;

/* The sides, the image and the centre of a quad with `axes` in the plane of
 * `basis` (two unit vectors, Q12); its centre comes in as its DObj's place. */
NDS_ARM_FIXED_INLINE void ndsEffectQuadShape(NDSEffectQuad *quad, u32 kind,
                                             u32 image,
                                             const NDSEffectQuadAxes *axes,
                                             const s32 basis[2][3])
{
    const NDSEffectQuadDesc *desc = &dNDSEffectQuads[kind];
    const u32 at = (image < desc->images) ? image : (desc->images - 1u);
    u32 i;

    for (i = 0u; i < 3u; i++)
    {
        const s32 y = ((axes->y[0] * basis[0][i]) +
                       (axes->y[1] * basis[1][i])) >> 12;

        quad->right_q8[i] = ((((axes->x[0] * basis[0][i]) +
                               (axes->x[1] * basis[1][i])) >> 12) *
                             (s32)desc->half_width) >> 4;
        quad->up_q8[i] = (y * (s32)desc->half_height) >> 4;
        quad->center_q8[i] += (y * (s32)desc->middle) >> 4;
    }
    quad->sheet = desc->sheet;
    quad->x = (u8)(desc->x + ((at & ((1u << desc->row_shift) - 1u)) *
                              desc->width));
    quad->y = (u8)(desc->y + ((at >> desc->row_shift) * desc->height));
    quad->width = desc->width;
    quad->height = desc->height;
}

#endif
