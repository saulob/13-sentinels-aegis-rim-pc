<#
.SYNOPSIS
  Builds and runs the focused headless tests: no window, no game launch, no audio, no network.
.DESCRIPTION
  A run takes up where the earlier ones stopped, whatever they were asked for: a test that passed, on that platform, runs
  again only when something it is made of changed since. What failed, was interrupted or never ran is run. The same command
  goes on after Ctrl+C, a closed terminal, a restart or the end of its hour. validation.log names every result that was kept,
  with its run, and why each of the others is repeated. Each result is on the disk before the next test starts.

  A run never takes the computer over: at most four compilers and two programs, over Windows and UbuntuBuild together; a
  quarter of the processors and 12 GB of memory in all; below normal priority. How much of that it uses follows the memory
  that is available, looked at all the time: with less it runs less at once, with more it takes it up again, and no
  program has to be closed for it. When nothing fits it waits and goes on by itself. After an hour nothing more starts,
  and what is left is named.
  docs\TESTING.md tells which limits are enforced and which are only watched.

  Needs the build configured once by tools\build.ps1. Only the test targets that are to run are built, incrementally
  in the existing build folder (never cleaned); the program itself is built for tsr-ptbr-product-tests alone, which looks into
  it, and is never started. A test whose
  target did not build fails without running, so an older executable can never pass in its place. Scripts need no build.
  Every test runs even after one fails; the exit code is non-zero when any of them failed. PASS: every check the test
  owes was made. PARTIAL: the ones that ran passed and others could not run. SKIPPED: nothing of it could run here (no
  installed game). BLOCKED: a tool or the platform is missing. The summary names each check that was not made, and apart
  from them what is optional and what the run left out on purpose.

  The tests only read the installed game (game\prepared, build\image) and the user's save (user\savedata). The runner
  copies the save in TSR_TEST_SAVEDATA (user\savedata\1\CUSA19610 by default) into build\test-save-copy for the run,
  gives Windows and UbuntuBuild that copy only, removes it and compares the original again. TSR_TEST_PACKAGES names a folder with the real packages, which are only
  opened; TSR_TEST_INSTALL adds a full install into that folder. TSR_TEST_MOD_PACKAGE names the real Russian translation
  package and TSR_TEST_GAMES the prepared games it is tried on (game\prepared by default); both are only read. Instead of
  setting the variables, write them as NAME=path lines into cache\test-paths.txt.

  Every group, issue and filter runs on Windows and in UbuntuBuild (WSL). The exit code is 0 when everything passed, now or
  in the run it is kept from, 1 when a test failed and 3 when a platform or a test could not run or is left for the next run.

  -Issue runs only the test programs of the named GitHub issues.
  -Group BugReportAdmin is the bug report service, its dashboard, My Reports and tools\worker.ps1.
  -Group DisplayRuntimeLogs is the Display page's aspect settings and the "Full log" line of a run.
  -Group FeatureParity is the features of the nine supported builds, compared build by build and renderer by
  renderer; with the real boot images (cache\test-images) they are also installed in each of them.
  -Group BugReports01 is the start-up crashes of reports 13S-M9BG2T and 13S-LG67LF: the Vulkan pipeline cache
  over a simulated driver.
  -Group BugReports02 is report 13S-V7K86M: impossible guest descriptors over a simulated driver.
  -Group BugReports03 is reports 13S-842S39, 13S-4XLDFM, 13S-KP8KE5, 13S-GLSNW7 and 13S-PWJZ7P: a European base
  game with an unknown eboot.bin, on made-up games.
  -Group BugReports04 is reports 13S-2HFTUB, 13S-YGD8FB and 13S-FHA699: an unsupported Asian version, repairing an
  incomplete installation, packages that cannot be read or unpacked, and the build map of an unsupported version, on
  made-up games and on the real images that are here.
  -Group BugReports05 is report 13S-3GVHS6: the game's code as on a processor without MOVBE, BMI1 and LZCNT, with
  real exceptions, on made-up functions and on the real images that are here.
  -Group BugReports06 is report 13S-MQVR5U: loops of guest shaders with OpenGL and Direct3D 11, run by an
  interpreter and compiled offline, every shader of the nine builds with and without the corrections (real images that are
  here), and the renderer over a simulated ANGLE. No context, device or window.
  -Group PR09 is pull request 9: the metadata entries of a package (npbind.dat and the others) through every way
  to install, and the trophies that need them, on made-up packages; the real ones of TSR_TEST_PACKAGES are only read.
  -Group CheatsWindowUltrawide is the Cheats key, the window the game opens in and the wider picture of the
  title, the scenes and the menus: the game's own code, the real images that are here and the sprite files of prepared
  games or of TSR_TEST_PACKAGES (read in place, official archives only), over a simulated desktop, with the other ultrawide,
  save thumbnail, Exit Game and save tests. What a graphics card shows is not part of it.
  -Group LauncherNoVulkan is the launcher on systems without usable Vulkan: the graphics card detection
  over a simulated driver and in processes of its own (which crash and hang on purpose), the test's own Vulkan libraries,
  the real launcher, window host and loader.c on SDL's dummy video driver, several launchers at once, PLAY with each
  renderer, the Graphics card row, counterproofs, and the refusal of a program that needs the Vulkan loader to start.
  No graphics card, driver, window or game.
  -Group UltrawideTitle is the title screen of a picture wider than 16:9: its layout continued in memory, the
  frame drawn without a GPU from what a card would be given, the hooks around it, the title files of the nine builds (prepared games or TSR_TEST_PACKAGES,
  read in place) and counterproofs, with the ultrawide scene and Exit Game tests that share its code. The real
  title is then composed offline, from the frames the test wrote on Windows and in UbuntuBuild, at six sizes and with the
  opening, the logo, the menu and Exit Game, into build\ultrawide-title and checked (numpy and Pillow, on Windows);
  comparison.png there sums it up. Those are compositions from the game's textures, not captures of the running game.
  -Group PtBrInfrastructure is the Portuguese (Brazil) translation's groundwork: corpus, letters, text tables,
  pictures, log and Text Language on made-up games, with counterproofs, and then on the prepared games and the update
  packages of TSR_TEST_PACKAGES, which are only read. The text inventory and every report go to cache\localization\pt-BR
  (texts of the game: not for sharing); the first run reads everything, later ones use the cache. No archive and no package is
  ever copied: what the tests need of an update is a small pack in cache\localization\updates, which both platforms share.
  -Group PtBrInfrastructureFixes is its short form for a repeated run: the translation's own programs, Text Language and the
  settings, without the Russian translation, the mods, the text watch and the parity suite. Both leave ptbr-reports.zip next to
  validation.log, with reports that have no text of the game, also when a test fails; its path is printed before the log's.
  Their time limit is 900 seconds a test unless -TimeoutSeconds is given.
  -Group PtBrT01, PtBrT02, PtBrT03, PtBrT04 and PtBrT05 are the five batches of that translation: each one's records, review,
  marks, letters, terms, widths and links from the player's own game (Python), the batches laid over every version that is
  here, the pages of the port in Portuguese, and the translation's own programs. Given together
  (-Group PtBrT01,PtBrT02,PtBrT03,PtBrT04,PtBrT05) they are one run: what they share is built and tested once a platform.
  -Group PtBrFinal is the whole translation in one run, each test once: the groundwork, the five batches, the redrawn
  pictures against the official Spanish ones, the bytes the translation adds (ptbr-size-report.md in ptbr-reports.zip), the
  language in the normal program and in the packages, the documents, and the features it lives with (Exit Game, True Ultrawide, Skip Intro, mods, saves of settings). Whether a text reads well is not for these tests to tell.
  -Group PtBrRun087Fixes is its short form after run_087: the programs that failed or crashed there, and those that share the
  code of the fixes.
  -Group PtBrRun088Fixes is the seven executions that failed in run_088 alone, each with only the scenarios it needs, which
  TSR_TEST_ONLY names; PtBrFinal keeps every scenario on both platforms.
  -Group PtBrFinalReview is what run_090, which passed, left open: the program itself, built on both platforms and looked into
  for every text, picture and link of the translation, its size against the one before, the prompts, voices and Portuguese
  title of the nine builds, and what the last review changed: the start with a damaged translation, messages of the Mods page,
  long logs, the translation tools without every version, the runner and the mirror. The rest of PtBrFinal counts from run_090.
  -Group PtBrRun091Fixes is the four programs that failed in run_091, on both platforms, each with only the scenarios that
  failed and those beside them, and the reports that were changed with them; it does not build the game.
  -Group PtBrRuntimeObservation is what tells which texts reached the screen, and in which language: the hooks in the nine
  builds' own code, the classes and the summary of the log, the numbers of session 094, the width alerts, how each of the
  nine builds breaks and shrinks a place name and a thought cloud, and what shares this code. It builds the game on both
  platforms.
  -Group PtBrRun093Fixes is the six programs that failed in run_093, on both platforms, with the scenarios that failed,
  those that an error or a time limit kept from running, and that the official languages stay as they are.
  -Group PtBrRun094Fixes is the two programs that failed in run_094, whole and with all nine builds, on both platforms.
  -Group PtBrTitleAlignment is NOVO JOGO, CARREGAR JOGO and SAIR DO JOGO in the title menu: where they are, their letters and
  their light in the nine builds, on both platforms, with pictures composed offline in build\ptbr-title-alignment.
  -Group CheatsMenuParity is the cheat panel of F10: from the window's event to what the program's own overlay
  gives the renderer, never the Options menu: its place, size, rows and colours, with keyboard, mouse and controller,
  counterproofs and the tests of the Cheats key and pages. No window and no game.
  -Group PackageIntegrity is what vouches for the two packages of a release: their manifest and notes, the checks of finished
  packages, the release scripts on made-up checkouts (also -SkipTests and -LinuxOnly), the updater that replaces and starts
  the program again, and the platforms' feature contract. It compiles those test programs; nothing is packaged.
  -Group Release020Final is the whole of version 0.2.0 on both platforms: every test of this script once, except those another
  one of them contains, which is also what -All and no option at all run. It leaves coverage.md beside validation.log, whose end
  has the same: each feature, renderer and language by
  supported build and platform, as PASS, FAIL, SKIPPED (its files are not here), BLOCKED or NOT RUN; a PASS there was printed by
  the program that checked it. A few quick checks (scripts, resources, the nine builds, the cheat panel) go before the rest of
  any run that has them to do; a critical one that fails ends the run there and leaves the rest BLOCKED.
  -Group Release020Run101Fixes is an earlier name of the same group. tools\reviewed-changes.json tells which tests
  a changed file concerns, for that content of the file only; without a word there any change reaches every
  program made of the file and every script that reads it.
  Script tests (Node.js, PowerShell) are about files both platforms share: they run once, here, in a row named Shared,
  also with -Platform.

  The terminal shows one progress area and a short result; its last line is the path of the run's validation.log, which
  holds everything (build\logs\validation\run_NNN).
.PARAMETER Group
  Runtime, CPU, SaveData, Packages, Launcher, BugReportAdmin, Updater, Features, Audio, Video, Graphics, Imports,
  UbuntuBuild, TestRunner, DisplayRuntimeLogs, FeatureParity, BugReports01, BugReports02, BugReports03, BugReports04,
  BugReports05, BugReports06, PR09, CheatsWindowUltrawide, LauncherNoVulkan, UltrawideTitle,
  PtBrInfrastructure, PtBrInfrastructureFixes, PtBrT01, PtBrT02, PtBrT03, PtBrT04, PtBrT05, PtBrFinal, PtBrRun087Fixes,
  PtBrRun088Fixes, PtBrFinalReview, PtBrRun091Fixes, PtBrRuntimeObservation, PtBrRun093Fixes, PtBrRun094Fixes,
  PtBrTitleAlignment, CheatsMenuParity, PackageIntegrity, Release020Final, Release020Run101Fixes, or All
  (the default).
  Several can be given.
.PARAMETER All
  Every test, as without any option.
.PARAMETER Issue
  One or more issue numbers, instead of groups.
.PARAMETER Filter
  Only the tests of that name, or whose name has that text; * and ? stand for others. Several can be given, with -Group and
  -Issue too.
.PARAMETER Platform
  Windows, Linux or All (the default).
.PARAMETER Force
  Runs the chosen tests whatever earlier runs proved. The limits stay, nothing is cleaned and nothing is rebuilt.
.PARAMETER Failed
  The same as without it: every run already goes on from the earlier ones.
.PARAMETER List
  Lists the groups and their steps and exits; with -Group or -Issue only those. Nothing is built or run.
.PARAMETER TimeoutSeconds
  Fails a test program that runs longer than this (900 unless given).
.PARAMETER Verbose
  Shows the full output instead of the progress area.
