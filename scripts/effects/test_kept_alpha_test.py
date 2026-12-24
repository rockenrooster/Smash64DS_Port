"""The alpha test of Results' darkened pictures (ndsGxsKeepAlphaTest, nds_gx_stream.c): on for the engine whatever the draws
write meanwhile, unseen by them, and gone without a trace: the engine's words are then what the draws have last set."""
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
STREAM = ROOT / 'src/nds/nds_gx_stream.c'
RESULTS = ROOT / 'src/nds/nds_results_oam.c'

HARNESS = r'''
#include <stdint.h>
#include <stdio.h>
#define GL_TEXTURE_2D 1u
#define GL_ALPHA_TEST 4u
#define GL_BLEND 8u
static uint16_t GFX_CONTROL, GFX_ALPHA_TEST;
static struct { uint32_t step; } gNdsGxs;
static struct { uint32_t control, alpha_ref; } sGxs;
@CODE@
#define ENABLE(bits) ndsGxsSetControl(ndsGxsControl() | (bits))
#define DISABLE(bits) ndsGxsSetControl(ndsGxsControl() & ~(uint32_t)(bits))
#define CHECK(line, condition) if (!(condition)) { printf("%d: control %x ref %u, own %x\\n", line, GFX_CONTROL, GFX_ALPHA_TEST, ndsGxsControl()); return 1; }
int main(void)
{
    ndsGxsSetControl(GL_TEXTURE_2D | GL_BLEND); ndsGxsSetAlphaRef(3);
    GFX_CONTROL |= 1u << 13;                                          /* a fault, which writing it back would clear */
    ndsGxsKeepAlphaTest(0);
    CHECK(__LINE__, (GFX_CONTROL == (9u | (1u << 13))) && (GFX_ALPHA_TEST == 3))
    ndsGxsKeepAlphaTest(15);                                          /* the first dark picture */
    CHECK(__LINE__, (GFX_CONTROL == 13u) && (GFX_ALPHA_TEST == 15) && (ndsGxsControl() == 9u))
    DISABLE(GL_ALPHA_TEST); DISABLE(GL_BLEND); ENABLE(GL_BLEND);      /* the next one's fighters */
    CHECK(__LINE__, (GFX_CONTROL == 13u) && (GFX_ALPHA_TEST == 15) && (ndsGxsControl() == 9u))
    ndsGxsKeepAlphaTest(15);
    CHECK(__LINE__, (GFX_CONTROL == 13u) && (ndsGxsControl() == 9u))
    ndsGxsKeepAlphaTest(0);
    CHECK(__LINE__, (GFX_CONTROL == 9u) && (GFX_ALPHA_TEST == 3))
    ndsGxsKeepAlphaTest(15);                                          /* somebody has a test of his own meanwhile */
    ENABLE(GL_ALPHA_TEST); ndsGxsSetAlphaRef(7);
    CHECK(__LINE__, (GFX_CONTROL == 13u) && (GFX_ALPHA_TEST == 15) && (ndsGxsControl() == 13u))
    ndsGxsKeepAlphaTest(0);
    CHECK(__LINE__, (GFX_CONTROL == 13u) && (GFX_ALPHA_TEST == 7))
    DISABLE(GL_ALPHA_TEST);
    CHECK(__LINE__, GFX_CONTROL == 9u)
    ndsGxsKeepAlphaTest(15);                                          /* the next scene records its first picture */
    sGxs.control = ndsGxsControl(); sGxs.alpha_ref = (sGxsAlphaKept != 0u) ? sGxsOwnAlphaRef : GFX_ALPHA_TEST; gNdsGxs.step = 4;
    ENABLE(GL_ALPHA_TEST); ndsGxsSetAlphaRef(8);
    CHECK(__LINE__, (GFX_CONTROL == 13u) && (GFX_ALPHA_TEST == 15) && (sGxs.control == 13u) && (sGxs.alpha_ref == 8))
    DISABLE(GL_ALPHA_TEST); ndsGxsKeepAlphaTest(0);
    CHECK(__LINE__, (GFX_CONTROL == 9u) && (GFX_ALPHA_TEST == 7) && (sGxs.control == 9u))
    return 0;
}
'''


def function(text, name):
    found = re.search(r'^(?!static inline)[\w ]*\b' + name + r'\([^;{]*\)\n\{\n.*?^\}\n', text, re.S | re.M)
    assert found, name
    return found.group(0)


def test_kept_over_the_draws_and_gone_without_a_trace(tmp_path):
    text = STREAM.read_text(encoding='utf-8')
    code = '\n'.join(re.findall(r'^static uint32_t (?:sGxsAlphaKept|sGxsOwnControl|sGxsOwnAlphaRef);$', text, re.M))
    code += '\n' + '\n'.join(function(text, n) for n in ('ndsGxsControl', 'ndsGxsSetControl', 'ndsGxsSetAlphaRef', 'ndsGxsKeepAlphaTest'))
    c = tmp_path / 'kept.c'
    c.write_text(HARNESS.replace('@CODE@', code), encoding='utf-8')
    exe = tmp_path / 'kept.exe'
    subprocess.run(['gcc', '-O1', '-std=gnu11', '-w', str(c), '-o', str(exe)], check=True)
    done = subprocess.run([str(exe)], capture_output=True, text=True)
    assert done.returncode == 0, done.stdout


def test_results_gives_it_back_when_it_goes():
    text = RESULTS.read_text(encoding='utf-8')
    assert 'ndsGxsKeepAlphaTest(0u);' in function(text, 'ndsResultsOamExit')
    assert 'sNdsResultsTinted = FALSE;' in function(text, 'ndsResultsOamBeginFrame')
