"""The compact particle path against the general one, on the host.

ndsParticleDrawLink places and writes an ordinary particle; ndsParticleDrawOne
is the general code it took over from. Both are compiled here from the source
itself, with everything they call down to the geometry FIFO's words, and given
the same particles: every mirror, negative and zero scales, set and unset
transforms and those whose first draw it is, sizes past the batch's coordinate
scale. The words must be the same, and so must the affine a first draw leaves, and the corners within what the source's sine table owes: its sines and
cosines do not square to 1, so the size the general path takes back out of a
turned matrix is up to 0.2% off the scale that went in, which the compact one
reads. Quads large enough to move the coordinate scale are not turned here, so
that both must move it at the same one."""
import random
import re
import struct
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
GAME = ROOT / 'src/import/battleship_lbparticle.c'
DRAW = ROOT / 'src/nds/nds_renderer_particles.c'
SINE = ROOT / 'decomp/BattleShip-main/decomp/src/sys/sintable.c'

STUB = r'''
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
typedef uint8_t u8; typedef uint16_t u16; typedef int16_t s16; typedef uint32_t u32; typedef int32_t s32;
typedef int64_t s64; typedef uint64_t u64; typedef float f32; typedef int sb32; typedef int8_t s8;
typedef s16 v16; typedef s16 t16;
#define TRUE 1
#define FALSE 0
#define ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define SQUARE(x) ((x) * (x))
#define NDS_DIAG(x) ((void)0)
#define NDS_RENDERER_FAST_RUN_CODE
#define NDS_FIGHTER_PACKET_DMA_WAIT() ((void)0)
#define NDS_FCMP_EQ0(v) ((v) == 0.0f)
#define NDS_FCMP_LT0(v) ((v) < 0.0f)
#define NDS_COLLISION_F32_OVERFLOW INT32_MIN
#define NDS_STAGE_HYRULE 0
#define NDS_STAGE_YOSTER 0
#define NDS_RENDERER_HW_WORLD_UNIT_SHIFT 8u
#define FIFO_COMMAND_PACK(a, b, c, d) ((u32)(a) | ((u32)(b) << 8) | ((u32)(c) << 16) | ((u32)(d) << 24))
enum { FIFO_NOP, FIFO_COLOR = 0x20, FIFO_TEX_COORD = 0x22, FIFO_VERTEX16 = 0x23, FIFO_POLY_FORMAT = 0x29,
       FIFO_TEX_FORMAT = 0x2a, FIFO_PAL_FORMAT = 0x2b, FIFO_BEGIN = 0x40, MATRIX_POP = 0x12, MATRIX_PUSH = 0x11,
       MATRIX_SCALE = 0x1b };
#define REG2ID(x) (x)
#define inttof32(n) ((n) << 12)
#define GL_QUAD 1
#define POLY_ALPHA(n) ((u32)(n) << 16)
#define POLY_CULL_NONE 0xc0u
#define POLY_ID(n) ((u32)(n) << 24)
#define TEXTURE_PACK(u, v) (((u32)(u) & 0xffffu) | ((u32)(v) << 16))
typedef struct { f32 x, y, z; } Vec3f;
typedef f32 Mtx44f[4][4];
typedef struct { u8 r, g, b, a; } SYColorRGBA;
typedef struct LBTransform LBTransform;
struct LBTransform { LBTransform *next; Vec3f translate, rotate, scale; u8 transform_status, transform_id; u16 users_num;
    Mtx44f affine; void (*proc_dead)(LBTransform *); };
typedef struct LBParticle LBParticle;
struct LBParticle { LBParticle *next; u16 flags; u8 bank_id, texture_id, frame_id; Vec3f pos; f32 size;
    SYColorRGBA primcolor, envcolor; LBTransform *xf; };
enum { nLBTransformStatusDefault, nLBTransformStatusReady, nLBTransformStatusFinished };
#define LBPARTICLE_FLAG_MASKS 0x10
#define LBPARTICLE_FLAG_MASKT 0x20
#define LBPARTICLE_FLAG_ENVCOLOR 0x40
#define NDS_RENDERER_PARTICLE_QUAD_ENVCOLOR 0x40u
#define NDS_PARTICLE_TEXTURE_USE_IDS 64u
#define NDS_PARTICLE_QUAD_NESS_STRIDE 160u
#define NDS_PARTICLE_QUAD_YOSHI_STRIDE 168u
#define NDS_PARTICLE_QUAD_KIRBY_STRIDE 176u
#define NDS_PARTICLE_QUAD_ITEM_STRIDE 224u
enum { NDS_WHISPY_NATIVE_TEXTURE_0_WIDTH = 8, NDS_WHISPY_NATIVE_TEXTURE_0_HEIGHT = 8, NDS_WHISPY_NATIVE_TEXTURE_1_WIDTH = 8,
       NDS_WHISPY_NATIVE_TEXTURE_1_HEIGHT = 8, NDS_WHISPY_NATIVE_TEXTURE_2_FRAME_WIDTH = 8,
       NDS_WHISPY_NATIVE_TEXTURE_2_FRAME_HEIGHT = 8, NDS_WHISPY_NATIVE_TEXTURE_2_FRAMES = 4 };
static intptr_t lGRPupupuParticleScriptBankLo, particles_unk0_scb_ROM_START, particles_unk1_scb_ROM_START,
    particles_unk2_scb_ROM_START, lITManagerParticleScriptBankLo, lEFCommonParticleScriptBankLo;
static uintptr_t sEFParticleScriptBanks[8];
static u32 sEFParticleBanksNum = 8, sNdsParticleLodHalve;
static u8 dLBParticleCurrentTransformID;
typedef struct { u8 texture_id, frame, sheet, x, y, width, height; } NDSParticleQuadFrame;
static NDSParticleQuadFrame sRow;
static const NDSParticleQuadFrame *ndsParticleQuadFrameFor(u32 id, u32 frame) { (void)id; (void)frame; return &sRow; }
static u32 ndsRendererHardwareParticleAtlasNameForSheet(u32 sheet) { return 100u + sheet; }
static u32 ndsRendererHardwareWhispyNativeName(u32 t) { return 200u + t; }
static s32 ndsRendererSubmitWhispyNativeQuad() { return 1; }
static void ndsRendererSetWhispyNativeBasis(const Vec3f *r, const Vec3f *u) { (void)r; (void)u; }
static sb32 ndsBattleHudSubmitScoreParticle(u32 f, f32 x, f32 y, f32 s) { (void)f; (void)x; (void)y; (void)s; return 1; }
static u32 gNdsParticleSubmitFailCount, gNdsParticleQuadStrideCount, gNdsWhispyNativeTextureMissCount,
    gNdsParticleQuadMissCount, gNdsParticleQuadMissMask[2], gNdsParticleQuadMissFrameMask, gNdsParticleQuadSheetBreaks,
    gNdsParticleQuadAlphaBreaks, gNdsParticlePacketFallbacks, gNdsParticleEnvVariantFallbackCount,
    gNdsWhispyAOTTier4PacketFallbacks, gNdsWhispyAOTTier4PacketStateGroups, gNdsParticleViewRejects,
    gNdsParticleScaleShiftMax;
static u8 gNdsParticleTextureFrameMax[64];
static void ndsRendererProfileRecordTextureBind(void) {}
static void ndsRendererParticleSoftStamp(u32 t) { (void)t; }
static sb32 ndsWhispyAOTTier2TransformForDraw(LBParticle *p, Vec3f *w, u32 *m) { (void)p; (void)w; (void)m; return FALSE; }
static void ndsParticleBiasTowardEye(const Vec3f *p, f32 b, Vec3f *o) { (void)b; *o = *p; }
static void ndsParticleBiasTowardEyeQ8(s32 c[3], f32 b) { (void)b; c[2] += 150 << 8; }
#define NDS_PARTICLE_TOWARD_EYE_BIAS 150.0F
void ndsParticleTransformTowardEye(LBTransform *xf) { (void)xf; }
static s32 ndsF32ToFixed(f32 v, u32 q) { double d = ldexp((double)v, (int)q); return (d >= 2147483648.0 || d <= -2147483648.0) ? NDS_COLLISION_F32_OVERFLOW : (s32)d; }
#define ndsCollisionF32ToFixed ndsF32ToFixed
static f32 ndsFixedToF32(s32 v, u32 q) { return (f32)ldexp((double)v, -(int)q); }
static f32 ndsFixed64ToF32(s64 v, u32 q) { return (f32)ldexp((double)v, -(int)q); }
static u32 ndsHwMathSqrt64Fast(u64 v) { u32 r = (u32)sqrt((double)v); while ((u64)r * r > v) r--; while ((u64)(r + 1u) * (r + 1u) <= v) r++; return r; }
static int ndsFighterMatrixAngleToIndexExact(f32 a, int32_t *o) { *o = (int32_t)(f32)(a * (f32)(4096.0 / 6.283185307179586)); return 1; }
static void syMatrixTraRotRpyRScaF() {}
typedef struct { s32 m[4][4]; } NDSRendererMatrix20p12;
typedef struct { u32 texture_name, texture_format, palette_format; s32 palette_name; u32 valid; } NDSRendererWhispyNativeBinding;
#define NDS_RENDERER_WHISPY_PACKET_WORDS 1024u
#define NDS_RENDERER_PACKET_BURST_OVER 7u
typedef struct { u32 words[NDS_RENDERER_WHISPY_PACKET_WORDS + NDS_RENDERER_PACKET_BURST_OVER]; u32 waiting, word_count, final_texture_name, final_texture_format,
    final_palette_format; s32 final_palette_name; u32 final_poly_fmt, generic_words, lean_counters, lean_quads,
    lean_state_groups, lean_sheet_breaks, lean_alpha_breaks; } NDSRendererWhispyPacket;
static NDSRendererWhispyPacket sNdsRendererWhispyPacket;
static u32 sNdsRendererParticleQuadTexture, sNdsRendererParticleQuadPalette, sNdsRendererParticleQuadAlpha,
    sNdsRendererParticlePacketStateDirty, sNdsRendererParticleQuadOpen, sNdsRendererParticleScaleShift,
    sNdsRendererParticleViewSpace = TRUE, sNdsParticleBasisValid, sNdsParticleBasisBits[2];
static s32 sNdsParticleBasisQ13[2];
static NDSRendererMatrix20p12 sNdsRendererParticleModelview;
static void ndsRendererPrepareWhispyQuadState(u32 t, u32 a, u32 s, u32 r) { (void)s; (void)r; sNdsRendererParticleQuadOpen = 1;
    sNdsRendererParticleQuadTexture = t; sNdsRendererParticleQuadPalette = 0; sNdsRendererParticleQuadAlpha = a; }
static void ndsRendererFlushWhispyNativePacket(void) { sNdsRendererWhispyPacket.word_count = sNdsRendererWhispyPacket.waiting = 0; }
/* A recorded frame's stream (nds_gx_stream.h), or the port with its words waiting in the packet. */
static struct { volatile u32 *at; u32 step; volatile u32 *limit; } gNdsGxs;
static void ndsGxsSpill(void) {}
static void ndsRendererPacketBurst(u32 *to, const u32 *from, u32 words) { memcpy(to, from, ((words + 7u) & ~7u) * 4u); }
'''
# What the kept palettes stand on: the sheets' own ones, and a block of palette memory.
KEPT = r'''
#define NDS_PARTICLE_QUAD_PALETTE_ENTRIES 32u
#define NDS_PARTICLE_QUAD_ATLAS_SHEETS 3u
static u16 sNdsRendererParticleAtlasPalette[3 * 32];
static u32 gNdsRendererSceneTextureVramResetCount, sNdsRendererFramesBehind = 2u, sNdsPool[2][64 * 16];
static u32 ndsRendererPaletteBanksFor(const void *lcd, u32 bytes) { (void)lcd; (void)bytes; return 1u; }
'''
# (One pair in 256 finds no entry.)
VARIANTS = r'''
static NDSRendererWhispyNativeBinding sNdsRendererParticleAtlasBinding[3] = {
    { 100u, 300u, 7u, 0, 1u }, { 101u, 303u, 7u, 0, 1u }, { 102u, 306u, 7u, 0, 1u } };
static u32 ndsRendererParticleSheetForName(u32 atlas) { return atlas - 100u; }
static sb32 ndsRendererParticlePacketBindingFor(u32 t, u32 e, NDSRendererWhispyNativeBinding *o)
{ *o = sNdsRendererParticleAtlasBinding[t - 100u];
  if (e != 0u) { o->palette_format = NDS_PARTICLE_ENV_FORMAT(e); o->palette_name = sNdsParticleEnvPoolPalette; } return TRUE; }
static u32 ndsRendererParticleEnvMiss(u32 set, u32 prim, u32 env)
{ return (((prim ^ (env >> 8)) & 0xffu) == 0u) ? NDS_PARTICLE_ENV_VARIANT_COUNT : ndsRendererParticleEnvTake(set, prim, env); }
'''
MAIN = r'''
static u32 first = NDS_PARTICLE_POLY_ID_FIRST;      /* the first number of the pass */
static u32 draw(LBParticle *pc, int compact, u32 *out)
{
    NDSParticlePass pass = { .atlas_name = 1u, .view_space = TRUE, .link = 0u };
    static u32 stream[1100]; static u32 passes;
    /* Every third pass, so that each way of drawing meets both, waits in the packet. */
    gNdsGxs.step = (passes++ % 3u) ? 4u : 0u; gNdsGxs.at = stream; gNdsGxs.limit = stream + 1024;
    sNdsRendererWhispyPacket.waiting = sNdsRendererWhispyPacket.word_count = 0; sNdsRendererParticleQuadOpen = 0; sNdsRendererParticleScaleShift = 0;
    sNdsRendererParticlePacketStateDirty = 0; sNdsRendererPolyId = first;
    pass.right.x = 1.0f; pass.up.y = 1.0f;
    ndsParticleBankStridesRefresh(); dLBParticleCurrentTransformID++; sNdsParticleDrawPass++;
    if (compact) ndsParticleDrawLink(&pass, pc);
    else for (; pc != NULL; pc = pc->next) ndsParticleDrawOne(&pass, pc);
    if (gNdsGxs.step) { if (sNdsRendererWhispyPacket.waiting || gNdsGxs.at != stream + sNdsRendererWhispyPacket.word_count) return 0xdeadu; }
    else if (sNdsRendererWhispyPacket.waiting != sNdsRendererWhispyPacket.word_count) return 0xdeadu;
    memcpy(out, gNdsGxs.step ? stream : sNdsRendererWhispyPacket.words, sNdsRendererWhispyPacket.word_count * 4u);
    return sNdsRendererWhispyPacket.word_count | (pass.emitted << 16) | (pass.visible << 24);
}
int main(void)
{
    static LBParticle p[4]; static LBTransform x[4], keep[4]; static u32 a[1024], b[1024]; u32 view[12], n;
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY); _setmode(_fileno(stdout), _O_BINARY);
#endif
    for (n = 0; fread(view, 4, 12, stdin) == 12; n++) {
        for (int i = 0; i < 12; i++) sNdsRendererParticleModelview.m[i / 3][i % 3] = (s32)view[i];
        fread(&sRow, 7, 1, stdin); fgetc(stdin);
        for (int i = 0; i < 4; i++) {
            u32 k[4]; f32 f[13];
            fread(k, 4, 4, stdin); fread(f, 4, 13, stdin);
            memset(&p[i], 0, sizeof(p[i])); memset(&x[i], 0, sizeof(x[i]));
            p[i].next = (i < 3) ? &p[i + 1] : NULL; p[i].flags = (u16)k[0]; p[i].texture_id = 3;
            memcpy(&p[i].primcolor, &k[1], 4); memcpy(&p[i].envcolor, &k[2], 4);
            p[i].pos = (Vec3f){ f[0], f[1], f[2] }; p[i].size = f[3];
            x[i].translate = (Vec3f){ f[4], f[5], f[6] }; x[i].rotate = (Vec3f){ f[7], f[8], f[9] };
            x[i].scale = (Vec3f){ f[10], f[11], f[12] };
            x[i].transform_status = (u8)(k[3] & 3u); x[i].proc_dead = (k[3] & 8u) ? ndsParticleTransformTowardEye : NULL;
            p[i].xf = (k[3] & 4u) ? NULL : &x[i];
        }
        if (dLBParticleCurrentTransformID > 250) dLBParticleCurrentTransformID = 0;
        sNdsParticleEnvPoolVram = sNdsPool[0]; sNdsParticleEnvPoolFormat = 1000u; sNdsParticleEnvPoolPalette = 77;
        sNdsParticleEnvVariantEpoch += 3u;      /* the frames before it have been shown */
        first = NDS_PARTICLE_POLY_ID_FIRST + (view[0] % (NDS_PARTICLE_POLY_ID_LAST - NDS_PARTICLE_POLY_ID_FIRST + 1u));
        for (int i = 0; i < 4; i++) x[i].transform_id = (u8)(dLBParticleCurrentTransformID - 5);
        /* A set transform draws from the affine its first draw left; every other pass is that first draw. */
        if (n & 1u) { for (int i = 0; i < 4; i++) if (x[i].transform_status == nLBTransformStatusFinished) x[i].transform_status = nLBTransformStatusReady; }
        else draw(p, 0, a);
        memcpy(keep, x, sizeof(x));
        u32 na = draw(p, 0, a), wrong = 0; static LBTransform left[4]; memcpy(left, x, sizeof(x));
        memcpy(x, keep, sizeof(x)); u32 nb = draw(p, 1, b);
        for (int i = 0; i < 4; i++) {
            wrong += x[i].transform_status != left[i].transform_status;
            if (left[i].transform_status == nLBTransformStatusFinished) wrong += memcmp(x[i].affine, left[i].affine, sizeof(left[i].affine)) != 0;
        }
        fwrite(&na, 4, 1, stdout); fwrite(&nb, 4, 1, stdout); fwrite(&wrong, 4, 1, stdout);
        fwrite(a, 4, na & 0xffffu, stdout); fwrite(b, 4, nb & 0xffffu, stdout);
    }
    return 0;
}
'''


