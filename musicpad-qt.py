#!/usr/bin/env python3
"""MusicPad dans sa propre fenêtre, avec Qt WebEngine.

Pour Lubuntu : PyQt et le module QML de Qt WebEngine y sont installés d'office,
donc rien à installer. (Plus lourd que WebKitGTK, mais plus léger qu'un navigateur complet.)

  python3 musicpad-qt.py [--fullscreen]
  MUSICPAD_SELFTEST=1 QT_QPA_PLATFORM=offscreen python3 musicpad-qt.py   (vérification sans fenêtre)
"""
import os
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent

try:  # Lubuntu 25.04 et plus récents
    from PyQt6.QtCore import QCoreApplication, Qt, QUrl
    from PyQt6.QtGui import QGuiApplication, QIcon
    from PyQt6.QtQml import QQmlApplicationEngine
    QT6 = True
except ImportError:  # Lubuntu 24.04
    from PyQt5.QtCore import QCoreApplication, Qt, QUrl
    from PyQt5.QtGui import QGuiApplication, QIcon
    from PyQt5.QtQml import QQmlApplicationEngine
    QT6 = False

IMPORTS = (
    "import QtQuick\nimport QtQuick.Window\nimport QtWebEngine\n"
    if QT6 else
    "import QtQuick 2.15\nimport QtQuick.Window 2.15\nimport QtWebEngine 1.10\n"
)

QML = IMPORTS + """
Window {
    id: win
    property url pageUrl
    property bool startFullscreen: false
    property bool selfTest: false
    width: 1280; height: 800
    title: "MusicPad"
    color: "#0b0b12"
    visible: true
    Component.onCompleted: win.visibility = startFullscreen ? Window.FullScreen : Window.Maximized

    function toggleFs() {
        win.visibility = (win.visibility === Window.FullScreen) ? Window.Maximized : Window.FullScreen
    }

    WebEngineView {
        id: view
        anchors.fill: parent
        url: win.pageUrl
        // profil nommé = les morceaux rangés sont gardés d'une fois sur l'autre
        profile: WebEngineProfile { storageName: "musicpad"; offTheRecord: false }
        settings.fullScreenSupportEnabled: true
        settings.playbackRequiresUserGesture: false
        settings.localContentCanAccessFileUrls: true
        settings.localStorageEnabled: true
        // le bouton 🚪 de l'appli appelle window.close()
        onWindowCloseRequested: Qt.quit()
        onFullScreenRequested: function(request) {
            request.accept()
            win.visibility = request.toggleOn ? Window.FullScreen : Window.Maximized
        }
        onLoadingChanged: function(info) {
            if (!win.selfTest || info.status !== WebEngineView.LoadSucceededStatus) return
            view.runJavaScript(
                "(function(){localStorage.setItem('mp-selftest','ok');" +
                "return document.querySelectorAll('.cell').length + ' cases, localStorage ' + localStorage.getItem('mp-selftest') + ', AudioContext ' + (typeof AudioContext) + ', quitter ' + (document.getElementById('quit').hidden ? 'cache' : 'visible')})()",
                function(r) {
                    console.log("SELFTEST " + r)
                    // teste aussi le bouton quitter : deux appuis doivent fermer la fenêtre
                    view.runJavaScript("document.getElementById('quit').click(); document.getElementById('quit').click();")
                })
        }
    }
    Shortcut { sequence: "F11"; onActivated: win.toggleFs() }
}
"""


def main():
    QCoreApplication.setAttribute(Qt.ApplicationAttribute.AA_ShareOpenGLContexts if QT6
                                  else Qt.AA_ShareOpenGLContexts)
    QCoreApplication.setOrganizationName("musicpad")
    QCoreApplication.setApplicationName("musicpad")
    app = QGuiApplication(sys.argv[:1])
    app.setApplicationDisplayName("MusicPad")
    app.setWindowIcon(QIcon(str(HERE / "icone.svg")))
    app.setDesktopFileName("musicpad")

    engine = QQmlApplicationEngine()
    page = QUrl.fromLocalFile(str(HERE / "index.html"))
    page.setQuery("app=1")
    engine.setInitialProperties({
        "pageUrl": page,
        "startFullscreen": "--fullscreen" in sys.argv,
        "selfTest": os.environ.get("MUSICPAD_SELFTEST") == "1",
    })
    engine.loadData(QML.encode("utf-8"), QUrl.fromLocalFile(str(HERE / "musicpad.qml")))
    if not engine.rootObjects():
        sys.exit("MusicPad : impossible d'ouvrir la fenêtre Qt WebEngine.")
    sys.exit(app.exec() if QT6 else app.exec_())


if __name__ == "__main__":
    main()
