#include "synth.h"
#include <Arduino.h>
#include <math.h>

// ---------- outils de synthèse (équivalents des nœuds Web Audio) ----------

// Rampe exponentielle de v0 à v1 en T secondes (exponentialRampToValueAtTime).
static inline float expRamp(float v0, float v1, float t, float T) {
  if (t <= 0) return v0;
  if (t >= T) return v1;
  return v0 * powf(v1 / v0, t / T);
}

// Enveloppe de sounds.js : montée en a s jusqu'à peak, descente en d s.
static inline float env(float t, float peak, float a, float d) {
  if (t < a) return expRamp(0.0001f, peak, t, a);
  return expRamp(peak, 0.0001f, t - a, d);
}

static uint32_t rng = 22222;
static inline float noise() {
  rng = rng * 1664525u + 1013904223u;
  return (int32_t)rng / 2147483648.0f;
}

// Correction PolyBLEP : adoucit les sauts des dents de scie et des carrés,
// sinon ils replient des aigus parasites à 22 050 Hz.
static inline float blep(float t, float dt) {
  if (t < dt) { t /= dt; return t + t - t * t - 1; }
  if (t > 1 - dt) { t = (t - 1) / dt; return t * t + t + t + 1; }
  return 0;
}

enum Wave { SINE, SAW, SQUARE, TRI };

struct Osc {
  float ph = 0;
  float next(Wave w, float f) {
    float dt = f / SR, v;
    switch (w) {
      case SINE: v = sinf(2 * PI * ph); break;
      case SAW: v = 2 * ph - 1 - blep(ph, dt); break;
      case SQUARE: {
        v = ph < 0.5f ? 1 : -1;
        v += blep(ph, dt);
        float p2 = ph + 0.5f; if (p2 >= 1) p2 -= 1;
        v -= blep(p2, dt);
        break;
      }
      default: v = 4 * fabsf(ph - 0.5f) - 1; break;
    }
    ph += dt; if (ph >= 1) ph -= 1;
    return v;
  }
};

static inline float cents(float c) { return powf(2.0f, c / 1200.0f); }

// Biquad RBJ, réglé comme BiquadFilterNode : Q en dB pour passe-bas et passe-haut,
// Q « vrai » pour passe-bande.
enum FType { LP, HP, BP };
struct Biquad {
  float b0, b1, b2, a1, a2, x1 = 0, x2 = 0, y1 = 0, y2 = 0;
  uint32_t k = 0;
  // Fréquence qui glisse : recalcul des coefficients tous les 16 échantillons (0,7 ms),
  // inaudible et quatre fois plus rapide au démarrage.
  void sweep(FType t, float f, float q) { if ((k++ & 15) == 0) set(t, f, q); }
  void set(FType t, float f, float q) {
    if (f > SR * 0.45f) f = SR * 0.45f;
    float w = 2 * PI * f / SR, c = cosf(w), s = sinf(w);
    float alpha = (t == BP) ? s / (2 * q) : s / (2 * powf(10, q / 20));
    float a0 = 1 + alpha;
    if (t == LP) { b0 = (1 - c) / 2; b1 = 1 - c; b2 = b0; }
    else if (t == HP) { b0 = (1 + c) / 2; b1 = -(1 + c); b2 = b0; }
    else { b0 = alpha; b1 = 0; b2 = -alpha; }
    a1 = -2 * c; a2 = 1 - alpha;
    b0 /= a0; b1 /= a0; b2 /= a0; a1 /= a0; a2 /= a0;
  }
  float run(float x) {
    float y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
    x2 = x1; x1 = x; y2 = y1; y1 = y;
    return y;
  }
};

// ---------- rendu d'un son : calcul, normalisation à 0,9, fondu final ----------

static float *scratch;   // tampon flottant réutilisé, en PSRAM

template <typename F>
static Sample render(float dur, F build) {
  uint32_t n = (uint32_t)ceilf(SR * dur);
  for (uint32_t i = 0; i < n; i++) scratch[i] = build((float)i / SR);
  float m = 0;
  for (uint32_t i = 0; i < n; i++) m = fmaxf(m, fabsf(scratch[i]));
  float k = m > 0 ? 0.9f / m : 0;
  uint32_t fade = SR * 5 / 1000;
  Sample s{(int16_t *)ps_malloc(n * 2), n};
  for (uint32_t i = 0; i < n; i++) {
    float v = scratch[i] * k;
    if (i >= n - fade) v *= (float)(n - 1 - i) / fade;
    s.d[i] = (int16_t)(v * 32767);
  }
  return s;
}

