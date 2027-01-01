# The local record of a release (build\release\package-manifest-v<version>.json), its notes and the maintainer's report, and
# the check of finished packages without building. Dot-sourced by tools\package-release.ps1. Nothing of the record is
# distributed: it names folders and tools of this computer. Works in Windows PowerShell 5.1 and PowerShell 7.

# The lines tools\package.ps1 and tools/package-linux.sh write: kind, permissions, size, SHA-256 or text, path or name.
function Read-PackageRecord([string]$File) {
    $record = @{ Name = ''; Size = 0L; Sha256 = ''; Runtime = ''; Made = ''; Files = @{}; Origins = @{}; Tools = [ordered]@{} }
    foreach ($line in [IO.File]::ReadAllLines($File)) {
        $part = $line.Split("`t")
        if ($part.Count -ne 5) { throw "$(Split-Path $File -Leaf) has a line that cannot be read: $line" }
        switch ($part[0]) {
            'package' { $record.Size, $record.Sha256, $record.Name = [long]$part[2], $part[3], $part[4] }
            'runtime' { $record.Runtime = $part[3] }
            'file' { $record.Files[$part[4]] = @{ link = ''; mode = $part[1]; size = [long]$part[2]; sha256 = $part[3] } }
            'link' { $record.Files[$part[4]] = @{ link = $part[3]; mode = ''; size = 0L; sha256 = '' } }
            'origin' { $record.Origins[$part[4]] = $part[3] }
            'tool' { $record.Tools[$part[4]] = $part[3] }
            default { throw "$(Split-Path $File -Leaf) has a line of an unknown kind: $($part[0])" }
        }
    }
    return $record
}

# A manifest is JSON read back: a link has no size and a file no link, and a damaged one can miss anything.
function Get-JsonField($Object, [string]$Name) {
    if ($null -ne $Object) { $found = $Object.PSObject.Properties[$Name]; if ($found) { return $found.Value } }
}
function Get-JsonItems($Object, [string]$Name) { @(Get-JsonField $Object $Name | Where-Object { $null -ne $_ }) }

$script:UnrecordedOrigin = 'not recorded: -LinuxOnly reads the Windows ZIP and makes nothing of it'

# For a package that was not made again: the origins a manifest recorded for this very file, and no others.
function Restore-RecordOrigins($Record, $Manifest) {
    $told = @(Get-JsonItems $Manifest 'packages' | Where-Object { (Get-JsonField $_ 'name') -ceq $Record.Name -and (Get-JsonField $_ 'sha256') -ceq $Record.Sha256 })
    $known = @{}
    $Record.Made = 'read from the finished file; commit and sources of this manifest are not its own'
    if ($told.Count -eq 1) {
        foreach ($file in Get-JsonItems $told[0] 'files') { $path, $origin = (Get-JsonField $file 'path'), (Get-JsonField $file 'origin'); if ($path -and $origin) { $known[$path] = $origin } }
        $tools = Get-JsonField $told[0] 'tools'
        if ($tools) { foreach ($tool in @($tools.PSObject.Properties)) { $Record.Tools[$tool.Name] = $tool.Value } }
        $made = Get-JsonField $told[0] 'made'
        $Record.Made = if ($made) { $made } else { "recorded $(Get-JsonField $Manifest 'recorded'), commit $(Get-JsonField $Manifest 'commit')" }
    }
    foreach ($path in @($Record.Files.Keys)) {
        if (-not $Record.Files[$path].link) { $Record.Origins[$path] = if ($known[$path]) { $known[$path] } else { $script:UnrecordedOrigin } }
    }
}

# Why a record does not vouch for this package; nothing when it does.
function Get-RecordProblems($Record, [string]$Name, [string]$Sha256, [string]$Runtime) {
    if ($Record.Name -cne $Name -or $Record.Sha256 -cne $Sha256) { "the record is of $($Record.Name) $($Record.Sha256), not of $Name $Sha256" }
    if (-not $Record.Files.Count) { "no file of $Name is recorded" }
    if ($Record.Runtime -cne $Runtime) { "$Name has the runtime '$($Record.Runtime)', the pinned one is '$Runtime'" }
    foreach ($path in @($Record.Files.Keys | Sort-Object)) { if (-not $Record.Files[$path].link -and -not $Record.Origins[$path]) { "no origin is known for $path in $Name" } }
    foreach ($path in @($Record.Origins.Keys | Sort-Object)) { if (-not $Record.Files.ContainsKey($path)) { "$path has an origin and is not in $Name" } }
}

