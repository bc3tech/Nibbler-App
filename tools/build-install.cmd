@echo off
rem Builds this fork's Nibbler in Release and installs it for the current
rem user -- no administrator needed. Install folder:
rem
rem     %LOCALAPPDATA%\Programs\Nibbler
rem
rem with Nibbler.exe, the ARM64 C++ runtime beside it (CMake copies it in
rem Release), its icon, and a Start menu link. Uninstall with --uninstall.
rem
rem   tools\build-install.cmd                  build, then install
rem   tools\build-install.cmd --clean          rebuild from scratch first
rem   tools\build-install.cmd --tests          run the unit tests before installing
rem   tools\build-install.cmd --uninstall      take the install away
rem
rem It finds Visual Studio's ARM64 tools itself, the Insiders channel
rem included (vswhere -products * misses it, so the usual install folders
rem are tried by name too). CMake and Ninja come from Visual Studio when it
rem has them, and from PATH otherwise.
setlocal EnableExtensions

set "REPO=%~dp0.."
for %%I in ("%REPO%") do set "REPO=%%~fI"
set "BUILD_DIR=%REPO%\build-release"
set "APP_DIR=%LOCALAPPDATA%\Programs\Nibbler"
set "LINK_DIR=%APPDATA%\Microsoft\Windows\Start Menu\Programs"
set "EXE=%APP_DIR%\Nibbler.exe"

rem ---------------------------------------------------------------------em Arguments.
set "ACTION=install"
set "CLEAN=0"
set "TESTS=0"
:args
if "%~1"=="" goto :args_done
if /i "%~1"=="--uninstall" (set "ACTION=uninstall" & goto :next_arg)
if /i "%~1"=="--clean" (set "CLEAN=1" & goto :next_arg)
if /i "%~1"=="--tests" (set "TESTS=1" & goto :next_arg)
if /i "%~1"=="-h" goto :usage
if /i "%~1"=="--help" goto :usage
echo Error: unknown argument "%~1".
goto :usage
:next_arg
shift
goto :args
:args_done

if /i "%ACTION%"=="uninstall" goto :uninstall

rem ---------------------------------------------------------------------em An ARM64 machine, as tools\build.cmd reads it: the registry tells,
rem because a shell under x64 emulation hands PROCESSOR_ARCHITECTURE=AMD64
rem down on an ARM64 machine.
set "MACHINE="
for /f "tokens=3" %%A in ('reg query "HKLM\SYSTEM\CurrentControlSet\Control\Session Manager\Environment" /v PROCESSOR_ARCHITECTURE 2^>nul ^| findstr /i "REG_SZ"') do set "MACHINE=%%A"
if not defined MACHINE if defined PROCESSOR_ARCHITEW6432 set "MACHINE=%PROCESSOR_ARCHITEW6432%"
if not defined MACHINE set "MACHINE=%PROCESSOR_ARCHITECTURE%"
if /i not "%MACHINE%"=="ARM64" goto :not_arm64

