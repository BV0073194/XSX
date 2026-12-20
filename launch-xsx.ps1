param([switch]$CheckOnly, [switch]$Dashboard)
$ErrorActionPreference = 'Stop'
Set-Location -LiteralPath $PSScriptRoot
$env:PYTHONDONTWRITEBYTECODE = '1'

try {
    if (!(Test-Path -LiteralPath 'build\CMakeCache.txt' -PathType Leaf)) {
        cmake -S . -B build
        if ($LASTEXITCODE) { throw "CMake configuration failed ($LASTEXITCODE)" }
    }
    Write-Host 'Building XSX-VM from the current project...'
    cmake --build build --config Release --target xsx
    if ($LASTEXITCODE) { throw "XSX-VM build failed ($LASTEXITCODE)" }

    if ($Dashboard) {
        Write-Host 'Starting the original Linux research-guest dashboard...'
        & (Join-Path $PSScriptRoot 'build\Release\xsx.exe') dashboard
        if ($LASTEXITCODE) { throw "Dashboard exited with code $LASTEXITCODE" }
        exit 0
    }

    Write-Host 'Running the WHP research guest and checking recovery media...'
    $session = @(python -B m28/monitor.py --once)
    if ($LASTEXITCODE -or $session.Count -ne 1) { throw "Session capture failed ($LASTEXITCODE)" }
    $events = Join-Path $session[0] 'events.jsonl'
    if (!(Test-Path -LiteralPath $events -PathType Leaf)) { throw "Missing session log at $events" }
    Write-Output "Evidence $events"
    if (!$CheckOnly) {
        python -B m28/monitor.py $events
        if ($LASTEXITCODE) { throw "M28 viewer failed ($LASTEXITCODE)" }
    }
} catch {
    Write-Host $_ -ForegroundColor Red
    if (!$CheckOnly) { Read-Host 'Press Enter to close' | Out-Null }
    exit 1
}
