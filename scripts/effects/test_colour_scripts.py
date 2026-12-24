"""The fighters', items' and screen's colour scripts are the source's, command for command, each under the source's number.

The port keeps them as its own words (src/port/reloc_backend_source_shims.c), the source as macros
(decomp gm/gmcolscripts.c). Until 23 December 2026 fourteen were missing, so that Falcon Punch did not glow, and nine
stood under another's number: the decompilation's names of the numbers 41 to 49 (gm/gmdef.h) are in another order than
its table, and the port had gone by the names. Fox's reflector flashed like Donkey Kong's punch. The moves ask by number
(decomp relocData), so the table counts."""
import pathlib
import re

import pytest

ROOT = pathlib.Path(__file__).resolve().parents[2]
SOURCE = ROOT / 'decomp/BattleShip-main/decomp/src/gm/gmcolscripts.c'
MOVES = ROOT / 'decomp/BattleShip-main/decomp/src/relocData'
PORT = ROOT / 'src/port/reloc_backend_source_shims.c'
ENUM = ROOT / 'include/ft/fighter.h'
pytestmark = pytest.mark.skipif(not SOURCE.exists(), reason='needs the source tree')

# Electric hits on Samus and Jigglypuff: their skeletons are not on the DS, and ftParamCheckSetSkeletonColAnimID sends
# them to the common ones.
LEFT_OUT = range(24, 32)


def plain(text):
    text = re.sub(r'/\*.*?\*/', '', text, flags=re.S)
    text = re.sub(r'//[^\n]*', '', text)
    # The US version's: the rest of a region switch goes.
    return re.sub(r'#if defined\(REGION_US\)\n(.*?)(?:#else\n.*?)?#endif\n', r'\1', text, flags=re.S)


def split(text):
    """The arguments of a list, at its own commas."""
    out, depth, start = [], 0, 0
    for i, c in enumerate(text):
        depth += (c in '({') - (c in ')}')
        if c == ',' and depth == 0:
            out.append(text[start:i])
            start = i + 1
    return [x.strip() for x in out + [text[start:]] if x.strip()]


def shorthand(text):
    """The port's own macros of several commands, written out."""
    macros = {name: (split(names), body.replace('\\\n', ' ')) for name, names, body in re.findall(
        r'#define (NDS_GM_COL_(?!COMMAND_|FIELD)\w+)\(([^)]*)\)((?:[^\n]*\\\n)*[^\n]*)', text)}
    text = re.sub(r'#define (?:[^\n]*\\\n)*[^\n]*', '', text)

    def put(m):
        names, body = macros[m[1]]
        for name, value in zip(names, split(m[2]), strict=True):
            body = re.sub(rf'\b{name}\b', value, body)
        return body
    return re.sub(r'\b(%s)\(([^()]*)\)' % '|'.join(macros), put, text) if macros else text


def scripts(text, array, script, command):
    """name -> [(command, arguments)], in the file's order; both sides' spellings made one."""
    found = {}
    for name, body in re.findall(r'u32 %s(\w+)\[[^\]]*\]\s*=\s*\{(.*?)\n\};' % array, text, re.S):
        steps = []
        for one in split(body):
            m = re.fullmatch(r'%s(\w+)\((.*)\)' % command, one, re.S)
            assert m, (name, one)
            values = [x.replace(script, '') if script in x else x for x in split(m[2])]
            steps.append((m[1].replace('_', '').lower(),
                          tuple(int(x, 0) if re.fullmatch(r'-?(0x[0-9A-Fa-f]+|\d+)', x) else x for x in values)))
        found[name] = steps
    return found


def source():
    text = plain(SOURCE.read_text(encoding='utf-8'))
    table = re.search(r'dGMColScriptsDescs\[[^\]]*\]\s*=\s*\{(.*?)\n\};', text, re.S)[1]
    rows = [split(x.strip()[1:-1]) for x in split(table)]
    return (scripts(text, 'dGMColScripts', 'dGMColScripts', 'gmColCommand'),
            [(name.replace('dGMColScripts', ''), int(priority), flag) for name, priority, flag in rows])


