# One run of tools\package-release.ps1 -SkipTests, -NotesOnly or -VerifyOnly: the limits, log and progress area around it, the check that the sources
# stay the same, and the exchange of the finished files in dist\. Works in Windows PowerShell 5.1 and PowerShell 7.

. (Join-Path $PSScriptRoot '_validation.ps1')

# In order: the line of the output each stage starts with, and its seconds while no release has been timed.
$script:ReleaseStages = @(
    @{ Name = 'windows-build'; Title = 'Windows | Compiling'; Starts = '^==> Windows x64 ZIP'; Seconds = 300 }
    @{ Name = 'windows-package'; Title = 'Windows | Packaging and checking'; Starts = '^==> Staging 13_sentinels_aegis_rim\.exe'; Seconds = 150 }
    @{ Name = 'windows-contract'; Title = 'Windows | Feature contract'; Starts = '^==> Windows feature contract'; Seconds = 60 }
    @{ Name = 'linux-build'; Title = 'Linux | Syncing and compiling'; Starts = '^==> Linux x86_64 AppImage \('; Seconds = 1500 }
    @{ Name = 'linux-package'; Title = 'Linux | Packaging and checking'; Starts = '^==> 13 Sentinels: .* - Linux AppImage \(local only\)'; Seconds = 180 }
    @{ Name = 'release-checks'; Title = 'Release | Parity, notes and final copy'; Starts = '^==> Parity gate'; Seconds = 60 }
)
$script:ReleaseSeconds = 4 * 3600
$script:ReleaseTitle = 'Release packages for Windows and Linux, without the tests (-SkipTests)'
$script:ReleaseFailed = 'RELEASE NOT PREPARED'

# The same run for packages that are finished: -NotesOnly and -VerifyOnly.
function Set-FinishedStages([bool]$Notes) {
    $script:ReleaseStages = @(
        @{ Name = 'finished-windows'; Title = 'Windows ZIP | Checking'; Starts = '^==> Checking the finished Windows ZIP'; Seconds = 90 }
        @{ Name = 'finished-linux'; Title = 'Linux AppImage | Checking'; Starts = '^==> Checking the finished Linux AppImage'; Seconds = 90 }
        @{ Name = 'finished-manifest'; Title = 'Manifest and notes'; Starts = '^==> Package manifest and release notes'; Seconds = 20 }
    )
    $script:ReleaseTitle = if ($Notes) { 'Release notes of the finished packages (-NotesOnly)' } else { 'Check of the finished packages (-VerifyOnly)' }
    $script:ReleaseFailed = 'PACKAGES NOT CONFIRMED'
}

# -LinuxOnly: the Windows ZIP is only read, and the stages of Linux follow.
function Set-LinuxOnlyStages {
    $script:ReleaseStages = @(@{ Name = 'windows-zip'; Title = 'Windows ZIP | Reading, unchanged'; Starts = '^==> Reading the frozen Windows ZIP'; Seconds = 60 }) +
        @($script:ReleaseStages | Where-Object { $_.Name -in 'linux-build', 'linux-package', 'release-checks' })
    $script:ReleaseTitle = 'Linux AppImage without the tests; the Windows ZIP is only read (-LinuxOnly -SkipTests)'
    $script:ReleaseFailed = 'LINUX PACKAGE NOT PREPARED'
}

# --- what the release is made of

# By path, each with its SHA-256. Fetched dependencies are pinned and can arrive during the build; editors keep settings in .claude.
function Get-ReleaseSources([string]$Repo) {
    Import-TestNative
    Select-ReleaseSources (ConvertFrom-SourceList @(Get-SourceList $Repo))
}
function Select-ReleaseSources([hashtable]$Files) {
    foreach ($path in @($Files.Keys)) { if ($path -match '^((gpu/)?third_party|\.claude)/') { $Files.Remove($path) } }
    return $Files
}

function Get-FileListText([string[]]$Files, [int]$Most = 8) {
    "$(@($Files | Select-Object -First $Most) -join ', ')$(if ($Files.Count -gt $Most) { " and $($Files.Count - $Most) more" })"
}

