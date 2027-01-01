## 13 Sentinels: Aegis Rim PC Port v@VERSION@

v@VERSION@ is a major feature and compatibility update. It brings an **exclusive Brazilian Portuguese translation**, **True Ultrawide**, **11 built-in cheats**, **mod support** and a long list of **bug fixes and compatibility improvements**, on Windows and Linux alike.

13 Sentinels: Aegis Rim for PlayStation 4 runs natively on your PC: the game's own code runs on it, with a replacement for the PS4 system libraries and a choice of renderers.

**No game files are included.** You need your own legally obtained, decrypted 13 Sentinels: Aegis Rim PS4 package (`.pkg`), or the folder extracted from one, of a supported build.

## Highlights

- **Exclusive built-in Brazilian Portuguese translation**, made for this port and covering the stories of all 13 protagonists, the battles, the archives and the menus. No separate download.
- **True Ultrawide and True Aspect Ratio**: see more of the scenes on 21:9 and 32:9 displays, and on 16:10 screens such as the Steam Deck's.
- **11 built-in cheats**, with their own panel on **F10**.
- **Mod support**, including import of the Russian translation released as a game update.
- **Install from an extracted folder**, **Japanese Menu Buttons**, better crash handling and installation diagnostics, and many fixes reported by players.

## Exclusive Brazilian Portuguese Translation

This PC port now speaks Brazilian Portuguese. It is an original translation written for this project and built into the program: open the launcher, choose **Gameplay → Text Language → Português (Brasil)** and play. There is nothing to download or install, and your game files are not changed.

- **The whole story**: the routes of all 13 protagonists, dialogue and choices, the Thought Cloud and the ending
- **Every mode**: Remembrance, Destruction (battles, objectives, tutorials and battle dialogue) and Analysis, with the Event Archive and Mystery Files
- **Over 30,000 text entries** and more than 200 redrawn pictures: the title menu, interface and battle graphics, character cards and the built-in manual, with PlayStation or Xbox icons
- **The port itself in Portuguese**: launcher, in-game Options menu, Cheats page, F10 panel, Exit Game and trophy names
- **All nine supported builds**: American, European, Japanese and Asian editions, including the Traditional and Simplified Chinese ones
- **Font support**: accented letters are added to the game's fonts in memory, also alongside mods that change fonts
- **Voices are your choice**: the original voice tracks stay independent of the text language
- **Official languages are untouched**: switch Text Language back at any time

The translation follows the scope of the official Western releases: signs, packaging and scenery keep their original artwork, as in the official Spanish version. It is not an official Atlus, SEGA or Vanillaware translation, and it is not a dub. It has not been played through from start to finish in every version, so please report anything that reads or looks wrong.

## True Ultrawide and True Aspect Ratio

More of the game on screen, without stretching, zooming or cropping.

| Your display | Set on the **Display** page |
| --- | --- |
| 21:9 or 32:9 (2560 × 1080, 3440 × 1440, 3840 × 1600, 5120 × 1440...) | **Aspect Ratio** to **21:9** or **32:9**, then **True Ultrawide** on |
| 16:10, 4:3 or 5:4 (Steam Deck 1280 × 800, 1920 × 1200, 1280 × 1024...) | **Aspect Ratio** to your shape, then **True Aspect Ratio** on |

- **True Ultrawide** shows more to the left and right; **True Aspect Ratio** shows more above and below. Characters keep their proportions.
- The title screen fills the width, and the menu stays centred, also in Portuguese. Fades and screen effects reach the sides.
- Menus and text stay in the central 16:9 area. Videos, illustrations and picture-only menus stay 16:9 with black sides.
- The same options are in the in-game Options menu (F1). Start the game in **Borderless Fullscreen** (F11) to fill the display; changes made in game apply at the next start.
- Everything is off by default.

**How far it was tested:** the code is checked against all nine supported builds. Gameplay was tried at 21:9 with USA 1.00 and Vulkan only. Since the game was made for 16:9, you may spot things waiting just outside the original picture; please report them with a screenshot.

## Cheats

Eleven optional cheats, all off until you turn them on.

