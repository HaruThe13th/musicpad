// Banque de sons et mélangeur de MusicPad, portés de sounds.js (version web).
// Les sons sont calculés une fois au démarrage dans la PSRAM, comme l'appli web
// les calcule au lancement ; ensuite le mélangeur ne fait que les relire.
#pragma once
#include <stdint.h>

#define SR 22050

enum Kit { KIT_ROBOT, KIT_DISCO, KIT_ESPACE, KIT_COUNT };

// Lignes de la grille, de haut en bas, comme ROWS dans app.js.
#define ROWS 9
enum Row { R_A4, R_G4, R_E4, R_D4, R_C4, R_BASS, R_CLAP, R_HAT, R_KICK };

struct Sample { int16_t *d; uint32_t n; };

void synthBuild();                       // calcule toute la banque (≈ 1 à 2 s)
const Sample &rowSample(int row, int kit);
float rowGain(int row);

#define FX_COUNT 11  // Laser, Robot, Fusée, Boum, Boing, Accord, Scratch, Sirène, Corne, Pièce, Foule
#define GRID_FX 8    // la grille n'affiche que les 8 premiers ; la table de mixage les a tous
const Sample &fxSample(int i);

// Mélangeur : appelé depuis la tâche audio uniquement.
void mixPlay(const Sample &s, float gain);
float mixNext();                         // un échantillon mono, avant limiteur
