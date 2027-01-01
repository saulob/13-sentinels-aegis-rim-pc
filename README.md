<div align="center">

# 13 Sentinels: Aegis Rim - PC Port

### 13 Sentinels: Aegis Rim for PlayStation 4, running natively on Windows, Linux and Steam Deck, with the TRG launcher and modern PC options

[![Latest release](https://img.shields.io/github/v/release/saulob/13-sentinels-aegis-rim-pc?style=for-the-badge&label=release&color=4f7fd7&labelColor=07101f&include_prereleases&cacheSeconds=300)](https://github.com/saulob/13-sentinels-aegis-rim-pc/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/saulob/13-sentinels-aegis-rim-pc/total?style=for-the-badge&color=4f7fd7&labelColor=07101f&cacheSeconds=300)](https://github.com/saulob/13-sentinels-aegis-rim-pc/releases)
![Platforms](https://img.shields.io/badge/platforms-Windows%20%7C%20Linux%20%7C%20Steam%20Deck-00acc1?style=for-the-badge&labelColor=07101f)

<sub>The original PS4 x86-64 game code runs directly on the PC through replacement PS4 system libraries, with a Vulkan renderer derived from <a href="https://github.com/shadps4-emu/shadPS4">shadPS4</a>. <b>No game files included</b>: bring your own legally obtained, supported 13 Sentinels: Aegis Rim PS4 package.</sub>

</div>

<img width="1281" height="762" alt="2026-11-08_19-05" src="https://github.com/user-attachments/assets/8925d899-5758-47c0-89a2-402e7531b96c" />

> **Version 0.2.0**, for Windows (ZIP) and Linux (AppImage) together. The game installs, boots and
> plays on Windows with the Vulkan renderer. The Linux AppImage has the same applicable feature set; it is
> built and checked headlessly and has not been played through yet. See [docs/LINUX.md](docs/LINUX.md).
>
> **Compatibility note:** CUSA19610 USA is the primary development build and has received the most gameplay testing. The
> Europe, Japan and Asia builds have been verified to install, boot, start the game and pass the port's focused
> compatibility checks, but they have not been fully played from start to finish. Region-specific issues may still exist.

> **No game files are included.** You need your own legally obtained copy of the game as a decrypted (fake) PKG,
> or as the folder extracted from one. This project is not affiliated with Vanillaware, Atlus or Sony Interactive
> Entertainment.

## What's new in 0.2.0

A major feature and compatibility update, for Windows and Linux alike:

- **[Exclusive Brazilian Portuguese translation](#exclusive-brazilian-portuguese-translation)**, built into the port
- **[True Ultrawide and True Aspect Ratio](#ultrawide-and-aspect-ratios)** for 21:9, 32:9, 16:10, 4:3 and 5:4
- **[11 built-in cheats](#cheats)**, with their own panel on F10
- **[Mod support](#mods-and-translations)**, including import of the Russian translation
- **[Installation from an extracted folder](#installing-from-an-extracted-folder)** and combined base and update installs
- **Japanese Menu Buttons**, a launcher that opens without Vulkan, and fixes for crashes, black save thumbnails,
  OpenGL and Direct3D 11 shader loops, older processors and incomplete installations

The full list, the downloads and their checksums are in the
[release notes](https://github.com/saulob/13-sentinels-aegis-rim-pc/releases/latest).

## Exclusive Brazilian Portuguese Translation

This PC port includes an exclusive Brazilian Portuguese translation developed specifically for the project.

The localization is integrated directly into the port and can be selected from the launcher through **Gameplay → Text
Language → Português (Brasil)**.

It covers the complete story, dialogue, menus, combat, tutorials, Mystery Files, Event Archive and the game's ending. The
localization follows the scope of the official Western
releases, preserving the original artwork and environmental details while translating gameplay and interface elements.

| | |
| --- | --- |
| **Story and battles** | The routes of all 13 protagonists, choices, the Thought Cloud, tutorials, objectives and battle dialogue |
| **Archives and ending** | Event Archive, Mystery Files, the final events and what follows them |
| **Pictures with words** | The title menu, interface and battle graphics, character cards and all 25 pages of the built-in manual that have text to translate, with PlayStation or Xbox icons |
| **Original artwork** | Signs, packages, posters and the labels of scenery and objects stay as they were drawn, as in the official Spanish version; the description of each object is in Portuguese |
| **The port itself** | The launcher, the in-game Options menu, the Cheats page and the F10 cheat panel, Exit Game and the names of the trophies |
| **Supported versions** | All nine: USA, Europe, Japan and Asia, on Windows and Linux |

The original voice tracks remain available independently of the selected text language.

No separate translation download or manual mod installation is required. Your game files are not changed: choose another
Text Language to go back to the original.

This is an original text and graphics localization made for this port. It is not an official Atlus, SEGA or Vanillaware
translation, and it is not a dub. It has not been played through from start to finish in every version yet: please report
what reads or looks wrong with the launcher's **Bug Report** page. How it works:
[docs/LOCALIZATION-PTBR.md](docs/LOCALIZATION-PTBR.md).

## Supported versions

| Build | Package | Role | eboot.bin SHA-256 |
|---|---|---|---|
| CUSA19610 1.00 USA | `gd`, APP_VER 01.00, VERSION 01.00 | Base game, required, plays on its own | `cf7e9093…5950` |
| CUSA19610 1.01 USA | `gp`, APP_VER 01.01, VERSION 01.00 | Optional update, laid over the installed 1.00 | `dafcc5f0…0533` |
| CUSA19610 1.02 USA | `gp`, APP_VER 01.02, VERSION 01.00 | Optional update, laid over the installed 1.00 | `07525009…3ff1` |
| CUSA19620 1.00 Europe | `gd`, APP_VER 01.00, VERSION 01.01 | Base game, required, plays on its own | `e4df1d07…90e1` |
| CUSA19620 1.01 Europe | `gp`, APP_VER 01.01, VERSION 01.00 | Optional update, laid over the installed 1.00 | `dafcc5f0…0533` or `123730cd…6b28` |
| CUSA10602 1.00 Japan | `gd`, APP_VER 01.00, VERSION 01.00 | Base game, required, plays on its own | `6d6f67ce…5d0c` |
| CUSA10602 1.03 Japan | `gp`, APP_VER 01.03, VERSION 01.00 | Optional update, laid over the installed 1.00 | `fdd1b5ad…c11a` |
| CUSA10602 1.04 Japan | `gp`, APP_VER 01.04, VERSION 01.00 | Optional update, laid over the installed 1.00 (1.03 not needed) | `3bcaeac5…fbcb` |
| CUSA18093 1.00 Asia | `gd`, APP_VER 01.00, VERSION 01.01 | Base game, plays on its own | `dd6d54e9…2bcf` |

Packages are identified by their `param.sfo` (TITLE_ID, CONTENT_ID, CATEGORY, APP_VER, VERSION) and their executable
hash, never by file name; an update is only laid over the base of its own title ID. The European 1.01 update also comes
repackaged for older firmware; both packagings are the same game and install as the one build. The European executables
are the American ones (1.00 differs only in a build date string), so they share the American feature sites.

An `eboot.bin` with another hash is accepted only when everything the game loads from it (code, data, addresses and
linking information) is identical to a listed one, for example when only the build comment or the signature around it
differs. The same file size, title ID or version is not enough.

### Supported, recognized and unknown versions

| Your copy | What the port does |
|---|---|
| **Supported build**: one of the nine above | Installs and plays it |
| **Equivalent variant**: another file, but everything the game loads from it is identical to a listed one | Installs it as that build |
| **Recognized edition awaiting validation**: CUSA18093 Asia, `gd`, APP_VER 01.00, VERSION 01.00 or 01.02 | Names it and installs nothing: it is **not supported** |
| **Unknown edition**: any other version of the game | Installs nothing |

The Asian VERSIONs 01.00 and 01.02 have the title ID of the supported Asian game (VERSION 01.01), but their executables,
modules and archives are others. Each is known only from a player's report: none of their features or languages, Korean
included, has been validated. A package's file name does not decide this; its param.sfo does. For a recognized or unknown
edition the launcher makes a technical report, which is what is needed to look into supporting it
(see [below](#not-supported-yet-and-executable-not-recognized)).

## Using it

1. Windows: run `13_sentinels_aegis_rim.exe`; the launcher opens. Linux: put the AppImage in a folder you can write to,
   `chmod +x 13SentinelsAegisRimPC-v0.2.0-x86_64.AppImage` and start it; the launcher opens.
2. **Play → Install game...**, then **From PKG file...** or **From extracted folder...**, and select your region's base
   game. It is installed into `game\` next to the program (Linux: next to the AppImage) (3.5 to 5 GB).
3. Optional: **Play → Install update...**, from either source, with an update of the same region (USA 1.01 or 1.02,
   Europe 1.01, Japan 1.03 or 1.04; no earlier update is needed). Each update gets a folder of its own made of hard links
   to the installed base plus the update's files, so the base stays installed exactly as it was (0.5 to 1.3 GB more each).
4. Installed builds are detected automatically. The launcher starts the newest installed update of the region; with
   several regions installed, the region installed last (installing another region's base package again switches back
   to it). Every region and version has a folder of its own; there is no version to choose. **Remove update** returns the
   active region to its base game, keeping the base, saves and settings. The base must be complete, and the game closed.
5. **Play**.

The installer stages everything next to the active installation, verifies it (identity, required archives, eboot hash,
boot image) and only then swaps it in, with a backup that is put back if the swap fails. An interrupted or cancelled
install leaves the installed game as it was. The packages are only read. An update package selected in Install game,
or a base package in Install update, is refused before anything is unpacked.

### Installing from an extracted folder

Select the folder that holds `eboot.bin`; its name does not matter:

```
<folder>\
  eboot.bin
  sce_sys\param.sfo
  sce_module\            libc.prx, libSceFios2.prx, libSceNpToolkit2.prx
  sce_discmap.plt, *.CPK  the game's archives
```

- The builds are the ones in the table above, recognized by the same `param.sfo` values and executable hashes.
- **Install game...** takes a complete base game, or a base game with an update's files already copied over it.
  Copy the whole update, `sce_module` included when it has one.
- **Install update...** takes the files of an update alone, laid over the installed base of the same region, or a complete
  folder with the update applied.
- Every file is copied, never moved or linked, so the full size has to be free even on the same drive. The folder is only
  read, and can be moved or deleted once the installation is complete.
- A folder with missing or damaged files, with an `eboot.bin` that is not recognized (see below), or that mixes files of
  different versions is refused with the reason and the file. So is one that contains symbolic links or junctions, or that
  overlaps the port's `game` folder.

### Europe 1.00 with an executable that is not recognized: install it with its update

Some players have a CUSA19620 1.00 whose `eboot.bin` is not the listed one. It was never verified, so it is not installed
by itself. Update 1.01 replaces that file, so the two can be installed together:

1. Select the base game in **Install game...**. When its archives have the expected sizes, the refusal offers **Install
   with update 1.01...**.
2. Press it and select your own Europe 1.01 update, as a PKG file or an extracted folder.

The result is Europe 1.01; Europe 1.00 is not installed, and its `eboot.bin` is never prepared or run. The update's
executable and every `sce_module` file of the finished game have to be known ones. The official update brings no
`sce_module` files, so it only completes a base game whose own are known; the update packaged for older firmware brings all
three. Any other combination is refused with the reason, and nothing changes.

### When the files cannot be read

The launcher then tells what the system answered: the file was not found, there is no permission to read it, another
program is using it, the path is too long, or the package is incomplete (with both sizes). Nothing is said about the game's
version, because nothing could be read.

### "Not supported yet" and "Executable not recognized"

The first means a version of the game the port does not support; the second, a supported version whose `eboot.bin` has
code or data that is not that of a listed one, or could not be compared. Nothing is installed, and an earlier
installation stays as it was. The Play page then offers a technical report of what you selected:

1. **View diagnostics** shows the whole report.
2. **Save report** writes it to `logs\reports\`, also offline; attach that file to a GitHub issue. Or press **Open Bug
   Report**, read the preview there, press **Send report** and confirm.

Do this before you select another game or close the launcher; selecting the same game again makes the report again.

The report holds the title ID, the version, file names, sizes and SHA-256 hashes, the layout of the executable files and
what the port's own checks found for each feature. It holds none of the game's contents, and your user name and folders
are filtered out. Share the report rather than the log, which also names the folder you selected.

Nothing is sent by itself. Please do not upload or link `eboot.bin`, `sce_module` files, archives or packages: the report
is enough. A report makes support possible to look into; it does not promise it.

## Mods and translations

**Brazilian Portuguese is not a mod.** It is [built into the port](#exclusive-brazilian-portuguese-translation): choose it in
**Gameplay → Text Language**. This page is for translations and mods made by others.

The **Mods** page installs translations and other mods that change the game's texts, pictures or fonts. The installed game
is never changed: a mod is kept apart, in `user\mods`, and can be turned off at any time.

**The Russian translation** ([#10](https://github.com/saulob/13-sentinels-aegis-rim-pc/issues/10)) works with the European
game, CUSA19620. It comes as a PS4 update package, which is not an official update, so **Install update...** refuses it. The
port does not include it: you need its package.

1. Install the European base game, 1.00, on the Play page. The official 1.01 update is optional.
2. **Mods → Install mod... → From PKG file...** and select the translation's `.pkg`, or **From extracted folder...** and
   select the folder it was extracted to. The file's name does not matter. It takes about 200 MB in `user\mods`.
3. Press **Enable**, or choose it in **Gameplay → Text Language**.
4. **Play**. The translation is shown in place of the English texts; the voices are the game's own.

| To | Do this |
| --- | --- |
| go back to the original game | **Disable** on the Mods page, or choose another Text Language. It counts from the next start |
| delete a mod | **Remove...** and confirm. The game, saves and settings are kept |
| install a newer version of a mod | install it over the old one |

Its files have been checked against the real game's, but the port has not been played through with it yet: please report
what looks wrong.

- **Compatible versions:** each mod says which versions of the game it is for, and the page tells you when the installed one
  is not among them. The Russian translation is for Europe 1.00 and 1.01 only.
- **Controller icons:** PlayStation and Xbox icons work with the translation, in any order. The Xbox icons are painted on its
  manual pages too.
- **Conflicts:** only one translation can be on at a time, the built-in Brazilian Portuguese one included, and two mods that change the same file cannot be on together. The
  page says which mod is in the way; nothing is dropped silently.
- **A mod that stops fitting**, because the game or the mod's files changed, is left out and the game starts without it. The
  Mods page says why.
- With the launcher turned off, the mods that are on are still used.

How mods are made: [docs/MODS.md](docs/MODS.md). Tools for translators: [docs/LOCALIZATION.md](docs/LOCALIZATION.md).

## Cheats

Eleven optional cheats ([#11](https://github.com/saulob/13-sentinels-aegis-rim-pc/issues/11)). All of them are off until you
turn them on.

| Where | What it does |
| --- | --- |
| Launcher, **Cheats** page | chooses what is on each time the game starts. **Save** or **Play** keeps it |
| In the game, the **F10** cheat panel, or **F1** or **L3 + R3** and then the **Cheats** page | changes a cheat at once, for this session only. The next start uses the launcher's choice again |

**F10** opens the cheat panel in the top right corner and closes it again. Choose another key under **Controls**, **Port hotkeys**, in the launcher.

| Cheat | What it does |
| --- | --- |
| **Infinite Health** | Your Sentinels take no damage |
| **Infinite EP** | Your Sentinels spend no EP and can use any weapon they have, even without enough EP for it |
| **Infinite Terminal Health** | The terminal you defend takes no damage |
| **Instant Weapon Cooldown** | Your Sentinels can act again right after using a weapon |
| **Damage Multiplier** | 2x to 100x the damage your side does to enemies |
| **One Hit Kill** | Every hit of your side destroys the enemy. Used instead of Damage Multiplier when both are on |
| **No Brain Overload** | Battles put no more strain on your pilots' brains |
| **Experience Multiplier** \* | 2x to 100x the experience pilots earn in battle |
| **Infinite Meta-Skills** | Use the Meta-Skills you have as often as you like |
| **Meta-Chips Multiplier** \* | 2x to 100x the Meta-Chips you earn |
| **Max Meta-Chips** \* | Gives you 999,999,999 Meta-Chips, the most the game allows |

\* **What you gain stays in your save**, also with the cheat off again. To be able to go back, copy the `user` folder before you
use one of these.

- **Max Meta-Chips** is only in the game, in the cheat panel or the Options menu. Open it in a battle or in a menu that shows your Meta-Chips, choose
  the cheat and confirm. It is given once, and nothing happens if you cancel.
- **Back to normal:** **Turn off every cheat** on the launcher's Cheats page, or **Reset all settings**. The game's own rules
  apply again from the next hit or reward.
- **The story stays as it is:** enemies it keeps alive are not destroyed, nothing locked is unlocked, and a pilot who is already
  overloaded still has to rest.
- What your Sentinels deploy, and Sentinels that defend by themselves, keep their normal health and EP.
- The costs and waiting times the game shows do not change.
- The cheats are there in all nine supported versions of the game. When one does not fit the installed game it says
  **Unavailable** and the game runs without it.

The cheats have been checked against the code of every supported version, but not in a full playthrough yet: please report
what looks wrong. How they work: [docs/CHEATS.md](docs/CHEATS.md).

## Ultrawide and aspect ratios

Available in all nine supported versions ([#1](https://github.com/saulob/13-sentinels-aegis-rim-pc/issues/1)) and checked
against the code of each. It was played at 21:9 with USA 1.00 and Vulkan only. Everything is off until you turn it on.

| Your display | Do this |
| --- | --- |
| 21:9 or 32:9, such as 2560 × 1080, 3440 × 1440, 3840 × 1600, 5120 × 2160, 3840 × 1080 or 5120 × 1440 | **Aspect Ratio** on **21:9 Ultrawide** or **32:9 Super Ultrawide**, then **True Ultrawide** on **On** |
| 16:10, 4:3 or 5:4, such as a Steam Deck (1280 × 800), 1920 × 1200 or 1280 × 1024 | **Aspect Ratio** on **16:10**, **4:3** or **5:4**, then **True Aspect Ratio** on **On** |

Both are on the **Display** page of the launcher and of the in-game Options menu (F1, or L3 + R3). Then start the game, in
**Borderless Fullscreen** to fill the display. A change in the game applies the next time the game starts.

- **Aspect Ratio** is the shape of the picture and of the window sizes on offer. You choose it: changing the monitor does not.
  Alone it shows no more of the game: the scenes stay 16:9 with black bars.
- The row under it is **True Ultrawide** (disabled at 16:9) or, for 16:10, 4:3 and 5:4, **True Aspect Ratio**. Each choice is
  remembered and only applies with a shape of its own.
- **True Ultrawide** shows more of the scenes to the left and right. **True Aspect Ratio** shows more above and below. The
  scenes are not stretched, zoomed or cropped, and characters keep their size and shape.
- With True Ultrawide the title screen fills the width. The added sides are made from parts of the title's own art; the
  original picture between them keeps its size and is not changed. Illustrations and videos keep 16:9, with black sides.
- **Stretch** (Presentation) is something else: it pulls the picture over the whole window and shows nothing more.
- **Render resolution** is the size the game draws at, and the window or display size is what it is shown at. An ultrawide
  picture keeps the height of the render resolution: on 3440 × 1440, Native draws 2580 × 1080 and 1440p draws 3440 × 1440.
  At 1800p and 4K the picture is made smaller in proportion to stay inside the memory the game has for 4K, for example
  4096 × 1728 on 5120 × 2160.
- Menus, text and battle information keep their proportions in the middle 16:9 part; fades and dark frames reach the sides.
  Videos, illustrations and menus with nothing but a picture behind them stay 16:9, with black sides.
- Displays wider than 32:9 get a 32:9 picture; displays narrower than 5:4 keep the original one.
- Save thumbnails show the original 16:9 part.
- **Known limitation:** the game was made for 16:9, so things waiting just outside the original picture may be seen at the
  sides. Please report them with a screenshot.
- **Back to the original:** **Aspect Ratio** on **16:9 Original**, or both options **Off**. An `aspect_ratio` line of an older
  build in `tsr.ini` turns nothing on.

How it works: [docs/ULTRAWIDE.md](docs/ULTRAWIDE.md).

## Launcher

TRG Launcher pages: **Play** (install game, install update, remove update), **Display**, **Graphics**, **Gameplay**
(text language, voice language note, skip intro, frame readouts, overlay programs), **Cheats**, **Controls** (detected
controllers, controller icons, keyboard bindings, port hotkeys such as F10 for the cheats), **Mods** (install, enable, disable and remove mods and
translations), **Trophies** (kept on this PC), **Bug Report**, **About** (folders, logs, diagnostics, sponsor). There is no
Online page.

**Renderer** (Display page, also in the in-game Options menu): Vulkan is the default, and the one the project's gameplay
testing has used. OpenGL and Direct3D 11 (OpenGL ES through ANGLE, Windows only) have the same features and have not been
validated in gameplay by the project; Auto uses Vulkan, and OpenGL when Vulkan cannot run. See
[docs/RENDERERS.md](docs/RENDERERS.md).

The launcher itself does not need Vulkan. When Vulkan is missing, too old or its driver fails, it still opens, the Display
page says why, and OpenGL (3.3) or, on Windows, Direct3D 11 (feature level 10_1) can be chosen instead: neither uses
Vulkan. That the launcher opens does not mean that a graphics card can run the game.

**Render resolution** (Graphics page, also in the in-game Options menu; applies at the next start).
Render resolution (480p, 720p, Native 1080p, 1440p, 1800p, 4K) sets the size of the game's own render targets: the loader
rewrites the game's 12 verified choices between 1920 × 1080 and its PS4 Pro size 3840 × 2160 (display colour and depth
targets and the screen size every viewport and scene target reads), separately located in each supported executable,
and above 1080p answers PS4 Pro so the game takes the path it was built to run at 4K. If a site does not hold
its original instruction nothing is written and the game renders at Native, with the reason in the log. The log's
`Render resolution:` lines show what was requested and used.

**Ultrawide and other aspect ratios.** The game shows its original 16:9 picture until you choose otherwise:
see [Ultrawide and aspect ratios](#ultrawide-and-aspect-ratios).

**Bug reports** are sent only when you press Send report and confirm. The page builds a privacy-filtered report from one
chosen log, or from the technical report of an installation that was just refused, shows exactly what would be sent, and
then makes one outgoing HTTPS request to the developer's report service; My Reports shows each report's status and the
developer's reply when you press Refresh, and marks what is new. When the developer asks you to try a fix, you can answer
there with one click. Nothing is sent at startup or in the background, there is no telemetry and no
player identity, and the game is fully playable offline. When the service cannot be reached, the page says so and offers
to save the same report to `logs\reports\` for a GitHub issue. See [docs/BUG_REPORTS.md](docs/BUG_REPORTS.md); the
service is in [server/13-sentinels-bug-reports](server/13-sentinels-bug-reports/README.md).

**Port updates.** The launcher checks this repository's latest GitHub release once per start and, for a newer one,
shows a banner; it installs only when you choose UPDATE NOW and RESTART TO UPDATE, and not while the game is running.
On Windows `trg-updater.exe` replaces only the port's own files after checking the package's SHA-256, and restores them
if anything fails; on Linux the AppImage file is replaced by the checked new one, keeps its permissions and is started
again from the same path, or put back if it cannot start. Game files, the `user` folder and logs are kept. See
[docs/RELEASE_SECURITY.md](docs/RELEASE_SECURITY.md).

**Languages.** Text Language (menus and subtitles) is a launcher choice among the languages the installed region
has: English, French, German, Italian and Spanish (USA, Europe), Japanese (Japan), Traditional and Simplified Chinese
(Asia), **Português (Brasil)** in every region (the port's
[exclusive translation](#exclusive-brazilian-portuguese-translation)), and the translations installed as mods. With
Portuguese chosen, the launcher and the port's in-game menus are in Portuguese too. It is kept as chosen: a language a region lacks shows that region's
default and the choice stays. Voice Language
is shown for information only: every build has the Japanese voices; USA and Europe 1.01 and 1.02 and Japan 1.04 ship the
English ones too, and the game's own Audio Language option picks between them. Saves are kept per region (title ID);
trophies are one shared list. A save made while thumbnails were recorded black ([#7](https://github.com/saulob/13-sentinels-aegis-rim-pc/issues/7)) keeps its black picture until you save over that slot. The Japanese and Asian games can carry over a prologue demo save found in the user folder. **Skip Intro** answers the startup logo scene's button poll, the
game's own skip. **Controller icons** Xbox repaints the button atlas and the icons on the built-in manual's pages in the
installed archives, reversibly (`scripts/prompts/README.md`).

**Japanese Menu Buttons** (Controls page, off by default) is for players used to confirming with Circle:

| | Confirm | Cancel |
| --- | --- | --- |
| Off | Cross (A on an Xbox controller) | Circle (B) |
| On | Circle (B) | Cross (A) |

The game's own prompts, its save list, the port's text entry and its Options menu change with it, so the button shown is the
one that works. Combat keeps its buttons; in the story, talking follows Confirm and running follows Cancel, as the game defines
them. The option is separate from Controller icons, which only chooses PlayStation or Xbox symbols, and it applies the
next time the game starts. The built-in manual's pages are pictures and keep showing the default buttons.

## Screenshots

<img width="1279" height="763" alt="2026-11-08_20-54" src="https://github.com/user-attachments/assets/02509ac3-7426-4266-9708-80555894da04" />

## Linux

The AppImage runs on x86_64 Linux with glibc 2.31 or newer; the Vulkan renderer also needs a Vulkan 1.3 loader and driver.
`game`, `user` and `logs`
are kept next to the AppImage file (its own mount is read-only), or in `~/.local/share/13SentinelsAegisRimPC` when that
folder is not writable. Without FUSE it unpacks itself to a temporary folder and runs from there. Everything above is the
same on Linux, except what only Windows has: Direct3D 11 (ANGLE) and Allow overlay programs are not offered. The file
chooser is `zenity` or `kdialog` when installed, otherwise the launcher's own. See [docs/LINUX.md](docs/LINUX.md) for the
full Windows/Linux comparison and what has been verified.

## Building

Windows 10 1903+ with [MSYS2](https://www.msys2.org/) CLANG64:

```powershell
.\tools\setup.ps1              # checks the toolchain and lists missing packages
.\tools\build.ps1              # fetches the pinned dependencies (gpu\deps.txt) and builds
.\tools\test.ps1               # focused headless tests
.\tools\test.ps1 -Issue 12     # only the tests of a GitHub issue, on Windows and Linux (WSL2)
.\tools\test.ps1 -Group BugReports03  # the unrecognized European base game
.\tools\test.ps1 -Group BugReports04  # incomplete installations, unreadable packages, unsupported versions
.\tools\test.ps1 -Group BugReports05  # processors without MOVBE, BMI1 or LZCNT
.\tools\test.ps1 -Group BugReports06  # loops of guest shaders with OpenGL and Direct3D 11
.\tools\test.ps1 -Group PR09          # metadata entries of a package, and trophies
.\tools\test.ps1 -Group CheatsWindowUltrawide  # Cheats key, the game's window, wider picture
.\tools\test.ps1 -Group LauncherNoVulkan       # the launcher without usable Vulkan
.\tools\test.ps1 -Group PtBrFinal              # the whole Brazilian Portuguese translation
.\tools\test.ps1 -Group PtBrRun087Fixes        # its short form after run_087
.\tools\test.ps1 -Group PtBrRun088Fixes        # only what failed in run_088
.\tools\test.ps1 -Group PtBrFinalReview        # the built programs and what run_090 left open
.\tools\test.ps1 -Group PtBrRun091Fixes        # only what failed in run_091
.\tools\test.ps1 -Group PtBrRuntimeObservation # which texts reach the screen, and in which language
.\tools\test.ps1 -Group PtBrRun093Fixes        # the six programs that failed in run_093, and the official languages
.\tools\test.ps1 -Group PtBrRun094Fixes        # the two programs that failed in run_094
.\tools\test.ps1 -Group PtBrTitleAlignment     # the three rows of the title menu in Portuguese, with pictures
```

A test run goes on from the earlier ones and holds itself to a part of the computer: [docs/TESTING.md](docs/TESTING.md).

The output is `build\cmake\clang64\bin\13_sentinels_aegis_rim.exe` (launcher and game in one program) and the update
helper `trg-updater.exe`. The PC port
version has one source of truth: `project(... VERSION ...)` in `CMakeLists.txt`.

Linux (Ubuntu 20.04, the release baseline: the WSL2 distribution `UbuntuBuild`, or another system prepared by
`packaging/linux/ci-deps.sh`): `tools/build.sh`, `tools/build.sh --test` and `tools/package-linux.sh`. A release of both
platforms is prepared on Windows by `.\tools\package-release.ps1`, which builds the AppImage in WSL2; it publishes
nothing ([docs/LINUX.md](docs/LINUX.md), [docs/RELEASE_SECURITY.md](docs/RELEASE_SECURITY.md)). `-SkipTests` leaves the
automated tests out, `-LinuxOnly -SkipTests` makes only the AppImage and leaves the Windows ZIP as it is, and
`-NotesOnly` checks the finished packages and writes only their release notes again.

A release has two files: `13SentinelsAegisRimPC-v<version>-windows-x64.zip` and
`13SentinelsAegisRimPC-v<version>-x86_64.AppImage`. Its notes give the SHA-256 of both and a link to the VirusTotal report
of each.

With `-Run` (`--run` on Linux) the build scripts start the game and end with `Full log: <full path>` of that run's log,
also after a crash. That log is kept even with Detailed logging off.

## Layout

| Path | What |
|---|---|
| `src/` | Loader and PS4 runtime (kernel, threads, memory, files, save data, pad, audio, Ajm/ATRAC9, services) |
| `gpu/` | shadPS4-derived video core: Liverpool/Vulkan renderer, shader recompiler, GnmDriver, VideoOut, Videodec2 |
| `launcher/` | Installer, game checks, boot image builder, TRG Launcher pages, bug reports |
| `server/` | The bug report service: a Cloudflare Worker and its private dashboard (deployed by hand) |
| `scripts/` | Read-only developer tools: package and module inspection, boot image preparation, import coverage |
| `localization/` | The built-in Brazilian Portuguese translation: texts, glossary, redrawn pictures |
| `tools/localization/` | Tools to translate the game's texts and to check the translation |
| `docs/` | Technical notes, starting with [FIRST_BOOT.md](docs/FIRST_BOOT.md) |

## Sponsoring

13 Sentinels: Aegis Rim PC Port is maintained and developed in my free time. If you find it useful, consider supporting its continued development.

<p align="center">
<a href="https://github.com/sponsors/saulob" target="_blank"><img src="https://img.shields.io/badge/GitHub%20Sponsors-Sponsor-EA4AAA?style=for-the-badge&logo=githubsponsors&logoColor=white" alt="GitHub Sponsors"></a>
</p>

## Credits

Built on the [Dragon's Crown Pro PC Port](https://github.com/saulob/dragons-crown-pro-pc) 1.0.0, with runtime fixes
from the Catherine: Full Body and Odin Sphere Leifthrasir ports, the Ajm decoder from MediEvil PC, and
[shadPS4](https://github.com/shadps4-emu/shadPS4). ATRAC9 decoding by [LibAtrac9](https://github.com/Thealexbarney/LibAtrac9)
(MIT). Launcher UI by [TRG Launcher](https://github.com/TekRantGaming/trg-launcher). Third-party licences are listed in
`packaging/licenses/THIRD-PARTY-LICENSES.txt`.

## License

GPL-2.0-or-later (see `LICENSE`).
