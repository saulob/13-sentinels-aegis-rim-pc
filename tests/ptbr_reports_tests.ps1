# storage.json and ptbr-reports.zip of the translation's groups, for tools\test.ps1: the real _validation.ps1 and
# _ptbr_reports.ps1 over made-up runs in a temporary folder. Prints one "STATE ptbr-reports: text" line.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$tools = Join-Path $root 'tools'
. (Join-Path $tools '_validation.ps1')
. (Join-Path $PSScriptRoot 'runner_lab.ps1')
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem

$script:checks = 0
$script:failures = 0
$utf8 = New-Object Text.UTF8Encoding($false)
$deadline = [DateTime]::UtcNow.AddSeconds(300)
$work = Join-Path ([IO.Path]::GetTempPath()) ('tsr reports {0} {1}' -f [char]0xE7, [guid]::NewGuid().ToString('n'))
function Check([bool]$Passed, [string]$Name) {
    $script:checks++
    if (-not $Passed) { $script:failures++; [Console]::WriteLine("  [ptbr-reports] $Name") }
}

# What the translation's tools do in a run, in $Small bytes a report; REPORTS stands for the end of the captured script.
$made = @'
param([switch]$Captured)
. (Join-Path $PSScriptRoot '_test_runner.ps1')
[Console]::OutputEncoding = New-Object Text.UTF8Encoding($false)
$cache = Join-Path $PSScriptRoot '..\cache\localization'
$out = Join-Path $cache 'pt-BR'
function Save([string]$Name, [string]$Text) {
    $path = Join-Path $out $Name
    [void][IO.Directory]::CreateDirectory((Split-Path $path -Parent))
    [IO.File]::WriteAllText($path, $Text)
}
function Get-Hash([string]$Name) { (Get-FileHash -LiteralPath (Join-Path $out $Name) -Algorithm SHA256).Hash.ToLowerInvariant() }
$files = [ordered]@{}
foreach ($name in 'report.md', 'inventory.md', 'coverage.md', 'validation.json', 'fonts.json', 'formats.json', 'times.json', 'context/BATCHES.md') { Save $name "made up $name"; $files[$name] = Get-Hash $name }
Save 'visual.json' '{"where": "C:\\Users\\someone\\games"}'; $files['visual.json'] = Get-Hash 'visual.json'
Save 'parity.md' 'as it was'; $files['parity.md'] = Get-Hash 'parity.md'; Save 'parity.md' 'changed later'
Save 'growth.json' ('x' * 3200000); $files['growth.json'] = Get-Hash 'growth.json'
Save 'records.jsonl' 'WORDS OF THE GAME'
$files['conflicts.json'] = Get-Hash 'conflicts.json'
$files['records.jsonl'] = Get-Hash 'records.jsonl'
Save 'storage-tests.json' '{"read_from_packages": 5000000, "written_to_the_cache": 0, "packs_reused": 27, "packs_made": 0, "refused": 0}'
Save 'ptbr-size-report.json' '{"states": {}}'
Save 'ptbr-size-report.md' 'made up sizes'
foreach ($platform in 'windows', 'linux') { Save "product-$platform.json" '{"whole": true}' }
Save 'linux/storage-tests.json' '{"read_from_packages": 0, "written_to_the_cache": 0, "packs_reused": 27, "packs_made": 0, "refused": 0}'
Save 'linux/other.json' '{}'
[IO.File]::WriteAllText((Join-Path $cache 'updates\new.bin'), 'n' * 2000000)
$random = New-Object Random 7
if ($env:FAKE_LARGE) { foreach ($name in 'coverage.md', 'fonts.json', 'formats.json') { $bytes = New-Object byte[] 2100000; $random.NextBytes($bytes); Save $name ([Convert]::ToBase64String($bytes)); $files[$name] = Get-Hash $name } }
Save 'shared.json' (ConvertTo-Json ([ordered]@{ format = 1; corpus = 'c0rpus'; builds = @('CUSA00000-1.00'); files = $files; left_out = @{ 'scripts.json' = 'has words of the game' } }))
Send-Unit 'Windows' 'Windows' 'test' 'one'
Send-Unit 'Windows' 'Windows' 'test' 'tsr-ptbr-counterproofs'
function One([string]$Name, $Result, [string]$Line = '') { Send-Begin 'Windows' $Name; if ($Line) { Show-Line $Line }; Send-End 'Windows' $Name $Result 1.5 }
One 'tsr-ptbr-counterproofs' (Result 'PASS' '' $(if ($env:FAKE_VERSIONS) { @('note: Boot images 2/9: CUSA19610-1.00, CUSA19610-1.02', 'note: Title in Brazilian Portuguese 1/9: CUSA19610-1.02', 'note: Title layouts 0/9: none', 'note: CUSA10602-1.00: GUI/title.mbs, 1/9: as before') } else { @() })) 'seen 12: a made-up defect'
if ($env:FAKE_VERSIONS) { Remove-Item -LiteralPath (Join-Path $out 'shared.json') }
END
'@

