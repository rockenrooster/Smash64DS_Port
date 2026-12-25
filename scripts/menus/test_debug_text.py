"""The debug text on the lower screen: SELECT on the title screen, and nothing else hangs on it.

The release starts without it, a test ROM with it (NDS_BATTLE_FPS_HUD_DRAW). Consoles of a
wireless match may differ in it, so no logic tick may read the word.
"""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def source(path):
    return (ROOT / path).read_text(encoding="utf-8").replace("\r\n", "\n")


def body(text, head):
    at = text.index(head)
    return text[at:text.index("\n}\n", at)]


def test_only_what_draws_reads_the_word():
    readers = {p.relative_to(ROOT).as_posix() for d in ("src", "include") for p in (ROOT / d).rglob("*.[ch]")
               if "gNdsDebugText" in p.read_text(encoding="utf-8", errors="replace")}
    assert readers == {"include/nds/nds_lower_screen.h", "include/nds/nds_platform.h", "src/nds/nds_lower_screen.c",
                       "src/nds/nds_platform.c", "src/port/taskman_seam_battle_host.c"}
    host = source("src/port/taskman_seam_battle_host.c")
    code = re.sub(r"/\*.*?\*/", "", host, flags=re.S)
    inside = sum(re.sub(r"/\*.*?\*/", "", body(host, head), flags=re.S).count("gNdsDebugText")
                 for head in ("void ndsHostBattlePresent(void)\n{", "NDS_COLD void ndsHostBattleFinish(void)\n{"))
    assert inside == code.count("gNdsDebugText") == 3       # the picture's rows, and their end


def test_select_on_the_title_turns_it_and_counts_as_a_button():
    title = body(source("src/nds/nds_menu_shell_core.c"), "static void ndsMenuShellUpdateTitle(")
    turn = title.index("ndsPlatformDebugTextTurn();")
    assert title.rindex("(taps & NDS_INPUT_SELECT) != 0u", 0, turn) > 0
    # In front of the chain, whose last arms start the idle count anew at any button.
    assert turn < title.index("(taps & (NDS_INPUT_A | NDS_INPUT_START)) != 0u") < title.index("else if (taps != 0u)")
    assert source("src/nds/nds_menu_shell_core.c").count("ndsPlatformDebugTextTurn") == 1


def test_the_release_starts_without_it():
    assert "'NDS_BATTLE_FPS_HUD_DRAW=0'" in source("build.ps1")
    platform = source("src/nds/nds_platform.c")
    assert "u32 gNdsDebugText = NDS_BATTLE_FPS_HUD_DRAW;" in platform
    # Every periodic row goes by the word.
    rows = re.findall(r"^.*ndsPlatformPrintDebugLine\(.*$", platform, re.M)
    assert len(rows) == 4 and sum("__VA_ARGS__" in row for row in rows) == 1
