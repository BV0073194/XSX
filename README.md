# XSX-VM • Windows x64 research baseline

Windows 11, MSVC with C++23 support, Windows SDK, CMake 3.25+, Rust 1.85+ (MSVC x64 target), Windows tar.exe, Clang and ld.lld (set -Dllvm=PATH_TO_LLVM_BIN if needed), firmware virtualization and Windows Hypervisor Platform. Run from PowerShell with WHP access. A restricted sandbox returned 0x80070005. Missing hypervisor reports skip 77 when the API is present. No host settings are changed.

    cmake -S . -B build -A x64 -DXSX_STAGE=ON
    cmake --build build --config Release --target publish
    ctest --test-dir build -C Release -V
    .\build\Release\xsx.exe

Individual arguments are scheduler, gpu, storage, guest, long64, protect, smp, devices, watchdog, eight, apic, paging and displaydisk. See build/migration.log for local regression results. Linux is a separate mode. The default run includes boot and modifies the private disk described below. Configure downloads hash-pinned Microsoft DirectStorage 1.3.0 from NuGet. Review ds/LICENSE.txt and ds/LICENSE-CODE.txt before use or redistribution. Keep SDK and build outputs local. GUEST-LICENSE.txt describes the original 0BSD guest programs. The locally installed Linux kernel is separate.

## Milestone 7 • Linux graphics and private Ethernet

Open [linux-graphics.cmd](linux-graphics.cmd) from the project directory or run the Release executable from PowerShell.

    .\build\Release\xsx.exe linux7

One WHP partition boots eight Linux processors, 1 GiB RAM, the persistent ext2 volume, a serial BusyBox shell and a DX12 window. The host queries Windows CPU-set topology for each run, places each vCPU thread on a distinct physical core where possible, prefers higher-performance efficiency classes, and uses SMT siblings only if there are fewer than eight available physical cores. Windows retains control of scheduling; these are per-thread CPU-set preferences, not exclusive core reservations. This is still the project's WHP research guest. Existing QEMU/OVMF tests boot only the signed research kernels; neither path loads retail Xbox SystemOS.

| Input | Action |
|---|---|
| Move mouse or use arrow keys | Orbit the scene |
| Left click or Space | Switch palettes |
| Right click | Recenter and reset zoom |
| Wheel | Zoom |
| Escape or window close | Finish the graphics client |

Use exit in the terminal to sync and unmount /data. If graphics is still running, the shutdown script waits for it. Close the window with Escape. Each graphical session has a five-minute limit. The entire interactive VM has a 30-minute limit. Avoid running two interactive profiles at once because they use the same exclusive data image.

From shell mode, run xsx-gpu to start the same client in the foreground. In linux7, wait until the original client has finished before relaunching. The client log from automatic launch is available at /tmp/gpu.log.

![DX12 readback from the eight-vCPU Linux preview](milestone7-preview.png)

### Linux graphics interface