def function(text, name):
    """The definition of `name`, its attributes and leading comment left out."""
    for m in re.finditer(r'\b' + re.escape(name) + r'\(', text):
        depth, i = 0, m.end() - 1
        while True:
            depth += {'(': 1, ')': -1}.get(text[i], 0)
            i += 1
            if depth == 0:
                break
        if text[i:].lstrip()[:1] != '{':
            continue
        head = max(text.rfind(';\n', 0, m.start()) + 2, text.rfind('}\n', 0, m.start()) + 2,
                   text.rfind('*/\n', 0, m.start()) + 3, text.rfind('#endif\n', 0, m.start()) + 7,
                   text.rfind('\n\n', 0, m.start()) + 2)
        i = text.index('{', i)
        depth, j = 0, i
        while True:
            depth += {'{': 1, '}': -1}.get(text[j], 0)
            j += 1
            if depth == 0:
                return re.sub(r'__attribute__\(\(.*?\)\)(?=\s)', '', text[head:j], flags=re.S) + '\n'
    raise AssertionError(name)


def between(text, a, b):
    i = text.index(a)
    return text[i:text.index(b, i)]


def kept_palettes(draw):
    """The cache's tables, and its bake."""
    return between(draw, '#define NDS_PARTICLE_ENV_SETS', '/* ENVCOLOR was set') + function(draw, 'ndsRendererParticleEnvBake')


