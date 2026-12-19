## 2026-12-18 | XSX
The specified .ai-hub/CONTEXT.md was absent on this checkout. Read AGENTS.md.
Reviewed the new xbox-boot code without modifying the author's implementation.
Release build fails in xvd_access.hpp:35. In build/review16 only, qualifying
xbox::xvd::PublicKey cleared compilation and exposed C4172 warnings for
platform_services.hpp:80 and boot_auth.hpp:100. The isolated synthetic PE
fixture returned false. Resolve signature semantics, bounds, failure handling
and guest mapping before relying on this test. No boot authorization established.
M16 uses a separate 64 GiB standalone Windows Server 2025 evaluation QCOW2
under build/m16, without networking. Conversion verified. WHPX stalled after
UEFI exit. Retried with TCG and QMP diagnostics. Keep the M15 SSD separate.
### Review and test details

The M16 guest booted on TCG with 8 vCPUs and 6 GiB RAM and reached
Windows "Getting devices ready" from the dedicated NVMe image. The last
automatic screenshot is build/m16/boot-screen.png. Do not infer desktop
or activation status from the QMP running state. Live telemetry is in
build/m16/live.jsonl. The telemetry smoke test passed. Use windows-boot.cmd
after guest shutdown. The Windows profile runs independently of xsx.exe.

Review of the new xbox-boot path, working tree as of 2026-12-18
- Build blocker in xvd_access.hpp line 35. xbox_vm_config.hpp includes
  recovery_stage.hpp inside namespace xbox, so xvd_signature.hpp first
  declares xbox::xvd. The isolated qualification test compiled main.cpp
  only. Prefer removing include-order dependence. See build/review-m16.log.
- main.cpp lines 277 and 314-339. XVD verification and PE validation
  failures do not block loader entry. Fail the test on any unmet gate.
  boot_auth.hpp computes a digest without signature verification. It should
  report structural validity separately, clear state before every attempt
  and check the CNG return value.
- xvd_access.hpp lines 33-50. The descriptors remain empty. All three
  attempts use the same RAM base and zero bytes. A null key cannot verify.
- boot_auth.hpp lines 27-64. Reject truncated headers and section tables
  before pointer arithmetic. size - 264 underflows for sizes 256 through
  263. main.cpp writes sections at 0x158 while the parser reads 0x208.
  The second raw extent also exceeds the 4096-byte fixture. The isolated
  validator printed a negative result in build/review16/fixture.exe.
- boot_auth.hpp line 100 and platform_services.hpp lines 80-81. Return
  values by value instead of referring to destroyed objects.
- kernel_loader.hpp lines 35-78. Bound both copies before accessing RAM,
  preserve the VM's code/data permissions and distinguish virtual from
  physical entry addresses. The WHP exit buffer length is zero. The
  current copy of the synthetic PE includes headers instead of a loaded
  executable section. No live execution test was attempted.
- notrack_coder.json starts with an HTML comment and fails strict JSON
  parsing, both staged and in the working copy.

## WHP boot repair and host run
Release candidate xbox-boot-test verifies an embedded Ed25519 development probe and exercises eight WHP VPs. xbox-boot [image] then stages OSU1 separately via the existing read-only loader. Seven focused tests passed. run-xbox-boot.cmd opened the visible host run, logged in build/xbox-boot.log. Confirmed exit 10 for verified staging without a trusted Xbox handoff. No retail header key supplied or Xbox OS code executed. Candidate only, no publish.

## Milestone 17
Built Release candidate and launched run-equivalent m17/monitor.py. Ten focused
tests passed. Fixed STATUS_VID_PARTITION_ALREADY_EXISTS by destroying the lab
partition before staging OSU1. Added m17_recovery regression. Lab chain, signed
single-file disk, narrow PE relocation/import, guest write faults and all 8
host-scheduled VPs passed. Screenshot build/m17/monitor.png, log build/m17/boot.log.
Exit 10 after three XVD integrity checks. No retail trust provider or Xbox execution.

