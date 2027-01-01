# The test runner itself, for tools\test.ps1 -Group TestRunner: progress, ETA, history, processes, privacy, run folders, what
# is kept of earlier runs, the limits, and tools\test.ps1 on synthetic trees in a temporary folder. Nothing is built, no
# distribution is started and no real suite runs. Each part prints one "STATE part: text" line.
[CmdletBinding()]
param([string]$Part = '', [int]$TimeoutSeconds = 900)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$tools = Join-Path $root 'tools'
. (Join-Path $tools '_validation.ps1')
. (Join-Path $PSScriptRoot 'runner_lab.ps1')
Import-TestNative

$utf8 = New-Object Text.UTF8Encoding($false)
$shell = Get-ValidationShell
$system = Join-Path $env:SystemRoot 'System32'
$parts = 'format', 'history', 'coverage', 'streams', 'privacy', 'runs', 'recovery', 'limits', 'adaptive', 'runner'
$script:checks = 0
$script:failures = 0
function Check([bool]$Passed, [string]$Name) {
    $script:checks++
    if (-not $Passed) { $script:failures++; [Console]::WriteLine("  [$Part] $Name") }
}
function Write-Text([string]$Path, [string]$Text) { [IO.File]::WriteAllText($Path, $Text, $utf8) }
function Write-Script([string]$Path, [string]$Text) { [IO.File]::WriteAllText($Path, $Text, (New-Object Text.UTF8Encoding($true))) }

function Start-Run([string]$File, [string]$Arguments, [hashtable]$Environment = @{}, [string]$Folder = '') {
    $before = @{}
    foreach ($key in $Environment.Keys) { $before[$key] = [Environment]::GetEnvironmentVariable($key); [Environment]::SetEnvironmentVariable($key, $Environment[$key]) }
    try { $process = Start-HiddenProcess $File $Arguments $Folder } finally { foreach ($key in $before.Keys) { [Environment]::SetEnvironmentVariable($key, $before[$key]) } }
    [pscustomobject]@{ Process = $process; Out = $process.StandardOutput.ReadToEndAsync(); Err = $process.StandardError.ReadToEndAsync() }
}
function Wait-Run($Run) {
    $ended = $Run.Process.WaitForExit([Math]::Max(1, [int]($deadline - [DateTime]::UtcNow).TotalMilliseconds))
    if (-not $ended) { Stop-ProcessTree $Run.Process }
    [pscustomobject]@{ Code = $(if ($ended) { $Run.Process.ExitCode } else { -999 }); Out = $Run.Out.Result; Err = $Run.Err.Result }
}

# A tree with the real runner; what would build, download or start WSL is the stand-in's.
$script:standIns = ''
function New-Tree([string]$Name, [string[]]$Programs = @(), [hashtable]$Change = @{}) {
    $tree = Join-Path $work ('{0} Se{1}{2}o {3}{4} tree' -f $Name, [char]0xE7, [char]0xE3, [char]0x65E5, [char]0x672C)
    if ($Programs.Count -and -not $script:standIns) { $script:standIns = New-StandIns (Join-Path $work 'stand-ins') }
    New-LabTree $tree $script:standIns $Programs $Change
    Write-Script (Join-Path $tree 'tests\ubuntubuild_tests.ps1') @'
foreach ($part in $env:FAKE_PARTS -split ',') { $name, $state = $part -split '='; if ($state -eq 'FAIL') { "  [$name] the expected thing" }; "$(if ($state) { $state } else { 'PASS' }) ${name}: 5 checks" }
if ($env:FAKE_PARTS -match 'FAIL') { exit 1 }
'@
    Write-Script (Join-Path $tree 'tests\worker_script_tests.ps1') "if (`$env:FAKE_NOTE) { Write-Host `"SKIPPED: `$env:FAKE_NOTE`" }`r`nWrite-Host 'worker script tests passed (21 checks)'`r`n"
    return $tree
}
function Set-Program([string]$Tree, [string]$Name, [string[]]$Does) {
    $path = Join-Path $Tree "data\$Name.txt"
    if ($Does.Count) { Write-LabText $path ($Does -join "`n") } else { Remove-Item -LiteralPath $path -Force -ErrorAction SilentlyContinue }
}
function Start-Lab([string]$Tree, [string]$Options, [hashtable]$More = @{}, [string]$With = $shell) {
    Start-Run $With "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$(Join-Path $Tree 'tools\test.ps1')`" $Options" (Get-LabValues $Tree $script:standIns $More) $env:SystemRoot
}
function Invoke-Lab([string]$Tree, [string]$Options, [hashtable]$More = @{}) { Clear-LabData $Tree; Wait-Run (Start-Lab $Tree $Options $More) }
function Get-RunFile([string]$Tree, [string]$File, [string]$Run = 'run_001') { Join-Path $Tree "build\logs\validation\$Run\$File" }
function Read-RunFile([string]$Tree, [string]$File, [string]$Run = 'run_001') {
    $path = Get-RunFile $Tree $File $Run
    if (Test-Path -LiteralPath $path) { [IO.File]::ReadAllText($path) } else { '' }
}

# The last line is the whole promise: exact, alone, plain, and naming a finished file of this very run.
function Check-LastLine([string]$Name, [string]$Out, [string]$Tree, [string]$Run = 'run_001') {
    $path = Get-RunFile $Tree 'validation.log' $Run
    Check ($Out.EndsWith("`nLog: $path`r`n", [StringComparison]::Ordinal)) "$($Name): the last line is the absolute path of this run's validation.log, plain and with nothing after it"
    Check ([regex]::Matches($Out, '(?m)^Log: ').Count -eq 1) "$($Name): and appears once"
    $free = $false
    try { $stream = New-Object IO.FileStream($path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::None); $free = $stream.Length -gt 0; $stream.Dispose() } catch { $null = $_ }
    Check $free "$($Name): the file exists and is closed"
}

# What a terminal shows after the raw output.
function Get-Screen([string]$Raw) {
    $rows = New-Object System.Collections.Generic.List[string]
    $rows.Add('')
    $row = 0
    foreach ($token in [regex]::Matches($Raw, "$([char]27)\[(\d*)([A-Z])|\r|\n|[^\r\n$([char]27)]+")) {
        if ($token.Value -eq "`n") { $row++; if ($row -ge $rows.Count) { $rows.Add('') } }
        elseif ($token.Value -eq "`r") { continue }
        elseif ($token.Groups[2].Value -eq 'A') { $row = [Math]::Max(0, $row - [int]$token.Groups[1].Value) }
        elseif ($token.Groups[2].Value -eq 'K') { $rows[$row] = '' }
        elseif ($token.Groups[2].Value -eq 'J') { $rows.RemoveRange($row, $rows.Count - $row); $rows.Add('') }
        else { $rows[$row] += $token.Value }
    }
    return , $rows.ToArray()
}

function Test-Format {
    $units = @((New-ProgressUnit 'Windows' 'Windows' 'build' 'build' 10), (New-ProgressUnit 'Windows' 'Windows' 'test' 'a' 20),
               (New-ProgressUnit 'Linux' 'Linux' 'build' 'build' 60), (New-ProgressUnit 'Linux' 'Linux' 'test' 'a' 10))
    Check ((Get-ProgressPercent @() $false) -eq 0) 'nothing planned yet is 0%'
    Check ((Get-ProgressPercent $units $false) -eq 0) 'nothing done is 0%'
    Check ((Get-ProgressEta $units 0) -eq 100) 'the ETA adds up the remaining estimates'
    $units[0].State = 'PASS'; $units[1].State = 'PASS'; $units[2].State = 'RUNNING'; $units[2].Start = 30
    Check ((Get-ProgressPercent $units $false) -eq 50) 'finished steps count'
    $units[2].Share = 0.5
    Check ((Get-ProgressPercent $units $false) -eq 62) 'and so do the steps ninja reports'
    Check ((Get-ProgressEta $units 50) -eq 50) 'running time is taken off the ETA'
    Check ((Get-ProgressEta $units 130) -eq 25) 'a step past its estimate still has an ETA'
    $lines = Get-ProgressLines $units 50 60 'Linux' 'Building FFmpeg' 38 0 80
    Check ($lines.Count -eq 4 -and $lines[0] -ceq "[$('=' * 18)$('-' * 12)] 60%") "the bar: $($lines[0])"
    Check ($lines[1] -ceq 'Linux | Building FFmpeg (00:12) |' -and $lines[2] -ceq 'Completed 1/2 | PASS 1 | FAIL 0' -and $lines[3] -ceq 'Elapsed 00:50 | ETA 00:50') "platform, stage, counts, times: $($lines[1..3] -join ' / ')"
    Check ((Get-ProgressLines $units 50.5 60 'Linux' 'Building FFmpeg' 38 1 80)[1] -cne $lines[1]) 'the activity mark moves without any output'
    foreach ($width in 60, 40, 24, 13) { Check (-not @((Get-ProgressLines $units 4000 60 'Linux' ('long ' * 20) 38 0 $width) | Where-Object { $_.Length -gt $width }).Count) "no line is wider than $width columns" }
    $units[3].Estimate = $null
    Check ($null -eq (Get-ProgressEta $units 50) -and (Get-ProgressLines $units 50 60 '' 'x' 0 0 80)[3] -ceq 'Elapsed 00:50 | ETA unavailable') 'without enough history the ETA is unavailable'
    $units[2].State = 'FAIL'; $units[3].State = 'SKIPPED'
    Check ((Get-ProgressPercent $units $false) -eq 99 -and (Get-ProgressPercent $units $true) -eq 100) 'never 100% before the run is closed'
    foreach ($state in 'PARTIAL', 'BLOCKED') { $units[3].State = $state; Check ((Get-ProgressLines $units 50 60 '' 'x' 0 0 80)[2] -ceq 'Completed 2/2 | PASS 1 | FAIL 0 | INCOMPLETE 1') "$state is told apart from PASS while the run lasts" }
    $units[3].State = 'NOT RUN'
    Check ((Get-ProgressPercent $units $true) -eq 75) 'and never for a run that left tests out'
    $units[1].Run = 'run_001'; $units[3].State = 'WAITING'; $units[3].Estimate = 10
    $lines = Get-ProgressLines $units 50 60 '' 'x' 0 0 80 2 'CPU 12% | Memory 3.5 GB'
    Check ($lines.Count -eq 5 -and $lines[2] -ceq 'Completed 1/2 | PASS 1 | FAIL 0 | REUSED 1 | LEFT 1' -and $lines[4] -ceq 'CPU 12% | Memory 3.5 GB') "what was kept, what is left and what the run takes: $($lines -join ' / ')"
    $waiting = @(foreach ($seconds in 40, 10, 10) { New-ProgressUnit 'Windows' 'Windows' 'test' 'a' $seconds })
    Check ((Get-ProgressEta $waiting 0 2) -eq 40 -and (Get-ProgressEta $waiting[1..2] 0 2) -eq 10) 'two at once take half the time, but never less than the longest'
    Check ((Format-RunTime 102) -ceq '01:42' -and (Format-RunTime 3725) -ceq '1:02:05' -and (Format-RunTime -5) -ceq '00:00') 'times'
}

function Test-History {
    $path = Join-Path $work 'history\timings.json'
    $key = Get-TimingKey 'Linux' 'tsr-a'
    Check ($null -eq (Get-DurationEstimate (New-TestHistory $path) $key)) 'a missing file is no history'
    foreach ($seconds in 10, 30, 20) { $history = New-TestHistory $path; Add-TimingSample $history $key 'PASS' $seconds; Check (Save-TestHistory $history) 'a passed suite is kept' }
    $history = New-TestHistory $path
    Check ((Get-DurationEstimate $history $key) -eq 20) 'the estimate is the median'
    Check ($null -eq (Get-DurationEstimate $history (Get-TimingKey 'Windows' 'tsr-a'))) 'each platform has its own times'
    foreach ($state in 'FAIL', 'TIMEOUT', 'SKIPPED', 'BLOCKED', 'CRASH') { Add-TimingSample $history $key $state 999 }
    Check (-not (Save-TestHistory $history)) 'only successful runs count'
    foreach ($index in 1..12) { Add-TimingSample $history $key 'PASS' $index }
    $null = Save-TestHistory $history
    Check ((New-TestHistory $path).Suites[$key].Count -eq 8) 'the number of samples is bounded'
    foreach ($bad in '', '{ not json', '[1,2]', '{"schema":1,"suites":7}', '{"schema":1,"suites":{"linux|tsr-a":[{"seconds":"x"},null]}}', ([string][char]0 * 50)) {
        Write-Text $path $bad
        $history = New-TestHistory $path
        Check ($null -eq (Get-DurationEstimate $history $key)) "a damaged file is no history: $bad"
        Add-TimingSample $history $key 'PASS' 5
        Check ((Save-TestHistory $history) -and (Get-DurationEstimate (New-TestHistory $path) $key) -eq 5) 'and is replaced'
    }
    Write-Text $path '{"schema":99,"suites":{}}'
    $history = New-TestHistory $path
    Add-TimingSample $history $key 'PASS' 5
    Check (-not (Save-TestHistory $history) -and [IO.File]::ReadAllText($path).Contains('99')) 'the file of a newer version is left alone'
}

