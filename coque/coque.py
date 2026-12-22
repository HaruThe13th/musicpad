# Coque MusicPad pour la carte Freenove ESP32-S3 5" (FNK0115Q).
#
# Lancer :  freecad.cmd coque/coque.py      (depuis la racine du dépôt)
# Sorties : coque/out/*.stl (à ouvrir dans Bambu Studio) et coque/out/coque.step
#
# Toutes les cotes sont en mm. Les cotes marquées « RELEVÉ » sont mesurées dans les
# STL du boîtier MakerWorld 3433103 (même carte) : trous, fenêtre, hauteur du verre.
# Les cotes marquées « À MESURER » restent déduites de la photo Freenove, mise à
# l'échelle sur l'entraxe relevé. Imprimer d'abord le gabarit (out/gabarit.stl).
#
# Repère, carte vue de face, écran vers le haut (z) :
#   x vers la droite, y vers le haut de l'écran, z vers l'utilisateur.
#   USB-C de la carte sur le bord GAUCHE, slot micro-SD sur le bord BAS.

import os
import FreeCAD as App
import Part
import Mesh

# ---------------------------------------------------------------- carte
HOLE_DX, HOLE_DY = 130.4, 77.6              # RELEVÉ : entraxe des 4 trous M3
PCB_W, PCB_H, PCB_T = 137.5, 84.7, 1.6      # À MESURER (cavité du modèle relevé : 141 x 87,3)
HOLE_OFF = (PCB_W - HOLE_DX) / 2            # trous centrés sur la carte
HOLE_OFF_Y = (PCB_H - HOLE_DY) / 2
GLASS_H_ABOVE_PCB = 5.6                     # RELEVÉ : 7,5 colonne -> façade, moins circuit et jeu
# zone active 108 x 64,8 (dalle 5" standard) ; centre par rapport au centre des trous :
ACT_W, ACT_H = 108.0, 64.8
ACT_CX, ACT_CY = 0.15, 1.35                 # RELEVÉ : centre de la fenêtre du modèle
ACT_LEFT = PCB_W / 2 + ACT_CX - ACT_W / 2
ACT_RIGHT = PCB_W / 2 - ACT_CX - ACT_W / 2
ACT_TOP = PCB_H / 2 - ACT_CY - ACT_H / 2
ACT_BOTTOM = PCB_H / 2 + ACT_CY - ACT_H / 2
UNDER_PCB_CLEAR = 7.0                       # composants sous la carte (JST ~6 mm) + marge
USB_Y_FROM_TOP = 42.1                       # À MESURER : centre de l'USB-C depuis le bord haut
USB_Z_BELOW_PCB = 1.6                       # centre de l'USB-C sous la face inférieure du circuit

# ---------------------------------------------------------------- pièces
SPK_W, SPK_H, SPK_T, SPK_R = 40.0, 28.0, 10.0, 8.0     # haut-parleur fourni (mesuré par Paul)
BAT_W, BAT_D, BAT_H = 77.0, 41.0, 21.0      # support 2 x 18650 (vérifier celui acheté)
CHG_W, CHG_D = 26.5, 20.5                   # module de charge IP5310 USB-C (~26 x 20 mm)
CHG_RAISE = 2.0                             # cale sous le module (aligne son USB-C)
SW_CUT_L, SW_CUT_H = 19.2, 13.2             # interrupteur à bascule KCD11 : découpe 19 x 13

# ---------------------------------------------------------------- coque
WALL = 3.0           # épaisseur des parois (robuste pour un enfant)
FLOOR = 2.5
LID_T = 3.0          # épaisseur de la façade
CLR = 1.5            # jeu autour du circuit (sa taille exacte reste à mesurer)
R_OUT = 8.0          # rayon des coins extérieurs
R_IN = 2.5           # rayon des coins intérieurs (le circuit a des coins presque vifs)
GLASS_GAP = 0.3      # jeu entre façade et verre
WIN_MARGIN = 1.0     # la fenêtre déborde la zone active de 1 mm
WIN_CHAMFER = 2.0    # chanfrein du bord de fenêtre (doigts jusqu'aux pads du bord)
POST_D = 7.0         # colonnes sous la carte
POST_BASE_D = 10.0
BOSS_D = 6.0         # bossages de façade (s'appuient sur la carte)
SCREW_CLEAR = 3.4    # M3 passage
SCREW_PILOT = 2.6    # M3 autotaraudeuse dans PLA/PETG
SCREW_LEN = 35.0     # vis M3 x 35 (tête cylindrique ou fraisée)
HEAD_D = 6.2
LIP_W, LIP_H, LIP_CLR = 1.6, 2.5, 0.25

