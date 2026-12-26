import assert from 'node:assert/strict';
import { test } from 'node:test';

import { ADMIN_HTML } from '../src/admin_page.js';
import { AWAITING_TEST } from '../src/reports.js';
import { TOKEN_KEY, adminPage, bugsPage, buttonOf, open, rowOf, rows, setFilter, shownTickets } from './dom.js';
import { makeEnv, post, submit } from './harness.js';
import { handlePublic } from '../src/api.js';

const file = async (env, extra = {}, ip = '203.0.113.1') => (await submit(env, extra, { ip })).body;
const facts = (node) => {
  const texts = node.children.map((c) => c.textContent);
  return Object.fromEntries(texts.filter((_, i) => i % 2 === 0).map((name, i) => [name, texts[i * 2 + 1]]));
};
const key = (page, name) => {
  const event = { key: name, defaultPrevented: false, preventDefault() { this.defaultPrevented = true; } };
  for (const fn of page.documentListeners.keydown) fn(event);
  return event;
};
const save = (env, ticket, status, message = '') => env.service.setStatus(ticket, { status, fixed_version: '', player_message: message });

async function opened(extra) {
  const env = makeEnv();
  const filed = await file(env, extra);
  const page = await bugsPage(env);
  await open(page, filed.ticket);
  return { env, filed, page };
}

test('an empty service says so', async () => {
  const page = await bugsPage(makeEnv());
  assert.equal(page.get('bug-count').textContent, 'No reports yet.');
  assert.equal(rows(page).length, 0);
  assert.equal(page.get('bug-new-count').textContent, '0');
  assert.equal(page.get('bug-new-count').className, 'tab-count');
});

test('the Bugs tab counts the New reports only', async () => {
  const env = makeEnv();
  await file(env);
  const second = await file(env, {}, '203.0.113.2');
  save(env, second.ticket, 'investigating');
  const page = await bugsPage(env);
  assert.equal(page.get('bug-new-count').textContent, '1');
  assert.equal(page.get('bug-new-count').className, 'tab-count active');
  assert.equal(page.get('bug-new-count').title, '1 report with status New');
});

test('a report shows what was sent, the technical facts of the port and its log as text, never as markup', async () => {
  const hostile = '<script>alert(1)</script> & "quoted"\nsecond line\n';
  const { filed, page } = await opened({ log_text: hostile, description: 'Description with <b>markup</b> in it' });
  assert.equal(page.get('bug-title').textContent, filed.ticket);
  assert.equal(page.get('bug-text').textContent, 'Description with <b>markup</b> in it');
  assert.equal(page.get('bug-log').textContent, hostile);
  const shown = facts(page.get('bug-facts'));
  assert.deepEqual(Object.keys(shown), ['Report ID', 'Submitted', 'Launcher version', 'Game build', 'Game version', 'CUSA',
    'Executable SHA-256', 'Operating system', 'Renderer', 'GPU', 'Driver', 'Render resolution', 'Original log file', 'Log clipped']);
  assert.deepEqual([shown['Launcher version'], shown['Game build'], shown.CUSA, shown.Renderer, shown.GPU, shown['Log clipped']],
    ['0.1.0', 'USA 1.02', 'CUSA19610', 'Vulkan', 'NVIDIA GeForce RTX 4070', 'No']);
  assert.equal(page.get('bug-status').value, 'new');
  assert.equal(page.get('bug-fixed-field').hidden, true);
  assert.equal(page.get('bug-feedback').hidden, true);
});

test('the player\'s answer is shown with its request, and never changes the status', async () => {
  const env = makeEnv();
  const filed = await file(env);
  const { status_updated_at: revision } = save(env, filed.ticket, AWAITING_TEST, 'Please test');
  const page = await bugsPage(env);
  await open(page, filed.ticket);
  assert.equal(page.get('bug-feedback').hidden, false);
  assert.equal(page.get('bug-feedback-state').textContent, 'Awaiting response');
  assert.match(facts(page.get('bug-feedback-facts'))['Test request'], new RegExp(`\\(revision ${revision}\\)$`));
  assert.equal(rowOf(page, filed.ticket).children[2].textContent, 'Awaiting response');

  env.advance(60_000);
  await handlePublic(post('/v1/reports/feedback', { ticket: filed.ticket, receipt: filed.receipt, revision, result: 'not_fixed',
    launcher_version: '0.2.0', game_build: 'USA 1.02' }), {}, env.desk);
  page.get('bug-refresh').fire('click');
  await page.settle();
  await open(page, filed.ticket);
  await open(page, filed.ticket);
  assert.equal(page.get('bug-feedback-state').textContent, 'Still happening');
  const shown = facts(page.get('bug-feedback-facts'));
  assert.deepEqual([shown.Response, shown['Launcher version'], shown['Game build']], ['Still happening', '0.2.0', 'USA 1.02']);
  assert.match(shown['Response time'], /\(Sao Paulo\)$/);
  assert.equal(page.get('bug-status').value, AWAITING_TEST);
  setFilter(page, 'bug-feedback-filter', 'not_fixed');
  assert.deepEqual(shownTickets(page), [filed.ticket]);
  setFilter(page, 'bug-feedback-filter', 'fixed');
  assert.deepEqual(shownTickets(page), []);
});