function New-ReportTree([string]$Name, [string]$End, [hashtable]$Case) {
    $tree = Join-Path $work $Name
    foreach ($folder in 'tools\localization', 'cache\localization\pt-BR', 'cache\localization\updates\archives', 'cache\localization\updates\CUSA00000-1.01', 'cache\localization\updates\CUSA00000-1.02') { [void][IO.Directory]::CreateDirectory((Join-Path $tree $folder)) }
    foreach ($file in $script:RunnerFiles + '_ptbr_reports.ps1') { Copy-Item -LiteralPath (Join-Path $tools $file) (Join-Path $tree 'tools') }
    if ($Case.ContainsKey('From')) {
        $path = Join-Path $tree 'tools\_ptbr_reports.ps1'
        $text = [IO.File]::ReadAllText($path)
        Check ([regex]::Matches($text, [regex]::Escape($Case.From)).Count -eq 1) "${Name}: the place of the defect is there once"
        [IO.File]::WriteAllText($path, $text.Replace($Case.From, $Case.To), $utf8)
    }
    if (-not $Case.ContainsKey('NoNames')) { [IO.File]::WriteAllText((Join-Path $tree 'tools\localization\shared_reports.txt'), [IO.File]::ReadAllText((Join-Path $tools 'localization\shared_reports.txt')) + "`nrecords.jsonl`n../secret.json`n", $utf8) }
    $cache = Join-Path $tree 'cache\localization'
    [IO.File]::WriteAllText((Join-Path $cache 'pt-BR\conflicts.json'), 'of an earlier run')
    [IO.File]::SetLastWriteTimeUtc((Join-Path $cache 'pt-BR\conflicts.json'), [DateTime]::UtcNow.AddHours(-1))
    [IO.File]::WriteAllText((Join-Path $cache 'pt-BR\records.jsonl'), 'WORDS OF THE GAME')
    [IO.File]::WriteAllText((Join-Path $cache 'secret.json'), 'SECRET')
    [IO.File]::WriteAllText((Join-Path $cache 'updates\archives\one.bin'), 'CPK ' + 'p' * 996)
    foreach ($version in '1.01', '1.02') { [IO.File]::WriteAllText((Join-Path $cache "updates\CUSA00000-$version\A.CPK.json"), '{"pack": "one"}') }
    [IO.File]::WriteAllText((Join-Path $tree 'tools\synthetic.ps1'), $made.Replace("`nEND", "`n$End"), (New-Object Text.UTF8Encoding($true)))
    $setting = if ($Case.ContainsKey('Plain')) { '' } else { ". (Join-Path `$PSScriptRoot 'tools\_ptbr_reports.ps1'); `$script:ValidationReports = `$true`n" }
    [IO.File]::WriteAllText((Join-Path $tree 'driver.ps1'), ". (Join-Path `$PSScriptRoot 'tools\_validation.ps1')`n${setting}exit (Invoke-CompactScript (Join-Path `$PSScriptRoot 'tools\synthetic.ps1') @() 'Synthetic'$(if ($Case.ContainsKey('Options')) { " $($Case.Options)" }))`n", (New-Object Text.UTF8Encoding($true)))
    return $tree
}

