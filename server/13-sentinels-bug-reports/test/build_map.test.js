// The service's half of the build map: what a launcher sends comes back whole in the dashboard. Everything is in memory.
import assert from 'node:assert/strict';
import { test } from 'node:test';

import { adminPage, adminRequest, open } from './dom.js';
import { TOKEN, fixture, makeEnv, submit } from './harness.js';

const KIB = 1024;
const BEGIN = 'Unsupported 13 Sentinels: Aegis Rim build diagnostics begin';
const END = 'Unsupported 13 Sentinels: Aegis Rim build diagnostics end';

// A report of the launcher's form, as large as the launcher makes one.
function mapReport(bytes) {
  const head = `Installation refused: made up\n${BEGIN}\nBuild map, schema 2, port 0.1.0:\n  references: A=CUSA19610-1.00 B=CUSA19610-1.01\n`;
  const tail = `  feature 1 Skip Intro: UNIQUE\n  evidence: complete\n  result: not supported; canonical match not proven\n${END}\n`;
  let places = '';
  for (let i = 0; ; i += 1) {
    const offset = (0x1000 + i * 0x40).toString(16);
    const line = `  point Cheats / place ${i}: UNIQUE, expected 1, found 1, at 0x${offset}, length 5, from A-0x120 B+0x${offset}\n`;
    if (head.length + places.length + line.length + tail.length > bytes) return head + places + tail;
    places += line;
  }
}

async function shown(log) {
  const env = makeEnv();
  const { response, body } = await submit(env, { log_text: log });
  assert.equal(response.status, 201);
  const copied = [];
  const page = await adminPage(env, { navigator: { clipboard: { writeText: async (text) => { copied.push(text); } } } });
  await open(page, body.ticket);
  return { env, ticket: body.ticket, page, copied };
}

test('246: a build map of the largest size is received and stored whole', async () => {
  const log = mapReport(512 * KIB);
  assert.ok(log.length > 511 * KIB);
  const { env, ticket } = await shown(log);
  assert.equal(env.service.get(ticket).log_text, log);
});

test('247: Download log gives the whole build map', async () => {
  const log = mapReport(500 * KIB);
  const { env, ticket, page } = await shown(log);
  page.get('bug-download').fire('click');
  await page.settle();
  assert.equal(page.links.length, 1);
  assert.ok(page.links[0].download.startsWith(ticket));
  const answer = await adminRequest(env, page.requests.at(-1).path, { headers: { Authorization: `Bearer ${TOKEN}` } });
  assert.equal(await answer.text(), log);
});

test('248: Copy log gives the whole build map', async () => {
  const log = mapReport(500 * KIB);
  const { page, copied } = await shown(log);
  page.get('bug-copy').fire('click');
  await page.settle();
  assert.deepEqual(copied, [log]);
  assert.equal(page.get('bug-log').textContent, log);
});

test('249: a report without a build map is taken and shown as before', async () => {
  const old = fixture();
  const { env, ticket, page } = await shown(old.log_text);
  assert.equal(env.service.get(ticket).log_text, old.log_text);
  assert.equal(page.get('bug-log').textContent, old.log_text);
});
