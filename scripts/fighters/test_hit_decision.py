"""Whether an attack hits a hurtbox (ndsHurtboxDecidePoints, src/port/nds_hurtbox_reject.c), against the source's own test.

The console decides nearly all pairs without the joint's matrix: on boxes laid out once a tick for all of a fighter's
hurtboxes, against which the attack's way is clipped, and on an exact one where such a box leaves it open. The answers it
gives there are final, so they have to be the ones the matrix gives, and those the source's. Its code runs here in an
emulated ARM (unicorn) beside the source's gmCollisionCheckFighterAttackDamageCollide, on fighters of random joints, some of
them scaled, shrunk, on a kept local or on the animation-lock walk, with attacks that mostly pass an edge of a box by a
little; and on limbs stretched out straight, where an attack touches the last hurtbox at its outermost corner, for it is
also asked whether any can be reached at all."""
import math
import random
import re
import struct

import pytest

unicorn = pytest.importorskip('unicorn')
from unicorn import arm_const as reg

import test_slope_contour as slope
from test_slope_contour import DECOMP, END, IN, OUT, ROOT, STACK, carry, local, pytestmark, quiet_faults      # noqa: F401

REJECT = 'src/port/nds_hurtbox_reject.c'
JOINTS, BOXES, ATTACKS = 12, 11, 8
# The sizes of the fighters the skeletons are after; `every_size` has those of all, in the game's own files.
SIZES = (1.0, 0.85, 1.12, 1.25)
KINDS = ('', 'scaled', 'kept', 'locks', 'stretched', 'shrunk', 'scaled locks')
# Samus's grapple beam: seven joints behind one that is short on every axis, on the lock walk.
# A joint of Samus's grapple beam in two of its statuses: short on all axes, and flat along one.
BEAM = ((0.04, 0.04, 0.04), (1.0, 0.99976, 0.00806))
# Joints' scales in Crash's special: he curls up to a tenth a joint, three joints deep, and lands flat, with what hangs below
# the flat joint drawn out again.
SHRUNK, FLAT, DRAWN = ((0.1, 0.1, 0.1), (0.23, 0.23, 0.23), (0.4, 0.832, 0.07), (0.855, 0.725, 0.55)), (0.5, 0.2, 0.5), (2.0, 2.0, 5.0)
# Units of radius within which the console may part from the source: it takes a cosine a quarter turn on from the sine in the
# table, the source by an index of its own, which for a negative angle is a step (of 4,096 to the turn) away; at each joint.
HAIR = 2.0
MATRIX_ONLY = ('return (boxed > 0) ? (boxed - 1) :', 'return')
SOURCE = {
    'lb/lbcommon.c': ('lbCommonSin', 'lbCommonCos'),
    'gm/gmcollision.c': ('gmCollisionCopyMatrix', 'gmCollisionTransformMatrixAll', 'gmCollisionSetMatrixNcs', 'gmCollisionGetWorldPosition',
                         'func_ovl2_800ED490', 'gmCollisionSetInvertMatrix', 'func_ovl2_800EDBA4', 'func_ovl2_800EDE00', 'func_ovl2_800EDE5C',
                         'func_ovl2_800EE24C', 'func_ovl2_800EE2C0', 'gmCollisionTestRectangle', 'gmCollisionCheckFighterAttackDamageCollide'),
}
DRIVER = r'''
#include <string.h>
#include <ft/fighter.h>
#include <sys/objman.h>
#include <nds/nds_hurtbox_pair.h>
enum { JOINTS = 12, BOXES = 11, ATTACKS = 8 };
FTParts *sFTManagerPartsAllocBuf;
typedef struct {
    f32 joint[JOINTS][9];               /* translate, rotate, scale */
    s32 parent[JOINTS], kept[JOINTS];   /* kept: on a local the source holds (ftParamSetAnimLocks) */
    s32 locks;
    struct { s32 joint; f32 offset[3], size[3]; } box[BOXES];
    struct { f32 curr[3], prev[3], size; s32 state; } attack[ATTACKS];
} Case;
typedef struct { FTStruct fp; GObj gobj; DObj dobj[JOINTS]; FTParts parts[JOINTS]; } Body;
static Body sBody[2]; static FTAttributes sAttr;
u32 gNdsFtPoseOwed, gNdsFtPoseMayOwe;
volatile u32 gNdsBattleBetweenTicks, gNdsTaskmanHeapGeneration, gNdsFtPartsLatchWrites;
extern volatile u32 gNdsHurtboxLatchEpoch;
FTStruct *ftGetStruct(GObj *g) { return g->user_data.p; }
void ndsFtPoseLookSlow(const GObj *g) { (void)g; }
void ndsFtPoseLookJointSlow(const DObj *d) { (void)d; }
void scManagerRunPrintGObjStatus(void) { }
void syDebugPrintf(const char *s, ...) { (void)s; }
float sinf(float); float cosf(float);
float __sinf(float x) { return sinf(x); }
float __cosf(float x) { return cosf(x); }
extern u16 gSYSinTable[0x800];
u16 gNdsFtrLeanSinHalf[0x400];
const u16 *ndsFtrLeanSinTable(void) { memcpy(gNdsFtrLeanSinHalf, gSYSinTable, sizeof(gNdsFtrLeanSinHalf)); return gNdsFtrLeanSinHalf; }
int ndsHurtboxDecidePoints(const Vec3f *, const Vec3f *, f32, s32, const FTDamageColl *);
int ndsJointWorldMatrix(DObj *joint, s32 m[4][4], f32 *row0);
int ndsJointWorldPosition(DObj *joint, Vec3f *vec);
void source_gmCollisionTransformMatrixAll(DObj *dobj, FTParts *parts, Mtx44f mtx);
sb32 source_gmCollisionCheckFighterAttackDamageCollide(FTAttackColl *, FTDamageColl *);
void source_func_ovl2_800EDBA4(DObj *);
void source_gmCollisionGetWorldPosition(Mtx44f mtx, Vec3f *vec);

static void make(Body *body, const Case *c)
{
    s32 i;

    memset(body, 0, sizeof(*body));
    body->gobj.user_data.p = &body->fp; body->gobj.obj = &body->dobj[0]; body->gobj.id = nGCCommonKindFighter;
    body->fp.attr = &sAttr; body->fp.fighter_gobj = &body->gobj; body->fp.is_use_animlocks = c->locks;
    for (i = 0; i < JOINTS; i++) {
        DObj *d = &body->dobj[i];
        memcpy(&d->translate.vec.f, &c->joint[i][0], 12); memcpy(&d->rotate.vec.f, &c->joint[i][3], 12);
        memcpy(&d->scale.vec.f, &c->joint[i][6], 12);
        d->parent_gobj = &body->gobj; d->user_data.p = &body->parts[i]; d->parent = i ? &body->dobj[c->parent[i]] : DOBJ_PARENT_NULL;
        body->parts[i].joint_id = i; body->fp.joints[i] = d;
        if (c->kept[i]) {
            source_gmCollisionTransformMatrixAll(d, &body->parts[i], body->parts[i].unk_dobjtrans_0x10);
            body->parts[i].transform_update_mode = 3;
        }
    }
    for (i = 0; i < BOXES; i++) {
        FTDamageColl *coll = &body->fp.damage_colls[i];
        coll->hitstatus = nGMHitStatusNormal; coll->joint_id = c->box[i].joint; coll->joint = &body->dobj[c->box[i].joint];
        memcpy(&coll->offset, c->box[i].offset, 12); memcpy(&coll->size, c->box[i].size, 12);
    }
}

/* Each joint for a picture (ndsJointWorldMatrix), then as the tick has it (ndsJointWorldPosition, or the source's floats where
 * that declines): whether there is one, its first row's length, and where its origin and the ends of its axes, 100 units long,
 * are. */
void drawn(const Case *c, f32 *out)
{
    s32 i, k, x;

    ndsFtrLeanSinTable();
    make(&sBody[0], c); make(&sBody[1], c);
    for (i = 0; i < JOINTS; i++) {
        s32 m[4][4];
        gNdsHurtboxLatchEpoch++;
        out[0] = ndsJointWorldMatrix(&sBody[0].dobj[i], m, &out[1]); out += 2;
        for (k = -1; k < 3; k++) for (x = 0; x < 3; x++) *out++ = (m[3][x] + ((k < 0) ? 0 : 100 * m[k][x])) / 4096.0F;
        gNdsHurtboxLatchEpoch++;
        for (k = -1; k < 3; k++, out += 3) {
            Vec3f at = { (k == 0) ? 100 : 0, (k == 1) ? 100 : 0, (k == 2) ? 100 : 0 };
            if (ndsJointWorldPosition(&sBody[0].dobj[i], &at) == 0) {
                source_func_ovl2_800EDBA4(&sBody[1].dobj[i]);
                source_gmCollisionGetWorldPosition(sBody[1].parts[i].mtx_translate, &at);
            }
            memcpy(out, &at, 12);
        }
    }
}

/* Each attack against the hurtboxes in turn up to the first it hits, as the searches do: the console's answer (0 none, 1 a
 * miss, 2 a hit; 3 not asked), then the source's with the radius a hair less, as it is and a hair more. */
void decide(const Case *c, u8 *out, f32 *hair)
{
    s32 a, b, k;

    ndsFtrLeanSinTable();
    gNdsHurtboxLatchEpoch++;
    ndsHbFighterChanged(&sBody[0].fp);
    make(&sBody[0], c); make(&sBody[1], c);
    memset(out, 3, 2 * ATTACKS * BOXES);
    for (a = 0; a < ATTACKS; a++, out += 2 * BOXES) for (b = 0; (b < BOXES) && ((b == 0) || (out[2 * b - 2] != 2)); b++) {
        FTAttackColl attack;
        memset(&attack, 0, sizeof(attack));
        memcpy(&attack.pos_curr, c->attack[a].curr, 12); memcpy(&attack.pos_prev, c->attack[a].prev, 12);
        attack.attack_state = c->attack[a].state;
        out[2 * b] = 1 + ndsHurtboxDecidePoints(&attack.pos_curr, &attack.pos_prev, c->attack[a].size, attack.attack_state, &sBody[0].fp.damage_colls[b]);
        for (k = -1, out[2 * b + 1] = 0; k <= 1; k++) {
            attack.size = c->attack[a].size + k * *hair;
            out[2 * b + 1] |= (source_gmCollisionCheckFighterAttackDamageCollide(&attack, &sBody[1].fp.damage_colls[b]) != FALSE) << (k + 1);
        }
    }
}
'''


