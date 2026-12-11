'use strict';
/*
 * Table de mixage du mode expert : la même que sur la carte MusicPad (ESP32).
 *
 * Tout le son de la table est calculé échantillon par échantillon dans un AudioWorklet,
 * comme le fait la carte : les boucles lancées au début de la mesure, le disque de scratch
 * qui rembobine vraiment le morceau, Répéter, l'écho calé sur le tempo, le filtre DJ
 * passe-bas / passe-haut et le crossfader A ⇄ B. Le code du moteur suit celui de
 * firmware/src/main.cpp (audioTask) pour que les deux versions sonnent et réagissent pareil.
 *
 * La grille, elle, garde son moteur Web Audio habituel : la table de mixage remplace l'écran
 * quand elle est ouverte, et la grille se tait (comme sur la carte).
 */

// ---------- le moteur (tourne dans le fil audio) ----------
// Écrit comme une fonction pour être chargé depuis un Blob : marche aussi en ouvrant
// index.html depuis le disque, sans serveur.
function mixerWorkletSource() {
  const COLS = 16, ROWS = 9, PER_PAGE = 8;
  const GAIN = [0.32, 0.32, 0.32, 0.32, 0.32, 0.55, 0.45, 0.28, 0.9];
  const pow2 = (n) => { let p = 1; while (p < n) p <<= 1; return p; };

  class Mixer extends AudioWorkletProcessor {
    constructor() {
      super();
      this.SR = sampleRate;
      this.HIST_N = pow2(this.SR * 3);          // ≈ 3 s de morceau gardées pour le disque
      this.hist = new Float32Array(this.HIST_N);
      this.ECHO_N = pow2(this.SR * 0.75);       // 3 doubles croches à 80 BPM et plus
      this.echo = new Float32Array(this.ECHO_N);
      this.rows = null; this.fx = null; this.srcRate = 1;
      this.voices = []; this.maxVoices = 40;
      // réglages venus de l'écran
      Object.assign(this, {
        playing: false, bpm: 120, kit: 0, volume: 80, songs: [], mixWant: 0,
        fadeMode: false, scratchOn: false, scratchRate: 0, repeatOn: false,
        mixFilt: 0, echoV: 0, xfade: 0.5,
      });
      // état du moteur, comme audioTask
      Object.assign(this, {
        step: -1, counter: 0, playStep: -1, mixOn: 0, fadeOut: 0, fadeIn: 0,
        hw: 0, back: 1, rate: 0, g: 0, wasOn: false, wasRep: false,
        repStart: 0, repLen: 1, repPos: 0, gr: 0, eW: 0, ew: 0,
        vCur: 0, qCur: 0.7, qhCur: 0.7, discPos: 0, blocks: 0,
      });
      this.lp = { b0: 1, b1: 0, b2: 0, a1: 0, a2: 0, x1: 0, x2: 0, y1: 0, y2: 0 };
      this.hp = { b0: 1, b1: 0, b2: 0, a1: 0, a2: 0, x1: 0, x2: 0, y1: 0, y2: 0 };
      this.port.onmessage = (e) => this.onMsg(e.data);
    }
    onMsg(m) {
      if (m.type === 'bank') {
        this.rows = m.rows; this.fx = m.fx; this.srcRate = m.sr / this.SR; this.maxVoices = m.maxVoices;
      } else if (m.type === 'set') {
        const wasPlaying = this.playing;
        Object.assign(this, m.v);
        if ('mixWant' in m.v && !this.playing) this.mixOn = this.mixWant;
        if (this.playing && !wasPlaying) this.mixOn = this.mixWant;   // au départ, chaque boucle prend l'état voulu
        if (!this.playing) { this.fadeOut = this.fadeIn = 0; }
      } else if (m.type === 'reset') {   // table fermée : tout s'arrête
        Object.assign(this, { mixWant: 0, mixOn: 0, fadeOut: 0, fadeIn: 0, repeatOn: false, scratchOn: false, playing: false });
        this.voices.length = 0;
      } else if (m.type === 'note') {
        this.play(this.rows && this.rows[this.kit][m.r], GAIN[m.r]);
      } else if (m.type === 'fx') {
        this.play(this.fx && this.fx[m.i], 0.6);
      }
    }
    play(d, g) {
      if (!d) return;
      while (this.voices.length >= this.maxVoices) this.voices.shift();
      this.voices.push({ d, pos: 0, g });
    }
    mixNext() {
      let s = 0;
      const v = this.voices, k = this.srcRate;
      for (let i = v.length - 1; i >= 0; i--) {
        const o = v[i], i0 = o.pos | 0;
        if (i0 + 1 >= o.d.length) { v.splice(i, 1); continue; }
        const f = o.pos - i0;
        s += (o.d[i0] + (o.d[i0 + 1] - o.d[i0]) * f) * o.g;
        o.pos += k;
      }
      return s;
    }
    biquad(f, type, freq, qdb) {
      const w = 2 * Math.PI * Math.min(freq, this.SR * 0.45) / this.SR, c = Math.cos(w);
      const al = Math.sin(w) / (2 * Math.pow(10, qdb / 20)), a0 = 1 + al;
      if (type === 'lp') { f.b0 = (1 - c) / 2 / a0; f.b1 = (1 - c) / a0; }
      else { f.b0 = (1 + c) / 2 / a0; f.b1 = -(1 + c) / a0; }
      f.b2 = f.b0; f.a1 = -2 * c / a0; f.a2 = (1 - al) / a0;
    }
    stepNotes() {
      const st = this.step, onB = this.mixOn, fo = this.fadeOut & ~this.mixWant, fi = this.fadeIn;
      if (!this.rows) return;
      for (let sl = 0; sl < this.songs.length; sl++) {
        const so = this.songs[sl];
        if (!((onB >>> sl) & 1) || !so) continue;
        let lg = 0.7;
        // crossfader : colonnes 1-2 = côté A, 3-4 = côté B ; au milieu les deux à fond
        lg *= ((sl % PER_PAGE) % 4 < 2) ? Math.min(1, 2 * (1 - this.xfade)) : Math.min(1, 2 * this.xfade);
        if (lg < 0.005) continue;
        if ((fo >>> sl) & 1) lg *= (COLS - st) / COLS;
        else if ((fi >>> sl) & 1) lg *= (st + 1) / COLS;
        for (let r = 0; r < ROWS; r++)
          if ((so[r] >>> st) & 1) this.play(this.rows[this.kit][r], GAIN[r] * lg);   // l'ambiance choisie, pour toutes
      }
    }
    process(_in, outputs) {
      const out = outputs[0], L = out[0], R = out[1], n = L.length;
      const HN = this.HIST_N, HM = HN - 1, EM = this.ECHO_N - 1, hist = this.hist, SR = this.SR;
      // filtre DJ : -1 passe-bas fermé, 0 neutre, +1 passe-haut fermé ; deux filtres en série, sans bascule
      const blk = n / SR;
      const kf = 1 - Math.exp(-blk / 0.03), kq = 1 - Math.exp(-blk / 0.05), ke = 1 - Math.exp(-blk / 0.035);
      const vT = this.mixFilt;
      this.vCur += (vT - this.vCur) * kf;
      this.qCur += ((vT < -0.03 ? 7 : 0.7) - this.qCur) * kq;
      this.qhCur += ((vT > 0.03 ? 7 : 0.7) - this.qhCur) * kq;
      this.biquad(this.lp, 'lp', 150 * Math.pow(20000 / 150, 1 + Math.min(this.vCur, 0)), this.qCur);
      this.biquad(this.hp, 'hp', 20 * Math.pow(6000 / 20, Math.max(this.vCur, 0)), this.qhCur);
      const master = this.volume / 100 * 0.9;
      this.eW += (this.echoV * 0.8 - this.eW) * ke;
      const perStep = Math.round(SR * 60 / this.bpm / 4);   // doubles croches
      const lp = this.lp, hp = this.hp;
      const ks = 1 - Math.pow(1 - 0.003, 22050 / SR), kg = 1 - Math.pow(1 - 0.004, 22050 / SR);   // mêmes temps qu'à 22 050 Hz
      for (let i = 0; i < n; i++) {
        const on = this.scratchOn;
        if (on && !this.wasOn) { this.back = 1; this.rate = 0; }
        if (!on && this.wasOn && this.playing && this.step >= 0) {
          // doigt levé : le morceau repart là où le disque l'a laissé, comme sur une platine
          const B = Math.floor(this.back), loop = perStep * COLS;
          const P = ((this.step * perStep + this.counter + loop - (B % loop)) % loop);
          this.step = Math.floor(P / perStep); this.counter = P % perStep;
          if (this.counter === 0) this.step = (this.step + COLS - 1) % COLS;
          this.hw = (this.hw + HN - (B % HN)) & HM;   // la bande est rembobinée aussi
          this.back = 1;
        }
        this.wasOn = on;
        if (!this.playing) { this.step = -1; this.counter = 0; this.playStep = -1; }
        else if (!on && this.counter === 0) {
          this.step = (this.step + 1) % COLS;
          if (this.step === 0) {
            if (this.fadeOut) { this.mixOn &= ~this.fadeOut; this.fadeOut = 0; this.fadeIn = 0; }
            if (this.mixOn !== this.mixWant) {
              if (this.fadeMode) {   // fondu : ce qui s'arrête baisse sur un tour pendant que ce qui démarre monte
                this.fadeOut = this.mixOn & ~this.mixWant; this.fadeIn = this.mixWant & ~this.mixOn;
                this.mixOn = this.mixWant | this.fadeOut;
              } else this.mixOn = this.mixWant;
            }
          }
          this.playStep = this.step;
          this.stepNotes();
        }
        if (this.playing && !on && ++this.counter >= perStep) this.counter = 0;
        let x = on ? 0 : this.mixNext() * master;   // doigt sur le disque : le morceau est tenu
        const live = x;
        // Répéter : les deux derniers pas tournent en boucle, le tempo continue dessous
        const rp = this.repeatOn && this.playing;
        if (rp && !this.wasRep) { this.repLen = perStep * 2; this.repStart = (this.hw + HN - this.repLen) & HM; this.repPos = 0; }
        this.wasRep = rp;
        if (rp || this.gr > 0.001) {
          let e = 1;
          const F = 64 * SR / 22050;
          if (this.repPos < F) e = this.repPos / F;                       // pas de clic aux raccords
          else if (this.repPos > this.repLen - F) e = (this.repLen - this.repPos) / F;
          const rs = hist[(this.repStart + this.repPos) & HM] * e;
          if (++this.repPos >= this.repLen) this.repPos = 0;
          this.gr += ((rp ? 1 : 0) - this.gr) * kg;
          x = x * (1 - this.gr) + rs * this.gr;
        } else this.gr = 0;
        // disque de scratch
        if (on || this.g > 0.001) {
          this.rate += (this.scratchRate * (on ? 1 : 0) - this.rate) * ks;   // doigt lissé sur ≈ 15 ms
          this.back += (on || !this.playing ? 0 : 1) - this.rate;           // distance derrière le présent
          if (this.back < 1) { this.back = 1; this.rate = 0; }              // pas plus loin que le présent
          if (this.back > HN - 4) { this.back = HN - 4; this.rate = 0; }
          const pos = this.hw - this.back + HN, i0 = Math.floor(pos), fr = pos - i0;
          const a = hist[i0 & HM], b = hist[(i0 + 1) & HM];
          this.g += ((on ? 1 : 0) - this.g) * kg;                           // fondu ≈ 10 ms, sans clic
          x = x * (1 - this.g) + (a + (b - a) * fr) * this.g;
        } else this.g = 0;
        // la bande garde le morceau tel qu'il joue (ni répété ni scratché), à l'arrêt elle ne bouge pas
        if (!on && this.playing) { hist[this.hw] = live; this.hw = (this.hw + 1) & HM; }
        // écho calé sur le tempo (3 doubles croches), dosé par le fader
        if (this.eW > 0.0005 || this.echoV > 0) {
          const dl = Math.min(perStep * 3, EM);
          const d = this.echo[(this.ew + this.ECHO_N - dl) & EM];
          this.echo[this.ew] = x + d * (0.3 + 0.4 * this.eW);
          this.ew = (this.ew + 1) & EM;
          x += d * this.eW;
        }
        let y = lp.b0 * x + lp.b1 * lp.x1 + lp.b2 * lp.x2 - lp.a1 * lp.y1 - lp.a2 * lp.y2;
        lp.x2 = lp.x1; lp.x1 = x; lp.y2 = lp.y1; lp.y1 = y;
        const z = hp.b0 * y + hp.b1 * hp.x1 + hp.b2 * hp.x2 - hp.a1 * hp.y1 - hp.a2 * hp.y2;
        hp.x2 = hp.x1; hp.x1 = y; hp.y2 = hp.y1; hp.y1 = z;
        const o = Math.tanh(z) * 0.79;   // limiteur doux, comme sur la carte
        L[i] = o; if (R) R[i] = o;
      }
      // où en est le morceau dans la mesure (le disque fait un tour par mesure)
      if (this.playing && this.step >= 0) {
        const loop = perStep * COLS;
        let p = this.step * perStep + this.counter - (this.scratchOn ? Math.floor(this.back) : 0);
        p = ((p % loop) + loop) % loop;
        this.discPos = p / loop;
      }
      if (++this.blocks % 4 === 0) {
        this.port.postMessage({ step: this.playStep, mixOn: this.mixOn, fadeOut: this.fadeOut, discPos: this.discPos });
      }
      return true;
    }
  }
  registerProcessor('musicpad-mixer', Mixer);
}

