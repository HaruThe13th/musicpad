'use strict';
/*
 * MusicPad : une grille de pads pour faire des boucles.
 * 9 lignes (5 notes, une basse, trois sons de batterie) x 16 pas.
 */
const STEPS = 16;
const ROWS = [
  { kind: 'note', key: 'A4', color: '#ff3b6b', emoji: '🎹', gain: 0.32 },
  { kind: 'note', key: 'G4', color: '#ff8a2b', emoji: '🎹', gain: 0.32 },
  { kind: 'note', key: 'E4', color: '#ffd23f', emoji: '🎹', gain: 0.32 },
  { kind: 'note', key: 'D4', color: '#4ade80', emoji: '🎹', gain: 0.32 },
  { kind: 'note', key: 'C4', color: '#38bdf8', emoji: '🎹', gain: 0.32 },
  { kind: 'bass', key: 'bass', color: '#a78bfa', emoji: '🎸', gain: 0.55 },
  { kind: 'drum', key: 'clap', color: '#f472b6', emoji: '👏', gain: 0.45 },
  { kind: 'drum', key: 'hat', color: '#67e8f9', emoji: '✨', gain: 0.28 },
  { kind: 'drum', key: 'kick', color: '#fb923c', emoji: '🥁', gain: 0.9 },
];
const KIT_INFO = {
  robot: { emoji: '🤖', name: 'Robot' },
  disco: { emoji: '🪩', name: 'Disco' },
  espace: { emoji: '🚀', name: 'Espace' },
};
const FX_KEYS = ['1', '2', '3', '4', '5', '6', '7', '8'];
// e.code : marche aussi sur un clavier AZERTY (touches & é " ' ( - è _)
const FX_CODES = FX_KEYS.map((n) => ['Digit' + n, 'Numpad' + n]);
const BPM_MIN = 80, BPM_MAX = 140, BPM_STEP = 5;
const SAVE_KEY = 'musicpad.v1';

// ---------- état ----------
const state = {
  kit: 'robot',
  bpm: 120,
  grid: ROWS.map(() => Array(STEPS).fill(false)),
};
// un petit rythme de départ pour que ▶ fasse tout de suite quelque chose
for (let s = 0; s < STEPS; s += 4) state.grid[8][s] = true;
for (let s = 2; s < STEPS; s += 4) state.grid[7][s] = true;

function save() {
  try { localStorage.setItem(SAVE_KEY, JSON.stringify(state)); } catch (e) { /* pas grave */ }
}
function restore() {
  try {
    const d = JSON.parse(localStorage.getItem(SAVE_KEY));
    if (!d) return;
    if (KIT_INFO[d.kit]) state.kit = d.kit;
    if (d.bpm >= BPM_MIN && d.bpm <= BPM_MAX) state.bpm = d.bpm;
    if (Array.isArray(d.grid) && d.grid.length === ROWS.length) {
      state.grid = d.grid.map((r) => Array.from({ length: STEPS }, (_, i) => !!(r && r[i])));
    }
  } catch (e) { /* pas grave */ }
}

// ---------- audio ----------
let ctx = null, bank = null, master = null, lowpass = null;

async function startAudio() {
  if (ctx) return;
  ctx = new (window.AudioContext || window.webkitAudioContext)();
  master = ctx.createGain();
  master.gain.value = 0.8;
  lowpass = ctx.createBiquadFilter();
  lowpass.type = 'lowpass';
  const comp = ctx.createDynamicsCompressor();
  master.connect(lowpass).connect(comp).connect(ctx.destination);
  applyFilter(true);
  bank = await Bank.load();
}

function playBuffer(buf, when = 0, vol = 1) {
  if (!ctx || !buf) return;
  const src = ctx.createBufferSource();
  src.buffer = buf;
  const g = ctx.createGain();
  g.gain.value = vol;
  src.connect(g).connect(master);
  src.start(when);
}

function rowBuffer(r) {
  const row = ROWS[r];
  if (!bank) return null;
  if (row.kind === 'drum') return bank.drums[row.key];
  if (row.kind === 'bass') return bank.kits[state.kit].bass;
  return bank.kits[state.kit].notes[row.key];
}

