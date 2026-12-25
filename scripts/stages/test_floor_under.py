"""The CPU players' "is there floor under this point" (func_ovl2_800F8FFC) against the source's.

They ask it of themselves, of every target they weigh and of every place they might go. The source lays each segment of a
floor line that has several off to the point's place, past the segment's own ends too, and takes any that passes under the
point for a yes. So a point below a sloped floor can count as over it, and a CPU player who has dropped under the floor of
Planet Zebes or Congo Jungle finds that out only below its lowest vertex. Until 25 December 2026 ours asked the segment
over the point alone. The console's code runs here in an emulated ARM, as in test_near_lines.py, beside the source's."""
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
sb32 func_ovl2_800F8FFC(Vec3f *); sb32 source_func_ovl2_800F8FFC(Vec3f *);

/* Of `n` points: how many ours answers as the source answers neither there nor a rounding's width beside it. `yes`: how
 * many the source says yes to. */
u32 under(const f32 (*p)[2], u32 n, u32 *yes, u32 *first)
{
    static const f32 beside[5][2] = { { 0, 0 }, { 0, 0.002F }, { 0, -0.002F }, { 0.001F, 0 }, { -0.001F, 0 } };
    u32 wrong = 0, i, k;

    *yes = 0;
    for (i = 0; i < n; i++) {
        Vec3f at = { p[i][0], p[i][1], 0.0F };
        const sb32 ours = func_ovl2_800F8FFC(&at) != FALSE;
        for (k = 0; k < 5; k++) {
            Vec3f q = { at.x + beside[k][0], at.y + beside[k][1], 0.0F };
            const sb32 source = source_func_ovl2_800F8FFC(&q) != FALSE;
            if (k == 0) *yes += source;
            if (source == ours) break;
        }
        if (k == 5) { if (wrong++ == 0) *first = i; }
    }
    return wrong;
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
    return near.Console(*near.build(tmp_path_factory.mktemp('under'), more=DRIVER, keep=('under',)))


@pytest.mark.parametrize('stage', near.STAGES, ids=lambda s: s.name)
def test_floor_under_a_point_is_the_sources(console, stage):
    r = random.Random(len(stage.lines))
    console.mu.mem_write(near.STAGE, stage.blob)
    assert console.call('set_stage', near.STAGE) != 0xffffffff
    said = 0
    for _ in range(6):
        held = near.platforms(r, stage)
        console.mu.mem_write(near.CASES, b''.join(struct.pack('<2i4f', y, *p) for y, p in held.items()))
        console.call('set_platforms', near.CASES, len(held))
        points = []
        for _ in range(600):
            x, y = near.near_a_line(r, stage, held, (near.FLOOR,))
            points += [x + r.choice((0, r.uniform(-500, 500))), y + r.choice((0, r.uniform(-900, 300), r.uniform(0, 1500)))]
        console.mu.mem_write(near.CASES, struct.pack(f'<{len(points)}f', *points))
        wrong = console.call('under', near.CASES, len(points) // 2, near.OUT, near.OUT + 4)
        yes, first = struct.unpack('<2I', console.mu.mem_read(near.OUT, 8))
        assert wrong == 0, f'{wrong} of {len(points) // 2} answered otherwise, the first at {points[2 * first:2 * first + 2]}'
        said += yes
    assert said > 600
