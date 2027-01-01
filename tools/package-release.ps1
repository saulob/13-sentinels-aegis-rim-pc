<#
.SYNOPSIS
  Prepares the complete release in dist\: the Windows x64 ZIP and the Linux x86_64 AppImage, each with its .sha256
  file, and dist\release-notes-v<version>.md. Local only: nothing is published, tagged or uploaded. dist\ changes only when
  the whole run passed; the packages it replaces stay in build\release\replaced.
.DESCRIPTION
  1. Windows: tools\package.ps1 (build, package, release folder checks), tools\test.ps1 (every headless test) and the
     Windows feature contract (tsr-platform-parity-tests --contract).
  2. Linux: tools/package-release-linux.sh through wsl.exe (build, every headless Linux test, the Linux feature contract,
     the packaging script's self-test, tools/package-linux.sh with its AppDir and AppImage checks).
  3. Gates: both .sha256 files match their artifacts, the Windows release folder is checked again, every name and
     contract carries the one project VERSION, and the Windows and Linux feature contracts are identical.
  4. dist\release-notes-v<version>.md from packaging\release-notes.md, with the SHA-256 of the two packages and the links to
     the reports of those SHA-256. Local only, in build\release: package-manifest-v<version>.json (every file of both
     packages with its SHA-256 and origin, the sources, the tools) and maintainer-report-v<version>.txt.
  Both platforms run even if the first fails, so one run shows every problem; the release counts as prepared only when
  everything passed. The scans come next, by hand (docs\RELEASE_SECURITY.md): do not publish before they are complete.

  The Linux side needs the WSL2 distribution UbuntuBuild: Ubuntu 20.04, the AppImage's glibc baseline, provisioned once
  for all projects (ubuntu-build/docs/MIGRATION.md; ub-doctor checks it). -WslDistro names another Ubuntu 20.04
  distribution prepared by packaging/linux/ci-deps.sh. No other one is tried when it is missing, and nothing is installed
  in it.

  Inputs kept in the ignored cache\ folder (tools\release-inputs.ps1): cache\test-images\<build>\boot.bin, the real
  boot images of the nine builds, completed from game\image and build\image; and cache\appimage-runtime\runtime-x86_64,
  the reviewed AppImage runtime, used only with the SHA-256 pinned in patches\appimage-runtime\baseline.env and, when
  missing, copied from the runtime store of UbuntuBuild or a WSL packaging cache that holds the same file.
.PARAMETER TestImages
  Another folder with the nine builds' boot images (<folder>\CUSA19610-1.00\boot.bin and so on), every one present.
  Defaults to $env:TSR_TEST_IMAGES, else cache\test-images.
.PARAMETER NoTestImages
  Prepare the release without the real-image checks (not for a published release).
.PARAMETER Clean
  Clean build for both platforms.
.PARAMETER SkipBuild
  Package the existing builds of both platforms (their tests are not run again).
.PARAMETER SkipTests
  Compile both platforms and package them, without running any automated test again. Every check of the packages
  themselves stays. dist\ changes only when both packages passed them. Has limits, a progress area and a log of its own
  in build\logs\release; docs\LINUX.md compares it with -SkipBuild, which cannot be used with it.
.PARAMETER LinuxOnly
  With -SkipTests: compiles and packages only the AppImage, and replaces only it, its .sha256, its symbols and the
  release notes. The Windows ZIP in dist\ is read, never built or written, and must be the same bytes afterwards. The
  feature contract of Linux is held against the one Windows wrote for the last release.
.PARAMETER NotesOnly
  Builds, tests and packages nothing: checks the finished packages in dist\ and writes only their notes again. Packages
  made before there was a manifest get one, after the existing builds gave exactly their files once more.
.PARAMETER VerifyOnly
  Checks the finished packages in dist\, their notes and their manifest, and changes none of them.
.PARAMETER WslDistro
  The WSL distribution to build in (default UbuntuBuild).
.EXAMPLE
  .\tools\package-release.ps1
.EXAMPLE
  .\tools\package-release.ps1 -SkipTests
.EXAMPLE
  .\tools\package-release.ps1 -LinuxOnly -SkipTests
.EXAMPLE
  .\tools\package-release.ps1 -NotesOnly
#>
[CmdletBinding()]
param(
    [string]$TestImages = $env:TSR_TEST_IMAGES,
    [switch]$NoTestImages,
    [switch]$Clean,
    [switch]$SkipBuild,
    [switch]$SkipTests,
    [switch]$LinuxOnly,
    [switch]$NotesOnly,
    [switch]$VerifyOnly,
    [ValidateNotNullOrEmpty()][string]$WslDistro = 'UbuntuBuild'
)

. (Join-Path $PSScriptRoot '_common.ps1')
. (Join-Path $PSScriptRoot 'release-inputs.ps1')
. (Join-Path $PSScriptRoot 'package-manifest.ps1')
. (Join-Path $PSScriptRoot 'release-run.ps1')
$finished = $NotesOnly -or $VerifyOnly

# An error nobody expected must not leave the exit code of the last program behind.
trap {
    if ($SkipTests -or $finished) { Stop-Tool $_.Exception.Message }
    Write-Host "error: $($_.Exception.Message)" -ForegroundColor Red
    Write-Host 'RELEASE NOT PREPARED' -ForegroundColor Red
    exit 1
}

if ($SkipTests -or $finished) {
    if ($finished) { Set-FinishedStages $NotesOnly } elseif ($LinuxOnly) { Set-LinuxOnlyStages }
    if (-not $env:TSR_RELEASE_RUN) {
        $forwarded = foreach ($name in $PSBoundParameters.Keys) {
            $value = $PSBoundParameters[$name]
            if ($value -isnot [switch]) { "-$name"; "$value" } elseif ($value) { "-$name" }
        }
        exit (Invoke-ReleaseRun $PSCommandPath @($forwarded))
    }
    try { [Console]::OutputEncoding = New-Object Text.UTF8Encoding($false) } catch { $null = $_ }
    # Windows PowerShell breaks a captured line at the width of its hidden console; summary.txt has it whole.
    function Stop-Tool([string]$Text) {
        [IO.File]::WriteAllLines((Join-Path $env:TSR_RELEASE_RUN 'summary.txt'), [string[]]@("error: $Text", $script:ReleaseFailed))
        Write-Host "error: $Text" -ForegroundColor Red
        exit 1
    }
    if ($SkipBuild) { Stop-Tool '-SkipTests compiles both platforms and -SkipBuild packages the existing builds: choose one of them' }
    if ($finished -and ($SkipTests -or $SkipBuild -or $Clean -or ($NotesOnly -and $VerifyOnly))) { Stop-Tool '-NotesOnly and -VerifyOnly build nothing: give one of them without -SkipTests, -SkipBuild or -Clean' }
}

if ($LinuxOnly -and -not $SkipTests) { Stop-Tool '-LinuxOnly compiles and packages the AppImage without the tests: give it with -SkipTests' }

$root = $script:RepoRoot
$cmake = Get-Content -LiteralPath (Join-Path $root 'CMakeLists.txt') -Raw
if ($cmake -notmatch '(?m)^project\(thirteen_sentinels_aegis_rim_pc VERSION ([0-9]+\.[0-9]+\.[0-9]+)') { Stop-Tool 'project VERSION not found in CMakeLists.txt' }
$version = $Matches[1]
$published = Get-PublishedVersions $root
if ($null -ne $published -and -not $finished) {
    $versionProblem = Get-PublishedVersionProblem $version $published "$(Get-GitLines $root @('rev-parse', 'HEAD'))"
    if ($versionProblem) { Stop-Tool $versionProblem }
}
$final = Join-Path $root 'dist'
$release = Join-Path $root 'build\release'
$dist = if ($finished) { $final } else { Join-Path $release 'staging' }
$windowsName = "13SentinelsAegisRimPC-v$version-windows-x64"
$linuxName = "13SentinelsAegisRimPC-v$version-x86_64"
$windowsFiles = @("$windowsName.zip", "$windowsName.zip.sha256")
$linuxFiles = @("$linuxName.AppImage", "$linuxName.AppImage.sha256")
$windowsContract = Join-Path $release 'feature-contract-windows.txt'
$linuxContract = Join-Path $release 'feature-contract-linux.txt'
$notesFile = Join-Path $dist "release-notes-v$version.md"
$stage = Join-Path $dist $windowsName
$programs = @('13_sentinels_aegis_rim.exe', 'trg-updater.exe')

$manifestFile = Join-Path $release "package-manifest-v$version.json"
$reportFile = Join-Path $release "maintainer-report-v$version.txt"
$records = [ordered]@{ "$windowsName.zip" = (Join-Path $release 'package-record-windows.txt'); "$linuxName.AppImage" = (Join-Path $release 'package-record-linux.txt') }

$nineBuilds = $script:NineBuilds
if ($NoTestImages -or $finished) {
    $TestImages = ''
} else {
    try { $TestImages = Resolve-TestImages $root $TestImages } catch { Stop-Tool $_.Exception.Message }
    if (-not $TestImages) {
        $absent = Get-MissingTestImages (Join-Path $root 'cache\test-images')
        Stop-Tool "No real boot image of $($absent -join ', ') in cache\test-images, game\image or build\image. Install those builds with the launcher, which makes their boot images, or give -TestImages."
    }
}

function Test-Checksum([string]$Artifact, [string]$Checksum) {
    $line = (Get-Content -LiteralPath $Checksum -TotalCount 1)
    if ($line -notmatch '^([0-9a-f]{64})  (.+)$') { return "$(Split-Path $Checksum -Leaf) is not '<sha256>  <file name>'" }
    if ($Matches[2] -ne (Split-Path $Artifact -Leaf)) { return "$(Split-Path $Checksum -Leaf) names $($Matches[2])" }
    $actual = (Get-FileHash -LiteralPath $Artifact -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($actual -ne $Matches[1]) { return "$(Split-Path $Checksum -Leaf) does not match the file" }
    return $null
}

function Test-Artifacts([string[]]$Files, [string]$Folder = $dist) {
    $problems = New-Object System.Collections.Generic.List[string]
    foreach ($file in $Files) {
        if (-not (Test-Path -LiteralPath (Join-Path $Folder $file) -PathType Leaf)) { $problems.Add("missing: $file") }
    }
    if ($problems.Count -eq 0) {
        $problem = Test-Checksum (Join-Path $Folder $Files[0]) (Join-Path $Folder $Files[1])
        if ($problem) { $problems.Add($problem) }
    }
    return $problems
}

function Remove-Artifacts([string[]]$Files) {
    foreach ($file in $Files) { Remove-Item -LiteralPath (Join-Path $dist $file) -ErrorAction SilentlyContinue }
}

function Get-Sha256([string]$Path) { (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant() }

# The Windows ZIP and its .sha256 as -LinuxOnly found them; it must leave them so.
function Get-FrozenState {
    $zip = Join-Path $final "$windowsName.zip"
    return "$(Get-Sha256 $zip) $([IO.File]::ReadAllText("$zip.sha256"))"
}

function Get-LinuxPath([string]$Path) { (& wsl.exe -d $WslDistro --exec /usr/bin/wslpath -a -u $Path | Out-String).Trim() }

# tools\import-appimage-runtime.sh, for the runtime itself or only its build manifest.
function Import-Runtime([string]$File, [string]$Sha256, [string[]]$More = @()) {
    & wsl.exe -d $WslDistro --exec /bin/bash "$(Get-LinuxPath $root)/tools/import-appimage-runtime.sh" $Sha256 (Get-LinuxPath $File) @More | Out-Host
}

# What the manifest and the maintainer's report tell besides the files.
function Get-ReleaseFacts([string]$Made, $Sources) {
    $runtime = Join-Path $root 'cache\appimage-runtime\runtime-x86_64'
    $status = Get-GitLines $root @('status', '--porcelain')
    return @{
        Version = $version; Recorded = (Get-Date).ToString('yyyy-MM-dd HH:mm:ss zzz'); Made = $Made; Sources = $Sources; Manifest = $manifestFile
        Commit = "$(Get-GitLines $root @('rev-parse', 'HEAD'))"; Changes = @($status | Where-Object { $_ })
        Runtime = (Get-RuntimeFacts $root $(if ((Test-Path -LiteralPath $runtime) -and -not (Get-RuntimeManifestConflict $root $runtime) -and (Test-Path -LiteralPath "$runtime.manifest")) { "$runtime.manifest" }))
    }
}

# Both records, or what is wrong with them in $problems.
function Read-Records([Collections.IDictionary]$Hashes, [Collections.Generic.List[string]]$Problems, [bool]$WithOrigins) {
    foreach ($name in $records.Keys) {
        if (-not (Test-Path -LiteralPath $records[$name] -PathType Leaf)) { $Problems.Add("no record of $name was written"); continue }
        $record = Read-PackageRecord $records[$name]
        if ($LinuxOnly -and $name -like '*.zip') { Restore-RecordOrigins $record $priorManifest }
        $pin = if ($name -like '*.AppImage') { Get-PinnedRuntimeSha256 $root } else { '' }
        foreach ($problem in Get-RecordProblems $record $name $Hashes[$name] $pin) { if ($WithOrigins -or $problem -notlike 'no origin is known*') { $Problems.Add($problem) } }
        $record
    }
}

function Get-ProgramHashes($WindowsRecord) {
    $sums = [ordered]@{}
    foreach ($program in $programs) { $sums[$program] = $WindowsRecord.Files[$program].sha256 }
    return $sums
}

# The finished packages in dist: read, never started or changed. Without a manifest the existing builds have to give the
# same files once more, which tells the origin of each; then the manifest is written.
function Invoke-FinishedPackages {
    $problems = New-Object Collections.Generic.List[string]
    $lines = New-Object Collections.Generic.List[string]
    $recorded = Test-Path -LiteralPath $manifestFile -PathType Leaf
    $compare = $NotesOnly -and -not $recorded
    if (-not $recorded -and -not $compare) { $problems.Add("$(Split-Path $manifestFile -Leaf) is missing in build\release; -NotesOnly records the packages after checking them") }
    New-Item -ItemType Directory -Force $release | Out-Null
    Remove-Item -LiteralPath @($records.Values) -ErrorAction SilentlyContinue

    Write-Step "Checking the finished Windows ZIP$(if ($compare) { ' and comparing it with the existing build' })"
    $hashes = [ordered]@{}
    $known = $problems.Count
    $problems.AddRange([string[]]@(Test-Artifacts $windowsFiles))
    $problems.AddRange([string[]]@(Test-Artifacts $linuxFiles))
    if ($problems.Count -gt $known) { return , $problems }
    foreach ($name in $records.Keys) { $hashes[$name] = Get-Sha256 (Join-Path $final $name) }
    $option = if ($compare) { '-Compare' } else { '-VerifyOnly' }
    & $powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'package.ps1') $option (Join-Path $final "$windowsName.zip") -RecordFile $records["$windowsName.zip"] | Out-Host
    if ($LASTEXITCODE -ne 0) { $problems.Add("$windowsName.zip did not pass tools\package.ps1 $option") }

    Write-Step "Checking the finished Linux AppImage$(if ($compare) { ' and comparing it with the existing build' })"
    if (-not (Get-Command wsl.exe -ErrorAction SilentlyContinue)) { $problems.Add("wsl.exe was not found; the AppImage is checked in $WslDistro"); return , $problems }
    $cached = Join-Path $root 'cache\appimage-runtime\runtime-x86_64'
    if ($NotesOnly -and (Test-PinnedRuntime $cached (Get-PinnedRuntimeSha256 $root))) {
        if (-not (Resolve-RuntimeManifest $root $cached { param($File, $Sha256) Import-Runtime $File $Sha256 '--manifest' })) { Write-Warn 'AppImage runtime: no build manifest was found for the cached copy; it counts by its pinned SHA-256' }
    }
    $limits = @(Get-LinuxReleaseLimits)
    & wsl.exe -d $WslDistro --exec /usr/bin/env @limits /bin/bash "$(Get-LinuxPath $root)/tools/package-release-linux.sh" $(if ($compare) { '--compare' } else { '--verify' }) (Get-LinuxPath (Join-Path $final "$linuxName.AppImage")) | Out-Host
    if ($LASTEXITCODE -ne 0) { $problems.Add("$linuxName.AppImage did not pass tools/package-release-linux.sh (exit $LASTEXITCODE)") }
    if ($problems.Count) { return , $problems }

    Write-Step 'Package manifest and release notes'
    $read = @(Read-Records $hashes $problems $compare)
    if ($problems.Count) { return , $problems }
    $sources = Get-ReleaseSources $root
    $made = 'recorded after the packaging: the existing builds gave exactly the files of both packages; commit, changes and sources are those of that moment'
    $facts = Get-ReleaseFacts $made $sources
    if ($compare) { $manifestText = New-PackageManifest $version $read $facts | ConvertTo-Json -Depth 6; $manifest = $manifestText | ConvertFrom-Json }
    else { $manifest = Read-PackageManifest $manifestFile; $facts.Made = Get-JsonField $manifest 'made' }
    $problems.AddRange([string[]]@(Get-ManifestProblems $manifest $version $read (Get-PinnedRuntimeSha256 $root)))
    $notesText = if ($NotesOnly) { Get-ReleaseNotes (Read-Utf8 (Join-Path $root 'packaging\release-notes.md')) $version $hashes["$windowsName.zip"] $hashes["$linuxName.AppImage"] }
                 elseif (Test-Path -LiteralPath $notesFile) { Read-Utf8 $notesFile } else { '' }
    foreach ($problem in Get-NotesProblems $notesText $hashes) { $problems.Add("release notes: $problem") }
    foreach ($name in $hashes.Keys) { if ((Get-Sha256 (Join-Path $final $name)) -cne $hashes[$name]) { $problems.Add("$name changed while it was checked") } }
    if ($problems.Count) { return , $problems }

    $validation = Get-LastValidationText $root
    $lines.Add("Version: $version")
    $lines.Add('Build, tests and packaging: NOT RUN')
    $lines.Add("Last validation: $validation")
    foreach ($name in $hashes.Keys) { $lines.Add("$($name): checked, SHA-256 $($hashes[$name])") }
    if ($compare) { Write-Whole $manifestFile $manifestText }
    if ($NotesOnly) {
        $facts.Hashes, $facts.Programs = $hashes, (Get-ProgramHashes $read[0])
        $facts.Checked = @('both packages against their .sha256 files, the release rules and the manifest', 'the runtime of the AppImage against its pin', 'the release notes against both packages')
        $facts.Tests = @('not run', "last validation, an earlier run: $validation")
        Write-Whole $reportFile ((@(Get-MaintainerReport $facts) -join "`n") + "`n")
        Write-Whole $notesFile $notesText
        $lines.Add("Release notes: written, $notesFile")
        $lines.Add("Maintainer's report: $reportFile")
    }
    $lines.Add("Manifest: $(if ($compare) { 'written' } else { 'matches' }), $manifestFile")
    $lines.Add('PACKAGES CONFIRMED (nothing was built, published or sent; both packages are unchanged)')
    [IO.File]::WriteAllLines((Join-Path $env:TSR_RELEASE_RUN 'summary.txt'), $lines)
    return , $problems
}

if ($finished) {
    $powershell = (Get-Process -Id $PID).Path
    $problems = Invoke-FinishedPackages
    if (-not $problems.Count) { exit 0 }
    [IO.File]::WriteAllLines((Join-Path $env:TSR_RELEASE_RUN 'summary.txt'), [string[]](@($problems | ForEach-Object { "error: $_" }) + $script:ReleaseFailed))
    exit 1
}

$contractResult = if ($SkipTests) { 'Windows contract' } else { 'Windows tests' }
$results = [ordered]@{ 'Published versions' = ($null -ne $published) }
if (-not $LinuxOnly) { $results['Windows package'] = $false; $results[$contractResult] = $false }
foreach ($key in 'Linux AppImage', 'Parity gate', 'Release notes', 'Package manifest') { $results[$key] = $false }
$notes = New-Object System.Collections.Generic.List[string]
if ($null -eq $published) { $notes.Add('Published versions: Git did not tell them, so a published version could be packaged again') }
$powershell = (Get-Process -Id $PID).Path

$title = if ($LinuxOnly) { 'the Linux AppImage' } else { 'release packages for Windows and Linux' }
Write-Step "13 Sentinels: Aegis Rim PC Port $version - $title (local only)"
if ($TestImages) { Write-Host "Real boot images: $TestImages" } else { Write-Warn 'Real boot images: not checked (-NoTestImages)' }
if ($SkipTests) {
    Write-Host 'Automated tests: NOT RUN in this release, by request (-SkipTests)'
    $validation = Get-LastValidationText $root
    Write-Host "Last validation: $validation"
    $sources = Get-ReleaseSources $root
    Write-Host "Sources: $($sources.Count) files"
}
Remove-Entry $dist
New-Item -ItemType Directory -Force $dist, $release | Out-Null
$stale = @($linuxContract, $records["$linuxName.AppImage"])
if (-not $LinuxOnly) { $stale += $windowsContract, $records["$windowsName.zip"] }
Remove-Item -LiteralPath $stale -ErrorAction SilentlyContinue

if ($LinuxOnly) {
    Write-Step 'Reading the frozen Windows ZIP (checked and recorded; nothing of Windows is built or written)'
    $problems = @(Test-Artifacts $windowsFiles $final)
    if ($problems.Count) { Stop-Tool "-LinuxOnly keeps the Windows ZIP of dist as it is: $($problems -join '; ')" }
    if (-not (Test-Path -LiteralPath $windowsContract -PathType Leaf)) { Stop-Tool "$windowsContract is missing: the Windows release that made the ZIP wrote it, and Linux is held against it" }
    $frozen = Get-FrozenState
    $priorManifest = if (Test-Path -LiteralPath $manifestFile -PathType Leaf) { Read-PackageManifest $manifestFile }
    Remove-Item -LiteralPath $records["$windowsName.zip"] -ErrorAction SilentlyContinue
    & $powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'package.ps1') -VerifyOnly (Join-Path $final "$windowsName.zip") -RecordFile $records["$windowsName.zip"] | Out-Host
    if ($LASTEXITCODE -ne 0) { Stop-Tool "$windowsName.zip did not pass tools\package.ps1 -VerifyOnly" }
} else {
    # Windows x64
    Write-Step 'Windows x64 ZIP (tools\package.ps1)'
    Remove-Artifacts $windowsFiles
    $windowsArgs = @('-OutputFolder', $dist)
    if ($Clean) { $windowsArgs += '-Clean' }
    if ($SkipBuild) { $windowsArgs += '-SkipBuild' }
    if ($SkipTests) {
        $windowsArgs += '-SkipTests'
        $env:TSR_COMPILE_JOBS = Get-ReleaseJobs
        Write-Host "Compilers: $env:TSR_COMPILE_JOBS"
    }
    & $powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'package.ps1') @windowsArgs
    $windowsProblems = @()
    if ($LASTEXITCODE -ne 0) { $windowsProblems += "tools\package.ps1 failed (exit $LASTEXITCODE)" }
    else {
        $windowsProblems = @(Test-Artifacts $windowsFiles)
        & $powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'package.ps1') -VerifyOnly $stage
        if ($LASTEXITCODE -ne 0) { $windowsProblems += "the release folder $stage did not pass tools\package.ps1 -VerifyOnly" }
        foreach ($program in $programs) {
            if (-not (Test-Path -LiteralPath (Join-Path $stage $program) -PathType Leaf)) { $windowsProblems += "missing in the release folder: $program" }
        }
        $built = (Get-Item -LiteralPath (Join-Path $stage '13_sentinels_aegis_rim.exe') -ErrorAction SilentlyContinue).VersionInfo.ProductVersion
        if ($built -ne $version) { $windowsProblems += "13_sentinels_aegis_rim.exe is version '$built', CMakeLists.txt says $version" }
    }
    $results['Windows package'] = ($windowsProblems.Count -eq 0)
    foreach ($problem in $windowsProblems) { $notes.Add("Windows: $problem") }

    Write-Step $(if ($SkipTests) { 'Windows feature contract (tests: not run, -SkipTests)' } else { 'Windows headless tests (tools\test.ps1) and the Windows feature contract' })
    $testProblems = @()
    $previousImages = $env:TSR_TEST_IMAGES
    try {
        if ($TestImages) { $env:TSR_TEST_IMAGES = $TestImages } else { Remove-Item Env:\TSR_TEST_IMAGES -ErrorAction SilentlyContinue }
        if ($SkipBuild) {
            Write-Host 'Skipped with -SkipBuild: the existing Windows tests are not run again.'
        } elseif ($SkipTests) {
            $env:PATH = "$((Resolve-Toolchain 'auto').Bin);$env:PATH"
            & ninja -C (Join-Path $root 'build\cmake\clang64') -j $env:TSR_COMPILE_JOBS tsr-platform-parity-tests | Out-Host
            if ($LASTEXITCODE -ne 0) { $testProblems += "the program that writes the feature contract did not build (exit $LASTEXITCODE)" }
        } else {
            & $powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'test.ps1')
            if ($LASTEXITCODE -ne 0) { $testProblems += "tools\test.ps1 failed (exit $LASTEXITCODE)" }
        }
        $parity = Join-Path $root 'build\cmake\clang64\bin\tsr-platform-parity-tests.exe'
        if ($SkipTests -and $testProblems.Count) { Write-Host 'No older program writes the contract in its place.' }
        elseif (-not (Test-Path -LiteralPath $parity)) { $testProblems += "missing $parity (run without -SkipBuild)" }
        else {
            $tc = Resolve-Toolchain 'auto'
            $savedPath = $env:PATH
            $env:PATH = "$($tc.Bin);$env:PATH"
            Push-Location (Split-Path $parity -Parent)
            $contractOption = if ($SkipTests) { '--contract-only' } else { '--contract' }
            try { & $parity $contractOption $windowsContract | Out-Host } finally { Pop-Location; $env:PATH = $savedPath }
            if ($LASTEXITCODE -ne 0) { $testProblems += "tsr-platform-parity-tests failed on Windows (exit $LASTEXITCODE)" }
        }
    } finally {
        if ($null -eq $previousImages) { Remove-Item Env:\TSR_TEST_IMAGES -ErrorAction SilentlyContinue } else { $env:TSR_TEST_IMAGES = $previousImages }
    }
    $results[$contractResult] = ($testProblems.Count -eq 0)
    foreach ($problem in $testProblems) { $notes.Add("Windows: $problem") }
}

