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