def build(tmp_path):
    game, draw = GAME.read_text(encoding='utf-8'), DRAW.read_text(encoding='utf-8')
    renderer = (ROOT / 'include/nds/nds_renderer.h').read_text(encoding='utf-8')
    fixed = (ROOT / 'include/nds/nds_arm_fixed.h').read_text(encoding='utf-8').replace('#include <PR/ultratypes.h>', '')
    view = (ROOT / 'include/nds/nds_particle_view.h').read_text(encoding='utf-8')
    sine = re.findall(r'0x[0-9A-Fa-f]{4}\b', SINE.read_text(encoding='utf-8'))
    parts = [STUB, f'static const u16 gSYSinTable[0x800] = {{{",".join(sine)}}};',
             'const u16 *ndsFtrLeanSinTable(void) { return gSYSinTable; }', fixed, view]
    parts += re.findall(r'^#define NDS_RENDERER_PARTICLE_(?:COORD_SHIFT|BASIS_SHIFT|EXTENT_GUARD_Q8|MAX_SCALE_SHIFT) .*$', draw, re.M)
    parts += ['#define NDS_RENDERER_PARTICLE_CENTER_SHIFT 8u',
              between(renderer, 'typedef struct NDSParticleViewQuad', 's32 ndsRendererSubmitParticleViewQuad(')]
    parts += [KEPT, kept_palettes(draw), function(draw, 'ndsRendererParticleEnvMiss').replace('EnvMiss(', 'EnvTake('), VARIANTS]
    parts += [between(draw, '#define NDS_PARTICLE_POLY_ID_FIRST', "/* What a particle's quads begin with"),
              function(draw, 'ndsRendererParticleHead'),
              between(draw, '#define NDS_RENDERER_PARTICLE_HEAD_WORDS', 'static inline __attribute__((always_inline)) void\nndsRendererParticleQuadWords('),
              function(draw, 'ndsRendererParticleQuadWords')]
    parts += [function(draw, n) for n in (
        'ndsRendererParticleFloatToFixed', 'ndsRendererParticleAbsQ8', 'ndsRendererParticleTruncShiftS32',
        'ndsRendererParticleScaleBasisQ8', 'ndsRendererParticleQ8ToV16', 'ndsRendererParticleScaleShiftForQ8',
        'ndsRendererParticleTransformCenter', 'ndsRendererWhispyPacketReserve', 'ndsRendererParticlePacketSetFinalBinding',
        'ndsRendererAppendParticlePacketStateRaw', 'ndsRendererAppendWhispyPacketScale', 'ndsRendererAppendParticlePacketQuad',
        'ndsRendererSubmitParticleQuadPacket', 'ndsRendererParticleEnvFind', 'ndsRendererSubmitParticleQuadQ8',
        'ndsRendererSubmitParticleQuad', 'ndsRendererParticleViewMaterial', 'ndsRendererParticleViewGrow',
        'ndsRendererSubmitParticleViewQuad')]
    parts += [between(game, '#define NDS_PARTICLE_XF_SCALE_SLOTS', '/* |row| of the transform')]
    parts += [function(game, n) for n in (
        'ndsParticleXfAxisScale', 'ndsParticleXfMemoFill', 'ndsParticleCenterQ8', 'ndsParticleSinQ15', 'ndsParticleCellF32',
        'ndsParticleTraRotRpyRScaQ', 'ndsParticleWorldF32', 'ndsParticleTransformBuild', 'ndsParticleTransformForDraw')]
    parts += [between(game, '#define NDS_PARTICLE_PLACE_SLOTS', '/* A set transform (Ready, Finished)')]
    parts += [function(game, n) for n in ('ndsParticlePlaceFromAffine', 'ndsParticlePlaceFill', 'ndsParticleHalfSizeQ8')]
    parts += [between(game, 'typedef struct NDSParticlePass', '/* A particle the general way'), function(game, 'ndsParticleDrawOne'),
              between(game, '#define NDS_PARTICLE_BANK_GENERAL', 'static u32 ndsParticleBankStride(')]
    parts += [function(game, n) for n in ('ndsParticleBankStride', 'ndsParticleBankStridesRefresh', 'ndsParticleDrawLink')]
    c = tmp_path / 'quads.c'
    c.write_text('\n'.join(parts + [MAIN]).replace('_Static_assert(sizeof(NDSParticlePlace)', '_Static_assert(1 || sizeof(NDSParticlePlace)'), encoding='utf-8')
    exe = tmp_path / 'quads.exe'
    subprocess.run(['gcc', '-O1', '-fwrapv', '-fno-strict-aliasing', '-w', '-std=gnu11', str(c), '-lm', '-o', str(exe)], check=True)
    return exe


