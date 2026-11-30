const EBADF = 8,
  ENOTCAPABLE = 76;
const badDescriptor = () => EBADF;
const noFilesystem = () => ENOTCAPABLE;
// The core receives ROM and checkpoint bytes directly. No host directories are exposed.
const wasi = {
  fd_fdstat_get: badDescriptor,
  fd_fdstat_set_flags: badDescriptor,
  fd_prestat_get: badDescriptor,
  fd_prestat_dir_name: badDescriptor,
  fd_read: badDescriptor,
  fd_seek: badDescriptor,
  fd_tell: badDescriptor,
  fd_write: badDescriptor,
  path_create_directory: noFilesystem,
  path_filestat_get: noFilesystem,
  path_open: noFilesystem,
  proc_exit(code) {
    throw new Error('模拟内核已停止（' + code + '）。');
  },
};
let compiled;
async function moduleForCore() {
  if (!compiled) {
    compiled = fetch('/core.wasm')
      .then(async (result) => {
        if (!result.ok) throw new Error('无法下载模拟内核。');
        return WebAssembly.compile(await result.arrayBuffer());
      })
      .catch((error) => {
        compiled = null;
        throw error;
      });
  }
  return compiled;
}

function checkRom(bytes) {
  if (bytes.length < 16 || bytes[0] !== 78 || bytes[1] !== 69 || bytes[2] !== 83 || bytes[3] !== 26)
    throw new Error('文件缺少有效的 NES 卡带头。');
  const nes2 = (bytes[7] & 12) === 8;
  function size(lo, hi, unit) {
    return !nes2 ? lo * unit : hi === 15 ? 2 ** (lo >> 2) * (2 * (lo & 3) + 1) : (hi * 256 + lo) * unit;
  }
  const prg = size(bytes[4], bytes[9] & 15, 16384);
  const chr = size(bytes[5], bytes[9] >> 4, 8192);
  if (!prg || bytes.length < 16 + (bytes[6] & 4 ? 512 : 0) + prg + chr)
    throw new Error('卡带数据不完整，无法启动游戏。');
}

export class Cartridge {
  static async open(bytes) {
    checkRom(bytes);
    const module = await moduleForCore();
    const instance = await WebAssembly.instantiate(module, { wasi_snapshot_preview1: wasi });
    const x = instance.exports;
    x._initialize();
    const ptr = x.malloc(bytes.length);
    if (!ptr) throw new Error('浏览器内存不足。');
    new Uint8Array(x.memory.buffer).set(bytes, ptr);
    if (!x.start(ptr, bytes.length)) throw new Error('模拟内核无法加载这张卡带。');
    return new Cartridge(x);
  }
  constructor(exports) {
    this.x = exports;
    this.fps = exports.fps();
    this.rate = exports.rate();
  }
  paint(canvas) {
    const x = this.x,
      w = x.video_w(),
      h = x.video_h();
    if (!w || !h) return;
    if (canvas.width !== w || canvas.height !== h) {
      canvas.width = w;
      canvas.height = h;
    }
    const data = new Uint8ClampedArray(x.memory.buffer, x.video_ptr(), w * h * 4);
    canvas.getContext('2d', { alpha: false }).putImageData(new ImageData(data, w, h), 0, 0);
  }
  capture() {
    const x = this.x,
      n = x.state_size(),
      sram = x.sram_size();
    const ptr = x.malloc(n);
    if (!ptr || !n) throw new Error('无法建立存档。');
    try {
      if (!x.save(ptr, n)) throw new Error('模拟内核未能保存当前进度。');
      const out = new Uint8Array(12 + n + sram);
      out.set([70, 72, 87, 49]);
      const header = new DataView(out.buffer);
      header.setUint32(4, n, true);
      header.setUint32(8, sram, true);
      out.set(new Uint8Array(x.memory.buffer, ptr, n), 12);
      if (sram) out.set(new Uint8Array(x.memory.buffer, x.sram_ptr(), sram), 12 + n);
      return out;
    } finally {
      x.free(ptr);
    }
  }
  restore(buffer) {
    const x = this.x;
    if (buffer.byteLength < 12) throw new Error('存档不完整。');
    const h = new DataView(buffer),
      n = h.getUint32(4, true),
      ram = h.getUint32(8, true);
    if (
      h.getUint32(0) !== 0x46485731 ||
      !n ||
      n + ram !== buffer.byteLength - 12 ||
      ram !== x.sram_size()
    )
      throw new Error('此存档和当前卡带不兼容。');
    const ptr = x.malloc(n);
    if (!ptr) throw new Error('浏览器内存不足。');
    try {
      new Uint8Array(x.memory.buffer).set(new Uint8Array(buffer, 12, n), ptr);
      if (!x.restore(ptr, n)) throw new Error('模拟内核无法读取这份存档。');
      if (ram) new Uint8Array(x.memory.buffer).set(new Uint8Array(buffer, 12 + n, ram), x.sram_ptr());
    } finally {
      x.free(ptr);
    }
  }
}

export class Sound {
  constructor() {
    this.sources = new Set();
    this.next = 0;
  }
  unlock() {
    const Context = window.AudioContext || window.webkitAudioContext;
    if (!Context) return;
    if (!this.ctx) this.ctx = new Context();
    if (this.ctx.state !== 'running') this.ctx.resume().catch(() => {});
  }
  clear() {
    for (const node of this.sources) {
      node.onended = null;
      node.stop();
      node.disconnect();
    }
    this.sources.clear();
    this.next = 0;
  }
  push(game, speed) {
    const ctx = this.ctx,
      x = game.x,
      n = x.audio_n();
    if (!ctx || ctx.state !== 'running' || !n || this.next - ctx.currentTime > 0.18) return;
    const samples = new Int16Array(x.memory.buffer, x.audio_ptr(), n * 2);
    const buf = ctx.createBuffer(2, n, game.rate);
    for (let ch = 0; ch < 2; ch++) {
      const out = buf.getChannelData(ch);
      for (let i = 0; i < n; i++) out[i] = samples[2 * i + ch] / 32768;
    }
    const node = ctx.createBufferSource();
    node.buffer = buf;
    node.playbackRate.value = speed;
    node.connect(ctx.destination);
    const when = Math.max(ctx.currentTime + 0.012, this.next);
    this.next = when + n / game.rate / speed;
    this.sources.add(node);
    node.onended = () => {
      this.sources.delete(node);
      node.disconnect();
    };
    node.start(when);
  }
}
