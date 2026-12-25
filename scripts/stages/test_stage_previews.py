"""The stage select's baked previews: the file is read back by the runtime's own
declarations and camera (src/nds/nds_stage_preview.c, compiled here), and every
corner of it lands on the pixel the source's stage puts it on. The card reader
behind it (src/nds/nds_card_read.c) runs against a slow card."""
import math
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

import pytest

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / 'scripts/menus'))
import compile_nds_stage_gx as gx
import generate_stage_previews as bake
import stage_preview_material as material
from source_test_helpers import braced, function

RUNTIME = (REPO / 'src/nds/nds_stage_preview.c').read_text(encoding='utf-8')
BOB = 40.0  # mnMapsPreviewCameraThreadUpdate (mnmaps.c:1319)
VISIT = 3   # a stage is seen at the height of the one the screen opened with: here this many rows on
# Banks A and B while a picture is on the screen: the next one is drawn from line 214 on, by an emulator all at once, and a
# bank that is away then is a frame without textures. Needs CHECK and the integer types.
TEXTURE_MEMORY = '''
static u8 vram[2u * 128u * 1024u];
static u32 vcount, banks_away, on_screen;
#define REG_VCOUNT vcount
#define VRAM_A vram
enum { VRAM_A_TEXTURE, VRAM_A_LCD, VRAM_B_TEXTURE = 0, VRAM_B_LCD };
static void vramSetBankA(int lcd) { banks_away = (banks_away & ~1u) | (lcd ? 1u : 0u); }
static void vramSetBankB(int lcd) { banks_away = (banks_away & ~2u) | (lcd ? 2u : 0u); }
static void dmaCopyWords(int channel, const void *from, void *to, u32 bytes)
{
    CHECK((channel == 3) && (banks_away == 3u) && (bytes != 0u) && !((bytes | (uintptr_t)to) & 3u));
    CHECK(((u8 *)to >= vram) && (((u8 *)to + bytes) <= (vram + sizeof(vram))));
    CHECK(!on_screen || (vcount >= 192u));
    memmove(to, from, bytes);
    vcount += (bytes + 1599u) / 1600u;
    CHECK(!on_screen || (vcount <= 214u));
}
''' + re.search(r'^#define NDS_TEXTURE_PLACE_FIRST_LINE.*?^}\n', (REPO / 'include/nds/nds_texture_place.h').read_text(encoding='utf-8'),
                re.S | re.M)[0]


@pytest.fixture(scope='module')
def baked():
    """(the source's nine stages, the file baked of them)."""
    previews = bake.previews(REPO, None, None)
    return previews, bake.bake(previews)


def compiled(folder, name, text):
    compiler = next((shutil.which(c) for c in ('clang', 'gcc', 'cc') if shutil.which(c)), None)
    assert compiler, 'Host C compiler required (clang/gcc/cc)'
    source, program = folder / f'{name}.c', folder / f'{name}.exe'
    source.write_text(text, encoding='utf-8')
    built = subprocess.run([compiler, '-std=c11', '-Wall', '-Wextra', '-I', str(folder), '-I', str(REPO / 'include'),
                            str(source), '-o', str(program), '-lm'], capture_output=True, text=True)
    assert built.returncode == 0, built.stderr[-2400:]
    return program


CAMERA = '''
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <nds/nds_hwmath_unit.h>
#define ARM9
#include <nds/nds_gx_stream.h>
typedef uint32_t u32; typedef int32_t s32; typedef int16_t s16; typedef int64_t s64; typedef uint64_t u64;
#define GL_PROJECTION 0
#define GL_POSITION 1
/* Recorded, as a queued frame's words are. */
static u32 sent[64];
NDSGxStream gNdsGxs = { sent, 4u, sent + 64 };
void ndsGxsSpill(void) {}
void ndsGxsWords(uint32_t command, const uint32_t *words, uint32_t count)
{
    ndsGxsPut(command);
    while (count-- != 0u) ndsGxsPut(*words++);
}
/* libnds's: a circle is 32768, one is 4096. */
static s16 sinLerp(s16 angle) { return (s16)lrint(sin((uint16_t)angle * (3.14159265358979323846 / 16384.0)) * 4096.0); }
'''


