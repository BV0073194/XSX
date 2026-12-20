param(
    [switch]$CheckOnly,
    [switch]$Dashboard,
    [switch]$Monitor,
    [switch]$Workstation,
    [ValidateSet('dashboard', 'm11', 'm12', 'ssd', 'ubuntu', 'windows')]
    [string]$Profile,
    [ValidateSet('start', 'home', 'monitor')]
    [string]$View,
    [switch]$PowerOn
)
$ErrorActionPreference = 'Stop'
Set-Location -LiteralPath $PSScriptRoot
$env:PYTHONDONTWRITEBYTECODE = '1'

try {
    if (@($CheckOnly, $Dashboard, $Monitor, $Workstation).Where({ $_.IsPresent }).Count -gt 1) {
        throw 'Choose one launch mode.'
    }
    if (($CheckOnly -or $Monitor -or $Dashboard) -and ($Profile -or $View -or $PowerOn)) {
        throw 'Use -Profile, -View or -PowerOn with Workstation only.'
    }
    if ($View -and ($Profile -or $PowerOn)) {
        throw 'Choose a Workstation view or a guest profile.'
    }
    if (!(Test-Path -LiteralPath 'build\CMakeCache.txt' -PathType Leaf)) {
        cmake -S . -B build
        if ($LASTEXITCODE) { throw "CMake configuration failed ($LASTEXITCODE)" }
    }
    Write-Host 'Building XSX-VM from the current project...'
    $targets = @('xsx')
    $openWorkstation = !$CheckOnly -and !$Monitor
    if ($openWorkstation) { $targets += @('signed_boot', 'platform_boot', 'ssd_boot') }
    cmake --build build --config Release --target @targets
    if ($LASTEXITCODE) { throw "XSX-VM build failed ($LASTEXITCODE)" }

    if ($openWorkstation) {
        if ($Dashboard -or $Profile -or $PowerOn) {
            if (!$Profile) { $Profile = 'dashboard' }
            $options = @('--profile', $Profile.ToLowerInvariant())
            if ($Dashboard -or $PowerOn) { $options += '--power-on' }
        } else {
            if (!$View) { $View = 'start' }
            $options = @('--view', $View.ToLowerInvariant())
        }
        python -B -m tools.workstation @options
        if ($LASTEXITCODE) { throw "Workstation exited with code $LASTEXITCODE" }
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
    if (!$CheckOnly -and !$Monitor) { Read-Host 'Press Enter to close' | Out-Null }
    exit 1
}
