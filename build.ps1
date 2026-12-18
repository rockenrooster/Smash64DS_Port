#Requires -Version 7.2
<#
.SYNOPSIS
Builds Smash64DS from your own game dumps (docs/RELEASE/RELEASE_STATUS.md).

.DESCRIPTION
Version A needs only the N64 ROM. Version B also needs Super Smash Bros. for
Nintendo 3DS and Super Smash Bros. Ultimate, and adds Ike and Palutena. Every
Nintendo-derived file is made here, on your PC, from your dumps; nothing of the
kind is in the repository. The finished ROM is checked against the reference
hash, because consoles only play together over wireless on identical ROMs.

Takes about 25 minutes on a recent PC; a rerun skips finished steps.

.PARAMETER Rom
Super Smash Bros. (USA) for the Nintendo 64, v1.0 (.z64, .n64 or .v64).

.PARAMETER UltimateArc
Version B: data.arc from Super Smash Bros. Ultimate's base game, version 1.0.0
(the RomFS of the cartridge or the eShop base title, without its update).

.PARAMETER Smash3DS
Version B: Super Smash Bros. for Nintendo 3DS as a decrypted cartridge image
(.3ds/.cci, for example dumped with GodMode9).

.PARAMETER MelonDS
The melonDS build the 1P intro's fighter pictures are rendered with
(scripts/release/pins.json names the exact one). Without it the script
downloads that build from pins.json's URL, once the project publishes it.

.EXAMPLE
pwsh -File build.ps1 -Rom "D:\roms\Super Smash Bros. (USA).z64" -MelonDS "D:\tools\melonDS\melonDS.exe"
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Rom,
    [string]$UltimateArc,
    [string]$Smash3DS,
    [string]$MelonDS,
    # Parallel melonDS instances for the intro bake; 0 picks one per four CPU threads, up to 8.
    [ValidateRange(0, 32)][int]$BakeSlots = 0,
    # Build even when devkitPro's package versions differ from the pins (the ROM
    # will then not match the reference, and cannot play wirelessly with it).
    [switch]$AllowToolchainDrift
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$Repo = $PSScriptRoot
$Logs = Join-Path $Repo 'builds\release-logs'
New-Item -ItemType Directory -Force $Logs | Out-Null
$Pins = Get-Content (Join-Path $Repo 'scripts\release\pins.json') -Raw | ConvertFrom-Json -AsHashtable
$Expected = Get-Content (Join-Path $Repo 'scripts\release\expected.json') -Raw | ConvertFrom-Json -AsHashtable
$Clock = [Diagnostics.Stopwatch]::StartNew()

function Write-Step([string]$Text) {
    Write-Host ''
    Write-Host ("== {0}  ({1:0} min)" -f $Text, $Clock.Elapsed.TotalMinutes) -ForegroundColor Cyan
}
function Stop-Build([string]$Text) {
    Write-Host "BUILD STOPPED: $Text" -ForegroundColor Red
    exit 1
}
# Runs a program with its output in builds\release-logs\<Name>.log; stops the
# build (showing the log's end) when it fails. Returns the log's lines.
function Invoke-Logged([string]$Name, [string]$Exe, [string[]]$Arguments, [string]$Cwd = $Repo) {
    $log = Join-Path $Logs "$Name.log"
    Push-Location $Cwd
    try {
        & $Exe @Arguments *> $log
        $code = $LASTEXITCODE
    } finally {
        Pop-Location
    }
    if ($code -ne 0) {
        Get-Content $log -Tail 30 | ForEach-Object { Write-Host "    $_" }
        Stop-Build "$Name failed (exit $code). Log: $log"
    }
    return @(Get-Content $log)
}
function Get-Sha256([string]$Path) { (Get-FileHash -Algorithm SHA256 -LiteralPath $Path).Hash.ToLowerInvariant() }
# The project's melonDS and bake scripts predate strict mode: run them without it.
function Invoke-ProjectScript([string]$Path, [hashtable]$Params, [string]$Log) {
    Set-StrictMode -Off
    & $Path @Params *> $Log
}