# The newest finished run of a release group, and the runs that could not be read on the way to it. $null when there is none.
function Get-LastValidation([string]$Repo, [hashtable]$Now) {
    $root = Join-Path $Repo 'build\logs\validation'
    $unread = New-Object Collections.Generic.List[string]
    foreach ($folder in @(Get-ChildItem -LiteralPath $root -Directory -Filter 'run_*' -ErrorAction SilentlyContinue | Sort-Object { [int]($_.Name -replace '\D', '') } -Descending)) {
        $file = Join-Path $folder.FullName 'summary.json'
        if (-not [IO.File]::Exists($file)) { continue }
        try {
            $summary = [IO.File]::ReadAllText($file) | ConvertFrom-Json
            if ($summary.info.Scope -notlike 'Release*' -or $summary.result -eq 'RUNNING') { continue }
            $then = Select-ReleaseSources (ConvertFrom-SourceList ([IO.File]::ReadAllLines((Join-Path $folder.FullName 'sources.txt'))))
            if (-not $then.Count) { throw 'its sources.txt names no file' }
            $tests = @($summary.tests | Where-Object { $_.kind -eq 'test' })
            # Only a test kept from an earlier run has to name one.
            $kept = @($tests | Where-Object { $from = $_.PSObject.Properties['run']; $from -and $from.Value -and $from.Value -ne $folder.Name })
            return [pscustomobject]@{
                Name = $folder.Name; Scope = $summary.info.Scope; Result = $summary.result; Started = $summary.info.Started; Unread = $unread.ToArray()
                Tests = $tests.Count; Passed = @($tests | Where-Object { $_.state -eq 'PASS' }).Count; Kept = $kept.Count
                Changed = @(Get-ChangedSources $then $Now)
            }
        } catch { $unread.Add("$($folder.Name): $($_.Exception.Message)") }
    }
    if ($unread.Count) { return [pscustomobject]@{ Name = ''; Unread = $unread.ToArray() } }
}

# That run told as what it is: an earlier one, whose results are not of this release run.
function Get-LastValidationText([string]$Repo) {
    $last = Get-LastValidation $Repo (Get-ReleaseSources $Repo)
    if (-not $last) { return 'none found in build\logs\validation' }
    $unread = if ($last.Unread.Count) { "; not readable: $($last.Unread -join ', ')" }
    if (-not $last.Name) { return "none that can be read in build\logs\validation$unread" }
    $since = if ($last.Changed.Count) { "$($last.Changed.Count) file(s) changed since: $(Get-FileListText $last.Changed)" } else { 'no source changed since' }
    $kept = if ($last.Kept) { ", $($last.Kept) of them kept from runs before it" }
    return "$($last.Name), $($last.Scope), $($last.Result), $($last.Passed) of $($last.Tests) tests passed$kept, started $($last.Started); $since$unread"
}

# --- limits

# Ninja keeps the number it starts with, so each platform asks anew.
function Get-ReleaseJobs {
    Import-TestNative
    $policy = New-Policy
    Update-Policy $policy (Get-FreeMemory) 0
    [Math]::Min($script:Levels[$policy.Level].Compilers, (Get-CompileJobs))
}

# What tools/package-release-linux.sh is held to while nothing is compiled on Windows.
function Get-LinuxReleaseLimits {
    "TSR_RUN_OWNER=$env:TSR_RUN_OWNER"
    "TSR_RUN_CPUS=$([Math]::Max(1, [int][Math]::Floor($script:Limits.Cpu * [Environment]::ProcessorCount)))"
    "TSR_RUN_MEGABYTES=$([long](($script:Limits.Memory - 2 * $script:Limits.Runner) / 1MB))"
    "TSR_COMPILE_JOBS=$(Get-ReleaseJobs)"
}

# --- the exchange of the files in dist\

function Move-Entry([string]$From, [string]$To) {
    if (Test-Path -LiteralPath $From -PathType Container) { [IO.Directory]::Move($From, $To) } else { [IO.File]::Move($From, $To) }
}
function Remove-Entry([string]$Path) { if (Test-Path -LiteralPath $Path) { Remove-Item -LiteralPath $Path -Recurse -Force } }

# Undoes an exchange that did not end: the files it brought go and those that were there return.
function Restore-ReleaseFiles([string]$To, [string]$Kept) {
    if (-not (Test-Path -LiteralPath $Kept)) { return }
    $new = Join-Path $Kept 'new.txt'
    if (Test-Path -LiteralPath $new) { foreach ($name in [IO.File]::ReadAllLines($new)) { Remove-Entry (Join-Path $To $name) } }
    foreach ($item in @(Get-ChildItem -LiteralPath $Kept -Force | Where-Object { $_.Name -ne 'new.txt' })) {
        Remove-Entry (Join-Path $To $item.Name)
        Move-Entry $item.FullName (Join-Path $To $item.Name)
    }
    Remove-Entry $Kept
}

