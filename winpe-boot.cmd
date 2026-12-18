@echo off
setlocal
cd /d "%~dp0"
if not exist build\pe\sata.img (
  python firmware\winpe.py
  if errorlevel 1 goto failed
)
python firmware\pe_boot.py
if not errorlevel 1 exit /b 0
:failed
echo Check the Milestone 9 instructions in README.md.
pause
exit /b 1
