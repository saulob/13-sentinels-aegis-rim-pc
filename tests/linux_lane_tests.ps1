# How the runner follows UbuntuBuild, the order of a run on made-up plans, and what it hands over there. No program is built.
. (Join-Path $PSScriptRoot '..\tools\_save_snapshot.ps1')

# Instead of the runner's own marks, which would belong to this test.
$script:LaneFakes = {
    $events = New-Object Collections.Generic.List[string]
    function Send-Marker([string]$Kind, [object[]]$Fields) { if ($Kind -eq 'used') { $events.Add("used $($Fields -join ' ')") } }
    function Get-MeasuredUse([string]$Path) { @{} }
    function Save-MeasuredUse([string]$Path, [string]$Key, [long]$Peak, [string]$Of = '', [bool]$Over = $false) { $events.Add("measured $Key $Peak $Over") }
    function Send-Stage([string]$Platform, [string]$Text) { }
    function Send-Info([string]$Name, [string]$Text) { $events.Add("info $Name $Text") }
    function Send-Begin([string]$Platform, [string]$Name) { }
    function Send-End([string]$Platform, [string]$Name, $Result, [double]$Seconds) { $events.Add("end $Platform $Name $($Result.State) $($Result.Checks) $([int]$Seconds)") }
    function Show-Line([string]$Line) { }
    function Send-Order($s, [string]$Order) { $events.Add("order $Order") }
    function Get-FreeMemory { 100GB }
    function Get-CommitHeadroom { 100GB }
    function Start-Sleep { }
    function Stop-LinuxOwned([string]$Owner) { } # it would end the run this test belongs to
}
function New-LaneFake { [pscustomobject]@{ HasExited = $true; ExitCode = $Code } | Add-Member -PassThru ScriptMethod Dispose { } | Add-Member -PassThru ScriptMethod Stop { } | Add-Member -PassThru ScriptMethod WaitForExit { param($Most) $true } }
function New-LanePlan([string[]]$Rows) {
    foreach ($row in $Rows) {
        foreach ($name in $(if ($row -eq 'Shared') { 'gate', 'script' } else { 'base', 'panel', 'other' })) { [pscustomobject]@{ Row = $row; Platform = $(if ($row -eq 'Shared') { 'Windows' } else { $row }); Target = $name; State = ''; Reason = '' } }
    }
}

# What is made of UbuntuBuild's output while its build and three programs run.
function Get-LaneEvents([string[]]$Lines, [int]$Code = 0, [switch]$Building) {
    . $script:LaneFakes
    $folder = Join-Path ([IO.Path]::GetTempPath()) ('tsr-lane-' + [guid]::NewGuid().ToString('n'))
    try {
        [void][IO.Directory]::CreateDirectory($folder)
        [IO.File]::WriteAllText((Join-Path $folder 'out.txt'), ($Lines -join "`n") + "`n")
        $plan = @('tsr-a', 'tsr-b', 'tsr-c' | ForEach-Object { [pscustomobject]@{ Row = 'Linux'; Platform = 'Linux'; Target = $_; State = ''; Reason = '' } })
        $s = New-Schedule $plan 5 @() @() @() $folder
        $s.Linux = [pscustomobject]@{ Orders = ''; Tail = (New-Tail (Join-Path $folder 'out.txt')); Job = (New-LaneFake); Program = (New-LaneFake); Beat = [Diagnostics.Stopwatch]::StartNew(); Free = 0L; Held = 0L; Cpus = 4; Fixed = $false; Test = ''; Used = @{}
            Lines = (New-Object Collections.Generic.List[string]); Kept = (New-Object Collections.Generic.List[string]); Last = ''; Over = $false }
        foreach ($work in $s.Works) { if (-not $Building -or $work.Kind -ne 'program') { $work.State = 'running'; $work.Clock = [Diagnostics.Stopwatch]::StartNew(); $s.Active.Add($work) } }
        Step-Linux $s
        return $events.ToArray()
    } finally { [IO.Directory]::Delete($folder, $true) }
}

