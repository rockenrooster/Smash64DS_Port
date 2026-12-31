"""The build gets the Remix sources from the project's forks when their owners' repositories are gone.

Runs build.ps1's own functions and its step 2 on small local repositories: no network, no ROM."""
import json
import os
import re
import shutil
import subprocess
from pathlib import Path

import pytest

REPO = Path(__file__).resolve().parents[2]
PINS = json.loads((REPO / 'scripts/release/pins.json').read_text(encoding='utf-8'))
PATHS = list(PINS['submodules'])

pytestmark = pytest.mark.skipif(os.name != 'nt' or not shutil.which('pwsh'), reason='build.ps1 needs Windows and PowerShell 7')

HARNESS = r'''
param($Build, $Repo, $PinsFile, $Git)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$ast = [Management.Automation.Language.Parser]::ParseFile($Build, [ref]$null, [ref]$null)
foreach ($f in $ast.FindAll({ param($n) $n -is [Management.Automation.Language.FunctionDefinitionAst] }, $false)) {
    if ($f.Name -ne 'Write-Host') { . ([scriptblock]::Create($f.Extent.Text)) }
}
$Logs = Join-Path $Repo 'builds\release-logs'
New-Item -ItemType Directory -Force $Logs | Out-Null
$Clock = [Diagnostics.Stopwatch]::StartNew()
$Pins = Get-Content -LiteralPath $PinsFile -Raw | ConvertFrom-Json -AsHashtable
$clones = Start-SourceClones $Git
$text = Get-Content -LiteralPath $Build -Raw
$from = $text.IndexOf('# -- 2. sources'); $to = $text.IndexOf('# -- 3. from the N64 ROM')
if ($from -lt 0 -or $to -lt $from) { throw 'build.ps1 has no step 2 where this test looks for it' }
. ([scriptblock]::Create($text.Substring($from, $to - $from)))
'''


