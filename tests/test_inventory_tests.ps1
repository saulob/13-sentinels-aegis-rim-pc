# What a group of tools\test.ps1 consists of, read from the sources: numbered scenarios, counterproofs, programs, platforms and
# the real files each reads. A number used twice, a function nothing calls or a program nobody runs fails.

$script:InventoryKept = '1-145,161-217,224-228,801-818,821-829,831-917' # numbers of earlier versions of this group; none may go

function Get-NumbersOf([string]$Ranges) {
    foreach ($range in $Ranges -split ',') {
        $ends = @($range -split '-')
        [int]$ends[0]..[int]$ends[-1]
    }
}

function Read-TestSource([string]$Name) { [IO.File]::ReadAllText((Join-Path $root "tests\$Name")) }

# The file with a program's main: the first in CMake, or the one of its name.
function Get-TestSourceName([string]$Target, [string]$CMake) {
    if ($CMake -match "(?:tsr_add_test|add_executable)\($([regex]::Escape($Target))\s+(?:EXCLUDE_FROM_ALL\s+)?(?:\.\./)?tests/(\S+?\.c(?:pp)?)\b") { return $Matches[1] }
    foreach ($end in '.cpp', '.c') {
        $name = $Target.Substring(4).Replace('-', '_') + $end
        if (Test-Path -LiteralPath (Join-Path $root "tests\$name")) { return $name }
    }
}

# Every test source a program is made of.
function Get-CompiledTests([string]$Target, [string]$CMake) {
    Get-TestSourceName $Target $CMake
    $call = [regex]::Match($CMake, "(?:tsr_add_test|add_executable)\($([regex]::Escape($Target))\s[^)]*\)").Value
    foreach ($match in [regex]::Matches($call, '(?<=[\s/])tests/([\w/]+\.c(?:pp)?)\b')) { $match.Groups[1].Value }
}

# A program's own file and the headers of tests\ it includes, directly or not.
function Get-IncludedTests([string]$Name) {
    $all = New-Object Collections.Generic.List[string]
    $open = New-Object Collections.Generic.Queue[string]
    $open.Enqueue($Name)
    while ($open.Count) {
        $file = $open.Dequeue()
        if ($all.Contains($file)) { continue }
        $all.Add($file)
        foreach ($match in [regex]::Matches((Read-TestSource $file), '(?m)^#include "([\w./]+)"')) {
            $header = $match.Groups[1].Value
            if (Test-Path -LiteralPath (Join-Path $root "tests\$header") -PathType Leaf) { $open.Enqueue($header) }
        }
    }
    return $all.ToArray()
}

function Read-TestProgram([string]$Target, [string]$File, [string]$Text, [string]$Included) {
    $rows = [regex]::Matches($Text, '(?m)^\s*\{\s*(\d+), "((?:[^"\\]|\\.)*)"')
    $numbers = @($rows | ForEach-Object { [int]$_.Groups[1].Value })
    $against = @($rows | Where-Object { $File -match 'counterproof' -or $_.Groups[2].Value -match 'counterproof' })
    $main = [regex]::Match($Text, '(?ms)^int main\(.*\z').Value
    $defined = @([regex]::Matches($Text, '(?m)^(?:static )?void ([A-Z]\w+|test_\w+)\((?:void)?\) \{\r?$') | ForEach-Object { $_.Groups[1].Value } | Where-Object { $_ -ne 'main' } | Select-Object -Unique)
    [pscustomobject]@{
        Target = $Target; File = $File; Numbers = $numbers; Against = $against.Count
        Plain = $(if ($numbers.Count) { 0 } else { [regex]::Matches($main, '(?m)^\s+(?!setvbuf|printf)\w+\([^;]*\);').Count })
        Uncalled = @($defined | Where-Object { [regex]::Matches($Text, "\b$_\b").Count -lt 2 })
        Reads = @([regex]::Matches($Included, 'TSR_TEST_(IMAGES|GAMES|PACKAGES|SAVEDATA)\b') | ForEach-Object { $_.Groups[1].Value.ToLowerInvariant() } | Select-Object -Unique | Sort-Object)
    }
}

