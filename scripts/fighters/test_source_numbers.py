"""What this port wrote out by hand for the fighters, against the N64's own: numbers and tables that must be the same.

Ten weapons could be alive at once until 2026-12-24, where the N64 has room for 32: the eleventh shot was not made, and
nothing said so. A number that stands in two places is compared here with the one it was taken from."""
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
