// The public report API, plain HTTPS and JSON. The launcher opens one short request when the player sends a report or
// asks about one; nothing else reaches the service. No Cloudflare import, so Node runs it in the tests.
import { ipGroup } from './limits.js';
import { REPORT, readClaims, readFeedback, readReadClaim, readReport } from './reports.js';
import { PROTOCOL, SERVICE, WORKER_BUILD } from './service.js';

export const API_HEADERS = {
  'Cache-Control': 'no-store',
  'X-Content-Type-Options': 'nosniff',
  'Referrer-Policy': 'no-referrer',
  'Content-Security-Policy': "default-src 'none'; frame-ancestors 'none'",
};

const RETRY_AFTER_SECONDS = '60';
const MAX_LOOKUP_BODY_BYTES = 8 * 1024;
const MAX_FEEDBACK_BODY_BYTES = 1024;

const STATUS_OF_CODE = {
  ok: 200,
  bad_request: 400,
  not_found: 404,
  stale_request: 409,
  already_answered: 409,
  too_large: 413,
  unsupported_media_type: 415,
  hourly_limit: 429,
  daily_limit: 429,
  limit: 429,
  origin_not_allowed: 403,
  unavailable: 502,
};

export function reply(body, status = 200, extra = {}) {
  return new Response(JSON.stringify(body), {
    status,
    headers: { ...API_HEADERS, 'Content-Type': 'application/json; charset=utf-8', ...extra },
  });
}

function failure(code, detail) {
  const status = STATUS_OF_CODE[code] ?? 500;
  return reply(detail === undefined ? { error: code } : { error: code, detail }, status,
    status === 429 ? { 'Retry-After': RETRY_AFTER_SECONDS } : {});
}

export const clientAddress = (request) => ipGroup(request.headers.get('CF-Connecting-IP') ?? 'local');

// The text of the body, or a refusal. A declared size is checked first and the stream is cut at the limit, so a client
// that lies about it or sends none cannot make the service hold more than the limit.
export async function readBounded(request, maxBytes) {
  const declared = request.headers.get('Content-Length');
  if (declared !== null && !(/^[0-9]{1,12}$/.test(declared) && Number(declared) <= maxBytes)) return { code: 'too_large' };
  if (!request.body) return { text: '' };
  const reader = request.body.getReader();
  const decoder = new TextDecoder('utf-8', { fatal: true });
  let text = '';
  let total = 0;
  for (;;) {
    const { done, value } = await reader.read();
    if (done) break;
    total += value.byteLength;
    if (total > maxBytes) {
      await reader.cancel();
      return { code: 'too_large' };
    }
    try {
      text += decoder.decode(value, { stream: true });
    } catch {
      await reader.cancel();
      return { code: 'bad_request', detail: 'encoding' };
    }
  }
  try {
    return { text: text + decoder.decode() };
  } catch {
    return { code: 'bad_request', detail: 'encoding' };
  }
}

const isJson = (request) => /^application\/json(\s*;|$)/i.test(request.headers.get('Content-Type') ?? '');

const ROUTES = {
  '/v1/reports': { maxBytes: REPORT.bodyBytes, kind: 'submit' },
  '/v1/reports/status': { maxBytes: MAX_LOOKUP_BODY_BYTES, kind: 'status' },
  '/v1/reports/read': { maxBytes: MAX_LOOKUP_BODY_BYTES, kind: 'read' },
  '/v1/reports/feedback': { maxBytes: MAX_FEEDBACK_BODY_BYTES, kind: 'feedback' },
};

// Feedback has an edge budget of its own, so answering never uses up the one for reports.
async function edgeAllows(limiter, address, kind) {
  if (!limiter) return true;
  try {
    return (await limiter.limit({ key: `${kind === 'feedback' ? kind : 'report'}:${address}` })).success !== false;
  } catch {
    return true;
  }
}

// An unknown path is a 404 without a detail; the launcher tells an earlier service from a missing report by it.
function feedbackReply({ code, ...state }) {
  if (code === 'ok') return reply(state);
  if (code === 'already_answered') return reply({ error: code, ...state }, STATUS_OF_CODE[code]);
  return code === 'not_found' ? failure(code, 'report') : failure(code);
}

// desk: { submit(report, address), statuses(claims, address), read(claim, address), feedback(claim, answer, address) } as
// promises.
export async function handlePublic(request, env, desk, log = () => {}) {
  const url = new URL(request.url);
  if (url.pathname === '/' || url.pathname === '/health') {
    if (request.method !== 'GET') return reply({ error: 'method_not_allowed' }, 405, { Allow: 'GET' });
    return reply({ service: SERVICE, protocol: PROTOCOL, status: 'ok', worker_build: WORKER_BUILD });
  }
  const route = ROUTES[url.pathname];
  if (!route) return failure('not_found');
  if (request.method !== 'POST') return reply({ error: 'method_not_allowed' }, 405, { Allow: 'POST' });
  if (request.headers.has('Origin')) return failure('origin_not_allowed');
  if (!isJson(request)) return failure('unsupported_media_type');
  const address = clientAddress(request);
  if (!(await edgeAllows(env.REPORT_LIMITER, address, route.kind))) return failure('limit');
  const body = await readBounded(request, route.maxBytes);
  if (body.code) return failure(body.code, body.detail);
  let parsed;
  try {
    parsed = JSON.parse(body.text);
  } catch {
    return failure('bad_request', 'invalid JSON');
  }
  try {
    if (route.kind === 'submit') {
      const { report, code, detail } = readReport(parsed);
      if (!report) return failure(code, detail);
      const filed = await desk.submit(report, address);
      if (filed.code !== 'ok') return failure(filed.code);
      return reply({ ticket: filed.ticket, receipt: filed.receipt, submitted_at: filed.submitted_at }, 201);
    }
    if (route.kind === 'status') {
      const claims = readClaims(parsed);
      if (!claims) return failure('bad_request', 'reports');
      const answer = await desk.statuses(claims, address);
      return answer.code === 'ok' ? reply({ reports: answer.reports }) : failure(answer.code);
    }
    if (route.kind === 'feedback') {
      const { claim, answer, code, detail } = readFeedback(parsed);
      if (!claim) return failure(code, detail);
      return feedbackReply(await desk.feedback(claim, answer, address));
    }
    const claim = readReadClaim(parsed);
    if (!claim) return failure('bad_request', 'receipt');
    const answer = await desk.read(claim, address);
    return answer.code === 'ok' ? reply({ report: answer.report }) : failure(answer.code);
  } catch (error) {
    log(`reports: desk unavailable: ${error?.message ?? error}`);
    return failure('unavailable');
  }
}