function Get-InventoryProblems([object[]]$Programs, [int[]]$Kept) {
    $seen = @{}
    foreach ($program in $Programs) {
        foreach ($number in $program.Numbers) {
            if ($seen.ContainsKey($number)) { "scenario $number is in $($seen[$number]) and $($program.File)" }
            $seen[$number] = $program.File
        }
        foreach ($name in $program.Uncalled) { "$($program.File): nothing calls $name" }
        if (-not $program.Numbers.Count -and -not $program.Plain) { "$($program.File): no scenario found" }
    }
    $gone = @($Kept | Where-Object { -not $seen.ContainsKey($_) })
    if ($gone.Count) { "scenarios that are gone: $($gone -join ', ')" }
}

function Get-GroupInventory($Group, [object[]]$Steps) {
    $cmake = [IO.File]::ReadAllText((Join-Path $root 'CMakeLists.txt')) + [IO.File]::ReadAllText((Join-Path $root 'launcher\CMakeLists.txt'))
    $build = [IO.File]::ReadAllText((Join-Path $root 'tools\build.sh'))
    $linux = @([regex]::Match($build, '(?ms)^linux_tests=\((.*?)^\)').Groups[1].Value -split '\s+' | Where-Object { $_ })
    $problems = New-Object Collections.Generic.List[string]
    $targets = @($Group.Tests | Where-Object { $_ -like 'tsr-*' })
    $programs = foreach ($target in $targets) {
        $file = Get-TestSourceName $target $cmake
        if (-not $file) { $problems.Add("${target}: no source"); continue }
        if ($cmake -notmatch "\b$([regex]::Escape($target))\b") { $problems.Add("$target is not built") }
        if ($linux -notcontains $target) { $problems.Add("$target does not run on Linux") }
        $included = @(Get-IncludedTests $file | ForEach-Object { Read-TestSource $_ }) -join "`n"
        Read-TestProgram $target $file (Read-TestSource $file) $included
    }
    foreach ($name in $Group.Tests) { if (@($Steps | Where-Object { $_.Name -eq $name }).Count -ne 1) { $problems.Add("$name is not one step of the runner") } }
    foreach ($name in $Group.First) { if ($Group.Tests -notcontains $name) { $problems.Add("$name is to start first and is not in the group") } }
    if (@($Group.Tests | Group-Object | Where-Object { $_.Count -gt 1 }).Count) { $problems.Add('a test is twice in the group') }
    # Of every group: a test program in tests\ that no step runs.
    $run = @($Steps | Where-Object { $_.Target } | ForEach-Object { Get-CompiledTests $_.Target $cmake })
    foreach ($file in Get-ChildItem -LiteralPath (Join-Path $root 'tests') -File | Where-Object { $_.Name -match '_(tests|counterproofs)\.c(pp)?$' }) {
        if ($run -notcontains $file.Name) { $problems.Add("nothing runs tests\$($file.Name)") }
    }
    foreach ($problem in Get-InventoryProblems @($programs) @(Get-NumbersOf $script:InventoryKept)) { $problems.Add($problem) }
    [pscustomobject]@{ Programs = @($programs); Problems = $problems.ToArray(); Shared = @($Group.Tests | Where-Object { $_ -notlike 'tsr-*' }) }
}

