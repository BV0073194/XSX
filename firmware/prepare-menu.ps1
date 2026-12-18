param([switch]$Inspector)
$ErrorActionPreference='Stop'
Set-Location (Join-Path $PSScriptRoot '..')
$lab=if ($Inspector) {"build/m14"} else {"build/m13"}
New-Item -ItemType Directory -Force $lab | Out-Null
Copy-Item build/pe/winpe.wim "$lab/boot.wim"
wsl.exe -d Ubuntu --exec /usr/bin/env LD_LIBRARY_PATH=build/ntfs-tools/local/usr/lib/x86_64-linux-gnu build/ntfs-tools/local/usr/bin/wimlib-imagex update "$lab/boot.wim" 1 --command='add firmware/startnet.cmd /Windows/System32/startnet.cmd'
if ($LASTEXITCODE) {throw 'Could not prepare the private PE image'}
if($Inspector){
 wsl.exe -d Ubuntu --exec /usr/bin/env LD_LIBRARY_PATH=build/ntfs-tools/local/usr/lib/x86_64-linux-gnu build/ntfs-tools/local/usr/bin/wimlib-imagex update "$lab/boot.wim" 1 --command='add build/Release/inspector.exe /Windows/System32/XSXScan.exe'
 if($LASTEXITCODE){throw 'Could not install inspector in WinPE image'}
}