function previewRow(r) {
  if (!ctx) return;
  ctx.resume();
  playBuffer(rowBuffer(r), 0, ROWS[r].gain);
}

// Le « filtre magique » : à fond = son normal, vers la gauche = son étouffé (effet French Touch)
function applyFilter(instant) {
  if (!lowpass) return;
  const v = Number(els.filter.value) / 100;
  const freq = 150 * Math.pow(20000 / 150, v);
  const q = v > 0.97 ? 0.7 : 7;
  if (instant) {
    lowpass.frequency.value = freq;
    lowpass.Q.value = q;
  } else {
    lowpass.frequency.setTargetAtTime(freq, ctx.currentTime, 0.03);
    lowpass.Q.setTargetAtTime(q, ctx.currentTime, 0.05);
  }
}

// ---------- séquenceur ----------
let playing = false, step = 0, nextTime = 0, timer = null, shownStep = -1;
const visQueue = [];

function stepDur() { return 60 / state.bpm / 4; }

function tick() {
  while (nextTime < ctx.currentTime + 0.12) {
    for (let r = 0; r < ROWS.length; r++) {
      if (state.grid[r][step]) playBuffer(rowBuffer(r), nextTime, ROWS[r].gain);
    }
    visQueue.push({ step, time: nextTime });
    nextTime += stepDur();
    step = (step + 1) % STEPS;
  }
}

function start() {
  if (!bank || playing) return;
  ctx.resume();
  playing = true;
  step = 0;
  nextTime = ctx.currentTime + 0.06;
  tick();
  timer = setInterval(tick, 25);
  els.play.classList.add('on');
  els.play.textContent = '■';
  requestAnimationFrame(draw);
}

function stop() {
  playing = false;
  clearInterval(timer);
  visQueue.length = 0;
  showPlayhead(-1);
  els.play.classList.remove('on');
  els.play.textContent = '▶';
}

function draw() {
  if (!playing) return;
  let s = shownStep;
  while (visQueue.length && visQueue[0].time <= ctx.currentTime) s = visQueue.shift().step;
  if (s !== shownStep) showPlayhead(s);
  requestAnimationFrame(draw);
}

function showPlayhead(s) {
  if (shownStep >= 0) for (let r = 0; r < ROWS.length; r++) cells[r][shownStep].classList.remove('ph');
  shownStep = s;
  if (s >= 0) for (let r = 0; r < ROWS.length; r++) cells[r][s].classList.add('ph');
}

// ---------- interface ----------
const $ = (id) => document.getElementById(id);
const els = {
  start: $('start'), startBtn: $('startBtn'), startMsg: $('startMsg'),
  play: $('play'), kits: $('kits'), bpm: $('bpm'), slower: $('slower'), faster: $('faster'),
  surprise: $('surprise'), clear: $('clear'), grid: $('grid'), fx: $('fx'), filter: $('filter'),
  songs: $('songs'), songsPanel: $('songsPanel'), songsClose: $('songsClose'), slots: $('slots'),
  modeSave: $('modeSave'), modeOpen: $('modeOpen'),
  fullscreen: $('fullscreen'), quit: $('quit'),
  exportBtn: $('exportBtn'), importBtn: $('importBtn'), importFile: $('importFile'), ioMsg: $('ioMsg'),
};
const cells = [];
const fxPads = [];
const cursor = { r: 8, c: 0 };

function buildGrid() {
  ROWS.forEach((row, r) => {
    const label = document.createElement('button');
    label.className = 'label';
    label.textContent = row.emoji;
    label.setAttribute('aria-label', 'Écouter ce son');
    label.style.setProperty('--c', row.color);
    label.style.setProperty('--dim', row.color + '40');
    label.addEventListener('pointerdown', (e) => { e.preventDefault(); previewRow(r); });
    els.grid.appendChild(label);
    cells[r] = [];
    for (let c = 0; c < STEPS; c++) {
      const cell = document.createElement('div');
      cell.className = 'cell' + (c % 4 === 0 && c > 0 ? ' beat' : '');
      cell.dataset.r = r;
      cell.dataset.c = c;
      cell.style.setProperty('--c', row.color);
      cell.style.setProperty('--dim', row.color + (c % 8 < 4 ? '2a' : '1c'));
      els.grid.appendChild(cell);
      cells[r][c] = cell;
    }
  });
  renderGrid();
}

