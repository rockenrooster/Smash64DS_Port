# Smash64DS build, step zero. build.cmd runs this in Windows PowerShell (5.1,
# on every Windows 10 and 11) or in any later PowerShell; it must not use
# PowerShell 7 syntax. The build itself runs in PowerShell 7: this finds it, or
# installs a private copy into the tools folder (pinned in pins.json, checked
# by SHA-256) after asking, then runs build.ps1 there with the same arguments.
# It changes nothing else on the PC.

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
[Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12

$here = $PSScriptRoot
$repo = Split-Path -Parent (Split-Path -Parent $here)

# Started by a double-click: cmd.exe (build.cmd) under Explorer. Then the
# window must stay open at the end, or its last lines vanish.
function Test-FromExplorer {
    try {
        $me = Get-CimInstance Win32_Process -Filter "ProcessId=$PID"
        $cmd = Get-CimInstance Win32_Process -Filter "ProcessId=$($me.ParentProcessId)"
        if (-not $cmd -or $cmd.Name -ne 'cmd.exe') { return $false }
        $outer = Get-Process -Id $cmd.ParentProcessId -ErrorAction SilentlyContinue
        return [bool]($outer -and $outer.ProcessName -eq 'explorer')
    } catch {
        return $false
    }
}
$fromExplorer = Test-FromExplorer
# .NET, not Get-FileHash or Expand-Archive: those live in script modules, which
# Windows PowerShell fails to load when started from a PowerShell 7 session
# (its PSModulePath then names PowerShell 7's modules).
function Get-Sha256Hex([string]$Path) {
    $sha = [Security.Cryptography.SHA256]::Create()
    $stream = [IO.File]::OpenRead($Path)
    try {
        return ([BitConverter]::ToString($sha.ComputeHash($stream)) -replace '-', '').ToLowerInvariant()
    } finally {
        $stream.Dispose()
        $sha.Dispose()
    }
}
function Exit-Bootstrap([int]$Code) {
    if ($fromExplorer) {
        Write-Host ''
        Read-Host 'Press Enter to close this window' | Out-Null
    }
    exit $Code
}

try {
    # The build tools need a path on a drive letter, without spaces, in ASCII:
    # say so now rather than after a download.
    if ($repo -notmatch '^[A-Za-z]:\\' -or $repo -match '\s' -or $repo -cnotmatch '^[\x21-\x7E]+$') {
        Write-Host "BUILD STOPPED: this folder ($repo) is not on a drive letter, or its path has spaces or" -ForegroundColor Red
        Write-Host 'non-ASCII characters, which the build tools cannot handle. Move it, for example to C:\Smash64DS,' -ForegroundColor Red
        Write-Host 'and start build.cmd there. Nothing was downloaded or installed.' -ForegroundColor Red
        Exit-Bootstrap 1
    }
    $pins = Get-Content -LiteralPath (Join-Path $here 'pins.json') -Raw | ConvertFrom-Json
    $pin = $pins.toolchain.pwsh

    # The options this step shares with build.ps1.
    $toolsDir = $pins.toolchain.dir
    $yes = $false
    for ($i = 0; $i -lt $args.Count; $i++) {
        if ("$($args[$i])" -eq '-ToolsDir' -and $i + 1 -lt $args.Count) { $toolsDir = "$($args[$i + 1])" }
        if ("$($args[$i])" -match '^-Yes(:\$?true)?$') { $yes = $true }
    }
    $toolsDir = [IO.Path]::GetFullPath([Environment]::ExpandEnvironmentVariables($toolsDir)).TrimEnd('\')
    $private = Join-Path $toolsDir "pwsh-$($pin.version)"
    $privateExe = Join-Path $private 'pwsh.exe'

    # PowerShell 7.2 or later: this host, the PC's pwsh, or the private copy.
    $pwsh = $null
    $candidates = @()
    if ($PSVersionTable.PSVersion.Major -ge 7) { $candidates += (Get-Process -Id $PID).Path }
    $onPath = Get-Command pwsh.exe -ErrorAction SilentlyContinue
    if ($onPath) { $candidates += $onPath.Source }
    if (Test-Path -LiteralPath (Join-Path $private '.s64-complete')) { $candidates += $privateExe }
    foreach ($c in $candidates) {
        if (-not $c -or -not (Test-Path -LiteralPath $c)) { continue }
        $v = & $c -NoLogo -NoProfile -Command '$PSVersionTable.PSVersion.ToString()' 2>$null
        if ($v -and [version](($v -split '-')[0]) -ge [version]'7.2') { $pwsh = $c; break }
    }

    if (-not $pwsh) {
        Write-Host ''
        Write-Host 'Smash64DS build' -ForegroundColor Green
        Write-Host ''
        Write-Host "The build runs in PowerShell 7, which this PC does not have. It will download a private"
        Write-Host "copy (PowerShell $($pin.version), $($pin.mb) MB) into $private."
        Write-Host 'Nothing else on this PC is changed. The next screen lists everything else the build needs.'
        if (-not $yes) {
            $answer = Read-Host 'Continue? [Y/n]'
            if ($answer -and $answer.Trim() -notmatch '^(y|yes)$') { Write-Host 'Stopped: nothing was downloaded.'; Exit-Bootstrap 1 }
        }
        New-Item -ItemType Directory -Force (Join-Path $toolsDir 'downloads') | Out-Null
        $zip = Join-Path $toolsDir "downloads\pwsh-$($pin.version).zip"
        $have = (Test-Path -LiteralPath $zip) -and ((Get-Sha256Hex $zip) -eq $pin.sha256)
        for ($try = 1; -not $have -and $try -le 3; $try++) {
            Write-Host "    downloading PowerShell $($pin.version)"
            try {
                Invoke-WebRequest -Uri $pin.url -OutFile "$zip.part" -UseBasicParsing
                if ((Get-Sha256Hex "$zip.part") -eq $pin.sha256) {
                    Move-Item -LiteralPath "$zip.part" -Destination $zip -Force
                    $have = $true
                } else {
                    Write-Host '    the download differs from the pinned file; trying again' -ForegroundColor Yellow
                }
            } catch {
                Write-Host "    $($_.Exception.Message)" -ForegroundColor Yellow
                Start-Sleep -Seconds (5 * $try)
            }
        }
        if (-not $have) {
            Write-Host "BUILD STOPPED: could not download PowerShell from $($pin.url). Check the internet connection and run build.cmd again." -ForegroundColor Red
            Exit-Bootstrap 1
        }
        foreach ($dir in @("$private.tmp", $private)) {
            if (Test-Path -LiteralPath $dir) { Remove-Item -LiteralPath $dir -Recurse -Force }
        }
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        [IO.Compression.ZipFile]::ExtractToDirectory($zip, "$private.tmp")
        Move-Item -LiteralPath "$private.tmp" -Destination $private
        Set-Content -LiteralPath (Join-Path $private '.s64-complete') -Value $pin.sha256
        $pwsh = $privateExe
    }

    & $pwsh -NoLogo -NoProfile -ExecutionPolicy Bypass -File (Join-Path $repo 'build.ps1') @args
    Exit-Bootstrap $LASTEXITCODE
} catch {
    Write-Host "BUILD STOPPED: $($_.Exception.Message)" -ForegroundColor Red
    Exit-Bootstrap 1
}
