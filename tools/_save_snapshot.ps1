# A copy of the player's save for the tests of one run, in a folder only that run made. The original is only read.

$script:SaveSnapshotFiles = 'SAVEDATA00\ROBO13.DAT', 'SAVEDATA00.sce_sys\param.bin', 'SAVEDATA00.sce_sys\icon0.png'

# One line per file: name, size, time of the last write and content, or that it is not there.
function Get-SaveState([string]$Folder) {
    foreach ($name in $script:SaveSnapshotFiles) {
        $file = Join-Path $Folder $name
        if (-not (Test-Path -LiteralPath $file -PathType Leaf)) { "$name|absent"; continue }
        $time = (Get-Item -LiteralPath $file -Force).LastWriteTimeUtc.Ticks
        "$name|$(Get-FileLength $file)|$((Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash)|$time"
    }
}

# Of the file itself: a link has no length of its own.
function Get-FileLength([string]$File) {
    $stream = [IO.File]::Open($File, 'Open', 'Read', 'ReadWrite')
    try { return $stream.Length } finally { $stream.Dispose() }
}

# What the copy has to equal: everything but the times.
function Get-SaveContent([string]$Folder) {
    # An absent file has two fields, and strict mode refuses a slice past them.
    Get-SaveState $Folder | ForEach-Object { @($_ -split '\|' | Select-Object -First 3) -join '|' }
}

# The game's save begins with its magic at 4 and its own length at 12.
function Test-SaveWhole([string]$File) {
    $head = New-Object byte[] 16
    $stream = [IO.File]::Open($File, 'Open', 'Read', 'ReadWrite')
    try { $read = $stream.Read($head, 0, 16); $length = $stream.Length } finally { $stream.Dispose() }
    return $read -eq 16 -and [Text.Encoding]::ASCII.GetString($head, 4, 4) -eq 'ROSD' -and [BitConverter]::ToUInt32($head, 12) -eq $length
}

# Deletes a tree without following a link in it: the link goes, what it leads to stays.
function Remove-Tree([string]$Folder) {
    foreach ($item in Get-ChildItem -LiteralPath $Folder -Force) {
        if ($item.PSIsContainer -and $item.Attributes -band [IO.FileAttributes]::ReparsePoint) { [IO.Directory]::Delete($item.FullName, $false) }
        elseif ($item.PSIsContainer) { Remove-Tree $item.FullName }
        else {
            if ($item.IsReadOnly) { $item.IsReadOnly = $false }
            [IO.File]::Delete($item.FullName)
        }
    }
    [IO.Directory]::Delete($Folder, $false)
}

# A copy is a folder save-<id> and a file save-<id>.owner beside it, which names the process it was made for.
function Remove-SaveSnapshot([string]$Folder) {
    if (-not $Folder -or (Split-Path $Folder -Leaf) -notmatch '^save-[0-9a-f]{32}$') { return }
    if (Test-Path -LiteralPath $Folder -PathType Container) {
        $item = Get-Item -LiteralPath $Folder -Force
        if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { return }
        Remove-Tree $Folder
    }
    if (Test-Path -LiteralPath "$Folder.owner" -PathType Leaf) { [IO.File]::Delete("$Folder.owner") }
}

function Get-ProcessMark($Process) { "$($Process.Id) $($Process.StartTime.ToUniversalTime().Ticks)" }

# Whether the process a copy was made for still runs. A process id is used again, but not with the same start.
function Test-OwnerRuns([string]$Mark) {
    $id = 0
    if (-not [int]::TryParse(($Mark -split ' ')[0], [ref]$id)) { return $false }
    $process = Get-Process -Id $id -ErrorAction SilentlyContinue
    if (-not $process) { return $false }
    try { return (Get-ProcessMark $process) -eq $Mark.Trim() } catch { return $true } # it runs and does not say since when
}