# Linux x86_64 through WSL
Write-Step 'Linux x86_64 AppImage (tools\package-release-linux.sh in WSL)'
Remove-Artifacts $linuxFiles
$wslArgs = @('-d', $WslDistro)
$linuxProblems = @()
$wslHint = if ($WslDistro -eq 'UbuntuBuild') {
    'UbuntuBuild is provisioned once for all projects (ubuntu-build/docs/MIGRATION.md; check it with ub-doctor); -WslDistro names another Ubuntu 20.04 distribution, prepared as docs\LINUX.md describes.'
} else {
    "Prepare $WslDistro once as docs\LINUX.md describes (packaging/linux/ci-deps.sh)."
}
if (-not (Get-Command wsl.exe -ErrorAction SilentlyContinue)) {
    $linuxProblems += "wsl.exe was not found. The AppImage is built in the WSL2 distribution $WslDistro. $wslHint"
} else {
    $probe = & {
        $ErrorActionPreference = 'Continue'
        & wsl.exe @wslArgs --exec /bin/sh -c '. /etc/os-release; echo $(uname -sm) $VERSION_ID' 2>&1
    }
    if ($LASTEXITCODE -ne 0 -or "$probe" -notmatch 'Linux x86_64 20\.04') {
        $linuxProblems += "WSL distribution $WslDistro is not a usable Ubuntu 20.04 ($(("$probe" -replace '\0', '').Trim())). $wslHint"
    } else {
        $repoWsl = (& wsl.exe @wslArgs --exec /usr/bin/wslpath -a -u $root | Out-String).Trim()
        $imagesWsl = if ($TestImages) { (& wsl.exe @wslArgs --exec /usr/bin/wslpath -a -u $TestImages | Out-String).Trim() } else { '' }
        if (-not $repoWsl -or ($TestImages -and -not $imagesWsl)) {
            $linuxProblems += 'wslpath could not convert the repository or test image path.'
        } else {
            $runtime = Resolve-ReviewedRuntime $root { param($File, $Sha256) Import-Runtime $File $Sha256 }
            if ($runtime) { $null = Resolve-RuntimeManifest $root $runtime { param($File, $Sha256) Import-Runtime $File $Sha256 '--manifest' } }
            $runtimeWsl = ''
            if ($runtime) {
                $runtimeWsl = (& wsl.exe @wslArgs --exec /usr/bin/wslpath -a -u $runtime | Out-String).Trim()
                Write-Host "AppImage runtime: $runtime (the pinned SHA-256 $(Get-PinnedRuntimeSha256 $root))"
            } else {
                Write-Warn 'AppImage runtime: no reviewed copy found; tools/build-appimage-runtime.sh builds one and refuses it unless it has the pinned SHA-256.'
            }
            $linuxArgs = @()
            if ($Clean) { $linuxArgs += '--clean' }
            if ($SkipBuild) { $linuxArgs += '--skip-build' }
            $testPaths = @()
            if ($SkipTests) {
                $linuxArgs += '--skip-tests', '--out-dir'
                $testPaths = @(Get-LinuxReleaseLimits)
            } else {
                $linuxArgs += '--out-dir'
                if (-not $SkipBuild) {
                    $real = Get-ReleaseTestPaths $root
                    foreach ($name in $real.Keys) { $testPaths += "$name=$((& wsl.exe @wslArgs --exec /usr/bin/wslpath -a -u $real[$name] | Out-String).Trim())" }
                }
            }
            $linuxArgs += (& wsl.exe @wslArgs --exec /usr/bin/wslpath -a -u $dist | Out-String).Trim()
            & wsl.exe @wslArgs --exec /usr/bin/env "TSR_TEST_IMAGES=$imagesWsl" "TSR_APPIMAGE_RUNTIME=$runtimeWsl" @testPaths /bin/bash "$repoWsl/tools/package-release-linux.sh" @linuxArgs
            if ($LASTEXITCODE -ne 0) {
                $linuxProblems += "tools/package-release-linux.sh failed (exit $LASTEXITCODE). If it listed missing tools: $wslHint"
            } else {
                $linuxProblems = @(Test-Artifacts $linuxFiles)
            }
        }
    }
}
$results['Linux AppImage'] = ($linuxProblems.Count -eq 0)
foreach ($problem in $linuxProblems) { $notes.Add("Linux: $problem") }

