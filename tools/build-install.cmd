@echo off
rem Wrapper: the build-install workflow itself lives in build-install.ps1,
rem in PowerShell -- finding Visual Studio and bringing vcvarsarm64's
rem environment into the session is cleaner there than in batch. This
rem starts it and passes the result on; double-clicking this file, and
rem running it from a prompt, work as before.
setlocal
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0build-install.ps1" %*
set "RC=%ERRORLEVEL%"
endlocal & exit /b %RC%
