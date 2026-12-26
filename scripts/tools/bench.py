"""Tick-HUD rows for gate-ROM matches, with one debugger stop per 32 presented frames.

  python scripts/tools/bench.py BUILD TAG RUNS [--frames N] [--set NAME=VALUE]...
         [--extra NAME]... [--shots F1,F2,...] [--jobs 2] [--out DIR] [--compare BASETAG]

BUILD   a gate ROM directory (build_gate_rom.ps1): a name under builds/, or a path.
RUNS    comma list of ROSTER:STAGE, e.g. "cast:7,duo:6,mixA:5". A roster is a name
        from ROSTERS below, or "k0.k1.k2.k3/c0.c1.c2.c3" (fighter kind and P4
        content per slot, kind 255 = the preset's). A "duo" roster is a one-on-one
        match (slots 2 and 3 empty): the source draws it in high detail.
--set   words written at main(), before the match is configured.
--extra words printed at the end of each run.
--shots pictures of both screens as they show presented frame F, native size (256x384),
        <out>/shots/<TAG>-<roster>-g<stage>/fNNNN.png; --compare then counts the pixels
        that differ from BASETAG's and writes a side-by-side for each that does. They
        are the emulator's own finished frame, read through the debugger; taking them
        moves no timing.
--gdb   the debugger's way, which runs with --shots take anyway: slower. Without it the emulator saves the records itself (watch/README.md).
--jobs  runs side by side. Whatever is asked, at most EMULATORS emulators run on this
        PC at once, every tree counted: three, five in the full test before a release
        (the owner's limits; ask before raising them).

Runs use the patched emulator (scripts/tools/calltree/README.md), on which a match
repeats to the tick. Another build of melonDS is ~0.1% off it, and one whose debugger
reads behind the data cache numbers the rows one frame high; the EMU column names the
build, and --compare refuses two that differ.

One CSV a run, <out>/<TAG>-<roster>-g<stage>.csv: the same columns as
sample-tick-hud-buckets.ps1, frames 2 up to N+1. DGSA/DGSB are the replay digest of
the frame's two logic ticks, so two builds whose rows carry equal digests played the
same match. --compare prints the paired difference against BASETAG's CSVs.

It replaces nothing in worst_case_sweep.ps1 (the acceptance run); it is the quick
A/B for a change that keeps the digest: about a minute a match instead of ten.
"""
import argparse
import contextlib
import csv
import ctypes
import msvcrt
import os
import re
import shutil
import statistics
import struct
import subprocess
import sys
import threading
import time

LAB = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))).replace('\\', '/')
TARGET = 'smash64ds-p2-fourcpu-tickhud-hwtri'
GDB = 'C:/devkitPro/devkitARM/bin/arm-none-eabi-gdb.exe'
# The runner slot whose emulator, SD image and settings the private copies are
# made from: the main checkout owns the emulators.
MAIN = 'D:/Stuff/DevFolder/Recomps_DS/Smash64DS_Port'
SLOT = MAIN + '/emulators/melonds-runners/slot1/'
# The emulator that keeps the guest's call stack (calltree.py) and answers
# `monitor screens FILE`: scripts/tools/calltree/README.md. A finished build is put
# here by a rename; the build's own output is half a file for the minutes it links.
PATCHED = 'D:/Stuff/DevFolder/Recomps_DS/melonDS-calltree/release/melonDS.exe'
# The one that saves the frame records by itself (scripts/tools/watch/README.md), for runs without pictures; --gdb takes
# the debugger's way for them, too. The game plays the same on both, but since it holds linkclock's patch, too, its
# ticks lie some 0.3 % beside PATCHED's: the EMU column names the emulator, and --compare refuses to mix them.
WATCHING = os.environ.get('S64_WATCHING', 'D:/Stuff/DevFolder/Recomps_DS/melonDS-watch/release/melonDS.exe')

# The one that checks what the program sends the 3D chip, and has the random hand (gpucheck/ and randomhand/README.md).
CHECKING = 'D:/Stuff/DevFolder/Recomps_DS/melonDS-gpucheck/release/melonDS.exe'

