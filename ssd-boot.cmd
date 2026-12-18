@echo off
setlocal
cd /d "%~dp0"
python firmware\signed\ssd.py --boot
if errorlevel 1 pause