# The two platforms offer the same features: their contracts, computed from the same tables, must be identical.
Write-Step 'Parity gate: the Windows and Linux feature contracts'
$parityProblems = @()
foreach ($contract in @($windowsContract, $linuxContract)) {
    if (-not (Test-Path -LiteralPath $contract -PathType Leaf)) { $parityProblems += "missing $(Split-Path $contract -Leaf)" }
}
if ($parityProblems.Count -eq 0) {
    $windowsText = [IO.File]::ReadAllText($windowsContract)
    $linuxText = [IO.File]::ReadAllText($linuxContract)
    if ($windowsText -ne $linuxText) {
        $difference = Compare-Object ($windowsText -split "`n") ($linuxText -split "`n") | Select-Object -First 8
        foreach ($line in $difference) { $parityProblems += "only on $(if ($line.SideIndicator -eq '<=') { 'Windows' } else { 'Linux' }): $($line.InputObject)" }
    }
    if (-not $windowsText.StartsWith("port $version`n")) { $parityProblems += "the feature contract is not for version $version" }
    $builds = @([regex]::Matches($windowsText, '(?m)^build (\S+)') | ForEach-Object { $_.Groups[1].Value })
    if ((($builds | Sort-Object) -join ',') -ne (($nineBuilds | Sort-Object) -join ',')) { $parityProblems += "the contract covers $($builds -join ', ')" }
    $imageLines = ([regex]::Matches($windowsText, '(?m)^  image\.identity ')).Count
    if ($TestImages -and $imageLines -ne $nineBuilds.Count) { $parityProblems += "the contract holds real-image checks of $imageLines of $($nineBuilds.Count) builds" }
    if ($parityProblems.Count -eq 0) { Write-Ok "Windows and Linux feature contracts are identical (sha256 $((Get-FileHash -LiteralPath $windowsContract -Algorithm SHA256).Hash.ToLowerInvariant()))" }
}
$results['Parity gate'] = ($parityProblems.Count -eq 0)
foreach ($problem in $parityProblems) { $notes.Add("Parity: $problem") }

