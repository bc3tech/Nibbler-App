@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Insiders\VC\Auxiliary\Build\vcvarsarm64.bat" >nul 2>&1
set "VSCMAKE=C:\Program Files\Microsoft Visual Studio\18\Insiders\Common7\IDE\CommonExtensions\Microsoft\CMake"
set "PATH=%VSCMAKE%\CMake\bin;%VSCMAKE%\Ninja;%PATH%"
build-debug\tests\tst_homepage.exe 2>&1 | findstr /i "FAIL fail PASS*memory* memory* Error error"
echo === HOMEPAGE_DONE ===
