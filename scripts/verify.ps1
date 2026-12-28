[CmdletBinding()]
param(
    [switch]$SkipBuild,
    [double]$Seconds = 2.0,
    [switch]$SkipPolicies,
    [switch]$SkipProcessGroups
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$exe = Join-Path $root 'build\winperf.exe'
$reportPath = Join-Path $root 'build\verify-report.json'

if (-not $SkipBuild) {
    & (Join-Path $root 'build.ps1')
    if ($LASTEXITCODE -ne 0) { throw "build.ps1 failed with exit code $LASTEXITCODE" }
}
if (-not (Test-Path -LiteralPath $exe)) {
    throw "Executable not found: $exe. Run build.ps1 first."
}

$outputPath = Join-Path $root 'build\verify-output.txt'
& $exe demo all --seconds $Seconds --json $reportPath 2>&1 | Tee-Object -FilePath $outputPath
$demoExit = $LASTEXITCODE
if ($demoExit -ne 0) {
    throw "demo all failed with exit code $demoExit (see $outputPath)"
}

$report = Get-Content -LiteralPath $reportPath -Raw -Encoding UTF8 | ConvertFrom-Json
$byId = @{}
foreach ($result in $report.results) { $byId[$result.id] = $result }

$script:failures = 0
function Assert-True([bool]$Condition, [string]$Message) {
    if ($Condition) {
        Write-Host "  PASS  $Message" -ForegroundColor Green
    } else {
        Write-Host "  FAIL  $Message" -ForegroundColor Red
        $script:failures++
    }
}

function Result([string]$Id) {
    if (-not $byId.ContainsKey($Id)) { throw "Missing demo result: $Id" }
    $r = $byId[$Id]
    if (-not $r.ok) { throw "Demo $Id reported failure: $($r.note)" }
    return $r
}

Write-Host "`nVerifying demo metrics..."

# 1. Hard affinity: a high-load process bound to one CPU cannot consume more than ~1 core.
$affinity = Result 'affinity'
$beforeCores = [double]$affinity.metrics.beforeCores
$afterCores = [double]$affinity.metrics.afterCores
Assert-True ($afterCores -le 1.35) "affinity: after cores $([math]::Round($afterCores,2)) <= 1.35"
Assert-True ($afterCores -le $beforeCores * 0.70) "affinity: after cores $([math]::Round($afterCores,2)) <= 70% of baseline $([math]::Round($beforeCores,2))"

# 2. CPU Sets: the API must read back one set, and the soft preference must limit the busy worker.
$cpusets = Result 'cpusets'
$csBefore = [double]$cpusets.metrics.beforeCores
$csAfter = [double]$cpusets.metrics.afterCores
Assert-True ([int]$cpusets.metrics.readbackCount -eq 1) 'cpusets: default CPU Set read back as one ID'
Assert-True ($csAfter -le 1.50 -and $csAfter -le $csBefore * 0.75) "cpusets: after cores $([math]::Round($csAfter,2)) limited vs baseline $([math]::Round($csBefore,2))"

# 3. Job CPU hard cap: actual usage must stay close to the configured share.
$job = Result 'job'
$jobBefore = [double]$job.metrics.beforeCores
$jobAfter = [double]$job.metrics.afterCores
$jobCapCores = [double]$job.metrics.capCores
$jobLimit = $jobCapCores * 1.35 + 0.25
Assert-True ($jobAfter -le $jobLimit) "job: after cores $([math]::Round($jobAfter,2)) <= cap tolerance $([math]::Round($jobLimit,2)) (cap $([math]::Round($jobCapCores,2)))"
Assert-True ($jobAfter -le $jobBefore * 0.65) "job: hard cap reduced usage vs baseline $([math]::Round($jobBefore,2))"

# 4. CPU Limiter (dynamic affinity duty cycle): average cores should track the target.
$limiter = Result 'limiter'
$limTarget = [double]$limiter.metrics.targetCores
$limAfter = [double]$limiter.metrics.afterCores
$limTolerance = [math]::Max(0.30, $limTarget * 0.15)
Assert-True ([math]::Abs($limAfter - $limTarget) -le $limTolerance) "limiter: after cores $([math]::Round($limAfter,2)) within $([math]::Round($limTolerance,2)) of target $([math]::Round($limTarget,2))"

# 5. Priority: lowering a competing CPU hog must improve the latency-sensitive probe.
$priority = Result 'priority'
$avgBefore = [double]$priority.metrics.avgBeforeMs
$avgAfter = [double]$priority.metrics.avgAfterMs
$iterBefore = [double]$priority.metrics.iterationsBefore
$iterAfter = [double]$priority.metrics.iterationsAfter
Assert-True ($avgAfter -le $avgBefore * 0.80) "priority: avg latency $([math]::Round($avgAfter,2)) ms <= 80% of $([math]::Round($avgBefore,2)) ms"
Assert-True ($iterAfter -ge $iterBefore * 1.15) "priority: completed batches increased from $iterBefore to $iterAfter"

# 6. Working-set trim: immediate drop, but pages are needed again and must be faulted back in.
$memory = Result 'memory'
$memBefore = [double]$memory.metrics.beforeMb
$memAfter = [double]$memory.metrics.afterTrimMb
$memRefaults = [double]$memory.metrics.refaultPageFaults
$memTouch = [double]$memory.metrics.afterTouchMb
Assert-True ($memAfter -le $memBefore * 0.50) "memory: working set trimmed from $([math]::Round($memBefore,1)) MB to $([math]::Round($memAfter,1)) MB"
Assert-True ($memRefaults -gt 1000) "memory: touching pages again caused $($memRefaults.ToString('N0')) page faults"
Assert-True ($memTouch -gt $memAfter + 32) "memory: working set rebounded to $([math]::Round($memTouch,1)) MB after re-touch"

# 7. Power throttling: the API must accept and read back the execution-speed hint. The CPU drop is not guaranteed.
$power = Result 'power'
Assert-True ([int]$power.metrics.executionSpeedOn -eq 1) 'power: ProcessPowerThrottling read back execution-speed=on'
Write-Host "  INFO  power: measured CPU change $([math]::Round([double]$power.changePercent,1))% (a hint, not a quota)"

if ($script:failures -gt 0) {
    throw "$($script:failures) verification assertion(s) failed"
}
Write-Host "`nAll verification checks passed. Report: $reportPath" -ForegroundColor Green

if (-not $SkipPolicies) {
    & (Join-Path $root 'scripts\verify-policies.ps1')
    if ($LASTEXITCODE -ne 0) { throw "Policy verification failed with exit code $LASTEXITCODE" }
}

if (-not $SkipProcessGroups) {
    & (Join-Path $root 'scripts\verify-process-groups.ps1')
    if ($LASTEXITCODE -ne 0) { throw "Process-group verification failed with exit code $LASTEXITCODE" }
}
