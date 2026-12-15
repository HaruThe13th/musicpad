# Outils communs aux générateurs des cartes MusicPad (schéma KiCad 9 + PCB via pcbnew).
#
# Chaque carte est décrite une seule fois en Python (composants, broches -> réseaux,
# positions). On en tire :
#   - le schéma .kicad_sch (étiquettes posées sur chaque broche, symboles de puissance),
#   - le PCB .kicad_pcb (empreintes reliées aux symboles par leur UUID, pistes, zones).
# Les deux restent donc cohérents ; `kicad-cli pcb drc --schematic-parity` le vérifie.
import os, sys, uuid, math
sys.path.insert(0, os.path.dirname(__file__))
from sx import parse, dump, find, find1, Sym

KICAD_SYM = '/usr/share/kicad/symbols'
KICAD_FP = '/usr/share/kicad/footprints'
PCB_DIR = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
LOCAL_SYM = os.path.join(PCB_DIR, 'lib', 'musicpad.kicad_sym')
LOCAL_FP = os.path.join(PCB_DIR, 'lib', 'musicpad.pretty')

NS = uuid.UUID('6b1d3c2e-4f5a-4b6c-9d8e-0123456789ab')
def uid(*parts):
    """UUID stable (même entrée -> même UUID), pour que les régénérations restent diffables."""
    return str(uuid.uuid5(NS, '/'.join(str(p) for p in parts)))

def S(x): return Sym(x)
def font(size=1.27): return [S('effects'), [S('font'), [S('size'), size, size]]]

# ---------------------------------------------------------------------------
# Bibliothèque de symboles du projet (symboles absents de KiCad ou au brochage différent)
# ---------------------------------------------------------------------------
def box_symbol(name, ref, value, footprint, desc, w, h, pins, datasheet=''):
    """pins : liste de (numéro, nom, côté 'L'/'R'/'T'/'B', position le long du côté, type)."""
    body = [S('symbol'), f'{name}_0_1',
            [S('rectangle'), [S('start'), -w, h], [S('end'), w, -h],
             [S('stroke'), [S('width'), 0.254], [S('type'), S('default')]], [S('fill'), [S('type'), S('background')]]]]
    pl = [S('symbol'), f'{name}_1_1']
    for num, nm, side, off, typ in pins:
        if side == 'L': at = [-w - 2.54, off, 0]
        elif side == 'R': at = [w + 2.54, off, 180]
        elif side == 'T': at = [off, h + 2.54, 270]
        else: at = [off, -h - 2.54, 90]
        pl.append([S('pin'), S(typ), S('line'), [S('at')] + at, [S('length'), 2.54],
                   [S('name'), nm, font()], [S('number'), num, font()]])
    def prop(k, v, y, hide=False):
        p = [S('property'), k, v, [S('at'), 0, y, 0], font()]
        if hide: p[-1] = [S('effects'), [S('font'), [S('size'), 1.27, 1.27]], [S('hide'), S('yes')]]
        return p
    return [S('symbol'), name, [S('pin_names'), [S('offset'), 1.016]],
            [S('exclude_from_sim'), S('no')], [S('in_bom'), S('yes')], [S('on_board'), S('yes')],
            prop('Reference', ref, h + 1.27), prop('Value', value, -h - 1.27),
            prop('Footprint', footprint, 0, True), prop('Datasheet', datasheet, 0, True),
            prop('Description', desc, 0, True), body, pl]

