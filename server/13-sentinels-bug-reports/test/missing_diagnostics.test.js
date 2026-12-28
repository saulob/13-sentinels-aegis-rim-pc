// Whole reports with a build map through the service, and the defects each rule is there for: scenarios 338 to 340, 362, 363
// and 365 of BugReports04. The measurements at the end are of this computer; they say nothing about Cloudflare's limits.
import assert from 'node:assert/strict';
import { test } from 'node:test';

import { handlePublic } from '../src/api.js';
import { REPORT, readReport } from '../src/reports.js';
import { adminPage, adminRequest, open } from './dom.js';
import { TOKEN, makeEnv, post, report, submit } from './harness.js';
import { handlePublic as legacyPublic } from './legacy-0.1.0/api.js';
import { withService } from './service_copy.js';

const KIB = 1024;
const AUTH = { headers: { Authorization: `Bearer ${TOKEN}` } };
const bytesOf = (text) => new TextEncoder().encode(text).length;

// A diagnosis of about `bytes`, whose last place, hash, relation and check are not repeated anywhere.
function diagnosis(bytes) {
  const lines = ['Installation attempt 1 of this session', 'Unsupported build diagnostics (13S):', 'Build map, schema 2, port 0.2.0:'];
  const end = ['  point Cheats / last place: UNIQUE, expected 1, found 1, at 0xabcdef; found by relation to Meta-Skill readiness',
    `  file libc.prx: SHA-256 ${'9f'.repeat(32)}`, '  validator on the last sites: accepts them', '  evidence: complete', '十三機兵防衛圏 instalação', ''];
  let used = bytesOf([...lines, ...end].join('\n'));
  for (let i = 0; ; i += 1) {
    const line = `  point Cheats / place ${i}: UNIQUE, expected 1, found 1, at 0x${(4096 + i).toString(16)}; hangs on place ${i >> 1}`;
    if (used + line.length + 1 > bytes) break;
    lines.push(line);
    used += line.length + 1;
  }
  return [...lines, ...end].join('\n');
}
const LARGE = diagnosis(REPORT.logBytes);

async function filed(service, log = LARGE) {
  const env = service.makeEnv();
  const { response, body } = await service.submit(env, { log_text: log });
  assert.equal(response.status, 201, JSON.stringify(body));
  return { env, ...body };
}

async function downloaded(service, { env, ticket }) {
  const page = await service.adminPage(env);
  await service.open(page, ticket);
  page.get('bug-download').fire('click');
  await page.settle();
  const answer = await service.adminRequest(env, page.requests.at(-1).path, AUTH);
  return answer.text();
}
async function copied(service, { env, ticket }) {
  const texts = [];
  const page = await service.adminPage(env, { navigator: { clipboard: { writeText: async (text) => { texts.push(text); } } } });
  await service.open(page, ticket);
  page.get('bug-copy').fire('click');
  await page.settle();
  return texts;
}
const here = { makeEnv, submit, adminPage, adminRequest, open };

test('338: Download log is what is stored', async () => {
  const one = await filed(here);
  const stored = one.env.service.get(one.ticket).log_text;
  assert.equal(stored, LARGE);
  assert.equal(await downloaded(here, one), stored);
});

test('339: Copy log is what is stored', async () => {
  const one = await filed(here);
  assert.deepEqual(await copied(here, one), [one.env.service.get(one.ticket).log_text]);
});

const legacyBody = () => report({ log_text: diagnosis(64 * KIB), log_clipped: 'yes' });

test('340: a report of launcher 0.1.0', async () => {
  const env = makeEnv();
  const answer = await handlePublic(post('/v1/reports', legacyBody()), {}, env.desk);
  assert.equal(answer.status, 201);
  const { ticket, receipt } = await answer.json();
  const read = await handlePublic(post('/v1/reports/read', { ticket, receipt }), {}, env.desk);
  assert.equal((await read.json()).report.log_text, legacyBody().log_text);
  const status = await legacyPublic(post('/v1/reports/status', { reports: [{ ticket, receipt }] }), {}, env.desk);
  assert.equal((await status.json()).reports[0].status, 'new');
});

