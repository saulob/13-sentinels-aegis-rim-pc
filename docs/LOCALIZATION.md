# Translating the game

`tools/localization/localize.py` takes the texts out of your own copy of the game, keeps the translations apart from
them, checks them, and makes a [mod](MODS.md) the launcher installs. It needs Python 3.8 or newer and nothing else. The
game is only read.

Brazilian Portuguese is included as an exclusive built-in translation developed specifically for this PC port. It needs
no mod and no separate download. Its texts, glossary and other resources are maintained under `localization/pt-BR`, and
[LOCALIZATION-PTBR.md](LOCALIZATION-PTBR.md) describes how it works.

Additional community translations can use the localization and [modding](MODS.md) formats documented below. The formats of
the game's own files are in [LOCALIZATION-FORMATS.md](LOCALIZATION-FORMATS.md).

## The steps

```powershell
$game = 'game\prepared\CUSA19620-1.00'
$work = 'cache\localization\eu100'

python tools\localization\localize.py extract  --target CUSA19620-1.00 $game --work $work --language localization\pt-BR
#   translate in cache\localization\eu100\catalog\*.json
python tools\localization\localize.py import   --work $work --language localization\pt-BR
python tools\localization\localize.py validate --work $work --language localization\pt-BR
python tools\localization\localize.py build    --target CUSA19620-1.00 $game --language localization\pt-BR --out cache\localization\mod --allow-missing
python tools\localization\localize.py report   --work $work --language localization\pt-BR
```

| Command | What it does |
| --- | --- |
| `extract` | Writes one catalog per text table to the work folder, with the translations the language folder already has, and `inventory.json` |
| `import` | Checks the catalogs and takes their translations into `localization/<language>/texts`. With one error nothing is imported |
| `validate` | Checks every translation of the language folder, and counts what is missing. Several `--work` folders check several versions of the game |
| `build` | Makes the mod folder: the text tables, the fonts with the letters they lack, and `manifest.json`. Texts without a translation stop it, unless `--allow-missing` leaves them in the original language |
| `report` | Texts, words and characters per table, coverage, textures and letters the fonts lack. `--against` compares two versions, `--json` writes the numbers to a file |

`--target` is the version, the folder with `eboot.bin` and the `.CPK` files, and after it the folders of any update laid
over it. A folder the port installed already has its update in it. `build` takes several `--target` and makes one mod
for all of them.

Install the result on the launcher's Mods page with **Install mod... → From extracted folder...**.

**The work folder and the mod hold the game's own texts and pictures.** Do not share the work folder and do not commit
either: inside the repository the tool only writes them to `cache/`, which Git ignores. `localization/` holds
translations, a glossary and settings only. Of the original texts it has single terms and short quotations in the notes.

## Files

A catalog entry in the work folder:

```json
{
 "id": "sysmsg-0123456789-0",
 "record": 12,
 "source": "Save %d of %d?",
 "translation": "",
 "state": "",
 "context": {"before": "sysmsg-...-0", "after": "sysmsg-...-0", "same_text": ["sysmsg-...-1"]},
 "keep": ["%d", "%d"]
}
```

Fill in `translation`, and `state` with `translated`, `reviewed` or `validated`; texts in another state are not used. The rest is for reading. The table's `kind` at the
top of the file says what its texts are: dialogue, menus, Mystery Files and so on.

The id is made from the table, the original text and which of its equal texts in the table it is. The order of the
entries does not matter, and an update that inserts texts does not move any translation. A text that an update changed
gets a new id, so its old translation is never shown for it: it is reported as missing.

Equal texts are separate entries on purpose, because two characters may say the same word and mean different things.
`same_text` lists the others, and nothing is copied between them.

