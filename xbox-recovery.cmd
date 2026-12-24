@echo off
setlocal
cd /d "%~dp0"
set "root=%~dp0"
set "host=%root%build\Release\xsx.exe"
if exist "%root%build\candidate\Release\xsx.exe" set "host=%root%build\candidate\Release\xsx.exe"
if not exist "%host%" (
  echo Missing %host%. Build the Release xsx target first.
  pause
  exit /b 1
)
if not exist "%root%build\recovery.ntfs" (
  echo Missing build\recovery.ntfs. See README.md.
  pause
  exit /b 1
)
echo [1/2] WHP recovery staging and XVD integrity check
"%host%" --xbox --startup "%root%build\recovery.ntfs"
if errorlevel 1 goto failed
echo [2/2] Independent EFI recovery diagnostics
if not exist "%root%build\firmware.exe" (
  echo Missing build\firmware.exe. Build firmware_boot first.
  pause
  exit /b 1
)
"%root%build\firmware.exe" recovery
if errorlevel 1 goto failed
exit /b 0
:failed
echo Recovery diagnostics failed. See the output above.
pause
exit /b 1
