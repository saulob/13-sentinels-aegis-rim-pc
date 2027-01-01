# What a run proved of each supported build, from the "coverage: <feature> | <build>" lines its programs print, beside what a
# release owes, and which results a run kept from earlier ones. Dot-sourced by tools\_validation.ps1 and by tests.

$script:CoverageBuilds = [ordered]@{
    'CUSA19610-1.00' = 'USA 1.00'; 'CUSA19610-1.01' = 'USA 1.01'; 'CUSA19610-1.02' = 'USA 1.02'; 'CUSA19620-1.00' = 'Europe 1.00'; 'CUSA19620-1.01' = 'Europe 1.01'
    'CUSA10602-1.00' = 'Japan 1.00'; 'CUSA10602-1.03' = 'Japan 1.03'; 'CUSA10602-1.04' = 'Japan 1.04'; 'CUSA18093-1.00' = 'Asia 1.00'
}
$script:CoverageLanguages = [ordered]@{ 'english' = '^CUSA196'; 'french' = '^CUSA196'; 'german' = '^CUSA196'; 'italian' = '^CUSA196'; 'spanish' = '^CUSA196'; 'japanese' = '^CUSA106'; 'tchinese' = '^CUSA180'; 'schinese' = '^CUSA180' }
$script:CoverageCheats = 'Infinite Health', 'Infinite EP', 'Infinite Terminal Health', 'Instant Weapon Cooldown', 'Damage Multiplier', 'One Hit Kill', 'No Brain Overload', 'Experience Multiplier', 'Infinite Meta-Skills', 'Meta-Chips Multiplier', 'Max Meta-Chips'
$script:CoverageFailed = 'FAIL', 'TIMEOUT', 'CRASH'

# Every row a release owes: its area, the words the program prints, the program and the builds that have it.
function Get-ExpectedCoverage {
    $row = {
        param($area, $feature, $program, $of = '.', $platforms = @('Windows', 'Linux'))
        [pscustomobject]@{ Area = $area; Feature = $feature; Program = $program; Builds = @($script:CoverageBuilds.Keys | Where-Object { $_ -match $of }); Platforms = @($platforms) }
    }
    & $row 'Builds' 'Real package and its executable recognized' 'tsr-game-profile-tests'
    & $row 'Builds' 'Real files installed and linked' 'tsr-folder-install-tests'
    & $row 'Builds' 'Functions the game imports' 'imports' '.' 'Windows'
    & $row 'Builds' 'Xbox icons and voices in the game''s archives' 'tsr-game-feature-tests'
    foreach ($feature in 'Render Resolution', 'Skip Intro', 'Exit Game', 'Save thumbnails', 'Japanese Menu Buttons', 'CPU compatibility', 'True Ultrawide', 'True Aspect Ratio') {
        & $row 'Features together' "In the game's own code beside the others: $feature" 'tsr-feature-parity-tests'
    }
    & $row 'Features' 'Skip Intro in the game''s own scene' 'tsr-skip-intro-scene-tests'
    & $row 'Features' 'Save thumbnails by the game''s own encoder' 'tsr-save-thumbnail-tests'
    & $row 'Features' 'Processors without MOVBE, BMI1 and LZCNT' 'tsr-bugreports05-build-tests'
    foreach ($part in 'Boot images', 'Exit Game hooks', 'Title sprites', 'Title textures', 'Title layouts', 'Title in Brazilian Portuguese', 'Battle interface') { & $row 'Exit Game' "Exit Game: $part" 'tsr-exit-game-editions-tests' }
    foreach ($cheat in $script:CoverageCheats) { & $row 'Cheats' "Cheats: $cheat" 'tsr-cheats-tests' }
    & $row 'Portuguese (Brazil)' 'Cheats beside Portuguese (Brazil): every effect' 'tsr-cheats-tests'
    foreach ($renderer in 'Vulkan', 'OpenGL', 'Direct3D 11') {
        & $row 'True Ultrawide' "True Ultrawide and True Aspect Ratio, $renderer" 'tsr-ultrawide-renderers-tests' '.' $(if ($renderer -eq 'Direct3D 11') { 'Windows' } else { 'Windows', 'Linux' })
    }
    & $row 'Renderers' 'Shaders for Vulkan' 'tsr-bugreports06-corpus-tests'
    & $row 'Renderers' 'Shaders for OpenGL' 'tsr-bugreports06-corpus-tests'
    & $row 'Renderers' 'Shaders for Direct3D 11, with loops' 'tsr-bugreports06-corpus-tests' '.' 'Windows'
    foreach ($language in $script:CoverageLanguages.Keys) { & $row 'Official languages' "Official ${language}: nothing of the translation in it" 'tsr-ptbr-t01-tests' $script:CoverageLanguages[$language] }
    foreach ($language in 'english', 'japanese', 'tchinese', 'schinese') {
        $of = $script:CoverageLanguages[$language]
        $over = "Portuguese (Brazil) in place of $language"
        & $row 'Portuguese (Brazil)' "${over}: texts, pictures and letters" 'tsr-ptbr-t01-tests' $of
        & $row 'Portuguese (Brazil)' "${over}: lines and widths by the game's own code" 'tsr-text-layout-tests' $of
        & $row 'Portuguese (Brazil)' "${over}: title menu" 'tsr-ptbr-title-alignment-tests' $of
    }
    & $row 'Portuguese (Brazil)' 'Portuguese (Brazil): texts followed from the game to its draw queue' 'tsr-text-watch-tests'
}

