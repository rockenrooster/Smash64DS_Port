"""A file's symbol is looked for among that file's rows of the table only (ndsRelocKnownSymbol, src/port/reloc_backend_extern_trees.c):
the answer has to be the one that a look at every row gives. The console's own code, over tables of all kinds."""
import pathlib
import random
import re
import struct

import pytest

import test_slope_contour as slope
from test_slope_contour import ROOT, pytestmark, quiet_faults       # noqa: F401

SOURCE = (ROOT / 'src/port/reloc_backend_extern_trees.c').read_text(encoding='utf-8')
INVALID = 0xffffffff
DRIVER = r'''
#include <ssb_types.h>
#include <string.h>
#define NDS_COLD
#undef ARRAY_COUNT
#define ARRAY_COUNT(a) sRows
#define NDS_RELOC_ASSET_INVALID 0xffffffffu
typedef struct { u32 asset_id; const void *symbol; u32 offset; } NDSRelocKnownAssetSymbol;
static NDSRelocKnownAssetSymbol sNdsKnownAssetSymbols[2048];
static u32 sRows;
@TEXT@
/* The rows, then pairs of a file and a symbol: which row answers, or -1, and how many rows were compared for all. */
void find(const u32 *in, u32 rows, u32 pairs, s32 *out)
{
    u32 i;

    sRows = rows; sNdsRelocSymbolRunCount = 0u;
    memcpy(sNdsKnownAssetSymbols, in, rows * sizeof(sNdsKnownAssetSymbols[0]));
    for (in += 3 * rows, i = 0; i < pairs; i++, in += 2) {
        const NDSRelocKnownAssetSymbol *known = ndsRelocKnownSymbol(in[0], (const void *)in[1]);
        out[i] = (known != NULL) ? known - sNdsKnownAssetSymbols : -1;
    }
}
'''


@pytest.fixture(scope='module')
def console(tmp_path_factory):
    text = re.search(r'^#define NDS_RELOC_SYMBOL_RUNS .*?^static const NDSRelocKnownAssetSymbol \*ndsRelocKnownSymbol\(.*?^\}', SOURCE, re.M | re.S).group(0)
    return slope.Console(*slope.linked(tmp_path_factory.mktemp('symbols'), 'find', {'driver.c': DRIVER.replace('@TEXT@', text)}, (('driver.c', '-mthumb'),)))


@pytest.mark.parametrize('files, runs', ((1, 1), (72, 75), (40, 96), (60, 97), (90, 300), (3, 40)))
def test_the_file_s_rows_answer_as_all_of_them(console, files, runs):
    r, found = random.Random(runs), 0
    for _ in range(12):
        ids = r.sample([*range(300), 0x0b77, INVALID, 0xffff], files)
        rows = []
        for _ in range(runs):
            asset = r.choice(ids)
            rows += [(asset, 0x02000000 + 4 * r.randrange(400), r.randrange(1 << 16)) for _ in range(r.choice((1, 1, 2, 9, 30)))]
        rows = rows[:2048]
        pairs = [r.choice(rows)[:2] if r.random() < 0.6 else (r.choice(ids + [777]), 0x02000000 + 4 * r.randrange(400)) for _ in range(300)]
        want = [next((i for i, row in enumerate(rows) if row[0] == a != INVALID and row[1] == s), -1) for a, s in pairs]
        mu = console.mu
        mu.mem_write(slope.IN, b''.join(struct.pack('<3I', *row) for row in rows) + b''.join(struct.pack('<2I', *p) for p in pairs))
        for name, v in (('R0', slope.IN), ('R1', len(rows)), ('R2', len(pairs)), ('R3', slope.OUT), ('SP', slope.STACK), ('LR', slope.END)):
            mu.reg_write(getattr(slope.reg, 'UC_ARM_REG_' + name), v)
        mu.emu_start(console.names['find'] | 1, slope.END)
        assert list(struct.unpack(f'<{len(pairs)}i', mu.mem_read(slope.OUT, 4 * len(pairs)))) == want
        found += sum(w >= 0 for w in want)
    assert found > 1000


def test_the_table_has_addresses_only():
    """An offset by itself (below the console's memory) is not looked for in the table: each of its rows names a variable."""
    table = (ROOT / 'src/port/reloc_backend_symbol_tables.c').read_text(encoding='utf-8')
    assert '#define NDS_KNOWN_ASSET_SYMBOL(asset, name, value) { asset, &name, value },' in table
    body = re.search(r'sNdsKnownAssetSymbols\[\] = \{(.*?)^\};', table, re.M | re.S).group(1)
    rows = re.sub(r'/\*.*?\*/', '', body, flags=re.S)
    assert not re.sub(r'\bNDS_\w+\(NDS_KNOWN_ASSET_SYMBOL\)|\{\s*[^{}]*?,\s*&\w+,[^{}]*?\},?|^\s*#.*$|\s', '', rows, flags=re.M)
    assert 'if (raw_symbol >= 0x02000000u)\n    {\n        NDSRelocSymbolMemo *const memo' in SOURCE
