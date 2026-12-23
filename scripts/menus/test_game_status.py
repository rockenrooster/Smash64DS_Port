"""menus/game_status.bin: scripts/menus/generate_game_status.py makes it, and
ndsRelocLoadIfGameStatus (src/port/reloc_backend_force_load.c) reads it.

The pictures are held against their definition, every texel looked up by itself; the
image against what it is cut out of; and the game's own loader reads files made
here, right ones and ones that a card has spoilt once or twice."""
from pathlib import Path
import random
import shutil
import struct
import subprocess
import sys

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "scripts"), str(ROOT / "scripts/menus")]
import generate_game_status as tool  # noqa: E402
from source_test_helpers import function, source as read_split  # noqa: E402

LOADER = (ROOT / "src/port/reloc_backend_force_load.c").read_text(encoding="utf-8")


class Extracted:
    """A small file as the extraction gives one: records and pixels, and the chain
    of pointers through it."""

    def __init__(self) -> None:
        self.words: list[int] = []
        self.pointers: list[tuple[int, int]] = []

    def add(self, words: list[int]) -> int:
        self.words += [0] * (len(self.words) & 1)
        at = 4 * len(self.words)
        self.words += words
        return at

    def sprite(self, rng: random.Random, width: int, height: int, size: int = 3) -> int:
        """A picture in strips; every other row has the halves of its groups exchanged."""
        step = rng.choice((8, 16, 24))
        row = (width + 3) // 4 * 4 if size == 3 else (width + 15) // 16 * 16
        maps = []
        for top in range(0, height, step):
            rows = min(step, height - top)
            count = row * rows if size == 3 else (row * rows + 3) // 4
            pixels = self.add([rng.getrandbits(24) << 8 | rng.choice((0, 255, 255, 255, rng.getrandbits(8))) if size == 3
                               else rng.getrandbits(32) for _ in range(count)])
            maps.append((width << 16 | row, 0, pixels, rows << 16))
        first = self.add([w for m in maps for w in m])
        self.pointers += [(first + 16 * i + 8, m[2]) for i, m in enumerate(maps)]
        words = [0, width << 16 | height] + [rng.getrandbits(32) for _ in range(8)] + \
                [len(maps) << 16, step << 16 | step, size << 16, first, 0, 0, 0]
        at = self.add(words)
        self.pointers.append((at + 52, first))
        return at

    def file(self) -> bytes:
        words = list(self.words)
        chain = sorted(self.pointers)
        for i, (slot, target) in enumerate(chain):
            following = chain[i + 1][0] // 4 if i + 1 < len(chain) else 0xFFFF
            words[slot // 4] = following << 16 | target // 4
        header = bytearray(76)
        struct.pack_into("<HH", header, 68, chain[0][0] // 4, 0xFFFF)
        return bytes(header) + struct.pack("<I", 4 * len(words)) + struct.pack(f">{len(words)}I", *words)


def texel(src: tool.Source, sprite: int, x: int, y: int) -> int:
    """By its definition: which strip has the row, and where the texel lies in it."""
    from_ = 0
    for width, rows, pixels, _ in src.bitmaps(sprite):
        if from_ <= y < from_ + rows:
            row = y - from_
            return src.word[pixels // 4 + row * width + (x ^ (2 if row & 1 else 0))]
        from_ += src.half(sprite + 44)
    raise AssertionError((x, y))


def pixel(src: tool.Source, sprite: int, dx: int, dy: int) -> int:
    from fractions import Fraction
    width, height = src.half(sprite + 4), src.half(sprite + 6)
    x, y = dx * Fraction(5, 4) + Fraction(1, 8), dy * Fraction(5, 4) + Fraction(1, 8)
    left, up = int(x), int(y)
    if left >= width or up >= height:
        return 0
    alpha, colour = Fraction(0), [Fraction(0)] * 3
    for a, wa in ((left, 1 - (x - left)), (min(left + 1, width - 1), x - left)):
        for b, wb in ((up, 1 - (y - up)), (min(up + 1, height - 1), y - up)):
            t = texel(src, sprite, a, b)
            alpha += (t & 255) * wa * wb
            colour = [c + (t >> shift & 255) * (t & 255) * wa * wb for c, shift in zip(colour, (24, 16, 8))]
    half = Fraction(1, 2)
    if alpha == 0 or int(alpha + half) < 112:
        return 0
    red, green, blue = (int(c / alpha + half) for c in colour)
    return 0x8000 | red >> 3 | green >> 3 << 5 | blue >> 3 << 10


def test_the_pictures_are_the_definition_s():
    rng = random.Random(4)
    drawn = 0
    for _ in range(12):
        file = Extracted()
        width, height = rng.randrange(17, 72), rng.randrange(20, 74)
        sprite = file.sprite(rng, width, height)
        src = tool.Source(file.file())
        wide, high = -(-width * 4 // 5), -(-height * 4 // 5)
        # Two cells side by side, the second with a margin.
        cut = min(32, wide - 1)
        tiles = [(0, 0, cut, min(high, 64), 32, 64, 0, 0), (cut, 0, min(wide - cut, 30), min(high, 62), 32, 64, 1, 2)]
        bank = bytearray(2 * 2 * 32 * 64 + 6)
        tool.letter(src, sprite, tiles, bank, 0)
        assert bank[-6:] == bytes(6)
        got = struct.unpack(f"<{len(bank) // 2}H", bank)
        want = [0] * len(got)
        for n, (sx, sy, w, h, cell_w, cell_h, pad_x, pad_y) in enumerate(tiles):
            for y in range(h):
                for x in range(w):
                    want[n * 32 * 64 + (pad_y + y) * cell_w + pad_x + x] = pixel(src, sprite, sx + x, sy + y)
        assert list(got) == want
        drawn += sum(v != 0 for v in want)
    assert drawn > 5000


def test_the_image_is_the_file_without_the_letters():
    rng = random.Random(8)
    for _ in range(40):
        file = Extracted()
        table = []
        for i in range(rng.randrange(2, 7)):
            letter = i == 0 or rng.random() < .5
            size = 3 if letter else rng.choice((0, 1))
            at = file.sprite(rng, rng.randrange(5, 40), rng.randrange(5, 40), size)
            table.append((at, [(0, 0, 1, 1, 8, 8, 0, 0)] if letter else []))
        src = tool.Source(file.file())
        kept, spans, slots = tool.image(src, table)
        place = {}
        for source, at, size in spans:
            assert source % 8 == at % 8
            for i in range(size):
                place[source + i] = at + i
        assert len(set(place.values())) == len(place) and max(place.values()) < len(kept)
        letters = {b for at, tiles in table if tiles for w, _, pixels, m in src.bitmaps(at)
                   for b in range(pixels, pixels + 4 * w * src.half(m + 12))}
        assert not letters & set(place) and letters | set(place) == set(range(src.size))
        # Every pointer of the file is one of the image's, to the same thing; to a letter's pixels it is none.
        assert sorted(a for a, _ in slots) == sorted(place[p] for p in src.pointer)
        for slot, target in src.pointer.items():
            assert dict(slots)[place[slot]] == place.get(target)
        # The rest is the source: words turned, and in a record its halves and bytes where they belong.
        pointers = set(src.pointer)
        records = {at + 4 * i: i for at, _ in table for i in range(tool.SPRITE_WORDS)}
        maps = {m + 4 * i: i for at, _ in table for _, _, _, m in src.bitmaps(at) for i in range(4)}
        for source in range(0, 4 * len(src.word), 4):
            if source not in place or source in pointers:
                continue
            b = src.big[source:source + 4]
            got = kept[place[source]:place[source] + 4]
            if source in records and records[source] == 12:
                assert got[:2] == b[:2]
            elif records.get(source) in tool.BYTES:
                assert got == b
            elif records.get(source) in tool.HALVES or maps.get(source) in (0, 1, 3):
                assert struct.unpack("<2H", got) == struct.unpack(">2H", b)
            else:
                assert got == b[::-1]


def test_a_file_whose_parts_do_not_fit_is_not_made():
    kept, spans, slots, streams = bytes(400), [(0, 0, 400)], [(4, 8), (12, None)], [[100], [3], [0x8001, 5]]
    tool.pack_file(kept, 400, spans, slots, streams)
    for bad in ((bytes(398), spans, slots, streams), (kept, [(0, 8, 400)], slots, streams), (kept, spans, [(400, 8)], streams),
                (kept, spans, [(4, 400)], streams), (kept, spans, [(4, 6)], streams), (kept, spans, [(-4, 8)], streams),
                (kept, spans * 49, slots, streams), (kept, spans, slots * 49, streams), (kept, spans, slots, [[1] * 200, [1], [1]])):
        with pytest.raises(SystemExit):
            tool.pack_file(bad[0], 400, *bad[1:])


def loader_program(files: dict[str, bytes], main: str) -> str:
    begin, end = LOADER.index("#define NDS_RELOC_IF_PATH"), LOADER.index("NDS_COLD size_t lbRelocGetAllocSize(")
    banks = read_split(ROOT / "src/nds/nds_ifcommon_oam.c")
    arrays = "".join(f"static const u8 {name}[] = {{{','.join(map(str, data))}}};\n" for name, data in files.items())
    return r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint32_t u32; typedef uint16_t u16; typedef uint8_t u8; typedef int32_t s32; typedef uint64_t u64;
#define TRUE 1
#define FALSE 0
#define NDS_COLD
#define NDS_DIAG(...) do { __VA_ARGS__; } while (0)
#define NDS_RELOC_IF_COMPACT_MARK 0xe7u
#define NDS_RELOC_ALIGN(n_) (((n_) + 15u) & ~15u)
#include "WORD_SUM"
typedef struct { int open; u32 pos; } NdsRelocAssetStream;
typedef struct { u32 file_id, data_size; u16 reloc_intern_offset, reloc_extern_offset; } NDSRelocAssetHeader;
typedef struct { void *data; u32 data_size; u8 internal_fixups_applied, external_fixups_applied, format_fixups_applied, reserved[3]; } NDSRelocLoadedFile;
''' + arrays + r'''
/* The card: which file it gives at the first opening, the second and so on. */
static const u8 *gives[4]; static u32 gives_bytes[4];
static u32 opened, forgets, forgot_at, wrongs, allocations, begun, ended, added, stored;
static u8 heap[200000]; static u32 heap_used; static u8 *image_at; static u32 image_got;
static void *syTaskmanMalloc(size_t size, u32 align) {
    u8 *at; heap_used = (heap_used + align - 1u) & ~(align - 1u); at = heap + heap_used + 64; heap_used += (u32)size + 128u;
    assert(heap_used < sizeof(heap)); allocations++; image_at = at; image_got = (u32)size; return at; }
static s32 ndsRelocAssetStreamOpen(NdsRelocAssetStream *s, const char *path) {
    assert(!strcmp(path, "nitro:/menus/game_status.bin") && opened < 4u); s->open = 1; s->pos = 0u; return gives[opened++] != NULL; }
static s32 ndsRelocAssetStreamReadNext(NdsRelocAssetStream *s, void *to, u32 bytes) {
    assert(s->open); if (bytes == 0u || bytes > gives_bytes[opened - 1u] - s->pos) return FALSE;
    memcpy(to, gives[opened - 1u] + s->pos, bytes); s->pos += bytes; return TRUE; }
static void ndsRelocAssetStreamClose(NdsRelocAssetStream *s) { s->open = 0; }
static void ndsAudioStorageForget(void) { forgets++; forgot_at = opened; }
static void ndsCardWrong(void) { wrongs++; }
/* A pointer is written as its distance from the image, and 1. */
static void ndsRelocWriteNativePointer(void *slot, const void *target) {
    const u32 v = target ? (u32)((const u8 *)target - image_at) + 1u : 0u; assert((u8 *)slot >= image_at && (u8 *)slot + 4 <= image_at + image_got); memcpy(slot, &v, 4u); }
static NDSRelocLoadedFile record;
static NDSRelocLoadedFile *ndsRelocRegisterLoadedFile(u32 id, u32 bit, void *data, const NDSRelocAssetHeader *h) {
    (void)bit; assert(id == 0x52u && h->file_id == 0x52u && h->reloc_intern_offset == 0xffffu); memset(&record, 0, sizeof(record));
    record.data = data; record.data_size = h->data_size; return &record; }
static void ndsRelocAddStatusBufferFile(u32 token, void *at) { assert(token == 7u && at == image_at); added++; }
#define NDS_IFCOMMON_GO_BANK_BASE 0u
#define NDS_IFCOMMON_GO_BANK_BYTES 17408u
#define NDS_IFCOMMON_END_BANK_BYTES 20736u
static u16 vram[32768]; static u16 spare[2][11264];
#define SPRITE_GFX vram
static u16 *sNdsIFCommonEndBaked[2]; static u32 sNdsIFCommonEndBakedWords[2];
static u32 gNdsIFCommonEndBakedFailCount, gNdsIFCommonEndBakedBytes;
static void ndsIFCommonNativeOamBeginGameStatus(void) {
    begun++; sNdsIFCommonEndBaked[0] = sNdsIFCommonEndBaked[1] = NULL; stored = 0u; for (u32 i = 0u; i < 32768u; i++) assert(vram[i] == 0x5555u); }
static u16 *ndsIFCommonEndBakeStore(u32 words) { assert(words <= 11264u && stored < 2u); return spare[stored++]; }
static s32 ndsRelocIfCompactMap(u32 source_offset, u32 bytes, u32 *out_offset);
static u32 end_says = TRUE;
static s32 ndsIFCommonNativeOamEndGameStatus(const void *image, size_t bytes, s32 (*map)(u32, u32, u32 *)) {
    u32 at; assert(image == image_at && bytes == record.data_size && map(0u, 4u, &at)); ended++; return end_says; }
''' + function(banks, "ndsIFCommonUnpack") + "\n" + function(banks, "ndsIFCommonNativeOamTakeStream") + "\n" + \
        LOADER[begin:end] + r'''
static void card(const u8 *a, u32 n, const u8 *b, u32 m) {
    gives[0] = a; gives_bytes[0] = n; gives[1] = b; gives_bytes[1] = m; opened = forgets = wrongs = allocations = begun = ended = added = heap_used = 0u;
    memset(heap, 0xa5, sizeof(heap)); memset(vram, 0x55, sizeof(vram)); memset(spare, 0, sizeof(spare)); end_says = TRUE; }
/* The image it gave, or NULL. */
static int load(void) { void *const got = ndsRelocLoadIfGameStatus(7u, 0x52u, 0u); assert(got == NULL || got == image_at); return got != NULL; }
/* Nothing beside the image. */
static void beside(void) {
    for (u8 *p = heap; p < heap + heap_used; p++) assert((p >= image_at && p < image_at + image_got) || *p == 0xa5); }
''' + main


def run(tmp_path: Path, program: str) -> None:
    compiler = shutil.which("gcc") or shutil.which("clang")
    if compiler is None:
        pytest.skip("no host C compiler")
    code, exe = tmp_path / "loader.c", tmp_path / "loader.exe"
    code.write_text(program.replace("WORD_SUM", (ROOT / "src/nds/nds_word_sum.c").as_posix()), encoding="utf-8")
    built = subprocess.run([compiler, "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "include"), str(code), "-o", str(exe)],
                           capture_output=True, text=True)
    assert built.returncode == 0, built.stderr[-3000:]
    ran = subprocess.run([str(exe)], capture_output=True, text=True)
    assert ran.returncode == 0, ran.stdout + ran.stderr


def small_file(rng: random.Random) -> tuple[bytes, bytes, list, list, list[bytes]]:
    kept = bytearray(rng.randbytes(12000))
    slots = [(4 * i * 7, rng.choice((None, 4 * rng.randrange(3000)))) for i in range(60)]
    for at, _ in slots:
        kept[at:at + 4] = bytes(4)
    spans = [(0, 0, 5000), (9000, 5000, 7000)]
    banks = []
    for size in (17408, 20736, 20736):
        bank = bytearray(size)
        for _ in range(40):
            at, some = 2 * rng.randrange(size // 2 - 60), rng.randbytes(2 * rng.randrange(1, 60))
            bank[at:at + len(some)] = some
        banks.append(bytes(bank))
    return tool.pack_file(bytes(kept), 16000, spans, slots, [tool.encode(b) for b in banks]), bytes(kept), slots, spans, banks


def test_the_loader_takes_a_right_file_and_reads_a_wrong_one_once_more(tmp_path):
    rng = random.Random(3)
    data, kept, slots, spans, banks = small_file(rng)
    head = 40
    tables = head + 12 * len(spans) + 4 * len(slots)
    # One bit in every word of the sizes, some in the tables, in each stream and in the image.
    where = [4 * i for i in range(10)] + [rng.randrange(head, tables) for _ in range(12)] + \
            [rng.randrange(tables, len(data) - len(kept)) for _ in range(20)] + [rng.randrange(len(data) - len(kept), len(data)) for _ in range(8)]
    # A size that is smaller than it should be: a second reading must not go beyond the block of the first.
    flips = [(at, 1 << rng.randrange(8)) for at in where] + [(12, 0x20), (13, 0x20), (13, 0x08), (13, 0x02), (16, 0xff), (24, 1), (28, 4), (32, 2), (36, 8)]
    after = bytearray(kept)
    for at, target in slots:
        struct.pack_into("<I", after, at, 0 if target is None else target + 1)
    streams = [tool.encode(b) for b in banks]
    files = {"right": data, "image": bytes(after), "go": banks[0],
             "up": struct.pack(f"<{len(streams[1])}H", *streams[1]), "set": struct.pack(f"<{len(streams[2])}H", *streams[2])}
    run(tmp_path, loader_program(files, "static const u32 flips[][2] = {" + ",".join(f"{{{a},{b}}}" for a, b in flips) + "};\n" + r'''
static void right_one(void) {
    assert(record.data_size == sizeof(image) && !memcmp(record.data, image, sizeof(image)) && record.reserved[0] == NDS_RELOC_IF_COMPACT_MARK);
    assert(allocations == 1u && begun == 1u && ended == 1u && added == 1u && !wrongs);
    assert(!memcmp(vram, go, sizeof(go)) && vram[sizeof(go) / 2u] == 0x5555u);
    assert(sNdsIFCommonEndBakedWords[0] == sizeof(up) / 2u && !memcmp(sNdsIFCommonEndBaked[0], up, sizeof(up)));
    assert(sNdsIFCommonEndBakedWords[1] == sizeof(set) / 2u && !memcmp(sNdsIFCommonEndBaked[1], set, sizeof(set)));
    assert(sNdsIFCommonEndBaked[0] == spare[0] && sNdsIFCommonEndBaked[1] == spare[1]); beside();
    u32 at; assert(ndsRelocIfCompactMap(9004u, 4u, &at) && at == 5004u && !ndsRelocIfCompactMap(6000u, 4u, &at) && !ndsRelocIfCompactMap(4998u, 4u, &at));
}
int main(void) {
    static u8 wrong[sizeof(right)], also[sizeof(right)];
    card(right, sizeof(right), NULL, 0u); assert(load() && opened == 1u && !forgets); right_one();
    for (u32 i = 0u; i < sizeof(flips) / sizeof(flips[0]); i++) {
        memcpy(wrong, right, sizeof(right)); wrong[flips[i][0]] ^= (u8)flips[i][1];
        /* Wrong once: read again, and from the card. */
        card(wrong, sizeof(wrong), right, sizeof(right));
        assert(load() && opened == 2u && forgets == 1u && forgot_at == 1u); right_one();
        /* Wrong twice, the same way or another: the player is told, and nothing is made of it. */
        memcpy(also, right, sizeof(right)); also[flips[(i + 5u) % 40u][0]] ^= 0x10u;
        card(wrong, sizeof(wrong), i & 1u ? wrong : also, sizeof(wrong));
        assert(!load() && opened == 2u && wrongs == 1u && !ended && !added && allocations <= 1u); beside();
    }
    /* Cut off, or not there at all. */
    for (u32 n = 0u; n < sizeof(right); n += 1777u) {
        card(right, n, right, sizeof(right)); assert(load()); right_one(); }
    card(NULL, 0u, NULL, 0u); assert(!load() && wrongs == 1u && !allocations && !begun);
    /* It does not fit the game's tables: told, not drawn wrongly. */
    card(right, sizeof(right), NULL, 0u); end_says = FALSE; (void)load(); assert(wrongs == 1u);
    return 0;
}
'''))


def test_a_pointer_beside_the_image_is_never_written(tmp_path):
    """The build does not make such a file; the game would not follow it either."""
    good, _, slots, spans, _ = small_file(random.Random(5))
    data = bytearray(good)
    at = 40 + 12 * len(spans)
    struct.pack_into("<2H", data, at, 3000, 5)          # a place behind it
    struct.pack_into("<2H", data, at + 4, 9, 3001)      # a target behind it
    struct.pack_into("<I", data, 4, tool.word_sum(tool.words(bytes(data[12:at + 4 * len(slots)]))))
    run(tmp_path, loader_program({"bad": bytes(data)}, r'''
int main(void) { card(bad, sizeof(bad), NULL, 0u); assert(load() && opened == 1u); beside(); return 0; }
'''))


def test_the_test_would_see_a_size_taken_on_trust(tmp_path, monkeypatch):
    """As the loader was at first: the block made by whatever size the first reading gave."""
    check = "        (ndsWordSumValue(sum) != head->tables_sum))\n"
    assert LOADER.count(check) == 1
    monkeypatch.setattr(f"{__name__}.LOADER", LOADER.replace(check, "        FALSE)\n"))
    with pytest.raises(AssertionError):
        test_the_loader_takes_a_right_file_and_reads_a_wrong_one_once_more(tmp_path)


def test_this_game_s_file():
    """With the extracted file at hand: it has the sizes the game was measured with."""
    extracted = ROOT / "decomp/BattleShip-main/BattleShip_o2r/reloc_interface/IFCommonGameStatus"
    if not extracted.is_file():
        pytest.skip("no extracted files here")
    data = tool.build(extracted.read_bytes())
    image, source, spans, slots, go, up, over = struct.unpack_from("<7I", data, 12)
    assert (image, source, spans, slots) == (21056, 152288, 40, 75)
    # Both end messages in the sub screen's spare bytes (ndsIFCommonEndBakeStore).
    assert 2 * (up + over) <= 22528 and 2 * go < image
