# The runner's step for the title's pictures, with made-up frames and a stand-in for Python: dot-sourced by tools\test.ps1.

function Invoke-UltrawideTitleRunnerTests {
    $failures = New-Object System.Collections.Generic.List[string]
    $work = Join-Path $root ('build\test-title-runner\' + [guid]::NewGuid().ToString('n'))
    $before = $env:TSR_TITLE_PROOF, $env:TSR_PTBR_TITLE_PROOF
    $count = 0
    try {
        foreach ($case in @(
                @{ Name = 'both platforms'; Wrote = 'windows', 'linux'; Asked = 'All'; Code = 0; State = 'PASS' }
                @{ Name = 'Linux alone'; Wrote = @('linux'); Asked = 'Linux'; Code = 0; State = 'PASS' }
                @{ Name = 'no frames from Linux'; Wrote = @('windows'); Asked = 'All'; Code = 0; State = 'PARTIAL'; Why = 'Linux wrote no frames' }
                @{ Name = 'no frames from Windows'; Wrote = @('linux'); Asked = 'All'; Code = 0; State = 'PARTIAL'; Why = 'Windows wrote no frames' }
                @{ Name = 'no frames at all'; Wrote = @(); Asked = 'All'; Code = 0; State = 'SKIPPED'; Why = 'no frames from' }
                @{ Name = 'a frame that does not hold'; Wrote = 'windows', 'linux'; Asked = 'All'; Code = 1; State = 'FAIL'; Why = 'title proof FAIL' }
                @{ Name = 'a frame that does not hold, one platform missing'; Wrote = @('windows'); Asked = 'All'; Code = 1; State = 'FAIL'; Why = 'title proof FAIL' }
                @{ Name = 'the Portuguese menu'; Menu = $true; Wrote = 'windows', 'linux'; Asked = 'All'; Code = 0; State = 'PASS' }
                @{ Name = 'the Portuguese menu, no frames from Linux'; Menu = $true; Wrote = @('windows'); Asked = 'All'; Code = 0; State = 'PARTIAL'; Why = 'Linux wrote no frames' }
                @{ Name = 'a Portuguese menu that does not hold'; Menu = $true; Wrote = 'windows', 'linux'; Asked = 'All'; Code = 1; State = 'FAIL'; Why = 'title menu proof FAIL' })) {
            $folder = Join-Path $work "$count\build\$(if ($case['Menu']) { 'ptbr-title-alignment' } else { 'ultrawide-title' })"
            foreach ($platform in $case.Wrote) {
                [void][IO.Directory]::CreateDirectory((Join-Path $folder "$platform\CUSA19610-1.00"))
                [IO.File]::WriteAllText((Join-Path $folder "$platform\CUSA19610-1.00\5120x1440_waiting.txt"), 'frame')
                [IO.File]::WriteAllText((Join-Path $folder "$platform\textures-00000000.ftx"), 'textures')
            }
            $env:TSR_TITLE_PROOF = if (-not $case['Menu']) { $folder }
            $env:TSR_PTBR_TITLE_PROOF = if ($case['Menu']) { $folder }
            $got = Invoke-TitleProofWithStandIn (Join-Path $work "$count") $case.Asked $case.Code ([bool]$case['Menu'])
            if ($got.State -ne $case.State -or ($case['Why'] -and "$($got.Reason)" -notmatch $case['Why'])) { $failures.Add("$($case.Name): $($got.State) $($got.Reason)") }
            if (Get-ChildItem -Path $folder -Recurse -Filter '*.ftx' -ErrorAction SilentlyContinue) {
                if ($case.Wrote.Count) { $failures.Add("$($case.Name): the game's textures were left behind") }
            }
            $count++
        }

        $old = Join-Path $work 'old'
        [void][IO.Directory]::CreateDirectory((Join-Path $old 'windows'))
        [IO.File]::WriteAllText((Join-Path $old 'comparison.png'), 'an earlier run')
        New-TitleProofFolder $old
        if (-not (Test-Path -LiteralPath $old) -or (Get-ChildItem -LiteralPath $old)) { $failures.Add('pictures of an earlier run were kept') }
        $count++

        . (Join-Path $root 'tools\_issue_tests.ps1')
        function ConvertTo-LinuxPath([string]$Wsl, [string]$Path) { "linux:$Path" }
        $env:TSR_TITLE_PROOF = $old
        if (@(Get-LinuxTestPaths 'wsl') -notcontains "`"TSR_TITLE_PROOF=linux:$old`"") { $failures.Add('UbuntuBuild is not told where the frames go') }
        $count++
        $root = Join-Path $work 'both'
        $plan = @('ultrawide-title-proof', 'ptbr-title-alignment-proof' | ForEach-Object { [pscustomobject]@{ Target = $_ } })
        $folders = @((Get-TitleProofFolder $plan 'ultrawide-title-proof' 'one'), (Get-TitleProofFolder $plan 'ptbr-title-alignment-proof' 'two'))
        if (@($folders | Select-Object -Unique).Count -ne 2 -or @($folders | Where-Object { -not (Test-Path -LiteralPath $_) }).Count) { $failures.Add('two proofs in one run do not have a folder each') }
        if (Get-TitleProofFolder $plan[0] 'ptbr-title-alignment-proof' 'two') { $failures.Add('a proof that is not in the run has a folder') }
        $count++
    } finally {
        $env:TSR_TITLE_PROOF, $env:TSR_PTBR_TITLE_PROOF = $before
        if (Test-Path -LiteralPath $work) { Remove-Item -LiteralPath $work -Recurse -Force }
    }
    if ($failures.Count) { return Result 'FAIL' ($failures -join '; ') @() $count 1 }
    return Result 'PASS' '' @() $count 0
}

# The step itself, in a scope whose folder, platforms and Python are these.
function Invoke-TitleProofWithStandIn([string]$root, [string]$Platform, [int]$Code, [bool]$Menu) {
    function Get-Python { @{ Exe = 'python'; Args = @() } }
    $answers = @{ Asked = 0 }
    $says = if ($Menu) { 'title menu proof' } else { 'title proof' }
    function Invoke-Native([scriptblock]$Command) {
        if (++$answers.Asked -eq 1) { return @{ Code = 0; Lines = @() } }
        @{ Code = $Code; Lines = @($(if ($Code) { "$says FAIL CUSA19610-1.00 5120x1440_waiting: line or step 0.2" }), "${says}: 1 frames composed") }
    }
    if ($Menu) { Invoke-PtBrTitleProof } else { Invoke-UltrawideTitleProof }
}
