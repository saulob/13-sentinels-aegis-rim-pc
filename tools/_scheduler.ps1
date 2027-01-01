# Runs what tools\test.ps1 still has to run, on Windows and in UbuntuBuild from one queue, within tools\_resources.ps1: how
# much runs at once and what each may take follows the memory there is. Every program writes to a file of its own and is
# reported whole when it ends, so validation.log never mixes two. Dot-sourced by tools\_issue_tests.ps1.

# What is known to take gigabytes or many threads until a run has measured it.
$script:HeavyTests = 'tsr-ptbr-real-tests', 'tsr-ptbr-t01-tests', 'tsr-ptbr-tools-tests', 'tsr-ptbr-product-tests', 'tsr-ptbr-title-alignment-tests', 'tsr-text-layout-tests', 'tsr-text-watch-tests',
    'tsr-bugreports02-tests', 'tsr-bugreports04-map-tests', 'tsr-bugreports04-map-counterproofs', 'tsr-bugreports04-discovery-tests', 'tsr-bugreports04-discovery-counterproofs', 'tsr-bugreports04-logs-tests', 'tsr-bugreports05-build-tests',
    'tsr-bugreports06-corpus-tests', 'tsr-bugreports06-shader-tests', 'tsr-ultrawide-tests', 'tsr-ultrawide-hooks-tests', 'tsr-ultrawide-scenes-tests', 'tsr-ultrawide-scenes-counterproofs', 'tsr-ultrawide-title-tests',
    'tsr-ultrawide-title-card-tests', 'tsr-ultrawide-title-counterproofs', 'tsr-exit-game-editions-tests', 'tsr-russian-translation-tests', 'tsr-localization-tests', 'tsr-mods-ui-tests', 'tsr-folder-install-tests', 'tsr-game-feature-tests',
    'tsr-game-profile-tests', 'tsr-feature-parity-tests', 'tsr-executable-identity-tests', 'tsr-build-diagnosis-tests', 'tsr-skip-intro-scene-tests', 'tsr-memory-windows-tests',
    'ptbr-batches', 'ptbr-report-files', 'ptbr-t01', 'ptbr-t02', 'ptbr-t03', 'ptbr-t04', 'ptbr-t05', 'exit-game-layout', 'prompt-art', 'ultrawide-title-proof', 'ptbr-title-alignment-proof',
    'ubuntubuild-guards', 'testrunner-recovery', 'testrunner-limits', 'testrunner-adaptive', 'testrunner-runner', 'release-smoke'
$script:OutOfMemory = 'LLVM ERROR: out of memory|error: out of memory|Cannot allocate memory|std::bad_alloc|paging file is too small'

function Get-Tier([string]$Name, [double]$Peak) {
    if (-not $Peak) { return $(if ($script:HeavyTests -contains $Name) { 'heavy' } else { 'light' }) }
    foreach ($tier in $script:Tiers.Keys) { if ($Peak -lt 0.75 * $script:Tiers[$tier].Memory) { return $tier } }
    return 'alone'
}
# What is known of a program; of one only Windows has measured, that.
function Get-Use($s, $Work) {
    $use = $s.Uses["$($Work.Entries[0].Platform)|$($Work.Entries[0].Target)"]
    if ($use) { return $use }
    return $s.Uses["Windows|$($Work.Entries[0].Target)"]
}
# A high measure holds only for the very program it was taken of: another build of it may need far less, and is measured again.
function Set-Expected($Work, $Use, [bool]$Same) {
    if (-not $Use -or -not $Use.Peak) { return }
    $peak = [Math]::Min($(if ($Use.Over) { 1.25 } else { 1.0 }) * $Use.Peak, [double]($script:Limits.Memory - $script:Limits.Runner))
    $Work.Measured = $Same -or (-not $Use.Over -and $peak -le $script:Tiers.heavy.Expected)
    $Work.Tier = if ($Work.Measured) { Get-Tier '' $peak } else { 'heavy' }
    $Work.Expected = if ($Work.Measured) { $peak } else { [Math]::Min($peak, [double]$script:Tiers.heavy.Expected) }
}
# Once it is built.
function Resolve-Use($s, $Work) {
    if ($Work.Known -or $Work.Kind -ne 'program') { return }
    $Work.Known = $true
    $name = $Work.Entries[0].Target
    $Work.Of = if ($Work.Platform -eq 'Linux') { "$($s.Made[$name])" } else { Get-ProgramMark (Join-Path $buildDir "bin\$name.exe") }
    $use = Get-Use $s $Work
    if ($use) { Set-Expected $Work $use ($Work.Of -and $use.Of -ceq $Work.Of) }
}
function Get-ProgramMark([string]$Path) { $file = New-Object IO.FileInfo $Path; if ($file.Exists) { "$($file.Length)-$($file.LastWriteTimeUtc.Ticks)" } }

# One thing to start: a build, a program or a script. After has what must have ended, Stage 0 goes before stage 1.
function New-Work([string]$Kind, [string]$Platform, [object[]]$Entries, [int]$Stage, [string]$Tier = 'light', [double]$Estimate = 60, [long]$Expected = 0) {
    [pscustomobject]@{ Kind = $Kind; Platform = $Platform; Entries = @($Entries); Stage = $Stage; Tier = $Tier; Estimate = $Estimate
        Expected = $(if ($Expected) { $Expected } else { $script:Tiers[$Tier].Expected }); Measured = [bool]$Expected; Known = $false; Of = ''; Tries = 0; Least = 0L; Reserved = 0L; Jobs = 0; MostJobs = $script:Limits.CompileJobs
        Queue = $null; Batch = @(); Done = 0; Total = 0; Short = $false
        State = 'waiting'; Job = $null; Program = $null; Tail = $null; Clock = $null; Limit = 0.0; Watch = $null; Before = 0L; Lines = (New-Object Collections.Generic.List[string]); Rest = $null; Results = ''; Blocked = $false; Share = 0 }
}

