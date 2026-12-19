"""Milestone 27 launcher delegating to the unified handoff dashboard."""
from pathlib import Path
import runpy
import sys

ROOT = Path(__file__).resolve().parents[1]
if "--handoff" not in sys.argv:
    sys.argv.append("--handoff")
runpy.run_path(str(ROOT / "m21/monitor.py"), run_name="__main__")