def build(folder, change=None, entries='decide drawn', more=''):
    return slope.linked(folder, entries, {'driver.c': DRIVER + more, 'source.c': slope.source_unit(SOURCE), 'reject.c': slope.changed(REJECT, change)},
                        (('driver.c', '-mthumb'), ('source.c', '-mthumb'), ('reject.c', '-marm'), (ROOT / 'src/import/battleship_sys_utils.c', '-mthumb'),
                         (DECOMP / 'sys/sintable.c', '-mthumb'), (ROOT / 'src/nds/nds_hurtbox_arm.s', '-mthumb')))


class Console(slope.Console):
    def __init__(self, elf, names):
        super().__init__(elf, names)
        self.ran = {'ndsHbDecideNear': 0, 'ndsHbWorldOf': 0, 'ndsHbWorldOfLock': 0}
        for name in self.ran:
            at = names[name] & ~1
            self.mu.hook_add(unicorn.UC_HOOK_CODE, self.count, name, begin=at, end=at)

    def count(self, mu, address, size, name):
        self.ran[name] += 1

    @property
    def exact(self):
        """Pairs that went on to the joint's matrix."""
        return self.ran['ndsHbDecideNear']

    def call(self, name, case, *rest):
        self.mu.mem_write(IN, case)
        for r, v in zip((reg.UC_ARM_REG_R0, reg.UC_ARM_REG_R1, reg.UC_ARM_REG_R2), (IN, *rest)):
            self.mu.reg_write(r, v)
        self.mu.reg_write(reg.UC_ARM_REG_SP, STACK)
        self.mu.reg_write(reg.UC_ARM_REG_LR, END)
        self.mu.emu_start(self.names[name] | 1, END)

    def decide(self, case):
        size = struct.unpack_from('<f', case, 24)[0]         # the root's scale: his bones are as much longer, and a step of their turns
        self.mu.mem_write(OUT - 4, struct.pack('<f', HAIR * max(1.0, size / max(SIZES))))
        self.call('decide', case, OUT, OUT - 4)
        return list(struct.iter_unpack('<2B', bytes(self.mu.mem_read(OUT, 2 * ATTACKS * BOXES))))

    def drawn(self, case):
        """For each joint: whether a picture gets it, the length of its first row, four points of it, the same as the tick has them."""
        self.call('drawn', case, OUT)
        v = struct.unpack(f'<{26 * JOINTS}f', self.mu.mem_read(OUT, 104 * JOINTS))
        points = lambda k: [v[k + 3 * i:k + 3 * i + 3] for i in range(4)]
        return [(v[k], v[k + 1], points(k + 2), points(k + 14)) for k in range(0, 26 * JOINTS, 26)]


