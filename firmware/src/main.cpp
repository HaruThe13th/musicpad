// MusicPad matériel sur Freenove FNK0115Q (ESP32-S3, écran 5" tactile).
// Même grille que la version web : 16 pas x 9 lignes (5 notes en La mineur pentatonique,
// basse, clap, charleston, grosse caisse), trois ambiances (Robot, Disco, Espace),
// tempo de 80 à 140, lecture/arrêt et effacer.

#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <TAMC_GT911.h>
#include <ESP_I2S.h>
#include <Wire.h>
#include "synth.h"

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

// ---------- État ----------
#define COLS 16
#define BAR 64                      // barre de boutons en haut
#define CW (W / COLS)               // 50 px
#define CH ((H - BAR) / ROWS)       // 46 px
#define BPM_MIN 80
#define BPM_MAX 140
#define BPM_STEP 5

volatile uint8_t grid[ROWS][COLS];
volatile int playStep = -1;         // pas en cours, écrit par la tâche audio
volatile bool playing = true;
volatile int kit = KIT_ROBOT;
volatile int bpm = 120;

// File d'aperçus : l'interface demande « joue la ligne r », la tâche audio exécute.
// Un seul écrivain et un seul lecteur : pas besoin de verrou.
#define QLEN 16
volatile uint8_t qRows[QLEN];
volatile uint8_t qHead = 0, qTail = 0;
static void preview(int r) {
  uint8_t h = qHead, n = (h + 1) % QLEN;
  if (n == qTail) return;           // file pleine : on laisse tomber
  qRows[h] = r;
  qHead = n;
}

// ---------- Audio ----------
static void audioTask(void *) {
  static int16_t buf[256 * 2];
  uint32_t counter = 0;
  int step = -1;
  for (;;) {
    while (qTail != qHead) {
      int r = qRows[qTail];
      mixPlay(rowSample(r, kit), rowGain(r));
      qTail = (qTail + 1) % QLEN;
    }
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
      float s = tanhf(mixNext() * 0.9f);   // limiteur doux, à la place du compresseur web
      int16_t v = (int16_t)(s * 26000);
      buf[2 * i] = v; buf[2 * i + 1] = v;
    }
    i2s.write((uint8_t *)buf, sizeof(buf));   // bloque au rythme du DMA
  }
}

// ---------- Couleurs (celles de app.js) ----------
static uint16_t hex(uint32_t c) { return RGB565((c >> 16) & 255, (c >> 8) & 255, c & 255); }
static uint16_t mixc(uint32_t c, uint32_t bg, float a) {   // c posé sur bg avec l'opacité a
  int r = ((c >> 16) & 255) * a + ((bg >> 16) & 255) * (1 - a);
  int g = ((c >> 8) & 255) * a + ((bg >> 8) & 255) * (1 - a);
  int b = (c & 255) * a + (bg & 255) * (1 - a);
  return RGB565(r, g, b);
}
static const uint32_t BG = 0x14112a;
static const uint32_t ROW_HEX[ROWS] = {0xff3b6b, 0xff8a2b, 0xffd23f, 0x4ade80, 0x38bdf8,
                                       0xa78bfa, 0xf472b6, 0x67e8f9, 0xfb923c};
static const uint32_t KIT_HEX[KIT_COUNT] = {0x94a3b8, 0xc084fc, 0x38bdf8};
static const char *KIT_NAME[KIT_COUNT] = {"ROBOT", "DISCO", "ESPACE"};

// ---------- Grille ----------
static void drawCell(int r, int c, bool head) {
  uint16_t col;
  if (grid[r][c]) col = head ? RGB565_WHITE : hex(ROW_HEX[r]);
  else col = mixc(ROW_HEX[r], BG, head ? 0.35f : (c % 8 < 4 ? 0.17f : 0.11f));
  gfx->fillRoundRect(c * CW + 3, BAR + r * CH + 3, CW - 6, CH - 6, 8, col);
}
static void drawColumn(int c, bool head) { for (int r = 0; r < ROWS; r++) drawCell(r, c, head); }
static void drawGrid(int head) { for (int c = 0; c < COLS; c++) drawColumn(c, c == head); }

// ---------- Barre du haut ----------
// Zones tactiles (x0, x1) ; la barre fait toute la hauteur BAR.
#define B_PLAY_X 4
#define B_PLAY_W 88
#define B_KIT_X 104
#define B_KIT_W 112
#define B_MINUS_X 470
#define B_BPM_X 530
#define B_PLUS_X 610
#define B_TEMPO_W 56
#define B_CLEAR_X 688
#define B_CLEAR_W 108

static bool clearArmed = false;
static uint32_t clearArmedAt = 0;

static void label(int x, int w, const char *t, uint16_t col, int size = 2) {
  gfx->setTextSize(size);
  gfx->setTextColor(col);
  int tw = strlen(t) * 6 * size;
  gfx->setCursor(x + (w - tw) / 2, BAR / 2 - 4 * size);
  gfx->print(t);
}

static void drawPlay() {
  gfx->fillRoundRect(B_PLAY_X, 6, B_PLAY_W, BAR - 12, 10, hex(playing ? 0xef4444 : 0x22c55e));
  int cx = B_PLAY_X + B_PLAY_W / 2, cy = BAR / 2;
  if (playing) gfx->fillRect(cx - 12, cy - 12, 24, 24, RGB565_WHITE);          // carré = arrêter
  else gfx->fillTriangle(cx - 10, cy - 15, cx - 10, cy + 15, cx + 16, cy, RGB565_WHITE);  // lecture
}

