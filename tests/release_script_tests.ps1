# Static checks of the release and run scripts: which artifacts tools\package.ps1 hashes, that nothing is uploaded or
# published, that docs\RELEASE_SECURITY.md lists the same files, and that tools\build.ps1 -Run keeps the terminal quiet while
# the runtime still writes its log file, named at the end. Nothing is built, packaged, launched or sent.
[CmdletBinding()]
param()

$root = Split-Path -Parent $PSScriptRoot
$ErrorActionPreference = 'Stop'
. (Join-Path $root 'tools\package-manifest.ps1')

$script:checks = 0
$script:failures = 0
function Check([bool]$Passed, [string]$Name) {
    $script:checks++
    if (-not $Passed) {
        $script:failures++
        Write-Host "FAIL: $Name" -ForegroundColor Red
    }
}
function Read-Source([string]$Relative) { Get-Content -LiteralPath (Join-Path $root $Relative) -Raw }

$package = Read-Source 'tools\package.ps1'
$build = Read-Source 'tools\build.ps1'
$security = Read-Source 'docs\RELEASE_SECURITY.md'
$runtimeLog = Read-Source 'src\runtime_log.c'
$runLog = Read-Source 'tools\_run_log.ps1'

# The executables the package script stages at the top of the folder.
$null = $package -match '(?m)^\$RootFiles = @\((.+)\)\s*$'
$rootExes = @([regex]::Matches($Matches[1], "'([^']+\.exe)'") | ForEach-Object { $_.Groups[1].Value })
$null = $package -match "foreach \(\`$program in @\(([^)]*)\)\)"
$hashed = @([regex]::Matches($Matches[1], "'([^']+)'") | ForEach-Object { $_.Groups[1].Value })

function Test-ReleaseSecurity {
    Check ($rootExes.Count -ge 1) 'the package script stages at least the main executable'
    Check ($rootExes -contains '13_sentinels_aegis_rim.exe') 'the main 13 Sentinels executable is staged'
    Check ((($hashed | Sort-Object) -join ' ') -eq (($rootExes | Sort-Object) -join ' ')) 'every staged executable, and only those, is hashed'
    Check ($package -match 'Get-FileHash -LiteralPath \(Join-Path \$stage \$program\) -Algorithm SHA256') 'each executable hash is read from the staged copy that goes into the ZIP'
    Check ($package -match 'Windows ZIP SHA-256:\s+\$hash') 'the final ZIP hash is printed'
    Check ($package -match "\{0\} SHA-256: \{1\}") 'each executable hash is printed with its name'
    Check ($package -match 'docs\\RELEASE_SECURITY\.md') 'the final output points at the release security notes'
    Check ($package.IndexOf('Windows ZIP SHA-256') -gt $package.IndexOf('RELEASE PACKAGE READY')) 'the hashes are printed in the final summary'

    $hasUpdater = (Test-Path -LiteralPath (Join-Path $root 'launcher\updater')) -or ($rootExes | Where-Object { $_ -match 'updater' })
    if ($hasUpdater) {
        Check ([bool]($hashed | Where-Object { $_ -match 'updater' })) 'an updater the project ships is hashed'
    } else {
        Check (-not ($hashed | Where-Object { $_ -match 'updater' })) 'no updater hash is printed: the project ships no updater'
        Check ($package -notmatch 'trg-updater' -and $security -notmatch 'trg-updater') 'no updater is named in the package script or the notes'
    }
    $hasLinux = (Test-Path -LiteralPath (Join-Path $root 'packaging\linux')) -or (Test-Path -LiteralPath (Join-Path $root 'tools\package-linux.sh'))
    $tableRows = @($security -split "`r?`n" | Where-Object { $_ -match '^\|' })
    if ($hasLinux) {
        $combined = Read-Source 'tools\package-release.ps1'
        $linux = Read-Source 'tools\package-linux.sh'
        $notes = Read-Source 'packaging\release-notes.md'
        Check ($combined -match 'Linux AppImage SHA-256:' -and $linux -match 'Linux AppImage SHA-256:') 'the Linux AppImage the project builds is hashed'
        Check ([bool]($tableRows | Where-Object { $_ -match 'x86_64\.AppImage' })) 'the AppImage is listed in the release security notes'
        Check ($security.Contains('13SentinelsAegisRimPC-v<version>-x86_64.AppImage')) 'the release notes list the AppImage'
        $made = [ordered]@{ '13SentinelsAegisRimPC-v9.9.9-windows-x64.zip' = 'a' * 64; '13SentinelsAegisRimPC-v9.9.9-x86_64.AppImage' = 'b' * 64 }
        $problems = @(Get-NotesProblems (Get-ReleaseNotes $notes '9.9.9' ('a' * 64) ('b' * 64)) $made)
        Check (-not $problems.Count) "the release notes give the SHA-256 and the report of the ZIP and the AppImage, and of nothing else: $($problems -join '; ')"
        foreach ($program in $rootExes) {
            Check ($combined -notmatch "Write-Final .*$([regex]::Escape($program))") "the summary of the release asks for no report of $program"
        }
        Check ($notes -notmatch '(?i)launcher\.exe|_launcher\b|Windows launcher') 'the release notes name no separate launcher executable'
        Check ($notes -match 'run \*\*13_sentinels_aegis_rim\.exe\*\*') 'the release notes tell Windows players to run 13_sentinels_aegis_rim.exe'
        Check (-not $combined.Contains('LAUNCHER_EXE_SHA256') -and -not $notes.Contains('LAUNCHER_EXE_SHA256')) 'no launcher hash placeholder is filled or expected'
        Check ($combined -match 'Parity gate' -and $combined -match 'feature-contract-windows\.txt' -and $combined -match 'feature-contract-linux\.txt') 'the combined release compares the Windows and Linux feature contracts'
        Check ($combined -match "RELEASE NOT PREPARED") 'the combined release stops when a platform fails'
    } else {
        Check ($package -notmatch 'AppImage') 'no AppImage hash is printed: the project has no Linux packaging'
        Check (-not ($tableRows | Where-Object { $_ -match 'AppImage' })) 'no AppImage row in the release notes table'
    }

    foreach ($file in @('13SentinelsAegisRimPC-v<version>-windows-x64.zip') + $rootExes) {
        Check ($security.Contains($file)) "the release notes list $file"
    }
    Check ($security -match 'two files that players download, and these two are what gets scanned') 'the two packages are what gets scanned'
    Check ($security -match '(?s)## Local checks.*13_sentinels_aegis_rim\.exe.*trg-updater\.exe') 'the programs inside the ZIP are checked locally'
    Check ($security -match 'Uploads stay manual') 'the notes keep uploads manual'
}

