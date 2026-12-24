"""A card that refuses its bytes: nds_card_errors.c as it is, under the reader of
nds_audio_storage.c as it is, against a card that needs a tenth of a second to
say no."""
from pathlib import Path
import re

from test_audio_storage import ROOT, function, run_c, storage_constants

UNIT = (ROOT / "src/nds/nds_card_errors.c").read_text(encoding="utf-8")
STORAGE = (ROOT / "src/nds/nds_audio_storage.c").read_text(encoding="utf-8")

HARNESS = r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <nds/nds_audio_storage.h>
#include <nds/nds_card_errors.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32;
#define NDS_COLD
#define SECOND 523656u
#define ticksFromUsec(us) ((u32)((uint64_t)(us) * SECOND / 1000000u))
static u32 now = 1000u;
static u32 tickGetCount(void) { return now; }
/* The lower screen's text: a 32 x 24 map, the font from ' ' on at tile 0. */
typedef struct { u16 asciiOffset; } ConsoleFont;
typedef struct {
    ConsoleFont font; u16 *fontBgMap; u16 fontCharOffset, fontCurPal; bool consoleInitialised;
} PrintConsole;
static u16 map[24 * 32];
static PrintConsole console_live = { { 32 }, map, 0, 15u << 12, true }, *console_now = &console_live;
static PrintConsole *consoleSelect(PrintConsole *next)
{ PrintConsole *last = console_now; console_now = next; return last; }
static u32 lit, beats, slept;
/* The card: the bytes [bad, bad_end) are refused, until somebody has slept
 * `comes_after` times. */
static u32 bad, bad_end, comes_after;
static void ndsVideoLightLowerScreen(void) { lit++; }
/* The lower screen's picture makes room for the line. */
static u32 black;
#define NDS_LOWER_NOTICE_CARD 1u
static void ndsLowerScreenNotice(u32 who, u32 stands) { assert(who == NDS_LOWER_NOTICE_CARD); black = stands; }
#define NDS_FREEZE_DIAGNOSTICS_BEAT() ((void)beats++)
static void threadSleep(u32 us)
{
    now += ticksFromUsec(us); slept++;
    if (comes_after && --comes_after == 0) bad = bad_end = 0;
}
''' + re.sub(r'^#include [^\n]*\n', '', UNIT, flags=re.M) + r'''
#define NDS_STORAGE_SYNC_LINES 4u
#define NDS_STORAGE_RESEND_TICKS ticksFromUsec(500000u)
static NdsAudioStorageRequest sStorageSyncLines[NDS_STORAGE_SYNC_LINES];
static uint32_t sStorageSyncLine, sequence_now;
static uint32_t gNdsAudioStorageRequests, gNdsAudioStorageResends, gNdsAudioStorageFailures;
static uint32_t gNdsAudioStorageStaleReplies, gNdsAudioStorageWaitMaxTicks64;
volatile uint32_t gNdsAudioStorageWaitTicks64;
static uint32_t gNdsAudioStorageWaitMaxFrame, gNdsAudioStorageWaitMaxOffset, gNdsAudioStorageWaitMaxBytes;
static uint32_t gNdsFrameCounter;
typedef unsigned PxiChannel;
static uint32_t ndsAudioStorageNextSequence(void) { return ++sequence_now; }
/* The read's destination: its request has room for 32 bits of it only. */
static uint8_t *wanted_at;
static void DC_FlushRange(void *at, size_t bytes) {
    if ((uintptr_t)at - (uintptr_t)sStorageSyncLines >= sizeof(sStorageSyncLines)) wanted_at = at;
    (void)bytes;
}
static void DC_InvalidateRange(void *at, size_t bytes) { (void)at; (void)bytes; }
/* A refusal takes a tenth of a second, and `slow` more. */
static uint32_t asked, refused, slow;
static uint8_t rom_data[1 << 17];
int ndsAudioStorageIdles(void) { return 0; }
static void pxiSend(PxiChannel channel, uint32_t word)
{
    for (unsigned i = 0; i < NDS_STORAGE_SYNC_LINES; i++) {
        NdsAudioStorageRequest *line = &sStorageSyncLines[i];
        if (((uint32_t)(uintptr_t)line >> 5) != word) continue;
        const int no = line->offset < bad_end && bad < line->offset + line->bytes;
        assert(channel == NDS_AUDIO_STORAGE_GAME_CHANNEL);
        asked++; refused += (uint32_t)no;
        now += no ? SECOND / 10u + slow : 600u;
        if (line->offset + line->bytes <= sizeof(rom_data))
            for (uint32_t at = 0; at < line->bytes; at++)
                wanted_at[at] = no ? 0x77 : rom_data[line->offset + at];
        line->reserved[1] = NDS_AUDIO_STORAGE_ASYNC_DONE |
            ndsAudioStorageReply(line->sequence, no ? NDS_AUDIO_STORAGE_IO_ERROR : NDS_AUDIO_STORAGE_OK);
        return;
    }
    assert(0);
}
''' + function(STORAGE, "ndsAudioStorageAsk") + "\n" + function(STORAGE, "ndsAudioStorageReadSync") + "\n" + \
    function(STORAGE, "ndsAudioStorageReadWanted") + r'''
