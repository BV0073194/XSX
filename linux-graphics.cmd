@echo off
setlocal
"%~dp0build\Release\xsx.exe" linux7
if errorlevel 1 (
  echo VM run failed. See README.md for build and WHP prerequisites.
  pause
  exit /b 1
)
