$ErrorActionPreference = 'Stop'
$stage = Join-Path $env:TEMP 'xsx-kit'
$zip   = Join-Path ([Environment]::GetFolderPath('Desktop')) 'xsx-agent-kit.zip'
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Path $stage -Force | Out-Null

function W($rel, $content) {
  $p = Join-Path $stage $rel
  New-Item -ItemType Directory -Path (Split-Path $p) -Force | Out-Null
  [IO.File]::WriteAllText($p, $content, (New-Object Text.UTF8Encoding $false))
}

W 'AGENTS.md' @'
# Agent rules

Project: make an Xbox Series X run a payload in retail SystemOS. Full spec: `docs/platform/seriesx-systemos-bootstrap.md`. That spec is authoritative; this file is the operating contract.

## Hard rules
1. Never ask a question. The spec resolves ambiguity by default. Apply the default.
2. Never modify `vendor/collateral-damage/` or `vendor/solstice/`. Patch around them.
3. Never invent file paths, function signatures, or repo layout. If a symbol is missing, grep for it, then say so.
4. Never assume network access. There is no LAN from cloud runs. Console actions are manual; you produce tasks and copy-paste blocks.
5. Windows host. Use `.vscode/tasks.json`, not raw make. `ncat`, not `nc`.
6. One parameter change per retry. Ten consecutive failures = stop and report.
7. Every mutating command gets `--dry-run` first.
8. Log to `logs/attempts.jsonl` in the schema in the spec, section 5. Append only.

## Where things go
`src/payload/` payload code - `tools/` host CLI - `docs/platform/ledger.md` pins - `logs/` runtime output

## Report format
Spec section 9. Nothing else.

## Do not
- Write prose explanations of the architecture (it is in section 2)
- Add a README, changelog, or badges
- Introduce a framework, ORM, or async runtime
- Rename existing files
'@

W '.github/copilot-instructions.md' @'
Read `AGENTS.md` first, then `docs/platform/seriesx-systemos-bootstrap.md`. The spec wins over anything in chat history.

- Tier 1 = SystemOS kernel exploit, gated to builds 25398.4478 / .4908 / .4909. That is the only tier to build for.
- `vendor/` is read-only. `post_exploit()` is wrapped by `payload_entry()`; never edit the wrapper's ABI.
- Work in small diffs. Show the diff before writing.
- Use tasks from `.vscode/tasks.json`. If a task is missing, add it rather than typing a shell command.
- Do not ask clarifying questions. Defaults are in spec section 10.
'@

W '.github/instructions/payload.instructions.md' @'
---
applyTo: "src/payload/**"
---
- Entry is `payload_entry()` in `payload_entry.c`. It wraps `post_exploit()`. Do not rename or change its signature.
- No allocations that assume the exploit heap state survives. Re-read `post_exploit.c` before each change.
- Everything is in-memory: HVCI blocks unsigned executable pages, so no driver installs.
- Compute and log SHA-256 of every produced binary.
- Keep C11, no dependencies beyond what `vendor/` already pulls in.
'@

W '.vscode/tasks.json' @'
{
  "version": "2.0.0",
  "tasks": [
    { "label": "sx:stage",   "type": "shell", "command": "python tools/sx.py stage ${input:route} --dry-run" },
    { "label": "sx:serve",   "type": "shell", "command": "python tools/sx.py serve", "isBackground": true },
    { "label": "sx:run",     "type": "shell", "command": "ncat -lvnp 7070" },
    { "label": "sx:collect", "type": "shell", "command": "python tools/sx.py collect" },
    { "label": "sx:recover", "type": "shell", "command": "python tools/recover.py" }
  ],
  "inputs": [
    { "id": "route", "type": "pickString", "options": ["A", "B"], "default": "B" }
  ]
}
'@

W '.vscode/settings.json' @'
{
  "chat.useAgentsMdFile": true,
  "chat.useNestedAgentsMdFiles": true,
  "chat.instructionsFilesLocations": { ".github/instructions": true }
}
'@

