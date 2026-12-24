"""Which joints' worlds the hit code keeps (sNdsHbCache, src/port/nds_hurtbox_reject.c), the same on every console.

A joint's world is worked out once for as long as the fighter's joints stand, and kept in one of 64 slots; another joint
on the same slot pushes it out. The slot went by the joint's address until 24 December 2026. The battle's heap begins
elsewhere on a console with another card, so two consoles in one wireless match pushed out different ones, and a world made
anew is not always the one that was kept: where the source's own float walk has marked the joint in between, it comes from
that, as much as one and a half units away. A hitbox's place is such a world. A picture pushed worlds out as well, and one
console may draw a picture more than another. No match has been seen to part by this: it was found by reading.

The console's own code runs here in an emulated ARM (test_hit_decision.py)."""
import math
import random
import struct

import pytest

unicorn = pytest.importorskip('unicorn')

import test_hit_decision as hits
import test_slope_contour as slope
from test_hit_decision import JOINTS, KINDS, OUT
from test_slope_contour import pytestmark, quiet_faults      # noqa: F401

SLOTS, DOBJ = 64, 136
# Where the heap begins, as with 3, 50 and 70 KB of the memory gone to the card.
HEAPS = (0, 0xc00, 0xc800, 0x11800)
MORE = r'''
static u8 sArena[0x24000] __attribute__((aligned(1024)));
int ndsJointWorldBall(DObj *joint, s32 at[3], s32 *row0);

/* A fighter made `at` bytes behind the start of a heap that begins `start` bytes on. */
static Body *put(const Case *c, u32 start, u32 at)
{
    Body *body = (Body *)(void *)&sArena[start + at];

    ndsFtrLeanSinTable();
    gSYTaskmanGeneralHeap.start = &sArena[start];
    gSYTaskmanGeneralHeap.end = &sArena[start + 0xc000];
    gNdsBattleBetweenTicks = 0;
    gNdsHurtboxLatchEpoch++;
    make(body, c);
    return body;
}

static void ask(Body *body, u32 seed, u32 count)
{
    while (count-- != 0) {
        Vec3f at = { 7, -3, 11 };
        seed = seed * 1664525u + 1013904223u;
        (void)ndsJointWorldPosition(&body->dobj[(seed >> 16) % JOINTS], &at);
    }
}

/* The fighter's first joint, to tell which one a slot holds. */
u32 kept(const Case *c, const u32 *how)
{
    Body *body = put(c, how[0], how[1]);
    ask(body, how[2], how[3]);
    return (u32)&body->dobj[0];
}

/* The same, then pictures: every joint in each of the ways a picture asks for one, one of them marked by the source's walk. */
u32 drew(const Case *c, const u32 *how)
{
    Body *body = put(c, how[0], how[1]);
    u32 i;
    s32 m[4][4], at[3], row;

    ask(body, how[2], how[3]);
    if (how[4] != 0) source_func_ovl2_800EDBA4(&body->dobj[how[4]]);
    gNdsBattleBetweenTicks = 1;
    for (i = 0; i < JOINTS; i++) {
        (void)ndsJointWorldMatrix(&body->dobj[i], m, NULL);
        (void)ndsJointWorldBall(&body->dobj[i], at, &row);
    }
    ask(body, ~how[2], 24);
    gNdsBattleBetweenTicks = 0;
    return (u32)&body->dobj[0];
}

/* The place of a point on every joint of the fighter put last, the outermost joints first; and the source's walk over one. */
static Body *sLast;
u32 stand(const Case *c, const u32 *how) { sLast = put(c, how[0], how[1]); return (u32)&sLast->dobj[0]; }
u32 places(const Case *c, const u32 *how, Vec3f *out)
{
    s32 i;

    for (i = JOINTS - 1; i >= 0; i--) {
        Vec3f at = { 7, -3, 11 };
        if (ndsJointWorldPosition(&sLast->dobj[i], &at) == 0) at.x = at.y = at.z = 0;
        out[i] = at;
    }
    return 0;
}
u32 walk(const Case *c, const u32 *how) { source_func_ovl2_800EDBA4(&sLast->dobj[how[4]]); return 0; }
'''


