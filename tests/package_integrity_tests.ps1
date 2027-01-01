# What vouches for the two packages of a release: their records and manifest, the release notes, the checks of a finished ZIP
# and AppImage, and the last validation as another process reads it. Only made-up files in a temporary folder; nothing is
# built, packaged, started or sent.
[CmdletBinding()]
param()

$root = Split-Path -Parent $PSScriptRoot
$ErrorActionPreference = 'Stop'
# As in tools\package-release.ps1, which gets it from tools\_common.ps1.
Set-StrictMode -Version Latest
. (Join-Path $root 'tools\package-manifest.ps1')

$script:checks = 0
$script:failures = 0
function Check([bool]$Passed, [string]$Name) {
    $script:checks++
    if (-not $Passed) { $script:failures++; [Console]::WriteLine("FAIL: $Name") }
}
function Test-Says([object[]]$Problems, [string]$Words) { @($Problems | Where-Object { "$_".Contains($Words) }).Count -gt 0 }

$work = Join-Path ([IO.Path]::GetTempPath()) ('tsr-integrity-' + [guid]::NewGuid().ToString('N'))
$zipName, $imageName = '13SentinelsAegisRimPC-v9.9.9-windows-x64.zip', '13SentinelsAegisRimPC-v9.9.9-x86_64.AppImage'
$zipSum, $imageSum, $pin = ('a' * 64), ('b' * 64), ('c' * 64)
$tab = "`t"

function Get-RecordLines([string]$Name, [string]$Sum, [string]$Runtime) {
    "package$tab-${tab}100$tab$Sum$tab$Name"
    if ($Runtime) { "runtime$tab-${tab}940352$tab$Runtime${tab}runtime-x86_64"; "link$tab-$tab-${tab}icon.png$tab.DirIcon" }
    foreach ($file in 'Program', 'licenses/A.txt', 'icon.png') {
        "file${tab}644${tab}7$tab$('1' * 64)$tab$file"
        "origin$tab-$tab-${tab}made up for $file$tab$file"
    }
    "tool$tab-$tab-${tab}1.0${tab}clang"
}
function Read-Lines([string[]]$Lines) {
    $file = Join-Path $work 'record.txt'
    [IO.File]::WriteAllLines($file, $Lines)
    Read-PackageRecord $file
}

