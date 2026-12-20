Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

# Resolve repository paths
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$vendorCollat = Join-Path $root 'vendor\collateral-damage'
$vendorSolstice = Join-Path $root 'vendor\solstice'
$checkPs1 = Join-Path $root 'tools\check.ps1'
$logsDir = Join-Path $root 'logs'

# Expected Git pins
$expectedCollat = 'aaedf1cf5fbb4ce441e7790ecd1f5b0104b0a92d'
$expectedSolstice = 'c9ead89f190d976c2594e5976d2b1c727de1621a'

function Get-GitHead {
    param([string]$Path)

    if (-not (Test-Path -LiteralPath $Path)) {
        throw "Directory not found: $Path"
    }

    $result = git -C $Path rev-parse HEAD
    if ($LASTEXITCODE -ne 0) {
        throw "Git verification failed: $Path"
    }

    return ($result | Out-String).Trim()
}

# Verify Git pins
$shaCollat = Get-GitHead -Path $vendorCollat
$shaSolstice = Get-GitHead -Path $vendorSolstice
$collatMatch = $shaCollat -eq $expectedCollat
$solsticeMatch = $shaSolstice -eq $expectedSolstice

Write-Host "Collateral SHA: $shaCollat"
Write-Host "Collateral pin matches: $collatMatch"
Write-Host "Solstice SHA: $shaSolstice"
Write-Host "Solstice pin matches: $solsticeMatch"

# Inspect working tree
$dirty = @(git -C $root status --short)
if ($LASTEXITCODE -ne 0) {
    throw 'Unable to inspect Git working tree.'
}
$workingTreeClean = $dirty.Count -eq 0
if (-not $workingTreeClean) {
    Write-Warning 'Working tree contains changes:'
    $dirty | ForEach-Object { Write-Host $_ }
}

# Inspect check.ps1 without executing it
if (-not (Test-Path -LiteralPath $checkPs1)) {
    throw "Missing file: $checkPs1"
}
$rawCheck = Get-Content -LiteralPath $checkPs1 -Raw
$pattern = 'req\s*=\s*\{\s*seq\s*,\s*time\s*,\s*kind\s*,\s*subject\s*,\s*status\s*,\s*reason\s*,\s*evidence\s*\}'
$requiresPatch = $rawCheck -match $pattern
if ($requiresPatch) {
    Write-Warning 'Unquoted Python set members detected.'
    Write-Host 'Inspect the req assignment in tools\check.ps1.'
} else {
    Write-Host 'Known unquoted set pattern not detected.'
}

# Validate PowerShell syntax
$tokens = $null
$parseErrors = $null
$null = [System.Management.Automation.Language.Parser]::ParseFile(
    $checkPs1,
    [ref]$tokens,
    [ref]$parseErrors
)
$syntaxValid = $parseErrors.Count -eq 0
foreach ($err in $parseErrors) {
    Write-Warning (
        'Line {0}, Column {1}: {2}' -f
        $err.Extent.StartLineNumber,
        $err.Extent.StartColumnNumber,
        $err.Message
    )
}

# Check file availability
$runExeRoot = Test-Path -LiteralPath (Join-Path $root 'run.exe')
$runExeOut = Test-Path -LiteralPath (Join-Path $root 'out\run.exe')

# Generate diagnostic report
New-Item -ItemType Directory -Path $logsDir -Force | Out-Null
$writeupPath = Join-Path $logsDir 'blocker_writeup.md'
$lines = @(
    '# Tier 1 Diagnostic Snapshot',
    '',
    ('- Timestamp: ' + (Get-Date -Format o)),
    ('- Repository: ' + $root),
    ('- Working tree clean: ' + $workingTreeClean),
    ('- Collateral SHA: ' + $shaCollat),
    ('- Collateral pin matches: ' + $collatMatch),
    ('- Solstice SHA: ' + $shaSolstice),
    ('- Solstice pin matches: ' + $solsticeMatch),
    ('- check.ps1 syntax valid: ' + $syntaxValid),
    ('- Unquoted Python set detected: ' + $requiresPatch),
    ('- run.exe present in root: ' + $runExeRoot),
    ('- run.exe present in out: ' + $runExeOut),
    '- Execution tests: Not performed',
    '',
    '## Findings'
)

if (-not $collatMatch) {
    $lines += '- Collateral Git pin mismatch.'
}
if (-not $solsticeMatch) {
    $lines += '- Solstice Git pin mismatch.'
}
if (-not $workingTreeClean) {
    $lines += '- Working tree contains changes.'
    $lines += $dirty
}
if ($requiresPatch) {
    $lines += '- Python set contains unquoted identifiers.'
}
if (-not $syntaxValid) {
    foreach ($err in $parseErrors) {
        $lines += ('- Parser error: ' + $err.Message)
    }
}
if (-not ($runExeRoot -or $runExeOut)) {
    $lines += '- run.exe not found.'
}

Set-Content -LiteralPath $writeupPath -Value $lines -Encoding UTF8

Write-Host ''
Write-Host "Report written: $writeupPath"
Write-Host ''
Get-Content -LiteralPath $writeupPath

if (
    (-not $collatMatch) -or
    (-not $solsticeMatch) -or
    (-not $syntaxValid) -or
    $requiresPatch
) {
    exit 1
}
exit 0