# Moves every name from $From to $To or none of them. What was there stays in $Kept until $Check, which throws, accepted the new.
function Move-ReleaseFiles([string]$From, [string]$To, [string[]]$Names, [string]$Kept, [scriptblock]$Check) {
    Restore-ReleaseFiles $To $Kept
    New-Item -ItemType Directory -Force $To, $Kept | Out-Null
    [IO.File]::WriteAllLines((Join-Path $Kept 'new.txt'), [string[]]@($Names | Where-Object { -not (Test-Path -LiteralPath (Join-Path $To $_)) }))
    try {
        foreach ($name in $Names) {
            $target = Join-Path $To $name
            if (Test-Path -LiteralPath $target) { Move-Entry $target (Join-Path $Kept $name) }
            Move-Entry (Join-Path $From $name) $target
        }
        & $Check
    } catch { Restore-ReleaseFiles $To $Kept; throw }
    $done = "$Kept.done"
    Remove-Entry $done
    Move-Entry $Kept $done
    Remove-Entry $done
}

# The packages a run replaces stay, by the SHA-256 of each: two of them can be compared later.
function Save-ReplacedPackages([string]$From, [string]$Root, [string[]]$Names) {
    foreach ($name in $Names) {
        $package = Join-Path $From $name
        if (-not (Test-Path -LiteralPath $package -PathType Leaf)) { continue }
        $folder = Join-Path $Root (Get-FileHash -LiteralPath $package -Algorithm SHA256).Hash.ToLowerInvariant()
        New-Item -ItemType Directory -Force $folder | Out-Null
        foreach ($file in $package, "$package.sha256") { if (Test-Path -LiteralPath $file -PathType Leaf) { Copy-Item -LiteralPath $file $folder -Force } }
    }
}

# --- the run around the captured script

function New-ReleaseFolder([string]$Root) {
    [void][IO.Directory]::CreateDirectory($Root)
    $last = 0
    foreach ($folder in @(Get-ChildItem -LiteralPath $Root -Directory -Filter 'run_*')) { if ($folder.Name -match '^run_(\d+)$') { $last = [Math]::Max($last, [int]$Matches[1]) } }
    (New-Item -ItemType Directory (Join-Path $Root ('run_{0:D3}' -f ($last + 1))) -ErrorAction Stop).FullName
}

function ConvertTo-Ascii([string]$Text) { $Text -replace '[^\x20-\x7E]', '?' }

function New-ReleaseProgress($History) {
    $units = foreach ($stage in $script:ReleaseStages) {
        $known = Get-DurationEstimate $History $stage.Name
        New-ProgressUnit '' '' 'stage' $stage.Name $(if ($known) { [double]$known } else { [double]$stage.Seconds })
    }
    @{ Units = @($units); Current = -1; Percent = 0; Drawn = 0; LastDraw = -1000.0; Tick = 0 }
}

# A line of the output moves the run to a later stage, never back, or tells how far Ninja is.
function Update-ReleaseProgress($Progress, [string]$Line, [double]$Now) {
    for ($i = $Progress.Current + 1; $i -lt $script:ReleaseStages.Count; $i++) {
        if ($Line -notmatch $script:ReleaseStages[$i].Starts) { continue }
        Complete-ReleaseStage $Progress $Now
        for ($skipped = $Progress.Current + 1; $skipped -lt $i; $skipped++) { $Progress.Units[$skipped].State = 'NOT RUN' }
        $Progress.Current = $i
        $Progress.Units[$i].State = 'RUNNING'
        $Progress.Units[$i].Start = $Now
        return
    }
    if ($Progress.Current -lt 0 -or $Line -notmatch '^\[(\d+)/(\d+)\] (?!Re-)') { return }
    $unit = $Progress.Units[$Progress.Current]
    $unit.Share = [Math]::Max($unit.Share, [double]$Matches[1] / [Math]::Max(1, [int]$Matches[2]))
    if ([int]$Matches[1] -ge 10) { $unit.Estimate = [Math]::Max(1.0, ($Now - $unit.Start) / $unit.Share) }
}
function Complete-ReleaseStage($Progress, [double]$Now) {
    if ($Progress.Current -lt 0) { return }
    $unit = $Progress.Units[$Progress.Current]
    $unit.Seconds = $Now - $unit.Start
    $unit.State = 'PASS'
}

