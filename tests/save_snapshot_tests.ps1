# The runner's copy of a save, on made-up saves in a folder of this test.
. (Join-Path $PSScriptRoot '..\tools\_save_snapshot.ps1')

function New-MadeSave([string]$Folder, [int]$Size = 4096, [switch]$NoMetadata, [int]$Stored = -1) {
    $bytes = New-Object byte[] $Size
    for ($i = 16; $i -lt $Size; $i++) { $bytes[$i] = ($i * 7) % 251 }
    if ($Size -ge 16) {
        [Text.Encoding]::ASCII.GetBytes('ROSD').CopyTo($bytes, 4)
        [BitConverter]::GetBytes([uint32]$(if ($Stored -ge 0) { $Stored } else { $Size })).CopyTo($bytes, 12)
    }
    [void][IO.Directory]::CreateDirectory((Join-Path $Folder 'SAVEDATA00'))
    [IO.File]::WriteAllBytes((Join-Path $Folder 'SAVEDATA00\ROBO13.DAT'), $bytes)
    if ($NoMetadata) { return }
    [void][IO.Directory]::CreateDirectory((Join-Path $Folder 'SAVEDATA00.sce_sys'))
    [IO.File]::WriteAllBytes((Join-Path $Folder 'SAVEDATA00.sce_sys\param.bin'), [byte[]](1..200))
    [IO.File]::WriteAllBytes((Join-Path $Folder 'SAVEDATA00.sce_sys\icon0.png'), [byte[]](3..250))
}

