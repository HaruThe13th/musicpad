// MusicPad matériel sur Freenove FNK0115Q (ESP32-S3, écran 5" tactile).
// Même interface que la version web, sans le mode expert ni le plein écran :
// lecture/arrêt, 3 ambiances, tempo 🐢/🐇, enregistrer 💾 et charger 📂 (32 cases à
// animaux sur 4 pages), surprise 🎲, effacer 🗑️, paramètres ⚙️ (pads d'effets, volume),
// grille 16 pas x 9 lignes, 8 pads d'effets et filtre magique 🌊.
// Les morceaux, la boucle en cours et les paramètres sont gardés en flash (NVS).

#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <TAMC_GT911.h>
#include <ESP_I2S.h>
#include <Wire.h>
#include <Preferences.h>
#include "synth.h"
#include "assets.h"
#include <esp_lcd_panel_rgb.h>

// ---------- Broches (dépôt Freenove, Sketch_10.1 / 09.1 / 16.1) ----------
#define TFT_BL 2
#define TOUCH_SDA 19
#define TOUCH_SCL 20
#define TOUCH_INT 18   // partagée avec I2S_LRCLK (via R15) : servie seulement pendant le reset du GT911
#define TOUCH_RST 38
#define I2S_BCLK 0
#define I2S_LRCLK 18
#define I2S_DOUT 17

#define W 800
#define H 480

Arduino_ESP32RGBPanel *panel = new Arduino_ESP32RGBPanel(
    40 /*DE*/, 41 /*VSYNC*/, 39 /*HSYNC*/, 42 /*PCLK*/,
    45, 48, 47, 21, 14,          // R0..R4
    5, 6, 7, 15, 16, 4,          // G0..G5
    8, 3, 46, 9, 1,              // B0..B4
    0, 4, 4, 8,                  // HSYNC pol, front, pulse, back (IPS)
    0, 4, 4, 8,                  // VSYNC pol, front, pulse, back
    1, 13000000,                 // PCLK actif sur front descendant, 13 MHz
    false, 0, 0,
    W * 10);                     // tampon intermédiaire en RAM interne : évite que l'image saute
                                 // quand le CPU écrit dans la PSRAM en même temps que l'écran la lit
Arduino_RGB_Display *gfx = new Arduino_RGB_Display(W, H, panel, 0, true);

TAMC_GT911 tp(TOUCH_SDA, TOUCH_SCL, TOUCH_INT, TOUCH_RST, W, H);
I2SClass i2s;
Preferences prefs;

// ============================================================================
// État (comme `state`, `songs` et `settings` dans app.js)
// ============================================================================
#define COLS 16
#define BPM_MIN 80
#define BPM_MAX 140
#define BPM_STEP 5
#define SLOTS 32
#define PER_PAGE 8
#define PAGES (SLOTS / PER_PAGE)

volatile uint8_t grid[ROWS][COLS];
volatile int playStep = -1;          // pas en cours, écrit par la tâche audio
volatile bool playing = false;
volatile int kit = KIT_ROBOT;
volatile int bpm = 120;
volatile float volume = 80;          // 0 à 100
volatile float filterV = 1;          // 0 = étouffé, 1 = son normal
bool fxShown = true;
bool expert = false;

// Mode expert : table de mixage. Chaque morceau enregistré devient une boucle qu'on lance
// ou qu'on arrête ; comme sur un Launchpad, le changement se fait au début du tour suivant.
volatile uint32_t mixOn = 0, mixWant = 0;   // un bit par case de morceau
volatile bool mixChanged = false;           // la tâche audio a appliqué un changement
volatile bool mixerOpen = false;            // écran de mixage affiché : la grille se tait
volatile bool chain = false;
volatile bool fadeMode = false;                      // « Fondu » : les boucles montent et descendent sur un tour                         // « Enchaîner » : lancer une boucle arrête les autres
int mixPage = 0;
// Disque de scratch : tant que le doigt est dessus, on rejoue les dernières secondes de son
// à la vitesse du doigt (en avant, en arrière, arrêté). Le tempo continue en dessous.
volatile bool scratchOn = false;
volatile float scratchRate = 0;   // 1 = vitesse normale du disque
volatile bool repeatOn = false;   // bouton Répéter tenu
volatile float mixFilt = 0;       // filtre DJ du mixage : -1 passe-bas, 0 neutre, +1 passe-haut
volatile float xfade = 0.5f;      // crossfader : 0 = côté A seul, 1 = côté B seul
volatile float echoV = 0;         // fader d'écho de la table de mixage, 0 = sec
volatile float discPos = 0;       // où en est le morceau dans la mesure, 0 à 1 (cadran du disque)
volatile uint32_t fadeOut = 0, fadeIn = 0;   // boucles en train de descendre / monter (Fondu)
#define HIST_N 65536              // ≈ 3 s de son gardé en mémoire
float *hist;
#define ECHO_N 16384              // ≈ 0,74 s : 3 doubles croches à 80 BPM et plus
float *echoBuf;

struct Song { uint8_t used, kit, bpm, pad; uint16_t rows[ROWS]; };
Song songs[SLOTS];
int currentSlot = -1;

static Song packState() {
  Song s{1, (uint8_t)kit, (uint8_t)bpm, 0, {}};
  for (int r = 0; r < ROWS; r++)
    for (int c = 0; c < COLS; c++) if (grid[r][c]) s.rows[r] |= 1 << c;
  return s;
}
static void unpack(const Song &s) {
  for (int r = 0; r < ROWS; r++)
    for (int c = 0; c < COLS; c++) grid[r][c] = (s.rows[r] >> c) & 1;
}
static bool sameGrid(const Song &a, const Song &b) {
  for (int r = 0; r < ROWS; r++) if (a.rows[r] != b.rows[r]) return false;
  return true;
}
static bool gridEmpty() {
  for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) if (grid[r][c]) return false;
  return true;
}
// La boucle en cours n'est rangée nulle part (et n'est pas vide) : la charger la ferait perdre.
static bool unsaved() {
  if (gridEmpty()) return false;
  Song cur = packState();
  for (auto &s : songs) if (s.used && sameGrid(s, cur)) return false;
  return true;
}

// ---------- Sauvegarde en flash ----------
static uint32_t dirtyAt = 0;          // 0 = rien à écrire
static void markDirty() { dirtyAt = millis() | 1; }
static void saveState() { Song s = packState(); prefs.putBytes("state", &s, sizeof s); }
static void saveSongs() { prefs.putBytes("songs", songs, sizeof songs); }
static void saveSettings() {
  uint8_t s[3] = {(uint8_t)volume, (uint8_t)fxShown, (uint8_t)expert};
  prefs.putBytes("set", s, 3);
}
static void loadAll() {
  Song s;
  if (prefs.isKey("state") && prefs.getBytes("state", &s, sizeof s) == sizeof s && s.kit < KIT_COUNT &&
      s.bpm >= BPM_MIN && s.bpm <= BPM_MAX) {
    kit = s.kit; bpm = s.bpm; unpack(s);
  } else {
    // boucle de départ de la version web : grosse caisse et charleston
    for (int c = 0; c < COLS; c += 4) grid[R_KICK][c] = 1;
    for (int c = 2; c < COLS; c += 4) grid[R_HAT][c] = 1;
  }
  if (!prefs.isKey("songs") || prefs.getBytes("songs", songs, sizeof songs) != sizeof songs) memset(songs, 0, sizeof songs);
  for (auto &x : songs)
    if (x.used && (x.kit >= KIT_COUNT || x.bpm < BPM_MIN || x.bpm > BPM_MAX)) x.used = 0;
  uint8_t st[3] = {80, 1, 0};
  if (prefs.isKey("set") && prefs.getBytes("set", st, 3) >= 2) { volume = min<int>(st[0], 100); fxShown = st[1]; expert = st[2]; }
}

// ============================================================================
// Audio
// ============================================================================
// File de sons demandés par l'interface (aperçu d'une ligne, effet), jouée par la tâche
// audio. Un seul écrivain et un seul lecteur : pas besoin de verrou.
#define QLEN 16
#define Q_FX 16
volatile uint8_t qItems[QLEN];
volatile uint8_t qHead = 0, qTail = 0;
static void queueSound(int item) {
  uint8_t h = qHead, n = (h + 1) % QLEN;
  if (n == qTail) return;
  qItems[h] = item;
  qHead = n;
}

