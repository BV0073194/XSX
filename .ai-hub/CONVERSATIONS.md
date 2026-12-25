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

## M28 headless inventory
M28 --once reuses m27.monitor.run and publishes validated native JSONL. validate(path) retains file counting and now accepts individual records with an optional synthetic flag. Unchanged tools/check.ps1 exited 0 including all 42 CTests and 46/46 media trees. Evidence in out/m28/20261219T015022535525Z. No ODK supplied.

## M28 regression tests
Run python -B -m unittest -v m28.test_monitor separately from tools/check.ps1. All 9 passed, including isolated --once tests with a mocked native runner. The unchanged full script passed all 42 CTests and real WHP inventory in out/m28/20261219T015244132246Z.

## M28 automated regression suite
tools/check.ps1 now runs python -B -m unittest -v m28.test_monitor via Invoke-Checked before building, including in Quick mode. All 9 Python tests and 42 CTests passed, full script exit 0. A separate simulated Python exit 1 stopped the script before the build.

## M28 viewer regression coverage
Three withdrawn Tk tests cover subject/status filtering, clearing, and Refresh preserving the query while replacing both tabs. All 12 Python tests and 42 CTests passed. First run failed fresh M27 WHP with incomplete handoff or inventory. Unchanged full script passed on retry, out/m28/20261219T015757175954Z.

## M28 public signature diagnostics
Run wsl.exe -d Ubuntu -- python3 -B -m m28.signature_audit OSU1_ZipDrop/OSU1.zip with optional --public-key PATH (WSL path, public RSA-4096 CNG/PEM/DER). Exit 0 indicates header matches only, 1 failure, 2 unchecked or usage error. GreenXvdPublicKey community fingerprint cannot establish publisher trust. All 46 OSU headers unchecked without key. Separate WSL suite m28.test_signature_audit passed 3 tests. Unchanged tools/check.ps1 passed 12 monitor tests and 42 CTests. No boot policy changes.

## Automated WSL signature regression tests
tools/check.ps1 now runs m28.test_signature_audit via Ubuntu WSL and Invoke-Checked before building. A simulated exit 7 stopped the script. Full run passed 12 monitor tests, 3 signature tests and 42 CTests with script exit 0.

## M28 signature column integration
Use Public key… in the viewer or run python -B m28/monitor.py --public-key PATH [--archive ZIP]. The Ubuntu WSL verifier hashes complete OSU1 members in the background. Only same-name, same-digest XVDs receive comparison results. Refresh repeats the comparison and Clear key restores recorded values. No changes to native JSONL, --once, publisher trust, boot authorization or synthetic controls.
Full tools/check.ps1 exited 0 with 14 monitor, 5 signature and 42 CTest passes. In a separate test all 46 real files matched the inventory digests and rejected an unrelated ephemeral key. A signed test archive produced 43 Match, one Mismatch, one MissingSignature and one SourceMismatch. No authenticated Xbox publisher key supplied.

## Automatic signed-archive viewer test
tools/check.ps1 now invokes m28.test_signature_viewer before the build in both modes. The new test uses a temporary 46-member archive, ephemeral WSL signer, actual WSL verifier and hidden Windows Tk viewer. It checks 43 matches, one mismatch, one missing signature, one source mismatch, invalid-key refresh, synthetic isolation and unchanged logs. A simulated exit 7 at the new step stopped the script. Full run passed 14 monitor, 5 signature, 1 viewer and 42 CTests, script exit 0. Native evidence out/m28/20261219T055843488871Z still reports PlatformUnavailable. This is no evidence of Xbox Home execution.

## WHP research platform input and M28 evidence
M27 reports platform services absent by design after the research handoff. Xbox recovery still stops at publisher trust, with no authorized package access or console boot interface. See m28/platform.md. Run build/Release/xsx.exe platform-input to exercise keyboard and XInput with the independent signed probe. The existing signed_probe CTest now checks guest input, simulated controller hotplug, stale and invalid requests and D3D12 readback. Physical gamepad not tested. M28 --once now records platform.json and research.ppm alongside unchanged native events. The Platform button verifies the frame against the report and session records. Full tools/check.ps1 exited 0 with 42 CTests and 26 Python tests passing. out/m28/20261219T060818306971Z recorded 51 research frames, 50 changes and 46 integrity checks. No m17 through m27 source changes in this task and no Xbox OS or Home entry.

## Console boot research, UEFI handoff and Desktop launcher
Reviewed both supplied Xbox XML maps as reference material and checked their bootchain claims against the public sources in m28/platform.md. Xbox One community diagrams and the GDK Game OS APIs do not specify a retail Series X SystemOS handoff for this host. The M11/M12/M15 research kernel now checks the UEFI memory map and retries ExitBootServices only for a stale key. Fixed the Windows SDK include order in firmware/inspector.cpp for the optional tools. Clean Release build and auxiliary targets including both WinPE menus passed. The repository-local WSL QEMU test used the existing OVMF with the rebuilt M11 and M12 images. Both signed boots passed and both tampered kernels were rejected before entry.

The Desktop XSX-VM.lnk calls launch-xsx.ps1. It builds the current local xsx target, captures a new session and opens M28 with that exact log. The actual shortcut opened out/m28/20261219T141748637328Z and exited cleanly. Platform > Check boot media and python -B m28/monitor.py --boot-media compare existing ZIP members to native records. All four host, system and offline updater files matched by size and full SHA-256. The system.xvd header declares 45,060,096 user-data bytes. No boot image contents, publisher trust or Home execution established.

Full tools/check.ps1 exited 0. All 42 CTests, 31 Python tests and 12 UEFI handoff cases passed. See build/check-boot-services.log and out/m28/20261219T141701567301Z/platform.json. No edits under m17 through m27. Existing negative checks remain required and the native result is PlatformUnavailable.