# By time, not by count: one of the stages takes most of it.
function Get-ReleasePercent($Progress, [double]$Now) {
    $done = 0.0
    $all = 0.0
    foreach ($unit in $Progress.Units) {
        $all += $unit.Estimate
        if (Test-UnitEnded $unit) { $done += $unit.Estimate }
        elseif ($unit.State -eq 'RUNNING') { $done += $unit.Estimate * [Math]::Min(0.95, [Math]::Max($unit.Share, ($Now - $unit.Start) / [Math]::Max(1.0, $unit.Estimate))) }
    }
    $Progress.Percent = [Math]::Max($Progress.Percent, [Math]::Min(99, [int][Math]::Floor(100 * $done / $all)))
    return $Progress.Percent
}

function Get-ReleaseLines($Progress, [double]$Now, [int]$Width) {
    $running = $Progress.Current -ge 0
    $title = if ($running) { $script:ReleaseStages[$Progress.Current].Title } else { 'Preparing' }
    $since = if ($running) { $Progress.Units[$Progress.Current].Start } else { 0.0 }
    $lines = @(
        (Format-ProgressBar (Get-ReleasePercent $Progress $Now) $Width)
        ('Stage {0}/{1} | {2} ({3}) {4}' -f ($Progress.Current + 1), $script:ReleaseStages.Count, $title, (Format-RunTime ($Now - $since)), (Get-ProgressSpinner $Progress.Tick))
        ('Elapsed {0} | ETA {1}' -f (Format-RunTime $Now), (Format-RunTime (Get-ProgressEta $Progress.Units $Now 1))))
    return , @($lines | ForEach-Object { Limit-Text $_ $Width })
}

function Write-ReleaseProgress($Progress, [double]$Now, [bool]$Interactive) {
    if ($Now - $Progress.LastDraw -lt $(if ($Interactive) { 0.5 } else { 30 })) { return }
    $Progress.LastDraw = $Now
    $Progress.Tick++
    if (-not $Interactive) {
        $lines = Get-ReleaseLines $Progress $Now 500
        [Console]::WriteLine("$($lines[0] -replace '^\[[=-]*\] ', '') | $($lines[1] -replace ' \S$', '') | $($lines[2])")
        return
    }
    $escape = [char]27
    $text = if ($Progress.Drawn) { "$escape[$($Progress.Drawn)A`r" } else { '' }
    $lines = Get-ReleaseLines $Progress $Now (Get-ValidationWidth)
    foreach ($line in $lines) { $text += "$escape[2K$line`n" }
    [Console]::Out.Write($text)
    $Progress.Drawn = $lines.Count
}

# What the captured script left in summary.txt, after the errors that made it fail.
function Get-ReleaseSummary([string]$Folder, [string[]]$Errors, [string]$Problem) {
    $file = Join-Path $Folder 'summary.txt'
    $lines = @(if ([IO.File]::Exists($file)) { [IO.File]::ReadAllLines($file) } else { $script:ReleaseFailed })
    if ($lines -ccontains $script:ReleaseFailed) { $Errors | Where-Object { $lines -cnotcontains $_ } | Select-Object -First 8 }
    $lines
    if ($Problem) { $Problem }
}

function Invoke-ReleaseRun([string]$Script, [string[]]$Arguments) {
    $repo = $script:ValidationRepo
    try { $lock = Enter-ValidationLock (Join-Path $repo 'build\logs\validation') } catch { [Console]::WriteLine("error: $(ConvertTo-Ascii $_.Exception.Message)"); return 1 }
    if (-not $lock.File) {
        [Console]::WriteLine('error: tests or another release are going on in this checkout; nothing was built or packaged.')
        [Console]::WriteLine("Log: $($lock.Log)")
        return 1
    }
    try { return Invoke-LockedRelease $Script $Arguments $repo } finally { $lock.File.Dispose() }
}

