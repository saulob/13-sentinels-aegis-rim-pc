// The database of 0.1.0 under the current service: nothing filed before may be lost, changed or rewritten.
import assert from 'node:assert/strict';
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { test } from 'node:test';

import { handlePublic } from '../src/api.js';
import { REPORT } from '../src/reports.js';
import { ReportService } from '../src/service.js';
import { sqliteStore } from '../local/host.js';
import { handlePublic as legacyPublic } from './legacy-0.1.0/api.js';
import { ReportService as LegacyService } from './legacy-0.1.0/service.js';
import { DAY, post, report } from './harness.js';

const TABLES = ['reports', 'report_tracking', 'report_quota', 'meta'];
const LEGACY_STATUSES = ['new', 'investigating', 'fixed', 'cannot_reproduce', 'duplicate', 'not_a_bug', 'closed'];
const NOW = 1_700_000_000_000;

const hostOn = (sql, clock) => ({ sql, now: () => clock.now, randomBytes: (n) => crypto.getRandomValues(new Uint8Array(n)), log() {} });
const deskOf = (service) => new Proxy({}, { get: (_, name) => async (...args) => service[name](...args) });
const TRACKING = 'ticket, receipt_hash, submitted_ms, status, status_ms, fixed_version, player_message';
// The columns 0.1.0 wrote; `whole` takes every column there is.
const dump = (store, whole = false) => Object.fromEntries(TABLES.map((t) =>
  [t, store.all(`SELECT ${t === 'report_tracking' && !whole ? TRACKING : '*'} FROM ${t} ORDER BY rowid`)]));
const columns = (store) => store.all('PRAGMA table_info(report_tracking)').map((c) => c.name);
const ask = async (handler, service, path, body, ip = '198.51.100.7') => {
  const response = await handler(post(path, body, { ip }), {}, deskOf(service));
  return { status: response.status, body: await response.json() };
};

function database(run) {
  const folder = mkdtempSync(join(tmpdir(), 'tsr-reports-'));
  const stores = [];
  const openStore = () => {
    const store = sqliteStore(join(folder, 'reports.sqlite'));
    stores.push(store);
    return store;
  };
  return Promise.resolve(run(openStore)).finally(() => {
    for (const store of stores) { try { store.close(); } catch { /* closed by the test */ } }
    rmSync(folder, { recursive: true, force: true });
  });
}

// One report of every status of 0.1.0, filed and answered by the 0.1.0 Worker itself.
async function legacyDatabase(store, clock) {
  const service = new LegacyService(hostOn(store, clock));
  const filed = [];
  for (const [i, status] of LEGACY_STATUSES.entries()) {
    clock.now += 1000;
    const { body } = await ask(legacyPublic, service, '/v1/reports', report({ description: `Report number ${i} is ${status}` }), `203.0.113.${i}`);
    if (status !== 'new') {
      clock.now += 1000;
      service.setStatus(body.ticket, { status, fixed_version: status === 'fixed' ? '0.1.1' : '', player_message: `Message about ${status}` });
    }
    filed.push({ ticket: body.ticket, receipt: body.receipt, status });
  }
  return filed;
}

test('A: an empty database starts, twice', () => database((openStore) => {
  const clock = { now: NOW };
  const store = openStore();
  new ReportService(hostOn(store, clock));
  const service = new ReportService(hostOn(store, clock));
  assert.deepEqual(service.list().reports, []);
}));

test('A: a filled 0.1.0 database keeps every row byte for byte, however often it is migrated', () => database(async (openStore) => {
  const clock = { now: NOW };
  const store = openStore();
  const filed = await legacyDatabase(store, clock);
  const before = dump(store);
  assert.equal(before.reports.length, LEGACY_STATUSES.length);
  let service;
  for (let i = 0; i < 3; i++) service = new ReportService(hostOn(store, clock));
  assert.deepEqual(dump(store), before);
  const rows = service.list().reports;
  assert.equal(rows.length, filed.length);
  for (const { ticket, status } of filed) {
    const row = rows.find((r) => r.ticket === ticket);
    assert.deepEqual([row.status, row.player_feedback], [status, '']);
    const one = service.get(ticket);
    assert.equal(one.player_message, status === 'new' ? '' : `Message about ${status}`);
    assert.ok(!('player_feedback_last' in one));
  }
  assert.deepEqual(dump(store), before, 'reading changes nothing either');
  assert.deepEqual(columns(store).slice(7), ['feedback', 'feedback_revision', 'feedback_ms', 'feedback_launcher_version', 'feedback_game_build']);
  assert.ok(store.all('SELECT * FROM report_tracking').every((r) => r.feedback === '' && r.feedback_revision === 0));
  assert.deepEqual(store.all("SELECT name FROM sqlite_master WHERE type = 'table' ORDER BY name").map((r) => r.name),
    [...TABLES].sort(), 'no table is added');
}));