static void audioTask(void *) {
  static int16_t buf[256 * 2];
  uint32_t counter = 0;
  int step = -1;
  // Filtre magique : passe-bas après le mélange, réglages lissés comme setTargetAtTime.
  float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, x1 = 0, x2 = 0, y1 = 0, y2 = 0;
  float vCur = 0, qCur = 0.7f, qhCur = 0.7f;
  float h0 = 1, h1 = 0, h2 = 0, ha1 = 0, ha2 = 0, hx1 = 0, hx2 = 0, hy1 = 0, hy2 = 0;   // passe-haut
  uint32_t hw = 0;              // où l'on écrit dans l'historique
  float back = 1, rate = 0, g = 0;  // tête du disque (échantillons derrière le présent), vitesse, part du disque
  bool wasOn = false, wasRep = false;
  float eW = 0;
  uint32_t ew = 0;
  uint32_t repStart = 0, repLen = 1, repPos = 0;
  float gr = 0;
  for (;;) {
    while (qTail != qHead) {
      int it = qItems[qTail];
      if (it >= Q_FX) mixPlay(fxSample(it - Q_FX), 0.6f);
      else mixPlay(rowSample(it, kit), rowGain(it));
      qTail = (qTail + 1) % QLEN;
    }
    // Filtre : position de -1 (passe-bas fermé) à +1 (passe-haut fermé), 0 = neutre.
    // La grille n'a que la moitié passe-bas (fader web) ; la table de mixage a les deux.
    float vT = mixerOpen ? mixFilt : filterV - 1;
    vCur += (vT - vCur) * 0.32f;       // constante de temps 30 ms pour des blocs de 11,6 ms
    // Deux filtres en série, chacun toujours actif : le passe-bas s'ouvre en grand au milieu,
    // le passe-haut descend à 20 Hz. Aucune bascule d'un type à l'autre, donc aucun clic.
    float qT = vT < -0.03f ? 7 : 0.7f, qhT = vT > 0.03f ? 7 : 0.7f;
    qCur += (qT - qCur) * 0.2f;        // 50 ms
    qhCur += (qhT - qhCur) * 0.2f;
    {
      float f = fminf(150 * powf(20000.0f / 150, 1 + fminf(vCur, 0)), SR * 0.45f);
      float w = 2 * PI * f / SR, c = cosf(w);
      float al = sinf(w) / (2 * powf(10, qCur / 20)), a0 = 1 + al;
      b0 = (1 - c) / 2 / a0; b1 = (1 - c) / a0; b2 = b0; a1 = -2 * c / a0; a2 = (1 - al) / a0;
    }
    {
      float f = 20 * powf(6000.0f / 20, fmaxf(vCur, 0));
      float w = 2 * PI * f / SR, c = cosf(w);
      float al = sinf(w) / (2 * powf(10, qhCur / 20)), a0 = 1 + al;
      h0 = (1 + c) / 2 / a0; h1 = -(1 + c) / a0; h2 = h0; ha1 = -2 * c / a0; ha2 = (1 - al) / a0;
    }
    float master = volume / 100.0f * 0.9f;
    eW += ((mixerOpen ? echoV : 0.0f) * 0.8f - eW) * 0.3f;   // lissé par bloc
    uint32_t perStep = (uint32_t)(SR * 60.0f / bpm / 4);   // doubles croches
    for (int i = 0; i < 256; i++) {
      bool on = scratchOn;
      if (on && !wasOn) { back = 1; rate = 0; }
      if (!on && wasOn && playing && step >= 0) {
        // doigt levé : le morceau repart là où le disque l'a laissé, comme sur une platine
        uint32_t B = (uint32_t)back, loop = perStep * COLS;
        uint32_t P = ((uint32_t)step * perStep + counter + loop - B % loop) % loop;
        step = P / perStep; counter = P % perStep;
        if (counter == 0) step = (step + COLS - 1) % COLS;   // au prochain échantillon on joue ce pas
        hw = (hw + HIST_N - B % HIST_N) & (HIST_N - 1);       // la bande est rembobinée aussi
        back = 1;
      }
      wasOn = on;
      if (!playing) { step = -1; counter = 0; playStep = -1; }
      else if (!on && counter == 0) {
        step = (step + 1) % COLS;
        if (step == 0) {
          if (fadeOut) { mixOn &= ~fadeOut; fadeOut = 0; fadeIn = 0; mixChanged = true; }
          if (mixOn != mixWant) {
            if (fadeMode) {   // fondu : ce qui s'arrête baisse sur un tour pendant que ce qui démarre monte
              fadeOut = mixOn & ~mixWant; fadeIn = mixWant & ~mixOn;
              mixOn = mixWant | fadeOut;
            } else mixOn = mixWant;
            mixChanged = true;
          }
        }
        playStep = step;
        if (!mixerOpen) {
          for (int r = 0; r < ROWS; r++)
            if (grid[r][step]) mixPlay(rowSample(r, kit), rowGain(r));
        } else {
          // table de mixage : les boucles lancées jouent ensemble dans l'ambiance choisie, au même tempo
          uint32_t onB = mixOn, fo = fadeOut & ~mixWant, fi = fadeIn;
          for (int sl = 0; sl < SLOTS; sl++) {
            if (!((onB >> sl) & 1) || !songs[sl].used) continue;
            float lg = 0.7f;
            // crossfader : colonnes 1-2 = côté A, 3-4 = côté B ; au milieu les deux à fond
            float xf = xfade;
            lg *= ((sl % PER_PAGE) % 4 < 2) ? fminf(1, 2 * (1 - xf)) : fminf(1, 2 * xf);
            if (lg < 0.005f) continue;
            if ((fo >> sl) & 1) lg *= (COLS - step) / (float)COLS;
            else if ((fi >> sl) & 1) lg *= (step + 1) / (float)COLS;
            const Song &so = songs[sl];
            for (int r = 0; r < ROWS; r++)
              if ((so.rows[r] >> step) & 1) mixPlay(rowSample(r, kit), rowGain(r) * lg);   // l'ambiance choisie, pour toutes
          }
        }
      }
      if (playing && !on && ++counter >= perStep) counter = 0;
      float x = on ? 0.0f : mixNext() * master;   // doigt sur le disque : le morceau est tenu
      float live = x;
      // Répéter : la dernière croche tourne en boucle, le tempo continue dessous
      bool rp = repeatOn && playing;
      if (rp && !wasRep) { repLen = perStep * 2; repStart = (hw + HIST_N - repLen) & (HIST_N - 1); repPos = 0; }
      wasRep = rp;
      if (rp || gr > 0.001f) {
        float e = 1;
        if (repPos < 64) e = repPos / 64.0f;                       // pas de clic aux raccords
        else if (repPos > repLen - 64) e = (repLen - repPos) / 64.0f;
        float rs = hist[(repStart + repPos) & (HIST_N - 1)] * e;
        if (++repPos >= repLen) repPos = 0;
        gr += ((rp ? 1.0f : 0.0f) - gr) * 0.004f;
        x = x * (1 - gr) + rs * gr;
      } else gr = 0;
      // disque de scratch
      if (on || g > 0.001f) {
        rate += (scratchRate * on - rate) * 0.003f;   // doigt lissé sur ≈ 15 ms
        back += (on || !playing ? 0.0f : 1.0f) - rate;   // distance derrière le présent
        if (back < 1) { back = 1; rate = 0; }         // pas plus loin que le présent
        if (back > HIST_N - 4) { back = HIST_N - 4; rate = 0; }
        float pos = (float)hw - back + HIST_N;
        int i0 = (int)pos;
        float fr = pos - i0;
        float a = hist[i0 & (HIST_N - 1)], b = hist[(i0 + 1) & (HIST_N - 1)];
        float sc = a + (b - a) * fr;
        g += ((on ? 1.0f : 0.0f) - g) * 0.004f;       // fondu ≈ 10 ms, sans clic
        x = x * (1 - g) + sc * g;
      } else g = 0;
      // la bande garde le morceau tel qu'il joue (ni répété ni scratché), à l'arrêt elle ne bouge pas
      if (!on && playing) { hist[hw] = live; hw = (hw + 1) & (HIST_N - 1); }
      // écho calé sur le tempo (3 doubles croches), dosé par le fader
      if (eW > 0.0005f || echoV > 0) {
        uint32_t dl = perStep * 3;
        if (dl >= ECHO_N) dl = ECHO_N - 1;
        float d = echoBuf[(ew + ECHO_N - dl) & (ECHO_N - 1)];
        echoBuf[ew] = x + d * (0.3f + 0.4f * eW);
        ew = (ew + 1) & (ECHO_N - 1);
        x += d * eW;
      }
      float y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
      x2 = x1; x1 = x; y2 = y1; y1 = y;
      float z = h0 * y + h1 * hx1 + h2 * hx2 - ha1 * hy1 - ha2 * hy2;
      hx2 = hx1; hx1 = y; hy2 = hy1; hy1 = z;
      y = z;
      int16_t o = (int16_t)(tanhf(y) * 26000);   // limiteur doux, à la place du compresseur web
      buf[2 * i] = o; buf[2 * i + 1] = o;
    }
    if (playing && step >= 0) {   // position sous le repère du disque, rembobinage compris
      float loop = (float)perStep * COLS;
      float P = step * (float)perStep + counter - (scratchOn ? back : 0);
      P = fmodf(P, loop); if (P < 0) P += loop;
      discPos = P / loop;
    }
    i2s.write((uint8_t *)buf, sizeof(buf));   // bloque au rythme du DMA
  }
}

// ============================================================================
// Dessin
// ============================================================================
static uint16_t hex(uint32_t c) { return RGB565((c >> 16) & 255, (c >> 8) & 255, c & 255); }
static uint32_t mix32(uint32_t c, uint32_t bg, float a) {   // c posé sur bg avec l'opacité a
  int r = ((c >> 16) & 255) * a + ((bg >> 16) & 255) * (1 - a);
  int g = ((c >> 8) & 255) * a + ((bg >> 8) & 255) * (1 - a);
  int b = (c & 255) * a + (bg & 255) * (1 - a);
  return (r << 16) | (g << 8) | b;
}
static uint16_t mixc(uint32_t c, uint32_t bg, float a) { return hex(mix32(c, bg, a)); }

// Couleurs de style.css
static const uint32_t BG = 0x0b0b12, PANEL = 0x151522, LINE = 0x262638, BTN = 0x1e1e2e,
                      TEXT = 0xf1f1f7, MUTED = 0x8b8ba3, PURPLE = 0xa855f7, PURPLE_L = 0xc084fc;
static const uint32_t ROW_HEX[ROWS] = {0xff3b6b, 0xff8a2b, 0xffd23f, 0x4ade80, 0x38bdf8,
                                       0xa78bfa, 0xf472b6, 0x67e8f9, 0xfb923c};
static const Img *const ROW_EMOJI[ROWS] = {&E_PIANO, &E_PIANO, &E_PIANO, &E_PIANO, &E_PIANO,
                                           &E_GUITAR, &E_CLAP, &E_SPARKLE, &E_DRUM};
static const Img *const KIT_EMOJI[KIT_COUNT] = {&E_KIT_ROBOT, &E_KIT_DISCO, &E_KIT_ESPACE};
static const Img *const KIT_TEXT[KIT_COUNT] = {&T_ROBOT, &T_DISCO, &T_ESPACE};
static const uint32_t FX_HEX[FX_COUNT] = {0xfacc15, 0x94a3b8, 0x38bdf8, 0xfb923c,
                                          0x4ade80, 0xf472b6, 0xa78bfa, 0xef4444,
                                          0xf59e0b, 0xfde047, 0xfb7185};
static const Img *const FX_EMOJI[FX_COUNT] = {&E_FX_LASER, &E_FX_ROBOT, &E_FX_ROCKET, &E_FX_BOOM,
                                              &E_FX_BOING, &E_FX_CHORD, &E_FX_SCRATCH, &E_FX_SIREN,
                                              &E_FX_HORN, &E_FX_COIN, &E_FX_CROWD};
static const Img *const FX_TEXT[FX_COUNT] = {&T_FX_LASER, &T_FX_ROBOT, &T_FX_ROCKET, &T_FX_BOOM,
                                             &T_FX_BOING, &T_FX_CHORD, &T_FX_SCRATCH, &T_FX_SIREN,
                                             &T_FX_HORN, &T_FX_COIN, &T_FX_CROWD};
static const uint32_t PAGE_HEX[PAGES] = {0xff3b6b, 0xffd23f, 0x4ade80, 0x38bdf8};

// Dessine une image en la mélangeant à un fond uni connu (on dessine toujours sur un
// rectangle qu'on vient de remplir). tint : couleur d'un texte ; dim : 0..1 (émoji grisé).
static uint16_t *blitBuf;
static void blit(const Img &im, int x, int y, uint32_t bg, uint32_t tint = TEXT, float alpha = 1,
                 bool gray = false) {
  int br = (bg >> 16) & 255, bgg = (bg >> 8) & 255, bb = bg & 255;
  int tr = (tint >> 16) & 255, tg = (tint >> 8) & 255, tb = tint & 255;
  for (int i = 0; i < im.w * im.h; i++) {
    int a = im.a[i] * alpha;
    int r, g, b;
    if (im.c) {
      uint16_t c = im.c[i];
      r = (c >> 11) << 3; g = ((c >> 5) & 63) << 2; b = (c & 31) << 3;
      if (gray) r = g = b = (r * 3 + g * 6 + b) / 10;
    } else { r = tr; g = tg; b = tb; }
    blitBuf[i] = RGB565((r * a + br * (255 - a)) / 255, (g * a + bgg * (255 - a)) / 255,
                        (b * a + bb * (255 - a)) / 255);
  }
  gfx->draw16bitRGBBitmap(x, y, blitBuf, im.w, im.h);
}
static void blitC(const Img &im, int cx, int cy, uint32_t bg, uint32_t tint = TEXT, float alpha = 1,
                  bool gray = false) {
  blit(im, cx - im.w / 2, cy - im.h / 2, bg, tint, alpha, gray);
}
// Nombre ou « n/8 » avec les chiffres pré-dessinés ; renvoie la largeur.
static int numWidth(const Img *const *font, const char *s) {
  int w = 0;
  for (; *s; s++) w += font[*s == '/' ? 10 : *s - '0']->w;
  return w;
}
static void drawNum(const Img *const *font, const char *s, int cx, int cy, uint32_t bg, uint32_t tint) {
  int x = cx - numWidth(font, s) / 2;
  for (; *s; s++) {
    const Img &g = *font[*s == '/' ? 10 : *s - '0'];
    blit(g, x, cy - g.h / 2, bg, tint);
    x += g.w;
  }
}
// Bouton arrondi avec bordure, comme .btn
static void button(int x, int y, int w, int h, int rad, uint32_t fill, uint32_t border, int bw = 2) {
  gfx->fillRoundRect(x, y, w, h, rad, hex(border));
  gfx->fillRoundRect(x + bw, y + bw, w - 2 * bw, h - 2 * bw, max(rad - bw, 1), hex(fill));
}