# The whole schedule of a made-up plan. $States has how a test ends, by "Row|name"; the builds make everything but $Broken.
function Get-ScheduledRun([hashtable]$States, [string[]]$Broken = @(), [string[]]$Rows = @('Windows', 'Linux', 'Shared'), [string[]]$Critical = @('gate', 'base')) {
    . $script:LaneFakes
    function Get-Outcome($Entry) { $key = "$($Entry.Row)|$($Entry.Target)"; $events.Add("run $key"); Result $(if ($States.ContainsKey($key)) { $States[$key] } else { 'PASS' }) "why $($Entry.Target)" }
    function Get-WorkUse($Work) { [pscustomobject]@{ Peak = 0L; Cpu = 0.0; Hit = $false; Left = 0; One = 0L; CpuMost = 0.0; Started = 0; Growth = $null } }
    function Show-ProgramOutput([string]$Path) { }
    function Set-Shares($s) { }
    function Complete-LaneBuild($s, $Work) { foreach ($entry in $Work.Entries) { $s.Built["$($Work.Platform)|$($entry.Target)"] = $Broken -notcontains $entry.Target }; $events.Add("build $($Work.Platform) $(@($Work.Entries | ForEach-Object { $_.Target }) -join '+')") }
    function Start-WindowsBuild($s, $Work) { }
    function Step-WindowsBuild($s, $Work) { Complete-LaneBuild $s $Work; $true }
    function Start-WindowsProgram($s, $Work) { if ($s.Built["Windows|$($Work.Entries[0].Target)"]) { Get-Outcome $Work.Entries[0] } else { Result 'FAIL' 'it did not build' } }
    function Start-Script($s, $Work) {
        $Work.Results = Join-Path $s.Folder "$($Work.Entries[0].Target).txt"
        [IO.File]::WriteAllText($Work.Results, (ConvertTo-Json @{ Name = $Work.Entries[0].Target; State = (Get-Outcome $Work.Entries[0]).State; Reason = "why $($Work.Entries[0].Target)"; Notes = @(); Checks = $null; Code = ''; Seconds = 1 } -Compress))
        $Work.Tail = New-Tail ''; $Work.Clock = [Diagnostics.Stopwatch]::StartNew(); $Work.Program = New-LaneFake
    }
    function Start-Linux($s, $Work) { $s.Linux = 'made up' }
    function Step-Linux($s) {
        foreach ($work in $s.Active.ToArray()) {
            if ($work.Platform -ne 'Linux') { continue }
            if ($work.Kind -eq 'program') { Complete-Program $s $work (Get-Outcome $work.Entries[0]) 1 $null } else { if ($work.Kind -eq 'build') { Complete-LaneBuild $s $work }; Complete-Build $s $work }
        }
    }
    $Code = 0
    $plan = @(New-LanePlan $Rows)
    $left = Invoke-Schedule $plan 5 @('gate', 'base', 'panel', 'other', 'script') @('gate', 'base', 'panel') $Critical
    [pscustomobject]@{ Events = @($events -match '^(run|build)'); Builds = @($events -match '^end \w+ build'); Told = (@($plan | ForEach-Object { "$($_.Row.Substring(0, 1))$($_.Target)=$($_.State)" }) -join ' '); Exit = (Get-IssueExitCode $plan); Reasons = @($plan | ForEach-Object { "$($_.Reason)" }); Left = $left }
}

