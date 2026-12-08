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

// ---------- paramètres ----------
// Réglés par les parents dans ⚙️, gardés d'une fois sur l'autre.
const SETTINGS_KEY = 'musicpad.settings.v1';
const settings = { light: 'auto', expert: false, volume: 80, fx: true };
function loadSettings() {
  try {
    const d = JSON.parse(localStorage.getItem(SETTINGS_KEY)) || {};
    if (['auto', 'on', 'off'].includes(d.light)) settings.light = d.light;
    settings.expert = !!d.expert;
    if (d.volume >= 0 && d.volume <= 100) settings.volume = d.volume;
    if (d.fx === false) settings.fx = false;
  } catch (e) { /* pas grave */ }
  // ?leger=1 dans l'adresse force la version légère (utile pour un lanceur)
  const q = new URLSearchParams(location.search).get('leger');
  if (q === '1') settings.light = 'on';
}
function storeSettings() {
  try { localStorage.setItem(SETTINGS_KEY, JSON.stringify(settings)); } catch (e) { /* pas grave */ }
}
// « Auto » : version légère sur les petites machines (2 cœurs ou moins, ou peu de mémoire)
function weakMachine() {
  return (navigator.hardwareConcurrency || 4) <= 2 || (navigator.deviceMemory || 8) <= 2;
}
function isLight() { return settings.light === 'on' || (settings.light === 'auto' && weakMachine()); }
// nombre de sons qui peuvent sonner en même temps : au-delà, le plus ancien s'arrête
function maxVoices() { return isLight() ? 14 : 40; }

// ---------- audio ----------
let ctx = null, bank = null, master = null, lowpass = null, audioLight = false;

async function startAudio() {
  if (ctx) return;
  const AC = window.AudioContext || window.webkitAudioContext;
  audioLight = isLight();
  // version légère : moins d'échantillons à calculer et un tampon plus grand (moins de craquements)
  const opts = audioLight ? { sampleRate: 22050, latencyHint: 'playback' } : { latencyHint: 'interactive' };
  try { ctx = new AC(opts); } catch (e) { ctx = new AC(); }
  master = ctx.createGain();
  applyVolume();
  lowpass = ctx.createBiquadFilter();
  lowpass.type = 'lowpass';
  const comp = ctx.createDynamicsCompressor();
  master.connect(lowpass).connect(comp).connect(ctx.destination);
  applyFilter(true);
  bank = await Bank.load(audioLight ? 22050 : 44100);
}
function applyVolume() {
  if (master) master.gain.value = (settings.volume / 100) * 0.9;
}

const voices = [];
function playBuffer(buf, when = 0, vol = 1) {
  if (!ctx || !buf) return;
  const now = ctx.currentTime;
  const t = Math.max(when, now);
  for (let i = voices.length - 1; i >= 0; i--) if (voices[i].end < now) voices.splice(i, 1);
  while (voices.length >= maxVoices()) {
    const v = voices.shift();
    v.g.gain.setTargetAtTime(0, t, 0.008);
    try { v.src.stop(t + 0.05); } catch (e) { /* déjà arrêté */ }
  }
  const src = ctx.createBufferSource();
  src.buffer = buf;
  const g = ctx.createGain();
  g.gain.value = vol;
  src.connect(g).connect(master);
  src.start(t);
  voices.push({ src, g, end: t + buf.duration });
}

