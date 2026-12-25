"""The bones an electric hit shows: the finished lists against the source's display lists, the scripts and their choice
against the source's, and the loading.

The lists are read back as the engine reads them, packed commands and their parameters, and held against an
interpreter of the display lists that shares nothing with the generator's."""
import os
import re
import struct
import subprocess
import sys
from pathlib import Path

import pytest

import fighter_bones as bones
import fighter_preview_source as source
import generate_fighter_bones as bake

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / 'decomp/BattleShip-main/decomp/src'
SHIMS = ROOT / 'src/port/reloc_backend_source_shims.c'
DRAW = ROOT / 'src/port/renderer_fighter_bones.c'
LAYOUT = ROOT / 'include/nds/nds_fighter_bones.h'
PARAMETERS = {0x10: 1, 0x11: 0, 0x13: 1, 0x14: 1, 0x15: 0, 0x16: 16, 0x17: 12, 0x20: 1, 0x21: 1, 0x22: 1, 0x23: 2, 0x24: 1, 0x29: 1,
              0x2A: 1, 0x2B: 1, 0x30: 1, 0x32: 1, 0x33: 1, 0x40: 1}


@pytest.fixture(scope='module')
def baked():
    return {k: (source.Fighter(k), bake.Baked(k, source.Fighter(k))) for k in range(12)}


def body(text, name):
    at = re.search(r'\b' + name + r'\([^;{}]*\)\s*\{', text).start()
    start = max(text.rfind(before, 0, at) + len(before) for before in ('\n\n', '*/\n', '#endif\n'))
    return text[start:text.index('\n}', at) + 3]


def run(tmp_path, code):
    src, exe = tmp_path / 'bones.c', tmp_path / 'bones.exe'
    src.write_text(code, encoding='utf-8')
    subprocess.run(['gcc', '-std=gnu11', '-O1', '-w', str(src), '-o', str(exe)], check=True)
    return subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout.split()