static uint8_t to[4096] __attribute__((aligned(32)));
static __attribute__((unused)) int get(uint32_t offset, uint32_t bytes)
{ asked = 0; return ndsAudioStorageReadWanted(offset, to, bytes); }
static __attribute__((unused)) int line_shown(void) {
    static const char text[] = NDS_CARD_LINE;
    for (unsigned i = 0; i < sizeof(text) - 1; i++)
        if (map[12 * 32 + i] != (0xf000u | (u16)(text[i] - 32))) return 0;
    assert(black);
    return 1;
}
'''


def test_a_match_goes_on_without_what_the_card_refuses():
    run_c(HARNESS + r'''
int main(void) {
    ndsCardPictureShown();                              /* the match is loaded */
    assert(!gNdsCardPlaces && !gNdsCardBusy);
    assert(get(0x8000, 4096) && asked == 1);
    /* Two asks for the first refusal, then none for ten times as long. */
    bad = 0x10200; bad_end = 0x10400;
    assert(!get(0x10000, 4096) && asked == 2 && gNdsCardPlaces == 1 && line_shown());
    uint32_t before = now;
    for (unsigned i = 0; i < 100; i++) assert(!get(0x10000, 4096) && asked == 0);
    assert(now == before && gNdsAudioStorageFailures == 1);
    assert(ndsCardRests(0x10000, 512) && ndsCardSuspects(0x10e00, 512) && !ndsCardRests(0x11000, 512));
    /* Another place is asked for once: this card has refused something. */
    bad_end = 0x20400;
    assert(!get(0x20000, 1024) && asked == 1 && gNdsCardPlaces == 2);
    bad_end = 0x10400;
    /* The pause over: one try, and twice the pause. */
    now += 3 * SECOND + 10;
    assert(!ndsCardRests(0x10000, 4096) && ndsCardSuspects(0x10000, 4096));
    assert(!get(0x10000, 4096) && asked == 1);
    now += 3 * SECOND; assert(!get(0x10000, 4096) && asked == 0);
    now += SECOND + 10; assert(!get(0x10000, 4096) && asked == 1);
    /* It comes again: forgotten, and two asks for the next refusal. */
    now += 20 * SECOND; bad = bad_end = 0;
    assert(get(0x10000, 4096) && asked == 1 && gNdsCardPlaces == 1);
    assert(get(0x20000, 1024) && gNdsCardPlaces == 0);
    bad = 0x30000; bad_end = 0x30200;
    assert(!get(0x30000, 512) && asked == 2);
    /* A read nobody waited for leaves one try to the one that waits. */
    ndsCardRefused(0x40000, 2048, 0);
    bad = 0x40000; bad_end = 0x40200;
    assert(ndsCardRests(0x40000, 2048));
    assert(!get(0x40000, 2048) && asked == 1);
    assert(!get(0x40000, 2048) && asked == 0);
    /* Two seconds: this one took only a tenth of one. */
    now += 2 * SECOND + 10; assert(!ndsCardRests(0x40000, 2048));
    /* A card that needs three seconds to refuse is left alone for thirty. */
    bad = 0x44000; bad_end = 0x44200; slow = 3 * SECOND;
    assert(!get(0x44000, 512) && asked == 1);
    now += 29 * SECOND; assert(!get(0x44000, 512) && asked == 0);
    now += 3 * SECOND; assert(!ndsCardRests(0x44000, 512));
    slow = 0; bad = 0x40000; bad_end = 0x40200;
    /* The pause ends at about a minute, and the clock may wrap. */
    for (unsigned i = 0; i < 12; i++) { now += 65 * SECOND; assert(!get(0x40000, 2048) && asked == 1); }
    now = 0u - SECOND / 2u;
    ndsCardRefused(0x50000, 512, 1);
    now += SECOND; assert(ndsCardRests(0x50000, 512));
    now += SECOND + 10; assert(!ndsCardRests(0x50000, 512));
    /* More places than there is room for: the oldest goes. */
    for (unsigned i = 0; i < 40; i++) { now += 10; ndsCardRefused(0x100000 + i * 0x1000, 512, 1); }
    assert(gNdsCardPlaces == 12 && ndsCardRests(0x100000 + 39 * 0x1000, 512) &&
           ndsCardRests(0x100000 + 28 * 0x1000, 512) && !ndsCardSuspects(0x100000 + 27 * 0x1000, 512));
    assert(!slept && !lit);
    return 0;
}
''')


def test_a_loading_scene_waits_for_its_files_and_says_so():
    run_c(HARNESS + r'''