@pytest.fixture(scope='module')
def camera(tmp_path_factory, baked):
    """(row, bob tic) -> the words ndsStagePreviewSendCamera sends."""
    folder = tmp_path_factory.mktemp('camera')
    defines = ''.join(re.findall(r'^#define NDS_STAGE_PREVIEW_\w+ .*\n', RUNTIME, re.M))
    program = compiled(folder, 'camera', CAMERA + defines + f'#define VISIT {VISIT}\n' + '\n'.join((
        braced(RUNTIME, r'typedef struct NDSStagePreviewHeader', True), braced(RUNTIME, r'typedef struct NDSStagePreviewRow', True),
        'static struct { union { NDSStagePreviewHeader header; } head; s32 drop; u32 bob; } sView;',
        *(function(RUNTIME, f'ndsStagePreview{name}') for name in ('Axis', 'Place', 'Turn', 'SendCamera')), '''
int main(int argc, char **argv)
{
    static union { unsigned char bytes[NDS_STAGE_PREVIEW_HEAD_BYTES]; NDSStagePreviewHeader header; } head;
    FILE *f = fopen(argv[1], "rb");
    u32 row, i;

    if ((argc < 2) || (f == NULL) || (fread(head.bytes, 1, sizeof(head.bytes), f) != sizeof(head.bytes))) return 1;
    if ((head.header.magic != NDS_STAGE_PREVIEW_MAGIC) || (head.header.version != NDS_STAGE_PREVIEW_VERSION) ||
        (head.header.rows > NDS_STAGE_PREVIEW_ROWS)) return 2;
    memcpy(&sView.head.header, &head.header, sizeof(head.header));
    for (row = 0; row < head.header.rows; row++)
    {
        const NDSStagePreviewRow *rows = (const void *)(&head.header + 1);

        sView.drop = rows[(row + VISIT) % head.header.rows].drop;
        for (sView.bob = 0; sView.bob < NDS_STAGE_PREVIEW_BOB_TICS; sView.bob++)
        {
            gNdsGxs.at = sent;
            ndsStagePreviewSendCamera(&rows[row]);
            for (i = 0; &sent[i] != gNdsGxs.at; i++) printf("%u ", (unsigned)sent[i]);
            printf("\\n");
        }
    }
    return 0;
}
''')))
    (folder / 'previews.bin').write_bytes(baked[1])
    ran = subprocess.run([str(program), str(folder / 'previews.bin')], capture_output=True, text=True)
    assert ran.returncode == 0
    lines = [[int(w) for w in line.split()] for line in ran.stdout.splitlines()]
    tics = len(lines) // len(baked[0])
    return lambda row, tic: lines[row * tics + tic]


def rows_of(data):
    head = bake.HEADER.unpack_from(data)
    return head, [bake.ROW.unpack_from(data, bake.HEADER.size + i * bake.ROW.size) for i in range(head[2])]


def signed(word, bits):
    word &= (1 << bits) - 1
    return word - (1 << bits) if word >> (bits - 1) else word


def corners(words):
    """The polygon format, texture words, colour, coordinate and position of every corner of a list."""
    state, at, out = {}, None, []
    for op, _, args in gx.commands(words):
        if op in (0x29, 0x2A, 0x2B, 0x20, 0x22):
            state[op] = args[0]
            continue
        if op == 0x40:
            assert args[0] == 0 and len(out) % 3 == 0
        if op in (0x00, 0x40):
            continue
        if op == 0x23:
            at = [signed(args[0], 16), signed(args[0] >> 16, 16), signed(args[1], 16)]
        elif op == 0x24:
            at = [signed(args[0] >> s, 10) * 64 for s in (0, 10, 20)]
        elif op in (0x25, 0x26, 0x27):
            pair = {0x25: (0, 1), 0x26: (0, 2), 0x27: (1, 2)}[op]
            for axis, shift in zip(pair, (0, 16)):
                at[axis] = signed(args[0] >> shift, 16)
        elif op == 0x28:
            at = [a + signed(args[0] >> s, 10) for a, s in zip(at, (0, 10, 20))]
        else:
            raise AssertionError(f'command {op:#x}')
        out.append((dict(state), tuple(at)))
    return out