// ---------- la banque ----------

static const float NOTE_HZ[5] = {440.0f, 392.0f, 329.63f, 293.66f, 261.63f}; // A4 G4 E4 D4 C4
static const float BASS_HZ = 110.0f;
static const float GAIN[ROWS] = {0.32f, 0.32f, 0.32f, 0.32f, 0.32f, 0.55f, 0.45f, 0.28f, 0.9f};

static Sample notes[KIT_COUNT][5], bass[KIT_COUNT], clap, hat, kick;

static Sample robotNote(float f) {
  Osc s1, s2, sq; Biquad lp;
  float d1 = f * cents(-8), d2 = f * cents(8);
  return render(0.5f, [&](float t) {
    lp.sweep(LP, expRamp(5000, 700, t, 0.35f), 8);
    float x = s1.next(SAW, d1) + s2.next(SAW, d2) + 0.3f * sq.next(SQUARE, f / 2);
    return lp.run(x) * env(t, 1, 0.005f, 0.45f);
  });
}
static Sample robotBass(float f) {
  Osc s, sub; Biquad lp;
  return render(0.4f, [&](float t) {
    lp.sweep(LP, expRamp(1400, 220, t, 0.3f), 5);
    float x = s.next(SAW, f) + 0.8f * sub.next(SINE, f / 2);
    return lp.run(x) * env(t, 1, 0.004f, 0.36f);
  });
}
static Sample discoNote(float f) {
  Osc s, s2; Biquad lp;
  return render(0.35f, [&](float t) {
    lp.sweep(LP, expRamp(7000, 400, t, 0.18f), 12);
    float x = s.next(SAW, f) + 0.2f * s2.next(SQUARE, f * 2);
    return lp.run(x) * env(t, 1, 0.003f, 0.3f);
  });
}
static Sample discoBass(float f) {
  Osc s; Biquad lp;
  return render(0.3f, [&](float t) {
    lp.sweep(LP, expRamp(1600, 200, t, 0.15f), 8);
    return lp.run(s.next(SQUARE, f)) * env(t, 1, 0.003f, 0.26f);
  });
}
// Cloche FM : la profondeur de modulation retombe de 4f à 0,1f en 1 s.
static Sample espaceNote(float f) {
  Osc car, mod, shim;
  return render(1.4f, [&](float t) {
    float m = mod.next(SINE, f * 2) * expRamp(f * 4, f * 0.1f, t, 1.0f);
    float x = car.next(SINE, f + m) + 0.15f * shim.next(SINE, f * 2);
    return x * env(t, 1, 0.005f, 1.35f);
  });
}
static Sample espaceBass(float f) {
  Osc s, tr;
  return render(0.7f, [&](float t) {
    return (s.next(SINE, f) + 0.5f * tr.next(TRI, f)) * env(t, 1, 0.01f, 0.65f);
  });
}

static Sample makeKick() {
  Osc o;
  return render(0.5f, [&](float t) {
    float x = o.next(SINE, expRamp(170, 45, t, 0.12f)) * env(t, 1, 0.002f, 0.45f);
    if (t < 0.008f) x += 0.25f * noise();
    return x;
  });
}
// Trois claquements rapprochés puis une queue, comme les automations de sounds.js.
static float clapGain(float t) {
  if (t < 0.033f) {
    float u = fmodf(t, 0.011f);
    return u < 0.009f ? expRamp(1, 0.1f, u, 0.009f) : 0.1f;
  }
  return expRamp(0.9f, 0.0001f, t - 0.033f, 0.267f);
}
static Sample makeClap() {
  Biquad bp; bp.set(BP, 1400, 0.9f);
  return render(0.35f, [&](float t) { return bp.run(noise()) * clapGain(t); });
}
static Sample makeHat() {
  Biquad hp; hp.set(HP, 7000, 1);
  return render(0.1f, [&](float t) { return hp.run(noise()) * env(t, 1, 0.002f, 0.06f); });
}


// ---------- les 8 effets (pads du bas), comme EFFECTS dans sounds.js ----------

static float lin(float v0, float v1, float t, float T) {   // linearRampToValueAtTime
  if (t <= 0) return v0;
  if (t >= T) return v1;
  return v0 + (v1 - v0) * t / T;
}
// setValueCurveAtTime : interpolation linéaire entre points régulièrement espacés.
static float curve(const float *v, int n, float t, float T) {
  if (t >= T) return v[n - 1];
  float x = t / T * (n - 1);
  int i = (int)x;
  return v[i] + (v[i + 1] - v[i]) * (x - i);
}

