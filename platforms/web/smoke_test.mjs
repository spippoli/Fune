// SPDX-License-Identifier: MPL-2.0
// Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
// The WebAssembly module runs under Node: boots, draws every profile, takes actions. Run after build.sh.
import { createRequire } from 'node:module';
import { readFileSync } from 'node:fs';
import assert from 'node:assert/strict';
const require = createRequire(import.meta.url);
const M = await require('./dist/kreisel.js')();
const cache = {};
const c = (n, r, a) => (cache[n + r + a] ??= M.cwrap(n, r, a));
const n = c('kw_profile_count', 'number', [])();
assert(n >= 5);
for (let i = 0; i < n; i++) {
  assert(c('kw_init', 'number', ['number', 'number'])(i, 0));
  const w = c('kw_w', 'number', [])(), h = c('kw_h', 'number', [])();
  const frame = c('kw_frame', 'number', ['number']);
  frame(0); frame(100);
  const p = c('kw_rgba', 'number', [])();
  const px = new Uint32Array(M.HEAPU8.buffer, p, w * h);
  assert(px[0] >>> 24 === 255 && px.some(v => v !== px[0]), 'a frame has content');
}
const id = c('kw_action_id', 'number', ['number']);
c('kw_init', 'number', ['number', 'number'])(1, 1);   // fm1, light
const act = c('kw_action', null, ['number', 'number', 'number', 'number']);
assert.equal(c('kw_page', 'number', [])(), 0);
act(id(12), c('kw_group_id', 'number', ['number'])(4), 0, 10);   // hold FX
act(id(13), c('kw_group_id', 'number', ['number'])(4), 0, 60);   // release: opens FX
assert.equal(M.UTF8ToString(c('kw_page_name', 'number', [])()), 'FX');
c('kw_init', 'number', ['number', 'number'])(1, 0);
act(id(12), c('kw_group_id', 'number', ['number'])(0), 0, 10); act(id(13), c('kw_group_id', 'number', ['number'])(0), 0, 60);   // it starts on HOME: tap SEQ
act(id(18), 3, 0, 5);                                              // key 4 toggles a step (on the piano roll: the step in hand follows)
assert.equal(c('kw_step', 'number', ['number'])(4), 1);                // ... and the key that plays its note (C4) is lit
// the synth page (SEL) speaks its engine's labels from K1: ANALOG's rows
c('kw_init', 'number', ['number', 'number'])(1, 0);
act(id(12), c('kw_group_id', 'number', ['number'])(2), 0, 10); act(id(13), c('kw_group_id', 'number', ['number'])(2), 0, 60);
const lab = i => M.UTF8ToString(c('kw_label', 'number', ['number'])(i));
assert.equal(lab(0), 'PITCH');   // ANALOG's, from K1 (the engine: ALGORITHM)
assert.deepEqual([0, 1, 2, 3, 4, 5, 6, 7].map(lab), ['PITCH', 'GLIDE', 'DTN', 'SYNC', 'WAVE1', 'LVL1', 'WAVE2', 'LVL2']);
c('kw_set_profile', 'number', ['number'])(0);
assert.equal(c('kw_w', 'number', [])(), 320);

// sound: the audio module (as the worklet runs it) renders offline from the app's bytes and the queued notes
const A = (await WebAssembly.instantiate(readFileSync(new URL('./dist/kreisel_audio.wasm', import.meta.url)), {})).instance.exports;
A._initialize?.(); A.ka_init(48000);
const sync = () => {
  const size = c('kw_app_size', 'number', [])();
  assert.equal(A.ka_app_size(), size, 'the UI and audio modules agree on the KApp layout');
  new Uint8Array(A.memory.buffer, A.ka_app_ptr(), size).set(new Uint8Array(M.HEAPU8.buffer, c('kw_app_ptr', 'number', [])(), size));
  A.ka_sync();
};
const energy = (frames) => {   // renders in the worklet's 128-frame quanta; the sum of |sample|
  let e = 0;
  for (let done = 0; done < frames; done += 128) { const f = new Float32Array(A.memory.buffer, A.ka_render(128), 256); for (const v of f) e += Math.abs(v); }
  return e;
};
const takeNote = c('kw_take_note', 'number', []);
c('kw_init', 'number', ['number', 'number'])(1, 0);
sync();
assert(energy(4800) < 1e-3, 'silent with nothing playing');
// a sequenced step sounds when the transport plays
act(id(12), c('kw_group_id', 'number', ['number'])(0), 0, 10); act(id(13), c('kw_group_id', 'number', ['number'])(0), 0, 60);
act(id(18), 0, 0, 100);
act(id(8), 0, 0, 200);   // PLAY
assert.equal(c('kw_playing', 'number', [])(), 1);
sync();
assert(energy(48000) > 1, 'a playing step makes sound');
assert.equal(A.ka_playing(), 1);
assert(A.ka_step() >= 0, 'the sample clock has a playhead');
act(id(8), 0, 0, 300); sync();   // STOP
energy(48000 * 2);
assert(energy(4800) < 1e-3, 'silent again after stop (and the tail)');
// a live key note (the FM-1's key on the ROLL page) reaches the audio through the core's note queue
let roll = false;
for (let i = 0; i < 8 && !roll; i++) {   // SEQ again steps through its pages until ROLL
  act(id(12), c('kw_group_id', 'number', ['number'])(0), 0, 1000 + i * 100); act(id(13), c('kw_group_id', 'number', ['number'])(0), 0, 1050 + i * 100);
  roll = M.UTF8ToString(c('kw_page_name', 'number', [])()) === 'ROLL';
}
assert(roll, 'reached the ROLL page');
while (takeNote() >= 0);
act(id(22), 5, 1, 5000);   // key 6 down
const nv = takeNote();
assert(nv >= 0 && (nv & 255) > 0, 'a key on ROLL queues a note on');
sync(); A.ka_note(nv >> 16, (nv >> 8) & 255, nv & 255, 1);
assert(energy(9600) > 1, 'the live note sounds');
A.ka_note(nv >> 16, (nv >> 8) & 255, 0, 0);
console.log('kreisel web smoke test: OK');
{ // SAVE: the browser's store; a song saved through the SAVE page comes back after a fresh start
  const kept = {};
  M.kreiselStored = (k, i, bytes, latest) => { kept[k + '.' + i] = bytes; kept.latest = latest; };
  c('kw_init', 'number', ['number', 'number'])(0, 0);
  c('kw_store_start', 'number', ['number'])(-1);
  const act2 = c('kw_action', null, ['number', 'number', 'number', 'number']);
  act2(id(19), 0, 0, 1000);                       // SAVE: the page, SONG
  act2(id(11), 1, 1, 1010);                       // K2 arms SAVE
  act2(id(17), 1, 0, 1020);                       // OCT+: the NAME screen
  act2(id(17), 1, 0, 1030);                       // OCT+: written
  assert(kept['0.0'] && kept['0.0'].length > 10 && kept.latest === 0, 'the song reached the page');
  c('kw_init', 'number', ['number', 'number'])(0, 0);
  M.HEAPU8.set(kept['0.0'], c('kw_store_slot', 'number', ['number', 'number'])(0, 0));
  c('kw_store_put', null, ['number', 'number', 'number'])(0, 0, kept['0.0'].length);
  assert.equal(c('kw_store_start', 'number', ['number'])(0), 0, 'loaded at start');
  console.log('web store ok (' + kept['0.0'].length + ' bytes)');
}