W '.gitignore' @'
out/
bin/
logs/*.jsonl
*.log
'@

W 'logs/.gitkeep' ''

W 'PLACE.txt' @'
xsx-agent-kit
=============

Extract over C:\Users\legos\Documents\XSX. Every path below is relative to that root.

  AGENTS.md                                   -> C:\Users\legos\Documents\XSX\AGENTS.md
  .github\copilot-instructions.md             -> C:\Users\legos\Documents\XSX\.github\copilot-instructions.md
  .github\instructions\payload.instructions.md-> C:\Users\legos\Documents\XSX\.github\instructions\payload.instructions.md
  .vscode\tasks.json                          -> C:\Users\legos\Documents\XSX\.vscode\tasks.json
  .vscode\settings.json                       -> merge, do not overwrite, if one exists
  docs\platform\*                             -> C:\Users\legos\Documents\XSX\docs\platform\
  src\payload\payload_entry.c                 -> C:\Users\legos\Documents\XSX\src\payload\payload_entry.c
  tools\sx.py                                 -> C:\Users\legos\Documents\XSX\tools\sx.py
  tools\recover.py                            -> C:\Users\legos\Documents\XSX\tools\recover.py
  logs\.gitkeep                               -> C:\Users\legos\Documents\XSX\logs\.gitkeep

Order of operations:
1. Extract.
2. dir /a to confirm .github and .vscode landed (Explorer hides dotfolders).
3. git add -A ; git commit -m "agent kit".
4. Push if you are using github.com Copilot, so #file: resolves.
5. Re-send the context-reset message.
'@

W 'docs/platform/ledger.md' @'
# Ledger

Append only. One row per pinned artifact or console interaction.

| ts | item | value | note |
|---|---|---|---|
| TODO | collateral-damage SHA | TODO | pin before first prompt |
| TODO | solstice SHA | TODO | pin before first prompt |
| TODO | target build | TODO | must be 25398.4478 / .4908 / .4909 |
| TODO | host ncat version | TODO | |
'@

W 'docs/platform/seriesx-systemos-bootstrap.md' @'
# Series X - Retail SystemOS Untrusted Boot

Doc ID: PLAT-SX-001
Status: authoritative. Supersedes chat history, forum posts, prior agent output.

## 0. Agent contract
1. Do not ask clarifying questions. Every ambiguity is resolved by a default in section 10.
2. Do not re-derive the threat model. Section 2 is ground truth.
3. Do not propose PS4/PS5/Xbox 360/One analogies unless drawn here.
4. Scope is fixed (section 1). Anything else is a follow-up ticket.
5. All deliverables land in the paths in section 7.
6. Pin commit SHA, tool version, console build for every artifact in docs/platform/ledger.md.
7. Report in the section 9 format.
8. Nondeterministic steps are retried per section 6, not declared broken.

## 1. Objective and scope
Objective: get an Xbox Series X (Anaconda; Series S/Lockhart is the same class) to boot retail SystemOS with attacker code at the highest privilege reachable, with the trust chain either subverted or provably not load-bearing.

"Bootable" means: console powers on into retail SystemOS and, without Dev Mode being required for the payload, an external host can push and execute a payload that survives normal app lifecycle.

In scope: SystemOS guest-kernel code execution (Tier 1); host staging, loaders, payload ABI, automation, logging, recovery; hardware fault-injection path and Scarlett porting plan (Tier 2).
Out of scope: off-console boot (QEMU/PC) = PLAT-SX-002; GameOS; game dumping; Dev Mode as a shipping target; accounts/XBL; emulation; UI polish.

Hard constraint: the console must never reach Xbox Live until Tier 1 is confirmed and a recovery image exists. One silent update deletes the attack surface.

## 2. Ground truth: boot chain
Ordered, each layer verifies the next; later layers cannot weaken earlier ones.
1. Boot ROM (~64 KB, ~19 KB code), SP mask ROM: immutable, dual RSA+ECC, MPU isolation, ECC fetch, no JTAG/UART, randomized delays
2. SP1 bootloader in flash: decrypted by ROM, ROM signature check
3. SP firmware / key ladder: eFUSEs, per-console secrets
4. UEFI (Scarlett): signed, Secure Boot DB
5. Hyper-V hypervisor: own signature, enforces HVCI on guests
6. HostOS root partition: hypervisor policy
7. SystemOS guest VM: HVCI, VTL, code-integrity policy
8. GameOS guest VM: same

Consequences:
- A SystemOS exploit is a guest exploit. It never touches layers 1-6. The exploit is contained, not authoritative.
- All storage is per-console keyed (XVD). An eMMC dump alone is ciphertext.
- HVCI blocks unsigned kernel code pages, so payloads patch in memory and cannot install drivers.
- Series X|S ROMs are hardened vs the 2013 One: revised ROM, active glitch monitors, different rails and SP firmware. The Bliss double-glitch (MPU-skip + memcpy header PC hijack) is a fat-One result; parameters do not transfer.
- Collateral Damage (CVE-2024-30088) is the only public Series X path and is kernel-build-gated: 25398.4478, 25398.4908, 25398.4909. Newer builds are patched.

## 3. Tier model
Tier 0 Dev Mode: official, sandboxed, unsigned UWP only. Baseline, never the answer.
Tier 1 SystemOS kernel exploit (Collateral Damage): SYSTEM in SystemOS, unsigned PE over network, no hypervisor break. Default target. Gated kernels only.
Tier 2 SP boot ROM fault injection: full chain compromise, unsigned UEFI, patched hypervisor. Unproven publicly on Scarlett. Only after Tier 1 is green and a second unit exists.

Selection: gated build -> Tier 1. Patched build and Dev Mode acceptable -> Tier 0. Tier 2 runs parallel.

## 4. Tier 1 procedure
Entry point is the Game Script UWP app. Route A full-trust explorer (preferred): drop gamescript_autosave.txt, stage2.bin, run.exe into
Q:\Users\UserMgr0\AppData\Local\Packages\27878ConstantineTarasenko.458004FD2C47C_c8b3w9r5va522\LocalState\
Route B HID keyboard injector: type contents of gamescript_autosave_network.txt into the Game Script window; serve payloads with payload_server_win_x64.exe --stage2 stage2.bin --run run.exe

Common:
1. Line 7 of the autosave script = host LAN IP. Static IP the host.
2. Listener on 7070 (ncat -lvnp 7070).
3. Game Script: Show Code Run window -> Run code once.
4. Success = banner "Collateral Damage - @carrot_c4k3 & @landaire (exploits.forsale)", then "Exploit succeeded! Running payload!", then an S:\> prompt.
5. Payload entry is post_exploit() in post_exploit.c. First-stage payloads, PE loader, network loader come from the solstice repo; vendor it.
6. On success immediately ledger build, kernel base, payload hash.

## 5. Interfaces
- ABI: post_exploit() is the only stable entry. Wrap behind payload_entry(). No ABI break without a doc bump.
- Transport: TCP 7070, length-prefixed frames, stage2.bin then run.exe. Loader re-runnable without host restart.
- Host CLI: tools/sx.py - stage, serve, run, collect, status. Idempotent, --dry-run on mutating subcommands.
- Recovery: tools/recover.py - cold-cycle sequence, listener teardown, ledger append, mark attempt failed.
- Logging: JSONL to logs/attempts.jsonl. Fields ts, build, tier, route, attempt_n, outcome, duration_ms, kernel_base, payload_sha256, notes.

## 6. Failure modes
Exploit is unreliable: CPU side channel plus race. Failures report over network or hard-crash the console. Expected, not a bug.

| Symptom | Action |
|---|---|
| No banner in 30 s | tear down, cold-cycle, retry |
| "Exploit succeeded" then hang | payload fault, check ABI, retry |
| Console reboots itself | normal race loss, wait for full boot, retry |
| 3 consecutive failures, same params | vary exactly one parameter, log which |
| 10 consecutive failures | stop, write up, no blind tuning |

Never retry faster than boot-to-dashboard. Never leave a listener bound across a reboot.

## 7. Layout
docs/platform/seriesx-systemos-bootstrap.md
docs/platform/ledger.md
src/payload/payload_entry.c
src/payload/stage2.c
vendor/collateral-damage/
vendor/solstice/
tools/sx.py
tools/recover.py
logs/attempts.jsonl
Makefile

make stage copies to LocalState (A) or renders HID text (B). make run starts listener and exploit. No other entry points.

## 8. Acceptance criteria
- Banner + S:\> reproduced on target build 3+ times, ledgered
- payload_entry() executes with SYSTEM token, hash verified host-side
- 10 consecutive cycles without reflash
- Recovery exercised from hard-crash state
- XBL blocked and verified for the whole window
- Tier 2 status documented: unbroken mitigations, next glitch campaign parameter space

## 9. Report format
TIER: n | BUILD: x | ROUTE: A|B | ATTEMPTS: n
OUTCOME: pass|fail
EVIDENCE: ledger lines, hashes, transcript path
DELTA: files added/changed, pinned SHAs
BLOCKERS: one line each, or none
NEXT: single concrete step

## 10. Assumptions - apply, do not ask
- Retail, non-dev Series X. Series S notes apply identically.
- Console is at a gated kernel or will be restored to one.
- Windows x64 host, same L2 segment, static IP.
- A full-trust explorer may be absent, so Route B is always the fallback.
- Physical access and cold-cycle on demand.
- Dev Mode available, not the goal.
- Tier 2 hardware exists, not yet characterized for Scarlett.
'@

W 'src/payload/payload_entry.c' @'
/* Stable entry wrapper. post_exploit() lives in vendor/collateral-damage.
   Do not change this signature. See docs/platform/seriesx-systemos-bootstrap.md s5. */