static Sample fxLaser() {
  Osc o; Biquad lp; lp.set(LP, 5000, 1);
  return render(0.45f, [&](float t) {
    return lp.run(o.next(SQUARE, expRamp(2000, 100, t, 0.4f))) * env(t, 1, 0.003f, 0.4f);
  });
}
static Sample fxRobot() {
  Osc src; Biquad f[3];
  static const float F[3][4] = {{400, 750, 8, 1}, {800, 1150, 8, 0.7f}, {2500, 2600, 10, 0.3f}};
  return render(0.9f, [&](float t) {
    float fr = t < 0.4f ? lin(110, 131, t, 0.4f) : lin(131, 110, t - 0.4f, 0.4f);
    float x = src.next(SAW, fr), y = 0;
    for (int i = 0; i < 3; i++) { f[i].sweep(BP, lin(F[i][0], F[i][1], t, 0.5f), F[i][2]); y += f[i].run(x) * F[i][3]; }
    float g = t < 0.03f ? expRamp(0.0001f, 1, t, 0.03f) : (t < 0.65f ? 1 : expRamp(1, 0.0001f, t - 0.65f, 0.23f));
    return y * g;
  });
}
static Sample fxRocket() {
  Osc s; Biquad bp;
  return render(2.0f, [&](float t) {
    bp.sweep(BP, expRamp(200, 8000, t, 1.8f), 3);
    float x = bp.run(noise()) + 0.12f * s.next(SAW, expRamp(110, 880, t, 1.8f));
    float g = t < 1.8f ? expRamp(0.05f, 1, t, 1.8f) : expRamp(1, 0.0001f, t - 1.8f, 0.18f);
    return x * g;
  });
}
static Sample fxBoom() {
  Osc o; Biquad hp; hp.set(HP, 3000, 1);
  return render(1.8f, [&](float t) {
    return hp.run(noise()) * env(t, 0.6f, 0.002f, 1.7f)
         + o.next(SINE, expRamp(90, 38, t, 0.6f)) * env(t, 1, 0.003f, 0.9f);
  });
}
static Sample fxBoing() {
  Osc o;
  return render(0.6f, [&](float t) {
    float f = t < 0.15f ? expRamp(150, 600, t, 0.15f)
            : t < 0.3f ? expRamp(600, 300, t - 0.15f, 0.15f)
            : expRamp(300, 500, t - 0.3f, 0.15f);
    return o.next(TRI, f) * env(t, 1, 0.005f, 0.55f);
  });
}
static Sample fxChord() {
  Osc o[4]; Biquad lp;
  static const float F[4] = {220.0f, 261.63f, 329.63f, 440.0f};   // La3 Do4 Mi4 La4
  return render(1.0f, [&](float t) {
    lp.sweep(LP, expRamp(3000, 800, t, 0.6f), 4);
    float x = 0;
    for (int i = 0; i < 4; i++) x += o[i].next(SAW, F[i] * cents(i % 2 ? 6 : -6));
    return lp.run(x) * env(t, 1, 0.005f, 0.9f);
  });
}
static Sample fxScratch() {
  Osc s; Biquad bp; bp.set(BP, 1200, 1);
  static const float FR[7] = {150, 700, 200, 900, 120, 600, 150};
  static const float GN[7] = {0, 1, 0.2f, 1, 0.1f, 1, 0};
  return render(0.55f, [&](float t) {
    return bp.run(s.next(SAW, curve(FR, 7, t, 0.5f))) * curve(GN, 7, t, 0.5f);
  });
}
static Sample fxSiren() {
  Osc o, lfo;
  return render(1.5f, [&](float t) {
    float f = 700 + 250 * lfo.next(SINE, 3);
    float g = t < 0.05f ? expRamp(0.0001f, 1, t, 0.05f) : (t < 1.2f ? 1 : expRamp(1, 0.0001f, t - 1.2f, 0.25f));
    return o.next(TRI, f) * g;
  });
}