# The matrix of what a run proved, build by build.
function New-CoverageResult([string]$Name, [string]$State, [string[]]$Coverage = @(), [string[]]$Notes = @(), [string]$Platform = 'Windows', [string]$Run = 'run_002') {
    ConvertTo-CoverageResult ([pscustomobject]@{ Row = $Platform; Platform = $Platform; Name = $Name; State = $State; Reason = "why $Name"; Notes = $Notes; Coverage = $Coverage; Run = $(if ($Run -eq 'run_002') { '' } else { $Run }) }) 'run_002'
}
# A run as they were before results.jsonl: only a summary, and sources without contents. $Tests: platform, name, state, coverage.
function Write-PastRun([string]$Tree, [int]$Number, [object[]]$Tests) {
    $folder = Join-Path $Tree ('build\logs\validation\run_{0:000}' -f $Number)
    $rows = @(foreach ($test in $Tests) { @{ platform = $test[0]; group = $test[0]; kind = 'test'; name = $test[1]; state = $test[2]; run = $test[3]; reason = ''; seconds = 2; checks = 7; notes = @('note: of an old run'); coverage = @('F | CUSA19610-1.00'); by_scenario = $true } })
    Write-LabText (Join-Path $folder 'summary.json') (ConvertTo-Json @{ result = 'FAIL'; info = @{ Scope = 'Another group' }; tests = $rows } -Depth 6)
    Write-LabText (Join-Path $folder 'sources.txt') ((@(Get-MirroredFiles $Tree) -join "`n") + "`n")
}
function Test-Coverage {
    $expected = @(Get-ExpectedCoverage)
    $cheats = @([regex]::Matches([IO.File]::ReadAllText((Join-Path $root 'src\cheats.c')), '(?m)^    \{CHEAT_\w+, (?:"\w+"|NULL), "([^"]+)"') | ForEach-Object { $_.Groups[1].Value })
    Check ($cheats.Count -eq 11 -and "$cheats" -ceq "$script:CoverageCheats") "the matrix has the eleven cheats of the program: $($cheats -join ', ')"
    $builds = @([regex]::Matches([IO.File]::ReadAllText((Join-Path $tools 'release-inputs.ps1')), "'(CUSA\d+-[\d.]+)'") | ForEach-Object { $_.Groups[1].Value })
    Check ($builds.Count -eq 9 -and "$builds" -ceq "$(@($script:CoverageBuilds.Keys))") 'and the nine builds of a release'
    Check (@($expected | Where-Object { $_.Area -eq 'Cheats' -and $_.Builds.Count -eq 9 }).Count -eq 11) 'every cheat is owed in every build'
    Check (@($expected | Group-Object Feature | Where-Object { $_.Count -ne 1 }).Count -eq 0) 'no row is there twice'
    foreach ($build in $builds) { Check (@($expected | Where-Object { $_.Feature -like 'Portuguese (Brazil) in place of *: texts*' -and $_.Builds -contains $build }).Count -ge 1) "the translation is owed in $build" }

    $row = @([pscustomobject]@{ Area = 'A'; Feature = 'F'; Program = 'p'; Builds = @('CUSA19610-1.00', 'CUSA18093-1.00'); Platforms = @('Windows', 'Linux') })
    foreach ($case in @(
            @('PASS', @('F | CUSA19610-1.00', 'F | CUSA18093-1.00'), @(), 'PASS PASS'), @('PASS', @('F | CUSA19610-1.00'), @(), 'PASS GAP'), @('PARTIAL', @('F | CUSA19610-1.00'), @('skipped: Asia'), 'PASS SKIPPED'),
            @('PASS', @('F | CUSA19610-1.00'), @('filtered: 3 left out'), 'PASS NOT RUN'), @('FAIL', @('F | CUSA19610-1.00'), @(), 'PASS FAIL'), @('CRASH', @('F | CUSA19610-1.00'), @(), 'FAIL FAIL'), @('TIMEOUT', @('F | CUSA19610-1.00'), @(), 'FAIL FAIL'),
            @('SKIPPED', @(), @(), 'SKIPPED SKIPPED'), @('BLOCKED', @(), @(), 'BLOCKED BLOCKED'), @('WAITING', @(), @(), 'NOT RUN NOT RUN'), @('INTERRUPTED', @('F | CUSA19610-1.00'), @(), 'NOT RUN NOT RUN'))) {
        $matrix = @(Get-CoverageMatrix @(New-CoverageResult 'p' $case[0] $case[1] $case[2]) $row)
        Check ($matrix.Count -eq 1 -and "$(@($matrix[0].Cells.Values))" -ceq $case[3]) "$($case[0]) with $($case[1].Count) cells is $($case[3]), not $(@($matrix[0].Cells.Values))"
    }
    $row[0].Platforms = @('Windows')
    Check (@(Get-CoverageMatrix @((New-CoverageResult 'p' 'PASS'), (New-CoverageResult 'p' 'PASS' @() @() 'Linux')) $row).Count -eq 1) 'what a platform does not have is not owed there'
    $results = @((New-CoverageResult 'p' 'PASS' @('F | CUSA19610-1.00')), (New-CoverageResult 'q' 'FAIL' @() @() 'Linux' 'run_001'))
    $text = @(Get-CoverageReport 'title' $results @(Get-CoverageMatrix $results $row)) -join "`n"
    Check ($text.Contains('| F | Windows | PASS | - | - | - | - | - | - | - | GAP | p |') -and $text.Contains('| q | Linux | FAIL | why q | run_001 |') -and $text.Contains('Results of run_001, run_002.')) "the report: $text"

    # Only a scenario that passed, in a program that reached its end, proves anything beside a failure.
    $said = 'coverage: F | CUSA19610-1.00', 'start   01 one', 'coverage: F | CUSA19610-1.01', 'ok      01 one (4)', 'start   02 two', 'coverage: F | CUSA19610-1.02', 'failed  02 two (3)', 'start   03 three', 'coverage: F | CUSA18093-1.00', 'not run 03 three (0)'
    foreach ($case in @(@('PASS', '0', @(), 4), @('PARTIAL', '0', @(), 4), @('FAIL', '1', @(), 1), @('FAIL', '3', @(), 0), @('CRASH', '139', @(), 0), @('TIMEOUT', '1', @(), 0), @('FAIL', '1', @('start   04 four', 'coverage: F | CUSA19620-1.00'), 0))) {
        $unit = New-ProgressUnit 'Windows' 'Windows' 'test' 'p'
        foreach ($line in $said + $case[2]) { Add-ValidationCoverage $unit $line }
        $unit.State = $case[0]; $unit.Code = $case[1]
        Limit-ValidationCoverage $unit
        Check ($unit.Coverage.Count -eq $case[3] -and ($case[3] -ne 1 -or $unit.Coverage[0] -ceq 'F | CUSA19610-1.01')) "$($case[0]) with exit code $($case[1]) keeps $($case[3]) cells, not $($unit.Coverage -join ', ')"
    }

    $kept = [pscustomobject]@{ kept = @([pscustomobject]@{ Row = 'Windows'; Name = 'k'; State = 'PASS'; Run = 'run_001' }); pending = @([pscustomobject]@{ Row = 'Linux'; Name = 'o'; Why = 'FAIL in run_001' }); reviewed = @([pscustomobject]@{ file = 'src/a.c'; sha256 = 'x'; why = 'Only a message.'; tests = @() }) }
    $text = @(Get-KeptReport $kept) -join "`n"
    Check ($text.Contains('Kept from earlier runs: 1 (1 PASS)') -and $text.Contains('- Windows | k: PASS of run_001') -and $text.Contains('- Linux | o: FAIL in run_001') -and $text.Contains('- src/a.c: Only a message. Repeats: nothing.')) "what was kept and repeated is told: $text"
    Check (-not @(Get-KeptReport $null).Count) 'and nothing of it by a run that found no history'
    Check ((Get-CellState (New-CoverageResult 'p' 'OUTDATED' @('F | CUSA19610-1.00')) 'F | CUSA19610-1.00') -eq 'NOT RUN') 'an outdated result proves nothing'
}

# --- what is kept of earlier runs

$script:image = 'tsr-save-image-tests'
$script:thumb = 'tsr-save-thumbnail-tests'

function New-PastResult([string]$State, [string]$Only = '') { @{ State = $State; Only = $Only } }
function Test-Resolution {
    $case = {
        param([object[]]$Runs, [string]$Only = '', [string]$Changed = '')
        $made = @(for ($i = 0; $i -lt $Runs.Count; $i++) {
            $results = @{}
            if ($Runs[$i]) { $results['Windows|a'] = [pscustomobject]@{ State = $Runs[$i].State; Only = $Runs[$i].Only; Run = "run_$($Runs.Count - $i)"; Name = 'a'; Platform = 'Windows' } }
            [pscustomobject]@{ Run = "run_$($Runs.Count - $i)"; Results = $results }
        })
        $found = Resolve-EarlierResult $made $platform 'a' $Only { param($result, $run) if ($Changed) { "$Changed changed" } }
        "$(if ($found.Keep) { "keeps $($found.Run)" } else { $found.Why })"
    }
    $platform = 'Windows'
    $pass, $fail, $stopped = (New-PastResult 'PASS'), (New-PastResult 'FAIL'), (New-PastResult 'INTERRUPTED')
    foreach ($one in @(
            @(@(, $pass), 'keeps run_1', 'a success'), @(@($fail, $pass), 'FAIL in run_2', 'a success before a failure hides nothing'), @(@($pass, $fail), 'keeps run_2', 'a success after a failure'),
            @(@($stopped, $pass), 'keeps run_1', 'an interruption takes nothing away'), @(@($stopped, $fail, $pass), 'FAIL in run_2', 'nor does it hide a failure'), @(@($null, $pass), 'keeps run_1', 'a run of other tests lies between'),
            @(@(, $stopped), 'INTERRUPTED in run_1', 'only interrupted'), @(@(, $null), 'never ran to its end', 'never ran'), @(@(, (New-PastResult 'PARTIAL')), 'keeps run_1', 'a part that cannot run here'),
            @(@((New-PastResult 'CRASH'), $pass), 'CRASH in run_2', 'a crash'), @(@((New-PastResult 'TIMEOUT'), $pass), 'TIMEOUT in run_2', 'a time limit'), @(@((New-PastResult 'BLOCKED'), $pass), 'keeps run_1', 'a platform that was away'),
            @(@((New-PastResult 'PASS' 'a=1'), $pass), 'keeps run_1', 'a part of the scenarios is not the whole'), @(@((New-PastResult 'PASS' 'a=1'), $fail), 'FAIL in run_1', 'nor a way around its failure'))) {
        $told = & $case $one[0]
        Check ($told -ceq $one[1]) "$($one[2]): $told"
    }
    Check ((& $case @(, $pass) '' 'src/a.c') -ceq 'PASS in run_1, and since then: src/a.c changed') 'a changed source makes a success old, and says which'
    Check ((& $case @(, $pass) 'a=1,2') -ceq 'keeps run_1' -and (& $case @(, (New-PastResult 'PASS' 'a=1,2,3')) 'a=3,1') -ceq 'keeps run_1' -and (& $case @(, (New-PastResult 'PASS' 'a=1')) 'a=1,2') -cne 'keeps run_1') 'the whole answers for a part, a part for a smaller one and never for more'
    $platform = 'Linux'
    Check ((& $case @(, $pass)) -ceq 'never ran to its end') 'Windows proves nothing for Linux'
}

# A made-up checkout: which tests each change reaches, by what the build says the programs are made of.
function Test-Reach {
    $tree = New-Tree 'reach' @($image, $thumb)
    $graphOf = { Read-BuildGraph $tree @($image, $thumb) (Join-Path $tree 'build\cmake\clang64\build.ninja') (Join-Path $tree 'data\deps.txt') { Join-Path $tree 'data\symbols.txt' } }
    $graph = & $graphOf
    $recipes = $graph.Recipes
    $names = $image, $thumb, 'worker-script', 'testrunner-format', 'nobody-listed'
    $reach = { param([string]$File, $With = $graph, [hashtable]$Then = $recipes) @((Get-ReachedTests @($File) $names $With $tree @{} $Then).Keys | Sort-Object) -join ' ' }
    foreach ($one in @(
            @("src/$image.cpp", "nobody-listed $image"), @("tests/$thumb.cpp", "nobody-listed $thumb"), @('src/shared.h', "nobody-listed $image $thumb"), @('docs/READ.md', 'nobody-listed'), @('README.md', 'nobody-listed'),
            @('tools/_progress.ps1', 'nobody-listed testrunner-format'), @('tools/_scheduler.ps1', 'nobody-listed testrunner-format'), @('tools/_test_native.cs', 'nobody-listed testrunner-format'), @('server/a.js', 'nobody-listed worker-script'),
            @('CMakeLists.txt', 'nobody-listed'), @('src/in_no_program.cpp', 'nobody-listed'), @('src/of_no_known_kind.xyz', "nobody-listed $image $thumb"))) {
        $told = & $reach $one[0]
        Check ($told -ceq $one[1]) "$($one[0]) reaches: $told"
    }
    Check ((& $reach 'src/a.cpp' $null) -ceq "nobody-listed $image $thumb") 'without the build''s own list a source reaches every program'
    Check ((& $reach 'CMakeLists.txt' $graph @{}) -ceq "nobody-listed $image $thumb") 'and so does a build file when nobody knows how they were built'
    $path = Join-Path $tree 'build\cmake\clang64\build.ninja'
    Write-LabText $path ([IO.File]::ReadAllText($path) -replace "(?m)(^build a_${image}\.o: .*\n  FLAGS = )-O2", '$1-O3')
    Check ((& $reach 'CMakeLists.txt' (& $graphOf)) -ceq "nobody-listed $image") 'a build file reaches the one program whose options changed'
    Write-LabText (Join-Path $tree "tests\$thumb.cpp") 'Source("docs/READ.md"); Python("tests/b.py");'
    Check ((& $reach 'docs/READ.md') -ceq "nobody-listed $thumb" -and (& $reach 'tools/tool.py') -ceq "nobody-listed $thumb") 'a document or script reaches the program that reads it'
    $was = [pscustomobject]@{ Stamp = '1 1'; Hash = '' }
    $files = 'third_party/x/obj/Debug/a.stamp', 'third_party/x/.git/index', 'src/objects/a.c'
    Check ("$(Get-ChangedSources @{} @{ $files[0] = $was; $files[1] = $was; $files[2] = $was })" -ceq $files[2]) 'what an editor or Git writes beside the sources changes nothing'
    Test-Reviewed $tree $graph $names
}

# What somebody reviewed holds for one content of the file and one run.
function Test-Reviewed([string]$Tree, $Graph, [string[]]$Names) {
    $list = Join-Path $Tree 'tools\reviewed-changes.json'
    $then = ConvertFrom-SourceList @(Get-SourceList $Tree)
    Write-LabText (Join-Path $Tree 'src\shared.h') 'reviewed'
    $sha = (Get-FileHash -LiteralPath (Join-Path $Tree 'src\shared.h') -Algorithm SHA256).Hash.ToLowerInvariant()
    $still = {
        param([object[]]$Tests, [string]$Run = 'run_002')
        Write-LabText $list (ConvertTo-Json @{ references = @(@{ run = $Run; changes = @(@{ file = 'src/shared.h'; sha256 = $sha; tests = $Tests; why = 'made up' }) }) } -Depth 6)
        $now = ConvertFrom-SourceList @(Get-SourceList $Tree)
        @((Get-ReachedByReview @(Get-ChangedSources $then $now) $Names $Graph $Tree @(Get-ReviewedChanges $Tree 'run_002' $now) @{} $Graph.Recipes).Keys | Sort-Object) -join ' '
    }
    $all = "nobody-listed $image $thumb"
    foreach ($one in @(@(@(), ''), @(@($thumb), $thumb), @(@('programs'), "$image $thumb"))) { $told = & $still $one[0]; Check ($told -ceq $one[1]) "reviewed as '$($one[0])' it reaches: $told" }
    $there = @{ references = @(@{ run = 'run_002'; changes = @(@{ file = 'src/shared.h'; sha256 = $sha; tests = @("Linux|$image", $thumb); why = 'made up' }) }) }
    Write-LabText $list (ConvertTo-Json $there -Depth 6)
    $now = ConvertFrom-SourceList @(Get-SourceList $Tree)
    foreach ($one in @('Linux', "$image $thumb"), @('Windows', $thumb)) {
        $told = @((Get-ReachedByReview @(Get-ChangedSources $then $now) $Names $Graph $Tree @(Get-ReviewedChanges $Tree 'run_002' $now) @{} $Graph.Recipes $one[0]).Keys | Sort-Object) -join ' '
        Check ($told -ceq $one[1]) "reviewed as of Linux alone, on $($one[0]) it reaches: $told"
    }
    Check ((& $still @() 'run_001') -ceq $all) 'counterproof: a review of another run says nothing'
    Write-LabText (Join-Path $Tree 'src\shared.h') 'changed once more'
    Check ((& $still @()) -ceq $all) 'counterproof: nor of another content of the file'
}

function Test-Handover {
    $repo = Join-Path $work 'handed'
    $plan = { param([string[]]$Keep) foreach ($pair in @('Windows', 'tsr-ultrawide-title-tests'), @('Linux', 'tsr-ultrawide-title-tests'), @('Windows', 'ultrawide-title-proof')) { [pscustomobject]@{ Keep = $(if ($Keep -contains "$($pair[0])|$($pair[1])") { 'kept' }); State = ''; Why = ''; Run = 'run_001'; Entry = [pscustomobject]@{ Platform = $pair[0]; Target = $pair[1] } } } }
    $left = { param([string[]]$Keep) $all = @(& $plan $Keep); Add-HandoverTests $all $repo @{ run_001 = [datetime]::UtcNow.AddHours(-1) }; @($all | Where-Object { -not $_.Keep } | ForEach-Object { "$($_.Entry.Platform)|$($_.Entry.Target)" }) -join ' ' }
    $w, $l, $proof = 'Windows|tsr-ultrawide-title-tests', 'Linux|tsr-ultrawide-title-tests', 'Windows|ultrawide-title-proof'
    Check ((& $left @($w, $l, $proof)) -ceq '') 'a proof that holds needs nothing'
    Check ((& $left @($w, $proof)) -ceq "$w $l $proof") 'a proof is repeated with what it reads, and so is what wrote files that are gone'
    Write-LabText (Join-Path $repo 'build\ultrawide-title\windows\one\frame.txt') 'frame'
    Check ((& $left @($w, $l)) -ceq "$l $proof") 'but nothing whose files are still there'
}

function Test-Recovery {
    Test-Resolution
    Test-Reach
    Test-Handover
    Test-Continuation
    Test-Migration
}

