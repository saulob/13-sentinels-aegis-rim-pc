# Made-up checkouts with the real runner, for its own tests: tests\runner_standin.cs takes the place of ninja, WSL and every test
# program. Nothing is built and no distribution is started. Dot-sourced; the caller has $root.

# Every file the runner is made of, but tools\_common.ps1, which each tree gets with a made-up toolchain.
$script:RunnerFiles = 'test.ps1', '_issue_tests.ps1', '_scheduler.ps1', '_recovery.ps1', '_changed_sources.ps1', '_resources.ps1', '_test_native.cs', '_validation.ps1', '_progress.ps1', '_test_history.ps1',
    '_test_runner.ps1', '_coverage.ps1', '_save_snapshot.ps1', '_linux_env.sh', 'release-inputs.ps1'
$script:LabUtf8 = New-Object Text.UTF8Encoding($false)

function Write-LabText([string]$Path, [string]$Text) { [void][IO.Directory]::CreateDirectory((Split-Path $Path)); [IO.File]::WriteAllText($Path, $Text, $script:LabUtf8) }

# One folder with the stand-in under each of its names. Only Windows PowerShell makes a program out of C#.
function New-StandIns([string]$Folder) {
    [void][IO.Directory]::CreateDirectory($Folder)
    $made = Join-Path $Folder 'ninja.exe'
    $command = "Add-Type -TypeDefinition ([IO.File]::ReadAllText('$((Join-Path $root 'tests\runner_standin.cs').Replace("'", "''"))')) -OutputAssembly '$($made.Replace("'", "''"))' -OutputType ConsoleApplication"
    $null = & (Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe') -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command $command
    if (-not (Test-Path -LiteralPath $made)) { throw 'tests\runner_standin.cs was not compiled' }
    foreach ($name in 'llvm-nm', 'wsl', 'clang') { Copy-Item -LiteralPath $made (Join-Path $Folder "$name.exe") }
    return $Folder
}

