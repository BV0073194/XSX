param([switch]$Quick)
$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot)
function Resolve-BuildTool([string]$Key, [string]$Fallback) {
    $cache = Join-Path (Get-Location) 'build\CMakeCache.txt'
    if (Test-Path -LiteralPath $cache) {
        foreach ($line in Get-Content -LiteralPath $cache) {
            if ($line.StartsWith($Key + '=')) {
                $candidate = $line.Substring($Key.Length + 1).Trim()
                if ($candidate -and (Test-Path -LiteralPath $candidate)) { return $candidate }
            }
        }
    }
    return $Fallback
}
$cmake = Resolve-BuildTool 'CMAKE_COMMAND:INTERNAL' 'cmake'
$ctest = Resolve-BuildTool 'CMAKE_CTEST_COMMAND:INTERNAL' 'ctest'
function Assert-Check($Condition, $Name) {
    if (!$Condition) { throw "FAIL $Name" }
    Write-Output "PASS $Name"
}
function Invoke-Checked([string]$Program,[string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE) { throw "FAIL $Program ($LASTEXITCODE)" }
}
$researchKeys = @(Get-ChildItem keys -Filter '*.pub' -File)
Assert-Check ($researchKeys.Count -eq 1 -and $researchKeys[0].Name -eq 'research-ed25519.pub' -and
    $researchKeys[0].Length -eq 32) "one pinned research public encoding"

Invoke-Checked python @('-B','-m','unittest','-v','m28.test_monitor')
Invoke-Checked wsl.exe @('-d','Ubuntu','--','python3','-B','-m','unittest','-v','m28.test_signature_audit')
Invoke-Checked python @('-B','-m','unittest','-v','m28.test_signature_viewer')
Invoke-Checked python @('-B','-m','unittest','-v','m28.test_platform_report')
Invoke-Checked python @('-B','-m','unittest','-v','m28.test_boot_inventory')
Invoke-Checked python @('-B','-m','unittest','-v','m28.test_vbi')
Invoke-Checked python @('-B','-m','unittest','-v','m28.test_system_vbi')
Invoke-Checked python @('-B','-m','unittest','-v','tools.test_check_home')
Invoke-Checked python @('-B','-m','unittest','-v','tools.test_workstation')
Invoke-Checked python @('-B','-m','unittest','-v','tools.test_gamepad')
Invoke-Checked python @('-B','-m','unittest','-v','tools.test_vm_guest','tools.test_desktop_guest','tools.test_recovery_panel','tools.test_workspace_tabs','tools.test_vm_library','tools.test_machine_manager','tools.test_research_iso','tools.test_sx')
Invoke-Checked $cmake @('--build','build','--config','Release','--target','xsx')
Invoke-Checked '.\build\Release\boot_services_test.exe' @()
Invoke-Checked $cmake @('--build','build','--config','Release','--target','signed_boot','platform_boot','ssd_boot')
Invoke-Checked wsl.exe @('-d','Ubuntu','--','python3','-B','tools/check-uefi-wsl.py')
if (!$Quick) {
    Invoke-Checked wsl.exe @('-d','Ubuntu','--','python3','-B','tools/research_iso.py','--dry-run')
    Invoke-Checked wsl.exe @('-d','Ubuntu','--','python3','-B','tools/research_iso.py')
}
$filter = if ($Quick) { 'signature_pss|m27_handoff' } else { '.*' }
# m21_chain, m25_provider and m27_handoff exclusively open the same test SSD.
if (!$Quick) {
    $plan = & $ctest --test-dir build -C Release --show-only=json-v1
    if ($LASTEXITCODE) { throw 'FAIL Release test discovery' }
    $names = @((($plan -join "`n") | ConvertFrom-Json).tests.name)
    $required = @('m21_chain','m22_desktop','m23_test_disk','m23_desktop','m25_provider','m27_handoff','dashboard','signed_probe')
    $missing = @($required | Where-Object { $_ -notin $names })
    if ($missing.Count) { throw "FAIL missing Release tests $missing" }
    Assert-Check ($names.Count -ge 43) "Release test inventory ($($names.Count) tests)"
    Invoke-Checked $ctest @('--test-dir','build','-C','Release','--output-on-failure','--no-tests=error','-R','^m21_chain$')
}
Invoke-Checked $ctest @('--test-dir','build','-C','Release','--output-on-failure','--no-tests=error','-j','2','-E','^m21_chain$','-R',$filter)
$report = & python -B m27/monitor.py --once
Assert-Check ($LASTEXITCODE -eq 0) "fresh WHP session"
Write-Output "Evidence $report"
@'
import json, sys
from pathlib import Path
from collections import Counter
from m25.header import describe
from m27.monitor import Journal
from io import StringIO