POST_H = BAT_H + UNDER_PCB_CLEAR            # sol -> dessous de la carte
IN_W, IN_H = PCB_W + 2 * CLR, PCB_H + 2 * CLR
OUT_W, OUT_H = IN_W + 2 * WALL, IN_H + 2 * WALL
Z_PCB = FLOOR + POST_H                      # dessous du circuit
Z_LID = Z_PCB + PCB_T + GLASS_H_ABOVE_PCB + GLASS_GAP   # dessous de la façade = haut des parois
PCB_X0, PCB_Y0 = WALL + CLR, WALL + CLR

HOLES = [(PCB_X0 + HOLE_OFF + i * HOLE_DX, PCB_Y0 + HOLE_OFF_Y + j * HOLE_DY)
         for i in (0, 1) for j in (0, 1)]

V = App.Vector


def rbox(x, y, w, h, r, z, t):
    """Pavé à coins verticaux arrondis."""
    r = min(r, w / 2 - 0.01, h / 2 - 0.01)
    s = Part.makeBox(w - 2 * r, h, t, V(x + r, y, z))
    s = s.fuse(Part.makeBox(w, h - 2 * r, t, V(x, y + r, z)))
    for cx, cy in ((x + r, y + r), (x + w - r, y + r), (x + r, y + h - r), (x + w - r, y + h - r)):
        s = s.fuse(Part.makeCylinder(r, t, V(cx, cy, z)))
    return s.removeSplitter()


def cyl(d, z, h, x, y):
    return Part.makeCylinder(d / 2, h, V(x, y, z))


