# The end of tools\build.ps1 -Run (tools\_run_log.ps1) over a simulated loader, in Windows PowerShell 5.1 and PowerShell 7.
# Temporary folders only; nothing is built and the game is never started.
[CmdletBinding()]
param([Parameter(Mandatory = $true)][string]$Loader)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
. (Join-Path $root 'tools\_test_runner.ps1')
$utf8 = New-Object System.Text.UTF8Encoding($false)

$script:checks = 0
$script:failures = 0
function Check([bool]$Passed, [string]$Name) {
    $script:checks++
    if (-not $Passed) {
        $script:failures++
        Write-Host "FAIL: $script:shellName $Name" -ForegroundColor Red
    }
}

# Spaces and characters outside the system code page, in every path the run touches.
$temp = Join-Path ([IO.Path]::GetTempPath()) "tsr run log $([char]0x00E7)$([char]0x00E3) $([char]0x6E2C) $([guid]::NewGuid().ToString('N'))"
$binDir = Join-Path $temp "build $([char]0x00FC)"
$toolsDir = Join-Path $temp 'tools'
$null = New-Item -ItemType Directory -Force -Path $binDir, $toolsDir
$extension = [IO.Path]::GetExtension($Loader)
$game = Join-Path $binDir "13_sentinels_aegis_rim$extension"
Copy-Item -LiteralPath $Loader -Destination $game
$env:PATH = "$(Split-Path $Loader -Parent);$env:PATH" # its libraries
foreach ($name in '_common.ps1', '_test_runner.ps1', '_run_log.ps1') { Copy-Item -LiteralPath (Join-Path $root "tools\$name") -Destination $toolsDir }
$common = Join-Path $toolsDir '_common.ps1'
$runLog = Join-Path $toolsDir '_run_log.ps1'

$harness = Join-Path $temp 'harness.ps1'
[IO.File]::WriteAllText($harness, @'
param([string]$Spec)
[Console]::OutputEncoding = New-Object System.Text.UTF8Encoding($false)
$s = Get-Content -LiteralPath $Spec -Raw -Encoding UTF8 | ConvertFrom-Json
. $s.Common
. $s.RunLog
exit (Invoke-LoaderRun -Loader $s.Loader -Arguments @($s.Arguments) -Quiet:([bool]$s.Quiet) -TimeoutSeconds $s.Timeout)
'@, $utf8)

$number = '13_sentinels_aegis_rim_{0:000}.log'
$ini = Join-Path $temp 'tsr.ini'
$iniText = "width=1920`r`ndetailed_logging=0`r`n"
[IO.File]::WriteAllText($ini, $iniText, $utf8)

# A folder that already holds older runs, numbered with gaps and past 999; the next run takes 1205.
function New-Logs([string]$Name) {
    $dir = Join-Path $temp "$script:shellName\$Name"
    $null = New-Item -ItemType Directory -Force -Path $dir
    foreach ($old in 7, 1204) { [IO.File]::WriteAllText((Join-Path $dir ($number -f $old)), "old run`n") }
    return $dir
}

function Invoke-Run([string[]]$Arguments, [switch]$Verbose, [int]$Timeout = 0, [string]$Script = $runLog) {
    $spec = Join-Path $temp 'spec.json'
    $json = @{ Common = $common; RunLog = $Script; Loader = $game; Arguments = $Arguments; Quiet = -not $Verbose; Timeout = $Timeout } | ConvertTo-Json
    [IO.File]::WriteAllText($spec, $json, $utf8)
    $process = Start-HiddenProcess $script:shell (ConvertTo-ArgumentString @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $harness, $spec))
    $output = $process.StandardOutput.ReadToEndAsync()
    $errors = $process.StandardError.ReadToEndAsync()
    if (-not $process.WaitForExit(90000)) { Stop-ProcessTree $process }
    $process.WaitForExit()
    $text = $output.Result + $errors.Result
    $lines = @($output.Result -split "`r?`n")
    if ($lines.Count -gt 1) { $lines = @($lines[0..($lines.Count - 2)]) } # after the final newline
    return [pscustomobject]@{ Code = $process.ExitCode; Text = $text; Lines = $lines; Last = $lines[-1] }
}

# The last line names exactly this file, which exists and holds what the run wrote.
function Test-FullLog($Run, [string]$Expected, [string]$Mark, [string]$Name) {
    Check ($Run.Last -ceq "Full log: $Expected") "$Name ends with the path of its own log (got '$($Run.Last)')"
    Check ([IO.Path]::IsPathRooted($Expected) -and $Expected.EndsWith('.log') -and $Run.Last.IndexOf([char]27) -lt 0) "$Name prints an absolute .log path without control codes"
    Check ([IO.File]::Exists($Expected) -and [IO.File]::ReadAllText($Expected).Contains("mark $Mark")) "$Name leaves the log it names"
}

