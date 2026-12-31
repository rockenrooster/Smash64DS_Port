"""What GitHub runs on every push (.github/workflows/static-checks.yml), here in some seconds:

  python scripts/tools/ci_checks.py

Only what a bare checkout can answer, without a ROM, the files made from it, or devkitARM. The rest of the tests is
run_host_tests.py, on a PC that has built the game. Needs pytest."""
import concurrent.futures
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
CHECKS = [[sys.executable, '-B', *x.split()] for x in (
    # Nothing of Nintendo's in the repository.
    'scripts/release/leak_audit.py',
    # The sources against each other.
    'scripts/check-decomp-header-mirror.py',
    'scripts/check-untracked-dependencies.py',
    'scripts/check-audio-ordinals.py',
    'scripts/check_anim_null_guard.py',
    'scripts/check_ftanim_opcode_surface.py',
    'scripts/check_ftanim_dense_layout.py',
    'scripts/check_ftanim_transcribe.py',
    # Rewritten arithmetic against the original's.
    'scripts/check_cubic_error_bound.py',
    'scripts/check_sprite_lerp_exact.py',
    'scripts/check_ftanim_target_exact.py',
    'scripts/check_mp_floor_crossing_exact.py',
    'scripts/check_mp_line_extent_reject_exact.py',
    # The build's second addresses, for devkitPro's packages and the Remix sources.
    '-m pytest -q -p no:cacheprovider scripts/release/test_package_mirror.py',
    '-m pytest -q -p no:cacheprovider scripts/release/test_source_mirrors.py',
    # The release test's own logic.
    '-m pytest -q -p no:cacheprovider scripts/tools/longtest',
)] + [['pwsh', '-NoProfile', '-File', 'scripts/clean-generated.ps1', '-DryRun']]


def run(command):
    r = subprocess.run(command, cwd=REPO, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace')
    return r.returncode, r.stdout


def main():
    bad = 0
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        for command, (code, said) in zip(CHECKS, pool.map(run, CHECKS)):
            name = ' '.join(x for x in command[1:] if not x.startswith('-'))
            print(f"{'ok  ' if code == 0 else 'FAIL'} {name}", flush=True)
            if code:
                bad += 1
                print('\n'.join('     ' + x for x in said.strip().split('\n')[-40:]), flush=True)
    print(f'{len(CHECKS) - bad} of {len(CHECKS)} checks passed')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
