# Cheats

Eleven cheats, all off until the player turns them on. For players the short version is in the
[README](../README.md#cheats). This page is for whoever works on the port: what each cheat changes in the game's code, how it
tells an ally from an enemy, what makes it safe, and what has and has not been checked.

| Group | Cheats |
| --- | --- |
| Combat | Infinite Health, Infinite EP, Infinite Terminal Health, Instant Weapon Cooldown, Damage Multiplier (2, 4, 10, 25, 50, 100), One Hit Kill |
| Pilots | No Brain Overload, Experience Multiplier (2, 5, 10, 25, 100) |
| Resources | Infinite Meta-Skills, Meta-Chips Multiplier (2, 5, 10, 25, 100), Max Meta-Chips (a one-time action) |

Experience Multiplier, Meta-Chips Multiplier and Max Meta-Chips have a lasting effect: what is gained stays in the save the
player makes. The port writes no save itself.

## Where things are

| Part | File |
| --- | --- |
| The one table of cheats (name, description, setting, values, group, lasting or not), the session's state and the Max Meta-Chips request | [cheats.c](../src/cheats.c) |
| What the hooks do | [cheat_hooks.c](../src/cheat_hooks.c) |
| The places in the code of each build, their signatures, and the installation | [cheat_sites.c](../src/cheat_sites.c), [guest_hook.c](../src/guest_hook.c) |
| Settings in `user/tsr.ini` | [settings.cpp](../launcher/settings.cpp) |
| The launcher's page | [cheats_page.cpp](../launcher/cheats_page.cpp) |
| The F10 cheat panel, its size and list rules | [tsr_cheat_panel.cpp](../gpu/shim/tsr_cheat_panel.cpp), [tsr_cheat_menu.h](../gpu/shim/tsr_cheat_menu.h) |
| What a press on a cheat does, for the panel and the Options menu | [tsr_cheat_actions.cpp](../gpu/shim/tsr_cheat_actions.cpp) |
| The page in the Options menu, and the input of both menus | [tsr_options_menu.cpp](../gpu/shim/tsr_options_menu.cpp), [tsr_options_input.cpp](../gpu/shim/tsr_options_input.cpp) |
| The report on an unknown version | [build_survey.cpp](../launcher/build_survey.cpp) |

The launcher, the panel, the Options menu, the settings file, the log and the tests all read the same table, so a cheat is described in one
place only.

## Settings and session

- The launcher keeps one `cheat_*` line per cheat in `tsr.ini`: `0`, `1` or the factor. Anything else, a value the cheat does
  not offer, a missing line or a missing file means Off, so older settings files work as they are.
- The loader reads them once at the start (`tsr_cheats`, `cheats_start`), with or without the launcher window.
- The panel and the Options menu change the running session only (`cheat_choose`). They never write `tsr.ini`, and the next
  start uses the launcher's values again.
- Each hook looks at the value when it runs, so a change counts from the next hit, cost or reward. Turning a cheat off puts no
  earlier value back.
- **Turn off every cheat** and **Reset all settings** set all of them to `0`.
- Max Meta-Chips has no setting and cannot be on at a start.

## In the game

**F10** (`hotkey_cheats_menu` in `tsr.ini`, Controls page of the launcher) opens the cheat panel in the top right corner, and
closes it. It is the panel of Dragon's Crown Pro's port, with its size, colours and controls, showing the eleven cheats with
their state: Up and Down (D-pad, left stick or arrows) choose, Cross or A, Enter, Space or a click change, Circle or B and
Escape close. It never opens the Options menu, and while one of the two is shown the other one's key does nothing. Holding F10
counts once, the game never gets the key, and it turns nothing on. When a settings file already gives F10 to something else,
that keeps it and the panel's key is off until it is set. The panel is in Portuguese with the Portuguese (Brazil) text
language, and in English otherwise.

The Options menu (F1, or L3 + R3) has a **Cheats** page between Gameplay and Controls. It is the existing menu, with its input
rules: the game gets no input while it is open, nor the button that closed it until it is released. Confirm and cancel follow
Japanese Menu Buttons, and buttons are named for both controllers ("Cross (A)", "Circle (B)").

Max Meta-Chips asks first, with **Cancel** selected, in the panel as on the page. The port then waits up to two seconds for the game to look at its
Meta-Chips, and says what happened: given, already at the most, not readable, or not looked at because no save is loaded or the
game shows none where it is. Closing the menu, changing the page or cancelling withdraws the request.

A click is for the rows that were on screen when it began. An answer or a page name brings up other rows under the mouse, so
the second click of a double click there does nothing, and neither does a button let go after the rows changed. Double clicks
are recognized by the system's own double-click time; a later click, or one elsewhere, counts as usual. What was clicked is
applied after the frame is drawn, so a frame never mixes the rows of two pages.

## Whom a cheat applies to

The game's unit classes answer questions about themselves through virtual functions that only return true or false. The hooks
read those answers from the object's own table, without calling it, and compare the unit's side:

| Kind | How it is recognized |
| --- | --- |
| The player's Sentinel | answers "piloted" and is on side 0 |
| Enemy | answers "enemy" and is on side 1 |
| The player's side, as an attacker | any unit of side 0: Sentinels, what they deploy and what they fire |
| The terminal | the very object the running battle keeps as its terminal |

A unit is only looked at when its pointer is set and aligned, its table lies inside the game's image, and the answering function
is there and has exactly the expected code. Everything else, such as an unknown class, another side, an empty pointer or a unit
that is gone, keeps the game's own behaviour. No pointer is kept between two calls: the battle, its terminal and the unit whose
turn it is are followed from the game's own variables each time.

In every build but the first Japanese one there are 48 unit classes: 2 piloted, 4 enemy, 4 deployable, 34 shots and 4 others, the
terminal among them. Japan 1.00 has 41 (2, 4, 2, 32 and the terminal), with other places in the table.

## Places in the code

Offsets are those of USA 1.02. The other builds have their own in `kBuilds`.

| Place | Offset | Replaced | What the hook does |
| --- | --- | --- | --- |
| Damage | `0xbb42b` | store of the hit's damage, before it is taken from the HP | 0 for a protected unit; multiplied, or raised to the enemy's HP, for a hit of the player's side on an enemy |
| EP spending | `0xfcbcb` | call that sets the unit's EP after a weapon | the value becomes the EP the unit has |
| EP check | `0xc9260` | the comparison of cost and EP | answers "enough" when a Sentinel of the player has the turn |
| Weapon wait | `0xfcc5f` | call that adds the weapon's wait | the wait becomes 0 |
| Brain load | `0x101a28` | addition of a battle's load to the pilot's | the addition becomes 0 |
| Experience | `0x1b36ed` | the cap by what is missing to the last level | the gain is multiplied before the cap |
| Meta-Chips of enemies, of results | `0x105b33`, `0x104e3b` | addition of the gain to the Meta-Chips in hand | the gain is multiplied before the game's own cap |
| Meta-Chips of events | `0x327389` | the same in the event function | the same; a price is negative and stays as it is |
| Meta-Chips in hand | `0x104d26` | the read of the value for a menu | carries out a confirmed Max Meta-Chips, once |
| Meta-Skill use, gauge | `0x100779`, `0x10078e` | the calls that take a use and empty the gauge | the call is left out |
| Meta-Skill readiness, count | `0x106ab0`, `0x1071f0` | the answers "is the gauge full" and "how many uses are left" | full, and at least one where the battle allows any |
| Active unit, terminal | `0xfcada`, `0x1d8ead` | nothing: only read | lead to the unit whose turn it is and to the terminal |

### Combat

HP is a 32-bit integer; EP and the wait are floats.

- **Infinite Health** sets the damage to 0 instead of writing HP, so repair, healing and the maximum stay the game's. A heal is
  negative damage and is never touched.
- **Story events** come out as they are meant to. A kill the game itself orders carries a flag the hook respects, and the HP a
  scripted enemy may not fall below is applied by the game after this place, so One Hit Kill does not end such a fight early.
- **Damage Multiplier** stops at 9,999,999, and a hit that is stronger without the cheat stays as strong. **One Hit Kill** deals the
  enemy's remaining HP, or the hit's own damage when that is more. It comes before the multiplier. A hit of nobody is left alone.
- **Infinite EP** needs both places: without the check the game would refuse a weapon, without the other one it would go below
  zero. The costs shown do not change, EP recovers and is capped as always, and a weapon the unit does not have is not offered.
- **Instant Weapon Cooldown** covers the wait of weapons. Moving, defending and scripted waits use other calls.

### Pilots

- **No Brain Overload** keeps a battle from adding load. The value stays where it is, so a pilot at 1000 or more, who has to rest,
  still has to, and what the story does to a pilot is not touched.
- **Experience Multiplier** works on the gain of a battle before the game's cap: what is missing to the most at level 99.

### Resources

- Meta-Chips are a 64-bit integer that counts tenths. The game's own most is 9,999,999,990, shown as 999,999,999; it is in the
  code that adds them, and the cheats use the same number. Multiplying stops there, so nothing overflows.
- **Max Meta-Chips** is a request in four steps: idle, waiting, running, done. The game's thread takes it with one atomic step when
  the game reads its Meta-Chips, so it happens once however often the value is read. A value below zero or above the most is refused
  and left as it is. A request that is not taken does not outlive the menu, so it cannot reach another save.
- **Infinite Meta-Skills** is about the gauge and the uses of a battle, not about Meta-Chips. A battle that allows no Meta-Skills
  has 0 as its most uses and keeps it, so nothing is unlocked.

## What makes a hook safe

1. The build must be one of the nine supported ones, recognized by the installer. An unknown build gets no hook, even when its code
   looks the same. An executable that is equivalent to a supported one is that build.
2. Each place must have its code, with open bytes only for addresses, exactly once in the image and at the build's offset.
   Changed, missing, moved, repeated or cut off code makes it unusable.
3. Places that belong together (EP; the three Meta-Chip gains; the four of Meta-Skills) are changed all together or not at all.
   The other cheats go on working.
4. `guest_hooks_install` checks every hook of a group before it writes the first byte.
5. A hook replaces whole instructions of 5 to 16 bytes that nothing jumps into. The stub keeps flags, general registers and
   xmm0-7; the handlers are compiled without vector registers, so the others are never used.
6. Only the image in memory is changed. `eboot.bin`, the boot image and the archives stay as installed.

A cheat that cannot be used is shown as **Unavailable** with the reason, and has the value Off whatever the settings say.

## Builds

| Build | Code | Infinite Health, Damage Multiplier, One Hit Kill, Terminal | EP | Cooldown | Brain | Experience | Meta-Chips (gain, most) | Meta-Skills |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| CUSA19610 USA 1.00 | own | yes | yes | yes | yes | yes | yes | yes |
| CUSA19610 USA 1.01 | own | yes | yes | yes | yes | yes | yes | yes |
| CUSA19610 USA 1.02 | own | yes | yes | yes | yes | yes | yes | yes |
| CUSA19620 Europe 1.00 | USA 1.00 | yes | yes | yes | yes | yes | yes | yes |
| CUSA19620 Europe 1.01, both packagings | USA 1.01 | yes | yes | yes | yes | yes | yes | yes |
| CUSA10602 Japan 1.00 | own | yes | yes | yes | yes | yes | yes | yes |
| CUSA10602 Japan 1.03 | own | yes | yes | yes | yes | yes | yes | yes |
| CUSA10602 Japan 1.04 | own | yes | yes | yes | yes | yes | yes | yes |
| CUSA18093 Asia 1.00 (VERSION 01.01) | own | yes | yes | yes | yes | yes | yes | yes |
| CUSA18093 VERSION 01.02, unknown executables | - | no | no | no | no | no | no | no |

"Yes" means that every place was found in that build's real boot image and that the pieces of its code around those places, run
by themselves with the hooks on made-up units and a made-up save, left the values this page says in memory. It does not mean the cheat was played on that build.

## With the port's other features

The places share no byte with those of Skip Intro, Exit Game, Render Resolution, the save thumbnails, Japanese Menu Buttons and
the LZCNT rewrite in any of the nine builds. Mods and translations replace resource files and do not touch code.

## Logs and reports

The log's `Settings: Cheats` line names what was asked for and marks what is unavailable. `Cheats:` lines say how many cheats and
hooks there are, which place did not fit, and each change made in the Options menu. Nothing is logged per hit or frame. The report
on an unsupported version tells which of the eight groups of places its code has; a match is a hint for adding support and turns
nothing on. Neither holds anything about the player or a save.

The port has no online play and answers the game's score functions as signed out, so nothing gained with a cheat is sent anywhere.
Trophies are the game's own decision: Max Meta-Chips can bring one for Meta-Chips sooner.

## Cost

Finding the places is one pass over the image at the start. After that a hook runs only when the game does the thing it changes;
with its cheats off it reads their values and returns. There is no thread, no lock, no allocation, no file access and nothing
per frame. The cost has not been measured.

## Limits

- What Sentinels deploy, and Sentinels that defend by themselves, keep their normal health and EP.
- The costs and waits the game shows do not change.
- Pilots who are already overloaded still have to rest.
- Max Meta-Chips needs a moment in which the game reads its Meta-Chips: a battle, or a menu that shows them.
- A gain of a cheat cannot be taken back, except by loading an earlier save.

## Tests

```powershell
.\tools\test.ps1 -Issue 11                     # both programs, on Windows and Linux
.\tools\test.ps1 -Issue 11 -Platform Windows
```

| Program | What it covers |
| --- | --- |
| `tsr-cheats-tests` | settings, session, every cheat's rules, unit kinds, limits, damaged and foreign images, partial sets, other patches, diagnosis, and wrong implementations that must be noticed |
| `tsr-cheats-menu-parity-tests` | F10 through the program's own overlay: the panel alone, its place, size, rows and colours at several sizes and DPI, its controls, the question and Portuguese. `.\tools\test.ps1 -Group CheatsMenuParity`, with counterproofs |
| `tsr-cheats-ui-tests` | the launcher's page and the Options menu by mouse, keyboard and controller, the question, held buttons, double clicks, lost focus, layout at 100, 125, 150 and 225% and in a window of 853x440. The frames are drawn without a window |

The first runs the hooks inside the game's own instructions: on a made-up image written from the signatures, and on the real boot
images when they are in `cache\test-images` (or `TSR_TEST_IMAGES`), which are only read. Without them those parts are reported as
skipped, never as passed. Units and the save are made up in both cases.

Both programs print `start` with a scenario's name before it runs, and `step` before each part of a longer one, so the output of
a crash ends with what was running. In the menu's scenarios such a line gives the size of the screen and every input after the
number of the last frame drawn before it, with a dot for each of the next frames that came to its end. Scenario numbers on the
command line, as in `tsr-cheats-ui-tests 190 219`, run only those. After a failed check, the indented lines tell the build, whether its real code or a made-up
image ran, the cheats in effect and the last piece of game code with its values.

Only playing can show how it all looks and feels: a whole battle with each cheat, scripted fights, results and level-ups, the
menus after Max Meta-Chips, and a save made and loaded afterwards.