function rowBuffer(r, kit = state.kit) {
  const row = ROWS[r];
  if (!bank) return null;
  if (row.kind === 'drum') return bank.drums[row.key];
  if (row.kind === 'bass') return bank.kits[kit].bass;
  return bank.kits[kit].notes[row.key];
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
    if (step === 0) startPendingLayers();
    for (let r = 0; r < ROWS.length; r++) {
      if (state.grid[r][step]) playBuffer(rowBuffer(r), nextTime, ROWS[r].gain);
    }
    // mode expert : les autres boucles jouent en même temps, au même tempo
    if (settings.expert) {
      for (const L of layers) {
        const song = L.on && songs[L.slot];
        if (!song) continue;
        for (let r = 0; r < ROWS.length; r++) {
          if (song.grid[r][step]) playBuffer(rowBuffer(r, song.kit), nextTime, ROWS[r].gain * 0.8);
        }
      }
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
  layers.forEach((L) => (L.on = L.want));
  renderLayers();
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
  saveBtn: $('saveBtn'), loadBtn: $('loadBtn'), footer: $('footer'),
  songsPanel: $('songsPanel'), songsTitle: $('songsTitle'), songsClose: $('songsClose'), slots: $('slots'), pages: $('pages'),
  confirm: $('confirm'), confirmText: $('confirmText'), confirmThumbs: $('confirmThumbs'),
  confirmFrom: $('confirmFrom'), confirmTo: $('confirmTo'), confirmYes: $('confirmYes'), confirmNo: $('confirmNo'),
  layers: $('layers'),
  settingsBtn: $('settingsBtn'), settingsPanel: $('settingsPanel'), settingsClose: $('settingsClose'),
  volume: $('volume'), lightInfo: $('lightInfo'), lightRestart: $('lightRestart'), songCount: $('songCount'),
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
// 32 cases en 4 pages de 8, chacune repérée par un animal et un petit dessin de la boucle.
// 💾 Enregistrer et 📂 Charger sont deux boutons séparés : on ne peut plus écraser une boucle en voulant l'ouvrir.
// Gardées dans le navigateur (hors ligne) ; les parents peuvent aussi les enregistrer dans un fichier.
// Format d'un morceau (simple, pour pouvoir le partager plus tard avec le MusicPad ESP32) :
//   { kit: 'robot', bpm: 120, grid: [9 lignes de 16 cases true/false] }
const SONGS_KEY = 'musicpad.songs.v1';
const SLOT_ANIMALS = [
  '🐱', '🐶', '🦊', '🐸', '🐼', '🦁', '🐙', '🦄',
  '🐰', '🐻', '🐨', '🐯', '🐮', '🐷', '🐵', '🐔',
  '🐧', '🐢', '🐝', '🦋', '🐞', '🐬', '🐳', '🦀',
  '🦖', '🐲', '🦒', '🐘', '🦔', '🦉', '🦜', '🐌',
];
const PER_PAGE = 8;
const PAGE_COLORS = ['#ff3b6b', '#ffd23f', '#4ade80', '#38bdf8'];
const PAGES = SLOT_ANIMALS.length / PER_PAGE;
let songs = Array(SLOT_ANIMALS.length).fill(null);
let songMode = 'save'; // 'save' | 'open' | 'layer'
let songPage = 0;
let layerTarget = -1;
let currentSlot = -1;
const slotEls = [];
const pageEls = [];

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
    // les anciennes sauvegardes (8 cases) restent à leur place sur la première page
    if (Array.isArray(d)) songs = SLOT_ANIMALS.map((_, i) => cleanSong(d[i]));
  } catch (e) { /* pas grave */ }
}
function storeSongs() {
  try { localStorage.setItem(SONGS_KEY, JSON.stringify(songs)); return true; } catch (e) { return false; }
}
const sameGrid = (a, b) => a.grid.every((row, r) => row.every((v, c) => v === b.grid[r][c]));
const gridEmpty = (g) => g.every((row) => row.every((v) => !v));
// la boucle en cours n'est rangée nulle part (et n'est pas vide) : la charger la ferait perdre
function unsaved() { return !gridEmpty(state.grid) && !songs.some((x) => x && sameGrid(x, state)); }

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
  for (let p = 0; p < PAGES; p++) {
    const b = document.createElement('button');
    b.className = 'page';
    b.setAttribute('role', 'tab');
    b.setAttribute('aria-label', 'Page ' + (p + 1));
    b.style.setProperty('--c', PAGE_COLORS[p]);
    b.innerHTML = `<span class="n">${p + 1}</span><span class="dots"></span>`;
    b.addEventListener('click', () => { songPage = p; renderSlots(); });
    els.pages.appendChild(b);
    pageEls.push(b);
  }
  for (let i = 0; i < PER_PAGE; i++) {
    const b = document.createElement('button');
    b.className = 'slot';
    b.innerHTML = '<span class="e"></span><canvas></canvas><span class="badge"></span>';
    b.addEventListener('click', () => tapSlot(songPage * PER_PAGE + i));
    els.slots.appendChild(b);
    slotEls.push(b);
  }
}
function renderSlots() {
  els.songsPanel.dataset.mode = songMode;
  els.songsTitle.textContent = {
    save: '💾 Enregistrer ma boucle',
    open: '📂 Charger une boucle',
    layer: '⭐ Ajouter une boucle',
  }[songMode];
  els.songsPanel.style.setProperty('--page', PAGE_COLORS[songPage]);
  pageEls.forEach((b, p) => {
    b.setAttribute('aria-selected', String(p === songPage));
    const n = songs.slice(p * PER_PAGE, (p + 1) * PER_PAGE).filter(Boolean).length;
    b.querySelector('.dots').textContent = n ? `${n}/${PER_PAGE}` : '';
  });
  slotEls.forEach((b, k) => {
    const i = songPage * PER_PAGE + k;
    b.setAttribute('aria-label', 'Morceau ' + (i + 1));
    b.querySelector('.e').textContent = SLOT_ANIMALS[i];
    b.classList.toggle('empty', !songs[i]);
    b.classList.toggle('current', i === currentSlot);
    b.classList.remove('done', 'nope');
    drawThumb(b.querySelector('canvas'), songs[i]);
  });
}

