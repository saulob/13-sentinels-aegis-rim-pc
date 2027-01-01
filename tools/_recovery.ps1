# What earlier runs of tools\test.ps1 already proved: every result is kept as soon as it is known, and a run repeats only what
# failed, what never ended and what was made of something that changed. Works in Windows PowerShell 5.1 and PowerShell 7.
. (Join-Path $PSScriptRoot '_changed_sources.ps1')

$script:EndedStates = 'PASS', 'PARTIAL', 'SKIPPED', 'FAIL', 'TIMEOUT', 'CRASH'
$script:HeldStates = 'PASS', 'PARTIAL', 'SKIPPED'

# --- what a run leaves for the next ones

# One line for each test that ended, on the disk before the next one starts.
function Save-RunResult([string]$Folder, $Unit) {
    $record = [ordered]@{
        platform = $Unit.Platform; row = $Unit.Row; name = $Unit.Name; only = $Unit.Only; state = $Unit.State; seconds = $Unit.Seconds; checks = $Unit.Checks; code = $Unit.Code
        reason = $Unit.Reason; notes = $Unit.Notes.ToArray(); coverage = $Unit.Coverage.ToArray(); peak = $Unit.Peak; cpu = $Unit.Cpu; tier = $Unit.Tier; use = $Unit.Use; at = [datetime]::UtcNow.ToString('o')
    }
    [TsrTest.Machine]::AppendLine((Join-Path $Folder 'results.jsonl'), (ConvertTo-Json $record -Depth 4 -Compress))
}

# Newest time and a digest of the names, sizes and times of a file or a folder; a link counts as itself.
function Get-InputState([string]$Path) {
    $newest = [datetime]::MinValue
    $lines = New-Object Collections.Generic.List[string]
    $waiting = New-Object Collections.Generic.Stack[object]
    if ([IO.Directory]::Exists($Path)) { $waiting.Push((New-Object IO.DirectoryInfo $Path)) } elseif ([IO.File]::Exists($Path)) { $waiting.Push((New-Object IO.FileInfo $Path)) } else { return [pscustomobject]@{ Digest = 'absent'; Newest = $newest } }
    while ($waiting.Count) {
        $item = $waiting.Pop()
        $folder = $item -is [IO.DirectoryInfo]
        if ($folder -and ($item.FullName -eq (New-Object IO.DirectoryInfo $Path).FullName -or -not ($item.Attributes -band [IO.FileAttributes]::ReparsePoint))) { foreach ($child in $item.EnumerateFileSystemInfos()) { $waiting.Push($child) }; continue }
        foreach ($time in $item.LastWriteTimeUtc, $item.CreationTimeUtc) { if ($time -gt $newest) { $newest = $time } }
        $lines.Add("$($item.FullName) $(if (-not $folder) { $item.Length }) $($item.LastWriteTimeUtc.Ticks)")
    }
    $lines.Sort([StringComparer]::Ordinal)
    return [pscustomobject]@{ Digest = [TsrTest.Hashes]::OfText($lines -join "`n"); Newest = $newest }
}

# The real files of this computer the tests read, and its compiler.
function Get-OutsideInputs {
    $inputs = @{}
    foreach ($name in 'TSR_TEST_IMAGES', 'TSR_TEST_PACKAGES', 'TSR_TEST_INSTALL', 'TSR_TEST_MOD_PACKAGE', 'TSR_TEST_GAMES', 'TSR_TEST_SAVEDATA') {
        $path = [Environment]::GetEnvironmentVariable($name)
        $inputs[$name] = if ($path) { Get-InputState $path } else { [pscustomobject]@{ Digest = 'absent'; Newest = [datetime]::MinValue } }
    }
    $toolchain = Get-ToolchainStatus 'clang64'
    if ($toolchain.Ready) { $inputs['COMPILER'] = Get-InputState (Join-Path $toolchain.Bin 'clang.exe') }
    return $inputs
}

function Save-RunInputs([string]$Folder, [string[]]$Sources, [hashtable]$Inputs, [hashtable]$Graphs) {
    $utf8 = New-Object Text.UTF8Encoding($false)
    [IO.File]::WriteAllText((Join-Path $Folder 'inputs.txt'), ((@($Inputs.Keys | Sort-Object | ForEach-Object { "$_ $($Inputs[$_].Digest)" }) -join "`n") + "`n"), $utf8)
    $recipes = @(foreach ($platform in $Graphs.Keys) { if ($Graphs[$platform]) { foreach ($name in $Graphs[$platform].Recipes.Keys) { "$platform $name $($Graphs[$platform].Recipes[$name])" } } })
    [IO.File]::WriteAllText((Join-Path $Folder 'recipes.txt'), ((@($recipes | Sort-Object) -join "`n") + "`n"), $utf8)
    # Last: a run without it proves nothing, and nothing has run before it is there.
    [IO.File]::WriteAllText((Join-Path $Folder 'sources.txt'), (($Sources -join "`n") + "`n"), $utf8)
}