def write_local_symlib():
    syms = [
        box_symbol('SK6812MINI-E', 'D', 'SK6812MINI-E', 'musicpad:SK6812-MINI-E',
                   'LED RGB adressable 3,2x2,8 mm montée à l\'envers (brochage : 1 VDD, 2 DOUT, 3 GND, 4 DIN)',
                   5.08, 5.08,
                   [('4', 'DIN', 'L', 0, 'input'), ('2', 'DOUT', 'R', 0, 'output'),
                    ('1', 'VDD', 'T', 0, 'power_in'), ('3', 'VSS', 'B', 0, 'power_in')],
                   'https://cdn-shop.adafruit.com/product-files/4960/4960_SK6812MINI-E_REV02_EN.pdf'),
        box_symbol('AS5600', 'U', 'AS5600', 'Package_SO:SOIC-8_3.9x4.9mm_P1.27mm',
                   'Capteur d\'angle magnétique 12 bits, I2C (0x36)', 7.62, 7.62,
                   [('1', 'VDD5V', 'T', -2.54, 'power_in'), ('2', 'VDD3V3', 'T', 2.54, 'power_in'),
                    ('4', 'GND', 'B', 0, 'power_in'), ('8', 'DIR', 'L', -2.54, 'input'),
                    ('6', 'SDA', 'R', 2.54, 'bidirectional'), ('7', 'SCL', 'R', 0, 'input'),
                    ('3', 'OUT', 'R', -2.54, 'output'), ('5', 'PGO', 'L', 2.54, 'input')],
                   'https://ams-osram.com/products/sensor-solutions/position-sensors/ams-as5600-position-sensor'),
        box_symbol('TTP223', 'U', 'TTP223-BA6', 'Package_TO_SOT_SMD:SOT-23-6',
                   'Détecteur tactile capacitif 1 touche', 7.62, 5.08,
                   [('5', 'VDD', 'T', 0, 'power_in'), ('2', 'VSS', 'B', 0, 'power_in'),
                    ('3', 'I', 'L', 2.54, 'input'), ('4', 'AHLB', 'L', 0, 'input'), ('6', 'TOG', 'L', -2.54, 'input'),
                    ('1', 'Q', 'R', 0, 'output')]),
    ]
    lib = [S('kicad_symbol_lib'), [S('version'), 20241209], [S('generator'), 'kicad_symbol_editor'],
           [S('generator_version'), '9.0']] + syms
    with open(LOCAL_SYM, 'w') as f: f.write(dump(lib) + '\n')

# ---------------------------------------------------------------------------
# Lecture des symboles (aplatis pour lib_symbols du schéma)
# ---------------------------------------------------------------------------
_libcache = {}
def _lib(nick):
    if nick not in _libcache:
        path = LOCAL_SYM if nick == 'musicpad' else f'{KICAD_SYM}/{nick}.kicad_sym'
        _libcache[nick] = {s[1]: s for s in find(parse(open(path).read()), 'symbol')}
    return _libcache[nick]

def lib_symbol(lib_id):
    """Symbole prêt pour la section lib_symbols : nom préfixé, héritage (extends) résolu."""
    nick, name = lib_id.split(':')
    syms = _lib(nick)
    s = syms[name]
    ext = find1(s, 'extends')
    if ext:
        parent = lib_symbol(f'{nick}:{ext[1]}')
        props = {p[1]: p for p in find(s, 'property')}
        out = [S('symbol'), lib_id]
        for x in parent[2:]:
            if isinstance(x, list) and x[0] == 'property' and x[1] in props: out.append(props[x[1]])
            elif isinstance(x, list) and x[0] == 'symbol':
                y = list(x); y[1] = x[1].replace(ext[1], name, 1); out.append(y)
            else: out.append(x)
        return out
    out = [S('symbol'), lib_id] + [x for x in s[2:]]
    return out

def symbol_pins(lib_id):
    """{numéro: (x, y, angle)} : bout de la broche, repère du symbole (y vers le haut)."""
    res = {}
    def walk(e):
        for x in e:
            if isinstance(x, list):
                if x and x[0] == 'pin':
                    at = find1(x, 'at'); num = find1(x, 'number')[1]
                    res.setdefault(num, (float(at[1]), float(at[2]), float(at[3]) if len(at) > 3 else 0.0))
                else: walk(x)
    walk(lib_symbol(lib_id))
    return res

def symbol_pin_names(lib_id):
    res = {}
    def walk(e):
        for x in e:
            if isinstance(x, list):
                if x and x[0] == 'pin':
                    nm = find1(x, 'name')[1]; num = find1(x, 'number')[1]
                    res[num] = 'Pin_' + num if nm == '~' else nm
                else: walk(x)
    walk(lib_symbol(lib_id))
    return res

