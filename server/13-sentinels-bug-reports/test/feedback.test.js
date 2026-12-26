// Awaiting player test and the player's answer.
import assert from 'node:assert/strict';
import { test } from 'node:test';

import { handlePublic } from '../src/api.js';
import { PROTECTION } from '../src/limits.js';
import { AWAITING_TEST, readStatusChange } from '../src/reports.js';
import { makeEnv, post, submit } from './harness.js';

const LEGACY_STATUSES = ['new', 'investigating', 'fixed', 'cannot_reproduce', 'duplicate', 'not_a_bug', 'closed'];

async function filed(env, ip = '203.0.113.50') {
  const { body } = await submit(env, {}, { ip });
  env.advance(1000);
  return { ticket: body.ticket, receipt: body.receipt };
}
const ask = (env, ticket, message = 'Please try 0.1.1 and tell me') =>
  env.service.setStatus(ticket, readStatusChange({ status: AWAITING_TEST, player_message: message }).change).status_updated_at;
async function call(env, path, body, options = {}, apiEnv = {}) {
  const response = await handlePublic(post(path, body, options), apiEnv, env.desk);
  return { status: response.status, body: await response.json() };
}
const answer = (env, owned, revision, result, extra = {}, options = {}) => call(env, '/v1/reports/feedback',
  { ...owned, revision, result, launcher_version: '0.2.0', game_build: 'USA 1.02', ...extra }, options);
const lookup = async (env, ...owned) => (await call(env, '/v1/reports/status', { reports: owned }, { ip: '203.0.113.60' })).body.reports;

test('C: a test request reaches 0.1.0 as investigating and a newer launcher as awaiting, with its instructions', async () => {
  const env = makeEnv();
  const owned = await filed(env);
  const revision = ask(env, owned.ticket);
  assert.deepEqual(await lookup(env, owned), [{ ticket: owned.ticket, status: 'investigating', current_status: AWAITING_TEST,
    test_feedback: 'pending', status_updated_at: revision, player_message: 'Please try 0.1.1 and tell me' }]);
  for (const status of LEGACY_STATUSES) {
    env.service.setStatus(owned.ticket, { status, fixed_version: '', player_message: '' });
    const [seen] = await lookup(env, owned);
    assert.deepEqual(Object.keys(seen).sort(), ['status', 'status_updated_at', 'ticket']);
    assert.equal(seen.status, status);
  }
});

test('C: an accepted answer keeps its time, launcher and build, and never changes the status', async () => {
  for (const result of ['fixed', 'not_fixed']) {
    const env = makeEnv();
    const owned = await filed(env);
    const revision = ask(env, owned.ticket);
    env.advance(5000);
    const saved = await answer(env, owned, revision, result);
    assert.deepEqual(saved, { status: 200, body: { ticket: owned.ticket, revision, test_feedback: result, test_feedback_at: env.clock.now } });
    const report = env.service.get(owned.ticket);
    assert.deepEqual([report.status, report.status_updated_at, report.player_feedback], [AWAITING_TEST, revision, result]);
    assert.deepEqual(report.player_feedback_last, { result, revision, current: true, at: env.clock.now,
      launcher_version: '0.2.0', game_build: 'USA 1.02' });
    const [row] = env.service.list().reports;
    assert.deepEqual([row.status, row.player_feedback], [AWAITING_TEST, result]);
    const [seen] = await lookup(env, owned);
    assert.deepEqual([seen.test_feedback, seen.test_feedback_at], [result, env.clock.now]);
  }
});

test('C: the same answer again is a safe retry, a different one is refused with what is stored', async () => {
  const env = makeEnv();
  const owned = await filed(env);
  const revision = ask(env, owned.ticket);
  const first = await answer(env, owned, revision, 'not_fixed');
  env.advance(60_000);
  assert.deepEqual(await answer(env, owned, revision, 'not_fixed', { launcher_version: '0.3.0' }), first, 'a lost reply is recovered by asking again');
  const other = await answer(env, owned, revision, 'fixed');
  assert.equal(other.status, 409);
  assert.deepEqual(other.body, { error: 'already_answered', ...first.body });
  assert.equal(env.service.get(owned.ticket).player_feedback_last.launcher_version, '0.2.0');
});