function New-Schedule([object[]]$Pending, [int]$Seconds, [string[]]$First, [string[]]$Smoke, [string[]]$Critical, [string]$Folder) {
    $s = [pscustomobject]@{
        Pending = $Pending; Seconds = $Seconds; Critical = $Critical; Folder = $Folder; Works = (New-Object Collections.Generic.List[object]); Active = (New-Object Collections.Generic.List[object])
        Built = @{}; Made = @{}; Uses = @{}; BuildSeconds = @{}; Linux = $null; Stops = @{}; Short = $null; Waited = ''; Told = ''; Pressed = 0; Policy = (New-Policy); Left = ''; Clock = [Diagnostics.Stopwatch]::StartNew(); Ran = $false
    }
    $history = New-TestHistory (Join-Path $root 'build\test-history\timings.json')
    $s.Uses = Get-MeasuredUse (Join-Path $root 'build\test-history\use.json')
    $rank = @{}
    for ($i = 0; $i -lt $First.Count; $i++) { $rank[$First[$i]] = $i }
    foreach ($stage in 0, 1) {
        $mine = @($Pending | Where-Object { ($Smoke -contains $_.Target) -eq ($stage -eq 0) })
        $programs = @()
        foreach ($platform in 'Windows', 'Linux') {
            $entries = @($mine | Where-Object { $_.Row -eq $platform })
            if (-not $entries.Count) { continue }
            if ($platform -eq 'Linux' -and -not $s.Linux) { $s.Linux = 'wanted'; $prepare = New-Work 'prepare' 'Linux' @() $stage 'heavy' 60; $prepare.Expected = 2GB; $s.Works.Add($prepare) }
            $s.Works.Add((New-Work 'build' $platform $entries $stage 'heavy' 60))
            $programs += $entries
        }
        $scripts = @(Join-ScriptEntries @($mine | Where-Object { $_.Row -eq 'Shared' }))
        $new = @(foreach ($entries in @($programs | ForEach-Object { , @($_) }) + $scripts) {
            $name = $entries[0].Target
            $time = Get-DurationEstimate $history (Get-TimingKey $entries[0].Platform $name)
            $tier = Get-Tier $name 0
            $work = New-Work $(if ($entries[0].Row -eq 'Shared') { 'script' } else { 'program' }) $entries[0].Platform $entries $stage $tier $(if ($null -ne $time) { $time } elseif ($tier -eq 'light') { 60 } else { 180 })
            Set-Expected $work (Get-Use $s $work) ($work.Kind -eq 'script')
            $work
        })
        $order = @($new | Sort-Object @{ Expression = { if ($rank.ContainsKey($_.Entries[0].Target)) { $rank[$_.Entries[0].Target] } else { 1000 } } }, @{ Expression = { $_.Estimate }; Descending = $true })
        if ($stage -eq 0) { $at = 0; foreach ($work in @($order | Where-Object { $_.Kind -eq 'script' })) { $s.Works.Insert($at++, $work) }; $order = @($order | Where-Object { $_.Kind -ne 'script' }) }
        foreach ($work in $order) { $s.Works.Add($work) }
    }
    return $s
}

# One script tells of several entries at once.
function Join-ScriptEntries([object[]]$Entries) {
    $together = @($Entries | Where-Object { $_.Target -like 'ubuntubuild-*' })
    if ($together.Count) { , $together }
    foreach ($entry in $Entries | Where-Object { $_.Target -notlike 'ubuntubuild-*' }) { , @($entry) }
}

# What each program took of memory, for the next run: Of is the program it was taken of, Over that it wanted more than that.
function Get-MeasuredUse([string]$Path) {
    $use = @{}
    try {
        if ([IO.File]::Exists($Path)) {
            foreach ($item in @([IO.File]::ReadAllText($Path) | ConvertFrom-Json | ForEach-Object { $_ })) { $use[$item.key] = [pscustomobject]@{ Peak = [long]$item.peak; Of = "$(Get-OptionalValue $item 'of' '')"; Over = [bool](Get-OptionalValue $item 'over' $false) } }
        }
    } catch { $use = @{} }
    return $use
}
function Save-MeasuredUse([string]$Path, [string]$Key, [long]$Peak, [string]$Of = '', [bool]$Over = $false) {
    try {
        $use = Get-MeasuredUse $Path
        $use[$Key] = [pscustomobject]@{ Peak = $Peak; Of = $Of; Over = $Over }
        Write-AtomicText $Path (ConvertTo-Json @($use.Keys | Sort-Object | ForEach-Object { [ordered]@{ key = $_; peak = $use[$_].Peak; of = $use[$_].Of; over = $use[$_].Over } }) -Compress)
    } catch { $null = $_ }
}
function Save-WorkUse($Work, [long]$Peak, [bool]$Over = $false) {
    if ($Peak) { Save-MeasuredUse (Join-Path $root 'build\test-history\use.json') "$($Work.Entries[0].Platform)|$($Work.Entries[0].Target)" $Peak $Work.Of $Over }
}

# --- what it took, and when

# The names a program prints before its scenarios tell in which one its memory grew. Only the output of a heavy one is followed.
function New-Watch([string]$Path) { [pscustomobject]@{ Tail = $(if ($Path) { New-Tail $Path }); Now = ''; Peak = 0L; Grown = @{}; At = 0.0; Cpu = 0.0; CpuMost = 0.0 } }
function Update-Watch($Watch, $Usage, [double]$Seconds) {
    $was = $Watch.Now
    if ($Watch.Tail) { foreach ($line in Read-NewLines $Watch.Tail) { if ($line -match '^start\s+(\d+ .+?)\s*$') { $Watch.Now = $Matches[1] } } }
    if ($Usage.PeakMemory -gt $Watch.Peak) {
        $name = if (-not $was -or $was -ceq $Watch.Now) { $Watch.Now } else { "$was, or up to $($Watch.Now)" }
        $Watch.Grown[$name] = [long]$Watch.Grown[$name] + $Usage.PeakMemory - $Watch.Peak
        $Watch.Peak = $Usage.PeakMemory
    }
    if ($Seconds - $Watch.At -lt 1) { return }
    $Watch.CpuMost = [Math]::Max($Watch.CpuMost, 100 * ($Usage.CpuSeconds - $Watch.Cpu) / (($Seconds - $Watch.At) * [Environment]::ProcessorCount))
    $Watch.At = $Seconds
    $Watch.Cpu = $Usage.CpuSeconds
}
# The scenario that added most, or nothing for a program that names none.
function Get-Growth($Watch) {
    $most = $Watch.Grown.GetEnumerator() | Where-Object { $_.Key } | Sort-Object Value -Descending | Select-Object -First 1
    if ($most) { [pscustomobject]@{ Name = $most.Key; Size = [long]$most.Value } }
}
function Send-Use($Work, $Entry, $Use) {
    $number = { param($value) ([double]$value).ToString('0.0', [cultureinfo]::InvariantCulture) }
    $growth = $Use.Growth
    Send-Marker 'used' $Entry.Platform, $Entry.Target, $Use.Peak, (& $number $Use.Cpu), $Work.Tier, $Work.Before, (Get-FreeMemory), $Use.One, (& $number $Use.CpuMost), $Use.Started, $Use.Left, $(if ($growth) { $growth.Size } else { 0 }), $(if ($growth) { $growth.Name })
}

# --- what can start

