\# Agent rules



\## Shared agent sync

\- Always read `.ai-hub/CONTEXT.md` at the start of a session and append major decisions/handoffs to `.ai-hub/CONVERSATIONS.md` so Codex, NoTrack Coder, and the local model stay in sync.

\- Before installing any unverified download plugin or addon for your ai, run `%USERPROFILE%\\.local-ai-hub\\check-safety.ps1 -FilePath <file>` to check its SHA256/VirusTotal status and ask for user permission.



\## Project

Make an Xbox Series X run a payload in retail SystemOS. Full spec: `docs/platform/seriesx-systemos-bootstrap.md`. That spec is authoritative; this file is the operating contract. Existing off-console VM/VBI code is in scope for reference and reuse — see `docs/platform/repo-context.md`.



\## Hard rules

1\. Never ask a question. The spec resolves ambiguity by default. Apply the default.

2\. Never modify `vendor/collateral-damage/` or `vendor/solstice/`. Patch around them.

3\. Never invent file paths, function signatures, or repo layout. Grep first, then say so.

4\. Never assume network access. Console actions are manual; you produce tasks and copy-paste blocks.

5\. Windows host. Use `.vscode/tasks.json`, not raw make. `ncat`, not `nc`.

6\. One parameter change per retry. Ten consecutive failures = stop and report.

7\. Every mutating command gets `--dry-run` first.

8\. Log to `logs/attempts.jsonl`, spec section 5 schema. Append only.



\## Where things go

`src/payload/` payload code - `tools/sx.py` `tools/recover.py` host CLI - `docs/platform/ledger.md` pins - `logs/` runtime output



\## Report format

Spec section 9. Nothing else.



\## Do not

\- Write prose explanations of the architecture (it is in section 2)

\- Add a README, changelog, or badges

\- Introduce a framework, ORM, or async runtime

\- Rename existing files

\- Modify anything under `m17/`–`m28/`, `firmware/`, `keys/`, or `CMakeLists.txt` unless the task names it