static void drawKits() {
  for (int k = 0; k < KIT_COUNT; k++) {
    int x = B_KIT_X + k * (B_KIT_W + 8);
    bool on = k == kit;
    gfx->fillRoundRect(x, 6, B_KIT_W, BAR - 12, 10, on ? hex(KIT_HEX[k]) : mixc(KIT_HEX[k], BG, 0.25f));
    if (on) gfx->drawRoundRect(x, 6, B_KIT_W, BAR - 12, 10, RGB565_WHITE);
    label(x, B_KIT_W, KIT_NAME[k], on ? hex(BG) : hex(KIT_HEX[k]));
  }
}

static void drawTempo() {
  uint16_t btn = hex(0x334155);
  gfx->fillRoundRect(B_MINUS_X, 6, B_TEMPO_W, BAR - 12, 10, btn);
  label(B_MINUS_X, B_TEMPO_W, "-", RGB565_WHITE, 4);
  gfx->fillRoundRect(B_PLUS_X, 6, B_TEMPO_W, BAR - 12, 10, btn);
  label(B_PLUS_X, B_TEMPO_W, "+", RGB565_WHITE, 4);
  gfx->fillRect(B_BPM_X, 6, 76, BAR - 12, hex(BG));
  char t[8]; snprintf(t, sizeof t, "%d", bpm);
  label(B_BPM_X, 76, t, RGB565_WHITE, 3);
}

static void drawClear() {
  uint32_t c = clearArmed ? 0xfacc15 : 0x7f1d1d;
  gfx->fillRoundRect(B_CLEAR_X, 6, B_CLEAR_W, BAR - 12, 10, hex(c));
  label(B_CLEAR_X, B_CLEAR_W, clearArmed ? "ENCORE" : "EFFACE", clearArmed ? hex(BG) : RGB565_WHITE);
}

static void drawBar() { drawPlay(); drawKits(); drawTempo(); drawClear(); }

static bool in(int x, int x0, int w) { return x >= x0 - 4 && x < x0 + w + 4; }

// Appui dans la barre (au moment où le doigt se pose).
static void barTap(int x) {
  if (in(x, B_PLAY_X, B_PLAY_W)) { playing = !playing; drawPlay(); return; }
  for (int k = 0; k < KIT_COUNT; k++)
    if (in(x, B_KIT_X + k * (B_KIT_W + 8), B_KIT_W)) {
      kit = k; drawKits();
      preview(R_A4);                // on entend tout de suite la nouvelle ambiance
      return;
    }
  if (in(x, B_MINUS_X, B_TEMPO_W)) { bpm = max(BPM_MIN, bpm - BPM_STEP); drawTempo(); return; }
  if (in(x, B_PLUS_X, B_TEMPO_W)) { bpm = min(BPM_MAX, bpm + BPM_STEP); drawTempo(); return; }
  if (in(x, B_CLEAR_X, B_CLEAR_W)) {
    // Deux appuis pour effacer : un enfant qui frôle le bouton ne perd pas sa boucle.
    if (clearArmed) {
      for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) grid[r][c] = 0;
      clearArmed = false;
      drawGrid(playStep);
    } else {
      clearArmed = true; clearArmedAt = millis();
    }
    drawClear();
  }
}

// ---------- Tactile ----------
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

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.printf("MusicPad : flash %u Mo, PSRAM %u Ko\n",
                ESP.getFlashChipSize() >> 20, ESP.getPsramSize() >> 10);

  if (!gfx->begin()) { Serial.println("Écran : échec"); while (1) delay(1000); }
  pinMode(TFT_BL, OUTPUT); digitalWrite(TFT_BL, HIGH);
  gfx->fillScreen(hex(BG));
  label(0, W, "MusicPad...", RGB565_WHITE, 4);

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

  // Boucle de départ de la version web : grosse caisse et charleston.
  for (int c = 0; c < COLS; c += 4) grid[R_KICK][c] = 1;
  for (int c = 2; c < COLS; c += 4) grid[R_HAT][c] = 1;

  gfx->fillScreen(hex(BG));
  drawBar();
  drawGrid(-1);
  xTaskCreatePinnedToCore(audioTask, "audio", 4096, nullptr, 5, nullptr, 0);
}

void loop() {
  static int shownStep = -1;
  static bool down = false, onGrid = false;
  static uint32_t lastSeen = 0;

  int s = playStep;
  if (s != shownStep) {
    if (shownStep >= 0) drawColumn(shownStep, false);
    if (s >= 0) drawColumn(s, true);
    shownStep = s;
  }

  if (clearArmed && millis() - clearArmedAt > 2500) { clearArmed = false; drawClear(); }

  // Glisser = peindre : la première case touchée décide si l'on allume ou si l'on
  // éteint, puis chaque nouvelle case traversée prend le même état.
  static bool paintOn = true;
  static int lastR = -1, lastC = -1;
  int x, y;
  if (touchPoint(x, y)) {
    lastSeen = millis();
    int c = x / CW, r = (y - BAR) / CH;
    bool inGrid = y >= BAR && c >= 0 && c < COLS && r >= 0 && r < ROWS;
    if (!down) {
      down = true;
      onGrid = y >= BAR;
      lastR = lastC = -1;
      if (!onGrid) barTap(x);
      else if (inGrid) paintOn = !grid[r][c];
    }
    if (onGrid && inGrid && (r != lastR || c != lastC)) {
      lastR = r; lastC = c;
      if (grid[r][c] != paintOn) {
        grid[r][c] = paintOn;
        if (paintOn) preview(r);      // on entend la case tout de suite
        drawCell(r, c, c == shownStep);
      }
    }
  } else if (down && millis() - lastSeen > RELEASE_MS) {
    down = false;
  }
  delay(5);
}
