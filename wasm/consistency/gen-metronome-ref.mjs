// Copyright 2026 MusicAdept
// SPDX-License-Identifier: Apache-2.0
//
// Renders the reference for the consistency test with the natively compiled core.
//
//   node wasm/consistency/gen-metronome-ref.mjs     writes to wasm/consistency/out/
//
// Compiles src/metronome_core.cpp and metronome_ref.cpp with the local C++ compiler, renders every setup in cases.mjs and
// stores the samples as <name>.f32.gz (little-endian float32) and the beats in expected.json.
//
// Environment variables:
//   CXX                      compiler (name or path only, no arguments); default clang++, or c++ if there is none
//   METRONOME_REF_OUT        output directory
//   METRONOME_REF_CXXFLAGS   extra compiler flags, e.g. -ffp-contract=off
import { execFileSync } from 'node:child_process';
import { mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { gzipSync } from 'node:zlib';
import { CASES, framesOf, positionsOf, soundsOf, stepsOf } from './cases.mjs';

const here = fileURLToPath(new URL('.', import.meta.url));
const root = join(here, '../..');
const outDir = process.env.METRONOME_REF_OUT || join(here, 'out');
const extraFlags = (process.env.METRONOME_REF_CXXFLAGS || '').split(' ').filter(Boolean);
const tmp = mkdtempSync(join(tmpdir(), 'metronome-ref-'));
const CHUNK = 4096;

function findCompiler() {
  if (process.env.CXX) return process.env.CXX;
  try {
    execFileSync('clang++', ['--version'], { stdio: 'ignore' });
    return 'clang++';
  } catch {
    return 'c++';
  }
}

try {
  const cxx = findCompiler();
  const bin = join(tmp, process.platform === 'win32' ? 'metronome_ref.exe' : 'metronome_ref');
  const flags = ['-std=c++17', '-O2', '-Wall', '-Wextra'];
  execFileSync(cxx, [...flags, ...extraFlags, `-I${join(root, 'include')}`, join(here, 'metronome_ref.cpp'), join(root, 'src/metronome_core.cpp'), '-o', bin], { stdio: 'inherit' });
  const compiler = execFileSync(cxx, ['--version']).toString().split('\n')[0];
  const arch = process.arch;

  mkdirSync(outDir, { recursive: true });
  const expected = { generatedBy: 'gen-metronome-ref.mjs', compiler, arch, flags: [...flags.slice(0, 2), ...extraFlags].join(' '), chunk: CHUNK, cases: {} };
  for (const c of CASES) {
    const lines = [`rate ${c.rate}`];
    soundsOf(c).forEach((pcm, slot) => {
      const p = join(tmp, `${c.name}-slot${slot}.f32`);
      writeFileSync(p, Buffer.from(pcm.buffer, pcm.byteOffset, pcm.byteLength));
      lines.push(`slot ${slot} ${p}`);
    });
    if (c.api === 'legacy') {
      const subs = positionsOf(c);
      lines.push(`legacy ${c.bpm} ${c.beats} ${c.unit} ${c.accent ? 1 : 0} ${subs.length} ${subs.join(' ')}`.trim());
    } else {
      const steps = stepsOf(c);
      lines.push(`pattern ${c.bpm} ${c.beats} ${c.unit} ${c.beats} ${steps.length}`);
      for (const s of steps) lines.push(`step ${s[0]} ${s[1]} ${s[2]} ${s[3]}`); // JavaScript prints the shortest form that strtod reads back as the same double
    }
    lines.push(`frames ${framesOf(c)}`, `chunk ${CHUNK}`);
    const spec = join(tmp, `${c.name}.spec`);
    const pcmOut = join(tmp, `${c.name}.f32`);
    const evOut = join(tmp, `${c.name}.events`);
    writeFileSync(spec, lines.join('\n') + '\n');
    execFileSync(bin, [spec, pcmOut, evOut], { stdio: 'inherit' });
    const pcm = readFileSync(pcmOut);
    const gz = gzipSync(pcm, { level: 9 });
    writeFileSync(join(outDir, `${c.name}.f32.gz`), gz);
    const events = readFileSync(evOut, 'utf8').trim().split('\n').filter(Boolean).map((l) => l.split(' ').map(Number));
    expected.cases[c.name] = { frames: pcm.length / 4, events };
    console.log(`${c.name}: ${pcm.length / 4} frames, ${events.length} beats, ${gz.length} bytes`);
  }
  writeFileSync(join(outDir, 'expected.json'), JSON.stringify(expected, null, 1) + '\n');
} finally {
  rmSync(tmp, { recursive: true, force: true });
}
