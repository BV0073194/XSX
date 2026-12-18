@echo off
title XSX-VM   /   Windows PE   /   Recovery drive inspection
wpeinit
setlocal EnableDelayedExpansion
set "volume="
for /l %%i in (1,1,3) do (
  for %%D in (C D E F G H I J K L M N O P Q R S T U V W Y Z) do if exist "%%D:\$SystemUpdate\ScarlettHost.xvd" (
    set "volume=%%D:"
    goto :found
  )
  >X:\scan.txt echo rescan
  diskpart /s X:\scan.txt >nul
)
echo No Xbox recovery volume found
echo list volume >X:\scan.txt
diskpart /s X:\scan.txt
exit /b 1
:found
for %%B in (C D E F G H I J K L M N O P Q R S T U V W Y Z) do if exist "%%B:\SCAN.FLG" if exist "X:\Windows\System32\XSXScan.exe" (
  echo Starting Xbox recovery inspector...
  start "" /wait X:\Windows\System32\XSXScan.exe %volume%\$SystemUpdate
  goto :summary
)
:summary
cls
echo   XSX-VM    /    MILESTONE 13    /    WINDOWS PE
ver
echo   Logical processors    %NUMBER_OF_PROCESSORS%
echo.
echo   Xbox recovery media    %volume%\$SystemUpdate
echo   NVMe snapshot   /   Changes discarded on shutdown
echo.
pushd "%volume%\$SystemUpdate"
set /a files=0 >nul
for %%F in (*.xvd) do set /a files+=1 >nul
echo   XVD files found     !files!
echo.
for %%F in (updater.xvd ScarlettHost.xvd system.xvd) do if exist "%%F" echo   %%~zF bytes    %%F
echo.
echo   Type dir %volume%\$SystemUpdate to inspect the full directory.
echo   Type wpeutil shutdown to exit.
echo.
endlocal