def every_size():
    """Each size a fighter of the game has (FTAttributes.size, the first number in its main file). Giant Donkey Kong's is 2.0,
    and no attack hit him from 21 to 31 December 2026: these tests went up to 1.25."""
    sizes = {}
    for path in sorted((DECOMP / 'relocData').glob('*Main.c')):
        found = re.search(r'^\s*([\d.]+)f?, /\* size \*/', path.read_text(encoding='utf-8', errors='replace'), re.M)
        if found:
            sizes[path.stem.split('_', 1)[1][:-4]] = float(found[1])
    return sizes


def fighter(r, kind, sizes=SIZES):
    """A skeleton with its hurtboxes and eight attacks near them; kind: one of KINDS."""
    if kind == 'stretched':
        return stretched(r, sizes)
    turn = lambda s: tuple(r.uniform(-s, s) for _ in range(3))
    size, small = r.choice(sizes), 0
    joints, parents, kept = [((r.uniform(-3000, 3000), r.uniform(-500, 3000), 0.0), (0.0, r.choice((-1, 1)) * math.pi / 2, 0.0), (size,) * 3)], [0], [0] * JOINTS
    for i in range(1, JOINTS):
        parents.append(max(0, i - r.choice((1, 1, 1, 2, 3))))
        scale = (1.0, 1.0, 1.0)
        if kind == 'beam locks' and i == 5:
            scale = r.choice(BEAM)
        if 'scaled' in kind and r.random() < 0.4:
            scale = tuple(r.uniform(0.6, 1.7) for _ in range(3)) if r.random() < 0.6 else (r.uniform(0.5, 2.0),) * 3
        if kind == 'shrunk' and joints[parents[i]][2] == FLAT:
            scale = DRAWN
        elif kind == 'shrunk' and small < 3 and r.random() < 0.35:
            scale, small = r.choice((*SHRUNK, FLAT)), small + 1
        joints.append(((r.uniform(-10, 130), r.uniform(-25, 25), r.uniform(-25, 25)), turn(3.1 if r.random() < 0.3 else 0.9), scale))
        kept[i] = int(kind == 'kept' and r.random() < 0.3)
    boxes = [(r.randrange(1, JOINTS), tuple(r.uniform(-25, 45) for _ in range(3)), tuple(r.choice((r.uniform(12, 70), 40.0)) for _ in range(3)))
             for _ in range(BOXES)]

    def world(joint, p):
        while True:
            p = carry(p, local(joints[joint]))
            if joint == 0:
                return p
            joint = parents[joint]

    attacks = []
    for _ in range(ATTACKS):
        joint, offset, half = r.choice(boxes)
        radius = r.choice((r.uniform(10, 60), r.uniform(60, 260), 100.0))
        origin, rows = world(joint, (0, 0, 0)), [math.dist(world(joint, [k == c for c in range(3)]), world(joint, (0, 0, 0))) for k in range(3)]
        if min(rows) < 0.002:
            attacks.append(struct.pack('<7fi', *origin, *origin, radius, 3))
            continue
        reach = [h + radius / n for h, n in zip(half, rows)]
        if r.random() < 0.7:            # a way past an edge, with a little between
            along = r.randrange(3)
            a, b = [k for k in range(3) if k != along]
            by = r.choice((0.0, r.uniform(-0.3, 0.3), r.uniform(-6, 6), r.uniform(0, 40)))
            p, d = [0.0] * 3, [0.0] * 3
            sa, sb = r.choice((-1, 1)), r.choice((-1, 1))
            p[a], p[b], p[along] = sa * (reach[a] + by / rows[a]), sb * (reach[b] + by / rows[b]), r.uniform(-0.9, 0.9) * reach[along]
            d[a], d[b], d[along] = sa * r.uniform(0.1, 1) / rows[a], -sb * r.uniform(0.1, 1) / rows[b], r.uniform(-1, 1) / rows[along]
            s, t = r.uniform(5, 400), r.uniform(5, 400)
            ends = [[p[k] + d[k] * s for k in range(3)], [p[k] - d[k] * t for k in range(3)]]
        else:
            ends = [[r.uniform(-1.8, 1.8) * reach[k] for k in range(3)] for _ in range(2)]
            if r.random() < 0.3:        # an attack begun this tick; where it was does not count
                ends[1] = [v + r.uniform(-90, 90) / n for v, n in zip(ends[0], rows)]
        curr, prev = (world(joint, [offset[k] + e[k] for k in range(3)]) for e in ends)
        attacks.append(struct.pack('<7fi', *curr, *prev, radius, r.choice((2, 3, 3, 3))))
    data = b''.join(struct.pack('<9f', *t, *a, *s) for t, a, s in joints) + struct.pack('<12i', *parents) + struct.pack('<12i', *kept)
    data += struct.pack('<i', 'locks' in kind) + b''.join(struct.pack('<i6f', j, *o, *h) for j, o, h in boxes)
    return data + b''.join(attacks)