test('A: every receipt of 0.1.0 still opens its report, and answers it exactly as 0.1.0 did', () => database(async (openStore) => {
  const clock = { now: NOW };
  const store = openStore();
  const filed = await legacyDatabase(store, clock);
  const reports = filed.map(({ ticket, receipt }) => ({ ticket, receipt }));
  const legacy = new LegacyService(hostOn(store, clock));
  const before = await ask(legacyPublic, legacy, '/v1/reports/status', { reports });
  const service = new ReportService(hostOn(store, clock));
  assert.deepEqual(await ask(handlePublic, service, '/v1/reports/status', { reports }), before);
  assert.equal(before.body.reports.length, filed.length);
  for (const claim of reports) {
    assert.deepEqual(await ask(handlePublic, service, '/v1/reports/read', claim, claim.ticket),
      await ask(legacyPublic, legacy, '/v1/reports/read', claim, claim.ticket));
  }
}));

test('A: a migration stopped at any statement leaves the 0.1.0 data whole and completes on the next start', async () => {
  for (const atomic of [true, false]) {
    await database(async (openStore) => {
      const clock = { now: NOW };
      const store = openStore();
      await legacyDatabase(store, clock);
      const before = dump(store);
      let statements = 0;
      new ReportService(hostOn({ ...store, transaction: undefined, run: () => { statements += 1; } }, clock));
      assert.ok(statements >= 9);
      for (let stop = 1; stop <= statements; stop++) {
        let left = stop;
        const failing = { ...store, ...(atomic ? {} : { transaction: undefined }), run: (query, ...args) => {
          if ((left -= 1) === 0) throw new Error('interrupted');
          store.run(query, ...args);
        } };
        // Without a transaction the columns already added are not added again, so a later start needs fewer statements.
        if (atomic || stop <= statements - (columns(store).length - 7)) assert.throws(() => new ReportService(hostOn(failing, clock)), /interrupted/);
        else break;
        assert.deepEqual(dump(store), before);
        if (atomic) assert.equal(columns(store).length, 7, 'nothing is half made');
      }
      assert.equal(new ReportService(hostOn(store, clock)).list().reports.length, before.reports.length);
      assert.equal(columns(store).length, 12);
    });
  }
});

test('A: a change that fails halfway changes nothing', () => database(async (openStore) => {
  const clock = { now: NOW };
  const store = openStore();
  const [{ ticket }] = await legacyDatabase(store, clock);
  const service = new ReportService(hostOn(store, clock));
  service.setStatus(ticket, { status: 'awaiting_player_test', fixed_version: '', player_message: 'Please test 0.1.1' });
  let left = 0;
  const failing = new ReportService(hostOn({ ...store, run: (query, ...args) => {
    if ((left -= 1) === 0) throw new Error('storage');
    store.run(query, ...args);
  } }, clock));
  const before = dump(store, true);
  left = 1;
  assert.throws(() => failing.setStatus(ticket, { status: 'closed', fixed_version: '', player_message: '' }), /storage/);
  for (const stop of [1, 2]) {
    left = stop;
    assert.throws(() => failing.remove(ticket), /storage/);
    assert.deepEqual(dump(store, true), before, `remove stopped at statement ${stop}`);
  }
}));

test('A: the 0.1.0 Worker still runs on the migrated database, and going forward again keeps both sides', () => database(async (openStore) => {
  const clock = { now: NOW };
  const store = openStore();
  const filed = await legacyDatabase(store, clock);
  const service = new ReportService(hostOn(store, clock));
  const [, second, third] = filed;
  service.setStatus(second.ticket, { status: 'awaiting_player_test', fixed_version: '', player_message: 'Please test' });
  const legacy = new LegacyService(hostOn(store, clock));
  assert.equal(legacy.list().reports.length, filed.length);
  clock.now += 1000;
  legacy.setStatus(third.ticket, { status: 'closed', fixed_version: '', player_message: 'Written by the earlier Worker' });
  const filedByLegacy = await ask(legacyPublic, legacy, '/v1/reports', report(), '203.0.113.99');
  assert.equal(filedByLegacy.status, 201);
  const again = new ReportService(hostOn(store, clock));
  assert.equal(again.list().reports.length, filed.length + 1);
  assert.equal(again.get(second.ticket).player_feedback, 'pending');
  assert.equal(again.get(third.ticket).player_message, 'Written by the earlier Worker');
}));

test('A: retention is unchanged, and a status that outlives its log can still be answered', () => database(async (openStore) => {
  const clock = { now: NOW };
  const store = openStore();
  const [{ ticket, receipt }] = await legacyDatabase(store, clock);
  const service = new ReportService(hostOn(store, clock));
  const { status_updated_at: revision } = service.setStatus(ticket, { status: 'awaiting_player_test', fixed_version: '', player_message: 'Test it' });
  clock.now += REPORT.keptDays * DAY + 1000;
  assert.deepEqual(service.list().reports, []);
  const answer = await ask(handlePublic, service, '/v1/reports/feedback', { ticket, receipt, revision, result: 'fixed', launcher_version: '0.2.0', game_build: '' });
  assert.equal(answer.status, 200);
  clock.now += (REPORT.statusKeptDays - REPORT.keptDays) * DAY;
  service.list();
  assert.deepEqual(store.all('SELECT * FROM report_tracking'), []);
}));
