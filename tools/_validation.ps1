# One run of tools\test.ps1: a numbered folder under build\logs\validation, the captured script writing to its log as it
# runs and held to its limits, every result kept as it comes, one progress area on the terminal, and summary.txt and
# summary.json. The last line on the terminal is always the path of validation.log. Works in Windows PowerShell 5.1 and
# PowerShell 7.

. (Join-Path $PSScriptRoot '_test_history.ps1')
. (Join-Path $PSScriptRoot '_progress.ps1')
. (Join-Path $PSScriptRoot '_test_runner.ps1')
. (Join-Path $PSScriptRoot '_coverage.ps1')
. (Join-Path $PSScriptRoot '_resources.ps1')
. (Join-Path $PSScriptRoot '_recovery.ps1')

$script:Validation = $null
$script:ValidationReports = $false # test.ps1 sets it for the groups of tools\_ptbr_reports.ps1
$script:ValidationCoverage = $false # test.ps1 sets it for the group that owes a coverage matrix
$script:ValidationRepo = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$script:ValidationGame = '13 Sentinels: Aegis Rim'
$script:ValidationFailure = '^\s*\|?\s*FAIL(ED)?\b|^not ok\b|\b(error|fatal error):|^ERROR:|^\s*[\w.]*(Error|Exception):|\bundefined (symbol|reference)\b|' +
    '\berror [A-Z]+\d+\b|^CMake Error|\bAssertion\b.*\bfailed|^ninja: (error|build stopped)|^TIMEOUT\b'

# TSR_PROGRESS=1 or 0 forces the redrawn area on or off.
function Test-ValidationTerminal {
    switch ($env:TSR_PROGRESS) { '1' { return $true } '0' { return $false } }
    if ($env:TERM -eq 'dumb') { return $false }
    try { return -not [Console]::IsOutputRedirected -and [bool]$Host.UI.SupportsVirtualTerminal } catch { return $false }
}
function Get-ValidationWidth {
    if ($env:TSR_PROGRESS_WIDTH -match '^\d+$') { return [int]$env:TSR_PROGRESS_WIDTH }
    try { if ([Console]::WindowWidth -gt 12) { return [Console]::WindowWidth - 1 } } catch { $null = $_ }
    return 80
}

function Get-ValidationGit([string[]]$Arguments) {
    if (-not (Get-Command git -ErrorAction SilentlyContinue)) { return '' }
    $ErrorActionPreference = 'Continue'
    try { $text = "$(& git -C $script:ValidationRepo @Arguments 2>$null)".Trim(); if ($LASTEXITCODE -eq 0) { return $text } } catch { $null = $_ }
    return ''
}

function Get-ValidationSecrets {
    $values = @(Get-ChildItem Env: | Where-Object { $_.Name -match 'PASSWORD|PASSWD|PASSCODE|SECRET|TOKEN|CREDENTIAL|API_?KEY|PRIVATE_?KEY' } | ForEach-Object { "$($_.Value)" })
    return @($values | Where-Object { $_.Length -ge 4 -and $_ -notmatch '^(\d{1,7}|true|false)$' } | Select-Object -Unique | Sort-Object -Property Length -Descending)
}