def test_compact_path_writes_the_general_paths_words(tmp_path):
    exe = build(tmp_path)
    rng = random.Random(20261221)
    blob, cases = b'', 6000
    for n in range(cases):
        # A camera's rotation, near enough: rows of Q12 cells and a translation.
        blob += struct.pack('<12i', *[rng.randint(-4096, 4096) for _ in range(9)],
                            *[rng.randint(-3000, 3000) << 12 for _ in range(3)])
        blob += struct.pack('<8B', 0, 0, rng.randint(0, 2), rng.randint(0, 200), rng.randint(0, 200),
                            rng.choice([8, 16, 32]), rng.choice([8, 16, 32]), 0)
        # A burst shares its colours, or its flames are at a few points of a ramp.
        ramp = [[rng.getrandbits(32), rng.getrandbits(32)] for _ in range(3)]
        for _ in range(4):
            # A particle's place within its effect; 60,000 is past every blast zone.
            spread = 400.0
            flags = rng.choice([0, 0, 0x10, 0x20, 0x30]) | rng.choice([0, 0, 0x40])
            prim, env = rng.choice(ramp) if rng.random() < 0.8 else [rng.getrandbits(32), rng.getrandbits(32)]
            if rng.random() < 0.05:
                prim &= 0x00ffffff
            status = rng.choice([0, 0, 1, 2]) | (4 if rng.random() < 0.15 else 0) | (8 if rng.random() < 0.1 else 0)
            pos = [rng.choice([0.0, rng.uniform(-spread, spread)]) for _ in range(3)]
            size = rng.choice([0.0, rng.uniform(1, 60), rng.uniform(1, 60), rng.uniform(60, 3000), -rng.uniform(1, 60)])
            tra = [rng.uniform(-3000, 3000) for _ in range(3)]
            rot = [0.0] * 3 if (abs(size) > 60) or (rng.random() < 0.4) else [rng.choice([0.0, rng.uniform(-7, 7)]) for _ in range(3)]
            sca = [1.0] * 3 if rng.random() < 0.4 else [rng.choice([1.0, -1.0, 0.0, rng.uniform(-3, 3), rng.uniform(0, 20)]) for _ in range(3)]
            blob += struct.pack('<4I13f', flags, prim, env, status, *pos, size, *tra, *rot, *sca)
    out = subprocess.run([str(exe)], input=blob, capture_output=True, check=True).stdout
    at, quads, worst, exact, corners, grown, heads = 0, 0, 0.0, 0, 0, 0, 0
    n0 = lambda words: next(words[i + 1] >> 24 for i, w in enumerate(words) if w == 0x204029)
    for n in range(cases):
        na, nb, wrong = struct.unpack_from('<3I', out, at)
        assert na == nb, f'case {n}: {na:#x} words/drawn/seen against {nb:#x}'
        assert wrong == 0, f'case {n}: a transform keeps something else'
        count = na & 0xffff
        a = struct.unpack_from(f'<{count}I', out, at + 12)
        b = struct.unpack_from(f'<{count}I', out, at + 12 + count * 4)
        at += 12 + count * 8
        quads += (na >> 16) & 0xff
        exact += a == b
        i, last = 0, None
        while i < count:
            assert a[i] == b[i], f'case {n}: command {a[i]:#x} against {b[i]:#x} at word {i}'
            if a[i] != 0x23222322:          # head, material, scale: exact
                size = {0x204029: 4, 0x2b2a: 3, 0x1b1112: 5}[a[i]]
                assert a[i:i + size] == b[i:i + size], (n, i)
                grown += a[i] == 0x1b1112
                if a[i] == 0x204029:        # a number no particle before it in the pass has, from 8 to 58 in turn
                    number = a[i + 1] >> 24
                    assert 8 <= number <= 58 and number == (n0(a) if last is None else 8 + (last - 7) % 51), (n, i)
                    last = number
                    heads += 1
                i += size
                continue
            signed = [(v + 0x8000) % 0x10000 - 0x8000 for v in (a[i + 2], a[i + 5], a[i + 2] >> 16, a[i + 9] >> 16)]
            # Half a mirrored quad is a quad: its extent is the half size itself.
            half = max(abs(signed[1] - signed[0]), abs(signed[3] - signed[2]))
            for k in range(14):
                x, y = a[i + k], b[i + k]
                if k in (2, 3, 5, 6, 9, 10, 12, 13):
                    for s in (0, 16):
                        d = ((x >> s) & 0xffff) - ((y >> s) & 0xffff)
                        d = abs((d + 0x8000) % 0x10000 - 0x8000)
                        corners += 1
                        worst = max(worst, d - half * 0.002)
                else:
                    assert x == y, f'case {n}: word {k} of a quad, {x:#x} against {y:#x}'
            i += 14
    assert at == len(out)
    print(f'{quads} particles in {cases} passes, {exact} of them word for word, the scale grown {grown} times; '
          f'of {corners} coordinates the furthest is {worst:.1f}/16 of a unit past 0.2% of its size')
    assert heads == quads       # one for each particle, its mirrored halves behind it
    assert worst <= 2
    assert grown > 1000