# --- reading them

function Get-OptionalValue($Object, [string]$Name, $Otherwise = $null) { if ($Object.PSObject.Properties[$Name] -and $null -ne $Object.$Name) { $Object.$Name } else { $Otherwise } }

function ConvertTo-EarlierResult($Test, [string]$Run) {
    $failed = $Test.state -in 'FAIL', 'TIMEOUT', 'CRASH'
    # Of a failure only a run that told its scenarios apart knows what still holds.
    $known = -not $failed -or $Test.PSObject.Properties['only'] -or $Test.PSObject.Properties['by_scenario']
    [pscustomobject]@{
        Row = (Get-OptionalValue $Test 'row' (Get-OptionalValue $Test 'group' $Test.platform)); Platform = $Test.platform; Name = $Test.name; Only = "$(Get-OptionalValue $Test 'only' '')"
        State = $Test.state; Reason = "$($Test.reason)"; Seconds = [double](Get-OptionalValue $Test 'seconds' 0); Checks = (Get-OptionalValue $Test 'checks'); Notes = @(Get-OptionalValue $Test 'notes' @())
        Coverage = @(if ($known) { Get-OptionalValue $Test 'coverage' @() }); Peak = [long](Get-OptionalValue $Test 'peak' 0); Tier = "$(Get-OptionalValue $Test 'tier' '')"; Run = $Run
    }
}

# The tests one run executed, by platform and name, or nothing when it told nothing that can still be used. A line cut by a
# power failure is left out, and so is a summary that is not readable.
function Read-RunResults([string]$Folder) {
    $name = Split-Path $Folder -Leaf
    if (-not [IO.File]::Exists((Join-Path $Folder 'sources.txt'))) { return }
    $results, $damaged = @{}, 0
    $lines = Join-Path $Folder 'results.jsonl'
    if ([IO.File]::Exists($lines)) {
        foreach ($line in [IO.File]::ReadLines($lines)) {
            if (-not $line.Trim()) { continue }
            try { $test = $line | ConvertFrom-Json; if (-not $test.name -or -not $test.platform -or -not $test.state) { throw 'incomplete' }; $results["$($test.platform)|$($test.name)"] = ConvertTo-EarlierResult $test $name } catch { $damaged++ }
        }
    } else {
        try { $summary = [IO.File]::ReadAllText((Join-Path $Folder 'summary.json')) | ConvertFrom-Json } catch { return }
        foreach ($test in @($summary.tests | Where-Object { $_.kind -eq 'test' -and -not (Get-OptionalValue $_ 'run' '') })) { $results["$($test.platform)|$($test.name)"] = ConvertTo-EarlierResult $test $name }
    }
    return [pscustomobject]@{ Run = $name; Folder = $Folder; Results = $results; Damaged = $damaged; Began = (Get-Item -LiteralPath (Join-Path $Folder 'sources.txt')).LastWriteTimeUtc }
}

function Get-RunFolders([string]$Logs, [string]$Except = '') {
    @(Get-ChildItem -LiteralPath $Logs -Directory -ErrorAction SilentlyContinue | Where-Object { $_.Name -match '^run_\d+$' -and $_.Name -ne $Except } | Sort-Object { [int]$_.Name.Substring(4) } -Descending | ForEach-Object { $_.FullName })
}

# --- which of them still hold

# A program can be given only some of its scenarios: "name=1,2;script=3".
$script:OnlyNames = @{ 'ptbr_tests' = 'tsr-ptbr-tools-tests'; 'localization_tests' = 'tsr-localization-tests'; 'ptbr_final_tests' = 'ptbr-final' }
function Get-OnlyOf([string]$Only, [string]$Name) {
    @($Only -split ';' | Where-Object { $key = ($_ -split '=', 2)[0]; $key -and ($key -eq $Name -or $script:OnlyNames[$key] -eq $Name) } | Sort-Object) -join ';'
}
# Whether a run of $Had answers for $Wanted; nothing is the whole program.
function Test-OnlyCovers([string]$Had, [string]$Wanted) {
    if (-not $Had -or $Had -eq $Wanted) { return $true }
    if (-not $Wanted) { return $false }
    $of = @{}
    foreach ($part in $Had -split ';') { $key, $values = $part -split '=', 2; $of[$key] = @($values -split ',') }
    foreach ($part in $Wanted -split ';') {
        $key, $values = $part -split '=', 2
        foreach ($value in $values -split ',') { if ($of[$key] -notcontains $value) { return $false } }
    }
    return $true
}

