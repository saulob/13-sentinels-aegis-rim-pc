# The progress area of a test run. Formatting and accounting only: callers pass the current time in seconds, so the same
# code runs against a stopwatch or synthetic time. Works in Windows PowerShell 5.1 and PowerShell 7.

$script:ProgressBarWidth = 30
$script:ProgressOverrun = 0.15 # a unit past its estimate is expected to need this share of its time again

function Format-RunTime([double]$Seconds) {
    $span = [TimeSpan]::FromSeconds([Math]::Floor([Math]::Max(0, $Seconds)))
    if ($span.TotalHours -ge 1) { return '{0}:{1:00}:{2:00}' -f [int][Math]::Floor($span.TotalHours), $span.Minutes, $span.Seconds }
    return '{0:00}:{1:00}' -f $span.Minutes, $span.Seconds
}

# One build or test of a run. Row is the line of the final table it belongs to.
function New-ProgressUnit([string]$Row, [string]$Platform, [string]$Kind, [string]$Name, $Estimate = $null) {
    [pscustomobject]@{ Row = $Row; Platform = $Platform; Kind = $Kind; Name = $Name; Estimate = $Estimate; State = 'WAITING'
                       Start = 0.0; Seconds = 0.0; Share = 0.0; Checks = $null; Code = ''; Reason = ''; Run = ''; Only = ''; Peak = 0L; Cpu = 0.0; Tier = ''; Use = ''
                       Notes = (New-Object System.Collections.Generic.List[string]); Coverage = (New-Object System.Collections.Generic.List[string]); Proven = (New-Object System.Collections.Generic.List[string]); Scenario = $null; Failures = [ordered]@{}; LastFailure = ''; Context = 0 }
}

function Test-UnitEnded($Unit) { $Unit.State -notin 'WAITING', 'RUNNING' }
function Test-UnitFailed($Unit) { $Unit.State -in 'FAIL', 'TIMEOUT', 'CRASH' }
# It did not fail, and something it should have checked was not: part of it, all of it, or what it needs to run is absent.
function Test-UnitIncomplete($Unit) { $Unit.State -in 'PARTIAL', 'SKIPPED', 'BLOCKED' }

function Get-ProgressPercent($Units, [bool]$Closed) {
    $units = @($Units)
    if (-not $units.Count) { return 0 }
    $done = 0.0
    foreach ($unit in $units) {
        if (Test-UnitEnded $unit) { if ($unit.State -ne 'NOT RUN' -and $unit.State -ne 'INTERRUPTED') { $done++ } }
        elseif ($unit.State -eq 'RUNNING') { $done += [Math]::Min(0.99, $unit.Share) }
    }
    $percent = [int][Math]::Floor(100 * $done / $units.Count + 1e-9)
    if (-not $Closed) { $percent = [Math]::Min(99, $percent) }
    return $percent
}

# Nothing when a remaining unit has no estimate. $Lanes is how many run at once, on both platforms together.
function Get-ProgressEta($Units, [double]$Now, [int]$Lanes = 0) {
    $sum = 0.0
    $longest = 0.0
    $units = @($Units)
    if (-not $units.Count) { return $null }
    foreach ($unit in $units) {
        if (Test-UnitEnded $unit) { continue }
        if ($null -eq $unit.Estimate) { return $null }
        $one = $unit.Estimate
        if ($unit.State -ne 'WAITING') {
            $elapsed = [Math]::Max(0, $Now - $unit.Start)
            $one = [Math]::Max($unit.Estimate - $elapsed, $script:ProgressOverrun * $elapsed)
        }
        $sum += $one
        $longest = [Math]::Max($longest, $one)
    }
    return [Math]::Max($longest, $sum / [Math]::Max(1, $Lanes))
}

function Format-ProgressBar([int]$Percent, [int]$Width) {
    $size = [Math]::Max(4, [Math]::Min($script:ProgressBarWidth, $Width - 7))
    $fill = [int][Math]::Floor($Percent * $size / 100)
    return '[{0}{1}] {2}%' -f ('=' * $fill), ('-' * ($size - $fill)), $Percent
}

function Limit-Text([string]$Text, [int]$Width) {
    if ($Text.Length -le $Width) { return $Text }
    return $Text.Substring(0, [Math]::Max(1, $Width - 3)) + '...'
}

function Get-ProgressSpinner([long]$Tick) { '|/-\'[[int]($Tick % 4)] }

function Get-ProgressLines($Units, [double]$Now, [int]$Percent, [string]$Platform, [string]$Stage, [double]$StageStart, [long]$Tick, [int]$Width, [int]$Lanes = 0, [string]$Use = '') {
    $tests = @($Units | Where-Object { $_.Kind -eq 'test' })
    $done = @($tests | Where-Object { Test-UnitEnded $_ })
    $eta = Get-ProgressEta $Units $Now $Lanes
    $passed = @($done | Where-Object { $_.State -eq 'PASS' }).Count
    $failed = @($done | Where-Object { Test-UnitFailed $_ }).Count
    $incomplete = @($done | Where-Object { Test-UnitIncomplete $_ }).Count
    $reused = @($done | Where-Object { $_.Run }).Count
    $tail = ' ({0}) {1}' -f (Format-RunTime ($Now - $StageStart)), (Get-ProgressSpinner $Tick)
    $where = if ($Platform) { "$Platform | $Stage" } else { $Stage }
    $lines = @(
        (Format-ProgressBar $Percent $Width)
        ((Limit-Text $where ([Math]::Max(8, $Width - $tail.Length))) + $tail)
        ('Completed {0}/{1} | PASS {2} | FAIL {3}{4}{5}' -f $done.Count, $tests.Count, $passed, $failed, $(if ($incomplete) { " | INCOMPLETE $incomplete" }), $(if ($reused) { " | REUSED $reused | LEFT $($tests.Count - $done.Count)" }))
        ('Elapsed {0} | ETA {1}' -f (Format-RunTime $Now), $(if ($null -eq $eta) { 'unavailable' } else { Format-RunTime $eta })))
    if ($Use) { $lines += $Use }
    return , @($lines | ForEach-Object { Limit-Text $_ $Width })
}
