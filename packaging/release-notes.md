## 13 Sentinels: Aegis Rim PC Port v@VERSION@

13 Sentinels: Aegis Rim for PlayStation 4 runs natively on Windows and Linux: the game's own code runs on the PC with a replacement for the PS4 system libraries and a Vulkan renderer. Windows and Linux ship together, from the same version and with the same game support.

No game files are included. You need your own legally obtained, decrypted 13 Sentinels: Aegis Rim PS4 package (.pkg) of a supported build.

## Highlights of v@VERSION@

- **Exclusive built-in Brazilian Portuguese translation**, developed specifically for this port: choose **Gameplay → Text Language → Português (Brasil)**. No separate download and no mod, in all nine supported builds.
- **Cheats with their own F10 menu**: eleven optional cheats in a compact panel in the top right corner, for keyboard, controller and mouse, apart from the Options menu (F1). They are also on the launcher's **Cheats** page. Everything is off until you turn it on.
- **True Ultrawide and True Aspect Ratio**: more of the scenes at the sides on 21:9 and 32:9 displays, or above and below on 16:10, 4:3 and 5:4, with the title screen filling the width.

## New since v0.1.0

- **Mods** page: install, enable, disable and remove translations and other mods, with the installed game never changed. The Russian translation released as a game update can be installed there.
- **Install from an extracted folder** as well as from a .pkg, and a base game with its update in one step.
- **Japanese Menu Buttons**: Circle confirms and Cross cancels, with matching prompts.
- **Bug Report** shows the developer's replies and test requests, and refused packages give a technical report that says why.
- The launcher opens on a computer without Vulkan, explains the problem and offers another renderer.

## Fixed since v0.1.0

- Crashes at start-up with a damaged or old Vulkan pipeline cache, and crashes from invalid graphics descriptors.
- Endless shader loops with OpenGL and Direct3D 11, which a player saw as 1 to 5 frames a second.
- Processors without MOVBE or BMI1: an instruction the port had moved ended the game.
- Incomplete installations are repaired instead of refused, and package metadata is read whole.
- Save thumbnails were black.
- The game window comes to the front once when it opens; the picture stays right in borderless, windowed and after F11.
- A save the game opens for reading only is never written to, and a save's picture is replaced only once the new one is complete.

## What the port has

- **Nine supported game builds** in four regions: USA, Europe, Japan and Asia, base games and updates.
- **Launcher** with **Install Game**, **Install Update** and **Remove Update**; the newest installed update of the region you installed last starts, with no version to pick.
- **Render resolutions** from 480p to 4K, with the game's PS4 Pro path above 1080p, at **60 FPS**.
- **Xbox controller prompts** throughout the game, or the original PlayStation art.
- **Skip Intro** and **Exit Game** on the title menu.
- **Bug Report** from the launcher, sent only when you press **Send report**.
- **Windows x64 ZIP** and **Linux x86_64 AppImage** with the same applicable features.

## Supported game versions

| Region | Title ID | Versions |
| --- | --- | --- |
| USA | CUSA19610 | 1.00 (base), 1.01, 1.02 |
| Europe | CUSA19620 | 1.00 (base), 1.01 |
| Japan | CUSA10602 | 1.00 (base), 1.03, 1.04 |
| Asia | CUSA18093 | 1.00 (base) |

Each update is installed over the base package of the same region; an update for another Title ID is refused. Any other build is refused with an explanation.

CUSA19610 USA is the primary development build and has received the most gameplay testing. Europe, Japan and Asia have been verified to install, boot, start the game and pass focused compatibility checks, but they have not been fully played from start to finish. Region-specific issues may still exist.

## Windows and Linux

The Linux AppImage has the same applicable feature set as Windows. Both are built from the same sources, the same supported-build tables and the same game patches, and the release gate compares the two platforms' feature contracts for all nine builds before a release is prepared. The gate is headless: the Linux AppImage has been built and checked, not played through.

What differs is what only one operating system has:

- **Direct3D 11 (ANGLE)** is a Windows renderer; Linux offers Vulkan and OpenGL.
- **Allow overlay programs** is a Windows option; Linux overlays (Vulkan layers, `LD_PRELOAD`) attach without it.
- Updates: Windows replaces the program files with `trg-updater.exe`; the AppImage replaces itself, keeps its permissions and starts again from the same file.
- **Install Game** uses the Windows file dialog, or on Linux `zenity`/`kdialog` when installed and the launcher's own file chooser otherwise.

## Features

