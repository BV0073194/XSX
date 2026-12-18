@echo off
setlocal
cd /d "%~dp0"
python firmware\signed\ssd.py
if errorlevel 1 pause
