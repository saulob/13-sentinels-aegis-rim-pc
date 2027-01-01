<#
.SYNOPSIS
  Packages the tested build as dist\13SentinelsAegisRimPC-v<version>-windows-x64 (folder, ZIP and .zip.sha256). Local only:
  nothing is published, tagged or uploaded. It prints the SHA-256 of the ZIP and of each executable in it.
.DESCRIPTION
  Builds with tools\build.ps1 (the one RelWithDebInfo configuration) unless -SkipBuild, then stages 13_sentinels_aegis_rim.exe
  (the launcher and the game) and trg-updater.exe without their debug information, the MSYS2 DLLs it loads (found by walking its imports), README.txt, LICENSE.txt and
  the licence texts. The debug information goes to dist\<name>-symbols\, which is not packaged.
  The staging folder is checked for game data, user files, local paths and anything unexpected before the ZIP is
  written. The version is the project VERSION in CMakeLists.txt.
.PARAMETER SkipBuild
  Packages the existing build\cmake\clang64\bin\13_sentinels_aegis_rim.exe and trg-updater.exe.
.PARAMETER Clean
  Passes -Clean to tools\build.ps1.
.PARAMETER VerifyOnly
  Only checks an existing staged folder, or a finished ZIP with its .sha256, then exits. Nothing in either is started.
.PARAMETER Compare
  Checks a finished ZIP and that the existing build gives exactly its files once more. Builds nothing and changes no package.
.PARAMETER RecordFile
  Where the files of the package are written, with their SHA-256, origins and the tools (default
  build\release\package-record-windows.txt; with -VerifyOnly only when given).
.PARAMETER SkipTests
  No automated test vouches for the build: refuses to package when Ninja still has something to do for the programs.
.PARAMETER OutputFolder
  Writes the folder, the ZIP and the symbols there instead of dist\.
.EXAMPLE
  .\tools\package.ps1
  .\tools\package.ps1 -VerifyOnly dist\13SentinelsAegisRimPC-v0.2.0-windows-x64.zip
#>
[CmdletBinding()]
param(
    [switch]$SkipBuild,
    [switch]$Clean,
    [string]$VerifyOnly,
    [string]$Compare,
    [string]$RecordFile,
    [switch]$SkipTests,
    [string]$OutputFolder
)

. (Join-Path $PSScriptRoot '_common.ps1')

$root = $script:RepoRoot
$loader = Join-Path $root 'build\cmake\clang64\bin\13_sentinels_aegis_rim.exe'
$updater = Join-Path $root 'build\cmake\clang64\bin\trg-updater.exe'
$tc = Resolve-Toolchain 'auto'
$bin = $tc.Bin
$prefix = Split-Path $bin -Parent
$msys = Split-Path $prefix -Parent
$pacman = Join-Path $msys 'usr\bin\pacman.exe'
$pacmanDb = Join-Path $msys 'var\lib\pacman\local'
$objcopy = Join-Path $bin 'llvm-objcopy.exe'
$objdump = Join-Path $bin 'llvm-objdump.exe'
$packagePrefix = 'mingw-w64-clang-x86_64-'

# Licence texts of the code compiled into 13_sentinels_aegis_rim.exe from this repository and its fetched dependencies.
$BuiltInLicenses = [ordered]@{
    'shadPS4'       = 'gpu\shadps4\LICENSE'
    'sirit'         = 'gpu\third_party\sirit\LICENSE.txt'
    'SPIRV-Headers' = 'gpu\third_party\sirit\externals\SPIRV-Headers\LICENSE'
    'half'          = 'gpu\third_party\half\LICENSE.txt'
    'SMAA'          = 'gpu\shadps4\video_core\host_shaders\smaa\LICENSE.txt'
    'DejaVu'        = 'gpu\third_party\fonts\LICENSE-DejaVu.txt'
    'NotoSans'      = 'third_party\fonts\LICENSE-NotoSans.txt'
    'NotoSansTC'    = 'third_party\fonts\LICENSE-NotoSansTC.txt'
    'imgui'         = 'gpu\third_party\imgui\LICENSE.txt'
    'magic_enum'    = 'gpu\third_party\magic_enum\LICENSE'
    'miniz'         = 'gpu\third_party\miniz\LICENSE'
    'nanosvg'       = 'launcher\third_party\nanosvg\LICENSE.txt'
    'xbyak'         = 'gpu\third_party\xbyak\COPYRIGHT'
    'LibAtrac9'     = 'third_party\LibAtrac9\LICENSE'
}
# MSYS2 packages compiled in as headers or static libraries; spirv-tools and vulkan-loader only for their licences:
# ANGLE's libGLESv2.dll links its own copies.
$StaticPackages = @('fmt', 'boost', 'robin-map', 'vulkan-memory-allocator', 'vulkan-headers', 'compiler-rt',
    'spirv-tools', 'vulkan-loader')