- **Install Game**, **Install Update**, **Remove Update** and **Reinstall game**, with saves and settings kept and a failed install leaving the previous one as it was.
- **Render resolution**: 480p, 720p, Native (1080p), 1440p, 1800p and 4K.
- **Ultrawide and other aspect ratios**: **True Ultrawide** shows more of the scenes at the sides on 21:9 and 32:9 displays, and **True Aspect Ratio** more above and below on 16:10, 4:3 and 5:4. Off by default; the original picture is 16:9 with black bars on other window shapes.
- **60 FPS**, VSync, Windowed and Borderless Fullscreen (F11), monitor and graphics card choice, SMAA, texture filtering, FSR 1 and RCAS.
- **Text language**: the build's own languages and **Português (Brasil)** in every supported build, and the game's own **voice** options, chosen apart.
- **Exclusive built-in Brazilian Portuguese translation**: the stories of all 13 protagonists, dialogue, menus, combat, tutorials, Mystery Files, Event Archive and the ending, with the words in the title menu, the interface and the built-in manual redrawn, and the launcher and the port's menus in Portuguese. It follows the scope of the official Western releases and keeps the original artwork of signs, packages and scenery. An original translation made for this port, not an official one; the voices are the game's own.
- **Controllers**: Xbox controllers with Xbox button prompts in the menus, help screens and talk prompts; PlayStation controllers with the original prompts; keyboard.
- **Skip Intro** and **Exit Game** in every supported build.
- **Saves** per Title ID, so regions never mix, and the Japanese and Asian builds read a prologue demo save when one is present.
- **Trophies** kept locally, one list for every region.
- **Window title** with the running build (`13 Sentinels: Aegis Rim | CUSA19610 1.02`), and optionally the render resolution and frame rate; an optional frame counter.
- **Renderers**: Vulkan, OpenGL and, on Windows, Direct3D 11, all with anti-aliasing, upscaling and sharpening.
- **Older processors**: BMI1, MOVBE and LZCNT are handled in software where the CPU lacks them.
- **Port updates**: the launcher offers a newer release and installs it only when you choose **UPDATE NOW**.
- **Portable**: game files, settings, saves and logs stay in folders next to the program (Windows) or the AppImage (Linux).

## Install

- **Windows**: extract **13SentinelsAegisRimPC-v@VERSION@-windows-x64.zip** anywhere you can write to (not Program Files) and run **13_sentinels_aegis_rim.exe**: the launcher opens. On the **Play** page click **Install game...** and select your base game .pkg, optionally **Install update...** with an update of the same region, then press **PLAY**.
- **Linux AppImage**: download **13SentinelsAegisRimPC-v@VERSION@-x86_64.AppImage** into a folder you can write to, run `chmod +x 13SentinelsAegisRimPC-v@VERSION@-x86_64.AppImage` and start it. `game`, `user` and `logs` are created next to the AppImage. Without FUSE the AppImage unpacks itself to a temporary folder and runs from there. See `docs/LINUX.md`.

## Known limitations

- Only USA has been played extensively; the other regions have passed focused checks only.
- The Linux AppImage is built and headless-tested, not yet gameplay-tested.
- Gameplay testing has used Vulkan. OpenGL and Direct3D 11 are not validated in gameplay: a player reported 1 to 5 frames a second with Direct3D 11 in 0.1.0; the shader cause has been fixed and its effect in the game is not yet measured.
- True Ultrawide and True Aspect Ratio are checked against the code of every supported build and were played at 21:9 with USA 1.00 and Vulkan only. The title screen fills the width with sides made from its own art. Videos and illustrations stay 16:9.
- Cheats are checked against the code of every supported build, not played through in all of them. What Experience, Meta-Chips Multiplier and Max Meta-Chips give stays in your save.
- Two other Asian editions of CUSA18093, whose `param.sfo` says VERSION 01.00 or 01.02, are recognized and not installed: they are not supported yet. The supported one says 01.01.
- The Brazilian Portuguese translation has been checked against the files of every supported build, and has not been played through from start to finish in all of them.
- The German manual page Manual10 keeps one PlayStation L2 button.

## Reporting problems

Use the launcher's **Bug Report** page: it shows exactly what will be sent, removes names, folders and addresses first, and sends nothing until you press **Send report** and confirm. You can also open an issue at https://github.com/saulob/13-sentinels-aegis-rim-pc/issues and attach the newest `13_sentinels_aegis_rim_*.log` file from the `logs` folder, with a line about what you were doing.

## Requirements

- **Windows**: Windows 10 version 1903 or later, or Windows 11, 64-bit.
- **Linux**: x86_64 with glibc 2.31 or newer and for the Vulkan renderer, a Vulkan 1.3 loader and driver (Ubuntu 20.04's own Vulkan loader is too old; current distributions and SteamOS have one). FUSE is optional.
- A processor with AVX (Intel Sandy Bridge, AMD FX or newer).
- For the Vulkan renderer, a graphics card and driver with Vulkan 1.3, `VK_EXT_robustness2`, `VK_KHR_push_descriptor` and `VK_EXT_vertex_attribute_divisor`. The launcher starts without them; OpenGL needs version 3.3, and Direct3D 11 is offered on Windows.
- Your own supported 13 Sentinels: Aegis Rim package and up to 5 GB of free space next to the program (up to 1.3 GB more for an update).
- Port updates and Bug Report need an internet connection; nothing else does.

## Checksums

Each file has its SHA-256 published next to it: `13SentinelsAegisRimPC-v@VERSION@-windows-x64.zip.sha256` and `13SentinelsAegisRimPC-v@VERSION@-x86_64.AppImage.sha256`.

| File | SHA-256 |
| --- | --- |
| `13SentinelsAegisRimPC-v@VERSION@-windows-x64.zip` | `@WINDOWS_ZIP_SHA256@` |
| `13SentinelsAegisRimPC-v@VERSION@-x86_64.AppImage` | `@LINUX_APPIMAGE_SHA256@` |

## VirusTotal

- Windows ZIP: PENDING
- Linux AppImage: PENDING
- Windows executable (`13_sentinels_aegis_rim.exe`, SHA-256 `@GAME_EXE_SHA256@`): PENDING
- Updater (`trg-updater.exe`, SHA-256 `@UPDATER_EXE_SHA256@`): PENDING
