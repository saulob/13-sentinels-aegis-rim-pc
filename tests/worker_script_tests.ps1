# tools\worker.ps1 against stand-in wrangler and npx commands: the configuration it checks, the folder and arguments it
# runs Wrangler with, -DryRun, exit codes and its messages. The script is copied into a temporary tree beside a fake
# server\13-sentinels-bug-reports, and PATH holds only the stand-ins, so no real Wrangler, npm, network or Worker is ever reached.
[CmdletBinding()]
param()

$root = Split-Path -Parent $PSScriptRoot
$script:checks = 0
$script:failures = 0
function Check([bool]$Passed, [string]$Name) {
    $script:checks++
    if (-not $Passed) {
        $script:failures++
        Write-Host "FAIL: $Name" -ForegroundColor Red
    }
}

if ($PSVersionTable.PSEdition -eq 'Core' -and -not $IsWindows) {
    Write-Host 'skipped: the stand-in commands are Windows .cmd files'
    Write-Host 'worker script tests passed (0 checks)'
    exit 0
}

$shell = (Get-Process -Id $PID).Path
$work = Join-Path ([IO.Path]::GetTempPath()) ('tsr worker script ' + [guid]::NewGuid().ToString('N').Substring(0, 12))
New-Item -ItemType Directory -Path $work | Out-Null
$goodConfig = "name = `"13-sentinels-bug-reports`"`nmain = `"src/worker.js`"`n"