# -- which version ------------------------------------------------------------
if ($UltimateArc -or $Smash3DS) {
    if (-not ($UltimateArc -and $Smash3DS)) {
        Stop-Build 'Version B needs both -UltimateArc and -Smash3DS (Version A needs neither).'
    }
    $Version = 'B'
} else {
    $Version = 'A'
}
foreach ($pair in @(@('Rom', $Rom), @('UltimateArc', $UltimateArc), @('Smash3DS', $Smash3DS), @('MelonDS', $MelonDS))) {
    if ($pair[1] -and -not (Test-Path -LiteralPath $pair[1] -PathType Leaf)) {
        Stop-Build "-$($pair[0]): no such file: $($pair[1])"
    }
}
$ContentIds = @(1..11) + @(13..18)
$ContentNames = @('FALCO', 'GANONDORF', 'WOLF', 'BOWSER', 'MARTH', 'ROY', 'WARIO', 'PEACH', 'CRASH', 'LANKY',
    'SHEIK', 'SONIC', 'DEDEDE', 'PIANO', 'METAKNIGHT', 'MRGAW', 'SNAKE')
if ($Version -eq 'B') {
    $ContentIds += @(19, 20)
    $ContentNames += @('IKE', 'PALUTENA')
}
$Flags = @($ContentNames | ForEach-Object { "NDS_P4_$_=1" }) + @('NDS_P5=1')
Write-Host "Smash64DS release build: Version $Version" -ForegroundColor Green

# -- 1. prerequisites ---------------------------------------------------------
Write-Step '1/8 Checking prerequisites'
if (-not (Get-Command git -ErrorAction SilentlyContinue)) { Stop-Build 'Git is not installed (https://git-scm.com).' }
# The reference files were computed on numpy's AVX2/FMA paths and OpenBLAS's
# Haswell kernels (below); a CPU without those instructions computes otherwise.
if (-not ([System.Runtime.Intrinsics.X86.Avx2]::IsSupported -and [System.Runtime.Intrinsics.X86.Fma]::IsSupported)) {
    Stop-Build 'this build needs a CPU with AVX2 and FMA (Intel since 2013, AMD since 2015).'
}
$dkp = $Pins.devkitpro_root
$bash = Join-Path $dkp 'msys2\usr\bin\bash.exe'
$make = Join-Path $dkp 'msys2\usr\bin\make.exe'
if (-not (Test-Path $bash) -or -not (Test-Path $make)) {
    Stop-Build "devkitPro is not installed at $dkp. Install it (https://devkitpro.org/wiki/Getting_Started) with the nds-dev group and devkitARM-gdb."
}
$installed = @{}
foreach ($line in @(& $bash -lc ('pacman -Q ' + ($Pins.devkitpro_packages.Keys -join ' ') + ' 2>&1'))) {
    $parts = "$line".Trim() -split '\s+'
    if ($parts.Count -eq 2) { $installed[$parts[0]] = $parts[1] }
}
$drift = @()
foreach ($name in $Pins.devkitpro_packages.Keys) {
    $want = $Pins.devkitpro_packages[$name]
    $have = $installed[$name]
    if ($have -ne $want) { $drift += "$name $(if ($have) { $have } else { '(missing)' }), wanted $want" }
}
if ($drift) {
    $drift | ForEach-Object { Write-Host "    devkitPro: $_" -ForegroundColor Yellow }
    if (-not $AllowToolchainDrift) {
        Stop-Build ('devkitPro packages differ from scripts\release\pins.json. A different compiler builds a ' +
            'different ROM, which cannot play wirelessly with the reference. Install the pinned versions, or ' +
            'pass -AllowToolchainDrift to build anyway.')
    }
}
$py313 = $null
if (Get-Command py -ErrorAction SilentlyContinue) {
    $py313 = (& py "-$($Pins.python)" -c 'import sys; print(sys.executable)' 2>$null)
}
if (-not $py313 -and (Get-Command "python$($Pins.python)" -ErrorAction SilentlyContinue)) {
    $py313 = (Get-Command "python$($Pins.python)").Source
}
if (-not $py313) { Stop-Build "Python $($Pins.python) is not installed (winget install Python.Python.$($Pins.python))." }
$venv = Join-Path $Repo 'builds\release-venv'
$Py = Join-Path $venv 'Scripts\python.exe'
if (-not (Test-Path $Py)) {
    Invoke-Logged 'venv' $py313 @('-m', 'venv', $venv) | Out-Null
}
Invoke-Logged 'pip' $Py @('-m', 'pip', 'install', '--disable-pip-version-check', '-q', '-r',
    (Join-Path $Repo 'scripts\release\requirements.txt')) | Out-Null