test('C: simultaneous answers leave exactly one stored', async () => {
  const env = makeEnv();
  const owned = await filed(env);
  const revision = ask(env, owned.ticket);
  const all = await Promise.all(['fixed', 'not_fixed', 'fixed', 'not_fixed'].map((result) => answer(env, owned, revision, result)));
  const stored = env.service.get(owned.ticket).player_feedback;
  assert.deepEqual(all.map((a) => a.status).sort(), [200, 200, 409, 409]);
  assert.ok(all.every((a) => a.body.test_feedback === stored));
  assert.equal(env.rows('report_tracking')[0].feedback, stored);
});

test('C: changed instructions are a new request; an answer to the earlier one is stale and stays identified', async () => {
  const env = makeEnv();
  const owned = await filed(env);
  const first = ask(env, owned.ticket, 'Try the first fix');
  await answer(env, owned, first, 'not_fixed');
  const second = ask(env, owned.ticket, 'Try the second fix');
  assert.ok(second > first);
  assert.equal(env.service.get(owned.ticket).player_feedback, 'pending');
  for (const revision of [first, second + 1]) {
    assert.deepEqual(await answer(env, owned, revision, 'fixed'), { status: 409, body: { error: 'stale_request' } });
  }
  const earlier = env.service.get(owned.ticket).player_feedback_last;
  assert.deepEqual([earlier.result, earlier.revision, earlier.current], ['not_fixed', first, false]);
  assert.equal((await answer(env, owned, second, 'fixed')).status, 200);
  const last = env.service.get(owned.ticket).player_feedback_last;
  assert.deepEqual([last.result, last.revision, last.current], ['fixed', second, true]);
});

test('C: a save without a change makes no request, and saves in one millisecond get their own revisions', async () => {
  const env = makeEnv();
  const owned = await filed(env);
  const revisions = ['one', 'two', 'three'].map((text) => ask(env, owned.ticket, text));
  assert.ok(revisions[0] < revisions[1] && revisions[1] < revisions[2]);
  await answer(env, owned, revisions[2], 'fixed');
  env.advance(5000);
  assert.equal(ask(env, owned.ticket, 'three'), revisions[2]);
  assert.equal(ask(env, owned.ticket, '  three  '), revisions[2]);
  assert.equal(env.service.get(owned.ticket).player_feedback, 'fixed');
});

test('C: a clock that goes back never reuses a revision', async () => {
  const env = makeEnv();
  const owned = await filed(env);
  const first = ask(env, owned.ticket, 'one');
  env.advance(-3_600_000);
  assert.ok(ask(env, owned.ticket, 'two') > first);
});

test('C: no request is open once the developer moves on, and only the developer marks Fixed', async () => {
  const env = makeEnv();
  const owned = await filed(env);
  const revision = ask(env, owned.ticket);
  await answer(env, owned, revision, 'fixed');
  assert.equal(env.service.get(owned.ticket).status, AWAITING_TEST);
  const closed = env.service.setStatus(owned.ticket, { status: 'fixed', fixed_version: '0.1.1', player_message: 'Thanks' });
  assert.equal(closed.player_feedback, '');
  assert.equal(closed.player_feedback_last.result, 'fixed', 'the earlier answer stays visible to the developer');
  assert.equal((await answer(env, owned, closed.status_updated_at, 'fixed')).status, 409);
  assert.equal((await answer(env, owned, revision, 'fixed')).status, 409);
});

