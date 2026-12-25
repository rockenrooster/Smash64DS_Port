"""Many sounds at once (nds_audio_fgm.c, THE MIXER'S ROOM): which channel a new one takes, and how loud it is."""
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/menus'))
from source_test_helpers import function

FGM = (ROOT / 'src/nds/nds_audio_fgm.c').read_text(encoding='utf-8')
STUB = r'''
#include <stdint.h>
#include <stdio.h>
#include <stddef.h>
typedef uint32_t u32; typedef int32_t s32; typedef uint16_t u16; typedef uint8_t u8; typedef int32_t sb32;
#define FALSE 0
#define SOUND_START 0x100u
#define BUS_CLOCK 33513982u
#define NDS_BGM_HW_CHANNEL_MASK 0xc000u
#define NDS_AUDIO_FGM_CHANNEL_COUNT 16u
enum { SoundMode_Repeat, SoundMode_OneShot, SoundFmt_ImaAdpcm };
static u32 busy_now, now_ms, sNdsAudioFgmChannelStartTicks[16], sNdsAudioFgmRecentStartMask, loud, kept;
static u32 ndsAudioFgmActiveChannels(void) { return busy_now; }
static u32 cpuGetTiming(void) { return (u32)(((uint64_t)now_ms * BUS_CLOCK) / 1000u); }
static u32 soundTimerFromHz(u32 hz) { return hz; }
static void soundPreparePcm(u32 ch, u32 vol, u32 pan, u32 timer, u32 mode, u32 fmt, const void *d, u32 loop, u32 len)
{ (void)ch; (void)pan; (void)timer; (void)mode; (void)fmt; (void)d; (void)loop; (void)len; loud = vol; }
static void soundSetVolume(u32 ch, u8 vol) { (void)ch; kept = vol; }
'''
MAIN = r'''
static int play(u32 ms, u32 volume)
{
    int ch;

    now_ms = ms; loud = 9999u; kept = 0u;
    ch = (int)ndsAudioFgmPlaySample(NULL, 0u, 1u, (u8)volume, 64u, FALSE, 0u);
    if (ch >= 0) { busy_now |= 1u << ch; ndsAudioFgmSetChannelVolume(ch, 100u); }
    printf("%d:%u:%u ", ch, loud, kept);
    return ch;
}
int main(void)
{
    u32 i;

    busy_now = 0xc000u;
    play(1000u, 127u); play(1100u, 127u); play(1400u, 127u); printf("\n");         /* one, one young other, two old ones */
    busy_now = 0xc000u; play(2000u, 127u); play(2000u, 127u); play(2000u, 127u); printf("\n"); /* three in one instant */
    busy_now = 0xc000u; play(3000u, 30u); play(3000u, 30u); play(3000u, 127u); printf("\n");   /* two quiet ones leave it alone */
    busy_now = 0xc000u; for (i = 0u; i < 15u; i++) play(4000u, 127u); printf("\n");            /* until no channel is free */
    busy_now = 0xc000u; gNdsAudioFgmCrowdOff = 1u; play(5000u, 127u); play(5000u, 127u); play(5000u, 127u); printf("\n");
    return 0;
}
'''
FULL = 127 << 4


class FgmCrowdTest(unittest.TestCase):
    def test_a_sound_among_many(self):
        words = re.search(r'static const u8 kNdsAudioFgmCrowdGain.*?gNdsAudioFgmCrowdOff[^\n]*\n', FGM, re.S)[0]
        code = STUB + words + '\n'.join(function(FGM, n) for n in (
            'ndsAudioFgmCrowdGain', 'ndsAudioFgmSetChannelVolume', 'ndsAudioFgmPlaySample')) + MAIN
        with tempfile.TemporaryDirectory() as folder:
            source, exe = Path(folder) / 'crowd.c', Path(folder) / 'crowd.exe'
            source.write_text(code, encoding='utf-8')
            built = subprocess.run(['gcc', '-std=gnu11', str(source), '-o', str(exe)], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr[:2000])
            out = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60).stdout.strip().split('\n')
        apart, at_once, quiet, many, off = [[tuple(int(x) for x in s.split(':')) for s in line.split()] for line in out]
        self.assertEqual(apart, [(0, FULL, 100), (1, FULL, 100), (2, FULL, 100)])
        self.assertEqual([s[1] for s in at_once], [FULL, (127 * 104) >> 3, (127 * 79) >> 3])
        self.assertEqual([s[2] for s in at_once], [100, 81, 61], 'a fade keeps the factor')
        self.assertEqual([s[1] for s in quiet][2], FULL)
        self.assertEqual([s[0] for s in many], list(range(14)) + [-1], "never the music's channels")
        louds = [s[1] for s in many[:14]]
        self.assertEqual(louds, sorted(louds, reverse=True))
        self.assertEqual(louds[-1], (127 * 51) >> 3)
        self.assertEqual([s[1] for s in off], [FULL] * 3)


if __name__ == '__main__':
    unittest.main()