$frozen = @(& $Py -m pip freeze --disable-pip-version-check) -join "`n"
foreach ($req in @(Get-Content (Join-Path $Repo 'scripts\release\requirements.txt') | Where-Object { $_ -match '^[A-Za-z]' })) {
    if ($frozen -notmatch [regex]::Escape($req)) { Stop-Build "the release Python does not have $req" }
}
Write-Host "    devkitPro $($installed['devkitARM']), Python $($Pins.python) venv ($venv)"
$env:DEVKITPRO = $dkp -replace '\\', '/'
$env:DEVKITARM = (Join-Path $dkp 'devkitARM') -replace '\\', '/'
$env:PYTHONHASHSEED = '0'
# numpy's matrix products and solvers run in OpenBLAS, which picks its kernels
# by CPU (AVX-512 ones on many) and splits long sums by thread count. One kernel
# set and one thread make them compute alike on every PC; the reference files
# are unchanged by it (2026-12-17).
$env:OPENBLAS_CORETYPE = 'Haswell'
$env:OPENBLAS_NUM_THREADS = '1'
$env:PATH = (Join-Path $venv 'Scripts') + ';' + (Join-Path $dkp 'msys2\usr\bin') + ';' + (Join-Path $dkp 'tools\bin') + ';' + $env:PATH

# -- 2. sources ---------------------------------------------------------------
Write-Step '2/8 Checking the sources'
if (Test-Path (Join-Path $Repo '.git')) {
    Invoke-Logged 'submodules' 'git' @('-C', $Repo, 'submodule', 'update', '--init') | Out-Null
}
foreach ($path in $Pins.submodules.Keys) {
    $dir = Join-Path $Repo $path
    if (-not (Test-Path (Join-Path $dir '.git'))) {
        Stop-Build "$path is missing. Clone with: git clone --recurse-submodules (a GitHub ZIP has no submodules)."
    }
    $head = (& git -C $dir rev-parse HEAD).Trim()
    if ($head -ne $Pins.submodules[$path]) { Stop-Build "$path is at $head, not the pinned $($Pins.submodules[$path])." }
}
Write-Host '    Smash Remix and Remix EXTRA at their pinned commits'

# -- 3. from the N64 ROM ------------------------------------------------------
Write-Step '3/8 Extracting from the N64 ROM'
$out = Invoke-Logged 'rom-assets' $Py @('scripts\release\rom_assets.py', '--rom', (Resolve-Path $Rom).Path, '--digests')
foreach ($line in $out) {
    if ($line -match '^digest (\w+) \(\d+ files\): ([0-9a-f]{64})$') {
        if ($Expected.rom_assets[$Matches[1]] -ne $Matches[2]) {
            Stop-Build "the $($Matches[1]) files made from your ROM differ from the reference (Python or package versions?)"
        }
    }
}
Write-Host '    O2R, relocData and credits: reference digests'
Invoke-Logged 'audio' $Py @('scripts\release\audio_renders.py') | Select-Object -Last 2 | ForEach-Object { Write-Host "    $_" }

# -- 4. Smash Remix and EXTRA -------------------------------------------------
Write-Step '4/8 Applying Smash Remix and Remix EXTRA to your ROM'
$staging = Join-Path $Repo 'builds\p4-staging\extra-96621af'
$manifest = Join-Path $staging 'staging-manifest.json'
$stagingOk = $false
if (Test-Path $manifest) {
    $m = Get-Content $manifest -Raw | ConvertFrom-Json -AsHashtable
    $stagingOk = ($m.sha1['ssb64asm.z64'] -eq $Expected.staging_sha1['ssb64asm.z64'])
}
if (-not $stagingOk) {
    if (Test-Path $staging) { Remove-Item -LiteralPath $staging -Recurse -Force }
    Invoke-Logged 'staging' $Py @('scripts\p4\stage_extra.py', '--rom', (Join-Path $Repo 'builds\release-inputs\baserom.us.z64'),
        '--dest', $staging, '--python', $Py) | Out-Null
    $m = Get-Content $manifest -Raw | ConvertFrom-Json -AsHashtable
    foreach ($f in $Expected.staging_sha1.Keys) {
        if ($m.sha1[$f] -ne $Expected.staging_sha1[$f]) { Stop-Build "the Remix/EXTRA staging's $f differs from the reference" }
    }
}
Write-Host '    staging: reference digests'

