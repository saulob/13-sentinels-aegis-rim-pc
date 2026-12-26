// Runs the dashboard script on a small DOM with the geometry of a browser window: a list that scrolls inside the page
// and a report below it.
import { handleAdmin, resetAdminLimits } from '../src/admin.js';
import { ADMIN_HTML, ADMIN_JS } from '../src/admin_page.js';
import { ENV, TOKEN } from './harness.js';

export const TOKEN_KEY = '13s-bug-reports-token';
export const TARGET = '13S-SWYMQ3';
// Page and list geometry in CSS pixels: the list viewport sits below the filters, the detail below the list.
export const LAYOUT = { listTop: 600, listView: 300, header: 30, row: 30, listOverflowX: 400, detailGap: 40, detailHeight: 1500,
  below: 100, innerHeight: 500, pageOverflowX: 200 };
export const DETAIL_TOP = LAYOUT.listTop + LAYOUT.listView + LAYOUT.detailGap;

export const adminRequest = (env, path, init) => handleAdmin(new Request(`https://reports.example${path}`, init), ENV, env.desk);

const clamp = (v, max) => Math.max(0, Math.min(Number(v) || 0, max));

function event() {
  return { clientX: 0, clientY: 0, defaultPrevented: false, preventDefault() { this.defaultPrevented = true; } };
}

export async function adminPage(env, { stored = { [TOKEN_KEY]: TOKEN }, navigator = {} } = {}) {
  resetAdminLimits();
  const page = { active: null, requests: [], links: [] };
  class Node {
    constructor(tag) {
      Object.assign(this, { tag, children: [], listeners: {}, style: {}, className: '', hidden: false, value: '', ownText: '', attrs: {}, parent: null });
    }

    get firstChild() { return this.children[0] ?? null; }

    get lastChild() { return this.children.at(-1) ?? null; }

    get textContent() { return this.ownText + this.children.map((c) => c.textContent).join(''); }

    set textContent(text) {
      this.children = [];
      this.ownText = String(text);
    }

    appendChild(child) {
      child.parent = this;
      this.children.push(child);
      return child;
    }

    removeChild(child) {
      this.children = this.children.filter((c) => c !== child);
      child.parent = null;
      if (!this.children.length && this.onEmpty) this.onEmpty();
      return child;
    }

    setAttribute(name, value) { this.attrs[name] = String(value); }

    getAttribute(name) { return this.attrs[name] ?? null; }

    addEventListener(type, fn) { (this.listeners[type] ??= []).push(fn); }

    fire(type, e = event()) {
      for (const fn of this.listeners[type] ?? []) fn(e);
      return e;
    }

    click() { if (this.tag === 'a') page.links.push({ href: this.href, download: this.download }); }

    focus() { page.active = this; }

    contains(node) { return node === this || this.children.some((c) => c.contains(node)); }

    getBoundingClientRect() { return { top: rectTop(this), left: 0 }; }

    scrollIntoView() {
      if (this === get('bug-detail')) win.scrollTo(win.scrollX, DETAIL_TOP);
    }

    find(predicate, found = []) {
      for (const child of this.children) {
        if (predicate(child)) found.push(child);
        child.find(predicate, found);
      }
      return found;
    }
  }

  const ids = new Map();
  const get = (id) => {
    if (!ids.has(id)) ids.set(id, new Node('div'));
    return ids.get(id);
  };
  for (const [, id] of ADMIN_HTML.matchAll(/id="([a-z-]+)"[^>]*\shidden/g)) get(id).hidden = true;

  const tbody = () => get('bug-list').children.find((c) => c.tag === 'tbody');
  const rowCount = () => tbody()?.children.length ?? 0;
  const pageHeight = () => LAYOUT.listTop + LAYOUT.listView + LAYOUT.detailGap + (get('bug-detail').hidden ? 0 : LAYOUT.detailHeight) + LAYOUT.below;
  const win = {
    innerWidth: 1200,
    innerHeight: LAYOUT.innerHeight,
    rawX: 0,
    rawY: 0,
    get scrollX() { return clamp(this.rawX, LAYOUT.pageOverflowX); },
    get scrollY() { return clamp(this.rawY, pageHeight() - LAYOUT.innerHeight); },
    scrollTo(x, y) {
      this.rawX = clamp(x, LAYOUT.pageOverflowX);
      this.rawY = clamp(y, pageHeight() - LAYOUT.innerHeight);
    },
  };
  const list = get('bug-list-scroll');
  let rawTop = 0;
  let rawLeft = 0;
  Object.defineProperty(list, 'scrollTop', {
    get: () => clamp(rawTop, LAYOUT.header + rowCount() * LAYOUT.row - LAYOUT.listView),
    set: (v) => { rawTop = clamp(v, LAYOUT.header + rowCount() * LAYOUT.row - LAYOUT.listView); },
  });
  Object.defineProperty(list, 'scrollLeft', { get: () => clamp(rawLeft, LAYOUT.listOverflowX), set: (v) => { rawLeft = clamp(v, LAYOUT.listOverflowX); } });
  // A browser that lays out the emptied table clamps the list to the top: the worst case renderBugList must survive.
  get('bug-list').onEmpty = () => { rawTop = 0; rawLeft = 0; };

  function rectTop(node) {
    const listTop = LAYOUT.listTop - win.scrollY;
    if (node === list) return listTop;
    if (node.tag === 'tr' && node.parent?.tag === 'tbody' && node.parent.parent === get('bug-list')) {
      return listTop + LAYOUT.header + node.parent.children.indexOf(node) * LAYOUT.row - list.scrollTop;
    }
    return 0;
  }

  const document = {
    hidden: false,
    getElementById: get,
    createElement: (tag) => new Node(tag),
    createElementNS: (ns, tag) => new Node(tag),
    createTextNode: (text) => Object.assign(new Node('#text'), { ownText: text }),
    querySelectorAll: () => [],
    addEventListener: (type, fn) => { (documentListeners[type] ??= []).push(fn); },
    get activeElement() { return page.active; },
  };
  const documentListeners = {};
  const store = new Map(Object.entries(stored));
  const storage = { getItem: (key) => store.get(key) ?? null, setItem: (key, value) => { store.set(key, String(value)); }, removeItem: (key) => { store.delete(key); } };
  const fetch = async (path, options) => {
    page.requests.push({ path, method: options.method, body: options.body, headers: options.headers, credentials: options.credentials });
    return adminRequest(env, path, { method: options.method, body: options.body, headers: options.headers });
  };
  const urls = { createObjectURL: () => 'blob:test', revokeObjectURL() {} };
  new Function('document', 'window', 'fetch', 'sessionStorage', 'setInterval', 'clearInterval', 'URL', 'navigator', ADMIN_JS)(
    document, win, fetch, storage, () => 0, () => {}, urls, navigator);
  const settle = async () => {
    for (let i = 0; i < 30; i++) await new Promise((resolve) => setImmediate(resolve));
  };
  await settle();
  return Object.assign(page, { get, settle, win, list, store, documentListeners });
}