function Test-Manifest {
    $zipLines, $imageLines = @(Get-RecordLines $zipName $zipSum ''), @(Get-RecordLines $imageName $imageSum $pin)
    $records = @((Read-Lines $zipLines), (Read-Lines $imageLines))
    Check (-not @(Get-RecordProblems $records[0] $zipName $zipSum '').Count -and -not @(Get-RecordProblems $records[1] $imageName $imageSum $pin).Count) 'the records of both packages are accepted'
    $wrong = [ordered]@{
        'another file' = @(@(Get-RecordLines $zipName ('d' * 64) $pin), 'the record is of')
        'another runtime' = @(@(Get-RecordLines $imageName $imageSum ('d' * 64)), 'the pinned one is')
        'no runtime' = @(@($imageLines -notlike 'runtime*'), 'the pinned one is')
        'a file without an origin' = @(@($imageLines -notlike 'origin*Program'), 'no origin is known for Program')
        'an origin without a file' = @(@($imageLines -notlike 'file*Program'), 'Program has an origin and is not in')
        'no file' = @(@($imageLines[0, 1]), 'no file of')
    }
    foreach ($name in $wrong.Keys) { Check (Test-Says @(Get-RecordProblems (Read-Lines $wrong[$name][0]) $imageName $imageSum $pin) $wrong[$name][1]) "a record with $name is refused and says so" }
    foreach ($line in "file${tab}644", "other$tab-$tab-$tab-${tab}x") { try { $null = Read-Lines @($line); $threw = $false } catch { $threw = $true }; Check $threw 'a damaged record is an error' }

    $facts = @{ Recorded = '2027-01-01 12:00:00 -03:00'; Made = 'with the packages'; Commit = 'abc'; Changes = @(' M tools/a.ps1'); Sources = @{ 'src/b.c' = @{ Hash = '2' * 64 }; 'src/a.c' = @{ Hash = '3' * 64 } }
        Runtime = [ordered]@{ source = 'repo'; tag = '1'; commit = 'def'; sha256 = $pin; manifest_sha256 = '4' * 64 } }
    $file = Join-Path $work 'manifest\package-manifest.json'
    Write-Whole $file (New-PackageManifest '9.9.9' $records $facts | ConvertTo-Json -Depth 6)
    Check (-not (Test-Path -LiteralPath "$file.new")) 'nothing half written is left'
    $good = Read-PackageManifest $file
    Check (-not @(Get-ManifestProblems $good '9.9.9' $records $pin).Count) "the manifest holds after it was written and read: $(Get-ManifestProblems $good '9.9.9' $records $pin)"
    $told = "$($good.version) $($good.commit) $($good.local_changes) $($good.runtime.tag) $($good.runtime.commit) $($good.sources.'src/a.c') $($good.packages[0].tools.clang) $($good.packages[1].files[0].path) $($good.packages[1].files[1].origin) $($good.packages[1].files[1].size)"
    Check ($told -ceq "9.9.9 abc  M tools/a.ps1 1 def $('3' * 64) 1.0 .DirIcon made up for Program 7") "version, commit, changes, runtime, sources, tools, files, sizes and origins are in it: $told"

    Check (Test-Says @(Get-ManifestProblems $good '9.9.8' $records $pin) 'not of version') 'a manifest of another version is refused'
    Check (Test-Says @(Get-ManifestProblems $good '9.9.9' $records ('d' * 64)) 'the pinned one is') 'a manifest with another runtime is refused'
    Check (Test-Says @(Get-ManifestProblems $good '9.9.9' @($records[0]) $pin) 'lists 2 packages') 'and so is a package too many'
    $changes = [ordered]@{
        "changed in ${imageName}: Program" = $imageLines.Replace("7$tab$('1' * 64)${tab}Program", "7$tab$('5' * 64)${tab}Program")
        "changed in ${imageName}: icon.png" = $imageLines.Replace("file${tab}644${tab}7$tab$('1' * 64)${tab}icon.png", "file${tab}755${tab}7$tab$('1' * 64)${tab}icon.png")
        "changed in ${imageName}: .DirIcon" = $imageLines.Replace("icon.png$tab.DirIcon", "/etc/x$tab.DirIcon")
        "not recorded, in ${imageName}: extra" = $imageLines + "file${tab}644${tab}1$tab$('1' * 64)${tab}extra"
        "missing in ${imageName}: icon.png" = @($imageLines -notlike 'file*icon.png')
        'is not the recorded file' = $imageLines.Replace($imageSum, 'd' * 64)
    }
    foreach ($says in $changes.Keys) { Check (Test-Says @(Get-ManifestProblems $good '9.9.9' @($records[0], (Read-Lines $changes[$says])) $pin) $says) "a package that differs from its manifest is refused: $says" }
    $bare = Read-PackageManifest $file
    $bare.packages[0].files[0].origin = ''
    Check (Test-Says @(Get-ManifestProblems $bare '9.9.9' $records $pin) 'the manifest has no origin') 'a manifest without an origin is refused'
    $lost = [ordered]@{ path = 'without a path'; sha256 = 'changed in'; size = 'changed in'; mode = 'changed in'; origin = 'has no origin' }
    foreach ($name in $lost.Keys) {
        $bare = Read-PackageManifest $file
        $bare.packages[0].files[0].PSObject.Properties.Remove($name)
        $said = @(Get-ManifestProblems $bare '9.9.9' $records $pin)
        Check (Test-Says $said $lost[$name]) "a manifest entry without its $name is told, not an error: $said"
    }
    foreach ($text in '{}', '{"format":1,"version":"9.9.9"}', '{"format":1,"version":"9.9.9","runtime":{},"packages":[{}]}') {
        $other = $text | ConvertFrom-Json
        Check (@(Get-ManifestProblems $other '9.9.9' $records $pin).Count -gt 0) "a manifest of only $text is refused"
        $record = Read-Lines $zipLines
        Restore-RecordOrigins $record $other
        Check ($record.Origins['Program'] -ceq $script:UnrecordedOrigin) "and gives no origin: $text"
    }
    foreach ($text in '', '{"format":1', 'null') {
        [IO.File]::WriteAllText($file, $text)
        try { $null = Read-PackageManifest $file; $threw = $false } catch { $threw = $true }
        Check $threw "a manifest that is '$text' is an error"
    }
}