.EXAMPLE
  .\tools\test.ps1
  .\tools\test.ps1 -Group SaveData
  .\tools\test.ps1 -Group Runtime,Audio
  .\tools\test.ps1 -Group UbuntuBuild -List
  .\tools\test.ps1 -Group BugReportAdmin
  .\tools\test.ps1 -Group DisplayRuntimeLogs
  .\tools\test.ps1 -Group FeatureParity
  .\tools\test.ps1 -Group BugReports01
  .\tools\test.ps1 -Group BugReports02
  .\tools\test.ps1 -Group BugReports03
  .\tools\test.ps1 -Group BugReports04
  .\tools\test.ps1 -Group BugReports05
  .\tools\test.ps1 -Group BugReports06
  .\tools\test.ps1 -Group PR09
  .\tools\test.ps1 -Group CheatsWindowUltrawide
  .\tools\test.ps1 -Group LauncherNoVulkan
  .\tools\test.ps1 -Group UltrawideTitle
  .\tools\test.ps1 -Group PtBrInfrastructure
  .\tools\test.ps1 -Group PtBrInfrastructureFixes
  .\tools\test.ps1 -Group PtBrT01,PtBrT05
  .\tools\test.ps1 -Group PtBrFinal
  .\tools\test.ps1 -Group PtBrRun087Fixes
  .\tools\test.ps1 -Group PtBrRun088Fixes
  .\tools\test.ps1 -Group PtBrFinalReview
  .\tools\test.ps1 -Group PtBrRun091Fixes
  .\tools\test.ps1 -Group PtBrRuntimeObservation
  .\tools\test.ps1 -Group PtBrRun093Fixes
  .\tools\test.ps1 -Group PtBrRun094Fixes
  .\tools\test.ps1 -Group PtBrTitleAlignment
  .\tools\test.ps1 -Group CheatsMenuParity
  .\tools\test.ps1 -Group PackageIntegrity
  .\tools\test.ps1 -Group Release020Final
  .\tools\test.ps1 -All
  .\tools\test.ps1 -Filter cheats
  .\tools\test.ps1 -Group SaveData -Platform Linux -Force
  .\tools\test.ps1 -Issue 1
  .\tools\test.ps1 -Issue 7
  .\tools\test.ps1 -Issue 7 -Platform Linux
  .\tools\test.ps1 -Issue 3,5
  .\tools\test.ps1 -Issue 2,10
#>
[CmdletBinding()]
param(
    [string[]]$Group = @('All'),
    [string[]]$Issue,
    [string[]]$Filter,
    [switch]$All,
    [ValidateSet('Windows', 'Linux', 'All')][string]$Platform = 'All',
    [switch]$Force,
    [switch]$Failed,
    [switch]$List,
    [int]$TimeoutSeconds = 900,
    [Parameter(DontShow)][switch]$Captured,
    [Parameter(DontShow)][string[]]$Step
)

. (Join-Path $PSScriptRoot '_common.ps1')

if (-not $List -and -not $Captured) {
    . (Join-Path $PSScriptRoot '_validation.ps1')
    $forwarded = @(foreach ($name in 'Group', 'Issue', 'Filter', 'Platform', 'TimeoutSeconds') { if ($PSBoundParameters.ContainsKey($name)) { "-$name"; @($PSBoundParameters[$name]) -join ',' } }) +
        @(foreach ($name in 'All', 'Force') { if ($PSBoundParameters[$name]) { "-$name" } })
    $whole = -not $PSBoundParameters.ContainsKey('Issue') -and ($All -or $Group -contains 'All')
    $scope = if ($PSBoundParameters.ContainsKey('Issue')) { 'Issue ' + ((($Issue -join ',') -split ',' | ForEach-Object { "#$($_.Trim().TrimStart('#'))" }) -join ', ') }
             elseif ($whole) { 'All tests' } else { $Group -join ', ' }
    if ($Filter) { $scope += " ($($Filter -join ', '))" }
    $script:ValidationCoverage = -not $Filter -and ($whole -or "$Group" -in 'Release020Final', 'Release020Run101Fixes')
    $paths = @(Import-TestPaths (Join-Path $script:RepoRoot 'cache\test-paths.txt'))
    if ("$Group" -match '^PtBr') { . (Join-Path $PSScriptRoot '_ptbr_reports.ps1'); $script:ValidationReports = $true }
    try { $code = Invoke-CompactScript $PSCommandPath $forwarded $scope ([bool]$PSBoundParameters['Verbose']) }
    finally { foreach ($name in $paths) { Remove-Item "Env:\$name" } }
    exit $code
}
. (Join-Path $PSScriptRoot '_test_runner.ps1')
. (Join-Path $PSScriptRoot '_test_history.ps1')
. (Join-Path $PSScriptRoot '_resources.ps1')
try { [Console]::OutputEncoding = New-Object Text.UTF8Encoding($false) } catch { $null = $_ }
trap { [Console]::WriteLine("error: $($_.Exception.Message) ($(Split-Path "$($_.InvocationInfo.ScriptName)" -Leaf):$($_.InvocationInfo.ScriptLineNumber))"); exit 1 }
$root = $script:RepoRoot
$buildDir = Join-Path $root 'build\cmake\clang64'
$groupOrder = @('Runtime', 'CPU', 'SaveData', 'Packages', 'Launcher', 'BugReportAdmin', 'Updater', 'Features', 'Audio', 'Video', 'Graphics', 'Imports', 'UbuntuBuild', 'TestRunner', 'DisplayRuntimeLogs', 'FeatureParity', 'BugReports01', 'BugReports02', 'BugReports03', 'BugReports04', 'BugReports05', 'BugReports06', 'PR09', 'CheatsWindowUltrawide', 'LauncherNoVulkan', 'UltrawideTitle', 'PtBrInfrastructure', 'PtBrInfrastructureFixes', 'PtBrT01', 'PtBrT02', 'PtBrT03', 'PtBrT04', 'PtBrT05', 'PtBrFinal', 'PtBrRun087Fixes', 'PtBrRun088Fixes', 'PtBrFinalReview', 'PtBrRun091Fixes', 'PtBrRuntimeObservation', 'PtBrRun093Fixes', 'PtBrRun094Fixes', 'PtBrTitleAlignment', 'CheatsMenuParity', 'PackageIntegrity', 'Release020Final', 'Release020Run101Fixes')
# powershell -File passes "-Group A,B" as one string.
$Group = @($Group | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ } | Select-Object -Unique)
foreach ($name in $Group) {
    if ($name -ne 'All' -and $groupOrder -notcontains $name) { Stop-Tool "Unknown group '$name'. Groups: All, $($groupOrder -join ', ')." }
}

