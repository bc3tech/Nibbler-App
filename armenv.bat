@echo off
call "C:\Program Files\Microsoft Visual Studio\18\Insiders\VC\Auxiliary\Build\vcvarsarm64.bat" >nul 2>&1
echo ARCH=%VSCMD_ARG_TGT_ARCH%
where cl
cl 2>&1 | findstr /i "Version"
