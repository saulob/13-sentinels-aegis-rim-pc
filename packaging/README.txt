13 Sentinels: Aegis Rim - PC port
Version @VERSION@

13 Sentinels: Aegis Rim for PlayStation 4, running natively on Windows: the game's
own code runs on the PC with a replacement for the PS4 system libraries and a
Vulkan renderer.

Source code and issue tracker:
https://github.com/saulob/13-sentinels-aegis-rim-pc


NO GAME FILES ARE INCLUDED
--------------------------
You need your own legally obtained copy of the game: a decrypted 13 Sentinels:
Aegis Rim PS4 package (.pkg), or the folder extracted from one. This port runs:

  USA:    Title ID CUSA19610, versions 1.00 (base), 1.01 and 1.02
  Europe: Title ID CUSA19620, versions 1.00 (base) and 1.01
  Japan:  Title ID CUSA10602, versions 1.00 (base), 1.03 and 1.04
  Asia:   Title ID CUSA18093, version 1.00 (base)
  (each update is installed over the base game of the same region)

The base game plays on its own; an update can be installed later from the
launcher's Play page and leaves the base installed. The launcher detects the
installed builds by itself and starts the newest supported update of the
region you installed last; there is no version to pick. Any other version is
refused. A package still encrypted for a PS4 console cannot be unpacked on a
PC.

Compatibility note: CUSA19610 USA is the primary development build and has
received the most gameplay testing. The Europe, Japan and Asia builds have been
verified to install, boot, start the game and pass the port's focused
compatibility checks, but they have not been fully played from start to
finish. Region-specific issues may still exist.


REQUIREMENTS
------------
- Windows 10 version 1903 or later, or Windows 11, 64-bit
- A processor with AVX: Intel Core 2nd generation (Sandy Bridge), AMD FX or
  newer. The LZCNT, MOVBE and BMI1 instructions some of these lack are handled
  in software.
- For the Vulkan renderer: a graphics card and driver with Vulkan 1.3,
  VK_EXT_robustness2, VK_KHR_push_descriptor and
  VK_EXT_vertex_attribute_divisor
- Without that: the launcher still opens. Under Display > Renderer you can
  choose OpenGL (needs OpenGL 3.3) or Direct3D 11 (needs feature level 10_1);
  neither uses Vulkan. The project has not validated either in gameplay, so
  this is no promise that it will run.
- Your own copy of 13 Sentinels: Aegis Rim, plus up to 5 GB of free disk space
  next to the program for the installed game (up to 1.3 GB more for an update)
- Nothing else: no Python or other tools are needed


INSTALL
-------
1. Extract the ZIP anywhere you can write to (not "Program Files").
2. Run 13_sentinels_aegis_rim.exe. The launcher opens.
3. On the Play page, click "Install game...", choose "From PKG file..." or
   "From extracted folder...", and select your base game. The launcher checks it
   and installs it into the "game" folder next to the program.
4. Optional: click "Install update...", choose either source and select an
   update of the same region. The base stays installed; the newest installed
   update starts. "Remove Update..." removes the installed updates and returns
   to the base, which must be complete. Close the game before installing or
   removing anything.
5. Press PLAY.

To repair the game files, use "Reinstall game..." on the Play page. Your
settings and saves are kept. If an installation fails or is cancelled, the
previous one is left as it was.


INSTALLING FROM AN EXTRACTED FOLDER
-----------------------------------
"From extracted folder..." takes the folder that holds eboot.bin, whatever its
name is:

  eboot.bin
  sce_sys\param.sfo
  sce_module\   libc.prx, libSceFios2.prx, libSceNpToolkit2.prx
  sce_discmap.plt and the game's .CPK files

- "Install game..." takes a complete base game, or a base game with an update's
  files already copied over it. That update must be complete: a folder that
  mixes files of different versions is refused, naming the file.
- "Install update..." takes such a complete folder, or the files of an update
  alone. An update alone needs the base game of the same region installed first.
- The supported versions are the ones listed above, for packages and folders
  alike.
- The files are copied and your folder is never changed. It can be moved or
  deleted once the installation is complete, and so can the .pkg file.


OTHER VERSIONS OF THE GAME
--------------------------
- Supported builds: the versions listed at the top. They install and play.
- Equivalent variants: files that differ from a supported version only in parts
  the game never loads. They install as that version.
- Recognized, awaiting validation: the Asian editions CUSA18093 whose param.sfo
  says VERSION 01.00 or 01.02 (the supported one says 01.01). The launcher names
  them but does not install them. They are not supported, and neither their
  features nor their languages have been validated.
- Unknown editions: everything else. Nothing is installed.

When a version is refused, the Play page offers a technical report of it:
- "View diagnostics" shows it.
- "Save report" writes it to the "reports" folder inside "logs", also offline.
  Attach that file to an issue on GitHub.
