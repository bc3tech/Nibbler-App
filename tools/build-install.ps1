# Builds this fork's Nibbler in Release and installs it for the current
# user -- no administrator needed. Install folder:
#
#     %LOCALAPPDATA%\Programs\Nibbler
#
# with Nibbler.exe, the ARM64 C++ runtime beside it (CMake copies it in
# Release), its icon, and a Start menu link. Uninstall with --uninstall.
#
#   tools\build-install.cmd                  build, then install
#   tools\build-install.cmd --clean          rebuild from scratch first
#   tools\build-install.cmd --tests          run the unit tests before installing
#   tools\build-install.cmd --uninstall      take the install away
#
# The .cmd beside this file is a wrapper, for the double-click and the
# prompt; the workflow itself lives here. It finds Visual Studio's ARM64
# tools with vswhere, the Insiders channel included (vswhere -products *
# misses it, so the usual install folders are tried by name too), and says
# so when an install or update of Visual Studio is still running -- while
# one runs, vswhere lists the instance only under -all, and the ARM64
# tools are not usable from it yet. CMake and Ninja come from Visual
# Studio when it has them, and from PATH otherwise.

param()

$ErrorActionPreference = 'Continue'

$Repo = Split-Path -Parent $PSScriptRoot
$BuildDir = Join-Path $Repo 'build-release'
$AppDir = Join-Path $env:LOCALAPPDATA 'Programs\Nibbler'
$LinkDir = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs'
$Exe = Join-Path $AppDir 'Nibbler.exe'

function Show-Usage {
    Write-Host 'Usage: tools\build-install.cmd [--clean] [--tests] [--uninstall]'
    Write-Host '  (no argument)  build in Release, then install for this user'
    Write-Host '  --clean        delete the build folder first (full rebuild)'
    Write-Host '  --tests        run the unit tests before installing'
    Write-Host '  --uninstall    take the install away; settings and server stay'
}

function Wait-ForKey {
    if ($env:NIBBLER_NO_PAUSE) { return }
    try {
        $null = $Host.UI.RawUI.ReadKey('NoEcho, IncludeKeyDown')
    } catch {
        Read-Host 'Press any key to continue' | Out-Null
    }
}

function Exit-Fail {
    Write-Host ''
    Write-Host 'BUILD-INSTALL FAILED.'
    if (-not $env:NIBBLER_NO_PAUSE) { Wait-ForKey }
    exit 1
}

