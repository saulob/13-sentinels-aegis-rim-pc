# First boot: what is known statically

What the supported packages and executables contain, read from the packages themselves.

## Packages

| | Base 1.00 | Update 1.02 |
|---|---|---|
| CATEGORY | `gd` | `gp` (cumulative patch, delta info present) |
| APP_VER / VERSION | 01.00 / 01.00 | 01.02 / 01.00 |
| SDK (SYSTEM_VER) | 7.00 (`0x07008000`) | 9.50 (`0x09508000`) |
| Header vs file size | match | match |
| Image key | 3: fake PKG | 3: fake PKG |
| eboot.bin | 15,083,161 bytes, `cf7e9093…5950` | 13,791,075 bytes, `07525009…3ff1` |
| Archives | `ROBO_US.CPK` (3.8 GB), `ROBO_{FR,GE,IT,SP}.CPK` | `ROBO_PATCH_US.CPK`, `ROBO_PATCH2_{US,FR,GE,IT,SP}.CPK`, `sce_discmap_patch.plt` |

The update replaces `eboot.bin`, the three bundled modules and `sce_sys`, and adds archives. Its executable opens
`ROBO_PATCH_US.CPK` and `ROBO_PATCH2%s.CPK` as well as `ROBO%s.CPK`, so it never runs against a 1.00 tree. The profile
requires those archives for 1.02.

## Other regions

| Build | CATEGORY | APP_VER / VERSION | SDK | eboot.bin | Archives |
|---|---|---|---|---|---|
| CUSA19620 1.00 Europe | `gd` | 01.00 / 01.01 | 7.00 | 15,083,161 bytes, `e4df1d07…90e1` | as USA 1.00 |
| CUSA19620 1.01 Europe | `gp` | 01.01 / 01.00 | 7.00 (one packaging 5.05) | 15,096,185 bytes, `dafcc5f0…0533` / `123730cd…6b28` | `ROBO_PATCH_US.CPK` |
| CUSA10602 1.00 Japan | `gd` | 01.00 / 01.00 | 6.50 | 14,809,061 bytes, `6d6f67ce…5d0c` | `ROBO.CPK` |
| CUSA10602 1.03 Japan | `gp` | 01.03 / 01.00 | 7.50 | 15,394,613 bytes, `fdd1b5ad…c11a` | `ROBO_PATCH.CPK`, `ROBO_PATCH2.CPK` |
| CUSA10602 1.04 Japan | `gp` (delta info) | 01.04 / 01.00 | 9.50 | 14,089,055 bytes, `3bcaeac5…fbcb` | `ROBO_PATCH.CPK` (holds all of 1.03) |
| CUSA18093 1.00 Asia | `gd` | 01.00 / 01.01 | 5.05 | 16,000,069 bytes, `dd6d54e9…2bcf` | `ROBO_CN.CPK`, `ROBO_TW.CPK` |

