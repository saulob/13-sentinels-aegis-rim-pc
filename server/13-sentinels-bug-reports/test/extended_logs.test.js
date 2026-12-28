// The service's half of long logs: 512 KiB received, stored, asked for, copied and downloaded whole, beside launchers and
// reports of 0.1.0. Everything is in memory.
import assert from 'node:assert/strict';
import { test } from 'node:test';

import { handlePublic } from '../src/api.js';
import { REPORT } from '../src/reports.js';
import { ReportService } from '../src/service.js';
import { sqliteStore } from '../local/host.js';
import { adminPage, adminRequest, open } from './dom.js';
import { DAY, HOUR, TOKEN, fixture, makeEnv, post, report, submit } from './harness.js';
import { handlePublic as legacyPublic } from './legacy-0.1.0/api.js';
import { ReportService as LegacyService } from './legacy-0.1.0/service.js';

const KIB = 1024;
const AUTH = { headers: { Authorization: `Bearer ${TOKEN}` } };
const bytesOf = (text) => new TextEncoder().encode(text).length;

// Exactly `bytes` of UTF-8 with what JSON has to escape and letters of several bytes.
function longLog(bytes = REPORT.logBytes) {
  const lines = [];
  let used = 0;
  for (let i = 0; used < bytes - 200; i += 1) {
    const line = `line ${i} "quoted" back\\slash\ttab 十三機兵防衛圏 설치 instalação\n`;
    lines.push(line);
    used += bytesOf(line);
  }
  return `${lines.join('')}${'x'.repeat(bytes - used - 1)}\n`;
}

async function filed(env = makeEnv(), extra = {}, options = {}) {
  const log = extra.log_text ?? longLog();
  const { response, body } = await submit(env, { log_text: log, ...extra }, options);
  assert.equal(response.status, 201, JSON.stringify(body));
  return { env, log, ...body };
}
const ask = async (env, path, body, handler = handlePublic) => {
  const response = await handler(post(path, body), {}, env.desk);
  return { status: response.status, body: await response.json() };
};
const read = (env, { ticket, receipt }) => ask(env, '/v1/reports/read', { ticket, receipt });
const admin = (env, path, init = {}) => adminRequest(env, `/admin/api/reports${path}`, { ...AUTH, ...init, headers: { ...AUTH.headers, ...init.headers } });

async function dashboard(env, ticket) {
  const copied = [];
  const page = await adminPage(env, { navigator: { clipboard: { writeText: async (text) => { copied.push(text); } } } });
  await open(page, ticket);
  return { page, copied };
}

test('403: 512 KiB are stored whole, one byte more is refused', async () => {
  assert.equal(REPORT.logBytes, 512 * KIB);
  assert.equal(REPORT.bodyBytes, 4096 * KIB);
  const { env, ticket, log } = await filed();
  assert.equal(bytesOf(log), 512 * KIB);
  assert.equal(env.service.get(ticket).log_text, log);
  assert.equal(env.rows('reports').length, 1);
  const over = await submit(env, { log_text: `${log}a` });
  assert.equal(over.response.status, 413);
  assert.deepEqual(over.body, { error: 'too_large', detail: 'log_text' });
  assert.equal(env.rows('reports').length, 1);
});

test('404: the owner gets the whole report back, larger than 256 KiB of JSON', async () => {
  const { env, log, ...claim } = await filed();
  const response = await handlePublic(post('/v1/reports/read', { ticket: claim.ticket, receipt: claim.receipt }), {}, env.desk);
  const text = await response.text();
  assert.ok(bytesOf(text) > 256 * KIB && bytesOf(text) <= 4096 * KIB);
  assert.equal(JSON.parse(text).report.log_text, log);
});

test('405: Copy log gives the whole log', async () => {
  const { env, ticket, log } = await filed();
  const { page, copied } = await dashboard(env, ticket);
  assert.equal(page.get('bug-log').textContent, log);
  page.get('bug-copy').fire('click');
  await page.settle();
  assert.deepEqual(copied, [log]);
});