function Test-NothingIsSent {
    foreach ($forbidden in @('Invoke-WebRequest', 'Invoke-RestMethod', 'curl ', 'wget ', 'Start-BitsTransfer', 'Net.WebClient',
            'virustotal.com', 'gh release', 'gh api', 'git tag', 'git push', 'git commit', 'Publish-')) {
        Check (-not $package.Contains($forbidden)) "package.ps1 never uses $forbidden"
    }
    foreach ($script in @('tools\package-release.ps1', 'tools\package-manifest.ps1', 'tools\release-run.ps1', 'tools\package-linux.sh', 'tools\package-release-linux.sh')) {
        if (-not (Test-Path -LiteralPath (Join-Path $root $script))) { continue }
        $text = Read-Source $script
        foreach ($forbidden in @('Invoke-WebRequest', 'Invoke-RestMethod', 'virustotal.com', 'gh release', 'gh api', 'git tag',
                'git push', 'git commit', 'git add', 'Publish-', 'api.github.com', 'uploads.github.com')) {
            Check (-not $text.Contains($forbidden)) "$script never uses $forbidden"
        }
        if ($script -notin 'tools\package-manifest.ps1', 'tools\release-run.ps1') { Check ($text -match 'nothing is published, tagged or uploaded') "$script states that it publishes nothing" }
    }
    Check ($package -match 'nothing is published, tagged or uploaded') 'package.ps1 states that it publishes nothing'
    Check ($package -match 'RELEASE PACKAGE READY \(nothing was published\)') 'the summary states that nothing was published'
    Check ($package -match 'uploads are manual') 'the summary says uploads are manual'
}

function Test-QuietRun {
    Check ($build -match '\[switch\]\$VerboseRuntime') 'build.ps1 has -VerboseRuntime'
    Check ($build.Contains('$quiet = -not ($VerboseRuntime -or $CheckImports -or $TimeoutSeconds -gt 0)')) 'the terminal is quiet unless verbose, import checks or a timed run'
    Check ($build.Contains('exit (Invoke-LoaderRun -Loader $loader -Arguments $arguments -Quiet:$quiet -TimeoutSeconds $TimeoutSeconds)')) 'a run goes through the helper that ends it with the log path, and keeps its exit code'
    Check ($runLog.Contains("RedirectStandardOutput = 'NUL'")) 'a quiet run sends the inherited stdout to NUL'
    Check ($runLog -match 'RedirectStandardError = ''\\\.\\NUL''') 'a quiet run sends stderr to NUL under a spelling Start-Process accepts'
    Check ($runLog -match 'if \(\$Quiet\) \{ \$start\.Redirect') 'only a quiet run redirects'
    Check ($build -notmatch 'Runtime logs' -and $runLog -notmatch 'Runtime logs') 'the log folder alone is no longer what a run prints'
    Check ($runLog -notmatch 'Get-ChildItem|LastWriteTime|Set-Clipboard') 'the log is not guessed from the folder, and nothing is copied to the clipboard'
    Check ($runtimeLog.Contains('freopen(path, append ? "a" : "w", stdout)')) 'the runtime still writes its log file'
    Check ($runtimeLog.Contains('freopen(path, "a", stderr)')) 'stderr, where errors and crashes go, still reaches the log file'
    Check ((Read-Source 'src\loader.c').Contains('runtime_log_report(log_path);')) 'the loader names its log to the script'
    Check ((Read-Source 'tools\build.sh').Contains('run_with_log "$loader" "${loader_args[@]}"')) 'build.sh ends a run the same way'
    Check (-not $build.Contains('-VerboseRuntime') -or $build.Contains('streams the runtime output live')) 'the verbose switch is documented'
}

