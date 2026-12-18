@echo off
setlocal
cd /d "%~dp0"
python firmware\signed\boot.py --platform
if errorlevel 1 (
  echo Check the Milestone 12 prerequisites and build\m12\signed-show.log.
  pause
  exit /b 1
)