function New-PackageManifest([string]$Version, [object[]]$Records, [hashtable]$Facts) {
    $packages = foreach ($record in $Records) {
        [string[]]$paths = $record.Files.Keys
        [Array]::Sort($paths, [StringComparer]::Ordinal)
        $files = foreach ($path in $paths) {
            $file = $record.Files[$path]
            if ($file.link) { [ordered]@{ path = $path; link = $file.link } }
            else { [ordered]@{ path = $path; size = $file.size; mode = $file.mode; sha256 = $file.sha256; origin = $record.Origins[$path] } }
        }
        $package = [ordered]@{ name = $record.Name; size = $record.Size; sha256 = $record.Sha256; tools = $record.Tools; files = @($files) }
        if ($record.Made) { $package.made = $record.Made }
        $package
    }
    $sources = [ordered]@{}
    [string[]]$paths = $Facts.Sources.Keys
    [Array]::Sort($paths, [StringComparer]::Ordinal)
    foreach ($path in $paths) { $sources[$path] = $Facts.Sources[$path].Hash }
    return [ordered]@{
        format = 1; version = $Version; recorded = $Facts.Recorded; made = $Facts.Made; commit = $Facts.Commit; local_changes = @($Facts.Changes)
        runtime = $Facts.Runtime; packages = @($packages); sources = $sources
    }
}

# What is in the finished packages and not what was recorded of them, or the other way round.
function Get-ManifestProblems($Manifest, [string]$Version, [object[]]$Records, [string]$Runtime) {
    if ((Get-JsonField $Manifest 'format') -ne 1 -or (Get-JsonField $Manifest 'version') -cne $Version) { "the manifest is not of version $Version"; return }
    $pinned = Get-JsonField (Get-JsonField $Manifest 'runtime') 'sha256'
    if ($pinned -cne $Runtime) { "the manifest names the runtime '$pinned', the pinned one is '$Runtime'" }
    $packages = @(Get-JsonItems $Manifest 'packages')
    if ($packages.Count -ne $Records.Count) { "the manifest lists $($packages.Count) packages, not $($Records.Count)" }
    foreach ($record in $Records) {
        $told = @($packages | Where-Object { (Get-JsonField $_ 'name') -ceq $record.Name })
        if ($told.Count -ne 1) { "the manifest does not list $($record.Name)"; continue }
        $sum = Get-JsonField $told[0] 'sha256'
        if ($sum -cne $record.Sha256 -or "$(Get-JsonField $told[0] 'size')" -cne "$($record.Size)") { "$($record.Name) is not the recorded file (SHA-256 $sum)" }
        $seen = @{}
        foreach ($file in Get-JsonItems $told[0] 'files') {
            $path, $link = "$(Get-JsonField $file 'path')", "$(Get-JsonField $file 'link')"
            if (-not $path) { "the manifest has a file without a path in $($record.Name)"; continue }
            $seen[$path] = $true
            $is = $record.Files[$path]
            if (-not $is) { "missing in $($record.Name): $path"; continue }
            $same = $is.link -ceq $link
            if ($same -and -not $link) { $same = $is.sha256 -ceq "$(Get-JsonField $file 'sha256')" -and "$($is.size)" -ceq "$(Get-JsonField $file 'size')" -and $is.mode -ceq "$(Get-JsonField $file 'mode')" }
            if (-not $same) { "changed in $($record.Name): $path" }
            if (-not $link -and -not (Get-JsonField $file 'origin')) { "the manifest has no origin for $path in $($record.Name)" }
        }
        foreach ($path in @($record.Files.Keys | Sort-Object)) { if (-not $seen[$path]) { "not recorded, in $($record.Name): $path" } }
    }
}

function Read-PackageManifest([string]$File) {
    try { $manifest = [IO.File]::ReadAllText($File) | ConvertFrom-Json } catch { throw "$(Split-Path $File -Leaf) cannot be read: $($_.Exception.Message)" }
    if (-not $manifest) { throw "$(Split-Path $File -Leaf) is empty" }
    return $manifest
}

# A reader never finds half a file under its name.
function Write-Whole([string]$File, [string]$Text) {
    [void][IO.Directory]::CreateDirectory((Split-Path $File))
    [IO.File]::WriteAllText("$File.new", ($Text -replace "\r?\n", "`n"), (New-Object Text.UTF8Encoding $false))
    Move-Item -LiteralPath "$File.new" -Destination $File -Force
}