def test_layout(baked):
    """The runtime's structs, bounds and the grid it is given."""
    previews, data = baked
    for name, struct_ in (('Header', bake.HEADER), ('Row', bake.ROW)):
        size = re.search(rf'_Static_assert\(sizeof\(NDSStagePreview{name}\) == (\d+)', RUNTIME)
        assert int(size[1]) == struct_.size
    value = {k: int(v, 0) for k, v in re.findall(r'^#define NDS_STAGE_PREVIEW_(\w+) (0x[0-9a-f]+|\d+)u?\b', RUNTIME, re.M)}
    assert (value['MAGIC'], value['VERSION'], value['HEAD_BYTES'], value['ROWS']) == (
        bake.MAGIC, bake.VERSION, bake.HEAD_MAX, bake.ROWS_MAX)
    head, rows = rows_of(data)
    assert head[2] == len(previews) == len({r[0] for r in rows})
    assert len(data) >= bake.HEAD_MAX  # the runtime's first read
    at, place, words = None, 0, 0
    for row in rows:
        _, offset, texture_bytes, texture_place, count = row[:5]
        assert offset % 32 == 0 and texture_bytes % 32 == 0 and (at is None or offset == at)
        bank = texture_place // bake.BANK_BYTES
        assert bank == (texture_place + texture_bytes - 1) // bake.BANK_BYTES
        assert texture_place == place or (texture_place > place and texture_place == bank * bake.BANK_BYTES)
        size = texture_bytes + count * 4
        at, place = offset + (size + 31 & ~31), texture_place + texture_bytes
        words += at - offset - texture_bytes
    assert at == len(data) and place <= bake.VRAM_BYTES and words == head[8]


HOLD = '''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
typedef uint8_t u8; typedef volatile uint8_t vu8; typedef uint32_t u32;
#define TRUE 1
#define FALSE 0
/* libnds's allocator, empty: the previews place their textures themselves. */
typedef struct s_SingleBlock { u32 indexOut; u8 *AddrSet; struct s_SingleBlock *node[4]; u32 blockSize; } s_SingleBlock;
typedef struct s_vramBlock { s_SingleBlock *firstBlock; } s_vramBlock;
static s_vramBlock empty;
static struct { s_vramBlock *vramBlocks[2]; } gl = { { &empty, &empty } }, *glGlob = &gl;
static vu8 vramcnt[2] = { 0x83, 0x8B };     /* A and B, texture slots 0 and 1 */
'''


