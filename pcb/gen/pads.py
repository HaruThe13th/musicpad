# Carte des pads MusicPad : 9 x 16 touches MX hot-swap, une LED SK6812MINI-E par touche,
# un Raspberry Pi Pico qui lit la matrice et parle à l'écran en I2C.
#
#   python3 pads.py sch          -> pads/musicpad-pads.kicad_sch
#   python3.12 pads.py pcb       -> pads/musicpad-pads.kicad_pcb (placement + routage de la grille)
#
# Repères de placement : origine du PCB en (X0, Y0), y vers le bas, mm.
import sys, os
sys.path.insert(0, os.path.dirname(__file__))
from common import *

NAME = 'musicpad-pads'
OUT = os.path.join(PCB_DIR, 'pads')
ROWS, COLS = 9, 16
P = 19.05
X0, Y0 = 50.0, 50.0
ML, MR, MT, MB = 10.0, 8.0, 34.0, 8.0          # marges : gauche (bus des lignes), droite, bande du haut, bas
W = ML + COLS * P + MR                          # 322.8
H = MT + ROWS * P + MB                          # 207.45

def kx(c): return X0 + ML + P / 2 + c * P
def ky(r): return Y0 + MT + P / 2 + r * P
def key_no(r, c): return r * COLS + c + 1

# Brochage du Pico (numéro de broche physique -> réseau)
PICO = {1: 'ROW0', 2: 'ROW1', 4: 'ROW2', 5: 'ROW3', 6: 'ROW4', 7: 'ROW5', 9: 'ROW6', 10: 'ROW7', 11: 'ROW8',
        12: None, 14: 'SR_SER', 15: 'SR_CLK', 16: 'SR_LATCH', 17: None, 19: 'LED_DATA_3V3', 20: None,
        21: 'SCREEN_SDA', 22: 'SCREEN_SCL', 24: 'CTRL_SDA', 25: 'CTRL_SCL', 26: 'TOUCH', 27: None, 29: None,
        30: None, 31: None, 32: None, 33: None, 34: None, 35: None, 36: '+3V3', 37: None, 39: 'VSYS', 40: None}
for g in (3, 8, 13, 18, 23, 28, 38): PICO[g] = 'GND'

# Références LCSC (catalogue JLCPCB). « ? » = à confirmer au moment de la commande.
LCSC = {
    'hotswap': 'C2803348', 'led': 'C5149201', 'diode': 'C81598', '100n': 'C14663', '10k': 'C25804',
    '4k7': 'C23162', '5k1': 'C23186', '330': 'C23138', '10u': 'C15850', 'ss14': 'C2480',
    '595': 'C5947', 'ahct125': 'C7484', '220u': 'C271392', 'usbc': 'C3151650',
}

