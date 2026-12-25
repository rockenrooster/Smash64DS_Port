"""What this port wrote out by hand for the fighters, against the N64's own: numbers and tables that must be the same.

Ten weapons could be alive at once until 2026-12-24, where the N64 has room for 32: the eleventh shot was not made, and
nothing said so. The crowd's table of names lacked Giant DK's entry, and for the new fighters it shouted the name of the
one they run on, though their own chants were packed: nobody read them. A number that stands in two places is compared
here with the one it was taken from, and what the generator writes for a new fighter must have a reader.

Mario's fireball had a ground test of its own on Dream Land. It was the N64's to the bit in 1,496 of 1,500 flights, and in
the others a ball that came from outside, low over the stage's edge, sank into the ground instead of bouncing back."""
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


def test_the_pools_are_as_large_as_on_the_n64():
    code = text(ROOT / 'src/import/battleship_wpmanager_core.c')
    assert re.search(r'syTaskmanMalloc\(sizeof\(WPStruct\) \* WEAPON_ALLOC_MAX, 0x8\)', code)
    assert number(ROOT / 'include/wp/weapon.h', 'WEAPON_ALLOC_MAX') == number(SOURCE / 'wp/wpdef.h', 'WEAPON_ALLOC_MAX')
    assert number(ROOT / 'include/it/item.h', 'ITEM_ALLOC_MAX') == number(SOURCE / 'it/itdef.h', 'ITEM_ALLOC_MAX')
    targets = (ROOT / 'mk/targets.mk').read_text(encoding='utf-8')
    effects = re.findall(r'^override NDS_EFFECT_POOL := (\d+)', targets, re.M)
    assert len(effects) == 4 and {int(n) for n in effects} == {number(SOURCE / 'ef/efdef.h', 'EFFECT_ALLOC_NUM')}
    particles = text(ROOT / 'src/import/battleship_lbparticle.c')
    ours = re.search(r'#if NDS_MENU_SHELL \|\| NDS_FOUR_CPU_STRESS(.*?)#else', particles, re.S)[1]
    source = text(SOURCE / 'ef/efparticle.c')
    for name, maker in (('STRUCTS', 'Structs'), ('GENERATORS', 'Generators'), ('TRANSFORMS', 'Transforms')):
        assert re.search(rf'NDS_PARTICLE_POOL_{name} (\d+)', ours)[1] == re.search(rf'lbParticleAlloc{maker}\((\d+)', source)[1]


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


def test_shots_and_items_meet_the_ground_by_the_n64s_test():
    own = []
    for path in sorted((ROOT / 'src/import').glob('*.c')):
        macros = {}
        for line in re.sub(r'\\\r?\n', ' ', text(path)).splitlines():
            if found := re.match(r'\s*#\s*(?:define\s+(\w+)(?:\([^)]*\))?\s*(.*)|undef\s+(\w+))', line):
                macros.pop(found[3], None) if found[3] else macros.update({found[1]: found[2]})
            elif re.match(r'\s*#\s*include\s+"[^"]*decomp/src/(?:wp|it)/[^"]*"', line):
                own += [f'{path.name}: {name} -> {to}' for name, to in macros.items()
                        if re.match(r'(?:wp|it)Map|mpProcess|mpCommon|mpCollision', name) and not to.startswith('ndsBase')]
    # nds_mp_step.h: the N64's step, or its answer where nothing is near (test_near_lines.py compares the two)
    assert {o for o in own if 'NDS_MP_STEP_' not in o} == set()