- "Open Bug Report" shows it on the Bug Report page, where it is sent only when
  you press Send report and confirm.
Do this before you select another game or close the launcher.

That report is all that is needed. It holds file names, sizes, hashes and the
results of the port's own checks, but no game contents, user name or personal
folders. Please never upload the package, eboot.bin or other game files.


EXCLUSIVE BRAZILIAN PORTUGUESE TRANSLATION
------------------------------------------
This port includes an exclusive Brazilian Portuguese translation developed
specifically for the project. It is part of the program: there is nothing else
to download, and no mod to install.

- To use it, open the launcher's Gameplay page, set "Text Language" to
  "Português (Brasil)" and press PLAY. It is there in every supported version
  of the game.
- It covers the stories of all 13 protagonists, dialogue, menus, combat,
  tutorials, Mystery Files, Event Archive and the game's ending, and the words
  drawn into the title menu, the interface and the built-in manual. The
  launcher and the port's own menus are in Portuguese too.
- It follows the scope of the official Western releases: signs, packages and
  other labels that are part of the scenery keep the original artwork, and the
  description of each object is in Portuguese.
- The voices are the game's own and are chosen apart from the text.
- Your game files are not changed. Choose another Text Language to go back.

It is an original translation made for this port, not an official one, and it is
not a dub. It has not been played through from start to finish in every version
yet: please report what reads or looks wrong.


MODS AND TRANSLATIONS
---------------------
The Mods page installs translations and other mods that change the game's
texts, pictures or fonts. No mod is included, and Brazilian Portuguese needs
none. The installed game is never
changed: mods are kept apart, in the "mods" folder inside "user".

The Russian translation works with the European game (CUSA19620):
1. Install the European base game, version 1.00, on the Play page. The official
   1.01 update is optional.
2. On the Mods page, click "Install mod...", choose "From PKG file..." and
   select the translation's .pkg, or "From extracted folder..." and select the
   folder it was extracted to. The file's name does not matter. It takes about
   200 MB. Do not use "Install update...": it is not an official update.
3. Click "Enable", or choose the translation in Gameplay > Text Language.
4. Press PLAY. The translation is shown in place of the English texts.
Its files have been checked against the game's, but the port has not been
played through with it yet. Please report what looks wrong.

- Back to the original game: click "Disable" on the Mods page, or choose another
  Text Language. It counts from the next start of the game.
- "Remove..." deletes the mod. The game, saves and settings are kept.
- The Mods page says which versions of the game a mod is for, and why one cannot
  be used. The Russian translation is for Europe 1.00 and 1.01 only.
- PlayStation and Xbox controller icons both work with the translation.
- Only one translation can be on at a time, the built-in Brazilian Portuguese
  one included, and two mods that change the same file cannot be on together.
- If a mod stops fitting the game, the game starts without it and the Mods page
  says why.
- Mods stay on when the launcher is turned off.


ULTRAWIDE AND OTHER ASPECT RATIOS
---------------------------------
The game shows its original 16:9 picture until you choose otherwise.

- 21:9 and 32:9 displays (2560x1080, 3440x1440, 3840x1600, 5120x2160,
  3840x1080, 5120x1440): on the Display page set "Aspect Ratio" to
  "21:9 Ultrawide" or "32:9 Super Ultrawide", then turn on "True Ultrawide"
  right under it. The scenes show more to the left and right.
- 16:10, 4:3 and 5:4 displays (1920x1200, 1280x1024): set "Aspect Ratio" to
  "16:10", "4:3" or "5:4", then turn on "True Aspect Ratio". The scenes show
  more above and below.
- Start the game in Borderless Fullscreen to fill the display. The Options menu
  in the game (F1, or L3 + R3) has the same settings on its Display page;
  changes there apply the next time the game starts.

- Aspect Ratio alone shows no more of the game: the scenes stay 16:9 with black
  bars until True Ultrawide or True Aspect Ratio is on.
- Nothing is stretched, zoomed or cropped to fill the sides. "Stretch"
  (Presentation) is something else: it pulls the picture over the window and
  shows nothing more.
- Render resolution is the size the game draws at, the window or display size is
  what it is shown at. On 3440x1440, Native draws 2580x1080 and 1440p draws
  3440x1440. At 1800p and 4K an ultrawide picture is drawn a little smaller, in
  proportion, to fit the game's memory.
- Menus and text keep their proportions in the middle. The title screen fills the
  width: its sides are made from its own art. Videos, illustrations and menus
  with nothing but a picture behind them stay 16:9 with black sides. Save
  thumbnails stay 16:9.
- The game was made for 16:9: things waiting just outside the original picture
  may be seen at the sides.
- Back to the original: "Aspect Ratio" on "16:9 Original", or both options off.
It has been checked against the code of every supported version, and played at
21:9 with the USA version and Vulkan only. Please report what looks wrong.


