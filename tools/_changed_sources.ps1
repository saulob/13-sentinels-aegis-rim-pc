# Which files changed since an earlier run and which tests they reach: a result is only as good as what it was made of.
# Dot-sourced by tools\_recovery.ps1 and tools\_issue_tests.ps1. Works in Windows PowerShell 5.1 and PowerShell 7.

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

# "SIZE TIME SHA256 PATH" of the same files.
function Get-SourceList([string]$Repo) {
    $lines = @(Get-MirroredFiles $Repo)
    $paths = [string[]]@($lines | ForEach-Object { ($_ -split ' ', 3)[2] })
    $hashes = [TsrTest.Hashes]::OfFiles($Repo, $paths)
    for ($i = 0; $i -lt $lines.Count; $i++) { "$($lines[$i].Substring(0, $lines[$i].Length - $paths[$i].Length))$($hashes[$i])" }
}

# Runs before this one had no SHA-256 in their lists.
function ConvertFrom-SourceList([string[]]$Lines) {
    $files = @{}
    foreach ($line in $Lines) {
        if ($line -match '^(\d+ \d+) (?:([0-9a-f]{64}) )?(.+)$') { $files[$Matches[3]] = [pscustomobject]@{ Stamp = $Matches[1]; Hash = "$($Matches[2])" } }
    }
    return $files
}

# What editors and Git write beside the sources of a dependency; no test is made of it.
$script:NotSource = '(^|/)\.(git|vs)/|(^|/)obj/(Debug|Release)/'

# Files that are new, gone or of other contents; without both contents, of another size or time.
function Get-ChangedSources([hashtable]$Then, [hashtable]$Now) {
    $changed = @(foreach ($path in $Now.Keys) {
        $was, $is = $Then[$path], $Now[$path]
        if (-not $was) { $path } elseif ($was.Hash -and $is.Hash) { if ($was.Hash -ne $is.Hash) { $path } } elseif ($was.Stamp -ne $is.Stamp) { $path }
    }) + @($Then.Keys | Where-Object { -not $Now.ContainsKey($_) })
    return @($changed | Where-Object { $_ -notmatch $script:NotSource } | Sort-Object)
}

# --- what each program is made of

# Of each target the repository's files in it (Files) and how it is compiled and linked (Recipes); nothing when it cannot be told.
function Read-BuildGraph([string]$Repo, [string[]]$Targets, [string]$NinjaFile, [string]$Deps, [scriptblock]$ReadSymbols) {
    $graph = New-Object TsrTest.BuildGraph $Repo
    foreach ($part in @($NinjaFile, 'ReadNinja'), @($Deps, 'ReadDeps')) {
        $reader = New-Object IO.StreamReader $part[0]
        try { $graph.($part[1])($reader) } finally { $reader.Dispose() }
    }
    $reader = New-Object IO.StreamReader (& $ReadSymbols $graph.SymbolFiles($Targets))
    try { $graph.ReadSymbols($reader) } finally { $reader.Dispose() }
    $files, $recipes = @{}, @{}
    foreach ($target in $Targets) {
        $recipe = ''
        $of = $graph.FilesOf($target, [ref]$recipe)
        if ($null -ne $of) { $files[$target] = New-Object 'Collections.Generic.HashSet[string]' (, [string[]]$of); $recipes[$target] = $recipe }
    }
    return [pscustomobject]@{ Files = $files; Recipes = $recipes }
}