The European executables are the American ones: the 1.00 image differs only in a build date string, 1.01 is the same
file, and its older-firmware packaging differs only in the SDK version fields. The Japanese and Asian executables are
builds of their own; every feature site (render size, Skip Intro, Exit Game, LZCNT) was located in each of them by
structure and checked against the real code. Their imports all bind; the Japanese 1.03/1.04 and Asian games also call
`sceSaveDataTransferringMount` (the prologue demo's save), which the runtime answers.

## Bundled modules

SHA-256 of `libc.prx`, `libSceFios2.prx` and `libSceNpToolkit2.prx`; the profile keeps them next to each `eboot.bin`.

| Builds | Modules |
|---|---|
| CUSA19610 1.00 and 1.01, CUSA19620 1.00 and 1.01, CUSA10602 1.03 | `848c8fca…fdeb`, `5c0b66d6…bdc6`, `0a27321f…15d5` |
| CUSA19610 1.02, CUSA10602 1.04 | `5d8cf05d…7d5d`, `e92d2142…dce5`, `5935e116…5590` |
| CUSA10602 1.00 | `63d9c111…fbb5`, `f5dc7e27…1272`, `4149f55f…4f0a` |
| CUSA18093 1.00 | `1134dd79…c5ea`, `ad2ab8c6…12a9`, `91183ec4…e2b5` |

USA 1.01 and Europe 1.01 ship no modules and run with the base game's. Every executable's imports bind against every set,
so a mix can only be recognized by these hashes; the installer refuses one. Europe 1.01's older-firmware packaging
(`123730cd…6b28`) brings modules of its own (`01d6f046…13d7`, `d2b9c448…b2de`, `4b428a5c…795d`). With that executable only
damaged modules are refused; the installation of a base game together with its update (below) accepts no others.

## Executable identity

`launcher/executable_identity.cpp` decides what an `eboot.bin` or module is, for packages, folders, updates, the
readiness check and the diagnostics alike:

1. The SHA-256 of the whole file, against the registered ones.
2. Only if no build has it, the canonical identity (`13S-CANON-EXE-V1`): a SHA-256 of the ELF type, machine and entry
   point and of every program header with its flags, address, sizes, alignment and bytes. Left out are the parts no
   loader maps: the build comment (`0x6fffff00`), the library version list (`0x6fffff01`), and the SELF's offsets,
   digests and signature. Files with the same canonical identity give the same `boot.bin`.

| Result | Meaning | Installed |
|---|---|---|
| official, known variant | a registered SHA-256 of the build `param.sfo` names | yes |
| equivalent | another SHA-256, the canonical identity of that build | yes |
| another build's | a supported build's, but not the one `param.sfo` names | no |
| unknown | readable, but its code, data or structure is no supported build's | no |
| incomplete, corrupted, unsupported format | cut off, contradictory, or not a plaintext PS4 SELF | no |

`image.json` records both values, and the game is ready only while the installed `eboot.bin` still has the SHA-256 its
boot image was built from. The features keep their own checks: each compares the original bytes of its sites before it
changes anything.

`python scripts/game_report.py --structure <folder>` prints the same lines as the launcher's log for an unrecognized
executable (one SHA-256 per segment), so a player's log shows which segment differs from a local copy.

**Not proven:** issue 4 reports a CUSA19620 1.00 whose `eboot.bin` has the registered size (15,083,161 bytes) but the
SHA-256 `bcee9bea…8039`, next to a `libc.prx` `563d2245…01ea` that is not registered either. Its log has no segment
hashes, so whether only the packaging differs is unknown. Bug reports show the same two files again, with the registered
sizes of all five archives. `kReportedVariants` in `launcher/game_profile.cpp` names them in the diagnosis; neither is
accepted.

### A base game installed together with its update

`InstallBaseWithUpdate` makes Europe 1.01 from such a base game and the player's update. The base game's `eboot.bin` is
deleted from the staging folder before the update is laid over it. Required, besides the usual checks of the finished
game: the registered sizes of the base game's archives, an update of the same title with an accepted `eboot.bin`, and an
accepted SHA-256 or canonical identity for every module that ends up in the game. Update 1.01 replaces `eboot.bin` and
brings `ROBO_PATCH_US.CPK`; only its packaging for older firmware brings modules. With the official one the reported
`libc.prx` would stay, which is refused.

## Recognized but not supported: CUSA18093 VERSION 01.02 and 01.00

Issue 5 reports a second Asian base game with the title ID, content ID and APP_VER of the supported one. No copy was
available to examine, so this table is all that is known of it:

| | Supported | Reported in issue 5 |
|---|---|---|
| CATEGORY, APP_VER / VERSION | `gd`, 01.00 / 01.01 | `gd`, 01.00 / 01.02 |
| eboot.bin | 16,000,069 bytes, `dd6d54e9…2bcf` | 14,687,079 bytes, `4efe0907…a1d6` |
| Modules | `1134dd79…c5ea`, `ad2ab8c6…12a9`, `91183ec4…e2b5` | `a8a1fe7c…220d`, `70ad28f2…f5be`, `c4248504…a61d` |
| `ROBO_CN.CPK`, `ROBO_TW.CPK` | 3,860,292,400 and 1,124,202,072 bytes | the same sizes |
| Other archives | none | `ROBO_KO.CPK` (1,116,175,960 bytes), `ROBO_PATCH2_CN.CPK` (615,448,008), `ROBO_PATCH2_KO.CPK` (3,437,120), `ROBO_PATCH2_TW.CPK` (5,012,016) |

- It is a base game of its own, not an update: CATEGORY is `gd` and all six archives are in the one package.
- Its modules have the sizes of the USA 1.02 and Japan 1.04 ones, but other hashes. Equal sizes prove nothing.
- `ROBO_PATCH2%s.CPK` is a name the USA 1.02 executable opens over `ROBO%s.CPK`. That this executable does the same is an
  assumption, so an installation would have to keep all six archives.
- Korean is not proven. `ROBO_KO.CPK` exists, but every supported executable also names `KO` among its archive suffixes
  without having that archive. Whether this one opens it, for which system language, and whether it holds the texts,
  fonts and interface is unknown. The launcher offers no Korean.
- Issue 3 asks for Asian support and has no hash or log, so it is not known whether it is about the same edition.

`kRecognizedEditions` in `launcher/game_profile.cpp` holds these values only to name the edition and to say whether other
files are the reported ones. It is no build: it has no sites, no boot image and no languages, and it is never installed.
The report of issue 5 was made before the canonical identity, the segment hashes and the feature diagnosis existed, so a
new one is needed, with the [build map](BUG_REPORTS.md#the-build-map). Once its files have
been examined, a `GameBuild` with `edition` set gets a key, a folder and a boot image apart from the VERSION 01.01 ones;
both share the saves of CUSA18093.

Report 13S-2HFTUB is about a third one, VERSION 01.00, from packages whose file names say CUSA10602 (Japan). Its
`eboot.bin` has 15,999,845 bytes (`3cf17364…8297`), its three modules are those of the Japanese 1.00, and it has
`ROBO_CN.CPK`, `ROBO_KO.CPK` and `ROBO_TW.CPK` with the sizes above. No copy was available either, and no update of
CUSA18093 is known, so it is only named, as 01.02 is.

## Executable

Both eboots are plaintext PS4 SELF, x86-64 ELF type `0xfe10` with the usual layout: code at 0, SCE_RELRO at `0xc00000`,
data at `0xe00000`, no main-module TLS. The entry is `0x404cc0` in 1.00 and `0x3bdbd0` in 1.02. The bundled modules are
`libc.prx`, `libSceFios2.prx` and `libSceNpToolkit2.prx`, linked in that order as in the reference port.

`scripts/prepare_image.py` maps both builds and links the three modules (images of 27.0 MB and 26.9 MB). `libc`'s
`_init_env` is a bare RET in both, which the runtime's replacement relies on.

Middleware seen in the executable's strings: CRIWARE ADX2 (Atom, HCA-MX and an AT9 codec plugin, so ATRAC9 through
`libSceAjm`) and Sofdec/Mana (H.264 through `libSceVideodec2`). No AvPlayer. The executable asks `sceKernelIsNeoMode`
to choose between its 1080p and PS4 Pro render sizes.

## Import coverage

`python scripts/import_coverage.py game/prepared/CUSA19610-1.00 --eboot-only`:

| | Imports | Runtime | Bundled modules | Unbound |
|---|---:|---:|---:|---:|
| 1.00 eboot | 423 | 327 | 96 | 0 |
| 1.02 eboot | 426 | 330 | 96 | 0 |

`python scripts/import_coverage.py --images cache/test-images` does it for the nine supported versions from their boot images
alone (`Imports` in `tools\test.ps1`): every import of each eboot is bound.

With the bundled modules' own imports there are 68 unbound in 1.00, all inside `libSceNpToolkit2.prx`'s online
services (NpTus, Matching2, Score, WebApi). An unbound import stops the game only when it is called, with
`STOP: first unsupported PS4 import: ...` in the log.

## Added for this game

- `src/runtime_extra.c`: the SDK 7.00/9.50 libc start-up hooks (thread-exit and sanitizer queries), POSIX rwlocks,
  dialogs and console features the offline runtime answers.
- `src/runtime_ajm.c`: ATRAC9 decoding through LibAtrac9.
- `gpu/shadps4/core/libraries/videodec`: shadPS4's Videodec2 on FFmpeg.
- `src/runtime_redzone.c`: red-zone safety for guest functions on Windows.
- Guest mutexes start with a zeroed PS4 kernel object; guest threads start on a zeroed stack.

## Not carried over

Every Dragon's Crown game-specific patch, hook, offset and fingerprint (resolution sites, ultrawide, skip intro and
offers, gallery, menu buttons, NPC voices, exit-game row, title layout, LZCNT rewrite sites), the DC water and ultrawide
renderer workarounds, the controller prompt and translation patches, online play, cheats and Discord presence. The
self-updater is carried over for this repository's releases (docs\RELEASE_SECURITY.md). The LZCNT rewrite itself is carried over with sites of its own for every supported executable, used on a
processor without LZCNT (Intel Sandy Bridge, Ivy Bridge); `TSR_EMULATE_LZCNT=1` forces it on one that has LZCNT. MOVBE and BMI1
are emulated when such a processor refuses them (src/isa_fault.c), also where the red-zone protection has moved them. True Ultrawide
(docs\ULTRAWIDE.md) was written for this game's own code; none of Dragon's Crown's ultrawide sites is in it.
