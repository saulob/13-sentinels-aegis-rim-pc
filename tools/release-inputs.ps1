# The local inputs of a release that are not in Git: the real boot images of the nine builds and the reviewed AppImage
# runtime. Both are kept in cache\ (ignored, never mirrored or packaged). Dot-sourced by tools\package-release.ps1 and
# tests\release_inputs_tests.ps1.

$script:NineBuilds = @('CUSA19610-1.00', 'CUSA19610-1.01', 'CUSA19610-1.02', 'CUSA19620-1.00', 'CUSA19620-1.01',
    'CUSA10602-1.00', 'CUSA10602-1.03', 'CUSA10602-1.04', 'CUSA18093-1.00')

function Get-MissingTestImages([string]$Folder) {
    @($script:NineBuilds | Where-Object { -not (Test-Path -LiteralPath (Join-Path $Folder "$_\boot.bin") -PathType Leaf) })
}

# The given folder (it must be complete), else cache\test-images, completed from the boot images the launcher and
# tools\build.ps1 make (game\image, build\image). $null when a build's image exists nowhere.
function Resolve-TestImages([string]$Root, [string]$Given) {
    if ($Given) {
        $path = (Resolve-Path -LiteralPath $Given -ErrorAction Stop).Path
        $missing = @(Get-MissingTestImages $path)
        if ($missing.Count) { throw "Missing boot images in ${path}: $($missing -join ', ')" }
        return $path
    }
    $cache = Join-Path $Root 'cache\test-images'
    foreach ($key in Get-MissingTestImages $cache) {
        foreach ($source in @((Join-Path $Root "game\image\$key"), (Join-Path $Root "build\image\$key"))) {
            if (-not (Test-Path -LiteralPath (Join-Path $source 'boot.bin') -PathType Leaf)) { continue }
            New-Item -ItemType Directory -Force (Join-Path $cache $key) | Out-Null
            Copy-Item -LiteralPath (Join-Path $source 'boot.bin') (Join-Path $cache "$key\boot.bin")
            break
        }
    }
    if (@(Get-MissingTestImages $cache).Count) { return $null }
    return $cache
}

# The other real files the Linux tests read, by variable: from the environment, cache\test-paths.txt or their usual place.
# What is not on this computer is left out, and the test that needs it says so.
function Get-ReleaseTestPaths([string]$Root) {
    $paths = [ordered]@{ TSR_TEST_GAMES = (Join-Path $Root 'game\prepared'); TSR_TEST_LOCALIZATION = (Join-Path $Root 'cache\localization'); TSR_TEST_PACKAGES = ''; TSR_TEST_MOD_PACKAGE = '' }
    $list = Join-Path $Root 'cache\test-paths.txt'
    foreach ($line in @(if (Test-Path -LiteralPath $list) { [IO.File]::ReadAllLines($list) })) {
        if ($line -match '^\s*(TSR_TEST_[A-Z_]+)\s*=\s*(\S.*?)\s*$' -and $paths.Contains($Matches[1])) { $paths[$Matches[1]] = $Matches[2] }
    }
    $found = [ordered]@{}
    foreach ($name in @($paths.Keys)) {
        $given = [Environment]::GetEnvironmentVariable($name)
        $path = if ($given) { $given } else { $paths[$name] }
        if ($path -and (Test-Path -LiteralPath $path)) { $found[$name] = $path }
    }
    return $found
}

function Get-PinnedRuntimeSha256([string]$Root) {
    $baseline = Get-Content -LiteralPath (Join-Path $Root 'patches\appimage-runtime\baseline.env') -Raw
    if ($baseline -notmatch '(?m)^RUNTIME_SHA256=([0-9a-f]{64})\s*$') { throw 'RUNTIME_SHA256 not found in patches\appimage-runtime\baseline.env' }
    return $Matches[1]
}

function Test-PinnedRuntime([string]$File, [string]$Sha256) {
    (Test-Path -LiteralPath $File -PathType Leaf) -and (Get-FileHash -LiteralPath $File -Algorithm SHA256).Hash.ToLowerInvariant() -eq $Sha256
}

