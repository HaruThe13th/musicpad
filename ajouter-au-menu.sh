#!/bin/sh
# Ajoute MusicPad au menu des applications (Lubuntu/LXQt, Ubuntu, …) pour l'utilisateur courant.
# À relancer si le dossier MusicPad est déplacé.  Pour l'enlever : rm ~/.local/share/applications/musicpad.desktop
DIR="$(dirname "$(readlink -f "$0")")"
APPS="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
mkdir -p "$APPS"
cat > "$APPS/musicpad.desktop" <<EOD
[Desktop Entry]
Type=Application
Name=MusicPad
Comment=Faire des boucles avec des pads lumineux
Exec="$DIR/lancer.sh" --fullscreen
Icon=$DIR/icone.svg
Terminal=false
Categories=AudioVideo;Audio;Education;
StartupWMClass=musicpad
EOD
echo "MusicPad est dans le menu (catégorie Son et vidéo / Éducation)."
