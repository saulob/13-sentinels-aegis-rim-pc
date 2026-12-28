# 13 Sentinels: Aegis Rim PC port: bug report service

A Cloudflare Worker with one SQLite-backed Durable Object. Players' launchers file reports here; only the developer reads
them, in the private dashboard at `/admin`. It is independent of every other project's service: its own Worker, its own
Durable Object and database, its own secret, no player identities.

Nothing deploys it automatically. The steps below are run by hand.

## What it is

| Path | Method | Who | What |
|---|---|---|---|
| `/health` | GET | anyone | name, protocol and build; no counts |
| `/v1/reports` | POST | launcher | file a report; answers `201 {ticket, receipt, submitted_at}` |
| `/v1/reports/status` | POST | launcher | up to 30 `{ticket, receipt}` claims; answers the status of those that match |
| `/v1/reports/read` | POST | launcher | `{ticket, receipt}`; answers the stored report to its owner |
| `/v1/reports/feedback` | POST | launcher | the owner's answer to the open test request (below) |
| `/admin` | GET | you | the dashboard page (static; holds no data) |
| `/admin/api/reports[/<ticket>[/log\|/status]]` | GET, POST, DELETE | you | list, read, download the log, set the status, delete; Bearer token |

Requests are JSON over HTTPS (`Content-Type: application/json`). A request that carries an `Origin` header (a web page)
is refused, there are no CORS headers, bodies are cut while read (4 MiB for a report, 8 KiB for
the lookups, 1 KiB for an answer), and fields are validated before the
Durable Object is touched. Answers: `400 bad_request`, `403 origin_not_allowed`, `404 not_found`, `413 too_large`,
`415 unsupported_media_type`, `429 hourly_limit | daily_limit | limit` (with `Retry-After`), `502 unavailable`.

Limits: 3 reports per hour and 10 per day per connection address (IPv6 by /64), 300 a day in all, in-memory bursts
(`src/limits.js`) and an optional edge limit (`REPORT_LIMITER`, 20 requests a minute per address). The newest 500 reports
are kept 180 days, their statuses 365 days. A report is the fields in `src/reports.js` (`READERS`), nothing else.

A log is stored whole up to 512 KiB of UTF-8 (`REPORT.logBytes`); a longer one is refused with `413 too_large`, never cut.
500 such logs are 250 MiB. One row stays far below the 8 MB a SQLite-backed Durable Object allows, the tables of 0.1.0 hold it
without a migration, and the dashboard's list never reads the logs. A request is decoded while it arrives and its log measured without a second
copy. `test/missing_diagnostics.test.js` prints how long 64 to 512 KiB take on this computer; that says nothing certain
about the 10 ms of CPU a request has on Cloudflare's free plan, which only the deployed Worker can show. Until a Worker of build `2026-12-27-extended-logs` or
later is deployed, reports with more than 64 KiB of log are refused; the launcher then says so and keeps the report. Deploy
the Worker before publishing a launcher that sends them; 0.1.0 keeps working with both.

Statuses: New, Investigating, Awaiting player test, Fixed (with a version), Cannot reproduce, Duplicate, Not a bug, Closed,
and an optional message to the player of up to 500 characters. How to use the dashboard, and the update order, are in
[docs/BUG_REPORT_ADMIN.md](../../docs/BUG_REPORT_ADMIN.md).

### Test requests

`awaiting_player_test` is a test request. Launcher 0.1.0 forgets a report whose status it does not know, so the public
answer keeps `status: "investigating"` and adds `current_status: "awaiting_player_test"` and
`test_feedback: "pending" | "fixed" | "not_fixed"`. The request's revision is its `status_updated_at`, which grows with
every saved change.

`POST /v1/reports/feedback` takes exactly `{ticket, receipt, revision, result, launcher_version, game_build}`, with
`result` `fixed` or `not_fixed`, in at most 1 KiB:

| Answer | When |
|---|---|
| `200 {ticket, revision, test_feedback, test_feedback_at}` | stored now, or the same answer was already stored: sending it again is safe |
| `409 already_answered`, with the stored answer | another answer was stored first; it stays |
| `409 stale_request` | the report is not awaiting a test, or that request was changed |
| `404 not_found`, `detail: "report"` | no such report, or not its receipt |

An answer never changes the status. Answers have limits of their own: 10 at once and then one every 30 seconds per address.

### Tables