# GAP: the program passed and never said it proved this. SKIPPED: it told that something it needs is not here.
function Get-CellState($Result, [string]$Cell) {
    if ($Result.State -in $script:CoverageFailed) { return $(if ($Result.State -eq 'FAIL' -and $Result.Coverage -contains $Cell) { 'PASS' } else { 'FAIL' }) }
    if ($Result.State -in 'SKIPPED', 'BLOCKED') { return $Result.State }
    if ($Result.State -notin 'PASS', 'PARTIAL') { return 'NOT RUN' }
    if ($Result.Coverage -contains $Cell) { return 'PASS' }
    if ($Result.State -eq 'PARTIAL') { return 'SKIPPED' }
    if (@($Result.Notes -match '^filtered: ').Count) { return 'NOT RUN' }
    return 'GAP'
}

# One line for each expected row and platform whose program is among the results.
function Get-CoverageMatrix([object[]]$Results, [object[]]$Expected) {
    foreach ($row in $Expected) {
        foreach ($result in $Results | Where-Object { $_.Name -eq $row.Program -and $row.Platforms -contains $_.Platform }) {
            $cells = [ordered]@{}
            foreach ($build in $row.Builds) { $cells[$build] = Get-CellState $result "$($row.Feature) | $build" }
            [pscustomobject]@{ Area = $row.Area; Feature = $row.Feature; Platform = $result.Platform; Program = $row.Program; Run = $result.Run; Cells = $cells }
        }
    }
}

function Get-StateCounts([string[]]$States) {
    $order = 'PASS', 'PARTIAL', 'SKIPPED', 'BLOCKED', 'GAP', 'NOT RUN', 'OUTDATED', 'INTERRUPTED', 'FAIL', 'TIMEOUT', 'CRASH'
    return @(foreach ($state in $order) { $count = @($States | Where-Object { $_ -eq $state }).Count; if ($count) { "$count $state" } }) -join ', '
}

