@echo off
setlocal
cd /d "%~dp0"
title XSX - WHP signed probe and Xbox recovery
set "root=%~dp0"
set "app=%root%build\Release\xsx.exe"
if exist "%root%build\CMakeCache.txt" (
    findstr /x /c:"XSX_STAGE:BOOL=ON" "%root%build\CMakeCache.txt" >nul
    if not errorlevel 1 if exist "%root%build\candidate\Release\xsx.exe" set "app=%root%build\candidate\Release\xsx.exe"
)
if not exist "%app%" (
    echo Missing %app%. Build the Release xsx target first.
    pause
    exit /b 1
)
if not exist "%root%build\recovery.ntfs" (
    echo Missing build\recovery.ntfs. See README.md.
    pause
    exit /b 1
)
powershell.exe -NoProfile -Command "& '%app%' xbox-boot '%root%build\recovery.ntfs' 2>&1 | Tee-Object -FilePath '%root%build\xbox-boot.log'; exit $LASTEXITCODE"
set "rc=%errorlevel%"
echo.
echo Boot result %rc%
if "%rc%"=="10" echo BLOCKED - Recovery verified. Trusted Xbox OS handoff unavailable.
pause
exit /b %rc%