function Test-PackagingReadme {
    $readme = Read-Source 'packaging\README.txt'
    Check ($readme -notmatch '(?i)game version') 'the package README names no Game version selector'
    Check ($readme -notmatch '(?i)chooses which starts') 'the package README does not say a choice decides which version starts'
    foreach ($version in @('1.00', '1.01', '1.02')) {
        Check ($readme.Contains($version)) "the package README names USA $version"
    }
    Check ($readme -match 'newest supported update') 'the package README says the newest installed supported update starts'
    Check ($readme -match 'detects the\s+installed builds by itself') 'the package README says installed builds are detected automatically'
    Check ($readme -match 'no version to pick') 'the package README says the version is not picked'
}

# The version comes from CMakeLists.txt alone: every place that names a package of this version names that one.
function Get-VersionProblems([string]$Version, [hashtable]$Texts) {
    foreach ($file in $Texts.Keys | Sort-Object) {
        foreach ($match in [regex]::Matches($Texts[$file], '13SentinelsAegisRimPC-v(\d+\.\d+\.\d+)-')) {
            if ($match.Groups[1].Value -ne $Version) { "$file names v$($match.Groups[1].Value)" }
        }
    }
    if ($Texts['README.md'] -notmatch "Version $([regex]::Escape($Version))\b") { "README.md does not name version $Version" }
    if ($Version -ne '0.1.0' -and ($Texts['README.md'] + $Texts['packaging\release-notes.md']) -match '(?i)first release') { 'a later version is called the first release' }
    foreach ($needed in 'Exclusive built-in Brazilian Portuguese translation', 'F10', 'True Ultrawide', '## New since v', '## Fixed since v') {
        if (-not $Texts['packaging\release-notes.md'].Contains($needed)) { "the release notes do not name: $needed" }
    }
}

function Test-ReleaseVersion {
    $null = (Read-Source 'CMakeLists.txt') -match 'project\(\w+ VERSION (\d+\.\d+\.\d+)'
    $version = $Matches[1]
    $texts = @{}
    foreach ($file in 'README.md', 'docs\LINUX.md', 'tools\package.ps1', 'packaging\release-notes.md', 'packaging\README.txt', 'packaging\README-linux.txt') { $texts[$file] = Read-Source $file }
    $problems = @(Get-VersionProblems $version $texts)
    Check ($problems.Count -eq 0) "one version everywhere: $($problems -join '; ')"
    Check (@(Get-VersionProblems '0.0.9' $texts).Count -gt 4) 'counterproof: another version is noticed'
    . (Join-Path $root 'tools\release-inputs.ps1')
    $tags = @{ '0.1.0' = 'aaa'; '0.2.0' = 'bbb' }
    Check (-not (Get-PublishedVersionProblem '0.3.0' $tags 'ccc') -and -not (Get-PublishedVersionProblem '0.2.0' $tags 'bbb')) 'a new version, or the tagged commit itself, can be packaged'
    Check ((Get-PublishedVersionProblem '0.2.0' $tags 'ccc') -match 'already published') 'a published version is not packaged from another commit'
    Check ((Get-PublishedVersionProblem '0.1.5' $tags 'ccc') -match 'older than') 'a version older than the published one is refused'
    Check (-not (Get-PublishedVersionProblem '0.1.0' @{} 'ccc')) 'nothing published yet'
    Check ((Read-Source 'tools\package-release.ps1').Contains('Get-PublishedVersionProblem $version $published ')) 'the release asks for it'
    $nowhere = Join-Path ([IO.Path]::GetTempPath()) ('tsr-no-repository-' + [guid]::NewGuid().ToString('n'))
    Check ($null -eq (Get-PublishedVersions $nowhere)) 'a folder Git knows nothing of is not one without versions'
    $old = $texts.Clone()
    $old['packaging\release-notes.md'] = $old['packaging\release-notes.md'] + "`n**v0.1.0 is the first release.**"
    Check (@(Get-VersionProblems $version $old).Count -gt 0) 'counterproof: notes of the first release are noticed'
    foreach ($file in 'packaging\README.txt', 'packaging\README-linux.txt') {
        Check ($texts[$file] -match 'F10 opens and closes the cheat panel' -and $texts[$file] -notmatch 'F10 opens (and closes )?the Cheats page') "$file says what F10 opens"
    }
}

Test-ReleaseSecurity
Test-ReleaseVersion
Test-NothingIsSent
Test-QuietRun
Test-PackagingReadme

if ($script:failures) {
    Write-Host "FAILED: $script:failures of $script:checks checks" -ForegroundColor Red
    exit 1
}
Write-Host "release scripts: $script:checks checks passed (hashes of the ZIP and every staged executable, nothing sent, quiet run with a log file)"
exit 0
