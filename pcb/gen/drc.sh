#!/bin/sh
# Lance la DRC (avec parité schéma) et résume le rapport.
kicad-cli pcb drc --schematic-parity --severity-all --format json -o /tmp/drc.json "$1" >/dev/null 2>&1
python3 - "$2" <<'PY'
import json,sys
d=json.load(open('/tmp/drc.json'))
from collections import Counter
n=int(sys.argv[1] or 6)
for k in ('violations','unconnected_items','schematic_parity'):
    v=d.get(k,[]); print(k,len(v), Counter((x['type'],x['severity']) for x in v).most_common(15))
    for x in v[:n]: print('   ',x['description'], [(i['description'][:60], i['pos']['x'], i['pos']['y']) for i in x['items']][:2])
PY
