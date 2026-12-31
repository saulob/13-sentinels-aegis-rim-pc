# tools\test.ps1 -Issue and the groups it runs on both platforms: the chosen tests, each once per platform, on Windows and in UbuntuBuild.
# Dot-sourced by tools\test.ps1, whose build and result functions it uses.

function Select-Issues([object[]]$Known, [string[]]$Numbers) {
    foreach ($number in $Numbers) {
        $issue = @($Known | Where-Object { "$($_.Number)" -eq $number })
        if (-not $issue.Count) { Stop-Tool "Issue '$number' has no tests here. Issues with tests: $(($Known | ForEach-Object { $_.Number }) -join ', ')." }
        $issue[0]
    }
}

# One entry for each test and platform, naming every chosen issue it belongs to. A test with a Block is a script about files
# both platforms share: it has one entry, in a row of its own, and runs once on this computer whatever the platforms.
function Get-IssuePlan([object[]]$Issues, [object[]]$Steps, [string[]]$Platforms) {
    $chosen = @(foreach ($target in $Issues | ForEach-Object { $_.Tests } | Select-Object -Unique) {
        $step = @($Steps | Where-Object { $_.Name -eq $target })
        if (-not $step.Count) { Stop-Tool "$target is named by an issue but is not a step of this script." }
        $step[0]
    })
    # A group with LinuxTests runs only those in UbuntuBuild.
    $linux = @($Issues | ForEach-Object { if ($_.PSObject.Properties['LinuxTests']) { $_.LinuxTests } })
    foreach ($row in @($Platforms) + 'Shared') {
        foreach ($step in $chosen | Where-Object { [bool]$_.Block -eq ($row -eq 'Shared') -and ($row -ne 'Linux' -or -not $linux.Count -or $linux -contains $_.Name) }) {
            [pscustomobject]@{
                Row = $row; Platform = $(if ($row -eq 'Shared') { 'Windows' } else { $row }); Target = $step.Name; Title = $step.Title; Block = $step.Block; State = ''
                Issues = @($Issues | Where-Object { $_.Tests -contains $step.Name } | ForEach-Object { $_.Number })
            }
        }
    }
}

function Show-IssuePlan([object[]]$Issues, [object[]]$Plan) {
    $numbered = @($Issues | Where-Object { $_.Number -is [int] }).Count -gt 0
    foreach ($issue in $Issues) { Write-Host "$(if ($numbered) { 'Issue ' })$($issue.Number): $($issue.Title)" -ForegroundColor Cyan }
    foreach ($row in @($Plan | ForEach-Object { $_.Row } | Select-Object -Unique)) {
        Write-Host $row -ForegroundColor Cyan
        foreach ($entry in $Plan | Where-Object { $_.Row -eq $row }) { Write-Host "  $($entry.Title) [$($entry.Target)]$(if ($numbered) { " (issue $($entry.Issues -join ', '))" })" }
    }
    Write-Host "$($Issues.Count) $(if ($numbered) { 'issue' } else { 'group' })(s), $($Plan.Count) test(s)"
}

function Complete-Entry($Entry, $Result, [double]$Seconds = 0) {
    $Entry.State = $Result.State
    Send-End $Entry.Platform $Entry.Target $Result $Seconds
}

function Skip-Platform([object[]]$Entries, [string]$Reason) {
    Show-Line "$($Entries[0].Platform) is unavailable: $Reason"
    Send-End $Entries[0].Platform 'build' (Result 'BLOCKED' $Reason) 0
    foreach ($entry in $Entries) { Complete-Entry $entry (Result 'BLOCKED' $Reason) }
}

function Invoke-SharedTests([object[]]$Entries) {
    foreach ($entry in $Entries) {
        Send-Begin $entry.Platform $entry.Target
        $clock = [Diagnostics.Stopwatch]::StartNew()
        try { $result = & $entry.Block } catch { $result = Result 'FAIL' "the step failed: $($_.Exception.Message)" }
        Complete-Entry $entry $result $clock.Elapsed.TotalSeconds
    }
}

