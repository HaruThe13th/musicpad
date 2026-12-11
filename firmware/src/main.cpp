// MusicPad matériel : premier test de la carte Freenove FNK0115Q.
// Grille 16 pas x 8 lignes : 6 notes (La mineur pentatonique) + caisse claire + grosse caisse.
// Toucher une case l'allume ou l'éteint ; la boucle tourne en continu.
// Écran, tactile et son sont éprouvés d'un coup.

#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <TAMC_GT911.h>
#include <ESP_I2S.h>
#include <Wire.h>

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

// ---------- Grille ----------
#define COLS 16
#define ROWS 8
#define TOP 40
#define CW (W / COLS)              // 50 px
#define CH ((H - TOP) / ROWS)      // 55 px

volatile uint8_t grid[ROWS][COLS];
volatile int playStep = -1;         // pas en cours, écrit par la tâche audio

// Couleurs par ligne, du grave (bas) à l'aigu (haut), proches de l'appli web.
static const uint16_t rowColor[ROWS] = {
    RGB565(255, 80, 80),  RGB565(255, 160, 60), RGB565(250, 220, 60),
    RGB565(90, 220, 110), RGB565(60, 190, 240), RGB565(150, 110, 255),
    RGB565(230, 230, 230), RGB565(255, 90, 200)};
static const uint16_t OFF = RGB565(30, 30, 45);
static const uint16_t OFF_PLAY = RGB565(70, 70, 95);

// ---------- Synthé ----------
#define SR 22050
#define BPM 110
static const float NOTE[6] = {880.0f, 783.99f, 659.26f, 587.33f, 523.25f, 440.0f}; // La5 Sol5 Mi5 Ré5 Do5 La4
static const uint32_t SAMPLES_PER_STEP = (uint32_t)(SR * 60.0f / BPM / 4); // doubles croches

struct Voice { float phase, freq, env, decay; bool on; };
Voice voices[ROWS];
uint32_t noiseSeed = 12345;

static inline float noise() {
  noiseSeed = noiseSeed * 1664525u + 1013904223u;
  return (int32_t)noiseSeed / 2147483648.0f;
}

static void trigger(int row) {
  Voice &v = voices[row];
  v.phase = 0; v.env = 1; v.on = true;
  if (row < 6) { v.freq = NOTE[row]; v.decay = 0.99975f; }   // ~0,2 s
  else if (row == 6) { v.decay = 0.9993f; }                  // caisse claire
  else { v.freq = 150; v.decay = 0.9997f; }                  // grosse caisse
}

static float render() {
  float out = 0;
  for (int r = 0; r < ROWS; r++) {
    Voice &v = voices[r];
    if (!v.on) continue;
    float s;
    if (r < 6) {
      // triangle douce
      s = 4.0f * fabsf(v.phase - 0.5f) - 1.0f;
      v.phase += v.freq / SR; if (v.phase >= 1) v.phase -= 1;
      s *= 0.28f;
    } else if (r == 6) {
      s = noise() * 0.35f;
    } else {
      s = sinf(v.phase * 2 * PI) * 0.8f;
      v.phase += v.freq / SR; if (v.phase >= 1) v.phase -= 1;
      v.freq = 45 + (v.freq - 45) * 0.9993f;   // glissé 150 -> 45 Hz
    }
    out += s * v.env;
    v.env *= v.decay;
    if (v.env < 0.001f) v.on = false;
  }
  return out;
}

static void audioTask(void *) {
  static int16_t buf[256 * 2];
  uint32_t counter = 0;
  int step = -1;
  for (;;) {
    for (int i = 0; i < 256; i++) {
      if (counter == 0) {
        step = (step + 1) % COLS;
        playStep = step;
        for (int r = 0; r < ROWS; r++) if (grid[r][step]) trigger(r);
      }
      if (++counter >= SAMPLES_PER_STEP) counter = 0;
      float s = render();
      if (s > 1) s = 1; else if (s < -1) s = -1;
      int16_t v = (int16_t)(s * 20000);
      buf[2 * i] = v; buf[2 * i + 1] = v;
    }
    i2s.write((uint8_t *)buf, sizeof(buf));   // bloque au rythme du DMA
  }
}

// ---------- Affichage ----------
static void drawCell(int r, int c, bool playing) {
  uint16_t col = grid[r][c] ? rowColor[r] : (playing ? OFF_PLAY : OFF);
  if (grid[r][c] && playing) col = RGB565_WHITE;
  gfx->fillRoundRect(c * CW + 3, TOP + r * CH + 3, CW - 6, CH - 6, 8, col);
}

static void drawColumn(int c, bool playing) {
  for (int r = 0; r < ROWS; r++) drawCell(r, c, playing);
}

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.printf("MusicPad : flash %u Mo, PSRAM %u Ko\n",
                ESP.getFlashChipSize() >> 20, ESP.getPsramSize() >> 10);

  if (!gfx->begin()) { Serial.println("Écran : échec"); while (1) delay(1000); }
  pinMode(TFT_BL, OUTPUT); digitalWrite(TFT_BL, HIGH);
  gfx->fillScreen(RGB565_BLACK);
  gfx->setTextColor(RGB565_WHITE); gfx->setTextSize(3);
  gfx->setCursor(10, 8); gfx->print("MusicPad");

  // Tactile AVANT l'I2S : le reset du GT911 a besoin d'IO18, qui devient ensuite LRCLK.
  Wire.setBufferSize(256);  // le GT911 lit 185 octets de config ; le tampon par défaut (128) ne suffit pas
  tp.begin(GT911_ADDR1);
  tp.setRotation(ROTATION_INVERTED);

  i2s.setPins(I2S_BCLK, I2S_LRCLK, I2S_DOUT);
  if (!i2s.begin(I2S_MODE_STD, SR, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO))
    Serial.println("I2S : échec");

  // Petite boucle de départ pour entendre quelque chose tout de suite.
  for (int c = 0; c < COLS; c += 4) grid[7][c] = 1;
  for (int c = 4; c < COLS; c += 8) grid[6][c] = 1;

  for (int c = 0; c < COLS; c++) drawColumn(c, false);
  xTaskCreatePinnedToCore(audioTask, "audio", 4096, nullptr, 5, nullptr, 0);
}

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

void loop() {
  static int shownStep = -1;
  static bool down = false;
  static uint32_t lastSeen = 0;

  int s = playStep;
  if (s != shownStep) {
    if (shownStep >= 0) drawColumn(shownStep, false);
    drawColumn(s, true);
    shownStep = s;
  }

  // Glisser = peindre : la première case touchée décide si l'on allume ou si l'on
  // éteint, puis chaque nouvelle case traversée prend le même état.
  static bool paintOn = true;
  static int lastR = -1, lastC = -1;
  int x, y;
  if (touchPoint(x, y)) {
    lastSeen = millis();
    int c = x / CW, r = (y - TOP) / CH;
    bool inGrid = y >= TOP && c >= 0 && c < COLS && r >= 0 && r < ROWS;
    if (!down) {
      down = true;
      lastR = lastC = -1;
      if (inGrid) paintOn = !grid[r][c];
    }
    if (inGrid && (r != lastR || c != lastC)) {
      lastR = r; lastC = c;
      if (grid[r][c] != paintOn) {
        grid[r][c] = paintOn;
        if (paintOn) trigger(r);      // on entend la case tout de suite
        drawCell(r, c, c == shownStep);
      }
    }
  } else if (down && millis() - lastSeen > RELEASE_MS) {
    down = false;
  }
  delay(5);
}
