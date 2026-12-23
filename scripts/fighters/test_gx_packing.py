"""A packed geometry command word ends with a command that has a parameter, or a 0 word follows it.

GBATEK (GXFIFO, packed commands): "top-most packed command MUST have parameters"; libnds (glCallList): "There is
sometimes a problem when you pack the GFX_END command into a list, so don't." An emulator accepts such a word
silently, so only the generators' own checks and these tests notice one. The fighters' packer, its unrolled twin and
the walk over its words are compiled from the source and fed random command sequences, beside the Python packer."""
import random
import re
import struct
import subprocess
from pathlib import Path

import fighter_list_emitter as fle

ROOT = Path(__file__).resolve().parents[2]
LISTS = ROOT / 'src/nds/nds_renderer_native_lean_lists.c'
KEPT = ROOT / 'src/nds/nds_list_record.exec.inc'
STREAM = ROOT / 'include/nds/nds_gx_stream.h'
PARAMS = {0x10: 1, 0x11: 0, 0x12: 1, 0x13: 1, 0x14: 1, 0x15: 0, 0x16: 16, 0x17: 12, 0x1c: 3, 0x20: 1, 0x21: 1, 0x22: 1,
          0x23: 2, 0x24: 1, 0x25: 1, 0x26: 1, 0x27: 1, 0x28: 1, 0x29: 1, 0x2a: 1, 0x2b: 1, 0x30: 1, 0x32: 1, 0x33: 1, 0x40: 1}