function Test-WorkReady($s, $Work) {
    foreach ($other in $s.Works) {
        if ($other.State -eq 'ended' -or $other -eq $Work) { continue }
        if ($other.Stage -lt $Work.Stage) { return $false }
        if ($Work.Kind -in 'build', 'program' -and $other.Kind -eq 'prepare' -and $Work.Platform -eq 'Linux') { return $false }
        if ($Work.Kind -eq 'program' -and $other.Kind -eq 'build' -and $other.Stage -eq $Work.Stage -and $other.Platform -eq $Work.Platform) { return $false }
        # A shared first check costs seconds and can save every build.
        if ($Work.Kind -in 'build', 'prepare' -and $other.Kind -eq 'script' -and @($other.Entries | Where-Object { $s.Critical -contains $_.Target }).Count -and $other.Stage -eq 0) { return $false }
        # A script that reads what a program writes.
        if ($Work.Kind -eq 'script' -and $script:Handover.ContainsKey($Work.Entries[0].Target) -and $other.Entries.Count -and @($other.Entries | Where-Object { $_.Target -eq $script:Handover[$Work.Entries[0].Target].Writer }).Count) { return $false }
    }
    return $true
}
function Test-Slot($s, $Work) {
    if (-not $s.Active.Count) { return $true }
    $level = $script:Levels[$s.Policy.Level]
    if ($s.Active.Count -ge $level.Programs -or $Work.Tier -eq 'alone') { return $false }
    if (@($s.Active | Where-Object { $_.Tier -eq 'alone' }).Count) { return $false }
    $heavy = @($s.Active | Where-Object { $_.Tier -ne 'light' }).Count
    if ($Work.Tier -eq 'light') { return $level.Mix -or -not $heavy }
    return $level.Mix -and $heavy -lt $script:Limits.Heavy
}
function Get-RunSeconds($s) { $s.Clock.Elapsed.TotalSeconds }
# Something longer than a whole run starts only as its first program.
function Test-Time($s, $Work) {
    $left = $script:Limits.RunSeconds - (Get-RunSeconds $s)
    return $left -gt 0 -and ($Work.Kind -in 'build', 'prepare' -or $Work.Estimate -le $left -or -not $s.Ran)
}
# What the budget still has: what runs holds its whole limit, whether it uses it or not. -Alone: for the only thing that runs.
function Get-Room($s, [string]$Platform = '', [switch]$Alone) {
    $held = 0L
    foreach ($work in $s.Active) { $held += $work.Reserved }
    $budget = if ($Alone) { Get-WholeBudget $s.Policy.Available } else { $s.Policy.Budget }
    $room = [Math]::Max(0.0, [double]($budget - $script:Limits.Runner - $held))
    if ($Platform -eq 'Linux' -and $s.Linux -and $s.Linux -isnot [string] -and $s.Linux.Free) { $room = [Math]::Min($room, [Math]::Max(0.0, [double]($s.Linux.Free - $script:Limits.KeepFreeLinux))) }
    return [long]$room
}
function Get-Compilers($s) { [Math]::Min($script:Levels[$s.Policy.Level].Compilers, (Get-CompileJobs)) }
function Get-WorkName($Work) {
    if ($Work.Kind -eq 'prepare') { return 'the preparation of UbuntuBuild' }
    if ($Work.Kind -eq 'build') { return "the $($Work.Platform) build" }
    return "$($Work.Entries[0].Target)$(if ($Work.Entries[0].Row -eq 'Linux') { ' (Linux)' })"
}
function Get-WaitText($s, $Work) {
    $text = "$(Get-WorkName $Work) needs $(Format-Memory (Get-Wanted (Get-Need $Work))) available to run by itself, and there are $(Format-Memory $s.Policy.Available)"
    if ($Work.Platform -eq 'Linux' -and $s.Linux -and $s.Linux -isnot [string] -and $s.Linux.Free) { $text += "; UbuntuBuild has $(Format-Memory $s.Linux.Free) free" }
    return $text
}

# Looks again at the memory there is; what the run itself holds does not count against it.
function Update-Resources($s) {
    $now = Get-RunSeconds $s
    if ($now - $s.Policy.At -lt $script:Limits.SampleSeconds) { return }
    $s.Policy.At = $now
    $own, $held = 0L, $script:Limits.Runner
    foreach ($work in $s.Active) { $held += $work.Reserved }
    foreach ($work in $s.Active) { if ($work.Job -and $work.Job.PSObject.Methods['Usage']) { $own += $work.Job.Usage().Memory } }
    if ($s.Linux -and $s.Linux -isnot [string]) { $own += $s.Linux.Held }
    $free, $commit = (Get-FreeMemory), (Get-CommitHeadroom)
    $before = $s.Policy.Level
    Update-Policy $s.Policy ([long]([Math]::Min([double]$free, [double]$commit) + $own)) $now
    if ($before -ge 0 -and $s.Policy.Level -ne $before) { Show-Line "$(if ($s.Policy.Level -lt $before) { 'Less' } else { 'More' }) memory is available ($(Format-Memory $s.Policy.Available)): $(Get-PolicyText $s.Policy)." }
    Stop-ForMemory $s $free $commit
    $compilers, $tests = 0, 0
    foreach ($work in $s.Active) {
        if ($work.Kind -eq 'build') { $compilers += $work.Jobs } elseif ($work.Kind -eq 'prepare') { $compilers += Get-Compilers $s } else { $tests++ }
    }
    Send-Marker 'budget' ([Math]::Max([long]$s.Policy.Budget, [long]$held)), $compilers, $tests, $script:Levels[$s.Policy.Level].Programs, $(if ($s.Policy.Level -lt $script:Levels.Count - 1) { 'reduced for memory' } else { '' })
}
# Only when Windows itself runs out: the youngest thing running is ended without a result and started again later.
function Stop-ForMemory($s, [long]$Free, [long]$Commit) {
    if ($Free -ge $script:Limits.StopFree -and $Commit -ge $script:Limits.StopCommit) { $s.Pressed = 0; return }
    $s.Pressed++
    $work = @($s.Active | Where-Object { $_.Job -and $_.Program }) | Select-Object -Last 1
    if ($s.Pressed -lt 3 -or -not $work) { return }
    $s.Pressed = 0
    Show-Line "Memory is running out ($(Format-Memory $Free) free): $(Get-WorkName $work) is ended and starts again later."
    Stop-Work $work
    Suspend-Work $s $work
    if ($work.Kind -in 'program', 'script') {
        $work.Lines.Clear()
        if ($work.Results) { Remove-Item -LiteralPath $work.Results -Force -ErrorAction SilentlyContinue }
        foreach ($entry in $work.Entries) { Send-Marker 'wait' $entry.Platform, $entry.Target }
    }
}
# Back in the queue; a build keeps what it has made.
function Suspend-Work($s, $Work) {
    $null = $s.Active.Remove($Work)
    $Work.State = 'waiting'
    $Work.Reserved = 0L
    if ($Work.Clock -and $Work.Kind -in 'build', 'prepare') { $Work.Clock.Stop() }
    if ($Work.Rest -and $Work.Rest.Now) { $Work.Rest.Names.Enqueue($Work.Rest.Now); $Work.Rest.Now = '' }
}

# --- Windows

function Start-InJob($Work, [string]$Command, [string]$Folder, [string]$Output, [double]$Limit) {
    $Work.Job = New-ProgramJob $Work.Reserved
    $Work.Tail = New-Tail $Output
    $Work.Limit = $Limit
    $Work.Clock = [Diagnostics.Stopwatch]::StartNew()
    $Work.Share = 100 / $script:Limits.Programs
    $Work.Watch = New-Watch $(if ($Work.Kind -eq 'program' -and $Work.Tier -ne 'light') { $Output })
    $Work.Program = [TsrTest.Work]::Start($Command, $Folder, $Output, $Work.Job)
}