# --------------------------------------------------------------------- arguments.
$Action = 'install'
$Clean = $false
$Tests = $false
foreach ($Arg in $args) {
    if ($Arg -ieq '--uninstall') { $Action = 'uninstall'; continue }
    if ($Arg -ieq '--clean') { $Clean = $true; continue }
    if ($Arg -ieq '--tests') { $Tests = $true; continue }
    if ($Arg -ieq '-h' -or $Arg -ieq '--help') {
        Show-Usage
        if (-not $env:NIBBLER_NO_PAUSE) { Wait-ForKey }
        exit 2
    }
    Write-Host "Error: unknown argument `"$Arg`"."
    Show-Usage
    if (-not $env:NIBBLER_NO_PAUSE) { Wait-ForKey }
    exit 2
}

# --------------------------------------------------------------------- uninstall.
if ($Action -ieq 'uninstall') {
    # A running Nibbler is asked to quit first; its settings
    # (%APPDATA%\Nibbler) and the server with its model files stay.
    taskkill /im Nibbler.exe 2>$null | Out-Null
    Remove-Item -LiteralPath (Join-Path $LinkDir 'Nibbler.lnk') -Force -ErrorAction SilentlyContinue
    if (-not (Test-Path -LiteralPath $AppDir)) {
        Write-Host "Nothing installed at $AppDir."
        exit 0
    }
    Remove-Item -LiteralPath $AppDir -Recurse -Force
    Write-Host "Uninstalled $AppDir. Its settings and the server stay."
    exit 0
}

# --------------------------------------------------------------------- an ARM64 machine, as tools\build.cmd reads it: the registry tells,
# because a shell under x64 emulation hands PROCESSOR_ARCHITECTURE=AMD64
# down on an ARM64 machine.
$Machine = $null
$MachineKey = Get-ItemProperty -Path 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\Environment' -Name PROCESSOR_ARCHITECTURE -ErrorAction SilentlyContinue
if ($MachineKey) { $Machine = $MachineKey.PROCESSOR_ARCHITECTURE }
if (-not $Machine -and $env:PROCESSOR_ARCHITEW6432) { $Machine = $env:PROCESSOR_ARCHITEW6432 }
if (-not $Machine) { $Machine = $env:PROCESSOR_ARCHITECTURE }
if ($Machine -ine 'ARM64') {
    Write-Host "Error: Nibbler builds on Windows on Arm (ARM64) only, and this machine"
    Write-Host "is $Machine. The build runs a tool it has just built, so it has to run"
    Write-Host 'on the processor it builds for.'
    Exit-Fail
}

# --------------------------------------------------------------------- Visual Studio's ARM64 build tools. vswhere first; the Insiders
# channel is not under -products *, so the folders it names are tried by
# name too. vcvarsarm64 asks vswhere itself, so its folder goes on PATH.
$VsWhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$VsInstall = $null
$VsKnown = $null
if (Test-Path -LiteralPath $VsWhere) {
    $VsInstall = & $VsWhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.ARM64 -property installationPath | Select-Object -First 1
    if (-not $VsInstall) {
        # Any instance vswhere knows about, complete or not: an install, an
        # update or an uninstall still running, or one without the ARM64 tools.
        $VsKnown = & $VsWhere -all -products * -property installationPath | Select-Object -First 1
    }
}
if (-not $VsInstall) {
    $VsRoots = @(
        (Join-Path ${env:ProgramFiles} 'Microsoft Visual Studio'),
        (Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio')
    )
    foreach ($Root in $VsRoots) {
        if (-not (Test-Path -LiteralPath $Root)) { continue }
        foreach ($Dir in (Get-ChildItem -LiteralPath $Root -Directory -ErrorAction SilentlyContinue)) {
            if (Test-Path -LiteralPath (Join-Path $Dir.FullName 'VC\Auxiliary\Build\vcvarsarm64.bat')) {
                $VsInstall = $Dir.FullName
                break
            }
        }
        if ($VsInstall) { break }
    }
}
if (-not $VsInstall) {
    if ($VsKnown) {
        Write-Host "Error: the Visual Studio install at `"$VsKnown`" is not usable for ARM64 builds:"
        Write-Host 'an install, update or uninstall of it is running right now (vswhere lists'
        Write-Host 'it only under -all, not under -latest). Wait for it to finish, then run'
        Write-Host 'this again. If none is running, the ARM64 build tools component'
        Write-Host '(Microsoft.VisualStudio.Component.VC.Tools.ARM64) is missing from it.'
    } else {
        Write-Host 'Error: no Visual Studio with the C++ ARM64 build tools was found.'
        Write-Host 'Install Visual Studio 2022 or later (or its Build Tools) with the'
        Write-Host 'workload "Desktop development with C++" and its ARM64 build tools.'
    }
    Exit-Fail
}
$VsVars = Join-Path $VsInstall 'VC\Auxiliary\Build\vcvarsarm64.bat'
if (-not (Test-Path -LiteralPath $VsVars)) {
    Write-Host "Error: `"$VsVars`" is missing from the Visual Studio install at `"$VsInstall`"."
    Exit-Fail
}