# $Change has replacements for one file of the runner each: @{ '_resources.ps1' = @('old', 'new', ...) }.
function New-LabTree([string]$Tree, [string]$StandIns, [string[]]$Programs, [hashtable]$Change = @{}) {
    foreach ($folder in 'tools', 'tests', 'src', 'docs', 'cache', 'data', 'build\cmake\clang64\bin') { [void][IO.Directory]::CreateDirectory((Join-Path $Tree $folder)) }
    foreach ($file in $script:RunnerFiles) { Copy-Item -LiteralPath (Join-Path $root "tools\$file") (Join-Path $Tree 'tools') }
    # What the computer that runs these tests has free is not what they are about: a file of the tree's says it, in GB.
    $memory = 'function Get-FreeMemory { [TsrTest.Machine]::AvailableMemory() }', 'function Get-FreeMemory { $said = 64.0; try { if ($env:FAKE_DATA -and (Test-Path -LiteralPath "$env:FAKE_DATA\free")) { $said = [double]::Parse([IO.File]::ReadAllText("$env:FAKE_DATA\free"), [cultureinfo]::InvariantCulture) } } catch { $null = $_ }; [long]($said * 1GB) }',
        'function Get-CommitHeadroom { [TsrTest.Machine]::AvailableCommit() }', 'function Get-CommitHeadroom { 64GB }'
    # Nor is how fast it is: data\clock has the seconds of the run that went by without waiting for them.
    $clock = 'function Get-RunSeconds($s) { $s.Clock.Elapsed.TotalSeconds }', 'function Get-RunSeconds($s) { $more = 0.0; try { if ($env:FAKE_DATA -and (Test-Path -LiteralPath "$env:FAKE_DATA\clock")) { $more = [double][IO.File]::ReadAllText("$env:FAKE_DATA\clock") } } catch { $null = $_ }; $s.Clock.Elapsed.TotalSeconds + $more }'
    $Change = @{ '_resources.ps1' = @($memory) + @($Change['_resources.ps1'] | Where-Object { $_ }); '_scheduler.ps1' = @($clock) + @($Change['_scheduler.ps1'] | Where-Object { $_ }) }
    foreach ($file in $Change.Keys) {
        $path = Join-Path $Tree "tools\$file"
        $text = [IO.File]::ReadAllText($path)
        for ($i = 0; $i -lt $Change[$file].Count; $i += 2) {
            if (-not $text.Contains($Change[$file][$i])) { throw "$file has no '$($Change[$file][$i])'" }
            $text = $text.Replace($Change[$file][$i], $Change[$file][$i + 1])
        }
        [IO.File]::WriteAllText($path, $text, $script:LabUtf8)
    }
    [IO.File]::WriteAllText((Join-Path $Tree 'tools\_common.ps1'), [IO.File]::ReadAllText((Join-Path $root 'tools\_common.ps1')) + @'

function Get-ToolchainStatus([string]$Name) { @{ Ready = -not $env:FAKE_CONFIG; Bin = $env:FAKE_BIN; Missing = @("$env:FAKE_CONFIG") } }
function Resolve-Toolchain([string]$Requested) { Get-ToolchainStatus 'clang64' }
function Sync-GpuDependencies { }
'@, (New-Object Text.UTF8Encoding($true)))
    Write-LabText (Join-Path $Tree 'CMakeLists.txt') "project(thirteen_sentinels_aegis_rim_pc VERSION 9.8.7 LANGUAGES C CXX)`n"
    foreach ($name in $Programs) { Copy-Item -LiteralPath (Join-Path $StandIns 'ninja.exe') (Join-Path $Tree "build\cmake\clang64\bin\$name.exe") }
    Write-LabGraph $Tree $Programs
}

# Each program is made of tests\NAME.cpp, src\NAME.cpp and src\shared.h, on both platforms.
function Write-LabGraph([string]$Tree, [string[]]$Programs, [string]$Flags = '-O2') {
    $prefix = $Tree.Replace('\', '/')
    $mirror = '/var/lib/ubuntu-build/work/13s/dev'
    Write-LabText (Join-Path $Tree 'src\shared.h') 'shared'
    Write-LabText (Join-Path $Tree 'docs\READ.md') 'words'
    foreach ($name in $Programs) { foreach ($folder in 'tests', 'src') { Write-LabText (Join-Path $Tree "$folder\$name.cpp") "of $name" } }
    foreach ($side in @($prefix, '.exe', 'build\cmake\clang64\build.ninja', 'data\deps.txt', 'data\symbols.txt'), @($mirror, '', 'data\linux.ninja', 'data\linux-deps.txt', 'data\linux-symbols.txt')) {
        $at, $end, $ninja, $deps, $symbols = $side
        Write-LabText (Join-Path $Tree $ninja) ((@(foreach ($name in $Programs) {
            "build ${name}: phony bin/$name$end"
            "build bin/$name${end}: CXX_EXECUTABLE_LINKER__${name}_RelWithDebInfo $name.o a_$name.o"
            '  LINK_FLAGS = -static'
            foreach ($object in @("$name.o", 'tests'), @("a_$name.o", 'src')) { "build $($object[0]): CXX_COMPILER__${name}_RelWithDebInfo $($at.Replace(':', '$:'))/$($object[1])/$name.cpp"; "  FLAGS = $Flags" }
        }) -join "`n") + "`n")
        Write-LabText (Join-Path $Tree $deps) ((@(foreach ($name in $Programs) {
            foreach ($object in @("$name.o", 'tests'), @("a_$name.o", 'src')) { "$($object[0]): #deps 2, deps mtime 1 (VALID)"; "    $at/$($object[1])/$name.cpp"; "    $at/src/shared.h"; '' }
        }) -join "`n") + "`n")
        Write-LabText (Join-Path $Tree $symbols) ((@(foreach ($name in $Programs) { "$name.o: main T 0 0"; "$name.o: work_$name U"; "a_$name.o: work_$name T 0 0" }) -join "`n") + "`n")
    }
}

# What the stand-ins do is in the tree's data folder; nothing of the real computer's files is named.
function Get-LabValues([string]$Tree, [string]$StandIns, [hashtable]$More = @{}) {
    $values = @{
        FAKE_DATA = (Join-Path $Tree 'data'); FAKE_ROOT = $Tree; FAKE_BIN = $StandIns; PATH = "$StandIns;$env:SystemRoot\System32;$env:SystemRoot;$env:SystemRoot\System32\WindowsPowerShell\v1.0"
        FAKE_CONFIG = ''; FAKE_BROKEN = ''; FAKE_LINUX_BROKEN = ''; FAKE_LINUX_FREE = ''; FAKE_LINUX_NEEDS = ''; FAKE_LINUX_USED = ''; FAKE_DISTRO = ''; FAKE_BUILD_MS = ''; FAKE_BUILD_OOM = ''; FAKE_BUILD_FREE = ''; FAKE_LINUX_SHORT = ''; TSR_WSL_BUILD_DIR = ''; TSR_PROGRESS = '0'; TSR_PROGRESS_WIDTH = ''; TSR_TEST_ONLY = ''; TSR_TITLE_PROOF = ''; TSR_PTBR_TITLE_PROOF = ''; TSR_RUN_FOLDER = ''; TSR_STEP_RESULTS = ''
    }
    foreach ($name in 'IMAGES', 'PACKAGES', 'INSTALL', 'MOD_PACKAGE', 'GAMES', 'SAVEDATA', 'LOCALIZATION') { $values["TSR_TEST_$name"] = '' }
    foreach ($key in $More.Keys) { $values[$key] = $More[$key] }
    return $values
}

function Get-LabLines([string]$Tree, [string]$File) { $path = Join-Path $Tree "data\$File"; if (Test-Path -LiteralPath $path) { [IO.File]::ReadAllLines($path) } }

# "platform-name" of each program that ran, in the order of their ends.
function Get-LabRuns([string]$Tree) { @(Get-LabLines $Tree 'events.txt' | Where-Object { $_ -match '^- (\w+) (.+)$' -and $Matches[2] -ne 'build' } | ForEach-Object { $null = $_ -match '^- (\w+) (.+)$'; "$($Matches[1])-$($Matches[2])" }) }

# The most of what $Of matches that ran at the same time.
function Get-LabMost([string]$Tree, [string]$Of = '.') {
    $now = $most = 0
    foreach ($line in Get-LabLines $Tree 'events.txt') { if ($line.Substring(2) -match $Of) { if ($line[0] -eq '+') { $now++; $most = [Math]::Max($most, $now) } else { $now-- } } }
    return $most
}
function Clear-LabData([string]$Tree) { foreach ($file in 'events.txt', 'calls.txt', 'oom', 'shorted', 'clock') { Remove-Item -LiteralPath (Join-Path $Tree "data\$file") -Force -ErrorAction SilentlyContinue } }
