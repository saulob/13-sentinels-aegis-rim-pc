# Linux port

The loader, runtime and video core run natively on Linux x86-64 as on Windows: the game's own code executes on the host
CPU, the PS4 system libraries are replaced by `src/runtime_*.c`, and the renderer is the same Vulkan video core. The
Linux release is an AppImage: built and checked headlessly, not yet played through. This page lists
how it is built and packaged, what differs from Windows, and what has been verified.

## Running the AppImage

```sh
chmod +x 13SentinelsAegisRimPC-v0.2.0-x86_64.AppImage
./13SentinelsAegisRimPC-v0.2.0-x86_64.AppImage
```

It needs x86-64 and glibc 2.31 or newer. The launcher opens without Vulkan; the Vulkan renderer needs a Vulkan 1.3 loader
and driver (Ubuntu 20.04's own `libvulkan1` 1.2.131 is too old: Play explains the problem, and OpenGL can be chosen).

On the **Play** page, **Install game...** installs a
[supported](../README.md#supported-versions) base game and **Install update...** an update of the same region, each
**From PKG file...** or **From extracted folder...**: the folder with `eboot.bin`, `sce_sys/param.sfo`, `sce_module/` and
the `.CPK` archives. It holds a base game, an update alone, or a base game with an update's files already copied over it.
Its files are copied, so it can be moved or deleted once the installation is complete
([README](../README.md#installing-from-an-extracted-folder)). See also `packaging/README-linux.txt`.

The [Exclusive Brazilian Portuguese Translation](../README.md#exclusive-brazilian-portuguese-translation) is part of the
program, as on Windows: **Gameplay → Text Language → Português (Brasil)**, with nothing to download or install.

Mods and other translations are the same as on Windows: the **Mods** page installs a translation's `.pkg`, its extracted folder or a
mod folder into `user/mods` ([README](../README.md#mods-and-translations), [MODS.md](MODS.md)).

Cheats are the same too: the launcher's **Cheats** page chooses what is on at every start, and the game's cheat panel (F10) or
Options menu (F1 or L3 + R3) changes them for the session ([README](../README.md#cheats), [CHEATS.md](CHEATS.md)). On a Steam
Deck the Options menu opens with both sticks pressed in, like on any controller.

Ultrawide and other aspect ratios are the same as well ([README](../README.md#ultrawide-and-aspect-ratios),
[ULTRAWIDE.md](ULTRAWIDE.md)). For the 1280 × 800 screen of a Steam Deck, set **Aspect Ratio** to **16:10** and turn on
**True Aspect Ratio** under it, both on the **Display** page: the scenes then show more above and below instead of black
bars. This has not been tried on a Steam Deck yet.

A version that is not supported is refused with a technical report, as on Windows: **View diagnostics**, **Save report**
(into `logs/reports/`) and **Open Bug Report** on the Play page. That report is all that is needed, never the game's files
([README](../README.md#not-supported-yet-and-executable-not-recognized)).

| Data | Where |
| --- | --- |
| `game/` (installed builds, boot images), `user/` (`tsr.ini`, `mods/`, saves, trophies, Trophy Key, shader cache, `bug_reports.json`), `logs/` | next to the AppImage file (`$APPIMAGE`) |
| the same, when that folder is not writable | `$XDG_DATA_HOME/13SentinelsAegisRimPC` (default `~/.local/share/13SentinelsAegisRimPC`) |
| any other folder | `TSR_PORTABLE_DIR` |

The AppImage's own mount is read-only and nothing is written into it (`launcher/paths.cpp`). Without FUSE the
runtime unpacks the AppImage into a private folder under `/tmp`, runs it from there with the same arguments, passes
termination signals on, returns its exit status and removes the folder; `$APPIMAGE` still names the original file, so
the data stays next to it. `APPIMAGE_EXTRACT_AND_RUN=1` forces that mode.

## Building

Releases are built on Ubuntu 20.04, whose glibc 2.31 is the oldest the AppImage runs on. `packaging/linux/ci-deps.sh`
prepares a clean 20.04 system as root (the same environment as Dragon's Crown Pro PC's: Clang 20, the GCC 14
C++ library, CMake 3.31.8, and pinned, checksum-verified builds of what 20.04 lacks in `/usr/local`: Vulkan headers, VMA,
glslang, Boost headers, fmt, Zydis, xxHash, robin-map, OpenSSL 3.5, SDL 3.4.16, and the libdecor and PipeWire headers SDL
needs). The shared WSL2 distribution `UbuntuBuild` (below) already has these tools.

FFmpeg is not taken from the distribution: `tools/build-ffmpeg-linux.sh` builds the release pinned in
`packaging/linux/ffmpeg.env` (8.1.1, the version the Windows build gets from MSYS2; the tarball is signed by the FFmpeg
release key and pinned by SHA-256) into `build/deps/linux/ffmpeg`, with a pinned nasm for its x86 code. It is a shared,
LGPL-2.1 build of libavcodec, libavutil and libswscale with only the H.264 and HEVC decoders and parsers `sceVideodec2`
uses, and nothing autodetected, so its libraries need only glibc. `tools/build.sh` runs it and rebuilds it only when the
pins change.

| Command | Result |
| --- | --- |
| `tools/build.sh` | fetches `gpu/deps.txt`, builds FFmpeg once, builds `build/cmake/linux/bin/13_sentinels_aegis_rim` |
| `tools/build.sh --run [args...]` | builds, starts that loader and ends with `Full log: <full path>` of the run's log, kept even with Detailed logging off |
| `tools/build.sh --test` | also builds and runs all the headless Linux tests (`TSR_TEST_IMAGES`: the real boot images of the nine builds) |
| `tools/test-linux.sh TEST...` | brings a Linux mirror of the checkout up to date, reading only what changed since the last run, and builds and runs only those tests there, one after another |
| `tools/package-linux.sh` | `dist/13SentinelsAegisRimPC-v<version>-x86_64.AppImage` and `.sha256`; debug symbols in `dist/<name>-symbols/` |
| `tools/package-linux.sh --self-test` | runs every release check on fixtures that must pass and fixtures that must fail |
| `tools/package-linux.sh --verify-appimage FILE` | checks a finished AppImage, which is only read and never started (`docs/RELEASE_SECURITY.md`) |
| `tools\package-release.ps1` (Windows) | the Windows ZIP and this AppImage in one run (below) |
| `tools\package-release.ps1 -SkipTests` (Windows) | the same, compiled anew, without running the automated tests again (below) |
| `tools\package-release.ps1 -LinuxOnly -SkipTests` (Windows) | this AppImage alone; the Windows ZIP in `dist\` is only read (below) |
| `tools\package-release.ps1 -NotesOnly` (Windows) | checks the finished packages in `dist\` and writes their release notes again; builds nothing (below) |
| `tools\test.ps1 -Issue 7` (Windows) | the tests of that GitHub issue, on Windows and through `tools/test-linux.sh` in `UbuntuBuild` (below) |
| `tools\test.ps1 -Group UbuntuBuild` (Windows) | tests these scripts on temporary copies with stand-in commands: no build, download, package or WSL |

### UbuntuBuild

`UbuntuBuild` is an Ubuntu 20.04 WSL2 distribution shared by several projects, provisioned once by its own repository and
checked by its `ub-doctor`. It is optional. Where `/opt/ubuntu-build/bin/ub-run` exists, the build and packaging scripts
start themselves again through `ub-run --project 13s`, which gives each run a lock, a worker limit and a private
`TMPDIR`; `tools/build.sh`, `tools/build-ffmpeg-linux.sh` and `tools/test-linux.sh` use its configuration `dev`, the packaging and release
scripts `release`. Arguments, environment and exit codes pass through. Nothing is installed there: `ci-deps.sh` ends
without changes, and the scripts refuse to build in a distribution of that name that has no `ub-run`.

`tools/build.sh` and `tools/package-linux.sh` work in the checkout they are run from. The release run mirrors the
sources into `TSR_WSL_BUILD_DIR`, else `$UB_WORK` (`/var/lib/ubuntu-build/work/13s/release`; `tools/test-linux.sh` has
its own, `.../13s/dev`), else
`~/.cache/13-sentinels-aegis-rim-pc-build`. A folder named in `TSR_WSL_BUILD_DIR` must be new, empty or an earlier
mirror, because everything else in it is deleted.

`ub-run` also names two shared caches. Both are optional and best effort: the scripts work without them, and a cache
that is missing, damaged or read-only never stops a build.

| Variable | Holds |
| --- | --- |
| `UB_DL_CACHE` | the FFmpeg, nasm, Alpine and `appimagetool` downloads, each named by its pinned SHA-256 |
| `UB_RUNTIME_STORE` | the reviewed AppImage runtime, `<sha256>/runtime-x86_64` and `runtime.manifest` (below) |

A file is used only after its SHA-256 matched, wherever it comes from, and is written under a temporary name and then
renamed, so an interrupted or simultaneous run leaves no partial file behind that name. Without `UB_DL_CACHE` the
downloads are kept under `build/`.

### Tests of one issue

`tools\test.ps1 -Issue 7` builds and runs only the test programs listed for that issue in `tools\test.ps1` (`$issues`),
on Windows and in `UbuntuBuild`; `-Issue 3,5` takes several, `-Platform Windows|Linux|All` limits the platforms and
`-List` only names the programs. The game is built only when a test reads the program itself, as
`tsr-ptbr-product-tests` of `-Group PtBrFinalReview` does. The last line on the terminal is the path of the run's
`validation.log`, which alone holds everything needed to look into a failure (below). Exit codes: 0 every test passed on
every platform asked for, now or in an earlier run that still counts, 1 a test or its build failed, 3 a platform could not
be tested (for example without `UbuntuBuild`) or tests are left for the next run. [TESTING.md](TESTING.md) tells which
results of earlier runs are kept and what a run takes of the computer.

### Test runs and their logs

Every `tools\test.ps1` run except `-List` has a folder `build\logs\validation\run_NNN` with `validation.log`, `summary.txt`,
`summary.json` and `suites\`; `latest\` holds copies of the first three. Personal paths, names and credentials are taken
out of these files, so `validation.log` can be shared. `-Verbose` shows the full output instead of the progress area. The
ETA comes from the times of earlier successful runs in `build\test-history\timings.json`. `tools\test.ps1 -Group
TestRunner` tests the runner itself, without building anything.

### Another Ubuntu 20.04

Without `UbuntuBuild`, the scripts run directly on any Ubuntu 20.04 prepared by `ci-deps.sh`. For a WSL2 one, import the
Ubuntu 20.04.5 base image (`ubuntu-base-20.04.5-base-amd64.tar.gz` from
https://cdimage.ubuntu.com/ubuntu-base/releases/20.04/release/, SHA-256
`60e216b60947653dc8989be3821380268315b99b2959c29882781541bfe5a426`) under a name other than `UbuntuBuild`, which
`ci-deps.sh` leaves alone, and prepare it once from the repository folder:

```powershell
wsl --import Focal13S <folder> ubuntu-base-20.04.5-base-amd64.tar.gz --version 2
wsl -d Focal13S -u root -- bash packaging/linux/ci-deps.sh
.\tools\package-release.ps1 -WslDistro Focal13S
```

## Release flow

`tools\package-release.ps1` prepares both platforms in one run and publishes nothing. It takes two inputs that are not
in Git from the ignored `cache\` folder: `cache\test-images\<build>\boot.bin`, the real boot images of the nine builds
(missing ones are copied from `game\image` and `build\image`, where the launcher and `tools\build.ps1` make them), and
`cache\appimage-runtime\runtime-x86_64`, the reviewed AppImage runtime (below). It stops without the boot images; without
the runtime it warns, and the Linux half has to build one with the pinned SHA-256.

1. Windows: `tools\package.ps1`, `tools\test.ps1` (every headless test), and the Windows feature contract.
2. Linux, in WSL (`UbuntuBuild`, or the distribution named by `-WslDistro`): `tools/package-release-linux.sh` mirrors the
   sources (above), runs `tools/build.sh --test`, writes the Linux feature contract, runs `tools/package-linux.sh
   --self-test` and `tools/package-linux.sh`, and copies the AppImage, its `.sha256` and the symbols back into `dist\`.
3. Gates: both `.sha256` files match, the Windows release folder is checked again, every name and contract carries the
   project VERSION, and the two feature contracts (`build\release\feature-contract-*.txt`) are identical.
4. `dist\release-notes-v<version>.md` with the SHA-256 of the ZIP and the AppImage and the links to their reports, and in
   `build\release`, for this computer only, the manifest of both packages and the maintainer's report.

If either platform fails, the release is not prepared. The scans of the two packages come after it, by hand
(`docs/RELEASE_SECURITY.md`).

### Without running the tests again

`tools\package-release.ps1 -SkipTests` is for sources whose tests already passed (`tools\test.ps1 -Group
Release020Final`). It compiles both platforms and makes the same files:

| | default | `-SkipTests` | `-SkipBuild` |
| --- | --- | --- | --- |
| Compiles Windows and Linux | yes | yes | no, packages the builds that are there |
| Automated tests and the packaging fixtures | run | not run | tests not run; the fixtures run |
| Feature contracts and their comparison | yes | yes | yes |
| Checks of the ZIP, the AppImage, versions and SHA-256 | yes | yes | yes |
| `dist\` changes | once, after every check passed | once, after every check passed | once, after every check passed |

`-SkipTests` and `-SkipBuild` cannot be used together. With `-SkipTests`:

- Ninja compiles what changed, and a second look must find nothing left to do, on each platform: an older program is not
  packaged. The sources are also compared by SHA-256 before and after the run.
- Of the test programs only `tsr-platform-parity-tests` is built, and it only writes the feature contract
  (`--contract-only`).
- The limits are those of the tests ([TESTING.md](TESTING.md)): 25% of the processors, 12 GB, at most four compilers by
  the memory available when each platform starts, one platform at a time, below normal priority. It does not run beside
  `tools\test.ps1`.
- The log is `build\logs\release\run_NNN\release.log`, whose path is the last line on the terminal. It says that the
  tests were not run and names the last validation with the files that changed since. It is not cleaned of personal paths
  as `validation.log` is.

The first run of the Linux half compiles everything, because the release has its own mirror; later ones only what changed.

However it is run, the packages are made in `build\release\staging`. They take the place of the files of the same
version in `dist\` together, and their SHA-256 is checked again there; if anything fails, the earlier files stay or are
put back. A package that is replaced stays, with its `.sha256`, in `build\release\replaced\<sha256>` (its symbols do
not).

### Only the AppImage

`tools\package-release.ps1 -LinuxOnly -SkipTests` is for a change of the AppImage when the published Windows ZIP is to
stay as it is. It compiles the Linux half anew from the sources that are there, as `-SkipTests` does, and replaces the
AppImage, its `.sha256`, its symbols and the release notes. Nothing of Windows is built, tested or written:

- the ZIP in `dist\` is checked as `-VerifyOnly` does and must be the same bytes, with the same `.sha256`, afterwards;
- the Linux feature contract must equal `build\release\feature-contract-windows.txt`, written by the run that made
  the ZIP, so a change that the two platforms have to share stops the run;
- in the manifest the origins of the ZIP's files are those an earlier manifest recorded for that very file, and are
  otherwise named as not recorded.

### Finished packages

`tools\package-release.ps1 -NotesOnly` is for changes of `packaging\release-notes.md` or other documents: it compiles,
tests and packages nothing. It checks both packages in `dist\` as [RELEASE_SECURITY.md](RELEASE_SECURITY.md#local-checks)
describes, compares them with their manifest and replaces only the release notes. `-VerifyOnly` does the same checks, also
of the notes, and writes only its log. Both keep to the limits above and end with the path of their log. Packages without a
manifest are staged once more from the existing builds by `-NotesOnly`, and get one only when every file is the same.

## AppImage

`usr/bin/13_sentinels_aegis_rim` has `DT_RPATH=$ORIGIN/../lib`; the bundled libraries (`usr/lib`) have
`RUNPATH=$ORIGIN`. `libstdc++` and `libgcc_s` are carried in `usr/lib/compat`; only where the system's are older than
the build needs does `AppRun` set `LD_LIBRARY_PATH`, to that folder. The program the updater starts after it replaced
the AppImage does not get the old mount's folders in it.

Bundled: SDL3, FreeType, libpng, OpenSSL (libssl and libcrypto), fmt, Zydis and Zycore, xxHash, the pinned FFmpeg
(libavcodec, libavutil, libswscale) and what they need. From the player's system: glibc, the Vulkan loader and drivers,
OpenGL/EGL, X11, Wayland and libdecor, the audio servers (PipeWire, PulseAudio, ALSA), D-Bus and udev, which SDL loads at
run time. `tools/package-linux.sh` checks, before and after writing the AppImage:

- every file against the expected layout, and no game or user data by name (any case: `eboot.bin`, `ROBO_US.CPK`,
  `param.sfo`, `tsr.ini`, `game/`, `user/`, `logs/`, `cache/`, saves, PKGs, boot images, logs, bug reports) or by content
  (PS4 package, SELF, CPK and param.sfo signatures);
- no local path, `DEBUG_SAULO` marker, private key, token, RenderDoc or Vulkan layer;
- every ELF (found by content): the newest `GLIBC_` version it needs, which may not be newer than 2.31; its
  RPATH/RUNPATH, which may only be the `$ORIGIN` ones above; every `DT_NEEDED` library, which must be bundled or one of
  the listed host libraries; no bundled library that nothing needs; each bundled one loaded from the AppDir; and no
  part of glibc and no host library in the package;
- the licence texts: this project's, the built-in components', the Ubuntu package or source each bundled library comes
  from (`SYSTEM-PACKAGES.txt`), and FFmpeg's LGPL text with its exact source (`system/ffmpeg/SOURCE.txt`);
- permissions, links, and that no text or picture is a program or script;
- that the runtime at the front of the AppImage is the pinned runtime, byte for byte apart from the sections
  `appimagetool` fills, that nothing follows the file system, and that the AppImage holds exactly the checked AppDir.

### The AppImage runtime

The released upstream runtime stops when FUSE fails, so the project builds its own, the same one Dragon's Crown Pro PC
ships: `patches/appimage-runtime/baseline.env` pins [AppImage/type2-runtime](https://github.com/AppImage/type2-runtime)
commit `dd6cebe` (tag `20251108`), the Alpine root file system it is built in, and the SHA-256 of the reviewed result;
`0001-extract-and-run-when-fuse-fails.patch` adds the fallback above. `tools/build-appimage-runtime.sh` builds it in a
chroot (root or passwordless `sudo`, network for the pinned sources) and packaging stops if the result differs from the
pinned SHA-256. `appimagetool` 1.9.1 is downloaded once and checked against its pinned SHA-256; it never fetches a
runtime of its own.

The chroot installs Alpine 3.21's current packages, so a fresh build stops reproducing the reviewed runtime when those
move on (on 2026-11-08 it gave `6b1da184…` instead of `9e458da0…`, and packaging refused it). The reviewed build is
therefore kept in `cache\appimage-runtime\runtime-x86_64`. `tools\package-release.ps1` uses that file only when its
SHA-256 is the pinned one; when it is missing, `tools/import-appimage-runtime.sh` copies it from the runtime store of
`UbuntuBuild` or from a WSL packaging cache that holds the same reviewed file (this project's, Dragon's Crown Pro PC's or
Odin Sphere Leifthrasir PC's). `tools/build-appimage-runtime.sh` takes the runtime named by `TSR_APPIMAGE_RUNTIME`, else
the one in the store, else builds it.

The same rules hold everywhere a runtime is taken from:

- its SHA-256 must be the pinned `RUNTIME_SHA256`; this is what makes it authentic, and it is checked before the runtime
  is run. Any other file is refused, a stock upstream runtime included;
- its manifest (`runtime.manifest` in the store, `<runtime>.manifest` elsewhere) records the origin. It may be missing,
  as in caches made before there were manifests: `tools\package-release.ps1` then copies the one of the runtime store beside
  the cached runtime. Without one anywhere the runtime is accepted by its SHA-256 with a notice, and no manifest is made up
  for it;
- a manifest that exists must be complete and name the pinned source, tag, commit, patches, Alpine root and runtime
  SHA-256. Otherwise neither file is used. The runtime's file name in it may differ, since projects share the store.

Only a runtime built here gets a new manifest, and only a reviewed one enters the store. Changing the pin means reviewing
a new build first.

## Windows parity

Linux offers every Windows feature that can exist there. The parity gate (`tests/platform_parity_tests.cpp`, run by
both test suites) computes the shared feature contract of the nine builds from the tables both platforms compile, checks
each platform-specific counterpart below, that the Windows-only options are not offered on Linux, that both test suites
run the same tests, and that the release names agree; `tools\package-release.ps1` requires the Windows and Linux
contracts to be identical.

| Feature | Linux |
| --- | --- |
| Nine builds (USA 1.00/1.01/1.02, Europe 1.00/1.01, Japan 1.00/1.03/1.04, Asia 1.00), Install Game and Install Update from a `.pkg` or an extracted folder, Remove Update, cross-CUSA update refusal, active build choice | same code and tables |
| Skip Intro, Exit Game, render resolutions (480p to 4K) and the PS4 Pro path, 60 FPS, LZCNT rewrite, BMI1 and MOVBE emulation, GPU command snapshots | same code and site tables |
| Xbox and PlayStation prompts, Japanese Menu Buttons (Circle confirms, Cross cancels; Controls page), controllers (SDL3), text languages, voice behaviour | same code and patches |
| Exclusive Brazilian Portuguese Translation: texts, redrawn pictures, launcher and in-game menus | same code and embedded files; nothing is unpacked, so the AppImage stays read-only |
| Cheats, on the launcher's page and in the Options menu | same code and site tables |
| Aspect Ratio, True Ultrawide, True Aspect Ratio, on the launcher's pages and in the Options menu | same code and site tables |
| Saves per TITLE_ID, prologue demo transfer, trophies | same code; files under `user/` |
| Window title with build, resolution and frame rate, frame counter, Options menu | same code |
| Vulkan, OpenGL | same video core |
| Bug Report | same client and privacy filter; HTTPS through OpenSSL with the distribution's CA bundle instead of WinHTTP; still sent only from **Send report** |
| Hashes and ciphers (PKG, trophies) | `launcher/crypto_openssl.cpp` instead of CNG, identical results |
| Guest memory, faults, threads, fibers | `memfd` and `mmap` below 1 TiB, `SIGSEGV`, `arch_prctl` (the same as Dragon's Crown Pro PC) |
| Logs | `runtime_log_posix.c`: `logs/13_sentinels_aegis_rim_NNN.log`, echoed to the terminal |
| File and folder chooser for Install | `zenity` or `kdialog`, else the launcher's own chooser, usable with a controller (`TSR_FILE_CHOOSER=builtin` or `native`) |
| Open folder | `xdg-open` |
| Shift at start | read from the X server; on Wayland use `--launcher` or the desktop entry's **Show launcher** |
| Port updates | the AppImage file (`$APPIMAGE`, never its mount, an extracted copy or `/tmp/.mount_*`) is replaced after its SHA-256 is checked, keeps its mode, is restarted from the same path, and is put back if the new one cannot start; downloads use `curl` |

Windows only, by technical necessity, and not offered on Linux:

- **Direct3D 11 (ANGLE)**: a Windows API. The Renderer lists show Auto, Vulkan and OpenGL; a `d3d11` setting from a
  copied `tsr.ini` runs Vulkan.
- **Allow overlay programs**: starts the game as a clean Windows process for overlay DLLs. Linux overlays are Vulkan
  layers and `LD_PRELOAD` libraries that attach to every process the same way.
- `trg-updater.exe`: the Windows helper that replaces files the running launcher holds; the AppImage replaces itself.

## Verification

Done on Ubuntu 20.04 (a WSL2 distribution prepared by `ci-deps.sh`; a full build in `UbuntuBuild` is still to be done),
headless:

- configure and full build of the game and the 23 Linux test targets of 0.1.0 with Clang 20, no compiler warnings in the game;
- `tools/build.sh --test` with the real boot images of the nine builds: runtime, CPU, saves, packages, build parity,
  platform parity, launcher, Bug Report, updater (including the AppImage replacement and rollback), Skip Intro, Exit Game,
  Xbox prompts, Ajm, frame pacing, command snapshots, renderer selection, OpenGL backend and render resolution tests;
- `tools/package-linux.sh --self-test`;
- `tools/package-linux.sh --skip-build` in the WSL packaging cache (not a release): the AppDir and the written AppImage
  passed every check above; the Windows and Linux feature contracts of the nine builds were identical.

Not verified: running the game, the launcher or the AppImage on any Linux desktop, controllers, audio output, video
playback, a real port update, NVIDIA, AMD and Intel drivers, Steam Deck, gamescope, and performance. Please report what
you find.
