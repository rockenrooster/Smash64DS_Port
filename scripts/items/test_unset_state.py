"""Which lists of the items, weapons and effects draw by something they never set.

On the N64 that is what the list before them left, or the battle camera's own mode. Here a list starts from cleared state,
so whoever relies on more has to be known: the pillar of light of Ness's PK Fire took its translucent mode from the
camera, had none here and was a solid rectangle until 25 December 2026. A new name in this table wants a look at where
the port gives it what it reads (renderer_adapter_stage.c, ndsRendererAdapterHeadMode)."""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/stages'))
import generate_nds_native_item_baked as baked  # noqa: E402

KNOWN = {
    # The second display list head's mode, translucent.
    'NessSpecial2Effect': {'render mode'},
    'NessPKFirePillarBase': {'render mode'},
    'NessPKFirePillarFlame': {'render mode', 'combine'},    # the mix is the base's, drawn before it
    'TaruBombLink1': {'render mode'},
    # The first head's, set by the item's own display proc (itkabigon.c, itpippi.c): cut out, or translucent while it flies.
    'Kabigon': {'render mode'},
    'Pippi': {'render mode'},
    # Break the Targets' target: its alpha compare cuts it out in any mode.
    'BonusTarget': {'render mode'},
    # The parts of one tree, drawn in order: the first sets the mode and the mix, the last sets them back.
    'EfCastleLakitu1': {'render mode', 'combine'},
    'EfCastleLakitu2': {'render mode', 'combine'},
    # Texturing is on for whoever loads a picture (ndsRendererHardwareTextureImplicitStateOn).
    'Lizardon': {'texture'},
}


def test_only_these_lists_rely_on_what_was_there():
    found = {}
    for scene in (False, True):
        roots, ops, _ = baked.build(scene)
        for root in roots:
            own = [op[:4] for op in ops[root['first_op']:root['first_op'] + root['op_count']]]
            if baked.unset_reads(own):
                found[root['name']] = baked.unset_reads(own)
    assert found == KNOWN


def test_the_check_sees_a_missing_mode():
    emit, mix = (baked.OP_EMIT, 0, 0, 0), (baked.STATE_COMBINE, 0xfc30fe61, 0x55fef379, 0)
    colours = [(baked.STATE_PRIM, 0, 0, 0), (baked.OP_ENV, 0, 0, 0), (baked.STATE_TEXTURE, 0, 0, 0)]
    mode, compare = (baked.STATE_OTHERMODE, 0xe200001c, 0, 0), (baked.STATE_OTHERMODE, 0xe2001e01, 1, 0)
    assert baked.unset_reads([emit]) == {'render mode', 'combine'}
    assert baked.unset_reads([mix, *colours, compare, emit]) == {'render mode'}    # the alpha compare alone is no mode
    assert baked.unset_reads([mix, *colours, mode, emit]) == set()
    assert baked.unset_reads([mode, mix, emit]) == {'PRIM', 'ENV', 'texture'}