function Invoke-TestInventory($Group, [object[]]$Steps) {
    $inventory = Get-GroupInventory $Group $Steps
    $failed = New-Object Collections.Generic.List[string]
    foreach ($problem in $inventory.Problems) { $failed.Add($problem) }

    # Each kind of problem, made up.
    $good = Read-TestProgram 'tsr-x' 'x_tests.cpp' "void Runs() {`n}`nconstexpr Scenario k[] = {`n    {1, `"one`", Runs},`n    {2, `"counterproof: two`", Runs},`n};`nint main() {`n}`n" 'getenv("TSR_TEST_IMAGES")'
    $lonely = Read-TestProgram 'tsr-y' 'y_tests.cpp' "void Runs() {`n}`nvoid Forgotten() {`n}`nconstexpr Scenario k[] = {`n    {2, `"two`", Runs},`n};`nint main() {`n}`n" ''
    $empty = Read-TestProgram 'tsr-z' 'z_tests.cpp' "int main() {`n}`n" ''
    $plain = Read-TestProgram 'tsr-w' 'w_tests.c' "static void test_a(void) {`n}`nint main(void) {`n    test_a();`n    return 0;`n}`n" ''
    $made = @(
        ($good.Numbers.Count -eq 2 -and $good.Against -eq 1 -and "$($good.Reads)" -eq 'images')
        (@(Get-InventoryProblems @($good, $plain) @(1, 2)).Count -eq 0 -and $plain.Plain -eq 1)
        ("$(Get-InventoryProblems @($good, $lonely) @(1, 2))" -match 'scenario 2 is in x_tests\.cpp and y_tests\.cpp.*nothing calls Forgotten')
        ("$(Get-InventoryProblems @($empty) @())" -match 'no scenario found')
        ("$(Get-InventoryProblems @($good) @(1, 2, 3))" -match 'gone: 3')
        ("$(Get-NumbersOf '1-3,7')" -eq '1 2 3 7')
        ("$(Get-CompiledTests 'tsr-x' "tsr_add_test(tsr-x tests/x_scenarios.cpp tests/x_tests.c)`ntsr_add_test(tsr-y tests/y_tests.c)")" -eq 'x_scenarios.cpp x_scenarios.cpp x_tests.c')
    )
    for ($i = 0; $i -lt $made.Count; ++$i) { if (-not $made[$i]) { $failed.Add("the inventory misses made-up case $($i + 1)") } }

    $scenarios = 0; $against = 0; $plain = 0
    $notes = foreach ($program in $inventory.Programs) {
        $scenarios += $program.Numbers.Count; $against += $program.Against; $plain += $program.Plain
        $size = if ($program.Numbers.Count) { "$($program.Numbers.Count) scenarios, $($program.Against) of them counterproofs" } else { "$($program.Plain) functions without numbers" }
        "note: $($program.Target): $size; Windows and Linux; real files: $(if ($program.Reads.Count) { $program.Reads -join ', ' } else { 'none' })"
    }
    $new = @($inventory.Programs | ForEach-Object { $_.Numbers } | Where-Object { @(Get-NumbersOf $script:InventoryKept) -notcontains $_ }).Count
    $notes = @("note: inventory: $($inventory.Programs.Count) programs on each platform, $($inventory.Shared.Count) shared steps ($($inventory.Shared -join ', ')); $scenarios numbered scenarios ($new new), $against of them counterproofs; $plain functions without numbers") + @($notes)
    $checks = $inventory.Programs.Count + $made.Count
    if ($failed.Count) { return Result 'FAIL' ($failed -join '; ') $notes $checks }
    return Result 'PASS' '' $notes $checks
}

function Get-LinuxTargets {
    @([regex]::Match([IO.File]::ReadAllText((Join-Path $root 'tools\build.sh')), '(?ms)^linux_tests=\((.*?)^\)').Groups[1].Value -split '\s+' | Where-Object { $_ })
}

# The file whose output has a program's lines of the matrix; a step's is its script.
function Get-PrintingSource([string]$Program) {
    if ($Program -eq 'imports') { return [IO.File]::ReadAllText((Join-Path $root 'scripts\import_coverage.py')) }
    $files = @(Get-TestSourceName $Program $script:InventoryCMake) + "$($Program.Substring(4).Replace('-', '_')).c" # text_watch_tests.c is beside its scenarios
    @($files | Select-Object -Unique | Where-Object { Test-Path -LiteralPath (Join-Path $root "tests\$_") } | ForEach-Object { Read-TestSource $_ }) -join "`n"
}
# A line both platforms owe, behind a condition only one of them meets.
function Test-OnePlatformOnly([string]$Source, [string]$Start) {
    $words = [regex]::Escape("coverage: $Start")
    return $Source -match "(?m)^\s*if \((?:kStubs|kOnWindows|kWindows|kOnLinux|kDirect3D)\b[^;{]*$words" -or $Source -match "(?m)^#if[^\r\n]*(?:_WIN32|__linux__)[^\r\n]*\r?\n(?:(?!#endif|#else)[^\n]*\n)*[^\n]*$words"
}

