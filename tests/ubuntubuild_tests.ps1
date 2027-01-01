# UbuntuBuild integration, for tools\test.ps1 -Group UbuntuBuild: the parts of tests\ubuntubuild_tests.sh (the Linux
# scripts, in MSYS2's or Git's bash), tools\package-release.ps1 on copied trees with a stand-in wsl.exe, and the runner
# itself. Everything runs on temporary folders, a few at once, and each part prints one "STATE part: text" line. No distribution
# is started, and nothing is built, packaged, downloaded or installed.
[CmdletBinding()]
param([int]$TimeoutSeconds = 180)

$root = Split-Path -Parent $PSScriptRoot
. (Join-Path $root 'tools\_common.ps1')
. (Join-Path $root 'tools\release-inputs.ps1')
. (Join-Path $root 'tests\runner_lab.ps1')

$utf8 = New-Object Text.UTF8Encoding($false)
$powershell = (Get-Process -Id $PID).Path
$script:part = ''
$script:checks = 0
$script:failures = 0
$script:totals = @{ Checks = 0; PASS = 0; FAIL = 0; SKIPPED = 0 }

function Check([bool]$Passed, [string]$Name) {
    $script:checks++
    if (-not $Passed) {
        $script:failures++
        Write-Host "  [$script:part] $Name"
    }
}
function Start-Part([string]$Name) { $script:part = $Name; $script:checks = 0; $script:failures = 0 }
function Complete-Part {
    $script:totals.Checks += $script:checks
    if ($script:failures) { $script:totals.FAIL++; Write-Host "FAIL $($script:part): $script:failures of $script:checks checks failed" }
    else { $script:totals.PASS++; Write-Host "PASS $($script:part): $script:checks checks passed" }
}
function Write-Text([string]$Path, [string]$Text) { [IO.File]::WriteAllText($Path, ($Text -replace "`r`n", "`n"), $utf8) }

# No window, and both streams read while it runs. It waits while six others run.
$script:started = New-Object Collections.Generic.List[object]
function Start-Hidden([string]$File, [string]$Arguments, [hashtable]$Environment = @{}) {
    while (@($script:started | Where-Object { -not $_.HasExited }).Count -ge 6 -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 100 }
    $info = New-Object Diagnostics.ProcessStartInfo
    $info.FileName = $File
    $info.Arguments = $Arguments
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.RedirectStandardInput = $true
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    $info.StandardOutputEncoding = $utf8
    $info.StandardErrorEncoding = $utf8
    foreach ($key in $Environment.Keys) { $info.EnvironmentVariables[$key] = $Environment[$key] }
    $process = [Diagnostics.Process]::Start($info)
    $process.StandardInput.Close()
    $script:started.Add($process)
    [pscustomobject]@{ Process = $process; Out = $process.StandardOutput.ReadToEndAsync(); Err = $process.StandardError.ReadToEndAsync() }
}
function Wait-Hidden($Run) {
    $left = [Math]::Max(0, [int]($deadline - (Get-Date)).TotalMilliseconds)
    $finished = $Run.Process.WaitForExit($left)
    if (-not $finished) { Stop-Hidden $Run }
    [pscustomobject]@{ Code = $(if ($finished) { $Run.Process.ExitCode } else { -1 }); Text = "$($Run.Out.Result)`n$($Run.Err.Result)" }
}
function Stop-Hidden($Run) {
    if ($Run.Process.HasExited) { return }
    $ErrorActionPreference = 'Continue'
    & "$env:SystemRoot\System32\taskkill.exe" /PID $Run.Process.Id /T /F 2>&1 | Out-Null
    $null = $Run.Process.WaitForExit(5000)
}

# Windows' own bash.exe would start the default WSL distribution, so only these two are used.
function Get-TestBash {
    $folders = @(Get-Msys2Root)
    foreach ($git in @(Get-Command git.exe -All -ErrorAction SilentlyContinue)) {
        $folder = Split-Path -Parent (Split-Path -Parent $git.Source)
        $folders += $folder, (Split-Path -Parent $folder)
    }
    foreach ($folder in $folders) {
        if ($folder -and (Test-Path -LiteralPath (Join-Path $folder 'usr\bin\bash.exe'))) { return Join-Path $folder 'usr\bin\bash.exe' }
    }
    return $null
}