## Standalone SystemOS VBI investigation
Used the supplied xbox_research_knowledge_map_v3.0.xml and xbox_research_merge.xml and checked the linked community VBI field table. The original external XML directory was unavailable at the final recheck. The research assumptions and source links are in m28/platform.md. M28 Platform > Inspect VBI and python -B m28/monitor.py --vbi FILE inspect a standalone image without loading it. The limited profile assumes little-endian VBI1 and file-relative offsets. The 23 directory slots are separate from the example module counts. The optional --boot-media comparison checks all four recovery packages against their session size and SHA-256 before comparing the standalone length and digest to the unauthenticated system.xvd fields. No native evidence or authorization policy changes.

Clean Release build and 11 optional targets passed. Full tools/check.ps1 exited 0 with all 42 CTests, 39 Python tests including 8 new VBI cases and 12 UEFI handoff cases passing. Logs are build/rebuild-vbi.log, build/check-vbi.log and build/vbi-media-check.log. Fresh evidence out/m28/20261220T021707556999Z recorded 46 verified ciphertext trees, 49 frames and 48 changes. The archive contains no standalone VBI. The system.xvd header declares 45,060,096 user-data bytes and has a nonzero UserDataHash. An inert file of exactly that size failed the comparison with exit 2. No authenticated Series X VBI was available, no decryption or Xbox OS entry occurred, and the native decision remains PlatformUnavailable. The pre-existing m17 through m27 diff was unchanged.

## SystemOS user-data access
Used the earlier read of both named XML research maps because their external source paths are no longer available. The cited community VBI article and Microsoft title storage and DLC APIs provide no documented host reader for this retail SystemOS package. No authorized provider is configured. M28 Platform > Check SystemOS access and python -B m28/monitor.py --system-vbi now verify the current inventory and four package identities before reporting whether a provider can read the user data. m28/system_vbi.py defines a read-only interface for trusted application code. Only synthetic tests exercise a returned stream. A provider would independently authorize the exact package. No secret input, executable discovery, persistent VBI export or execution grant.

The clean Release build and 11 optional targets passed. Full tools/check.ps1 exited 0 with 42 CTests, 46 Python tests including 7 new provider checks and 12 UEFI cases. CLI exit 10 and the viewer both reported ProviderUnavailable on out/m28/20261220T022411016001Z. All four session files remained identical. No SystemOS VBI access, decryption or Home boot occurred. Existing m17 through m27 diff remained unchanged. See build/rebuild-system-vbi.log, build/check-system-vbi.log, build/system-vbi-access.log and m28/platform.md.

## Authorized provider availability and host integration
No publicly documented Microsoft retail SystemOS reader was found. Standard GDK/XDK installation locations, environment indicators and console commands were absent on this host. Microsoft provides partner support routes for eligibility questions. A local inquiry draft is in m28/systemos-inquiry.md. Nothing was sent. See m28/platform.md for the links and usage.

Both the M28 interface and its headless entry point now accept a provider from a trusted application through monitor.main(argv, system_provider=adapter). The normal launcher stays unprovisioned. Four additional tests check explicit reads, no retained adapter, invalid media, failure handling and clearing earlier viewer results. Only synthetic streams tested the positive path. The real system.xvd decision on out/m28/20261220T022908618388Z was ProviderUnavailable (CLI exit 10), identical in the GUI. All four session files remained unchanged. No Xbox VBI was read or executed. No m17 through m27 edits and no changes to existing checks.

Clean Release build and 11 auxiliary targets passed. Full tools/check.ps1 exited 0 with all 42 CTests, 50 Python tests and 12 UEFI cases passing. See build/rebuild-provider.log, build/check-provider.log and build/provider-verification.log.

## 2026-12-20 | Microsoft authorization routes and PC-only Home options
The user confirmed PC only. Microsoft lists ID@Xbox.com for console questions. Ask for a referral for non-game SystemOS research. IPLA@microsoft.com and the licensing inquiry form's Other category are secondary routes. No public approval checklist for running retail SystemOS on Windows was found. Game partner onboarding and limited sandbox services do not establish this permission. Updated m28/platform.md and m28/systemos-inquiry.md, and created the verified unsent build/SystemOS-inquiry.eml. No message or application was sent.

The real system.xvd check returned ProviderUnavailable, execution_authorized false, exit 10. All four files in out/m28/20261220T022908618388Z retained their hashes. Windows reported gaming full-screen support true and active false via the documented API. Xbox mode is a Windows launcher. No SystemOS boot occurred. No settings, VM launcher, program code, checks or m17 through m27 files were changed. Verified draft, local links and whitespace. No rebuild or full suite for this documentation-only update.

## 2026-12-20 | Xbox research inquiries submitted and research boot verification
With explicit user authorization, separate introductory requests were sent to ID@Xbox.com and IPLA@microsoft.com. Both Microsoft teams confirmed receipt automatically and indicated about three business days for a response. No human decision or permission has arrived. The old draft is reference material. Do not resend it. No attachments were shared.

The SystemOS provider path now compares the names, sizes and SHA-256 values of all 46 recovery packages in one pass before invoking an adapter. Matching data still grants no authority. The real GUI and CLI matched all 46 on out/m28/20261220T024824780837Z, then returned ProviderUnavailable (CLI 10). All four files stayed unchanged. The Tk result poller no longer retains itself and its callbacks between runs.

The M12 and M15 signed research kernels now validate 64 usable pages before leaving firmware, repeating the selection on map changes. The Release build and all 11 auxiliary targets passed. The optional Windows signed_check lacked build/qemu/share/edk2-x86_64-code.fd. The new tools/check-uefi-wsl.py ran all three unchanged boot tests using the existing lab QEMU and OVMF files in an isolated tree. Modified images were rejected and the signed research guest cold-booted with eight processors on a disposable SSD. No SystemOS or Xbox Home boot occurred.

