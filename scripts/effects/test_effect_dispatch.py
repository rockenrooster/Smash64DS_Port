"""Every effect a move or colour script can name goes to the source's own maker.

ftParamMakeEffect (decomp ft/ftparam.c) is one switch from the effect's number to a maker; the port's is
ndsFTParamMakeSourceEffect. Both are read here as a table -- number, whether the position is thrown away for the next of
the fighter's effect joints, the maker and its arguments -- and held against each other. For years the port's answered
some numbers with a generic shape, or with nothing, and nothing said so."""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / 'decomp/BattleShip-main/decomp/src/ft/ftparam.c'
PORT = ROOT / 'src/port/reloc_backend_shims_fighter_effects.c'
# Said otherwise in the port, on purpose: the source's text of the case, and the port's.
OTHERWISE = {
    # one call with the angle picked, for the source's two makers (the air one is the same with angle 0)
    'nEFKindImpactWave': ('efManagerImpactAirWaveMakeEffect', 'syUtilsArcTan2'),
    # the particle's record is not open to this file: the scale 0.7 and the alpha 0xC0 are in battleship_efmanager.c
    'nEFKindChargeSparkle': ('SparkleWhiteScale', 'ChargeSparkle'),
    'nEFKindQuakeMag0': ('0', 'effect_id - nEFKindQuakeMag0'),
    'nEFKindQuakeMag1': ('1', 'effect_id - nEFKindQuakeMag0'),
    'nEFKindQuakeMag2': ('2', 'effect_id - nEFKindQuakeMag0'),
    # a P4 content on Yoshi's code makes none
    'nEFKindYoshiEggEscape': ('fkind', 'NDS_P4_PARENT_KIND'),
}


def body(text, name, last):
    at = text.index(name)
    switch = [m.start() for m in re.finditer(r'\n    switch \(effect_id\)\n    \{', text[at:])][-1 if last else 0] + at
    return text[switch:text.index('\n    }\n', switch)]


def cases(text):
    """{kind: the text of its case}, comments gone, blanks single."""
    text = re.sub(r'/\*.*?\*/|//[^\n]*', '', text, flags=re.S)
    out, names, lines = {}, [], []
    def close():
        for n in names:
            out[n] = ' '.join(' '.join(lines).split())
    for line in text.split('\n'):
        label = re.fullmatch(r'    (?:case (\w+)|default):', line)
        if label is None:
            lines.append(line)
            continue
        if ''.join(lines).strip():
            close()
            names, lines = [], []
        if label[1]:
            names.append(label[1])
    close()
    return out


def call(text):
    """(whether the position is replaced, maker, arguments) of the last call of a case."""
    joint = 'GetEffectJointPosition' in text
    maker = [m for m in re.finditer(r'\b((?:ef|it|nds|func_)\w+)\(', text) if 'GetEffectJointPosition' not in m[1]][-1]
    depth, at = 0, maker.end() - 1
    while True:
        depth += {'(': 1, ')': -1}.get(text[at], 0)
        at += 1
        if depth == 0:
            break
    return joint, maker[1], re.sub(r'\s|&(?=pos\b)', '', text[maker.end():at - 1])


def tables():
    source = cases(body(SOURCE.read_text(encoding='utf-8'), 'void* ftParamMakeEffect(', True))
    port = cases(body(PORT.read_text(encoding='utf-8'), 'static void *ndsFTParamMakeSourceEffect(', False))
    return source, port


def test_the_port_knows_every_number_the_source_does():
    source, port = tables()
    source.pop('nEFKindCrashTheGame')       # its maker waits on a particle no script has
    assert len(source) == 46 and set(port) == set(source)


def test_each_number_goes_to_the_sources_maker():
    source, port = tables()
    for kind, text in port.items():
        ours, theirs = call(text), call(source[kind])
        if kind in OTHERWISE:
            was, now = OTHERWISE[kind]
            assert ours[0] == theirs[0] == False and now in text and was in source[kind], kind
            continue
        assert ours == theirs, kind


def test_what_is_said_otherwise_says_the_same():
    source, port = tables()
    air = source['nEFKindImpactWave']
    angle = re.search(r'efManagerImpactWaveMakeEffect\(&pos, 4, (syUtilsArcTan2\(.*?\))\)', air)[1]
    ours = port['nEFKindImpactWave']
    assert re.sub(r'\s', '', angle) in re.sub(r'\s', '', ours) and ours.rstrip(' ;)').endswith(': 0.0F')
    for part in ('fp->ga == nMPKineticsGround', 'floor_line_id != -1', 'floor_line_id != -2'):
        assert part in air and part in ours
    for n in range(3):
        assert 'fp->pkind != nFTPlayerKindDemo' in source[f'nEFKindQuakeMag{n}'] and f'efManagerQuakeMakeEffect({n})' in source[f'nEFKindQuakeMag{n}']
        assert 'fp->pkind != nFTPlayerKindDemo' in port[f'nEFKindQuakeMag{n}']
    manager = (ROOT / 'src/import/battleship_efmanager.c').read_text(encoding='utf-8')
    maker = manager[manager.index('LBParticle *ndsEFManagerChargeSparkleMakeEffect('):]
    maker = maker[:maker.index('\n}\n')]
    assert '0.7F' in source['nEFKindChargeSparkle'] and '0xC0' in source['nEFKindChargeSparkle'] and '0.7F' in maker and '0xC0' in maker


def test_the_pieces_of_a_crate_are_roots_of_the_packet():
    """The makers (itbox.c, ittarubomb.c), the packet's generator, its look-up and the admission name the same list."""
    sys.path.insert(0, str(ROOT / 'scripts/3d_vfx'))
    import generate_nds_entry_effects as gen
    read = lambda path: (ROOT / path).read_text(encoding='utf-8')
    crate, bomb = gen.CRATE_PIECE_ROOTS[0], gen.BOMB_PIECE_ROOTS[0]
    assert int(re.search(r'llITCommonDataBoxEffectDisplayList = (0x\w+)u;', read('src/import/battleship_item_box.c'))[1], 16) == crate
    assert int(re.search(r'llGRBonus3MapTaruBombEffectDisplayList NDS_RELOC_LVALUE\((0x\w+)u\)',
                         read('src/import/battleship_item_tarubomb.c'))[1], 16) == bomb
    assert (gen.CRATE_PIECE.file_id, gen.BOMB_PIECE.file_id) == (86, 162)
    admit = re.search(r'\(file->asset_id == 86u\) \? (0x\w+)u : (0x\w+)u', read('src/port/renderer_adapter_stage_lanes.c'))
    assert [int(n, 16) for n in admit.groups()] == [crate, bomb]
    assert re.search(r'\(owner_asset_id == 86u\) \? NDS_ENTRY_EFFECT_CRATE_PIECE_ROOT_FIRST :\s+NDS_ENTRY_EFFECT_BOMB_PIECE_ROOT_FIRST',
                     read('src/nds/nds_renderer_native_entry.c'))
    for spec, roots, textured in ((gen.CRATE_PIECE, gen.CRATE_PIECE_ROOTS, True), (gen.BOMB_PIECE, gen.BOMB_PIECE_ROOTS, False)):
        resource = gen.census.load_o2r(ROOT, spec)
        piece = gen.Compiler(resource, {spec.file_id: resource})
        piece.compile_roots(roots, 0)
        assert len(piece.groups) == 1 and len(piece.groups[0].corners) == 6
        assert (piece.groups[0].state.texture_key is not None) == textured