def build():
    b = Board(NAME, 'MusicPad — carte des pads (9 × 16 touches)', paper='A1')
    b.hide_ref = True
    # ------------------------------------------------------------ matrice (schéma à droite)
    SX, SY, CW, CH = 269.24, 40.64, 35.56, 30.48
    for r in range(ROWS):
        for c in range(COLS):
            n = key_no(r, c)
            ox, oy = SX + c * CW, SY + r * CH
            at = (kx(c), ky(r))
            b.add(f'SW{n}', 'Switch:SW_Push', 'MX', 'musicpad:SW_MX_HS_CPG151101S11_1u',
                  {'1': f'K{r}_{c}', '2': f'COL{c}'}, (ox + 10.16, oy + 7.62), LCSC['hotswap'],
                  {'Note': 'Support hot-swap Kailh CPG151101S11 ; switch MX enfiché à la main'},
                  pcb_at=at, back=True)
            b.add(f'D{n}', 'Device:D', '1N4148W', 'Diode_SMD:D_SOD-123',
                  {'1': f'ROW{r}', '2': f'K{r}_{c}'}, (ox + 10.16, oy + 15.24), LCSC['diode'],
                  pcb_at=(at[0] - 7.36, at[1] + 1.6), back=True)
            b.add(f'LED{n}', 'musicpad:SK6812MINI-E', 'SK6812MINI-E', 'musicpad:SK6812-MINI-E',
                  {'4': f'LD{n - 1}', '2': (f'LD{n}' if n < ROWS * COLS else None), '1': '+5V', '3': 'GND'},
                  (ox + 25.4, oy + 12.7), LCSC['led'], pcb_at=(at[0], at[1] + 5.08), back=True)
            b.add(f'C{n}', 'Device:C', '100n', 'Capacitor_SMD:C_0603_1608Metric',
                  {'1': '+5V', '2': 'GND'}, (ox + 30.48, oy + 25.4), LCSC['100n'],
                  pcb_at=(at[0], at[1] + 8.0), rot=0, back=True)
    # ------------------------------------------------------------ logique (schéma à gauche)
    n = ROWS * COLS
    b.add('U1', 'MCU_Module:RaspberryPi_Pico', 'Raspberry Pi Pico', 'Module:RaspberryPi_Pico_Common_THT',
          {str(k): v for k, v in PICO.items()}, (80.01, 101.6), '',
          {'Note': 'Module soudé à la main (barrettes ou crénelures). Pico ou Pico 2.'},
          pcb_at=(X0 + 5.5, Y0 + 22.5), rot=90)
    b.add('U2', '74xx:74HC595', '74HC595', 'Package_SO:SOIC-16_3.9x9.9mm_P1.27mm',
          {'14': 'SR_SER', '11': 'SR_CLK', '12': 'SR_LATCH', '10': '+3V3', '13': 'GND', '16': '+3V3', '8': 'GND',
           '15': 'COL0', '1': 'COL1', '2': 'COL2', '3': 'COL3', '4': 'COL4', '5': 'COL5', '6': 'COL6', '7': 'COL7',
           '9': 'SR_CHAIN'}, (60.96, 185.42), LCSC['595'], pcb_at=(kx(4) + P / 2, Y0 + 18), rot=90, back=True)
    b.add('U3', '74xx:74HC595', '74HC595', 'Package_SO:SOIC-16_3.9x9.9mm_P1.27mm',
          {'14': 'SR_CHAIN', '11': 'SR_CLK', '12': 'SR_LATCH', '10': '+3V3', '13': 'GND', '16': '+3V3', '8': 'GND',
           '15': 'COL8', '1': 'COL9', '2': 'COL10', '3': 'COL11', '4': 'COL12', '5': 'COL13', '6': 'COL14',
           '7': 'COL15', '9': None}, (60.96, 236.22), LCSC['595'], pcb_at=(kx(12) + P / 2, Y0 + 18), rot=90,
          back=True)
    b.add('U4', '74xGxx:74AHCT1G125', '74AHCT1G125', 'Package_TO_SOT_SMD:SOT-23-5',
          {'1': 'GND', '2': 'LED_DATA_3V3', '3': 'GND', '4': 'LED_DATA_5V', '5': '+5V'},
          (152.4, 185.42), LCSC['ahct125'], {'Note': 'Adapte les données LED 3,3 V -> 5 V'},
          pcb_at=(X0 + 64, Y0 + 26), rot=0, back=True)
    b.add('R10', 'Device:R', '330', 'Resistor_SMD:R_0603_1608Metric', {'1': 'LED_DATA_5V', '2': 'LD0'},
          (182.88, 185.42), LCSC['330'], pcb_at=(X0 + 64, Y0 + 30.5), rot=0, back=True)
    for i in range(ROWS):
        b.add(f'R{i + 1}', 'Device:R', '10k', 'Resistor_SMD:R_0603_1608Metric', {'1': f'ROW{i}', '2': 'GND'},
              (20.32 + i * 7.62, 160.02), LCSC['10k'], pcb_at=(X0 + 9.0 + i * 4.4, Y0 + 13.0), rot=90,
              back=True)
    b.add('R11', 'Device:R', '4k7', 'Resistor_SMD:R_0603_1608Metric', {'1': '+3V3', '2': 'CTRL_SDA'},
          (152.4, 101.6), LCSC['4k7'], pcb_at=(X0 + 150, Y0 + 20), rot=90, back=True)
    b.add('R12', 'Device:R', '4k7', 'Resistor_SMD:R_0603_1608Metric', {'1': '+3V3', '2': 'CTRL_SCL'},
          (160.02, 101.6), LCSC['4k7'], pcb_at=(X0 + 153, Y0 + 20), rot=90, back=True)
    b.add('R13', 'Device:R', '5k1', 'Resistor_SMD:R_0603_1608Metric', {'1': 'CC1', '2': 'GND'},
          (220.98, 60.96), LCSC['5k1'], pcb_at=(X0 + 285, Y0 + 12), rot=90, back=True)
    b.add('R14', 'Device:R', '5k1', 'Resistor_SMD:R_0603_1608Metric', {'1': 'CC2', '2': 'GND'},
          (228.6, 60.96), LCSC['5k1'], pcb_at=(X0 + 275, Y0 + 12), rot=90, back=True)
    b.add('D145', 'Device:D_Schottky', 'SS14', 'Diode_SMD:D_SMA', {'1': 'VSYS', '2': '+5V'},
          (35.56, 40.64), LCSC['ss14'], {'Note': 'Le Pico peut rester branché en USB sans renvoyer de 5 V'},
          pcb_at=(X0 + 64, Y0 + 9), rot=0, back=True)
    for ref, val, fp, lc, pin1, at, pat in [
            ('C145', '100n', 'Capacitor_SMD:C_0603_1608Metric', '100n', '+3V3', (91.44, 180.34), (kx(4) + P / 2 + 7, Y0 + 18)),
            ('C146', '100n', 'Capacitor_SMD:C_0603_1608Metric', '100n', '+3V3', (91.44, 231.14), (kx(12) + P / 2 + 7, Y0 + 18)),
            ('C147', '100n', 'Capacitor_SMD:C_0603_1608Metric', '100n', '+5V', (167.64, 180.34), (X0 + 69, Y0 + 26)),
            ('C148', '220µ', 'Capacitor_SMD:CP_Elec_6.3x7.7', '220u', '+5V', (210.82, 101.6), (X0 + 300, Y0 + 15)),
            ('C149', '10µ', 'Capacitor_SMD:C_0805_2012Metric', '10u', '+5V', (218.44, 101.6), (X0 + 4.5, Y0 + H - 14)),
            ('C150', '10µ', 'Capacitor_SMD:C_0805_2012Metric', '10u', '+5V', (226.06, 101.6), (X0 + W - 4, Y0 + H - 14)),
            ('C151', '10µ', 'Capacitor_SMD:C_0805_2012Metric', '10u', '+5V', (233.68, 101.6), (X0 + W - 4, Y0 + MT + 60)),
            ('C152', '10µ', 'Capacitor_SMD:C_0805_2012Metric', '10u', '+5V', (241.3, 101.6), (X0 + W - 4, Y0 + MT + 120))]:
        libid = 'Device:C_Polarized' if 'CP_' in fp else 'Device:C'
        b.add(ref, libid, val, fp, {'1': pin1, '2': 'GND'}, at, LCSC[lc], pcb_at=pat,
              rot=0 if ref in ('C148',) else 90, back=True)
    b.add('J1', 'Connector:USB_C_Receptacle_PowerOnly_6P', 'USB-C 5 V',
          'Connector_USB:USB_C_Receptacle_GCT_USB4125-xx-x_6P_TopMnt_Horizontal',
          {'A9': '+5V', 'B9': '+5V', 'A12': 'GND', 'B12': 'GND', 'S1': 'GND', 'A5': 'CC1', 'B5': 'CC2'},
          (195.58, 60.96), LCSC['usbc'], {'Note': 'Alimentation seule (bloc USB 5 V 2 A ou batterie)'},
          pcb_at=(X0 + 280, Y0 + 3.6), rot=180, back=True)
    b.add('J2', 'Connector:Conn_01x04_Pin', 'Écran I2C', 'Connector_JST:JST_PH_B4B-PH-K_1x04_P2.00mm_Vertical',
          {'1': 'GND', '2': None, '3': 'SCREEN_SDA', '4': 'SCREEN_SCL'}, (139.7, 60.96), '',
          {'Note': 'Vers le connecteur I2C de l\'écran Freenove (IO19 SDA / IO20 SCL). Broche 2 = 3,3 V écran, non reliée.'},
          pcb_at=(X0 + 80, Y0 + 9), rot=0)
    b.add('J3', 'Connector:Conn_01x05_Pin', 'Contrôles', 'Connector_JST:JST_PH_B5B-PH-K_1x05_P2.00mm_Vertical',
          {'1': '+3V3', '2': 'GND', '3': 'CTRL_SDA', '4': 'CTRL_SCL', '5': 'TOUCH'}, (139.7, 83.82), '',
          {'Note': 'Vers la carte des contrôles (faders, disque)'}, pcb_at=(X0 + 160, Y0 + 9), rot=0)
    b.add('J4', 'Connector:Conn_01x02_Pin', '5 V écran', 'Connector_JST:JST_PH_B2B-PH-K_1x02_P2.00mm_Vertical',
          {'1': '+5V', '2': 'GND'}, (139.7, 104.14), '', {'Note': 'Facultatif : alimente l\'écran depuis cette carte'},
          pcb_at=(X0 + 190, Y0 + 9), rot=0)
    holes = [(X0 + 140, Y0 + 8), (X0 + 245, Y0 + 8), (X0 + W - 5, Y0 + 6), (X0 + 5, Y0 + H - 4),
             (X0 + W / 2, Y0 + H - 4), (X0 + W - 5, Y0 + H - 4)]
    for i, at in enumerate(holes):
        b.add(f'H{i + 1}', 'Mechanical:MountingHole', 'M3', 'MountingHole:MountingHole_3.2mm_M3', {},
              (25.4 + i * 10.16, 22.86), '', pcb_at=at, in_bom=False)
    b.pwr_flags = [('+5V', 210.82, 50.8), ('VSYS', 35.56, 30.48)]
    b.texts = [
        ('Matrice 9 × 16 : colonne (74HC595, active à 1) -> switch -> diode -> ligne (Pico, tirage à la masse).\n'
         'LED chaînées ligne par ligne, de gauche à droite : LD0 -> LED1 ... LED144.', SX, 30.48, 2.0),
        ('Pico : GP0-GP8 lignes, GP10-12 registres, GP14 LED, GP16/17 I2C esclave vers l\'écran (0x42),\n'
         'GP18/19 I2C maître vers les contrôles, GP20 doigt sur le disque.', 20.32, 20.32, 2.0)]
    return b

