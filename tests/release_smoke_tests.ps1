# The first step of a release run, in seconds and before anything is compiled: what would make the rest of it useless. A problem
# here ends the run; what is only missing on this computer is named and costs the tests that need it. Dot-sourced by tools\test.ps1.
. (Join-Path $PSScriptRoot 'test_inventory_tests.ps1')
. (Join-Path $PSScriptRoot '..\tools\release-inputs.ps1')

$script:SmokeLeastBytes = 6GB
$script:SmokeLeastMemory = 3GB

function Get-ScriptProblems([string[]]$Files) {
    foreach ($file in $Files) {
        $errors = $null
        $null = [Management.Automation.Language.Parser]::ParseFile($file, [ref]$null, [ref]$errors)
        if (@($errors).Count) { "$(Split-Path $file -Leaf) line $($errors[0].Extent.StartLineNumber): $($errors[0].Message)" }
    }
}

# Compiled in memory: nothing is written beside the scripts.
function Get-PythonProblems($Python, [string[]]$Files) {
    $code = 'import sys; bad = 0
for path in sys.argv[1:]:
    try: compile(open(path, ''rb'').read(), path, ''exec'')
    except SyntaxError as e: print(f''problem {path}: {e}''); bad = 1
sys.exit(bad)'
    $run = Invoke-Native { & $Python.Exe @($Python.Args) '-I' '-B' '-c' $code @Files }
    if ($run.Code) { @($run.Lines -match '^problem ') + "Python ended with $($run.Code)" | Select-Object -First 3 }
}

function Get-ResourceProblems([string]$Repo) {
    foreach ($file in 'localization\pt-BR\language.json', 'assets\exit_game\title-labels.bin', 'gpu\deps.txt', 'gpu\angle-runtime.txt', 'packaging\linux\ffmpeg.env', 'tools\_linux_env.sh') {
        $item = Get-Item -LiteralPath (Join-Path $Repo $file) -ErrorAction SilentlyContinue
        if (-not $item -or -not $item.Length) { "$file is missing or empty" }
    }
    foreach ($kind in @('localization\pt-BR\texts', '*.json'), @('localization\pt-BR\visual', '*.pic'), @('launcher\prompts', '*.dcpx')) {
        $files = @(Get-ChildItem -LiteralPath (Join-Path $Repo $kind[0]) -Filter $kind[1] -File -ErrorAction SilentlyContinue)
        if (-not $files.Count -or @($files | Where-Object { -not $_.Length }).Count) { "$($kind[0]) has no $($kind[1]), or an empty one" }
    }
}

function Get-SourceProblems([object[]]$Steps) {
    foreach ($step in $Steps | Where-Object { $_.Target }) {
        $source = Get-TestSourceName $step.Target $script:InventoryCMake
        if (-not $source -or -not (Test-Path -LiteralPath (Join-Path $root "tests\$source"))) { "$($step.Target) has no source" }
    }
}

# What tests need and this computer lacks: their results are SKIPPED or BLOCKED, never PASS.
function Get-MissingInputs($Group) {
    $images = if ($env:TSR_TEST_IMAGES) { $env:TSR_TEST_IMAGES } else { Join-Path $root 'cache\test-images' }
    $missing = @(Get-MissingTestImages $images)
    if ($missing.Count) { "the real boot images of $($missing -join ', ')" }
    if (-not $env:TSR_TEST_PACKAGES -or -not @(Get-ChildItem -LiteralPath $env:TSR_TEST_PACKAGES -Filter '*.pkg' -File -ErrorAction SilentlyContinue).Count) { 'the real packages (TSR_TEST_PACKAGES)' }
    if (-not $env:TSR_TEST_MOD_PACKAGE -or -not (Test-Path -LiteralPath $env:TSR_TEST_MOD_PACKAGE)) { 'the real Russian translation (TSR_TEST_MOD_PACKAGE)' }
    if (-not $env:TSR_TEST_GAMES -or -not @(Get-ChildItem -LiteralPath $env:TSR_TEST_GAMES -Directory -ErrorAction SilentlyContinue).Count) { 'a prepared game (game\prepared)' }
    if (-not (Get-Command node -ErrorAction SilentlyContinue)) { 'Node.js 22 or newer' }
    if (-not (Get-ToolchainStatus 'clang64').Ready) { 'the Windows toolchain (tools\setup.ps1)' }
    $problem = Get-LinuxProblem (Get-WslProgram)
    if ($problem) { $problem }
}

