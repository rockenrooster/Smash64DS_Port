"""The tic that lets a map step take a platform's own step into account (mpCollisionAdvanceUpdateTic).

mpprocess.c asks the "Diff" sweeps while an object's tic is older than the ground's and the "Same" sweeps for the rest of
its tick; only "Diff" reckons with the step a platform has just made. On a stage whose ground plays no animation the
source counts that tic in a process of its own. Until 25 December 2026 ours counted nothing there, and what came down on
a cloud of Yoshi's Island or a scale of Mushroom Kingdom while it rose could fall through it. The console's code runs
here in an emulated ARM, as in test_near_lines.py, beside the source's:

- something that falls on a rising cloud or scale is held in the tick, at the place and by the line that the source's
  step says, whatever its height and speed;
- ours counts only where code moves a platform. That is sound as long as "Same" and "Diff" say the same on every other
  ground without animation, to the bit, and that is asked too."""
import pathlib
import random
import struct
import sys

import pytest

unicorn = pytest.importorskip('unicorn')

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / 'scripts/stages'), str(ROOT / 'scripts/menus')]
import test_near_lines as near
from source_test_helpers import function

pytestmark = near.pytestmark
SHIMS = (ROOT / 'src/port/reloc_backend_shims_map_collision.c').read_text(encoding='utf-8')
DRIVER = r'''
typedef struct { f32 x, height, fall, from, rise; s32 yakumono; } Fall;
typedef struct { s32 tick[2], line[2]; f32 y[2]; } Held;
extern u16 source_gMPCollisionUpdateTic;

/* `n` falls on a platform that rises from `from`: the tick, the line and the height at which the console's step and the
 * source's hold what falls, -1 when it falls through. The stage has switched its platforms on, as it does when made. */
void falls(const Fall *f, u32 n, Held *out)
{
    static MPCollData c[2]; static Vec3f at[2];
    static const MPObjectColl box = { 60.0F, 30.0F, 0.0F, 20.0F };
    u32 i, t;

    for (; n != 0; n--, f++, out++) {
        Vec3f place = { 0.0F, f->from, 0.0F };

        mpCollisionSetYakumonoOnID(f->yakumono);
        mpCollisionSetYakumonoPosID(f->yakumono, &place);
        for (i = 0; i < 2; i++) {
            memset(&c[i], 0, sizeof(c[i]));
            at[i] = (Vec3f){ f->x, f->from + f->height, 0.0F };
            c[i].map_coll = box; c[i].p_translate = &at[i]; c[i].p_map_coll = &c[i].map_coll;
            c[i].floor_line_id = c[i].ceil_line_id = c[i].lwall_line_id = c[i].rwall_line_id = c[i].ignore_line_id = -1;
            out->tick[i] = out->line[i] = -1; out->y[i] = 0.0F;
        }
        c[0].update_tic = gMPCollisionUpdateTic; c[1].update_tic = source_gMPCollisionUpdateTic;
        for (t = 0; t < 40; t++) {
            /* The ground's process, then the stage's, then the one that falls. */
            mpCollisionAdvanceUpdateTic(NULL); source_gMPCollisionUpdateTic++;
            place.y += f->rise; mpCollisionSetYakumonoPosID(f->yakumono, &place);
            for (i = 0; i < 2; i++) {
                if (out->tick[i] >= 0) continue;
                c[i].pos_prev = at[i]; at[i].y -= f->fall; c[i].is_coll_end = FALSE;
                c[i].pos_diff = (Vec3f){ 0.0F, at[i].y - c[i].pos_prev.y, 0.0F };
                (void)((i == 0) ? mpProcessUpdateMain(&c[i], port_step, NULL, 0) :
                       source_mpProcessUpdateMain(&c[i], source_wpMapProcAllCheckCollEnd, NULL, 0));
                if (c[i].is_coll_end == FALSE) continue;
                out->tick[i] = t; out->line[i] = c[i].floor_line_id; out->y[i] = at[i].y;
            }
        }
    }
}

/* How many of `n` paths "Same" and "Diff" answer differently: ours and the source's, floors and ceilings. */
u32 told_apart(const f32 (*q)[4], u32 n)
{
    static const Sweep both[4][2] = {
        { mpCollisionCheckFloorLineCollisionSame, mpCollisionCheckFloorLineCollisionDiff },
        { source_mpCollisionCheckFloorLineCollisionSame, source_mpCollisionCheckFloorLineCollisionDiff },
        { mpCollisionCheckCeilLineCollisionSame, mpCollisionCheckCeilLineCollisionDiff },
        { source_mpCollisionCheckCeilLineCollisionSame, source_mpCollisionCheckCeilLineCollisionDiff } };
    u32 apart = 0, k;

    for (; n != 0; n--, q++)
        for (k = 0; k < 4; k++) {
            Found a, b;
            find(both[k][0], *q, &a); find(both[k][1], *q, &b);
            apart += memcmp(&a, &b, sizeof(a)) != 0;
        }
    return apart;
}

/* A new ground as mpCollisionInitGroundData begins it, and how far a hundred ticks count on it. */
void new_ground(void) { sNdsMPPlatformsByCode = FALSE; gMPCollisionUpdateTic = 0; }
void switch_on(s32 yakumono) { mpCollisionSetYakumonoOnID(yakumono); }
u32 hundred_ticks(void)
{
    u32 i, was = gMPCollisionUpdateTic;

    for (i = 0; i < 100; i++) mpCollisionAdvanceUpdateTic(NULL);
    return (u16)(gMPCollisionUpdateTic - was);
}
'''