$bashParts = @('guards', 'entry', 'cache', 'ffmpeg', 'runtime', 'store', 'import', 'mirror', 'rsync')
$work = Join-Path ([IO.Path]::GetTempPath()) ('tsr-ubuntubuild-' + [Guid]::NewGuid().ToString('N'))
$deadline = (Get-Date).AddSeconds($TimeoutSeconds)
$running = @{}
try {
    New-Item -ItemType Directory $work | Out-Null

    # --- the Linux scripts
    $bash = Get-TestBash
    if ($bash) {
        $bashWork = Join-Path $work 'bash'
        New-Item -ItemType Directory $bashWork | Out-Null
        # Windows cannot follow the children of an MSYS2 process, so its own timeout ends a part that hangs.
        Write-Text (Join-Path $work 'part.sh') 'export TMPDIR="$(cygpath -u -- "$1")"; exec timeout -k 5 "$4" bash "$(cygpath -u -- "$2")" "$3"'
        $path = "$(Split-Path -Parent $bash);$env:PATH"
        foreach ($name in $bashParts) {
            $running[$name] = Start-Hidden $bash "`"$(Join-Path $work 'part.sh')`" `"$bashWork`" `"$(Join-Path $PSScriptRoot 'ubuntubuild_tests.sh')`" $name $($TimeoutSeconds - 20)" @{ PATH = $path }
        }
    }

    # --- tools\package-release.ps1, each case on its own copy of the tree
    $reviewed = 'reviewed runtime'
    $sha = [Security.Cryptography.SHA256]::Create()
    $pin = [BitConverter]::ToString($sha.ComputeHash($utf8.GetBytes($reviewed))).Replace('-', '').ToLowerInvariant()
    $patchText = "a patch`n"
    $patchSha = [BitConverter]::ToString($sha.ComputeHash($utf8.GetBytes($patchText))).Replace('-', '').ToLowerInvariant()
    $manifest = "AppImage runtime build manifest`nupstream: repo tag 1 commit abc`npatch: 0001-x.patch sha256 $patchSha`n" +
        "alpine: 3 minirootfs sha256 def`nruntime: runtime-other sha256 $pin`ninstalled in the build root`n  musl-1`n"
    Write-Text (Join-Path $work 'wsl.ps1') @'
function Write-Call([object[]]$Call) { [IO.File]::AppendAllText($env:FAKE_LOG, ((@($Call) | ForEach-Object { "<$_>" }) -join '') + "`n") }
function global:wsl.exe() {
    Write-Call $args
    $global:LASTEXITCODE = 0
    if ($env:FAKE_DISTROS -split ',' -notcontains $args[1]) {
        $global:LASTEXITCODE = -1
        return ('There is no distribution with the supplied name.' -replace '(.)', "`$1`0")
    }
    switch ($args[3]) {
        '/bin/sh' { return "Linux x86_64 $env:FAKE_VERSION" }
        '/usr/bin/wslpath' { return $args[6].Replace($env:FAKE_TREE, '/wsl/tree').Replace('\', '/') }
        '/bin/bash' {
            $file = $args[6].Replace('/wsl/tree', $env:FAKE_TREE)
            if ($args.Count -gt 7 -and $args[7] -eq '--manifest') { if ($env:FAKE_MANIFEST) { [IO.File]::WriteAllText("$file.manifest", $env:FAKE_MANIFEST) } else { $global:LASTEXITCODE = 1 }; return }
            if ($env:FAKE_IMPORT) { [IO.File]::WriteAllText($file, $env:FAKE_IMPORT) } else { $global:LASTEXITCODE = 1 }
        }
        '/usr/bin/env' {
            if ($env:FAKE_LINUX_EXIT) { $global:LASTEXITCODE = [int]$env:FAKE_LINUX_EXIT; return }
            $name = '13SentinelsAegisRimPC-v9.9.9-x86_64.AppImage'
            $out = $args[[Array]::IndexOf($args, '--out-dir') + 1].Replace('/wsl/tree', $env:FAKE_TREE)
            $image = Join-Path $out $name
            [IO.File]::WriteAllText($image, 'image')
            [IO.File]::WriteAllText("$image.sha256", "$((Get-FileHash -LiteralPath $image -Algorithm SHA256).Hash.ToLowerInvariant())  $name`n")
            if ($env:FAKE_BAD_SUM) { [IO.File]::WriteAllText($image, 'changed') }
        }
    }
}
'@
    # Under its own name it would be a git of PATH for the case without one.
    Write-Text (Join-Path $work 'git-stand-in.ps1') @'
function global:git() {
    $global:LASTEXITCODE = 0
    switch ($env:FAKE_GIT) {
        'none' { $global:LASTEXITCODE = 128; return }
        'throws' { throw 'git went wrong' }
    }
    if ($args -contains 'rev-parse') { return 'bbb' }
    'v0.1.0 aaa'
    if ($env:FAKE_GIT -eq 'published') { 'v9.9.9 tag ccc' }
}
'@
    # -SkipBuild leaves the Windows tests out, and package.ps1 fails at once: only the Linux half is of interest here.
    $cases = [ordered]@{
        default = @{}
        clean = @{ Options = '-Clean' }
        cached = @{ Cached = $reviewed; Manifest = $manifest; FAKE_IMPORT = '' }
        bare = @{ Cached = $reviewed; FAKE_IMPORT = ''; FAKE_MANIFEST = $manifest }
        damaged = @{ Cached = 'reviewed runt'; Manifest = 'of another'; FAKE_IMPORT = 'something else' }
        unapproved = @{ Cached = 'reviewed runt'; FAKE_IMPORT = 'something else' }
        conflict = @{ Cached = $reviewed; Manifest = $manifest.Replace('commit abc', 'commit xyz'); FAKE_IMPORT = '' }
        chosen = @{ Options = '-WslDistro Focal'; FAKE_DISTROS = 'UbuntuBuild,Focal' }
        absent = @{ FAKE_DISTROS = 'Ubuntu-24.04' }
        chosenAbsent = @{ Options = '-WslDistro Focal' }
        jammy = @{ FAKE_VERSION = '22.04' }
        noWsl = @{ NoWsl = $true }
        failed = @{ FAKE_LINUX_EXIT = '7' }
        badSum = @{ FAKE_BAD_SUM = '1' }
        noGit = @{ NoGit = $true }
        noRepository = @{ FAKE_GIT = 'none' }
        published = @{ FAKE_GIT = 'published' }
        unexpected = @{ FAKE_GIT = 'throws' }
    }
    foreach ($name in $cases.Keys) {
        $case = $cases[$name]
        $tree = Join-Path $work ("$name Se{0}{1}o {2}{3} tree" -f [char]0xE7, [char]0xE3, [char]0x65E5, [char]0x672C)
        foreach ($folder in 'tools', 'patches\appimage-runtime', 'dist', 'cache\appimage-runtime') { New-Item -ItemType Directory -Force (Join-Path $tree $folder) | Out-Null }
        foreach ($file in @('_common.ps1', 'release-inputs.ps1', 'package-manifest.ps1', 'release-run.ps1', 'package-release.ps1') + @($script:RunnerFiles | Where-Object { $_ -ne 'test.ps1' })) { Copy-Item -LiteralPath (Join-Path $root "tools\$file") (Join-Path $tree 'tools') }
        Write-Text (Join-Path $tree 'CMakeLists.txt') "project(thirteen_sentinels_aegis_rim_pc VERSION 9.9.9 LANGUAGES C CXX)`n"
        Write-Text (Join-Path $tree 'tools\package.ps1') 'exit 3'
        Write-Text (Join-Path $tree 'patches\appimage-runtime\0001-x.patch') $patchText
        Write-Text (Join-Path $tree 'patches\appimage-runtime\baseline.env') "RUNTIME_REPO=repo`nRUNTIME_TAG=1`nRUNTIME_COMMIT=abc`nALPINE_VERSION=3`nALPINE_SHA256=def`nRUNTIME_SHA256=$pin`n"
        foreach ($key in $script:NineBuilds) {
            New-Item -ItemType Directory -Force (Join-Path $tree "cache\test-images\$key") | Out-Null
            Write-Text (Join-Path $tree "cache\test-images\$key\boot.bin") $key
        }
        Write-Text (Join-Path $tree 'dist\13SentinelsAegisRimPC-v9.9.9-x86_64.AppImage') 'of an earlier run'
        $case.Runtime = Join-Path $tree 'cache\appimage-runtime\runtime-x86_64'
        if ($case.ContainsKey('Cached')) { Write-Text $case.Runtime $case.Cached }
        if ($case.ContainsKey('Manifest')) { Write-Text "$($case.Runtime).manifest" $case.Manifest }
        $case.Tree = $tree
        $case.Log = Join-Path $work "$name.log"
        Write-Text $case.Log ''
        # PATH holds no wsl.exe, so the real one cannot be reached.
        $values = @{ FAKE_TREE = $tree; FAKE_LOG = $case.Log; FAKE_DISTROS = 'Ubuntu-24.04,UbuntuBuild'; FAKE_VERSION = '20.04'
            FAKE_IMPORT = $reviewed; FAKE_LINUX_EXIT = ''; FAKE_BAD_SUM = ''; FAKE_MANIFEST = ''; FAKE_GIT = ''; TSR_TEST_IMAGES = ''; PATH = $work }
        foreach ($key in @($case.Keys | Where-Object { $_ -like 'FAKE_*' })) { $values[$key] = $case[$key] }
        $stub = if ($case.ContainsKey('NoWsl')) { '' } else { ". '$(Join-Path $work 'wsl.ps1')'; " }
        if (-not $case.ContainsKey('NoGit')) { $stub += ". '$(Join-Path $work 'git-stand-in.ps1')'; " }
        $options = if ($case.ContainsKey('Options')) { $case.Options } else { '' }
        $command = "[Console]::OutputEncoding = New-Object Text.UTF8Encoding(`$false); $stub& '$(Join-Path $tree 'tools\package-release.ps1')' -SkipBuild $options; exit `$LASTEXITCODE"
        $running["case $name"] = Start-Hidden $powershell "-NoProfile -NonInteractive -ExecutionPolicy Bypass -EncodedCommand $([Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($command)))" $values
    }

    # --- the runner on a tree without a build folder, where the toolchain and the dependency download are errors
    $bare = Join-Path $work 'bare tree'
    New-Item -ItemType Directory -Force (Join-Path $bare 'tools'), (Join-Path $bare 'tests') | Out-Null
    foreach ($file in $script:RunnerFiles) { Copy-Item -LiteralPath (Join-Path $root "tools\$file") (Join-Path $bare 'tools') }
    Write-Text (Join-Path $bare 'tools\_common.ps1') ([IO.File]::ReadAllText((Join-Path $root 'tools\_common.ps1')) + @'

function Get-ToolchainStatus([string]$Name) { @{ Ready = $false; Bin = ''; Missing = @('TOOLCHAIN WANTED') } }
function Sync-GpuDependencies { Stop-Tool 'DOWNLOAD WANTED' }
'@)
    Write-Text (Join-Path $bare 'tests\ubuntubuild_tests.ps1') @'
$parts = $env:FAKE_PARTS -split ','
foreach ($part in $parts) { $name, $state = $part -split '='; "$(if ($state) { $state } else { 'PASS' }) ${name}: text of $name" }
if ($env:FAKE_PARTS -match 'FAIL') { exit 1 }
'@
    # Two runs at once in one checkout refuse each other, so each has its own.
    $every = 'guards,entry,cache,ffmpeg,runtime,store,import,mirror,rsync,windows,runner'
    foreach ($run in @(
            @{ Name = 'list'; Options = '-Group UbuntuBuild -List'; Parts = '' }, @{ Name = 'listAll'; Options = '-List'; Parts = '' },
            @{ Name = 'pass'; Options = '-Group UbuntuBuild'; Parts = $every }, @{ Name = 'fail'; Options = '-Group UbuntuBuild'; Parts = $every.Replace('cache', 'cache=FAIL') },
            @{ Name = 'skip'; Options = '-Group UbuntuBuild'; Parts = $every.Replace('rsync', 'rsync=SKIPPED') },
            @{ Name = 'silent'; Options = '-Group UbuntuBuild'; Parts = $every.Replace(',store', '') },
            @{ Name = 'runtimeGroup'; Options = '-Group Runtime -Platform Windows'; Parts = $every }, @{ Name = 'unknown'; Options = '-Group Issue7'; Parts = $every },
            @{ Name = 'issueList'; Options = '-Issue 7 -List'; Parts = '' }, @{ Name = 'issueLinux'; Options = '-Issue 7,#7 -Platform Linux -List'; Parts = '' },
            @{ Name = 'issueUnknown'; Options = '-Issue 7,99'; Parts = $every }, @{ Name = 'issueGroup'; Options = '-Issue 7 -Group UbuntuBuild'; Parts = $every },
            @{ Name = 'issueEmpty'; Options = '-Issue ,'; Parts = $every }, @{ Name = 'platformAlone'; Options = '-Platform Linux -Filter tsr-save-image-tests -List'; Parts = $every })) {
        $own = Join-Path $work "bare tree $($run.Name)"
        Copy-Item -LiteralPath $bare $own -Recurse
        $running["run $($run.Name)"] = Start-Hidden $powershell "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$(Join-Path $own 'tools\test.ps1')`" $($run.Options)" @{ FAKE_PARTS = $run.Parts }
    }

    # --- the runner's -Issue, with the stand-ins of tests\runner_lab.ps1 for WSL, ninja and the built tests
    $standIns = New-StandIns (Join-Path $work 'stand-ins')
    $thumbnail, $picture = 'tsr-save-thumbnail-tests', 'tsr-save-image-tests'
    $issueRuns = [ordered]@{
        both = @{ Does = @{ $thumbnail = "print optional: a note`nprint made up: 1 checks, 0 failed" } }
        linuxOnly = @{ Options = '-Platform Linux' }
        linuxFails = @{ Does = @{ "$thumbnail.linux" = "print FAIL line 9: x`nexit 1" } }
        linuxStops = @{ Does = @{ 'linux-stops' = "ERROR: no compiler`n" } }
        noDistro = @{ More = @{ FAKE_DISTRO = 'Other' } }
        broken = @{ Options = '-Platform Windows'; More = @{ FAKE_BROKEN = $picture } }
        neverBuilt = @{ Options = '-Platform Windows'; NoBuild = $true }
    }
    foreach ($name in $issueRuns.Keys) {
        $case = $issueRuns[$name]
        $case.Tree = Join-Path $work "issue $name"
        New-LabTree $case.Tree $standIns @($thumbnail, $picture)
        if ($case.ContainsKey('NoBuild')) { Remove-Item -LiteralPath (Join-Path $case.Tree 'build\cmake\clang64\build.ninja') }
        if ($case.ContainsKey('Does')) { foreach ($file in $case.Does.Keys) { Write-LabText (Join-Path $case.Tree "data\$file.txt") $case.Does[$file] } }
        $values = Get-LabValues $case.Tree $standIns $(if ($case.ContainsKey('More')) { $case.More } else { @{} })
        $options = if ($case.ContainsKey('Options')) { $case.Options } else { '' }
        $running["issue $name"] = Start-Hidden $powershell "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$(Join-Path $case.Tree 'tools\test.ps1')`" -Issue 7 $options" $values
    }

    # --- results
    Start-Part 'windows'
    foreach ($file in 'tools\package-release.ps1', 'tools\package-manifest.ps1', 'tools\release-run.ps1', 'tests\package_integrity_tests.ps1', 'tests\package_skip_tests_tests.ps1', 'tests\release_smoke_tests.ps1', 'tests\ubuntubuild_tests.ps1', 'tests\release_inputs_tests.ps1', 'tests\runner_lab.ps1', 'tests\validation_tests.ps1', 'tests\linux_lane_tests.ps1' + @($script:RunnerFiles -like '*.ps1' | ForEach-Object { "tools\$_" })) {
        $errors = $null
        $null = [Management.Automation.Language.Parser]::ParseFile((Join-Path $root $file), [ref]$null, [ref]$errors)
        Check (-not @($errors).Count) "$file parses"
    }
    $result = @{}
    foreach ($name in $cases.Keys) {
        $end = Wait-Hidden $running["case $name"]
        $calls = @([IO.File]::ReadAllLines($cases[$name].Log))
        # Write-Host wraps at the console width.
        $result[$name] = @{ Code = $end.Code; Text = ($end.Text -replace '\s+', ' '); Calls = $calls; Linux = "$($calls -like '*package-release-linux.sh*')" }
        Check ($end.Code -eq 1 -and $end.Text -match $(if ($name -eq 'published') { 'already published' } else { 'RELEASE NOT PREPARED' })) "$($name): a failed Windows package never counts as a prepared release (exit $($end.Code))"
    }
    $images = '<TSR_TEST_IMAGES=/wsl/tree/cache/test-images>'
    $runtime = '<TSR_APPIMAGE_RUNTIME=/wsl/tree/cache/appimage-runtime/runtime-x86_64>'
    $linux = '</bin/bash></wsl/tree/tools/package-release-linux.sh>'
    $outDir = '<--out-dir></wsl/tree/build/release/staging>'
    Check ($result.default.Linux -ceq "<-d><UbuntuBuild><--exec></usr/bin/env>$images$runtime$linux<--skip-build>$outDir") 'UbuntuBuild is the default and gets the boot images, the runtime and the option'
    Check ($result.default.Text -match 'Linux AppImage: OK') 'its AppImage is accepted'
    Check (@($result.default.Calls -like "*import-appimage-runtime.sh><$pin></wsl/tree/cache/appimage-runtime/runtime-x86_64>").Count -eq 1) 'a missing runtime is imported by the pinned SHA-256'
    Check ($result.clean.Linux -like "*$linux<--clean><--skip-build>$outDir") '-Clean and -SkipBuild reach the Linux half'
    Check ($result.cached.Linux -like "*$runtime*" -and -not @($result.cached.Calls -like '*import-appimage*').Count) 'a cached runtime with a matching manifest is used without an import'
    Check ($result.bare.Linux -like "*$runtime*" -and @($result.bare.Calls -like "*import-appimage*><$pin>*runtime-x86_64><--manifest>").Count -eq 1 -and [IO.File]::Exists("$($cases.bare.Runtime).manifest") -and [IO.File]::ReadAllText("$($cases.bare.Runtime).manifest") -ceq $manifest) 'a cached runtime without its manifest gets only that'
    foreach ($name in 'unapproved', 'damaged') {
        Check ($result[$name].Linux -like '*<TSR_APPIMAGE_RUNTIME=></bin/bash>*') "$($name): a damaged runtime and an import with another SHA-256 are never handed over"
    }
    Check (-not (Test-Path -LiteralPath $cases.damaged.Runtime) -and -not (Test-Path -LiteralPath "$($cases.damaged.Runtime).manifest")) 'and both leave the cache with their manifest'
    Check ($result.conflict.Linux -like '*<TSR_APPIMAGE_RUNTIME=></bin/bash>*' -and $result.conflict.Text -match 'malformed or names other pins') 'a runtime beside a conflicting manifest is not handed over'
    Check ((Test-Path -LiteralPath $cases.conflict.Runtime) -and @($result.conflict.Calls -like '*import-appimage*').Count -eq 1) 'but kept, after another copy was looked for'
    Check ($result.chosen.Text -match 'Linux AppImage: OK' -and -not @($result.chosen.Calls -like '<-d><UbuntuBuild>*').Count) '-WslDistro runs everything in the distribution it names'
    foreach ($case in @(@{ Name = 'absent'; Text = 'WSL distribution UbuntuBuild is not a usable Ubuntu 20.04 (There is no distribution with the supplied name.)'; Hint = 'ub-doctor' },
            @{ Name = 'chosenAbsent'; Text = 'WSL distribution Focal is not a usable Ubuntu 20.04'; Hint = 'Prepare Focal once' },
            @{ Name = 'jammy'; Text = '(Linux x86_64 22.04)'; Hint = 'ub-doctor' }, @{ Name = 'noWsl'; Text = 'wsl.exe was not found'; Hint = 'ub-doctor' })) {
        $run = $result[$case.Name]
        Check ($run.Text.Contains($case.Text) -and $run.Text.Contains($case.Hint) -and $run.Text -match 'Linux AppImage: FAILED') "$($case.Name): the Linux half fails, says why and what to do"
        Check (-not $run.Linux -and $run.Calls.Count -le 1 -and -not @($run.Calls -like '*Ubuntu-24.04*').Count) "$($case.Name): no other distribution is tried"
    }
    Check ($result.failed.Text -match 'package-release-linux\.sh failed \(exit 7\)' -and $result.failed.Text -match 'Linux AppImage: FAILED') 'the exit code of the Linux half is reported'
    $earlier = '13SentinelsAegisRimPC-v9.9.9-x86_64.AppImage'
    Check ([IO.File]::ReadAllText((Join-Path $cases.failed.Tree "dist\$earlier")) -ceq 'of an earlier run' -and -not (Test-Path -LiteralPath (Join-Path $cases.failed.Tree "build\release\staging\$earlier"))) 'the AppImage of an earlier run stays, and is not the result of this one'
    Check ($result.default.Text -match 'Published versions: OK') 'the published versions are read'
    foreach ($name in 'noGit', 'noRepository') { Check ($result[$name].Text -match 'Published versions: FAILED' -and $result[$name].Text -match 'Linux AppImage: OK') "$($name): said, and the rest is still tried" }
    Check (-not $result.published.Calls.Count -and -not $result.unexpected.Calls.Count -and $result.unexpected.Text -match 'error: git went wrong') 'a published version, or an error nobody expected, ends it at once'
    Check ($result.badSum.Text -match '\.sha256 does not match the file' -and $result.badSum.Text -match 'Linux AppImage: FAILED') 'an AppImage that is not the one of its .sha256 is refused'
    Complete-Part

    Start-Part 'runner'
    $runs = @{}
    foreach ($name in 'list', 'listAll', 'pass', 'fail', 'skip', 'silent', 'runtimeGroup', 'unknown',
        'issueList', 'issueLinux', 'issueUnknown', 'issueGroup', 'issueEmpty', 'platformAlone') { $runs[$name] = Wait-Hidden $running["run $name"] }
    Check ($runs.list.Code -eq 0 -and $runs.list.Text -match '(?m)^UbuntuBuild: ' -and $runs.list.Text -match '(?m)^Shared\s*$' -and $runs.list.Text -match '1 group\(s\), 11 test\(s\)') '-Group UbuntuBuild -List lists the group'
    Check ($runs.list.Text -notmatch 'tsr-|(?m)^(Runtime|Packages|Launcher|Imports)\s*$') 'and no other group or test program'
    $groups = 'Runtime', 'CPU', 'SaveData', 'Packages', 'Launcher', 'BugReportAdmin', 'Updater', 'Features', 'Audio', 'Video', 'Graphics', 'Imports', 'UbuntuBuild', 'TestRunner', 'DisplayRuntimeLogs', 'FeatureParity', 'BugReports01', 'BugReports02', 'BugReports03', 'BugReports04'
    Check ($runs.listAll.Code -eq 0 -and -not @($groups | Where-Object { $runs.listAll.Text -notmatch "(?m)^$_\s*$" }).Count) '-List lists every group'
    Check ($runs.pass.Code -eq 0 -and $runs.pass.Text -match 'PASS 11/11 \| 0 failures \|') 'the group runs without a build folder, toolchain or download'
    Check ($runs.pass.Text -notmatch 'WANTED|ninja|Building' -and [IO.File]::ReadAllText((Join-Path $work 'bare tree pass\build\logs\validation\latest\validation.log')) -notmatch 'ninja') 'and starts none of them'
    Check ($runs.fail.Code -eq 1 -and $runs.fail.Text -match 'FAIL 10/11 \| 1 failure \|' -and $runs.fail.Text -match 'ubuntubuild-cache: text of cache') 'a failed part fails the run'
    Check ($runs.skip.Code -eq 3 -and $runs.skip.Text -match 'PARTIAL 10/11 \| 0 failures \| 1 skipped' -and $runs.skip.Text -match 'Shared\s+PARTIAL') 'a skipped part is never a pass'
    Check ($runs.silent.Code -eq 1 -and $runs.silent.Text -match 'no result') 'a part without a result fails'
    Check ($runs.runtimeGroup.Code -eq 3 -and $runs.runtimeGroup.Text -match 'BLOCKED.*the toolchain is incomplete \(TOOLCHAIN WANTED\)') 'the groups with test programs still need the toolchain'
    Check ($runs.unknown.Code -eq 1 -and $runs.unknown.Text -match "Unknown group 'Issue7'") 'an unknown group is refused'

    $named = { param($text) @([regex]::Matches($text, 'tsr-[a-z-]+') | ForEach-Object { $_.Value }) }
    $list = & $named $runs.issueList.Text
    Check ($runs.issueList.Code -eq 0 -and $list.Count -eq 4 -and (@($list | Sort-Object -Unique) -join ' ') -eq 'tsr-save-image-tests tsr-save-thumbnail-tests') '-Issue 7 -List names only its two test programs, for Windows and Linux'
    Check ($runs.issueList.Text -match '(?m)^Windows\s*$' -and $runs.issueList.Text -match '(?m)^Linux\s*$') 'under each platform'
    Check ($runs.issueLinux.Code -eq 0 -and (& $named $runs.issueLinux.Text).Count -eq 2 -and $runs.issueLinux.Text -notmatch '(?m)^Windows\s*$') '-Platform limits the list, and a repeated issue counts once'
    Check ($runs.issueUnknown.Code -eq 1 -and $runs.issueUnknown.Text -match "Issue '99' has no tests" -and $runs.issueUnknown.Text -notmatch 'PASS|WANTED|100%') "an unknown issue is refused and nothing runs (exit $($runs.issueUnknown.Code)): $($runs.issueUnknown.Text)"
    foreach ($name in 'issueGroup', 'issueEmpty') { Check ($runs[$name].Code -eq 1 -and $runs[$name].Text -match 'error: -' -and $runs[$name].Text -notmatch 'PASS|WANTED') "$($name): refused" }
    Check ($runs.platformAlone.Code -eq 0 -and $runs.platformAlone.Text -match '1 group\(s\), 1 test\(s\)' -and $runs.platformAlone.Text -match '(?m)^Linux\s*$') '-Platform and -Filter hold without a group'

    $ends = @{}
    foreach ($name in $issueRuns.Keys) {
        $end = Wait-Hidden $running["issue $name"]
        $summary = Join-Path $issueRuns[$name].Tree 'build\logs\validation\run_001\summary.txt'
        $ends[$name] = @{ Code = $end.Code; Text = $end.Text; Calls = (@(Get-LabLines $issueRuns[$name].Tree 'calls.txt') -join "`n"); Folder = Join-Path (Split-Path $summary) 'suites'
            Summary = $(if (Test-Path -LiteralPath $summary) { [IO.File]::ReadAllText($summary) } else { '' }) }
    }
    $both = $ends.both
    Check ($both.Code -eq 0 -and $both.Summary -match 'Tests: 4 passed, 0 failed, 0 skipped' -and $both.Summary -match 'Result: PASS') "-Issue 7 runs its tests on Windows and Linux with one command (exit $($both.Code))"
    Check ($both.Calls -match '(?m)/tools/test-linux\.sh --test-timeout 900 --serve .+ tsr-save-thumbnail-tests tsr-save-image-tests$' -and $both.Calls -notmatch 'tsr_game|tools/package') 'and starts only them in UbuntuBuild'
    Check ($both.Summary -match 'optional: a note' -and (Test-Path (Join-Path $both.Folder 'linux_tsr-save-image-tests.log')) -and (Test-Path (Join-Path $both.Folder 'windows_tsr-save-image-tests.log')) -and (Test-Path (Join-Path (Split-Path $both.Folder) 'summary.json'))) 'every test has a log, and what it left out is in the summary'
    Check ($ends.linuxOnly.Code -eq 0 -and $ends.linuxOnly.Calls -notmatch '(?m)^ninja' -and $ends.linuxOnly.Summary -match 'Tests: 2 passed, 0 failed, 0 skipped, 0 partial, 0 blocked, 2 planned') '-Platform Linux leaves Windows out'
    Check ($ends.linuxFails.Code -eq 1 -and $ends.linuxFails.Summary -match 'Tests: 3 passed, 1 failed' -and $ends.linuxFails.Summary -match 'exit code 1; FAIL line 9') 'a failure on one platform fails the run, says why and stops nothing'
    Check ($ends.linuxStops.Code -eq 1 -and $ends.linuxStops.Summary -match 'Tests: 2 passed, 0 failed, 0 skipped, 0 partial, 2 blocked' -and $ends.linuxStops.Summary -match 'without a result \(exit 1\): ERROR: no compiler') 'a Linux run without results fails'
    Check ($ends.noDistro.Code -eq 3 -and $ends.noDistro.Summary -match 'Tests: 2 passed, 0 failed, 0 skipped, 0 partial, 2 blocked' -and $ends.noDistro.Summary -match 'Result: PARTIAL') 'a missing UbuntuBuild is never a full success'
    Check ($ends.broken.Code -eq 1 -and $ends.broken.Summary -match 'Tests: 1 passed, 1 failed' -and $ends.broken.Summary -match 'no older program was run' -and [IO.File]::ReadAllText((Join-Path $ends.broken.Folder 'windows_tsr-save-thumbnail-tests.log')) -match 'tsr-save-thumbnail-tests\.exe' -and
        [IO.File]::ReadAllText((Join-Path $ends.broken.Folder 'windows_tsr-save-image-tests.log')) -notmatch '\.exe') 'a test that does not build fails and its older program is not run'
    Check ($ends.neverBuilt.Code -eq 3 -and $ends.neverBuilt.Summary -match 'tools\\build\.ps1') 'without a build folder Windows is unavailable'
    Complete-Part

    foreach ($name in $bashParts) {
        if (-not $bash) {
            $script:totals.SKIPPED++
            Write-Host "SKIPPED $($name): no MSYS2 or Git for Windows bash found"
            continue
        }
        $end = Wait-Hidden $running[$name]
        $lines = @($end.Text -split "`r?`n" | Where-Object { $_ })
        $state = @($lines -match "^(PASS|FAIL|SKIPPED) ${name}: ")
        if (-not $state.Count -or ($end.Code -ne 0 -and $state[-1] -notlike 'FAIL *')) {
            $lines | Select-Object -Last 12 | ForEach-Object { Write-Host "  [$name] $_" }
            $state = @("FAIL $($name): no result within $TimeoutSeconds s or exit code $($end.Code)")
        } else { $lines | Where-Object { $_ -like "  ``[$name``]*" } | ForEach-Object { Write-Host $_ } }
        $script:totals[($state[-1] -split ' ')[0]]++
        if ($state[-1] -match '(\d+) checks') { $script:totals.Checks += [int]$Matches[1] }
        Write-Host $state[-1]
    }
} finally {
    foreach ($run in $running.Values) { Stop-Hidden $run }
    Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
}

Write-Host "UbuntuBuild integration: $($script:totals.Checks) checks; parts: $($script:totals.PASS) passed, $($script:totals.FAIL) failed, $($script:totals.SKIPPED) skipped"
if ($script:totals.FAIL) { exit 1 }
exit 0
