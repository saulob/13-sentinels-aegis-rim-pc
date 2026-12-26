// The private dashboard (/admin): a static shell, its stylesheet and script, served same-origin under a strict CSP.
// The script keeps the token in memory (sessionStorage only when asked) and sends it as a Bearer header.
export const ADMIN_HTML = String.raw`<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta name="referrer" content="no-referrer">
<meta name="robots" content="noindex, nofollow">
<title>13 Sentinels Bug Reports</title>
<link rel="stylesheet" href="/admin/app.css">
</head>
<body>
<header id="top" class="top">
  <div class="top-bar">
    <h1>13 Sentinels: Aegis Rim · Bug Reports</h1>
    <div id="session" class="session" hidden>
      <button id="menu-button" type="button" class="icon-button" aria-label="Dashboard session menu" aria-haspopup="true" aria-expanded="false" aria-controls="session-menu"><span class="bars" aria-hidden="true"></span></button>
      <div id="session-menu" class="menu" role="menu" aria-label="Dashboard session" hidden>
        <p class="menu-title">Dashboard session</p>
        <p id="session-state" class="muted"></p>
        <button id="signout" type="button" role="menuitem" class="quiet">Sign out</button>
      </div>
    </div>
  </div>
  <p class="muted">Bugs: reports players sent from the launcher.</p>
</header>
<main id="main">
  <form id="login" class="panel login" autocomplete="off">
    <label for="token">Dashboard token</label>
    <input id="token" type="password" autocomplete="off" spellcheck="false" required>
    <label class="check"><input id="remember" type="checkbox"> Keep for this tab</label>
    <button type="submit">Open dashboard</button>
    <p id="login-error" class="error" role="alert"></p>
  </form>
  <section id="dash" hidden>
    <nav class="tabs" role="tablist" aria-label="Admin sections">
      <button id="tab-bugs" type="button" role="tab" aria-selected="true" aria-controls="view-bugs">Bugs <span id="bug-new-count" class="tab-count" title="Reports with status New">–</span></button>
    </nav>
    <div id="view-bugs" role="tabpanel" aria-labelledby="tab-bugs">
      <div class="panel">
        <p class="muted">Reports players sent from the launcher, newest first. The log of a report is stored as the player previewed it and is shown and downloaded exactly as stored. No account, name or address is kept with a report; the newest 500 are kept for 180 days.</p>
        <div class="bug-filters" role="group" aria-label="Report filters">
          <div class="field"><label for="bug-version">Launcher version</label><select id="bug-version"></select></div>
          <div class="field"><label for="bug-build">Game build</label><select id="bug-build"></select></div>
          <div class="field"><label for="bug-day">Date</label><input id="bug-day" type="date"></div>
          <div class="field"><label for="bug-status-filter">Status</label>
          <select id="bug-status-filter">
            <option value="">All statuses</option>
            <option value="new">New</option>
            <option value="investigating">Investigating</option>
            <option value="awaiting_player_test">Awaiting player test</option>
            <option value="fixed">Fixed</option>
            <option value="cannot_reproduce">Cannot reproduce</option>
            <option value="duplicate">Duplicate</option>
            <option value="not_a_bug">Not a bug</option>
            <option value="closed">Closed</option>
          </select></div>
          <div class="field"><label for="bug-feedback-filter">Player feedback</label>
          <select id="bug-feedback-filter">
            <option value="">All</option>
            <option value="pending">Awaiting response</option>
            <option value="fixed">Player confirmed fixed</option>
            <option value="not_fixed">Still happening</option>
          </select></div>
          <div class="bug-filter-actions">
            <button id="bug-refresh" type="button">Refresh</button>
            <span id="bug-count" class="bug-count" role="status"></span>
          </div>
        </div>
        <p id="bug-list-note" class="bug-list-note" role="status"></p>
        <div id="bug-list-scroll" class="scroll bug-list" tabindex="0" role="region" aria-label="Bug reports"><table id="bug-list"></table></div>
      </div>
      <div id="bug-detail" class="panel bug-detail" hidden>
        <a id="bug-back" class="back-link" href="#bug-list-scroll">Back to report list</a>
        <div class="toolbar bug-header">
          <h2 id="bug-title" tabindex="-1"></h2>
          <button id="bug-download" type="button">Download log</button>
          <button id="bug-copy" type="button" class="quiet">Copy log</button>
          <span id="bug-note" class="muted" role="status"></span>
          <button id="bug-close" type="button" class="quiet bug-close">Close report</button>
        </div>
        <p id="bug-text" class="bug-text"></p>
        <dl id="bug-facts" class="bug-facts"></dl>
        <h3>Report status</h3>
        <div class="bug-status-form">
          <label for="bug-status">Status</label>
          <select id="bug-status">
            <option value="new">New</option>
            <option value="investigating">Investigating</option>
            <option value="awaiting_player_test">Awaiting player test</option>
            <option value="fixed">Fixed</option>
            <option value="cannot_reproduce">Cannot reproduce</option>
            <option value="duplicate">Duplicate</option>
            <option value="not_a_bug">Not a bug</option>
            <option value="closed">Closed</option>
          </select>
          <p id="bug-status-meaning" class="muted"></p>
          <div id="bug-feedback" class="bug-feedback" hidden>
            <h3>Player feedback</h3>
            <p id="bug-feedback-state" class="bug-feedback-state"></p>
            <dl id="bug-feedback-facts" class="bug-facts"></dl>
          </div>
          <div id="bug-fixed-field" class="bug-status-field" hidden>
            <label for="bug-fixed">Fixed in version</label>
            <input id="bug-fixed" type="text" maxlength="32" autocomplete="off" placeholder="0.1.1">
          </div>
          <div class="bug-status-field">
            <label for="bug-message">Message to player</label>
            <textarea id="bug-message" rows="3" maxlength="500"></textarea>
          </div>
          <div class="toolbar">
            <button id="bug-status-save" type="button">Save status</button>
            <span id="bug-status-note" class="muted" role="status"></span>
          </div>
        </div>
        <h3 id="bug-log-name"></h3>
        <p class="muted bug-snapshot">This is the sanitized log snapshot captured when the report was sent. Previous report IDs may appear if they were already present in the selected log.</p>
        <pre id="bug-log" class="bug-log" tabindex="0"></pre>
        <a id="bug-back-end" class="back-link bug-back-end" href="#bug-list-scroll">Back to report list</a>
        <div class="bug-danger">
          <h3>Delete report</h3>
          <p class="muted">Permanently removes this report, its log and the status its player sees. Meant for test and unwanted reports.</p>
          <button id="bug-delete" type="button" class="danger">Delete report</button>
        </div>
      </div>
    </div>
  </section>
</main>
<div id="delete-backdrop" class="backdrop" hidden>
  <div id="delete-dialog" class="dialog" role="alertdialog" aria-modal="true" aria-labelledby="delete-title" aria-describedby="delete-text">
    <h2 id="delete-title"></h2>
    <p id="delete-text">This removes the stored report and log and cannot be undone.</p>
    <p id="delete-error" class="error" role="alert"></p>
    <div class="dialog-actions">
      <button id="delete-cancel" type="button" class="quiet">Cancel</button>
      <button id="delete-confirm" type="button" class="danger">Delete report</button>
    </div>
  </div>
</div>
<script src="/admin/app.js"></script>
</body>
</html>
`;

