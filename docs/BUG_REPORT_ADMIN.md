# Bug report dashboard

For the maintainer: how to read and answer the reports players send from the launcher, and how to update the service. What
players see is in [BUG_REPORTS.md](BUG_REPORTS.md); the service itself is in its
[README](../server/13-sentinels-bug-reports/README.md).

Open `https://13-sentinels-bug-reports.saulobenigno.workers.dev/admin` and enter the admin token. It stays in memory, or in
this tab only with **Keep for this tab**. The menu at the top right signs out.

## The list

The **Bugs** tab counts the reports whose status is New; Awaiting player test and answers are not New. Reports are newest
first: Report ID, Status, Player feedback, Submitted, Launcher, Game build, Operating system, Description.

Filters combine: Launcher version, Game build, Date, Status and Player feedback. A report opens below the list, with the
description, the technical facts and the sanitized log, which **Download log** and **Copy log** give exactly as stored.
**Back to report list** and **Close report** return to the list.

The privacy filter cannot catch every private value: read a log before you publish it anywhere.

## Replying

1. Open the report. Under **Report status** choose the status and write the **Message to player**, up to 500 characters.
   With Fixed, fill **Fixed in version**.
2. Press **Save status**.

The player sees it the next time they press **Refresh** in My Reports; nothing is pushed to the launcher. A changed message
is shown there as **New reply**, a changed status with the same message as **Updated**. An empty message removes the
current one.

## Asking a player to test

Set the status to **Awaiting player test** and write what to install and what to try as the message. In the launcher the
player sees the message, "Did this fix the issue?", **Yes, fixed** and **No, still happening**.

While the request is open, the **Player feedback** column and section say:

| Shows | Means |
|---|---|
| Awaiting response | the player has not answered this request |
| Player confirmed fixed | answered Yes, with the date, launcher version and game build |
| Still happening | answered No; the launcher offers the player to send a new report |

- **An answer never changes the status.** After a confirmation, set **Fixed** and the version yourself.
- An answer cannot be changed. Saving a changed status, version or message is a new request with its own answer; the
  report still shows the last answer to an earlier one. Saving without a change does not make a new request.
- An answer to a request you have changed meanwhile is refused, and the launcher tells the player to press Refresh.

## Deleting

**Delete report**, at the end of a report, removes the report, its log, status, message, receipt hash and answer after a
confirmation. It cannot be undone. The player keeps their local entry, marked **No longer available** after the next
Refresh.

Reports also expire: the newest 500 are kept for 180 days, their statuses for 365.

## Players with launcher 0.1.0

They keep sending reports, reading statuses and reading messages. Two things are different for them:

- Awaiting player test appears as **Investigating**, with your message. They have no buttons to answer, so the report stays
  on Awaiting response. Write the message so that it makes sense by itself, and ask for a new report if you need an answer.
- A deleted report simply stops updating.

A `user\bug_reports.json` written by a newer launcher opens in 0.1.0 with every report and receipt. If 0.1.0 then saves it,
answers and "No longer available" are forgotten locally; the newer launcher gets both back at the next Refresh.

## Updating

**Worker first, launcher afterwards.** The new Worker serves both launchers. A new launcher on the old Worker works as
before, but nobody can answer a test request.

1. Run `.\tools\test.ps1 -Group BugReportAdmin`.
2. Note the current version: `npx wrangler deployments list` in `server\13-sentinels-bug-reports`.
3. Run `.\tools\worker.ps1 -DryRun`, then `.\tools\worker.ps1`. Do not change `wrangler.toml`, the class name, the
   migration tag or the secret.
4. Check that `/health` shows the new `worker_build`, then open the dashboard: the old reports, their IDs, dates, statuses
   and messages must all be there.
5. Try one report of your own from launcher 0.1.0, and one from the new launcher.
6. Only then publish the launcher.

`tools\worker.ps1` runs `wrangler deploy` (`-DryRun`: `deploy --dry-run`, nothing uploaded) in the Worker's folder, with
the installed Wrangler or `npx --no-install wrangler`. It installs nothing, does not log in and sets no secret.

### What happens to the database

At its first request the new Worker adds five columns for a player's answer to `report_tracking`, each with a default, in
one transaction; doing it again changes nothing. No existing table, column or row is changed, so tickets, receipts, dates
and logs stay as they were. There is no Cloudflare migration to run.

### Going back

`npx wrangler rollback` returns to the earlier Worker on the same database, which leaves the new columns alone. While it
runs:

- reports that are Awaiting player test are shown to every launcher with a status it may not know, so launcher 0.1.0 keeps
  its last known status for them; set them to Investigating before going back
- answers are not visible, and come back when the new Worker is deployed again
- new answers are refused, and the launcher says that the service cannot take them yet

## Tests

`.\tools\test.ps1 -Group BugReportAdmin` runs on Windows and in UbuntuBuild; `-Platform Windows` or `-Platform Linux` runs
one half. The tests of the service, the dashboard (Node.js 22 or newer) and `tools\worker.ps1` are the same for both and run
once, on Windows, listed as Shared. No test opens a window, runs Wrangler or reaches the production service.

| Tests | Cover |
|---|---|
| `tests/worker_script_tests.ps1` | `tools\worker.ps1` against stand-in `wrangler` and `npx` |
| `server/13-sentinels-bug-reports/test/migration.test.js` | a database made by the 0.1.0 service, before, after and back |
| `admin`, `api`, `reports` | submission, privacy, limits, retention, the admin API, deleting |
| `feedback`, `player_answers` | test requests, answers, revisions, limits |
| `dashboard`, `admin_nav` | the page in a simulated browser: filters, status, feedback, deleting, navigation |
| `tests/bug_report_tests.cpp` | the report, its privacy filter and the client |
| `tests/bug_report_feedback_tests.cpp` | the launcher's side without a window, together with the code of launcher 0.1.0 |
| `tests/bug_report_ui_tests.cpp` | My Reports by mouse, keyboard and controller at 100, 150 and 225% |

`test/legacy-0.1.0` and `tests/legacy_report_history` are copies of the released 0.1.0 code. Never edit them.
