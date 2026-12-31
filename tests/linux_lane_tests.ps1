# How the runner follows several programs in UbuntuBuild at once, on made-up output, and what it hands over there.
. (Join-Path $PSScriptRoot '..\tools\_parallel_tests.ps1')
. (Join-Path $PSScriptRoot '..\tools\_save_snapshot.ps1')

function Get-LaneEvents([string[]]$Lines, [string[]]$Names, [int]$Code = 0) {
    # Instead of the runner's own, whose marks belong to this test.
    function Send-Marker([string]$Kind, [object[]]$Fields) { $events.Add("$Kind $($Fields -join ' ')") }
    function Send-Begin([string]$Platform, [string]$Name) { }
    function Send-Info([string]$Name, [string]$Text) { $events.Add("info $Name $Text") }
    function Send-End([string]$Platform, [string]$Name, $Result, [double]$Seconds) { $events.Add("end $Name $($Result.State) $($Result.Checks) $([int]$Seconds)") }
    function Show-Line([string]$Line) { }
    $events = New-Object Collections.Generic.List[string]
    $path = Join-Path ([IO.Path]::GetTempPath()) ('tsr-lane-' + [guid]::NewGuid().ToString('n'))
    $lane = [pscustomobject]@{
        Entries = @($Names | ForEach-Object { [pscustomobject]@{ Platform = 'Linux'; Target = $_; State = '' } }); Tail = (New-Tail $path)
        Process = [pscustomobject]@{ HasExited = $true; ExitCode = $Code }; Clock = [Diagnostics.Stopwatch]::StartNew(); Limit = 100
        Queue = (New-Object System.Collections.Generic.Queue[object]); Test = ''; Building = $true; Broken = $false; Together = $false
        Lines = (New-Object System.Collections.Generic.List[string]); Done = $false; TimedOut = $false
    }
    try {
        [IO.File]::WriteAllText($path, ($Lines -join "`n") + "`n")
        Write-LinuxLane $lane
    } finally { [IO.File]::Delete($path) }
    return $events.ToArray()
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

# A group's own settings reach the parallel runner: with no program planned, nothing is built or run.
function Get-GroupStartProblem($Group) {
    function Send-Marker([string]$Kind, [object[]]$Fields) { }
    function Send-Info([string]$Name, [string]$Text) { }
    try { $code = Invoke-PlannedTests @() 1 $Group } catch { return $_.Exception.Message }
    if ($code -ne 0) { return "exit code $code" }
}

function Invoke-LinuxLaneTests {
    $failed = New-Object Collections.Generic.List[string]
    $count = @{ Checks = 0 }
    $check = { param([bool]$Holds, [string]$What) $count.Checks++; if (-not $Holds) { $failed.Add($What) } }
    $names = 'tsr-a', 'tsr-b', 'tsr-c'
    $start = 'TIME mirror 4', 'ninja: Entering directory', 'TIME build 31', 'TEST-START tsr-a', 'TEST-START tsr-b'
    $b = '==> Test tsr-b', 'b: 5 checks, 0 failed', '', 'TEST-RESULT tsr-b PASS 7 '
    $rest = 'TEST-START tsr-c', '==> Test tsr-a', 'FAILED: a line of the test itself', 'a: 9 checks, 1 failed', 'TEST-RESULT tsr-a FAIL 9 exit code 139'

    $events = @(Get-LaneEvents ($start + $b + $rest + '==> Test tsr-c' + 'c: 2 checks' + 'TEST-RESULT tsr-c PASS 1 ' + 'TIME tests 12') $names)
    & $check (($events -join '; ') -eq 'info Linux mirror 4 s; info Linux build 31 s; end build PASS  0; run Linux tsr-a; run Linux tsr-b; end tsr-b PASS 5 7; run Linux tsr-c; end tsr-a CRASH 9 9; end tsr-c PASS 2 1; info Linux tests 12 s') "three programs, two at once: $($events -join '; ')"
    $events = @(Get-LaneEvents ($start + $b + $rest) $names 1)
    & $check (@($events -match '^end tsr-c FAIL').Count -eq 1 -and @($events -match '^end ').Count -eq 4) 'a program without a result fails, once'
    $events = @(Get-LaneEvents (@('FAILED: a.o', 'ninja: build stopped') + $start + $b) $names 1)
    & $check (@($events -match '^end build FAIL').Count -eq 1) 'a build that fails is told'
    $events = @(Get-LaneEvents @('ERROR: rsync is missing') $names 1)
    & $check (@($events -match '^end build FAIL').Count -eq 1 -and @($events -match '^end tsr-\w FAIL').Count -eq 3) 'an end before the build fails everything'
    $events = @(Get-LaneEvents @('==> Test tsr-a', 'TEST-RESULT tsr-a PASS 1 ', '==> Test tsr-b', 'TEST-RESULT tsr-b PASS 1 ') $names[0..1])
    & $check (@($events -match '^run Linux').Count -eq 2) 'one after another, as other groups run'
    $order = @(Get-LongestFirst @('x', 'y', 'z' | ForEach-Object { [pscustomobject]@{ Target = $_ } }) @('z', 'gone') | ForEach-Object { $_.Target }) -join ''
    & $check ($order -eq 'zxy') "the longest first and none lost: $order"
    $order = @(Get-LongestFirst @('x', 'y' | ForEach-Object { [pscustomobject]@{ Target = $_ } }) @() | ForEach-Object { $_.Target }) -join ''
    & $check ($order -eq 'xy') "a group that names none first: $order"
    foreach ($group in [pscustomobject]@{ Number = 'made up'; Parallel = 2 }, $ptBrRun094Fixes) {
        $problem = Get-GroupStartProblem $group
        & $check (-not $problem) "group $($group.Number) without First starts: $problem"
    }

    $wanted = 'CMakeLists.txt', 'src/a b.c', ('src/' + [char]0x65E5 + '.c'), 'src/cache/kept.c', 'tools/_linux_env.sh'
    $sources = @(Get-MadeUpSources)
    & $check (-not @(Compare-Object $wanted @($sources -replace '^\d+ \d+ ', '')).Count -and @($sources -match '^7 \d{15,} ').Count -eq 4) "the sources Windows lists: $($sources -join '; ')"
    $sources = @(Get-MadeUpSources { param($text) $text.Replace("--exclude '/game'", '') })
    & $check (@($sources -match ' game/x$').Count -eq 1) 'counterproof: a folder without its rule is listed'

    $notes = @()
    $wsl = Get-WslProgram
    $problem = Get-LinuxProblem $wsl
    if ($problem) { $notes += "not covered: several programs at once, the save's path and the mirror of the changed sources in UbuntuBuild: $problem" }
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
            $process = Start-FileProcess $wsl $arguments $output
            $ended = $process.WaitForExit(120000)
            if (-not $ended) { Stop-ProcessTree $process }
            $lines = @(if (Test-Path -LiteralPath $output) { [IO.File]::ReadAllLines($output) })
            foreach ($line in $lines) { Show-Line $line }
            $inside = Get-CheckCount $lines
            & $check ($ended -and $process.ExitCode -eq 0 -and $inside -gt 0) "in UbuntuBuild: $(if (-not $ended) { 'timed out' } else { Get-FailureReason $lines "exit code $($process.ExitCode)" })"
            $count.Checks += $inside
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