# Removes what runs that were ended from outside left behind, and nothing of a run that goes on. A copy without an owner is
# one of an earlier version, or lost it: it goes after a day. Returns how many were removed.
function Remove-AbandonedSnapshots([string]$Parent) {
    $removed = 0
    if (-not (Test-Path -LiteralPath $Parent -PathType Container)) { return 0 }
    $names = @(Get-ChildItem -LiteralPath $Parent -Force | ForEach-Object { $_.Name -replace '\.owner$', '' } | Where-Object { $_ -match '^save-[0-9a-f]{32}$' } | Select-Object -Unique)
    foreach ($name in $names) {
        $folder = Join-Path $Parent $name
        $owner = "$folder.owner"
        try {
            if (Test-Path -LiteralPath $owner -PathType Leaf) { if (Test-OwnerRuns ([IO.File]::ReadAllText($owner))) { continue } }
            elseif ((Get-Item -LiteralPath $folder -Force).CreationTimeUtc -gt [DateTime]::UtcNow.AddDays(-1)) { continue }
            Remove-SaveSnapshot $folder
            if (-not (Test-Path -LiteralPath $folder)) { $removed++ }
        } catch [IO.IOException], [UnauthorizedAccessException] { continue } # in use, or another run is removing it
    }
    return $removed
}

# Status: copied, absent, empty, incomplete, changed, mismatch, cancelled or failed. Only 'copied' leaves a folder.
# $Between runs after the files were copied and before they are compared.
function New-SaveSnapshot([string]$Source, [string]$Parent, [scriptblock]$Between = $null) {
    $ErrorActionPreference = 'Stop'
    $snapshot = [pscustomobject]@{ Status = 'failed'; Source = $Source; Folder = $null; State = @() }
    $data = Join-Path $Source $script:SaveSnapshotFiles[0]
    try {
        if (-not (Test-Path -LiteralPath $data -PathType Leaf)) { $snapshot.Status = 'absent'; return $snapshot }
        if ((Get-FileLength $data) -eq 0) { $snapshot.Status = 'empty'; return $snapshot }
        if (-not (Test-SaveWhole $data)) { $snapshot.Status = 'incomplete'; return $snapshot }
        $snapshot.State = @(Get-SaveState $Source)
        $snapshot.Folder = Join-Path $Parent ('save-' + [guid]::NewGuid().ToString('n'))
        [void][IO.Directory]::CreateDirectory($Parent)
        [IO.File]::WriteAllText("$($snapshot.Folder).owner", (Get-ProcessMark (Get-Process -Id $PID)))
        foreach ($name in $script:SaveSnapshotFiles) {
            $from = Join-Path $Source $name
            if (-not (Test-Path -LiteralPath $from -PathType Leaf)) { continue }
            $to = Join-Path $snapshot.Folder $name
            [void][IO.Directory]::CreateDirectory((Split-Path $to -Parent))
            Copy-Item -LiteralPath $from -Destination $to
        }
        if ($Between) { & $Between $snapshot.Folder | Out-Null }
        if ((@(Get-SaveState $Source) -join "`n") -ne ($snapshot.State -join "`n")) { $snapshot.Status = 'changed' }
        elseif ((@(Get-SaveContent $snapshot.Folder) -join "`n") -ne (@(Get-SaveContent $Source) -join "`n")) { $snapshot.Status = 'mismatch' }
        else { $snapshot.Status = 'copied' }
    } catch [OperationCanceledException] {
        $snapshot.Status = 'cancelled'
    } catch {
        $snapshot.Status = 'failed'
    } finally {
        # Also reached when the run is stopped while copying.
        if ($snapshot.Status -ne 'copied') { Remove-SaveSnapshot $snapshot.Folder }
    }
    return $snapshot
}

# Removes the copy and says whether the original still is what it was.
function Complete-SaveSnapshot($Snapshot) {
    if (-not $Snapshot -or $Snapshot.Status -ne 'copied') { return $true }
    Remove-SaveSnapshot $Snapshot.Folder
    return (@(Get-SaveState $Snapshot.Source) -join "`n") -eq ($Snapshot.State -join "`n")
}
