# Processes and result markers, shared by a validation run (tools\_validation.ps1) and the captured tools\test.ps1 it starts.
# The captured script tells the run what it does with "@@tsr-" lines. Works in Windows PowerShell 5.1 and PowerShell 7.

function ConvertTo-ArgumentString([string[]]$Arguments) {
    ($Arguments | ForEach-Object { if ($_ -match '[\s"]' -or $_ -eq '') { '"' + ($_ -replace '(\\*)"', '$1$1\"' -replace '(\\+)$', '$1$1') + '"' } else { $_ } }) -join ' '
}

function Start-HiddenProcess([string]$File, [string]$Arguments, [string]$Folder = '') {
    $info = New-Object System.Diagnostics.ProcessStartInfo
    $info.FileName = $File
    $info.Arguments = $Arguments
    if ($Folder) { $info.WorkingDirectory = $Folder }
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.RedirectStandardInput = $true
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    $info.StandardOutputEncoding = New-Object System.Text.UTF8Encoding($false)
    $info.StandardErrorEncoding = New-Object System.Text.UTF8Encoding($false)
    # The modules of PowerShell 7 do not load in Windows PowerShell, which finds its own without this.
    if ($PSVersionTable.PSVersion.Major -ge 6 -and [IO.Path]::GetFileNameWithoutExtension($File) -eq 'powershell') { $null = $info.EnvironmentVariables.Remove('PSModulePath') }
    $process = [Diagnostics.Process]::Start($info)
    # Nothing here can be asked anything: a prompt fails at once instead of waiting unseen.
    $process.StandardInput.Close()
    return $process
}

function Stop-ProcessTree($Process) {
    try {
        if ($Process.HasExited) { return }
        $killer = Start-HiddenProcess (Join-Path $env:SystemRoot 'System32\taskkill.exe') "/PID $($Process.Id) /T /F"
        $null = $killer.StandardOutput.ReadToEndAsync()
        $null = $killer.StandardError.ReadToEndAsync()
        $null = $killer.WaitForExit(10000)
        if (-not $Process.WaitForExit(5000)) { $Process.Kill() }
    } catch { $null = $_ }
}

# Hands every line of both streams to $OnLine as it comes and calls $OnTick a few times a second, output or not. However the
# caller ends, also by Ctrl+C, the process and what it started are gone.
function Invoke-Streamed([string]$File, [string]$Arguments, [double]$Seconds, [scriptblock]$OnLine, [scriptblock]$OnTick = $null, [string]$Folder = '', $Job = $null) {
    $process = Start-HiddenProcess $File $Arguments $Folder
    if ($Job) { try { $Job.Add($process) } catch { $process.Kill(); throw } }
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $timedOut = $false
    $exitedAt = $null
    try {
        $readers = @($process.StandardOutput, $process.StandardError)
        $pending = @($readers[0].ReadLineAsync(), $readers[1].ReadLineAsync())
        for (;;) {
            foreach ($slot in 0, 1) {
                for ($count = 0; $count -lt 500 -and $pending[$slot] -and $pending[$slot].IsCompleted; $count++) {
                    $line = $pending[$slot].Result
                    if ($null -eq $line) { $pending[$slot] = $null; break }
                    $pending[$slot] = $readers[$slot].ReadLineAsync()
                    & $OnLine $line
                }
            }
            if ($OnTick) { & $OnTick }
            $active = @($pending | Where-Object { $_ })
            if ($process.HasExited) {
                if (-not $active.Count) { break }
                # Something it left behind can hold its pipes open: it has ended all the same.
                if ($null -eq $exitedAt) { $exitedAt = $clock.Elapsed.TotalSeconds }
                if ($clock.Elapsed.TotalSeconds - $exitedAt -ge 5) { break }
            } elseif (-not $timedOut -and $clock.Elapsed.TotalSeconds -ge $Seconds) {
                $timedOut = $true
                Stop-ProcessTree $process
                continue
            }
            if (@($active | Where-Object { $_.IsCompleted }).Count) { continue }
            if ($active.Count) { $null = [Threading.Tasks.Task]::WaitAny([Threading.Tasks.Task[]]$active, 100) } else { $null = $process.WaitForExit(100) }
        }
        $code = if ($timedOut) { -1 } else { $process.ExitCode }
        return [pscustomobject]@{ Code = $code; TimedOut = $timedOut; Seconds = $clock.Elapsed.TotalSeconds }
    } finally { Stop-ProcessTree $process; $process.Dispose() }
}