Full tools/check.ps1 exited 0 with 42 distinct CTests, 52 Python tests and 24 UEFI unit cases. No edits to m17 through m27 or existing checks. See m28/platform.md, build/check-home-prep.log, build/check-uefi-wsl.log and build/verify-home-prep.log.

## 2026-12-20 | Automatic WSL firmware checks
Added two unconditional Invoke-Checked calls to tools/check.ps1. Release signed_boot, platform_boot and ssd_boot are built before Ubuntu runs tools/check-uefi-wsl.py in both regular and Quick mode. Removing just those lines reproduced the original script hash. In an isolated copy missing QEMU the same invocation threw FAIL wsl.exe (1) and PowerShell exited 1. No changes to m17 through m27 or existing checks.

Clean Release ALL_BUILD and 11 auxiliary targets passed. Both full logs showed all 42 distinct CTest names and IDs, 52 Python tests, 24 UEFI unit cases, 3 WSL firmware scenarios and the final M28 checks passing. After an app restart the confirmation run recorded tools/check.ps1 exit 0. See build/rebuild-wsl-firmware.log, build/check-wsl-firmware-confirm.log and build/negative-wsl-firmware.log. The firmware scenarios exercise the research guest only.

## 2026-12-20 | Verified guest displays and WHP keyboard input
Rechecked the Microsoft inquiries in iCloud. ID@Xbox and IPLA still have only automatic receipts. Neither granted nor denied authorization. No message sent.

The existing WSL check now verifies fresh QEMU RGB pixels of the research kernel completion text and all eight CPU labels on the multicore screens. The M11, M12, installer and cold-boot captures passed. Five negative tests rejected blank, missing-CPU, wrong-stage, short and trailing-data inputs. The optional --save-frames output is documented in m28/platform.md. The four QEMU PNG previews in build/guest-boot-frames matched the verified PPMs pixel for pixel. For the signed WHP guest, keyboard state now handles held keys, autorepeat, quick taps, combinations, focus loss and keyboard B. The signed_probe test exercised guest reactions and D3D12 readback.

Clean Release ALL_BUILD plus 11 auxiliary targets passed. tools/check.ps1 exit 0 with all 42 CTest IDs, 52 Python tests, 24 UEFI cases and 3 WSL firmware runs. No m17 through m27 or check.ps1 edits. Source changes in firmware/signed/boot.py, firmware/signed/ssd.py, firmware/signed/boot_display.py, tools/check-uefi-wsl.py, scanout.hpp, platform_services.hpp and m28/platform.md. See build/rebuild-guest-display.log, build/check-guest-display.log, build/verify-guest-display.log, build/save-research-frames.log and build/xsx-input-display-target.log.

Real M28 session 20261220T050138686845Z matched 46 of 46 packages. The SystemOS check returned ProviderUnavailable (10), execution_authorized false. All four session files retained their hashes. Only the project's research kernel booted. An authorized SystemOS provider and supported platform are still required before testing Xbox Home.

## 2026-12-20 | Full validation with local RSA comparison keys present
The checkout's tools/check.ps1 already invoked tools/check-uefi-wsl.py. Its initial key guard counted all files under keys/ and failed when the user's RSA PEM comparison pair was present. Narrowed the guard to require exactly the pinned 32-byte research .pub file, without loading or trusting PEMs and without removing them.

The full tools/check.ps1 passed: M28 Python tests, Release targets, 24 UEFI handoff/arena cases, three isolated WSL signed-research firmware scenarios and display assertions, all 42 CTests, fresh WHP session/event checks, 46/46 XVD inventory, synthetic NTFS and crypto controls, and final M28 schema checks. No m17 through m27 sources changed. The runner only booted project research kernels; Xbox SystemOS/Home was not executed.

## Original Linux research-guest dashboard
Added an original console-style dashboard to the Linux research guest, launched with `build/Release/xsx.exe dashboard`. The hidden `dashboard-test` path injects Right, Enter, Backspace and Escape, checks eight rendered frames and the guest framebuffer, and proves return to Home. Its explicit readiness and success markers keep the VM completion gate strict. The dashboard CTest passed, as did the full 42-test CTest run including the existing Linux graphics regressions. All M28 Python tests and the UEFI/WSL research-boot checks also passed. `tools/check.ps1` then failed in its final M28 schema-validation stage: `python -c $validate` lost quotes around the embedded Python set literals and raised `NameError: name 'seq' is not defined` at the validator. This unrelated check-script issue was left unchanged. This dashboard is a standalone research-guest UI, not Xbox SystemOS or Xbox Home.

## XSX-VM desktop shortcut dashboard mode
Updated `C:\Users\legos\Desktop\XSX-VM.lnk` to invoke `launch-xsx.ps1 -Dashboard`, retaining its PowerShell target, project working directory, and icon. The launcher still builds `xsx` first, then starts the original Linux research-guest dashboard; its default M28 capture/viewer behavior remains unchanged. PowerShell AST validation and the desktop shortcut target check passed, and CTest `dashboard` passed. The shortcut launches the research dashboard, not Xbox SystemOS/Home.

## M28 dashboard launch and resizable guest display
Added a Boot dashboard action to the M28 viewer. It launches the existing Release `xsx.exe dashboard` in a separate process, prevents duplicate runs, reports missing builds and launch/exit errors, and leaves dashboard lifetime independent of the viewer. The DXGI window is now resizable/maximizable, and its fixed 640x360 guest framebuffer is scaled by the swap chain to fit the window. The hidden dashboard regression resizes its window before checking that rendering and navigation continue. All 17 M28 viewer tests and all 43 CTests passed. The broader M28 discovery run could not import `test_signature_audit` on Windows because `cryptography` is unavailable; no dependencies were installed.