$hashes = [ordered]@{}
if (($LinuxOnly -or $results['Windows package']) -and $results['Linux AppImage']) {
    Write-Step "Release notes ($(Split-Path $notesFile -Leaf))"
    $hashes["$windowsName.zip"] = Get-Sha256 (Join-Path $(if ($LinuxOnly) { $final } else { $dist }) "$windowsName.zip")
    $hashes["$linuxName.AppImage"] = Get-Sha256 (Join-Path $dist "$linuxName.AppImage")
    $notesText = Get-ReleaseNotes (Read-Utf8 (Join-Path $root 'packaging\release-notes.md')) $version $hashes["$windowsName.zip"] $hashes["$linuxName.AppImage"]
    $problems = @(Get-NotesProblems $notesText $hashes)
    foreach ($problem in $problems) { $notes.Add("Release notes: $problem") }
    $results['Release notes'] = $problems.Count -eq 0
    if ($results['Release notes']) { Write-Whole $notesFile $notesText }
    if (-not $SkipTests) { $sources = Get-ReleaseSources $root; $validation = Get-LastValidationText $root }
    $problems = New-Object Collections.Generic.List[string]
    $read = @(Read-Records $hashes $problems $true)
    if (-not $problems.Count) {
        $made = if ($LinuxOnly) { 'the AppImage with this run (-LinuxOnly); the Windows ZIP as it was, only read' } else { 'with the packages' }
        $facts = Get-ReleaseFacts $made $sources
        $manifestText = New-PackageManifest $version $read $facts | ConvertTo-Json -Depth 6
        $problems.AddRange([string[]]@(Get-ManifestProblems ($manifestText | ConvertFrom-Json) $version $read (Get-PinnedRuntimeSha256 $root)))
    }
    foreach ($problem in $problems) { $notes.Add("Manifest: $problem") }
    $results['Package manifest'] = $problems.Count -eq 0
} else {
    $notes.Add('Release notes: not written, a platform failed')
}

