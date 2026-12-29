// Copyright 2026 MusicAdept
// SPDX-License-Identifier: Apache-2.0
//
// node environment.mjs <output file>: the machine, the versions and every parameter of the comparison
import os from 'node:os';
import { createHash } from 'node:crypto';
import { execFileSync } from 'node:child_process';
import { existsSync, readFileSync, writeFileSync } from 'node:fs';
import { CONFIG, FLAGS } from './config.mjs';

const run = (cmd, ...args) => { try { return execFileSync(cmd, args, { encoding: 'utf8', stdio: ['ignore', 'pipe', 'ignore'] }).trim(); } catch { return null; } };
const mac = process.platform === 'darwin';
const here = (p) => new URL(p, import.meta.url);
const sha256 = (f) => (existsSync(f) ? createHash('sha256').update(readFileSync(f)).digest('hex') : null);
const output = mac ? JSON.parse(run('system_profiler', 'SPAudioDataType', '-json') || '{}').SPAudioDataType?.flatMap((x) => x._items || []).find((x) => x.coreaudio_default_audio_output_device) : null;

writeFileSync(process.argv[2], JSON.stringify({
  date: new Date().toISOString(),
  model: mac ? run('sysctl', '-n', 'hw.model') : null, cpu: os.cpus()[0].model, cores: os.cpus().length, memoryGiB: Math.round(os.totalmem() / 2 ** 30),
  os: mac ? `macOS ${run('sw_vers', '-productVersion')} (${run('sw_vers', '-buildVersion')})` : `${os.type()} ${os.release()}`,
  power: mac ? run('pmset', '-g', 'batt')?.match(/'(.+)'/)?.[1] : null,
  outputDevice: output ? { transport: output.coreaudio_device_transport, sampleRate: output.coreaudio_device_srate } : null, // no device name: it may contain a person's name
  chrome: run(process.env.CHROME, '--version'), node: process.version, python: run('python3', '--version'),
  config: CONFIG, chromeFlags: FLAGS,
  sha256: {
    'worklet.js': sha256(process.env.ENGINE_WORKLET || here('../../../examples/web/worklet.js')),
    'metronome.wasm': sha256(process.env.ENGINE_WASM || here('../../../wasm/metronome.wasm')),
    ...Object.fromEntries(['config.mjs', 'drive.mjs', 'tap.js', 'pages/click.js', 'pages/a-interval.html', 'pages/b-self-correcting.html', 'pages/c-lookahead.html', 'pages/d-engine.html'].map((f) => [f, sha256(here(f))])),
  },
}, null, 2) + '\n');
