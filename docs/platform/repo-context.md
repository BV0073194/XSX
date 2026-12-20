# Repo context

Pre-existing, in scope for reference. Do not rewrite.

| Area | What it is | Relation to spec |
|---|---|---|
| `m17/`-`m28/` | Milestone increments, off-console boot lab | PLAT-SX-002, reference only |
| `m28/systemos-inquiry.md`, `m28/platform.md` | SystemOS recon, platform notes | Cite, do not duplicate |
| `vm64.hpp`, `smplinux.hpp`, `xbox_vm_config.hpp`, `lab_boot.hpp` | Guest VM, config, boot path | Tier 2 reference |
| `trust_probe.cpp`, `image_auth.hpp`, `boot_auth.hpp`, `xvd_signature.hpp`, `xvd_access.hpp` | Trust/signature probing, XVD | Tier 2 reference |
| `recovery_stage.hpp`, `recovery_index.hpp`, `recovery_guest.cpp` | Recovery staging | Tier 2, not a Tier 1 dependency |
| `accelerated.hpp`, `scanout.hpp`, `xsx_gpu.h` | GPU/scanout | Untouched by Tier 1 |
| `OSU1_ZipDrop/` | Offline update payloads, gitignored | Build gate source |
| `keys/` | `tools/check.ps1` checks the research public key. The build signer generates fresh Ed25519 keys in memory. | The local `private.pem` is ignored. Earlier commits still contain it. |
| `CMakeLists.txt`, `build/` | Host build | Untouched by Tier 1 |
| `.ai-hub/` | Cross-agent context and handoff log | Read at session start |

Rule: Tier 1 is C, driven by `tools/sx.py`. It does not link against CMake targets. Reuse `m28/` notes as reading material, never as build inputs.