def stretched(r, sizes=SIZES):
    """A straight chain of bones; attacks that just touch the hurtbox at its end from beyond."""
    size, way = r.choice(sizes), r.choice(((1, 0, 0), (0, -1, 0), (0, 0, 1), (0.6, 0.64, -0.48)))
    joints = [((r.uniform(-3000, 3000), r.uniform(-500, 3000), 0.0), (0.0, r.choice((-1, 1)) * math.pi / 2, 0.0), (size,) * 3)]
    for _ in range(1, JOINTS):
        bone = r.uniform(5, 90)
        joints.append((tuple(bone * w for w in way), (0.0, 0.0, 0.0), (1.0, 1.0, 1.0)))
    half = r.choice(((r.uniform(5, 60), 1.0, 1.0), tuple(r.uniform(5, 60) for _ in range(3))))
    boxes = [(JOINTS - 1, (0.0, 0.0, 0.0), half)] + [(j, (0.0, 0.0, 0.0), (5.0, 5.0, 5.0)) for j in range(1, BOXES)]
    attacks = []
    for _ in range(ATTACKS):
        radius, inside = r.choice((5.0, r.uniform(5, 60), r.uniform(60, 260))), r.choice((3.0, 6.0, 12.0))
        p = [math.copysign(max(0.0, half[k] + radius / size - inside), way[k] or r.choice((-1, 1))) for k in range(3)]
        for j in range(JOINTS - 1, -1, -1):
            p = carry(p, local(joints[j]))
        attacks.append(struct.pack('<7fi', *p, *p, radius, 3))
    data = b''.join(struct.pack('<9f', *t, *a, *s) for t, a, s in joints) + struct.pack('<12i', 0, *range(JOINTS - 1)) + bytes(4 * JOINTS)
    return data + bytes(4) + b''.join(struct.pack('<i6f', j, *o, *h) for j, o, h in boxes) + b''.join(attacks)