function Start-WindowsBuild($s, $Work) {
    $toolchain = Get-ToolchainStatus 'clang64'
    $problem = if (-not $toolchain.Ready) { "the toolchain is incomplete ($($toolchain.Missing -join ', ')); see tools\setup.ps1" }
               elseif (-not (Test-Path -LiteralPath (Join-Path $buildDir 'build.ninja'))) { 'run tools\build.ps1 once first: the tests reuse its build folder' }
    if ($problem) { return $problem }
    if (@("$env:PATH" -split ';') -notcontains $toolchain.Bin) {
        $env:PATH = "$($toolchain.Bin);$env:PATH"
        Send-Stage 'Windows' 'Checking dependencies'
        Sync-GpuDependencies | ForEach-Object { Show-Line "$_" }
    }
    $ninja = Get-ProgramPath 'ninja'
    if (-not $ninja) { return 'ninja was not found; see tools\setup.ps1' }
    $names = if ($Work.Rest) { $Work.Rest.Now = $Work.Rest.Names.Dequeue(); @($Work.Rest.Now) } else { @($Work.Batch) }
    $keep = if ($Work.Rest) { '' } else { '-k 0 ' }
    $output = Join-Path $s.Folder $(if ($Work.Rest) { 'windows-build-one.txt' } else { "windows-build-$($Work.Stage).txt" })
    $clock = $Work.Clock
    Start-InJob $Work (Get-CommandLine $ninja "-C `"$buildDir`" -j $($Work.Jobs) $keep$($names -join ' ')") $buildDir $output 0
    $Work.Clock = $clock
    if (-not $Work.Rest) { $Work.Lines.Add("> $ninja -C $buildDir -j $($Work.Jobs) -k 0 $($names -join ' ')") }
}

# A build goes a few targets at a time, so that the compilers and the memory can change between them.
function Initialize-Build($Work) {
    if ($null -ne $Work.Queue) { return }
    $Work.Queue = New-Object Collections.Generic.Queue[object]
    $names = @($Work.Entries | ForEach-Object { $_.Target })
    $Work.Total = $names.Count
    for ($i = 0; $i -lt $names.Count; $i += $script:Build.Batch) { $Work.Queue.Enqueue(@($names[$i..([Math]::Min($i + $script:Build.Batch, $names.Count) - 1)])) }
}
# True when that was the last part of the build; else it takes its turn again.
function Complete-Batch($s, $Work) {
    $Work.Done += $Work.Batch.Count
    $Work.Batch = @()
    $Work.MostJobs = $script:Limits.CompileJobs
    $Work.Least = 0L
    if ($Work.Queue -and $Work.Queue.Count) { Suspend-Work $s $Work; return $false }
    return $true
}
# Fewer compilers, then more memory. False when a run has no more to give.
function Set-BuildShort($s, $Work) {
    if ($Work.Jobs -gt 1) { $Work.MostJobs = $Work.Jobs - 1; $next = "with $($Work.MostJobs) compiler(s)" }
    else {
        $most = [Math]::Min([double]$script:Tiers.heavy.Memory, [double]($script:Limits.Memory - $script:Limits.Runner))
        $more = [long][Math]::Min(1.25 * $Work.Reserved, $most)
        if ($more -le $Work.Reserved) { return $false }
        $Work.Least = $more
        $next = "once the budget allows $(Format-Memory $more)"
    }
    Show-Line "The $($Work.Platform) build ran out of memory; what it made is kept and it goes on $next."
    Suspend-Work $s $Work
    return $true
}
function Send-BuildProgress($Work, [double]$Step, [double]$Of) {
    $part = $Step / [Math]::Max(1.0, $Of)
    if ($Work.Total) { $part = ($Work.Done + $part * $Work.Batch.Count) / $Work.Total }
    Send-Stage $Work.Platform "Compiling $Step/$Of$(if ($Work.Total) { " ($($Work.Done) of $($Work.Total) targets ready)" })"
    Send-Marker 'share' $Work.Platform, 'build', $part.ToString('0.00', [cultureinfo]::InvariantCulture)
}

# After a part that failed, each of its targets alone tells the broken ones from the others.
function Step-WindowsBuild($s, $Work) {
    $exited = $Work.Program.HasExited
    foreach ($line in Read-Lines $Work.Tail $exited) {
        if (-not $Work.Rest) { $Work.Lines.Add($line) }
        if ($line -match $script:OutOfMemory) { $Work.Short = $true }
        if ($line -match '^\[(\d+)/(\d+)\]') { Send-BuildProgress $Work ([double]$Matches[1]) ([double]$Matches[2]) }
    }
    if (-not $exited) { return $false }
    $code = $Work.Program.ExitCode
    $short = $code -ne 0 -and ($Work.Short -or (Get-WorkUse $Work).Hit)
    $Work.Short = $false
    Stop-Work $Work
    if ($short -and (Set-BuildShort $s $Work)) { return $false }
    if (-not $Work.Rest) {
        if ($code -eq 0) { foreach ($name in $Work.Batch) { $s.Built["Windows|$name"] = $true }; return (Complete-Batch $s $Work) }
        $Work.Rest = [pscustomobject]@{ Names = (New-Object Collections.Generic.Queue[string]); Now = '' }
        foreach ($name in $Work.Batch) { $Work.Rest.Names.Enqueue($name) }
    } else { $s.Built["Windows|$($Work.Rest.Now)"] = $code -eq 0; $Work.Rest.Now = '' }
    if ($Work.Rest.Names.Count) { $null = Start-WindowsBuild $s $Work; return $false }
    $Work.Rest = $null
    return (Complete-Batch $s $Work)
}

function Start-WindowsProgram($s, $Work) {
    $name = $Work.Entries[0].Target
    if (-not $s.Built["Windows|$name"]) { return Result 'FAIL' 'it did not build; no older program was run' }
    $exe = Join-Path $buildDir "bin\$name.exe"
    if (-not (Test-Path -LiteralPath $exe)) { return Result 'FAIL' "bin\$name.exe is missing after the build" }
    Start-InJob $Work "`"$exe`"" (Split-Path $exe) (Join-Path $s.Folder "windows-$name.txt") $s.Seconds
    $Work.Lines.Add("> $exe")
}

# In a process of its own, which its limits and Ctrl+C reach like any program.
function Start-Script($s, $Work) {
    $names = @($Work.Entries | ForEach-Object { $_.Target })
    $Work.Results = Join-Path $s.Folder "$($names[0]).results.txt"
    $env:TSR_STEP_RESULTS = $Work.Results
    $command = ConvertTo-ArgumentString @((Get-Process -Id $PID).Path, '-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $root 'tools\test.ps1'), '-Captured', '-Step', ($names -join ','), '-Platform', $Platform, '-TimeoutSeconds', $s.Seconds)
    try { Start-InJob $Work $command $root (Join-Path $s.Folder "$($names[0]).txt") $script:Limits.ScriptSeconds } finally { Remove-Item Env:\TSR_STEP_RESULTS -ErrorAction SilentlyContinue }
}

function Stop-Work($Work) {
    if ($Work.Program) { $Work.Program.Dispose(); $Work.Program = $null }
    if ($Work.Job) { $Work.Job.Stop(); $Work.Job.Dispose(); $Work.Job = $null }
}

# What its job measured, before it goes.
function Get-WorkUse($Work) {
    $use = $Work.Job.Usage()
    Update-Watch $Work.Watch $use $Work.Clock.Elapsed.TotalSeconds
    [pscustomobject]@{ Peak = $use.PeakMemory; Cpu = $use.CpuSeconds; Hit = $use.HitMemoryLimit; Left = @($Work.Job.Largest(20) | Where-Object { $_ -notlike 'conhost *' }).Count
        One = $use.PeakProcess; CpuMost = $Work.Watch.CpuMost; Started = $use.Started; Growth = (Get-Growth $Work.Watch) }
}

# --- UbuntuBuild, which follows a file of orders (tools\_linux_tests.sh)

function Start-Linux($s, $Work) {
    $wsl = Get-WslProgram
    $problem = Get-LinuxProblem $wsl
    if ($problem) { return $problem }
    $checkout = ConvertTo-LinuxPath $wsl $root
    $orders = Join-Path $s.Folder 'orders.txt'
    [IO.File]::WriteAllText($orders, "BEAT`n")
    $names = @($s.Pending | Where-Object { $_.Row -eq 'Linux' } | ForEach-Object { $_.Target })
    # Half the processors until it follows orders: what prepares it cannot be told to make room.
    $cpus = [Math]::Max(1, [int][Math]::Floor((Get-ProgramProcessors) * $script:Limits.Programs / 2))
    $limits = "TSR_COMPILE_JOBS=$(Get-Compilers $s) TSR_PROGRAM_CPUS=$(Get-ProgramProcessors) TSR_RUN_CPUS=$cpus TSR_RUN_MEGABYTES=$($script:Limits.Memory / 1MB) TSR_PREPARE_MEGABYTES=$([long]($Work.Reserved / 1MB))"
    $arguments = "-d UbuntuBuild --exec /usr/bin/env $limits $((Get-LinuxTestPaths $wsl) -join ' ') /bin/bash `"$checkout/tools/test-linux.sh`" --test-timeout $($s.Seconds) --serve `"$(ConvertTo-LinuxPath $wsl $orders)`" $($names -join ' ')"
    $output = Join-Path $s.Folder 'linux.txt'
    $job = New-ProgramJob
    $s.Linux = [pscustomobject]@{
        Orders = $orders; Tail = (New-Tail $output); Job = $job; Program = [TsrTest.Work]::Start((Get-CommandLine $wsl $arguments), $root, $output, $job); Beat = [Diagnostics.Stopwatch]::StartNew()
        Free = 0L; Held = 0L; Cpus = $cpus; Fixed = $false; Test = ''; Used = @{}; Lines = (New-Object Collections.Generic.List[string]); Kept = (New-Object Collections.Generic.List[string]); Last = ''; Over = $false
    }
    $Work.Lines.Add("> $wsl $arguments")
    $Work.Clock = [Diagnostics.Stopwatch]::StartNew()
}
function Send-Order($s, [string]$Order) { [IO.File]::AppendAllText($s.Linux.Orders, "$Order`n"); $s.Linux.Beat.Restart() }

function Get-LinuxWork($s, [string]$Kind, [string]$Name = '') { @($s.Active | Where-Object { $_.Platform -eq 'Linux' -and $_.Kind -eq $Kind -and (-not $Name -or $_.Entries[0].Target -eq $Name) }) | Select-Object -First 1 }

# After its end all of it, before that what is there.
function Read-Lines($Tail, [bool]$Exited) { do { $at = $Tail.At; Read-NewLines $Tail } while ($Exited -and $Tail.At -gt $at) }

# Reads what UbuntuBuild said since the last time and ends what it ended.
function Step-Linux($s) {
    $linux = $s.Linux
    if ($null -eq $linux -or $linux -is [string] -or $linux.Over) { return }
    if ($linux.Beat.Elapsed.TotalSeconds -ge 10) { Send-Order $s 'BEAT' }
    $exited = $linux.Program.HasExited
    foreach ($line in Read-Lines $linux.Tail $exited) {
        if ($line.Trim()) { $linux.Last = $line.Trim() }
        if ($line -match '^USE (\d+) (\d+) (\d+) (\d+)$') { $linux.Free = [long]$Matches[1] * 1MB; $linux.Held = [long]$Matches[2] * 1MB; Send-Marker 'linux' $Matches[1], $Matches[2], $Matches[3], $Matches[4]; continue }
        if ($linux.Test) {
            if ($line -match '^TEST-USED (\S+) (\d+) (\d+)(?: (\d+) (\d+) ?(.*))?$' -and $Matches[1] -eq $linux.Test) { $linux.Used[$linux.Test] = ConvertFrom-LinuxUse $Matches; continue }
            if ($line -match '^TEST-RESULT (\S+) (PASS|FAIL) (\d+) ?(.*)$' -and $Matches[1] -eq $linux.Test) {
                $name, $result, $took, $why = $Matches[1], $Matches[2], $Matches[3], $Matches[4]
                $linux.Test = ''
                $work = Get-LinuxWork $s 'program' $name
                if ($work) { $work.Lines.AddRange($linux.Lines); Complete-Program $s $work (ConvertFrom-LinuxResult $result $why $linux.Kept.ToArray()) ([double]$took) $linux.Used[$name] }
                $linux.Lines.Clear(); $linux.Kept.Clear()
                continue
            }
            $linux.Lines.Add($line)
            Add-ResultLine $linux.Kept $line
            continue
        }
        if ($line -match '^==> Test (\S+)$') { $linux.Test = $Matches[1]; $linux.Lines.Clear(); $linux.Kept.Clear(); continue }
        if ($line -match '^LIMITS (.+)$') { $linux.Fixed = $Matches[1] -match 'affinity'; Send-Info 'Linux limits' $Matches[1]; continue }
        if ($line -match '^TIME (\w+) (\d+)$') { Send-Info "Linux $($Matches[1])" "$($Matches[2]) s"; continue }
        $work = Get-LinuxWork $s 'prepare'
        if (-not $work) { $work = Get-LinuxWork $s 'build' }
        if (-not $work) { continue }
        if ($line -eq 'READY' -and $work.Kind -eq 'prepare') { Complete-Build $s $work; continue }
        if ($line -match '^MADE (\S+) (\S+)$') { $s.Made[$Matches[1]] = $Matches[2]; continue }
        if ($line -match '^BROKEN (\S+)$') { $s.Built["Linux|$($Matches[1])"] = $false; continue }
        if ($line -match '^BUILT (\d+)$') {
            foreach ($name in $work.Batch) { if (-not $s.Built.ContainsKey("Linux|$name")) { $s.Built["Linux|$name"] = $true } }
            if (Complete-Batch $s $work) { Complete-Build $s $work }
            continue
        }
        if ($line -match '^SHORT (\d+)$') {
            foreach ($name in $work.Batch) { $s.Built.Remove("Linux|$name") }
            if (-not (Set-BuildShort $s $work)) {
                foreach ($name in $work.Batch) { $s.Built["Linux|$name"] = $false }
                if (Complete-Batch $s $work) { Complete-Build $s $work }
            }
            continue
        }
        $work.Lines.Add($line)
        if ($line -match '^\[(\d+)/(\d+)\]') { Send-BuildProgress $work ([double]$Matches[1]) ([double]$Matches[2]) }
        elseif ($line -match '^==> (Mirroring|Toolchain|Third-party|FFmpeg|Configuring)') { Send-Stage 'Linux' $line.Substring(4) }
    }
    if ($exited) { Stop-LinuxLane $s "UbuntuBuild ended without a result (exit $($linux.Program.ExitCode)): $($linux.Last)" }
}

# Its memory is sampled there, a few times a second, without the cache of files.
function ConvertFrom-LinuxUse($Found) {
    $growth = if ($Found[6]) { [pscustomobject]@{ Name = $Found[6]; Size = [long]$Found[5] * 1MB } }
    [pscustomobject]@{ Peak = $(if ($Found[4]) { [long]$Found[4] * 1MB } else { 0L }); Cpu = [double]$Found[2]; Hit = [int]$Found[3] -gt 0; Left = 0; One = 0L; CpuMost = 0.0; Started = 0; Growth = $growth }
}

# Nothing more comes from there: what ran has no result, and what waits cannot run.
function Stop-LinuxLane($s, [string]$Reason) {
    $linux = $s.Linux
    if ($null -eq $linux -or $linux -is [string] -or $linux.Over) { return }
    $linux.Over = $true
    $linux.Program.Dispose(); $linux.Job.Stop(); $linux.Job.Dispose()
    $left = @($s.Works | Where-Object { $_.Platform -eq 'Linux' -and $_.Kind -ne 'script' -and $_.State -ne 'ended' })
    if (-not $left.Count) { return }
    Stop-LinuxOwned $env:TSR_RUN_OWNER
    foreach ($work in $left) {
        $running = $work.State -eq 'running'
        $null = $s.Active.Remove($work)
        $work.State = 'ended'
        if ($work.Kind -eq 'program') { Send-Lines 'Linux' $work.Entries[0].Target $work.Lines; Complete-Entry $work.Entries[0] (Result $(if ($running) { 'INTERRUPTED' } else { 'BLOCKED' }) $Reason) }
        elseif ($running) { Complete-Build $s $work (Result 'FAIL' $Reason) }
    }
    Complete-Platform $s 'Linux' (Result 'FAIL' $Reason)
}

# --- results

function Send-Lines([string]$Platform, [string]$Name, $Lines) { Send-Begin $Platform $Name; foreach ($line in $Lines) { Show-Line $line } }

function Complete-Build($s, $Work, $Result = $null) {
    Stop-Work $Work
    $null = $s.Active.Remove($Work)
    $Work.State = 'ended'
    if ($Work.Kind -eq 'build') { foreach ($entry in $Work.Entries) { $key = "$($Work.Platform)|$($entry.Target)"; if (-not $s.Built.ContainsKey($key)) { $s.Built[$key] = -not $Result } } }
    $s.BuildSeconds[$Work.Platform] += $Work.Clock.Elapsed.TotalSeconds
    Send-Lines $Work.Platform 'build' $Work.Lines
    $Work.Lines.Clear()
    if ($Result) { $s.Stops["$($Work.Platform)|build"] = $Result }
    Complete-Platform $s $Work.Platform
}

# The build of a platform is over with its last part.
function Complete-Platform($s, [string]$Platform, $Result = $null) {
    if ($s.Stops["$Platform|told"] -or @($s.Works | Where-Object { $_.Platform -eq $Platform -and $_.Kind -in 'prepare', 'build' -and $_.State -ne 'ended' }).Count) { return }
    $s.Stops["$Platform|told"] = $true
    if ($s.Stops["$Platform|build"]) { $Result = $s.Stops["$Platform|build"] }
    $broken = @($s.Pending | Where-Object { $_.Row -eq $Platform -and $s.Built["$Platform|$($_.Target)"] -eq $false } | ForEach-Object { $_.Target } | Sort-Object)
    if ($broken.Count -and (-not $Result -or $Result.State -eq 'BLOCKED')) { $Result = Result 'FAIL' "did not build: $($broken -join ', ')" }
    if (-not $Result) { $Result = Result 'PASS' }
    Send-End $Platform 'build' $Result ([double]$s.BuildSeconds[$Platform])
}

# After a work reached its limit: more of its tier when the budget gave it less, else the next tier. False when there is no more.
function Set-Retry($Work) {
    $most = [long]$script:Tiers[$Work.Tier].Memory
    if (++$Work.Tries -ge 3) { return $false }
    if ($Work.Reserved -gt 0 -and $Work.Reserved -lt $most) {
        $more = [long][Math]::Min(1.25 * $Work.Reserved, [double]($script:Limits.Memory - $script:Limits.Runner))
        if ($more -le $Work.Reserved) { return $false }
        $Work.Least = $more
        $Work.Measured = $false
        Show-Line "It reached the $(Format-Memory $Work.Reserved) the budget gave it and runs again with at least $(Format-Memory $more)."
    } elseif ($Work.Tier -eq 'alone') { return $false }
    else {
        $Work.Tier = if ($Work.Tier -eq 'light') { 'heavy' } else { 'alone' }
        $Work.Expected = $script:Tiers[$Work.Tier].Expected
        $Work.Measured = $false
        Show-Line "It reached its memory limit of $(Format-Memory $most) and runs again with up to $(Format-Memory $script:Tiers[$Work.Tier].Memory)."
    }
    $Work.State = 'waiting'
    $Work.Reserved = 0L
    return $true
}

# A program that ended. One that ran into its memory limit runs again with more.
function Complete-Program($s, $Work, $Result, [double]$Seconds, $Use, [switch]$Shown) {
    Stop-Work $Work
    $null = $s.Active.Remove($Work)
    $entry = $Work.Entries[0]
    if (-not $Shown) { Send-Lines $entry.Platform $entry.Target $Work.Lines }
    $Work.Lines.Clear()
    $over = $Use -and $Use.Hit -and $Result.State -notin 'PASS', 'PARTIAL', 'SKIPPED'
    if ($over) {
        $limit = if ($Work.Reserved) { $Work.Reserved } else { $script:Tiers[$Work.Tier].Memory }
        Save-WorkUse $Work $limit $true
        if (Set-Retry $Work) { Send-Marker 'wait' $entry.Platform, $entry.Target; return }
        $Result.Reason = "$($Result.Reason); it reached its memory limit of $(Format-Memory $limit)"
    }
    $Work.State = 'ended'
    if ($Use) {
        if ($Use.Left) { Show-Line "It left $($Use.Left) process(es) behind; they were ended." }
        if (-not $over) { Save-WorkUse $Work $Use.Peak }
        Send-Use $Work $entry $Use
    }
    Complete-Entry $entry $Result $Seconds
    $s.Ran = $true
    $unbuilt = $Work.Stage -eq 0 -and $s.Built["$($entry.Platform)|$($entry.Target)"] -eq $false
    if (($unbuilt -or $s.Critical -contains $entry.Target) -and $Result.State -in 'FAIL', 'TIMEOUT', 'CRASH') { Stop-Stage $s $entry.Row "$($entry.Target): $($Result.Reason)" }
}

# A first check without which the rest means nothing: of one platform, or a shared one of both.
function Stop-Stage($s, [string]$Row, [string]$Why) {
    $reason = "the first checks stopped the run: $Why"
    foreach ($work in @($s.Works | Where-Object { $_.State -eq 'waiting' -and ($Row -eq 'Shared' -or ($_.Platform -eq $Row -and $_.Kind -ne 'script')) })) { Block-Work $s $work $reason }
    $programs = @($s.Works | Where-Object { $_.Kind -eq 'program' -and $_.Stage -eq 1 })
    if ($programs.Count -and -not @($programs | Where-Object { -not $_.Blocked }).Count) { foreach ($work in @($s.Works | Where-Object { $_.State -eq 'waiting' })) { Block-Work $s $work $reason } }
    foreach ($platform in 'Windows', 'Linux') { if (@($s.Works | Where-Object { $_.Platform -eq $platform -and $_.Kind -eq 'build' }).Count) { Complete-Platform $s $platform (Result 'BLOCKED' $reason) } }
}
function Block-Work($s, $Work, [string]$Reason) {
    if ($Work.Kind -in 'program', 'script') { Block-Entries $Work.Entries $Reason }
    elseif ($Work.Lines.Count) { Send-Lines $Work.Platform 'build' $Work.Lines; $Work.Lines.Clear() }
    $Work.State = 'ended'
    $Work.Blocked = $true
}

function Complete-Script($s, $Work, [bool]$TimedOut) {
    $use = Get-WorkUse $Work
    $code = if ($TimedOut) { -1 } else { $Work.Program.ExitCode }
    $told = @{}
    if ([IO.File]::Exists($Work.Results)) { foreach ($line in [IO.File]::ReadLines($Work.Results)) { try { $one = $line | ConvertFrom-Json; $told[$one.Name] = $one } catch { $null = $_ } } }
    Stop-Work $Work
    $null = $s.Active.Remove($Work)
    $first = $Work.Entries[0]
    Send-Begin $first.Platform $first.Target
    $null = Show-ProgramOutput $Work.Tail.Path
    $over = $use.Hit -and @($Work.Entries | Where-Object { -not $told[$_.Target] -or $told[$_.Target].State -eq 'FAIL' }).Count
    Save-WorkUse $Work $(if ($over) { $Work.Reserved } else { $use.Peak }) $over
    if ($over -and (Set-Retry $Work)) {
        Remove-Item -LiteralPath $Work.Results -Force -ErrorAction SilentlyContinue
        foreach ($entry in $Work.Entries) { Send-Marker 'wait' $entry.Platform, $entry.Target }
        return
    }
    $Work.State = 'ended'
    foreach ($entry in $Work.Entries) {
        $one = $told[$entry.Target]
        if ($entry -ne $first) { Send-Begin $entry.Platform $entry.Target }
        Send-Use $Work $entry $use
        if ($one) { Complete-Entry $entry (Result $one.State "$($one.Reason)" @($one.Notes) $one.Checks $one.Code) ([double]$one.Seconds) }
        elseif ($TimedOut) { Complete-Entry $entry (Result 'TIMEOUT' "no result within $($Work.Limit) s") $Work.Clock.Elapsed.TotalSeconds }
        else { Complete-Entry $entry (Result 'CRASH' "its process ended without a result (exit $code)" @() $null $code) $Work.Clock.Elapsed.TotalSeconds }
        if ($s.Critical -contains $entry.Target -and $entry.State -in 'FAIL', 'TIMEOUT', 'CRASH') { Stop-Stage $s 'Shared' "$($entry.Target): $($entry.Reason)" }
    }
    $s.Ran = $true
}

# --- the loop

function Start-Work($s, $Work, $Grant) {
    $Work.State = 'running'
    $Work.Reserved = $Grant.Memory
    $Work.Jobs = $Grant.Jobs
    $Work.Before = $s.Policy.Available
    $s.Active.Add($Work)
    $s.Short = $null
    $s.Waited = ''
    $s.Told = ''
    Set-Shares $s
    if ($Work.Kind -in 'build', 'prepare') {
        if (-not $Work.Clock) { Send-Marker 'run' $Work.Platform, 'build'; $Work.Clock = New-Object Diagnostics.Stopwatch }
        $Work.Clock.Start()
        Send-Stage $Work.Platform $(if ($Work.Kind -eq 'prepare') { 'Starting UbuntuBuild' } else { 'Compiling' })
        if ($Work.Kind -eq 'build') {
            Initialize-Build $Work
            if (-not $Work.Batch.Count -and -not $Work.Rest -and $Work.Queue.Count) { $Work.Batch = $Work.Queue.Dequeue() }
        }
        $problem = if ($Work.Kind -eq 'prepare') { Start-Linux $s $Work }
                   elseif ($Work.Platform -eq 'Windows') { Start-WindowsBuild $s $Work }
                   else { Send-Order $s "BUILD $($Work.Jobs) $([long]($Work.Reserved / 1MB)) $($Work.Batch -join ' ')" }
        if ($problem) { Skip-Lane $s $Work "$problem" }
        return
    }
    foreach ($entry in $Work.Entries) { Send-Marker 'run' $entry.Platform, $entry.Target }
    if ($Work.Kind -eq 'script') { Start-Script $s $Work; return }
    $name = $Work.Entries[0].Target
    if ($Work.Platform -eq 'Windows') { $result = Start-WindowsProgram $s $Work } else {
        $result = if (-not $s.Built["Linux|$name"]) { Result 'FAIL' 'it did not build; no older program was run' }
        if (-not $result) { $Work.Clock = [Diagnostics.Stopwatch]::StartNew(); $Work.Limit = $s.Seconds + 120; Send-Order $s "RUN $name $([long]($Work.Reserved / 1MB))" }
    }
    if ($result) { Complete-Program $s $Work $result 0 $null }
}

# The platform cannot build here: nothing of it runs.
function Skip-Lane($s, $Work, [string]$Reason) {
    Show-Line "$($Work.Platform) is unavailable: $Reason"
    $null = $s.Active.Remove($Work)
    foreach ($other in @($s.Works | Where-Object { $_.Platform -eq $Work.Platform -and $_.Kind -ne 'script' -and $_.State -ne 'ended' })) { if ($other.Kind -eq 'program') { Block-Entries $other.Entries $Reason }; $other.State = 'ended' }
    if ($Work.Platform -eq 'Linux') { $s.Linux = 'absent' }
    Complete-Platform $s $Work.Platform (Result 'BLOCKED' $Reason)
}

# The first of these that fits. One that nobody has measured, and with -Alone any, may have all there is but the margin.
function Select-Next($s, [object[]]$Ready, [switch]$Alone) {
    foreach ($work in $Ready) {
        $whole = $Alone -or (-not $s.Active.Count -and $work.Kind -ne 'build' -and $work.Tier -ne 'light' -and -not $work.Measured)
        $grant = Get-Grant $work (Get-Room $s $work.Platform -Alone:$whole) (Get-Compilers $s)
        if ($grant) { return [pscustomobject]@{ Work = $work; Grant = $grant } }
    }
}
# Of what is ready the first that fits beside what runs. With nothing running, what fits no share of the budget can have it
# whole, and when that is not enough the run waits for memory and goes on by itself.
function Start-Next($s) {
    for (; ; ) {
        $ready = @($s.Works | Where-Object { $_.State -eq 'waiting' -and (Test-WorkReady $s $_) -and (Test-Slot $s $_) -and (Test-Time $s $_) })
        if (-not $ready.Count) { if (-not $s.Active.Count) { $s.Short = $null }; return }
        foreach ($work in $ready) {
            Resolve-Use $s $work
            $need = (Get-Need $work) + $script:Limits.Runner
            if ($need -gt $script:Limits.Memory) { Block-Work $s $work "it needs $(Format-Memory $need) and a run never takes more than $(Format-Memory $script:Limits.Memory): it has to be made to need less" }
        }
        # What is known of it by now can keep it from running beside what runs.
        $ready = @($ready | Where-Object { $_.State -eq 'waiting' -and (Test-Slot $s $_) })
        if (-not $ready.Count) { if ($s.Active.Count) { return }; continue }
        $next = Select-Next $s $ready
        if (-not $next -and -not $s.Active.Count) { $next = Select-Next $s $ready -Alone }
        if ($next) { Start-Work $s $next.Work $next.Grant; continue }
        if ($s.Active.Count) { return }
        $first = $ready[0]
        $s.Waited = Get-WaitText $s $first
        $key = "$(Get-WorkName $first)|$($s.Policy.Level)"
        if ($s.Told -ne $key) { $s.Told = $key; Show-Line "Waiting for memory: $($s.Waited); most is held by $(Get-MemoryHolders). It goes on by itself; Ctrl+C is safe." }
        if (-not $s.Short) { $s.Short = [Diagnostics.Stopwatch]::StartNew() }
        Send-Stage '' "Waiting for memory for $(Get-WorkName $first)"
        return
    }
}

# A quarter of the processors for both systems together: while both work, each has half of it.
function Set-Shares($s) {
    $there = @($s.Active | Where-Object { $_.Platform -eq 'Linux' -and $_.Kind -ne 'script' }).Count
    $here = $s.Active.Count - $there
    $share = $(if ($there -and $here) { 50 } else { 100 }) / [Math]::Max(1, $here)
    foreach ($work in $s.Active) { if ($work.Job -and $work.Share -ne $share) { $work.Share = $share; $null = $work.Job.LimitCpu($share) } }
    $linux = $s.Linux
    if ($null -eq $linux -or $linux -is [string] -or $linux.Over) { return }
    $all = (Get-ProgramProcessors) * $script:Limits.Programs
    # Without a group, what already runs there keeps its processors: UbuntuBuild then stays at half.
    $cpus = if ($linux.Fixed -or ($there -and $here)) { [Math]::Max(1, [int][Math]::Floor($all / 2)) } else { $all }
    if ($cpus -ne $linux.Cpus) { $linux.Cpus = $cpus; Send-Order $s "CPU $cpus" }
}

function Step-Active($s) {
    foreach ($work in $s.Active.ToArray()) {
        if ($work.State -ne 'running') { continue }
        $late = $work.Limit -and $work.Clock.Elapsed.TotalSeconds -ge $work.Limit
        if ($work.Platform -eq 'Linux') { if ($late) { Stop-LinuxLane $s "UbuntuBuild gave no result for $($work.Entries[0].Target) within $($work.Limit) s" }; continue }
        if ($work.Kind -eq 'build') { if (Step-WindowsBuild $s $work) { Complete-Build $s $work }; continue }
        if (-not $work.Program.HasExited -and -not $late) { Update-Watch $work.Watch $work.Job.Usage() $work.Clock.Elapsed.TotalSeconds; continue }
        $late = -not $work.Program.HasExited
        if ($work.Kind -eq 'script') { Complete-Script $s $work $late; continue }
        $seconds = $work.Clock.Elapsed.TotalSeconds
        $use = Get-WorkUse $work
        $code = if ($late) { -1 } else { $work.Program.ExitCode }
        Stop-Work $work
        Send-Lines 'Windows' $work.Entries[0].Target $work.Lines
        $work.Lines.Clear()
        $lines = Show-ProgramOutput $work.Tail.Path
        Complete-Program $s $work (Get-RunResult ([pscustomobject]@{ Code = $code; TimedOut = $late; Lines = $lines }) $s.Seconds) $seconds $use -Shown
        Remove-Item -LiteralPath $work.Tail.Path -Force -ErrorAction SilentlyContinue
    }
}

function Get-ActiveText($s) {
    @($s.Active | ForEach-Object { if ($_.Kind -in 'build', 'prepare') { "$($_.Platform) build" } else { "$($_.Entries[0].Target)$(if ($_.Entries[0].Row -eq 'Linux') { ' (Linux)' })" } }) -join ' + '
}

# Runs the entries without a result and returns why some were left, or nothing.
function Invoke-Schedule([object[]]$Pending, [int]$Seconds, [string[]]$First = @(), [string[]]$Smoke = @(), [string[]]$Critical = @()) {
    if (-not $Pending.Count) { return '' }
    $folder = Join-Path ([IO.Path]::GetTempPath()) "tsr-run-$PID"
    [void][IO.Directory]::CreateDirectory($folder)
    $s = New-Schedule $Pending $Seconds $First $Smoke $Critical $folder
    $shown = ''
    try {
        for (; ; ) {
            Step-Linux $s
            Step-Active $s
            Update-Resources $s
            if (-not $s.Left) { Start-Next $s }
            Set-Shares $s
            if (-not $s.Active.Count) {
                if ($s.Left -or -not @($s.Works | Where-Object { $_.State -eq 'waiting' }).Count) { break }
                if (-not $s.Short) { $s.Left = "the run reached its $([int]($script:Limits.RunSeconds / 60)) minutes$(if ($s.Waited) { "; it was waiting: $($s.Waited)" })"; break }
            } elseif ((Get-RunSeconds $s) -ge $script:Limits.RunSeconds + $script:Limits.RunGrace) { $s.Left = "the run was stopped after $([int](($script:Limits.RunSeconds + $script:Limits.RunGrace) / 60)) minutes"; break }
            $text = Get-ActiveText $s
            if ($text -and $text -ne $shown -and -not @($s.Active | Where-Object { $_.Kind -in 'build', 'prepare' }).Count) { Send-Stage '' $text }
            $shown = $text
            $waited = @($s.Active | Where-Object { $_.Program }) | Select-Object -First 1
            if ($s.Short) { Start-Sleep -Seconds 2 } elseif ($waited) { $null = $waited.Program.WaitForExit(250) } else { Start-Sleep -Milliseconds 250 }
        }
    } finally { Close-Schedule $s }
    return $s.Left
}

function Close-Schedule($s) {
    # A build that was between two of its parts has no result either.
    foreach ($work in @($s.Works | Where-Object { $_.Kind -in 'prepare', 'build' -and $_.State -ne 'ended' -and $_.Clock })) {
        $s.Stops["$($work.Platform)|build"] = Result 'INTERRUPTED' $(if ($s.Left) { $s.Left } else { 'the run ended before its result' })
        $s.BuildSeconds[$work.Platform] += $work.Clock.Elapsed.TotalSeconds
    }
    foreach ($work in $s.Active.ToArray()) {
        if ($work.Kind -in 'program', 'script') { foreach ($entry in $work.Entries) { if (-not $entry.State) { Complete-Entry $entry (Result 'INTERRUPTED' $(if ($s.Left) { $s.Left } else { 'the run ended before its result' })) $work.Clock.Elapsed.TotalSeconds } } }
        Stop-Work $work
    }
    $linux = $s.Linux
    if ($null -ne $linux -and $linux -isnot [string] -and -not $linux.Over) {
        $linux.Over = $true
        try { Send-Order $s 'END' } catch { $null = $_ }
        $busy = @($s.Active | Where-Object { $_.Platform -eq 'Linux' }).Count -gt 0
        if ($busy -or -not $linux.Program.WaitForExit(20000)) { Stop-LinuxOwned $env:TSR_RUN_OWNER }
        $linux.Program.Dispose(); $linux.Job.Stop(); $linux.Job.Dispose()
    }
    foreach ($platform in 'Windows', 'Linux') { if ($s.Left -and $s.BuildSeconds.ContainsKey($platform)) { foreach ($work in $s.Works) { if ($work.Platform -eq $platform -and $work.Kind -in 'build', 'prepare') { $work.State = 'ended' } }; Complete-Platform $s $platform } }
    Remove-Item -LiteralPath $s.Folder -Recurse -Force -ErrorAction SilentlyContinue
}