function Test-Endings {
    $dir = New-Logs 'normal'
    $run = Invoke-Run @('--fake-loader', 'clean', '--logs', $dir, '--settings', $ini)
    Check ($run.Code -eq 0 -and $run.Text -match '13_sentinels_aegis_rim\.\w+ exit code 0') 'a normal run keeps exit code 0'
    Test-FullLog $run (Join-Path $dir ($number -f 1205)) 'launcher' 'a closed launcher with Detailed logging off'
    Check ($run.Text -notmatch 'mark launcher') 'a quiet run keeps the runtime output out of the terminal'
    Check ([IO.File]::ReadAllText($ini) -ceq $iniText) 'the player settings are not changed'

    $direct = New-Logs 'no script'
    $process = Start-HiddenProcess $game (ConvertTo-ArgumentString @('--fake-loader', 'clean', '--logs', $direct, '--settings', $ini))
    $null = $process.StandardOutput.ReadToEndAsync(); $null = $process.StandardError.ReadToEndAsync()
    $process.WaitForExit()
    Check ($process.ExitCode -eq 0 -and -not (Test-Path -LiteralPath (Join-Path $direct ($number -f 1205)))) 'without the script, Detailed logging off still discards a clean run'

    foreach ($case in @(@('fail', 7, 'a failure after the log'), @('loadexec', 30, 'sceSystemServiceLoadExec'), @('crash', 3, 'a crash'))) {
        $dir = New-Logs $case[0]
        $run = Invoke-Run @('--fake-loader', $case[0], '--logs', $dir, '--settings', $ini)
        Check ($run.Code -eq $case[1] -and $run.Text -match "exit code $($case[1])\b") "$($case[2]) keeps its exit code (got $($run.Code))"
        Test-FullLog $run (Join-Path $dir ($number -f 1205)) 'launcher' $case[2]
    }
    Check ($run.Text -match 'Abnormal exit; see the log below\.') 'an abnormal exit points at the log'

    $dir = New-Logs 'timeout'
    $run = Invoke-Run @('--fake-loader', 'hang', '--logs', $dir) -Timeout 4
    Check ($run.Code -ne 0 -and $run.Text -match 'after 4 seconds') 'a timed out run is stopped and fails'
    Test-FullLog $run (Join-Path $dir ($number -f 1205)) 'launcher' 'a timeout'

    $dir = New-Logs 'no log'
    $run = Invoke-Run @('--fake-loader', 'no-log', '--logs', $dir)
    Check ($run.Code -eq 9 -and $run.Last -ceq 'This run reported no log file.' -and $run.Text -notmatch 'Full log:') 'a failure before the log says there is none, older logs or not'

    $dir = New-Logs 'vanished'
    $run = Invoke-Run @('--fake-loader', 'vanish', '--logs', $dir)
    Check ($run.Last -ceq "This run's log file no longer exists." -and $run.Text -notmatch 'Full log:') 'a removed log is not presented as one'

    $dir = New-Logs 'concurrent'
    $run = Invoke-Run @('--fake-loader', 'concurrent', '--logs', $dir)
    Test-FullLog $run (Join-Path $dir ($number -f 1205)) 'launcher' 'a run beside a newer log of another session'
    Check (Test-Path -LiteralPath (Join-Path $dir ($number -f 1206))) 'that newer log exists'

    # Allow overlay programs: the launcher ends with 0 at once, and the code that counts is the game's.
    foreach ($case in @(@('child', 0, 0), @('child-fail', 7, 0), @('child-crash', 3, 0), @('child-hang', 1, 4))) {
        $mode, $want, $limit = $case
        $dir = New-Logs $mode
        $run = Invoke-Run @('--fake-loader', $mode, '--logs', $dir, '--settings', $ini) -Timeout $limit
        $log = Join-Path $dir ($number -f 1205)
        Check ($run.Code -eq $want -and $run.Text -match "13_sentinels_aegis_rim\.\w+ exit code $want\b") "$mode ends with the game's exit code $want (got $($run.Code))"
        Check ($run.Text.Contains("the launcher's exit code is 0")) "$mode tells the launcher's exit code apart"
        Test-FullLog $run $log 'game-child' "launcher then game process ($mode)"
        Check ([IO.File]::Exists($log) -and [IO.File]::ReadAllText($log).Contains('mark launcher')) "the two processes of $mode share one log"
        Check (@(Get-ChildItem -LiteralPath $dir -Filter '*.log').Count -eq 3) "$mode creates one log"
    }
    Check ($run.Text -match 'Stopping the game after 4 seconds') 'a timeout also stops the game the launcher started'

    $dir = New-Logs 'child-unfollowed'
    $run = Invoke-Run @('--fake-loader', 'child-unfollowed', '--logs', $dir, '--settings', $ini)
    Check ($run.Code -ne 0 -and $run.Text -match 'its exit code is unknown' -and $run.Text -notmatch 'exit code 0\b') "a game that cannot be followed is not reported as a success (got $($run.Code))"
    Test-FullLog $run (Join-Path $dir ($number -f 1205)) 'launcher' 'a game that cannot be followed'
}

