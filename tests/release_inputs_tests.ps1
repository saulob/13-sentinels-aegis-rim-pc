# The release's local inputs (tools\release-inputs.ps1) on a scratch tree: where the nine real boot images are found,
# and that only the AppImage runtime with the pinned SHA-256 is ever used. Also that tools\package-release.ps1 needs no
# argument and names no temporary or other project's path, and that cache\, which holds game code, never reaches the Linux
# mirror or a package. Nothing is built, packaged, launched or sent.
[CmdletBinding()]
param()

$root = Split-Path -Parent $PSScriptRoot
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $root 'tools\release-inputs.ps1')

$script:checks = 0
$script:failures = 0
function Check([bool]$Passed, [string]$Name) {
    $script:checks++
    if (-not $Passed) {
        $script:failures++
        Write-Host "FAIL: $Name" -ForegroundColor Red
    }
}

$scratch = Join-Path ([IO.Path]::GetTempPath()) ("tsr-release-inputs-" + [Guid]::NewGuid().ToString('N'))
function Write-Image([string]$Folder, [string]$Key) {
    New-Item -ItemType Directory -Force (Join-Path $Folder $Key) | Out-Null
    [IO.File]::WriteAllText((Join-Path $Folder "$Key\boot.bin"), "TSRBOOT1 $Key")
}