`localization/<language>/` has `language.json` (tag, name, the game language it replaces, the letters it needs, and the
mod's id, name, version and author), `context/GLOSSARY.json` or `glossary.json`, and `texts/<table>.json` once something was
imported.

## What is checked

| Problem | Level |
| --- | --- |
| The values the game fills in (`%d`, `%s`) are missing, extra or in another order | error |
| Colour, size, position or button marks (`@c(14)…@/c`, `@s(0.95)…@/s`, `@X(-3)`, `@Y(2)`, `@#(2)`) are missing, extra or unpaired. Italics (`@i…@/i`) may be left out | error |
| A character the game's fonts cannot draw, a control character, invalid UTF-8 | error |
| An id the game does not have, one that appears twice, or an original text that was edited | error |
| Another number of lines than the original | warning |
| A line wider than the widest one any official language has in that table | warning |
| A term of the glossary translated in another way | warning |

The game has no known fixed limit of characters. The width warning compares with what is known to fit; whether a text
fits its box has to be seen in the game.

The launcher checks the mod again on its own ([MODS.md](MODS.md#manifest-format-1)).

## The formats

**Text tables** (`fms/*.fms`): a 32-byte header (`FMSB`, sizes, number of records), 8 zero bytes per record, the records
as UTF-8 with one zero byte after each, zeros up to a multiple of 16, and a trailer (`FEOC`). There are no offsets to
correct and a text can have any length. [fmsb.py](../tools/localization/fmsb.py) and
[text_table.cpp](../launcher/mods/text_table.cpp) give the game's own tables back byte for byte. The game finds a text
by its number, so the number of records must not change. Some versions number `sysmsg`, `tips`, the weapons and the
Meta-System differently, so a table belongs to a version of the game.

A line break is a real one (`\n` in JSON). Tables that every official western translation left in Japanese are listed
and not extracted.

**Fonts.** Texts are drawn from three textures (`other/font.ftx`, `fontbt.ftx`, `fontdigi.ftx`). For each character the
executable has a record: the cell of the texture, its width and its offsets to the right and down. The records of U+0000 to U+00FF are what a
mod's `glyphs` change. For a letter the fonts lack, [glyphs.py](../tools/localization/glyphs.py) draws it into a free
cell of the player's own font, from the font's letter and the accent of another of its letters, and makes its record.
Every other letter keeps its picture and record.

Of the 26 letters Brazilian Portuguese needs, `font` and `fontbt` lack six: `ã õ Ã Ê Ô Õ`. `fontdigi` has them all.
Dashes, curved quotes and the ellipsis are in the fonts.

The Japanese and Asian versions have `font` and `fontbt` only: there is no `fontdigi`. In the Asian version Traditional
and Simplified Chinese each have a texture and records of their own. The tools draw the missing letters into the font of
the language the texts came from, so such a mod is for that version and language only.

**Pictures with text** are in textures, such as the title menu, the battle interface and the built-in manual. `localize.py`
counts them but does not edit them; those of the built-in Brazilian Portuguese are made with `ptbr.py visual`
([LOCALIZATION-PTBR.md](LOCALIZATION-PTBR.md#pictures-and-videos)). `scripts/prompts/ftex.py` shows them as PNG.

## Which version to start from

The numbers below come from `report` on the real files, with English texts. Words are counted without marks.

| | Texts | Different texts | Words | Words, equal texts once |
| --- | ---: | ---: | ---: | ---: |
| USA 1.00 and Europe 1.00 (the same texts) | 29,628 | 24,771 | 189,389 | 178,359 |
| USA 1.02 | 29,725 | 24,809 | 190,870 | 179,543 |
| All versions together | 30,401 | 25,317 | 195,117 | 183,345 |

USA 1.02 is the best start: it has the last revision of the English texts. After it, Europe 1.01 needs 452 more texts
(1,712 words) and the two 1.00 versions 674 more (4,243 words), and everything else is shared. English is the source;
the Japanese texts are for reference where the English leaves a doubt. Do not translate from another fan translation. The built-in Brazilian Portuguese one covers all
of them.

## Before a translation is called ready

This is for translations made as mods.

1. `validate` without errors for every version the mod names, and `build` without `--allow-missing`.
2. The six added letters, long lines, choices and battle subtitles seen in the game.
3. The pictures with text redrawn, or left in English on purpose. `gui/title.ftx` also carries the port's [Exit Game
   row](MODS.md#with-the-ports-own-options).
4. The Xbox icons on every redrawn manual page (`scripts/prompts/transfer_manual.py`).