test('406: Download log gives the whole log', async () => {
  const { env, ticket, log } = await filed();
  const { page } = await dashboard(env, ticket);
  page.get('bug-download').fire('click');
  await page.settle();
  assert.equal(page.links.length, 1);
  const answer = await adminRequest(env, page.requests.at(-1).path, AUTH);
  assert.equal(await answer.text(), log);
});

test('409: launcher 0.1.0 with this service', async () => {
  const env = makeEnv();
  const { ticket, receipt } = await filed(env, { log_text: longLog(64 * KIB), log_clipped: 'yes' });
  const status = await ask(env, '/v1/reports/status', { reports: [{ ticket, receipt }] });
  assert.equal(status.status, 200);
  assert.equal(status.body.reports[0].status, 'new');
  assert.equal((await read(env, { ticket, receipt })).body.report.log_text, longLog(64 * KIB));
});

test('410, the service of before: it answers 413 to a long log and stores nothing', async () => {
  const store = sqliteStore();
  const service = new LegacyService({ sql: store, now: () => 1_700_000_000_000, randomBytes: (n) => crypto.getRandomValues(new Uint8Array(n)), log() {} });
  const env = { desk: { submit: async (...args) => service.submit(...args) } };
  for (const bytes of [64 * KIB + 1, 512 * KIB]) {
    const answer = await ask(env, '/v1/reports', report({ log_text: longLog(bytes) }), legacyPublic);
    assert.equal(answer.status, 413);
    assert.equal(answer.body.error, 'too_large');
  }
  assert.equal(store.all('SELECT ticket FROM reports').length, 0);
});

// Filed by the 0.1.0 Worker, then opened by this one.
async function historical(run) {
  const clock = { now: 1_700_000_000_000 };
  const store = sqliteStore();
  const host = { sql: store, now: () => clock.now, randomBytes: (n) => crypto.getRandomValues(new Uint8Array(n)), log() {} };
  const deskOf = (service) => new Proxy({}, { get: (_, name) => async (...args) => service[name](...args) });
  const body = report({ log_text: longLog(64 * KIB), log_clipped: 'yes' });
  const old = await ask({ desk: deskOf(new LegacyService(host)) }, '/v1/reports', body, legacyPublic);
  assert.equal(old.status, 201);
  clock.now += 1000;
  const service = new ReportService(host);
  await run({ env: { service, store, desk: deskOf(service) }, body, claim: { ticket: old.body.ticket, receipt: old.body.receipt } });
}

test('411: a report of before stays as it was, beside a long one', async () => {
  await historical(async ({ env, body, claim }) => {
    const before = env.store.all('SELECT * FROM reports');
    const long = await filed(env);
    assert.deepEqual(env.store.all('SELECT * FROM reports WHERE ticket = ?', claim.ticket), before);
    assert.equal((await read(env, claim)).body.report.log_text, body.log_text);
    assert.equal((await read(env, long)).body.report.log_text, long.log);
  });
});

test('412: receipts of before and of long reports open their own report only', async () => {
  await historical(async ({ env, claim }) => {
    const long = await filed(env);
    assert.equal((await read(env, claim)).status, 200);
    assert.equal((await read(env, { ticket: long.ticket, receipt: claim.receipt })).status, 404);
    assert.equal((await read(env, { ticket: claim.ticket, receipt: long.receipt })).status, 404);
  });
});

