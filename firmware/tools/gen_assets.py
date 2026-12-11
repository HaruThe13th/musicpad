#!/usr/bin/env python3
"""Fabrique src/assets.cpp et src/assets.h : émojis et textes de l'interface en images.

L'écran de la carte n'a ni police d'émojis ni police accentuée correcte. On dessine
donc ici, une fois pour toutes, chaque émoji (police Noto Color Emoji, licence OFL)
et chaque texte (Noto Sans Bold) aux tailles utilisées, et on les range en flash.

Format : couche alpha sur 8 bits par pixel, plus les couleurs en RGB565 pour les
émojis. Un texte n'a que l'alpha : sa couleur est choisie au moment de le dessiner.

Usage : python3 tools/gen_assets.py   (depuis firmware/, nécessite Pillow)
"""
import os
from PIL import Image, ImageDraw, ImageFont

EMOJI_FONT = "/usr/share/fonts/truetype/noto/NotoColorEmoji.ttf"
TEXT_FONT = "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf"
OUT = os.path.join(os.path.dirname(__file__), "..", "src")

# (nom C, émoji, taille en px)
EMOJIS = [
    # barre du haut
    ("E_TURTLE", "🐢", 30), ("E_RABBIT", "🐇", 30), ("E_SAVE", "💾", 30), ("E_LOAD", "📂", 30),
    ("E_DICE", "🎲", 30), ("E_TRASH", "🗑️", 30), ("E_QUESTION", "❓", 30), ("E_GEAR", "⚙️", 30),
    # ambiances
    ("E_KIT_ROBOT", "🤖", 26), ("E_KIT_DISCO", "🪩", 26), ("E_KIT_ESPACE", "🚀", 26),
    # étiquettes des lignes
    ("E_PIANO", "🎹", 26), ("E_GUITAR", "🎸", 26), ("E_CLAP", "👏", 26), ("E_SPARKLE", "✨", 26),
    ("E_DRUM", "🥁", 26),
    # effets
    ("E_FX_LASER", "⚡", 26), ("E_FX_ROBOT", "🤖", 26), ("E_FX_ROCKET", "🚀", 26), ("E_FX_BOOM", "💥", 26),
    ("E_FX_BOING", "🦘", 26), ("E_FX_CHORD", "🌈", 26), ("E_FX_SCRATCH", "💿", 26), ("E_FX_SIREN", "🚨", 26),
    ("E_WAVE", "🌊", 30),
    ("E_FX_HORN", "📯", 26), ("E_FX_COIN", "🪙", 26), ("E_FX_CROWD", "🙌", 26), ("E_ECHO", "🏔️", 30),
    # fenêtres
    ("E_SAVE_T", "💾", 30), ("E_LOAD_T", "📂", 30), ("E_GEAR_T", "⚙️", 30), ("E_CLOSE", "✖️", 30),
    ("E_OK_BIG", "✅", 64), ("E_NOTE_BIG", "🎵", 64), ("E_OK", "✅", 24), ("E_NO", "❌", 24),
    ("E_LOAD_S", "📂", 24), ("E_FX_SET", "🎆", 24), ("E_VOLUME", "🔊", 24),
    # mode expert
    ("E_STAR_S", "⭐", 24), ("E_MIXER", "🎛️", 26), ("E_CHAIN", "➡️", 24), ("E_REPEAT", "🔁", 24), ("E_FADE", "🎚️", 24), ("E_GRID", "🎹", 26),
    ("E_WAVE_BIG", "🌊", 36),
]
ANIMALS = "🐱 🐶 🦊 🐸 🐼 🦁 🐙 🦄 🐰 🐻 🐨 🐯 🐮 🐷 🐵 🐔 🐧 🐢 🐝 🦋 🐞 🐬 🐳 🦀 🦖 🐲 🦒 🐘 🦔 🦉 🦜 🐌".split()
for i, a in enumerate(ANIMALS):
    EMOJIS.append((f"E_ANIMAL_{i}", a, 40))
    EMOJIS.append((f"E_ANIMAL_S_{i}", a, 28))   # dans les phrases de confirmation