function Invoke-WindowsIssueTests([object[]]$Entries) {
    $clock = [Diagnostics.Stopwatch]::StartNew()
    Send-Begin 'Windows' 'build'
    $toolchain = Get-ToolchainStatus 'clang64'
    if (-not $toolchain.Ready) { return Skip-Platform $Entries "the toolchain is incomplete ($($toolchain.Missing -join ', ')); see tools\setup.ps1" }
    if (-not (Test-Path -LiteralPath (Join-Path $buildDir 'build.ninja'))) { return Skip-Platform $Entries 'run tools\build.ps1 once first: the tests reuse its build folder' }
    $env:PATH = "$($toolchain.Bin);$env:PATH"
    Send-Stage 'Windows' 'Checking dependencies'
    Sync-GpuDependencies | ForEach-Object { Show-Line "$_" }
    $built = Build-TestTargets @($Entries | ForEach-Object { $_.Target })
    Send-End 'Windows' 'build' (Get-BuildResult $built) $clock.Elapsed.TotalSeconds
    foreach ($entry in $Entries) {
        Send-Begin 'Windows' $entry.Target
        $clock.Restart()
        Complete-Entry $entry (Invoke-TestExe $entry.Target $built) $clock.Elapsed.TotalSeconds
    }
}

function Get-WslProgram {
    $command = Get-Command wsl.exe -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($command -and $command.CommandType -eq 'Alias') { $command = $command.ResolvedCommand }
    if ($command) { $command.Source }
}

# Why UbuntuBuild cannot run the tests, or nothing.
function Get-LinuxProblem([string]$Wsl) {
    if (-not $Wsl) { return 'wsl.exe was not found' }
    $probe = Invoke-Native { & $Wsl -d UbuntuBuild --exec /bin/sh -c '. /etc/os-release; echo "$(uname -sm) $VERSION_ID"' }
    $text = ($probe.Lines -join ' ').Trim()
    Send-Info 'UbuntuBuild' $text
    if ($text -notmatch 'Linux x86_64 20\.04') { return "WSL distribution UbuntuBuild is not a usable Ubuntu 20.04 ($text); ub-doctor checks it" }
}

function ConvertTo-LinuxPath([string]$Wsl, [string]$Path) { ((Invoke-Native { & $Wsl -d UbuntuBuild --exec /usr/bin/wslpath -a -u $Path }).Lines -join '').Trim() }