BUCKETS = ['ALL', 'FTR', 'STG', 'BG', 'AUD', 'HUD', 'SRC', 'MISC', 'OTHR', 'WAIT', 'WORK',
           'SHDT', 'SWRM', 'GCRA', 'SCPU', 'SCAT', 'SPRM', 'SINT', 'SPHD', 'SPHC', 'MWPN',
           'MITM', 'MEFX', 'MACT', 'MPRT', 'MTEX', 'MCAP', 'MPRO', 'MCAM', 'MFLS', 'GPOL',
           'GVTX', 'DGSA', 'DGSB', 'STRD']
NONE = [0, 0, 0, 0]
PRESET = [255] * 4
# name: (kinds, contents, two_fighters)
ROSTERS = {
    'cast': (PRESET, NONE, 0),                          # Samus, Fox, Captain Falcon, DK
    'heavy': ([0, 1, 0, 1], [9, 13, 17, 20], 0),        # Crash, Sonic, MrGAW, Palutena
    'heavyike': ([0, 1, 0, 7], [9, 13, 17, 19], 0),     # the same without Palutena's files
    'mixA': ([6, 0, 7, 7], [4, 9, 19, 14], 0),
    'mixB': ([1, 0, 10, 1], [13, 10, 16, 3], 0),
    'mixC': ([7, 1, 7, 8], [2, 8, 18, 0], 0),
    'mixD': ([7, 7, 7, 0], [5, 6, 11, 17], 0),
    'mixE': ([7, 1, 1, 0], [19, 20, 0, 0], 0),          # Ike, Palutena, Fox, Mario: the heap's tightest
    'duo': ([0, 1, 255, 255], NONE, 1),                 # Mario, Fox
    'duoSC': ([3, 7, 255, 255], NONE, 1),               # Samus, Captain Falcon
    'duoDL': ([2, 5, 255, 255], NONE, 1),               # DK, Link
    'duoYK': ([6, 8, 255, 255], NONE, 1),               # Yoshi, Kirby
    'duoPN': ([9, 11, 255, 255], NONE, 1),              # Pikachu, Ness
    'duoCS': ([0, 1, 255, 255], [9, 13, 0, 0], 1),      # Crash, Sonic
    'duoGI': ([0, 7, 255, 255], [17, 19, 0, 0], 1),     # MrGAW, Ike
}
# Emulators at once on the owner's PC, every tree counted: three (the owner, 2026-12-22), and five for the full test
# before a release on dev, for nothing else (2026-12-25). That test sets the variable; ask before raising either.
EMULATORS = 5 if os.environ.get('S64_RELEASE_TEST') == '1' else 3
HIDE = subprocess.STARTUPINFO()
HIDE.dwFlags |= subprocess.STARTF_USESHOWWINDOW
HIDE.wShowWindow = 0


def hide_windows(pid):
    """No emulator of ours on the owner's screen (2026-12-25: "why are the emulators flashing?"). HIDE keeps a console's
    first window away, as long as nobody sets MELONDS_NO_ACTIVATE, which shows it; linked ones open more of them."""
    user = ctypes.WinDLL('user32')
    handle, number = ctypes.c_void_p, ctypes.c_ulong
    user.GetWindowThreadProcessId.argtypes = [handle, ctypes.POINTER(number)]
    user.IsWindowVisible.argtypes, user.ShowWindowAsync.argtypes = [handle], [handle, ctypes.c_int]

    @ctypes.WINFUNCTYPE(ctypes.c_int, handle, handle)
    def look(window, _):
        owner = number()
        user.GetWindowThreadProcessId(window, ctypes.byref(owner))
        if owner.value == pid and user.IsWindowVisible(window):
            user.ShowWindowAsync(window, 0)
        return 1
    user.EnumWindows(look, None)


def word(v):
    return sum((x & 255) << (8 * i) for i, x in enumerate(v))


def roster(name):
    if name in ROSTERS:
        return ROSTERS[name]
    kinds, contents = name.split('/')
    k = [int(x) for x in kinds.split('.')]
    c = [int(x) for x in contents.split('.')]
    return (k + [255] * 4)[:4], (c + [0] * 4)[:4], 1 if len(k) == 2 else 0


def build_dir(name):
    for d in (name, f'{LAB}/builds/{name}', f'{MAIN}/builds/{name}'):
        if os.path.exists(f'{d}/{TARGET}.nds'):
            return d.replace('\\', '/')
    sys.exit(f'no {TARGET}.nds in {name}')


