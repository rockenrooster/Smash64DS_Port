"""What a fighter of the character select is made of, from his source files:
the original cast's from BattleShip's extraction, an added fighter's from his
export. For generate_fighter_previews.py.

The select shows a fighter in two motions, his idle and the pose he strikes
when he is picked (mnPlayersVSGetStatusSelected), so of his files only what
those two reach is wanted: the joints and parts they draw, the pictures their
scripts put on his face, the costumes the select offers.
"""
import json
import re
import sys
from pathlib import Path
from types import SimpleNamespace

_scripts_root = Path(__file__).resolve().parent
while _scripts_root.name != 'scripts':
    _scripts_root = _scripts_root.parent
sys.path.insert(0, str(_scripts_root))
sys.path.insert(0, str(_scripts_root / 'p4'))
import _paths  # noqa: E402,F401
import ft_layout  # noqa: E402
import generate_nds_native_owners as owners  # noqa: E402
import p4_admission  # noqa: E402
import p4_contents  # noqa: E402
import p4_native_owner  # noqa: E402
import remix_rom  # noqa: E402

REPO = _paths.REPO_ROOT
BATTLESHIP = REPO / 'decomp/BattleShip-main'
DECOMP = BATTLESHIP / 'decomp/src'
SELECT_BASE = 0x40          # NDS_P4_SEL_BASE: an added fighter's preview kind is this plus his content id
JOINT_COMMON_START = 4      # nFTPartsJointCommonStart
METAL_MARIO = 13            # nFTKindMMario
MARIO, FOX, LINK, KIRBY, PIKACHU, PURIN = 0, 1, 5, 8, 9, 10
CAST = {0: 'Mario', 1: 'Fox', 2: 'Donkey', 3: 'Samus', 4: 'Luigi', 5: 'Link', 6: 'Yoshi', 7: 'Captain', 8: 'Kirby',
        9: 'Pikachu', 10: 'Purin', 11: 'Ness', METAL_MARIO: 'MMario'}
# mnPlayersVSGetStatusSelected (mnplayersvs.c:1553): the motion row of each
# one's picked pose; Metal Mario's is Mario's (scripts/p4/p4_css.py KINDS).
PICKED = {0: 3, 1: 4, 2: 1, 3: 4, 4: 1, 5: 1, 6: 2, 7: 1, 8: 3, 9: 1, 10: 2, 11: 2, METAL_MARIO: 3}
# The parts ftManagerInitFighter (ftmanager.c:618) gives a fighter for good:
# Link's joints 21 and 19, Kirby's joint 6 without a copied power.
FIRST_PARTS = {LINK: {21: -1, 19: 0}, KIRBY: {6: 0}}
EV_TEXTURE_PART, EV_MODEL_PART = 43, 40     # nFTMotionEventSetTexturePartID, SetModelPartID
NO_SCRIPT = 0x80000000


class SourceError(SystemExit):
    pass


def ftdata_row(name):
    """(Main file id, Model file id, o_attributes) of dFT<name>Data."""
    text = (DECOMP / 'ft/ftdata.c').read_text(encoding="utf-8", errors="replace")
    m = re.search(r"FTData\s+dFT" + name + r"Data\s*=\s*\{(.*?)\};", text, re.S)
    if m is None:
        raise SourceError(f"ftdata.c: no dFT{name}Data")
    words = [w.strip() for w in m.group(1).split(",") if w.strip()]
    main_sym, model_sym = words[0].lstrip("&"), words[3].lstrip("&")
    at = words.index(f"&dFT{name}MotionDescs")
    attributes = int(words[at - 1], 0)
    symbols = {}
    for line in (BATTLESHIP / 'tools/reloc_data_symbols.us.txt').read_text(encoding="utf-8").splitlines():
        sm = re.match(r"(\w+)\s*=\s*(0x[0-9a-fA-F]+);", line.strip())
        if sm:
            symbols[sm.group(1)] = int(sm.group(2), 16)
    if main_sym not in symbols or model_sym not in symbols:
        raise SourceError(f"dFT{name}Data: {main_sym}/{model_sym} not in the symbol table")
    return symbols[main_sym], symbols[model_sym], attributes


