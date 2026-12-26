"""What the long tests share: a list for the emulator that watches the game itself (../watch/README.md), its run, its log."""
import bisect
import os
import re
import shutil
import struct
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import bench

NM = 'C:/devkitPro/devkitARM/bin/arm-none-eabi-nm.exe'
OUT = f'{bench.LAB}/builds/longtest'
EXCEPTIONS = {0x10: 'user', 0x12: 'interrupt', 0x13: 'supervisor', 0x1f: 'system'}


def rom_of(build):
    """(ROM, ELF) of a build folder: a path, or a name under builds/ of this tree or of the main checkout."""
    for folder in (build, f'{bench.LAB}/builds/{build}', f'{bench.MAIN}/builds/{build}'):
        for name in ('smash64ds', bench.TARGET):
            rom = f'{folder}/{name}.nds'
            if os.path.exists(rom):
                return os.path.abspath(rom).replace('\\', '/'), os.path.abspath(rom)[:-3].replace('\\', '/') + 'elf'
    sys.exit(f'no ROM in {build}')


class Program:
    """An ELF: its functions by name and by address, and what stands at an address."""

    def __init__(self, elf):
        self.elf = elf
        with open(elf, 'rb') as f:
            self.data = f.read()
        at, (size, count) = struct.unpack_from('<I', self.data, 32)[0], struct.unpack_from('<HH', self.data, 46)
        self.sections = [s for s in (struct.unpack_from('<10I', self.data, at + size * i) for i in range(count))
                         if s[1] == 1 and s[2] & 2]
        out = subprocess.run([NM, '-n', '--defined-only', elf], capture_output=True, text=True,
                             startupinfo=bench.HIDE).stdout
        every = [(int(a, 16), n) for a, k, n in re.findall(r'^(\w+) (\w) (\S+)$', out, re.M)]
        code = sorted((a, n) for a, n in every if self.read(a, 2) and n[0] != '$')
        self.names, self.starts, self.called = {n for _, n in every}, [a for a, _ in code], [n for _, n in code]

    def read(self, address, size):
        for s in self.sections:
            if s[3] <= address and address + size <= s[3] + s[5]:
                return self.data[s[4] + address - s[3]:s[4] + address - s[3] + size]
        return b''

    def name(self, address):
        i = bisect.bisect_right(self.starts, address & ~1) - 1
        return f'{self.called[i]}+{(address & ~1) - self.starts[i]:#x}' if i >= 0 else f'{address:#x}'

    def way(self, words):
        """The callers whose return addresses are among a stack's words: what stands before one of them is a call."""
        found = []
        for w in words:
            code = self.read((w & ~1) - 4, 4)
            if len(code) < 4:
                continue
            (first, second), whole = struct.unpack('<HH', code), struct.unpack('<I', code)[0]
            thumb = w & 1 and ((first >> 11 == 30 and second >> 11 in (29, 31)) or second & 0xff87 == 0x4780)
            arm = not w & 3 and (whole >> 24 == 0xeb or whole & 0x0ffffff0 == 0x012fff30)
            if thumb or arm:
                found.append(self.name(w - 1))
        return found