def build(folder):
    ours = '\n'.join(function(SHIMS, n) for n in ('mpCollisionAdvanceUpdateTic', 'mpCollisionSetYakumonoPosID',
                                                  'mpCollisionSetYakumonoOnID', 'mpCollisionSetYakumonoOffID'))
    flag = 'static sb32 sNdsMPPlatformsByCode;\n'
    whole = near.console_unit
    near.console_unit = lambda change=None: whole(change) + flag + ours + DRIVER
    source = near.source_unit
    # The source's tic is its own: the bridge's and the source's step must not count for each other.
    near.source_unit = lambda: '#include <gr/ground.h>\nu16 source_gMPCollisionUpdateTic;\n' + source().replace(
        'float sqrtf(float);', 'float sqrtf(float);\n#define gMPCollisionUpdateTic source_gMPCollisionUpdateTic', 1)
    try:
        roots = near.run
        keep = [f'-Wl,-u,{n}' for n in ('falls', 'told_apart', 'new_ground', 'hundred_ticks', 'switch_on')]
        near.run = lambda *c: roots(*(x for a in c for x in ((a, *keep) if a == '-Wl,--gc-sections' else (a,))))
        return near.build(folder)
    finally:
        near.console_unit, near.source_unit, near.run = whole, source, roots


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
    return near.Console(*build(tmp_path_factory.mktemp('tick')))


def named(part):
    return next(s for s in near.STAGES if part in s.name)


def put(console, stage):
    console.mu.mem_write(near.STAGE, stage.blob)
    console.call('new_ground')
    assert console.call('set_stage', near.STAGE) != 0xffffffff


# A cloud comes back at 5 a tick (gryoster.c), a scale rises as fast as the other side sinks (grinishie.c).
@pytest.mark.parametrize('name, yakumono, rises', [('StageYoster', 2, (5.0,)), ('StageYoster', 4, (5.0,)),
                                                   ('StageInishie', 1, (4.0, 11.5, 30.0)), ('StageInishie', 2, (4.0, 11.5, 30.0))])
def test_what_falls_on_a_rising_platform_is_held_as_the_source_holds_it(console, name, yakumono, rises):
    r, stage, n = random.Random(yakumono), named(name), 400
    put(console, stage)
    floor = next(i for i, k in enumerate(stage.kind) if k == near.FLOOR and stage.yakumono[i] == yakumono)
    xs, height = [v[0] for v in stage.lines[floor]], stage.lines[floor][0][1]
    cases = b''.join(struct.pack('<5fi', r.uniform(min(xs) + 25, max(xs) - 25), height + r.uniform(60, 700), r.uniform(12, 70),
                                 3000.0, r.choice(rises), yakumono) for _ in range(n))
    console.mu.mem_write(near.CASES, cases)
    console.call('falls', near.CASES, n, near.OUT)
    held = [struct.unpack_from('<4i2f', console.mu.mem_read(near.OUT, 24 * n), 24 * i) for i in range(n)]
    through = [h for h in held if h[0] < 0 <= h[1]]
    assert not through, f'{len(through)} of {n} fall through what the source holds'
    assert all(h[0] == h[1] and h[2] == h[3] == floor and h[4] == h[5] for h in held)


GROUNDS = ('StageHyrule', 'StagePupupu', 'StageBattlefield', 'StageYosterSmall')    # the Battlefield is the Duel Zone


@pytest.mark.parametrize('stage', [s for s in near.STAGES if any(g in s.name for g in GROUNDS)], ids=lambda s: s.name)
def test_without_a_platform_moved_by_code_the_two_sweeps_are_one(console, stage):
    r, n = random.Random(len(stage.lines)), 3000
    put(console, stage)
    held = near.platforms(r, stage, quiet=True)
    paths = []
    for _ in range(n):
        a = near.near_a_line(r, stage, held, (near.FLOOR, near.CEIL))
        paths += [*a, *(near.near_a_line(r, stage, held, (near.FLOOR, near.CEIL)) if r.random() < 0.3 else
                        (a[0] + r.uniform(-60, 60), a[1] + r.uniform(-90, 90)))]
    console.mu.mem_write(near.CASES, struct.pack(f'<{4 * n}f', *paths))
    assert console.call('told_apart', near.CASES, n) == 0
    assert console.call('hundred_ticks') == 0               # so nothing is counted, and "Same" does


def test_a_stage_that_switches_a_platform_on_counts_every_tick(console):
    put(console, named('StageYoster'))
    console.call('switch_on', 2)
    assert console.call('hundred_ticks') == 100