# For one test, the newest result that answers for it: Keep it, or Why it runs again. What was interrupted, blocked or never
# started says nothing; a failure is never covered by the success of an older run. $Outdated tells why a result no longer
# holds, or nothing.
function Resolve-EarlierResult([object[]]$Runs, [string]$Platform, [string]$Name, [string]$Only, [scriptblock]$Outdated) {
    $last = ''
    foreach ($run in $Runs) {
        $result = $run.Results["$Platform|$Name"]
        if (-not $result) { continue }
        if ($result.State -notin $script:EndedStates) { if (-not $last) { $last = "$($result.State) in $($run.Run)" }; continue }
        if ($result.State -notin $script:HeldStates) { return [pscustomobject]@{ Keep = $null; State = $result.State; Run = $run.Run; Why = "$($result.State) in $($run.Run)" } }
        if (-not (Test-OnlyCovers $result.Only $Only)) { continue }
        $why = & $Outdated $result $run
        if ($why) { return [pscustomobject]@{ Keep = $null; State = 'OUTDATED'; Run = $run.Run; Why = "$($result.State) in $($run.Run), and since then: $why" } }
        return [pscustomobject]@{ Keep = $result; State = $result.State; Run = $run.Run; Why = '' }
    }
    return [pscustomobject]@{ Keep = $null; State = 'NOT RUN'; Run = ''; Why = $(if ($last) { $last } else { 'never ran to its end' }) }
}

# What one test leaves for another: its writer, and where. {0} is the platform; without it only the one on Windows writes there.
$script:Handover = @{
    'ultrawide-title-proof' = @{ Writer = 'tsr-ultrawide-title-tests'; Files = 'build\ultrawide-title\{0}\*\*.txt' }
    'ptbr-title-alignment-proof' = @{ Writer = 'tsr-ptbr-title-alignment-tests'; Files = 'build\ptbr-title-alignment\{0}\*\*.txt' }
    'prompt-art' = @{ Writer = 'tsr-game-profile-tests'; Files = 'build\test-prompt-art\100\*\*' }
    'bug-report-service' = @{ Writer = 'tsr-bug-report-tests'; Files = 'build\cmake\clang64\bin\bug-report-request.json' }
}
function Test-HandedOver([string]$Repo, [string]$Files, [string]$Platform, [datetime]$Since) {
    $newest = Get-ChildItem -Path (Join-Path $Repo ($Files -f $Platform.ToLowerInvariant())) -File -ErrorAction SilentlyContinue | Sort-Object LastWriteTimeUtc -Descending | Select-Object -First 1
    return $newest -and $newest.LastWriteTimeUtc -ge $Since
}

# A test that reads the files of another runs after it: again when that one does, and that one too when its files are gone.
function Add-HandoverTests([object[]]$Decisions, [string]$Repo, [hashtable]$Began) {
    foreach ($reader in @($Decisions | Where-Object { $script:Handover.ContainsKey($_.Entry.Target) })) {
        $hand = $script:Handover[$reader.Entry.Target]
        $writers = @($Decisions | Where-Object { $_.Entry.Target -eq $hand.Writer -and ($_.Entry.Platform -eq 'Windows' -or $hand.Files.Contains('{0}')) })
        $again = @($writers | Where-Object { -not $_.Keep })
        if ($reader.Keep -and $again.Count) { $reader.Keep = $null; $reader.State = 'OUTDATED'; $reader.Why = "it reads what $($hand.Writer) writes, which runs again" }
        if ($reader.Keep) { continue }
        foreach ($writer in @($writers | Where-Object { $_.Keep })) {
            if (Test-HandedOver $Repo $hand.Files $writer.Entry.Platform $Began[$writer.Run]) { continue }
            $writer.Keep = $null; $writer.State = 'OUTDATED'; $writer.Why = "$($reader.Entry.Target) needs its files, which are gone"
        }
    }
}

