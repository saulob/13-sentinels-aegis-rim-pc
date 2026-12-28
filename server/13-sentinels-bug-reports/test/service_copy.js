// The service as it is, or a copy of its source with one place changed, in a temporary folder.
import assert from 'node:assert/strict';
import { cpSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { pathToFileURL } from 'node:url';

const SERVICE = join(import.meta.dirname, '..');

// `edit` is [file, text, replacement]; the text must be there exactly once, or the counterproof proves nothing.
export async function withService(edit, use) {
  const folder = mkdtempSync(join(tmpdir(), 'tsr-service-'));
  try {
    for (const part of ['src', 'local', 'test/fixtures', 'test/harness.js', 'test/dom.js', 'package.json']) {
      cpSync(join(SERVICE, part), join(folder, part), { recursive: true });
    }
    if (edit) {
      const [file, from, to] = edit;
      const source = readFileSync(join(folder, 'src', file), 'utf8');
      assert.equal(source.split(from).length, 2, `${file}: ${from}`);
      writeFileSync(join(folder, 'src', file), source.replace(from, () => to));
    }
    const load = (path) => import(pathToFileURL(join(folder, path)));
    return await use({ ...await load('test/harness.js'), ...await load('test/dom.js'), ...await load('src/api.js'), ...await load('src/reports.js') });
  } finally {
    rmSync(folder, { recursive: true, force: true });
  }
}