`reports`, `report_tracking` (ticket, a salted hash of the receipt, the status), `report_quota` (a salted hash of the
address and a time, deleted after a day) and `meta` (the salt) are those of 0.1.0. `report_tracking` also has five columns
for the player's last answer (`feedback...`), added in one transaction at the first request with defaults, so the 0.1.0
Worker still runs on the same database. No raw address, no receipt, no token and no identity is stored or logged.

## Tests (headless, no network, nothing deployed)

```powershell
cd server\13-sentinels-bug-reports
node --test "test/*.test.js"          # Node 22 or newer; an in-memory database
```

`tools\test.ps1 -Group BugReportAdmin` runs them with the launcher's half. `test/fixtures/player_answers.json` holds the
service's own answers for the launcher's tests; after a deliberate change of the protocol write it again with
`TSR_WRITE_ANSWERS=1` and run both halves.

## Deploy (manual)

Production address: `https://13-sentinels-bug-reports.saulobenigno.workers.dev`. The launcher already points at it (`kBugReportServiceUrl` in
`launcher/game_profile.h`). SQLite-backed Durable Objects are offered on Cloudflare's free and paid Workers plans; check
Cloudflare's current limits for yours.

```powershell
cd server\13-sentinels-bug-reports
npx wrangler whoami                       # must be the account that owns saulobenigno.workers.dev

# a random 64-character token; copy it into your password manager
$bytes = New-Object byte[] 32; [System.Security.Cryptography.RandomNumberGenerator]::Create().GetBytes($bytes)
($bytes | ForEach-Object { $_.ToString('x2') }) -join ''

npx wrangler secret put TSR_BUG_REPORT_ADMIN_TOKEN    # paste the token when asked
..\..\tools\worker.ps1
curl.exe https://13-sentinels-bug-reports.saulobenigno.workers.dev/health
start https://13-sentinels-bug-reports.saulobenigno.workers.dev/admin
```

From the repository root, `.\tools\worker.ps1` deploys the Worker and `.\tools\worker.ps1 -DryRun` runs
`wrangler deploy --dry-run`, which uploads nothing. The script uses the installed Wrangler or `npx --no-install wrangler`;
it installs nothing, does not log in and sets no secret.

If `secret put` says the Worker does not exist yet, run `.\tools\worker.ps1` first and then `secret put`; until the secret
exists `/admin` answers `503 not_configured`. The token needs 24 or more characters.

`wrangler.toml` creates the Durable Object class `BugReportDesk` (migration `v1`, SQLite) and the rate-limit binding
`REPORT_LIMITER`. Its `namespace_id` (`1301`) must be unique in the Cloudflare account. If the
deploy fails with a namespace conflict, change `1301` to another unused number (for example `1302`) and deploy again; keep
the block, it is the edge abuse limit. Do not edit an applied migration.

Validate with a real submission: see the last section of `docs/BUG_REPORTS.md`.

## Operate

- `npx wrangler tail 13-sentinels-bug-reports` shows the Worker's log. It records refusals and errors, never report text,
  receipts, tokens or addresses.
- To rotate the admin token, run `npx wrangler secret put TSR_BUG_REPORT_ADMIN_TOKEN` again and deploy nothing else.
- Wrong tokens are limited per address (10, then one every 30 seconds, per isolate).
- To delete every report, deploy a migration that lists `BugReportDesk` under `deleted_classes` (and a new class name
  under `new_sqlite_classes`). This is irreversible.
- To remove the service, `npx wrangler delete`. Launchers then show "Cannot reach the report service" and keep working.

## Layout

| File | What |
|---|---|
| `src/worker.js` | the Worker, and the Durable Object class that holds the service |
| `src/api.js` | the public HTTP routes: origin, media type, size, edge limit, JSON, validation |
| `src/service.js` | the service: random values, limits, the transaction that files a report |
| `src/reports.js` | the request fields, tickets, receipts, statuses, the SQL tables, retention |
| `src/limits.js` | the in-memory rate limiter and address grouping |
| `src/admin.js` | the dashboard's API |
| `src/admin_page.js` | its static page |
| `src/sha256.js` | a synchronous SHA-256 |
| `local/host.js` | the Node host (node:sqlite) the tests use |
| `test/` | the tests; `test/fixtures/request.json` is the canonical request |
| `test/legacy-0.1.0/` | the service as released with launcher 0.1.0, for the compatibility tests; never edited |
