# Carte des contrôles MusicPad : 3 faders verticaux (filtre, écho, volume), un crossfader,
# un disque de scratch (capteur d'angle AS5600 sous l'aimant du plateau + détection du doigt TTP223).
# Elle se branche sur la carte des pads (connecteur J3 de celle-ci) : 3,3 V, masse, I2C, TOUCH.
#
#   python3 controles.py sch   puis   python3.12 controles.py pcb
import sys, os, math
sys.path.insert(0, os.path.dirname(__file__))
from common import *

NAME = 'musicpad-controles'
OUT = os.path.join(PCB_DIR, 'controles')
X0, Y0 = 50.0, 50.0
W, H = 322.8, 112.0                         # même largeur que la carte des pads
DISC = (X0 + 262.0, Y0 + 56.0)              # centre du disque (aimant au-dessus de l'AS5600)

LCSC = {'ads1115': 'C37593', 'as5600': 'C79815', 'ttp223': 'C42422127', '100n': 'C14663', '1u': 'C15849',
        'pta6043': '', 'pta4543': ''}

def build():
    b = Board(NAME, 'MusicPad — carte des contrôles (faders et disque)', paper='A3')
    for i, (lab, ain) in enumerate([('Filtre', 'AIN0'), ('Écho', 'AIN1'), ('Volume', 'AIN2')]):
        b.add(f'RV{i + 1}', 'Device:R_Potentiometer', f'{lab} 10k lin', 'Potentiometer_THT:Potentiometer_Bourns_PTA6043_Single_Slide',
              {'1': 'GND', '2': ain, '3': '+3V3'}, (40.64 + i * 25.4, 76.2), '',
              {'Note': 'Bourns PTA6043-2015DPB103 (course 60 mm, 10 kΩ linéaire), soudé à la main',
               'MPN': 'PTA6043-2015DPB103'},
              pcb_at=(X0 + 25 + i * 25, Y0 + 94.5), rot=90)
    b.add('RV4', 'Device:R_Potentiometer', 'Crossfader 10k lin', 'Potentiometer_THT:Potentiometer_Bourns_PTA4543_Single_Slide',
          {'1': 'GND', '2': 'AIN3', '3': '+3V3'}, (116.84, 76.2), '',
          {'Note': 'Bourns PTA4543-2015DPB103 (course 45 mm), soudé à la main', 'MPN': 'PTA4543-2015DPB103'},
          pcb_at=(X0 + 117, Y0 + 56), rot=0)
    b.add('U1', 'Analog_ADC:ADS1115IDGS', 'ADS1115', 'Package_SO:MSOP-10_3x3mm_P0.5mm',
          {'4': 'AIN0', '5': 'AIN1', '6': 'AIN2', '7': 'AIN3', '8': '+3V3', '3': 'GND', '2': None,
           '10': 'SCL', '9': 'SDA', '1': 'GND'}, (170.18, 76.2), LCSC['ads1115'],
          {'Note': 'Adresse 0x48 (ADDR à la masse)'}, pcb_at=(X0 + 120, Y0 + 92))
    b.add('C1', 'Device:C', '100n', 'Capacitor_SMD:C_0603_1608Metric', {'1': '+3V3', '2': 'GND'},
          (190.5, 63.5), LCSC['100n'], pcb_at=(X0 + 126, Y0 + 92), rot=90)
    b.add('U2', 'musicpad:AS5600', 'AS5600', 'Package_SO:SOIC-8_3.9x4.9mm_P1.27mm',
          {'1': '+3V3', '2': '+3V3', '4': 'GND', '8': 'GND', '6': 'SDA', '7': 'SCL', '3': None, '5': None},
          (241.3, 76.2), LCSC['as5600'],
          {'Note': 'Centré sous l\'aimant diamétral (6 × 2,5 mm) du plateau, entrefer 0,5 à 3 mm. Adresse 0x36.'},
          pcb_at=DISC, rot=0)
    b.add('C2', 'Device:C', '100n', 'Capacitor_SMD:C_0603_1608Metric', {'1': '+3V3', '2': 'GND'},
          (261.62, 63.5), LCSC['100n'], pcb_at=(DISC[0] - 6, DISC[1] + 6), rot=0)
    b.add('C3', 'Device:C', '1µ', 'Capacitor_SMD:C_0603_1608Metric', {'1': '+3V3', '2': 'GND'},
          (269.24, 63.5), LCSC['1u'], pcb_at=(DISC[0] + 6, DISC[1] + 6), rot=0)
    b.add('U3', 'musicpad:TTP223', 'TTP223-BA6', 'Package_TO_SOT_SMD:SOT-23-6',
          {'5': '+3V3', '2': 'GND', '3': 'TOUCH_PAD', '4': 'GND', '6': 'GND', '1': 'TOUCH'},
          (320.04, 76.2), LCSC['ttp223'], {'Note': 'Sortie à 1 quand un doigt touche le plateau (mode direct)'},
          pcb_at=(X0 + 200, Y0 + 100))
    b.add('C4', 'Device:C', '100n', 'Capacitor_SMD:C_0603_1608Metric', {'1': '+3V3', '2': 'GND'},
          (337.82, 63.5), LCSC['100n'], pcb_at=(X0 + 205, Y0 + 100), rot=90)
    b.add('J1', 'Connector:Conn_01x05_Pin', 'Vers carte des pads', 'Connector_JST:JST_PH_B5B-PH-K_1x05_P2.00mm_Vertical',
          {'1': '+3V3', '2': 'GND', '3': 'SDA', '4': 'SCL', '5': 'TOUCH'}, (170.18, 121.92), '',
          {'Note': 'Câble JST PH 5 broches vers J3 de la carte des pads'}, pcb_at=(X0 + 110, Y0 + 8))
    b.add('J2', 'Connector:Conn_01x02_Pin', 'Plateau (doigt)', 'Connector_JST:JST_PH_B2B-PH-K_1x02_P2.00mm_Vertical',
          {'1': 'TOUCH_PAD', '2': 'GND'}, (320.04, 101.6), '',
          {'Note': 'Fil vers le contact du plateau (ressort ou balai sur l\'axe métallique)'},
          pcb_at=(X0 + 192, Y0 + 100))
    holes = [(X0 + 5, Y0 + 5), (X0 + W - 5, Y0 + 5), (X0 + 5, Y0 + H - 5), (X0 + W - 5, Y0 + H - 5)]
    for a in (90, 210, 330):         # support du roulement 608 du plateau
        holes.append((DISC[0] + 38 * math.cos(math.radians(a)), DISC[1] - 38 * math.sin(math.radians(a))))
    for i, at in enumerate(holes):
        b.add(f'H{i + 1}', 'Mechanical:MountingHole', 'M3', 'MountingHole:MountingHole_3.2mm_M3', {},
              (25.4 + i * 10.16, 22.86), '', pcb_at=at, in_bom=False)
    b.pwr_flags = [('+3V3', 160.02, 121.92), ('GND', 180.34, 132.08)]
    b.texts = [('Faders lus par l\'ADS1115 (0x48), disque lu par l\'AS5600 (0x36), doigt sur le disque par le TTP223.\n'
                'Tout est en 3,3 V, alimenté par la carte des pads.', 25.4, 38.1, 2.0)]
    return b

