"""What this port wrote out by hand for the fighters, against the N64's own: numbers and tables that must be the same.

Ten weapons could be alive at once until 2026-12-24, where the N64 has room for 32: the eleventh shot was not made, and
nothing said so. The crowd's table of names lacked Giant DK's entry, and for the new fighters it shouted the name of the
one they run on, though their own chants were packed: nobody read them. A number that stands in two places is compared
here with the one it was taken from, and what the generator writes for a new fighter must have a reader."""
import pathlib
import re

import pytest

ROOT = pathlib.Path(__file__).resolve().parents[2]
SOURCE = ROOT / 'decomp/BattleShip-main/decomp/src'
pytestmark = pytest.mark.skipif(not SOURCE.exists(), reason='needs the source tree')


def text(path):
    return re.sub(r'/\*.*?\*/|//[^\n]*', ' ', path.read_text(encoding='utf-8', errors='replace'), flags=re.S)


def number(path, name):
    return int(re.search(rf'^[ \t]*#[ \t]*define[ \t]+{name}[ \t]+(\w+)', text(path), re.M)[1], 0)


def test_as_many_weapons_can_be_alive_as_on_the_n64():
    assert number(ROOT / 'include/nds/nds_startup_collision.h', 'NDS_WEAPON_POOL') == number(SOURCE / 'wp/wpdef.h', 'WEAPON_ALLOC_MAX')


def names(path, table):
    return re.findall(r'\w+', re.search(rf'\b{table}\[[^\]]*\]\s*=\s*\{{(.*?)\}}\s*;', text(path), re.S)[1])


def test_the_crowd_knows_every_fighter():
    ours = names(ROOT / 'src/import/battleship_ftpublic.c', 'dFTCommonDataPublicFighterCallFGMs')
    assert ours == names(SOURCE / 'ft/ftcommondata.c', 'dFTCommonDataPublicFighterCallFGMs')
    assert len(ours) == 27


# Not for the game: what the lab counts, and the size of the star Kirby spits out, the parent's for all of them.
UNREAD = {'lab_fallback', 'lab_fallback_count', 'star_scale'}


def test_everything_generated_for_a_new_fighter_is_read():
    header = text(ROOT / 'include/nds/nds_p4.h')
    fields = {}
    for body, struct in re.findall(r'typedef struct \w+\s*\{(.*?)\}\s*(NDSP4\w+)\s*;', header, re.S):
        for call, plain in re.findall(r'\(\*(\w+)\)\s*\([^;]*\)\s*;|(\w+)\s*(?:\[[^\]]*\]\s*)*;', body):
            fields[call or plain] = struct
    code = '\n'.join(text(p) for d in ('src', 'include') for p in sorted((ROOT / d).rglob('*')) if p.suffix in ('.c', '.h', '.inc'))
    read = set(re.findall(r'(?:->|\.)\s*(\w+)\b(?!\s*=[^=])', code))
    assert len(fields) > 60
    assert {f'{struct}.{field}' for field, struct in fields.items() if field not in read | UNREAD | {'pad'}} == set()
