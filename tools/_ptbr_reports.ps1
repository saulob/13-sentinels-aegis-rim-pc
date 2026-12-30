# What the groups PtBr* of tools\test.ps1 leave beside validation.log: storage.json and ptbr-reports.zip, a small archive of named reports without a text of the game. Works in Windows PowerShell 5.1 and PowerShell 7.
# Dot-sourced by tools\test.ps1; _validation.ps1 calls these functions and no failure of theirs changes a result.

$script:PtBrZipMost = 5MB
$script:PtBrFileMost = 3MB
$script:PtBrTestNames = 'storage-tests.json', 'ptbr-size-report.json', 'ptbr-size-report.md', 'product-windows.json', 'product-linux.json' # made by the tests, not by ptbr.py
$script:PtBrLinuxNames = 'shared.json', 'storage.json', 'storage-tests.json', 'times.json'
$script:PtBrPrivate = '[A-Za-z]:(\\\\|\\|/)+Users(\\\\|\\|/)|/home/[^/\s"]+/|/mnt/[a-z]/Users/|(?<![\w.+-])[\w.+-]+@[\w-]+(\.[\w-]+)+'

function Get-PtBrPaths([string]$Repo) {
    $cache = Join-Path $Repo 'cache\localization'
    @{ Repo = $Repo; Cache = $cache; Reports = (Join-Path $cache 'pt-BR'); Updates = (Join-Path $cache 'updates'); Names = (Join-Path $Repo 'tools\localization\shared_reports.txt') }
}

# The bytes a file takes on the drive; $null where Windows does not tell.
function Get-AllocatedSize([string]$Path) {
    try {
        if (-not ('Tsr.Drive' -as [type])) {
            Add-Type -Namespace Tsr -Name Drive -MemberDefinition '[DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)] public static extern uint GetCompressedFileSizeW(string name, out uint high);'
        }
        [uint32]$high = 0
        $low = [Tsr.Drive]::GetCompressedFileSizeW($Path, [ref]$high)
        if ($low -eq [uint32]::MaxValue -and [Runtime.InteropServices.Marshal]::GetLastWin32Error()) { return $null }
        return ([int64]$high -shl 32) + $low
    } catch { return $null }
}

