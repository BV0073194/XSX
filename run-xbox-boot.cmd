@echo off
setlocal
cd /d "%~dp0"
title XSX - WHP signed probe and Xbox recovery
set "app=build\candidate\Release\xsx.exe"
if not exist "%app%" set "app=build\Release\xsx.exe"
powershell.exe -NoProfile -Command "& '%app%' xbox-boot 'build\recovery.ntfs' 2>&1 | Tee-Object -FilePath 'build\xbox-boot.log'; exit $LASTEXITCODE"
set "rc=%errorlevel%"
echo.
echo Boot result %rc%
if "%rc%"=="10" echo BLOCKED - Recovery verified. Trusted Xbox OS handoff unavailable.
pause
exit /b %rc%