# The packages whose DLLs may ship, each listed in packaging\licenses\THIRD-PARTY-LICENSES.txt. A DLL from any other
# package stops the packaging until its licence has been reviewed and added there. Most come with FFmpeg.
$DllPackages = @('sdl3', 'libpng', 'zydis', 'xxhash', 'libc++', 'libwinpthread', 'libunwind', 'zlib',
    'ffmpeg', 'aom', 'brotli', 'bzip2', 'cairo', 'dav1d', 'expat', 'fontconfig', 'freetype', 'fribidi', 'gdk-pixbuf2',
    'gettext-runtime', 'glib2', 'graphite2', 'gsm', 'harfbuzz', 'highway', 'jbigkit', 'lame', 'lcms2', 'lerc',
    'libdatrie', 'libdeflate', 'libffi', 'libiconv', 'libjpeg-turbo', 'libjxl', 'liblc3', 'libogg', 'librsvg',
    'libsoxr', 'libthai', 'libtheora', 'libtiff', 'libva', 'libvorbis', 'libvpl', 'libvpx', 'libwebp', 'libx264',
    'libxml2', 'opencore-amr', 'openjpeg2', 'opus', 'pango', 'pcre2', 'pixman', 'rav1e', 'shaderc', 'speex', 'svt-av1',
    'x265', 'xvidcore', 'xz', 'zstd', 'zvbi')
# MSYS2 installs no licence file for these; packaging\licenses\msys2\<package> holds the texts from their source packages.
$VendoredLicences = Join-Path $root 'packaging\licenses\msys2'
# ANGLE's own files come from gpu\angle-runtime.txt: SDL loads them by name, so no import table leads to them.
$AnglePin = Read-AnglePin
$AngleLicence = 'licenses\angleproject\LICENSE'
$AngleLicenceSha256 = ($AnglePin.Files | Where-Object { $_.Name -eq 'LICENSE' }).Sha256
# The licence folders of what libGLESv2.dll has compiled in.
$AngleLinkedLicences = @('spirv-tools', 'vulkan-loader', 'VulkanMemoryAllocator', 'xxhash')

# One program opens the launcher and runs the game; trg-updater.exe replaces it during a self-update.
$Programs = @('13_sentinels_aegis_rim.exe', 'trg-updater.exe')
$RootFiles = @('13_sentinels_aegis_rim.exe', 'trg-updater.exe', 'README.txt', 'LICENSE.txt')
$RetiredPrograms = @('13_sentinels_launcher.exe')
# The installed updater refuses a later package without these (required_staged_files in launcher\update_config.cpp).
$UpdaterRequiredFiles = @('13_sentinels_aegis_rim.exe', 'trg-updater.exe', 'SDL3.dll', 'libc++.dll')
$AssetFiles = @('assets\launcher\header-art.png', 'assets\launcher\sponsor-heart.png')
$ForbiddenNames = @('game', 'user', 'logs', 'cache', 'build', 'prepared', 'extracted', 'image', 'work', 'trophy', 'savedata', 'sce_sys', 'sce_module',
    'eboot.bin', 'param.sfo', 'tsr.ini', 'boot.bin', 'content.bin', 'image.json', 'imports.json', 'bug_reports.json', 'symbols')
$ForbiddenPatterns = @('*.pkg', '*.pdb', '*.debug', '*.log', '*.dmp', '*.ini', '*.bin', '*.dat', '*.self', '*.sprx', '*.prx',
    '*.elf', '*.cpk', '*.sfo', '*.json', '*.spv', '*.pipeline_cache', '*.obj', '*.o', '*.a', '*.lib', '*.tmp', '*.bak',
    '*.sav', '*.trp', '*.undo', '*.env', '*.pem', '*.key', '*.py', '*.ps1', '*.c', '*.cpp', '*.h')
# File signatures of PS4 packages, SELF/ELF executables and CRI archives.
$ForbiddenMagic = @{ '7F434E54' = 'PS4 package'; '4F153D1D' = 'PS4 SELF'; '7F454C46' = 'ELF executable'; '43504B20' = 'CPK archive'; '00505346' = 'PARAM.SFO' }

# Every installed release refuses an update whose ZIP holds a path its IsProtectedRelativePath matches.
$UpdaterRules = Get-Content -LiteralPath (Join-Path $root 'launcher\updater\update_paths.cpp') -Raw
function Get-UpdaterList([string]$Name) {
    if ($UpdaterRules -notmatch "(?s)$Name\[\] = \{(.*?)\};") { Stop-Tool "$Name not found in launcher\updater\update_paths.cpp" }
    @([regex]::Matches($Matches[1], '"([^"]+)"') | ForEach-Object { $_.Groups[1].Value })
}
$ProtectedNames = @(Get-UpdaterList 'kProtectedNames') + @(Get-UpdaterList 'kProtectedFiles')
$ProtectedExtensions = Get-UpdaterList 'kProtectedExtensions'
if ($UpdaterRules -notmatch 'kProtectedPrefix = "([^"]+)"') { Stop-Tool 'kProtectedPrefix not found in launcher\updater\update_paths.cpp' }
$ProtectedPrefix = $Matches[1]
function Test-UpdaterProtected([string]$Relative) {
    $segments = $Relative.ToLowerInvariant() -split '\\'
    foreach ($segment in $segments) {
        if ($segment.StartsWith($ProtectedPrefix) -or $ProtectedNames -contains $segment) { return $true }
    }
    return $ProtectedExtensions -contains [IO.Path]::GetExtension($segments[-1])
}