# ---------------------------------------------------------------------------
# PCB
# ---------------------------------------------------------------------------
def make_pcb(b):
    from common import make_pcb as mk
    pcbnew, board, fps, net = mk(b, X0, Y0, W, H, NAME)
    for ref, fp in fps.items():
        if is_grid(ref): fp.Reference().SetVisible(False)   # 576 repères illisibles sous les touches
    return pcbnew, board, fps, net

def orient_diodes(pcbnew, fps):
    """Diode verticale, anode (2) en haut vers le support, cathode (1) en bas."""
    for ref, fp in fps.items():
        if not (ref.startswith('D') and ref[1:].isdigit() and int(ref[1:]) <= ROWS * COLS): continue
        for ang in (0, 90, 180, 270):
            fp.SetOrientationDegrees(ang)
            pa = next(p for p in fp.Pads() if p.GetNumber() == '2').GetPosition()
            pk = next(p for p in fp.Pads() if p.GetNumber() == '1').GetPosition()
            if abs(pa.x - pk.x) < 10 and pa.y < pk.y: break

def route_grid(pcbnew, board, fps, net):
    F, B = pcbnew.F_Cu, pcbnew.B_Cu
    def track(n, layer, pts, w=0.25):
        for (x1, y1), (x2, y2) in zip(pts, pts[1:]):
            t = pcbnew.PCB_TRACK(board); t.SetStart(pcbnew.VECTOR2I(mm(x1), mm(y1)))
            t.SetEnd(pcbnew.VECTOR2I(mm(x2), mm(y2))); t.SetWidth(mm(w)); t.SetLayer(layer)
            t.SetNet(net(n)); board.Add(t)
    def via(n, x, y, d=0.6, drill=0.3):
        v = pcbnew.PCB_VIA(board); v.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
        v.SetWidth(mm(d)); v.SetDrill(mm(drill)); v.SetNet(net(n)); board.Add(v)
    def padpos(ref, num):
        pad = next(p for p in fps[ref].Pads() if p.GetNumber() == num)
        q = pad.GetPosition(); return (q.x / 1e6, q.y / 1e6)
    top = Y0 + MT - 1.0
    busx = lambda r: X0 + 2.8 + 0.7 * r
    drop_l = X0 + ML + P / 2 - 10.2         # descente des données à gauche de la colonne 0
    for r in range(ROWS):
        y = ky(r)
        for c in range(COLS):
            x = kx(c); n = key_no(r, c)
            # support -> colonne (B.Cu)
            p2 = padpos(f'SW{n}', '2')
            track(f'COL{c}', B, [p2, (x + 8.9, p2[1])])
            # support -> anode -> cathode -> via ligne
            p1 = padpos(f'SW{n}', '1')
            pa, pk = padpos(f'D{n}', '2'), padpos(f'D{n}', '1')
            track(f'K{r}_{c}', B, [(p1[0], p1[1]), (pa[0], pa[1])])
            track(f'ROW{r}', B, [pk, (pk[0], y + 8.3)]); via(f'ROW{r}', pk[0], y + 8.3)
            # LED : alimentation
            vdd, gnd = padpos(f'LED{n}', '1'), padpos(f'LED{n}', '3')
            via('+5V', x + 3.9, y + 7.3)
            track('+5V', B, [vdd, (x + 3.9, y + 7.3)], 0.4)
            c1 = padpos(f'C{n}', '1')
            track('+5V', B, [c1, (x + 3.9, y + 7.3)], 0.4)
            # LED : données
            dout, din = padpos(f'LED{n}', '2'), padpos(f'LED{n}', '4')
            if n < ROWS * COLS:
                via(f'LD{n}', x + 4.4, y + 3.6)
                track(f'LD{n}', B, [dout, (x + 4.4, y + 3.6)])
            via(f'LD{n - 1}', x - 4.4, y + 6.6)
            track(f'LD{n - 1}', B, [(x - 4.4, y + 6.6), din])
            if c < COLS - 1:
                track(f'LD{n}', F, [(x + 4.4, y + 3.6), (x + 7.4, y + 6.6), (x + P - 4.4, y + 6.6)])
            elif r < ROWS - 1:
                xr = x + 11.0; yn = ky(r + 1)
                track(f'LD{n}', F, [(x + 4.4, y + 3.6), (x + 7.4, y + 6.6), (xr, y + 6.6), (xr, yn - 8.3),
                                    (drop_l, yn - 8.3), (drop_l, yn + 6.6), (kx(0) - 4.4, yn + 6.6)])
        # ligne : F.Cu horizontale puis bus B.Cu dans la marge gauche
        track(f'ROW{r}', F, [(busx(r), y + 8.3), (kx(COLS - 1) - 7.36, y + 8.3)])
        via(f'ROW{r}', busx(r), y + 8.3)
        track(f'ROW{r}', B, [(busx(r), y + 8.3), (busx(r), top)])
    for c in range(COLS):
        track(f'COL{c}', B, [(kx(c) + 8.9, top), (kx(c) + 8.9, ky(ROWS - 1) - 5.08)])
    # début de la chaîne de LED : descente depuis la bande du haut
    track('LD0', F, [(drop_l, top), (drop_l, ky(0) + 6.6), (kx(0) - 4.4, ky(0) + 6.6)])
    return track, via, padpos

