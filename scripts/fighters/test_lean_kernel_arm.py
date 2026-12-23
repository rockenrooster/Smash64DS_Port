"""The console's joint kernel (nds_ftr_lean_kernel_arm.s) gives the C one's words, bit for bit.

The assembly, assembled with the C helpers it calls, runs in an emulated ARM (unicorn) over random skeletons: trees with
bent and straight joints, scales, joints without a site, without a transform or with the source builder's cells, locks,
the three corner formats. The C kernel composes the same on the host. Sites, worlds and answers must be the same."""
import faulthandler
import math
import random
import re
import struct
import subprocess

import pytest

import test_lean_kernel as host

unicorn = pytest.importorskip('unicorn')
from unicorn import arm_const as reg

ARM = 'C:/devkitPro/devkitARM/bin/arm-none-eabi-'
ASSEMBLY = host.ROOT / 'src/nds/nds_ftr_lean_kernel_arm.s'
CODE, HEAP, STACK = 0x02000000, 0x02200000, 0x02400000
JOINTS, DOBJS, SITES, TABLE, CELLS, WORLDS = (HEAP + 0x4000 * i for i in range(6))
COUNT = 14

# The console's DObj (sys/objtypes.h) as far as the kernel reads it; its sine table comes from the game.
STUB = host.STUB.replace('typedef struct DObj { struct DObj *parent; Vec translate, rotate, scale; } DObj;', '''
typedef struct DObj { u32 links[5]; struct DObj *parent; u32 a; Vec translate; u32 b[2]; Vec rotate; u32 c; Vec scale; } DObj;''')
SLOW = '''
void *memcpy(void *to, const void *from, size_t n) { u8 *t = to; const u8 *f = from; while (n--) *t++ = *f++; return to; }
#define gStubCells ((const s32 *)%#x)
s32 stubSlow(DObj *d, s32 *accum, s32 *cells, u32 *has_local)
{ (void)d; for (int i = 0; i < 12; i++) cells[i] = gStubCells[i]; accum[0] += 3; *has_local = 1; return 1; }
''' % CELLS
MAIN = r'''
#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
static s32 sCells[12];
static s32 slow(DObj *d, s32 *accum, s32 *cells, u32 *has_local)
{ (void)d; for (int i = 0; i < 12; i++) cells[i] = sCells[i]; accum[0] += 3; *has_local = 1; return 1; }
int main(void)
{
    enum { N = %d };
    static DObj d[N]; static NDSFtrLeanJoint j[N]; static u32 site[N][12]; u32 *sites[N]; static NDSRendererMatrix20p12 worlds[N];
    u32 head[2]; s32 parents[N], shake[2], torn; u8 bytes[N][4];
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY); _setmode(_fileno(stdout), _O_BINARY);
#endif
    while (fread(head, 4, 2, stdin) == 2) {
        s32 answer;
        fread(shake, 4, 2, stdin); fread(&torn, 4, 1, stdin); fread(sCells, 4, 12, stdin); fread(parents, 4, N, stdin); fread(bytes, 4, N, stdin);
        for (int i = 0; i < N; i++) {
            fread(&d[i].translate, 4, 9, stdin);
            d[i].parent = parents[i] < 0 ? (DObj *)1 : &d[parents[i]];
            j[i].dobj = &d[i]; j[i].parent = d[i].parent; memcpy(&j[i].depth, bytes[i], 4);
            sites[i] = site[i];
        }
        if (torn >= 0) d[torn].parent = &d[torn];
        memset(site, 0x55, sizeof(site)); memset(worlds, 0x55, sizeof(worlds));
        answer = ndsFtrLeanKernelCompose(j, N, sites, worlds, head[0], shake[0], shake[1], head[1], slow);
        fwrite(&answer, 4, 1, stdout); fwrite(site, 4, N * 12, stdout); fwrite(worlds, 4, N * 16, stdout);
    }
    return 0;
}
''' % COUNT


@pytest.fixture(autouse=True)
def quiet():
    """The emulator commits its memory from a handler of its own faults, and pytest would print each."""
    enabled = faulthandler.is_enabled()
    faulthandler.disable()
    yield
    if enabled:
        faulthandler.enable()