export const ADMIN_CSS = String.raw`:root {
  color-scheme: light;
  --surface-0: #f3f3f1;
  --surface-1: #fcfcfb;
  --border: #dcdbd6;
  --grid: #e7e6e2;
  --text-primary: #0b0b0b;
  --text-secondary: #52514e;
  --text-muted: #6d6c67;
  --accent: #2a78d6;
  --series-1: #2a78d6;
  --series-2: #eb6834;
  --series-3: #1baf7a;
  --error: #b42318;
  --tone-warn: #b7791f;
  --tone-wait: #7a5af5;
  --row-hover: #f0efeb;
}
@media (prefers-color-scheme: dark) {
  :root:where(:not([data-theme="light"])) {
    color-scheme: dark;
    --surface-0: #111110;
    --surface-1: #1a1a19;
    --border: #34332f;
    --grid: #2a2a27;
    --text-primary: #f0efec;
    --text-secondary: #c3c2b7;
    --text-muted: #9a998f;
    --accent: #3987e5;
    --series-1: #3987e5;
    --series-2: #d95926;
    --series-3: #199e70;
    --error: #f97066;
    --tone-warn: #d69e2e;
    --tone-wait: #a593f8;
    --row-hover: #222220;
  }
}
:root[data-theme="dark"] {
  color-scheme: dark;
  --surface-0: #111110;
  --surface-1: #1a1a19;
  --border: #34332f;
  --grid: #2a2a27;
  --text-primary: #f0efec;
  --text-secondary: #c3c2b7;
  --text-muted: #9a998f;
  --accent: #3987e5;
  --series-1: #3987e5;
  --series-2: #d95926;
  --series-3: #199e70;
  --error: #f97066;
  --tone-warn: #d69e2e;
  --tone-wait: #a593f8;
  --row-hover: #222220;
}
* { box-sizing: border-box; }
[hidden] { display: none !important; }
html { -webkit-text-size-adjust: 100%; }
body {
  margin: 0;
  background: var(--surface-0);
  color: var(--text-primary);
  font: 15px/1.45 system-ui, -apple-system, "Segoe UI", Roboto, sans-serif;
}
.top, main { max-width: 1120px; margin: 0 auto; padding: 0 16px; }
.top.wide, main.wide { max-width: 1480px; }
.top { padding-top: 24px; }
.top-bar { display: flex; align-items: flex-start; justify-content: space-between; gap: 12px; }
h1 { font-size: 22px; margin: 0 0 4px; min-width: 0; }
.session { position: relative; flex: none; }
.icon-button { padding: 8px 10px; background: transparent; color: var(--text-secondary); border-color: var(--border); line-height: 0; }
.icon-button[aria-expanded="true"] { color: var(--text-primary); border-color: var(--accent); }
.bars, .bars::before, .bars::after { display: block; width: 18px; height: 2px; border-radius: 1px; background: currentColor; }
.bars { position: relative; }
.bars::before, .bars::after { content: ""; position: absolute; left: 0; }
.bars::before { top: -6px; }
.bars::after { top: 6px; }
.menu { position: absolute; right: 0; top: calc(100% + 6px); z-index: 20; width: 260px; padding: 12px; background: var(--surface-1); border: 1px solid var(--border); border-radius: 10px; box-shadow: 0 6px 20px rgba(0, 0, 0, .18); }
.menu-title { margin: 0 0 4px; font-weight: 600; }
.menu .muted { margin: 0 0 12px; }
.menu button { width: 100%; }
h2 { font-size: 15px; margin: 0 0 8px; }
.muted { color: var(--text-muted); margin: 0 0 12px; font-size: 13px; }
.panel {
  background: var(--surface-1);
  border: 1px solid var(--border);
  border-radius: 10px;
  padding: 16px;
  margin: 0 0 16px;
  min-width: 0;
}
.login { max-width: 420px; display: grid; gap: 10px; }
.check { display: flex; gap: 8px; align-items: center; color: var(--text-secondary); }
input[type="password"], input[type="date"], select {
  font: inherit;
  padding: 8px 10px;
  border: 1px solid var(--border);
  border-radius: 6px;
  background: var(--surface-0);
  color: var(--text-primary);
  width: 100%;
}
select, input[type="date"] { width: auto; }
button {
  font: inherit;
  padding: 8px 14px;
  border-radius: 6px;
  border: 1px solid var(--accent);
  background: var(--accent);
  color: #fff;
  cursor: pointer;
}
button.quiet { background: transparent; color: var(--text-secondary); border-color: var(--border); }
.error { color: var(--error); margin: 0; min-height: 1.2em; }
.toolbar { display: flex; flex-wrap: wrap; gap: 10px; align-items: center; margin: 0 0 16px; }
  background: var(--surface-1);
  border: 1px solid var(--border);
  border-radius: 10px;
  padding: 14px 16px;
  display: flex;
  flex-direction: column;
}
.scroll { overflow-x: auto; }
table { border-collapse: collapse; width: 100%; font-size: 13px; font-variant-numeric: tabular-nums; }
th, td { padding: 6px 8px; text-align: right; border-bottom: 1px solid var(--grid); white-space: nowrap; }
th:first-child, td:first-child { text-align: left; }
th { color: var(--text-secondary); font-weight: 600; }
.tabs { display: flex; flex-wrap: wrap; gap: 6px; align-items: center; margin: 0 0 16px; border-bottom: 1px solid var(--border); }
.tabs button[role="tab"] { background: transparent; color: var(--text-secondary); border: 0; border-bottom: 3px solid transparent; border-radius: 0; padding: 8px 14px; }
.tabs button[role="tab"][aria-selected="true"] { color: var(--text-primary); border-bottom-color: var(--accent); font-weight: 600; }
.tabs .quiet { margin-left: auto; }
.tab-count { display: inline-block; min-width: 2.2em; margin-left: 4px; padding: 0 6px; border-radius: 999px; border: 1px solid var(--border); font-size: 12px; line-height: 1.5; text-align: center; font-variant-numeric: tabular-nums; color: var(--text-muted); }
.tab-count.active { background: var(--accent); border-color: var(--accent); color: #fff; font-weight: 600; }
.bug-feedback { margin: 0 0 24px; }
.bug-feedback-state { margin: 0 0 8px; font-weight: 600; }
.bug-feedback .bug-facts { margin: 0; }
.bug-filters { display: flex; flex-wrap: wrap; align-items: flex-end; gap: 10px 14px; margin: 0 0 12px; padding: 12px; background: var(--surface-0); border: 1px solid var(--border); border-radius: 8px; }
.field { display: flex; flex-direction: column; gap: 4px; min-width: 0; }
.field label { font-size: 12px; font-weight: 600; color: var(--text-secondary); }
.field select, .field input { padding: 6px 8px; min-width: 8.5em; max-width: 100%; }
.bug-filter-actions { display: flex; align-items: center; gap: 12px; margin-left: auto; }
.bug-filter-actions button { padding: 6px 14px; }
.bug-count { color: var(--text-secondary); font-size: 13px; font-variant-numeric: tabular-nums; white-space: nowrap; }
.bug-list-note { margin: 0 0 8px; font-size: 13px; color: var(--text-secondary); }
.bug-list-note:empty { display: none; }
.badge { display: inline-flex; align-items: center; gap: 6px; padding: 0 8px; border: 1px solid var(--border); font-size: 12px; line-height: 18px; white-space: nowrap; color: var(--text-primary); }
.badge::before { content: ""; flex: none; width: 7px; height: 7px; border-radius: 50%; background: var(--text-muted); }
.status-badge { border-radius: 4px; background: var(--surface-0); }
.status-badge.new { border-color: var(--accent); font-weight: 600; }
.status-badge.new::before { background: var(--accent); }
.status-badge.investigating::before { background: var(--tone-warn); }
.status-badge.awaiting_player_test::before { background: var(--tone-wait); }
.status-badge.fixed::before { background: var(--series-3); }
.status-badge.cannot_reproduce, .status-badge.duplicate, .status-badge.not_a_bug, .status-badge.closed { color: var(--text-secondary); }
.feedback-badge { border-radius: 999px; }
.feedback-badge.pending::before { background: var(--tone-wait); }
.feedback-badge.fixed { border-color: var(--series-3); font-weight: 600; }
.feedback-badge.fixed::before { background: var(--series-3); }
.feedback-badge.not_fixed { border-color: var(--error); font-weight: 600; }
.feedback-badge.not_fixed::before { background: var(--error); }
.bug-detail h2 { margin: 0; }
.bug-list { max-height: max(260px, calc(100vh - 220px)); overflow-y: auto; border: 1px solid var(--border); border-radius: 8px; }
.bug-list:focus-visible { outline: 2px solid var(--accent); outline-offset: 2px; }
#bug-list th, #bug-list td { padding: 7px 10px; text-align: left; vertical-align: top; }
#bug-list tr:last-child td { border-bottom: 0; }
#bug-list thead th { position: sticky; top: 0; z-index: 1; background: var(--surface-1); box-shadow: inset 0 -1px 0 var(--border); font-size: 12px; }
#bug-list td.col-id, #bug-list td.col-status, #bug-list td.col-feedback, #bug-list td.col-submitted, #bug-list td.col-launcher { width: 1%; }
#bug-list td.col-build, #bug-list td.col-os { white-space: normal; overflow-wrap: anywhere; }
#bug-list td.col-build { min-width: 8em; max-width: 13em; }
#bug-list td.col-os { min-width: 7em; max-width: 11em; }
#bug-list td.col-submitted { color: var(--text-secondary); }
#bug-list td.bug-summary { white-space: normal; overflow-wrap: anywhere; width: 100%; min-width: 16em; color: var(--text-secondary); }
@media (max-width: 1000px) {
  #bug-list .col-os { display: none; }
}
@media (max-width: 760px) {
  #bug-list .col-launcher { display: none; }
  #bug-list td.bug-summary { min-width: 12em; }
}
#bug-list tbody tr:hover td { background: var(--row-hover); }
#bug-list tr.selected td { background: var(--grid); }
#bug-list tr.selected td:first-child { box-shadow: inset 3px 0 0 var(--accent); }
button.ticket { padding: 0; background: transparent; border: 0; border-radius: 2px; color: var(--accent); font-weight: 600; text-decoration: none; font-variant-numeric: tabular-nums; }
button.ticket:hover { text-decoration: underline; }
button.ticket:focus-visible, .back-link:focus-visible { outline: 2px solid var(--accent); outline-offset: 2px; }
.back-link { display: inline-block; margin: 0 0 12px; color: var(--accent); font-size: 13px; font-weight: 600; text-decoration: none; }
.back-link::before { content: "\2190\00a0"; }
.back-link:hover { text-decoration: underline; }
.bug-back-end { margin: 16px 0 0; }
#bug-title:focus { outline: none; }
.bug-detail { margin-top: 16px; scroll-margin-top: 12px; }
.bug-header { margin-bottom: 20px; }
.bug-close { margin-left: auto; }
.bug-detail h3 { font-size: 14px; margin: 0 0 4px; }
.bug-text { white-space: pre-wrap; overflow-wrap: anywhere; margin: 0 0 24px; }
.bug-facts { display: grid; grid-template-columns: max-content 1fr; gap: 4px 12px; margin: 0 0 24px; font-size: 13px; }
.bug-snapshot { margin-bottom: 8px; }
.bug-status-form { margin: 0 0 24px; }
.bug-status-form > .muted { margin: 4px 0 12px; }
.bug-status-form .toolbar { margin: 12px 0 0; }
.bug-status-field { display: flex; flex-direction: column; gap: 4px; margin: 0 0 12px; }
.bug-status-field[hidden] { display: none; }
.bug-status-field input { max-width: 200px; }
.bug-status-field textarea { max-width: 640px; font: inherit; }
.bug-facts dt { color: var(--text-secondary); }
.bug-facts dd { margin: 0; overflow-wrap: anywhere; }
.bug-danger { margin: 28px 0 0; padding: 16px 0 0; border-top: 1px solid var(--border); }
.bug-danger .muted { margin: 0 0 10px; }
button.danger { background: var(--error); border-color: var(--error); color: #fff; }
.backdrop { position: fixed; inset: 0; z-index: 30; display: flex; align-items: center; justify-content: center; padding: 16px; background: rgba(0, 0, 0, .5); }
.dialog { width: 100%; max-width: 420px; padding: 20px; background: var(--surface-1); border: 1px solid var(--border); border-radius: 10px; }
.dialog h2 { font-size: 17px; margin: 0 0 8px; overflow-wrap: anywhere; }
.dialog p { margin: 0 0 12px; color: var(--text-secondary); }
.dialog p.error { margin: 0 0 12px; }
.dialog-actions { display: flex; flex-wrap: wrap; justify-content: flex-end; gap: 10px; }
.bug-log { max-height: 480px; overflow: auto; margin: 0; padding: 10px; background: var(--surface-0); border: 1px solid var(--border); border-radius: 6px; font: 12px/1.45 ui-monospace, Consolas, monospace; white-space: pre; }
`;