def test_a_sheet_bakes_to_the_blended_colours(tmp_path):
    """ndsRendererParticleEnvBake against the function whose rule it is, for every weight under every two colours."""
    convert = (ROOT / 'src/nds/nds_renderer_texture_convert.c').read_text(encoding='utf-8')
    draw = DRAW.read_text(encoding='utf-8')
    c = tmp_path / 'bake.c'
    c.write_text('\n'.join((
        '#include <stdint.h>\n#include <stdio.h>\ntypedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32;',
        '#define NDS_PARTICLE_QUAD_PALETTE_ENTRIES 32u',
        function(convert, 'ndsRendererHardwareBlendPrimEnvTexel0'), function(draw, 'ndsRendererParticleEnvBake'), r'''
int main(void)
{
    u32 bad = 0u, e, p, i;
    for (e = 0u; e < 32u; e++) for (p = 0u; p < 32u; p++) {
        /* Another pair of ends and other weights in each channel; the coverage bit goes along. */
        const u32 prim[3] = { p, (p * 7u + 3u) & 31u, 31u - p }, env[3] = { e, 31u - e, (e * 11u + 5u) & 31u };
        const u32 env_word = (env[0] << 27) | (env[1] << 19) | (env[2] << 11), prim_word = (prim[0] << 27) | (prim[1] << 19) | (prim[2] << 11);
        u16 palette[32], bake[33];
        for (i = 0u; i < 32u; i++) palette[i] = (u16)(i | (((i * 5u + p) & 31u) << 5) | ((31u - i) << 10) | ((i & 1u) << 15));
        bake[32] = 0x1234u;
        ndsRendererParticleEnvBake(bake, palette, prim[0] | (prim[1] << 5) | (prim[2] << 10), env_word);
        for (i = 0u; i < 32u; i++) bad += bake[i] != ndsRendererHardwareBlendPrimEnvTexel0(palette[i], prim_word, env_word);
        bad += bake[32] != 0x1234u;
    }
    printf("%u", bad);
    return 0;
}
''')), encoding='utf-8')
    exe = tmp_path / 'bake.exe'
    subprocess.run(['gcc', '-O1', '-std=gnu11', '-Wall', '-Werror', str(c), '-o', str(exe)], check=True)
    assert subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout == '0'


