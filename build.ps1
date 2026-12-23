[CmdletBinding()]
param(
    [ValidateSet('ARM64', 'x64', 'x86')]
    [string]$Architecture,
    [string]$OutputDirectory
)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$srcDir = Join-Path $root 'src'
$buildDir = if ($OutputDirectory) { [System.IO.Path]::GetFullPath($OutputDirectory) } else { Join-Path $root 'build' }
$exePath = Join-Path $buildDir 'winperf.exe'

if (-not $Architecture) {
    $Architecture = if ($env:PROCESSOR_ARCHITECTURE -eq 'ARM64') { 'ARM64' } else { 'x64' }
}
$hostArchRaw = if ($env:PROCESSOR_ARCHITEW6432) { $env:PROCESSOR_ARCHITEW6432 } else { $env:PROCESSOR_ARCHITECTURE }
$hostArch = if ($hostArchRaw -eq 'ARM64') { 'ARM64' } else { 'x64' }
$vcvarsArg = switch ("$hostArch-$Architecture") {
    'ARM64-ARM64' { 'arm64' }
    'ARM64-x64' { 'arm64_x64' }
    'ARM64-x86' { 'arm64_x86' }
    'x64-x64' { 'x64' }
    'x64-ARM64' { 'amd64_arm64' }
    'x64-x86' { 'x64_x86' }
    default { $Architecture.ToLowerInvariant() }
}

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path -LiteralPath $vswhere)) {
    throw '未找到 vswhere.exe。请安装 Visual Studio Build Tools（含“使用 C++ 的桌面开发”工作负载）。'
}
$installationPath = & $vswhere -latest -products * -property installationPath 2>$null
if (-not $installationPath) {
    throw '未找到 Visual Studio / Build Tools 安装。请安装 MSVC C++ 生成工具。'
}
$installationPath = @($installationPath)[0].Trim()
$vcvarsall = Join-Path $installationPath 'VC\Auxiliary\Build\vcvarsall.bat'
if (-not (Test-Path -LiteralPath $vcvarsall)) {
    throw "未找到 vcvarsall.bat: $vcvarsall"
}

$sources = Get-ChildItem -Path (Join-Path $srcDir '*.cpp') | Sort-Object Name | ForEach-Object {
    '"{0}"' -f $_.FullName
}
if (-not $sources) {
    throw 'src 目录中没有 .cpp 源文件。'
}

$batLines = @(
    '@echo off',
    'setlocal',
    "call `"$vcvarsall`" $vcvarsArg >nul",
    'if errorlevel 1 exit /b 1',
    "if not exist `"$buildDir`" mkdir `"$buildDir`"",
    "cl /nologo /std:c++17 /EHsc /O2 /MT /DNDEBUG /W4 /utf-8 /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00 /Fo`"$($buildDir + '\\')`" /Fe`"$exePath`" $($sources -join ' ') /link psapi.lib advapi32.lib",
    'exit /b %errorlevel%'
)

$batPath = Join-Path $env:TEMP "winperf-build-$PID.bat"
try {
    Set-Content -LiteralPath $batPath -Value $batLines -Encoding Ascii
    & cmd.exe /d /c "`"$batPath`""
    $buildExit = $LASTEXITCODE
} finally {
    Remove-Item -LiteralPath $batPath -Force -ErrorAction SilentlyContinue
}

if ($buildExit -ne 0) {
    exit $buildExit
}
if (-not (Test-Path -LiteralPath $exePath)) {
    throw "编译完成但未找到输出文件: $exePath"
}
Write-Host "Built: $exePath ($Architecture, Release, static CRT)"