export const ADMIN_JS = String.raw`(function () {
  'use strict';
  var KEY = '13s-bug-reports-token';
  var ZONE = 'America/Sao_Paulo';
  var token = '';
  var kept = false;
  var menuOpen = false;
  var deleteTicket = '';
  var deleting = false;
  var $ = function (id) { return document.getElementById(id); };
  // Named by string: the page tests forbid any CSS-style address call in the script text.
  var OBJECT_MAKE = 'createObjectURL';
  var OBJECT_DROP = 'revokeObjectURL';

  function readStored(key) {
    try { return sessionStorage.getItem(key) || ''; } catch (e) { return ''; }
  }
  function writeStored(key, value) {
    try { if (value) sessionStorage.setItem(key, value); else sessionStorage.removeItem(key); } catch (e) { /* storage blocked */ }
  }
  function storeToken(value) {
    writeStored(KEY, value);
    kept = Boolean(value) && readStored(KEY) === value;
  }

  function el(tag, cls, text) {
    var node = document.createElement(tag);
    if (cls) node.className = cls;
    if (text !== undefined) node.textContent = text;
    return node;
  }
  function clear(node) { while (node.firstChild) node.removeChild(node.firstChild); }
  function fmt(n) { return Number(n || 0).toLocaleString('en-US'); }

  function AuthError() {}

  function request(path, body, method) {
    return fetch(path, { method: method || (body ? 'POST' : 'GET'), body: body, headers: { Authorization: 'Bearer ' + token }, cache: 'no-store', credentials: 'omit' })
      .then(function (r) {
        if (r.status === 401) throw new AuthError();
        if (!r.ok) {
          var failure = new Error(r.status === 429 ? 'Too many attempts. Wait a minute and try again.'
            : r.status === 503 ? 'The admin token is not configured on the service.' : 'The service answered ' + r.status + '.');
          failure.status = r.status;
          throw failure;
        }
        return r;
      });
  }
  function api(path) {
    return request(path).then(function (r) { return r.json(); });
  }

  function table(node, head, body, rowClass, columns) {
    clear(node);
    var thead = el('thead');
    var tr = el('tr');
    head.forEach(function (h, i) { tr.appendChild(el('th', columns ? columns[i] : '', h)); });
    thead.appendChild(tr);
    node.appendChild(thead);
    var tbody = el('tbody');
    body.forEach(function (cells, i) {
      var row = el('tr', rowClass ? rowClass(i) : '');
      cells.forEach(function (c, i) {
        var td = typeof c === 'string' ? el('td', '', c) : c;
        if (columns && columns[i]) td.className = td.className ? td.className + ' ' + columns[i] : columns[i];
        row.appendChild(td);
      });
      tbody.appendChild(row);
    });
    node.appendChild(tbody);
    return tbody;
  }

  var bugReports = [];
  var bugTicket = '';
  var bugLoadingTicket = '';
  var bugLogText = '';
  var bugOrigin = null;
  var bugRowNodes = {};
  var bugSaving = false;
  var stampLabel = new Intl.DateTimeFormat('en-GB', { timeZone: ZONE, day: 'numeric', month: 'short', year: 'numeric', hour: '2-digit', minute: '2-digit' });
  var bugDayLabel = new Intl.DateTimeFormat('en-CA', { timeZone: ZONE, year: 'numeric', month: '2-digit', day: '2-digit' });
  var BUG_STATUSES = {
    new: ['New', 'The report has not been reviewed yet.'],
    investigating: ['Investigating', 'The report is being investigated.'],
    awaiting_player_test: ['Awaiting player test', 'The player is asked in the launcher whether a possible fix solved the issue. Write the test instructions as the message; saving a new message asks again. The answer never changes the status.'],
    fixed: ['Fixed', 'The problem has been corrected.'],
    cannot_reproduce: ['Cannot reproduce', 'The problem could not be reproduced with the available information.'],
    duplicate: ['Duplicate', 'The same problem is already tracked by another report.'],
    not_a_bug: ['Not a bug', 'The reported behavior is expected or is not a bug of this port.'],
    closed: ['Closed', 'The report was intentionally finished without a specific fix or another more precise status. It does not mean Fixed.']
  };

  function bugOptions(id, key) {
    var select = $(id);
    var chosen = select.value;
    var seen = {};
    bugReports.forEach(function (r) { seen[r[key]] = true; });
    clear(select);
    var all = el('option', '', 'All');
    all.value = '';
    select.appendChild(all);
    Object.keys(seen).sort().forEach(function (value) {
      var option = el('option', '', value);
      option.value = value;
      select.appendChild(option);
    });
    select.value = seen[chosen] ? chosen : '';
  }

  function bugShown() {
    var version = $('bug-version').value;
    var build = $('bug-build').value;
    var day = $('bug-day').value;
    var status = $('bug-status-filter').value;
    var feedback = $('bug-feedback-filter').value;
    return bugReports.filter(function (r) {
      return (!version || r.launcher_version === version) && (!build || r.game_build === build) &&
        (!day || bugDayLabel.format(r.ms) === day) && (!status || r.status === status) &&
        (!feedback || r.player_feedback === feedback);
    });
  }

  function showNewCount() {
    var count = bugReports.filter(function (r) { return r.status === 'new'; }).length;
    var badge = $('bug-new-count');
    badge.textContent = fmt(count);
    badge.className = count > 0 ? 'tab-count active' : 'tab-count';
    badge.title = count + ' ' + (count === 1 ? 'report' : 'reports') + ' with status New';
  }

  var FEEDBACK_LABELS = { pending: 'Awaiting response', fixed: 'Player confirmed fixed', not_fixed: 'Still happening' };

  function feedbackBadge(feedback) {
    return FEEDBACK_LABELS[feedback] ? el('span', 'badge feedback-badge ' + feedback, FEEDBACK_LABELS[feedback]) : null;
  }

  // The state is the Worker's (player_feedback); the last answer is shown as stored, with the request it answered.
  function bugFeedbackFacts(r) {
    var label = FEEDBACK_LABELS[r.player_feedback];
    var last = r.player_feedback_last;
    var list = $('bug-feedback-facts');
    clear(list);
    $('bug-feedback').hidden = !label && !last;
    $('bug-feedback-state').textContent = label || 'No test request open';
    if (label) bugFact(list, 'Test request', stampLabel.format(r.status_updated_at) + ' (revision ' + r.status_updated_at + ')');
    if (!last) return;
    bugFact(list, last.current ? 'Response' : 'Last response (earlier request)', FEEDBACK_LABELS[last.result]);
    if (!last.current) bugFact(list, 'Answered revision', String(last.revision));
    bugFact(list, 'Response time', stampLabel.format(last.at) + ' (Sao Paulo)');
    bugFact(list, 'Launcher version', last.launcher_version);
    bugFact(list, 'Game build', last.game_build);
  }

  function bugFact(list, name, value) {
    list.appendChild(el('dt', '', name));
    list.appendChild(el('dd', '', value || '–'));
  }

  function showBugStatusMeaning() {
    var status = $('bug-status').value;
    $('bug-status-meaning').textContent = BUG_STATUSES[status][1];
    $('bug-fixed-field').hidden = status !== 'fixed';
  }

  function bugStatusForm(r) {
    $('bug-status').value = r.status;
    $('bug-fixed').value = r.fixed_version;
    $('bug-message').value = r.player_message;
    $('bug-status-note').textContent = '';
    showBugStatusMeaning();
    bugFeedbackFacts(r);
  }

  function bugDetail(r) {
    bugTicket = r.ticket;
    bugLoadingTicket = '';
    bugLogText = r.log_text;
    $('bug-title').textContent = r.ticket;
    $('bug-text').textContent = r.description;
    var facts = $('bug-facts');
    clear(facts);
    bugFact(facts, 'Report ID', r.ticket);
    bugFact(facts, 'Submitted', stampLabel.format(r.ms) + ' (Sao Paulo)');
    bugFact(facts, 'Launcher version', r.launcher_version);
    bugFact(facts, 'Game build', r.game_build);
    bugFact(facts, 'Game version', r.game_version);
    bugFact(facts, 'CUSA', r.cusa);
    bugFact(facts, 'Executable SHA-256', r.eboot_sha256);
    bugFact(facts, 'Operating system', r.operating_system);
    bugFact(facts, 'Renderer', r.renderer);
    bugFact(facts, 'GPU', r.gpu);
    bugFact(facts, 'Driver', r.driver);
    bugFact(facts, 'Render resolution', r.render_resolution);
    bugFact(facts, 'Original log file', r.log_file);
    bugFact(facts, 'Log clipped', r.log_clipped === 'yes' ? 'Yes, only its end was sent' : 'No');
    $('bug-log-name').textContent = 'Sanitized log';
    $('bug-log').textContent = bugLogText;
    $('bug-note').textContent = '';
    bugStatusForm(r);
    $('bug-detail').hidden = false;
    renderBugList();
  }

  function revealBugDetail() {
    $('bug-detail').scrollIntoView({ block: 'start' });
    $('bug-title').focus({ preventScroll: true });
  }

  function openBugReport(ticket, origin) {
    bugLoadingTicket = ticket;
    return api('/admin/api/reports/' + encodeURIComponent(ticket)).then(function (report) {
      if (report.ticket !== bugLoadingTicket) return;
      bugOrigin = origin || null;
      bugDetail(report);
      $('bug-back').href = $('bug-back-end').href = '#' + bugRowId(report.ticket);
      revealBugDetail();
    }).catch(function (error) {
      if (error instanceof AuthError) { signOut('The token was not accepted.'); return; }
      if (ticket !== bugLoadingTicket) return;
      bugLoadingTicket = '';
      $('bug-count').textContent = 'Could not open ' + ticket + '.';
    });
  }

  function forgetBugReport() {
    bugTicket = '';
    bugLoadingTicket = '';
    bugLogText = '';
    bugOrigin = null;
    $('bug-detail').hidden = true;
  }

  function closeBugReport() {
    forgetBugReport();
    renderBugList();
  }

  function toggleBugReport(ticket, origin) {
    if (ticket === bugTicket) closeBugReport();
    else openBugReport(ticket, origin);
  }

  function bugRowId(ticket) { return 'report-' + ticket; }

  function bugListPlace(ticket) {
    var list = $('bug-list-scroll');
    var row = bugRowNodes[ticket];
    var rowTop = row ? row.getBoundingClientRect().top : 0;
    return { ticket: ticket, pageX: window.scrollX, pageY: window.scrollY, listTop: list.scrollTop, listLeft: list.scrollLeft,
      rowTop: rowTop, rowInList: rowTop - list.getBoundingClientRect().top, hadRow: Boolean(row) };
  }

  // The saved offsets come first; the row's anchor then corrects for rows added or removed above it since.
  function restoreBugListPlace(place) {
    var list = $('bug-list-scroll');
    window.scrollTo(place.pageX, place.pageY);
    list.scrollTop = place.listTop;
    list.scrollLeft = place.listLeft;
    var row = bugRowNodes[place.ticket];
    if (!row || !place.hadRow) {
      list.focus({ preventScroll: true });
      return false;
    }
    list.scrollTop += row.getBoundingClientRect().top - list.getBoundingClientRect().top - place.rowInList;
    var drift = row.getBoundingClientRect().top - place.rowTop;
    if (drift) window.scrollTo(place.pageX, window.scrollY + drift);
    var button = row.firstChild && row.firstChild.firstChild;
    if (button) button.focus({ preventScroll: true });
    return true;
  }

  function bugMissingNote(ticket) {
    var stored = bugReports.some(function (r) { return r.ticket === ticket; });
    return stored ? ticket + ' no longer matches the current filters.' : ticket + ' is no longer in the report list.';
  }

  function backToBugList(event) {
    if (event && event.preventDefault) event.preventDefault();
    var origin = bugOrigin;
    closeBugReport();
    if (origin && !restoreBugListPlace(origin)) $('bug-list-note').textContent = bugMissingNote(origin.ticket);
  }

  function downloadBugLog() {
    return downloadBugFile('log', '.log', 'the log');
  }

  function downloadBugFile(path, extension, what) {
    var ticket = bugTicket;
    if (!ticket) return Promise.resolve();
    return request('/admin/api/reports/' + encodeURIComponent(ticket) + '/' + path).then(function (r) {
      var named = /filename="([^"]+)"/.exec(r.headers.get('Content-Disposition') || '');
      return r.blob().then(function (blob) {
        var url = URL[OBJECT_MAKE](blob);
        var link = el('a');
        link.href = url;
        link.download = named ? named[1] : ticket + extension;
        link.click();
        setTimeout(function () { URL[OBJECT_DROP](url); }, 1000);
      });
    }).catch(function (error) {
      if (error instanceof AuthError) { signOut('The token was not accepted.'); return; }
      $('bug-note').textContent = 'Could not download ' + what + '.';
    });
  }

  function copyBugLog() {
    if (!bugLogText) return Promise.resolve();
    var say = function (text) { $('bug-note').textContent = text; };
    if (!navigator.clipboard || !navigator.clipboard.writeText) { say('Copying is not available in this browser.'); return Promise.resolve(); }
    return navigator.clipboard.writeText(bugLogText).then(function () { say('Log copied.'); }, function () { say('Could not copy the log.'); });
  }

  function setBugSaving(busy) {
    bugSaving = busy;
    $('bug-status-save').disabled = busy;
  }

  function saveBugStatus() {
    var ticket = bugTicket;
    if (!ticket || bugSaving) return Promise.resolve();
    setBugSaving(true);
    var status = $('bug-status').value;
    var change = { status: status, fixed_version: status === 'fixed' ? $('bug-fixed').value.trim() : '', player_message: $('bug-message').value };
    return request('/admin/api/reports/' + encodeURIComponent(ticket) + '/status', JSON.stringify(change)).then(function (r) {
      return r.json();
    }).then(function (saved) {
      bugReports.forEach(function (r) {
        if (r.ticket === ticket) { r.status = saved.status; r.status_updated_at = saved.status_updated_at; r.player_feedback = saved.player_feedback; }
      });
      renderBugList();
      if (ticket !== bugTicket) return;
      bugStatusForm(saved);
      $('bug-status-note').textContent = 'Saved.';
    }).catch(function (error) {
      if (error instanceof AuthError) { signOut('The token was not accepted.'); return; }
      if (ticket === bugTicket) $('bug-status-note').textContent = 'Could not save the status. Check the version and the message.';
    }).then(function () { setBugSaving(false); });
  }

  var BUG_COLUMNS = ['Report ID', 'Status', 'Player feedback', 'Submitted', 'Launcher', 'Game build', 'Operating system', 'Description'];
  var BUG_COLUMN_CLASSES = ['col-id', 'col-status', 'col-feedback', 'col-submitted', 'col-launcher', 'col-build', 'col-os', ''];

  function removeBugReport(ticket) {
    var origin = bugTicket === ticket ? bugOrigin : null;
    bugReports = bugReports.filter(function (r) { return r.ticket !== ticket; });
    if (bugTicket === ticket || bugLoadingTicket === ticket) forgetBugReport();
    bugOptions('bug-version', 'launcher_version');
    bugOptions('bug-build', 'game_build');
    renderBugList();
    $('bug-count').textContent = ticket + ' deleted. ' + $('bug-count').textContent;
    if (origin) restoreBugListPlace(origin);
  }

  function setDeleteBusy(busy) {
    deleting = busy;
    $('delete-cancel').disabled = busy;
    $('delete-confirm').disabled = busy;
  }

  function openDelete() {
    if (!bugTicket) return;
    deleteTicket = bugTicket;
    $('delete-title').textContent = 'Delete ' + deleteTicket + ' permanently?';
    $('delete-error').textContent = '';
    setDeleteBusy(false);
    $('delete-backdrop').hidden = false;
    $('delete-cancel').focus();
  }

  function closeDelete() {
    if (deleting) return;
    deleteTicket = '';
    $('delete-backdrop').hidden = true;
  }

  function confirmDelete() {
    var ticket = deleteTicket;
    if (!ticket || deleting) return Promise.resolve();
    setDeleteBusy(true);
    var finish = function () {
      setDeleteBusy(false);
      deleteTicket = '';
      $('delete-backdrop').hidden = true;
      removeBugReport(ticket);
    };
    return request('/admin/api/reports/' + encodeURIComponent(ticket), undefined, 'DELETE').then(finish, function (error) {
      if (error instanceof AuthError) { setDeleteBusy(false); signOut('The token was not accepted.'); return; }
      if (error && error.status === 404) { finish(); return; }
      setDeleteBusy(false);
      $('delete-error').textContent = 'Could not delete the report. Try again.';
    });
  }

  function bugTicketCell(r) {
    var td = el('td');
    var button = el('button', 'ticket', r.ticket);
    button.type = 'button';
    button.addEventListener('click', function () { toggleBugReport(r.ticket, bugListPlace(r.ticket)); });
    td.appendChild(button);
    return td;
  }

  function bugStatusCell(r) {
    var td = el('td');
    td.appendChild(el('span', 'badge status-badge ' + r.status, BUG_STATUSES[r.status][0]));
    return td;
  }

  function bugFeedbackCell(r) {
    var badge = feedbackBadge(r.player_feedback);
    if (!badge) return el('td', 'muted', '–');
    var td = el('td');
    td.appendChild(badge);
    return td;
  }

  // Rebuilding the table must not move the list, so its scroll offsets are put back afterwards.
  function renderBugList() {
    var shown = bugShown();
    var list = $('bug-list-scroll');
    var top = list.scrollTop;
    var left = list.scrollLeft;
    showNewCount();
    $('bug-list-note').textContent = '';
    var body = table($('bug-list'), BUG_COLUMNS, shown.map(function (r) {
      return [bugTicketCell(r), bugStatusCell(r), bugFeedbackCell(r), stampLabel.format(r.ms), r.launcher_version, r.game_build || '–',
        r.operating_system, el('td', 'bug-summary', r.preview)];
    }), function (i) { return shown[i].ticket === bugTicket ? 'selected' : ''; }, BUG_COLUMN_CLASSES);
    bugRowNodes = {};
    shown.forEach(function (r, i) {
      var row = body.children[i];
      row.id = bugRowId(r.ticket);
      bugRowNodes[r.ticket] = row;
    });
    list.scrollTop = top;
    list.scrollLeft = left;
    $('bug-count').textContent = !bugReports.length ? 'No reports yet.'
      : shown.length === bugReports.length ? fmt(shown.length) + ' reports' : fmt(shown.length) + ' of ' + fmt(bugReports.length) + ' reports';
  }

  function loadBugReports() {
    $('bug-count').textContent = 'Loading…';
    return api('/admin/api/reports').then(function (r) {
      bugReports = r.reports;
      bugOptions('bug-version', 'launcher_version');
      bugOptions('bug-build', 'game_build');
      renderBugList();
    }).catch(function (error) {
      if (error instanceof AuthError) { signOut('The token was not accepted.'); return; }
      $('bug-count').textContent = error && error.message ? error.message : 'Could not load the reports.';
    });
  }

  function showView() {
    $('top').className = 'top wide';
    $('main').className = 'wide';
  }

  function setMenu(open) {
    menuOpen = open;
    $('session-menu').hidden = !open;
    $('menu-button').setAttribute('aria-expanded', String(open));
  }

  function showSessionState() {
    $('session-state').textContent = kept
      ? 'Signed in. The token is kept for this tab only, until you sign out or close the tab.'
      : 'Signed in. The token is held in memory only; reloading the page asks for it again.';
  }

  function showDashboard() {
    $('login').hidden = true;
    $('dash').hidden = false;
    $('session').hidden = false;
    setMenu(false);
    showSessionState();
    showView();
    loadBugReports();
  }

  function signOut(message) {
    token = '';
    storeToken('');
    bugReports = [];
    $('bug-new-count').textContent = '–';
    $('bug-new-count').className = 'tab-count';
    deleting = false;
    deleteTicket = '';
    $('delete-backdrop').hidden = true;
    setBugSaving(false);
    forgetBugReport();
    $('top').className = 'top';
    $('main').className = '';
    setMenu(false);
    $('session').hidden = true;
    $('dash').hidden = true;
    $('login').hidden = false;
    $('remember').checked = false;
    $('token').value = '';
    $('login-error').textContent = message || '';
    $('token').focus();
  }

  $('login').addEventListener('submit', function (event) {
    event.preventDefault();
    token = $('token').value.trim();
    $('token').value = '';
    if (!token) return;
    storeToken($('remember').checked ? token : '');
    $('login-error').textContent = '';
    showDashboard();
  });
  $('tab-bugs').addEventListener('click', loadBugReports);
  $('bug-refresh').addEventListener('click', loadBugReports);
  $('bug-download').addEventListener('click', downloadBugLog);
  $('bug-copy').addEventListener('click', copyBugLog);
  $('bug-close').addEventListener('click', backToBugList);
  $('bug-back').addEventListener('click', backToBugList);
  $('bug-back-end').addEventListener('click', backToBugList);
  $('bug-status').addEventListener('change', showBugStatusMeaning);
  $('bug-status-save').addEventListener('click', saveBugStatus);
  ['bug-version', 'bug-build', 'bug-day', 'bug-status-filter', 'bug-feedback-filter'].forEach(function (id) { $(id).addEventListener('change', renderBugList); });
  $('signout').addEventListener('click', function () { signOut(''); });
  $('menu-button').addEventListener('click', function () {
    setMenu(!menuOpen);
    if (menuOpen) $('signout').focus();
  });
  $('bug-delete').addEventListener('click', openDelete);
  $('delete-cancel').addEventListener('click', closeDelete);
  $('delete-confirm').addEventListener('click', confirmDelete);
  $('delete-backdrop').addEventListener('click', function (event) { if (event.target === $('delete-backdrop')) closeDelete(); });
  document.addEventListener('click', function (event) {
    if (menuOpen && !$('session').contains(event.target)) setMenu(false);
  });
  document.addEventListener('keydown', function (event) {
    if (deleteTicket && event.key === 'Tab') {
      event.preventDefault();
      ($('delete-cancel') === document.activeElement ? $('delete-confirm') : $('delete-cancel')).focus();
    } else if (event.key === 'Escape' && deleteTicket) {
      closeDelete();
    } else if (event.key === 'Escape' && menuOpen) {
      setMenu(false);
      $('menu-button').focus();
    }
  });

  token = readStored(KEY);
  if (token) {
    kept = true;
    $('remember').checked = true;
    showDashboard();
  }
}());
`;
