"""The sounds the original asks for: those its data name, and those its C names.

A move script is data (`ftMotionPlayFGM(...)` words in the fighters' motion files and in
the selects' submotions), and the voices of a fighter, an item's throw or a weapon's hit
are fields of their attributes. A sound only these name is asked for by number, and one
that no pack holds is silent without a word: nine were (2026-12-23), Link's landing, his
steps, his air jump, his shield drop and the voices of dizzy fighters among them. A table
of the original's C that the port wrote down as numbers is no better off: Link struck the
ground without a sound (302, dFTCommonDataDownBounceSFX).

`original_sound_ids()` reads them all from the decompilation's sources, as the REGION_US
build has them. scripts/p4/p4_audio.py packs those the main pack does not hold;
check-fgm-pack-coverage.py says so if one is left.
"""
from __future__ import annotations

import importlib.util
import re
from functools import lru_cache
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DECOMP_SRC = ROOT / "decomp" / "BattleShip-main" / "decomp" / "src"

# The move script commands that name a sound. ftMotionCommandPlaySmashVoice plays one of
# the three its fighter's attributes name.
PLAYS = frozenset((
    "ftMotionPlayFGM", "ftMotionPlayVoice", "ftMotionPlayInterruptableVoice",
    "ftMotionCommandPlayFGMStoreInfo", "ftMotionCommandPlayLoopSFXStoreInfo"))
PLAYS_NONE = frozenset((
    "ftMotionCommandStopLoopSFX", "ftMotionCommandPlaySmashVoice",
    "ftMotionCommandSetAttackCollSoundLevel"))
# The enum's last member, which a fighter without a voice names.
NO_SOUND = "nSYAudioFGMVoiceEnd"
# Named by the original's C, and in no pack for a reason.
NOT_PACKED = {
    151: "the opening's clash scene, which the port passes over (src/port/title_backend.c)",
    246: "Samus lets her last charge go as she reaches it (render-audio-fgm-phase-pack.py, "
         "SAMUS_CHARGE_UNREACHABLE_FULL_ID); only the sound test can ask for it",
}

COMMAND_RE = re.compile(r"\s*(ftMotion\w+)\(\s*([^,()]*)")
SOUND_COMMAND_RE = re.compile(r"Play|FGM|Voice|SFX|Sound")
NAME_RE = re.compile(r"\bnSYAudio(?:FGM|Voice)\w+")
# An attribute that is a bare number: `    28,  /* sfx              : 10 */`.
NUMBER_FIELD_RE = re.compile(r"\s*(\d+|0[xX][0-9a-fA-F]+)\s*,\s*/\*[^*]*sfx\b")
COMMENT_RE = re.compile(r"/\*.*?\*/|//.*")


@lru_cache(maxsize=1)
def sound_enum() -> dict[str, int]:
    """Every member of the decompilation's sound enums, as the US build counts them."""
    spec = importlib.util.spec_from_file_location(
        "check_audio_ordinals", ROOT / "scripts" / "check-audio-ordinals.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.decomp_ordinals()


def us_lines(text: str):
    """(line number, line) of what the REGION_US build compiles."""
    arms: list[bool | None] = []        # an open #if: compiled, left out, or no matter of region
    for number, line in enumerate(text.splitlines(), 1):
        word = line.strip()
        if word.startswith("#if"):
            arms.append(True if "REGION_US" in word else False if "REGION_JP" in word else None)
        elif word.startswith("#elif"):
            raise ValueError(f"line {number}: {word}: only #if and #else of a region are read")
        elif word.startswith("#else"):
            if arms[-1] is not None:
                arms[-1] = not arms[-1]
        elif word.startswith("#endif"):
            arms.pop()
        elif False not in arms:
            yield number, line


def sounds_of(text: str, enum: dict[str, int]) -> list[tuple[int, int]]:
    """(sound id, line number) for every sound one data source asks for."""
    found = []
    for number, line in us_lines(text):
        code = COMMENT_RE.sub("", line)
        command = COMMAND_RE.match(code)
        if command:
            op, value = command.group(1), command.group(2).strip()
            if op in PLAYS:
                found.append((enum[value] if value in enum else int(value, 0), number))
            elif SOUND_COMMAND_RE.search(op) and op not in PLAYS_NONE:
                raise ValueError(f"line {number}: {op}: a sound command this census does not know")
            continue
        found += [(enum[name], number) for name in NAME_RE.findall(code)]
        field = NUMBER_FIELD_RE.match(line)
        if field:
            found.append((int(field.group(1), 0), number))
    return [(sound, number) for sound, number in found if sound != enum[NO_SOUND]]


def data_sources() -> list[Path]:
    """The data files but the animations, and the selects' submotions."""
    return [path for path in sorted((DECOMP_SRC / "relocData").glob("*.c")) if "Anim" not in path.name] + \
        sorted((DECOMP_SRC / "sc" / "scsubsys").glob("scsubsysdata*.c"))


def code_sources() -> list[Path]:
    """The original's C but for its data files."""
    return [path for path in sorted(DECOMP_SRC.rglob("*.c")) if path.parent.name != "relocData"]


def original_sound_ids() -> dict[int, list[str]]:
    """Every sound id the original's data and C name, and where, but for NOT_PACKED."""
    enum = sound_enum()
    found: dict[int, list[str]] = {}
    for path in dict.fromkeys(data_sources() + code_sources()):
        text = path.read_text(encoding="utf-8", errors="replace")
        if "nSYAudio" not in text and path.parent.name != "relocData":
            continue
        try:
            rows = sounds_of(text, enum)
        except (ValueError, KeyError) as error:
            raise ValueError(f"{path.name}: {error}") from error
        for sound, number in rows:
            if sound not in NOT_PACKED:
                found.setdefault(sound, []).append(f"{path.name}:{number}")
    if len(found) < 450:
        raise ValueError(f"only {len(found)} sounds in the original: the sources have moved")
    return found
