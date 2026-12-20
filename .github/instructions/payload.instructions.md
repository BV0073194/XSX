---
applyTo: "src/payload/**"
---
- Entry is `payload_entry()` in `payload_entry.c`. It wraps `post_exploit()`. Do not rename or change its signature.
- No allocations that assume the exploit heap state survives. Re-read `post_exploit.c` before each change.
- Everything is in-memory: HVCI blocks unsigned executable pages, so no driver installs.
- Compute and log SHA-256 of every produced binary.
- Keep C11, no dependencies beyond what `vendor/` already pulls in.