# A Windows path as it is written by Windows tools, by MSYS2 and in WSL, also with its separators escaped.
function Get-PathPattern([string]$Path) {
    $parts = @($Path.TrimEnd('\', '/') -split '[\\/]+' | Where-Object { $_ })
    if ($parts.Count -lt 2) { return $null }
    $first = [regex]::Escape($parts[0])
    if ($parts[0] -match '^([A-Za-z]):$') { $first = "(?:${first}|/mnt/$($Matches[1])|/$($Matches[1]))" } else { $first = "[\\/]+$first" }
    return $first + '[\\/]+' + ((@($parts | Select-Object -Skip 1) | ForEach-Object { [regex]::Escape($_) }) -join '[\\/]+')
}

# What must not reach a file that is shared, as pairs of pattern and replacement, applied in order.
function Get-ValidationFilters {
    $filters = New-Object System.Collections.Generic.List[object]
    $add = { param($pattern, $with) $filters.Add([pscustomobject]@{ Regex = (New-Object regex($pattern, 'IgnoreCase, CultureInvariant')); With = $with }) }
    foreach ($secret in Get-ValidationSecrets) { & $add ([regex]::Escape($secret)) '***' }
    $root = Get-PathPattern $script:ValidationRepo
    if ($root) { & $add "$root[\\/]+" ''; & $add "$root(?![\w-])" '.' }
    foreach ($name in 'TSR_TEST_PACKAGES', 'TSR_TEST_INSTALL', 'TSR_TEST_IMAGES', 'TSR_TEST_MOD_PACKAGE', 'TSR_TEST_GAMES') {
        $pattern = Get-PathPattern "$([Environment]::GetEnvironmentVariable($name))"
        if ($pattern) { & $add "$pattern(?![\w-])" "<$name>" }
    }
    foreach ($folder in "$env:TEMP", [IO.Path]::GetTempPath()) { $pattern = Get-PathPattern $folder; if ($pattern) { & $add "$pattern(?![\w-])" '<temp>' } }
    $parent = Get-PathPattern (Split-Path $script:ValidationRepo -Parent)
    if ($parent) { & $add "$parent(?![\w-])" '<repos>' }
    foreach ($folder in "$env:USERPROFILE", "$HOME") { $pattern = Get-PathPattern $folder; if ($pattern) { & $add "$pattern(?![\w-])" '<home>' } }
    & $add '(?:[a-z]:|/mnt/[a-z]|(?<![\w.])/[a-z])[\\/]+Users[\\/]+[^\\/\s"''<>|:;,)]+' '<home>'
    & $add '(?<![\w.\-])/home/[^\\/\s"''<>|:;,)]+' '<home>'
    $common = 'root', 'user', 'users', 'admin', 'administrator', 'runner', 'test', 'tests', 'build', 'game', 'default', 'windows', 'linux'
    foreach ($name in "$env:USERNAME", (Get-ValidationGit 'config', 'user.name')) {
        if ($name.Length -ge 3 -and $common -notcontains $name) { & $add "(?<!\w)$([regex]::Escape($name))(?!\w)" '<user>' }
    }
    if ("$env:COMPUTERNAME".Length -ge 4 -and $common -notcontains $env:COMPUTERNAME) { & $add "(?<!\w)$([regex]::Escape($env:COMPUTERNAME))(?!\w)" '<computer>' }
    & $add '://[^/\s:@]+:[^/\s@]+@' '://***@'
    & $add '(?<![\w.+-])[\w.+-]+@[\w-]+(\.[\w-]+)+' '<email>'
    & $add '\b(gh[pousr]_\w{20,}|github_pat_\w{20,}|sk-[\w-]{20,}|xox[abpr]-[\w-]{10,}|AKIA\w{16})' '***'
    & $add '\b(authorization["'']?\s*[:=]\s*)(?:(?:basic|bearer)\s+)?[^\s,;]+' '$1***'
    & $add '\b(bearer\s+)[\w.~+/-]{8,}=*' '$1***'
    & $add '\b(\w*(?:password|passwd|passcode|secret|token|credential|api_?key|private_?key)\w*["'']?\s*(?:=|:(?!:))\s*)("[^"]*"|''[^'']*''|[^\s,;]+)' '$1***'
    return , $filters
}

function Protect-ValidationText([string]$Text) {
    foreach ($filter in $script:Validation.Filters) { $Text = $filter.Regex.Replace($Text, $filter.With) }
    return $Text
}

function Open-ValidationLog([string]$Path) {
    $stream = New-Object IO.FileStream($Path, [IO.FileMode]::Append, [IO.FileAccess]::Write, [IO.FileShare]::ReadWrite)
    $writer = New-Object IO.StreamWriter($stream, (New-Object Text.UTF8Encoding($false)))
    $writer.AutoFlush = $true
    return $writer
}

function New-ValidationRunDirectory([string]$Root) {
    New-Item -ItemType Directory -Force -Path $Root, (Join-Path $Root 'latest') -ErrorAction Stop | Out-Null
    $last = 0
    foreach ($directory in @(Get-ChildItem -LiteralPath $Root -Directory -Filter 'run_*')) {
        if ($directory.Name -match '^run_(\d+)$') { $last = [Math]::Max($last, [int]$Matches[1]) }
    }
    for ($number = $last + 1; $number -lt $last + 1000; $number++) {
        $path = Join-Path $Root ('run_{0:D3}' -f $number)
        if (Test-Path -LiteralPath $path) { continue }
        New-Item -ItemType Directory -Force -Path $path -ErrorAction Stop | Out-Null
        # Two runs can both make the folder; only one can create the file.
        $file = Join-Path $path 'validation.log'
        try { [IO.File]::Open($file, [IO.FileMode]::CreateNew).Dispose() } catch { if (Test-Path -LiteralPath $file) { continue }; throw }
        return $path
    }
    throw "no free run folder under $Root"
}

function Get-ValidationNow { if ($null -ne $script:Validation.Time) { [double]$script:Validation.Time } else { $script:Validation.Clock.Elapsed.TotalSeconds } }

# Throws when validation.log cannot be created: there is no run without it.
function Start-Validation([string]$Scope, [string]$Command, [bool]$ShowVerbose = $false, [string]$Root = '', [string]$HistoryPath = '') {
    if (-not $Root) { $Root = Join-Path $script:ValidationRepo 'build\logs\validation' }
    if (-not $HistoryPath) { $HistoryPath = Join-Path $script:ValidationRepo 'build\test-history\timings.json' }
    $script:Validation = $null
    $directory = New-ValidationRunDirectory ([IO.Path]::GetFullPath($Root))
    New-Item -ItemType Directory -Path (Join-Path $directory 'suites') -ErrorAction Stop | Out-Null
    $path = Join-Path $directory 'validation.log'
    $log = Open-ValidationLog $path
    $encoding = $null
    try { $encoding = [Console]::OutputEncoding; [Console]::OutputEncoding = New-Object Text.UTF8Encoding($false) } catch { $null = $_ }
    $setup = New-ProgressUnit '' '' 'setup' 'runner'
    $script:Validation = @{
        Scope = $Scope; Command = $Command; Directory = $directory; Path = $path; Latest = (Join-Path $Root 'latest'); Log = $log; Encoding = $encoding
        Clock = [Diagnostics.Stopwatch]::StartNew(); Time = $null; Started = (Get-Date); Verbose = $ShowVerbose
        Interactive = (-not $ShowVerbose -and (Test-ValidationTerminal)); Drawn = 0; LastDraw = 0.0; Tick = 0; Closed = $false; Percent = 0
        Units = (New-Object System.Collections.Generic.List[object]); Setup = $setup; Current = $setup; Writers = @{}
        Platform = ''; Stage = 'Preparing'; StageStart = 0.0; Info = [ordered]@{}; Warnings = [ordered]@{}; LastLine = ''; Owner = ''; LinuxUsed = $false
        Matrix = $null; Told = $null; Left = ''; Job = $null; Saved = 0.0; Use = @{ At = 0.0; Logged = -30.0; Cpu = 0.0; Share = 0.0; Text = ''; Budget = 0L; Compilers = 0; Tests = 0; Lanes = 0; Note = '' }; Linux = @{ At = 0.0; Cpu = 0.0; Share = 0.0; Free = 0; Used = 0; Processes = 0 }; History = (New-TestHistory $HistoryPath); Filters = (New-Object System.Collections.Generic.List[object]); Reports = $null
    }
    $v = $script:Validation
    $v.Filters = Get-ValidationFilters
    $version = 'unknown'
    $cmake = Join-Path $script:ValidationRepo 'CMakeLists.txt'
    if ((Test-Path -LiteralPath $cmake) -and [IO.File]::ReadAllText($cmake) -match '(?m)^\s*project\([^)]*?VERSION\s+([\d.]+)') { $version = $Matches[1] }
    $commit = Get-ValidationGit 'rev-parse', '--short=8', 'HEAD'
    if ($commit -and (Get-ValidationGit 'status', '--porcelain')) { $commit += ' with local changes' }
    $branch = Get-ValidationGit 'rev-parse', '--abbrev-ref', 'HEAD'
    $v.Info['Project'] = "$($script:ValidationGame) PC Port $version"
    $v.Info['Run'] = Split-Path $directory -Leaf
    $v.Info['Started'] = $v.Started.ToString('yyyy-MM-dd HH:mm:ss zzz')
    $v.Info['Branch'] = if ($branch) { $branch } else { 'unknown' }
    $v.Info['Commit'] = if ($commit) { $commit } else { 'unknown' }
    $v.Info['Command'] = $Command
    $v.Info['Scope'] = $Scope
    $v.Info['System'] = "$([Environment]::OSVersion.VersionString), $([Environment]::ProcessorCount) logical processors, PowerShell $($PSVersionTable.PSVersion)"
    foreach ($name in $v.Info.Keys) { $log.WriteLine((Protect-ValidationText ('{0,-9} {1}' -f "${name}:", $v.Info[$name]))) }
    if ($v.History.Problem) { $log.WriteLine("History:  ignored, $($v.History.Problem)") }
    [Console]::WriteLine("$($script:ValidationGame) | $Scope")
    [Console]::WriteLine('')
    if ($script:ValidationReports) { try { $v.Reports = Start-PtBrReports $v $script:ValidationRepo } catch { $log.WriteLine("Storage: not measured, $($_.Exception.Message)") } }
    Write-ValidationFiles 'RUNNING'
    Write-ValidationProgress -Force
}

function Get-ValidationUnit([string]$Platform, [string]$Name) {
    foreach ($unit in $script:Validation.Units) { if ($unit.Platform -eq $Platform -and $unit.Name -eq $Name) { return $unit } }
}

function Set-ValidationStage([string]$Platform, [string]$Text) {
    $v = $script:Validation
    if ($v.Platform -eq $Platform -and $v.Stage -eq $Text) { return }
    # Counting up through a build is one stage.
    if ($v.Platform -ne $Platform -or ($v.Stage -replace ' \d+/\d+$', '') -ne ($Text -replace ' \d+/\d+$', '')) { $v.StageStart = Get-ValidationNow }
    $v.Platform = $Platform
    $v.Stage = $Text
}

function Get-StageName([string]$Text) {
    switch -Regex ($Text) {
        '^Mirroring' { return 'Syncing sources' }
        '^Toolchain' { return 'Checking the toolchain' }
        '^(Third-party|Fetching)' { return 'Fetching dependencies' }
        '^FFmpeg' { return 'Preparing FFmpeg' }
        '^Configuring' { return 'Configuring (CMake)' }
        '^Building' { return 'Compiling' }
    }
    return Limit-Text $Text 40
}

function Get-UnitTitle($Unit) { if ($Unit.Kind -eq 'build') { 'Preparation and build' } elseif ($Unit.Kind -eq 'setup') { 'Runner' } else { $Unit.Name } }

function Get-SuiteWriter($Unit) {
    $v = $script:Validation
    $name = (("$($Unit.Platform)_$($Unit.Name)".ToLowerInvariant()) -replace '[^a-z0-9._-]+', '_').Trim('_') + '.log'
    if (-not $v.Writers.ContainsKey($name)) { $v.Writers[$name] = Open-ValidationLog (Join-Path $v.Directory "suites\$name") }
    return $v.Writers[$name]
}

function Write-ValidationText([string]$Line) {
    $v = $script:Validation
    $v.Log.WriteLine($Line)
    if ($v.Verbose) { [Console]::WriteLine($Line) }
    (Get-SuiteWriter $v.Current).WriteLine($Line)
}

# Keeps every distinct failure line with the lines that explain it.
function Add-ValidationFailure($Unit, [string]$Line) {
    if ($Line -cmatch $script:ValidationFailure) {
        $text = $Line.Trim()
        $Unit.LastFailure = $text
        if ($Unit.Failures.Contains($text)) { $Unit.Failures[$text].Count++; $Unit.Context = 0 }
        elseif ($Unit.Failures.Count -lt 100) { $Unit.Failures[$text] = @{ Count = 1; Context = @() }; $Unit.Context = 5 }
        else { $Unit.Context = 0 }
    } elseif ($Unit.Context -gt 0 -and $Line -cmatch '^\s+\S|^\s*>>>|^(expected|actual|observed|got|value|symbol|location)\b') {
        $Unit.Failures[$Unit.LastFailure].Context += $Line.TrimEnd()
        $Unit.Context--
    } else { $Unit.Context = 0 }
}

function Update-ValidationActivity([string]$Line) {
    $v = $script:Validation
    if ($v.Current.Kind -eq 'test') { return }
    if ($Line -match '^\[(\d+)/(\d+)\] (.*)$') {
        if ($Matches[3] -match '^Re-running CMake') { Set-ValidationStage $v.Platform 'Configuring (CMake)'; return }
        if ($Matches[3] -match '^Re-checking') { return }
        $v.Current.Share = [Math]::Max($v.Current.Share, [double]$Matches[1] / [Math]::Max([int]$Matches[2], 1))
        Set-ValidationStage $v.Platform "Compiling $($Matches[1])/$($Matches[2])"
    } elseif ($Line -match '^==> (.+)$') {
        $text = $Matches[1]
        if ($text -match '^Toolchain (.+)$' -and $v.Platform) { Set-ValidationInfo "$($v.Platform) toolchain" $Matches[1] }
        Set-ValidationStage $v.Platform (Get-StageName $text)
    }
}

function Set-ValidationInfo([string]$Name, [string]$Text) {
    $v = $script:Validation
    $v.Info[$Name] = Protect-ValidationText $Text
    $v.Log.WriteLine("${Name}: $($v.Info[$Name])")
}

function Start-ValidationUnit($Unit) {
    $v = $script:Validation
    if ($Unit.State -ne 'RUNNING') { $Unit.State = 'RUNNING'; $Unit.Start = Get-ValidationNow }
    $v.Current = $Unit
    $null = Get-SuiteWriter $Unit
    if ($Unit.Platform -eq 'Linux') { $v.LinuxUsed = $true }
    $v.Log.WriteLine('')
    $header = "===== $($Unit.Platform) | $(Get-UnitTitle $Unit) | $((Get-Date).ToString('HH:mm:ss')) ====="
    $v.Log.WriteLine($header)
    if ($v.Verbose) { [Console]::WriteLine(''); [Console]::WriteLine($header) }
    Set-ValidationStage $Unit.Platform $(if ($Unit.Kind -eq 'build') { 'Preparing' } else { $Unit.Name })
}

# What a program says it covered; Proven has only what a scenario that then passed said.
function Add-ValidationCoverage($Unit, [string]$Line) {
    if ($Line -cmatch '^coverage: (.+ \| [A-Z0-9]+-[\d.]+)$') {
        if (-not $Unit.Coverage.Contains($Matches[1])) { $Unit.Coverage.Add($Matches[1]) }
        if ($null -ne $Unit.Scenario) { $Unit.Scenario.Add($Matches[1]) }
    } elseif ($Line -cmatch '^start   \d+ ') { $Unit.Scenario = New-Object System.Collections.Generic.List[string] }
    elseif ($null -ne $Unit.Scenario -and $Line -cmatch '^(ok|failed|not run) +\d+ .* \(\d+\)$') {
        if ($Matches[1] -eq 'ok') { $Unit.Proven.AddRange($Unit.Scenario) }
        $Unit.Scenario = $null
    }
}

# A failure takes with it only what its own scenario covered; an end before the last scenario takes everything.
function Limit-ValidationCoverage($Unit) {
    if ($Unit.State -in 'PASS', 'PARTIAL', 'SKIPPED') { return }
    $Unit.Coverage.Clear()
    if ($Unit.State -eq 'FAIL' -and "$($Unit.Code)" -eq '1' -and $null -eq $Unit.Scenario) { $Unit.Coverage.AddRange($Unit.Proven) }
}

function Complete-ValidationUnit($Unit, [string]$State, [double]$Seconds, [string]$Reason = '') {
    $v = $script:Validation
    $Unit.State = $State
    $Unit.Seconds = $Seconds
    $Unit.Reason = Protect-ValidationText $Reason
    Limit-ValidationCoverage $Unit
    $checks = if ($null -ne $Unit.Checks) { ", $($Unit.Checks) checks" } else { '' }
    $code = if ("$($Unit.Code)" -ne '') { ", exit code $($Unit.Code)" } else { '' }
    $line = "RESULT $($Unit.Platform) | $(Get-UnitTitle $Unit): $State in $($Seconds.ToString('0.0', [cultureinfo]::InvariantCulture)) s$checks$code$(if ($Unit.Reason) { " - $($Unit.Reason)" })"
    $v.Log.WriteLine($line)
    if ($v.Verbose) { [Console]::WriteLine($line) }
    Add-TimingSample $v.History (Get-TimingKey $Unit.Platform $Unit.Name) $State $Seconds
    if ($v.Current -eq $Unit) {
        $v.Current = $v.Setup
        Set-ValidationStage $Unit.Platform 'Preparing the next step'
    }
}

function Read-ValidationMarker([string]$Line) {
    $v = $script:Validation
    $parts = $Line.Split('|')
    switch ($parts[0]) {
        '@@tsr-unit' {
            $estimate = Get-DurationEstimate $v.History (Get-TimingKey $parts[2] $parts[4])
            $unit = New-ProgressUnit $parts[1] $parts[2] $parts[3] $parts[4] $(if ($null -ne $estimate) { $estimate } else { 60 })
            if ($parts.Count -gt 5) { $unit.Only = $parts[5] }
            $v.Units.Add($unit)
        }
        '@@tsr-recovered' { Read-RecoveredResults }
        '@@tsr-left' { $v.Left = Protect-ValidationText $parts[1] }
        '@@tsr-share' { $unit = Get-ValidationUnit $parts[1] $parts[2]; if ($unit) { $unit.Share = [double]::Parse($parts[3], [cultureinfo]::InvariantCulture) } }
        '@@tsr-wait' { $unit = Get-ValidationUnit $parts[1] $parts[2]; if ($unit) { $unit.State = 'WAITING' } }
        '@@tsr-used' { $unit = Get-ValidationUnit $parts[1] $parts[2]; if ($unit) { $unit.Peak = [long]$parts[3]; $unit.Cpu = [double]::Parse($parts[4], [cultureinfo]::InvariantCulture); $unit.Tier = $parts[5]; $unit.Use = Protect-ValidationText (Get-UnitUse $parts) } }
        '@@tsr-budget' { $v.Use.Budget = [long]$parts[1]; $v.Use.Compilers = [int]$parts[2]; $v.Use.Tests = [int]$parts[3]; $v.Use.Lanes = [int]$parts[4]; $v.Use.Note = $parts[5] }
        '@@tsr-linux' { Set-LinuxUse ([long]$parts[1]) ([long]$parts[2]) ([double]$parts[3] / 1e6) ([int]$parts[4]) }
        '@@tsr-info' { Set-ValidationInfo $parts[1] ($parts[2..($parts.Count - 1)] -join '|') }
        '@@tsr-stage' { Set-ValidationStage $parts[1] (Protect-ValidationText $parts[2]) }
        # Running beside others: its lines come later, all together, after its "begin".
        '@@tsr-run' { $unit = Get-ValidationUnit $parts[1] $parts[2]; if ($unit) { $unit.State = 'RUNNING'; $unit.Start = Get-ValidationNow; if ($unit.Platform -eq 'Linux') { $v.LinuxUsed = $true } } }
        '@@tsr-begin' { $unit = Get-ValidationUnit $parts[1] $parts[2]; if ($unit) { Start-ValidationUnit $unit } }
        '@@tsr-note' { $unit = Get-ValidationUnit $parts[1] $parts[2]; if ($unit) { $unit.Notes.Add((Protect-ValidationText $parts[3])) } }
        '@@tsr-end' {
            $unit = Get-ValidationUnit $parts[1] $parts[2]
            if (-not $unit) { return }
            if ($parts[5] -ne '') { $unit.Checks = [long]$parts[5] }
            $unit.Code = $parts[6]
            Complete-ValidationUnit $unit $parts[3] ([double]::Parse($parts[4], [cultureinfo]::InvariantCulture)) $parts[7]
            if ($unit.Kind -eq 'test') { Save-RunResult $v.Directory $unit }
            if ((Get-ValidationNow) - $v.Saved -ge 10) { Write-ValidationFiles 'RUNNING' }
        }
    }
}

# What the captured script found in earlier runs: the results that still hold are this run's too.
function Read-RecoveredResults {
    $v = $script:Validation
    $v.Told = [IO.File]::ReadAllText((Join-Path $v.Directory 'recovered.json')) | ConvertFrom-Json
    $units = @{}
    foreach ($unit in $v.Units) { $units["$($unit.Platform)|$($unit.Name)"] = $unit }
    foreach ($result in @($v.Told.kept)) {
        $unit = $units["$($result.Platform)|$($result.Name)"]
        if (-not $unit) { continue }
        $unit.State = $result.State; $unit.Run = $result.Run; $unit.Reason = "$($result.Reason)"; $unit.Seconds = [double]$result.Seconds; $unit.Checks = $result.Checks
        foreach ($note in @($result.Notes)) { $unit.Notes.Add("$note") }
        foreach ($cell in @($result.Coverage)) { $unit.Coverage.Add("$cell") }
    }
    Write-ValidationFiles 'RUNNING'
}

# One line from the fields of Send-Use in tools\_scheduler.ps1; what UbuntuBuild does not tell is left out.
function Get-UnitUse([string[]]$Parts) {
    $peak, $cpu, $before, $after, $one, $most, $started, $left, $grown = @(3, 4, 6, 7, 8, 9, 10, 11, 12 | ForEach-Object { [double]::Parse($Parts[$_], [cultureinfo]::InvariantCulture) })
    $megabytes = { param([double]$bytes) "$([int]($bytes / 1MB)) MB" }
    $text = "$(Format-Memory $before) available before, $(Format-Memory $after) after"
    if ($peak) { $text += "; at most $(& $megabytes $peak) together$(if ($one) { " and $(& $megabytes $one) in one process" })" }
    $text += "; processors $($cpu.ToString('0.0', [cultureinfo]::InvariantCulture)) s$(if ($most) { ", at most $($most.ToString('0.0', [cultureinfo]::InvariantCulture))% of all for a second" })"
    if ($started) { $text += "; $([int]$started) process(es), $([int]$left) left" }
    if ($Parts[13]) { $text += "; grew most, by $(& $megabytes $grown), in $($Parts[13])" }
    return $text
}

function Set-LinuxUse([long]$Free, [long]$Used, [double]$Cpu, [int]$Processes) {
    $linux, $now = $script:Validation.Linux, (Get-ValidationNow)
    if ($now -gt $linux.At) { $linux.Share = 100 * [Math]::Max(0.0, $Cpu - $linux.Cpu) / (($now - $linux.At) * [Environment]::ProcessorCount) }
    $linux.At = $now; $linux.Cpu = $Cpu; $linux.Free = $Free; $linux.Used = $Used; $linux.Processes = $Processes
}

# The progress area's last line; the budget is known once something is scheduled.
function Get-UseText([double]$Cpu, [double]$Memory, [double]$Free, $Use) {
    $format = { param($text, $values) [string]::Format([cultureinfo]::InvariantCulture, $text, [object[]]$values) }
    if (-not $Use.Budget) { return & $format 'CPU {0:0}% | Memory {1:0.0} GB | Windows free {2:0.0} GB' @($Cpu, $Memory, $Free) }
    $text = & $format 'CPU {0:0}% | free {1:0.0} GB | run {2:0.0}/{3:0.0} GB | compilers {4} | tests {5}' @($Cpu, $Free, $Memory, ($Use.Budget / 1GB), $Use.Compilers, $Use.Tests)
    if ($Use.Note) { $text += " | $($Use.Note)" }
    return $text
}

# What the run takes of the computer, all of it: on the progress area every two seconds and in the log every half a minute.
function Update-ValidationUse {
    $v = $script:Validation
    if (-not $v.Job) { return }
    $use, $linux, $now = $v.Use, $v.Linux, (Get-ValidationNow)
    if ($now - $use.At -lt 2) { return }
    $job = $v.Job.Usage()
    $use.Share = 100 * [Math]::Max(0.0, $job.CpuSeconds - $use.Cpu) / (($now - $use.At) * [Environment]::ProcessorCount)
    $use.At = $now
    $use.Cpu = $job.CpuSeconds
    if ($now - $linux.At -gt 30) { $linux.Share = 0; $linux.Used = 0; $linux.Processes = 0 }
    $cpu, $memory, $free = ($use.Share + $linux.Share), (($job.Memory / 1GB) + ($linux.Used / 1024)), ((Get-FreeMemory) / 1GB)
    $format = { param($text, $values) [string]::Format([cultureinfo]::InvariantCulture, $text, [object[]]$values) }
    $use.Text = Get-UseText $cpu $memory $free $use
    if ($now - $use.Logged -lt 30) { return }
    $use.Logged = $now
    $line = & $format 'RESOURCES processors {0:0.0}% of all (limit {1:0}%); memory {2:0.0} GB (limit {3:0} GB; Windows peak {4:0.0}, Linux {5:0.0}); processes {6} on Windows, {7} on Linux; free {8:0.0} GB on Windows' @($cpu, (100 * $script:Limits.Cpu), $memory, ($script:Limits.Memory / 1GB), ($job.PeakMemory / 1GB), ($linux.Used / 1024), $job.Processes, $linux.Processes, $free)
    if ($use.Budget) { $line += & $format '; budget {0:0.0} GB, {1} compiler(s), {2} test(s)' @(($use.Budget / 1GB), $use.Compilers, $use.Tests) }
    if ($linux.Free) { $line += & $format ', {0:0.0} GB in UbuntuBuild' @(, ($linux.Free / 1024)) }
    $v.Log.WriteLine("$line; largest (name, process, MB): $(@($v.Job.Largest(3)) -join ', ')")
}

function Add-ValidationLine([string]$Line) {
    $v = $script:Validation
    $Line = ($Line -replace "$([char]27)(\[[0-9;?]*[ -/]*[@-~]|\][^$([char]7)]*$([char]7))", '').TrimEnd("`r")
    if ($Line.StartsWith('@@tsr-')) { Read-ValidationMarker $Line; return }
    $Line = Protect-ValidationText $Line
    Write-ValidationText $Line
    if ($Line.Trim()) { $v.LastLine = $Line.Trim() }
    if ($Line -match '\bwarning:' -and $v.Warnings.Count -lt 500) { $v.Warnings[$Line.Trim()] = 1 + [int]$v.Warnings[$Line.Trim()] }
    Add-ValidationCoverage $v.Current $Line
    Add-ValidationFailure $v.Current $Line
    Update-ValidationActivity $Line
}

# How many run at once for the estimate of the time left.
function Get-ValidationLanes { if ($script:Validation.Use.Lanes) { $script:Validation.Use.Lanes } else { $script:Limits.Programs } }

# An interactive terminal redraws one area in place; other outputs get one line every half a minute.
function Write-ValidationProgress([switch]$Force) {
    $v = $script:Validation
    if ($v -and $v.Reports) { try { Update-PtBrReports $v.Reports (Get-ValidationNow) } catch { $null = $_ } }
    if ($v -and -not $v.Closed) { try { Update-ValidationUse } catch { $null = $_ } }
    if (-not $v -or $v.Verbose -or $v.Closed) { return }
    $now = Get-ValidationNow
    $v.Percent = [Math]::Max($v.Percent, (Get-ProgressPercent $v.Units.ToArray() $false))
    if ($v.Interactive) {
        if (-not $Force -and $now - $v.LastDraw -lt 0.5) { return }
        $escape = [char]27
        $text = if ($v.Drawn) { "$escape[$($v.Drawn)A`r" } else { '' }
        $lines = Get-ProgressLines $v.Units.ToArray() $now $v.Percent $v.Platform $v.Stage $v.StageStart $v.Tick (Get-ValidationWidth) (Get-ValidationLanes) $v.Use.Text
        foreach ($line in $lines) { $text += "$escape[2K$line`n" }
        [Console]::Out.Write($text)
        $v.Drawn = $lines.Count
        $v.Tick++
    } else {
        if ($Force -or $now - $v.LastDraw -lt 30) { return }
        $lines = Get-ProgressLines $v.Units.ToArray() $now $v.Percent $v.Platform $v.Stage $v.StageStart 0 500 (Get-ValidationLanes) $v.Use.Text
        [Console]::WriteLine("[$($v.Percent)%] $($lines[1] -replace ' \S$', '') | $($lines[2]) | $($lines[3])$(if ($v.Use.Text) { " | $($v.Use.Text)" })")
    }
    $v.LastDraw = $now
}

function Clear-ValidationProgress {
    $v = $script:Validation
    if ($v.Drawn) { [Console]::Out.Write("$([char]27)[$($v.Drawn)A`r$([char]27)[0J") }
    $v.Drawn = 0
}

function Get-ValidationTests { @($script:Validation.Units | Where-Object { $_.Kind -eq 'test' }) }

function Get-StateOf($Tests) {
    $tests = @($Tests)
    $passed = @($tests | Where-Object { $_.State -eq 'PASS' }).Count
    if (@($tests | Where-Object { Test-UnitFailed $_ }).Count) { return 'FAIL' }
    if ($tests.Count -and $passed -eq $tests.Count) { return 'PASS' }
    if ($passed -or @($tests | Where-Object { $_.State -eq 'PARTIAL' }).Count) { return 'PARTIAL' }
    foreach ($state in 'SKIPPED', 'BLOCKED') { if (@($tests | Where-Object { $_.State -eq $state }).Count) { return $state } }
    return 'NOT RUN'
}

function Get-FailureLines($Unit, [int]$Most, [bool]$Context) {
    foreach ($text in @($Unit.Failures.Keys | Select-Object -First $Most)) {
        $failure = $Unit.Failures[$text]
        "$text$(if ($failure.Count -gt 1) { " (x$($failure.Count))" })"
        if ($Context) { foreach ($line in $failure.Context) { "  $($line.Trim())" } }
    }
    if ($Context -and $Unit.Failures.Count -gt $Most) { "... $($Unit.Failures.Count - $Most) more distinct lines above" }
}

# The scenarios of a test that ended their own process: the test goes on after them and fails with an ordinary exit code.
function Get-InnerCrashes($Unit) {
    foreach ($text in $Unit.Failures.Keys) {
        if ($text -match 'scenario (\d+) ended its process with code (-?\d+) \((0x[0-9A-Fa-f]+)\); the last line before it: (.*)$') {
            [ordered]@{ scenario = [int]$Matches[1]; code = $Matches[2]; hex = $Matches[3]; said = (Limit-Text $Matches[4] 160) }
        }
    }
}

# A run that ended before its tests: what stopped it.
function Get-ValidationStop {
    $v = $script:Validation
    $lines = @(Get-FailureLines $v.Setup 1 $false)
    foreach ($unit in $v.Units) { if (-not $lines.Count -and $unit.Kind -eq 'build') { $lines = @(Get-FailureLines $unit 1 $false) } }
    if ($lines.Count) { return $lines[0] }
    if ($v.LastLine) { return $v.LastLine }
    return 'the run ended without a result'
}

function Get-ValidationProblems([int]$Width) {
    $v = $script:Validation
    $failed = @(Get-ValidationTests | Where-Object { Test-UnitFailed $_ })
    $shown = @{}
    foreach ($unit in @($failed | Select-Object -First 5)) {
        Limit-Text "$($unit.State)  $($unit.Platform) | $($unit.Name): $($unit.Reason)" $Width
        $source = $unit
        if ($unit.Reason -match 'did not build') { $source = Get-ValidationUnit $unit.Platform 'build' }
        if ($source) {
            foreach ($line in @(Get-FailureLines $source 3 $false)) {
                if ($shown.ContainsKey($line) -or $unit.Reason.Contains($line)) { continue }
                $shown[$line] = $true
                Limit-Text "      $line" $Width
            }
        }
    }
    if ($failed.Count -gt 5) { "... $($failed.Count - 5) more failed suites in the log" }
    $reasons = [ordered]@{}
    foreach ($unit in Get-ValidationTests | Where-Object { Test-UnitIncomplete $_ }) {
        $key = "$($unit.State)|$($unit.Platform)|$($unit.Reason)"
        if (-not $reasons.Contains($key)) { $reasons[$key] = @() }
        $reasons[$key] += $unit.Name
    }
    foreach ($key in $reasons.Keys) {
        $state, $platform, $reason = $key.Split('|', 3)
        Limit-Text "$state  $platform | $(if ($reasons[$key].Count -gt 1) { "$($reasons[$key].Count) suites" } else { $reasons[$key][0] }): $reason" $Width
    }
}

function Get-ValidationTotals([string]$State) {
    $tests = @(Get-ValidationTests)
    $failures = @($tests | Where-Object { Test-UnitFailed $_ }).Count
    $missing = @($tests | Where-Object { $_.State -in 'NOT RUN', 'INTERRUPTED' }).Count
    $reused = @($tests | Where-Object { $_.Run }).Count
    $line = "$State $(@($tests | Where-Object { $_.State -eq 'PASS' }).Count)/$($tests.Count) | $failures failure$(if ($failures -ne 1) { 's' })"
    foreach ($state in 'PARTIAL', 'SKIPPED', 'BLOCKED') {
        $count = @($tests | Where-Object { $_.State -eq $state }).Count
        if ($count) { $line += " | $count $($state.ToLowerInvariant())" }
    }
    if ($missing) { $line += " | $missing not run" }
    if ($reused) { $line += " | $reused from earlier runs" }
    return "$line | $(Format-RunTime (Get-ValidationNow))"
}

function Get-ValidationFinalLines([string]$State, [string]$Stop, [int]$Width) {
    $v = $script:Validation
    Format-ProgressBar $v.Percent $Width
    ''
    $tests = @(Get-ValidationTests)
    $rows = @($tests | ForEach-Object { $_.Row } | Select-Object -Unique)
    $size = 10
    foreach ($row in $rows) { $size = [Math]::Max($size, $row.Length + 1) }
    foreach ($row in $rows) {
        $mine = @($tests | Where-Object { $_.Row -eq $row })
        ("{0,-$size} {1,-7} {2}/{3}" -f $row, (Get-StateOf $mine), @($mine | Where-Object { $_.State -eq 'PASS' }).Count, $mine.Count)
    }
    if ($rows.Count) { '' }
    # A diagnosis may wrap; only the redrawn area must not.
    $wide = [Math]::Max($Width, 400)
    $problems = @(Get-ValidationProblems $wide)
    if ($Stop) { $problems += Limit-Text "$(if ($State -eq 'INTERRUPTED') { 'INTERRUPTED' } elseif ($v.Left) { 'LEFT' } else { 'ERROR' })  $Stop" $wide }
    $waiting = @($tests | Where-Object { $_.State -in 'NOT RUN', 'INTERRUPTED' } | ForEach-Object { "$($_.Platform) $($_.Name)" })
    if ($waiting.Count -and @($tests).Count -gt $waiting.Count) { $problems += "NOT RUN  $($waiting -join ', ')" }
    if ($problems.Count) { $problems; '' }
    Get-ValidationTotals $State
}

# What the results do not cover: checks this run owed, what nothing depends on, and what was left out on purpose.
function Get-CoverageLines($Tests) {
    $kinds = [ordered]@{ 'Not checked' = '^(skipped|not covered): '; 'Optional and absent' = '^optional: '; 'Left out on purpose' = '^filtered: ' }
    foreach ($kind in $kinds.Keys) {
        $lines = @(foreach ($unit in $Tests) {
            $notes = @($unit.Notes | Where-Object { $_ -match $kinds[$kind] } | Select-Object -Unique)
            if ($kind -eq 'Not checked' -and -not $notes.Count -and (Test-UnitIncomplete $unit)) { $notes = @("$($unit.State): $($unit.Reason)") }
            foreach ($note in $notes) { "  $($unit.Platform) | $($unit.Name): $($note -replace $kinds[$kind], '')" }
        })
        "${kind}: $($lines.Count)"
        $lines
    }
}

function Get-ValidationReport([string]$State, [string]$Stop = '') {
    $v = $script:Validation
    "$($script:ValidationGame) | $($v.Scope) | $State"
    ''
    foreach ($name in $v.Info.Keys) { "${name}: $($v.Info[$name])" }
    "Duration: $(Format-RunTime (Get-ValidationNow))"
    ''
    foreach ($unit in $v.Units) {
        $word = if ($unit.State -eq 'WAITING') { if ($State -eq 'RUNNING') { 'WAITING' } else { 'NOT RUN' } } else { $unit.State }
        $line = '{0,-8} {1,-12} {2,-34} {3,-11} {4,8} s' -f $unit.Platform, $unit.Row, (Get-UnitTitle $unit), $word, $unit.Seconds.ToString('0.0', [cultureinfo]::InvariantCulture)
        if ($null -ne $unit.Checks) { $line += "  $($unit.Checks) checks" }
        if ("$($unit.Code)" -ne '') { $line += "  exit code $($unit.Code)" }
        if ($unit.Run) { $line += "  from $($unit.Run)" }
        if ($unit.Peak) { $line += "  peak $([int]($unit.Peak / 1MB)) MB" }
        $line
        if ($unit.Use -and ($unit.Tier -ne 'light' -or $unit.Peak -ge 1GB)) { "    memory: $($unit.Use)" }
        if ($unit.Reason) { "    $($unit.Reason)" }
        foreach ($crash in @(Get-InnerCrashes $unit)) { "    CRASH inside: scenario $($crash.scenario), code $($crash.code) ($($crash.hex)), $($crash.said)" }
        foreach ($note in $unit.Notes) { "    $note" }
    }
    $tests = @(Get-ValidationTests)
    $count = { param($states) @($tests | Where-Object { $_.State -in $states }).Count }
    ''
    "Tests: $(& $count 'PASS') passed, $(& $count 'FAIL', 'TIMEOUT', 'CRASH') failed, $(& $count 'SKIPPED') skipped, $(& $count 'PARTIAL') partial, $(& $count 'BLOCKED') blocked, $($tests.Count) planned"
    $crashes = @($tests | ForEach-Object { Get-InnerCrashes $_ }).Count
    if ($crashes) { "Crashes inside tests: $crashes" }
    Get-CoverageLines $tests
    $checks = 0L
    foreach ($unit in $tests) { if ($null -ne $unit.Checks) { $checks += $unit.Checks } }
    if ($checks) { "Checks: $checks" }
    if ($Stop) { "Stopped: $Stop" }
    $failed = @(@($v.Setup) + $v.Units.ToArray() | Where-Object { $_.Failures.Count -and ((Test-UnitFailed $_) -or $_.State -eq 'INTERRUPTED' -or ($_.Kind -eq 'setup' -and $Stop)) })
    if ($failed.Count) {
        ''
        'FAILURES'
        foreach ($unit in $failed) {
            "  $($unit.Platform) | $(Get-UnitTitle $unit)"
            foreach ($line in @(Get-FailureLines $unit 100 $true)) { "    $line" }
        }
    }
    if ($v.Warnings.Count) {
        ''
        "WARNINGS ($($v.Warnings.Count) distinct)"
        foreach ($text in @($v.Warnings.Keys | Select-Object -First 50)) { "  $text$(if ($v.Warnings[$text] -gt 1) { " (x$($v.Warnings[$text]))" })" }
        if ($v.Warnings.Count -gt 50) { "  ... $($v.Warnings.Count - 50) more above" }
    }
    ''
    "Result: $State"
}

function Write-ValidationFiles([string]$State, [string]$Stop = '', $ExitCode = $null) {
    $v = $script:Validation
    $v.Saved = Get-ValidationNow
    $json = [ordered]@{
        result = $State; exit_code = $ExitCode; stopped = $Stop; info = $v.Info; seconds = [Math]::Round((Get-ValidationNow), 1)
        log = "build/logs/validation/$(Split-Path $v.Directory -Leaf)/validation.log"
        tests = @($v.Units | ForEach-Object {
            [ordered]@{ platform = $_.Platform; group = $_.Row; kind = $_.Kind; name = $_.Name; state = $_.State; run = $_.Run; seconds = $_.Seconds; checks = $_.Checks
                        exit_code = $_.Code; reason = $_.Reason; notes = $_.Notes.ToArray(); coverage = $_.Coverage.ToArray(); by_scenario = $true; inner_crashes = @(Get-InnerCrashes $_); failures = @(Get-FailureLines $_ 100 $true) } })
    }
    $texts = @{ 'summary.txt' = ((@(Get-ValidationReport $State $Stop) -join "`n") + "`n"); 'summary.json' = (ConvertTo-Json $json -Depth 6) }
    foreach ($name in $texts.Keys) {
        foreach ($folder in $v.Directory, $v.Latest) { try { Write-AtomicText (Join-Path $folder $name) $texts[$name] } catch { $null = $_ } }
    }
}

# coverage.md: this run's results with the earlier ones it completes, build by build. Returns how many cells no program told of.
function Write-ValidationCoverage {
    $v = $script:Validation
    $results = @($v.Units | Where-Object { $_.Kind -eq 'test' } | ForEach-Object { ConvertTo-CoverageResult $_ $v.Info['Run'] })
    $matrix = @(Get-CoverageMatrix $results @(Get-ExpectedCoverage))
    $cells = @($matrix | ForEach-Object { $_.Cells.Values })
    $gaps = @($cells | Where-Object { $_ -eq 'GAP' }).Count
    $lines = @(Get-CoverageReport "$($v.Info['Project']) | $($v.Scope)" $results $matrix) + @(Get-KeptReport $v.Told)
    foreach ($folder in $v.Directory, $v.Latest) { [IO.File]::WriteAllText((Join-Path $folder 'coverage.md'), (($lines -join "`n") + "`n"), (New-Object Text.UTF8Encoding($false))) }
    $v.Log.WriteLine('')
    $v.Log.WriteLine('===== Coverage =====')
    foreach ($line in $lines) { $v.Log.WriteLine($line) }
    $v.Matrix = [pscustomobject]@{ Path = (Join-Path $v.Directory 'coverage.md'); Text = "Coverage: $(if ($cells.Count) { Get-StateCounts $cells } else { 'none' })"; Whole = "All tests: $(Get-StateCounts @($results | ForEach-Object { $_.State }))" }
    return $gaps
}

# Ends the run, also from a finally block after Ctrl+C, and prints the last line. $Code is the captured script's exit code.
function Complete-Validation([long]$Code, [switch]$Interrupted, [string]$Problem = '') {
    $v = $script:Validation
    if (-not $v.Closed -and -not $Interrupted -and -not $Problem) { Set-ValidationStage '' 'Collecting the results'; Write-ValidationProgress -Force }
    if (($Interrupted -or $Problem) -and $v.LinuxUsed) { Stop-LinuxOwned $v.Owner }
    $now = Get-ValidationNow
    foreach ($unit in $v.Units) {
        if ($unit.State -eq 'RUNNING') { Complete-ValidationUnit $unit 'INTERRUPTED' ($now - $unit.Start) 'the run ended before its result'; if ($unit.Kind -eq 'test') { try { Save-RunResult $v.Directory $unit } catch { $null = $_ } } }
        elseif ($unit.State -eq 'WAITING') { $unit.State = 'NOT RUN' }
    }
    $tests = @(Get-ValidationTests)
    $state = Get-StateOf $tests
    $missing = @($tests | Where-Object { $_.State -in 'NOT RUN', 'INTERRUPTED' }).Count
    $stop = $Problem
    if ($Interrupted) { $state = 'INTERRUPTED'; $stop = 'the run was stopped before it ended' }
    elseif (@($v.Units | Where-Object { $_.Kind -eq 'build' -and (Test-UnitFailed $_) }).Count) { $state = 'FAIL' }
    elseif ($missing -and $v.Left -and -not $Problem) {
        if ($state -ne 'FAIL') { $state = 'PARTIAL' }
        $stop = "$($v.Left). $missing test(s) are left; the same command goes on with them"
    }
    elseif ($missing -or -not $tests.Count -or $Problem) { $state = 'FAIL'; if (-not $stop) { $stop = Get-ValidationStop } }
    elseif ($Code -ne 0 -and $state -eq 'PASS') { $state = 'FAIL'; $stop = "the runner ended with exit code $Code" }
    $stop = Protect-ValidationText $stop
    $exit = if ($Interrupted -or $state -eq 'FAIL') { 1 } elseif ($Code -gt 0 -and $Code -le 255) { [int]$Code } elseif ($Code) { 1 } elseif ($missing) { 3 } else { 0 }
    if ($script:ValidationCoverage) {
        try { $gaps = Write-ValidationCoverage } catch { $gaps = 0; if ($exit -ne 1) { $state = 'FAIL'; $exit = 1; $stop = "the coverage matrix was not made: $(Protect-ValidationText $_.Exception.Message)" } }
        if ($gaps -and -not $exit) { $state = 'PARTIAL'; $exit = 3; $stop = "$gaps cell(s) of the coverage matrix were not told by a program that passed" }
    }
    $v.Percent = if ($Interrupted -or $missing -or -not $tests.Count) { [Math]::Min($v.Percent, 99) } else { 100 }
    if (-not $Interrupted) { $null = Save-TestHistory $v.History }

    if ($v.Reports) {
        $v.Log.WriteLine('')
        $v.Log.WriteLine('===== Storage =====')
        try { foreach ($line in Complete-PtBrStorage $v $v.Reports) { $v.Log.WriteLine((Protect-ValidationText $line)) } } catch { $v.Log.WriteLine("not measured: $(Protect-ValidationText $_.Exception.Message)") }
    }
    $v.Log.WriteLine('')
    $v.Log.WriteLine('===== Summary =====')
    foreach ($line in Get-ValidationReport $state $stop) { $v.Log.WriteLine($line) }
    $v.Log.WriteLine("Exit code: $exit")
    foreach ($writer in @($v.Writers.Values) + $v.Log) { $writer.Dispose() }
    Write-ValidationFiles $state $stop $exit
    $reports = ''
    if ($v.Reports) { try { $reports = Complete-PtBrArchive $v $v.Reports } catch { $reports = "not made: $(Protect-ValidationText $_.Exception.Message)" } }
    try { [IO.File]::Copy($v.Path, (Join-Path $v.Latest 'validation.log'), $true) } catch { $null = $_ }

    Clear-ValidationProgress
    $v.Closed = $true
    if ($v.Verbose) { [Console]::WriteLine('') }
    foreach ($line in Get-ValidationFinalLines $state $stop (Get-ValidationWidth)) { [Console]::WriteLine($line) }
    if ($v.Matrix) { [Console]::WriteLine($v.Matrix.Text); [Console]::WriteLine($v.Matrix.Whole) }
    [Console]::WriteLine('')
    if ($v.Matrix) { [Console]::WriteLine("Matrix: $($v.Matrix.Path)") }
    if ($reports) { [Console]::WriteLine("Reports: $reports") }
    if ([IO.File]::Exists($v.Path)) { [Console]::WriteLine("Log: $($v.Path)") } else { [Console]::WriteLine('error: validation.log of this run no longer exists') }
    [Console]::Out.Flush()
    try { if ($v.Encoding) { [Console]::OutputEncoding = $v.Encoding } } catch { $null = $_ }
    return $exit
}

# What the PowerShell of the Microsoft Store starts leaves the run's job, and with it the limits.
function Get-ValidationShell([string]$Path = (Get-Process -Id $PID).Path) {
    if ([IO.Path]::GetFileNameWithoutExtension($Path) -in 'powershell', 'pwsh' -and $Path -notlike '*\WindowsApps\*') { return $Path }
    return Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
}

# Runs a script of this repository as the captured half of one run and returns its exit code.
function Invoke-CompactScript([string]$Script, [string[]]$Arguments, [string]$Scope, [bool]$ShowVerbose = $false, [string]$Root = '', [double]$Seconds = 0) {
    if (-not $Seconds) { $Seconds = $script:Limits.RunSeconds + $script:Limits.RunGrace + 900 } # the captured script ends by itself long before
    $folder = if ($Root) { $Root } else { Join-Path $script:ValidationRepo 'build\logs\validation' }
    try { $lock = Enter-ValidationLock $folder } catch { [Console]::WriteLine("error: validation.log could not be created: $($_.Exception.Message)"); return 1 }
    if (-not $lock.File) {
        [Console]::WriteLine('error: another run of these tests is going on in this checkout; its results count for this one when it is over.')
        [Console]::WriteLine("Log: $($lock.Log)")
        return 1
    }
    try { return Invoke-LockedScript $Script $Arguments $Scope $ShowVerbose $Root $Seconds $lock.File } finally { $lock.File.Dispose() }
}

# Two runs at once would share the build, the limits and the results.
function Enter-ValidationLock([string]$Root) {
    [void][IO.Directory]::CreateDirectory($Root)
    $path = Join-Path $Root 'running.txt'
    try { return @{ File = [IO.File]::Open($path, [IO.FileMode]::Create, [IO.FileAccess]::Write, [IO.FileShare]::Read); Log = '' } } catch { $null = $_ }
    $log = ''
    try { $reader = New-Object IO.StreamReader([IO.File]::Open($path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)); try { $log = $reader.ReadToEnd().Trim() } finally { $reader.Dispose() } } catch { $null = $_ }
    return @{ File = $null; Log = Join-Path $Root "$(if ($log -match '^run_\d+$') { $log } else { 'latest' })\validation.log" }
}

function Invoke-LockedScript([string]$Script, [string[]]$Arguments, [string]$Scope, [bool]$ShowVerbose, [string]$Root, [double]$Seconds, [IO.Stream]$Lock) {
    $command = (@(Split-Path $Script -Leaf) + $Arguments + @(if ($ShowVerbose) { '-Verbose' })) -join ' '
    try { Start-Validation $Scope $command $ShowVerbose $Root }
    catch {
        if ($script:Validation) { return Complete-Validation 1 -Problem "the run could not start: $($_.Exception.Message)" }
        [Console]::WriteLine("error: validation.log could not be created: $($_.Exception.Message)")
        return 1
    }
    $v = $script:Validation
    $bytes = [Text.Encoding]::UTF8.GetBytes((Split-Path $v.Directory -Leaf))
    $Lock.Write($bytes, 0, $bytes.Length)
    $Lock.Flush()
    $names = 'TSR_RUN_OWNER', 'TSR_RUN_FOLDER', 'WSLENV'
    $before = @{}
    foreach ($name in $names) { $before[$name] = [Environment]::GetEnvironmentVariable($name) }
    $v.Owner = [guid]::NewGuid().ToString('N')
    $ended = $false
    $code = 1
    $problem = ''
    try {
        $env:TSR_RUN_OWNER = $v.Owner
        $env:TSR_RUN_FOLDER = $v.Directory
        if (@("$env:WSLENV".Split(':')) -notcontains 'TSR_RUN_OWNER/u') { $env:WSLENV = (@($env:WSLENV, 'TSR_RUN_OWNER/u') | Where-Object { $_ }) -join ':' }
        try {
            Import-TestNative
            $held = $false
            $v.Job = New-RunJob ([ref]$held)
            Set-ValidationInfo 'Limits' (Get-LimitText $held)
            $line = ConvertTo-ArgumentString (@('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $Script) + $Arguments + '-Captured')
            $run = Invoke-Streamed (Get-ValidationShell) $line $Seconds { param($text) Add-ValidationLine $text } { Write-ValidationProgress } $script:ValidationRepo $v.Job
            $code = $run.Code
            if ($run.TimedOut) { $problem = "no result within $Seconds s; the run was stopped" }
        } catch { $problem = "the runner failed: $($_.Exception.Message)" }
        $ended = $true
    } finally {
        # Whatever is still there of it ends here, however the run ended.
        if ($v.Job) { $v.Job.Stop(); $v.Job.Dispose(); $v.Job = $null }
        $exit = Complete-Validation $code -Interrupted:(-not $ended) -Problem $problem
        foreach ($name in $names) { [Environment]::SetEnvironmentVariable($name, $before[$name]) }
    }
    return $exit
}
