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

// Compare the original ship area in Star Trail, away from its blinking star and HUD.
const startingArea = (machine) => {
  const frame = pixels(machine);
  const width = machine.x.video_w();
  const rows = [];
  for (let y = 110; y < 132; y++) {
    rows.push(frame.subarray((y * width + 108) * 4, (y * width + 128) * 4));
  }
  return Buffer.concat(rows);
};
const boot = await Cartridge.open(rom);
tick(boot, 30, 0);
const initialShip = startingArea(boot);
tick(boot, 45, 1 << 7);
assert.ok(!startingArea(boot).equals(initialShip), 'the ship moved away from its start position');
new Uint8Array(boot.x.memory.buffer, boot.x.sram_ptr(), 2)[1] = 3; // Valid best score in battery RAM.
boot.x.reset();
tick(boot, 30, 0);
assert.deepEqual(startingArea(boot), initialShip);
assert.equal(new Uint8Array(boot.x.memory.buffer, boot.x.sram_ptr(), 2)[1], 3);
console.log('RESET returns the ship to its starting position and preserves the battery-backed score.');