rem ---------------------------------------------------------------------em Visual Studio's ARM64 build tools. vswhere first; the Insiders
rem channel is not under -products *, so the folders it names are tried by
rem name too. vcvarsarm64 asks vswhere itself, so its folder goes on PATH.
set "VSINSTALL="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" (
    for /f "usebackq tokens=*" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.ARM64 -property installationPath`) do set "VSINSTALL=%%I"
)
if not defined VSINSTALL for /d %%D in ("%ProgramFiles%\Microsoft Visual Studio\*" "%ProgramFiles(x86)%\Microsoft Visual Studio\*") do (
    if exist "%%~fD\VC\Auxiliary\Build\vcvarsarm64.bat" if not defined VSINSTALL set "VSINSTALL=%%~fD"
)
if not defined VSINSTALL goto :no_vs
if not exist "%VSINSTALL%\VC\Auxiliary\Build\vcvarsarm64.bat" goto :no_vs
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
call "%VSINSTALL%\VC\Auxiliary\Build\vcvarsarm64.bat" >nul
if not "%VSCMD_ARG_TGT_ARCH%"=="arm64" goto :no_vs

rem CMake and Ninja: Visual Studio's copies when it has them, else PATH's.
set "VSCMAKE=%VSINSTALL%\Common7\IDE\CommonExtensions\Microsoft\CMake"
if exist "%VSCMAKE%\CMake\bin\cmake.exe" set "PATH=%VSCMAKE%\CMake\bin;%VSCMAKE%\Ninja;%PATH%"
where cmake >nul 2>nul
if errorlevel 1 goto :no_cmake
where ninja >nul 2>nul
if errorlevel 1 goto :no_cmake

rem ---------------------------------------------------------------------em Build, in Release: the C++ runtime goes next to the binary there
rem (CMakeLists.txt), and the install copies it with the program.
echo.
echo App    : %REPO%
echo Build  : %BUILD_DIR%
echo Install: %APP_DIR%
echo.

if "%CLEAN%"=="1" if exist "%BUILD_DIR%" rmdir /s /q "%BUILD_DIR%"
cmake -S "%REPO%" -B "%BUILD_DIR%" -G Ninja -DCMAKE_BUILD_TYPE=Release -DNIBBLER_BUILD_TESTS=%TESTS% >nul
if errorlevel 1 goto :fail
cmake --build "%BUILD_DIR%" --target Nibbler
if errorlevel 1 goto :fail
if not exist "%BUILD_DIR%\Nibbler.exe" goto :no_exe

if "%TESTS%"=="1" (
    echo.
    echo Running the unit tests ...
    ctest --test-dir "%BUILD_DIR%" --output-on-failure
    if errorlevel 1 goto :fail
)

rem ---------------------------------------------------------------------em Install: a running Nibbler holds its files, so it is asked to quit
rem first (taskkill posts WM_CLOSE; without /F it is a polite ask).
taskkill /im Nibbler.exe >nul 2>nul
if not exist "%APP_DIR%" mkdir "%APP_DIR%"
copy /y "%BUILD_DIR%\Nibbler.exe" "%APP_DIR%\" >nul
copy /y "%BUILD_DIR%\*.dll" "%APP_DIR%\" >nul 2>nul
if exist "%REPO%\packaging\windows\Nibbler.ico" copy /y "%REPO%\packaging\windows\Nibbler.ico" "%APP_DIR%\" >nul
if exist "%REPO%\LICENSE" copy /y "%REPO%\LICENSE" "%APP_DIR%\LICENSE.txt" >nul
if exist "%REPO%\THIRD-PARTY-NOTICES.md" copy /y "%REPO%\THIRD-PARTY-NOTICES.md" "%APP_DIR%\" >nul

rem The Start menu link, with the icon where there is one.
powershell -NoProfile -Command "$ws = New-Object -ComObject WScript.Shell; $sc = $ws.CreateShortcut('%LINK_DIR%\Nibbler.lnk'); $sc.TargetPath = '%EXE%'; $sc.WorkingDirectory = '%APP_DIR%'; if (Test-Path '%APP_DIR%\Nibbler.ico') { $sc.IconLocation = '%APP_DIR%\Nibbler.ico' }; $sc.Description = 'Nibbler (this fork: no memory-size checks in the setup)'; $sc.Save()" >nul 2>nul

echo.
echo Installed: %EXE%
echo Start it from the Start menu, or run that path.
echo Uninstall with: tools\build-install.cmd --uninstall
exit /b 0

rem ---------------------------------------------------------------------
:uninstall
rem Takes the install away. A running Nibbler is asked to quit first; its
rem settings (%APPDATA%\Nibbler) and the server with its model files stay.
taskkill /im Nibbler.exe >nul 2>nul
del /q "%LINK_DIR%\Nibbler.lnk" >nul 2>nul
if not exist "%APP_DIR%" (
    echo Nothing installed at %APP_DIR%.
    exit /b 0
)
rmdir /s /q "%APP_DIR%"
echo Uninstalled %APP_DIR%. Its settings and the server stay.
exit /b 0

rem ---------------------------------------------------------------------
:not_arm64
echo Error: Nibbler builds on Windows on Arm (ARM64) only, and this machine
echo is %MACHINE%. The build runs a tool it has just built, so it has to run
echo on the processor it builds for.
goto :fail

:no_vs
echo Error: no Visual Studio with the C++ ARM64 build tools was found.
echo Install Visual Studio 2022 or later (or its Build Tools) with the
echo workload "Desktop development with C++" and its ARM64 build tools.
goto :fail

:no_cmake
echo Error: cmake or ninja was not found. They come with Visual Studio's
echo "C++ CMake tools for Windows" component; install that, or put both on PATH.
goto :fail

:no_exe
echo Error: the build finished but "%BUILD_DIR%\Nibbler.exe" is missing.
goto :fail

:fail
echo.
echo BUILD-INSTALL FAILED.
if not defined NIBBLER_NO_PAUSE pause
exit /b 1

:usage
echo Usage: tools\build-install.cmd [--clean] [--tests] [--uninstall]
echo   (no argument)  build in Release, then install for this user
echo   --clean        delete the build folder first (full rebuild)
echo   --tests        run the unit tests before installing
echo   --uninstall    take the install away; settings and server stay
if not defined NIBBLER_NO_PAUSE pause
exit /b 2