class Console(hits.Console):
    def __init__(self, folder, change=None):
        super().__init__(*hits.build(folder, change, 'kept drew stand places walk decide', MORE))
        sizes = {l.split()[3]: int(l.split()[1], 16) for l in slope.run(slope.GCC + 'nm', '-S', folder / 't.elf').splitlines() if len(l.split()) == 4}
        self.cache, self.size = self.names['sNdsHbCache'], sizes['sNdsHbCache']

    def ask(self, entry, case, *how):
        """The number of the joint in each slot (None: none of this epoch's), and the cache as it is."""
        self.mu.mem_write(OUT, struct.pack('<5I', *how, *[0] * (5 - len(how))))
        self.call(entry, case, OUT, OUT + 64)
        first = self.mu.reg_read(hits.reg.UC_ARM_REG_R0)
        cache, epoch = bytes(self.mu.mem_read(self.cache, self.size)), self.word('gNdsHurtboxLatchEpoch')
        held = [struct.unpack_from('<2I', cache, k * (self.size // SLOTS)) for k in range(SLOTS)]
        return [(d - first) // DOBJ if e == epoch and first <= d < first + JOINTS * DOBJ else None for d, e in held], cache

    def word(self, name, value=None):
        if value is not None:
            self.mu.mem_write(self.names[name], struct.pack('<I', value))
        return struct.unpack('<I', self.mu.mem_read(self.names[name], 4))[0]

    def places(self, case, forget=False):
        if forget:
            self.mu.mem_write(self.cache, bytes(self.size))
        self.call('places', case, OUT, OUT + 64)
        return list(struct.iter_unpack('<3f', self.mu.mem_read(OUT + 64, 12 * JOINTS)))


@pytest.fixture(scope='module')
def console(tmp_path_factory):
    return Console(tmp_path_factory.mktemp('cache'))


@pytest.mark.parametrize('kind', KINDS)
def test_heaps_at_other_places_keep_the_same_joints(console, kind):
    r, used = random.Random(4), 0
    for _ in range(20):
        case, at, seed = hits.fighter(r, kind), r.randrange(0, 0x8000, 8), r.randrange(1 << 32)
        slots = [console.ask('kept', case, start, at, seed, 40)[0] for start in HEAPS]
        used = max(used, sum(s is not None for s in slots[0]))
        assert slots[1:] == slots[:1] * (len(HEAPS) - 1)
    assert used > (3 if kind == 'shrunk' else 6)        # the joints are spread over the slots


def test_outside_the_heap_the_address_counts(console):
    """The overlay's loan and the shared WRAM lie at the same addresses on every console, wherever the heap begins."""
    case = hits.fighter(random.Random(5), '')
    place = 0x20000
    slots = [console.ask('kept', case, start, place - start, 9, 40)[0] for start in HEAPS]
    assert any(s is not None for s in slots[0]) and slots[1:] == slots[:1] * (len(HEAPS) - 1)


@pytest.mark.parametrize('kind', KINDS)
def test_a_picture_leaves_what_is_kept(console, kind):
    r = random.Random(6)
    for marked in (0, 1, 4, 9):
        case, at, seed = hits.fighter(r, kind), r.randrange(0, 0x8000, 8), r.randrange(1 << 32)
        clock = {name: console.word(name) for name in ('gNdsHurtboxLatchEpoch', 'sNdsHbWorldGen')}
        before = console.ask('kept', case, 0, at, seed, 20)[1]
        for name, value in clock.items():
            console.word(name, value)
        assert console.ask('drew', case, 0, at, seed, 20, marked)[1] == before


def test_a_world_made_anew(console):
    """It is the same to the bit as the one that was kept, until the source's float walk has marked a joint on its way: this is
    why all consoles have to push out the same ones."""
    r, unlike, far = random.Random(7), 0, 0.0
    for _ in range(40):
        case = hits.fighter(r, '')
        console.ask('stand', case, 0, 0x400)
        kept = console.places(case)
        assert console.places(case) == console.places(case, forget=True) == kept
        console.ask('walk', case, 0, 0, 0, 0, r.randrange(3, JOINTS))
        for a, b in zip(kept, console.places(case, forget=True)):
            unlike, far = unlike + (a != b), max(far, math.dist(a, b))
    print(f'after the walk {unlike} of {40 * JOINTS} places are others, by {far:.2f} units at most')
    assert unlike > 100 and 0.05 < far < 3


@pytest.mark.parametrize('change, test', (
    (('    if ((at - start) < ((u32)(uintptr_t)gSYTaskmanGeneralHeap.end - start))\n', '    if (0)\n'), test_heaps_at_other_places_keep_the_same_joints),
    (('(gNdsBattleBetweenTicks == 0u) ? slot : &sNdsHbDrawn', 'slot'), test_a_picture_leaves_what_is_kept)))
def test_a_mistake_is_noticed(tmp_path, change, test):
    with pytest.raises(AssertionError):
        test(Console(tmp_path, change), 'kept')
