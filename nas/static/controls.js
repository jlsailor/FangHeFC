const names = {
  up: '上',
  down: '下',
  left: '左',
  right: '右',
  a: 'A',
  b: 'B',
  select: 'Select',
  start: 'Start',
  turboA: 'A 连发',
  turboB: 'B 连发',
};
const actionNames = {
  library: '游戏库',
  pause: '暂停',
  reset: '复位游戏',
  save: '同步存档',
  load: '读取存档',
  slower: '减速',
  faster: '加速',
  normal: '原速',
  mute: '静音',
  hide: '隐藏 / 恢复',
  full: '全屏',
};
const padMap = {
  up: 12,
  down: 13,
  left: 14,
  right: 15,
  a: 0,
  b: 2,
  select: 8,
  start: 9,
  turboA: 1,
  turboB: 3,
};
const defaults = {
  actions: {
    library: 'Ctrl+KeyL',
    pause: 'F2',
    reset: 'Shift+KeyR',
    save: 'F5',
    load: 'F8',
    slower: 'F3',
    faster: 'F4',
    normal: 'F1',
    mute: 'KeyM',
    hide: 'Ctrl+Shift+F10',
    full: 'KeyF',
  },
  p1: {
    up: 'ArrowUp',
    down: 'ArrowDown',
    left: 'ArrowLeft',
    right: 'ArrowRight',
    a: 'KeyX',
    b: 'KeyZ',
    select: 'Tab',
    start: 'Enter',
    turboA: 'KeyC',
    turboB: 'KeyV',
  },
  p2: {
    up: 'KeyW',
    down: 'KeyS',
    left: 'KeyA',
    right: 'KeyD',
    a: 'KeyK',
    b: 'KeyJ',
    select: 'KeyU',
    start: 'KeyI',
    turboA: 'KeyO',
    turboB: 'KeyP',
  },
  pad1: padMap,
  pad2: padMap,
};
const bits = { b: 0, select: 2, start: 3, up: 4, down: 5, left: 6, right: 7, a: 8 };
const $ = (id) => document.getElementById(id);
const storeKey = 'fanghe.controls.1';
let saved = {};
try {
  saved = JSON.parse(localStorage.getItem(storeKey)) || {};
} catch {}
const bindings = {};
for (const [group, base] of Object.entries(defaults)) {
  bindings[group] = { ...base };
  for (const key of Object.keys(base)) {
    const value = saved[group]?.[key];
    if (typeof value === typeof base[key]) bindings[group][key] = value;
  }
}
// Keep an existing custom action that already used the new default shortcut.
if (saved.actions?.reset === undefined && Object.values(saved.actions || {}).includes(defaults.actions.reset)) {
  bindings.actions.reset = '';
}
const rates = [0, 1].map((p) =>
  ['a', 'b'].map((_, i) => Math.max(1, Math.min(25, Number(saved.hz?.[p]?.[i]) || 10))),
);
const held = new Set(),
  fingers = new Map(),
  tapped = new Set(),
  phase = [
    [0, 0],
    [0, 0],
  ];
let capture = null,
  padLoop = 0;