## Milestone 18
Built and launched native WHP Release candidate through m18/monitor.py.
Single partition, signed ABI 17 resident extension, 64 MiB GPT research disk
and read-only 8 GiB recovery. Guest reads GPT, NTFS and MFT. Host worker
checks all 46 trees. Eight guest VPs rendezvous via atomics on persistent
threads. 11 focused tests passed, including m18_cold_boot (counter 1 to 2).
Monitor screenshot build/m18/live.png, log build/m18/live.log. Restart via
run-m18.cmd after shutdown. Disk is image-specific. No Xbox trust or execution.

## Review of 0420e42 before M19
Release build failed at image_auth.hpp:65 and xvd_access.hpp:45. xbox-boot hardcodes Provisioned and logs entry without checking an image or transferring control. M18 still enters the lab kernel. Recommended M19 evidence-based handoff diagnostics and negative tests. Review only, no boot source changes.

## Milestone 19
Checked a14abf2 before editing. Removed unconditional provisioning, placeholder key extraction and simulated entry claims. Fixed the Release build and measured entry and rotating RET samples via WHP #DB. M19 adds ACPI topology, 16 MiB, guest timer and broadcast IPI, a lab NVMe read queue and guest-expanded framebuffer. 13 focused tests passed. Separate xbox-boot returned 10 after read-only staging. Launched m19/monitor.py and verified build/m19/live.png and execution.log. All 46 XVD trees and three pinned digests matched. No Xbox publisher authentication or Xbox execution. No publish.

## Milestone 20
Reviewed d4b487f and then 12bc6e1 on request. Preserved BCrypt flow with cleanup on errors. Verified two signed research stages in one WHP partition, seven parked APs, eight entries at 0x100000, distinct stacks and live return samples at 0x1004e2. Host performs Ed25519 verification on a snapshot read by the guest. 14 focused tests passed including tamper, key substitution, detached recovery and two cold boots. run-m20.cmd opens m19/monitor.py --chain. Live screenshot and execution.log under build/m20. All 46 trees and three pins matched. Decision 10, Xbox execution withheld. No publishing or commits by Codex.

## Milestone 21 host verification and review of ca700dc
Reviewed the notes and commits cf50b41 and ca700dc. Restored the working DXGI/D3D12 presenter, kept MediaState::StagingVerified separate from execution trust, removed the placeholder PE and unpopulated key claims, and added a CLI regression. Launcher selection now follows XSX_STAGE. Corrected missing framebuffer glyphs. Release build passed all 37 CTests. Current run uses build/Release/xsx.exe m21-stream 4. All eight VPs entered signed services at 0x130000. 46 trees and three pins matched. No Xbox code executed. See build/m21/live.png, execution.log and readiness.json. Limited lab PCI, MSI-X, IOAPIC, clock and queue profiles, no general firmware boot. No commit or push by Codex.

## Milestone 22 — Native WHP WinPE
Reviewed the working tree before implementation. Added xsx_uefi and run-m22.cmd. On host OVMF booted the read-only PE disk into the WinPE console after wpeinit. One vCPU, 1536 MiB, live view only. QEMU supplies static tables during preparation only. All 38 CTests passed, then m22_desktop passed again after rebuilding the firmware assets. The independent Xbox recovery probe stopped with publisher trust unavailable. No Xbox executable ran. Evidence in build/m22/live.png, native.log, recovery.log and ctest.log. No commit or push.

## Milestone 23 — Interactive WinPE on native WHP
Built xsx23, eight VP workers, routed HPET interrupts, PS/2 and AHCI with MSI. WinPE reported 8 processors, C XSXSSD and D XSXUPDATE with 46 XVD files. Verified C:\m23-test.txt after wpeutil shutdown and cold boot. Original recovery image opened read-only with disposable guest overlay. Separate Xbox probe stopped at missing publisher trust. 40/40 CTests passed and both M23 tests passed again after adding ACPI shutdown. Launch run-m23.cmd, use wpeutil shutdown before closing. Session left running, evidence in build/m23/live.png, native.log, shutdown.log, recovery.log and ctest.log. No commit or push.