# Sizes by folder, without entering a link.
function Measure-PtBrStorage([string]$Cache) {
    $all = [ordered]@{ files = 0; logical = [int64]0; allocated = [int64]0; links = 0; largest = [int64]0; largest_name = '' }
    $kinds = [ordered]@{}
    $waiting = New-Object System.Collections.Generic.Stack[object]
    if (Test-Path -LiteralPath $Cache) { $waiting.Push((Get-Item -LiteralPath $Cache -Force)) }
    while ($waiting.Count) {
        foreach ($item in @(Get-ChildItem -LiteralPath $waiting.Pop().FullName -Force -ErrorAction SilentlyContinue)) {
            if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { $all.links++; continue }
            if ($item.PSIsContainer) { $waiting.Push($item); continue }
            $name = $item.FullName.Substring($Cache.TrimEnd('\').Length + 1)
            $parts = $name.Split('\')
            $kind = if ($parts.Count -gt 2) { "$($parts[0])/$($parts[1])" } else { $parts[0] }
            $taken = Get-AllocatedSize $item.FullName
            if ($null -eq $taken) { $taken = $item.Length }
            $all.files++
            $all.logical += $item.Length
            $all.allocated += $taken
            if ($item.Length -gt $all.largest) { $all.largest = $item.Length; $all.largest_name = $name.Replace('\', '/') }
            $kinds[$kind] = [int64]$(if ($kinds.Contains($kind)) { $kinds[$kind] } else { 0 }) + $item.Length
        }
    }
    $sorted = [ordered]@{}
    foreach ($kind in @($kinds.Keys | Sort-Object)) { $sorted[$kind] = $kinds[$kind] }
    $all.folders = $sorted
    $all.games_folder = Test-Path -LiteralPath (Join-Path $Cache 'games')
    return $all
}

# The packs each version uses; one that several name is counted once in the total.
function Measure-PtBrPacks([string]$Updates) {
    $versions = [ordered]@{}
    $used = @{}
    foreach ($folder in @(Get-ChildItem -LiteralPath $Updates -Directory -ErrorAction SilentlyContinue | Where-Object { $_.Name -match '^CUSA\d{5}-' })) {
        $size = [int64]0
        foreach ($reference in @(Get-ChildItem -LiteralPath $folder.FullName -Filter '*.CPK.json' -File)) {
            try { $name = "$((ConvertFrom-Json ([IO.File]::ReadAllText($reference.FullName))).pack)" } catch { continue }
            $file = Join-Path $Updates "archives\$name.bin"
            if ($name -notmatch '^[\w-]+$' -or -not (Test-Path -LiteralPath $file)) { continue }
            $length = (Get-Item -LiteralPath $file).Length
            $size += $length
            $used[$name] = @{ Size = $length; Count = 1 + $(if ($used.ContainsKey($name)) { $used[$name].Count } else { 0 }) }
        }
        $versions[$folder.Name] = $size
    }
    $once = [int64]0; $saved = [int64]0
    foreach ($one in $used.Values) { $once += $one.Size; $saved += $one.Size * ($one.Count - 1) }
    return [ordered]@{ versions = $versions; packs = $used.Count; bytes = $once; not_kept_twice = $saved }
}

function Get-FreeSpace([string[]]$Drives) {
    $sum = [int64]0
    foreach ($drive in $Drives) { try { $sum += (New-Object IO.DriveInfo($drive)).AvailableFreeSpace } catch { return $null } }
    return $sum
}

function Start-PtBrReports($V, [string]$Repo) {
    $paths = Get-PtBrPaths $Repo
    $drives = @($Repo, [IO.Path]::GetTempPath() | ForEach-Object { [IO.Path]::GetPathRoot([IO.Path]::GetFullPath($_)) } | Where-Object { $_ -match '^[A-Za-z]:' } | Select-Object -Unique)
    $free = Get-FreeSpace $drives
    @{ Paths = $paths; Before = (Measure-PtBrStorage $paths.Cache); Drives = $drives; Free = $free; Least = $free; Sampled = 0.0; Started = [DateTime]::UtcNow; Storage = $null }
}

# Called while the tests run.
function Update-PtBrReports($State, [double]$Now) {
    if ($Now - $State.Sampled -lt 2) { return }
    $State.Sampled = $Now
    $free = Get-FreeSpace $State.Drives
    if ($null -ne $free -and $null -ne $State.Least -and $free -lt $State.Least) { $State.Least = $free }
}

function Read-FreshJson([string]$Path, [DateTime]$Since) {
    if (-not (Test-Path -LiteralPath $Path) -or (Get-Item -LiteralPath $Path).LastWriteTimeUtc -lt $Since) { return $null }
    try { return ConvertFrom-Json ([IO.File]::ReadAllText($Path)) } catch { return $null }
}

function Format-Megabytes($Bytes) { ([double]$Bytes / 1e6).ToString('0.0', [cultureinfo]::InvariantCulture) + ' MB' }

# storage.json of the run, and its lines for validation.log.
function Complete-PtBrStorage($V, $State) {
    $before = $State.Before
    $after = Measure-PtBrStorage $State.Paths.Cache
    $packs = Measure-PtBrPacks $State.Paths.Updates
    $drop = if ($null -ne $State.Free -and $null -ne $State.Least) { [Math]::Max([int64]0, $State.Free - $State.Least) } else { $null }
    $tests = [ordered]@{}
    foreach ($place in @(@{ Name = 'Windows'; Folder = $State.Paths.Reports }, @{ Name = 'Linux'; Folder = (Join-Path $State.Paths.Reports 'linux') })) {
        $tests[$place.Name] = [ordered]@{ tests = (Read-FreshJson (Join-Path $place.Folder 'storage-tests.json') $State.Started); tools = (Read-FreshJson (Join-Path $place.Folder 'storage.json') $State.Started) }
    }
    $State.Storage = [ordered]@{
        format = 1; run = (Split-Path $V.Directory -Leaf); before = $before; after = $after; growth = $after.logical - $before.logical; packs = $packs
        most_free_space_used = $drop; free_space_note = 'an upper limit for temporary files: the build and other programs use the same drives'; platforms = $tests
    }
    [IO.File]::WriteAllText((Join-Path $V.Directory 'storage.json'), (ConvertTo-Json $State.Storage -Depth 10), (New-Object Text.UTF8Encoding($false)))
    "cache\localization before: $(Format-Megabytes $before.logical) in $($before.files) files, $(Format-Megabytes $before.allocated) on the drive"
    "cache\localization after: $(Format-Megabytes $after.logical) in $($after.files) files, $(Format-Megabytes $after.allocated) on the drive, $($after.links) links, the largest $($after.largest_name) $(Format-Megabytes $after.largest)"
    "growth: $(Format-Megabytes ($after.logical - $before.logical))"
    foreach ($kind in $after.folders.Keys) { "  ${kind}: $(Format-Megabytes $after.folders[$kind])" }
    "packs: $($packs.packs), $(Format-Megabytes $packs.bytes); used by several versions and kept once: $(Format-Megabytes $packs.not_kept_twice)"
    foreach ($version in $packs.versions.Keys) { "  ${version}: $(Format-Megabytes $packs.versions[$version])" }
    if ($null -ne $drop) { "free space went down by $(Format-Megabytes $drop) at most while the run lasted ($($State.Storage.free_space_note))" }
    foreach ($name in $tests.Keys) {
        $told = $tests[$name].tests
        if ($told) { "${name}: $(Format-Megabytes $told.read_from_packages) read from packages, $(Format-Megabytes $told.written_to_the_cache) written to packs, $($told.packs_reused) packs used again, $($told.packs_made) made, $($told.refused) writes refused" }
        else { "${name}: no storage test of this run ended" }
        $told = $tests[$name].tools
        if ($told) { "${name} tools: $(Format-Megabytes $told.written) written, $(@($told.counts.PSObject.Properties | ForEach-Object { "$($_.Name) $($_.Value)" }) -join ', ')" }
    }
    "cache\localization\games: $(if ($after.games_folder) { 'still there from older tests; nothing uses it' } else { 'absent, as it should be' })"
}

# What of this run may leave the computer: names, their bytes, and why the others are not there.
function Get-PtBrFiles($V, $State) {
    $files = [ordered]@{}
    $absent = [ordered]@{}
    $add = {
        param([string]$name, [string]$path, [string]$digest, [DateTime]$since)
        if (-not (Test-Path -LiteralPath $path)) { $absent[$name] = 'not made'; return }
        $item = Get-Item -LiteralPath $path
        if ($item.LastWriteTimeUtc -lt $since) { $absent[$name] = 'made by an earlier run'; return }
        if ($item.Length -gt $script:PtBrFileMost) { $absent[$name] = "too large: $($item.Length) bytes"; return }
        $bytes = [IO.File]::ReadAllBytes($path)
        $text = [Text.Encoding]::UTF8.GetString($bytes)
        if ($digest -and (Get-BytesHash $bytes) -ne $digest) { $absent[$name] = 'changed after it was looked through'; return }
        if ($text -match $script:PtBrPrivate) { $absent[$name] = 'names a person or a folder of this computer'; return }
        $files[$name] = $bytes
    }
    $always = [DateTime]::MinValue
    foreach ($name in 'summary.txt', 'summary.json', 'storage.json') { & $add $name (Join-Path $V.Directory $name) '' $always }
    $allowed = @([IO.File]::ReadAllLines($State.Paths.Names) | Where-Object { $_.Trim() -and -not $_.StartsWith('#') } | ForEach-Object { $_.Trim() })
    $shared = Read-FreshJson (Join-Path $State.Paths.Reports 'shared.json') $State.Started
    foreach ($name in $allowed) {
        $shown = "reports/$name"
        if ($name -notmatch '^[\w.-]+(/[\w.-]+)?\.(md|json)$' -or $name -match '\.\.') { $absent[$shown] = 'not a name of a report'; continue }
        if (-not $shared) { $absent[$shown] = 'this run made no list of its reports'; continue }
        $digest = $shared.files.PSObject.Properties[$name]
        if ($digest) { & $add $shown (Join-Path $State.Paths.Reports $name.Replace('/', '\')) "$($digest.Value)" $State.Started; continue }
        $why = $shared.left_out.PSObject.Properties[$name]
        $absent[$shown] = if ($why) { "$($why.Value)" } else { 'not looked through' }
    }
    foreach ($name in $script:PtBrTestNames) { & $add "reports/$name" (Join-Path $State.Paths.Reports $name) '' $State.Started }
    foreach ($name in $script:PtBrLinuxNames) { & $add "linux/$name" (Join-Path $State.Paths.Reports "linux\$name") '' $State.Started }
    $proofs = @(Get-ChildItem -LiteralPath (Join-Path $V.Directory 'suites') -Filter '*ptbr-counterproofs*.log' -ErrorAction SilentlyContinue | ForEach-Object {
        $suite = $_.BaseName
        [IO.File]::ReadAllLines($_.FullName) | Where-Object { $_ -match '^\s*(seen|not seen|FAIL)\b' } | ForEach-Object { "${suite}: $($_.Trim())" } })
    if ($proofs.Count -and ($proofs -join "`n") -notmatch $script:PtBrPrivate) { $files['counterproofs.txt'] = [Text.Encoding]::UTF8.GetBytes(($proofs -join "`n") + "`n") } else { $absent['counterproofs.txt'] = 'no counterproof of this run ended' }
    @{ Files = $files; Absent = $absent; Shared = $shared }
}

function Get-BytesHash([byte[]]$Bytes) {
    $sha = [Security.Cryptography.SHA256]::Create()
    try { return ([BitConverter]::ToString($sha.ComputeHash($Bytes)) -replace '-', '').ToLowerInvariant() } finally { $sha.Dispose() }
}

function Read-ZipText([string]$Path, [string[]]$Names) {
    $found = @{}
    $zip = [IO.Compression.ZipFile]::OpenRead($Path)
    try {
        foreach ($name in $Names) {
            $entry = $zip.GetEntry($name)
            if (-not $entry) { continue }
            $reader = New-Object IO.StreamReader($entry.Open())
            try { $found[$name] = $reader.ReadToEnd() } finally { $reader.Dispose() }
        }
    } finally { $zip.Dispose() }
    return $found
}

# comparison.md: this run beside the last one that left an archive.
function Get-PtBrComparison($V, $Files) {
    $number = [int]((Split-Path $V.Directory -Leaf) -replace '\D', '')
    $earlier = @(Get-ChildItem -LiteralPath (Split-Path $V.Directory -Parent) -Directory -Filter 'run_*' | Where-Object { $_.Name -match '^run_(\d+)$' -and [int]$Matches[1] -lt $number -and (Test-Path -LiteralPath (Join-Path $_.FullName 'ptbr-reports.zip')) } |
        Sort-Object { [int]($_.Name -replace '\D', '') } | Select-Object -Last 1)
    if (-not $earlier.Count) { return @('# Compared with the run before', '', 'No earlier run left an archive.') }
    $old = Read-ZipText (Join-Path $earlier[0].FullName 'ptbr-reports.zip') 'summary.json', 'storage.json'
    $then = ConvertFrom-Json $old['summary.json']
    $now = ConvertFrom-Json ([Text.Encoding]::UTF8.GetString($Files['summary.json']))
    $lines = @("# Compared with $($earlier[0].Name)", '', "Result: $($then.result), now $($now.result). Seconds: $($then.seconds), now $($now.seconds).", '', '| Test | Before | Now | Seconds before | Seconds now |', '| --- | --- | --- | ---: | ---: |')
    $states = @{}
    foreach ($test in $then.tests) { $states["$($test.platform) $($test.name)"] = $test }
    foreach ($test in $now.tests) {
        $was = $states["$($test.platform) $($test.name)"]
        $lines += "| $($test.platform) $($test.name) | $(if ($was) { $was.state } else { 'absent' }) | $($test.state) | $(if ($was) { $was.seconds }) | $($test.seconds) |"
    }
    if ($old.ContainsKey('storage.json') -and $Files.Contains('storage.json')) {
        $size = (ConvertFrom-Json $old['storage.json']).after.logical
        $lines += '', "cache\localization: $(Format-Megabytes $size), now $(Format-Megabytes (ConvertFrom-Json ([Text.Encoding]::UTF8.GetString($Files['storage.json']))).after.logical)."
    }
    return $lines
}

# Which versions this run itself proved something of, from the "what 2/9: version, version" notes of its tests. The tests never
# start the game, so none is told as executed.
function Get-PtBrVersions($V) {
    $inspected = New-Object System.Collections.Generic.SortedSet[string]
    $applied = New-Object System.Collections.Generic.SortedSet[string]
    $evidence = @(foreach ($unit in $V.Units) {
        foreach ($note in $unit.Notes) {
            if ("$note" -cnotmatch '^note: (\D+) (\d+/\d+): (CUSA\d{5}-\d\.\d\d(, CUSA\d{5}-\d\.\d\d)*)$') { continue }
            $what = $Matches[1]; $count = $Matches[2]
            foreach ($version in $Matches[3] -split ', ') { [void]$inspected.Add($version); if ($what -ceq 'Title in Brazilian Portuguese') { [void]$applied.Add($version) } }
            "$($unit.Platform) $($unit.Name): $what $count"
        }
    })
    [ordered]@{ inspected = @($inspected); applied = @($applied); executed = @(); executed_note = 'no test starts the game'; evidence = $evidence }
}

function New-ZipBytes($Files) {
    $memory = New-Object IO.MemoryStream
    $zip = New-Object IO.Compression.ZipArchive($memory, [IO.Compression.ZipArchiveMode]::Create, $true)
    try {
        foreach ($name in $Files.Keys) {
            $stream = $zip.CreateEntry($name, [IO.Compression.CompressionLevel]::Optimal).Open()
            try { $stream.Write($Files[$name], 0, $Files[$name].Length) } finally { $stream.Dispose() }
        }
    } finally { $zip.Dispose() }
    return , $memory.ToArray()
}

# Returns the path of the archive. The caller keeps the result of the run whatever happens here.
function Complete-PtBrArchive($V, $State) {
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    $utf8 = New-Object Text.UTF8Encoding($false)
    $held = Get-PtBrFiles $V $State
    try { $held.Files['comparison.md'] = $utf8.GetBytes((@(Get-PtBrComparison $V $held.Files) -join "`n") + "`n") } catch { $held.Absent['comparison.md'] = "the run before could not be read: $($_.Exception.GetType().Name)" }
    while ($true) {
        $sizes = [ordered]@{}
        foreach ($name in $held.Files.Keys) { if ($name -ne 'manifest.json') { $sizes[$name] = $held.Files[$name].Length } }
        $manifest = [ordered]@{
            format = 1; run = (Split-Path $V.Directory -Leaf); started = $State.Started.ToString('yyyy-MM-ddTHH:mm:ssZ'); command = (Protect-ValidationText $V.Info['Command']); commit = $V.Info['Commit']
            corpus = $(if ($held.Shared) { $held.Shared.corpus } else { $null }); versions_read = @(if ($held.Shared) { $held.Shared.builds })
            corpus_note = $(if ($held.Shared) { 'from the reports made by this run' } else { 'no step of this run makes the reports of the texts, which is where corpus and versions_read come from; versions has what its tests proved' })
            versions = (Get-PtBrVersions $V); most_bytes = $script:PtBrZipMost; files = $sizes; absent = $held.Absent
        }
        $held.Files['manifest.json'] = $utf8.GetBytes((ConvertTo-Json $manifest -Depth 6) + "`n")
        $bytes = New-ZipBytes $held.Files
        if ($bytes.Length -le $script:PtBrZipMost) { break }
        $largest = @($sizes.Keys | Where-Object { $_ -notlike 'summary.*' } | Sort-Object { $sizes[$_] } | Select-Object -Last 1)
        if (-not $largest.Count) { throw 'the summaries alone are larger than the archive may be' }
        $held.Files.Remove($largest[0])
        $held.Absent[$largest[0]] = "left out for the limit of $($script:PtBrZipMost) bytes"
    }
    $path = Join-Path $V.Directory 'ptbr-reports.zip'
    [IO.File]::WriteAllBytes("$path.part", $bytes)
    [IO.File]::Move("$path.part", $path)
    return $path
}
