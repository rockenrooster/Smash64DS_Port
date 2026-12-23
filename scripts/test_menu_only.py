"""What scripts/tools/menu_only.py lets go into the memory a battle borrows: on a small
program drawn by hand, and the linker script it writes to."""
import collections
import sys
from pathlib import Path
from types import SimpleNamespace

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / 'scripts/tools'))
import menu_only                                                    # noqa: E402

FUNCTION, TABLE = 2, 1
MAIN, SELECT, RESULTS, DATA = 1, 2, 3, 4


def program(calls, taken=(), where=None, size=100, tables=()):
    """An Image of {name: names it uses}: `where` gives the section of all but the main program's."""
    image = menu_only.Image.__new__(menu_only.Image)
    names = sorted(set(calls) | {n for v in calls.values() for n in v})
    at = {n: 16 * i for i, n in enumerate(names)}
    where = where or {}
    image.at = {at[n]: SimpleNamespace(name=n, size=size, kind=TABLE if n in tables else FUNCTION,
                                       section_index=where.get(n, MAIN)) for n in names}
    image.section = {MAIN: '.main', SELECT: '.ovl.frontend.select', RESULTS: '.ovl.frontend.results', DATA: '.main.rw'}
    image.names, image.named_by = collections.defaultdict(set), collections.defaultdict(set)
    for n, used in calls.items():
        for u in used:
            image.names[at[n]].add(at[u])
            image.named_by[at[u]].add(at[n])
    image.loose, image.taken, image.placed = set(), {at[n] for n in taken}, set()
    image.input = {at[n]: (('.rodata.' if n in tables else '.text.') + n, 'some.o') for n in names}
    return image


def moved(image):
    parts = menu_only.movable(image)
    return {image.at[a].name: next(iter(parts[a])) for a in menu_only.chosen(image, parts)}


def test_what_only_a_menu_reaches_moves():
    got = moved(program({'main': ['battle'], 'battle': ['shared'], 'menu': ['list', 'shared'], 'list': ['row', 'rows']},
                        where={'menu': SELECT}, tables=['rows']))
    assert got == {'list': 'select', 'row': 'select', 'rows': 'select'}


def test_two_menus_of_two_parts_keep_it_resident():
    got = moved(program({'main': [], 'menu': ['list', 'both'], 'results': ['both']}, where={'menu': SELECT, 'results': RESULTS}))
    assert got == {'list': 'select'}


def test_a_handler_a_menu_hands_out_stays_with_all_it_calls():
    """The radio's: a menu opens the link, a battle receives through it."""
    got = moved(program({'main': [], 'menu': ['open'], 'open': ['handler'], 'handler': ['take']},
                        taken=['handler'], where={'menu': SELECT}))
    assert got == {'open': 'select'}


def test_what_a_resident_table_names_stays():
    got = moved(program({'main': ['setup'], 'setup': ['start'], 'menu': ['start', 'own']}, where={'menu': SELECT, 'setup': DATA},
                        tables=['setup']))
    assert got == {'own': 'select'}


def test_too_small_to_name_unless_a_moved_one_needs_its_caller():
    image = program({'main': [], 'menu': ['small', 'tiny'], 'small': ['big']}, where={'menu': SELECT})
    for s in image.at.values():
        s.size = {'small': 8, 'tiny': 8}.get(s.name, 100)
    assert moved(image) == {'big': 'select', 'small': 'select'}


def test_the_linker_script_has_each_part_once():
    text = menu_only.SCRIPT.read_text(encoding='utf-8')
    assert sorted(part for _, part, _ in menu_only.MARK.findall(text)) == sorted(menu_only.PARTS.values())
    names = [n for _, _, body in menu_only.MARK.findall(text) for n in body.split() if n.startswith('.') and not n.endswith('*')]
    assert len(names) > 100 and len(set(names)) == len(names)


def test_a_row_by_hand_is_told_from_the_lists():
    """What a ROM has in the overlay by a list of ours is looked at anew, whatever the lists say by now."""
    by_hand = menu_only.rows_by_hand('''
        /* :whole.o (.text.not_this) */
        :whole.o (.text .text.* .rodata.*)
        :part.o (.text.one
            .bss.table)
        /* menu_only.py select { */
        :part.o (.text.two .text.two.*)
        /* } */
''')
    assert by_hand('.text.any', 'whole.o') and by_hand('.text.one', 'part.o') and by_hand('.bss.table', 'part.o')
    assert not by_hand('.text.two', 'part.o') and not by_hand('.data.x', 'whole.o') and not by_hand('.text.any', 'other.o')
