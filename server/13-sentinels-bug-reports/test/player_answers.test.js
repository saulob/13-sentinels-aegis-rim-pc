// The service's own answers as the launcher receives them, from this service and from the one of 0.1.0. The launcher's
// tests read the same file, so neither side can drift. TSR_WRITE_ANSWERS=1 writes it again.
import assert from 'node:assert/strict';
import { readFileSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';

import { handlePublic } from '../src/api.js';
import { AWAITING_TEST, readStatusChange } from '../src/reports.js';
import { makeEnv, post, submit } from './harness.js';
import { handlePublic as legacyPublic } from './legacy-0.1.0/api.js';

const FILE = join(import.meta.dirname, 'fixtures', 'player_answers.json');
const TICKET = '13S-ABCDEF';
const INSTRUCTIONS = 'Install 0.2.0, load the save\nand tell me \u2014 did it freeze? \u65e5\u672c';

async function answers() {
  const out = {};
  const env = makeEnv();
  const { body: owned } = await submit(env);
  const claim = { ticket: owned.ticket, receipt: owned.receipt };
  const keep = async (name, path, body, handler = handlePublic) => {
    const response = await handler(post(path, body, { ip: '203.0.113.80' }), {}, env.desk);
    env.advance(60_000);
    out[name] = { status: response.status, body: (await response.text()).replaceAll(owned.ticket, TICKET) };
  };
  const set = (change) => env.service.setStatus(owned.ticket, readStatusChange(change).change).status_updated_at;
  const status = (name, handler) => keep(name, '/v1/reports/status', { reports: [claim] }, handler);
  const answer = (name, revision, result, from = claim, handler) => keep(name, '/v1/reports/feedback',
    { ...from, revision, result, launcher_version: '0.2.0', game_build: 'CUSA19610 1.02 USA' }, handler);

  set({ status: 'investigating', player_message: 'Looking into it.' });
  await status('investigating');
  await status('investigating_0_1_0', legacyPublic);
  env.advance(1000);
  const first = set({ status: AWAITING_TEST, player_message: INSTRUCTIONS });
  await status('awaiting');
  await answer('saved', first, 'not_fixed');
  await answer('saved_again', first, 'not_fixed');
  await answer('already_answered', first, 'fixed');
  await status('awaiting_answered');
  const second = set({ status: AWAITING_TEST, player_message: 'Please try 0.2.1.' });
  await answer('stale', first, 'fixed');
  await status('awaiting_again');
  await answer('unsupported_0_1_0', second, 'fixed', claim, legacyPublic);
  set({ status: 'fixed', fixed_version: '0.2.1', player_message: 'Fixed.' });
  await status('fixed');
  env.service.remove(owned.ticket);
  await answer('gone', second, 'fixed');
  await status('removed');
  return { first_revision: first, second_revision: second, answers: out };
}

test('C: the recorded answers the launcher is tested with are the ones the service gives', async () => {
  const now = await answers();
  if (process.env.TSR_WRITE_ANSWERS) writeFileSync(FILE, `${JSON.stringify(now, null, 2)}\n`);
  assert.deepEqual(now, JSON.parse(readFileSync(FILE, 'utf8')));
});