## XSX-VM desktop launcher main-app mode
Updated `C:\Users\legos\Desktop\XSX-VM.lnk` to invoke `launch-xsx.ps1` without `-Dashboard`, so it performs the normal M28 capture/viewer startup and exposes the viewer's Boot dashboard action. Kept the PowerShell target, project working directory, and icon. Reopened the shortcut to verify the argument and preserved settings.

## Offline OSU ZIP inspection
Added an **Open OSU ZIP…** action to the M28 viewer. It opens the selected archive in the existing Platform evidence flow for explicit, read-only **Check boot media** comparison against the selected session. The ZIP is never extracted or executed; the app does not present it as a Windows-style PC recovery drive. Validated local `OSU1_ZipDrop/OSU1.zip` against the latest research-session integrity records: host.xvd, ScarlettHost.xvd, system.xvd and updater.xvd all matched; System OS metadata declares 45,060,096 user-data bytes and a UserDataHash is present, but content, publisher trust, VBI and boot remain unverified. All 18 M28 viewer tests passed. No Xbox SystemOS execution was attempted.

## WHP research-guest host CPU placement
The 8-vCPU Linux research guest now queries Windows CPU-set topology at runtime and assigns each vCPU thread to a distinct physical core where possible, ordering by Windows efficiency class (higher first) and preferring unparked CPU sets; SMT siblings fill any shortfall. No processor exclusivity or host-wide settings are applied. Build and live verification passed on the 275HX host; `dashboard-test` logged VP placements on class 1 physical cores and completed, and CTests `linux7` and `dashboard` passed. This does not make the fixed guest topology QEMU-compatible or load retail Xbox SystemOS. QEMU/OVMF remains limited to the project’s signed research-kernel tests.

## 2026-12-20 | Standalone VM storage
The checkout lacks .ai-hub/CONTEXT.md. Continued from 6bb408a and preserved both validator fixes and all six original diagnostics. disk_image.hpp now owns the exclusive handle until disk.hpp or virtio.hpp finishes validation. Opens reject an occupied device, VirtioBlock cannot be copied, and failed CreateFileW calls report the path and Win32 error. Sharing flags and image names are unchanged.

Added vm:build-storage and vm:test-storage in .vscode/tasks.json. Incremental Release x64 builds of xsx, xsx_uefi and xsx23 passed. The selected CTests passed (reject, virtqueue, net-bounds, m22_desktop, m23_test_disk, m23_desktop). Isolated guest copies also passed boot, linux and linux8. Five host ownership checks passed in scratch/storage-9d61908c71c5/storage_test.cpp. Transcripts are in logs/storage-9d61908c71c5-*.log. Only newly created scratch images were removed.

The historical m21_chain failure in logs/ctest-failure.log used m18::File. A later individual run passed in 12.50 s in build/Testing/Temporary/LastTest.log.tmpa0cee. Three tests use the same exclusive test SSD. Only m25_provider and m27_handoff share the research_ssd CTest lock. tools/check.ps1 already runs m21_chain separately. The actual competing opener is unknown. Keep the separate run and capture the failing path and owner if this recurs. No full-suite or console run.

## 2026-12-20 | Venice PDF and kit review
Reviewed the 28-page Venice conversation and all 13 archive entries against 6bb408a plus the existing VM storage work. The kit contains no new standalone VM changes. The M22-M27 baseline and M27 diagnostics are committed. The saved 151-event session confirms three research stages and 46 integrity checks, with publisher and platform unavailable. All 46 local archive names and sizes matched the saved inventory. Legacy exit 10 remains a separate CLI mapping. Git tracks keys/private.pem since e77bc8f. Its use and any exposure remain unconfirmed. No key or history changes.

tools/check.ps1 now calls tools/check-m28-snippet.ps1 once. The three media fixtures use a private temp file and the strict reader, preserving Python input through stdin. Both entry points passed concurrently. A malformed status failed the negative fixture as intended. Five monitor tests passed. Backed up the stale scratch file to logs/review-aacb40561e-prior-fixture.jsonl and regenerated four genuine control rows from isolated checks. Their hash survived the final smoke test. See logs/review-aacb40561e-audit.log and the schema and controls logs. No VM rebuild, full suite, or console run. The prior m21_chain failure remains unattributed.

## 2026-12-20 | Signing review and host recovery check
No build or signing dependency on keys/private.pem appeared in the build rules, Rust signer, generated projects or 23 MSBuild read logs. The signer generates fresh Ed25519 keys. The tracked PEM is in four reachable commits beginning at e77bc8f. No configured remote, remote-tracking reference, retained push history or visible GitHub commit hit was found. External use and prior sharing remain unknown. No key contents were printed or used. No changes to keys, index or history.

Corrected the signing note in docs/platform/repo-context.md and added narrow ignore, diff and archive rules, tested using dummy files. The real PEM remains tracked. The archive rule applies to trees containing the attributes or archives explicitly using working-tree attributes. Pushing this history can still include the PEM. See logs/host-9029001533-signing.log.

The unchanged kit supplied no signing or native VM tasks. The new vm:check-release-recovery task ran the existing Release host executable once with the local read-only recovery volume. The research guest ran on eight virtual processors. Recovery staging verified three stored-media trees, with 540 reads and zero writes. The provider returned MissingTrustAnchor (10). No Xbox executable or Home was started. Transcript in logs/host-9029001533-recovery.log. No console or exploit operations.

## 2026-12-20 | Live desktop console and dashboard review
Started from clean main at 5e6714d with the updated XSX Lab Hub, serialized SSD tests and guest UI. The checkout has no .ai-hub/CONTEXT.md. Preserved the existing hub choices and desktop shortcut. Option 8, the vm:workstation task and launch-xsx.ps1 -Workstation build and open the Linux dashboard. Power off to switch to the two signed UEFI labs. The Recovery monitor button uses the new explicit -Monitor switch.