# One checkout, run after run.
function Test-Continuation {
    $tree = New-Tree 'goes on' @($image, $thumb, 'tsr-savedata-tests', 'tsr-savedata-param-tests')
    Write-LabText (Join-Path $tree 'build\cmake\clang64\kept.obj') 'built before'
    $all = "linux-$image linux-$thumb windows-$image windows-$thumb"
    $sorted = { param([string[]]$Names) [Array]::Sort($Names, [StringComparer]::Ordinal); $Names -join ' ' }
    $did = { & $sorted @(Get-LabRuns $tree) }
    $log = { param([int]$Number) Read-RunFile $tree 'validation.log' ('run_{0:000}' -f $Number) }

    Set-Program $tree "$image.windows" @('exit -1073741819')
    Set-Program $tree "$thumb.linux" @('hang')
    $end = Invoke-Lab $tree '-Issue 7 -TimeoutSeconds 3'
    Check ($end.Code -eq 1 -and (& $did) -ceq $all -and $end.Out -match "CRASH  Windows \| $image" -and $end.Out -match "TIMEOUT  Linux \| $thumb") "first everything runs: $($end.Out) $($end.Err)"

    Set-Program $tree "$image.windows" @()
    Set-Program $tree "$thumb.linux" @()
    $end = Invoke-Lab $tree '-Issue 7 -TimeoutSeconds 3'
    Check ($end.Code -eq 0 -and (& $did) -ceq "linux-$thumb windows-$image") "the same command repeats the crash and the time limit alone: $(& $did) $($end.Out)"
    Check ($end.Out -match 'PASS 4/4 \| 0 failures \| 2 from earlier runs' -and (& $log 2).Contains("  Windows | ${image}: CRASH in run_001") -and (& $log 2).Contains("  Linux | ${image}: PASS of run_001")) 'and tells of each why, or where it is from'

    $quiet = { -not @(Get-LabRuns $tree).Count -and -not @(Get-LabLines $tree 'calls.txt' | Where-Object { $_ -match ' -j |^order |--serve' }).Count }
    foreach ($options in '-Issue 7', "-Group SaveData -Filter $image", "-All -Filter $image,$thumb", '-Issue 7 -Failed -Platform Linux') {
        $end = Invoke-Lab $tree $options
        Check ($end.Code -eq 0 -and (& $quiet) -and $end.Out -match '(?m)^PASS (\d)/\1 \| 0 failures \| \1 from earlier runs') "$options has nothing left to do and builds nothing: $($end.Out)"
        Check-LastLine $options $end.Out $tree "run_$('{0:000}' -f @(Get-ChildItem -LiteralPath (Join-Path $tree 'build\logs\validation') -Directory -Filter 'run_*').Count)"
    }

    [IO.File]::AppendAllText((Join-Path $tree 'tools\_progress.ps1'), "`n# another comment`n")
    Write-LabText (Join-Path $tree 'docs\READ.md') 'other words'
    $end = Invoke-Lab $tree '-Issue 7'
    Check ($end.Code -eq 0 -and (& $quiet)) "a change of the runner or of a document repeats no program: $(& $did)"
    Write-LabText (Join-Path $tree "src\$image.cpp") 'another text'
    $end = Invoke-Lab $tree '-Group SaveData'
    Check ($end.Code -eq 0 -and (& $did) -ceq (& $sorted @(foreach ($side in 'linux', 'windows') { foreach ($name in $image, 'tsr-savedata-tests', 'tsr-savedata-param-tests') { "$side-$name" } }))) "a change of a source repeats what is made of it, in any group: $(& $did)"
    Check ((& $log 8).Contains("${image}: PASS in run_002, and since then: src/$image.cpp changed")) 'and names the file'

    # The terminal is closed while the second of two programs runs.
    Set-Program $tree "$image.windows" @('flag started.txt', 'child 60000', 'hang')
    Clear-LabData $tree
    $run = Start-Lab $tree '-Issue 7 -Platform Windows -Force'
    $results = Get-RunFile $tree 'results.jsonl' 'run_009'
    $there = $false
    for ($i = 0; $i -lt 600 -and -not $there -and -not $run.Process.HasExited; $i++) {
        Start-Sleep -Milliseconds 100
        $there = (Test-Path -LiteralPath (Join-Path $tree 'data\started.txt')) -and (Test-Path -LiteralPath $results) -and (Get-Item -LiteralPath $results).Length -gt 0
    }
    Check $there 'the result of the first is on the disk while the second still runs'
    $second = Wait-Run (Start-Lab $tree '-Issue 7')
    Check ($second.Code -eq 1 -and $second.Out -match 'another run of these tests is going on' -and $second.Out -match "Log: .*run_009\\validation\.log\r\n$") "a second run beside it is refused: $($second.Out)"
    $run.Process.Kill()
    $null = $run.Process.WaitForExit(5000)
    Start-Sleep -Seconds 2
    $left = @(Get-Process -ErrorAction SilentlyContinue | Where-Object { "$($_.Path)".StartsWith($tree, [StringComparison]::OrdinalIgnoreCase) })
    Check (-not $left.Count) "nothing of the run is left: $(@($left | ForEach-Object { $_.Name }) -join ', ')"

    # A failure after a success, and then one more interruption: the old success must not come back.
    Set-Program $tree "$image.windows" @('exit 5')
    $end = Invoke-Lab $tree '-Issue 7 -Force -Platform Windows'
    Check ($end.Code -eq 1 -and (& $did) -ceq "windows-$image windows-$thumb") "-Force repeats what is asked for whatever is known: $(& $did)"
    Check ([IO.File]::ReadAllText((Join-Path $tree 'build\cmake\clang64\kept.obj')) -ceq 'built before' -and -not @(Get-LabLines $tree 'calls.txt' | Where-Object { $_ -match 'clean|configure' }).Count) 'and cleans and configures nothing'
    Set-Program $tree "$image.windows" @()
    $cut = Get-RunFile $tree 'results.jsonl' 'run_010'
    [IO.File]::AppendAllText($cut, '{"platform":"Windows","name":"tsr-save-thu')
    Write-LabText (Get-RunFile $tree 'summary.json' 'run_010') '{ cut'
    Write-LabText (Get-RunFile $tree 'summary.json' 'run_011') 'garbage'
    Write-LabText (Get-RunFile $tree 'sources.txt' 'run_011') ''
    Write-LabText (Join-Path $tree 'build\test-history\use.json') '[{'
    Write-LabText (Join-Path $tree 'build\test-history\timings.json') '{'
    $end = Invoke-Lab $tree '-Issue 7'
    Check ($end.Code -eq 0 -and (& $did) -ceq "windows-$image") "damaged files cost no result, and a failure stays one until it passes: $(& $did) $($end.Out)"
    Check ((& $log 12).Contains('History: run_010: 1 damaged line(s) left out') -and (& $log 12).Contains("${image}: FAIL in run_010")) 'and are told'
}

# The runs from before results.jsonl, with their summary alone.
function Test-Migration {
    $tree = New-Tree 'migrates' @($image, $thumb)
    Write-PastRun $tree 101 @(@('Windows', $image, 'FAIL', ''), @('Windows', $thumb, 'PASS', ''), @('Linux', $image, 'PASS', ''), @('Linux', $thumb, 'FAIL', ''))
    Write-PastRun $tree 102 @(@('Windows', $image, 'PASS', ''), @('Linux', $image, 'INTERRUPTED', ''), @('Linux', $thumb, 'NOT RUN', ''), @('Windows', $thumb, 'PASS', 'run_101'))
    $end = Invoke-Lab $tree '-Issue 7'
    Check ($end.Code -eq 0 -and (@(Get-LabRuns $tree) -join ' ') -ceq "linux-$thumb") "only what was open is run: $(@(Get-LabRuns $tree) -join ' ') $($end.Out) $($end.Err)"
    $log = Read-RunFile $tree 'validation.log' 'run_103'
    foreach ($line in "Windows | ${image}: PASS of run_102", "Windows | ${thumb}: PASS of run_101", "Linux | ${image}: PASS of run_101", "Linux | ${thumb}: FAIL in run_101") { Check ($log.Contains("  $line")) "it tells: $line" }
    $test = @((Read-RunFile $tree 'summary.json' 'run_103' | ConvertFrom-Json).tests | Where-Object { $_.platform -eq 'Linux' -and $_.name -eq $image })[0]
    Check ($test.state -eq 'PASS' -and $test.run -eq 'run_101' -and $test.checks -eq 7 -and "$($test.coverage)" -eq 'F | CUSA19610-1.00') 'with what the old run proved'
}

# --- limits

function Test-Limits {
    Check ($script:Limits.CompileJobs -eq 4 -and $script:Limits.Programs -eq 2 -and $script:Limits.Heavy -eq 1 -and $script:Limits.Cpu -eq 0.25 -and $script:Limits.Memory -eq 12GB) 'four compilers, two programs, one heavy, a quarter of the processors, 12 GB at most'
    Check (-not $script:Limits.ContainsKey('KeepFree') -and -not $script:Limits.ContainsKey('MemoryWait')) 'no fixed memory has to be free, and no wait gives up before the hour'
    Check ($script:Tiers.light.Memory + $script:Tiers.heavy.Memory -le $script:Limits.Memory -and $script:Tiers.alone.Memory -le $script:Limits.Memory) 'what can run at once fits in the memory of the run'
    Test-Job
    Test-Nesting
    Test-Telemetry
    Test-Room
    Test-Load
    Test-Shortage
}

# Windows itself holds the programs to their limits.
function Test-Job {
    $data = Join-Path $work 'job'
    [void][IO.Directory]::CreateDirectory($data)
    $exe = Join-Path $data 'tsr-made-up.exe'
    Copy-Item -LiteralPath (Join-Path (New-StandIns (Join-Path $work 'stand-ins')) 'ninja.exe') $exe
    $script:standIns = Join-Path $work 'stand-ins'
    $before = $env:FAKE_DATA
    $env:FAKE_DATA = $data
    $run = {
        param([string[]]$Does, [long]$Memory, [double]$Percent)
        [IO.File]::WriteAllText((Join-Path $data 'tsr-made-up.txt'), ($Does -join "`n"))
        $told = $false
        $job = New-LimitedJob $Memory $Percent ([ref]$told)
        $output = Join-Path $data 'out.txt'
        $program = [TsrTest.Work]::Start("`"$exe`"", $data, $output, $job)
        $ended = $program.WaitForExit(60000)
        $use = $job.Usage()
        $code = if ($ended) { $program.ExitCode } else { -999 }
        $program.Dispose()
        $inside = @($job.Members())
        $job.Stop(); $job.Dispose()
        Start-Sleep -Milliseconds 300
        [pscustomobject]@{ Code = $code; Use = $use; Inside = $inside; Told = $told; Alive = @($inside | Where-Object { Get-Process -Id $_ -ErrorAction SilentlyContinue }).Count; Said = [IO.File]::ReadAllText($output) }
    }
    try {
        $end = & $run @('commit 200', 'priority', 'print done') 400MB 50
        Check ($end.Code -eq 0 -and $end.Said -match 'done' -and -not $end.Use.HitMemoryLimit -and $end.Use.PeakMemory -ge 200MB) "a program within its memory: $($end.Said) $($end.Use.PeakMemory)"
        Check ($end.Said -match 'priority BelowNormal') "its priority is below normal: $($end.Said)"
        $end = & $run @('commit 600') 400MB 50
        Check ($end.Code -eq 1 -and $end.Use.HitMemoryLimit -and $end.Use.PeakMemory -le 400MB) "counterproof: one that wants more does not get it, and it is known: $($end.Code) $($end.Use.PeakMemory)"
        $end = & $run @('try 300', 'try 300', 'try 20', 'held') 400MB 50
        $held = if ($end.Said -match 'held (\d+)') { [int]$Matches[1] } else { 0 }
        Check ($end.Code -eq 0 -and $end.Said -match '(?s)given 300.*refused 300.*given 20' -and $held -ge 320 -and $held -le 400 -and $end.Use.HitMemoryLimit -and $end.Use.PeakMemory -ge 320MB -and $end.Use.PeakMemory -le 400MB) "what it has it keeps, what goes past the limit it never gets: $($end.Said) $($end.Use.PeakMemory)"
        $end = & $run @('spin 2000') 400MB 10
        $most = 2 * 2.0 * 0.10 * [Environment]::ProcessorCount
        Check ($end.Told -and $end.Use.CpuSeconds -gt 0 -and $end.Use.CpuSeconds -le [Math]::Max(1.5, $most)) "all processors for two seconds became $($end.Use.CpuSeconds) s of one, at most $most"
        $end = & $run @('child 60000', 'print gone') 400MB 50
        Check ($end.Inside.Count -ge 1 -and $end.Alive -eq 0) "what a program leaves behind ends with its job ($($end.Inside.Count) left, $($end.Alive) alive)"
    } finally { $env:FAKE_DATA = $before }
}

# What a program of a run takes is taken of the run's own job too, through the PowerShell the run starts.
function Test-Nesting {
    $store = 'C:\Program Files\WindowsApps\Microsoft.PowerShell_7.7.1.0_x64__8wekyb3d8bbwe\pwsh.exe'
    $windows = Join-Path $system 'WindowsPowerShell\v1.0\powershell.exe'
    foreach ($one in @($store, $windows), @('C:\Program Files\PowerShell\7\pwsh.exe', 'C:\Program Files\PowerShell\7\pwsh.exe'), @($windows, $windows), @('C:\Program Files\Editor\Code.exe', $windows)) {
        Check ((Get-ValidationShell $one[0]) -eq $one[1]) "started from $($one[0]) a run uses $(Get-ValidationShell $one[0])"
    }
    $data = Join-Path $work 'nested'
    [void][IO.Directory]::CreateDirectory($data)
    $exe = Join-Path $data 'tsr-nested.exe'
    Copy-Item -LiteralPath (Join-Path $script:standIns 'ninja.exe') $exe
    Write-Text (Join-Path $data 'tsr-nested.txt') "try 200`nspin 2000`ntry 400`ntry 20"
    $file = Join-Path $data 'inner.ps1'
    Write-Script $file (". '$($tools.Replace("'", "''"))\_validation.ps1'`nImport-TestNative`n`$env:FAKE_DATA = '$($data.Replace("'", "''"))'`n" +
        "`$job = New-ProgramJob 2GB`n`$null = `$job.LimitCpu(100)`n`$program = [TsrTest.Work]::Start('`"$($exe.Replace("'", "''"))`"', `$env:FAKE_DATA, `"`$env:FAKE_DATA\out.txt`", `$job)`n" +
        "`$ended = `$program.WaitForExit(60000)`n`"inner `$ended `$(`$job.Usage().CpuSeconds.ToString([cultureinfo]::InvariantCulture))`"`n`$program.Dispose(); `$job.Stop(); `$job.Dispose()")
    $told = $false
    $outer = New-LimitedJob 600MB 10 ([ref]$told)
    try {
        $lines = New-Object Collections.Generic.List[string]
        $clock = [Diagnostics.Stopwatch]::StartNew()
        $null = Invoke-Streamed $shell "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$file`"" 120 { param($line) $lines.Add($line) } $null '' $outer
        $seconds = $clock.Elapsed.TotalSeconds
        $use = $outer.Usage()
    } finally { $outer.Stop(); $outer.Dispose() }
    $output = Join-Path $data 'out.txt'
    $said = if ([IO.File]::Exists($output)) { [IO.File]::ReadAllText($output) } else { '' }
    $spun = if ("$lines" -match 'inner True ([\d.]+)') { [double]::Parse($Matches[1], [cultureinfo]::InvariantCulture) } else { -1.0 }
    Check ($use.Started -ge 2 -and $use.PeakMemory -ge 200MB -and $use.PeakMemory -le 600MB) "the program is in the job of the run: $($use.Started) processes, $($use.PeakMemory) bytes; $lines"
    Check ($said -match '(?s)given 200.*refused 400.*given 20' -and $use.HitMemoryLimit) "and the memory of the run holds it, far below its own limit: $said"
    $most = 2.0 * $seconds * 0.10 * [Environment]::ProcessorCount
    Check ($told -and $spun -gt 0 -and $spun -le $use.CpuSeconds + 0.1 -and $use.CpuSeconds -le [Math]::Max(3.0, $most)) "so do its processors, with all of its own share: $spun s of $($use.CpuSeconds) s, at most $most in $seconds s"
}

# A share of the processors is of whole time, not of whole seconds.
function Test-Telemetry {
    $before = $script:Validation
    try {
        $script:Validation = @{ Time = 12.0; Linux = @{ At = 10.0; Cpu = 1.0; Share = 0.0; Free = 0L; Used = 0L; Processes = 0 } }
        Set-LinuxUse 0 0 1.4 1
        $share = 100 * 0.4 / (2 * [Environment]::ProcessorCount)
        Check ([Math]::Abs($script:Validation.Linux.Share - $share) -lt 1e-6) "0.4 s of a processor in two seconds: $($script:Validation.Linux.Share)%, and it is $share%"
    } finally { $script:Validation = $before }
}

# A schedule that is only looked at: this much memory is available and this runs.
function New-FakeSchedule([double]$Available, [object[]]$Active = @()) {
    $s = [pscustomobject]@{ Active = (New-Object Collections.Generic.List[object]); Linux = $null; Policy = (New-Policy); Clock = [Diagnostics.Stopwatch]::StartNew(); Ran = $true; Pressed = 0; Uses = @{}; Made = @{} }
    Update-Policy $s.Policy ([long]($Available * 1GB)) 0
    foreach ($work in $Active) { if ($work) { $s.Active.Add($work) } }
    return $s
}
function New-FakeWork([string]$Tier, [string]$Kind = 'program', [string]$Platform = 'Windows', [double]$Measured = 0, [double]$Holds = 0) {
    $work = New-Work $Kind $Platform @() 1 $Tier 60 ([long]($Measured * 1GB))
    $work.Reserved = [long]($Holds * 1GB)
    return $work
}