# -- 5. Version B: Ike and Palutena ---------------------------------------------
Write-Step '5/8 Ike and Palutena'
if ($Version -eq 'B') {
    $arcPath = (Resolve-Path $UltimateArc).Path
    Invoke-Logged 'p6-inputs' $Py @('scripts\release\p6_inputs.py', '--arc', $arcPath,
        '--3ds', (Resolve-Path $Smash3DS).Path) | ForEach-Object { Write-Host "    $_" }
    # Palutena's gate again: its wings' table poses her through her content
    # export, which copies the gate (p6_inputs.py wrote a provisional one), so
    # make her export (the inner make's target), then the gate as the owner's.
    $msysRoot = '/' + $Repo.Substring(0, 1).ToLower() + ($Repo.Substring(2) -replace '\\', '/')
    $exportBuild = Join-Path $Repo 'builds\release-export-B'
    New-Item -ItemType Directory -Force $exportBuild | Out-Null
    Invoke-Logged 'make-export-palutena' $make (@('--no-print-directory', '-C', $exportBuild, '-f', "$msysRoot/Makefile",
        "PROJECT_ROOT=$msysRoot", 'BUILD=builds/release-export-B', 'TARGET=smash64ds') + $Flags +
        @("-j$([Environment]::ProcessorCount)", "$msysRoot/builds/p4-staging/export-x/palutena/resolved.json")) | Out-Null
    Invoke-Logged 'p6-gate' $Py @('scripts\release\p6_inputs.py', '--arc', $arcPath, '--gate') |
        ForEach-Object { Write-Host "    $_" }
} else {
    Write-Host '    Version A: skipped'
}

# -- 6. the 1P intro's fighter pictures ---------------------------------------
Write-Step '6/8 Rendering the 1P intro pictures (melonDS)'
$melonDir = Join-Path $Repo 'emulators\melonds'
$melonExe = Join-Path $melonDir 'melonDS.exe'
if ($MelonDS) {
    New-Item -ItemType Directory -Force $melonDir | Out-Null
    if ((Resolve-Path $MelonDS).Path -ne $melonExe) { Copy-Item -LiteralPath $MelonDS -Destination $melonExe -Force }
} elseif (-not (Test-Path $melonExe) -and $Pins.melonds.url) {
    # The published build: melonDS.exe itself, or a .zip holding it.
    New-Item -ItemType Directory -Force $melonDir | Out-Null
    $download = Join-Path $melonDir ('download' + [IO.Path]::GetExtension(([uri]$Pins.melonds.url).AbsolutePath))
    Write-Host "    downloading melonDS from $($Pins.melonds.url)"
    Invoke-WebRequest -Uri $Pins.melonds.url -OutFile $download
    if ($download -like '*.zip') {
        $unpacked = Join-Path $melonDir 'download'
        Expand-Archive -LiteralPath $download -DestinationPath $unpacked -Force
        $found = Get-ChildItem -LiteralPath $unpacked -Recurse -Filter 'melonDS.exe' | Select-Object -First 1
        if (-not $found) { Stop-Build "$($Pins.melonds.url) holds no melonDS.exe." }
        Move-Item -LiteralPath $found.FullName -Destination $melonExe -Force
        Remove-Item -LiteralPath $download -Force
        Remove-Item -LiteralPath $unpacked -Recurse -Force
    } else {
        Move-Item -LiteralPath $download -Destination $melonExe -Force
    }
}
if (-not (Test-Path $melonExe)) {
    Stop-Build ('the intro pictures are rendered with melonDS: pass -MelonDS <melonDS.exe> ' +
        "(SHA-256 $($Pins.melonds.sha256)).")
}
if ((Get-Sha256 $melonExe) -ne $Pins.melonds.sha256) {
    Stop-Build "$melonExe is not the pinned melonDS build (SHA-256 $($Pins.melonds.sha256))."
}
$slots = if ($BakeSlots) { $BakeSlots } else { [Math]::Max(1, [Math]::Min(8, [int]([Environment]::ProcessorCount / 4))) }
Invoke-ProjectScript (Join-Path $Repo 'scripts\New-MelonDSRunnerSlots.ps1') @{ Count = $slots; Force = $true } (Join-Path $Logs 'melonds-slots.log')
$bakeBuild = "builds/release-bake-$Version"
Invoke-Logged "make-bake-$Version" $make (@('-C', $Repo, 'TARGET=smash64ds', "BUILD=$bakeBuild",
    "NDS_OUTPUT_ROOT=$((Join-Path $Repo $bakeBuild) -replace '\\', '/')") + $Flags + @('NDS_MENU_WALK=1', 'NDS_1P_INTRO_BAKE=1')) | Out-Null