$Latin1 = [Text.Encoding]::GetEncoding(28591)
$LocalText = New-Object System.Collections.Generic.List[string]
foreach ($path in @($root, $env:USERPROFILE)) {
    if ($path) { $LocalText.Add($path); $LocalText.Add($path.Replace('\', '/')) }
}
foreach ($word in @('VisualStudio', 'DEBUG_SAULO', 'gow3', 'God of War', 'referencias-ps4', 'build\cmake', 'build/cmake',
        'BEGIN PRIVATE KEY', 'BEGIN RSA PRIVATE KEY', 'BEGIN OPENSSH PRIVATE KEY', 'github_pat_', 'TSR_BUG_REPORT_ADMIN_TOKEN')) {
    $LocalText.Add($word)
}
$LocalNeedles = foreach ($text in $LocalText) { $text; $Latin1.GetString([Text.Encoding]::Unicode.GetBytes($text)) }

# Adds what ANGLE's DLLs in $AngleDir load from $Dir.
function Add-AngleDlls($Found, [string]$AngleDir, [string]$Dir) {
    foreach ($file in Get-AngleDlls $AnglePin) {
        $path = Join-Path $AngleDir $file.Name
        if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { continue }
        $closure = Get-DllClosure $path $Dir $objdump
        foreach ($dllName in $closure.Keys) { if (-not $Found.Contains($dllName)) { $Found[$dllName] = $closure[$dllName] } }
    }
}

function Get-PackageInfo([string]$Short) {
    $name = $packagePrefix + $Short
    $query = & $pacman -Q $name 2>$null
    if ($LASTEXITCODE -ne 0) { Stop-Tool "MSYS2 package $name is not installed" }
    $version = ($query -split ' ')[1]
    $fields = @{}
    $key = $null
    foreach ($line in Get-Content -LiteralPath (Join-Path $pacmanDb "$name-$version\desc")) {
        if ($line -match '^%(\w+)%$') { $key = $Matches[1]; $fields[$key] = @() }
        elseif ($line -and $key) { $fields[$key] += $line }
    }
    $base = if ($fields.ContainsKey('BASE')) { $fields['BASE'][0] } else { $name }
    $licenses = @(& $pacman -Ql $name | ForEach-Object { ($_ -split ' ', 2)[1] } |
        Where-Object { $_ -match '/share/licenses/.+[^/]$' })
    return @{
        Short = $Short; Version = $version; License = ($fields['LICENSE'] -join ' ') -replace 'spdx:', ''
        Source = "https://mirror.msys2.org/mingw/sources/$base-$version.src.tar.zst"; Licenses = $licenses
    }
}

function Test-ReleaseFolder([string]$Dir) {
    $problems = New-Object System.Collections.Generic.List[string]
    if (-not (Test-Path -LiteralPath $Dir -PathType Container)) { Stop-Tool "Not a folder: $Dir" }
    $base = (Resolve-Path -LiteralPath $Dir).Path.TrimEnd('\')
    $exe = Join-Path $base '13_sentinels_aegis_rim.exe'
    $dlls = if (Test-Path -LiteralPath $exe) { Get-DllClosure $exe $base $objdump } else { [ordered]@{} }
    foreach ($program in $Programs | Select-Object -Skip 1) {
        $path = Join-Path $base $program
        if (-not (Test-Path -LiteralPath $path)) { continue }
        $programDlls = Get-DllClosure $path $base $objdump
        foreach ($dllName in $programDlls.Keys) { if (-not $dlls.Contains($dllName)) { $dlls[$dllName] = $programDlls[$dllName] } }
    }
    foreach ($file in Get-AngleDlls $AnglePin) {
        $path = Join-Path $base $file.Name
        if (Test-Path -LiteralPath $path -PathType Leaf) { $dlls[$file.Name.ToLowerInvariant()] = $path }
    }
    Add-AngleDlls $dlls $base $base
    $loaded = @($Programs | ForEach-Object { Join-Path $base $_ } | Where-Object { Test-Path -LiteralPath $_ }) + @($dlls.Values)
    foreach ($problem in Get-VulkanImportProblems $loaded $objdump) { $problems.Add($problem) }
    foreach ($problem in Get-AngleRuntimeProblems $base $AnglePin { param($path) Get-Imports $path $objdump }) { $problems.Add($problem) }
    if (-not (Test-Sha256 (Join-Path $base $AngleLicence) $AngleLicenceSha256)) { $problems.Add("missing or stale: $AngleLicence") }
    foreach ($folder in $AngleLinkedLicences) {
        if (-not (Get-ChildItem -LiteralPath (Join-Path $base "licenses\$folder") -File -ErrorAction SilentlyContinue)) { $problems.Add("missing licence: licenses\$folder") }
    }
    foreach ($program in $Programs) {
        $path = Join-Path $base $program
        if (-not (Test-Path -LiteralPath $path)) { continue }
        foreach ($name in (Get-DllClosure $path $bin $objdump).Keys) {
            if (-not $dlls.Contains($name)) { $problems.Add("missing DLL: $name") }
        }
        $subsystem = Get-PeSubsystem $path
        if ($subsystem -ne 2) { $problems.Add("$program is not a Windows GUI program (PE subsystem $subsystem): it would open a console window") }
    }
    foreach ($retired in $RetiredPrograms) {
        if (Test-Path -LiteralPath (Join-Path $base $retired)) { $problems.Add("separate launcher executable: $retired (13_sentinels_aegis_rim.exe opens the launcher)") }
    }
    foreach ($item in Get-ChildItem -LiteralPath $base -Recurse -Force) {
        $relative = $item.FullName.Substring($base.Length + 1)
        $parts = $relative -split '\\'
        if ($ForbiddenNames -contains $item.Name) { $problems.Add("forbidden name: $relative") }
        if (-not $item.PSIsContainer -and (Test-UpdaterProtected $relative)) { $problems.Add("the updater would refuse a package holding: $relative") }
        # Licence texts have names such as COPYING.LIB; the folder is still checked for programs and content below.
        foreach ($pattern in $ForbiddenPatterns) {
            if ($parts[0] -ne 'licenses' -and $item.Name -like $pattern) { $problems.Add("forbidden file type: $relative") }
        }
        if ($parts.Count -eq 1) {
            if ($item.PSIsContainer) {
                if ($item.Name -notin @('licenses', 'assets')) { $problems.Add("unexpected folder: $relative") }
            } elseif ($RootFiles -notcontains $item.Name -and -not $dlls.Contains($item.Name.ToLowerInvariant())) {
                $problems.Add("unexpected file: $relative")
            }
        } elseif ($parts[0] -eq 'assets') {
            if ($item.PSIsContainer) {
                if ($relative -ne 'assets\launcher') { $problems.Add("unexpected folder: $relative") }
            } elseif ($AssetFiles -notcontains $relative) {
                $problems.Add("unexpected item: $relative")
            }
        } elseif ($parts[0] -ne 'licenses' -or $item.Name -like '*.exe' -or $item.Name -like '*.dll') {
            $problems.Add("unexpected item: $relative")
        }
        if ($item.PSIsContainer) { continue }
        $bytes = [IO.File]::ReadAllBytes($item.FullName)
        if ($bytes.Length -ge 4) {
            $magic = -join ($bytes[0..3] | ForEach-Object { $_.ToString('X2') })
            if ($ForbiddenMagic.ContainsKey($magic)) { $problems.Add("$($ForbiddenMagic[$magic]): $relative") }
        }
        $text = $Latin1.GetString($bytes)
        foreach ($needle in $LocalNeedles) {
            if ($text.IndexOf($needle, [StringComparison]::OrdinalIgnoreCase) -ge 0) {
                $problems.Add("local path, secret or stale name in $relative"); break
            }
        }
    }
    foreach ($leaf in $RootFiles + @('licenses\THIRD-PARTY-LICENSES.txt', 'licenses\MSYS2-PACKAGES.txt', 'licenses\NotoSansTC\LICENSE-NotoSansTC.txt',
            'licenses\LibAtrac9\LICENSE', 'licenses\ffmpeg\COPYING.GPLv3')) {
        if (-not (Test-Path -LiteralPath (Join-Path $base $leaf) -PathType Leaf)) { $problems.Add("missing: $leaf") }
    }
    foreach ($asset in $AssetFiles) {
        if (-not (Test-Path -LiteralPath (Join-Path $base $asset) -PathType Leaf)) { $problems.Add("missing: $asset") }
    }
    foreach ($required in $UpdaterRequiredFiles) {
        if (-not (Test-Path -LiteralPath (Join-Path $base $required) -PathType Leaf)) { $problems.Add("missing for the updater: $required") }
    }
    return $problems
}

function Write-Problems($Problems) {
    Write-Host ''
    Write-Host 'RELEASE CHECK FAILED' -ForegroundColor Red
    foreach ($problem in $Problems) { Write-Host "  $problem" -ForegroundColor Red }
}

function Write-Text([string]$Path, [string]$Text) {
    [IO.File]::WriteAllText($Path, ($Text -replace "\r?\n", "`r`n"), (New-Object Text.UTF8Encoding $false))
}

# The files of a folder by path, as the lines of tools/package-linux.sh: kind, permissions, size, SHA-256, path.
function Get-FolderFiles([string]$Dir) {
    $base = (Resolve-Path -LiteralPath $Dir).Path.TrimEnd('\')
    $files = @{}
    foreach ($file in Get-ChildItem -LiteralPath $base -Recurse -Force -File) {
        $path = $file.FullName.Substring($base.Length + 1).Replace('\', '/')
        $files[$path] = "file`t-`t$($file.Length)`t$((Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash.ToLowerInvariant())`t$path"
    }
    return $files
}
function Get-FolderDifferences([string]$Expected, [string]$Actual) {
    $first, $second = (Get-FolderFiles $Expected), (Get-FolderFiles $Actual)
    foreach ($path in @(@($first.Keys) + @($second.Keys) | Sort-Object -Unique)) { if ($first[$path] -cne $second[$path]) { $path } }
}
function Write-PackageRecord([string]$File, [string]$Zip, [string]$Dir, [string[]]$Origins = @()) {
    $files = Get-FolderFiles $Dir
    [string[]]$paths = $files.Keys
    [Array]::Sort($paths, [StringComparer]::Ordinal)
    $package = "package`t-`t$((Get-Item -LiteralPath $Zip).Length)`t$((Get-FileHash -LiteralPath $Zip -Algorithm SHA256).Hash.ToLowerInvariant())`t$(Split-Path $Zip -Leaf)"
    [void][IO.Directory]::CreateDirectory((Split-Path $File))
    [IO.File]::WriteAllLines($File, [string[]](@($package) + @($paths | ForEach-Object { $files[$_] }) + $Origins))
}

# Extracts a finished ZIP into an empty folder; what is wrong with the file itself stops everything.
function Expand-ReleaseZip([string]$Zip, [string]$To) {
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    $leaf = Split-Path $Zip -Leaf
    if ($leaf -cnotmatch '^(13SentinelsAegisRimPC-v(\d+\.\d+\.\d+)-windows-x64)\.zip$') { Stop-Tool "$leaf is not the name of a release ZIP" }
    $top, $zipVersion = $Matches[1], $Matches[2]
    $sum = "$((Get-FileHash -LiteralPath $Zip -Algorithm SHA256).Hash.ToLowerInvariant())  $leaf"
    if (-not (Test-Path -LiteralPath "$Zip.sha256" -PathType Leaf) -or [IO.File]::ReadAllText("$Zip.sha256").TrimEnd() -cne $sum) { Stop-Tool "$leaf.sha256 is missing or does not match the ZIP" }
    $archive = [IO.Compression.ZipFile]::OpenRead($Zip)
    try {
        $seen = New-Object 'Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase)
        foreach ($entry in $archive.Entries) {
            $name = $entry.FullName
            if ($name -match '^[\\/]|(^|/)\.\.?(/|$)|:|\\|/$' -or -not $name.StartsWith("$top/")) { Stop-Tool "The ZIP holds an unsafe or unexpected entry: $name" }
            if (-not $seen.Add($name)) { Stop-Tool "The ZIP holds an entry twice: $name" }
            $target = Join-Path $To $name.Substring($top.Length + 1).Replace('/', '\')
            [void][IO.Directory]::CreateDirectory((Split-Path $target))
            [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $target, $false)
        }
    } finally { $archive.Dispose() }
    $exe = Get-Item -LiteralPath (Join-Path $To '13_sentinels_aegis_rim.exe') -ErrorAction SilentlyContinue
    if ($exe -and $exe.VersionInfo.ProductVersion -ne $zipVersion) { Stop-Tool "$leaf holds version '$($exe.VersionInfo.ProductVersion)' of the program" }
}

# The ZIP as it is, checked like a staged folder. $Use gets the folder with its files, which goes afterwards.
function Use-ReleaseZip([string]$Zip, [scriptblock]$Use) {
    $Zip = (Resolve-Path -LiteralPath $Zip -ErrorAction Stop).Path
    $folder = Join-Path ([IO.Path]::GetTempPath()) ('tsr-zip-' + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory $folder | Out-Null
    try {
        Expand-ReleaseZip $Zip $folder
        $problems = @(Test-ReleaseFolder $folder)
        if ($problems.Count) { Write-Problems $problems; Stop-Tool "$(Split-Path $Zip -Leaf) did not pass the release checks" }
        & $Use $Zip $folder
    } finally { Remove-Item -LiteralPath $folder -Recurse -Force -ErrorAction SilentlyContinue }
}

if ($VerifyOnly -and (Test-Path -LiteralPath $VerifyOnly -PathType Leaf)) {
    Use-ReleaseZip $VerifyOnly {
        param($zip, $folder)
        if ($RecordFile) { Write-PackageRecord $RecordFile $zip $folder }
        Write-Ok "Release ZIP is clean (read only, nothing was started): $zip"
    }
    return
}
if ($VerifyOnly) {
    $problems = @(Test-ReleaseFolder $VerifyOnly)
    if ($problems.Count) { Write-Problems $problems; exit 1 }
    Write-Ok "Release folder is clean: $VerifyOnly"
    return
}

$cmake = Get-Content -LiteralPath (Join-Path $root 'CMakeLists.txt') -Raw
if ($cmake -notmatch '(?m)^project\(thirteen_sentinels_aegis_rim_pc VERSION ([0-9]+\.[0-9]+\.[0-9]+)') { Stop-Tool 'project VERSION not found in CMakeLists.txt' }
$version = $Matches[1]
$name = "13SentinelsAegisRimPC-v$version-windows-x64"
$dist = if ($OutputFolder) { [IO.Path]::GetFullPath($OutputFolder) } else { Join-Path $root 'dist' }
$stage = Join-Path $dist $name
$symbols = Join-Path $dist "$name-symbols"
$zip = Join-Path $dist "$name.zip"
$shaFile = Join-Path $dist "$name.zip.sha256"

if (-not $RecordFile) { $RecordFile = Join-Path $root 'build\release\package-record-windows.txt' }
if ($Compare) {
    $Compare = (Resolve-Path -LiteralPath $Compare -ErrorAction Stop).Path
    $SkipBuild = $true
    $dist = Join-Path $root 'build\release\compare'
    $stage, $symbols = (Join-Path $dist $name), (Join-Path $dist "$name-symbols")
    $zip, $shaFile = (Join-Path $dist "$name.zip"), (Join-Path $dist "$name.zip.sha256")
}

# Where the shipped files come from and which tools made them, for the record of the package.
$origins = New-Object Collections.Generic.List[string]
function Add-Origin([string]$Path, [string]$Text) { $origins.Add("origin`t-`t-`t$Text`t$($Path.Replace('\', '/'))") }
function Add-ToolVersion([string]$Tool, [string]$Text) { $origins.Add("tool`t-`t-`t$Text`t$Tool") }
# Pacman keeps the SHA-256 of every file it installed: a library that was changed afterwards is not the package's.
$installed = @{}
function Get-InstalledVersion([string]$Package) {
    if (-not $installed.Count) { foreach ($line in & $pacman -Q) { $name, $version = $line -split ' '; $installed[$name] = $version } }
    return $installed[$Package]
}
function Get-InstalledSha256([string]$Package, [string]$Path) {
    $gzip = New-Object IO.Compression.GZipStream([IO.File]::OpenRead((Join-Path $pacmanDb "$Package-$(Get-InstalledVersion $Package)\mtree")), [IO.Compression.CompressionMode]::Decompress)
    $reader = New-Object IO.StreamReader($gzip)
    try { $list = $reader.ReadToEnd() } finally { $reader.Dispose() }
    if ($list -match "(?m)^\.$([regex]::Escape($Path)) .*sha256digest=([0-9a-f]{64})") { return $Matches[1] }
}

Write-Step "13 Sentinels: Aegis Rim PC Port $version - Windows release package (local only)"
if (-not $SkipBuild) {
    $build = @{}
    if ($Clean) { $build.Clean = $true }
    & (Join-Path $PSScriptRoot 'build.ps1') @build
    if ($LASTEXITCODE -ne 0) { Stop-Tool 'Build failed' }
}
if ($SkipTests) {
    # A dry run cannot tell: CMake's folder checks end it early.
    $said = @(& (Join-Path $bin 'ninja.exe') -C (Join-Path $root 'build\cmake\clang64') tsr_game)
    $said | Out-Host
    if ($LASTEXITCODE -ne 0 -or -not ($said -match '^ninja: no work to do')) { Stop-Tool 'The programs are older than the sources: Ninja still had something to build' }
}
if (-not (Test-Path -LiteralPath $loader)) { Stop-Tool "Missing $loader (run without -SkipBuild)" }
if (-not (Test-Path -LiteralPath $updater)) { Stop-Tool "Missing $updater (run without -SkipBuild)" }
$built = (Get-Item -LiteralPath $loader).VersionInfo.ProductVersion
if ($built -ne $version) { Stop-Tool "13_sentinels_aegis_rim.exe is version $built, CMakeLists.txt says $version (run without -SkipBuild)" }
# The same as launcher\embed_files.cmake puts into the program.
function Get-ResourceStamp([string[]]$Files) {
    [string[]]$lines = foreach ($file in $Files) { '{0} {1}' -f (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash.ToLowerInvariant(), (Split-Path -Leaf $file) }
    [Array]::Sort($lines, [StringComparer]::Ordinal)
    $bytes = [Text.Encoding]::UTF8.GetBytes(($lines -join "`n") + "`n")
    [BitConverter]::ToString([Security.Cryptography.SHA256]::Create().ComputeHash($bytes)).Replace('-', '').ToLowerInvariant()
}
$program = $Latin1.GetString([IO.File]::ReadAllBytes($loader))
$language = Join-Path $root 'localization\pt-BR'
$stamps = @{
    kPortugueseCorpusFiles = @(Join-Path $language 'language.json') + @(Get-ChildItem (Join-Path $language 'texts\*.json'), (Join-Path $language 'sources\*.json')).FullName
    kPortugueseVisualFiles = @(Get-ChildItem (Join-Path $language 'visual\*.pic')).FullName
}
foreach ($list in $stamps.Keys) {
    if (-not $program.Contains("$list $(Get-ResourceStamp $stamps[$list])")) { Stop-Tool '13_sentinels_aegis_rim.exe has another Portuguese (Brazil) translation than localization\pt-BR (run without -SkipBuild)' }
}
if (-not $program.Contains('"released": true,')) { Stop-Tool '13_sentinels_aegis_rim.exe does not offer the Portuguese (Brazil) translation (localization\pt-BR\language.json)' }

New-Item -ItemType Directory -Force $dist | Out-Null
foreach ($old in @($stage, $symbols, $zip, $shaFile, (Join-Path $dist "$name.sha256"))) {
    if (Test-Path -LiteralPath $old) { Remove-Item -LiteralPath $old -Recurse -Force }
}
$licenses = Join-Path $stage 'licenses'
New-Item -ItemType Directory $stage, $licenses, $symbols | Out-Null

Write-Step 'Staging 13_sentinels_aegis_rim.exe without debug information'
$debugFile = Join-Path $symbols '13_sentinels_aegis_rim.debug'
& $objcopy --only-keep-debug $loader $debugFile
if ($LASTEXITCODE -ne 0) { Stop-Tool 'llvm-objcopy --only-keep-debug failed' }
& $objcopy --strip-debug "--add-gnu-debuglink=$debugFile" $loader (Join-Path $stage '13_sentinels_aegis_rim.exe')
if ($LASTEXITCODE -ne 0) { Stop-Tool 'llvm-objcopy --strip-debug failed' }

Add-Origin '13_sentinels_aegis_rim.exe' "build/cmake/clang64/bin/13_sentinels_aegis_rim.exe, sha256 $((Get-FileHash -LiteralPath $loader -Algorithm SHA256).Hash.ToLowerInvariant()), without debug information"

Write-Step 'Staging trg-updater.exe without debug information'
$updaterDebug = Join-Path $symbols 'trg-updater.debug'
& $objcopy --only-keep-debug $updater $updaterDebug
if ($LASTEXITCODE -ne 0) { Stop-Tool 'llvm-objcopy --only-keep-debug failed on trg-updater.exe' }
& $objcopy --strip-debug "--add-gnu-debuglink=$updaterDebug" $updater (Join-Path $stage 'trg-updater.exe')
if ($LASTEXITCODE -ne 0) { Stop-Tool 'llvm-objcopy --strip-debug failed on trg-updater.exe' }

Add-Origin 'trg-updater.exe' "build/cmake/clang64/bin/trg-updater.exe, sha256 $((Get-FileHash -LiteralPath $updater -Algorithm SHA256).Hash.ToLowerInvariant()), without debug information"

Write-Step 'Staging the DLLs it loads'
$angleRuntime = Sync-AngleRuntime $bin
$dlls = Get-DllClosure $loader $bin $objdump
$updaterDlls = Get-DllClosure $updater $bin $objdump
foreach ($dllName in $updaterDlls.Keys) { if (-not $dlls.Contains($dllName)) { $dlls[$dllName] = $updaterDlls[$dllName] } }
Add-AngleDlls $dlls $angleRuntime $bin
$owners = [ordered]@{}
foreach ($dll in $dlls.Values) {
    $owner = & $pacman -Qqo $dll.Substring($msys.Length).Replace('\', '/') 2>$null
    if ($LASTEXITCODE -ne 0 -or -not $owner) { Stop-Tool "No MSYS2 package owns $dll" }
    $short = $owner.Substring($packagePrefix.Length)
    if ($DllPackages -notcontains $short) {
        Stop-Tool "$(Split-Path $dll -Leaf) comes from $owner, which is not in packaging\licenses\THIRD-PARTY-LICENSES.txt"
    }
    if (-not $owners.Contains($short)) { $owners[$short] = @() }
    $owners[$short] += Split-Path $dll -Leaf
    if ((Get-InstalledSha256 $owner $dll.Substring($msys.Length).Replace('\', '/')) -cne (Get-FileHash -LiteralPath $dll -Algorithm SHA256).Hash.ToLowerInvariant()) {
        Stop-Tool "$dll is not the file that the package $owner installed"
    }
    Copy-Item -LiteralPath $dll $stage
    Add-Origin (Split-Path $dll -Leaf) "MSYS2 package $owner $(Get-InstalledVersion $owner)"
}
foreach ($file in Get-AngleDlls $AnglePin) {
    Copy-Item -LiteralPath (Join-Path $angleRuntime $file.Name) $stage
    Add-Origin $file.Name "ANGLE $($AnglePin.version), pinned by gpu/angle-runtime.txt"
}

Write-Step 'Staging the licences'
Copy-Item -LiteralPath (Join-Path $root 'LICENSE') (Join-Path $stage 'LICENSE.txt')
Copy-Item -LiteralPath (Join-Path $root 'packaging\licenses\THIRD-PARTY-LICENSES.txt') $licenses
foreach ($component in $BuiltInLicenses.Keys) {
    $source = Join-Path $root $BuiltInLicenses[$component]
    if (-not (Test-Path -LiteralPath $source -PathType Leaf)) { Stop-Tool "Missing licence file: $source" }
    New-Item -ItemType Directory -Force (Join-Path $licenses $component) | Out-Null
    Copy-Item -LiteralPath $source (Join-Path $licenses $component)
    Add-Origin "licenses\$component\$(Split-Path $source -Leaf)" $BuiltInLicenses[$component].Replace('\', '/')
}
$manifest = New-Object System.Collections.Generic.List[string]
$manifest.Add("MSYS2 CLANG64 packages in 13_sentinels_aegis_rim.exe $version and next to it. Source packages: the URL on each line.")
foreach ($short in @($owners.Keys) + $StaticPackages) {
    $info = Get-PackageInfo $short
    if ($info.Licenses.Count -eq 0) {
        $vendored = Join-Path $VendoredLicences $short
        if (-not (Get-ChildItem -LiteralPath $vendored -File -ErrorAction SilentlyContinue)) {
            Stop-Tool "MSYS2 package $short installs no licence file and packaging\licenses\msys2\$short has none"
        }
        Copy-Item -LiteralPath $vendored (Join-Path $licenses $short) -Recurse
        foreach ($file in Get-ChildItem -LiteralPath $vendored -Recurse -File) { Add-Origin "licenses\$short\$($file.FullName.Substring($vendored.Length + 1))" "packaging/licenses/msys2/$short" }
    }
    foreach ($file in $info.Licenses) {
        $relative = $file.Substring($file.IndexOf('/share/licenses/') + '/share/licenses/'.Length).Replace('/', '\')
        $target = Join-Path $licenses $relative
        New-Item -ItemType Directory -Force (Split-Path $target -Parent) | Out-Null
        Copy-Item -LiteralPath (Join-Path $prefix ($file.Substring($file.IndexOf('/share/licenses/') + 1))) $target
        Add-Origin "licenses\$relative" "MSYS2 package $packagePrefix$short $($info.Version)"
    }
    $use = if ($owners.Contains($short)) { $owners[$short] -join ', ' } else { 'compiled in' }
    $manifest.Add('')
    $manifest.Add("$short $($info.Version) ($use)")
    $manifest.Add("  Licence: $($info.License)")
    $manifest.Add("  Source:  $($info.Source)")
}
New-Item -ItemType Directory -Force (Split-Path (Join-Path $stage $AngleLicence) -Parent) | Out-Null
Copy-Item -LiteralPath (Join-Path $angleRuntime 'LICENSE') (Join-Path $stage $AngleLicence)
$manifest.Add('')
$manifest.Add("angleproject $($AnglePin.version) ($((Get-AngleDlls $AnglePin | ForEach-Object { $_.Name }) -join ', '))")
$manifest.Add('  Licence: BSD-3-Clause')
$manifest.Add("  Source:  https://repo.msys2.org/mingw/sources/mingw-w64-angleproject-$($AnglePin.version).src.tar.zst")
$manifest.Add("  Upstream revision: $($AnglePin.revision)")
Write-Text (Join-Path $licenses 'MSYS2-PACKAGES.txt') (($manifest -join "`n") + "`n")
$readme = (Read-Utf8 (Join-Path $root 'packaging\README.txt')).Replace('@VERSION@', $version)
Write-Text (Join-Path $stage 'README.txt') $readme

Add-Origin 'LICENSE.txt' 'LICENSE'
Add-Origin 'licenses\THIRD-PARTY-LICENSES.txt' 'packaging/licenses/THIRD-PARTY-LICENSES.txt'
Add-Origin $AngleLicence "ANGLE $($AnglePin.version), pinned by gpu/angle-runtime.txt"
Add-Origin 'licenses\MSYS2-PACKAGES.txt' 'written by tools/package.ps1'
Add-Origin 'README.txt' 'packaging/README.txt'

Write-Step 'Staging the launcher images'
$asset_dir = Join-Path $stage 'assets\launcher'
New-Item -ItemType Directory -Force $asset_dir | Out-Null
foreach ($image in @('header-art.png', 'sponsor-heart.png')) {
    $source = Join-Path $root "assets\launcher\$image"
    if (-not (Test-Path -LiteralPath $source -PathType Leaf)) { Stop-Tool "Missing launcher image: $source" }
    Copy-Item -LiteralPath $source $asset_dir
    Add-Origin "assets\launcher\$image" "assets/launcher/$image"
}
Add-ToolVersion 'clang' (& (Join-Path $bin 'clang.exe') --version | Select-Object -First 1)
Add-ToolVersion 'llvm-objcopy' ("$(& $objcopy --version | Select-String 'version' | Select-Object -First 1)".Trim())
Add-ToolVersion 'cmake' (& (Join-Path $bin 'cmake.exe') --version | Select-Object -First 1)
Add-ToolVersion 'ninja' (& (Join-Path $bin 'ninja.exe') --version)
Add-ToolVersion 'PowerShell' "$($PSVersionTable.PSVersion)"

Write-Step 'Checking the release folder'
$problems = @(Test-ReleaseFolder $stage)
if ($problems.Count) { Write-Problems $problems; Stop-Tool 'The staging folder holds files that must not be released' }
if ($Compare) {
    Write-Step 'Comparing with the finished ZIP'
    try {
        Use-ReleaseZip $Compare {
            param($finished, $folder)
            $different = @(Get-FolderDifferences $stage $folder)
            if ($different.Count) { Stop-Tool "The existing build does not give the files of $(Split-Path $finished -Leaf): $(@($different | Select-Object -First 8) -join ', ')" }
            Write-PackageRecord $RecordFile $finished $folder $origins
        }
    } finally { Remove-Item -LiteralPath $dist -Recurse -Force -ErrorAction SilentlyContinue }
    Write-Ok 'The existing build gives exactly the files of the ZIP'
    return
}

Write-Step 'Writing the ZIP'
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$files = @(Get-ChildItem -LiteralPath $stage -Recurse -File |
    Sort-Object { $_.FullName.Substring($stage.Length + 1).Replace('\', '/') })
$stream = [IO.File]::Open($zip, [IO.FileMode]::CreateNew)
try {
    $archive = New-Object IO.Compression.ZipArchive($stream, [IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($file in $files) {
            $entry = "$name/" + $file.FullName.Substring($stage.Length + 1).Replace('\', '/')
            [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $file.FullName, $entry,
                [IO.Compression.CompressionLevel]::Optimal)
        }
    } finally { $archive.Dispose() }
} finally { $stream.Dispose() }
$archive = [IO.Compression.ZipFile]::OpenRead($zip)
try { $entries = @($archive.Entries | ForEach-Object { $_.FullName }) } finally { $archive.Dispose() }
$expected = @($files | ForEach-Object { "$name/" + $_.FullName.Substring($stage.Length + 1).Replace('\', '/') })
if (Compare-Object $expected $entries) { Stop-Tool 'The ZIP does not hold exactly the staged files' }
if ($entries | Where-Object { $_ -match '^[\\/]|\.\.|:|\\' }) { Stop-Tool 'The ZIP holds an unsafe entry name' }
$hash = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant()
Write-Text $shaFile "$hash  $name.zip`n"
Write-PackageRecord $RecordFile $zip $stage $origins

function Format-Size([long]$Bytes) { '{0:N1} MB' -f ($Bytes / 1MB) }
$dllBytes = ($dlls.Values | ForEach-Object { (Get-Item -LiteralPath $_).Length } | Measure-Object -Sum).Sum
$stageBytes = ($files | Measure-Object -Property Length -Sum).Sum
Write-Host ''
Write-Host 'RELEASE PACKAGE READY (nothing was published)' -ForegroundColor Green
Write-Host "  Folder:   $stage ($(Format-Size $stageBytes), $($files.Count) files)"
Write-Host "  ZIP:      $zip ($(Format-Size (Get-Item -LiteralPath $zip).Length))"
Write-Host "  Windows ZIP SHA-256:                $hash"
foreach ($program in @('13_sentinels_aegis_rim.exe', 'trg-updater.exe')) {
    Write-Host ("  {0} SHA-256: {1}" -f $program.PadRight(28), (Get-FileHash -LiteralPath (Join-Path $stage $program) -Algorithm SHA256).Hash.ToLowerInvariant())
}
Write-Host '  Scans:    this ZIP and the AppImage, the two files players download (docs\RELEASE_SECURITY.md); uploads are manual'
Write-Host "  Symbols:  $symbols (not in the package)"
Write-Host "  Loader:   $(Format-Size (Get-Item -LiteralPath $loader).Length) built, $(Format-Size (Get-Item -LiteralPath (Join-Path $stage '13_sentinels_aegis_rim.exe')).Length) packaged"
Write-Host "  DLLs:     $($dlls.Count), $(Format-Size $dllBytes)"
