@echo off
setlocal
cd /d "%~dp0"
python firmware\menu.py
if errorlevel 1 (
  echo Check the Milestone 13 prerequisites and build\m13\show.log.
  pause
  exit /b 1
)