$raw = Join-Path $Repo "builds\release-inputs\intro-raw-$Version"
# Captures are reused on a rerun (-SkipExisting) only if the bake ROM is the same.
$bakeRomSha = Get-Sha256 (Join-Path $Repo "$bakeBuild\smash64ds.nds")
$stamp = Join-Path $raw 'bake-rom.sha256'
if ((Test-Path $raw) -and (-not (Test-Path $stamp) -or (Get-Content $stamp -Raw).Trim() -ne $bakeRomSha)) {
    Remove-Item -LiteralPath $raw -Recurse -Force
}
New-Item -ItemType Directory -Force $raw | Out-Null
Set-Content -LiteralPath $stamp -Value $bakeRomSha -NoNewline
$bakeLog = Join-Path $Logs "intro-bake-$Version.log"
Invoke-ProjectScript (Join-Path $Repo 'scripts\menus\bake_1p_intro_stills.ps1') @{
    Slots = [int[]](0..($slots - 1)); RomDir = $bakeBuild; OutDir = $raw; Contents = [int[]]$ContentIds
    Metal = $true; SkipExisting = $true; TimeoutSeconds = 400 } $bakeLog
# One line per job: "<still> BAKED ..." or "<still> TIMEOUT / HALT ... / NO CAPTURE".
$failed = @(Get-Content -LiteralPath $bakeLog | Where-Object { $_ -match '^\S+ ' -and $_ -notmatch '^jobs:' -and $_ -notmatch ' BAKED ' })
if ($failed) { $failed | Select-Object -First 5 | ForEach-Object { Write-Host "    $_" }; Stop-Build "the intro bake failed. Log: $bakeLog (rerun to retry the rest)" }
$packed = Join-Path $Repo "builds\release-inputs\intro-$Version"
if (Test-Path $packed) { Remove-Item -LiteralPath $packed -Recurse -Force }
New-Item -ItemType Directory -Force $packed | Out-Null
Invoke-Logged "intro-pack-$Version" $Py @('scripts\menus\pack_1p_intro_stills.py', $raw, $packed) | Out-Null
$stills = @(Get-ChildItem -LiteralPath $packed -Filter '*.s1i')
$wantStills = if ($Version -eq 'B') { 432 } else { 408 }
if ($stills.Count -ne $wantStills) { Stop-Build "the intro bake made $($stills.Count) pictures, not $wantStills." }
# The build stages assets\intro\*.s1i by wildcard: it must hold exactly this version's set.
$intro = Join-Path $Repo 'assets\intro'
New-Item -ItemType Directory -Force $intro | Out-Null
$keep = @{}
foreach ($s in $stills) { $keep[$s.Name] = $true; Copy-Item -LiteralPath $s.FullName -Destination (Join-Path $intro $s.Name) -Force }
Get-ChildItem -LiteralPath $intro -Filter '*.s1i' | Where-Object { -not $keep[$_.Name] } | ForEach-Object { Remove-Item -LiteralPath $_.FullName }
Write-Host "    $($stills.Count) pictures on $slots melonDS instance(s)"

# -- 7. the ROM -----------------------------------------------------------------
Write-Step '7/8 Building the ROM'
$build = "builds/release-$Version"
$romOut = (Join-Path $Repo $build) -replace '\\', '/'
$makeLog = Invoke-Logged "make-$Version" $make (@('-C', $Repo, 'TARGET=smash64ds', "BUILD=$build", "NDS_OUTPUT_ROOT=$romOut") + $Flags)
$nds = Join-Path $Repo "$build\smash64ds.nds"
if (-not (Test-Path $nds)) { Stop-Build "make finished without $nds" }

# -- 8. check -----------------------------------------------------------------
Write-Step '8/8 Checking the ROM'
$sha = Get-Sha256 $nds
$buildId = ($makeLog | Select-String -Pattern 'build id ([0-9a-f]+)' | Select-Object -Last 1).Matches.Groups[1].Value
Write-Host "    $nds"
Write-Host "    $((Get-Item $nds).Length) bytes, SHA-256 $sha, wireless build id $buildId"
$reference = $Expected["rom_$Version"]
if ($reference) {
    if ($sha -eq $reference['sha256']) {
        Write-Host '    Matches the reference ROM: it plays wirelessly with every other build of this version.' -ForegroundColor Green
    } else {
        Write-Host '    Differs from the reference ROM: it will not play wirelessly with other builds.' -ForegroundColor Yellow
    }
}
Write-Host ("Done in {0:0} minutes." -f $Clock.Elapsed.TotalMinutes) -ForegroundColor Green
