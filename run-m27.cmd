@echo off
setlocal
if not "%~1"=="" set "comparison=%~f1"
cd /d "%~dp0"
if "%~1"=="" (
    start "" pythonw.exe m21\monitor.py --handoff
) else (
    start "" pythonw.exe m21\monitor.py --handoff --public-key "%comparison%"
)
