"""Which joints' worlds the hit code keeps (sNdsHbCache, src/port/nds_hurtbox_reject.c), the same on every console.

A joint's world is worked out once for as long as the fighter's joints stand, and kept in one of 64 slots; another joint
on the same slot pushes it out. The slot went by the joint's address until 24 December 2026. The battle's heap begins
elsewhere on a console with another card, and drawing and reading ahead took from it at their own time, so that a joint made
after that (a hidden part) lay elsewhere too: two consoles in one wireless match pushed out different ones, and a world made
anew is not always the one that was kept: where the source's own float walk has marked the joint in between, it comes from
that, as much as one and a half units away. A hitbox's place is such a world. A picture pushed worlds out as well, and one
console may draw a picture more than another. No match has been seen to part by this: it was found by reading.

Now the slot goes by the number of the joint's record (FTParts) in the match's pool: a block of the load, whose records only
ticks give out and take back.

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

SLOTS, DOBJ, RECORDS, TICKS = 64, 136, 148, 24
# Where the heap begins, as with 3, 50 and 70 KB of the memory gone to the card.
HEAPS = (0, 0xc00, 0xc800, 0x11800)
# What one console took in a match and another did not, or later: a page of the clips' directory, a list's spare place.
BLOCKS = (512, 17680)
MORE = r'''
enum { RECORDS = 148, HIDDEN = 3 };
static u8 sArena[0x30000] __attribute__((aligned(1024)));
int ndsJointWorldBall(DObj *joint, s32 at[3], s32 *row0);

/* A load: the pool of records, then a fighter `at` bytes on, in a heap that begins `start` bytes on; his records are the
 * pool's from `first` on. */
static Body *put(const Case *c, u32 start, u32 at, u32 first)
{
    FTParts *pool = (FTParts *)(void *)&sArena[start];
    Body *body = (Body *)(void *)&sArena[start + RECORDS * sizeof(FTParts) + at];
    u32 i;

    ndsFtrLeanSinTable();
    sFTManagerPartsAllocBuf = pool;
    gNdsBattleBetweenTicks = 0;
    gNdsHurtboxLatchEpoch++;
    make(body, c);
    for (i = 0; i < JOINTS; i++) {
        pool[first + i] = body->parts[i];
        body->dobj[i].user_data.p = &pool[first + i];
    }
    return body;
}

static u32 chance(u32 *seed) { return (*seed = *seed * 1664525u + 1013904223u) >> 16; }

static void ask(Body *body, u32 seed, u32 count)
{
    while (count-- != 0) {
        Vec3f at = { 7, -3, 11 };
        (void)ndsJointWorldPosition(&body->dobj[chance(&seed) % JOINTS], &at);
    }
}

/* A match, tick by tick. A hidden part is hung in under the root or taken out as ftMainUpdateHiddenPartID and
 * ftMainEjectHiddenPartID do it: its DObj is the one given back last, else the heap's next, and so is its record in the pool. */
static struct { Body *body; u8 *heap; DObj *dobj; FTParts *record; u32 seed; } sMatch;
static DObj *sJoint[JOINTS + HIDDEN];

DObj **begin(const Case *c, const u32 *how)
{
    Body *body = put(c, how[0], 0, how[1]);
    u32 i;

    sMatch.body = body; sMatch.heap = (u8 *)(body + 1); sMatch.dobj = NULL; sMatch.seed = how[2];
    sMatch.record = &sFTManagerPartsAllocBuf[how[1] + JOINTS];
    for (i = 0; i < HIDDEN; i++) sMatch.record[i].next = (i + 1 < HIDDEN) ? &sMatch.record[i + 1] : NULL;
    for (i = 0; i < JOINTS + HIDDEN; i++) sJoint[i] = (i < JOINTS) ? &body->dobj[i] : NULL;
    return sJoint;
}

/* One tick; `how`: the bytes that this console takes more in it. */
DObj **tick(const Case *c, const u32 *how)
{
    DObj *const root = &sMatch.body->dobj[0];
    u32 i, k;

    gNdsHurtboxLatchEpoch++;
    sMatch.heap += how[0];
    for (k = JOINTS; k < JOINTS + HIDDEN; k++) {
        DObj *d = sJoint[k];
        FTParts *parts;

        if (chance(&sMatch.seed) % 3 != 0) continue;
        if (d != NULL) {
            for (i = 1; i < JOINTS + HIDDEN; i++) if ((sJoint[i] != NULL) && (sJoint[i]->parent == d)) sJoint[i]->parent = d->parent;
            parts = d->user_data.p;
            parts->next = sMatch.record; sMatch.record = parts;
            d->alloc_free = sMatch.dobj; sMatch.dobj = d;
            sJoint[k] = NULL;
            continue;
        }
        if ((d = sMatch.dobj) != NULL) sMatch.dobj = d->alloc_free;
        else { d = (DObj *)(void *)(((u32)sMatch.heap + 7u) & ~7u); sMatch.heap = (u8 *)(d + 1); }
        parts = sMatch.record; sMatch.record = parts->next;
        memset(d, 0, sizeof(*d)); memset(parts, 0, sizeof(*parts));
        d->translate.vec.f.x = 3 * k; d->translate.vec.f.y = 5; d->scale.vec.f.x = d->scale.vec.f.y = d->scale.vec.f.z = 1.0F;
        d->parent_gobj = root->parent_gobj; d->user_data.p = parts; d->parent = root;
        for (i = 1; i < JOINTS + HIDDEN; i++) if ((sJoint[i] != NULL) && (sJoint[i]->parent == root)) sJoint[i]->parent = d;
        sJoint[k] = d;
    }
    ask(sMatch.body, sMatch.seed, 1 + chance(&sMatch.seed) % 30);
    return sJoint;
}

/* The fighter's first joint, to tell which one a slot holds. */
u32 kept(const Case *c, const u32 *how)
{
    Body *body = put(c, how[0], how[1], how[4]);
    ask(body, how[2], how[3]);
    return (u32)&body->dobj[0];
}

/* The same, then pictures: every joint in each of the ways a picture asks for one, one of them marked by the source's walk. */
u32 drew(const Case *c, const u32 *how)
{
    Body *body = put(c, how[0], how[1], 0);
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
u32 stand(const Case *c, const u32 *how) { sLast = put(c, how[0], how[1], 0); return (u32)&sLast->dobj[0]; }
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
        super().__init__(*hits.build(folder, change, 'kept drew stand places walk begin tick decide', MORE))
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

    def match(self, case, start, first, seed, when=None, block=0):
        """What each slot holds after each tick (a joint's number, past JOINTS a hidden part's), and how far from the heap's
        start the hidden parts lie; in tick `when` this console takes `block` bytes more."""
        self.mu.mem_write(OUT, struct.pack('<3I', start, first, seed))
        self.call('begin', case, OUT)
        slots, lie = [], []
        for t in range(TICKS):
            self.mu.mem_write(OUT, struct.pack('<I', block if t == when else 0))
            self.call('tick', case, OUT)
            joints = struct.unpack(f'<{JOINTS + 3}I', self.mu.mem_read(self.mu.reg_read(hits.reg.UC_ARM_REG_R0), 4 * (JOINTS + 3)))
            number = {d: k for k, d in enumerate(joints) if d}
            cache, epoch = bytes(self.mu.mem_read(self.cache, self.size)), self.word('gNdsHurtboxLatchEpoch')
            held = [struct.unpack_from('<2I', cache, k * (self.size // SLOTS)) for k in range(SLOTS)]
            slots.append([number[d] if e == epoch else None for d, e in held])
            lie.append([d and d - self.names['sArena'] - start for d in joints[JOINTS:]])
        return slots, lie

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


@pytest.mark.parametrize('kind', KINDS)
def test_a_block_that_one_console_takes_moves_no_joint(console, kind):
    """Hidden parts come and go; one console takes a block from the heap between two of them, and the parts made after it lie
    elsewhere there. The slots hold the same joints in every tick, on heaps at other places as well."""
    r, hidden, moved = random.Random(8), 0, 0
    for _ in range(6):
        case, first = hits.fighter(r, kind), r.randrange(RECORDS - JOINTS - 3)
        seed, when = r.randrange(1 << 32), r.randrange(TICKS // 2)
        slots, lie = console.match(case, 0, first, seed)
        hidden += sum(k is not None and k >= JOINTS for tick in slots for k in tick)
        for start, block in ((0, BLOCKS[0]), (0, BLOCKS[1]), (HEAPS[1], 0), (HEAPS[2], BLOCKS[1])):
            other, elsewhere = console.match(case, start, first, seed, when, block)
            assert other == slots
            moved += elsewhere != lie
    print(f'{hidden} times a hidden part was in a slot; in {moved} of 18 matches with a block one lay elsewhere')
    assert hidden > 20 and moved > 3        # it was about something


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
    (('(u32)(parts - sFTManagerPartsAllocBuf)', '(((u32)(uintptr_t)parts * 0x9E3779B1u) >> 26)'), test_heaps_at_other_places_keep_the_same_joints),
    (('ndsHbSlot(chain_parts[depth])', 'ndsHbSlot((const FTParts *)(const void *)cursor)'), test_a_block_that_one_console_takes_moves_no_joint),
    (('(gNdsBattleBetweenTicks == 0u) ? slot : &sNdsHbDrawn', 'slot'), test_a_picture_leaves_what_is_kept)))
def test_a_mistake_is_noticed(tmp_path, change, test):
    with pytest.raises(AssertionError, match='assert'):
        test(Console(tmp_path, change), 'kept')