class Watch:
    """The list. Values are named as C names them (`p->field` too), and gdb finds all of them in one call."""

    def __init__(self, program):
        self.program, self.items, self.asked = program, [], {}

    def ask(self, expression):
        return self.asked.setdefault(expression, len(self.asked))

    def trap(self, name, function, say=(), poke=(), regs=False, stop=0, after=''):
        """At a function's first instruction: SAY {label: value}, POKE {variable: number}, the registers and the stack."""
        self.items.append(('trap', name, function))
        if after:
            self.items.append(('line', f'at {name} after {after}'))
        self.items += [('say', name, self.ask(x), label) for label, x in dict(say).items()]
        self.items += [('poke', name, self.ask(x), value) for x, value in dict(poke).items()]
        if regs:
            self.items.append(('line', f'at {name} regs'))
        if stop:
            self.items.append(('line', f'at {name} stop {stop:x}'))

    def faults(self, say):
        """What must never happen, each with the way there; the run ends with it."""
        for name, function in (('fault', '__excpt_entry'), ('memory', 'ndsSyMallocOverflowHalt'),
                               ('sound', 'ndsAudioStorageInitHalt')):
            self.trap(name, function, say, regs=True, stop=1)

    def add(self, word, expression, last):
        self.items.append((word, self.ask(expression), last))

    def line(self, text):
        self.items.append(('line', text))

    def places(self):
        """{number of the expression: (pointer or None, address or offset, bytes)}"""
        ask = []
        for x in self.asked:
            if '->' in x:
                p, field = x.split('->', 1)
                field = f'((__typeof__({p}))0)->{field}'
                ask.append(f'printf "%x %x %d\\n",(unsigned)&({p}),(unsigned)&({field}),sizeof({field})')
            else:
                ask.append(f'printf "- %x %d\\n",(unsigned)&({x}),sizeof({x})')
        out = subprocess.run([bench.GDB, '-q', '-batch', *[a for q in ask for a in ('-ex', q)], self.program.elf],
                             capture_output=True, text=True, startupinfo=bench.HIDE)
        got = re.findall(r'^(-|[0-9a-f]+) ([0-9a-f]+) (\d+)$', out.stdout, re.M)
        if len(got) != len(ask) or any(size not in ('1', '2', '4') for _, _, size in got):
            raise RuntimeError(f'gdb does not know one of {list(self.asked)}: {out.stderr[-400:]}')
        return [(None if p == '-' else int(p, 16), int(a, 16), int(z)) for p, a, z in got]

    def text(self):
        at = self.places()
        code = bench.functions(self.program.elf, {i[2] for i in self.items if i[0] == 'trap'})
        lines = []
        for i in self.items:
            if i[0] == 'line':
                lines.append(i[1])
            elif i[0] == 'trap':
                lines.append(f'trap {code[i[2]][0]:x} {i[1]} {code[i[2]][1]:x}')
            else:
                pointer, address, size = at[i[2] if i[0] in ('say', 'poke') else i[1]]
                last = i[3] if i[0] in ('say', 'poke') else i[2]
                last = last if isinstance(last, str) else f'{last & 0xffffffff:x}'
                where = f'{address:x} {size:x} {last}'
                if i[0] in ('say', 'poke'):
                    lines.append(f'at {i[1]} {i[0]}' + (f'via {pointer:x} ' if pointer else ' ') + where)
                elif pointer:
                    raise RuntimeError(f'{i[0]} cannot follow a pointer')
                else:
                    lines.append(f'{i[0]} {where}')
        return '\n'.join(lines) + '\n'


class Event:
    """A line of the log: what (a trap's name, a watched label, `every`, `bytes`), in which refresh, and its numbers."""

    def __init__(self, line):
        words = line.split(' ')
        self.frame, self.what, self.stack = int(words[0]), words[1], []
        if self.what in ('trap', 'unlaid'):
            self.what = words[2] if self.what == 'trap' else 'unlaid ' + words[2]
        elif len(words) > 2 and words[2].isdigit():
            self.value = int(words[2])
        if ' stack ' in line:
            line, stack = line.split(' stack ', 1)
            self.stack = [int(x, 16) for x in stack.split()]
        self.at = {k: int(v, 16 if len(v) == 8 or k in ('mode', 'val', 'was') else 10)
                   for k, v in re.findall(r' (\w+)=(\w+)', line)}

    def where(self, program):
        """A fault in words: the instruction, the mode it ran in, and the callers."""
        a = self.at
        if self.what == 'fault':
            head = f"near {program.name(a['lr'] - 8)} ({a['lr'] - 8:#x}, {EXCEPTIONS.get(a['mode'], hex(a['mode']))} mode)"
            return head + ' <- ' + ' <- '.join([program.name(a['ra']), *program.way(self.stack)][:9])
        return ' <- '.join([program.name(a['lr'] - 1), *program.way(self.stack)][:9])


def events(path):
    """The whole lines of a log that may still be written."""
    try:
        with open(path, errors='replace') as f:
            text = f.read()
    except FileNotFoundError:
        return []
    return [Event(x) for x in text[:text.rfind('\n') + 1].split('\n') if re.match(r'\d+ \S', x)]