def patiently(action, *args):
    """The place's last emulator may still be on its way out and hold its files (on a busy PC for some seconds)."""
    for left in range(80, -1, -1):
        try:
            return action(*args)
        except PermissionError:
            if left == 0:
                raise
            time.sleep(0.5)


def emulator(place, port, exe=SLOT + 'melonDS.exe', gdb=True):
    """The place's private melonDS folder: its own exe (it reads the settings beside
    itself), settings, ports and SD image (320 MB). One folder a place, whichever
    build of the emulator the holder of the place asks for."""
    d = f'{MAIN}/builds/emulator-slots/{place}/'
    os.makedirs(d + 'storage/saves', exist_ok=True)
    os.makedirs(d + 'storage/states', exist_ok=True)
    if not os.path.exists(d + 'melonDS.exe') or os.path.getmtime(d + 'melonDS.exe') != os.path.getmtime(exe):
        patiently(shutil.copy2, exe, d + 'melonDS.exe')
    # The ROM is copied onto the SD image at every start, and an emulator killed
    # while it does that leaves its clusters taken for good. A sound image stays
    # at 320 MB; one leaked ROM (128 MB) and it may soon be full (512 MB), the
    # copy empty and the game halted at boot: begin again from the runner's.
    card = d + 'storage/dldi.bin'
    if os.path.exists(card) and os.path.getsize(card) >= 400 << 20:
        patiently(os.remove, card)
    for f in ('dldi.bin', 'dldi.bin.idx'):
        if not os.path.exists(d + 'storage/' + f):
            shutil.copy2(SLOT + 'storage/' + f, d + 'storage/')
    t = open(SLOT + 'melonDS.toml', encoding='utf-8').read()
    t = t.replace(SLOT[:-1] + '/storage', d + 'storage')
    t = re.sub(r'\b3343\b', str(port), t)
    t = re.sub(r'\b3344\b', str(port + 1), t)
    t = re.sub(r'(?m)^GdbEnabled = \w+', 'GdbEnabled = true', t)
    t = re.sub(r'(?m)^GdbARM9BreakOnStartup = \w+', 'GdbARM9BreakOnStartup = true', t)
    t = re.sub(r'(?ms)(\[(?:Instance0\.)?Gdb\.ARM9\][^\[]*?BreakOnStartup = )\w+', r'\1true', t)
    if not gdb:
        t = re.sub(r'(?m)^GdbEnabled = \w+', 'GdbEnabled = false', t)
        t = re.sub(r'(?m)^GdbARM9BreakOnStartup = \w+', 'GdbARM9BreakOnStartup = false', t)
        t = re.sub(r'(?ms)(\[Instance0\.Gdb\]\s*Enable = )\w+(\s*Enabled = )\w+', r'\1false\2false', t)
        t = re.sub(r'(?ms)(\[Instance0\.Gdb\.ARM9\][^\[]*?BreakOnStartup = )\w+', r'\1false', t)
    if 'slot1/storage' in t:
        raise RuntimeError('the private settings still name the runner slot')
    with open(d + 'melonDS.toml', 'w', encoding='utf-8') as f:
        f.write(t)
    return d


@contextlib.contextmanager
def emulator_slot():
    """One of the PC's EMULATORS places, held while the block runs. The locks are
    files under the main checkout, so every tree's runs share them; Windows drops
    a lock when its process ends, however it ends. Whoever gives one back leaves it
    alone for longer than the others take to look again: a run of many matches kept
    its place to the end, and single ones waited an hour for theirs."""
    folder = f'{MAIN}/builds/emulator-slots'
    os.makedirs(folder, exist_ok=True)
    while True:
        for i in range(EMULATORS):
            f = open(f'{folder}/{i}.lock', 'a+')
            try:
                f.seek(0)
                msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
            except OSError:
                f.close()
                continue
            try:
                yield i
            finally:
                f.seek(0)
                msvcrt.locking(f.fileno(), msvcrt.LK_UNLCK, 1)
                f.close()
                time.sleep(1.5)
            return
        time.sleep(0.5)


def listening(port):
    n = subprocess.run(['netstat', '-an', '-p', 'tcp'], capture_output=True, text=True, startupinfo=HIDE).stdout
    return re.search(rf':{port}\s+\S+\s+LISTENING', n) is not None


def run_name(args, run):
    return f'{args.tag}-{run[0].replace("/", "_")}-g{run[1]}'


