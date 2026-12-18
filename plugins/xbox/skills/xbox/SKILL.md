---
name: xbox
description: Build and test the XSX-VM Series X research profile, inspect authorized ISO descriptors, and distinguish host diagnostics from verified console functionality.
---

# Xbox

## Run the local profile

Use the XSX source directory. Inspect the command output and exit status. Keep the DirectStorage DLLs beside the executable.

```powershell
cmake -S . -B build -A x64 -DXSX_STAGE=ON
cmake --build build --config Release --target publish
ctest --test-dir build -C Release --output-on-failure
.\build\Release\xsx.exe --xbox
```

For an explicitly supplied local image run `.\build\Release\xsx.exe --xbox --iso "$iso"`. This reads volume descriptors. Only a built-in test program runs. Report the WHP, GPU and media results separately. Never infer OS boot, package entitlement or game execution from these checks.

## Debugging

XSX-VM consumes UART exits internally. It has no KD serial pipe. The documented [debugger MCP server](https://github.com/tonyredondo/debugger-mcp-server) analyzes dumps. Inspect installed tools before use. Supply an authorized local dump to its matching analyzer only if available. Never describe dump analysis as a live connection.

For a separate, stopped Hyper-V Windows lab VM already configured for serial kernel debugging, reserve a private COM1 endpoint with the owner's authorization. Record existing COM settings first. In an authorized Hyper-V administrator session use the following commands with the approved VM name.

```powershell
Get-VMComPort -VMName $vm -Number 1
Set-VMComPort -VMName $vm -Number 1 -Path '\\.\pipe\xsx-lab-kd'
Start-VM -Name $vm
windbg -k "com:pipe,port=\\.\pipe\xsx-lab-kd,resets=0,reconnect"
```

Restore the previous COM settings after shutdown. This workflow requires WinDbg and a guest with KD configured.

## Read-only library snapshot

The WHP test profile exposes no host folder. For a separate authorized Hyper-V guest, stage only ordinary mod files or redistributable assets in a dedicated local directory without links. Exclude credentials, protected game packages and private saves. Use Windows ADK Oscdimg with a new output path outside the staging tree. Attach the resulting read-only DVD and record which drive was added.

```powershell
oscdimg -m -o -u2 "$stage" "$snapshot"
if ($LASTEXITCODE -ne 0) { throw "Snapshot failed" }
$dvd = Add-VMDvdDrive -VMName $vm -Path $snapshot -Passthru
```

After the guest ejects the media, run `Remove-VMDvdDrive -VMDvdDrive $dvd`. Use the authorized platform installer for Game Pass content. A folder copy cannot grant licenses.

## Local identity

Compare the printed lab ID over two launches. Keep xsx.exe.lab-id with that instance. It is a local random correlation token. Never submit it as a console identity, spoof the Xbox app, or report successful attestation without a verified authorized boot and service response.

## Offline update diagnostics

For an authorized local OSU1 archive, run `.\build\Release\xsx.exe --xbox --osu "$archive"`. Exit 3 means the archive directory was incomplete or unsupported. Run `.\build\Release\xsx.exe --xbox --osu-test "$archive"` for the bounded WHP read-only VirtIO transport test. Report metadata recognition, payload verification and OS boot separately. Never format a drive or invoke firmware updates as part of these checks.

For an existing build/recovery.ntfs volume run `.\build\Release\xsx.exe --xbox --recovery-test build/recovery.ntfs`. Check the CLI exit code. Never treat a passing geometry and VirtIO test as evidence of Xbox OS execution. Keep local recovery files out of source packages.
Run `.\build\Release\xsx.exe --xbox --startup build/recovery.ntfs` for the independent guest loader. Exit 0 proves only that the three staged files matched their reference digests. Report the stopping point explicitly.

