// Image en flash : alpha 8 bits par pixel, couleurs RGB565 (nullptr pour un texte,
// dont la couleur est donnée au moment de le dessiner).
#pragma once
#include <stdint.h>

struct Img {
  uint16_t w, h;
  const uint8_t *a;
  const uint16_t *c;
};