# ---------------------------------------------------------------------------
# Modèle de carte
# ---------------------------------------------------------------------------
class Part:
    def __init__(self, ref, lib_id, value, footprint, nets, sch_at, lcsc='', fields=None,
                 pcb_at=None, rot=0, back=False, dnp=False, in_bom=True):
        self.ref, self.lib_id, self.value, self.footprint = ref, lib_id, value, footprint
        self.nets = nets            # {numéro de broche: nom de réseau | None (non connecté)}
        self.sch_at = sch_at        # (x, y) en mm sur la feuille
        self.lcsc = lcsc
        self.fields = fields or {}
        self.pcb_at, self.rot, self.back = pcb_at, rot, back
        self.uuid = uid('sym', ref)
        self.in_bom = in_bom

GLOBAL_POWER = {'+5V': 'power:+5V', '+3V3': 'power:+3V3', 'GND': 'power:GND'}

def pcb_net_name(n):
    return n if n in GLOBAL_POWER else '/' + n

class Board:
    def __init__(self, name, title, paper='A1'):
        self.name, self.title, self.paper = name, title, paper
        self.parts = []
        self.texts = []      # (texte, x, y, taille)
        self.pwr_flags = []  # (réseau, x, y)
    def add(self, *a, **k):
        p = Part(*a, **k); self.parts.append(p); return p
    def part(self, ref): return next(p for p in self.parts if p.ref == ref)

    # ---------------------------------------------------------------- schéma
    def write_schematic(self, path):
        root = uid('sheet', self.name)
        used = sorted({p.lib_id for p in self.parts} | set(GLOBAL_POWER.values()) | {'power:PWR_FLAG'})
        sch = [S('kicad_sch'), [S('version'), 20250114], [S('generator'), 'eeschema'],
               [S('generator_version'), '9.0'], [S('uuid'), root], [S('paper'), self.paper],
               [S('title_block'), [S('title'), self.title], [S('date'), '2026-12-15'], [S('rev'), '1'],
                [S('company'), 'MusicPad'],
                [S('comment'), 1, 'Généré par pcb/gen — modifier le générateur puis relancer, ou éditer à la main ensuite']],
               [S('lib_symbols')] + [lib_symbol(l) for l in used]]
        pwr_n = [0]
        def place_sym(lib_id, ref, value, x, y, sym_uuid, pins, fields=(), hide_ref=False, in_bom=True, fp=''):
            pin_uuid = [[S('pin'), n, [S('uuid'), uid(sym_uuid, 'pin', n)]] for n in pins]
            def prop(k, v, dx, dy, hide=False):
                eff = [S('effects'), [S('font'), [S('size'), 1.27, 1.27]]]
                if hide: eff.append([S('hide'), S('yes')])
                return [S('property'), k, v, [S('at'), round(x + dx, 2), round(y + dy, 2), 0], eff]
            s = [S('symbol'), [S('lib_id'), lib_id], [S('at'), x, y, 0], [S('unit'), 1],
                 [S('exclude_from_sim'), S('no')], [S('in_bom'), S('yes' if in_bom else 'no')],
                 [S('on_board'), S('yes')], [S('dnp'), S('no')], [S('uuid'), sym_uuid],
                 prop('Reference', ref, 0, -2.54 if not hide_ref else 0, hide_ref),
                 prop('Value', value, 0, 2.54 if not hide_ref else 1.9),
                 prop('Footprint', fp, 0, 0, True), prop('Datasheet', '', 0, 0, True),
                 prop('Description', '', 0, 0, True)]
            for k, v in fields: s.append(prop(k, v, 0, 0, True))
            s += pin_uuid
            s.append([S('instances'), [S('project'), self.name,
                      [S('path'), '/' + root, [S('reference'), ref], [S('unit'), 1]]]])
            sch.append(s)
        def power_at(net, x, y, angle):
            pwr_n[0] += 1
            ref = f'#PWR{pwr_n[0]:03d}'
            lib = GLOBAL_POWER[net]
            # le symbole de masse pointe vers le bas, les autres vers le haut
            place_sym(lib, ref, net, x, y, uid('pwr', self.name, ref), ['1'], hide_ref=True, in_bom=False)
        for p in self.parts:
            pins = symbol_pins(p.lib_id)
            x0, y0 = p.sch_at
            fields = [('LCSC', p.lcsc)] if p.lcsc else []
            fields += list(p.fields.items())
            place_sym(p.lib_id, p.ref, p.value, x0, y0, p.uuid, sorted(pins), fields, in_bom=p.in_bom,
                      fp=p.footprint)
            done = set()
            for num, (px, py, ang) in pins.items():
                net = p.nets.get(num, '?')
                ex, ey = round(x0 + px, 2), round(y0 - py, 2)
                if (ex, ey) in done: continue   # broches empilées (ex. masses du Pico)
                done.add((ex, ey))
                if net == '?': raise ValueError(f'{p.ref} broche {num} sans réseau')
                if net is None:
                    sch.append([S('no_connect'), [S('at'), ex, ey], [S('uuid'), uid('nc', p.ref, num)]])
                elif net in GLOBAL_POWER:
                    power_at(net, ex, ey, ang)
                else:
                    # angle de la broche : 0 = broche à gauche du corps (pointe vers la gauche)
                    la = {0: 180, 180: 0, 90: 270, 270: 90}[int(ang) % 360]
                    just = [S('justify'), S('right' if la in (180, 270) else 'left'), S('bottom')]
                    sch.append([S('label'), net, [S('at'), ex, ey, la], [S('fields_autoplaced'), S('yes')],
                                [S('effects'), [S('font'), [S('size'), 1.27, 1.27]], just],
                                [S('uuid'), uid('lab', p.ref, num)]])
        for net, x, y in self.pwr_flags:
            pwr_n[0] += 1
            ref = f'#FLG{pwr_n[0]:03d}'
            place_sym('power:PWR_FLAG', ref, 'PWR_FLAG', x, y, uid('flg', self.name, ref), ['1'],
                      hide_ref=True, in_bom=False)
            power_at(net, x, y, 0) if net in GLOBAL_POWER else sch.append(
                [S('label'), net, [S('at'), x, y, 0], [S('fields_autoplaced'), S('yes')],
                 [S('effects'), [S('font'), [S('size'), 1.27, 1.27]], [S('justify'), S('left'), S('bottom')]],
                 [S('uuid'), uid('flglab', net)]])
        for t, x, y, sz in self.texts:
            sch.append([S('text'), t, [S('exclude_from_sim'), S('no')], [S('at'), x, y, 0],
                        [S('effects'), [S('font'), [S('size'), sz, sz]], [S('justify'), S('left'), S('bottom')]],
                        [S('uuid'), uid('txt', t[:40], x, y)]])
        sch.append([S('sheet_instances'), [S('path'), '/', [S('page'), '1']]])
        sch.append([S('embedded_fonts'), S('no')])
        with open(path, 'w') as f: f.write(dump(sch) + '\n')