#include <stdint.h>
#include <stddef.h>

void post_exploit(void);

__declspec(dllexport) int payload_entry(void *ctx, size_t ctx_len)
{
    (void)ctx; (void)ctx_len;
    post_exploit();
    return 0;
}
'@

W 'tools/sx.py' @'
#!/usr/bin/env python3
"""Host CLI. Subcommands: stage, serve, run, collect, status."""
import argparse, hashlib, json, pathlib, socket, sys, time

ROOT = pathlib.Path(__file__).resolve().parents[1]
LOG = ROOT / "logs" / "attempts.jsonl"
LOCALSTATE = (r"Q:\Users\UserMgr0\AppData\Local\Packages"
              r"\27878ConstantineTarasenko.458004FD2C47C_c8b3w9r5va522\LocalState")

def sha(p: pathlib.Path) -> str:
    return hashlib.sha256(p.read_bytes()).hexdigest()

def log(rec: dict) -> None:
    LOG.parent.mkdir(parents=True, exist_ok=True)
    with LOG.open("a") as f:
        f.write(json.dumps(rec) + "\n")

def cmd_stage(a) -> int:
    files = ["gamescript_autosave.txt", "stage2.bin", "run.exe"]
    for f in files:
        p = ROOT / f
        print(f"{'ok  ' if p.exists() else 'MISS'} {f}")
    if a.dry_run:
        print(f"target: {LOCALSTATE}"); return 0
    dest = pathlib.Path(LOCALSTATE)
    if not dest.exists():
        print(f"LocalState not reachable: {dest}", file=sys.stderr); return 1
    for f in files:
        src = ROOT / f
        if src.exists():
            (dest / f).write_bytes(src.read_bytes())
            print(f"copied {f}")
    return 0

