@echo off
setlocal
cd /d "%~dp0"
set "host=build\candidate\Release\xsx.exe"
if not exist "%host%" set "host=build\Release\xsx.exe"
echo [1/2] WHP recovery staging and XVD integrity check
"%host%" --xbox --startup build\recovery.ntfs
if errorlevel 1 goto failed
echo [2/2] Independent EFI recovery diagnostics
build\firmware.exe recovery
if errorlevel 1 goto failed
exit /b 0
:failed
echo Recovery diagnostics failed. See the output above.
pause
exit /b 1