# ------------------------------------------------------------- bac arrière
def make_tub():
    tub = rbox(0, 0, OUT_W, OUT_H, R_OUT, 0, Z_LID)
    tub = tub.cut(rbox(WALL, WALL, IN_W, IN_H, R_IN, FLOOR, Z_LID))

    # colonnes sous les trous de la carte, vis par-dessous
    for x, y in HOLES:
        tub = tub.fuse(cyl(POST_BASE_D, FLOOR, 3, x, y))
        tub = tub.fuse(cyl(POST_D, FLOOR, POST_H, x, y))
    # longueur vis : du fond du lamage au fond de l'avant-trou de façade (- 0,5)
    pilot_depth = 1.5
    stack = Z_LID - 0 + pilot_depth          # bas de la coque -> fond de l'avant-trou
    cb_depth = max(0.0, stack - SCREW_LEN - 0.5)
    for x, y in HOLES:
        tub = tub.cut(cyl(SCREW_CLEAR, -1, Z_PCB + 2, x, y))
        if cb_depth > 0:
            tub = tub.cut(cyl(HEAD_D, -1, cb_depth + 1, x, y))

    # la prise P7 « Speak » est tout près du trou bas gauche : colonne entaillée
    # en haut, comme sur le modèle relevé (à 1,8 mm de l'axe de la vis)
    hx0, hy0 = HOLES[0]
    tub = tub.cut(Part.makeBox(POST_D, POST_D + 2, UNDER_PCB_CLEAR + 1,
                               V(hx0 + 1.8, hy0 - POST_D / 2 - 1, Z_PCB - UNDER_PCB_CLEAR)))

    # haut-parleur couché sur le fond, grille dans le fond (pieds caoutchouc dessous)
    spk_x, spk_y = WALL + 12, WALL + 7
    rim = rbox(spk_x - 2, spk_y - 2, SPK_W + 4, SPK_H + 4, SPK_R + 2, FLOOR, 4)
    rim = rim.cut(rbox(spk_x - 0.6, spk_y - 0.6, SPK_W + 1.2, SPK_H + 1.2, SPK_R, FLOOR, 4))
    tub = tub.fuse(rim)
    gx0, gy0 = spk_x + SPK_W / 2, spk_y + SPK_H / 2
    holes = None
    step = 4.0
    for j in range(-3, 4):
        for i in range(-5, 6):
            hx = gx0 + i * step + (step / 2 if j % 2 else 0)
            hy = gy0 + j * step * 0.866
            if abs(hx - gx0) <= SPK_W / 2 - 4 and abs(hy - gy0) <= SPK_H / 2 - 3.5:
                c = cyl(2.6, -1, FLOOR + 2, hx, hy)
                holes = c if holes is None else holes.fuse(c)
    tub = tub.cut(holes)

    # support de piles : bordure de 3 mm pour le caler (fixer au double-face)
    bat_x, bat_y = WALL + 22, WALL + IN_H - BAT_D - 2
    brim = rbox(bat_x - 2, bat_y - 2, BAT_W + 4, BAT_D + 4, 2, FLOOR, 3)
    brim = brim.cut(Part.makeBox(BAT_W + 0.6, BAT_D + 0.6, 4, V(bat_x - 0.3, bat_y - 0.3, FLOOR)))
    tub = tub.fuse(brim)

    # module de charge contre la paroi droite, USB-C dans la paroi
    chg_x, chg_y = OUT_W - WALL - CHG_W, WALL + 11
    tub = tub.fuse(Part.makeBox(CHG_W, CHG_D, CHG_RAISE, V(chg_x, chg_y, FLOOR)))
    for yy in (chg_y - 1.6, chg_y + CHG_D):
        tub = tub.fuse(Part.makeBox(CHG_W - 4, 1.6, CHG_RAISE + 4, V(chg_x, yy, FLOOR)))
    usb_z = FLOOR + CHG_RAISE + 1.0 + 1.6          # PCB du module 1 mm + demi-prise
    tub = tub.cut(slot_x(OUT_W - WALL - 1, chg_y + CHG_D / 2, usb_z, 12.0, 7.0))

    # interrupteur à bascule dans la paroi droite, paroi amincie à 1,8 mm autour
    sw_y, sw_z = WALL + IN_H - 30, FLOOR + 14
    tub = tub.cut(Part.makeBox(WALL - 1.8, SW_CUT_L + 6, SW_CUT_H + 6,
                               V(OUT_W - WALL, sw_y - SW_CUT_L / 2 - 3, sw_z - SW_CUT_H / 2 - 3)))
    tub = tub.cut(Part.makeBox(WALL + 2, SW_CUT_L, SW_CUT_H,
                               V(OUT_W - WALL - 1, sw_y - SW_CUT_L / 2, sw_z - SW_CUT_H / 2)))

    # USB-C de la carte (programmation) dans la paroi gauche
    usb_y = PCB_Y0 + PCB_H - USB_Y_FROM_TOP
    tub = tub.cut(slot_x(-1, usb_y, Z_PCB - USB_Z_BELOW_PCB, 13.0, 8.0))
    return tub.removeSplitter()


def slot_x(x0, yc, zc, w, h, depth=WALL + 2):
    """Ouverture à coins arrondis de x0 à x0 + depth (paroi perpendiculaire à x)."""
    s = rbox(zc - h / 2, yc - w / 2, h, w, min(2.0, h / 2 - 0.1), 0, depth)
    s.rotate(V(0, 0, 0), V(0, 1, 0), -90)      # (a, b, c) -> (-c, b, a)
    s.translate(V(x0 + depth, 0, 0))
    return s


