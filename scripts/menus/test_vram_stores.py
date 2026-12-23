"""scripts/check_vram_stores.py on small linked programs: the function as it is in the source,
and as it was, when the compiler made a memset of its loop."""
from pathlib import Path
import shutil
import subprocess
import sys

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "scripts"), str(ROOT / "scripts/menus")]
import check_vram_stores as tool  # noqa: E402
from source_test_helpers import function  # noqa: E402

HEAD = """
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned u32; typedef int s32;
#define TRUE 1
#define FALSE 0
#define SPRITE_GFX 0x06400000
"""
# What is around it: the file's own first function, the caller, and the two it must not call.
REST = """
void *memset(void *to, int with, __SIZE_TYPE__ bytes) { volatile u8 *p = to; while (bytes--) *p++ = (u8)with; return to; }
void *memcpy(void *to, const void *from, __SIZE_TYPE__ bytes) { volatile u8 *p = to; const u8 *q = from; while (bytes--) *p++ = *q++; return to; }
void ndsIFCommonNativeOamInit(void) {}
s32 ndsIFCommonNativeOamTakeStream(u32 index, const u16 *stream, u32 words) { return ndsIFCommonUnpack(stream, words, index, 512u) + ndsIFCommonUnpack(stream, words, 4096u, 1024u); }
void _start(void) { ndsIFCommonNativeOamInit(); (void)ndsIFCommonNativeOamTakeStream(0u, (const u16 *)0x02000000, 9u); }
"""


def linked(folder: Path, body: str) -> bytes:
    cc = shutil.which("arm-none-eabi-gcc") or shutil.which("C:/devkitPro/devkitARM/bin/arm-none-eabi-gcc.exe")
    if cc is None:
        pytest.skip("no ARM compiler")
    source, program = folder / "vram.c", folder / "vram.elf"
    source.write_text(HEAD + body + REST)
    built = subprocess.run([cc, "-march=armv5te", "-mtune=arm946e-s", "-mthumb", "-O2", "-nostdlib", "-Wl,--emit-relocs",
                            str(source), "-o", str(program)], capture_output=True, text=True)
    assert built.returncode == 0, built.stderr
    return program.read_bytes()


def test_the_source_has_no_byte_stores_and_the_old_one_had(tmp_path):
    body = function((ROOT / "src/nds/nds_ifcommon_oam_status.c").read_text(encoding="utf-8"), "ndsIFCommonUnpack")
    assert tool.faults(linked(tmp_path, body)) == []
    assert body.count("volatile u16 *") == 2
    old = body.replace("volatile u16 *const", "u16 *const").replace("volatile u16 *", "u16 *")
    found = tool.faults(linked(tmp_path, old))
    assert found and all("ndsIFCommonUnpack calls mem" in line for line in found)


def test_a_function_that_is_gone_is_a_fault_too(tmp_path):
    body = function((ROOT / "src/nds/nds_ifcommon_oam_status.c").read_text(encoding="utf-8"), "ndsIFCommonUnpack")
    renamed = linked(tmp_path, body.replace("ndsIFCommonUnpack", "ndsIFCommonUnpackBank") +
                     "\n#define ndsIFCommonUnpack ndsIFCommonUnpackBank\n")
    assert len(tool.faults(renamed)) == 1 and "ndsIFCommonUnpack is not in the program" in tool.faults(renamed)[0]