def power_vias(pcbnew, board, fps, net, via, track, padpos):
    """Pastilles +5V des composants CMS du dos -> vias vers le plan +5V (F.Cu)."""
    for ref, fp in fps.items():
        if ref.startswith(('LED', 'J')) or (ref.startswith('C') and int(ref[1:]) <= ROWS * COLS): continue
        if not fp.IsFlipped(): continue
        for pad in fp.Pads():
            if pad.GetNetname() != '+5V' or pad.GetAttribute() != pcbnew.PAD_ATTRIB_SMD: continue
            q = pad.GetPosition(); c = fp.GetPosition()
            dx, dy = q.x - c.x, q.y - c.y
            L = max(1, (dx * dx + dy * dy) ** 0.5)
            vx, vy = q.x / 1e6 + 1.3 * dx / L, q.y / 1e6 + 1.3 * dy / L
            via('+5V', vx, vy); track('+5V', pcbnew.B_Cu, [(q.x / 1e6, q.y / 1e6), (vx, vy)], 0.5)
    # USB-C : deux vias par pastille VBUS
    for num in ('A9', 'B9') if 'J1' in fps else ():
        x, y = padpos('J1', num)
        via('+5V', x, y + 2.2, 0.8, 0.4); track('+5V', pcbnew.B_Cu, [(x, y), (x, y + 2.2)], 0.6)

