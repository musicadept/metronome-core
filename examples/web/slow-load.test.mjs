// Copyright 2026 MusicAdept
// SPDX-License-Identifier: Apache-2.0
//
// Regression test of the example page: settings changed while metronome.wasm is still loading must not freeze the beat
// counter and the lights. Runs the page in a real headless Chromium, muted, with the .wasm request held back.
//
//   npm install playwright-core && npx playwright-core install chromium
//   node --test examples/web/slow-load.test.mjs        (after wasm/build.sh)
//
// Environment variables: PLAYWRIGHT = path to index.mjs of playwright-core, CHROME = Chromium executable.
import assert from 'node:assert/strict';
import { existsSync, readFileSync, statSync } from 'node:fs';
import http from 'node:http';
import { extname, join, sep } from 'node:path';
import { after, before, test } from 'node:test';
import { fileURLToPath, pathToFileURL } from 'node:url';

const root = fileURLToPath(new URL('../../', import.meta.url));
const WASM_DELAY = 850; // ms
const MIME = { '.html': 'text/html', '.js': 'text/javascript', '.mjs': 'text/javascript', '.wasm': 'application/wasm', '.wav': 'audio/wav' };

let server, browser, base;
let wasmStatus = 200;

before(async () => {
  assert.ok(existsSync(join(root, 'wasm/metronome.wasm')), 'wasm/metronome.wasm not found: run wasm/build.sh first');
  server = http.createServer((req, res) => {
    let path = decodeURIComponent(new URL(req.url, 'http://x').pathname);
    if (path.endsWith('/')) path += 'index.html';
    const file = join(root, path);
    const send = () => {
      const status = path.endsWith('.wasm') ? wasmStatus : 200;
      if (status !== 200 || !file.startsWith(root.endsWith(sep) ? root : root + sep) || !existsSync(file) || !statSync(file).isFile()) { res.writeHead(404).end(); return; }
      res.writeHead(200, { 'content-type': MIME[extname(file)] || 'application/octet-stream', 'cache-control': 'no-store' }).end(readFileSync(file));
    };
    if (path.endsWith('.wasm')) setTimeout(send, WASM_DELAY); else send();
  });
  await new Promise((r) => server.listen(0, '127.0.0.1', r));
  base = `http://127.0.0.1:${server.address().port}/examples/web/`;
  const { chromium } = await import(process.env.PLAYWRIGHT ? pathToFileURL(process.env.PLAYWRIGHT).href : 'playwright-core');
  browser = await chromium.launch({ executablePath: process.env.CHROME || undefined, args: ['--mute-audio', '--autoplay-policy=no-user-gesture-required'] });
});
after(async () => { await browser?.close(); server?.closeAllConnections(); server?.close(); });

/** Opens the page and counts its pending animation frames: more than one means that two refresh loops are running */
async function openPage(t) {
  const page = await browser.newPage();
  t.after(() => page.close());
  await page.addInitScript(() => {
    const pending = new Set();
    window.frames_ = { now: () => pending.size, most: 0 };
    const request = window.requestAnimationFrame.bind(window), cancel = window.cancelAnimationFrame.bind(window);
    window.requestAnimationFrame = (f) => {
      const id = request((time) => { pending.delete(id); f(time); });
      pending.add(id);
      window.frames_.most = Math.max(window.frames_.most, pending.size);
      return id;
    };
    window.cancelAnimationFrame = (id) => { pending.delete(id); cancel(id); };
  });
  await page.goto(base);
  return page;
}
const state = (page) => page.evaluate(() => ({
  button: document.getElementById('start').textContent, count: Number(document.getElementById('count').textContent),
  lights: document.querySelectorAll('#lights span').length, lit: document.querySelectorAll('#lights .on').length,
  status: document.getElementById('status').textContent, pending: window.frames_.now(), most: window.frames_.most }));
const press = (page) => page.evaluate(() => document.getElementById('start').click());
const change = (page, id, value) => page.evaluate(([i, v]) => {
  const e = document.getElementById(i);
  e.value = v;
  e.dispatchEvent(new Event('change'));
}, [id, value]);

/** The counter must be running, one light lit, and exactly one refresh loop active */
async function checkRunning(t, page, lights) {
  await page.waitForTimeout(WASM_DELAY + 2150);
  const a = await state(page);
  await page.waitForTimeout(1500);
  const b = await state(page);
  t.diagnostic(`${JSON.stringify(a)} -> ${JSON.stringify(b)}`);
  assert.equal(b.button, 'Stop');
  assert.equal(b.status, '');
  assert.ok(a.count >= 2, `only ${a.count} beats counted`);
  assert.ok(b.count > a.count, `stuck at ${a.count} beats`);
  assert.equal(b.lights, lights);
  assert.equal(b.lit, 1);
  assert.equal(b.pending, 1);
  assert.equal(b.most, 1);
}

test('no change while loading', async (t) => {
  const page = await openPage(t);
  await press(page);
  await checkRunning(t, page, 4);
});

for (const [id, value, lights] of [['meter', '3/4', 3], ['bpm', '133', 4], ['subdivision', 'triplets', 4]]) {
  test(`${id} changed while loading`, async (t) => {
    const page = await openPage(t);
    await press(page);
    await change(page, id, value);
    await checkRunning(t, page, lights);
    // and once more while it plays
    await change(page, 'meter', '6/8');
    await checkRunning(t, page, 6);
  });
}

test('stopped and started again while loading, then stopped for good', async (t) => {
  const page = await openPage(t);
  await press(page);
  await press(page);
  await press(page);
  await checkRunning(t, page, 4);
  await press(page);
  const a = await state(page);
  assert.deepEqual([a.button, a.pending, a.lit], ['Start', 0, 0]);
  await page.waitForTimeout(1000);
  assert.equal((await state(page)).count, a.count);
});

test('a failed load is reported, and the next start works', async (t) => {
  const page = await openPage(t);
  wasmStatus = 404;
  try {
    await press(page);
    await change(page, 'meter', '3/4');
    await page.waitForTimeout(WASM_DELAY + 1000);
  } finally { wasmStatus = 200; }
  const a = await state(page);
  assert.deepEqual([a.button, a.pending], ['Start', 0]);
  assert.match(a.status, /404/);
  await press(page);
  await checkRunning(t, page, 3);
});