# --- the captured side

# What a program prints can never pass for a marker.
function Show-Line([string]$Line) {
    if ($Line.StartsWith('@@tsr-')) { $Line = " $Line" }
    [Console]::WriteLine($Line)
}
function Send-Marker([string]$Kind, [object[]]$Fields) {
    [Console]::WriteLine("@@tsr-$Kind|" + ((@($Fields) | ForEach-Object { "$_" -replace '[\r\n]+', ' ' -replace '\|', '/' }) -join '|'))
}
function Send-Unit([string]$Row, [string]$Platform, [string]$Kind, [string]$Name, [string]$Only = '') { Send-Marker 'unit' $Row, $Platform, $Kind, $Name, $Only }
function Send-Begin([string]$Platform, [string]$Name) { Send-Marker 'begin' $Platform, $Name }
function Send-Stage([string]$Platform, [string]$Text) { Send-Marker 'stage' $Platform, $Text }
function Send-Info([string]$Name, [string]$Text) { Send-Marker 'info' $Name, $Text }
function Send-End([string]$Platform, [string]$Name, $Result, [double]$Seconds) {
    foreach ($note in $Result.Notes) { Send-Marker 'note' $Platform, $Name, $note }
    Send-Marker 'end' $Platform, $Name, $Result.State, $Seconds.ToString('0.0', [cultureinfo]::InvariantCulture), $Result.Checks, $Result.Code, $Result.Reason
}

function Result([string]$State, [string]$Reason = '', [string[]]$Notes = @(), $Checks = $null, $Code = '') {
    [pscustomobject]@{ State = $State; Reason = $Reason; Notes = $Notes; Checks = $Checks; Code = $Code }
}

# Windows PowerShell turns a native program's stderr into errors, which 'Stop' would make fatal.
function Invoke-Native([scriptblock]$Command) {
    $ErrorActionPreference = 'Continue'
    Show-Line "> $("$Command".Trim())"
    $global:LASTEXITCODE = 0
    $lines = @(& $Command 2>&1 | ForEach-Object { $line = "$_".Replace("`0", ''); Show-Line $line; $line })
    [pscustomobject]@{ Lines = $lines; Code = $LASTEXITCODE }
}

# One pipe for both streams, so the output keeps its order.
function Invoke-Program([string]$File, [string]$Arguments, [double]$Seconds, [scriptblock]$Filter = $null) {
    $lines = New-Object System.Collections.Generic.List[string]
    Show-Line "> $File $Arguments"
    $run = Invoke-Streamed (Join-Path $env:SystemRoot 'System32\cmd.exe') "/d /s /c `"`"$File`" $Arguments 2>&1`"" $Seconds {
        param($line)
        $line = $line.Replace("`0", '')
        $lines.Add($line)
        if (-not $Filter -or -not (& $Filter $line)) { Show-Line $line }
    } -Folder (Split-Path $File -Parent)
    $run | Add-Member -NotePropertyName Lines -NotePropertyValue $lines.ToArray()
    return $run
}

# --- programs that write to a file, each in a job of its own (tools\_resources.ps1)