def make(b, zones=True):
    pcbnew, board, fps, net = make_pcb(b, X0, Y0, W, H, NAME)
    track, via, zone = tools(pcbnew, board, net)
    # repère du disque sur la sérigraphie
    for r in (50.0, 6.0):
        s = pcbnew.PCB_SHAPE(board); s.SetShape(pcbnew.SHAPE_T_CIRCLE)
        s.SetCenter(pcbnew.VECTOR2I(mm(DISC[0]), mm(DISC[1]))); s.SetEnd(pcbnew.VECTOR2I(mm(DISC[0] + r), mm(DISC[1])))
        s.SetLayer(pcbnew.F_SilkS); s.SetWidth(mm(0.2)); board.Add(s)
    for txt, x, y in [('FILTRE', X0 + 25, Y0 + 104), ('ÉCHO', X0 + 50, Y0 + 104), ('VOLUME', X0 + 75, Y0 + 104),
                      ('A', X0 + 117, Y0 + 66), ('B', X0 + 175.5, Y0 + 66), ('DISQUE', DISC[0], DISC[1] - 54),
                      ('MusicPad — contrôles', X0 + 160, Y0 + 20)]:
        t = pcbnew.PCB_TEXT(board); t.SetText(txt); t.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
        t.SetLayer(pcbnew.F_SilkS); t.SetTextSize(pcbnew.VECTOR2I(mm(2), mm(2))); t.SetTextThickness(mm(0.3))
        board.Add(t)
    # masse du milieu de l'ADS1115 : le plan n'y entre pas entre les pattes, on descend par une via
    gx, gy = padpos_fn(fps)('U1', '3')
    track('GND', pcbnew.F_Cu, [(gx, gy), (gx - 1.9, gy)]); via('GND', gx - 1.9, gy)
    if zones:
        zone('GND', pcbnew.F_Cu, X0, Y0, X0 + W, Y0 + H)
        zone('GND', pcbnew.B_Cu, X0, Y0, X0 + W, Y0 + H)
    return pcbnew, board, fps

if __name__ == '__main__':
    b = build()
    if sys.argv[1] == 'sch':
        write_local_symlib()
        write_project_files(OUT, NAME, power_nets=('GND',))
        b.write_schematic(os.path.join(OUT, NAME + '.kicad_sch'))
        print('schéma écrit,', len(b.parts), 'composants')
    elif sys.argv[1] == 'pcb':
        pcbnew, board, fps = make(b)
        path = os.path.join(OUT, NAME + '.kicad_pcb')
        board.Save(path)
        write_project_files(OUT, NAME, power_nets=('GND',))
        if '--route' in sys.argv: autoroute(path)
        bb = pcbnew.LoadBoard(path); print('bouts retirés :', remove_dangling(bb))
        print('vias de couture :', stitch(bb, 'GND', X0 + 2, Y0 + 2, X0 + W - 2, Y0 + H - 2, 10.0,
                                          avoid=[(DISC[0], DISC[1], 8.0)]))
        bb.Save(path)
        fill_zones(path)
        write_project_files(OUT, NAME, power_nets=('GND',))
        print('PCB écrit', path)