function Invoke-SaveSnapshotTests {
    $work = Join-Path $root ('build\test-save-snapshot\run-' + [guid]::NewGuid().ToString('n'))
    $copies = Join-Path $work 'copies'
    [void][IO.Directory]::CreateDirectory($copies)
    $failed = New-Object Collections.Generic.List[string]
    $checks = 0
    $check = {
        param([bool]$Holds, [string]$What)
        Set-Variable -Name checks -Value ($checks + 1) -Scope 1
        if (-not $Holds) { $failed.Add($What) }
    }
    $notes_long = ''
    $left = {
        $folders = @(Get-ChildItem -LiteralPath $copies -Force -Directory | ForEach-Object { $_.Name })
        $owners = @(Get-ChildItem -LiteralPath $copies -Force -File | ForEach-Object { $_.Name -replace '\.owner$', '' })
        if (@(Compare-Object $folders $owners).Count) { -1 } else { $folders.Count } # each copy has its owner, and no owner is left alone
    }
    try {
        $title = Join-Path $work 'user\1\CUSA19610'
        $other = Join-Path $work 'user\1\CUSA19620'
        New-MadeSave $title
        New-MadeSave $other -Size 2048
        $before = @(Get-SaveState $title) -join "`n"

        $made = New-SaveSnapshot $title $copies
        & $check ($made.Status -eq 'copied') 'a whole save is copied'
        & $check ((@(Get-SaveContent $made.Folder) -join "`n") -eq (@(Get-SaveContent $title) -join "`n")) 'data, metadata and picture are equal'
        & $check (@(Get-ChildItem -LiteralPath $made.Folder -Recurse -File).Count -eq 3) 'nothing of another title is copied'
        [IO.File]::WriteAllBytes((Join-Path $made.Folder 'SAVEDATA00\ROBO13.DAT'), [byte[]](1, 2, 3))
        Remove-Item -LiteralPath (Join-Path $made.Folder 'SAVEDATA00.sce_sys\param.bin')
        & $check ((@(Get-SaveState $title) -join "`n") -eq $before) 'writing and deleting in the copy leaves the original'
        & $check ((Complete-SaveSnapshot $made) -and -not (Test-Path -LiteralPath $made.Folder)) 'the copy is removed and the original confirmed'

        & $check ((New-SaveSnapshot (Join-Path $work 'nowhere') $copies).Status -eq 'absent') 'no save'
        $empty = Join-Path $work 'empty'; New-MadeSave $empty -Size 0
        & $check ((New-SaveSnapshot $empty $copies).Status -eq 'empty') 'an empty save'
        $short = Join-Path $work 'short'; New-MadeSave $short -Stored 8192
        & $check ((New-SaveSnapshot $short $copies).Status -eq 'incomplete') 'an incomplete save'
        & $check ((& $left) -eq 0) 'a refused save leaves no folder'

        $bare = Join-Path $work 'bare'; New-MadeSave $bare -NoMetadata
        $made = New-SaveSnapshot $bare $copies
        & $check ($made.Status -eq 'copied' -and -not (Test-Path -LiteralPath (Join-Path $made.Folder 'SAVEDATA00.sce_sys'))) 'a save without metadata'
        [void](Complete-SaveSnapshot $made)

        $accented = Join-Path $work ('salva' + [char]0xE7 + [char]0xE3 + 'o ' + [char]0x30BB + [char]0x30FC + [char]0x30D6)
        New-MadeSave $accented
        $made = New-SaveSnapshot $accented $copies
        & $check ($made.Status -eq 'copied' -and (Complete-SaveSnapshot $made)) 'a path with other letters'
        if ($PSVersionTable.PSEdition -eq 'Core') {
            $deep = Join-Path $work (('a' * 100) + '\' + ('b' * 100) + '\' + ('c' * 100))
            New-MadeSave $deep
            $made = New-SaveSnapshot $deep $copies
            & $check ($made.Status -eq 'copied' -and (Complete-SaveSnapshot $made)) 'a long path'
            # Lengths of the longest file name, on both sides of what Windows once took.
            $below = '\SAVEDATA00.sce_sys\param.bin'.Length
            foreach ($length in 259, 260, 261, 320, 600) {
                $long = Join-Path $work "l$length"
                while (($more = $length - $below - $long.Length) -gt 0) { $long += '\' + ('d' * $(if ($more -gt 102) { 100 } else { $more - 1 })) }
                & $check ((Join-Path $long 'SAVEDATA00.sce_sys\param.bin').Length -eq $length) "a path of $length characters is made"
                New-MadeSave $long
                $long_before = @(Get-SaveState $long) -join "`n"
                $made = New-SaveSnapshot $long $copies
                & $check ($made.Status -eq 'copied' -and @(Get-SaveContent $made.Folder | Where-Object { $_ -match 'absent' }).Count -eq 0) "a save at $length characters"
                & $check ((Complete-SaveSnapshot $made) -and (& $left) -eq 0 -and (@(Get-SaveState $long) -join "`n") -eq $long_before) "its copy is removed at $length characters"
            }
        } else { $notes_long = 'not covered: paths past 259 characters need PowerShell 7 here; tsr-savedata-tests covers them' }

        $locked = @(Get-ChildItem -LiteralPath $other -Recurse -File)
        foreach ($file in $locked) { $file.IsReadOnly = $true }
        $made = New-SaveSnapshot $other $copies
        & $check ($made.Status -eq 'copied') 'a read-only save'
        & $check ((Complete-SaveSnapshot $made) -and (& $left) -eq 0) 'its read-only copy is removed'
        foreach ($file in $locked) { $file.IsReadOnly = $false }

        $held = [IO.File]::Open((Join-Path $title 'SAVEDATA00.sce_sys\param.bin'), 'Open', 'Read', 'None')
        try { $made = New-SaveSnapshot $title $copies } finally { $held.Dispose() }
        if ([IO.Path]::DirectorySeparatorChar -eq '\') { & $check ($made.Status -eq 'failed' -and (& $left) -eq 0) 'a file that cannot be copied' }

        $changing = Join-Path $work 'changing'; New-MadeSave $changing
        $made = New-SaveSnapshot $changing $copies { New-MadeSave $changing -Size 8192 }
        & $check ($made.Status -eq 'changed' -and (& $left) -eq 0) 'a save that changes while it is copied'
        $made = New-SaveSnapshot $title $copies { param($Folder) [IO.File]::WriteAllBytes((Join-Path $Folder 'SAVEDATA00\ROBO13.DAT'), [byte[]](0)) }
        & $check ($made.Status -eq 'mismatch' -and (& $left) -eq 0) 'a partial copy'
        $made = New-SaveSnapshot $title $copies { throw [OperationCanceledException]::new() }
        & $check ($made.Status -eq 'cancelled' -and (& $left) -eq 0) 'cancelled while copying'

        # Two runs at once have folders of their own, and ending one leaves the other.
        $script:inner = $null
        $outer = New-SaveSnapshot $title $copies { $script:inner = New-SaveSnapshot $title $copies }
        & $check ($outer.Status -eq 'copied' -and $script:inner.Status -eq 'copied' -and $outer.Folder -ne $script:inner.Folder) 'two copies at once'
        [void](Complete-SaveSnapshot $outer)
        & $check ((Test-Path -LiteralPath $script:inner.Folder) -and (& $left) -eq 1) 'one ends without the other'
        # A junction to the save is read through; one inside a copy is removed without what it leads to.
        if ([IO.Path]::DirectorySeparatorChar -eq '\') {
            $linked = Join-Path $work 'linked'
            [void](New-Item -ItemType Junction -Path $linked -Value $title)
            $made = New-SaveSnapshot $linked $copies
            & $check ($made.Status -eq 'copied') 'a save behind a junction'
            [void](New-Item -ItemType Junction -Path (Join-Path $made.Folder 'into') -Value $title)
            & $check ((Complete-SaveSnapshot $made) -and -not (Test-Path -LiteralPath $made.Folder)) 'a copy with a junction in it is removed'
            & $check ((@(Get-SaveState $title) -join "`n") -eq $before) 'and the folder the junction leads to stays whole'
            $pretended = Join-Path $copies ('save-' + ('a' * 32))
            [void](New-Item -ItemType Junction -Path $pretended -Value $title)
            Remove-SaveSnapshot $pretended
            & $check ((@(Get-SaveState $title) -join "`n") -eq $before) 'a junction with the name of a copy is not followed'
            [IO.Directory]::Delete($pretended, $false)
        }

        # What a run left that was ended from outside: only copies whose process is gone.
        $mark = Get-ProcessMark (Get-Process -Id $PID)
        $gone = Join-Path $copies ('save-' + ('b' * 32))
        New-MadeSave $gone
        [IO.File]::WriteAllText("$gone.owner", "$PID 1") # this number, another start
        $lost = Join-Path $copies ('save-' + ('c' * 32))
        New-MadeSave $lost
        $aged = Join-Path $copies ('save-' + ('d' * 32))
        New-MadeSave $aged
        (Get-Item -LiteralPath $aged).CreationTimeUtc = [DateTime]::UtcNow.AddDays(-2)
        $orphan = Join-Path $copies ('save-' + ('e' * 32) + '.owner')
        [IO.File]::WriteAllText($orphan, 'nothing of a process')
        $foreign = Join-Path $copies 'saves of mine'
        New-MadeSave $foreign
        & $check ((Test-OwnerRuns $mark) -and -not (Test-OwnerRuns "$PID 1") -and -not (Test-OwnerRuns 'x')) 'the owner of a copy is told by number and start'
        & $check ((Remove-AbandonedSnapshots $copies) -eq 3) 'abandoned copies are removed'
        & $check (-not (Test-Path -LiteralPath $gone) -and -not (Test-Path -LiteralPath "$gone.owner") -and -not (Test-Path -LiteralPath $aged) -and -not (Test-Path -LiteralPath $orphan)) 'with their owner files'
        & $check ((Test-Path -LiteralPath $script:inner.Folder) -and (Test-Path -LiteralPath $lost)) 'a copy in use and a young one without an owner stay'
        & $check (Test-Path -LiteralPath (Join-Path $foreign 'SAVEDATA00\ROBO13.DAT')) 'a folder of another name is never touched'
        & $check ((Remove-AbandonedSnapshots (Join-Path $work 'nowhere')) -eq 0) 'no folder of copies yet'
        Remove-SaveSnapshot $lost
        # The same from a process that is ended while it holds a copy.
        $script = "`$ErrorActionPreference='Stop'; . '$(Join-Path $root 'tools\_save_snapshot.ps1')'; `$made = New-SaveSnapshot '$title' '$copies'; [Console]::Out.WriteLine(`$made.Folder); [Console]::Out.Flush(); [void][Console]::In.ReadLine()"
        $start = New-Object Diagnostics.ProcessStartInfo ((Get-Process -Id $PID).Path), "-NoProfile -NonInteractive -EncodedCommand $([Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($script)))"
        $start.UseShellExecute = $false; $start.CreateNoWindow = $true; $start.RedirectStandardInput = $true; $start.RedirectStandardOutput = $true
        $other_run = [Diagnostics.Process]::Start($start)
        try {
            $waiting = $other_run.StandardOutput.ReadLineAsync()
            & $check ($waiting.Wait(30000) -and $waiting.Result -and (Test-Path -LiteralPath $waiting.Result)) 'another process makes a copy'
            & $check ((Remove-AbandonedSnapshots $copies) -eq 0 -and (Test-Path -LiteralPath $waiting.Result)) 'which stays while it runs'
            $other_run.Kill()
            [void]$other_run.WaitForExit(10000)
            & $check ((Remove-AbandonedSnapshots $copies) -eq 1 -and -not (Test-Path -LiteralPath $waiting.Result)) 'and is removed by the next run after it was ended'
        } finally {
            if (-not $other_run.HasExited) { $other_run.Kill() }
            $other_run.Dispose()
        }
        & $check ((@(Get-SaveState $title) -join "`n") -eq $before) 'the original is what it was'

        New-MadeSave $title -Size 6000
        & $check (-not (Complete-SaveSnapshot $script:inner)) 'a changed original is reported'

        Remove-SaveSnapshot $title
        & $check (Test-Path -LiteralPath (Join-Path $title 'SAVEDATA00\ROBO13.DAT')) 'only a folder of a copy is ever removed'
    } catch {
        $failed.Add("stopped: $($_.Exception.Message)")
    } finally {
        if (Test-Path -LiteralPath $work) { Remove-Tree $work }
    }
    $notes = @("save snapshot: $checks checks, $($failed.Count) failed") + @($notes_long | Where-Object { $_ })
    if ($failed.Count) { return Result 'FAIL' ($failed -join '; ') $notes }
    return Result 'PASS' '' $notes
}
