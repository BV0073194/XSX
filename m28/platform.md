# What runs before Xbox Home

The current build executes signed **research** code. It stops short of an Xbox OS handoff. There is no attempt to start the Home shell in the M27 stream.

## Where execution stops

1. [The M27 provider](../m25/provider.hpp) commits the three research stages, then emits `PUBLISHER_UNTRUSTED / trust_anchor_absent` and `PLATFORM_UNAVAILABLE / services_absent` unconditionally. Those are declared limitations. No Xbox component was running and requesting a particular missing service.
2. [Recovery staging](../xvd_access.hpp) inspects data read-only and releases the staging VM. Its successful integrity result still returns `MissingTrustAnchor`. The optional key comparison cannot authenticate an issuer. The [M28 input check](odk.hpp) only inspects file metadata. The [NTFS reader](ntfs.hpp) accepts a limited plain-volume layout.
3. [Xbox execution policy](../m27/boot_policy.hpp) requires both an authorized receipt for the correct domain and an available platform. [The Xbox provider](../m27/trust_provider.hpp) does not issue execution authorization. There is no supported provider here for accessing protected package contents, no authenticated Xbox image handed to an OS loader and no implementation of the console boot-service contract.
4. [The research hardware model](../m21/platform.hpp) exposes a bridge, storage controller and framebuffer, plus limited clock and interrupt handling. Its service program uses the local [research ABI](../m21/abi.hpp). It cannot establish compatibility with Xbox drivers. Microsoft's [GDK introduction](https://learn.microsoft.com/en-us/gaming/gdk/docs/gdk-dev/intro/introduction?view=gdk-2604) describes APIs for games on a running platform. It does not supply a host boot interface for the Xbox system OS.

## What the console documentation covers

