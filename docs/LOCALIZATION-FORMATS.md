# Where the game keeps its texts

What the port's tools know of the formats that hold or place text. All numbers come from reading the files of the prepared
1.00 games (USA, Europe, Japan, Asia); those of a version you have are in the reports of `ptbr.py inventory`
([LOCALIZATION-PTBR.md](LOCALIZATION-PTBR.md)). Nothing here is needed to translate with
[localize.py](LOCALIZATION.md).

## Which file holds what

The archives are CRI `CPK`, entries stored as they are or with `CRILAYLA`. A version reads its regional archive, then the
one of the text language, then the update's; the last one that has a path decides.

| Game mode | Tables (`fms/`) |
| --- | --- |
| Remembrance | `scripttext` (24,030 records in the west and Asia, 23,906 in Japan 1.00: dialogue, choices, captions, names in the log), `branch` (story flow and goals), `charaname`, `stagename`, `cloudfixname` (Thought Cloud) |
| Destruction | `scripttext` records 540–623 and 22755–24029 (tutorials, objectives, battle radio; Japan 1.00 has the first in `battlescript/*.fms`), `battlesubtitle`, `battlewaveplanexplain`, `battlebonus*`, `battleranklabel`, `unitinfotext`, `weapon*`, `metaskill*` |
| Analysis | `historylist` (315 events, three texts each), `mysterylist` (Mystery Files) |
| System | `sysmsg`, `tips`, `staffroll`, `dbtrophylist`, `transcloud` |

Every official western translation leaves some tables in Japanese (`buffname`, `skillname`, `cloudthink` and others). The
inventory lists them and does not count them as text for the player.

`gui/*.ftx`, `manual/*.ftx` and `character/cockpit*.ftx` have words drawn into pictures. All their textures are BC7, which `visual --redraw` can write;
only the font `fontdigi` is BC4. The 13 videos (`movie/*.usm`, 1024 × 576) are the moving backgrounds of the character
selection: one H.264 stream each, no sound, no subtitles and no words, and the same bytes in every region. The executable has the letter tables and labels of the system; no dialogue was found in it.

## Text tables: `FMSB`