SHOWN = r'''
typedef struct { NDSDeferredPalettes sealed; u32 n; struct { u32 sheet, prim, env, entry; } use[64]; } Frame;
static Frame frames[3];         /* on the screen, waiting, being built */
static u32 waits, built, asked, refused, wrong, landed, place;

static u32 next_random(void) { static u32 x = 20261224u; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }
static void ndsRendererParticleEnvPoolPrepare(void)
{
    /* Palette memory anywhere: what an entry is drawn with is found through PLTT_BASE alone. */
    place ^= 1u; memset(sNdsPool[place], 0x5a, sizeof(sNdsPool[place]));
    sNdsParticleEnvPoolVram = sNdsPool[place]; sNdsParticleEnvPoolFormat = 512u + 64u * (next_random() % 8u); sNdsParticleEnvPoolName = 9;
}
/* The picture on the screen has the colours it was drawn with. */
static void look(void)
{
    for (u32 i = 0; i < frames[0].n; i++) {
        u16 want[32]; const u32 at = (NDS_PARTICLE_ENV_FORMAT(frames[0].use[i].entry) - sNdsParticleEnvPoolFormat) * 16u;
        ndsRendererParticleEnvBake(want, &sNdsRendererParticleAtlasPalette[frames[0].use[i].sheet * 32u], frames[0].use[i].prim, frames[0].use[i].env);
        wrong += (at + sizeof(want) > sizeof(sNdsPool[0])) || memcmp((u8 *)sNdsPool[place] + at, want, sizeof(want));
    }
}
static void retrace(void)
{
    if (waits == 0u) { look(); return; }
    ndsRendererParticleEnvVariantCommit(&frames[1].sealed); frames[0] = frames[1]; waits = 0u; landed++; look();
}
int main(int argc, char **argv)
{
    const u32 most = (u32)atoi(argv[1]), pictures = 40000u; u32 around = 0u;
    for (u32 i = 0; i < 96u; i++) sNdsRendererParticleAtlasPalette[i] = (u16)next_random();
    ndsRendererParticleEnvPoolPrepare();
    for (u32 f = 0; f < pictures; f++) {
        Frame *const now = &frames[2]; const u32 burst = (next_random() % 40u) == 0u;
        const u32 n = burst ? most : next_random() % (most / 2u + 1u);
        now->n = 0u; around += burst ? 40u : (next_random() % 8u) == 0u;
        for (u32 i = 0; i < n; i++) {
            /* The ramps of a few effects at a time, which come back. */
            const u32 k = (around + next_random() % (burst ? 3u * most : 12u)) % 150u;
            const u32 sheet = k % 3u, prim = (k * 40503u) & 0x7fffu, env = k * 2654435761u;
            const u32 entry = ndsRendererParticleEnvFind(sheet, prim | 0x8000u, env);
            asked++;
            if (entry == 0u) refused++;
            else { now->use[now->n].sheet = sheet; now->use[now->n].prim = prim; now->use[now->n].env = env; now->use[now->n++].entry = entry; }
            if ((next_random() % 32u) == 0u) retrace();
        }
        ndsRendererParticleEnvVariantSeal(&now->sealed);
        if (waits) retrace();                       /* there is room for one that waits */
        frames[1] = *now; waits = 1u; built++;
        if ((next_random() % 3u) == 0u) retrace();
        if ((next_random() % 500u) == 0u) {         /* a pause: each frame is shown before the next begins, for a while */
            retrace(); sNdsRendererFramesBehind ^= 2u;
        }
        if (sNdsRendererFramesBehind == 0u) retrace();
        if ((next_random() % 2000u) == 0u) {        /* a new scene's textures, with a frame still waiting or not */
            if (next_random() & 1u) {               /* (then the block is another's before that frame is shown) */
                gNdsRendererSceneTextureVramResetCount++; frames[0].n = frames[1].n = 0u;
                memset(sNdsPool[place], 0x33, sizeof(sNdsPool[place])); retrace();
                for (u32 i = 0; i < 1024u; i++) wrong += sNdsPool[place][i] != 0x33333333u;
            } else retrace();
            (void)ndsRendererParticleEnvFind(0u, next_random(), next_random());
            ndsRendererParticleEnvVariantDiscard();
            if (ndsRendererParticleEnvFind(0u, next_random(), next_random()) != 0u) wrong++;    /* none without its memory */
            frames[0].n = frames[1].n = 0u;
            ndsRendererParticleEnvPoolPrepare();
        }
        if (ndsRendererParticleEnvFind(3u, next_random(), next_random()) != 0u) wrong++;        /* a sheet without a palette here */
    }
    printf("%u %u %u %u %u", built, asked, gNdsParticleEnvVariantBakeCount, refused, wrong);
    return 0;
}
'''