# For each test of the plan what is kept and what runs, reading as few runs and as little of the build as that takes. $Read has
# scriptblocks for what costs time: Graph (platform, names).
function Get-Recovery([object[]]$Plan, [string]$Logs, [string]$Repo, [string]$Only, [string]$ThisRun, [string[]]$Sources, [hashtable]$Inputs, [scriptblock]$ReadGraph) {
    $now = ConvertFrom-SourceList $Sources
    $texts, $graphs, $reached, $lists, $reviewed, $began, $damaged = @{}, @{}, @{}, @{}, @{}, @{}, @()
    $names = @($Plan | ForEach-Object { $_.Target } | Select-Object -Unique)
    $why = {
        param($result, $run)
        $key = "$($run.Run)|$($result.Platform)"
        if (-not $reached.ContainsKey($key)) {
            if (-not $lists.ContainsKey($run.Run)) {
                $lists[$run.Run] = @(Get-ChangedSources (ConvertFrom-SourceList ([IO.File]::ReadAllLines((Join-Path $run.Folder 'sources.txt')))) $now)
                $reviewed[$run.Run] = @(Get-ReviewedChanges $Repo $run.Run $now | Where-Object { $lists[$run.Run] -contains $_.file })
            }
            $changed = $lists[$run.Run]
            if ($changed.Count -and -not $graphs.ContainsKey($result.Platform)) { $graphs[$result.Platform] = & $ReadGraph $result.Platform @($names | Where-Object { $_ -like 'tsr-*' }) }
            $reached[$key] = Get-ReachedByReview $changed $names $graphs[$result.Platform] $Repo $reviewed[$run.Run] $texts (Read-RunRecipes $run.Folder $result.Platform) $result.Platform
            Add-ReachedByInputs $reached[$key] $names $run $Inputs $graphs $result.Platform $Repo $texts $ReadGraph
        }
        if ($reached[$key].ContainsKey($result.Name)) { "$($reached[$key][$result.Name]) changed" }
    }
    $runs = New-Object Collections.Generic.List[object]
    $folders = New-Object Collections.Generic.Queue[string]
    foreach ($folder in Get-RunFolders $Logs $ThisRun) { $folders.Enqueue($folder) }
    $wanted = @($Plan | ForEach-Object { "$($_.Platform)|$($_.Target)" })
    $found = @{}
    # As far back as some test still has no ended result.
    while ($folders.Count -and @($wanted | Where-Object { -not $found.ContainsKey($_) }).Count) {
        $run = Read-RunResults $folders.Dequeue()
        if (-not $run) { continue }
        $runs.Add($run)
        $began[$run.Run] = $run.Began
        if ($run.Damaged) { $damaged += "$($run.Run): $($run.Damaged) damaged line(s) left out" }
        foreach ($key in $run.Results.Keys) {
            $result = $run.Results[$key]
            if ($result.State -in $script:EndedStates -and ($result.State -notin $script:HeldStates -or (Test-OnlyCovers $result.Only (Get-OnlyOf $Only $result.Name)))) { $found[$key] = $true }
        }
    }
    $decisions = @(foreach ($entry in $Plan) {
        $decision = Resolve-EarlierResult $runs.ToArray() $entry.Platform $entry.Target (Get-OnlyOf $Only $entry.Target) $why
        $decision | Add-Member -NotePropertyName Entry -NotePropertyValue $entry -PassThru
    })
    Add-HandoverTests $decisions $Repo $began
    $used = @($decisions | Where-Object { $_.Run } | ForEach-Object { $_.Run } | Select-Object -Unique)
    return [pscustomobject]@{ Decisions = $decisions; Graphs = $graphs; Damaged = $damaged; Runs = $runs.ToArray()
        Reviewed = @($used | Where-Object { $reviewed.ContainsKey($_) } | ForEach-Object { $reviewed[$_] }) }
}

function Read-RunRecipes([string]$Folder, [string]$Platform) {
    $recipes = @{}
    $file = Join-Path $Folder 'recipes.txt'
    if ([IO.File]::Exists($file)) { foreach ($line in [IO.File]::ReadAllLines($file)) { $of, $name, $digest = $line -split ' '; if ($of -eq $Platform) { $recipes[$name] = $digest } } }
    return $recipes
}