static void drawThumb(int x, int y, int w, int h, const Song *s, float fade);
// ============================================================================
// Écran principal : géométrie
// ============================================================================
#define BAR_H 56
#define BY 6
#define BH 44
#define LBL_W 48
#define CW 47                         // 48 + 16 x 47 = 800
#define FOOT_H 72
static int gridY() { return BAR_H; }
static int gridH() { return H - gridY() - (fxShown ? FOOT_H : 0); }
static int CH() { return gridH() / ROWS; }
#define FOOT_Y (H - FOOT_H)

// Barre du haut : position x et largeur de chaque bouton
enum { B_PLAY, B_KIT0, B_KIT1, B_KIT2, B_SLOWER, B_BPM, B_FASTER, B_SAVE, B_LOAD, B_SURPRISE,
       B_CLEAR, B_SETTINGS, B_MIX, B_COUNT };
static int BX[B_COUNT] = {6, 82, 182, 282, 386, 432, 484, 540, 590, 640, 690, 740, -200};
static int BW[B_COUNT] = {70, 96, 96, 96, 44, 50, 44, 46, 46, 46, 46, 46, 0};
// En mode expert, les ambiances n'affichent que leur émoji pour laisser la place au bouton Mixage.
static void barLayout() {
  for (int k = 0; k < 3; k++) {
    BX[B_KIT0 + k] = expert ? 140 + k * 80 : 82 + k * 100;
    BW[B_KIT0 + k] = expert ? 74 : 96;
  }
  BX[B_MIX] = expert ? 82 : -200;   // à la place du bouton 🎹 de la table de mixage, à droite de ▶
  BW[B_MIX] = expert ? 52 : 0;
}

// Pads d'effets et filtre
#define PAD_X 6
#define PAD_W 62
#define PAD_GAP 6
#define FIL_ICON_X 572
#define FIL_X0 612
#define FIL_X1 780

bool clearArmed = false;
uint32_t clearArmedAt = 0;
uint32_t padHitUntil[FX_COUNT];
int labelFlash = -1; uint32_t labelFlashUntil = 0;

static void drawPlay() {
  bool on = playing;
  button(BX[B_PLAY], BY, BW[B_PLAY], BH, 16, on ? 0xdc2626 : 0x16a34a, on ? 0xef4444 : 0x22c55e);
  int cx = BX[B_PLAY] + BW[B_PLAY] / 2, cy = BY + BH / 2;
  if (on) gfx->fillRect(cx - 10, cy - 10, 20, 20, hex(TEXT));                          // ■
  else gfx->fillTriangle(cx - 9, cy - 13, cx - 9, cy + 13, cx + 13, cy, hex(TEXT));   // ▶
}
static void drawKits() {
  for (int k = 0; k < KIT_COUNT; k++) {
    int x = BX[B_KIT0 + k], w = BW[B_KIT0 + k];
    bool on = k == kit;
    uint32_t fill = on ? PURPLE : BTN;
    button(x, BY, w, BH, 16, fill, on ? PURPLE_L : LINE);
    const Img &e = *KIT_EMOJI[k], &t = *KIT_TEXT[k];
    if (w < 80) { blitC(e, x + w / 2, BY + BH / 2, fill); continue; }
    int tw = e.w + 4 + t.w, x0 = x + (w - tw) / 2;
    blit(e, x0, BY + (BH - e.h) / 2, fill);
    blit(t, x0 + e.w + 4, BY + (BH - t.h) / 2, fill, TEXT);
  }
}
static void drawIconButton(int b, const Img &e, uint32_t fill = BTN, uint32_t border = LINE) {
  button(BX[b], BY, BW[b], BH, 16, fill, border);
  blitC(e, BX[b] + BW[b] / 2, BY + BH / 2, fill);
}
static void drawTempo() {
  drawIconButton(B_SLOWER, E_TURTLE);
  drawIconButton(B_FASTER, E_RABBIT);
  gfx->fillRect(BX[B_BPM], BY, BW[B_BPM], BH, hex(PANEL));
  char t[8]; snprintf(t, sizeof t, "%d", bpm);
  drawNum(D24, t, BX[B_BPM] + BW[B_BPM] / 2, BY + BH / 2, PANEL, TEXT);
}
static void drawClear() {
  if (clearArmed) drawIconButton(B_CLEAR, E_QUESTION, 0xdc2626, 0xef4444);
  else drawIconButton(B_CLEAR, E_TRASH);
}
// Bouton avec émoji et texte
static void labelButton(int x, int w, const Img &e, const Img &t, uint32_t fill, uint32_t border) {
  button(x, BY, w, BH, 16, fill, border);
  int tw = e.w + 6 + t.w, x0 = x + (w - tw) / 2;
  blit(e, x0, BY + (BH - e.h) / 2, fill);
  blit(t, x0 + e.w + 6, BY + (BH - t.h) / 2, fill, TEXT);
}
static void drawBar() {
  barLayout();
  gfx->fillRect(0, 0, W, BAR_H, hex(PANEL));
  drawPlay(); drawKits(); drawTempo();
  if (expert) {
    button(BX[B_MIX], BY, BW[B_MIX], BH, 16, 0x0e7490, 0x22d3ee);
    blitC(E_MIXER, BX[B_MIX] + BW[B_MIX] / 2, BY + BH / 2, 0x0e7490);
  }
  drawIconButton(B_SAVE, E_SAVE); drawIconButton(B_LOAD, E_LOAD); drawIconButton(B_SURPRISE, E_DICE);
  drawClear(); drawIconButton(B_SETTINGS, E_GEAR);
}

// Grille : même rendu que .cell / .cell.on / .cell.ph de style.css
static void drawCell(int r, int c, bool head) {
  int ch = CH();
  int x = LBL_W + c * CW + 2, y = gridY() + r * ch + 2, w = CW - 4, h = ch - 4;
  uint32_t dim = mix32(ROW_HEX[r], BG, c % 8 < 4 ? 0.165f : 0.11f);
  if (grid[r][c]) {
    if (head) {   // brightness(1.35) + bord blanc
      uint32_t col = ROW_HEX[r];
      int rr = min(255, (int)(((col >> 16) & 255) * 1.35f)), gg = min(255, (int)(((col >> 8) & 255) * 1.35f)),
          bb = min(255, (int)((col & 255) * 1.35f));
      button(x, y, w, h, 7, (rr << 16) | (gg << 8) | bb, 0xffffff);
    } else gfx->fillRoundRect(x, y, w, h, 7, hex(ROW_HEX[r]));
  } else if (head) button(x, y, w, h, 7, mix32(0xffffff, dim, 0.1f), mix32(0xffffff, BG, 0.33f));
  else gfx->fillRoundRect(x, y, w, h, 7, hex(dim));
}
static void drawLabel(int r, bool flash = false) {
  int ch = CH();
  int x = 2, y = gridY() + r * ch + 2, w = LBL_W - 4, h = ch - 4;
  uint32_t fill = flash ? ROW_HEX[r] : mix32(ROW_HEX[r], BG, 0.165f);
  gfx->fillRoundRect(x, y, w, h, 10, hex(fill));
  blitC(*ROW_EMOJI[r], x + w / 2, y + h / 2, fill);
}
static void drawColumn(int c, bool head) { for (int r = 0; r < ROWS; r++) drawCell(r, c, head); }
static void drawGrid() {
  gfx->fillRect(0, gridY(), W, gridH(), hex(BG));
  for (int r = 0; r < ROWS; r++) drawLabel(r);
  for (int c = 0; c < COLS; c++) drawColumn(c, c == playStep);
}

static void drawPad(int i, bool hit) {
  int x = PAD_X + i * (PAD_W + PAD_GAP), y = FOOT_Y + 6, h = FOOT_H - 12;
  uint32_t fill = hit ? FX_HEX[i] : mix32(FX_HEX[i], PANEL, 0.19f);
  gfx->fillRoundRect(x, y, PAD_W, h, 14, hex(fill));
  blitC(*FX_EMOJI[i], x + PAD_W / 2, y + 22, fill);
  blitC(*FX_TEXT[i], x + PAD_W / 2, y + h - 12, fill, hit ? 0x111111 : TEXT);
}
static int filterX() { return FIL_X0 + (int)(filterV * (FIL_X1 - FIL_X0)); }
// ---------- Synchronisation avec le balayage de l'écran ----------
// L'écran relit l'image en mémoire environ 30 fois par seconde, de haut en bas. Écrire un objet
// qui bouge pendant que ce balayage passe dessus en montre une moitié ancienne et une moitié
// nouvelle : il semble clignoter. On attend donc la fin d'une image avant d'écrire : le balayage
// repart du haut, et une zone dessinée vite est en place avant qu'il l'atteigne.
// Le numéro d'écran de la bibliothèque est privé : on le lit par instanciation explicite (légal en C++).
template <typename Tag, typename Tag::type M> struct PrivateAccess {
  friend typename Tag::type get(Tag) { return M; }
};
struct PanelHandleTag {
  typedef esp_lcd_panel_handle_t Arduino_ESP32RGBPanel::*type;
  friend type get(PanelHandleTag);
};
template struct PrivateAccess<PanelHandleTag, &Arduino_ESP32RGBPanel::_panel_handle>;
static SemaphoreHandle_t frameSem;
static bool IRAM_ATTR onFrameDone(esp_lcd_panel_handle_t, const esp_lcd_rgb_panel_event_data_t *, void *) {
  BaseType_t woken = pdFALSE;
  xSemaphoreGiveFromISR(frameSem, &woken);
  return woken == pdTRUE;
}
static void frameSyncBegin() {
  frameSem = xSemaphoreCreateBinary();
  esp_lcd_rgb_panel_event_callbacks_t cb = {};
  cb.on_frame_buf_complete = onFrameDone;
  esp_lcd_rgb_panel_register_event_callbacks(panel->*get(PanelHandleTag()), &cb, nullptr);
}
bool sliderForce = false;   // redessin complet d'un écran : le curseur doit être redessiné même immobile
static void waitFrame() {
  if (!frameSem) return;
  xSemaphoreTake(frameSem, 0);                    // une fin d'image passée ne compte pas
  xSemaphoreTake(frameSem, pdMS_TO_TICKS(60));
}

