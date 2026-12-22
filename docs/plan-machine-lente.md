# Plan : faire tourner MusicPad sur une machine très lente

_Rédigé le 2026-12-06. Machine cible : Celeron N3050 (2 cœurs, 2015), 1,7 Go de RAM, disque 5400 tr/min, Lubuntu 26.04, fenêtre-app Qt WebEngine (`musicpad-qt.py`)._

## Suivi (2026-12-22)

- **Phase 1 : codée** le 2026-12-08 (⚙️ « Version légère » Auto / Oui / Non, ou `?leger=1` dans l'adresse), sur `main`. Aucune mesure avant/après n'est enregistrée ici.
- **Phases 0, 2, 3 et 4 : pas faites.** À reprendre seulement si le jeu rame encore sur le laptop.

## Ce qui a été mesuré (2026-12-06, système déjà allégé)

Une boucle tournait, en plein écran, avec un échantillon `top` de 5 s :

| Processus | CPU | RAM |
|---|---|---|
| `QtWebEngineProcess --type=renderer` (page, CSS, JS) | 52 % | 323 Mo |
| `python3 musicpad-qt.py` (fenêtre Qt Quick, composition) | 47 % | 257 Mo |
| processeur inoccupé | **6 %** | 790 Mo disponibles |

La mémoire tient. Le goulot est le processeur : le jeu prend à lui seul l'équivalent d'un cœur sur deux.

## Objectif chiffré

On mesure dans le même scénario : boucle de démo, plein écran, 120 BPM, pendant 30 s. Le jeu est jugé fluide quand :

- **CPU** : MusicPad prend **≤ 50 %** du total, soit un cœur, en additionnant tous ses processus ;
- **image** : **≥ 30 images/s** pendant la lecture ;
- **son** : aucun craquement ;
- **tactile** : un appui sur une case s'allume en moins de 100 ms à l'œil.

## Raison n°1 d'échec possible

La moitié du coût est peut-être dans la **fenêtre elle-même** et pas dans le CSS. Les 47 % de `python3` correspondent à la composition Qt Quick + Chromium, peut-être faite par le processeur faute d'accélération graphique [Hypothèse]. Dans ce cas, un CSS allégé ne gagne que la part du renderer.

**Le test le moins cher pour trancher :** lancer la fenêtre sur une page vide en plein écran, puis sur MusicPad à l'arrêt. Si `python3` reste haut même à l'arrêt, c'est la fenêtre qu'il faut changer (phase 3) avant tout le reste.

## Phases

### Phase 0 — Instrument de mesure (avant toute optimisation)

- **Paramètre `?demo`** : charge une boucle fixe (toutes les lignes utilisées, 120 BPM) et la lance seule. Le scénario de mesure devient identique d'une fois sur l'autre.
- **Paramètre `?fps`** : compteur d'images/s par `requestAnimationFrame`, écrit dans `console.log` toutes les 5 s. La fenêtre Qt relaie déjà la console, comme le fait `SELFTEST`.
- **`outils/mesure.sh <hote>`** : par SSH, 30 s d'échantillons `ps` sur les processus MusicPad. Sortie : CPU moyen par processus, RSS max et images/s lues dans le journal.
- **Sortie** : une ligne de référence enregistrée dans ce document, avant toute optimisation.

### Phase 1 — Mode léger dans le CSS et le JS

Il s'active seul si `navigator.hardwareConcurrency <= 2`, ou avec `?leger`. Il se force à l'inverse avec `?leger=0`.

- **Cases allumées** : plus de `box-shadow` ni de `filter: brightness` ; une couleur unie suffit.
- **Colonne qui joue** : plus de `transform: scale` par case. Une **seule barre** superposée à la grille, déplacée par `transform: translateX`, remplace 9 + 9 changements de classe par pas. Le navigateur la déplace sans redessiner la grille.
- **Transitions** : plus de `transition` sur les cases ni sur les pads.
- **Écran d'accueil** : plus d'animation `pulse` ni de grand halo de 60–90 px sur le bouton de démarrage, ni sur `.btn.confirm` et `.slot.ask`. Une couleur fixe les remplace.
- **Pads** : `.pad.hit` garde sa couleur, sans halo.
- **Sortie** : CPU du renderer divisé par deux ou mieux [Hypothèse à mesurer]. Même scénario, comparaison avec la ligne de référence.

### Phase 2 — Réglages de Chromium dans la fenêtre Qt

On mesure chaque variante dans le scénario de la phase 0 et on garde la meilleure dans `musicpad-qt.py` :

1. sans réglage (la ligne de référence) ;
2. `QTWEBENGINE_CHROMIUM_FLAGS="--ignore-gpu-blocklist --enable-gpu-rasterization"` : force la puce graphique Intel si Chromium l'a mise sur liste noire ;
3. `--disable-gpu` : rendu logiciel franc. Il est parfois plus rapide qu'un pilote GL bancal sur ce type de puce ;
4. `--disable-smooth-scrolling --disable-features=BackForwardCache`, et autres économies à la marge.

Pour savoir ce qui est réellement utilisé, ouvrir `chrome://gpu` dans la fenêtre avec `QTWEBENGINE_REMOTE_DEBUGGING=9222`.

### Phase 3 — Choix du moteur de fenêtre

On fait seulement les essais nécessaires, dans le même scénario :

- **a. Qt Widgets** (`QWebEngineView`) au lieu de QML et Qt Quick : une couche de composition en moins ;
- **b. WebKitGTK** (`musicpad-app.py`, déjà écrit) : `sudo apt install gir1.2-webkit2-4.1 python3-gi`, puis `lancer.sh` le choisit d'office. Probablement le plus léger [Hypothèse] ;
- **c. Firefox (snap) en mode kiosque** : simple repère. Il est probablement le plus lourd au démarrage.

On garde le moins coûteux et on met à jour l'ordre de `lancer.sh` si besoin.

### Phase 4 — Seulement si l'objectif n'est toujours pas atteint

- **Résolution** : rendre la fenêtre en 1280×720 si l'écran est plus grand.
- **Animation** : animer la colonne qui joue à 30 images/s au lieu de 60, ou n'allumer que les cases actives.
- **Matériel** : un SSD (~20 €) change le démarrage et LibreOffice, pas le CPU du jeu. Vérifier si la RAM est soudée avant d'en racheter.

## Règles

- **Une mesure avant et après chaque phase**, dans le même scénario, recopiée dans ce document. Pas de « c'est plus fluide » sans chiffre.
- **Le mode léger ne change ni le son ni les règles du jeu.** Seul l'affichage s'allège.
- **Le site GitHub Pages ne change pas** sur une machine normale : le mode léger ne s'active que sur 2 cœurs ou moins.
- **Essai final par l'enfant** sur la vraie machine : c'est lui qui dit si c'est jouable.

## Pari si on décide maintenant

Phase 1, puis la phase 2 en variante 2 ou 3, devraient suffire à passer sous un cœur [Hypothèse]. Si la mesure de la page vide montre une fenêtre déjà coûteuse, passer directement à la phase 3b (WebKitGTK).