function renderGrid() {
  for (let r = 0; r < ROWS.length; r++)
    for (let c = 0; c < STEPS; c++) cells[r][c].classList.toggle('on', state.grid[r][c]);
}

function setCell(r, c, on) {
  if (state.grid[r][c] === on) return;
  state.grid[r][c] = on;
  cells[r][c].classList.toggle('on', on);
  if (on) previewRow(r);
  save();
}

// toucher / souris : on peut « peindre » en glissant le doigt
let paint = null; // { pointerId, value }
function cellFromPoint(x, y) {
  const el = document.elementFromPoint(x, y);
  return el && el.classList.contains('cell') ? el : null;
}
els.grid.addEventListener('pointerdown', (e) => {
  const cell = e.target.closest('.cell');
  if (!cell) return;
  e.preventDefault();
  const r = +cell.dataset.r, c = +cell.dataset.c;
  paint = { pointerId: e.pointerId, value: !state.grid[r][c] };
  setCell(r, c, paint.value);
  document.body.classList.remove('kbd');
});
window.addEventListener('pointermove', (e) => {
  if (!paint || e.pointerId !== paint.pointerId) return;
  const cell = cellFromPoint(e.clientX, e.clientY);
  if (cell) setCell(+cell.dataset.r, +cell.dataset.c, paint.value);
});
['pointerup', 'pointercancel'].forEach((t) =>
  window.addEventListener(t, (e) => { if (paint && e.pointerId === paint.pointerId) paint = null; }));

function buildKits() {
  Bank.KITS.forEach((k, i) => {
    const b = document.createElement('button');
    b.className = 'kit';
    b.setAttribute('role', 'radio');
    b.dataset.kit = k;
    b.title = `${KIT_INFO[k].name} (${'AZE'[i] || ''})`;
    b.innerHTML = `<span class="e">${KIT_INFO[k].emoji}</span><span class="t">${KIT_INFO[k].name}</span>`;
    b.addEventListener('click', () => setKit(k));
    els.kits.appendChild(b);
  });
  renderKits();
}
function renderKits() {
  els.kits.querySelectorAll('.kit').forEach((b) => b.setAttribute('aria-checked', String(b.dataset.kit === state.kit)));
}
function setKit(k) {
  state.kit = k;
  renderKits();
  save();
  if (!playing) previewRow(2);
}

function buildFx() {
  Bank.EFFECTS.forEach((fx, i) => {
    const b = document.createElement('button');
    b.className = 'pad';
    b.style.setProperty('--c', fx.color);
    b.style.setProperty('--dim', fx.color + '30');
    b.innerHTML = `<span class="k">${FX_KEYS[i]}</span><span class="e">${fx.emoji}</span><span class="l">${fx.label}</span>`;
    b.addEventListener('pointerdown', (e) => { e.preventDefault(); triggerFx(i); });
    els.fx.appendChild(b);
    fxPads.push(b);
  });
}
function triggerFx(i) {
  if (!bank) return;
  ctx.resume();
  playBuffer(bank.fx[Bank.EFFECTS[i].id], 0, 0.6);
  const pad = fxPads[i];
  pad.classList.remove('hit');
  void pad.offsetWidth;
  pad.classList.add('hit');
  clearTimeout(pad._t);
  pad._t = setTimeout(() => pad.classList.remove('hit'), 180);
}

function setBpm(v) {
  state.bpm = Math.max(BPM_MIN, Math.min(BPM_MAX, v));
  els.bpm.textContent = state.bpm;
  save();
}

// 🎲 une boucle au hasard, qui sonne toujours bien
function surprise() {
  const g = ROWS.map(() => Array(STEPS).fill(false));
  for (let s = 0; s < STEPS; s++) {
    g[8][s] = s % 4 === 0;                             // grosse caisse
    g[7][s] = s % 4 === 2 || Math.random() < 0.15;     // charleston
    g[6][s] = s % 8 === 4;                             // clap
    g[5][s] = [0, 3, 6, 10, 11, 14].includes(s) && Math.random() < 0.7; // basse
    if (Math.random() < 0.35) g[Math.floor(Math.random() * 5)][s] = true; // mélodie
  }
  state.grid = g;
  renderGrid();
  save();
}

