"""The tests that read what a change touches, and only those: for while one works. The whole suite
(run_host_tests.py) and the long runs belong before a release on dev (owner, 2026-12-25).

usage: python scripts/tools/quick_tests.py [BASE] [--list] [--workers N] [--timeout S]

BASE is what the working tree is compared with: HEAD (the default) for work not committed yet, HEAD~3, work/next, a
commit. Files that git does not know yet count as well. A test is taken
  - when it is itself among the changed files;
  - when it names a changed file, or a source that includes a changed header or fragment (a header that more than a
    dozen sources include says nothing, and is reported instead);
  - when it uses a changed module of scripts/, directly or through another.
Exit 0 when nothing failed, 1 when something did, 2 when no test reads the change: then look at it on a screen."""
import argparse
import concurrent.futures as cf
import re
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from run_host_tests import REPO, run, tracked_tests  # noqa: E402

WIDE = 12       # sources that include one header, or changed files one helper may name, before it says nothing


def git(*args):
    return subprocess.run(['git', *args], cwd=REPO, capture_output=True, text=True, check=True).stdout.split('\n')


def changed(base):
    new = [f for f in git('ls-files', '--others', '--exclude-standard', '--', 'src', 'include', 'scripts', 'mk') if f]
    return sorted({f for f in git('diff', '--name-only', base) if f} | set(new))


def read(path):
    return (REPO / path).read_text(encoding='utf-8', errors='replace') if (REPO / path).exists() else ''


def select(files):
    """({test: why}, [headers too wide to say anything])"""
    names, wide = {Path(f).name: f for f in files if not f.startswith('docs/')}, []
    for f in files:
        if Path(f).suffix in ('.h', '.inc'):
            users = [u for u in git('grep', '-l', '-F', Path(f).name, '--', 'src', 'include') if u and u != f] if (REPO / f).exists() else []
            if len(users) > WIDE:
                wide.append((f, len(users)))
            else:
                names.update({Path(u).name: f'{f} in {Path(u).name}' for u in users if Path(u).name not in names})
    modules = {Path(m).stem: m for m in git('ls-files', 'scripts/*.py', 'scripts/**/*.py') if m and '/test_' not in m}
    uses = {}       # a module of scripts/ -> those it uses, itself included

    def closure(stem, seen):
        for other in set(re.findall(r'^\s*(?:from|import)\s+([\w]+)', read(modules[stem]), re.M)) & modules.keys() - seen:
            closure(other, seen | {other})
            seen.add(other)
        return seen

    word = re.compile(r'[\w.-]+')
    why = {}
    for test in sorted({t for t in {*tracked_tests(), *files} if re.match(r'scripts/(.*/)?test_\w+\.py$', t)}):
        text = read(test)
        said = set(word.findall(text)) & names.keys()
        if test in files:
            why[test] = 'changed itself'
        elif said:
            why[test] = 'names ' + ', '.join(sorted(names[s] for s in said)[:3])
        else:
            named = {Path(w).stem for w in word.findall(text)} & modules.keys()
            for stem in named:
                uses.setdefault(stem, closure(stem, {stem}))
            hit = sorted({s for stem in named for s in uses[stem] if modules[s] in files})
            if hit:
                why[test] = 'uses ' + ', '.join(hit[:3])
    return why, wide


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('base', nargs='?', default='HEAD')
    ap.add_argument('--list', action='store_true')
    ap.add_argument('--workers', type=int, default=8)
    ap.add_argument('--timeout', type=int, default=900)
    a = ap.parse_args()
    files, t0 = changed(a.base), time.time()
    why, wide = select(files)
    print(f'{len(files)} files changed against {a.base}, {len(why)} of {len(tracked_tests())} test files read them')
    for f, n in wide:
        print(f'  {f}: {n} sources include it, so the choice does not go by it')
    if a.list or not why:
        print('\n'.join(f'  {t}: {w}' for t, w in why.items()) or '  no test reads this change')
        return 0 if a.list else 2
    bad = 0
    with cf.ThreadPoolExecutor(a.workers) as ex:
        for path, passed, failed, errors, seconds, late, ids in ex.map(lambda t: run(t, a.timeout), why):
            wrong = failed or errors or late
            bad += 1 if wrong else 0
            print(f"{'FAIL' if wrong else 'ok  '} {path}: {passed} passed" + (f', {failed} failed, {errors} errors' if wrong else '') +
                  (', out of time' if late else '') + f', {seconds:.0f} s  ({why[path]})', flush=True)
            for i in ids:
                print(f'       {i}')
    print(f"{'NOT CLEAN: ' + str(bad) + ' files' if bad else 'clean'}, {time.time() - t0:.0f} s")
    return 1 if bad else 0


if __name__ == '__main__':
    raise SystemExit(main())