# --------------------------------------------------------------------- vcvarsarm64, and its environment brought into this session:
# it sets the variables inside the cmd it runs in, so the cmd's `set`
# dump is imported here.
$env:PATH = (Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer') + ';' + $env:PATH
# vcvarsarm64 sets the variables inside the cmd it runs in, so run it in a cmd
# and import that cmd's `set` dump here. The quoted path to vcvarsarm64 goes
# into a small temp .cmd, which keeps the quoting out of this shell's command
# line -- nesting quotes through cmd /c from PowerShell is fragile.
$VarsCmd = Join-Path ([System.IO.Path]::GetTempPath()) "nibbler-vcvars-$PID.cmd"
Set-Content -LiteralPath $VarsCmd -Encoding ascii -Value @(
    '@echo off',
    "call `"$VsVars`" >nul 2>&1",
    'set'
)
$EnvDump = & cmd /c $VarsCmd
Remove-Item -LiteralPath $VarsCmd -ErrorAction SilentlyContinue
foreach ($Line in $EnvDump) {
    $Cut = $Line.IndexOf('=')
    if ($Cut -gt 0) {
        [Environment]::SetEnvironmentVariable($Line.Substring(0, $Cut), $Line.Substring($Cut + 1), 'Process')
    }
}
if ($env:VSCMD_ARG_TGT_ARCH -ine 'arm64' -or -not (Get-Command cl -ErrorAction SilentlyContinue)) {
    Write-Host "Error: vcvarsarm64 ran from `"$VsInstall`" but no ARM64 compiler came of it."
    if ($VsKnown) {
        Write-Host 'The Visual Studio install there is not usable for ARM64 builds (an'
        Write-Host 'install, update or uninstall is running right now): wait for it to'
        Write-Host 'finish, then run this again.'
    } else {
        Write-Host 'The component Microsoft.VisualStudio.Component.VC.Tools.ARM64 is'
        Write-Host 'missing from that install. Add it through the Visual Studio Installer,'
        Write-Host 'then run this again.'
    }
    Exit-Fail
}

# CMake and Ninja: Visual Studio's copies when it has them, else PATH's.
$VsCMake = Join-Path $VsInstall 'Common7\IDE\CommonExtensions\Microsoft\CMake'
if (Test-Path -LiteralPath (Join-Path $VsCMake 'CMake\bin\cmake.exe')) {
    $env:PATH = (Join-Path $VsCMake 'CMake\bin') + ';' + (Join-Path $VsCMake 'Ninja') + ';' + $env:PATH
}
if (-not (Get-Command cmake -ErrorAction SilentlyContinue) -or -not (Get-Command ninja -ErrorAction SilentlyContinue)) {
    Write-Host 'Error: cmake or ninja was not found. They come with Visual Studio''s'
    Write-Host 'C++ CMake tools for Windows component; install that, or put both on PATH.'
    Exit-Fail
}

# --------------------------------------------------------------------- build, in Release: the C++ runtime goes next to the binary there
# (CMakeLists.txt), and the install copies it with the program.
Write-Host ''
Write-Host "App    : $Repo"
Write-Host "Build  : $BuildDir"
Write-Host "Install: $AppDir"
Write-Host ''

if ($Clean -and (Test-Path -LiteralPath $BuildDir)) {
    Remove-Item -LiteralPath $BuildDir -Recurse -Force
}

$TestsFlag = 'OFF'
if ($Tests) { $TestsFlag = 'ON' }
& cmake -S $Repo -B $BuildDir -G Ninja -DCMAKE_BUILD_TYPE=Release "-DNIBBLER_BUILD_TESTS=$TestsFlag"
if ($LASTEXITCODE -ne 0) { Exit-Fail }

& cmake --build $BuildDir --target Nibbler
if ($LASTEXITCODE -ne 0) { Exit-Fail }

if (-not (Test-Path -LiteralPath (Join-Path $BuildDir 'Nibbler.exe'))) {
    Write-Host "Error: the build finished but `"$BuildDir\Nibbler.exe`" is missing."
    Exit-Fail
}

if ($Tests) {
    Write-Host ''
    Write-Host 'Running the unit tests ...'
    & ctest --test-dir $BuildDir --output-on-failure
    if ($LASTEXITCODE -ne 0) { Exit-Fail }
}

# --------------------------------------------------------------------- install: a running Nibbler holds its files, so it is asked to quit
# first (taskkill posts WM_CLOSE; without /F it is a polite ask).
taskkill /im Nibbler.exe 2>$null | Out-Null
if (-not (Test-Path -LiteralPath $AppDir)) {
    New-Item -ItemType Directory -Path $AppDir | Out-Null
}
Copy-Item -LiteralPath (Join-Path $BuildDir 'Nibbler.exe') -Destination $AppDir -Force
foreach ($Dll in (Get-ChildItem -LiteralPath $BuildDir -Filter '*.dll' -File -ErrorAction SilentlyContinue)) {
    Copy-Item -LiteralPath $Dll.FullName -Destination $AppDir -Force
}
$Ico = Join-Path $Repo 'packaging\windows\Nibbler.ico'
if (Test-Path -LiteralPath $Ico) { Copy-Item -LiteralPath $Ico -Destination $AppDir -Force }
$License = Join-Path $Repo 'LICENSE'
if (Test-Path -LiteralPath $License) { Copy-Item -LiteralPath $License -Destination (Join-Path $AppDir 'LICENSE.txt') -Force }
$Notices = Join-Path $Repo 'THIRD-PARTY-NOTICES.md'
if (Test-Path -LiteralPath $Notices) { Copy-Item -LiteralPath $Notices -Destination $AppDir -Force }

# The Start menu link, with the icon where there is one.
try {
    $Shell = New-Object -ComObject WScript.Shell
    $Shortcut = $Shell.CreateShortcut((Join-Path $LinkDir 'Nibbler.lnk'))
    $Shortcut.TargetPath = $Exe
    $Shortcut.WorkingDirectory = $AppDir
    $AppIco = Join-Path $AppDir 'Nibbler.ico'
    if (Test-Path -LiteralPath $AppIco) { $Shortcut.IconLocation = $AppIco }
    $Shortcut.Description = 'Nibbler (this fork: no memory-size checks in the setup)'
    $Shortcut.Save()
} catch { }

Write-Host ''
Write-Host "Installed: $Exe"
Write-Host 'Start it from the Start menu, or run that path.'
Write-Host 'Uninstall with: tools\build-install.cmd --uninstall'
if (-not $env:NIBBLER_NO_PAUSE) { Wait-ForKey }
exit 0