def test_a_picture_keeps_the_palettes_it_was_drawn_with(tmp_path):
    """The kept palettes over 40,000 pictures: from the retrace that shows a picture until the next one's, each ramp it was
    drawn with stands where PLTT_BASE says, whatever the pictures being built behind it ask for."""
    draw = DRAW.read_text(encoding='utf-8')
    renderer = (ROOT / 'include/nds/nds_renderer.h').read_text(encoding='utf-8')
    c = tmp_path / 'kept.c'
    c.write_text('\n'.join([
        '''#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32;
#define TRUE 1
#define NDS_DIAG(x) ((void)0)''', between(renderer, 'typedef struct NDSDeferredPalettes', 'void ndsRendererSealDeferredPalettes('), KEPT, '''
static u32 sNdsRendererHardwareBoundTextureName, sNdsParticleMaterialGen;
static u32 ndsRendererPaletteBanksToLcd(u32 banks) { return banks; }
static void ndsRendererPaletteBanksRestore(u32 banks, u32 saved) { (void)banks; (void)saved; }
static void ndsRendererHardwareFencedGlDeleteTextures(int n, int *names) { (void)n; (void)names; }
static u32 gNdsParticleEnvVariantFallbackCount;''', kept_palettes(draw)] + [function(draw, n) for n in (
            'ndsRendererParticleEnvMiss', 'ndsRendererParticleEnvFind', 'ndsRendererParticleEnvVariantSeal',
            'ndsRendererParticleEnvVariantCommit', 'ndsRendererParticleEnvVariantDiscard')] + [SHOWN]).replace('NDS_RENDERER_COLD ', ''), encoding='utf-8')
    exe = tmp_path / 'kept.exe'
    subprocess.run(['gcc', '-O1', '-fwrapv', '-std=gnu11', '-Wall', '-Wno-unused-function', '-Wno-unused-variable', '-Werror',
                    str(c), '-o', str(exe)], check=True)
    for most, enough in ((8, True), (60, False)):       # new ramps in a picture's worst case: what a KO asks, and past all reason
        built, asked, bakes, refused, wrong = map(int, subprocess.run([str(exe), str(most)], check=True, capture_output=True, text=True).stdout.split())
        print(f'at most {most} ramps a picture: {built} pictures, {asked} asked, {bakes} baked, {refused} refused')
        assert wrong == 0
        assert (refused == 0) == enough


