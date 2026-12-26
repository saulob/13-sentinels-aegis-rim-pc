# Starts the loader for tools\build.ps1 -Run and ends the run with the full path of the log it wrote. With Allow overlay
# programs on, the launcher starts the game as another process and ends: the exit code is then the game's.

. (Join-Path $PSScriptRoot '_test_runner.ps1') # ConvertTo-ArgumentString

# The exit code is returned; everything else goes to the terminal, the log line last, also after a failure or Ctrl+C.
function Invoke-LoaderRun([string]$Loader, [string[]]$Arguments = @(), [switch]$Quiet, [int]$TimeoutSeconds = 0) {
    $name = Split-Path $Loader -Leaf
    # The loader names its own log here: the newest file in the folder can be another run's.
    $report = Join-Path ([IO.Path]::GetTempPath()) "tsr-run-log-$([guid]::NewGuid().ToString('N')).txt"
    $gameReport = [IO.Path]::ChangeExtension($report, '.game.txt')
    $inherited = $env:TSR_RUN_LOG_REPORT
    $code = 1
    Push-Location -LiteralPath (Split-Path $Loader -Parent)
    try {
        $env:TSR_RUN_LOG_REPORT = $report
        $env:TSR_RUN_GAME_REPORT = $gameReport
        $env:TSR_RUN_GAME_OWNER = "$PID"
        $elapsed = [Diagnostics.Stopwatch]::StartNew()
        # A Windows-subsystem program is not waited for by the call operator.
        $start = @{ FilePath = $Loader; NoNewWindow = $true; PassThru = $true }
        if ($Arguments.Count -gt 0) { $start.ArgumentList = ConvertTo-ArgumentString $Arguments }
        if ($TimeoutSeconds -gt 0) {
            $process = Start-Process @start
            $null = $process.Handle # keeps the exit code readable after the process ends
            if (-not $process.WaitForExit($TimeoutSeconds * 1000)) {
                Write-Warn "Stopping $name after $TimeoutSeconds seconds"
                $process.Kill()
                $process.WaitForExit()
            }
        }
        else {
            # The runtime echoes its log to the stdout it inherits; NUL keeps that out of the terminal. Start-Process
            # rejects the same path for both streams, hence the second spelling.
            if ($Quiet) { $start.RedirectStandardOutput = 'NUL'; $start.RedirectStandardError = '\.\NUL' }
            $process = Start-Process @start -Wait
        }
        $code = $process.ExitCode
        $left = if ($TimeoutSeconds -gt 0) { [Math]::Max(0, $TimeoutSeconds * 1000 - $elapsed.ElapsedMilliseconds) } else { -1 }
        $game = Get-GameExit $gameReport $left
        if ($game) {
            Write-Host "The game ran in a process of its own; the launcher's exit code is $code."
            if ($game.Stopped) { Write-Warn "Stopping the game after $TimeoutSeconds seconds" }
            $code = if ($game.Known) { $game.Code } elseif ($code -ne 0) { $code } else { 1 }
        }
        if ($game -and -not $game.Known) { Write-Warn 'The game could not be followed: its exit code is unknown.' }
        else { Write-Host "$name exit code $code" }
        if ($code -eq 30) {
            # 13_sentinels_aegis_rim: sceSystemServiceLoadExec ended the process
            Write-Host ('The game requested sceSystemServiceLoadExec' + $(if ($Quiet) { ' (see the log below).' } else { ' (see the LoadExec lines above).' }))
        }
        elseif ($code -ne 0 -and $Quiet -and -not ($game -and -not $game.Known)) { Write-Warn 'Abnormal exit; see the log below.' }
    }
    catch {
        Write-Warn "Could not run ${name}: $($_.Exception.Message)"
    }
    finally {
        Pop-Location
        $env:TSR_RUN_LOG_REPORT = $inherited
        $env:TSR_RUN_GAME_REPORT = $env:TSR_RUN_GAME_OWNER = $null
        Write-RunLog $report
    }
    return $code
}

# The end of the game process the launcher handed over (launcher\game_process.cpp), or nothing when it started none.
# Negative milliseconds wait as long as it runs.
function Get-GameExit([string]$Report, [long]$Milliseconds) {
    if (-not [IO.File]::Exists($Report)) { return }
    $handle = [IntPtr][long][IO.File]::ReadAllText($Report)
    Remove-Item -LiteralPath $Report -Force
    $result = [pscustomobject]@{ Known = $false; Code = 0; Stopped = $false }
    if ($handle -eq [IntPtr]::Zero) { return $result }
    if (-not ('Tsr.GameProcess' -as [type])) {
        Add-Type -Namespace Tsr -Name GameProcess -MemberDefinition @'
[DllImport("kernel32.dll")] public static extern uint WaitForSingleObject(IntPtr handle, uint milliseconds);
[DllImport("kernel32.dll")] public static extern bool GetExitCodeProcess(IntPtr process, out int code);
[DllImport("kernel32.dll")] public static extern bool TerminateProcess(IntPtr process, uint code);
[DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr handle);
'@
    }
    $running = 0x102
    $elapsed = [Diagnostics.Stopwatch]::StartNew()
    # Short waits, so Ctrl+C still ends the script.
    while (($state = [Tsr.GameProcess]::WaitForSingleObject($handle, 100)) -eq $running) {
        if ($Milliseconds -ge 0 -and $elapsed.ElapsedMilliseconds -ge $Milliseconds) {
            $result.Stopped = [Tsr.GameProcess]::TerminateProcess($handle, 1)
            $Milliseconds = -1
        }
    }
    $code = 0
    $result.Known = $state -eq 0 -and [Tsr.GameProcess]::GetExitCodeProcess($handle, [ref]$code)
    $result.Code = $code
    $null = [Tsr.GameProcess]::CloseHandle($handle)
    return $result
}

function Write-RunLog([string]$Report) {
    $log = ''
    if ([IO.File]::Exists($Report)) {
        $log = [IO.File]::ReadAllText($Report)
        Remove-Item -LiteralPath $Report -Force
    }
    Write-Host ''
    if (-not $log) { Write-Host 'This run reported no log file.' }
    elseif (-not [IO.File]::Exists($log)) { Write-Host "This run's log file no longer exists." }
    else { Write-Host "Full log: $log" }
}