function slotEl(i) {
  return Math.floor(i / PER_PAGE) === songPage ? slotEls[i % PER_PAGE] : null;
}
function flashSlot(i, badge, then) {
  const b = slotEl(i);
  if (!b) { if (then) then(); return; }
  b.querySelector('.badge').textContent = badge;
  b.classList.add('done');
  setTimeout(() => { b.classList.remove('done'); if (then) then(); }, 650);
}
function nope(i) {
  const b = slotEl(i);
  if (!b) return;
  b.classList.remove('nope');
  void b.offsetWidth;
  b.classList.add('nope');
}

async function tapSlot(i) {
  if (songMode === 'save') {
    // une case déjà pleine : on demande avant de la remplacer
    if (songs[i] && !sameGrid(songs[i], state)) {
      const ok = await askConfirm({
        text: `Remplacer ${SLOT_ANIMALS[i]} par ta boucle ?`,
        from: songs[i], to: state, yes: '✅ Oui, remplacer', no: '❌ Non',
      });
      if (!ok) return;
    }
    songs[i] = cleanSong(state);
    if (!storeSongs()) { nope(i); return; }
    currentSlot = i;
    renderSlots();
    renderLayers();
    if (ctx && bank) playBuffer(bank.fx.boing, 0, 0.5);
    flashSlot(i, '✅', closeSongs);
  } else if (songMode === 'open') {
    if (!songs[i]) { nope(i); return; }
    if (unsaved()) {
      const ok = await askConfirm({
        text: `Ta boucle n'est pas enregistrée. Ouvrir ${SLOT_ANIMALS[i]} quand même ?`,
        from: state, to: songs[i], yes: '📂 Oui, ouvrir', no: '❌ Non',
      });
      if (!ok) return;
    }
    const s = cleanSong(songs[i]);
    state.kit = s.kit;
    state.grid = s.grid;
    setBpm(s.bpm);
    renderKits();
    renderGrid();
    save();
    currentSlot = i;
    renderSlots();
    flashSlot(i, '🎵', closeSongs);
  } else {
    if (!songs[i]) { nope(i); return; }
    setLayer(layerTarget, i);
    flashSlot(i, '⭐', closeSongs);
  }
}

function openSongs(mode, layer = -1) {
  songMode = mode;
  layerTarget = layer;
  if (currentSlot >= 0) songPage = Math.floor(currentSlot / PER_PAGE);
  else if (mode === 'save') {
    const free = songs.findIndex((x) => !x);
    songPage = free >= 0 ? Math.floor(free / PER_PAGE) : 0;
  }
  els.ioMsg.textContent = '';
  renderSlots();
  els.songsPanel.classList.remove('hidden');
}
function closeSongs() { els.songsPanel.classList.add('hidden'); }
function songsOpen() { return !els.songsPanel.classList.contains('hidden'); }