# What may start beside what, without starting anything.
function Test-Room {
    . (Join-Path $tools '_scheduler.ps1')
    foreach ($one in @(@(), 'heavy', $true), @(@(), 'alone', $true), @(@('light'), 'light', $true), @(@('light'), 'heavy', $true), @(@('heavy'), 'light', $true), @(@('heavy'), 'heavy', $false), @(@('light'), 'alone', $false), @(@('alone'), 'light', $false), @(@('light', 'light'), 'light', $false)) {
        $s = New-FakeSchedule 30 @($one[0] | ForEach-Object { New-FakeWork $_ })
        Check ((Test-Slot $s (New-FakeWork $one[1] 'program' 'Linux')) -eq $one[2]) "with much memory, beside '$($one[0])' a $($one[1]) one: $($one[2])"
    }
    $long = New-Work 'program' 'Windows' @() 1 'light' 5000
    $there = New-FakeSchedule 30
    Check (-not (Test-Time $there $long)) 'nothing starts that would not end within the hour'
    $there.Ran = $false
    Check (Test-Time $there $long) 'unless it is the first, which would never start otherwise'
}

# Six programs on both platforms, three of them heavy: what really ran beside what.
function Test-Load {
    $programs = $image, $thumb, 'tsr-mods-ui-tests', 'tsr-feature-parity-tests', 'tsr-text-watch-tests', 'tsr-exit-game-tests'
    $tree = New-Tree 'load' $programs
    foreach ($name in $programs) { Set-Program $tree $name @('sleep 1500', 'print 3 checks') }
    $end = Invoke-Lab $tree "-Filter $($programs -join ',')" @{ FAKE_BUILD_MS = '1500' }
    Check ($end.Code -eq 0 -and @(Get-LabRuns $tree).Count -eq 12) "twelve programs run: $($end.Out) $($end.Err)"
    Check ((Get-LabMost $tree) -eq 2) "two things at once and never more, of both platforms and with their builds: $(Get-LabMost $tree)"
    Check ((Get-LabMost $tree 'build$|mods-ui|feature-parity|text-watch') -eq 1) "never two builds, two heavy tests or one of each: $(Get-LabMost $tree 'build$|mods-ui|feature-parity|text-watch')"
    $builds = @(Get-LabLines $tree 'calls.txt' | Where-Object { $_ -match '^ninja .* -k 0' })
    Check ($builds.Count -eq 1 -and $builds[0] -match ' -j 4 ' -and @(Get-LabLines $tree 'calls.txt' | Where-Object { $_ -match '^wsl .*TSR_COMPILE_JOBS=4 .*TSR_RUN_MEGABYTES=12288 .*--serve' }).Count -eq 1) "four compilers on each: $($builds -join '; ')"
    $log = Read-RunFile $tree 'validation.log'
    foreach ($text in 'Limits: 4 compilers, 2 programs, 1 heavy; processors 25% (enforced)', 'memory 12 GB (enforced)', 'Linux limits: made up', 'RESOURCES processors ', '(limit 25%)', '(limit 12 GB; Windows peak ') { Check ($log.Contains($text)) "validation.log has '$text'" }
    Check ($log -match 'largest \(name, process, MB\): \w+ \d+ \d+') 'and the largest processes'
}

# Too little memory, for a program and for the run, and a run whose time is over.
function Test-Shortage {
    $small = @{ '_resources.ps1' = @('light = @{ Memory = 4GB', 'light = @{ Memory = 150MB', 'heavy = @{ Memory = 8GB', 'heavy = @{ Memory = 400MB', 'alone = @{ Memory = 12GB', 'alone = @{ Memory = 600MB') }
    $tree = New-Tree 'grows' @($image, $thumb) $small
    Set-Program $tree $image @('commit 220', 'print 1 checks')
    Set-Program $tree $thumb @('commit 900')
    $end = Invoke-Lab $tree '-Issue 7 -Platform Windows'
    $runs = @(Get-LabRuns $tree)
    Check ($end.Code -eq 1 -and @($runs -eq "windows-$image").Count -eq 2 -and @($runs -eq "windows-$thumb").Count -eq 3 -and $end.Out -match "FAIL  Windows \| ${thumb}: .*reached its memory limit" -and $end.Out -match 'FAIL 1/2') "a program that needs more gets it, up to a limit: $($runs -join ' ') $($end.Out)"
    $end = Invoke-Lab $tree '-Issue 7 -Platform Windows'
    Check ($end.Code -eq 1 -and (@(Get-LabRuns $tree) -join ' ') -ceq "windows-$thumb") "the next run knows, and starts it once with more than it had: $(@(Get-LabRuns $tree) -join ' ') $($end.Out)"

    $tree = New-Tree 'full' @($image, $thumb)
    Write-LabText (Join-Path $tree 'data\free') '0.1'
    $end = Invoke-WaitingLab $tree '-Issue 7'
    Check ($end.Waited -and (Read-RunFile $tree 'validation.log') -match 'Waiting for memory: .*needs \d+\.\d GB available to run by itself, and there are 0\.1 GB.*most is held by \S+ \d' -and $end.Code -eq 3 -and -not @(Get-LabRuns $tree).Count -and $end.Out -match 'it was waiting: ' -and $end.Out -match '4 test\(s\) are left; the same command goes on with them') "without memory nothing starts, it says why and who has it: $($end.Out)"
    Check-LastLine 'full' $end.Out $tree
    Remove-Item -LiteralPath (Join-Path $tree 'data\free')
    $end = Invoke-Lab $tree '-Issue 7'
    Check ($end.Code -eq 0 -and @(Get-LabRuns $tree).Count -eq 4) "the same command then does it all: $($end.Out)"

    $tree = New-Tree 'hour' @($image, $thumb) @{ '_resources.ps1' = @('Programs = 2;', 'Programs = 1;') }
    foreach ($name in $image, $thumb) { Set-Program $tree $name @('set clock 3601', 'print 1 checks') }
    $end = Invoke-Lab $tree '-Issue 7'
    $first = @(Get-LabRuns $tree)
    Check ($end.Code -eq 3 -and $first.Count -eq 1 -and $end.Out -match 'the run reached its 60 minutes' -and $end.Out -match 'PARTIAL 1/4' -and $end.Out -match '3 test\(s\) are left; the same command goes on with them' -and $end.Out -match 'NOT RUN  (Windows|Linux) tsr-') "at the end of its time it stops and names the rest: $($first -join ' ') $($end.Out)"
    foreach ($name in $image, $thumb) { Set-Program $tree $name @() }
    $end = Invoke-Lab $tree '-Issue 7'
    $rest = @(Get-LabRuns $tree)
    Check ($end.Code -eq 0 -and $rest.Count -eq 3 -and @($first + $rest | Select-Object -Unique).Count -eq 4 -and $end.Out -match 'PASS 4/4 \| 0 failures \| 1 from earlier runs') "the same command runs exactly those and keeps the first: $($rest -join ' ') $($end.Out)"
}

# --- what a run does with the memory there is

function Test-Adaptive {
    . (Join-Path $tools '_scheduler.ps1')
    Test-Budgets
    Test-Rises
    Test-Grants
    Test-Alone
    Test-Measures
    Test-Together
    Test-Processors
    Test-Pressure
    Test-Run103
    Test-Changes
    Test-Waits
    Test-LastHeavy
    Test-Outgrown
    Test-Told
    Test-ShortBuilds
    Test-Wsl
}

# UbuntuBuild as a run asks it, from Windows PowerShell, with a stand-in that is a program like wsl.exe.
function Test-Wsl {
    . (Join-Path $tools '_issue_tests.ps1')
    function Show-Line([string]$Line) { }
    function Send-Info([string]$Name, [string]$Text) { }
    $folder = Join-Path $work ('wsl Se{0}{1}o {2}{3}' -f [char]0xE7, [char]0xE3, [char]0x65E5, [char]0x672C)
    if (-not $script:standIns) { $script:standIns = New-StandIns (Join-Path $work 'stand-ins') }
    [void][IO.Directory]::CreateDirectory($folder)
    $wsl = Join-Path $folder 'wsl.exe'
    Copy-Item -LiteralPath (Join-Path $script:standIns 'wsl.exe') $wsl
    $before = @{}
    foreach ($name in 'FAKE_DATA', 'FAKE_DISTRO', 'FAKE_RELEASE') { $before[$name] = [Environment]::GetEnvironmentVariable($name) }
    try {
        $env:FAKE_DATA = $folder
        foreach ($one in @('UbuntuBuild', 'Linux x86_64 20.04', ''), @('UbuntuBuild', 'Linux x86_64 22.04', '(Linux x86_64 22.04)'), @('UbuntuBuild', 'Linux aarch64 20.04', '(Linux aarch64 20.04)'), @('none', '', 'There is no distribution')) {
            $env:FAKE_DISTRO, $env:FAKE_RELEASE, $expected = $one
            $told = "$(Get-LinuxProblem $wsl)"
            Check $(if ($expected) { $told.Contains('is not a usable Ubuntu 20.04') -and $told.Contains($expected) } else { -not $told }) "distribution '$($env:FAKE_DISTRO)' with '$($env:FAKE_RELEASE)': expected '$expected', found '$told'"
        }
        $env:FAKE_DISTRO = $env:FAKE_RELEASE = $null
        $said = "$(& $wsl -d UbuntuBuild --exec /bin/sh -c '. /etc/os-release; echo "$(uname -sm) $VERSION_ID"')"
        Check ($PSVersionTable.PSVersion.Major -ge 6 -or $LASTEXITCODE -eq 2) "counterproof: a script with quotes does not arrive whole from Windows PowerShell: exit $LASTEXITCODE, $said"
        # The release asks the same in its own script.
        $ast = [Management.Automation.Language.Parser]::ParseFile((Join-Path $tools 'package-release.ps1'), [ref]$null, [ref]$null)
        $asked = @($ast.FindAll({ param($node) $node -is [Management.Automation.Language.StringConstantExpressionAst] -and $node.Value -like '. /etc/os-release*' }, $true))
        $said = if ($asked.Count -eq 1) { "$(& $wsl -d UbuntuBuild --exec /bin/sh -c $asked[0].Value)" }
        Check ($said -ceq 'Linux x86_64 20.04') "the script of the release arrives whole: $($asked.Count) found, said '$said'"
        $path = Join-Path $folder ('a b {0} {1}' -f [char]0xE9, [char]0x65E5)
        foreach ($given in $path, "$path\") {
            $expected = "/win/$($path.Replace('\', '/'))"
            $found = ConvertTo-LinuxPath $wsl $given
            Check ($found -ceq $expected) "a path with spaces and other letters arrives whole: expected '$expected', found '$found'"
        }
    } finally { foreach ($name in $before.Keys) { [Environment]::SetEnvironmentVariable($name, $before[$name]) } }
}

# Available memory, level and budget.
function Test-Budgets {
    foreach ($one in @(80, 4, 12), @(30, 4, 12), @(19, 3, 8), @(15.1, 2, 6), @(11.4, 2, 6), @(8.6, 1, 3), @(6, 1, 3), @(4, 0, 1.5), @(2, 0, 1), @(0.8, 0, 0), @(0, 0, 0)) {
        $s = New-FakeSchedule $one[0]
        Check ($s.Policy.Level -eq $one[1] -and [Math]::Abs($s.Policy.Budget / 1GB - $one[2]) -lt 0.01) "$($one[0]) GB available: level $($s.Policy.Level), budget $($s.Policy.Budget / 1GB) GB"
    }
    $bad = @(for ($gb = 0.0; $gb -le 96; $gb += 0.5) {
        $budget = (New-FakeSchedule $gb).Policy.Budget
        if ($budget -gt 12GB -or ($budget -gt 0 -and $budget -gt $gb * 1GB - [Math]::Max([double]1GB, 0.2 * $gb * 1GB) + 1)) { $gb }
    })
    Check (-not $bad.Count) "never more than 12 GB, and a margin of the available is always left: $bad"

    # Both sides of 2 GiB, where 32 bits end.
    $edge = [long][int]::MaxValue
    foreach ($bytes in ($edge - 1), $edge, ($edge + 1), ($edge + 2)) {
        $s = New-FakeSchedule 0
        Update-Policy $s.Policy $bytes 0
        Check ((Get-WholeBudget $bytes) -eq $bytes - 1GB -and $s.Policy.Budget -eq $bytes - 1GB -and (Get-Room $s) -eq $bytes - 1GB - 256MB) "$bytes bytes available: budget $($s.Policy.Budget), room $(Get-Room $s)"
    }
    foreach ($one in @(2, 1), @(4, 3), @(8, 6.4), @(12, 9.6), @(16, 12), @(24, 12), @(32, 12), @(64, 12), @(80, 12)) {
        $whole = Get-WholeBudget ([long]($one[0] * 1GB))
        Check ($whole -is [long] -and [Math]::Abs($whole / 1GB - $one[1]) -lt 0.01) "all but the margin of $($one[0]) GB: $($whole / 1GB) GB"
    }
}

function Test-Rises {
    $policy = New-Policy
    $at = { param($gb, $now) Update-Policy $policy ([long]($gb * 1GB)) $now; $policy.Level }
    Check ((& $at 15 0) -eq 2 -and (& $at 8 1) -eq 1) 'less memory counts at once'
    Check ((& $at 10.5 2) -eq 1 -and (& $at 10.5 100) -eq 1) 'barely past a level is not enough to go up'
    Check ((& $at 11.5 101) -eq 1 -and (& $at 11.5 120) -eq 1 -and (& $at 11.5 121) -eq 2) 'well past it for a while is'
    $null = & $at 8 130
    $flips = @(for ($now = 131; $now -lt 300; $now += 5) { & $at $(if ($now % 10 -eq 1) { 11.5 } else { 10.5 }) $now })
    Check (-not @($flips | Where-Object { $_ -ne 1 }).Count) 'memory that comes and goes changes nothing'
    $steps = @(foreach ($now in 400, 420, 421, 441, 442, 462) { & $at 40 $now })
    Check (($steps -join ' ') -ceq '1 2 2 3 3 4') "a large recovery is taken up one level at a time: $($steps -join ' ')"
    Check ((& $at 3 463) -eq 0) 'and given back at once'
}

function Test-Grants {
    $grant = { param($gb, $work) $s = New-FakeSchedule $gb; Get-Grant $work (Get-Room $s $work.Platform) (Get-Compilers $s) }
    foreach ($one in @(30, 4, 8), @(19, 3, 7.5), @(15.1, 2, 5.5), @(8.6, 1, 2.75)) {
        $got = & $grant $one[0] (New-FakeWork 'heavy' 'build')
        Check ($got.Jobs -eq [Math]::Min($one[1], (Get-CompileJobs)) -and ($got.Jobs -lt $one[1] -or [Math]::Abs($got.Memory / 1GB - $one[2]) -lt 0.01)) "a build with $($one[0]) GB available: $($got.Jobs) compiler(s), $($got.Memory / 1GB) GB"
    }
    Check (-not (& $grant 4 (New-FakeWork 'heavy' 'build')) -and (& $grant 4 (New-FakeWork 'light')).Memory -eq 1.25GB) 'under 6 GB a build waits and a light test starts'
    Check ((& $grant 8.6 (New-FakeWork 'heavy')).Memory -eq 2.75GB) 'an unmeasured heavy test fits in 3 GB'
    Check ((& $grant 8.6 (New-FakeWork 'heavy' 'program' 'Windows' 2.1)).Memory -eq 2.75GB) 'one measured to fit does'
    Check ((& $grant 30 (New-FakeWork 'light' 'program' 'Windows' 0.2)).Memory -eq 1GB) 'a small one is not given more than it may need'
    Check (-not (& $grant 19 (New-FakeWork 'alone' 'program' 'Windows' 7.9)) -and (& $grant 30 (New-FakeWork 'alone' 'program' 'Windows' 7.9)).Memory -ge 7.9GB) 'the largest waits for the largest budget'

    $works = @((New-FakeWork 'light' 'program' 'Windows' 0 1))
    Check ((Get-Room (New-FakeSchedule 30 $works)) -eq 12GB - 256MB - 1GB) 'what runs holds its limit against the budget'
    foreach ($gb in 80, 30, 19, 15.1, 11.4, 8.6, 6, 4, 2) {
        $s = New-FakeSchedule $gb
        foreach ($tier in 'heavy', 'light', 'light', 'light', 'alone', 'heavy') {
            $work = New-FakeWork $tier
            if (-not (Test-Slot $s $work)) { continue }
            $got = Get-Grant $work (Get-Room $s) (Get-Compilers $s)
            if ($got) { $work.Reserved = $got.Memory; $s.Active.Add($work) }
        }
        $held = [long]0
        foreach ($one in $s.Active) { $held += $one.Reserved }
        Check ($held -le [Math]::Max(0L, [long]($s.Policy.Budget - 256MB)) -and $s.Active.Count -le $script:Levels[$s.Policy.Level].Programs) "with $gb GB all that runs stays within the budget: $($held / 1GB) of $($s.Policy.Budget / 1GB)"
    }
}