let clearTimer = null;
function askClear() {
  if (els.clear.classList.contains('confirm')) {
    state.grid = ROWS.map(() => Array(STEPS).fill(false));
    renderGrid();
    save();
    resetClear();
    return;
  }
  els.clear.classList.add('confirm');
  els.clear.textContent = '❓';
  clearTimer = setTimeout(resetClear, 2500);
}
function resetClear() {
  clearTimeout(clearTimer);
  els.clear.classList.remove('confirm');
  els.clear.textContent = '🗑️';
}

// ---------- mes morceaux ----------
// 8 cases, chacune repérée par un animal et un petit dessin de la boucle.
// Gardées dans le navigateur (hors ligne) ; les parents peuvent aussi les enregistrer dans un fichier.
const SONGS_KEY = 'musicpad.songs.v1';
const SLOT_ANIMALS = ['🐱', '🐶', '🦊', '🐸', '🐼', '🦁', '🐙', '🦄'];
let songs = Array(SLOT_ANIMALS.length).fill(null);
let songMode = 'save';
let currentSlot = -1;
const slotEls = [];

function cleanSong(d) {
  if (!d || !Array.isArray(d.grid) || d.grid.length !== ROWS.length) return null;
  return {
    kit: KIT_INFO[d.kit] ? d.kit : 'robot',
    bpm: d.bpm >= BPM_MIN && d.bpm <= BPM_MAX ? d.bpm : 120,
    grid: d.grid.map((r) => Array.from({ length: STEPS }, (_, i) => !!(r && r[i]))),
  };
}
function loadSongs() {
  try {
    const d = JSON.parse(localStorage.getItem(SONGS_KEY));
    if (Array.isArray(d)) songs = SLOT_ANIMALS.map((_, i) => cleanSong(d[i]));
  } catch (e) { /* pas grave */ }
}
function storeSongs() {
  try { localStorage.setItem(SONGS_KEY, JSON.stringify(songs)); return true; } catch (e) { return false; }
}

function drawThumb(canvas, song) {
  const w = (canvas.width = 160), h = (canvas.height = 90);
  const g = canvas.getContext('2d');
  g.clearRect(0, 0, w, h);
  const cw = w / STEPS, ch = h / ROWS.length;
  ROWS.forEach((row, r) => {
    for (let c = 0; c < STEPS; c++) {
      const on = song && song.grid[r][c];
      g.fillStyle = on ? row.color : row.color + '22';
      g.fillRect(c * cw + 1, r * ch + 1, cw - 2, ch - 2);
    }
  });
}

function buildSlots() {
  SLOT_ANIMALS.forEach((animal, i) => {
    const b = document.createElement('button');
    b.className = 'slot';
    b.setAttribute('aria-label', 'Morceau ' + (i + 1));
    b.innerHTML = `<span class="e">${animal}</span><canvas></canvas><span class="badge"></span>`;
    b.addEventListener('click', () => tapSlot(i));
    els.slots.appendChild(b);
    slotEls.push(b);
  });
}
function renderSlots() {
  slotEls.forEach((b, i) => {
    b.classList.toggle('empty', !songs[i]);
    b.classList.toggle('current', i === currentSlot);
    b.classList.remove('ask', 'done');
    drawThumb(b.querySelector('canvas'), songs[i]);
  });
  els.modeSave.setAttribute('aria-checked', String(songMode === 'save'));
  els.modeOpen.setAttribute('aria-checked', String(songMode === 'open'));
}
function setSongMode(m) { songMode = m; renderSlots(); }

function flashSlot(i, cls, badge, then) {
  const b = slotEls[i];
  b.querySelector('.badge').textContent = badge;
  b.classList.add(cls);
  setTimeout(() => { b.classList.remove(cls); if (then) then(); }, 650);
}
function nope(i) {
  const b = slotEls[i];
  b.classList.remove('nope');
  void b.offsetWidth;
  b.classList.add('nope');
}