// Curseur dessiné d'un bloc hors écran puis envoyé : rien n'est effacé à l'écran, donc pas de
// clignotement quand on le fait glisser. Zone [ax, ax+aw) × [ay, ay+ah) ; piste de x0 à x1.
static void drawSlider(int ax, int ay, int aw, int ah, int x0, int x1, int cy, int th, int kr, int kx,
                       uint32_t bg, uint32_t track, uint32_t fill, int from = -1, bool mid = false) {
  if (from < 0) from = x0;   // la couleur remplit la piste de « from » jusqu'au bouton
  int fa = min(from, kx), fb = max(from, kx), xm = (x0 + x1) / 2;
  if (aw * ah > 640 * 80) return;
  static int lastAx[8] = {-1, -1, -1, -1, -1, -1, -1, -1}, lastKx[8];   // rien n'a bougé : rien à redessiner
  int slot = 0;
  while (slot < 7 && lastAx[slot] != ax && lastAx[slot] != -1) slot++;
  if (lastAx[slot] == ax && lastKx[slot] == kx && !sliderForce) return;
  lastAx[slot] = ax; lastKx[slot] = kx;
  uint16_t cb = hex(bg), ct = hex(track), cf = hex(fill);
  float r = th / 2.0f;
  for (int yy = 0; yy < ah; yy++) {
    float dy = ay + yy + 0.5f - cy;
    for (int xx = 0; xx < aw; xx++) {
      float px = ax + xx + 0.5f;
      uint16_t c = cb;
      // piste à bouts ronds
      float cx = px < x0 + r ? x0 + r : px > x1 - r ? x1 - r : px;
      if ((px - cx) * (px - cx) + dy * dy <= r * r) c = (px >= fa && px <= fb) ? cf : ct;
      if (mid && fabsf(px - xm) < 1.5f && fabsf(dy) < r + 7) c = hex(MUTED);   // repère du milieu
      float kd = px - kx;
      if (kd * kd + dy * dy <= kr * kr) c = cf;   // bouton
      blitBuf[yy * aw + xx] = c;
    }
  }
  waitFrame();
  gfx->draw16bitRGBBitmap(ax, ay, blitBuf, aw, ah);
}
static void drawFilter() {
  drawSlider(FIL_X0 - 22, FOOT_Y + 4, FIL_X1 - FIL_X0 + 44, FOOT_H - 8, FIL_X0, FIL_X1,
             FOOT_Y + FOOT_H / 2, 8, 18, filterX(), PANEL, LINE, 0x38bdf8);
}
static void drawFooter() {
  if (!fxShown) return;
  gfx->fillRect(0, FOOT_Y, W, FOOT_H, hex(PANEL));
  for (int i = 0; i < GRID_FX; i++) drawPad(i, false);
  blitC(E_WAVE, FIL_ICON_X, FOOT_Y + FOOT_H / 2, PANEL);
  drawFilter();
}

static void drawMain() { sliderForce = true; drawBar(); drawGrid(); drawFooter(); sliderForce = false; }

// ============================================================================
// Fenêtres : mes morceaux, « Es-tu sûr ? », paramètres
// ============================================================================
enum Mode { M_MAIN, M_SONGS, M_CONFIRM, M_SETTINGS, M_MIXER };
Mode mode = M_MAIN;
enum SongMode { SM_SAVE, SM_OPEN };
SongMode songMode = SM_SAVE;
#define songSave (songMode == SM_SAVE)
int songPage = 0;
int pendingSlot = -1;     // case en attente de la réponse à « Es-tu sûr ? »
int doneSlot = -1; uint32_t doneUntil = 0;   // badge ✅ / 🎵 avant fermeture
int nopeSlot = -1; uint32_t nopeUntil = 0;

#define BOX_X 16
#define BOX_Y 12
#define BOX_W (W - 32)
#define BOX_H (H - 24)
#define CLOSE_X (BOX_X + BOX_W - 64)
#define CLOSE_Y (BOX_Y + 12)

static void drawPanelBox(uint32_t titleFill, const Img &emoji, const Img &title) {
  gfx->fillScreen(hex(BG));
  gfx->fillRoundRect(BOX_X, BOX_Y, BOX_W, BOX_H, 24, hex(PANEL));
  int tw = emoji.w + 10 + title.w + 32;
  gfx->fillRoundRect(BOX_X + 16, BOX_Y + 12, tw, 48, 14, hex(titleFill));
  blit(emoji, BOX_X + 32, BOX_Y + 36 - emoji.h / 2, titleFill);
  blit(title, BOX_X + 32 + emoji.w + 10, BOX_Y + 36 - title.h / 2, titleFill, TEXT);
  button(CLOSE_X, CLOSE_Y, 52, 48, 16, BTN, LINE);
  blitC(E_CLOSE, CLOSE_X + 26, CLOSE_Y + 24, BTN);
}
static bool hitClose(int x, int y) { return x >= CLOSE_X - 8 && y < CLOSE_Y + 56; }

// Vignette d'un morceau, comme drawThumb
static void drawThumb(int x, int y, int w, int h, const Song *s, float fade) {
  gfx->fillRect(x, y, w, h, hex(BG));
  float cw = (float)w / COLS, ch = (float)h / ROWS;
  for (int r = 0; r < ROWS; r++)
    for (int c = 0; c < COLS; c++) {
      bool on = s && s->used && ((s->rows[r] >> c) & 1);
      uint32_t col = mix32(ROW_HEX[r], BG, (on ? 1.0f : 0.13f) * fade);
      gfx->fillRect(x + (int)(c * cw) + 1, y + (int)(r * ch) + 1, max(1, (int)cw - 1), max(1, (int)ch - 1), hex(col));
    }
}

// Pages et cases
#define PG_Y (BOX_Y + 76)
#define PG_H 52
#define PG_W 172
#define PG_GAP 12
#define SL_Y (PG_Y + PG_H + 14)
#define SL_W 175
#define SL_H 146
#define SL_GAP 12
#define SL_X0 (BOX_X + 16)
static int slotX(int k) { return SL_X0 + (k % 4) * (SL_W + SL_GAP); }
static int slotY(int k) { return SL_Y + (k / 4) * (SL_H + SL_GAP); }

static void drawPages() {
  for (int p = 0; p < PAGES; p++) {
    int x = SL_X0 + p * (PG_W + PG_GAP);
    bool on = p == songPage;
    uint32_t fill = on ? PAGE_HEX[p] : mix32(PAGE_HEX[p], BTN, 0.25f);
    button(x, PG_Y, PG_W, PG_H, 14, fill, on ? 0xffffff : fill, 3);
    char n[2] = {(char)('1' + p), 0};
    int cnt = 0;
    for (int i = 0; i < PER_PAGE; i++) cnt += songs[p * PER_PAGE + i].used;
    char d[6]; snprintf(d, sizeof d, "%d/%d", cnt, PER_PAGE);
    int w1 = numWidth(D30, n), w2 = cnt ? numWidth(D15, d) : 0, tw = w1 + (cnt ? 8 + w2 : 0);
    int x0 = x + (PG_W - tw) / 2;
    drawNum(D30, n, x0 + w1 / 2, PG_Y + PG_H / 2, fill, on ? 0x111111 : TEXT);
    if (cnt) drawNum(D15, d, x0 + w1 + 8 + w2 / 2, PG_Y + PG_H / 2 + 3, fill, on ? 0x111111 : MUTED);
  }
}
static void drawSlot(int k) {
  int i = songPage * PER_PAGE + k, x = slotX(k), y = slotY(k);
  const Song &s = songs[i];
  bool empty = !s.used;
  float op = (!songSave && empty) ? 0.4f : 1;      // en mode « Charger », une case vide est grisée
  uint32_t border = i == currentSlot ? 0xfacc15 : (nopeSlot == i ? 0xef4444 : LINE);
  button(x, y, SL_W, SL_H, 18, mix32(BTN, PANEL, op), mix32(border, PANEL, op), 3);
  uint32_t fill = mix32(BTN, PANEL, op);
  blitC(*E_ANIMALS[i], x + SL_W / 2, y + 30, fill, TEXT, empty ? 0.5f * op : 1, empty);
  drawThumb(x + 12, y + 58, SL_W - 24, (SL_W - 24) * 9 / 16, &s, empty ? 0.25f * op : 1);
  if (doneSlot == i) {
    gfx->fillRoundRect(x, y, SL_W, SL_H, 18, hex(mix32(0, fill, 0.67f)));
    blitC(songSave ? E_OK_BIG : E_NOTE_BIG, x + SL_W / 2, y + SL_H / 2, mix32(0, fill, 0.67f));
  }
}
static void drawSongs() {
  if (songMode == SM_SAVE) drawPanelBox(0x16a34a, E_SAVE_T, T_SAVE_TITLE);
  else drawPanelBox(0x2563eb, E_LOAD_T, T_LOAD_TITLE);

  drawPages();
  for (int k = 0; k < PER_PAGE; k++) drawSlot(k);
}
static void openSongs(SongMode m) {
  songMode = m;
  if (currentSlot >= 0) songPage = currentSlot / PER_PAGE;
  else if (m == SM_SAVE) {
    int free = -1;
    for (int i = 0; i < SLOTS; i++) if (!songs[i].used) { free = i; break; }
    songPage = free >= 0 ? free / PER_PAGE : 0;
  }
  mode = M_SONGS;
  drawSongs();
}
static void closePanel() { mode = M_MAIN; drawMain(); }


// « Es-tu sûr ? »
#define CF_X 90
#define CF_Y 60
#define CF_W 620
#define CF_H 360
#define CF_BTN_Y (CF_Y + CF_H - 80)
static void drawConfirm() {
  gfx->fillRoundRect(CF_X, CF_Y, CF_W, CF_H, 24, hex(PANEL));
  gfx->drawRoundRect(CF_X, CF_Y, CF_W, CF_H, 24, hex(LINE));
  const Img &an = *E_ANIMALS_S[pendingSlot];
  int cx = CF_X + CF_W / 2;
  Song cur = packState();
  const Song *from, *to;
  int ty = CF_Y + 40;
  if (songSave) {   // « Remplacer 🐱 par ta boucle ? »
    int tw = T_REPLACE.w + 6 + an.w + 6 + T_BY_YOURS.w, x = cx - tw / 2;
    blit(T_REPLACE, x, ty - T_REPLACE.h / 2, PANEL); x += T_REPLACE.w + 6;
    blit(an, x, ty - an.h / 2, PANEL); x += an.w + 6;
    blit(T_BY_YOURS, x, ty - T_BY_YOURS.h / 2, PANEL);
    from = &songs[pendingSlot]; to = &cur;
  } else {          // « Ta boucle n'est pas enregistrée. Ouvrir 🐱 quand même ? »
    blitC(T_UNSAVED, cx, ty, PANEL);
    ty += 38;
    int tw = T_OPEN.w + 6 + an.w + 6 + T_ANYWAY.w, x = cx - tw / 2;
    blit(T_OPEN, x, ty - T_OPEN.h / 2, PANEL); x += T_OPEN.w + 6;
    blit(an, x, ty - an.h / 2, PANEL); x += an.w + 6;
    blit(T_ANYWAY, x, ty - T_ANYWAY.h / 2, PANEL);
    from = &cur; to = &songs[pendingSlot];
  }
  int thY = CF_Y + 110;
  drawThumb(cx - 30 - 200, thY, 200, 112, from, 1);
  drawThumb(cx + 30, thY, 200, 112, to, 1);
  gfx->fillTriangle(cx - 12, thY + 44, cx - 12, thY + 68, cx + 14, thY + 56, hex(TEXT));   // ➜
  // ❌ Non  /  ✅ Oui, remplacer  ou  📂 Oui, ouvrir
  button(CF_X + 40, CF_BTN_Y, 240, 60, 16, BTN, LINE, 3);
  blit(E_NO, CF_X + 40 + 120 - (E_NO.w + 8 + T_NO.w) / 2, CF_BTN_Y + 30 - E_NO.h / 2, BTN);
  blit(T_NO, CF_X + 40 + 120 - (E_NO.w + 8 + T_NO.w) / 2 + E_NO.w + 8, CF_BTN_Y + 30 - T_NO.h / 2, BTN);
  const Img &ye = songSave ? E_OK : E_LOAD_S, &yt = songSave ? T_YES_REPLACE : T_YES_OPEN;
  int bx = CF_X + CF_W - 40 - 240;
  button(bx, CF_BTN_Y, 240, 60, 16, 0xdc2626, 0xef4444, 3);
  int tw = ye.w + 8 + yt.w;
  blit(ye, bx + 120 - tw / 2, CF_BTN_Y + 30 - ye.h / 2, 0xdc2626);
  blit(yt, bx + 120 - tw / 2 + ye.w + 8, CF_BTN_Y + 30 - yt.h / 2, 0xdc2626);
}
static void askConfirm(int slot) { pendingSlot = slot; mode = M_CONFIRM; drawConfirm(); }