# The only thing that runs has all but the margin, where a share of the budget is too little.
function Test-Alone {
    $alone = { param($gb, $work, $always) $next = Select-Next (New-FakeSchedule $gb) @($work) -Alone:$always; if ($next) { $next.Grant.Memory / 1GB } else { 0 } }
    foreach ($one in @(3, 0), @(3.3, 2.05), @(8, 6.15), @(15, 8), @(30, 8)) {
        $got = & $alone $one[0] (New-FakeWork 'heavy') $false
        Check ([Math]::Abs($got - $one[1]) -lt 0.01) "an unmeasured heavy test, last or not, with $($one[0]) GB available: $got GB"
    }
    $large = { New-FakeWork 'alone' 'program' 'Windows' 7.9 }
    Check ((& $alone 8 (& $large) $true) -eq 0 -and (& $alone 10.3 (& $large) $true) -ge 7.9 -and (& $alone 10.3 (& $large) $false) -eq 0) 'one measured at 7.9 GB needs 10.2 GB available, not 24'
    Check ((& $alone 3 (New-FakeWork 'heavy' 'build') $true) -eq 1.75 -and (& $alone 2.9 (New-FakeWork 'heavy' 'build') $true) -eq 0) 'a build needs 3 GB available'
    foreach ($need in 0.5, 2, 4, 7.9, 9.3) {
        $wanted = (Get-Wanted ($need * 1GB)) / 1GB
        $room = { param($gb) Get-Room (New-FakeSchedule $gb) -Alone }
        Check ((& $room ($wanted + 0.01)) -ge $need * 1GB -and (& $room ($wanted - 0.01)) -lt $need * 1GB) "what it says it waits for is what it takes: $need GB with $wanted GB available"
    }
    $s = New-FakeSchedule 30 @((New-FakeWork 'light' 'program' 'Windows' 0 4))
    Check ((Select-Next $s @((New-FakeWork 'heavy'))).Grant.Memory -eq 12GB - 256MB - 4GB) 'beside another it has only what is left of the budget'
}

# What an earlier measure says of a program, and of another build of it.
function Test-Measures {
    foreach ($one in @(7.9, $false, $true, $true, 'alone', 7.9), @(7.9, $false, $false, $false, 'heavy', 2), @(0.3, $false, $false, $true, 'light', 0.3), @(4, $true, $true, $true, 'heavy', 5), @(1, $true, $false, $false, 'heavy', 1.25), @(11.75, $true, $true, $true, 'alone', 11.75)) {
        $peak, $over, $same, $measured, $tier, $expected = $one
        $program = New-FakeWork 'light'
        Set-Expected $program ([pscustomobject]@{ Peak = [long]($peak * 1GB); Of = 'x'; Over = $over }) $same
        Check ($program.Measured -eq $measured -and $program.Tier -eq $tier -and [Math]::Abs($program.Expected / 1GB - $expected) -lt 0.01) "$peak GB$(if ($over) { ', not enough' }), of $(if ($same) { 'this' } else { 'another' }) program: $($program.Measured) $($program.Tier) $($program.Expected / 1GB)"
    }
    $path = Join-Path $work 'use one.json'
    [IO.File]::WriteAllText($path, '[{"key":"Windows|old","peak":5}]')
    Save-MeasuredUse $path 'Windows|new' 7 'mark' $true
    $use = Get-MeasuredUse $path
    Check ($use['Windows|old'].Peak -eq 5 -and -not $use['Windows|old'].Of -and -not $use['Windows|old'].Over -and $use['Windows|new'].Of -ceq 'mark' -and $use['Windows|new'].Over) 'measures of the older runner are still read'
}

# Both systems: one budget, and what WSL itself has.
function Test-Together {
    $s = New-FakeSchedule 15.1
    $s.Linux = [pscustomobject]@{ Free = 2GB }
    Check ((Get-Room $s 'Windows') -eq 6GB - 256MB -and (Get-Room $s 'Linux') -eq 1GB) 'WSL short of memory limits only what runs there'
    $s = New-FakeSchedule 8.6
    $s.Linux = [pscustomobject]@{ Free = 1.5GB }
    Check (-not (Get-Grant (New-FakeWork 'light' 'program' 'Linux') (Get-Room $s 'Linux') 1) -and (Get-Grant (New-FakeWork 'light') (Get-Room $s 'Windows') 1)) 'with both short, Linux waits and Windows goes on'
    $s = New-FakeSchedule 30 @((New-FakeWork 'heavy' 'program' 'Linux' 0 8))
    Check ((Get-Room $s 'Windows') -eq 12GB - 256MB - 8GB) 'what Linux holds is not there for Windows'
    foreach ($one in @(8.6, 'light', 'light', $false), @(15.1, 'light', 'light', $false), @(19, 'light', 'light', $true), @(19, 'heavy', 'light', $false), @(19, 'light', 'heavy', $false), @(30, 'heavy', 'light', $true), @(30, 'heavy', 'heavy', $false)) {
        $s = New-FakeSchedule $one[0] @((New-FakeWork $one[1]))
        Check ((Test-Slot $s (New-FakeWork $one[2])) -eq $one[3]) "with $($one[0]) GB, beside a $($one[1]) one a $($one[2]) one: $($one[3])"
    }
}

function Test-Processors {
    $orders = New-Object Collections.Generic.List[string]
    function Send-Order($s, [string]$Order) { $orders.Add($Order) }
    $program = { $job = [pscustomobject]@{ Said = 0.0 } | Add-Member -PassThru ScriptMethod LimitCpu { param($percent) $this.Said = $percent; $true }
        $work = New-FakeWork 'light'; $work.Job = $job; $work }
    $all = (Get-ProgramProcessors) * 2
    $half = [Math]::Max(1, [int][Math]::Floor($all / 2))
    foreach ($one in @(1, 0, $false, 100, $all), @(1, 1, $false, 50, $half), @(2, 1, $false, 25, $half), @(2, 0, $false, 50, $all), @(1, 0, $true, 100, $half), @(0, 1, $false, 0, $all)) {
        $windows, $linux, $fixed, $share, $cpus = $one
        $s = New-FakeSchedule 30 @(@(for ($i = 0; $i -lt $windows; $i++) { & $program }) + @(for ($i = 0; $i -lt $linux; $i++) { New-FakeWork 'light' 'program' 'Linux' }))
        $s.Linux = [pscustomobject]@{ Cpus = 0; Fixed = $fixed; Over = $false }
        Set-Shares $s
        $said = @($s.Active | Where-Object { $_.Job } | ForEach-Object { $_.Job.Said })
        $quarter = 0.25 * ($said | Measure-Object -Sum).Sum / 100 + $(if ($linux) { $s.Linux.Cpus / [Environment]::ProcessorCount } else { 0 })
        Check (-not @($said | Where-Object { $_ -ne $share }).Count -and $s.Linux.Cpus -eq $cpus -and ($quarter -le 0.25 + 1e-9 -or [Environment]::ProcessorCount -lt 8)) "$windows on Windows, $linux on Linux$(if ($fixed) { ', no group there' }): $($said -join ' ')%, $($s.Linux.Cpus) processors there, $quarter of all"
    }
    Check (@($orders | Where-Object { $_ -notmatch '^CPU \d+$' }).Count -eq 0 -and $orders.Count -gt 0) 'UbuntuBuild is told of its processors by order'
}

# Only a computer that is nearly out of memory ends running work, and that work is run again.
function Test-Pressure {
    function Show-Line([string]$Line) { }
    $waiting = New-Object Collections.Generic.List[string]
    function Send-Marker([string]$Kind, [object[]]$Fields) { $waiting.Add($Kind) }
    $work = New-FakeWork 'light' 'program' 'Windows' 0 1
    $work.Entries = @([pscustomobject]@{ Row = 'Windows'; Platform = 'Windows'; Target = 'made-up' })
    $work.State = 'running'
    $work.Program = [pscustomobject]@{ } | Add-Member -PassThru ScriptMethod Dispose { }
    $work.Job = [pscustomobject]@{ } | Add-Member -PassThru ScriptMethod Stop { } | Add-Member -PassThru ScriptMethod Dispose { }
    $s = New-FakeSchedule 30 @($work)
    foreach ($i in 1..5) { Stop-ForMemory $s 5GB 5GB }
    foreach ($i in 1..2) { Stop-ForMemory $s 100MB 5GB }
    Stop-ForMemory $s 5GB 5GB
    foreach ($i in 1..2) { Stop-ForMemory $s 100MB 5GB }
    Check ($s.Active.Count -eq 1) 'little memory for a moment ends nothing'
    Stop-ForMemory $s 5GB 100MB
    Check ($s.Active.Count -eq 0 -and $work.State -eq 'waiting' -and $work.Reserved -eq 0 -and "$waiting" -eq 'wait') "running out ends the youngest, which waits to run again: $($work.State) $waiting"

    $retry = New-FakeWork 'light' 'program' 'Windows' 0 1
    Check ((Set-Retry $retry) -and $retry.Tier -eq 'light' -and $retry.Least -eq 1.25GB) 'one the budget held back gets more, not another tier'
    $retry.Reserved = 4GB
    Check ((Set-Retry $retry) -and $retry.Tier -eq 'heavy') 'one at its tier goes up'
    $retry = New-FakeWork 'alone' 'program' 'Windows' 0 11.75
    Check (-not (Set-Retry $retry)) 'and one with all a run may take has no more to get'

    $build = New-FakeWork 'heavy' 'build' 'Windows' 0 7.5
    $build.Jobs = 3
    $build.Rest = [pscustomobject]@{ Names = (New-Object Collections.Generic.Queue[string]); Now = 'one' }
    $s = New-FakeSchedule 30 @($build)
    Check ((Set-BuildShort $s $build) -and $build.MostJobs -eq 2 -and $build.State -eq 'waiting' -and $build.Rest.Names.Count -eq 1) 'a build short of memory goes on with fewer compilers and keeps what is left'
    $build.Jobs = 1; $build.Reserved = 2GB
    Check ((Set-BuildShort $s $build) -and $build.Least -eq 2.5GB) 'with one compiler it waits for more memory'
    $build.Reserved = 8GB
    Check (-not (Set-BuildShort $s $build)) 'and gives up only with all a build may have'
}

# A tree that sees this much memory, in GB, and looks at it all the time.
function New-MemoryTree([string]$Name, [string[]]$Programs, [string]$Free = '', [string[]]$Resources = @(), [string[]]$Scheduler = @()) {
    $change = @{ '_resources.ps1' = @('SampleSeconds = 2', 'SampleSeconds = 0', 'RiseSeconds = 20', 'RiseSeconds = 1') + $Resources }
    if ($Scheduler.Count) { $change['_scheduler.ps1'] = $Scheduler }
    $tree = New-Tree $Name $Programs $change
    # The memory and the clock a test moves are no sources: as such a change of them would repeat every program.
    $rules = Join-Path $tree 'tools\_linux_env.sh'
    Write-LabText $rules ([IO.File]::ReadAllText($rules).Replace("--exclude '/dist'", "--exclude '/dist' --exclude '/data'"))
    if ($Free) { Set-LabMemory $tree $Free }
    return $tree
}
# The run under test may be reading the file at that moment.
function Set-LabMemory([string]$Tree, [string]$Free, [string]$File = 'free') {
    for ($i = 0; ; $i++) { try { Write-LabText (Join-Path $Tree "data\$File") $Free; return } catch { if ($i -ge 50) { throw }; Start-Sleep -Milliseconds 20 } }
}
function Wait-LabText([string]$Tree, [string]$Text, [string]$Run = 'run_001') {
    $path = Get-RunFile $Tree 'validation.log' $Run
    while ([DateTime]::UtcNow -lt $deadline) {
        if (Test-Path -LiteralPath $path) {
            $reader = New-Object IO.StreamReader(New-Object IO.FileStream($path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]'ReadWrite, Delete'))
            try { if ($reader.ReadToEnd().Contains($Text)) { return $true } } finally { $reader.Dispose() }
        }
        Start-Sleep -Milliseconds 200
    }
    return $false
}
# Also of a file the run under test still writes to.
function Read-OpenFile([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path)) { return '' }
    $reader = New-Object IO.StreamReader(New-Object IO.FileStream($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]'ReadWrite, Delete'))
    try { $reader.ReadToEnd() } finally { $reader.Dispose() }
}

# A run that waits for memory until its hour is over, which comes as soon as it waits.
function Invoke-WaitingLab([string]$Tree, [string]$Options) {
    Clear-LabData $Tree
    $run = Start-Lab $Tree $Options
    $waited = Wait-LabText $Tree 'Waiting for memory: '
    Set-LabMemory $Tree '3601' 'clock'
    Wait-Run $run | Add-Member -PassThru NoteProperty Waited $waited
}

# What a run under test knew and did, for a check that fails.
function Get-WaitState([string]$Tree, [string]$Run) {
    $told = @((Read-OpenFile (Get-RunFile $Tree 'validation.log' $Run)) -split "`r?`n" | Where-Object { $_ -match '^(Kept from earlier runs|To run:|  (Windows|Linux|Shared) \| |Waiting for memory|More memory|Less memory)' })
    "memory '$(Get-LabLines $Tree 'free')' GB; ran '$(@(Get-LabRuns $Tree) -join ' ')'; events '$(@(Get-LabLines $Tree 'events.txt') -join ', ')'; $($run): $($told -join ' / ')"
}

# run_103: 15.1 GB available, where 19 GB free were asked for and nothing ran in ten minutes.
function Test-Run103 {
    foreach ($gb in 8.6, 11.4, 15.1, 15.5) {
        $s = New-FakeSchedule $gb
        Check ($gb * 1GB -lt 16GB + 3GB -and (Get-Grant (New-FakeWork 'heavy' 'build') (Get-Room $s) (Get-Compilers $s)) -and (Get-Grant (New-FakeWork 'light') (Get-Room $s) 1)) "with $gb GB the old rule started nothing; a build and a light test fit"
    }
    $programs = $image, $thumb, 'tsr-exit-game-tests', 'tsr-mods-ui-tests'
    $tree = New-MemoryTree 'run103' $programs '15.1'
    foreach ($name in $programs) { Set-Program $tree $name @('sleep 500', 'print 3 checks') }
    $end = Invoke-Lab $tree "-Filter $($programs -join ',')" @{ FAKE_BUILD_MS = '500' }
    $calls = @(Get-LabLines $tree 'calls.txt')
    Check ($end.Code -eq 0 -and @(Get-LabRuns $tree).Count -eq 8 -and (Read-RunFile $tree 'validation.log') -notmatch 'Waiting for memory') "with 15.1 GB available all runs: $($end.Out) $($end.Err)"
    Check ((Get-LabMost $tree) -eq 1 -and @($calls -match '^ninja .* -j 2 ').Count -eq 1 -and @($calls -match '^order BUILD 2 ').Count -eq 1) "one thing at a time with two compilers: $(Get-LabMost $tree); $($calls -match 'ninja|BUILD' -join '; ')"
    Check (@($calls -match '^order RUN \S+ \d+$' | Where-Object { [int]($_ -split ' ')[-1] -gt 8192 }).Count -eq 0) 'and nothing there is given more than one test may have'

    Add-Content -LiteralPath (Join-Path $tree 'tools\_resources.ps1') -Value '# changed'
    $end = Invoke-Lab $tree "-Filter $($programs -join ',')"
    Check ($end.Code -eq 0 -and -not @(Get-LabRuns $tree).Count) "a change of the resources alone repeats no program: $(@(Get-LabRuns $tree) -join ' ') $($end.Out)"

    $old = '$grant = Get-Grant $work (Get-Room $s $work.Platform -Alone:$whole) (Get-Compilers $s)'
    $tree = New-MemoryTree 'run103 before' $programs '15.1' @() @($old, '$grant = if ((Get-FreeMemory) -ge 16GB + $work.Expected) { Get-Grant $work (Get-Room $s $work.Platform) (Get-Compilers $s) }')
    $end = Invoke-WaitingLab $tree "-Filter $($programs -join ',')"
    Check ($end.Code -eq 3 -and -not @(Get-LabRuns $tree).Count -and $end.Waited) "counterproof: with the old reserve the same memory runs nothing: $($end.Out)"
}