function Test-Paths {
    $dir = Join-Path $temp "$script:shellName\my own $([char]0x00F1)\deeper"
    $run = Invoke-Run @('--fake-loader', 'clean', '--logs', $dir)
    Test-FullLog $run (Join-Path $dir ($number -f 1)) 'launcher' 'a custom --logs folder'

    $file = Join-Path $temp "$script:shellName\one file $([char]0x00E9)\my run.log"
    $run = Invoke-Run @('--fake-loader', 'clean', '--log', $file, '--settings', $ini)
    Test-FullLog $run $file 'launcher' 'a custom --log file'

    $relative = "relative logs $script:shellName"
    $run = Invoke-Run @('--fake-loader', 'clean', '--logs', $relative)
    Test-FullLog $run (Join-Path $binDir "$relative\$($number -f 1)") 'launcher' 'a relative --logs folder'

    $dir = New-Logs 'verbose'
    $run = Invoke-Run @('--fake-loader', 'fail', '--logs', $dir) -Verbose
    Check ($run.Text -match 'mark launcher') '-VerboseRuntime streams the runtime output'
    Test-FullLog $run (Join-Path $dir ($number -f 1205)) 'launcher' '-VerboseRuntime'
    Check (@($run.Lines | Where-Object { $_ -clike 'Full log:*' }).Count -eq 1) 'the path is printed once'
}

# Each defect is put into a copy of the script and has to show against the same expectation the real script meets.
function Test-Counterproofs {
    $source = [IO.File]::ReadAllText($runLog)
    $broken = Join-Path $toolsDir 'broken_run_log.ps1'
    $stale = Join-Path $temp 'stale report.txt'
    $defects = @(
        @('the newest log is picked', '$log = [IO.File]::ReadAllText($Report)', '$log = (Get-ChildItem -LiteralPath $env:TSR_TEST_LOGS -Filter *.log | Sort-Object CreationTime | Select-Object -Last 1).FullName', 'concurrent'),
        @('only the folder is printed', 'Write-Host "Full log: $log"', 'Write-Host "Full log: $(Split-Path $log -Parent)"', 'clean'),
        @('the path is cut', 'Write-Host "Full log: $log"', 'Write-Host "Full log: $($log.Substring(0, $log.Length - 12))..."', 'clean'),
        @('a removed log is presented', 'elseif (-not [IO.File]::Exists($log))', 'elseif ($false)', 'vanish'),
        @('the exit code is lost', 'return $code', 'return 0', 'fail'),
        @('the launcher''s exit code passes for the game''s', '$game = Get-GameExit $gameReport $left', '$game = $null', 'child-crash'),
        @('an unknown exit code passes for a success', 'elseif ($code -ne 0) { $code } else { 1 }', 'else { $code }', 'child-unfollowed'),
        @('something follows the path', 'else { Write-Host "Full log: $log" }', 'else { Write-Host "Full log: $log"; Write-Host ''done'' }', 'clean'),
        @('the log is not kept', '$env:TSR_RUN_LOG_REPORT = $report', '$env:TSR_RUN_LOG_REPORT = ''''', 'clean'),
        @('an older run''s report is read', '"tsr-run-log-$([guid]::NewGuid().ToString(''N'')).txt"', "'$stale'", 'no-log'))
    foreach ($defect in $defects) {
        $name, $old, $new, $mode = $defect
        if ($name -eq 'an older run''s report is read') { $old = "Join-Path ([IO.Path]::GetTempPath()) $old" }
        Check ($source.Contains($old)) "the script still has the text the defect '$name' replaces"
        [IO.File]::WriteAllText($broken, $source.Replace($old, $new), [Text.Encoding]::UTF8) # 5.1 reads it as UTF-8 by its BOM
        $dir = New-Logs "defect $($defects.IndexOf($defect)) $name"
        $env:TSR_TEST_LOGS = $dir
        $expected = "Full log: $(Join-Path $dir ($number -f 1205))"
        $code = 0
        if ($mode -eq 'vanish') { $expected = "This run's log file no longer exists." }
        if ($mode -eq 'no-log') {
            $expected = 'This run reported no log file.'
            $code = 9
            [IO.File]::WriteAllText($stale, (Join-Path $dir ($number -f 1204)), $utf8)
        }
        if ($mode -eq 'fail') { $code = 7 }
        if ($mode -eq 'child-crash') { $code = 3 }
        if ($mode -eq 'child-unfollowed') { $code = 1 }
        $run = Invoke-Run @('--fake-loader', $mode, '--logs', $dir, '--settings', $ini) -Script $broken
        Check ($run.Last -cne $expected -or $run.Code -ne $code) "caught: $name"
    }
    $env:TSR_TEST_LOGS = $null
}

$shells = @(@('5.1', (Get-Command powershell.exe -ErrorAction SilentlyContinue)), @('7', (Get-Command pwsh.exe -ErrorAction SilentlyContinue)))
try {
    foreach ($entry in $shells) {
        $script:shellName = "PowerShell $($entry[0])"
        if (-not $entry[1]) { Write-Host "$script:shellName is not installed: not tested"; continue }
        $script:shell = $entry[1].Source
        Test-Endings
        Test-Paths
        Test-Counterproofs
    }
} finally {
    Remove-Item -LiteralPath $temp -Recurse -Force -ErrorAction SilentlyContinue
}
Write-Host "run log: $script:checks checks, $script:failures failures"
exit $(if ($script:failures) { 1 } else { 0 })