function Start-Tree([string]$Tree, [hashtable]$Case) {
    $before = $env:FAKE_LARGE, $env:TSR_PROGRESS, $env:FAKE_VERSIONS
    try {
        $env:FAKE_LARGE = if ($Case.ContainsKey('Large')) { '1' } else { '' }
        $env:TSR_PROGRESS = '0'
        $env:FAKE_VERSIONS = if ($Case.ContainsKey('Versions')) { '1' } else { '' }
        $process = Start-HiddenProcess (Get-ValidationShell) "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$(Join-Path $Tree 'driver.ps1')`"" ''
    } finally { $env:FAKE_LARGE, $env:TSR_PROGRESS, $env:FAKE_VERSIONS = $before }
    @{ Process = $process; Out = $process.StandardOutput.ReadToEndAsync(); Err = $process.StandardError.ReadToEndAsync(); Tree = $Tree }
}

function Wait-Tree($Run, [string]$Number = 'run_001') {
    $ended = $Run.Process.WaitForExit([Math]::Max(1, [int]($deadline - [DateTime]::UtcNow).TotalMilliseconds))
    if (-not $ended) { Stop-ProcessTree $Run.Process }
    $folder = Join-Path $Run.Tree "build\logs\validation\$Number"
    $zip = Join-Path $folder 'ptbr-reports.zip'
    $entries = @{}
    if (Test-Path -LiteralPath $zip) {
        $archive = [IO.Compression.ZipFile]::OpenRead($zip)
        try { foreach ($entry in $archive.Entries) { $reader = New-Object IO.StreamReader($entry.Open()); $entries[$entry.FullName] = $reader.ReadToEnd(); $reader.Dispose() } } finally { $archive.Dispose() }
    }
    $log = Join-Path $folder 'validation.log'
    @{ Code = $(if ($ended) { $Run.Process.ExitCode } else { -999 }); Out = $Run.Out.Result; Err = $Run.Err.Result; Zip = $zip; Entries = $entries; Log = $log; Text = $(if (Test-Path -LiteralPath $log) { [IO.File]::ReadAllText($log) } else { '' }) }
}

# What must hold of every archive, as a list of what does not.
function Get-ArchiveProblems($End) {
    $allowed = @('summary.txt', 'summary.json', 'storage.json', 'manifest.json', 'comparison.md', 'counterproofs.txt', 'reports/storage-tests.json', 'reports/ptbr-size-report.json', 'reports/ptbr-size-report.md', 'reports/product-windows.json', 'reports/product-linux.json', 'linux/storage-tests.json') +
        @('report.md', 'inventory.md', 'coverage.md', 'validation.json', 'fonts.json', 'formats.json', 'times.json', 'context/BATCHES.md' | ForEach-Object { "reports/$_" })
    foreach ($name in $End.Entries.Keys) { if ($allowed -notcontains $name) { "$name is in the archive" } }
    foreach ($name in 'reports/ptbr-size-report.json', 'reports/ptbr-size-report.md', 'reports/product-windows.json', 'reports/product-linux.json') { if (-not $End.Entries.ContainsKey($name)) { "$name is not in the archive" } }
    if (-not $End.Entries.Count) { 'there is no archive' }
    elseif ((Get-Item -LiteralPath $End.Zip).Length -gt 5MB) { 'the archive is larger than 5 MB' }
    # The planted contents, by case: manifest.json rightly names secret.json as absent.
    if (($End.Entries.Values -join "`n") -cmatch 'WORDS OF THE GAME|SECRET|someone') { 'the archive has something private' }
}
function Test-LastLines([string]$Name, $End) {
    Check ($End.Out.EndsWith("`r`nReports: $($End.Zip)`r`nLog: $($End.Log)`r`n", [StringComparison]::Ordinal)) "${Name}: the two last lines are the archive and the log: $($End.Out) $($End.Err)"
}

