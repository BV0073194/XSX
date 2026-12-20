# --- M28 schema & viewer checks ---
New-Item -ItemType Directory -Force scratch\m28 | Out-Null
$synthLog = "scratch\m28\synthetic.jsonl"

python -c "import ast, pathlib; ast.parse(pathlib.Path('m28/monitor.py').read_text(encoding='utf-8'))"
if ($LASTEXITCODE -ne 0) { throw "M28 FAIL: m28/monitor.py syntax error" }
Write-Output "PASS M28 monitor.py syntax"

$now = (Get-Date).ToUniversalTime().ToString("yyyy-MM-ddTHH:mm:ssZ")
$lines = @(
    @{ seq = 1; time = $now; kind = "media.integrity"; subject = "synthetic.xvd"; status = "MediaVerified"; reason = ""; evidence = @{ fixture = $true } } | ConvertTo-Json -Compress
    @{ seq = 2; time = $now; kind = "media.signature"; subject = "synthetic.xvd"; status = "SignatureUnchecked"; reason = "no_publisher_key"; evidence = @{ fixture = $true } } | ConvertTo-Json -Compress
    @{ seq = 3; time = $now; kind = "media.cik"; subject = "synthetic.xvd"; status = "CikUnavailable"; reason = "no_odk"; evidence = @{ fixture = $true } } | ConvertTo-Json -Compress
)
Set-Content -Encoding UTF8 -Path $synthLog -Value $lines

$validate = @'
import json, pathlib, sys
req = {"seq", "time", "kind", "subject", "status", "reason", "evidence"}
seen = 0
for idx, raw in enumerate(pathlib.Path("scratch/m28/synthetic.jsonl").read_text(encoding="utf-8-sig").splitlines(), 1):
    if not raw.strip():
        continue
    ev = json.loads(raw)
    missing = req - set(ev.keys())
    assert not missing, f"line {idx}: missing {missing}"
    assert ev["seq"] == idx, f"line {idx}: non-contiguous seq {ev['seq']}"
    assert isinstance(ev["evidence"], dict), f"line {idx}: evidence not object"
    seen += 1
assert seen > 0, "empty synthetic.jsonl"
print(f"PASS M28 schema ({seen} events)")
'@
$validate | python -
if ($LASTEXITCODE -ne 0) { throw "M28 FAIL: schema validation failed" }
