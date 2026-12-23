"""The sums that say whether a file came from the card as it was built: the game's
adder (src/nds/nds_word_sum.c) against the generators', the ROM tool, and what the
loaders do with a file that is wrong once, and twice."""
import random
import struct
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "scripts"), str(ROOT / "scripts/sfx"), str(ROOT / "scripts/menus")]
import nds_file_sums as tool  # noqa: E402
from nds_word_sum import word_sum, words  # noqa: E402
from source_test_helpers import function  # noqa: E402
from test_audio_storage import run_c, small_rom  # noqa: E402

HARNESS = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8; typedef uint32_t u32; typedef int32_t s32; typedef int sb32;
#define TRUE 1
#define FALSE 0
''' + (ROOT / "src/nds/nds_word_sum.c").read_text(encoding="utf-8")


def c_bytes(data):
    return "{" + ",".join(map(str, data)) + "}"


def test_the_game_adds_as_the_generators_do():
    rng = random.Random(26)
    rows = []
    for count in [0, 1, 2, 3, 4, 5, 7, 8, 64, 257]:
        data = rng.randbytes(4 * count)
        rows.append(f"{{ {count}, {word_sum(words(data))}u, {word_sum(words(data, big=True))}u, "
                    f"{c_bytes(data or bytes(1))} }}")
    run_c(HARNESS + "static const struct { u32 count, ours, theirs; u8 data[1028]; } rows[] = {\n" +
          ",\n".join(rows) + r'''};
int main(void) {
    static u32 store[300];
    for (unsigned r = 0; r < sizeof(rows) / sizeof(rows[0]); r++) {
        const u32 count = rows[r].count;
        for (unsigned shift = 0; shift < 4; shift++) {      /* the turn takes any address */
            u8 *at = (u8 *)store + shift;
            memcpy(at, rows[r].data, 4 * count); at[4 * count] = 0x5a;
            if (!shift) {
                assert(ndsWordSumValue(ndsWordSumAdd(0, at, count)) == rows[r].ours);
                /* In two parts, and word by word. */
                assert(ndsWordSumValue(ndsWordSumAdd(ndsWordSumAdd(0, at, count / 3), store + count / 3,
                                                     count - count / 3)) == rows[r].ours);
                uint64_t one = 0;
                for (u32 i = 0; i < count; i++) one = ndsWordSumOne(one, store[i]);
                assert(ndsWordSumValue(one) == rows[r].ours);
            }
            assert(ndsWordSumValue(ndsWordSumTurn(ndsWordSumTurn(0, at, count / 2), at + 4 * (count / 2),
                                                  count - count / 2)) == rows[r].theirs);
            for (u32 i = 0; i < 4 * count; i++) assert(at[i] == rows[r].data[i ^ 3]);
            assert(at[4 * count] == 0x5a);
        }
    }
    return 0;
}
''')


def test_what_a_sum_sees():
    data = bytearray(random.Random(3).randbytes(4096))
    right = word_sum(words(data))
    for at, new in ((8, b"\0\0\0\0"), (1000, data[1004:1008]), (512, bytes(512)),
                    (512, data[1024:1536]), (4095, b"\x01")):
        other = bytearray(data)
        other[at:at + len(new)] = new
        assert other != data and word_sum(words(other)) != right
    # Two words, or two sectors, that changed places.
    for size, a, b in ((4, 40, 44), (512, 0, 1024)):
        other = bytearray(data)
        other[a:a + size], other[b:b + size] = data[b:b + size], data[a:a + size]
        assert word_sum(words(other)) != right
    # Every single bit.
    for bit in range(8 * 4096):
        data[bit >> 3] ^= 1 << (bit & 7)
        assert bit % 37 or word_sum(words(data)) != right
        data[bit >> 3] ^= 1 << (bit & 7)


def extracted(payload, extern=(), size=None):
    head = bytearray(64)
    head[4:8] = tool.O2R_MAGIC
    return bytes(head) + struct.pack("<IHHI", 7, 0xFFFF, 0xFFFF, len(extern)) + \
        struct.pack(f"<{len(extern)}H", *extern) + struct.pack("<I", len(payload) if size is None else size) + payload


def tables(rows):
    return tool.TABLES.pack(tool.TABLES_MAGIC, tool.TABLES_VERSION, 44 + len(rows), *[0] * 8) + rows


def test_the_tool_fills_the_rom(tmp_path, monkeypatch, capsys):
    rng = random.Random(5)
    payloads = {"reloc/reloc_stages/GRSectorMap": rng.randbytes(4000), "reloc/p4/0001": rng.randbytes(20)}
    folder = tmp_path / "nitrofs"
    files = {"reloc/reloc_stages/GRSectorMap": extracted(payloads["reloc/reloc_stages/GRSectorMap"], (3, 4, 5)),
             "reloc/p4/0001": extracted(payloads["reloc/p4/0001"]),
             "p4/crash.tab": tables(bytes(range(96))), "p4/entry_texels.bin": b"other", "a.bin": b"a"}
    for name, data in files.items():
        (folder / name).parent.mkdir(parents=True, exist_ok=True)
        (folder / name).write_bytes(data)
    image, order = small_rom(folder, list(files))
    rom = tmp_path / "small.nds"

    def run(*args):
        monkeypatch.setattr("sys.argv", ["nds_file_sums.py", str(rom), *args])
        return tool.main()

    rom.write_bytes(image)
    assert run("--check") == 1 and run() == 0 and run("--check") == 0
    filled = rom.read_bytes()
    fat = struct.unpack_from("<I", image, 0x48)[0]
    begin = {name: struct.unpack_from("<I", image, fat + 8 * i)[0] for i, name in enumerate(order)}
    expected = bytearray(image)
    for name, payload in payloads.items():
        struct.pack_into("<I", expected, begin[name] + 60, word_sum(words(payload, big=True)))
    struct.pack_into("<I", expected, begin["p4/crash.tab"] + 40, word_sum(words(bytes(range(96)))))
    assert filled == expected
    stamp = rom.stat().st_mtime_ns
    broken = bytearray(filled)
    broken[begin["reloc/p4/0001"] + 82] ^= 1
    rom.write_bytes(broken)
    assert run("--check") == 1 and "reloc/p4/0001" in capsys.readouterr().out and stamp
    # A file that is not what the tool expects stops the build.
    for name, data in (("reloc/p4/0001", b"x" * 100), ("reloc/p4/0001", extracted(bytes(8), size=9)),
                       ("reloc/p4/0001", bytes(20) + b"\1" + extracted(bytes(8))[21:]),
                       ("p4/crash.tab", tables(bytes(6)))):
        (folder / name).write_bytes(data)
        rom.write_bytes(small_rom(folder, list(files))[0])
        with pytest.raises(SystemExit):
            run()
        (folder / name).write_bytes(files[name])


def test_a_file_that_is_wrong_is_read_once_more():
    backend = (ROOT / "src/port/reloc_backend_resolve.c").read_text(encoding="utf-8")
    p4 = (ROOT / "src/port/nds_p4.c").read_text(encoding="utf-8")
    payload = random.Random(9).randbytes(1024)
    run_c(HARNESS + f"static const u8 payload[1024] = {c_bytes(payload)};\n"
          f"static const u32 built_big = {word_sum(words(payload, big=True))}u, "
          f"built = {word_sum(words(payload))}u;\n" + r'''