# -LinuxOnly records a Windows ZIP it did not make: only what a manifest said of that very file counts.
function Test-Origins {
    $lines = @(@(Get-RecordLines $zipName $zipSum '') -notlike 'origin*' -notlike 'tool*') + "link$tab-$tab-${tab}icon.png${tab}shortcut"
    $file = Join-Path $work 'origins\package-manifest.json'
    $write = { param($record, $recorded) Write-Whole $file (New-PackageManifest '9.9.9' @($record) @{ Recorded = $recorded; Made = 'then'; Commit = 'abc'; Changes = @(); Sources = @{}; Runtime = [ordered]@{ sha256 = $pin } } | ConvertTo-Json -Depth 6); Read-PackageManifest $file }
    $prior = & $write (Read-Lines (Get-RecordLines $zipName $zipSum '')) '2027-01-01'

    $record = Read-Lines $lines
    Restore-RecordOrigins $record $prior
    Check ($record.Origins['Program'] -ceq 'made up for Program' -and $record.Origins.Count -eq 3 -and -not $record.Origins.ContainsKey('shortcut')) "the origins of this very file are kept, a link has none: $($record.Origins.Values)"
    Check ($record.Tools['clang'] -ceq '1.0' -and $record.Made -ceq 'recorded 2027-01-01, commit abc') "and its tools, with when they were recorded: $($record.Made)"
    Check (-not @(Get-RecordProblems $record $zipName $zipSum '').Count) "the restored record vouches for the ZIP: $(Get-RecordProblems $record $zipName $zipSum '')"
    $again = & $write $record '2027-01-02'
    Check (-not @(Get-ManifestProblems $again '9.9.9' @($record) $pin).Count -and $again.packages[0].made -ceq 'recorded 2027-01-01, commit abc') 'and the new manifest says which run recorded it'
    $third = Read-Lines $lines
    Restore-RecordOrigins $third $again
    Check ($third.Made -ceq 'recorded 2027-01-01, commit abc' -and $third.Origins['Program'] -ceq 'made up for Program') "a later run keeps the first one: $($third.Made)"

    $foreign = [ordered]@{ 'no manifest' = $null; 'another SHA-256' = (& $write (Read-Lines (Get-RecordLines $zipName ('d' * 64) '')) 'x'); 'another name' = (& $write (Read-Lines (Get-RecordLines $imageName $zipSum '')) 'x') }
    foreach ($name in $foreign.Keys) {
        $record = Read-Lines $lines
        Restore-RecordOrigins $record $foreign[$name]
        Check (@($record.Origins.Values | Where-Object { $_ -ceq $script:UnrecordedOrigin }).Count -eq 3 -and -not $record.Tools.Count -and $record.Made -match '^read from the finished file') "with $name nothing is taken over and that is said: $($record.Origins.Values)"
        Check (-not @(Get-ManifestProblems (& $write $record 'y') '9.9.9' @($record) $pin).Count) "and the manifest still holds with $name"
    }
    $record = Read-Lines @($lines + "file${tab}644${tab}1$tab$('1' * 64)${tab}extra")
    Restore-RecordOrigins $record $prior
    Check ($record.Origins['extra'] -ceq $script:UnrecordedOrigin -and $record.Origins['Program'] -ceq 'made up for Program') 'a file the manifest does not know gets no borrowed origin'
}