function Get-CoverageReport([string]$Title, [object[]]$Results, [object[]]$Matrix) {
    $states = { param($rows) @($rows | ForEach-Object { $_.Cells.Values }) }
    $runs = @($Results | ForEach-Object { $_.Run } | Select-Object -Unique | Sort-Object)
    "# $Title"
    ''
    "Results of $($runs -join ', '). A cell is PASS only when the program printed that it checked that build and the scenario that did passed."
    'Another scenario of the same program can have failed: the program is then among those not passed, and only its own cells are FAIL.'
    'SKIPPED: what it needs is not on this computer. BLOCKED: a tool or platform is missing. GAP: the program passed without checking it.'
    if ($runs.Count -gt 1) { 'A result of an earlier run is of sources that did not change since; OUTDATED: they did, and the test was not repeated.' }
    ''
    '## Programs'
    ''
    '| Platform | Results |'
    '| --- | --- |'
    foreach ($platform in $Results | ForEach-Object { $_.Row } | Select-Object -Unique) { "| $platform | $(Get-StateCounts @($Results | Where-Object { $_.Row -eq $platform } | ForEach-Object { $_.State })) |" }
    $open = @($Results | Where-Object { $_.State -ne 'PASS' })
    if ($open.Count) {
        ''
        '| Not passed | Platform | State | Why | Run |'
        '| --- | --- | --- | --- | --- |'
        foreach ($result in $open) { "| $($result.Name) | $($result.Row) | $($result.State) | $("$($result.Reason)".Replace('|', '/')) | $($result.Run) |" }
    }
    ''
    '## Features by build'
    foreach ($area in $Matrix | ForEach-Object { $_.Area } | Select-Object -Unique) {
        $rows = @($Matrix | Where-Object { $_.Area -eq $area })
        ''
        "### $area"
        ''
        "$(Get-StateCounts (& $states $rows))"
        ''
        "| Feature | Platform | $(@($script:CoverageBuilds.Values) -join ' | ') | Program |"
        "| --- | --- |$(' --- |' * $script:CoverageBuilds.Count) --- |"
        foreach ($row in $rows) { "| $($row.Feature) | $($row.Platform) | $(@($script:CoverageBuilds.Keys | ForEach-Object { if ($row.Cells.Contains($_)) { $row.Cells[$_] } else { '-' } }) -join ' | ') | $($row.Program) |" }
    }
    ''
    '## Outside these tests'
    ''
    '- No test starts the game, opens a window or uses a graphics card: renderers are checked by the commands they record.'
    '- Steam Deck runs the Linux AppImage; nothing here ran on the device.'
    '- There is no Android build.'
}

# What a run kept of earlier ones and what it ran, with the reason of each. $Told is its recovered.json.
function Get-KeptReport($Told) {
    if (-not $Told) { return }
    $kept, $pending = @($Told.kept), @($Told.pending)
    ''
    '## Kept and repeated'
    ''
    "Kept from earlier runs: $($kept.Count)$(if ($kept.Count) { " ($(Get-StateCounts @($kept | ForEach-Object { $_.State })))" })"
    foreach ($result in $kept) { "- $($result.Row) | $($result.Name): $($result.State) of $($result.Run)" }
    ''
    "To run here: $($pending.Count)"
    foreach ($result in $pending) { "- $($result.Row) | $($result.Name): $($result.Why)" }
    if (-not @($Told.reviewed).Count) { return }
    ''
    'Changed files whose reach was reviewed, each for this content only:'
    foreach ($change in @($Told.reviewed | Sort-Object file, sha256 -Unique)) { "- $($change.file): $($change.why) Repeats: $(if (@($change.tests).Count) { @($change.tests) -join ', ' } else { 'nothing' })." }
}

function ConvertTo-CoverageResult($Unit, [string]$Run) {
    [pscustomobject]@{ Row = $Unit.Row; Platform = $Unit.Platform; Name = $Unit.Name; State = $(if ($Unit.State -eq 'WAITING') { 'NOT RUN' } else { $Unit.State }); Reason = $Unit.Reason; Notes = @($Unit.Notes); Coverage = @($Unit.Coverage); Run = $(if ($Unit.Run) { $Unit.Run } else { $Run }) }
}