def cmd_serve(a) -> int:
    for f in ("stage2.bin", "run.exe"):
        p = ROOT / f
        if p.exists():
            print(f"{f} sha256={sha(p)}")
        else:
            print(f"MISS {f}", file=sys.stderr); return 1
    print("serve not implemented yet - see spec s5"); return 0

def cmd_run(a) -> int:
    print("start listener: ncat -lvnp 7070")
    print("then: Game Script -> Show Code Run window -> Run code once")
    return 0

def cmd_collect(a) -> int:
    if not LOG.exists():
        print("no attempts logged"); return 0
    print(LOG.read_text()); return 0

def cmd_status(a) -> int:
    print(f"root={ROOT}")
    print(f"attempts={sum(1 for _ in LOG.open()) if LOG.exists() else 0}")
    return 0

def main() -> int:
    ap = argparse.ArgumentParser(prog="sx")
    ap.add_argument("--dry-run", action="store_true")
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("stage"); p.add_argument("route", choices=["A", "B"]); p.set_defaults(fn=cmd_stage)
    sub.add_parser("serve").set_defaults(fn=cmd_serve)
    sub.add_parser("run").set_defaults(fn=cmd_run)
    sub.add_parser("collect").set_defaults(fn=cmd_collect)
    sub.add_parser("status").set_defaults(fn=cmd_status)
    a = ap.parse_args()
    return a.fn(a)

if __name__ == "__main__":
    raise SystemExit(main())
'@

W 'tools/recover.py' @'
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
'@

if (Test-Path $zip) { Remove-Item $zip -Force }
Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $zip -CompressionLevel Optimal
Write-Host "`nwrote $zip"
Get-FileHash $zip -Algorithm SHA256 | Format-List
Get-ChildItem $stage -Recurse -File | ForEach-Object { $_.FullName.Substring($stage.Length + 1) }