// ---------- fenêtre « Es-tu sûr ? » ----------
let confirmResolve = null;
function askConfirm({ text, from, to, yes, no }) {
  els.confirmText.textContent = text;
  els.confirmThumbs.hidden = !from && !to;
  drawThumb(els.confirmFrom, from);
  drawThumb(els.confirmTo, to);
  els.confirmYes.textContent = yes;
  els.confirmNo.textContent = no;
  els.confirm.classList.remove('hidden');
  return new Promise((res) => { confirmResolve = res; });
}
function answerConfirm(ok) {
  els.confirm.classList.add('hidden');
  const r = confirmResolve;
  confirmResolve = null;
  if (r) r(ok);
}
function confirmOpen() { return !els.confirm.classList.contains('hidden'); }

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
  reader.onload = async () => {
    try {
      const d = JSON.parse(reader.result);
      const list = Array.isArray(d) ? d : d.songs;
      if (!Array.isArray(list)) throw new Error('format');
      const incoming = list.slice(0, SLOT_ANIMALS.length).map(cleanSong);
      const n = incoming.filter(Boolean).length;
      const hit = incoming.filter((s, i) => s && songs[i] && !sameGrid(s, songs[i])).length;
      if (hit && !(await askConfirm({
        text: `Le fichier va remplacer ${hit} morceau${hit > 1 ? 'x' : ''} déjà enregistré${hit > 1 ? 's' : ''}. Continuer ?`,
        from: null, to: null, yes: '✅ Oui, remplacer', no: '❌ Non',
      }))) { els.ioMsg.textContent = 'Rien n\'a été changé.'; return; }
      incoming.forEach((s, i) => { if (s) songs[i] = s; });
      storeSongs();
      renderSlots();
      renderLayers();
      els.ioMsg.textContent = `${n} morceau${n > 1 ? 'x' : ''} chargé${n > 1 ? 's' : ''}.`;
    } catch (e) {
      els.ioMsg.textContent = 'Ce fichier ne contient pas de morceaux MusicPad.';
    }
  };
  reader.readAsText(file);
}

// ---------- mode expert : plusieurs boucles en même temps ----------
// 4 cases « boucles en plus » sous la barre du haut. Chacune reprend un morceau enregistré
// et le joue par-dessus la grille, avec son propre son (Robot, Disco…) mais au tempo commun.
// Comme sur un Launchpad, une boucle allumée pendant la lecture démarre au début du tour suivant.
const LAYERS_KEY = 'musicpad.layers.v1';
const layers = Array.from({ length: 4 }, () => ({ slot: -1, on: false, want: false }));
const layerEls = [];

function loadLayers() {
  try {
    const d = JSON.parse(localStorage.getItem(LAYERS_KEY));
    if (Array.isArray(d)) d.slice(0, layers.length).forEach((x, i) => {
      if (x && x.slot >= 0 && x.slot < SLOT_ANIMALS.length) {
        layers[i].slot = x.slot;
        layers[i].on = layers[i].want = !!x.on;
      }
    });
  } catch (e) { /* pas grave */ }
}
function storeLayers() {
  try {
    localStorage.setItem(LAYERS_KEY, JSON.stringify(layers.map((L) => ({ slot: L.slot, on: L.want }))));
  } catch (e) { /* pas grave */ }
}
function buildLayers() {
  layers.forEach((L, i) => {
    const b = document.createElement('div');
    b.className = 'layer';
    b.innerHTML = '<button class="layer-main"><span class="e"></span><canvas></canvas></button>' +
      '<button class="layer-x" aria-label="Retirer cette boucle">✖</button>';
    b.querySelector('.layer-main').addEventListener('click', () => tapLayer(i));
    b.querySelector('.layer-x').addEventListener('click', () => setLayer(i, -1));
    els.layers.appendChild(b);
    layerEls.push(b);
  });
  renderLayers();
}
function renderLayers() {
  layers.forEach((L, i) => {
    const b = layerEls[i];
    if (!b) return;
    const song = songs[L.slot];
    if (L.slot >= 0 && !song) L.slot = -1; // le morceau a disparu
    b.classList.toggle('empty', L.slot < 0);
    b.classList.toggle('on', L.slot >= 0 && L.on && L.want);
    b.classList.toggle('pending', L.slot >= 0 && L.on !== L.want);
    b.querySelector('.e').textContent = L.slot >= 0 ? SLOT_ANIMALS[L.slot] : '➕';
    b.querySelector('.layer-main').setAttribute('aria-label',
      L.slot < 0 ? 'Ajouter une boucle' : (L.want ? 'Arrêter ' : 'Jouer ') + SLOT_ANIMALS[L.slot]);
    drawThumb(b.querySelector('canvas'), song);
  });
}
function tapLayer(i) {
  const L = layers[i];
  if (L.slot < 0) { openSongs('layer', i); return; }
  L.want = !L.want;
  if (!playing) L.on = L.want;
  storeLayers();
  renderLayers();
}
function setLayer(i, slot) {
  const L = layers[i];
  L.slot = slot;
  L.want = slot >= 0;
  if (!playing || slot < 0) L.on = L.want;
  storeLayers();
  renderLayers();
}
function startPendingLayers() {
  let changed = false;
  for (const L of layers) if (L.on !== L.want) { L.on = L.want; changed = true; }
  if (changed) renderLayers();
}