# ---------------------------------------------------------------------------
# PCB (module pcbnew de KiCad 9, à lancer avec /usr/bin/python3.12)
# ---------------------------------------------------------------------------
def pcbnew_mod():
    sys.path.insert(0, '/usr/lib/python3/dist-packages')
    import pcbnew
    return pcbnew

def fp_lib_path(nick):
    return LOCAL_FP if nick == 'musicpad' else f'{KICAD_FP}/{nick}.pretty'

def mm(v):
    return int(round(v * 1e6))

def write_project_files(dirpath, name, power_nets=('+5V', 'GND')):
    import json
    os.makedirs(dirpath, exist_ok=True)
    def nc(nm, w, clr=0.15, prio=0):
        return {'name': nm, 'clearance': clr, 'track_width': w, 'via_diameter': 0.6, 'via_drill': 0.3,
                'microvia_diameter': 0.3, 'microvia_drill': 0.1, 'diff_pair_width': 0.2, 'diff_pair_gap': 0.25,
                'diff_pair_via_gap': 0.25, 'wire_width': 6, 'bus_width': 12, 'line_style': 0,
                'schematic_color': 'rgba(0, 0, 0, 0.000)', 'pcb_color': 'rgba(0, 0, 0, 0.000)', 'priority': prio}
    pro = {
        'meta': {'filename': name + '.kicad_pro', 'version': 3},
        'board': {'design_settings': {
            'defaults': {'board_outline_line_width': 0.1, 'copper_line_width': 0.2},
            'rules': {'min_clearance': 0.15, 'min_track_width': 0.15, 'min_via_diameter': 0.5,
                      'min_through_hole_diameter': 0.3, 'min_via_annular_width': 0.1,
                      'min_copper_edge_clearance': 0.0, 'min_hole_clearance': 0.25, 'min_hole_to_hole': 0.25,
                      'min_silk_clearance': 0.0, 'min_text_height': 0.8, 'min_text_thickness': 0.08,
                      'solder_mask_to_copper_clearance': 0.0, 'min_microvia_diameter': 0.2,
                      'min_microvia_drill': 0.1, 'max_error': 0.005, 'min_resolved_spokes': 1},
            'rule_severities': {'silk_overlap': 'ignore', 'silk_over_copper': 'ignore', 'silk_edge_clearance': 'ignore',
                                'lib_footprint_issues': 'ignore', 'lib_footprint_mismatch': 'ignore',
                                'courtyards_overlap': 'warning', 'text_height': 'ignore', 'text_thickness': 'ignore'},
            'track_widths': [0.0, 0.25, 0.4, 0.6, 1.0], 'via_dimensions': [{'diameter': 0.0, 'drill': 0.0}, {'diameter': 0.6, 'drill': 0.3}, {'diameter': 0.8, 'drill': 0.4}]}},
        'net_settings': {'meta': {'version': 4},
                         'classes': [nc('Default', 0.25, prio=2147483647), nc('Power', 0.5, prio=0)],
                         'netclass_patterns': [{'netclass': 'Power', 'pattern': n} for n in power_nets]},
        'schematic': {'meta': {'version': 1}},
        'sheets': [[uid('sheet', name), 'Root']],
    }
    with open(os.path.join(dirpath, name + '.kicad_pro'), 'w') as f: json.dump(pro, f, indent=2)
    with open(os.path.join(dirpath, name + '.kicad_dru'), 'w') as f:
        f.write('(version 1)\n'
                '# Les LED SK6812MINI-E se logent dans une découpe : leurs pattes touchent le bord.\n'
                '(rule "bord de carte"\n  (constraint edge_clearance (min 0.3mm))\n'
                '  (condition "!(A.memberOfFootprint(\'LED*\') || B.memberOfFootprint(\'LED*\'))"))\n')
    with open(os.path.join(dirpath, 'sym-lib-table'), 'w') as f:
        f.write('(sym_lib_table\n  (version 7)\n  (lib (name "musicpad")(type "KiCad")(uri "${KIPRJMOD}/../lib/musicpad.kicad_sym")(options "")(descr "Symboles MusicPad"))\n)\n')
    with open(os.path.join(dirpath, 'fp-lib-table'), 'w') as f:
        f.write('(fp_lib_table\n  (version 7)\n  (lib (name "musicpad")(type "KiCad")(uri "${KIPRJMOD}/../lib/musicpad.pretty")(options "")(descr "Empreintes MusicPad"))\n)\n')