def source_triangles(fighter, rows):
    """[(joint, place and colour of each corner)] of a table as the source draws it; the colour as its data has it."""
    f, out, cache = fighter.files, [], [None] * 32
    count = fighter.joint_tree(fighter.detail)[1]
    asset, tree = fighter.joint_tree(fighter.detail)[0]
    depth = [f.u32(asset, tree + 44 * i) & 0xFFF for i in range(count)]
    parent = [next((k for k in range(i - 1, -1, -1) if depth[k] == depth[i] - 1), -1) + 4 for i in range(count)]
    made = {i + 4 for i in fighter.selected()}

    def walk(at, joint):
        data, o = f.payload(at[0]), at[1]
        while True:
            w0, w1 = struct.unpack_from('>II', data, o)
            op = w0 >> 24
            if op == 0xDF:
                return
            if op == 0xDE:
                target = f.ptr(at[0], o + 4)
                if target:
                    walk(target, joint)
                if w0 & 0xFF0000:
                    return
            if op == 0x01:
                n, end = w0 >> 12 & 0xFF, (w0 & 0xFF) >> 1
                va, vo = f.ptr(at[0], o + 4)
                for i in range(n):
                    x, y, z, r, g, b = struct.unpack_from('>3h6x3B', f.payload(va), vo + 16 * i)
                    cache[end - n + i] = joint, (x, y, z), r >> 3 | g >> 3 << 5 | b >> 3 << 10
            for word in [w0] * (op in (5, 6)) + [w1] * (op == 6):
                corners = [cache[(word >> s & 0xFF) // 2] for s in (16, 8, 0)]
                out.append(tuple(zip(*corners)))
            o += 8

    for joint, at, flags in rows:
        if joint not in made:
            continue
        for target, under in ((f.ptr(*at), parent[joint - 4]), (f.ptr(at[0], at[1] + 4), joint)) if flags & 15 else ((at, joint),):
            if target:
                walk(target, under)
    return out


def engine_triangles(data, number):
    """The same of a baked list: a matrix is the joint its ROOT names. And what the engine would trip over."""
    head = bake.SET.unpack_from(data, bake.SPAN.size + number * bake.SET.size)
    words_at, count, roots_at, _, _, triangles, _, _, roots, _, form, _ = head
    words = struct.unpack_from(f'<{count}I', data, words_at)
    joint_at = {w: j for j, _, w in (bake.ROOT.unpack_from(data, roots_at + bake.ROOT.size * i) for i in range(roots))}
    assert words_at % 32 == 0
    out, stored, matrix, corners, kind, textured, colour, i = [], {}, None, [], None, None, None, 0
    turn = lambda v: v - 0x400 if v & 0x200 else v
    while i < count:
        head, i, last = words[i], i + 1, 0
        for op in (head >> s & 0xFF for s in (0, 8, 16, 24)):
            if op == 0:
                continue
            p, last = words[i:i + PARAMETERS[op]], PARAMETERS[op]
            if op == 0x17:
                matrix = joint_at.pop(i)
            elif op == 0x13:
                stored[p[0]] = matrix
            elif op == 0x14:
                matrix = stored[p[0]]
            elif op == 0x40:
                assert matrix is not None and textured is not None
                kind, corners = p[0], []
            elif op == 0x2A:
                textured = i
            elif op in (0x20, 0x21):
                colour = p[0]
            elif op in (0x23, 0x24):
                if op == 0x24:
                    unit = 2 if form else 1
                    place = tuple(turn(p[0] >> s & 0x3FF) * unit for s in (0, 10, 20))
                else:
                    place = tuple((v - 0x10000 if v & 0x8000 else v) / 16 for v in (p[0] & 0xFFFF, p[0] >> 16, p[1] & 0xFFFF))
                corners.append((matrix, place, colour))
                n = len(corners)
                if kind == 0 and n % 3 == 0:
                    out.append(corners[-3:])
                elif kind == 2 and n >= 3:
                    a, b, c = corners[-3:]
                    out.append([a, b, c] if n & 1 else [b, a, c])
            i += PARAMETERS[op]
        assert last or head >> 24 == 0, 'a word that ends in a command without a parameter needs one behind it'
    assert i == count and not joint_at and triangles == len(out)
    return [tuple(zip(*t)) for t in out], form


def turned(triangle):
    """A triangle however it was begun, its side kept."""
    corners = list(zip(*triangle))
    i = corners.index(min(corners))
    return tuple(corners[i:] + corners[:i])


def test_every_triangle_is_the_sources(baked):
    for kind, (fighter, b) in baked.items():
        tables = bones.tables(fighter)
        assert len(tables) == len(b.words) == (2 if kind in (8, 10) else 1)
        for number, rows in enumerate(tables):
            want = source_triangles(fighter, rows)
            got, form = engine_triangles(b.data, number)
            assert form == 0, 'the twelve fit whole units'
            if kind in (8, 10):         # his materials' colours too: test_a_corners_colour_is_the_combiners
                want, got = ([t[:2] for t in side] for side in (want, got))
            else:
                shades = {c for t in got for c in t[2]}
                assert len(shades) == 83 if kind == 3 else shades == {0x7FFF}, 'Samus alone has shades, the others are white'
            assert sorted(map(turned, got)) == sorted(map(turned, want)), f'{b.name}, set {number + 1}'


def test_a_corners_colour_is_the_combiners():
    """The six modes of the twelve, read by hand: all end in a product with the environment's white."""
    modes = {(0xFCFFFE05, 0xFF1679FF): (0, 0), (0xFCFFFE05, 0xFF167DFF): (0, 0),                # the corner's own
             (0xFC127E05, 0xFF17F3FF): (1, 0), (0xFC121805, 0xFF17FFFF): (1, 0),                # by the texel
             (0xFC327E05, 0xFF17F7FF): (0, 1), (0xFC327E05, 0xFF17F9FF): (0, 1), (0xFC327E05, 0xFF17FDFF): (0, 1)}  # by the material
    state = bones.lists.State(0)
    state.begin()
    for (w0, w1), (textured, material) in modes.items():
        state.set_combine(w0, w1)
        for rgba, prim in ((0x5F6943FF, 0xFFCDD8FF), (0x3D2600FF, 0x663300FF), (0xFFFFFFFF, 0x00B300FF), (0x000000FF, 0xFFFFFFFF)):
            state.prim = prim
            want = sum(int((rgba >> s & 0xFF) * ((prim >> s & 0xFF) if material else 255) / 255 + 0.5) >> 3 << i
                       for s, i in ((24, 0), (16, 5), (8, 10)))
            assert bones.tone(state, rgba, bool(textured)) == want
    # A mix of two colours by the texel is more than a product: not drawn wrong, but refused.
    state.set_combine(0xFC << 24 | 3 << 20 | 1 << 15 | 7 << 12 | 7 << 9 | 15 << 5 | 31,
                      5 << 28 | 15 << 24 | 7 << 21 | 7 << 18 | 5 << 15 | 7 << 12 | 6 << 9 | 7 << 3)
    with pytest.raises(SystemExit):
        bones.tone(state, 0x5F6943FF, True)


def test_a_triangle_wound_against_its_neighbours_stays_so():
    """The strips are made for a mesh that is wound one way. Some of the added fighters' bones are not, and a turned
    triangle is gone where back faces are."""
    mesh = [(0, 1, 2), (2, 1, 3), (2, 3, 4), (4, 3, 5), (4, 5, 6), (6, 5, 7)]
    for against in range(64):
        want = [t[::-1] if against >> i & 1 else t for i, t in enumerate(mesh)]
        got = []
        for kind, ids in bones.strips(want):
            assert kind in (0, 2)
            got += [tuple(ids)] if kind == 0 else [
                (ids[n], ids[n + 1], ids[n + 2]) if n % 2 == 0 else (ids[n + 1], ids[n], ids[n + 2]) for n in range(len(ids) - 2)]
        assert sorted(map(bones.turned, got)) == sorted(map(bones.turned, want))
    assert [len(ids) for _, ids in bones.strips(mesh)] == [8], 'one strip where nothing is against'


def test_the_layouts_are_the_dss(tmp_path):
    text = LAYOUT.read_text(encoding='utf-8')
    text = re.sub(r'#include <PR/ultratypes.h>', '#include <stdint.h>\n#include <stdio.h>\n#include <stddef.h>\n'
                  'typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32;', text)
    sizes = run(tmp_path, text + '''
int main(void) { printf("%d %d %d %d %d %d %d", (int)sizeof(NDSBonesSpan), (int)offsetof(NDSBonesSpan, set), (int)sizeof(NDSBonesSet),
 (int)sizeof(NDSBonesRoot), (int)sizeof(NDSBonesTexture), (int)sizeof(NDSBonesColour), (int)sizeof(NDSBonesPicture)); return 0; }''')
    assert list(map(int, sizes)) == [bake.SPAN.size + 2 * bake.SET.size, bake.SPAN.size] + [
        s.size for s in (bake.SET, bake.ROOT, bake.TEXTURE, bake.COLOUR, bake.PICTURE)]
    bounds = {m[1]: int(m[2], 0) for m in re.finditer(r'#define NDS_BONES_(\w+) (0x[0-9a-f]+|\d+)u', text)}
    assert [bounds[k] for k in ('SETS', 'ROOTS', 'PICTURES', 'PROJECTION_WORD', 'PICTURE_CLEAR', 'PICTURE_WORN')] == [
        bake.SETS_MAX, bake.ROOTS_MAX, bake.PICTURES_MAX, bake.PROJECTION_WORD, bake.CLEAR, bake.WORN]


def table_of(text):
    return [tuple(int(v.strip().rstrip('u'), 0) for v in row.split(',')) for row in re.findall(r'\{([^{}]*)\}', text)]


def test_two_builds_make_the_same_file(tmp_path):
    """The second with Meta Knight, who shows his body: he adds nothing."""
    made = []
    for seed, contents in (('1', ''), ('2', 'metaknight')):
        out, rows = tmp_path / f'{seed}.bin', tmp_path / f'{seed}.h'
        subprocess.run([sys.executable, str(ROOT / 'scripts/fighters/generate_fighter_bones.py'), '--output', str(out), '--rows', str(rows),
                        '--contents', contents], check=True, capture_output=True, env={**os.environ, 'PYTHONHASHSEED': seed}, cwd=tmp_path)
        made.append((out.read_bytes(), rows.read_bytes()))
    assert made[0] == made[1]
    table, end = table_of(made[0][1].decode()), 0
    assert [key for key, *_ in table] == list(range(12))
    for _, sets, size, at in table:
        assert at == end and at % 32 == 0 and made[0][0][at] == sets
        end = at + size
    assert end == len(made[0][0])


def test_the_hits_script_is_the_same_on_every_console(tmp_path):
    """The families of scripts make their sparks at different ticks, and every spark draws random numbers. So the choice
    goes by the fighter; whether his bones are loaded here must not change it."""
    table = re.search(r'dFTParamSkeletonColAnimIDs\[[^\]]*\]\s*=\s*(\{.*?\});', (SOURCE / 'ft/ftparam.c').read_text(errors='replace'), re.S)[1]
    text = SHIMS.read_text(encoding='utf-8')
    own = re.search(r'static const u8 sNdsFTParamSkeletonColAnimIDs\[\] = \{.*?\n\};', text, re.S)[0]
    code = r'''
#include <stddef.h>
#include <stdio.h>
typedef unsigned u32; typedef unsigned char u8; typedef int s32, sb32;
#define TRUE 1
#define FALSE 0
#define ARRAY_COUNT(a) (sizeof(a)/sizeof((a)[0]))
enum { nGMColAnimFighterDamageElectricCommonStart=0x10 };
typedef struct { int fkind; u32 nds_p4_content; } FTStruct;
typedef struct { FTStruct *fp; } GObj;
#define ftGetStruct(g) ((g)->fp)
static int chosen;
static sb32 ftParamCheckSetFighterColAnimID(GObj *g,s32 id,s32 unused) { (void)g;(void)unused; chosen=id; return TRUE; }
static const s32 source[] = ''' + table + ';\n' + own + '\n' + body(text, 'ftParamCheckSetSkeletonColAnimID') + r'''
int main(void)
{
    int wrong=0, kind, level;
    for (kind=0;kind<(int)ARRAY_COUNT(source);kind++) for (level=-1;level<5;level++) {
        /* An added fighter has his parent's kind, and from Remix his parent's family. */
        FTStruct f={kind,0u}, guest={kind,5u}; GObj g={&f}, h={&guest};
        chosen=-1; ftParamCheckSetSkeletonColAnimID(&g,level); wrong+=chosen!=((level<0||level>3)?-1:source[kind]+level);
        chosen=-1; ftParamCheckSetSkeletonColAnimID(&h,level); wrong+=chosen!=((level<0||level>3)?-1:source[kind]+level);
    }
    printf("%d %d",(int)ARRAY_COUNT(source),wrong); return 0;
}
'''
    assert run(tmp_path, code) == ['27', '0']
    choice = re.sub(r'/\*.*?\*/', '', body(text, 'ftParamCheckSetSkeletonColAnimID'), flags=re.S)
    assert not re.search(r'[Ll]oaded|[Rr]esident|[Bb]ones|Renderer', choice), 'the script asks what is in memory'


def script(text, name, prefix):
    """A colour script as (command, arguments), its subroutine's in its place."""
    text = re.sub(r'/\*.*?\*/|//[^\n]*', '', text, flags=re.S)
    block = re.search(r'\bu32 ' + name + r'\[[^\]]*\]\s*=\s*\{(.*?)\n\};', text, re.S)[1]
    for macro, parameters, value in re.findall(r'#define (NDS_GM_COL_ELECTRIC_\w+_BODY)\(([^)]*)\) \\\n((?:[^\n]*\\\n)*[^\n]*)', text):
        used = re.search(macro + r'\(([^()]*)\)', block)
        if used:
            block = value.replace('\\', ' ')
            for p, v in zip(parameters.split(','), used[1].split(',')):
                block = re.sub(r'\b' + p.strip() + r'\b', v.strip(), block)
    out = []
    for command, arguments in re.findall(prefix + r'(\w+)\(([^()]*)\)', block):
        command, arguments = command.replace('_', '').lower(), [a.strip() for a in arguments.split(',') if a.strip()]
        if command == 'subroutine':
            out += [('sub', *script(text, arguments[0], prefix))]
        else:
            out.append((command, *(int(a, 0) if re.fullmatch(r'-?\w*\d\w*', a) and not a[0].isalpha() else a for a in arguments)))
    return out


def test_the_scripts_are_the_sources():
    theirs, ours = (SOURCE / 'gm/gmcolscripts.c').read_text(errors='replace'), SHIMS.read_text(encoding='utf-8')
    rows = re.findall(r'\{ (\w+),\s*(\d+),\s*(\w+)\s*\}', theirs[theirs.index('GMColDesc dGMColScriptsDescs['):].replace('NULL', 'NULL_'))
    for i, (family, row) in enumerate((f, r) for f in ('Common', 'Skeleton', 'Samus', 'Balloon') for r in range(4)):
        name = rows[0x10 + i][0]
        assert name == f'dGMColScriptsFighterDamageElectric{family}' + ('Weak', 'Mid', 'Strong', 'Fly')[row]
        own = re.search(r'\[nGMColAnimFighterDamageElectric' + family + r'Start \+ ' + str(row) + r'\] =\s*\{ (\w+), (\d+), (\w+) \}', ours)
        assert own.groups()[1:] == rows[0x10 + i][1:]
        a, b = script(theirs, name, 'gmColCommand'), script(ours, own[1], 'NDS_GM_COL_COMMAND_')
        assert a == b and len(a) == (5 if family == 'Common' else 9), name


def test_only_the_bones_ask_for_the_scripts_number():
    """colanim.skeleton_id is the tick's; the bodies' drawing does not know it, so a change to the bones and back
    moves nothing of theirs."""
    for name in ('renderer_adapter_fighter.c', 'renderer_fighter_lean.c', 'renderer_fighter_magnify.c'):
        text = re.sub(r'/\*.*?\*/', '', (ROOT / 'src/port' / name).read_text(encoding='utf-8'), flags=re.S)
        assert 'skeleton_id' not in text, name
    steady = re.sub(r'/\*.*?\*/', '', (ROOT / 'src/port/renderer_fighter_steady.c').read_text(encoding='utf-8'), flags=re.S)
    assert steady.count('skeleton_id') == 1
    shown = (ROOT / 'src/import/battleship_ftdisplaymain.c').read_text(encoding='utf-8')
    assert re.search(r'#define skeleton_id skeleton_id & 0u\n#include [^\n]*ftdisplaymain\.c', shown)


STUB = r'''
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32, sb32;
#define TRUE 1
#define FALSE 0
#define NDS_COLD
#define ARRAY_COUNT(a) (sizeof(a)/sizeof((a)[0]))
#define GMCOMMON_PLAYERS_MAX 4
#define FTPARTS_JOINT_NUM_MAX 37
enum { nGCCommonLinkIDFighter = 3 };
typedef struct DObj { int unused; } DObj;
typedef struct { DObj *dobj; void *parent; u8 depth, binding, local_kind, pad; } NDSFtrLeanJoint;
typedef struct { int fkind; u32 nds_p4_content; int nds_slot; u8 costume; } FTStruct;
typedef struct GObj { struct GObj *link_next; FTStruct *fp; } GObj;
#define ftGetStruct(g) ((g)->fp)
static u32 gNdsTaskmanHeapGeneration = 7u;
'''


def drawing(rows):
    """The bones' own C with these spans in the table, up to its first use of the renderer's."""
    text = DRAW.read_text(encoding='utf-8')
    return STUB + re.sub(r'#include <PR/ultratypes.h>', '', LAYOUT.read_text(encoding='utf-8')) + rows + '\n' + \
        text[text.index('typedef struct NDSFtrBonesSet'):text.index('#if NDS_TICK_HUD')] + \
        ''.join(body(text, f'ndsFtrBones{n}') for n in ('Key', 'At', 'Words', 'Tint', 'Shade', 'Dress'))


def test_another_costume_is_put_on(tmp_path, baked):
    """Kirby's bones have his colours. A wave of others takes the place of the first."""
    _, b = baked[8]
    pictures = [bake.PICTURE.unpack_from(b.data, bake.SPAN.unpack_from(b.data)[12] + 8 * i) for i in range(b.data[1])]
    assert [bool(p[3] & bake.WORN) for p in pictures] == [True, False]
    code = drawing('') + r'''
int main(void)
{
    static _Alignas(32) u8 span[''' + str(len(b.data)) + r'''] = {''' + ','.join(map(str, b.data)) + r'''};
    static u8 first[sizeof(span)];
    struct { NDSFtrBones b; NDSFtrBonesSet set[2]; } room = { 0 };
    NDSFtrBones *b = &room.b; const NDSBonesSpan *s = (void *)span; u32 i, k, c, other = 0;
    b->span = s;
    ndsFtrBonesDress(b, s->costume_ids[0]); memcpy(first, span, sizeof(span));
    for (c = 0; c < s->costumes; c++) {
        ndsFtrBonesDress(b, s->costume_ids[c]); assert(b->costume == s->costume_ids[c] && b->row == c);
        for (i = 0; i < s->sets; i++) {
            const NDSBonesTexture *t = ndsFtrBonesAt(s, s->set[i].textures_at); const NDSBonesColour *f = ndsFtrBonesAt(s, s->set[i].colours_at);
            const u32 *now = ndsFtrBonesWords(s, i), *then = (const u32 *)(first + s->set[i].words_at), *row = (const u32 *)(span + s->colours_at) + c * s->colour_rows;
            for (k = 0; k < s->set[i].textures; k++) assert(now[t[k].word + 1] - then[t[k].word + 1] == (t[k].picture == 0 ? 2 * c : 0));
            for (k = 0; k < s->set[i].colours; k++) { assert(now[f[k].word] == row[f[k].row]); other += now[f[k].word] != then[f[k].word]; }
        }
    }
    assert(other > 0); ndsFtrBonesDress(b, 99); assert(!memcmp(first, span, sizeof(span)));     /* one nobody has: the first */
    return 0;
}
'''
    run(tmp_path, code)


def test_the_bones_load_last_and_only_with_room(tmp_path):
    """What a match takes of its heap is the same on every console, whatever its card does; what the bones leave is
    what the rule of a battle's heap asks for."""
    host = body((ROOT / 'src/port/taskman_seam_battle_host.c').read_text(encoding='utf-8'), 'ndsHostBattlePrepare')
    # (The entrances' motions make the motions' cache, which takes what is left but the reserve.)
    order = [host.index(f'{n}();') for n in ('ndsBattleQueuePrepare', 'ndsBattleUploadsPrepare', 'ndsFighterPrepareMatch',
                                             'ndsFtrBonesTakeRoom', 'ndsFTCommonPrepareEntrances', 'ndsFtrBonesPrepareMatch')]
    assert order == sorted(order)
    text = DRAW.read_text(encoding='utf-8')
    keep = re.search(r'^#define NDS_BATTLE_KEEP_FREE .*$', (ROOT / 'include/nds/nds_battle.h').read_text(encoding='utf-8'), re.M)[0]
    rows = '#define NDS_FIGHTER_BONES_ROWS ' + ', '.join(f'{{ {i}u, {2 if i in (8, 10) else 1}u, 4096u, {4096 * i}u }}' for i in range(12))
    code = drawing(rows) + keep + r'''
typedef struct { int open; } NdsRelocAssetStream;
static GObj *gGCCommonLinks[8];
static struct { char *ptr, *end; } gSYTaskmanGeneralHeap;
static _Alignas(32) char heap[1 << 20]; static int opened, closed, no_file, no_read, no_picture;
static void *syTaskmanMalloc(size_t n, u32 align) { char *p = (char *)(((uintptr_t)gSYTaskmanGeneralHeap.ptr + align - 1) & ~(uintptr_t)(align - 1)); gSYTaskmanGeneralHeap.ptr = p + n; return p; }
static s32 ndsRelocAssetStreamOpen(NdsRelocAssetStream *s, const char *path) { assert(!strcmp(path, NDS_BONES_PATH)); s->open = !no_file; opened += !no_file; return !no_file; }
static s32 ndsRelocAssetStreamRead(NdsRelocAssetStream *s, u32 at, void *to, u32 n) { assert(s->open && at % 4096 == 0 && n == 4096); memset(to, 1, n); return !no_read; }
static void ndsRelocAssetStreamClose(NdsRelocAssetStream *s) { s->open = 0; closed++; }
static s32 ndsFtrBonesFinish(NDSFtrBones *b, const FTStruct *fp) { (void)fp; assert(((uintptr_t)b->span & 31) == 0); return no_picture ? FALSE : TRUE; }
''' + body(text, 'ndsFtrBonesTakeRoom') + body(text, 'ndsFtrBonesPrepareMatch') + r'''
static FTStruct who[4]; static GObj gobj[4]; static u32 taken;
static int match(int n, const int *kind, const u32 *content, u32 free_bytes)
{
    int i, got = 0; char *from;
    for (i = 0; i < n; i++) { who[i] = (FTStruct){ kind[i], content[i], i, 0 }; gobj[i].fp = &who[i]; gobj[i].link_next = i + 1 < n ? &gobj[i + 1] : NULL; }
    gGCCommonLinks[nGCCommonLinkIDFighter] = n ? &gobj[0] : NULL;
    gSYTaskmanGeneralHeap.end = heap + sizeof(heap); from = gSYTaskmanGeneralHeap.ptr = gSYTaskmanGeneralHeap.end - free_bytes;
    ndsFtrBonesTakeRoom(); taken = gSYTaskmanGeneralHeap.ptr - from;
    ndsFtrBonesPrepareMatch(); assert(opened == closed && taken == gSYTaskmanGeneralHeap.ptr - from);
    for (i = 0; i < 4; i++) got |= (sNdsFtrBones[i].heap == gNdsTaskmanHeapGeneration + 1u) << i;
    return got;
}
int main(void)
{
    const int kinds[4] = { 0, 8, 1, 0 }; const u32 none[4] = { 0 }, guest[4] = { 0, 5, 0, 5 }; u32 all;
    const u32 one = (sizeof(NDSFtrBones) + sizeof(NDSFtrBonesSet) + 31u) & ~31u;
    assert(match(4, kinds, none, 1 << 20) == 15); all = taken; assert(all > 4 * 4096);
    /* A card that fails on one console: he shows bodies, his heap is the others'. */
    no_file = 1; assert(match(4, kinds, none, 1 << 20) == 0 && taken == all); no_file = 0;
    no_read = 1; assert(match(4, kinds, none, 1 << 20) == 0 && taken == all); no_read = 0;
    no_picture = 1; assert(match(4, kinds, none, 1 << 20) == 0 && taken == all); no_picture = 0;
    /* Room for one, and a byte short of it. */
    assert(match(4, kinds, none, NDS_BATTLE_KEEP_FREE + 4096 + one + 32) == 1);
    assert((u32)(gSYTaskmanGeneralHeap.end - gSYTaskmanGeneralHeap.ptr) >= NDS_BATTLE_KEEP_FREE);
    assert(match(4, kinds, none, NDS_BATTLE_KEEP_FREE + 4096 + one + 31) == 0 && taken == 0);
    assert(match(4, kinds, none, 1024) == 0);
    assert(match(4, kinds, guest, 1 << 20) == 5);       /* a content is not its parent */
    opened = closed = 0; assert(match(1, kinds, none, 1 << 20) == 0 && opened == 0);    /* a board: nobody hits him */
    return 0;
}
'''
    run(tmp_path, code)