def test_the_held_frame_keeps_its_textures(baked, tmp_path):
    """The picture of the last frame, held while the next scene loads, is taken
    into a bank the shown stage reads nothing from: the runtime's own choice."""
    platform = (REPO / 'src/nds/nds_platform.c').read_text(encoding='utf-8')
    told = re.search(r'ndsPlatformSetForeignTextureBanks\((1u << .*)\);', function(RUNTIME, 'ndsStagePreviewDraw'))
    choice = '\n'.join(function(platform, f'ndsPlatform{name}') for name in (
        'SetForeignTextureBanks', 'TextureBankInUse', 'TransitionSnapshotFreeBank'))
    program = compiled(tmp_path, 'hold', HOLD + 'static u32 sNdsForeignTextureBanks;\n' +
                       choice.replace('(const vu8 *)0x04000240u', 'vramcnt') + f'''
int main(int argc, char **argv)
{{
    int i;

    for (i = 1; i < argc; i++)
    {{
        const struct {{ u32 texture_place; }} row = {{ (u32)atoi(argv[i]) }}, *const r = &row;

        ndsPlatformSetForeignTextureBanks({told[1]});
        printf("%u ", (unsigned)ndsPlatformTransitionSnapshotFreeBank());
    }}
    ndsPlatformSetForeignTextureBanks(0u);      /* no stage shown */
    printf("%u", (unsigned)ndsPlatformTransitionSnapshotFreeBank());
    return 0;
}}
''')
    _, rows = rows_of(baked[1])
    ran = subprocess.run([str(program), *(str(r[3]) for r in rows)], capture_output=True, text=True)
    *taken, idle = map(int, ran.stdout.split())
    assert idle == 1 and len(taken) == len(rows)
    read = [{r[3] // bake.BANK_BYTES, (r[3] + r[2] - 1) // bake.BANK_BYTES} for r in rows]
    assert {0} in read and {1} in read  # both cases are there
    assert all(bank in (0, 1) and bank not in banks for bank, banks in zip(taken, read)), (taken, read)


def test_textures_go_in_behind_the_retrace(baked, tmp_path):
    """From whatever line a part of a stage's textures is put in place: whole in
    the end, and no bank away while a picture is drawn."""
    program = compiled(tmp_path, 'place', '''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint32_t u32; typedef int32_t s32;
#define TRUE 1
#define FALSE 0
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\\n", __LINE__, #x); exit(1); } } while (0)
''' + TEXTURE_MEMORY + braced(RUNTIME, r'typedef struct NDSStagePreviewRow', True) + '''
static struct { const NDSStagePreviewRow *rows; u8 *staging; u32 staged, staged_placed, placed[1]; u32 drawn; } sView;
''' + function(RUNTIME, 'ndsStagePreviewPlaceTextures') + '''
int main(void)
{
    static u8 staging[16384];
    static NDSStagePreviewRow row = { .texture_place = 98304u };
    u32 line, bytes, n;

    for (n = 0u; n < sizeof(staging); n++) staging[n] = (u8)((n >> 7) ^ n ^ 1u);
    sView.rows = &row; sView.staging = staging;
    for (bytes = 32u; bytes <= sizeof(staging); bytes += 1168u)
    {
        for (line = 0u; line < 263u; line++)
        {
            const u32 in_time = (line >= 192u) && (line < 213u);

            memset(vram, 0, sizeof(vram));
            sView.staged = bytes; sView.staged_placed = sView.placed[0] = 0u;
            on_screen = sView.drawn = TRUE;
            for (n = 1u, vcount = line; !ndsStagePreviewPlaceTextures(0u) && (n < 20u); n++) vcount = line;
            CHECK(in_time ? (n <= (1u + (bytes / ((213u - line) * 1024u)))) : (sView.placed[0] == 0u));
            /* Behind the screen's entry nothing is drawn yet. */
            on_screen = sView.drawn = FALSE;
            CHECK(in_time || ndsStagePreviewPlaceTextures(0u));
            CHECK((sView.placed[0] == bytes) && (banks_away == 0u));
            CHECK(memcmp(vram + row.texture_place, staging, bytes) == 0 && (vram[row.texture_place + bytes] == 0u));
        }
    }
    return 0;
}
''')
    ran = subprocess.run([str(program)], capture_output=True, text=True)
    assert ran.returncode == 0, ran.stdout[-2000:]


def test_materials_stay_in_their_places(baked):
    """Every texture lies whole in its stage's bytes, every palette is in the file."""
    _, data = baked
    head, rows = rows_of(data)
    for row in rows:
        _, offset, texture_bytes, place, count = row[:5]
        words = struct.unpack_from(f'<{count}I', data, offset + texture_bytes)
        for state, _ in corners(words):
            image = state[0x2A]
            assert not image >> 30  # the engine's texture matrix is anyone's
            fmt = image >> 26 & 7
            if fmt == 0:
                continue
            assert fmt in (bake.FMT_A5I3, bake.FMT_DIRECT)
            size = (8 << (image >> 20 & 7)) * (8 << (image >> 23 & 7)) * (2 if fmt == bake.FMT_DIRECT else 1)
            at = (image & 0xFFFF) * 8
            assert place <= at and at + size <= place + texture_bytes
            assert fmt == bake.FMT_DIRECT or state[0x2B] * 16 + 16 <= head[3]


def test_every_corner_is_on_its_pixel(baked, camera):
    """The words of the runtime's camera take the list's corners where the
    source's camera sees the stage's, at rest and at the ends of its bob."""
    previews, data = baked
    _, rows = rows_of(data)
    worst = 0.0
    for index, (preview, row) in enumerate(zip(previews, rows)):
        words = struct.unpack_from(f'<{row[4]}I', data, row[1] + row[2])
        listed = corners(words)
        source = [c for run in preview.runs for c in run[3]]
        assert len(listed) == len(source)
        for tic in (0, 45, 135):
            sent = camera(index, tic)
            assert sent[:9] == [0x60, 0xBFFF0000, 0x10, 0, 0x15, 0, 0x10, 1, 0x16] and len(sent) == 25
            matrix = [signed(w, 32) / 4096 for w in sent[9:]]
            eye = preview.camera.eye
            (x, _), (_, y) = (bake.TARGETS[p.gkind if p.gkind < len(bake.TARGETS) else 0]
                              for p in (preview, previews[(index + VISIT) % len(previews)]))
            bob = BOB * math.sin(math.radians(2 * tic))
            seen = Bobbing(eye, (x, y + eye[1] - bake.EYE[1] + bob, 0.0))
            for (_, at), (point, _, _) in zip(listed, source):
                x, y, _, w = (sum(at[r] / 4096 * matrix[r * 4 + c] for r in range(3)) + matrix[12 + c] for c in range(4))
                wanted = seen.pixel(point)
                if wanted is None:
                    continue
                got = x / w * 128, y / w * 96
                worst = max(worst, *(abs(a - b) for a, b in zip(got, wanted)))
    assert worst < 0.05, worst


class Bobbing:
    """syMatrixLookAt and the perspective in floats."""

    def __init__(self, eye, target):
        back = [e - t for e, t in zip(eye, target)]
        back = [c / math.hypot(*back) for c in back]
        right = [back[2], 0.0, -back[0]]
        right = [c / math.hypot(*right) for c in right]
        up = [back[1] * right[2] - back[2] * right[1], back[2] * right[0] - back[0] * right[2],
              back[0] * right[1] - back[1] * right[0]]
        self.eye, self.axes = eye, (right, up, back)

    def pixel(self, point):
        rel = [p - e for p, e in zip(point, self.eye)]
        x, y, z = (sum(a * r for a, r in zip(axis, rel)) for axis in self.axes)
        if z > -100.0:
            return None
        return x * bake.PROJECTION[0] / 4096 / -z * 128, y * bake.PROJECTION[1] / 4096 / -z * 96


def test_shrink_averages():
    """A block's colour is its opaque texels', and it is there when half are."""
    red, blue = 0x8000 | 31, 0x8000 | 31 << 10
    image = material.Image(16, 16, tuple(red if x % 2 else blue for y in range(16) for x in range(16)), ())
    small = bake.shrink(image, 1, 0)
    assert (small.width, small.height) == (8, 16) and set(small.texels) == {0x8000 | 16 | 16 << 10}
    holes = material.Image(16, 8, tuple(0 if x % 4 else red for y in range(8) for x in range(16)), ())
    assert set(bake.shrink(holes, 1, 0).texels) == {red, 0} and set(bake.shrink(holes, 2, 0).texels) == {0}
    # Below the DS's smallest edge a texel is repeated.
    flat = bake.shrink(material.Image(8, 8, (red,) * 64, ()), 3, 3)
    assert (flat.width, flat.height, set(flat.texels)) == (8, 8, {red})


def test_file_is_refused_past_the_runtime_bounds(baked):
    previews, _ = baked
    with pytest.raises(material.PreviewError):
        bake.bake((previews * 2)[:bake.ROWS_MAX + 1])


READER_STUBS = {
    'nds/arm9/cache.h': '''#pragma once
#include <stdint.h>
static uint32_t flushed;
static inline void DC_FlushRange(const void *base, uint32_t size) { (void)base; flushed += size; }
''',
    'filesystem.h': '''#pragma once
#include <stdint.h>
typedef struct NitroRom { uint32_t base; } NitroRom;
static inline uint32_t nitroromGetFileOffset(NitroRom *rom, uint16_t id) { return rom->base + id * 65536u; }
''',
}
READER = '''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
''' + '''
#include "SOURCE"

#define CARD (4u * 65536u)
static unsigned char card[CARD];
/* The card's queue: what was asked for first is served first. */
static struct { NdsAudioStorageRequest *line; uint32_t offset; void *to; uint32_t bytes; int polls; } flights[2];
static int service = 1, broken, lost, reads, sync_reads, most, ordinary;

int ndsAudioStorageReadAsync(NdsAudioStorageRequest *request, uint32_t offset, void *destination, uint32_t bytes)
{
    const int n = (flights[0].line != NULL) + (flights[1].line != NULL);

    /* Two requests in flight, each with a line of its own, whole lines, no more
     * than the service takes, inside the card. */
    ordinary++;
    if (!service) return 0;
    if ((n == 2) || (flights[0].line == request) || (bytes & 31u) || !bytes || (bytes > NDS_AUDIO_STORAGE_MAX_READ)) exit(10);
    if ((offset + bytes) > CARD) return 0;
    flights[n].line = request; flights[n].offset = offset; flights[n].to = destination; flights[n].bytes = bytes; flights[n].polls = 3;
    most = (n + 1 > most) ? n + 1 : most;
    reads++;
    return 1;
}

/* The channel that goes first. */
int ndsAudioStorageReadLanding(NdsAudioStorageRequest *request, uint32_t offset, void *destination, uint32_t bytes)
{
    ordinary--;
    return ndsAudioStorageReadAsync(request, offset, destination, bytes);
}

int ndsAudioStorageReadAsyncPoll(NdsAudioStorageRequest *request)
{
    if (flights[0].line != request) exit(11);
    if (--flights[0].polls) return 0;
    if (!broken) memcpy(flights[0].to, card + flights[0].offset, flights[0].bytes);
    flights[0] = flights[1];
    flights[1].line = NULL;
    return broken ? -1 : 1;
}

/* For whoever stands still for it; one that the ARM7 never got comes to an end, too. */
int ndsAudioStorageReadAsyncWait(NdsAudioStorageRequest *request)
{
    int result;

    if (lost)
    {
        if (flights[0].line != request) exit(12);
        flights[0] = flights[1];
        flights[1].line = NULL;
        return -1;
    }
    while ((result = ndsAudioStorageReadAsyncPoll(request)) == 0) { }
    return result;
}

s32 ndsRelocAssetStreamRead(NdsRelocAssetStream *stream, u32 offset, void *dst, u32 bytes)
{
    if ((offset + bytes) > stream->size) return 0;
    memcpy(dst, card + 65536u * (stream->nitro_id + 1u) + offset, bytes);
    sync_reads++;
    return 1;
}

static int settle(NdsCardRead *read)
{
    int n, landed = 0;

    for (n = 0; (n < 1000) && !landed; n++) landed = ndsCardReadPoll(read);
    return landed;
}

int main(void)
{
    static unsigned char to[65536 + 64];
    static NitroRom rom = { 65536u };
    static NdsCardRead read;
    NdsRelocAssetStream file = { NULL, &rom, 1u, 60001u, 0u };
    u32 i;

    for (i = 0; i < CARD; i++) card[i] = (unsigned char)((i * 7u) ^ (i >> 8));
    /* A span of three parts, whole lines. */
    ndsCardReadStart(&read, &file, 4096u, to, 40000u, 0u);
    if ((settle(&read) != 1) || memcmp(to, card + 131072u + 4096u, 40000u) || (reads != 3) || (most != 2) || sync_reads || (ordinary != 3)) return 1;
    /* An urgent one: the same bytes, by the channel that goes first. */
    memset(to, 0, sizeof(to)); ordinary = 0;
    ndsCardReadStart(&read, &file, 4096u, to, 10656u, 1u);
    if ((settle(&read) != 1) || memcmp(to, card + 131072u + 4096u, 10656u) || (ordinary != 0)) return 7;
    /* A line past the span at most. */
    memset(to, 0xEE, sizeof(to));
    ndsCardReadStart(&read, &file, 32u, to, 33u, 0u);
    if ((settle(&read) != 1) || memcmp(to, card + 131072u + 32u, 33u) || (to[64] != 0xEE)) return 2;
    /* Given up in flight: both parts land first, and no third is asked for. */
    reads = 0;
    ndsCardReadStart(&read, &file, 0u, to, 40000u, 0u);
    (void)ndsCardReadPoll(&read);
    ndsCardReadStop(&read);
    if (flights[0].line || (reads != 2) || (ndsCardReadPoll(&read) != 1)) return 3;
    /* ... or one never does: given up all the same. */
    lost = 1;
    ndsCardReadStart(&read, &file, 0u, to, 40000u, 0u);
    (void)ndsCardReadPoll(&read);
    ndsCardReadStop(&read);
    lost = 0;
    if (flights[0].line || (ndsCardReadPoll(&read) != 1)) return 8;
    /* No service: the bytes that are there, by the plain read. */
    service = 0;
    memset(to, 0xEE, sizeof(to));
    ndsCardReadStart(&read, &file, 60000u - 32u, to, 33u, 0u);
    if ((settle(&read) != 1) || !sync_reads || (flushed != 64u) || memcmp(to, card + 131072u + 59968u, 33u) || (to[33] != 0xEE)) return 4;
    ndsCardReadStart(&read, &file, 70000u, to, 32u, 0u);
    if (settle(&read) != -1) return 5;
    /* A card that fails says so once, nothing is left in flight, and it stays quiet. */
    service = 1; broken = 1;
    ndsCardReadStart(&read, &file, 0u, to, 40000u, 0u);
    if ((settle(&read) != -1) || flights[0].line) return 6;
    ndsCardReadStop(&read);
    return flights[0].line != NULL;
}
'''


def test_card_reader(tmp_path):
    for name, text in READER_STUBS.items():
        (tmp_path / name).parent.mkdir(parents=True, exist_ok=True)
        (tmp_path / name).write_text(text)
    program = compiled(tmp_path, 'reader', READER.replace('SOURCE', (REPO / 'src/nds/nds_card_read.c').as_posix()))
    assert subprocess.run([str(program)]).returncode == 0


if __name__ == '__main__':
    raise SystemExit(pytest.main([__file__, '-q']))
