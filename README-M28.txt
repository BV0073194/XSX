M28 Viewer & Schema Bundle (v2)
===============================

Drop-in files (extract into C:\Users\legos\Documents\XSX):
- m28/monitor.py   (includes validate(events_path) for tools/check.ps1)
- run-m28.cmd      (ready to use as-is)

Snippets to append (do NOT overwrite existing repo files if already appended):
- tools/check-m28-snippet.ps1 -> append contents to tools/check.ps1
- ASSUMPTIONS-A16.md          -> append line to ASSUMPTIONS.md

Verify:
  powershell -ExecutionPolicy Bypass -File tools\check.ps1
Launch viewer:
  .\run-m28.cmd