The Linux console passes 640x360 DX12 readbacks and keyboard input over private child pipes. Pause waits for all eight processors before suspending WHP partition time. Stop uses the guest's regular sync and unmount path. Profile selection and previews now honor the real entry count and complete file names. The media page only claims what the guest observed. Added Profile and Settings checks before the unchanged native dashboard sequence, fixed the disappearing full-screen canvas and wired nine workstation tests into tools/check.ps1.

Clean Release rebuild of all 12 requested targets succeeded with three C4324 warnings. tools/check.ps1 exited 0 with 43 of 43 named CTests (1 plus 42), 71 Python tests, 24 UEFI cases and three WSL firmware runs. M28 session 20261220T145010992496Z had all 151 events and 46 packages. Both guest disks passed read-only e2fsck on separate temporary copies. Live Linux controls, animated display, M11 and M12 pixel checks, full screen, screenshot fidelity, restart and both launcher modes passed. See build/rebuild-workstation.log, build/check-workstation.log, build/verify-workstation.log and build/workstation-dashboard.png. No m17 through m28, firmware, CMake or key changes. This is still a research VM. Xbox SystemOS and Home were not run.

## 2026-12-20 | Xbox Home check in XSX Workstation
The Xbox Home check tab and python -B -m tools.check_home --live start a separate WHP research session. The check compares the observed events, native journal and verified display, matches 46 recovery packages and uses only an optional trusted in-process SystemOS reader. A completed report with no provider exits 10. No execution authority comes from this inspection. Capture saves the WHP pixels when this tab is active. Open session uses the exact checked folder. No changes to m17–m28 or tools/check.ps1 in this pass. Added coverage to the two existing test modules it already invokes.

The real workstation run matched all 46 packages, with 51 frames in 20261220T150436397756Z. The 1280×720 capture matched research.ppm exactly while the Linux console stayed live. The result was ProviderUnavailable, no Xbox execution. Synthetic provider tests exercised structural inspection and denial. A clean Release rebuild passed with three C4324 warnings. The first script run tried to relink xsx.exe while the separate live test held it open (LNK1104). After normal shutdown the full unmodified script passed with exit 0, all 43 distinct CTests, 76 Python tests, 24 UEFI cases and three WSL firmware runs. Keep live VM testing separate from relinking. See build/rebuild-home-view.log, build/check-home-view.log, build/verify-home-view.log and build/xsx-home-result.png.

## 2026-12-20 | XSX Workstation VM services and small displays
Implemented the 24-bit ACPI PM timer with WHP partition time in acpi.hpp, smplinux.hpp, vm64.hpp and platform_services.hpp. Linux checks acpi_pm registration in shell_init.cpp. Dashboard CTest checks timer progression, wraparound, status, interrupts and partition pause/resume. tools/gamepad.py and tools/workstation.py route XInput controls only to a focused running Linux dashboard. The library moves below the guest on narrow displays or into its own tab on short displays. The Home check scrolls on small screens. tools/check_home.py and tools/home_view.py run the existing signed WHP service probe separately during a live check. CPU IDs and shared time cannot authorize SystemOS. Added tools/test_gamepad.py and coverage in tools/test_workstation.py and tools/test_check_home.py. tools/check.ps1 runs the new suite with exit checking. No m17 through m28 source edits.

During a change to 640x480 the hidden linux7 client measured 644x461. Integer truncation mapped its midpoint to guest row 179. accelerated.hpp now rounds the injected inverse mapping up and verifies the target (160,180). The guest assertion is unchanged. linux7 passed three consecutive reruns and the full run. Clean rebuild of 12 Release targets passed with three C4324 alignment warnings. tools/check.ps1 exited 0. Verified 43 distinct passing CTests, 87 Python tests, 24 UEFI cases, three WSL firmware runs, four screens and five rejection cases. See build/rebuild-platform-runtime.log, build/check-platform-runtime.log, build/verify-platform-runtime.log and build/platform-pointer.log.

No physical controller was detected. Simulated XInput readings navigated the real Linux console, including pause, resume and 640x360 fullscreen on a 640x480 desktop. Home session 20261220T213420644397Z matched 46 packages and 151 journal records with 51 captured frames. The latest 1280x720 frame matched the saved image. See build/platform-live.log and build/platform-recheck-view.log. The signed VM verified processor IDs 0 through 7 and the shared clock. Xbox publisher trust, an approved SystemOS provider, execution authorization and console services remain unavailable. No Xbox code started. The separate live CLI returned the expected blocked exit 10.

## 2026-12-20 | Workstation direct-launch imports
Direct `python tools\workstation.py --help` failed because relative imports had no package context; the launcher's existing `-m` invocation already worked. Added a direct-script package bootstrap, regression coverage, and the focused `vm:test-workstation` task. All 14 workstation tests pass, and direct and module help invocations succeed. No VM build or Xbox code execution.

## 2026-12-21 | Broken Workstation/M28 test repairs
Fixed direct-script imports in `tools/vm_console.py` and `tools/desktop_guest.py`. Made `vm_library` dry-run validation independent of the missing `build/qemu/qemu-img.exe`, made hidden-profile saves use a unique temp file, and avoided mutating the ISO staging directory while iterating. Isolated the machine-manager tests from the real qemu-img binary and made the M28 boot-dashboard test supply its own fixture executable. All 80 tools tests and 52 M28 tests passed.

