"""The console's joint scripts (AObjEvent32) beside the source's: what moves on a stage, in an effect, on a bonus board.

battleship_sys_objanim.c with its overlay and battleship_sys_interp.c run here in an emulated ARM beside the source's
objanim.c and interp.c, on made-up scripts of every command. The clocks must agree to the bit and the values closely.

Two things of Sector Z were wrong until 25 December 2026. Its ships cross the sky on lines of up to 46,000 units, and a line's
speed was computed from a signed 16.16 number, which holds 32,767: two of them flew the other way. And the place along a path,
0 to 1, had its speeds rounded to 1/4096 a tick, where a flight's are a thousandth: the Arwing, which is stood upon and shoots,
was up to 460 units ahead of its place or behind it."""
import math
import pathlib
import random
import re
import shutil
import struct
import sys

import pytest

pytest.importorskip('unicorn')

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / 'scripts/stages'), str(ROOT / 'scripts/menus')]
import test_near_lines as near
from source_test_helpers import function

pytestmark = near.pytestmark
CONFIG = '#pragma once\n#define NDS_JOINT_RESIDENT 1\n#define NDS_DIAG(x) ((void)0)\n'
NAMES = ('gcAddDObjAnimJoint', 'gcParseDObjAnimJoint', 'gcPlayDObjAnimJoint')
END, JUMP, WAIT, LINE_B, LINE, CURVE_B, CURVE, RATE, EASE_B, EASE, STEP_B, STEP, _, PATH, AGAIN = range(15)
DRIVER = r'''
#include <sys/obj.h>
#include <sys/objman.h>
#include <sys/objanim.h>
#include <string.h>
volatile u32 gNdsTaskmanHeapGeneration = 1;
static GObj sGObj[2]; static DObj sDObj[2]; static AObj sAObj[2][16]; static u32 sAObjs[2];
AObj *gcAddAObjForDObj(DObj *dobj, u8 track)
{
    const u32 who = dobj - sDObj; AObj *a = &sAObj[who][sAObjs[who]++];
    memset(a, 0, sizeof(*a)); a->track = track; a->length_invert = 1.0F; a->next = dobj->aobj; dobj->aobj = a; return a;
}
sb32 ndsRelocPointerIsNativeEvent32(const void *p) { (void)p; return TRUE; }
void ndsFtNoteAttach(GObj *g) { (void)g; }
void ndsFtPoseNoteKinds(DObj *dobj) { (void)dobj; }
void ndsMPPlatformsNoteScript(DObj *dobj) { (void)dobj; }
sb32 ndsRelocPointerRangeInLoadedFiles(const void *p, size_t n) { (void)n; return p != NULL; }
void source_gcAddDObjAnimJoint(DObj *d, AObjEvent32 *s, f32 f); void source_gcParseDObjAnimJoint(DObj *d); void source_gcPlayDObjAnimJoint(DObj *d);
/* Each tick's wait, frame and nine values, ours and then the source's. */
void follow(AObjEvent32 *script, f32 speed, u32 ticks, u32 *out)
{
    u32 i, who;
    memset(sGObj, 0, sizeof(sGObj)); memset(sDObj, 0, sizeof(sDObj)); sAObjs[0] = sAObjs[1] = 0;
    for (who = 0; who < 2; who++) {
        DObj *d = &sDObj[who];
        d->parent_gobj = &sGObj[who]; d->parent = DOBJ_PARENT_NULL; d->anim_wait = AOBJ_ANIM_NULL; d->anim_speed = speed;
        d->scale.vec.f.x = d->scale.vec.f.y = d->scale.vec.f.z = 1.0F;
    }
    gcAddDObjAnimJoint(&sDObj[0], script, 0.0F); source_gcAddDObjAnimJoint(&sDObj[1], script, 0.0F);
    for (i = 0; i < ticks; i++) {
        gcParseDObjAnimJoint(&sDObj[0]); gcPlayDObjAnimJoint(&sDObj[0]);
        source_gcParseDObjAnimJoint(&sDObj[1]); source_gcPlayDObjAnimJoint(&sDObj[1]);
        for (who = 0; who < 2; who++, out += 11) {
            const DObj *d = &sDObj[who];
            memcpy(out, &d->anim_wait, 4); memcpy(out + 1, &sGObj[who].anim_frame, 4);
            memcpy(out + 2, &d->rotate.vec.f, 12); memcpy(out + 5, &d->translate.vec.f, 12); memcpy(out + 8, &d->scale.vec.f, 12);
        }
    }
}
'''


@pytest.fixture(autouse=True, scope='module')
def quiet_faults():
    import faulthandler
    on = faulthandler.is_enabled()
    faulthandler.disable()
    yield
    if on:
        faulthandler.enable()