# Memory that goes while a build or the tests run.
function Test-Changes {
    # None of them is taken for heavy: each still fits once memory is short.
    $programs = $image, $thumb, 'tsr-exit-game-tests', 'tsr-runtime-tests', 'tsr-log-tests', 'tsr-module-history-tests'
    $tree = New-MemoryTree 'less in tests' $programs
    foreach ($name in $programs) { Set-Program $tree $name @('set free 8.6', 'sleep 1200', 'print 3 checks') }
    $end = Invoke-Lab $tree "-Filter $($programs -join ',') -Platform Windows"
    $now = $most = $ended = 0
    foreach ($line in @(Get-LabLines $tree 'events.txt' | Where-Object { $_ -notmatch ' build$' })) {
        if ($line[0] -eq '+') { $now++; if ($ended) { $most = [Math]::Max($most, $now) } } else { $now--; $ended++ }
    }
    Check ($end.Code -eq 0 -and @(Get-LabRuns $tree).Count -eq 6 -and $most -eq 1 -and (Read-RunFile $tree 'validation.log') -match 'Less memory is available \(8\.[67] GB\): up to 1 compiler') "what runs is left to end, then one at a time: $most $($end.Out)"

    $programs += 'tsr-isa-tests', 'tsr-ajm-tests', 'tsr-videodec2-tests', 'tsr-frame-pacing-tests'
    $tree = New-MemoryTree 'less in build' $programs
    $end = Invoke-Lab $tree "-Filter $($programs -join ',') -Platform Windows" @{ FAKE_BUILD_FREE = '8.6'; FAKE_BUILD_MS = '1500' }
    $builds = @(Get-LabLines $tree 'calls.txt' | Where-Object { $_ -match '^ninja .* -k 0 ' } | ForEach-Object { $null = $_ -match ' -j (\d+) '; $Matches[1] })
    Check ($end.Code -eq 0 -and @(Get-LabRuns $tree).Count -eq 10 -and "$builds" -eq "$(Get-CompileJobs) 1") "a build that sees less memory goes on with fewer compilers, its first part kept: $builds $($end.Out)"
}