$byIssue = $PSBoundParameters.ContainsKey('Issue')
$Issue = @($Issue | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim().TrimStart('#') } | Where-Object { $_ } | Select-Object -Unique)
if ($byIssue -and -not $Issue.Count) { Stop-Tool '-Issue needs an issue number.' }
if ($byIssue -and ($All -or $PSBoundParameters.ContainsKey('Group'))) { Stop-Tool '-Issue and -Group cannot be used together.' }
if ($All -or -not $Group.Count) { $Group = @('All') }
$Filter = @($Filter | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
# Name is the short one shown while the step runs; a test program's is its target.
function Step([string]$GroupName, [string]$Title, [string]$Target = '', [scriptblock]$Block = $null, [string]$Name = '') {
    [pscustomobject]@{ Group = $GroupName; Title = $Title; Target = $Target; Block = $Block; Name = $(if ($Target) { $Target } else { $Name }) }
}

# Every supported version by its real boot image, which has the imports of its eboot and modules: no installed game is needed.
function Invoke-Imports {
    $images = if ($env:TSR_TEST_IMAGES) { $env:TSR_TEST_IMAGES } else { Join-Path $root 'cache\test-images' }
    if (-not (Test-Path -LiteralPath $images)) { return Result 'SKIPPED' 'no real boot images (cache\test-images; tools\package-release.ps1 names them)' }
    $python = Get-Python
    if (-not $python) { return Result 'BLOCKED' 'Python 3 not found (tools\setup.ps1)' }
    $run = Invoke-Native { & $python.Exe @($python.Args) '-I' '-B' (Join-Path $root 'scripts\import_coverage.py') '--images' $images }
    $checks = Get-CheckCount $run.Lines
    if ($run.Code -ne 0) { return Result 'FAIL' (Get-FailureReason $run.Lines "exit code $($run.Code)") @(Get-TestNotes $run.Lines) $checks $run.Code }
    return Get-PassResult @(Get-TestNotes $run.Lines) $checks
}

function Invoke-PromptArt {
    $folder = Join-Path $root 'build\test-prompt-art'
    if (-not (Test-Path -LiteralPath (Join-Path $folder '100'))) {
        return Result 'SKIPPED' 'no exported entries: run this group with TSR_TEST_PACKAGES set'
    }
    $python = Get-Python
    if (-not $python) { return Result 'BLOCKED' 'Python 3 not found (tools\setup.ps1)' }
    $modules = Invoke-Native { & $python.Exe @($python.Args) '-I' '-c' 'import numpy, PIL, scipy' }
    if ($modules.Code -ne 0) { return Result 'BLOCKED' 'numpy, Pillow and scipy are not installed (tools\setup.ps1 -InstallPython)' }
    $run = Invoke-Native { & $python.Exe @($python.Args) '-I' (Join-Path $root 'tests\prompt_art_tests.py') $folder }
    $notes = @($run.Lines | Where-Object { $_ -match '^prompt art' })
    if ($run.Code -eq 2) { return Result 'SKIPPED' (($run.Lines | Select-Object -Last 1) -join ' ') }
    if ($run.Code -ne 0) { return Result 'FAIL' (@($run.Lines | Where-Object { $_ -match '^FAIL|Error' } | Select-Object -First 3) -join '; ') $notes }
    return Get-PassResult @(Get-TestNotes $run.Lines)
}

function Invoke-ExitGameLayout {
    $base = Join-Path $root 'game\prepared\CUSA19610-1.00'
    $update = Join-Path $root 'game\prepared\CUSA19610-1.02'
    if (-not (Test-Path -LiteralPath (Join-Path $base 'ROBO_US.CPK'))) { return Result 'SKIPPED' 'no prepared USA 1.00 game (game\prepared\CUSA19610-1.00)' }
    $python = Get-Python
    if (-not $python) { return Result 'BLOCKED' 'Python 3 not found (tools\setup.ps1)' }
    $modules = Invoke-Native { & $python.Exe @($python.Args) '-I' '-c' 'import numpy, PIL, scipy' }
    if ($modules.Code -ne 0) { return Result 'BLOCKED' 'numpy, Pillow and scipy are not installed (tools\setup.ps1 -InstallPython)' }
    $others = @(foreach ($pair in @('--japan', 'CUSA10602-1.00'), @('--japan-update', 'CUSA10602-1.04'), @('--asia', 'CUSA18093-1.00')) {
        $folder = Join-Path $root "game\prepared\$($pair[1])"
        if (Test-Path -LiteralPath $folder) { $pair[0]; $folder }
    })
    $run = Invoke-Native { & $python.Exe @($python.Args) '-I' (Join-Path $root 'tests\exit_game_layout_tests.py') $base $update @others }
    $notes = @($run.Lines | Where-Object { $_ -match '^(exit game|optional:|skipped:)' })
    if ($run.Code -eq 2) { return Result 'SKIPPED' (($run.Lines | Select-Object -Last 1) -join ' ') }
    if ($run.Code -ne 0) {
        return Result 'FAIL' (@($run.Lines | Where-Object { $_ -match '^FAIL|Error' } | Select-Object -First 3) -join '; ') $notes
    }
    return Result 'PASS' '' $notes
}

# Only what an earlier run wrote there is removed.
# Only what an earlier run wrote there is removed, and not the folders named in $Kept.
function New-TitleProofFolder([string]$Folder, [string[]]$Kept = @()) {
    [void][IO.Directory]::CreateDirectory($Folder)
    Get-ChildItem -LiteralPath $Folder | Where-Object { $Kept -notcontains $_.Name } | Remove-Item -Recurse -Force
}
# The real title composed offline from the game's textures and the frames the title test wrote on each platform.
function Invoke-UltrawideTitleProof {
    Invoke-ComposedProof 'build\ultrawide-title' 'tsr-ultrawide-title-tests' 'ultrawide_title_proof.py' 'title proof' $env:TSR_TITLE_PROOF
}

# The title menu in Portuguese before and after, from the frames its test wrote.
function Invoke-PtBrTitleProof {
    Invoke-ComposedProof 'build\ptbr-title-alignment' 'tsr-ptbr-title-alignment-tests' 'ptbr_title_alignment_proof.py' 'title menu proof' $env:TSR_PTBR_TITLE_PROOF
}

function Invoke-ComposedProof([string]$Pictures, [string]$Test, [string]$Script, [string]$Says, [string]$Given) {
    $python = Get-Python
    if (-not $python) { return Result 'BLOCKED' 'Python 3 not found (tools\setup.ps1)' }
    $modules = Invoke-Native { & $python.Exe @($python.Args) '-I' '-c' 'import numpy, PIL' }
    if ($modules.Code -ne 0) { return Result 'BLOCKED' 'numpy and Pillow are not installed (tools\setup.ps1 -InstallPython)' }
    $folder = Join-Path $root $Pictures
    $platforms = @(if ($Platform -eq 'All') { 'Windows', 'Linux' } else { $Platform })
    if (-not $Given) {
        # Asked for alone, without the run that gives the test its folder.
        $platforms = @('Windows')
        $program = Join-Path $buildDir "bin\$Test.exe"
        if (-not (Test-Path -LiteralPath $program)) { return Result 'SKIPPED' "bin\$Test.exe is not built" }
        New-TitleProofFolder $folder
        $frames = Invoke-Native { & $program '--proof' $folder }
        if ($frames.Code -notin 0, 2) { return Result 'FAIL' (Get-FailureReason $frames.Lines "exit code $($frames.Code)") @() $null $frames.Code }
    }
    $missing = @($platforms | Where-Object { -not (Test-Path -Path (Join-Path $folder "$($_.ToLowerInvariant())\*\*.txt")) })
    if ($missing.Count -eq $platforms.Count) { return Result 'SKIPPED' "no frames from $($platforms -join ' or '): their title test did not run, or the title files are not in game\prepared or TSR_TEST_PACKAGES" }
    try { $run = Invoke-Native { & $python.Exe @($python.Args) '-I' '-B' (Join-Path $root "tests\$Script") $folder } }
    finally { Get-ChildItem -Path (Join-Path $folder '*\*.ftx') -File | Remove-Item -Force }
    $notes = @($run.Lines | Where-Object { $_ -match "^$Says(:| comparison:| \w+ Windows and Linux:)" })
    if ($run.Code -eq 2) { return Result 'SKIPPED' 'no composed frames' $notes }
    if ($run.Code -ne 0) {
        return Result 'FAIL' (@($run.Lines | Where-Object { $_ -match "^$Says FAIL|Error" } | Select-Object -First 3) -join '; ') $notes $null $run.Code
    }
    if ($missing.Count) { return Result 'PARTIAL' "the pictures hold on $(@($platforms | Where-Object { $_ -notin $missing }) -join ''); $($missing -join '') wrote no frames" $notes }
    return Result 'PASS' '' $notes
}

# On a database in memory; nothing reaches the network.
function Invoke-ServiceTests([string[]]$Files) {
    $node = Get-Command node -ErrorAction SilentlyContinue
    if (-not $node) { return Result 'BLOCKED' 'Node.js 22 or newer not found' }
    Push-Location (Join-Path $root 'server\13-sentinels-bug-reports')
    try { $run = Invoke-Native { & $node.Source '--test' '--test-reporter=tap' @Files } } finally { Pop-Location }
    $checks = $run.Lines | Where-Object { $_ -match '^# tests (\d+)' } | ForEach-Object { $_ -replace '\D', '' } | Select-Object -Last 1
    if ($run.Code -eq 0) { return Result 'PASS' '' @() $checks 0 }
    $failures = @($run.Lines | Where-Object { $_ -match '^\s*not ok \d+ - ' } | Select-Object -First 3 | ForEach-Object { $_.Trim() })
    return Result 'FAIL' (@("node --test exited with $($run.Code)") + $failures -join '; ') @() $checks $run.Code
}

function Invoke-BugReportService {
    if (-not (Get-Command node -ErrorAction SilentlyContinue)) { return Result 'BLOCKED' 'Node.js 22 or newer not found' }
    $request = Join-Path $buildDir 'bin\bug-report-request.json'
    if (-not (Test-Path -LiteralPath $request)) { return Result 'FAIL' 'the launcher test did not leave its request (bin\bug-report-request.json)' }
    $env:TSR_CPP_REQUEST = $request
    try { Invoke-ServiceTests 'test/*.test.js' } finally { Remove-Item Env:\TSR_CPP_REQUEST -ErrorAction SilentlyContinue }
}

function Invoke-BugReportAdminService {
    Invoke-ServiceTests @('migration', 'admin', 'api', 'reports', 'feedback', 'player_answers', 'dashboard', 'admin_nav' | ForEach-Object { "test/$_.test.js" })
}

function Invoke-Script([string]$Relative) {
    $run = Invoke-Native { & powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File (Join-Path $root $Relative) }
    $checks = Get-CheckCount $run.Lines
    if ($run.Code -ne 0) { return Result 'FAIL' (Get-FailureReason $run.Lines "exit code $($run.Code)") @() $checks $run.Code }
    return Get-PassResult @(Get-TestNotes $run.Lines) $checks
}

function Invoke-PkgExtractScript {
    $python = Get-Python
    if (-not $python) { return Result 'BLOCKED' 'Python 3 not found (tools\setup.ps1)' }
    $run = Invoke-Native { & $python.Exe @($python.Args) '-I' '-B' (Join-Path $root 'tests\pr09_script_tests.py') $root }
    $checks = Get-CheckCount $run.Lines
    if ($run.Code -ne 0) { return Result 'FAIL' (Get-FailureReason $run.Lines "exit code $($run.Code)") @() $checks $run.Code }
    return Get-PassResult @(Get-TestNotes $run.Lines) $checks
}

function Invoke-PtBrReportsScript {
    Get-PartResult (Invoke-Native { & powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File (Join-Path $root 'tests\ptbr_reports_tests.ps1') }) 'ptbr-reports'
}

function Invoke-PtBrBatchScript([string]$Batch) {
    $python = Get-Python
    if (-not $python) { return Result 'BLOCKED' 'Python 3 not found (tools\setup.ps1)' }
    Get-PartResult (Invoke-Native { & $python.Exe @($python.Args) '-I' '-B' (Join-Path $root 'tests\ptbr_batch_tests.py') $Batch }) "ptbr-$($Batch.ToLower())"
}

# The five batches with the game's texts read once, and one result for all of them.
function Invoke-PtBrBatches {
    $python = Get-Python
    if (-not $python) { return Result 'BLOCKED' 'Python 3 not found (tools\setup.ps1)' }
    $batches = 'T01', 'T02', 'T03', 'T04', 'T05'
    $run = Invoke-Native { & $python.Exe @($python.Args) '-I' '-B' (Join-Path $root 'tests\ptbr_batch_tests.py') @batches }
    $results = @($batches | ForEach-Object { Get-PartResult $run "ptbr-$($_.ToLower())" -OfSeveral })
    $checks = ($results | Measure-Object -Property Checks -Sum).Sum
    $notes = @(Get-TestNotes $run.Lines)
    foreach ($state in 'FAIL', 'SKIPPED') {
        $wrong = @($results | Where-Object { $_.State -eq $state })
        if ($wrong.Count) { return Result $state (@($wrong | ForEach-Object { $_.Reason }) -join '; ') $notes $checks $run.Code }
    }
    if ($run.Code -ne 0) { return Result 'FAIL' "exit code $($run.Code)" $notes $checks $run.Code }
    return Get-PassResult $notes $checks
}

function Invoke-PtBrFinalScript {
    $python = Get-Python
    if (-not $python) { return Result 'BLOCKED' 'Python 3 not found (tools\setup.ps1)' }
    Get-PartResult (Invoke-Native { & $python.Exe @($python.Args) '-I' '-B' (Join-Path $root 'tests\ptbr_final_tests.py') }) 'ptbr-final'
}

function Invoke-PtBrReportFiles {
    $python = Get-Python
    if (-not $python) { return Result 'BLOCKED' 'Python 3 not found (tools\setup.ps1)' }
    if (-not (Test-Path -LiteralPath (Join-Path $root 'game\prepared'))) { return Result 'SKIPPED' 'no installed version in game\prepared' }
    $run = Invoke-Native { & $python.Exe @($python.Args) '-I' '-B' (Join-Path $root 'tools\localization\ptbr.py') 'reports' }
    $checks = Get-CheckCount $run.Lines
    if ($run.Code -ne 0) { return Result 'FAIL' (Get-FailureReason $run.Lines "exit code $($run.Code)") @() $checks $run.Code }
    return Get-PassResult @(Get-TestNotes $run.Lines) $checks
}

# The three scenarios that failed in run_086, and the links between editions with their defects, without the rest of the tools' tests.
function Invoke-PtBrLinksScript {
    $python = Get-Python
    if (-not $python) { return Result 'BLOCKED' 'Python 3 not found (tools\setup.ps1)' }
    $run = Invoke-Native { & $python.Exe @($python.Args) '-I' '-B' (Join-Path $root 'tests\ptbr_tests.py') '--only' '635,706,721,644,645,658,719,723,724,725,726,727,228,622,728,729,730' }
    $checks = Get-CheckCount $run.Lines
    if ($run.Code -ne 0) { return Result 'FAIL' (Get-FailureReason $run.Lines "exit code $($run.Code)") @() $checks $run.Code }
    return Get-PassResult @(Get-TestNotes $run.Lines) $checks
}

# These scripts print one "STATE part: text" line for each of their parts. The notes of a run that holds several parts
# belong to none of them alone.
function Get-PartResult($Run, [string]$Part, [switch]$OfSeveral) {
    $line = @($run.Lines | Where-Object { $_ -match "^(PASS|FAIL|SKIPPED) ${Part}: " }) | Select-Object -Last 1
    if (-not $line) { return Result 'FAIL' "no result (exit code $($run.Code))" }
    $state, $text = $line -split " ${Part}: ", 2
    $failures = @($run.Lines | Where-Object { $_ -match "^\s+\[$Part\]" } | Select-Object -First 3 | ForEach-Object { $_.Trim() })
    if ($state -eq 'FAIL' -and $failures.Count) { $text += "; $($failures -join '; ')" }
    $notes = @(if (-not $OfSeveral) { Get-TestNotes $Run.Lines })
    if ($state -eq 'PASS') { return Get-PassResult $notes (Get-CheckCount $text) }
    return Result $state $text $notes (Get-CheckCount $text)
}
# The first part runs them all, side by side.
$script:ubuntuBuild = $null
function Invoke-UbuntuBuildPart([string]$Part) {
    if (-not $script:ubuntuBuild) { $script:ubuntuBuild = Invoke-Native { & powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File (Join-Path $root 'tests\ubuntubuild_tests.ps1') -TimeoutSeconds 600 } }
    $result = Get-PartResult $script:ubuntuBuild $Part -OfSeveral
    if ($Part -ne 'rsync' -or $result.State -ne 'SKIPPED') { return $result }
    # The bash of this computer has no rsync; UbuntuBuild, where the mirror is made, has.
    $script = Join-Path $root 'tests\ubuntubuild_tests.sh'
    if (-not (Test-Path -LiteralPath $script)) { return $result }
    $wsl = Get-WslProgram
    $problem = Get-LinuxProblem $wsl
    if ($problem) { return Result 'SKIPPED' "$($result.Reason); $problem" }
    Get-PartResult (Invoke-Program $wsl "-d UbuntuBuild --exec /bin/bash `"$(ConvertTo-LinuxPath $wsl $script)`" rsync" 180) $Part
}
function Invoke-TestRunnerPart([string]$Part) {
    Get-PartResult (Invoke-Native { & powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File (Join-Path $root 'tests\validation_tests.ps1') -Part $Part }) $Part
}

$steps = @(
    (Step 'Runtime' 'threads, join/detach, handles, mutexes, condition variables, wait states' 'tsr-runtime-tests'),
    (Step 'Runtime' 'guest memory (sparse backing, commitment, aliases, release)' 'tsr-memory-windows-tests'),
    (Step 'Runtime' 'log rotation and closed standard streams' 'tsr-log-tests'),
    (Step 'Runtime' 'crash report module history' 'tsr-module-history-tests'),
    (Step 'CPU' 'MOVBE and BMI1 emulation, CPU requirements, LZCNT rewrite of every site against the processor and on the real images of every build' 'tsr-isa-tests'),
    (Step 'Runtime' 'game files read with a mod''s files laid over them: ranges, handles, asynchronous reads, sizes, refusals' 'tsr-mod-files-tests'),
    (Step 'SaveData' 'mounts, files, handles, errors, interrupted writes, metadata, user save copy' 'tsr-savedata-tests'),
    (Step 'SaveData' 'param.bin of a save: replaced whole or not at all, with failures, full disk, readers, writers side by side and old saves, with defects' 'tsr-savedata-param-tests'),
    (Step 'SaveData' 'save pictures: icon0.png written, replaced, refused and read back pixel by pixel, slots, regions, damaged files, Unicode paths, ROBO13.DAT thumbnails' 'tsr-save-image-tests'),
    (Step 'Packages' 'identities of every region and build, real packages, installs, highest-version precedence, update removal, isolation, voice banks, boot images, prompt art export' 'tsr-game-profile-tests'),
    (Step 'Packages' 'installing from an extracted folder on made-up games: the nine builds, refusals, links, space, failures, rollback, recovery, untouched originals, and packages as before' 'tsr-folder-install-tests'),
    (Step 'Packages' 'executable identity: known, equivalent, foreign, unknown and damaged eboot.bin files through the installer, the readiness check, the loader, the hooks and the diagnostics' 'tsr-executable-identity-tests'),
    (Step 'Packages' 'editions of one region told apart by VERSION: recognition, installs, saves and settings side by side, archives, languages' 'tsr-regional-edition-tests'),
    (Step 'Packages' 'diagnosis of an unsupported version: what each feature finds without changing the game, and the report to preview, save or send' 'tsr-build-diagnosis-tests'),
    (Step 'Packages' 'mods on made-up games: manifests, archives, text tables, conflicts, dependencies, Xbox icons on a mod''s textures, the game''s start, the bug report' 'tsr-mods-tests'),
    (Step 'Packages' 'installing mods on made-up games: packages, folders, refusals, links, space, failures, rollback, recovery, untouched originals' 'tsr-mod-install-tests'),
    (Step 'Packages' 'the real Russian translation over the real European game, both only read: installation, every switch of icons and translation, start, removal' 'tsr-russian-translation-tests'),
    (Step 'Packages' 'localization tools on a made-up game (Python), and their mod installed and read by the launcher''s code' 'tsr-localization-tests'),
    (Step 'Packages' 'parity gate: every region and build keeps identity, layering, languages, voices, Xbox icons, Exit Game labels and executable features; sites located on the real images without overlap' 'tsr-build-parity-tests'),
    (Step 'Packages' 'Windows and Linux parity: the nine builds'' shared feature contract, platform counterparts, Windows-only options, test lists, release names' 'tsr-platform-parity-tests'),
    (Step 'Packages' 'Xbox prompt art coverage (Python, on the entries the step above exported)' -Block { Invoke-PromptArt } -Name 'prompt-art'),
    (Step 'Packages' 'release scripts (static): ZIP and executable hashes, nothing uploaded or published, quiet run with a log file' -Block { Invoke-Script 'tests\release_script_tests.ps1' } -Name 'release-scripts'),
    (Step 'Packages' 'one program (static): launcher, game process, overlay mode and update restart in 13_sentinels_aegis_rim, GUI subsystem, no launcher program built or packaged' -Block { Invoke-Script 'tests\single_executable_tests.ps1' } -Name 'single-executable'),
    (Step 'Packages' 'release inputs: the nine real boot images found in cache\test-images, only the pinned AppImage runtime, one release command, cache\ never in the Linux mirror or a package' -Block { Invoke-Script 'tests\release_inputs_tests.ps1' } -Name 'release-inputs'),
    (Step 'Packages' 'package-release.ps1 -SkipTests and -LinuxOnly on made-up checkouts: no test run, every check of the packages kept, dist\ changed only by a whole run, the Windows ZIP only read by -LinuxOnly, with defects' -Block { Invoke-Script 'tests\package_skip_tests_tests.ps1' } -Name 'package-skip-tests'),
    (Step 'Packages' 'the two packages of a release: records and manifest, release notes, finished ZIP and AppImage, last validation, on made-up files with defects (the AppImage in UbuntuBuild)' -Block { Invoke-Script 'tests\package_integrity_tests.ps1' } -Name 'package-integrity'),
    (Step 'Launcher' 'tsr.ini persistence, validation, launcher gate, keys, languages, window sizes' 'tsr-launcher-tests'),
    (Step 'Launcher' 'Install game, Reinstall game and Install update: the PKG or folder choice by mouse, keyboard and controller, cancelling, the folder chooser, layout at 100, 150 and 225% (frames never shown)' 'tsr-install-source-tests'),
    (Step 'Launcher' 'two launchers at once: installing, updating, removing an update, icons, mods and settings while another launcher or the game holds the version, with defects' 'tsr-install-concurrency-tests'),
    (Step 'Launcher' 'Japanese Menu Buttons: the option by mouse, keyboard and controller, saving, reset, layout at 100, 150 and 225% (frames never shown)' 'tsr-menu-buttons-ui-tests'),
    (Step 'Launcher' 'Cheats: the launcher''s page and the in-game one by mouse, keyboard and controller, the question before Max Meta-Chips, saving, layout at 100, 125, 150 and 225% (frames never shown)' 'tsr-cheats-ui-tests'),
    (Step 'Launcher' 'Aspect Ratio, True Ultrawide and True Aspect Ratio: the launcher''s rows and the in-game menu by mouse, keyboard and controller, window sizes, saving, layout at 100, 125, 150 and 225% (frames never shown)' 'tsr-ultrawide-ui-tests'),
    (Step 'Launcher' 'Mods page and Text Language: install, enable, disable, remove, cancel, refusals, by mouse, keyboard and controller, layout at 100, 150 and 225% (frames never shown)' 'tsr-mods-ui-tests'),
    (Step 'Launcher' 'Bug Report: JSON, service address, log choice, privacy filter, report and preview, client against a stand-in transport, My Reports, nothing sent on its own' 'tsr-bug-report-tests'),
    (Step 'Launcher' 'Bug Report service (Node, disposable database): submission, receipts, limits, retention, admin, dashboard, and the launcher''s own request' -Block { Invoke-BugReportService } -Name 'bug-report-service'),
    (Step 'BugReportAdmin' 'tools\worker.ps1 (stand-in wrangler and npx): configuration checks, deploy and -DryRun arguments, folder, exit codes; no real Wrangler, network or Worker' -Block { Invoke-Script 'tests\worker_script_tests.ps1' } -Name 'worker-script'),
    (Step 'BugReportAdmin' 'Bug Report service and dashboard (Node, disposable database): submission, privacy, limits, migration from 0.1.0, test requests, answers, deleting, filters and navigation' -Block { Invoke-BugReportAdminService } -Name 'bug-report-admin-service'),
    (Step 'BugReportAdmin' 'My Reports: the service''s recorded answers, test requests, lost replies, restarts, and launcher 0.1.0 on the same file and service' 'tsr-bug-report-feedback-tests'),
    (Step 'BugReportAdmin' 'My Reports in the launcher by mouse, keyboard and controller: replies, updates, answering, a new report, trouble with the service, nothing sent on its own, layout at 100, 150 and 225% (frames never shown)' 'tsr-bug-report-ui-tests'),
    (Step 'Launcher' 'application icon and launcher palette (static): SVG, ICO, PNGs, resources, relink, license, action and link colors' -Block { Invoke-Script 'tests\app_icon_tests.ps1' } -Name 'app-icon'),
    (Step 'Launcher' 'windowed-mode size and centring' 'tsr-window-tests'),
    (Step 'Launcher' 'SDL gamepad defaults' 'tsr-sdl-compat-tests'),
    (Step 'Updater' 'versions, release JSON, SHA-256, ZIP safety, staging, protected game and user data, jobs, install, rollback, the 13S release contract' 'tsr-update-tests'),
    (Step 'Updater' 'loopback HTTP server only: 404, 500, 504, dropped and stalled transfers, cancellation, redirects, address policy, retries' 'tsr-update-network-tests'),
    (Step 'Updater' 'trg-updater.exe end to end on temporary folders: waits for its parent, installs, restarts a marker program' 'tsr-update-helper-tests'),
    (Step 'Features' 'Skip Intro hook sites of every build, refusals, hook run on synthetic code' 'tsr-game-hook-tests'),
    (Step 'Features' 'Japanese Menu Buttons: the setting, confirm and cancel, prompts, dialogs, bindings, and the nine builds'' own key setup and icon picker' 'tsr-menu-buttons-tests'),
    (Step 'Features' 'buttons held while the cheat panel or the Options menu closes: L3 and R3 let go apart, keys held for long, focus lost, several controllers, slow and fast frames' 'tsr-input-release-tests'),
    (Step 'Features' 'counterproofs of the held buttons: the pad and overlay code with each defect' 'tsr-input-release-counterproofs'),
    (Step 'Features' 'Cheats: settings, session, hook sites, and the hooks in the nine builds'' own code on made-up units: who is protected, limits, off as the original' 'tsr-cheats-tests'),
    (Step 'Features' 'True Ultrawide and True Aspect Ratio: settings, picture sizes and limits, projection, cursor, interface, fades, and what a stretched, zoomed or cropped picture would show' 'tsr-ultrawide-tests'),
    (Step 'Features' 'True Ultrawide and True Aspect Ratio in the nine builds: sites, refusals, rollback, the hooks in each one''s own code, and together with the other features' 'tsr-ultrawide-hooks-tests'),
    (Step 'Features' 'Exit Game: label data, texture and layout patches, hooks, sites and install on the real 1.00/1.01/1.02 images' 'tsr-exit-game-tests'),
    (Step 'Features' 'Exit Game on the real title files of the five languages (Python, game\prepared)' -Block { Invoke-ExitGameLayout } -Name 'exit-game-layout'),
    (Step 'Features' 'Xbox patches, real archive switching, refusals, rollback, shared links, languages, build status, settings' 'tsr-game-feature-tests'),
    (Step 'Audio' 'Ajm contexts, instances, batch slots, pending batches, errors' 'tsr-ajm-tests'),
    (Step 'Video' 'presentation pacing' 'tsr-frame-pacing-tests'),
    (Step 'Video' 'graphics submissions: the GPU reads the submitted command words while the game rewrites them, rewind hand-back, snapshot storage reuse' 'tsr-command-snapshot-tests'),
    (Step 'Video' 'renderer selection (Vulkan default, Auto, OpenGL, Direct3D 11, requirements, launcher and Options menu)' 'tsr-renderer-selection-tests'),
    (Step 'Video' 'OpenGL backend (detiler, emitted GLSL and the anti-aliasing, upscaling and sharpening shaders through glslang, no context)' 'tsr-opengl-backend-tests'),
    (Step 'Video' 'OpenGL fast paths (write watch with real faults, state tracker, stream ring, no context)' 'tsr-opengl-perf-tests'),
    (Step 'Video' 'ANGLE dependency (pin, cache, extraction, DLL staging, package checks, no network)' -Block { Invoke-Script 'tests\angle_dependency_tests.ps1' } -Name 'angle-dependency'),
    (Step 'Video' 'video decoder (libSceVideodec2) on made-up H.264: every sample, order and times, cuts, 1920x1080, small buffers, damaged videos, restarts, several at once' 'tsr-videodec2-tests'),
    (Step 'Graphics' 'render resolution sites on the real images of every build, refusals, 16:9 presentation, downsample filter, settings, menus, backends' 'tsr-graphics-tests'),
    (Step 'Graphics' 'save thumbnail capture: tiling at every resolution, readback requests, hook sites, and the nine builds'' own detiler reading the picture' 'tsr-save-thumbnail-tests'),
    (Step 'Graphics' 'wide and tall pictures in the window: videos, fades, old frames at the sides, Letterbox, Stretch, resizing, render target layout, save thumbnail framing (no graphics card)' 'tsr-ultrawide-presentation-tests'),
    (Step 'Imports' 'every function the nine versions import has a binding, by their real boot images' -Block { Invoke-Imports } -Name 'imports'),
    (Step 'UbuntuBuild' 'script syntax and line endings, unchanged pins and glibc 2.31 baseline, ci-deps.sh changes nothing in UbuntuBuild' -Block { Invoke-UbuntuBuildPart 'guards' } -Name 'ubuntubuild-guards'),
    (Step 'UbuntuBuild' 'entry into ub-run: detection, no UbuntuBuild, no recursion, dev and release, arguments, spaces, environment, exit codes' -Block { Invoke-UbuntuBuildPart 'entry' } -Name 'ubuntubuild-entry'),
    (Step 'UbuntuBuild' 'download cache: valid, missing, damaged, read-only, interrupted and simultaneous downloads' -Block { Invoke-UbuntuBuildPart 'cache' } -Name 'ubuntubuild-cache'),
    (Step 'UbuntuBuild' 'FFmpeg and nasm sources from the shared cache, no second download' -Block { Invoke-UbuntuBuildPart 'ffmpeg' } -Name 'ubuntubuild-ffmpeg'),
    (Step 'UbuntuBuild' 'AppImage runtime: SHA-256 before anything runs, manifest rules, stale stamp, stock and foreign runtimes' -Block { Invoke-UbuntuBuildPart 'runtime' } -Name 'ubuntubuild-runtime'),
    (Step 'UbuntuBuild' 'AppImage runtime: runtime store, chroot build with stand-in tools, Alpine from the shared cache' -Block { Invoke-UbuntuBuildPart 'store' } -Name 'ubuntubuild-store'),
    (Step 'UbuntuBuild' 'AppImage runtime import into cache\: store, earlier WSL caches, manifests' -Block { Invoke-UbuntuBuildPart 'import' } -Name 'ubuntubuild-import'),
    (Step 'UbuntuBuild' 'release mirror: chosen folder, refused folders, incremental tree, exit codes, artifacts back in dist\' -Block { Invoke-UbuntuBuildPart 'mirror' } -Name 'ubuntubuild-mirror'),
    (Step 'UbuntuBuild' 'release mirror with the real rsync: deletions, game, user and cache folders left out' -Block { Invoke-UbuntuBuildPart 'rsync' } -Name 'ubuntubuild-rsync'),
    (Step 'UbuntuBuild' 'tools\package-release.ps1 with a stand-in wsl.exe: distribution, arguments, exit codes, reviewed runtime' -Block { Invoke-UbuntuBuildPart 'windows' } -Name 'ubuntubuild-windows'),
    (Step 'UbuntuBuild' 'this runner: the group is listed and runs without a build, the other groups still need one' -Block { Invoke-UbuntuBuildPart 'runner' } -Name 'ubuntubuild-runner'),
    (Step 'TestRunner' 'percentages, times, ETA and the progress area with a simulated clock, narrow terminals' -Block { Invoke-TestRunnerPart 'format' } -Name 'testrunner-format'),
    (Step 'TestRunner' 'duration history: missing, damaged, newer, medians, successful runs only' -Block { Invoke-TestRunnerPart 'history' } -Name 'testrunner-history'),
    (Step 'TestRunner' 'the group of the release: every step once or inside another, Windows and Linux programs, the words of its matrix in the programs that print them, with defects' -Block { . (Join-Path $root 'tests\test_inventory_tests.ps1'); Invoke-ReleaseGroupTests } -Name 'release-group'),
    (Step 'TestRunner' 'the first checks of a release: scripts, sources, resources, tools, disk space and the real files that are here, in seconds, before anything is compiled' -Block { . (Join-Path $root 'tests\release_smoke_tests.ps1'); Invoke-ReleaseSmoke $release020Final } -Name 'release-smoke'),
    (Step 'TestRunner' 'the first program of a release: the nine builds, their real boot images, the texts and pictures of Portuguese (Brazil) in the program, whole and offered, with defects' 'tsr-release-smoke-tests'),
    (Step 'TestRunner' 'the matrix of features, builds and platforms' -Block { Invoke-TestRunnerPart 'coverage' } -Name 'testrunner-coverage'),
    (Step 'TestRunner' 'what a run keeps of earlier ones: after an interruption, a crash, a failure, a damaged file, a change of a source, of the runner, of a real file; other groups, scenarios and platforms; -Force' -Block { Invoke-TestRunnerPart 'recovery' } -Name 'testrunner-recovery'),
    (Step 'TestRunner' 'the limits of a run: compilers, programs, memory, processors, what waits and what gives up, both platforms in one queue, everything ended with it' -Block { Invoke-TestRunnerPart 'limits' } -Name 'testrunner-limits'),
    (Step 'TestRunner' 'how a run follows the memory there is: 80 to under 4 GB available, falling and recovering during builds and programs, Windows and WSL together, run_103 again' -Block { Invoke-TestRunnerPart 'adaptive' } -Name 'testrunner-adaptive'),
    (Step 'TestRunner' 'processes: silent, slow, large output on both streams, timeouts, nothing left behind' -Block { Invoke-TestRunnerPart 'streams' } -Name 'testrunner-streams'),
    (Step 'TestRunner' 'what never reaches a shared file, and the technical text that stays' -Block { Invoke-TestRunnerPart 'privacy' } -Name 'testrunner-privacy'),
    (Step 'TestRunner' 'run folders, latest, logs written while running, the last line, interruption, a log that cannot be created' -Block { Invoke-TestRunnerPart 'runs' } -Name 'testrunner-runs'),
    (Step 'TestRunner' 'tools\test.ps1 on synthetic trees: success, failure, crash, timeout, skipped, configuration, -Verbose, -List, redirected, another folder, spaces and Unicode' -Block { Invoke-TestRunnerPart 'runner' } -Name 'testrunner-runner'),
    (Step 'DisplayRuntimeLogs' 'the "Full log" line of build.ps1 -Run and build.sh --run over a simulated loader: endings, exit codes, custom paths, other logs, the game''s exit code beside the launcher''s, counterproofs' 'tsr-run-log-tests'),
    (Step 'FeatureParity' 'every feature in every supported build: tables, made-up images, the real boot images with all features together, menus, settings, wording, unknown executables, counterproofs' 'tsr-feature-parity-tests'),
    (Step 'BugReports01' 'Vulkan pipeline cache over a simulated driver: worker caches, warm-up, refused pipelines and merges, stored files, diagnostics, counterproofs (no graphics card)' 'tsr-bugreports01-tests'),
    (Step 'BugReports02' 'guest descriptors no host conversion accepts, and the numbers a shader reads from every vertex format, over a simulated driver, with counterproofs (no graphics card)' 'tsr-bugreports02-tests'),
    (Step 'BugReports03' 'a European base game with an unknown eboot.bin: identity, modules, the installation with its update, files the system refuses, reports, the Play page at four scales (made-up games, no window)' 'tsr-bugreports03-tests'),
    (Step 'BugReports03' 'counterproofs: each of its rules against the defect it is there for' 'tsr-bugreports03-counterproofs'),
    (Step 'BugReports04' 'installations: the Asian versions told apart, incomplete and interrupted installations repaired, files of others kept, messages, reports, the notice at four scales, the nine builds (made-up games, no window)' 'tsr-bugreports04-install-tests'),
    (Step 'BugReports04' 'packages: sizes and offsets around 2 and 4 GiB, damaged block maps, failed, short and stopped reads and writes, the failure at 30%, every byte (made-up packages)' 'tsr-bugreports04-package-tests'),
    (Step 'BugReports04' 'counterproofs: each of its rules against the defect it is there for' 'tsr-bugreports04-counterproofs'),
    (Step 'BugReports04' 'build map of an unsupported version: identities, every feature''s places, the nine builds, code found with its build unknown (made-up games; real images and game folders where they are here, else SKIPPED)' 'tsr-bugreports04-map-tests'),
    (Step 'BugReports04' 'build map in a report: whole, several attempts, size limits, privacy, preview, saving, a stand-in for the service (no window, no network)' 'tsr-bugreports04-report-tests'),
    (Step 'BugReports04' 'build map in the Bug Report service: stored, downloaded and copied whole (Node, disposable database)' -Block { Invoke-ServiceTests 'test/build_map.test.js' } -Name 'bugreports04-service'),
    (Step 'BugReports04' 'counterproofs of the build map: each of its rules against the defect it is there for' 'tsr-bugreports04-map-counterproofs'),
    (Step 'BugReports04' 'long logs in a report: sizes up to 100 MiB, a diagnosis anywhere in a log, languages, JSON and HTTP limits, preview, sending, My Reports, the service of before (made-up logs, no window, no network)' 'tsr-bugreports04-logs-tests'),
    (Step 'BugReports04' 'long logs in the Bug Report service: stored, read back, copied, downloaded, deleted, kept, listed without logs, 0.1.0 on both sides; counterproofs (Node, disposable databases)' -Block { Invoke-ServiceTests @('test/extended_logs.test.js', 'test/extended_logs_counterproofs.test.js') } -Name 'bugreports04-logs-service'),
    (Step 'BugReports04' 'counterproofs of long logs: each of their rules against the defect it is there for' 'tsr-bugreports04-logs-counterproofs'),
    (Step 'BugReports04' 'an unknown version searched with its build, its region and its family of code unknown: cheats, letters, title textures, ultrawide, menu buttons, Skip Intro, LZCNT (real images where they are here, else SKIPPED)' 'tsr-bugreports04-discovery-tests'),
    (Step 'BugReports04' 'a diagnosis kept whole in a report: its size, its place in the log, several attempts, a game played afterwards, preview and sending (made-up logs, no window, no network)' 'tsr-bugreports04-preservation-tests'),
    (Step 'BugReports04' 'reports in the Bug Report service: downloaded and copied as stored, 0.1.0, local measurement; counterproofs (Node, disposable databases)' -Block { Invoke-ServiceTests 'test/missing_diagnostics.test.js' } -Name 'bugreports04-missing-service'),
    (Step 'BugReports04' 'counterproofs of the search and of the kept diagnosis: each rule against the defect it is there for' 'tsr-bugreports04-discovery-counterproofs'),
    (Step 'BugReports05' 'processors without MOVBE, BMI1 or LZCNT: the instructions refused with real exceptions and emulated in place and moved, red zone, threads, twenty processors (made-up functions; the reported build''s image where it is here, else SKIPPED)' 'tsr-bugreports05-tests'),
    (Step 'BugReports05' 'the same in the nine builds and with every feature: Skip Intro, Exit Game, True modes, cheats, thumbnails, menu buttons, resolution (real images where they are here, else SKIPPED)' 'tsr-bugreports05-build-tests'),
    (Step 'BugReports05' 'counterproofs: each rule of the emulation against the defect it is there for, and the crash of the report' 'tsr-bugreports05-counterproofs'),
    (Step 'BugReports06' 'loops of guest shaders as GLSL: run by an interpreter, judged by glslang and, on Windows, by the Direct3D compiler; the nine builds'' own shaders (real images where they are here, else SKIPPED)' 'tsr-bugreports06-shader-tests'),
    (Step 'BugReports06' 'the OpenGL renderer over a simulated ANGLE that refuses programs inside a draw: cache, recovery, frames in counts, log and report (no context, no device)' 'tsr-bugreports06-draw-tests'),
    (Step 'BugReports06' 'counterproofs: each check of loops, cache, draws and diagnosis against the defect it is there for' 'tsr-bugreports06-counterproofs'),
    (Step 'BugReports06' 'every vertex, pixel and compute shader of the nine builds, translated with and without the shared corrections: the same program for Vulkan and OpenGL (real images where they are here, else SKIPPED)' 'tsr-bugreports06-corpus-tests'),
    (Step 'BugReports06' 'who is blamed for a driver''s error, what a session keeps, links, textures, the 127 samples of the reported pass, harder loops, log and report (simulated ANGLE and Vulkan, no device)' 'tsr-bugreports06-review-tests'),
    (Step 'BugReports06' 'counterproofs of the review: blocked draws, wrong blame, a changed filter, caches and links' 'tsr-bugreports06-review-counterproofs'),
    (Step 'PR09' 'metadata entries of a package: the cases of the pull request, every length, damaged and cut entries, a changed package, errors, diagnostics (made-up packages; the real ones where they are here, else SKIPPED)' 'tsr-pr09-metadata-tests'),
    (Step 'PR09' 'the same through base games, updates, both at once and folders: precedence, cancelling, a full disk, rollback, installations of 0.1.0, files of others, the nine builds (made-up games)' 'tsr-pr09-install-tests'),
    (Step 'PR09' 'trophies: NP Communication ID, pack, progress, dates, reinstalling, updates, regions, saves and settings (made-up trophies)' 'tsr-pr09-trophy-tests'),
    (Step 'PR09' 'counterproofs: each of its rules against the defect it is there for' 'tsr-pr09-counterproofs'),
    (Step 'PR09' 'scripts\pkg_extract.py: the length of an encrypted entry (Python, a stand-in for the cipher)' -Block { Invoke-PkgExtractScript } -Name 'pr09-script'),
    (Step 'CheatsWindowUltrawide' 'the Cheats key: opens and closes the panel, holding it, other keys and controllers, a key of the player''s own, conflicts, the settings file, what the launcher and the panel say (no window)' 'tsr-cheats-hotkey-tests'),
    (Step 'CheatsWindowUltrawide' 'counterproofs of the Cheats key: each of its rules against the defect it is there for' 'tsr-cheats-hotkey-counterproofs'),
    (Step 'CheatsWindowUltrawide' 'how the game''s window comes up: size, place, scales of 100, 150 and 225%, in front once and never again, with counterproofs (simulated desktop, no window)' 'tsr-window-startup-tests'),
    (Step 'CheatsWindowUltrawide' 'the wider picture of the title, scenes, fades, frames and menus in ten shapes, the first frames, the hooks, what they tell, and where each renderer puts the picture: the seven forms of the game''s code, then the nine builds and their sprites (real images, prepared games or packages where they are here, else SKIPPED)' 'tsr-ultrawide-scenes-tests'),
    (Step 'CheatsWindowUltrawide' 'counterproofs of the wider picture and its hooks: each rule against the defect it is there for; crashes in processes of their own' 'tsr-ultrawide-scenes-counterproofs'),
    (Step 'CheatsWindowUltrawide' 'what the presenters of Vulkan, OpenGL and Direct3D 11 tell the graphics card, carried out in memory and compared with a reference picture (no device)' 'tsr-ultrawide-renderers-tests'),
    (Step 'CheatsWindowUltrawide' 'Skip Intro in the logo scene''s own code of the nine builds, off and on, up to the first title picture with Exit Game and True Ultrawide (real images)' 'tsr-skip-intro-scene-tests'),
    (Step 'CheatsWindowUltrawide' 'Exit Game on the title and battle files each of the nine builds reads, base or update, in every language, with its boot image; wrong, missing and damaged files (prepared games or packages where they are here, else SKIPPED)' 'tsr-exit-game-editions-tests'),
    (Step 'CheatsWindowUltrawide' 'the game''s window from its creation to the end of the process: windowed, borderless, F11, focus, Exit Game, closing, requests at once (SDL''s calls replaced, no window)' 'tsr-window-flow-tests'),
    (Step 'CheatsWindowUltrawide' 'the runner in UbuntuBuild: several programs at once, their output, lost results, the path of the save' -Block { . (Join-Path $root 'tests\linux_lane_tests.ps1'); Invoke-LinuxLaneTests } -Name 'linux-lane'),
    (Step 'CheatsWindowUltrawide' 'what this group consists of: numbers used twice, functions nothing calls, programs nobody runs, scenarios that are gone' -Block { . (Join-Path $root 'tests\test_inventory_tests.ps1'); Invoke-TestInventory $cheatsWindowUltrawide $(if (Test-Path variable:known) { $known } else { $steps }) } -Name 'test-inventory'),
    (Step 'CheatsWindowUltrawide' 'the copy of a save the runner hands to the tests: whole, refused, changed, cancelled, two at once, and the original left alone (made-up saves)' -Block { . (Join-Path $root 'tests\save_snapshot_tests.ps1'); Invoke-SaveSnapshotTests } -Name 'save-snapshot'),
    (Step 'LauncherNoVulkan' 'no, old or broken Vulkan: the detection over a simulated driver and in processes that answer, crash, hang or are cancelled, the launcher''s own renderer, PLAY with each renderer, log, packaging and counterproofs' 'tsr-launcher-no-vulkan-tests'),
    (Step 'LauncherNoVulkan' 'the Graphics card row while Vulkan is detected, missing or failed: mouse, keyboard, controller, 100, 150 and 225% (frames never shown)' 'tsr-launcher-no-vulkan-ui-tests'),
    (Step 'LauncherNoVulkan' 'the real launcher and its window host on SDL''s dummy driver: first frame, detection, the card list, PLAY with each renderer, the refusal, another choice, closing (no window)' 'tsr-launcher-no-vulkan-integration-tests'),
    (Step 'LauncherNoVulkan' 'loader.c run as a program: normal, detection and game entries, options, the renderer the game gets (the game ends at GPU initialization; no window)' 'tsr-launcher-no-vulkan-loader-tests'),
    (Step 'LauncherNoVulkan' 'Vulkan libraries of the test loaded by the product: missing, damaged, old, refusing, crashing, hanging; what a built program needs before main' 'tsr-launcher-no-vulkan-loading-tests'),
    (Step 'LauncherNoVulkan' 'several launchers and their markers, and simulated systems: Remote Desktop, virtual machine, two cards, removed card, driver installed later' 'tsr-launcher-no-vulkan-instances-tests'),
    (Step 'LauncherNoVulkan' 'counterproofs: each of the launcher''s defences removed, detected by the check that passes on the product''s code' 'tsr-launcher-no-vulkan-counterproofs'),
    (Step 'UltrawideTitle' 'the title screen of a wider picture: what is recognised, what stays, every width, no seam or copy of a character, the hooks frame by frame, the nine builds'' title files (prepared games or packages where they are here, else SKIPPED), memory, cost and renderers' 'tsr-ultrawide-title-tests'),
    (Step 'UltrawideTitle' 'what a graphics card is given of the wider title: the nine builds'' own vertex buffers read as the renderers read them, limits, memory, giving up, Exit Game, passes (prepared games or packages where they are here, else SKIPPED)' 'tsr-ultrawide-title-card-tests'),
    (Step 'UltrawideTitle' 'counterproofs of the wider title: zoom, cuts, stretching, copies, seams, other scenes, black fades, invalid reads, other builds'' copies, renderers, gameplay framing, and the black screen of session 088' 'tsr-ultrawide-title-counterproofs'),
    (Step 'UltrawideTitle' 'the step of the pictures itself: frames of both platforms, of one, of none, a picture that does not hold, what an earlier run left (made-up frames)' -Block { . (Join-Path $root 'tests\ultrawide_title_runner_tests.ps1'); Invoke-UltrawideTitleRunnerTests } -Name 'ultrawide-title-runner'),
    (Step 'UltrawideTitle' 'the real title composed offline from its textures and both platforms'' frames at six sizes, measured and damaged on purpose, with its pictures in build\ultrawide-title (no window, not a capture of the game)' -Block { Invoke-UltrawideTitleProof } -Name 'ultrawide-title-proof'),
    (Step 'PtBrTitleAlignment' 'the title menu in Brazilian Portuguese: middle, height, proportion, spacing, light and place of its three rows in every state and frame of the nine builds, ten sizes, the official languages byte for byte, the menu as it was, and counterproofs, the black rectangle and light on another letter among them (prepared games or packages where they are here, else SKIPPED)' 'tsr-ptbr-title-alignment-tests'),
    (Step 'PtBrTitleAlignment' 'that menu composed offline from the title''s own textures before and after, measured against the original letters, at nine moments of the light, damaged on purpose, with its pictures in build\ptbr-title-alignment (no window, not a capture of the game)' -Block { Invoke-PtBrTitleProof } -Name 'ptbr-title-alignment-proof'),
    (Step 'CheatsMenuParity' 'F10 through the program''s own overlay: the cheat panel alone, never the Options menu, its place, size, rows and colours, the eleven cheats, keyboard, mouse and controller, the question before Max Meta-Chips, Portuguese and settings (no window)' 'tsr-cheats-menu-parity-tests'),
    (Step 'CheatsMenuParity' 'counterproofs of the cheat panel: F10 opening the Options menu as before, another place, size or colour, two menus, input or a confirmation that leaks, each built into a copy of the menus'' code' 'tsr-cheats-menu-parity-counterproofs'),
    (Step 'PtBrInfrastructure' 'one descriptor read from several threads: a read at a place never moves the read of another thread, with the order of the threads chosen by the test' 'tsr-descriptor-reads-tests'),
    (Step 'PtBrInfrastructure' 'which texts the game asks for, gives to an element and sends to be drawn: the places in the nine builds'' code and who calls them, changed code refused, the game''s own routines run with the hooks, from several threads too, limits and cost, each build alone and all in one process, and what a crash says (no game)' 'tsr-text-watch-tests'),
    (Step 'PtBrInfrastructure' 'place names and thought clouds in each of the nine versions, by its own code that breaks and shrinks them, its own box sizes and letters, over its own tables (cache\test-images; the prepared games or TSR_TEST_PACKAGES)' 'tsr-text-layout-tests'),
    (Step 'PtBrInfrastructure' 'the Portuguese (Brazil) corpus from the settings file to the bytes the game reads: texts, letters, pictures, regions, mods, partial and concurrent reads, log (made-up games)' 'tsr-ptbr-runtime-tests'),
    (Step 'PtBrInfrastructure' 'counterproofs: each rule of the translation against the defect it is there for, in copies of the port''s sources' 'tsr-ptbr-counterproofs'),
    (Step 'PtBrInfrastructure' 'the translation tools on made-up games of every region: inventory, regions, speakers, the five batches, sessions that are cut and go on, glossary and decisions, quality, imports, checks, fonts, logs, with defects put into them; then the port with what they made (needs Python 3)' 'tsr-ptbr-tools-tests'),
    (Step 'PtBrInfrastructure' 'the player''s own files, only read: text inventory and reports of every version that is here, each script, the links between regions, the five batches, the letters of its fonts, and a translation laid over it in memory (a version that is not here is SKIPPED)' 'tsr-ptbr-real-tests'),
    (Step 'PtBrInfrastructure' 'what these tests keep on the disk: copies of archives refused before they exist, small packs in their place, an update read over its base, links and cut writes (made-up files)' 'tsr-ptbr-storage-tests'),
    (Step 'PtBrInfrastructure' 'the storage report and ptbr-reports.zip: only named reports of this run, nothing of the game or of a person, its limit, after failures too, the two last lines' -Block { Invoke-PtBrReportsScript } -Name 'ptbr-reports'),
    (Step 'PtBrT01' 'the first batch on the player''s own game: every record in one state and reviewed, values, marks, letters, English left, terms, lines, widths, answers, evidence, the links and counts of every edition, the port''s rows, and each check against its defect (needs Python 3; SKIPPED without the game)' -Block { Invoke-PtBrBatchScript 'T01' } -Name 'ptbr-t01'),
    (Step 'PtBrT02' 'the second batch, the same way' -Block { Invoke-PtBrBatchScript 'T02' } -Name 'ptbr-t02'),
    (Step 'PtBrT03' 'the third batch, the same way' -Block { Invoke-PtBrBatchScript 'T03' } -Name 'ptbr-t03'),
    (Step 'PtBrT04' 'the fourth batch, the same way, and its own decisions: who is called doctor and who teacher, words one person says in another way, the names of places' -Block { Invoke-PtBrBatchScript 'T04' } -Name 'ptbr-t04'),
    (Step 'PtBrT05' 'the fifth batch, the same way: the Event Archive and the Mystery Files whole, the ten events of the ending, and no text of the game left' -Block { Invoke-PtBrBatchScript 'T05' } -Name 'ptbr-t05'),
    (Step 'PtBrFinal' 'the five batches in one reading of the game: what ptbr-t01 to ptbr-t05 test, each check against its defect (needs Python 3; SKIPPED without the game)' -Block { Invoke-PtBrBatches } -Name 'ptbr-batches'),
    (Step 'PtBrFinal' 'the translation as players get it: offered by the normal program, in both packages, every picture and video decided as in the official Spanish version, packs, the bytes it all adds, nothing of the game in the repository, documents that tell the same, with defects (needs Python 3)' -Block { Invoke-PtBrFinalScript } -Name 'ptbr-final'),
    (Step 'PtBrFinal' 'the built program, read as a file and never started: every text, picture and link of this checkout in it, whole and once, offered to the player, none of the authors'' notes, its size, and old, cut and damaged programs refused (builds the program)' 'tsr-ptbr-product-tests'),
    (Step 'PtBrT01' 'the translated batches laid over every version''s real files in memory: each text as translated, none refused, no edition with a text left without a link, nothing else changed, no file written (a version that is not here is SKIPPED)' 'tsr-ptbr-t01-tests'),
    (Step 'PtBrT01' 'the port''s own pages in Portuguese: buttons, labels, questions and the Cheats page in nine picture sizes at 100, 150 and 225%, no word cut, every letter in the fonts (frames never shown)' 'tsr-ptbr-ui-tests'),
    (Step 'PtBrT01' 'the translation tools: what run_086 found, and links read text by text with their defects, on made-up games (needs Python 3)' -Block { Invoke-PtBrLinksScript } -Name 'ptbr-links'),
    (Step 'PtBrT01' 'the reports of the player''s own game for ptbr-reports.zip: coverage of each edition, links, rules, batches, what the logs tell (needs Python 3; SKIPPED without the game)' -Block { Invoke-PtBrReportFiles } -Name 'ptbr-report-files')
)

# The test programs that prove an issue's fix; one can belong to several issues.
$issues = @(
    [pscustomobject]@{ Number = 1; Title = 'ultrawide and other aspect ratios'; Tests = @('tsr-ultrawide-tests', 'tsr-ultrawide-hooks-tests', 'tsr-ultrawide-presentation-tests', 'tsr-ultrawide-ui-tests') }
    [pscustomobject]@{ Number = 2; Title = 'support for mods'; Tests = @('tsr-mods-tests', 'tsr-mod-install-tests', 'tsr-mod-files-tests', 'tsr-mods-ui-tests') }
    [pscustomobject]@{ Number = 3; Title = 'support for the Asian edition CUSA18093'; Tests = @('tsr-regional-edition-tests', 'tsr-build-diagnosis-tests') }
    [pscustomobject]@{ Number = 4; Title = 'an unknown eboot.bin of CUSA19620 1.00'; Tests = @('tsr-executable-identity-tests') }
    [pscustomobject]@{ Number = 5; Title = 'CUSA18093 VERSION 01.02 is refused'; Tests = @('tsr-regional-edition-tests', 'tsr-build-diagnosis-tests') }
    [pscustomobject]@{ Number = 7; Title = 'black thumbnails in the save menu'; Tests = @('tsr-save-thumbnail-tests', 'tsr-save-image-tests') }
    [pscustomobject]@{ Number = 8; Title = 'Japanese style control scheme'; Tests = @('tsr-menu-buttons-tests', 'tsr-menu-buttons-ui-tests') }
    [pscustomobject]@{ Number = 10; Title = 'the Russian translation is refused'; Tests = @('tsr-russian-translation-tests', 'tsr-localization-tests', 'tsr-mod-install-tests') }
    [pscustomobject]@{ Number = 11; Title = 'cheats'; Tests = @('tsr-cheats-tests', 'tsr-cheats-ui-tests') }
    [pscustomobject]@{ Number = 12; Title = 'installing from an extracted game folder'; Tests = @('tsr-folder-install-tests', 'tsr-install-source-tests', 'tsr-install-concurrency-tests') }
)

# Run on Windows and Linux as an issue's tests are.
$bugReportAdmin = [pscustomobject]@{ Number = 'BugReportAdmin'; Title = 'bug report service, dashboard and My Reports'; Tests = @('worker-script', 'bug-report-admin-service', 'tsr-bug-report-tests', 'tsr-bug-report-feedback-tests', 'tsr-bug-report-ui-tests') }
$displayRuntimeLogs = [pscustomobject]@{ Number = 'DisplayRuntimeLogs'; Title = 'aspect settings on the Display page and the path of a run''s log'; Tests = @('tsr-run-log-tests', 'tsr-ultrawide-ui-tests', 'tsr-ultrawide-tests', 'tsr-graphics-tests', 'release-scripts') }
$featureParity = [pscustomobject]@{ Number = 'FeatureParity'; Title = 'the same features in the nine supported builds and in every renderer'; Tests = @('tsr-feature-parity-tests', 'tsr-build-parity-tests', 'tsr-platform-parity-tests', 'tsr-renderer-selection-tests', 'tsr-opengl-backend-tests', 'tsr-ultrawide-ui-tests', 'tsr-cheats-ui-tests', 'tsr-localization-tests', 'release-inputs') }
$bugReports01 = [pscustomobject]@{ Number = 'BugReports01'; Title = 'start-up crashes 13S-M9BG2T and 13S-LG67LF'; Tests = @('tsr-bugreports01-tests') }
$bugReports02 = [pscustomobject]@{ Number = 'BugReports02'; Title = 'exit on an impossible guest descriptor, report 13S-V7K86M, and one shader for different vertex formats'; Tests = @('tsr-bugreports02-tests') }
$bugReports03 = [pscustomobject]@{ Number = 'BugReports03'; Title = 'the European base game with an unknown eboot.bin, reports 13S-842S39, 13S-4XLDFM, 13S-KP8KE5, 13S-GLSNW7 and 13S-PWJZ7P'; Tests = @('tsr-bugreports03-tests', 'tsr-bugreports03-counterproofs') }
$bugReports04 = [pscustomobject]@{ Number = 'BugReports04'; Title = 'unsupported versions and their build map, long logs in a report, incomplete installations and unreadable packages, reports 13S-2HFTUB, 13S-YGD8FB and 13S-FHA699'; Tests = @('tsr-bugreports04-install-tests', 'tsr-bugreports04-package-tests', 'tsr-bugreports04-counterproofs', 'tsr-bugreports04-map-tests', 'tsr-bugreports04-report-tests', 'bugreports04-service', 'tsr-bugreports04-map-counterproofs', 'tsr-bugreports04-logs-tests', 'bugreports04-logs-service', 'tsr-bugreports04-logs-counterproofs', 'tsr-bugreports04-discovery-tests', 'tsr-bugreports04-preservation-tests', 'bugreports04-missing-service', 'tsr-bugreports04-discovery-counterproofs')
    First = @('tsr-bugreports04-map-tests', 'tsr-bugreports04-discovery-tests', 'tsr-bugreports04-install-tests') }
$bugReports05 = [pscustomobject]@{ Number = 'BugReports05'; Title = 'a crash on processors without MOVBE and BMI1, report 13S-3GVHS6'; Tests = @('tsr-bugreports05-tests', 'tsr-bugreports05-build-tests', 'tsr-bugreports05-counterproofs', 'tsr-isa-tests')
    First = @('tsr-bugreports05-build-tests', 'tsr-bugreports05-tests') }
$bugReports06 = [pscustomobject]@{ Number = 'BugReports06'; Title = 'gameplay at a few frames a second with Direct3D 11, report 13S-MQVR5U'; Tests = @('tsr-bugreports06-shader-tests', 'tsr-bugreports06-draw-tests', 'tsr-bugreports06-counterproofs', 'tsr-bugreports06-corpus-tests', 'tsr-bugreports06-review-tests', 'tsr-bugreports06-review-counterproofs')
    First = @('tsr-bugreports06-corpus-tests', 'tsr-bugreports06-shader-tests', 'tsr-bugreports06-draw-tests') }
$pr09 = [pscustomobject]@{ Number = 'PR09'; Title = 'the metadata entries of a package, pull request 9'; Tests = @('tsr-pr09-metadata-tests', 'tsr-pr09-install-tests', 'tsr-pr09-trophy-tests', 'tsr-pr09-counterproofs', 'pr09-script')
    First = @('tsr-pr09-install-tests', 'tsr-pr09-counterproofs') }
$cheatsWindowUltrawide = [pscustomobject]@{ Number = 'CheatsWindowUltrawide'; Title = 'the Cheats key, the window the game opens in and the wider picture'; Tests = @('tsr-cheats-hotkey-tests', 'tsr-cheats-hotkey-counterproofs', 'tsr-window-startup-tests', 'tsr-window-tests', 'tsr-ultrawide-scenes-tests', 'tsr-ultrawide-scenes-counterproofs', 'tsr-ultrawide-tests', 'tsr-ultrawide-hooks-tests', 'tsr-ultrawide-presentation-tests', 'tsr-save-thumbnail-tests', 'tsr-exit-game-tests', 'tsr-savedata-tests', 'tsr-exit-game-editions-tests', 'tsr-ultrawide-renderers-tests', 'tsr-skip-intro-scene-tests', 'tsr-window-flow-tests', 'save-snapshot', 'linux-lane', 'test-inventory')
    First = @('tsr-ultrawide-tests', 'tsr-ultrawide-hooks-tests', 'tsr-ultrawide-scenes-tests', 'tsr-exit-game-editions-tests', 'tsr-skip-intro-scene-tests', 'tsr-ultrawide-scenes-counterproofs', 'tsr-save-thumbnail-tests') }
$launcherNoVulkan = [pscustomobject]@{ Number = 'LauncherNoVulkan'; Title = 'the launcher on systems without usable Vulkan'; Tests = @('tsr-launcher-no-vulkan-tests', 'tsr-launcher-no-vulkan-ui-tests', 'tsr-renderer-selection-tests', 'tsr-launcher-no-vulkan-integration-tests', 'tsr-launcher-no-vulkan-loader-tests', 'tsr-launcher-no-vulkan-loading-tests', 'tsr-launcher-no-vulkan-instances-tests', 'tsr-launcher-no-vulkan-counterproofs')
    First = @('tsr-launcher-no-vulkan-loader-tests', 'tsr-launcher-no-vulkan-integration-tests', 'tsr-launcher-no-vulkan-counterproofs') }
$ultrawideTitle = [pscustomobject]@{ Number = 'UltrawideTitle'; Title = 'the title screen across a picture wider than 16:9'; Tests = @('tsr-ultrawide-title-tests', 'tsr-ultrawide-title-card-tests', 'tsr-ultrawide-title-counterproofs', 'tsr-ultrawide-scenes-tests', 'tsr-ultrawide-scenes-counterproofs', 'tsr-exit-game-tests', 'ultrawide-title-runner', 'ultrawide-title-proof') }

$ptBrInfrastructure = [pscustomobject]@{ Number = 'PtBrInfrastructure'; Title = 'the groundwork of the Portuguese (Brazil) translation'; Tests = @('tsr-ptbr-real-tests', 'tsr-ptbr-tools-tests', 'tsr-ptbr-counterproofs', 'tsr-ptbr-runtime-tests', 'tsr-ptbr-storage-tests', 'ptbr-reports', 'tsr-descriptor-reads-tests', 'tsr-text-watch-tests', 'tsr-mods-ui-tests', 'tsr-mods-tests', 'tsr-mod-files-tests', 'tsr-localization-tests', 'tsr-russian-translation-tests', 'tsr-launcher-tests', 'tsr-bug-report-tests', 'tsr-exit-game-tests', 'tsr-build-parity-tests')
    First = @('tsr-ptbr-real-tests', 'tsr-ptbr-tools-tests', 'tsr-mods-ui-tests', 'tsr-ptbr-counterproofs') }
$ptBrInfrastructureFixes = [pscustomobject]@{ Number = 'PtBrInfrastructureFixes'; Title = 'the groundwork of the Portuguese (Brazil) translation, its own tests alone'; Tests = @('tsr-ptbr-real-tests', 'tsr-ptbr-tools-tests', 'tsr-ptbr-counterproofs', 'tsr-ptbr-runtime-tests', 'tsr-ptbr-storage-tests', 'ptbr-reports', 'tsr-mods-ui-tests', 'tsr-launcher-tests')
    First = $ptBrInfrastructure.First }
$ptBrShared = @('tsr-ptbr-t01-tests', 'tsr-ptbr-runtime-tests', 'tsr-ptbr-counterproofs', 'tsr-ptbr-ui-tests', 'tsr-ptbr-storage-tests', 'tsr-mods-ui-tests', 'tsr-launcher-tests', 'tsr-game-feature-tests', 'tsr-exit-game-tests', 'ptbr-links', 'ptbr-report-files', 'ptbr-reports')
$ptBrT01 = [pscustomobject]@{ Number = 'PtBrT01'; Title = 'the first batch of the Portuguese (Brazil) translation'; Tests = @('ptbr-t01') + $ptBrShared
    First = @('tsr-ptbr-t01-tests', 'tsr-mods-ui-tests', 'tsr-ptbr-ui-tests') }
$ptBrT02 = [pscustomobject]@{ Number = 'PtBrT02'; Title = 'the second batch of the Portuguese (Brazil) translation'; Tests = @('ptbr-t02') + $ptBrShared
    First = $ptBrT01.First }
$ptBrT03 = [pscustomobject]@{ Number = 'PtBrT03'; Title = 'the third batch of the Portuguese (Brazil) translation'; Tests = @('ptbr-t03') + $ptBrShared
    First = $ptBrT01.First }
$ptBrT04 = [pscustomobject]@{ Number = 'PtBrT04'; Title = 'the fourth batch of the Portuguese (Brazil) translation'; Tests = @('ptbr-t04') + $ptBrShared
    First = $ptBrT01.First }
$ptBrT05 = [pscustomobject]@{ Number = 'PtBrT05'; Title = 'the fifth batch of the Portuguese (Brazil) translation'; Tests = @('ptbr-t05', 'ptbr-final') + $ptBrShared
    First = $ptBrT01.First }
# ptbr-links is part of tsr-ptbr-tools-tests, and tsr-ptbr-real-tests writes what ptbr-report-files does.
$ptBrFinal = [pscustomobject]@{ Number = 'PtBrFinal'; Title = 'the whole Portuguese (Brazil) translation'; Tests = @(@('ptbr-final', 'ptbr-batches', 'exit-game-layout') + $ptBrInfrastructure.Tests + @($ptBrShared | Where-Object { $_ -notin 'ptbr-links', 'ptbr-report-files' }) + @('tsr-ultrawide-title-tests', 'tsr-ultrawide-title-card-tests', 'tsr-skip-intro-scene-tests', 'tsr-game-hook-tests', 'tsr-menu-buttons-tests', 'tsr-ptbr-product-tests', 'tsr-exit-game-editions-tests') | Select-Object -Unique)
    First = @('tsr-ptbr-real-tests', 'tsr-russian-translation-tests', 'tsr-localization-tests', 'tsr-ptbr-t01-tests', 'tsr-ptbr-tools-tests', 'tsr-mods-ui-tests', 'tsr-ptbr-ui-tests', 'tsr-ptbr-counterproofs') }
$ptBrRun087Fixes = [pscustomobject]@{ Number = 'PtBrRun087Fixes'; Title = 'what run_087 of the Portuguese (Brazil) translation found, and what the fixes touch'; Tests = @('ptbr-batches', 'ptbr-final', 'exit-game-layout', 'tsr-ptbr-real-tests', 'tsr-ptbr-tools-tests', 'tsr-ptbr-t01-tests', 'tsr-ptbr-runtime-tests', 'tsr-ptbr-counterproofs', 'tsr-mods-ui-tests', 'tsr-localization-tests', 'tsr-ultrawide-title-tests', 'tsr-ultrawide-title-card-tests', 'tsr-ultrawide-title-counterproofs', 'tsr-ultrawide-scenes-tests', 'tsr-exit-game-tests', 'tsr-exit-game-editions-tests', 'tsr-menu-buttons-tests', 'tsr-cheats-tests', 'ptbr-reports')
    First = @('tsr-ptbr-real-tests', 'tsr-ptbr-tools-tests', 'tsr-ptbr-t01-tests', 'tsr-ultrawide-title-tests', 'tsr-ultrawide-title-card-tests', 'tsr-ultrawide-title-counterproofs', 'tsr-localization-tests') }
# Only names what the programs and scripts run of themselves, "name=1,2;other=3".
$ptBrRun088Fixes = [pscustomobject]@{ Number = 'PtBrRun088Fixes'; Title = 'the seven executions that failed in run_088, their affected scenarios alone'; Tests = @('tsr-ptbr-tools-tests', 'tsr-ptbr-runtime-tests', 'tsr-ptbr-counterproofs', 'tsr-localization-tests', 'ptbr-final')
    LinuxTests = @('tsr-ptbr-tools-tests', 'tsr-localization-tests')
    Only = 'tsr-ptbr-tools-tests=301;ptbr_tests=619,639,715,716,727,786;tsr-ptbr-runtime-tests=12,73,74,78,86;tsr-ptbr-counterproofs=127,168,169,172,182;tsr-localization-tests=101;localization_tests=104,126,130;ptbr_final_tests=versions'
    First = @('tsr-ptbr-tools-tests', 'tsr-localization-tests') }
$ptBrFinalReview = [pscustomobject]@{ Number = 'PtBrFinalReview'; Title = 'what run_090 left open: the built programs, the nine builds'' own archives, and what the last review changed'; Tests = @('tsr-ptbr-product-tests', 'tsr-game-feature-tests', 'tsr-exit-game-editions-tests', 'tsr-platform-parity-tests', 'tsr-ptbr-runtime-tests', 'tsr-ptbr-counterproofs', 'tsr-ptbr-ui-tests', 'tsr-mods-ui-tests', 'tsr-mods-tests', 'tsr-ptbr-tools-tests', 'tsr-launcher-tests', 'tsr-bug-report-tests', 'tsr-bugreports04-logs-tests', 'exit-game-layout', 'ptbr-t05', 'ptbr-final', 'ptbr-reports', 'release-scripts', 'linux-lane', 'ultrawide-title-runner', 'testrunner-format', 'testrunner-runs', 'testrunner-runner')
    Only = 'tsr-ptbr-tools-tests=301;ptbr_tests=211,212,217,230,267,274,609,616,623,647,739,787,788,789,790,791,792,793,794'
    First = @('tsr-game-feature-tests', 'tsr-exit-game-editions-tests', 'tsr-ptbr-tools-tests', 'tsr-ptbr-counterproofs') }
$ptBrRun091Fixes = [pscustomobject]@{ Number = 'PtBrRun091Fixes'; Title = 'the four programs that failed in run_091 on both platforms, their affected scenarios alone, and the reports'; Tests = @('tsr-exit-game-editions-tests', 'tsr-game-feature-tests', 'tsr-ptbr-runtime-tests', 'tsr-ptbr-counterproofs', 'ptbr-final', 'ptbr-reports')
    Only = 'tsr-ptbr-counterproofs=121,122,125,139,182,184,185;tsr-ptbr-runtime-tests=7,29,86,87,88,89,90,91;tsr-exit-game-editions-tests=918,921,926,929;tsr-game-feature-tests=3,10;ptbr_final_tests=sizes'
    First = @('tsr-exit-game-editions-tests', 'tsr-game-feature-tests') }
$ptBrRuntimeObservation = [pscustomobject]@{ Number = 'PtBrRuntimeObservation'; Title = 'which texts reach the screen and in which language: the hooks, what the log says of them, the width of texts in the nine builds, and session 094'; Tests = @('tsr-text-watch-tests', 'tsr-text-layout-tests', 'tsr-build-parity-tests', 'tsr-ptbr-runtime-tests', 'tsr-ptbr-counterproofs', 'tsr-ptbr-t01-tests', 'tsr-ptbr-tools-tests', 'tsr-mods-tests', 'tsr-ptbr-product-tests')
    Only = 'tsr-ptbr-runtime-tests=12,14,15,28,32,33,34,36,39,40,41,45,47,48,49,56,87,88,90,91,92,93,94,95,96,97,98,99,100,101,102,103,104,105,106,107,108,109,110,111,112,113,114,115,116,117,118,119,120;tsr-ptbr-counterproofs=126,127,128,129,130,139,142,144,145,146,147,182,184,185,186,187,188,189,190,191,192,193,194,195,196,197,198,199,200,201,202,203,204,205,206,207,208,209,210,211,212,213,214;tsr-ptbr-tools-tests=301;ptbr_tests=631,645,648,702,703,730,744,745,777,795,796,797,798,799,800,801,802,803,804,805,806,807,808'
    First = @('tsr-ptbr-t01-tests', 'tsr-ptbr-counterproofs', 'tsr-ptbr-runtime-tests', 'tsr-text-layout-tests') }
$ptBrRun093Fixes = [pscustomobject]@{ Number = 'PtBrRun093Fixes'; Title = 'the six programs that failed in run_093, what never ran in them, and the official languages'; Tests = @('tsr-text-watch-tests', 'tsr-text-layout-tests', 'tsr-ptbr-runtime-tests', 'tsr-ptbr-counterproofs', 'tsr-ptbr-t01-tests', 'tsr-ptbr-tools-tests')
    Only = 'tsr-ptbr-runtime-tests=12,14,15,32,33,34,36,39,45,47,48,87,94,95,96,97,98,99,100,101,102,103,104,105,106,107,108,109,110,111,112,113,114,115,116,117,118,119,120,121,122;tsr-ptbr-counterproofs=127,128,129,130,144,199,201,202,207,208,209,213,214,215,216,217;tsr-ptbr-t01-tests=1,13,15;tsr-ptbr-tools-tests=301;ptbr_tests=797,798,799,800,801,802,803,806,807,808'
    First = @('tsr-ptbr-t01-tests', 'tsr-ptbr-runtime-tests', 'tsr-ptbr-counterproofs', 'tsr-text-layout-tests') }
$ptBrRun094Fixes = [pscustomobject]@{ Number = 'PtBrRun094Fixes'; Title = 'the two programs that failed in run_094, with all nine builds'; Tests = @('tsr-text-watch-tests', 'tsr-text-layout-tests') }
$ptBrTitleAlignment = [pscustomobject]@{ Number = 'PtBrTitleAlignment'; Title = 'the three rows of the title menu in Portuguese (Brazil)'; Tests = @('tsr-ptbr-title-alignment-tests', 'tsr-exit-game-editions-tests', 'tsr-exit-game-tests', 'ultrawide-title-runner', 'ptbr-title-alignment-proof')
    Only = 'tsr-exit-game-editions-tests=918,921,926,929'
    First = @('tsr-exit-game-editions-tests', 'tsr-ptbr-title-alignment-tests') }
$cheatsMenuParity = [pscustomobject]@{ Number = 'CheatsMenuParity'; Title = 'the cheat panel of F10'; Tests = @('tsr-cheats-menu-parity-tests', 'tsr-cheats-menu-parity-counterproofs', 'tsr-cheats-hotkey-tests', 'tsr-cheats-hotkey-counterproofs', 'tsr-cheats-ui-tests', 'tsr-input-release-tests', 'tsr-input-release-counterproofs')
    First = @('tsr-cheats-menu-parity-tests', 'tsr-cheats-menu-parity-counterproofs') }
$packageIntegrity = [pscustomobject]@{ Number = 'PackageIntegrity'; Title = 'the packages of a release, their manifest and notes, and the updater that replaces them'; Tests = @('tsr-update-tests', 'tsr-update-network-tests', 'tsr-update-helper-tests', 'tsr-platform-parity-tests', 'package-integrity', 'package-skip-tests', 'release-scripts', 'release-inputs', 'single-executable', 'ubuntubuild-guards', 'ubuntubuild-import', 'ubuntubuild-mirror', 'ubuntubuild-windows', 'ptbr-reports')
    First = @('package-skip-tests', 'package-integrity') }
# Every step once. Left out is what another of them runs whole: ptbr-batches the five batches, tsr-ptbr-tools-tests and
# tsr-ptbr-real-tests the links and report files, bug-report-service every test of the service.
$inAnother = 'ptbr-t01', 'ptbr-t02', 'ptbr-t03', 'ptbr-t04', 'ptbr-t05', 'ptbr-links', 'ptbr-report-files', 'bug-report-admin-service', 'bugreports04-service', 'bugreports04-logs-service', 'bugreports04-missing-service'
$onWindowsOnly = 'tsr-memory-windows-tests', 'tsr-log-tests', 'tsr-update-helper-tests'
$knownSteps = $steps
$everyTest = @($steps | ForEach-Object { $_.Name } | Where-Object { $_ -notin $inAnother })
$release020Final = [pscustomobject]@{ Number = 'Release020Final'; Title = 'version 0.2.0 as a whole'; Tests = $everyTest
    LinuxTests = @($everyTest | Where-Object { $_ -notin $onWindowsOnly })
    Smoke = @('release-smoke', 'tsr-release-smoke-tests', 'tsr-cheats-menu-parity-tests', 'tsr-cheats-menu-parity-counterproofs', 'tsr-cheats-hotkey-tests', 'tsr-cheats-hotkey-counterproofs', 'tsr-build-parity-tests'); Critical = @('release-smoke', 'tsr-release-smoke-tests')
    First = @('tsr-ptbr-real-tests', 'tsr-bugreports04-map-tests', 'tsr-ultrawide-scenes-tests', 'tsr-ptbr-tools-tests', 'tsr-ptbr-t01-tests', 'tsr-bugreports02-tests', 'tsr-ultrawide-hooks-tests', 'tsr-bugreports05-build-tests', 'tsr-ultrawide-tests', 'tsr-bugreports04-install-tests', 'tsr-bugreports04-discovery-tests', 'tsr-run-log-tests', 'tsr-russian-translation-tests', 'tsr-mods-ui-tests', 'tsr-localization-tests', 'tsr-folder-install-tests', 'tsr-cheats-ui-tests', 'tsr-cheats-tests', 'tsr-menu-buttons-tests') }

# Its earlier name.
$release020Run101Fixes = $release020Final
$known = $steps
. (Join-Path $PSScriptRoot '_issue_tests.ps1')

# One script or several, in the process tools\_scheduler.ps1 started for them; it reads the results from a file.
if ($Step) {
    Import-TestNative
    $results = $env:TSR_STEP_RESULTS
    Remove-Item Env:\TSR_STEP_RESULTS -ErrorAction SilentlyContinue
    foreach ($name in $Step | ForEach-Object { $_ -split ',' }) {
        $one = @($steps | Where-Object { $_.Name -eq $name -and $_.Block })
        if (-not $one.Count) { Stop-Tool "Unknown script '$name'." }
        $clock = [Diagnostics.Stopwatch]::StartNew()
        try { $result = @(& $one[0].Block)[-1] } catch { $result = Result 'FAIL' "the step failed: $($_.Exception.Message)" }
        $line = ConvertTo-Json ([ordered]@{ Name = $name; State = $result.State; Reason = $result.Reason; Notes = @($result.Notes); Checks = $result.Checks; Code = $result.Code; Seconds = [Math]::Round($clock.Elapsed.TotalSeconds, 1) }) -Depth 3 -Compress
        if ($results) { [IO.File]::AppendAllText($results, "$line`n") } else { Show-Line $line }
    }
    exit 0
}

# A group of its own tests, or the steps under its name.
$groups = @{}
foreach ($one in $bugReportAdmin, $displayRuntimeLogs, $featureParity, $bugReports01, $bugReports02, $bugReports03, $bugReports04, $bugReports05, $bugReports06, $pr09, $cheatsWindowUltrawide, $launcherNoVulkan, $ultrawideTitle,
    $ptBrInfrastructure, $ptBrInfrastructureFixes, $ptBrT01, $ptBrT02, $ptBrT03, $ptBrT04, $ptBrT05, $ptBrFinal, $ptBrRun087Fixes, $ptBrRun088Fixes, $ptBrFinalReview, $ptBrRun091Fixes, $ptBrRuntimeObservation, $ptBrRun093Fixes, $ptBrRun094Fixes,
    $ptBrTitleAlignment, $cheatsMenuParity, $packageIntegrity, $release020Final) { $groups[$one.Number] = $one }
$groups['Release020Run101Fixes'] = $release020Run101Fixes
$groups['All'] = [pscustomobject]@{ Number = 'All'; Title = 'every test'; Tests = $release020Final.Tests; LinuxTests = $release020Final.LinuxTests; First = $release020Final.First }
foreach ($name in $groupOrder) { if (-not $groups[$name]) { $groups[$name] = [pscustomobject]@{ Number = $name; Title = 'the steps under that name'; Tests = @($steps | Where-Object { $_.Group -eq $name } | ForEach-Object { $_.Name }) } } }

if ($List -and -not $byIssue -and $Group -contains 'All' -and -not $Filter.Count) {
    foreach ($name in $groupOrder) {
        Write-Host $name -ForegroundColor Cyan
        foreach ($one in $steps | Where-Object { $_.Group -eq $name }) { Write-Host "  $($one.Title)$(if ($one.Target) { " [$($one.Target)]" })" }
    }
    Write-Host "$($groupOrder.Count) group(s), $($steps.Count) step(s)"
    exit 0
}

$chosen = @(if ($byIssue) { Select-Issues $issues $Issue } elseif ($Group -contains 'All') { $groups['All'] } else { $Group | ForEach-Object { $groups[$_] } })
$plan = @(Get-IssuePlan $chosen $steps @(if ($Platform -eq 'All') { 'Windows', 'Linux' } else { $Platform }))
if ($Filter.Count) {
    $plan = @(Select-PlanNames $plan $Filter)
    if (-not $plan.Count) { Stop-Tool "No test here is named like $($Filter -join ', ')." }
}
if ($List) { Show-IssuePlan $chosen $plan; exit 0 }
$first = @($chosen | ForEach-Object { if ($_.PSObject.Properties['First']) { $_.First } } | Select-Object -Unique)
$order = [pscustomobject]@{ First = $first; Smoke = $release020Final.Smoke; Critical = $release020Final.Critical }
$only = if ($chosen.Count -eq 1 -and $chosen[0].PSObject.Properties['Only']) { $chosen[0].Only } else { '' }
exit (Invoke-IssueTests $plan $TimeoutSeconds $order $only -Force:$Force)
