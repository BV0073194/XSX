param([switch]$Quick)
$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot)
function Assert-Check($Condition, $Name) {
    if (!$Condition) { throw "FAIL $Name" }
    Write-Output "PASS $Name"
}
function Invoke-Checked([string]$Program,[string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE) { throw "FAIL $Program ($LASTEXITCODE)" }
}
Assert-Check ((Get-ChildItem keys -File).Count -eq 1 -and (Get-Item keys/research-ed25519.pub).Length -eq 32) "one public encoding"

Invoke-Checked cmake @('--build','build','--config','Release','--target','xsx')
$filter = if ($Quick) { 'signature_pss|m27_handoff' } else { '.*' }
# m21_chain, m25_provider and m27_handoff exclusively open the same test SSD.
if (!$Quick) {
    Invoke-Checked ctest @('--test-dir','build','-C','Release','--output-on-failure','--no-tests=error','-R','^m21_chain$')
}
Invoke-Checked ctest @('--test-dir','build','-C','Release','--output-on-failure','--no-tests=error','-j','2','-E','^m21_chain$','-R',$filter)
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
print("BLOCKED dev ODK, bad-wrap, updater CIK and XTS checks unavailable")
'@ | python -B - $report
if ($LASTEXITCODE) { throw "FAIL event contract" }
