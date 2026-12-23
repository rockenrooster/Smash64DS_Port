"""Code only a menu runs, out of the memory a battle needs.

  python scripts/tools/menu_only.py ELF [--write]

A VS battle borrows the frontend overlay's range for its fighters' files, and what
does not fit there comes off its heap. So a function that only menus run costs a
battle its size in the main image and nothing in the overlay. The overlay's linker
script names whole files by hand; this names the single functions and constant
tables of all the other files that nothing reaches but overlay code, and writes them
into linker/nds_frontend_overlay.ld between the marks.

ELF is any linked ROM of the menus (a play or walk build) with its .map beside it;
one that failed the overlay check will do. Everything the main program reaches
without passing the overlay stays where it is, and so does a function whose address
is taken anywhere, with all it reaches: a menu may hand it to somebody who calls it
in a battle (the radio's receive handler). MENU_ENTRIES are the exceptions: resident
code names them, but only calls them while a menu's scene runs. Each such pair of
names has its reason in scripts/frontend_overlay_allowlist.json.

The overlay's parts are borrowed one by one (see the linker script), so a piece goes
into the one part that reaches it, and what two parts reach stays resident. A build
in which a battle has come to need a piece fails its overlay check: run this again.
"""
import argparse
import bisect
import collections
import fnmatch
import re
import struct
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / 'scripts'))
import check_frontend_overlay as overlay                            # noqa: E402

SCRIPT = REPO / 'linker/nds_frontend_overlay.ld'
PARTS = {'.ovl.frontend.training': 'training', '.ovl.frontend.head': 'head', '.ovl.frontend': 'middle',
         '.ovl.frontend.results': 'results', '.ovl.frontend.select': 'select'}
MENU_ENTRIES = {
    'ndsOpeningRoomRecordDObjDrawIn', 'ndsOpeningRoomRecordDrawCamera', 'ndsOpeningRoomProbeSymbols',
    'mnStartupStartScene', 'dMNStartupTaskmanSetup', 'mnStartupFuncStart', 'mnStartupLogoThreadUpdate',   # the first scene
}
KEPT = {'ndsNetLinkGetUserName'}     # what another build's battles call: the wireless lab ROM's autopilot
SMALLEST = 48       # bytes; what is smaller is not worth a name
BRANCHES = {1, 10, 28, 29, 30, 51, 102}         # R_ARM_PC24, THM_CALL, CALL, JUMP24, THM_JUMP24, THM_JUMP19, THM_JUMP11
MARK = re.compile(r'( *)/\* menu_only\.py (\w+) \{ \*/\n(.*?) */\* \} \*/\n', re.S)


class Image:
    """An ELF's functions and tables, and which names which."""

    def __init__(self, path, by_hand):
        elf = overlay.Elf32(path.read_bytes())
        self.section = {s.index: s.name for s in elf.sections}
        loaded = {s.index for s in elf.sections if s.flags & 2}
        names = elf.symbols(next(s for s in elf.sections if s.kind == overlay.SHT_SYMTAB))
        self.at = {}
        for s in names:
            if s.exact and s.size and s.kind in (1, 2) and s.section_index in loaded:
                a = s.value & ~1 if s.kind == 2 else s.value
                if a not in self.at or s.size > self.at[a].size:
                    self.at[a] = s
        self.starts = sorted(self.at)
        self.input = self.inputs(path.with_suffix('.map'))
        self.placed = {a for a, s in self.at.items() if self.section[s.section_index] in PARTS and
                       a in self.input and not by_hand(*self.input[a])}     # by this tool, whatever its lists say now
        self.names, self.named_by = collections.defaultdict(set), collections.defaultdict(set)
        self.loose, self.taken = set(), set()       # named from outside all of them; functions named by a word
        for table in elf.sections:
            source = elf.sections[table.info] if table.kind in (overlay.SHT_REL, overlay.SHT_RELA) else None
            if source is None or source.index not in loaded:
                continue
            data = elf.section_bytes(source)
            for r in elf.relocations(table):
                target, offset = names[r.symbol_index].value, r.offset - source.address
                if r.kind == 2 and 0 <= offset <= len(data) - 4:    # a word holds the address itself
                    target = struct.unpack_from('<I', data, offset)[0]
                to, by = self.find(target), self.find(r.offset)
                if to is not None and self.at[to].kind == 2 and names[r.symbol_index].kind == overlay.STT_SECTION:
                    to = self.find(target - 1)      # the end of a table before it: a function goes by its own name
                if to is None or to == by:
                    continue
                if self.at[to].kind == 2 and r.kind not in BRANCHES:
                    self.taken.add(to)
                if by is None:
                    self.loose.add(to)
                else:
                    self.names[by].add(to)
                    self.named_by[to].add(by)

    def find(self, address):
        i = bisect.bisect_right(self.starts, address) - 1
        a = self.starts[i] if i >= 0 else None
        return a if a is not None and address < a + self.at[a].size else None

    @staticmethod
    def inputs(path):
        """{address: (input section, object)} of what one input section holds alone."""
        text = path.read_text(encoding='utf-8', errors='replace')
        text = text[text.index('Linker script and memory map'):]
        rows = re.findall(r'^ (\.\S+)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+) (.+)$', text, re.M)
        return {int(a, 16): (name, re.sub(r'.*[\\/]', '', where.strip())) for name, a, size, where in rows if int(size, 16)}

    def part(self, a):
        """The overlay's part an address lies in by hand; None: resident, or placed by this tool."""
        return None if a in self.placed else PARTS.get(self.section[self.at[a].section_index]) or (
            'other' if self.section[self.at[a].section_index].startswith('.ovl.frontend') else None)


