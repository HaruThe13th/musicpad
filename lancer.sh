#!/bin/sh
# Ouvre MusicPad dans le navigateur par défaut (aucune connexion internet nécessaire).
xdg-open "$(dirname "$(readlink -f "$0")")/index.html"
