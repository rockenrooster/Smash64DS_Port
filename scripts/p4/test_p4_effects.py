"""Remix's own effects as the DS has them, against its image.

What the source would draw is worked out here from the script and the image themselves: each image a script shows, under
the pair of colours it has then, (prim - env) * texel + env (decomp lb/lbparticle.c:2059). What the DS draws is read back
from the packed sheets by the places the program has for them, compiled from its source."""
import re
import struct
import subprocess
from pathlib import Path

import pytest

import p4_effects as E

ROOT = Path(__file__).resolve().parents[2]
STAGING = ROOT / 'builds/p4-staging/extra-96621af'
EXPORT = ROOT / 'builds/p4-staging/export-x'
GAME = ROOT / 'src/import/battleship_lbparticle.c'
KINDS = ROOT / 'decomp/BattleShip-main/decomp/src/ef/efdef.h'
OURS = {0x65: 47, 0x6C: 48, 0x6D: 49}      # effect -> texture

pytestmark = pytest.mark.skipif(not (STAGING / 'ssb64asm.z64').exists(), reason='no Remix image here')


@pytest.fixture(scope='module')
def remix():
    return E.Remix(STAGING)


@pytest.fixture(scope='module')
def pack():
    return E.build(STAGING, EXPORT, ['falco', 'ganondorf', 'sheik'])


@pytest.fixture(scope='module')
def program(pack, tmp_path_factory):
    """The program's own two look-ups, run for every number."""
    at = tmp_path_factory.mktemp('p4')
    (at / 'nds_p4_effects.generated.h').write_text(E.header(pack))
    text = GAME.read_text(encoding='utf-8')
    def function(name):
        start = text.rindex('\n\n', 0, text.index(name)) if '/*' not in name else text.index(name)
        return text[start:text.index('\n}\n', text.index(name)) + 3]
    kinds = re.sub(r'//[^\n]*', '', KINDS.read_text(encoding='utf-8'))
    enum = kinds[kinds.index('typedef enum efKind'):]
    enum = enum[:enum.index(';') + 1]
    code = f'''
#include <stdint.h>
#include <stdio.h>
#include <stddef.h>
typedef uint8_t u8; typedef uint32_t u32; typedef int32_t s32;
#define NDS_COLD
#define NDS_PARTICLE_SCRIPT_COUNT 119u
#define NDS_PARTICLE_QUAD_ATLAS_SHEETS 17u
{enum}
typedef struct {{ u8 texture_id, frame, sheet, x, y, width, height; }} NDSParticleQuadFrame;
static u32 there = 0xffffffffu;
static u32 ndsRendererHardwareParticleAtlasNameForSheet(u32 sheet) {{ return ((there >> sheet) & 1u) ? sheet : 0u; }}
#include "nds_p4_effects.generated.h"
static u32 sNdsParticleP4Script;
{function('s32 ndsParticleP4EffectBegin(s32 effect_id)')}
{function('ndsParticleP4QuadFrame(u32 texture_id, u32 frame)' + chr(10) + '{')}
int main(void)
{{
    for (s32 i = 0; i < 128; i++) {{
        sNdsParticleP4Script = 0u;
        s32 base = ndsParticleP4EffectBegin(i);
        if ((base != i) || (sNdsParticleP4Script != 0u)) printf("E %d %d %u\\n", (int)i, (int)base, (unsigned)sNdsParticleP4Script);
    }}
    for (u32 t = 0; t < 256; t++) for (u32 f = 0; f < 256; f++) {{
        there = 0xffffffffu;
        const NDSParticleQuadFrame *r = ndsParticleP4QuadFrame(t, f);
        if (r == NULL) continue;
        there = ~(1u << r->sheet);
        printf("F %u %u %u %u %u %u %u %u %u %d\\n", (unsigned)t, (unsigned)f, r->texture_id, r->frame, r->sheet, r->x, r->y,
               r->width, r->height, ndsParticleP4QuadFrame(t, f) == NULL);
    }}
    return 0;
}}
'''
    (at / 'p4.c').write_text(code)
    subprocess.run(['gcc', '-std=gnu11', '-O1', '-Wall', '-Werror', '-o', str(at / 'p4.exe'), str(at / 'p4.c')], check=True)
    lines = subprocess.run([str(at / 'p4.exe')], check=True, capture_output=True, text=True).stdout.split('\n')
    effects = {int(e): (int(b), int(s)) for _, e, b, s in (l.split() for l in lines if l.startswith('E'))}
    frames = {(int(l.split()[1]), int(l.split()[2])): [int(v) for v in l.split()[3:]] for l in lines if l.startswith('F')}
    return effects, frames


