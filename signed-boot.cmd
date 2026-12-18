@echo off
setlocal
cd /d "%~dp0"
python firmware\signed\boot.py
if errorlevel 1 (
  echo Check the Milestone 11 prerequisites and build\signed-show.log.
  pause
  exit /b 1
)