function Invoke-LockedRelease([string]$Script, [string[]]$Arguments, [string]$Repo) {
    $folder = New-ReleaseFolder (Join-Path $Repo 'build\logs\release')
    $path = Join-Path $folder 'release.log'
    $log = Open-ValidationLog $path
    $history = New-TestHistory (Join-Path $Repo 'build\release\timings.json')
    $progress = New-ReleaseProgress $history
    $errors = New-Object Collections.Generic.List[string]
    $interactive = Test-ValidationTerminal
    $watch = [Diagnostics.Stopwatch]::StartNew()
    $names = 'TSR_RELEASE_RUN', 'TSR_RUN_OWNER'
    $before = @{}
    foreach ($name in $names) { $before[$name] = [Environment]::GetEnvironmentVariable($name) }
    $encoding = [Console]::OutputEncoding
    $code = 1
    $ended = $false
    $problem = ''
    $job = $null
    try {
        try { [Console]::OutputEncoding = New-Object Text.UTF8Encoding($false) } catch { $null = $_ }
        $env:TSR_RELEASE_RUN = $folder
        $env:TSR_RUN_OWNER = [guid]::NewGuid().ToString('N')
        $log.WriteLine("Command:  package-release.ps1 $($Arguments -join ' ')")
        $log.WriteLine("Started:  $((Get-Date).ToString('yyyy-MM-dd HH:mm:ss zzz'))")
        $log.WriteLine("Commit:   $(Get-ValidationGit 'rev-parse', 'HEAD')$(if (Get-ValidationGit 'status', '--porcelain') { ' with local changes' })")
        [Console]::WriteLine("13 Sentinels: Aegis Rim | $script:ReleaseTitle")
        [Console]::WriteLine('')
        try {
            Import-TestNative
            $held = $false
            $job = New-RunJob ([ref]$held)
            $log.WriteLine("Limits:   $(Get-LimitText $held)")
            $line = ConvertTo-ArgumentString (@('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $Script) + $Arguments)
            $run = Invoke-Streamed (Get-ValidationShell) $line $script:ReleaseSeconds {
                param($text)
                $text = $text.Replace("`0", '')
                $log.WriteLine($text)
                if ($text -cmatch $script:ValidationFailure -and $errors.Count -lt 200) { $errors.Add($text.Trim()) }
                Update-ReleaseProgress $progress $text $watch.Elapsed.TotalSeconds
            } { Write-ReleaseProgress $progress $watch.Elapsed.TotalSeconds $interactive } (Get-Location -PSProvider FileSystem).ProviderPath $job
            $code = $run.Code
            if ($run.TimedOut) { $problem = "no result within $($script:ReleaseSeconds) s; the run was stopped" }
        } catch { $problem = "the run failed: $($_.Exception.Message)" }
        $ended = $true
    } finally {
        if ($job) { $job.Stop(); $job.Dispose() }
        Stop-LinuxOwned $env:TSR_RUN_OWNER
        if (-not $ended) { $problem = 'INTERRUPTED: no package of this run counts' }
        try { Restore-ReleaseFiles (Join-Path $Repo 'dist') (Join-Path $Repo 'build\release\previous') } catch { $problem += " The earlier files of dist are in build\release\previous: $($_.Exception.Message)" }
        $ok = $ended -and $code -eq 0 -and -not $problem -and [IO.File]::Exists((Join-Path $folder 'summary.txt'))
        if ($ok) {
            Complete-ReleaseStage $progress $watch.Elapsed.TotalSeconds
            foreach ($unit in $progress.Units) { if ($unit.State -eq 'PASS') { Add-TimingSample $history $unit.Name 'PASS' $unit.Seconds } }
            $null = Save-TestHistory $history
            [Console]::WriteLine((Format-ProgressBar 100 80))
        }
        $closing = @('') + @(Get-ReleaseSummary $folder $errors.ToArray() $problem) + "Duration: $(Format-RunTime $watch.Elapsed.TotalSeconds)"
        foreach ($text in $closing) { $log.WriteLine($text); [Console]::WriteLine((ConvertTo-Ascii $text)) }
        $log.Dispose()
        foreach ($name in $names) { [Environment]::SetEnvironmentVariable($name, $before[$name]) }
        [Console]::WriteLine("Log: $path")
        try { [Console]::OutputEncoding = $encoding } catch { $null = $_ }
    }
    if ($ok) { return 0 }
    return 1
}
