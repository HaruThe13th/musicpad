#!/bin/sh
# Ouvre MusicPad comme une application, sans connexion internet.
#   ./lancer.sh               fenêtre normale
#   ./lancer.sh --fullscreen  directement en plein écran
# 1) fenêtre légère WebKitGTK, 2) sinon Chrome/Chromium en mode « app », 3) sinon le navigateur par défaut.
DIR="$(dirname "$(readlink -f "$0")")"
if python3 -c "import gi; gi.require_version('WebKit2', '4.1')" 2>/dev/null; then
  exec python3 "$DIR/musicpad-app.py" "$@"
fi
for b in chromium chromium-browser google-chrome-stable google-chrome; do
  if command -v "$b" >/dev/null 2>&1; then
    case " $* " in *" --fullscreen "*) K="--start-fullscreen" ;; *) K="" ;; esac
    exec "$b" --app="file://$DIR/index.html" --user-data-dir="$HOME/.local/share/musicpad/chrome" \
      --no-first-run --autoplay-policy=no-user-gesture-required $K
  fi
done
exec xdg-open "$DIR/index.html"