FLAT = r'''
int main(void)
{
    s16 vp[6]; f32 p[4]; static CObj cobj; static NDSRendererMatrix20p12 P, V; double worst = 0.0; u32 n = 0, wrong = 0;
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
#endif
    wrong += ndsParticleFlatCamera(&cobj, &P, &V) != FALSE;     /* a viewport of no size maps nothing */
    while (fread(vp, 2, 6, stdin) == 6 && fread(p, 4, 4, stdin) == 4) {
        s64 clip[4][4] = { { 0 } };
        for (int k = 0; k < 3; k++) { cobj.viewport.vp.vscale[k] = vp[k]; cobj.viewport.vp.vtrans[k] = vp[3 + k]; }
        wrong += ndsParticleFlatCamera(&cobj, &P, &V) == FALSE;
        /* The engine's own arithmetic: a view pass loads one, a 256th beside its w, as the modelview (ndsRendererPrepareWhispyQuadState). */
        for (int i = 0; i < 4; i++) for (int k = 0; k < 4; k++) clip[i][k] = ((s64)(i < 3 ? 4096 : 16) * P.m[i][k]) >> 12;
        for (int corner = 0; corner < 2; corner++) {
            s32 c[3] = { (s32)(p[0] * 256.0f), (s32)(p[1] * 256.0f), (s32)(p[2] * 256.0f) }; s64 out[4]; double x, y, wx, wy;
            const s32 half = (s32)(p[3] * 256.0f);
            wrong += !ndsParticleViewCenter(V.m, c, 8);
            /* A quad's right edge, and the edge its image begins at: the upper one in view space. */
            c[0] += corner ? half : -half; c[1] += corner ? half : -half;
            for (int k = 0; k < 4; k++) out[k] = ((s64)(c[0] / 16) * clip[0][k] + (s64)(c[1] / 16) * clip[1][k] + (s64)(c[2] / 16) * clip[2][k] + 4096 * clip[3][k]) >> 12;
            x = ((double)out[0] + out[3]) * 256.0 / (2.0 * out[3]); y = (out[3] - (double)out[1]) * 192.0 / (2.0 * out[3]);
            /* lbparticle.c:1486-1810: xh = tx + size / vscale, yl the smaller Y, where T is 0; the viewport is the DS's screen. */
            wx = ((p[0] + (corner ? p[3] : -p[3]) - vp[3]) / vp[0] + 1.0) * 128.0; wy = ((p[1] - (corner ? p[3] : -p[3]) - vp[4]) / vp[1] + 1.0) * 96.0;
            worst = fmax(worst, fmax(fabs(x - wx), fabs(y - wy)));
        }
        n++;
    }
    printf("%u %u %.4f", n, wrong, worst);
    return 0;
}
'''


def test_the_huds_particles_stand_where_the_viewport_says(tmp_path):
    """ndsParticleFlatCamera through the engine's 20.12 against the source's own map: every corner within a twentieth of a pixel."""
    c = tmp_path / 'flat.c'
    c.write_text('\n'.join([STUB, '''
typedef struct { struct { s16 vscale[4], vtrans[4]; } vp; } Vp;
typedef struct CObj { s32 xobjs_num; Vp viewport; } CObj;
static s64 ndsHwMathDivide6432Fast(s64 n, s32 d, s32 *r) { (void)r; return n / d; }
''', (ROOT / 'include/nds/nds_particle_view.h').read_text(encoding='utf-8'),
        function(GAME.read_text(encoding='utf-8'), 'ndsParticleFlatCamera'), FLAT]), encoding='utf-8')
    exe = tmp_path / 'flat.exe'
    subprocess.run(['gcc', '-O1', '-fwrapv', '-w', '-std=gnu11', str(c), '-lm', '-o', str(exe)], check=True)
    rng, blob, cases = random.Random(20261224), b'', 20000
    for _ in range(cases):
        # The battle's viewport, 300 by 220 of 320 by 240 in quarters of a pixel, or a whole screen; a particle on it.
        blob += struct.pack('<6h4f', *rng.choice([(600, 440, 511, 640, 480, 511), (640, 480, 511, 640, 480, 511)]),
                            rng.uniform(0, 1280), rng.uniform(0, 960), rng.uniform(-300, 300), rng.uniform(1, 150))
    n, wrong, worst = subprocess.run([str(exe)], input=blob, capture_output=True, check=True).stdout.decode().split()
    print(f'{n} particles, the furthest corner {worst} of a pixel from its place')
    assert (int(n), int(wrong)) == (cases, 0)
    assert float(worst) < 0.05
