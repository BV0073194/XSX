[CmdletBinding()]
param(
    [switch]$DryRun
)
$ErrorActionPreference = 'Stop'

$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$project = Join-Path $root 'vendor\collateral-damage\collat_payload\collat_payload.vcxproj'
$solutionDir = (Join-Path $root 'vendor\collateral-damage') + '\'
$outDir = (Join-Path $root 'out\collat') + '\'
$intDir = (Join-Path $root 'build\collat-obj') + '\'
$built = Join-Path $outDir 'collat_payload.exe'
$target = Join-Path $root 'out\run.exe'

if (-not (Test-Path -LiteralPath $project -PathType Leaf)) {
    throw "Missing vendored exploit project: $project"
}

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path -LiteralPath $vswhere -PathType Leaf)) {
    throw "vswhere not found: $vswhere"
}
$msbuild = & $vswhere -latest -products * -requires Microsoft.Component.MSBuild `
    -find 'MSBuild\**\Bin\MSBuild.exe' | Select-Object -First 1
if (-not $msbuild) {
    throw "MSBuild not found; install Visual Studio Build Tools"
}

Write-Host "project: $project"
Write-Host "msbuild: $msbuild"
Write-Host "output:  $target"

if ($DryRun) {
    Write-Host "dry-run: no build or copy"
    exit 0
}

& $msbuild $project /nologo /v:minimal `
    /p:Configuration=Release /p:Platform=x64 `
    "/p:SolutionDir=$solutionDir" "/p:OutDir=$outDir" "/p:IntDir=$intDir"
if ($LASTEXITCODE -ne 0) {
    throw "MSBuild failed with exit code $LASTEXITCODE"
}
if (-not (Test-Path -LiteralPath $built -PathType Leaf)) {
    throw "Build produced no $built"
}

Copy-Item -LiteralPath $built -Destination $target -Force
$hash = (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash.ToLowerInvariant()
$length = (Get-Item -LiteralPath $target).Length
Write-Host "run.exe: $target bytes=$length sha256=$hash"