events = [json.loads(line) for line in (Path(sys.argv[1])/"events.jsonl").read_text().splitlines()]
assert Counter(e["kind"] for e in events) == {
 "stage.state":6, "entry.taken":3, "chain.state":1, "platform.state":2,
 "media.integrity":46, "media.signature":46, "media.cik":46, "session.end":1}
assert [e["seq"] for e in events] == list(range(1,len(events)+1))
assert len({(e["subject"],e["kind"],e["status"]) for e in events})==len(events)
assert events[-1]["status"]=="PlatformUnavailable"
assert [e["subject"] for e in events if e["kind"]=="entry.taken"]==["stage1","stage2","stage3"]
for e in events:
    if e["kind"]=="entry.taken":
        assert e["evidence"]["vps"]==list(range(8))
    if e["kind"]=="chain.state": assert e["status"]=="Committed"
    if e["kind"]=="platform.state": assert e["status"] in ("PUBLISHER_UNTRUSTED","PLATFORM_UNAVAILABLE")
items={e["subject"] for e in events if e["kind"]=="media.integrity"}
assert len(items)==46 and {"updater.xvd","system.xvd"} <= items
for name in items:
    rows=[e for e in events if e["subject"]==name]
    assert [e["status"] for e in rows]==["MediaVerified","SignatureUnchecked","CikUnavailable"]
    assert rows[1]["evidence"]["severity"]=="warning" and rows[2]["reason"]=="no_odk"
print("PASS transitions, 8 VPs, 46/46 ciphertext trees, nonfatal unchecked signatures and no_odk")
for buf in [b"",bytes(4095),bytes(4096)]:
    try: describe(buf)
    except ValueError: continue
    raise AssertionError("Invalid header accepted")
for line in ["M27 stage1 SignatureInvalid 0","M27 stage1 EntryTaken 11000","COMMITTED"]:
    log=Journal(StringIO(),lambda e:None)
    try: log.accept(line)
    except ValueError:
        assert not log.entered
        continue
    raise AssertionError("Invalid handoff accepted")