# The sources Windows lists for the mirror of a made-up checkout with the rules of tools/_linux_env.sh, as $Rules changes them.
function Get-MadeUpSources([scriptblock]$Rules = { param($text) $text }) {
    $tree = Join-Path $root ('build\test-linux-lane\list ' + [char]0xE9 + [char]0x65E5 + ' ' + [guid]::NewGuid().ToString('n'))
    try {
        foreach ($name in 'CMakeLists.txt', 'src\a b.c', ('src\' + [char]0x65E5 + '.c'), 'src\cache\kept.c', '.git\x', 'game\x', 'user\x', 'cache\x', 'logs\x', 'build\x', 'dist\x', 'out\x', '.venv\x', 'tools\__pycache__\x', '.ub-lastuse') {
            [void][IO.Directory]::CreateDirectory((Split-Path (Join-Path $tree $name) -Parent))
            [IO.File]::WriteAllText((Join-Path $tree $name), 'made up')
        }
        [void][IO.Directory]::CreateDirectory((Join-Path $tree 'tools'))
        [IO.File]::WriteAllText((Join-Path $tree 'tools\_linux_env.sh'), (& $Rules ([IO.File]::ReadAllText((Join-Path $root 'tools\_linux_env.sh')))))
        return @(Get-MirroredFiles $tree)
    } finally { if (Test-Path -LiteralPath $tree) { Remove-Tree $tree } }
}

function Invoke-LinuxLaneTests {
    $failed = New-Object Collections.Generic.List[string]
    $count = @{ Checks = 0 }
    $check = { param([bool]$Holds, [string]$What) $count.Checks++; if (-not $Holds) { $failed.Add($What) } }
    $start = 'TIME mirror 4', 'LIMITS made up', 'READY', '[1/2] a', '[2/2] b', 'BUILT 31'
    $b = '==> Test tsr-b', 'b: 5 checks, 0 failed', '', 'TEST-USED tsr-b 3 0', 'TEST-RESULT tsr-b PASS 7 '
    $a = '==> Test tsr-a', 'FAILED: a line of the test itself', 'BUILT 9', 'a: 9 checks, 1 failed', 'TEST-RESULT tsr-a FAIL 9 exit code 139'
    $c = '==> Test tsr-c', 'c: 2 checks', 'TEST-RESULT tsr-c PASS 1 '

    $events = @(Get-LaneEvents ($start + $b + $a + 'USE 8000 100 1 1' + $c) 0)
    & $check (@($events -match '^end') -join '; ' -eq 'end Linux build PASS  0; end Linux tsr-b PASS 5 7; end Linux tsr-a CRASH 9 9; end Linux tsr-c PASS 2 1') "a build and three programs: $($events -join '; ')"
    & $check (@($events -match '^info').Count -eq 2) 'its times and limits are told'
    $events = @(Get-LaneEvents ($start + $b + $a + 'ERROR: it went away') 1)
    & $check (@($events -match '^end Linux tsr-c INTERRUPTED').Count -eq 1 -and @($events -match '^end ').Count -eq 4) "a program without a result has none, once: $($events -join '; ')"
    $events = @(Get-LaneEvents @('READY', 'BROKEN tsr-b', 'BUILT 3') 0 -Building)
    & $check (@($events -match '^end Linux build FAIL').Count -eq 1) "a build that fails is told: $($events -join '; ')"
    $events = @(Get-LaneEvents @('ERROR: rsync is missing') 1 -Building)
    & $check (@($events -match '^end Linux build FAIL').Count -eq 1 -and @($events -match '^end Linux tsr-\w BLOCKED').Count -eq 3) "an end before the build blocks everything: $($events -join '; ')"
    $events = @(Get-LaneEvents ($start + '==> Test tsr-a' + 'TEST-USED tsr-a 3 1' + 'TEST-RESULT tsr-a FAIL 1 reached its memory limit of 4096 MB' + $b + $c) 0)
    & $check (-not @($events -match '^end Linux tsr-a FAIL').Count -and @($events -match '^measured Linux\|tsr-a \d+ True$').Count -eq 1) "one that reached its memory limit gets another run with more: $($events -join '; ')"
    $events = @(Get-LaneEvents ($start + $a + '==> Test tsr-b' + 'TEST-USED tsr-b 3 0 700 650 07 the large one' + 'TEST-RESULT tsr-b PASS 7 ' + $c) 0)
    & $check (@($events -match '^used Linux tsr-b 734003200 3\.0 light \d+ \d+ 0 0\.0 0 0 681574400 07 the large one$').Count -eq 1 -and @($events -match '^measured Linux\|tsr-b 734003200 False$').Count -eq 1) "what it took there and where it grew is told and kept: $($events -join '; ')"

    $run = Get-ScheduledRun @{}
    & $check ($run.Told -notmatch 'BLOCKED|=( |$)' -and $run.Exit -eq 0 -and -not $run.Left) "nothing is lost when they pass: $($run.Told) $($run.Left)"
    $place = { param($event) [Array]::IndexOf($run.Events, $event) }
    & $check ($run.Events.Count -eq 12 -and (& $place 'run Shared|gate') -eq 0 -and (& $place 'run Windows|panel') -lt (& $place 'build Windows other') -and (& $place 'run Linux|panel') -lt (& $place 'build Linux other') -and (& $place 'run Shared|script') -gt (& $place 'run Windows|panel')) "first the quick checks, then the rest: $($run.Events -join '; ')"
    $run = Get-ScheduledRun @{ 'Shared|gate' = 'FAIL' }
    & $check ($run.Told -eq 'Wbase=BLOCKED Wpanel=BLOCKED Wother=BLOCKED Lbase=BLOCKED Lpanel=BLOCKED Lother=BLOCKED Sgate=FAIL Sscript=BLOCKED' -and $run.Exit -eq 1 -and $run.Events.Count -eq 1) "a critical script stops everything before a build: $($run.Told) $($run.Events -join '; ')"
    & $check (@($run.Reasons -match 'the first checks stopped the run: gate: why gate').Count -eq 7) 'and each says why'
    foreach ($state in 'FAIL', 'CRASH', 'TIMEOUT') {
        $run = Get-ScheduledRun @{ 'Windows|base' = $state } @() @('Windows', 'Shared')
        & $check ($run.Told -eq "Wbase=$state Wpanel=BLOCKED Wother=BLOCKED Sgate=PASS Sscript=BLOCKED" -and $run.Exit -eq 1) "a critical program that ends with $state stops its only platform: $($run.Told)"
    }
    $run = Get-ScheduledRun @{ 'Windows|base' = 'FAIL' }
    & $check ($run.Told -match 'Wother=BLOCKED' -and $run.Told -match 'Lother=PASS' -and $run.Told -match 'Sscript=PASS') "the other platform and the scripts go on: $($run.Told)"
    $run = Get-ScheduledRun @{ 'Windows|panel' = 'FAIL' }
    & $check ($run.Told -notmatch 'BLOCKED' -and $run.Told -match 'Wpanel=FAIL' -and $run.Exit -eq 1) "a failure that concerns only itself stops nothing: $($run.Told)"
    $run = Get-ScheduledRun @{ 'Shared|gate' = 'PARTIAL'; 'Windows|base' = 'SKIPPED' }
    & $check ($run.Told -notmatch 'BLOCKED' -and $run.Exit -eq 3) "what is missing here stops nothing: $($run.Told)"
    $run = Get-ScheduledRun @{} @('panel') @('Windows')
    & $check ($run.Told -match 'Wother=BLOCKED' -and @($run.Builds -match 'Windows build FAIL').Count -eq 1) "a first program that does not build stops the platform: $($run.Told) $($run.Builds -join '; ')"

    $wanted = 'CMakeLists.txt', 'src/a b.c', ('src/' + [char]0x65E5 + '.c'), 'src/cache/kept.c', 'tools/_linux_env.sh'
    $sources = @(Get-MadeUpSources)
    & $check (-not @(Compare-Object $wanted @($sources -replace '^\d+ \d+ ', '')).Count -and @($sources -match '^7 \d{15,} ').Count -eq 4) "the sources Windows lists: $($sources -join '; ')"
    $sources = @(Get-MadeUpSources { param($text) $text.Replace("--exclude '/game'", '') })
    & $check (@($sources -match ' game/x$').Count -eq 1) 'counterproof: a folder without its rule is listed'

    $notes = @()
    $wsl = Get-WslProgram
    $problem = Get-LinuxProblem $wsl
    if ($problem) { $notes += "not covered: programs by orders and their limits, the save's path and the mirror of the changed sources in UbuntuBuild: $problem" }
    else {
        $work = Join-Path $root ("build\test-linux-lane\it's a sav" + [char]0xE9 + ' ' + [char]0x30BB + ' (1) & ' + [guid]::NewGuid().ToString('n'))
        $before = $env:TSR_TEST_SAVEDATA
        try {
            [void][IO.Directory]::CreateDirectory((Join-Path $work 'SAVEDATA00'))
            $data = Join-Path $work 'SAVEDATA00\ROBO13.DAT'
            [IO.File]::WriteAllBytes($data, [byte[]](1..255))
            $env:TSR_TEST_SAVEDATA = $work
            $output = Join-Path $work 'out.log'
            $arguments = "-d UbuntuBuild --exec /usr/bin/env $((Get-LinuxTestPaths $wsl) -join ' ') /bin/bash `"$(ConvertTo-LinuxPath $wsl $root)/tests/linux_lane_tests.sh`" $((Get-FileHash -LiteralPath $data -Algorithm SHA256).Hash)"
            $code = Invoke-ToFile $wsl $arguments $output '' 240
            $lines = @(if (Test-Path -LiteralPath $output) { [IO.File]::ReadAllLines($output) })
            foreach ($line in $lines) { Show-Line $line }
            $inside = Get-CheckCount $lines
            & $check ($code -eq 0 -and $inside -gt 0) "in UbuntuBuild: $(Get-FailureReason $lines "exit code $code")"
            $count.Checks += $inside
            $notes += @($lines -match '^not covered: ')
            # The mirror with the real rsync, which this computer's own bash may not have.
            $mirror = Invoke-Program $wsl "-d UbuntuBuild --exec /bin/bash `"$(ConvertTo-LinuxPath $wsl $root)/tests/ubuntubuild_tests.sh`" mirror rsync" 120
            $inside = Get-CheckCount $mirror.Lines
            & $check ($mirror.Code -eq 0 -and @($mirror.Lines -match '^PASS (mirror|rsync): ').Count -eq 2 -and $inside -ge 25) "the mirror: $(Get-FailureReason $mirror.Lines "exit code $($mirror.Code)")"
            $count.Checks += $inside
        } finally {
            $env:TSR_TEST_SAVEDATA = $before
            if (Test-Path -LiteralPath $work) { Remove-Tree $work }
        }
    }
    $notes = @("note: linux lane: $($count.Checks) checks, $($failed.Count) failed") + $notes
    if ($failed.Count) { return Result 'FAIL' ($failed -join '; ') $notes $count.Checks }
    return Get-PassResult $notes $count.Checks
}