def parts():
    header = host.HEADER.read_text(encoding='utf-8')

    def between(a, b):
        return header[header.index(a):header.index(b, header.index(a))]
    source = host.FIXED.read_text(encoding='utf-8') + host.KERNEL.read_text(encoding='utf-8')
    source = re.sub(r'^#include <.*>$', '', source, flags=re.M).replace('extern u16 gSYSinTable[0x800];', '')
    return [f'u16 gSYSinTable[0x800] = {{{",".join(map(str, host.SINE))}}};',
            between('#define NDS_FTR_LEAN_LOCAL_NONE', '/* Slow local builder'),
            between('#define NDS_FTR_LEAN_ACCUM_ONE', '/* Composes `joint_count` joints.'),
            *re.findall(r'^#define NDS_FTR_LEAN_SITES_\w+ 0x\w+u.*$', header, re.M), source]


def console(tmp_path, assembly):
    """The console's code as (bytes, {symbol: address})."""
    c, s, elf = tmp_path / 'arm.c', tmp_path / 'arm.s', tmp_path / 'arm.elf'
    c.write_text('\n'.join([STUB, *parts(), SLOW, 'void _start(void) {}']), encoding='utf-8')
    s.write_text(assembly, encoding='utf-8')
    subprocess.run([ARM + 'gcc', '-mcpu=arm946e-s', '-marm', '-O2', '-w', '-nostdlib', '-Wl,-Ttext=%#x' % CODE, '-Wl,--no-warn-rwx-segments',
                    str(c), str(s), '-lgcc', '-o', str(elf)], check=True)
    subprocess.run([ARM + 'objcopy', '-O', 'binary', str(elf), str(tmp_path / 'arm.bin')], check=True)
    names = subprocess.run([ARM + 'nm', str(elf)], capture_output=True, text=True, check=True).stdout
    return (tmp_path / 'arm.bin').read_bytes(), {l.split()[2]: int(l.split()[0], 16) for l in names.splitlines() if len(l.split()) == 3}


def cases(count):
    rng = random.Random(20261223)
    for n in range(count):
        mask = (0, 0x40000000, 0x20000000)[n % 3] | (rng.getrandbits(COUNT) if n % 2 else 0)
        locks = int(n % 11 == 10)
        parents, depth = [-1], [0]
        for i in range(1, COUNT):
            at = i - 1                      # preorder: under the last one, or under one of those it hangs from
            while rng.random() < 0.35 and at >= 0:
                at = parents[at]
            parents.append(at)
            depth.append(depth[at] + 1 if at >= 0 else 0)
        kinds = [rng.choice([1] * 30 + [0, 2]) for _ in range(COUNT)]
        joints = []
        for i in range(COUNT):
            t = [rng.choice([0.0, -0.0, rng.uniform(-9000, 9000) if i == 0 else rng.uniform(-150, 150), rng.uniform(-1, 1) * 2.0 ** -rng.randint(0, 40)]) for _ in range(3)]
            r = [rng.choice([0.0, rng.uniform(-7, 7), rng.uniform(-400, 400), math.pi / 2 * rng.randint(-5, 5), 2.0 ** -rng.randint(0, 30)]) for _ in range(3)]
            if rng.random() < 0.4:
                r[0], r[1] = rng.choice([0.0, -0.0]), rng.choice([0.0, -0.0])
            s = [1.0] * 3
            if rng.random() < 0.2:
                s = [rng.choice([1.0, rng.uniform(-0.2, 1.8), 0.0]) for _ in range(3)]
            joints.append(struct.pack('<9f', *t, *r, *s))
        yield (mask, locks, (rng.randint(-40000, 40000), rng.randint(-40000, 40000)) if n % 4 == 0 else (0, 0),
               rng.randrange(COUNT) if n % 13 == 12 else -1, [rng.randint(-90000, 90000) for _ in range(12)], parents,
               [bytes((depth[i], rng.choice([i, i, i, 0xff]), kinds[i], 0)) for i in range(COUNT)], joints)