HEAD = r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
typedef uint8_t u8; typedef uint32_t u32;
#define TRUE 1
#define FALSE 0
#define NDS_RENDERER_POLY_ID_MASK 63u
'''
MAIN = r'''
int main(void)
{
    static u32 words[65536], moved[65536], params[16]; u32 unrolled, count, op, takes, i;
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY); _setmode(_fileno(stdout), _O_BINARY);
#endif
    while (fread(&unrolled, 4, 1, stdin) == 1) {
        NDSFtrLeanPacker pack = { words, 0, 65536, 0, 4, 0, 0, 0 }, *pk = &pack;
        u32 ok, vtx10 = TRUE;
        fread(&count, 4, 1, stdin);
        while (count--) {
            fread(&op, 4, 1, stdin); fread(&takes, 4, 1, stdin); fread(params, 4, takes, stdin);
            if (op == 0x23u) vtx10 = FALSE;
            if (unrolled) {
                u32 *w = pk->words, n = pk->count, cw = pk->cmd_word, slot = pk->cmd_slot, lp = pk->last_params, hv = pk->header_valid;
                NDS_FTR_LEAN_OP(op, takes);
                for (i = 0; i < takes; i++) w[n++] = params[i];
                pk->count = n; pk->cmd_word = cw; pk->cmd_slot = slot; pk->last_params = lp; pk->header_valid = hv;
            } else {
                u32 first = ndsFtrLeanPack(pk, op, takes);
                for (i = 0; i < takes; i++) words[first + i] = params[i];
            }
        }
        ndsFtrLeanPackClose(pk);
        fwrite(&pk->count, 4, 1, stdout); fwrite(words, 4, pk->count, stdout);
        ok = ndsFtrLeanCopyWords(moved, words, pk->count, 5u, vtx10);
        fwrite(&ok, 4, 1, stdout); fwrite(moved, 4, pk->count, stdout);
    }
    return 0;
}
'''


def definition(source, name, opening='{', closing='}'):
    """The definition of a function or table, from its `static` to its closing brace."""
    at = re.search(rf'^static [^;{{]*?\b{name}\b(?=[^;]*\{{)', source, re.M | re.S).start()
    i = source.index(opening, at)
    depth = 0
    for i in range(i, len(source)):
        depth += (source[i] == opening) - (source[i] == closing)
        if depth == 0:
            return source[at:i + 1]
    raise AssertionError(name)


def build(tmp_path):
    source = LISTS.read_text(encoding='utf-8')
    packer = source[source.index('typedef struct NDSFtrLeanPacker'):]
    packer = packer[:packer.index('} NDSFtrLeanPacker;') + len('} NDSFtrLeanPacker;')]
    macro = re.search(r'^#define NDS_FTR_LEAN_OP\(.*?while \(0\)$', source, re.M | re.S).group()
    parts = [HEAD, packer] + [definition(source, name) for name in ('ndsFtrLeanPack', 'ndsFtrLeanPackClose')]
    parts += [definition(source, 'sNdsFtrLeanGxParams') + ';']
    parts += [definition(source, name) for name in ('ndsFtrLeanPackPad', 'ndsFtrLeanCopyWords')]
    c = tmp_path / 'packing.c'
    c.write_text(re.sub(r'__attribute__\(\((?:[^()]|\([^()]*\))*\)\)', '', '\n'.join(parts + [macro, MAIN])), encoding='utf-8')
    exe = tmp_path / 'packing.exe'
    subprocess.run(['gcc', '-O2', '-Wall', '-Wno-unused-result', str(c), '-o', str(exe)], check=True)
    return exe


def walk(words):
    """[(command, parameters)] by the rule itself, not by any of the readers."""
    out, i = [], 0
    while i < len(words):
        ops = [c for c in struct.pack('<I', words[i]) if c]
        i += 1
        assert ops, f'an empty header at word {i - 1}'
        for op in ops:
            out.append((op, tuple(words[i:i + PARAMS[op]])))
            i += PARAMS[op]
        if PARAMS[ops[-1]] == 0:
            assert words[i] == 0, f'no 0 word at {i}'
            i += 1
    assert i == len(words)
    return out


def sequences():
    rng = random.Random(20261222)
    none = [op for op, n in PARAMS.items() if n == 0]
    for k in range(3000):
        share = (0.0, 0.1, 0.5, 1.0)[k % 4]          # of the commands that take no parameter
        some = [o for o in PARAMS if PARAMS[o]]
        if k % 8 >= 4:
            some = [0x21, 0x22, 0x24] * 12 + [0x29]      # a run of corners, as nearly all of a list is
        yield [(op, tuple(rng.getrandbits(32) for _ in range(PARAMS[op])))
               for op in (rng.choice(none) if rng.random() < share else rng.choice(some)
                          for _ in range(rng.randint(1, 60)))]


def test_a_word_ends_with_a_parameter_or_a_zero_follows(tmp_path):
    exe = build(tmp_path)
    cases = list(sequences())
    blob = b''
    for k, commands in enumerate(cases):
        blob += struct.pack('<2I', k // 4 % 2, len(commands))
        for op, params in commands:
            blob += struct.pack(f'<{2 + len(params)}I', op, len(params), *params)
    out = subprocess.run([str(exe)], input=blob, capture_output=True, check=True).stdout
    at = zeros = 0
    for commands in cases:
        n, = struct.unpack_from('<I', out, at)
        words = list(struct.unpack_from(f'<{n}I', out, at + 4))
        ok, *moved = struct.unpack_from(f'<{n + 1}I', out, at + 4 + 4 * n)
        at += 8 + 8 * n
        assert walk(words) == commands
        # The Python packer writes the same words.
        twin = fle.Packer()
        for op, params in commands:
            fle.PARAMS.setdefault(op, PARAMS[op])
            twin.cmd(op, params)
        if twin.last_params == 0:
            twin.words.append(0)
        assert twin.words == words
        # The walk finds every polygon's ID, and nothing else.
        assert ok == 1
        assert walk(moved) == [(op, ((p[0] & ~(63 << 24)) | (((p[0] >> 24) + 5 & 63) << 24),) if op == 0x29 else p)
                               for op, p in commands]
        zeros += n - sum(1 + len(p) for _, p in commands) + sum(1 for _ in commands) - headers(words)
    assert at == len(out)
    assert zeros > 1000                               # the cases did meet the rule


def headers(words):
    count = i = 0
    while i < len(words):
        ops = [c for c in struct.pack('<I', words[i]) if c]
        count += 1
        i += 1 + sum(PARAMS[op] for op in ops) + (PARAMS[ops[-1]] == 0)
    return count


def test_kept_lists_pack_each_command_with_its_parameters():
    """An owner's list that is kept (nds_list_record.exec.inc) holds no command without one, so none of its words
    can end with one."""
    kept = KEPT.read_text(encoding='utf-8')
    number = {name: int(value, 16) for name, value in
              re.findall(r'^#define (NDS_(?:GX|LIST)_CMD_\w+)\s+0x([0-9a-f]+)u', STREAM.read_text(encoding='utf-8') + kept, re.M)}
    calls = re.findall(r'\bndsListCommand\((\w+)\);((?:\s*ndsListParameter\([^;]*\);)*)', kept)
    assert len(calls) == len(re.findall(r'\bndsListCommand\((?!u32)', kept)) >= 9
    for name, parameters in calls:
        assert parameters.count('ndsListParameter(') == PARAMS[number[name]] > 0, name