function Test-Notes {
    $hashes = [ordered]@{ $zipName = $zipSum; $imageName = $imageSum }
    $template = [IO.File]::ReadAllText((Join-Path $root 'packaging\release-notes.md'))
    $notes = Get-ReleaseNotes $template '9.9.9' $zipSum $imageSum
    Check (-not @(Get-NotesProblems $notes $hashes).Count) "the real notes name the two packages, each with its report: $(Get-NotesProblems $notes $hashes)"
    $row = "| ``trg-updater.exe`` | ``$('d' * 64)`` | [View report](https://www.virustotal.com/gui/file/$('d' * 64)) |"
    # The notes may name a program; no line may ask to check one.
    $asks = { param($text) @($text -split "`n" | Where-Object { $_ -match '(?i)virustotal|sha-?256|\bscan' -and $_ -match '(?i)trg-updater|\.exe\b' }).Count }
    Check ($template -notmatch '(?i)@(GAME|UPDATER)' -and -not (& $asks $notes)) 'the notes ask for no report of a program inside the ZIP'
    Check ((& $asks "$notes`n$row") -eq 1 -and (& $asks "$notes`nScan 13_sentinels_aegis_rim.exe too.") -eq 1) 'counterproof: such a line is noticed'
    $wrong = [ordered]@{
        'a third file' = @(($notes + "$row`n"), '3 files have')
        'a program in place of a package' = @($notes.Replace("``$zipName`` | ``$zipSum", "``13_sentinels_aegis_rim.exe`` | ``$zipSum"), "no row with the SHA-256 of $zipName")
        'the report of another file' = @($notes.Replace("file/$imageSum", "file/$zipSum"), "no row with the SHA-256 of $imageName")
        'a shortened SHA-256' = @($notes.Replace("file/$imageSum", "file/$('b' * 63)"), "no row with the SHA-256 of $imageName")
        'the SHA-256 of another build' = @($notes.Replace($zipSum, 'd' * 64), "no row with the SHA-256 of $zipName")
        'PENDING' = @(($notes + 'Linux AppImage: PENDING'), 'PENDING')
        'a claimed result' = @(($notes + 'Scanned: no detections.'), 'a result is claimed')
        'a link elsewhere in the text' = @(($notes + 'https://www.virustotal.com/gui/home'), '3 links')
        'a placeholder' = @($template, 'unreplaced placeholder')
    }
    foreach ($name in $wrong.Keys) { Check (Test-Says @(Get-NotesProblems $wrong[$name][0] $hashes) $wrong[$name][1]) "notes with $name are refused: $(Get-NotesProblems $wrong[$name][0] $hashes)" }

    $report = @(Get-MaintainerReport @{ Version = '9.9.9'; Recorded = 'now'; Commit = 'abc'; Changes = @('x'); Hashes = $hashes; Manifest = 'm.json'; Made = 'then'; Programs = [ordered]@{ 'trg-updater.exe' = 'd' * 64 }
        Runtime = @{ sha256 = $pin; tag = '1'; commit = 'def'; manifest_sha256 = '' }; Checked = @('Windows package: OK'); Tests = @('not run (-SkipTests)', 'last validation, an earlier run: run_107') }) -join "`n"
    Check ($report.Contains($zipSum) -and $report.Contains($imageSum) -and $report.Contains('trg-updater.exe') -and $report.Contains('not run (-SkipTests)') -and $report.Contains('an earlier run: run_107') -and $report.Contains('none found')) 'the maintainer''s report has the packages, the programs, what did not run and what is missing'
    Check ($report -match 'Left for the maintainer' -and $report -notmatch '(?i)false positive|no detection') 'and what is left, without a verdict'
}

