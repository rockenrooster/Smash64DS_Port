"""Which matches have motions loaded before them: ndsAnimWarmAssetMatchesRoster and
ndsAnimCacheRosterIsPair (src/port/reloc_backend_motion_cache.c), as they are."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "scripts/menus")]
from source_test_helpers import function  # noqa: E402

HARNESS = r"""
#include <stdio.h>
#include <stdlib.h>
typedef unsigned u32; typedef int s32; typedef int sb32;
#define TRUE 1
#define FALSE 0
#define NDS_COLD
#define GMCOMMON_PLAYERS_MAX 4
enum { nFTPlayerKindMan, nFTPlayerKindCom, nFTPlayerKindNot };
enum { nFTKindMario, nFTKindFox, nFTKindPlayableEnd = 11 };
enum { NDS_RELOC_ASSET_MARIO_ANIM_WAIT = 100, NDS_RELOC_ASSET_MARIO_ANIM_FIRE_FLOWER_AIR = 199,
       NDS_RELOC_ASSET_FOX_ANIM_FIRST = 200, NDS_RELOC_ASSET_FOX_ANIM_LAST = 299 };
typedef struct { struct { s32 fkind, pkind; } players[4]; } State;
static State state, *gSCManagerBattleState = &state;
static u32 contents[4];
static u32 ndsP4MatchContent(s32 player) { return contents[player]; }
"""

MAIN = r"""
int main(int argc, char **argv) {
    /* Each player as KIND or KIND:CONTENT, - for nobody. */
    for (int i = 0; i < 4; i++) {
        char *more = NULL; const char *a = argv[1 + i];
        state.players[i].pkind = a[0] == '-' ? nFTPlayerKindNot : i ? nFTPlayerKindCom : nFTPlayerKindMan;
        state.players[i].fkind = a[0] == '-' ? 0 : (s32)strtol(a, &more, 10);
        contents[i] = more && *more == ':' ? (u32)atoi(more + 1) : 0u; }
    (void)argc;
    printf("%d %d %d %d", ndsAnimCacheRosterIsPair(), ndsAnimWarmAssetMatchesRoster(150), ndsAnimWarmAssetMatchesRoster(250), ndsAnimWarmAssetMatchesRoster(7));
    gSCManagerBattleState = NULL;
    printf(" %d\n", ndsAnimWarmAssetMatchesRoster(150)); return 0; }
"""


@pytest.fixture(scope="module")
def asks():
    source = (ROOT / "src/port/reloc_backend_motion_cache.c").read_text(encoding="utf-8")
    cc = next((shutil.which(c) for c in ("gcc", "clang", "cc") if shutil.which(c)), None)
    if cc is None:
        pytest.skip("no host C compiler")
    with tempfile.TemporaryDirectory(prefix="roster-") as folder:
        path = Path(folder) / "roster.c"
        path.write_text(HARNESS + "\n".join(function(source, name) for name in (
            "ndsAnimCacheRosterIsPair", "ndsAnimWarmAssetMatchesRoster")) + MAIN)
        program = Path(folder) / "roster.exe"
        built = subprocess.run([cc, "-std=c11", "-Wall", "-Wextra", "-Werror", str(path), "-o", str(program)],
                               capture_output=True, text=True)
        assert built.returncode == 0, built.stderr
        yield lambda *who: tuple(map(int, subprocess.run([str(program), *who], capture_output=True, text=True, check=True).stdout.split()))


# A pair, Mario's motions, Fox's, a file of nobody's, before there is a match.
@pytest.mark.parametrize("who, answer", [
    (("0", "1", "0", "1"), (1, 1, 1, 1, 1)),        # Mario and Fox
    (("0", "1", "-", "-"), (1, 1, 1, 1, 1)),
    (("0", "0", "0", "0"), (1, 1, 0, 1, 1)),
    (("0", "3", "0", "3"), (1, 1, 0, 1, 1)),
    (("0", "1", "3", "0"), (0, 0, 0, 1, 1)),        # three of the game's own
    # Contents: Crash (9) on Mario, Palutena (20) on Fox, Ike (19) on Mario.
    (("0:9", "0:9", "0:9", "0:9"), (1, 0, 0, 1, 1)),
    (("0:9", "0", "0:9", "0"), (1, 1, 0, 1, 1)),    # one real Mario beside one on his base
    (("0:9", "1", "-", "1"), (1, 0, 1, 1, 1)),
    (("0:9", "1", "0", "1"), (0, 0, 0, 1, 1)),
    (("0:19", "1:20", "1", "0"), (0, 0, 0, 1, 1)),
    (("0:9", "1:20", "0:9", "1:20"), (1, 0, 0, 1, 1)),
    (("0:19", "0:9", "0", "-"), (0, 0, 0, 1, 1)),   # three fighters with one kind
])
def test_only_a_pair_with_a_real_mario_or_fox(asks, who, answer):
    assert asks(*who) == answer