# ------------------------------------------------------------- façade
def make_lid():
    lid = rbox(0, 0, OUT_W, OUT_H, R_OUT, Z_LID, LID_T)
    # fenêtre, avec chanfrein côté utilisateur
    wx0 = PCB_X0 + ACT_LEFT - WIN_MARGIN
    wx1 = PCB_X0 + PCB_W - ACT_RIGHT + WIN_MARGIN
    wy0 = PCB_Y0 + ACT_BOTTOM - WIN_MARGIN
    wy1 = PCB_Y0 + PCB_H - ACT_TOP + WIN_MARGIN
    lid = lid.cut(Part.makeBox(wx1 - wx0, wy1 - wy0, LID_T + 2, V(wx0, wy0, Z_LID - 1)))
    c = WIN_CHAMFER
    zt = Z_LID + LID_T
    w0 = Part.makePolygon([V(wx0, wy0, zt - c), V(wx1, wy0, zt - c), V(wx1, wy1, zt - c),
                           V(wx0, wy1, zt - c), V(wx0, wy0, zt - c)])
    w1 = Part.makePolygon([V(wx0 - c, wy0 - c, zt + 0.01), V(wx1 + c, wy0 - c, zt + 0.01),
                           V(wx1 + c, wy1 + c, zt + 0.01), V(wx0 - c, wy1 + c, zt + 0.01),
                           V(wx0 - c, wy0 - c, zt + 0.01)])
    lid = lid.cut(Part.makeLoft([w0, w1], True))
    # lèvre de centrage dans le bac
    lip = rbox(WALL + LIP_CLR, WALL + LIP_CLR, IN_W - 2 * LIP_CLR, IN_H - 2 * LIP_CLR,
               R_IN, Z_LID - LIP_H, LIP_H)
    lip = lip.cut(rbox(WALL + LIP_CLR + LIP_W, WALL + LIP_CLR + LIP_W,
                       IN_W - 2 * (LIP_CLR + LIP_W), IN_H - 2 * (LIP_CLR + LIP_W),
                       max(0.5, R_IN - LIP_W), Z_LID - LIP_H - 1, LIP_H + 2))
    lid = lid.fuse(lip)
    # bossages qui appuient sur la carte, avant-trou M3 borgne
    boss_h = Z_LID - (Z_PCB + PCB_T)
    for x, y in HOLES:
        lid = lid.fuse(cyl(BOSS_D, Z_PCB + PCB_T, boss_h + 0.01, x, y))
    for x, y in HOLES:
        lid = lid.cut(cyl(SCREW_PILOT, Z_PCB + PCB_T - 1, boss_h + 1 + 1.5, x, y))
    return lid.removeSplitter()


# ------------------------------------------------------------- gabarit
def make_template():
    """Plaque de 1,2 mm : trous, fenêtre et repère USB, pour valider les cotes en 15 min."""
    t = 1.2
    g = rbox(PCB_X0 - 3, PCB_Y0 - 3, PCB_W + 6, PCB_H + 6, 4, 0, t)
    g = g.cut(Part.makeBox(PCB_W - ACT_LEFT - ACT_RIGHT, PCB_H - ACT_TOP - ACT_BOTTOM, t + 2,
                           V(PCB_X0 + ACT_LEFT, PCB_Y0 + ACT_BOTTOM, -1)))
    for x, y in HOLES:
        g = g.cut(cyl(SCREW_CLEAR, -1, t + 2, x, y))
    # contour du circuit en relief (0,6 mm) pour comparer les bords
    edge = rbox(PCB_X0, PCB_Y0, PCB_W, PCB_H, 0.5, t, 0.6)
    edge = edge.cut(rbox(PCB_X0 + 0.8, PCB_Y0 + 0.8, PCB_W - 1.6, PCB_H - 1.6, 0.5, t - 1, 3))
    g = g.fuse(edge)
    # encoche au centre supposé de l'USB-C (bord gauche)
    usb_y = PCB_Y0 + PCB_H - USB_Y_FROM_TOP
    g = g.cut(Part.makeBox(6, 9, t + 3, V(PCB_X0 - 4, usb_y - 4.5, -1)))
    return g.removeSplitter()


