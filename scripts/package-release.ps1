[CmdletBinding()]
param(
    [string]$Version = '1.0.0',
    [switch]$SkipBuild
)

$ErrorActionPreference = 'Stop'
if ($Version -notmatch '^[0-9A-Za-z][0-9A-Za-z._-]*$') {
    throw "Invalid version string: $Version"
}

$root = Split-Path -Parent $PSScriptRoot
$artifactRoot = Join-Path $root 'artifacts'
$buildRoot = Join-Path $artifactRoot 'build'
$stageRoot = Join-Path $artifactRoot 'stage'
$releaseRoot = Join-Path $artifactRoot 'release'
$rootFull = [System.IO.Path]::GetFullPath($root).TrimEnd('\')
$artifactFull = [System.IO.Path]::GetFullPath($artifactRoot)
if (-not $artifactFull.StartsWith($rootFull + '\', [System.StringComparison]::OrdinalIgnoreCase)) {
    throw "Unexpected artifact directory: $artifactFull"
}

if (Test-Path -LiteralPath $artifactRoot) {
    Remove-Item -LiteralPath $artifactRoot -Recurse -Force
}
New-Item -ItemType Directory -Force -Path $buildRoot, $stageRoot, $releaseRoot | Out-Null

$architectures = @('x64', 'x86', 'ARM64')
$produced = @()
foreach ($arch in $architectures) {
    $label = $arch.ToLowerInvariant()
    $archBuild = Join-Path $buildRoot $label
    if (-not $SkipBuild) {
        & (Join-Path $root 'build.ps1') -Architecture $arch -OutputDirectory $archBuild
        if ($LASTEXITCODE -ne 0) { throw "build.ps1 failed for $arch with exit code $LASTEXITCODE" }
    }

    $builtExe = Join-Path $archBuild 'winperf.exe'
    if (-not (Test-Path -LiteralPath $builtExe)) {
        throw "Built executable missing: $builtExe"
    }

    $baseName = "winperf-v$Version-windows-$label"
    $exeAsset = Join-Path $releaseRoot "$baseName.exe"
    Copy-Item -LiteralPath $builtExe -Destination $exeAsset -Force

    $stageDir = Join-Path $stageRoot $label
    New-Item -ItemType Directory -Force -Path $stageDir | Out-Null
    Copy-Item -LiteralPath $builtExe -Destination (Join-Path $stageDir 'winperf.exe') -Force
    Copy-Item -LiteralPath (Join-Path $root 'README.md') -Destination (Join-Path $stageDir 'README.md') -Force
    Copy-Item -LiteralPath (Join-Path $root 'LICENSE') -Destination (Join-Path $stageDir 'LICENSE') -Force
    Copy-Item -LiteralPath (Join-Path $root 'docs') -Destination (Join-Path $stageDir 'docs') -Recurse -Force

    $zipAsset = Join-Path $releaseRoot "$baseName.zip"
    Compress-Archive -Path (Join-Path $stageDir '*') -DestinationPath $zipAsset -CompressionLevel Optimal
    $produced += $exeAsset, $zipAsset
    Write-Host "Packaged $arch -> $([System.IO.Path]::GetFileName($zipAsset))"
}

$sums = Get-ChildItem -LiteralPath $releaseRoot -File | Where-Object { $_.Name -ne 'SHA256SUMS.txt' } |
    Sort-Object Name | ForEach-Object {
        $hash = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
        "$hash  $($_.Name)"
    }
$sumsPath = Join-Path $releaseRoot 'SHA256SUMS.txt'
Set-Content -LiteralPath $sumsPath -Value $sums -Encoding Ascii

Write-Host ''
Write-Host "Release assets in $releaseRoot"
Get-ChildItem -LiteralPath $releaseRoot -File | Sort-Object Name | ForEach-Object {
    Write-Host ('  {0,-48} {1,10:N0} bytes' -f $_.Name, $_.Length)
}