def compare(tmp_path, assembly, count):
    c, exe = tmp_path / 'host.c', tmp_path / 'host.exe'
    c.write_text('\n'.join([host.STUB, '#include <string.h>', *parts(), MAIN]), encoding='utf-8')
    subprocess.run(['gcc', '-O2', '-fwrapv', '-fno-strict-aliasing', '-w', str(c), '-o', str(exe)], check=True)
    todo = list(cases(count))
    blob = b''.join(struct.pack('<2I2ii12i', mask, locks, *shake, torn, *cells) + struct.pack(f'<{COUNT}i', *parents) + b''.join(info) + b''.join(joints)
                    for mask, locks, shake, torn, cells, parents, info, joints in todo)
    want = subprocess.run([str(exe)], input=blob, capture_output=True, check=True).stdout
    code, at = console(tmp_path, assembly)
    machine = unicorn.Uc(unicorn.UC_ARCH_ARM, unicorn.UC_MODE_ARM)
    machine.ctl_set_cpu_model(reg.UC_CPU_ARM_946)
    machine.mem_map(0x02000000, 0x400000)
    machine.mem_write(CODE, code)
    machine.mem_write(TABLE, b''.join(struct.pack('<I', SITES + 48 * i) for i in range(COUNT)))
    size, differ = 4 + COUNT * (48 + 64), 0
    assert len(want) == size * count
    for n, (mask, locks, shake, torn, cells, parents, info, joints) in enumerate(todo):
        table = dobjs = b''
        for i in range(COUNT):
            parent = 1 if parents[i] < 0 else DOBJS + 136 * parents[i]
            table += struct.pack('<2I', DOBJS + 136 * i, parent) + info[i]
            f = struct.unpack('<9I', joints[i])
            dobjs += struct.pack('<5I2I3I2I3II3I', *[0] * 5, DOBJS + 136 * i if torn == i else parent, 0, *f[:3], 0, 0, *f[3:6], 0, *f[6:]).ljust(136, b'\0')
        machine.mem_write(JOINTS, table)
        machine.mem_write(DOBJS, dobjs)
        machine.mem_write(SITES, b'\x55' * (48 * COUNT))
        machine.mem_write(WORLDS, b'\x55' * (64 * COUNT))
        machine.mem_write(CELLS, struct.pack('<12i', *cells))
        machine.mem_write(STACK - 64, struct.pack('<Iiiii', mask, *shake, locks, at['stubSlow']))
        kept = {r: 0x1000 + r for r in range(reg.UC_ARM_REG_R4, reg.UC_ARM_REG_R4 + 8)}
        for r, v in {reg.UC_ARM_REG_R0: JOINTS, reg.UC_ARM_REG_R1: COUNT, reg.UC_ARM_REG_R2: TABLE, reg.UC_ARM_REG_R3: WORLDS,
                     reg.UC_ARM_REG_SP: STACK - 64, reg.UC_ARM_REG_LR: CODE + 0x1ff000, **kept}.items():
            machine.reg_write(r, v)
        machine.emu_start(at['ndsFtrLeanKernelCompose'], CODE + 0x1ff000, count=200000)
        assert machine.reg_read(reg.UC_ARM_REG_SP) == STACK - 64
        assert all(machine.reg_read(r) == v for r, v in kept.items())
        got = struct.pack('<I', machine.reg_read(reg.UC_ARM_REG_R0)) + bytes(machine.mem_read(SITES, 48 * COUNT)) + bytes(machine.mem_read(WORLDS, 64 * COUNT))
        differ += got != want[n * size:(n + 1) * size]
    return differ, [struct.unpack_from('<I', want, n * size)[0] for n in range(count)]


def test_the_assembly_gives_the_same_bits(tmp_path):
    differ, answers = compare(tmp_path, ASSEMBLY.read_text(encoding='utf-8'), 3000)
    assert differ == 0
    assert 100 < answers.count(0) < 600                 # the torn trees


def test_a_mistake_is_noticed(tmp_path):
    source = ASSEMBLY.read_text(encoding='utf-8')
    for right, wrong in (('sub     r1, r1, r3', 'sub     r1, r3, r1'), ('.equ HALF, 0x2000', '.equ HALF, 0x1800'),
                         ('rsb     r2, r2, #0\n', 'mov     r2, r2\n'), ('add     r11, r11, #12\n\tcmp', 'cmp')):
        assert source.count(right) == 1, right
        assert compare(tmp_path, source.replace(right, wrong), 200)[0] > 0, right
