// Copyright 2026 MusicAdept
// SPDX-License-Identifier: Apache-2.0
//
// One run:
//   node drive.mjs --impl A|B|C|Cstop|D --bpm 97 --scene idle|busy|background --rep 1 --out x.json
// Node 22 built-in modules only: starts a static server and a headless Chrome with its own empty profile, controlled over a
// pipe. Silent: the clicks are multiplied by 0 before the device. The real audio device is used in every scene.
// Playwright is not used because it turns off background throttling and tells every tab that it is in the foreground.
//
//   CHROME=<executable>                      required
//   ENGINE_WORKLET=, ENGINE_WASM=            files for D (default: examples/web/worklet.js and wasm/metronome.wasm)
//   --marker off                             control: without the inaudible signal the browser considers the tab silent
//   --seconds 20                             shorter try-out
import http from 'node:http';
import os from 'node:os';
import path from 'node:path';
import { createHash } from 'node:crypto';
import { spawn } from 'node:child_process';
import { readFileSync, writeFileSync, mkdtempSync, rmSync, existsSync, statSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { parseArgs } from 'node:util';
import { CONFIG, FLAGS, seed } from './config.mjs';

const { values: o } = parseArgs({ options: { impl: { type: 'string' }, bpm: { type: 'string' }, scene: { type: 'string' }, rep: { type: 'string', default: '1' },
  out: { type: 'string' }, seconds: { type: 'string', default: String(CONFIG.measuredSeconds) }, marker: { type: 'string', default: 'on' } } });
const PAGES = { A: 'a-interval.html?', B: 'b-self-correcting.html?', C: 'c-lookahead.html?', Cstop: 'c-lookahead.html?stop=1&', D: 'd-engine.html?' };
if (!PAGES[o.impl] || !['idle', 'busy', 'background'].includes(o.scene) || !o.out) throw new Error('see the top of drive.mjs for the arguments');
const chrome = process.env.CHROME;
if (!chrome) throw new Error('set CHROME to the Chrome or Chromium executable');
const here = path.dirname(fileURLToPath(import.meta.url)), root = path.resolve(here, '../../..');
const engine = {
  '/examples/web/worklet.js': process.env.ENGINE_WORKLET || path.join(root, 'examples/web/worklet.js'),
  '/wasm/metronome.wasm': process.env.ENGINE_WASM || path.join(root, 'wasm/metronome.wasm'),
};
if (o.impl === 'D') for (const f of Object.values(engine)) if (!existsSync(f)) throw new Error('D needs ' + path.basename(f) + ': run wasm/build.sh first');
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

const PREFIX = '/bench/timer-baseline/v2/pages/';
const MIME = { '.html': 'text/html; charset=utf-8', '.js': 'text/javascript', '.wasm': 'application/wasm' };
const server = http.createServer((q, r) => {
  const p = new URL(q.url, 'http://x').pathname;
  const f = engine[p] || (p.startsWith(PREFIX) ? path.join(here, 'pages', path.basename(p)) : '');
  if (!f || !existsSync(f) || !statSync(f).isFile()) { r.writeHead(404).end(); return; }
  r.writeHead(200, { 'content-type': MIME[path.extname(f)] || 'application/octet-stream' }).end(readFileSync(f));
});
await new Promise((r) => server.listen(0, '127.0.0.1', r));
const base = `http://127.0.0.1:${server.address().port}${PREFIX}`;

const loadStart = os.loadavg();
const profile = mkdtempSync(path.join(os.tmpdir(), 'timer-baseline-'));
const child = spawn(chrome, [...FLAGS, `--user-data-dir=${profile}`, 'about:blank'], { stdio: ['ignore', 'ignore', 'ignore', 'pipe', 'pipe'] });
const exited = new Promise((r) => child.on('exit', r));
const [toChrome, fromChrome] = [child.stdio[3], child.stdio[4]];
toChrome.on('error', () => {});
let id = 0; const wait = new Map(), errors = [];
let pending = '';
fromChrome.setEncoding('utf8');
fromChrome.on('data', (d) => {
  const parts = (pending + d).split('\0'); pending = parts.pop();
  for (const part of parts) {
    const m = JSON.parse(part);
    if (m.method === 'Runtime.exceptionThrown') errors.push(m.params.exceptionDetails.exception?.description || m.params.exceptionDetails.text);
    if (!m.id || !wait.has(m.id)) continue;
    const [r, j] = wait.get(m.id); wait.delete(m.id);
    m.error ? j(new Error(m.error.message)) : r(m.result);
  }
});
child.on('exit', () => { for (const [, j] of wait.values()) j(new Error('Chrome exited')); });
const send = (method, params = {}, sessionId) => new Promise((r, j) => {
  if (child.exitCode !== null) { j(new Error('Chrome exited')); return; }
  wait.set(++id, [r, j]); toChrome.write(JSON.stringify({ id, method, params, sessionId }) + '\0');
});
async function cleanup() {
  send('Browser.close').catch(() => {});
  await Promise.race([exited, sleep(5000)]);
  if (child.exitCode === null && child.signalCode === null) { child.kill('SIGKILL'); await exited; }
  server.closeAllConnections(); server.close();
  rmSync(profile, { recursive: true, force: true, maxRetries: 5, retryDelay: 200 });
}
for (const s of ['SIGINT', 'SIGTERM']) process.on(s, async () => { await cleanup(); process.exit(2); });

try {
  const version = await send('Browser.getVersion');
  await send('Extensions.loadUnpacked', { path: path.join(here, '../audible-ext') }); // only reads whether a tab is playing audio
  const attach = async (targetId) => (await send('Target.attachToTarget', { targetId, flatten: true })).sessionId;
  const { targetId } = await send('Target.createTarget', { url: 'about:blank' });
  const S = await attach(targetId);
  const evalIn = async (expression, session) => {
    const r = await send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true, userGesture: true }, session);
    if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description || r.exceptionDetails.text);
    return r.result.value;
  };
  const ev = (expression) => evalIn(expression, S);
  const until = async (expr) => { for (let i = 0; i < 200; i++) { if (await ev(expr)) return; await sleep(100); } throw new Error('timed out waiting for ' + expr); };
  let reader; // the extension's service worker
  for (let i = 0; i < 50 && !reader; i++) {
    const t = (await send('Target.getTargets')).targetInfos.find((x) => x.type === 'service_worker' && x.url.endsWith('/sw.js'));
    if (t) reader = await attach(t.targetId); else await sleep(100);
  }
  if (!reader) throw new Error('the extension did not start');
  const tabState = () => evalIn(`chrome.tabs.query({}).then((t) => { const x = t.find((y) => /bpm=/.test(y.url)); return [x.audible, x.active]; })`, reader);

  const tapCfg = { ...CONFIG, seed: seed(Number(o.rep), Number(o.bpm)) };
  await send('Runtime.enable', {}, S); await send('Page.enable', {}, S);
  await send('Page.addScriptToEvaluateOnNewDocument', { source: readFileSync(path.join(here, 'tap.js'), 'utf8').replace('__TAP_CFG__', JSON.stringify(tapCfg)) }, S);
  await send('Page.navigate', { url: `${base}${PAGES[o.impl]}bpm=${o.bpm}` }, S);
  await until(`location.href !== 'about:blank' && document.readyState === 'complete' && !!window.__tap && !!window.__tap.ready`);
  await ev('window.__tap.ready.then(() => 1)'); // never press start before the detector is attached
  if (o.marker === 'on') await ev(`window.__tap.marker(${o.bpm})`);
  await ev(`document.getElementById('start').click()`);
  await sleep(CONFIG.settleMs);
  if (o.scene === 'background') { // switch to a new tab; throttling, if any, starts after about 10 s in the background
    await send('Target.createTarget', { url: 'about:blank' });
    await until(`document.visibilityState === 'hidden'`);
    await sleep(CONFIG.backgroundSettleMs);
  }
  if (o.scene === 'busy') await ev('window.__tap.startJank()');
  const wall0 = Date.now();
  const clocks0 = await ev(`(() => { const t = window.__tap; t.rec.port.postMessage('mark'); t.playback(); return t.clocks(); })()`);
  const tab = []; // every 10 s: does the browser consider the tab audible, and is it the active one
  const stopAt = wall0 + (Number(o.seconds) + CONFIG.extraSeconds) * 1000;
  while (Date.now() < stopAt) { tab.push(await tabState()); await sleep(Math.min(10000, Math.max(0, stopAt - Date.now()))); }
  const clocks1 = await ev(`(() => { const t = window.__tap; t.rec.port.postMessage('end'); return t.clocks(); })()`);
  await until('window.__tap.end !== null');
  const wallSeconds = (Date.now() - wall0) / 1000;
  const data = await ev(`(() => { const t = window.__tap, c = t.ctx; return {
    sampleRate: c.sampleRate, baseLatency: c.baseLatency, outputLatency: c.outputLatency, state: c.state, visibility: document.visibilityState,
    playback: t.playback(),
    mark: t.mark, end: t.end, clicks: t.clicks, calls: t.calls, jank: t.jank, vis: t.vis, states: t.states }; })()`);
  writeFileSync(o.out, JSON.stringify({ impl: o.impl, bpm: Number(o.bpm), scene: o.scene, rep: Number(o.rep), seconds: Number(o.seconds), marker: o.marker,
    startedAt: new Date(wall0).toISOString(), wallSeconds, browser: version.product, os: `${os.type()} ${os.release()}`, cpu: os.cpus()[0].model,
    loadStart, loadEnd: os.loadavg(), clocks: [clocks0, clocks1], tab, errors,
    engine: o.impl === 'D' ? Object.fromEntries(Object.entries(engine).map(([k, f]) => [path.basename(k), createHash('sha256').update(readFileSync(f)).digest('hex')])) : null,
    ...data }) + '\n');
  console.log(new Date().toISOString(), 'ok', path.basename(o.out), 'clicks', data.clicks.length, data.visibility, data.state);
} catch (e) { console.error(new Date().toISOString(), 'FAILED', path.basename(o.out), e.message); process.exitCode = 1; } finally { await cleanup(); }