def add_zones(pcbnew, board, net):
    def zone(netname, layer, prio):
        z = pcbnew.ZONE(board); z.SetLayer(layer); z.SetNet(net(netname))
        o = z.Outline(); o.NewOutline()
        for x, y in [(X0, Y0), (X0 + W, Y0), (X0 + W, Y0 + H), (X0, Y0 + H)]:
            o.Append(mm(x), mm(y))
        z.SetLocalClearance(mm(0.3)); z.SetMinThickness(mm(0.25))
        z.SetThermalReliefGap(mm(0.4)); z.SetThermalReliefSpokeWidth(mm(0.5))
        z.SetPadConnection(pcbnew.ZONE_CONNECTION_THERMAL); z.SetAssignedPriority(prio)
        z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
        board.Add(z); return z
    zone('+5V', pcbnew.F_Cu, 0); zone('GND', pcbnew.B_Cu, 0)

def is_grid(ref):
    for pre in ('SW', 'LED', 'D', 'C'):
        if ref.startswith(pre) and ref[len(pre):].isdigit() and int(ref[len(pre):]) <= ROWS * COLS: return True
    return False

def route_strip(b, path):
    """Route la bande du haut avec Freerouting, sur une carte réduite à cette bande."""
    import copy, subprocess
    top = Y0 + MT - 1.0
    bs = Board(NAME, b.title)
    bs.parts = [p for p in b.parts if not is_grid(p.ref) and p.pcb_at[1] < top]
    from common import make_pcb as mk
    pcbnew, board, fps, net = mk(bs, X0, Y0, W, top + 0.7 - Y0, NAME)   # carte coupée sous la bande
    track, via, zone = tools(pcbnew, board, net)
    for r in range(ROWS): track(f'ROW{r}', pcbnew.B_Cu, [(X0 + 2.8 + 0.7 * r, top), (X0 + 2.8 + 0.7 * r, top + 0.4)])
    for c in range(COLS): track(f'COL{c}', pcbnew.B_Cu, [(kx(c) + 8.9, top), (kx(c) + 8.9, top + 0.4)])
    drop_l = X0 + ML + P / 2 - 10.2
    track('LD0', pcbnew.F_Cu, [(drop_l, top), (drop_l, top + 0.4)])
    power_vias(pcbnew, board, fps, net, via, track, padpos_fn(fps))
    tmp = path.replace('.kicad_pcb', '-bande.kicad_pcb')
    board.Save(tmp)
    dsn, ses = tmp.replace('.kicad_pcb', '.dsn'), tmp.replace('.kicad_pcb', '.ses')
    bb = pcbnew.LoadBoard(tmp)
    bb.GetDesignSettings().m_CopperEdgeClearance = pcbnew.FromMM(0.4)   # le routeur garde 0,4 mm du bord
    assert pcbnew.ExportSpecctraDSN(bb, dsn)
    r = subprocess.run(['java', '-jar', FREEROUTING, '-de', dsn, '-do', ses, '-mp', '30', '-mt', '4', '--router.max_passes=30',
                        '-inc', 'Power', '--gui.enabled=false'], capture_output=True, text=True, timeout=1500)
    for f in (tmp, dsn, tmp.replace('.kicad_pcb', '.kicad_pro'), tmp.replace('.kicad_pcb', '.kicad_prl')):
        if os.path.exists(f): os.remove(f)
    return ses