if ($SkipTests) {
    $changed = @(Get-ChangedSources $sources (Get-ReleaseSources $root))
    $results['Same sources'] = ($changed.Count -eq 0)
    if ($changed.Count) { $notes.Add("Sources: changed while the packages were made: $(Get-FileListText $changed)") }
}
if ($LinuxOnly) {
    $results['Windows ZIP unchanged'] = (Get-FrozenState) -ceq $frozen
    if (-not $results['Windows ZIP unchanged']) { $notes.Add('Windows: the ZIP in dist or its .sha256 changed during the run') }
}
$replaced = Join-Path $release 'replaced'
$previousImage = ''
$placed = $false
if ($results.Values -notcontains $false) {
    Write-Step 'Moving the checked files into dist'
    $names = $linuxFiles + @((Split-Path $notesFile -Leaf), "$linuxName-symbols")
    $replacing = @("$linuxName.AppImage")
    if (-not $LinuxOnly) {
        $names += $windowsFiles + @($windowsName, "$windowsName-symbols")
        $replacing += "$windowsName.zip"
    }
    try {
        $previous = Join-Path $final "$linuxName.AppImage"
        if (Test-Path -LiteralPath $previous -PathType Leaf) { $previousImage = Get-Sha256 $previous }
        Save-ReplacedPackages $final $replaced $replacing
        Move-ReleaseFiles $dist $final $names (Join-Path $release 'previous') {
            foreach ($package in "$windowsName.zip", "$linuxName.AppImage") {
                $problem = Test-Checksum (Join-Path $final $package) (Join-Path $final "$package.sha256")
                if ($problem) { throw $problem }
                if ((Get-Sha256 (Join-Path $final $package)) -ne $hashes[$package]) { throw "$package is not the file that was checked" }
            }
            if ($LinuxOnly -and (Get-FrozenState) -cne $frozen) { throw 'the Windows ZIP changed' }
        }
        $placed = $true
        Remove-Entry $dist
        $dist = $final
        $notesFile = Join-Path $dist (Split-Path $notesFile -Leaf)
    } catch { $notes.Add("dist: $($_.Exception.Message); the earlier files were put back") }
} else { $notes.Add("dist: not changed; what this run made is in $dist and is no release") }
$results['Files in dist'] = $placed

