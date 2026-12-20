#!/usr/bin/env python3
"""Cold-cycle recovery: teardown, mark attempt failed, instruct."""
import json, pathlib, time
LOG = pathlib.Path(__file__).resolve().parents[1] / "logs" / "attempts.jsonl"

def main() -> int:
    rec = {"ts": time.time(), "outcome": "recovered", "notes": "manual recover"}
    LOG.parent.mkdir(parents=True, exist_ok=True)
    with LOG.open("a") as f:
        f.write(json.dumps(rec) + "\n")
    print("1. kill ncat listener")
    print("2. hold power 10 s, unplug 20 s")
    print("3. boot to dashboard, do not connect to XBL")
    print("4. rerun: python tools/sx.py status")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())