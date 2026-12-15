# MusicPad : les PCB (grille 9×16, faders, disque)

Deux cartes reliées à l'écran Freenove ESP32-S3 5" par son connecteur I2C (IO19 SDA / IO20 SCL).
La carte des contrôles se place **sous** la grille (implantation A), à la même largeur.

| Carte | Taille | Contenu |
|---|---|---|
| `pads/` | 322,8 × 219,5 mm | 144 touches MX hot-swap (pas 19,05 mm), 144 LED SK6812MINI-E, Raspberry Pi Pico, USB-C 5 V |
| `controles/` | 322,8 × 112 mm | 3 faders 60 mm (filtre, écho, volume), crossfader 45 mm, disque de scratch (AS5600 + capteur de doigt TTP223) |

Les deux cartes ont 2 couches, passent la DRC KiCad 9 sans erreur ni connexion manquante, et leur schéma passe l'ERC.

## Architecture

- **Pico (carte des pads)** : lit la grille, pilote les LED et les contrôles, et répond à l'écran en I2C esclave à l'adresse `0x42`.
  - GP0–GP8 : les 9 lignes (pull-down 10 k), une diode 1N4148W par touche.
  - GP10 / GP11 / GP12 : SER / CLK / LATCH des deux 74HC595 qui alimentent les 16 colonnes une par une.
  - GP14 : données LED, passées en 5 V par un 74AHCT1G125 et une 330 Ω. Les LED sont chaînées en serpentin, ligne par ligne.
  - GP16 / GP17 : I2C0 esclave vers l'écran (J2).
  - GP18 / GP19 : I2C1 maître vers la carte des contrôles (J3, pull-up 4,7 k).
  - GP20 : doigt posé sur le disque (sortie du TTP223).
- **Contrôles** : ADS1115 (`0x48`) lit les 4 faders (AIN0 filtre, AIN1 écho, AIN2 volume, AIN3 crossfader). L'AS5600 (`0x36`) lit l'angle de l'aimant collé sous le plateau. Le TTP223 détecte le doigt par une pastille métallique sur le plateau (J2).
- **Alimentation** : USB-C 5 V (bloc 5 V 2 A ou batterie), diode SS14 vers le Pico. J4 peut alimenter l'écran depuis la même prise. 144 LED à fond tireraient 8 A : le firmware doit **plafonner la luminosité à environ 1,5 A**.

## Connecteurs (JST PH 2 mm)

| Repère | Broches |
|---|---|
| Pads J2 → écran | 1 GND, 2 non reliée (3,3 V écran), 3 SDA, 4 SCL |
| Pads J3 → contrôles J1 | 1 3V3, 2 GND, 3 SDA, 4 SCL, 5 DOIGT |
| Pads J4 → écran 5 V | 1 +5 V, 2 GND |
| Contrôles J2 → plateau | 1 pastille tactile, 2 GND |

## Commander chez JLCPCB

Les fichiers sont dans `fabrication/pads/` et `fabrication/controles/` :

- `*-gerbers.zip` : à déposer tel quel (2 couches, 1,6 mm).
- `*-bom-jlcpcb.csv` et `*-cpl-jlcpcb.csv` : nomenclature et positions pour l'assemblage. Sur la carte des pads, l'assemblage se fait **au dos** (« Bottom side »). Sur les contrôles, au dessus.
- `*-schema.pdf` et `*-3d-top.png` / `*-3d-bottom.png` : pour relire.

À souder soi-même : le Pico, les connecteurs JST, les 4 faders Bourns (PTA6043-2015DPB103 ×3, PTA4543-2015DPB103 ×1) et les 144 switchs MX (enfichés dans les supports hot-swap).

### À vérifier avant de payer

1. **Supports hot-swap** (C2803348, Kailh CPG151101S11) : souvent en rupture chez LCSC. Sinon, les retirer de la BOM et les souder à la main (gros pastilles, facile), en les achetant à part.
2. **Orientation des SK6812MINI-E** dans l'aperçu JLCPCB : la broche 1 (VDD) doit tomber sur la pastille marquée. Corriger la rotation dans l'aperçu si besoin.
3. **USB-C** : empreinte GCT USB4125 (C3151650). Vérifier le stock ; un autre modèle 6 broches demande la même empreinte.
4. **Brochage du connecteur I2C de l'écran Freenove** à confirmer sur la carte avant de sertir le câble.
5. **Disque** : écart aimant / AS5600 entre 0,5 et 3 mm (aimant diamétral 6×2,5 mm), plateau sur roulement 608.

## Regénérer

Les cartes sont produites par des scripts Python (KiCad 9 et Freerouting) dans `gen/` :

```sh
cd pcb/gen
python3 pads.py sch && /usr/bin/python3.12 pads.py pcb            # --route relance Freerouting sur la bande du haut
python3 controles.py sch && /usr/bin/python3.12 controles.py pcb --route
sh drc.sh ../pads/musicpad-pads.kicad_pcb                         # DRC + parité schéma
/usr/bin/python3.12 fab.py                                        # Gerbers, BOM, positions, PDF, rendus
```

## Licences des empreintes

- `SW_MX_HS_CPG151101S11_1u` : marbastlib (CERN-OHL-P).
- `SK6812-MINI-E` : bibliothèque Keebio (MIT).
- Le reste vient des bibliothèques officielles de KiCad.