test('only Fixed asks for a version, and a failed save keeps what was typed', async () => {
  const { env, filed, page } = await opened();
  page.get('bug-status').value = 'fixed';
  page.get('bug-status').fire('change');
  assert.equal(page.get('bug-fixed-field').hidden, false);
  assert.equal(page.get('bug-status-meaning').textContent, 'The problem has been corrected.');
  page.get('bug-fixed').value = 'not a version';
  page.get('bug-message').value = 'Thanks';
  page.get('bug-status-save').fire('click');
  await page.settle();
  assert.equal(page.get('bug-status-note').textContent, 'Could not save the status. Check the version and the message.');
  assert.deepEqual([page.get('bug-fixed').value, page.get('bug-message').value, page.get('bug-status-save').disabled],
    ['not a version', 'Thanks', false]);
  assert.equal(env.service.get(filed.ticket).status, 'new');
});

test('the log is downloaded with its safe name and copied exactly', async () => {
  const env = makeEnv();
  const filed = await file(env);
  const copied = [];
  const page = await adminPage(env, { navigator: { clipboard: { writeText: async (text) => { copied.push(text); } } } });
  await open(page, filed.ticket);
  page.get('bug-download').fire('click');
  await page.settle();
  assert.deepEqual(page.links, [{ href: 'blob:test', download: `${filed.ticket}-13_sentinels_aegis_rim_026.log` }]);
  page.get('bug-copy').fire('click');
  await page.settle();
  assert.deepEqual(copied, [page.get('bug-log').textContent]);
  assert.equal(page.get('bug-note').textContent, 'Log copied.');
  assert.ok(page.requests.every((r) => r.headers.Authorization.startsWith('Bearer ') && r.credentials === 'omit'));
});

test('Delete report names it, starts on Cancel, keeps the focus inside and deletes once', async () => {
  const { env, filed, page } = await opened();
  const deletes = () => page.requests.filter((r) => r.method === 'DELETE');
  page.get('bug-delete').fire('click');
  assert.equal(page.get('delete-backdrop').hidden, false);
  assert.equal(page.get('delete-title').textContent, `Delete ${filed.ticket} permanently?`);
  assert.equal(page.active, page.get('delete-cancel'));
  assert.equal(key(page, 'Tab').defaultPrevented, true);
  assert.equal(page.active, page.get('delete-confirm'));
  key(page, 'Escape');
  assert.equal(page.get('delete-backdrop').hidden, true);
  assert.equal(deletes().length, 0);

  page.get('bug-delete').fire('click');
  page.get('delete-confirm').fire('click');
  page.get('delete-confirm').fire('click');
  await page.settle();
  assert.equal(deletes().length, 1);
  assert.equal(env.service.get(filed.ticket), null);
  assert.equal(buttonOf(page, filed.ticket), undefined);
});

test('the session menu says how the token is kept and signs out', async () => {
  const env = makeEnv();
  const page = await bugsPage(env);
  page.get('menu-button').fire('click');
  assert.equal(page.get('session-menu').hidden, false);
  assert.equal(page.active, page.get('signout'));
  assert.match(page.get('session-state').textContent, /kept for this tab only/);
  key(page, 'Escape');
  assert.equal(page.get('session-menu').hidden, true);
  assert.equal(page.active, page.get('menu-button'));
  page.get('signout').fire('click');
  assert.equal(page.get('login').hidden, false);
  assert.equal(page.store.size, 0);
  assert.equal(page.get('bug-new-count').textContent, '–');
});

test('a token the service does not accept returns to the sign-in', async () => {
  const page = await adminPage(makeEnv(), { stored: { [TOKEN_KEY]: 'wrong-token-wrong-token-wrong-1' } });
  assert.equal(page.get('dash').hidden, true);
  assert.equal(page.get('login').hidden, false);
  assert.equal(page.get('login-error').textContent, 'The token was not accepted.');
  assert.equal(page.store.size, 0);
});

test('the page offers no status, filter or action beyond these', () => {
  const ids = [...ADMIN_HTML.matchAll(/<(?:button|select|input|textarea)[^>]*\sid="([a-z-]+)"/g)].map((m) => m[1]);
  assert.deepEqual(ids, ['menu-button', 'signout', 'token', 'remember', 'tab-bugs', 'bug-version', 'bug-build', 'bug-day',
    'bug-status-filter', 'bug-feedback-filter', 'bug-refresh', 'bug-download', 'bug-copy', 'bug-close', 'bug-status', 'bug-fixed',
    'bug-message', 'bug-status-save', 'bug-delete', 'delete-cancel', 'delete-confirm']);
});