def fill_zones(path):
    """Remplit les zones d'un PCB enregistré (le remplissage sur une carte neuve plante pcbnew)."""
    pcbnew = pcbnew_mod()
    b = pcbnew.LoadBoard(path)
    b.BuildConnectivity()
    pcbnew.ZONE_FILLER(b).Fill(b.Zones())
    b.Save(path)

# ---------------------------------------------------------------------------
def make_pcb(b, X0, Y0, W, H, name):
    pcbnew = pcbnew_mod()
    board = pcbnew.BOARD()
    board.SetCopperLayerCount(2)
    ds = board.GetDesignSettings()
    ds.SetBoardThickness(mm(1.6))
    nets = {}
    def net(name, raw=False):
        name = name if raw else pcb_net_name(name)
        if name not in nets:
            ni = pcbnew.NETINFO_ITEM(board, name); board.Add(ni); nets[name] = ni
        return nets[name]
    # contour
    def edge(x1, y1, x2, y2):
        s = pcbnew.PCB_SHAPE(board); s.SetShape(pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(pcbnew.VECTOR2I(mm(x1), mm(y1))); s.SetEnd(pcbnew.VECTOR2I(mm(x2), mm(y2)))
        s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(mm(0.1)); board.Add(s)
    R = 3.0
    pts = [(X0, Y0), (X0 + W, Y0), (X0 + W, Y0 + H), (X0, Y0 + H)]
    edge(X0 + R, Y0, X0 + W - R, Y0); edge(X0 + W, Y0 + R, X0 + W, Y0 + H - R)
    edge(X0 + W - R, Y0 + H, X0 + R, Y0 + H); edge(X0, Y0 + H - R, X0, Y0 + R)
    for cx, cy, a in [(X0 + R, Y0 + R, 180), (X0 + W - R, Y0 + R, 270), (X0 + W - R, Y0 + H - R, 0), (X0 + R, Y0 + H - R, 90)]:
        s = pcbnew.PCB_SHAPE(board); s.SetShape(pcbnew.SHAPE_T_ARC)
        s.SetCenter(pcbnew.VECTOR2I(mm(cx), mm(cy)))
        import math
        sa = math.radians(a)
        s.SetStart(pcbnew.VECTOR2I(mm(cx + R * math.cos(sa)), mm(cy + R * math.sin(sa))))
        s.SetArcAngleAndEnd(pcbnew.EDA_ANGLE(90, pcbnew.DEGREES_T), True)
        s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(mm(0.1)); board.Add(s)
    fps = {}
    for p in b.parts:
        nick, fname = p.footprint.split(':')
        fp = pcbnew.FootprintLoad(fp_lib_path(nick), fname)
        fp.SetFPIDAsString(p.footprint)
        board.Add(fp)
        fp.SetReference(p.ref); fp.SetValue(p.value)
        fp.SetPosition(pcbnew.VECTOR2I(mm(p.pcb_at[0]), mm(p.pcb_at[1])))
        if p.back: fp.Flip(fp.GetPosition(), pcbnew.FLIP_DIRECTION_LEFT_RIGHT)
        fp.SetOrientationDegrees(((180 + p.rot) if p.back else p.rot) % 360)
        if p.back:
            for it in list(fp.GraphicalItems()) + list(fp.GetFields()):
                if isinstance(it, (pcbnew.PCB_TEXT, pcbnew.PCB_FIELD)) and pcbnew.IsBackLayer(it.GetLayer()):
                    it.SetMirrored(True)
        if p.fields.get('_hide_ref'): fp.Reference().SetVisible(False)
        fp.SetPath(pcbnew.KIID_PATH('/' + p.uuid))
        fp.SetSheetname('/'); fp.SetSheetfile(name + '.kicad_sch')
        if p.lcsc:
            fp.SetField('LCSC', p.lcsc)
            f = fp.GetFieldByName('LCSC'); f.SetVisible(False); f.SetLayer(fp.GetLayer() == pcbnew.B_Cu and pcbnew.B_Fab or pcbnew.F_Fab)
        if not p.in_bom: fp.SetBoardOnly(False); fp.SetExcludedFromBOM(True)
        names = symbol_pin_names(p.lib_id)
        for pad in fp.Pads():
            n = pad.GetNumber()
            if n in p.nets and p.nets[n] is not None:
                pad.SetNet(net(p.nets[n]))
            elif n in p.nets:
                pad.SetNet(net(f'unconnected-({p.ref}-{names[n].replace("/", "{slash}")}-Pad{n})', raw=True))
        fps[p.ref] = fp
    return pcbnew, board, fps, net


FREEROUTING = os.environ.get('FREEROUTING_JAR', '/tmp/libs/freerouting.jar')

def autoroute(path, ignore_classes='Power', passes=60):
    """Route les liaisons restantes avec Freerouting (les pistes existantes sont conservées)."""
    import subprocess
    pcbnew = pcbnew_mod()
    b = pcbnew.LoadBoard(path)
    dsn, ses = path.replace('.kicad_pcb', '.dsn'), path.replace('.kicad_pcb', '.ses')
    assert pcbnew.ExportSpecctraDSN(b, dsn)
    cmd = ['java', '-jar', FREEROUTING, '-de', dsn, '-do', ses, '-mp', str(passes), '-mt', '4',
           '--gui.enabled=false']
    if ignore_classes: cmd += ['-inc', ignore_classes]
    r = subprocess.run(cmd, capture_output=True, text=True)
    print('\n'.join(l for l in r.stdout.splitlines()[-8:]))
    assert pcbnew.ImportSpecctraSES(b, ses)
    b.Save(path)
    os.remove(dsn)

def tools(pcbnew, board, net):
    """Petites fonctions de tracé : piste, via, position d'une pastille, zone rectangulaire."""
    def track(n, layer, pts, w=0.25):
        for (x1, y1), (x2, y2) in zip(pts, pts[1:]):
            t = pcbnew.PCB_TRACK(board); t.SetStart(pcbnew.VECTOR2I(mm(x1), mm(y1)))
            t.SetEnd(pcbnew.VECTOR2I(mm(x2), mm(y2))); t.SetWidth(mm(w)); t.SetLayer(layer)
            t.SetNet(net(n)); board.Add(t)
    def via(n, x, y, d=0.6, drill=0.3):
        v = pcbnew.PCB_VIA(board); v.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
        v.SetWidth(mm(d)); v.SetDrill(mm(drill)); v.SetNet(net(n)); board.Add(v)
    def zone(n, layer, x0, y0, x1, y1, prio=0):
        z = pcbnew.ZONE(board); z.SetLayer(layer); z.SetNet(net(n))
        o = z.Outline(); o.NewOutline()
        for x, y in [(x0, y0), (x1, y0), (x1, y1), (x0, y1)]: o.Append(mm(x), mm(y))
        z.SetLocalClearance(mm(0.3)); z.SetMinThickness(mm(0.25))
        z.SetThermalReliefGap(mm(0.4)); z.SetThermalReliefSpokeWidth(mm(0.5))
        z.SetPadConnection(pcbnew.ZONE_CONNECTION_THERMAL); z.SetAssignedPriority(prio)
        z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
        board.Add(z); return z
    return track, via, zone

def padpos_fn(fps):
    def padpos(ref, num):
        pad = next(p for p in fps[ref].Pads() if p.GetNumber() == num)
        q = pad.GetPosition(); return (q.x / 1e6, q.y / 1e6)
    return padpos

def remove_dangling(board, max_rounds=10):
    """Retire les bouts de piste qui ne mènent nulle part (restes du routeur automatique)."""
    pcbnew = pcbnew_mod()
    removed = 0
    for _ in range(max_rounds):
        board.BuildConnectivity(); c = board.GetConnectivity()
        dead = [t for t in board.GetTracks() if t.Type() == pcbnew.PCB_TRACE_T and c.TestTrackEndpointDangling(t, True)]
        if not dead: break
        for t in dead: board.Remove(t)
        removed += len(dead)
    return removed

def stitch(board, netname, x0, y0, x1, y1, step=8.0, avoid=()):
    """Vias de couture sur une grille, seulement là où rien d'autre ne gêne (après routage)."""
    pcbnew = pcbnew_mod()
    n = board.FindNet(netname)
    segs = [(t.GetStart().x / 1e6, t.GetStart().y / 1e6, t.GetEnd().x / 1e6, t.GetEnd().y / 1e6, t.GetWidth() / 2e6)
            for t in board.GetTracks() if t.GetNetname() != netname]
    boxes = []
    for fp in board.GetFootprints():
        for pad in fp.Pads():
            bb = pad.GetBoundingBox()
            boxes.append((bb.GetX() / 1e6, bb.GetY() / 1e6, (bb.GetX() + bb.GetWidth()) / 1e6, (bb.GetY() + bb.GetHeight()) / 1e6))
        if fp.GetReference().startswith('H'):
            q = fp.GetPosition(); boxes.append((q.x / 1e6 - 3.5, q.y / 1e6 - 3.5, q.x / 1e6 + 3.5, q.y / 1e6 + 3.5))
    def dseg(px, py, ax, ay, bx, by):
        dx, dy = bx - ax, by - ay; L = dx * dx + dy * dy
        t = 0 if L == 0 else max(0, min(1, ((px - ax) * dx + (py - ay) * dy) / L))
        return math.hypot(px - ax - t * dx, py - ay - t * dy)
    added = 0
    y = y0 + step / 2
    while y < y1:
        x = x0 + step / 2
        while x < x1:
            ok = all(dseg(x, y, a, b, c, d) > w + 0.3 + 0.3 for a, b, c, d, w in segs)
            ok = ok and all(not (bx0 - 0.6 < x < bx1 + 0.6 and by0 - 0.6 < y < by1 + 0.6) for bx0, by0, bx1, by1 in boxes)
            ok = ok and all(math.hypot(x - ax, y - ay) > r for ax, ay, r in avoid)
            if ok:
                v = pcbnew.PCB_VIA(board); v.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
                v.SetWidth(mm(0.6)); v.SetDrill(mm(0.3)); v.SetNet(n); board.Add(v); added += 1
            x += step
        y += step
    return added
