"""ndsGxsBurst (nds_gx_stream.c) copies exactly the words it is told to, eight at a time.

Every list that is copied into a frame's words goes through its ldm and stm. The function is compiled from the source for
the console and run in an emulated ARM: every length around its edges, nothing written before or behind, the place behind
the copy returned, and the registers its caller keeps left alone."""
import faulthandler
import random
import subprocess
from pathlib import Path

import pytest

unicorn = pytest.importorskip('unicorn')
from unicorn import arm_const as reg

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / 'src/nds/nds_gx_stream.c'
ARM = 'C:/devkitPro/devkitARM/bin/arm-none-eabi-'
CODE, FROM, TO, STACK = 0x02000000, 0x02010000, 0x02020000, 0x02040000
KEPT = [getattr(reg, f'UC_ARM_REG_R{n}') for n in range(4, 12)]


@pytest.fixture(autouse=True)
def quiet():
    """The emulator commits its memory from a handler of its own faults, and pytest would print each."""
    enabled = faulthandler.is_enabled()
    faulthandler.disable()
    yield
    if enabled:
        faulthandler.enable()


def test_every_length_is_copied_whole(tmp_path):
    text = SOURCE.read_text(encoding='utf-8')
    at = text.index('static uint32_t *__attribute__((noinline, target("arm")))\nndsGxsBurst(')
    c, obj, raw = tmp_path / 'burst.c', tmp_path / 'burst.o', tmp_path / 'burst.bin'
    c.write_text('#include <stdint.h>\n' + text[at:text.index('\n}\n', at) + 3].replace('static ', '', 1), encoding='utf-8')
    subprocess.run([ARM + 'gcc', '-O2', '-march=armv5te', '-mtune=arm946e-s', '-mthumb', '-c', str(c), '-o', str(obj)], check=True)
    subprocess.run([ARM + 'objcopy', '-O', 'binary', '--only-section=.text', str(obj), str(raw)], check=True)
    machine = unicorn.Uc(unicorn.UC_ARCH_ARM, unicorn.UC_MODE_ARM)
    machine.ctl_set_cpu_model(reg.UC_CPU_ARM_946)
    machine.mem_map(0x02000000, 0x80000)
    machine.mem_write(CODE, raw.read_bytes())
    rng = random.Random(20261223)
    for count in list(range(1, 70)) + [105, 1023, 1024, 3700]:
        words, before = rng.randbytes(count * 4), rng.randbytes((count + 32) * 4)
        machine.mem_write(FROM, words)
        machine.mem_write(TO - 64, before)
        for n, r in enumerate(KEPT):
            machine.reg_write(r, 0x1000 + n)
        for r, value in ((reg.UC_ARM_REG_R0, TO), (reg.UC_ARM_REG_R1, FROM), (reg.UC_ARM_REG_R2, count),
                         (reg.UC_ARM_REG_SP, STACK), (reg.UC_ARM_REG_LR, CODE + 0x8000)):
            machine.reg_write(r, value)
        machine.emu_start(CODE, CODE + 0x8000)
        after = bytes(machine.mem_read(TO - 64, len(before)))
        assert after[:64] == before[:64] and after[64 + count * 4:] == before[64 + count * 4:], count
        assert after[64:64 + count * 4] == words, count
        assert machine.reg_read(reg.UC_ARM_REG_R0) == TO + count * 4, count
        assert machine.reg_read(reg.UC_ARM_REG_SP) == STACK
        assert [machine.reg_read(r) for r in KEPT] == [0x1000 + n for n in range(len(KEPT))], count