def compare(console, matrix, seed, count, kind, sizes=SIZES):
    """What became of the pairs: asked, hits (the source's), near (went on to the joint's matrix), floats (that gave none
    either), unlike (another answer than the matrix's), wrong (another than the source's)."""
    r, n, before = random.Random(seed), dict.fromkeys(('asked', 'hits', 'near', 'floats', 'unlike', 'wrong'), 0), console.exact
    for _ in range(count):
        case = fighter(r, kind, sizes)
        for (said, source), (exact, _) in zip(console.decide(case), matrix.decide(case)):
            if said == 3:
                continue
            n['asked'] += 1
            n['hits'] += (source >> 1) & 1
            n['floats'] += said == 0
            n['unlike'] += said != exact and 0 < exact < 3
            # Where a hair of radius would turn the source's answer, either is right.
            n['wrong'] += said != 0 and source in (0, 7) and (said == 2) != (source == 7)
    return {**n, 'near': console.exact - before}


@pytest.fixture(scope='module')
def console(tmp_path_factory):
    return Console(*build(tmp_path_factory.mktemp('hits')))


@pytest.fixture(scope='module')
def matrix(tmp_path_factory):
    return Console(*build(tmp_path_factory.mktemp('matrix'), MATRIX_ONLY))


@pytest.mark.parametrize('kind', KINDS)
def test_the_answer_is_the_matrix_s_and_the_source_s(console, matrix, kind):
    n = compare(console, matrix, 3, 200, kind)
    print(kind or 'turned', n)
    assert n['unlike'] == n['wrong'] == 0
    assert n['hits'] > 500
    # What the boxes are for: the attacks here are aimed at edges, and still few pairs come within a quarter of a unit of one.
    # Joints shrunk below a quarter or grown past four have no matrix in fixed point; within four units of such a hurtbox
    # the float code is asked, and only there.
    assert n['near'] < {'shrunk': 0.09, 'scaled': 0.05, 'scaled locks': 0.05}.get(kind, 0.02) * n['asked']


