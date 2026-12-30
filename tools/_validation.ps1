# One run of tools\test.ps1: a numbered folder under build\logs\validation, the captured script writing to its log as it
# runs, one progress area on the terminal, and summary.txt and summary.json. The last line on the terminal is always the
# path of validation.log. Works in Windows PowerShell 5.1 and PowerShell 7.

. (Join-Path $PSScriptRoot '_test_history.ps1')
. (Join-Path $PSScriptRoot '_progress.ps1')
. (Join-Path $PSScriptRoot '_test_runner.ps1')

$script:Validation = $null
$script:ValidationReports = $false # test.ps1 sets it for the groups of tools\_ptbr_reports.ps1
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
        Lanes = 0; History = (New-TestHistory $HistoryPath); Filters = (New-Object System.Collections.Generic.List[object]); Reports = $null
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

function Complete-ValidationUnit($Unit, [string]$State, [double]$Seconds, [string]$Reason = '') {
    $v = $script:Validation
    $Unit.State = $State
    $Unit.Seconds = $Seconds
    $Unit.Reason = Protect-ValidationText $Reason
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
        '@@tsr-unit' { $v.Units.Add((New-ProgressUnit $parts[1] $parts[2] $parts[3] $parts[4] (Get-DurationEstimate $v.History (Get-TimingKey $parts[2] $parts[4])))) }
        '@@tsr-info' { Set-ValidationInfo $parts[1] ($parts[2..($parts.Count - 1)] -join '|') }
        '@@tsr-stage' { Set-ValidationStage $parts[1] (Protect-ValidationText $parts[2]) }
        '@@tsr-lanes' { $v.Lanes = [int]$parts[1] }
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
            Write-ValidationFiles 'RUNNING'
        }
    }
}

function Add-ValidationLine([string]$Line) {
    $v = $script:Validation
    $Line = ($Line -replace "$([char]27)(\[[0-9;?]*[ -/]*[@-~]|\][^$([char]7)]*$([char]7))", '').TrimEnd("`r")
    if ($Line.StartsWith('@@tsr-')) { Read-ValidationMarker $Line; return }
    $Line = Protect-ValidationText $Line
    Write-ValidationText $Line
    if ($Line.Trim()) { $v.LastLine = $Line.Trim() }
    if ($Line -match '\bwarning:' -and $v.Warnings.Count -lt 500) { $v.Warnings[$Line.Trim()] = 1 + [int]$v.Warnings[$Line.Trim()] }
    Add-ValidationFailure $v.Current $Line
    Update-ValidationActivity $Line
}

