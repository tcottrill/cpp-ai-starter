# Downloads the SingleStepTests ARM7TDMI v1 test files (MIT, about 880 MB)
# into tests\data\v1. They are not committed; see ..\README.md.
# Usage: powershell -ExecutionPolicy Bypass -File fetch_sst.ps1
$ErrorActionPreference = 'Stop'
$repo = 'https://github.com/SingleStepTests/ARM7TDMI'
$base = 'https://raw.githubusercontent.com/SingleStepTests/ARM7TDMI/main/v1'
$dest = Join-Path $PSScriptRoot 'data\v1'
New-Item -ItemType Directory -Force $dest | Out-Null

$api = 'https://api.github.com/repos/SingleStepTests/ARM7TDMI/contents/v1'
$files = (Invoke-RestMethod -Uri $api -Headers @{ 'User-Agent' = 'arm7tdmi-tests' }) |
    Where-Object { $_.name -like '*.json.bin' }
foreach ($f in $files) {
    $out = Join-Path $dest $f.name
    if ((Test-Path $out) -and ((Get-Item $out).Length -eq $f.size)) { continue }
    Write-Host "fetching $($f.name)"
    # Large files are stored with Git LFS; download_url follows it.
    Invoke-WebRequest -Uri $f.download_url -OutFile $out -UseBasicParsing
}
Write-Host "done: $($files.Count) files in $dest (source: $repo)"
