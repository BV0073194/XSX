@echo off
setlocal
cd /d "%~dp0"
python firmware\menu.py --inspector --demo
if errorlevel 1 (
  echo Check README.md and build\m14\show.log.
  pause
  exit /b 1
)