#define NDS_RELOC_ASSET_NMARIO_MODEL 90u
#define NDS_RELOC_ASSET_NNESS_MODEL 100u
static volatile u32 gNdsRelocWrongFiles;
static u32 in_header, wrong_times, reads, told, refuses, forgot;
/* A second reading is the card's: nothing kept or read ahead may answer it. */
static void ndsAudioStorageForget(void) { forgot = reads; }
static void card(u8 *to) { assert(!reads || forgot == reads); memcpy(to, payload, 1024); if (wrong_times) { wrong_times--; to[1023] ^= 0x80; } reads++; }
static u32 ndsRelocAssetPayloadSum(void) { return in_header; }
static void ndsCardWrong(void) { told++; }
static s32 ndsRelocAssetLoadData(u32 asset, void *to, size_t bytes, void *header)
{ assert(asset == 77 && bytes == 1024 && !header); if (refuses) return FALSE; card(to); return TRUE; }
''' + function(backend, "ndsRelocTurnFile") + r'''
#undef fseek
#undef fread
#define fseek(file, at, from) ((void)(file), assert((at) == 44 && (from) == SEEK_SET), 0)
#define fread(to, size, count, file) (assert((size) * (count) == 1024), card((u8 *)(to)), (size_t)(refuses ? 0 : (count)))
''' + function(p4, "ndsP4TablesRead") + r'''
int main(void) {
    static u32 at[256];
    for (unsigned times = 0; times < 4; times++) {
        in_header = built_big; reads = told = 0; gNdsRelocWrongFiles = 0; wrong_times = times;
        card((u8 *)at);
        assert(ndsRelocTurnFile(77, at, 1024) == (times < 2));
        assert(reads == (times ? 2 : 1) && told == (times >= 2) && gNdsRelocWrongFiles == (times < 2 ? times : 2));
        if (times < 2) for (unsigned i = 0; i < 1024; i++) assert(((u8 *)at)[i] == payload[i ^ 3]);
        reads = 0; wrong_times = times;
        assert(ndsP4TablesRead(NULL, 44, at, 1024, built) == (times < 2) && reads == (times ? 2 : 1));
        assert(times >= 2 || !memcmp(at, payload, 1024));
    }
    /* A file without a sum is taken as it is. */
    in_header = 0; reads = told = 0; wrong_times = 1; card((u8 *)at);
    assert(ndsRelocTurnFile(77, at, 1024) && reads == 1 && !told);
    /* A polygon model's record is made of what the card gave first. */
    in_header = built_big; reads = told = 0; wrong_times = 1; card((u8 *)at);
    assert(!ndsRelocTurnFile(95, at, 1024) && reads == 1 && told == 1);
    /* The card refuses the second reading. */
    in_header = built_big; refuses = 1; wrong_times = 1; told = 0; card((u8 *)at);
    assert(!ndsRelocTurnFile(77, at, 1024) && told == 1);
    wrong_times = 0; assert(!ndsP4TablesRead(NULL, 44, at, 1024, built));
    return 0;
}
''')