int main(void) {
    for (unsigned i = 0; i < 24 * 32; i++) map[i] = (u16)i;
    ndsCardPictureShown(); ndsCardSceneLoads();
    bad = 0x10000; bad_end = 0x10200;
    assert(!get(0x10000, 512) && asked == 2);
    /* What it can do without is as in a match. */
    gNdsCardOptional = 1;
    assert(!ndsCardWaitForFile() && !get(0x10000, 512) && asked == 0);
    gNdsCardOptional = 0;
    for (unsigned i = 1; i <= 5; i++) {
        assert(ndsCardWaitForFile() && slept == i && lit == i && beats == i && line_shown());
        assert(!get(0x10000, 512) && asked == 1);
    }
    bad = bad_end = 0;
    assert(ndsCardWaitForFile() && get(0x10000, 512) && !gNdsCardPlaces);
    /* The scene's start clears the text; the line is in its first picture, for
     * five seconds, and what lay under it comes back. */
    for (unsigned i = 0; i < 24 * 32; i++) map[i] = 7;
    now += 60 * SECOND;
    ndsCardPictureShown(); assert(line_shown());
    now += 4 * SECOND; ndsCardPictureShown(); assert(line_shown() && gNdsCardBusy);
    assert(!ndsCardWaitForFile());
    map[12 * 32 + 3] = 9;                               /* somebody writes there */
    now += SECOND + 10; ndsCardPictureShown();
    assert(!gNdsCardBusy);
    for (unsigned i = 0; i < 24 * 32; i++) assert(map[i] == (i == 12 * 32 + 3 ? 9 : 7));
    return 0;
}
''')


def test_a_file_that_is_not_what_was_built():
    """A match goes on without it, and so does a load that can; any other load ends."""
    run_c("#include <setjmp.h>\nstatic jmp_buf ends;\n" +
          HARNESS.replace("slept++;", "if (++slept == 1000) longjmp(ends, 1);") + r'''
int main(void) {
    ndsCardPictureShown();
    ndsCardWrong(); assert(line_shown() && !slept && !gNdsCardStops);
    ndsCardSceneLoads(); gNdsCardOptional = 1;
    ndsCardWrong(); assert(!slept && !gNdsCardStops);
    gNdsCardOptional = 0;
    if (setjmp(ends) == 0) { ndsCardWrong(); assert(0); }
    assert(gNdsCardStops == 1 && slept == 1000 && lit == 1000 && beats == 1000 && line_shown());
    return 0;
}
''')


READER = HARNESS + r'''
static uint32_t sRomBytes = sizeof(rom_data);
static unsigned sStorageMutex;
static uint32_t gNdsAudioStorageReads, gNdsAudioStorageBytes, gNdsAudioStorageBounceBytes;
static void mutexLock(unsigned *m) { assert((*m)++ == 0); }
static void mutexUnlock(unsigned *m) { assert(--(*m) == 0); }
static int ndsAudioStorageCall(uint32_t operation, uint32_t offset, void *at, uint32_t bytes)
{ assert(operation == NDS_AUDIO_STORAGE_READ_CARD); return ndsAudioStorageReadWanted(offset, at, bytes); }
/* Nothing is read ahead of a load here (scripts/loads/test_load_ahead.py). */
static uint32_t ndsLoadAheadTake(uint32_t offset, void *at, uint32_t bytes) { (void)offset; (void)at; (void)bytes; return 0u; }
static uint32_t ndsLoadAheadMissing(uint32_t offset, uint32_t bytes) { (void)offset; return bytes; }
/* Large reads go straight to their place wherever this test has it. */
#define ndsAudioStorageMainRange(address, bytes) ((void)(address), (void)(bytes), true)
#undef UINT32_MAX
#define UINT32_MAX UINTPTR_MAX
''' + storage_constants(STORAGE) + "\n".join(function(STORAGE, name) for name in (
    "ndsAudioStorageDirectBytes", "ndsAudioStorageKeep", "ndsAudioStorageReadCard",
    "ndsAudioStorageFindFile")) + r'''