# The real files and the compiler. A run that kept no list of them saw the same ones when nothing there is newer than it.
function Add-ReachedByInputs([hashtable]$Reached, [string[]]$Names, $Run, [hashtable]$Inputs, [hashtable]$Graphs, [string]$Platform, [string]$Repo, [hashtable]$Read, [scriptblock]$ReadGraph) {
    $then = $null
    $file = Join-Path $Run.Folder 'inputs.txt'
    if ([IO.File]::Exists($file)) { $then = @{}; foreach ($line in [IO.File]::ReadAllLines($file)) { $name, $digest = $line -split ' '; if ($name) { $then[$name] = $digest } } }
    $programs = @($Names | Where-Object { $_ -like 'tsr-*' })
    foreach ($name in $Inputs.Keys) {
        $same = if ($then) { $then[$name] -eq $Inputs[$name].Digest } else { $Inputs[$name].Newest -lt $Run.Began }
        if ($same -or ($name -eq 'COMPILER' -and $Platform -ne 'Windows')) { continue }
        $using = if ($name -eq 'COMPILER') { $programs } else {
            if (-not $Graphs.ContainsKey($Platform)) { $Graphs[$Platform] = & $ReadGraph $Platform $programs }
            @(Select-NamingPrograms $programs $(if ($Graphs[$Platform]) { $Graphs[$Platform].Files } else { @{} }) (Get-NamingTests $Repo $name $Read)) +
                @($Names | Where-Object { $_ -notlike 'tsr-*' -and $script:ScriptInputs.ContainsKey($_) -and $script:ScriptInputs[$_].Inputs -contains $name })
        }
        foreach ($test in $using) { if (-not $Reached.ContainsKey($test)) { $Reached[$test] = $(if ($name -eq 'COMPILER') { 'the compiler' } else { "what $name names" }) } }
    }
}

# --- the first steps of a run

# Marks what is kept in the plan and leaves the rest without a state. Tells the run both, one by one.
function Invoke-Recovery([object[]]$Plan, [string]$Repo, [string]$RunFolder, [string]$Only, [bool]$Force) {
    Import-TestNative
    Send-Stage '' 'Recovering the history'
    $work = Join-Path ([IO.Path]::GetTempPath()) "tsr-recovery-$PID"
    [void][IO.Directory]::CreateDirectory($work)
    $made = @{} # not $graphs: Get-Recovery, which calls the block below, has one of its own
    try {
        $sources = @(Get-SourceList $Repo)
        $inputs = Get-OutsideInputs
        $read = {
            param($platform, $names)
            if (-not $made.ContainsKey($platform)) {
                Send-Stage $platform 'Analysing what the programs are made of'
                $made[$platform] = if ($platform -eq 'Windows') { Get-WindowsGraph $Repo $names $work } else { Get-LinuxGraph $names $work (Get-WslProgram) }
            }
            $made[$platform]
        }
        $recovery = $null
        if (-not $Force) { $recovery = Get-Recovery $Plan (Split-Path $RunFolder) $Repo $Only (Split-Path $RunFolder -Leaf) $sources $inputs $read }
        else { foreach ($entry in $Plan) { $entry.Why = '-Force' } }
        if ($recovery) { foreach ($decision in $recovery.Decisions) { $decision.Entry.Why = $decision.Why; $decision.Entry.Kept = $decision.Keep; if ($decision.Keep) { $decision.Entry.State = $decision.Keep.State } } }
        # How the programs of this run are built, for the next change of a CMakeLists.txt.
        if (@($Plan | Where-Object { -not $_.Kept -and $_.Row -eq 'Windows' }).Count) { $null = & $read 'Windows' @($Plan | Where-Object { $_.Target -like 'tsr-*' } | ForEach-Object { $_.Target } | Select-Object -Unique) }
        Save-RunInputs $RunFolder $sources $inputs $made
        Write-Recovery $Plan $RunFolder $recovery
        return $recovery
    } finally { Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue }
}

function Write-Recovery([object[]]$Plan, [string]$RunFolder, $Recovery) {
    $kept = @($Plan | Where-Object { $_.Kept })
    $again = @($Plan | Where-Object { -not $_.Kept })
    $told = [ordered]@{ kept = @($kept | ForEach-Object { $_.Kept }); pending = @($again | ForEach-Object { [ordered]@{ Platform = $_.Platform; Row = $_.Row; Name = $_.Target; Why = $_.Why } }); reviewed = @(if ($Recovery) { $Recovery.Reviewed }) }
    Write-AtomicText (Join-Path $RunFolder 'recovered.json') (ConvertTo-Json $told -Depth 6 -Compress)
    Send-Marker 'recovered' @($kept.Count, $again.Count)
    foreach ($note in @(if ($Recovery) { $Recovery.Damaged })) { Show-Line "History: $note" }
    Show-Line "Kept from earlier runs: $($kept.Count)"
    foreach ($entry in $kept) { Show-Line "  $($entry.Row) | $($entry.Target): $($entry.Kept.State) of $($entry.Kept.Run)" }
    Show-Line "To run: $($again.Count)"
    foreach ($entry in $again) { Show-Line "  $($entry.Row) | $($entry.Target): $($entry.Why)" }
}