$summary = New-Object System.Collections.Generic.List[string]
function Write-Final([string]$Text, [string]$Color = '') {
    if ($Color) { Write-Host $Text -ForegroundColor $Color } else { Write-Host $Text }
    $summary.Add($Text)
}
function Save-Summary { if ($SkipTests) { [IO.File]::WriteAllLines((Join-Path $env:TSR_RELEASE_RUN 'summary.txt'), $summary) } }

Write-Final ''
if ($SkipTests) {
    Write-Final "Version: $version"
    Write-Final 'Automated tests: NOT RUN (-SkipTests)' Yellow
}
foreach ($key in $results.Keys) {
    if ($results[$key] -and $SkipBuild -and $key -eq 'Windows tests') { Write-Final 'Windows tests: NOT RUN (-SkipBuild); only the feature contract was made' Yellow }
    elseif ($results[$key]) { Write-Final ("{0}: OK" -f $key) Green }
    else { Write-Final ("{0}: FAILED" -f $key) Red }
}
if ($results.Values -contains $false) {
    Write-Final ''
    foreach ($note in $notes) { Write-Final "  $note" Red }
    Write-Final ''
    Write-Final $(if ($LinuxOnly) { $script:ReleaseFailed } else { 'RELEASE NOT PREPARED' }) Red
    Save-Summary
    exit 1
}

