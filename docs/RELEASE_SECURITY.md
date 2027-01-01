# Release security checks

A release has two files that players download, and these two are what gets scanned and reported:

| File | For |
| --- | --- |
| `13SentinelsAegisRimPC-v<version>-windows-x64.zip` | Windows |
| `13SentinelsAegisRimPC-v<version>-x86_64.AppImage` | Linux and Steam Deck |

Repackaging changes the SHA-256, so a report only counts for the exact file that gets published. The release notes give
the SHA-256 of both files and a link to the report of that SHA-256. Uploads stay manual: no script uploads, publishes or
tags anything.

## Local checks

What is inside the two packages is checked on the computer that makes them, each time they are packaged, and again at any
time without building and without starting anything from them:

```powershell
.\tools\package-release.ps1 -VerifyOnly    # both packages in dist\, their notes and their manifest; changes none of them
.\tools\package-release.ps1 -NotesOnly     # the same, and writes dist\release-notes-v<version>.md again
.\tools\package.ps1 -VerifyOnly dist\13SentinelsAegisRimPC-v<version>-windows-x64.zip
```

```sh
tools/package-linux.sh --verify-appimage dist/13SentinelsAegisRimPC-v<version>-x86_64.AppImage
```

| Checked | Windows ZIP | Linux AppImage |
| --- | --- | --- |
| The `.sha256` file beside it | yes | yes |
| Only the files a release may hold; no game data, user data, local path or secret | yes | yes |
| `13_sentinels_aegis_rim.exe` and `trg-updater.exe`: version, GUI subsystem, every DLL they load | yes | |
| The program and libraries: glibc 2.31 baseline, RPATH, every library they need | | yes |
| Permissions, links, and programs or scripts where there should be none | | yes |
| The runtime in front is the one pinned in `patches/appimage-runtime/baseline.env` | | yes |
| Nothing behind the file system, which is whole | | yes |
| Every file against the manifest | yes | yes |

Packaging writes the manifest, `build\release\package-manifest-v<version>.json`: the commit and local changes, the SHA-256
of every source, the tools with their versions, the runtime with its tag, commit and build manifest, and every file of both
packages with its size, SHA-256 and origin. A file of a package that was made without a known origin stops the release: a library has to be the file its
MSYS2 or Ubuntu package installed, or one built here from a pinned source. Packages that were made before there was a
manifest get one from `-NotesOnly`, and only when the existing builds give exactly the same files once more. `-LinuxOnly`
makes only the AppImage: of the ZIP it records what it reads, and origins only where an earlier manifest told them of that
very file. The manifest and
`maintainer-report-v<version>.txt` beside it describe the computer that made the packages, and are not published.

## Self-updater

Publish the ZIP with its `13SentinelsAegisRimPC-v<version>-windows-x64.zip.sha256` file and the AppImage with its
`13SentinelsAegisRimPC-v<version>-x86_64.AppImage.sha256` file, together, as assets of one release tagged `v<version>`
that is neither a draft nor a prerelease. Installed copies read
`https://api.github.com/repos/saulob/13-sentinels-aegis-rim-pc/releases/latest` and offer a version newer than their
own; a release without the ZIP under that exact name, or without a SHA-256 for it, is not offered or not installed.

What the updater checks before anything in the installation changes:

- Every request and redirect is HTTPS on the default port to `api.github.com`, `github.com`,
  `objects.githubusercontent.com` or `release-assets.githubusercontent.com`, without user information in the address. The
  package and checksum addresses must also start with this repository's `releases/download/` address.
- Transfers stop on a stall, after a total time limit, or when cancelled, and download to a temporary `.part` file in a
  temporary folder outside the installation. A failure removes that folder; a retry downloads again from the start.
- The ZIP must be exactly the published size and match the SHA-256 GitHub reports for the asset, or else the one in the
  published `.zip.sha256` file. A wrong or missing checksum stops the update.
- The ZIP is extracted to the temporary folder and refused if any entry is unsafe (absolute, `..`, links, reserved names)
  or protected: game data (`eboot.bin`, `sce_sys`, `.pkg`, `.cpk`, `.prx`, `CUSA19610` folders and others), user data
  (`user`, saves, trophies, `tsr.ini`, logs, caches) or archives. It must hold `13_sentinels_aegis_rim.exe`,
  `trg-updater.exe`, `SDL3.dll` and `libc++.dll`; `package.ps1` refuses to package a release without them.

The launcher then closes and `trg-updater.exe`, copied out of the installation, replaces only the files the package
holds, after backing up each one it replaces. Each new file is verified against its staged copy. If any replacement or
the restart of the launcher fails, the backed-up files are restored and the previous launcher is started again; the
helper's log is in the temporary update folder. Nothing outside the package's file list is changed or removed. The
launcher will not start the install while a game started from the same installation is still running.

The AppImage updates itself instead: the downloaded AppImage must have the published size and SHA-256 and be a type 2
AppImage. It is copied next to the installed AppImage file (`$APPIMAGE`, never its read-only mount, an extracted copy or
a folder under `/tmp/.mount_*`), given the installed file's mode plus execute permission, verified again, and renamed
over it after the old file is kept as a backup. The same file path is then started with `--launcher`; if it cannot
start, the backup is renamed back. `game`, `user` and `logs` next to the AppImage are never touched.

## Release report

| File | SHA-256 | Report |
| --- | --- | --- |
| Windows ZIP | in the release notes | `https://www.virustotal.com/gui/file/<sha256>` |
| Linux AppImage | in the release notes | `https://www.virustotal.com/gui/file/<sha256>` |

## Before publishing

Do not publish while an engine flags either file, unless the detection has been investigated to a conclusion
and that conclusion is written down.

A build of unchanged sources differs from the one before in its file times, and so in its SHA-256. Another result for such
a file says nothing about the cause of a detection and is no evidence of a fix. `build\release\replaced` keeps the
packages that were replaced, to compare them with.

Never work around a detection by packing, obfuscating or encrypting the program, by disabling a security product or
by asking players to add an exclusion.