# The files a document tells the reader to scan: the rows that name a file before its first section.
function Get-ScannedFiles([string]$Text) { @([regex]::Matches(($Text -split '(?m)^## ')[0], '(?m)^\| `([^`]+)`') | ForEach-Object { $_.Groups[1].Value }) }
function Test-Documents {
    $security = [IO.File]::ReadAllText((Join-Path $root 'docs\RELEASE_SECURITY.md'))
    $two = '13SentinelsAegisRimPC-v<version>-windows-x64.zip 13SentinelsAegisRimPC-v<version>-x86_64.AppImage'
    Check ((@(Get-ScannedFiles $security) -join ' ') -ceq $two) 'RELEASE_SECURITY.md has two files to scan'
    Check ((@(Get-ScannedFiles ($security -replace '(?m)^(\| `13Sent.+AppImage`.+)$', "`$1`n| ``trg-updater.exe`` | x |")) -join ' ') -cne $two) 'counterproof: a third one is noticed'
    foreach ($file in 'README.md', 'docs\RELEASE_SECURITY.md', 'docs\LINUX.md', 'packaging\release-notes.md') {
        $text = [IO.File]::ReadAllText((Join-Path $root $file))
        Check ($text -cnotmatch '\bPENDING\b' -and $text -notmatch '(?i)(scan|virustotal)[^.\n]*(trg-updater|executables? separately|both executables)') "$file asks for no report of a program inside the ZIP and publishes no open item"
    }
    $readme = [IO.File]::ReadAllText((Join-Path $root 'README.md'))
    Check ($readme -match 'A release has two files: `13SentinelsAegisRimPC-v<version>-windows-x64\.zip` and\s+`13SentinelsAegisRimPC-v<version>-x86_64\.AppImage`') 'the README names the two files of a release'
}

