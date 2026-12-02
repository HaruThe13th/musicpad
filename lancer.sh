#!/bin/sh
# Ouvre MusicPad comme une application, sans connexion internet.
#   ./lancer.sh               fenêtre normale
#   ./lancer.sh --fullscreen  directement en plein écran (F11 pour basculer)
# Essaie dans l'ordre, du plus léger au plus lourd :
#   1) WebKitGTK          (sudo apt install gir1.2-webkit2-4.1 python3-gi)
#   2) Qt WebEngine       (déjà installé sur Lubuntu)
#   3) Chrome/Chromium en mode « app »
#   4) le navigateur par défaut
DIR="$(dirname "$(readlink -f "$0")")"

if python3 -c "import gi; gi.require_version('WebKit2', '4.1')" 2>/dev/null; then
  exec python3 "$DIR/musicpad-app.py" "$@"
fi

if python3 -c "from PyQt6.QtQml import QQmlApplicationEngine" 2>/dev/null &&
   { [ -d /usr/lib/x86_64-linux-gnu/qt6/qml/QtWebEngine ] || ls /usr/lib/*/qt6/qml/QtWebEngine >/dev/null 2>&1; }; then
  exec python3 "$DIR/musicpad-qt.py" "$@"
fi
if python3 -c "from PyQt5.QtQml import QQmlApplicationEngine" 2>/dev/null &&
   ls -d /usr/lib/*/qt5/qml/QtWebEngine >/dev/null 2>&1; then
  exec python3 "$DIR/musicpad-qt.py" "$@"
fi

for b in chromium chromium-browser google-chrome-stable google-chrome; do
  if command -v "$b" >/dev/null 2>&1; then
    case " $* " in *" --fullscreen "*) K="--start-fullscreen" ;; *) K="" ;; esac
    exec "$b" --app="file://$DIR/index.html?app=1" --user-data-dir="$HOME/.local/share/musicpad/chrome" \
      --no-first-run --autoplay-policy=no-user-gesture-required $K
  fi
done

exec xdg-open "$DIR/index.html"
