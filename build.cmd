@echo off
rem Smash64DS: builds the ROM from your own game dumps. Double-click this file,
rem or run it from a command prompt, for example
rem     build.cmd -Rom "C:\dumps\Super Smash Bros. (USA).z64"
rem and for Version B add  -Smash3DS <3DS cartridge image> -UltimateArc <data.arc>.
rem It asks for anything missing, lists what it will download and install, and
rem waits for your go-ahead. build.ps1 describes every option.
powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\release\bootstrap.ps1" %*
exit /b %ERRORLEVEL%
