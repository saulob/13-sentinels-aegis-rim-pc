# tools\package-release.ps1 -SkipTests, -LinuxOnly, -NotesOnly and -VerifyOnly on made-up checkouts: the real release script with stand-ins
# for the build, Ninja, Git and WSL. Nothing is compiled, packaged, published or started in a distribution.
[CmdletBinding()]
param([int]$TimeoutSeconds = 720)

$root = Split-Path -Parent $PSScriptRoot
. (Join-Path $root 'tools\_common.ps1')
. (Join-Path $root 'tools\release-inputs.ps1')
. (Join-Path $root 'tools\release-run.ps1')
. (Join-Path $root 'tools\package-manifest.ps1')
. (Join-Path $root 'tests\runner_lab.ps1')

$script:checks = 0
$script:failures = 0
function Check([bool]$Passed, [string]$Name) {
    $script:checks++
    if (-not $Passed) { $script:failures++; [Console]::WriteLine("FAIL: $Name") }
}

$windows = '13SentinelsAegisRimPC-v9.9.9-windows-x64'
$linux = '13SentinelsAegisRimPC-v9.9.9-x86_64'
$first = '13SentinelsAegisRimPC-v0.1.0-windows-x64.zip'

# One program that behaves by the name it has. FAKE_CASE has the words of what goes wrong.
$standIn = @'
using System;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
[assembly: System.Reflection.AssemblyInformationalVersion("9.9.9")]
static class StandIn {
    static readonly string Tree = Environment.GetEnvironmentVariable("FAKE_TREE");
    static bool Is(string word) { return (" " + Environment.GetEnvironmentVariable("FAKE_CASE") + " ").Contains(" " + word + " "); }
    static void WriteContract(string file, string more) {
        string[] builds = { @BUILDS@ };
        Directory.CreateDirectory(Path.GetDirectoryName(file));
        File.WriteAllText(file, "port 9.9.9\nbuilds 9\n" + string.Concat(builds.Select(b => "build " + b + "\n  image.identity 1\n").ToArray()) + more);
    }
    static string Sum(string file) { return BitConverter.ToString(SHA256.Create().ComputeHash(File.ReadAllBytes(file))).Replace("-", "").ToLowerInvariant(); }
    static void WriteRecord(string image, bool origins) {
        string pin = Regex.Match(File.ReadAllText(Path.Combine(Tree, @"patches\appimage-runtime\baseline.env")), "RUNTIME_SHA256=(\\w+)").Groups[1].Value;
        string folder = Path.Combine(Tree, @"build\release");
        Directory.CreateDirectory(folder);
        File.WriteAllText(Path.Combine(folder, "package-record-linux.txt"), "package\t-\t" + new FileInfo(image).Length + "\t" + Sum(image) + "\t" + Path.GetFileName(image) + "\n"
            + "runtime\t-\t9\t" + (Is("other-runtime") ? new string('d', 64) : pin) + "\truntime-x86_64\nfile\t755\t7\t" + new string('2', 64) + "\tAppRun\n"
            + (origins && !Is("no-origin") ? "origin\t-\t-\tmade up\tAppRun\n" : "") + "tool\t-\t-\t1.0\tclang\n");
    }
    static int Main(string[] a) {
        string self = System.Reflection.Assembly.GetExecutingAssembly().Location, name = Path.GetFileNameWithoutExtension(self);
        Console.OutputEncoding = new UTF8Encoding(false);
        File.AppendAllText(Path.Combine(Tree, @"build\calls.txt"), name + string.Concat(a.Select(x => "<" + x + ">").ToArray()) + "\n");
        switch (name) {
            case "git":
                if (a.Contains("rev-parse")) Console.WriteLine("bbb");
                else if (!a.Contains("status") && !a.Contains("config")) Console.WriteLine("v0.1.0 aaa");
                return 0;
            case "ninja":
                if (Is("ninja-fails")) return 1;
                if (a.Contains("tsr_game")) Console.WriteLine(Is("stale") ? "[1/2] Linking CXX executable" : "ninja: no work to do.");
                if (!a.Contains("tsr-platform-parity-tests")) return 0;
                if (Is("parity-fails")) return 1;
                string folder = Path.Combine(Tree, @"build\cmake\clang64\bin");
                Directory.CreateDirectory(folder);
                File.Copy(self, Path.Combine(folder, "tsr-platform-parity-tests.exe"), true);
                return 0;
            case "tsr-platform-parity-tests": WriteContract(a[1], ""); return 0;
            case "wsl": return Wsl(a);
        }
        return 9;
    }
    static int Wsl(string[] a) {
        if (a[0] == "--list") return 0;
        if (a[3] == "/bin/sh") { Console.WriteLine("Linux x86_64 20.04"); return 0; }
        if (a[3] == "/usr/bin/wslpath") { Console.WriteLine("/win/" + a[6].Replace('\\', '/')); return 0; }
        if (a[3] == "/bin/bash" && a[a.Length - 1] == "--manifest") {
            File.WriteAllText(a[6].Substring(5) + ".manifest", "AppImage runtime build manifest\nupstream: repo tag 1 commit abc\nalpine: 3 minirootfs sha256 def\nruntime: made up sha256 " + a[5] + "\n");
            return 0;
        }
        if (a[3] != "/usr/bin/env") return 1;
        int check = Math.Max(Array.IndexOf(a, "--verify"), Array.IndexOf(a, "--compare"));
        if (check >= 0) {
            if (Is("linux-refuses")) return 4;
            WriteRecord(a[check + 1].Substring(5), a[check] == "--compare");
            return 0;
        }
        Console.WriteLine("\n==> 13 Sentinels: Aegis Rim PC Port 9.9.9 - Linux AppImage (local only)");
        if (Is("linux-fails")) return 7;
        if (Is("zip-touched")) File.AppendAllText(Path.Combine(Tree, @"dist\@WINDOWS@.zip"), "x");
        WriteContract(Path.Combine(Tree, @"build\release\feature-contract-linux.txt"), Is("other-contract") ? "only here\n" : "");
        if (Is("no-appimage")) return 0;
        int at = Array.IndexOf(a, "--out-dir");
        string folder = at < 0 ? Path.Combine(Tree, "dist") : a[at + 1].Substring(5), image = Path.Combine(folder, "@LINUX@.AppImage");
        Directory.CreateDirectory(Path.Combine(folder, "@LINUX@-symbols"));
        File.WriteAllText(image, "new image");
        WriteRecord(image, true);
        File.WriteAllText(image + ".sha256", (Is("bad-sum") ? new string('0', 64) : Sum(image)) + "  @LINUX@.AppImage\n");
        return 0;
    }
}
'@
$standIn = $standIn.Replace('@BUILDS@', (@($script:NineBuilds | ForEach-Object { "`"$_`"" }) -join ', ')).Replace('@LINUX@', $linux).Replace('@WINDOWS@', $windows)

$package = @'
param([switch]$SkipBuild, [switch]$Clean, [string]$VerifyOnly, [string]$Compare, [string]$RecordFile, [switch]$SkipTests, [string]$OutputFolder)
$tree = $env:FAKE_TREE
$case = " $env:FAKE_CASE "
$name = '@WINDOWS@'
$said = foreach ($key in @($PSBoundParameters.Keys | Sort-Object)) { "<$key=$($PSBoundParameters[$key])>" }
[IO.File]::AppendAllText("$tree\build\calls.txt", "package.ps1$($said -join '')<jobs=$env:TSR_COMPILE_JOBS>`n")
function Write-Record([string]$Zip, [bool]$Origins) {
    $files = @('13_sentinels_aegis_rim.exe', 'trg-updater.exe') + @(if ($case -like '* extra-file *') { 'extra.dll' })
    $lines = @("package`t-`t$((Get-Item -LiteralPath $Zip).Length)`t$((Get-FileHash -LiteralPath $Zip -Algorithm SHA256).Hash.ToLowerInvariant())`t$(Split-Path $Zip -Leaf)")
    foreach ($file in $files) { $lines += "file`t-`t7`t$('1' * 64)`t$file"; if ($Origins) { $lines += "origin`t-`t-`tmade up`t$file" } }
    $to = if ($RecordFile) { $RecordFile } else { "$tree\build\release\package-record-windows.txt" }
    [void][IO.Directory]::CreateDirectory((Split-Path $to))
    [IO.File]::WriteAllLines($to, [string[]]$lines)
}
if ($VerifyOnly -or $Compare) {
    if ($case -like '* unclean *') { exit 1 }
    if ($RecordFile) { Write-Record "$VerifyOnly$Compare" ([bool]$Compare) }
    exit 0
}
if ($case -like '* windows-fails *') { Write-Host 'error: Build failed'; exit 5 }
if ($case -like '* source-changes *') { [IO.File]::WriteAllText("$tree\src\a.c", 'int b;') }
$dist = if ($OutputFolder) { $OutputFolder } else { "$tree\dist" }
foreach ($old in "$dist\$name", "$dist\$name-symbols") { if (Test-Path -LiteralPath $old) { Remove-Item -LiteralPath $old -Recurse -Force } }
foreach ($folder in "$dist\$name", "$dist\$name-symbols") { [void][IO.Directory]::CreateDirectory($folder) }
$program = if ($case -like '* old-program *') { $env:FAKE_OLD_PROGRAM } else { $env:FAKE_PROGRAM }
foreach ($file in '13_sentinels_aegis_rim.exe', 'trg-updater.exe') { Copy-Item -LiteralPath $program "$dist\$name\$file" }
if ($case -like '* no-zip *') { exit 0 }
[IO.File]::WriteAllText("$dist\$name.zip", 'new zip')
$sum = if ($case -like '* bad-zip-sum *') { '0' * 64 } else { (Get-FileHash -LiteralPath "$dist\$name.zip" -Algorithm SHA256).Hash.ToLowerInvariant() }
[IO.File]::WriteAllText("$dist\$name.zip.sha256", "$sum  $name.zip`n")
Write-Record "$dist\$name.zip" $true
exit 0
'@.Replace('@WINDOWS@', $windows)

$parityBranch = "        } elseif (`$SkipTests) {`n            `$env:PATH"
$cases = [ordered]@{
    good = @{}
    default = @{ Options = '' }
    both = @{ Options = '-SkipTests -SkipBuild'; Says = 'chooseoneofthem' }
    locked = @{ Lock = $true; Says = 'wereputback' }
    'windows-fails' = @{ Says = 'package.ps1failed(exit5)' }
    unclean = @{ Says = 'didnotpass' }
    'no-zip' = @{ Says = "missing:$windows.zip" }
    'bad-zip-sum' = @{ Says = "$windows.zip.sha256doesnotmatchthefile" }
    'old-program' = @{ Says = "isversion'9.9.8'" }
    'parity-fails' = @{ Says = 'didnotbuild' }
    'linux-fails' = @{ Says = 'package-release-linux.shfailed(exit7)' }
    'no-appimage' = @{ Says = "missing:$linux.AppImage" }
    'bad-sum' = @{ Says = "$linux.AppImage.sha256doesnotmatchthefile" }
    'other-contract' = @{ Says = 'onlyonLinux:onlyhere' }
    'other-runtime' = @{ Says = 'thepinnedoneis' }
    'no-origin' = @{ Says = "nooriginisknownforAppRunin$linux.AppImage" }
    'source-changes' = @{ Says = 'changedwhilethepackagesweremade:src/a.c' }
    'defect: the suite runs' = @{ From = $parityBranch; To = $parityBranch.Replace('$SkipTests', '$false') }
    'defect: nothing is compiled' = @{ From = "`$windowsArgs += '-SkipTests'`n"; To = "`$windowsArgs += '-SkipBuild'`n" }
    'defect: Linux is not told' = @{ From = "`$linuxArgs += '--skip-tests', "; To = '$linuxArgs += ' }
    'defect: straight into dist' = @{ Case = 'linux-fails'; From = "`$dist = if (`$finished) { `$final } else { Join-Path `$release 'staging' }"; To = '$dist = $final' }
}

# What -NotesOnly and -VerifyOnly do with packages that have a manifest. Change gets the tree before the run.
$manifestCheck = "    `$problems.AddRange([string[]]@(Get-ManifestProblems `$manifest `$version"
$finished = [ordered]@{
    verify = @{ Options = '-VerifyOnly' }
    notes = @{ Options = '-NotesOnly'; Change = { param($tree) [IO.File]::AppendAllText("$tree\packaging\release-notes.md", "- a new line`n") } }
    'notes and tests' = @{ Options = '-NotesOnly -SkipTests'; Says = 'giveoneofthemwithout' }
    'no manifest' = @{ Options = '-VerifyOnly'; Says = 'package-manifest-v9.9.9.jsonismissing'; Change = { param($tree) Remove-Item -LiteralPath "$tree\build\release\package-manifest-v9.9.9.json" } }
    'damaged manifest' = @{ Options = '-NotesOnly'; Says = 'package-manifest-v9.9.9.jsoncannotberead'; Change = { param($tree) [IO.File]::WriteAllText("$tree\build\release\package-manifest-v9.9.9.json", '{"format":1,') } }
    'another ZIP' = @{ Options = '-NotesOnly'; Says = "$windows.zipisnottherecordedfile"; Change = { param($tree) Write-Package "$tree\dist" "$windows.zip" 'another zip' } }
    'another AppImage' = @{ Options = '-VerifyOnly'; Says = "$linux.AppImageisnottherecordedfile"; Change = { param($tree) Write-Package "$tree\dist" "$linux.AppImage" 'another image' } }
    'a changed AppImage' = @{ Options = '-NotesOnly'; Says = "$linux.AppImage.sha256doesnotmatchthefile"; Change = { param($tree) [IO.File]::AppendAllText("$tree\dist\$linux.AppImage", 'x') } }
    'extra-file' = @{ Options = '-VerifyOnly'; Says = "notrecorded,in$windows.zip:extra.dll" }
    'other-runtime' = @{ Options = '-NotesOnly'; Says = 'thepinnedoneis' }
    unclean = @{ Options = '-VerifyOnly'; Says = 'didnotpasstools\package.ps1-VerifyOnly' }
    'linux-refuses' = @{ Options = '-NotesOnly'; Says = 'didnotpasstools/package-release-linux.sh(exit4)' }
    'open notes' = @{ Options = '-VerifyOnly'; Says = 'PENDINGispublished'; Change = { param($tree) [IO.File]::AppendAllText("$tree\dist\release-notes-v9.9.9.md", "- Linux AppImage: PENDING`n") } }
    'defect: the manifest is not read' = @{ Options = '-VerifyOnly'; Case = 'extra-file'; From = $manifestCheck; To = $manifestCheck.Replace('$problems.AddRange', '$null = @').Replace('= @(', '= (') }
}

# What -LinuxOnly does. Change gets the tree before the run; Early ends before anything is built.
$frozenBranch = "if (`$LinuxOnly) {`n    Write-Step 'Reading the frozen Windows ZIP"
$linuxSteps = "`$linuxArgs += '--skip-tests', '--out-dir'"
$linuxOnly = [ordered]@{
    'only good' = @{}
    'only recorded' = @{ Change = { param($tree) Write-PriorManifest $tree } }
    'only linux-fails' = @{ Says = 'package-release-linux.shfailed(exit7)' }
    'only no-appimage' = @{ Says = "missing:$linux.AppImage"; Change = { param($tree) Write-Package "$tree\build\release\staging" "$linux.AppImage" 'an image of an earlier run' } }
    'only bad-sum' = @{ Says = "$linux.AppImage.sha256doesnotmatchthefile" }
    'only other-contract' = @{ Says = 'onlyonLinux:onlyhere' }
    'only other-runtime' = @{ Says = 'thepinnedoneis' }
    'only no-origin' = @{ Says = "nooriginisknownforAppRunin$linux.AppImage" }
    'only zip-touched' = @{ Says = 'theZIPindistorits.sha256changed'; Touched = $true }
    'only unclean' = @{ Says = "$windows.zipdidnotpasstools\package.ps1-VerifyOnly"; Early = $true }
    'only no zip' = @{ Says = "missing:$windows.zip"; Early = $true; Change = { param($tree) Remove-Item -LiteralPath "$tree\dist\$windows.zip" } }
    'only damaged zip' = @{ Says = "$windows.zip.sha256doesnotmatchthefile"; Early = $true; Change = { param($tree) [IO.File]::AppendAllText("$tree\dist\$windows.zip", 'x') } }
    'only no contract' = @{ Says = 'Linuxisheldagainstit'; Early = $true; Change = { param($tree) Remove-Item -LiteralPath "$tree\build\release\feature-contract-windows.txt" } }
    'only damaged manifest' = @{ Says = 'package-manifest-v9.9.9.jsoncannotberead'; Early = $true; Change = { param($tree) Write-LabText "$tree\build\release\package-manifest-v9.9.9.json" '{"format":1,' } }
    'only defect: Windows is built' = @{ From = $frozenBranch; To = $frozenBranch.Replace('$LinuxOnly', '$false'); Defect = $true }
    'only defect: the tests are not left out' = @{ From = $linuxSteps; To = "`$linuxArgs += '--out-dir'"; Defect = $true }
}
$windowsContractText = "port 9.9.9`nbuilds 9`n" + (@($script:NineBuilds | ForEach-Object { "build $_`n  image.identity 1`n" }) -join '')

function Write-PriorManifest([string]$Tree) {
    $zip = Get-Item -LiteralPath "$Tree\dist\$windows.zip"
    $files = foreach ($name in '13_sentinels_aegis_rim.exe', 'trg-updater.exe') { @{ path = $name; size = 7; mode = '-'; sha256 = '1' * 64; origin = "kept origin of $name" } }
    $package = @{ name = "$windows.zip"; size = $zip.Length; sha256 = (Get-FileHash -LiteralPath $zip.FullName -Algorithm SHA256).Hash.ToLowerInvariant(); tools = @{ clang = '1.0' }; files = @($files) }
    Write-LabText "$Tree\build\release\package-manifest-v9.9.9.json" (ConvertTo-Json @{ format = 1; version = '9.9.9'; recorded = '2027-01-01 10:00:00 -03:00'; commit = 'aaa'; packages = @($package) } -Depth 6)
}

# Every file below a folder with its contents.
function Get-Snapshot([string]$Folder) {
    (@(Get-ChildItem -LiteralPath $Folder -Recurse -File | Sort-Object FullName | ForEach-Object {
        "$($_.FullName.Substring($Folder.Length)) $((Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash)" }) -join "`n")
}
function Write-Package([string]$Dist, [string]$Name, [string]$Text) {
    Write-LabText "$Dist\$Name" $Text
    Write-LabText "$Dist\$Name.sha256" "$((Get-FileHash -LiteralPath "$Dist\$Name" -Algorithm SHA256).Hash.ToLowerInvariant())  $Name`n"
}
function Write-Old([string]$Dist) {
    Write-LabText "$Dist\$first" 'the first release'
    Write-Package $Dist "$windows.zip" 'old zip'
    Write-Package $Dist "$linux.AppImage" 'old image'
    Write-LabText "$Dist\$windows\old.txt" 'old'
    Write-LabText "$Dist\release-notes-v9.9.9.md" 'old notes'
}
function New-Checkout([string]$Tree) {
    foreach ($file in @('_common.ps1', 'package-release.ps1', 'package-manifest.ps1', 'release-run.ps1') + @($script:RunnerFiles | Where-Object { $_ -ne 'test.ps1' })) {
        [void][IO.Directory]::CreateDirectory("$Tree\tools")
        Copy-Item -LiteralPath (Join-Path $root "tools\$file") "$Tree\tools" -Force
    }
    Write-LabText "$Tree\tools\package.ps1" $package
    Write-LabText "$Tree\tools\test.ps1" '[IO.File]::AppendAllText("$env:FAKE_TREE\build\calls.txt", "SUITE`n"); exit 0'
    Write-LabText "$Tree\CMakeLists.txt" "project(thirteen_sentinels_aegis_rim_pc VERSION 9.9.9 LANGUAGES C CXX)`n"
    Write-LabText "$Tree\src\a.c" 'int a;'
    Write-LabText "$Tree\packaging\release-notes.md" ([IO.File]::ReadAllText((Join-Path $root 'packaging\release-notes.md')))
    foreach ($key in $script:NineBuilds) { Write-LabText "$Tree\cache\test-images\$key\boot.bin" $key }
    $runtime = "$Tree\cache\appimage-runtime\runtime-x86_64"
    Write-LabText $runtime 'reviewed runtime'
    $pin = (Get-FileHash -LiteralPath $runtime -Algorithm SHA256).Hash.ToLowerInvariant()
    Write-LabText "$Tree\patches\appimage-runtime\baseline.env" "RUNTIME_REPO=repo`nRUNTIME_TAG=1`nRUNTIME_COMMIT=abc`nALPINE_VERSION=3`nALPINE_SHA256=def`nRUNTIME_SHA256=$pin`n"
    $run = "$Tree\build\logs\validation\run_003"
    Write-LabText "$run\summary.json" '{"result":"PASS","info":{"Scope":"Release020Final","Started":"2027-01-01"},"tests":[{"kind":"build","state":"PASS"},{"kind":"test","state":"PASS"},{"kind":"test","state":"FAIL"}]}'
    Write-LabText "$run\sources.txt" "1 1 $('a' * 64) src/a.c`n"
    Write-Old "$Tree\dist"
}

function Test-Good($Run) {
    $dist = "$($Run.Tree)\dist"
    Check ($Run.Code -eq 0 -and $Run.Text -match 'RELEASE PREPARED \(nothing was published\)' -and $Run.Text -match '100%') "both packages are made by one command (exit $($Run.Code)): $($Run.Text)"
    Check ([IO.File]::ReadAllText("$dist\$windows.zip") -eq 'new zip' -and [IO.File]::ReadAllText("$dist\$linux.AppImage") -eq 'new image') 'dist has the packages of this run'
    foreach ($name in "$windows.zip", "$linux.AppImage") {
        $sum = (Get-FileHash -LiteralPath "$dist\$name" -Algorithm SHA256).Hash.ToLowerInvariant()
        Check ([IO.File]::ReadAllText("$dist\$name.sha256") -eq "$sum  $name`n" -and $Run.Text.Contains($sum) -and [IO.File]::ReadAllText("$dist\release-notes-v9.9.9.md").Contains($sum)) "the SHA-256 of $name is in its file, in the summary and in the notes"
    }
    $manifestHashes = @("$windows.zip", "$linux.AppImage" | ForEach-Object { (Get-FileHash -LiteralPath "$dist\$_" -Algorithm SHA256).Hash.ToLowerInvariant() })
    Check ([IO.File]::ReadAllText("$dist\$first") -eq 'the first release') 'the package of another version stays'
    Check (-not (Test-Path -LiteralPath "$dist\$windows\old.txt") -and (Test-Path -LiteralPath "$dist\$windows\13_sentinels_aegis_rim.exe") -and (Test-Path -LiteralPath "$dist\$windows-symbols")) 'the folder and the symbols are those of this run'
    Check (-not @('staging', 'previous', 'previous.done' | Where-Object { Test-Path -LiteralPath "$($Run.Tree)\build\release\$_" }).Count) 'nothing is left beside it'
    $made = @($Run.Calls -like 'package.ps1*')
    Check ($made.Count -eq 2 -and $made[0] -match '^package\.ps1<OutputFolder=[^>]+\\build\\release\\staging><SkipTests=True><jobs=[1-4]>$') "Windows is compiled, with at most four compilers: $($made[0])"
    Check ($made[1] -match "^package\.ps1<VerifyOnly=[^>]+\\$windows>") 'and its folder is checked again'
    Check (-not (Test-SuiteRan $Run)) "no test runs on either platform: $($Run.Calls -join ' ')"
    Check (@($Run.Calls -match '^ninja<-C>.+<-j><[1-4]><tsr-platform-parity-tests>$').Count -eq 1 -and @($Run.Calls -match '^tsr-platform-parity-tests<--contract-only>').Count -eq 1) 'only the program of the contract is built besides, and it writes only the contract'
    Check (@($Run.Calls -match '<TSR_RUN_OWNER=\w{32}><TSR_RUN_CPUS=\d+><TSR_RUN_MEGABYTES=11776><TSR_COMPILE_JOBS=[1-4]></bin/bash></win/.+/tools/package-release-linux\.sh><--skip-tests><--out-dir></win/.+/build/release/staging>$').Count -eq 1) 'Linux gets the option, the folder and the limits'
    $said = Get-Squeezed ([IO.File]::ReadAllText($Run.Log))
    Check ($said.Contains('Automatedtests:NOTRUNinthisrelease,byrequest(-SkipTests)') -and $Run.Text -match '(?m)^Automated tests: NOT RUN \(-SkipTests\)' -and $Run.Text -notmatch '(?i)tests: (OK|PASS)') 'the tests are told as not run'
    Check ($said.Contains('Lastvalidation:run_003,Release020Final,PASS,1of2testspassed,started2027-01-01;') -and $said.Contains('src/a.c')) 'the last validation is named as what it is, with what changed since'
    $manifest = Read-PackageManifest "$($Run.Tree)\build\release\package-manifest-v9.9.9.json"
    Check ($manifest.made -ceq 'with the packages' -and $manifest.commit -ceq 'bbb' -and @($manifest.packages).Count -eq 2 -and $manifest.packages[0].sha256 -ceq $manifestHashes[0] -and $manifest.packages[1].sha256 -ceq $manifestHashes[1]) 'the manifest has the commit and both packages'
    Check (-not @(Get-ChildItem -LiteralPath $dist -Recurse -File | Where-Object { $_.Name -match 'manifest|maintainer|record' }).Count) 'and is not among the files to publish'
    Check ($Run.Text -cnotmatch 'PENDING' -and $Run.Text -notmatch '(?m)\.exe.*SHA-256') 'the summary names the two packages and no program inside them'
    Check ($Run.ValidationBefore -eq $Run.ValidationAfter) 'the results of earlier runs are untouched'
    Check (($Run.Text -replace '(?m)^Log: .*$', '') -notmatch '[^\x00-\x7F]') 'the terminal gets ASCII, but for the path of the log'
}

function Get-Squeezed([string]$Text) { $Text -replace '\s+', '' } # Windows PowerShell breaks lines at the width of the console
function Test-SuiteRan($Run) { @($Run.Calls -ceq 'SUITE').Count -or @($Run.Calls -like '*package-release-linux.sh>*' | Where-Object { $_ -notlike '*<--skip-tests>*' }).Count }
function Test-LogLine($Run) { $Run.Log -and [IO.Path]::IsPathRooted($Run.Log) -and [IO.File]::Exists($Run.Log) -and $Run.Log -like "$($Run.Tree)\build\logs\release\run_*\release.log" }

function Get-Packages([string]$Tree) { (Get-Snapshot "$Tree\dist") -replace '(?m)^\\release-notes-v9\.9\.9\.md .*\n?', '' }
function Test-Confirmed([string]$Name, $Run) {
    Check ($Run.Code -eq 0 -and $Run.Text -match '(?m)^PACKAGES CONFIRMED' -and $Run.Text -match '(?m)^Build, tests and packaging: NOT RUN') "$($Name): the packages are confirmed, and what did not run is said (exit $($Run.Code)): $($Run.Text)"
    Check (Test-LogLine $Run) "$($Name): the last line is the log"
    Check ((Get-Packages $Run.Tree) -ceq $Run.PackagesBefore) "$($Name): both packages stay as they were"
    Test-NothingMade $Name $Run
}
function Test-NothingMade([string]$Name, $Run) {
    Check (-not @($Run.Calls | Where-Object { $_ -match '^(ninja|SUITE|BUILD|tsr-)|<(SkipBuild|SkipTests|OutputFolder)=|<--(skip-tests|skip-build|clean)>' }).Count) "$($Name): nothing is built, tested or packaged: $($Run.Calls -join ' ')"
}
# -NotesOnly on packages from before there was a manifest: the one case that compares with the existing builds.
function Test-FirstNotes($Run) {
    Test-Confirmed 'first notes' $Run
    $notes = [IO.File]::ReadAllText("$($Run.Tree)\dist\release-notes-v9.9.9.md")
    $hashes = [ordered]@{}
    foreach ($name in "$windows.zip", "$linux.AppImage") { $hashes[$name] = (Get-FileHash -LiteralPath "$($Run.Tree)\dist\$name" -Algorithm SHA256).Hash.ToLowerInvariant() }
    Check (-not @(Get-NotesProblems $notes $hashes).Count) "the notes are of the two packages: $(Get-NotesProblems $notes $hashes)"
    Check (@($Run.Calls -match "^package\.ps1<Compare=[^>]+\\dist\\$windows\.zip><RecordFile=").Count -eq 1 -and @($Run.Calls -match "package-release-linux\.sh><--compare></win/.+/dist/$linux\.AppImage>$").Count -eq 1) "both are compared with the existing builds: $($Run.Calls -join ' ')"
    $manifest = Read-PackageManifest "$($Run.Tree)\build\release\package-manifest-v9.9.9.json"
    Check ($manifest.made -match '^recorded after the packaging' -and $manifest.packages[0].files[0].origin -ceq 'made up' -and $manifest.runtime.manifest_sha256 -match '^\w{64}$') 'the manifest says it was made afterwards, with the origins and the manifest of the runtime'
    Check ([IO.File]::ReadAllText("$($Run.Tree)\build\release\maintainer-report-v9.9.9.txt") -match 'last validation, an earlier run: run_003') 'the report names the earlier validation as such'
}

function Get-WindowsFiles([string]$Tree) { (@((Get-Snapshot "$Tree\dist") -split "`n" | Where-Object { $_.StartsWith("\$windows") }) -join "`n") }
function Get-ImageFiles([string]$Tree) { (@((Get-Snapshot "$Tree\dist") -split "`n" | Where-Object { $_.StartsWith("\$linux") }) -join "`n") }
function Test-WindowsUntouched([string]$Name, $Run) {
    Check (-not @($Run.Calls -match '^(ninja|SUITE|BUILD|tsr-)|^package\.ps1<(?!RecordFile=[^>]+><VerifyOnly=[^>]+\\dist\\[^>]+\.zip>)').Count) "$($Name): nothing of Windows is built, tested or packaged: $($Run.Calls -join ' ')"
}
function Test-LinuxOnly($Run) {
    $dist = "$($Run.Tree)\dist"
    Check ($Run.Code -eq 0 -and $Run.Text -match '(?m)^LINUX PACKAGE PREPARED \(nothing was published\)' -and $Run.Text -match '100%') "-LinuxOnly makes the AppImage (exit $($Run.Code)): $($Run.Text)"
    Check (Test-LogLine $Run) 'the last line of -LinuxOnly is the log'
    Test-WindowsUntouched 'only good' $Run
    Check ((Get-WindowsFiles $Run.Tree) -ceq $Run.WindowsBefore) 'the Windows ZIP, its .sha256 and the Windows folder are the same bytes'
    Check ([IO.File]::ReadAllText("$($Run.Tree)\build\release\feature-contract-windows.txt") -ceq $windowsContractText) 'and so is the Windows contract'
    $sum = (Get-FileHash -LiteralPath "$dist\$linux.AppImage" -Algorithm SHA256).Hash.ToLowerInvariant()
    $zipSum = (Get-FileHash -LiteralPath "$dist\$windows.zip" -Algorithm SHA256).Hash.ToLowerInvariant()
    Check ([IO.File]::ReadAllText("$dist\$linux.AppImage") -ceq 'new image' -and [IO.File]::ReadAllText("$dist\$linux.AppImage.sha256") -ceq "$sum  $linux.AppImage`n" -and (Test-Path -LiteralPath "$dist\$linux-symbols")) 'dist has the AppImage of this run, its .sha256 and symbols'
    $notes = [IO.File]::ReadAllText("$dist\release-notes-v9.9.9.md")
    Check (-not @(Get-NotesProblems $notes ([ordered]@{ "$windows.zip" = $zipSum; "$linux.AppImage" = $sum })).Count) 'the notes have the new AppImage and the Windows ZIP as it was'
    Check (@($Run.Calls -match '<TSR_COMPILE_JOBS=[1-4]></bin/bash></win/.+/tools/package-release-linux\.sh><--skip-tests><--out-dir></win/.+/build/release/staging>$').Count -eq 1 -and -not (Test-SuiteRan $Run)) "Linux compiles without tests into the staging folder: $($Run.Calls -join ' ')"
    $old = @([regex]::Matches($Run.Text, '(?m)^  Replaced AppImage SHA-256:\s+([0-9a-f]{64})') | ForEach-Object { $_.Groups[1].Value })
    Check ($old.Count -eq 1 -and [IO.File]::ReadAllText("$($Run.Tree)\build\release\replaced\$($old[0])\$linux.AppImage") -ceq 'old image') 'the replaced AppImage is kept by its SHA-256, and told'
    Check ($Run.Text -match "(?m)^  Windows ZIP SHA-256:\s+$zipSum \(unchanged") 'the summary says the Windows ZIP is unchanged'
    $manifest = Read-PackageManifest "$($Run.Tree)\build\release\package-manifest-v9.9.9.json"
    Check ($manifest.made -match '^the AppImage with this run' -and $manifest.packages[1].sha256 -ceq $sum -and $manifest.packages[0].sha256 -ceq $zipSum) 'the manifest has the new AppImage and the ZIP'
    Check (@($manifest.packages[0].files | Where-Object { $_.origin -cne $script:UnrecordedOrigin }).Count -eq 0 -and $manifest.packages[0].made -match '^read from the finished file') 'without an earlier record the origins of the ZIP are said to be unknown'
    Check (-not @('staging', 'previous', 'previous.done' | Where-Object { Test-Path -LiteralPath "$($Run.Tree)\build\release\$_" }).Count) 'nothing is left beside it'
}
function Test-LinuxOnlyRecorded($Run) {
    Check ($Run.Code -eq 0) "-LinuxOnly with an earlier manifest (exit $($Run.Code)): $($Run.Text)"
    $package = (Read-PackageManifest "$($Run.Tree)\build\release\package-manifest-v9.9.9.json").packages[0]
    Check (@($package.files | Where-Object { $_.origin -ceq "kept origin of $($_.path)" }).Count -eq 2 -and $package.tools.clang -ceq '1.0' -and $package.made -ceq 'recorded 2027-01-01 10:00:00 -03:00, commit aaa') 'the origins, tools and time of the Windows ZIP are kept from the manifest that recorded it'
}
function Test-LinuxOnlyRefused([string]$Name, $Run, $Case) {
    Check ($Run.Code -eq 1 -and $Run.Text -match '(?m)^LINUX PACKAGE NOT PREPARED' -and $Run.Text -notmatch 'PACKAGE PREPARED') "$($Name): no package (exit $($Run.Code))"
    Check ((Get-Squeezed $Run.Text).Contains($Case['Says'])) "$($Name): says why: $($Run.Text)"
    Check (Test-LogLine $Run) "$($Name): the last line is the log"
    Test-WindowsUntouched $Name $Run
    if ($Case['Touched']) { Check ((Get-ImageFiles $Run.Tree) -ceq $Run.ImageBefore) "$($Name): the earlier AppImage stays" }
    else { Check ((Get-Snapshot "$($Run.Tree)\dist") -ceq $Run.DistBefore) "$($Name): dist stays as it was" }
    if ($Case['Early']) { Check (-not @($Run.Calls -like '*</usr/bin/env>*').Count) "$($Name): ends before anything is built" }
}

function Test-Exchange([string]$Folder) {
    $state = { Get-Snapshot "$Folder\to" }
    $make = {
        if (Test-Path -LiteralPath $Folder) { Remove-Item -LiteralPath $Folder -Recurse -Force }
        foreach ($one in 'from\a new', 'from\b\new new', 'from\c new', 'to\a old', 'to\b\old old', 'to\other other') { $path, $text = $one.Split(' '); Write-LabText "$Folder\$path" $text }
    }
    $names = 'a', 'b', 'c'
    & $make
    $before = & $state
    try { Move-ReleaseFiles "$Folder\from" "$Folder\to" $names "$Folder\kept" { throw 'not the same' }; $threw = '' } catch { $threw = $_.Exception.Message }
    Check ($threw -eq 'not the same' -and (& $state) -eq $before) 'files that fail the last check leave everything as it was'
    & $make
    Remove-Item -LiteralPath "$Folder\from\c"
    try { Move-ReleaseFiles "$Folder\from" "$Folder\to" $names "$Folder\kept" { }; $threw = '' } catch { $threw = 'yes' }
    Check ($threw -eq 'yes' -and (& $state) -eq $before) 'and so does a file that is missing'
    & $make
    Move-ReleaseFiles "$Folder\from" "$Folder\to" $names "$Folder\kept" { Check ([IO.File]::ReadAllText("$Folder\kept\a") -eq 'old') 'the earlier files are kept until the last check' }
    Check ([IO.File]::ReadAllText("$Folder\to\a") -eq 'new' -and (Test-Path "$Folder\to\b\new") -and -not (Test-Path "$Folder\to\b\old") -and (Test-Path "$Folder\to\c") -and [IO.File]::ReadAllText("$Folder\to\other") -eq 'other' -and -not (Test-Path "$Folder\kept*")) 'the new files take their places together'
    & $make
    Write-LabText "$Folder\kept\new.txt" "c`r`n"
    Move-Item "$Folder\to\a" "$Folder\kept\a"
    Move-Item "$Folder\from\a" "$Folder\to\a"
    Move-Item "$Folder\from\c" "$Folder\to\c"
    Check ((& $state) -ne $before) 'an exchange that was cut short is half done'
    Restore-ReleaseFiles "$Folder\to" "$Folder\kept"
    Check ((& $state) -eq $before -and -not (Test-Path "$Folder\kept")) 'and is undone afterwards'
}

function Test-FinishedProgress([string]$Folder) {
    $stages, $title, $failed = $script:ReleaseStages, $script:ReleaseTitle, $script:ReleaseFailed
    try { Set-FinishedStages $true; Test-Progress $Folder } finally { $script:ReleaseStages, $script:ReleaseTitle, $script:ReleaseFailed = $stages, $title, $failed }
}
function Test-LinuxOnlyProgress([string]$Folder) {
    $stages, $title, $failed = $script:ReleaseStages, $script:ReleaseTitle, $script:ReleaseFailed
    try {
        Set-LinuxOnlyStages
        Check (($script:ReleaseStages.Name -join ' ') -eq 'windows-zip linux-build linux-package release-checks') '-LinuxOnly has the stages of Linux after reading the ZIP'
        Test-Progress $Folder
    } finally { $script:ReleaseStages, $script:ReleaseTitle, $script:ReleaseFailed = $stages, $title, $failed }
}
function Test-Progress([string]$Folder) {
    $progress = New-ReleaseProgress (New-TestHistory (Join-Path $Folder 'none.json'))
    $steps = foreach ($script in 'package-release.ps1', 'package.ps1', 'package-linux.sh') {
        foreach ($match in [regex]::Matches([IO.File]::ReadAllText((Join-Path $root "tools\$script")), '(?m)^\s*(?:Write-Step|step)\s[^''"\n]*([''"])(.+?)\1')) { '==> ' + $match.Groups[2].Value.Replace('$version', '9.9.9') }
    }
    $now = 0.0
    $last = 0
    $wrong = New-Object Collections.Generic.List[string]
    foreach ($stage in $script:ReleaseStages) {
        $line = @($steps | Where-Object { $_ -match $stage.Starts } | Select-Object -First 1)
        Check ($line.Count -eq 1) "the scripts say the line that starts $($stage.Name)"
        foreach ($text in @($line) + '[1/2] Re-running CMake...', '[10/40] Building CXX object a.obj', '[30/40] Building CXX object b.obj', '==> Windows x64 ZIP again') {
            $now += 20
            Update-ReleaseProgress $progress $text $now
            $lines = Get-ReleaseLines $progress $now 80
            $percent = [int]($lines[0] -replace '^.*\] |%$', '')
            if ($percent -lt $last -or $percent -gt 99 -or $lines.Count -ne 3 -or "$lines" -match '[^\x20-\x7E]' -or $lines[2] -notmatch '^Elapsed [\d:]+ \| ETA [\d:]+$') { $wrong.Add("$text -> $($lines -join ' / ')") }
            if ($text -like '*Re-running*' -and $progress.Units[$progress.Current].Share) { $wrong.Add('CMake counts as compiling') }
            $last = $percent
        }
        if ($script:ReleaseStages[$progress.Current].Name -ne $stage.Name) { $wrong.Add("$($stage.Name) never starts") }
    }
    Check (-not $wrong.Count) "one bar that never goes back, with stage, time and ETA: $($wrong -join '; ')"
}

# The real tools\package.ps1 and tools\build.ps1, each up to the point that matters here.
function New-BuildTree([string]$Tree) {
    [void][IO.Directory]::CreateDirectory("$Tree\build")
    foreach ($file in 'tools\package.ps1', 'tools\_common.ps1', 'gpu\angle-runtime.txt', 'launcher\updater\update_paths.cpp') {
        [void][IO.Directory]::CreateDirectory((Split-Path "$Tree\$file"))
        Copy-Item -LiteralPath (Join-Path $root $file) "$Tree\$file"
    }
    Write-LabText "$Tree\CMakeLists.txt" "project(thirteen_sentinels_aegis_rim_pc VERSION 9.9.9 LANGUAGES C CXX)`n"
    Write-LabText "$Tree\tools\build.ps1" '[IO.File]::AppendAllText("$env:FAKE_TREE\build\calls.txt", "BUILD`n"); $global:LASTEXITCODE = 0'
}
function New-CompileTree([string]$Tree) {
    New-BuildTree $Tree
    foreach ($file in 'build.ps1', '_run_log.ps1', '_test_runner.ps1') { Copy-Item -LiteralPath (Join-Path $root "tools\$file") "$Tree\tools" -Force }
    [IO.File]::AppendAllText("$Tree\tools\_common.ps1", "`nfunction Sync-GpuDependencies { }`nfunction Sync-AngleRuntime { 'none' }`nfunction Install-GameRuntime { }`nfunction Show-ProgramSize { }`n")
    Write-LabText "$Tree\build\cmake\clang64\build.ninja" ''
    Write-LabText "$Tree\build\cmake\clang64\CMakeCache.txt" "CMAKE_BUILD_TYPE:STRING=RelWithDebInfo`n"
    Write-LabText "$Tree\build\cmake\clang64\bin\13_sentinels_aegis_rim.exe" ''
}

function Get-TestBash {
    $git = @(Get-Command git.exe -All -CommandType Application -ErrorAction SilentlyContinue | ForEach-Object { Split-Path (Split-Path $_.Source) })
    foreach ($folder in @(Get-Msys2Root) + $git + @($git | ForEach-Object { Split-Path $_ })) {
        if ($folder -and (Test-Path -LiteralPath (Join-Path $folder 'usr\bin\bash.exe'))) { return Join-Path $folder 'usr\bin\bash.exe' }
    }
}

$work = Join-Path ([IO.Path]::GetTempPath()) ('tsr-skip-tests-' + [guid]::NewGuid().ToString('N'))
$shell = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
$running = [ordered]@{}
$locks = New-Object Collections.Generic.List[IDisposable]
$deadline = (Get-Date).AddSeconds($TimeoutSeconds)

function Start-Case([string]$Name, [string]$File, [string]$Arguments, [hashtable]$Values) {
    while (@($running.Values | Where-Object { -not $_.Process.HasExited }).Count -ge 2 -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 100 }
    $before = @{}
    foreach ($key in $Values.Keys) { $before[$key] = [Environment]::GetEnvironmentVariable($key); [Environment]::SetEnvironmentVariable($key, $Values[$key]) }
    try { $process = Start-HiddenProcess $File $Arguments } finally { foreach ($key in $Values.Keys) { [Environment]::SetEnvironmentVariable($key, $before[$key]) } }
    $running[$Name] = [pscustomobject]@{ Process = $process; Out = $process.StandardOutput.ReadToEndAsync(); Err = $process.StandardError.ReadToEndAsync(); Tree = $Values['FAKE_TREE']; Code = -999; Text = ''; Calls = @(); Log = ''
                                         DistBefore = ''; PackagesBefore = ''; ManifestBefore = ''; ValidationBefore = ''; ValidationAfter = ''; WindowsBefore = ''; ImageBefore = '' }
}
function Start-Release([string]$Name, [string]$Tree, [string]$Case, [string]$Options) {
    $values = $common.Clone()
    $values.FAKE_TREE, $values.FAKE_CASE = $Tree, $Case
    $packages, $file = (Get-Packages $Tree), "$Tree\build\release\package-manifest-v9.9.9.json"
    $manifest = if ([IO.File]::Exists($file)) { [IO.File]::ReadAllText($file) } else { '' }
    Start-Case $Name $shell "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$Tree\tools\package-release.ps1`" $Options" $values
    $running[$Name].PackagesBefore, $running[$Name].ManifestBefore = $packages, $manifest
}
function Wait-Case($Run) {
    if (-not $Run.Process.WaitForExit([Math]::Max(0, [int]($deadline - (Get-Date)).TotalMilliseconds))) { Stop-ProcessTree $Run.Process } else { $Run.Code = $Run.Process.ExitCode }
    $Run.Text = "$($Run.Out.Result)$($Run.Err.Result)"
    if ($Run.Tree -and [IO.File]::Exists("$($Run.Tree)\build\calls.txt")) { $Run.Calls = [IO.File]::ReadAllLines("$($Run.Tree)\build\calls.txt") }
    $ends = @($Run.Out.Result -split "`r?`n" | Where-Object { $_ })
    if ($ends.Count -and $ends[-1] -cmatch '^Log: (.+)$') { $Run.Log = $Matches[1] }
}

try {
    [void][IO.Directory]::CreateDirectory($work)
    Test-Exchange (Join-Path $work 'exchange')
    Test-Progress $work
    Test-FinishedProgress $work
    Test-LinuxOnlyProgress $work

    # Windows PowerShell alone makes a program out of C#.
    $bin = Join-Path $work 'bin'
    Write-LabText "$work\new.cs" $standIn
    Write-LabText "$work\old.cs" $standIn.Replace('AssemblyInformationalVersion("9.9.9")', 'AssemblyInformationalVersion("9.9.8")')
    Write-LabText "$work\make.ps1" 'foreach ($name in "new", "old") { Add-Type -TypeDefinition ([IO.File]::ReadAllText("$PSScriptRoot\$name.cs")) -ReferencedAssemblies System.Core -OutputAssembly "$PSScriptRoot\$name.exe" -OutputType ConsoleApplication }'
    $null = Invoke-Streamed $shell "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$work\make.ps1`"" 60 { param($line) [Console]::WriteLine($line) }
    [void][IO.Directory]::CreateDirectory($bin)
    foreach ($name in 'wsl', 'git') { Copy-Item -LiteralPath "$work\new.exe" "$bin\$name.exe" }
    foreach ($tool in $script:BuildTools) { Write-LabText "$work\msys\clang64\bin\$tool" '' }
    Copy-Item -LiteralPath "$work\new.exe" "$work\msys\clang64\bin\ninja.exe" -Force
    Write-LabText "$work\msys\usr\bin\pacman.exe" ''

    $common = @{ PATH = $bin; MSYS2_ROOT = "$work\msys"; FAKE_PROGRAM = "$work\new.exe"; FAKE_OLD_PROGRAM = "$work\old.exe"; TSR_PROGRESS = '0'; TSR_COMPILE_JOBS = ''; TSR_RELEASE_RUN = ''
        TSR_TEST_IMAGES = ''; TSR_TEST_GAMES = ''; TSR_TEST_PACKAGES = ''; TSR_TEST_MOD_PACKAGE = ''; TSR_TEST_LOCALIZATION = '' }
    $tree = Join-Path $work 'finished first'
    New-Checkout $tree
    Start-Release 'first notes' $tree 'none' '-NotesOnly'
    Wait-Case $running['first notes']
    Test-FirstNotes $running['first notes']
    Remove-Item -LiteralPath "$tree\build\calls.txt"
    foreach ($name in $finished.Keys) {
        $case = $finished[$name]
        $own = Join-Path $work ('finished ' + ($name -replace '[^A-Za-z-]', '-'))
        Copy-Item -LiteralPath $tree $own -Recurse
        if ($case['Change']) { & $case['Change'] $own }
        if ($case['From']) {
            $text = [IO.File]::ReadAllText("$own\tools\package-release.ps1").Replace("`r`n", "`n")
            Check (($text.Split([string[]]@($case['From']), 'None')).Count -eq 2) "$($name): the line is there once"
            Write-LabText "$own\tools\package-release.ps1" $text.Replace($case['From'], $case['To'])
        }
        $before = Get-Snapshot "$own\dist"
        Start-Release "finished $name" $own $(if ($case['Case']) { $case['Case'] } else { $name }) $case.Options
        $running["finished $name"].DistBefore = $before
    }
    foreach ($name in $cases.Keys) {
        $case = $cases[$name]
        $tree = Join-Path $work ('tree ' + ($name -replace '[^a-z-]', '-'))
        if ($name -eq 'good') { $tree += " se$([char]0xE7)$([char]0xE3)o" }
        New-Checkout $tree
        if ($case.ContainsKey('From')) {
            $text = [IO.File]::ReadAllText("$tree\tools\package-release.ps1").Replace("`r`n", "`n")
            Check (($text.Split([string[]]@($case['From']), 'None')).Count -eq 2) "$($name): the line is there once"
            Write-LabText "$tree\tools\package-release.ps1" $text.Replace($case['From'], $case['To'])
        }
        if ($name -eq 'default') { Write-LabText "$tree\build\cmake\clang64\bin\x" ''; Copy-Item -LiteralPath "$work\new.exe" "$tree\build\cmake\clang64\bin\tsr-platform-parity-tests.exe" }
        if ($case.ContainsKey('Lock')) { $held = "$tree\dist\$linux.AppImage" }
        $distBefore = Get-Snapshot "$tree\dist"
        $validationBefore = Get-Snapshot "$tree\build\logs\validation\run_003"
        if ($case.ContainsKey('Lock')) { $locks.Add([IO.File]::Open($held, 'Open', 'Read', 'None')) }
        $values = $common.Clone()
        $values.FAKE_TREE = $tree
        $values.FAKE_CASE = if ($case.ContainsKey('Case')) { $case['Case'] } else { $name }
        $options = if ($case.ContainsKey('Options')) { $case.Options } else { '-SkipTests' }
        Start-Case $name $shell "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$tree\tools\package-release.ps1`" $options" $values
        $running[$name].DistBefore = $distBefore
        $running[$name].ValidationBefore = $validationBefore
    }
    foreach ($name in $linuxOnly.Keys) {
        $case = $linuxOnly[$name]
        $tree = Join-Path $work ($name -replace '[^A-Za-z-]', '-')
        New-Checkout $tree
        Write-LabText "$tree\build\release\feature-contract-windows.txt" $windowsContractText
        if ($case['Change']) { & $case['Change'] $tree }
        if ($case['From']) {
            $text = [IO.File]::ReadAllText("$tree\tools\package-release.ps1").Replace("`r`n", "`n")
            Check (($text.Split([string[]]@($case['From']), 'None')).Count -eq 2) "$($name): the line is there once"
            Write-LabText "$tree\tools\package-release.ps1" $text.Replace($case['From'], $case['To'])
        }
        $before = (Get-Snapshot "$tree\dist"), (Get-WindowsFiles $tree), (Get-ImageFiles $tree)
        Start-Release $name $tree ($name -replace '^only ', '') '-LinuxOnly -SkipTests'
        $running[$name].DistBefore, $running[$name].WindowsBefore, $running[$name].ImageBefore = $before
    }
    foreach ($one in @('without SkipTests', '-LinuxOnly'), @('with NotesOnly', '-LinuxOnly -NotesOnly'), @('default fails', '')) {
        $tree = Join-Path $work $one[0]
        New-Checkout $tree
        if (-not $one[1]) { Write-LabText "$tree\build\cmake\clang64\bin\x" ''; Copy-Item -LiteralPath "$work\new.exe" "$tree\build\cmake\clang64\bin\tsr-platform-parity-tests.exe" }
        $before = Get-Snapshot "$tree\dist"
        Start-Release $one[0] $tree $(if ($one[1]) { 'none' } else { 'linux-fails' }) $one[1]
        $running[$one[0]].DistBefore = $before
    }
    foreach ($one in @('package current', '-SkipTests', 'none'), @('package stale', '-SkipTests', 'stale'), @('package ninja-fails', '-SkipTests', 'ninja-fails'), @('package plain', '', 'stale')) {
        $tree = Join-Path $work $one[0]
        New-BuildTree $tree
        $values = $common.Clone()
        $values.FAKE_TREE, $values.FAKE_CASE = $tree, $one[2]
        Start-Case $one[0] $shell "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$tree\tools\package.ps1`" $($one[1]) -OutputFolder `"$tree\out`"" $values
    }
    foreach ($jobs in '3', '') {
        $tree = Join-Path $work "compile$jobs"
        New-CompileTree $tree
        $values = $common.Clone()
        $values.FAKE_TREE, $values.FAKE_CASE, $values.TSR_COMPILE_JOBS = $tree, 'none', $jobs
        Start-Case "compile$jobs" $shell "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$tree\tools\build.ps1`"" $values
    }
    $bash = Get-TestBash
    if ($bash) {
        Write-LabText "$work\part.sh" 'export TMPDIR="$(cygpath -u -- "$1")"; exec timeout -k 5 200 bash "$(cygpath -u -- "$2")" skiptests'
        Start-Case 'linux' $bash "`"$work\part.sh`" `"$work`" `"$(Join-Path $PSScriptRoot 'ubuntubuild_tests.sh')`"" @{ PATH = "$(Split-Path $bash);$env:PATH" }
    } else { [Console]::WriteLine('skipped: tools/package-release-linux.sh --skip-tests: no MSYS2 or Git for Windows bash') }

    foreach ($name in @($running.Keys | Where-Object { $_ -ne 'first notes' })) { Wait-Case $running[$name] }
    foreach ($lock in $locks) { $lock.Dispose() }

    $good = $running['good']
    $good.ValidationAfter = Get-Snapshot "$($good.Tree)\build\logs\validation\run_003"
    Check (Test-LogLine $good) "the last line is the log: $($good.Log)"
    Test-Good $good
    foreach ($name in $cases.Keys) {
        $run = $running[$name]
        if (-not $cases[$name].ContainsKey('Says')) { continue }
        Check ($run.Code -eq 1 -and $run.Text -match '(?m)^RELEASE NOT PREPARED' -and $run.Text -notmatch 'RELEASE PREPARED') "$($name): no release (exit $($run.Code))"
        Check ((Get-Squeezed $run.Text).Contains($cases[$name]['Says'])) "$($name): says why: $($run.Text)"
        Check (Test-LogLine $run) "$($name): the last line is the log"
        Check ((Get-Snapshot "$($run.Tree)\dist") -eq $run.DistBefore) "$($name): the earlier packages stay as they were"
        Check (-not (Test-SuiteRan $run)) "$($name): no test runs"
    }
    Check (-not @($running['both'].Calls -match '^(package\.ps1|ninja|wsl<-d>)').Count) '-SkipBuild with -SkipTests starts nothing'

    foreach ($name in $finished.Keys) {
        $run, $case = $running["finished $name"], $finished[$name]
        if (-not $case['Says']) { Test-Confirmed $name $run; continue }
        Check ($run.Code -eq 1 -and $run.Text -match '(?m)^PACKAGES NOT CONFIRMED' -and $run.Text -notmatch 'PACKAGES CONFIRMED') "$($name): not confirmed (exit $($run.Code))"
        Check ((Get-Squeezed $run.Text).Contains($case['Says'])) "$($name): says why: $($run.Text)"
        Check (Test-LogLine $run) "$($name): the last line is the log"
        Check ((Get-Snapshot "$($run.Tree)\dist") -ceq $run.DistBefore) "$($name): dist stays as it was"
        Test-NothingMade $name $run
    }
    $verify, $notes = $running['finished verify'], $running['finished notes']
    Check ((Get-Snapshot "$($verify.Tree)\dist") -ceq $verify.DistBefore) '-VerifyOnly leaves the notes too'
    Check ([IO.File]::ReadAllText("$($notes.Tree)\dist\release-notes-v9.9.9.md").EndsWith("- a new line`n")) '-NotesOnly writes the notes as they are now'
    foreach ($run in $verify, $notes) {
        Check ([IO.File]::ReadAllText("$($run.Tree)\build\release\package-manifest-v9.9.9.json") -ceq $run.ManifestBefore) 'a manifest that is there is read and not replaced'
        Check (@($run.Calls -match '^package\.ps1<RecordFile=[^>]+><VerifyOnly=').Count -eq 1 -and @($run.Calls -match '<--verify>').Count -eq 1 -and -not @($run.Calls -match 'ompare').Count) "and needs no build to compare with: $($run.Calls -join ' ')"
    }

    $plain = $running['default']
    Check ($plain.Code -eq 0 -and $plain.Text -match 'RELEASE PREPARED' -and $plain.Text -match '(?m)^Windows tests: OK' -and [IO.File]::ReadAllText("$($plain.Tree)\dist\$windows.zip") -eq 'new zip') "without the option a release is prepared as before (exit $($plain.Code)): $($plain.Text)"
    Check (@($plain.Calls -ceq 'SUITE').Count -eq 1 -and @($plain.Calls -match '^package\.ps1<OutputFolder=[^>]+\\build\\release\\staging><jobs=>$').Count -eq 1 -and @($plain.Calls -match '^tsr-platform-parity-tests<--contract>').Count -eq 1) "with the tests: $($plain.Calls -join ' ')"
    Check (@($plain.Calls -match '<TSR_APPIMAGE_RUNTIME=[^>]+></bin/bash></win/.+/tools/package-release-linux\.sh><--out-dir></win/.+/build/release/staging>$').Count -eq 1) 'and the same call of the Linux half'
    $kept = @(Get-ChildItem -LiteralPath "$($plain.Tree)\build\release\replaced" -Recurse -File -ErrorAction SilentlyContinue | Where-Object { $_.Name -notlike '*.sha256' } | ForEach-Object { [IO.File]::ReadAllText($_.FullName) } | Sort-Object)
    Check (($kept -join ',') -ceq 'old image,old zip') "the replaced packages are kept: $kept"

    $failed = $running['default fails']
    Check ($failed.Code -eq 1 -and $failed.Text -match 'RELEASE NOT PREPARED' -and (Get-Snapshot "$($failed.Tree)\dist") -ceq $failed.DistBefore) "without the options a failed run keeps the earlier packages too: $($failed.Text)"
    foreach ($name in 'without SkipTests', 'with NotesOnly') {
        $run = $running[$name]
        Check ($run.Code -eq 1 -and (Get-Squeezed $run.Text).Contains('giveitwith-SkipTests') -and -not @($run.Calls -match '^(package\.ps1|ninja|wsl<-d>)').Count -and (Get-Snapshot "$($run.Tree)\dist") -ceq $run.DistBefore) "-LinuxOnly $($name): refused, and nothing is started (exit $($run.Code)): $($run.Text)"
    }
    foreach ($name in $linuxOnly.Keys) {
        $run, $case = $running[$name], $linuxOnly[$name]
        if ($case['Says']) { Test-LinuxOnlyRefused $name $run $case }
    }
    Test-LinuxOnly $running['only good']
    Test-LinuxOnlyRecorded $running['only recorded']
    Check (@($running['only defect: Windows is built'].Calls -like 'package.ps1<OutputFolder=*').Count -eq 1) 'counterproof: a Windows build under -LinuxOnly is noticed'
    Check (Test-SuiteRan $running['only defect: the tests are not left out']) 'counterproof: -SkipTests that does not reach Linux is noticed'
    Check ($plain.Text -notmatch '(?m)^Log: |NOT RUN' -and -not (Test-Path -LiteralPath "$($plain.Tree)\build\logs\release")) 'and the same output'

    Check (@($running['defect: the suite runs'].Calls -ceq 'SUITE').Count -eq 1) 'counterproof: a suite that runs is noticed'
    Check (@($running['defect: nothing is compiled'].Calls -like 'package.ps1*<SkipBuild=True>*').Count -ge 1) 'counterproof: a build that is left out is noticed'
    Check (Test-SuiteRan $running['defect: Linux is not told']) 'counterproof: a Linux half that was not told is noticed'
    $straight = $running['defect: straight into dist']
    Check ((Get-Snapshot "$($straight.Tree)\dist") -ne $straight.DistBefore) 'counterproof: packages lost to a failed run are noticed'

    $older = 'NinjastillhadsomethingtobuildX'.TrimEnd('X')
    foreach ($name in 'stale', 'ninja-fails') {
        $run = $running["package $name"]
        Check ($run.Code -eq 1 -and (Get-Squeezed $run.Text).Contains($older) -and $run.Calls[0] -ceq 'BUILD' -and -not (Test-Path -LiteralPath "$($run.Tree)\out")) "package.ps1 -SkipTests, $($name): compiled, and an older program is refused: $($run.Text)"
    }
    $run = $running['package current']
    Check (-not (Get-Squeezed $run.Text).Contains($older) -and $run.Text -match 'Missing ' -and @($run.Calls -match '^ninja<-C>.+<tsr_game>$').Count -eq 1) "a current build goes on: $($run.Text)"
    $run = $running['package plain']
    Check ($run.Text -match 'Missing ' -and -not @($run.Calls -like 'ninja*').Count) 'without -SkipTests nothing more is asked'
    Check (@($running['compile3'].Calls -match '^ninja<-C><[^<>]+><-j><3><tsr_game>$').Count -eq 1) "build.ps1 keeps to the compilers it is given: $($running['compile3'].Text)"
    Check (@($running['compile'].Calls -match '^ninja<-C><[^<>]+><tsr_game>$').Count -eq 1) 'and leaves the number to Ninja otherwise'
    if ($bash) {
        $run = $running['linux']
        Check ($run.Code -eq 0 -and $run.Text -match '(?m)^PASS skiptests: (\d+) checks') "package-release-linux.sh --skip-tests (exit $($run.Code)): $($run.Text)"
        if ($run.Text -match 'skiptests: (\d+) checks passed') { $script:checks += [int]$Matches[1] }
    }
} catch { $script:failures++; [Console]::WriteLine("FAIL: stopped: $($_.Exception.Message) at line $($_.InvocationInfo.ScriptLineNumber)") }
finally {
    foreach ($lock in $locks) { $lock.Dispose() }
    foreach ($run in $running.Values) { Stop-ProcessTree $run.Process }
    Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
}
[Console]::WriteLine("package-release.ps1 -SkipTests, -LinuxOnly, -NotesOnly and -VerifyOnly: $($script:checks) checks, $($script:failures) failed")
if ($script:failures) { exit 1 }
exit 0