Write-Final ''
Write-Final $(if ($LinuxOnly) { 'LINUX PACKAGE PREPARED (nothing was published)' } else { 'RELEASE PREPARED (nothing was published)' }) Green
$made = if ($LinuxOnly) { $linuxFiles } else { $windowsFiles + $linuxFiles }
foreach ($file in $made) { Write-Final "  $(Join-Path $dist $file)$(if ($SkipTests) { " ($((Get-Item -LiteralPath (Join-Path $dist $file)).Length) bytes)" })" }
Write-Final "  $notesFile"
$symbols = @(if (-not $LinuxOnly) { Join-Path $dist "$windowsName-symbols" }) + (Join-Path $dist "$linuxName-symbols")
Write-Final "  Symbols (not for release): $($symbols -join ', ')"
Write-Final ''
Write-Final 'SHA-256 of the two packages:'
Write-Final "  Windows ZIP SHA-256:                $($hashes["$windowsName.zip"])$(if ($LinuxOnly) { ' (unchanged: read, not built or written)' })"
Write-Final "  Linux AppImage SHA-256:             $($hashes["$linuxName.AppImage"])"
if ($previousImage) { Write-Final "  Replaced AppImage SHA-256:          $previousImage (kept in $(Join-Path $replaced $previousImage))" }
$facts.Hashes, $facts.Programs = $hashes, (Get-ProgramHashes $read[0])
$facts.Checked = @($results.Keys | ForEach-Object { "$($_): OK" })
$facts.Tests = @($(if ($SkipTests) { 'not run (-SkipTests)' } elseif ($SkipBuild) { 'not run (-SkipBuild)' } else { 'run on Windows and Linux, passed' }), "last validation, an earlier run: $validation")
Write-Whole $manifestFile $manifestText
Write-Whole $reportFile ((@(Get-MaintainerReport $facts) -join "`n") + "`n")
Write-Final ''
Write-Final "Manifest (local): $manifestFile"
Write-Final "Maintainer's report (local), with what is left before publishing: $reportFile" Yellow
if ($SkipTests) {
    Write-Final "Last validation (an earlier run): $validation"
    Save-Summary
}
