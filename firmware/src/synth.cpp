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

void synthBuild() {
  scratch = (float *)ps_malloc(SR * 2 * sizeof(float));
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
