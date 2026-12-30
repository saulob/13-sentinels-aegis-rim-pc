# Mods

A mod replaces texts, textures or fonts of the game. The launcher installs it into the `user/mods` folder and the
running game reads its files in place of its own. The installed game is never written: turning a mod off, or deleting
it, is enough to have the original game back.

For players the short version is in the [README](../README.md#mods-and-translations). This page is for whoever makes a
mod or works on the port. How a translation is made is in [LOCALIZATION.md](LOCALIZATION.md).

The port's [Exclusive Brazilian Portuguese Translation](../README.md#exclusive-brazilian-portuguese-translation) is not a
mod and is not in `user/mods`: it is in the program ([LOCALIZATION-PTBR.md](LOCALIZATION-PTBR.md)). What follows is about
translations and mods made by others.

## What can be installed

**Mods → Install mod...** takes, from a PKG file or an extracted folder:

| Source | What it is |
| --- | --- |
| A translation package | A translation distributed as a PS4 update (`.pkg`) of a supported game, or the folder it was extracted to. No manifest is needed: the launcher compares it with the installed game and writes one |
| A mod folder | A folder with a `manifest.json` (below) and its `resources` |

Only text tables (`.fms`), textures (`.ftx`) and fonts (`.otf`, `.ttf`) are used. Executables, modules, scripts, sound
and video are not, whatever the source: there is no way to load code from a mod.

### Translation packages

The file name does not matter. The package is recognized by its `param.sfo`, its archives and its executable:

1. `param.sfo` has to name one of the port's [supported versions](../README.md#supported-versions). The base game of
   that region has to be installed.
2. A package whose archives are all the official ones, with a known executable, is the official game or update and not a
   mod. The launcher says so, and which button of the Play page installs it. A translation chosen in Install update is
   refused there, because its executable is not a known one.
3. Its `eboot.bin` is never installed. It has to be the known one of that version, or that one with changes only in the
   letter records of the game's fonts: with the original records put back, the [canonical
   identity](../launcher/executable_identity.h) must be the known one. Otherwise nobody can say what the package needs,
   and it is refused.
4. Every text, texture and font of its archives is compared with the installed game, and the ones that differ are kept.
   A text table numbered differently in another version of the game is stored once for each numbering.

Known translations are shown by their name, found by a digest of their contents (`kKnownTranslations`,
[mod_import.cpp](../launcher/mods/mod_import.cpp)). Any other gets a name made from that digest.

The Russian translation made for the European game (CUSA19620) is one of these packages. It is an official 1.01 update
with 73 files and 202 letter records changed. All 73 files exist in version 1.00 too, so 1.00 is enough and the 1.01
update is optional. No other version of the game is declared compatible with it.

## Folders

```
user/mods/
  <id>/manifest.json
  <id>/resources/...      the files, as they are inside the game's archives
  .staging/ .old/ .removed/ .cache/ mods.lock      the launcher's own
```

The mods that are on are the `enabled_mods` line of `user/tsr.ini`, ids separated by commas, with or without spaces. A
line with anything that is not an id is ignored whole. The game reads it at start, so mods work with the launcher turned
off too.

## Manifest, format 1

```json
{
  "format": 1,
  "id": "my-mod",
  "name": "My mod",
  "version": "1.0",
  "author": "Someone",
  "description": "One line for the Mods page.",
  "type": "resources",
  "builds": ["CUSA19610-1.02"],
  "priority": 0,
  "resources": [
    {
      "path": "gui/interface.ftx",
      "file": "resources/gui/interface.ftx",
      "size": 4194432,
      "sha256": "<64 hex digits>",
      "sources": {"CUSA19610-1.02": "<64 hex digits>"}
    }
  ]
}
```

| Key | Meaning |
| --- | --- |
| `format` | 1. A higher number is refused as coming from a newer port |
| `id` | 1 to 64 of `a-z`, `0-9` and `-`, with a letter or digit at both ends, and no Windows device name (`nul`, `com1`); also the folder's name. Installing the same id again replaces the mod |
| `name`, `version` | Required, up to 60 characters, like `author` and `language_name`. `description` has up to 2000 |
| `type` | `translation` or `resources` |
| `language`, `language_name`, `replaces_language` | Of a translation: its tag (`ru`), its name, and the language of the game it takes the place of (`english`) |
| `builds` | The versions it is for, by the name of the game folder: `CUSA19620-1.00` |
| `priority` | -1000 to 1000, 0 by default. Of two mods in conflict the higher one stays |
| `requires`, `conflicts` | Ids of other mods |
| `resources[].path` | The file's path in the game's archives, in lower case |
| `resources[].file` | Where the mod has it, inside `resources/` |
| `resources[].size`, `sha256` | Of the mod's file, at most 64 MB |
| `resources[].builds` | Optional: the versions this file is for, when not all of the mod's |
| `resources[].sources` | Optional: SHA-256 of the game's own file it was made from, by version. The mod is then only used with exactly that file |
| `glyphs` | Optional: letter records of the game's fonts, `{"font": "font", "code": 227, "record": "<16 hex digits>"}`. `font` is `font`, `fontbt` or `fontdigi` (not in the Japanese and Asian versions); `code` is 32 to 255. In the Asian version each language has letter records of its own, and a translation changes those of the language it replaces |

