#!/usr/bin/env python3
"""MusicPad dans sa propre fenêtre, sans navigateur.

Utilise WebKitGTK (le moteur web de GNOME), déjà présent sur la plupart des
Ubuntu. C'est beaucoup plus léger que d'ouvrir Chrome ou Firefox.
Si WebKitGTK manque :  sudo apt install gir1.2-webkit2-4.1
"""
import os
import sys
from pathlib import Path

import gi

gi.require_version("Gtk", "3.0")
gi.require_version("WebKit2", "4.1")
from gi.repository import GLib, Gtk, Gdk, WebKit2  # noqa: E402

HERE = Path(__file__).resolve().parent
DATA = Path(os.environ.get("XDG_DATA_HOME", Path.home() / ".local/share")) / "musicpad"
CACHE = Path(os.environ.get("XDG_CACHE_HOME", Path.home() / ".cache")) / "musicpad"


def main():
    GLib.set_prgname("musicpad")  # pour que le menu reconnaisse la fenêtre
    # un dossier à nous pour que les morceaux rangés soient gardés d'une fois sur l'autre
    manager = WebKit2.WebsiteDataManager(
        base_data_directory=str(DATA), base_cache_directory=str(CACHE)
    )
    context = WebKit2.WebContext.new_with_website_data_manager(manager)
    view = WebKit2.WebView.new_with_context(context)

    settings = view.get_settings()
    settings.set_enable_fullscreen(True)
    settings.set_enable_webaudio(True)
    settings.set_allow_file_access_from_file_urls(True)
    settings.set_enable_developer_extras(False)
    settings.set_media_playback_requires_user_gesture(False)

    win = Gtk.Window(title="MusicPad")
    win.set_default_size(1280, 800)
    icon = HERE / "icone.svg"
    if icon.exists():
        win.set_icon_from_file(str(icon))
    win.add(view)
    win.connect("destroy", Gtk.main_quit)

    # F11 : plein écran de la fenêtre (le bouton de l'appli marche aussi)
    state = {"fs": "--fullscreen" in sys.argv}

    def on_key(_w, ev):
        if ev.keyval == Gdk.KEY_F11:
            state["fs"] = not state["fs"]
            win.fullscreen() if state["fs"] else win.unfullscreen()
            return True
        return False

    win.connect("key-press-event", on_key)
    # le bouton 🚪 de l'appli appelle window.close() : on ferme la fenêtre
    view.connect("close", lambda _v: win.destroy())
    view.load_uri((HERE / "index.html").as_uri() + "?app=1")
    win.show_all()
    if state["fs"]:
        win.fullscreen()
    else:
        win.maximize()
    Gtk.main()


if __name__ == "__main__":
    main()