## 2026-12-21 | Release build and verification
Configured a fresh VS 2026 x64 build tree and built Release `ALL_BUILD`, plus trust_probe, xvd_audit, inspector, recovery_tool, firmware_boot, recovery_firmware, signed_boot, platform_boot and ssd_boot. Added missing `WORKING_DIRECTORY "${PROJECT_BINARY_DIR}"` entries in `CMakeLists.txt` for the init, shell, xsx-esp, recovery-esp and signed ESP custom commands so CMake emits absolute tool paths. All 35 available CTests passed; 80 tools tests and 52 M28 tests passed; WSL `tools/research_iso.py` dry-run and boot verification passed and published `build/XSX-Research-M11.iso`. Prepared `build/m22/q` and OVMF locally without source changes. Remaining full-check dependencies are external: `build/recovery.ntfs` from OSU1, and WinPE/WIM assets for `menu_boot`/`inspector_boot`. No Xbox code executed.

## 2026-12-21 | Complete build and check recovery
Fixed `m22/prepare.sh` to extract the QEMU packages into `build/m22/q` instead of a deleted temporary directory. Prepared the external WinPE/WIM assets, NTFS/WIM tools, `build/pe/sata.img`, and the verified 8 GiB `build/recovery.ntfs` from the pinned OSU1 archive. Built `menu_boot` and `inspector_boot` successfully. Reconfigured to enable all 43 CTests; `tools/check.ps1` exited 0 with all 43 CTests, 80 tools tests, 52 M28 tests, WSL firmware checks and M28 schema verification passing.

