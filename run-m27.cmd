@echo off
setlocal
cd /d "%~dp0"
if /i "%~1"=="--once" (
    python -B m27\monitor.py --once
) else (
    start "" pythonw.exe -B m27\monitor.py --live
)