static void setBpm(int v) { bpm = constrain(v, BPM_MIN, BPM_MAX); markDirty(); }

static void finishSlot(int i, bool saved) {
  currentSlot = i;
  if (saved) queueSound(Q_FX + 4);   // « boing » comme la version web
  doneSlot = i; doneUntil = millis() + 650;
  mode = M_SONGS;
  drawSongs();
}
static void doSave(int i) {
  songs[i] = packState();
  saveSongs();
  finishSlot(i, true);
}
static void doOpen(int i) {
  unpack(songs[i]);
  kit = songs[i].kit;
  setBpm(songs[i].bpm);
  finishSlot(i, false);
}
static void tapSlot(int i) {
  Song cur = packState();
  if (songSave) {
    // une case déjà pleine : on demande avant de la remplacer
    if (songs[i].used && !sameGrid(songs[i], cur)) askConfirm(i);
    else doSave(i);
  } else {
    if (!songs[i].used) { nopeSlot = i; nopeUntil = millis() + 300; drawSlot(i % PER_PAGE); return; }
    if (unsaved()) askConfirm(i);
    else doOpen(i);
  }
}

// Paramètres : mode expert, pads d'effets, volume (ordre de la version web)
#define ST_EXP (BOX_Y + 76)
#define ST_ROW1 (ST_EXP + 112)
#define ST_ROW2 (ST_ROW1 + 90)
#define CH_X (BOX_X + BOX_W - 16 - 2 * 110 - 6)
#define VOL_X0 (BOX_X + BOX_W - 16 - 240)
#define VOL_X1 (BOX_X + BOX_W - 16 - 16)
static void drawVolume() {
  int x = VOL_X0 + (int)(volume / 100 * (VOL_X1 - VOL_X0));
  drawSlider(VOL_X0 - 22, ST_ROW2, VOL_X1 - VOL_X0 + 44, 52, VOL_X0, VOL_X1, ST_ROW2 + 26, 8, 18, x,
             PANEL, LINE, PURPLE);
}
// Deux boutons « choix » ; le second est le choix « oui / afficher ».
static void drawChoice(int y, bool second, const Img &t0, const Img &t1) {
  for (int k = 0; k < 2; k++) {
    bool on = (k == 1) == second;
    int x = CH_X + k * 116;
    uint32_t fill = on ? PURPLE : BTN;
    button(x, y + 4, 110, 52, 14, fill, on ? PURPLE_L : LINE);
    blitC(k ? t1 : t0, x + 55, y + 30, fill);
  }
}
static void drawChoices() {
  drawChoice(ST_EXP + 12, expert, T_NO_S, T_YES_S);
  drawChoice(ST_ROW1, fxShown, T_HIDE, T_SHOW);
}
static void drawSettings() {
  sliderForce = true;
  drawPanelBox(BTN, E_GEAR_T, T_SETTINGS);
  int lx = BOX_X + 24;
  blit(E_STAR_S, lx, ST_EXP + 4, PANEL);
  blit(T_EXPERT, lx + E_STAR_S.w + 8, ST_EXP + 2, PANEL);
  blit(T_EXP_H1, lx, ST_EXP + 36, PANEL, MUTED);
  blit(T_EXP_H2, lx, ST_EXP + 56, PANEL, MUTED);
  blit(T_EXP_H3, lx, ST_EXP + 76, PANEL, MUTED);
  gfx->drawFastHLine(BOX_X + 16, ST_ROW1 - 8, BOX_W - 32, hex(LINE));
  blit(E_FX_SET, lx, ST_ROW1 + 6, PANEL);
  blit(T_SET_FX, lx + E_FX_SET.w + 8, ST_ROW1 + 4, PANEL);
  blit(T_SET_FX_HELP, lx, ST_ROW1 + 40, PANEL, MUTED);
  drawChoices();
  gfx->drawFastHLine(BOX_X + 16, ST_ROW1 + 80, BOX_W - 32, hex(LINE));
  blit(E_VOLUME, lx, ST_ROW2 + 14, PANEL);
  blit(T_VOLUME, lx + E_VOLUME.w + 8, ST_ROW2 + 12, PANEL);
  drawVolume();
  gfx->drawFastHLine(BOX_X + 16, ST_ROW2 + 66, BOX_W - 32, hex(LINE));
  int n = 0;
  for (auto &s : songs) n += s.used;
  char t[4]; snprintf(t, sizeof t, "%d", n);
  const Img &tx = n > 1 ? T_SONGS_N : T_SONG_1;
  int w = numWidth(D15, t);
  drawNum(D15, t, lx + w / 2, ST_ROW2 + 92, PANEL, 0x93c5fd);
  blit(tx, lx + w + 6, ST_ROW2 + 92 - tx.h / 2, PANEL, 0x93c5fd);
  sliderForce = false;
}


// ============================================================================
// Mode expert : table de mixage
// ============================================================================
// Barre du haut
#define MX_PLAY_X 6        // même place et même taille que ▶ sur l'écran de la grille
#define MX_PLAY_W 70
#define MX_GRID_X 82
#define MX_GRID_W 52
#define MX_SLOW_X 140
#define MX_BPM_X 186
#define MX_FAST_X 236
#define MX_PAGE_X 286
#define MX_PAGE_W 40
#define MX_FADE_X 470
#define MX_FADE_W 92
#define MX_REP_X 568
#define MX_REP_W 102
#define MX_CHAIN_X 676
#define MX_CHAIN_W 118
// Pads de boucles : 2 rangées de 4
#define MP_X 8
#define MP_Y 76
#define MP_W 128
#define MP_H 100
#define MP_GAP 6
// Effets et filtre, en grand
// Effets : même taille que sur la grille (62 × 60), les 11 sur une rangée
#define MF_Y 338
#define MF_H 60
#define MF_W PAD_W
#define MF_GAP 10
#define MF_X 8
// Deux faders côte à côte : filtre 🌊 à gauche, écho 🏔️ à droite
#define MW_Y 406
#define MW_X0 48
#define MW_X1 246
#define ME_X0 312
#define ME_X1 510
#define MX_X0 582
#define MX_X1 750

static int mpX(int k) { return MP_X + (k % 4) * (MP_W + MP_GAP); }
static int mpY(int k) { return MP_Y + (k / 4) * (MP_H + MP_GAP); }
static void drawMixProgress(int from, int to);
// Bord seul d'un bouton dessiné par button(x, y, w, h, rad, …, bw) : exactement les mêmes
// pixels que l'anneau entre ses deux rectangles arrondis, sans toucher l'intérieur.
static bool inRound(int px, int py, int x, int y, int w, int h, int r) {
  if (px < x || py < y || px >= x + w || py >= y + h) return false;
  int cx = px < x + r ? x + r : px >= x + w - r ? x + w - r - 1 : px;
  int cy = py < y + r ? y + r : py >= y + h - r ? y + h - r - 1 : py;
  int dx = px - cx, dy = py - cy;
  return dx * dx + dy * dy <= r * r;
}
static void drawRing(int x, int y, int w, int h, int rad, int bw, uint32_t color) {
  uint16_t c = hex(color);
  int ri = max(rad - bw, 1);
  gfx->fillRect(x + rad, y, w - 2 * rad, bw, c);                 // haut
  gfx->fillRect(x + rad, y + h - bw, w - 2 * rad, bw, c);        // bas
  gfx->fillRect(x, y + rad, bw, h - 2 * rad, c);                 // gauche
  gfx->fillRect(x + w - bw, y + rad, bw, h - 2 * rad, c);        // droite
  const int cxs[2] = {x, x + w - rad}, cys[2] = {y, y + h - rad};
  for (int a = 0; a < 2; a++) for (int b = 0; b < 2; b++)        // les quatre coins
    for (int py = cys[b]; py < cys[b] + rad; py++)
      for (int px = cxs[a]; px < cxs[a] + rad; px++)
        if (inRound(px, py, x, y, w, h, rad) && !inRound(px, py, x + bw, y + bw, w - 2 * bw, h - 2 * bw, ri))
          gfx->drawPixel(px, py, c);
}
static int mixNope = -1; static uint32_t mixNopeUntil = 0;
static bool mixBlink = true;