# What a group of everything misses: a step neither in it nor inside another, a program on the wrong platform, a matrix row nobody prints.
function Get-ReleaseGroupProblems($Group, [object[]]$Steps, [string[]]$InAnother, [string[]]$Linux, [object[]]$Expected) {
    $names = @($Steps | ForEach-Object { $_.Name })
    foreach ($name in $names) { if ($Group.Tests -notcontains $name -and $InAnother -notcontains $name) { "$name is left out" } }
    foreach ($twice in $Group.Tests | Group-Object | Where-Object { $_.Count -gt 1 }) { "$($twice.Name) is twice in the group" }
    foreach ($name in @($Group.First) + $InAnother) { if ($names -notcontains $name) { "$name is no step" } }
    foreach ($step in $Steps | Where-Object { $_.Target }) {
        if (($Linux -contains $step.Name) -ne ($Group.LinuxTests -contains $step.Name)) { "$($step.Name) is on the wrong side of what runs in UbuntuBuild" }
    }
    $sources = @{}
    foreach ($row in $Expected) {
        if ($Group.Tests -notcontains $row.Program) { "$($row.Program) is not in the group"; continue }
        if (-not $sources.ContainsKey($row.Program)) {
            $sources[$row.Program] = Get-PrintingSource $row.Program
        }
        $start = ($row.Feature -split '(?<=: |, | in place of |^Official |^Shaders for )')[0].TrimEnd()
        if (-not $sources[$row.Program].Contains("coverage: $start")) { "$($row.Program) never prints: $($row.Feature)" }
        if ($row.Platforms.Count -gt 1 -and (Test-OnePlatformOnly $sources[$row.Program] $start)) { "$($row.Program) prints it on one platform only: $($row.Feature)" }
    }
}

function Invoke-ReleaseGroupTests {
    . (Join-Path $root 'tools\_coverage.ps1')
    $script:InventoryCMake = [IO.File]::ReadAllText((Join-Path $root 'CMakeLists.txt')) + [IO.File]::ReadAllText((Join-Path $root 'launcher\CMakeLists.txt'))
    $linux = @(Get-LinuxTargets)
    $expected = @(Get-ExpectedCoverage)
    $failed = New-Object Collections.Generic.List[string]
    foreach ($problem in Get-ReleaseGroupProblems $release020Final $knownSteps $inAnother $linux $expected) { $failed.Add($problem) }

    $copy = { [pscustomobject]@{ Tests = @($release020Final.Tests); LinuxTests = @($release020Final.LinuxTests); First = @($release020Final.First) } }
    $left = & $copy; $left.Tests = @($left.Tests | Where-Object { $_ -ne 'tsr-cheats-tests' })
    $twice = & $copy; $twice.Tests += 'tsr-cheats-tests'
    $side = & $copy; $side.LinuxTests += 'tsr-log-tests'
    $silent = @([pscustomobject]@{ Program = 'tsr-cheats-tests'; Feature = 'Nobody says this: one'; Platforms = @('Windows') })
    $made = @(
        ("$(Get-ReleaseGroupProblems $left $knownSteps $inAnother $linux $expected)" -match 'tsr-cheats-tests is left out')
        ("$(Get-ReleaseGroupProblems $twice $knownSteps $inAnother $linux $expected)" -match 'tsr-cheats-tests is twice')
        ("$(Get-ReleaseGroupProblems $side $knownSteps $inAnother $linux $expected)" -match 'tsr-log-tests is on the wrong side')
        ("$(Get-ReleaseGroupProblems $release020Final $knownSteps $inAnother $linux $silent)" -match 'never prints: Nobody')
        ((Test-OnePlatformOnly "    if (kStubs) std::printf(`"coverage: One | x`");" 'One') -and (Test-OnePlatformOnly "#ifdef _WIN32`n    puts(`"coverage: One | x`");`n#endif`n" 'One'))
        (-not (Test-OnePlatformOnly "#ifdef _WIN32`n    a();`n#endif`n    std::printf(`"coverage: One | x`");" 'One'))
    )
    for ($i = 0; $i -lt $made.Count; ++$i) { if (-not $made[$i]) { $failed.Add("the check misses made-up case $($i + 1)") } }
    $checks = $release020Final.Tests.Count + $expected.Count + $made.Count
    if ($failed.Count) { return Result 'FAIL' ($failed -join '; ') @() $checks }
    return Result 'PASS' '' @("note: $($release020Final.Tests.Count) steps, $($release020Final.LinuxTests.Count) of them also asked of UbuntuBuild; $($inAnother.Count) run inside another; $($expected.Count) rows of the matrix") $checks
}
