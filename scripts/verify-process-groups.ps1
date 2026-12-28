[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$builtExe = Join-Path $root 'build\winperf.exe'
if (-not (Test-Path -LiteralPath $builtExe)) {
    throw "Executable not found: $builtExe. Run build.ps1 first."
}

# Launchers and test workers run from the temp directory, never from the repo,
# so the tests exercise the same process visibility as a normally installed tool.
$runDir = Join-Path ([System.IO.Path]::GetTempPath()) ('winperf-process-verify-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force -Path $runDir | Out-Null
$runner = Join-Path $runDir 'winperf.exe'
Copy-Item -LiteralPath $builtExe -Destination $runner -Force
$logPath = Join-Path $root 'build\verify-process-groups.log'
Set-Content -LiteralPath $logPath -Value 'winperf process-group verification log' -Encoding UTF8

$script:failures = 0
$script:checks = 0
$script:processes = New-Object System.Collections.ArrayList
$script:extraPids = New-Object System.Collections.ArrayList
$nl = [Environment]::NewLine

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
    $raw = @(& $runner @Arguments 2>&1)
    $code = $LASTEXITCODE
    $lines = @($raw | ForEach-Object { [string]$_ })
    Add-Content -LiteralPath $logPath -Value ($nl + '$ winperf ' + ($Arguments -join ' ')) -Encoding UTF8
    Add-Content -LiteralPath $logPath -Value ($lines -join $nl) -Encoding UTF8
    if ($code -ne $ExpectedExit) {
        Write-Host ("Command failed (exit $code, expected $ExpectedExit): winperf " + ($Arguments -join ' '))
        Write-Host ($lines -join $nl)
        throw 'winperf process-group command returned an unexpected exit code'
    }
    return [pscustomobject]@{
        Output = $lines
        ExitCode = $code
        Text = ($lines -join $nl)
    }
}

function Start-TestWorker([string]$Path, [int]$Seconds) {
    $process = Start-Process -FilePath $Path -ArgumentList @('worker', 'cpu', '--threads', '1', '--seconds', [string]$Seconds) -PassThru -WindowStyle Hidden
    if ($null -eq $process) { throw "Failed to start worker: $Path" }
    [void]$script:processes.Add($process)
    return $process
}

function Get-ProcessState([int]$ProcessId) {
    $result = Invoke-Winperf -Arguments @('inspect', '--pid', [string]$ProcessId)
    $text = $result.Text
    $priority = [regex]::Match($text, '(?m)^优先级类: (.+)\r?$').Groups[1].Value.Trim()
    $affinity = [regex]::Match($text, '进程掩码 (0x[0-9A-Fa-f]+)').Groups[1].Value
    $cpuSets = [regex]::Match($text, '(?m)^默认 CPU Sets: (.+)\r?$').Groups[1].Value.Trim()
    $memory = [regex]::Match($text, '(?m)^内存优先级: (.+)\r?$').Groups[1].Value.Trim()
    $throttle = [regex]::Match($text, '(?m)^执行速度节流: (on|off)').Groups[1].Value
    return [pscustomobject]@{
        Priority = $priority
        Affinity = $affinity
        CpuSets = $cpuSets
        MemoryPriority = $memory
        Throttle = $throttle
    }
}

function Get-PidsFromInspect([string]$Text) {
    $ids = @()
    foreach ($match in [regex]::Matches($Text, '(?m)^进程: .*\(PID ([0-9]+)\)\r?$')) {
        $ids += [int]$match.Groups[1].Value
    }
    return @($ids | Sort-Object)
}

function Get-NativePriority($Process) {
    $Process.Refresh()
    return [string]$Process.PriorityClass
}

function Stop-TestProcess($Process) {
    if ($null -eq $Process) { return }
    try {
        $Process.Refresh()
        if (-not $Process.HasExited) {
            Stop-Process -Id $Process.Id -Force -ErrorAction SilentlyContinue
            [void]$Process.WaitForExit(3000)
        }
    } catch {
    }
}

$appWorkers = @()
$parent = $null
try {
    Write-Host ''
    Write-Host 'Verifying process-group targeting (temporary workers only)...'

    # 1. Argument validation, target exclusivity, exact-name normalization and help.
    $token = [guid]::NewGuid().ToString('N').Substring(0, 10)
    $tag = 'wpg-' + $token
    $missing = 'wpg-missing-' + $token
    $helpApply = Invoke-Winperf -Arguments @('apply', '--help')
    Assert-True ($helpApply.Text -match '--app <映像名>' -and $helpApply.Text -match '--include-descendants') 'apply --help documents --app and --include-descendants'
    $helpInspect = Invoke-Winperf -Arguments @('inspect', '--help')
    Assert-True ($helpInspect.Text -match '--app <映像名>' -and $helpInspect.Text -match '--include-descendants') 'inspect --help documents multi-process targeting'
    $noTarget = Invoke-Winperf -Arguments @('apply', '--affinity', '0') -ExpectedExit 1
    Assert-True ($noTarget.Text -match '--pid' -and $noTarget.Text -match '--app') 'apply without --pid or --app is rejected with both alternatives named'
    $bothTargets = Invoke-Winperf -Arguments @('apply', '--pid', '1234', '--app', 'chrome', '--priority', 'normal') -ExpectedExit 1
    Assert-True ($bothTargets.Text -match '不能同时使用') 'apply rejects --pid together with --app before touching any process'
    $inspectBoth = Invoke-Winperf -Arguments @('inspect', '--pid', '1234', '--app', 'chrome') -ExpectedExit 1
    Assert-True ($inspectBoth.Text -match '不能同时使用') 'inspect rejects --pid together with --app'
    $noOperation = Invoke-Winperf -Arguments @('apply', '--app', 'chrome') -ExpectedExit 2
    Assert-True ($noOperation.Text -match '用法: winperf apply') 'apply --app without any operation prints help and returns 2'
    $missingInspect = Invoke-Winperf -Arguments @('inspect', '--app', $missing) -ExpectedExit 1
    Assert-True ($missingInspect.Text -match '没有找到映像名') 'inspect --app for a non-running image fails clearly'
    $missingApply = Invoke-Winperf -Arguments @('apply', '--app', $missing, '--priority', 'idle') -ExpectedExit 1
    Assert-True ($missingApply.Text -match '没有找到映像名') 'apply --app for a non-running image fails clearly and writes nothing'

    $invalidNames = @('chrome*', '..\chrome.exe', 'C:\Apps\chrome.exe', 'chrome?.exe', '.exe', '--app=')
    $invalidRejected = 0
    foreach ($invalid in $invalidNames) {
        if ($invalid.StartsWith('--app=')) {
            $attempt = Invoke-Winperf -Arguments @('inspect', $invalid) -ExpectedExit 1
        } else {
            $attempt = Invoke-Winperf -Arguments @('inspect', '--app', $invalid) -ExpectedExit 1
        }
        if ($attempt.Text -match '--app') { $invalidRejected++ }
    }
    Assert-True ($invalidRejected -eq $invalidNames.Count) '--app rejects paths, wildcards, a bare suffix and an empty name instead of globbing'

    # 2. Image-name targeting: three same-named workers, one similarly named decoy.
    $appPath = Join-Path $runDir ($tag + '.exe')
    $decoyPath = Join-Path $runDir ($tag + '-extra.exe')
    Copy-Item -LiteralPath $builtExe -Destination $appPath -Force
    Copy-Item -LiteralPath $builtExe -Destination $decoyPath -Force
    foreach ($i in 1..3) {
        $appWorkers += Start-TestWorker -Path $appPath -Seconds 90
    }
    $decoy = Start-TestWorker -Path $decoyPath -Seconds 90
    Start-Sleep -Milliseconds 700
    $allAlive = $true
    foreach ($worker in $appWorkers) {
        $worker.Refresh()
        if ($worker.HasExited) { $allAlive = $false }
    }
    $decoy.Refresh()
    Assert-True ($allAlive -and -not $decoy.HasExited) 'test setup: three target workers and one decoy are running'
    $expectedIds = @($appWorkers | ForEach-Object { [int]$_.Id } | Sort-Object)

    # Upper-case name without .exe must still match exactly the three target images.
    $beforeInspect = Invoke-Winperf -Arguments @('inspect', '--app', $tag.ToUpperInvariant())
    $reportedBefore = @(Get-PidsFromInspect $beforeInspect.Text)
    Assert-True ($beforeInspect.Text -match '已匹配 3 个目标进程') 'inspect --app reports all three same-named processes'
    Assert-True (($reportedBefore -join ',') -eq ($expectedIds -join ',')) '--app is case-insensitive, treats .exe as optional and excludes the similarly named decoy'
    Assert-True ($beforeInspect.Text -match '汇总: 共 3 个进程，全部读取成功。') 'multi-process inspect succeeds for every target'

    $decoyBefore = Get-ProcessState -ProcessId $decoy.Id
    $initialMain = Get-ProcessState -ProcessId $appWorkers[0].Id
    Assert-True ($initialMain.Priority -eq 'Normal' -and $initialMain.Throttle -eq 'off' -and $initialMain.MemoryPriority -eq 'Normal (5)') 'baseline: target worker starts with Normal priority, throttle off and default memory priority'
    Assert-True ($initialMain.CpuSets -notmatch 'CPU [0-9]+') 'baseline: target worker has no explicit default CPU Set'

    # Apply five different operations with one command; every target must read back all five.
    $apply = Invoke-Winperf -Arguments @('apply', '--app', ($tag.ToUpperInvariant() + '.EXE'), '--affinity', '0', '--cpu-sets', '0', '--priority', 'below-normal', '--memory-priority', 'low', '--throttle', 'on')
    Assert-True ($apply.Text -match '已匹配 3 个目标进程') 'apply --app snapshots exactly the three matching processes'
    Assert-True ($apply.Text -match '汇总: 共 3 个进程，成功 3 个，失败 0 个。') 'apply --app reports three successes and zero failures'
    Assert-True ($apply.Text -notmatch '(?m)^失败:') 'apply --app has no per-process failure lines'
    $confirmations = [regex]::Matches($apply.Text, '操作完成，所有修改均已通过 API 读回确认。').Count
    Assert-True ($confirmations -eq 3) 'each of the three processes reports API readback confirmation'
    $allPidsInApply = $true
    foreach ($id in $expectedIds) {
        if ($apply.Text -notmatch ("\(PID " + $id + "\)")) { $allPidsInApply = $false }
    }
    Assert-True $allPidsInApply 'apply output names every matched PID'

    $afterInspect = Invoke-Winperf -Arguments @('inspect', '--app', $tag)
    $afterIds = @(Get-PidsFromInspect $afterInspect.Text)
    Assert-True (($afterIds -join ',') -eq ($expectedIds -join ',')) 'all three targets are still alive and discovered after apply'
    $allAffinity = $true
    $allCpuSets = $true
    $allPriority = $true
    $allMemory = $true
    $allThrottle = $true
    foreach ($id in $expectedIds) {
        $state = Get-ProcessState -ProcessId $id
        if ($state.Affinity -ne '0x1') { $allAffinity = $false }
        if ($state.CpuSets -notmatch 'CPU 0\)') { $allCpuSets = $false }
        if ($state.Priority -ne 'Below Normal') { $allPriority = $false }
        if ($state.MemoryPriority -ne 'Low (2)') { $allMemory = $false }
        if ($state.Throttle -ne 'on') { $allThrottle = $false }
    }
    Assert-True $allAffinity 'all three processes read back affinity mask 0x1 (CPU 0)'
    Assert-True $allCpuSets 'all three processes read back default CPU Sets restricted to CPU 0'
    Assert-True $allPriority 'all three processes read back Below Normal priority class'
    Assert-True $allMemory 'all three processes read back Low (2) memory priority'
    Assert-True $allThrottle 'all three processes read back execution-speed throttling enabled'

    $decoyAfter = Get-ProcessState -ProcessId $decoy.Id
    $decoyUntouched = ($decoyAfter.Priority -eq $decoyBefore.Priority) -and ($decoyAfter.Affinity -eq $decoyBefore.Affinity) -and ($decoyAfter.CpuSets -eq $decoyBefore.CpuSets) -and ($decoyAfter.MemoryPriority -eq $decoyBefore.MemoryPriority) -and ($decoyAfter.Throttle -eq $decoyBefore.Throttle)
    Assert-True $decoyUntouched 'the similarly named decoy process is completely unchanged'

    # Restore the reversible settings in one batch and check clear/unset semantics.
    $restore = Invoke-Winperf -Arguments @('apply', '--app', $tag, '--cpu-sets-clear', '--throttle', 'off', '--memory-priority', 'normal', '--priority', 'normal')
    Assert-True ($restore.Text -match '汇总: 共 3 个进程，成功 3 个，失败 0 个。') 'second batch restores all three processes with zero failures'
    $allRestored = $true
    foreach ($id in $expectedIds) {
        $state = Get-ProcessState -ProcessId $id
        if ($state.Priority -ne 'Normal' -or $state.Throttle -ne 'off' -or $state.MemoryPriority -ne 'Normal (5)' -or $state.CpuSets -match 'CPU [0-9]+') {
            $allRestored = $false
        }
    }
    Assert-True $allRestored 'batch restore reads back Normal priority/memory, throttle off and cleared CPU Sets on every target'
    Assert-True ((Get-ProcessState -ProcessId $appWorkers[0].Id).Affinity -eq '0x1') 'omitted --affinity is left unchanged by a later batch'

    # Native OS view agrees with the tool readback for every adjusted process.
    $nativeAgree = $true
    foreach ($worker in $appWorkers) {
        if ((Get-NativePriority $worker) -ne 'Normal') { $nativeAgree = $false }
    }
    Assert-True $nativeAgree 'PowerShell/.NET Get-Process independently reports Normal priority after restore'

    # 3. Descendant expansion across differently named images, rooted at a temporary host process.
    $treeA = Join-Path $runDir 'wpg-tree-a.exe'
    $treeB = Join-Path $runDir 'wpg-tree-b.exe'
    Copy-Item -LiteralPath $builtExe -Destination $treeA -Force
    Copy-Item -LiteralPath $builtExe -Destination $treeB -Force
    $ready = Join-Path $runDir 'tree-ready.txt'
    $parentTemplate = @'
$ErrorActionPreference = 'Stop'
$a = Start-Process -FilePath '__TREE_A__' -ArgumentList @('worker', 'cpu', '--threads', '1', '--seconds', '90') -PassThru -WindowStyle Hidden
$b = Start-Process -FilePath '__TREE_B__' -ArgumentList @('worker', 'cpu', '--threads', '1', '--seconds', '90') -PassThru -WindowStyle Hidden
Set-Content -LiteralPath '__READY__' -Value @($a.Id, $b.Id) -Encoding Ascii
$a.WaitForExit()
$b.WaitForExit()
'@
    $parentScript = $parentTemplate.Replace('__TREE_A__', $treeA.Replace("'", "''")).Replace('__TREE_B__', $treeB.Replace("'", "''")).Replace('__READY__', $ready.Replace("'", "''"))
    $encoded = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($parentScript))
    $hostExe = (Get-Process -Id $PID).Path
    $parent = Start-Process -FilePath $hostExe -ArgumentList @('-NoProfile', '-EncodedCommand', $encoded) -PassThru -WindowStyle Hidden
    [void]$script:processes.Add($parent)
    $deadline = (Get-Date).AddSeconds(20)
    $treeIdsFromFile = @()
    while ($treeIdsFromFile.Count -lt 2) {
        $parent.Refresh()
        if ($parent.HasExited) { throw 'temporary tree host exited before reporting child PIDs' }
        if ((Get-Date) -gt $deadline) { throw 'timed out waiting for temporary tree children' }
        if (Test-Path -LiteralPath $ready) {
            $treeIdsFromFile = @(Get-Content -LiteralPath $ready -ErrorAction SilentlyContinue | Where-Object { $_ -match '^[0-9]+$' } | ForEach-Object { [int]$_ })
        }
        if ($treeIdsFromFile.Count -lt 2) { Start-Sleep -Milliseconds 100 }
    }
    $treeChildAId = $treeIdsFromFile[0]
    $treeChildBId = $treeIdsFromFile[1]
    [void]$script:extraPids.Add($treeChildAId)
    [void]$script:extraPids.Add($treeChildBId)
    Start-Sleep -Milliseconds 500
    $childA = Get-Process -Id $treeChildAId -ErrorAction Stop
    $childB = Get-Process -Id $treeChildBId -ErrorAction Stop
    $parent.Refresh()
    Assert-True (-not $parent.HasExited -and -not $childA.HasExited -and -not $childB.HasExited) 'test setup: temporary host and two differently named child workers are running'
    $treeBaseline = ((Get-NativePriority $parent) -eq 'Normal') -and ((Get-NativePriority $childA) -eq 'Normal') -and ((Get-NativePriority $childB) -eq 'Normal')
    Assert-True $treeBaseline 'baseline: temporary host and both children start Normal'

    $treeInspect = Invoke-Winperf -Arguments @('inspect', '--pid', [string]$parent.Id, '--include-descendants')
    $reportedTree = @(Get-PidsFromInspect $treeInspect.Text)
    Assert-True ($reportedTree -contains [int]$parent.Id -and $reportedTree -contains $treeChildAId -and $reportedTree -contains $treeChildBId) 'inspect --pid --include-descendants discovers the host and children with different exe names'
    $headerCount = [int][regex]::Match($treeInspect.Text, '已匹配 ([0-9]+) 个目标进程').Groups[1].Value
    Assert-True ($headerCount -eq $reportedTree.Count -and $headerCount -ge 3) 'tree summary count matches the reported process blocks'

    # Without --include-descendants only the named parent is changed.
    $directOnly = Invoke-Winperf -Arguments @('apply', '--pid', [string]$parent.Id, '--priority', 'above-normal')
    Assert-True ($directOnly.Text -notmatch '已匹配') 'plain --pid stays on the original single-process code path'
    Assert-True ((Get-NativePriority $parent) -eq 'AboveNormal') 'plain --pid changed only the parent'
    Assert-True ((Get-NativePriority $childA) -eq 'Normal' -and (Get-NativePriority $childB) -eq 'Normal') 'plain --pid did not implicitly change either child'

    $treeApply = Invoke-Winperf -Arguments @('apply', '--pid', [string]$parent.Id, '--include-descendants', '--priority', 'idle')
    $treeMatch = [regex]::Match($treeApply.Text, '已匹配 ([0-9]+) 个目标进程')
    $treeSummary = [regex]::Match($treeApply.Text, '汇总: 共 ([0-9]+) 个进程，成功 ([0-9]+) 个，失败 ([0-9]+) 个。')
    $treeMatched = if ($treeMatch.Success) { [int]$treeMatch.Groups[1].Value } else { -1 }
    $treeTotal = if ($treeSummary.Success) { [int]$treeSummary.Groups[1].Value } else { -1 }
    $treeOk = if ($treeSummary.Success) { [int]$treeSummary.Groups[2].Value } else { -1 }
    $treeFailed = if ($treeSummary.Success) { [int]$treeSummary.Groups[3].Value } else { -1 }
    Assert-True ($treeMatched -ge 3 -and $treeMatched -eq $treeTotal -and $treeMatched -eq $treeOk -and $treeFailed -eq 0) 'tree apply succeeds for every snapshot target and reports a zero-failure summary'
    Assert-True ($treeApply.Text -match ("\(PID " + $parent.Id + "\)") -and $treeApply.Text -match ("\(PID " + $treeChildAId + "\)") -and $treeApply.Text -match ("\(PID " + $treeChildBId + "\)")) 'tree apply output includes the parent and both differently named children'
    Assert-True ((Get-NativePriority $parent) -eq 'Idle') 'tree apply changed the parent to Idle'
    Assert-True ((Get-NativePriority $childA) -eq 'Idle' -and (Get-NativePriority $childB) -eq 'Idle') 'tree apply changed both differently named descendants to Idle'
} finally {
    foreach ($tracked in @($script:processes)) { Stop-TestProcess $tracked }
    foreach ($extraId in @($script:extraPids)) {
        $extra = Get-Process -Id $extraId -ErrorAction SilentlyContinue
        if ($null -ne $extra) { Stop-TestProcess $extra }
    }
    Start-Sleep -Milliseconds 400
    if (Test-Path -LiteralPath $runDir) {
        Remove-Item -LiteralPath $runDir -Recurse -Force -ErrorAction SilentlyContinue
    }
}

if ($script:failures -gt 0) {
    throw "$($script:failures) process-group verification assertion(s) failed; see $logPath"
}
Write-Host ''
Write-Host "All process-group verification checks passed ($($script:checks) checks). Log: $logPath" -ForegroundColor Green