def check_fit(tub, lid):
    """Contrôle d'assemblage : aucune pièce ne doit toucher la coque."""
    parts = {
        "circuit": Part.makeBox(PCB_W, PCB_H, PCB_T, V(PCB_X0, PCB_Y0, Z_PCB)),
        "verre": Part.makeBox(122.2, 77.0, GLASS_H_ABOVE_PCB,       # logement relevé (maximum)
                              V(PCB_X0 + PCB_W / 2 - 61.1, PCB_Y0 + PCB_H / 2 - 1.15 - 38.5,
                                Z_PCB + PCB_T)),
        "composants": Part.makeBox(PCB_W - 2 * (HOLE_OFF + 4), PCB_H - 2 * (HOLE_OFF_Y + 4),
                                   UNDER_PCB_CLEAR - 1,
                                   V(PCB_X0 + HOLE_OFF + 4, PCB_Y0 + HOLE_OFF_Y + 4,
                                     Z_PCB - UNDER_PCB_CLEAR + 1)),
        "haut-parleur": rbox(WALL + 12, WALL + 7, SPK_W, SPK_H, SPK_R, FLOOR, SPK_T),
        "piles": Part.makeBox(BAT_W, BAT_D, BAT_H,
                              V(WALL + 22, WALL + IN_H - BAT_D - 2, FLOOR)),
        "chargeur": Part.makeBox(CHG_W, CHG_D, 5, V(OUT_W - WALL - CHG_W, WALL + 11, FLOOR + CHG_RAISE)),
        "interrupteur": Part.makeBox(20, 21, 15, V(OUT_W - WALL - 20, WALL + IN_H - 30 - 10.5,
                                                    FLOOR + 14 - 7.5)),
    }
    names = list(parts)
    ok = True
    for n in names:
        for other_name, other in (("bac", tub), ("façade", lid)):
            v = parts[n].common(other).Volume
            if v > 0.01:
                ok = False
                print(f"  CONFLIT {n} / {other_name} : {v:.2f} mm3")
    for i, a in enumerate(names):
        for b in names[i + 1:]:
            v = parts[a].common(parts[b]).Volume
            if v > 0.01:
                ok = False
                print(f"  CONFLIT {a} / {b} : {v:.2f} mm3")
    v = tub.common(lid).Volume
    if v > 0.01:
        ok = False
        print(f"  CONFLIT bac / façade : {v:.2f} mm3")
    print("assemblage :", "OK, aucune interférence" if ok else "INTERFÉRENCES")


def export(shape, name, outdir):
    mesh = Mesh.Mesh(shape.tessellate(0.05))
    mesh.write(os.path.join(outdir, name + ".stl"))


if __name__ in ("__main__", "coque"):
    here = os.path.dirname(os.path.abspath(__file__)) if "__file__" in globals() else os.getcwd()
    out = os.path.join(here, "out")
    os.makedirs(out, exist_ok=True)
    tub, lid, tpl = make_tub(), make_lid(), make_template()
    for s, n in ((tub, "bac"), (lid, "facade"), (tpl, "gabarit")):
        assert s.isValid(), n + " invalide"
        bb = s.BoundBox
        print(f"{n:8s} {bb.XLength:6.1f} x {bb.YLength:6.1f} x {bb.ZLength:5.1f} mm  "
              f"volume {s.Volume / 1000:6.1f} cm3")
    export(tub, "bac", out)
    # façade retournée : face avant sur le plateau
    flid = lid.copy()
    flid.rotate(V(OUT_W / 2, OUT_H / 2, 0), V(1, 0, 0), 180)
    flid.translate(V(0, 0, -flid.BoundBox.ZMin))
    export(flid, "facade", out)
    export(tpl, "gabarit", out)
    Part.makeCompound([tub, lid]).exportStep(os.path.join(out, "coque.step"))
    check_fit(tub, lid)
    print(f"hors-tout {OUT_W:.1f} x {OUT_H:.1f} x {Z_LID + LID_T:.1f} mm ; "
          f"colonnes {POST_H:.1f} mm ; lamage vis {max(0.0, Z_LID + 1.5 - SCREW_LEN - 0.5):.1f} mm")