class Files(p4_admission.Closure):
    """The O2R files of one fighter by id, as p4_admission's reader has them."""

    def __init__(self, paths):
        self.o2r = {fid: p4_native_owner.O2RFile(path) for fid, path in paths.items()}
        self.files = {fid: SimpleNamespace(source={'payload': f.data}) for fid, f in self.o2r.items()}
        self.objects = {}

    def end(self, fid, offset):
        """Where the thing at an offset ends: the next one any file names."""
        ends = [t for f in self.o2r.values() for _, target, t in f.slots.values() if target == fid and t > offset]
        return min(ends, default=len(self.o2r[fid].data))


class Script:
    """A motion script as words: `words` holds (block, None) for a pointer."""

    def __init__(self, blocks, root):
        self.blocks, self.root = blocks, root

    def commands(self):
        """Every command word of the script and all it calls or goes to."""
        return [w for block in self.blocks.values() for w in block if isinstance(w, int)]

    def texture_ids(self):
        out = {0: set(), 1: set()}
        for w in self.commands():
            if w >> 26 == EV_TEXTURE_PART:
                out[(w >> 20) & 0x3F].add(w & 0xFFFFF)
        return out

    def model_parts(self):
        """{joint: parts} it puts on, -1 for none."""
        out = {}
        for w in self.commands():
            if w >> 26 == EV_MODEL_PART:
                part = w & 0x7FFFF
                out.setdefault((w >> 19) & 0x7F, set()).add(part - 0x80000 if part & 0x40000 else part)
        return out


EMPTY = Script({}, None)


def cast_script(text, name):
    """A script of scsubsysdata<fighter>.c. The words the compiler makes of
    the macros that matter here are plain numbers in it; the rest stay names."""
    blocks, todo = {}, [name]
    while todo:
        block = todo.pop()
        if block in blocks:
            continue
        body = re.search(r's32 ' + block + r'\[\]\s*=\s*\{(.*?)\};', text, re.S)
        if body is None:
            raise SourceError(f'no script {block}')
        body = re.sub(r'//[^\n]*|/\*.*?\*/', '', body[1], flags=re.S)
        blocks[block] = [int(w, 16) for w in re.findall(r'(?<![\w(])0x[0-9A-Fa-f]+(?=\s*(?:,|$))', body)]
        if re.search(r'ftMotionCommandSet(?:Texture|Model)PartID', body):
            raise SourceError(f'{block}: a part by its macro')
        todo += re.findall(r'(D_ovl1_\w+|dNds\w+)', body)
    return Script(blocks, name)


def export_script(blocks, root):
    """A script of an added fighter's export (events.json)."""
    if root is None:
        return EMPTY
    out, todo = {}, [root]
    while todo:
        block = todo.pop()
        if block in out:
            continue
        if block not in blocks:
            raise SourceError(f'no script {block}')
        words = []
        for command in blocks[block]['commands']:
            words += command['words']
            if 'to' in command:
                words.append((command['to'], None))
                todo.append(command['to'])
        out[block] = words
    return Script(out, root)


class Clip:
    """One of the two motions: the figatree's file id, the motion's flags
    (FTAnimDesc) and its script."""

    def __init__(self, asset, flags, script, compiled):
        self.asset, self.flags, self.script, self.compiled = asset, flags, script, compiled