function detects(name, edit, rule) {
  test(name, async () => {
    assert.equal(await withService(null, rule), true, 'the rule holds with the service as it is');
    assert.equal(await withService(edit, rule), false, 'the rule fails with the defect');
  });
}

detects('362: an incomplete download', ['admin.js', 'reply(report.log_text, 200', "reply(report.log_text.slice(0, report.log_text.lastIndexOf('  evidence: ')), 200"],
  async (service) => (await downloaded(service, await filed(service))) === LARGE);

detects('363: an incomplete copy', ['admin_page.js', 'writeText(bugLogText)', "writeText(bugLogText.replace(/  file .*\\n/, ''))"],
  async (service) => (await copied(service, await filed(service)))[0] === LARGE);

detects('365: a report of launcher 0.1.0 refused', ['reports.js', 'export function readReport(body) {', "export function readReport(body) {\n  if (body.log_clipped === 'yes') return { code: 'bad_request', detail: 'log_clipped' };"],
  async (service) => {
    const env = service.makeEnv();
    return (await service.handlePublic(service.post('/v1/reports', legacyBody()), {}, env.desk)).status === 201;
  });

test('a log is measured in bytes, whatever its letters', () => {
  const takes = (log) => readReport(report({ log_text: log })).code ?? 'ok';
  for (const letter of ['a', 'ã', '十', '🎮']) {
    const fits = letter.repeat(Math.floor(REPORT.logBytes / bytesOf(letter)));
    assert.equal(takes(fits), 'ok');
    assert.equal(takes(`${fits}${letter}`), 'too_large');
  }
  for (const [log, code] of [['a\rb', 'bad_request'], [' \n\t', 'bad_request'], ['', 'bad_request'], ['\u0085', 'bad_request']]) assert.equal(takes(log), code);
});

test('a request cut inside a letter, in any pieces, is refused or read right', async () => {
  const bytes = new TextEncoder().encode(JSON.stringify(report({ log_text: '十三機兵🎮\n' })));
  const send = (parts) => {
    const env = makeEnv();
    const body = new ReadableStream({ start(controller) { for (const part of parts) controller.enqueue(part); controller.close(); } });
    return handlePublic(new Request('https://reports.example/v1/reports', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body, duplex: 'half' }), {}, env.desk);
  };
  const letter = bytes.indexOf(0xE5) + 1;
  assert.equal((await send([bytes.subarray(0, letter), bytes.subarray(letter)])).status, 201);
  assert.equal((await send([bytes.subarray(0, letter)])).status, 400);
  assert.equal((await send([bytes.subarray(0, letter), new Uint8Array([0x22])])).status, 400);
});

test('local measurement: 64, 128, 256 and 512 KiB', async (t) => {
  const rounds = 15;
  const median = (times) => times.sort((a, b) => a - b)[rounds >> 1];
  const timed = async (work) => {
    const times = [];
    for (let i = 0; i < rounds; i += 1) {
      const from = performance.now();
      await work(i);
      times.push(performance.now() - from);
    }
    return median(times);
  };
  for (const size of [64, 128, 256, 512]) {
    const body = report({ log_text: diagnosis(size * KIB) });
    const raw = JSON.stringify(body);
    const env = makeEnv();
    const claims = [];
    const check = await timed(() => assert.ok(readReport(JSON.parse(raw)).report));
    const store = await timed((i) => {
      env.advance(3_600_000);
      claims.push(env.service.submit(body, `198.51.100.${i}`));
    });
    const list = await timed(() => env.service.list());
    const read = await timed(() => JSON.stringify(env.service.get(claims[0].ticket)).length);
    assert.equal(env.service.get(claims[0].ticket).log_text, body.log_text);
    t.diagnostic(`${size} KiB on this computer: parse and check ${check.toFixed(2)} ms, store ${store.toFixed(2)} ms, list ${list.toFixed(2)} ms, read ${read.toFixed(2)} ms`);
  }
});