static void drawMixPlay() {
  bool on = playing;
  button(MX_PLAY_X, BY, MX_PLAY_W, BH, 16, on ? 0xdc2626 : 0x16a34a, on ? 0xef4444 : 0x22c55e);
  int cx = MX_PLAY_X + MX_PLAY_W / 2, cy = BY + BH / 2;
  if (on) gfx->fillRect(cx - 10, cy - 10, 20, 20, hex(TEXT));
  else gfx->fillTriangle(cx - 9, cy - 13, cx - 9, cy + 13, cx + 13, cy, hex(TEXT));
}
static void drawMixTempo() {
  button(MX_SLOW_X, BY, 44, BH, 16, BTN, LINE); blitC(E_TURTLE, MX_SLOW_X + 22, BY + BH / 2, BTN);
  button(MX_FAST_X, BY, 44, BH, 16, BTN, LINE); blitC(E_RABBIT, MX_FAST_X + 22, BY + BH / 2, BTN);
  gfx->fillRect(MX_BPM_X, BY, 48, BH, hex(PANEL));
  char t[8]; snprintf(t, sizeof t, "%d", bpm);
  drawNum(D24, t, MX_BPM_X + 24, BY + BH / 2, PANEL, TEXT);
}
static void drawMixPages() {
  for (int p = 0; p < PAGES; p++) {
    int x = MX_PAGE_X + p * (MX_PAGE_W + 6);
    bool on = p == mixPage;
    uint32_t fill = on ? PAGE_HEX[p] : mix32(PAGE_HEX[p], BTN, 0.25f);
    // un point blanc si une boucle de cette page joue
    button(x, BY, MX_PAGE_W, BH, 14, fill, on ? 0xffffff : fill, 3);
    char n[2] = {(char)('1' + p), 0};
    drawNum(D24, n, x + MX_PAGE_W / 2, BY + BH / 2, fill, on ? 0x111111 : TEXT);
    if ((mixWant >> (p * PER_PAGE)) & 0xff) gfx->fillCircle(x + MX_PAGE_W - 9, BY + 9, 4, hex(on ? 0x111111 : TEXT));
  }
}
static void drawMixRepeat() {
  bool on = repeatOn;
  labelButton(MX_REP_X, MX_REP_W, E_REPEAT, T_REPEAT, on ? 0xea580c : BTN, on ? 0xfdba74 : LINE);
}
static void drawMixFade() {
  labelButton(MX_FADE_X, MX_FADE_W, E_FADE, T_FADE, fadeMode ? 0x0e7490 : BTN, fadeMode ? 0x22d3ee : LINE);
}
static void drawMixChain() {
  uint32_t fill = chain ? 0x0e7490 : BTN;
  labelButton(MX_CHAIN_X, MX_CHAIN_W, E_CHAIN, T_CHAIN, fill, chain ? 0x22d3ee : LINE);
}
// Une seule barre d'avancée du tour, au-dessus des boucles : seuls les segments qui changent
// sont redessinés.
#define PR_Y 62
#define PR_X 8
#define PR_W (4 * MP_W + 3 * MP_GAP)
static void drawMixProgress(int from, int to) {
  int seg = PR_W / COLS;
  bool lit = playing && mixOn;
  for (int c = 0; c < COLS; c++) {
    if (from >= 0 && c != from && c != to) continue;
    bool cur = playing && c == to;
    uint32_t col = cur ? (lit ? 0xffffff : MUTED) : (c % 4 == 0 ? 0x3a3a52 : 0x26263a);
    gfx->fillRoundRect(PR_X + c * seg + 1, PR_Y, seg - 3, 8, 3, hex(col));
  }
}
// Boutons des sons, comme les étiquettes de la grille : on joue chaque son à la main.
#define NT_Y 288
#define NT_H 42
#define NT_GAP 5
#define NT_W ((PR_W - 8 * NT_GAP) / ROWS)
uint32_t noteHitUntil[ROWS];
// Ambiances (comme sur l'écran de la grille), sous le disque, à la hauteur des sons
#define MK_X 556
#define MK_W 74
#define MK_GAP 6
static void drawMixKits() {
  for (int k = 0; k < KIT_COUNT; k++) {
    int x = MK_X + k * (MK_W + MK_GAP);
    bool on = k == kit;
    uint32_t fill = on ? PURPLE : BTN;
    button(x, NT_Y, MK_W, NT_H, 12, fill, on ? PURPLE_L : LINE);
    blitC(*KIT_EMOJI[k], x + MK_W / 2, NT_Y + NT_H / 2, fill);
  }
}
static void drawMixNote(int r, bool hit) {
  int x = PR_X + r * (NT_W + NT_GAP);
  uint32_t fill = hit ? ROW_HEX[r] : mix32(ROW_HEX[r], BG, 0.22f);
  gfx->fillRoundRect(x, NT_Y, NT_W, NT_H, 10, hex(fill));
  blitC(*ROW_EMOJI[r], x + NT_W / 2, NT_Y + NT_H / 2, fill);
}
// Pad d'une boucle : animal, vignette, et l'avancée du tour quand elle joue.
static void drawMixPad(int k) {
  int sl = mixPage * PER_PAGE + k, x = mpX(k), y = mpY(k);
  const Song &so = songs[sl];
  if (!so.used) {
    uint32_t border = mixNope == sl ? 0xef4444 : LINE;
    button(x, y, MP_W, MP_H, 18, mix32(BTN, BG, 0.5f), border, 3);
    blitC(*E_ANIMALS[sl], x + MP_W / 2, y + MP_H / 2, mix32(BTN, BG, 0.5f), TEXT, 0.35f, true);
    return;
  }
  bool on = (mixOn >> sl) & 1, want = (mixWant >> sl) & 1, pending = on != want;
  bool lit = on && want;
  uint32_t fill = lit ? PURPLE : BTN;
  uint32_t border = pending ? fill : (lit ? 0xffffff : LINE);
  button(x, y, MP_W, MP_H, 18, fill, border, 4);
  // le jaune ne passe que par drawRing, qui l'efface ensuite pixel pour pixel
  if (pending && mixBlink) drawRing(x, y, MP_W, MP_H, 18, 4, 0xfacc15);
  blitC(*E_ANIMALS[sl], x + MP_W / 2, y + 26, fill);
  drawThumb(x + 12, y + 50, MP_W - 24, 42, &so, lit ? 1 : 0.6f);
  blitC(k % 4 < 2 ? T_PA : T_PB, x + 16, y + 16, fill, k % 4 < 2 ? 0xf472b6 : 0x38bdf8);   // côté du crossfader
}
// ---------- Disque de scratch ----------
#define DK_X 672          // centre
#define DK_Y 180
#define DK_R 100
#define DK_BAND 77        // rayon de la piste du repère, entre sillons et cadran
// Un tour de disque = une mesure (16 pas) : le cadran montre les 4 temps, le 1 en rose.
float dkAngle = -PI / 2;  // angle du repère blanc (en haut = début de la mesure)
int dkShownX = -100, dkShownY = -100;
static void drawDiscMark() {
  int mx = DK_X + (int)(cosf(dkAngle) * DK_BAND), my = DK_Y + (int)(sinf(dkAngle) * DK_BAND);
  if (mx == dkShownX && my == dkShownY) return;
  gfx->fillCircle(dkShownX, dkShownY, 8, hex(0x18181b));   // efface l'ancien repère
  gfx->fillCircle(mx, my, 7, hex(scratchOn ? 0xfacc15 : 0xffffff));
  dkShownX = mx; dkShownY = my;
}
static void drawDial() {
  for (int c = 0; c < COLS; c++) {
    float a = -PI / 2 + 2 * PI * c / COLS, ca = cosf(a), sa = sinf(a);
    bool beat = c % 4 == 0;
    int r0 = beat ? DK_R - 11 : DK_R - 7, r1 = DK_R - 3;
    uint32_t col = c == 0 ? 0xec4899 : beat ? 0xffffff : 0x71717a;
    for (int w = -1; w <= (beat ? 1 : 0); w++)   // traits épais pour les temps
      gfx->drawLine(DK_X + ca * r0 - sa * w, DK_Y + sa * r0 + ca * w, DK_X + ca * r1 - sa * w, DK_Y + sa * r1 + ca * w, hex(col));
  }
}
static void drawDisc() {
  gfx->fillCircle(DK_X, DK_Y, DK_R, hex(0x3f3f46));
  gfx->fillCircle(DK_X, DK_Y, DK_R - 3, hex(0x18181b));
  for (int r = 36; r < 72; r += 6) gfx->drawCircle(DK_X, DK_Y, r, hex(0x27272a));   // sillons
  gfx->fillCircle(DK_X, DK_Y, 30, hex(scratchOn ? 0xfacc15 : 0xec4899));            // étiquette
  gfx->fillCircle(DK_X, DK_Y, 4, hex(0x18181b));
  drawDial();
  dkShownX = dkShownY = -100;
  drawDiscMark();
}
static float dkTouchA; static uint32_t dkTouchUs, dkLastMoveMs;
static void discDown(int x, int y) {
  dkTouchA = atan2f(y - DK_Y, x - DK_X);
  dkTouchUs = micros(); dkLastMoveMs = millis();
  scratchRate = 0; scratchOn = true;
  gfx->fillCircle(DK_X, DK_Y, 30, hex(0xfacc15)); gfx->fillCircle(DK_X, DK_Y, 4, hex(0x18181b));
  dkShownX = dkShownY = -100; drawDiscMark();
}
static void discMove(int x, int y) {
  float a = atan2f(y - DK_Y, x - DK_X), d = a - dkTouchA;
  if (d > PI) d -= 2 * PI;
  if (d < -PI) d += 2 * PI;
  uint32_t us = micros();
  float dt = (us - dkTouchUs) / 1e6f;
  if (dt < 0.004f) return;
  int dx = x - DK_X, dy = y - DK_Y;
  if (dx * dx + dy * dy > 26 * 26) {   // trop près du centre, l'angle ne veut rien dire
    // un tour de disque = une mesure
    scratchRate = constrain(d / (2 * PI) / dt * (240.0f / bpm), -4.0f, 4.0f);
    if (!playing) { dkAngle += d; drawDiscMark(); }   // en lecture, le repère suit la position réelle
  }
  dkTouchA = a; dkTouchUs = us; dkLastMoveMs = millis();
}
static void discUp() {
  scratchOn = false; scratchRate = 0;
  gfx->fillCircle(DK_X, DK_Y, 30, hex(0xec4899)); gfx->fillCircle(DK_X, DK_Y, 4, hex(0x18181b));
  dkShownX = dkShownY = -100; drawDiscMark();
}
static void drawMixPads() { for (int k = 0; k < PER_PAGE; k++) drawMixPad(k); }
static void drawMixFx(int i, bool hit) {
  int x = MF_X + i * (MF_W + MF_GAP);
  uint32_t fill = hit ? FX_HEX[i] : mix32(FX_HEX[i], BG, 0.22f);
  gfx->fillRoundRect(x, MF_Y, MF_W, MF_H, 14, hex(fill));
  blitC(*FX_EMOJI[i], x + MF_W / 2, MF_Y + 22, fill);
  blitC(*FX_TEXT[i], x + MF_W / 2, MF_Y + MF_H - 12, fill, hit ? 0x111111 : TEXT);
}
static int mixFilterX() { return MW_X0 + (int)((mixFilt + 1) / 2 * (MW_X1 - MW_X0)); }
static void drawMixXfade() {
  int kx = MX_X0 + (int)(xfade * (MX_X1 - MX_X0));
  drawSlider(MX_X0 - 22, MW_Y, MX_X1 - MX_X0 + 44, 62, MX_X0, MX_X1, MW_Y + 30, 10, 20, kx,
             BG, LINE, 0xf1f1f7, kx, true);
}
static void drawMixEcho();
static void drawMixFilter() {
  drawSlider(MW_X0 - 22, MW_Y, MW_X1 - MW_X0 + 44, 62, MW_X0, MW_X1, MW_Y + 30, 10, 20, mixFilterX(),
             BG, LINE, 0x38bdf8, (MW_X0 + MW_X1) / 2, true);
}
static void drawMixEcho() {
  int kx = ME_X0 + (int)(echoV * (ME_X1 - ME_X0));
  drawSlider(ME_X0 - 22, MW_Y, ME_X1 - ME_X0 + 44, 62, ME_X0, ME_X1, MW_Y + 30, 10, 20, kx,
             BG, LINE, 0xa78bfa);
}
static void drawMixer() {
  sliderForce = true;
  gfx->fillScreen(hex(BG));
  gfx->fillRect(0, 0, W, BAR_H, hex(PANEL));
  button(MX_GRID_X, BY, MX_GRID_W, BH, 16, BTN, LINE); blitC(E_GRID, MX_GRID_X + MX_GRID_W / 2, BY + BH / 2, BTN);
  drawMixPlay(); drawMixTempo(); drawMixPages(); drawMixFade(); drawMixRepeat(); drawMixChain();
  drawMixPads();
  drawMixProgress(-1, playStep);
  for (int r = 0; r < ROWS; r++) drawMixNote(r, false);
  drawMixKits();
  drawDisc();
  for (int i = 0; i < FX_COUNT; i++) drawMixFx(i, false);
  blitC(E_WAVE, 16, MW_Y + 30, BG);
  drawMixFilter();
  blitC(E_ECHO, 278, MW_Y + 30, BG);
  drawMixEcho();
  blitC(T_XA, 548, MW_Y + 30, BG, 0xf472b6);
  drawMixXfade();
  blitC(T_XB, 786, MW_Y + 30, BG, 0x38bdf8);
  sliderForce = false;
}
static void openMixer() {
  mixPage = currentSlot >= 0 ? currentSlot / PER_PAGE : 0;
  mixerOpen = true;
  mode = M_MIXER;
  drawMixer();
}
static void discUp();
static void closeMixer() {
  if (scratchOn) discUp();
  repeatOn = false; fadeOut = fadeIn = 0;
  mixWant = 0; mixOn = 0;   // en quittant la table, les boucles s'arrêtent et la grille reprend
  mixerOpen = false;
  closePanel();
}
static void tapMixPad(int k) {
  int sl = mixPage * PER_PAGE + k;
  if (!songs[sl].used) { mixNope = sl; mixNopeUntil = millis() + 300; drawMixPad(k); return; }
  uint32_t bit = 1u << sl;
  if (chain && !(mixWant & bit)) mixWant = bit;   // enchaîner : celle-ci remplace les autres
  else mixWant ^= bit;
  if (!playing) {          // lancer une boucle à l'arrêt démarre la lecture
    mixOn = mixWant;
    if (mixWant) { playing = true; drawMixPlay(); }
  }
  drawMixPads(); drawMixPages();
}
// Appelé à chaque tour de loop() quand la table est affichée.
static void mixerTick(uint32_t now) {
  static int shown = -1;
  if (mixChanged) { mixChanged = false; drawMixPads(); drawMixPages(); drawMixProgress(-1, playStep); shown = playStep; }
  // clignotement : seulement les pads en attente
  bool b = (now / 250) % 2 == 0;
  if (b != mixBlink) {
    mixBlink = b;
    uint32_t pend = mixOn ^ mixWant;
    for (int k = 0; k < PER_PAGE; k++) {
      int sl = mixPage * PER_PAGE + k;
      if (!((pend >> sl) & 1)) continue;
      // seulement le bord : redessiner tout le pad le ferait clignoter
      uint32_t fill = BTN, c = mixBlink ? 0xfacc15 : fill;
      drawRing(mpX(k), mpY(k), MP_W, MP_H, 18, 4, c);
    }
  }
  // curseur : seulement les deux segments qui changent
  int st = playStep;
  if (st != shown) {
    if (shown < 0 || st < 0) drawMixProgress(-1, st); else drawMixProgress(shown, st);
    shown = st;
  }
  for (int r = 0; r < ROWS; r++)
    if (noteHitUntil[r] && now > noteHitUntil[r]) { noteHitUntil[r] = 0; drawMixNote(r, false); }
  // le disque tourne avec la musique ; doigt immobile = disque arrêté
  static uint32_t lastSpin = 0;
  if (scratchOn && now - dkLastMoveMs > 40) scratchRate = 0;
  if (playing && now - lastSpin >= 20) {   // le repère montre où en est le morceau dans la mesure
    dkAngle = -PI / 2 + 2 * PI * discPos;
    drawDiscMark();
  }
  if (now - lastSpin >= 20) lastSpin = now;
  if (mixNope >= 0 && now > mixNopeUntil) { int k = mixNope % PER_PAGE; mixNope = -1; drawMixPad(k); }
  for (int i = 0; i < FX_COUNT; i++)
    if (padHitUntil[i] && now > padHitUntil[i]) { padHitUntil[i] = 0; drawMixFx(i, false); }
}

