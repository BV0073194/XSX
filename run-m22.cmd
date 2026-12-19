@echo off
cd /d "%~dp0"
for %%F in (build\Release\xsx.exe build\Release\xsx_uefi.exe build\m22\fw.bin build\m22\edk\usr\share\OVMF\OVMF.fd build\pe\sata.img) do if not exist "%%F" (
  echo Missing %%F. See Milestone 22 in README.md.
  pause
  exit /b 1
)
start "" pythonw.exe m22\monitor.py
