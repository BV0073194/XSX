@echo off
setlocal
set "ROOT=%~dp0"

:menu
cls
echo ========================================
echo   XSX Research Lab Launcher
echo ========================================
echo   1. HOME Dashboard (8c Linux + DX12)
echo   2. Ubuntu 8c / 16G + read-only OSU1
echo   3. Windows Server 2025 (M16 WHPX)
echo   4. Standalone Internal SSD (M15)
echo   5. Check Home / M28 Session (JSON)
echo   6. Run Full Release CTest Suite (43)
echo   7. SSH into Ubuntu VM (port 2222)
echo   Q. Quit
echo ========================================
choice /c 1234567Q /n /m "Select target: "

if errorlevel 8 exit /b 0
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
  python "tools\check_home.py"
  popd
  pause
  goto menu
)
if errorlevel 4 (
  call "%ROOT%ssd-boot.cmd"
  goto menu
)
if errorlevel 3 (
  python "%ROOT%firmware\windows\windows_vm.py" --whpx
  goto menu
)
if errorlevel 2 (
  call "%ROOT%ubuntu-boot.cmd"
  goto menu
)
if errorlevel 1 (
  pushd "%ROOT%build"
  "%ROOT%build\Release\xsx.exe" dashboard
  popd
  goto menu
)
