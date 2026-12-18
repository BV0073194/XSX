@echo off
setlocal
"%~dp0build\Release\xsx.exe" shell
if errorlevel 1 (
  echo Shell runner failed. See README.md for build and WHP prerequisites.
  pause
  exit /b 1
)