// Corne de DJ : trois coups, cuivre désaccordé et saturé.
static Sample fxHorn() {
  Osc o[3]; Biquad lp; lp.set(LP, 2600, 2);
  static const float T0[3] = {0, 0.16f, 0.32f}, D[3] = {0.12f, 0.12f, 0.6f};
  return render(1.0f, [&](float t) {
    float g = 0;
    for (int k = 0; k < 3; k++) {
      float u = t - T0[k];
      if (u >= 0 && u < D[k]) g = fminf(1, u / 0.01f) * (u > D[k] - 0.04f ? (D[k] - u) / 0.04f : 1);
    }
    float bend = t < 0.02f ? 0.94f : 1;   // l'attaque monte un peu, comme une vraie corne
    float x = o[0].next(SAW, 466 * bend) + o[1].next(SAW, 470 * bend) + 0.7f * o[2].next(SAW, 233 * bend);
    return tanhf(lp.run(x) * 1.5f) * g;
  });
}
// Pièce de jeu vidéo : deux notes carrées, la seconde qui s'éteint.
static Sample fxCoin() {
  Osc o;
  return render(0.6f, [&](float t) {
    if (t < 0.08f) return o.next(SQUARE, 988) * 0.8f;
    return o.next(SQUARE, 1319) * 0.8f * expRamp(1, 0.001f, t - 0.08f, 0.5f);
  });
}
// Foule qui applaudit et crie : souffle filtré qui gonfle, avec des vagues au hasard.
static Sample fxCrowd() {
  Biquad b1, b2, lp; b1.set(BP, 900, 0.8f); b2.set(BP, 2200, 1.2f); lp.set(LP, 6000, 0);
  Osc l1, l2;
  return render(2.4f, [&](float t) {
    float n = noise();
    float x = b1.run(n) + 0.6f * b2.run(n) + 0.3f * lp.run(noise() * (noise() > 0.93f ? 3.0f : 0.3f));   // claquements
    float wob = 0.75f + 0.15f * l1.next(SINE, 3.1f) + 0.1f * l2.next(SINE, 7.3f);
    float g = t < 0.35f ? t / 0.35f : (t < 1.6f ? 1 : expRamp(1, 0.001f, t - 1.6f, 0.8f));
    return x * wob * g;
  });
}

static Sample fx[FX_COUNT];

void synthBuild() {
  scratch = (float *)ps_malloc(SR * 3 * sizeof(float));   // le plus long son fait 2,4 s
  for (int i = 0; i < 5; i++) {
    notes[KIT_ROBOT][i] = robotNote(NOTE_HZ[i]);
    notes[KIT_DISCO][i] = discoNote(NOTE_HZ[i]);
    notes[KIT_ESPACE][i] = espaceNote(NOTE_HZ[i]);
  }
  bass[KIT_ROBOT] = robotBass(BASS_HZ);
  bass[KIT_DISCO] = discoBass(BASS_HZ);
  bass[KIT_ESPACE] = espaceBass(BASS_HZ);
  kick = makeKick();
  clap = makeClap();
  hat = makeHat();
  fx[0] = fxLaser(); fx[1] = fxRobot(); fx[2] = fxRocket(); fx[3] = fxBoom();
  fx[4] = fxBoing(); fx[5] = fxChord(); fx[6] = fxScratch(); fx[7] = fxSiren();
  fx[8] = fxHorn(); fx[9] = fxCoin(); fx[10] = fxCrowd();
  free(scratch);
}

const Sample &rowSample(int row, int kit) {
  if (row < 5) return notes[kit][row];
  if (row == R_BASS) return bass[kit];
  if (row == R_CLAP) return clap;
  if (row == R_HAT) return hat;
  return kick;
}

float rowGain(int row) { return GAIN[row]; }
const Sample &fxSample(int i) { return fx[i]; }

// ---------- mélangeur ----------

#define VOICES 24
struct Voice { const int16_t *d; uint32_t n, pos; float g; };
static Voice voices[VOICES];

void mixPlay(const Sample &s, float gain) {
  int pick = 0;
  uint32_t best = 0;
  for (int i = 0; i < VOICES; i++) {
    if (!voices[i].d) { pick = i; break; }
    if (voices[i].pos >= best) { best = voices[i].pos; pick = i; }   // la plus avancée cède sa place
  }
  voices[pick] = {s.d, s.n, 0, gain};
}

float mixNext() {
  float out = 0;
  for (int i = 0; i < VOICES; i++) {
    Voice &v = voices[i];
    if (!v.d) continue;
    out += v.d[v.pos] * v.g;
    if (++v.pos >= v.n) v.d = nullptr;
  }
  return out / 32768.0f;
}