CHEATS
------
All cheats are off until you turn them on.

- In the launcher: the Cheats page chooses what is on each time the game starts.
- In the game: F10 opens the cheat panel in the top right corner and closes it
  again. F1 (or L3 + R3 on a controller) opens the Options menu, which has a
  Cheats page with the same choices. A change in either works at once and lasts until you close the game. The next start uses the
  launcher's choice again.
- Another key instead of F10: Controls page of the launcher, Port hotkeys.

  Infinite Health            your Sentinels take no damage
  Infinite EP                your Sentinels spend no EP and can use any weapon
                             they have
  Infinite Terminal Health   the terminal you defend takes no damage
  Instant Weapon Cooldown    your Sentinels can act again right after using a
                             weapon
  Damage Multiplier          2x to 100x the damage your side does to enemies
  One Hit Kill               every hit of your side destroys the enemy
  No Brain Overload          battles put no more strain on your pilots' brains
  Experience Multiplier *    2x to 100x the experience pilots earn in battle
  Infinite Meta-Skills       use the Meta-Skills you have as often as you like
  Meta-Chips Multiplier *    2x to 100x the Meta-Chips you earn
  Max Meta-Chips *           gives you 999,999,999 Meta-Chips, the most the game
                             allows

* What you gain stays in your save, also with the cheat off again. To be able to
  go back, copy the "user" folder before you use one of these.

- Max Meta-Chips is only in the game: in the cheat panel (F10) or the Options
  menu. Open either in a battle or in a menu that shows your Meta-Chips, choose
  the cheat and confirm. It is given once.
- Back to normal: "Turn off every cheat" on the launcher's Cheats page.
- Enemies the story keeps alive are not destroyed, nothing locked is unlocked,
  and a pilot who is already overloaded still has to rest.
- What your Sentinels deploy, and Sentinels that defend by themselves, keep
  their normal health and EP.
- A cheat that does not fit the installed game says "Unavailable", and the game
  runs without it.
The cheats have been checked against the code of every supported version, but
not in a full playthrough yet. Please report what looks wrong.


PORT UPDATES
------------
The launcher checks the project's GitHub releases once per start. When a newer
release of the port exists, an update banner appears in the header; nothing is
installed until you choose UPDATE NOW and then RESTART TO UPDATE. Close the
game first. The update replaces only the port's own program files. Game files,
user data, saves, settings, trophies, logs and shader caches are kept. If the
update cannot be installed, the previous files are restored.


WINDOWS SMARTSCREEN
-------------------
The first time you run the program, Windows SmartScreen may show a warning,
because the program is not digitally signed. If you downloaded the release
from the project's GitHub releases page, choose "More info", then
"Run anyway".


PLAYING
-------
- F1 (or L3 + R3 on a controller) opens the Options menu.
- F10 opens and closes the cheat panel.
- F11 switches between Windowed and Borderless Fullscreen. F2 shows the frame
  counter.
- Xbox controllers work without setup.
- The keyboard works too; the launcher's Controls page lists the keys.
- If the game closes right after PLAY while a recording, chat or performance
  overlay program is running, turn on Gameplay > Allow overlay programs in the
  launcher.
- To open the launcher again after turning it off, hold Shift while starting.


WHERE THINGS ARE
----------------
- Game files:     the "game" folder next to 13_sentinels_aegis_rim.exe
- Logs:           the "logs" folder next to 13_sentinels_aegis_rim.exe
- Settings (tsr.ini), saves, mods, trophy progress, the Trophy Key (keep it
                  private) and shader cache:
                  the "user" folder next to 13_sentinels_aegis_rim.exe

These folders are created when they are first needed and are not part of the
download. When updating the port, keep "user" (and "game", to skip
reinstalling).
If the game does not start or crashes, use the launcher's Bug Report page: it
sends a privacy-filtered report with one log only when you press Send report
and confirm, and can save the same report instead. You can also attach the
newest 13_sentinels_aegis_rim_*.log file from the "logs" folder to an issue at
https://github.com/saulob/13-sentinels-aegis-rim-pc/issues


LICENSE
-------
The original project code of this port is licensed under the GNU General
Public License v2.0 or later (GPL-2.0-or-later). The full text is in
LICENSE.txt.

Third-party components keep their own licenses. Their license files and
notices are in the "licenses" folder, starting with THIRD-PARTY-LICENSES.txt.
The FFmpeg libraries included are GPL-3.0-or-later, so the package as a whole
is distributed under the GPL version 3.

Game files are not included and are not covered by this project's license.
This port is not affiliated with or endorsed by Vanillaware, Atlus, SEGA,
Sony Interactive Entertainment or any other rights holder of 13 Sentinels:
Aegis Rim.
