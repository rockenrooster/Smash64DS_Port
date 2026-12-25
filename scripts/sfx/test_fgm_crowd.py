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
#define NDS_BGM_HW_CHANNEL_MASK 0xc000u
enum { SoundMode_Repeat, SoundMode_OneShot, SoundFmt_ImaAdpcm };
static u32 busy_now, sNdsAudioFgmChannelStartTicks[16], sNdsAudioFgmRecentStartMask, started, loud, kept;
static u32 ndsAudioFgmActiveChannels(void) { return busy_now; }
static u32 cpuGetTiming(void) { return 0u; } static u32 soundTimerFromHz(u32 hz) { return hz; }
static void soundPreparePcm(u32 ch, u32 vol, u32 pan, u32 timer, u32 mode, u32 fmt, const void *d, u32 loop, u32 len)
{ (void)pan; (void)timer; (void)mode; (void)fmt; (void)d; (void)loop; (void)len; started = ch & 15u; loud = vol; }
static void soundSetVolume(u32 ch, u8 vol) { (void)ch; kept = vol; }
'''
MAIN = r'''
int main(void)
{
    u32 n;

    for (n = 0u; n <= 14u; n++)
    {
        s32 ch;

        busy_now = (1u << n) - 1u; started = 99u;
        ch = ndsAudioFgmPlaySample(NULL, 0u, 1u, 127u, 64u, FALSE, 0u);
        if (ch >= 0) ndsAudioFgmSetChannelVolume(ch, 100u);
        printf("%d %u %u %u\n", (int)ch, started, loud, kept);
    }
    gNdsAudioFgmCrowdOff = 1u; busy_now = 0xffu; (void)ndsAudioFgmPlaySample(NULL, 0u, 1u, 127u, 64u, FALSE, 0u); printf("off %u\n", loud);
    return 0;
}
'''


class FgmCrowdTest(unittest.TestCase):
    def test_a_sound_among_many(self):
        gain = re.search(r'static const u8 kNdsAudioFgmCrowdGain.*?gNdsAudioFgmCrowdOff[^\n]*\n', FGM, re.S)[0]
        code = STUB + '#define NDS_AUDIO_FGM_CHANNEL_COUNT 16u\n' + gain + \
            '\n'.join(function(FGM, n) for n in ('ndsAudioFgmSetChannelVolume', 'ndsAudioFgmPlaySample')) + MAIN
        with tempfile.TemporaryDirectory() as folder:
            source, exe = Path(folder) / 'crowd.c', Path(folder) / 'crowd.exe'
            source.write_text(code, encoding='utf-8')
            built = subprocess.run(['gcc', '-std=gnu11', str(source), '-o', str(exe)], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr[:2000])
            out = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60).stdout.split('\n')
        rows = [[int(x) for x in line.split()] for line in out[:15]]
        self.assertEqual([r[0] for r in rows], list(range(14)) + [-1], 'the lowest free one, never the music\'s')
        self.assertEqual([r[2] for r in rows[:3]], [127 << 4] * 3, 'up to two others: at its own volume')
        self.assertEqual([r[3] for r in rows[:3]], [100] * 3)
        louds = [r[2] for r in rows[:14]]
        self.assertEqual(louds, sorted(louds, reverse=True))
        self.assertEqual((louds[-1], rows[13][3]), (127 * 8, 50), 'half at the least, and its fade with it')
        self.assertEqual(out[15], f'off {127 << 4}')


if __name__ == '__main__':
    unittest.main()