# Waiting, what runs meanwhile, what comes back, and a run that is ended while it waits.
function Test-Waits {
    $tree = New-MemoryTree 'recovers' @($image, $thumb) '2.5'
    # The programs stay until the run has seen the memory come back, however fast this computer is.
    foreach ($name in $image, $thumb) { Set-Program $tree $name @('wait risen', 'print 3 checks') }
    Clear-LabData $tree
    $run = Start-Lab $tree '-Issue 7 -Platform Windows'
    Check (Wait-LabText $tree 'Waiting for memory: the Windows build') "with 2.5 GB a build waits: $(Get-WaitState $tree 'run_001')"
    $early = @(Get-LabLines $tree 'events.txt')
    Check (-not $early.Count) "while it waits nothing is built or run: expected no events, found '$($early -join ', ')'"
    Set-LabMemory $tree '64'
    $until = [DateTime]::UtcNow.AddSeconds(60)
    $told = Get-RunFile $tree 'validation.log'
    while (-not ($risen = (Read-OpenFile $told).Contains('More memory is available')) -and [DateTime]::UtcNow -lt $until) { Start-Sleep -Milliseconds 200 }
    Write-LabText (Join-Path $tree 'data\risen') '1'
    $end = Wait-Run $run
    $ran = @(Get-LabRuns $tree)
    Check ($end.Code -eq 0 -and $ran.Count -eq 2) "and goes on by itself when the memory is back: expected exit 0 and 2 programs, found exit $($end.Code) and $($ran.Count); $(Get-WaitState $tree 'run_001') $($end.Out)"
    Check $risen "and takes the memory back level by level: expected 'More memory is available' within 60 s; $(Get-WaitState $tree 'run_001')"

    $programs = $thumb, 'tsr-mods-ui-tests'
    $tree = New-MemoryTree 'heavy waits' $programs '3'
    Clear-LabData $tree
    $run = Start-Lab $tree "-Filter $($programs -join ',') -Platform Windows"
    Check (Wait-LabText $tree 'Waiting for memory: tsr-mods-ui-tests needs 3.') 'a heavy test that does not fit waits'
    Check ((@(Get-LabRuns $tree) -join ' ') -ceq "windows-$thumb") "and a light one has run meanwhile: $(@(Get-LabRuns $tree) -join ' ')"
    $kept = Read-OpenFile (Get-RunFile $tree 'results.jsonl')
    Check ($kept -match "`"name`":`"$thumb`".*`"state`":`"PASS`"") "its result is on the disk while the run waits: expected a PASS of $thumb, found '$kept'"
    Stop-ProcessTree $run.Process
    $null = Wait-Run $run
    Set-LabMemory $tree '64'
    $end = Invoke-Lab $tree "-Filter $($programs -join ',') -Platform Windows"
    $ran = @(Get-LabRuns $tree) -join ' '
    Check ($end.Code -eq 0 -and $ran -ceq 'windows-tsr-mods-ui-tests') "ended while it waited, the run goes on with what is left: expected exit 0 and 'windows-tsr-mods-ui-tests', found exit $($end.Code) and '$ran'; $(Get-WaitState $tree 'run_002')"
    Check ($end.Out -match 'PASS 2/2 \| 0 failures \| 1 from earlier runs') "and keeps the one that passed: expected 1 from earlier runs; $(Get-WaitState $tree 'run_002') $($end.Out)"
}

function Set-LabUse([string]$Tree, [string]$Name, [long]$Peak, [switch]$Same) {
    $file = Get-Item -LiteralPath (Join-Path $Tree "build\cmake\clang64\bin\$Name.exe")
    Write-LabText (Join-Path $Tree 'build\test-history\use.json') (ConvertTo-Json @([ordered]@{ key = "Windows|$Name"; peak = $Peak; of = $(if ($Same) { "$($file.Length)-$($file.LastWriteTimeUtc.Ticks)" } else { '' }) }) -Compress)
}

# run_103 and run_104: the last heavy test waited for 24 GB, for a measure of 7.9 GB of a program that was then changed.
function Test-LastHeavy {
    $name = 'tsr-mods-ui-tests'
    $tree = New-MemoryTree 'last heavy' @($name) '8'
    Set-Program $tree $name @('print start   12 the large one', 'commit 300', 'sleep 1200', 'print start   13 the small one', 'commit 20', 'sleep 1200', 'print 3 checks')
    Set-LabUse $tree $name 8468193280
    $end = Invoke-Lab $tree "-Filter $name -Platform Windows"
    $log = Read-RunFile $tree 'validation.log'
    Check ($end.Code -eq 0 -and @(Get-LabRuns $tree).Count -eq 1 -and $log -notmatch 'Waiting for memory') "with 8 GB available it runs at once: $($end.Out)"
    Check ($log -match '8\.0 GB available before, 8\.0 GB after; at most 3\d\d MB together and 3\d\d MB in one process; processors \d+\.\d s(, at most \d+\.\d% of all for a second)?; \d+ process\(es\), 0 left; grew most, by (29|3\d)\d MB, in 12 the large one') "what it took and the scenario that took most is told: $(@($log -split "`n" -match 'memory: ') -join '; ')"
    $use = @([IO.File]::ReadAllText((Join-Path $tree 'build\test-history\use.json')) | ConvertFrom-Json | ForEach-Object { $_ })[0]
    Check ($use.peak -gt 300MB -and $use.peak -lt 400MB -and $use.of -match '^\d+-\d+$' -and -not $use.over) "and kept for the next run: $($use.peak) $($use.of)"

    $tree = New-MemoryTree 'really large' @($name) '8'
    Set-LabUse $tree $name 8468193280 -Same
    $end = Invoke-WaitingLab $tree "-Filter $name -Platform Windows"
    Check ($end.Code -eq 3 -and -not @(Get-LabRuns $tree).Count -and $end.Out -match 'tsr-mods-ui-tests needs 10\.2 GB available to run by itself, and there are 8\.0 GB') "counterproof: the very program that took it waits, and says for how much: $($end.Out)"
    Set-LabMemory $tree '10.5'
    $end = Invoke-Lab $tree "-Filter $name -Platform Windows"
    Check ($end.Code -eq 0 -and @(Get-LabRuns $tree).Count -eq 1) "and has it with 10.5 GB: $($end.Out)"
}

# One that wants more than there is: tried once, not again with the same, also by the next run.
function Test-Outgrown {
    $name = 'tsr-mods-ui-tests'
    $tree = New-MemoryTree 'outgrown' @($name) '64' @('heavy = @{ Memory = 8GB; Expected = 2GB }', 'heavy = @{ Memory = 600MB; Expected = 200MB }')
    Set-Program $tree $name @('commit 270', 'print 3 checks')
    foreach ($try in 1, 2) {
        Set-LabMemory $tree '64'
        Clear-LabData $tree
        $run = Start-Lab $tree "-Filter $name -Platform Windows" @{ FAKE_BUILD_FREE = '1.5' }
        Check (Wait-LabText $tree "Waiting for memory: $name needs 1." "run_00$try") "run ${try}: what it was given is not enough, and it waits for more"
        Check (@(Get-LabRuns $tree).Count -eq 2 - $try) "run ${try}: after $(2 - $try) try: $(@(Get-LabRuns $tree) -join ' ')"
        if ($try -eq 2) { break }
        Stop-ProcessTree $run.Process
        $null = Wait-Run $run
    }
    Set-LabMemory $tree '64'
    $end = Wait-Run $run
    Check ($end.Code -eq 0 -and @(Get-LabRuns $tree).Count -eq 1) "with more memory it passes: $($end.Out)"
}

# The same from UbuntuBuild.
function Test-Told {
    $name = 'tsr-mods-ui-tests'
    $tree = New-MemoryTree 'told' @($name) '8'
    $end = Invoke-Lab $tree "-Filter $name -Platform Linux" @{ FAKE_LINUX_USED = '700 650 07 the large one' }
    $log = Read-RunFile $tree 'validation.log'
    Check ($end.Code -eq 0 -and $log -match 'at most 700 MB together; processors 1\.0 s; grew most, by 650 MB, in 07 the large one') "what UbuntuBuild measured is told: $($end.Out)"
    $use = @([IO.File]::ReadAllText((Join-Path $tree 'build\test-history\use.json')) | ConvertFrom-Json | ForEach-Object { $_ })[0]
    Check ($use.key -ceq "Linux|$name" -and $use.peak -eq 700MB -and $use.of -ceq '10-20') "and kept: $($use.key) $($use.peak) $($use.of)"
}

# A compiler that ran out of memory makes no target broken.
function Test-ShortBuilds {
    $tree = New-MemoryTree 'short build' @($image, $thumb)
    $end = Invoke-Lab $tree '-Issue 7' @{ FAKE_BUILD_OOM = '1'; FAKE_LINUX_SHORT = '1' }
    $calls = @(Get-LabLines $tree 'calls.txt')
    $windows = @($calls -match '^ninja .* -k 0 ' | ForEach-Object { $null = $_ -match ' -j (\d+) '; $Matches[1] })
    $linux = @($calls -match '^order BUILD ' | ForEach-Object { ($_ -split ' ')[2] })
    $jobs = Get-CompileJobs
    Check ($end.Code -eq 0 -and @(Get-LabRuns $tree).Count -eq 4) "all pass after it: $($end.Out) $($end.Err)"
    Check ("$windows" -eq "$jobs $($jobs - 1)" -and "$linux" -eq "$jobs $($jobs - 1)") "each build again with one compiler less: Windows $windows, Linux $linux"
}

function Test-Streams {
    $file = Join-Path $work 'flood.ps1'
    Write-Script $file '1..20000 | ForEach-Object { [Console]::Out.WriteLine("out $_"); [Console]::Error.WriteLine("err $_") }; exit 7'
    $seen = @{ Out = 0; Err = 0; Ticks = 0; Lines = 0 }
    $run = Invoke-Streamed $shell "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$file`"" 60 { param($line) if ($line -like 'out *') { $seen.Out++ } else { $seen.Err++ } }
    Check ($run.Code -eq 7 -and $seen.Out -eq 20000 -and $seen.Err -eq 20000) "20000 lines on each stream arrive whole ($($seen.Out), $($seen.Err), exit $($run.Code))"
    $run = Invoke-Streamed (Join-Path $system 'PING.EXE') '-n 5 -w 1000 127.0.0.1' 60 { $seen.Lines++ } { $seen.Ticks++ }
    Check ($seen.Ticks -ge 10) "a process that prints once a second does not stop the clock ($($seen.Ticks) ticks in $([int]$run.Seconds) s)"
    $run = Invoke-Program (Join-Path $system 'PING.EXE') '-n 60 127.0.0.1' 2
    $result = Get-RunResult $run 2
    Check ($run.TimedOut -and $run.Seconds -lt 20 -and $result.State -eq 'TIMEOUT' -and $result.Reason -eq 'timed out after 2 s') 'a timeout ends the process and keeps its output'
    Check ($run.Lines.Count -gt 1) 'the output before it is kept'
    $run = Invoke-Program (Join-Path $system 'cmd.exe') '/c "echo FAIL line 9: value& echo to stderr 1>&2& echo suite: 12 checks, 1 failed& exit 3"' 20
    $result = Get-RunResult $run 20
    Check ($result.State -eq 'FAIL' -and $result.Code -eq 3 -and $result.Checks -eq 12 -and $result.Reason -eq 'exit code 3; FAIL line 9: value') "a failure says why: $($result.Reason)"
    Check (($run.Lines -join '|') -match 'value *\|to stderr *\|suite') 'both streams keep their order'
    $result = Get-RunResult ([pscustomobject]@{ Code = -1073741819; TimedOut = $false; Lines = @('started') }) 5
    Check ($result.State -eq 'CRASH' -and $result.Reason.Contains('0xC0000005')) 'a crash is told apart'
    $file = Join-Path $work 'tree.ps1'
    Write-Script $file "`$child = Start-Process '$system\PING.EXE' '-n 90 127.0.0.1' -WindowStyle Hidden -PassThru; `$child.Id; Start-Sleep 90"
    $ids = New-Object System.Collections.Generic.List[string]
    $run = Invoke-Streamed $shell "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$file`"" 6 { param($line) $ids.Add($line) }
    Check ($run.TimedOut -and $ids.Count -eq 1 -and -not (Get-Process -Id ([int]$ids[0]) -ErrorAction SilentlyContinue)) 'what a stopped process started is stopped too'
}

function Test-Privacy {
    $env:FAKE_API_TOKEN = 'token-value-7q'
    $env:TSR_TEST_PACKAGES = 'Q:\Private games\packages'
    $script:Validation = @{ Filters = (Get-ValidationFilters) }
    $repo = $root.TrimEnd('\')
    $drive = $repo.Substring(0, 1).ToLowerInvariant()
    $rest = $repo.Substring(2).Replace('\', '/')
    $file = 'src/loader.c:12:5: error: unknown type name ''x'''
    foreach ($prefix in "$repo\", "$($repo.Replace('\', '/'))/", "/mnt/$drive$rest/", "/$drive$rest/", "$($repo.Replace('\', '\\'))\\") {
        Check ((Protect-ValidationText "$prefix$file") -ceq $file) "a path in the repository becomes relative: $(Protect-ValidationText "$prefix$file")"
    }
    Check ((Protect-ValidationText "clang -I$($repo.Replace('\', '/'))/gpu -c a.c") -ceq 'clang -Igpu -c a.c') 'also inside an argument'
    Check ((Protect-ValidationText "in '$repo'") -ceq "in '.'") 'the repository itself'
    foreach ($line in 'C:\Users\Jane Doe\x', 'at C:\Users\janedoe\Desktop\save.dat', '/home/janedoe/work/a.c', '/mnt/c/Users/janedoe/a.c', "$env:USERPROFILE\a.txt", "for $env:USERNAME here", "from $env:COMPUTERNAME",
        'token-value-7q', 'password=hunter22', '"apiKey": "abc123def"', 'Authorization: Bearer abc.def.ghi', 'https://jane:pw@example.com/x', 'jane.doe@example.com', 'ghp_abcdefghijklmnopqrstuvwxyz0123', 'Q:\Private games\packages\a.pkg') {
        $text = Protect-ValidationText $line
        $hidden = 'janedoe', 'Jane', 'token-value', 'hunter22', 'abc123def', 'abc.def', ':pw@', 'doe@', 'ghp_', 'Private games'
        if ("$env:USERNAME".Length -ge 3) { $hidden += $env:USERNAME }
        Check (-not @($hidden | Where-Object { $text -match [regex]::Escape($_) }).Count) "is hidden: $($line.Length) characters became $text"
    }
    foreach ($line in 'src\a.cpp:12:34: error: no member named ''Tile'' in ''OpenGL::SurfaceTiler''', 'JsonToken::Kind was 3', 'FAIL line 120: size == 0x32000', 'undefined symbol: capture_readback_install',
        '[12/24] Building CXX object CMakeFiles/a.dir/gpu/shim/tsrgpu.cpp.obj', 'sha256 0123456789abcdef', 'ninja -C build\cmake\clang64 -k 0', 'gpu/shadps4/video_core/amdgpu/tiling.cpp:7') {
        Check ((Protect-ValidationText $line) -ceq $line) "technical text stays: $line -> $(Protect-ValidationText $line)"
    }
}

# The captured half of a run in a few lines, with the real process and marker functions.
function Start-Synthetic([string]$Name, [string]$Code, [hashtable]$Environment = @{}, [string]$Options = '') {
    $tree = New-Tree $Name
    Write-Script (Join-Path $tree 'tools\synthetic.ps1') ("param([switch]`$Captured)`n. (Join-Path `$PSScriptRoot '_test_runner.ps1')`n[Console]::OutputEncoding = New-Object Text.UTF8Encoding(`$false)`n" +
        "trap { [Console]::WriteLine(`"error: `$(`$_.Exception.Message)`"); exit 1 }`nfunction One(`$Name, `$Result) { Send-Begin 'Windows' `$Name; Send-End 'Windows' `$Name `$Result 1.5 }`n$Code")
    $driver = Join-Path $tree 'driver.ps1'
    if (-not (Test-Path -LiteralPath $driver)) {
        Write-Script $driver ". (Join-Path `$PSScriptRoot 'tools\_validation.ps1')`nexit (Invoke-CompactScript (Join-Path `$PSScriptRoot 'tools\synthetic.ps1') @() 'Synthetic' $Options)"
    }
    $values = @{ TSR_PROGRESS = '0'; TSR_PROGRESS_WIDTH = '' }
    foreach ($key in $Environment.Keys) { $values[$key] = $Environment[$key] }
    return @{ Tree = $tree; Run = (Start-Run $shell "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$driver`"" $values) }
}

# Several runs that start together in one tree, each asking for its folder at the same moment as the others.
function Get-SimultaneousFolders([string]$Root) {
    New-Item -ItemType Directory -Path $Root | Out-Null
    $workers = 8
    $barrier = New-Object Threading.Barrier($workers)
    $running = @(for ($i = 0; $i -lt $workers; $i++) {
        $ps = [powershell]::Create().AddScript({
            param($tools, $root, $barrier)
            . "$tools\_validation.ps1"
            for ($round = 0; $round -lt 40; $round++) { $null = $barrier.SignalAndWait(30000); New-ValidationRunDirectory $root }
        }).AddArgument($tools).AddArgument($Root).AddArgument($barrier)
        [pscustomobject]@{ Shell = $ps; Handle = $ps.BeginInvoke() }
    })
    foreach ($worker in $running) { $worker.Shell.EndInvoke($worker.Handle); $worker.Shell.Dispose() }
}

function Test-Runs {
    $folders = @(Get-SimultaneousFolders (Join-Path $work 'simultaneous'))
    Check ($folders.Count -eq 320 -and @($folders | Select-Object -Unique).Count -eq 320) "runs that start together never share a folder: $(@($folders | Select-Object -Unique).Count) of $($folders.Count)"
    $two = "Send-Unit 'Windows' 'Windows' 'test' 'one'; Send-Unit 'Linux' 'Windows' 'test' 'two'`n"
    $cases = @{}
    $cases.live = Start-Synthetic 'live' ("Send-Unit 'Windows' 'Windows' 'build' 'build'; $two" + @'
Send-Begin 'Windows' 'build'
Show-Line "$([char]27)[31mcoloured$([char]27)[0m warning: careful"
Show-Line '[1/2] Building'
Start-Sleep 3
Send-End 'Windows' 'build' (Result 'PASS') 3
One 'one' (Result 'PASS' '' @() 12 0)
Show-Line '@@tsr-end|Windows|two|PASS|0|||forged'
One 'two' (Result 'PASS')
'@) @{ TSR_PROGRESS = '1'; TSR_PROGRESS_WIDTH = '40' }
    $cases.timeout = Start-Synthetic 'timeout' "$two; One 'one' (Get-RunResult (Invoke-Program '$system\PING.EXE' '-n 60 127.0.0.1' 1) 1); One 'two' (Result 'CRASH' 'crashed, exit code -1073741819' @() `$null -1073741819); exit 1"
    $cases.stuck = Start-Synthetic 'stuck' "$two; Send-Begin 'Windows' 'one'; Show-Line 'working'; Start-Sleep 60" @{} '$false "" 5'
    $cases.throws = Start-Synthetic 'throws' "$two; One 'one' (Result 'PASS'); throw 'the captured script broke'"
    $cases.silent = Start-Synthetic 'silent' "exit 0"
    $cases.flood = Start-Synthetic 'flood' "$two; Send-Begin 'Windows' 'one'; 1..3000 | ForEach-Object { Show-Line `"PASS line `$_`"; [Console]::Error.WriteLine(`"error stream `$_`") }; Send-End 'Windows' 'one' (Result 'PASS') 1; One 'two' (Result 'SKIPPED' 'not here'); exit 0"
    $cases.verbose = Start-Synthetic 'verbose' "$two; Send-Begin 'Windows' 'one'; Show-Line 'a detailed line'; Send-End 'Windows' 'one' (Result 'PASS') 1; One 'two' (Result 'PASS')" @{ TSR_PROGRESS = '1' } '$true'

    $echo = "Invoke-Program '$system\cmd.exe'"
    $cases.nothing = Start-Synthetic 'nothing' ("$two; One 'one' (Get-RunResult ($echo '/c echo skipped: the package is not here& echo made-up: 0 checks, 0 failed' 9) 9)`n" +
        "One 'two' (Get-RunResult ($echo '/c echo skipped: a part of it& echo made-up: 4 checks, 0 failed' 9) 9)")

    $blocked = New-Tree 'blocked'
    New-Item -ItemType Directory -Force -Path (Join-Path $blocked 'build\logs') | Out-Null
    Write-Text (Join-Path $blocked 'build\logs\validation') 'a file where the folder should be'
    $cases.blocked = @{ Tree = $blocked; Run = (Start-Run $shell "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$(Join-Path $blocked 'tools\test.ps1')`" -Group UbuntuBuild" @{ FAKE_PARTS = 'guards'; FAKE_WSL = 'none' }) }

    # Stopping a pipeline is what Ctrl+C does.
    $tree = New-Tree 'interrupted'
    Write-Script (Join-Path $tree 'driver.ps1') @'
$log = Join-Path $PSScriptRoot 'build\logs\validation\run_001\validation.log'
$ps = [powershell]::Create().AddScript({ param($tools) Set-StrictMode -Version Latest; . "$tools\_validation.ps1"; Invoke-CompactScript "$tools\synthetic.ps1" @() 'Synthetic' }).AddArgument((Join-Path $PSScriptRoot 'tools'))
$handle = $ps.BeginInvoke()
for ($i = 0; $i -lt 300; $i++) {
    Start-Sleep -Milliseconds 100
    try { $stream = New-Object IO.FileStream($log, 'Open', 'Read', 'ReadWrite'); $text = (New-Object IO.StreamReader($stream)).ReadToEnd(); $stream.Dispose() } catch { $text = '' }
    if ($text -match 'process (\d+)') { break }
}
[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'seen.txt'), $text)
$ps.Stop()
'@
    $cases.interrupted = Start-Synthetic 'interrupted' "$two; One 'one' (Result 'PASS'); Send-Begin 'Windows' 'two'; Show-Line `"process `$PID`"; Start-Sleep 60"

    $end = @{}
    foreach ($name in $cases.Keys) { $end[$name] = Wait-Run $cases[$name].Run }
    foreach ($name in $cases.Keys) { if ($name -ne 'blocked') { Check-LastLine $name $end[$name].Out $cases[$name].Tree } }

    $raw = $end.live.Out
    $screen = Get-Screen $raw
    $log = Read-RunFile $cases.live.Tree 'validation.log'
    Check ($end.live.Code -eq 0 -and $raw.Contains("$([char]27)[4A")) 'the area is redrawn in place'
    Check ([regex]::Matches($raw, 'Compiling 1/2').Count -ge 4) "and goes on while nothing is printed ($([regex]::Matches($raw, 'Compiling 1/2').Count) times)"
    Check (@($screen | Where-Object { $_ -match '^\[[=-]+\] \d+%$' }).Count -eq 1 -and $screen -contains "[$('=' * 30)] 100%" -and -not @($screen -match 'Elapsed|Completed').Count) "the terminal ends with one bar: $($screen -join ' / ')"
    Check (-not @($screen | Where-Object { $_.Length -gt 40 -and $_ -notlike 'Log: *' }).Count) 'nothing but the path is wider than the terminal'
    Check (@([regex]::Matches($raw, '100%')).Count -eq 1) '100% is shown once, at the end'
    Check (-not $log.Contains([string][char]27) -and $log.Contains('coloured warning: careful') -and $log -notmatch '\[=+-*\] \d+%|Elapsed') 'the log has the text without colours or bars'
    Check ($log.Contains(' @@tsr-end|Windows|two') -and -not (Read-RunFile $cases.live.Tree 'summary.txt').Contains('forged')) 'a program cannot forge a result'
    Check ($log.Contains('WARNINGS (1 distinct)') -and $log.Contains('Checks: 12')) 'warnings and the real number of checks are in the log'

    Check ($end.timeout.Code -eq 1 -and $end.timeout.Out -match 'TIMEOUT  Windows \| one: timed out after 1 s' -and $end.timeout.Out -match 'CRASH  Windows \| two' -and $end.timeout.Out -match 'FAIL 0/2 \| 2 failures') "a timeout and a crash fail the run: $($end.timeout.Out)"
    Check ($end.stuck.Code -eq 1 -and $end.stuck.Out -match 'no result within 5 s' -and (Read-RunFile $cases.stuck.Tree 'validation.log').Contains('working')) 'a run that never ends is stopped and keeps its partial log'
    Check ($end.throws.Code -eq 1 -and $end.throws.Out.Contains('the captured script broke') -and $end.throws.Out -match 'FAIL 1/2') "a broken runner is a failure with its reason: $($end.throws.Out)"
    Check ($end.silent.Code -eq 1 -and $end.silent.Out -match 'without a result') 'a run without results is never a pass'
    $flood = Read-RunFile $cases.flood.Tree 'validation.log'
    Check ($flood.Contains('PASS line 3000') -and $flood.Contains('error stream 3000') -and $end.flood.Out.Length -lt 3000 -and -not $end.flood.Out.Contains('PASS line')) 'large output is logged whole and stays off the terminal'
    Check ($end.flood.Code -eq 0 -and $end.flood.Out -match 'PARTIAL 1/2 \| 0 failures \| 1 skipped' -and $end.flood.Out -match 'SKIPPED  Windows \| two: not here') 'a skipped suite is PARTIAL and says why'
    Check ((Test-Path -LiteralPath (Get-RunFile $cases.flood.Tree 'suites\windows_one.log'))) 'each suite has its own log too'
    Check ($end.nothing.Out -match 'PARTIAL 0/2 \| 0 failures \| 1 partial \| 1 skipped' -and $end.nothing.Out -match 'PARTIAL  Windows \| two: 1 not checked: a part of it' -and $end.nothing.Out -match 'SKIPPED  Windows \| one: the package is not here') "a program that checked nothing did not pass: $($end.nothing.Out)"
    Check ($end.verbose.Out.Contains('a detailed line') -and -not $end.verbose.Out.Contains([string][char]27) -and (Read-RunFile $cases.verbose.Tree 'validation.log').Contains('a detailed line')) '-Verbose shows every line and draws no bar'
    Check ($end.blocked.Code -eq 1 -and $end.blocked.Out -match '^error: validation\.log could not be created: ' -and $end.blocked.Out -notmatch 'Log: ') "without a log file the error is said and no path is shown: $($end.blocked.Code) $($end.blocked.Out) $($end.blocked.Err)"
    Check ($end.interrupted.Out -match 'INTERRUPTED 1/2' -and $end.interrupted.Out -notmatch '100%' -and (Read-RunFile $cases.interrupted.Tree 'summary.txt').Contains('Result: INTERRUPTED')) "an interruption keeps the partial results: $($end.interrupted.Out)"
    $id = if ([IO.File]::ReadAllText((Join-Path $cases.interrupted.Tree 'seen.txt')) -match 'process (\d+)') { [int]$Matches[1] } else { 0 }
    Check ($id -and -not (Get-Process -Id $id -ErrorAction SilentlyContinue)) 'its log was written while it ran, and its process is gone'
}

# Runs the cases, four at a time, and returns how each ended.
function Invoke-Cases([Collections.IDictionary]$Cases) {
    $end = @{}
    $names = [string[]]@($Cases.Keys)
    for ($at = 0; $at -lt $names.Count; $at += 4) {
        $some = @($names[$at..([Math]::Min($at + 3, $names.Count - 1))])
        $running = @{}
        foreach ($name in $some) {
            $case = $Cases[$name]
            $case.Tree = New-Tree $name $case.Programs
            foreach ($program in @($case.Keys | Where-Object { $_ -like 'tsr-*' })) { Set-Program $case.Tree $program $case[$program] }
            [void][IO.Directory]::CreateDirectory((Join-Path $case.Tree 'server\13-sentinels-bug-reports'))
            if ($case.ContainsKey('Paths')) { Write-LabText (Join-Path $case.Tree 'cache\test-paths.txt') $case.Paths }
            $running[$name] = Start-Lab $case.Tree $case.Options $(if ($case.ContainsKey('More')) { $case.More } else { @{} }) $(if ($case.ContainsKey('Shell')) { $case.Shell } else { $shell })
        }
        foreach ($name in $some) { $end[$name] = Wait-Run $running[$name] }
    }
    return $end
}

function Test-Runner {
    $every = 'guards,entry,cache,ffmpeg,runtime,store,import,mirror,rsync,windows,runner'
    $save = $image, $thumb
    $saves = $save + 'tsr-savedata-tests', 'tsr-savedata-param-tests'
    $reports = 'tsr-bug-report-tests', 'tsr-bug-report-feedback-tests', 'tsr-bug-report-ui-tests'
    $of566 = 'print save thumbnails: 566 checks, 0 failed'
    $of167 = 'print save pictures: 167 checks, 0 failed'
    $node = Join-Path $work 'node'
    Write-LabText (Join-Path $node 'node.cmd') "@echo off`r`nif not `"%FAKE_NODE%`"==`"`" echo not ok 4 - %FAKE_NODE%`r`necho # tests 131`r`nif not `"%FAKE_NODE%`"==`"`" exit /b 1`r`nexit /b 0`r`n"
    $script:standIns = New-StandIns (Join-Path $work 'stand-ins')
    $withNode = @{ PATH = "$node;$((Get-LabValues $work $script:standIns).PATH)" }
    $newer = Get-Command pwsh.exe -ErrorAction SilentlyContinue | Select-Object -First 1
    $cases = [ordered]@{
        both = @{ Options = '-Issue 7'; Programs = $save; $thumb = @($of566); $image = @('print optional: a note', $of167) }
        newer = @{ Options = '-Issue 7'; Programs = $save; $thumb = @($of566); $image = @('print optional: a note', $of167); Shell = $(if ($newer) { $newer.Source }) }
        crashed = @{ Options = '-Issue 7 -Platform Linux -TimeoutSeconds 2'; Programs = $save; $thumb = @('exit 139'); $image = @('hang') }
        noDistro = @{ Options = '-Issue 7'; Programs = $save; More = @{ FAKE_DISTRO = 'none' } }
        noLinux = @{ Options = '-Issue 7 -Platform Linux'; Programs = $save; More = @{ FAKE_DISTRO = 'none' } }
        broken = @{ Options = '-Issue 7 -Platform Windows'; Programs = $save; More = @{ FAKE_BROKEN = $image } }
        brokenLinux = @{ Options = '-Issue 7'; Programs = $save; More = @{ FAKE_LINUX_BROKEN = $image } }
        config = @{ Options = '-Issue 7 -Platform Windows'; Programs = $save; More = @{ FAKE_CONFIG = 'the toolchain is not here' } }
        unknown = @{ Options = '-Issue 99'; Programs = $save }
        group = @{ Options = '-Group SaveData -Platform Linux'; Programs = $saves }
        partial = @{ Options = '-Group UbuntuBuild'; Programs = @(); More = @{ FAKE_PARTS = $every.Replace('rsync', 'rsync=SKIPPED') } }
        failed = @{ Options = '-Group UbuntuBuild'; Programs = @(); More = @{ FAKE_PARTS = $every.Replace('cache', 'cache=FAIL') } }
        verbose = @{ Options = '-Issue 7 -Platform Linux -Verbose'; Programs = $save; $image = @($of167) }
        part = @{ Options = '-Issue 7 -Platform Linux'; Programs = $save; $image = @('print skipped: a check it owed', 'print filtered: 3 scenarios left out', "print not applicable: the other platform's", $of167) }
        nothing = @{ Options = '-Issue 7 -Platform Linux'; Programs = $save; $image = @('print skipped: a note', 'print save pictures: 0 checks, 0 failed'); Paths = "# this computer`r`nTSR_TEST_MOD_PACKAGE = C:\some where\a b.pkg`r`n" }
        list = @{ Options = '-Issue 7 -List'; Programs = $save }
        reports = @{ Options = '-Group BugReportAdmin'; Programs = $reports; More = $withNode }
        reportsFail = @{ Options = '-Group BugReportAdmin -Platform Windows'; Programs = $reports; More = $withNode + @{ FAKE_NODE = 'a migration that lost a report' } }
        reportsLinux = @{ Options = '-Group BugReportAdmin -Platform Linux'; Programs = $reports; More = $withNode + @{ FAKE_NOTE = 'a tool that is not here' } }
        reportsList = @{ Options = '-Group BugReportAdmin -List'; Programs = $reports }
        noNode = @{ Options = '-Group BugReportAdmin -Platform Windows'; Programs = $reports }
        reportsMixed = @{ Options = '-Group BugReportAdmin,SaveData -Platform Linux'; Programs = $reports + $saves; More = $withNode }
    }
    foreach ($case in $cases.Values) { if (-not $case.ContainsKey('More')) { $case.More = @{} }; if (-not $case.More.ContainsKey('FAKE_PARTS')) { $case.More = $case.More + @{ FAKE_PARTS = $every } }; foreach ($name in 'FAKE_NODE', 'FAKE_NOTE') { if (-not $case.More.ContainsKey($name)) { $case.More[$name] = '' } } }
    if (-not $newer) { $cases.Remove('newer'); [Console]::WriteLine('note: PowerShell 7 is not installed; only Windows PowerShell was tested') }
    $end = Invoke-Cases $cases
    foreach ($name in $cases.Keys) { if ($name -notlike '*list') { Check-LastLine $name $end[$name].Out $cases[$name].Tree } }

    foreach ($name in @('both', 'newer' | Where-Object { $cases.Contains($_) })) { Test-WholeRun $name $cases[$name].Tree $end[$name] }
    Check ($end.crashed.Code -eq 1 -and $end.crashed.Out -match "CRASH  Linux \| ${thumb}: exit code 139" -and $end.crashed.Out -match "TIMEOUT  Linux \| ${image}: timed out after 2 s") "a Linux crash and timeout: $($end.crashed.Out)"
    Check ($end.noDistro.Code -eq 3 -and $end.noDistro.Out -match '(?m)^Linux      BLOCKED 0/2' -and $end.noDistro.Out -match 'PARTIAL 2/4 \| 0 failures \| 2 blocked' -and $end.noDistro.Out -match 'UbuntuBuild is not a usable') "without UbuntuBuild the run is PARTIAL: $($end.noDistro.Out)"
    foreach ($pair in @('noDistro', 'PARTIAL'), @('noLinux', 'BLOCKED'), @('part', 'PARTIAL'), @('broken', 'FAIL'), @('config', 'BLOCKED'), @('partial', 'PARTIAL')) {
        foreach ($file in 'summary.txt', 'validation.log') { Check ((Read-RunFile $cases[$pair[0]].Tree $file).Contains("Result: $($pair[1])")) "$($pair[0]): $file says $($pair[1])" }
    }
    Check ($end.noLinux.Code -eq 3 -and $end.noLinux.Out -match 'BLOCKED 0/2') 'and BLOCKED when only Linux was asked for'
    $summary = Read-RunFile $cases.part.Tree 'summary.txt'
    Check ($end.part.Code -eq 3 -and $end.part.Out -match '(?m)^Linux      PARTIAL 1/2' -and $end.part.Out -match 'PARTIAL 1/2 \| 0 failures \| 1 partial' -and $end.part.Out -match "PARTIAL  Linux \| ${image}: 1 not checked: a check it owed") "a check left out inside a program that passed is told: $($end.part.Out)"
    Check ($summary -match "Not checked: 1\n  Linux \| ${image}: a check it owed\n" -and $summary -match "Left out on purpose: 1\n  Linux \| ${image}: 3 scenarios" -and $summary -match '1 passed, 0 failed, 0 skipped, 1 partial, 0 blocked, 2 planned') "what was owed and what was filtered are apart: $summary"
    Check ($end.broken.Code -eq 1 -and $end.broken.Out -match "FAIL  Windows \| ${image}: it did not build" -and $end.broken.Out -match "src\\a\.cpp:12:5: error: unknown type name 'x'" -and $end.broken.Out -match 'FAIL 1/2') "a compile error is named and the other program still runs: $($end.broken.Out)"
    Check ((Read-RunFile $cases.broken.Tree 'validation.log').Contains('   12 | x y;')) 'and the log keeps its context'
    Check (-not @(Get-LabRuns $cases.broken.Tree | Where-Object { $_ -match $image }).Count) 'and no older program is run in its place'
    Check ($end.brokenLinux.Code -eq 1 -and $end.brokenLinux.Out -match "FAIL  Linux \| ${image}: it did not build" -and $end.brokenLinux.Out -match 'FAIL 3/4') "nor on Linux: $($end.brokenLinux.Out)"
    Check ($end.config.Code -eq 3 -and $end.config.Out -match 'BLOCKED  Windows \| 2 suites: the toolchain is incomplete \(the toolchain is not here\)' -and $end.config.Out -notmatch 'PASS [1-9]') "a missing toolchain: $($end.config.Out)"
    Check ($end.unknown.Code -eq 1 -and $end.unknown.Out -match "Issue '99' has no tests here") "an unknown issue: $($end.unknown.Out)"
    Check ($end.group.Code -eq 0 -and $end.group.Out -match '(?m)^Linux      PASS    (\d)/\1\r$' -and $end.group.Out -match '\| SaveData\r' -and $end.group.Out -notmatch '(?m)^Windows ') "a group on one platform: $($end.group.Out)"
    Check ($end.partial.Code -eq 3 -and $end.partial.Out -match '(?m)^Shared     PARTIAL 10/11\r$' -and $end.partial.Out -match 'PARTIAL 10/11 \| 0 failures \| 1 skipped') "a skipped part: $($end.partial.Out)"
    Check ($end.failed.Code -eq 1 -and $end.failed.Out -match 'FAIL  Windows \| ubuntubuild-cache: .*the expected thing') "a failed part names what failed: $($end.failed.Out)"
    Check ($end.verbose.Code -eq 0 -and $end.verbose.Out.Contains('==> Mirroring the sources') -and $end.verbose.Out.Contains('167 checks')) '-Verbose shows the whole output'
    Check ($end.list.Code -eq 0 -and $end.list.Out -match '1 issue\(s\), 4 test\(s\)' -and $end.list.Out -notmatch 'Log: ' -and -not (Test-Path -LiteralPath (Join-Path $cases.list.Tree 'build\logs'))) '-List makes no run'
    Check ($end.nothing.Code -eq 3 -and $end.nothing.Out -match "SKIPPED  Linux \| ${image}: a note" -and $end.nothing.Out -match 'PARTIAL 1/2') "a test that checked nothing did not pass: $($end.nothing.Out)"
    Check ((Read-RunFile $cases.nothing.Tree 'validation.log').Contains('TSR_TEST_MOD_PACKAGE=/win/<TSR_TEST_MOD_PACKAGE>') -and (Read-RunFile $cases.both.Tree 'validation.log').Contains('TSR_TEST_MOD_PACKAGE="')) 'the paths of cache\test-paths.txt reach the tests, and only there'
    Test-SharedScripts $cases $end

    $before = Read-RunFile $cases.both.Tree 'validation.log'
    [void][IO.Directory]::CreateDirectory((Split-Path (Get-RunFile $cases.both.Tree 'x' 'run_007')))
    $again = Invoke-Lab $cases.both.Tree '-Issue 7'
    Check-LastLine 'again' $again.Out $cases.both.Tree 'run_008'
    Check ((Read-RunFile $cases.both.Tree 'validation.log') -ceq $before) 'numbering goes on after the highest run and earlier logs are untouched'
    Check ((Read-RunFile $cases.both.Tree 'validation.log' 'latest').Contains('run_008')) 'latest follows the newest run'
}

# One that passed on both platforms: the terminal, the log and the other files.
function Test-WholeRun([string]$Name, [string]$Tree, $End) {
    $log = Read-RunFile $Tree 'validation.log'
    Check ($End.Code -eq 0 -and $End.Out -match '(?m)^13 Sentinels: Aegis Rim \| Issue #7\r$' -and $End.Out -match '(?m)^Windows    PASS    2/2\r$' -and $End.Out -match '(?m)^Linux      PASS    2/2\r$' -and
        $End.Out -match '(?m)^PASS 4/4 \| 0 failures \| \d\d:\d\d\r$') "$($Name): the short result (exit $($End.Code)): $($End.Out) $($End.Err)"
    Check (@($End.Out -split "`n").Count -le 12 -and -not $End.Out.Contains([string][char]27) -and $End.Out -notmatch 'clang|ninja|Mirroring|checks') "$($Name): redirected output is short plain text"
    foreach ($text in 'Project:  13 Sentinels: Aegis Rim PC Port 9.8.7', 'Run:      run_001', 'Command:  test.ps1 -Issue 7', 'Scope:    Issue #7', 'Platforms: Windows, Linux', 'Limits: ', 'To run: 4', "Windows | ${image}: never ran to its end",
        'Linux toolchain: clang version 20', 'UbuntuBuild: Linux x86_64 20.04', 'ninja.exe -C ', '[4/4] Linking', "===== Linux | $image", 'optional: a note', 'Not checked: 0', 'Optional and absent: 2', '167 checks', 'Checks: 1466', 'Exit code: 0', 'Result: PASS') {
        Check ($log.Contains($text)) "$($Name): validation.log has '$text'"
    }
    $files = @(Get-ChildItem -LiteralPath (Join-Path $Tree 'build\logs') -Recurse -File)
    foreach ($file in $files) {
        $text = [IO.File]::ReadAllText($file.FullName)
        Check (-not $text.Contains($Tree) -and -not $text.Contains($Tree.Replace('\', '\\')) -and $text -notmatch [regex]::Escape($env:USERNAME)) "$($Name): $($file.Name) has neither the absolute path nor the user name"
    }
    foreach ($file in 'results.jsonl', 'recovered.json', 'sources.txt', 'inputs.txt', 'recipes.txt', "suites\linux_$image.log") { Check (Test-Path -LiteralPath (Get-RunFile $Tree $file)) "$($Name): the run has $file" }
    Check (((Read-RunFile $Tree 'summary.json') | ConvertFrom-Json).result -eq 'PASS') "$($Name): summary.json"
    Check (@(Get-ChildItem -LiteralPath (Join-Path $Tree 'build\logs\validation') -Directory).Count -eq 2) "$($Name): one run folder for both platforms, and latest"
    Check ((Read-RunFile $Tree 'validation.log' 'latest') -ceq $log) "$($Name): latest is a copy"
    Check ([IO.File]::ReadAllText((Join-Path $Tree 'build\test-history\timings.json')) -match "linux\|$image") "$($Name): the times are kept"
}

# Scripts about files both platforms share: once in a run, whatever the platforms.
function Test-SharedScripts([Collections.IDictionary]$Cases, [hashtable]$End) {
    $out = $End.reports.Out
    Check ($End.reports.Code -eq 0 -and $out -match '\| BugReportAdmin\r' -and $out -match '(?m)^Windows    PASS    3/3\r$' -and $out -match '(?m)^Linux      PASS    3/3\r$' -and $out -match '(?m)^Shared     PASS    2/2\r$' -and $out -match '(?m)^PASS 8/8 \| 0 failures \|') "BugReportAdmin runs on both platforms: $out"
    $log = Read-RunFile $Cases.reports.Tree 'validation.log'
    foreach ($script in @('worker-script', '21 checks'), @('bug-report-admin-service', '131 checks')) {
        Check ([regex]::Matches($log, "RESULT \w+ \| $($script[0]): ").Count -eq 1 -and $log -match "RESULT Windows \| $($script[0]): PASS .*$($script[1])" -and $out -notmatch 'SKIPPED') "$($script[0]) is shared: it ran once and nothing says it was skipped"
    }
    $out = $End.reportsLinux.Out
    Check ($End.reportsLinux.Code -eq 3 -and $out -match '(?m)^Linux      PASS    3/3\r$' -and $out -match '(?m)^Shared     PARTIAL 1/2\r$' -and $out -notmatch '(?m)^Windows  ') "the shared tests also belong to the Linux half: $out"
    Check ((Read-RunFile $Cases.reportsLinux.Tree 'summary.txt').Contains('SKIPPED: a tool that is not here')) 'what a script left out is in the summary'
    Check ($End.reportsList.Code -eq 0 -and $End.reportsList.Out -match '1 group\(s\), 8 test\(s\)' -and [regex]::Matches($End.reportsList.Out, '\[worker-script\]').Count -eq 1) "-List names a shared test once: $($End.reportsList.Out)"
    Check ($End.reportsFail.Code -eq 1 -and $End.reportsFail.Out -match 'FAIL  Windows \| bug-report-admin-service: .*a migration that lost a report' -and $End.reportsFail.Out -match 'FAIL 4/5') "a failed service test is named and the others still run: $($End.reportsFail.Out)"
    Check ($End.noNode.Code -eq 3 -and $End.noNode.Out -match 'BLOCKED  Windows \| bug-report-admin-service: Node\.js 22 or newer not found' -and $End.noNode.Out -match 'PARTIAL 4/5') "without Node.js the run is PARTIAL: $($End.noNode.Out)"
    Check ($End.reportsMixed.Code -eq 0 -and $End.reportsMixed.Out -match '(?m)^Shared     PASS    2/2\r$' -and $End.reportsMixed.Out -notmatch '(?m)^Windows  ') "several groups on one platform: $($End.reportsMixed.Out)"
}

$deadline = [DateTime]::UtcNow.AddSeconds($(if ($Part) { $TimeoutSeconds } else { $parts.Count * ($TimeoutSeconds + 10) }))
if (-not $Part) {
    $failed = 0
    $me = $PSCommandPath
    foreach ($name in $parts) {
        $running = Start-Run $shell "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$me`" -Part $name -TimeoutSeconds $TimeoutSeconds"
        $end = Wait-Run $running
        $lines = @("$($end.Out)`n$($end.Err)" -split "`r?`n" | Where-Object { $_ })
        $lines | ForEach-Object { [Console]::WriteLine($_) }
        if (-not @($lines -match "^(PASS|FAIL) ${name}: ").Count) { [Console]::WriteLine("FAIL ${name}: no result (exit code $($end.Code))"); $failed++ }
        elseif ($end.Code -ne 0) { $failed++ }
    }
    exit [int]($failed -gt 0)
}

if ($parts -notcontains $Part) { Stop-Tool "Unknown part '$Part'." }
try { [Console]::OutputEncoding = $utf8 } catch { $null = $_ }
$work = Join-Path ([IO.Path]::GetFullPath([IO.Path]::GetTempPath())) ('tsr-runner-' + [Guid]::NewGuid().ToString('N').Substring(0, 12))
New-Item -ItemType Directory -Path $work | Out-Null
try { & "Test-$Part" }
catch { $script:failures++; [Console]::WriteLine("  [$Part] stopped: $($_.Exception.Message) $($_.ScriptStackTrace -replace '\s+', ' ')") }
finally { Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue }
if ($script:failures) { [Console]::WriteLine("FAIL ${Part}: $script:failures of $script:checks checks failed"); exit 1 }
[Console]::WriteLine("PASS ${Part}: $script:checks checks")
exit 0
