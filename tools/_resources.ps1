# What a run of tools\test.ps1 may take of this computer, on Windows and in UbuntuBuild together, and how it is held to that.
# Always in force, whatever is asked for. Works in Windows PowerShell 5.1 and PowerShell 7.

$script:Limits = @{
    CompileJobs = 4; Programs = 2; Heavy = 1 # a build counts as the heavy one
    Cpu = 0.25               # of all processors, for everything together
    Memory = 12GB            # the most of everything together, on both systems
    Runner = 256MB           # of it, for the runner's own processes
    KeepShare = 0.2; KeepLeast = 1GB # of what is available, left to everything else
    KeepFreeLinux = 1GB
    Rise = 1GB; RiseSeconds = 20     # how far past a level, and for how long, before going up to it
    SampleSeconds = 2
    StopFree = 384MB; StopCommit = 768MB # below either, running work is ended and started again later
    RunSeconds = 3600        # nothing starts that would not end by then
    RunGrace = 300           # for what takes longer than it used to
    ScriptSeconds = 1800     # one script, or the translation's tools over nine versions
}
# From how much available memory each level holds, and the most it lets a run have.
$script:Levels = @(
    @{ From = 0; Compilers = 1; Programs = 1; Mix = $false; Budget = 1.5GB }
    @{ From = 6GB; Compilers = 1; Programs = 1; Mix = $false; Budget = 3GB }
    @{ From = 10GB; Compilers = 2; Programs = 1; Mix = $false; Budget = 6GB }
    @{ From = 16GB; Compilers = 3; Programs = 2; Mix = $false; Budget = 8GB } # two only when both are light
    @{ From = 24GB; Compilers = 4; Programs = 2; Mix = $true; Budget = 12GB }
)
# What one program may commit at most, and what is expected of one nobody has measured: more than all but one measured so far.
# One that needs more goes up a step.
$script:Tiers = [ordered]@{ light = @{ Memory = 4GB; Expected = 768MB }; heavy = @{ Memory = 8GB; Expected = 2GB }; alone = @{ Memory = 12GB; Expected = 8GB } }
# What a build takes: the base and one share for each compiler.
$script:Build = @{ Base = 768MB; Each = 1GB; Batch = 8 }

# Compiled once for each PowerShell and content of the source: a run loads it in every process it starts.
function Import-TestNative {
    if ('TsrTest.Job' -as [type]) { return }
    $source = [IO.File]::ReadAllText((Join-Path $PSScriptRoot '_test_native.cs'))
    $sha = [Security.Cryptography.SHA256]::Create()
    try { $name = [BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($source)), 0, 8).Replace('-', '') } finally { $sha.Dispose() }
    $library = Join-Path ([IO.Path]::GetTempPath()) "tsr-test-native-$name-$($PSVersionTable.PSVersion.Major).$($PSVersionTable.PSVersion.Minor).dll"
    if (-not [IO.File]::Exists($library)) {
        $made = "$library.$PID"
        try { Add-Type -TypeDefinition $source -OutputAssembly $made -ErrorAction Stop; [IO.File]::Move($made, $library) } catch { $null = $_ }
    }
    try { Add-Type -Path $library -ErrorAction Stop } catch { Add-Type -TypeDefinition $source }
}

# In gigabytes, the same in every language of Windows.
function Format-Memory([double]$Bytes) { ($Bytes / 1GB).ToString('0.0', [cultureinfo]::InvariantCulture) + ' GB' }

function Get-FreeMemory { [TsrTest.Machine]::AvailableMemory() }
function Get-CommitHeadroom { [TsrTest.Machine]::AvailableCommit() }
function Get-CompileJobs { [Math]::Min($script:Limits.CompileJobs, [Environment]::ProcessorCount) }
# Processors for one of the two things that can run beside each other.
function Get-ProgramProcessors { [Math]::Max(1, [int][Math]::Floor($script:Limits.Cpu * [Environment]::ProcessorCount / $script:Limits.Programs)) }

# --- what a run may do with the memory there is