| Cheat | Effect |
| --- | --- |
| **Infinite Health** | Your Sentinels take no damage |
| **Infinite EP** | Weapons spend no EP and can be used without enough of it |
| **Infinite Terminal Health** | The terminal you defend takes no damage |
| **Instant Weapon Cooldown** | Sentinels act again right after using a weapon |
| **Damage Multiplier** | 2x to 100x damage to enemies |
| **One Hit Kill** | Every hit destroys the enemy |
| **No Brain Overload** | Battles put no strain on your pilots' brains |
| **Experience Multiplier** \* | 2x to 100x pilot experience |
| **Infinite Meta-Skills** | Use your Meta-Skills as often as you like |
| **Meta-Chips Multiplier** \* | 2x to 100x Meta-Chips earned |
| **Max Meta-Chips** \* | 999,999,999 Meta-Chips, after a confirmation |

- **F10** opens the cheat panel in the top right corner and closes it. It is separate from the Options menu (F1), whose **Cheats** page offers the same list. Change the key under **Controls → Port hotkeys** in the launcher.
- The panel works with keyboard, mouse or controller. With a controller alone, open the Options menu with **L3 + R3**.
- The launcher's **Cheats** page sets what is on every time the game starts. Changes made in game last for that session.
- **Max Meta-Chips** is only in game: open it in a battle or a menu that shows your Meta-Chips, and confirm.
- \* What these give **stays in your save**, also after you turn the cheat off. Copy your `user` folder first if you want a way back.
- The cheats are available in all nine builds. They are checked against each build's code, not played through in every one; one that does not fit the installed game shows **Unavailable**.

## Mods

The new **Mods** page installs translations and other mods from a `.pkg`, an extracted folder or a mod folder. You can enable, disable and remove them, and the installed game is never changed.

- **Russian translation** (European game, CUSA19620): import the translation's own package, then enable it. The port does not include it.
- Mods that conflict are named instead of being silently dropped, and a mod that no longer fits the game is left out with an explanation.
- Xbox icons work with the Russian translation too.

## Controls

- **Japanese Menu Buttons** (off by default): Circle confirms and Cross cancels, with the game's prompts, save list and menus matching.
- **F10** for the cheat panel, remappable like the other port hotkeys.
- Xbox or PlayStation button prompts, as before.

## Graphics and Performance

- Fixed endless shader loops with **OpenGL and Direct3D 11**, reported by a player as 1 to 5 frames a second. The effect on frame rate has not been measured yet.
- Fixed crashes at start-up with a damaged or old **Vulkan** pipeline cache, and added guards against crashes from invalid graphics descriptors.
- Shared vertex shaders now handle every vertex format correctly.
- The launcher **opens without Vulkan**: it explains what is missing and offers OpenGL, or Direct3D 11 on Windows.
- The game window comes to the front once when it opens, and the picture stays correct in windowed, borderless and after F11.

Gameplay testing has used Vulkan. OpenGL and Direct3D 11 offer the same features but have not been validated in gameplay.

## New since v0.1.0: launcher and installation

- **Install from an extracted folder**, not only from a `.pkg`.
- **Install a base game together with its update** in one step, including a European base game whose executable is not recognized.
- Equivalent executable variants are recognized, and versions that are not supported yet are named instead of failing vaguely.
- Refused or damaged packages give a technical report that says why, which you can view, save or send.
- Incomplete installations are repaired instead of refused.
- **Bug Report**: answer the developer's test requests from the launcher, see what is new in **My Reports**, and attach longer logs.

## Fixed since v0.1.0

- **Black save thumbnails** in the save menu. A save made before keeps its black picture until you save over it.
- **Processors without MOVBE or BMI1**: a moved instruction could end the game.
- PKG extraction now decrypts metadata entries whole, fixing the last bytes of files such as the trophy binding `npbind.dat`.
- A save opened for reading is never written to, and a save's picture is replaced only once the new one is complete.
- **Linux**: programs opened from the launcher, such as your web browser, no longer inherit the AppImage's library folder.

## Linux and Steam Deck

The Linux AppImage has the same features as Windows, built from the same sources and game patches. On a Steam Deck use the same AppImage, without Wine or Proton: run it once in Desktop Mode to install your game, then add it to Steam as a non-Steam game.

- Direct3D 11 and **Allow overlay programs** are Windows only.
- Without FUSE the AppImage unpacks itself to a temporary folder and runs from there.
- The AppImage is built and checked automatically, but has **not been played through on Linux or Steam Deck hardware** by the project.

