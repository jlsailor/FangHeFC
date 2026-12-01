import { Cartridge, Sound } from './engine.js';
import { wireControls, clearInput, playerMasks } from './controls.js';
const $ = (id) => document.getElementById(id);
const sound = new Sound();
const speeds = [0.25, 0.5, 0.75, 1, 1.25, 1.5, 2, 3, 4];
let view = 'gate',
  work = false,
  current = null,
  catalog = [],
  skipped = 0;
let paused = true,
  veiled = false,
  muted = false,
  speed = 1,
  last = 0,
  debt = 0;
let reloginView = 'library';
try {
  muted = localStorage.getItem('fanghe.mute') === '1';
  $('nested').checked = localStorage.getItem('fanghe.recursive') !== '0';
} catch {}
const errText = (err) => err?.message || '操作未完成，请再试一次。';
function msg(text = '') {
  $('message').textContent = text;
}
function quiet() {
  sound.clear();
  clearInput();
  last = 0;
  debt = 0;
}
function go(next) {
  view = next;
  quiet();
  for (const id of ['gate', 'library', 'player']) $(id).hidden = next !== id;
  $('nav').hidden = next === 'gate';
  $('password').required = next === 'gate';
  document.title = next === 'player' && current ? current.title + ' · 方盒 FC' : '方盒 FC · 游戏库';
  msg();
}
function setPause(flag) {
  paused = flag;
  quiet();
  $('pause').textContent = paused ? '继续' : '暂停';
  $('curtain').hidden = !paused;
  if (!paused) sound.unlock();
}
function setBusy(flag) {
  work = flag;
  for (const id of ['rescan', 'back', 'reset', 'save', 'load', 'logout', 'settings', 'navLib', 'resume'])
    $(id).disabled = flag;
  $('login').querySelector('button').disabled = flag;
}
async function task(fn) {
  if (work) return;
  setBusy(true);
  msg();
  try {
    await fn();
  } catch (err) {
    if (view === 'gate') $('loginMsg').textContent = errText(err);
    else msg(errText(err));
  } finally {
    setBusy(false);
  }
}
async function api(path, method = 'GET', body, headers = {}) {
  const resp = await fetch('/api/' + path, {
    method,
    body,
    headers: { 'X-Fanghe': '1', ...headers },
    cache: 'no-store',
  });
  if (resp.ok) return resp;
  if (resp.status === 401 && path !== 'login' && view !== 'gate') {
    reloginView = view;
    setPause(true);
    go('gate');
  }
  let error;
  try {
    error = (await resp.json()).error;
  } catch {}
  throw new Error(error || 'NAS 请求失败（' + resp.status + '）。');
}
function render() {
  const query = $('search').value.toLocaleLowerCase().trim();
  const matches = catalog.filter(
    (g) =>
      ($('nested').checked || !g.folder) &&
      [g.name, g.archive, g.member].some((part) => part && part.toLocaleLowerCase().includes(query)),
  );
  $('totals').textContent =
    '共 ' +
    catalog.length +
    ' 张卡带' +
    (matches.length !== catalog.length ? ' · 当前显示 ' + matches.length + ' 张' : '') +
    (skipped ? ' · ' + skipped + ' 个目录无法读取' : '');
  const list = $('games');
  list.replaceChildren();
  if (!matches.length) {
    const p = document.createElement('p');
    p.className = 'empty';
    p.textContent = query
      ? '没有匹配的卡带。试试文件名中的其他文字。'
      : '当前目录没有可玩的卡带。可以加入 .nes 文件或游戏 ZIP。';
    list.append(p);
  }
  const frag = document.createDocumentFragment();
  for (const game of matches) {
    const row = document.createElement('button');
    row.className = 'game';
    const icon = document.createElement('span');
    icon.className = 'cart';
    icon.textContent = game.archive ? 'ZIP' : 'FC';
    const body = document.createElement('span'),
      name = document.createElement('strong'),
      folder = document.createElement('small');
    name.textContent = game.demo ? '拾星 · Star Trail' : game.name.replace(/\.nes$/i, '');
    const source = game.archive ? game.archive + ' › ' + game.member : game.name;
    folder.textContent = game.demo ? '随附试玩卡带' : (game.folder || '根目录') + ' / ' + source;
    const arrow = document.createElement('span');
    arrow.className = 'play';
    arrow.textContent = '▶';
    arrow.setAttribute('aria-hidden', 'true');
    body.append(name, folder);
    row.append(icon, body, arrow);
    row.onclick = () => {
      if (!work) {
        sound.unlock();
        task(() => start(game, name.textContent));
      }
    };
    frag.append(row);
  }
  list.append(frag);
  $('resume').hidden = !current;
}
async function refresh(scan = false) {
  const result = await (await api(scan ? 'rescan' : 'games', scan ? 'POST' : 'GET')).json();
  catalog = result.games;
  skipped = result.skipped;
  const notices = result.zipNotices || [];
  $('zipNotices').hidden = !notices.length;
  $('zipSummary').textContent = notices.length + ' 个 ZIP 有扫描提示';
  $('zipIssues').replaceChildren(
    ...notices.map(({ file, message }) => {
      const row = document.createElement('li');
      row.textContent = file + ' · ' + message;
      return row;
    }),
  );
  render();
}
function syncStatus(text) {
  $('sync').textContent = text;
}
function whenSaved(unix) {
  return new Date(unix * 1000).toLocaleString(undefined, {
    month: 'numeric',
    day: 'numeric',
    hour: '2-digit',
    minute: '2-digit',
  });
}
async function readState(game) {
  const res = await api('state/' + game.hash);
  if (res.status === 204) return null;
  const version = Number((res.headers.get('ETag') || '').replaceAll('"', ''));
  if (!Number.isSafeInteger(version) || version < 1) throw new Error('服务器返回了无效的存档版本。');
  return { version, time: Number(res.headers.get('X-Saved-At')), bytes: await res.arrayBuffer() };
}
async function saveState() {
  if (!current) return;
  const game = current,
    payload = game.machine.capture();
  syncStatus('正在同步到 NAS…');
  try {
    const res = await api('state/' + game.hash, 'PUT', payload, {
      'Content-Type': 'application/octet-stream',
      'If-Match': '"' + game.version + '"',
    });
    const saved = await res.json();
    game.version = saved.revision;
    game.dirty = false;
    syncStatus('已同步到 NAS · ' + whenSaved(saved.updated));
  } catch (err) {
    syncStatus('未同步 · ' + errText(err));
    throw err;
  }
}
async function start(game, title) {
  if (current?.id === game.id) {
    showGame();
    return;
  }
  if (current?.dirty) await saveState();
  msg('正在加载卡带…');
  const rom = await api('rom/' + game.id);
  const hash = rom.headers.get('X-Game-Hash');
  const machine = await Cartridge.open(new Uint8Array(await rom.arrayBuffer()));
  const next = { id: game.id, title, hash, machine, version: 0, dirty: false };
  const state = await readState(next);
  if (state) {
    machine.restore(state.bytes);
    next.version = state.version;
  }
  current = next;
  $('resume').hidden = false;
  syncStatus(
    state ? '已读取 NAS 存档 · ' + whenSaved(state.time) : '首次游玩。点击“同步存档”可在其他设备继续。',
  );
  showGame();
}
function showGame() {
  $('gameName').textContent = current.title;
  go('player');
  setPause(false);
  $('screen').focus({ preventScroll: true });
}
async function leaveGame() {
  if (view !== 'player') return;
  setPause(true);
  if (current?.dirty) await saveState();
  go('library');
  render();
}
async function loadState() {
  if (!current) return;
  if (current.dirty && !window.confirm('用 NAS 上的存档替换当前游戏进度？')) return;
  const state = await readState(current);
  if (!state) {
    syncStatus('这张卡带还没有 NAS 存档。');
    return;
  }
  current.machine.restore(state.bytes);
  current.version = state.version;
  current.dirty = false;
  quiet();
  syncStatus('已读取 NAS 存档 · ' + whenSaved(state.time));
  // A restored framebuffer is produced by the next simulated frame.
  setPause(false);
  $('screen').focus({ preventScroll: true });
}
function run(now) {
  if (
    view === 'player' &&
    current &&
    !paused &&
    !work &&
    !veiled &&
    !$('prefs').open &&
    !document.hidden
  ) {
    try {
      const game = current.machine,
        step = 1000 / game.fps;
      debt += last ? Math.min(90, now - last) * speed : step;
      last = now;
      let count = 0;
      while (debt >= step && count < 24) {
        game.x.frame(...playerMasks(game.fps));
        if (!muted) sound.push(game, speed);
        debt -= step;
        count++;
      }
      if (count) {
        game.paint($('screen'));
        current.dirty = true;
      }
    } catch (err) {
      setPause(true);
      msg('游戏已暂停。' + errText(err));
    }
  } else {
    last = 0;
    debt = 0;
  }
  requestAnimationFrame(run);
}
function setSpeed(value) {
  speed = value;
  $('speed').value = String(speed);
  sound.clear();
  debt = 0;
}
function hide() {
  veiled = !veiled;
  quiet();
  $('veil').hidden = !veiled;
  document.querySelector('main').inert = veiled;
  document.querySelector('header').inert = veiled;
  if (veiled) {
    document.title = '已隐藏';
    $('reveal').focus();
    if (document.fullscreenElement) document.exitFullscreen().catch(() => {});
  } else {
    document.title = current.title + ' · 方盒 FC';
    $('screen').focus();
    if (!paused) sound.unlock();
  }
}
async function fullscreen() {
  if (document.fullscreenElement) await document.exitFullscreen();
  else if ($('station').requestFullscreen) await $('station').requestFullscreen();
  else msg('当前浏览器未提供此页面的全屏模式。');
}
function handle(action) {
  if (work || view !== 'player' || !current) return;
  switch (action) {
    case 'pause':
      setPause(!paused);
      $('screen').focus();
      break;
    case 'reset':
      current.machine.x.reset();
      current.dirty = true;
      setPause(false);
      syncStatus('游戏已复位 · 当前进度尚未同步');
      $('screen').focus({ preventScroll: true });
      break;
    case 'hide':
      hide();
      break;
    case 'library':
      task(leaveGame);
      break;
    case 'save':
      task(saveState);
      break;
    case 'load':
      task(loadState);
      break;
    case 'mute':
      muted = !muted;
      sound.clear();
      if (!muted) sound.unlock();
      try {
        localStorage.setItem('fanghe.mute', muted ? '1' : '0');
      } catch {}
      $('mute').textContent = muted ? '开启声音' : '静音';
      break;
    case 'full':
      fullscreen().catch((err) => msg(errText(err)));
      break;
    case 'normal':
      setSpeed(1);
      break;
    case 'faster':
      setSpeed(speeds[Math.min(speeds.length - 1, speeds.indexOf(speed) + 1)]);
      break;
    case 'slower':
      setSpeed(speeds[Math.max(0, speeds.indexOf(speed) - 1)]);
      break;
  }
}
for (const n of speeds) $('speed').add(new Option(n + '×', n));
setSpeed(1);
$('mute').textContent = muted ? '开启声音' : '静音';
$('speed').onchange = () => {
  setSpeed(Number($('speed').value));
  $('screen').focus();
};
for (const id of ['pause', 'reset', 'mute', 'save', 'load', 'full']) $(id).onclick = () => handle(id);
$('hideGame').onclick = $('reveal').onclick = () => handle('hide');
$('curtain').onclick = () => handle('pause');
$('screen').tabIndex = -1;
$('search').oninput = render;
$('nested').onchange = () => {
  try {
    localStorage.setItem('fanghe.recursive', $('nested').checked ? '1' : '0');
  } catch {}
  render();
};
$('rescan').onclick = () =>
  task(async () => {
    await refresh(true);
    msg('已重新扫描游戏目录。');
  });