## 2026-12-23 | Tools/vendor compatibility and full verification
Repaired main-checkout vendor submodule metadata by pointing vendor/collateral-damage/.git and vendor/solstice/.git at ../../.git/modules/vendor/*; vendor pins and clean contents verified (aaedf1cf5fbb4ce441e7790ecd1f5b0104b0a92d, c9ead89f190d976c2594e5976d2b1c727de1621a). No vendor source or artifacts changed.

Completed tools fixes in main and synced the same tool files to the worktree: direct-script package bootstrap in check_home.py, home_view.py, machine_manager.py, recovery_panel.py, workspace_views.py; check.ps1 resolves the cached Visual Studio cmake/ctest and keeps vswhere on PATH for generated build commands; sx.py implements stage A/B, serve (current vendor source framing plus --legacy for the prebuilt old artifact), run, collect and status with section-5 ledger schema and --dry-run; recover.py implements listener teardown, failed-attempt ledger entry and cold-cycle instructions; extract-updater.ps1 safely extracts updater.xvd from OSU ZIP/directory/standalone file with 32-byte ODK validation and dry-run; workstation_release.py resolves the cached or Visual Studio cmake. Built out/run.exe (142336 bytes, SHA256 8ad37944778e85b81bc8484543ae66d3f67bbeb56a6a27db72ae058d8611591a) from src/payload/stage2.c.

Verification: main tools/check.ps1 full run exit 0 (CHECK_EXIT=0 in build/main-tools-check.log, all CTests/checks passed); quick run after tool-resolution changes exit 0; main and worktree tools unittest discover 80/80 OK; direct --help checks pass; stage A/B render and staging tests pass; sx serve current and legacy framing tests pass; vendor payload_server_win_x64.exe starts, serves legacy 4-byte big-endian length frames on 8080, and file listener 8081; recover dry-run valid; extract-updater dry-run/extract/ODK tests pass; workstation_release --dry-run exit 0. M16 clean Windows boot reached OOBE ("Hi there") with exit 0; research boots previously verified. LocalState Q: drive is not mounted on this host, no physical Xbox console execution occurred, and the vendor payload_server artifact predates the current source payload-logger/name framing.

## 2026-12-24 | Merge validation
Validated local `main`, `deepai-code/fix-broken-code` worktree, and `origin/main` all at `ea86ca87a9c47acdb17211ded644ca22295428cc`; ancestry contains `3f3aecb`, `87274a6`, and `ea86ca8`; merge diff has 33 files, no conflict markers, and `git diff --check` passes. Worktree contents of all 33 merged files match `HEAD` (normalized line endings); vendor pins remain `aaedf1cf5fbb4ce441e7790ecd1f5b0104b0a92d` and `c9ead89f190d976c2594e5976d2b1c727de1621a`; artifact hashes unchanged (`out/run.exe` 8ad37944778e85b81bc8484543ae66d3f67bbeb56a6a27db72ae058d8611591a, `stage2.bin` b32fff34dc5e48a82c2bd2aab551d997ddd9f46967b25dae78c5f16409b4bfee). Full `tools/check.ps1` passed (exit 0, log `build/merge-validation-check.log`): 42 CTests plus separate m21_chain, WSL UEFI firmware checks, and M28 checks all passed. Only real uncommitted diff remains preserved `logs/blocker_writeup.md`; Git status also lists 168 stat-only modified entries whose object hashes match `HEAD`. No console/Xbox execution performed.

## 2026-12-24 | Direct Release monitor launches repaired
Running `xsx_uefi.exe` or `xsx23.exe` directly from `build\Release` failed with `Failure 80004005` because both use repo-root-relative paths and `xsx23` also required an existing `build/m23/internal.img`. Added executable-path root discovery to `m22/whp.cpp` and `m23/whp.cpp`; `xsx23` now provisions the same sparse 8 GiB FAT32 lab disk as `m23/ssd.py` when missing (including `--smoke` test disk). Rebuilt both targets and verified direct launches from `build\Release`; `ctest` `m22_desktop`, `m23_test_disk`, `m23_desktop` all passed (3/3). These are WHP research guests (OVMF + Windows PE), not retail Xbox Home/SystemOS booters; console/SystemOS execution remains blocked on the physical gated console and authorized provider/ODK.

## 2026-12-24 | Final validation after monitor fixes
Full `tools/check.ps1` passed exit 0 (`build/validation-final.log`): 42/42 CTests plus separate `m21_chain`, WSL UEFI firmware checks, and M28 checks. `python -B -m unittest discover -s tools -p 'test_*.py'` passed 93/93; all project Python files parsed cleanly; all 9 PowerShell scripts parsed with zero errors. M28's 7 modules pass through the split Windows/WSL checks in `check.ps1`; running all M28 tests together under WSL fails only because WSL lacks tkinter for GUI imports. Working-tree code changes are `m22/whp.cpp`, `m23/whp.cpp`, and `.ai-hub/CONVERSATIONS.md`; preserved `logs/blocker_writeup.md` remains untouched.

## 2026-12-24 | Tier 1 payload was a stub; rebuilt run.exe from the pinned exploit

The reported failure was not a console-only blocker. `out/run.exe` was a 142336-byte printf stub built from `src/payload/stage2.c`, but solstice stage2 opens `LocalState\run.exe` and reflectively loads it as the Collateral Damage exploit (`vendor/solstice/README.md`: "the stage2 shellcode attempts to open and run run.exe out of GameScript's LocalState directory"). A stub never connects to 7070, never prints the banner, and never yields `S:\>`, so the chain failed before any console interaction.

Rebuilt `out/run.exe` (163328 bytes, sha256 774d7e64938007d40f7556a83a1c248c6522547f651b207ec912d5966a096bce) from the pinned vendor sources with `tools/build-run.ps1` (MSBuild 18.10.1.42706, v143, Release x64, OutDir `out/collat`, IntDir `build/collat-obj`, so vendor stays clean). Verified PE32+ x64 console, entry 0x3774, and the banner/success strings are present. `src/payload/payload_entry.c` declared `void post_exploit(void)` against the vendored `void post_exploit(SOCKET)`; it now includes `winsock2.h`, passes the socket from `ctx`, and compiles clean under `cl /W4`.

`tools/sx.py` now records a successful exploit even when the transcript cannot be written (previously the whole ledger row was lost with it) and creates `logs/` before writing. Added `tools/test_sx.py` (13 tests: both wire formats, section-5 ledger rows, stage B render, recover record, and a guard that `out/run.exe` is the exploit and not a stub); wired into `tools/check.ps1`. Added the `sx:build-run` task and pointed `sx:run` at `python tools/sx.py run` because ncat is not installed on this host. Pinned `docs/platform/ledger.md` with both submodule SHAs, all four vendored artifact hashes, `run.exe`, and host tool versions.

Verification: 93 tools tests pass (`python -B -m unittest discover -s tools -p "test_*.py"`), `sx.py status`/`serve --legacy --dry-run`/`stage B` exit 0, legacy framing matches the prebuilt `payload_server_win_x64.exe` byte-for-byte (147976 bytes captured on 8080), and vendor submodules remain clean. No console execution; `Q:` LocalState is still not mounted on this host.

## 2026-12-24 | Tier 1 host chain completed: framing default, stub removed, spec corrected

Disassembled the shipped `gamescript_autosave_network.txt` stage1 shellcode (extracted `pe_loader_code`, 1708 bytes, objdump in WSL): it opens `LocalState\run.exe` for writing, connects to `host_ip:8080`, reads exactly two big-endian u32 length-prefixed files with no names and no terminator (first executed in memory, second written to `run.exe`), then calls the first. That is the legacy framing, so `tools/sx.py serve` now defaults to `--framing legacy` (matching the shipped stage1 and `payload_server_win_x64.exe`); `--current` selects the vendor source framing. `sx.py` route B hint and `serve` output updated.

Removed the untracked `src/payload/stage2.c` stub and its `stage2.obj` (the source of the bad `run.exe`). Corrected `docs/platform/seriesx-systemos-bootstrap.md` to Rev 3: `run.exe` is built from the pinned `vendor/collateral-damage/collat_payload/` project by `tools/build-run.ps1`; `src/payload/stage2.c` and `Makefile` removed from the layout in favour of `tools/build-run.ps1` and `.vscode/tasks.json`; transport note records the legacy default.

Verification: simulated the full host flow on loopback (default `serve` -> stage1 reads stage2.bin 5632 B then run.exe 163328 B; `run` listener records a pass row with build 25398.4908, kernel base, payload hash and transcript). `tools/test_sx.py` now 15 tests. `tools/check.ps1 -Quick` exit 0 (`build/tier1-check-quick.log`); full `tools/check.ps1` exit 0 (`build/tier1-check-full.log`): 42 CTests plus separate m21_chain, 65 tools tests, M28 checks and WSL UEFI checks all passed. No console execution; `Q:` LocalState remains unmounted.

## 2026-12-24 | Host firewall blocker and LAN reachability check

The host had a leftover Codex sandbox firewall rule `codex_sandbox_offline_block_inbound` (Inbound Block, RemoteAddress all non-loopback, no user scope) that blocked the console from reaching 8080/7070. Disabled it with admin approval via `scratch/tier1/fix-firewall.ps1`; `Get-NetFirewallRule` now reports Enabled False. The other `codex_sandbox_offline_block_outbound` / `block_loopback_*` rules are scoped to local user SID `...-1004`, not the current user `...-1001`, so they do not apply to `tools/sx.py` or the console path.

Reachability check: `python.exe` has active Inbound Allow rules for Private/Public on any port, and a listener on the Tailscale IP 100.96.136.84 accepts connections. Connecting to the host's own Wi-Fi IP 192.168.1.35 (or VMnet8/Hyper-V IPs) from the host times out with the SYN stuck in SYN_SENT and never reaching the local listener, so the host cannot self-verify the Wi-Fi path (hairpin/isolation on the "Vernet 3" network). The console path over Wi-Fi remains unverified until the console is attached; if it cannot connect, the Wi-Fi network is likely isolating clients and the host should use Ethernet or a non-isolated hotspot. `llama.exe` holds 127.0.0.1:8080 but the wildcard bind for `sx.py serve` succeeds.

## 2026-12-24 | m22/m23 direct launches timed out after 60 s

Running `build\Release\xsx_uefi.exe` and `xsx23.exe` with no arguments booted OVMF + WinPE and then printed `Timeout` after 60 s. The desktop check only ran in `--smoke` mode, so the no-arg path never exited on success. `xsx_uefi.exe --smoke` and `xsx23.exe --smoke` both reached `WinPE desktop framebuffer detected` in about 10 s and exited 0, so the guests were healthy.

Added `autoDetect = smoke || argc == 1` in `m22/whp.cpp` and `m23/whp.cpp`: a no-arg launch now runs the same desktop framebuffer check and exits 0 when the WinPE desktop appears (75 s watchdog if it does not). Explicit timeout arguments keep their old behavior (`xsx_uefi.exe 3600` and `xsx23.exe 0` used by the monitors are unchanged). `xsx23` now prints `Timeout` once instead of once per vCPU via `timeoutReported`. Rebuilt both targets; direct no-arg launches exit 0 in ~10-12 s; `xsx_uefi.exe 2` and `xsx23.exe 2` still exit 2 with one `Timeout`; CTests `m22_desktop`, `m23_test_disk`, `m23_desktop` all passed (3/3). `xsx.exe` output (`WHP exit 8`, `Guest AX=42`) is the expected pass path; `trust_probe.exe` needs a file argument and `inspector.exe` is a GUI app.
 
## 2026-12-26 | Tier 1 Route B live 
 
Armed Route B against retail SystemOS. Verified run.exe sha256 774d7e64938007d40f7556a83a1c248c6522547f651b207ec912d5966a096bce matches the ledger pin. Rendered out/route-b.txt with host_ip 192.168.1.35 (current Wi-Fi IP). Started sx.py serve on 0.0.0.0:8080 (legacy framing, stage2.bin then run.exe) and sx.py run --route B on 0.0.0.0:7070, both LISTENING. Firewall: existing python.exe inbound allow rules cover the Public profile of the Wi-Fi link; no new rules added. Route A unavailable: Q: LocalState not mounted. Off-console MissingTrustAnchor (exit 10) path remains dead; Tier 1 chain bypasses the trust anchor via Game Script vtable hijack to SYSTEM. Console-side steps handed to user: launch Game Script, Show Code Run, paste route-b.txt, Run code once. Success marker auto-ledgers to logs/attempts.jsonl. Next after S:\>: launch Home dashboard from the SYSTEM shell.
## 2026-12-25 | PLAT-SX-001 GSXLAB rehearsal complete (Tier 1 Route A, guest stand-in)

Hyper-V Gen2 VM GSXLAB (guest Win11 Ent Eval 22621.525, static 172.23.100.50/20, WinRM from host) stood in for retail SystemOS. Retail Game Script UWP (27878ConstantineTarasenko.458004FD2C47C_1.0.2.0_x64__c8b3w9r5va522, carrot_c4k3 CVE-2024-30088 PoC host) installed; activated via explorer.exe "shell:AppsFolder\<PFN>!App". Injection primitive: VirtualAllocEx(RWX) + CreateRemoteThread with 48 C7 C0 37 13 00 00 C3 (mov rax,0x1337; ret) into the session-1 process owning the UWP activation (explorer.exe; AFH pid when the GS window renders); GetExitCodeThread = rax = 0x00001337. 21 attempts (dr1-dr21), 7 passes (dr15-dr21, explorer pids 852/5100/4088/5584/5584/4188/5584).

Root cause of the earlier 0xC0000409: ucrtbase longjmp core validates val via cookie check cmp [jmpbuf], ror(val,13) with val=rdx left uncontrolled by RtlUserThreadStart; the PoC's setjmp/longjmp jmpbuf route only works when the thread entry controls rdx. Direct thread start into the shellcode bypasses it. SetThreadContext on a suspended remote thread returns all-zero context on this guest (dead end).

Guest quirks: wlms.exe force-shuts the VM ~60 min after boot (Event 1074, unconfigurable) -> work in <50-min bursts; conhost renders white/transparent bands on the GPU-less guest -> on-screen evidence via TopMost WinForms label window; UWP AFH activation flaky. Session-1 UI work driven by schtasks InteractiveToken tasks gsd1-gsd21 (task XML must be BOM-free).

Deliverables: docs/platform/ledger.md +12 rows (ts 2026-12-25T14:18Z); docs/platform/seriesx-systemos-bootstrap.md new section 11 with the section-9 report (OUTCOME pass); logs/attempts.jsonl +8 rows (attempts 1-14 consolidated fail + 15-21 pass); evidence build/m30/vm/out/guest/proof21.png (=proof.png, sha256 093C0F5E...A58), poc_out.txt, dr15/dr21 logs. Note: .ai-hub/CONTEXT.md referenced by AGENTS.md does not exist; only CONVERSATIONS.md present.

## 2026-12-25 | PLAT-SX-001 closeout addendum (cleanup verified)

Post-handoff cleanup completed and verified: guest scheduled tasks gsd1-gsd21 all deleted via WinRM (C:\lab evidence kept); host C:\Temp fully emptied (mnt2, isrc, gsx, mnt1, peimg WinPE tree ~101k files, isomnt all removed via elevated daemon jobs, logs vm/out/90_cleanup_mnt2.log, 91_cleanup_temp2.log, 92_cleanup_peimg.log = PEIMG-GONE/ISOMNT-GONE); vm/inbox empty, all jobs moved to vm/done. VM GSXLAB left Off (wlms ~60-min forced shutdown fired after the evidence run; guest disk artifacts persist). Daemon pid 27800 still running for future jobs. Next concrete step: full Route A chain (autosave drop -> run.exe -> S:\> prompt) on gated retail build 25398.4478/4908/4909, ledger kernel base + payload hash.