// ---------- l'écran de la table ----------
const Mixer = (() => {
  const COLS = 16, PER_PAGE = 8;
  const XA = '#f472b6', XB = '#38bdf8';
  let node = null, ready = false;
  const mx = {
    open: false, playing: false, page: 0, mixWant: 0, mixOn: 0, fadeOut: 0, step: -1, discPos: 0,
    chain: false, fadeMode: false, repeat: false, scratch: false,
    filt: 0, echo: 0, xfade: 0.5, nope: -1,
  };
  const el = {};
  const padEls = [], segEls = [], noteEls = [], kitEls = [], fxEls = [], pageEls = [];

  function send(v) { if (node) node.port.postMessage({ type: 'set', v }); }

  // Charge le moteur et lui passe les sons déjà fabriqués par sounds.js.
  async function init(ctx, bank, light) {
    if (!ctx.audioWorklet) return false;
    // Blob d'abord ; ouvert depuis le disque (file://), Chromium refuse les Blob : une adresse data: passe.
    const code = `(${mixerWorkletSource.toString()})()`;
    const url = URL.createObjectURL(new Blob([code], { type: 'text/javascript' }));
    try { await ctx.audioWorklet.addModule(url); }
    catch (e) { await ctx.audioWorklet.addModule('data:text/javascript;charset=utf-8,' + encodeURIComponent(code)); }
    finally { URL.revokeObjectURL(url); }
    node = new AudioWorkletNode(ctx, 'musicpad-mixer', { numberOfInputs: 0, outputChannelCount: [2] });
    node.connect(ctx.destination);
    const data = (b) => b.getChannelData(0).slice();
    const rows = Bank.KITS.map((k) => [
      ...Bank.NOTES.map((n) => data(bank.kits[k].notes[n])),
      data(bank.kits[k].bass), data(bank.drums.clap), data(bank.drums.hat), data(bank.drums.kick),
    ]);
    const fx = Bank.EFFECTS.map((f) => data(bank.fx[f.id]));
    node.port.postMessage({ type: 'bank', rows, fx, sr: bank.kits[Bank.KITS[0]].bass.sampleRate, maxVoices: light ? 14 : 40 });
    node.port.onmessage = (e) => fromEngine(e.data);
    ready = true;
    return true;
  }

  // les morceaux enregistrés, en masques de bits comme sur la carte
  function pushSongs() {
    send({ songs: songs.map((s) => s && s.grid.map((row) => row.reduce((m, on, c) => m | (on ? 1 << c : 0), 0))) });
  }
  const kitIndex = () => Math.max(0, Bank.KITS.indexOf(state.kit));

  function build() {
    el.root = $('mixer');
    el.play = $('mxPlay'); el.bpm = $('mxBpm'); el.pages = $('mxPages');
    el.fade = $('mxFade'); el.repeat = $('mxRepeat'); el.chain = $('mxChain');
    el.progress = $('mxProgress'); el.pads = $('mxPads'); el.notes = $('mxNotes'); el.kits = $('mxKits');
    el.disc = $('mxDisc'); el.fx = $('mxFx');
    el.filt = $('mxFilt'); el.echo = $('mxEcho'); el.xfade = $('mxXfade');

    for (let p = 0; p < PAGES; p++) {
      const b = document.createElement('button');
      b.className = 'mx-page';
      b.style.setProperty('--c', PAGE_COLORS[p]);
      b.textContent = p + 1;
      b.setAttribute('aria-label', 'Page ' + (p + 1));
      b.addEventListener('click', () => { mx.page = p; render(); });
      el.pages.appendChild(b);
      pageEls.push(b);
    }
    for (let c = 0; c < COLS; c++) {
      const s = document.createElement('i');
      if (c % 4 === 0) s.className = 'beat';
      el.progress.appendChild(s);
      segEls.push(s);
    }
    for (let k = 0; k < PER_PAGE; k++) {
      const b = document.createElement('button');
      b.className = 'mx-pad';
      const side = k % 4 < 2 ? 'A' : 'B';
      b.innerHTML = `<span class="ab" style="color:${side === 'A' ? XA : XB}">${side}</span><span class="e"></span><canvas></canvas>`;
      b.addEventListener('pointerdown', (e) => { e.preventDefault(); tapPad(k); });
      el.pads.appendChild(b);
      padEls.push(b);
    }
    ROWS.forEach((row, r) => {
      const b = document.createElement('button');
      b.className = 'mx-note';
      b.textContent = row.emoji;
      b.style.setProperty('--c', row.color);
      b.setAttribute('aria-label', 'Jouer ce son');
      b.addEventListener('pointerdown', (e) => { e.preventDefault(); note(r); flash(b, 150); });
      el.notes.appendChild(b);
      noteEls.push(b);
    });
    Bank.KITS.forEach((k) => {
      const b = document.createElement('button');
      b.className = 'mx-kit';
      b.textContent = KIT_INFO[k].emoji;
      b.setAttribute('aria-label', KIT_INFO[k].name);
      b.addEventListener('click', () => { state.kit = k; renderKits(); save(); send({ kit: kitIndex() }); note(0); render(); });
      el.kits.appendChild(b);
      kitEls.push(b);
    });
    Bank.EFFECTS.forEach((f, i) => {
      const b = document.createElement('button');
      b.className = 'pad mx-fx';
      b.style.setProperty('--c', f.color);
      b.style.setProperty('--dim', f.color + '38');
      b.innerHTML = `<span class="e">${f.emoji}</span><span class="l">${f.label}</span>`;
      b.addEventListener('pointerdown', (e) => {
        e.preventDefault();
        if (node) node.port.postMessage({ type: 'fx', i });
        b.classList.remove('hit'); void b.offsetWidth; b.classList.add('hit');
        clearTimeout(b._t); b._t = setTimeout(() => b.classList.remove('hit'), 180);
      });
      el.fx.appendChild(b);
      fxEls.push(b);
    });

    $('mxGrid').addEventListener('click', close);
    el.play.addEventListener('click', () => setPlaying(!mx.playing));
    $('mxSlower').addEventListener('click', () => { setBpm(state.bpm - BPM_STEP); send({ bpm: state.bpm }); render(); });
    $('mxFaster').addEventListener('click', () => { setBpm(state.bpm + BPM_STEP); send({ bpm: state.bpm }); render(); });
    el.fade.addEventListener('click', () => { mx.fadeMode = !mx.fadeMode; send({ fadeMode: mx.fadeMode }); render(); });
    el.chain.addEventListener('click', () => { mx.chain = !mx.chain; render(); });
    // Répéter : tant qu'on appuie
    const repOn = (e) => { e.preventDefault(); el.repeat.setPointerCapture?.(e.pointerId); mx.repeat = true; send({ repeatOn: true }); render(); };
    const repOff = () => { if (!mx.repeat) return; mx.repeat = false; send({ repeatOn: false }); render(); };
    el.repeat.addEventListener('pointerdown', repOn);
    ['pointerup', 'pointercancel', 'lostpointercapture'].forEach((t) => el.repeat.addEventListener(t, repOff));

    // faders : le filtre et le crossfader s'accrochent au milieu
    el.filt.addEventListener('input', () => {
      let v = Number(el.filt.value) / 100;
      if (Math.abs(v) < 0.06) { v = 0; el.filt.value = 0; }
      mx.filt = v; send({ mixFilt: v }); paintFaders();
    });
    el.echo.addEventListener('input', () => { mx.echo = Number(el.echo.value) / 100; send({ echoV: mx.echo }); paintFaders(); });
    el.xfade.addEventListener('input', () => {
      let v = Number(el.xfade.value) / 100;
      if (Math.abs(v - 0.5) < 0.05) { v = 0.5; el.xfade.value = 50; }
      mx.xfade = v; send({ xfade: v }); paintFaders();
    });

    discSetup();
    paintFaders();
  }

  function flash(b, ms) {
    b.classList.add('hit');
    clearTimeout(b._t);
    b._t = setTimeout(() => b.classList.remove('hit'), ms);
  }
  function note(r) { if (node) { ctx.resume(); node.port.postMessage({ type: 'note', r }); } }

  function paintFaders() {
    // la couleur part du milieu pour le filtre, du bord gauche pour l'écho, autour du bouton pour le crossfader
    const f = (mx.filt + 1) * 50, a = Math.min(50, f), b = Math.max(50, f);
    el.filt.style.background = `linear-gradient(90deg, var(--line) ${a}%, #38bdf8 ${a}%, #38bdf8 ${b}%, var(--line) ${b}%)`;
    el.echo.style.background = `linear-gradient(90deg, #a78bfa ${mx.echo * 100}%, var(--line) ${mx.echo * 100}%)`;
  }

  function setPlaying(on) {
    if (!ready) return;
    ctx.resume();
    mx.playing = on;
    send({ playing: on, mixWant: mx.mixWant });
    if (on) mx.mixOn = mx.mixWant;
    render();
  }

  function tapPad(k) {
    const sl = mx.page * PER_PAGE + k;
    if (!songs[sl]) {
      mx.nope = sl; render();
      setTimeout(() => { if (mx.nope === sl) { mx.nope = -1; render(); } }, 300);
      return;
    }
    const bit = 1 << sl;
    if (mx.chain && !(mx.mixWant & bit)) mx.mixWant = bit;   // enchaîner : celle-ci remplace les autres
    else mx.mixWant ^= bit;
    if (!mx.playing) {          // lancer une boucle à l'arrêt démarre la lecture
      mx.mixOn = mx.mixWant;
      send({ mixWant: mx.mixWant });
      if (mx.mixWant) setPlaying(true);
    } else send({ mixWant: mx.mixWant });
    render();
  }

  function fromEngine(m) {
    const changed = m.mixOn !== mx.mixOn || m.fadeOut !== mx.fadeOut;
    mx.mixOn = m.mixOn; mx.fadeOut = m.fadeOut; mx.discPos = m.discPos;
    if (m.step !== mx.step) { mx.step = m.step; renderProgress(); }
    if (changed) render();
  }

  // ---------- disque ----------
  let dk = null;
  function discSetup() {
    const c = el.disc;
    dk = { angle: -Math.PI / 2, touchA: 0, touchT: 0, lastMove: 0, id: null };
    const center = () => { const r = c.getBoundingClientRect(); return [r.left + r.width / 2, r.top + r.height / 2, r.width / 2]; };
    c.addEventListener('pointerdown', (e) => {
      const [cx, cy, R] = center();
      if (Math.hypot(e.clientX - cx, e.clientY - cy) > R || dk.id !== null) return;   // un seul doigt mène le disque
      e.preventDefault();
      c.setPointerCapture(e.pointerId);
      dk.id = e.pointerId;
      dk.touchA = Math.atan2(e.clientY - cy, e.clientX - cx);
      dk.touchT = performance.now(); dk.lastMove = dk.touchT;
      mx.scratch = true;
      if (node) { ctx.resume(); send({ scratchOn: true, scratchRate: 0 }); }
    });
    c.addEventListener('pointermove', (e) => {
      if (e.pointerId !== dk.id) return;
      const [cx, cy, R] = center();
      const a = Math.atan2(e.clientY - cy, e.clientX - cx);
      let d = a - dk.touchA;
      if (d > Math.PI) d -= 2 * Math.PI;
      if (d < -Math.PI) d += 2 * Math.PI;
      const t = performance.now(), dt = (t - dk.touchT) / 1000;
      if (dt < 0.004) return;
      if (Math.hypot(e.clientX - cx, e.clientY - cy) > R * 0.26) {   // trop près du centre, l'angle ne veut rien dire
        // un tour de disque = une mesure
        const rate = Math.max(-4, Math.min(4, d / (2 * Math.PI) / dt * (240 / state.bpm)));
        send({ scratchRate: rate });
        if (!mx.playing) dk.angle += d;   // en lecture, le repère suit la position réelle
      }
      dk.touchA = a; dk.touchT = t; dk.lastMove = t;
    });
    const up = (e) => {
      if (e.pointerId !== dk.id) return;
      dk.id = null;
      mx.scratch = false;
      send({ scratchOn: false, scratchRate: 0 });
    };
    c.addEventListener('pointerup', up);
    c.addEventListener('pointercancel', up);
  }
  function drawDisc() {
    const c = el.disc, dpr = window.devicePixelRatio || 1;
    const size = Math.round(c.clientWidth * dpr);
    if (!size) return;
    if (c.width !== size) { c.width = c.height = size; }
    const g = c.getContext('2d'), R = size / 2;
    g.clearRect(0, 0, size, size);
    const circle = (r, col) => { g.beginPath(); g.arc(R, R, r, 0, 2 * Math.PI); g.fillStyle = col; g.fill(); };
    circle(R, '#3f3f46');
    circle(R * 0.97, '#18181b');
    g.strokeStyle = '#27272a'; g.lineWidth = Math.max(1, dpr);
    for (let r = 0.36; r < 0.72; r += 0.06) { g.beginPath(); g.arc(R, R, R * r, 0, 2 * Math.PI); g.stroke(); }   // sillons
    circle(R * 0.3, mx.scratch ? '#facc15' : '#ec4899');   // étiquette
    circle(R * 0.04, '#18181b');
    // cadran : 16 pas, les 4 temps plus longs, le 1 en rose
    for (let s = 0; s < COLS; s++) {
      const a = -Math.PI / 2 + 2 * Math.PI * s / COLS, beat = s % 4 === 0;
      const r0 = R * (beat ? 0.89 : 0.93), r1 = R * 0.97;
      g.strokeStyle = s === 0 ? '#ec4899' : beat ? '#ffffff' : '#71717a';
      g.lineWidth = (beat ? 3 : 1.5) * dpr;
      g.beginPath(); g.moveTo(R + Math.cos(a) * r0, R + Math.sin(a) * r0); g.lineTo(R + Math.cos(a) * r1, R + Math.sin(a) * r1); g.stroke();
    }
    // repère : position du morceau dans la mesure
    if (mx.playing) dk.angle = -Math.PI / 2 + 2 * Math.PI * mx.discPos;
    const mr = R * 0.77;
    g.beginPath(); g.arc(R + Math.cos(dk.angle) * mr, R + Math.sin(dk.angle) * mr, R * 0.07, 0, 2 * Math.PI);
    g.fillStyle = mx.scratch ? '#facc15' : '#ffffff'; g.fill();
  }
  function frame() {
    if (!mx.open) return;
    // doigt immobile sur le disque = disque arrêté
    if (mx.scratch && performance.now() - dk.lastMove > 40) { send({ scratchRate: 0 }); dk.lastMove = Infinity; }
    drawDisc();
    requestAnimationFrame(frame);
  }

  // ---------- affichage ----------
  function renderProgress() {
    const lit = mx.playing && mx.mixOn;
    segEls.forEach((s, c) => {
      s.classList.toggle('cur', mx.playing && c === mx.step);
      s.classList.toggle('lit', !!lit);
    });
  }
  function render() {
    if (!el.root) return;
    el.play.classList.toggle('on', mx.playing);
    el.play.textContent = mx.playing ? '■' : '▶';
    el.bpm.textContent = state.bpm;
    pageEls.forEach((b, p) => {
      b.setAttribute('aria-selected', String(p === mx.page));
      b.classList.toggle('busy', ((mx.mixWant >>> (p * PER_PAGE)) & 0xff) !== 0);
    });
    el.fade.classList.toggle('on', mx.fadeMode);
    el.repeat.classList.toggle('on', mx.repeat);
    el.chain.classList.toggle('on', mx.chain);
    padEls.forEach((b, k) => {
      const sl = mx.page * PER_PAGE + k, so = songs[sl];
      const on = (mx.mixOn >>> sl) & 1, want = (mx.mixWant >>> sl) & 1;
      b.classList.toggle('empty', !so);
      b.classList.toggle('lit', !!(so && on && want));
      b.classList.toggle('pending', !!(so && on !== want));
      b.classList.toggle('nope', mx.nope === sl);
      b.querySelector('.e').textContent = SLOT_ANIMALS[sl];
      b.setAttribute('aria-label', (want ? 'Arrêter ' : 'Lancer ') + SLOT_ANIMALS[sl]);
      drawThumb(b.querySelector('canvas'), so);
    });
    kitEls.forEach((b, i) => b.setAttribute('aria-checked', String(Bank.KITS[i] === state.kit)));
    renderProgress();
  }

  function open() {
    if (!ready) return;
    const gridWasPlaying = playing;
    if (gridWasPlaying) stop();
    mx.open = true;
    mx.page = currentSlot >= 0 ? Math.floor(currentSlot / PER_PAGE) : 0;
    pushSongs();
    send({ bpm: state.bpm, kit: kitIndex(), volume: settings.volume, mixFilt: mx.filt, echoV: mx.echo, xfade: mx.xfade, fadeMode: mx.fadeMode });
    document.body.classList.add('mixing');
    el.root.hidden = false;
    render();
    if (gridWasPlaying) setPlaying(true);   // la musique continue, ce sont les boucles de la table qui jouent
    requestAnimationFrame(frame);
  }
  function close() {
    const wasPlaying = mx.playing;
    mx.open = false; mx.playing = false; mx.repeat = false; mx.scratch = false;
    mx.mixWant = 0; mx.mixOn = 0; mx.fadeOut = 0; mx.step = -1;
    if (dk) dk.id = null;
    if (node) node.port.postMessage({ type: 'reset' });   // en quittant la table, les boucles s'arrêtent et la grille reprend
    el.root.hidden = true;
    document.body.classList.remove('mixing');
    if (wasPlaying) start();
  }
  function stopAll() { if (mx.playing) setPlaying(false); }

  return {
    init, build, open, close, render, stopAll, pushSongs,
    isOpen: () => mx.open, isReady: () => ready,
    togglePlay: () => setPlaying(!mx.playing),
    setVolume: (v) => send({ volume: v }),
  };
})();