# The rule of runtime_manifest_ok in tools/_linux_env.sh: a missing manifest is accepted (the SHA-256 identifies the
# runtime), one that is malformed or names other pins is not.
function Get-RuntimeManifestConflict([string]$Root, [string]$File) {
    $manifest = "$File.manifest"
    if (-not (Test-Path -LiteralPath $manifest)) { $manifest = Join-Path (Split-Path $File -Parent) 'runtime.manifest' }
    if (-not (Test-Path -LiteralPath $manifest)) { return $null }
    $patches = Join-Path $Root 'patches\appimage-runtime'
    $pin = @{ RUNTIME_REPO = ''; RUNTIME_TAG = ''; RUNTIME_COMMIT = ''; ALPINE_VERSION = ''; ALPINE_SHA256 = ''; RUNTIME_SHA256 = '' }
    foreach ($line in [IO.File]::ReadAllLines((Join-Path $patches 'baseline.env'))) {
        if ($line -match '^([A-Z0-9_]+)=(\S+)\s*$') { $pin[$Matches[1]] = $Matches[2] }
    }
    $expected = @('AppImage runtime build manifest', "upstream: $($pin.RUNTIME_REPO) tag $($pin.RUNTIME_TAG) commit $($pin.RUNTIME_COMMIT)")
    foreach ($patch in Get-ChildItem -LiteralPath $patches -Filter '*.patch' -File | Sort-Object Name) {
        $expected += "patch: $($patch.Name) sha256 $((Get-FileHash -LiteralPath $patch.FullName -Algorithm SHA256).Hash.ToLowerInvariant())"
    }
    $expected += "alpine: $($pin.ALPINE_VERSION) minirootfs sha256 $($pin.ALPINE_SHA256)", "runtime: sha256 $($pin.RUNTIME_SHA256)"
    $lines = @(if (Test-Path -LiteralPath $manifest -PathType Leaf) { [IO.File]::ReadAllLines($manifest) })
    $found = @($lines | Select-Object -First 1) + @($lines | Where-Object { $_ -cmatch '^(upstream|patch|alpine|runtime): ' } |
        ForEach-Object { $_ -creplace '^runtime: (.* )?sha256 ', 'runtime: sha256 ' })
    if (($found -join "`n") -cne ($expected -join "`n")) { return $manifest }
    return $null
}

# The build manifest of the cached runtime: its path when it is there and names the pins, copied by $Import when it is missing.
# Copies made before there were manifests have none; $null then, and the runtime still counts by its SHA-256.
function Resolve-RuntimeManifest([string]$Root, [string]$Runtime, [scriptblock]$Import) {
    $manifest = "$Runtime.manifest"
    if (-not (Test-Path -LiteralPath $manifest) -and $Import) { $null = & $Import $Runtime (Get-PinnedRuntimeSha256 $Root) }
    if (-not (Test-Path -LiteralPath $manifest -PathType Leaf)) { return $null }
    if (Get-RuntimeManifestConflict $Root $Runtime) {
        Write-Warning "$manifest is malformed or names other pins than patches\appimage-runtime."
        return $null
    }
    return $manifest
}

# cache\appimage-runtime\runtime-x86_64 when it has the pinned SHA-256 and no conflicting manifest. Otherwise $Import is
# asked to place a copy there (from a WSL packaging cache). A file with any other hash is deleted, with its manifest; the
# reviewed runtime beside a conflicting manifest is kept but not used. $null when there is nothing to use.
function Resolve-ReviewedRuntime([string]$Root, [scriptblock]$Import) {
    $sha256 = Get-PinnedRuntimeSha256 $Root
    $file = Join-Path $Root 'cache\appimage-runtime\runtime-x86_64'
    foreach ($attempt in 'cached', 'imported') {
        if ($attempt -eq 'imported') {
            if (-not $Import) { break }
            New-Item -ItemType Directory -Force (Split-Path $file -Parent) | Out-Null
            & $Import $file $sha256
        }
        if (-not (Test-PinnedRuntime $file $sha256)) {
            Remove-Item -LiteralPath $file, "$file.manifest" -ErrorAction SilentlyContinue
            continue
        }
        $conflict = Get-RuntimeManifestConflict $Root $file
        if (-not $conflict) { return $file }
        Write-Warning "$conflict is malformed or names other pins than patches\appimage-runtime; the runtime beside it is not used."
    }
    return $null
}

# The lines Git answers with; $null when it is not here or cannot tell.
function Get-GitLines([string]$Root, [string[]]$Arguments) {
    if (-not (Get-Command git -ErrorAction SilentlyContinue)) { return $null }
    $ErrorActionPreference = 'Continue'
    $lines = @(& git -C $Root @Arguments 2>$null)
    if ($LASTEXITCODE -ne 0) { return $null }
    return , $lines
}

# The published versions and their commits, from the tags this copy of the repository has; $null when Git cannot tell.
function Get-PublishedVersions([string]$Root) {
    $lines = Get-GitLines $Root @('for-each-ref', '--format=%(refname:strip=2) %(objectname) %(*objectname)', 'refs/tags')
    if ($null -eq $lines) { return $null }
    $versions = @{}
    foreach ($line in $lines) {
        $name, $object, $commit = "$line" -split ' '
        if ($name -match '^v(\d+\.\d+\.\d+)$') { $versions[$Matches[1]] = if ($commit) { $commit } else { $object } }
    }
    return $versions
}

# Why a version cannot be packaged from this commit; $null when it can.
function Get-PublishedVersionProblem([string]$Version, [hashtable]$Published, [string]$Head) {
    if ($Published.ContainsKey($Version)) {
        if ($Published[$Version] -eq $Head) { return $null }
        return "Version $Version was already published from another commit. Raise the project VERSION in CMakeLists.txt."
    }
    $newest = $Published.Keys | Sort-Object { [version]$_ } | Select-Object -Last 1
    if ($newest -and [version]$Version -lt [version]$newest) { return "Version $Version is older than the published $newest." }
    return $null
}