The installed kernel has CONFIG_DRM_VGEM=y and CONFIG_DRM_VIRTIO_GPU disabled. Its DXG driver expects a VMBus transport the research platform does not provide. [Linux vgem](https://github.com/torvalds/linux/tree/master/drivers/gpu/drm/vgem) supplies buffer storage. GPU acceleration is specific to programs using the XSX-VM paravirtual interface. There is no general-purpose Linux hardware driver, accelerated desktop, Vulkan, OpenGL, CUDA or NVIDIA passthrough here.

* [gpu_client.cpp](gpu_client.cpp) is a native Linux x86-64 program built into shell.cpio. It opens /dev/dri/card0, allocates a 640 by 360 RGBA8 DRM object and maps it in userspace. The guest generates geometry and colors, processes window input, requests computation and checks readback.
* [xsx_gpu.h](xsx_gpu.h) exposes synchronous operations for a 230,400-element integer affine transform, a fixed 128 by 128 unsigned matrix multiplication, sphere rendering and shutdown. The caller supplies a page-aligned, writable 921,600-byte guest buffer. The interface uses CPUID leaf 0x58535835 with RCX 0x7100 through 0x7103, RBX holding the guest virtual address and RDX holding scalar arguments. It is intended for a single trusted client under this runner.
* [accelerated.hpp](accelerated.hpp) translates each page from the submitting VP, checks permissions and physical bounds, then copies through staging buffers. A single host thread owns the command queue and window across Linux CPU migrations. Only the compiled-in [compute kernels](compute.hlsl.inc) execute. Linux supplies data, never shader bytecode, DX12 command streams or host addresses. GPU fences precede readback. The full frame is copied back to Linux on every submission. This prioritizes correctness over latency.
* The window forwards a compact key and pointer state to xsx-gpu. Input is local to this client. The serial terminal handles shell input. Linux-wide evdev devices, arbitrary mouse capture and global key hooks are outside this profile.

## Console-style test dashboard

Run `.\build\Release\xsx.exe dashboard` to boot the separate eight-vCPU Linux research guest directly into an original console-style dashboard. It is a local UI exercise, not Xbox SystemOS or a copy of the Xbox Home interface. No Xbox media, keys, account, or online services are used.

The M28 main app also provides a **Boot dashboard** button to start it in a separate window (the Release executable must already be built). The display window can be resized or maximized; the guest framebuffer scales to fill its client area.

Use **Open OSU ZIP…** in the M28 viewer to select an offline update archive, then choose **Platform… → Check boot media** to compare its package metadata and hashes with the selected research session. This is read-only inspection: the app does not extract or execute Xbox SystemOS, and an OSU ZIP is not a Windows-style PC recovery drive.

Use the arrow keys to move between Games, Media, Settings, and Profile; Enter opens a tile; Backspace or B returns; Escape closes the guest. The Games tile contains original placeholder graphics demos. The settings and status panels describe the virtual research guest, not Xbox hardware.

`.\build\Release\xsx.exe dashboard-test` runs a hidden eight-frame interaction regression. CTest includes the same path as `dashboard`. Frame pixels are rendered in the guest and copied through the existing bounded D3D12 research interface. This does not add GPU passthrough or change the Xbox trust, package, or boot paths.

### VirtIO networking

[net.hpp](net.hpp) implements a legacy PCI network function at 00:02.0 with two 128-entry split queues, I/O BAR 0xc100 and IRQ6. The built-in [Linux VirtIO driver](https://docs.kernel.org/driver-api/virtio/virtio.html) brings up eth0 at 192.0.2.2/24. The in-process peer 192.0.2.1 answers ARP, ICMP echo and UDP echo on port 7. Boot checks ping and verifies UDP payload bytes through a Linux socket.

    ip addr show eth0
    ping -c 3 192.0.2.1
    cat /proc/interrupts

The peer does not open host sockets or forward packets. There is no host bridge, NAT, internet, DHCP or DNS. Traffic outside the supported private protocols is dropped. Descriptor chain length, direction, address bounds, queue progress and frame size are checked. The device uses synchronous packet handling and has no offloads or external uplink.

### Tests

    .\build\Release\xsx.exe linux7-preview
    .\build\Release\xsx.exe linux7-test
    ctest --test-dir build -C Release --output-on-failure

Preview runs a visible four-second display with automated shell input and a separate test disk. The captured run returned 240 frames with 239 changes. The hidden regression checks 60 frames and 59 changes, synthetic pointer motion, click, wheel, Right Arrow and Space. Linux recomputes all 16,384 matrix results and all affine elements independently. The network negative test deliberately rejects invalid descriptors and malformed packets. No physical keyboard or mouse input was required for the automated run. These timings describe the included workload only.

The Release suite passed 20 tests. See [the full log](milestone7-results.txt) and [clean build runs](milestone7-clean.txt). The integrated test passed three consecutive clean-build runs. No authorized Xbox environment was used. Xbox OS and game support remain unverified.

## Milestone 6 • Eight-vCPU Linux shell

Launch linux-shell.cmd or run the following from a Windows terminal with WHP access.

    .\build\Release\xsx.exe shell

Wait for the xsx# prompt. The shell runs inside Linux as root. Try these commands.

    uname -sr
    cat /sys/devices/system/cpu/online
    grep -c '^processor' /proc/cpuinfo
    df -h /data
    echo hello > /data/greeting
    cat /data/greeting
    exit

**Use exit to sync and unmount before the 30-minute session limit.** Abrupt shutdown can leave ext2 dirty. The 64 MiB volume is stored beside the executable in xsx.exe.data.vblk with a 4 KiB private header. Back it up while stopped before removing or replacing the build directory. Only /data persists. No host directory, physical disk, WSL distribution or host network adapter is attached. Milestone 7 adds a private virtual Ethernet link. The VM formats only an image it has just created. A preexisting image must have the expected size and signature. A failed format or mount requires offline recovery. Do not mount the wrapper file as a raw filesystem.

The shell accepts console characters and redirected ASCII input. End scripts with exit. Windows terminal escape sequences are filtered and extended editing keys are limited. The original single-vCPU display remains available. Use linux7 for simultaneous eight-vCPU graphics and shell access. The interactive startup is limited to 30 minutes including boot and the UART output has a two-million-byte cap.

### Platform

* smplinux.hpp runs eight WHP processors with local APIC emulation, one worker per VP and a single lock for peripheral access. acpi.hpp supplies RSDP, XSDT, FADT, DSDT with PCI routing and a MADT with eight LAPIC entries. Linux starts the secondary CPUs. The SMP boot profile maps 1 GiB and retains the Milestone 5 host limits and pinned kernel. Guest MemTotal is lower because Linux reserves some RAM.
* The kernel uses its built-in 8250 driver for a 16550A at COM1, IRQ4. The virtual CMOS device supplies UTC to rtc_cmos. CMOS writes stay in the VM. Alarm delivery and persistent CMOS settings are unimplemented. The host delivers legacy external interrupts through WHP interrupt windows on VP0 and wakes halted processors. This is a limited legacy interrupt path without an I/O APIC.
* virtio.hpp implements a legacy PCI VirtIO block function at 00:01.0, port 0xc000 and IRQ5. The Linux virtio_blk driver enumerates /dev/vda. One 128-entry split queue handles direct descriptors for reads, writes, flushes and device ID. The backend uses synchronous file operations under the device lock. There is no MSI-X, multiqueue, indirect descriptor support or hotplug. See [Linux VirtIO documentation](https://docs.kernel.org/driver-api/virtio/virtio.html).
* image.rs builds shell.cpio from the pinned Debian [busybox-static](https://packages.debian.org/trixie/busybox-static) package 1:1.37.0-6+b10. CMake fetches the amd64 deb from [Debian](https://deb.debian.org/debian/pool/main/b/busybox/) and verifies its SHA-256. The runner checks the archive against its build-time hash. Keep shell.cpio with the executable. The package copyright file is available inside the guest at /busybox-copyright. BusyBox and Linux retain their own licenses. Keep these build products local unless distribution obligations, including corresponding source, are satisfied.

### Verification and remaining limits

    .\build\Release\xsx.exe linux8
    .\build\Release\xsx.exe virtqueue

linux8 creates two successive VMs using xsx.exe.m6-test.vblk, separate from your interactive volume. The shell checks the online CPU range and memory floor. An automated serial command writes a unique marker, exits and unmounts. The next shell must read the exact marker. virtqueue deliberately triggers four validation errors, then checks an out-of-range sector returns a device error without host file access. The expected rejection messages contain source line numbers.

milestone6-results.txt records all 18 tests. milestone6-clean.txt records formatting and persistence from a clean build. The SMP console log still reports a failed fast TSC probe, an unsupported Intel uncore performance MSR and the WSL DXG driver failing to register without VMBus. The bootloader supplies the WHP TSC frequency. No GPU passthrough is exposed. The VM is for the fixed kernel and trusted local workloads. Host file access still runs under the user's account. It has not been validated for hostile guest code. No authorized Xbox boot or game compatibility is claimed.

## Evidence and limits

XSX-SMI v2.1 in Downloads/ConsoleEmuTest ran for one simulated tick. Its estimated bandwidth, weighted lanes and ring cap describe demand. This independent implementation uses physical core counts minus two (clamped to 1–32) for one experiment. Windows controls placement. No cores are reserved. The shared chat body, prior regression suite and original system report were unavailable.

Job i belongs to lane i modulo lane count. Each slot alternates empty and ready generations. Producers block on reuse and a single consumer retires jobs in order. Depths 1, 2 and 8 exercise wraparound and uneven tails. Compare checksums across runs. Timing covers thread startup, generating and reducing 16 KiB chunks and joining. Payload rate counts each chunk once. It cannot predict DRAM, SSD or console performance. Lane count and capacity vary together. Repeat under controlled power and thermal conditions before tuning.

The original guest test runs one fixed real-mode vCPU with a single guest RX page at GPA 0x1000 backed by non-executable VirtualAlloc memory. CS base zero, RIP 0x1ff0. MOV AX,40 / ADD AX,2 / HLT. Only halt with AX 42 passes. No image input, device forwarding, guest-controlled paths or host callbacks. CTest limits guest runtime to ten seconds. See the Milestone 3 watchdog below. Keep arbitrary guests disabled pending watchdog, restricted process, memory permission tests and audited device boundaries.

The host graphics test clears a 256-square offscreen render target and checks fence completion. Pixel readback and presentation remain untested. DirectStorage verifies a 64 KiB memory copy. File queues, NVMe throughput, decompression and GPU residency remain untested. Neither API is guest accessible.

## Architecture and compatibility blockers

* [Hot Chips 32, Xbox Series X System Architecture](https://ieeexplore.ieee.org/abstract/document/9220538) identifies the original presentation. Only the publication record was accessible. [Microsoft's architecture glossary](https://news.xbox.com/en-us/2020/03/16/xbox-series-x-glossary/) describes Zen 2 and custom RDNA 2. Intel WHP and discrete NVIDIA graphics leave CPU feature exposure, timing, shared memory behavior and graphics command translation unresolved.
* [Velocity Architecture](https://news.xbox.com/en-us/2020/03/16/xbox-series-x-glossary/) combines custom NVMe, hardware decompression, DirectStorage and sampler feedback streaming. The host queue tests one component.
* [Public GDK](https://github.com/microsoft/GDK) distinguishes console GDKX access. No console SDK, keys, firmware or OS are included. Public APIs establish no console boot rights or compatibility.


## Milestone 2 • x86-64

See vm64.hpp and milestone64-results.txt. Each mode starts a fresh WHP partition. These 0BSD guest instruction arrays are embedded with assembly comments. WHP enters long mode directly with CR0.WP and EFER.NXE set. No firmware, guest bootloader or OS is involved.

| Mode | Verification |
|---|---|
| long64 | Four-level paging with CR3 at 0x1000. Guest VA 0x8000 maps to RX GPA 0x5000. A 64-bit store via VA 0x9000 reaches RW/NX GPA 0x6000. |
| protect | Deliberately relax guest PTEs in this test only. Verify WHP rejects a code write and execution from data at the expected physical addresses. The host skips the blocked write. |
| smp | Two host threads run two VPs in one partition. Each writes a unique 64-bit result and performs 10,000 locked increments at VA 0x9010. The host checks both results and the shared sum after joining. |
| devices | Byte IN from 0xEA returns 41. Byte OUT to 0xE9 updates a one-byte mailbox. The guest adds one between operations. OUT to 0xEB terminates the test as an expected rejection. No physical I/O forwarding. |

The page walker needs writable backing for the four translation pages at GPAs 0x1000 through 0x4fff. They are NX and absent from the initial guest virtual map. A privileged guest controls its own translations. WHP physical permissions remain the isolation boundary. Tests cover fixed programs only. CTest has a 10-second timeout per guest. Standalone execution uses the per-run watchdog below.


## Milestone 3

Run the modes individually with build/Release/xsx.exe followed by the mode name. The default runs each in a fresh partition. See milestone3-results.txt for the Alienware Release run. The fixed guest instruction arrays in vm64.hpp use the same 0BSD license as Milestone 2.

* **eight** launches eight WHP processors on eight host threads with local xAPIC enabled. Explicitly clearing startup suspend lets each VP start at the prepared 64-bit entry point. Each writes a distinct signature and exits via port 0xE9. This bypasses INIT/SIPI startup. WHP rejected the activity register in non-APIC partitions, so those omit it.
* **apic** maps local APIC registers at VA 0xB000 (physical 0xFEE00000). One VP programs a one-shot timer with initial count 100000. Vector 64 enters a guest interrupt gate, increments a counter, issues EOI and returns via IRETQ. Normal code signals completion via OUT. The test requires exactly one tick. No timing accuracy guarantee.
* **paging** exposes the leaf table at VA 0xA000. The guest installs a PTE for VA 0xB000, reloads CR3, writes 0x42, changes the physical target, issues INVLPG and writes 0x77. The host checks both physical pages. Initial tables remain host-built.
* **displaydisk** uses the RW/NX page at VA 0x9000 as a shared buffer. Byte OUT to 0xD0 writes its first 512 bytes to RAM sector AL. OUT to 0xD1 reads it back. Only sectors 0–7 exist. OUT to 0xD2 copies the page into a 32 by 32 offscreen ARGB8888 front buffer with 128-byte rows. The guest writes sector 3, clears the buffer, reads it back and tiles it. The host verifies all pixels and rejects sector 8. Both devices are transient and have no host disk or display passthrough.
* **watchdog** spins indefinitely until WHP reports cancellation at a nominal 50 ms deadline. watchdog.hpp wraps every VP run including the original real-mode guest. The default is two seconds per entry, with repeated cancellation attempts and a separate ten-second CTest timeout. This cannot terminate a stalled host driver or bound an unlimited sequence of exits.

## Milestone 4 • Unified eight-processor boot

The guest is an original 0BSD teaching OS in kernel.cpp. CMake assembles it into build/kernel.bin and embeds the text section in the host. It has two cooperative kernel tasks with private stacks, a page fault handler, an interrupt handler and seven secondary workers. It runs one frame and exits. There is no shell, user mode, general-purpose loader, firmware or third-party OS distribution.

    .\build\Release\xsx.exe boot
    .\build\Release\xsx.exe show
    .\build\Release\xsx.exe reject

Both boot and show create two independent WHP partitions in sequence and require the second disk counter to be one higher. Show displays the second frame for about four seconds. Reject checks an unsupported fault and reserved or out-of-range disk requests. These tests supplement the Milestone 3 exercises.

1. The host supplies initial tables and starts only the BSP in long mode at 0x8100. A supervisor write to unmapped VA 0xC000 enters vector 14. The handler checks CR2 and error code 2, maps an NX page at GPA 0x7000, invalidates the translation and returns to retry. A write to 0xD000 in reject goes to the fatal port 0xEF.
2. The BSP broadcasts xAPIC INIT and SIPI vector 5. APs start in real mode at physical 0x5000 and enable long mode themselves. Each chooses its stack by local APIC ID. Once the online mask reaches 0xFE, the BSP sends vector 0x41 to the seven APs. Each acknowledges with EOI and renders a band. Startup uses a fixed pause loop suited to this WHP experiment. CPU IDs 0–7 are assumed.
3. The storage task uses byte OUT 0xD1 for a read and 0xD0 for a write. The host accepts sector 1 in this fixed sequence and exchanges 512 bytes at 0x1C000. disk.hpp reserves sector zero for the image signature. The 64 KiB xsx.exe.m4.disk beside the executable persists until the build directory is removed. Writes are flushed. Keep this directory writable and trusted. Tests increment the counter. No guest-selected file paths or physical disks are exposed.
4. The BSP display task renders band zero and waits for the other seven. OUT 0xD2 signals a 64x64 RGBA8 frame at 0x18000. The host checks every pixel against the expected bands, copies the frame to a DX12 swap-chain buffer, verifies GPU readback and calls Present. Port 0xE9 ends each VP. This is a single-frame test with host-side presentation.

## Milestone 5 • Direct Linux boot

    .\build\Release\xsx.exe linux
    .\build\Release\xsx.exe linux-preview
    .\build\Release\xsx.exe linux-show

The first command runs a hidden 60-frame regression with synthetic input. The second opens a four-second preview. The third opens an interactive display for up to five minutes. Use the arrow keys to move the crosshair, Space to change the accent color and Escape or close to finish. The view is drawn by the custom Linux PID 1. There is no shell, desktop distribution, network or host directory mount. The original default and boot commands still exercise the teaching OS. Use CTest for both implementations.

### Boot contract

linuxvm.hpp reads the locally installed C:\Program Files\WSL\tools\kernel directly. No WSL distribution or WSL service is launched. The supported bzImage is Linux 6.18.58.1-microsoft-standard-WSL2, 15,795,200 bytes, SHA-256 4845ac8718804c91f3b5cbb9c09c856732612af4e1729faf402f727b0f3285b6. A missing or updated image fails closed. Review the new setup header, offsets and boot requirements and retest before changing the pin. No kernel is bundled. See the [Linux x86 boot protocol](https://docs.kernel.org/arch/x86/boot.html) and [WSL kernel sources](https://github.com/microsoft/WSL2-Linux-Kernel).

One WHP virtual processor enters long mode with 512 MiB of private committed RAM, an identity map, GDT, boot_params at 0x10000, E820 entries, command line at 0x20000, compressed payload at 16 MiB and initrd at 384 MiB. The loader skips the pinned 16 KiB setup area and enters at payload + 512 with RSI pointing at boot_params. This is a direct loader for one exact kernel. image.rs builds a deterministic newc archive with a freestanding statically linked /init built from init.cpp. PID 1 reports its getpid syscall result through CPUID leaf 0x58535835 at CPL 3. The test also requires nanosleep, disk and display completion.

### Interrupts and devices

* Linux runs in legacy PIC mode. A host thread requests a nominal 4 ms tick. IRQ0 is coalesced and delivered through the WHP interrupt window at vector 0x30 when unmasked. A specific EOI clears the in-service flag. This is a partial PIC and timer implementation. The separate eight-vCPU boot now uses asynchronous disk workers that stage one sector and send xAPIC vectors 0x42 and 0x43 to processor zero. Its guest handlers acknowledge both before proceeding.
* The Linux userspace driver exchanges 32-bit words through the private CPUID leaf. Commands 2 and 3 start a write or read, 4 polls completion, 0x100–0x17f fill a staging block and 0x200–0x27f retrieve it. asyncdisk.hpp allows one outstanding 512-byte request with a maximum of 16 completions. The test writes sector 7 of xsx.exe.linux.disk, clears the staging buffer and checks all 128 words on readback. It also tests reserved, out-of-bounds and busy responses. The 64 KiB image is local to the executable directory and separate from xsx.exe.m4.disk. Both are disposable research images. No host disk passthrough or Linux block driver is present.
* Command 6 presents a page-aligned 320×180 RGBA8 frame. scanout.hpp walks readable guest pages while the sole VP is stopped, bounds every physical address, stages the pixels through host memory and verifies GPU readback before DXGI Present. It returns only allowlisted window key messages. Command 7 reports cursor position. The regression posts a Right Arrow message to this window and verifies movement from 160 to 164. No physical keystroke was required. This is a custom userspace interface, separate from PS/2 and VMBus graphics.

### Isolation and remaining limits

The Linux runner applies a one-process Windows job and 2 GiB process commit cap, blocks child creation and remote/low-integrity image loading, and disables token privileges. Virtual RAM is non-executable on the host. Linux controls guest page permissions inside the WHP read/write/execute RAM mapping. The guest has no arbitrary filename or host pointer API. The VP loop limits exits, serial output and elapsed time. Headless runs have a 25-second deadline and a 50-second CTest guard. Visible runs have a 330-second outer deadline. Host driver stalls can still block standalone execution. The process retains ordinary user file permissions. Keep the working directory and binaries trusted. This is not a sandbox for arbitrary untrusted operating systems.

The Linux serial log includes failed fast TSC calibration, missing RTC, i8042 and DXG/VMBus probes. Boot uses the WHP TSC frequency and custom devices. This single-vCPU profile retains its original device interfaces. See Milestone 6 for the separate SMP shell and disk path. No authorized Xbox boot environment was used. Xbox OS and game compatibility remain unverified.

### Alienware verification

milestone5-results.txt records all 16 CTest cases. The Linux test completed 60 readback-verified frames with 59 changes, two disk completions, one synthetic key and 152 acknowledged interrupts. A separate linux-preview run completed 240 frames with 239 changes and 333 acknowledged interrupts in the four-second display interval. These measurements describe this synthetic workload only.




## Series X research profile

    .\build\Release\xsx.exe --xbox
    .\build\Release\xsx.exe --xbox --iso "D:\Lab Media\test.iso"

The first command runs an embedded x64 fixture. The second first reads up to 32 sectors starting at LBA 16 via the bundled DirectStorage SDK. Rust checks ISO 9660 and UDF recognition markers and reports an El Torito marker. This is a bounded signature scan. It cannot determine bootability or authenticate media. The first four descriptor bytes enter the test as data. No external code executes. Use local regular images from trusted sources. Tests used synthetic media only.

The local ID file is created alongside the executable and needs a writable directory. Eight WHP vCPUs run sequential arithmetic checks against a shared NX page. The fixture maps a research-only 16 GiB guest physical window at 4–20 GiB, above the PCI hole. First access to each of eight selected data pages triggers a WHP exit and a 4 KiB allocation. Rust rejects out-of-range and execute requests. The harness services one fault per VP and commits 32 KiB in total. This tests addressing and permissions, not full working-set performance. The host verifies D3D12 results using the existing AcceleratedDisplay compute queue. Its Linux accelerator label identifies reused code. No Linux kernel starts in this mode.

### Linux assumptions in the baseline

* linuxvm.hpp pins the WSL kernel by size and hash. Guest physical RAM starts at zero with a single RWX WHP mapping of 512 MiB or 1 GiB. E820 advertises low RAM below 0x9f000 and high RAM from 0x100000. CR3 points at 0x1000, followed by tables at 0x2000 and 0x3000 with 2 MiB identity mappings. GDT is at 0x4000, boot parameters at 0x10000, command line at 0x20000, stack at 0x90000 and SMP ACPI root at 0xe0000. Linux enters at 0x01000200 with RSI pointing at boot parameters. The initramfs begins at 0x18000000.
* EFER MSR 0xc0000080 controls long mode and NX. The long-mode setup uses 0xd00. The APIC test uses IA32_APIC_BASE 0x1b with 0xfee00900 and xAPIC MMIO at 0xfee00000. No console security MSRs are implemented.
* The private CPUID leaf 0x58535835 requires CPL 3. Single-CPU RCX commands 1–7 report PID, write, read, poll, finish, update the framebuffer and acknowledge cursor movement. Commands 0x100–0x17f and 0x200–0x27f transfer words to and from a sector buffer. AsyncDisk uses a 64 KiB file with one outstanding request and data sectors 1–127.
* SMP RCX 6 terminates. accelerated.hpp handles 0x7100 affine compute, 0x7101 scene rendering, 0x7102 shutdown and 0x7103 matrix multiplication. RBX addresses a 640×360×4 guest buffer and RDX carries parameters. WHvTranslateGva checks pages in the 1 GiB guest. D3D12 executes fixed host shaders, waits on a fence and copies readback into guest pages. No guest GPU command stream is accepted.
* PCI configuration uses 0xcf8/0xcfc. VirtioBlock at 00:01.0 uses I/O BAR0 0xc000 and IRQ5 with a 64 MiB payload behind a private 4 KiB header. VirtioNet at 00:02.0 uses I/O BAR0 0xc100 and IRQ6 on an isolated network. Queue capacity is 128. COM1 uses 0x3f8 and IRQ4. The memory fixture exposes no PCI devices. The media fixture uses the existing VirtIO block queue directly.

### Compatibility blockers

[Series X specifications](https://www.xbox.com/en-us/consoles/xbox-series-x) describe unified memory and custom hardware. The 10 and 6 GiB budgets are descriptive. WHP exposes host x64 behavior. Zen 2 fidelity, RDNA 2 registers, native command submission, GPU passthrough, bandwidth simulation, NVMe and Velocity decompression remain unimplemented. [Secure Boot](https://learn.microsoft.com/en-us/windows-hardware/design/device-experiences/oem-secure-boot) requires trusted firmware and [HVCI](https://learn.microsoft.com/en-us/windows/security/hardware-security/enable-virtualization-based-protection-of-code-integrity) requires a configured virtualization security environment. No verified console firmware, device identity, encrypted package specification or authorized boot environment was supplied. The [public GDK](https://github.com/microsoft/GDK) does not supply this project with those components.

There is no Windows or Xbox installer boot path, Xbox account or Store integration, attestation, entitlement verification, game installation, live KD transport, library mount, ISO installer or Hyper-V appliance. No game has been tested. The [Xbox skill](plugins/xbox/skills/xbox/SKILL.md) describes separate lab workflows. Build outputs require the DirectStorage DLLs. Host code uses C++23 and Rust, with inline assembly for x86 entry and interrupts and HLSL for shader execution.


### Series X update media

    .\build\Release\xsx.exe --xbox --osu .\build\OSU1.zip
    .\build\Release\xsx.exe --xbox --osu-test .\build\OSU1.zip

Use an unmodified [Microsoft OSU1 archive](https://www.xbox.com/xboxone/osu1). The [console instructions](https://support.xbox.com/en-US/help/hardware-network/console/offline-system-update) assume a functioning Xbox Startup Troubleshooter and an NTFS USB drive. The OSU2/OSU3 decision tree applies only to original Xbox One hardware.

The first command inspects the final 64 KiB for a single-volume ZIP or ZIP64 directory without an archive comment. It requires the current Series X filename pattern, up to 512 entries, and the ScarlettHost, system and updater XVD names. Exit 3 means missing or unsupported metadata. A recognized directory provides no proof of payload integrity, signature, or a bootable image.

The second command also tests raw read-only transport. A host-prepared split queue lies in guest physical memory at 0x11000. Only 0x10000 through 0x13fff are eligible for device DMA. Four embedded WHP probes notify the device and read the status. The host compares the first and last sectors with independent reads including zero padding. The other two requests must reject an out-of-range read and a write. The automated xbox_media test uses the executable as sample data. No update contents are executed or installed. The ZIP is not an NTFS recovery drive. USB controller emulation, a trusted recovery environment, XVD mounting, OS servicing and Xbox services remain unresolved.

### Local recovery test record

The [public release notes](https://support.xbox.com/en-US/help/hardware-network/settings-updates/whats-new-xbox-one-system-updates) list 10.0.26100.9691 (xb_flt_2610ge.261201-2200) for December 9, 2026. This is a reference target. No installed OS build or archive-to-build mapping has been verified.

The Microsoft OSU1 download tested locally was 6,323,186,046 bytes with SHA-256 1FF5DCD43CCB90BFE2FCE5C0944A8ACC80CDB560A1B8A77F06FF9480237C7325. The hash records this local copy only. 7-Zip tested 46 files totaling 6,411,440,128 bytes without errors. The WHP read-only probe matched the final partial sector starting at byte 6,323,185,664. Logs are in build/osu-hardware.log and build/osu-regression.log. These tests do not verify XVD signatures.

### File-backed NTFS recovery media

The optional Windows Rust tool recovery.rs consumes OSU1_ZipDrop/OSU1.zip. It checks the exact local SHA-256 listed above before unpacking. The tool creates a new 8 GiB raw NTFS volume under build, copies the complete $SystemUpdate directory through a temporary uncompressed WIM, extracts the files back from NTFS and compares each file byte-for-byte. It only publishes build/recovery.ntfs after all 46 match. Allow about 23 GiB of temporary free space. The output stays local. It contains Microsoft software and must not be included in source distributions.

Prerequisites include Windows 7-Zip in its default Program Files directory, CMake, Rust and WSL Ubuntu. For Ubuntu 26.04 x64 prepare the tools in an empty build/ntfs-tools directory. In Ubuntu, from that directory, run the following commands without installing services.

    apt-get download ntfs-3g libntfs-3g89t64 libfuse3-4 wimtools libwim15t64
    for pkg in *.deb; do dpkg-deb -x "$pkg" local; done

From a Windows terminal at the project root, run the following commands. The image builder requires a fresh stage directory name and refuses to overwrite an existing image. For an existing image run only the last command.

    cmake --build build --config Release --target recovery_tool
    .\build\recovery.exe
    .\build\Release\xsx.exe --xbox --recovery-test build/recovery.ntfs

The test checks a raw NTFS volume with 512-byte sectors, 4 KiB clusters, in-range MFT and mirror locations, and identical primary and backup boot sectors. It exercises read-only VirtIO requests from the fixed guest. It does not authenticate payloads or execute boot sectors. A raw NTFS volume is only the data layout for recovery. No partition scheme or Xbox USB enumeration has been verified. Xbox Startup Troubleshooter, the console firmware trust chain and a supported VM boot contract remain unavailable. The public Microsoft GDK describes game development and does not supply the missing boot environment.
Local run with the pinned ZIP built an 8 GiB NTFS 3.1 volume. All 46 XVD files (6,411,440,128 bytes) matched after extraction back from the volume. WHP probes read offsets 0 and 8,589,934,080 and rejected writes and past-end reads. See build/recovery-hardware.log and build/recovery-regression.log. No Xbox recovery program ran.

### Independent recovery loader and startup diagnostics

    .\build\Release\xsx.exe --xbox --startup .\build\recovery.ntfs

Run from the project root. This starts our embedded C++23 recovery stage on WHP vCPU 0. Rust checks the NTFS geometry and mirrored boot sector before attachment. The host sets up a read-only VirtIO device and a 1792 MiB non-executable transfer region. The guest creates requests, reads NTFS records, restores update sequence fixups, resolves updater.xvd, ScarlettHost.xvd and system.xvd under the root $SystemUpdate directory by parent reference, and stages them in separate regions. The host compares the complete bytes with SHA-256 digests calculated independently from the original ZIP. Only the built-in code runs.

The parser targets this local image format. It supports 1 KiB file records and a contiguous MFT and up to eight non-sparse data runs per required file. It scans up to 512 records and rejects unsupported layouts. For the pinned archive the loader read three payloads in 540 requests, including both extents of system.xvd. See build/startup-evidence.txt and build/staged-regression.log. CMake includes recovery_startup when build/recovery.ntfs exists at configure time.

Exit 0 means the diagnostic completed and all three payloads matched. Exit 3 indicates invalid geometry or backup sector. Exit 4 indicates guest filesystem or disk failure. Exit 5 indicates a payload mismatch. Exit 6 indicates a run budget violation. Other host failures return 1. Use a fresh verified recovery volume for media errors. Do not apply this diagnostic image to physical drives.

The SHA-256 check identifies known files. It does not authenticate Microsoft signatures, mount the XVD, initialize the console trust chain or provide an authorized executable entry point. No OS installation, Xbox sign-in or game launch occurred.

This workspace uses XSX_STAGE=ON. The default build writes build/candidate/Release. Use cmake --build build --config Release --target publish to run CTest and then publish the executable and runtime files to build/Release. The recovery image must exist at configure time for the full staging test. The public executable has no authorized XVD execution or Xbox OS handoff.

### Windows trust provider check

Build the optional C++23 tool with `cmake --build build --config Release --target trust_probe`. Pass ordinary local file paths to `build/Release/trust_probe.exe`. This utility uses CryptSIPRetrieveSubjectGuid followed by offline Authenticode verification if a provider recognizes the file. It cannot grant console trust. Exit 1 indicates a lookup or verification failure, and 2 indicates an invalid input.

On this Alienware, ntoskrnl.exe returned success. The three files extracted directly from the pinned OSU1 ZIP matched the guest staging hashes. All returned TRUST_E_SUBJECT_FORM_UNKNOWN (0x800B0003) during provider lookup. Signature verification never ran for the XVDs. No conclusion about their signature validity follows. See build/trust-probe.log. A trusted Xbox-specific loader and the authorized VM boot interface remain missing.

### Independent XVD integrity verifier

The startup command validates the three staged OSU1 files with a Rust parser and Windows CNG SHA-256. The supported subset is the observed dynamic encrypted XVD v3 layout with a hash tree starting at page 3 and no embedded XVD or mutable pages. The full-file SHA-256 pins remain mandatory. The verifier checks the top page against the header root, child hash pages against their parent entries and every stored data page against its leaf. For this profile internal digest prefixes use 24 bytes and data digest prefixes use 20 bytes. Missing logical pages of sparse drives are not materialized. Raw payloads remain encrypted and non-executable.

The implementation uses the community [XVD structures](https://github.com/emoose/xvdtool/blob/master/LibXboxOne/XVD/XVDStructs.cs), [hash tree reference](https://github.com/emoose/xvdtool/blob/master/LibXboxOne/XVD/XVDFile.cs) and [signature algorithm reference](https://github.com/emoose/xvdtool/blob/master/LibXboxOne/Crypto/HashUtils.cs). This profile is not a Microsoft specification.

Optional diagnostic syntax for an independently authenticated public verification key follows.

    .\build\Release\xsx.exe --xbox --startup build\recovery.ntfs --public-key <public.blob>

Supply only a Windows CNG RSA-4096 public blob. No private key is needed. The optional comparison uses RSA-PSS with SHA-256, 32-byte salt and header bytes 512 through 4095. Exit 7 indicates an unsupported profile or failed tree check, 8 indicates key import failure and 9 indicates a failed signature comparison. Zero without a key means integrity checks only. The program never treats an arbitrary matching key as a trust anchor. The original signature profile has not been confirmed against an authenticated Microsoft verification key. Neither verification mode starts Xbox OS.

Local testing matched 27,370 updater pages, 18,190 ScarlettHost pages and 388,110 system pages. A synthetic RSA test accepted a generated signature and rejected modified headers and signatures. The real updater failed comparison with an unrelated transient key as expected. See build/xvd-regression.log and build/startup-evidence.txt. An authorized XVD decryption and execution environment, verified boot chain and console service integration remain unavailable.

### Recovery memory isolation

After the fixed guest exits, C++ snapshots the loaded file descriptors. Rust rejects zero sizes, unaligned ranges, overflow, slot overlap and ranges that include the control area. The host disables the VirtIO queue, closes the device handle and removes the entire transfer mapping. It applies PAGE_READONLY to the backing storage. After full verification a fixed executable probe issues guest reads. For each unmapped data request Rust checks the 4 KiB page and its parent hashes up to the header root. WHP maps that single page read-only and resumes the interrupted load. The host checks the returned word, confirms a guest write fails on the mapped page and removes the mapping. Tests cover the first, middle and last stored data pages for each file and reject header access. This path returns encrypted storage bytes only. No payload is executable.
The current stage ends after measurement and tears down the partition. It does not provide hardware attestation, decryption, a verified Microsoft signing identity, XVD mounting or an Xbox boot entry point. An authorized provider and its documented boot interface are still needed. The latest test logs are build/pager-regression.log and build/startup-evidence.txt.


### Independent encrypted-page execution test

    .\build\Release\xsx.exe --xbox --handoff-test

C++ uses Windows CNG AES and Rust applies XTS masks for one complete 4096-byte data unit. The public test key is the byte sequence 00 through 1f. Unit 42 uses little-endian encoding. The fixed original guest is ten bytes followed by zero padding. The ciphertext SHA-256 was independently calculated with OpenSSL AES-128-XTS. Wrong key, wrong unit and three single-byte corruptions must fail the embedded plaintext digest check before mapping. The test grants guest read/execute permissions only to the pinned original code. Each of eight vCPUs returns its response to a fresh challenge via shared memory and port 0xe9.

XTS provides confidentiality only. See https://csrc.nist.gov/pubs/sp/800/38/e/final. The hard-coded lab digest is a known-answer check, not console attestation. This test neither imports retail keys nor establishes the XVD data-unit mapping, key provisioning, firmware state or OS entry protocol. The separate --startup command continues to examine ciphertext without executing it. Logs are build/handoff-evidence.txt, build/handoff-regression.log and build/startup-evidence.txt.

## Milestone 8 • Visible EDK II firmware boot

Run firmware-boot.cmd after building. Press Enter in the QEMU window to exit.
Requires the local Windows QEMU distribution in build/qemu with SDL, TCG and
share/edk2-x86_64-code.fd, plus build/recovery.ntfs from the recovery procedure.
Use the existing x64 build directory.

    cmake --build build --config Release --target firmware_check
    .\build\firmware.exe show

The check target builds the FAT16 EFI disk and runner, then boots headlessly.
It records firmware output in build/efi-test.log and QEMU interrupts and CPU
reset state in build/efi-cpu.log. Visible mode logs to build/efi-guest.log.
The 60-second startup watchdog ends when the EFI app reports XSX PASS.

This separate Q35 guest uses eight emulated CPUs, 1 GiB RAM, volatile firmware
variables, no network and two read-only VirtIO disks. The original EFI app
checks GOP video fill, enumerates PCI functions and compares NTFS primary and
backup sectors with the expected geometry. It does not mount NTFS, verify XVDs
or launch Xbox OS. The WHP recovery verifier remains a separate command.

## Milestone 9 • Windows PE x64

Double-click winpe-boot.cmd to start the prepared guest. Wait for wpeinit
to return to the X:\Windows\System32 prompt. Use ver to check Windows,
Ctrl+Alt+G to release input, and wpeutil shutdown to power off.

For a fresh build, keep the Milestone 8 QEMU distribution under build/qemu.
With Python 3, Windows x64 boot files and 7-Zip installed, run the following
from PowerShell with the VM stopped.

    .\firmware\prepare-winpe.ps1
    .\winpe-boot.cmd

The preparation script downloads and verifies the Microsoft ADK WinPE x64
cabinet and builds build/pe/sata.img using the local Windows DVD BCD, SDI
and EFI boot manager. Keep the generated Microsoft media local. The image
uses an MBR partition because the unpartitioned version returned No mapping.
The Q35 guest uses TCG, two virtual CPUs, 3 GiB RAM, VGA and a temporary
SATA overlay. No host disks, network or Xbox media are attached. Writes
are discarded at shutdown. See build/pe/sata.log for EDK II diagnostics.
This checks Windows startup with QEMU devices, independently of the native
WHP device implementations.

## Milestone 10 • Xbox recovery diagnostics

    cmake --build build --config Release --target xsx recovery_firmware
    .\build\firmware.exe recovery-test
    .\xbox-recovery.cmd

The launcher first runs the WHP verifier on build/recovery.ntfs, using
candidate/Release when present, otherwise Release. A successful check
starts a separate QEMU guest with the same file attached read-only.
The two guests share the bounded NTFS parser in recovery_index.hpp.
The EFI app walks the MFT, locates the three update files, checks their
extent bounds and reads their first 4 KiB through EFI Block I/O.
It displays the file sizes and checks the XVD magic and two format fields.
Press Enter to exit. The last visible run is logged in build/efi-guest.log.

The two runs do not share guest memory or establish a chain of trust.
XSX PASS reports diagnostic completion only. The halt is implemented by
our EFI application. No Xbox firmware, loader or kernel runs. A supported
authenticated loader and its platform interface remain unavailable.

## Milestone 11 • Signed development kernel

Use the configured Release build, the Milestone 8 QEMU distribution,
Python 3 and Cargo. Close any earlier Milestone 11 window before rebuilding.

    cmake --build build --config Release --target signed_check
    .\signed-boot.cmd

The build signs lab-kernel.efi using a fresh in-memory Ed25519 key.
The loader embeds the public key, signature and PE bytes. No private key
file is created. The trust boundary starts at this loader. Replacing the
loader could replace its trust anchor. This demo does not enable firmware
Secure Boot, use TPM attestation or authenticate any Microsoft software.

The negative test changes one byte and must exit without entering the
kernel. The positive test compares the guest SHA-256 log with the host
file, checks PE section flags and entry bounds in the loader and relies
on EDK II for image mapping and relocation. After ExitBootServices the
single-CPU kernel installs an INT3 handler, resumes, draws register values
directly to the framebuffer and halts. Close the QEMU window to exit.
Only the read-only lab disk is attached. See build/signed-show.log,
build/rejected-test.log, build/signed-test.log and build/m11.png.

## Milestone 12 • Eight-processor signed kernel and recovery media

Use the Milestone 11 prerequisites and the 8 GiB build/recovery.ntfs image.
Close the previous platform window before rebuilding or relaunching.

    cmake --build build --config Release --target platform_check
    .\platform-boot.cmd

The test rejects a modified kernel before running the signed one. The
launcher uses QEMU Q35 with TCG, eight vCPUs, 1 GiB of RAM, a read-only
VirtIO boot disk, a read-only NVMe recovery namespace and no network.
The development key is independent of the Milestone 11 build.

After ExitBootServices, the kernel allocates pages from a 64-page pool,
installs identity mappings, checks the ACPI MADT and tests the local APIC
timer. The bootstrap processor sends INIT and SIPI. Each secondary CPU
switches to long mode, selects its own stack, records CR3 and sets its
APIC ID bit. The CPUs sum disjoint portions of a range before the secondary
cores halt. This is a bring-up test without a scheduler.
The bootstrap CPU scans PCI bus zero, maps the NVMe BAR and initializes
polled admin and I/O queues. The kernel reads NTFS metadata and checks
the first 4 KiB of three XVD files for the magic and format fields.
It does not verify full XVD contents, decrypt them or execute Xbox code.
The kernel halts with the results displayed. Close the window to exit.
See build/m12/signed-show.log and build/m12/screen.png.

## Milestone 13 • Unified UEFI boot menu

Double-click boot-menu.cmd. Press 1 or Enter for Windows PE, 2 for the
signed kernel, 3 for EFI diagnostics or Esc to shut down. In PE the
startup script locates the recovery drive by filename, counts the XVD
files and prints three file sizes. Use dir D:\$SystemUpdate (substituting the displayed drive) for the listing and
wpeutil shutdown to exit. Ctrl+Alt+G releases the QEMU input grab.

All three choices share Q35, TCG, eight vCPUs, 3 GiB RAM, VGA, a SATA
boot disk and an NVMe recovery disk. QEMU discards writes to both disks
on shutdown. No physical disks or network adapters are connected.
The NVMe image contains a partitioned copy of build/recovery.ntfs.
Recreate it after changing the source volume. Allow about 10 GiB free.

To rebuild, close the menu guest first. Use the Milestone 9 and 12
prerequisites, WSL Ubuntu and the local wimlib package in build/ntfs-tools.
Run from PowerShell at the repository root.

    .\firmware\prepare-menu.ps1
    python firmware/partition.py
    cmake -S . -B build
    cmake --build build --config Release --target menu_check
    .\boot-menu.cmd

menu_check tests choices 2 and 3 headlessly. For a visible PE demonstration,
python firmware/menu.py --demo selects PE after 12 seconds unless another
choice was made. It saves the menu and samples the guest display every
five seconds for up to four minutes in build/m13. Normal interactive mode
does not capture screenshots. Logs are show.log, 2.log and 3.log in that
directory. All boot entries are development tools. No Xbox OS is executed.

## Milestone 14 • Windows PE recovery inspector

Double-click recovery-inspector.cmd. The demo selects option 4 after
four seconds. For the interactive menu use python firmware/menu.py --inspector.
Option 4 writes a flag to the temporary SATA overlay. The startup script
runs the inspector embedded in the PE image when that flag is present.
Esc returns to the prompt after the scan. Use wpeutil shutdown to exit.

The native Win32 application opens the recovery files for reading, runs
four workers and uses the Rust verifier in media.rs with Windows CNG
SHA-256. Each result describes the stored data and tree pages covered by
the supported XVD format. A match means the tree agrees with the root
in that file. No publisher signature, decryption or OS execution is involved.

Start with the Milestone 13 disk and prerequisites. Run these commands
from the project root after closing any previous inspector VM. Repeat the
image preparation step after changing the inspector or startup script.

    cmake -S . -B build
    cmake --build build --config Release --target inspector xvd_audit
    .\firmware\prepare-menu.ps1 -Inspector
    cmake --build build --config Release --target inspector_boot
    .\recovery-inspector.cmd

The demo saves guest display snapshots in build/m14. For a host cross-check
run build\Release\xvd_audit.exe against a directory containing the extracted
XVDs. It prints one row per file with the name, bytes, hash-tree status
and verified data page count. WinPE serial logging depends on COM1 support.

## Milestone 15 • Install and cold boot a signed kernel

Use the Milestone 11 toolchain and the QEMU distribution including qemu-img.
No Xbox recovery files, Windows PE or physical disks are needed.

    cmake -S . -B build
    cmake --build build --config Release --target ssd_check
    .\ssd-install.cmd
    .\ssd-boot.cmd

The check uses temporary storage. The visible installer creates a fresh
1 TB decimal sparse QCOW2 disk in build/m15/ssd on the first run. Later
installation demos use new demo-* directories to preserve that first disk.
ssd-boot.cmd starts the first installation directly. Close its window
before reopening it. The persistent image lives inside the ignored build
directory. Preserve the ssd folder before clearing build outputs.

The signed installer kernel checks target identity and samples blank sectors,
writes the two GPT copies and the used portion of a 16 MiB FAT16 EFI volume
over NVMe, flushes, reads back every written byte and verifies GPT checksums.
The remaining SSD space is unallocated. QEMU exits and qemu-img checks the
disk. A fresh Q35 VM with eight vCPUs and 3 GiB of RAM boots only the NVMe
disk. The installed loader checks the embedded development kernel signature.
The launcher compares the kernel measurement to the installation record.
The kernel verifies storage and CPU startup, then halts on the result screen.
See install.png, cold.png and the corresponding JSON arguments and logs in
the SSD directory. The trust boundary is the lab loader, as in Milestone 11.

## Milestone 16 • Separate Windows Server evaluation SSD

Launch windows-boot.cmd for a full Windows Server 2025 Datacenter Evaluation
guest. The source is Microsoft's preinstalled evaluation VHDX. Windows first
boot may require interactive license review and administrator setup. The guest
has no network adapter. Use Windows shutdown before closing QEMU.

For a first build only, use Python 3.11+ with Tk and the QEMU tools from
Milestone 8. In PowerShell at the repository root run the following.

    python firmware/windows/prepare.py
    python firmware/windows/windows_vm.py --test
    .\windows-boot.cmd

The preparation script downloads the Microsoft evaluation disk when absent,
converts it to standalone QCOW2 and compares guest-visible sectors. It
refuses to replace an existing build/m16/windows.qcow2. Preserve that file
before cleaning build outputs. The launch command attaches only this SSD.
It does not use the M15 disk, the Xbox recovery image or an installation ISO.
The telemetry test uses a temporary overlay on a small lab guest instead.

The diagnostics panel reports QMP status, virtual hardware, CPU consumption
of the host QEMU process, guest resets and SSD throughput. Uptime measures
the QEMU session. Firmware progress comes from the EDK II debug log. None
of these counters alone establishes Windows setup completion. The QMP
transport uses local standard I/O. Session logs are in build/m16/live*.
Software emulation is the default. The experimental --whpx option stalled
after leaving firmware on this machine.

## Milestone 17 — signed research boot and recovery monitor

Build the Release xsx target in build/, then launch run-m17.cmd from Windows with
WHP and Python 3 with Tk. The monitor prefers build/candidate/Release/xsx.exe
when present. It streams the m17 command, saves build/m17/boot.log and renders
build/m17/guest.ppm. Run xsx.exe m17 from the repository root for console output,
optionally passing the recovery.ntfs path. Exit 10 means staging succeeded and
the Xbox trust provider is unprovisioned. Use m17-test for the lab-only test.
CTest m17_recovery checks the combined outcome when recovery.ntfs was present
at configure time.

The build creates an ephemeral research root and a signed Ed25519 leaf binding
for ABI 17 AMD64. The compiled host is the trust boundary. The signed volume
contains one PE file and a directory block. The loader supports only the lab
four-section layout, one DIR64 fixup and one Report import. The kernel requests
AP entry through the host, with eight VPs scheduled sequentially. Each reads
the RAM disk and writes a trace record and framebuffer tile. The monitor retains
a snapshot after partition teardown. This WHP profile has xAPIC and no NVMe,
ACPI tables or persistent disk. Recovery runs in a separate partition. Its
pinned digests and hash trees do not establish Xbox publisher authentication.

## Milestone 18 — resident WHP research kernel

Run `run-m18.cmd` from the project after building the Release xsx target.
The Tk monitor prefers build/candidate/Release/xsx.exe and uses the binary
m18-stream pipe. Restart waits for the previous worker process to exit.
Shut down retains the disk. Only one instance can own a given disk at a time.

The first launch provisions a 64 MiB GPT file under build/m18/ssd-*.img.
The filename is derived from the research image, so changing the image starts
a fresh disk and leaves the old file alone. Preserve build/m18 across cleanups.
Every boot reads the signed volume from the system partition, checks the
lab chain embedded in the host and maps the PE using the ABI 17 loader.
The guest checks GPT and requests the next boot counter in the settings
partition. The host restricts writes to this counter and flushes it to disk.
This is a paravirtual sector service, with no NVMe or UEFI dependency.

The BSP reads the boot sector and first MFT sector from build/recovery.ntfs
through the same partition's read-only sector service. Its scan request starts
a host worker that enumerates the local NTFS layout and checks XVD hash trees.
The worker buffers one file at a time. The original drive is opened read-only.
A tree match establishes internal consistency only. No Xbox execution or
publisher authentication is performed.

Eight persistent worker threads run the guest VPs concurrently. Each frame
requires all eight to exchange sequence numbers and meet at a guest atomic
barrier. The host checks their individual records and timestamp progress before
streaming the RGB buffer. The green markers show rounds, not utilization.
Timing is host paced. This profile uses shared mailboxes instead of interrupt
delivery. The live log in build/m18/live.log samples every 50th frame.

Run `ctest --test-dir build -C Release -R m18_cold_boot --output-on-failure`
for two cold boots on a separate test disk. The test checks the persistent
counter, rendezvous, and the 46-file recovery fixture.

## Milestone 19 — platform and execution monitor

Build with `cmake --build build --config Release --target xsx` and launch
`run-m19.cmd`. Windows Hypervisor Platform, Python with Tk, and the local
build/recovery.ntfs fixture are required. The monitor prefers the Release
candidate when present. The signed kernel changed, so the image-specific
Milestone 18 disk installer creates a new 64 MiB disk. The older disk remains
on disk. Only one live monitor can own the same disk at a time.

The dashboard receives binary RGB frames and trace events over the
m19-stream pipe. build/m19/execution.log contains the signed system volume
digest, per-VP entry evidence, periodic register samples, and the three
core XVD digests. The display renders a guest-expanded 1280 × 720 framebuffer
at half size. The guest uses the existing 320 × 144 drawing grid.

The WHP profile allocates 16 MiB and provides RSDP, XSDT and MADT topology
tables. Eight workers rendezvous in the guest. Each round uses a local timer
on VP 0 and a broadcast IPI to the other seven VPs. The host checks the
interrupt totals and paces frame submission. The storage experiment uses
a synthetic PCI class descriptor and one preconfigured NVMe-format queue
for four sector reads. Its doorbell uses the lab Report call. It lacks a
general PCI bus, NVMe admin queue, MMIO controller and standard driver support.
Settings writes still use the constrained boot-counter service.

WHP single-steps the first instruction on each VP. Each frame samples one
VP in rotation by stepping the return from the Report stub and checking its
destination in the research RX page. Repeated RIP values are expected at
this fixed observation point. This is sampled tracing, not a full instruction log.

Run `ctest --test-dir build -C Release -R m19_platform --output-on-failure`
for negative checks and two boots on the separate test SSD. The M19 test
requires all 46 trees, the three OSU1 pins and a withheld Xbox decision.
The independent `xbox-boot build/recovery.ntfs` command returns 10 for
verified staging without an authorized Xbox handoff. A supplied
`--public-key` is for header comparison only. No local issuer or provider
authorizes Xbox execution.

## Milestone 20 — authenticated second-stage research boot

Build the Release xsx target in build/ and open run-m20.cmd. The shared
m19/monitor.py --chain UI selects m20-stream and records build/m20/execution.log.
Only one live instance may own a disk. Use Restart or Shut down in the UI.
The 64 MiB lab SSD under build/m20 is specific to the signed build. A new
signing key or changed content can create a new disk. The test disk is separate.

Stage one discovers a third GPT entry, reads nine sectors into NX staging
memory and calls a host verification service. The package has a 512-byte
envelope with a public key, detached signature and zero padding, then a
4096-byte fixed-address research program including a signed version, entry
and length. The independent Ed25519 trust anchor is compiled into the host.
The host verifies a private copy, maps it RX at 0x100000 and provides eight
new stacks. The first stage performs the guest branch. WHP observes the
first OUT at 0x100000 on each VP and samples returns into stage two. The
second stage runs the graphical status loop using the existing lab handoff,
timer, IPI and display services. This is a purpose-built test OS payload.

The lab storage device adds controller registers, identify namespace,
create CQ/SQ and interrupt completions on vector 66. It uses a synthetic
PCI descriptor and Report transport with fixed DMA windows. It is not a
general PCI/NVMe controller. The research system can boot without recovery.ntfs.
When attached, the guest reads NTFS metadata and the host recovery service
audits the XVDs. Decision 10 means no Xbox publisher trust or authorized
executable handoff. Recovery bytes are never mapped as guest code.

Run ctest --test-dir build -C Release -R m20_chain --output-on-failure.
The suite injects corruption and a substituted key into the sector transfer
without modifying the SSD, verifies no mapping is installed, boots with
recovery detached, then performs two persistent boots. With the local
recovery fixture present it requires 46 matching trees and three pinned hashes.

## Milestone 21 — signed services and compatibility monitor

Build the Release xsx target, then open run-m21.cmd. The launchers follow
XSX_STAGE in build/CMakeCache.txt. The default starts a 4 GiB guest. Select
4, 8 or 16 GiB and choose Restart to change the profile. build/m21 holds the
image-specific GPT SSD, execution.log and the most recent completed
readiness.json. An offline boot does not refresh the recovery report.

A fourth GPT entry holds the independently signed 4 KiB system services
program. The second stage parks the APs, reads the package through the lab
storage queue, and asks the host to authenticate a private copy. Only after
the Ed25519 and signed manifest checks pass does the host map an RX page
at 0x130000 and separate stacks. WHP observes all eight entries and samples
one return per frame. The signed guest draws to a 320 × 144 grid expanded to
1280 × 720. Select Hardware for device and signer information, Processors
for rotating register samples, Recovery for file digests, or Trace for events.

The WHP profile uses 16 MiB of low backing plus a demand-paged bank starting
at 4 GiB, in 2 MiB chunks. The guest tests each GiB window and the last word
and allocates separate processor scratch pages. These are sampled checks,
not an exhaustive RAM test. The lab PCI bus exposes a bridge, a storage
controller and a framebuffer. It supports config reads, a single MSI-X
storage route, an IRQ8 clock test through the I/O APIC, and guest reads
of CPUID, APIC base, TSC and host-provided time. This is a direct WHP
research boot with limited device models, not a general UEFI/PCIe machine.

Run ctest --test-dir build -C Release --output-on-failure for regressions.
m21_chain exercises corrupt and wrong-key inputs, recovery detached and
persistent restarts. m21_recovery_decision checks xbox-boot with and without
an invalid comparison key. Recovery staging success and publisher trust are
separate outcomes. A staged XVD is not a PE executable. No provider supplies
an authorized Xbox image. Exit 10 means execution remains withheld.

## Milestone 22 — Native WHP Windows PE

Run `run-m22.cmd` from this checkout after preparation. Close the dashboard to stop the VM. The view-only monitor shows the guest framebuffer, CPU position, port, disk reads and HPET interrupt count. The guest runs for up to one hour. One graphical instance is supported. No keyboard or mouse forwarding is implemented.

### Preparation

Tested on Windows x64 with Windows Hypervisor Platform enabled, Visual Studio C++, CMake, Python with Tk and Pillow, 7-Zip and WSL Ubuntu 26.04 with current apt indexes. From the repository root in PowerShell run

```powershell
.\firmware\prepare-winpe.ps1
wsl -d Ubuntu -- sh m22/prepare.sh
cmake -S . -B build -DXSX_STAGE=OFF
cmake --build build --config Release --target xsx_uefi xsx
ctest --test-dir build -C Release -R m22_desktop
.\run-m22.cmd
```

Preparation downloads Ubuntu packages into temporary storage and copies the firmware and table bundle to build/m22. A stopped QEMU PC model supplies static ACPI, SMBIOS and E820 data through qtest. The running VM uses the project's own WHP partition, VP loop, device handlers and read-only VirtIO disk. OVMF runs from a private RAM copy. The PC profile supports one vCPU, 1536 MiB, a limited IOAPIC and HPET legacy comparator, PCI configuration and a linear graphics framebuffer. Use trusted lab media only. Windows PE boots from build/pe/sata.img. The desktop smoke test checks framebuffer colors and geometry alongside kernel activity, disk reads and interrupts. Confirm the prompt visually.

The dashboard separately runs `xsx.exe xbox-boot build/recovery.ntfs` and records its output in build/m22/recovery.log. The recovery disk stays outside the WinPE VM. Missing recovery media affects this probe only. See build/m22/native.log for firmware serial output and WHP telemetry. A matched XVD hash tree does not authorize execution.

## Milestone 23 — Interactive Windows PE on eight WHP processors

Launch `run-m23.cmd` after preparation. Click the guest to type. The mouse uses relative PS/2 motion and two buttons. Once the command prompt appears, the drive check button types read-only commands to display the processor count, the two volume labels and the count of XVD files on D. The letters assume the original media layout. Run `wpeutil shutdown` inside the guest before closing the window to flush Windows filesystem caches. Closing the monitor directly cuts VM power.

Use the Milestone 22 prerequisites, including the Windows PE preparation script. Supply the 8 GiB raw NTFS recovery volume at `build/recovery.ntfs`. The updated preparation script builds firmware tables for both processor counts. From the repository root run

```powershell
wsl -d Ubuntu -- sh m22/prepare.sh
cmake -S . -B build -DXSX_STAGE=OFF
cmake --build build --config Release --target xsx xsx23
ctest --test-dir build -C Release -R m23_
.\run-m23.cmd
```

The backend implements a limited two-port AHCI controller with MSI. The first launch creates an 8 GiB FAT32 SSD at `build/m23/internal.img`. Subsequent launches reuse it. The desktop test uses a separate test SSD. The recovery port presents a synthetic MBR, opens the original NTFS image read-only and keeps guest changes in a bounded 64 MiB RAM overlay. These changes disappear when the guest exits.

Eight WHP workers share 1536 MiB of RAM and serialize device accesses. Kernel entry records which processors have executed at high virtual addresses. The framebuffer is 1280 × 800. The independent xbox-boot probe runs alongside the VM and writes build/m23/recovery.log. Its publisher trust decision is separate from the guest's ability to read files. Only use trusted lab images.

## Milestone 24 — Xbox recovery handoff diagnostics

Build the Release xsx target and run `run-m24.cmd` with build/recovery.ntfs present. The dashboard runs the synthetic RSA-PSS test, checks the lab public keys against the comparison-key importer, and invokes the existing WHP xbox-boot recovery path. The report and raw logs are under build/m24. Use `python m24/readiness.py --headless` for console output. Exit 10 means recovery staging completed and the publisher trust anchor is unavailable. Exit 1 means the probe encountered an error or unexpected evidence.

The current XboxProvider has no authorized execution branch. Staging releases the guest buffers before evaluating the result. This diagnostic does not authenticate retail images or transfer control to an Xbox executable.

## Milestone 25 — Signed research execution provider

Build the xsx target, then launch run-m25.cmd. The provider prechecks the kernel policy and both signed, build-pinned stage packages from the exclusively held research SSD. The M21 runtime checks executable bytes again at load time. Hardware shows measurements and Trace shows per-processor entries. The M21 guest banner identifies the reused service payload. The recovery decision is independent of research authorization. See build/m25/execution.log and readiness.json.

Run `python m25/header.py` to inspect the first page of system.xvd from build/recovery.ntfs via 7-Zip, or pass a standalone XVD path. This partial v3 layout exposes no signing-key ID or issuer. Signature presence alone cannot identify the publisher.

## Milestone 26 — Live authentication diagnostics

Build the Release xsx target and run `run-m26.cmd`. The Authentication tab reports signed research stages and a separate read-only XVD probe. The guest retains the M21 services banner. Ed25519 verification uses the build-pinned research releases. The synthetic RSA-4096 PSS control validates the verifier without authenticating any recovery image.

Optionally pass a CNG RSA-4096 public blob to `run-m26.cmd` as its first argument. Only the separate three-package comparison uses this key. A comparison match grants no publisher trust. The live research inventory remains independent. See build/m26/authentication.json, comparison.log, readiness.json and execution.log. The isolation test expects the M21 Ed25519 key to fail the RSA importer.
