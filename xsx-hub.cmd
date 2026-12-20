@echo off
setlocal
set "ROOT=%~dp0"
if /i "%~1"=="--menu" goto menu
powershell.exe -NoProfile -File "%ROOT%launch-xsx.ps1" -Workstation
exit /b %ERRORLEVEL%

:menu
cls
echo ========================================
echo   XSX Workstation and Diagnostics
echo ========================================
echo   1. Linux research dashboard
echo   2. Ubuntu 8c / 16G + read-only OSU1
echo   3. Windows Server 2025 (M16 WHPX)
echo   4. Standalone Internal SSD (M15)
echo   5. Check Home / M28 Session (JSON)
echo   6. Run Full Release CTest Suite (43)
echo   7. SSH into Ubuntu VM (port 2222)
echo   8. XSX Workstation start page
echo   Q. Quit
echo ========================================
choice /c 12345678Q /n /m "Select target: "

if errorlevel 9 exit /b 0
if errorlevel 8 (
  powershell.exe -NoProfile -File "%ROOT%launch-xsx.ps1" -Workstation
  goto menu
)
if errorlevel 7 (
  ssh -p 2222 b00@127.0.0.1
  pause
  goto menu
)
if errorlevel 6 (
  ctest --test-dir "%ROOT%build" -C Release -j 8 --output-on-failure
  pause
  goto menu
)
if errorlevel 5 (
  pushd "%ROOT%"
  python -B -m tools.check_home
  popd
  pause
  goto menu
)
set "target=%errorlevel%"
if "%target%"=="1" set "guest=dashboard"
if "%target%"=="2" set "guest=ubuntu"
if "%target%"=="3" set "guest=windows"
if "%target%"=="4" set "guest=ssd"
if "%target%"=="0" exit /b 1
powershell.exe -NoProfile -File "%ROOT%launch-xsx.ps1" -Workstation -Profile "%guest%" -PowerOn
goto menu
