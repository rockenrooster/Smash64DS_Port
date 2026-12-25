"""The lower screen's pictures: the converter on a picture of its own, and
src/nds/nds_lower_screen.c, compiled whole, that puts what it wrote on a screen."""
from pathlib import Path
import hashlib
import re
import shutil
import subprocess
import struct
import sys

import numpy as np
import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "scripts"), str(ROOT / "scripts/menus"), str(ROOT / "scripts/p5")]
import generate_lower_screen as lower  # noqa: E402
import p5_stages  # noqa: E402


def sky(bright: int = 255) -> np.ndarray:
    """A sky with a sun, a hill and a few stars, 256x192, in whole numbers."""
    y, x = np.mgrid[0:192, 0:256].astype(np.int64)
    rgb = np.stack([60 + y // 2 + x // 8, 120 + y // 3, 250 - y // 4], -1)
    sun = (x - 90) ** 2 + (y - 80) ** 2
    rgb = np.where((sun < 900)[..., None], [255, 240, 150], rgb)
    rgb = np.where((y > 150 + ((x - 128) ** 2) // 600)[..., None], np.stack([40 + x // 4, 160 - x // 4, np.full_like(x, 50)], -1), rgb)
    rgb[5::23, 7::41] = 255
    return rgb * bright // 255


def decoded(data: bytes) -> tuple[np.ndarray, tuple[int, ...]]:
    magic, tiles, *darks = struct.unpack_from("<4sH3B", data)
    assert magic == b"LOW1" and len(data) == 1888 + 32 * tiles
    colours = np.frombuffer(data, "<u2", 160, 32).reshape(10, 16)
    cells = np.frombuffer(data, "<u2", 768, 352)
    raw = np.frombuffer(data, np.uint8, 32 * tiles, 1888).reshape(tiles, 32)
    points = np.stack([raw & 15, raw >> 4], -1).reshape(tiles, 8, 8)
    out = np.zeros((192, 256), np.int64)
    for i, cell in enumerate(cells):
        tile = points[cell & 1023]
        tile = tile[:, ::-1] if cell & 0x400 else tile
        tile = tile[::-1] if cell & 0x800 else tile
        assert tile.min() > 0 and 6 <= cell >> 12 < 16
        out[i // 32 * 8:i // 32 * 8 + 8, i % 32 * 8:i % 32 * 8 + 8] = colours[(cell >> 12) - 6][tile]
    return np.stack([out & 31, out >> 5 & 31, out >> 10 & 31], -1), tuple(darks)


def test_a_picture_is_shaded_for_what_stands_on_it_and_is_the_same_on_every_pc():
    data = lower.picture_file(sky(), True, "sky", lower.INKS[:1])
    rgb5, darks = decoded(data)
    assert darks[0] <= darks[1] <= darks[2] < 16
    # Behind white letters, a row's and a notice's, and behind the damage digits.
    white = int(lower.light(np.array([250, 250, 250])))
    for end, dark in ((36, darks[0]), (98, darks[1]), (142, darks[2])):
        assert lower.contrast_holds(white, int(lower.light(lower.shown(rgb5[:end], dark)).max()))
    assert int(lower.light(lower.shown(rgb5[146:], darks[0])).max()) < 2700
    # The free middle is lighter than what lies under the text.
    seen = lower.light(lower.shown(rgb5, darks[0]))
    assert seen[80:104].mean() > 1.5 * seen[:30].mean() > 3 * seen[150:].mean()
    # No chance in it, and nothing that another processor would round another way.
    assert hashlib.sha256(data).hexdigest() == PINNED


PINNED = "ac06e32a76f07229d119e006decbb8aaf1ca95a3834aaf3b2ba4fede0ce45c8a"


def test_a_dark_picture_stays_as_it_is_and_a_bright_menu_ends_the_build():
    dark = sky(24)
    rgb5, darks = decoded(lower.picture_file(dark, False, "dark", lower.INKS))
    assert darks == (0, 0, 0)
    assert np.abs(lower.shown(rgb5, 0) - dark).mean() < 4
    shaded, blend = lower.shade(dark)
    assert blend == 0 and np.array_equal(shaded, dark)
    with pytest.raises(SystemExit, match="less than 4.5 : 1"):
        lower.picture_file(sky(), False, "menu", lower.INKS)


def test_letters_fill_their_cells_and_every_sign_has_one():
    for code in range(33, 127):
        letter = chr(code)
        if letter not in lower.DRAWN:
            assert letter.isalnum() or letter in lower.SIGNS, letter
            continue
        cell = lower.edged(lower.drawn(lower.DRAWN[letter]))
        assert cell.shape == (8, 8) and (cell == 15).any() and (cell == 1).any(), letter
    # Three bars and two gaps in nine rows keep them in five.
    bar, side = [3] * 8, [3, 3, 0, 0, 0, 0, 0, 0]
    assert [row[4] > 0 for row, _ in lower.gather([bar, bar, side, side, bar, bar, side, bar, bar], 5)] == [True, False, True, False, True]


STUBS = {
    "nds/arm9/background.h": '#include "nds/arm9/video.h"\n',
    "nds/arm9/console.h": '#include "nds/arm9/video.h"\n',
    "nds/arm9/video.h": r"""
#pragma once
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32;
#define TRUE 1
#define FALSE 0
#define BIT(n_) (1u << (n_))
#define RGB15(r_, g_, b_) ((r_) | (g_) << 5 | (b_) << 10)
#define DISPLAY_BG3_ACTIVE (1u << 11)
#define BG_32x32 0u
#define BG_COLOR_16 0u
#define BG_MAP_BASE(n_) ((n_) << 8)
#define BG_TILE_BASE(n_) ((n_) << 2)
#define BG_PRIORITY(n_) (n_)
#define BLEND_FADE_BLACK (3u << 6)
#define BLEND_SRC_BG3 (1u << 3)
extern u32 REG_DISPCNT_SUB; extern u16 REG_BG3CNT_SUB, REG_BG3HOFS_SUB, REG_BG3VOFS_SUB, REG_BG0HOFS_SUB, REG_BG0VOFS_SUB, REG_BLDCNT_SUB, REG_BLDY_SUB;
extern u16 BG_PALETTE_SUB[256];
extern u8 vram[32768];
typedef struct { u16 *fontBgMap; u16 fontCharOffset, fontCurPal; } PrintConsole;
PrintConsole *consoleSelect(PrintConsole *console);
#define sniprintf snprintf
""",
    "sc/scene.h": r"""
#pragma once
enum { nSCKindTitle, nSCKindModeSelect, nSCKind1PMode, nSCKindVSMode, nSCKindVSOptions, nSCKindVSItemSwitch, nSCKindMessage, nSCKind1PIntro, nSCKindPlayersVS,
       nSCKind1PGamePlayers, nSCKindPlayers1PTraining, nSCKind1PBonus1Players, nSCKind1PBonus2Players, nSCKindMaps, nSCKindVSBattle, nSCKindVSResults, nSCKindVSRecord,
       nSCKindBackupClear, nSCKind1PStageClear, nSCKind1PGame, nSCKind1PBonusStage, nSCKind1PTrainingMode, nSCKindOption, nSCKindData, nSCKindSoundTest, nSCKindOpeningRoom };
enum { nSC1PGameStageChallengerEnd = 17 };
extern struct { u8 spgame_stage; } gSCManagerSceneData;
""",
    "nds/nds_card_errors.h": 'extern u32 gNdsCardOptional;\n#define NDS_CARD_LINE "CARD READ ERROR"\n',
    "nds/nds_load_ahead.h": "void *ndsTaskmanFreeBytes(uint32_t bytes);\n",
    "nds/nds_platform.h": "extern u32 gNdsDebugText;\n",
    "nds/nds_cold.h": "#define NDS_COLD\n",
    "nds/nds_native_wallpaper.h": "const char *ndsSObjBattleBackdropFile(void);\n",
    "nds/nds_reloc_assets.h": r"""
typedef struct { const u8 *data; u32 size, pos; } NdsRelocAssetStream;
s32 ndsRelocAssetStreamOpen(NdsRelocAssetStream *stream, const char *path);
s32 ndsRelocAssetStreamReadNext(NdsRelocAssetStream *stream, void *dst, u32 bytes);
u32 ndsRelocAssetStreamSize(const NdsRelocAssetStream *stream);
void ndsRelocAssetStreamClose(NdsRelocAssetStream *stream);
""",
}

def every_name() -> list[str]:
    """Every picture's: those the makefile stages, and one for each Remix stage."""
    said = dict(re.findall(r"^(NDS_\w+_NAMES) := (.+)$", (ROOT / "mk/toolchain.mk").read_text(encoding="utf-8"), re.M))
    line = said["NDS_LOWER_NAMES"].replace("$(NDS_NATIVE_WALLPAPER_NAMES)", said["NDS_NATIVE_WALLPAPER_NAMES"])
    line = re.sub(r"\$\(foreach (\w+),([^,]+),(\w+)\$\(\1\)\)", lambda m: " ".join(m[3] + word for word in m[2].split()), line)
    line = re.sub(r"\$\(filter-out (\w+),([^()]+)\)", lambda m: " ".join(word for word in m[2].split() if word != m[1]), line)
    assert "$" not in line, line
    return line.split() + [f"p5_{row['c_name']}" for row in p5_stages.load_remix_rows(landed=False)]


PROGRAM = r"""
#include "module.c"
#include <stdlib.h>
u32 REG_DISPCNT_SUB; u16 REG_BG3CNT_SUB, REG_BG3HOFS_SUB, REG_BG3VOFS_SUB, REG_BG0HOFS_SUB, REG_BG0VOFS_SUB, REG_BLDCNT_SUB, REG_BLDY_SUB, BG_PALETTE_SUB[256];
u8 vram[32768] __attribute__((aligned(32))); u32 gNdsCardOptional, gNdsDebugText; __typeof__(gSCManagerSceneData) gSCManagerSceneData;
const u8 default_font_bin[2048] = { [65 * 8] = 0x81 };
static PrintConsole console = { (u16 *)(void *)(vram + 0x7800), 0, 15u << 12 }, *current = &console;
PrintConsole *consoleSelect(PrintConsole *next) { PrintConsole *was = current; current = next; return was; }
static u8 files[2][40000]; static u32 sizes[2], opened, open_now, cut; static const char *backdrop; static char asked[96];
static u8 heap[40000] __attribute__((aligned(32))); static int room;
void *ndsTaskmanFreeBytes(uint32_t bytes) { return (room && bytes <= sizeof(heap)) ? heap : NULL; }
const char *ndsSObjBattleBackdropFile(void) { return backdrop; }
s32 ndsRelocAssetStreamOpen(NdsRelocAssetStream *stream, const char *path) {
    const int which = strcmp(path, "nitro:/lower/letters.bin") == 0 ? 0 : strcmp(path, "nitro:/lower/sky.bin") == 0 ? 1 : -1;
    assert(gNdsCardOptional == 1u); opened++; memset(stream, 0, sizeof(*stream)); snprintf(asked, sizeof(asked), "%s", path);
    if (which < 0) return FALSE;
    stream->data = files[which]; stream->size = sizes[which]; open_now++; return TRUE;
}
s32 ndsRelocAssetStreamReadNext(NdsRelocAssetStream *stream, void *dst, u32 bytes) {
    assert(((uintptr_t)dst & 31u) == 0u && (bytes & 31u) == 0u && stream->pos + bytes <= stream->size);
    /* Nobody sees half a picture. */
    assert((REG_DISPCNT_SUB & DISPLAY_BG3_ACTIVE) == 0u);
    if (cut && stream->pos + bytes >= cut) return FALSE;
    memcpy(dst, stream->data + stream->pos, bytes); stream->pos += bytes; return TRUE;
}
u32 ndsRelocAssetStreamSize(const NdsRelocAssetStream *stream) { return stream->size; }
void ndsRelocAssetStreamClose(NdsRelocAssetStream *stream) { if (stream->data) open_now--; }
static void get(int which, const char *path) { FILE *f = fopen(path, "rb"); assert(f); sizes[which] = (u32)fread(files[which], 1, 40000, f); fclose(f); }
static int shown(void) { return (REG_DISPCNT_SUB & DISPLAY_BG3_ACTIVE) != 0u; }
int main(int argc, char **argv) {
    u16 *text = console.fontBgMap; const u8 *f = files[1]; u32 i; FILE *out;
    assert(argc > 4); get(0, argv[1]); get(1, argv[2]);
    /* Without the letters' file all is as it was. */
    { u32 n = sizes[0]; sizes[0] -= 32u; text[5] = 'A' | 15u << 12; ndsLowerScreenInit(); assert(console.fontCharOffset == 0u && text[5] == ('A' | 15u << 12)); sizes[0] = n; }
    ndsLowerScreenEnterScene(nSCKindTitle); assert(!shown() && opened == 1u);
    ndsLowerScreenPlain(); assert(BG_PALETTE_SUB[255] == 0u);
    text[6] = 200u; ndsLowerScreenInit();
    assert(console.fontCharOffset + 'A' == 768u + 33u && console.fontCurPal == 0u && text[5] == 768u + 33u && text[6] == 768u && text[1023] == 768u);
    assert(memcmp(BG_PALETTE_SUB, files[0], 192) == 0 && memcmp(vram + 24576, files[0] + 192, 3072) == 0);
    assert(REG_BG0HOFS_SUB == 508u && REG_BG0VOFS_SUB == 510u && !shown());
    /* A match's: by the sector and at one go, the same. */
    for (room = 0; room < 2; room++) {
        backdrop = "native_wallpaper_sky.bin"; memset(vram, 0xee, 24576); memset(vram + 0x7000, 0xee, 2048);
        ndsLowerScreenShowStage(); assert(shown() && opened == 3u + 2u * room);
        assert(memcmp(vram, f + 1888, sizes[1] - 1888u) == 0 && memcmp(vram + 0x7000, f + 352, 1536) == 0);
        assert(memcmp(BG_PALETTE_SUB + 96, f + 32, 320) == 0 && memcmp(BG_PALETTE_SUB, files[0], 192) == 0);
        assert(REG_BLDCNT_SUB == 0xc8u && REG_BG3CNT_SUB == 0x0e03u && REG_BLDY_SUB == f[6]);
        ndsLowerScreenShowStage(); assert(shown() && opened == 3u + 2u * room);
        if (room == 0) { ndsLowerScreenEnterScene(nSCKindOpeningRoom); assert(!shown()); backdrop = NULL; opened++; }
    }
    /* What stands stays behind it, a notice darkens it, and who has none leaves the other's. */
    ndsLowerScreenEnterScene(nSCKind1PStageClear); assert(shown());
    i = opened; backdrop = NULL; ndsLowerScreenShowStage(); assert(shown() && opened == i);     /* a stage that has none */
    ndsLowerScreenNotice(NDS_LOWER_NOTICE_NET, 7u); assert(REG_BLDY_SUB == f[8] && shown());
    /* A card's error has the screen as it was before there was a picture: black, the
     * text at its old place, the letters the program brings along. */
    ndsLowerScreenNotice(NDS_LOWER_NOTICE_CARD, 1u); assert(!shown() && REG_BG0HOFS_SUB == 0u && REG_BG0VOFS_SUB == 0u);
    assert(ndsLowerScreenCardLetter(1u, 7u) == 865u && ndsLowerScreenCardLetter(15u, 7u) == 7u);
    assert(*(u32 *)(void *)(vram + 865 * 32) == 0xf000000fu && *(u32 *)(void *)(vram + 864 * 32) == 0u);
    ndsLowerScreenNotice(NDS_LOWER_NOTICE_CARD, 0u); assert(shown() && REG_BG0HOFS_SUB == 508u && REG_BLDY_SUB == f[8]);
    ndsLowerScreenNotice(NDS_LOWER_NOTICE_NET, 0u); assert(shown() && REG_BLDY_SUB == f[6]);
    out = fopen(argv[3], "wb"); fwrite(vram, 1, 32768, out); fwrite(BG_PALETTE_SUB, 1, 512, out); fclose(out);
    /* A file that is not there is asked for once; one that breaks off or is another shows nothing. */
    backdrop = "native_wallpaper_nowhere.bin"; i = opened; ndsLowerScreenShowStage(); ndsLowerScreenShowStage(); assert(!shown() && opened == i + 1u);
    for (i = 0; i < 4; i++) {
        backdrop = "native_wallpaper_sky.bin"; cut = (i == 0) ? 2000u : 0u; if (i == 1) files[1][0] ^= 1u; if (i == 2) files[1][4]++; if (i == 3) sizes[1] -= 32u;
        room = i & 1; ndsLowerScreenEnterScene(nSCKindOpeningRoom); ndsLowerScreenShowStage(); assert(!shown() && open_now == 0u && gNdsCardOptional == 0u);
        if (i == 1) files[1][0] ^= 1u; if (i == 2) files[1][4]--; if (i == 3) sizes[1] += 32u;
    }
    cut = 0u; ndsLowerScreenEnterScene(nSCKindOpeningRoom); ndsLowerScreenShowStage(); assert(shown());
    /* A report: black, the console's letters at their old place, and a new picture after it. */
    ndsLowerScreenPlain(); assert(!shown() && REG_BG0HOFS_SUB == 0u && REG_BG0VOFS_SUB == 0u && BG_PALETTE_SUB[0] == 0u && BG_PALETTE_SUB[255] == 0x7fffu);
    assert(*(u32 *)(void *)(vram + 65 * 32) == 0xf000000fu && *(u32 *)(void *)(vram + 65 * 32 + 4) == 0u);
    ndsLowerScreenShowStage(); assert(shown() && REG_BG0HOFS_SUB == 508u && memcmp(vram, f + 1888, sizes[1] - 1888u) == 0);
    /* Under the debug text it is darker, at once, and as before when that goes. */
    assert(REG_BLDY_SUB == f[6]); gNdsDebugText = 1u; ndsLowerScreenDebugText(); assert(shown() && REG_BLDY_SUB == f[7]);
    gNdsDebugText = 0u; ndsLowerScreenDebugText(); assert(shown() && REG_BLDY_SUB == f[6]);
    /* The room's rows in another colour, their letters as they were. */
    text[16 * 32 + 2] = 768u + 48u; ndsLowerScreenInk(16u, 2u, 2u, 5u); assert(text[16 * 32 + 2] == ((768u + 48u) | 5u << 12) && text[16 * 32 + 4] >> 12 == 0u);
    /* Each picture there is by its whole name, and once. */
    for (i = 4; i < (u32)argc; i++) {
        const u32 before = opened; char file[96], path[96];
        snprintf(file, sizeof(file), "native_wallpaper_%s.bin", argv[i]); snprintf(path, sizeof(path), "nitro:/lower/%s.bin", argv[i]);
        backdrop = file; ndsLowerScreenShowStage(); ndsLowerScreenShowStage();
        if (strcmp(asked, path) != 0 || opened != before + 1u) { fprintf(stderr, "%s: asked for %s, %u times\n", argv[i], asked, opened - before); return 1; }
    }
    puts("ok"); return 0;
}
"""


def test_the_module_puts_a_picture_on_the_screen_and_takes_it_off(tmp_path):
    cc = shutil.which("gcc") or shutil.which("C:/msys64/ucrt64/bin/gcc.exe")
    if cc is None:
        pytest.skip("no host compiler")
    for name, text in STUBS.items():
        (tmp_path / name).parent.mkdir(parents=True, exist_ok=True)
        (tmp_path / name).write_text(text)
    module = (ROOT / "src/nds/nds_lower_screen.c").read_text(encoding="utf-8")
    place = "#define NDS_LOWER_VRAM ((uintptr_t)0x06200000u)"
    assert module.count(place) == 1
    (tmp_path / "module.c").write_text(module.replace(place, "#define NDS_LOWER_VRAM ((uintptr_t)vram)"), encoding="utf-8")
    (tmp_path / "test.c").write_text(PROGRAM)
    data = lower.picture_file(sky(), True, "sky", lower.INKS[:1])
    (tmp_path / "sky.bin").write_bytes(data)
    (tmp_path / "letters.bin").write_bytes(bytes(range(256)) * 12 + bytes(192))
    program = tmp_path / "test.exe"
    built = subprocess.run([cc, "-std=gnu11", "-O1", "-Wall", "-Werror", "-Wno-unused-function", "-Wno-misleading-indentation", "-DNDS_LOWER_PICTURE=1", "-DNDS_PLAYTEST_LINES=0",
                            f"-I{tmp_path}", f"-I{ROOT / 'include'}", str(tmp_path / "test.c"), "-o", str(program)], capture_output=True, text=True)
    assert built.returncode == 0, built.stderr
    names = every_name()
    assert {"training_yellow", "results3", "p5_hyruletemple"} < set(names)
    run = subprocess.run([str(program), str(tmp_path / "letters.bin"), str(tmp_path / "sky.bin"), str(tmp_path / "screen.bin"), *names], capture_output=True, text=True)
    assert run.returncode == 0 and run.stdout.strip() == "ok", run.stderr[-600:]
    # What the memory holds is the picture, by the map and the palettes as they lie there.
    screen = (tmp_path / "screen.bin").read_bytes()
    tiles = struct.unpack_from("<H", data, 4)[0]
    again = data[:32] + screen[32768 + 192:32768 + 512] + screen[0x7000:0x7000 + 1536] + screen[:32 * tiles]
    assert again == data