static uint8_t out[16384 + 64] __attribute__((aligned(32)));
static __attribute__((unused)) int read_card(uint32_t offset, uint32_t bytes) {
    asked = 0;
    if (!ndsAudioStorageReadCard(NULL, offset, out, bytes)) return 0;
    assert(!memcmp(out, rom_data + offset, bytes));
    return 1;
}
static void begin(void) {
    for (unsigned i = 0; i < sizeof(rom_data); i++) rom_data[i] = (uint8_t)(i * 7 + (i >> 9));
    ndsCardPictureShown();
}
'''


def test_a_bad_sector_costs_only_what_lies_in_it():
    run_c(READER + r'''
int main(void) {
    begin();
    bad = 9 * 512; bad_end = 10 * 512;
    /* Small reads one behind the other: the row, then the sector alone, and
     * that is all the card is asked for in vain; its neighbours come. */
    for (unsigned size = 60; size <= 700; size += 160) {
        now += 200 * SECOND; ndsCardGave(0, sizeof(rom_data)); assert(!gNdsCardPlaces);
        sStorageKeptBytes = 0; refused = 0;
        for (unsigned from = 5 * 512; from + size <= 14 * 512; from += size) {
            const int good = from + size <= 9 * 512 || from >= 10 * 512;
            assert(read_card(from, size) == good && !sStorageMutex);
            if (!good) assert(!sStorageKeptBytes);
        }
        assert(refused == 2 && gNdsCardPlaces == 1);
        for (unsigned i = 0; i < 50; i++) {
            assert(!read_card(9 * 512 + 8 * i, 60) && !asked);
            assert(read_card(8 * 512 + 8 * i, 60) && read_card(10 * 512 + 8 * i, 60));
        }
        assert(refused == 2);
    }
    /* From the other side: the row begins with it. */
    now += 200 * SECOND; ndsCardGave(0, sizeof(rom_data)); sStorageKeptBytes = 0; refused = 0;
    assert(!read_card(9 * 512 + 100, 100) && asked == 2 && refused == 2);
    assert(read_card(10 * 512, 100) && asked == 1 && read_card(12 * 512, 100) && refused == 2);
    /* A large read over it: twice, and then not at all. */
    now += 200 * SECOND; ndsCardGave(0, sizeof(rom_data)); sStorageKeptBytes = 0; refused = 0;
    assert(!read_card(4 * 512, 8192) && asked == 2 && refused == 2);
    assert(!read_card(4 * 512, 8192) && !asked);
    assert(read_card(20 * 512, 8192) && asked == 1);
    /* A scene that loads waits for it, a second at a time, one ask each. */
    ndsCardSceneLoads(); now += 200 * SECOND; ndsCardGave(0, sizeof(rom_data)); slept = 0;
    gNdsCardOptional = 1;
    assert(!read_card(9 * 512, 60) && asked == 2 && !slept);
    gNdsCardOptional = 0; refused = 0; comes_after = 3;
    now += 200 * SECOND; ndsCardGave(0, sizeof(rom_data));
    assert(read_card(9 * 512, 60) && slept == 3 && refused == 4 && !comes_after);
    return 0;
}
''')


def test_a_bad_page_of_the_names_is_asked_for_once():
    run_c(READER + r'''
int main(void) {
    begin();
    sStorageNamesOffset = 64 * 512; sStorageNamesPages = 4;
    memset(rom_data + sStorageNamesOffset, 0xff, 4 * 512);      /* four pages without a name */
    bad = 65 * 512; bad_end = 67 * 512;                         /* two of them bad */
    /* Also in a load: a file is found without them. */
    for (unsigned load = 0; load < 2; load++) {
        if (load) ndsCardSceneLoads();
        now += 200 * SECOND; ndsCardGave(0, sizeof(rom_data)); sStorageNamesBad = 0; refused = 0;
        for (unsigned i = 0; i < 400; i++) {
            char name[24];
            snprintf(name, sizeof(name), "d%u/%c", i, 'a' + (char)(i % 26));
            assert(ndsAudioStorageFindFile(name) == -1 && !sStorageMutex);
        }
        assert(refused == 3 && !slept);
    }
    return 0;
}
''')