print("PASS truncated header, invalid chain and premature entry rejected")
'@ | python -B - $report
if ($LASTEXITCODE) { throw "FAIL event contract" }
# Isolated input validation and plain-volume controls.
@'
from pathlib import Path
import struct
d=Path('scratch/m28')
d.mkdir(parents=True,exist_ok=True)
(d/'short.fixture').write_bytes(bytes(31))
(d/'control.fixture').write_bytes(bytes(32))
# A plain synthetic NTFS subset, independent of protected media.
b=bytearray(16384)
def put(off, fmt, *values): struct.pack_into('<'+fmt,b,off,*values)
b[3:11]=b'NTFS    '
put(11,'HB',512,8)
put(48,'Q',1)
b[64]=246
b[510:512]=b'\x55\xaa'
for i in (0,5,8):
    pos=4096+i*1024
    put(pos,'4sHH',b'FILE',48,3)
    put(pos+20,'HHI',56,3 if i==5 else 1,192)
    for j in (48,510,1022): put(pos+j,'H',0x2222)
    p=pos+56
    if i==8:
        name='control.txt'.encode('utf-16-le')
        put(p,'II',0x30,112)
        put(p+16,'IH',66+len(name),24)
        put(p+24,'Q',5)
        put(p+88,'BB',len(name)//2,1)
        b[p+90:p+90+len(name)]=name
        p+=112
    put(p,'I',0xffffffff)
(d/'plain.ntfs').write_bytes(b)
'@ | python -B -
if ($LASTEXITCODE) { throw 'FAIL plain fixture generation' }
@'
#include "m28/odk.hpp"
#include "m28/ntfs.hpp"
#include <iostream>
int main() {
    using namespace m28;
    if (inspectInput({})!=Reason::NoOdk ||
        inspectInput("scratch/m28/missing-sample")!=Reason::MissingFile ||
        inspectInput("scratch/m28/short.fixture")!=Reason::InvalidLength ||
        inspectInput("scratch/m28/control.fixture")!=Reason::ProviderUnavailable) return 1;
    PlainVolume fixture("scratch/m28/plain.ntfs");
    const auto files=fixture.list();
    const std::array<std::u16string,1> parts={u"control.txt"};
    if(files.size()!=1 || files.front().name!=parts.front() || fixture.resolve(parts)!=8) return 2;
    std::array<unsigned char,4> prefix{};
    fixture.readExtent(1,prefix);
    if(std::memcmp(prefix.data(),"FILE",4)!=0) return 3;
    try {fixture.readExtent(UINT64_MAX,prefix);return 4;} catch(const std::runtime_error&) {}
    std::cout<<"PASS synthetic NTFS subset root control.txt and extent bounds\n";
    PlainVolume outer("build/recovery.ntfs");
    auto root=outer.list();
    for(auto &item:root)
        if (item.directory && item.name==u"$SystemUpdate") {
            unsigned found=0;
            for(const auto& file:outer.list(item.id)) if(file.name.ends_with(u".xvd")) ++found;
            std::cout<<"PASS outer NTFS inventory "<<found<<" XVDs\n";
            return found==46 ? 0:5;
        }
    return 6;
}
'@ | Set-Content -Encoding UTF8 scratch/m28/plain.cpp
$vswhere="${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs=& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'FAIL MSVC tools missing' }
$env:M28_VS=$vs
@'
@echo off
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
call "%M28_VS%\Common7\Tools\VsDevCmd.bat" -host_arch=x64 -arch=x64 -no_logo || exit /b 1
cl /nologo /std:c++latest /EHsc /I. scratch\m28\plain.cpp /Foscratch\m28\plain.obj /Fescratch\m28\plain.exe
'@ | Set-Content -Encoding UTF8 scratch/m28/build.cmd
& .\scratch\m28\build.cmd
if ($LASTEXITCODE) { throw 'FAIL MSVC build' }
& .\scratch\m28\plain.exe
if ($LASTEXITCODE) { throw 'FAIL metadata or NTFS controls' }
# Independent library round trips. These controls accept no external file or key.
@'
from cryptography.hazmat.primitives.keywrap import aes_key_wrap, aes_key_unwrap, InvalidUnwrap
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
import os, hashlib
a,b=os.urandom(32),os.urandom(32)
wrapped=aes_key_wrap(a,b)
assert aes_key_unwrap(a,wrapped)==b
try:
    aes_key_unwrap(os.urandom(32),wrapped)
except InvalidUnwrap:
    pass
else:
    raise AssertionError("wrong synthetic key accepted")
# Independent randomized test of the library on a single in-memory buffer.
data=os.urandom(4096)
cipher=Cipher(algorithms.AES(os.urandom(32)),modes.XTS(os.urandom(16)))
enc=cipher.encryptor()
stored=enc.update(data)+enc.finalize()
dec=cipher.decryptor()
result=dec.update(stored)+dec.finalize()
assert result==data
assert hashlib.sha256(result).digest()==hashlib.sha256(data).digest()
assert hashlib.sha256(stored).digest()!=hashlib.sha256(data).digest()
print("PASS isolated AES key-wrap rejection and AES-XTS library round trip")
'@ | wsl.exe -d Ubuntu -- python3 -B -
if ($LASTEXITCODE) { throw 'FAIL synthetic library controls' }
$m28=& python -B m28/monitor.py --once
Assert-Check ($LASTEXITCODE -eq 0) 'fresh M28 native WHP inventory'
Write-Output "Evidence $m28"
@'
from collections import Counter
from datetime import datetime, timezone
from pathlib import Path
import sys,json
from m28.monitor import validate, synthetic_rows, input_reason, VALID
from m28.platform_report import read_frame
from tools.check_home import check_session
d=Path("scratch/m28")
def read(path):
    return [json.loads(line) for line in path.read_text().splitlines()]
assert input_reason(None)=="no_odk"
assert input_reason(d/"missing-sample")=="missing_file"
assert input_reason(d/"short.fixture")=="invalid_length"
assert input_reason(d/"control.fixture")=="provider_unavailable"
names=["ODK length rejection","Synthetic NTFS subset root and extent bounds","Library key wrap and wrong key rejection","Library XTS round trip and digest"]
with (d/"synthetic.tmp").open("w") as f:
    for i,name in enumerate(names,1):
        row=dict(seq=i,time=datetime.now(timezone.utc).isoformat(),kind="control.test",
                 subject=name,status="Passed",reason="",evidence={"source":"synthetic"})
        validate(row,True)
        f.write(json.dumps(row)+"\n")
(d/"synthetic.tmp").replace(d/"synthetic.jsonl")
controls=synthetic_rows()
assert len(controls)==len(names)
schema=Path("m28/schema.md").read_text()
for k,values in VALID.items():
    assert "| "+k+" |" in schema and all(v in schema for v in values)
folder=Path(sys.argv[1])
events=read(folder/"events.jsonl")
assert events==read(folder/"native/events.jsonl")
report=json.loads((folder/"platform.json").read_text(encoding="utf-8"))
assert report["research"]=={"committed":True,"entered_vps":{"stage1":8,"stage2":8,"stage3":8}}
assert report["xbox"]["platform"]=={"status":"PLATFORM_UNAVAILABLE","reason":"services_absent"}
assert report["xbox"]["publisher"]=={"status":"PUBLISHER_UNTRUSTED","reason":"trust_anchor_absent"}
assert report["media"]=={"verified":46,"signature_unchecked":46,"cik_unavailable":46}
assert read_frame(folder/"events.jsonl") is not None
display=report["display"]
assert display["frames"]==display["last_round"] and display["changes"]>0
print("PASS research guest display", display["frames"], "frames,", display["changes"], "changes")
seen=set()
for i,e in enumerate(events,1):
    validate(e)
    key=(e["subject"],e["kind"],e["status"])
    assert e["seq"]==i and key not in seen
    seen.add(key)
    assert e["kind"] not in {"media.decrypt","media.mount","media.pe"}
for e in [dict(events[0],kind="unknown"),controls[0],dict(events[0],extra=True)]:
    try: validate(e)
    except ValueError: continue
    raise AssertionError("bad schema or synthetic data accepted")
subjects={e["subject"] for e in events if e["kind"]=="media.integrity"}
assert len(subjects)==46 and {"system.xvd","updater.xvd"}<=subjects
for name in sorted(subjects):
    rows=[e for e in events if e["subject"]==name]
    assert [(r["status"],r["reason"]) for r in rows]==[
        ("MediaVerified",""),("SignatureUnchecked","no_publisher_key"),("CikUnavailable","no_odk")]
    if name in ("system.xvd","updater.xvd"):
        print(name,"MediaVerified | SignatureUnchecked | CikUnavailable(no_odk)")
assert events[-1]["kind"]=="session.end" and events[-1]["evidence"]["verified"]==46
check_session(events)
print("PASS research entry addresses, all VP IDs, Xbox decisions and complete per-package transitions")
print("PASS M28 schema, distinct sources, 46/46 real trees, no unevidenced successes")
print("BLOCKED Xbox ODK/CIK, package decryption, inner NTFS and PSP key lookup")
'@ | python -B - $m28
if ($LASTEXITCODE) { throw 'FAIL M28 evidence' }
& (Join-Path $PSScriptRoot 'check-m28-snippet.ps1')
