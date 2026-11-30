// Run with Node 22+ after rebuilding the browser core.
import assert from 'node:assert/strict';
import {readFile} from 'node:fs/promises';
import {Cartridge} from './static/engine.js';

globalThis.fetch = async (url) => {
  assert.equal(url, '/core.wasm');
  return new Response(await readFile(new URL('./static/core.wasm', import.meta.url)));
};
const rom = await readFile(new URL('../demo/StarTrail.nes', import.meta.url));
const first = await Cartridge.open(rom);
const tick = (machine, count, mask) => {
  for (let i = 0; i < count; i++) machine.x.frame(mask, 0);
};
const pixels = ({x}) => Buffer.from(new Uint8Array(x.memory.buffer, x.video_ptr(), x.video_w() * x.video_h() * 4));
tick(first, 100, 0);
assert.equal(first.x.video_w(), 256);
assert.equal(first.x.video_h(), 240);
assert.ok(new Set(pixels(first)).size > 8);
assert.ok(first.x.audio_n() > 0);
const checkpoint = first.capture();
tick(first, 13, 1 << 7);
const second = await Cartridge.open(rom);
second.restore(checkpoint.buffer);
tick(second, 13, 1 << 7);
assert.deepEqual(pixels(second), pixels(first));
assert.deepEqual(second.capture(), first.capture());
assert.throws(() => second.restore(checkpoint.buffer.slice(1)));
console.log('WebAssembly game, video, audio and deterministic checkpoint round trip passed.');