def movable(image):
    """{address: the parts that reach it} of what no resident code names, not even through others."""
    entry = {a for a, s in image.at.items() if s.name in MENU_ENTRIES}
    stay, todo = set(), []
    for a, s in image.at.items():
        if image.part(a) is None and a not in entry and (
                not image.named_by[a] or a in image.loose or a in image.taken or
                not (image.section[s.section_index].startswith(('.main', '.text.')) or a in image.placed)):
            todo.append(a)
    while todo:
        a = todo.pop()
        if a in stay or a in entry or image.part(a) is not None:
            continue
        stay.add(a)
        todo += image.names[a]
    free = {a for a in image.at if image.part(a) is None and a not in stay}
    parts = {}
    for a in free:
        seen, todo, found = set(), list(image.named_by[a]), set()
        while todo:
            b = todo.pop()
            if b not in seen:
                seen.add(b)
                if image.part(b) is not None:
                    found.add(image.part(b))
                elif b in free:
                    todo += image.named_by[b]
        parts[a] = found or {'middle'}      # an entry: the scenes behind it are the middle's
    return parts


def chosen(image, parts):
    """What moves: one part's, in an input section of its own, constant, worth it, and nothing that stays names it."""
    def fits(a):
        section, where = image.input.get(a, ('', ''))
        s = image.at[a]
        return (s.name not in KEPT and len(parts[a]) == 1 and next(iter(parts[a])) in PARTS.values() and
                '.a(' not in where and where != 'nds_frontend_overlay.o' and        # a library's; the overlay's keeper
                section.startswith((f'.text.{s.name}', f'.rodata.{s.name}')) and
                not re.search(r'\.\d+$', section) and       # a table the compiler has numbered: another one elsewhere
                (a in image.placed or image.section[s.section_index] in ('.main', '.text.hot', '.text.hot.draw')))

    take = {a for a in parts if fits(a) and image.at[a].size >= SMALLEST}
    entry = {a for a, s in image.at.items() if s.name in MENU_ENTRIES}
    while True:
        more, less = set(), set()
        for a in take:
            for b in image.named_by[a]:
                if b in take or image.part(b) is not None or (a in entry and b not in parts) or b in entry:
                    continue
                (more if b in parts and fits(b) else less).add(b if b in parts and fits(b) else a)
        if not more and not less:
            return take
        take = (take | more) - less


def blocks(image, parts, take):
    out = {}
    for part in PARTS.values():
        files = collections.defaultdict(set)
        for a in take:
            if next(iter(parts[a])) == part:
                section, where = image.input[a]
                files[where].add(re.sub(r'\.(part|isra|constprop|cold|lto_priv)\.?\d*.*$', '', section))
        lines = []
        for where, sections in sorted(files.items()):
            row = f':{where} ('
            for section in sorted(sections):
                if len(row) + len(section) * 2 + 3 > 112:
                    lines.append(row.rstrip())
                    row = '    '
                row += f'{section} {section}.* '
            lines.append(row.rstrip() + ')')
        out[part] = lines
    return out


def rows_by_hand(text):
    """Whether the linker script takes an object's input section by a row of its own, outside the marks."""
    rows = collections.defaultdict(list)
    for where, sections in re.findall(r':(\S+) \(([^)]*)\)', re.sub(r'/\*.*?\*/', '', MARK.sub('', text), flags=re.S)):
        rows[where] += sections.split()
    return lambda section, where: any(fnmatch.fnmatchcase(section, row) for row in rows.get(where, ()))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('elf', type=Path)
    parser.add_argument('--write', action='store_true', help='into the linker script')
    args = parser.parse_args()
    text = SCRIPT.read_text(encoding='utf-8')
    if {part for _, part, _ in MARK.findall(text)} != set(PARTS.values()):
        raise SystemExit('menu_only: the linker script has not one pair of marks a part')
    image = Image(args.elf, rows_by_hand(text))
    parts = movable(image)
    take = chosen(image, parts)
    made = blocks(image, parts, take)
    size = collections.Counter()
    for a in take:
        size[next(iter(parts[a]))] += image.at[a].size
    print(f'{sum(size.values())} bytes in {len(take)} pieces:', ', '.join(f'{p} {n}' for p, n in size.most_common()))
    if args.write:
        def put(match):
            pad, part, _ = match.groups()
            return f'{pad}/* menu_only.py {part} {{ */\n' + ''.join(f'{pad}{line}\n' for line in made[part]) + f'{pad}/* }} */\n'
        new = MARK.sub(put, text)
        SCRIPT.write_text(new, encoding='utf-8', newline='\n')
        print('written' if new != text else 'nothing new')


if __name__ == '__main__':
    main()
