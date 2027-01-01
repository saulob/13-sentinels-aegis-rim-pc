# The tests tools\test.ps1 was asked for, each once per platform, on Windows and in UbuntuBuild: which they are, what earlier
# runs proved of them, and the rest run. Dot-sourced by tools\test.ps1, whose result functions it uses.
. (Join-Path $PSScriptRoot '_recovery.ps1')
. (Join-Path $PSScriptRoot '_scheduler.ps1')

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
    # What only Windows has, and of a group with LinuxTests what it does not name, never runs in UbuntuBuild.
    $linux = @($Issues | ForEach-Object { if ($_.PSObject.Properties['LinuxTests']) { $_.LinuxTests } else { $_.Tests } } | Where-Object { $script:OnWindowsOnly -notcontains $_ })
    foreach ($row in @($Platforms) + 'Shared') {
        foreach ($step in $chosen | Where-Object { [bool]$_.Block -eq ($row -eq 'Shared') -and ($row -ne 'Linux' -or $linux -contains $_.Name) }) {
            [pscustomobject]@{
                Row = $row; Platform = $(if ($row -eq 'Shared') { 'Windows' } else { $row }); Target = $step.Name; Title = $step.Title; Block = $step.Block; State = ''; Reason = ''; Why = ''; Kept = $null
                Issues = @($Issues | Where-Object { $_.Tests -contains $step.Name } | ForEach-Object { $_.Number })
            }
        }
    }
}

