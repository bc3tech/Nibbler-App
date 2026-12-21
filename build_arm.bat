@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Insiders\VC\Auxiliary\Build\vcvarsarm64.bat" >nul 2>&1
set "VSCMAKE=C:\Program Files\Microsoft Visual Studio\18\Insiders\Common7\IDE\CommonExtensions\Microsoft\CMake"
set "PATH=%VSCMAKE%\CMake\bin;%VSCMAKE%\Ninja;%PATH%"
echo === ARCH: %VSCMD_ARG_TGT_ARCH% ===
cmake -S "%CD%" -B build-debug -G Ninja -DCMAKE_BUILD_TYPE=Debug
if errorlevel 1 (echo CONFIGURE_FAILED & exit /b 1)
echo === CONFIGURE OK, building ===
cmake --build build-debug
if errorlevel 1 (echo BUILD_FAILED & exit /b 1)
echo === BUILD OK ===
