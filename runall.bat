@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Insiders\VC\Auxiliary\Build\vcvarsarm64.bat" >nul 2>&1
set "VSCMAKE=C:\Program Files\Microsoft Visual Studio\18\Insiders\Common7\IDE\CommonExtensions\Microsoft\CMake"
set "PATH=%VSCMAKE%\CMake\bin;%VSCMAKE%\Ninja;%PATH%"
ctest --test-dir build-debug --output-on-failure 2>&1 | findstr /i "tests passed failed Passed: Failed: Total"
echo === CTEST_DONE ===
