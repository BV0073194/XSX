@echo off
setlocal
cd /d "%~dp0"
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "tools\fix_and_stage.ps1"
set "RESULT=%ERRORLEVEL%"
echo.
echo Diagnostic exit code: %RESULT%
endlocal & exit /b %RESULT%