function Get-Level([long]$Available) {
    $level = 0
    for ($i = 1; $i -lt $script:Levels.Count; $i++) { if ($Available -ge $script:Levels[$i].From) { $level = $i } }
    return $level
}
function Get-Budget([int]$Level, [long]$Available) { [long][Math]::Min([double]$script:Levels[$Level].Budget, [double](Get-WholeBudget $Available)) }
# What one thing running by itself may have: all but the margin.
function Get-WholeBudget([long]$Available) {
    $margin = [Math]::Max([double]$script:Limits.KeepLeast, $script:Limits.KeepShare * $Available)
    [long][Math]::Max(0.0, [Math]::Min([double]$script:Limits.Memory, $Available - $margin))
}
# How much has to be available for that to be enough.
function Get-Wanted([double]$Need) {
    $whole = $Need + $script:Limits.Runner
    [Math]::Max($whole + $script:Limits.KeepLeast, $whole / (1 - $script:Limits.KeepShare))
}
function New-Policy { [pscustomobject]@{ Level = -1; Since = -1.0; Available = 0L; Budget = 0L; At = -1000.0 } }
# Down at once; up one level at a time, once the memory has stayed clear of the next one.
function Update-Policy($Policy, [long]$Available, [double]$Now) {
    $seen = Get-Level $Available
    if ($Policy.Level -lt 0 -or $seen -lt $Policy.Level) { $Policy.Level = $seen; $Policy.Since = -1.0 }
    elseif ($seen -gt $Policy.Level -and $Available -ge $script:Levels[$Policy.Level + 1].From + $script:Limits.Rise) {
        if ($Policy.Since -lt 0) { $Policy.Since = $Now }
        elseif ($Now - $Policy.Since -ge $script:Limits.RiseSeconds) { $Policy.Level++; $Policy.Since = -1.0 }
    } else { $Policy.Since = -1.0 }
    $Policy.Available = $Available
    $Policy.Budget = Get-Budget $Policy.Level $Available
}
function Get-PolicyText($Policy) {
    $level = $script:Levels[$Policy.Level]
    $tests = if ($level.Programs -lt 2) { 'one test at a time' } elseif ($level.Mix) { 'two tests, one of them heavy' } else { 'two light tests or one heavy' }
    "up to $([Math]::Min($level.Compilers, (Get-CompileJobs))) compiler(s), $tests, budget $(Format-Memory $Policy.Budget)"
}
# The least this work can start with.
function Get-Need($Work) {
    if ($Work.Kind -eq 'build') { return [long][Math]::Max([double]($script:Build.Base + $script:Build.Each), [double]$Work.Least) }
    $expected = if ($Work.Measured) { $Work.Expected } else { [Math]::Min([double]$Work.Expected, [double]$script:Tiers[$Work.Tier].Memory) }
    return [long][Math]::Max([double]$expected, [double]$Work.Least)
}
# What a work gets of this room: its memory limit and, for a build, its compilers. Nothing when it does not fit.
function Get-Grant($Work, [long]$Room, [int]$Compilers) {
    $need = Get-Need $Work
    if ($need -gt $Room) { return }
    $most = [double]$script:Tiers[$Work.Tier].Memory
    if ($Work.Kind -eq 'build') {
        for ($jobs = [Math]::Max(1, [Math]::Min($Compilers, $Work.MostJobs)); $jobs -gt 1; $jobs--) { if ($script:Build.Base + $jobs * $script:Build.Each -le $Room) { break } }
        $wish = 2.0 * [Math]::Max([double]($script:Build.Base + $jobs * $script:Build.Each), [double]$need)
    } else {
        $jobs = 0
        $wish = if ($Work.Measured) { [Math]::Max([double]1GB, 1.5 * $need) } else { $most }
    }
    [pscustomobject]@{ Jobs = [int]$jobs; Memory = [long][Math]::Max([double]$need, [Math]::Min([double]$Room, [Math]::Min($most, $wish))) }
}

# Whoever has most of the memory, for a run that has to wait for it.
function Get-MemoryHolders([int]$Most = 3) {
    $all = @(Get-Process -ErrorAction SilentlyContinue | Group-Object ProcessName | ForEach-Object { [pscustomobject]@{ Name = $_.Name; Size = ($_.Group | Measure-Object -Property WorkingSet64 -Sum).Sum } })
    (@($all | Sort-Object Size -Descending | Select-Object -First $Most | ForEach-Object { "$($_.Name) $(Format-Memory $_.Size)" }) -join ', ')
}

function New-LimitedJob([long]$Memory, [double]$CpuPercent, [ref]$Told) {
    $job = New-Object TsrTest.Job
    $job.Limit($Memory)
    $Told.Value = $job.LimitCpu($CpuPercent)
    return $job
}

# Everything a run starts on Windows is in this job, also what a program leaves behind, and ends with it: by the end of the run,
# Ctrl+C or a closed terminal.
function New-RunJob([ref]$Told) { New-LimitedJob $script:Limits.Memory (100 * $script:Limits.Cpu) $Told }
# Inside that job a share is a part of the job's own.
function New-ProgramJob([long]$Memory = $script:Tiers.light.Memory) {
    $told = $false
    New-LimitedJob $Memory (100 / $script:Limits.Programs) ([ref]$told)
}

function Get-LimitText([bool]$CpuHeld) {
    "$(Get-CompileJobs) compilers, $($script:Limits.Programs) programs, $($script:Limits.Heavy) heavy; processors $([int](100 * $script:Limits.Cpu))% ($(if ($CpuHeld) { 'enforced' } else { 'not enforced here: priority only' })); " +
    "memory $($script:Limits.Memory / 1GB) GB (enforced) at most, on both systems together; below normal priority; fewer and less when less memory is available"
}