class Fighter:
    """kind: the select's preview kind. detail: 0 the cast's high joints, 1 an
    added fighter's low ones, as the select draws them."""

    def __init__(self, kind, export_root=None, generated=None, content=None, picked=None):
        self.kind = kind
        self.layout = ft_layout.layout()
        if content is None:
            self.name, self.detail, self.parent = CAST[kind].lower(), 0, kind
            self.main, self.model, self.attributes = ftdata_row(CAST[kind])
            index = remix_rom.battleship_o2r_index(BATTLESHIP / 'yamls/us')
            paths = {fid: BATTLESHIP / 'BattleShip_o2r' / index[fid][0] / index[fid][1] for fid in (self.main, self.model)}
            self.costumes = self.cast_costumes()
            self.clips = self.cast_clips()
            self.export = None
        else:
            self.name, self.detail = content, 1
            facts = p4_contents.export_facts(export_root, content)
            self.main, self.model, self.attributes = facts['main'], facts['model'], facts['attributes']
            self.parent = next(k for k, n in CAST.items() if f'nFTKind{n}' == facts['parent_kind'])
            o2r = generated / content / 'o2r'
            paths = {fid: o2r / f'{fid:04x}' for fid in (self.main, self.model)}
            self.export = export_root / content
            resolved = json.loads((self.export / 'resolved.json').read_text(encoding='utf-8'))
            costumes = bytes.fromhex(resolved['kind_tables']['default_costume']['value'])[:7]
            self.costumes = tuple(sorted(set(costumes)))
            blocks = json.loads((self.export / 'events.json').read_text(encoding='utf-8'))['blocks']
            rows = [resolved['menu_motions'][i] for i in (0, picked)]
            self.clips = [Clip(r['anim_file_id'], r['anim_flags'], export_script(blocks, r['script_root']), False) for r in rows]
            if any(r['script'] != NO_SCRIPT and r['script_root'] is None for r in rows):
                raise SourceError(f'{content}: a menu script the export has not')
        self.files = Files(paths)
        self.rows = [r for r in p4_admission.part_rows(self.files, self.main, self.attributes, self.detail)
                     if r[0][0] == self.model]

    # ---- the cast's tables in the decomp
    def cast_costumes(self):
        """dFTParamCostumeIDs: the four royal colours and the three teams'."""
        text = (DECOMP / 'ft/ftparam.c').read_text(encoding='utf-8')
        table = re.search(r'dFTParamCostumeIDs\[[^\]]*\]\s*=\s*\{(.*?)\n\};', text, re.S)[1]
        rows = re.findall(r'\{\s*\{([\d, ]+)\},\s*\{([\d, ]+)\},\s*\d+\s*\}', table)
        return tuple(sorted({int(c) for part in rows[self.kind] for c in part.split(',')}))

    def cast_clips(self):
        source = 'mario' if self.kind == METAL_MARIO else self.name
        text = (DECOMP / f'sc/scsubsys/scsubsysdata{source}.c').read_text(encoding='utf-8')
        table = re.search(r'FTMotionDesc dFT\w+SubMotionDescs\[\]\s*=\s*\{(.*?)\};', text, re.S)[1]
        words = [w.strip().lstrip('&') for w in table.split(',') if w.strip()]
        manifest = json.loads((REPO / 'scripts/fighters/fighter_production_manifest.json').read_text(encoding='utf-8'))
        ids = {a['symbol']: a['asset']['id'] for f in manifest['fighters'] for a in f['local_animation_aliases']}
        clips = []
        for row in (0, PICKED[self.kind]):
            symbol, script, flags = words[row * 3:row * 3 + 3]
            # His own rows (battleship_scsubsysdata_ft.c): the idle has no
            # script, the pose one that only makes his step's sound.
            silent = self.kind == METAL_MARIO or script.startswith('0x')
            clips.append(Clip(ids.get(symbol), int(flags, 16), EMPTY if silent else cast_script(text, script),
                              symbol.endswith('AnimSelectedFileID')))
            if clips[-1].asset is None and not clips[-1].compiled:
                raise SourceError(f'{self.name}: no file of {symbol}')
        return clips

    # ---- what the attributes name
    def pointer(self, field):
        return self.files.ptr(self.main, self.attributes + self.layout[f'FTAttributes.{field}'])

    def common_part(self, detail, field):
        at = self.pointer('commonparts_container')
        return at[0], at[1] + detail * self.layout['sizeof(FTCommonPart)'] + self.layout[f'FTCommonPart.{field}']

    def joint_tree(self, detail):
        """(place, rows without the end mark) of a detail's DObjDescs."""
        tree = self.files.ptr(*self.common_part(detail, 'dobjdesc'))
        return tree, p4_admission.joint_tree_count(self.files, tree) - 1

    def selected(self):
        """The DObjDescs the fighter's joints are made of: the setup mask
        and EXTRA's static parts (ndsP4SetupParts), by index."""
        at = self.pointer('setup_parts')
        mask = [self.files.u32(at[0], at[1] + 4 * i) for i in range(2)]
        if self.export is not None:
            for joint in p4_native_owner.STATIC_JOINTS.get(p4_contents.table_key(self.name), ()):
                mask[(joint - 4) // 32] |= 1 << (31 - ((joint - 4) & 31))
        return [i for i in range(self.joint_tree(self.detail)[1]) if mask[i // 32] >> (31 - i % 32) & 1]

    def hidden_parts(self):
        """The FTHiddenPart rows the two motions ask for: a motion's flags
        name them from the top bit down (ftMainSetStatus)."""
        wanted = sorted({i for c in self.clips for i in range(24) if c.flags >> (31 - i) & 1})
        at = self.pointer('hiddenparts')
        if wanted and at is None:
            raise SourceError(f'{self.name}: a hidden part of no table')
        return {i: [self.files.u32(at[0], at[1] + 16 * i + 4 * k) for k in range(4)] for i in wanted}

    def texture_parts(self):
        """[(joint, MObj)] of the two texture parts, by this detail."""
        at = self.pointer('textureparts_container')
        if at is None:
            return []
        data = self.files.payload(at[0])[at[1]:at[1] + 6]
        return [(data[3 * i], data[3 * i + 1 + self.detail]) for i in range(2)]

    def texture_ids(self):
        """The ids each texture part shows, the first one always."""
        out = [{0}, {0}]
        for c in self.clips:
            for part, ids in c.script.texture_ids().items():
                out[part] |= ids
        return [sorted(ids) for ids in out]

    def model_parts(self):
        """{joint: the alternate parts the two scripts put on}."""
        out = {}
        for c in self.clips:
            for joint, parts in c.script.model_parts().items():
                out.setdefault(joint, set()).update(parts)
        return out

    def draws(self):
        """The parts he can show, in drawing order: [(joint, part, row)], the
        part None for a joint's own list, 'access' for the costume accessory.
        The first one of a joint is what he starts with."""
        joints, parts, access = {}, {}, None
        for row in self.rows:
            where = row[4]
            if where[0] == 'joint':
                joints.setdefault(where[1], []).append(row)
            elif where[0] == 'mp':
                parts[where[1], where[2]] = row
            else:
                access = where[1], row
        shown = set(self.selected()) | {
            r[0] - JOINT_COMMON_START for r in self.hidden_parts().values() if r[0] >= JOINT_COMMON_START}
        scripted, first = self.model_parts(), FIRST_PARTS.get(self.parent, {})
        out = []
        for index in range(self.joint_tree(self.detail)[1]):
            joint = index + JOINT_COMMON_START
            if index not in shown:
                continue
            # A pair of lists (FTParts.flags 1) draws the second under the
            # joint's matrix; the generated tables have the two in one root.
            own = [(joint, None, joints[index][-1])] if index in joints else []
            if joint in first:
                own = [(joint, first[joint], parts[index, first[joint]])] if (index, first[joint]) in parts else []
            hat = [(joint, 'access', access[1])] if access and access[0] == index and self.parent in (PIKACHU, PURIN) else []
            out += hat + own if self.parent == PURIN else own + hat
            for part in sorted(scripted.get(joint, set()) | ({0} if joint in scripted else set())):
                if (index, part) in parts and all(p != part for j, p, _ in own if j == joint):
                    out.append((joint, part, parts[index, part]))
        return out
