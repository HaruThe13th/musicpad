# Coque MusicPad (carte Freenove ESP32-S3 5", FNK0115Q)

Coque en deux pièces vissées, pensée pour un enfant : parois de 3 mm, façade qui recouvre le bord du verre, aucun clip à casser. Batterie interne rechargeable par USB-C, interrupteur à bascule, haut-parleur dans le fond, USB-C de la carte accessible pour le programmer.

Hors-tout : **144 x 90 x 41 mm** (plus les pieds caoutchouc).

| Fichier | Rôle |
|---|---|
| `coque.py` | modèle paramétrique FreeCAD, toutes les cotes en tête de fichier |
| `out/gabarit.stl` | plaque de 1,2 mm pour vérifier les cotes de la carte (~15 min) |
| `out/bac.stl` | bac arrière (fond en bas sur le plateau) |
| `out/facade.stl` | façade (déjà retournée, face avant sur le plateau) |
| `out/coque.step` | les deux pièces assemblées, pour FreeCAD |

Régénérer après une modification :

```bash
freecad.cmd coque/coque.py
```

Le script contrôle l'assemblage (carte, verre, piles, haut-parleur, chargeur, interrupteur) et affiche `assemblage : OK, aucune interférence` ou la liste des conflits.

## 1. Mesurer d'abord (les cotes sont estimées)

Freenove ne publie pas de plan coté de la carte, et la page MakerWorld ne donne pas les cotes en texte. Les valeurs de `coque.py` marquées « À MESURER » viennent de la photo officielle, mise à l'échelle sur la dalle 5" standard (verre 120,7 x 75,8 mm, zone active 108 x 64,8 mm). Elles peuvent être fausses de 1 à 2 mm.

1. Imprimer `out/gabarit.stl` et poser la carte dessus, écran vers le bas.
2. Vérifier : les 4 trous tombent en face de ceux de la carte, la fenêtre encadre exactement les pixels allumés, l'encoche est en face de l'USB-C, le relief suit le bord du circuit.
3. Au pied à coulisse, mesurer et corriger dans `coque.py` :
   - `PCB_W`, `PCB_H` : largeur et hauteur du circuit ;
   - `HOLE_DX`, `HOLE_DY` : entraxe des trous (bord à bord des trous + un diamètre) ;
   - `GLASS_H_ABOVE_PCB` : du dessus du circuit au dessus du verre ;
   - `ACT_*` : distance des pixels allumés à chaque bord du circuit ;
   - `USB_Y_FROM_TOP` et `USB_Z_BELOW_PCB` : position de la prise USB-C ;
   - `UNDER_PCB_CLEAR` : hauteur du plus haut composant sous la carte, + 1 mm ;
   - `BAT_W`, `BAT_D`, `BAT_H` : le support de piles réellement acheté.

## 2. Ce qu'il faut acheter

La carte n'a ni connecteur de batterie ni chargeur : son schéma montre une alimentation 5 V par l'USB-C seulement. Il faut donc un module « power bank » qui charge la pile et sort du 5 V.

| Qté | Pièce | Remarque |
|---|---|---|
| 2 | Accus **18650 protégés**, 3000 à 3500 mAh, même modèle et même lot | Samsung 35E, LG MJ1, Molicel P28A… chez un vendeur spécialisé. Fuir les « 9900 mAh ». |
| 1 | Support **2 x 18650 câblé en parallèle** (1S2P) | La plupart des supports 2 places sont en série (7,4 V) : à recâbler, ou prendre deux supports 1 place. |
| 1 | Module de charge/boost **IP5310 USB-C, 5 V 3,1 A** (~26 x 20 mm) | Charge par son USB-C, sort du 5 V sur deux pastilles. |
| 1 | Interrupteur à bascule **KCD11** (découpe 13 x 19 mm) | |
| 1 | Câble **JST PH 2,0 mm, 4 broches** | Pour la prise P1 « UART0 » de la carte (GND, RX, TX, 5V) : vérifier le pas sur la carte. |
| 4 | Vis **M3 x 35** tête cylindrique (DIN 912) | Vissées directement dans le plastique de la façade. |
| 4 | Pieds caoutchouc autocollants, 3 mm ou plus | Le son sort par le fond. |
| | Fil 0,5 mm² (22 AWG), gaine thermo, ruban mousse double face | |

Autonomie attendue : environ 5 h avec deux accus de 3000 mAh, en supposant que la carte consomme 3 à 4 W écran allumé. Ce n'est pas mesuré.

## 3. Câblage

```
accus (+) ──── B+  module IP5310  5V OUT ── interrupteur ── P1 broche 5V
accus (−) ──── B−                 GND ────────────────────── P1 broche GND
haut-parleur ── prise P7 « Speak »
```

- L'interrupteur coupe la sortie 5 V : la charge marche même éteint.
- Sur le schéma, une diode Schottky (D1, B5819W) sépare le VBUS de l'USB-C de la carte du +5 V : brancher la carte à l'ordinateur pendant qu'elle tourne sur batterie ne renvoie pas la batterie vers le PC. À confirmer au multimètre avant le premier essai.
- Mettre les deux accus au même niveau de charge avant de les mettre en parallèle.

## 4. Impression

- PETG de préférence (plus solide aux chocs et à la chaleur des accus que le PLA), sinon PLA+.
- Couche 0,2 mm, 4 parois, 20 % de remplissage gyroïde, aucun support.
- Bac : fond sur le plateau. Façade : face avant sur le plateau (fichier déjà orienté).

## 5. Montage

1. Coller le support de piles, le module de charge (USB-C dans l'ouverture droite) et le haut-parleur (sur la grille) au double face ou à la colle chaude, dans leurs bordures.
2. Monter l'interrupteur dans la paroi droite, câbler.
3. Brancher le haut-parleur et le câble P1, poser la carte sur les 4 colonnes.
4. Poser la façade, retourner, visser les 4 vis M3 x 35 par le dessous sans forcer.