Microsoft distinguishes the [title OS and the hosting system OS](https://learn.microsoft.com/en-us/gaming/gdk/docs/reference/system/xsystem/structs/xsystemanalyticsinfo?view=gdk-2510). [XtfStartTitleOS](https://learn.microsoft.com/en-us/gaming/gdk/docs/reference/tools/xtf/xtfapi/functions/xtfstarttitleos-xtfapi-xbox-windows-m?view=gdk-2604) accepts a console address and a Game OS identifier. It acts on a provisioned console. The public documentation reviewed here supplies no interface for a PC host to hand control to retail Series X SystemOS or start Home.

The two supplied research maps point to the community [boot sequence](https://xboxoneresearch.github.io/wiki/boot/bootloaders/) and [virtual boot image overview](https://xboxoneresearch.github.io/wiki/boot/vbi/). The sequence describes Xbox One and explicitly flags possible Series differences. The overview describes a possible use of XVD user data. A length in an encrypted container header cannot identify those bytes as a boot image.

## Launch and check the boot packages

The **XSX-VM** Desktop shortcut runs [launch-xsx.ps1](../launch-xsx.ps1). Each launch incrementally builds the local Release target, captures a fresh WHP session and opens that session's log in M28. It uses the existing source checkout and recovery media. Keep the project in the same directory. For a headless launch run the following from the project root.

```powershell
.\launch-xsx.ps1 -CheckOnly
python -B m28/monitor.py --boot-media
```

In the viewer choose **Open OSU ZIP…**, select the archive, then choose **Check boot media** in the opened Platform dialog. The check compares the full size and SHA-256 of each selected ZIP member with its native integrity record. It checks the v3 [XVD header layout and content type](https://github.com/tuxuser/py-durango-tools/blob/master/durango/fileformat/xvd.py) before reporting declared user-data lengths. The current profile expects both host variants, System OS and the offline updater. A different inventory, ambiguous filename, missing evidence or mismatched digest stops the comparison. No selection of a host variant, publisher authorization, decryption or boot follows from a match. This is offline inspection only: the app does not extract or execute Xbox SystemOS, and an OSU ZIP is not a Windows-style PC recovery drive.

For headless use, pass the events file and `--archive PATH` to the check. The default archive is `OSU1_ZipDrop/OSU1.zip`.

## Check authorized SystemOS access

Choose **Platform… → Check SystemOS access** or run the headless check against a captured session.

```powershell
python -B m28/monitor.py --system-vbi
```

The command uses the latest log and the default OSU archive. To select a specific pair, supply the events path and `--archive PATH`. Before any provider call it compares all 46 packages against the completed session by name, size and SHA-256, including the four header checks above. A missing, extra, misplaced, duplicate or changed member stops the request. One empty `$SystemUpdate/` directory entry is optional. The command reads the entire archive, so it takes longer than `--boot-media`. The report includes `matched_packages`, the exact `system.xvd` size and SHA-256, and its declared user-data length. A match establishes consistency with the session only.

| Exit | Meaning |
|---|---|
| 10 | No provider is configured or the provider denied the read. The shipped command currently reports `ProviderUnavailable` on matching media. |
| 2 | Invalid arguments, invalid evidence, a failed read or inconsistent image data. |
| 0 | A provider supplied a complete stream that passed the structural and field comparisons. This outcome is only exercised with synthetic data here. |

The research maps connect HostOS to the SystemOS boot image. The [community VBI article](https://xboxoneresearch.github.io/wiki/boot/vbi/) describes privileged developer inspection. It gives no authorization to access a retail update. Microsoft's [console storage documentation](https://learn.microsoft.com/en-us/gaming/gdk/docs/features/console/storage/local-storage?view=gdk-2604) describes storage accessible to titles. [XPackageMountWithUiAsync](https://learn.microsoft.com/en-us/gaming/gdk/docs/reference/system/xpackage/functions/xpackagemountwithuiasync?view=gdk-2604) handles licensed downloadable content. Neither documents a SystemOS user-data reader for this host.

The [Python interface](system_vbi.py) accepts a provider from trusted application code only. A licensed integration would need to resolve the exact package independently, authenticate it and authorize read-only access before returning a scoped binary stream. A local log, a header digest, an installed SDK or a standalone VBI cannot grant that permission. No adapter, external program or key is selected from the command line or media.

The reader currently supports one complete VBI occupying the declared user-data length. It checks structure, reads in bounded blocks, checks for trailing data and compares the whole stream with the header fields. It closes the stream without exporting image bytes or changing native events. The [synthetic tests](test_system_vbi.py) exercise this contract. Whether a real Series X export uses this layout and hash convention remains unconfirmed. All results keep execution authorization disabled.

### Finding a provider

The public [Xbox CLI package commands](https://docs.xbox.com/tools/xbox-cli/commands/package) cover a seller's game packages. The [GXDK tools](https://docs.xbox.com/home/glossary) support Xbox development and remote management. No public SystemOS reader for a Windows host was identified in these resources. Installing game development tools alone would leave the access decision unchanged.

### Requesting permission for SystemOS research

1. Start with **[ID@Xbox.com](mailto:ID@Xbox.com)**. [Microsoft Developer Support](https://developer.microsoft.com/en-us/windows/support?tabs=Contact-us) lists this address for console and dev kit questions. Use the [inquiry draft](systemos-inquiry.md) to request a referral for non-game research. Microsoft does not identify this inbox as the authority for SystemOS licensing.
2. If the Xbox team cannot route the request, ask **[IPLA@microsoft.com](mailto:IPLA@microsoft.com)** whether a licensing program exists. Microsoft's [IP licensing portal](https://home.ipla.microsoft.com/) links to a [license inquiry form](https://aka.ms/celaiplicensing). It asks for business and contact information. A company can select **Other** and describe the program as “Xbox Series X SystemOS research on Windows Hypervisor Platform.” An individual without company details can ask about eligibility by email. The form has no dedicated Xbox SystemOS category.
3. If Microsoft confirms eligibility, get the permitted environment, images, agreements, hardware and provisioning process in writing. Ask whether a Windows guest may launch Home offline, and separately whether a provider may validate the exact package or supply a read-only stream. A device-side validation result alone would require a different interface from this reader. Keep keys, credentials, images, personal documents and local logs out of the routing email.

The public [Xbox onboarding process](https://learn.microsoft.com/en-us/gaming/game-publishing/onboarding/overview) covers games. It calls for a Microsoft account, studio and contact details, an NDA, the App Developer Agreement and [Partner Center verification](https://learn.microsoft.com/en-us/gaming/game-publishing/onboarding/onboarding-account-verification). Verification can include email, employment, identity and business evidence. [ID@Xbox enrollment](https://learn.microsoft.com/en-us/gaming/game-publishing/onboarding/onboarding-join-id-at-xbox) involves a game submission, a linked product and applicable title and GDK agreements. Onboarded organizations use [Microsoft Entra credentials for secure developer resources](https://docs.xbox.com/home/onboarding-access/access-resources). None of these steps documents permission to run the retail OS on a PC. Ask about eligibility before enrolling for this research project.

### What limited services can do on a PC

[Limited Xbox services](https://docs.xbox.com/tools/xbox-cli/xbox-services-in-a-playtest) apply to games in development sandboxes. The VM stops before any Xbox guest requests networking. Turning off online services cannot provide publisher trust, access to protected content or the console boot environment.

For a controller-friendly Windows launcher, open **Settings → Gaming → Xbox mode**, enable Xbox mode, then use **Win+F11** to enter or exit. Microsoft documents [automatic entry at sign-in on gaming handhelds](https://support.microsoft.com/en-us/servicing/os/windows/docs/2025/10/windows-gaming-full-screen-experience). The Windows [capability check](https://learn.microsoft.com/en-us/windows/win32/api/gamingexperience/nf-gamingexperience-isgamingfullscreenexperiencesupported) is independent of user preference and active state. This launcher runs on Windows. It must never count as a SystemOS boot in M28.

### Connecting a licensed application

An application that already holds an authorized `SystemUserDataProvider` can pass the adapter directly to the monitor. These examples use an adapter object constructed by the calling application. The project ships without a production adapter.

```python
from m28 import monitor

# Interactive. Only the Check SystemOS access button invokes the provider.
monitor.main([], system_provider=adapter)

# Or use a specific session for a headless report.
monitor.main([str(events_path), "--archive", str(archive_path), "--system-vbi"],
             system_provider=adapter)
```

The viewer calls the provider on a background thread. The adapter handles any required thread affinity and timeouts. For a headless call, the monitor writes JSON on a completed access check and raises `SystemExit` for the nonzero results above. A successful read reports only structural metadata. The monitor never saves a provider for a later invocation. The Desktop shortcut and standalone command continue to start without a provider.

## Inspect a standalone virtual boot image

Open **Platform… → Inspect VBI…** and select a standalone image. The viewer reads the header, lists directory offsets and sizes, and computes a SHA-256 of the whole file. It never follows physical or virtual addresses. The same check runs without a session or a window and prints JSON.

```powershell
python -B m28/monitor.py --vbi .\sample.vbi
```

**Compare with system.xvd** rechecks the selected file and uses the recovery log and archive from the viewer. The following command uses the latest session and default archive. Supply the events path as a positional argument and `--archive PATH` to select a particular pair.

```powershell
python -B m28/monitor.py --vbi .\sample.vbi --boot-media
```

The comparison first runs all four boot-package checks. It compares the complete standalone file length and SHA-256 directly with the [XVD header's UserDataLength and UserDataHash](https://github.com/emoose/xvdtool/blob/master/LibXboxOne/XVD/XVDStructs.cs). Missing fields, mismatches and unsupported inputs give a nonzero exit. Equality establishes only that these fields match. The header is unauthenticated and the sources do not establish which bytes the hash covers for this build. This check cannot identify a file as SystemOS, authenticate its publisher, or permit entry. Neither operation changes session records.

### Evidence and assumptions

The supplied `xbox_research_knowledge_map_v3.0.xml` links the host to the bootstrap image and identifies SystemOS as the dashboard environment. The merged `xbox_research_merge.xml` describes header fields and an example module list from one SystemOS build. Both refer to the same [community VBI table](https://xboxoneresearch.github.io/wiki/boot/vbi/#vbi-header). A list of modules for one build does not define the VBI directory count.

The [inspector](vbi.py) uses a narrow research interpretation tested with [synthetic fixtures](test_vbi.py). No verified Series X VBI was available to confirm it.

- The table labels the magic as a 32-bit `1IBV`. Following the [Windows four-character code convention](https://learn.microsoft.com/en-us/windows/win32/medfound/video-fourccs), the inspector expects the bytes `VBI1` and reads integers in little-endian order.
- The fixed 44-byte prefix and 184-byte directory table require at least 228 header bytes. At most 23 offset/length pairs fit. A zero pair denotes an empty slot. The file must contain exactly the declared headers followed by the nonempty image.
- This interpretation measures offsets from the start of the file. The data offset must be inside the image. Active directory ranges must lie outside the fixed prefix and table and within the file. The source leaves the offset origin unspecified.

The local OSU archive contains no standalone VBI file. Its `system.xvd` header declares 45,060,096 user-data bytes and has a nonzero hash field. The encrypted content remains unidentified. No VBI was extracted or executed.

## Research firmware handoff

The separate signed UEFI kernel uses [GetMemoryMap and ExitBootServices](https://uefi.org/specs/UEFI/2.11/07_Services_Boot_Services.html) on the PC firmware path. The [handoff](../firmware/signed/boot_services.hpp) checks the x64 v1 descriptor size and stride before trying to leave firmware. It obtains a fresh map on a stale key and stops after at most three attempts. Other errors stop immediately. The M11, M12 and M15 images use this code. The WHP inventory and Xbox policy remain independent.

M12 and M15 also select 64 contiguous pages of conventional memory between 1 MiB and 1 GiB before leaving firmware. The selection excludes runtime memory and rejects malformed descriptors or conflicting claims on those pages. A stale map key discards the selection. The kernel uses only the range from the accepted map, after firmware exits.

To exercise the research images on this PC with the existing WSL Ubuntu lab tools, run from the repository root with `build/recovery.ntfs`, the prepared QEMU and OVMF files in `build/m22`, and WSL `qemu-img` available.

```powershell
cmake --build build --config Release --target signed_boot platform_boot ssd_boot
wsl.exe -d Ubuntu -- python3 -B tools/check-uefi-wsl.py
```

The [WSL runner](../tools/check-uefi-wsl.py) runs the existing signed and rejected image checks, the eight-processor recovery test and the installer and cold boot test in a temporary directory. The SSD is disposable. These tests exercise the project's research kernel. They do not start SystemOS or Xbox Home.

After each successful guest log, the [display check](../firmware/signed/boot_display.py) requests a fresh [QEMU screen capture](https://www.qemu.org/docs/master/system/monitor.html#screendump) and checks the actual RGB pixels of the top stripe and the completion text. The recovery, installer and SSD screens must also show each of the eight numbered CPU labels. The runner uses the cold-boot frame to test rejection of blank output, a missing CPU label, the wrong stage, truncated data and trailing data.

To keep the captures, pass a new output directory. The runner copies the checked PPM files and available QEMU PNG previews only after all three scenarios and the rejection tests pass.

```powershell
wsl.exe -d Ubuntu -- python3 -B tools/check-uefi-wsl.py --save-frames build/guest-boot-frames
```

## Check the VM clock and virtual processors

Choose **Platform… → Check VM services** in M28, or run the following from the project root after building Release.

```powershell
.\build\Release\xsx.exe platform-services
```

This runs a separate signed research guest on Windows Hypervisor Platform (WHP). It needs no recovery archive, controller or GPU. It leaves the recorded session and its Xbox status unchanged. A successful run ends with a JSON line containing the eight clock readings in processor order, the suspended time and the first frame timestamp after resume. The readings are in 100 ns units relative to the partition.

The guest uses [Hyper-V feature discovery](https://learn.microsoft.com/en-us/virtualization/hyper-v-on-windows/tlfs/feature-discovery) before reading the [virtual processor index](https://learn.microsoft.com/en-us/virtualization/hyper-v-on-windows/tlfs/vp-properties) and [partition reference counter](https://learn.microsoft.com/en-us/virtualization/hyper-v-on-windows/tlfs/timers). The host runs processors 0 through 7 in order, checks each reported index and bounds each timestamp with host observations of the same clock. It then suspends partition time with all processors stopped, checks that time stays fixed and verifies that a new guest frame advances the clock after resume.

The `signed_probe` CTest also withholds each service in a separate partition and requires the guest to refuse to proceed. These checks establish which Hyper-V services the research guest can use. The Xbox boot-service requirements remain unverified until an authorized guest and supported platform interface are available.

## Exercise the signed input path

From the repository root on the Windows WHP host with a D3D12 adapter, run

```powershell
cmake --build build --config Release --target xsx
.\build\Release\xsx.exe platform-input
```

With `XSX_STAGE=ON`, use the candidate executable under `build\candidate\Release`.
The independent [signed probe](../firmware/signed/probe.s) first answers all eight processor challenges and verifies the Hyper-V services above. The host then resumes processor zero and supplies a sequence number and button mask through a fixed mailbox. The guest selects and toggles four switches, draws the 128 × 72 RGBA surface, timestamps the frame and acknowledges the sequence. Rejected requests leave the frame timestamp unchanged. The host uses the guest timestamps to schedule controller reconnection attempts and compares the D3D12 readback with guest memory. The display pages are writable and non-executable.

| Input while focused | Action |
|---|---|
| D-pad, left stick or arrow keys | Move focus |
| A or Space | Toggle the selected switch |
| Controller B or keyboard B | Clear all switches |
| Esc or window close | Exit |

The host polls the first connected [XInput controller](https://learn.microsoft.com/en-us/windows/win32/api/xinput/nf-xinput-xinputgetstate). The window uses the existing five-minute interactive display limit. Holding Space toggles once until release. Short taps between frames are retained and losing focus clears keyboard state. The `signed_probe` CTest uses simulated gamepad reports and window-local key events. It checks guest output, held buttons, key repeats, simultaneous direction and action, focus loss, disconnect and reconnect, stale sequence rejection, invalid buttons and GPU readback. A physical controller is optional for the test.

## Inspect the separate research boot

Run `python -B m28/monitor.py --once`, then `.\run-m28.cmd` and select **Platform…**. M28 records the final 1280 × 720 research guest frame in `research.ppm` and display counters, stage entries and Xbox decisions in `platform.json`. It checks the event records and image digest before previewing a frame. The checks detect mismatched files, without making these local reports publisher credentials. Original events remain byte-for-byte identical to the native log.

## What would establish a Home boot

The next dependency is a supported execution environment with authenticated publisher trust, authorized content access and a documented handoff and platform interface. There is no such provider configured here. A separate acceptance test would need to observe an authorized OS entry, the system shell starting, live Home frames and a visible response to input in that same guest. Preserve the current negative checks for the unprovisioned environment.