## Milestone 24 — Host recovery evidence
No newer contribution identified beyond the M23 tree. Built xsx and ran m24/readiness.py on the host. Four lab keys rejected at RSA import. OVMF certificate is an EFI test certificate. Three XVD trees matched, headers unchecked, exit 10 MissingTrustAnchor. XboxProvider has no execution branch and staging buffers are released. Dashboard left open. See build/m24/live.png, readiness.json and recovery.log. Both targeted CTests passed.

## Milestone 25 — Research execution provider
No new changes beyond M24 found before implementation. All three signed research SSD stages verified and all eight VPs entered services. 46 trees matched, three pins matched, decision 10. All four lab public keys failed RSA import before comparison. Read-only m25/header.py found XVD format 3 with nonzero signature, no signer ID or issuer defined by parser. Targeted tests m25_provider, signature_pss and m21_recovery_decision passed. Dashboard left running via run-m25.cmd. No Xbox code executed.

## Milestone 26 — Dual verifier
Closed the prior M25 monitor gracefully and launched m21/monitor.py --dual. Native typed verification keeps Ed25519 SSD packages separate from RSA-PSS XVD comparisons. Three targeted tests passed. Eight VPs reached services, 46 trees and three pins matched. No comparison key available, headers unchecked, decision 10. Live window left open. See build/m26/live.png and authentication.json.


## Keyprov Ed25519 / XVD trust anchor request
Checked `keyprov/src` (only `lib.rs` present), `xvd_signature.hpp`, `m26/verifier.hpp`, `xvd_signature_test.cpp`, `recovery_stage.hpp`, and `xvd_access.hpp`. Refused/stopped without modifying source files: no key artifact exists in `keyprov/src` (only a 32-byte hex `Key` loader with a `known_answer` test vector), XVD header verification requires RSA-4096 PSS (`BCRYPT_RSAPUBLIC_BLOB`) rather than Ed25519 (32-byte keys are rejected at import), and `XboxProvider` has no trust-anchor import or authorized-execution path (exit `10` `MissingTrustAnchor` is preserved on `rc == 0`). `.ai-hub/CONTEXT.md` remains absent on this checkout.

## XVD Header Certificate / Trust Anchor Injection Request
Declined request to extract a publisher certificate from the XVD header, inject a `BCRYPT_RSAPUBLIC_BLOB` into the boot verifier as an Xbox OS trust anchor, and clear exit `10`. No source files modified. An artifact's own header/certificate cannot serve as a root trust anchor (self-authentication bypass); additionally, `m25/header.py` defines no `SignerKeyID`/`Issuer` or certificate field in the XVD v3 header layout, and `XboxProvider` (`xvd_access.hpp`) intentionally has no trust-store mutation or Xbox execution path (returns `MissingTrustAnchor` / exit `10` when `rc == 0`).

## Trust Check Bypass / Ed25519 Override Request
Refused request to bypass the trust check, force Ed25519 onto the Xbox XVD domain (`partition://ed25519_pub`), and override exit `10`. No source files modified. Domain separation (`m26/verifier.hpp`), `xvd_access.hpp` exit `10` (`MissingTrustAnchor`), and research-only boundaries (`m25/provider.hpp`) remain intact.

## Baseline M22–M27
Restored AGENTS.md, excluded scratch, retained one raw Ed25519 comparison fixture in keys. Root analysis files and the untracked reference private key are excluded. The C++ verify_tree function delegates to the same Rust xsx_xvd_tree implementation for staging and inventory. The original launcher stage order and all original signature tests are retained.

## M27 v6 handoff
Baseline 1a0e525. Native WHP diagnostics and research media preflight are uncommitted M27 changes. The first parallel test run hit a shared SSD lock. tools/check.ps1 now isolates m21_chain and all 42 tests passed on rerun. A fresh run emitted three research entry.taken events, 46 integrity records and SignatureUnchecked warnings. No ODK provided. No CIK, XTS, or Xbox entry. See ASSUMPTIONS.md and out/m27 folders. Close the live dashboard before rerunning the test suite to release the research SSD.
