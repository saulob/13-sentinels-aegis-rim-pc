# tools\test.ps1 -Issue and -Group BugReportAdmin: the chosen tests, each once per platform, on Windows and in UbuntuBuild.
# Dot-sourced by tools\test.ps1, whose build and result functions it uses.

function Select-Issues([object[]]$Known, [string[]]$Numbers) {
    foreach ($number in $Numbers) {
        $issue = @($Known | Where-Object { "$($_.Number)" -eq $number })
        if (-not $issue.Count) { Stop-Tool "Issue '$number' has no tests here. Issues with tests: $(($Known | ForEach-Object { $_.Number }) -join ', ')." }
        $issue[0]
    }
}

# One entry for each test and platform, naming every chosen issue it belongs to. A test with a Block is a script of the
# Windows half, not a program.
function Get-IssuePlan([object[]]$Issues, [object[]]$Steps, [string[]]$Platforms) {
    $targets = @($Issues | ForEach-Object { $_.Tests } | Select-Object -Unique)
    foreach ($platform in $Platforms) {
        foreach ($target in $targets) {
            $step = @($Steps | Where-Object { $_.Name -eq $target })
            if (-not $step.Count) { Stop-Tool "$target is named by an issue but is not a step of this script." }
            [pscustomobject]@{
                Platform = $platform; Target = $target; Title = $step[0].Title; Block = $step[0].Block; State = ''
                Issues = @($Issues | Where-Object { $_.Tests -contains $target } | ForEach-Object { $_.Number })
            }
        }
    }
}

function Show-IssuePlan([object[]]$Issues, [object[]]$Plan) {
    $numbered = @($Issues | Where-Object { $_.Number -is [int] }).Count -gt 0
    foreach ($issue in $Issues) { Write-Host "$(if ($numbered) { 'Issue ' })$($issue.Number): $($issue.Title)" -ForegroundColor Cyan }
    foreach ($platform in @($Plan | ForEach-Object { $_.Platform } | Select-Object -Unique)) {
        Write-Host $platform -ForegroundColor Cyan
        foreach ($entry in $Plan | Where-Object { $_.Platform -eq $platform }) { Write-Host "  $($entry.Title) [$($entry.Target)]$(if ($numbered) { " (issue $($entry.Issues -join ', '))" })" }
    }
    Write-Host "$($Issues.Count) $(if ($numbered) { 'issue' } else { 'group' })(s), $($Plan.Count) test(s)"
}

function Complete-Entry($Entry, $Result, [double]$Seconds = 0) {
    $Entry.State = $Result.State
    Send-End $Entry.Platform $Entry.Target $Result $Seconds
}

function Skip-Platform([object[]]$Entries, [string]$Reason) {
    Show-Line "$($Entries[0].Platform) is unavailable: $Reason"
    Send-End $Entries[0].Platform 'build' (Result 'SKIPPED' $Reason) 0
    foreach ($entry in $Entries) { Complete-Entry $entry (Result 'SKIPPED' $Reason) }
}

function Invoke-WindowsIssueTests([object[]]$Entries) {
    $clock = [Diagnostics.Stopwatch]::StartNew()
    foreach ($entry in $Entries | Where-Object { $_.Block }) {
        Send-Begin 'Windows' $entry.Target
        $clock.Restart()
        try { $result = & $entry.Block } catch { $result = Result 'FAIL' "the step failed: $($_.Exception.Message)" }
        Complete-Entry $entry $result $clock.Elapsed.TotalSeconds
    }
    $Entries = @($Entries | Where-Object { -not $_.Block })
    Send-Begin 'Windows' 'build'
    $clock.Restart()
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

# The real files some tests need, as arguments of env.
function Get-LinuxTestPaths([string]$Wsl) {
    foreach ($name in 'TSR_TEST_IMAGES', 'TSR_TEST_MOD_PACKAGE', 'TSR_TEST_GAMES') {
        $path = [Environment]::GetEnvironmentVariable($name)
        "`"$name=$(if ($path) { ConvertTo-LinuxPath $Wsl $path })`""
    }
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
    foreach ($entry in $Entries | Where-Object { $_.Block }) { Complete-Entry $entry (Result 'SKIPPED' 'runs on Windows only; what it checks does not differ between platforms') }
    $Entries = @($Entries | Where-Object { -not $_.Block })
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

# 0: everything passed on every requested platform. 1: a test failed. 3: a platform or a test could not run; a Block never
# runs on Linux, which is no such failure.
function Get-IssueExitCode([object[]]$Plan) {
    if (@($Plan | Where-Object { $_.State -notin 'PASS', 'SKIPPED' }).Count) { return 1 }
    if (@($Plan | Where-Object { $_.State -eq 'SKIPPED' -and -not ($_.Block -and $_.Platform -eq 'Linux') }).Count) { return 3 }
    return 0
}

function Invoke-IssueTests([object[]]$Plan, [int]$Seconds) {
    if (-not $env:TSR_TEST_IMAGES) {
        . (Join-Path $PSScriptRoot 'release-inputs.ps1')
        $cache = Join-Path $root 'cache\test-images'
        if (-not @(Get-MissingTestImages $cache).Count) { $env:TSR_TEST_IMAGES = $cache }
    }
    $prepared = Join-Path $root 'game\prepared'
    if (-not $env:TSR_TEST_GAMES -and (Test-Path -LiteralPath $prepared)) { $env:TSR_TEST_GAMES = $prepared }
    $platforms = @($Plan | ForEach-Object { $_.Platform } | Select-Object -Unique)
    foreach ($platform in $platforms) {
        Send-Unit $platform $platform 'build' 'build'
        foreach ($entry in $Plan | Where-Object { $_.Platform -eq $platform }) { Send-Unit $platform $platform 'test' $entry.Target }
    }
    Send-Info 'Platforms' ($platforms -join ', ')
    foreach ($platform in $platforms) {
        $entries = @($Plan | Where-Object { $_.Platform -eq $platform })
        if ($platform -eq 'Windows') { Invoke-WindowsIssueTests $entries } else { Invoke-LinuxIssueTests $entries $Seconds }
    }
    return Get-IssueExitCode $Plan
}
