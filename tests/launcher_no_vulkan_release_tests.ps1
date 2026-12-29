# The release refuses a program that needs the Vulkan loader to start. Run by the LauncherNoVulkan tests with built
# programs: -Program must pass with everything it loads, -Linked and -Transitive (through a library of its own) must be
# refused. Only reads import tables.
[CmdletBinding()]
param(
    [string]$Program,
    [string]$Linked,
    [string]$Transitive
)

$root = Split-Path -Parent $PSScriptRoot
. (Join-Path $root 'tools\_common.ps1')
$ErrorActionPreference = 'Stop'

$tc = Resolve-Toolchain 'auto'
$objdump = Join-Path $tc.Bin 'llvm-objdump.exe'
$failures = 0

if ($Program) {
    $loaded = @($Program) + @((Get-DllClosure $Program $tc.Bin $objdump).Values)
    $problems = @(Get-VulkanImportProblems $loaded $objdump)
    if ($problems.Count -ne 0) {
        Write-Host "FAIL: $($problems -join '; ')"
        $failures++
    }
}
if ($Linked) {
    $problems = @(Get-VulkanImportProblems @($Linked) $objdump)
    if ($problems.Count -ne 1) {
        Write-Host 'FAIL: the program linked against the loader was not refused'
        $failures++
    }
}
if ($Transitive) {
    # The library is beside the program, as a release's own are.
    $loaded = @($Transitive) + @((Get-DllClosure $Transitive (Split-Path -Parent $Transitive) $objdump).Values)
    if (@(Get-VulkanImportProblems @($Transitive) $objdump).Count -ne 0) {
        Write-Host 'FAIL: the program itself imports the loader, so nothing transitive is shown'
        $failures++
    }
    if (@(Get-VulkanImportProblems $loaded $objdump).Count -ne 1) {
        Write-Host 'FAIL: the loader needed through a library was not found'
        $failures++
    }
}
exit [int]($failures -gt 0)