// ============================================================================
// Actions de l'écran principal
// ============================================================================
static void surprise() {   // une boucle au hasard, qui sonne toujours bien
  static const int BASS_STEPS[] = {0, 3, 6, 10, 11, 14};
  auto rnd = []() { return (esp_random() & 0xffff) / 65536.0f; };
  for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) grid[r][c] = 0;
  for (int s = 0; s < COLS; s++) {
    grid[R_KICK][s] = s % 4 == 0;
    grid[R_HAT][s] = s % 4 == 2 || rnd() < 0.15f;
    grid[R_CLAP][s] = s % 8 == 4;
    bool b = false;
    for (int x : BASS_STEPS) if (x == s) b = true;
    grid[R_BASS][s] = b && rnd() < 0.7f;
    if (rnd() < 0.35f) grid[esp_random() % 5][s] = 1;
  }
  markDirty();
}

static void barTap(int x) {
  int b = -1;
  for (int i = 0; i < B_COUNT; i++) if (x >= BX[i] - 2 && x < BX[i] + BW[i] + 2) b = i;
  if (b != B_CLEAR && clearArmed) { clearArmed = false; drawClear(); }
  switch (b) {
    case B_PLAY:
      if (!playing) mixOn = mixWant;   // au départ, chaque boucle prend l'état voulu
      playing = !playing; drawPlay();
      break;
    case B_KIT0: case B_KIT1: case B_KIT2:
      kit = b - B_KIT0; drawKits(); markDirty();
      queueSound(R_A4);              // on entend tout de suite la nouvelle ambiance
      break;
    case B_SLOWER: setBpm(bpm - BPM_STEP); drawTempo(); break;
    case B_FASTER: setBpm(bpm + BPM_STEP); drawTempo(); break;
    case B_SAVE: openSongs(SM_SAVE); break;
    case B_LOAD: openSongs(SM_OPEN); break;
    case B_SURPRISE: surprise(); drawGrid(); break;
    case B_CLEAR:
      // deux appuis pour effacer : un enfant qui frôle le bouton ne perd pas sa boucle
      if (clearArmed) {
        for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) grid[r][c] = 0;
        clearArmed = false; markDirty(); drawGrid();
      } else { clearArmed = true; clearArmedAt = millis(); }
      drawClear();
      break;
    case B_SETTINGS: mode = M_SETTINGS; drawSettings(); break;
    case B_MIX: openMixer(); break;
  }
}

static void fxTap(int x) {
  if (x >= PAD_X && x < PAD_X + GRID_FX * (PAD_W + PAD_GAP)) {
    int i = (x - PAD_X) / (PAD_W + PAD_GAP);
    queueSound(Q_FX + i);
    drawPad(i, true);
    padHitUntil[i] = millis() + 180;
  }
}

// ============================================================================
// Tactile
// ============================================================================
// Lecture directe du GT911. La bibliothèque TAMC déclare « relâché » à chaque lecture où
// le GT911 n'a pas encore de nouvelle trame (bit 7 de 0x814E à 0) : un appui long
// devenait plusieurs appuis, et la case s'allumait puis s'éteignait.
static uint8_t gtRead8(uint16_t reg) {
  Wire.beginTransmission(GT911_ADDR1);
  Wire.write(reg >> 8); Wire.write(reg & 0xFF);
  Wire.endTransmission();
  Wire.requestFrom((uint8_t)GT911_ADDR1, (uint8_t)1);
  return Wire.available() ? Wire.read() : 0;
}
// Lit une trame du GT911 : jusqu'à 5 doigts, chacun avec son numéro de suivi.
// Renvoie -1 s'il n'y a pas de nouvelle trame, sinon le nombre de doigts.
#define MAX_TOUCH 5
static int touchFrame(int *ids, int *xs, int *ys) {
  uint8_t st = gtRead8(0x814E);
  if (!(st & 0x80)) return -1;              // pas de nouvelle trame : on ne conclut rien
  int n = min<int>(st & 0x0F, MAX_TOUCH);
  if (n > 0) {
    Wire.beginTransmission(GT911_ADDR1);
    Wire.write(0x81); Wire.write(0x4F);     // 8 octets par doigt : numéro, x, y, taille
    Wire.endTransmission();
    Wire.requestFrom((uint8_t)GT911_ADDR1, (uint8_t)(8 * n));
    uint8_t d[8 * MAX_TOUCH] = {0};
    for (int i = 0; i < 8 * n && Wire.available(); i++) d[i] = Wire.read();
    for (int k = 0; k < n; k++) {
      const uint8_t *p = d + 8 * k;
      ids[k] = p[0]; xs[k] = p[1] | (p[2] << 8); ys[k] = p[3] | (p[4] << 8);
    }
  }
  Wire.beginTransmission(GT911_ADDR1);      // acquitter la trame
  Wire.write(0x81); Wire.write(0x4E); Wire.write(0);
  Wire.endTransmission();
  return n;
}
#define RELEASE_MS 120   // sans doigt vu pendant ce délai, le doigt est levé

// ---------- Outils de mise au point par le port série ----------
// « rows a b » : envoie les lignes a à b de l'image affichée (RGB565), pour la vérifier sur l'ordinateur.
// « tap x y » : simule un appui court à cet endroit. « wipe » : efface morceaux et réglages.
static int injX = -1, injY = -1, injLeft = 0;
static void serialTools() {
  static char line[32]; static int n = 0;
  while (Serial.available()) {
    char ch = Serial.read();
    if (ch != '\n' && n < 31) { line[n++] = ch; continue; }
    line[n] = 0; n = 0;
    int a, b;
    if (sscanf(line, "rows %d %d", &a, &b) == 2) {
      // lignes a..b de l'image, chacune avec son numéro et une somme de contrôle
      uint16_t *fb = gfx->getFramebuffer();
      for (int r = max(a, 0); r <= min(b, H - 1); r++) {
        const uint8_t *p = (const uint8_t *)(fb + r * W);
        uint16_t sum = 0;
        for (int i = 0; i < W * 2; i++) sum += p[i];
        uint8_t hd[4] = {'R', 'W', (uint8_t)(r & 255), (uint8_t)(r >> 8)};
        Serial.write(hd, 4);
        Serial.write(p, W * 2);
        Serial.write((uint8_t *)&sum, 2);
      }
      Serial.flush();
    } else if (sscanf(line, "tap %d %d", &injX, &injY) == 2) injLeft = 3;
    else if (!strcmp(line, "wipe")) { prefs.clear(); ESP.restart(); }
  }
}

// Ce que le doigt a touché en se posant : décide de ce que fait le glissé.
enum Drag { D_NONE, D_PAINT, D_FILTER, D_VOLUME, D_MFILTER, D_SCRATCH, D_REPEAT, D_MECHO, D_MXFADE };

static Drag pressMain(int x, int y) {
  if (y < BAR_H) { barTap(x); return D_NONE; }
  if (clearArmed) { clearArmed = false; drawClear(); }

  if (fxShown && y >= FOOT_Y) {
    if (x >= FIL_ICON_X - 20) return D_FILTER;
    fxTap(x);
    return D_NONE;
  }
  if (x < LBL_W) {           // étiquette de ligne : on l'entend
    int r = (y - gridY()) / CH();
    if (r >= 0 && r < ROWS) {
      queueSound(r);
      drawLabel(r, true); labelFlash = r; labelFlashUntil = millis() + 150;
    }
    return D_NONE;
  }
  return D_PAINT;
}