$good = "One 'one' (Result 'PASS')"
$cases = [ordered]@{
    good = @{ End = $good }
    failed = @{ End = "One 'one' (Result 'FAIL' 'the expected thing'); exit 1" }
    crashed = @{ End = "One 'one' (Result 'CRASH' 'crashed, exit code -1073741819' @() `$null -1073741819); exit 1" }
    inner = @{ End = "Send-Begin 'Windows' 'one'; Show-Line 'FAIL scenario 121 ended its process with code -1073741819 (0xC0000005); the last line before it: CRASH code 0xC0000005, reading 0x10'; Show-Line 'FAIL line 5: another thing'; Send-End 'Windows' 'one' (Result 'FAIL' 'exit code 1' @() 7 1) 1.5; exit 1" }
    versions = @{ End = $good; Versions = $true }
    stuck = @{ End = "Send-Begin 'Windows' 'one'; Show-Line 'working'; Start-Sleep 60"; Options = '$false "" 5' }
    large = @{ End = $good; Large = $true }
    unnamed = @{ End = $good; NoNames = $true }
    plain = @{ End = $good; Plain = $true }
    'defect: no sizes' = @{ End = $good; From = ", 'ptbr-size-report.json', 'ptbr-size-report.md'"; To = '' }
    'defect: any name' = @{ End = $good; From = "if (`$name -notmatch '^[\w.-]+(/[\w.-]+)?\.(md|json)$' -or `$name -match '\.\.')"; To = 'if ($false)' }
    'defect: changed files' = @{ End = $good; From = 'if ($digest -and (Get-BytesHash $bytes) -ne $digest)'; To = 'if ($false)' }
    'defect: old files' = @{ End = $good; From = 'if ($item.LastWriteTimeUtc -lt $since)'; To = 'if ($false)' }
    'defect: private files' = @{ End = $good; From = 'if ($text -match $script:PtBrPrivate)'; To = 'if ($false)' }
    'defect: large files' = @{ End = $good; From = 'if ($item.Length -gt $script:PtBrFileMost)'; To = 'if ($false)' }
    'defect: no limit' = @{ End = $good; Large = $true; From = 'if ($bytes.Length -le $script:PtBrZipMost) { break }'; To = 'break' }
}
try {
    $runs = [ordered]@{}
    $end = @{}
    $names = [string[]]@($cases.Keys)
    for ($at = 0; $at -lt $names.Count; $at += 4) {
        $some = @($names[$at..([Math]::Min($at + 3, $names.Count - 1))])
        foreach ($name in $some) { $runs[$name] = Start-Tree (New-ReportTree ($name -replace '\W+', ' ') $cases[$name].End $cases[$name]) $cases[$name] }
        foreach ($name in $some) { $end[$name] = Wait-Tree $runs[$name] }
    }
    $again = Wait-Tree (Start-Tree $runs['good'].Tree $cases['good']) 'run_002'

    foreach ($name in 'good', 'failed', 'crashed', 'stuck', 'large') {
        Test-LastLines $name $end[$name]
        $problems = @(Get-ArchiveProblems $end[$name])
        Check (-not $problems.Count) "${name}: $($problems -join '; ')"
        Check ($end[$name].Entries.ContainsKey('summary.txt') -and $end[$name].Entries.ContainsKey('manifest.json')) "${name}: the summary and the list of files are in the archive"
    }
    Check ($end.good.Code -eq 0 -and $end.good.Out -match 'PASS 2/2') "a passed run stays passed: $($end.good.Out)"
    Check ($end.failed.Code -eq 1 -and $end.failed.Out -match 'FAIL  Windows \| one: the expected thing' -and $end.failed.Entries['summary.txt'].Contains('the expected thing')) 'a failure stays one and is told in the archive'
    Check ($end.crashed.Code -eq 1 -and $end.crashed.Out -match 'CRASH  Windows \| one') 'so does a crash'
    $inner = $end.inner.Entries['summary.txt']
    $told = @((ConvertFrom-Json $end.inner.Entries['summary.json']).tests | Where-Object { $_.name -eq 'one' })[0]
    Check ($end.inner.Code -eq 1 -and $told.state -eq 'FAIL' -and @($told.inner_crashes).Count -eq 1 -and $told.inner_crashes[0].scenario -eq 121 -and $told.inner_crashes[0].hex -eq '0xC0000005') "a crash inside a test that failed is told by itself: $(ConvertTo-Json $told -Depth 4)"
    Check ($inner.Contains('CRASH inside: scenario 121, code -1073741819 (0xC0000005), CRASH code 0xC0000005, reading 0x10') -and $inner.Contains('Crashes inside tests: 1')) "and in the summary: $inner"
    foreach ($name in 'good', 'failed') { Check (-not $end[$name].Entries['summary.txt'].Contains('inside')) "${name}: no crash is told where there was none" }
    Check ($end.stuck.Code -eq 1 -and $end.stuck.Out -match 'no result within 5 s') 'and a run that never ends'

    $entries = $end.good.Entries
    foreach ($name in 'report.md', 'inventory.md', 'coverage.md', 'validation.json', 'context/BATCHES.md') { Check ($entries["reports/$name"] -eq "made up $name") "$name is in the archive as it was made" }
    Check ($entries['counterproofs.txt'] -match 'seen 12: a made-up defect') 'what the counterproofs saw is in the archive'
    $manifest = ConvertFrom-Json $entries['manifest.json']
    $why = @{ 'reports/visual.json' = 'names a person'; 'reports/parity.md' = 'changed after'; 'reports/growth.json' = 'too large'; 'reports/conflicts.json' = 'earlier run'; 'reports/scripts.json' = 'words of the game'; 'reports/telemetry.md' = 'not looked through'
              'reports/records.jsonl' = 'not a name'; 'reports/../secret.json' = 'not a name'; 'linux/shared.json' = 'not made' }
    foreach ($name in $why.Keys) { $told = $manifest.absent.PSObject.Properties[$name]; Check ($told -and "$($told.Value)" -match $why[$name]) "$name is told as absent, with its reason: $(if ($told) { $told.Value })" }
    Check ($manifest.run -eq 'run_001' -and $manifest.corpus -eq 'c0rpus' -and "$($manifest.versions_read)" -eq 'CUSA00000-1.00') 'the archive says which run it is of'

    Check (-not @($manifest.versions.inspected).Count -and -not @($manifest.versions.applied).Count) 'versions nobody proved are not told'
    $proved = ConvertFrom-Json $end.versions.Entries['manifest.json']
    Check ($null -eq $proved.corpus -and -not @($proved.versions_read).Count -and $proved.corpus_note -match 'no step of this run') "no texts were reported on, and the archive says why: $($proved.corpus_note)"
    Check ("$($proved.versions.inspected)" -eq 'CUSA19610-1.00 CUSA19610-1.02' -and "$($proved.versions.applied)" -eq 'CUSA19610-1.02' -and -not @($proved.versions.executed).Count -and @($proved.versions.evidence).Count -eq 2) "what the tests of this run proved: $(ConvertTo-Json $proved.versions)"

    $storage = ConvertFrom-Json $entries['storage.json']
    Check ($storage.growth -ge 5000000 -and $storage.after.logical - $storage.before.logical -eq $storage.growth -and $storage.after.files -gt $storage.before.files) "the growth is measured: $($storage.growth)"
    Check ($storage.packs.packs -eq 1 -and $storage.packs.bytes -eq 1000 -and $storage.packs.not_kept_twice -eq 1000 -and -not $storage.after.games_folder) 'a pack of two versions is counted once'
    Check ($storage.after.allocated -gt 0 -and $storage.after.largest_name -eq 'pt-BR/growth.json') "the space on the drive and the largest file: $($storage.after.largest_name)"
    Check ($end.good.Text.Contains('===== Storage =====') -and $end.good.Text -match 'growth: \d+\.\d MB' -and $end.good.Text -match 'Windows: 5\.0 MB read from packages' -and $end.good.Text -match 'games: absent') 'the log has the same'

    $againStorage = ConvertFrom-Json $again.Entries['storage.json']
    Check ($againStorage.growth -eq 0) "the same run again adds nothing: $($againStorage.growth)"
    Check ($again.Entries['comparison.md'] -match 'Compared with run_001' -and $again.Entries['comparison.md'] -match '\| Windows one \| PASS \| PASS \|') "and is compared with the first: $($again.Entries['comparison.md'])"
    Check ($entries['comparison.md'] -match 'No earlier run') 'the first has nothing to be compared with'

    $large = ConvertFrom-Json $end.large.Entries['manifest.json']
    Check (@($large.absent.PSObject.Properties | Where-Object { "$($_.Value)" -match 'left out for the limit' }).Count -ge 1) 'what was left out for the limit is told'
    Check ($end.unnamed.Code -eq 0 -and $end.unnamed.Out -match '(?m)^Reports: not made: ' -and $end.unnamed.Out.EndsWith("`r`nLog: $($end.unnamed.Log)`r`n", [StringComparison]::Ordinal) -and -not $end.unnamed.Entries.Count) "an archive that cannot be made changes no result: $($end.unnamed.Out)"
    Check ($end.plain.Code -eq 0 -and $end.plain.Out -notmatch 'Reports: ' -and -not (Test-Path -LiteralPath $end.plain.Zip)) 'other groups make no archive'
    # The old search for addresses took hours on a report that is one long word (defect: large files).
    $clock = [Diagnostics.Stopwatch]::StartNew()
    . (Join-Path $tools '_ptbr_reports.ps1')
    Check ('x' * 400000 -notmatch $script:PtBrPrivate -and $clock.Elapsed.TotalSeconds -lt 5 -and 'to some.one+1@example.com' -match $script:PtBrPrivate) "a long word is looked through at once: $($clock.Elapsed.TotalSeconds) s"
    # A size report that fails is not a build that failed (defect: packaging stopped).
    foreach ($code in 7, 0) {
        $python = Join-Path $work "python $code.cmd"
        [IO.File]::WriteAllText($python, "@exit /b $code`r`n")
        $told = & { . (Join-Path $tools '_common.ps1'); function Write-Warn([string]$Text) { "warned: $Text" }; & $python; "before: $LASTEXITCODE"; Show-ProgramSize @{ Exe = $python; Args = @() }; "after: $LASTEXITCODE" }
        Check ("$($told | Select-Object -First 1)" -eq "before: $code" -and "$($told | Select-Object -Last 1)" -eq 'after: 0' -and [bool]("$told" -match 'warned: ') -eq [bool]$code) "a size report that ends with $code leaves the build as it was: $told"
    }
    # What the packages carry says Portuguese as it is written (defect: read in the system's code page by PowerShell 5.1).
    $name = "Portugu$([char]0xEA)s"
    foreach ($file in 'README.txt', 'README-linux.txt', 'release-notes.md') {
        $path = Join-Path $tools "..\packaging\$file"
        Check ((& { . (Join-Path $tools '_common.ps1'); Read-Utf8 $path }).Contains("$name (Brasil)")) "packaging\$file is read with its accents"
        Check (-not [IO.File]::ReadAllText($path, [Text.Encoding]::GetEncoding(28591)).Contains($name)) "packaging\$file in another encoding goes unseen"
    }
    foreach ($script in 'package.ps1', 'package-release.ps1') {
        Check (-not @([IO.File]::ReadAllLines((Join-Path $tools $script)) -match 'Get-Content.*packaging\\').Count) "$script reads what it packs as UTF-8"
    }
    foreach ($name in $cases.Keys) {
        Check ($end[$name].Code -ne -999) "${name}: it never ended"
        if ($name -like 'defect:*') { Check (@(Get-ArchiveProblems $end[$name]).Count -ge 1 -and $end[$name].Entries.Count -gt 3) "$name goes unseen" }
        Check (-not @(Get-ChildItem -LiteralPath $runs[$name].Tree -Recurse -Filter '*.part' -File).Count) "${name}: nothing half written is left"
        Check ([IO.File]::ReadAllText((Join-Path $runs[$name].Tree 'cache\localization\updates\archives\one.bin')).Length -eq 1000) "${name}: the cache is only read"
    }
} catch { $script:failures++; [Console]::WriteLine("  [ptbr-reports] stopped: $($_.Exception.Message) at line $($_.InvocationInfo.ScriptLineNumber)") }
finally { if (Test-Path -LiteralPath $work) { Remove-Item -LiteralPath $work -Recurse -Force -Confirm:$false -ErrorAction SilentlyContinue } }
[Console]::WriteLine("$(if ($script:failures) { 'FAIL' } else { 'PASS' }) ptbr-reports: $($script:checks) checks$(if ($script:failures) { ", $($script:failures) failed" })")
if ($script:failures) { exit 1 }