@pytest.fixture(scope='module')
def console(tmp_path_factory):
    folder = tmp_path_factory.mktemp('moving')
    overlay = folder / 'battleship_overlay/src/sys'
    overlay.mkdir(parents=True)
    (folder / 'src/sys').mkdir(parents=True)
    shutil.copy(near.DECOMP / 'sys/objanim.c', folder / 'src/sys/objanim.c')
    near.run('git', '-C', folder, 'apply', '-p1', ROOT / 'scripts/import-overlays/battleship/src_sys_objanim.patch')
    shutil.move(folder / 'src/sys/objanim.c', overlay / 'objanim.c')
    interp = (near.DECOMP / 'sys/interp.c').read_text(encoding='utf-8')
    objanim = (near.DECOMP / 'sys/objanim.c').read_text(encoding='utf-8')
    renamed = NAMES + tuple(sorted(set(re.findall(r'^\w+ (syInterp\w+)\(', interp, re.M))))
    source = '#include <sys/obj.h>\n#include <sys/objman.h>\n#include <sys/interp.h>\n' + ''.join(
        f'#define {n} source_{n}\n' for n in renamed) + '#include <sys/interp.c>\n' + '\n'.join(function(objanim, n) for n in NAMES)
    for name, text in {'driver.c': DRIVER, 'source.c': source, 'nds_build_config.h': CONFIG, 'nds_scene_harness_config.h': '',
                       'layout.ld': near.LAYOUT}.items():
        (folder / name).write_text(text, encoding='utf-8')
    units = {'driver.o': folder / 'driver.c', 'source.o': folder / 'source.c', 'objanim.o': ROOT / 'src/import/battleship_sys_objanim.c',
             'interp.o': ROOT / 'src/import/battleship_sys_interp.c'}
    for out, unit in units.items():
        near.run(near.GCC + 'gcc', '-std=gnu11', '-O2', '-ffunction-sections', '-fdata-sections', '-march=armv5te', '-mtune=arm946e-s', '-w',
                 '-mthumb', '-mlong-calls', '-Wno-error=int-conversion', '-Wno-error=incompatible-pointer-types', f'-I{folder}', '-D_LANGUAGE_C',
                 '-DSSB64_TARGET_NDS', '-DREGION_US', '-DAVOID_UB', '-DARM9', '-D__NDS__', f'-I{ROOT}/include', f'-I{ROOT}/src',
                 f'-I{near.DECOMP}', f'-I{near.DECOMP}/sys', f'-I{near.DECOMP.parent}', '-IC:/devkitPro/calico/include',
                 '-IC:/devkitPro/libnds/include', '-include', folder / 'nds_build_config.h', '-c', unit, '-o', folder / out)
    elf = folder / 'moving.elf'
    # What is not here has the address 0: a call of it (a long one, or it would wrap into the image) stops the emulator.
    near.run(near.GCC + 'gcc', '-march=armv5te', '-mthumb', '-nostartfiles', '-T', folder / 'layout.ld', '-Wl,--gc-sections', '-Wl,-u,follow',
             '-Wl,--no-warn-rwx-segments', '-Wl,--unresolved-symbols=ignore-all', *(folder / o for o in units), '-o', elf, '-lm', '-lc', '-lgcc',
             '--specs=nosys.specs')
    names = {l.split()[2]: int(l.split()[0], 16) for l in near.run(near.GCC + 'nm', elf).splitlines() if len(l.split()) == 3}
    return near.Console(elf.read_bytes(), names)


def command(op, tracks=(), frames=0, values=()):
    word = struct.pack('<I', op | sum(1 << t for t in tracks) << 7 | frames << 17)
    return word + b''.join(struct.pack('<I' if isinstance(v, int) else '<f', v) for v in values)


def follow(console, script, ticks, speed=1.0):
    """[(wait, frame, rotation, translation, scale)] of each tick, ours and the source's."""
    console.mu.mem_write(near.CASES, script)
    console.call('follow', near.CASES, struct.unpack('<I', struct.pack('<f', speed))[0], ticks, near.OUT)
    words = struct.unpack(f'<{22 * ticks}I', console.mu.mem_read(near.OUT, 88 * ticks))
    rows = [(w[:2], struct.unpack('<9f', struct.pack('<9I', *w[2:]))) for w in (words[i:i + 11] for i in range(0, len(words), 11))]
    return list(zip(rows[::2], rows[1::2]))


def apart(rows):
    """The clocks to the bit; then how far the rotations, translations and scales are apart at most."""
    assert all(a[0] == b[0] for a, b in rows), next(i for i, (a, b) in enumerate(rows) if a[0] != b[0])
    return [max(abs(x - y) for a, b in rows for x, y in zip(a[1][k:k + 3], b[1][k:k + 3])) for k in (0, 3, 6)]


def test_a_ship_crosses_the_whole_sky(console):
    """The two of Sector Z: a line of 46,000 units, and one of 36,000 behind a shorter one and a jump."""
    front = command(LINE, (0, 4), 0, (0.284, -23363.96)) + command(LINE_B, (0, 4), 809, (-0.122, 22974.56)) + command(AGAIN, values=(near.CASES,))
    behind = (command(LINE, (4,), 0, (12801.25,)) + command(LINE_B, (4,), 179, (23054.15,)) + command(LINE_B, (4,), 1, (-23340.0,)) +
              command(LINE_B, (4,), 629, (12801.25,)) + command(AGAIN, values=(near.CASES,)))
    for script in (front, behind):
        rows = follow(console, script, 900)
        assert max(b[1][3] for _, b in rows) > 22900 and min(b[1][3] for _, b in rows) < -23200
        assert apart(rows)[1] < 0.1


