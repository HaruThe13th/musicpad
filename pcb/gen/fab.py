"""Sort les fichiers de fabrication JLCPCB de chaque carte dans pcb/fabrication/<carte>/.

  /usr/bin/python3.12 fab.py

Pour chaque carte : Gerbers + perçages (zip), BOM et positions (CPL) au format JLCPCB,
schéma en PDF et rendus 3D (dessus, dessous).
"""
import csv, glob, os, shutil, subprocess, sys, zipfile
sys.path.insert(0, '/usr/lib/python3/dist-packages')
import pcbnew

PCB = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BOARDS = [('pads', 'musicpad-pads'), ('controles', 'musicpad-controles')]


def run(*a):
    subprocess.run(a, check=True, capture_output=True)


def field(fp, name):
    return fp.GetFieldText(name) if fp.HasFieldByName(name) else ''


def bom_cpl(path, out, name):
    board = pcbnew.LoadBoard(path)
    groups, rows_cpl, main = {}, [], []
    for fp in sorted(board.GetFootprints(), key=lambda f: f.GetReference()):
        ref = fp.GetReference()
        lcsc = field(fp, 'LCSC')
        fpname = fp.GetFPID().GetLibItemName().wx_str()
        key = (fp.GetValue(), fpname, lcsc)
        groups.setdefault(key, []).append(ref)
        if not lcsc:                       # pas posé par JLCPCB : à souder soi-même
            main.append((ref, fp.GetValue(), field(fp, 'MPN') or field(fp, 'Note')))
            continue
        pos = fp.GetPosition()
        side = 'bottom' if fp.IsFlipped() else 'top'
        rows_cpl.append([ref, f'{pcbnew.ToMM(pos.x):.3f}mm', f'{-pcbnew.ToMM(pos.y):.3f}mm', side,
                         f'{fp.GetOrientationDegrees() % 360:.1f}'])
    with open(os.path.join(out, f'{name}-bom-jlcpcb.csv'), 'w', newline='') as f:
        w = csv.writer(f)
        w.writerow(['Comment', 'Designator', 'Footprint', 'LCSC Part #', 'Quantité'])
        for (val, fpn, lcsc), refs in sorted(groups.items(), key=lambda kv: kv[0][2] == ''):
            w.writerow([val, ','.join(refs), fpn, lcsc, len(refs)])
    with open(os.path.join(out, f'{name}-cpl-jlcpcb.csv'), 'w', newline='') as f:
        w = csv.writer(f)
        w.writerow(['Designator', 'Mid X', 'Mid Y', 'Layer', 'Rotation'])
        w.writerows(rows_cpl)
    return len(rows_cpl), main


def main():
    for sub, name in BOARDS:
        src = os.path.join(PCB, sub, name)
        out = os.path.join(PCB, 'fabrication', sub)
        shutil.rmtree(out, ignore_errors=True)
        g = os.path.join(out, 'gerbers')
        os.makedirs(g)
        run('kicad-cli', 'pcb', 'export', 'gerbers', '--no-protel-ext', '-o', g + '/',
            '-l', 'F.Cu,B.Cu,F.Paste,B.Paste,F.SilkS,B.SilkS,F.Mask,B.Mask,Edge.Cuts', src + '.kicad_pcb')
        run('kicad-cli', 'pcb', 'export', 'drill', '--format', 'excellon', '--excellon-separate-th',
            '--generate-map', '--map-format', 'gerberx2', '-o', g + '/', src + '.kicad_pcb')
        with zipfile.ZipFile(os.path.join(out, f'{name}-gerbers.zip'), 'w', zipfile.ZIP_DEFLATED) as z:
            for f in sorted(glob.glob(g + '/*')):
                z.write(f, os.path.basename(f))
        shutil.rmtree(g)
        n, hand = bom_cpl(src + '.kicad_pcb', out, name)
        run('kicad-cli', 'sch', 'export', 'pdf', '-o', os.path.join(out, f'{name}-schema.pdf'), src + '.kicad_sch')
        for side in ('top', 'bottom'):
            run('kicad-cli', 'pcb', 'render', '--side', side, '--width', '2400', '--height', '1600',
                '--quality', 'basic', '--background', 'opaque', '--zoom', '1',
                '-o', os.path.join(out, f'{name}-3d-{side}.png'), src + '.kicad_pcb')
        print(f'{sub}: {n} composants posés par JLCPCB, {len(hand)} à souder à la main :')
        for h in hand:
            print('   ', *h)


if __name__ == '__main__':
    main()