function tapSlot(i) {
  const b = slotEls[i];
  if (songMode === 'save') {
    // une case déjà pleine : il faut toucher deux fois pour la remplacer
    if (songs[i] && !b.classList.contains('ask')) {
      slotEls.forEach((x) => x.classList.remove('ask'));
      b.querySelector('.badge').textContent = '❓';
      b.classList.add('ask');
      return;
    }
    b.classList.remove('ask');
    songs[i] = cleanSong(state);
    if (!storeSongs()) { nope(i); return; }
    currentSlot = i;
    drawThumb(b.querySelector('canvas'), songs[i]);
    b.classList.remove('empty');
    if (ctx && bank) playBuffer(bank.fx.boing, 0, 0.5);
    flashSlot(i, 'done', '✅', closeSongs);
  } else {
    if (!songs[i]) { nope(i); return; }
    const s = cleanSong(songs[i]);
    state.kit = s.kit;
    state.grid = s.grid;
    setBpm(s.bpm);
    renderKits();
    renderGrid();
    save();
    currentSlot = i;
    flashSlot(i, 'done', '🎵', closeSongs);
  }
}

function openSongs() {
  setSongMode('save');
  els.ioMsg.textContent = '';
  els.songsPanel.classList.remove('hidden');
}
function closeSongs() { els.songsPanel.classList.add('hidden'); renderSlots(); }
function songsOpen() { return !els.songsPanel.classList.contains('hidden'); }

function exportSongs() {
  const data = JSON.stringify({ app: 'musicpad', version: 1, songs }, null, 1);
  const a = document.createElement('a');
  a.href = URL.createObjectURL(new Blob([data], { type: 'application/json' }));
  a.download = 'musicpad-morceaux.json';
  document.body.appendChild(a);
  a.click();
  setTimeout(() => { URL.revokeObjectURL(a.href); a.remove(); }, 1000);
  els.ioMsg.textContent = 'Fichier enregistré dans Téléchargements.';
}
function importSongs(file) {
  const reader = new FileReader();
  reader.onload = () => {
    try {
      const d = JSON.parse(reader.result);
      const list = Array.isArray(d) ? d : d.songs;
      if (!Array.isArray(list)) throw new Error('format');
      let n = 0;
      list.slice(0, SLOT_ANIMALS.length).forEach((x, i) => {
        const s = cleanSong(x);
        if (s) { songs[i] = s; n++; }
      });
      storeSongs();
      renderSlots();
      els.ioMsg.textContent = `${n} morceau${n > 1 ? 'x' : ''} chargé${n > 1 ? 's' : ''}.`;
    } catch (e) {
      els.ioMsg.textContent = 'Ce fichier ne contient pas de morceaux MusicPad.';
    }
  };
  reader.readAsText(file);
}

// ---------- plein écran ----------
function fsElement() { return document.fullscreenElement || document.webkitFullscreenElement; }
function toggleFullscreen() {
  const root = document.documentElement;
  if (fsElement()) (document.exitFullscreen || document.webkitExitFullscreen).call(document);
  else (root.requestFullscreen || root.webkitRequestFullscreen).call(root)?.catch?.(() => {});
}
function updateFullscreen() { document.body.classList.toggle('is-fs', !!fsElement()); }
['fullscreenchange', 'webkitfullscreenchange'].forEach((t) => document.addEventListener(t, updateFullscreen));

// ---------- quitter (seulement dans la fenêtre-app lancée par lancer.sh) ----------
const APP_MODE = new URLSearchParams(location.search).has('app');
let quitTimer = null;
function quitNow() {
  if (playing) stop();
  if (ctx) ctx.close();
  window.close();
}
function askQuit() {
  if (els.quit.classList.contains('confirm')) { quitNow(); return; }
  els.quit.classList.add('confirm');
  els.quit.textContent = '❓';
  quitTimer = setTimeout(resetQuit, 2500);
}
function resetQuit() {
  clearTimeout(quitTimer);
  els.quit.classList.remove('confirm');
  els.quit.textContent = '🚪';
}