A manifest is only what a mod says of itself, so everything in it is checked against the files and the game:

- Paths are relative, plain ASCII, at most 200 characters, without `..`, names that start or end with a dot, or Windows
  device names. Folders with links, junctions or special files are refused.
- Each file has the size and SHA-256 of the manifest and is a whole text table, texture or font.
- Each file exists in the game. A texture has the size of the game's own, a text table the same number of texts, and
  each text the same values for the game to fill in (`%d`, `%s`).

A mod is used whole or not at all.

## Which mods are used together

[mod_plan.cpp](../launcher/mods/mod_plan.cpp) decides it from the manifests alone, so the result does not depend on the
order of installing or enabling. A mod that is not for the running version, needs a mod that is not in use, or requires
itself through others is left out. Two mods conflict when both replace the same file, change the same letter in
different ways, are both translations, or say so. The one with the higher priority stays, then the one whose id comes
first.

The launcher refuses to enable a mod that conflicts with one that is on, or that would stop it from working, and says
why. What is left out at start is named in the log and on the Mods page. Choosing a translation in **Gameplay → Text
Language** turns the other translation off, because that is what choosing means there.

The built-in Brazilian Portuguese translation follows the same rule: with a translation mod on, it is off. Any other mod
goes with it; a file both change is the mod's. A mod's font without the letters of Portuguese gets them, and only one
that cannot take them is left out ([With mods](LOCALIZATION-PTBR.md#with-mods)).

## While the game runs

[mod_runtime.cpp](../launcher/mods/mod_runtime.cpp) runs once, before the game's code:

1. It reads `enabled_mods` and the manifests, and decides which mods are used.
2. It checks their files. What was verified is remembered in `.cache` and holds while the manifest, the sizes and times
   of the files and the game's archives are the same, so a normal start reads only a few bytes of each file.
3. It lays the files over the game's archives. For the game, each archive has the new files after its end and a table of
   contents that points at them. The archive on disk is only read ([file_overlay.h](../src/file_overlay.h),
   [runtime_file.c](../src/runtime_file.c)).
4. It writes the letter records into the program's memory.
5. For a translation, it tells the game to run in the language that is replaced. The Text Language setting stays as it
   is and counts again when the translation is off.

Nothing is done per frame, no archive is copied or rebuilt, and a mod takes only the space of its own files. If anything
fails, the game runs without that mod, and the log says so in its `Mods:` lines.

## With the port's own options

**Controller icons.** The Xbox icons are a reversible change to the installed archives
([scripts/prompts](../scripts/prompts/README.md)). When a mod replaces a texture that has icons, the launcher takes the
mod's texture and paints the icons on it in memory, so the two choices never touch each other's files and their order
does not matter. A texture is painted when the mod kept the game's own picture where the icons go, or when the port has
a patch made for that very texture, as for the eleven manual pages of the Russian translation. Otherwise the texture
keeps the mod's art and the Mods page says which one.

**Japanese Menu Buttons** changes no file of the game.

**Exit Game** is a third row the port draws into the title menu's picture, `gui/title.ftx`, in the language of the game
that is running. With the Russian translation, which does not change that picture, it is in English like the rest of the
title; with the built-in Brazilian Portuguese it is SAIR DO JOGO. A mod that redraws the picture gets the original menu of
two rows.

**Saves and trophies** are not touched by installing, enabling or removing a mod.

## Installing, interruptions and recovery

A mod is prepared in `.staging`, checked, and renamed into place. The one it replaces waits in `.old` until then. If the
launcher or the computer stops in between, the next start finishes or undoes the change. A lock keeps two launcher
windows from changing the mods at the same time. Cancelling, a full disk or a file in use leave everything as it was.

## Bug reports

The report and the log name the mods by id and version, say which are in use, and give the reason for those that are
not. They hold no text, picture or path of a mod.

## Tests

`.\tools\test.ps1 -Issue 2,10` builds and runs them on Windows and in `UbuntuBuild`. Most use a made-up game. The ones
for the Russian translation need the real files, which are only read:

| Variable | Names | Default |
| --- | --- | --- |
| `TSR_TEST_MOD_PACKAGE` | the Russian translation's `.pkg` | none: those tests are reported as SKIPPED |
| `TSR_TEST_GAMES` | a folder of installed games, as in `game/prepared` | `game/prepared` |
| `TSR_TEST_IMAGES` | the boot images of the nine versions | `cache/test-images`, when complete |

Instead of setting them, write `NAME=path` lines into `cache/test-paths.txt`, which Git ignores. The localization tests
need Python 3.8 or newer (`TSR_TEST_PYTHON` names another one).