test('413: a test request and the answer to it, with a long report', async () => {
  const { env, ticket, receipt, log } = await filed();
  const save = await admin(env, `/${ticket}/status`, { method: 'POST', body: JSON.stringify({ status: 'awaiting_player_test', player_message: 'Please try 0.2.0.' }) });
  assert.equal(save.status, 200);
  const [state] = (await ask(env, '/v1/reports/status', { reports: [{ ticket, receipt }] })).body.reports;
  assert.equal(state.current_status, 'awaiting_player_test');
  assert.equal(state.player_message, 'Please try 0.2.0.');
  const answer = await ask(env, '/v1/reports/feedback',
    { ticket, receipt, revision: state.status_updated_at, result: 'fixed', launcher_version: '0.2.0', game_build: '' });
  assert.equal(answer.status, 200);
  assert.equal(answer.body.test_feedback, 'fixed');
  assert.equal(env.service.get(ticket).log_text, log);
});

test('414: a status change leaves the log alone, and small requests keep their small limits', async () => {
  const { env, ticket, receipt, log } = await filed();
  const save = await admin(env, `/${ticket}/status`, { method: 'POST', body: JSON.stringify({ status: 'fixed', fixed_version: '0.2.0' }) });
  assert.equal((await save.json()).status, 'fixed');
  assert.equal(env.service.get(ticket).log_text, log);
  const padding = ' '.repeat(16 * KIB);
  for (const path of ['/v1/reports/status', '/v1/reports/read', '/v1/reports/feedback']) {
    const refused = await handlePublic(post(path, null, { raw: JSON.stringify({ ticket, receipt }) + padding }), {}, env.desk);
    assert.equal(refused.status, 413, path);
  }
  const large = await admin(env, `/${ticket}/status`, { method: 'POST', body: JSON.stringify({ status: 'fixed' }) + padding });
  assert.equal(large.status, 413);
});

test('415: a long report is deleted with everything about it', async () => {
  const { env, ticket, receipt } = await filed();
  assert.equal((await admin(env, `/${ticket}`, { method: 'DELETE' })).status, 200);
  assert.equal(env.rows('reports').length + env.rows('report_tracking').length, 0);
  assert.equal((await read(env, { ticket, receipt })).status, 404);
  assert.ok(!env.everything().includes('back\\\\slash'));
});

// Straight to the desk: the limits on how often an address may send are not what is tested.
function fill(env, count, log) {
  const tickets = [];
  for (let i = 0; i < count; i += 1) {
    env.advance(HOUR);
    const answer = env.service.submit({ ...fixture(), log_text: log }, `198.51.100.${i % 250}`);
    assert.equal(answer.code, 'ok');
    tickets.push(answer.ticket);
  }
  return tickets;
}

test('416: the newest 500 reports are kept, whatever their size', () => {
  const env = makeEnv();
  const old = fill(env, 2, longLog());
  const small = fill(env, REPORT.kept - 2, 'a line\n');
  const [last] = fill(env, 1, longLog());
  assert.equal(REPORT.kept, 500);
  assert.equal(env.rows('reports').length, 500);
  assert.equal(env.service.get(old[0]), null);
  assert.equal(env.service.get(old[1]).log_text, longLog());
  assert.ok(env.service.get(small[0]) && env.service.get(last));
});

test('417: a long report leaves after 180 days', async () => {
  const { env, ticket } = await filed();
  assert.equal(REPORT.keptDays, 180);
  env.advance(180 * DAY - 1);
  assert.equal(env.service.list().reports.length, 1);
  env.advance(1);
  assert.equal(env.service.list().reports.length, 0);
  assert.equal(env.service.get(ticket), null);
});

test('418: the list asks the database for no log and does not grow with one', async () => {
  const size = async (log) => {
    const env = makeEnv();
    const queries = [];
    const { all } = env.store;
    env.store.all = (query, ...args) => { queries.push(query); return all(query, ...args); };
    fill(env, 20, log);
    queries.length = 0;
    const text = await (await admin(env, '')).text();
    assert.equal(JSON.parse(text).reports.length, 20);
    assert.ok(queries.some((query) => /FROM reports/.test(query)));
    for (const query of queries) assert.ok(!/log_text|\*/.test(query), query);
    return text.length;
  };
  assert.ok(Math.abs(await size(longLog()) - await size('a line\n')) < 200);
});
