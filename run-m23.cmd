@echo off
cd /d "%~dp0"
for %%F in (build\Release\xsx.exe build\Release\xsx23.exe build\m23\fw.bin build\m22\edk\usr\share\OVMF\OVMF.fd build\pe\sata.img build\recovery.ntfs) do if not exist "%%F" (
  echo Missing %%F. See Milestone 23 in README.md.
  pause
  exit /b 1
)
python m23\ssd.py || exit /b 1
start "" pythonw.exe m23\monitor.py
