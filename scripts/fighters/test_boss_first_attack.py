"""Master Hand's first attack reads in front of a table (battleship_ftboss.c):
the port's tables answer as the N64's memory does.

The declarations and the tables are the port's and the source's own text, so a
table that moves, or a compiler that turns them round again, fails here."""
import re
import shutil
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PORT = ROOT / "src/import/battleship_ftboss.c"
SOURCE = ROOT / "decomp/BattleShip-main/decomp/src/ft/ftchar/ftboss/ftbosswait.c"
TABLES = ("dFTBossWaitRandomGround", "dFTBossWaitRandomNoGround", "dFTBossWaitRandomArrayLookup")

MAIN = r"""
#include <stdio.h>
/* The bytes at 0x80188DDC..0x80188E0F of the original. */
static const u8 n64[] = {
    0, 3, 3, 4, 7, 3, 10, 1,  0, 3, 11, 2, 7, 3, 10, 1,
    1, 2, 3, 0, 2, 3, 0, 1, 3, 0, 1, 2,  0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
int main(void) {
    /* (volatile: the compiler may take two arrays never to touch.) */
    const u8 *volatile base = &dFTBossWaitRandomGround[0][0];
    const u8 *volatile no_ground = &dFTBossWaitRandomNoGround[0][0];
    const u8 *volatile array_lookup = &dFTBossWaitRandomArrayLookup[0];
    unsigned i, r, bad = 0;
    int id, seen[256] = {0}, todo[256], n = 0;
    for (i = 0; i < sizeof(n64); i++) bad += base[i] != n64[i];
    bad += no_ground != base + 8;
    bad += array_lookup != base + 16;
    /* Every state he can come to from -1 reads inside those bytes, and from the
     * third choice on inside the tables. */
    todo[n++] = -1;
    for (i = 0; i < (unsigned)n; i++) {
        for (r = 0; r < 3; r++) {
            id = array_lookup[todo[i] * 3 + (int)r];
            if (16 + todo[i] * 3 + (int)r >= (int)sizeof(n64) || 8 + id * 2 + 1 >= (int)sizeof(n64)) bad += 100;
            if (!seen[id]) { seen[id] = 1; todo[n++] = id; }
        }
    }
    printf("%u", bad);
    for (i = 0; i < 256; i++) if (seen[i]) printf(" %u", i);
    return 0;
}
"""


def test_the_tables_answer_as_on_the_n64(tmp_path):
    port, source = PORT.read_text(encoding="utf-8"), SOURCE.read_text(encoding="utf-8")
    declared = port[port.index("#define NDS_BOSS_WAIT_TABLES"):port.index("u8 gNdsFTBossWaitZeros")]
    declared = "\n".join(l for l in declared.splitlines() if not l.startswith("#include"))
    tables = "\n".join(re.search(r"^u8 " + name + r"\[.*?\n\};", source, re.M | re.S).group(0) for name in TABLES)
    zeros = re.search(r"^u8 gNdsFTBossWaitZeros.*?;", port, re.M | re.S).group(0)
    cc = next(c for c in ("gcc", "clang", "cc") if shutil.which(c))
    for level in ("-O0", "-O2", "-Os"):
        code = tmp_path / "boss.c"
        code.write_text("typedef unsigned char u8;\n" + declared + "\n" + tables + "\n" + zeros + "\n" + MAIN)
        binary = tmp_path / f"boss{level}.exe"
        subprocess.run([cc, level, "-fdata-sections", str(code), "-o", str(binary)], check=True)
        out = subprocess.run([str(binary)], capture_output=True, text=True, check=True).stdout
        assert out == "0 0 1 2 3 10", (level, out)


def test_the_overlay_takes_the_section():
    script = (ROOT / "linker/nds_frontend_overlay.ld").read_text(encoding="utf-8")
    assert ".data.ftbosswait" in script
    for name in TABLES:
        assert ".data." + name not in script
