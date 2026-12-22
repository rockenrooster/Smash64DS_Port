"""How much of a loaded tile a DS texture holds: the runtime's rule and the
generators' copy of it are one."""
import shutil
import subprocess
import sys
from pathlib import Path

_p = Path(__file__).resolve().parent
while _p.name != "scripts":
    _p = _p.parent
sys.path.insert(0, str(_p))
import _paths  # noqa: E402,F401
import generate_battle_static_textures as static  # noqa: E402
from source_test_helpers import function, source  # noqa: E402

EXTENTS = (1, 2, 4, 7, 8, 9, 12, 16, 24, 32, 64, 80, 128, 144)
CASES = [(mode, mask, window, extent) for mode in range(4)
         for mask in (0, 1, 2, 3, 4, 5, 7, 15, 30, 31, 40)
         for window in (0,) + EXTENTS for extent in EXTENTS]


def test_the_edges_of_the_rule():
    clamp, wrap, mirror = static.TX_CLAMP, 0, static.TX_MIRROR
    assert static.sampled_extent(clamp, 3, 8, 16) == 8      # Pikachu's walls
    assert static.sampled_extent(clamp, 2, 4, 16) == 16     # no DS edge that short
    assert static.sampled_extent(clamp, 5, 32, 32) == 32
    assert static.sampled_extent(clamp, 4, 144, 16) == 16   # its period repeats
    assert static.sampled_extent(wrap, 3, 80, 16) == 8      # Peach's Castle's roof
    assert static.sampled_extent(mirror, 3, 80, 16) == 8
    assert static.sampled_extent(wrap, 0, 80, 16) == 16     # no mask: no period


def test_the_runtime_and_the_generators_agree(tmp_path):
    root = Path(__file__).resolve().parents[2]
    rule = function(source(root / "src/nds/nds_renderer_textures_effects.c"),
                    "ndsRendererHardwareTextureSampledExtent")
    program = f"""#include <stdint.h>
#include <stdio.h>
typedef uint32_t u32;
#define NDS_RENDERER_TX_CLAMP {static.TX_CLAMP}u
{rule}
static const u32 cases[][4] = {{ {", ".join("{%d,%d,%d,%d}" % c for c in CASES)} }};
int main(void)
{{
    unsigned i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
        printf("%u\\n", ndsRendererHardwareTextureSampledExtent(
            cases[i][0], cases[i][1], cases[i][2], cases[i][3]));
    return 0;
}}
"""
    compiler = shutil.which("gcc") or shutil.which("clang")
    assert compiler, "A host C compiler is required"
    c_file, binary = tmp_path / "extent.c", tmp_path / "extent.exe"
    c_file.write_text(program)
    built = subprocess.run([compiler, "-std=c99", "-Wall", "-Werror", str(c_file), "-o", str(binary)],
                           capture_output=True, text=True, timeout=60)
    assert built.returncode == 0, built.stdout + built.stderr
    out = subprocess.run([str(binary)], capture_output=True, text=True, timeout=10)
    assert [int(x) for x in out.stdout.split()] == [static.sampled_extent(*c) for c in CASES]