# (nom C, texte, taille de police)
TEXTS = [
    ("T_ROBOT", "Robot", 17), ("T_DISCO", "Disco", 17), ("T_ESPACE", "Espace", 17),
    ("T_FX_LASER", "Laser", 13), ("T_FX_ROBOT", "Robot", 13), ("T_FX_ROCKET", "Fusée", 13),
    ("T_FX_BOOM", "Boum", 13), ("T_FX_BOING", "Boing", 13), ("T_FX_CHORD", "Accord", 13),
    ("T_FX_SCRATCH", "Scratch", 13), ("T_FX_SIREN", "Sirène", 13),
    ("T_XA", "A", 22), ("T_XB", "B", 22), ("T_PA", "A", 14), ("T_PB", "B", 14),
    ("T_FX_HORN", "Corne", 13), ("T_FX_COIN", "Pièce", 13), ("T_FX_CROWD", "Foule", 13),
    ("T_SAVE_TITLE", "Enregistrer ma boucle", 24), ("T_LOAD_TITLE", "Charger une boucle", 24),
    ("T_SETTINGS", "Paramètres", 24),
    ("T_REPLACE", "Remplacer", 24), ("T_BY_YOURS", "par ta boucle ?", 24),
    ("T_UNSAVED", "Ta boucle n'est pas enregistrée.", 24), ("T_OPEN", "Ouvrir", 24),
    ("T_ANYWAY", "quand même ?", 24),
    ("T_YES_REPLACE", "Oui, remplacer", 22), ("T_YES_OPEN", "Oui, ouvrir", 22), ("T_NO", "Non", 22),
    ("T_SET_FX", "Pads d'effets", 20),
    ("T_SET_FX_HELP", "Les 8 gros boutons d'effets et le filtre, en bas.", 15),
    ("T_HIDE", "Cacher", 18), ("T_SHOW", "Afficher", 18), ("T_VOLUME", "Volume", 20),
    ("T_MIXER", "Mixage", 17), ("T_CHAIN", "Enchaîner", 16), ("T_REPEAT", "Répéter", 16), ("T_FADE", "Fondu", 16), ("T_GRID", "Grille", 17),
    ("T_EXPERT", "Mode expert", 20),
    ("T_EXP_H1", "Une table de mixage : enchaîner tes boucles", 15),
    ("T_EXP_H2", "enregistrées et jouer des effets par-dessus.", 15),
    ("T_EXP_H3", "Elle s'ouvre par le bouton Mixage, en haut.", 15),
    ("T_YES_S", "Oui", 18), ("T_NO_S", "Non", 18),
    ("T_SONGS_N", "morceaux enregistrés sur 32.", 16), ("T_SONG_1", "morceau enregistré sur 32.", 16),
]
# chiffres dessinés un par un : (préfixe, taille)
DIGITS = [("D24", 24), ("D15", 15), ("D30", 30)]
DIGIT_CHARS = "0123456789/"


def render_emoji(ch, size):
    f = ImageFont.truetype(EMOJI_FONT, 109)   # seule taille offerte par la police
    img = Image.new("RGBA", (160, 160), (0, 0, 0, 0))
    ImageDraw.Draw(img).text((80, 80), ch, font=f, embedded_color=True, anchor="mm")
    img = img.crop(img.getbbox())
    img.thumbnail((size, size), Image.LANCZOS)
    return img


def render_text(s, size):
    f = ImageFont.truetype(TEXT_FONT, size)
    a, d = f.getmetrics()
    w = int(f.getlength(s)) + 2
    img = Image.new("L", (w, a + d), 0)
    ImageDraw.Draw(img).text((1, 0), s, font=f, fill=255)
    return img


def c_bytes(data, per=24):
    lines = []
    for i in range(0, len(data), per):
        lines.append("  " + ",".join(str(b) for b in data[i:i + per]))
    return ",\n".join(lines)


def main():
    cpp = ['// Fichier fabriqué par tools/gen_assets.py : ne pas modifier à la main.',
           '#include "assets.h"', '']
    hdr = ['// Fichier fabriqué par tools/gen_assets.py : ne pas modifier à la main.',
           '#pragma once', '#include "img.h"', '']
    total = 0

    def emit(name, w, h, alpha, rgb):
        nonlocal total
        cpp.append(f"static const uint8_t {name}_a[] = {{\n{c_bytes(alpha)}}};")
        if rgb is not None:
            cpp.append(f"static const uint16_t {name}_c[] = {{\n{c_bytes(rgb, 16)}}};")
        cpp.append(f"const Img {name} = {{{w}, {h}, {name}_a, {name + '_c' if rgb is not None else 'nullptr'}}};")
        hdr.append(f"extern const Img {name};")
        total += len(alpha) + (2 * len(rgb) if rgb is not None else 0)

    for name, ch, size in EMOJIS:
        img = render_emoji(ch, size)
        raw = img.tobytes()
        px = [raw[i:i + 4] for i in range(0, len(raw), 4)]
        alpha = [p[3] for p in px]
        rgb = [((p[0] >> 3) << 11) | ((p[1] >> 2) << 5) | (p[2] >> 3) for p in px]
        emit(name, img.width, img.height, alpha, rgb)

    for name, s, size in TEXTS:
        img = render_text(s, size)
        emit(name, img.width, img.height, list(img.tobytes()), None)

    for prefix, size in DIGITS:
        names = []
        for i, ch in enumerate(DIGIT_CHARS):
            img = render_text(ch, size)
            n = f"{prefix}_{i}"
            emit(n, img.width, img.height, list(img.tobytes()), None)
            names.append(n)
        cpp.append(f"const Img *const {prefix}[] = {{{', '.join('&' + n for n in names)}}};")
        hdr.append(f"extern const Img *const {prefix}[];   // « {DIGIT_CHARS} »")

    cpp.append("const Img *const E_ANIMALS[] = {" + ", ".join(f"&E_ANIMAL_{i}" for i in range(32)) + "};")
    cpp.append("const Img *const E_ANIMALS_S[] = {" + ", ".join(f"&E_ANIMAL_S_{i}" for i in range(32)) + "};")
    hdr.append("extern const Img *const E_ANIMALS[];")
    hdr.append("extern const Img *const E_ANIMALS_S[];")

    with open(os.path.join(OUT, "assets.cpp"), "w") as f:
        f.write("\n".join(cpp) + "\n")
    with open(os.path.join(OUT, "assets.h"), "w") as f:
        f.write("\n".join(hdr) + "\n")
    print(f"{len(EMOJIS)} émojis, {len(TEXTS)} textes, {total // 1024} Ko")


if __name__ == "__main__":
    main()
