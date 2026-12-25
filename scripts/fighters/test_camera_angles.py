"""The battle camera looks where the source's looks: the direction from the point it looks at to its eye, for every angle it
can have. battleship_gmcamera_fixed.c takes the angles as Q12 integers and reads the sine by an index of its own; its lines
are compiled here beside the source's gmCameraGetAdjustAtAngle, with the sine tables of both."""
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PORT = ROOT / 'src/import/battleship_gmcamera_fixed.c'
SOURCE = ROOT / 'decomp/BattleShip-main/decomp/src'
MAIN = r'''
int main(void)
{
    /* The angles by Q12 steps, with the pause's and the stage's: 60 degrees up and down, 60 to the sides. */
    int32_t up, side, k, worst = 0; long wrong = 0, seen = 0;
    for (up = -4289; up <= 4289; up += 7) for (side = -4289; side <= 4289; side += 11) {
        const int32_t stage = (up % 5) * 50, turned = (side % 3) * 400;     /* light_angle.z, the pause's angles */
        int32_t dir[3]; Vec3f to; const float *f = &to.x;
        gGMCameraPauseCameraEyeX = turned / 4096.0F; gGMCameraPauseCameraEyeY = 0.0F; ground.light_angle.z = stage / 4096.0F;
        look(side - turned, up - stage, dir);
        gmCameraGetAdjustAtAngle(0, &to, (side - turned) / 4096.0F, (up - stage) / 4096.0F);
        for (k = 0; k < 3; k++) {
            const int32_t off = abs(dir[k] - (int32_t)(f[k] * 32768.0F));
            worst = off > worst ? off : worst; wrong += off > 4;
        }
        seen++;
    }
    printf("%ld %ld %d\n", seen, wrong, (int)worst);
    return 0;
}
'''


def cut(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i)]


def function(text, name):
    m = re.search(r'^[a-zA-Z][^\n;]*\b' + name + r'\([^;{]*\)\s*\{.*?^\}\n', text, re.M | re.S)
    return m[0]


def table(text, name):
    i = text.index(name)
    return text[text.index('{', i):text.index('}', i) + 1]


def test_the_eye_stands_where_the_source_puts_it(tmp_path):
    port = PORT.read_text(encoding='utf-8')
    camera = (SOURCE / 'gm/gmcamera.c').read_text(encoding='utf-8', errors='replace')
    common = (SOURCE / 'lb/lbcommon.c').read_text(encoding='utf-8', errors='replace')
    sines = (SOURCE / 'sys/sintable.c').read_text(encoding='utf-8', errors='replace')
    look = cut(port, 'gmCameraGetAdjustAtAngle(at, &dir', '/* func_ovl2_8010C5C0: eye eased')
    parts = ['#include <math.h>\n#include <stdint.h>\n#include <stdio.h>\n#include <stdlib.h>',
             'typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32; typedef float f32;',
             'typedef struct { f32 x, y, z; } Vec3f;', '#define F_CST_DTOR32(x) ((f32)((x) * 3.14159265358979 / 180.0))',
             'static struct { Vec3f light_angle; } ground, *gMPCollisionGroundData = &ground;',
             'static f32 gGMCameraPauseCameraEyeX, gGMCameraPauseCameraEyeY;',
             'static u16 gSYSinTable[0x800] = ' + table(sines, 'gSYSinTable') + ';',
             'static f32 dLBCommonSinLookup[] = ' + table(common, 'dLBCommonSinLookup') + ';',
             'static int32_t ndsCamQ(f32 v) { return (int32_t)lrintf(v * 4096.0F); }',
             function(common, 'lbCommonSin'), function(common, 'lbCommonCos'), function(camera, 'gmCameraGetAdjustAtAngle'),
             cut(port, "/* The source tables' sine at a 4096-step index", '/* gmCameraGetClampDimensionsMax'),
             'static void look(int32_t angle_x, int32_t angle_y, int32_t *dir)\n{\n    int32_t id; (void)id;\n/* ' + look + '}', MAIN]
    c = tmp_path / 'look.c'
    c.write_text('\n'.join(parts), encoding='utf-8')
    exe = tmp_path / 'look.exe'
    subprocess.run(['gcc', '-O2', '-w', str(c), '-o', str(exe), '-lm'], check=True)
    seen, wrong, worst = map(int, subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.split())
    assert seen > 900000
    # A sine step is 50 of 32768. The source's angle is a float, ours has 12 bits: a few stand on the edge of a step.
    assert wrong < seen // 1000, f'{wrong} of {seen}, worst {worst} of 32768'
