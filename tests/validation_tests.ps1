# The test runner itself, for tools\test.ps1 -Group TestRunner: progress, ETA, history, processes, privacy, run folders and
# tools\test.ps1 on synthetic trees in a temporary folder. Nothing is built, no distribution is started and no real suite
# runs. Without -Part every part runs at once, and each prints one "STATE part: text" line.
[CmdletBinding()]
param([string]$Part = '', [int]$TimeoutSeconds = 150)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$tools = Join-Path $root 'tools'
. (Join-Path $tools '_validation.ps1')

$utf8 = New-Object Text.UTF8Encoding($false)
$shell = Get-ValidationShell
$system = Join-Path $env:SystemRoot 'System32'
$parts = 'format', 'history', 'streams', 'privacy', 'runs', 'runner'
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

# A tree with the real runner; what would build, download or start WSL is replaced.
function New-Tree([string]$Name) {
    $tree = Join-Path $work ('{0} Se{1}{2}o {3}{4} tree' -f $Name, [char]0xE7, [char]0xE3, [char]0x65E5, [char]0x672C)
    foreach ($folder in 'tools', 'tests', 'build\cmake\clang64\bin') { New-Item -ItemType Directory -Force -Path (Join-Path $tree $folder) | Out-Null }
    foreach ($file in 'test.ps1', '_issue_tests.ps1', 'release-inputs.ps1', '_validation.ps1', '_progress.ps1', '_test_history.ps1', '_test_runner.ps1') {
        Copy-Item -LiteralPath (Join-Path $tools $file) (Join-Path $tree 'tools')
    }
    Write-Text (Join-Path $tree 'CMakeLists.txt') "project(thirteen_sentinels_aegis_rim_pc VERSION 9.8.7 LANGUAGES C CXX)`n"
    Write-Script (Join-Path $tree 'tools\_common.ps1') ([IO.File]::ReadAllText((Join-Path $tools '_common.ps1')) + @'

function Get-ToolchainStatus([string]$Name) { @{ Ready = $true; Bin = $env:SystemRoot; Missing = @() } }
function Resolve-Toolchain([string]$Requested) { if ($env:FAKE_CONFIG) { Stop-Tool $env:FAKE_CONFIG }; Get-ToolchainStatus 'clang64' }
function Sync-GpuDependencies { }
function clang { 'clang version 99.0.0' }
function ninja {
    '[0/2] Re-checking globbed directories...'
    '[1/2] Re-running CMake...'
    '[1/4] Building CXX object a.cpp.obj'
    $global:LASTEXITCODE = [int]($env:FAKE_BROKEN -and $args -contains $env:FAKE_BROKEN)
    if ($global:LASTEXITCODE) { "$script:RepoRoot\src\a.cpp:12:5: error: unknown type name 'x'"; '   12 | x y;'; 'ninja: build stopped: subcommand failed.' }
    '[4/4] Linking CXX executable a.exe'
}
Set-Alias wsl.exe $env:FAKE_WSL -Scope Script
'@)
    Write-Text (Join-Path $tree 'build\cmake\clang64\build.ninja') ''
    Write-Text (Join-Path $tree 'build\cmake\clang64\CMakeCache.txt') "CMAKE_BUILD_TYPE:STRING=RelWithDebInfo`n"
    foreach ($target in 'tsr-save-thumbnail-tests', 'tsr-save-image-tests', 'tsr-savedata-tests', 'tsr-bug-report-tests', 'tsr-bug-report-feedback-tests', 'tsr-bug-report-ui-tests') { Copy-Item -LiteralPath (Join-Path $system 'hostname.exe') (Join-Path $tree "build\cmake\clang64\bin\$target.exe") }
    Write-Script (Join-Path $tree 'tests\ubuntubuild_tests.ps1') @'
foreach ($part in $env:FAKE_PARTS -split ',') { $name, $state = $part -split '='; if ($state -eq 'FAIL') { "  [$name] the expected thing" }; "$(if ($state) { $state } else { 'PASS' }) ${name}: 5 checks" }
if ($env:FAKE_PARTS -match 'FAIL') { exit 1 }
'@
    Write-Script (Join-Path $tree 'tests\worker_script_tests.ps1') "if (`$env:FAKE_NOTE) { Write-Host `"SKIPPED: `$env:FAKE_NOTE`" }`r`nWrite-Host 'worker script tests passed (21 checks)'`r`n"
    return $tree
}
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

function Test-Runner {
    $every = 'guards,entry,cache,ffmpeg,runtime,store,import,mirror,rsync,windows,runner'
    $wsl = Join-Path $work 'wsl.cmd'
    [IO.File]::WriteAllText($wsl, (@'
@echo off
if "%FAKE_DISTRO%"=="" echo There is no distribution with the supplied name.& exit /b 1
if "%~4"=="/bin/sh" echo Linux x86_64 20.04
if "%~4"=="/usr/bin/wslpath" echo /wsl/tree
if "%~4"=="/usr/bin/env" type "%FAKE_OUTPUT%"& exit /b %FAKE_LINUX_EXIT%
exit /b 0
'@ -replace "`r?`n", "`r`n") + "`r`n")
    $passed = "`n==> Mirroring the sources`n`n==> Toolchain clang version 20, RelWithDebInfo`n[1/2] a`n[2/2] b`n==> Test tsr-save-thumbnail-tests`nsave thumbnails: 566 checks, 0 failed`nTEST-RESULT tsr-save-thumbnail-tests PASS 2 `n" +
        "==> Test tsr-save-image-tests`noptional: a note`nsave pictures: 167 checks, 0 failed`nTEST-RESULT tsr-save-image-tests PASS 1 `n"
    $node = Join-Path $work 'node'
    New-Item -ItemType Directory -Path $node | Out-Null
    [IO.File]::WriteAllText((Join-Path $node 'node.cmd'), "@echo off`r`nif not `"%FAKE_NODE%`"==`"`" echo not ok 4 - %FAKE_NODE%`r`necho # tests 131`r`nif not `"%FAKE_NODE%`"==`"`" exit /b 1`r`nexit /b 0`r`n")
    $reports = "`n==> Toolchain clang version 20, RelWithDebInfo`n" + -join @('tsr-bug-report-tests', 'tsr-bug-report-feedback-tests', 'tsr-bug-report-ui-tests' | ForEach-Object { "==> Test $_`nreports: 90 checks, 0 failed`nTEST-RESULT $_ PASS 1 `n" })
    $newer = Get-Command pwsh.exe -ErrorAction SilentlyContinue | Select-Object -First 1
    $cases = [ordered]@{
        both = @{ Options = '-Issue 7' }
        newer = @{ Options = '-Issue 7'; Shell = $(if ($newer) { $newer.Source }) }
        crashed = @{ Options = '-Issue 7 -Platform Linux'; Output = $passed.Replace('tests PASS 2 ', 'tests FAIL 2 exit code 139').Replace('tests PASS 1 ', 'tests FAIL 9 timed out after 9 s'); FAKE_LINUX_EXIT = '1' }
        noDistro = @{ Options = '-Issue 7'; FAKE_DISTRO = '' }
        noLinux = @{ Options = '-Issue 7 -Platform Linux'; FAKE_DISTRO = '' }
        broken = @{ Options = '-Issue 7 -Platform Windows'; FAKE_BROKEN = 'tsr-save-image-tests' }
        config = @{ Options = '-Group SaveData'; FAKE_CONFIG = 'the toolchain is not here' }
        unknown = @{ Options = '-Issue 99' }
        group = @{ Options = '-Group SaveData' }
        partial = @{ Options = '-Group UbuntuBuild'; FAKE_PARTS = $every.Replace('rsync', 'rsync=SKIPPED') }
        failed = @{ Options = '-Group UbuntuBuild'; FAKE_PARTS = $every.Replace('cache', 'cache=FAIL') }
        verbose = @{ Options = '-Issue 7 -Platform Linux -Verbose' }
        part = @{ Options = '-Issue 7 -Platform Linux'; Output = $passed.Replace('optional: a note', "skipped: a check it owed`nfiltered: 3 scenarios left out`nnot applicable: the other platform's") }
        list = @{ Options = '-Issue 7 -List' }
        reports = @{ Options = '-Group BugReportAdmin'; Output = $reports; Node = "$node;$env:PATH" }
        reportsFail = @{ Options = '-Group BugReportAdmin -Platform Windows'; FAKE_NODE = 'a migration that lost a report'; Node = "$node;$env:PATH" }
        reportsLinux = @{ Options = '-Group BugReportAdmin -Platform Linux'; Output = $reports; Node = "$node;$env:PATH"; FAKE_NOTE = 'a tool that is not here' }
        reportsList = @{ Options = '-Group BugReportAdmin -List' }
        noNode = @{ Options = '-Group BugReportAdmin -Platform Windows'; Node = "$env:SystemRoot\System32;$env:SystemRoot;$env:SystemRoot\System32\WindowsPowerShell\v1.0" }
        reportsMixed = @{ Options = '-Group BugReportAdmin,SaveData -Platform Linux' }
        paths = @{ Options = '-Issue 7 -Platform Linux'; Output = $passed.Replace('167 checks', '0 checks').Replace('optional: a note', 'skipped: a note'); Paths = "# this computer`r`nTSR_TEST_MOD_PACKAGE = C:\some where\a b.pkg`r`n" }
    }
    if (-not $newer) { $cases.Remove('newer'); [Console]::WriteLine('note: PowerShell 7 is not installed; only Windows PowerShell was tested') }
    $running = @{}
    foreach ($name in $cases.Keys) {
        $case = $cases[$name]
        $case.Tree = New-Tree $name
        $output = Join-Path $case.Tree 'linux.txt'
        Write-Text $output $(if ($case.ContainsKey('Output')) { $case.Output } else { $passed })
        $case.Values = @{ FAKE_WSL = $wsl; FAKE_OUTPUT = $output; FAKE_DISTRO = 'UbuntuBuild'; FAKE_LINUX_EXIT = '0'; FAKE_BROKEN = ''; FAKE_CONFIG = ''; FAKE_PARTS = $every; FAKE_NODE = ''; FAKE_NOTE = ''; TSR_TEST_IMAGES = ''; TSR_TEST_MOD_PACKAGE = ''; TSR_TEST_GAMES = ''; TSR_PROGRESS = ''; TSR_PROGRESS_WIDTH = '' }
        foreach ($key in @($case.Keys | Where-Object { $_ -like 'FAKE_*' })) { $case.Values[$key] = $case[$key] }
        if ($case.ContainsKey('Node')) {
            $case.Values.PATH = $case.Node
            New-Item -ItemType Directory -Path (Join-Path $case.Tree 'server\13-sentinels-bug-reports') -Force | Out-Null
        }
        if ($case.ContainsKey('Paths')) {
            New-Item -ItemType Directory -Path (Join-Path $case.Tree 'cache') | Out-Null
            Write-Text (Join-Path $case.Tree 'cache\test-paths.txt') $case.Paths
        }
        $case.Program = if ($case.ContainsKey('Shell')) { $case.Shell } else { $shell }
        $case.Line = "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$(Join-Path $case.Tree 'tools\test.ps1')`" $($case.Options)"
        $running[$name] = Start-Run $case.Program $case.Line $case.Values $env:SystemRoot
    }
    $end = @{}
    foreach ($name in $cases.Keys) { $end[$name] = Wait-Run $running[$name] }
    foreach ($name in $cases.Keys) { if ($name -notlike '*list') { Check-LastLine $name $end[$name].Out $cases[$name].Tree } }

    foreach ($name in @('both', 'newer' | Where-Object { $cases.Contains($_) })) {
        $out = $end[$name].Out
        $log = Read-RunFile $cases[$name].Tree 'validation.log'
        Check ($end[$name].Code -eq 0 -and $out -match "(?m)^13 Sentinels: Aegis Rim \| Issue #7\r$" -and $out -match '(?m)^Windows    PASS    2/2\r$' -and $out -match '(?m)^Linux      PASS    2/2\r$' -and
            $out -match '(?m)^PASS 4/4 \| 0 failures \| \d\d:\d\d\r$') "$($name): the short result (exit $($end[$name].Code)): $out $($end[$name].Err)"
        Check (@($out -split "`n").Count -le 12 -and -not $out.Contains([string][char]27) -and $out -notmatch 'clang|ninja|Mirroring|checks') "$($name): redirected output is short plain text"
        foreach ($text in 'Project:  13 Sentinels: Aegis Rim PC Port 9.8.7', 'Run:      run_001', 'Command:  test.ps1 -Issue 7', 'Scope:    Issue #7', 'Platforms: Windows, Linux', 'Windows toolchain: clang version 99', 'Windows configuration: RelWithDebInfo',
            'Linux toolchain: clang version 20', 'UbuntuBuild: Linux x86_64 20.04', '> & ninja', '[4/4] Linking', '===== Linux | tsr-save-image-tests', 'optional: a note', 'Not checked: 0', 'Optional and absent: 1', '167 checks', 'Checks: 733', 'Exit code: 0', 'Result: PASS') {
            Check ($log.Contains($text)) "$($name): validation.log has '$text'"
        }
        $everything = -join @(Get-ChildItem -LiteralPath (Join-Path $cases[$name].Tree 'build\logs') -Recurse -File | ForEach-Object { [IO.File]::ReadAllText($_.FullName) })
        Check (-not $everything.Contains($cases[$name].Tree) -and -not $everything.Contains($cases[$name].Tree.Replace('\', '\\')) -and $everything -notmatch [regex]::Escape($env:USERNAME)) "$($name): no file of the run holds the absolute path or the user name"
        Check ((Test-Path -LiteralPath (Get-RunFile $cases[$name].Tree 'suites\linux_tsr-save-image-tests.log')) -and ((Read-RunFile $cases[$name].Tree 'summary.json') | ConvertFrom-Json).result -eq 'PASS') "$($name): suites and summary.json"
        Check (@(Get-ChildItem -LiteralPath (Join-Path $cases[$name].Tree 'build\logs\validation') -Directory).Count -eq 2) "$($name): one run folder for both platforms, and latest"
        Check ((Read-RunFile $cases[$name].Tree 'validation.log' 'latest') -ceq $log) "$($name): latest is a copy"
        Check ([IO.File]::ReadAllText((Join-Path $cases[$name].Tree 'build\test-history\timings.json')) -match 'linux\|tsr-save-image-tests') "$($name): the times are kept"
    }
    Check ($end.crashed.Code -eq 1 -and $end.crashed.Out -match 'CRASH  Linux \| tsr-save-thumbnail-tests: exit code 139' -and $end.crashed.Out -match 'TIMEOUT  Linux \| tsr-save-image-tests: timed out after 9 s') "a Linux crash and timeout: $($end.crashed.Out)"
    Check ($end.noDistro.Code -eq 3 -and $end.noDistro.Out -match '(?m)^Linux      BLOCKED 0/2' -and $end.noDistro.Out -match 'PARTIAL 2/4 \| 0 failures \| 2 blocked' -and $end.noDistro.Out -match 'UbuntuBuild is not a usable') "without UbuntuBuild the run is PARTIAL: $($end.noDistro.Out)"
    foreach ($pair in @('noDistro', 'PARTIAL'), @('noLinux', 'BLOCKED'), @('part', 'PARTIAL'), @('broken', 'FAIL'), @('config', 'FAIL'), @('partial', 'PARTIAL')) {
        foreach ($file in 'summary.txt', 'validation.log') { Check ((Read-RunFile $cases[$pair[0]].Tree $file).Contains("Result: $($pair[1])")) "$($pair[0]): $file says $($pair[1])" }
    }
    Check ($end.noLinux.Code -eq 3 -and $end.noLinux.Out -match 'BLOCKED 0/2') 'and BLOCKED when only Linux was asked for'
    $summary = Read-RunFile $cases.part.Tree 'summary.txt'
    Check ($end.part.Code -eq 3 -and $end.part.Out -match '(?m)^Linux      PARTIAL 1/2' -and $end.part.Out -match 'PARTIAL 1/2 \| 0 failures \| 1 partial' -and $end.part.Out -match 'PARTIAL  Linux \| tsr-save-image-tests: 1 not checked: a check it owed') "a check left out inside a program that passed is told: $($end.part.Out)"
    Check ($summary -match 'Not checked: 1\n  Linux \| tsr-save-image-tests: a check it owed\n' -and $summary -match 'Left out on purpose: 1\n  Linux \| tsr-save-image-tests: 3 scenarios' -and $summary -match '1 passed, 0 failed, 0 skipped, 1 partial, 0 blocked, 2 planned') "what was owed and what was filtered are apart: $summary"
    Check ($end.broken.Code -eq 1 -and $end.broken.Out -match 'FAIL  Windows \| tsr-save-image-tests: it did not build' -and $end.broken.Out -match "src\\a\.cpp:12:5: error: unknown type name 'x'" -and $end.broken.Out -match 'FAIL 1/2') "a compile error is named: $($end.broken.Out)"
    Check ((Read-RunFile $cases.broken.Tree 'validation.log').Contains('   12 | x y;')) 'and the log keeps its context'
    Check ($end.config.Code -eq 1 -and $end.config.Out -match 'ERROR  error: the toolchain is not here' -and $end.config.Out -notmatch '100%|PASS [1-9]') "a configuration error: $($end.config.Out)"
    Check ($end.unknown.Code -eq 1 -and $end.unknown.Out -match "Issue '99' has no tests here") "an unknown issue: $($end.unknown.Out)"
    Check ($end.group.Code -eq 0 -and $end.group.Out -match '(?m)^SaveData   PASS    2/2\r$' -and $end.group.Out -match '\| SaveData\r') "a group: $($end.group.Out)"
    Check ($end.partial.Code -eq 0 -and $end.partial.Out -match 'PARTIAL 10/11 \| 0 failures \| 1 skipped') "a skipped part: $($end.partial.Out)"
    Check ($end.failed.Code -eq 1 -and $end.failed.Out -match 'FAIL  Windows \| ubuntubuild-cache: .*the expected thing') "a failed part names what failed: $($end.failed.Out)"
    Check ($end.verbose.Code -eq 0 -and $end.verbose.Out.Contains('==> Mirroring the sources') -and $end.verbose.Out.Contains('167 checks')) '-Verbose shows the whole output'
    Check ($end.list.Code -eq 0 -and $end.list.Out -match '1 issue\(s\), 4 test\(s\)' -and $end.list.Out -notmatch 'Log: ' -and -not (Test-Path -LiteralPath (Join-Path $cases.list.Tree 'build\logs'))) '-List makes no run'

    Check ($end.reports.Code -eq 0 -and $end.reports.Out -match '\| BugReportAdmin\r' -and $end.reports.Out -match '(?m)^Windows    PASS    3/3\r$' -and $end.reports.Out -match '(?m)^Linux      PASS    3/3\r$' -and
        $end.reports.Out -match '(?m)^Shared     PASS    2/2\r$' -and $end.reports.Out -match '(?m)^PASS 8/8 \| 0 failures \|') "BugReportAdmin runs on both platforms: $($end.reports.Out)"
    $log = Read-RunFile $cases.reports.Tree 'validation.log'
    foreach ($script in @('worker-script', '21 checks'), @('bug-report-admin-service', '131 checks')) {
        Check ([regex]::Matches($log, "RESULT \w+ \| $($script[0]): ").Count -eq 1 -and $log -match "RESULT Windows \| $($script[0]): PASS .*$($script[1])" -and $end.reports.Out -notmatch 'SKIPPED') "$($script[0]) is shared: it ran once and nothing says it was skipped"
    }
    Check ($end.reportsLinux.Code -eq 3 -and $end.reportsLinux.Out -match '(?m)^Linux      PASS    3/3\r$' -and $end.reportsLinux.Out -match '(?m)^Shared     PARTIAL 1/2\r$' -and $end.reportsLinux.Out -notmatch '(?m)^Windows  ') "the shared tests also belong to the Linux half: $($end.reportsLinux.Out)"
    Check ((Read-RunFile $cases.reportsLinux.Tree 'summary.txt').Contains('SKIPPED: a tool that is not here')) 'what a script left out is in the summary'
    Check ($end.reportsList.Code -eq 0 -and $end.reportsList.Out -match '1 group\(s\), 8 test\(s\)' -and [regex]::Matches($end.reportsList.Out, '\[worker-script\]').Count -eq 1) "-List names a shared test once: $($end.reportsList.Out)"
    Check ($end.reportsFail.Code -eq 1 -and $end.reportsFail.Out -match 'FAIL  Windows \| bug-report-admin-service: .*a migration that lost a report' -and $end.reportsFail.Out -match 'FAIL 4/5') "a failed service test is named and the others still run: $($end.reportsFail.Out)"
    Check ($end.noNode.Code -eq 3 -and $end.noNode.Out -match 'BLOCKED  Windows \| bug-report-admin-service: Node\.js 22 or newer not found' -and $end.noNode.Out -match 'PARTIAL 4/5') "without Node.js the run is PARTIAL: $($end.noNode.Out)"
    Check ($end.reportsMixed.Code -eq 1 -and $end.reportsMixed.Out -match '-Platform needs') 'with other groups -Platform is refused'

    $log = Read-RunFile $cases.paths.Tree 'validation.log'
    Check ($log.Contains('"TSR_TEST_MOD_PACKAGE=/wsl/tree"') -and (Read-RunFile $cases.both.Tree 'validation.log').Contains('"TSR_TEST_MOD_PACKAGE="')) 'the paths of cache\test-paths.txt reach the tests, and only there'
    Check ($end.paths.Code -eq 3 -and $end.paths.Out -match 'SKIPPED  Linux \| tsr-save-image-tests: a note' -and $end.paths.Out -match 'PARTIAL 1/2') "a Linux test that checked nothing did not pass: $($end.paths.Out)"

    $before = Read-RunFile $cases.both.Tree 'validation.log'
    New-Item -ItemType Directory -Path (Split-Path (Get-RunFile $cases.both.Tree 'x' 'run_007')) | Out-Null
    $again = Wait-Run (Start-Run $shell $cases.both.Line $cases.both.Values $env:SystemRoot)
    Check-LastLine 'again' $again.Out $cases.both.Tree 'run_008'
    Check ((Read-RunFile $cases.both.Tree 'validation.log') -ceq $before) 'numbering goes on after the highest run and earlier logs are untouched'
    Check ((Read-RunFile $cases.both.Tree 'validation.log' 'latest').Contains('run_008')) 'latest follows the newest run'
}

$deadline = [DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
if (-not $Part) {
    $me = $PSCommandPath
    $running = [ordered]@{}
    foreach ($name in $parts) { $running[$name] = Start-Run $shell "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$me`" -Part $name -TimeoutSeconds $($TimeoutSeconds - 10)" }
    $failed = 0
    foreach ($name in $parts) {
        $end = Wait-Run $running[$name]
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
