// Copyright 2026 MusicAdept
// SPDX-License-Identifier: Apache-2.0
//
// node drive.mjs <bpm> <seconds> <headless 0|1> <logfile>
// Plays the metronome in a real browser window while something else records it. Use run.sh for both.
// Headless Chromium shows the page as playing but sends nothing to the speakers, so record with headless 0.
// Headless 1 is for trying the script; it also passes --mute-audio.
//
// Environment variables:
//   PLAYWRIGHT  path to index.mjs of playwright-core; by default the installed package playwright-core
//   CHROME      Chromium executable; by default Playwright's own
//   PAGE_URL    page to play, default http://127.0.0.1:8000/examples/web/ (start the server first, see examples/web)
import { appendFileSync } from 'node:fs';
import { pathToFileURL } from 'node:url';

const [bpm, seconds, headless, logFile] = [Number(process.argv[2]), Number(process.argv[3]), process.argv[4] === '1', process.argv[5]];
if (!bpm || !seconds || !logFile) { console.error('usage: node drive.mjs <bpm> <seconds> <headless 0|1> <logfile>'); process.exit(2); }
const { chromium } = await import(process.env.PLAYWRIGHT ? pathToFileURL(process.env.PLAYWRIGHT).href : 'playwright-core');
const log = (...a) => {
  const line = `[${new Date().toISOString()}] ` + a.map((x) => (typeof x === 'string' ? x : JSON.stringify(x))).join(' ');
  console.log(line);
  appendFileSync(logFile, line + '\n');
};

// The last three switches keep the page active when another window covers it
const browser = await chromium.launch({ executablePath: process.env.CHROME || undefined, headless, args: [
  '--autoplay-policy=no-user-gesture-required', '--disable-backgrounding-occluded-windows', '--disable-renderer-backgrounding',
  '--disable-background-timer-throttling', ...(headless ? ['--mute-audio'] : [])] });
let failed = false;
try {
  log('browser', browser.version(), 'headless', headless);
  const page = await browser.newPage({ viewport: { width: 900, height: 700 } });
  page.on('pageerror', (e) => { failed = true; log('page error', String(e)); });
  page.on('console', (m) => { if (m.type() === 'error') { failed = true; log('console error', m.text()); } });
  await page.goto(process.env.PAGE_URL || 'http://127.0.0.1:8000/examples/web/', { waitUntil: 'networkidle' });
  await page.fill('#bpm', String(bpm));
  await page.dispatchEvent('#bpm', 'change');
  await page.uncheck('#accent');
  const state = () => page.evaluate(() => ({
    playing: document.getElementById('start').getAttribute('aria-pressed'), beats: document.getElementById('count').textContent,
    status: document.getElementById('status').textContent }));
  await page.click('#start');
  // Give up early if the page does not get going (for example because metronome.wasm is missing)
  const giveUp = Date.now() + 15000;
  while (Number((await state()).beats) < 1) {
    const s = await state();
    if (s.playing !== 'true' || Date.now() > giveUp) throw new Error('the page did not start playing: ' + JSON.stringify(s));
    await page.waitForTimeout(100);
  }
  const end = Date.now() + seconds * 1000;
  while (Date.now() < end) {
    await page.waitForTimeout(Math.min(30000, end - Date.now()));
    const s = await state();
    log('playing', s);
    if (s.playing !== 'true') throw new Error('the page stopped playing');
  }
  await page.click('#start');
  await page.waitForTimeout(500);
  log('stopped', await state());
} catch (e) {
  failed = true;
  log('failed', String(e));
} finally {
  await browser.close().catch(() => {});
}
process.exit(failed ? 1 : 0);
