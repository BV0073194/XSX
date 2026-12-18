@echo off
setlocal
cd /d "%~dp0"
python firmware\windows\windows_vm.py
if errorlevel 1 (
 echo Check build\m16\live-qemu.log
 pause
)
