@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Insiders\VC\Auxiliary\Build\vcvarsarm64.bat" >nul 2>&1
set "VSCMAKE=C:\Program Files\Microsoft Visual Studio\18\Insiders\Common7\IDE\CommonExtensions\Microsoft\CMake"
set "PATH=%VSCMAKE%\CMake\bin;%VSCMAKE%\Ninja;%PATH%"
cmake --build build-debug --target tst_homepage tst_servercontroller 2>&1 | findstr /i "error warning FAILED Building Linking"
echo === REBUILD_DONE=%ERRORLEVEL% ===