# --- the release notes

function Get-ReleaseNotes([string]$Template, [string]$Version, [string]$ZipSha256, [string]$ImageSha256) {
    $Template.Replace('@VERSION@', $Version).Replace('@WINDOWS_ZIP_SHA256@', $ZipSha256).Replace('@LINUX_APPIMAGE_SHA256@', $ImageSha256) -replace "\r?\n", "`n"
}

# The notes name the two packages players download, each once, with its SHA-256 and the report of that very SHA-256.
function Get-NotesProblems([string]$Notes, [Collections.IDictionary]$Hashes) {
    if ($Notes -match '@[A-Z_0-9]+@') { "unreplaced placeholder $($Matches[0])" }
    if ($Notes -cmatch '\bPENDING\b') { 'PENDING is published as a result' }
    $rows = @($Notes -split "`r?`n" | Where-Object { $_ -match '^\|.*(\b[0-9a-f]{64}\b|virustotal\.com)' })
    if ($rows.Count -ne $Hashes.Count) { "$($rows.Count) files have a SHA-256 or a report, not $($Hashes.Count)" }
    foreach ($name in $Hashes.Keys) {
        $sum = $Hashes[$name]
        $wanted = '^\| `' + [regex]::Escape($name) + '` \| `' + $sum + '` \| \[View report\]\(https://www\.virustotal\.com/gui/file/' + $sum + '\) \|$'
        if (@($rows -cmatch $wanted).Count -ne 1) { "no row with the SHA-256 of $name and its report" }
    }
    $links = [regex]::Matches($Notes, '(?i)virustotal\.com/[^\s)]*').Count
    if ($links -ne $Hashes.Count) { "$links links to reports, not $($Hashes.Count)" }
    if ($Notes -match '(?i)\b(no detections|0 detections|clean on virustotal|virus[- ]free|0/\d+)\b') { "a result is claimed: $($Matches[0])" }
}

# --- the maintainer's report

function Get-MaintainerReport([hashtable]$Facts) {
    "13 Sentinels: Aegis Rim PC Port $($Facts.Version) - maintainer's report (local, not for publication)"
    "Written:  $($Facts.Recorded)"
    "Commit:   $($Facts.Commit)$(if ($Facts.Changes.Count) { " with $($Facts.Changes.Count) local change(s)" })"
    ''
    'Packages'
    foreach ($name in $Facts.Hashes.Keys) { "  $name`n    SHA-256 $($Facts.Hashes[$name])" }
    "  Manifest: $($Facts.Manifest)"
    "  Made:     $($Facts.Made)"
    ''
    'Programs in the ZIP (checked here, not scanned on their own)'
    foreach ($name in $Facts.Programs.Keys) { "  $name SHA-256 $($Facts.Programs[$name])" }
    ''
    'Runtime of the AppImage'
    "  SHA-256 $($Facts.Runtime.sha256), tag $($Facts.Runtime.tag), commit $($Facts.Runtime.commit)"
    "  Build manifest: $(if ($Facts.Runtime.manifest_sha256) { "SHA-256 $($Facts.Runtime.manifest_sha256)" } else { 'none found; the runtime counts by its pinned SHA-256' })"
    ''
    'Checked in this run'
    foreach ($line in $Facts.Checked) { "  $line" }
    ''
    'Automated tests'
    foreach ($line in $Facts.Tests) { "  $line" }
    ''
    'Left for the maintainer before publishing'
    '  Scan both packages and open both links of the release notes. The scripts send nothing and know no result.'
    '  A detection is open until its investigation ended and was written down (docs\RELEASE_SECURITY.md).'
}

# The pins of the runtime and the SHA-256 of its build manifest.
function Get-RuntimeFacts([string]$Root, [string]$Manifest) {
    $pins = @{}
    foreach ($line in [IO.File]::ReadAllLines((Join-Path $Root 'patches\appimage-runtime\baseline.env'))) { if ($line -match '^([A-Z0-9_]+)=(\S+)\s*$') { $pins[$Matches[1]] = $Matches[2] } }
    $sum = if ($Manifest) { (Get-FileHash -LiteralPath $Manifest -Algorithm SHA256).Hash.ToLowerInvariant() } else { '' }
    [ordered]@{ source = $pins.RUNTIME_REPO; tag = $pins.RUNTIME_TAG; commit = $pins.RUNTIME_COMMIT; sha256 = $pins.RUNTIME_SHA256; manifest_sha256 = $sum }
}
