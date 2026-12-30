# Bug reports

The launcher's **Bug Report** page sends one privacy-filtered game log, or the technical report of an installation that was
refused, with a description, to a small report service that only the developer reads. Nothing is sent until the player
presses **Send report** and confirms. The service is a Cloudflare Worker of its own, in
[server/13-sentinels-bug-reports](../server/13-sentinels-bug-reports/README.md); it shares nothing with any other
project's service.

## What happens

1. The player describes the problem (10 to 500 characters) and picks one of the five newest game logs. The most recent
   gameplay session that has ended is chosen by default. After a refused installation its technical report can be picked
   instead (below), and is chosen already.
2. **Preview** shows exactly what would be sent. **Send report** builds the same report, shows it in the preview and asks
   to confirm. Only the confirmation opens a connection.
3. The launcher makes one outgoing HTTPS request, off the UI thread, with a short timeout. The service answers with a
   ticket (`13S-XXXXXX`) and a private receipt. The page shows the ticket; the receipt is kept in
   `user\bug_reports.json` and is sent only to ask about that one report.
4. **My Reports** lists the reports sent from this PC. Their status, the fixed version and the developer's reply are
   fetched only when the player presses **Refresh**; **What was sent** reads the stored report back the same way.
5. The developer can ask the player to test something. The report then asks "Did this fix the issue?", and one answer is
   sent back (below).