def shown(raw):
    """[(image, ticks, prim, env)] of a script, as the source's interpreter goes through it."""
    prim, env, blends, out = [255] * 4, [0] * 4, False, []
    for op, c in E.decode(raw, 0):
        if op < 0x80:
            assert not c[0] & 0x20                  # (none waits longer than 31)
            if c[0] & 0x40:
                out.append([c[1], c[0] & 31, tuple(prim), tuple(env) if blends else (0,) * 4])
            elif out:
                out[-1][1] += c[0] & 31
        elif op == 0xAD:
            blends = True
        elif op in (0xC0, 0xD0):
            to, values = (prim if op == 0xC0 else env), list(c[2:])
            channels = [n for n in range(4) if c[0] & (1 << n)]
            assert c[1] == 0 or channels == [3]     # at once, or the whole particle fades
            for n in channels if c[1] == 0 else []:
                to[n] = values.pop(0)
    return out


def test_the_scripts_are_remixs_but_for_their_colours(remix, pack):
    ends = pack['offsets'][1:] + [len(pack['scripts'])]
    for effect, at, end in zip(E.EFFECTS, pack['offsets'], ends):
        theirs, ours = remix.script(effect), pack['scripts'][at:end]
        assert at % 4 == 0 and ours[4:E.HEADER_BYTES] == theirs[4:E.HEADER_BYTES] and ours[:2] == theirs[:2]
        texture = struct.unpack_from('>H', ours, 2)[0]
        assert texture == OURS.get(effect, struct.unpack_from('>H', theirs, 2)[0])
        plain = [raw for op, raw in E.decode(theirs, 0) if effect not in OURS or not (op in (0xAD, 0xD0) or (op == 0xC0 and raw[0] != 0xC8))]
        assert [raw for _, raw in E.decode(ours, 0)] == plain
        assert [f[:2] for f in shown(ours)] == [f[:2] for f in shown(theirs)]


def test_each_image_has_the_sources_colours(remix, pack, program):
    _, frames = program
    base = 17
    worst = {}
    for effect, texture in OURS.items():
        script = remix.script(effect)
        images = remix.texture(struct.unpack_from('>H', script, 2)[0])
        seen = shown(script)
        assert {f for f, *_ in seen} == set(range(len(images)))
        for image, _, prim, env in seen:
            row = frames[texture, image]
            at, size, width, height, fmt, pal, count = pack['sheets'][row[2] - base]
            if size == 0:                           # the sheet before has the texels
                at, size, *_ = pack['sheets'][row[2] - base - 1]
            colours = struct.unpack_from(f'<{count}H', pack['data'], pal)
            for i, texel in enumerate(images[image]):
                x, y = row[3] + i % 32, row[4] + i // 32
                n = y * width + x
                if fmt == E.A5I3:
                    b = pack['data'][at + n]
                    alpha, colour = (b >> 3) * 255 / 31, colours[b & 7]
                else:
                    b = pack['data'][at + n // 2] >> (4 * (n & 1)) & 15
                    alpha, colour = 255 * (b != 0), colours[b]
                assert prim[3] == 255 and env[3] == 0
                worst[effect, 'alpha'] = max(worst.get((effect, 'alpha'), 0), abs(alpha - texel[3]))
                if texel[3]:
                    want = [env[c] + (prim[c] - env[c]) * texel[c] / 255 for c in range(3)]
                    have = [(colour >> (5 * c) & 31) * 255 / 31 for c in range(3)]
                    worst[effect, 'colour'] = max(worst.get((effect, 'colour'), 0), *(abs(a - b) for a, b in zip(want, have)))
    # 32 steps of alpha and 8 of colour for the explosion; the others only round to the screen's 5 bits.
    assert worst[0x65, 'alpha'] <= 4.2 and worst[0x65, 'colour'] <= 21
    for effect in (0x6C, 0x6D):
        assert worst[effect, 'alpha'] == 0 and worst[effect, 'colour'] <= 4.7


def test_the_programs_places_are_the_sheets(pack, program):
    effects, frames = program
    kinds = {e: number for e, (_, number) in E.EFFECTS.items()}
    assert effects == {e: (kinds[e], 119 + i) for i, e in enumerate(E.EFFECTS)}
    assert set(frames) == {(47 + t, f) for t, count in enumerate((9, 9, 6)) for f in range(count)}
    cells = set()
    for (texture, frame), (t, f, sheet, x, y, w, h, gone) in frames.items():
        _, _, width, height, *_ = pack['sheets'][sheet - 17]
        assert (t, f, w, h, gone) == (texture, frame, 32, 32, 1) and x + 32 <= width and y + 32 <= height
        cells.add((min(sheet, 19), x, y))           # (the last two share their texels)
    assert len(cells) == 24


def test_a_content_that_asks_for_another_effect_ends_the_build():
    assert E.used(EXPORT, ['ganondorf', 'sheik']) == {'ganondorf': {0x65, 0x6C, 0x6D}, 'sheik': {0x70}}
    with pytest.raises(E.EffectError, match='0x64'):
        E.used(EXPORT, ['kirby'])
