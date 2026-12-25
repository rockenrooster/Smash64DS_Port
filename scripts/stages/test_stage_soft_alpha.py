"""A stage's picture with an alpha of its own (IA) keeps it wherever the blender
reads it, on whichever display head its run is drawn: the lights of Sector Z's
Great Fox and, until 25 December 2026 a hard white picture, the whirl under
Saffron City's platforms. What a run asks of the converter is taken from
ndsRendererNativeStagePrepareRun itself."""
from pathlib import Path
import re
import shutil
import subprocess
import sys

import compile_nds_stage_gx as gx

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/menus'))
from source_test_helpers import function  # noqa: E402

FMT_IA = 3
CODE = r'''
#include <stdint.h>
#include <stdio.h>
#include <stddef.h>
typedef uint32_t u32; typedef int32_t s32; typedef uint8_t u8;
#define TRUE 1
#define FALSE 0
@DEFINES@
typedef struct { u32 othermode_l; } NDSRendererStats;
typedef struct { u32 flags; } Run;
typedef struct { u8 kind; } Turn;
static u32 sNdsRendererHardwareSoftEdges, sNdsRendererHardwareIntensityCoverage, sNdsRendererHardwareIndexTexels;
@CODE@
int main(void)
{
    Run one; const Run *const run = &one; const Turn *const turn = NULL; NDSRendererStats stats;
    (void)turn; (void)sNdsRendererHardwareIndexTexels;
    while (scanf("%x %x", &one.flags, &stats.othermode_l) == 2) {
        @HOLD@
        printf("%u %u %d\n", sNdsRendererHardwareSoftEdges, sNdsRendererHardwareIntensityCoverage,
               (int)ndsRendererHardwareBlenderReadsAlpha(&stats));
    }
    return 0;
}
'''


def asked(rows, folder):
    """(soft, coverage, whether the blender reads alpha) for each (flags, mode)."""
    owners = (ROOT / 'src/nds/nds_renderer_native_owners.c').read_text(encoding='utf-8')
    effects = (ROOT / 'src/nds/nds_renderer_textures_effects.c').read_text(encoding='utf-8')
    names = (ROOT / 'src/nds/nds_renderer_preamble.c').read_text(encoding='utf-8')
    hold = re.search(r'(ndsRendererNativeStageHold\w+)\(\s*[^;]*run->flags[^;]*;', function(
        owners, 'ndsRendererNativeStagePrepareRun'))
    defines = re.findall(r'^#define (?:NDS_RENDERER_(?:CVG_X_ALPHA|ZMODE_\w+|FORCE_BL)|NDS_STAGE_GX_TURN_\w+) .*$',
                         names + '\n' + (ROOT / 'include/nds/nds_stage_gx.h').read_text(encoding='utf-8'), re.M)
    defines.append(f'#define NDS_NATIVE_STAGE_RUN_FLAG_HEAD_XLU {gx.stage.RUN_FLAG_HEAD_XLU}u')
    text = CODE.replace('@DEFINES@', '\n'.join(defines)).replace('@HOLD@', hold.group(0)).replace(
        '@CODE@', '\n'.join((function(owners, hold.group(1)), function(effects, 'ndsRendererHardwareBlenderReadsAlpha'))))
    (folder / 'soft.c').write_text(text, encoding='utf-8')
    built = subprocess.run([shutil.which('gcc'), '-std=gnu11', '-w', str(folder / 'soft.c'), '-o', str(folder / 'soft.exe')],
                           capture_output=True, text=True)
    assert built.returncode == 0, built.stderr
    ran = subprocess.run([str(folder / 'soft.exe')], input='\n'.join('%x %x' % row for row in rows),
                         capture_output=True, text=True)
    return [tuple(map(int, line.split())) for line in ran.stdout.splitlines()]


def textured_runs(packet):
    """(run, its picture's format) of every textured run, in the packet's order."""
    st, formats, tile = gx.stage, {}, 0
    for segment in packet.segments:
        formats, tile = {}, 0
        for b in range(segment.first_binding, segment.first_binding + segment.binding_count):
            binding = packet.bindings[b]
            for span, run in [(packet.state_spans[r], r) for r in range(
                    binding.first_run, binding.first_run + binding.run_count)] + [
                    (packet.state_spans[len(packet.runs) + b], None)]:
                for at in range(span.first_state, span.first_state + span.state_count):
                    delta = packet.state_deltas[packet.state_sequence[at]]
                    if delta.w0 >> 24 == st.OP_SETTILE:
                        formats[delta.w1 >> 24 & 7] = delta.w0 >> 21 & 7
                    elif delta.w0 >> 24 == st.OP_TEXTURE:
                        tile = delta.w0 >> 8 & 7
                if run is not None and gx.texture_used(packet.policies[packet.runs[run].state_policy]):
                    yield run, formats.get(tile)


def test_an_alpha_of_its_own_is_kept_wherever_it_is_read(tmp_path):
    rows, places = [], []
    for name in gx.STAGES:
        packet = gx.stage.generate(gx.stage._paths.REPO_ROOT, name)
        for run, fmt in textured_runs(packet):
            if fmt == FMT_IA:
                rows.append((packet.runs[run].flags, packet.policies[packet.runs[run].state_policy].othermode_l))
                places.append((name, packet.bindings[packet.runs[run].binding_index].root_offset))
    found = asked(rows, tmp_path)
    assert len(found) == len(rows)
    read = [(place, soft) for place, (soft, _, reads) in zip(places, found) if reads]
    assert {('yamabuki', 0x6920), ('yamabuki', 0x6980)} <= {place for place, _ in read}
    assert [place for place, soft in read if not soft] == []
    # An I picture is coverage on the second head alone.
    assert all(coverage == bool(flags & gx.stage.RUN_FLAG_HEAD_XLU) for (flags, _), (_, coverage, _) in zip(rows, found))
