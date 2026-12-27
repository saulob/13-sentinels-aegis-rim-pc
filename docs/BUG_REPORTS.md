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
| log_clipped | whether only the end of the log was kept |
| log_text | the end of the chosen log after the privacy filter, at most 64 KiB, with the `Mods:` lines of its start: which [mods](MODS.md#bug-reports) are in use, by id and version, and why others are not |

With the report of a refused installation the same fields hold: the selected game instead of the installed one, no
renderer, GPU, driver or resolution, the name of the log that also has the block, and the report itself as log_text, from
its start. No log is read for it.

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
[a recognized edition](FIRST_BOOT.md#recognized-but-not-supported-cusa18093-version-0102) shows how such a report is used.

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
tests of the unsupported version reports, on Windows and Linux. `tools\test.ps1 -Group BugReportAdmin` runs those of the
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