function Get-WindowsGraph([string]$Repo, [string[]]$Targets, [string]$Folder) {
    $build = Join-Path $Repo 'build\cmake\clang64'
    $toolchain = Get-ToolchainStatus 'clang64'
    if (-not $toolchain.Ready -or -not [IO.File]::Exists((Join-Path $build 'build.ninja'))) { return }
    $run = {
        param([string]$Program, [string]$Arguments, [string]$Output)
        $done = Invoke-ToFile (Join-Path $toolchain.Bin $Program) $Arguments $Output $build
        if ($done) { throw "$Program ended with $done" }
    }
    try {
        # Its rules have to be those of today's CMakeLists.txt.
        & $run 'ninja.exe' 'build.ninja' (Join-Path $Folder 'configure.txt')
        & $run 'ninja.exe' '--quiet -t deps' (Join-Path $Folder 'deps.txt')
        return Read-BuildGraph $Repo $Targets (Join-Path $build 'build.ninja') (Join-Path $Folder 'deps.txt') {
            param($files)
            $list = Join-Path $Folder 'symbols.rsp'
            [IO.File]::WriteAllLines($list, [string[]]@($files | ForEach-Object { "`"$($_.Replace('\', '/'))`"" }))
            & $run 'llvm-nm.exe' "-A -P -g `"@$list`"" (Join-Path $Folder 'symbols.txt')
            Join-Path $Folder 'symbols.txt'
        }
    } catch { Show-Line "What the Windows programs are made of could not be read: $($_.Exception.Message)" }
}

# UbuntuBuild compiles in its own mirror, with other sources and conditions than Windows.
function Get-LinuxGraph([string[]]$Targets, [string]$Folder, [string]$Wsl) {
    if (-not $Wsl) { return }
    $mirror = if ($env:TSR_WSL_BUILD_DIR) { $env:TSR_WSL_BUILD_DIR } else { '/var/lib/ubuntu-build/work/13s/dev' }
    # A write for each line takes minutes on the Windows drive.
    $script = 'cd "$1/build/cmake/linux" || exit 9; set -o pipefail; blocks() { dd bs=4M iflag=fullblock status=none of="$1"; }; if [ -z "$3" ]; then cp build.ninja "$2/linux.ninja" && ninja -t deps | blocks "$2/linux-deps.txt" || exit 8; else nm=$(ls /usr/lib/llvm-*/bin/llvm-nm | tail -n 1); "$nm" -A -P -g "@$3" 2>/dev/null | blocks "$2/linux-symbols.txt"; fi; exit 0'
    try {
        $there = ConvertTo-LinuxPath $Wsl $Folder
        $run = { param([string]$List) Invoke-ToFile $Wsl (ConvertTo-ArgumentString @('-d', 'UbuntuBuild', '--exec', '/bin/bash', '-c', $script, 'graph', $mirror, $there, $List)) (Join-Path $Folder 'linux.txt') }
        $code = & $run ''
        if ($code) { throw "UbuntuBuild has no build yet ($code)" }
        return Read-BuildGraph $mirror $Targets (Join-Path $Folder 'linux.ninja') (Join-Path $Folder 'linux-deps.txt') {
            param($files)
            [IO.File]::WriteAllText((Join-Path $Folder 'linux-symbols.rsp'), ((@($files | ForEach-Object { "`"$_`"" }) -join "`n") + "`n"))
            $code = & $run "$there/linux-symbols.rsp"
            if ($code) { throw "the symbols could not be read ($code)" }
            Join-Path $Folder 'linux-symbols.txt'
        }
    } catch { Show-Line "What the Linux programs are made of could not be read: $($_.Exception.Message)" }
}

# --- which tests a change reaches

# What a script reads, as a pattern of paths and the outside folders it uses. One that is not here reads more than anybody
# listed: any change reaches it.
& {
    $runner = '^tools/(test\.ps1|build\.sh|test-linux\.sh|_[^/]*)$'
    $batch = @{ Files = '^tests/ptbr_batch_tests\.py$|^tools/localization/|^localization/|^launcher/'; Inputs = @('TSR_TEST_GAMES', 'TSR_TEST_PACKAGES') }
    $service = @{ Files = '^server/'; Inputs = @() }
    $ubuntuBuild = @{ Files = '^tools/[^/]+$|^tests/[^/]+\.(ps1|sh|cs)$|^patches/|^packaging/|^gpu/[^/]+$|(^|/)CMakeLists\.txt$'; Inputs = @() }
    $testRunner = @{ Files = "$runner|^tests/(validation_tests\.ps1|runner_lab\.ps1|runner_standin\.cs)$"; Inputs = @() }
    $script:ScriptInputs = @{
        'prompt-art' = @{ Files = '^tests/prompt_art_tests\.py$|^scripts/|^launcher/prompts/|^assets/'; Inputs = @('TSR_TEST_PACKAGES') }
        'exit-game-layout' = @{ Files = '^tests/exit_game_layout_tests\.py$|^scripts/|^assets/|^tools/localization/|^localization/pt-BR/visual/'; Inputs = @('TSR_TEST_GAMES') }
        'ultrawide-title-proof' = @{ Files = '^tests/ultrawide_title_proof\.py$|^scripts/'; Inputs = @('TSR_TEST_GAMES', 'TSR_TEST_PACKAGES') }
        'ptbr-title-alignment-proof' = @{ Files = '^tests/(ptbr_title_alignment|ultrawide_title)_proof\.py$|^scripts/'; Inputs = @('TSR_TEST_GAMES', 'TSR_TEST_PACKAGES') }
        'pr09-script' = @{ Files = '^tests/pr09_script_tests\.py$|^scripts/'; Inputs = @() }
        'imports' = @{ Files = '^scripts/|^src/|^launcher/|^gpu/(?!third_party/)'; Inputs = @('TSR_TEST_IMAGES') }
        'worker-script' = @{ Files = '^tests/worker_script_tests\.ps1$|^tools/worker\.ps1$|^server/'; Inputs = @() }
        'save-snapshot' = @{ Files = '^tests/save_snapshot_tests\.ps1$|^tools/_save_snapshot\.ps1$'; Inputs = @() }
        'linux-lane' = @{ Files = "$runner|^tests/linux_lane_tests\.(ps1|sh)$"; Inputs = @() }
        'ultrawide-title-runner' = @{ Files = "$runner|^tests/ultrawide_title_runner_tests\.ps1$"; Inputs = @() }
        'package-skip-tests' = @{ Files = "$runner|^tests/(package_skip_tests_tests|runner_lab)\.ps1$|^tests/ubuntubuild_tests\.sh$|^tools/(package|release|build)[^/]*$|^gpu/angle-runtime\.txt$|^launcher/updater/update_paths\.cpp$"; Inputs = @() }
        'package-integrity' = @{ Files = "$runner|^tests/package_(integrity_tests\.ps1|verify_tests\.sh)$|^tools/(package|release)[^/]*$|^(README\.md|docs/(RELEASE_SECURITY|LINUX)\.md|packaging/release-notes\.md)$|^patches/appimage-runtime/"; Inputs = @() }
        'ptbr-reports' = @{ Files = "$runner|^tests/(ptbr_reports_tests|runner_lab)\.ps1$|^tools/(package[^/]*|localization/.*)$|^packaging/"; Inputs = @() }
    }
    foreach ($name in 'bug-report-service', 'bug-report-admin-service', 'bugreports04-service', 'bugreports04-logs-service', 'bugreports04-missing-service') { $script:ScriptInputs[$name] = $service }
    foreach ($name in 'ptbr-t01', 'ptbr-t02', 'ptbr-t03', 'ptbr-t04', 'ptbr-t05', 'ptbr-batches') { $script:ScriptInputs[$name] = $batch }
    foreach ($name in 'guards', 'entry', 'cache', 'ffmpeg', 'runtime', 'store', 'import', 'mirror', 'rsync', 'windows', 'runner') { $script:ScriptInputs["ubuntubuild-$name"] = $ubuntuBuild }
    foreach ($name in 'format', 'history', 'coverage', 'streams', 'privacy', 'runs', 'recovery', 'limits', 'adaptive', 'runner') { $script:ScriptInputs["testrunner-$name"] = $testRunner }
}

# The files of tests\ that have a text inside a string, by their path in lower case.
function Get-NamingTests([string]$Repo, [string]$Text, [hashtable]$Read) {
    if (-not $Read.Count) {
        $folder = Join-Path $Repo 'tests'
        if ([IO.Directory]::Exists($folder)) {
            foreach ($file in [IO.Directory]::EnumerateFiles($folder, '*', [IO.SearchOption]::AllDirectories)) {
                if ($file -match '\.(c|cc|cpp|h|inc|py)$') { $Read[$file.Substring($Repo.TrimEnd('\').Length + 1).Replace('\', '/').ToLowerInvariant()] = [IO.File]::ReadAllText($file) }
            }
        }
    }
    $inString = New-Object regex ('["''][^"''\n]*' + [regex]::Escape($Text))
    return @($Read.Keys | Where-Object { $Read[$_].Contains($Text) -and $inString.IsMatch($Read[$_]) })
}

$script:CompiledFile = '\.(c|cc|cpp|h|hpp|inc|s|asm|rc)$'
$script:BuildFile = '(^|/)cmakelists\.txt$|\.cmake$'

# The tests a set of changed files reaches, each with one of the files. $Then has the recipes of the programs in that run.
function Get-ReachedTests([string[]]$Changed, [string[]]$Names, $Graph, [string]$Repo, [hashtable]$Read = @{}, [hashtable]$Then = @{}) {
    $reached = @{}
    $programs = @($Names | Where-Object { $_ -like 'tsr-*' })
    $files = if ($Graph) { $Graph.Files } else { @{} }
    foreach ($file in $Changed) {
        $path = $file.ToLowerInvariant()
        $using = @(foreach ($name in $Names) {
            if ($programs -contains $name) { continue }
            if (-not $script:ScriptInputs.ContainsKey($name) -or $file -match $script:ScriptInputs[$name].Files) { $name }
        })
        $made = @($programs | Where-Object { $files.ContainsKey($_) -and $files[$_].Contains($path) })
        $using += $made
        if ($path -match $script:BuildFile) {
            $using += @($programs | Where-Object { -not $Graph -or -not $Graph.Recipes.ContainsKey($_) -or $Graph.Recipes[$_] -ne $Then[$_] })
        } elseif ($path -match $script:CompiledFile) {
            # In no program there is, unless a test reads it as a text. Nobody knows what one that was never built has in it.
            $using += @($programs | Where-Object { -not $files.ContainsKey($_) })
            if (-not $made.Count) { $using += @(Select-NamingPrograms $programs $files (Get-NamingTests $Repo (Split-Path $file -Leaf) $Read)) }
        } elseif ($path -match '\.(md|txt|ps1|psm1|sh|js|mjs|yml|html|css|sql|toml|json|py|pic|cs)$|^(docs|packaging|server|localization|tools|scripts)/|^(license|readme)|^\.') {
            $using += @(Select-NamingPrograms $programs $files (Get-NamingTests $Repo (Split-Path $file -Leaf) $Read))
            if ($path -match '\.py$' -and $path -notmatch '^tests/' -or $path -match '^localization/') { $using += @(Select-NamingPrograms $programs $files (Get-NamingTests $Repo '.py' $Read)) }
        } elseif (-not $made.Count) { $using += $programs }
        foreach ($name in $using) { if (-not $reached.ContainsKey($name)) { $reached[$name] = $file } }
    }
    return $reached
}
# A program nobody knows the files of counts as naming it.
function Select-NamingPrograms([string[]]$Programs, [hashtable]$Files, [string[]]$Naming) {
    if (-not $Naming) { return }
    foreach ($name in $Programs) {
        if (-not $Files.ContainsKey($name)) { $name; continue }
        foreach ($test in $Naming) { if ($Files[$name].Contains($test)) { $name; break } }
    }
}

$script:ReviewedList = 'tools/reviewed-changes.json'

# The changes since one run whose reach somebody reviewed: which tests each of them concerns, or "programs" for those the build
# says are made of it; "Linux|NAME" is the one of that platform alone. Only for the content that was reviewed: one more change to the file and it counts like any other.
function Get-ReviewedChanges([string]$Repo, [string]$Run, [hashtable]$Now) {
    $file = Join-Path $Repo $script:ReviewedList
    if (-not [IO.File]::Exists($file)) { return }
    try { $list = [IO.File]::ReadAllText($file) | ConvertFrom-Json } catch { Show-Line "$($script:ReviewedList) is not readable and counts for nothing: $($_.Exception.Message)"; return }
    if (-not $list.PSObject.Properties['references']) { return }
    foreach ($reference in @($list.references | Where-Object { $_.run -eq $Run })) {
        foreach ($change in $reference.changes) {
            $is = if ($Now.ContainsKey($change.file)) { $Now[$change.file].Hash } else { 'gone' }
            if ($is -and $is -eq $change.sha256) { $change }
        }
    }
}

# Get-ReachedTests, with what is told of the reviewed changes in place of the general rules for them.
function Get-ReachedByReview([string[]]$Changed, [string[]]$Names, $Graph, [string]$Repo, [object[]]$Reviewed, [hashtable]$Read = @{}, [hashtable]$Then = @{}, [string]$Platform = '') {
    $told = @{}
    foreach ($change in $Reviewed) { $told[$change.file] = $change }
    $Changed = @($Changed | Where-Object { $_ -ne $script:ReviewedList })
    $reached = Get-ReachedTests @($Changed | Where-Object { -not $told.ContainsKey($_) }) $Names $Graph $Repo $Read $Then
    $byBuild = @()
    foreach ($file in $Changed | Where-Object { $told.ContainsKey($_) }) {
        foreach ($one in $told[$file].tests) {
            $of, $name = if ($one.Contains('|')) { $one.Split('|') } else { '', $one }
            if ($of -and $of -ne $Platform) { continue }
            if ($name -eq 'programs') { $byBuild += $file } elseif ($Names -contains $name -and -not $reached.ContainsKey($name)) { $reached[$name] = $file }
        }
    }
    $programs = Get-ReachedTests $byBuild @($Names | Where-Object { $_ -like 'tsr-*' }) $Graph $Repo $Read $Then
    foreach ($name in $programs.Keys) { if (-not $reached.ContainsKey($name)) { $reached[$name] = $programs[$name] } }
    return $reached
}
