/* A DObj's local matrix in the renderer's Q20.12, from its translation, angles
 * and scale: the bits that sys/matrix.c's syMatrixTra, syMatrixRotRpyR,
 * syMatrixTraRotRpyR and syMatrixTraRotRpyRSca, read back out of the N64's two
 * half matrices and rounded, come to (scripts/effects/test_dobj_local.py runs
 * both). Building those matrices to take them apart again was most of what an
 * item's or an effect's place in the world cost. */
#ifndef NDS_DOBJ_LOCAL_H
#define NDS_DOBJ_LOCAL_H

#include <nds/nds_collision_fixed.h>

extern u16 gSYSinTable[0x800];

#define NDS_DOBJ_LOCAL_TRA 1u
#define NDS_DOBJ_LOCAL_ROT 2u
#define NDS_DOBJ_LOCAL_SCA 4u

/* 16.16 to 20.12, halves away from zero (ndsRendererMtxLoadN64ToDS20p12). */
static inline __attribute__((always_inline)) s32 ndsDObjLocalQ12(s32 v)
{
    return (v >> 4) + (((v & 15) + 8 + (v >> 31)) >> 4);
}

/* (s32)(value * 2^shift) for shift <= 16, as the source's FTOFIX32 gives it:
 * toward zero, saturated, a NaN 0. */
static inline __attribute__((always_inline)) s32
ndsDObjLocalFix(f32 value, u32 shift)
{
    u32 bits;
    s32 right;
    s32 magnitude;

    __builtin_memcpy(&bits, &value, sizeof(bits));
    right = 158 - (s32)(((bits >> 23) & 0xFFu) + shift);
    if (right > 31)
    {
        return 0;
    }
    if (right <= 0)
    {
        return ((bits << 1) > 0xFF000000u) ? 0 :
            (((bits >> 31) != 0u) ? (s32)0x80000000 : 0x7FFFFFFF);
    }
    magnitude = (s32)(((bits << 8) | 0x80000000u) >> right);
    return ((bits >> 31) != 0u) ? -magnitude : magnitude;
}

static inline __attribute__((always_inline)) void
ndsDObjLocalSinCos(f32 angle, s32 *sin, s32 *cos)
{
    const u32 id = (u32)ndsCfxAngleIndex(angle);
    const u32 quarter = id + 0x400u;
    const s32 s = gSYSinTable[id & 0x7FFu];
    const s32 c = gSYSinTable[quarter & 0x7FFu];

    *sin = ((id & 0x800u) != 0u) ? -s : s;
    *cos = ((quarter & 0x800u) != 0u) ? -c : c;
}

/* `t`, `r` and `s`: three floats each; only those `parts` names are read. A
 * scale comes with a rotation. */
static void __attribute__((noinline, unused, target("arm")))
ndsDObjLocalBuild(const f32 *t, const f32 *r, const f32 *s, u32 parts,
                  s32 m[4][4])
{
    s32 cell[9];
    u32 i;

    if ((parts & NDS_DOBJ_LOCAL_ROT) != 0u)
    {
        s32 sinr, cosr, sinp, cosp, siny, cosy;
        s32 rp, cp;

        ndsDObjLocalSinCos(r[0], &sinr, &cosr);
        ndsDObjLocalSinCos(r[1], &sinp, &cosp);
        ndsDObjLocalSinCos(r[2], &siny, &cosy);
        rp = (sinr * sinp) >> 15;
        cp = (cosr * sinp) >> 15;
        cell[0] = (cosp * cosy) >> 14;
        cell[1] = (cosp * siny) >> 14;
        cell[2] = -sinp * 2;
        cell[3] = ((rp * cosy) >> 14) - ((cosr * siny) >> 14);
        cell[4] = ((rp * siny) >> 14) + ((cosr * cosy) >> 14);
        cell[5] = (sinr * cosp) >> 14;
        cell[6] = ((cp * cosy) >> 14) + ((sinr * siny) >> 14);
        cell[7] = ((cp * siny) >> 14) - ((sinr * cosy) >> 14);
        cell[8] = (cosr * cosp) >> 14;
        if ((parts & NDS_DOBJ_LOCAL_SCA) != 0u)
        {
            const s32 scalex = ndsDObjLocalFix(s[0], 8u);
            const s32 scaley = ndsDObjLocalFix(s[1], 8u);
            const s32 scalez = ndsDObjLocalFix(s[2], 8u);

            cell[0] = (s32)((u32)cell[0] * (u32)scalex) >> 8;
            cell[1] = (s32)((u32)cell[1] * (u32)scalex) >> 8;
            cell[2] = (s32)((u32)-sinp * (u32)scalex) >> 7;
            for (i = 3u; i < 6u; i++)
            {
                cell[i] = (s32)((u32)cell[i] * (u32)scaley) >> 8;
                cell[i + 3u] = (s32)((u32)cell[i + 3u] * (u32)scalez) >> 8;
            }
        }
    }
    else
    {
        for (i = 0u; i < 9u; i++)
        {
            cell[i] = ((i & 3u) == 0u) ? 0x10000 : 0;
        }
    }
    for (i = 0u; i < 3u; i++)
    {
        m[i][0] = ndsDObjLocalQ12(cell[(i * 3u) + 0u]);
        m[i][1] = ndsDObjLocalQ12(cell[(i * 3u) + 1u]);
        m[i][2] = ndsDObjLocalQ12(cell[(i * 3u) + 2u]);
        m[i][3] = 0;
        m[3][i] = ((parts & NDS_DOBJ_LOCAL_TRA) != 0u) ?
            ndsDObjLocalQ12(ndsDObjLocalFix(t[i], 16u)) : 0;
    }
    m[3][3] = 1 << 12;
}

#endif /* NDS_DOBJ_LOCAL_H */
