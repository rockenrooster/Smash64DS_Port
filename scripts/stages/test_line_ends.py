"""The floor and the ceiling at a line's very end (mpCollisionGetFCCommonFloor, mpCollisionGetFCCommonCeil).

A fighter who is to stop at an edge is put on the end of the line, and the floor is asked for there. On a platform the end
in the world is a rounded sum, and with the platform's place taken off again it may lie a hair beside the line. The source
allows 0.001 for that and takes the end itself (mpcollision.c:246-262). Until 25 December 2026 ours said "no floor", and
the fighter fell off: on single platforms of the boards in up to one tick of six, on Peach's Castle's sliding board in one
of five hundred. The console's code runs here in an emulated ARM, as in test_near_lines.py, beside the source's."""
import pathlib
import random
import struct
import sys

import pytest

unicorn = pytest.importorskip('unicorn')

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/stages'))
import test_near_lines as near

pytestmark = near.pytestmark
DRIVER = r'''
typedef struct { s32 line, is_ceil; f32 x, y; } Point;
typedef struct { s32 hit[2]; u32 flags[2]; f32 dist[2], angle[2][2]; } Answer;
sb32 source_mpCollisionGetFCCommonFloor(s32, Vec3f *, f32 *, u32 *, Vec3f *);
sb32 source_mpCollisionGetFCCommonCeil(s32, Vec3f *, f32 *, u32 *, Vec3f *);

void points(const Point *p, u32 n, Answer *out)
{
    static sb32 (*const ask[2][2])(s32, Vec3f *, f32 *, u32 *, Vec3f *) = {
        { mpCollisionGetFCCommonFloor, mpCollisionGetFCCommonCeil },
        { source_mpCollisionGetFCCommonFloor, source_mpCollisionGetFCCommonCeil } };
    u32 i;

    for (; n != 0; n--, p++, out++)
        for (i = 0; i < 2; i++) {
            Vec3f at = { p->x, p->y, 0.0F }, angle = { 0 };
            f32 dist = 0.0F; u32 flags = 0;

            out->hit[i] = ask[i][p->is_ceil](p->line, &at, &dist, &flags, &angle) != FALSE;
            if (!out->hit[i]) { dist = 0.0F; flags = 0; memset(&angle, 0, sizeof(angle)); }
            out->dist[i] = dist; out->flags[i] = flags; out->angle[i][0] = angle.x; out->angle[i][1] = angle.y;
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
    return near.Console(*near.build(tmp_path_factory.mktemp('ends'), more=DRIVER, keep=('points',)))


def f32(v):
    return struct.unpack('<f', struct.pack('<f', v))[0]


@pytest.mark.parametrize('stage', near.STAGES, ids=lambda s: s.name)
def test_a_lines_end_is_on_it_as_in_the_source(console, stage):
    r = random.Random(len(stage.lines))
    console.mu.mem_write(near.STAGE, stage.blob)
    assert console.call('set_stage', near.STAGE) != 0xffffffff
    lines = [i for i, k in enumerate(stage.kind) if k in (near.FLOOR, near.CEIL)]
    beside = asked = 0
    for _ in range(12):
        held = near.platforms(r, stage)
        console.mu.mem_write(near.CASES, b''.join(struct.pack('<2i4f', y, *p) for y, p in held.items()))
        console.call('set_platforms', near.CASES, len(held))
        cases = []
        for _ in range(250):
            line = r.choice(lines)
            way, x, y, *_ = held[stage.yakumono[line]]
            if way >= 3:
                continue                                    # switched off: the source never asks
            v = r.choice((stage.lines[line][0], stage.lines[line][-1]))
            # Where the edge functions put it, or as far beside it as a rounded sum is and a little more.
            at = f32(f32(v[0]) + f32(x)) if way else float(v[0])
            cases.append((line, stage.kind[line] == near.CEIL, f32(at + r.choice((0, 0, 0, 0.0002, -0.0002, 0.0007, -0.0007, 0.003, -0.003))),
                          f32(v[1] + (y if way else 0.0) + r.uniform(-40, 40)), v[0], x if way else 0.0))
        console.mu.mem_write(near.CASES, b''.join(struct.pack('<2i2f', *c[:4]) for c in cases))
        console.call('points', near.CASES, len(cases), near.OUT)
        out = console.mu.mem_read(near.OUT, 40 * len(cases))
        for i, (line, ceil, x, y, end, moved) in enumerate(cases):
            hit, source, flags, wanted, dist, far, ax, ay, bx, by = struct.unpack_from('<2i2I6f', out, 40 * i)
            assert hit == source, f'line {line}, {x - moved - end:+.6f} from its end: ours {hit}, the source {source}'
            assert flags == wanted and abs(dist - far) < 0.002 and abs(ax - bx) < 1e-6 and abs(ay - by) < 1e-6
            xs = [p[0] for p in stage.lines[line]]
            beside += source and not min(xs) <= f32(x - f32(moved)) <= max(xs)
            asked += 1
    assert beside > asked // 40                             # such points were among them
