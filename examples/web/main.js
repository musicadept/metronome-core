// Copyright 2026 MusicAdept
// SPDX-License-Identifier: Apache-2.0
import { SUBDIVISIONS, clampBpm } from './metronome-web.mjs';
import { createPlayer, unsupportedReason } from './metronome-audio.mjs';

const $ = (id) => document.getElementById(id);
let beatsPlayed = 0;

const player = createPlayer({
  onBeat(index) {
    beatsPlayed++;
    $('count').textContent = String(beatsPlayed);
    [...$('lights').children].forEach((light, i) => light.classList.toggle('on', i === index));
  },
  onError(message) {
    showPlaying(false);
    $('status').textContent = message;
  },
});

function settings() {
  const [beats, unit] = $('meter').value.split('/').map(Number);
  return {
    bpm: clampBpm($('bpm').value) ?? 120, beats, unit,
    accent: $('accent').checked,
    positions: SUBDIVISIONS.find((s) => s.id === $('subdivision').value).positions,
  };
}

function drawLights() {
  $('lights').replaceChildren(...Array.from({ length: settings().beats }, () => document.createElement('span')));
}

function showPlaying(on) {
  $('start').textContent = on ? 'Stop' : 'Start';
  $('start').setAttribute('aria-pressed', String(on));
  $('status').textContent = '';
  if (!on) drawLights();
}

$('start').addEventListener('click', () => {
  if (player.playing) {
    player.stop();
    showPlaying(false);
  } else {
    beatsPlayed = 0;
    showPlaying(true);
    player.start(settings());
  }
});

for (const id of ['bpm', 'meter', 'subdivision', 'accent']) {
  $(id).addEventListener('change', () => {
    $('bpm').value = String(settings().bpm);
    drawLights();
    if (player.playing) player.start(settings());
  });
}

drawLights();
const reason = unsupportedReason();
if (reason) {
  $('start').disabled = true;
  $('status').textContent = reason;
}