If the service cannot be reached, for example offline or blocked by a firewall, the page says so and keeps the text. **Save report** writes the same filtered report to `logs\reports\` for attaching to a GitHub issue. The game is
fully playable without any of this.

## Replies and test requests

After a Refresh, a report with a new message from the developer shows **New reply**, and one whose status alone changed
shows **Updated**. A dot beside Bug Report in the sidebar marks both, and a notice at the top of the page leads to them,
unread replies first. Opening a report marks that report as read, and no other.

| Status | Means |
|---|---|
| New | received |
| Investigating | the developer is looking into it |
| Awaiting player test | the developer asks you to try something and answer |
| Fixed | fixed, usually with the version |
| Cannot reproduce, Duplicate, Not a bug, Closed | nothing more is expected from you |

A report that is Awaiting player test offers **Yes, fixed** and **No, still happening**. Pressing one sends it, and each
request takes one answer, which cannot be changed. If the developer changes the request, it can be answered again. After No, **Send a new report** goes to the form with the newest logs; it keeps text already typed
and sends nothing by itself.

If the connection drops while an answer is sent, the page says that it was not confirmed. Answering again is safe: the
service keeps the first answer, and the page then shows that one. **No longer available** marks a report the developer has
deleted; its last known status stays on this PC until it is removed from the list.

## What is sent

Exactly the fields of the preview, and nothing else:

| Field | Source |
|---|---|
| description | typed by the player, filtered, at most 500 characters |
| launcher_version | the port version, e.g. `0.1.0` |
| game_build, game_version, cusa, eboot_sha256 | the installed game (label, version, title id, hash of its executable) |
| operating_system | e.g. `Windows 11 (build 26200)` |
| renderer, gpu, driver, render_resolution | read from the start of the selected log, filtered |
| log_file | the name of the chosen log, `13_sentinels_aegis_rim_NNN.log` |
| log_clipped | whether something of the log was left out |
| log_text | the chosen log after the privacy filter, at most 512 KiB; what stays of a [longer one](#long-logs). Its `Mods:` lines say which [mods](MODS.md#bug-reports) are in use, by id and version, and why others are not |

With the report of a refused installation the same fields hold: the selected game instead of the installed one, no
renderer, GPU, driver or resolution, the name of the log that also has the block, and the report itself as log_text. No log
is read for it.

### Long logs

| Limit | Value |
|---|---|
| log_text, in UTF-8 after the privacy filter | 512 KiB |
| the end of a longer log that is looked at to fill the report | 4 MiB |
| a request that files a report, and the answer that brings one back | 4 MiB each |
| every other request, and its answer | unchanged: 8 KiB, 1 KiB for an answer to a test request; 256 KiB |

A log that fits is sent as it is. A longer one is read once from its first to its last byte in blocks of 64 KiB, whatever
its size, to find where things are; then the report takes, in this order and each in whole lines:

1. the last whole diagnosis of a refused installation, with its attempt's line and the reason, beside the line that starts a
   game played after it, a crash line and the last line of the log;
2. the first `FATAL` line and what follows it, up to 32 KiB;
3. the start of the game, up to 48 KiB, and of the session, up to 16 KiB; `Mods:` and `PTBR_` lines, up to 4 KiB,
   without the list of files read (`PTBR_RESOURCE_READ`);
4. the end of the log, backwards for as long as there is room. A line that repeats is written once, with how often it follows.

The room of each step is 512 KiB less what the report, with its notices, measures at that point. A diagnosis that fits beside
the lines of step 1 is whole, however little of the rest does; steps 2 and 3 leave the end of the log up to 64 KiB.

`Shortened for this report: N bytes of M left out` comes first, and `... N bytes of the log left out here` stands at every
gap. An earlier attempt's diagnosis is there whole or not at all. A diagnosis that does not
fit is sent with its beginning and its end, marked INCOMPLETE, with `evidence: incomplete` and with how much is missing;
**Save report** writes it whole.

Characters are never cut in two. JSON escaping at most doubles a filtered log, so 512 KiB always fit a request; the client
measures the finished request and sends nothing above its limit. A log above 256 KiB is read and filtered on a thread of its
own. A service that refuses the size gives a message of its own: nothing is shortened or sent again, and the report stays on
the page to be saved. What the preview shows is what is sent.

An answer to a test request holds the report's ticket and receipt, which request it answers, fixed or not fixed, the
launcher version and the game build. Nothing else.

Not sent: saves, game files, screenshots, settings files, crash dumps, other logs. No report is sent for a crash by
itself, and no log is sent without the player's confirmation.

## Versions of the game the port does not support

When an installation is refused because the game is another version, or because of its executable files, the launcher
describes what was selected in a block between `Unsupported 13 Sentinels: Aegis Rim build diagnostics begin` and `...
end`. The block is written to the launcher's log, and the Play page offers it as a report:

| Button | Does |
|---|---|
| View diagnostics | shows the filtered report, the text the other two use |
| Save report | writes it to `logs\reports\tsr_report_<date>_<time>.txt`; works offline |
| Open Bug Report | opens the Bug Report page with this report chosen and a description filled in; nothing is sent by it |

A file the system refuses to open or read gives a short report of its own: the operation, the system's error code and text
and its category (not found, access denied, in use, path too long, other), without the path. An `eboot.bin` that players
reported before gets a `Known variant` line and a comparison of its modules; it is not accepted for that.

The report is always the one of the installation that was just refused: selecting another game removes it, and an earlier
attempt or an old log never takes its place by itself. It holds:

- `param.sfo`: TITLE, TITLE_ID, CONTENT_ID, APP_VER, VERSION, CATEGORY and region, and whether a package or a folder was
  selected
- `eboot.bin` and the three modules: size, SHA-256, canonical identity, what they were recognized as and why, and the
  address, size and SHA-256 of each segment of an unrecognized one
- the required files that are missing, and whether the update or its base game should have brought them; the names and sizes
  of the game's files, and the `CPK` archives with their number of files
- the feature diagnosis, one line per feature with a state (below), and a compatibility summary with the supported build
  whose code is the most similar
- the [build map](#the-build-map): every place of the code each feature needs, beside where the supported builds have it

A log has one such block for each refused installation, after a line `Installation attempt N of this session was refused`.
Of a [log that is too long](#long-logs) for a report, the last whole block is kept with that line and the reason.

| State | Meaning |
|---|---|
| VERIFIED | the registered code or files of a supported build, accepted by the feature's own check |
| MATCHED | everything the feature looks for was found exactly once in unknown code or files |
| AMBIGUOUS | found more than once, or it cannot be told which one counts |
| MISSING | something the feature looks for is not there |
| UNSUPPORTED | found, but the feature's own check refuses it |
| NOT CHECKED | there was nothing to check it in, or it belongs to the base game and only an update was selected |

The diagnosis only reads: no patch is applied and no game code runs. MATCHED is a lead for the developer, never support:
a version is supported only once it is in `launcher/game_profile.cpp`, after its files were examined and the game was
played.

The report holds no contents of the game's files and no folder of the player's. The raw log also names the folder that was
selected, so the report is what a player should attach. It is all that is needed: never ask a player for `eboot.bin`, a
module, an archive or a package. [FIRST_BOOT.md](FIRST_BOOT.md#executable-identity) explains the identities, and
[a recognized edition](FIRST_BOOT.md#recognized-but-not-supported-cusa18093-version-0102-and-0100) shows how such a report is used.

### The build map

It starts with `Build map, schema 2, port X:` and ends with its `result:` line; every line in between is indented by two
spaces and reads `name: value`. A change of its form gets a new schema number. Reports of 0.1.0 have no map.

| Line | Says |
|---|---|
| `references:` | the letter of each supported build, and which of them run another one's code. Europe runs the American code, so agreement between the two proves nothing |
| `file <name>:` | IDENTICAL; REPACKAGED (the canonical identity is a supported file's, so everything loaded is); CONTENTS_DIFFER (same layout, other loaded contents); LAYOUT_DIFFERS; HEADER_DIFFERS (same loaded segments; the type, entry or alignment differs); INCONCLUSIVE; INVALID; UNAVAILABLE |
| `segment <file> <i>:` | which builds have a segment at the same place in the same size, and which have the same contents |
| `reference <letter>:` | how many places have the same offset or moved, by how many distances, which features' registered places fit, and how many segments, modules and pages of letters agree |
| `closest by part:` | which build leads in each part on its own: identity, segments, layout, modules, letters, registered features, spacing, offsets. They can point to different builds |
| `closest reference:` | the build that keeps most of the spacing between a feature's places, or whose identity it is; a tie names each with its reasons, and fewer than three kept spacings are `inconclusive`. Single equal offsets decide nothing. Evidence only |
| `point <feature> / <place>:` | state, how often it was expected and found, offset, length, distance from every reference; what is wrong with it; what it hangs on; for a missing one, where most of its code is. `found by` tells a place its bytes did not lead to, with how well the structure agrees, at most and at the next best place |
| `value`, `undecided` | what a feature reads out of the code, and what it needs that the code does not tell |
| `lzcnt:` | the LZCNT instructions, each as offset, length and the known shape around it; `lzcnt cut` when another known cut fits the same instruction or a jump leads into it |
| `letters at` | every table of letters, whoever's they are: its first page's SHA-256, how many letters, the pages up to the next table. No picture of a letter |
| `title file` | size and CRC32 of the title menu's files, which Exit Game's label art is made for; behind ` / ` their textures' sizes and formats, the layout's sections and which language's art and edits fit |
| `feature 1` to `feature 41` | the state of each feature and each cheat by the places it needs, with the open ones |
| `unavailable:`, `evidence:` | what could not be read and why; `incomplete` when there is any such line |
| `result:` | always `not supported`; whether a canonical match is proven and whether the image was looked into whole |

| State in the map | Meaning |
|---|---|
| VERIFIED | there once, and the feature's own check accepts the whole set it belongs to |
| UNIQUE | there once, but not proven right: it can be another function's. A place found by structure is never more than this |
| AMBIGUOUS, INVALID, MISSING | too often; there with other code or a broken relation; not there |
| UNRESOLVED | it cannot be looked for, because what it hangs on is missing |
| NOT_APPLICABLE | this form of the code has no such place, or the feature needs none |

`evidence: complete` means that everything could be read, not that everything was found. The log on
the player's computer always has every place; only a [report](#long-logs) can hold less.

### Preparing support from a report

A report is a player's text. It can be old, cut or altered, and nothing in the port reads one back. Use it to write tables,
never to accept a file: identities and places enter the source only through review, and the launcher checks the player's
real files against them before it installs or patches anything.

1. Read `file eboot.bin`. REPACKAGED needs no new code: the canonical identity already accepts it, so look for another
   reason of the refusal, such as a module or a missing file. Everything else is other code.
2. Compare the segments. Different contents only in data or link information, with every place at one reference's offset,
   points to that build's code; different code needs places of its own. `closest by part:` tells which part points where.
3. Read `evidence:` and `unavailable:`. Ask for a new report with the base game or the missing module when they matter.
4. For each feature that is VERIFIED, take the offsets of its places into its table (`src/skip_intro.c`, `src/exit_game.c`,
   `src/capture_readback.c`, `src/menu_buttons.c`, `src/wide_view.c`, `src/cheat_sites.c`, `src/lzcnt_compat.c`; the render
   size sites in `launcher/game_profile.cpp`). UNIQUE, "closest" and "the form of" places are leads to examine, not data.
5. Add the `GameBuild` with the reported sizes and identities. The feature checks run again on the player's own image; a
   wrong offset leaves its feature off there.
6. Run `scripts/segment_references.py` when files of the new build are available, so that the next variant is compared with
   it too.
7. Leave the version unsupported until a player with that game has confirmed that it runs.

### How much a report is worth

Measured on the seven different executables of the supported builds, each looked into with its own tables left out. This
was a static re-implementation in Python; scenarios 211 to 226 and 276 to 311 of `-Group BugReports04` check the port's own code.

| Feature | Places found again |
|---|---|
| Skip Intro, Exit Game, thumbnails, Japanese Menu Buttons, resolutions, ultrawide, conversions | all, in all seven |
| Cheats | 16 of 16 in all seven; those of Japan 1.00, Japan 1.03 and Asia that have other bytes by structure, so as UNIQUE |
| LZCNT | all of the 73 to 77 instructions, one of them inside another known and equally valid cut |
| Letters | all; the Asian edition's as letters of no known build, with two tables no supported language uses |

No offset was wrong. With every build of the same family of code left out (USA 1.02 and Japan 1.04 are one, the others the
second), other places have to tell: which function a call reaches, which of its calls it is, the only constant an instruction
can read. Such a place is `found by relation to` another one and never more than UNIQUE.

| Family left out | Found | Still open, and what is missing |
|---|---|---|
| Cheats | 14 of 16 in all seven | damage: written anew, no common structure; weapon wait: a third of its code is left, too little to tell it |
| Ultrawide, USA 1.00 and 1.01, Japan 1.03 | 23 of 30 | projection and gradients: written anew; illustrations: another number of calls; marker: two calls agree equally; one call that no later one confirms |
| Ultrawide, USA 1.02, Japan 1.04 | 24 of 29 | the same |
| Ultrawide, Japan 1.00, Asia | 21 of 30 | the same, and the camera's limits, whose few bytes fit elsewhere too |
| Skip Intro, Japan 1.00, Asia | 2 of 3 | the wait's code: no other family writes it that way |

A report cannot give:

- code of a form no supported build has: only the closest place is told, and that can be wrong
- the offsets inside the game's units and pilots that the cheats use: they come with the form and are marked `undecided`
- proof of the first render pass of the world: the form tells it only when it fits whole and no other one with the same
  code says otherwise (Japan 1.00 and Asia differ), and the engine's conversions tell it where they can be read; when they
  disagree, or neither decides, the report says AMBIGUOUS or UNRESOLVED
- whether another part of the code jumps into the middle of an LZCNT that is rewritten
- new letter tables and Exit Game's label art, which need the files themselves
- proof that the game runs, looks or sounds right

## Privacy

`launcher/log_scrubber.cpp` filters the description and the log before they are shown or sent. It removes or masks
Windows and POSIX user names, computer names, profile and home folders, other local folders outside Windows' own, network
share paths, IPv4 and IPv6 addresses, email addresses, account numbers, tokens, passwords and other labelled secrets, and control
characters. It keeps what a report is for: versions, the operating system, the renderer, the graphics card, driver and
audio diagnostics, error messages, and the names (not the folders) of files. **Automatic filtering cannot promise to catch
every private value**, which is why the page shows the preview and says so.

- No telemetry, no usage statistics, no player counters, no heartbeat, no background traffic and no sessions are sent.
- There is no installation, player or account identity. Each report gets a random ticket and a random receipt; the
  service keeps only a salted hash of the receipt. Ownership is shown by presenting the receipt, nothing else.
- The service sees the connection's address while it answers, to limit abuse. It does not store it with the report: the
  per-address quota keeps a salted hash for one day, and the in-memory limits hold nothing after the object is evicted.
  The network is not anonymous: the address is visible to the connection's path and to Cloudflare.
- The newest 500 reports are kept for 180 days; their statuses for 365 days.

## Network behaviour

- Outgoing HTTPS only (port 443), TLS 1.2 or newer, no redirects: by WinHTTP with the system's certificate validation on
  Windows; on Linux by OpenSSL (bundled in the AppImage), which checks the certificate against the distribution's CA bundle
  and the host name. Both use the same time and size limits. Plain `http://` is refused.