static Drag pressMixer(int x, int y) {
  if (y < BAR_H) {
    if (x >= MX_GRID_X && x < MX_GRID_X + MX_GRID_W) closeMixer();
    else if (x >= MX_PLAY_X && x < MX_PLAY_X + MX_PLAY_W) {
      if (!playing) mixOn = mixWant;
      playing = !playing; drawMixPlay(); drawMixPads();
    } else if (x >= MX_SLOW_X && x < MX_SLOW_X + 46) { setBpm(bpm - BPM_STEP); drawMixTempo(); }
    else if (x >= MX_FAST_X && x < MX_FAST_X + 46) { setBpm(bpm + BPM_STEP); drawMixTempo(); }
    else if (x >= MX_PAGE_X && x < MX_PAGE_X + PAGES * (MX_PAGE_W + 6)) {
      int p = (x - MX_PAGE_X) / (MX_PAGE_W + 6);
      if (p != mixPage) { mixPage = p; drawMixPages(); drawMixPads(); }
    } else if (x >= MX_FADE_X && x < MX_FADE_X + MX_FADE_W) { fadeMode = !fadeMode; drawMixFade(); }
    else if (x >= MX_REP_X && x < MX_REP_X + MX_REP_W) {   // tenu = la croche se répète
      repeatOn = true; drawMixRepeat();
      return D_REPEAT;
    } else if (x >= MX_CHAIN_X) { chain = !chain; drawMixChain(); }
    return D_NONE;
  }
  {
    int dx = x - DK_X, dy = y - DK_Y;
    if (dx * dx + dy * dy <= DK_R * DK_R) {
      if (scratchOn) return D_NONE;   // un seul doigt mène le disque
      discDown(x, y); return D_SCRATCH;
    }
  }
  if (y >= MP_Y && y < MP_Y + 2 * MP_H + MP_GAP) {
    int c = (x - MP_X) / (MP_W + MP_GAP), r = (y - MP_Y) / (MP_H + MP_GAP);
    if (c >= 0 && c < 4 && r < 2) tapMixPad(r * 4 + c);
    return D_NONE;
  }
  if (y >= NT_Y && y < NT_Y + NT_H && x >= MK_X) {
    int k = (x - MK_X) / (MK_W + MK_GAP);
    if (k >= 0 && k < KIT_COUNT) { kit = k; markDirty(); drawMixKits(); queueSound(R_A4); }
    return D_NONE;
  }
  if (y >= NT_Y && y < NT_Y + NT_H && x < PR_X + PR_W) {
    int r = (x - PR_X) / (NT_W + NT_GAP);
    if (r >= 0 && r < ROWS) { queueSound(r); drawMixNote(r, true); noteHitUntil[r] = millis() + 150; }
    return D_NONE;
  }
  if (y >= MF_Y && y < MF_Y + MF_H) {
    int i = (x - MF_X) / (MF_W + MF_GAP);
    if (i >= 0 && i < FX_COUNT) { queueSound(Q_FX + i); drawMixFx(i, true); padHitUntil[i] = millis() + 180; }
    return D_NONE;
  }
  if (y >= MW_Y - 4) return x < (MW_X1 + ME_X0) / 2 ? D_MFILTER : x < (ME_X1 + MX_X0) / 2 ? D_MECHO : D_MXFADE;
  return D_NONE;
}

static Drag pressPanel(int x, int y) {
  if (mode == M_CONFIRM) {
    if (y >= CF_BTN_Y && y < CF_BTN_Y + 60) {
      if (x >= CF_X + 40 && x < CF_X + 280) { mode = M_SONGS; drawSongs(); }   // Non
      else if (x >= CF_X + CF_W - 280 && x < CF_X + CF_W - 40) {               // Oui
        if (songSave) doSave(pendingSlot); else doOpen(pendingSlot);
      }
    }
    return D_NONE;
  }
  if (hitClose(x, y)) { closePanel(); return D_NONE; }
  if (mode == M_SONGS) {
    if (doneSlot >= 0) return D_NONE;   // le badge s'affiche, la fenêtre va se fermer
    if (y >= PG_Y && y < PG_Y + PG_H) {
      int p = (x - SL_X0) / (PG_W + PG_GAP);
      if (p >= 0 && p < PAGES && p != songPage) { songPage = p; drawPages(); for (int k = 0; k < PER_PAGE; k++) drawSlot(k); }
    } else if (y >= SL_Y && x >= SL_X0) {
      int c = (x - SL_X0) / (SL_W + SL_GAP), r = (y - SL_Y) / (SL_H + SL_GAP);
      if (c < 4 && r < 2) tapSlot(songPage * PER_PAGE + r * 4 + c);
    }
    return D_NONE;
  }
  // paramètres
  if (y >= ST_EXP && y < ST_EXP + 76 && x >= CH_X) {
    bool on = x >= CH_X + 113;
    if (on != expert) { expert = on; saveSettings(); drawChoices(); }
    return D_NONE;
  }
  if (y >= ST_ROW1 && y < ST_ROW1 + 60 && x >= CH_X) {
    bool show = x >= CH_X + 113;
    if (show != fxShown) { fxShown = show; saveSettings(); drawChoices(); }
    return D_NONE;
  }
  if (y >= ST_ROW2 && y < ST_ROW2 + 60 && x >= VOL_X0 - 24) return D_VOLUME;
  return D_NONE;
}

// ============================================================================
void setup() {
  Serial.begin(460800);
  delay(200);
  Serial.printf("MusicPad : flash %u Mo, PSRAM %u Ko\n",
                ESP.getFlashChipSize() >> 20, ESP.getPsramSize() >> 10);
  blitBuf = (uint16_t *)ps_malloc(640 * 80 * 2);
  prefs.begin("musicpad");
  loadAll();

  if (!gfx->begin()) { Serial.println("Écran : échec"); while (1) delay(1000); }
  frameSyncBegin();
  {
    uint32_t t0 = micros();
    for (int i = 0; i < 10; i++) waitFrame();
    Serial.printf("Écran : %.1f images/s\n", 10e6f / (micros() - t0));
  }
  pinMode(TFT_BL, OUTPUT); digitalWrite(TFT_BL, HIGH);
  gfx->fillScreen(hex(BG));
  blitC(E_KIT_ROBOT, W / 2, H / 2, BG);

  uint32_t t0 = millis();
  synthBuild();
  hist = (float *)ps_calloc(HIST_N, sizeof(float));
  echoBuf = (float *)ps_calloc(ECHO_N, sizeof(float));
  Serial.printf("Sons calculés en %lu ms, PSRAM libre %u Ko\n",
                millis() - t0, ESP.getFreePsram() >> 10);

  // Tactile AVANT l'I2S : le reset du GT911 a besoin d'IO18, qui devient ensuite LRCLK.
  Wire.setBufferSize(256);  // le GT911 lit 185 octets de config ; le tampon par défaut (128) ne suffit pas
  tp.begin(GT911_ADDR1);
  Serial.printf("Tactile : %d doigts au plus\n", gtRead8(0x804C) & 0x0F);

  i2s.setPins(I2S_BCLK, I2S_LRCLK, I2S_DOUT);
  if (!i2s.begin(I2S_MODE_STD, SR, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO))
    Serial.println("I2S : échec");

  drawMain();
  xTaskCreatePinnedToCore(audioTask, "audio", 4096, nullptr, 5, nullptr, 0);
}

// ---------- Doigts ----------
struct Finger { bool active; int id; Drag drag; bool paintOn; int lastR, lastC; uint32_t seen; };
static Finger fingers[MAX_TOUCH + 1];
static bool anyFinger(Drag d) {
  for (auto &f : fingers) if (f.active && f.drag == d) return true;
  return false;
}
static void fingerUp(Finger &f) {
  f.active = false;
  Drag d = f.drag;
  f.drag = D_NONE;
  if (d == D_VOLUME) saveSettings();
  if (d == D_SCRATCH) discUp();
  if (d == D_REPEAT && !anyFinger(D_REPEAT)) { repeatOn = false; if (mode == M_MIXER) drawMixRepeat(); }
}
static void fingerAt(int id, int x, int y, uint32_t now, int shownStep) {
  Finger *f = nullptr;
  for (auto &g : fingers) if (g.active && g.id == id) f = &g;
  if (!f) {   // nouveau doigt
    for (auto &g : fingers) if (!g.active) { f = &g; break; }
    if (!f) return;
    *f = {true, id, D_NONE, true, -1, -1, now};
    f->drag = mode == M_MAIN ? pressMain(x, y) : mode == M_MIXER ? pressMixer(x, y) : pressPanel(x, y);
    if (f->drag == D_PAINT) {
      int c = (x - LBL_W) / CW, r = (y - gridY()) / CH();
      if (r < ROWS && c < COLS) f->paintOn = !grid[r][c];
    }
  }
  f->seen = now;
  Drag drag = f->drag;
  if (drag == D_PAINT && mode == M_MAIN) {
    // Glisser = peindre : la première case touchée décide si l'on allume ou si l'on
    // éteint, puis chaque nouvelle case traversée prend le même état.
    int c = (x - LBL_W) / CW, r = (y - gridY()) / CH();
    if (x >= LBL_W && y >= gridY() && r < ROWS && c < COLS && (r != f->lastR || c != f->lastC)) {
      f->lastR = r; f->lastC = c;
      if (grid[r][c] != f->paintOn) {
        grid[r][c] = f->paintOn;
        if (f->paintOn) queueSound(r);   // on entend la case tout de suite
        drawCell(r, c, c == shownStep);
        markDirty();
      }
    }
  } else if (drag == D_FILTER) {
    filterV = constrain((float)(x - FIL_X0) / (FIL_X1 - FIL_X0), 0.0f, 1.0f);
    drawFilter();
  } else if (drag == D_SCRATCH && mode == M_MIXER) {
    discMove(x, y);
  } else if (drag == D_MECHO && mode == M_MIXER) {
    echoV = constrain((float)(x - ME_X0) / (ME_X1 - ME_X0), 0.0f, 1.0f);
    drawMixEcho();
  } else if (drag == D_MFILTER && mode == M_MIXER) {
    float v = constrain((float)(x - MW_X0) / (MW_X1 - MW_X0) * 2 - 1, -1.0f, 1.0f);
    if (fabsf(v) < 0.06f) v = 0;   // le milieu « accroche » : facile de revenir au neutre
    mixFilt = v;
    drawMixFilter();
  } else if (drag == D_MXFADE && mode == M_MIXER) {
    float v = constrain((float)(x - MX_X0) / (MX_X1 - MX_X0), 0.0f, 1.0f);
    if (fabsf(v - 0.5f) < 0.05f) v = 0.5f;
    xfade = v;
    drawMixXfade();
  } else if (drag == D_VOLUME && mode == M_SETTINGS) {
    volume = constrain((x - VOL_X0) * 100 / (VOL_X1 - VOL_X0), 0, 100);
    drawVolume();
  }
}

void loop() {
  static int shownStep = -1;
  uint32_t now = millis();

  // tête de lecture
  int s = playStep;
  if (mode == M_MAIN && s != shownStep) {
    if (shownStep >= 0) drawColumn(shownStep, false);
    if (s >= 0) drawColumn(s, true);
  }
  shownStep = s;

  // minuteries d'affichage
  if (mode == M_MAIN) {
    if (clearArmed && now - clearArmedAt > 2500) { clearArmed = false; drawClear(); }
    for (int i = 0; i < GRID_FX; i++)
      if (padHitUntil[i] && now > padHitUntil[i]) { padHitUntil[i] = 0; if (fxShown) drawPad(i, false); }
    if (labelFlash >= 0 && now > labelFlashUntil) { drawLabel(labelFlash); labelFlash = -1; }
  }
  if (doneSlot >= 0 && now > doneUntil) { doneSlot = -1; closePanel(); }
  if (nopeSlot >= 0 && now > nopeUntil) {
    int i = nopeSlot; nopeSlot = -1;
    if (mode == M_SONGS && i / PER_PAGE == songPage) drawSlot(i % PER_PAGE);
  }
  if (dirtyAt && now - dirtyAt > 1000) { dirtyAt = 0; saveState(); }
  if (mode == M_MIXER) mixerTick(now);

  serialTools();
  // Multitouch : chaque doigt a son propre geste (peindre, filtre, disque…).
  int ids[MAX_TOUCH], xs[MAX_TOUCH], ys[MAX_TOUCH];
  int n = touchFrame(ids, xs, ys);
  if (n < 0 && injLeft > 0) { injLeft--; n = 1; ids[0] = 99; xs[0] = injX; ys[0] = injY; }
  for (int k = 0; k < n; k++) fingerAt(ids[k], xs[k], ys[k], now, shownStep);
  for (auto &f : fingers)
    if (f.active && now - f.seen > RELEASE_MS) fingerUp(f);
  delay(5);
}
