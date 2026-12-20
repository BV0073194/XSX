[CmdletBinding()]
param([Parameter(Mandatory=$true)][string]$Image,[string]$Odk)
$ErrorActionPreference='Stop'
$cli=@('-B',(Join-Path $PSScriptRoot '../m28/monitor.py'),'--image',$Image)
if ($Odk) { $cli+=@('--odk',$Odk) }
& python @cli
exit $LASTEXITCODE