if __name__ == '__main__':
    b = build()
    if sys.argv[1] == 'sch':
        write_local_symlib()
        write_project_files(OUT, NAME)
        b.write_schematic(os.path.join(OUT, NAME + '.kicad_sch'))
        print('schéma écrit,', len(b.parts), 'composants')
    elif sys.argv[1] == 'pcb':
        path = os.path.join(OUT, NAME + '.kicad_pcb')
        write_project_files(OUT, NAME)
        ses = os.path.join(OUT, NAME + '-bande.ses')
        if '--route' in sys.argv or not os.path.exists(ses):
            ses = route_strip(b, path)
        pcbnew, board, fps, net = make_pcb(b)
        orient_diodes(pcbnew, fps)
        board.Save(path)
        board = pcbnew.LoadBoard(path)
        assert pcbnew.ImportSpecctraSES(board, ses)
        fps = {fp.GetReference(): fp for fp in board.GetFootprints()}
        top = Y0 + MT - 1.0
        for t in list(board.GetTracks()):      # amorces posées pour le routeur : la grille prend le relais
            ys = sorted((t.GetStart().y / 1e6, t.GetEnd().y / 1e6))
            if t.GetStart().x == t.GetEnd().x and ys[0] >= top - 0.01 and ys[1] <= top + 0.41:
                board.Remove(t)
        nets = {}
        def net(name, raw=False):
            return board.FindNet(name if raw else pcb_net_name(name))
        track, via, padpos = route_grid(pcbnew, board, fps, net)
        top = Y0 + MT - 1.0
        low = {r: fps[r] for r in fps if not is_grid(r) and fps[r].GetPosition().y / 1e6 >= top}
        power_vias(pcbnew, board, low, net, via, track, padpos)
        print('bouts de piste retirés :', remove_dangling(board))
        add_zones(pcbnew, board, net)
        board.Save(path)
        fill_zones(path)
        write_project_files(OUT, NAME)      # pcbnew réécrit le .kicad_pro : on remet nos règles
        print('PCB écrit', path)