def emulate(rom, text, logs, timeout, until=None, consoles=1, linger=0):
    """One emulator plays ROM on so many consoles with a watch list, until each is done, UNTIL(events) of the first says
    so (and LINGER seconds more), or TIMEOUT seconds have passed. Gives (seconds, whether UNTIL said so). LOGS are the
    consoles' files."""
    os.makedirs(os.path.dirname(logs[0]), exist_ok=True)
    with bench.emulator_slot() as place:
        bench.need_rom(rom)
        d = bench.emulator(place, 4960 + 4 * place, bench.WATCHING, gdb=False)
        env = dict(os.environ, MELONDS_WATCH=d + 'watch#.txt', MELONDS_WATCH_LOG=d + 'watch#.log', MELONDS_NO_2D='1')
        own = [f'{d}watch{i}.log' for i in range(consoles)]
        for i in range(consoles):
            with open(f'{d}watch{i}.txt', 'w') as f:
                f.write(text)
            if os.path.exists(own[i]):
                os.remove(own[i])
        if consoles > 1:        # the settings of the first console for all: no sound, no debugger
            env['MELONDS_MP_INSTANCES'], env['MELONDS_NO_ACTIVATE'] = str(consoles), '1'
            with open(d + 'melonDS.toml', encoding='utf-8') as f:
                t = f.read()
            first = ''.join(re.findall(r'(?ms)^\[Instance0\b.*?(?=^\[(?!Instance0\b)|\Z)', t))
            t = re.sub(r'(?ms)^\[Instance[1-9]\b.*?(?=^\[(?!Instance[1-9]\b)|\Z)', '', t)
            with open(d + 'melonDS.toml', 'w', encoding='utf-8') as f:
                f.write(t + ''.join('\n' + first.replace('[Instance0', f'[Instance{i}').replace(
                    'Username = "melonDS"', f'Username = "melonDS{i + 1}"') for i in range(1, consoles)))
        begun, seen, over = time.time(), 0, False
        e = subprocess.Popen([d + 'melonDS.exe', rom], cwd=d, startupinfo=bench.HIDE, env=env,
                             creationflags=subprocess.BELOW_NORMAL_PRIORITY_CLASS,
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            while e.poll() is None and time.time() - begun < timeout and not over:
                time.sleep(0.5)
                bench.hide_windows(e.pid)
                size = os.path.getsize(own[0]) if os.path.exists(own[0]) else 0
                if until and size != seen:
                    seen, over = size, until(events(own[0]))
            if over and e.poll() is None:
                time.sleep(linger)
        finally:
            if e.poll() is None:
                e.kill()
            e.wait()
        seconds = time.time() - begun
        for i in range(consoles):
            if os.path.exists(own[i]):
                shutil.copyfile(own[i], logs[i])
            elif os.path.exists(logs[i]):
                os.remove(logs[i])
            card = f'{d}storage/dldi.bin.{i + 1}'       # the other consoles' cards, as large as the ROM
            for f in (card, card + '.idx'):
                if i and os.path.exists(f):
                    bench.patiently(os.remove, f)
    return seconds, over


def started(rom, log):
    """The log's events, if the console started and every trap found its place."""
    ev = events(log)
    if not any(x.what == 'main' for x in ev):
        raise RuntimeError(f'{rom} did not start: {log}')
    lost = [x.what for x in ev if x.what.startswith('unlaid')]
    if lost:
        raise RuntimeError(f'the emulator found no place for these traps, so nothing watches there: {lost}')
    return ev


def play(rom, text, log, timeout, until=None, linger=0):
    """One console: (events, seconds it ran, whether it came to its end)."""
    seconds, over = emulate(rom, text, [log], timeout, until, linger=linger)
    ev = started(rom, log)
    return ev, seconds, over or any(x.what == 'over' for x in ev)


def linked(rom, text, log, consoles, timeout):
    """Linked consoles, each with the same list; # in LOG is the console's number: ([events], seconds)."""
    logs = [log.replace('#', str(i)) for i in range(consoles)]
    seconds, _ = emulate(rom, text, logs, timeout, consoles=consoles)
    return [started(rom, x) for x in logs], seconds
