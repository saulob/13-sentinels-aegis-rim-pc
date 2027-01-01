# The exclusive Brazilian Portuguese translation

Brazilian Portuguese is a built-in language of this port, developed specifically for it. This page describes its tools, its
texts and pictures, and what the port does with them. [README.md](../README.md#exclusive-brazilian-portuguese-translation)
tells players what it covers and how to choose it.

The launcher lists Português (Brasil) under Text Language when the embedded translation is whole, not empty, and has
`"released": true` in `localization/pt-BR/language.json`, as it does now. A build whose list of texts is damaged leaves the
language out. A damaged table of texts is found when the game starts: the log says why, and the game starts in the official
language that was chosen before. A single text the port cannot replace safely stays in that language too.

It does not use a mod. The mod of [localize.py](LOCALIZATION.md) carries the game's own files and is made on one PC; the
port's corpus has translations and hashes only, so it can be in the program.

## From the corpus to the screen

1. The build embeds `localization/pt-BR` (`language.json`, `texts/*.json`, `sources/*.json`, `visual/*.pic`). Texts and links
   are compressed; `context` and `history` stay out of the program. With another language chosen only `language.json` is read.
2. At the start [game_translation.cpp](../launcher/localization/game_translation.cpp) reads the player's own text tables,
   finds each record by the hash of its text, checks the translation and builds the table in memory. The corpus is
   released when the tables are made.
3. Fonts get the letters they lack, drawn into blank cells of a copy, and their records in the program's memory.
4. A picture with words is redrawn the first time the game reads it.
5. The new files are laid over the archives through the same path as mods. The files on the disk are never written.

The launcher and the in-game menus take their text from
[pt_br_ui_text.cpp](../launcher/localization/pt_br_ui_text.cpp), keyed by the English string; the trophy page takes the
names of the trophy set from the corpus's `dbtrophylist`. Logs and diagnostic reports stay English.

A character is taken as drawable when it is one of the letters of `language.json`, when it is a Latin letter with a record in
every font of the texts, when it is a punctuation mark the font has or the port lends it, or, on any other page, when the
game's own texts of that version show it. The tools (`fonts.drawer`) and the port (`Drawable`) go by the same rule.

A text whose source, values, marks or letters do not fit stays as the game has it, and the log says why. Text tables, fonts
and overlay are one set: when the fonts cannot be completed or an archive cannot be laid over, none of it is used. A
picture that does not fit is left out alone.

The corpus goes by the English text. Other regions need `sources/sources-<language>.json`, which names the English id for
the hash of the Japanese or Chinese text. Without a link the text stays in the game's language. No other version's files
are needed. The language it takes the place of is the one chosen before it: English,
Japanese, or either Chinese of the Asian version (`replaced_language` in the settings); the voices are untouched.

### With mods

| Also in use | What happens |
| --- | --- |
| A translation mod, such as the Russian one | It is used; Portuguese (Brazil) is off, with a log line |
| A mod that replaces a text table or a picture | The mod's file is used, the rest is translated, `PTBR_MOD_CONFLICT` for each |
| A mod with a font of the game that has every letter | The mod's font is used as it is, `PTBR_FONT_OF_MOD` |
| A mod with a font that lacks some of the letters, or leaves them blank | They are drawn from the mod's own letters and accents into blank cells of a copy in memory; the mod's file stays as it is |
| A mod with a font that cannot take them: another kind of picture, no blank cells, or without characters the game's font has | That font alone is left out for the game's own, `PTBR_FONT_LEFT_OUT`, and **Text Language** names the mod. The rest of the mod and the whole translation stay on |
| Exit Game | It has a Portuguese label of its own and recognises the redrawn `gui/title.ftx` by its content. It changes `gui/title.mbs` while the game runs, so a translated one is refused |
| True Ultrawide | It continues the painting of the title screen, which is not redrawn: only the blocks of the menu words change |
| Xbox icons | They change some of the same pages; the packs have those pages for both sets of icons |
| Japanese Menu Buttons, Skip Intro, Cheats | Other files or none: no conflict |

The file layer has room for 16 overlaid files and refuses a second one for the same file. Mods and translation are
composed into one overlay per archive, so a version uses at most as many as its language has archives.

[font_choice.h](../launcher/localization/font_choice.h) decides the font at every start from the mods that are on then, so a
mod that is updated, turned off or removed needs nothing installed again. Which mod wins when two replace the same font is
settled before that, by the [rules for all mods](MODS.md).

## Pictures and videos

A picture with words is not in the repository. `visual/<name>.pic` holds only the 16-byte blocks that were redrawn, with the
size and the checksum of the file before and after, for each version of it and, where a page shows buttons, for the
PlayStation and the Xbox icons. The rest comes from the player's own copy. [picture_pack.h](../launcher/localization/picture_pack.h)
reads the packs and [picture_pack.py](../tools/localization/picture_pack.py), which describes the format, writes them.

A pack is applied in memory when the game first reads the file. When the file is none of the known versions, or the result
does not have the expected checksum, the game gets its own picture and the log has `PTBR_VISUAL_REJECTED`.

[PICTURES.json](../localization/pt-BR/context/PICTURES.json) has every picture of the nine versions, each once, by its hash:

| State | Meaning | Pictures |
| --- | --- | --- |
| `redrawn` | Its words are in Portuguese | 216 |
| `kept` | It has letters that stay, with the reason: a brand, a name, a sign of the scenery, the label of an object, strokes that imitate writing, print too small to read, the official logo, a word the game never shows | 328 |
| `other language` | A picture of an official language that Portuguese never uses | 224 |
| `no words` | Nothing to read in it | 1,201 |

### Which pictures are translated

The pictures follow the official Spanish localization. Where it has a picture of its own the Portuguese one is redrawn: the
interface, the battle words, the character cards, the cockpits, the title menu, the manual, and six objects whose words are
what the player is there to read. Where it keeps the art, so does Portuguese: signs, packages, posters, the labels of the
other Mystery Files, START, and the pictures of the credits. The description of each object is always in Portuguese.

Three pictures go further than the Spanish ones. `gui/battleinterface.ftx` has the words of every official language in one
picture, `gui/change_shinonome.ftx` has another name card in Japan and Asia, and `other/destroyed.ftx` tells the outcome of
a fight.

The Asian version labels eleven objects of the Mystery Files in Chinese, where the western versions leave them in Japanese.
They stay for the same reason. A pack holds nothing but what was drawn for this translation, never the art of another version.

[SPANISH_PARITY.json](../localization/pt-BR/context/SPANISH_PARITY.json) has the comparison: for each picture that Portuguese
or Spanish redraws, its function, what each does, the decision with its reason and evidence, and the bytes before and after.
A new pack needs a row there.

The game's 13 videos are the moving backgrounds of the character selection. They are the same in every
region and have no caption, message or subtitle from the first frame to the last; the signs of the street and station
scenes are scenery and cannot be read. The translation has no subtitles over videos. The event scenes run in the game's engine, and their dialogue is
in the text tables.

`ptbr.py visual` fails when an archive of a version has a picture or a video that nobody decided about there, when a
picture Portuguese shows is left as another language's, when one that a version has redrawn is called the same everywhere,
when a pack and the inventory disagree, or when the packs are not what the comparison with the Spanish ones decided.

## The tool

[ptbr.py](../tools/localization/ptbr.py), Python 3.8 or newer, no package needed (`visual --preview` and `--redraw` need Pillow and
numpy). It reads `game/prepared` and writes to `cache/localization/pt-BR`; `--cache FOLDER` names another place for the scans
it uses again. Its help lists every command.

| Command | Result |
| --- | --- |
| `inventory` | `inventory.json`, `inventory.md`, `records.csv`, `resources.csv` without texts; `records.jsonl` with them |
| `roundtrip` | Every table written back byte for byte, and with one longer text |
| `validate` | `validation.json` (proven errors, differences between versions and estimates, each apart), `growth.json` (how many texts would pass the widest line of their table at +10, 25, 50 and 100 %) |
| `coverage`, `missing`, `duplicates`, `progress` | How far the translation is |
| `parity` | `parity.json`, and `sources/`; `--write` keeps the links of translated texts in `localization/pt-BR/sources` |
| `formats` | `formats.json`: whether files no tool reads as text hold words, and the streams of the videos |
| `fonts` | `fonts.json` and pictures of sample phrases in every font |
| `visual` | Whether every picture and video is decided and every pack fits; `--preview` shows one, `--redraw` puts a changed one in its pack (`--xbox` for the Xbox icons) |
| `conflicts` | Installed mods that share files with the translation |
| `batches`, `resume`, `context`, `handoff` | The five batches, where to go on, what one unit needs, notes for the next session |
| `glossary`, `characters`, `continuity`, `quality`, `review` | What was decided, who speaks, and what has to be looked at again |
| `readings` | `readings.csv`: for every text, its last whole reading and whether it changed after it; `readings read FILE` records the ids in a file as read |
| `telemetry` | The `PTBR_` lines of the logs, regressions between sessions and a work list |
| `all` | Everything above that only reads, but `resume`, `context` and `handoff` |

`records.jsonl`, `scans/`, `batches/` and `fonts/` come from the game. Do not share or commit them. The tool refuses
to write these inside the repository outside of `cache` and `build`. Translations, answers and notes go to
`localization/pt-BR` with the commands that write: `batch import`, `review`, `readings read`, `handoff` and `--write`.
`--write` stops when a version that is missing on this computer would lose links the port needs.

## What is kept on the disk

No archive and no package is ever copied, linked or rebuilt. A prepared version is read in its place, by ranges. An update
that is not prepared is its base with the update's changes over it, in memory: `tsr-ptbr-real-tests 1` reads the changed
text files and fonts out of the package into a **pack**, `cache/localization/updates/archives/<id>.bin` with a list beside
it, and each version names its packs. Versions with the same archive share one. Without the packages, the packs or the
whole cache, what cannot be read is SKIPPED and the rest goes on; what is missing is made again, one pack or scan at a time.

| Part of `cache/localization` | What it holds | Made again when |
| --- | --- | --- |
| `updates` | Packs | The archive in the package or the format of the packs changes |
| `pt-BR/scans` | What was read of each version, compressed | The game's files or the tools that read them change |
| `pt-BR`, the rest | Reports and translation sheets | Each run writes them over |

Both platforms use the same packs and scans (`TSR_TEST_LOCALIZATION`). Before each write
[storage.py](../tools/localization/storage.py) and `tests/storage_guard.h` refuse a whole archive under any name, a file
over 64 MB, a run over 300 MB and a path that leaves the cache through a link, and name the file, its size and the step.
This is for these tools and tests alone: installing a game is not limited.

A folder `cache/localization/games` is from older tests. Nothing makes or reads it.

## The five batches and their units

The translation is done in exactly five batches, `PTBR-T01` to `PTBR-T05`, each made of small units, and all five are done. How to work through
them, in any number of sessions, is in [context/README.md](../localization/pt-BR/context/README.md) (in Portuguese), and
what each batch holds in [BATCHES.md](../localization/pt-BR/context/BATCHES.md).

```powershell
python tools\localization\ptbr.py resume                # what is done, repaired from the translations themselves
python tools\localization\ptbr.py batch next            # writes cache\localization\pt-BR\batches\<id>.json
#   fill in "translation" and "state"
python tools\localization\ptbr.py batch import cache\localization\pt-BR\batches\<id>.json
```

A unit has at most 150 records and 2,500 words (`--records`, `--words`, `--tokens`) and never splits a conversation that
fits. `--category`, `--table`, `--character` and `--event` choose a part. The plan depends on the game's texts alone, so
finished work never moves a unit. The token numbers are estimates.

An import with one error changes nothing. A translation that is replaced is kept in `history/`. Reading the game again
never changes a translation; a text no version has any more is marked `stale` by `validate --mark-stale`, and only when
every western version was read.

## States

| State | Shown by the game |
| --- | --- |
| `translated`, `needs_review`, `reviewed`, `validated`, `approved` | yes |
| `pending`, `stale`, `rejected`, `blocked`, `ignored`, `unsupported` | no |

`builds` in an entry gives another text for one version: `"builds": {"CUSA10602-1.00": "..."}`.

## Other editions

Four places in `context/` keep what somebody read, without a text of the game:

- `LINKS.json`: links between a text of another edition and the English one that no number of the game proves, and `own`, the
  translation of a text only one edition has. A read link never replaces a proven one; one that differs fails `parity`.
- `FITS.json`: the largest text of the game's official western languages in each place, which `quality` compares with.
- `PORT_REVIEW.json`: the port's rows that were read, by the hash of both texts.
- `readings/`: the hash of each translation when it was last read whole. A changed translation fails `readings` until it is
  read again. Texts of marks or numbers alone, and kept ones, are counted apart.

`parity --write` puts the links and `own` in `sources/sources-<language>.json`, with the ids nobody linked in `unlinked`. A
table named `table@records` holds links for the version whose table has that many records. `editions.json` counts, for each
edition and batch, the texts translated, kept, of a later batch, refused and without a link; they add up to its texts. Its
`refused` names each text that the fonts or the marks of that edition would not take, with the reason. `sources/owners.json` has the
batch of every text and why a kept one stays, for the log; `parity --write` makes it too.

## The log

With Portuguese (Brazil) chosen the run log has `PTBR_` lines and one `PTBR SUMMARY`. Each kind of event is printed once
for each subject and then counted; the counts come at the end. A summary is also written at most once a minute while new
files are read, so a crash leaves one. `TSR_PTBR_LOG=detail` prints every event, `TSR_PTBR_LOG=1` keeps the log also
where a version does not offer the translation. In an official language nothing is logged or watched. Texts of the game, personal paths and saves never appear, and nothing is sent; a bug report takes the
lines as it takes the `Mods:` ones, without the list of files read.

The port also watches three places of the game's code: where it takes a text out of a table, where a text element is given
its text, and the end of the function that draws one. They are watched only while such a log is kept. A text is known by its
content, so every screen counts, and only numbers are written. The memory for this has a limit; `WatchBytes`
is what is in use, and texts beyond the limit are counted in `LostTexts`.

| Field | Meaning |
| --- | --- |
| `ReadRecords` | Texts in table files that were read |
| `ReviewedRecords` | Translations in use that were reviewed; older logs call it `ValidatedRecords` and leave most of them out |
| `OtherVersionRecords` | Translations of texts this version does not have; `UnknownRecords` in older logs |
| `MissingRecords` | Texts left in the original: `KeptRecords` on purpose, `PendingRecords` of a later batch, `UnlinkedRecords` without a known English text |
| `RequestedRecords` | Texts the game asked for: `RequestedTranslated`, `RequestedKept` in the original on purpose, `RequestedEmpty`, and `RequestedUntranslated`, which should be 0 |
| `VisualsMade`, `VisualBytesMade`, `VisualReads`, `VisualBytesKept` | Pictures redrawn in memory, their bytes, how often the game read them, and what is in memory now; all 0 in another language |
| `VisualsRead`, `VisualsApplied`, `VisualsRejected` | Pictures with a pack that the game read, those it got redrawn, and those that stayed the game's own |
| `GivenRecords` | Those of them that a text element was given |
| `ObservedRecords` | Those of them that the draw queue took; `unknown` when no request matched a table |
| `UnknownRequests` | Requests of a table that was not recognised; `PTBR_REQUEST_UNKNOWN` tells its size, records, the code that asked, frames and scene |

`PTBR_PRESENTED` counts the different texts that were drawn, by what they are. `OriginalLanguage` is its short answer:

| Value | Meaning |
| --- | --- |
| `seen` | A text in the game's own language was drawn where Portuguese was to be; each has a `PTBR_TEXT_OBSERVED` line |
| `possible` | A text of no table was drawn and reads like the game's own language |
| `none-identified` | None is known, but some drawn texts are in no table (`PTBR_TEXT_UNKNOWN`) or could not be noted |
| `none-seen` | Every text that was drawn is known, and none is such a text |
| `not-observed` | Nothing drawn was noticed, so nothing can be said |

A session that never leaves the title screen ends with `Given=0`, `Drawn=0` and `not-observed`: the game reads its tables while
it starts, which are the `Requests`, and the title's words are pictures, told by `VisualsApplied`. `Note` says so.

| Class | Meaning |
| --- | --- |
| `PT_BR_TRANSLATED`, `PT_BR_EMPTY` | As they say |
| `PT_BR_DYNAMIC` | Put together from known texts and values |
| `PT_BR_PROPER_NAME`, `PT_BR_SYMBOL`, `PT_BR_TECHNICAL`, `PT_BR_INTENTIONAL_ORIGINAL` | Stays on purpose, by the decision in `KEPT.json`; never guessed from the text |
| `PT_BR_UNKNOWN` | In no table |
| `PT_BR_UNTRANSLATED` | Problem: has no translation |
| `PT_BR_REFUSED` | Problem: its translation did not pass the checks of this version |
| `PT_BR_FALLBACK` | Problem: the whole table stayed the game's |
| `PT_BR_OTHER_VERSION` | Problem: nobody linked this version's text to an English one |
| `PT_BR_RENDERED_ORIGINAL` | Problem: the original of a text that has a translation |
| `PT_BR_PARTIAL` | Problem: part Portuguese, part original |
| `PT_BR_FOREIGN_SCRIPT` | Problem: in no table, with Japanese or Chinese letters |

A line has the id, table, index, batch, reason, version, hash, how often it was given and drawn, the first and last frame
and the last script read before each, never the text. `telemetry` adds the category and the character from the records.
`RequestedUntranslated` and `Problems` add up the problems; `RequestedKept` adds up what stays on purpose.

`stage` is the furthest step a text reached: `asked`, `given`, `transparent`, `dropped` (the game left it out of its draw
queue, as in a frame it skips), `drawn` (the queue took it) or `presented` (and a frame was presented after that).

`PTBR_CORPUS` has `texts_sha256` and `pictures_sha256`, the translation the program was built with. `telemetry` compares them
with the repository's, so a log of an older build is recognised, and the package scripts refuse a program built with
another one.

`PTBR_VISUAL_HIT` says that a picture was asked for and `PTBR_VISUAL_APPLIED` that the redrawn one was given.

With `TSR_PTBR_LOG=detail`, which logs every picture, `telemetry` also counts what the pictures the game read are: in
Portuguese, the original art that the Spanish version keeps as well, without words the player needs, of a mod, or of a kind
that must not happen: a Portuguese picture in another language, one redrawn without need, or the original in place of a
Portuguese one.

The queue and the next frame are the last steps the port knows: a text may still be outside of the screen, cut by its edge
or behind something, so `OutsideOfThePicture` and `ProvenCuts` are `not-measured`. Words inside pictures and videos are not
observed.

`PTBR_TEXT_OVERFLOW` compares the widest line with the official western texts of the same place (`text_widths.inc`, made by
`fits --write`), and is an estimate: the game wraps a long text and cuts none. A thought cloud is the exception: its 465 is
where every version starts to shrink the text. `PTBR_TEXT_CLIPPED` is one
too, from the most lines the game itself has in that table; in Japanese and Chinese, whose texts are shorter, the lines of
the official western texts count besides. A table that only one version has is measured as the one its English texts are from.

## Tests

```powershell
.\tools\test.ps1 -Group PtBrFinal                 # the whole translation in one run, each test once
.\tools\test.ps1 -Group PtBrFinalReview           # after run_090: the built programs, the nine builds' own archives, the last review's changes
.\tools\test.ps1 -Group PtBrRun087Fixes           # what failed in run_087 and what its fixes touch
.\tools\test.ps1 -Group PtBrRun088Fixes           # the seven executions of run_088 that failed, affected scenarios only
.\tools\test.ps1 -Group PtBrRun091Fixes           # the four programs of run_091 that failed, affected scenarios only, on both platforms
.\tools\test.ps1 -Group PtBrRuntimeObservation    # which texts reach the screen, in which language, and what shares that code
.\tools\test.ps1 -Group PtBrRun093Fixes           # the six programs of run_093 that failed, affected scenarios only, and the official languages
.\tools\test.ps1 -Group PtBrRun094Fixes           # the two programs of run_094 that failed, with all nine builds
.\tools\test.ps1 -Group PtBrTitleAlignment        # the three rows of the title menu, with pictures in build\ptbr-title-alignment
.\tools\test.ps1 -Group PtBrT01,PtBrT05           # some batches, from PtBrT01 to PtBrT05; each group also works alone
.\tools\test.ps1 -Group PtBrInfrastructure        # everything
.\tools\test.ps1 -Group PtBrInfrastructureFixes   # without the Russian translation, the mods, the text watch and the parity suite
```

| Program | What it covers |
| --- | --- |
| `tsr-ptbr-runtime-tests` | From the settings file to the bytes the game reads, on made-up games |
| `tsr-descriptor-reads-tests` | One descriptor read by several threads |
| `tsr-text-watch-tests` | The places where the game takes, gives and draws a text, in the nine builds' code, and the game's own routines run with the hooks |
| `tsr-ptbr-counterproofs` | The same rules with a defect in a copy of the port's sources (`tests/ptbr_defects`) |
| `tsr-ptbr-tools-tests` | `tests/ptbr_tests.py`, defects in the tools, and the same letters, ids and verdicts in the port |
| `tsr-ptbr-real-tests` | Your own files, only read. A version that is not here is SKIPPED |
| `tsr-ptbr-storage-tests` | What the tests keep on the disk, with small made-up archives |
| `ptbr-t01` to `ptbr-t05` | `tests/ptbr_batch_tests.py`: every record in one state and reviewed, values, terms, lines, answers, evidence and the links of each edition, each check against a defect |
| `tsr-ptbr-t01-tests` | Every translated batch laid over the real files in memory: each text and picture applied, none refused or without a link |
| `tsr-ptbr-product-tests` | Builds the program and reads its file, on each platform: every text, picture and link of this checkout is in it, whole and once, and offered; old, cut and damaged programs are refused |
| `tsr-ptbr-ui-tests` | The port's rows, buttons, questions and Cheats page in Portuguese in nine picture sizes at 100, 150 and 225% |
| `ptbr-links` | The links read text by text and what run_086 found, on made-up games |
| `ptbr-final` | `tests/ptbr_final_tests.py`: every picture and video decided, the pictures against the official Spanish ones, every pack against its picture, the size report below, the title menu, the settings file, the documents, the package scripts, no text of the port that says the language is missing, and what `tsr-ptbr-product-tests` measured on both platforms |
| `ptbr-report-files` | `ptbr.py reports`: the reports that go into the archive below |
| `ptbr-reports` | The storage report and the archive below, on made-up runs |

These tests tell whether a batch is whole and what the port does with it. Whether it reads well is told by the review
(`context/REVIEW.json`), which is the work of a reader.

[size_report.py](../tools/localization/size_report.py) measures what the translation adds: `ptbr-size-report.md` and `.json`,
by category, with the files before and after, what the program holds, the largest files, the cache, and the memory of the
sessions whose logs were read. It builds nothing: a program or package that is there is measured, and is named as older when
it has another translation. `tsr-ptbr-product-tests` leaves `product-windows.json` and `product-linux.json`; what a program
grew by is told without its debug information, against the program of the same configuration from before the translation.
`--built` tells only the programs that are built; `build.ps1` and `build.sh` end with it.
[SIZES.json](../localization/pt-BR/context/SIZES.json) has the measures from before, and why the packages of 0.1.0 are not
compared. It fails when sums do not add up, a program grew by more than its texts and pictures explain, a file is there twice, a file or the cache is too large, copies of games are back, or a program has
a picture twice or notes only the authors need.

A test that could not make a check it owes is PARTIAL, SKIPPED or BLOCKED, never PASS, and the run says which check of
which version is missing.

The reports of the run are in `cache/localization/pt-BR` on Windows, and in the mirror's `cache` on Linux. None of this
shows how a text looks in the running game.

Each run also leaves two files next to `validation.log`, after a failure too: `storage.json`, the size of the cache before
and after, and `ptbr-reports.zip`, at most 5 MB. The archive has the names in
[shared_reports.txt](../tools/localization/shared_reports.txt) and the size report alone, those of this run that hold no text of the game and no
path of the computer; `manifest.json` in it says what is absent and why. The run prints `Reports: <path>` and then
`Log: <path>`.