def shot_dir(args, run):
    return f'{args.out}/shots/{run_name(args, run)}'


def queued(elf):
    """Whether the ROM's battle frames wait in a queue (nds_platform.c, THE FRAME QUEUE)."""
    with open(elf, 'rb') as f:
        return b'sNdsQueueShownAt' in f.read()


def script(d, port, run, args, queue):
    kinds, contents, two = roster(run[0])
    sets = [f'gNdsLabFourCpuGkind={run[1]}', f'gNdsLabFourCpuKinds={word(kinds)}',
            f'gNdsLabP4Content={word(contents)}', f'gNdsLabFourCpuTwo={two}'] + args.set
    s = ['set pagination off', 'set confirm off', 'set remotetimeout 60',
         f'target remote 127.0.0.1:{port}', 'set remote X-packet off', 'tbreak main', 'continue']
    s += [f'set variable {x}' for x in sets]
    for f in ('ndsSyMallocOverflowHalt', '__excpt_entry', 'ndsAudioStorageInitHalt'):
        s += [f'break {f}', 'commands', 'silent',
              f'printf "FAULT {f} pc=%08x lr=%08x frame=%u\\n",$pc,$lr,gNdsBattlePlayablePacingPresentedFrames',
              'bt 8', 'kill', 'quit 1', 'end']
    s += ['break ndsBattlePlayableTickHudSparseMarker', 'set $ring = $bpnum']
    n = len(BUCKETS)
    if args.shots:
        # A frame is on the screens once the VBlank after its swap has passed: the
        # engine draws it between the two. The next frame can be complete before
        # that, so the frames wait for their VBlanks in a queue of two.
        wanted = ' || '.join(f'gNdsBattlePlayablePacingPresentedFrames == {f}' for f in sorted(args.shots))
        s += ['set $due = 0', 'set $due_next = 0', 'set $of = 0', 'set $of_next = 0',
              'break ndsPlatformVBlankInterrupt if sVBlankCount >= $due', 'set $screens = $bpnum',
              'commands', 'silent',
              f'eval "monitor screens {shot_dir(args, run)}/f%04u.raw", $of',
              'printf "SHOT %u vblank=%u\\n",$of,sVBlankCount',
              'set $due = $due_next', 'set $of = $of_next', 'set $due_next = 0',
              'if $due == 0', 'disable $screens', 'end', 'continue', 'end', 'disable $screens',
              f'break ndsBattlePlayableFrameCompleteMarker if {wanted}', 'commands', 'silent',
              'set $shown = (sNdsPresentLeadPending ? sNdsPresentLeadSwap : sVBlankCount) + 1',
              *(['if sNdsQueueCount != sNdsQueueShown',
                 'set $shown = sNdsQueue[(sNdsQueueCount - 1) & 1].target + 1', 'end'] if queue else []),
              'if $due == 0', 'set $due = $shown', 'set $of = gNdsBattlePlayablePacingPresentedFrames',
              'else', 'set $due_next = $shown', 'set $of_next = gNdsBattlePlayablePacingPresentedFrames', 'end',
              'enable $screens', 'continue', 'end']
    for i in range((args.frames + 31) // 32):
        s += ['continue',
              f'printf "RING {i} %u %u %u\\n",sBattleTickHudRingHead,sBattleTickHudRingCount,'
              'gNdsBattlePlayablePacingPresentedFrames',
              f'dump binary memory {d}ring{i}.bin &sBattleTickHudRing[0][0] &sBattleTickHudRing[{n}][0]']
    for x in ['gNdsNativeFailureLabCount', 'gNdsTaskmanGeneralHeapFreeMin', 'gNdsAnimCacheMisses'] + args.extra:
        s += [f'printf "EXTRA {x}=%u\\n",{x}']
    b = 'gNdsBattlePlayablePacingPresentIntervalBucket'
    s += [f'printf "VBI %u %u %u %u %u\\n",{b}[1],{b}[2],{b}[3],{b}[4],{b}[5]', 'kill', 'quit']
    return '\n'.join(s) + '\n'


DEBUGGER_SCRIPT = script      # a tool that puts another in its place wants the debugger


def functions(elf, names):
    """{name: (address, first instruction)} of functions, out of the ELF; the address is odd for Thumb code."""
    with open(elf, 'rb') as f:
        data = f.read()
    at = struct.unpack_from('<I', data, 32)[0]
    size, count = struct.unpack_from('<HH', data, 46)
    sections = [struct.unpack_from('<10I', data, at + size * i) for i in range(count)]
    found = {}
    for sec in sections:
        if sec[1] == 2:
            strings = sections[sec[6]][4]
            for p in range(sec[4], sec[4] + sec[5], 16):
                name, value, _, info = struct.unpack_from('<IIIB', data, p)
                if info & 15 == 2:
                    text = data[strings + name:data.index(b'\0', strings + name)].decode('latin-1')
                    if text in names:
                        home = next(x for x in sections if x[1] == 1 and x[3] <= value & ~1 < x[3] + x[5])
                        first = struct.unpack_from('<H' if value & 1 else '<I', data, home[4] + (value & ~1) - home[3])[0]
                        found[text] = value, first
    return found


def places(elf, exprs, values=()):
    """[(address, bytes)] of variables or their fields, and the numbers of `values`, by one call of gdb."""
    ask = [f'printf "%x %d\\n",(unsigned)&({x}),sizeof({x})' for x in exprs] + [f'printf "%x 0\\n",(unsigned)({v})' for v in values]
    out = subprocess.run([GDB, '-q', '-batch', *[a for q in ask for a in ('-ex', q)], elf], capture_output=True, text=True,
                         startupinfo=HIDE).stdout
    got = [(int(a, 16), int(b)) for a, b in re.findall(r'^([0-9a-f]+) (\d+)$', out, re.M)]
    if len(got) != len(ask):
        raise RuntimeError(f'gdb does not know one of {list(exprs) + list(values)}: {out[-300:]}')
    return got[:len(exprs)], [a for a, _ in got[len(exprs):]]


def watch_file(d, elf, run, args):
    """What script() asks of the debugger, for the emulator that does it itself."""
    kinds, contents, two = roster(run[0])
    sets = [f'gNdsLabFourCpuGkind={run[1]}', f'gNdsLabFourCpuKinds={word(kinds)}',
            f'gNdsLabP4Content={word(contents)}', f'gNdsLabFourCpuTwo={two}'] + args.set
    b = 'gNdsBattlePlayablePacingPresentIntervalBucket'
    say = ['sBattleTickHudRingHead', 'sBattleTickHudRingCount', 'gNdsBattlePlayablePacingPresentedFrames',
           'gNdsNativeFailureLabCount', 'gNdsTaskmanGeneralHeapFreeMin', 'gNdsAnimCacheMisses'] + args.extra + \
        [f'{b}[{i}]' for i in range(1, 6)]
    names, wanted = zip(*(x.split('=', 1) for x in sets))
    at, values = places(elf, [*names, *say, 'sBattleTickHudRing'], wanted)
    traps = {'main': 'main', 'ring': 'ndsBattlePlayableTickHudSparseMarker',
             **{f: f for f in ('ndsSyMallocOverflowHalt', '__excpt_entry', 'ndsAudioStorageInitHalt')}}
    code = functions(elf, set(traps.values()))
    lines = [f'trap {code[f][0]:x} {t} {code[f][1]:x}' for t, f in traps.items()]
    lines += [f'at main poke {a:x} {n:x} {v & 0xffffffff:x}' for (a, n), v in zip(at, values)]
    lines += [f'at ring say {a:x} {n:x} {x}' for x, (a, n) in zip(say, at[len(names):])]
    ring, size = at[-1]
    lines += [f'at ring dump {ring:x} {size:x} {d}ring', f'at ring stop {(args.frames + 31) // 32:x}']
    frame = at[len(names) + 2]
    for t in list(traps)[2:]:
        lines += [f'at {t} say {frame[0]:x} {frame[1]:x} frame', f'at {t} regs', f'at {t} stop 1']
    return '\n'.join(lines) + '\n', args.extra


def watched_text(log, extra):
    """The emulator's log in the words of the debugger's output, which the rest of this file reads."""
    out, last, i = [], {}, 0
    for line in log.split('\n'):
        m = re.match(r'\d+ trap (\S+) pc=(\w+) lr=(\w+)(.*)', line)
        if m and m[1] == 'ring':
            last = dict(re.findall(r' (\S+)=(\d+)', m[4]))
            out.append('RING {} {} {} {}'.format(i, last['sBattleTickHudRingHead'], last['sBattleTickHudRingCount'],
                                                 last['gNdsBattlePlayablePacingPresentedFrames']))
            i += 1
        elif m and m[1] != 'main':
            out.append(f'FAULT {m[1]} pc={m[2]} lr={m[3]}{m[4]}')
    if last:
        out += [f'EXTRA {x}={last[x]}' for x in ['gNdsNativeFailureLabCount', 'gNdsTaskmanGeneralHeapFreeMin',
                                                 'gNdsAnimCacheMisses'] + extra]
        out.append('VBI ' + ' '.join(last[f'gNdsBattlePlayablePacingPresentIntervalBucket[{k}]'] for k in range(1, 6)))
    return '\n'.join(out) + '\n'


def watch(d, rom, elf, run, args):
    text, extra = watch_file(d, elf, run, args)
    with open(d + 'watch.txt', 'w') as f:
        f.write(text)
    if os.path.exists(d + 'watch.log'):
        os.remove(d + 'watch.log')
    env = dict(os.environ, MELONDS_WATCH=d + 'watch.txt', MELONDS_WATCH_LOG=d + 'watch.log', MELONDS_NO_2D='1')
    e = subprocess.Popen([d + 'melonDS.exe', rom], cwd=d, startupinfo=HIDE, env=env,
                         creationflags=subprocess.BELOW_NORMAL_PRIORITY_CLASS,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        e.wait(timeout=args.timeout)
    except subprocess.TimeoutExpired:
        pass
    finally:
        if e.poll() is None:
            e.kill()
        e.wait()
    for f in os.listdir(d):
        if re.fullmatch(r'ring\d+', f):
            os.replace(d + f, f'{d}{f}.bin')
    with open(d + 'watch.log') as f:
        out = watched_text(f.read(), extra)
    with open(d + 'run.out', 'w') as f:
        f.write(out)
    return out


def by_debugger(args):
    return bool(args.shots or args.gdb or script is not DEBUGGER_SCRIPT or not os.path.exists(WATCHING))


def need_rom(rom):
    """melonDS answers a missing ROM with a message box on the owner's screen, and a
    build deletes its ROM before it writes the new one: looked at before every start."""
    if not os.path.isfile(rom) or os.path.getsize(rom) < 1 << 20:
        raise RuntimeError(f'no ROM (is it being rebuilt?): {rom}')


def play(d, port, rom, elf, run, args):
    need_rom(rom)
    for f in os.listdir(d):
        if f.startswith('ring'):
            os.remove(d + f)
    if not by_debugger(args):
        return watch(d, rom, elf, run, args)
    if args.shots:
        shutil.rmtree(shot_dir(args, run), ignore_errors=True)
        os.makedirs(shot_dir(args, run))
    e = subprocess.Popen([d + 'melonDS.exe', rom], cwd=d, startupinfo=HIDE,
                         creationflags=subprocess.BELOW_NORMAL_PRIORITY_CLASS,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        for _ in range(240):
            if listening(port):
                break
            time.sleep(0.5)
        with open(d + 'run.gdb', 'w') as f:
            f.write(script(d, port, run, args, queued(elf)))
        p = subprocess.run([GDB, '-q', '-batch', '-x', d + 'run.gdb', elf], capture_output=True, text=True,
                           startupinfo=HIDE, timeout=args.timeout)
        with open(d + 'run.out', 'w') as f:
            f.write(p.stdout + p.stderr)
        return p.stdout
    finally:
        if e.poll() is None:
            e.kill()
        e.wait()


def develop(args, run):
    """The run's raw screens as PNGs. A frame the emulator did not write is said, not
    skipped: a comparison must not pass for want of a picture."""
    from PIL import Image
    missing = []
    for f in args.shots:
        raw = f'{shot_dir(args, run)}/f{f:04d}.raw'
        if not os.path.exists(raw) or os.path.getsize(raw) != 256 * 384 * 4:
            missing.append(f)
            continue
        with open(raw, 'rb') as pixels:
            Image.frombytes('RGB', (256, 384), pixels.read(), 'raw', 'BGRX').save(raw[:-3] + 'png')
        os.remove(raw)
    if missing:
        print(f'{run_name(args, run)} NO PICTURE of frames {missing}', flush=True)


def rows_of(d, text):
    rows = {}
    for m in re.finditer(r'RING (\d+) (\d+) (\d+) (\d+)', text):
        i, head, count, frame = map(int, m.groups())
        raw = open(f'{d}ring{i}.bin', 'rb').read()
        width = len(raw) // 4 // len(BUCKETS)
        a = struct.unpack(f'<{len(raw) // 4}I', raw)
        for j in range(min(count, width - 1) if count == width else count):
            slot = (head - 1 - j) % width
            rows.setdefault(frame - j, [a[b * width + slot] for b in range(len(BUCKETS))])
    return rows


def write_csv(path, rows, exe):
    work, hud = BUCKETS.index('WORK'), BUCKETS.index('HUD')
    emu = int(os.path.getmtime(exe))
    with open(path, 'w', newline='\n') as f:
        f.write('frame,' + ','.join(BUCKETS) + ',WORK-H,WRAPFIX,EMU\n')
        for x in sorted(rows):
            if x < 2:
                continue
            r = rows[x]
            fix = 0
            # A present whose timer read wrapped: ALL is 2^22 too large.
            over = r[0] - (1 << 22)
            if over >= 0 and round(over / 560190) >= 1 and \
                    abs(over / 560190 - round(over / 560190)) * 560190 < 4096:
                r = [v - (1 << 22) if (b < len(BUCKETS) - 7 and v >= 1 << 22) else v for b, v in enumerate(r)]
                fix = 1
            f.write(f'{x},' + ','.join(map(str, r)) + f',{r[work] - r[hud]},{fix},{emu}\n')


def quantile(v, p):
    v = sorted(v)
    return v[int(p * (len(v) - 1))] if v else 0


def summary(name, rows, text, seconds):
    body = [rows[x] for x in sorted(rows) if x >= 262]
    col = {b: [r[i] for r in body] for i, b in enumerate(BUCKETS)}
    draw = [m for m in col['MISC']]
    vbi = re.findall(r'VBI (.*)', text)
    fault = re.findall(r'FAULT.*', text)
    extra = ' '.join(re.findall(r'EXTRA (\S+)', text))
    return (f'{name:22} n {len(body):5}  WORK p50 {quantile(col["WORK"], .5):8} p95 {quantile(col["WORK"], .95):8}  '
            f'SRC p50 {quantile(col["SRC"], .5):7} p95 {quantile(col["SRC"], .95):7}  '
            f'MISC p50 {quantile(draw, .5):7} p95 {quantile(draw, .95):7}  '
            f'vbi1-5 {vbi[0] if vbi else "?"}  {extra} {" ".join(fault)} [{seconds:.0f}s]')


def load(path):
    with open(path) as f:
        return {int(r['frame']): r for r in csv.DictReader(f)}


def compare(out, base, tag):
    totals = []
    for f in sorted(os.listdir(out)):
        if not (f.startswith(tag + '-') and f.endswith('.csv')):
            continue
        run = f[len(tag) + 1:]
        if not os.path.exists(f'{out}/{base}-{run}'):
            continue
        a, b = load(f'{out}/{base}-{run}'), load(f'{out}/{f}')
        emus = {next(iter(rows.values())).get('EMU') for rows in (a, b) if rows}
        if len(emus) != 1:
            print(f'{run[:-4]}: {base} and {tag} ran on different emulator builds; run {base} again')
            continue
        both = [x for x in sorted(a) if x in b]
        same = [x for x in both if (a[x]['DGSA'], a[x]['DGSB']) == (b[x]['DGSA'], b[x]['DGSB'])]
        first = next((x for x in both if x not in set(same)), None)
        w = [(int(a[x]['WORK']), int(b[x]['WORK'])) for x in same if x >= 262]
        if not w:
            print(f'{run}: no common frames (first digest difference at {first})')
            continue
        d = [y - x for x, y in w]
        p95 = quantile([y for _, y in w], .95) - quantile([x for x, _ in w], .95)
        totals.append((statistics.median(d), statistics.mean(d), p95, 100 * statistics.median(d) / statistics.median([x for x, _ in w])))
        print(f'{run[:-4]:22} P50 {quantile([x for x, _ in w], .5):8} P95 {quantile([x for x, _ in w], .95):8}  '
              f'paired median {statistics.median(d):+9.0f}  mean {statistics.mean(d):+9.0f}  P95 {p95:+8}  '
              f'state equal {100 * len(same) / len(both):.1f}%' + (f' FIRST DIFF @{first}' if first else ''))
    if totals:
        m = [statistics.mean(c) for c in zip(*totals)]
        print(f'AVERAGE  paired median {m[0]:+.0f} ({m[3]:+.2f}%)  mean {m[1]:+.0f}  P95 {m[2]:+.0f}')


def compare_shots(out, base, tag):
    """Each picture of TAG against BASE's: the pixels that differ, by screen, and a
    side-by-side (base, new, the difference in white) of each pair that does."""
    from PIL import Image, ImageChops
    root = f'{out}/shots'
    if not os.path.isdir(root):
        return
    for run in sorted(os.listdir(root)):
        if not run.startswith(tag + '-') or not os.path.isdir(f'{root}/{base}-{run[len(tag) + 1:]}'):
            continue
        old, new, line = f'{root}/{base}-{run[len(tag) + 1:]}', f'{root}/{run}', []
        for f in sorted(os.listdir(new)):
            if not re.fullmatch(r'f\d+\.png', f) or not os.path.exists(f'{old}/{f}'):
                continue
            a, b = Image.open(f'{old}/{f}').convert('RGB'), Image.open(f'{new}/{f}').convert('RGB')
            d = ImageChops.difference(a, b)
            mask = d.convert('L').point(lambda v: 255 if v else 0)
            top = sum(1 for v in mask.crop((0, 0, 256, 192)).tobytes() if v)
            low = sum(1 for v in mask.crop((0, 192, 256, 384)).tobytes() if v)
            line.append(f'{f[1:-4]}:{top}/{low} (max {max(m[1] for m in d.getextrema())})')
            if top or low:
                sheet = Image.new('RGB', (256 * 3 + 16, 384), (255, 0, 255))
                for i, im in enumerate((a, b, mask.convert('RGB'))):
                    sheet.paste(im, (264 * i, 0))
                sheet.save(f'{new}/diff-{f}')
        print(f'{run}: pixels that differ, top/bottom screen: ' + ', '.join(line))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('build')
    p.add_argument('tag')
    p.add_argument('runs')
    p.add_argument('--frames', type=int, default=960)
    p.add_argument('--set', action='append', default=[])
    p.add_argument('--extra', action='append', default=[])
    p.add_argument('--shots', type=lambda v: [int(x) for x in v.split(',') if x], default=[])
    p.add_argument('--gdb', action='store_true')
    p.add_argument('--jobs', type=int, default=2)
    p.add_argument('--out', default=f'{LAB}/builds/bench')
    p.add_argument('--timeout', type=int, default=1500)
    p.add_argument('--compare', default='')
    args = p.parse_args()
    os.makedirs(args.out, exist_ok=True)
    if args.runs != '-':
        d = build_dir(args.build)
        rom, elf = f'{d}/{TARGET}.nds', f'{d}/{TARGET}.elf'
        for path in (rom, elf):
            # melonDS runs in a folder of its own, and shows a message box for a
            # ROM it does not find.
            if not (os.path.isabs(path) and os.path.isfile(path)):
                sys.exit(f'bench.py: {path} is not there (BUILD: a name under builds/, or a whole path)')
        queue = [r.split(':') for r in args.runs.split(',')]
        lock = threading.Lock()

        def worker():
            while True:
                with lock:
                    if not queue:
                        return
                    run = queue.pop(0)
                name = run_name(args, run)
                with emulator_slot() as place:
                    t0 = time.time()
                    port = 4960 + 4 * place
                    slow = by_debugger(args)
                    folder = emulator(place, port, PATCHED if slow else WATCHING, gdb=slow)
                    try:
                        text = play(folder, port, rom, elf, run, args)
                    except subprocess.TimeoutExpired:
                        print(f'{name} TIMEOUT', flush=True)
                        continue
                    rows = rows_of(folder, text)
                    develop(args, run)
                write_csv(f'{args.out}/{name}.csv', rows, PATCHED if slow else WATCHING)
                print(summary(name, rows, text, time.time() - t0), flush=True)

        threads = [threading.Thread(target=worker) for _ in range(max(1, args.jobs))]
        for t in threads:
            t.start()
        for t in threads:
            t.join()
    if args.compare:
        compare(args.out, args.compare, args.tag)
        compare_shots(args.out, args.compare, args.tag)


if __name__ == '__main__':
    main()
