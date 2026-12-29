# A group of tools\test.ps1 that runs its Windows programs a few at a time while UbuntuBuild runs its own. Everything writes
# to a file of its own and is reported whole when it ends, so validation.log never mixes two programs.
# Dot-sourced by tools\_issue_tests.ps1, whose functions it uses.

function Start-FileProcess([string]$File, [string]$Arguments, [string]$Output, [string]$Folder = '') {
    Start-HiddenProcess (Join-Path $env:SystemRoot 'System32\cmd.exe') "/d /s /c `"`"$File`" $Arguments > `"$Output`" 2>&1`"" $Folder
}

# The complete lines a file has gained since the last call.
function Read-NewLines($Tail) {
    if (-not (Test-Path -LiteralPath $Tail.Path)) { return }
    $stream = New-Object IO.FileStream($Tail.Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
    try {
        if ($stream.Length -le $Tail.At) { return }
        $null = $stream.Seek($Tail.At, [IO.SeekOrigin]::Begin)
        $bytes = New-Object byte[] ([int]($stream.Length - $Tail.At))
        $read = $stream.Read($bytes, 0, $bytes.Length)
    } finally { $stream.Dispose() }
    $end = [Array]::LastIndexOf($bytes, [byte]10, $read - 1)
    if ($end -lt 0) { return }
    $Tail.At += $end + 1
    foreach ($line in [Text.Encoding]::UTF8.GetString($bytes, 0, $end).Replace("`0", '').Split("`n")) { $line.TrimEnd("`r") }
}

function New-Tail([string]$Path) { [pscustomobject]@{ Path = $Path; At = [long]0 } }

# --- UbuntuBuild

function Start-LinuxLane([object[]]$Entries, [int]$Seconds, [string]$Folder, [int]$Jobs = 1) {
    $wsl = Get-WslProgram
    $problem = Get-LinuxProblem $wsl
    if ($problem) { Skip-Platform $Entries $problem; return }
    $checkout = ConvertTo-LinuxPath $wsl $root
    $arguments = "-d UbuntuBuild --exec /usr/bin/env $((Get-LinuxTestPaths $wsl) -join ' ') /bin/bash `"$checkout/tools/test-linux.sh`" --test-timeout $Seconds$(if ($Jobs -gt 1) { " --test-jobs $Jobs" }) $(($Entries | ForEach-Object { $_.Target }) -join ' ')"
    $output = Join-Path $Folder 'linux.log'
    Send-Marker 'run' 'Linux', 'build'
    Show-Line "> $wsl $arguments"
    [pscustomobject]@{
        Entries = $Entries; Tail = (New-Tail $output); Process = (Start-FileProcess $wsl $arguments $output)
        Clock = [Diagnostics.Stopwatch]::StartNew(); Limit = 3600 + $Seconds * $Entries.Count
        Queue = (New-Object System.Collections.Generic.Queue[object]); Test = ''; Building = $true; Broken = $false; Together = $false
        Lines = (New-Object System.Collections.Generic.List[string]); Done = $false; TimedOut = $false
    }
}

# Only reads: it can be called while a Windows step is being reported.
function Read-LinuxLane($Lane) {
    if (-not $Lane -or $Lane.Done) { return }
    foreach ($line in Read-NewLines $Lane.Tail) { $Lane.Queue.Enqueue([pscustomobject]@{ Line = $line; At = $Lane.Clock.Elapsed.TotalSeconds }) }
}

function Send-LinuxBuild($Lane, $Result, [double]$Seconds) {
    if (-not $Lane.Building) { return }
    $Lane.Building = $false
    Send-Begin 'Linux' 'build'
    foreach ($line in $Lane.Lines) { Show-Line $line }
    Send-End 'Linux' 'build' $Result $Seconds
}

# Reports what UbuntuBuild has finished; called between two Windows steps.
function Write-LinuxLane($Lane) {
    if (-not $Lane -or $Lane.Done) { return }
    $exited = $Lane.Process.HasExited
    Read-LinuxLane $Lane
    while ($Lane.Queue.Count) {
        $item = $Lane.Queue.Dequeue()
        if ($item.Line -match '^TEST-RESULT (\S+) (PASS|FAIL) (\d+) ?(.*)$') {
            $name, $result, $took, $why = $Matches[1], $Matches[2], $Matches[3], $Matches[4]
            $entry = @($Lane.Entries | Where-Object { $_.Target -eq $name -and -not $_.State }) | Select-Object -First 1
            if ($entry) {
                Send-Begin 'Linux' $name
                foreach ($line in $Lane.Lines) { Show-Line $line }
                Complete-Entry $entry (ConvertFrom-LinuxResult $result $why $Lane.Lines.ToArray()) ([double]$took)
            }
            $Lane.Test = ''
            $Lane.Lines.Clear()
        } elseif ($item.Line -match '^TIME (mirror|preparation|build|tests) (\d+)$') {
            Send-Info "Linux $($Matches[1])" "$($Matches[2]) s"
        } elseif ($item.Line -match '^(TEST-START|==> Test) (\S+)$') {
            $started, $name = ($Matches[1] -eq 'TEST-START'), $Matches[2]
            Send-LinuxBuild $Lane $(if ($Lane.Broken) { Result 'FAIL' 'a test did not build' } else { Result 'PASS' }) $item.At
            $Lane.Test = $name
            $Lane.Lines.Clear()
            # Of several at once the block of one comes after its start, when it is over.
            if ($started -or -not $Lane.Together) { Send-Marker 'run' 'Linux', $name }
            if ($started) { $Lane.Together = $true }
        } else {
            if ($Lane.Building -and $item.Line -match '^(FAILED: |ninja: (error|build stopped))') { $Lane.Broken = $true }
            $Lane.Lines.Add($item.Line)
        }
    }
    if (-not $exited) {
        if ($Lane.Clock.Elapsed.TotalSeconds -lt $Lane.Limit) { return }
        $Lane.TimedOut = $true
        Stop-ProcessTree $Lane.Process
        Stop-LinuxOwned $env:TSR_RUN_OWNER
    }
    $Lane.Done = $true
    $lost = @($Lane.Entries | Where-Object { -not $_.State })
    if (-not $lost.Count) { return }
    $code = if ($Lane.TimedOut) { -1 } else { $Lane.Process.ExitCode }
    $reason = if ($Lane.TimedOut) { "UbuntuBuild took longer than $($Lane.Limit) s" } else { "UbuntuBuild ended without a result (exit $code): $($Lane.Lines | Where-Object { $_.Trim() } | Select-Object -Last 1)" }
    Send-LinuxBuild $Lane (Result 'FAIL' $reason @() $null $code) $Lane.Clock.Elapsed.TotalSeconds
    foreach ($entry in $lost) { Complete-Entry $entry (Result $(if ($Lane.TimedOut) { 'TIMEOUT' } else { 'FAIL' }) $reason @() $null $code) }
}

# --- Windows

# Returns which targets were built, or nothing when Windows cannot build here.
function Invoke-WindowsBuild([object[]]$Entries, [string]$Folder, $Lane) {
    $clock = [Diagnostics.Stopwatch]::StartNew()
    Send-Begin 'Windows' 'build'
    $toolchain = Get-ToolchainStatus 'clang64'
    $problem = if (-not $toolchain.Ready) { "the toolchain is incomplete ($($toolchain.Missing -join ', ')); see tools\setup.ps1" }
               elseif (-not (Test-Path -LiteralPath (Join-Path $buildDir 'build.ninja'))) { 'run tools\build.ps1 once first: the tests reuse its build folder' }
    if ($problem) { Skip-Platform $Entries $problem; return }
    $names = @($Entries | ForEach-Object { $_.Target })
    Send-Stage 'Windows' 'Compiling'
    Show-Line "Targets: $($names -join ' ')"
    $output = Join-Path $Folder 'ninja.log'
    $tail = New-Tail $output
    $lines = New-Object System.Collections.Generic.List[string]
    $ninja = Start-FileProcess 'ninja' "-C `"$buildDir`" -k 0 $($names -join ' ')" $output
    try {
        do {
            $ended = $ninja.WaitForExit(250)
            foreach ($line in Read-NewLines $tail) {
                $lines.Add($line)
                if ($line -match '^\[(\d+)/(\d+)\]') { Send-Stage 'Windows' "Compiling $($Matches[1])/$($Matches[2])" }
            }
            Read-LinuxLane $Lane
        } while (-not $ended)
        $code = $ninja.ExitCode
    } finally { Stop-ProcessTree $ninja; $ninja.Dispose() }
    foreach ($line in $lines) { Show-Line $line }
    # A failed build is run again the usual way, which tells the broken targets from the others.
    $built = @{}
    if ($code -eq 0) { foreach ($name in $names) { $built[$name] = $true } } else { $built = Build-TestTargets $names }
    Send-End 'Windows' 'build' (Get-BuildResult $built) $clock.Elapsed.TotalSeconds
    return $built
}

function Write-ProgramResult($Job) {
    # Read whole: a crash can leave a last line without its end.
    $lines = @(if (Test-Path -LiteralPath $Job.Tail.Path) { [IO.File]::ReadAllLines($Job.Tail.Path) | ForEach-Object { $_.Replace("`0", '') } })
    Send-Begin 'Windows' $Job.Entry.Target
    Show-Line "> $($Job.Exe)"
    foreach ($line in $lines) { Show-Line $line }
    $run = [pscustomobject]@{ Code = $(if ($Job.TimedOut) { -1 } else { $Job.Process.ExitCode }); TimedOut = $Job.TimedOut; Lines = [string[]]$lines }
    Complete-Entry $Job.Entry (Get-RunResult $run $TimeoutSeconds) $Job.Clock.Elapsed.TotalSeconds
}

# The longest first, so that none of them is left to run alone at the end.
function Get-LongestFirst([object[]]$Entries, [string[]]$First) {
    @($First | ForEach-Object { $name = $_; $Entries | Where-Object { $_.Target -eq $name } }) + @($Entries | Where-Object { $First -notcontains $_.Target })
}

function Invoke-ParallelTests([object[]]$Plan, [int]$Seconds, [int]$Most, [string[]]$First, [int]$LinuxMost = 1) {
    $folder = Join-Path ([IO.Path]::GetTempPath()) "tsr-parallel-$PID"
    New-Item -ItemType Directory -Force -Path $folder | Out-Null
    Send-Marker 'lanes' $Most
    $windows = @($Plan | Where-Object { $_.Row -eq 'Windows' })
    $linux = @($Plan | Where-Object { $_.Row -eq 'Linux' })
    $lane = $null
    $active = New-Object System.Collections.Generic.List[object]
    try {
        if ($windows.Count) {
            $toolchain = Get-ToolchainStatus 'clang64'
            if ($toolchain.Ready) {
                $env:PATH = "$($toolchain.Bin);$env:PATH"
                Send-Stage 'Windows' 'Checking dependencies'
                # Before UbuntuBuild mirrors the sources, which this can change.
                Sync-GpuDependencies | ForEach-Object { Show-Line "$_" }
            }
        }
        if ($linux.Count) { $lane = Start-LinuxLane (Get-LongestFirst $linux $First) $Seconds $folder $LinuxMost }
        $queue = New-Object System.Collections.Generic.Queue[object]
        if ($windows.Count) {
            $built = Invoke-WindowsBuild $windows $folder $lane
            if ($built) {
                $running = [Diagnostics.Stopwatch]::StartNew()
                foreach ($entry in Get-LongestFirst $windows $First) {
                    $exe = Join-Path $buildDir "bin\$($entry.Target).exe"
                    if ($built[$entry.Target] -and (Test-Path -LiteralPath $exe)) { $queue.Enqueue($entry); continue }
                    Send-Begin 'Windows' $entry.Target
                    Complete-Entry $entry (Invoke-TestExe $entry.Target $built)
                }
            }
        }
        while ($queue.Count -or $active.Count -or ($lane -and -not $lane.Done)) {
            while ($queue.Count -and $active.Count -lt $Most) {
                $entry = $queue.Dequeue()
                $exe = Join-Path $buildDir "bin\$($entry.Target).exe"
                $output = Join-Path $folder "$($entry.Target).log"
                Send-Marker 'run' 'Windows', $entry.Target
                $active.Add([pscustomobject]@{ Entry = $entry; Exe = $exe; Tail = (New-Tail $output); TimedOut = $false
                    Process = (Start-FileProcess $exe '' $output (Split-Path $exe -Parent)); Clock = [Diagnostics.Stopwatch]::StartNew() })
            }
            if ($active.Count) { Send-Stage 'Windows' "Running $($active.Count) at once$(if ($lane -and -not $lane.Done) { ', UbuntuBuild beside them' })" }
            else { Send-Stage 'Linux' $(if ($lane.Test) { $lane.Test } else { 'Preparation and build' }) }
            $waited = if ($active.Count) { $active[0].Process } else { $lane.Process }
            if ($waited.HasExited) { Start-Sleep -Milliseconds 20 } else { $null = $waited.WaitForExit(250) }
            foreach ($job in $active.ToArray()) {
                if (-not $job.Process.HasExited) {
                    if ($job.Clock.Elapsed.TotalSeconds -lt $Seconds) { continue }
                    $job.TimedOut = $true
                    Stop-ProcessTree $job.Process
                }
                $job.Clock.Stop()
                Write-ProgramResult $job
                $job.Process.Dispose()
                $null = $active.Remove($job)
                if (-not $queue.Count -and -not $active.Count) { Send-Info 'Windows tests' "$([int]$running.Elapsed.TotalSeconds) s" }
            }
            Write-LinuxLane $lane
        }
    } finally {
        foreach ($job in $active) { Stop-ProcessTree $job.Process }
        if ($lane) { Stop-ProcessTree $lane.Process }
        Remove-Item -LiteralPath $folder -Recurse -Force -ErrorAction SilentlyContinue
    }
    $shared = @($Plan | Where-Object { $_.Row -eq 'Shared' })
    if ($shared.Count) { Invoke-SharedTests $shared }
}