// ---------- clavier ----------
function moveCursor(dr, dc) {
  cells[cursor.r][cursor.c].classList.remove('cursor');
  cursor.r = (cursor.r + dr + ROWS.length) % ROWS.length;
  cursor.c = (cursor.c + dc + STEPS) % STEPS;
  cells[cursor.r][cursor.c].classList.add('cursor');
}
window.addEventListener('keydown', (e) => {
  if (APP_MODE && e.ctrlKey && (e.key === 'q' || e.key === 'Q')) { e.preventDefault(); quitNow(); return; }
  if (!els.start.classList.contains('hidden')) {
    if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); begin(); }
    return;
  }
  if (songsOpen()) {
    if (e.key === 'Escape') closeSongs();
    return;
  }
  if (e.repeat && !e.key.startsWith('Arrow')) return;
  const k = e.key;
  const fxIndex = FX_CODES.findIndex((codes) => codes.includes(e.code));
  if (fxIndex >= 0) { triggerFx(fxIndex); return; }
  document.body.classList.add('kbd');
  switch (k) {
    case ' ': e.preventDefault(); playing ? stop() : start(); break;
    case 'ArrowUp': e.preventDefault(); moveCursor(-1, 0); break;
    case 'ArrowDown': e.preventDefault(); moveCursor(1, 0); break;
    case 'ArrowLeft': e.preventDefault(); moveCursor(0, -1); break;
    case 'ArrowRight': e.preventDefault(); moveCursor(0, 1); break;
    case 'Enter': e.preventDefault(); setCell(cursor.r, cursor.c, !state.grid[cursor.r][cursor.c]); break;
    case 'q': case 'a': setKit('robot'); break;
    case 'w': case 'z': setKit('disco'); break;
    case 'e': setKit('espace'); break;
    case 'm': openSongs(); break;
    case 'f': toggleFullscreen(); break;
    case '+': case '=': setBpm(state.bpm + BPM_STEP); break;
    case '-': setBpm(state.bpm - BPM_STEP); break;
  }
});

// ---------- démarrage ----------
async function begin() {
  if (ctx) return;
  els.startMsg.textContent = 'Fabrication des sons…';
  try {
    await startAudio();
    els.start.classList.add('hidden');
    previewRow(8);
  } catch (err) {
    console.error(err);
    els.startMsg.textContent = 'Oups, le son ne marche pas dans ce navigateur. Essaie Firefox ou Chromium.';
    ctx = null;
  }
}

restore();
loadSongs();
buildGrid();
buildSlots();
renderSlots();
buildKits();
buildFx();
moveCursor(0, 0);
setBpm(state.bpm);
els.startBtn.addEventListener('click', begin);
els.play.addEventListener('click', () => (playing ? stop() : start()));
els.slower.addEventListener('click', () => setBpm(state.bpm - BPM_STEP));
els.faster.addEventListener('click', () => setBpm(state.bpm + BPM_STEP));
els.surprise.addEventListener('click', surprise);
els.clear.addEventListener('click', askClear);
els.songs.addEventListener('click', openSongs);
// dans un navigateur normal on ne peut pas fermer l'onglet : le bouton n'apparaît que dans la fenêtre-app
if (APP_MODE) {
  els.quit.hidden = false;
  els.quit.addEventListener('click', askQuit);
}
if (document.fullscreenEnabled || document.webkitFullscreenEnabled) els.fullscreen.addEventListener('click', toggleFullscreen);
else els.fullscreen.hidden = true;
els.songsClose.addEventListener('click', closeSongs);
els.songsPanel.addEventListener('click', (e) => { if (e.target === els.songsPanel) closeSongs(); });
els.modeSave.addEventListener('click', () => setSongMode('save'));
els.modeOpen.addEventListener('click', () => setSongMode('open'));
els.exportBtn.addEventListener('click', exportSongs);
els.importBtn.addEventListener('click', () => els.importFile.click());
els.importFile.addEventListener('change', () => {
  if (els.importFile.files[0]) importSongs(els.importFile.files[0]);
  els.importFile.value = '';
});
els.filter.addEventListener('input', () => applyFilter(false));
document.addEventListener('visibilitychange', () => { if (document.hidden && playing) stop(); });

// Hors ligne sur le site web (GitHub Pages) : pas utile en ouvrant le fichier depuis le disque.
if ('serviceWorker' in navigator && location.protocol.startsWith('http')) {
  navigator.serviceWorker.register('sw.js').catch(() => { /* pas grave */ });
}