# Functions of tools\package.ps1 on made-up ZIPs; its rules for the folder have tests of their own.
function Test-Zip {
    $ast = [Management.Automation.Language.Parser]::ParseFile((Join-Path $root 'tools\package.ps1'), [ref]$null, [ref]$null)
    $wanted = 'Get-FolderFiles', 'Get-FolderDifferences', 'Write-PackageRecord', 'Expand-ReleaseZip'
    foreach ($one in $ast.FindAll({ param($node) $node -is [Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -in $wanted }, $true)) { . ([scriptblock]::Create($one.Extent.Text)) }
    function Stop-Tool([string]$Text) { throw $Text }
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    $top = $zipName -replace '\.zip$', ''
    $script:made = 0
    $make = {
        param([string[]]$Entries, [string]$Name = $zipName)
        $folder = Join-Path $work "zip$(($script:made++))"
        [void][IO.Directory]::CreateDirectory("$folder\out")
        $archive = [IO.Compression.ZipFile]::Open("$folder\$Name", 'Create')
        try { foreach ($entry in $Entries) { $writer = New-Object IO.StreamWriter($archive.CreateEntry($entry).Open()); $writer.Write("text of $entry"); $writer.Dispose() } } finally { $archive.Dispose() }
        [IO.File]::WriteAllText("$folder\$Name.sha256", "$((Get-FileHash -LiteralPath "$folder\$Name" -Algorithm SHA256).Hash.ToLowerInvariant())  $Name`r`n")
        return $folder
    }
    $try = { param($folder, $name = $zipName) try { Expand-ReleaseZip "$folder\$name" "$folder\out"; '' } catch { $_.Exception.Message } }
    $good = & $make @("$top/a.txt", "$top/licenses/b.txt")
    $said = & $try $good
    Check (-not $said -and [IO.File]::ReadAllText("$good\out\licenses\b.txt") -ceq "text of $top/licenses/b.txt") "a whole ZIP is read: $said"
    Write-PackageRecord "$good\record\r.txt" "$good\$zipName" "$good\out" @("origin$tab-$tab-${tab}here${tab}a.txt", "origin$tab-$tab-${tab}there${tab}licenses/b.txt")
    $record = Read-PackageRecord "$good\record\r.txt"
    Check (-not @(Get-RecordProblems $record $zipName (Get-FileHash -LiteralPath "$good\$zipName" -Algorithm SHA256).Hash.ToLowerInvariant() '').Count -and $record.Files.Count -eq 2) 'and its record is the one the manifest is made of'
    foreach ($case in @(@("$top/../x.txt", 'unsafe'), @('/x.txt', 'unsafe'), @('C:/x.txt', 'unsafe'), @("$top\x.txt", 'unsafe'), @('other/x.txt', 'unexpected entry'), @("$top/A.TXT", 'twice'))) {
        $folder = & $make @("$top/a.txt", $case[0])
        $said = & $try $folder
        Check ($said.Contains($case[1]) -and -not (Test-Path -LiteralPath (Join-Path (Split-Path $folder) 'x.txt')) -and -not (Test-Path -LiteralPath "$folder\x.txt")) "an entry $($case[0]) is refused: $said"
    }
    $folder = & $make @("$top/a.txt")
    $stream = [IO.File]::Open("$folder\$zipName", 'Append'); $stream.WriteByte(0); $stream.Dispose()
    Check ((& $try $folder).Contains('does not match')) 'a ZIP that was changed is refused'
    Remove-Item -LiteralPath "$folder\$zipName.sha256"
    Check ((& $try $folder).Contains('is missing')) 'and one without its .sha256'
    Check ((& $try (& $make @("$top/a.txt") 'other.zip') 'other.zip').Contains('not the name')) 'and one with another name'
    [void][IO.Directory]::CreateDirectory("$good\same\licenses")
    [IO.File]::Copy("$good\out\a.txt", "$good\same\a.txt"); [IO.File]::Copy("$good\out\licenses\b.txt", "$good\same\licenses\b.txt")
    Check (-not @(Get-FolderDifferences "$good\out" "$good\same").Count) 'two stagings with the same files are the same'
    [IO.File]::WriteAllText("$good\same\a.txt", 'text of other'); [IO.File]::WriteAllText("$good\same\c.txt", '')
    Check ((@(Get-FolderDifferences "$good\out" "$good\same") -join ' ') -ceq 'a.txt c.txt') 'a changed and an extra file are named'
}

# In a process of its own, as in a release: what ran there before decides which types are loaded.
function Get-ToldValidation([string]$Shell, [string]$Tree) {
    $ErrorActionPreference = 'Continue'
    $command = "Set-StrictMode -Version Latest; `$ErrorActionPreference = 'Stop'; try { . '$Tree\tools\release-run.ps1'; `$said = Get-LastValidationText '$Tree' } catch { `$said = `"ERROR: `$(`$_.Exception.Message)`" }; [Console]::WriteLine(`$said)"
    (& $Shell -NoProfile -NonInteractive -ExecutionPolicy Bypass -EncodedCommand ([Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($command))) 2>$null | Out-String).Trim() -replace '\s+', ' '
}
function Write-Run([string]$Tree, [string]$Name, [string]$Summary, [string]$Sources) {
    Write-Whole "$Tree\build\logs\validation\$Name\summary.json" $Summary
    if ($Sources) { Write-Whole "$Tree\build\logs\validation\$Name\sources.txt" $Sources }
}
function Test-LastValidation {
    $tree = Join-Path $work 'checkout'
    foreach ($folder in 'src', 'tools') { [void][IO.Directory]::CreateDirectory("$tree\$folder") }
    foreach ($file in Get-ChildItem -LiteralPath (Join-Path $root 'tools') -File) { Copy-Item -LiteralPath $file.FullName "$tree\tools" }
    $shells = @((Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe')) + @(Get-Command pwsh -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1 | ForEach-Object { $_.Source })
    Check ((Get-ToldValidation $shells[0] $tree) -match '^none found in build\\logs\\validation') 'without a run none is told'

    [IO.File]::WriteAllText("$tree\src\same.c", 'same')
    [IO.File]::WriteAllText("$tree\src\new.c", 'changed since')
    $list = "4 1 $((Get-FileHash -LiteralPath "$tree\src\same.c" -Algorithm SHA256).Hash.ToLowerInvariant()) src/same.c`n4 1 $('0' * 64) src/new.c`n4 1 $('0' * 64) gpu/third_party/gone.c`n"
    foreach ($file in Get-ChildItem -LiteralPath "$tree\tools" -File) { $list += "1 1 $((Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash.ToLowerInvariant()) $($file.FullName.Substring($tree.Length + 1).Replace('\', '/'))`n" }
    $tests = @('{"kind":"build","state":"PASS"}') + @(1..273 | ForEach-Object { '{"kind":"test","state":"PASS","run":"run_101"}' }) + @(1..2 | ForEach-Object { '{"kind":"test","state":"PASS","run":""}' }) + '{"kind":"test","state":"PASS"}'
    Write-Run $tree 'run_106' '{"result":"FAIL","info":{"Scope":"Release020Final","Started":"earlier"},"tests":[{"kind":"test","state":"FAIL"}]}' $list
    Write-Run $tree 'run_107' "{`"result`":`"PASS`",`"info`":{`"Scope`":`"Release020Final`",`"Started`":`"2027-01-01 10:52:25 -03:00`"},`"tests`":[$($tests -join ',')]}" $list
    Write-Run $tree 'run_108' '{"result":"PASS","info":{"Scope":"Packages","Started":"later"},"tests":[]}' $list
    Write-Run $tree 'run_110' '{"result":"RUNNING","info":{"Scope":"Release020Final","Started":"now"},"tests":[]}' $list
    $expected = 'run_107, Release020Final, PASS, 276 of 276 tests passed, 273 of them kept from runs before it, started 2027-01-01 10:52:25 -03:00; 1 file(s) changed since: src/new.c'
    $before = (Get-FileHash -LiteralPath "$tree\build\logs\validation\run_107\summary.json").Hash
    foreach ($shell in $shells) { $said = Get-ToldValidation $shell $tree; Check ($said -ceq $expected) "$(Split-Path $shell -Leaf) finds the last validation in a new process: $said" }
    Check ((Get-FileHash -LiteralPath "$tree\build\logs\validation\run_107\summary.json").Hash -eq $before) 'and leaves it as it was'
    Write-Run $tree 'run_109' '{"result":' ''
    $said = Get-ToldValidation $shells[0] $tree
    Check ($said.StartsWith($expected) -and $said -match 'not readable: run_109: ') "a run that cannot be read is named, not passed over: $said"

    # The defect of 0.2.0: without its native type every run was passed over in silence.
    $file = "$tree\tools\release-run.ps1"
    $text = [IO.File]::ReadAllText($file).Replace("`r`n", "`n")
    $broken = $text.Replace("    Import-TestNative`n    Select-ReleaseSources", '    Select-ReleaseSources')
    Check ($broken -cne $text) 'counterproof: the line is there'
    [IO.File]::WriteAllText($file, $broken)
    $said = Get-ToldValidation $shells[0] $tree
    Check ($said -match '^ERROR: ') "counterproof: without the type it is an error, never 'none found': $said"
}

function Test-AppImage {
    $problem = 'WSL with UbuntuBuild is not available'
    if (Get-Command wsl.exe -ErrorAction SilentlyContinue) {
        $ErrorActionPreference = 'Continue'
        $path = (& wsl.exe -d UbuntuBuild --exec /usr/bin/wslpath -a -u (Join-Path $PSScriptRoot 'package_verify_tests.sh').Replace('\', '/') 2>$null | Out-String).Trim()
        if ($LASTEXITCODE -eq 0 -and $path) {
            $lines = @(& wsl.exe -d UbuntuBuild --exec /bin/bash $path 2>&1 | ForEach-Object { "$_" })
            $code = $LASTEXITCODE
            $last = "$($lines | Select-Object -Last 1)"
            if ($last -match '^SKIPPED package-verify: (.+)') { return $Matches[1] }
            Check ($code -eq 0 -and $last -match '^PASS package-verify: (\d+) checks') "tools/package-linux.sh --verify-appimage (exit $code): $($lines -join "`n")"
            if ($last -match '^PASS package-verify: (\d+) checks') { $script:checks += [int]$Matches[1] }
            return ''
        }
    }
    return $problem
}

$skipped = ''
try {
    [void][IO.Directory]::CreateDirectory($work)
    Test-Manifest
    Test-Origins
    Test-Notes
    Test-Documents
    Test-Zip
    Test-LastValidation
    $skipped = Test-AppImage
} catch { $script:failures++; [Console]::WriteLine("FAIL: stopped: $($_.Exception.Message) at line $($_.InvocationInfo.ScriptLineNumber)") }
finally { Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue }

if ($script:failures) { [Console]::WriteLine("FAILED: $($script:failures) of $($script:checks) checks"); exit 1 }
if ($skipped) { [Console]::WriteLine("SKIPPED: the finished AppImage: $skipped") }
[Console]::WriteLine("package integrity: $($script:checks) checks passed (manifest, origins, notes, documents, ZIP, AppImage, last validation)")
exit 0
