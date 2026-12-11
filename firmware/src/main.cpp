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
  uint8_t s[2] = {(uint8_t)volume, (uint8_t)fxShown};
  prefs.putBytes("set", s, 2);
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
  uint8_t st[2];
  if (prefs.isKey("set") && prefs.getBytes("set", st, 2) == 2) { volume = min<int>(st[0], 100); fxShown = st[1]; }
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
  float fCur = 20000, qCur = 0.7f;
  for (;;) {
    while (qTail != qHead) {
      int it = qItems[qTail];
      if (it >= Q_FX) mixPlay(fxSample(it - Q_FX), 0.6f);
      else mixPlay(rowSample(it, kit), rowGain(it));
      qTail = (qTail + 1) % QLEN;
    }
    float v = filterV;
    float fT = 150 * powf(20000.0f / 150, v), qT = v > 0.97f ? 0.7f : 7;
    fCur += (fT - fCur) * 0.32f;       // constante de temps 30 ms pour des blocs de 11,6 ms
    qCur += (qT - qCur) * 0.2f;        // 50 ms
    {
      float f = fminf(fCur, SR * 0.45f), w = 2 * PI * f / SR, c = cosf(w);
      float al = sinf(w) / (2 * powf(10, qCur / 20)), a0 = 1 + al;
      b0 = (1 - c) / 2 / a0; b1 = (1 - c) / a0; b2 = b0; a1 = -2 * c / a0; a2 = (1 - al) / a0;
    }
    float master = volume / 100.0f * 0.9f;
    uint32_t perStep = (uint32_t)(SR * 60.0f / bpm / 4);   // doubles croches
    for (int i = 0; i < 256; i++) {
      if (!playing) { step = -1; counter = 0; playStep = -1; }
      else if (counter == 0) {
        step = (step + 1) % COLS;
        playStep = step;
        for (int r = 0; r < ROWS; r++)
          if (grid[r][step]) mixPlay(rowSample(r, kit), rowGain(r));
      }
      if (playing && ++counter >= perStep) counter = 0;
      float x = mixNext() * master;
      float y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
      x2 = x1; x1 = x; y2 = y1; y1 = y;
      int16_t o = (int16_t)(tanhf(y) * 26000);   // limiteur doux, à la place du compresseur web
      buf[2 * i] = o; buf[2 * i + 1] = o;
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
                                          0x4ade80, 0xf472b6, 0xa78bfa, 0xef4444};
static const Img *const FX_EMOJI[FX_COUNT] = {&E_FX_LASER, &E_FX_ROBOT, &E_FX_ROCKET, &E_FX_BOOM,
                                              &E_FX_BOING, &E_FX_CHORD, &E_FX_SCRATCH, &E_FX_SIREN};
static const Img *const FX_TEXT[FX_COUNT] = {&T_FX_LASER, &T_FX_ROBOT, &T_FX_ROCKET, &T_FX_BOOM,
                                             &T_FX_BOING, &T_FX_CHORD, &T_FX_SCRATCH, &T_FX_SIREN};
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

// ============================================================================
// Écran principal : géométrie
// ============================================================================
#define BAR_H 56
#define BY 6
#define BH 44
#define LBL_W 48
#define CW 47                         // 48 + 16 x 47 = 800
#define FOOT_H 72
static int gridH() { return H - BAR_H - (fxShown ? FOOT_H : 0); }
static int CH() { return gridH() / ROWS; }
#define FOOT_Y (H - FOOT_H)

// Barre du haut : position x et largeur de chaque bouton
enum { B_PLAY, B_KIT0, B_KIT1, B_KIT2, B_SLOWER, B_BPM, B_FASTER, B_SAVE, B_LOAD, B_SURPRISE,
       B_CLEAR, B_SETTINGS, B_COUNT };
static const int BX[B_COUNT] = {6, 82, 182, 282, 386, 432, 484, 540, 590, 640, 690, 740};
static const int BW[B_COUNT] = {70, 96, 96, 96, 44, 50, 44, 46, 46, 46, 46, 46};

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
static void drawBar() {
  gfx->fillRect(0, 0, W, BAR_H, hex(PANEL));
  drawPlay(); drawKits(); drawTempo();
  drawIconButton(B_SAVE, E_SAVE); drawIconButton(B_LOAD, E_LOAD); drawIconButton(B_SURPRISE, E_DICE);
  drawClear(); drawIconButton(B_SETTINGS, E_GEAR);
}

// Grille : même rendu que .cell / .cell.on / .cell.ph de style.css
static void drawCell(int r, int c, bool head) {
  int ch = CH();
  int x = LBL_W + c * CW + 2, y = BAR_H + r * ch + 2, w = CW - 4, h = ch - 4;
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
  int x = 2, y = BAR_H + r * ch + 2, w = LBL_W - 4, h = ch - 4;
  uint32_t fill = flash ? ROW_HEX[r] : mix32(ROW_HEX[r], BG, 0.165f);
  gfx->fillRoundRect(x, y, w, h, 10, hex(fill));
  blitC(*ROW_EMOJI[r], x + w / 2, y + h / 2, fill);
}
static void drawColumn(int c, bool head) { for (int r = 0; r < ROWS; r++) drawCell(r, c, head); }
static void drawGrid() {
  gfx->fillRect(0, BAR_H, W, gridH(), hex(BG));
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
static void drawFilter() {
  int cy = FOOT_Y + FOOT_H / 2;
  gfx->fillRect(FIL_X0 - 22, FOOT_Y + 4, FIL_X1 - FIL_X0 + 44, FOOT_H - 8, hex(PANEL));
  gfx->fillRoundRect(FIL_X0, cy - 4, FIL_X1 - FIL_X0, 8, 4, hex(LINE));
  gfx->fillRoundRect(FIL_X0, cy - 4, filterX() - FIL_X0, 8, 4, hex(0x38bdf8));
  gfx->fillCircle(filterX(), cy, 18, hex(0x38bdf8));
}
static void drawFooter() {
  if (!fxShown) return;
  gfx->fillRect(0, FOOT_Y, W, FOOT_H, hex(PANEL));
  for (int i = 0; i < FX_COUNT; i++) drawPad(i, false);
  blitC(E_WAVE, FIL_ICON_X, FOOT_Y + FOOT_H / 2, PANEL);
  drawFilter();
}
static void drawMain() { drawBar(); drawGrid(); drawFooter(); }

// ============================================================================
// Fenêtres : mes morceaux, « Es-tu sûr ? », paramètres
// ============================================================================
enum Mode { M_MAIN, M_SONGS, M_CONFIRM, M_SETTINGS };
Mode mode = M_MAIN;
bool songSave = true;     // fenêtre « Enregistrer » ou « Charger »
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
static void drawThumb(int x, int y, int w, int h, const Song *s, float fade = 1) {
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
  drawPanelBox(songSave ? 0x16a34a : 0x2563eb, songSave ? E_SAVE_T : E_LOAD_T,
               songSave ? T_SAVE_TITLE : T_LOAD_TITLE);
  drawPages();
  for (int k = 0; k < PER_PAGE; k++) drawSlot(k);
}
static void openSongs(bool save) {
  songSave = save;
  if (currentSlot >= 0) songPage = currentSlot / PER_PAGE;
  else if (save) {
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
  drawThumb(cx - 30 - 200, thY, 200, 112, from);
  drawThumb(cx + 30, thY, 200, 112, to);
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

// Paramètres
#define ST_ROW1 (BOX_Y + 90)
#define ST_ROW2 (BOX_Y + 200)
#define CH_X (BOX_X + BOX_W - 16 - 2 * 110 - 6)
#define VOL_X0 (BOX_X + BOX_W - 16 - 240)
#define VOL_X1 (BOX_X + BOX_W - 16 - 16)
static void drawVolume() {
  int cy = ST_ROW2 + 26;
  gfx->fillRect(VOL_X0 - 22, ST_ROW2, VOL_X1 - VOL_X0 + 44, 52, hex(PANEL));
  int x = VOL_X0 + (int)(volume / 100 * (VOL_X1 - VOL_X0));
  gfx->fillRoundRect(VOL_X0, cy - 4, VOL_X1 - VOL_X0, 8, 4, hex(LINE));
  gfx->fillRoundRect(VOL_X0, cy - 4, x - VOL_X0, 8, 4, hex(PURPLE));
  gfx->fillCircle(x, cy, 18, hex(PURPLE));
}
static void drawChoice() {
  for (int k = 0; k < 2; k++) {
    bool on = (k == 1) == fxShown;
    int x = CH_X + k * 116;
    uint32_t fill = on ? PURPLE : BTN;
    button(x, ST_ROW1 + 4, 110, 52, 14, fill, on ? PURPLE_L : LINE);
    blitC(k ? T_SHOW : T_HIDE, x + 55, ST_ROW1 + 30, fill);
  }
}
static void drawSettings() {
  drawPanelBox(BTN, E_GEAR_T, T_SETTINGS);
  int lx = BOX_X + 24;
  blit(E_FX_SET, lx, ST_ROW1 + 6, PANEL);
  blit(T_SET_FX, lx + E_FX_SET.w + 8, ST_ROW1 + 4, PANEL);
  blit(T_SET_FX_HELP, lx, ST_ROW1 + 40, PANEL, MUTED);
  drawChoice();
  gfx->drawFastHLine(BOX_X + 16, ST_ROW1 + 86, BOX_W - 32, hex(LINE));
  blit(E_VOLUME, lx, ST_ROW2 + 14, PANEL);
  blit(T_VOLUME, lx + E_VOLUME.w + 8, ST_ROW2 + 12, PANEL);
  drawVolume();
  gfx->drawFastHLine(BOX_X + 16, ST_ROW2 + 70, BOX_W - 32, hex(LINE));
  int n = 0;
  for (auto &s : songs) n += s.used;
  char t[4]; snprintf(t, sizeof t, "%d", n);
  const Img &tx = n > 1 ? T_SONGS_N : T_SONG_1;
  int w = numWidth(D15, t);
  drawNum(D15, t, lx + w / 2, ST_ROW2 + 100, PANEL, 0x93c5fd);
  blit(tx, lx + w + 6, ST_ROW2 + 100 - tx.h / 2, PANEL, 0x93c5fd);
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
    case B_PLAY: playing = !playing; drawPlay(); break;
    case B_KIT0: case B_KIT1: case B_KIT2:
      kit = b - B_KIT0; drawKits(); markDirty();
      queueSound(R_A4);              // on entend tout de suite la nouvelle ambiance
      break;
    case B_SLOWER: setBpm(bpm - BPM_STEP); drawTempo(); break;
    case B_FASTER: setBpm(bpm + BPM_STEP); drawTempo(); break;
    case B_SAVE: openSongs(true); break;
    case B_LOAD: openSongs(false); break;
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
  }
}

static void fxTap(int x) {
  if (x >= PAD_X && x < PAD_X + FX_COUNT * (PAD_W + PAD_GAP)) {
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
// Renvoie true si une nouvelle trame avec au moins un doigt est arrivée.
static bool touchPoint(int &x, int &y) {
  uint8_t st = gtRead8(0x814E);
  if (!(st & 0x80)) return false;           // pas de nouvelle trame : on ne conclut rien
  uint8_t n = st & 0x0F;
  if (n > 0) {
    Wire.beginTransmission(GT911_ADDR1);
    Wire.write(0x81); Wire.write(0x50);
    Wire.endTransmission();
    Wire.requestFrom((uint8_t)GT911_ADDR1, (uint8_t)4);
    uint8_t d[4] = {0};
    for (int i = 0; i < 4 && Wire.available(); i++) d[i] = Wire.read();
    x = d[0] | (d[1] << 8);
    y = d[2] | (d[3] << 8);
  }
  Wire.beginTransmission(GT911_ADDR1);      // acquitter la trame
  Wire.write(0x81); Wire.write(0x4E); Wire.write(0);
  Wire.endTransmission();
  return n > 0;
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
enum Drag { D_NONE, D_PAINT, D_FILTER, D_VOLUME };

static Drag pressMain(int x, int y) {
  if (y < BAR_H) { barTap(x); return D_NONE; }
  if (clearArmed) { clearArmed = false; drawClear(); }
  if (fxShown && y >= FOOT_Y) {
    if (x >= FIL_ICON_X - 20) return D_FILTER;
    fxTap(x);
    return D_NONE;
  }
  if (x < LBL_W) {           // étiquette de ligne : on l'entend
    int r = (y - BAR_H) / CH();
    if (r >= 0 && r < ROWS) {
      queueSound(r);
      drawLabel(r, true); labelFlash = r; labelFlashUntil = millis() + 150;
    }
    return D_NONE;
  }
  return D_PAINT;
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
  if (y >= ST_ROW1 && y < ST_ROW1 + 60 && x >= CH_X) {
    bool show = x >= CH_X + 113;
    if (show != fxShown) { fxShown = show; saveSettings(); drawChoice(); }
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
  pinMode(TFT_BL, OUTPUT); digitalWrite(TFT_BL, HIGH);
  gfx->fillScreen(hex(BG));
  blitC(E_KIT_ROBOT, W / 2, H / 2, BG);

  uint32_t t0 = millis();
  synthBuild();
  Serial.printf("Sons calculés en %lu ms, PSRAM libre %u Ko\n",
                millis() - t0, ESP.getFreePsram() >> 10);

  // Tactile AVANT l'I2S : le reset du GT911 a besoin d'IO18, qui devient ensuite LRCLK.
  Wire.setBufferSize(256);  // le GT911 lit 185 octets de config ; le tampon par défaut (128) ne suffit pas
  tp.begin(GT911_ADDR1);

  i2s.setPins(I2S_BCLK, I2S_LRCLK, I2S_DOUT);
  if (!i2s.begin(I2S_MODE_STD, SR, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO))
    Serial.println("I2S : échec");

  drawMain();
  xTaskCreatePinnedToCore(audioTask, "audio", 4096, nullptr, 5, nullptr, 0);
}

void loop() {
  static int shownStep = -1;
  static bool down = false;
  static Drag drag = D_NONE;
  static uint32_t lastSeen = 0;
  static bool paintOn = true;
  static int lastR = -1, lastC = -1;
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
    for (int i = 0; i < FX_COUNT; i++)
      if (padHitUntil[i] && now > padHitUntil[i]) { padHitUntil[i] = 0; if (fxShown) drawPad(i, false); }
    if (labelFlash >= 0 && now > labelFlashUntil) { drawLabel(labelFlash); labelFlash = -1; }
  }
  if (doneSlot >= 0 && now > doneUntil) { doneSlot = -1; closePanel(); }
  if (nopeSlot >= 0 && now > nopeUntil) {
    int i = nopeSlot; nopeSlot = -1;
    if (mode == M_SONGS && i / PER_PAGE == songPage) drawSlot(i % PER_PAGE);
  }
  if (dirtyAt && now - dirtyAt > 1000) { dirtyAt = 0; saveState(); }

  serialTools();
  int x, y;
  bool touched = touchPoint(x, y);
  if (!touched && injLeft > 0) { injLeft--; x = injX; y = injY; touched = true; }
  if (touched) {
    lastSeen = now;
    if (!down) {
      down = true;
      lastR = lastC = -1;
      drag = mode == M_MAIN ? pressMain(x, y) : pressPanel(x, y);
      if (drag == D_PAINT) {
        int c = (x - LBL_W) / CW, r = (y - BAR_H) / CH();
        if (r < ROWS && c < COLS) paintOn = !grid[r][c];
      }
    }
    if (drag == D_PAINT && mode == M_MAIN) {
      // Glisser = peindre : la première case touchée décide si l'on allume ou si l'on
      // éteint, puis chaque nouvelle case traversée prend le même état.
      int c = (x - LBL_W) / CW, r = (y - BAR_H) / CH();
      if (x >= LBL_W && y >= BAR_H && r < ROWS && c < COLS && (r != lastR || c != lastC)) {
        lastR = r; lastC = c;
        if (grid[r][c] != paintOn) {
          grid[r][c] = paintOn;
          if (paintOn) queueSound(r);   // on entend la case tout de suite
          drawCell(r, c, c == shownStep);
          markDirty();
        }
      }
    } else if (drag == D_FILTER) {
      filterV = constrain((float)(x - FIL_X0) / (FIL_X1 - FIL_X0), 0.0f, 1.0f);
      drawFilter();
    } else if (drag == D_VOLUME && mode == M_SETTINGS) {
      volume = constrain((x - VOL_X0) * 100 / (VOL_X1 - VOL_X0), 0, 100);
      drawVolume();
    }
  } else if (down && now - lastSeen > RELEASE_MS) {
    down = false;
    if (drag == D_VOLUME) saveSettings();
    drag = D_NONE;
  }
  delay(5);
}
