# --- M28 schema & viewer checks ---
$root = Split-Path -Parent $PSScriptRoot
python -I -B -c "import ast, pathlib, sys; ast.parse(pathlib.Path(sys.argv[1]).read_text(encoding='utf-8'))" (Join-Path $root 'm28/monitor.py')
if ($LASTEXITCODE -ne 0) { throw "M28 FAIL: m28/monitor.py syntax error" }
Write-Output "PASS M28 monitor.py syntax"

$now = (Get-Date).ToUniversalTime().ToString("yyyy-MM-ddTHH:mm:ssZ")
$lines = @(
    @{ seq = 1; time = $now; kind = "media.integrity"; subject = "synthetic.xvd"; status = "MediaVerified"; reason = ""; evidence = @{ fixture = $true } } | ConvertTo-Json -Compress
    @{ seq = 2; time = $now; kind = "media.signature"; subject = "synthetic.xvd"; status = "SignatureUnchecked"; reason = "no_publisher_key"; evidence = @{ fixture = $true } } | ConvertTo-Json -Compress
    @{ seq = 3; time = $now; kind = "media.cik"; subject = "synthetic.xvd"; status = "CikUnavailable"; reason = "no_odk"; evidence = @{ fixture = $true } } | ConvertTo-Json -Compress
)

# The published synthetic.jsonl is reserved for control.test records.
$fixture = [System.IO.Path]::GetTempFileName()
try {
    Set-Content -Encoding UTF8 -LiteralPath $fixture -Value $lines -ErrorAction Stop
    $validate = @'
import sys
from pathlib import Path
sys.path.insert(0, sys.argv[2])
from m28.monitor import read_records

events = read_records(Path(sys.argv[1]))
if len(events) != 3:
    raise ValueError(f"Expected 3 media events, got {len(events)}")
print(f"PASS M28 schema ({len(events)} events)")
'@
    $validate | python -I -B - $fixture $root
    if ($LASTEXITCODE -ne 0) { throw "M28 FAIL: schema validation failed" }
}
finally {
    Remove-Item -LiteralPath $fixture -ErrorAction Stop
}