test('C: only the receipt opens an answer; a wrong one and an unknown report look the same', async () => {
  const env = makeEnv();
  const owned = await filed(env);
  const revision = ask(env, owned.ticket);
  const other = await filed(env, '203.0.113.51');
  const wrong = await answer(env, { ticket: owned.ticket, receipt: other.receipt }, revision, 'fixed');
  const unknown = await answer(env, { ticket: '13S-ZZZZZZ', receipt: owned.receipt }, revision, 'fixed');
  assert.deepEqual(wrong, { status: 404, body: { error: 'not_found', detail: 'report' } });
  assert.deepEqual(unknown, wrong);
  assert.equal(env.service.get(owned.ticket).player_feedback, 'pending');
  assert.equal(env.service.get(other.ticket).player_feedback, '');
  env.service.remove(owned.ticket);
  assert.deepEqual(await answer(env, owned, revision, 'fixed'), wrong, 'a deleted report as well');
});

test('C: every wrong field is named, never its value, and no field beyond the six is taken', async () => {
  const env = makeEnv();
  const owned = await filed(env);
  const revision = ask(env, owned.ticket);
  const good = { ...owned, revision, result: 'fixed', launcher_version: '0.2.0', game_build: '' };
  const without = (field) => Object.fromEntries(Object.entries(good).filter(([key]) => key !== field));
  const cases = [[without('ticket'), 'receipt'], [without('receipt'), 'receipt'], [{ ...good, receipt: 'zz' }, 'receipt'],
    [without('revision'), 'revision'], [{ ...good, revision: String(revision) }, 'revision'], [{ ...good, revision: 0 }, 'revision'],
    [{ ...good, revision: 1.5 }, 'revision'], [{ ...good, revision: -1 }, 'revision'], [{ ...good, result: 'FIXED' }, 'result'],
    [without('result'), 'result'], [{ ...good, comment: 'free text' }, 'fields'], [{ ...good, log_text: 'a log' }, 'fields'],
    [{ ...good, launcher_version: '<b>' }, 'launcher_version'], [without('launcher_version'), 'launcher_version'],
    [{ ...good, game_build: 'a\nb' }, 'game_build'], [without('game_build'), 'game_build'], [[good], 'body'], [null, 'body']];
  for (const [i, [body, detail]] of cases.entries()) {
    const refused = await call(env, '/v1/reports/feedback', body, { ip: `198.51.100.${i}` });
    assert.deepEqual(refused, { status: 400, body: { error: 'bad_request', detail } });
  }
  assert.equal((await answer(env, owned, revision, 'fixed', { game_build: 'x'.repeat(65) }, { ip: '198.51.100.90' })).status, 413);
  assert.equal((await call(env, '/v1/reports/feedback', good, { ip: '198.51.100.91', raw: ' '.repeat(1025) })).status, 413);
  assert.equal(env.service.get(owned.ticket).player_feedback, 'pending');
});

test('F: answers have a budget of their own, which neither uses nor needs the one for reports', async () => {
  const env = makeEnv();
  const ip = '203.0.113.77';
  const owned = await filed(env, ip);
  const revision = ask(env, owned.ticket);
  const quota = env.rows('report_quota').length;
  const codes = [];
  for (let i = 0; i <= PROTECTION.feedbackAddress.burst; i++) codes.push((await answer(env, owned, revision, 'fixed', {}, { ip })).status);
  assert.deepEqual([codes.filter((c) => c === 200).length, codes.at(-1)], [PROTECTION.feedbackAddress.burst, 429]);
  assert.equal(env.rows('report_quota').length, quota);
  assert.equal((await submit(env, {}, { ip })).response.status, 201);
  const keys = [];
  const limiter = { REPORT_LIMITER: { limit: async ({ key }) => { keys.push(key); return { success: true }; } } };
  await call(env, '/v1/reports/feedback', {}, { ip }, limiter);
  await call(env, '/v1/reports/status', {}, { ip }, limiter);
  assert.deepEqual(keys, [`feedback:${ip}`, `report:${ip}`]);
});

test('F: an answer stores no address and no receipt in the clear', async () => {
  const env = makeEnv();
  const owned = await filed(env);
  await answer(env, owned, ask(env, owned.ticket), 'fixed', {}, { ip: '203.0.113.123' });
  assert.ok(!env.everything().includes(owned.receipt) && !env.everything().includes('203.0.113.123'));
  assert.ok(!env.logs.join('\n').includes(owned.receipt));
});