@pytest.mark.parametrize('kind', KINDS)
@pytest.mark.parametrize('sizes', (tuple(sorted(set(every_size().values()))), (2.0,), (0.3, 0.5, 1.7, 1.99, 2.01, 2.6, 3.3, 3.99)),
                         ids=('the cast', 'giant', 'any'))
def test_a_fighter_of_any_size_is_hit(console, matrix, kind, sizes):
    """The kernel takes sizes from a quarter to below four; what it lays out inside out answers "a miss" and is believed."""
    n = compare(console, matrix, 5, 60, kind, sizes)
    print(kind or 'turned', sizes, n)
    assert n['unlike'] == n['wrong'] == 0
    assert n['hits'] > 100
    # A big fighter is not left to the slow way either: where his joints are only turned, the boxes answer.
    assert kind in ('scaled', 'shrunk', 'scaled locks') or n['near'] < 0.03 * n['asked']


def test_the_sizes_are_the_game_s():
    sizes = every_size()
    assert len(sizes) > 24 and sizes['GDonkey'] == max(sizes.values()) == 2.0 and min(sizes.values()) > 0.25


@pytest.mark.parametrize('kind', ('', 'kept', 'locks'))
def test_what_hangs_on_a_giant_is_drawn_where_he_is(console, kind):
    r = random.Random(9)
    for _ in range(40):
        for has, row, picture, tick in console.drawn(fighter(r, kind, (2.0,))):
            assert has and max(map(math.dist, picture, tick)) < 2.0


@pytest.mark.parametrize('kind', ('', 'scaled', 'kept', 'locks', 'scaled locks', 'beam locks'))
def test_what_hangs_on_a_joint_is_drawn_where_the_tick_has_it(console, kind):
    """An effect and a held item get the joint from the hit boxes' kernel, not from the walk the tick uses: near enough for
    a picture, and without that walk on the lock walk (whatever its joints' scales) and where the joints are only turned."""
    r, far, long, given = random.Random(8), 0.0, 0.0, 0
    before = console.ran['ndsHbWorldOf'] + console.ran['ndsHbWorldOfLock']
    for _ in range(100):
        for has, row, picture, tick in console.drawn(fighter(r, kind)):
            if has:
                given += 1
                far = max(far, *map(math.dist, picture, tick))
                length = math.dist(tick[0], tick[1]) / 100
                long = max(long, abs(row - length) / max(length, 1.0))
    walks = console.ran['ndsHbWorldOf'] + console.ran['ndsHbWorldOfLock'] - before
    print(kind or 'turned', f'{given} joints, at most {far:.2f} units and {long:.4f} of a row off, {walks - 48 * 100} walks')
    assert given > (900 if kind == 'scaled' else 1199)
    # Where the tick's own walk declines, the source's floats are held against it, with their cosine (HAIR); and the joints
    # of 'scaled locks' grow up to five times.
    assert far < {'beam locks': 2.5, 'scaled locks': 4.5}.get(kind, 1.0) and long < 0.01
    assert kind == 'scaled' or walks == 48 * 100            # those of the comparison: four points of twelve joints


@pytest.mark.parametrize('change', (
    ('(NDS_HB_MARGIN_Q12 + (most[k] >> 7));', '-NDS_HB_MARGIN_Q12;'),
    ('v->plain = (v->askew == 0u) ? turned : 0u;', 'v->plain = v->boxes;'),
    ('box->lean[k] : NDS_HB_Q14_ONE);', 'NDS_HB_Q14_ONE : NDS_HB_Q14_ONE);'),
    ('NDS_CFX_DIV64((int64_t)length << 4, nscale[k]) : NDS_HB_Q14_ONE;', 'NDS_HB_Q14_ONE : NDS_HB_Q14_ONE;'),
    ('(((am->radius >> 8) * ((v->wide != 0u) ? 12 : 7)) >> 1) + span;', '((am->radius >> 8) * 2) + span;'),
    ('far += (u32)(v[0] + v[1] + v[2]) * 8u;', 'far += 8u;'),
))
def test_a_mistake_is_noticed(tmp_path, matrix, change):
    console = Console(*build(tmp_path, change))
    assert sum(compare(console, matrix, 3, 60, kind)['unlike'] for kind in ('', 'scaled', 'locks', 'stretched')) > 0