def numbers():
    text = plain(ENUM.read_text(encoding='utf-8'))
    return {name: int(value) for name, value in re.findall(r'(nGMColAnim\w+) = (\d+)', text)}


def port(text=None):
    text = shorthand(plain(text or PORT.read_text(encoding='utf-8')))
    table = re.search(r'dGMColScriptsDescs\[[^\]]*\]\s*=\s*\{(.*?)\n\};', text, re.S)[1]
    known, rows = numbers(), {}
    for kind, plus, name, priority, flag in re.findall(
            r'\[(\w+)(?: \+ (\d+))?\]\s*=\s*\{\s*sNdsGMColScripts(\w+), (\d+), (\w+)\s*\}', table):
        at = known[kind] + int(plus or 0)
        assert at not in rows, (kind, at)
        rows[at] = (name, int(priority), flag)
    return scripts(text, 'sNdsGMColScripts', 'sNdsGMColScripts', 'NDS_GM_COL_COMMAND_'), rows


def differences(ours):
    theirs, table = source()
    mine, rows = ours
    order, wrong = list(theirs), []
    for number, row in enumerate(table):
        if row[0] != 'NULL' and number not in LEFT_OUT and rows.get(number) != row:
            wrong.append((number, row, rows.get(number)))
    for name in mine:
        want = list(theirs.get(name, []))
        if want and want[-1][0] not in ('end', 'goto', 'return'):
            # A script without an end runs on into the next.
            want.append(('goto', (order[order.index(name) + 1],)))
        if mine[name] != want:
            wrong.append((name, [x for x in zip(want, mine[name]) if x[0] != x[1]][:2], len(want), len(mine[name])))
    return wrong


def test_every_script_is_the_sources_under_its_number():
    assert differences(port()) == []


def test_two_that_have_changed_places_are_noticed():
    text = PORT.read_text(encoding='utf-8')
    swapped = text.replace('{ sNdsGMColScriptsFighterFoxSpecialLw, 60', '{ sNdsGMColScriptsFighterDonkeySpecialNLoop, 60', 1)
    assert swapped != text and [w[0] for w in differences(port(swapped))] == [numbers()['nGMColAnimFighterFoxSpecialLw']]


def test_the_moves_ask_for_their_fighters_scripts():
    """The nine numbers whose names are in the wrong order: each fighter's moves name what lies in his own row."""
    names = dict(enumerate(row[0] for row in source()[1]))
    text = (ROOT / 'decomp/BattleShip-main/decomp/src/gm/gmdef.h').read_text(encoding='utf-8')
    kinds = re.findall(r'^\s*(nGMColAnim\w+)\s*(?:=\s*(\w+))?,', plain(text[text.index('nGMColAnimCommonNull'):]), re.M)
    number, their = -1, {}
    for kind, same in kinds:
        number = their[same] if same else number + 1
        their[kind] = number
    asked = {}
    for who in ('Fox', 'Donkey', 'Samus', 'Link', 'Captain'):
        file, = MOVES.glob(f'*_{who}MainMotion.c')
        for kind in re.findall(r'SetColAnim\((\w+),', file.read_text(encoding='utf-8')):
            at = their[kind] if kind in their else int(kind, 0)
            if 41 <= at <= 50:
                asked.setdefault(who, set()).add(names[at].replace('Fighter', ''))
    assert asked['Fox'] >= {'FoxSpecialLw', 'FoxSpecialHiStart', 'FoxSpecialHi'}
    assert asked['Donkey'] == {'DonkeySpecialNLoop', 'DonkeySpecialNEnd'}
    assert asked['Samus'] == {'SamusSpecialHi', 'SamusSpecialNEnd'}
    assert 'LinkSpecialHi' in asked['Link'] and asked['Captain'] == {'CaptainSpecialN'}