// ---------- ⚙️ paramètres ----------
function openSettings() {
  renderSettings();
  els.settingsPanel.classList.remove('hidden');
}
function closeSettings() { els.settingsPanel.classList.add('hidden'); }
function settingsOpen() { return !els.settingsPanel.classList.contains('hidden'); }
function renderSettings() {
  els.settingsPanel.querySelectorAll('[data-set]').forEach((b) => {
    b.setAttribute('aria-checked', String(String(settings[b.dataset.set]) === b.dataset.val));
  });
  els.volume.value = settings.volume;
  els.lightInfo.textContent = settings.light === 'auto'
    ? (weakMachine() ? 'Auto : version légère sur cet ordinateur.' : 'Auto : version complète sur cet ordinateur.')
    : '';
  els.lightRestart.hidden = !ctx || audioLight === isLight();
  const n = songs.filter(Boolean).length;
  els.songCount.textContent = `${n} morceau${n > 1 ? 'x' : ''} enregistré${n > 1 ? 's' : ''} sur ${SLOT_ANIMALS.length}.`;
}
function setSetting(key, val) {
  if (key === 'expert' || key === 'fx') val = val === 'true';
  settings[key] = val;
  storeSettings();
  applySettings();
  renderSettings();
}
function applySettings() {
  document.body.classList.toggle('light', isLight());
  document.body.classList.toggle('expert', settings.expert);
  els.footer.hidden = !settings.fx;
  applyVolume();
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
  if (confirmOpen()) {
    if (e.key === 'Escape') answerConfirm(false);
    return;
  }
  if (songsOpen() || settingsOpen()) {
    if (e.key === 'Escape') { closeSongs(); closeSettings(); }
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
    case 's': openSongs('save'); break;
    case 'o': case 'm': openSongs('open'); break;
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

loadSettings();
restore();
loadSongs();
loadLayers();
applySettings();
buildGrid();
buildSlots();
buildLayers();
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
els.saveBtn.addEventListener('click', () => openSongs('save'));
els.loadBtn.addEventListener('click', () => openSongs('open'));
els.confirmYes.addEventListener('click', () => answerConfirm(true));
els.confirmNo.addEventListener('click', () => answerConfirm(false));
els.settingsBtn.addEventListener('click', openSettings);
els.settingsClose.addEventListener('click', closeSettings);
els.settingsPanel.addEventListener('click', (e) => {
  if (e.target === els.settingsPanel) { closeSettings(); return; }
  const b = e.target.closest('[data-set]');
  if (b) setSetting(b.dataset.set, b.dataset.val);
});
els.volume.addEventListener('input', () => { settings.volume = +els.volume.value; applyVolume(); });
els.volume.addEventListener('change', storeSettings);
els.lightRestart.addEventListener('click', () => location.reload());
// dans un navigateur normal on ne peut pas fermer l'onglet : le bouton n'apparaît que dans la fenêtre-app
if (APP_MODE) {
  els.quit.hidden = false;
  els.quit.addEventListener('click', askQuit);
}
if (document.fullscreenEnabled || document.webkitFullscreenEnabled) els.fullscreen.addEventListener('click', toggleFullscreen);
else els.fullscreen.hidden = true;
els.songsClose.addEventListener('click', closeSongs);
els.songsPanel.addEventListener('click', (e) => { if (e.target === els.songsPanel) closeSongs(); });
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