`fms/*.fms`; the layout is in [LOCALIZATION.md](LOCALIZATION.md#the-formats). UTF-8, one zero byte after each record, no
offsets: a text may grow, and only the table's size changes. A record is found by its number, so the number of records
never changes. `battlestagedata/*.fms` (36) start the same way, end in another trailer and hold no text; they are left alone.

Japan 1.00 has 129 records of battle tutorials and objectives in 40 tables `battlescript/*.fms`, which are empty everywhere
else. The same function shows the same step in both, in the same order; that links them to the texts of `scripttext`.

The game takes every text out of a table by `mov rax|rsi, [table + number * 8 + 0x20]`, right after it compares the number
with the count, at ten places per version. Seven of them pass it on to a text element.

## Scripts: `RSC` and `RSF`

`roundscript`, `dramascript`, `battlescript` and `mobscript`, little-endian. A 16-byte file is an empty script.

| Part | Layout |
| --- | --- |
| Header, 16 bytes | u32 number of functions, u32 hash, zeros |
| Function, 0xB4 bytes | name (0x60 bytes, Shift-JIS), 16 values, at +0xA0 the offset of its code |
| Command | u32 number, u32 (use unknown), u32 size of the arguments, u32 source line |
| Argument | u32 kind: 1 text (Shift-JIS, zero byte, padded to 4), 2 and 3 whole numbers, 4 float, 7 two whole numbers (8 bytes; the lowest and the highest wait, only in updates); then its value |

`dramascript/scriptformat.rsf` names the commands: u32 count, 12 bytes, then 72 bytes each, the name in the first 0x24.
The names hold for story scripts. Battle scripts use another numbering that no file names. Known by
their arguments and the texts they show: 34 and 35 battle radio, 181 and 185 tutorials and objectives (169 and 172 in Japan
1.00, which name a table of their own).

A story command gives the number of a record in `scripttext`: `amsg_id`, `msg_id`, `atext_id`, `text_id` (dialogue),
`select_id` (choice), `aname_id`, `alogname_id`, `atext_logname_id` (names), `aarea_msg_id`, `caption_id`. The second
argument of a dialogue is the actor. That is where a text's scene, order and actor come from. A record no script shows is
`unknown`; it is not guessed from its neighbours.

## Who speaks, and the Japanese text: `other/scripttext.bin`

One row per story record.

| Version | Row |
| --- | --- |
| West, Asia | i32 number of the Japanese record, i32 voice, i32 record of `charaname` shown as the speaker; −1 for none |
| Japan 1.00 | i32 voice, i32 record of `charaname` |
| Europe 1.01, Japan 1.03 and 1.04 | i32 number of the Japanese record, i32 voice, i32 not known, i32 record of `charaname` |

This is the game's own link between the regions. The Asian file is the same as the American one, so its numbers are the
western ones. The updates of Japan number their texts as the west does: a map of 1.00 is wrong for them. 84 western records
have no Japanese one.

Other tables are linked only when both languages have the same number of records, empty at the same places, with the same
filled-in values and marks in every one. Anything else stays unlinked and is counted in `parity.json`.

### Battle radio

Command 34 of a `battlescript` shows a radio message; its second argument is the pilot. The 13 pilots are 0 to 12, and
104 to 116 and 117 to 129 in the same order in other scenes; 100 is Okino, 101 and 103 are Inaba, 102 is Morimura.

A row of `battlesubtitle.bin` holds an i32 number of the text and an i32 voice for each line. The thousands of the voice,
160 to 172, are the 13 pilots. [people.py](../tools/localization/people.py) has the order.

`historylist.bin`, `mysterylist.bin`, `branchparam.bin`, `cloudfixdata.bin`, `tipslist.bin` and
`stagelist.bin` hold numbers for other tables. Their rows are not decoded further and no tool writes them.

## How a text is laid out

From the code of `CUSA19610-1.00`; addresses are of that version.

| What | Rule |
| --- | --- |
| A line break in the text (0x670200) | Always a new line. No limit of lines or of height, nothing is cut and nothing is made smaller |
| Automatic break (0x66fe60) | Only in an element with a width at +0x1c0; at the last space that fits, at most 32 of them. A word is never split |
| Limit of characters | Only in an element with one at +0x1cc |

An element's width is set by the code that makes it, not by a file, so a table does not tell the width of its box.
`quality` therefore compares each translation with the texts the game itself has in the same place, in any official
western language: the widest line and the most lines there. `tests/game_text.h` lays texts out by these rules.

## Fonts

The layout is in [LOCALIZATION.md](LOCALIZATION.md#the-formats). What differs between versions:

| Fonts | Cell height | U+2000 page after the first | Missing for Portuguese (Brazil), with `º ª` |
| --- | --- | --- | --- |
| West `font`, `fontbt` | 56 | 0x2000 | `ã õ Ã Ê Ô Õ` |
| West `fontdigi` | 56 | none | nothing |
| Japan `font` / `fontbt` | 46 / 54 | 0x1000 | all 28 |
| Asia, Simplified `font` / `fontbt` | 46 / 54 | 0x1000 | all 28 |
| Asia, Traditional `font` / `fontbt` | 46 / 46 | 0x1000 | all 28 |

U+2013 is missing in Japan and Asia and U+2014 in Japan; the port draws `-` and U+2015 in their places.

The marks of the western fonts are taken from their own letters; the others get drawn ones. The records are in the
executable, one address per version.

## What is not known

- The size of each box. A text that is larger than every official one in its place is an alert, not a proven fault.
- What the player sees. The port knows which texts are given to a screen element, not whether that element is shown.
- The names of the other battle script commands, the second value of a command, and the 16 values of a function.
- What the marks on many signs, screens and papers of the scenery would say: they cannot be read in the original either.
  [PICTURES.json](../localization/pt-BR/context/PICTURES.json) has what was decided about every picture.
- The conditions in `branchparam.bin`, and `chartlist.bin`: the order of events is known by year and place alone.