def git(*args, cwd=None):
    r = subprocess.run(['git', '-c', 'user.name=t', '-c', 'user.email=t@example.invalid', '-c', 'commit.gpgsign=false',
                        *map(str, args)], cwd=cwd, capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    return r.stdout.strip()


class World:
    """Two sources, each with an owner's repository and the project's fork, and a checkout or a ZIP download."""

    def __init__(self, tmp):
        self.tmp, self.repo = tmp, tmp / 'game'
        self.pins = {'submodules': {}, 'submodule_urls': {}, 'submodule_mirrors': {}}
        for path in PATHS:
            owner, fork = self.owner(path), tmp / 'fork' / Path(path).name
            git('init', '-q', '-b', 'main', owner)
            for text in ('old', 'pinned'):
                (owner / 'file.txt').write_text(text)
                git('add', '.', cwd=owner)
                git('commit', '-q', '-m', text, cwd=owner)
            git('clone', '-q', '--bare', owner, fork)
            self.pins['submodules'][path] = git('rev-parse', 'HEAD', cwd=owner)
            self.pins['submodule_urls'][path] = owner.as_uri()
            self.pins['submodule_mirrors'][path] = fork.as_uri()

    def owner(self, path):
        return self.tmp / 'owner' / Path(path).name

    def checkout(self):
        git('init', '-q', '-b', 'main', self.repo)
        text = ''
        for path, pin in self.pins['submodules'].items():
            text += f'[submodule "{path}"]\n\tpath = {path}\n\turl = {self.pins["submodule_urls"][path]}\n'
            git('update-index', '--add', '--cacheinfo', f'160000,{pin},{path}', cwd=self.repo)
        (self.repo / '.gitmodules').write_text(text)

    def zip(self):
        self.repo.mkdir()

    def gone(self, path):
        self.owner(path).rename(self.tmp / ('gone-' + Path(path).name))

    def rewritten(self, path):
        """The owner's repository answers but its history no longer has the pinned commit."""
        owner = self.owner(path)
        self.gone(path)
        git('init', '-q', '-b', 'main', owner)
        (owner / 'file.txt').write_text('another history')
        git('add', '.', cwd=owner)
        git('commit', '-q', '-m', 'new', cwd=owner)

    def build(self):
        script, pins = self.tmp / 'harness.ps1', self.tmp / 'pins.json'
        script.write_text(HARNESS, encoding='utf-8')
        pins.write_text(json.dumps(self.pins), encoding='utf-8')
        # Git refuses submodules from a folder unless it is told otherwise.
        env = dict(os.environ, GIT_CONFIG_COUNT='1', GIT_CONFIG_KEY_0='protocol.file.allow', GIT_CONFIG_VALUE_0='always',
                   GIT_TERMINAL_PROMPT='0')
        r = subprocess.run(['pwsh', '-NoProfile', '-File', script, REPO / 'build.ps1', self.repo, pins, shutil.which('git')],
                           env=env, capture_output=True, text=True, timeout=300)
        return r.returncode, r.stdout + r.stderr

    def check(self):
        code, said = self.build()
        assert code == 0, said
        for path, pin in self.pins['submodules'].items():
            assert git('rev-parse', 'HEAD', cwd=self.repo / path) == pin
            assert (self.repo / path / 'file.txt').read_text() == 'pinned'
        return said


@pytest.fixture
def world(tmp_path):
    return World(tmp_path)


def test_every_source_has_a_fork_of_the_project():
    assert set(PINS['submodule_mirrors']) == set(PINS['submodule_urls']) == set(PATHS)
    for path in PATHS:
        mirror, owner = PINS['submodule_mirrors'][path], PINS['submodule_urls'][path]
        assert re.fullmatch(r'https://github\.com/rockenrooster/[\w-]+\.git', mirror)
        assert mirror.rsplit('/', 1)[1] == owner.rsplit('/', 1)[1]


@pytest.mark.parametrize('kind', ['checkout', 'zip'])
def test_the_owners_repositories_come_first(world, kind):
    getattr(world, kind)()
    assert 'using' not in world.check()


@pytest.mark.parametrize('loss', ['gone', 'rewritten'])
@pytest.mark.parametrize('kind', ['checkout', 'zip'])
def test_a_lost_source_comes_from_the_fork(world, kind, loss):
    getattr(world, kind)()
    getattr(world, loss)(PATHS[0])
    assert world.check().count('using') == 1


@pytest.mark.parametrize('kind', ['checkout', 'zip'])
def test_both_lost(world, kind):
    getattr(world, kind)()
    for path in PATHS:
        world.gone(path)
    assert world.check().count('using') == 2


def test_a_clone_that_failed_on_one_source_gets_the_files_of_the_other(world):
    world.checkout()
    world.gone(PATHS[0])
    r = subprocess.run(['git', '-c', 'protocol.file.allow=always', 'submodule', 'update', '--init'], cwd=world.repo,
                       capture_output=True, text=True)
    assert r.returncode != 0
    left = world.repo / PATHS[1]
    assert (left / '.git').exists() and not (left / 'file.txt').exists()
    assert world.check().count('using') == 1


def test_an_older_checkout_gets_the_pinned_commit_from_the_fork(world):
    world.checkout()
    path = PATHS[0]
    git('clone', '-q', world.owner(path), world.repo / path)
    git('checkout', '-q', 'HEAD~1', cwd=world.repo / path)
    git('update-ref', '-d', 'refs/heads/main', cwd=world.repo / path)
    git('update-ref', '-d', 'refs/remotes/origin/HEAD', cwd=world.repo / path)
    git('update-ref', '-d', 'refs/remotes/origin/main', cwd=world.repo / path)
    git('reflog', 'expire', '--expire=now', '--all', cwd=world.repo / path)
    git('gc', '-q', '--prune=now', cwd=world.repo / path)
    world.gone(path)
    assert world.check().count('using') == 1


@pytest.mark.parametrize('kind', ['checkout', 'zip'])
def test_the_build_stops_when_the_fork_is_gone_too(world, kind):
    getattr(world, kind)()
    world.gone(PATHS[0])
    (world.tmp / 'fork').rename(world.tmp / 'gone-forks')
    code, said = world.build()
    assert code != 0 and 'BUILD STOPPED' in said