# An interactive terminal redraws one area in place; other outputs get one line every half a minute.
function Write-ValidationProgress([switch]$Force) {
    $v = $script:Validation
    if ($v -and $v.Reports) { try { Update-PtBrReports $v.Reports (Get-ValidationNow) } catch { $null = $_ } }
    if (-not $v -or $v.Verbose -or $v.Closed) { return }
    $now = Get-ValidationNow
    $v.Percent = [Math]::Max($v.Percent, (Get-ProgressPercent $v.Units.ToArray() $false))
    if ($v.Interactive) {
        if (-not $Force -and $now - $v.LastDraw -lt 0.5) { return }
        $escape = [char]27
        $text = if ($v.Drawn) { "$escape[$($v.Drawn)A`r" } else { '' }
        $lines = Get-ProgressLines $v.Units.ToArray() $now $v.Percent $v.Platform $v.Stage $v.StageStart $v.Tick (Get-ValidationWidth) $v.Lanes
        foreach ($line in $lines) { $text += "$escape[2K$line`n" }
        [Console]::Out.Write($text)
        $v.Drawn = $lines.Count
        $v.Tick++
    } else {
        if ($Force -or $now - $v.LastDraw -lt 30) { return }
        $lines = Get-ProgressLines $v.Units.ToArray() $now $v.Percent $v.Platform $v.Stage $v.StageStart 0 500 $v.Lanes
        [Console]::WriteLine("[$($v.Percent)%] $($lines[1] -replace ' \S$', '') | $($lines[2]) | $($lines[3])")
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
    $line = "$State $(@($tests | Where-Object { $_.State -eq 'PASS' }).Count)/$($tests.Count) | $failures failure$(if ($failures -ne 1) { 's' })"
    foreach ($state in 'PARTIAL', 'SKIPPED', 'BLOCKED') {
        $count = @($tests | Where-Object { $_.State -eq $state }).Count
        if ($count) { $line += " | $count $($state.ToLowerInvariant())" }
    }
    if ($missing) { $line += " | $missing not run" }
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
    $wide = [Math]::Max($Width, 240)
    $problems = @(Get-ValidationProblems $wide)
    if ($Stop) { $problems += Limit-Text "$(if ($State -eq 'INTERRUPTED') { 'INTERRUPTED' } else { 'ERROR' })  $Stop" $wide }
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
        $line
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
    $utf8 = New-Object Text.UTF8Encoding($false)
    $json = [ordered]@{
        result = $State; exit_code = $ExitCode; stopped = $Stop; info = $v.Info; seconds = [Math]::Round((Get-ValidationNow), 1)
        log = "build/logs/validation/$(Split-Path $v.Directory -Leaf)/validation.log"
        tests = @($v.Units | ForEach-Object {
            [ordered]@{ platform = $_.Platform; group = $_.Row; kind = $_.Kind; name = $_.Name; state = $_.State; seconds = $_.Seconds; checks = $_.Checks
                        exit_code = $_.Code; reason = $_.Reason; notes = $_.Notes.ToArray(); inner_crashes = @(Get-InnerCrashes $_); failures = @(Get-FailureLines $_ 100 $true) } })
    }
    $texts = @{ 'summary.txt' = ((@(Get-ValidationReport $State $Stop) -join "`n") + "`n"); 'summary.json' = (ConvertTo-Json $json -Depth 6) }
    foreach ($name in $texts.Keys) {
        foreach ($folder in $v.Directory, $v.Latest) { try { [IO.File]::WriteAllText((Join-Path $folder $name), $texts[$name], $utf8) } catch { $null = $_ } }
    }
}

# Ends the run, also from a finally block after Ctrl+C, and prints the last line. $Code is the captured script's exit code.
function Complete-Validation([long]$Code, [switch]$Interrupted, [string]$Problem = '') {
    $v = $script:Validation
    if (-not $v.Closed -and -not $Interrupted -and -not $Problem) { Set-ValidationStage '' 'Collecting the results'; Write-ValidationProgress -Force }
    if ($Interrupted -and $v.LinuxUsed) { Stop-LinuxOwned $v.Owner }
    $now = Get-ValidationNow
    foreach ($unit in $v.Units) {
        if ($unit.State -eq 'RUNNING') { Complete-ValidationUnit $unit 'INTERRUPTED' ($now - $unit.Start) 'the run ended before its result' }
        elseif ($unit.State -eq 'WAITING') { $unit.State = 'NOT RUN' }
    }
    $tests = @(Get-ValidationTests)
    $state = Get-StateOf $tests
    $missing = @($tests | Where-Object { $_.State -in 'NOT RUN', 'INTERRUPTED' }).Count
    $stop = $Problem
    if ($Interrupted) { $state = 'INTERRUPTED'; $stop = 'the run was stopped before it ended' }
    elseif ($missing -or -not $tests.Count -or $Problem) { $state = 'FAIL'; if (-not $stop) { $stop = Get-ValidationStop } }
    elseif ($Code -ne 0 -and $state -eq 'PASS') { $state = 'FAIL'; $stop = "the runner ended with exit code $Code" }
    $stop = Protect-ValidationText $stop
    $exit = if ($Interrupted -or $state -eq 'FAIL') { 1 } elseif ($Code -gt 0 -and $Code -le 255) { [int]$Code } elseif ($Code) { 1 } else { 0 }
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
    [Console]::WriteLine('')
    if ($reports) { [Console]::WriteLine("Reports: $reports") }
    if ([IO.File]::Exists($v.Path)) { [Console]::WriteLine("Log: $($v.Path)") } else { [Console]::WriteLine('error: validation.log of this run no longer exists') }
    [Console]::Out.Flush()
    try { if ($v.Encoding) { [Console]::OutputEncoding = $v.Encoding } } catch { $null = $_ }
    return $exit
}

function Get-ValidationShell {
    $path = (Get-Process -Id $PID).Path
    if ([IO.Path]::GetFileNameWithoutExtension($path) -in 'powershell', 'pwsh') { return $path }
    return Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
}

# Runs a script of this repository as the captured half of one run and returns its exit code.
function Invoke-CompactScript([string]$Script, [string[]]$Arguments, [string]$Scope, [bool]$ShowVerbose = $false, [string]$Root = '', [double]$Seconds = 28800) {
    $command = (@(Split-Path $Script -Leaf) + $Arguments + @(if ($ShowVerbose) { '-Verbose' })) -join ' '
    try { Start-Validation $Scope $command $ShowVerbose $Root }
    catch {
        if ($script:Validation) { return Complete-Validation 1 -Problem "the run could not start: $($_.Exception.Message)" }
        [Console]::WriteLine("error: validation.log could not be created: $($_.Exception.Message)")
        return 1
    }
    $v = $script:Validation
    $names = 'TSR_RUN_OWNER', 'WSLENV'
    $before = @{}
    foreach ($name in $names) { $before[$name] = [Environment]::GetEnvironmentVariable($name) }
    $v.Owner = [guid]::NewGuid().ToString('N')
    $ended = $false
    $code = 1
    $problem = ''
    try {
        $env:TSR_RUN_OWNER = $v.Owner
        if (@("$env:WSLENV".Split(':')) -notcontains 'TSR_RUN_OWNER/u') { $env:WSLENV = (@($env:WSLENV, 'TSR_RUN_OWNER/u') | Where-Object { $_ }) -join ':' }
        try {
            $line = ConvertTo-ArgumentString (@('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $Script) + $Arguments + '-Captured')
            $run = Invoke-Streamed (Get-ValidationShell) $line $Seconds { param($text) Add-ValidationLine $text } { Write-ValidationProgress } $script:ValidationRepo
            $code = $run.Code
            if ($run.TimedOut) { $problem = "no result within $Seconds s; the run was stopped" }
        } catch { $problem = "the runner failed: $($_.Exception.Message)" }
        $ended = $true
    } finally {
        $exit = Complete-Validation $code -Interrupted:(-not $ended) -Problem $problem
        foreach ($name in $names) { [Environment]::SetEnvironmentVariable($name, $before[$name]) }
    }
    return $exit
}