## Supported Game Builds

| Region | Title ID | Versions |
| --- | --- | --- |
| USA | CUSA19610 | 1.00 (base), 1.01, 1.02 |
| Europe | CUSA19620 | 1.00 (base), 1.01 |
| Japan | CUSA10602 | 1.00 (base), 1.03, 1.04 |
| Asia | CUSA18093 | 1.00 (base) |

Each update goes over the base game of the same region. **CUSA19610 USA** is the primary development build and has had the most gameplay testing. The others install, boot, start the game and pass focused checks, but have not been fully played.

## Updating from v0.1.0

- From the launcher, choose **UPDATE NOW** when it offers the new version. Your game, saves, settings and logs are kept.
- Or download the new package yourself: on Windows extract it over your folder; on Linux put the new AppImage in the same folder as your `game` and `user` folders.
- The new features are off until you choose them.

## Installation

- **Windows**: extract **13SentinelsAegisRimPC-v@VERSION@-windows-x64.zip** anywhere you can write to (not Program Files) and run **13_sentinels_aegis_rim.exe**: the launcher opens.
- **Linux**: put **13SentinelsAegisRimPC-v@VERSION@-x86_64.AppImage** in a folder you can write to, run `chmod +x 13SentinelsAegisRimPC-v@VERSION@-x86_64.AppImage` and start it.
- On the **Play** page choose **Install game...** and your base game, optionally **Install update...** with an update of the same region, then press **PLAY**.

## Requirements

- **Windows**: Windows 10 version 1903 or later, or Windows 11, 64-bit.
- **Linux**: x86_64 with glibc 2.31 or newer. FUSE is optional.
- A processor with AVX (Intel Sandy Bridge, AMD FX or newer).
- For Vulkan: a graphics card and driver with Vulkan 1.3, `VK_EXT_robustness2`, `VK_KHR_push_descriptor` and `VK_EXT_vertex_attribute_divisor`. OpenGL needs version 3.3.
- Your own supported game, and up to 5 GB of free space (up to 1.3 GB more for an update).
- Only port updates and Bug Report need the internet.

## Known limitations

- Only the USA version has been played extensively.
- Two other Asian editions of CUSA18093, whose `param.sfo` says VERSION 01.00 or 01.02 (including the Hong Kong 1.02 release), are recognized but **not supported yet**. The supported one says 01.01.
- A European 1.00 executable that is not recognized can only be used by installing it together with update 1.01.
- One German manual page keeps a PlayStation L2 button.

## Community Reports and Fixes