# A name, a part of one, or a pattern.
function Select-PlanNames([object[]]$Plan, [string[]]$Filter) {
    foreach ($entry in $Plan) {
        if (@($Filter | Where-Object { $entry.Target -eq $_ -or $entry.Target -like $(if ($_ -match '[*?]') { $_ } elseif (@($Plan | ForEach-Object { $_.Target }) -contains $_) { $_ } else { "*$_*" }) }).Count) { $entry }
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
    $Entry | Add-Member -NotePropertyName Reason -NotePropertyValue $Result.Reason -Force
    Send-End $Entry.Platform $Entry.Target $Result $Seconds
}

function Block-Entries([object[]]$Entries, [string]$Reason) { foreach ($entry in $Entries) { Complete-Entry $entry (Result 'BLOCKED' $Reason) } }

function Get-WslProgram {
    $command = Get-Command wsl.exe -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($command -and $command.CommandType -eq 'Alias') { $command = $command.ResolvedCommand }
    if ($command) { $command.Source }
}

# Why UbuntuBuild cannot run the tests, or nothing.
function Get-LinuxProblem([string]$Wsl) {
    if (-not $Wsl) { return 'wsl.exe was not found' }
    # No quotes in the script: Windows PowerShell 5.1 does not escape them, and the program gets it in pieces.
    $probe = Invoke-Native { & $Wsl -d UbuntuBuild --exec /bin/sh -c '. /etc/os-release; echo $(uname -sm) $VERSION_ID' }
    $text = ($probe.Lines -join ' ').Trim()
    Send-Info 'UbuntuBuild' $text
    if ($text -notmatch 'Linux x86_64 20\.04') { return "WSL distribution UbuntuBuild is not a usable Ubuntu 20.04 ($text); ub-doctor checks it" }
}

function ConvertTo-LinuxPath([string]$Wsl, [string]$Path) {
    # A last backslash can take the closing quote of a path with spaces along with it.
    if ($Path -match '\s') { $Path = $Path.TrimEnd('\') }
    ((Invoke-Native { & $Wsl -d UbuntuBuild --exec /usr/bin/wslpath -a -u $Path }).Lines -join '').Trim()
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
    foreach ($name in 'TSR_TEST_IMAGES', 'TSR_TEST_MOD_PACKAGE', 'TSR_TEST_GAMES', 'TSR_TEST_PACKAGES', 'TSR_TEST_SAVEDATA', 'TSR_TEST_LOCALIZATION', 'TSR_TITLE_PROOF', 'TSR_PTBR_TITLE_PROOF') {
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

# 0: everything passed on every requested platform. 1: a test failed. 3: a platform, a test or a part of one could not run.
function Get-IssueExitCode([object[]]$Plan) {
    if (@($Plan | Where-Object { $_.State -in 'FAIL', 'TIMEOUT', 'CRASH' }).Count) { return 1 }
    if (@($Plan | Where-Object { $_.State -ne 'PASS' }).Count) { return 3 }
    return 0
}

# Where a title test leaves its frames for the proof: nothing when neither runs. What an earlier run left there goes, but not
# the frames of a platform whose test is not repeated.
function Get-TitleProofFolder([object[]]$Pending, [string]$Step, [string]$Folder) {
    $writer = $script:Handover[$Step].Writer
    if (-not @($Pending | Where-Object { $_.Target -in $Step, $writer }).Count) { return }
    $path = Join-Path $root $Folder
    $kept = @('windows', 'linux' | Where-Object { $platform = $_; -not @($Pending | Where-Object { $_.Target -eq $writer -and $_.Row -eq $platform }).Count })
    New-TitleProofFolder $path $kept
    return $path
}

function Set-DefaultInputs {
    if (-not $env:TSR_TEST_IMAGES) {
        . (Join-Path $PSScriptRoot 'release-inputs.ps1')
        $cache = Join-Path $root 'cache\test-images'
        if (-not @(Get-MissingTestImages $cache).Count) { $env:TSR_TEST_IMAGES = $cache }
    }
    $prepared = Join-Path $root 'game\prepared'
    if (-not $env:TSR_TEST_GAMES -and (Test-Path -LiteralPath $prepared)) { $env:TSR_TEST_GAMES = $prepared }
    # One cache for both platforms: UbuntuBuild would keep a second one in its mirror.
    if (-not $env:TSR_TEST_LOCALIZATION) { $env:TSR_TEST_LOCALIZATION = Join-Path $root 'cache\localization' }
}

# Runs what earlier runs do not answer for. Smoke names the tests that go before everything, Critical those of them without
# which nothing else means anything, First what starts first of the rest.
function Invoke-IssueTests([object[]]$Plan, [int]$Seconds, $Group, [string]$Only = '', [switch]$Force) {
    $rows = @($Plan | ForEach-Object { $_.Row } | Select-Object -Unique)
    foreach ($entry in $Plan) { Send-Unit $entry.Row $entry.Platform 'test' $entry.Target (Get-OnlyOf $Only $entry.Target) }
    Send-Info 'Platforms' (@($rows | Where-Object { $_ -ne 'Shared' }) -join ', ')
    Set-DefaultInputs
    $named = $env:TSR_TEST_SAVEDATA
    if (-not $named) { $save = Join-Path $root 'user\savedata\1\CUSA19610'; if (Test-Path -LiteralPath $save) { $env:TSR_TEST_SAVEDATA = $save } }
    $folder = if ($env:TSR_RUN_FOLDER) { $env:TSR_RUN_FOLDER } else { Join-Path ([IO.Path]::GetTempPath()) "run_$PID" }
    try { $null = Invoke-Recovery $Plan $root $folder $Only $Force } finally { $env:TSR_TEST_SAVEDATA = $named }
    $pending = @($Plan | Where-Object { -not $_.Kept })
    foreach ($row in 'Windows', 'Linux') { if (@($pending | Where-Object { $_.Row -eq $row }).Count) { Send-Unit $row $row 'build' 'build' } }
    if ($pending.Count) { return Invoke-PendingTests $Plan $pending $Seconds $Group $Only }
    Show-Line 'Nothing is left to run.'
    return Get-IssueExitCode $Plan
}

function Invoke-PendingTests([object[]]$Plan, [object[]]$Pending, [int]$Seconds, $Group, [string]$Only) {
    # Neither platform is given the player's save itself: both read a copy made for this run and removed with it.
    $named = $env:TSR_TEST_SAVEDATA
    $snapshot = $null
    $code = 1
    $proof = $env:TSR_TITLE_PROOF, $env:TSR_PTBR_TITLE_PROOF
    $before = $env:TSR_TEST_ONLY
    try {
        $env:TSR_TEST_ONLY = $Only
        # A folder of its own for each proof: both can be in one run.
        $env:TSR_TITLE_PROOF = Get-TitleProofFolder $Pending 'ultrawide-title-proof' 'build\ultrawide-title'
        $env:TSR_PTBR_TITLE_PROOF = Get-TitleProofFolder $Pending 'ptbr-title-alignment-proof' 'build\ptbr-title-alignment'
        if (@($Pending | Where-Object { $_.Target -eq 'tsr-savedata-tests' }).Count) {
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
        $left = @(Invoke-Schedule $Pending $Seconds $Group.First $Group.Smoke $Group.Critical)[-1]
        if ($left) { Send-Marker 'left' $left }
        $code = Get-IssueExitCode $Plan
    } finally {
        $env:TSR_TITLE_PROOF, $env:TSR_PTBR_TITLE_PROOF = $proof
        $env:TSR_TEST_ONLY = $before
        $env:TSR_TEST_SAVEDATA = $named
        if ($snapshot -and -not (Complete-SaveSnapshot $snapshot)) {
            Write-Host "Save copy: the original changed while the tests ran: $($snapshot.Source)"
            $code = 1
        }
    }
    return $code
}