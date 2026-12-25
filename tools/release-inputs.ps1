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