# A command file needs its interpreter.
function Get-CommandLine([string]$File, [string]$Arguments) {
    if ($File -match '\.(cmd|bat)$') { "`"$(Join-Path $env:SystemRoot 'System32\cmd.exe')`" /d /s /c `"`"$File`" $Arguments`"" } else { "`"$File`" $Arguments" }
}
function Get-ProgramPath([string]$Name) { $command = Get-Command $Name -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1; if ($command) { $command.Source } }

# Runs a program to its end with everything it says in a file, and returns its exit code.
function Invoke-ToFile([string]$File, [string]$Arguments, [string]$Output, [string]$Folder = '', [int]$Seconds = 600) {
    $job = New-ProgramJob
    try {
        $program = [TsrTest.Work]::Start((Get-CommandLine $File $Arguments), $(if ($Folder) { $Folder } else { [IO.Path]::GetTempPath() }), $Output, $job)
        try { if ($program.WaitForExit(1000 * $Seconds)) { return $program.ExitCode }; return -1 } finally { $program.Dispose() }
    } finally { $job.Stop(); $job.Dispose() }
}

function New-Tail([string]$Path) { [pscustomobject]@{ Path = $Path; At = [long]0 } }

# The complete lines a file has gained since the last call, a few megabytes at most.
function Read-NewLines($Tail, [int]$Most = 4MB) {
    if (-not [IO.File]::Exists($Tail.Path)) { return }
    $stream = New-Object IO.FileStream($Tail.Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]'ReadWrite, Delete')
    try {
        if ($stream.Length -le $Tail.At) { return }
        $null = $stream.Seek($Tail.At, [IO.SeekOrigin]::Begin)
        $bytes = New-Object byte[] ([int][Math]::Min($Most, $stream.Length - $Tail.At))
        $read = $stream.Read($bytes, 0, $bytes.Length)
    } finally { $stream.Dispose() }
    if ($read -le 0) { return }
    $end = [Array]::LastIndexOf($bytes, [byte]10, $read - 1)
    if ($end -lt 0) {
        if ($read -lt $Most) { return }
        $end = $read # one line longer than all of it
        $Tail.At += $end
    } else { $Tail.At += $end + 1 }
    foreach ($line in [Text.Encoding]::UTF8.GetString($bytes, 0, $end).Replace("`0", '').Split("`n")) { $line.TrimEnd("`r") }
}

# Of a program's output only what its result is made from stays in memory.
$script:ResultLines = '^FAIL|\bError\b|\b\d+ checks\b|^(skipped|not covered|optional|not applicable|filtered|note|real boot images):|' +
    '^(user save copy|local install|real archive|real install|removal|packages:|package |prompt art|voice table|CUSA19610 1\.0[12] USA boot image)'
function Add-ResultLine([Collections.Generic.List[string]]$Kept, [string]$Line) { if ($Kept.Count -lt 5000 -and $Line -match $script:ResultLines) { $Kept.Add($Line) } }

# Hands a program's output to the run line by line and returns the lines its result is made from.
function Show-ProgramOutput([string]$Path) {
    $kept = New-Object Collections.Generic.List[string]
    if ([IO.File]::Exists($Path)) { foreach ($line in [IO.File]::ReadLines($Path)) { $line = $line.Replace("`0", ''); Show-Line $line; Add-ResultLine $kept $line } }
    return , $kept.ToArray()
}

# Where this computer has the real files some tests need: TSR_TEST_NAME=path lines of cache\test-paths.txt, which is never
# committed. A variable that is set already stays; the names of the others are returned.
function Import-TestPaths([string]$File) {
    if (-not (Test-Path -LiteralPath $File)) { return }
    foreach ($line in [IO.File]::ReadAllLines($File)) {
        if ($line -notmatch '^\s*(TSR_TEST_[A-Z_]+)\s*=\s*(\S.*?)\s*$') { continue }
        $name, $path = $Matches[1], $Matches[2]
        if ([Environment]::GetEnvironmentVariable($name)) { continue }
        [Environment]::SetEnvironmentVariable($name, $path)
        $name
    }
}

function Get-CheckCount([string[]]$Lines) {
    $count = $null
    foreach ($line in $Lines) { if ($line -match '\b(\d+) checks\b') { $count = [long]$Matches[1] } }
    return $count
}
# "skipped:" and "not covered:" name a check this run owed and did not make. "optional:" is something nothing depends on,
# "not applicable:" belongs to the other platform and "filtered:" was left out on purpose; none of these three costs a PASS.
function Get-TestNotes([string[]]$Lines) {
    @($Lines | Where-Object { $_ -match '^(skipped|not covered|optional|not applicable|filtered|note|real boot images):' -or
        $_ -match '^(user save copy|local install|real archive|real install|removal|packages:|package |prompt art|voice table|CUSA19610 1\.0[12] USA boot image)' })
}
function Get-FailureReason([string[]]$Lines, [string]$Otherwise) {
    $fails = @($Lines | Where-Object { $_ -match '^FAIL' } | Select-Object -First 3)
    if ($fails.Count) { "$Otherwise; $($fails -join '; ')" } else { $Otherwise }
}
function Get-MissedChecks([string[]]$Notes) { @($Notes | Where-Object { $_ -match '^(skipped|not covered): ' } | ForEach-Object { $_ -replace '^(skipped|not covered): ', '' } | Select-Object -Unique) }
# A program that ran and checked nothing, because everything it needs is missing here, did not pass; one that missed a part
# of its checks passed in part.
function Get-PassResult([string[]]$Notes, $Checks) {
    $missed = @(Get-MissedChecks $Notes)
    if ($Checks -eq 0 -and $missed.Count) { return Result 'SKIPPED' $missed[0] $Notes 0 0 }
    if ($missed.Count) { return Result 'PARTIAL' "$($missed.Count) not checked: $(@($missed | Select-Object -First 3) -join '; ')$(if ($missed.Count -gt 3) { '; ...' })" $Notes $Checks 0 }
    return Result 'PASS' '' $Notes $Checks 0
}
function Get-RunResult($Run, [double]$Seconds) {
    $notes = @(Get-TestNotes $Run.Lines)
    $checks = Get-CheckCount $Run.Lines
    if ($Run.TimedOut) { return Result 'TIMEOUT' "timed out after $Seconds s" $notes $checks }
    if ($Run.Code -eq 0) { return Get-PassResult $notes $checks }
    $unsigned = [uint32]($Run.Code -band 0xFFFFFFFFL)
    $crash = $unsigned -ge [uint32]3221225472 -or $unsigned -eq [uint32]2147483651
    $text = if ($crash) { 'crashed, exit code {0} (0x{1:X8})' -f $Run.Code, $unsigned } else { "exit code $($Run.Code)" }
    return Result $(if ($crash) { 'CRASH' } else { 'FAIL' }) (Get-FailureReason $Run.Lines $text) $notes $checks $Run.Code
}

# Ends only the Linux processes that carry this run's mark, in UbuntuBuild when it is already running: killing wsl.exe alone
# can leave them there.
function Stop-LinuxOwned([string]$Owner) {
    $wsl = Get-Command wsl.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $Owner -or -not $wsl) { return }
    $script = 'owner=$1; list() { for f in /proc/[0-9]*/environ; do p=${f%/environ}; p=${p#/proc/}; [ $p = $$ ] && continue; ' +
        'grep -qsz -e ^TSR_RUN_OWNER=$owner $f && echo $p; done; }; pids=$(list); [[ -z $pids ]] && exit 0; ' +
        'kill -TERM $pids 2>/dev/null; for i in 1 2 3 4 5 6 7 8 9 10; do pids=$(list); [[ -z $pids ]] && exit 0; sleep 0.2; done; ' +
        'kill -KILL $pids 2>/dev/null; exit 0'
    try {
        $names = New-Object System.Collections.Generic.List[string]
        $null = Invoke-Streamed $wsl.Source '--list --running --quiet' 20 { param($line) $names.Add($line.Replace("`0", '').Trim()) }
        if ($names -notcontains 'UbuntuBuild') { return }
        $null = Invoke-Streamed $wsl.Source (ConvertTo-ArgumentString @('-d', 'UbuntuBuild', '--exec', 'bash', '-c', $script, 'tsr-stop', $Owner)) 20 { }
    } catch { $null = $_ }
}
