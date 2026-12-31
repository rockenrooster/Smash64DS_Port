"""devkitPro's packages come from the project's release when the original servers do not have them, or have others.

Runs toolchain.ps1's own download step with a stand-in for pacman and a web server on this PC: no network."""
import functools
import hashlib
import http.server
import json
import os
import re
import shutil
import subprocess
import threading
from pathlib import Path

import pytest

REPO = Path(__file__).resolve().parents[2]
TOOLCHAIN = json.loads((REPO / 'scripts/release/pins.json').read_text(encoding='utf-8'))['toolchain']
FILES = ['one-1-any.pkg.tar.zst', 'two-2-any.pkg.tar.zst', 'three-3-x86_64.pkg.tar.zst']

needs_windows = pytest.mark.skipif(os.name != 'nt' or not shutil.which('pwsh'), reason='toolchain.ps1 needs Windows and PowerShell 7')

HARNESS = r'''
param($Script, $PinsFile, $Origin, $Cache)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
. $Script
function Stop-Build([string]$Text) { Write-Host "BUILD STOPPED: $Text"; exit 1 }
function Get-Sha256([string]$Path) { (Get-FileHash -Algorithm SHA256 -LiteralPath $Path).Hash.ToLowerInvariant() }
function Start-Sleep { }
function Invoke-WebRequest($Uri, $OutFile, $MaximumRetryCount, $RetryIntervalSec) {
    Microsoft.PowerShell.Utility\Invoke-WebRequest -Uri $Uri -OutFile $OutFile
}
# pacman: what the original servers have goes into the cache; it fails when they lack one,
# and a failure ends the build at once unless the caller said it may.
function Invoke-S64Msys([string]$Name, [string]$Root, [string]$Command, [switch]$MayFail) {
    Write-Host 'PACMAN'
    Get-ChildItem -LiteralPath $Origin | Copy-Item -Destination $Cache
    foreach ($p in $Pins.packages) {
        if ($Command -notlike "* $($p.url)*") { throw "pacman was not asked for $($p.url)" }
        if (-not (Test-Path -LiteralPath (Join-Path $Origin $p.file))) {
            if ($MayFail) { return }
            Stop-Build "$Name failed"
        }
    }
}
$Pins = Get-Content -LiteralPath $PinsFile -Raw | ConvertFrom-Json -AsHashtable
Save-S64Packages $Pins 'root' $Cache
'''


class Handler(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *args):
        self.server.asked.append(self.path.lstrip('/'))


class World:
    def __init__(self, tmp):
        self.tmp, self.origin, self.mirror, self.cache = tmp, tmp / 'origin', tmp / 'mirror', tmp / 'cache'
        for folder in (self.origin, self.mirror, self.cache):
            folder.mkdir()
        self.text = {f: f'the bytes of {f}'.encode() for f in FILES}
        for f, data in self.text.items():
            (self.origin / f).write_bytes(data)
            (self.mirror / f).write_bytes(data)
        self.server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), functools.partial(Handler, directory=str(self.mirror)))
        self.server.asked = []
        threading.Thread(target=self.server.serve_forever, daemon=True).start()

    def run(self):
        pins = {'packages_mb': 1, 'packages_mirror': f'http://127.0.0.1:{self.server.server_port}', 'packages': [
            {'file': f, 'url': f'https://origin.invalid/{f}', 'sha256': hashlib.sha256(data).hexdigest()} for f, data in self.text.items()]}
        script, file = self.tmp / 'harness.ps1', self.tmp / 'pins.json'
        script.write_text(HARNESS, encoding='utf-8')
        file.write_text(json.dumps(pins), encoding='utf-8')
        r = subprocess.run(['pwsh', '-NoProfile', '-File', script, REPO / 'scripts/release/toolchain.ps1', file, self.origin, self.cache],
                           capture_output=True, text=True, timeout=120)
        return r.returncode, r.stdout + r.stderr

    def check(self, asked):
        code, said = self.run()
        assert code == 0, said
        assert {f: (self.cache / f).read_bytes() for f in FILES} == self.text
        assert sorted(self.server.asked) == sorted(asked)
        return said


@pytest.fixture
def world(tmp_path):
    w = World(tmp_path)
    yield w
    w.server.shutdown()
    w.server.server_close()


def test_the_release_is_this_projects_and_its_file_names_survive_github():
    assert re.fullmatch(r'https://github\.com/rockenrooster/Smash64DS_Port/releases/download/[\w.-]+', TOOLCHAIN['packages_mirror'])
    for p in TOOLCHAIN['packages']:
        assert re.fullmatch(r'[\w.-]+', p['file']), 'GitHub renames an asset with other characters'
        assert p['url'].endswith('/' + p['file'])


@needs_windows
def test_the_original_servers_come_first(world):
    assert world.check([]).count('PACMAN') == 1


@needs_windows
def test_a_package_they_dropped_comes_from_the_release(world):
    (world.origin / FILES[1]).unlink()
    world.check([FILES[1]])


@needs_windows
def test_a_package_they_changed_comes_from_the_release(world):
    (world.origin / FILES[2]).write_bytes(b'rebuilt under the same name')
    world.check([FILES[2]])


@needs_windows
def test_all_come_from_the_release_when_the_servers_are_gone(world):
    for f in FILES:
        (world.origin / f).unlink()
    world.check(FILES)


@needs_windows
@pytest.mark.parametrize('loss', ['missing', 'changed'])
def test_the_build_stops_when_the_release_cannot_help(world, loss):
    (world.origin / FILES[0]).unlink()
    if loss == 'missing':
        (world.mirror / FILES[0]).unlink()
    else:
        (world.mirror / FILES[0]).write_bytes(b'something else')
    code, said = world.run()
    assert code != 0 and 'BUILD STOPPED' in said and FILES[0] in said
    assert not (world.cache / FILES[0]).exists()
