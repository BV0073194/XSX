@echo off
setlocal
"%~dp0build\firmware.exe" show
if errorlevel 1 (
  echo Firmware boot failed. Check build\efi-guest.log and the Milestone 8 prerequisites.
  pause
  exit /b 1
)
