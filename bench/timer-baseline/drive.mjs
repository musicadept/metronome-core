// Copyright 2026 MusicAdept
// SPDX-License-Identifier: Apache-2.0
//
// node drive.mjs --impl A|B|C|D --bpm 120 --scene idle|busy|bg-audible|bg-throttled --seconds 300 --rep 1 --out x.json [--device]
// Node 22 built-in modules only: starts a static server and a headless Chromium with its own profile, controlled over CDP.
// Silent in every mode: by default --mute-audio (no audio device is opened); --device and bg-audible open the real device,
// but the clicks are multiplied by 0 at the end of the bus.
// Playwright is not used because it turns off background throttling and tells every tab that it is in the foreground.
//
// CHROME=<Chromium executable>; by default the newest one installed by Playwright.
import http from 'node:http';
import os from 'node:os';
import path from 'node:path';
import { spawn } from 'node:child_process';
import { readFileSync, writeFileSync, mkdtempSync, rmSync, existsSync, statSync, globSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { parseArgs } from 'node:util';

const { values: o } = parseArgs({ options: {
  impl: { type: 'string' }, bpm: { type: 'string' }, scene: { type: 'string' }, seconds: { type: 'string', default: '300' },
  rep: { type: 'string', default: '1' }, out: { type: 'string' }, device: { type: 'boolean', default: false } } });
const here = path.dirname(fileURLToPath(import.meta.url));
const repo = path.resolve(here, '../..');
const chrome = process.env.CHROME || [
  '/Library/Caches/ms-playwright/chromium-*/chrome-mac*/*.app/Contents/MacOS/*',
  '/.cache/ms-playwright/chromium-*/chrome-linux*/chrome',
].flatMap((p) => globSync(os.homedir() + p)).sort().at(-1);
if (!chrome) throw new Error('no Chromium found: set CHROME, or run npx playwright install chromium');
const PAGES = { A: 'a-interval.html', B: 'b-self-correcting.html', C: 'c-lookahead.html' };
const isD = o.impl === 'D', bg = o.scene.startsWith('bg');
if (!isD && !PAGES[o.impl]) throw new Error('--impl must be A, B, C or D');
if (isD && bg) throw new Error('D was not measured in the background');
if (isD && !existsSync(path.join(repo, 'wasm/metronome.wasm'))) throw new Error('D needs wasm/metronome.wasm: run wasm/build.sh');
// Chromium throttles background tabs only while they are not playing audio. With --mute-audio it considers the tab silent
// (bg-throttled). To test a metronome that keeps sounding in the background (bg-audible), the real device is used with an
// inaudible signal that still counts as playing audio; see marker in tap.js.
const device = o.device || o.scene === 'bg-audible';
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

const MIME = { '.html': 'text/html; charset=utf-8', '.js': 'text/javascript', '.mjs': 'text/javascript', '.css': 'text/css', '.wasm': 'application/wasm', '.svg': 'image/svg+xml', '.json': 'application/json' };
const server = http.createServer((q, r) => {
  let p = decodeURIComponent(new URL(q.url, 'http://x').pathname);
  if (p.endsWith('/')) p += 'index.html';
  const root = p.startsWith('/bench/') ? path.join(here, 'pages') : repo;
  const f = path.join(root, p.replace(/^\/bench\//, '/'));
  if (!f.startsWith(root) || !existsSync(f) || !statSync(f).isFile()) { r.writeHead(404).end(); return; }
  r.writeHead(200, { 'content-type': MIME[path.extname(f)] || 'application/octet-stream' }).end(readFileSync(f));
});
await new Promise((r) => server.listen(0, '127.0.0.1', r));
const base = `http://127.0.0.1:${server.address().port}`;

const profile = mkdtempSync(path.join(os.tmpdir(), 'timer-baseline-'));
const args = ['--headless=new', '--remote-debugging-port=0', `--user-data-dir=${profile}`, '--no-first-run', '--no-default-browser-check',
  '--use-mock-keychain', '--password-store=basic', // do not ask for the system keychain
  '--window-size=1200,900', '--host-resolver-rules=MAP * ~NOTFOUND , EXCLUDE 127.0.0.1', // no network access
  ...(bg ? [`--load-extension=${here}/audible-ext`, `--disable-extensions-except=${here}/audible-ext`] : []),
  ...(device ? [] : ['--mute-audio']), 'about:blank'];
const child = spawn(chrome, args, { stdio: ['ignore', 'ignore', 'pipe'] });
const exited = new Promise((r) => child.on('exit', r));
let ws;
async function cleanup() {
  try { ws?.send(JSON.stringify({ id: 1e9, method: 'Browser.close' })); } catch {}
  await Promise.race([exited, sleep(5000)]);
  if (child.exitCode === null && child.signalCode === null) { child.kill('SIGKILL'); await exited; }
  server.closeAllConnections(); server.close();
  rmSync(profile, { recursive: true, force: true, maxRetries: 5, retryDelay: 200 });
}
for (const s of ['SIGINT', 'SIGTERM']) process.on(s, async () => { await cleanup(); process.exit(2); });

try {
  const url = await new Promise((res, rej) => {
    let buf = '';
    child.stderr.on('data', (d) => { buf += d; const m = buf.match(/DevTools listening on (ws:\S+)/); if (m) res(m[1]); });
    child.on('exit', () => rej(new Error('Chromium did not start: ' + buf)));
    setTimeout(() => rej(new Error('Chromium start timed out')), 30000).unref();
  });
  ws = new WebSocket(url);
  await new Promise((r, j) => { ws.onopen = r; ws.onerror = j; });
  let id = 0; const wait = new Map(); const errors = [];
  ws.onmessage = (e) => {
    const m = JSON.parse(e.data);
    if (m.method === 'Runtime.exceptionThrown') errors.push(m.params.exceptionDetails.exception?.description || m.params.exceptionDetails.text);
    if (!m.id || !wait.has(m.id)) return;
    const [r, j] = wait.get(m.id); wait.delete(m.id);
    m.error ? j(new Error(m.error.message)) : r(m.result);
  };
  const send = (method, params = {}, sessionId) => new Promise((r, j) => { wait.set(++id, [r, j]); ws.send(JSON.stringify({ id, method, params, sessionId })); });
  const { targetId } = await send('Target.createTarget', { url: 'about:blank' });
  const { sessionId: S } = await send('Target.attachToTarget', { targetId, flatten: true });
  const ev = async (expression) => {
    const r = await send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true, userGesture: true }, S);
    if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description || r.exceptionDetails.text);
    return r.result.value;
  };
  const until = async (expr) => { for (let i = 0; i < 200; i++) { if (await ev(expr)) return; await sleep(100); } throw new Error('timed out waiting for ' + expr); };

  const cfg = { gapMs: isD ? 100 : 5, outGain: device ? 0 : 1, seed: 1000 * Number(o.rep) + Number(o.bpm) };
  await send('Runtime.enable', {}, S); await send('Page.enable', {}, S);
  await send('Page.addScriptToEvaluateOnNewDocument', { source: readFileSync(path.join(here, 'tap.js'), 'utf8').replace('__TAP_CFG__', JSON.stringify(cfg)) }, S);
  await send('Page.navigate', { url: base + (isD ? '/examples/web/' : `/bench/${PAGES[o.impl]}?bpm=${o.bpm}`) }, S);
  await until(`document.readyState === 'complete' && !!window.__tap && location.href !== 'about:blank'`); // never press start before the detector is attached
  if (isD) {
    await ev(`(() => { const i = document.getElementById('bpm'); i.value = '${o.bpm}'; i.dispatchEvent(new Event('change'));
      const a = document.getElementById('accent'); if (a.checked) a.click(); document.getElementById('start').click(); })()`);
    await until(`!!(window.__tap.ctx && window.__tap.ready)`);
  } else {
    await ev('window.__tap.ready.then(() => 1)');
    await ev(`document.getElementById('start').click()`);
  }
  await ev('window.__tap.ready.then(() => 1)');
  await sleep(2000);
  if (o.scene === 'bg-audible') await ev(`window.__tap.marker(${o.bpm})`);
  if (bg) { // switch to a new tab; throttling starts after about 10 s in the background, so wait 15 s
    await send('Target.createTarget', { url: base + '/bench/a-interval.html?idle-other-tab' });
    await until(`document.visibilityState === 'hidden'`);
    await sleep(15000);
  }
  if (o.scene === 'busy') await ev('window.__tap.startJank()');
  const post = (k) => ev(`new Promise((r) => { const t = window.__tap; t.rec.port.postMessage('${k}'); r(1); })`);
  const wall0 = Date.now();
  await post('mark');
  const audible = []; // in the bg scenes, ask the browser every 10 s whether it considers the tab audible
  const sw = bg && (await send('Target.getTargets')).targetInfos.find((t) => t.type === 'service_worker' && t.url.endsWith('/sw.js'));
  const swS = sw && (await send('Target.attachToTarget', { targetId: sw.targetId, flatten: true })).sessionId;
  const stopAt = Date.now() + Number(o.seconds) * 1000;
  while (Date.now() < stopAt) {
    if (swS) audible.push((await send('Runtime.evaluate', { awaitPromise: true, returnByValue: true,
      expression: `chrome.tabs.query({}).then((t) => t.find((x) => /bpm=/.test(x.url)).audible)` }, swS)).result.value);
    await sleep(Math.min(10000, stopAt - Date.now()));
  }
  await post('end');
  await until('window.__tap.end !== null');
  const data = await ev(`(() => { const t = window.__tap, c = t.ctx; return { sampleRate: c.sampleRate, baseLatency: c.baseLatency, outputLatency: c.outputLatency,
    state: c.state, visibility: document.visibilityState, mark: t.mark, end: t.end, onsets: t.onsets, calls: t.calls, jank: t.jank, vis: t.vis, states: t.states, ua: navigator.userAgent,
    playing: document.getElementById('start')?.getAttribute('aria-pressed') ?? null }; })()`);
  const ver = await send('Browser.getVersion');
  writeFileSync(o.out, JSON.stringify({ impl: o.impl, bpm: Number(o.bpm), scene: o.scene, rep: Number(o.rep), seconds: Number(o.seconds), device, audible,
    browser: ver.product, os: `${os.type()} ${os.release()}`, cpu: os.cpus()[0].model, load: os.loadavg(), startedAt: new Date(wall0).toISOString(), errors, ...data }));
  console.log('ok', o.out, 'pid', child.pid, 'onsets', data.onsets.length, data.visibility, data.state);
} catch (e) { console.error('FAILED', o.out, e); process.exitCode = 1; } finally { await cleanup(); }