function persist() {
  try {
    localStorage.setItem(storeKey, JSON.stringify({ ...bindings, hz: rates }));
  } catch {
    $('keyHint').textContent = '此浏览器无法保存偏好，键位仅在本次有效。';
  }
}
function chord(e) {
  return [e.ctrlKey && 'Ctrl', e.altKey && 'Alt', e.shiftKey && 'Shift', e.metaKey && 'Meta', e.code]
    .filter(Boolean)
    .join('+');
}
function label(v) {
  return typeof v === 'number'
    ? v < 0
      ? '—'
      : '键 ' + v
    : v.replaceAll('Key', '').replace('Arrow', '') || '—';
}
function pads() {
  try {
    return Array.from(navigator.getGamepads?.() || []).filter(Boolean);
  } catch {
    return [];
  }
}
function bind(value) {
  if (!capture) return;
  const group = $('group').value,
    key = capture;
  if (value !== '' && value !== -1) {
    const others =
      group === 'actions' || group === 'p1' || group === 'p2' ? ['actions', 'p1', 'p2'] : [group];
    if (
      others.some((g) =>
        Object.entries(bindings[g]).some(([k, v]) => (g !== group || k !== key) && v === value),
      )
    ) {
      $('keyHint').textContent = '这个键已经分配。按其他键，或按 Esc 取消。';
      return;
    }
  }
  bindings[group][key] = value;
  capture = null;
  persist();
  renderPrefs();
}
function renderPrefs() {
  const group = $('group').value,
    pad = group.startsWith('pad');
  const mapping = $('mapping');
  mapping.replaceChildren();
  for (const [key, title] of Object.entries(group === 'actions' ? actionNames : names)) {
    const wrapper = document.createElement('label'),
      button = document.createElement('button');
    wrapper.append(document.createTextNode(title), button);
    button.textContent = key === capture ? '录入中' : label(bindings[group][key]);
    button.onclick = () => {
      capture = key;
      renderPrefs();
    };
    mapping.append(wrapper);
  }
  const player = group.endsWith('2') ? 1 : 0;
  for (const [i, id] of ['hzA', 'hzB'].entries()) {
    const field = $(id);
    field.parentElement.hidden = group === 'actions';
    field.value = rates[player][i];
    field.onchange = () => {
      rates[player][i] = Math.max(1, Math.min(25, Math.round(Number(field.value) || 10)));
      field.value = rates[player][i];
      persist();
    };
  }
  $('keyHint').textContent = capture
    ? (pad ? '按下手柄按钮。' : '按下新按键。') + 'Esc 取消，Delete 清除。'
    : '点击键名可重新分配。设置保存在当前浏览器。';
}
export function clearInput() {
  held.clear();
  fingers.clear();
  tapped.clear();
  phase.forEach((row) => row.fill(0));
  document.querySelectorAll('.pressed').forEach((el) => el.classList.remove('pressed'));
}
export function playerMasks(fps) {
  const connected = pads(),
    result = [];
  for (let p = 0; p < 2; ++p) {
    const pad = connected[p],
      keys = bindings['p' + (p + 1)],
      buttons = bindings['pad' + (p + 1)];
    const active = (name) =>
      held.has(keys[name]) ||
      (!p && (tapped.has(name) || Array.from(fingers.values()).includes(name))) ||
      pad?.buttons[buttons[name]]?.pressed;
    let mask = 0;
    for (const [name, bit] of Object.entries(bits)) if (active(name)) mask |= 1 << bit;
    if (pad?.mapping === 'standard') {
      if (pad.axes[0] < -0.55) mask |= 1 << bits.left;
      if (pad.axes[0] > 0.55) mask |= 1 << bits.right;
      if (pad.axes[1] < -0.55) mask |= 1 << bits.up;
      if (pad.axes[1] > 0.55) mask |= 1 << bits.down;
    }
    for (const [i, key] of ['turboA', 'turboB'].entries()) {
      if (active(key)) {
        if (phase[p][i] < 0.5) mask |= 1 << (i ? bits.b : bits.a);
        phase[p][i] = (phase[p][i] + rates[p][i] / fps) % 1;
      } else phase[p][i] = 0;
    }
    result.push(mask);
  }
  tapped.clear();
  return result;
}
export function wireControls({ canPlay, isHidden, handle }) {
  const dialog = $('prefs');
  $('group').onchange = () => {
    capture = null;
    renderPrefs();
  };
  $('defaults').onclick = () => {
    const group = $('group').value;
    bindings[group] = { ...defaults[group] };
    if (group !== 'actions') rates[group.endsWith('2') ? 1 : 0].fill(10);
    capture = null;
    persist();
    renderPrefs();
  };
  $('closePrefs').onclick = () => dialog.close();
  dialog.addEventListener('close', () => {
    capture = null;
    cancelAnimationFrame(padLoop);
  });
  function listenPad() {
    if (!dialog.open) return;
    const group = $('group').value;
    if (capture && group.startsWith('pad')) {
      const n = pads()[group === 'pad2' ? 1 : 0]?.buttons.findIndex((b) => b.pressed) ?? -1;
      if (n >= 0) bind(n);
    }
    padLoop = requestAnimationFrame(listenPad);
  }
  document.addEventListener('keydown', (e) => {
    if (dialog.open) {
      if (!capture) return;
      e.preventDefault();
      if (e.code === 'Escape') {
        capture = null;
        renderPrefs();
        return;
      }
      if (e.code === 'Delete') {
        bind($('group').value.startsWith('pad') ? -1 : '');
        return;
      }
      if (e.repeat || /^(Control|Shift|Alt|Meta)(Left|Right)$/.test(e.code)) return;
      if (!$('group').value.startsWith('pad')) bind($('group').value === 'actions' ? chord(e) : e.code);
      return;
    }
    if (isHidden()) {
      if (chord(e) === bindings.actions.hide && !e.repeat) {
        e.preventDefault();
        handle('hide');
      }
      return;
    }
    if (!canPlay() || e.target.matches('input,select,textarea')) return;
    const action = Object.keys(actionNames).find((a) => bindings.actions[a] === chord(e));
    if (action) {
      e.preventDefault();
      if (!e.repeat) handle(action);
      return;
    }
    if (e.ctrlKey || e.altKey || e.metaKey) return;
    if (Object.values(bindings.p1).includes(e.code) || Object.values(bindings.p2).includes(e.code)) {
      if (e.code === 'Enter' && e.target.closest('button')) return;
      e.preventDefault();
      held.add(e.code);
    }
  });
  document.addEventListener('keyup', (e) => held.delete(e.code));
  const release = (e) => {
    const btn = e.currentTarget;
    fingers.delete(e.pointerId);
    if (![...fingers.values()].includes(btn.dataset.key)) btn.classList.remove('pressed');
  };
  for (const btn of $('touch').querySelectorAll('button')) {
    btn.addEventListener('pointerdown', (e) => {
      e.preventDefault();
      btn.setPointerCapture(e.pointerId);
      tapped.add(btn.dataset.key);
      fingers.set(e.pointerId, btn.dataset.key);
      btn.classList.add('pressed');
    });
    for (const event of ['pointerup', 'pointercancel', 'lostpointercapture'])
      btn.addEventListener(event, release);
    btn.addEventListener('contextmenu', (e) => e.preventDefault());
  }
  window.addEventListener('blur', clearInput);
  return () => {
    clearInput();
    capture = null;
    dialog.showModal();
    renderPrefs();
    listenPad();
  };
}
