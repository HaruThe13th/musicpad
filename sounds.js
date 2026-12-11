'use strict';
/*
 * Banque de sons de MusicPad.
 *
 * Tous les sons sont fabriqués ici, par synthèse, au démarrage de l'appli :
 * rien n'est téléchargé, rien n'est soumis à droits d'auteur, et tout marche hors ligne.
 *
 * Les notes sont dans la gamme pentatonique de La mineur (La, Do, Ré, Mi, Sol).
 * Dans cette gamme, n'importe quelle combinaison de notes sonne juste ensemble.
 */
const Bank = (() => {
  // fréquence d'échantillonnage des sons fabriqués (22050 en version légère : deux fois moins de calcul et de mémoire)
  let SR = 44100;
  const FREQ = { A2: 110, A3: 220, C4: 261.63, D4: 293.66, E4: 329.63, G4: 392.0, A4: 440 };

  // ---------- outils ----------
  function noise(c, dur) {
    const len = Math.ceil(c.sampleRate * dur);
    const b = c.createBuffer(1, len, c.sampleRate);
    const d = b.getChannelData(0);
    for (let i = 0; i < len; i++) d[i] = Math.random() * 2 - 1;
    const s = c.createBufferSource();
    s.buffer = b;
    return s;
  }
  function osc(c, type, freq) {
    const o = c.createOscillator();
    o.type = type;
    o.frequency.value = freq;
    return o;
  }
  function filt(c, type, freq, q = 1) {
    const f = c.createBiquadFilter();
    f.type = type;
    f.frequency.value = freq;
    f.Q.value = q;
    return f;
  }
  function gain(c, v = 1) {
    const g = c.createGain();
    g.gain.value = v;
    return g;
  }
  // enveloppe : montée en `a` secondes jusqu'à `peak`, puis descente en `d` secondes
  function env(param, peak, a, d, t = 0) {
    param.setValueAtTime(0.0001, t);
    param.exponentialRampToValueAtTime(peak, t + a);
    param.exponentialRampToValueAtTime(0.0001, t + a + d);
  }
  function normalize(buf, target) {
    const d = buf.getChannelData(0);
    let m = 0;
    for (let i = 0; i < d.length; i++) m = Math.max(m, Math.abs(d[i]));
    if (m > 0) {
      const k = target / m;
      for (let i = 0; i < d.length; i++) d[i] *= k;
    }
    // petit fondu final pour éviter les clics
    const fade = Math.min(d.length, Math.floor(SR * 0.005));
    for (let i = 0; i < fade; i++) d[d.length - 1 - i] *= i / fade;
    return buf;
  }
  async function render(dur, build) {
    const c = new OfflineAudioContext(1, Math.ceil(SR * dur), SR);
    build(c, c.destination);
    return normalize(await c.startRendering(), 0.9);
  }

  // ---------- batterie (commune à tous les kits) ----------
  const DRUMS = {
    kick: [0.5, (c, out) => {
      const o = osc(c, 'sine', 170);
      o.frequency.setValueAtTime(170, 0);
      o.frequency.exponentialRampToValueAtTime(45, 0.12);
      const g = gain(c);
      env(g.gain, 1, 0.002, 0.45);
      o.connect(g).connect(out);
      o.start(0);
      const n = noise(c, 0.008);
      n.connect(gain(c, 0.25)).connect(out);
      n.start(0);
    }],
    clap: [0.35, (c, out) => {
      const n = noise(c, 0.35);
      const g = gain(c, 0);
      [0, 0.011, 0.022].forEach((t) => {
        g.gain.setValueAtTime(1, t);
        g.gain.exponentialRampToValueAtTime(0.1, t + 0.009);
      });
      g.gain.setValueAtTime(0.9, 0.033);
      g.gain.exponentialRampToValueAtTime(0.0001, 0.3);
      n.connect(filt(c, 'bandpass', 1400, 0.9)).connect(g).connect(out);
      n.start(0);
    }],
    hat: [0.1, (c, out) => {
      const n = noise(c, 0.1);
      const g = gain(c);
      env(g.gain, 1, 0.002, 0.06);
      n.connect(filt(c, 'highpass', 7000)).connect(g).connect(out);
      n.start(0);
    }],
  };

  // ---------- les trois kits de synthé ----------
  const KITS = {
    // 🤖 gros synthé « robot » filtré, très French Touch
    robot: {
      noteLen: 0.5,
      note(c, out, f) {
        const lp = filt(c, 'lowpass', 5000, 8);
        lp.frequency.setValueAtTime(5000, 0);
        lp.frequency.exponentialRampToValueAtTime(700, 0.35);
        [-8, 8].forEach((det) => {
          const s = osc(c, 'sawtooth', f);
          s.detune.value = det;
          s.connect(lp);
          s.start(0);
        });
        const sq = osc(c, 'square', f / 2);
        sq.connect(gain(c, 0.3)).connect(lp);
        sq.start(0);
        const g = gain(c);
        env(g.gain, 1, 0.005, 0.45);
        lp.connect(g).connect(out);
      },
      bassLen: 0.4,
      bass(c, out, f) {
        const lp = filt(c, 'lowpass', 1200, 5);
        lp.frequency.setValueAtTime(1400, 0);
        lp.frequency.exponentialRampToValueAtTime(220, 0.3);
        const s = osc(c, 'sawtooth', f);
        const sub = osc(c, 'sine', f / 2);
        s.connect(lp);
        sub.connect(gain(c, 0.8)).connect(lp);
        const g = gain(c);
        env(g.gain, 1, 0.004, 0.36);
        lp.connect(g).connect(out);
        s.start(0);
        sub.start(0);
      },
    },
    // 🪩 guitare/clavier « funky » qui claque
    disco: {
      noteLen: 0.35,
      note(c, out, f) {
        const lp = filt(c, 'lowpass', 7000, 12);
        lp.frequency.setValueAtTime(7000, 0);
        lp.frequency.exponentialRampToValueAtTime(400, 0.18);
        const s = osc(c, 'sawtooth', f);
        const s2 = osc(c, 'square', f * 2);
        s.connect(lp);
        s2.connect(gain(c, 0.2)).connect(lp);
        const g = gain(c);
        env(g.gain, 1, 0.003, 0.3);
        lp.connect(g).connect(out);
        s.start(0);
        s2.start(0);
      },
      bassLen: 0.3,
      bass(c, out, f) {
        const lp = filt(c, 'lowpass', 900, 8);
        lp.frequency.setValueAtTime(1600, 0);
        lp.frequency.exponentialRampToValueAtTime(200, 0.15);
        const s = osc(c, 'square', f);
        s.connect(lp);
        const g = gain(c);
        env(g.gain, 1, 0.003, 0.26);
        lp.connect(g).connect(out);
        s.start(0);
      },
    },
    // 🚀 cloches spatiales (synthèse FM)
    espace: {
      noteLen: 1.4,
      note(c, out, f) {
        const car = osc(c, 'sine', f);
        const mod = osc(c, 'sine', f * 2);
        const mg = gain(c);
        mg.gain.setValueAtTime(f * 4, 0);
        mg.gain.exponentialRampToValueAtTime(f * 0.1, 1.0);
        mod.connect(mg).connect(car.frequency);
        const shimmer = osc(c, 'sine', f * 2);
        const g = gain(c);
        env(g.gain, 1, 0.005, 1.35);
        car.connect(g);
        shimmer.connect(gain(c, 0.15)).connect(g);
        g.connect(out);
        car.start(0);
        mod.start(0);
        shimmer.start(0);
      },
      bassLen: 0.7,
      bass(c, out, f) {
        const s = osc(c, 'sine', f);
        const t = osc(c, 'triangle', f);
        const g = gain(c);
        env(g.gain, 1, 0.01, 0.65);
        s.connect(g);
        t.connect(gain(c, 0.5)).connect(g);
        g.connect(out);
        s.start(0);
        t.start(0);
      },
    },
  };

  // ---------- les effets (pads du bas) ----------
  const EFFECTS = [
    { id: 'laser', label: 'Laser', emoji: '⚡', color: '#facc15', dur: 0.45, build(c, out) {
      const o = osc(c, 'square', 2000);
      o.frequency.setValueAtTime(2000, 0);
      o.frequency.exponentialRampToValueAtTime(100, 0.4);
      const g = gain(c);
      env(g.gain, 1, 0.003, 0.4);
      o.connect(filt(c, 'lowpass', 5000)).connect(g).connect(out);
      o.start(0);
    } },
    { id: 'robot', label: 'Robot', emoji: '🤖', color: '#94a3b8', dur: 0.9, build(c, out) {
      const src = osc(c, 'sawtooth', 110);
      src.frequency.setValueAtTime(110, 0);
      src.frequency.linearRampToValueAtTime(131, 0.4);
      src.frequency.linearRampToValueAtTime(110, 0.8);
      const g = gain(c, 0);
      g.gain.setValueAtTime(0.0001, 0);
      g.gain.exponentialRampToValueAtTime(1, 0.03);
      g.gain.setValueAtTime(1, 0.65);
      g.gain.exponentialRampToValueAtTime(0.0001, 0.88);
      // trois « formants » qui glissent de « o » à « a » : une voix de robot
      [[400, 750, 8, 1], [800, 1150, 8, 0.7], [2500, 2600, 10, 0.3]].forEach(([a, b, q, v]) => {
        const bp = filt(c, 'bandpass', a, q);
        bp.frequency.setValueAtTime(a, 0);
        bp.frequency.linearRampToValueAtTime(b, 0.5);
        src.connect(bp).connect(gain(c, v)).connect(g);
      });
      g.connect(out);
      src.start(0);
    } },
    { id: 'montee', label: 'Fusée', emoji: '🚀', color: '#38bdf8', dur: 2.0, build(c, out) {
      const n = noise(c, 2);
      const bp = filt(c, 'bandpass', 200, 3);
      bp.frequency.setValueAtTime(200, 0);
      bp.frequency.exponentialRampToValueAtTime(8000, 1.8);
      const s = osc(c, 'sawtooth', 110);
      s.frequency.setValueAtTime(110, 0);
      s.frequency.exponentialRampToValueAtTime(880, 1.8);
      const g = gain(c, 0);
      g.gain.setValueAtTime(0.05, 0);
      g.gain.exponentialRampToValueAtTime(1, 1.8);
      g.gain.exponentialRampToValueAtTime(0.0001, 1.98);
      n.connect(bp).connect(g);
      s.connect(gain(c, 0.12)).connect(g);
      g.connect(out);
      n.start(0);
      s.start(0);
    } },
    { id: 'boum', label: 'Boum', emoji: '💥', color: '#fb923c', dur: 1.8, build(c, out) {
      const n = noise(c, 1.8);
      const g = gain(c);
      env(g.gain, 0.6, 0.002, 1.7);
      n.connect(filt(c, 'highpass', 3000)).connect(g).connect(out);
      n.start(0);
      const o = osc(c, 'sine', 90);
      o.frequency.setValueAtTime(90, 0);
      o.frequency.exponentialRampToValueAtTime(38, 0.6);
      const g2 = gain(c);
      env(g2.gain, 1, 0.003, 0.9);
      o.connect(g2).connect(out);
      o.start(0);
    } },
    { id: 'boing', label: 'Boing', emoji: '🦘', color: '#4ade80', dur: 0.6, build(c, out) {
      const o = osc(c, 'triangle', 150);
      o.frequency.setValueAtTime(150, 0);
      o.frequency.exponentialRampToValueAtTime(600, 0.15);
      o.frequency.exponentialRampToValueAtTime(300, 0.3);
      o.frequency.exponentialRampToValueAtTime(500, 0.45);
      const g = gain(c);
      env(g.gain, 1, 0.005, 0.55);
      o.connect(g).connect(out);
      o.start(0);
    } },
    { id: 'accord', label: 'Accord', emoji: '🌈', color: '#f472b6', dur: 1.0, build(c, out) {
      const lp = filt(c, 'lowpass', 3000, 4);
      lp.frequency.setValueAtTime(3000, 0);
      lp.frequency.exponentialRampToValueAtTime(800, 0.6);
      [FREQ.A3, FREQ.C4, FREQ.E4, FREQ.A4].forEach((f, i) => {
        const s = osc(c, 'sawtooth', f);
        s.detune.value = i % 2 ? 6 : -6;
        s.connect(lp);
        s.start(0);
      });
      const g = gain(c);
      env(g.gain, 1, 0.005, 0.9);
      lp.connect(g).connect(out);
    } },
    { id: 'scratch', label: 'Scratch', emoji: '💿', color: '#a78bfa', dur: 0.55, build(c, out) {
      const s = osc(c, 'sawtooth', 150);
      s.frequency.setValueCurveAtTime(new Float32Array([150, 700, 200, 900, 120, 600, 150]), 0, 0.5);
      const g = gain(c, 0);
      g.gain.setValueCurveAtTime(new Float32Array([0, 1, 0.2, 1, 0.1, 1, 0]), 0, 0.5);
      s.connect(filt(c, 'bandpass', 1200, 1)).connect(g).connect(out);
      s.start(0);
    } },
    { id: 'sirene', label: 'Sirène', emoji: '🚨', color: '#ef4444', dur: 1.5, build(c, out) {
      const o = osc(c, 'triangle', 700);
      const lfo = osc(c, 'sine', 3);
      lfo.connect(gain(c, 250)).connect(o.frequency);
      const g = gain(c, 0);
      g.gain.setValueAtTime(0.0001, 0);
      g.gain.exponentialRampToValueAtTime(1, 0.05);
      g.gain.setValueAtTime(1, 1.2);
      g.gain.exponentialRampToValueAtTime(0.0001, 1.45);
      o.connect(g).connect(out);
      o.start(0);
      lfo.start(0);
    } },
    // ---- seulement sur la table de mixage (mode expert), comme sur la carte ----
    { id: 'corne', label: 'Corne', emoji: '📯', color: '#f59e0b', dur: 1.0, mixerOnly: true, build(c, out) {
      // corne de DJ : trois coups, cuivre désaccordé et saturé
      const lp = filt(c, 'lowpass', 2600, 2);
      const sat = c.createWaveShaper();
      const curve = new Float32Array(1024);
      for (let i = 0; i < 1024; i++) curve[i] = Math.tanh(((i / 1023) * 2 - 1) * 1.5 * 4);
      sat.curve = curve;
      const g = gain(c, 0);
      [[0, 0.12], [0.16, 0.12], [0.32, 0.6]].forEach(([t0, d]) => {
        g.gain.setValueAtTime(0, t0);
        g.gain.linearRampToValueAtTime(1, t0 + 0.01);
        g.gain.setValueAtTime(1, t0 + d - 0.04);
        g.gain.linearRampToValueAtTime(0, t0 + d);
      });
      [[466, 1], [470, 1], [233, 0.7]].forEach(([f, v]) => {
        const o = osc(c, 'sawtooth', f * 0.94);
        o.frequency.setValueAtTime(f * 0.94, 0);
        o.frequency.setValueAtTime(f, 0.02);       // l'attaque monte un peu, comme une vraie corne
        o.connect(gain(c, v * 0.25)).connect(lp);
        o.start(0);
      });
      lp.connect(sat).connect(g).connect(out);
    } },
    { id: 'piece', label: 'Pièce', emoji: '🪙', color: '#fde047', dur: 0.6, mixerOnly: true, build(c, out) {
      // pièce de jeu vidéo : deux notes carrées, la seconde s'éteint
      const o = osc(c, 'square', 988);
      o.frequency.setValueAtTime(1319, 0.08);
      const g = gain(c, 0.8);
      g.gain.setValueAtTime(0.8, 0.08);
      g.gain.exponentialRampToValueAtTime(0.0008, 0.58);
      o.connect(g).connect(out);
      o.start(0);
    } },
    { id: 'foule', label: 'Foule', emoji: '🙌', color: '#fb7185', dur: 2.4, mixerOnly: true, build(c, out) {
      // foule qui applaudit et crie : souffle filtré qui gonfle, avec des claquements au hasard
      const n = noise(c, 2.4);
      const mix = gain(c);
      n.connect(filt(c, 'bandpass', 900, 0.8)).connect(mix);
      n.connect(filt(c, 'bandpass', 2200, 1.2)).connect(gain(c, 0.6)).connect(mix);
      const len = Math.ceil(c.sampleRate * 2.4);
      const b = c.createBuffer(1, len, c.sampleRate);
      const d = b.getChannelData(0);
      for (let i = 0; i < len; i++) d[i] = (Math.random() * 2 - 1) * (Math.random() > 0.93 ? 3 : 0.3);
      const claps = c.createBufferSource();
      claps.buffer = b;
      claps.connect(filt(c, 'lowpass', 6000, 0)).connect(gain(c, 0.3)).connect(mix);
      const wob = gain(c, 0.75);
      [[3.1, 0.15], [7.3, 0.1]].forEach(([f, v]) => {
        const l = osc(c, 'sine', f);
        l.connect(gain(c, v)).connect(wob.gain);
        l.start(0);
      });
      const g = gain(c, 0);
      g.gain.setValueAtTime(0, 0);
      g.gain.linearRampToValueAtTime(1, 0.35);
      g.gain.setValueAtTime(1, 1.6);
      g.gain.exponentialRampToValueAtTime(0.001, 2.4);
      mix.connect(wob).connect(g).connect(out);
      n.start(0);
      claps.start(0);
    } },
  ];

  const NOTES = ['A4', 'G4', 'E4', 'D4', 'C4'];

  // Fabrique toute la banque. Renvoie { kits, drums, fx }.
  async function load(sampleRate = 44100) {
    SR = sampleRate;
    const bank = { kits: {}, drums: {}, fx: {} };
    const jobs = [];
    for (const [name, kit] of Object.entries(KITS)) {
      const k = (bank.kits[name] = { notes: {} });
      for (const n of NOTES) {
        jobs.push(render(kit.noteLen, (c, o) => kit.note(c, o, FREQ[n])).then((b) => (k.notes[n] = b)));
      }
      jobs.push(render(kit.bassLen, (c, o) => kit.bass(c, o, FREQ.A2)).then((b) => (k.bass = b)));
    }
    for (const [name, [dur, build]] of Object.entries(DRUMS)) {
      jobs.push(render(dur, build).then((b) => (bank.drums[name] = b)));
    }
    for (const fx of EFFECTS) {
      jobs.push(render(fx.dur, fx.build).then((b) => (bank.fx[fx.id] = b)));
    }
    await Promise.all(jobs);
    return bank;
  }

  return { load, EFFECTS, KITS: Object.keys(KITS), NOTES };
})();
