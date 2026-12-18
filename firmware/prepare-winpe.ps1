$ErrorActionPreference = 'Stop'
$dir = Join-Path $PSScriptRoot '..\build\pe'
New-Item -ItemType Directory -Force -Path $dir | Out-Null
$cab = Join-Path $dir 'pe.cab'
$source = 'https://download.microsoft.com/download/a4a79e7a-f085-41c4-aebf-2538fd000790/adkwinpeaddons/Installers/a6296c5a6eec9ca02b431ed0461b952d.cab'
if (!(Test-Path -LiteralPath $cab)) {
    curl.exe -fSL --retry 2 $source -o $cab
    if ($LASTEXITCODE) { throw 'Windows PE download failed' }
}
if ((Get-FileHash $cab).Hash -ne 'AB8B67280B8183165F659FFBEB2DDF729B1A2E8666953AD808ABFC51D49B7529' -or
    (Get-AuthenticodeSignature $cab).Status -ne 'Valid') { throw 'Windows PE package verification failed' }
$file = 'filad61cf00c94775125d186add4ac43371'
& "$env:ProgramFiles\7-Zip\7z.exe" e $cab "-o$dir" -y $file
# 7-Zip may report the Authenticode trailer as extra data.
if ($LASTEXITCODE -gt 1 -or (Get-FileHash (Join-Path $dir $file)).Hash -ne 'FBCBDB1C6651AB3A69384E9D4F95F2C02321318603849453B252E21E827C8197') {
    throw 'Windows PE extraction failed'
}
Copy-Item -LiteralPath (Join-Path $dir $file) -Destination (Join-Path $dir 'winpe.wim')
python (Join-Path $PSScriptRoot 'winpe.py')
if ($LASTEXITCODE) { throw 'Disk creation failed' }