$('back').onclick = $('navLib').onclick = () => task(leaveGame);
$('resume').onclick = () => {
  if (current) showGame();
};
const openPrefs = wireControls({
  canPlay: () => view === 'player' && !work,
  isHidden: () => veiled,
  handle,
});
$('settings').onclick = () => {
  quiet();
  openPrefs();
};
$('login').onsubmit = (e) => {
  e.preventDefault();
  task(async () => {
    $('loginMsg').textContent = '';
    await api('login', 'POST', JSON.stringify({ password: $('password').value }), {
      'Content-Type': 'application/json',
    });
    $('password').value = '';
    await refresh();
    go(reloginView);
    if (reloginView === 'player' && current) setPause(true);
  });
};
$('logout').onclick = () =>
  task(async () => {
    if (current?.dirty) {
      setPause(true);
      await saveState();
    }
    await api('logout', 'POST');
    current = null;
    catalog = [];
    $('games').replaceChildren();
    $('search').value = '';
    reloginView = 'library';
    go('gate');
    $('loginMsg').textContent = '';
  });
document.addEventListener('visibilitychange', () => {
  if (document.hidden && view === 'player') setPause(true);
});
document.addEventListener('fullscreenchange', () => {
  const inStation = document.fullscreenElement === $('station');
  $('full').textContent = inStation ? '退出全屏' : '全屏';
  if (inStation) $('station').append($('reset'));
  else $('pause').after($('reset'));
});
requestAnimationFrame(run);
task(async () => {
  try {
    await refresh();
    go('library');
  } catch (err) {
    go('gate');
    if (errText(err) !== '请登录方盒 FC。') $('loginMsg').textContent = errText(err);
  }
});