# "SIZE TIME PATH" of each file that tools/_linux_env.sh mirrors, which says what stays out. Windows lists its own drive in
# less than a second and UbuntuBuild in up to half a minute.
function Get-MirroredFiles([string]$Repo) {
    $rules = @([regex]::Matches(([IO.File]::ReadAllText((Join-Path $Repo 'tools\_linux_env.sh'))), "--exclude '([^']+)'") | ForEach-Object { $_.Groups[1].Value })
    $start = $Repo.TrimEnd('\').Length + 1
    $waiting = New-Object System.Collections.Generic.Stack[IO.DirectoryInfo]
    $waiting.Push((New-Object IO.DirectoryInfo $Repo))
    while ($waiting.Count) {
        foreach ($item in $waiting.Pop().EnumerateFileSystemInfos()) {
            $path = $item.FullName.Substring($start).Replace('\', '/')
            if ($rules -ccontains "/$path" -or $rules -ccontains $item.Name) { continue }
            if ($item -is [IO.DirectoryInfo]) { $waiting.Push($item) } else { "$($item.Length) $($item.LastWriteTimeUtc.Ticks) $path" }
        }
    }
}
function Write-MirroredFiles([string]$Repo) {
    try {
        $file = Join-Path $Repo 'cache\linux-sources.txt'
        [void][IO.Directory]::CreateDirectory((Split-Path $file -Parent))
        [IO.File]::WriteAllText($file, (@(Get-MirroredFiles $Repo) -join "`n") + "`n", (New-Object Text.UTF8Encoding($false)))
        return $file
    } catch { Show-Line "UbuntuBuild lists the sources itself: $($_.Exception.Message)" }
}

# The real files some tests need and the two folders they write to, as arguments of env.
function Get-LinuxTestPaths([string]$Wsl) {
    $sources = Write-MirroredFiles $root
    "`"TSR_SOURCE_LIST=$(if ($sources) { ConvertTo-LinuxPath $Wsl $sources })`""
    foreach ($name in 'TSR_TEST_IMAGES', 'TSR_TEST_MOD_PACKAGE', 'TSR_TEST_GAMES', 'TSR_TEST_PACKAGES', 'TSR_TEST_SAVEDATA', 'TSR_TEST_LOCALIZATION', 'TSR_TITLE_PROOF') {
        $path = [Environment]::GetEnvironmentVariable($name)
        "`"$name=$(if ($path) { ConvertTo-LinuxPath $Wsl $path })`""
    }
    "`"TSR_TEST_ONLY=$env:TSR_TEST_ONLY`""
}

function ConvertFrom-LinuxResult([string]$State, [string]$Why, [string[]]$Lines) {
    $notes = @(Get-TestNotes $Lines)
    $checks = Get-CheckCount $Lines
    if ($State -eq 'PASS') { return Get-PassResult $notes $checks }
    $code = if ($Why -match '^exit code (\d+)$') { [int]$Matches[1] } else { '' }
    $kind = if ($Why -match '^timed out') { 'TIMEOUT' } elseif ($code -ne '' -and $code -gt 128) { 'CRASH' } else { 'FAIL' }
    return Result $kind (Get-FailureReason $Lines $Why) $notes $checks $code
}

function Invoke-LinuxIssueTests([object[]]$Entries, [int]$Seconds) {
    Send-Begin 'Linux' 'build'
    Send-Stage 'Linux' 'Starting UbuntuBuild'
    $wsl = Get-WslProgram
    $problem = Get-LinuxProblem $wsl
    if ($problem) { return Skip-Platform $Entries $problem }
    $checkout = ConvertTo-LinuxPath $wsl $root
    $arguments = "-d UbuntuBuild --exec /usr/bin/env $((Get-LinuxTestPaths $wsl) -join ' ') /bin/bash `"$checkout/tools/test-linux.sh`" --test-timeout $Seconds $(($Entries | ForEach-Object { $_.Target }) -join ' ')"
    # The first run also prepares the dependencies in UbuntuBuild.
    $limit = 3600 + $Seconds * $Entries.Count
    $state = @{ Test = ''; Lines = @{}; Building = $true; Broken = $false; Clock = [Diagnostics.Stopwatch]::StartNew() }
    $endBuild = {
        param($result)
        if (-not $state.Building) { return }
        $state.Building = $false
        Send-End 'Linux' 'build' $result $state.Clock.Elapsed.TotalSeconds
    }
    $run = Invoke-Program $wsl $arguments $limit {
        param($line)
        if ($line -match '^TEST-RESULT (\S+) (PASS|FAIL) (\d+) ?(.*)$') {
            $name, $result, $took, $why = $Matches[1], $Matches[2], $Matches[3], $Matches[4]
            $entry = @($Entries | Where-Object { $_.Target -eq $name -and -not $_.State }) | Select-Object -First 1
            $output = @(if ($state.Lines.ContainsKey($name)) { $state.Lines[$name] })
            if ($entry) { Complete-Entry $entry (ConvertFrom-LinuxResult $result $why $output) ([double]$took) }
            $state.Test = ''
            return $true
        }
        if ($line -match '^==> Test (\S+)$') {
            $state.Test = $Matches[1]
            $state.Lines[$state.Test] = New-Object System.Collections.Generic.List[string]
            & $endBuild $(if ($state.Broken) { Result 'FAIL' 'a test did not build' } else { Result 'PASS' })
            Send-Begin 'Linux' $state.Test
            return $true
        }
        if ($state.Test) { $state.Lines[$state.Test].Add($line) }
        elseif ($line -match '^(FAILED: |ninja: (error|build stopped))') { $state.Broken = $true }
        return $false
    }
    if ($run.TimedOut) { Stop-LinuxOwned $env:TSR_RUN_OWNER }
    $lost = @($Entries | Where-Object { -not $_.State })
    if (-not $lost.Count) { return }
    $reason = if ($run.TimedOut) { "UbuntuBuild took longer than $limit s" } else { "UbuntuBuild ended without a result (exit $($run.Code)): $($run.Lines | Where-Object { $_.Trim() } | Select-Object -Last 1)" }
    & $endBuild (Result 'FAIL' $reason @() $null $run.Code)
    foreach ($entry in $lost) { Complete-Entry $entry (Result $(if ($run.TimedOut) { 'TIMEOUT' } else { 'FAIL' }) $reason @() $null $run.Code) }
}

# 0: everything passed on every requested platform. 1: a test failed. 3: a platform, a test or a part of one could not run.
function Get-IssueExitCode([object[]]$Plan) {
    if (@($Plan | Where-Object { $_.State -notin 'PASS', 'PARTIAL', 'SKIPPED', 'BLOCKED' }).Count) { return 1 }
    if (@($Plan | Where-Object { $_.State -ne 'PASS' }).Count) { return 3 }
    return 0
}

# A group with Parallel runs that many Windows programs at once, the ones it names in First before the others, and
# with LinuxParallel that many in UbuntuBuild.
function Invoke-IssueTests([object[]]$Plan, [int]$Seconds, $Group = $null) {
    if (-not $env:TSR_TEST_IMAGES) {
        . (Join-Path $PSScriptRoot 'release-inputs.ps1')
        $cache = Join-Path $root 'cache\test-images'
        if (-not @(Get-MissingTestImages $cache).Count) { $env:TSR_TEST_IMAGES = $cache }
    }
    $prepared = Join-Path $root 'game\prepared'
    if (-not $env:TSR_TEST_GAMES -and (Test-Path -LiteralPath $prepared)) { $env:TSR_TEST_GAMES = $prepared }
    # One cache for both platforms: UbuntuBuild would keep a second one in its mirror.
    if (-not $env:TSR_TEST_LOCALIZATION) { $env:TSR_TEST_LOCALIZATION = Join-Path $root 'cache\localization' }
    # Neither platform is given the player's save itself: both read a copy made for this run and removed with it.
    $named = $env:TSR_TEST_SAVEDATA
    $snapshot = $null
    $code = 1
    $proof = $env:TSR_TITLE_PROOF
    $only = $env:TSR_TEST_ONLY
    try {
        $env:TSR_TEST_ONLY = if ($Group -and $Group.PSObject.Properties['Only']) { $Group.Only }
        $env:TSR_TITLE_PROOF = $null
        $proofs = @{ 'ultrawide-title-proof' = 'build\ultrawide-title'; 'ptbr-title-alignment-proof' = 'build\ptbr-title-alignment' }
        foreach ($entry in @($Plan | Where-Object { $_.Target -and $proofs.ContainsKey($_.Target) } | Select-Object -First 1)) {
            $env:TSR_TITLE_PROOF = Join-Path $root $proofs[$entry.Target]
            New-TitleProofFolder $env:TSR_TITLE_PROOF
        }
        if (@($Plan | Where-Object { $_.Target -eq 'tsr-savedata-tests' }).Count) {
            . (Join-Path $PSScriptRoot '_save_snapshot.ps1')
            $source = if ($named) { $named } else { Join-Path $root 'user\savedata\1\CUSA19610' }
            $copies = Join-Path $root 'build\test-save-copy'
            $abandoned = Remove-AbandonedSnapshots $copies
            if ($abandoned) { Write-Host "Save copy: removed $abandoned left by a run that was ended" }
            $snapshot = New-SaveSnapshot $source $copies
            if ($snapshot.Status -eq 'copied') { $env:TSR_TEST_SAVEDATA = $snapshot.Folder }
            elseif ($named -or $snapshot.Status -ne 'absent') {
                # A save that is there and cannot be copied fails the save test rather than being skipped.
                Write-Host "Save copy: $($snapshot.Status): $source"
                $env:TSR_TEST_SAVEDATA = Join-Path $root "build\test-save-copy\$($snapshot.Status)"
            }
        }
        $code = Invoke-PlannedTests $Plan $Seconds $Group
    } finally {
        $env:TSR_TITLE_PROOF = $proof
        $env:TSR_TEST_ONLY = $only
        $env:TSR_TEST_SAVEDATA = $named
        if ($snapshot -and -not (Complete-SaveSnapshot $snapshot)) {
            Write-Host "Save copy: the original changed while the tests ran: $($snapshot.Source)"
            $code = 1
        }
    }
    return $code
}

function Invoke-PlannedTests([object[]]$Plan, [int]$Seconds, $Group) {
    $rows = @($Plan | ForEach-Object { $_.Row } | Select-Object -Unique)
    foreach ($row in $rows) {
        if ($row -ne 'Shared') { Send-Unit $row $row 'build' 'build' }
        foreach ($entry in $Plan | Where-Object { $_.Row -eq $row }) { Send-Unit $row $entry.Platform 'test' $entry.Target }
    }
    Send-Info 'Platforms' (@($rows | Where-Object { $_ -ne 'Shared' }) -join ', ')
    if ($Group -and $Group.PSObject.Properties['Parallel']) {
        . (Join-Path $PSScriptRoot '_parallel_tests.ps1')
        Invoke-ParallelTests $Plan $Seconds $Group.Parallel $(if ($Group.PSObject.Properties['First']) { $Group.First } else { @() }) $(if ($Group.PSObject.Properties['LinuxParallel']) { $Group.LinuxParallel } else { 1 })
        return Get-IssueExitCode $Plan
    }
    foreach ($row in $rows) {
        $entries = @($Plan | Where-Object { $_.Row -eq $row })
        switch ($row) {
            'Windows' { Invoke-WindowsIssueTests $entries }
            'Linux' { Invoke-LinuxIssueTests $entries $Seconds }
            'Shared' { Invoke-SharedTests $entries }
        }
    }
    return Get-IssueExitCode $Plan
}
