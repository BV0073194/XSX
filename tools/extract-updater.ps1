[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$Image,
    [string]$Odk,
    [string]$Output,
    [switch]$DryRun
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem

$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if (-not $Output) {
    $Output = Join-Path $root 'out\updater.xvd'
}
$Output = [System.IO.Path]::GetFullPath($Output)

if ($Odk) {
    $odkPath = (Resolve-Path -LiteralPath $Odk).Path
    $odkItem = Get-Item -LiteralPath $odkPath
    if ($odkItem.PSIsContainer -or $odkItem.Length -ne 32) {
        throw "ODK must be a 32-byte file (metadata validation only)."
    }
    Write-Host "ODK metadata accepted: $odkPath (32 bytes); decryption provider unavailable"
}

$source = (Resolve-Path -LiteralPath $Image).Path
$sourceItem = Get-Item -LiteralPath $source
$fileSource = $null
$zip = $null
$entry = $null
try {
    if ($sourceItem.PSIsContainer) {
        $candidates = @(
            (Join-Path (Join-Path $source '$SystemUpdate') 'updater.xvd'),
            (Join-Path $source 'updater.xvd')
        )
        foreach ($candidate in $candidates) {
            if (Test-Path -LiteralPath $candidate -PathType Leaf) {
                $fileSource = $candidate
                break
            }
        }
        if (-not $fileSource) {
            throw "Image directory has no `$SystemUpdate\updater.xvd or updater.xvd: $source"
        }
        Write-Host "source: $fileSource"
        $length = (Get-Item -LiteralPath $fileSource).Length
    } elseif ($sourceItem.Name -ieq 'updater.xvd') {
        $fileSource = $source
        Write-Host "source: $fileSource"
        $length = $sourceItem.Length
    } else {
        $zip = [System.IO.Compression.ZipFile]::OpenRead($source)
        $entries = @($zip.Entries | Where-Object { $_.Name -ieq 'updater.xvd' })
        if ($entries.Count -eq 0) {
            throw "No updater.xvd entry in archive: $source"
        }
        if ($entries.Count -gt 1) {
            throw "Ambiguous archive: multiple updater.xvd entries in $source"
        }
        $entry = $entries[0]
        Write-Host "source: $($entry.FullName) in $source"
        $length = $entry.Length
    }

    if ($DryRun) {
        Write-Host "dry-run: would extract $length bytes to $Output"
        return
    }

    $destDir = Split-Path -Parent $Output
    if (-not (Test-Path -LiteralPath $destDir)) {
        New-Item -ItemType Directory -Path $destDir -Force | Out-Null
    }
    if (Test-Path -LiteralPath $Output -PathType Container) {
        throw "Output path is a directory: $Output"
    }
    $temp = Join-Path $destDir (".updater.{0}.tmp" -f [guid]::NewGuid().ToString('N'))
    try {
        if ($fileSource) {
            [System.IO.File]::Copy($fileSource, $temp, $true)
        } else {
            $inputStream = $entry.Open()
            try {
                $outputStream = [System.IO.File]::Create($temp)
                try {
                    $inputStream.CopyTo($outputStream)
                } finally {
                    $outputStream.Dispose()
                }
            } finally {
                $inputStream.Dispose()
            }
        }
        $hash = (Get-FileHash -LiteralPath $temp -Algorithm SHA256).Hash.ToLowerInvariant()
        $size = (Get-Item -LiteralPath $temp).Length
        if (Test-Path -LiteralPath $Output -PathType Leaf) {
            $existing = Get-Item -LiteralPath $Output
            $existingHash = (Get-FileHash -LiteralPath $Output -Algorithm SHA256).Hash.ToLowerInvariant()
            if ($existing.Length -eq $size -and $existingHash -eq $hash) {
                Remove-Item -LiteralPath $temp -Force
                Write-Host "unchanged: $Output"
                Write-Host "bytes: $size"
                Write-Host "sha256: $hash"
                return
            }
        }
        Move-Item -LiteralPath $temp -Destination $Output -Force
        Write-Host "extracted: $Output"
        Write-Host "bytes: $size"
        Write-Host "sha256: $hash"
    } finally {
        if (Test-Path -LiteralPath $temp) {
            Remove-Item -LiteralPath $temp -Force -ErrorAction SilentlyContinue
        }
    }
} finally {
    if ($zip) {
        $zip.Dispose()
    }
}
