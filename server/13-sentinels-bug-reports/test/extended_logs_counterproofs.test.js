// Every rule of the service about long logs against the defect it is there for: it holds with the service as it is, and fails
// with a copy of the same source in which one place is changed. The copies live in a temporary folder.
import assert from 'node:assert/strict';
import { test } from 'node:test';

import { withService } from './service_copy.js';

const LOG = Array.from({ length: 9000 }, (_, i) => `line ${i} "quoted" back\\slash 十三機兵防衛圏\n`).join('');

function detects(name, edit, rule) {
  test(name, async () => {
    assert.equal(await withService(null, rule), true, 'the rule holds with the service as it is');
    assert.equal(await withService(edit, rule), false, 'the rule fails with the defect');
  });
}

const file = async (service, env = service.makeEnv()) => {
  const { response, body } = await service.submit(env, { log_text: LOG });
  return { env, status: response.status, ...body };
};
const owned = async (service, { env, ticket, receipt }) => {
  const response = await service.handlePublic(service.post('/v1/reports/read', { ticket, receipt }), {}, env.desk);
  return (await response.json()).report?.log_text;
};
async function dashboard(service, { env, ticket }) {
  const copied = [];
  const page = await service.adminPage(env, { navigator: { clipboard: { writeText: async (text) => { copied.push(text); } } } });
  await service.open(page, ticket);
  return { page, copied };
}

detects('431: a log cut by the Worker', ['reports.js', '  return value;\n}\n\nfunction yesNo', '  return value.slice(0, 65536);\n}\n\nfunction yesNo'],
  async (service) => await owned(service, await file(service)) === LOG);

detects('432: a log cut on its way into the database', ['reports.js', 'report.log_clipped, report.log_text);', 'report.log_clipped, report.log_text.slice(0, 65536));'],
  async (service) => {
    const { env, ticket } = await file(service);
    return env.store.get('SELECT log_text FROM reports WHERE ticket = ?', ticket).log_text === LOG;
  });

detects('433: a log cut in Download log', ['admin.js', 'report.log_text', 'report.log_text.slice(0, 65536)'], async (service) => {
  const filed = await file(service);
  const { page } = await dashboard(service, filed);
  page.get('bug-download').fire('click');
  await page.settle();
  const answer = await service.adminRequest(filed.env, page.requests.at(-1).path, { headers: { Authorization: `Bearer ${service.TOKEN}` } });
  return page.links.length === 1 && await answer.text() === LOG;
});

detects('434: a log cut in Copy log', ['admin_page.js', 'writeText(bugLogText)', 'writeText(bugLogText.slice(0, 65536))'], async (service) => {
  const { page, copied } = await dashboard(service, await file(service));
  page.get('bug-copy').fire('click');
  await page.settle();
  return copied.length === 1 && copied[0] === LOG;
});

detects('436: a request of any size read', ['api.js', 'if (total > maxBytes) {', 'if (total < 0) {'], async (service) => {
  const env = service.makeEnv();
  const chunk = new Uint8Array(1024 * 1024).fill(0x20);
  let sent = 0;
  const body = new ReadableStream({ pull(controller) { if (sent === 32) controller.close(); else { sent += 1; controller.enqueue(chunk); } } }, { highWaterMark: 0 });
  const request = new Request('https://reports.example/v1/reports', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body, duplex: 'half' });
  const response = await service.handlePublic(request, {}, env.desk);
  return response.status === 413 && sent <= 6;
});

detects('437: a log above the limit taken when it does not come from the launcher', ['reports.js', 'if (exceedsBytes(value, REPORT.logBytes))', 'if (exceedsBytes(\'\', REPORT.logBytes))'],
  async (service) => {
    const env = service.makeEnv();
    const { response } = await service.submit(env, { log_text: 'a'.repeat(service.REPORT.logBytes + 1) });
    return response.status === 413 && env.rows('reports').length === 0;
  });

detects('439: every log loaded for the list', ['reports.js', 'log_file, log_clipped, substr(', 'log_file, log_clipped, log_text, substr('], async (service) => {
  const { env } = await file(service);
  const answer = await service.adminRequest(env, '/admin/api/reports', { headers: { Authorization: `Bearer ${service.TOKEN}` } });
  const { reports } = await answer.json();
  return reports.length === 1 && !('log_text' in reports[0]);
});