| Report | In v@VERSION@ |
| --- | --- |
| [#1](https://github.com/saulob/13-sentinels-aegis-rim-pc/issues/1) 21:9 ultrawide | Added; feedback on other display shapes is welcome |
| [#2](https://github.com/saulob/13-sentinels-aegis-rim-pc/issues/2) Mod support | Added |
| [#10](https://github.com/saulob/13-sentinels-aegis-rim-pc/issues/10) Russian translation | Can be installed as a mod; confirmation welcome |
| [#11](https://github.com/saulob/13-sentinels-aegis-rim-pc/issues/11) Cheats | Added |
| [#8](https://github.com/saulob/13-sentinels-aegis-rim-pc/issues/8) Japanese control style | Added |
| [#12](https://github.com/saulob/13-sentinels-aegis-rim-pc/issues/12) Extracted files | Added; see [#4](https://github.com/saulob/13-sentinels-aegis-rim-pc/issues/4) for the European executable |
| [#4](https://github.com/saulob/13-sentinels-aegis-rim-pc/issues/4) European 1.00 refused | Install it together with update 1.01 |
| [#7](https://github.com/saulob/13-sentinels-aegis-rim-pc/issues/7) Black save thumbnails | Fixed; confirmation welcome |
| [#3](https://github.com/saulob/13-sentinels-aegis-rim-pc/issues/3), [#5](https://github.com/saulob/13-sentinels-aegis-rim-pc/issues/5) Asia / Hong Kong 1.02 | Recognized with a technical report, not supported yet |
| [PR #9](https://github.com/saulob/13-sentinels-aegis-rim-pc/pull/9) PKG metadata decryption | Included |

## Downloads

| Platform | Package | Checksum |
| --- | --- | --- |
| Windows x64 | [13SentinelsAegisRimPC-v@VERSION@-windows-x64.zip](https://github.com/saulob/13-sentinels-aegis-rim-pc/releases/download/v@VERSION@/13SentinelsAegisRimPC-v@VERSION@-windows-x64.zip) | [.sha256](https://github.com/saulob/13-sentinels-aegis-rim-pc/releases/download/v@VERSION@/13SentinelsAegisRimPC-v@VERSION@-windows-x64.zip.sha256) |
| Linux x86_64 / Steam Deck | [13SentinelsAegisRimPC-v@VERSION@-x86_64.AppImage](https://github.com/saulob/13-sentinels-aegis-rim-pc/releases/download/v@VERSION@/13SentinelsAegisRimPC-v@VERSION@-x86_64.AppImage) | [.sha256](https://github.com/saulob/13-sentinels-aegis-rim-pc/releases/download/v@VERSION@/13SentinelsAegisRimPC-v@VERSION@-x86_64.AppImage.sha256) |

## SHA-256

```text
@WINDOWS_ZIP_SHA256@  13SentinelsAegisRimPC-v@VERSION@-windows-x64.zip
@LINUX_APPIMAGE_SHA256@  13SentinelsAegisRimPC-v@VERSION@-x86_64.AppImage
```

## VirusTotal

| File | SHA-256 | VirusTotal |
| --- | --- | --- |
| `13SentinelsAegisRimPC-v@VERSION@-windows-x64.zip` | `@WINDOWS_ZIP_SHA256@` | [View report](https://www.virustotal.com/gui/file/@WINDOWS_ZIP_SHA256@) |
| `13SentinelsAegisRimPC-v@VERSION@-x86_64.AppImage` | `@LINUX_APPIMAGE_SHA256@` | [View report](https://www.virustotal.com/gui/file/@LINUX_APPIMAGE_SHA256@) |

Each link opens the report of the file with exactly that SHA-256.

## Reporting problems

Use the launcher's **Bug Report** page: it shows exactly what will be sent, removes names, folders and addresses first, and sends nothing until you press **Send report** and confirm. You can also [open an issue](https://github.com/saulob/13-sentinels-aegis-rim-pc/issues) with the newest log from the `logs` folder.

## Credits

Thank you to everyone who asked for features, reported problems and helped diagnose them:

- [dwpickett](https://github.com/dwpickett) for the PKG metadata fix ([PR #9](https://github.com/saulob/13-sentinels-aegis-rim-pc/pull/9))
- [Primo63](https://github.com/Primo63) for the detailed European executable diagnosis
- [oddeye2202-ops](https://github.com/oddeye2202-ops), [Gryundik](https://github.com/Gryundik) and [kiselmangfwl-ux](https://github.com/kiselmangfwl-ux) for mod support and Russian translation requests
- [carloseliascg](https://github.com/carloseliascg) and [RuBeNo87](https://github.com/RuBeNo87) for the save thumbnail reports
- [ahmadsultan1990](https://github.com/ahmadsultan1990) and [Gitaroo326](https://github.com/Gitaroo326) for ultrawide support requests
- [kanjieater](https://github.com/kanjieater) for the Japanese control style, [Peduls](https://github.com/Peduls) for cheats and [Alua7](https://github.com/Alua7) for extracted folder support
- [wzm722](https://github.com/wzm722), [whybm](https://github.com/whybm), [rossegemini030](https://github.com/rossegemini030) and [noheartmask](https://github.com/noheartmask) for the Asian edition requests and logs
- Everyone who sent a Bug Report from the launcher

Built on the [Dragon's Crown Pro PC Port](https://github.com/saulob/dragons-crown-pro-pc), with fixes from sibling ports, the [shadPS4](https://github.com/shadps4-emu/shadPS4) video core, [LibAtrac9](https://github.com/Thealexbarney/LibAtrac9) and [TRG Launcher](https://github.com/TekRantGaming/trg-launcher).

## License

The port's code is GPL-2.0-or-later. The Windows package includes GPL-3.0-or-later FFmpeg builds, so that package as a whole is distributed under GPL version 3. The Linux AppImage uses an LGPL FFmpeg build. Third-party licences are included in both packages.

## Full Changelog

[v0.1.0...v@VERSION@](https://github.com/saulob/13-sentinels-aegis-rim-pc/compare/v0.1.0...v@VERSION@)