@pytest.mark.parametrize('seed', range(12))
def test_any_script(console, seed):
    """Every command with values of every size, at whole and odd speeds."""
    r = random.Random(seed)
    tracks = [t for t in range(10) if t != 3 and r.random() < 0.5] or [4]
    reach = r.choice((50.0, 2000.0, 60000.0))
    value = lambda t: float(r.uniform(-3, 3) if t < 3 else r.uniform(-reach, reach) if t < 7 else r.uniform(0.2, 2.0))
    # No faster than the whole reach in the time: a curve then stays near its ends.
    rate = lambda t, frames: float(value(t) / (frames or 20))
    script = command(STEP, tracks, 0, [value(t) for t in tracks])
    for _ in range(r.randint(3, 9)):
        op, frames = r.choice((LINE_B, LINE, CURVE_B, CURVE, EASE_B, EASE, STEP_B, STEP)), r.randint(1, 60)
        values = [v for t in tracks for v in ((value(t), rate(t, frames)) if op in (CURVE_B, CURVE) else (value(t),))]
        script += command(op, tracks, frames, values)
        if op in (LINE, CURVE, EASE, STEP):
            script += command(WAIT, (), frames)
        if r.random() < 0.3:
            script += command(RATE, tracks[:1], 0, (rate(tracks[0], 30),))
    script += command(AGAIN, values=(near.CASES,)) if r.random() < 0.5 else command(END)
    rotate, translate, scale = apart(follow(console, script, 400, r.choice((1.0, 1.0, 0.5, 0.75, 2.0))))
    assert rotate < 0.02 and translate < 0.02 + reach / 10000 and scale < 0.01, (rotate, translate, scale)


def path(r, at, points, reach):
    """A Bezier path's descriptor and its data at `at`: control points, keyframes by arc length, each segment's squared speed."""
    scale = 1 / 16                                          # the game's lengths are not in world units either
    knots = [[r.uniform(-reach, reach), r.uniform(0, reach / 3), r.uniform(-reach, reach / 4)] for _ in range(points)]
    control, quartics, lengths = [knots[0]], [], []
    for a, d in zip(knots, knots[1:]):
        b, c = ([x + r.uniform(0.2, 0.45) * (y - x) + r.uniform(-reach, reach) / 12 for x, y in zip(p, q)] for p, q in ((a, d), (d, a)))
        control += [b, c, d]
        c3 = [3 * scale * (-p + 3 * q - 3 * s + t) for p, q, s, t in zip(a, b, c, d)]
        c2 = [2 * scale * (3 * p - 6 * q + 3 * s) for p, q, s in zip(a, b, c)]
        c1 = [scale * (3 * q - 3 * p) for p, q in zip(a, b)]
        dot = lambda u, v: sum(x * y for x, y in zip(u, v))
        q = [dot(c3, c3), 2 * dot(c3, c2), 2 * dot(c3, c1) + dot(c2, c2), 2 * dot(c2, c1), dot(c1, c1)]
        quartics += q
        speed = lambda u: math.sqrt(max(0.0, (((q[0] * u + q[1]) * u + q[2]) * u + q[3]) * u + q[4]))
        lengths.append(sum(speed((i + 0.5) / 2000) for i in range(2000)) / 2000)
    whole, keys = sum(lengths), [0.0]
    for one in lengths:
        keys.append(keys[-1] + one / whole)
    keys[-1] = 1.0
    data = struct.pack(f'<{3 * len(control)}f', *(v for p in control for v in p))
    at_keys, at_quartics = at + 24 + len(data), at + 24 + len(data) + 4 * points
    desc = struct.pack('<BxhfIfII', 1, points, 0.0, at + 24, whole, at_keys, at_quartics)
    return desc + data + struct.pack(f'<{points}f', *keys) + struct.pack(f'<{len(quartics)}f', *quartics)


@pytest.mark.parametrize('seed', range(4))
def test_a_flight_keeps_its_place_on_the_path(console, seed):
    """Sector Z's Arwing: off slowly, a stretch at an even pace, then faster, on 35,000 units."""
    r, at = random.Random(seed), near.CASES + 0x800
    console.mu.mem_write(at, path(r, at, r.randint(4, 7), 16000))
    first, second = r.randint(90, 330), r.randint(60, 200)
    script = (command(PATH, values=(at,)) + command(CURVE_B, (3,), 0, (0.0, r.uniform(0.0006, 0.0015))) +
              command(CURVE_B, (3,), first, (0.6, r.uniform(0.0001, 0.0004))) + command(LINE_B, (3,), second, (0.75,)) +
              command(RATE, (3,), 0, (r.uniform(0.0001, 0.0003),)) + command(CURVE_B, (3,), 120, (1.0, 0.0029)) + command(END))
    rows = follow(console, script, first + second + 125)
    assert apart(rows)[1] < 1.0
    assert max(abs(b[1][3]) for _, b in rows) > 4000
