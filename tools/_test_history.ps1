# Local test durations for tools\test.ps1, kept in build\test-history\timings.json. Only the ETA reads them: every function
# here degrades to "no history" instead of failing. Works in Windows PowerShell 5.1 and PowerShell 7.

$script:HistorySchema = 1
$script:HistorySampleLimit = 8

function Get-TimingKey([string]$Platform, [string]$Suite) { '{0}|{1}' -f $Platform.ToLowerInvariant(), $Suite }

function Get-Field($Object, [string]$Name) {
    if ($null -eq $Object) { return $null }
    $property = $Object.PSObject.Properties[$Name]
    if ($property) { return , $property.Value }
    return $null
}

function ConvertTo-Seconds($Value) {
    if ($null -eq $Value -or $Value -is [bool]) { return $null }
    $seconds = 0.0
    $culture = [cultureinfo]::InvariantCulture
    if (-not [double]::TryParse([string]::Format($culture, '{0}', $Value), [Globalization.NumberStyles]::Float, $culture, [ref]$seconds)) { return $null }
    if ([double]::IsNaN($seconds) -or [double]::IsInfinity($seconds) -or $seconds -lt 0) { return $null }
    return $seconds
}

function ConvertTo-HistorySamples($Values) {
    $samples = New-Object System.Collections.Generic.List[object]
    foreach ($value in @($Values)) {
        $seconds = ConvertTo-Seconds (Get-Field $value 'seconds')
        if ($null -eq $seconds) { continue }
        $at = Get-Field $value 'at'
        if ($at -is [datetime]) { $at = $at.ToString('s', [cultureinfo]::InvariantCulture) }
        $samples.Add([pscustomobject][ordered]@{ seconds = [Math]::Round($seconds, 2); at = "$at" })
    }
    while ($samples.Count -gt $script:HistorySampleLimit) { $samples.RemoveAt(0) }
    return , $samples
}

function Read-HistoryText([string]$Text) {
    $result = [pscustomobject]@{ Suites = @{}; Writable = $true; Problem = '' }
    if ([string]::IsNullOrWhiteSpace($Text)) { $result.Problem = 'empty'; return $result }
    try { $json = $Text | ConvertFrom-Json } catch { $result.Problem = 'not readable as JSON'; return $result }
    if ($json -isnot [System.Management.Automation.PSCustomObject]) { $result.Problem = 'not a JSON object'; return $result }
    $schema = ConvertTo-Seconds (Get-Field $json 'schema')
    if ($null -eq $schema -or $schema -lt $script:HistorySchema) { $result.Problem = 'an older schema'; return $result }
    if ($schema -gt $script:HistorySchema) { $result.Problem = 'a newer schema'; $result.Writable = $false; return $result }
    $suites = Get-Field $json 'suites'
    if ($suites -is [System.Management.Automation.PSCustomObject]) {
        foreach ($property in $suites.PSObject.Properties) {
            $samples = ConvertTo-HistorySamples $property.Value
            if ($samples.Count) { $result.Suites[$property.Name] = $samples }
        }
    }
    return $result
}

function Read-HistoryFile([string]$Path) {
    try {
        if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return [pscustomobject]@{ Suites = @{}; Writable = $true; Problem = '' } }
        return Read-HistoryText ([IO.File]::ReadAllText($Path))
    } catch {
        return [pscustomobject]@{ Suites = @{}; Writable = $false; Problem = "not readable: $($_.Exception.Message)" }
    }
}

function New-TestHistory([string]$Path) {
    $file = Read-HistoryFile $Path
    [pscustomobject]@{ Path = $Path; Suites = $file.Suites; Problem = $file.Problem; New = (New-Object System.Collections.Generic.List[object]) }
}

# Only a suite that ran to its end and passed is a duration worth remembering.
function Add-TimingSample($History, [string]$Key, [string]$State, $Seconds, [datetime]$At = [datetime]::Now) {
    $value = ConvertTo-Seconds $Seconds
    if ($State -notin 'PASS', 'PARTIAL' -or $null -eq $value) { return }
    $sample = [pscustomobject][ordered]@{ seconds = [Math]::Round($value, 2); at = $At.ToString('s', [cultureinfo]::InvariantCulture) }
    $History.New.Add([pscustomobject]@{ Key = $Key; Sample = $sample })
}

function Write-AtomicText([string]$Path, [string]$Text) {
    $folder = Split-Path -Parent $Path
    if (-not (Test-Path -LiteralPath $folder)) { New-Item -ItemType Directory -Force -Path $folder | Out-Null }
    $partial = "$Path.$PID.tmp"
    try {
        [IO.File]::WriteAllText($partial, $Text, (New-Object System.Text.UTF8Encoding($false)))
        if (Test-Path -LiteralPath $Path) { [IO.File]::Replace($partial, $Path, [NullString]::Value) } else { [IO.File]::Move($partial, $Path) }
    } finally {
        if (Test-Path -LiteralPath $partial) { Remove-Item -LiteralPath $partial -Force -ErrorAction SilentlyContinue }
    }
}

# Adds this run's samples to what the file holds now, so two runs never erase each other's. False when nothing was written.
function Save-TestHistory($History) {
    if ($History.New.Count -eq 0) { return $false }
    try {
        $file = Read-HistoryFile $History.Path
        if (-not $file.Writable) { return $false }
        foreach ($entry in $History.New) {
            $values = @(if ($file.Suites.ContainsKey($entry.Key)) { $file.Suites[$entry.Key].ToArray() }) + $entry.Sample
            $file.Suites[$entry.Key] = ConvertTo-HistorySamples $values
        }
        $body = [ordered]@{ schema = $script:HistorySchema; suites = [ordered]@{} }
        foreach ($key in @($file.Suites.Keys | Sort-Object)) { $body.suites[$key] = $file.Suites[$key].ToArray() }
        Write-AtomicText $History.Path (($body | ConvertTo-Json -Depth 6) + "`n")
        $History.New.Clear()
        return $true
    } catch { return $false }
}

# The median of the suite's recent runs, or nothing.
function Get-DurationEstimate($History, [string]$Key) {
    if (-not $History.Suites.ContainsKey($Key)) { return $null }
    $sorted = @($History.Suites[$Key] | ForEach-Object { [double]$_.seconds } | Sort-Object)
    $middle = [int][Math]::Floor($sorted.Count / 2)
    if ($sorted.Count % 2) { return $sorted[$middle] }
    return ($sorted[$middle - 1] + $sorted[$middle]) / 2
}