function Reset-Tree([AllowNull()][object]$Config = $goodConfig, [bool]$Entry = $true, [string[]]$Tools = @('wrangler')) {
    $scenario = Join-Path $work ('scenario-' + [guid]::NewGuid().ToString('N'))
    $script:repo = Join-Path $scenario 'repo'
    $script:workerDir = Join-Path $repo 'server\13-sentinels-bug-reports'
    $script:bin = Join-Path $scenario 'bin'
    $script:calls = Join-Path $scenario 'calls.txt'
    New-Item -ItemType Directory -Force -Path (Join-Path $repo 'tools'), (Join-Path $workerDir 'src'), $bin | Out-Null
    Copy-Item -LiteralPath (Join-Path $root 'tools\worker.ps1') -Destination (Join-Path $repo 'tools\worker.ps1')
    if ($null -ne $Config) { Set-Content -LiteralPath (Join-Path $workerDir 'wrangler.toml') -Value $Config -NoNewline }
    if ($Entry) { Set-Content -LiteralPath (Join-Path $workerDir 'src\worker.js') -Value 'export default {};' }
    # Each stand-in writes its name, its folder and its arguments, and exits with TSR_FAKE_EXIT.
    foreach ($tool in $Tools) {
        Set-Content -LiteralPath (Join-Path $bin "$tool.cmd") -Value "@echo $tool^|%CD%^|%*>>`"$calls`"`r`n@exit /b %TSR_FAKE_EXIT%`r`n"
    }
}

function Invoke-Worker([string[]]$Arguments = @(), [int]$FakeExit = 0, [switch]$ReportLocation) {
    $system = [Environment]::GetFolderPath('System')
    $saved = @{ PATH = $env:PATH; TSR_FAKE_EXIT = $env:TSR_FAKE_EXIT }
    $env:PATH = "$bin;$system"
    $env:TSR_FAKE_EXIT = "$FakeExit"
    try {
        $script = Join-Path $repo 'tools\worker.ps1'
        $how = @('-File', $script) + $Arguments
        if ($ReportLocation) { $how = @('-Command', "Set-Location -LiteralPath '$work'; & '$script' $Arguments; 'cwd=' + (Get-Location).Path") }
        $out = & $shell -NoProfile -NonInteractive -ExecutionPolicy Bypass @how 2>&1 | Out-String
        $code = $LASTEXITCODE
    } finally {
        $env:PATH = $saved.PATH
        $env:TSR_FAKE_EXIT = $saved.TSR_FAKE_EXIT
    }
    $recorded = @(if (Test-Path -LiteralPath $calls) { Get-Content -LiteralPath $calls | ForEach-Object { $_.TrimEnd() } })
    # Windows PowerShell wraps the error text it relays from the child; one line reads the same under both.
    return [pscustomobject]@{ Code = $code; Output = ($out -replace '\s+', ' '); Calls = $recorded }
}

try {
    Reset-Tree
    $deploy = Invoke-Worker
    Check ($deploy.Code -eq 0) "a deploy that succeeds exits 0 (got $($deploy.Code): $($deploy.Output))"
    Check ($deploy.Calls.Count -eq 1) 'the installed wrangler runs once'
    Check ($deploy.Calls[0] -eq "wrangler|$workerDir|deploy") "it runs in server\13-sentinels-bug-reports with exactly deploy (got $($deploy.Calls[0]))"
    Check ($deploy.Output -match 'Worker deployed\.') 'it says the Worker was deployed'

    Reset-Tree
    $dry = Invoke-Worker @('-DryRun')
    Check ($dry.Code -eq 0 -and $dry.Calls.Count -eq 1) 'a dry run runs wrangler once'
    Check ($dry.Calls[0] -eq "wrangler|$workerDir|deploy --dry-run") "a dry run is deploy --dry-run (got $($dry.Calls[0]))"
    Check ($dry.Output -match 'dry run, nothing uploaded') 'a dry run says nothing was uploaded'

    Reset-Tree -Tools @('npx')
    $npx = Invoke-Worker @('-DryRun')
    Check ($npx.Code -eq 0 -and $npx.Calls.Count -eq 1) 'without wrangler on PATH npx stands in'
    Check ($npx.Calls[0] -eq "npx|$workerDir|--no-install wrangler deploy --dry-run") "npx never installs Wrangler (got $($npx.Calls[0]))"

    Reset-Tree -Tools @()
    $none = Invoke-Worker
    Check ($none.Code -eq 1 -and $none.Calls.Count -eq 0) 'with neither wrangler nor npx nothing runs and the exit is 1'
    Check ($none.Output -match 'Wrangler was not found' -and $none.Output -match 'npm install -g wrangler') 'it says how to install Wrangler'

    Reset-Tree
    $failed = Invoke-Worker @() 7
    Check ($failed.Code -eq 7) "a failing wrangler's exit code is kept (got $($failed.Code))"
    Check ($failed.Output -match 'wrangler exited with code 7' -and $failed.Output -notmatch 'Worker deployed') 'a failed deploy is reported as failed'

    Reset-Tree -Config $null
    $missing = Invoke-Worker
    Check ($missing.Code -eq 1 -and $missing.Calls.Count -eq 0 -and $missing.Output -match 'the Wrangler configuration') "a missing wrangler.toml stops before Wrangler ($($missing.Output))"

    Reset-Tree -Config "name = `"another-worker`"`nmain = `"src/worker.js`"`n"
    $other = Invoke-Worker
    Check ($other.Code -eq 1 -and $other.Calls.Count -eq 0 -and $other.Output -match 'does not name the 13-sentinels-bug-reports Worker') 'another Worker name is refused'

    Reset-Tree -Entry $false
    $noEntry = Invoke-Worker
    Check ($noEntry.Code -eq 1 -and $noEntry.Calls.Count -eq 0 -and $noEntry.Output -match 'the entry point named by wrangler.toml') 'a missing entry point stops before Wrangler'

    Reset-Tree -Config "name = `"13-sentinels-bug-reports`"`n" -Entry $false
    $noMain = Invoke-Worker @('-DryRun')
    Check ($noMain.Code -eq 0 -and $noMain.Calls.Count -eq 1) 'without main the configuration is left to Wrangler'

    foreach ($exit in 0, 7) {
        Reset-Tree
        $back = Invoke-Worker @('-DryRun') $exit -ReportLocation
        Check ($back.Calls.Count -eq 1 -and $back.Output -match ('cwd=' + [regex]::Escape($work) + '\s*$')) "the caller's folder is restored after exit $exit ($($back.Output))"
    }

    $source = Get-Content -Raw -LiteralPath (Join-Path $root 'tools\worker.ps1')
    Check ($source -notmatch "'login'|secret put|TSR_BUG_REPORT_ADMIN_TOKEN|npm install [^-]") 'worker.ps1 never logs in, sets no secret and installs nothing'
    Check ($source -match "'--no-install'") 'npx keeps --no-install'
} finally {
    Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
}

if ($script:failures) {
    Write-Host "$script:failures of $script:checks worker script checks failed" -ForegroundColor Red
    exit 1
}
Write-Host "worker script tests passed ($script:checks checks)"
