[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$exe = Join-Path $root 'build\winperf.exe'
if (-not (Test-Path -LiteralPath $exe)) {
    throw "Executable not found: $exe. Run build.ps1 first."
}

$testRoot = Join-Path $root 'artifacts\policy-verify'
$rootFull = [System.IO.Path]::GetFullPath($root).TrimEnd('\')
$testFull = [System.IO.Path]::GetFullPath($testRoot)
if (-not $testFull.StartsWith($rootFull + '\', [System.StringComparison]::OrdinalIgnoreCase)) {
    throw "Unexpected test directory: $testFull"
}
if (Test-Path -LiteralPath $testRoot) {
    Remove-Item -LiteralPath $testRoot -Recurse -Force
}
New-Item -ItemType Directory -Force -Path $testRoot | Out-Null
$logPath = Join-Path $testRoot 'verify.log'

$script:failures = 0
$script:checks = 0
function Assert-True([bool]$Condition, [string]$Message) {
    $script:checks++
    if ($Condition) {
        Write-Host "  PASS  $Message" -ForegroundColor Green
    } else {
        Write-Host "  FAIL  $Message" -ForegroundColor Red
        $script:failures++
    }
}

function Invoke-Winperf {
    param(
        [Parameter(Mandatory = $true)][string[]]$Arguments,
        [int]$ExpectedExit = 0
    )
    $output = & $exe @Arguments 2>&1
    $code = $LASTEXITCODE
    Add-Content -LiteralPath $logPath -Value ("`n$ winperf " + ($Arguments -join ' ')) -Encoding UTF8
    Add-Content -LiteralPath $logPath -Value ($output -join "`n") -Encoding UTF8
    if ($code -ne $ExpectedExit) {
        Write-Host ("Command failed (exit $code, expected $ExpectedExit): winperf " + ($Arguments -join ' '))
        Write-Host ($output -join "`n")
        throw 'winperf policy command returned an unexpected exit code'
    }
    return $output
}

function Read-JsonFile([string]$Path) {
    return Get-Content -LiteralPath $Path -Raw -Encoding UTF8 | ConvertFrom-Json
}

function Get-SimValues([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path)) { return @() }
    $doc = Read-JsonFile $Path
    return @($doc.values)
}

function Find-SimValue($Values, [string]$Hive, [string]$Path, [string]$Name) {
    return ($Values | Where-Object { $_.hive -eq $Hive -and $_.path -eq $Path -and $_.valueName -eq $Name } | Select-Object -First 1)
}

function Get-SimDword($Entry) {
    return [System.BitConverter]::ToUInt32([System.Convert]::FromBase64String([string]$Entry.dataBase64), 0)
}

function Get-SimString($Entry) {
    return [System.Text.Encoding]::Unicode.GetString([System.Convert]::FromBase64String([string]$Entry.dataBase64)).TrimEnd([char]0)
}

Write-Host "`nVerifying category A vendor policy support (simulated registry + temp files only)..."

# 1. Catalog: Edge should expose only current, documented policies (no deprecated EfficiencyMode).
$listJson = Join-Path $testRoot 'list-edge.json'
Invoke-Winperf -Arguments @('policy', 'list', '--app', 'edge', '--json', $listJson) | Out-Null
$list = Read-JsonFile $listJson
$edgePolicies = @($list.apps | Where-Object id -eq 'edge' | ForEach-Object { $_.policies })
$edgeNames = @($edgePolicies | ForEach-Object name)
Assert-True ($edgeNames -contains 'SleepingTabsEnabled') 'catalog: Edge SleepingTabsEnabled is present'
Assert-True ($edgeNames -contains 'BatterySaverModeAvailability') 'catalog: Edge BatterySaverModeAvailability is present'
Assert-True (-not ($edgeNames -contains 'EfficiencyMode')) 'catalog: deprecated Edge EfficiencyMode is not exposed'
$profilesJson = Join-Path $testRoot 'profiles.json'
Invoke-Winperf -Arguments @('policy', 'profiles', '--json', $profilesJson) | Out-Null
$profiles = Read-JsonFile $profilesJson
Assert-True (@($profiles.profiles | Where-Object id -eq 'firefox-low-overhead').Count -eq 1) 'catalog: firefox-low-overhead profile is available'
Assert-True (@($profiles.profiles | Where-Object id -eq 'onedrive-fixed').Count -eq 1) 'catalog: onedrive-fixed profile is available'

# 2. Edge: dry-run must not write; recommended-mode apply must place values under Edge\Recommended.
$edgeDir = Join-Path $testRoot 'edge'
New-Item -ItemType Directory -Force -Path $edgeDir | Out-Null
$edgeSim = Join-Path $edgeDir 'registry-sim.json'
$edgePlan = Join-Path $edgeDir 'plan.json'
Invoke-Winperf -Arguments @('policy', 'apply', '--app', 'edge', '--scope', 'user', '--mode', 'recommended',
    '--simulate-registry', $edgeSim, '--json', $edgePlan) | Out-Null
$plan = Read-JsonFile $edgePlan
Assert-True ($plan.applied -eq $false -and $plan.dryRun -eq $true) 'edge: dry-run report says applied=false and dryRun=true'
Assert-True (-not (Test-Path -LiteralPath $edgeSim)) 'edge: dry-run created no simulated registry file'
Assert-True (@($plan.actions | Where-Object { $_.verified -eq $true }).Count -eq 0) 'edge: dry-run actions are not marked verified'
$edgeBackup = Join-Path $edgeDir 'backup'
$edgeApply = Join-Path $edgeDir 'apply.json'
Invoke-Winperf -Arguments @('policy', 'apply', '--profile', 'edge-savings', '--scope', 'user', '--mode', 'recommended',
    '--simulate-registry', $edgeSim, '--apply', '--backup-dir', $edgeBackup, '--json', $edgeApply) | Out-Null
$edgeApplied = Read-JsonFile $edgeApply
Assert-True ($edgeApplied.applied -eq $true -and @($edgeApplied.actions | Where-Object { $_.verified -eq $true }).Count -eq 2) 'edge: both actions applied and read back'
$edgeValues = Get-SimValues $edgeSim
Assert-True (@($edgeValues).Count -eq 2) 'edge: two registry values written to the simulated store'
$edgePath = 'SOFTWARE\Policies\Microsoft\Edge\Recommended'
$sleeping = Find-SimValue $edgeValues 'HKCU' $edgePath 'SleepingTabsEnabled'
$battery = Find-SimValue $edgeValues 'HKCU' $edgePath 'BatterySaverModeAvailability'
Assert-True ($sleeping -ne $null -and $sleeping.type -eq 4 -and (Get-SimDword $sleeping) -eq 1) 'edge: SleepingTabsEnabled is REG_DWORD 1 in Recommended path'
Assert-True ($battery -ne $null -and $battery.type -eq 4 -and (Get-SimDword $battery) -eq 1) 'edge: BatterySaverModeAvailability is REG_DWORD 1 in Recommended path'
$edgeShow = Join-Path $edgeDir 'show.json'
Invoke-Winperf -Arguments @('policy', 'show', '--app', 'edge', '--simulate-registry', $edgeSim, '--json', $edgeShow) | Out-Null
$show = Read-JsonFile $edgeShow
$shownEdge = @($show.apps)[0]
$shownSleeping = @($shownEdge.policies | Where-Object name -eq 'SleepingTabsEnabled')[0]
Assert-True ($shownSleeping.configured -eq $true -and @($shownSleeping.locations)[0].value -eq '1') 'edge: policy show reads back SleepingTabsEnabled=1'
$edgeRollback = Join-Path $edgeDir 'rollback.json'
Invoke-Winperf -Arguments @('policy', 'rollback', '--backup', $edgeBackup, '--apply', '--json', $edgeRollback) | Out-Null
Assert-True (@(Get-SimValues $edgeSim).Count -eq 0) 'edge: rollback removes both simulated registry values'
$edgeRollbackReport = Read-JsonFile $edgeRollback
Assert-True ($edgeRollbackReport.applied -eq $true -and @($edgeRollbackReport.entries | Where-Object { $_.action -eq 'deleted' }).Count -eq 2) 'edge: rollback report records two deletions'

# 3. Chrome (machine/HKLM), VS Code (REG_SZ), Zoom (REG_SZ Kbps) in one simulated store.
$multiDir = Join-Path $testRoot 'multi'
New-Item -ItemType Directory -Force -Path $multiDir | Out-Null
$multiSim = Join-Path $multiDir 'registry-sim.json'
$backupChrome = Join-Path $multiDir 'backup-chrome'
$backupVscode = Join-Path $multiDir 'backup-vscode'
$backupZoom = Join-Path $multiDir 'backup-zoom'
Invoke-Winperf -Arguments @('policy', 'apply', '--profile', 'chrome-low-background', '--scope', 'machine',
    '--simulate-registry', $multiSim, '--apply', '--backup-dir', $backupChrome) | Out-Null
Invoke-Winperf -Arguments @('policy', 'apply', '--profile', 'vscode-managed', '--set', 'vscode.UpdateMode=start', '--scope', 'user',
    '--simulate-registry', $multiSim, '--apply', '--backup-dir', $backupVscode) | Out-Null
Invoke-Winperf -Arguments @('policy', 'apply', '--profile', 'zoom-bandwidth', '--set', 'zoom.BandwidthLimitUp=2000', '--scope', 'user',
    '--simulate-registry', $multiSim, '--apply', '--backup-dir', $backupZoom) | Out-Null
$multiValues = Get-SimValues $multiSim
Assert-True (@($multiValues).Count -eq 7) 'multi: seven simulated values across Chrome, VS Code, and Zoom'
$chromePath = 'SOFTWARE\Policies\Google\Chrome'
$bg = Find-SimValue $multiValues 'HKLM' $chromePath 'BackgroundModeEnabled'
$hw = Find-SimValue $multiValues 'HKLM' $chromePath 'HardwareAccelerationModeEnabled'
$occlusion = Find-SimValue $multiValues 'HKLM' $chromePath 'WindowOcclusionEnabled'
Assert-True ($bg -ne $null -and (Get-SimDword $bg) -eq 0) 'chrome: BackgroundModeEnabled=0 under HKLM machine policy'
Assert-True ($hw -ne $null -and (Get-SimDword $hw) -eq 1) 'chrome: HardwareAccelerationModeEnabled=1'
Assert-True ($occlusion -ne $null -and (Get-SimDword $occlusion) -eq 1) 'chrome: WindowOcclusionEnabled=1'
$vsPath = 'Software\Policies\Microsoft\VSCode'
$updateMode = Find-SimValue $multiValues 'HKCU' $vsPath 'UpdateMode'
$telemetry = Find-SimValue $multiValues 'HKCU' $vsPath 'TelemetryLevel'
Assert-True ($updateMode -ne $null -and $updateMode.type -eq 1 -and (Get-SimString $updateMode) -eq 'start') 'vscode: --set UpdateMode=start overrides the profile; stored as REG_SZ'
Assert-True ($telemetry -ne $null -and $telemetry.type -eq 1 -and (Get-SimString $telemetry) -eq 'off') 'vscode: TelemetryLevel=off stored as REG_SZ'
$zoomPath = 'Software\Policies\Zoom\Zoom Meetings\Meetings'
$zoomUp = Find-SimValue $multiValues 'HKCU' $zoomPath 'BandwidthLimitUp'
$zoomDown = Find-SimValue $multiValues 'HKCU' $zoomPath 'BandwidthLimitDown'
Assert-True ($zoomUp -ne $null -and $zoomUp.type -eq 1 -and (Get-SimString $zoomUp) -eq '2000') 'zoom: BandwidthLimitUp=2000 stored as REG_SZ string'
Assert-True ($zoomDown -ne $null -and $zoomDown.type -eq 1 -and (Get-SimString $zoomDown) -eq '1500') 'zoom: BandwidthLimitDown=1500 stored as REG_SZ string'
Invoke-Winperf -Arguments @('policy', 'rollback', '--backup', $backupZoom, '--apply') | Out-Null
Invoke-Winperf -Arguments @('policy', 'rollback', '--backup', $backupVscode, '--apply') | Out-Null
Invoke-Winperf -Arguments @('policy', 'rollback', '--backup', $backupChrome, '--apply') | Out-Null
Assert-True (@(Get-SimValues $multiSim).Count -eq 0) 'multi: rollback restores all seven simulated values'

# Validation errors: recommended mode must fail for non-recommendable Chrome policies; OneDrive scope conflicts must fail.
Invoke-Winperf -Arguments @('policy', 'apply', '--profile', 'chrome-low-background', '--mode', 'recommended', '--simulate-registry', $multiSim) -ExpectedExit 1 | Out-Null
Invoke-Winperf -Arguments @('policy', 'apply', '--profile', 'onedrive-auto', '--scope', 'user', '--simulate-registry', $multiSim) -ExpectedExit 1 | Out-Null
Assert-True $true 'validation: Chrome recommended-mode and OneDrive user-scope conflicts are rejected'

# 4. OneDrive: fixed limits use HKCU; auto management/pre-sign-in use HKLM; stale conflicts are rejected.
$odDir = Join-Path $testRoot 'onedrive'
New-Item -ItemType Directory -Force -Path $odDir | Out-Null
$odSim = Join-Path $odDir 'registry-sim.json'
$backupOdAuto = Join-Path $odDir 'backup-auto'
Invoke-Winperf -Arguments @('policy', 'apply', '--profile', 'onedrive-auto', '--simulate-registry', $odSim, '--apply', '--backup-dir', $backupOdAuto) | Out-Null
$odValues = Get-SimValues $odSim
$odPath = 'SOFTWARE\Policies\Microsoft\OneDrive'
$odAuto = Find-SimValue $odValues 'HKLM' $odPath 'EnableAutomaticUploadBandwidthManagement'
$odPre = Find-SimValue $odValues 'HKLM' $odPath 'PreventNetworkTrafficPreUserSignIn'
Assert-True ($odAuto -ne $null -and (Get-SimDword $odAuto) -eq 1) 'onedrive: auto upload management written under HKLM'
Assert-True ($odPre -ne $null -and (Get-SimDword $odPre) -eq 1) 'onedrive: pre-sign-in traffic flag written under HKLM'
$odHashBefore = (Get-FileHash -LiteralPath $odSim -Algorithm SHA256).Hash
Invoke-Winperf -Arguments @('policy', 'apply', '--profile', 'onedrive-fixed', '--simulate-registry', $odSim, '--apply') -ExpectedExit 1 | Out-Null
Assert-True ((Get-FileHash -LiteralPath $odSim -Algorithm SHA256).Hash -eq $odHashBefore) 'onedrive: stale conflict is rejected without modifying the store'
Invoke-Winperf -Arguments @('policy', 'apply', '--profile', 'onedrive-fixed', '--set', 'onedrive.UploadBandwidthLimit=2048',
    '--set', 'onedrive.EnableAutomaticUploadBandwidthManagement=unset', '--simulate-registry', $odSim, '--apply',
    '--backup-dir', (Join-Path $odDir 'backup-fixed')) | Out-Null
$odValues = Get-SimValues $odSim
Assert-True ((Find-SimValue $odValues 'HKLM' $odPath 'EnableAutomaticUploadBandwidthManagement') -eq $null) 'onedrive: old auto policy can be removed in the same command'
$up = Find-SimValue $odValues 'HKCU' $odPath 'UploadBandwidthLimit'
$down = Find-SimValue $odValues 'HKCU' $odPath 'DownloadBandwidthLimit'
Assert-True ($up -ne $null -and (Get-SimDword $up) -eq 2048) 'onedrive: UploadBandwidthLimit override 2048 stored under HKCU'
Assert-True ($down -ne $null -and (Get-SimDword $down) -eq 1024) 'onedrive: DownloadBandwidthLimit=1024 stored under HKCU'
Invoke-Winperf -Arguments @('policy', 'apply', '--set', 'onedrive.EnableAutomaticUploadBandwidthManagement=1', '--set',
    'onedrive.UploadBandwidthLimit=1024', '--simulate-registry', (Join-Path $odDir 'conflict-sim.json')) -ExpectedExit 1 | Out-Null
Assert-True $true 'onedrive: conflicting profile/set combination is rejected before writing'

# 5. Firefox: merge existing policies.json, preserve unknown keys, then byte-exact rollback.
$ffDir = Join-Path $testRoot 'firefox'
$ffInstall = Join-Path $ffDir 'MozillaFirefox'
$ffDistribution = Join-Path $ffInstall 'distribution'
New-Item -ItemType Directory -Force -Path $ffDistribution | Out-Null
$ffFile = Join-Path $ffDistribution 'policies.json'
$ffOriginal = '{"policies":{"Homepage":{"URL":"https://example.invalid"},"NetworkPrediction":true},"comment":"keep me"}'
Set-Content -LiteralPath $ffFile -Value $ffOriginal -Encoding UTF8 -NoNewline
$ffHashBefore = (Get-FileHash -LiteralPath $ffFile -Algorithm SHA256).Hash
$ffSim = Join-Path $ffDir 'registry-sim.json'
$ffPlan = Join-Path $ffDir 'plan.json'
Invoke-Winperf -Arguments @('policy', 'apply', '--profile', 'firefox-low-overhead', '--firefox-dir', $ffInstall,
    '--simulate-registry', $ffSim, '--json', $ffPlan) | Out-Null
Assert-True ((Get-FileHash -LiteralPath $ffFile -Algorithm SHA256).Hash -eq $ffHashBefore) 'firefox: dry-run leaves policies.json byte-identical'
$ffBackup = Join-Path $ffDir 'backup'
Invoke-Winperf -Arguments @('policy', 'apply', '--profile', 'firefox-low-overhead', '--firefox-dir', $ffInstall,
    '--simulate-registry', $ffSim, '--apply', '--backup-dir', $ffBackup) | Out-Null
$ffPolicies = (Read-JsonFile $ffFile).policies
Assert-True ($ffPolicies.HardwareAcceleration -eq $true) 'firefox: HardwareAcceleration preserved as true'
Assert-True ($ffPolicies.DisableLaunchOnLogin -eq $true) 'firefox: DisableLaunchOnLogin set to true'
Assert-True ($ffPolicies.DisableTelemetry -eq $true) 'firefox: DisableTelemetry set to true'
Assert-True ($ffPolicies.DisableRemoteImprovements -eq $true) 'firefox: DisableRemoteImprovements set to true'
Assert-True ($ffPolicies.NetworkPrediction -eq $false) 'firefox: NetworkPrediction overridden to false'
$ffDocument = Read-JsonFile $ffFile
Assert-True ($ffDocument.policies.Homepage.URL -eq 'https://example.invalid' -and $ffDocument.comment -eq 'keep me') 'firefox: unrelated policies and top-level keys are preserved'
$ffShow = Join-Path $ffDir 'show.json'
Invoke-Winperf -Arguments @('policy', 'show', '--app', 'firefox', '--firefox-dir', $ffInstall, '--json', $ffShow) | Out-Null
$ffShowDoc = Read-JsonFile $ffShow
$ffShowPolicies = @((@($ffShowDoc.apps)[0]).policies)
$shownNet = @($ffShowPolicies | Where-Object name -eq 'NetworkPrediction')[0]
Assert-True ($shownNet.configured -eq $true -and $shownNet.value -eq 'false') 'firefox: policy show reads NetworkPrediction=false from file'
Invoke-Winperf -Arguments @('policy', 'rollback', '--backup', $ffBackup, '--apply') | Out-Null
Assert-True ((Get-FileHash -LiteralPath $ffFile -Algorithm SHA256).Hash -eq $ffHashBefore) 'firefox: rollback restores the original file byte-for-byte'

$ffFresh = Join-Path $ffDir 'FreshFirefox'
New-Item -ItemType Directory -Force -Path $ffFresh | Out-Null
$ffFreshFile = Join-Path $ffFresh 'distribution\policies.json'
$ffFreshBackup = Join-Path $ffDir 'backup-fresh'
Invoke-Winperf -Arguments @('policy', 'apply', '--profile', 'firefox-low-overhead', '--firefox-dir', $ffFresh,
    '--simulate-registry', $ffSim, '--apply', '--backup-dir', $ffFreshBackup) | Out-Null
Assert-True (Test-Path -LiteralPath $ffFreshFile) 'firefox: policies.json is created for a fresh directory'
Invoke-Winperf -Arguments @('policy', 'rollback', '--backup', $ffFreshBackup, '--apply') | Out-Null
Assert-True (-not (Test-Path -LiteralPath $ffFreshFile)) 'firefox: rollback removes a file that did not previously exist'

# 6. Built-in safe demo: all six apps through apply -> show -> rollback, then verify cleanup.
$demoRoot = Join-Path $testRoot 'policy-demo'
Invoke-Winperf -Arguments @('policy', 'demo', '--workdir', $demoRoot) | Out-Null
$demoRun = Get-ChildItem -LiteralPath $demoRoot -Directory | Select-Object -First 1
Assert-True ($null -ne $demoRun) 'policy demo: a run directory was created'
$demoSim = Join-Path $demoRun.FullName 'simulated-registry.json'
Assert-True (@(Get-SimValues $demoSim).Count -eq 0) 'policy demo: all simulated registry values were rolled back'
$demoFirefox = Read-JsonFile (Join-Path $demoRun.FullName 'FirefoxDemo\distribution\policies.json')
Assert-True ($demoFirefox.demo -eq 'preserve me' -and $demoFirefox.policies.Homepage.URL -eq 'https://example.invalid') 'policy demo: Firefox policies.json was restored after apply/show/rollback'

if ($script:failures -gt 0) {
    throw "$($script:failures) policy verification assertion(s) failed; see $logPath"
}
Write-Host "`nAll policy verification checks passed ($($script:checks) checks). Log: $logPath" -ForegroundColor Green