function Get-SpaceProblem([long]$Free, [string]$Drive) {
    if ($Free -lt $script:SmokeLeastBytes) { "only $([Math]::Round($Free / 1GB, 1)) GB free on ${Drive}: the builds and their tests need $($script:SmokeLeastBytes / 1GB) GB" }
}

# $Meminfo is /proc/meminfo; nothing when it does not tell.
function Get-MemoryProblem([string]$Meminfo) {
    if ($Meminfo -match '(?m)^MemAvailable:\s+(\d+) kB' -and [long]$Matches[1] * 1KB -lt $script:SmokeLeastMemory) {
        "UbuntuBuild has only $([Math]::Round([long]$Matches[1] / 1MB, 1)) GB of memory free: its tests need $($script:SmokeLeastMemory / 1GB) GB. Close what else runs in WSL"
    }
}
function Get-LinuxMemory {
    $wsl = Get-WslProgram
    if ($wsl) { (Invoke-Native { & $wsl -d UbuntuBuild --exec /bin/cat /proc/meminfo }).Lines -join "`n" }
}

function Invoke-ReleaseSmoke($Group) {
    . (Join-Path $root 'tools\_coverage.ps1')
    $script:InventoryCMake = [IO.File]::ReadAllText((Join-Path $root 'CMakeLists.txt')) + [IO.File]::ReadAllText((Join-Path $root 'launcher\CMakeLists.txt'))
    $scripts = @(Get-ChildItem -LiteralPath (Join-Path $root 'tools'), (Join-Path $root 'tests') -Filter '*.ps1' -File | ForEach-Object { $_.FullName })
    $python = Get-Python
    $pythons = @(Get-ChildItem -LiteralPath (Join-Path $root 'tools'), (Join-Path $root 'tests'), (Join-Path $root 'scripts') -Filter '*.py' -File -Recurse | ForEach-Object { $_.FullName })
    $drive = [IO.Path]::GetPathRoot($root)
    $problems = @(
        Get-ReleaseGroupProblems $Group $knownSteps $inAnother @(Get-LinuxTargets) @(Get-ExpectedCoverage)
        foreach ($name in @($Group.Smoke) + $Group.Critical + $release020Run101Fixes.Smoke + $release020Run101Fixes.Critical + $release020Run101Fixes.First) { if ($Group.Tests -notcontains $name) { "$name is a first check and not in the group" } }
        Get-SourceProblems $knownSteps
        Get-ScriptProblems $scripts
        if ($python) { Get-PythonProblems $python $pythons }
        Get-ResourceProblems $root
        Get-SpaceProblem (New-Object IO.DriveInfo $drive).AvailableFreeSpace $drive
        Get-MemoryProblem (Get-LinuxMemory)
    )

    # Each kind of problem, made up.
    $work = Join-Path ([IO.Path]::GetTempPath()) ('tsr-smoke-' + [guid]::NewGuid().ToString('n'))
    try {
        [void][IO.Directory]::CreateDirectory($work)
        [IO.File]::WriteAllText((Join-Path $work 'bad.ps1'), 'if ($true) {')
        [IO.File]::WriteAllText((Join-Path $work 'bad.py'), 'def broken(:')
        $made = @(
            (@(Get-ScriptProblems @(Join-Path $work 'bad.ps1')).Count -eq 1)
            (-not $python -or @(Get-PythonProblems $python @(Join-Path $work 'bad.py')).Count -gt 0)
            (@(Get-ResourceProblems $work).Count -eq 9)
            (@(Get-SourceProblems @([pscustomobject]@{ Target = 'tsr-nobody-wrote-this-tests' })).Count -eq 1)
            ((Get-MemoryProblem "MemTotal: 14000000 kB`nMemAvailable: 900000 kB") -and -not (Get-MemoryProblem "MemAvailable:   13000000 kB") -and -not (Get-MemoryProblem ''))
            ((Get-SpaceProblem 1GB 'X:\') -and -not (Get-SpaceProblem 100GB 'X:\'))
        )
        for ($i = 0; $i -lt $made.Count; ++$i) { if (-not $made[$i]) { $problems += "the first checks miss made-up case $($i + 1)" } }
    } finally { Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue }

    $checks = $knownSteps.Count + $scripts.Count + $pythons.Count + $made.Count
    $notes = @(Get-MissingInputs $Group | ForEach-Object { "skipped: $_" })
    if (-not $python) { $notes += 'skipped: Python 3 (tools\setup.ps1)' }
    if ($problems.Count) { return Result 'FAIL' (@($problems | Select-Object -First 5) -join '; ') $notes $checks }
    return Get-PassResult $notes $checks
}