- The launcher never listens, binds or opens a port, does not touch Windows Firewall, does not ask for administrator
  rights, and does not use UPnP, STUN or hole punching. An ordinary firewall allows outgoing HTTPS already; if a security
  program blocks it, the page says so and names port 443.
- Connections happen only from these buttons: Send report (after confirming), Yes, fixed or No, still happening, Refresh,
  and What was sent. Nothing happens at startup, when the page opens, or in the background.
- Timeouts: 8 s to connect, 15 s to send, 20 s to receive, 30 s in all.
- The game process has no network code: its PS4 network and HTTP calls answer "not connected".

## Service address

`kBugReportServiceUrl` in `launcher/game_profile.h` is `https://13-sentinels-bug-reports.saulobenigno.workers.dev`, so
ordinary users need no setting. `TSR_BUG_REPORT_URL` can override it for one run (https only). Deployment is in the
[service README](../server/13-sentinels-bug-reports/README.md). If the Worker is unreachable the page shows the failure,
keeps the text and offers **Save report**; Play and the game are unaffected.

## Tests

`tools\test.ps1 -Group Launcher` builds and runs `tsr-bug-report-tests` (no window, no network: a stand-in transport and
synthetic logs) and then the Worker's tests with Node's own runner on an in-memory database. The launcher test leaves the
request its client builds, and the Worker test checks that the service accepts it. `tools\test.ps1 -Issue 3,5` runs the
tests of the unsupported version reports, on Windows and Linux; `tools\test.ps1 -Group BugReports04` those of the build map,
with four Windows programs at a time beside UbuntuBuild's run, which reads the same local game folders and never writes them. `tools\test.ps1 -Group BugReportAdmin` runs those of the
service, the dashboard, replies and test requests ([BUG_REPORT_ADMIN.md](BUG_REPORT_ADMIN.md#tests)).

## Minimal production test

1. Launcher, Bug Report page: write a description, open the preview, press **Send report**, confirm.
2. The page shows "Report sent successfully" and a Report ID `13S-XXXXXX`.
3. Open `https://13-sentinels-bug-reports.saulobenigno.workers.dev/admin`, enter the token, open that ID: description,
   versions, OS, renderer, GPU and the sanitized log are there.
4. Set the status to **Investigating**, write a message to the player, press Save status.
5. In the launcher, My Reports, press **Refresh**: the status reads Investigating and "Message from developer" shows the text.
6. Set **Awaiting player test** with a message; in the launcher, Refresh and answer. After Refresh in the dashboard the
   report shows the answer, and its status is unchanged.

Everything else about the dashboard is in [BUG_REPORT_ADMIN.md](BUG_REPORT_ADMIN.md).
