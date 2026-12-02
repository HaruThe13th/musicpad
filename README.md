# MusicPad

Une grille de pads lumineux pour faire des boucles, inspirée du Launchpad Mini et de Song Maker.
Fonctionne entièrement **hors ligne**, dans le navigateur (Firefox ou Chromium), sous Linux.

## Lancer

- **En ligne** : https://haruthe13th.github.io/musicpad/ — après une première visite, le site marche aussi sans connexion.
- **Sur l'ordinateur, comme une application** : `./lancer.sh` (ou `./lancer.sh --fullscreen`). MusicPad s'ouvre dans sa propre fenêtre, sans barre de navigateur. F11 bascule en plein écran.
  - **Lubuntu** : marche tel quel, avec Qt WebEngine (déjà installé sur Lubuntu).
  - **Encore plus léger** (conseillé sur un vieux laptop) : `sudo apt install gir1.2-webkit2-4.1` ; `lancer.sh` utilisera alors WebKitGTK automatiquement.
  - Sans l'un ni l'autre, il prend Chrome/Chromium en mode « app », sinon le navigateur par défaut.
  - **Menu des applications** : lancer une fois `./ajouter-au-menu.sh`.
- **Dans un navigateur** : double-cliquer sur `index.html`. Aucune installation, aucun serveur.

## Jouer

- **Grille** : chaque ligne est un son, chaque colonne un temps. Touche une case pour l'allumer, glisse le doigt pour en allumer plusieurs.
  - 🎹 ×5 : notes de synthé (gamme pentatonique de La mineur : tout sonne juste ensemble)
  - 🎸 basse, 👏 clap, ✨ charleston, 🥁 grosse caisse
  - Touche l'icône à gauche d'une ligne pour écouter son son.
- **▶ / ■** : jouer / arrêter la boucle.
- **🤖 Robot / 🪩 Disco / 🚀 Espace** : change le son du synthé et de la basse.
- **🐢 120 🐇** : vitesse (80 à 140).
- **🎲** : une boucle au hasard. **🗑️** : tout effacer (appuyer deux fois).
- **Pads du bas** : effets à jouer en direct par-dessus la boucle.
- **🚪 Quitter** (seulement dans la fenêtre-app lancée par `lancer.sh`) : appuyer deux fois pour fermer. Ctrl+Q ferme aussi.
- **Bouton plein écran** (en haut à droite) : l'appli prend tout l'écran ; Échap ou le même bouton pour sortir.
- **🌊 Filtre** : glisser vers la gauche pour « étouffer » le son, comme dans la French Touch.

La boucle en cours est retenue d'une fois sur l'autre (stockage du navigateur).

## Mes morceaux 📁

Le bouton 📁 ouvre 8 cases, chacune avec un animal et un petit dessin de la boucle.

- **💾 Ranger** : touche une case pour y ranger la boucle en cours. Si la case est déjà pleine, un ❓ apparaît : touche une deuxième fois pour remplacer.
- **📂 Ouvrir** : touche une case pleine pour retrouver le morceau (la grille, le son et la vitesse).

Les morceaux sont gardés dans le navigateur. **Pour les parents** : « Enregistrer dans un fichier » télécharge `musicpad-morceaux.json` (sauvegarde, ou pour passer sur un autre ordinateur ou navigateur) ; « Charger un fichier » le remet en place.
Attention : effacer les données du navigateur efface aussi les morceaux qui n'ont pas été enregistrés dans un fichier.

## Clavier

| Touche | Action |
|---|---|
| Espace | jouer / arrêter |
| Flèches + Entrée | se déplacer dans la grille et allumer une case |
| 1 à 8 (ou & é " ' ( - è _) | effets |
| A / Z / E | kit Robot / Disco / Espace |
| M | mes morceaux (Échap pour fermer) |
| F | plein écran |
| + / − (pavé numérique) | vitesse |

## Les sons

Tous les sons sont fabriqués par le programme au démarrage (`sounds.js`, synthèse Web Audio) :
aucun fichier téléchargé, aucun droit d'auteur.

Si les icônes s'affichent comme des carrés, installer une police emoji : `sudo apt install fonts-noto-color-emoji`.

## Fichiers

- `index.html` : la page
- `style.css` : l'apparence
- `app.js` : la grille, le séquenceur, le clavier
- `sounds.js` : la banque de sons
- `lancer.sh`, `musicpad-app.py` (WebKitGTK), `musicpad-qt.py` (Qt WebEngine), `ajouter-au-menu.sh`, `icone.svg` : ouvrir MusicPad comme une application
- `sw.js` : garde l'appli en mémoire pour l'utiliser hors ligne depuis le site