# mirror_checkout of the given _linux_env.sh, by the real rsync of the build distribution, over a made-up checkout. Both
# folders are in the scratch folder of this drive. Returns the mirror, or nothing where that cannot run.
function Invoke-Mirror([string]$Name, [string]$Environment) {
    $folder = Join-Path $scratch "mirror $Name"
    $tree = Join-Path $folder 'checkout'
    foreach ($file in 'CMakeLists.txt', 'src\loader.c', 'launcher\cache\kept.h', 'tools\a.sh', 'packaging\linux\a.sh', 'packaging\linux\AppRun',
        'cache\test-images\CUSA19610-1.00\boot.bin', 'cache\appimage-runtime\runtime-x86_64') {
        $null = New-Item -ItemType Directory -Force (Split-Path (Join-Path $tree $file))
        [IO.File]::WriteAllText((Join-Path $tree $file), $file)
    }
    [IO.File]::WriteAllText((Join-Path $folder 'env.sh'), $Environment.Replace("`r`n", "`n"))
    [IO.File]::WriteAllText((Join-Path $folder 'run.sh'), "cd -- `"`$(dirname -- `"`$0`")`" || exit 4`n. ./env.sh`nTSR_WSL_BUILD_DIR=`$PWD/mirror mirror_checkout `"`$PWD/checkout`"`n")
    $path = & wsl.exe -d UbuntuBuild --exec /usr/bin/wslpath -a -u (Join-Path $folder 'run.sh').Replace('\', '/') 2>$null | Out-String
    $null = & wsl.exe -d UbuntuBuild --exec /bin/bash $path.Trim() 2>&1
    if ($LASTEXITCODE -ne 0) { throw "mirror_checkout failed with exit code $LASTEXITCODE" }
    return Join-Path $folder 'mirror'
}

# What only the refusals of the Linux package name, apart from what only a Linux system has.
function Get-LinuxOnlyRefusals([string]$Windows, [string]$Linux) {
    $list = { param($text, $name) @([regex]::Matches([regex]::Match($text, "(?s)\`$$name = @\((.+?)\)").Groups[1].Value, "'([^']+)'") | ForEach-Object { $_.Groups[1].Value }) }
    $types = & $list $Windows 'ForbiddenPatterns'
    $names = & $list $Windows 'ForbiddenNames'
    $magic = [regex]::Match($Windows, '(?m)^\$ForbiddenMagic = .+$').Value
    foreach ($type in [regex]::Match($Linux, "(?m)^forbidden_patterns='\\\.\((.+)\)\$'").Groups[1].Value -split '\|') { if ("*.$type" -notin $types) { "*.$type" } }
    foreach ($name in [regex]::Match($Linux, "(?m)^forbidden_names='\^\((.+)\)\$'").Groups[1].Value -split '\|') {
        if ($name -notmatch '\*|_layer|^icd' -and $name.Replace('\', '') -notin $names) { $name }
    }
    foreach ($found in [regex]::Matches($Linux, '(?m)^\s+([0-9a-f]{8})\) problem ')) { if ($magic -notmatch "'$($found.Groups[1].Value)'") { $found.Groups[1].Value } }
}

function Test-SameRefusals {
    $windows = Get-Content -LiteralPath (Join-Path $root 'tools\package.ps1') -Raw
    $linux = Get-Content -LiteralPath (Join-Path $root 'tools\package-linux.sh') -Raw
    $missing = @(Get-LinuxOnlyRefusals $windows $linux)
    Check ($missing.Count -eq 0) "the Windows package refuses all that the Linux one does: $($missing -join ', ')"
    foreach ($item in @(@("'*.trp', ", '*.trp'), @("'savedata', ", 'savedata'), @("'00505346'", '00505346'))) {
        Check ((@(Get-LinuxOnlyRefusals $windows.Replace($item[0], '') $linux) -join ' ') -ceq $item[1]) "counterproof: $($item[1]) missing in the Windows package is noticed"
    }
}

# The real files a release's tests use: the places of the checkout, cache\test-paths.txt over them, the environment over both.
function Test-ReleaseTestPaths {
    $names = 'TSR_TEST_GAMES', 'TSR_TEST_LOCALIZATION', 'TSR_TEST_PACKAGES', 'TSR_TEST_MOD_PACKAGE'
    $kept = @{}
    foreach ($name in $names) { $kept[$name] = [Environment]::GetEnvironmentVariable($name) }
    $tree = Join-Path $scratch 'test paths'
    $told = { (Get-ReleaseTestPaths $tree).GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value.Replace($tree, ''))" } }
    try {
        foreach ($name in $names) { [Environment]::SetEnvironmentVariable($name, $null) }
        New-Item -ItemType Directory -Force (Join-Path $tree 'cache'), (Join-Path $tree 'my packages'), (Join-Path $tree 'other') | Out-Null
        Check (@(& $told).Count -eq 0) 'without real files none is named'
        New-Item -ItemType Directory -Force (Join-Path $tree 'game\prepared'), (Join-Path $tree 'cache\localization') | Out-Null
        Check ((@(& $told) -join ' ') -ceq 'TSR_TEST_GAMES=\game\prepared TSR_TEST_LOCALIZATION=\cache\localization') 'the places of the checkout are found'
        [IO.File]::WriteAllLines((Join-Path $tree 'cache\test-paths.txt'), [string[]]@('# mine', " TSR_TEST_PACKAGES = $tree\my packages ", "TSR_TEST_MOD_PACKAGE=$tree\absent.pkg", "TSR_TEST_SECRET=$tree\other"))
        Check ((@(& $told) -join ' ') -ceq 'TSR_TEST_GAMES=\game\prepared TSR_TEST_LOCALIZATION=\cache\localization TSR_TEST_PACKAGES=\my packages') 'the list adds a folder with spaces; an absent file and an unknown name are left out'
        [Environment]::SetEnvironmentVariable('TSR_TEST_PACKAGES', (Join-Path $tree 'other'))
        Check ((@(& $told) -join ' ') -cmatch 'TSR_TEST_PACKAGES=\\other$') 'the environment goes first'
    } finally {
        foreach ($name in $names) { [Environment]::SetEnvironmentVariable($name, $kept[$name]) }
    }
}

function Test-MirrorPossible {
    if (-not (Get-Command wsl.exe -ErrorAction SilentlyContinue)) { return $false }
    try { $null = & wsl.exe -d UbuntuBuild --exec /bin/sh -c 'command -v rsync' 2>&1 } catch { return $false }
    return $LASTEXITCODE -eq 0
}
function Test-WithoutCache([string]$Mirror) {
    (Test-Path -LiteralPath (Join-Path $Mirror 'src\loader.c')) -and (Test-Path -LiteralPath (Join-Path $Mirror 'launcher\cache\kept.h')) -and
        -not (Test-Path -LiteralPath (Join-Path $Mirror 'cache'))
}

$skipped = ''
try {
    New-Item -ItemType Directory -Force $scratch | Out-Null

    # The images: a given folder must be complete; otherwise cache\test-images, completed from game\image and build\image.
    $given = Join-Path $scratch 'given'
    foreach ($key in $script:NineBuilds) { Write-Image $given $key }
    Check ((Resolve-TestImages $scratch $given) -eq (Resolve-Path $given).Path) 'a complete given folder is used'
    Remove-Item -LiteralPath (Join-Path $given 'CUSA18093-1.00') -Recurse
    $threw = $false
    try { Resolve-TestImages $scratch $given | Out-Null } catch { $threw = $_.Exception.Message -match 'CUSA18093-1\.00' }
    Check $threw 'a given folder missing a build fails and names it'

    Check ($null -eq (Resolve-TestImages $scratch '')) 'no images anywhere: nothing is resolved'
    foreach ($key in $script:NineBuilds[0..3]) { Write-Image (Join-Path $scratch 'build\image') $key }
    foreach ($key in $script:NineBuilds[3..7]) { Write-Image (Join-Path $scratch 'game\image') $key }
    Check ($null -eq (Resolve-TestImages $scratch '')) 'eight of nine builds: nothing is resolved'
    $missing = @(Get-MissingTestImages (Join-Path $scratch 'cache\test-images'))
    Check ($missing.Count -eq 1 -and $missing[0] -eq 'CUSA18093-1.00') 'the cache lacks only the build found nowhere'
    Write-Image (Join-Path $scratch 'build\image') 'CUSA18093-1.00'
    $cache = Resolve-TestImages $scratch ''
    Check ($cache -eq (Join-Path $scratch 'cache\test-images')) 'the completed cache is used'
    Check ((Get-Content -LiteralPath (Join-Path $cache 'CUSA10602-1.00\boot.bin') -Raw) -eq 'TSRBOOT1 CUSA10602-1.00') 'game\image is copied'
    Remove-Item -LiteralPath (Join-Path $scratch 'build\image'), (Join-Path $scratch 'game\image') -Recurse
    Check ((Resolve-TestImages $scratch '') -eq $cache) 'the cache stays complete once the sources are gone'

    # The runtime: only the pinned SHA-256, from the cache or an import, never anything else.
    $runtimeFile = Join-Path $scratch 'reviewed-runtime'
    [IO.File]::WriteAllText($runtimeFile, 'reviewed runtime')
    $pinned = (Get-FileHash -LiteralPath $runtimeFile -Algorithm SHA256).Hash.ToLowerInvariant()
    New-Item -ItemType Directory -Force (Join-Path $scratch 'patches\appimage-runtime') | Out-Null
    [IO.File]::WriteAllText((Join-Path $scratch 'patches\appimage-runtime\baseline.env'), "RUNTIME_TAG=x`nRUNTIME_SHA256=$pinned`n")
    Check ((Get-PinnedRuntimeSha256 $scratch) -eq $pinned) 'the pin is read from baseline.env'
    $cached = Join-Path $scratch 'cache\appimage-runtime\runtime-x86_64'

    $script:imports = 0
    $good = { param($File, $Sha256) $script:imports++; Copy-Item -LiteralPath $runtimeFile $File }
    $bad = { param($File, $Sha256) $script:imports++; [IO.File]::WriteAllText($File, 'a rebuilt runtime') }
    $none = { param($File, $Sha256) $script:imports++ }

    Check ($null -eq (Resolve-ReviewedRuntime $scratch $none)) 'no copy anywhere: no runtime'
    Check ($null -eq (Resolve-ReviewedRuntime $scratch $bad) -and -not (Test-Path -LiteralPath $cached)) 'an imported file with another hash is refused and removed'
    Check ((Resolve-ReviewedRuntime $scratch $good) -eq $cached) 'an imported reviewed runtime is cached'
    $script:imports = 0
    Check ((Resolve-ReviewedRuntime $scratch $bad) -eq $cached -and $script:imports -eq 0) 'a cached reviewed runtime is used without importing'
    [IO.File]::WriteAllText($cached, 'replaced by something else')
    Check ($null -eq (Resolve-ReviewedRuntime $scratch $none) -and -not (Test-Path -LiteralPath $cached)) 'a cached file with another hash is refused and removed'
    Check ($null -eq (Resolve-ReviewedRuntime $scratch $null)) 'without an import nothing is used'

    # A manifest beside it may be missing, but must agree with patches\appimage-runtime.
    [IO.File]::WriteAllText((Join-Path $scratch 'patches\appimage-runtime\baseline.env'),
        "RUNTIME_REPO=repo`nRUNTIME_TAG=1`nRUNTIME_COMMIT=abc`nALPINE_VERSION=3`nALPINE_SHA256=def`nRUNTIME_SHA256=$pinned`n")
    $patch = Join-Path $scratch 'patches\appimage-runtime\0001-x.patch'
    [IO.File]::WriteAllText($patch, 'patch')
    $approved = @('AppImage runtime build manifest', 'upstream: repo tag 1 commit abc',
        "patch: 0001-x.patch sha256 $((Get-FileHash -LiteralPath $patch -Algorithm SHA256).Hash.ToLowerInvariant())",
        'alpine: 3 minirootfs sha256 def', "runtime: runtime-other sha256 $pinned", 'installed in the build root', '  musl-1') -join "`n"
    Copy-Item -LiteralPath $runtimeFile $cached
    Check ((Resolve-ReviewedRuntime $scratch $null) -eq $cached -and -not (Test-Path -LiteralPath "$cached.manifest")) 'a runtime without a manifest is used and gets none'
    foreach ($valid in $approved, $approved.Replace("`n", "`r`n")) {
        [IO.File]::WriteAllText("$cached.manifest", $valid)
        Check ((Resolve-ReviewedRuntime $scratch $null) -eq $cached) 'a matching manifest is accepted'
    }
    foreach ($change in @(@('repo tag', 'other tag'), @('tag 1', 'tag 2'), @('commit abc', 'commit abd'), @('0001-x', '0002-x'), @('def', 'dee'),
            @("sha256 $pinned", 'sha256 0'), @('AppImage runtime', 'Another'), @("`nalpine: 3 minirootfs sha256 def", ''))) {
        [IO.File]::WriteAllText("$cached.manifest", $approved.Replace($change[0], $change[1]))
        Check ($null -eq (Resolve-ReviewedRuntime $scratch $null 3>$null) -and (Test-Path -LiteralPath $cached)) "a manifest with '$($change[1])' for '$($change[0].Trim())' is refused, and nothing deleted"
    }
    [IO.File]::WriteAllText("$cached.manifest", '')
    Check ($null -eq (Resolve-ReviewedRuntime $scratch $null 3>$null)) 'and so is an empty one'
    Remove-Item -LiteralPath "$cached.manifest"
    [IO.File]::WriteAllText((Join-Path (Split-Path $cached) 'runtime.manifest'), $approved.Replace('commit abc', 'commit abd'))
    Check ($null -eq (Resolve-ReviewedRuntime $scratch $null 3>$null)) 'a conflicting runtime.manifest, the name in the runtime store, is refused too'
    Remove-Item -LiteralPath (Join-Path (Split-Path $cached) 'runtime.manifest')

    # The release completes a runtime that came without its manifest, and never with one of another runtime.
    $fill = { param($File, $Sha256) $script:imports++; if ($Sha256 -ceq $pinned) { [IO.File]::WriteAllText("$File.manifest", $approved) } }
    $other = { param($File, $Sha256) [IO.File]::WriteAllText("$File.manifest", $approved.Replace('commit abc', 'commit abd')) }
    Check ($null -eq (Resolve-RuntimeManifest $scratch $cached $none)) 'a manifest found nowhere stays missing'
    Check ($null -eq (Resolve-RuntimeManifest $scratch $cached $other 3>$null)) 'one that names other pins does not count'
    Check ([IO.File]::ReadAllText("$cached.manifest").Contains('commit abd')) 'and it was a whole manifest of another commit'
    Remove-Item -LiteralPath "$cached.manifest"
    Check ((Resolve-RuntimeManifest $scratch $cached $fill) -eq "$cached.manifest" -and [IO.File]::ReadAllText("$cached.manifest") -ceq $approved) 'a missing manifest is completed'
    $script:imports = 0
    Check ((Resolve-RuntimeManifest $scratch $cached $fill) -eq "$cached.manifest" -and $script:imports -eq 0) 'one that is there is used without an import'

    # The single release command: no mandatory argument, no temporary or other project's path.
    $release = Get-Content -LiteralPath (Join-Path $root 'tools\package-release.ps1') -Raw
    Check ($release -notmatch '(?i)Mandatory') 'tools\package-release.ps1 takes no mandatory argument'
    Check ($release -notmatch '(?i)AppData\\Local\\Temp|\\Temp\\claude|scratchpad') 'tools\package-release.ps1 names no temporary folder'
    Check ($release -notmatch 'dragons-crown-pro-pc|odin-sphere') "tools\package-release.ps1 names no other project's cache"
    Check ($release -match 'Resolve-TestImages \$root' -and $release -match 'Resolve-ReviewedRuntime \$root') 'tools\package-release.ps1 resolves both inputs'
    Check ((Get-Content -LiteralPath (Join-Path $root '.gitignore') -Raw) -match '(?m)^/cache/$') 'cache\ is ignored by Git'
    $import = Get-Content -LiteralPath (Join-Path $root 'tools\import-appimage-runtime.sh') -Raw
    Check ($import -match 'has_sha256 "\$candidate" "\$sha256"' -and $import -match 'copy_pinned "\$candidate" "\$target" "\$sha256"') 'the WSL import checks the hash before and after copying'
    $build = Get-Content -LiteralPath (Join-Path $root 'tools\build-appimage-runtime.sh') -Raw
    Check ($build -match 'not the reviewed \$RUNTIME_SHA256') 'a runtime built or given with another hash is refused'

    # cache\ and the Linux mirror. What is built and packaged there comes from the mirror alone.
    $environment = Get-Content -LiteralPath (Join-Path $root 'tools\_linux_env.sh') -Raw
    $exclusion = " --exclude '/cache'"
    Check ($environment.Contains($exclusion)) 'tools\_linux_env.sh excludes cache\ from the mirror'
    foreach ($file in 'tools\package-release-linux.sh', 'tools\test-linux.sh') {
        $text = Get-Content -LiteralPath (Join-Path $root $file) -Raw
        Check ($text -match '(?m)^\. "\$source/tools/_linux_env\.sh"' -and $text -match '(?m)^\s*mirror_checkout "\$source"' -and $text -notmatch 'rsync -') "$file mirrors the checkout with it and in no other way"
    }
    if (Test-MirrorPossible) {
        Check (Test-WithoutCache (Invoke-Mirror 'real' $environment)) 'the mirror has the sources and nothing of cache\'
        Check (-not (Test-WithoutCache (Invoke-Mirror 'broken' $environment.Replace($exclusion, '')))) 'counterproof: without the exclusion cache\ reaches the mirror and is noticed'
    }
    else { $skipped = 'the mirror itself: WSL with UbuntuBuild and rsync is not available' }

    # cache\ and the packages: both packagers refuse a staged file or folder of that name.
    $linuxNames = [regex]::Match((Get-Content -LiteralPath (Join-Path $root 'tools\package-linux.sh') -Raw), "(?m)^forbidden_names='([^']+)'").Groups[1].Value
    $windowsNames = [regex]::Match((Get-Content -LiteralPath (Join-Path $root 'tools\package.ps1') -Raw), '(?s)\$ForbiddenNames = @\((.+?)\)').Groups[1].Value
    Check ($linuxNames -and 'cache' -match $linuxNames -and 'cached' -notmatch $linuxNames) 'tools\package-linux.sh refuses a file or folder named cache'
    Check ('cache' -notmatch $linuxNames.Replace('|cache|', '|')) 'counterproof: without the name it would not'
    Check ($windowsNames -match "'cache'") 'tools\package.ps1 refuses a file or folder named cache'
    Test-SameRefusals
    Test-ReleaseTestPaths
} finally {
    Remove-Item -LiteralPath $scratch -Recurse -Force -ErrorAction SilentlyContinue
}

if ($script:failures) {
    Write-Host "FAILED: $script:failures of $script:checks checks" -ForegroundColor Red
    exit 1
}
if ($skipped) { Write-Host "SKIPPED: $skipped" -ForegroundColor Yellow }
Write-Host "release inputs: $script:checks checks passed (nine real images from the cache, the pinned AppImage runtime only, one command)"
exit 0