export const rows = (page) => page.get('bug-list').find((n) => n.tag === 'tbody')[0]?.children ?? [];
export const shownTickets = (page) => rows(page).map((row) => row.children[0].textContent);
export const rowOf = (page, ticket) => rows(page).find((row) => row.children[0].textContent === ticket);
export const buttonOf = (page, ticket) => rowOf(page, ticket)?.children[0].children[0];
export const viewportTop = (page, ticket) => rowOf(page, ticket).getBoundingClientRect().top;

// Bugs is the only section, so signing in already shows it.
export const bugsPage = (env) => adminPage(env);

// The user's place: page scrolled down and right, the list scrolled so TARGET is its fourth visible row, and sideways.
export function scrollToMiddle(page) {
  page.win.scrollTo(40, 350);
  page.list.scrollTop = 150;
  page.list.scrollLeft = 120;
}

export function place(page, ticket = TARGET) {
  return { pageX: page.win.scrollX, pageY: page.win.scrollY, listTop: page.list.scrollTop, listLeft: page.list.scrollLeft, row: viewportTop(page, ticket) };
}

export async function open(page, ticket = TARGET) {
  buttonOf(page, ticket).fire('click');
  await page.settle();
}

export function setFilter(page, id, value) {
  page.get(id).value = value;
  page.get(id).fire('change');
}
